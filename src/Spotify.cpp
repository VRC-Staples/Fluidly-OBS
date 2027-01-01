#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <wrl/implements.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include "Spectrum.h"
#include "MediaState.h"

namespace fluidly {
namespace {

using namespace media;
using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Media::Control;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;
using Properties = GlobalSystemMediaTransportControlsSessionMediaProperties;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
namespace wrl = Microsoft::WRL;

constexpr HRESULT timedOut = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
constexpr HRESULT noProcess = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
constexpr Tick retryDelay = 1500;

struct Apartment {
    Apartment() { init_apartment(apartment_type::multi_threaded); }
    ~Apartment() { uninit_apartment(); }
};

// No WinRT completion handlers: only the owning worker touches operations, and
// GetResults is used only after the operation has reached Completed.
template<class T>
class Async {
    IAsyncOperation<T> op{nullptr};
    Tick deadline = 0;
public:
    ~Async() { cancel(); }
    explicit operator bool() const { return bool(op); }
    void start(IAsyncOperation<T> next, Tick now) {
        op = std::move(next);
        deadline = now + 2000;
    }
    void cancel() noexcept {
        if (!op) return;
        try { op.Cancel(); }
        catch (const hresult_error&) {} // The operation may have already finished.
        op = nullptr;
    }
    std::optional<T> poll(Tick now) {
        if (now >= deadline) {
            cancel();
            throw_hresult(timedOut);
        }
        switch (op.Status()) {
        case AsyncStatus::Started: return std::nullopt;
        case AsyncStatus::Completed: return std::exchange(op, nullptr).GetResults();
        case AsyncStatus::Canceled:
            op = nullptr;
            throw_hresult(HRESULT_FROM_WIN32(ERROR_CANCELLED));
        case AsyncStatus::Error: throw_hresult(std::exchange(op, nullptr).ErrorCode());
        }
        throw_hresult(E_UNEXPECTED);
    }
};

Player sessionPlayer(const hstring& id) {
    if (!_wcsicmp(id.c_str(), L"spotifast.exe")) return Player::Spotifast;
    if (!_wcsicmp(id.c_str(), L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify") ||
        !_wcsicmp(id.c_str(), L"Spotify.exe") || !_wcsicmp(id.c_str(), L"Spotify")) return Player::Spotify;
    return Player::None;
}

struct Sessions {
    std::array<Session, 2> active{nullptr, nullptr};
    std::array<hstring, 2> sources;
    Playback playback;
    uint64_t serial = 0;

    void discover(const Manager& manager) {
        std::array<Session, 2> next{nullptr, nullptr};
        std::array<hstring, 2> ids;
        Playback found;
        Session current{nullptr};
        hstring currentId;
        try {
            current = manager.GetCurrentSession();
            if (current) currentId = current.SourceAppUserModelId();
        } catch (const hresult_error&) {
            // The global session is only a startup hint, not a playback prerequisite.
        }
        for (const auto& session : manager.GetSessions()) {
            try {
                auto id = session.SourceAppUserModelId();
                const auto player = sessionPlayer(id);
                if (player == Player::None) continue;
                const auto info = session.GetPlaybackInfo();
                if (!info || info.PlaybackStatus() != Status::Playing) continue;
                const auto i = index(player);
                const bool preferred = session == current;
                if (preferred || !_wcsicmp(id.c_str(), currentId.c_str())) found.preferred = player;
                if (!next[i] || preferred || (next[i] != current && session == active[i])) {
                    next[i] = session;
                    ids[i] = std::move(id);
                }
            } catch (const hresult_error&) {
                // A session can disappear between enumeration and inspection.
            }
        }
        for (size_t i = 0; i < next.size(); ++i)
            if (next[i])
                found.sessions[i] = playback.sessions[i] && ids[i] == sources[i] ? playback.sessions[i] : ++serial;
        active = std::move(next);
        sources = std::move(ids);
        playback = found;
    }

    void clear() {
        active = {nullptr, nullptr};
        sources = {};
        playback = {};
    }
};

using Roots = std::array<DWORD, 2>;

// Each candidate is a process tree in this Windows session, never an endpoint.
Roots playerRoots(const Playback& playback, const Roots& previous) {
    const auto raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) throw_last_error();
    handle snapshot(raw);
    DWORD session;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) throw_last_error();
    PROCESSENTRY32W entry{sizeof entry};
    if (!Process32FirstW(snapshot.get(), &entry)) throw_last_error();
    std::array<std::vector<std::pair<DWORD, DWORD>>, 2> processes;
    do {
        for (auto player : players) {
            if (!playback.session(player)) continue;
            const auto name = player == Player::Spotify ? L"Spotify.exe" : L"spotifast.exe";
            if (_wcsicmp(entry.szExeFile, name)) continue;
            DWORD sid;
            if (ProcessIdToSessionId(entry.th32ProcessID, &sid) && sid == session)
                processes[index(player)].emplace_back(entry.th32ProcessID, entry.th32ParentProcessID);
        }
    } while (Process32NextW(snapshot.get(), &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) throw_last_error();
    Roots roots{};
    for (size_t i = 0; i < roots.size(); ++i) {
        for (auto [pid, parent] : processes[i]) {
            if (std::any_of(processes[i].begin(), processes[i].end(), [parent](auto pair) { return pair.first == parent; }))
                continue;
            if (pid == previous[i]) {
                roots[i] = pid;
                break;
            }
            if (!roots[i] || pid < roots[i]) roots[i] = pid;
        }
    }
    return roots;
}

struct Activation final : wrl::RuntimeClass<wrl::RuntimeClassFlags<wrl::ClassicCom>, wrl::FtmBase,
                                              IActivateAudioInterfaceCompletionHandler> {
    handle ready{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    HRESULT result = E_PENDING;
    com_ptr<IUnknown> object;
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) noexcept override {
        const HRESULT hr = op->GetActivateResult(&result, object.put());
        if (FAILED(hr)) result = hr;
        SetEvent(ready.get());
        return S_OK;
    }
};

void keepActivationCodeLoaded() {
    // WASAPI process activation requires a callback and has no cancellation API.
    // A timed-out operation may still call or release it after the reader stops.
    // Pin only on first capture; neither the callback nor its object owns a reader.
    static const bool pinned = [] {
        static const char anchor = 0;
        HMODULE module;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(&anchor), &module)) throw_last_error();
        return true;
    }();
    (void)pinned;
}

