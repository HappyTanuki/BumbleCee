#include <Chat/HermesChat.hpp>

namespace bumbleBee::hermesChat {
std::optional<std::string> extractPrompt(std::string_view, std::uint64_t, bool) { return std::nullopt; }
std::vector<std::string> splitMessage(std::string_view, std::size_t) { return {}; }
std::string buildRequestBody(std::string_view, std::string_view) { return "{}"; }
std::optional<std::string> parseResponseText(std::string_view) { return std::nullopt; }
Reply ask(const std::string&, const std::string&, std::string_view, std::string_view, int) { return {}; }
}
