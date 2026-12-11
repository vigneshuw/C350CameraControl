//
// Created by Vignesh Selvaraj on 11/30/26.
//

#include "GrabEngine.hpp"

#include <algorithm>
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

    try
    {
        prepareStream(bufferCount);
        startExposures(laserON);
        state_ = DeviceState::RUN;
    }
    catch (...)
    {
        state_ = DeviceState::FAULT;
        try { stopAcquisition(); } catch (...) { /* Keep the startup error and allow cleanup retry. */ }
        throw;
    }
}

void SoftwareTriggeredAcquisition::prepareStream(unsigned bufferCount)
{
    auto* device = deviceSession.getDevice();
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
}

void SoftwareTriggeredAcquisition::startExposures(bool laserON)
{
    auto* device = deviceSession.getDevice();
    if (laserON)
        LaserControl::laserEnable(deviceSession);

    auto* start = N(device, "AcquisitionStart");
    cameraStopPending_ = true;  // A command can reach the camera before the SDK reports an error.
    start->Execute();
}

void SoftwareTriggeredAcquisition::stopExposures()
{
    if (!cameraStopPending_)
        return;
    auto* device = deviceSession.getDevice();
    try { N(device, "AcquisitionStop")->Execute(); }
    catch (BGAPI2::Exceptions::IException&) { N(device, "AcquisitionAbort")->Execute(); }
    cameraStopPending_ = false;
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

    attempt([&] { stopExposures(); });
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

void HardwareTriggeredAcquisition::initializeDevice(const std::string& serial)
{
    engine_.initializeDevice(serial);
}

std::string HardwareTriggeredAcquisition::serialNumber()
{
    return engine_.deviceSession.getDevice()->GetSerialNumber().get();
}

void HardwareTriggeredAcquisition::checkConnection()
{
    // This dynamic node reads the physical device. Transport metadata can be cached.
    static_cast<void>(engine_.deviceSession.getDevice()->GetRemoteNode("LineStatusAll")->GetInt());
}

AppliedCameraConfig HardwareTriggeredAcquisition::configureDevice(const CameraConfig& requested)
{
    if (armed_ || registered_ || savedSelector_ || !daqClockRestore_.empty())
        throw std::logic_error("Disarm before configuring the camera");
    return engine_.configureDevice(requested);
}

TriggerCapabilities HardwareTriggeredAcquisition::triggerCapabilities()
{
    auto* device = engine_.deviceSession.getDevice();
    auto availableEntries = [device](const char* name) {
        std::vector<std::string> values;
        if (!device->GetRemoteNodeList()->GetNodePresent(name))
            return values;
        auto* entries = device->GetRemoteNode(name)->GetEnumNodeList();
        for (bo_uint64 i = 0; i < entries->GetNodeCount(); ++i)
        {
            auto* entry = entries->GetNodeByIndex(i);
            if (entry->IsReadable())
                values.emplace_back(entry->GetValue().get());
        }
        return values;
    };

    try
    {
        return {availableEntries("TriggerSelector"), availableEntries("TriggerSource"),
                availableEntries("TriggerActivation"), availableEntries("EventSelector")};
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        throw std::runtime_error(std::string("BGAPI2 ") + error.GetFunctionName().get() +
                                 ": " + error.GetErrorDescription().get());
    }
}

namespace
{
constexpr std::array<const char*,3> gateEvents{"Line0RisingEdge", "Line0FallingEdge", "EventLost"};

bool isEvent(const std::string& name, const std::string& selector)
{
    return name == selector || name == "Event" + selector || name == "Event" + selector + "Data";
}
}

HardwareTriggeredAcquisition::~HardwareTriggeredAcquisition() noexcept
{
    try { stopAcquisition(); } catch (...) {}
}

void HardwareTriggeredAcquisition::arm(bool laserOn)
{
    if (armed_ || savedSelector_ || registered_ || !daqClockRestore_.empty() || engine_.state_ != DeviceState::READY)
        throw std::logic_error("Arming requires a configured, idle camera");

    auto* device = engine_.deviceSession.getDevice();
    auto node = [device](const char* name) { return device->GetRemoteNode(name); };
    try
    {
        // Mark the stream as owned before the first operation that can partially succeed.
        engine_.state_ = DeviceState::FAULT;
        engine_.prepareStream(64);
        engine_.state_ = DeviceState::RUN; // Host stream ready; device exposures still stopped.
        // A HIGH gate means positive logic on the physical opto input.
        node("LineSelector")->SetString("Line0");
        if (std::string(node("LineMode")->GetString().get()) != "Input")
            throw std::runtime_error("Line0 must be an input");
        if (node("LineInverter")->GetBool())
            node("LineInverter")->SetBool(false);
        if (node("LineInverter")->GetBool())
            throw std::runtime_error("Could not select active-high Line0 polarity");
        auto* selector = node("EventSelector");
        savedSelector_ = selector->GetString().get();
        device->RegisterDeviceEvent(BGAPI2::Events::EVENTMODE_POLLING);
        registered_ = true;
        for (std::size_t i = 0; i < gateEvents.size(); ++i)
        {
            selector->SetString(gateEvents[i]);
            auto* notification = node("EventNotification");
            savedNotifications_[i] = notification->GetString().get();
            if (*savedNotifications_[i] != "On")
                notification->SetString("On");
            if (std::string(notification->GetString().get()) != "On")
                throw std::runtime_error(std::string("Could not enable ") + gateEvents[i]);
        }
        selector->SetString(savedSelector_->c_str());
        lostEvents_ = node("LostEventCounter")->GetInt();
        node("TimestampLatch")->Execute();
        armTicks_ = node("TimestampLatchValue")->GetInt();
        initialHigh_ = (node("LineStatusAll")->GetInt() & 1) != 0;
        laserOn_ = laserOn;
        cycle_ = 0;
        levelMismatch_ = false;
        lastCheck_ = std::chrono::steady_clock::now();
        armed_ = true;
    }
    catch (...)
    {
        try { stopAcquisition(); } catch (...) {}
        throw;
    }
}

GateResult HardwareTriggeredAcquisition::next(Frame& out, std::chrono::milliseconds timeout)
{
    if (!armed_)
        throw std::logic_error("Call arm before waiting for a PLC cycle");
    if (timeout.count() < 0)
        throw std::invalid_argument("Gate timeout must be nonnegative");
    try { return service(out, timeout); }
    catch (...)
    {
        try { stopAcquisition(); } catch (...) {}
        throw;
    }
}

GateResult HardwareTriggeredAcquisition::service(Frame& out, std::chrono::milliseconds timeout)
{
    using namespace std::chrono;
    auto* device = engine_.deviceSession.getDevice();
    const auto deadline = steady_clock::now() + timeout;
    do
    {
        if (fallingTicks_)
        {
            // Stop has completed. Drain delivered buffers before releasing this stream;
            // a subsequent cycle gets a fresh buffer pool and cannot inherit these frames.
            auto status = engine_.state_ == DeviceState::RUN
                        ? engine_.grabOneFrame(out, milliseconds(2)) : GrabStatus::TIMEOUT;
            if (status != GrabStatus::TIMEOUT)
                return {status == GrabStatus::COMPLETE ? GateStatus::FrameReady : GateStatus::Incomplete, cycle_, {}};
            engine_.stopAcquisition();
            auto ticks = fallingTicks_;
            fallingTicks_.reset();
            cycleOpen_ = false;
            return {GateStatus::CycleEnded, cycle_, ticks};
        }

        // Prepare the next host stream during LOW. Exposures start separately on HIGH.
        if (engine_.state_ == DeviceState::READY)
        {
            engine_.state_ = DeviceState::FAULT;
            engine_.prepareStream(64);
            engine_.state_ = DeviceState::RUN;
        }

        const auto now = steady_clock::now();
        if (now - lastCheck_ >= milliseconds(100))
        {
            if (device->GetRemoteNode("LostEventCounter")->GetInt() != lostEvents_)
                throw std::runtime_error("Camera lost events; PLC cycle boundaries are uncertain");
            const bool high = (device->GetRemoteNode("LineStatusAll")->GetInt() & 1) != 0;
            // An event can be in flight at the instant of a level read. If no matching
            // edge is delivered across consecutive checks, disarm rather than invent a cycle.
            const bool mismatch = !initialHigh_ && high != cycleOpen_;
            if (mismatch && levelMismatch_)
                throw std::runtime_error("Line0 level disagrees with received edge events");
            levelMismatch_ = mismatch;
            lastCheck_ = now;
        }
        auto remaining = duration_cast<milliseconds>(deadline - now);
        auto slice = std::clamp(remaining, milliseconds(0), milliseconds(5));
        bool rising = initialHigh_;
        std::optional<std::uint64_t> edge;
        initialHigh_ = false;
        if (!rising && device->GetDeviceEvent(&event_, cycleOpen_ ? 0 : slice.count()))
        {
            const std::string name = event_.GetName().get();
            if (isEvent(name, "EventLost"))
                throw std::runtime_error("Camera reported EventLost during PLC acquisition");
            if (!isEvent(name, "Line0RisingEdge") && !isEvent(name, "Line0FallingEdge"))
                continue;
            edge = event_.GetTimeStamp();
            if (*edge < armTicks_)
                continue;
            levelMismatch_ = false;
            rising = isEvent(name, "Line0RisingEdge");
            if (!rising && cycleOpen_)
            {
                engine_.stopExposures();
                LaserControl::laserDisable(engine_.deviceSession);
                startPending_ = false;
                fallingTicks_ = edge;
                continue;
            }
        }
        if (rising && !cycleOpen_)
        {
            cycleOpen_ = true;
            startPending_ = true;
            return {GateStatus::CycleStarted, ++cycle_, edge};
        }
        if (cycleOpen_ && startPending_)
        {
            // Edges may have queued while the preceding cycle was draining.
            if ((device->GetRemoteNode("LineStatusAll")->GetInt() & 1) == 0)
                continue;
            engine_.startExposures(laserOn_);
            startPending_ = false;
        }
        if (cycleOpen_ && engine_.cameraStopPending_)
        {
            auto status = engine_.grabOneFrame(out, slice);
            if (status != GrabStatus::TIMEOUT)
                return {status == GrabStatus::COMPLETE ? GateStatus::FrameReady : GateStatus::Incomplete, cycle_, {}};
        }
    } while (steady_clock::now() < deadline);
    return {GateStatus::Timeout, cycle_, {}};
}

void HardwareTriggeredAcquisition::stopAcquisition()
{
    armed_ = daqClockArmed_ = false;
    initialHigh_ = cycleOpen_ = startPending_ = false;
    fallingTicks_.reset();
    std::exception_ptr failure;
    auto attempt = [&failure](auto fn) {
        try { fn(); } catch (...) { if (!failure) failure = std::current_exception(); }
    };
    attempt([&] { engine_.stopAcquisition(); });
    if (engine_.state_ == DeviceState::READY)
        attempt([&] {
            // Restore selectors after their selected features. Keep failed work available for retry.
            while (!daqClockRestore_.empty())
            {
                daqClockRestore_.back()();
                daqClockRestore_.pop_back();
            }
        });
    if (savedSelector_ || registered_)
    {
        auto* device = engine_.deviceSession.getDevice();
        for (std::size_t i = 0; i < gateEvents.size(); ++i)
        {
            if (savedNotifications_[i])
                attempt([&] {
                    device->GetRemoteNode("EventSelector")->SetString(gateEvents[i]);
                    device->GetRemoteNode("EventNotification")->SetString(savedNotifications_[i]->c_str());
                    savedNotifications_[i].reset();
                });
        }
        if (savedSelector_)
            attempt([&] {
                device->GetRemoteNode("EventSelector")->SetString(savedSelector_->c_str());
                if (std::none_of(savedNotifications_.begin(), savedNotifications_.end(),
                                 [](const auto& setting) { return setting.has_value(); }))
                    savedSelector_.reset();
            });
        if (registered_)
            attempt([&] { device->UnregisterDeviceEvent(); registered_ = false; });
    }
    if (failure)
        std::rethrow_exception(failure);
}
