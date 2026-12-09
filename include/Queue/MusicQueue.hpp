#pragma once
#include <memory>
#include <functional>
#include <condition_variable>
#include <list>
#include <dpp/dpp.h>
#include <Queue/MusicQueueElement.hpp>

namespace bumbleBee {

struct EraseResult {
    std::shared_ptr<MusicQueueElement> removed;
    bool removedCurrent{false};
};

class MusicQueue {
public:
    MusicQueue() {
        queue = std::list<std::shared_ptr<MusicQueueElement>>();
        currentPlayingPosition = queue.begin();
        repeat = true;
    }
    void
        enqueue(std::shared_ptr<MusicQueueElement> Element);
    std::shared_ptr<MusicQueueElement>
        dequeue();
    std::shared_ptr<MusicQueueElement>
        nowplaying();
    std::list<std::shared_ptr<MusicQueueElement>>::iterator
        next_music();
    std::shared_ptr<MusicQueueElement>
        jump_to_index(int idx);
    void
        clear();
    EraseResult
        eraseAtDisplayPosition(int position);
    std::pair<std::shared_ptr<std::list<std::shared_ptr<MusicQueueElement>>>, std::list<std::shared_ptr<MusicQueueElement>>::iterator>
        getQueueCopy();
    int
        size();

    bool repeat;

private:
    std::list<std::shared_ptr<MusicQueueElement>> queue;
    std::list<std::shared_ptr<MusicQueueElement>>::iterator currentPlayingPosition;
    std::mutex queueMutex;
};
}