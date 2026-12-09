#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bumbleBee::hermesChat {

/// @brief 봇을 부른 메시지에서 질문을 뽑는다. 멘션(<@id>, <@!id>, 봇 역할 <@&roleId>)은 제거하고 공백을 정리한다.
/// @param botRoleIds 봇의 관리형 역할 ID. Discord 자동완성이 같은 이름의 역할을 고르는 경우가 있다.
/// @return 서버 채널인데 봇 멘션이 없거나 질문이 비면 nullopt
std::optional<std::string> extractPrompt(std::string_view content, std::uint64_t botId, bool isDirectMessage,
                                         const std::vector<std::uint64_t>& botRoleIds = {});

/// @brief Discord 메시지 길이 한도(UTF-16 code unit 기준)에 맞춰 줄 경계 우선으로 나눈다.
std::vector<std::string> splitMessage(std::string_view text, std::size_t maxUnits = 1900);

/// @brief Discord 첨부 파일. Hermes는 URL로 직접 내려받아 본다.
struct Attachment {
    std::string filename;
    std::string url;
    std::string contentType;
    std::uint64_t size{0};
};

/// @brief 질문 본문 뒤에 첨부 목록(이름, 형식, 크기, URL)을 붙인다. 본문이 비어도 첨부가 있으면 질문이 된다.
std::string composePrompt(std::string_view text, const std::vector<Attachment>& attachments);

/// @brief `/v1/runs` 요청 본문. session_id로 서버측 세션을 이어간다. model·provider가 비면 Hermes 기본값을 쓴다.
std::string buildRunBody(std::string_view input, std::string_view sessionId, std::string_view instructions,
                         std::string_view model = "", std::string_view provider = "");

/// @brief `/v1/runs/{id}/steer` 요청 본문. 실행 중인 run에 사용자의 추가 메시지를 바로 끼워 넣는다.
std::string buildSteerBody(std::string_view text);

/// @brief `GET /v1/runs/{id}` 응답에서 BumbleBee가 쓰는 필드
struct RunStatus {
    std::string status;        ///< running, completed, failed, cancelled, interrupted (해석 실패면 빈 문자열)
    std::string output;
    std::string error;
    std::string sessionId;     ///< 압축으로 이어 붙은 최신 세션
    std::string pendingSteer;  ///< run이 끝나기 전에 전달되지 못한 steer 문장. 다음 run으로 다시 보낸다.

    bool ended() const;
};
RunStatus parseRunStatus(std::string_view body);

/// @brief 답 끝의 주제 전환 표시 `[[새주제: 제목]]`를 떼어 낸다.
struct TopicSplit {
    std::string text;                 ///< 표시를 뺀 답
    std::optional<std::string> title; ///< 새 주제 제목(스레드 이름 한도로 자름)
    std::optional<int> resume;        ///< `[[이전주제: 번호]]`: 보관된 이전 주제(1부터)로 돌아옴
};
TopicSplit extractTopicSplit(std::string_view output);

/// @brief DM에서 주제가 바뀔 때 압축해 보관한 이전 주제
struct TopicArchive {
    std::string title;
    std::string summary;
    std::string sessionId;  ///< 닫힌 Hermes 세션(기록)
    std::int64_t at{0};
};

/// @brief 요약 응답(`제목: ...` 첫 줄 + 요약)을 나눈다. 제목이 없으면 "이전 주제".
struct TopicSummary {
    std::string title;
    std::string summary;
};
TopicSummary parseTopicSummary(std::string_view text);
/// @brief 주제를 보관할 때 이전 세션에 보내는 요약 요청
/// @param excludeLast 주제 전환이면 true(마지막 질문은 새 주제), 유휴 교체면 false(전부 요약)
std::string topicSummaryPrompt(bool excludeLast = true);
/// @brief 유휴 교체 뒤 새 세션이 이어받을 맥락: 직전 세션 요약과 원본 위치
std::string idleSeed(const TopicArchive& previous);
/// @brief 새 세션이 이어받을 맥락: 전환 직전 질문·답과, 복귀한 주제의 요약
std::string topicSeed(std::string_view question, std::string_view answer, const std::optional<TopicArchive>& resumed);
/// @brief DM 지시문에 덧붙일 주제 관리 규칙·보관 목록·이어받은 맥락
std::string dmTopicInstructions(const std::vector<TopicArchive>& topics, std::string_view seed);

