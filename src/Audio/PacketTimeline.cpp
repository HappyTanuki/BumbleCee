#include <Audio/PacketTimeline.hpp>

namespace bumbleBee {

PacketTimeline::Clock::time_point PacketTimeline::schedule(
    Clock::time_point now,
    Clock::duration packetDuration
) {
    if (!initialized_ || next_ < now) {
        next_ = now;
        initialized_ = true;
    }
    const Clock::time_point sendAt = next_;
    next_ += packetDuration;
    return sendAt;
}

}
