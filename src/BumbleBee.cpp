#include <BumbleBee.hpp>
#include <memory>
#include <Settings/SettingsManager.hpp>
#include <Utils/VersionsCheckUtils.hpp>
#include <Audio/MusicPlayManager.hpp>
#include <Commands/BumbleBeeCommand.hpp>
#include <Chat/HermesChat.hpp>

namespace bumbleBee{
BumbleBee::BumbleBee() {
    if (!SettingsManager::load()) {
        std::cout << "Please configure confing.json" << std::endl;
        exit(1);
    }

    // Hermes 채팅은 메시지 본문을 읽어야 하므로 MESSAGE_CONTENT intent 추가
    cluster = std::make_shared<dpp::cluster>(SettingsManager::getTOKEN(), dpp::i_default_intents | dpp::i_message_content);

    cluster->on_log([](const dpp::log_t& event) {
		if (event.severity >= SettingsManager::getLOGLEVEL()) {
			std::cout << "[" << dpp::utility::current_date_time() << "] " << dpp::utility::loglevel(event.severity) << ": " << event.message << std::endl;
		}
	});
    cluster->on_slashcommand([this](const dpp::slashcommand_t& event){on_slashcommand(event);});
    cluster->on_ready([this](const dpp::ready_t &event){on_ready(event);});
    cluster->on_message_create([this](const dpp::message_create_t &event){on_message_create(event);});
    cluster->on_button_click([this](const dpp::button_click_t &event){on_button_click(event);});
    hermes = std::make_unique<HermesDiscord>(cluster);
    guest = std::make_unique<GuestDiscord>(cluster);

    VersionsCheckUtils::validateYTDLPFFMPEGBinary(cluster);
    VersionsCheckUtils::updateytdlp(cluster);
}

void BumbleBee::start() { this->cluster->start(dpp::st_wait); }

void BumbleBee::on_slashcommand(const dpp::slashcommand_t &event) {
    if (hermes->onSlash(event))
        return;
    if (commands.find(event.command.get_command_name()) != commands.end()) {
        event.thinking();
        auto command = commands.at(event.command.get_command_name());
        std::thread t([](const dpp::slashcommand_t &event, std::shared_ptr<commands::ICommand> command){
            command->execute(event);
        }, event, command);
        t.detach();
    }
}

void BumbleBee::on_message_create(const dpp::message_create_t &event) {
    const dpp::message& msg = event.msg;
    if (msg.author.is_bot())
        return;
    // 진단: 수신한 메시지와 걸러진 이유를 debug로 남긴다(본문은 길이만).
    const std::string where = "author=" + msg.author.id.str() + " guild=" + msg.guild_id.str() +
                              " channel=" + msg.channel_id.str() + " len=" + std::to_string(msg.content.size());
    auto skip = [&](const std::string& reason) { cluster->log(dpp::ll_debug, "Hermes chat skip (" + reason + "): " + where); };
    const bool isDirectMessage = msg.guild_id.empty();
    // 멘션된 역할 중 이 봇의 관리형 역할(자동완성이 사용자 대신 고르는 경우)
    std::vector<std::uint64_t> botRoleIds;
    for (const dpp::snowflake roleId : msg.mention_roles) {
        const dpp::role* role = dpp::find_role(roleId);
        if (role && role->is_managed() && role->bot_id == cluster->me.id)
            botRoleIds.push_back(roleId);
    }
    // 허용 목록 밖 사용자: Hermes 대신 로컬 Qwen이 DM·멘션에 답한다(서버에서는 항상 멘션 필요).
    if (!hermes->allowed(msg.author.id)) {
        if (!guest->enabled())
            return skip("user not allowed");
        const auto guestPrompt = hermesChat::extractPrompt(msg.content, cluster->me.id, isDirectMessage, botRoleIds);
        if (!guestPrompt)
            return skip("guest not addressed");
        guest->start(msg, *guestPrompt);
        return;
    }
    if (!hermes->enabled())
        return skip("not configured");
    // 글로 답해야 하는 Hermes 질문이 걸려 있으면 이 메시지가 그 답이다.
    if (hermes->answerPendingClarify(msg))
        return;

    // 봇이 연 대화 스레드에서는 DM처럼 멘션 없이 대화한다.
    const bool isBotThread = !isDirectMessage && hermes->isBotThread(msg.channel_id);
    const bool unaddressedOk = isDirectMessage || isBotThread;
    auto prompt = hermesChat::extractPrompt(msg.content, cluster->me.id, unaddressedOk, botRoleIds);
    // 첨부만 보낸 경우: 봇을 부른 메시지라면 기본 질문을 붙인다.
    if (!prompt && !msg.attachments.empty())
        prompt = hermesChat::extractPrompt(msg.content + " 첨부 파일을 확인해 줘", cluster->me.id, unaddressedOk, botRoleIds);
    if (!prompt)
        return skip(std::string("not addressed, me=") + cluster->me.id.str());

    std::vector<hermesChat::Attachment> attachments;
    for (const auto& file : msg.attachments)
        attachments.push_back({file.filename, file.url, file.content_type, file.size});
    const std::string composed = hermesChat::composePrompt(*prompt, attachments);
    // 서버 채널 멘션은 그 주제로 스레드를 열어 거기서 대화한다.
    if (unaddressedOk)
        hermes->startTurn(msg, composed);
    else
        hermes->startThreadTurn(msg, composed, hermesChat::threadName(*prompt));
}

void BumbleBee::on_button_click(const dpp::button_click_t &event) {
    hermes->onButton(event);
}

void BumbleBee::on_ready(const dpp::ready_t &event) {
    GIDs = event.guilds;
    musicManager = std::make_shared<MusicPlayManager>(cluster, GIDs);

    commands["d"]       = std::make_shared<commands::Delete>  (cluster->cluster_id, musicManager);
    commands["l"]       = std::make_shared<commands::Leave>   (cluster->cluster_id, musicManager);
    commands["p"]       = std::make_shared<commands::Play>    (cluster->cluster_id, musicManager);
    commands["q"]       = std::make_shared<commands::Queue>   (cluster->cluster_id, musicManager);
    commands["r"]       = std::make_shared<commands::Repeat>  (cluster->cluster_id, musicManager);
    commands["s"]       = std::make_shared<commands::Skip>    (cluster->cluster_id, musicManager);
    commands["shuffle"] = std::make_shared<commands::Shuffle> (cluster->cluster_id, musicManager);
    
    if (event.guilds.size() == 0) {
        cluster->log(dpp::loglevel::ll_info, "Bot is not on any server! Please invite this bot to any server.");
        exit(1);
    }
    
    if (dpp::run_once<struct register_bot_commands>()) {
        if (SettingsManager::getREGISTER_COMMAND()) {
            cluster->log(dpp::loglevel::ll_info, "Clear Pre-installed commands");

            std::vector<dpp::slashcommand> registered = {
                *commands["d"],
                *commands["l"],
                *commands["p"],
                *commands["q"],
                *commands["r"],
                *commands["s"],
                *commands["shuffle"]
            };
            // Hermes 명령(/new, /stop, /status)도 같은 봇 명령 목록에 함께 등록한다.
            for (const auto& command : hermes->slashCommands())
                registered.push_back(command);
            cluster->global_bulk_command_create(registered, [&](const dpp::confirmation_callback_t &t){
                cluster->log(dpp::loglevel::ll_info, "Command created.");
                SettingsManager::setREGISTER_COMMAND(false);
            });
        }
    }

    cluster->log(dpp::loglevel::ll_info, "Bot ready.");
}
}