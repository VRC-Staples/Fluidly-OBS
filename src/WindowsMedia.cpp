// SPDX-License-Identifier: GPL-2.0-or-later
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
#include "Players.h"
#include "Endpoint.h"
#include "ObsInput.h"
#include "TrackFile.h"
#include <obs.h>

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

using SessionsByPlayer = Slots<Session>;

struct Sessions {
    SessionsByPlayer active{nullptr, nullptr, nullptr};
    Slots<hstring> sources;
    Playback playback;
    uint64_t serial = 0;

    void discover(const Manager& manager, const Route& route) {
        SessionsByPlayer next{nullptr, nullptr, nullptr};
        Slots<hstring> ids;
        unsigned matches = 0;
        Playback found;
        Session current{nullptr};
        hstring currentId;
        try {
            current = manager.GetCurrentSession();
            if (current) currentId = current.SourceAppUserModelId();
        } catch (const hresult_error&) {
            // The global session is only a startup hint, not a playback prerequisite.
        }
        auto consider = [&](const Session& session) {
            auto id = session.SourceAppUserModelId();
            const auto [player, exe] = identify(route, id.c_str(), session == current);
            if (player == Player::None) return;
            const auto info = session.GetPlaybackInfo();
            if (!info || info.PlaybackStatus() != Status::Playing) return;
            ++matches;
            const auto i = index(player);
            const bool preferred = session == current;
            if (preferred || !_wcsicmp(id.c_str(), currentId.c_str())) found.preferred = player;
            if (!next[i] || preferred || (next[i] != current && session == active[i])) {
                next[i] = session;
                ids[i] = std::move(id);
                if (player == Player::Other) found.otherExe = exe;
            }
        };
        if (route.mode == "windows") {
            if (current) consider(current);
        } else {
            for (const auto& session : manager.GetSessions()) {
                try { consider(session); }
                catch (const hresult_error&) { /* Session ended during enumeration. */ }
            }
            // Browser process audio may mix several tabs. Do not pick an arbitrary title.
            if (route.mode == "browser" && matches > 1) {
                clear();
                return;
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
        active.fill(nullptr);
        sources = {};
        playback = {};
    }
};

template<typename Visit>
void enumerateProcesses(Visit visit) {
    const auto raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) throw_last_error();
    handle snapshot(raw);
    DWORD session;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) throw_last_error();
    PROCESSENTRY32W entry{sizeof entry};
    if (!Process32FirstW(snapshot.get(), &entry)) throw_last_error();
    do {
        DWORD sid;
        if (entry.th32ProcessID != GetCurrentProcessId() && ProcessIdToSessionId(entry.th32ProcessID, &sid) && sid == session)
            visit(entry);
    } while (Process32NextW(snapshot.get(), &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) throw_last_error();
}

using Roots = Slots<DWORD>;

// Match only the selected executable in our Windows session. Child processes
// are already covered by process-tree loopback. Prefer the previous live root.
Roots playerRoots(const Playback& playback, const Roots& previous) {
    Slots<std::vector<std::pair<DWORD, DWORD>>> processes;
    const Slots<const wchar_t*> names{L"Spotify.exe", L"spotifast.exe", playback.otherExe};
    enumerateProcesses([&](const PROCESSENTRY32W& entry) {
        for (size_t i = 0; i < names.size(); ++i)
            if (playback.sessions[i] && names[i] && !_wcsicmp(entry.szExeFile, names[i]))
                processes[i].emplace_back(entry.th32ProcessID, entry.th32ParentProcessID);
    });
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
        for (int i = 0; i < 32; ++i) {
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
    const Route route;
    std::jthread sessions, capture;
    explicit Reader(const Route& input) : route(input) {
        if (route.hasTrack())
            sessions = std::jthread([this](std::stop_token stop) { runSessions(stop); });
        if (route.hasAudio())
            capture = std::jthread([this](std::stop_token stop) { runCapture(stop); });
    }
    void delay(std::stop_token stop, unsigned ms) {
        std::unique_lock guard(mutex);
        wake.wait_for(guard, stop, std::chrono::milliseconds(ms), [] { return false; });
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
            if (route.mode == "file") {
                TrackFile file(route.target);
                std::string title, artist;
                uint64_t watch = 0;
                while (!stop.stop_requested()) {
                    std::unique_lock guard(mutex);
                    wake.wait(guard, stop, [this] { return state.demand().metadata; });
                    if (stop.stop_requested()) return;
                    const auto epoch = state.watch();
                    guard.unlock();
                    if (file.poll(title, artist) || epoch != watch) {
                        std::lock_guard publish(mutex);
                        state.setFile(epoch, title, artist);
                        watch = epoch;
                    }
                    delay(stop, 500);
                }
            } else pollSessions(stop);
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
                        found.discover(manager, route);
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
                        if (!safeText(title) || !safeText(artist)) {
                            title.clear();
                            artist.clear();
                        }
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
            delay(stop, 50);
        }
    }

    void runCapture(std::stop_token stop) {
        try {
            Apartment apartment;
            if (route.mode == "device") pollExternal<Endpoint>(stop);
            else if (route.mode == "obs") pollExternal<ObsInput>(stop);
            else pollCapture(stop);
        } catch (const hresult_error& error) {
            std::lock_guard guard(mutex);
            const auto request = state.capture();
            std::string bands;
            state.setCapture(request, request.playback.choose(allPlayers), false, false, bands, {}, error.code());
        }
    }
    template<class InputType>
    void pollExternal(std::stop_token stop) {
        std::string bands;
        std::array<float, 3> levels{};
        while (!stop.stop_requested()) {
            std::unique_lock guard(mutex);
            wake.wait(guard, stop, [this] { return state.demand().capture(); });
            if (stop.stop_requested()) return;
            const auto epoch = state.capture().epoch;
            guard.unlock();
            InputType input(route.target);
            Spectrum spectrum;
            std::optional<Tick> last;
            while (!stop.stop_requested()) {
                guard.lock();
                const auto request = state.capture();
                guard.unlock();
                if (request.epoch != epoch) break;
                const auto now = GetTickCount64();
                const bool received = input.poll(now, spectrum);
                if (received) {
                    last = now;
                    spectrum.analyze(request.demand.visual ? &bands : nullptr, request.demand.meters ? &levels : nullptr);
                }
                const bool fresh = !input.error() && last && now - *last < Signal::gap;
                guard.lock();
                state.setCapture(request, Player::Other, fresh, received, bands, levels, input.error());
                guard.unlock();
                delay(stop, 28);
            }
        }
    }
    void pollCapture(std::stop_token stop) {
        Slots<Input> inputs;
        const bool direct = route.mode == "chrome" || route.mode == "app";
        const auto exe = direct ? to_hstring(route.mode == "chrome" ? "chrome.exe" : route.target) : hstring{};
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
            auto playback = request.playback;
            if (direct) {
                playback.sessions[index(Player::Other)] = 1;
                playback.otherExe = exe.c_str();
            }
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
            const bool playing = playback.choose(allPlayers) != Player::None;
            if (playing && now >= nextRoots) {
                nextRoots = now + 650;
                try {
                    Roots previousRoots{};
                    for (auto player : players) previousRoots[index(player)] = inputs[index(player)].pid;
                    const auto roots = playerRoots(playback, previousRoots);
                    for (auto player : players)
                        inputs[index(player)].setRoot(roots[index(player)], playback.session(player) != 0);
                    scanError = S_OK;
                } catch (const hresult_error& error) {
                    scanError = error.code();
                }
            }
            Slots<bool> received{};
            Slots<Probe> probes{};
            for (auto player : players) {
                const auto i = index(player);
                received[i] = inputs[i].poll(now);
                probes[i] = inputs[i].probe;
            }
            const auto owner = selection.choose(playback, probes, now);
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
            delay(stop, playing ? 28 : 75);
        }
    }
};

} // namespace

