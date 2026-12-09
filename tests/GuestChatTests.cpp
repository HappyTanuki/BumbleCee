#include <Chat/GuestChat.hpp>

#include <dpp/nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
namespace gc = bumbleBee::guestChat;
namespace hc = bumbleBee::hermesChat;
using nlohmann::json;

int fail(int code, const std::string& what) {
    std::cerr << what << "\n";
    return code;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int addressTests() {
    for (const char* ip : {"8.8.8.8", "142.250.196.110", "2606:4700:4700::1111"})
        if (!gc::isPublicAddress(ip)) return fail(1, std::string("public rejected: ") + ip);
    for (const char* ip : {"127.0.0.1", "10.0.0.5", "172.16.3.4", "172.31.255.255", "192.168.0.2", "169.254.169.254",
                           "100.64.1.1", "0.0.0.0", "224.0.0.1", "255.255.255.255", "::1", "::", "fe80::1",
                           "fc00::1", "fd12:3456::1", "::ffff:192.168.0.5", "::ffff:127.0.0.1", "not-an-ip", ""})
        if (gc::isPublicAddress(ip)) return fail(2, std::string("private accepted: ") + ip);
    // 경계: 172.15/172.32는 공인
    if (!gc::isPublicAddress("172.15.0.1") || !gc::isPublicAddress("172.32.0.1")) return fail(3, "172 boundary");
    return 0;
}

int urlTests() {
    auto u = gc::parseUrl("https://example.com/a?b=1");
    if (!u || u->scheme != "https" || u->host != "example.com" || u->port != 443) return fail(10, "https default port");
    u = gc::parseUrl("http://Example.COM:8080/x");
    if (!u || u->host != "example.com" || u->port != 8080) return fail(11, "explicit port/lowercase");
    u = gc::parseUrl("https://[2606:4700::1111]/");
    if (!u || u->host != "2606:4700::1111" || u->port != 443) return fail(12, "ipv6 literal");
    for (const char* bad : {"file:///etc/passwd", "gopher://x", "ftp://x/y", "https://user:pw@example.com/",
                            "https:///nohost", "example.com", "http://x:99999/", "http://x:abc/"})
        if (gc::parseUrl(bad)) return fail(13, std::string("bad url accepted: ") + bad);
    return 0;
}

int htmlTests() {
    const std::string html =
        "<html><head><title>제목 &amp; 소개</title><style>.a{color:red}</style>"
        "<script>var x = '<p>숨김</p>';</script></head>"
        "<body><h1>머리말</h1><p>첫&nbsp;문단 &lt;b&gt; &#54620;&#xAE00;</p><div>둘째<br>줄</div>"
        "<ul><li>항목1</li><li>항목2</li></ul><!-- 주석 --><noscript>NS</noscript></body></html>";
    const std::string text = gc::htmlToText(html);
    for (const char* want : {"제목 & 소개", "머리말", "첫 문단 <b> 한글", "둘째\n줄", "항목1\n", "항목2"})
        if (!contains(text, want)) return fail(20, std::string("missing: ") + want + "\n---\n" + text);
    for (const char* banned : {"color:red", "숨김", "var x", "주석", "NS", "<p>", "<div"})
        if (contains(text, banned)) return fail(21, std::string("leaked: ") + banned + "\n---\n" + text);
    if (contains(text, "\n\n\n")) return fail(22, "blank lines not collapsed");
    // UTF-8 경계에서 자른다
    const std::string cut = gc::htmlToText("<p>" + std::string(30, 'a') + "가나다라마바사</p>", 32);
    try {
        (void)json(cut).dump();
    } catch (...) {
        return fail(23, "cut produced invalid utf-8");
    }
    if (cut.size() > 32 + 3 || cut.size() < 30) return fail(24, "cut size: " + std::to_string(cut.size()));
    return 0;
}

int searchFormatTests() {
    const std::string body = R"({"results":[
        {"title":"서울 날씨","url":"https://weather.example/seoul","content":"맑음, 영하 2도"},
        {"title":"두 번째","url":"https://b.example/","content":""},
        {"title":"세 번째","url":"https://c.example/","content":"c"}]})";
    const std::string out = gc::formatSearchResults(body, 2);
    if (!contains(out, "1. 서울 날씨") || !contains(out, "https://weather.example/seoul") || !contains(out, "맑음"))
        return fail(30, "first result missing:\n" + out);
    if (!contains(out, "2. 두 번째") || contains(out, "세 번째")) return fail(31, "limit not applied:\n" + out);
    if (!contains(gc::formatSearchResults(R"({"results":[]})"), "결과 없음")) return fail(32, "empty results");
    if (!contains(gc::formatSearchResults("not json"), "실패")) return fail(33, "bad json");
    return 0;
}

