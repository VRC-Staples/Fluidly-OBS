#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace fluidly {
struct Snapshot {
    std::string title, artist, bands;
    uint64_t track = 0, frame = 0;
    int32_t error = 0;
};

// One worker per OBS process. Each source advances its own cursor so rendering
// one scene never consumes another scene's update.
class Media {
public:
    static std::shared_ptr<Media> acquire();
    virtual ~Media() = default;
    virtual void subscribe(bool visualizer, bool visible) = 0;
    virtual bool read(Snapshot &cursor, bool visualizer) = 0;
};
}
