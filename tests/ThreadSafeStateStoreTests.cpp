#include <Utils/ThreadSafeStateStore.hpp>

#include <atomic>
#include <cassert>
#include <memory>
#include <thread>
#include <vector>

int main() {
    bumbleBee::ThreadSafeStateStore<int, int> store;
    std::atomic<int> factoryCalls{0};
    std::vector<std::shared_ptr<int>> results(64);
    std::vector<std::thread> workers;
    workers.reserve(results.size());

    for (std::size_t i = 0; i < results.size(); ++i) {
        workers.emplace_back([&, i] {
            results[i] = store.getOrCreate(7, [&] {
                ++factoryCalls;
                return std::make_shared<int>(42);
            });
        });
    }
    for (auto& worker : workers)
        worker.join();

    assert(factoryCalls == 1);
    for (const auto& result : results) {
        assert(result == results.front());
        assert(*result == 42);
    }

    const auto snapshot = store.snapshot();
    assert(snapshot.size() == 1);
    assert(snapshot.front().first == 7);
    assert(snapshot.front().second == results.front());
}
