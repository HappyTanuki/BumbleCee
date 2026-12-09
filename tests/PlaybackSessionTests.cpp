#include <Audio/PlaybackSession.hpp>

#include <iostream>

int main() {
    bumbleBee::PlaybackSession session;

    const uint64_t first = session.generation();
    if (session.claim(first) != bumbleBee::PlaybackClaim::Claimed) {
        std::cerr << "first sender could not claim session\n";
        return 1;
    }
    if (session.claim(first) != bumbleBee::PlaybackClaim::Duplicate) {
        std::cerr << "duplicate sender was not identified\n";
        return 2;
    }

    const bumbleBee::PlaybackTransition skipped = session.skip();
    if (skipped.action != bumbleBee::PlaybackAction::Advance || skipped.generation == first) {
        std::cerr << "skip did not advance generation immediately\n";
        return 3;
    }
    if (session.claim(skipped.generation) != bumbleBee::PlaybackClaim::Busy) {
        std::cerr << "new generation did not wait for old sender ownership\n";
        return 4;
    }
    if (session.claim(first) != bumbleBee::PlaybackClaim::Stale) {
        std::cerr << "old generation was not identified as stale\n";
        return 5;
    }

    session.release(first);
    if (session.claim(skipped.generation) != bumbleBee::PlaybackClaim::Claimed) {
        std::cerr << "new generation could not claim after old sender released\n";
        return 6;
    }

    if (session.sourceEnded(first).action != bumbleBee::PlaybackAction::None) {
        std::cerr << "stale sender advanced the queue\n";
        return 5;
    }

    const bumbleBee::PlaybackTransition ended = session.sourceEnded(skipped.generation);
    if (ended.action != bumbleBee::PlaybackAction::Advance || ended.generation == skipped.generation) {
        std::cerr << "current EOF did not advance to a fresh generation\n";
        return 6;
    }

    return 0;
}