/// @brief 채널과 세대 번호로 Hermes session_id를 만든다. `/new`는 세대를 올린다.
std::string sessionIdFor(std::uint64_t channelId, int generation);

/// @brief 서버 채널 질문으로 여는 스레드 이름. 질문 첫 줄을 Discord 한도(100, UTF-16 code unit)로 자르고, 비면 기본 이름을 쓴다.
std::string threadName(std::string_view prompt);

/// @brief `/v1/runs/{id}/events` SSE 이벤트 하나
struct RunEvent {
    std::string type;         ///< tool.started, tool.completed, approval.request, clarify.request, run.completed ...
    std::string tool;
    std::string preview;
    std::string text;         ///< message.delta / message.interim 본문
    std::string error;        ///< run.failed 오류
    bool isError{false};      ///< tool.completed 실패 여부
    std::string promptId;     ///< approval/clarify 응답에 쓰는 ID
    std::int64_t generation{0};
    std::string command;      ///< approval: 실행하려는 명령(서버에서 비밀값 가림 처리됨)
    std::string description;  ///< approval: 위험 사유
    std::string question;     ///< clarify: 질문
    std::vector<std::string> choices;
    bool multiSelect{false};

    bool terminal() const;
};

/// @brief SSE 한 줄을 해석한다. `data: {...}`가 아니거나 JSON이 아니면 nullopt.
std::optional<RunEvent> parseSseLine(std::string_view line);

/// @brief 진행 상황 메시지 상태. 도구 시작/완료를 모아 Discord용 텍스트로 그린다.
class Progress {
public:
    /// @return 표시가 바뀌었으면 true
    bool apply(const RunEvent& event);
    /// @param finished 완료 상태 문구(빈 문자열이면 진행 중)
    std::string render(std::int64_t elapsedSeconds, std::string_view finished = "") const;
    int toolCount() const { return static_cast<int>(steps.size()); }

private:
    struct Step {
        std::string tool;
        std::string preview;
        enum class State { Running, Ok, Failed } state{State::Running};
    };
    std::vector<Step> steps;
    std::string phase;  ///< 대기열, 승인 대기 등 보조 상태
};

/// @brief 버튼 custom_id: `hermes:<token>:<choice>` (Discord 한도 100자)
std::string buttonId(std::string_view token, std::string_view choice);
std::optional<std::pair<std::string, std::string>> parseButtonId(std::string_view customId);

/// @brief Hermes API 접속 정보
struct Api {
    std::string baseUrl;
    std::string apiKey;
    int timeoutSeconds{3600};
    std::string curl{"/usr/bin/curl"};  ///< 테스트에서 가짜 curl로 바꾼다
};

struct HttpResult {
    bool ok{false};      ///< curl 성공 + 2xx
    int status{0};
    std::string body;
    std::string error;   ///< 사용자에게 보일 오류 설명
};

/// @brief JSON HTTP 호출(셸 없이 curl 인자 배열). body가 비면 본문 없이 보낸다.
HttpResult request(const Api& api, std::string_view method, std::string_view path, std::string_view body = "");

/// @brief Hermes가 응답하는지 `GET /v1/health`로 확인한다. 꺼진 PC에 오래 매달리지 않게 전체 시간을 제한한다.
bool hermesAlive(const Api& api, int timeoutSeconds = 5);

/// @brief SSE 스트림을 줄 단위로 읽어 이벤트마다 콜백한다. 콜백이 false를 반환하면 중단한다.
/// @return curl 종료 코드
int streamEvents(const Api& api, std::string_view runId, const std::function<bool(const RunEvent&)>& onEvent);

