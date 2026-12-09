#pragma once

#include <cstdint>
#include <mutex>

namespace bumbleBee {

enum class PlaybackClaim {
    Claimed,
    Duplicate,
    Busy,
    Stale
};

enum class PlaybackAction {
    None,
    Advance
};

struct PlaybackTransition {
    PlaybackAction action{PlaybackAction::None};
    uint64_t generation{};
};

class PlaybackSession {
public:
    uint64_t generation() const;
    PlaybackClaim claim(uint64_t generation);
    void release(uint64_t generation);

    PlaybackTransition skip();
    PlaybackTransition sourceEnded(uint64_t generation);
    PlaybackTransition stop();

private:
    static constexpr uint64_t noActiveSender = UINT64_MAX;

    mutable std::mutex mutex_;
    uint64_t generation_{};
    uint64_t activeSender_{noActiveSender};
};

}
