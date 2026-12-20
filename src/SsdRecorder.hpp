//
// Created by Vignesh Selvaraj on 12/1/26.
//

#ifndef C350_SSDRECORDER_HPP
#define C350_SSDRECORDER_HPP

#include "GrabEngine.hpp"

#include <cstdint>
#include <filesystem>

/**
 * @brief Own the raw camera chunk and index files for one active recording.
 * @note Use from one thread. Writes are synchronous.
 *
 * @code{.cpp}
 * SsdRecorder recorder;
 * recorder.open(runDirectory, applied, false);
 * recorder.writeFrame(frame); // Complete frame with the applied layout.
 * recorder.finish();
 * @endcode
 */
class SsdRecorder
{
public:
    /**
     * @brief Create a recorder that writes whole frames into size-limited chunks.
     *
     * @param chunkLimitBytes Maximum bytes per pixel chunk. Defaults to 4 GB.
     * @throws std::invalid_argument If the chunk limit is zero.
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
     * @throws std::logic_error If the recorder already has an open recording.
     * @throws std::invalid_argument If the path or applied layout is invalid.
     * @throws std::runtime_error If the camera directory exists or a file operation fails.
     */
    void open(const std::filesystem::path& runDirectory,
              const AppliedCameraConfig& config, bool laserOn);

    /**
     * @brief Synchronously append one complete frame and its little-endian index record.
     *
     * @param frame Caller-owned frame borrowed for the duration of the call.
     * @throws std::logic_error If the recorder is closed.
     * @throws std::invalid_argument If the frame layout differs from the applied configuration.
     * @throws std::system_error If writing or rolling the chunk fails.
     */
    void writeFrame(const Frame& frame);

    /**
     * @brief Close the recording files. Safe to repeat after success.
     * @throws std::system_error If closing either file fails.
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
