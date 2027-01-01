#include "Controls.h"
#include "InputControls.h"

#include <array>
#include <cstddef>
#include <span>

namespace {

enum class Kind { boolean, slider, color, path, combo };

struct Option {
    const char *label;
    long long value;
};

struct Field {
    const char *key;
    const char *label;
    Kind kind;
    long long number = 0;
    const char *path = "";
    int min = 0;
    int max = 0;
    std::span<const Option> options{};
};

struct Section {
    const char *key;
    const char *label;
    std::span<const Field *const> fields;
    bool route;
};

struct Assignment {
    const Field &field;
    long long value;
};

using Preset = std::span<const Assignment>;

struct Selector {
    const Field &field;
    std::span<const Preset> presets;
    std::size_t lookOffset = 0;
    std::size_t lookLength = 0;
};

#include "FluidlySettings.inc"

struct Selection {
    const Selector *selector;
    long long last;
};

using Selections = std::array<Selection, std::size(selectors)>;

void add_field(obs_properties_t *group, const Field &field)
{
    switch (field.kind) {
    case Kind::boolean:
        obs_properties_add_bool(group, field.key, field.label);
        break;
    case Kind::slider:
        obs_properties_add_int_slider(group, field.key, field.label, field.min, field.max, 1);
        break;
    case Kind::color:
        obs_properties_add_color(group, field.key, field.label);
        break;
    case Kind::path:
        obs_properties_add_path(group, field.key, field.label, OBS_PATH_FILE, "Images (*.jpg *.jpeg *.png *.webp)",
                                nullptr);
        break;
    case Kind::combo:
        auto *list = obs_properties_add_list(group, field.key, field.label, OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
        for (const auto &option : field.options)
            obs_property_list_add_int(list, option.label, option.value);
        break;
    }
}

bool show_routes(obs_properties_t *root, obs_property_t *, obs_data_t *settings)
{
    const bool enabled = settings && obs_data_get_bool(settings, "routing");
    bool changed = false;
    for (const auto &section : sections) {
        if (!section.route) continue;
        auto *group = obs_properties_get(root, section.key);
        if (obs_property_visible(group) != enabled) {
            obs_property_set_visible(group, enabled);
            changed = true;
        }
    }
    return changed;
}

bool valid_index(long long index, const Selector &selector)
{
    return index >= 0 && static_cast<unsigned long long>(index) < selector.presets.size();
}

bool selector_modified(void *context, obs_properties_t *root, obs_property_t *, obs_data_t *settings)
{
    auto &selection = *static_cast<Selection *>(context);
    const auto &selector = *selection.selector;
    const auto index = obs_data_get_int(settings, selector.field.key);
    if (index == selection.last)
        return false;
    selection.last = index;
    if (!valid_index(index, selector))
        return false;

    auto &state = *static_cast<Selections *>(obs_properties_get_param(root));
    const auto &look = *state.front().selector; // The complete look is the first generated selector.
    auto values = selector.presets[static_cast<std::size_t>(index)];
    if (&selector == &look) {
        for (auto &layer : state) {
            if (layer.selector->lookLength != 0) {
                obs_data_set_int(settings, layer.selector->field.key, 0);
                layer.last = 0;
            }
        }
    } else if (index == 0 && selector.lookLength != 0) {
        const auto active = obs_data_get_int(settings, look.field.key);
        const auto lookIndex = valid_index(active, look) ? static_cast<std::size_t>(active) : 0;
        values = look.presets[lookIndex].subspan(selector.lookOffset, selector.lookLength);
    }

    for (const auto &[field, value] : values) {
        if (field.kind == Kind::boolean)
            obs_data_set_bool(settings, field.key, value != 0);
        else
            obs_data_set_int(settings, field.key, value);
    }
    return true;
}

} // namespace

void fluidly_defaults(obs_data_t *settings)
{
    fluidly::inputDefaults(settings, true);
    for (const auto &section : sections) {
        for (const auto *field : section.fields) {
            switch (field->kind) {
            case Kind::boolean:
                obs_data_set_default_bool(settings, field->key, field->number != 0);
                break;
            case Kind::path:
                obs_data_set_default_string(settings, field->key, field->path);
                break;
            default:
                obs_data_set_default_int(settings, field->key, field->number);
                break;
            }
        }
    }
}

obs_properties_t *fluidly_properties(obs_data_t *current)
{
    auto *state = new Selections;
    auto *root = obs_properties_create_param(state, [](void *p) { delete static_cast<Selections *>(p); });
    fluidly::inputProperties(root, current, true);
    for (const auto &section : sections) {
        auto *group = obs_properties_create();
        for (const auto *field : section.fields)
            add_field(group, *field);
        obs_properties_add_group(root, section.key, section.label, OBS_GROUP_NORMAL, group);
    }

    obs_property_set_modified_callback(obs_properties_get(root, "routing"), show_routes);
    show_routes(root, nullptr, current);

    // OBS invokes modified callbacks on open, before the user touches a property.
    // Seed this tree from effective values without retaining the settings object.
    for (std::size_t i = 0; i < state->size(); ++i) {
        const auto &selector = selectors[i];
        const auto &field = selector.field;
        auto &selection = (*state)[i];
        selection = {&selector, current ? obs_data_get_int(current, field.key) : field.number};
        obs_property_set_modified_callback2(obs_properties_get(root, field.key), selector_modified, &selection);
    }
    return root;
}
