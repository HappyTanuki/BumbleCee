#include <Chat/HermesChat.hpp>

#include <Utils/ProcessRunner.hpp>
#include <dpp/nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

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

namespace {

// JSON 값이 문자열이면 그대로, 아니면 빈 문자열
std::string stringField(const nlohmann::json& json, const char* key) {
    const auto it = json.find(key);
    return (it != json.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

std::string humanSize(std::uint64_t bytes) {
    char buffer[32];
    if (bytes >= 1024 * 1024)
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024)
        std::snprintf(buffer, sizeof(buffer), "%.1f KB", bytes / 1024.0);
    else
        std::snprintf(buffer, sizeof(buffer), "%llu B", static_cast<unsigned long long>(bytes));
    return buffer;
}

std::string humanDuration(std::int64_t seconds) {
    if (seconds < 60) return std::to_string(seconds) + "초";
    return std::to_string(seconds / 60) + "분 " + std::to_string(seconds % 60) + "초";
}

// 진행 표시용 preview: 백틱·개행 제거, 코드포인트 기준 길이 제한
std::string sanitizePreview(std::string_view preview, std::size_t maxCodepoints = 60) {
    std::string out;
    std::size_t count = 0;
    for (std::size_t i = 0; i < preview.size();) {
        const std::size_t n = std::min(codepointBytes(static_cast<unsigned char>(preview[i])), preview.size() - i);
        const char c = preview[i];
        if (count == maxCodepoints) {
            out += "…";
            break;
        }
        if (c == '`') {
            // 백틱은 버린다(코드 스팬을 깨뜨림)
        } else if (c == '\n' || c == '\r' || c == '\t') {
            out += ' ';
            ++count;
        } else {
            out.append(preview.substr(i, n));
            ++count;
        }
        i += n;
    }
    return trim(out);
}

}  // namespace

std::string composePrompt(std::string_view text, const std::vector<Attachment>& attachments) {
    std::string prompt = trim(text);
    if (attachments.empty()) return prompt;
    if (!prompt.empty()) prompt += "\n\n";
    prompt += "[Discord 첨부 파일 — 필요하면 URL에서 직접 내려받아 확인]";
    for (const auto& file : attachments) {
        prompt += "\n- " + file.filename + " (" + (file.contentType.empty() ? "unknown" : file.contentType) + ", " +
                  humanSize(file.size) + "): " + file.url;
    }
    return prompt;
}

std::string buildRunBody(std::string_view input, std::string_view sessionId, std::string_view instructions,
                         std::string_view model, std::string_view provider) {
    nlohmann::json body = {
        {"input", std::string(input)},
        {"session_id", std::string(sessionId)},
        {"instructions", std::string(instructions)},
    };
    if (!model.empty()) body["model"] = std::string(model);
    if (!provider.empty()) body["provider"] = std::string(provider);
    return body.dump();
}

std::string buildSteerBody(std::string_view text) { return nlohmann::json{{"text", std::string(text)}}.dump(); }

bool RunStatus::ended() const {
    return status == "completed" || status == "failed" || status == "cancelled" || status == "interrupted";
}

RunStatus parseRunStatus(std::string_view body) {
    RunStatus result;
    const auto json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.is_object()) return result;
    // null 필드(진행 중인 output·error)는 빈 문자열로 둔다.
    auto text = [&](const char* key) {
        return json.contains(key) && json[key].is_string() ? json[key].get<std::string>() : std::string();
    };
    result.status = text("status");
    result.output = text("output");
    result.error = text("error");
    result.sessionId = text("session_id");
    result.pendingSteer = text("pending_steer");
    return result;
}

TopicSplit extractTopicSplit(std::string_view output) {
    const std::string text = trim(output);
    const auto lineStart = text.rfind('\n');
    const std::string last = trim(lineStart == std::string::npos ? text : text.substr(lineStart + 1));
    // 마지막 줄이 [[새주제: 제목]] 또는 [[이전주제: 번호]]인지 본다.
    auto inner = [&](const std::string& open) -> std::optional<std::string> {
        if (last.rfind(open, 0) != 0 || last.size() < open.size() + 2 || last.compare(last.size() - 2, 2, "]]") != 0)
            return std::nullopt;
        return trim(std::string_view(last).substr(open.size(), last.size() - open.size() - 2));
    };
    const auto topicTitle = inner("[[새주제:");
    const auto resumeIndex = topicTitle ? std::optional<std::string>() : inner("[[이전주제:");
    if (!topicTitle && !resumeIndex) return {std::string(output), std::nullopt};
    TopicSplit split;
    split.text = lineStart == std::string::npos ? "" : trim(text.substr(0, lineStart));
    if (topicTitle && !topicTitle->empty()) split.title = threadName(*topicTitle);
    if (resumeIndex) {
        try {
            const int index = std::stoi(*resumeIndex);
            if (index > 0) split.resume = index;
        } catch (...) {
        }
    }
    return split;
}

