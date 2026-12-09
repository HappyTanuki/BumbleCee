#include <Chat/HermesChat.hpp>

#include <dpp/nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <future>
#include <mutex>
#include <thread>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
constexpr std::uint64_t BOT_ID = 715916486123978812ULL;
namespace hc = bumbleBee::hermesChat;

int fail(int code, const std::string& what) {
    std::cerr << what << "\n";
    return code;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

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
    using hc::extractPrompt;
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
    using hc::splitMessage;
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

int composePromptTests() {
    if (hc::composePrompt("그냥 질문", {}) != "그냥 질문") return fail(20, "plain prompt changed");
    const std::vector<hc::Attachment> files{
        {"photo.png", "https://cdn.discordapp.com/a/photo.png?ex=1", "image/png", 2048},
        {"log.txt", "https://cdn.discordapp.com/a/log.txt", "text/plain", 10},
    };
    const std::string prompt = hc::composePrompt("이거 봐줘", files);
    if (prompt.rfind("이거 봐줘", 0) != 0) return fail(21, "text must come first");
    for (const auto& f : files)
        if (!contains(prompt, f.filename) || !contains(prompt, f.url) || !contains(prompt, f.contentType))
            return fail(22, "attachment line missing: " + f.filename);
    // 본문 없이 첨부만 보내도 질문이 된다.
    if (hc::composePrompt("", files).empty()) return fail(23, "attachment-only prompt empty");
    return 0;
}

int runBodyTests() {
    const auto json = nlohmann::json::parse(hc::buildRunBody("질문 \"따옴표\"", "bumblebee-42-0", "지시"));
    if (json.value("input", "") != "질문 \"따옴표\"") return fail(30, "input not preserved");
    if (json.value("session_id", "") != "bumblebee-42-0") return fail(31, "session_id not set");
    if (json.value("instructions", "") != "지시") return fail(32, "instructions not set");
    if (hc::sessionIdFor(42, 0) != "bumblebee-42-0" || hc::sessionIdFor(42, 3) != "bumblebee-42-3")
        return fail(33, "sessionIdFor format");
    // 모델을 비우면 Hermes 기본값을 쓰도록 키를 넣지 않는다.
    if (json.contains("model") || json.contains("provider")) return fail(34, "empty model sent");
    const auto routed = nlohmann::json::parse(hc::buildRunBody("q", "s", "i", "gpt-5.5", "openai-codex"));
    if (routed.value("model", "") != "gpt-5.5" || routed.value("provider", "") != "openai-codex")
        return fail(35, "model/provider not sent");
    const auto modelOnly = nlohmann::json::parse(hc::buildRunBody("q", "s", "i", "claude-opus-5-5"));
    if (modelOnly.value("model", "") != "claude-opus-5-5" || modelOnly.contains("provider"))
        return fail(36, "model-only body");
    return 0;
}

int topicSplitTests() {
    using hc::extractTopicSplit;
    auto r = extractTopicSplit("그냥 답입니다.");
    if (r.text != "그냥 답입니다." || r.title) return fail(140, "plain answer changed");
    r = extractTopicSplit("답 본문\n\n[[새주제: 라즈베리파이 NAS 구성]]");
    if (r.text != "답 본문" || !r.title || *r.title != "라즈베리파이 NAS 구성") return fail(141, "marker not extracted");
    // 뒤 공백·개행, 반각 콜론 변형도 받는다.
    r = extractTopicSplit("본문\n[[새주제:GPU 드라이버]]  \n");
    if (r.text != "본문" || !r.title || *r.title != "GPU 드라이버") return fail(142, "marker variant");
    // 본문 중간 표시는 무시한다(마지막 줄만).
    r = extractTopicSplit("[[새주제: 가짜]] 설명\n결론");
    if (r.title || r.text != "[[새주제: 가짜]] 설명\n결론") return fail(143, "mid-text marker taken");
    // 제목이 비면 표시만 지우고 제안하지 않는다.
    r = extractTopicSplit("본문\n[[새주제:   ]]");
    if (r.title || r.text != "본문") return fail(144, "empty title");
    return 0;
}

int topicArchiveTests() {
    const auto path = std::filesystem::temp_directory_path() / "hermeschat-topics.json";
    std::filesystem::remove(path);
    {
        hc::SessionStore store(path.string());
        for (int i = 1; i <= 6; ++i)
            store.archiveTopic(42, {"t" + std::to_string(i), "s" + std::to_string(i), "sess" + std::to_string(i), i});
        const auto topics = store.topics(42);
        if (topics.size() != 5 || topics.front().title != "t6" || topics.back().title != "t2")
            return fail(160, "archive not newest-first capped at 5");
        const auto taken = store.takeTopic(42, 2);
        if (!taken || taken->title != "t5" || taken->summary != "s5" || store.topics(42).size() != 4)
            return fail(161, "takeTopic");
        if (store.takeTopic(42, 9) || store.takeTopic(42, 0)) return fail(162, "out-of-range takeTopic");
        store.setSeed(42, "seed");
        if (store.seed(42) != "seed") return fail(163, "seed");
        store.rotate(42);
        if (!store.seed(42).empty()) return fail(164, "rotate kept seed");
        if (store.topics(42).size() != 4) return fail(165, "rotate dropped archive");
        store.setSeed(42, "seed2");
        store.touch(42, 1000);
        store.rotateIfIdle(42, 2000, 300);
        if (!store.seed(42).empty()) return fail(166, "idle rotate kept seed");
        store.setSeed(42, "seed3");
    }
    hc::SessionStore reloaded(path.string());
    if (reloaded.topics(42).size() != 4 || reloaded.topics(42).front().sessionId != "sess6" ||
        reloaded.seed(42) != "seed3")
        return fail(167, "topics/seed not persisted");
    std::filesystem::remove(path);
    return 0;
}

int topicTextTests() {
    auto r = hc::extractTopicSplit("답\n[[이전주제: 2]]");
    if (r.text != "답" || !r.resume || *r.resume != 2 || r.title) return fail(170, "resume marker");
    r = hc::extractTopicSplit("답\n[[이전주제: x]]");
    if (r.resume || r.text != "답") return fail(171, "bad resume index");
    auto s = hc::parseTopicSummary("제목: GPU 드라이버\n핵심 요약 내용");
    if (s.title != "GPU 드라이버" || s.summary != "핵심 요약 내용") return fail(172, "summary with title");
    s = hc::parseTopicSummary("요약만");
    if (s.title != "이전 주제" || s.summary != "요약만") return fail(173, "summary without title");
    auto seed = hc::topicSeed("질문", "답변", std::nullopt);
    if (!contains(seed, "질문") || !contains(seed, "답변")) return fail(174, "seed Q/A");
    seed = hc::topicSeed("질문", "답변", hc::TopicArchive{"A주제", "A요약", "sid", 1});
    if (!contains(seed, "A주제") || !contains(seed, "A요약")) return fail(175, "seed resumed summary");
    if (hc::topicSeed(std::string(5000, 'q'), std::string(5000, 'a'), std::nullopt).size() > 4000)
        return fail(176, "seed not clamped");
    const auto instr = hc::dmTopicInstructions({{"A", "a요약", "s", 1}, {"B", "b요약", "s2", 2}}, "SEED");
    if (!contains(instr, "[1] A") || !contains(instr, "[2] B") || !contains(instr, "[[이전주제:") ||
        !contains(instr, "SEED") || !contains(instr, "a요약"))
        return fail(177, "dm instructions with archive");
    const auto bare = hc::dmTopicInstructions({}, "");
    if (contains(bare, "[[이전주제:") || !contains(bare, "[[새주제:")) return fail(178, "dm instructions empty");
    if (!contains(hc::topicSummaryPrompt(), "제목:")) return fail(179, "summary prompt format");
    if (!contains(hc::topicSummaryPrompt(), "마지막 질문은 빼고") || contains(hc::topicSummaryPrompt(false), "마지막 질문은 빼고"))
        return fail(180, "idle summary prompt must cover whole session");
    // 보관 목록에는 원본 세션 ID와 원본을 읽는 방법이 들어간다.
    if (!contains(instr, "(원본 s)") || !contains(instr, "session_search")) return fail(181, "archive lacks source log pointer");
    const auto idle = hc::idleSeed({"A주제", "A요약", "sid-9", 1});
    if (!contains(idle, "A요약") || !contains(idle, "sid-9") || !contains(idle, "session_search"))
        return fail(182, "idle seed");
    return 0;
}

int channelQueueTests() {
    hc::ChannelQueue queue;
    std::vector<int> order;
    std::mutex orderMutex;
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto record = [&](int n) { std::lock_guard lock(orderMutex); order.push_back(n); };
    if (!queue.push(1, [&, gate] { gate.wait(); record(1); })) return fail(190, "first push must start drain");
    std::thread worker([&] { queue.drain(1); });
    // 처리 중에 들어온 작업은 drain을 새로 시작하지 않고 뒤에 붙는다.
    if (queue.push(1, [&] { record(2); })) return fail(191, "push while busy started drain");
    if (queue.push(1, [&] { record(3); })) return fail(192, "push while busy started drain");
    if (queue.pending(1) != 3) return fail(193, "pending count");
    // 다른 채널은 따로 돈다.
    if (!queue.push(2, [&] { record(9); })) return fail(194, "other channel blocked");
    queue.drain(2);
    release.set_value();
    worker.join();
    if (order != std::vector<int>{9, 1, 2, 3}) return fail(195, "queue order");
    if (queue.pending(1) != 0) return fail(196, "queue not emptied");
    if (!queue.push(1, [&] { record(4); })) return fail(197, "drain did not reset after empty");
    queue.drain(1);
    return 0;
}

int steerTests() {
    const auto body = nlohmann::json::parse(hc::buildSteerBody("방금 건 취소하고 \"A\"로 해 줘"), nullptr, false);
    if (body.is_discarded() || body.value("text", "") != "방금 건 취소하고 \"A\"로 해 줘") return fail(200, "steer body text");

    const auto done = hc::parseRunStatus(
        R"({"status":"completed","output":"답","error":null,"session_id":"s2","pending_steer":"늦게 온 말"})");
    if (done.status != "completed" || done.output != "답" || done.sessionId != "s2") return fail(201, "run status fields");
    // 끝나기 직전에 받은 steer는 다음 run으로 다시 보내야 한다.
    if (done.pendingSteer != "늦게 온 말") return fail(202, "pending steer");
    if (!done.ended()) return fail(203, "completed must end");

    const auto running = hc::parseRunStatus(R"({"status":"running","output":null,"error":null})");
    if (running.ended() || !running.output.empty() || !running.pendingSteer.empty()) return fail(204, "running status");
    for (const std::string s : {"failed", "cancelled", "interrupted"})
        if (!hc::parseRunStatus(R"({"status":")" + s + R"(","error":"e"})").ended()) return fail(205, "terminal " + s);
    if (hc::parseRunStatus(R"({"status":"failed","error":"boom"})").error != "boom") return fail(206, "error field");
    if (!hc::parseRunStatus("not json").status.empty()) return fail(207, "garbage status");
    return 0;
}

int sessionTipTests() {
    const auto path = std::filesystem::temp_directory_path() / "hermeschat-tip.json";
    std::filesystem::remove(path);
    constexpr std::int64_t T0 = 1'800'000'000;
    {
        hc::SessionStore store(path.string());
        if (store.liveSessionId(42) != "bumblebee-42-0") return fail(150, "live id defaults to base");
        store.setTip(42, "20261209_123456_abcd");
        if (store.liveSessionId(42) != "20261209_123456_abcd") return fail(151, "tip not used");
        // 요청은 계속 기준 ID로 보낸다(Hermes가 tip으로 이어 준다).
        if (store.sessionId(42) != "bumblebee-42-0") return fail(152, "base id changed by tip");
        store.touch(42, T0);
        const auto previous = store.rotateIfIdle(42, T0 + 300, 300);
        if (!previous || *previous != "20261209_123456_abcd") return fail(153, "idle rotate did not return tip");
        if (store.liveSessionId(42) != "bumblebee-42-1") return fail(154, "tip survived rotate");
        store.setTip(7, "tip-7");
        store.rotate(7);
        if (store.liveSessionId(7) != "bumblebee-7-1") return fail(155, "manual rotate kept tip");
        store.setTip(9, "tip-9");
    }
    hc::SessionStore reloaded(path.string());
    if (reloaded.liveSessionId(9) != "tip-9") return fail(156, "tip not persisted");
    std::filesystem::remove(path);
    return 0;
}

int parseSseTests() {
    using hc::parseSseLine;
    if (parseSseLine(": open") || parseSseLine("id: 3") || parseSseLine("") || parseSseLine("data: not json"))
        return fail(40, "non-event line accepted");

    auto e = parseSseLine(R"(data: {"event": "tool.started", "tool": "terminal", "preview": "ls -la", "seq": 0})");
    if (!e || e->type != "tool.started" || e->tool != "terminal" || e->preview != "ls -la") return fail(41, "tool.started");
    e = parseSseLine(R"(data: {"event": "tool.completed", "tool": "terminal", "error": true})");
    if (!e || e->type != "tool.completed" || !e->isError) return fail(42, "tool.completed error flag");
    e = parseSseLine(R"(data: {"event": "message.delta", "delta": "안녕"})");
    if (!e || e->text != "안녕") return fail(43, "delta text");
    e = parseSseLine(R"(data: {"event": "approval.request", "kind": "approval", "prompt_id": "p1", "execution_generation": 2,
        "command": "rm -rf /x", "description": "recursive delete", "choices": ["once", "session", "always", "deny"]})");
    if (!e || e->type != "approval.request" || e->promptId != "p1" || e->generation != 2 || e->command != "rm -rf /x" ||
        e->description != "recursive delete" || e->choices.size() != 4)
        return fail(44, "approval.request fields");
    // 레거시 경로는 prompt_id 대신 request_id를 쓴다.
    e = parseSseLine(R"(data: {"event": "approval.request", "request_id": "r9", "command": "x"})");
    if (!e || e->promptId != "r9") return fail(45, "request_id fallback");
    e = parseSseLine(R"(data: {"event": "clarify.request", "prompt_id": "c1", "execution_generation": 1,
        "question": "어느 쪽?", "choices": ["A", "B"], "multi_select": false})");
    if (!e || e->question != "어느 쪽?" || e->choices != std::vector<std::string>{"A", "B"} || e->multiSelect)
        return fail(46, "clarify.request fields");
    e = parseSseLine(R"(data: {"event": "run.failed", "error": "boom"})");
    if (!e || e->error != "boom" || !e->terminal()) return fail(47, "run.failed");
    for (const char* t : {"run.completed", "run.cancelled", "run.interrupted"}) {
        e = parseSseLine(std::string("data: {\"event\": \"") + t + "\"}");
        if (!e || !e->terminal()) return fail(48, std::string("terminal: ") + t);
    }
    e = parseSseLine(R"(data: {"event": "tool.started", "tool": "x"})");
    if (e->terminal()) return fail(49, "tool event marked terminal");
    return 0;
}

