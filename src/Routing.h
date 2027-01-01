// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fluidly {
// Mode and target travel together. A missing explicit target never widens capture.
struct Route {
    std::string mode = "auto", target;
    auto operator<=>(const Route&) const = default;
    bool automatic() const { return mode == "auto"; }
    bool player() const { return mode == "spotify" || mode == "spotifast"; }
    bool hasTrack() const { return automatic() || player() || mode == "windows" || mode == "browser" || (mode == "file" && !target.empty()); }
    bool hasAudio() const {
        return automatic() || player() || mode == "chrome" || mode == "device" ||
               ((!target.empty()) && (mode == "app" || mode == "obs"));
    }
};
using Choices = std::vector<std::pair<std::string, std::string>>;
Choices applications();

// A single visible visualizer is unambiguous. In Studio Mode do not guess
// between different feeds. The overlay can also be pinned to a visualizer UUID.
using Visualizers = std::map<std::string, Route, std::less<>>;
inline Route follow(const Visualizers& visible, std::string_view uuid) {
    if (!uuid.empty()) {
        auto it = visible.find(uuid);
        return it != visible.end() ? it->second : Route{"none"};
    }
    if (visible.empty()) return {};
    const auto& first = visible.begin()->second;
    for (const auto& [_, route] : visible)
        if (route != first) return {"none"};
    return first;
}

struct Track {
    std::string title, artist;
    bool operator==(const Track&) const = default;
};
inline Track displayTrack(Track value, std::string_view fallback, const std::string& custom, bool preview) {
    if (!value.title.empty() && !value.artist.empty()) return value;
    if (value.title.empty() && preview) return {"Fluidly", "Layout preview"};
    if (fallback == "title" && !value.title.empty()) return {std::move(value.title), {}};
    if (fallback == "custom" && !custom.empty()) return {custom, {}};
    return {};
}
}
