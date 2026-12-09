#include <Queue/MusicQueue.hpp>

#include <iostream>
#include <memory>
#include <string>

namespace {
std::shared_ptr<bumbleBee::MusicQueueElement> track(const std::string& id) {
    return std::make_shared<bumbleBee::MusicQueueElement>(
        id,
        id,
        dpp::user(),
        dpp::embed().set_title(id)
    );
}
}

int main() {
    bumbleBee::MusicQueue queue;
    queue.enqueue(track("a"));
    queue.enqueue(track("b"));
    queue.enqueue(track("c"));

    const bumbleBee::EraseResult queued = queue.eraseAtDisplayPosition(2);
    if (!queued.removed || queued.removed->id != "b" || queued.removedCurrent) {
        std::cerr << "queued track deletion failed\n";
        return 1;
    }
    if (queue.size() != 2 || !queue.nowplaying() || queue.nowplaying()->id != "a") {
        std::cerr << "queued deletion changed current track\n";
        return 2;
    }

    const bumbleBee::EraseResult current = queue.eraseAtDisplayPosition(0);
    if (!current.removed || current.removed->id != "a" || !current.removedCurrent) {
        std::cerr << "current track deletion failed\n";
        return 3;
    }
    if (queue.size() != 1 || !queue.nowplaying() || queue.nowplaying()->id != "c") {
        std::cerr << "current deletion did not select its successor\n";
        return 4;
    }

    const bumbleBee::EraseResult invalid = queue.eraseAtDisplayPosition(2);
    if (invalid.removed || queue.size() != 1) {
        std::cerr << "out-of-range deletion mutated queue\n";
        return 5;
    }

    bumbleBee::MusicQueue repeating;
    repeating.enqueue(track("first"));
    repeating.enqueue(track("middle"));
    repeating.enqueue(track("last"));
    repeating.next_music();
    repeating.next_music();
    if (!repeating.nowplaying() || repeating.nowplaying()->id != "last") {
        std::cerr << "repeat deletion setup failed\n";
        return 6;
    }

    const bumbleBee::EraseResult repeated = repeating.eraseAtDisplayPosition(0);
    if (!repeated.removedCurrent || !repeating.nowplaying() ||
        repeating.nowplaying()->id != "first") {
        std::cerr << "deleting the last current track did not wrap in repeat mode\n";
        return 7;
    }
    // 반복이 꺼진 상태로 마지막 곡이 끝난 뒤 추가된 곡은 바로 현재 곡이 되어야 한다.
    bumbleBee::MusicQueue finished;
    finished.repeat = false;
    finished.enqueue(track("ended"));
    finished.next_music();
    if (finished.nowplaying()) {
        std::cerr << "non-repeat queue did not stop after the last track\n";
        return 8;
    }
    finished.enqueue(track("fresh"));
    if (!finished.nowplaying() || finished.nowplaying()->id != "fresh") {
        std::cerr << "track queued after the end did not become current\n";
        return 9;
    }
    finished.enqueue(track("later"));
    if (!finished.nowplaying() || finished.nowplaying()->id != "fresh") {
        std::cerr << "subsequent enqueue replaced the current track\n";
        return 10;
    }
    return 0;
}
