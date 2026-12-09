#include <Commands/BumbleBeeCommand.hpp>
#include <Utils/ProcessRunner.hpp>
#include <Utils/TrackMetadata.hpp>
#include <Settings/SettingsManager.hpp>
#include <Utils/QueuedMusicListEmbedProvider.hpp>
#include <variant>

namespace {
struct MusicLoadResult {
    std::shared_ptr<bumbleBee::MusicQueueElement> music;
    std::string error;
};

MusicLoadResult loadMusic(
    const std::string& id,
    const std::string& query,
    const dpp::user& user
) {
    try {
        const bumbleBee::ProcessResult process = bumbleBee::ProcessRunner::run({
            .executable = bumbleBee::SettingsManager::getYTDLP_CMD(),
            .arguments = {
                "--default-search",
                "ytsearch",
                "--flat-playlist",
                "--skip-download",
                "--quiet",
                "--ignore-errors",
                "-J",
                "http://youtu.be/" + id
            }
        });
        if (process.exitCode != 0 || process.standardOutput.empty())
            return {nullptr, process.standardError.empty() ? "yt-dlp returned no metadata" : process.standardError};

        const bumbleBee::TrackMetadataResult parsed =
            bumbleBee::parseTrackMetadata(process.standardOutput);
        if (!parsed.metadata)
            return {nullptr, parsed.error};

        dpp::embed embed = dpp::embed()
            .set_color(dpp::colors::sti_blue)
            .set_title(parsed.metadata->title)
            .set_description(parsed.metadata->uploader)
            .add_field("길이", parsed.metadata->durationText, true);
        if (!parsed.metadata->webpageUrl.empty())
            embed.set_url(parsed.metadata->webpageUrl);
        if (!parsed.metadata->thumbnail.empty())
            embed.set_image(parsed.metadata->thumbnail);

        return {
            std::make_shared<bumbleBee::MusicQueueElement>(id, query, user, embed),
            {}
        };
    }
    catch (const std::exception& exception) {
        return {nullptr, exception.what()};
    }
}
}

namespace bumbleBee::commands {
    void Play::execute(const dpp::slashcommand_t &event) {
        dpp::guild *g = dpp::find_guild(event.command.guild_id);

        if (!g) { //wtf?
            event.edit_original_response(dpp::message("GUILD NOT FOUND!! WHAT IS THIS SORCERY??"));
            return;
        }
        if (std::holds_alternative<std::monostate>(event.get_parameter("query"))) // 이거 필요한가???
        {
            event.reply("노래를 재생하려면 검색어 또는 링크를 입력해 주십시오.");
            return;
        }
        if (!event.from()->get_voice(event.command.guild_id) && !g->connect_member_voice(*event.from()->creator, event.command.usr.id)) {
            event.edit_original_response(dpp::message("노래를 재생할 음성 채팅방에 먼저 참가하고 신청해야 합니다!"));
            return;
        }
        std::string query = std::get<std::string>(event.get_parameter("query"));
        // query = "\"" + query + "\"";

        std::queue<std::string> ids;
        const ProcessResult idResult = ProcessRunner::run({
            .executable = SettingsManager::getYTDLP_CMD(),
            .arguments = {
                "--default-search",
                "ytsearch",
                "--flat-playlist",
                "--skip-download",
                "--quiet",
                "--ignore-errors",
                "--print",
                "id",
                query
            }
        });
        for (const std::string& id : idResult.outputLines())
            ids.push(id);

        std::queue<std::shared_ptr<MusicQueueElement>> musics;

        int initialQueuedCount = musicManager->size(event.command.guild_id);

        dpp::message msg;

        if (musicManager->getNowPlaying(event.command.guild_id).id.empty()) // 재생 중인 곡이 없으면 추가한 곡이 바로 재생된다.
            msg.content = "다음 곡을 재생합니다:";
        else
            msg.content = "큐에 다음 곡을 추가했습니다:";

        if (!ids.empty()) {
            if (ids.front() == "") {
                ids.pop();
            }

            const MusicLoadResult loaded = loadMusic(ids.front(), query, event.command.usr);
            if (loaded.music)
                musics.push(loaded.music);
            else
                event.from()->creator->log(
                    dpp::ll_warning,
                    "Skipping metadata for " + ids.front() + ": " + loaded.error
                );
            ids.pop();
        }

        if (!ids.empty()) {
            std::thread t([](
                std::queue<std::string> ids,
                dpp::snowflake guildId,
                dpp::snowflake channelId,
                std::string query,
                dpp::user user,
                dpp::cluster* cluster,
                std::shared_ptr<MusicPlayManager> manager
                ) {
                    try {
                    while (!ids.empty()) {
                        if (ids.front() == "") {
                            ids.pop();
                            continue;
                        }

                        const MusicLoadResult loaded = loadMusic(ids.front(), query, user);
                        if (!loaded.music) {
                            cluster->log(
                                dpp::ll_warning,
                                "Skipping metadata for " + ids.front() + ": " + loaded.error
                            );
                            ids.pop();
                            continue;
                        }

                        const auto music = loaded.music;

                        cluster->log(dpp::ll_info, "Enqueuing " + music->embed.title + " - " + music->id);
                        manager->queue_music(guildId, music);
                        ids.pop();
                    }

                    std::mutex messageorder;
                    std::unique_lock lock(messageorder);
                    std::condition_variable messageSentCondition;                   // 개씨발 코드 개더러워 ;;
                    bool messagesent = false;
                    auto queue = manager->getQueue(guildId);
                    auto queued = QueuedMusicListEmbedProvider::makeEmbed(queue.first, queue.second, manager->getRepeat(guildId));
                    if (!queued.empty()) {
                        dpp::message followMsg(channelId, "현재 큐에 있는 항목:");

                        followMsg.add_embed(queued.front());
                        messagesent = false;
                        cluster->message_create(followMsg, [&](const dpp::confirmation_callback_t &callback){
                            messagesent = true;
                            messageSentCondition.notify_all();
                        });

                        messageSentCondition.wait(lock, [&](){ return messagesent; });
                        queued.pop();
                    }
                    while (!queued.empty()) {
                        dpp::message followMsg(channelId, "");

                        followMsg.add_embed(queued.front());
                        messagesent = false;
                        cluster->message_create(followMsg, [&](const dpp::confirmation_callback_t &callback){
                            messagesent = true;
                            messageSentCondition.notify_all();
                        });

                        messageSentCondition.wait(lock, [&](){ return messagesent; });
                        queued.pop();
                    }
                    }
                    catch (const std::exception& exception) {
                        cluster->log(
                            dpp::ll_error,
                            std::string("Playlist worker failed without terminating the bot: ") + exception.what()
                        );
                    }
                    catch (...) {
                        cluster->log(dpp::ll_error, "Playlist worker failed with an unknown error");
                    }
                },
                ids,
                event.command.guild_id,
                event.command.channel_id,
                query,
                event.command.usr,
                event.from()->creator,
                musicManager);

            t.detach();
        }
        
        if (!musics.empty()) {
            event.from()->creator->log(dpp::ll_info, "Enqueuing " + musics.front()->embed.title + " - " + musics.front()->id);
            musicManager->queue_music(event.command.guild_id, musics.front());
            msg.add_embed(musics.front()->embed);
            musics.pop();

            event.edit_original_response(msg);
            musicManager->notifyQueueChanged(event.command.guild_id);
        }
        else {
            msg.content = "검색 결과가 없습니다";
            event.edit_original_response(msg);
        }
    }

    void Play::init() {
        add_option(dpp::command_option(dpp::co_string, "query", "링크 또는 검색어", true));
    }
}