namespace {
// UTF-8 문자를 깨지 않고 maxBytes 이하로 자른다.
std::string clampUtf8(std::string text, std::size_t maxBytes) {
    if (text.size() <= maxBytes) return text;
    std::size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return text.substr(0, cut) + "…";
}
}  // namespace

TopicSummary parseTopicSummary(std::string_view text) {
    std::string body = trim(text);
    TopicSummary result{"이전 주제", ""};
    static const std::string PREFIX = "제목:";
    if (body.rfind(PREFIX, 0) == 0) {
        const auto end = body.find('\n');
        const std::string title = trim(std::string_view(body).substr(
            PREFIX.size(), end == std::string::npos ? std::string::npos : end - PREFIX.size()));
        if (!title.empty()) result.title = threadName(title);
        body = end == std::string::npos ? "" : trim(std::string_view(body).substr(end + 1));
    }
    result.summary = clampUtf8(body, 1500);
    return result;
}

std::string topicSummaryPrompt(bool excludeLast) {
    const std::string scope = excludeLast ? "주제가 바뀌어 지금까지의 대화를 보관한다. 마지막 질문은 빼고, 그 전까지 다룬 주제를"
                                          : "대화가 쉬어 이 세션을 닫고 보관한다. 이 세션에서 다룬 내용 전체를";
    return "[BumbleBee 내부 요청] " + scope +
           " 나중에 이어갈 수 있게 압축 요약해라. 첫 줄은 `제목: <그 주제의 짧은 제목>`, 다음 줄부터 핵심 사실·결정·"
           "미해결 사항을 600자 이내로 쓴다. 도구는 쓰지 않는다.";
}

std::string idleSeed(const TopicArchive& previous) {
    return "직전 DM 세션(" + previous.sessionId + ")은 대화가 쉬어 닫혔다. 그 세션의 압축 요약 — '" + previous.title +
           "':\n" + previous.summary +
           "\n요약에 없는 세부가 필요하면 session_search 도구에 session_id=\"" + previous.sessionId +
           "\"를 주어 원본을 읽는다.";
}

std::string topicSeed(std::string_view question, std::string_view answer, const std::optional<TopicArchive>& resumed) {
    std::string seed = "같은 DM 대화의 연속이다. 주제 전환 직전의 마지막 질문과 답:\nQ: " + clampUtf8(trim(question), 1500) +
                       "\nA: " + clampUtf8(trim(answer), 1500);
    if (resumed)
        seed += "\n지금 주제는 이전에 보관했던 '" + resumed->title + "'로 돌아온 것이다. 그 주제의 압축 요약:\n" +
                resumed->summary + "\n세부가 필요하면 session_search 도구에 session_id=\"" + resumed->sessionId +
                "\"를 주어 원본을 읽는다.";
    return seed;
}

std::string dmTopicInstructions(const std::vector<TopicArchive>& topics, std::string_view seed) {
    std::string text;
    if (!seed.empty()) text += "\n\n[이어받은 맥락]\n" + std::string(seed);
    text += "\n\nDM 주제 관리: 새 주제면 답 마지막 줄에 `[[새주제: 제목]]`을 붙인다. 지금까지의 주제는 압축 보관되고 "
            "다음 질문부터 새 세션으로 이어진다.";
    if (topics.empty()) return text;
    text += " 보관된 주제의 원본 대화는 session_search 도구에 괄호 속 session_id를 주어 읽을 수 있다(요약으로 부족할 때만)."
            " 사용자가 아래 보관된 이전 주제로 돌아왔다고 판단되면 그 요약을 참고해 답하고, `[[새주제]]` 대신 답 마지막 "
            "줄에 `[[이전주제: 번호]]`를 붙인다. 그러면 다음 질문부터 그 주제의 요약을 이어받은 새 세션으로 이어진다.\n"
            "[보관된 이전 주제]";
    for (std::size_t i = 0; i < topics.size(); ++i)
        text += "\n[" + std::to_string(i + 1) + "] " + topics[i].title + " (원본 " + topics[i].sessionId + "): " +
                topics[i].summary;
    return text;
}

