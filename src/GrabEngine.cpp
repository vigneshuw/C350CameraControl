//
// Created by Vignesh Selvaraj on 11/30/26.
//

#include "GrabEngine.hpp"

#include <cstring>
#include <exception>
#include <memory>
#include <stdexcept>
#include <utility>


void SoftwareTriggeredAcquisition::initializeDevice(const std::string& serial)
{
    deviceSession.open(serial);
    state_ = DeviceState::ONLINE;
}

AppliedCameraConfig SoftwareTriggeredAcquisition::configureDevice(const CameraConfig& requested)
{
    if (state_ != DeviceState::ONLINE && state_ != DeviceState::READY)
        throw std::logic_error("Configuration requires an open, idle camera");

    // A failed reconfiguration can leave some device settings changed.
    state_ = DeviceState::ONLINE;
    auto applied = configurator.apply(deviceSession, requested);
    state_ = DeviceState::READY;
    return applied;
}

double SoftwareTriggeredAcquisition::analogGainUpdate(double gainMultiplier)
{
    if (state_ != DeviceState::READY)
        throw std::logic_error("Gain updates require a configured, idle camera");
    return Configurator::analogGainUpdate(deviceSession, gainMultiplier);
}

SoftwareTriggeredAcquisition::~SoftwareTriggeredAcquisition() noexcept
{
    try { stopAcquisition(); } catch (...) { /* Best effort during destruction. */ }
}

void SoftwareTriggeredAcquisition::startAcquisition(bool laserON)
{
    startAcquisition(laserON, 64);
}

void SoftwareTriggeredAcquisition::startAcquisition(bool laserON, unsigned bufferCount)
{
    if (bufferCount == 0)
        throw std::invalid_argument("Acquisition requires at least one buffer");
    if (state_ != DeviceState::READY)
        throw std::logic_error("Acquisition requires a configured camera");

    auto* device = deviceSession.getDevice();
    try
    {
        LaserControl::laserDisable(deviceSession);
        auto* streams = device->GetDataStreams();
        streams->Refresh();
        if (streams->size() == 0)
            throw std::runtime_error("Camera has no data stream");

        auto* stream = (*streams)[0];
        stream->Open();
        stream_ = stream;
        buffers_ = stream_->GetBufferList();
        for (unsigned i = 0; i < bufferCount; ++i)
        {
            auto buffer = std::make_unique<BGAPI2::Buffer>();
            buffers_->Add(buffer.get());
            // From here, cleanup must revoke this buffer before deleting it.
            auto* registered = buffer.release();
            registered->QueueBuffer();
        }

        stream_->StartAcquisitionContinuous();
        if (laserON)
            LaserControl::laserEnable(deviceSession);

        auto* start = N(device, "AcquisitionStart");
        cameraStopPending_ = true;  // A command can reach the camera before the SDK reports an error.
        start->Execute();
        state_ = DeviceState::RUN;
    }
    catch (...)
    {
        state_ = DeviceState::FAULT;
        try { stopAcquisition(); } catch (...) { /* Keep the startup error and allow cleanup retry. */ }
        throw;
    }
}

void SoftwareTriggeredAcquisition::stopAcquisition()
{
    if (state_ != DeviceState::RUN && state_ != DeviceState::FAULT)
        return;

    state_ = DeviceState::FAULT;
    std::exception_ptr firstError;
    auto attempt = [&firstError](auto action)
    {
        try { action(); }
        catch (...) { if (!firstError) firstError = std::current_exception(); }
    };

    if (cameraStopPending_)
    {
        attempt([&] {
            auto* device = deviceSession.getDevice();
            try { N(device, "AcquisitionStop")->Execute(); }
            catch (BGAPI2::Exceptions::IException&) { N(device, "AcquisitionAbort")->Execute(); }
            cameraStopPending_ = false;
        });
    }
    attempt([&] { LaserControl::laserDisable(deviceSession); });

    if (stream_)
    {
        attempt([&] {
            if (stream_->IsOpen())
            {
                if (stream_->GetIsGrabbing())
                    stream_->StopAcquisition();
                if (buffers_)
                {
                    buffers_->DiscardAllBuffers();
                    while (buffers_->size() > 0)
                    {
                        auto* buffer = *buffers_->begin();
                        buffers_->RevokeBuffer(buffer);
                        delete buffer;
                    }
                    buffers_ = nullptr;
                }
                stream_->Close();
            }
            stream_ = nullptr;
        });
    }

    if (firstError)
        std::rethrow_exception(firstError);
    state_ = DeviceState::READY;
}

