#include <Audio/MusicPlayManager.hpp>
#include <iostream>
#include <memory>
#include <future>
#include <vector>
#include <thread>
#include <mutex>
#include <exception>

namespace bumbleBee {
struct MusicPlayManagerTestAccess {
    struct Output final : MusicPlayManager::VoiceOutput {
        dpp::snowflake guild;
        int silences{0};
        int audioPackets{0};
        int recorded{0};
        std::vector<uint8_t> lastPacket;
        explicit Output(dpp::snowflake id) : guild(id) {}
        dpp::snowflake guildId() const override { return guild; }
        void silence(uint16_t) override { ++silences; }
        void recordedAudio() override { ++recorded; }
        void audio(const uint8_t* data, size_t size, uint64_t) override {
            ++audioPackets; lastPacket.assign(data, data + size);
        }
    };
    static MusicPlayManager create() { return MusicPlayManager(nullptr, {}, false); }
    static void inject(MusicPlayManager& manager, dpp::snowflake guild, const std::shared_ptr<GuildPlaybackState>& state) {
        auto actual = manager.stateFor(guild);
        actual->queue = state->queue; actual->transitionMutex = state->transitionMutex;
        actual->session = state->session; actual->queueChanged = state->queueChanged;
        actual->voicePump = state->voicePump;
    }
    static void prepared(MusicPlayManager& manager, const std::string& id, std::shared_future<PreparedTrack> future) {
        manager.preparedTracks.emplace(id, std::move(future));
    }
    static void beforePumpReset(MusicPlayManager& manager, std::function<void()> hook) { manager.beforePumpResetForTest_ = std::move(hook); }
    static void callback(MusicPlayManager& manager, Output& output) { manager.pumpVoice(output); }
    static uint64_t generation(const std::shared_ptr<GuildPlaybackState>& state) { return state->session->generation(); }
    static bool tryTransitionLock(const std::shared_ptr<GuildPlaybackState>& state) {
        if (!state->transitionMutex->try_lock()) return false;
        state->transitionMutex->unlock(); return true;
    }
};
}
using namespace bumbleBee;
static std::shared_ptr<MusicQueueElement> track(const char* id) { return std::make_shared<MusicQueueElement>(id,id,dpp::user(),dpp::embed().set_title(id)); }
static int concurrentRemoveCallbackTest() {
    constexpr dpp::snowflake guild = 2;
    auto manager = MusicPlayManagerTestAccess::create();
    auto state = std::make_shared<GuildPlaybackState>();
    state->queue->enqueue(track("A")); state->queue->enqueue(track("B"));
    MusicPlayManagerTestAccess::inject(manager, guild, state);
    std::promise<PreparedTrack> readyA; readyA.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::prepared(manager, "A", readyA.get_future().share());
    std::promise<PreparedTrack> readyB; readyB.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::prepared(manager, "B", readyB.get_future().share());
    MusicPlayManagerTestAccess::Output output(guild);
    MusicPlayManagerTestAccess::callback(manager, output);
    if (output.audioPackets != 1 || output.lastPacket.empty()) return 10;
    const uint64_t generationBefore = MusicPlayManagerTestAccess::generation(state);
    std::promise<void> hookArrived, releaseHook; auto releaseFuture = releaseHook.get_future().share();
    auto hookFuture = hookArrived.get_future();
    std::promise<bool> lockResult; auto lockFuture = lockResult.get_future();
    std::exception_ptr removeError, callbackError, lockError;
    MusicPlayManagerTestAccess::beforePumpReset(manager, [&] { hookArrived.set_value(); releaseFuture.wait(); });
    std::thread remover([&] { try { auto removed = manager.remove(guild, nullptr, 1); if (!removed || removed->id != "A") throw std::runtime_error("remove did not remove A"); } catch (...) { removeError = std::current_exception(); } });
    bool released = false; std::thread locker; std::thread callbackThread;
    try {
        if (hookFuture.wait_for(std::chrono::seconds(10)) != std::future_status::ready) throw std::runtime_error("reset hook timeout");
        locker = std::thread([&] { try { lockResult.set_value(MusicPlayManagerTestAccess::tryTransitionLock(state)); } catch (...) { lockError = std::current_exception(); } });
        if (lockFuture.wait_for(std::chrono::seconds(10)) != std::future_status::ready) throw std::runtime_error("lock probe timeout");
        const bool lockWasAvailable = lockFuture.get();
        callbackThread = std::thread([&] { try { MusicPlayManagerTestAccess::callback(manager, output); } catch (...) { callbackError = std::current_exception(); } });
        releaseHook.set_value(); released = true;
        remover.join(); locker.join(); callbackThread.join();
        if (removeError) std::rethrow_exception(removeError); if (lockError) std::rethrow_exception(lockError); if (callbackError) std::rethrow_exception(callbackError);
        if (lockWasAvailable) return 11;
        if (output.audioPackets != 2 || output.lastPacket.empty() || output.recorded != 2) return 12;
        if (MusicPlayManagerTestAccess::generation(state) <= generationBefore) return 13;
        return 0;
    } catch (...) {
        if (!released) { try { releaseHook.set_value(); } catch (...) {} }
        if (remover.joinable()) remover.join(); if (locker.joinable()) locker.join(); if (callbackThread.joinable()) callbackThread.join();
        throw;
    }
}
static int resumeAfterQueueEndTest() {
    // 반복이 꺼진 상태로 마지막 곡을 끝까지 보낸 뒤 새 곡을 넣으면 그 곡을 송출해야 한다.
    constexpr dpp::snowflake guild = 3;
    auto manager = MusicPlayManagerTestAccess::create();
    auto state = std::make_shared<GuildPlaybackState>();
    state->queue->repeat = false;
    state->queue->enqueue(track("E"));
    MusicPlayManagerTestAccess::inject(manager, guild, state);
    std::promise<PreparedTrack> readyE; readyE.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::prepared(manager, "E", readyE.get_future().share());
    std::promise<PreparedTrack> readyN; readyN.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::prepared(manager, "N", readyN.get_future().share());
    MusicPlayManagerTestAccess::Output output(guild);
    for (int i = 0; i < 100000 && state->queue->nowplaying(); ++i)
        MusicPlayManagerTestAccess::callback(manager, output);
    if (state->queue->nowplaying() || output.audioPackets == 0 || output.recorded != 1) return 20;
    const int packetsBefore = output.audioPackets;
    MusicPlayManagerTestAccess::callback(manager, output);
    if (output.audioPackets != packetsBefore) return 21;
    manager.queue_music(guild, track("N"));
    MusicPlayManagerTestAccess::callback(manager, output);
    if (manager.getNowPlaying(guild).id != "N") return 22;
    if (output.audioPackets != packetsBefore + 1 || output.recorded != 2) return 23;
    return 0;
}
int main() {
    constexpr dpp::snowflake guild = 1;
    auto manager = MusicPlayManagerTestAccess::create();
    auto state = std::make_shared<GuildPlaybackState>();
    state->queue->enqueue(track("A")); state->queue->enqueue(track("B"));
    MusicPlayManagerTestAccess::inject(manager, guild, state);
    std::promise<PreparedTrack> readyA;
    readyA.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::prepared(manager, "A", readyA.get_future().share());
    std::promise<PreparedTrack> pendingB;
    MusicPlayManagerTestAccess::prepared(manager, "B", pendingB.get_future().share());
    MusicPlayManagerTestAccess::Output output(guild);

    MusicPlayManagerTestAccess::callback(manager, output);
    if (output.audioPackets != 1 || output.lastPacket.empty() || output.recorded != 1) return 1;
    int resetHookCalls = 0;
    MusicPlayManagerTestAccess::beforePumpReset(manager, [&] { ++resetHookCalls; });
    auto removed = manager.remove(guild, nullptr, 1);
    if (resetHookCalls != 1) return 5;
    state->queue->enqueue(track("C"));
    auto removedNonCurrent = manager.remove(guild, nullptr, 2);
    if (!removedNonCurrent || removedNonCurrent->id != "C" || resetHookCalls != 1) return 6;
    if (!removed || removed->id != "A" || manager.getNowPlaying(guild).id != "B") return 2;
    MusicPlayManagerTestAccess::callback(manager, output);
    if (output.silences != 1 || output.audioPackets != 1) return 3;
    pendingB.set_value({TEST_FIXTURE_PATH, true, {}});
    MusicPlayManagerTestAccess::callback(manager, output);
    if (output.audioPackets != 2 || output.lastPacket.empty() || output.recorded != 2) return 4;
    const int concurrentResult = concurrentRemoveCallbackTest();
    if (concurrentResult != 0) return concurrentResult;
    const int resumeResult = resumeAfterQueueEndTest();
    if (resumeResult != 0) return resumeResult;
    return 0;
}