struct ActivationRequest {
    handle process;
    wrl::ComPtr<Activation> callback;
    com_ptr<IActivateAudioInterfaceAsyncOperation> op;
    Tick deadline;
    bool discard = false;

    ActivationRequest(DWORD pid, Tick now) : process(OpenProcess(SYNCHRONIZE, FALSE, pid)), deadline(now + 3000) {
        if (!process) throw_last_error();
        keepActivationCodeLoaded();
        callback = wrl::Make<Activation>();
        if (!callback) throw_hresult(E_OUTOFMEMORY);
        if (!callback->ready) throw_last_error();
        AUDIOCLIENT_ACTIVATION_PARAMS params{};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams = {pid, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE};
        PROPVARIANT options{};
        options.vt = VT_BLOB;
        options.blob = {sizeof params, reinterpret_cast<BYTE*>(&params)};
        check_hresult(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
            &options, callback.Get(), op.put()));
    }
};

class Loopback {
    handle process;
    com_ptr<IAudioClient> client;
    com_ptr<IAudioCaptureClient> stream;
    Spectrum spectrum;
    std::optional<Tick> lastPacket;
public:
    explicit Loopback(ActivationRequest& activation) : process(std::move(activation.process)) {
        check_hresult(activation.callback->result);
        if (!alive()) throw_hresult(noProcess);
        client = activation.callback->object.as<IAudioClient>();
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, Spectrum::rate, Spectrum::rate * 4, 4, 16, 0};
        check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 1500000, 0, &format, nullptr));
        check_hresult(client->GetService(__uuidof(IAudioCaptureClient), stream.put_void()));
        check_hresult(client->Start());
    }
    bool alive() const { return WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT; }
    bool read(Tick now, Signal& signal) {
        UINT32 frames = 0;
        bool received = false, audible = false;
        for (;;) {
            check_hresult(stream->GetNextPacketSize(&frames));
            if (!frames) break;
            BYTE* bytes;
            DWORD flags;
            check_hresult(stream->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr));
            if (!received && lastPacket && now - *lastPacket >= Signal::gap) spectrum.push(nullptr, Spectrum::rate / 20);
            const auto pcm = flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const short*>(bytes);
            if (pcm && !audible)
                audible = std::any_of(pcm, pcm + 2 * frames, [](short sample) { return sample <= -16 || sample >= 16; });
            spectrum.push(pcm, frames);
            check_hresult(stream->ReleaseBuffer(frames));
            received = true;
        }
        if (received) lastPacket = now;
        if (audible) signal.heard(now);
        return received;
    }
    void analyze(std::string* bands, std::array<float, 3>* levels) { spectrum.analyze(bands, levels); }
};