int promptTests() {
    const std::string base = gc::systemPrompt("", "이그니스", "2026-12-09");
    if (!contains(base, "이그니스") || !contains(base, "2026-12-09") || !contains(base, "web_search"))
        return fail(40, "base prompt missing fields");
    const std::string persona = gc::systemPrompt("너는 고양이다.", "이그니스", "2026-12-09");
    if (!contains(persona, "너는 고양이다.") || persona.size() <= base.size()) return fail(41, "persona not appended");
    const auto tools = gc::toolSchemas();
    if (!tools.is_array() || tools.size() != 2 || tools[0]["function"]["name"] != "web_search" ||
        tools[1]["function"]["name"] != "web_fetch")
        return fail(42, "tool schemas");
    if (gc::stripThinking("<think>음…</think>\n\n답이다 ") != "답이다") return fail(43, "think not stripped");
    if (gc::stripThinking("  그냥 답 ") != "그냥 답") return fail(44, "plain trim");
    return 0;
}

hc::HttpResult okBody(const json& body) { return {true, 200, body.dump(), ""}; }

json toolCallReply(const std::string& id, const std::string& name, const json& args) {
    return {{"choices", json::array({{{"finish_reason", "tool_calls"},
                                     {"message", {{"role", "assistant"}, {"content", ""},
                                                  {"tool_calls", json::array({{{"id", id}, {"type", "function"},
                                                      {"function", {{"name", name}, {"arguments", args.dump()}}}}})}}}}})}};
}

json textReply(const std::string& text) {
    return {{"choices", json::array({{{"finish_reason", "stop"}, {"message", {{"role", "assistant"}, {"content", text}}}}})}};
}

int runTurnTests() {
    // 도구 한 번 → 답
    std::vector<json> sent;
    int call = 0;
    auto post = [&](const std::string& body) {
        sent.push_back(json::parse(body));
        return ++call == 1 ? okBody(toolCallReply("c1", "web_search", {{"query", "서울 날씨"}})) : okBody(textReply("맑아요"));
    };
    std::vector<std::string> toolCalls;
    auto tool = [&](const std::string& name, const json& args) {
        toolCalls.push_back(name + ":" + args.value("query", ""));
        return std::string("1. 서울 날씨 맑음");
    };
    json messages = json::array({{{"role", "system"}, {"content", "s"}}, {{"role", "user"}, {"content", "날씨?"}}});
    auto r = gc::runTurn(post, "m", messages, tool);
    if (!r.error.empty() || r.answer != "맑아요") return fail(50, "answer: " + r.answer + " / " + r.error);
    if (toolCalls != std::vector<std::string>{"web_search:서울 날씨"}) return fail(51, "tool not executed");
    if (r.toolsUsed.size() != 1 || !contains(r.toolsUsed[0], "서울 날씨")) return fail(52, "toolsUsed");
    if (sent.size() != 2) return fail(53, "request count");
    if (sent[0]["model"] != "m" || !sent[0].contains("tools")) return fail(54, "first request lacks tools/model");
    const auto& second = sent[1]["messages"];
    if (second.size() != 4 || second[2]["role"] != "assistant" || second[3]["role"] != "tool" ||
        second[3]["tool_call_id"] != "c1" || !contains(second[3]["content"].get<std::string>(), "맑음"))
        return fail(55, "tool result not threaded:\n" + second.dump());

    // 도구만 계속 부르면 마지막 라운드는 도구 없이 보낸다
    sent.clear();
    call = 0;
    auto loopy = [&](const std::string& body) {
        sent.push_back(json::parse(body));
        ++call;
        return sent.back().contains("tools") ? okBody(toolCallReply("c" + std::to_string(call), "web_search", {{"query", "q"}}))
                                             : okBody(textReply("<think>x</think>최종"));
    };
    r = gc::runTurn(loopy, "m", messages, tool, 3);
    if (r.answer != "최종" || sent.size() != 3 || sent[2].contains("tools")) return fail(56, "max rounds not enforced");

    // 알 수 없는 도구·잘못된 인자는 오류 문자열을 도구 결과로 돌려준다
    call = 0;
    sent.clear();
    auto unknown = [&](const std::string& body) {
        sent.push_back(json::parse(body));
        if (++call == 1) {
            json reply = toolCallReply("c1", "rm_rf", json::object());
            reply["choices"][0]["message"]["tool_calls"][0]["function"]["arguments"] = "{broken";
            return okBody(reply);
        }
        return okBody(textReply("ok"));
    };
    r = gc::runTurn(unknown, "m", messages, [&](const std::string&, const json&) -> std::string { return "should not run"; });
    if (r.answer != "ok" || !contains(sent[1]["messages"][3]["content"].get<std::string>(), "오류"))
        return fail(57, "unknown tool not reported as error");

    // HTTP 실패는 error
    r = gc::runTurn([](const std::string&) { return hc::HttpResult{false, 0, "", "연결 실패"}; }, "m", messages, tool);
    if (r.error.empty()) return fail(58, "http failure not reported");
    // 빈 답도 실패
    r = gc::runTurn([](const std::string&) { return okBody(textReply("  ")); }, "m", messages, tool);
    if (r.error.empty()) return fail(59, "empty answer not reported");
    return 0;
}

