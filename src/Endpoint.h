#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class Spectrum;

namespace fluidly {

// Physical active render endpoints; the caller supplies its own default option.
std::vector<std::pair<std::string, std::string>> outputDevices();

// Construct, poll and destroy on one COM MTA worker. An empty ID follows the
// multimedia default; a nonempty ID is pinned even if its endpoint disappears.
class Endpoint {
public:
    explicit Endpoint(const std::string& id);
    ~Endpoint();
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;

    // True only if a new packet was consumed, including WASAPI silent packets.
    // Clearing history on a gap does not count as a new packet.
    bool poll(uint64_t now, Spectrum& spectrum) noexcept;
    int32_t error() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace fluidly
