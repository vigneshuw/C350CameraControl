//
// Created by Vignesh Selvaraj on 12/1/26.
//

#include "SsdRecorder.hpp"

#include <array>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace fs = std::filesystem;

namespace
{
int createFile(const fs::path& path)
{
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0)
        throw std::system_error(errno, std::generic_category(), path.string());
    return fd;
}

int createChunk(const fs::path& directory, std::uint32_t number)
{
    std::ostringstream name;
    name.imbue(std::locale::classic());
    name << "frames_" << std::setfill('0') << std::setw(3) << number << ".bin";
    return createFile(directory / name.str());
}

int closeFile(int& fd) noexcept
{
    if (fd >= 0 && ::close(std::exchange(fd, -1)) < 0)
        return errno;
    return 0;
}

// A failed partial append must not leave a fragment at the end of index.bin.
void append(int fd, const std::uint8_t* data, std::size_t size, const char* description)
{
    std::size_t done = 0;
    while (done < size)
    {
        const auto count = ::write(fd, data + done, size - done);
        if (count > 0)
        {
            done += static_cast<std::size_t>(count);
            continue;
        }
        const int error = count < 0 ? errno : EIO;
        if (error == EINTR)
            continue;
        if (done > 0)
        {
            const auto start = ::lseek(fd, -static_cast<off_t>(done), SEEK_CUR);
            if (start < 0 || ::ftruncate(fd, start) < 0)
                throw std::system_error(errno, std::generic_category(), "Rolling back partial append");
        }
        throw std::system_error(error, std::generic_category(), description);
    }
}

template<typename UInt>
void putLittleEndian(std::uint8_t*& out, UInt value)
{
    for (std::size_t i = 0; i < sizeof(UInt); ++i)
    {
        *out++ = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

void writeConfig(const fs::path& path, const AppliedCameraConfig& config, bool laserOn)
{
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path);
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10)
        << "{\n  \"width\": " << config.width << ",\n  \"height\": " << config.height
        << ",\n  \"offset_x\": " << config.offsetX << ",\n  \"offset_y\": " << config.offsetY
        << ",\n  \"pixel_format\": \"" << (config.pixelFormat == PixelFormat::Mono8 ? "Mono8" : "Mono12")
        << "\",\n  \"frame_rate_hz\": " << config.actualFrameRate
        << ",\n  \"gain_multiplier\": " << config.gainMultiplier
        << ",\n  \"exposure_us\": " << config.exposureTime
        << ",\n  \"laser_on\": " << std::boolalpha << laserOn << "\n}\n";
    out.close();
}
}

SsdRecorder::SsdRecorder(std::uint64_t chunkLimitBytes) : chunkLimit_(chunkLimitBytes)
{
    if (chunkLimit_ == 0)
        throw std::invalid_argument("Chunk size must be positive");
}

SsdRecorder::~SsdRecorder() noexcept
{
    closeFile(pixelFile_);
    closeFile(indexFile_);
}

