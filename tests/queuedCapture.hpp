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

/**
 * @brief Run a timed capture with a bounded queue and drain the SSD writer before returning.
 *
 * @param camera Configured, idle camera to start and stop.
 * @param recorder Open recorder for the applied configuration and laser state.
 * @param laserOn Enable exposure-triggered illumination during capture when true.
 * @param duration Maximum requested capture duration.
 * @param prompt Message displayed when acquisition starts.
 * @param stopRequested Callback that returns true to end capture early.
 * @return Capture counts, start time, and queue statistics for the run.
 */
CaptureStats queuedCapture(SoftwareTriggeredAcquisition& camera, SsdRecorder& recorder,
                           bool laserOn, std::chrono::seconds duration, const char* prompt,
                           const std::function<bool()>& stopRequested);
