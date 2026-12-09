#include <Audio/MusicPlayManager.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <Settings/SettingsManager.hpp>

namespace bumbleBee {

EraseResult MusicPlayManager::eraseTrackTransition(GuildPlaybackState& state, int position) {
    std::lock_guard<std::mutex> lock(*state.transitionMutex);
    EraseResult result = state.queue->eraseAtDisplayPosition(position);
    if (result.removedCurrent) {
        state.session->stop();
        if (beforePumpResetForTest_) beforePumpResetForTest_();
        state.voicePump->reset();
        state.pumpingTrackId.clear();
        state.pumpingGeneration = 0;
    }
    return result;
}

void MusicPlayManager::on_voice_ready(const dpp::voice_ready_t& event) {
    const dpp::channel* channel = event.voice_client == nullptr ? nullptr : dpp::find_channel(event.voice_client->channel_id);
    const dpp::snowflake guildId = channel == nullptr ? dpp::snowflake{0} : channel->guild_id;
    const std::shared_ptr<GuildPlaybackState> state = guildId == 0 ? nullptr : stateFor(guildId);
    const std::shared_ptr<MusicQueueElement> music = state ? state->queue->nowplaying() : nullptr;
    cluster->log(
        dpp::ll_info,
        "[voice-pump] voice-ready client=" +
            std::to_string(reinterpret_cast<std::uintptr_t>(event.voice_client)) +
            " guild=" + std::to_string(static_cast<uint64_t>(guildId)) +
            " channel=" + std::to_string(event.voice_client == nullptr ? 0 : static_cast<uint64_t>(event.voice_client->channel_id)) +
            " generation=" + std::to_string(state ? state->session->generation() : 0) +
            " track=" + (music ? music->id : "none")
    );
    pumpVoice(event.voice_client);
}

void MusicPlayManager::on_voice_buffer_send(const dpp::voice_buffer_send_t& event) {
    pumpVoice(event.voice_client);
}

void MusicPlayManager::on_voice_client_disconnect(const dpp::voice_client_disconnect_t& event) {
    cluster->log(
        dpp::ll_warning,
        "[voice-pump] voice-disconnect client=" +
            std::to_string(reinterpret_cast<std::uintptr_t>(event.voice_client)) +
            " channel=" + std::to_string(event.voice_client == nullptr ? 0 : static_cast<uint64_t>(event.voice_client->channel_id))
    );
}

void MusicPlayManager::play(dpp::discord_voice_client*) {
    // Playback is driven only by DPP voice callbacks. Never retain event pointers.
}

void MusicPlayManager::queue_music(const dpp::snowflake guildId, const std::shared_ptr<MusicQueueElement> music) {
    stateFor(guildId)->queue->enqueue(music);
    prepareTrack(music);
}

std::shared_future<PreparedTrack> MusicPlayManager::prepareTrack(
    const std::shared_ptr<MusicQueueElement>& music
) {
    std::lock_guard<std::mutex> lock(preparedTracksMutex);
    const auto existing = preparedTracks.find(music->id);
    if (existing != preparedTracks.end())
        return existing->second;

    std::shared_future<PreparedTrack> preparation = std::async(
        std::launch::async,
        [this, id = music->id] {
            return trackPreparer.prepare(id, {
                .executable = "./streamOpus.sh",
                .arguments = {
                    SettingsManager::getYTDLP_CMD(),
                    SettingsManager::getFFMPEG_CMD(),
                    "https://youtu.be/" + id
                }
            });
        }
    ).share();
    preparedTracks.emplace(music->id, preparation);
    return preparation;
}

void MusicPlayManager::clear(const dpp::snowflake guildId) {
    stateFor(guildId)->queue->clear();
}
std::shared_ptr<MusicQueueElement> MusicPlayManager::remove(
    const dpp::snowflake guildId,
    dpp::discord_voice_client* client,
    int index
) {
    const std::shared_ptr<GuildPlaybackState> state = stateFor(guildId);
    EraseResult result;
    uint64_t generationBefore = 0;
    uint64_t generationAfter = 0;
    {
        generationBefore = state->session->generation();
        result = eraseTrackTransition(*state, index);
        generationAfter = state->session->generation();
    }

    if (cluster) cluster->log(
        dpp::ll_info,
        "[voice-pump] delete guild=" + std::to_string(static_cast<uint64_t>(guildId)) +
            " index=" + std::to_string(index) +
            " removed=" + (result.removed ? result.removed->id : "none") +
            " current=" + (result.removedCurrent ? "true" : "false") +
            " generation=" + std::to_string(generationBefore) + "->" + std::to_string(generationAfter) +
            " queue-size=" + std::to_string(state->queue->size())
    );

    if (!result.removed)
        return nullptr;
    return result.removed;
}
int MusicPlayManager::size(const dpp::snowflake guildId) {
    return stateFor(guildId)->queue->size();
}
void MusicPlayManager::setRepeat(const dpp::snowflake guildId, const bool value) {
    stateFor(guildId)->queue->repeat = value;
}

bool MusicPlayManager::getRepeat(const dpp::snowflake guildId) {
    return stateFor(guildId)->queue->repeat;
}

void MusicPlayManager::skip(const dpp::snowflake guildId, dpp::discord_voice_client*) {
    const std::shared_ptr<GuildPlaybackState> state = stateFor(guildId);
    uint64_t generationBefore = 0;
    uint64_t generationAfter = 0;
    {
        std::lock_guard<std::mutex> transitionLock(*state->transitionMutex);
        generationBefore = state->session->generation();
        state->session->skip();
        state->queue->next_music();
        state->voicePump->reset();
        generationAfter = state->session->generation();
    }
    cluster->log(
        dpp::ll_info,
        "[voice-pump] skip guild=" + std::to_string(static_cast<uint64_t>(guildId)) +
            " generation=" + std::to_string(generationBefore) + "->" + std::to_string(generationAfter) +
            " next=" + getNowPlaying(guildId).id
    );
}

std::pair<std::shared_ptr<std::list<std::shared_ptr<MusicQueueElement>>>, std::list<std::shared_ptr<MusicQueueElement>>::iterator>
    MusicPlayManager::getQueue(const dpp::snowflake guildId){
    auto returnValue = stateFor(guildId)->queue->getQueueCopy();
    return returnValue;
}

MusicQueueElement MusicPlayManager::getNowPlaying(const dpp::snowflake guildId) {
    std::shared_ptr<MusicQueueElement> nowplaying = stateFor(guildId)->queue->nowplaying();
    if (nowplaying == nullptr)
        return MusicQueueElement("", "", dpp::user(), dpp::embed());
    MusicQueueElement returnValue(*nowplaying);
    return returnValue;
}

void MusicPlayManager::ensureGuild(const dpp::snowflake guildId) {
    stateFor(guildId);
}

std::shared_ptr<GuildPlaybackState> MusicPlayManager::stateFor(const dpp::snowflake guildId) {
    return guildStates.getOrCreate(guildId, [] {
        return std::make_shared<GuildPlaybackState>();
    });
}

void MusicPlayManager::notifyQueueChanged(const dpp::snowflake guildId) {
    stateFor(guildId)->queueChanged->notify_all();
}

void MusicPlayManager::bumpAudioGeneration(const dpp::snowflake guildId) {
    stateFor(guildId)->session->stop();
}

bool MusicPlayManager::generationMatches(const dpp::snowflake guildId, uint64_t gen) {
    return stateFor(guildId)->session->generation() == gen;
}

class MusicPlayManager::DppVoiceOutput final : public MusicPlayManager::VoiceOutput {
public:
    DppVoiceOutput(dpp::discord_voice_client* client, dpp::snowflake guild)
        : client_(client), guild_(guild) {}
    dpp::snowflake guildId() const override { return guild_; }
    void silence(uint16_t duration) override { client_->send_silence(duration); }
    void recordedAudio() override { client_->set_send_audio_type(dpp::discord_voice_client::satype_recorded_audio); }
    void audio(const uint8_t* data, size_t size, uint64_t durationMs) override { client_->send_audio_opus(data, size, durationMs); }
private:
    dpp::discord_voice_client* client_;
    dpp::snowflake guild_;
};

void MusicPlayManager::pumpVoice(dpp::discord_voice_client* eventClient) {
    if (eventClient == nullptr) return;
    const dpp::channel* channel = dpp::find_channel(eventClient->channel_id);
    if (channel == nullptr) return;
    DppVoiceOutput output(eventClient, channel->guild_id);
    pumpVoice(output);
}

void MusicPlayManager::pumpVoice(VoiceOutput& output) {
    const dpp::snowflake guildId = output.guildId();
    const std::shared_ptr<GuildPlaybackState> state = stateFor(guildId);
    std::lock_guard<std::mutex> transitionLock(*state->transitionMutex);
    const std::shared_ptr<MusicQueueElement> music = state->queue->nowplaying();
    if (!music) { output.silence(20); return; }

    const std::shared_ptr<PlaybackSession> session = state->session;
    const uint64_t generation = session->generation();
    const std::shared_future<PreparedTrack> preparation = prepareTrack(music);
    if (preparation.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        output.silence(20); return;
    }
    const PreparedTrack prepared = preparation.get();
    if (!prepared.ready) {
        if (cluster) cluster->log(dpp::ll_error, "Track preparation failed for " + music->id + ": " + prepared.error);
        session->sourceEnded(generation); state->queue->next_music(); state->voicePump->reset();
        state->pumpingTrackId.clear(); output.silence(20); return;
    }
    if (state->pumpingTrackId != music->id || state->pumpingGeneration != generation) {
        if (!state->voicePump->open(prepared.path, generation)) {
            if (cluster) cluster->log(dpp::ll_error, "Prepared Opus source failed for " + music->id);
            session->sourceEnded(generation); state->queue->next_music(); output.silence(20); return;
        }
        state->pumpingTrackId = music->id; state->pumpingGeneration = generation;
        if (cluster) cluster->log(dpp::ll_info, "[voice-pump] source-open guild=" + std::to_string(static_cast<uint64_t>(guildId)) + " generation=" + std::to_string(generation) + " track=" + music->id + " path=" + prepared.path.filename().string());
        output.recordedAudio();
    }
    PumpResult result = state->voicePump->next(generation);
    if (result.status == PumpStatus::Packet) {
        lastPacketSentMs = nowMs(); output.audio(result.packet.data(), result.packet.size(), result.durationMs); return;
    }
    if (result.status == PumpStatus::Stale) {
        state->voicePump->reset(); state->pumpingTrackId.clear(); output.silence(20); return;
    }
    if (result.status == PumpStatus::Eof) {
        if (cluster) cluster->log(dpp::ll_info, "Sending " + music->embed.title + " - " + music->id + " complete!");
    } else if (cluster) cluster->log(dpp::ll_error, "Prepared Opus source failed for " + music->id);
    const PlaybackTransition transition = session->sourceEnded(generation);
    if (transition.action == PlaybackAction::Advance) state->queue->next_music();
    state->voicePump->reset(); state->pumpingTrackId.clear(); output.silence(20);
}

void MusicPlayManager::startVoiceWatchdog() {
    if (voiceWatchdogRunning.exchange(true))
        return;

    std::thread watchdog([this] {
        while (voiceWatchdogRunning.load()) {
            std::this_thread::sleep_for(std::chrono::seconds(20));
            if (!voiceWatchdogRunning.load())
                break;

            try {
                const uint64_t lastSent = lastPacketSentMs.load();
                const bool wasSending = lastSent != 0;
                const uint64_t now = nowMs();
                const bool stalled = wasSending && now > lastSent + 30000;
                if (!stalled)
                    continue;

                dpp::discord_client* shard = cluster->get_shard(0);
                if (shard == nullptr || !shard->is_connected())
                    continue;

                dpp::snowflake guildId = 0;
                std::shared_ptr<GuildPlaybackState> state;
                for (const auto& [candidateGuildId, candidateState] : guildStates.snapshot()) {
                    if (candidateState->queue->nowplaying()) {
                        guildId = candidateGuildId;
                        state = candidateState;
                        break;
                    }
                }
                if (!state)
                    continue;

                // Reconnect to the channel the voice client was last bound to.
                dpp::snowflake channelId = 0;
                if (dpp::voiceconn* connection = shard->get_voice(guildId))
                    channelId = connection->channel_id;
                if (channelId == 0)
                    continue;

                cluster->log(
                    dpp::ll_warning,
                    "[watchdog] no packets for 30s while a track is loaded; forcing voice reconnection, guild=" +
                        std::to_string(static_cast<uint64_t>(guildId))
                );
                std::lock_guard<std::mutex> transitionLock(*state->transitionMutex);
                state->session->stop();
                state->voicePump->reset();
                state->pumpingTrackId.clear();
                state->pumpingGeneration = 0;
                lastPacketSentMs = 0;
                shard->disconnect_voice(guildId);
                shard->connect_voice(guildId, channelId, false, false, true);
            }
            catch (const std::exception& exception) {
                cluster->log(dpp::ll_error, std::string("[watchdog] error: ") + exception.what());
            }
            catch (...) {
                cluster->log(dpp::ll_error, "[watchdog] unknown error");
            }
        }
    });
    watchdog.detach();
}
}