int progressTests() {
    hc::Progress progress;
    std::string view = progress.render(0);
    if (!contains(view, "작업 중")) return fail(50, "initial view: " + view);

    auto ev = [](const char* json) { return *hc::parseSseLine(std::string("data: ") + json); };
    if (!progress.apply(ev(R"({"event":"tool.started","tool":"terminal","preview":"ls -la"})"))) return fail(51, "start not a change");
    view = progress.render(5);
    if (!contains(view, "terminal") || !contains(view, "ls -la") || !contains(view, "5초")) return fail(52, "running view: " + view);
    progress.apply(ev(R"({"event":"tool.completed","tool":"terminal","error":false})"));
    progress.apply(ev(R"({"event":"tool.started","tool":"read_file","preview":"a.cpp"})"));
    progress.apply(ev(R"({"event":"tool.completed","tool":"read_file","error":true})"));
    view = progress.render(9);
    if (!contains(view, "✅") || !contains(view, "❌") || progress.toolCount() != 2) return fail(53, "states: " + view);
    // delta는 표시를 바꾸지 않는다(최종 답은 따로 보낸다).
    if (progress.apply(ev(R"({"event":"message.delta","delta":"x"})"))) return fail(54, "delta changed view");
    // 승인 대기 상태가 보인다.
    progress.apply(ev(R"({"event":"approval.request","prompt_id":"p","command":"rm"})"));
    if (!contains(progress.render(10), "승인")) return fail(55, "approval phase not shown");
    progress.apply(ev(R"({"event":"tool.started","tool":"terminal","preview":"rm"})"));
    if (contains(progress.render(11), "승인 대기")) return fail(56, "approval phase not cleared");
    // 단계가 많으면 앞부분을 접고 한도 안에 들어온다.
    for (int i = 0; i < 40; ++i) {
        progress.apply(ev(R"({"event":"tool.started","tool":"terminal","preview":"echo many"})"));
        progress.apply(ev(R"({"event":"tool.completed","tool":"terminal"})"));
    }
    view = progress.render(60, "완료");
    if (discordLength(view) > 1900 || !contains(view, "외 ") || !contains(view, "완료")) return fail(57, "collapsed view");
    // 긴 preview와 백틱은 잘라내고 정리한다.
    hc::Progress p2;
    p2.apply(ev(R"({"event":"tool.started","tool":"terminal","preview":"echo `whoami` aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"})"));
    view = p2.render(1);
    if (contains(view, "`whoami`") || discordLength(view) > 200) return fail(58, "preview sanitize: " + view);
    return 0;
}

