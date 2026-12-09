#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bumbleBee::hermesChat {

/// @brief 봇을 부른 메시지에서 질문을 뽑는다. 멘션(<@id>, <@!id>, 봇 역할 <@&roleId>)은 제거하고 공백을 정리한다.
/// @param botRoleIds 봇의 관리형 역할 ID. Discord 자동완성이 같은 이름의 역할을 고르는 경우가 있다.
/// @return 서버 채널인데 봇 멘션이 없거나 질문이 비면 nullopt
std::optional<std::string> extractPrompt(std::string_view content, std::uint64_t botId, bool isDirectMessage,
                                         const std::vector<std::uint64_t>& botRoleIds = {});

/// @brief Discord 메시지 길이 한도(UTF-16 code unit 기준)에 맞춰 줄 경계 우선으로 나눈다.
std::vector<std::string> splitMessage(std::string_view text, std::size_t maxUnits = 1900);

/// @brief Hermes `/v1/responses` 요청 본문. conversation 이름으로 서버측 대화를 이어간다.
std::string buildRequestBody(std::string_view prompt, std::string_view conversation);

/// @brief 응답에서 최종 assistant message의 output_text를 꺼낸다(commentary 제외).
std::optional<std::string> parseResponseText(std::string_view body);

struct Reply {
    bool ok{false};
    std::string text;  ///< ok면 답변, 아니면 사용자에게 보일 오류 설명
};

/// @brief curl로 Hermes API를 동기 호출한다. 워커 스레드에서만 부른다.
/// @param curlExecutable 테스트에서 가짜 curl로 바꿀 수 있다.
Reply ask(const std::string& baseUrl, const std::string& apiKey, std::string_view prompt,
          std::string_view conversation, int timeoutSeconds,
          const std::string& curlExecutable = "/usr/bin/curl");

}
