#include <Audio/TrackPreparer.hpp>

#include <system_error>

namespace bumbleBee {

TrackPreparer::TrackPreparer(std::filesystem::path cacheDirectory)
    : cacheDirectory_(std::move(cacheDirectory)) {
}

PreparedTrack TrackPreparer::prepare(const std::string& trackId, ProcessSpec process) const {
    std::filesystem::create_directories(cacheDirectory_);
    const std::filesystem::path finalPath = cacheDirectory_ / (trackId + ".opus");
    const std::filesystem::path partialPath = cacheDirectory_ / (trackId + ".opus.part");

    std::error_code error;
    if (std::filesystem::is_regular_file(finalPath, error) &&
        std::filesystem::file_size(finalPath, error) > 0) {
        return {finalPath, true, {}};
    }

    std::filesystem::remove(partialPath, error);
    process.standardOutputFile = partialPath;

    try {
        const ProcessResult result = ProcessRunner::run(process);
        if (result.exitCode != 0 || !std::filesystem::is_regular_file(partialPath, error) ||
            std::filesystem::file_size(partialPath, error) == 0) {
            std::filesystem::remove(partialPath, error);
            return {{}, false, result.standardError};
        }
        std::filesystem::rename(partialPath, finalPath);
        return {finalPath, true, {}};
    }
    catch (const std::exception& exception) {
        std::filesystem::remove(partialPath, error);
        return {{}, false, exception.what()};
    }
}

}
