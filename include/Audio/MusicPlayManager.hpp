#pragma once
#include <dpp/dpp.h>
#include <Queue/MusicQueue.hpp>
#include <Audio/PlaybackSession.hpp>
#include <Audio/TrackPreparer.hpp>
#include <Audio/VoicePacketPump.hpp>
#include <Utils/ThreadSafeStateStore.hpp>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <functional>

namespace bumbleBee {

struct GuildPlaybackState {
    std::shared_ptr<MusicQueue> queue{std::make_shared<MusicQueue>()};
    std::shared_ptr<std::mutex> transitionMutex{std::make_shared<std::mutex>()};
    std::shared_ptr<PlaybackSession> session{std::make_shared<PlaybackSession>()};
    std::shared_ptr<std::condition_variable> queueChanged{std::make_shared<std::condition_variable>()};
    std::shared_ptr<VoicePacketPump> voicePump{std::make_shared<VoicePacketPump>()};
    std::string pumpingTrackId;
    uint64_t pumpingGeneration{0};
};

class MusicPlayManager {
public:
    MusicPlayManager(std::shared_ptr<dpp::cluster> cluster, std::vector<dpp::snowflake> GIDs)
        : MusicPlayManager(std::move(cluster), std::move(GIDs), true) {}

private:
    MusicPlayManager(std::shared_ptr<dpp::cluster> cluster, std::vector<dpp::snowflake> GIDs, bool startWatchdog) :
        cluster(cluster), GIDs(GIDs) {
        if (cluster) {
        cluster->on_voice_ready([this](const dpp::voice_ready_t &event){on_voice_ready(event);});
        cluster->on_voice_buffer_send([this](const dpp::voice_buffer_send_t &event){on_voice_buffer_send(event);});
        cluster->on_voice_client_disconnect([this](const dpp::voice_client_disconnect_t& event){on_voice_client_disconnect(event);});
        }

        for (auto GID : GIDs)
            ensureGuild(GID);

        lastPacketSentMs = nowMs();
        if (startWatchdog) startVoiceWatchdog();
    }

public:
    /**
     * @brief voice_ready 이벤트 인지시 콜백되는 함수
     * @param event const dpp::voice_ready_t&
    **/
    void on_voice_ready(const dpp::voice_ready_t& event);
    void on_voice_buffer_send(const dpp::voice_buffer_send_t& event);

    /**
     * @brief voice_client_disconnect 이벤트 인지시 콜백되는 함수
     * @param event const dpp::voice_client_disconnect_t&
    **/
    void on_voice_client_disconnect(const dpp::voice_client_disconnect_t& event);

    void play(dpp::discord_voice_client* client);

    void queue_music(const dpp::snowflake guildId, const std::shared_ptr<MusicQueueElement> music);

    void clear(const dpp::snowflake guildId);
    std::shared_ptr<MusicQueueElement> remove(const dpp::snowflake guildId, dpp::discord_voice_client* client, int index);
    int size(const dpp::snowflake guildId);

    void setRepeat(const dpp::snowflake guildId, const bool value);
    bool getRepeat(const dpp::snowflake guildId);

    /// @brief 현재 스트림을 폐기하고 큐를 즉시 다음 곡으로 이동해 재생한다.
    void skip(const dpp::snowflake guildId, dpp::discord_voice_client* client);
    /// @brief 오디오 세대 증가. 삭제/리브로 현재 스트림을 폐기할 때 호출.
    void bumpAudioGeneration(const dpp::snowflake guildId);
    /// @brief 주어진 세대가 현재 세대와 일치하는지 검사 (구세대 스트림 폐기용).
    bool generationMatches(const dpp::snowflake guildId, uint64_t gen);

    std::pair<std::shared_ptr<std::list<std::shared_ptr<MusicQueueElement>>>, std::list<std::shared_ptr<MusicQueueElement>>::iterator> getQueue(const dpp::snowflake guildId);
    MusicQueueElement getNowPlaying(const dpp::snowflake guildId);

    /// @brief 해당 길드의 큐 대기 스레드만 깨운다.
    void notifyQueueChanged(const dpp::snowflake guildId);

    std::condition_variable queuedCondition;
    
private:
    friend struct MusicPlayManagerTestAccess;
    std::function<void()> beforePumpResetForTest_;
    EraseResult eraseTrackTransition(GuildPlaybackState& state, int position);
    std::shared_ptr<dpp::cluster> cluster;

    std::vector<dpp::snowflake> GIDs;
    ThreadSafeStateStore<dpp::snowflake, GuildPlaybackState> guildStates;

    TrackPreparer trackPreparer{std::filesystem::path("cache")};
    std::mutex preparedTracksMutex;
    std::unordered_map<std::string, std::shared_future<PreparedTrack>> preparedTracks;


    /// @brief voice hang 감시 상태.
    std::atomic<bool> voiceWatchdogRunning{false};
    std::atomic<uint64_t> lastPacketSentMs{0};

    /// @brief 마지막 음성 패킷 전송 시각 (밀리초).
    static uint64_t nowMs() {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count()
        );
    }

    /// @brief DPP voice websocket이 죽은 뒤 복구 이벤트가 오지 않을 때 게이트웨이를 강제로 재연결한다.
    void startVoiceWatchdog();

    /// @brief 길드 자원 지연 초기화 (on_ready 이후 참여한 길드 포함).
    void ensureGuild(const dpp::snowflake guildId);

    std::shared_ptr<GuildPlaybackState> stateFor(const dpp::snowflake guildId);

    std::shared_future<PreparedTrack> prepareTrack(const std::shared_ptr<MusicQueueElement>& music);

    class VoiceOutput {
    public:
        virtual ~VoiceOutput() = default;
        virtual dpp::snowflake guildId() const = 0;
        virtual void silence(uint16_t duration) = 0;
        virtual void recordedAudio() = 0;
        virtual void audio(const uint8_t* data, size_t size, uint64_t durationMs) = 0;
    };
    class DppVoiceOutput;
    void pumpVoice(dpp::discord_voice_client* eventClient);
    void pumpVoice(VoiceOutput& output);
};
}