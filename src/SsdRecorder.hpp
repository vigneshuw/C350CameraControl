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
    /**
     * @brief Create a recorder that writes whole frames into size-limited chunks.
     *
     * @param chunkLimitBytes Maximum bytes per pixel chunk. Defaults to 4 GB.
     */
    explicit SsdRecorder(std::uint64_t chunkLimitBytes = 4'000'000'000ULL);

    /**
     * @brief Close any remaining file descriptors. Call finish() explicitly to receive close errors.
     */
    ~SsdRecorder() noexcept;

    /**
     * @brief Disable copying because the recorder owns its open file descriptors.
     */
    SsdRecorder(const SsdRecorder&) = delete;

    /**
     * @brief Disable copy assignment to keep recording files under one owner.
     */
    SsdRecorder& operator=(const SsdRecorder&) = delete;

    /**
     * @brief Create the camera output directory, pixel chunk, index, and applied configuration file.
     *
     * @param runDirectory Shared run directory. Its camera subdirectory must be new.
     * @param config Applied camera settings describing the frames to be written.
     * @param laserOn Laser state to record in the configuration and frame index.
     */
    void open(const std::filesystem::path& runDirectory,
              const AppliedCameraConfig& config, bool laserOn);

    /**
     * @brief Synchronously append one complete frame and its little-endian index record.
     *
     * @param frame Frame whose pixel format, dimensions, and payload match the applied configuration.
     */
    void writeFrame(const Frame& frame);

    /**
     * @brief Close the recording files and report close errors. Safe to repeat after success.
     */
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
