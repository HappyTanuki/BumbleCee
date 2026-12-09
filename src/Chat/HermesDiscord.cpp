#include <Chat/HermesDiscord.hpp>

#include <Settings/SettingsManager.hpp>
#include <dpp/nlohmann/json.hpp>

#include <algorithm>
#include <future>
#include <thread>

namespace bumbleBee {
namespace {

using Clock = std::chrono::steady_clock;

// DM 유휴 교체 시간은 설정(HERMES_DM_IDLE_SECONDS, 0이면 끔)에서 읽는다.
constexpr int IDLE_SWEEP_SECONDS = 30;

std::int64_t idleSeconds() { return SettingsManager::getHERMES_DM_IDLE_SECONDS(); }

std::int64_t epochSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::int64_t secondsSince(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - start).count();
}

// 메시지를 보내고 생성된 메시지(ID 포함)를 기다린다. 워커 스레드에서만 부른다.
std::optional<dpp::message> sendAndWait(dpp::cluster& cluster, const dpp::message& message) {
    auto promise = std::make_shared<std::promise<std::optional<dpp::message>>>();
    auto future = promise->get_future();
    cluster.message_create(message, [promise](const dpp::confirmation_callback_t& result) {
        if (result.is_error())
            promise->set_value(std::nullopt);
        else
            promise->set_value(result.get<dpp::message>());
    });
    if (future.wait_for(std::chrono::seconds(30)) != std::future_status::ready) return std::nullopt;
    return future.get();
}

// 코드 블록 안에 넣을 텍스트: ``` 를 깨뜨리지 않게 바꾸고 길이를 제한한다.
std::string codeSafe(std::string text, std::size_t maxBytes = 1200) {
    for (std::size_t at = text.find("```"); at != std::string::npos; at = text.find("```", at))
        text.replace(at, 3, "'''");
    if (text.size() > maxBytes) {
        // UTF-8 경계에서 자른다
        std::size_t cut = maxBytes;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
        text = text.substr(0, cut) + "…";
    }
    return text;
}

std::string choiceLabel(const std::string& choice) {
    if (choice == "once") return "한 번 허용";
    if (choice == "session") return "이 세션 동안 허용";
    if (choice == "always") return "항상 허용";
    if (choice == "deny") return "거부";
    return choice;
}

dpp::component_style choiceStyle(const std::string& choice) {
    if (choice == "once") return dpp::cos_success;
    if (choice == "deny") return dpp::cos_danger;
    if (choice == "session") return dpp::cos_primary;
    return dpp::cos_secondary;
}

// 버튼 라벨 한도(80자)
std::string clampLabel(const std::string& label) {
    if (label.size() <= 75) return label;
    std::size_t cut = 75;
    while (cut > 0 && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
    return label.substr(0, cut) + "…";
}

}  // namespace

HermesDiscord::HermesDiscord(std::shared_ptr<dpp::cluster> cluster)
    : cluster(std::move(cluster)), sessions(SettingsManager::getHERMES_STATE_PATH()) {
    // 봇 수명과 같으므로 분리해 둔다.
    std::thread([this]() { idleSweep(); }).detach();
}

bool HermesDiscord::isBotThread(dpp::snowflake channel) { return sessions.isThread(channel); }

bool HermesDiscord::busy(dpp::snowflake channel) const {
    std::lock_guard lock(mutex);
    if (switching.count(channel)) return true;
    for (const auto& [runId, run] : runs)
        if (run.channel == channel) return true;
    for (const auto& [token, control] : controls)
        if (control.channel == channel) return true;
    return false;
}

void HermesDiscord::closeSession(const std::string& sessionId, const std::string& reason) {
    const nlohmann::json body = {{"end_reason", reason}};
    const auto result = hermesChat::request(api(), "PATCH", "/api/sessions/" + sessionId, body.dump());
    // 한 번도 대화하지 않은 세션은 Hermes에 없다(404).
    if (result.ok || result.status == 404)
        cluster->log(dpp::ll_info, "Hermes session closed: " + sessionId + " (" + reason + ")");
    else
        cluster->log(dpp::ll_warning, "Hermes session close failed: " + sessionId + ": " + result.error);
}

std::pair<std::string, std::string> HermesDiscord::modelFor(bool directMessage) const {
    if (directMessage && !SettingsManager::getHERMES_DM_MODEL().empty())
        return {SettingsManager::getHERMES_DM_MODEL(), SettingsManager::getHERMES_DM_PROVIDER()};
    return {SettingsManager::getHERMES_MODEL(), SettingsManager::getHERMES_PROVIDER()};
}

void HermesDiscord::rotateIfIdle(dpp::snowflake channel) {
    if (idleSeconds() <= 0 || busy(channel)) return;
    const auto idle = sessions.idleChannels(epochSeconds(), idleSeconds());
    if (std::find(idle.begin(), idle.end(), static_cast<std::uint64_t>(channel)) == idle.end()) return;
    // 요약하는 동안 들어온 메시지는 새 세션을 기다린다.
    beginSwitch(channel);
    const auto [model, provider] = modelFor(true);
    std::optional<hermesChat::TopicArchive> archived;
    if (const auto summary = runQuiet(channel, hermesChat::topicSummaryPrompt(false), model, provider)) {
        const auto parsed = hermesChat::parseTopicSummary(*summary);
        archived = hermesChat::TopicArchive{parsed.title, parsed.summary, sessions.liveSessionId(channel), epochSeconds()};
        sessions.archiveTopic(channel, *archived);
    }
    if (const auto previous = sessions.rotateIfIdle(channel, epochSeconds(), idleSeconds())) {
        if (archived) sessions.setSeed(channel, hermesChat::idleSeed(*archived));
        cluster->log(dpp::ll_info, "Hermes DM idle rotate: " + *previous + (archived ? " (archived)" : " (no summary)"));
        closeSession(*previous, "idle_timeout");
    }
    endSwitch(channel);
}

void HermesDiscord::idleSweep() {
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(IDLE_SWEEP_SECONDS));
        if (!enabled() || idleSeconds() <= 0) continue;
        for (const std::uint64_t channel : sessions.idleChannels(epochSeconds(), idleSeconds()))
            rotateIfIdle(channel);
    }
}

