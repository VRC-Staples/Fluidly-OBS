#define NOMINMAX
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include "Endpoint.h"
#include "Spectrum.h"
#include <algorithm>
#include <climits>
#include <cwchar>
#include <optional>

namespace fluidly {
namespace {

using Microsoft::WRL::ComPtr;

constexpr uint64_t defaultCheckMs = 250;
constexpr uint64_t retryMs = 1000;
constexpr uint64_t gapMs = 100;
constexpr unsigned maxPackets = 64;
// 50 ms overwrites the entire 2048-frame Spectrum history.
constexpr unsigned historyFrames = Spectrum::rate / 20;

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct TaskMemFree {
    void operator()(wchar_t* ptr) const noexcept { CoTaskMemFree(ptr); }
};
using DeviceId = std::unique_ptr<wchar_t, TaskMemFree>;

struct Property {
    PROPVARIANT value{};
    ~Property() { PropVariantClear(&value); }
};

HRESULT makeEnumerator(ComPtr<IMMDeviceEnumerator>& enumerator) noexcept {
    return CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                            IID_PPV_ARGS(enumerator.ReleaseAndGetAddressOf()));
}

HRESULT getId(IMMDevice& device, DeviceId& id) noexcept {
    wchar_t* value = nullptr;
    const auto hr = device.GetId(&value);
    id.reset(value);
    return hr;
}

std::string toUtf8(const wchar_t* text) {
    if (!text) return {};
    const auto length = std::wcslen(text);
    if (!length || length > INT_MAX) return {};
    const auto count = static_cast<int>(length);
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, count, nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string value(size, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, count, value.data(), size, nullptr, nullptr))
        return {};
    return value;
}

HRESULT fromUtf8(const std::string& text, std::wstring& value) {
    if (text.empty()) return S_OK;
    if (text.size() > INT_MAX || text.find('\0') != std::string::npos) return E_INVALIDARG;
    const auto count = static_cast<int>(text.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, nullptr, 0);
    if (!size) return HRESULT_FROM_WIN32(GetLastError());
    value.resize(size);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, value.data(), size))
        return HRESULT_FROM_WIN32(GetLastError());
    return S_OK;
}

} // namespace

std::vector<std::pair<std::string, std::string>> outputDevices() {
    Apartment apartment;
    // OBS may already have initialized this thread as MTA; use its apartment.
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return {};
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(makeEnumerator(enumerator))) return {};
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.GetAddressOf()))) return {};
    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) return {};

    std::vector<std::pair<std::string, std::string>> devices;
    devices.reserve(count);
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> device;
        DeviceId id;
        ComPtr<IPropertyStore> properties;
        Property name;
        if (FAILED(collection->Item(index, device.GetAddressOf())) || FAILED(getId(*device.Get(), id)) ||
            FAILED(device->OpenPropertyStore(STGM_READ, properties.GetAddressOf())) ||
            FAILED(properties->GetValue(PKEY_Device_FriendlyName, &name.value)) || name.value.vt != VT_LPWSTR)
            continue; // An endpoint may disappear during enumeration.
        auto key = toUtf8(id.get());
        auto label = toUtf8(name.value.pwszVal);
        if (!key.empty() && !label.empty()) devices.emplace_back(std::move(key), std::move(label));
    }
    return devices;
}

struct Endpoint::Impl {
    explicit Impl(const std::string& id) : idStatus(fromUtf8(id, requested)), status(idStatus) {}
    ~Impl() { close(); }

    std::wstring requested;
    const HRESULT idStatus;
    HRESULT status;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    DeviceId defaultId;
    uint64_t nextCheck = 0;
    std::optional<uint64_t> lastPoll, lastPacket;
    bool discardQueued = false;

    void close() noexcept {
        if (client) client->Stop();
        capture.Reset();
        client.Reset();
        defaultId.reset();
        discardQueued = false;
    }

    void clear(Spectrum& spectrum) noexcept {
        spectrum.push(nullptr, historyFrames);
        lastPacket.reset();
    }

