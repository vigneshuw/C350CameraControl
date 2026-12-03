#pragma once

#include "FrameQueue.hpp"
#include "SsdRecorder.hpp"
#include <functional>

struct CaptureStats
{
    std::chrono::steady_clock::time_point started;
    std::uint64_t captured = 0, saved = 0, incomplete = 0, timeouts = 0;
    FrameQueue::Stats queue;
};

CaptureStats queuedCapture(SoftwareTriggeredAcquisition& camera, SsdRecorder& recorder,
                           bool laserOn, std::chrono::seconds duration, const char* prompt,
                           const std::function<bool()>& stopRequested);