bool HermesDiscord::enabled() const {
    return !SettingsManager::getHERMES_API_URL().empty() && !SettingsManager::getHERMES_API_KEY().empty();
}

bool HermesDiscord::allowed(dpp::snowflake user) const {
    const auto users = SettingsManager::getHERMES_ALLOWED_USERS();
    return std::find(users.begin(), users.end(), user.str()) != users.end();
}

hermesChat::Api HermesDiscord::api() const {
    return {SettingsManager::getHERMES_API_URL(), SettingsManager::getHERMES_API_KEY(),
            SettingsManager::getHERMES_TIMEOUT_SECONDS()};
}

std::string HermesDiscord::instructionsFor(const dpp::message& message, dpp::snowflake target) const {
    const std::string channel = target.str();
    const std::string kind = message.guild_id.empty() ? " (DM)" : target != message.channel_id || sessions.isThread(target)
                                                                       ? " (스레드)" : "";
    return "Discord 봇 '" + cluster->me.username + "'(BumbleBee)를 통한 대화다. 답은 Discord markdown으로 간결하게 쓴다. "
           "현재 채널 ID: " + channel + kind +
           ", 사용자: " + message.author.username + " (" + message.author.id.str() + "). "
           "답변 텍스트는 BumbleBee가 자동으로 전달한다. 파일·이미지를 보내야 하거나, 나중에·정기적으로 먼저 메시지를 보내야 하면 "
           "bumblebee-discord 스킬의 send 스크립트로 이 채널(" + channel + ")에 보낸다. MEDIA: 경로는 Discord로 전달되지 않는다. "
           "이번 질문이 이 대화의 앞선 주제와 분명히 다른 새 주제라고 판단될 때만 답의 맨 마지막 줄에 "
           "`[[새주제: 짧은 제목]]`을 붙인다. 이 줄은 사용자에게 보이지 않는다. "
           "첫 질문, 이어지는 질문, 애매한 경우에는 붙이지 않는다." +
           (message.guild_id.empty() ? hermesChat::dmTopicInstructions(sessions.topics(target), sessions.seed(target))
                                     : std::string());
}

bool HermesDiscord::reachable(const dpp::message& message) {
    if (hermesChat::hermesAlive(api())) return true;
    cluster->log(dpp::ll_info, "Hermes unreachable, reacting only: channel=" + message.channel_id.str());
    cluster->message_add_reaction(message, "💤");
    return false;
}

void HermesDiscord::enqueue(const dpp::message& message, dpp::snowflake channel, std::function<void()> job) {
    const std::uint64_t key = channel;
    if (turns.push(key, std::move(job))) {
        std::thread([this, key]() { turns.drain(key); }).detach();
        return;
    }
    // 앞 답이 끝나면 차례로 처리한다는 표시
    cluster->message_add_reaction(message, "⏳");
}