std::string sessionIdFor(std::uint64_t channelId, int generation) {
    return "bumblebee-" + std::to_string(channelId) + "-" + std::to_string(generation);
}

bool RunEvent::terminal() const {
    return type == "run.completed" || type == "run.failed" || type == "run.cancelled" || type == "run.interrupted";
}

std::optional<RunEvent> parseSseLine(std::string_view line) {
    constexpr std::string_view prefix = "data:";
    if (line.substr(0, prefix.size()) != prefix) return std::nullopt;
    const nlohmann::json json = nlohmann::json::parse(line.substr(prefix.size()), nullptr, false);
    if (json.is_discarded() || !json.is_object()) return std::nullopt;

    RunEvent event;
    event.type = stringField(json, "event");
    if (event.type.empty()) return std::nullopt;
    event.tool = stringField(json, "tool");
    event.preview = stringField(json, "preview");
    event.text = stringField(json, "delta");
    if (event.text.empty()) event.text = stringField(json, "text");
    // tool.completed의 error는 bool, run.failed의 error는 문자열
    if (const auto it = json.find("error"); it != json.end()) {
        if (it->is_boolean()) event.isError = it->get<bool>();
        else if (it->is_string()) event.error = it->get<std::string>();
        else if (it->is_object()) event.error = stringField(*it, "message");
    }
    event.promptId = stringField(json, "prompt_id");
    if (event.promptId.empty()) event.promptId = stringField(json, "request_id");
    if (const auto it = json.find("execution_generation"); it != json.end() && it->is_number_integer())
        event.generation = it->get<std::int64_t>();
    event.command = stringField(json, "command");
    event.description = stringField(json, "description");
    event.question = stringField(json, "question");
    if (const auto it = json.find("choices"); it != json.end() && it->is_array())
        for (const auto& choice : *it)
            if (choice.is_string()) event.choices.push_back(choice.get<std::string>());
    if (const auto it = json.find("multi_select"); it != json.end() && it->is_boolean())
        event.multiSelect = it->get<bool>();
    return event;
}

bool Progress::apply(const RunEvent& event) {
    if (event.type == "tool.started") {
        steps.push_back({event.tool, sanitizePreview(event.preview)});
        phase.clear();
        return true;
    }
    if (event.type == "tool.completed" || event.type == "tool.failed") {
        // 같은 도구의 가장 최근 실행 중 단계를 끝낸다.
        for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
            if (it->state == Step::State::Running && (event.tool.empty() || it->tool == event.tool)) {
                it->state = (event.isError || event.type == "tool.failed") ? Step::State::Failed : Step::State::Ok;
                return true;
            }
        }
        return false;
    }
    if (event.type == "approval.request") { phase = "🔐 승인 대기 중"; return true; }
    if (event.type == "clarify.request") { phase = "❓ 답변 대기 중"; return true; }
    if (event.type == "run.queued") { phase = "⏸️ 앞선 작업이 끝나길 기다리는 중"; return true; }
    if (event.type == "approval.responded" || event.type == "approval.settled" || event.type == "clarify.settled") {
        const bool changed = !phase.empty();
        phase.clear();
        return changed;
    }
    return false;
}

std::string Progress::render(std::int64_t elapsedSeconds, std::string_view finished) const {
    std::string view = finished.empty()
        ? "⏳ 작업 중 · " + humanDuration(elapsedSeconds)
        : std::string(finished) + " · 도구 " + std::to_string(steps.size()) + "개 · " + humanDuration(elapsedSeconds);
    if (!phase.empty() && finished.empty()) view += "\n" + phase;

    constexpr std::size_t maxShown = 10;
    const std::size_t hidden = steps.size() > maxShown ? steps.size() - maxShown : 0;
    if (hidden > 0) view += "\n… 외 " + std::to_string(hidden) + "개";
    for (std::size_t i = hidden; i < steps.size(); ++i) {
        const Step& step = steps[i];
        const char* icon = step.state == Step::State::Running ? "🔄" : step.state == Step::State::Ok ? "✅" : "❌";
        view += "\n" + std::string(icon) + " " + step.tool;
        if (!step.preview.empty()) view += " `" + step.preview + "`";
    }
    return view;
}