void SsdRecorder::open(const fs::path& runDirectory, const AppliedCameraConfig& config, bool laserOn)
{
    if (indexFile_ >= 0)
        throw std::logic_error("A recording is already open");
    if (runDirectory.empty() || !config.width || !config.height ||
        (config.pixelFormat != PixelFormat::Mono8 && config.pixelFormat != PixelFormat::Mono12) ||
        !std::isfinite(config.gainMultiplier) || config.gainMultiplier <= 0 ||
        !std::isfinite(config.actualFrameRate) || config.actualFrameRate <= 0)
        throw std::invalid_argument("Invalid recording directory or camera configuration");

    const double ns = std::round(config.exposureTime * 1000.0);
    if (!std::isfinite(ns) || ns <= 0 || ns > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("Exposure does not fit the index record");
    const unsigned bytesPerPixel = config.pixelFormat == PixelFormat::Mono8 ? 1 : 2;
    const auto bytes = std::uint64_t{config.width} * config.height * bytesPerPixel;
    if (bytes > chunkLimit_ || bytes > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("One frame exceeds the chunk or index size limit");

    cameraDirectory_ = runDirectory / "camera";
    fs::create_directories(runDirectory);
    if (!fs::create_directory(cameraDirectory_))
        throw std::runtime_error("Camera recording directory already exists: " + cameraDirectory_.string());

    const auto indexPath = cameraDirectory_ / "index.bin";
    const auto configPath = cameraDirectory_ / "config.json";
    try
    {
        pixelFile_ = createChunk(cameraDirectory_, 0);
        indexFile_ = createFile(indexPath);
        writeConfig(configPath, config, laserOn);
    }
    catch (...)
    {
        // Undo only this open attempt. Leave the shared run directory in place.
        std::error_code ignored;
        if (indexFile_ >= 0)
        {
            closeFile(indexFile_);
            fs::remove(indexPath, ignored);
            fs::remove(configPath, ignored);
        }
        if (pixelFile_ >= 0)
        {
            closeFile(pixelFile_);
            fs::remove(cameraDirectory_ / "frames_000.bin", ignored);
        }
        fs::remove(cameraDirectory_, ignored);
        throw;
    }

    config_ = config;
    laserOn_ = laserOn;
    exposureNs_ = static_cast<std::uint32_t>(ns);
    chunkNumber_ = 0;
    chunkOffset_ = 0;
}

void SsdRecorder::writeFrame(const Frame& frame)
{
    if (indexFile_ < 0)
        throw std::logic_error("Recording is closed");
    const unsigned bytesPerPixel = config_.pixelFormat == PixelFormat::Mono8 ? 1 : 2;
    const auto bytes = std::uint64_t{config_.width} * config_.height * bytesPerPixel;
    if (frame.width != config_.width || frame.height != config_.height ||
        frame.pixelFormat != config_.pixelFormat || frame.pixels.size() != bytes)
        throw std::invalid_argument("Frame layout differs from the applied configuration");

    try
    {
        if (bytes > chunkLimit_ - chunkOffset_)
        {
            const int error = closeFile(pixelFile_);
            if (error)
                throw std::system_error(error, std::generic_category(), "Closing pixel chunk");
            if (chunkNumber_ == std::numeric_limits<std::uint32_t>::max())
                throw std::overflow_error("Chunk number exceeds index range");
            pixelFile_ = createChunk(cameraDirectory_, ++chunkNumber_);
            chunkOffset_ = 0;
        }

        // Spec §7.2. Format codes: Mono8=0, Mono12=1. Flags bit 1 is laser on.
        std::array<std::uint8_t, 64> record{};
        auto* field = record.data();
        putLittleEndian(field, frame.frameId);
        putLittleEndian(field, frame.devTimestampTicks);
        putLittleEndian(field, static_cast<std::uint64_t>(frame.hostMonoNs));
        putLittleEndian(field, chunkNumber_);
        putLittleEndian(field, chunkOffset_);
        putLittleEndian(field, static_cast<std::uint32_t>(bytes));
        putLittleEndian(field, config_.width);
        putLittleEndian(field, config_.height);
        putLittleEndian(field, static_cast<std::uint16_t>(config_.pixelFormat == PixelFormat::Mono8 ? 0 : 1));
        putLittleEndian(field, static_cast<std::uint16_t>(laserOn_ ? 2 : 0));
        putLittleEndian(field, exposureNs_);

        append(pixelFile_, frame.pixels.data(), frame.pixels.size(), "Writing frame pixels");
        try
        {
            append(indexFile_, record.data(), record.size(), "Writing frame index");
        }
        catch (...)
        {
            if (::ftruncate(pixelFile_, static_cast<off_t>(chunkOffset_)) < 0)
                throw std::system_error(errno, std::generic_category(), "Rolling back unindexed pixels");
            throw;
        }
        chunkOffset_ += bytes;
    }
    catch (...)
    {
        closeFile(pixelFile_);
        closeFile(indexFile_);
        throw;
    }
}

void SsdRecorder::finish()
{
    const int pixelError = closeFile(pixelFile_);
    const int indexError = closeFile(indexFile_);
    if (pixelError || indexError)
        throw std::system_error(pixelError ? pixelError : indexError, std::generic_category(),
                                "Closing recording files");
}
