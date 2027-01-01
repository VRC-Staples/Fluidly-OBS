// SPDX-License-Identifier: GPL-2.0-or-later
#include "InputControls.h"
#include "Endpoint.h"
#include "ObsInput.h"
#include <algorithm>
#include <cstring>

namespace fluidly {
namespace {
struct Option { const char* value; const char* label; };
obs_property_t* list(obs_properties_t* props, const char* key, const char* label, std::initializer_list<Option> options) {
    auto* item = obs_properties_add_list(props, key, label, OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    for (const auto& option : options) obs_property_list_add_string(item, option.label, option.value);
    return item;
}
void targets(obs_properties_t* props, obs_data_t* current, const char* key, const char* label,
             const char* empty, const Choices& choices) {
    auto* item = list(props, key, label, {{"", empty}});
    const std::string_view saved = current ? obs_data_get_string(current, key) : "";
    bool missing = !saved.empty();
    for (const auto& [id, name] : choices) {
        obs_property_list_add_string(item, name.c_str(), id.c_str());
        if (saved == id) missing = false;
    }
    // Preserve offline selections on property-sheet open, never retarget silently.
    if (missing) obs_property_list_add_string(item, "Unavailable", saved.data());
}
bool visibility(obs_properties_t* root, obs_property_t*, obs_data_t* settings) {
    bool changed = false;
    auto show = [&](const char* key, bool enabled) {
        auto* item = obs_properties_get(root, key);
        if (obs_property_visible(item) != enabled) {
            obs_property_set_visible(item, enabled);
            changed = true;
        }
    };
    if (obs_properties_get(root, "audio_source")) {
        const auto mode = std::string_view(obs_data_get_string(settings, "audio_source"));
        show("output_device", mode == "device");
        show("input_uuid", mode == "obs");
        show("application", mode == "app");
        show("chrome_notice", mode == "chrome");
    } else {
        const auto mode = std::string_view(obs_data_get_string(settings, "track_source"));
        show("visualizer_uuid", mode == "follow" || obs_data_get_bool(settings, "showMeter"));
        show("media_browser", mode == "browser");
        show("session_notice", mode == "browser" || mode == "windows");
        show("manual_title", mode == "manual");
        show("manual_artist", mode == "manual");
        show("track_file", mode == "file");
        show("file_notice", mode == "file");
        show("fallback_text", !std::strcmp(obs_data_get_string(settings, "missing_track"), "custom"));
    }
    return changed;
}
}

void inputDefaults(obs_data_t* s, bool visual) {
    if (visual) obs_data_set_default_string(s, "audio_source", "auto");
    else {
        obs_data_set_default_string(s, "track_source", "follow");
        obs_data_set_default_string(s, "media_browser", "chrome");
        obs_data_set_default_string(s, "missing_track", "hide");
    }
}

Route audioRoute(obs_data_t* s) {
    Route route{obs_data_get_string(s, "audio_source")};
    if (route.mode == "app") route.target = obs_data_get_string(s, "application");
    if (route.mode == "device") route.target = obs_data_get_string(s, "output_device");
    if (route.mode == "obs") route.target = obs_data_get_string(s, "input_uuid");
    return route;
}
Route trackRoute(obs_data_t* s) {
    Route route{obs_data_get_string(s, "track_source")};
    if (route.mode == "browser") route.target = obs_data_get_string(s, "media_browser");
    if (route.mode == "file") route.target = obs_data_get_string(s, "track_file");
    return route;
}

void inputProperties(obs_properties_t* props, obs_data_t* current, bool visual) {
    if (visual) {
        auto* source = list(props, "audio_source", "Audio source", {
            {"auto", "Automatic"}, {"spotify", "Spotify"}, {"spotifast", "Spotifast"},
            {"chrome", "Chrome"}, {"device", "System audio"}, {"obs", "OBS audio source"}, {"app", "Application"}});
        targets(props, current, "output_device", "Output device", "Windows default", outputDevices());
        targets(props, current, "input_uuid", "OBS source", "Select a source", obsInputs());
        targets(props, current, "application", "Application", "Select an app", applications());
        obs_properties_add_text(props, "chrome_notice", "All audible Chrome tabs can affect motion. To show titles, choose Browser media in Now Playing.", OBS_TEXT_INFO);
        obs_property_set_modified_callback(source, visibility);
    } else {
        auto* source = list(props, "track_source", "Track information", {
            {"follow", "Follow visualizer"}, {"spotify", "Spotify"}, {"spotifast", "Spotifast"},
            {"browser", "Browser media"}, {"windows", "Active Windows session"}, {"manual", "Manual"}, {"file", "Text file"}});
        Choices visualizers;
        obs_enum_sources([](void* data, obs_source_t* input) {
            if (!std::strcmp(obs_source_get_unversioned_id(input), "fluidly_visualizer"))
                static_cast<Choices*>(data)->emplace_back(obs_source_get_uuid(input), obs_source_get_name(input));
            return true;
        }, &visualizers);
        targets(props, current, "visualizer_uuid", "Visualizer", "Automatic", visualizers);
        list(props, "media_browser", "Browser", {{"chrome", "Chrome"}, {"edge", "Edge"}, {"firefox", "Firefox"}, {"brave", "Brave"}});
        obs_properties_add_text(props, "session_notice", "Playback titles can appear on stream. For videos, the second line can be the channel, not the artist.", OBS_TEXT_INFO);
        obs_properties_add_text(props, "manual_title", "Title", OBS_TEXT_DEFAULT);
        obs_properties_add_text(props, "manual_artist", "Artist", OBS_TEXT_DEFAULT);
        obs_properties_add_path(props, "track_file", "Track file", OBS_PATH_FILE, "Text (*.txt)", nullptr);
        obs_properties_add_text(props, "file_notice", "Use a local UTF-8 file. Line 1: title. Line 2: artist.", OBS_TEXT_INFO);
        auto* fallback = list(props, "missing_track", "Missing information", {{"hide", "Hide overlay"}, {"title", "Title only"}, {"custom", "Custom text"}});
        obs_properties_add_text(props, "fallback_text", "Custom text", OBS_TEXT_DEFAULT);
        obs_property_set_modified_callback(source, visibility);
        obs_property_set_modified_callback(fallback, visibility);
    }
    if (current) visibility(props, nullptr, current);
}
}
