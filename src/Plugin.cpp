// SPDX-License-Identifier: GPL-2.0-or-later
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <obs-module.h>
#include <util/platform.h>
#include "Controls.h"
#include "Media.h"

OBS_DECLARE_MODULE()
OBS_MODULE_AUTHOR("Fluidly contributors")
const char *obs_module_name() { return "Fluidly for OBS"; }
const char *obs_module_description() { return "Local fluid visualizer and now-playing overlay for Windows."; }

namespace {
using Data = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
using Child = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;
Data settings() { return Data(obs_data_create(), obs_data_release); }

Child makeChild(const char *type, obs_data_t *config)
{
    auto id = obs_get_latest_input_type_id(type);
    Child result(id ? obs_source_create_private(id, nullptr, config) : nullptr, obs_source_release);
    if (!result || !(obs_source_get_output_flags(result.get()) & OBS_SOURCE_VIDEO))
        throw std::runtime_error(type);
    return result;
}

struct Source {
    obs_source_t *owner;
    const bool visual;
    bool visible = false;
    std::shared_ptr<fluidly::Media> media = fluidly::Media::acquire();
    fluidly::Snapshot cursor;

    Source(obs_source_t *parent, bool isVisual) : owner(parent), visual(isVisual) {}
    virtual ~Source() { show(false); }
    virtual void update(obs_data_t *) = 0;
    virtual void render() = 0;
    virtual void tick(float seconds, bool changed) = 0;
    virtual void enumerate(obs_source_enum_proc_t visit, void *param) = 0;
    void show(bool value)
    {
        if (visible == value) return;
        visible = value;
        media->subscribe(visual, value);
    }
    void poll(float seconds)
    {
        if (!visible) return;
        auto previous = cursor.error;
        bool changed = media->read(cursor, visual);
        if (cursor.error && previous != cursor.error)
            blog(LOG_WARNING, "[Fluidly] Windows media session or process input unavailable: 0x%08x", unsigned(cursor.error));
        tick(seconds, changed);
    }
};

Child createBrowser()
{
    auto config = settings();
    char *path = obs_module_file("Fluidly-OBS.html");
    if (!path) throw std::runtime_error("Fluidly-OBS.html not found in module data");
    char *absolute = os_get_abs_path_ptr(path);
    bfree(path);
    if (!absolute) throw std::runtime_error("Cannot resolve Fluidly-OBS.html");
    obs_data_set_string(config.get(), "local_file", absolute);
    bfree(absolute);
    obs_data_set_bool(config.get(), "is_local_file", true);
    obs_data_set_int(config.get(), "width", 1920);
    obs_data_set_int(config.get(), "height", 1080);
    obs_data_set_bool(config.get(), "shutdown", true);
    obs_data_set_int(config.get(), "webpage_control_level", 0);
    obs_data_set_string(config.get(), "css", "#dock{display:none!important}body::after{content:'';position:absolute;inset:0;pointer-events:none;background:linear-gradient(0deg,rgba(3,9,22,.88),rgba(3,9,22,.65) 19%,transparent 45%)}");
    return makeChild("browser_source", config.get());
}

struct Visualizer final : Source {
    Child browser = createBrowser();
    calldata_t event{};
    std::string options;
    float resend = 0;
    bool warned = false;
    explicit Visualizer(obs_source_t *parent) : Source(parent, true) {}
    ~Visualizer() override { calldata_free(&event); }
    void update(obs_data_t *s) override
    {
        options = obs_data_get_json_with_defaults(s);
        resend = 0;
    }
    void send(const char *name, const std::string &payload)
    {
        calldata_set_string(&event, "eventName", name);
        calldata_set_string(&event, "jsonString", payload.c_str());
        if (!proc_handler_call(obs_source_get_proc_handler(browser.get()), "javascript_event", &event) && !warned) {
            blog(LOG_WARNING, "[Fluidly] OBS Browser cannot receive JavaScript events");
            warned = true;
        }
    }
    void tick(float seconds, bool changed) override
    {
        // A hidden Browser Source unloads its document. Replay settings after each async load.
        resend -= seconds;
        if (resend <= 0) {
            send("fluidlySettings", options);
            resend = 1;
        }
        if (changed && !cursor.bands.empty()) send("fluidlySpectrum", cursor.bands);
    }
    void render() override { obs_source_video_render(browser.get()); }
    void enumerate(obs_source_enum_proc_t visit, void *param) override { visit(owner, browser.get(), param); }
};

void fontDefault(obs_data_t *s, const char *key, const char *face, int size, int flags)
{
    auto font = settings();
    obs_data_set_string(font.get(), "face", face);
    obs_data_set_int(font.get(), "size", size);
    obs_data_set_int(font.get(), "flags", flags);
    obs_data_set_default_obj(s, key, font.get());
}

struct Line {
    Child text;
    explicit Line(int color) : text(makeChild("text_gdiplus", nullptr))
    {
        auto style = settings();
        obs_data_set_int(style.get(), "color", color);
        obs_source_update(text.get(), style.get());
    }
    void font(obs_data_t *s, const char *key)
    {
        Data font(obs_data_get_obj(s, key), obs_data_release);
        auto style = settings();
        obs_data_set_obj(style.get(), "font", font.get());
        obs_source_update(text.get(), style.get());
    }
    void set(std::string value)
    {
        for (char &c : value) if (static_cast<unsigned char>(c) < 32) c = ' ';
        auto s = settings();
        obs_data_set_string(s.get(), "text", value.c_str());
        obs_source_update(text.get(), s.get());
    }
    float draw(float bottom, float size)
    {
        float width = float(obs_source_get_width(text.get())), height = float(obs_source_get_height(text.get()));
        if (!width || !height) return 0;
        float scale = std::min({size, 1680 / width, 440 / height});
        gs_matrix_push();
        gs_matrix_translate3f(112, bottom - height * scale, 0);
        gs_matrix_scale3f(scale, scale, 1);
        obs_source_video_render(text.get());
        gs_matrix_pop();
        return height * scale;
    }
};

struct Overlay final : Source {
    Line title{0xffffff}, artist{0xf4f5be};
    float scale = 1;
    bool preview = false;
    explicit Overlay(obs_source_t *parent) : Source(parent, false) {}
    void update(obs_data_t *s) override
    {
        title.font(s, "title_font");
        artist.font(s, "artist_font");
        scale = float(obs_data_get_int(s, "overlay_scale")) / 100;
        preview = obs_data_get_bool(s, "preview");
        populate();
    }
    void populate()
    {
        bool sample = preview && cursor.title.empty();
        title.set(sample ? "Fluidly" : cursor.title);
        artist.set(sample ? "Spotify  /  Layout preview" : cursor.artist);
    }
    void tick(float, bool changed) override { if (changed) populate(); }
    void render() override
    {
        if (cursor.title.empty() && !preview) return;
        float h = 0;
        if (!cursor.artist.empty() || (preview && cursor.title.empty())) h = artist.draw(979, scale);
        title.draw(979 - std::max(65 * scale, h), scale);
    }
    void enumerate(obs_source_enum_proc_t visit, void *param) override
    {
        visit(owner, title.text.get(), param);
        visit(owner, artist.text.get(), param);
    }
};

template<class T> void *create(obs_data_t *s, obs_source_t *parent)
{
    try {
        auto source = std::make_unique<T>(parent);
        source->update(s);
        return static_cast<Source *>(source.release());
    } catch (const std::exception &e) {
        blog(LOG_ERROR, "[Fluidly] Cannot initialize source: %s", e.what());
        return nullptr;
    }
}

obs_source_info input(const char *id)
{
    obs_source_info info{};
    info.id = id;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
    info.get_width = [](void *) { return 1920u; };
    info.get_height = [](void *) { return 1080u; };
    info.destroy = [](void *p) { delete static_cast<Source *>(p); };
    info.show = [](void *p) { static_cast<Source *>(p)->show(true); };
    info.hide = [](void *p) { static_cast<Source *>(p)->show(false); };
    info.update = [](void *p, obs_data_t *s) { static_cast<Source *>(p)->update(s); };
    info.video_tick = [](void *p, float dt) { static_cast<Source *>(p)->poll(dt); };
    info.video_render = [](void *p, gs_effect_t *) { static_cast<Source *>(p)->render(); };
    info.enum_active_sources = [](void *p, obs_source_enum_proc_t visit, void *param) {
        static_cast<Source *>(p)->enumerate(visit, param);
    };
    return info;
}
}

