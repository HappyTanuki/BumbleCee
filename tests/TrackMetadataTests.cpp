#include <Utils/TrackMetadata.hpp>

#include <iostream>
#include <string>

int main() {
    const std::string json = R"({
        "title": "live item",
        "uploader": "channel",
        "webpage_url": "https://example.test/watch",
        "thumbnail": "https://example.test/image.jpg",
        "duration": null
    })";

    const bumbleBee::TrackMetadataResult result = bumbleBee::parseTrackMetadata(json);
    if (!result.metadata) {
        std::cerr << "null duration rejected: " << result.error << "\n";
        return 1;
    }
    if (result.metadata->durationText != "알 수 없음") {
        std::cerr << "unexpected null duration text: " << result.metadata->durationText << "\n";
        return 2;
    }
    return 0;
}