Choices applications() {
    Choices choices;
    try {
        enumerateProcesses([&](const PROCESSENTRY32W& entry) {
            auto name = winrt::to_string(winrt::hstring(entry.szExeFile));
            choices.emplace_back(name, name);
        });
        std::sort(choices.begin(), choices.end());
        choices.erase(std::unique(choices.begin(), choices.end()), choices.end());
    } catch (const hresult_error&) { choices.clear(); }
    return choices;
}

std::shared_ptr<Media> Media::acquire(const Route& route) {
    static std::mutex lock;
    static std::map<Route, std::weak_ptr<Media>> readers;
    std::lock_guard guard(lock);
    std::erase_if(readers, [](const auto& entry) { return entry.second.expired(); });
    auto& shared = readers[route];
    auto worker = shared.lock();
    if (!worker) {
        worker = std::shared_ptr<Reader>(new Reader(route), [](Reader *reader) {
            // Never join the capture thread from the render thread while it
            // holds OBS locks needed for callback removal.
            reader->sessions.request_stop();
            reader->capture.request_stop();
            if (obs_initialized())
                obs_queue_task(OBS_TASK_DESTROY, [](void* p) { delete static_cast<Reader*>(p); }, reader, false);
            else delete reader;
        });
        shared = worker;
    }
    return worker;
}
} // namespace fluidly
