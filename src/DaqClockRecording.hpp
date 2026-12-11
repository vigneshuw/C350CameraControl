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

/** @brief Own one DAQ-clocked camera recording and its SSD writer. Use from one thread. */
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
     * An observer must return promptly and handle its own failures.
     */
    void captureOne(std::chrono::milliseconds timeout,
                    const std::function<void(const Frame&)>& observe = {});

    /**
     * @brief Collect frames still in transit, disarm, and finalize the recording.
     *
     * @param daqScans Total complete multichannel scans after the DAQ has stopped its clock.
     * @param drainTimeout Window for receiving frames still in transit.
     * @return Frame counts and continuity results. A discrepancy preserves the files.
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
