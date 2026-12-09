#pragma once

#include <Chat/GuestChat.hpp>
#include <Chat/HermesChat.hpp>
#include <dpp/dpp.h>

#include <memory>
#include <string>

namespace bumbleBee {

/// @brief 허용 목록 밖 사용자(게스트)의 멘션·DM에 PC의 로컬 Qwen으로 답한다.
///        Hermes를 거치지 않으며, 모든 게스트 요청은 하나의 대기열에서 한 번에 하나씩 처리한다.
class GuestDiscord {
public:
    explicit GuestDiscord(std::shared_ptr<dpp::cluster> cluster);

    /// @brief GUEST_LLM_URL·KEY가 설정돼 있는지
    bool enabled() const;
    /// @brief 질문을 대기열에 넣는다. 모델이 내려가 있으면 💤 반응과 안내만 남긴다.
    void start(const dpp::message& message, const std::string& prompt);

private:
    void runTurn(const dpp::message& message, const std::string& prompt);
    /// @brief 원 메시지에 답장한다(멘션 알림 없음).
    void reply(const dpp::message& message, const std::string& text);
    guestChat::LlmApi api() const;

    std::shared_ptr<dpp::cluster> cluster;
    hermesChat::ChannelQueue queue;  ///< 키 0 하나: 모든 게스트 요청을 순서대로 하나씩
    guestChat::History history;
};

}  // namespace bumbleBee
