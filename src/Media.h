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

// One worker per OBS process. Each source advances its own cursor so rendering
// one scene never consumes another scene's update.
class Media {
public:
    static std::shared_ptr<Media> acquire();
    virtual ~Media() = default;
    virtual void subscribe(Feed feed, bool visible) = 0;
    virtual bool read(Snapshot &cursor, bool visualizer) = 0;
};
}
