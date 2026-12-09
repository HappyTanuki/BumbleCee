#include <Utils/TrackMetadata.hpp>

#include <dpp/nlohmann/json.hpp>

#include <cstdint>
#include <iomanip>
#include <sstream>

namespace bumbleBee {
namespace {
std::string nullableString(
    const nlohmann::json& value,
    const char* key,
    const std::string& fallback
) {
    const auto found = value.find(key);
    if (found == value.end() || !found->is_string())
        return fallback;
    return found->get<std::string>();
}

std::string formatDuration(const nlohmann::json& value) {
    const auto found = value.find("duration");
    if (found == value.end() || !found->is_number())
        return "알 수 없음";

    const int64_t total = static_cast<int64_t>(found->get<double>());
    if (total < 0)
        return "알 수 없음";

    const int64_t days = total / 86400;
    const int64_t hours = (total % 86400) / 3600;
    const int64_t minutes = (total % 3600) / 60;
    const int64_t seconds = total % 60;
    std::ostringstream text;
    text << std::setfill('0');
    if (days > 0)
        text << days << ':' << std::setw(2) << hours << ':';
    else if (hours > 0)
        text << std::setw(2) << hours << ':';
    text << std::setw(2) << minutes << ':' << std::setw(2) << seconds;
    return text.str();
}
}

TrackMetadataResult parseTrackMetadata(const std::string& jsonText) {
    try {
        const nlohmann::json value = nlohmann::json::parse(jsonText);
        const std::string title = nullableString(value, "title", {});
        if (title.empty())
            return {{}, "metadata title is missing"};
        return {
            TrackMetadata{
                title,
                nullableString(value, "uploader", "알 수 없는 업로더"),
                nullableString(value, "webpage_url", {}),
                nullableString(value, "thumbnail", {}),
                formatDuration(value)
            },
            {}
        };
    }
    catch (const std::exception& exception) {
        return {{}, exception.what()};
    }
}

}
