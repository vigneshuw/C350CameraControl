#pragma once

#include "FrameQueue.hpp"
#include "SsdRecorder.hpp"

#include <functional>
#include <future>

struct DaqClockRecordingStats
{
    std::uint64_t daqScans = 0;
    std::uint64_t expectedFrames = 0;
    std::uint64_t receivedFrames = 0;
    std::uint64_t savedFrames = 0;
    std::uint64_t incompleteFrames = 0;
    std::uint64_t frameIdDiscontinuities = 0;

    /** @brief Check for a complete, continuous recording matching the DAQ scan count. */
    bool matchesDaq() const noexcept;
};

/**
 * @brief Own one DAQ-clocked recording and its SSD writer.
 *
 * @note Construct, capture, and finalize on one thread. The configured camera
 * remains caller-owned and must outlive the recording.
 *
 * @code{.cpp}
 * DaqClockRecording recording(camera, runDirectory, applied, {10000.0, 100});
 * // Start the DAQ and call captureOne repeatedly while it runs.
 * recording.captureOne(std::chrono::milliseconds(20));
 * // Stop the DAQ and obtain the final count of complete scans.
 * const auto stats = recording.finish(daqScans);
 * @endcode
 */
class DaqClockRecording
{
public:
    /**
     * @brief Open a new camera recording and arm the camera before the DAQ clock starts.
     *
     * @param camera Configured, disarmed camera. It must outlive this recording.
     * @param runDirectory Shared run directory. Its final component is the run ID.
     * @param applied Applied settings returned by camera configuration.
     * @param clock DAQ scan rate and requested pulse divisor.
     * @param laserOn Enable exposure-triggered illumination when true.
     * @throws std::invalid_argument If the run path, camera settings, clock, or divisor is invalid.
     * @throws std::logic_error If the camera is already armed or requires configuration.
     * @throws std::runtime_error If file setup, arming, or writer startup fails.
     */
    DaqClockRecording(HardwareTriggeredAcquisition& camera, const std::filesystem::path& runDirectory,
                      AppliedCameraConfig applied, DaqClockConfig clock, bool laserOn = false);

    /** @brief Disarm and drain the writer if the run exits before finish(). */
    ~DaqClockRecording() noexcept;

    /**
     * @brief Receive and enqueue one frame if available. Keep calling while the DAQ runs.
     *
     * @param timeout Maximum camera wait. A timeout leaves the run open.
     * @param observe Optional synchronous view of a complete frame before it moves to the writer.
     * The reference and its pixel storage are borrowed only for the duration of the callback.
     * Copy any data needed afterward. The function does not retain the observer.
     * @throws std::logic_error If the recording is closed.
     * @throws std::invalid_argument If the timeout is negative.
     * @throws std::runtime_error If the writer, SDK, or frame queue reports a capture fault.
     * @note Capture failures and exceptions escaping the observer trigger cleanup before rethrowing.
     */
    void captureOne(std::chrono::milliseconds timeout,
                    const std::function<void(const Frame&)>& observe = {});

    /**
     * @brief Collect frames still in transit, disarm, and finalize the recording.
     *
     * @param daqScans Total complete multichannel scans after the DAQ has stopped its clock.
     * @param drainTimeout Window for polling frames still in transit. Writer cleanup can take longer.
     * @return Frame counts and continuity results. Use matchesDaq() for the strict comparison.
     * @throws std::logic_error If the recording is closed.
     * @throws std::invalid_argument If the drain timeout is negative.
     * @throws std::runtime_error If draining, disarming, closing, or writing metadata fails.
     */
    DaqClockRecordingStats finish(std::uint64_t daqScans,
                                  std::chrono::milliseconds drainTimeout = std::chrono::milliseconds(500));

private:
    HardwareTriggeredAcquisition& camera_;
    std::filesystem::path runDirectory_;
    DaqClockConfig clock_;
    SsdRecorder recorder_;
    FrameQueue queue_{512};
    Frame frame_;
    DaqClockRecordingStats stats_;
    std::optional<std::uint64_t> lastFrameId_;
    std::future<void> writer_;
    bool open_ = false;

    /** @brief Disarm the camera, join the writer, and close the recording files. */
    void close();
};