namespace
{
GrabStatus copyFrame(BGAPI2::Buffer& buffer, std::int64_t hostMonoNs, Frame& frame)
{
    if (buffer.GetIsIncomplete())
        return GrabStatus::INCOMPLETE;

    // Pixel format identification
    const std::string format = buffer.GetPixelFormat().get();
    PixelFormat pixelFormat;
    if (format == "Mono8")
        pixelFormat = PixelFormat::Mono8;
    else if (format == "Mono12")
        pixelFormat = PixelFormat::Mono12;
    else
        throw std::runtime_error("Unsupported frame pixel format: " + format);

    const auto width = buffer.GetWidth();
    const auto height = buffer.GetHeight();
    const auto length = buffer.GetImageLength();
    const auto padding = buffer.GetXPadding();
    const auto* image = static_cast<const std::uint8_t*>(buffer.GetImageData());
    const unsigned bytesPerPixel = pixelFormat == PixelFormat::Mono8 ? 1 : 2;
    if (!image || !width || !height || width > length / bytesPerPixel)
        return GrabStatus::INCOMPLETE;

    const auto rowBytes = width * bytesPerPixel;
    if (height > 1 && (padding > length - rowBytes ||
                       height - 1 > (length - rowBytes) / (rowBytes + padding)))
        return GrabStatus::INCOMPLETE;

    const auto pixelBytes = height * rowBytes;  // Bounded by the verified image length.
    if (pixelBytes > frame.pixels.max_size())
        throw std::length_error("Frame exceeds available pixel storage");

    frame.pixels.resize(pixelBytes);
    if (padding == 0 || height == 1)
        std::memcpy(frame.pixels.data(), image, pixelBytes);
    else
        for (std::uint64_t row = 0; row < height; ++row)
            std::memcpy(frame.pixels.data() + row * rowBytes,
                        image + row * (rowBytes + padding), rowBytes);

    frame.width = width;
    frame.height = height;
    frame.pixelFormat = pixelFormat;
    frame.frameId = buffer.GetFrameID();
    frame.devTimestampTicks = buffer.GetTimestamp();
    frame.hostMonoNs = hostMonoNs;
    return GrabStatus::COMPLETE;
}
}

GrabStatus SoftwareTriggeredAcquisition::grabOneFrame(Frame& out, std::chrono::milliseconds timeout)
{
    if (state_ != DeviceState::RUN)
        throw std::logic_error("Frame retrieval requires a running acquisition");
    if (timeout.count() < 0)
        throw std::invalid_argument("Frame timeout must be nonnegative");

    try
    {
        auto* buffer = stream_->GetFilledBuffer(static_cast<bo_uint64>(timeout.count()));
        if (!buffer)
            return GrabStatus::TIMEOUT;

        GrabStatus status;
        try
        {
            const auto delivered = std::chrono::steady_clock::now().time_since_epoch();
            status = copyFrame(*buffer, std::chrono::duration_cast<std::chrono::nanoseconds>(delivered).count(),
                               pendingFrame_);
        }
        catch (...)
        {
            // Return the SDK buffer even when copying pixels or reading metadata fails.
            try { buffer->QueueBuffer(); } catch (...) {}
            throw;
        }

        buffer->QueueBuffer();
        if (status == GrabStatus::COMPLETE)
            std::swap(out, pendingFrame_);
        return status;
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        throw std::runtime_error(std::string("BGAPI2 ") + error.GetFunctionName().get() +
                                 ": " + error.GetErrorDescription().get());
    }
}
