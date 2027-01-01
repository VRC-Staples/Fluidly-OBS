// Exercise the shipping module through the real OBS runtime, without opening a profile.
#include <obs-module.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include "Media.h"
#include "Spectrum.h"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s (line %d)\n", #expr, __LINE__); return 1; } } while (false)

#include "MediaCases.h"
#include "RoutingCases.h"
#include "ObsInputCases.h"
#include "TrackFileCases.h"

int main(int argc, char **argv)
{
    CHECK(obs_startup("en-US", nullptr, nullptr));
    obs_module_t *plugin = nullptr;
    CHECK(argc == 3 || ((argc == 4 || argc == 5) && std::string_view(argv[3]) == "--live"));
    CHECK(obs_open_module(&plugin, argv[1], argv[2]) == MODULE_SUCCESS);
    CHECK(obs_init_module(plugin));
    char *page = obs_find_module_file(plugin, "Fluidly-OBS.html");
    CHECK(page);
    bfree(page);
    auto *visual = obs_get_source_properties("fluidly_visualizer");
    auto *s = obs_get_source_defaults("fluidly_visualizer");
    CHECK(visual && s);
    CHECK(inputPropertiesCases(visual, s, true) == 0);
    CHECK(!obs_data_get_bool(s, "showMeter"));
    CHECK(obs_data_get_bool(s, "audioReact"));
    auto select = [&](const char *key, int index) {
        auto *item = obs_properties_get(visual, key);
        if (!item || obs_property_list_item_count(item) <= size_t(index)) return false;
        obs_data_set_int(s, key, index);
        return obs_property_modified(item, s);
    };
    CHECK(select("preset", 1));
    CHECK(obs_data_get_bool(s, "customColor") && (obs_data_get_int(s, "colorLeft") & 0xffffff) == 0x9b15ff);
    CHECK(select("physics", 13) && obs_data_get_int(s, "lift") == -95);
    CHECK(select("palette", 50) && obs_data_get_int(s, "lift") == -95);
    CHECK(select("lighting", 12) && obs_data_get_int(s, "physics") == 13);
    CHECK(obs_data_get_int(s, "reaction") == 7 && obs_data_get_int(s, "intensity") == 175);
    CHECK(select("reaction", 9) && obs_data_get_int(s, "responseMode") == 2);
    CHECK(obs_data_get_int(s, "path") == 1 && obs_data_get_int(s, "stereoWidth") == 85);
    obs_data_set_int(s, "route3_depth", -42);
    obs_data_set_bool(s, "routing", true);
    obs_properties_apply_settings(visual, s);
    CHECK(select("reaction", 12) && obs_data_get_int(s, "path") == 4 && obs_data_get_int(s, "kickStyle") == 1);
    CHECK(select("reaction", 2) && obs_data_get_int(s, "responseMode") == 1);
    CHECK(obs_data_get_int(s, "kickStyle") == 0 && obs_data_get_int(s, "detector") == 0);
    CHECK(obs_data_get_int(s, "route3_depth") == -42 && obs_data_get_bool(s, "routing"));
    CHECK(select("profile", 1) && obs_data_get_int(s, "quality") == 2);
    obs_data_set_int(s, "lift", -20);
    obs_properties_apply_settings(visual, s);
    CHECK(obs_data_get_int(s, "lift") == -20);
    CHECK(select("physics", 0) && obs_data_get_int(s, "vorticity") == 43);
    CHECK(select("preset", 0) && obs_data_get_int(s, "lighting") == 0 && !obs_data_get_bool(s, "customColor"));
    obs_properties_destroy(visual);
    obs_data_release(s);
    auto *overlay = obs_get_source_properties("fluidly_now_playing");
    CHECK(overlay && obs_property_get_type(obs_properties_get(overlay,"title_font")) == OBS_PROPERTY_FONT);
    CHECK(obs_property_get_type(obs_properties_get(overlay,"artist_font")) == OBS_PROPERTY_FONT);
    CHECK(obs_property_int_min(obs_properties_get(overlay,"overlay_scale")) == 25);
    CHECK(obs_property_int_max(obs_properties_get(overlay,"overlay_scale")) == 200);
    auto *style = obs_get_source_defaults("fluidly_now_playing");
    auto *toggle = obs_properties_get(overlay, "showMeter");
    auto *colors = obs_properties_get(overlay, "meter_colors");
    CHECK(style && toggle && colors && !obs_data_get_bool(style, "showMeter"));
    CHECK(inputPropertiesCases(overlay, style, false) == 0);
    auto *title = obs_data_get_obj(style, "title_font");
    auto *artist = obs_data_get_obj(style, "artist_font");
    CHECK(title && artist);
    CHECK(obs_data_get_int(title, "size") == 44 && obs_data_get_int(artist, "size") == 25);
    obs_data_release(title);
    obs_data_release(artist);
    CHECK(!obs_property_visible(colors));
    CHECK((obs_data_get_int(style, "title_color") & 0xffffff) == 0xffffff);
    CHECK((obs_data_get_int(style, "artist_color") & 0xffffff) == 0xf4f5be);
    for (auto key : {"title_color", "artist_color", "label_color", "bass_color", "mid_color", "treble_color"})
        CHECK(obs_property_get_type(obs_properties_get(overlay, key)) == OBS_PROPERTY_COLOR);
    obs_data_set_int(style, "mid_color", 0xff123abc);
    for (bool show : {true, false, true}) {
        obs_data_set_bool(style, "showMeter", show);
        obs_properties_apply_settings(overlay, style);
        CHECK(obs_property_visible(colors) == show);
        CHECK(obs_data_get_int(style, "mid_color") == 0xff123abc);
    }
    obs_data_release(style);
    obs_properties_destroy(overlay);
    CHECK(obsInputCases() == 0);
    obs_shutdown();
    mediaCases();
    CHECK(routingCases() == 0);
    CHECK(trackFileCases() == 0);
    std::puts("PASS: input switching, browser privacy, simultaneous routes, missing metadata, OBS audio and local files");
    // Single-channel test signals catch swapped ranges and missed stereo channels.
    Spectrum analyzer;
    std::array<float, 3> levels{};
    short pcm[4096]{};
    constexpr int frequencies[] = {94, 984, 6000};
    for (int band = 0; band < 3; ++band) {
        std::fill_n(pcm, 4096, short(0));
        for (int i = 0; i < 2048; ++i)
            pcm[2*i + band % 2] = short(12000 * std::sin(2 * std::numbers::pi * i * frequencies[band] / Spectrum::rate));
        analyzer.push(pcm, 2048);
        analyzer.analyze(nullptr, &levels);
        CHECK(levels[band] > .2f && levels[(band + 1) % 3] < .01f && levels[(band + 2) % 3] < .01f);
    }
    analyzer.push(nullptr, 2048);
    analyzer.analyze(nullptr, &levels);
    CHECK((levels == std::array<float, 3>{}));
    std::puts("PASS: libobs, presets, typography, meter visibility, stereo ranges and silence");
    if (argc >= 4) {
        const fluidly::Route route{argc == 5 ? argv[4] : "auto"};
        CHECK(route.automatic() || route.player());
        auto media = fluidly::Media::acquire(route);
        fluidly::Snapshot track, spectrum, second;
        fluidly::Subscription overlayDemand, visualDemand;
        overlayDemand.set(route, false, true, true);
        bool metered = false;
        for (int i = 0; i < 100 && !metered; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            media->read(track, false);
            metered = !track.title.empty() && *std::max_element(track.levels.begin(), track.levels.end()) > 0;
        }
        CHECK(metered && track.bands.empty());
        visualDemand.set(route, true, false, false);
        int changes = 0;
        std::string last;
        for (int i = 0; i < 100; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            media->read(track, false);
            if (media->read(spectrum, true) && spectrum.bands != last && !spectrum.bands.empty()) {
                ++changes;
                last = spectrum.bands;
            }
        }
        CHECK(!track.title.empty() && !track.artist.empty() && !track.error);
        CHECK(changes > 2 && media->read(second, true) && !second.bands.empty());
        // Stop visual reaction while the independent text overlay stays visible.
        visualDemand.set(route, false, false, false);
        overlayDemand.set(route, false, true, false);
        media->read(spectrum, true);
        // Metadata-only mode follows the Windows session, which may differ
        // from the previously audible player when both apps mirror a track.
        for (int i = 0; i < 100; ++i) {
            media->read(track, false);
            if (!track.title.empty()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        CHECK(spectrum.bands.empty() && !track.title.empty());
        CHECK((track.levels == std::array<float, 3>{}));
        overlayDemand.set(route, false, false, false);
        visualDemand.set(route, true, false, false);
        media->read(track, false);
        CHECK(track.title.empty() && track.artist.empty());
        for (int i = 0; i < 100 && spectrum.bands.empty(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            media->read(spectrum, true);
        }
        CHECK(!spectrum.bands.empty());
        visualDemand.set(route, false, false, false);
        std::printf("PASS: %s: active track, artist and %d changing spectrum frames; independent cursors\n",
                    route.mode.c_str(), changes);
    }
}
