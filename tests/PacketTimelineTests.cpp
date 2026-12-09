#include <Audio/PacketTimeline.hpp>

#include <chrono>
#include <iostream>

int main() {
    using namespace std::chrono_literals;
    using Clock = bumbleBee::PacketTimeline::Clock;

    const Clock::time_point start{};
    bumbleBee::PacketTimeline timeline;

    if (timeline.schedule(start, 20ms) != start) {
        std::cerr << "first packet was not immediate\n";
        return 1;
    }
    if (timeline.schedule(start + 5ms, 20ms) != start + 20ms) {
        std::cerr << "packet cadence did not accumulate duration\n";
        return 2;
    }
    if (timeline.schedule(start + 100ms, 20ms) != start + 100ms) {
        std::cerr << "stalled timeline attempted to catch up\n";
        return 3;
    }
    if (timeline.schedule(start + 101ms, 20ms) != start + 120ms) {
        std::cerr << "cadence did not resume from stall time\n";
        return 4;
    }
    return 0;
}
