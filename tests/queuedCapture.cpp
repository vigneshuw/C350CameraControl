#include "queuedCapture.hpp"

#include <future>
#include <iostream>

using namespace std::chrono_literals;

CaptureStats queuedCapture(SoftwareTriggeredAcquisition& camera, SsdRecorder& recorder,
                           bool laserOn, std::chrono::seconds duration, const char* prompt,
                           const std::function<bool()>& stopRequested)
{
    CaptureStats result;
    FrameQueue queue(512);

    auto writer = std::async(std::launch::async, [&] {
        Frame out;
        while (queue.waitPop(out))
        {
            recorder.writeFrame(out);
            ++result.saved;
        }
    });

    std::exception_ptr captureError;
    try
    {
        camera.startAcquisition(laserOn);
        result.started = std::chrono::steady_clock::now();
        std::cout << (laserOn ? "CLASS 3R LASER ACTIVE. " : "Laser off. ")
                  << prompt << std::endl;

        const auto deadline = result.started + duration;
        Frame frame;
        while (!stopRequested() &&
               std::chrono::steady_clock::now() < deadline &&
               writer.wait_for(0ms) != std::future_status::ready)
        {
            switch (camera.grabOneFrame(frame, 100ms))
            {
            case GrabStatus::COMPLETE:
                ++result.captured;
                if (queue.tryPush(frame) == FrameQueue::PushResult::Full)
                    throw std::runtime_error("SSD writer queue full; recording stopped");
                break;
            case GrabStatus::INCOMPLETE:
                ++result.incomplete;
                break;
            case GrabStatus::TIMEOUT:
                ++result.timeouts;
                break;
            }
        }
    }
    catch (...)
    {
        captureError = std::current_exception();
    }

    // Stop exposures before waiting for queued writes, even after a grab or disk error.
    try { camera.stopAcquisition(); }
    catch (...) { if (!captureError) captureError = std::current_exception(); }
    queue.close();
    std::exception_ptr writerError;
    try { writer.get(); }
    catch (...) { writerError = std::current_exception(); }
    try { recorder.finish(); }
    catch (...) { if (!writerError) writerError = std::current_exception(); }

    result.queue = queue.stats();
    if (writerError || captureError)
        std::cerr << "Recording failed after " << result.captured << " complete frames, "
                  << result.saved << " saved, " << result.queue.fullPushes << " queue overflows.\n";
    if (writerError)
        std::rethrow_exception(writerError);
    if (captureError)
        std::rethrow_exception(captureError);
    return result;
}
