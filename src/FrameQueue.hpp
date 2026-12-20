#ifndef C350_FRAME_QUEUE_HPP
#define C350_FRAME_QUEUE_HPP

#include "GrabEngine.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

/**
 * @brief Bounded thread-safe FIFO for frames and cycle markers.
 * @note Close the queue and join its users before destroying it.
 */
class FrameQueue
{
public:
    enum class PushResult { Queued, Full, Closed };

    struct Stats
    {
        std::size_t peakOccupancy = 0;
        std::uint64_t fullPushes = 0;
    };

    // PLC recorders queue cycle markers alongside their frames, in a single FIFO.
    struct Item
    {
        Frame frame;
        GateResult gate{GateStatus::FrameReady, 0, {}};
    };

    /**
     * @brief Allocate a fixed number of reusable FIFO slots for one recording.
     *
     * @param capacity Maximum number of queued items. Must be positive.
     * @throws std::invalid_argument If capacity is zero.
     */
    explicit FrameQueue(std::size_t capacity);

    /**
     * @brief Enqueue a frame without waiting for a free slot or disk I/O.
     *
     * @param frame Exchanges storage with a reusable slot on success. Retains its contents on failure.
     * @return Queued, Full, or Closed.
     */
    PushResult tryPush(Frame& frame);

    /**
     * @brief Wait for the oldest frame or for the queue to close and drain.
     *
     * @param out Exchanges storage with the retrieved frame on success.
     * @return True if a frame was retrieved. False when the closed queue is empty.
     */
    bool waitPop(Frame& out);

    /**
     * @brief Enqueue a frame or PLC cycle marker in the same FIFO as the recording data.
     *
     * @param item Exchanges contents with a reusable slot on success. Retains its contents on failure.
     * @return Queued, Full, or Closed.
     */
    PushResult tryPush(Item& item);

    /**
     * @brief Wait for the next frame or PLC cycle marker in arrival order.
     *
     * @param item Receives the queued item on success.
     * @return True if an item was retrieved. False when the closed queue is empty.
     */
    bool waitPop(Item& item);

    /**
     * @brief Reject further pushes and wake waiting readers so they can drain queued items.
     */
    void close();

    /**
     * @brief Take a synchronized snapshot of queue usage.
     *
     * @return Peak occupancy and the number of pushes rejected because the queue was full.
     */
    Stats stats() const;

private:
    std::vector<Item> slots_;
    mutable std::mutex mutex_;
    std::condition_variable available_;
    std::size_t head_ = 0;
    std::size_t tail_ = 0;
    std::size_t size_ = 0;
    bool closed_ = false;
    Stats stats_;
};

#endif
