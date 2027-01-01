#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include "Routing.h"

namespace fluidly {
enum class Feed { Metadata, Visualizer, Meters };
struct Snapshot {
    std::string title, artist, bands;
    std::array<float, 3> levels{};
    uint64_t track = 0, frame = 0;
    int32_t error = 0;
};

// One shared reader per input. Each source advances its own cursor so rendering
// one scene never consumes another scene's update.
class Media {
public:
    static std::shared_ptr<Media> acquire(const Route& route = {});
    virtual ~Media() = default;
    virtual void subscribe(Feed feed, bool visible) = 0;
    virtual bool read(Snapshot &cursor, bool visualizer) = 0;
};

// Route changes drop the old cursor as well as its subscription. Revisions
// from different readers are unrelated, even if the counters happen to match.
class Subscription {
    std::shared_ptr<Media> reader;
    Route route;
    bool spectrum = false, metadata = false, meters = false;
    void demand(bool nextSpectrum, bool nextMetadata, bool nextMeters) {
        auto change = [&](Feed feed, bool& current, bool next) {
            if (current == next) return;
            reader->subscribe(feed, next);
            current = next;
        };
        change(Feed::Visualizer, spectrum, nextSpectrum);
        change(Feed::Metadata, metadata, nextMetadata);
        change(Feed::Meters, meters, nextMeters);
    }
public:
    Snapshot cursor;
    Subscription() = default;
    Subscription(const Subscription&) = delete;
    ~Subscription() { demand(false, false, false); }
    bool set(const Route& next, bool visual, bool track, bool meter) {
        visual &= next.hasAudio();
        meter &= next.hasAudio();
        track &= next.hasTrack();
        const bool active = visual || track || meter;
        const bool reset = reader && (!active || next != route);
        if (reset) {
            demand(false, false, false);
            reader.reset();
            cursor = {};
        }
        if (active && !reader) {
            route = next;
            reader = Media::acquire(route);
        }
        demand(visual, track, meter);
        return reset;
    }
    bool read() { return reader && reader->read(cursor, !metadata); }
};
}
