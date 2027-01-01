#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace fluidly {
enum class Feed { Metadata, Visualizer, Meters };
struct Snapshot {
    std::string title, artist, bands;
    std::array<float, 3> levels{};
    uint64_t track = 0, frame = 0;
    int32_t error = 0;
};

// One shared reader per OBS process. Each source advances its own cursor so rendering
// one scene never consumes another scene's update.
class Media {
public:
    static std::shared_ptr<Media> acquire();
    virtual ~Media() = default;
    virtual void subscribe(Feed feed, bool visible) = 0;
    virtual bool read(Snapshot &cursor, bool visualizer) = 0;
};

// Per-source subscriptions. OBS can change settings without hiding the source.
class Subscriptions {
    bool spectrum = false, track = false, meters = false;
public:
    void set(Media &media, bool visible, bool visual, bool reactive, bool meter) {
        auto change = [&](Feed feed, bool &current, bool next) {
            if (current != next) {
                media.subscribe(feed, next);
                current = next;
            }
        };
        change(Feed::Visualizer, spectrum, visible && visual && reactive);
        change(Feed::Metadata, track, visible && !visual);
        change(Feed::Meters, meters, visible && meter);
    }
};
}
