#pragma once

#include <chrono>

namespace bumbleBee {

class PacketTimeline {
public:
    using Clock = std::chrono::steady_clock;

    Clock::time_point schedule(Clock::time_point now, Clock::duration packetDuration);

private:
    Clock::time_point next_{};
    bool initialized_{false};
};

}
