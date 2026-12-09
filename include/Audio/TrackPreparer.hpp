#pragma once

#include <Utils/ProcessRunner.hpp>

#include <filesystem>
#include <string>

namespace bumbleBee {

struct PreparedTrack {
    std::filesystem::path path;
    bool ready{false};
    std::string error;
};

class TrackPreparer {
public:
    explicit TrackPreparer(std::filesystem::path cacheDirectory);

    PreparedTrack prepare(const std::string& trackId, ProcessSpec process) const;

private:
    std::filesystem::path cacheDirectory_;
};

}
