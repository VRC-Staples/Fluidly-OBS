#pragma once
#include <string>

namespace fluidly {
class TrackFile {
public:
    explicit TrackFile(const std::string &path);
    // The worker retains these outputs from one poll to the next.
    bool poll(std::string &title, std::string &artist);

private:
    std::wstring path;
};
}
