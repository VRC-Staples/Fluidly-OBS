// SPDX-License-Identifier: GPL-2.0-or-later
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <obs-module.h>
#include <graphics/vec4.h>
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

// OBS colors store red in the low byte. Keep the original canvas colors.
constexpr uint32_t barDefaults[] = {0xffdef369, 0xffffbb87, 0xffffa3e9};
constexpr const char *barKeys[] = {"bass_color", "mid_color", "treble_color"};
constexpr const char *barNames[] = {"Bass", "Mid", "Treble"};
constexpr auto overlayId = "fluidly_now_playing";
std::atomic<uint64_t> meterRevision{1};

struct Meter {
    Child labels{nullptr, obs_source_release};
    uint32_t colors[3]{};
    float widths[3]{};
    float gain = 1, idle = 0;
    uint64_t revision = 0;
    bool covered = false;

    void style(obs_data_t *s, bool visual)
    {
        gain = visual ? float(obs_data_get_int(s, "inputGain")) / 100 : 1;
        for (size_t i = 0; i < 3; ++i)
            colors[i] = visual ? barDefaults[i] : uint32_t(obs_data_get_int(s, barKeys[i]));
        auto style = settings();
        obs_data_set_int(style.get(), "color", visual ? 0xffffff : obs_data_get_int(s, "label_color") & 0xffffff);
        if (!labels) {
            auto font = settings();
            obs_data_set_string(font.get(), "face", "Segoe UI Semibold");
            obs_data_set_int(font.get(), "size", 32);
            obs_data_set_obj(style.get(), "font", font.get());
            obs_data_set_string(style.get(), "text", "Bass\nMid\nTreble");
            labels = makeChild("text_gdiplus", style.get());
        } else {
            obs_source_update(labels.get(), style.get());
        }
    }

    void tick(float dt, const fluidly::Snapshot &frame, bool fresh)
    {
        idle = fresh ? 0 : idle + dt;
        const float blend = std::min(1.f, dt / .065f);
        for (size_t i = 0; i < 3; ++i) {
            float target = std::min(1.f, frame.levels[i] * gain) * 240;
            widths[i] = idle >= .25f ? 0 : widths[i] + (target - widths[i]) * blend;
        }
    }

    static void rect(float x, float y, int w, int h, uint32_t color)
    {
        if (!w) return;
        gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_SOLID);
        vec4 rgba;
        vec4_from_rgba(&rgba, color);
        gs_effect_set_vec4(gs_effect_get_param_by_name(effect, "color"), &rgba);
        gs_matrix_push();
        gs_matrix_translate3f(x, y, 0);
        while (gs_effect_loop(effect, "Solid")) gs_draw_sprite(nullptr, 0, w, h);
        gs_matrix_pop();
    }

    void draw() const
    {
        if (covered) return;
        rect(1460, 54, 383, 138, 0xff201007);
        for (size_t i = 0; i < 3; ++i)
            rect(1579, 81 + i * 36.f, int(widths[i] + .5f), 12, colors[i] | 0xff000000);
        auto w = obs_source_get_width(labels.get()), h = obs_source_get_height(labels.get());
        if (w && h) {
            gs_matrix_push();
            gs_matrix_translate3f(1484, 69, 0);
            gs_matrix_scale3f(std::min(85.f / w, 108.f / h), 108.f / h, 1);
            obs_source_video_render(labels.get());
            gs_matrix_pop();
        }
    }
};

