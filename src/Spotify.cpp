#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <wrl/implements.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <mutex>
#include <thread>
#include <memory>
#include <vector>
#include "Spectrum.h"
#include "Media.h"
#include <atomic>

namespace fluidly {

using namespace winrt;
using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
namespace wrl = Microsoft::WRL;

// Select only the player named by the active media session, never the default endpoint.
static DWORD playerRoot(const wchar_t* name) {
    handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{sizeof entry};
    if (!Process32FirstW(snapshot.get(), &entry)) return 0;
    DWORD session;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return 0;
    std::vector<std::pair<DWORD,DWORD>> players;
    do {
        DWORD sid;
        if (!_wcsicmp(entry.szExeFile, name) && ProcessIdToSessionId(entry.th32ProcessID, &sid) && sid == session)
            players.emplace_back(entry.th32ProcessID, entry.th32ParentProcessID);
    } while (Process32NextW(snapshot.get(), &entry));
    for (auto [pid, parent] : players)
        if (std::none_of(players.begin(), players.end(), [parent](auto pair){ return pair.first == parent; })) return pid;
    return 0;
}

struct Activation final : wrl::RuntimeClass<wrl::RuntimeClassFlags<wrl::ClassicCom>, wrl::FtmBase, IActivateAudioInterfaceCompletionHandler> {
    handle ready{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    HRESULT result = E_PENDING;
    com_ptr<IUnknown> object;
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) noexcept override {
        HRESULT hr = op->GetActivateResult(&result, object.put());
        if (FAILED(hr)) result = hr;
        SetEvent(ready.get());
        return S_OK;
    }
};

class Loopback {
    com_ptr<IAudioClient> client;
    com_ptr<IAudioCaptureClient> stream;
    Spectrum spectrum;
    handle process;
public:
    DWORD pid;
    explicit Loopback(DWORD target) : process(OpenProcess(SYNCHRONIZE, FALSE, target)), pid(target) {
        if (!process) throw_last_error();
        AUDIOCLIENT_ACTIVATION_PARAMS params{};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams = {target, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE};
        PROPVARIANT options{};
        options.vt = VT_BLOB;
        options.blob = {sizeof params, reinterpret_cast<BYTE*>(&params)};
        auto callback = wrl::Make<Activation>();
        com_ptr<IActivateAudioInterfaceAsyncOperation> op;
        check_hresult(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
            &options, callback.Get(), op.put()));
        if (WaitForSingleObject(callback->ready.get(), 3000) != WAIT_OBJECT_0) throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        check_hresult(callback->result);
        client = callback->object.as<IAudioClient>();
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, Spectrum::rate, Spectrum::rate * 4, 4, 16, 0};
        check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 1500000, 0, &format, nullptr));
        check_hresult(client->GetService(__uuidof(IAudioCaptureClient), stream.put_void()));
        check_hresult(client->Start());
    }
    bool alive() const { return WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT; }
    bool read(std::string *json, std::array<float, 3> *levels) {
        UINT32 frames = 0;
        bool received = false;
        for (;;) {
            check_hresult(stream->GetNextPacketSize(&frames));
            if (!frames) break;
            BYTE* bytes;
            DWORD flags;
            check_hresult(stream->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr));
            spectrum.push(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<short*>(bytes), frames);
            check_hresult(stream->ReleaseBuffer(frames));
            received = true;
        }
        if (received) spectrum.analyze(json, levels);
        return received;
    }
};

using Session = GlobalSystemMediaTransportControlsSession;

struct Playing {
    Session spotify{nullptr}, fast{nullptr};

    void add(const Session& session) {
        auto id = session.SourceAppUserModelId();
        const bool isFast = !_wcsicmp(id.c_str(), L"spotifast.exe");
        if (!isFast && _wcsicmp(id.c_str(), L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify") &&
            _wcsicmp(id.c_str(), L"Spotify.exe") && _wcsicmp(id.c_str(), L"Spotify")) return;
        auto playback = session.GetPlaybackInfo();
        if (playback && playback.PlaybackStatus() == Status::Playing)
            (isFast ? fast : spotify) = session;
    }
};

struct Reader final : Media {
    std::mutex mutex;
    Snapshot latest;
    std::atomic<int> visuals{0}, overlays{0}, meters{0};
    std::jthread thread;

    Reader() : thread([this](std::stop_token stop) {
        try { run(stop); }
        catch (const hresult_error& error) {
            std::lock_guard guard(mutex);
            latest.error = error.code();
        }
    }) {}

    void subscribe(Feed feed, bool visible) override {
        auto &count = feed == Feed::Visualizer ? visuals : feed == Feed::Meters ? meters : overlays;
        count += visible ? 1 : -1;
    }