bool obs_module_load()
{
    auto visual = input("fluidly_visualizer");
    visual.icon_type = OBS_ICON_TYPE_BROWSER;
    visual.get_name = [](void *) { return "Fluidly Visualizer"; };
    visual.create = create<Visualizer>;
    visual.get_defaults = fluidly_defaults;
    visual.get_properties = [](void *p) {
        Data current(p ? obs_source_get_settings(static_cast<Source *>(p)->owner) : nullptr, obs_data_release);
        return fluidly_properties(current.get());
    };
    obs_register_source(&visual);

    auto overlay = input("fluidly_now_playing");
    overlay.icon_type = OBS_ICON_TYPE_TEXT;
    overlay.get_name = [](void *) { return "Fluidly Now Playing"; };
    overlay.create = create<Overlay>;
    overlay.get_defaults = [](obs_data_t *s) {
        fontDefault(s, "title_font", "Segoe UI", 88, OBS_FONT_BOLD);
        fontDefault(s, "artist_font", "Segoe UI Semibold", 50, 0);
        obs_data_set_default_int(s, "overlay_scale", 100);
    };
    overlay.get_properties = [](void *) {
        auto props = obs_properties_create();
        obs_properties_add_font(props, "title_font", "Title font and size");
        obs_properties_add_font(props, "artist_font", "Artist font and size");
        obs_properties_add_int_slider(props, "overlay_scale", "Overlay size (%)", 25, 200, 1);
        obs_properties_add_bool(props, "preview", "Preview layout when Spotify is idle");
        return props;
    };
    obs_register_source(&overlay);
    return true;
}
