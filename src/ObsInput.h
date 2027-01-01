#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class Spectrum;

namespace fluidly {
std::vector<std::pair<std::string, std::string>> obsInputs();

// Use on one worker. Stop and join that worker before libobs tears down the module.
class ObsInput {
public:
    explicit ObsInput(const std::string& uuid);
    ~ObsInput();
    ObsInput(const ObsInput&) = delete;
    ObsInput& operator=(const ObsInput&) = delete;

    // False can still clear Spectrum (e.g. when the source disappears or goes idle).
    bool poll(uint64_t now, Spectrum& spectrum) noexcept;
    int32_t error() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state;
};
}
