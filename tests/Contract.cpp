// Exercise the shipping module through the real OBS runtime, without opening a profile.
#include <obs-module.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>
#include "Media.h"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s (line %d)\n", #expr, __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    CHECK(obs_startup("en-US", nullptr, nullptr));
    obs_module_t *plugin = nullptr;
    CHECK(argc == 3 || argc == 4);
    CHECK(obs_open_module(&plugin, argv[1], argv[2]) == MODULE_SUCCESS);
    CHECK(obs_init_module(plugin));
    char *page = obs_find_module_file(plugin, "Fluidly-OBS.html");
    CHECK(page);
    bfree(page);
    auto *visual = obs_get_source_properties("fluidly_visualizer");
    auto *s = obs_get_source_defaults("fluidly_visualizer");
    CHECK(visual && s);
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
    CHECK(select("reaction", 2) && obs_data_get_int(s, "responseMode") == 1);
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
    obs_properties_destroy(overlay);
    obs_shutdown();
    std::puts("PASS: libobs module, preset/layer isolation, manual edits, reset and typography");
    if (argc == 4 && std::string_view(argv[3]) == "--live") {
        auto media = fluidly::Media::acquire();
        fluidly::Snapshot track, spectrum, second;
        media->subscribe(false, true);
        media->subscribe(true, true);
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
        media->subscribe(false, false);
        media->subscribe(true, false);
        std::printf("PASS: active track, artist and %d changing spectrum frames; independent cursors\n", changes);
    }
}
