#pragma once

#include <utility>
#include <vector>
#include <cstddef>

namespace ttd3d::presentation {

/** FIFO for snapshots whose source order is newest-first. */
template <typename T>
class NativeNewsAlertQueue {
public:
    void AppendNewestFirst(const std::vector<T>& newest_first) {
        for (auto item = newest_first.rbegin(); item != newest_first.rend(); ++item) {
            queue_.push_back(*item);
        }
    }

    [[nodiscard]] bool TryPop(T& out) {
        if (queue_.empty()) return false;
        out = std::move(queue_.front());
        queue_.erase(queue_.begin());
        return true;
    }

    void Clear() { queue_.clear(); }
    [[nodiscard]] bool IsEmpty() const { return queue_.empty(); }
    [[nodiscard]] std::size_t Size() const { return queue_.size(); }

private:
    std::vector<T> queue_;
};

}  // namespace ttd3d::presentation
