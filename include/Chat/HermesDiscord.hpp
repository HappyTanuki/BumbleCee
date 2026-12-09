#pragma once

#include <Chat/HermesChat.hpp>
#include <dpp/dpp.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bumbleBee {

/// @brief Discord ↔ Hermes 대화 연결. 진행 상황 메시지, 승인/질문 버튼, /new·/stop·/status를 맡는다.
class HermesDiscord {
public:
    explicit HermesDiscord(std::shared_ptr<dpp::cluster> cluster);

    /// @brief URL과 키가 설정돼 있는지
    bool enabled() const;
    bool allowed(dpp::snowflake user) const;

    /// @brief 질문 하나를 Hermes run으로 보내고 진행·답변을 채널에 올린다(별도 스레드).
    void startTurn(const dpp::message& message, const std::string& prompt);
    /// @brief 서버 채널 질문: 그 메시지로 스레드를 열고 스레드 안에서 대화한다. 열지 못하면 제자리에서 답한다.
    void startThreadTurn(const dpp::message& message, const std::string& prompt, const std::string& title);
    /// @brief 봇이 연 대화 스레드인지(멘션 없이 대화)
    bool isBotThread(dpp::snowflake channel);
    /// @brief 이 채널에 글로 답해야 하는 질문(clarify)이 걸려 있으면 그 답으로 처리한다.
    bool answerPendingClarify(const dpp::message& message);

    /// @return Hermes 버튼이면 처리하고 true
    bool onButton(const dpp::button_click_t& event);
    /// @return Hermes 슬래시 명령이면 처리하고 true
    bool onSlash(const dpp::slashcommand_t& event);
    /// @brief 등록할 슬래시 명령(/new, /stop, /status)
    std::vector<dpp::slashcommand> slashCommands() const;

private:
    struct ActiveRun {
        std::string runId;
        dpp::snowflake channel;
        std::chrono::steady_clock::time_point started;
        std::shared_ptr<hermesChat::Progress> progress;
        std::optional<dpp::message> steered;  ///< 마지막으로 끼워 넣은 메시지(전달 못 한 steer를 다시 보낼 때 답장 대상)
    };
    struct PendingControl {
        std::string kind;  ///< approval | clarify
        std::string runId;
        std::string promptId;
        std::int64_t generation{0};
        std::vector<std::string> choices;
        dpp::snowflake channel;
        dpp::snowflake messageId;
        std::string text;  ///< 버튼 메시지 본문(결과 표시용)
    };

    /// @param channel 진행·답변을 올릴 채널(스레드 대화면 스레드)
    /// @param reply 원 메시지에 답장으로 달지(원 메시지가 같은 채널에 있을 때만)
    void runTurn(dpp::message message, std::string prompt, dpp::snowflake channel, bool reply);
    /// @brief DM 유휴 세션을 주기적으로 교체하는 감시 스레드
    void idleSweep();
    /// @brief 유휴면 세대를 올리고 이전 Hermes 세션을 종료(기록 보관) 처리한다.
    void rotateIfIdle(dpp::snowflake channel);
    /// @brief Hermes 세션을 종료 상태로 표시한다. 기록은 남는다.
    void closeSession(const std::string& sessionId, const std::string& reason);
    bool busy(dpp::snowflake channel) const;
    /// @brief 이 채널에 실행 중인 run이 있으면 메시지를 그 run에 바로 끼워 넣는다(📨).
    /// @return 받아들여졌으면 true. run이 없거나 거절되면 false(호출자가 큐에 넣는다).
    bool steer(const dpp::message& message, dpp::snowflake channel, const std::string& prompt);
    /// @brief Hermes가 응답하는지 확인한다. 꺼져 있으면 메시지에 💤 반응을 달고 false.
    bool reachable(const dpp::message& message);
    /// @brief 주제 전환 제안 버튼(DM: 새 대화, 서버: 새 스레드)을 올린다.
    void offerSplit(dpp::snowflake channel, bool directMessage, const std::string& title);
    /// @return 주제 분리 버튼이면 처리하고 true
    bool onSplitButton(const dpp::button_click_t& event, const std::string& token, const std::string& choice);
    void splitToThread(dpp::snowflake from, const std::string& title, dpp::message offer);
    /// @brief DM 주제 전환: 현재 세션을 압축 요약해 보관·종료하고, 이어받을 맥락과 함께 새 세션으로 넘긴다.
    void switchTopic(dpp::snowflake channel, std::string prompt, std::string answer, std::optional<int> resume,
                     std::string model, std::string provider);
    /// @brief 화면에 보이지 않는 run을 보내고 끝날 때까지 기다려 출력을 돌려준다.
    std::optional<std::string> runQuiet(dpp::snowflake channel, const std::string& input, const std::string& model,
                                        const std::string& provider);
    /// @brief DM 모델/프로바이더(DM 전용이 비면 전체 설정)
    std::pair<std::string, std::string> modelFor(bool directMessage) const;
    void beginSwitch(dpp::snowflake channel);
    void endSwitch(dpp::snowflake channel);
    /// @brief 주제 전환 처리가 끝날 때까지 기다린다(최대 3분).
    void waitSwitch(dpp::snowflake channel);
    void showControl(const hermesChat::RunEvent& event, const std::string& runId, dpp::snowflake channel);
    void resolveControl(const std::string& token, const std::string& answer, const std::string& who);
    void expireControls(const std::string& runId);
    std::string instructionsFor(const dpp::message& message, dpp::snowflake channel) const;
    hermesChat::Api api() const;

    std::shared_ptr<dpp::cluster> cluster;
    hermesChat::SessionStore sessions;
    mutable std::mutex mutex;
    std::unordered_map<std::string, ActiveRun> runs;            ///< runId → 실행 중 run
    std::unordered_map<std::string, PendingControl> controls;   ///< 버튼 토큰 → 대기 중 승인/질문
    std::unordered_map<std::uint64_t, std::string> textClarify; ///< 채널 → 글로 답할 clarify 토큰
    struct SplitOffer {
        dpp::snowflake channel;
        bool directMessage{false};
        std::string title;
    };
    std::unordered_map<std::string, SplitOffer> splits;         ///< 버튼 토큰 → 주제 분리 제안
    hermesChat::ChannelQueue turns;                              ///< 채널별 순서 큐(한 번에 한 run)
    /// @brief 채널 큐에 넣고, 앞 작업이 있으면 ⏳ 반응을 단다.
    void enqueue(const dpp::message& message, dpp::snowflake channel, std::function<void()> job);
    std::unordered_set<std::uint64_t> switching;                ///< 주제 전환 처리 중인 DM 채널
    std::atomic<std::uint64_t> nextToken{1};
};

}  // namespace bumbleBee