int historyTests() {
    gc::History history(2, 1800);
    if (!history.recent("a", 0).empty()) return fail(60, "new history not empty");
    history.append("a", "q1", "a1", 0);
    history.append("a", "q2", "a2", 10);
    history.append("a", "q3", "a3", 20);
    auto h = history.recent("a", 30);
    if (h.size() != 4 || h[0]["content"] != "q2" || h[1]["role"] != "assistant" || h[3]["content"] != "a3")
        return fail(61, "trim to last 2 turns: " + h.dump());
    if (!history.recent("b", 30).empty()) return fail(62, "keys leaked");
    if (!history.recent("a", 20 + 1800).empty()) return fail(63, "idle history not cleared");
    return 0;
}

// 가짜 curl: 받은 인자를 기록하고 지정한 내용을 출력한다.
std::string recordingCurl(const std::string& name, const std::string& output, int exitCode,
                          const std::filesystem::path& argsFile) {
    const auto path = std::filesystem::temp_directory_path() / ("guestchat-" + name + ".sh");
    std::ofstream script(path);
    script << "#!/bin/sh\nprintf '%s\\n' \"$@\" > '" << argsFile.string() << "'\n"
           << "for a in \"$@\"; do case \"$a\" in @*) cat \"${a#@}\" >> '" << argsFile.string() << ".body';; esac; done\n"
           << "cat <<'OUT'\n" << output << "\nOUT\nexit " << exitCode << "\n";
    script.close();
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path.string();
}

std::vector<std::string> readLines(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    return lines;
}

int httpTests() {
    const auto argsFile = std::filesystem::temp_directory_path() / "guestchat-args.txt";
    std::filesystem::remove(argsFile.string() + ".body");
    gc::LlmApi api{"http://pc:8092", "secret", "m", 300};
    api.curl = recordingCurl("post", "{\"ok\":1}\n200", 0, argsFile);
    const std::string big(200'000, 'x');  // 인자 한도(128KB)를 넘는 본문
    auto r = gc::postJson(api, "/v1/chat/completions", "{\"p\":\"" + big + "\"}");
    if (!r.ok || r.status != 200) return fail(70, "post failed: " + r.error);
    const auto args = readLines(argsFile);
    bool fileBody = false, auth = false;
    for (const auto& a : args) {
        if (a.size() > 1 && a[0] == '@') fileBody = true;
        if (a == "Authorization: Bearer secret") auth = true;
        if (a.size() > 100'000) return fail(71, "body passed as argument");
    }
    if (!fileBody || !auth) return fail(72, "body file/auth header missing");
    if (readLines(argsFile.string() + ".body").empty()) return fail(73, "body file empty");

    api.curl = recordingCurl("h200", "{\"status\":\"ok\"}\n200", 0, argsFile);
    if (gc::health(api) != gc::Health::Ready) return fail(74, "200 not ready");
    api.curl = recordingCurl("h503", "{\"error\":\"Loading model\"}\n503", 0, argsFile);
    if (gc::health(api) != gc::Health::Loading) return fail(75, "503 not loading");
    api.curl = recordingCurl("hdown", "000", 7, argsFile);
    if (gc::health(api) != gc::Health::Down) return fail(76, "refused not down");
    return 0;
}

int fetchGuardTests() {
    // 사설·루프백 주소는 curl을 부르기 전에 거절한다(가짜 curl은 불리면 표시를 남긴다).
    const auto argsFile = std::filesystem::temp_directory_path() / "guestchat-fetch-args.txt";
    std::filesystem::remove(argsFile);
    const std::string curl = recordingCurl("fetch", "should-not-run", 0, argsFile);
    for (const char* url : {"http://127.0.0.1:8642/v1/runs", "http://192.168.0.5/", "http://localhost/",
                            "http://[::1]/", "http://169.254.169.254/latest/meta-data/", "file:///etc/passwd"}) {
        const std::string out = gc::fetchPage(url, curl);
        if (!contains(out, "거부") && !contains(out, "지원하지")) return fail(80, std::string("not refused: ") + url + " -> " + out);
    }
    if (std::filesystem::exists(argsFile)) return fail(81, "curl ran for a private address");
    return 0;
}
}  // namespace

int main() {
    for (int (*test)() : {addressTests, urlTests, htmlTests, searchFormatTests, promptTests, runTurnTests, historyTests,
                          httpTests, fetchGuardTests}) {
        if (const int r = test(); r != 0) return r;
    }
    std::cout << "GuestChatTests OK\n";
    return 0;
}
