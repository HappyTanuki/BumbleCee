#include <Audio/PlaybackSession.hpp>

namespace bumbleBee {

uint64_t PlaybackSession::generation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation_;
}

PlaybackClaim PlaybackSession::claim(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (generation != generation_)
        return PlaybackClaim::Stale;
    if (activeSender_ == generation)
        return PlaybackClaim::Duplicate;
    if (activeSender_ != noActiveSender)
        return PlaybackClaim::Busy;
    activeSender_ = generation;
    return PlaybackClaim::Claimed;
}

void PlaybackSession::release(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (activeSender_ == generation)
        activeSender_ = noActiveSender;
}

PlaybackTransition PlaybackSession::skip() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    return {PlaybackAction::Advance, generation_};
}

PlaybackTransition PlaybackSession::sourceEnded(uint64_t generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (generation != generation_)
        return {PlaybackAction::None, generation_};
    if (activeSender_ == generation)
        activeSender_ = noActiveSender;
    ++generation_;
    return {PlaybackAction::Advance, generation_};
}

PlaybackTransition PlaybackSession::stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    return {PlaybackAction::None, generation_};
}

}
