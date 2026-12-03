#include "FrameQueue.hpp"

#include <cstdlib>
#include <future>
#include <iostream>
#include <stdexcept>

namespace
{
using Result = FrameQueue::PushResult;

void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Frame makeFrame(std::uint64_t id)
{
    Frame frame;
    frame.frameId = id;
    frame.pixels = {static_cast<std::uint8_t>(id)};
    return frame;
}

void checkOrderingAndDrain()
{
    FrameQueue queue(2);
    auto first = makeFrame(1);
    auto second = makeFrame(2);
    auto third = makeFrame(3);
    auto* firstPixels = first.pixels.data();
    auto* thirdPixels = third.pixels.data();

    check(queue.tryPush(first) == Result::Queued, "First push failed");
    check(queue.tryPush(second) == Result::Queued, "Second push failed");
    check(queue.tryPush(third) == Result::Full, "Overflow not reported");
    check(third.frameId == 3 && third.pixels.data() == thirdPixels, "Full push consumed frame");

    Frame out;
    check(queue.waitPop(out) && out.frameId == 1 && out.pixels.data() == firstPixels,
          "First frame lost or pixels copied");
    check(queue.tryPush(third) == Result::Queued, "Cannot reuse freed slot");
    queue.close();
    queue.close();
    auto late = makeFrame(4);
    check(queue.tryPush(late) == Result::Closed && late.frameId == 4 && late.pixels.at(0) == 4,
          "Push after close accepted or modified frame");
    check(queue.waitPop(out) && out.frameId == 2, "Second frame lost");
    check(queue.waitPop(out) && out.frameId == 3 && out.pixels.data() == thirdPixels,
          "Wrapped frame lost or pixels copied");
    check(!queue.waitPop(out) && out.frameId == 3, "Drained pop modified output");
    const auto stats = queue.stats();
    check(stats.peakOccupancy == 2 && stats.fullPushes == 1, "Incorrect queue statistics");
}

void checkWakeup(bool sendFrame)
{
    FrameQueue queue(1);
    std::promise<void> started;
    auto reader = std::async(std::launch::async, [&] {
        Frame out;
        started.set_value();
        return queue.waitPop(out) ? out.frameId : 0;
    });
    started.get_future().wait();
    if (sendFrame)
    {
        auto frame = makeFrame(7);
        queue.tryPush(frame);
    }
    else
        queue.close();
    check(reader.get() == (sendFrame ? 7u : 0u), "Unexpected waiting reader result");
    queue.close();
}
}

int main()
{
    try
    {
        try
        {
            FrameQueue invalid(0);
            throw std::runtime_error("Zero capacity accepted");
        }
        catch (const std::invalid_argument&) {}
        checkOrderingAndDrain();
        checkWakeup(true);
        checkWakeup(false);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
