#define NOMINMAX
#include "ObsInput.h"
#include "Spectrum.h"
#include <obs.h>
#include <media-io/audio-resampler.h>
#include <windows.h>
#include <atomic>
#include <cstring>
#include <exception>
#include <new>
#include <optional>

namespace fluidly {
namespace {
using Source = std::unique_ptr<obs_source_t, decltype([](obs_source_t* source) { obs_source_release(source); })>;
using WeakSource = std::unique_ptr<obs_weak_source_t, decltype(&obs_weak_source_release)>;
using Resampler = std::unique_ptr<audio_resampler_t, decltype(&audio_resampler_destroy)>;

bool isAudioInput(obs_source_t* source) noexcept {
    return obs_source_get_type(source) == OBS_SOURCE_TYPE_INPUT &&
           (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) && !obs_source_removed(source);
}

Source findInput(const std::string& uuid) noexcept {
    struct Search { const std::string& uuid; obs_source_t* source = nullptr; } search{uuid};
    obs_enum_sources([](void* data, obs_source_t* source) noexcept {
        auto& search = *static_cast<Search*>(data);
        const char* uuid = obs_source_get_uuid(source);
        if (!uuid || search.uuid != uuid || !isAudioInput(source)) return true;
        search.source = obs_source_get_ref(source);
        return false;
    }, &search);
    return Source(search.source);
}

constexpr uint64_t idleMs = 150;
constexpr uint32_t capacity = 4096;

bool idle(uint64_t newer, uint64_t older) noexcept {
    return newer >= older && newer - older >= idleMs;
}

struct Packet {
    float planes[MAX_AUDIO_CHANNELS][capacity];
    uint64_t tick = 0;
    uint32_t frames = 0;
    bool muted = false;
    bool discontinuity = false;

    bool fresh() const noexcept { return muted || frames != 0; }
    void clear() noexcept { frames = 0; muted = discontinuity = false; }
};

struct Capture {
    explicit Capture(uint32_t channels) noexcept : channels(channels) {}

    // One ref belongs to the worker; one to the registration. A weak source can
    // expire before libobs has finished an in-flight audio callback. In that case
    // the source's destroy signal releases the registration after callbacks stop.
    std::atomic<unsigned> refs{2};
    const uint32_t channels;
    SRWLOCK gate = SRWLOCK_INIT;
    Packet packets[2];
    Packet* pending = &packets[0];
    Packet* reading = &packets[1];

    static void release(Capture* capture) noexcept {
        if (capture->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) delete capture;
    }
    static void destroyed(void* data, calldata_t*) noexcept { release(static_cast<Capture*>(data)); }

    static void audio(void* data, obs_source_t*, const audio_data* audio, bool muted) noexcept {
        if (!audio->frames) return;
        auto& capture = *static_cast<Capture*>(data);
        if (!muted)
            for (uint32_t i = 0; i < capture.channels; ++i)
                if (!audio->data[i]) return;
        if (!TryAcquireSRWLockExclusive(&capture.gate)) return;
        auto& packet = *capture.pending;
        const auto tick = GetTickCount64();
        if (muted || packet.muted || (packet.fresh() && idle(tick, packet.tick)) ||
            audio->frames > capacity - packet.frames) {
            packet.frames = 0;
            packet.discontinuity = true;
        }
        packet.tick = tick;
        packet.muted = muted;
        if (!muted) {
            const auto count = std::min(audio->frames, capacity);
            const auto skip = (audio->frames - count) * sizeof(float);
            for (uint32_t i = 0; i < capture.channels; ++i)
                std::memcpy(packet.planes[i] + packet.frames, audio->data[i] + skip, count * sizeof(float));
            packet.frames += count;
        }
        ReleaseSRWLockExclusive(&capture.gate);
    }

    const Packet& take() noexcept {
        reading->clear();
        AcquireSRWLockExclusive(&gate);
        std::swap(pending, reading);
        ReleaseSRWLockExclusive(&gate);
        return *reading;
    }
};
}

std::vector<std::pair<std::string, std::string>> obsInputs() {
    struct Listing {
        std::vector<std::pair<std::string, std::string>> sources;
        std::exception_ptr failure;
    } listing;
    if (obs_initialized()) {
        // libobs enumerates public inputs (and groups), even without audio output.
        obs_enum_sources([](void* data, obs_source_t* source) noexcept {
            if (!isAudioInput(source)) return true;
            auto& listing = *static_cast<Listing*>(data);
            const char* uuid = obs_source_get_uuid(source);
            const char* name = obs_source_get_name(source);
            if (!uuid || !*uuid || !name) return true;
            try {
                listing.sources.emplace_back(uuid, name);
                return true;
            } catch (...) {
                listing.failure = std::current_exception();
                return false;
            }
        }, &listing);
    }
    if (listing.failure) std::rethrow_exception(listing.failure);
    return std::move(listing.sources);
}

struct ObsInput::State {
    explicit State(const std::string& id) : uuid(id) { refresh(GetTickCount64()); }
    ~State() {
        Source source(obs_initialized() ? obs_weak_source_get_source(weak.get()) : nullptr);
        detach(source.get());
    }