bool HermesDiscord::steer(const dpp::message& message, dpp::snowflake channel, const std::string& prompt) {
    std::string runId;
    {
        std::lock_guard lock(mutex);
        if (switching.count(channel)) return false;
        for (const auto& [id, run] : runs)
            if (run.channel == channel) runId = id;
    }
    if (runId.empty()) return false;
    const auto result =
        hermesChat::request(api(), "POST", "/v1/runs/" + runId + "/steer", hermesChat::buildSteerBody(prompt));
    if (!result.ok) {
        // 막 끝나는 중이거나 아직 시작 전이면 409: 순서 큐로 넘긴다.
        cluster->log(dpp::ll_info, "Hermes steer refused, queueing: run=" + runId + " status=" +
                                       std::to_string(result.status));
        return false;
    }
    {
        std::lock_guard lock(mutex);
        if (const auto it = runs.find(runId); it != runs.end()) it->second.steered = message;
    }
    cluster->log(dpp::ll_info, "Hermes steer: run=" + runId + " user=" + message.author.id.str());
    cluster->message_add_reaction(message, "📨");
    return true;
}

void HermesDiscord::startTurn(const dpp::message& message, const std::string& prompt) {
    // 작업 중이면 끝날 때까지 기다리지 않고 지금 run에 바로 넣는다.
    if (steer(message, message.channel_id, prompt)) return;
    enqueue(message, message.channel_id, [this, message, prompt]() {
        if (reachable(message)) runTurn(message, prompt, message.channel_id, true);
    });
}

void HermesDiscord::startThreadTurn(const dpp::message& message, const std::string& prompt, const std::string& title) {
    std::thread([this, message, prompt, title]() {
        // 꺼져 있으면 스레드도 열지 않는다.
        if (!reachable(message)) return;
        cluster->thread_create_with_message(
            title, message.channel_id, message.id, 1440, 0,
            [this, message, prompt](const dpp::confirmation_callback_t& result) {
                if (result.is_error()) {
                    // 이미 스레드 안이거나 권한이 없으면 제자리에서 답한다.
                    cluster->log(dpp::ll_warning, "Hermes thread create failed, answering in place: " +
                                                      result.get_error().message);
                    std::thread([this, message, prompt]() { runTurn(message, prompt, message.channel_id, true); })
                        .detach();
                    return;
                }
                dpp::snowflake thread = result.get<dpp::thread>().id;
                sessions.addThread(thread);
                enqueue(message, thread, [this, message, prompt, thread]() { runTurn(message, prompt, thread, false); });
            });
    }).detach();
}

