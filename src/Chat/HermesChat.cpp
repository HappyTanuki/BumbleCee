#include <Chat/HermesChat.hpp>

#include <Utils/ProcessRunner.hpp>
#include <dpp/nlohmann/json.hpp>

#include <regex>

namespace bumbleBee::hermesChat {
namespace {

std::string trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) return {};
    const auto end = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(begin, end - begin + 1));
}

// UTF-8 lead byte로 코드포인트 바이트 수를 구한다.
std::size_t codepointBytes(unsigned char lead) {
    if (lead >= 0xF0) return 4;
    if (lead >= 0xE0) return 3;
    if (lead >= 0xC0) return 2;
    return 1;
}

// Discord 길이(UTF-16 code unit): astral 문자(4바이트)는 2
std::size_t discordUnits(std::string_view text) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t n = codepointBytes(static_cast<unsigned char>(text[i]));
        units += (n == 4) ? 2 : 1;
        i += n;
    }
    return units;
}

void pushChunk(std::vector<std::string>& chunks, std::string chunk) {
    if (!trim(chunk).empty()) chunks.push_back(std::move(chunk));
}

}  // namespace

std::optional<std::string> extractPrompt(std::string_view content, std::uint64_t botId, bool isDirectMessage,
                                         const std::vector<std::uint64_t>& botRoleIds) {
    // <@id>, <@!id>, 그리고 봇 역할 <@&roleId>
    std::string pattern = "<@!?" + std::to_string(botId) + ">";
    for (const std::uint64_t roleId : botRoleIds)
        pattern += "|<@&" + std::to_string(roleId) + ">";
    const std::regex mention(pattern);
    const std::string text(content);
    if (!isDirectMessage && !std::regex_search(text, mention)) return std::nullopt;

    // 멘션 제거 후 연속 공백을 하나로 정리
    const std::string stripped = std::regex_replace(std::regex_replace(text, mention, " "), std::regex("[ \t]{2,}"), " ");
    std::string prompt = trim(stripped);
    if (prompt.empty()) return std::nullopt;
    return prompt;
}

std::vector<std::string> splitMessage(std::string_view text, std::size_t maxUnits) {
    std::vector<std::string> chunks;
    std::string current;
    std::size_t units = 0;

    for (std::size_t i = 0; i < text.size();) {
        const std::size_t n = std::min(codepointBytes(static_cast<unsigned char>(text[i])), text.size() - i);
        const std::size_t cpUnits = (n == 4) ? 2 : 1;
        while (!current.empty() && units + cpUnits > maxUnits) {
            const auto newline = current.rfind('\n');
            if (newline != std::string::npos) {
                // 줄 경계 우선: '\n'은 버리고 앞부분만 내보낸다.
                pushChunk(chunks, current.substr(0, newline));
                current.erase(0, newline + 1);
            } else {
                // 한 줄이 한도를 넘으면 코드포인트 경계에서 강제 분할
                pushChunk(chunks, std::move(current));
                current.clear();
            }
            units = discordUnits(current);
        }
        current.append(text.substr(i, n));
        units += cpUnits;
        i += n;
    }
    pushChunk(chunks, std::move(current));
    return chunks;
}

// ---- RED 스텁: 테스트가 실패하는지 확인하기 위한 빈 구현 ----
std::string composePrompt(std::string_view, const std::vector<Attachment>&) { return {}; }
std::string buildRunBody(std::string_view, std::string_view, std::string_view) { return "{}"; }
std::string sessionIdFor(std::uint64_t, int) { return {}; }
bool RunEvent::terminal() const { return false; }
std::optional<RunEvent> parseSseLine(std::string_view) { return std::nullopt; }
bool Progress::apply(const RunEvent&) { return false; }
std::string Progress::render(std::int64_t, std::string_view) const { return {}; }
std::string buttonId(std::string_view, std::string_view) { return {}; }
std::optional<std::pair<std::string, std::string>> parseButtonId(std::string_view) { return std::nullopt; }
HttpResult request(const Api&, std::string_view, std::string_view, std::string_view) { return {}; }
int streamEvents(const Api&, std::string_view, const std::function<bool(const RunEvent&)>&) { return -1; }
SessionStore::SessionStore(std::string p) : path(std::move(p)) {}
std::string SessionStore::sessionId(std::uint64_t) { return {}; }
std::string SessionStore::rotate(std::uint64_t) { return {}; }
void SessionStore::load() {}
void SessionStore::save() const {}

}  // namespace bumbleBee::hermesChat
