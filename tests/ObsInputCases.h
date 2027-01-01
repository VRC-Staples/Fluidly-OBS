#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <obs.h>
#include <util/platform.h>
#include "ObsInput.h"
#include "Spectrum.h"

inline int obsInputCases() {
    using fluidly::ObsInput;
    using fluidly::obsInputs;
    Spectrum spectrum;
    std::array<float, 3> levels{};
    const auto silent = [&] {
        spectrum.analyze(nullptr, &levels);
        return levels == std::array<float, 3>{};
    };
    {
        ObsInput missing("7bf296e6-bc4b-435c-9a67-704188df5836");
        CHECK(!missing.poll(GetTickCount64(), spectrum) && missing.error() != 0 && silent());
    }

    // Deliberately use a different global rate and surround layout. No output
    // devices, scenes or video are needed for the per-source capture callback.
    const obs_audio_info format{44100, SPEAKERS_5POINT1};
    CHECK(obs_reset_audio(&format));
    obs_source_info info{};
    info.id = "fluidly_contract_synthetic_audio";
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO;
    info.get_name = [](void*) { return "Contract synthetic audio"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* { return source; };
    info.destroy = [](void*) {};
    obs_register_source(&info);
    using Source = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
    Source source(obs_source_create(info.id, "Contract public audio", nullptr, nullptr), obs_source_release);
    Source hidden(obs_source_create_private(info.id, "Contract private audio", nullptr), obs_source_release);
    CHECK(source && hidden);
    const std::string uuid = obs_source_get_uuid(source.get());
    const std::string hiddenUuid = obs_source_get_uuid(hidden.get());
    const auto listsPublicOnly = [&] {
        const auto sources = obsInputs();
        return std::find(sources.begin(), sources.end(), std::pair{uuid, std::string("Contract public audio")}) != sources.end() &&
               std::none_of(sources.begin(), sources.end(), [&](const auto& entry) { return entry.first == hiddenUuid; });
    };
    CHECK(listsPublicOnly());
    obs_source_set_enabled(source.get(), false);
    CHECK(listsPublicOnly());
    obs_source_set_enabled(source.get(), true);
    ObsInput capture(uuid);
    ObsInput privateCapture(hiddenUuid);
    CHECK(!privateCapture.poll(GetTickCount64(), spectrum) && privateCapture.error() != 0);
    CHECK(!capture.poll(GetTickCount64(), spectrum) && capture.error() == 0);

    std::array<std::array<float, 3072>, 6> planes{};
    for (size_t i = 0; i < planes[0].size(); ++i) {
        planes[0][i] = 0.8f * std::sin(2 * std::numbers::pi_v<float> * 94 * i / format.samples_per_sec);
        planes[5][i] = 0.8f * std::sin(2 * std::numbers::pi_v<float> * 984 * i / format.samples_per_sec);
    }
    obs_source_audio audio{};
    audio.frames = static_cast<uint32_t>(planes[0].size());
    audio.speakers = format.speakers;
    audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
    audio.samples_per_sec = format.samples_per_sec;
    for (size_t i = 0; i < planes.size(); ++i)
        audio.data[i] = reinterpret_cast<const uint8_t*>(planes[i].data());
    const auto send = [&](obs_source_t* from) {
        audio.timestamp = os_gettime_ns();
        obs_source_output_audio(from, &audio);
    };
    send(hidden.get());
    CHECK(!privateCapture.poll(GetTickCount64(), spectrum) && !capture.poll(GetTickCount64(), spectrum) && silent());
    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && capture.error() == 0);
    spectrum.analyze(nullptr, &levels);
    CHECK(levels[0] > .1f && levels[1] > .1f && levels[2] < .01f);
    CHECK(!capture.poll(GetTickCount64(), spectrum));

    obs_source_set_muted(source.get(), true);
    CHECK(!capture.poll(GetTickCount64(), spectrum) && silent());
    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && capture.error() == 0 && silent());
    obs_source_set_muted(source.get(), false);
    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && !silent());
    CHECK(!capture.poll(GetTickCount64() + 200, spectrum) && silent());

    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && !silent());
    obs_source_set_enabled(source.get(), false);
    CHECK(!capture.poll(GetTickCount64(), spectrum) && silent());
    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && capture.error() == 0 && silent());
    obs_source_set_enabled(source.get(), true);
    send(source.get());
    CHECK(capture.poll(GetTickCount64(), spectrum) && !silent());

    // A removed source can still emit audio while other OBS objects hold it.
    obs_source_remove(source.get());
    send(source.get());
    CHECK(!capture.poll(GetTickCount64(), spectrum) && capture.error() != 0 && silent());
    CHECK(std::ranges::none_of(obsInputs(), [&](const auto& entry) { return entry.first == uuid; }));

    Source transient(obs_source_create(info.id, "Contract transient audio", nullptr, nullptr), obs_source_release);
    CHECK(transient);
    ObsInput disappearing(obs_source_get_uuid(transient.get()));
    send(transient.get());
    CHECK(disappearing.poll(GetTickCount64(), spectrum) && !silent());
    transient.reset();
    CHECK(!disappearing.poll(GetTickCount64(), spectrum) && disappearing.error() != 0 && silent());
    return 0;
}
