//
// Created by Vignesh Selvaraj on 11/30/26.
//

#ifndef _GRABENGINE_H_
#define _GRABENGINE_H_

#include <chrono>
#include <cstdint>
#include <vector>

#include "DeviceSession.hpp"
#include "Configurator.hpp"


enum class DeviceState
{
    OFFLINE,
    ONLINE,     // Indicates device identified but not configured
    READY,
    RUN,
    WAITING,
    FAULT
};

enum class GrabStatus
{
    COMPLETE,
    TIMEOUT,
    INCOMPLETE,
};


struct Frame
{
    std::vector<std::uint8_t> pixels;  // Tightly packed rows in the camera's native pixel format.
    std::uint64_t width = 0;
    std::uint64_t height = 0;
    PixelFormat pixelFormat = PixelFormat::Mono8;
    std::uint64_t frameId = 0;
    std::uint64_t devTimestampTicks = 0;
    std::int64_t hostMonoNs = 0;
};

class SoftwareTriggeredAcquisition
{
public:
    SoftwareTriggeredAcquisition() = default;
    ~SoftwareTriggeredAcquisition() noexcept;

    void initializeDevice(const std::string& serial = {});
    AppliedCameraConfig configureDevice(const CameraConfig& requested);
    double analogGainUpdate(double gainMultiplier);
    void startAcquisition(bool laserON = false);
    void startAcquisition(bool laserON, unsigned bufferCount);
    // Single caller. Only COMPLETE replaces out. A zero timeout polls the stream.
    GrabStatus grabOneFrame(Frame& out, std::chrono::milliseconds timeout);
    void stopAcquisition();


private:
    DeviceState state_ = DeviceState::OFFLINE;
    c350::DeviceSession deviceSession;
    Configurator configurator;
    BGAPI2::DataStream* stream_ = nullptr;      // Borrowed from the open device.
    BGAPI2::BufferList* buffers_ = nullptr;     // Registered buffers are revoked before stream close.
    bool cameraStopPending_ = false;            // To be used for stop acquisition
    Frame pendingFrame_;

    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }


};


class HardwareTriggeredAcquisition
{

};


#endif //_GRABENGINE_H_