int buttonIdTests() {
    const std::string id = hc::buttonId("a1b2", "session");
    if (id.size() > 100) return fail(60, "custom_id too long");
    auto parsed = hc::parseButtonId(id);
    if (!parsed || parsed->first != "a1b2" || parsed->second != "session") return fail(61, "roundtrip");
    if (hc::parseButtonId("other:1:2") || hc::parseButtonId("hermes:only")) return fail(62, "foreign id accepted");
    return 0;
}

// 가짜 curl: 인자를 무시하고 지정한 내용을 출력한다.
std::string fakeCurl(const std::string& name, const std::string& output, int exitCode = 0) {
    const auto path = std::filesystem::temp_directory_path() / ("hermeschat-" + name + ".sh");
    std::ofstream script(path);
    script << "#!/bin/sh\ncat <<'OUT'\n" << output << "\nOUT\nexit " << exitCode << "\n";
    script.close();
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path.string();
}

int requestTests() {
    hc::Api api{"http://x", "k", 5};
    // 실제 curl -w "\n%{http_code}" 출력 모양: 본문 + 개행 + 상태 코드 (ProcessRunner가 끝에 개행을 붙인다)
    api.curl = fakeCurl("ok", "{\"run_id\":\"run_1\"}\n202");
    auto r = hc::request(api, "POST", "/v1/runs", "{}");
    if (!r.ok || r.status != 202 || nlohmann::json::parse(r.body).value("run_id", "") != "run_1") return fail(70, "2xx: " + r.error);

    api.curl = fakeCurl("401", "{\"error\":\"unauthorized\"}\n401");
    r = hc::request(api, "GET", "/v1/runs/x");
    if (r.ok || r.status != 401 || !contains(r.error, "401")) return fail(71, "401 not reported: " + r.error);

    api.curl = fakeCurl("timeout", "000", 28);
    r = hc::request(api, "GET", "/v1/runs/x");
    if (r.ok || !contains(r.error, "시간 초과")) return fail(72, "timeout not reported: " + r.error);

    api.curl = fakeCurl("refused", "000", 7);
    r = hc::request(api, "GET", "/v1/runs/x");
    if (r.ok || !contains(r.error, "연결 실패")) return fail(73, "connect failure not reported: " + r.error);
    return 0;
}