    bool read(Snapshot& cursor, bool visualizer) override {
        std::lock_guard guard(mutex);
        cursor.error = latest.error;
        const bool newFrame = cursor.frame != latest.frame;
        if (newFrame) {
            cursor.frame = latest.frame;
            cursor.levels = latest.levels;
            if (visualizer) cursor.bands = latest.bands;
        }
        if (visualizer) return newFrame;
        if (cursor.track == latest.track) return false;
        cursor.track = latest.track;
        cursor.title = latest.title;
        cursor.artist = latest.artist;
        return true;
    }

    // Called with mutex held. Invalidate each reader's last frame on pause or disconnect.
    void clearFrame() {
        latest.bands.clear();
        latest.levels = {};
        ++latest.frame;
    }

    void update(std::string t, std::string a) {
        std::lock_guard guard(mutex);
        if (t != latest.title || a != latest.artist) {
            latest.title = std::move(t);
            latest.artist = std::move(a);
            ++latest.track;
            clearFrame();
        }
    }
    void run(std::stop_token stop) {
        init_apartment(apartment_type::multi_threaded);
        struct Apartment { ~Apartment() { uninit_apartment(); } } apartment;
        Manager manager{nullptr};
        std::unique_ptr<Loopback> loop;
        ULONGLONG next = 0, lastSignal = 0;
        bool usingFast = false, both = false;
        std::string frame;
        std::array<float, 3> levels{};
        while (!stop.stop_requested()) {
            bool readingMetadata = false;
            try {
                auto now = GetTickCount64();
                const bool visual = visuals.load() > 0;
                const bool meter = meters.load() > 0;
                const bool analyze = visual || meter;
                if (!analyze && loop) {
                    loop.reset();
                    std::lock_guard guard(mutex);
                    clearFrame();
                }
                if (!analyze && !overlays.load()) {
                    if (manager) {
                        manager = nullptr;
                        update({}, {});
                        next = 0;
                    }
                    Sleep(125);
                    continue;
                }
                if (now >= next) {
                    readingMetadata = true;
                    next = now + 650;
                    if (!manager) manager = Manager::RequestAsync().get();
                    Playing playing;
                    for (auto const& session : manager.GetSessions()) playing.add(session);
                    if (!both) lastSignal = now;
                    both = playing.spotify && playing.fast;
                    // Connect mirrors playback in both clients. The Windows media target
                    // can change on a skip even though the audio output hasn't moved.
                    if (!both) usingFast = bool(playing.fast);
                    else if (!loop) usingFast = manager.GetCurrentSession() == playing.fast;
                    else if (now - lastSignal >= 1200) usingFast = !usingFast;

                    auto& session = usingFast ? playing.fast : playing.spotify;
                    const wchar_t* player = nullptr;
                    if (session) {
                        player = usingFast ? L"spotifast.exe" : L"Spotify.exe";
                        auto info = session.TryGetMediaPropertiesAsync().get();
                        if (info) update(to_string(info.Title()), to_string(info.Artist()));
                        else update({}, {});
                    } else update({}, {});
                    readingMetadata = false;
                    DWORD pid = player && analyze ? playerRoot(player) : 0;
                    if (loop && (pid != loop->pid || !loop->alive())) {
                        loop.reset();
                        std::lock_guard guard(mutex);
                        clearFrame();
                    }
                    if (pid && !loop) {
                        loop = std::make_unique<Loopback>(pid);
                        lastSignal = now;
                    }
                    std::lock_guard guard(mutex);
                    latest.error = analyze && player && !pid ? HRESULT_FROM_WIN32(ERROR_NOT_FOUND) : S_OK;
                }
                if (loop && loop->read(visual ? &frame : nullptr, (meter || both) ? &levels : nullptr)) {
                    if (both && std::any_of(levels.begin(), levels.end(), [](float level) { return level > 0; }))
                        lastSignal = now;
                    std::lock_guard guard(mutex);
                    if (visual) latest.bands.swap(frame);
                    else latest.bands.clear();
                    latest.levels = meter ? levels : std::array<float, 3>{};
                    ++latest.frame;
                }
            } catch (const hresult_error& error) {
                if (readingMetadata) update({}, {});
                loop.reset();
                manager = nullptr;
                std::lock_guard guard(mutex);
                latest.error = error.code();
                clearFrame();
                next = GetTickCount64() + 1500;
            }
            Sleep(loop ? 28 : 125);
        }
    }
};

std::shared_ptr<Media> Media::acquire() {
    static std::mutex lock;
    static std::weak_ptr<Media> shared;
    std::lock_guard guard(lock);
    auto worker = shared.lock();
    if (!worker) {
        worker = std::make_shared<Reader>();
        shared = worker;
    }
    return worker;
}
}
