#include <Chat/HermesChat.hpp>

#include <dpp/nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
constexpr std::uint64_t BOT_ID = 715916486123978812ULL;

int fail(int code, const std::string& what) {
    std::cerr << what << "\n";
    return code;
}

// Discord 기준 길이: UTF-16 code unit 수 (astral 문자는 2)
std::size_t discordLength(const std::string& text) {
    std::size_t units = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if ((c & 0xC0) == 0x80) continue;
        units += (c >= 0xF0) ? 2 : 1;
    }
    return units;
}

int extractPromptTests() {
    using bumbleBee::hermesChat::extractPrompt;
    // 서버 채널: 봇 멘션이 없으면 응답하지 않는다.
    if (extractPrompt("hello", BOT_ID, false)) return fail(1, "unaddressed guild message was accepted");
    // 다른 사용자 멘션은 봇 호출이 아니다.
    if (extractPrompt("<@123> hello", BOT_ID, false)) return fail(2, "other-user mention was accepted");
    auto p = extractPrompt("<@715916486123978812>  오늘 날씨 어때?", BOT_ID, false);
    if (!p || *p != "오늘 날씨 어때?") return fail(3, "plain mention not stripped");
    p = extractPrompt("이거 봐 <@!715916486123978812> 요약해줘", BOT_ID, false);
    if (!p || *p != "이거 봐 요약해줘") return fail(4, "nickname mention not stripped mid-text");
    // DM: 멘션 없이도 그대로 질문이다.
    p = extractPrompt("  DM 질문  ", BOT_ID, true);
    if (!p || *p != "DM 질문") return fail(5, "DM prompt not trimmed");
    // 멘션만 있고 내용이 없으면 빈 질문 → 응답하지 않는다.
    if (extractPrompt("<@715916486123978812>", BOT_ID, false)) return fail(6, "empty prompt was accepted");
    // 봇 관리형 역할 멘션(같은 이름의 역할)도 봇 호출이다.
    constexpr std::uint64_t BOT_ROLE = 1300799174593220611ULL;
    p = extractPrompt("<@&1300799174593220611> 안녕", BOT_ID, false, {BOT_ROLE});
    if (!p || *p != "안녕") return fail(7, "bot role mention not accepted");
    // 다른 역할 멘션은 봇 호출이 아니다.
    if (extractPrompt("<@&999> 안녕", BOT_ID, false, {BOT_ROLE})) return fail(8, "other role mention was accepted");
    return 0;
}

int splitMessageTests() {
    using bumbleBee::hermesChat::splitMessage;
    if (splitMessage("짧은 답", 1900) != std::vector<std::string>{"짧은 답"}) return fail(10, "short text was split");
    if (!splitMessage("", 1900).empty()) return fail(11, "empty text produced chunks");

    // 줄 경계를 우선한다.
    const std::string lineA(1500, 'a'), lineB(1500, 'b');
    auto chunks = splitMessage(lineA + "\n" + lineB, 1900);
    if (chunks.size() != 2 || chunks[0] != lineA || chunks[1] != lineB) return fail(12, "did not split on newline");

    // 줄이 너무 길면 강제로 자르되 UTF-8 문자를 깨지 않고, 모든 조각이 한도 이하여야 한다.
    std::string korean;
    for (int i = 0; i < 3000; ++i) korean += "가";
    chunks = splitMessage(korean, 1900);
    std::string joined;
    for (const auto& c : chunks) {
        if (discordLength(c) > 1900) return fail(13, "chunk exceeds limit");
        joined += c;
    }
    if (joined != korean) return fail(14, "hard split lost or broke characters");

    // astral 문자(이모지)는 Discord에서 2로 센다.
    std::string emoji;
    for (int i = 0; i < 1000; ++i) emoji += "\xF0\x9F\x98\x80";
    chunks = splitMessage(emoji, 1900);
    for (const auto& c : chunks)
        if (discordLength(c) > 1900) return fail(15, "emoji chunk exceeds limit");
    return 0;
}

int requestBodyTests() {
    const std::string body = bumbleBee::hermesChat::buildRequestBody("질문 \"따옴표\"", "discord-42");
    const auto json = nlohmann::json::parse(body);
    if (json.value("input", "") != "질문 \"따옴표\"") return fail(20, "input not preserved");
    if (json.value("conversation", "") != "discord-42") return fail(21, "conversation not set");
    if (!json.value("store", false)) return fail(22, "store not enabled");
    if (json.value("stream", true)) return fail(23, "stream must be false");
    return 0;
}

int parseResponseTests() {
    using bumbleBee::hermesChat::parseResponseText;
    const std::string ok = R"({"status":"completed","output":[
        {"type":"function_call","name":"terminal","arguments":"{}","call_id":"c1"},
        {"type":"message","role":"assistant","phase":"commentary","content":[{"type":"output_text","text":"확인 중"}]},
        {"type":"message","role":"assistant","content":[{"type":"output_text","text":"최종 "},{"type":"output_text","text":"답변"}]}
    ]})";
    auto text = parseResponseText(ok);
    if (!text || *text != "최종 답변") return fail(30, "final message text not extracted");
    if (parseResponseText("not json")) return fail(31, "invalid json accepted");
    if (parseResponseText(R"({"output":[]})")) return fail(32, "empty output accepted");
    if (parseResponseText(R"({"error":{"message":"bad"}})")) return fail(33, "error body accepted");
    return 0;
}

// 가짜 curl: 인자를 무시하고 본문 + "\n" + 상태 코드를 출력한다(실제 curl -w "\n%{http_code}"와 같은 모양).
std::string fakeCurl(const std::string& name, const std::string& body, const std::string& status, int exitCode = 0) {
    const auto path = std::filesystem::temp_directory_path() / ("hermeschat-" + name + ".sh");
    std::ofstream script(path);
    script << "#!/bin/sh\ncat <<'JSON'\n" << body << "\nJSON\nprintf '%s' '" << status << "'\nexit " << exitCode << "\n";
    script.close();
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path.string();
}

int askTests() {
    using bumbleBee::hermesChat::ask;
    const std::string body = R"({"status":"completed","output":[{"type":"message","role":"assistant","content":[{"type":"output_text","text":"안녕하세요"}]}]})";
    auto reply = ask("http://x", "k", "hi", "c", 5, fakeCurl("ok", body, "200"));
    if (!reply.ok || reply.text != "안녕하세요") return fail(40, "200 reply not parsed: " + reply.text);

    reply = ask("http://x", "k", "hi", "c", 5, fakeCurl("401", R"({"error":"unauthorized"})", "401"));
    if (reply.ok || reply.text.find("401") == std::string::npos) return fail(41, "HTTP status not reported: " + reply.text);

    reply = ask("http://x", "k", "hi", "c", 5, fakeCurl("timeout", "", "000", 28));
    if (reply.ok || reply.text.find("시간 초과") == std::string::npos) return fail(42, "timeout not reported: " + reply.text);
    return 0;
}
}

int main() {
    for (int (*test)() : {extractPromptTests, splitMessageTests, requestBodyTests, parseResponseTests, askTests}) {
        if (const int r = test(); r != 0) return r;
    }
    return 0;
}