// 가짜 curl: 받은 인자를 기록하고 지정한 내용을 출력한다.
std::string recordingCurl(const std::string& name, const std::string& output, int exitCode,
                          const std::filesystem::path& argsFile) {
    const auto path = std::filesystem::temp_directory_path() / ("hermeschat-" + name + ".sh");
    std::ofstream script(path);
    script << "#!/bin/sh\nprintf '%s\\n' \"$@\" > '" << argsFile.string() << "'\ncat <<'OUT'\n" << output
           << "\nOUT\nexit " << exitCode << "\n";
    script.close();
    std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    return path.string();
}

int hermesAliveTests() {
    const auto argsFile = std::filesystem::temp_directory_path() / "hermeschat-alive-args.txt";
    hc::Api api{"http://pc:8642", "k", 3600};
    api.curl = recordingCurl("alive", "{\"status\": \"ok\"}\n200", 0, argsFile);
    if (!hc::hermesAlive(api)) return fail(130, "healthy Hermes reported down");
    std::ifstream in(argsFile);
    std::vector<std::string> args;
    for (std::string line; std::getline(in, line);) args.push_back(line);
    if (std::find(args.begin(), args.end(), "http://pc:8642/v1/health") == args.end()) return fail(131, "health URL not used");
    // 본 요청 제한 시간(3600초)이 아니라 짧은 제한 시간을 쓴다.
    const auto maxTime = std::find(args.begin(), args.end(), "--max-time");
    if (maxTime == args.end() || std::next(maxTime) == args.end() || *std::next(maxTime) != "5")
        return fail(132, "health check not time-limited to 5s");
    api.curl = fakeCurl("alive-refused", "000", 7);
    if (hc::hermesAlive(api)) return fail(133, "refused connection reported alive");
    api.curl = fakeCurl("alive-timeout", "000", 28);
    if (hc::hermesAlive(api)) return fail(134, "timeout reported alive");
    api.curl = fakeCurl("alive-503", "{\"error\":\"starting\"}\n503");
    if (hc::hermesAlive(api)) return fail(135, "503 reported alive");
    std::filesystem::remove(argsFile);
    return 0;
}