struct Input {
    DWORD pid = 0;
    Probe probe;
    HRESULT error = S_OK;
    std::unique_ptr<Loopback> loop;
    std::optional<ActivationRequest> pending;
    Tick retry = 0;

    void setRoot(DWORD root, bool playing) {
        const bool missing = playing && !root;
        if (root == pid && missing == probe.missing) return;
        pid = root;
        loop.reset();
        pending.reset();
        probe = {missing, {}};
        error = missing ? noProcess : S_OK;
        retry = 0;
    }
    bool poll(Tick now) {
        try {
            if (pending) {
                if (!pending->discard && now >= pending->deadline) {
                    pending->discard = true;
                    error = timedOut;
                    retry = now + retryDelay;
                }
                if (WaitForSingleObject(pending->callback->ready.get(), 0) == WAIT_OBJECT_0) {
                    auto done = std::exchange(pending, std::nullopt);
                    if (!done->discard) {
                        loop = std::make_unique<Loopback>(*done);
                        error = S_OK;
                    }
                }
            }
            // Keep at most one outstanding activation per player. If it times
            // out, the other player's audio does not wait on it.
            if (pid && !loop && !pending && now >= retry) pending.emplace(pid, now);
            return loop && loop->read(now, probe.signal);
        } catch (const hresult_error& failure) {
            loop.reset();
            probe.signal = {};
            error = failure.code();
            retry = now + retryDelay;
            return false;
        }
    }
};

struct Reader final : Media {
    std::mutex mutex;
    std::condition_variable_any wake;
    State state;
    std::jthread sessions, capture;

    Reader() : sessions([this](std::stop_token stop) { runSessions(stop); }),
               capture([this](std::stop_token stop) { runCapture(stop); }) {}
    ~Reader() override {
        sessions.request_stop();
        capture.request_stop();
    }

    void subscribe(Feed feed, bool visible) override {
        {
            std::lock_guard guard(mutex);
            state.subscribe(feed, visible);
        }
        wake.notify_all();
    }
    bool read(Snapshot& cursor, bool visualizer) override {
        std::lock_guard guard(mutex);
        return state.read(cursor, visualizer);
    }

    void runSessions(std::stop_token stop) {
        try {
            Apartment apartment;
            pollSessions(stop);
        } catch (const hresult_error& error) {
            std::lock_guard guard(mutex);
            state.setPlayback(state.watch(), {}, error.code());
        }
    }
    void pollSessions(std::stop_token stop) {
        Manager manager{nullptr};
        Async<Manager> requestManager;
        Async<Properties> properties;
        Sessions found;
        MetadataRequest pending;
        uint64_t watch = 0;
        Tick nextSessions = 0, nextProperties = 0;
        while (!stop.stop_requested()) {
            bool watching;
            uint64_t epoch;
            {
                std::lock_guard guard(mutex);
                watching = state.demand().watch();
                epoch = state.watch();
            }
            if (!watching || watch != epoch) {
                watch = epoch;
                properties.cancel();
                requestManager.cancel();
                manager = nullptr;
                found.clear();
                pending = {};
                nextSessions = nextProperties = 0;
                if (!watching) {
                    std::unique_lock guard(mutex);
                    wake.wait(guard, stop, [this] { return state.demand().watch(); });
                    continue;
                }
            }
            auto now = GetTickCount64();
            if (requestManager || now >= nextSessions) {
                try {
                    if (!manager) {
                        if (!requestManager) requestManager.start(Manager::RequestAsync(), now);
                        if (auto result = requestManager.poll(now)) manager = std::move(*result);
                    }
                    if (manager) {
                        found.discover(manager);
                        nextSessions = GetTickCount64() + 250;
                        std::lock_guard guard(mutex);
                        state.setPlayback(watch, found.playback);
                    }
                } catch (const hresult_error& error) {
                    requestManager.cancel();
                    manager = nullptr;
                    found.clear();
                    nextSessions = GetTickCount64() + retryDelay;
                    std::lock_guard guard(mutex);
                    state.setPlayback(watch, {}, error.code());
                }
            }
            MetadataRequest target;
            {
                std::lock_guard guard(mutex);
                target = state.metadata();
            }
            if (pending != target) {
                properties.cancel();
                pending = target;
                nextProperties = 0;
            }
            now = GetTickCount64();
            if (target.session && target.session == found.playback.session(target.player) &&
                (properties || now >= nextProperties) && !stop.stop_requested()) {
                try {
                    if (!properties) properties.start(found.active[index(target.player)].TryGetMediaPropertiesAsync(), now);
                    if (auto info = properties.poll(now)) {
                        auto title = *info ? to_string(info->Title()) : std::string{};
                        auto artist = *info ? to_string(info->Artist()) : std::string{};
                        nextProperties = now + 650;
                        std::lock_guard guard(mutex);
                        state.setMetadata(target, std::move(title), std::move(artist));
                    }
                } catch (const hresult_error& error) {
                    properties.cancel();
                    nextProperties = now + retryDelay;
                    std::lock_guard guard(mutex);
                    state.setMetadata(target, {}, {}, error.code());
                }
            }
            Sleep(50);
        }
    }

