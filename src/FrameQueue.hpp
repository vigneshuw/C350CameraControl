#ifndef C350_FRAME_QUEUE_HPP
#define C350_FRAME_QUEUE_HPP

#include "GrabEngine.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

// One queue per recording. Close it and join the writer before destroying it.
class FrameQueue
{
public:
    enum class PushResult { Queued, Full, Closed };

    struct Stats
    {
        std::size_t peakOccupancy = 0;
        std::uint64_t fullPushes = 0;
    };

    explicit FrameQueue(std::size_t capacity);

    // Exchanges frame with a reusable slot on success. Full/Closed preserve frame.
    // Never waits for disk I/O or for a free slot.
    PushResult tryPush(Frame& frame);

    // Exchanges out with the oldest frame. False means closed and drained.
    bool waitPop(Frame& out);
    void close();
    Stats stats() const;

private:
    std::vector<Frame> slots_;
    mutable std::mutex mutex_;
    std::condition_variable available_;
    std::size_t head_ = 0;
    std::size_t tail_ = 0;
    std::size_t size_ = 0;
    bool closed_ = false;
    Stats stats_;
};

#endif