    bool lost(HRESULT hr, uint64_t now, Spectrum& spectrum) noexcept {
        if (lastPacket) clear(spectrum);
        close();
        enumerator.Reset();
        status = hr;
        nextCheck = now + retryMs;
        return false;
    }

    HRESULT refresh(uint64_t now, Spectrum& spectrum) noexcept {
        if (!enumerator) {
            const auto hr = makeEnumerator(enumerator);
            if (FAILED(hr)) return hr;
        }

        ComPtr<IMMDevice> device;
        DeviceId selected;
        if (requested.empty()) {
            auto hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, device.GetAddressOf());
            if (FAILED(hr)) return hr;
            hr = getId(*device.Get(), selected);
            if (FAILED(hr)) return hr;
            nextCheck = now + defaultCheckMs;
            if (defaultId && std::wcscmp(defaultId.get(), selected.get()) == 0) return S_OK;
        } else {
            auto hr = enumerator->GetDevice(requested.c_str(), device.GetAddressOf());
            if (FAILED(hr)) return hr;
            DWORD state = 0;
            hr = device->GetState(&state);
            if (FAILED(hr)) return hr;
            if (state != DEVICE_STATE_ACTIVE) return AUDCLNT_E_DEVICE_INVALIDATED;
        }

        if (lastPacket) clear(spectrum);
        close();
        ComPtr<IAudioClient> nextClient;
        auto hr = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                   reinterpret_cast<void**>(nextClient.GetAddressOf()));
        if (FAILED(hr)) return hr;

        // The shared engine converts mix rates and channel layouts to signed
        // stereo PCM. No render stream or OBS source is opened.
        constexpr WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, Spectrum::rate, Spectrum::rate * 4, 4, 16, 0};
        hr = nextClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, gapMs * 10000, 0, &format, nullptr);
        if (FAILED(hr)) return hr;
        ComPtr<IAudioCaptureClient> nextCapture;
        hr = nextClient->GetService(IID_PPV_ARGS(nextCapture.GetAddressOf()));
        if (FAILED(hr)) return hr;
        hr = nextClient->Start();
        if (FAILED(hr)) return hr;

        client = std::move(nextClient);
        capture = std::move(nextCapture);
        defaultId = std::move(selected);
        return S_OK;
    }

    bool poll(uint64_t now, Spectrum& spectrum) noexcept {
        if (!lastPoll || (lastPacket && now - *lastPacket >= gapMs)) clear(spectrum);
        // Drain without analyzing after a worker stall. Keep discarding across
        // polls if the packet budget runs out before the queue is empty.
        if (capture && lastPoll && now - *lastPoll >= gapMs) discardQueued = true;
        lastPoll = now;
        if (FAILED(idStatus)) return false;
        if ((!client || requested.empty()) && now >= nextCheck) {
            const auto hr = refresh(now, spectrum);
            if (FAILED(hr)) return lost(hr, now, spectrum);
            status = S_OK;
        }
        if (!capture) return false;

        bool received = false;
        for (unsigned packet = 0; packet < maxPackets; ++packet) {
            BYTE* bytes = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            auto hr = capture->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr);
            if (FAILED(hr)) return lost(hr, now, spectrum);
            if (!frames) {
                discardQueued = false;
                break;
            }

            if (!discardQueued) {
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) clear(spectrum);
                const auto count = std::min(frames, historyFrames);
                const auto pcm = flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr :
                    reinterpret_cast<const short*>(bytes) + 2 * static_cast<size_t>(frames - count);
                spectrum.push(pcm, count);
                lastPacket = now;
                received = true;
            }
            hr = capture->ReleaseBuffer(frames);
            if (FAILED(hr)) return lost(hr, now, spectrum);
        }
        return received;
    }
};

Endpoint::Endpoint(const std::string& id) : impl(std::make_unique<Impl>(id)) {}
Endpoint::~Endpoint() = default;
bool Endpoint::poll(uint64_t now, Spectrum& spectrum) noexcept { return impl->poll(now, spectrum); }
int32_t Endpoint::error() const noexcept { return impl->status; }

} // namespace fluidly
