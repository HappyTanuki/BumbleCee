#pragma once

#include <optional>
#include <string>

namespace bumbleBee {

struct TrackMetadata {
    std::string title;
    std::string uploader;
    std::string webpageUrl;
    std::string thumbnail;
    std::string durationText;
};

struct TrackMetadataResult {
    std::optional<TrackMetadata> metadata;
    std::string error;
};

TrackMetadataResult parseTrackMetadata(const std::string& jsonText);

}
