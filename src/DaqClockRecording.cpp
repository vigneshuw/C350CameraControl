#include "DaqClockRecording.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <locale>
#include <stdexcept>

using namespace std::chrono_literals;

namespace
{
// The run ID comes from a directory name and may require JSON escaping.
void writeJsonString(std::ostream& out, const std::string& value)
{
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (unsigned char ch : value)
    {
        if (ch < 0x20)
            out << "\\u00" << hex[ch >> 4] << hex[ch & 15];
        else
        {
            if (ch == '"' || ch == '\\')
                out << '\\';
            out << static_cast<char>(ch);
        }
    }
    out << '"';
}
}

bool DaqClockRecordingStats::matchesDaq() const noexcept
{
    return receivedFrames == expectedFrames && savedFrames == expectedFrames &&
           incompleteFrames == 0 && frameIdDiscontinuities == 0;
}

DaqClockRecording::DaqClockRecording(HardwareTriggeredAcquisition& camera,
                                     const std::filesystem::path& runDirectory,
                                     AppliedCameraConfig applied, DaqClockConfig clock, bool laserOn)
    : camera_(camera), runDirectory_(runDirectory.lexically_normal()), clock_(clock)
{
    if (runDirectory_.filename().empty())
        runDirectory_ = runDirectory_.parent_path();
    if (runDirectory_.filename().empty() || runDirectory_.filename() == "." ||
        runDirectory_.filename() == "..")
        throw std::invalid_argument("Supply a run directory with a run ID");

    // Store the nominal externally clocked rate for playback and run metadata.
    applied.actualFrameRate = clock_.frameRate();
    recorder_.open(runDirectory_, applied, laserOn);
    camera_.armDaqClock(clock_, laserOn);
    open_ = true;
    try
    {
        // Disk writes happen on the worker so capture can keep draining the camera.
        // Read savedFrames only after joining the writer.
        writer_ = std::async(std::launch::async, [this] {
            Frame frame;
            while (queue_.waitPop(frame))
            {
                recorder_.writeFrame(frame);
                ++stats_.savedFrames;
            }
        });
    }
    catch (...)
    {
        try { close(); } catch (...) {}
        throw;
    }
}

DaqClockRecording::~DaqClockRecording() noexcept
{
    try { close(); } catch (...) {}
}

void DaqClockRecording::captureOne(std::chrono::milliseconds timeout,
                                   const std::function<void(const Frame&)>& observe)
{
    if (!open_)
        throw std::logic_error("DAQ-clock recording is closed");
    try
    {
        if (writer_.wait_for(0ms) == std::future_status::ready)
            writer_.get(); // The writer only finishes early on a write failure.
        switch (camera_.grabDaqClockFrame(frame_, timeout))
        {
        case GrabStatus::COMPLETE:
            ++stats_.receivedFrames;
            if (lastFrameId_ && frame_.frameId != *lastFrameId_ + 1)
                ++stats_.frameIdDiscontinuities;
            lastFrameId_ = frame_.frameId;
            if (observe)
                observe(frame_);
            // A full queue is a recording fault. Continuing would leave a gap.
            if (queue_.tryPush(frame_) != FrameQueue::PushResult::Queued)
                throw std::runtime_error("DAQ-clock recording queue overflow");
            break;
        case GrabStatus::INCOMPLETE:
            ++stats_.incompleteFrames;
            break;
        case GrabStatus::TIMEOUT:
            // A quiet clock is normal while waiting for the DAQ or during a pause.
            break;
        }
    }
    catch (...)
    {
        try { close(); } catch (...) {}
        throw;
    }
}

DaqClockRecordingStats DaqClockRecording::finish(std::uint64_t daqScans,
                                                std::chrono::milliseconds drainTimeout)
{
    if (!open_)
        throw std::logic_error("DAQ-clock recording is closed");
    if (drainTimeout < 0ms)
        throw std::invalid_argument("Drain timeout must be nonnegative");

    // Each complete group of N scan-clock edges should yield one camera frame.
    // The remainder is a partial group that never reaches Counter1End.
    stats_.daqScans = daqScans;
    stats_.expectedFrames = daqScans / clock_.pulsesPerFrame;
    // After the DAQ stops, a triggered frame can still be in transit. Keep
    // draining for the whole window so we can also detect unexpected extra frames.
    const auto deadline = std::chrono::steady_clock::now() + drainTimeout;
    do
    {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        captureOne(std::clamp(remaining, 0ms, 20ms));
    } while (std::chrono::steady_clock::now() < deadline);
    close();

    std::ofstream metadata;
    metadata.exceptions(std::ios::failbit | std::ios::badbit);
    metadata.open(runDirectory_ / "camera" / "daq-clock.json");
    metadata.imbue(std::locale::classic());
    metadata << std::setprecision(17) << "{\n  \"run_id\": ";
    writeJsonString(metadata, runDirectory_.filename().string());
    metadata << ",\n  \"sample_clock_hz\": " << clock_.sampleClockHz
             << ",\n  \"pulses_per_frame\": " << clock_.pulsesPerFrame
             << ",\n  \"trigger_edge\": \"rising\""
             << ",\n  \"nominal_frame_rate_hz\": " << clock_.frameRate()
             << ",\n  \"daq_scans\": " << stats_.daqScans
             << ",\n  \"expected_frames\": " << stats_.expectedFrames
             << ",\n  \"received_frames\": " << stats_.receivedFrames
             << ",\n  \"saved_frames\": " << stats_.savedFrames
             << ",\n  \"incomplete_frames\": " << stats_.incompleteFrames
             << ",\n  \"frame_id_discontinuities\": " << stats_.frameIdDiscontinuities
             << ",\n  \"matches_daq\": " << std::boolalpha << stats_.matchesDaq() << "\n}\n";
    metadata.close();
    return stats_;
}

void DaqClockRecording::close()
{
    if (!open_)
        return;
    open_ = false;
    std::exception_ptr failure;
    auto attempt = [&failure](auto action) {
        try { action(); } catch (...) { if (!failure) failure = std::current_exception(); }
    };
    // Stop the camera, then let the writer consume queued frames before closing
    // its files. Complete every cleanup step even if an earlier one failed.
    attempt([&] { camera_.stopAcquisition(); });
    queue_.close();
    if (writer_.valid())
        attempt([&] { writer_.get(); });
    attempt([&] { recorder_.finish(); });
    if (failure)
        std::rethrow_exception(failure);
}