struct Source {
    obs_source_t *owner;
    const bool visual;
    bool visible = false;
    std::unique_ptr<Meter> meter;
    std::mutex childMutex;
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
        media->subscribe(visual ? fluidly::Feed::Visualizer : fluidly::Feed::Metadata, value);
        if (meter) {
            media->subscribe(fluidly::Feed::Meters, value);
            ++meterRevision;
        }
    }
    void configure(obs_data_t *s)
    {
        update(s);
        const bool enabled = obs_data_get_bool(s, "showMeter");
        if (enabled == bool(meter)) {
            if (meter) meter->style(s, visual);
            return;
        }
        std::unique_ptr<Meter> next;
        if (enabled) {
            next = std::make_unique<Meter>();
            next->style(s, visual);
            obs_source_add_active_child(owner, next->labels.get());
        } else {
            obs_source_remove_active_child(owner, meter->labels.get());
        }
        {
            std::lock_guard lock(childMutex);
            meter.swap(next);
        }
        if (visible) {
            media->subscribe(fluidly::Feed::Meters, enabled);
            ++meterRevision;
        }
    }

    // OBS can enumerate children off the video thread during a scene change.
    // Retain the label across the callback without holding our lock in OBS.
    void enumerateMeter(obs_source_enum_proc_t visit, void *param)
    {
        Child labels(nullptr, obs_source_release);
        {
            std::lock_guard lock(childMutex);
            if (meter) labels.reset(obs_source_get_ref(meter->labels.get()));
        }
        if (labels) visit(owner, labels.get(), param);
    }

    // Only suppress the older Visualizer meter in a scene with an enabled overlay.
    // A different scene open in Studio Mode must not claim this panel.
    bool overlayInScene() const
    {
        struct Match {
            obs_source_t *owner;
            bool found = false, overlay = false;
        } match{owner};
        obs_enum_scenes([](void *data, obs_source_t *scene) {
            if (!obs_source_showing(scene)) return true;
            auto &m = *static_cast<Match *>(data);
            m.found = m.overlay = false;
            obs_source_enum_active_tree(scene, [](obs_source_t *, obs_source_t *child, void *data) {
                auto &m = *static_cast<Match *>(data);
                if (child == m.owner) m.found = true;
                if (std::strcmp(obs_source_get_id(child), overlayId) == 0) {
                    auto *overlay = static_cast<Source *>(obs_obj_get_data(child));
                    if (overlay && overlay->meter) m.overlay = true;
                }
            }, data);
            return !(m.found && m.overlay);
        }, &match);
        return match.found && match.overlay;
    }
    void poll(float seconds)
    {
        if (!visible) return;
        auto previous = cursor.error;
        const auto frame = cursor.frame;
        bool changed = media->read(cursor, visual);
        if (meter) {
            const auto revision = meterRevision.load();
            if (visual && meter->revision != revision) {
                meter->revision = revision;
                meter->covered = overlayInScene();
            }
            meter->tick(seconds, cursor, frame != cursor.frame);
        }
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

constexpr float textInset = 40;

struct Line {
    Child text;
    Line() : text(makeChild("text_gdiplus", nullptr)) {}
    void font(obs_data_t *s, const char *key, const char *color)
    {
        Data font(obs_data_get_obj(s, key), obs_data_release);
        auto style = settings();
        obs_data_set_obj(style.get(), "font", font.get());
        obs_data_set_int(style.get(), "color", obs_data_get_int(s, color) & 0xffffff);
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
        gs_matrix_translate3f(textInset, bottom - height * scale, 0);
        gs_matrix_scale3f(scale, scale, 1);
        obs_source_video_render(text.get());
        gs_matrix_pop();
        return height * scale;
    }
};

struct Overlay final : Source {
    Line title, artist;
    float scale = 1;
    bool preview = false;
    explicit Overlay(obs_source_t *parent) : Source(parent, false) {}
    void update(obs_data_t *s) override
    {
        title.font(s, "title_font", "title_color");
        artist.font(s, "artist_font", "artist_color");
        scale = float(obs_data_get_int(s, "overlay_scale")) / 100;
        preview = obs_data_get_bool(s, "preview");
        populate();
    }
    void populate()
    {
        bool sample = preview && cursor.title.empty();
        title.set(sample ? "Fluidly" : cursor.title);
        artist.set(sample ? "Layout preview" : cursor.artist);
    }
    void tick(float, bool changed) override { if (changed) populate(); }
    void render() override
    {
        if (cursor.title.empty() && !preview) return;
        float bottom = 1080 - textInset;
        if (!cursor.artist.empty() || (preview && cursor.title.empty()))
            bottom -= artist.draw(bottom, scale);
        title.draw(bottom, scale);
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
        source->configure(s);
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
    info.update = [](void *p, obs_data_t *s) {
        try {
            static_cast<Source *>(p)->configure(s);
        } catch (const std::exception &e) {
            blog(LOG_ERROR, "[Fluidly] Cannot update source: %s", e.what());
        }
    };
    info.video_tick = [](void *p, float dt) { static_cast<Source *>(p)->poll(dt); };
    info.video_render = [](void *p, gs_effect_t *) {
        auto &source = *static_cast<Source *>(p);
        source.render();
        if (source.meter) source.meter->draw();
    };
    info.enum_active_sources = [](void *p, obs_source_enum_proc_t visit, void *param) {
        auto &source = *static_cast<Source *>(p);
        source.enumerate(visit, param);
        source.enumerateMeter(visit, param);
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

    auto overlay = input(overlayId);
    overlay.icon_type = OBS_ICON_TYPE_TEXT;
    overlay.get_name = [](void *) { return "Fluidly Now Playing"; };
    overlay.create = create<Overlay>;
    overlay.get_defaults = [](obs_data_t *s) {
        fontDefault(s, "title_font", "Segoe UI", 44, OBS_FONT_BOLD);
        fontDefault(s, "artist_font", "Segoe UI Semibold", 25, 0);
        obs_data_set_default_int(s, "overlay_scale", 100);
        obs_data_set_default_int(s, "title_color", 0xffffffff);
        obs_data_set_default_int(s, "artist_color", 0xfff4f5be);
        obs_data_set_default_bool(s, "showMeter", false);
        obs_data_set_default_int(s, "label_color", 0xffffffff);
        for (size_t i = 0; i < 3; ++i) obs_data_set_default_int(s, barKeys[i], barDefaults[i]);
    };
    overlay.get_properties = [](void *) {
        auto props = obs_properties_create();
        auto text = obs_properties_create();
        obs_properties_add_font(text, "title_font", "Title font and size");
        obs_properties_add_color(text, "title_color", "Title color");
        obs_properties_add_font(text, "artist_font", "Artist font and size");
        obs_properties_add_color(text, "artist_color", "Artist color");
        obs_properties_add_int_slider(text, "overlay_scale", "Overlay size (%)", 25, 200, 1);
        obs_properties_add_bool(text, "preview", "Preview when paused");
        obs_properties_add_group(props, "track", "Track", OBS_GROUP_NORMAL, text);
        auto toggle = obs_properties_add_bool(props, "showMeter", "Show audio meters");
        auto colors = obs_properties_create();
        for (size_t i = 0; i < 3; ++i) obs_properties_add_color(colors, barKeys[i], barNames[i]);
        obs_properties_add_color(colors, "label_color", "Labels");
        auto group = obs_properties_add_group(props, "meter_colors", "Meter colors", OBS_GROUP_NORMAL, colors);
        obs_property_set_visible(group, false);
        obs_property_set_modified_callback(toggle, [](obs_properties_t *root, obs_property_t *, obs_data_t *s) {
            auto group = obs_properties_get(root, "meter_colors");
            const bool enabled = obs_data_get_bool(s, "showMeter");
            if (obs_property_visible(group) == enabled) return false;
            obs_property_set_visible(group, enabled);
            return true;
        });
        return props;
    };
    obs_register_source(&overlay);
    return true;
}
