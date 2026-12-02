//
// Created by Vignesh Selvaraj on 12/1/26.
//

#ifndef C350_SSDRECORDER_HPP
#define C350_SSDRECORDER_HPP

#include "GrabEngine.hpp"

#include <cstdint>
#include <filesystem>

// One caller owns the recorder. writeFrame performs synchronous disk I/O.
class SsdRecorder
{
public:
    explicit SsdRecorder(std::uint64_t chunkLimitBytes = 4'000'000'000ULL);
    ~SsdRecorder() noexcept;
    SsdRecorder(const SsdRecorder&) = delete;
    SsdRecorder& operator=(const SsdRecorder&) = delete;

    // runDirectory is shared with the DAQ. Its camera/ subdirectory must be new.
    void open(const std::filesystem::path& runDirectory,
              const AppliedCameraConfig& config, bool laserOn);
    // Pass only frames returned with GrabStatus::COMPLETE.
    void writeFrame(const Frame& frame);
    // Closes the files and reports close errors. Safe to repeat after success.
    void finish();

private:
    const std::uint64_t chunkLimit_;
    std::filesystem::path cameraDirectory_;
    AppliedCameraConfig config_{};
    std::uint32_t exposureNs_ = 0;
    bool laserOn_ = false;
    int pixelFile_ = -1;
    int indexFile_ = -1;
    std::uint32_t chunkNumber_ = 0;
    std::uint64_t chunkOffset_ = 0;
};
#endif