    const std::string uuid;
    WeakSource weak{nullptr, obs_weak_source_release};
    Resampler resampler{nullptr, audio_resampler_destroy};
    Capture* capture = nullptr;
    obs_audio_info format{};
    std::optional<uint64_t> lastPacket;
    uint64_t nextSearch = 0;
    int32_t code = S_OK;
    bool clearSpectrum = true;

    void detach(obs_source_t* source) noexcept {
        if (!capture) return;
        if (source) {
            obs_source_remove_audio_capture_callback(source, Capture::audio, capture);
            signal_handler_disconnect(obs_source_get_signal_handler(source), "destroy", Capture::destroyed, capture);
            Capture::release(capture);
        }
        Capture::release(capture);
        capture = nullptr;
        weak.reset();
        nextSearch = 0;
        clearSpectrum = true;
    }

    Source refresh(uint64_t now) noexcept {
        const bool initialized = obs_initialized();
        Source source(initialized ? obs_weak_source_get_source(weak.get()) : nullptr);
        obs_audio_info current{};
        if (!initialized || !obs_get_audio_info(&current)) {
            detach(source.get());
            code = HRESULT_FROM_WIN32(ERROR_NOT_READY);
            return {};
        }
        const auto channels = get_audio_channels(current.speakers);
        if (!channels || current.samples_per_sec < 8000) {
            detach(source.get());
            code = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
            return {};
        }
        if (!source || obs_source_removed(source.get())) {
            detach(source.get());
            source.reset();
            if (!uuid.empty() && now >= nextSearch) {
                nextSearch = now + 250;
                source = findInput(uuid);
            }
            if (!source) {
                code = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
                return {};
            }
        }
        if (capture && (current.samples_per_sec != format.samples_per_sec || current.speakers != format.speakers))
            detach(source.get());
        if (!capture) {
            capture = new (std::nothrow) Capture(channels);
            if (!capture) {
                code = E_OUTOFMEMORY;
                return {};
            }
            format = current;
            weak.reset(obs_source_get_weak_source(source.get()));
            signal_handler_connect(obs_source_get_signal_handler(source.get()), "destroy", Capture::destroyed, capture);
            obs_source_add_audio_capture_callback(source.get(), Capture::audio, capture);
        }
        code = S_OK;
        return source;
    }

    void reset(Spectrum& spectrum) noexcept {
        if (clearSpectrum || lastPacket) spectrum.push(nullptr, Spectrum::rate / 20);
        clearSpectrum = false;
        lastPacket.reset();
        resampler.reset();
    }

    bool poll(uint64_t now, Spectrum& spectrum) noexcept {
        auto source = refresh(now);
        if (clearSpectrum || !source) reset(spectrum);
        if (!source) return false;

        const auto& packet = capture->take();
        const bool fresh = packet.fresh() && !idle(now, packet.tick);
        if (packet.muted || !obs_source_enabled(source.get()) || obs_source_muted(source.get())) {
            reset(spectrum);
            return fresh;
        }
        if (!fresh) {
            if (lastPacket && idle(now, *lastPacket)) reset(spectrum);
            return false;
        }
        if (packet.discontinuity || (lastPacket && idle(packet.tick, *lastPacket))) reset(spectrum);

        if (!resampler) {
            constexpr resample_info target{Spectrum::rate, AUDIO_FORMAT_16BIT, SPEAKERS_STEREO};
            const resample_info input{format.samples_per_sec, AUDIO_FORMAT_FLOAT_PLANAR, format.speakers};
            resampler.reset(audio_resampler_create(&target, &input));
        }
        const uint8_t* input[MAX_AV_PLANES]{};
        for (uint32_t i = 0; i < capture->channels; ++i)
            input[i] = reinterpret_cast<const uint8_t*>(packet.planes[i]);
        uint8_t* output[MAX_AV_PLANES]{};
        uint32_t frames = 0;
        uint64_t offset = 0;
        if (!resampler || !audio_resampler_resample(resampler.get(), output, &frames, &offset, input, packet.frames)) {
            reset(spectrum);
            code = E_FAIL;
            return false;
        }
        spectrum.push(reinterpret_cast<const short*>(output[0]), frames);
        lastPacket = packet.tick;
        return true;
    }
};

ObsInput::ObsInput(const std::string& uuid) : state(std::make_unique<State>(uuid)) {}
ObsInput::~ObsInput() = default;
bool ObsInput::poll(uint64_t now, Spectrum& spectrum) noexcept { return state->poll(now, spectrum); }
int32_t ObsInput::error() const noexcept { return state->code; }
}
