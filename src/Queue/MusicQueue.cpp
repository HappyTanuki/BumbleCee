#include <Queue/MusicQueue.hpp>
#include <iostream>
#include <algorithm>
#include <Utils/QueuedMusicListEmbedProvider.hpp>

namespace bumbleBee {

void MusicQueue::enqueue(std::shared_ptr<MusicQueueElement> Element) {
    std::lock_guard<std::mutex> lock(queueMutex);
    queue.push_back(Element);
    // 재생 중인 곡이 없으면(빈 큐이거나 반복이 꺼진 채 마지막 곡이 끝난 경우) 새 곡을 현재 곡으로 지정한다.
    if (currentPlayingPosition == queue.end())
        currentPlayingPosition = --queue.end();
}

std::shared_ptr<MusicQueueElement> MusicQueue::dequeue() {
    std::lock_guard<std::mutex> lock(queueMutex);
    auto value = queue.front();
    queue.pop_front();
    return value;
}
std::shared_ptr<MusicQueueElement> MusicQueue::nowplaying() {
    std::lock_guard<std::mutex> lock(queueMutex);
    if (currentPlayingPosition == queue.end())
        return nullptr;
    else
        return *currentPlayingPosition;
}
std::list<std::shared_ptr<MusicQueueElement>>::iterator MusicQueue::next_music() {
    std::lock_guard<std::mutex> lock(queueMutex);
    if (queue.empty())
        return queue.end();
    if (currentPlayingPosition == --queue.end() && repeat)
        currentPlayingPosition = queue.begin();
    else if (currentPlayingPosition == --queue.end() && !repeat) // 반복이 꺼져있을 때 큐 재생이 끝난 경우
        currentPlayingPosition = queue.end();
    else if (currentPlayingPosition == queue.end() && !repeat) // 반복이 꺼져있고 현재 재생 곡이 없는데 새 곡이 들어왔을 경우
        currentPlayingPosition = --queue.end();
    else
        ++currentPlayingPosition;
    return currentPlayingPosition;
}
std::shared_ptr<MusicQueueElement> MusicQueue::jump_to_index(int idx) {
    std::lock_guard<std::mutex> lock(queueMutex);
    int index = 0;
    for (auto iter = queue.begin(); iter != queue.end(); iter++) {
        if (idx == index++) {
            currentPlayingPosition = iter;
            return *iter;
        }
    }
    return std::shared_ptr<MusicQueueElement>();
}
void MusicQueue::clear() {
    std::lock_guard<std::mutex> lock(queueMutex);
    queue.clear();
    currentPlayingPosition = queue.begin();
}
EraseResult MusicQueue::eraseAtDisplayPosition(int position) {
    std::lock_guard<std::mutex> lock(queueMutex);
    if (position < 0 || queue.empty())
        return {};

    auto target = queue.end();
    if (position == 0) {
        target = currentPlayingPosition;
    }
    else {
        target = queue.begin();
        const int offset = position - 1;
        for (int index = 0; index < offset && target != queue.end(); ++index)
            ++target;
    }

    if (target == queue.end())
        return {};

    const bool removedCurrent = target == currentPlayingPosition;
    const std::shared_ptr<MusicQueueElement> removed = *target;
    const auto after = queue.erase(target);
    if (removedCurrent) {
        currentPlayingPosition = after;
        if (currentPlayingPosition == queue.end() && repeat && !queue.empty())
            currentPlayingPosition = queue.begin();
    }
    return {removed, removedCurrent};
}

std::pair<std::shared_ptr<std::list<std::shared_ptr<MusicQueueElement>>>, std::list<std::shared_ptr<MusicQueueElement>>::iterator>
    MusicQueue::getQueueCopy() {
    std::lock_guard<std::mutex> lock(queueMutex);
    std::shared_ptr<std::list<std::shared_ptr<MusicQueueElement>>> returnValue = std::make_shared<std::list<std::shared_ptr<MusicQueueElement>>>();

    for (auto i = queue.begin(); i != queue.end(); i++)
        returnValue->push_back(*i);

    if (returnValue->begin() == returnValue->end() || currentPlayingPosition == queue.end())
        return std::make_pair(returnValue, returnValue->end());

    std::list<std::shared_ptr<MusicQueueElement>>::iterator iter = returnValue->begin();
    std::advance(iter, std::distance(queue.begin(), currentPlayingPosition));

    return std::make_pair(returnValue, iter);
}
int MusicQueue::size() {
    std::lock_guard<std::mutex> lock(queueMutex);
    return queue.size();
}
}
