#pragma once

#include <Chat/HermesChat.hpp>
#include <dpp/nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/// 허용 목록 밖 사용자(게스트)용 대화. Hermes를 거치지 않고 PC의 llama-server(OpenAI 호환)에 직접 묻는다.
/// 도구는 web_search(SearXNG)와 web_fetch(공개 주소만)뿐이다.
namespace bumbleBee::guestChat {

/// @brief llama-server 접속 정보
struct LlmApi {
    std::string baseUrl;  ///< 예: http://192.168.0.2:8092
    std::string apiKey;
    std::string model;
    int timeoutSeconds{300};
    std::string curl{"/usr/bin/curl"};
};

/// @brief JSON POST. 본문은 임시 파일로 넘겨 인자 길이 한도를 피한다.
hermesChat::HttpResult postJson(const LlmApi& api, std::string_view path, const std::string& body);

enum class Health { Ready, Loading, Down };
/// @brief `GET /health`: 200 Ready, 503 Loading(모델 올리는 중), 그 밖은 Down(감시가 내렸거나 PC 꺼짐)
Health health(const LlmApi& api, int timeoutSeconds = 5);

/// @brief 모델에 알려 줄 도구 정의(web_search, web_fetch)
nlohmann::json toolSchemas();

/// @brief 기본 규칙 + 페르소나(설정, 비면 생략) 시스템 프롬프트. today는 `YYYY-MM-DD`.
std::string systemPrompt(std::string_view persona, std::string_view botName, std::string_view today);

/// @brief SearXNG JSON 응답을 모델에게 줄 목록(제목, URL, 요약)으로 바꾼다.
std::string formatSearchResults(std::string_view searxJson, std::size_t maxResults = 6);

/// @brief HTML을 읽을 수 있는 텍스트로 바꾼다(script/style 제거, 블록 태그는 줄바꿈, 엔티티 해석). UTF-8 경계에서 자른다.
std::string htmlToText(std::string_view html, std::size_t maxBytes = 8000);

/// @brief 공인 주소인지(사설·루프백·링크로컬·CGNAT·멀티캐스트·예약 대역이면 false). web_fetch SSRF 차단용.
bool isPublicAddress(std::string_view ip);

struct Url {
    std::string scheme;  ///< http | https
    std::string host;
    int port{0};
};
/// @brief http(s) URL만 해석한다. 사용자 정보(`user@`)가 있거나 형식이 틀리면 nullopt.
std::optional<Url> parseUrl(std::string_view url);

/// @brief 공개 웹 페이지를 가져와 텍스트로 돌려준다. 이름을 풀어 모든 주소가 공인일 때만 그 주소로 고정해 접속하고,
///        리디렉트는 최대 3번 같은 검사를 거쳐 따라간다.
std::string fetchPage(std::string_view url, const std::string& curl = "/usr/bin/curl");

/// @brief SearXNG로 검색한다.
std::string searchWeb(std::string_view searchBaseUrl, std::string_view query, const std::string& curl = "/usr/bin/curl");

/// @brief 답에서 `<think>...</think>`를 걷어내고 앞뒤 공백을 정리한다.
std::string stripThinking(std::string_view text);

/// @brief 대화 한 턴의 결과
struct TurnResult {
    std::string answer;
    std::vector<std::string> toolsUsed;  ///< "web_search: 질의" 형식
    std::string error;                   ///< 비어 있지 않으면 실패
};

using PostFn = std::function<hermesChat::HttpResult(const std::string& body)>;
using ToolFn = std::function<std::string(const std::string& name, const nlohmann::json& arguments)>;

/// @brief 도구 호출 루프. 마지막 라운드는 도구 없이 보내 답을 받는다.
TurnResult runTurn(const PostFn& post, const std::string& model, nlohmann::json messages, const ToolFn& tool,
                   int maxRounds = 6, int maxTokens = 2048);

/// @brief 대화별 최근 기록(사용자 질문과 최종 답만). 오래 조용하면 잊는다.
class History {
public:
    History(std::size_t maxTurns, std::int64_t idleSeconds) : maxTurns(maxTurns), idleSeconds(idleSeconds) {}
    /// @brief 최근 기록(user/assistant 메시지 배열). 유휴 시간이 지났으면 지우고 빈 배열.
    nlohmann::json recent(const std::string& key, std::int64_t now);
    void append(const std::string& key, const std::string& question, const std::string& answer, std::int64_t now);

private:
    struct Entry {
        std::vector<std::pair<std::string, std::string>> turns;
        std::int64_t last{0};
    };
    std::size_t maxTurns;
    std::int64_t idleSeconds;
    std::unordered_map<std::string, Entry> entries;
    std::mutex mutex;
};

}  // namespace bumbleBee::guestChat
