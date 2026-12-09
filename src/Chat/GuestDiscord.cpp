#include <Chat/GuestDiscord.hpp>

#include <Settings/SettingsManager.hpp>

#include <atomic>
#include <chrono>
#include <ctime>
#include <future>
#include <thread>

namespace bumbleBee {
namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint64_t QUEUE_KEY = 0;              // 게스트 전체가 대기열 하나를 쓴다
constexpr std::int64_t HISTORY_IDLE_SECONDS = 1800; // 30분 조용하면 대화 기록을 잊는다
constexpr int LOADING_WAIT_SECONDS = 180;           // 모델을 올리는 중이면 이만큼 기다린다

const std::string ASLEEP = "💤 지금은 PC가 다른 작업 중이라 로컬 모델이 쉬고 있어요. 나중에 다시 불러 주세요.";

std::int64_t epochSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// 한국 시간 기준 날짜
std::string todayKst() {
    const std::time_t now = std::time(nullptr) + 9 * 3600;
    std::tm tm{};
    gmtime_r(&now, &tm);
    char buffer[16];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%d", &tm);
    return buffer;
}

std::string historyKey(const dpp::message& message) {
    if (message.guild_id.empty()) return "dm:" + message.channel_id.str();
    return message.channel_id.str() + ":" + message.author.id.str();
}

}  // namespace

GuestDiscord::GuestDiscord(std::shared_ptr<dpp::cluster> cluster)
    : cluster(std::move(cluster)),
      history(static_cast<std::size_t>(std::max(1, SettingsManager::getGUEST_HISTORY_TURNS())), HISTORY_IDLE_SECONDS) {}

bool GuestDiscord::enabled() const {
    return !SettingsManager::getGUEST_LLM_URL().empty() && !SettingsManager::getGUEST_LLM_API_KEY().empty();
}

guestChat::LlmApi GuestDiscord::api() const {
    return {SettingsManager::getGUEST_LLM_URL(), SettingsManager::getGUEST_LLM_API_KEY(),
            SettingsManager::getGUEST_LLM_MODEL(), SettingsManager::getGUEST_TIMEOUT_SECONDS()};
}

void GuestDiscord::reply(const dpp::message& message, const std::string& text) {
    const auto chunks = hermesChat::splitMessage(text);
    for (std::size_t i = 0; i < chunks.size(); ++i) {
        dpp::message out(message.channel_id, chunks[i]);
        out.set_allowed_mentions(false, false, false, false, {}, {});
        if (i == 0) out.set_reference(message.id);
        // 순서를 지키려고 조각마다 전송 완료를 기다린다.
        auto done = std::make_shared<std::promise<void>>();
        auto future = done->get_future();
        cluster->message_create(out, [done](const dpp::confirmation_callback_t&) { done->set_value(); });
        future.wait_for(std::chrono::seconds(30));
    }
}

void GuestDiscord::start(const dpp::message& message, const std::string& prompt) {
    std::thread([this, message, prompt]() {
        if (guestChat::health(api()) == guestChat::Health::Down) {
            cluster->log(dpp::ll_info, "Guest model asleep: user=" + message.author.id.str());
            cluster->message_add_reaction(message, "💤");
            reply(message, ASLEEP);
            return;
        }
        if (queue.push(QUEUE_KEY, [this, message, prompt]() { runTurn(message, prompt); })) {
            queue.drain(QUEUE_KEY);
            return;
        }
        // 앞사람 답이 끝나면 차례로 처리한다는 표시
        cluster->message_add_reaction(message, "⏳");
    }).detach();
}

void GuestDiscord::runTurn(const dpp::message& message, const std::string& prompt) {
    const guestChat::LlmApi llm = api();
    const auto started = Clock::now();

    // 대기하는 동안 모델이 내려갔을 수 있다. 올리는 중이면 잠시 기다린다.
    auto state = guestChat::health(llm);
    for (int waited = 0; state == guestChat::Health::Loading && waited < LOADING_WAIT_SECONDS; waited += 5) {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        state = guestChat::health(llm);
    }
    if (state != guestChat::Health::Ready) {
        cluster->message_add_reaction(message, "💤");
        reply(message, ASLEEP);
        return;
    }

    // 답을 만드는 동안 "입력 중" 표시를 유지한다(한 번에 약 10초).
    std::atomic<bool> working{true};
    std::thread typing([&]() {
        while (working.load()) {
            cluster->channel_typing(message.channel_id);
            for (int i = 0; i < 80 && working.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });

    const std::string key = historyKey(message);
    nlohmann::json messages = nlohmann::json::array();
    messages.push_back({{"role", "system"},
                        {"content", guestChat::systemPrompt(SettingsManager::getGUEST_SYSTEM_PROMPT(), cluster->me.username, todayKst())}});
    for (const auto& turn : history.recent(key, epochSeconds())) messages.push_back(turn);
    messages.push_back({{"role", "user"}, {"content", prompt}});

    const std::string searchUrl = SettingsManager::getGUEST_SEARCH_URL();
    const auto result = guestChat::runTurn(
        [&](const std::string& body) { return guestChat::postJson(llm, "/v1/chat/completions", body); }, llm.model, messages,
        [&](const std::string& name, const nlohmann::json& arguments) -> std::string {
            if (name == "web_search") {
                if (searchUrl.empty()) return "웹 검색이 설정되지 않았습니다.";
                return guestChat::searchWeb(searchUrl, arguments.value("query", ""));
            }
            return guestChat::fetchPage(arguments.value("url", ""));
        });
    working.store(false);
    typing.join();

    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - started).count();
    cluster->log(dpp::ll_info, "Guest turn: user=" + message.author.id.str() + " tools=" +
                                   std::to_string(result.toolsUsed.size()) + " elapsed=" + std::to_string(elapsed) + "s" +
                                   (result.error.empty() ? "" : " error=" + result.error));
    if (!result.error.empty()) {
        // 답하는 도중 감시 프로그램이 모델을 내렸으면 그렇게 알린다.
        reply(message, guestChat::health(llm) == guestChat::Health::Down
                           ? "⚠️ 답하는 도중 PC가 바빠져서 로컬 모델이 내려갔어요. 나중에 다시 물어봐 주세요."
                           : "⚠️ 답을 만들지 못했어요: " + result.error);
        return;
    }
    history.append(key, prompt, result.answer, epochSeconds());
    std::string text = result.answer;
    if (!result.toolsUsed.empty()) {
        int searches = 0, pages = 0;
        for (const auto& used : result.toolsUsed) (used.rfind("web_search", 0) == 0 ? searches : pages)++;
        text += "\n-# 🔎 검색 " + std::to_string(searches) + "회 · 📄 페이지 " + std::to_string(pages) + "개";
    }
    reply(message, text);
}

}  // namespace bumbleBee