std::string buttonId(std::string_view token, std::string_view choice) {
    return "hermes:" + std::string(token) + ":" + std::string(choice);
}

std::optional<std::pair<std::string, std::string>> parseButtonId(std::string_view customId) {
    constexpr std::string_view prefix = "hermes:";
    if (customId.substr(0, prefix.size()) != prefix) return std::nullopt;
    const std::string_view rest = customId.substr(prefix.size());
    const auto colon = rest.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= rest.size()) return std::nullopt;
    return std::make_pair(std::string(rest.substr(0, colon)), std::string(rest.substr(colon + 1)));
}

HttpResult request(const Api& api, std::string_view method, std::string_view path, std::string_view body) {
    // 셸을 거치지 않고 인자 배열로 curl 실행; 마지막 줄에 HTTP 상태 코드를 덧붙인다.
    std::vector<std::string> arguments{
        "-sS", "--max-time", std::to_string(api.timeoutSeconds),
        "-X", std::string(method), api.baseUrl + std::string(path),
        "-H", "Authorization: Bearer " + api.apiKey,
        "-H", "Content-Type: application/json",
        "-w", "\n%{http_code}",
    };
    if (!body.empty()) {
        arguments.push_back("--data-binary");
        arguments.push_back(std::string(body));
    }
    const ProcessResult result = ProcessRunner::run({.executable = api.curl, .arguments = arguments});

    HttpResult http;
    if (result.exitCode != 0) {
        const std::string reason = result.exitCode == 28 ? "응답 시간 초과" : "연결 실패";
        http.error = "Hermes " + reason + " (curl " + std::to_string(result.exitCode) + ")";
        return http;
    }
    // ProcessRunner는 줄마다 '\n'을 붙이므로 끝 개행을 걷어낸 뒤 마지막 줄(상태 코드)을 분리한다.
    std::string output = result.standardOutput;
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
        output.pop_back();
    const auto split = output.rfind('\n');
    const std::string status = trim(split == std::string::npos ? output : output.substr(split + 1));
    http.body = split == std::string::npos ? "" : output.substr(0, split);
    try {
        http.status = std::stoi(status);
    } catch (...) {
        http.status = 0;
    }
    http.ok = http.status >= 200 && http.status < 300;
    if (!http.ok) {
        http.error = "Hermes 오류 (HTTP " + status + ")";
        const nlohmann::json json = nlohmann::json::parse(http.body, nullptr, false);
        if (!json.is_discarded() && json.is_object() && json.contains("error")) {
            const auto& error = json["error"];
            const std::string message = error.is_string() ? error.get<std::string>()
                                      : error.is_object() ? stringField(error, "message") : "";
            if (!message.empty()) http.error += ": " + message;
        }
    }
    return http;
}

bool hermesAlive(const Api& api, int timeoutSeconds) {
    Api quick = api;
    quick.timeoutSeconds = timeoutSeconds;
    return request(quick, "GET", "/v1/health").ok;
}

int streamEvents(const Api& api, std::string_view runId, const std::function<bool(const RunEvent&)>& onEvent) {
    return ProcessRunner::runStreaming(
        {.executable = api.curl,
         .arguments = {"-sS", "-N", "--max-time", std::to_string(api.timeoutSeconds),
                       "-H", "Authorization: Bearer " + api.apiKey,
                       api.baseUrl + "/v1/runs/" + std::string(runId) + "/events"}},
        [&](const std::string& line) {
            const auto event = parseSseLine(line);
            return event ? onEvent(*event) : true;
        });
}

std::string threadName(std::string_view prompt) {
    constexpr std::size_t LIMIT = 100;  // Discord 스레드 이름 한도(UTF-16 code unit)
    std::string line = trim(prompt.substr(0, prompt.find('\n')));
    if (line.empty()) return "Hermes 대화";
    std::size_t units = 0, at = 0, keep = 0;
    // 말줄임표(1 unit) 자리를 남겨 두고 자를 위치를 찾는다.
    while (at < line.size()) {
        const std::size_t bytes = codepointBytes(static_cast<unsigned char>(line[at]));
        const std::size_t width = bytes == 4 ? 2 : 1;
        if (units + width > LIMIT - 1 && keep == 0) keep = at;
        units += width;
        at += bytes;
    }
    if (units <= LIMIT) return line;
    return trim(std::string_view(line).substr(0, keep)) + "…";
}

