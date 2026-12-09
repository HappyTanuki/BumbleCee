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

std::string buildRequestBody(std::string_view prompt, std::string_view conversation) {
    const nlohmann::json body = {
        {"model", "hermes-agent"},
        {"input", std::string(prompt)},
        {"conversation", std::string(conversation)},
        {"instructions", "Discord 채팅(BumbleBee 봇)으로 답한다. 간결하게 쓰고 Discord markdown을 사용한다."},
        {"store", true},
        {"stream", false},
    };
    return body.dump();
}

std::optional<std::string> parseResponseText(std::string_view body) {
    const nlohmann::json json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.is_object() || !json.contains("output") || !json["output"].is_array())
        return std::nullopt;

    // 마지막 assistant message(commentary 제외)가 최종 답
    const nlohmann::json* finalMessage = nullptr;
    for (const auto& item : json["output"]) {
        if (item.value("type", "") != "message" || item.value("role", "") != "assistant") continue;
        if (item.value("phase", "") == "commentary") continue;
        finalMessage = &item;
    }
    if (!finalMessage || !finalMessage->contains("content") || !(*finalMessage)["content"].is_array())
        return std::nullopt;

    std::string text;
    for (const auto& part : (*finalMessage)["content"])
        if (part.value("type", "") == "output_text") text += part.value("text", "");
    if (trim(text).empty()) return std::nullopt;
    return text;
}

Reply ask(const std::string& baseUrl, const std::string& apiKey, std::string_view prompt,
          std::string_view conversation, int timeoutSeconds, const std::string& curlExecutable) {
    // 셸을 거치지 않고 인자 배열로 curl 실행; 마지막 줄에 HTTP 상태 코드를 덧붙인다.
    const ProcessResult result = ProcessRunner::run({
        .executable = curlExecutable,
        .arguments = {
            "-sS", "--max-time", std::to_string(timeoutSeconds),
            "-X", "POST", baseUrl + "/v1/responses",
            "-H", "Authorization: Bearer " + apiKey,
            "-H", "Content-Type: application/json",
            "--data-binary", buildRequestBody(prompt, conversation),
            "-w", "\n%{http_code}",
        },
    });
    if (result.exitCode != 0) {
        const std::string reason = result.exitCode == 28 ? "응답 시간 초과" : "연결 실패";
        return {false, "Hermes " + reason + " (curl " + std::to_string(result.exitCode) + ")"};
    }

    // ProcessRunner는 줄마다 '\n'을 붙이므로 끝 개행을 걷어낸 뒤 마지막 줄(상태 코드)을 분리한다.
    std::string output = result.standardOutput;
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
        output.pop_back();
    const auto split = output.rfind('\n');
    const std::string status = trim(split == std::string::npos ? output : output.substr(split + 1));
    const std::string body = split == std::string::npos ? "" : output.substr(0, split);
    if (status != "200") return {false, "Hermes 오류 (HTTP " + status + ")"};

    if (auto text = parseResponseText(body)) return {true, *text};
    return {false, "Hermes 응답을 해석하지 못했습니다"};
}

}  // namespace bumbleBee::hermesChat
