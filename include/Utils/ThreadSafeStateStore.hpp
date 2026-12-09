#pragma once

#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bumbleBee {

template <typename Key, typename Value, typename Hash = std::hash<Key>>
class ThreadSafeStateStore {
public:
    template <typename Factory>
    std::shared_ptr<Value> getOrCreate(const Key& key, Factory&& factory) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = values_.find(key);
        if (found != values_.end())
            return found->second;

        std::shared_ptr<Value> value = std::forward<Factory>(factory)();
        values_.emplace(key, value);
        return value;
    }

    std::vector<std::pair<Key, std::shared_ptr<Value>>> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::pair<Key, std::shared_ptr<Value>>> result;
        result.reserve(values_.size());
        for (const auto& [key, value] : values_)
            result.emplace_back(key, value);
        return result;
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<Key, std::shared_ptr<Value>, Hash> values_;
};

}