    void runCapture(std::stop_token stop) {
        try {
            Apartment apartment;
            pollCapture(stop);
        } catch (const hresult_error& error) {
            std::lock_guard guard(mutex);
            const auto request = state.capture();
            std::string bands;
            state.setCapture(request, request.playback.choose({true, true}), false, false, bands, {}, error.code());
        }
    }
    void pollCapture(std::stop_token stop) {
        std::array<Input, 2> inputs;
        Selection selection;
        Playback previous;
        uint64_t epoch = 0;
        Tick nextRoots = 0;
        HRESULT scanError = S_OK;
        std::string bands;
        std::array<float, 3> levels{};
        while (!stop.stop_requested()) {
            CaptureRequest request;
            {
                std::lock_guard guard(mutex);
                request = state.capture();
            }
            if (!request.demand.capture() || request.epoch != epoch) {
                epoch = request.epoch;
                inputs = {};
                selection = {};
                previous = {};
                nextRoots = 0;
                scanError = S_OK;
                if (!request.demand.capture()) {
                    std::unique_lock guard(mutex);
                    wake.wait(guard, stop, [this] { return state.demand().capture(); });
                    continue;
                }
            }
            const auto& playback = request.playback;
            const auto now = GetTickCount64();
            if (previous.sessions != playback.sessions) {
                previous = playback;
                nextRoots = 0;
            }
            for (auto player : players) {
                auto& input = inputs[index(player)];
                if (!playback.session(player)) input.setRoot(0, false);
                else if (input.loop && !input.loop->alive()) {
                    input.setRoot(0, true);
                    nextRoots = 0;
                }
            }
            const bool playing = playback.sessions[0] || playback.sessions[1];
            if (playing && now >= nextRoots) {
                nextRoots = now + 650;
                try {
                    const auto roots = playerRoots(playback, {inputs[0].pid, inputs[1].pid});
                    for (auto player : players)
                        inputs[index(player)].setRoot(roots[index(player)], playback.session(player) != 0);
                    scanError = S_OK;
                } catch (const hresult_error& error) {
                    scanError = error.code();
                }
            }
            std::array<bool, 2> received{};
            for (auto player : players) received[index(player)] = inputs[index(player)].poll(now);
            const auto owner = selection.choose(playback, {inputs[0].probe, inputs[1].probe}, now);
            const bool signal = owner != Player::None && inputs[index(owner)].probe.signal.recent(now);
            const bool newFrame = signal && received[index(owner)];
            if (newFrame) inputs[index(owner)].loop->analyze(request.demand.visual ? &bands : nullptr,
                                                           request.demand.meters ? &levels : nullptr);
            auto error = S_OK;
            if (playing) {
                if (owner == Player::None) error = noProcess;
                else error = inputs[index(owner)].error;
                if (!error && scanError) error = scanError;
            }
            {
                std::lock_guard guard(mutex);
                const auto pid = owner == Player::None ? 0 : inputs[index(owner)].pid;
                state.setCapture(request, owner, signal, newFrame, bands, levels, error, pid);
            }
            Sleep(playing ? 28 : 75);
        }
    }
};

} // namespace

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
} // namespace fluidly