int streamEventsTests() {
    hc::Api api{"http://x", "k", 5};
    api.curl = fakeCurl("sse",
        ": open\n\n"
        "id: 0\ndata: {\"event\": \"tool.started\", \"tool\": \"terminal\", \"preview\": \"ls\"}\n\n"
        "id: 1\ndata: {\"event\": \"tool.completed\", \"tool\": \"terminal\"}\n\n"
        "id: 2\ndata: {\"event\": \"run.completed\"}\n\n"
        "id: 3\ndata: {\"event\": \"tool.started\", \"tool\": \"after-terminal\"}");
    std::vector<std::string> seen;
    const int code = hc::streamEvents(api, "run_1", [&](const hc::RunEvent& e) {
        seen.push_back(e.type);
        return !e.terminal();  // 종료 이벤트에서 멈춘다
    });
    if (seen != std::vector<std::string>{"tool.started", "tool.completed", "run.completed"})
        return fail(80, "stream events order/stop");
    (void)code;
    return 0;
}

int sessionStoreTests() {
    const auto path = std::filesystem::temp_directory_path() / "hermeschat-sessions.json";
    std::filesystem::remove(path);
    {
        hc::SessionStore store(path.string());
        if (store.sessionId(42) != "bumblebee-42-0") return fail(90, "default generation");
        if (store.rotate(42) != "bumblebee-42-1") return fail(91, "rotate");
        if (store.sessionId(42) != "bumblebee-42-1") return fail(92, "rotated id not kept");
        if (store.sessionId(7) != "bumblebee-7-0") return fail(93, "other channel affected");
    }
    // 재시작(새 인스턴스) 후에도 유지된다.
    hc::SessionStore reloaded(path.string());
    if (reloaded.sessionId(42) != "bumblebee-42-1") return fail(94, "generation not persisted");
    // 깨진 파일은 기본값으로 시작한다.
    { std::ofstream broken(path); broken << "{not json"; }
    hc::SessionStore recovered(path.string());
    if (recovered.sessionId(42) != "bumblebee-42-0") return fail(95, "broken file not tolerated");
    std::filesystem::remove(path);
    return 0;
}

