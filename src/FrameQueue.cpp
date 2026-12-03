#include "FrameQueue.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

FrameQueue::FrameQueue(std::size_t capacity) : slots_(capacity)
{
    if (capacity == 0)
        throw std::invalid_argument("FrameQueue capacity must be positive");
}

FrameQueue::PushResult FrameQueue::tryPush(Frame& frame)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_)
            return PushResult::Closed;
        if (size_ == slots_.size())
        {
            ++stats_.fullPushes;
            return PushResult::Full;
        }

        std::swap(frame, slots_[tail_]);
        tail_ = (tail_ + 1) % slots_.size();
        ++size_;
        stats_.peakOccupancy = std::max(stats_.peakOccupancy, size_);
    }
    available_.notify_one();
    return PushResult::Queued;
}

bool FrameQueue::waitPop(Frame& out)
{
    std::unique_lock<std::mutex> lock(mutex_);
    available_.wait(lock, [this] { return size_ != 0 || closed_; });
    if (size_ == 0)
        return false;

    std::swap(out, slots_[head_]);
    head_ = (head_ + 1) % slots_.size();
    --size_;
    return true;
}

void FrameQueue::close()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    available_.notify_all();
}

FrameQueue::Stats FrameQueue::stats() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}
