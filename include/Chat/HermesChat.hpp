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

/// @brief `/v1/runs` 요청 본문. session_id로 서버측 세션을 이어간다.
std::string buildRunBody(std::string_view input, std::string_view sessionId, std::string_view instructions);

/// @brief 채널과 세대 번호로 Hermes session_id를 만든다. `/new`는 세대를 올린다.
std::string sessionIdFor(std::uint64_t channelId, int generation);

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

/// @brief SSE 스트림을 줄 단위로 읽어 이벤트마다 콜백한다. 콜백이 false를 반환하면 중단한다.
/// @return curl 종료 코드
int streamEvents(const Api& api, std::string_view runId, const std::function<bool(const RunEvent&)>& onEvent);

/// @brief 채널별 Hermes 세션 세대 번호를 JSON 파일에 보존한다(재시작 후에도 대화 유지, /new는 세대 증가).
class SessionStore {
public:
    explicit SessionStore(std::string path);
    std::string sessionId(std::uint64_t channelId);
    /// @brief 세대를 올려 새 세션 ID를 돌려준다.
    std::string rotate(std::uint64_t channelId);

private:
    void load();
    void save() const;

    std::string path;
    std::unordered_map<std::uint64_t, int> generations;
    mutable std::mutex mutex;
};

}  // namespace bumbleBee::hermesChat