bool ChannelQueue::push(std::uint64_t channelId, std::function<void()> job) {
    std::lock_guard lock(mutex);
    auto& queue = queues[channelId];
    queue.push_back(std::move(job));
    return queue.size() == 1;
}

void ChannelQueue::drain(std::uint64_t channelId) {
    for (;;) {
        std::function<void()> job;
        {
            std::lock_guard lock(mutex);
            const auto it = queues.find(channelId);
            if (it == queues.end() || it->second.empty()) return;
            job = it->second.front();
        }
        job();
        std::lock_guard lock(mutex);
        auto& queue = queues[channelId];
        queue.erase(queue.begin());
        if (queue.empty()) {
            queues.erase(channelId);
            return;
        }
    }
}

std::size_t ChannelQueue::pending(std::uint64_t channelId) const {
    std::lock_guard lock(mutex);
    const auto it = queues.find(channelId);
    return it == queues.end() ? 0 : it->second.size();
}

SessionStore::SessionStore(std::string p) : path(std::move(p)) { load(); }

std::string SessionStore::sessionId(std::uint64_t channelId) {
    std::lock_guard lock(mutex);
    const auto it = generations.find(channelId);
    return sessionIdFor(channelId, it == generations.end() ? 0 : it->second);
}

std::string SessionStore::rotate(std::uint64_t channelId) {
    std::lock_guard lock(mutex);
    const int generation = ++generations[channelId];
    lastActivity.erase(channelId);
    tips.erase(channelId);
    seeds.erase(channelId);
    save();
    return sessionIdFor(channelId, generation);
}

constexpr std::size_t TOPIC_ARCHIVE_LIMIT = 5;

void SessionStore::archiveTopic(std::uint64_t channelId, TopicArchive topic) {
    std::lock_guard lock(mutex);
    auto& list = archives[channelId];
    list.insert(list.begin(), std::move(topic));
    if (list.size() > TOPIC_ARCHIVE_LIMIT) list.resize(TOPIC_ARCHIVE_LIMIT);
    save();
}

std::vector<TopicArchive> SessionStore::topics(std::uint64_t channelId) const {
    std::lock_guard lock(mutex);
    const auto it = archives.find(channelId);
    return it == archives.end() ? std::vector<TopicArchive>{} : it->second;
}

std::optional<TopicArchive> SessionStore::takeTopic(std::uint64_t channelId, int index) {
    std::lock_guard lock(mutex);
    const auto it = archives.find(channelId);
    if (it == archives.end() || index < 1 || static_cast<std::size_t>(index) > it->second.size()) return std::nullopt;
    TopicArchive topic = it->second[index - 1];
    it->second.erase(it->second.begin() + (index - 1));
    save();
    return topic;
}

void SessionStore::setSeed(std::uint64_t channelId, const std::string& seed) {
    std::lock_guard lock(mutex);
    seeds[channelId] = seed;
    save();
}

std::string SessionStore::seed(std::uint64_t channelId) const {
    std::lock_guard lock(mutex);
    const auto it = seeds.find(channelId);
    return it == seeds.end() ? std::string() : it->second;
}

void SessionStore::setTip(std::uint64_t channelId, const std::string& sessionId) {
    std::lock_guard lock(mutex);
    if (sessionId.empty()) return;
    auto& tip = tips[channelId];
    if (tip == sessionId) return;
    tip = sessionId;
    save();
}

std::string SessionStore::liveSessionId(std::uint64_t channelId) {
    std::lock_guard lock(mutex);
    if (const auto tip = tips.find(channelId); tip != tips.end()) return tip->second;
    const auto it = generations.find(channelId);
    return sessionIdFor(channelId, it == generations.end() ? 0 : it->second);
}

void SessionStore::touch(std::uint64_t channelId, std::int64_t now) {
    std::lock_guard lock(mutex);
    lastActivity[channelId] = now;
    save();
}

std::vector<std::uint64_t> SessionStore::idleChannels(std::int64_t now, std::int64_t idleSeconds) const {
    std::lock_guard lock(mutex);
    std::vector<std::uint64_t> idle;
    for (const auto& [channel, at] : lastActivity)
        if (now - at >= idleSeconds) idle.push_back(channel);
    return idle;
}