void HermesDiscord::runTurn(dpp::message message, std::string prompt, dpp::snowflake channel, bool reply) {
    const hermesChat::Api hermes = api();
    const bool directMessage = message.guild_id.empty();
    const auto started = Clock::now();
    auto progress = std::make_shared<hermesChat::Progress>();

    // DM: 유휴 시간이 지났으면(봇이 꺼져 있던 동안 포함) 새 세션으로 넘어간 뒤 활동을 기록한다.
    if (directMessage) {
        waitSwitch(channel);
        rotateIfIdle(channel);
        sessions.touch(channel, epochSeconds());
    }

    // 진행 상황 메시지(원 메시지와 같은 채널이면 답장)
    dpp::message statusDraft(channel, progress->render(0));
    if (reply) statusDraft.set_reference(message.id);
    auto status = sendAndWait(*cluster, statusDraft);
    auto editStatus = [&](const std::string& text) {
        if (!status) return;
        status->set_content(text);
        cluster->message_edit(*status);
    };

    const std::string sessionId = sessions.sessionId(channel);
    // DM 모델이 비어 있으면 전체 기본 모델을 따른다.
    const auto [model, provider] = modelFor(directMessage);
    cluster->log(dpp::ll_info, "Hermes run request: user=" + message.author.id.str() + " session=" + sessionId +
                                   (model.empty() ? "" : " model=" + model));
    const auto created = hermesChat::request(
        hermes, "POST", "/v1/runs",
        hermesChat::buildRunBody(prompt, sessionId, instructionsFor(message, channel), model, provider));
    std::string runId;
    if (created.ok) {
        const auto json = nlohmann::json::parse(created.body, nullptr, false);
        if (!json.is_discarded() && json.is_object()) runId = json.value("run_id", "");
    }
    if (runId.empty()) {
        const std::string error = created.ok ? "run_id 없음" : created.error;
        cluster->log(dpp::ll_warning, "Hermes run start failed: " + error);
        editStatus("⚠️ " + error);
        return;
    }
    {
        std::lock_guard lock(mutex);
        runs[runId] = {runId, channel, started, progress};
    }

    // 진행 상황 메시지 갱신: 변화가 있거나 10초가 지나면 3초 간격으로 수정한다.
    std::mutex progressMutex;
    bool dirty = false;
    std::atomic<bool> streaming{true};
    std::thread ticker([&]() {
        std::int64_t shownAt = 0;
        while (streaming.load()) {
            for (int i = 0; i < 30 && streaming.load(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!streaming.load()) break;
            std::string view;
            {
                std::lock_guard lock(progressMutex);
                const std::int64_t elapsed = secondsSince(started);
                if (!dirty && elapsed - shownAt < 10) continue;
                dirty = false;
                shownAt = elapsed;
                view = progress->render(elapsed);
            }
            editStatus(view);
        }
    });

    std::string terminalType;
    std::string streamError;
    hermesChat::streamEvents(hermes, runId, [&](const hermesChat::RunEvent& event) {
        {
            std::lock_guard lock(progressMutex);
            if (progress->apply(event)) dirty = true;
        }
        if (event.type == "approval.request" || event.type == "clarify.request")
            showControl(event, runId, channel);
        if (event.terminal()) {
            terminalType = event.type;
            streamError = event.error;
            return false;
        }
        return true;
    });

    // 스트림이 끊겼으면 상태를 폴링해 끝을 기다린다.
    hermesChat::RunStatus last;
    for (;;) {
        const auto polled = hermesChat::request(hermes, "GET", "/v1/runs/" + runId);
        if (polled.ok) {
            last = hermesChat::parseRunStatus(polled.body);
            // 압축으로 이어 붙은 최신 세션을 기억해 둔다(세션 종료 시 이 ID를 닫는다).
            if (!last.sessionId.empty()) sessions.setTip(channel, last.sessionId);
        }
        if (last.ended() || !polled.ok || secondsSince(started) > hermes.timeoutSeconds) break;
        std::this_thread::sleep_for(std::chrono::seconds(3));
    }
    const std::string& runStatus = last.status;
    const std::string& output = last.output;
    const std::string error = streamError.empty() ? last.error : streamError;
    streaming.store(false);
    ticker.join();
    expireControls(runId);
    std::optional<dpp::message> steered;
    {
        std::lock_guard lock(mutex);
        if (const auto it = runs.find(runId); it != runs.end()) steered = it->second.steered;
        runs.erase(runId);
    }
    // 끝나기 직전에 받아 전달하지 못한 steer는 같은 채널의 다음 run으로 보낸다. 중지(/stop)했으면 버린다.
    auto replaySteer = [&]() {
        if (last.pendingSteer.empty() || runStatus == "cancelled") return;
        const dpp::message from = steered.value_or(message);
        const std::string text = last.pendingSteer;
        cluster->log(dpp::ll_info, "Hermes steer replay: run=" + runId);
        const std::uint64_t key = channel;
        if (turns.push(key, [this, from, text, channel, reply]() { runTurn(from, text, channel, reply); }))
            std::thread([this, key]() { turns.drain(key); }).detach();
    };
    // 유휴 시계는 답이 끝난 때부터 다시 잰다.
    if (directMessage) sessions.touch(channel, epochSeconds());

    const std::int64_t elapsed = secondsSince(started);
    std::string finished = "✅ 완료";
    if (runStatus == "cancelled") finished = "⏹️ 중지됨";
    else if (runStatus == "interrupted") finished = "⚠️ 중단됨(Hermes 재시작)";
    else if (runStatus != "completed") finished = "⚠️ 실패" + (error.empty() ? "" : ": " + codeSafe(error, 300));
    {
        std::lock_guard lock(progressMutex);
        editStatus(progress->render(elapsed, finished));
    }
    cluster->log(dpp::ll_info, "Hermes run " + runId + " ended: " + (runStatus.empty() ? terminalType : runStatus));

    if (runStatus != "completed" || output.empty()) {
        replaySteer();
        return;
    }
    const auto topic = hermesChat::extractTopicSplit(output);
    // DM 주제 전환: 답을 보내는 동안 온 다음 메시지가 새 세션을 기다리도록 먼저 표시한다.
    const bool dmSwitch = directMessage && (topic.title || topic.resume);
    if (dmSwitch) beginSwitch(channel);
    auto chunks = hermesChat::splitMessage(topic.text);
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        dpp::message out(channel, chunks[i]);
        if (i == 0 && reply) out.set_reference(message.id);
        // 순서를 지키기 위해 조각마다 전송 완료를 기다린다.
        if (!sendAndWait(*cluster, out)) cluster->log(dpp::ll_warning, "Hermes reply chunk failed");
    }
    if (dmSwitch)
        switchTopic(channel, prompt, topic.text, topic.resume, model, provider);
    else if (topic.title && !directMessage)
        offerSplit(channel, false, *topic.title);
    replaySteer();
}