int threadNameTests() {
    using hc::threadName;
    if (threadName("  오늘 날씨 어때?  ") != "오늘 날씨 어때?") return fail(100, "thread name not trimmed");
    // 첫 줄만 쓴다.
    if (threadName("첫 줄 질문\n둘째 줄 설명") != "첫 줄 질문") return fail(101, "thread name not first line");
    // 비면 기본 이름
    if (threadName("   \n  ") != "Hermes 대화") return fail(102, "empty thread name fallback");
    // 100 UTF-16 code unit 이하, UTF-8 문자를 깨지 않는다.
    std::string korean;
    for (int i = 0; i < 300; ++i) korean += "가";
    const std::string cut = threadName(korean);
    if (discordLength(cut) > 100 || cut.empty()) return fail(103, "thread name exceeds limit");
    if (korean.rfind(cut.substr(0, cut.size() - std::string("…").size()), 0) != 0) return fail(104, "thread name broke text");
    if (!contains(cut, "…")) return fail(105, "truncated thread name lacks ellipsis");
    return 0;
}

int idleSessionTests() {
    const auto path = std::filesystem::temp_directory_path() / "hermeschat-idle.json";
    std::filesystem::remove(path);
    constexpr std::int64_t T0 = 1'800'000'000, IDLE = 300;
    {
        hc::SessionStore store(path.string());
        // 활동 기록이 없는 채널은 교체하지 않는다(스레드·서버 채널).
        if (store.rotateIfIdle(42, T0 + 10'000, IDLE)) return fail(110, "untouched channel rotated");
        store.touch(42, T0);
        if (!store.idleChannels(T0 + IDLE - 1, IDLE).empty()) return fail(111, "idle too early");
        if (store.rotateIfIdle(42, T0 + IDLE - 1, IDLE)) return fail(112, "rotated before idle");
        if (store.idleChannels(T0 + IDLE, IDLE) != std::vector<std::uint64_t>{42}) return fail(113, "idle channel missing");
        // 새 활동은 유휴 시계를 다시 시작한다.
        store.touch(42, T0 + 200);
        if (store.rotateIfIdle(42, T0 + IDLE, IDLE)) return fail(114, "touch did not reset idle clock");
        const auto previous = store.rotateIfIdle(42, T0 + 200 + IDLE, IDLE);
        if (!previous || *previous != "bumblebee-42-0") return fail(115, "idle rotate did not return previous session");
        if (store.sessionId(42) != "bumblebee-42-1") return fail(116, "idle rotate did not advance generation");
        // 교체 뒤에는 다시 활동할 때까지 대상이 아니다.
        if (!store.idleChannels(T0 + 100'000, IDLE).empty()) return fail(117, "rotated channel still idle");
        if (store.rotateIfIdle(42, T0 + 100'000, IDLE)) return fail(118, "rotated twice without activity");
        // /new 도 활동 기록을 지운다.
        store.touch(7, T0);
        store.rotate(7);
        if (!store.idleChannels(T0 + 100'000, IDLE).empty()) return fail(119, "manual rotate kept idle record");
        store.touch(9, T0);
        store.addThread(555);
    }
    // 재시작 후에도 활동 기록·스레드·세대가 유지된다.
    {
        hc::SessionStore reloaded(path.string());
        if (reloaded.sessionId(42) != "bumblebee-42-1") return fail(120, "generation lost with new format");
        if (reloaded.idleChannels(T0 + IDLE, IDLE) != std::vector<std::uint64_t>{9}) return fail(121, "activity not persisted");
        if (!reloaded.isThread(555) || reloaded.isThread(556)) return fail(122, "thread not persisted");
    }
    // 이전 형식(채널 → 세대 숫자)도 읽는다.
    { std::ofstream legacy(path); legacy << R"({"42": 3})"; }
    {
        hc::SessionStore legacy(path.string());
        if (legacy.sessionId(42) != "bumblebee-42-3") return fail(123, "legacy format not loaded");
    }
    std::filesystem::remove(path);
    return 0;
}
}

int main() {
    for (int (*test)() : {extractPromptTests, splitMessageTests, composePromptTests, runBodyTests, parseSseTests,
                          progressTests, buttonIdTests, requestTests, streamEventsTests, sessionStoreTests,
                          threadNameTests, idleSessionTests, hermesAliveTests, topicSplitTests,
                          sessionTipTests, topicArchiveTests, topicTextTests, channelQueueTests, steerTests}) {
        if (const int r = test(); r != 0) return r;
    }
    return 0;
}
