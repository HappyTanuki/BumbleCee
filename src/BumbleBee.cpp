#include <BumbleBee.hpp>
#include <memory>
#include <Settings/SettingsManager.hpp>
#include <Utils/VersionsCheckUtils.hpp>
#include <Audio/MusicPlayManager.hpp>
#include <Commands/BumbleBeeCommand.hpp>
#include <Chat/HermesChat.hpp>
#include <algorithm>
#include <atomic>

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

    VersionsCheckUtils::validateYTDLPFFMPEGBinary(cluster);
    VersionsCheckUtils::updateytdlp(cluster);
}

void BumbleBee::start() { this->cluster->start(dpp::st_wait); }

void BumbleBee::on_slashcommand(const dpp::slashcommand_t &event) {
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
    if (SettingsManager::getHERMES_API_URL().empty() || SettingsManager::getHERMES_API_KEY().empty())
        return skip("not configured");
    const auto allowed = SettingsManager::getHERMES_ALLOWED_USERS();
    if (std::find(allowed.begin(), allowed.end(), msg.author.id.str()) == allowed.end())
        return skip("user not allowed");

    const bool isDirectMessage = msg.guild_id.empty();
    // 멘션된 역할 중 이 봇의 관리형 역할(자동완성이 사용자 대신 고르는 경우)
    std::vector<std::uint64_t> botRoleIds;
    for (const dpp::snowflake roleId : msg.mention_roles) {
        const dpp::role* role = dpp::find_role(roleId);
        if (role && role->is_managed() && role->bot_id == cluster->me.id)
            botRoleIds.push_back(roleId);
    }
    auto prompt = hermesChat::extractPrompt(msg.content, cluster->me.id, isDirectMessage, botRoleIds);
    if (!prompt)
        return skip(std::string("not addressed, me=") + cluster->me.id.str());

    // Hermes 턴은 수 분 걸릴 수 있으므로 이벤트 스레드를 막지 않는다.
    std::thread([cluster = cluster, msg, prompt = *prompt]() {
        auto done = std::make_shared<std::atomic<bool>>(false);
        // typing 표시는 10초 뒤 꺼지므로 응답 전까지 갱신
        std::thread typing([cluster, channel = msg.channel_id, done]() {
            while (!done->load()) {
                cluster->channel_typing(channel);
                for (int i = 0; i < 80 && !done->load(); ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });

        const std::string conversation = "bumblebee-discord-" + msg.channel_id.str();
        cluster->log(dpp::ll_info, "Hermes chat request: user=" + msg.author.id.str() + " conversation=" + conversation);
        const hermesChat::Reply reply = hermesChat::ask(SettingsManager::getHERMES_API_URL(), SettingsManager::getHERMES_API_KEY(),
                                                        prompt, conversation, SettingsManager::getHERMES_TIMEOUT_SECONDS());
        done->store(true);
        typing.join();
        if (!reply.ok)
            cluster->log(dpp::ll_warning, "Hermes chat failed: " + reply.text);

        auto chunks = hermesChat::splitMessage(reply.ok ? reply.text : "⚠️ " + reply.text);
        // 순서 보장을 위해 이전 조각 전송 완료 후 다음 조각을 보낸다. 첫 조각만 원 메시지에 답장.
        if (chunks.empty())
            return;
        auto send = std::make_shared<std::function<void(std::size_t)>>();
        *send = [cluster, chunks = std::move(chunks), msg, send](std::size_t index) {
            dpp::message out(msg.channel_id, chunks[index]);
            if (index == 0)
                out.set_reference(msg.id);
            cluster->message_create(out, [cluster, send, index, count = chunks.size()](const dpp::confirmation_callback_t& result) {
                if (result.is_error())
                    cluster->log(dpp::ll_warning, "Hermes chat reply failed: " + result.get_error().message);
                if (index + 1 < count)
                    (*send)(index + 1);
                else
                    *send = nullptr;  // 마지막 조각: 자기 참조 순환 해제(실행 중인 *send 밖이라 안전)
            });
        };
        (*send)(0);
    }).detach();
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

            cluster->global_bulk_command_create({
                *commands["d"],
                *commands["l"],
                *commands["p"],
                *commands["q"],
                *commands["r"],
                *commands["s"],
                *commands["shuffle"]
            }, [&](const dpp::confirmation_callback_t &t){
                cluster->log(dpp::loglevel::ll_info, "Command created.");
                SettingsManager::setREGISTER_COMMAND(false);
            });
        }
    }

    cluster->log(dpp::loglevel::ll_info, "Bot ready.");
}
}