std::optional<std::string> SessionStore::rotateIfIdle(std::uint64_t channelId, std::int64_t now,
                                                      std::int64_t idleSeconds) {
    std::lock_guard lock(mutex);
    const auto it = lastActivity.find(channelId);
    if (it == lastActivity.end() || now - it->second < idleSeconds) return std::nullopt;
    lastActivity.erase(it);
    int& generation = generations[channelId];
    std::string previous = sessionIdFor(channelId, generation);
    if (const auto tip = tips.find(channelId); tip != tips.end()) {
        previous = tip->second;
        tips.erase(tip);
    }
    ++generation;
    seeds.erase(channelId);
    save();
    return previous;
}

void SessionStore::addThread(std::uint64_t threadId) {
    std::lock_guard lock(mutex);
    if (std::find(threads.begin(), threads.end(), threadId) != threads.end()) return;
    threads.push_back(threadId);
    save();
}

bool SessionStore::isThread(std::uint64_t threadId) const {
    std::lock_guard lock(mutex);
    return std::find(threads.begin(), threads.end(), threadId) != threads.end();
}

void SessionStore::load() {
    std::ifstream file(path);
    if (!file) return;
    const nlohmann::json json = nlohmann::json::parse(file, nullptr, false);
    if (json.is_discarded() || !json.is_object()) return;  // 깨진 파일은 기본값으로 시작
    // 채널 ID 키 → 정수 값 맵을 읽는다. 잘못된 항목은 건너뛴다.
    auto readMap = [](const nlohmann::json& object, auto& into) {
        if (!object.is_object()) return;
        for (const auto& [key, value] : object.items()) {
            if (!value.is_number_integer()) continue;
            try {
                into[std::stoull(key)] = value.get<typename std::decay_t<decltype(into)>::mapped_type>();
            } catch (...) {
            }
        }
    };
    if (!json.contains("generations")) {  // 이전 형식: 채널 → 세대
        readMap(json, generations);
        return;
    }
    readMap(json["generations"], generations);
    if (json.contains("lastActivity")) readMap(json["lastActivity"], lastActivity);
    if (json.contains("seeds") && json["seeds"].is_object())
        for (const auto& [key, value] : json["seeds"].items()) {
            if (!value.is_string()) continue;
            try {
                seeds[std::stoull(key)] = value.get<std::string>();
            } catch (...) {
            }
        }
    if (json.contains("topics") && json["topics"].is_object())
        for (const auto& [key, list] : json["topics"].items()) {
            if (!list.is_array()) continue;
            std::uint64_t channel = 0;
            try {
                channel = std::stoull(key);
            } catch (...) {
                continue;
            }
            for (const auto& item : list)
                if (item.is_object())
                    archives[channel].push_back({item.value("title", std::string()), item.value("summary", std::string()),
                                                 item.value("sessionId", std::string()),
                                                 item.value("at", std::int64_t{0})});
        }
    if (json.contains("tips") && json["tips"].is_object())
        for (const auto& [key, value] : json["tips"].items()) {
            if (!value.is_string()) continue;
            try {
                tips[std::stoull(key)] = value.get<std::string>();
            } catch (...) {
            }
        }
    if (json.contains("threads") && json["threads"].is_array())
        for (const auto& id : json["threads"])
            if (id.is_number_unsigned()) threads.push_back(id.get<std::uint64_t>());
}

void SessionStore::save() const {
    nlohmann::json json = {{"generations", nlohmann::json::object()},
                           {"lastActivity", nlohmann::json::object()},
                           {"threads", threads}};
    for (const auto& [channel, generation] : generations)
        json["generations"][std::to_string(channel)] = generation;
    for (const auto& [channel, at] : lastActivity)
        json["lastActivity"][std::to_string(channel)] = at;
    json["seeds"] = nlohmann::json::object();
    for (const auto& [channel, seed] : seeds)
        json["seeds"][std::to_string(channel)] = seed;
    json["topics"] = nlohmann::json::object();
    for (const auto& [channel, list] : archives) {
        auto& out = json["topics"][std::to_string(channel)] = nlohmann::json::array();
        for (const auto& topic : list)
            out.push_back({{"title", topic.title}, {"summary", topic.summary}, {"sessionId", topic.sessionId},
                           {"at", topic.at}});
    }
    json["tips"] = nlohmann::json::object();
    for (const auto& [channel, tip] : tips)
        json["tips"][std::to_string(channel)] = tip;
    // 임시 파일에 쓰고 교체해 중간에 끊겨도 기존 파일을 지킨다.
    const std::string temporary = path + ".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        file << json.dump(2);
    }
    std::error_code ignored;
    std::filesystem::rename(temporary, path, ignored);
}

}  // namespace bumbleBee::hermesChat