void HermesDiscord::beginSwitch(dpp::snowflake channel) {
    std::lock_guard lock(mutex);
    switching.insert(channel);
}

void HermesDiscord::endSwitch(dpp::snowflake channel) {
    std::lock_guard lock(mutex);
    switching.erase(channel);
}

void HermesDiscord::waitSwitch(dpp::snowflake channel) {
    for (int i = 0; i < 360; ++i) {
        {
            std::lock_guard lock(mutex);
            if (!switching.count(channel)) return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}

std::optional<std::string> HermesDiscord::runQuiet(dpp::snowflake channel, const std::string& input,
                                                   const std::string& model, const std::string& provider) {
    const hermesChat::Api hermes = api();
    const auto created = hermesChat::request(
        hermes, "POST", "/v1/runs",
        hermesChat::buildRunBody(input, sessions.sessionId(channel),
                                 "BumbleBee 내부 요청이다. 도구를 쓰지 말고 요청한 형식으로만 답한다.", model, provider));
    std::string runId;
    if (created.ok) {
        const auto json = nlohmann::json::parse(created.body, nullptr, false);
        if (!json.is_discarded() && json.is_object()) runId = json.value("run_id", "");
    }
    if (runId.empty()) {
        cluster->log(dpp::ll_warning, "Hermes quiet run start failed: " + created.error);
        return std::nullopt;
    }
    const auto started = Clock::now();
    while (secondsSince(started) < 300) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        const auto polled = hermesChat::request(hermes, "GET", "/v1/runs/" + runId);
        if (!polled.ok) continue;
        const auto json = nlohmann::json::parse(polled.body, nullptr, false);
        if (json.is_discarded() || !json.is_object()) continue;
        if (json.contains("session_id") && json["session_id"].is_string())
            sessions.setTip(channel, json["session_id"].get<std::string>());
        const std::string status = json.value("status", "");
        if (status == "completed" && json.contains("output") && json["output"].is_string())
            return json["output"].get<std::string>();
        if (status == "completed" || status == "failed" || status == "cancelled" || status == "interrupted") break;
    }
    cluster->log(dpp::ll_warning, "Hermes quiet run did not complete: " + runId);
    return std::nullopt;
}

void HermesDiscord::switchTopic(dpp::snowflake channel, std::string prompt, std::string answer,
                                std::optional<int> resume, std::string model, std::string provider) {
    // 번호는 이번 답을 낼 때 보여 준 목록 기준이므로 현재 주제를 보관하기 전에 꺼낸다.
    std::optional<hermesChat::TopicArchive> resumed;
    if (resume) resumed = sessions.takeTopic(channel, *resume);
    if (const auto summary = runQuiet(channel, hermesChat::topicSummaryPrompt(), model, provider)) {
        const auto parsed = hermesChat::parseTopicSummary(*summary);
        sessions.archiveTopic(channel, {parsed.title, parsed.summary, sessions.liveSessionId(channel), epochSeconds()});
    }
    const std::string previous = sessions.liveSessionId(channel);
    const std::string next = sessions.rotate(channel);
    sessions.setSeed(channel, hermesChat::topicSeed(prompt, answer, resumed));
    cluster->log(dpp::ll_info, "Hermes DM topic " + std::string(resumed ? "resume" : "switch") + ": " + previous +
                                   " -> " + next);
    closeSession(previous, resumed ? "topic_resume" : "topic_switch");
    endSwitch(channel);
}

void HermesDiscord::offerSplit(dpp::snowflake channel, bool directMessage, const std::string& title) {
    const std::string token = "s" + std::to_string(nextToken.fetch_add(1));
    {
        std::lock_guard lock(mutex);
        splits[token] = {channel, directMessage, title};
    }
    const std::string action = directMessage ? "새 대화로 시작" : "새 스레드로 분리";
    dpp::message offer(channel, "🔀 새 주제 같아요: **" + codeSafe(title, 200) + "**");
    offer.add_component(dpp::component()
        .add_component(dpp::component().set_type(dpp::cot_button).set_label(directMessage ? "🆕 " + action : "🧵 " + action)
                           .set_style(dpp::cos_primary).set_id(hermesChat::buttonId(token, "split")))
        .add_component(dpp::component().set_type(dpp::cot_button).set_label("그대로 계속")
                           .set_style(dpp::cos_secondary).set_id(hermesChat::buttonId(token, "keep"))));
    if (!sendAndWait(*cluster, offer)) cluster->log(dpp::ll_warning, "Hermes split offer failed");
}

bool HermesDiscord::onSplitButton(const dpp::button_click_t& event, const std::string& token, const std::string& choice) {
    SplitOffer offer;
    {
        std::lock_guard lock(mutex);
        const auto it = splits.find(token);
        if (it == splits.end()) {
            if (token.rfind('s', 0) != 0) return false;  // 승인/질문 버튼 토큰은 숫자다
            event.reply(dpp::message("만료된 제안입니다.").set_flags(dpp::m_ephemeral));
            return true;
        }
        offer = it->second;
        splits.erase(it);
    }
    dpp::message updated = event.command.msg;
    updated.components.clear();
    if (choice != "split") {
        updated.set_content(updated.content + "\n→ 그대로 계속");
        event.reply(dpp::ir_update_message, updated);
        return true;
    }
    if (offer.directMessage) {
        dpp::snowflake channel = offer.channel;
        const std::string previous = sessions.liveSessionId(channel);
        const std::string next = sessions.rotate(channel);
        updated.set_content(updated.content + "\n→ 🆕 새 대화 시작 (`" + next + "`)");
        event.reply(dpp::ir_update_message, updated);
        std::thread([this, previous]() { closeSession(previous, "topic_split"); }).detach();
        return true;
    }
    updated.set_content(updated.content + "\n⏳ 스레드 만드는 중…");
    event.reply(dpp::ir_update_message, updated);
    std::thread([this, offer, updated]() { splitToThread(offer.channel, offer.title, updated); }).detach();
    return true;
}

void HermesDiscord::splitToThread(dpp::snowflake from, const std::string& title, dpp::message offer) {
    // 봇 스레드에서 분리하면 부모 채널에, 일반 채널(제자리 답변)이면 그 채널에 새 스레드를 연다.
    dpp::snowflake parent = from;
    if (sessions.isThread(from)) {
        auto promise = std::make_shared<std::promise<dpp::snowflake>>();
        auto future = promise->get_future();
        cluster->channel_get(from, [promise](const dpp::confirmation_callback_t& result) {
            promise->set_value(result.is_error() ? dpp::snowflake() : result.get<dpp::channel>().parent_id);
        });
        parent = future.wait_for(std::chrono::seconds(15)) == std::future_status::ready ? future.get() : dpp::snowflake();
        if (parent.empty()) {
            offer.set_content(offer.content + "\n⚠️ 부모 채널을 찾지 못했어요");
            cluster->message_edit(offer);
            return;
        }
    }
    cluster->thread_create(title, parent, 1440, dpp::CHANNEL_PUBLIC_THREAD, true, 0,
        [this, from, title, offer](const dpp::confirmation_callback_t& result) mutable {
            if (result.is_error()) {
                offer.set_content(offer.content + "\n⚠️ 스레드 생성 실패: " + result.get_error().message);
                cluster->message_edit(offer);
                return;
            }
            dpp::snowflake thread = result.get<dpp::thread>().id;
            sessions.addThread(thread);
            offer.set_content(offer.content + "\n→ 🧵 <#" + thread.str() + ">");
            cluster->message_edit(offer);
            cluster->message_create(dpp::message(thread, "↪️ <#" + from.str() + ">에서 분리한 주제: **" + codeSafe(title, 200) +
                                                             "**\n여기서는 멘션 없이 이어서 말하면 됩니다."));
        });
}

void HermesDiscord::showControl(const hermesChat::RunEvent& event, const std::string& runId, dpp::snowflake channel) {
    const std::string token = std::to_string(nextToken.fetch_add(1));
    PendingControl control{event.type == "approval.request" ? "approval" : "clarify", runId, event.promptId,
                           event.generation, event.choices, channel, 0, ""};

    dpp::message prompt(channel, "");
    dpp::component row;
    int buttons = 0;
    auto addButton = [&](const std::string& label, const std::string& id, dpp::component_style style) {
        if (buttons > 0 && buttons % 5 == 0) {
            prompt.add_component(row);
            row = dpp::component();
        }
        row.add_component(dpp::component().set_type(dpp::cot_button).set_label(clampLabel(label)).set_style(style).set_id(id));
        ++buttons;
    };

    if (control.kind == "approval") {
        control.text = "🔐 **승인 요청**" + (event.description.empty() ? "" : " — " + codeSafe(event.description, 300)) +
                       "\n```\n" + codeSafe(event.command) + "\n```";
        std::vector<std::string> choices = event.choices.empty() ? std::vector<std::string>{"once", "deny"} : event.choices;
        control.choices = choices;
        for (const auto& choice : choices) addButton(choiceLabel(choice), hermesChat::buttonId(token, choice), choiceStyle(choice));
    } else {
        control.text = "❓ **Hermes 질문**\n" + codeSafe(event.question, 1500);
        const bool buttonChoices = !event.choices.empty() && !event.multiSelect && event.choices.size() <= 20;
        if (buttonChoices)
            for (std::size_t i = 0; i < event.choices.size(); ++i)
                addButton(event.choices[i], hermesChat::buttonId(token, "c" + std::to_string(i)), dpp::cos_secondary);
        control.text += buttonChoices ? "\n(버튼을 누르거나 이 채널에 글로 답하세요)" : "\n(이 채널에 글로 답하세요)";
    }
    if (buttons > 0) prompt.add_component(row);
    prompt.set_content(control.text);

    // 버튼이 보이기 전에 등록해 둔다(바로 눌러도 찾을 수 있게).
    {
        std::lock_guard lock(mutex);
        if (control.kind == "clarify") textClarify[channel] = token;
        controls[token] = control;
    }
    const auto sent = sendAndWait(*cluster, prompt);
    if (!sent) return;
    std::lock_guard lock(mutex);
    if (const auto it = controls.find(token); it != controls.end()) it->second.messageId = sent->id;
}

void HermesDiscord::resolveControl(const std::string& token, const std::string& answer, const std::string& who) {
    PendingControl control;
    {
        std::lock_guard lock(mutex);
        const auto it = controls.find(token);
        if (it == controls.end()) return;
        control = it->second;
        controls.erase(it);
        if (const auto tc = textClarify.find(control.channel); tc != textClarify.end() && tc->second == token)
            textClarify.erase(tc);
    }
    nlohmann::json body = {{"request_id", control.promptId}};
    if (control.generation > 0) body["execution_generation"] = control.generation;
    if (control.kind == "approval") body["choice"] = answer;
    else body["answer"] = answer;

    const auto result = hermesChat::request(api(), "POST", "/v1/runs/" + control.runId + "/" + control.kind, body.dump());
    const std::string shown = control.kind == "approval" ? choiceLabel(answer) : answer;
    std::string footer = "\n→ **" + codeSafe(shown, 200) + "** (" + who + ")";
    if (!result.ok) footer += "\n⚠️ 전달 실패: " + result.error;
    if (control.messageId) {
        dpp::message edited(control.channel, control.text + footer);
        edited.id = control.messageId;
        cluster->message_edit(edited);
    }
    if (!result.ok) cluster->log(dpp::ll_warning, "Hermes control response failed: " + result.error);
}

void HermesDiscord::expireControls(const std::string& runId) {
    std::vector<PendingControl> expired;
    {
        std::lock_guard lock(mutex);
        for (auto it = controls.begin(); it != controls.end();) {
            if (it->second.runId == runId) {
                if (const auto tc = textClarify.find(it->second.channel); tc != textClarify.end() && tc->second == it->first)
                    textClarify.erase(tc);
                expired.push_back(it->second);
                it = controls.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (const auto& control : expired) {
        if (!control.messageId) continue;
        dpp::message edited(control.channel, control.text + "\n(만료됨)");
        edited.id = control.messageId;
        cluster->message_edit(edited);
    }
}

bool HermesDiscord::answerPendingClarify(const dpp::message& message) {
    std::string token;
    {
        std::lock_guard lock(mutex);
        dpp::snowflake channel = message.channel_id;  // snowflake의 정수 변환은 non-const
        const auto it = textClarify.find(channel);
        if (it == textClarify.end()) return false;
        token = it->second;
    }
    const std::string answer = message.content;
    const std::string who = message.author.username;
    std::thread([this, token, answer, who]() { resolveControl(token, answer, who); }).detach();
    return true;
}

bool HermesDiscord::onButton(const dpp::button_click_t& event) {
    const auto parsed = hermesChat::parseButtonId(event.custom_id);
    if (!parsed) return false;
    if (!allowed(event.command.usr.id)) {
        event.reply(dpp::message("이 버튼은 허용된 사용자만 누를 수 있습니다.").set_flags(dpp::m_ephemeral));
        return true;
    }
    const auto& [token, choice] = *parsed;
    if (onSplitButton(event, token, choice)) return true;
    std::string answer = choice;
    {
        std::lock_guard lock(mutex);
        const auto it = controls.find(token);
        if (it == controls.end()) {
            event.reply(dpp::message("이미 처리됐거나 만료된 요청입니다.").set_flags(dpp::m_ephemeral));
            return true;
        }
        // clarify 버튼은 c<index> → 선택지 문자열
        if (it->second.kind == "clarify" && choice.size() > 1 && choice[0] == 'c') {
            try {
                answer = it->second.choices.at(std::stoul(choice.substr(1)));
            } catch (...) {
                event.reply(dpp::message("잘못된 선택입니다.").set_flags(dpp::m_ephemeral));
                return true;
            }
        }
    }
    // 3초 안에 응답해야 하므로 먼저 버튼을 비활성 상태로 바꾸고, 전달은 별도 스레드에서 한다.
    dpp::message pending = event.command.msg;
    pending.components.clear();
    pending.set_content(pending.content + "\n⏳ 전달 중…");
    event.reply(dpp::ir_update_message, pending);
    const std::string who = event.command.usr.username;
    std::thread([this, token = token, answer, who]() { resolveControl(token, answer, who); }).detach();
    return true;
}

bool HermesDiscord::onSlash(const dpp::slashcommand_t& event) {
    const std::string name = event.command.get_command_name();
    if (name != "new" && name != "stop" && name != "status") return false;
    if (!enabled() || !allowed(event.command.usr.id)) {
        event.reply(dpp::message("Hermes 명령은 허용된 사용자만 쓸 수 있습니다.").set_flags(dpp::m_ephemeral));
        return true;
    }
    const dpp::snowflake channel = event.command.channel_id;

    if (name == "new") {
        const std::string previous = sessions.liveSessionId(channel);
        const std::string sessionId = sessions.rotate(channel);
        event.reply("🆕 새 대화를 시작합니다. (`" + sessionId + "`)");
        std::thread([this, previous]() { closeSession(previous, "new_command"); }).detach();
        return true;
    }

    std::vector<std::string> active;
    std::string statusText;
    {
        std::lock_guard lock(mutex);
        for (const auto& [runId, run] : runs) {
            if (run.channel != channel) continue;
            active.push_back(runId);
            statusText += "\n" + run.progress->render(secondsSince(run.started));
        }
    }
    if (name == "status") {
        std::string text = "💬 세션 `" + sessions.sessionId(channel) + "`";
        text += active.empty() ? "\n진행 중인 작업 없음" : "\n진행 중 " + std::to_string(active.size()) + "개" + statusText;
        event.reply(dpp::message(hermesChat::splitMessage(text).front()));
        return true;
    }
    // stop
    if (active.empty()) {
        event.reply("진행 중인 작업이 없습니다.");
        return true;
    }
    event.reply("⏹️ 중지 요청: " + std::to_string(active.size()) + "개");
    const hermesChat::Api hermes = api();
    std::thread([this, hermes, active]() {
        for (const auto& runId : active) {
            const auto result = hermesChat::request(hermes, "POST", "/v1/runs/" + runId + "/stop", "{}");
            if (!result.ok) cluster->log(dpp::ll_warning, "Hermes stop failed: " + result.error);
        }
    }).detach();
    return true;
}

std::vector<dpp::slashcommand> HermesDiscord::slashCommands() const {
    // DM에서도 쓰도록 서버·봇 DM 컨텍스트를 모두 연다(DPP 기본은 DM 불가).
    std::vector<dpp::slashcommand> commands{
        dpp::slashcommand("new", "Hermes와 새 대화를 시작합니다", cluster->me.id),
        dpp::slashcommand("stop", "진행 중인 Hermes 작업을 중지합니다", cluster->me.id),
        dpp::slashcommand("status", "Hermes 세션과 진행 상황을 봅니다", cluster->me.id),
    };
    for (auto& command : commands) command.set_interaction_contexts({dpp::itc_guild, dpp::itc_bot_dm});
    return commands;
}

}  // namespace bumbleBee