/// @brief 채널별 순서 큐. 같은 세션에 run이 겹치면 Hermes가 중간 답을 합쳐 버리므로 한 채널은 한 번에 하나씩 처리한다.
class ChannelQueue {
public:
    /// @brief 작업을 넣는다. 이 채널에 처리 중인 작업이 없으면 true(호출자가 drain을 시작한다).
    bool push(std::uint64_t channelId, std::function<void()> job);
    /// @brief 이 채널의 작업을 넣은 순서대로 모두 실행한다.
    void drain(std::uint64_t channelId);
    /// @brief 처리 중인 것을 포함한 대기 작업 수
    std::size_t pending(std::uint64_t channelId) const;

private:
    std::unordered_map<std::uint64_t, std::vector<std::function<void()>>> queues;
    mutable std::mutex mutex;
};

/// @brief 채널별 Hermes 세션 세대 번호를 JSON 파일에 보존한다(재시작 후에도 대화 유지, /new는 세대 증가).
class SessionStore {
public:
    explicit SessionStore(std::string path);
    std::string sessionId(std::uint64_t channelId);
    /// @brief 세대를 올려 새 세션 ID를 돌려준다. 유휴 활동 기록·압축 tip도 지운다.
    std::string rotate(std::uint64_t channelId);
    /// @brief Hermes가 압축으로 세션을 이어 붙였을 때 실제로 쓰는 최신 session_id를 기록한다.
    void setTip(std::uint64_t channelId, const std::string& sessionId);
    /// @brief 현재 세대의 실제 세션(압축 tip이 있으면 tip)
    std::string liveSessionId(std::uint64_t channelId);

    /// @brief 대화 활동 시각(epoch 초)을 기록한다. 기록된 채널만 유휴 교체 대상이 된다.
    void touch(std::uint64_t channelId, std::int64_t now);
    /// @brief 마지막 활동 뒤 idleSeconds 이상 지난 채널 목록
    std::vector<std::uint64_t> idleChannels(std::int64_t now, std::int64_t idleSeconds) const;
    /// @brief 유휴 상태면 세대를 올리고 이전 실제 세션(tip 우선)을 돌려준다. 아니면 nullopt.
    std::optional<std::string> rotateIfIdle(std::uint64_t channelId, std::int64_t now, std::int64_t idleSeconds);

    /// @brief 봇이 연 대화 스레드를 기록한다. 이 스레드에서는 멘션 없이 대화한다.
    void addThread(std::uint64_t threadId);
    bool isThread(std::uint64_t threadId) const;

    /// @brief 이전 주제를 보관한다(최신순, 최대 5개). 세대가 바뀌어도 유지된다.
    void archiveTopic(std::uint64_t channelId, TopicArchive topic);
    std::vector<TopicArchive> topics(std::uint64_t channelId) const;
    /// @brief 보관 목록의 index번째(1부터)를 꺼낸다. 없으면 nullopt.
    std::optional<TopicArchive> takeTopic(std::uint64_t channelId, int index);
    /// @brief 현재 세대가 이어받은 맥락. 세대가 바뀌면 지워진다.
    void setSeed(std::uint64_t channelId, const std::string& seed);
    std::string seed(std::uint64_t channelId) const;

private:
    void load();
    void save() const;

    std::string path;
    std::unordered_map<std::uint64_t, int> generations;
    std::unordered_map<std::uint64_t, std::int64_t> lastActivity;  ///< 채널 → 마지막 활동(epoch 초)
    std::vector<std::uint64_t> threads;                             ///< 봇이 연 대화 스레드
    std::unordered_map<std::uint64_t, std::string> tips;            ///< 채널 → 압축 후 최신 session_id
    std::unordered_map<std::uint64_t, std::vector<TopicArchive>> archives;  ///< 채널 → 보관된 이전 주제
    std::unordered_map<std::uint64_t, std::string> seeds;           ///< 채널 → 현재 세대가 이어받은 맥락
    mutable std::mutex mutex;
};

}  // namespace bumbleBee::hermesChat
