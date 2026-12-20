//
// Created by Vignesh Selvaraj on 11/30/26.
//

#ifndef _GRABENGINE_H_
#define _GRABENGINE_H_

#include <chrono>
#include <cstdint>
#include <functional>
#include <vector>
#include <optional>
#include <array>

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


/** @brief Caller-owned image and timestamps. The pixels remain valid until the storage is changed or destroyed. */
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

/**
 * @brief Own a camera session and capture using the camera's internal frame clock.
 *
 * @note Call on one thread. Stop before changing the applied configuration.
 *
 * @code{.cpp}
 * SoftwareTriggeredAcquisition camera;
 * camera.initializeDevice();
 * camera.configureDevice(CameraConfig{});
 * camera.startAcquisition();
 * camera.stopAcquisition();
 * @endcode
 */
class SoftwareTriggeredAcquisition
{
public:
    /**
     * @brief Create an offline acquisition engine ready for device initialization.
     */
    SoftwareTriggeredAcquisition() = default;

    /**
     * @brief Attempt to stop acquisition and release stream resources during destruction.
     */
    ~SoftwareTriggeredAcquisition() noexcept;

    /**
     * @brief Open the camera for software-controlled acquisition.
     *
     * @param serial Camera serial number, or an empty string to use the first camera found.
     * @throws std::logic_error If the camera is already open.
     * @throws std::runtime_error If the camera cannot be opened.
     */
    void initializeDevice(const std::string& serial = {});

    /**
     * @brief Apply settings to the open, idle camera and prepare it for acquisition.
     *
     * @param requested Camera settings to apply.
     * @return Configuration read back from the camera.
     * @throws std::logic_error If the camera is closed or acquisition is active.
     * @throws std::invalid_argument If the requested settings are invalid.
     * @throws std::runtime_error If device configuration or readback fails.
     */
    AppliedCameraConfig configureDevice(const CameraConfig& requested);

    /**
     * @brief Update manual gain on the configured, idle camera.
     *
     * @param gainMultiplier Requested linear gain factor.
     * @return Gain multiplier read back from the camera.
     * @throws std::logic_error If the camera is unconfigured or acquiring.
     * @throws std::invalid_argument If the requested gain is invalid.
     * @throws std::runtime_error If gain configuration or readback fails.
     */
    double analogGainUpdate(double gainMultiplier);

    /**
     * @brief Start continuous acquisition with the default pool of 64 buffers.
     *
     * @param laserON Enable exposure-triggered illumination when true. Defaults to false.
     * @throws std::logic_error If the camera is unconfigured or acquiring.
     * @throws BGAPI2::Exceptions::IException If the SDK rejects stream setup or start.
     */
    void startAcquisition(bool laserON = false);

    /**
     * @brief Prepare the stream and start continuous acquisition on the configured camera.
     *
     * @param laserON Enable exposure-triggered illumination when true.
     * @param bufferCount Number of SDK buffers to queue. Must be positive.
     * @throws std::invalid_argument If the buffer count is zero.
     * @throws std::logic_error If the camera is unconfigured or acquiring.
     * @throws BGAPI2::Exceptions::IException If the SDK rejects stream setup or start.
     */
    void startAcquisition(bool laserON, unsigned bufferCount);

    /**
     * @brief Retrieve one frame from the running stream. Call from a single capture thread.
     *
     * @param out Receives owned pixels and timestamps only when a complete frame is returned.
     * @param timeout Maximum SDK wait in milliseconds. Zero polls immediately.
     * @return COMPLETE, INCOMPLETE, or TIMEOUT. Only COMPLETE changes out.
     * @throws std::logic_error If acquisition is stopped.
     * @throws std::invalid_argument If the timeout is negative.
     * @throws std::runtime_error If the SDK reports a frame retrieval error.
     * @throws std::length_error If the image exceeds the frame storage limit.
     */
    GrabStatus grabOneFrame(Frame& out, std::chrono::milliseconds timeout);

    /**
     * @brief Stop exposures, disable illumination, and release the stream buffers. Safe to repeat.
     */
    void stopAcquisition();


private:
    friend class HardwareTriggeredAcquisition;

    /**
     * @brief Disable illumination, open the data stream, and queue buffers before starting exposures.
     *
     * @param bufferCount Number of SDK buffers to allocate and queue.
     */
    void prepareStream(unsigned bufferCount);

    /**
     * @brief Issue the camera start command after the host stream is prepared.
     *
     * @param laserOn Enable exposure-triggered illumination before starting when true.
     */
    void startExposures(bool laserOn);

    /**
     * @brief Stop camera exposures while keeping the host stream available for draining.
     */
    void stopExposures();
    DeviceState state_ = DeviceState::OFFLINE;
    c350::DeviceSession deviceSession;
    Configurator configurator;
    BGAPI2::DataStream* stream_ = nullptr;      // Borrowed from the open device.
    BGAPI2::BufferList* buffers_ = nullptr;     // Registered buffers are revoked before stream close.
    bool cameraStopPending_ = false;            // To be used for stop acquisition
    Frame pendingFrame_;

    /**
     * @brief Look up a GenICam feature in the camera’s remote node map.
     *
     * @param device Open SDK device that owns the node.
     * @param name GenICam feature name.
     * @return Borrowed pointer to the requested node.
     */
    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }


};


struct TriggerCapabilities
{
    std::vector<std::string> selectors;
    std::vector<std::string> sources;
    std::vector<std::string> activations;
    std::vector<std::string> events;
};

enum class GateStatus { CycleStarted, FrameReady, Incomplete, CycleEnded, Timeout };

struct GateResult
{
    GateStatus status;
    std::uint64_t cycle;
    std::optional<std::uint64_t> edgeTicks;
};


struct DaqClockConfig
{
    double sampleClockHz = 10'000.0;           // One clock edge per complete V/I scan.
    std::uint32_t pulsesPerFrame = 100;       // 10 kHz divided by 100 gives 100 fps.

    /**
     * @brief Calculate the frame rate from the positive clock rate and integer divisor.
     *
     * @return Nominal camera frames per second.
     * @throws std::invalid_argument If the clock or divisor is invalid or the derived rate underflows.
     */
    double frameRate() const;
};

/**
 * @brief Own one camera session for PLC level gating or DAQ-clocked capture.
 *
 * @note Initialize, configure, arm, and capture on one thread. Disarm before changing modes.
 *
 * @code{.cpp}
 * // camera is already open and configured. Keep the DAQ clock stopped while arming.
 * camera.armDaqClock(DaqClockConfig{10000.0, 100});
 * // Start the DAQ, then retrieve frames while the run is active.
 * auto status = camera.grabDaqClockFrame(frame, std::chrono::milliseconds(20));
 * // After the DAQ stops and in-flight frames are handled, disarm the camera.
 * camera.stopAcquisition();
 * @endcode
 */
class HardwareTriggeredAcquisition
{
public:
    /**
     * @brief Open the USB3 Vision camera for PLC-gated or DAQ-clocked acquisition.
     *
     * @param serial Camera serial number, or an empty string to use the first camera found.
     * @throws std::logic_error If the camera is already open.
     * @throws std::runtime_error If the camera cannot be opened.
     */
    void initializeDevice(const std::string& serial = {});

    /**
     * @brief Read the serial number of the open camera.
     * @return Device serial number as an owned string.
     * @throws std::logic_error If the camera is closed.
     * @throws BGAPI2::Exceptions::IException If the SDK read fails.
     */
    std::string serialNumber();

    /**
     * @brief Verify that the open camera responds to a physical input status read.
     * @throws std::logic_error If the camera is closed.
     * @throws BGAPI2::Exceptions::IException If the device status read fails.
     */
    void checkConnection();

    /**
     * @brief Apply the camera settings while hardware acquisition is disarmed.
     *
     * @param requested Exposure, gain, ROI, pixel format, and initial frame rate to apply.
     * @return Configuration read back from the camera.
     * @throws std::logic_error If the camera is closed or acquisition is active.
     * @throws std::invalid_argument If the requested settings are invalid.
     * @throws std::runtime_error If device configuration or readback fails.
     */
    AppliedCameraConfig configureDevice(const CameraConfig& requested);

    /**
     * @brief Attempt to disarm acquisition and restore settings modified by the active mode.
     */
    ~HardwareTriggeredAcquisition() noexcept;

    /**
     * @brief Prepare the stream and subscribe to Line0 events. Service the gate by calling next() repeatedly.
     *
     * @param laserOn Enable exposure-triggered illumination during active cycles when true.
     * @throws std::logic_error If the camera is unconfigured, already armed, or awaiting cleanup.
     * @throws std::runtime_error If Line0 or event notification verification fails.
     * @throws BGAPI2::Exceptions::IException If the SDK rejects device or stream setup.
     */
    void arm(bool laserOn = false);

    /**
     * @brief Service PLC edges and frames from a single caller while armed.
     *
     * @param out Receives a complete frame when the result is FrameReady.
     * @param timeout Time budget for polling. Zero requests an immediate poll.
     * @return Gate status, cycle number, and device edge timestamp when available. A cycle already HIGH at arm has no rising-edge timestamp.
     * @throws std::logic_error If PLC gating is disarmed.
     * @throws std::invalid_argument If the timeout is negative.
     * @throws std::runtime_error If camera events are lost or frame retrieval fails.
     * @throws BGAPI2::Exceptions::IException If an SDK operation fails while servicing the gate.
     */
    GateResult next(Frame& out, std::chrono::milliseconds timeout);

    /**
     * @brief Configure Counter1 and arm FrameStart while the external clock is stopped.
     *
     * @param config V/I clock frequency and rising edges per frame.
     * @param laserOn Enable exposure-triggered illumination when true.
     * @throws std::logic_error If the camera is unconfigured, armed, or awaiting cleanup.
     * @throws std::invalid_argument If the clock, divisor, or derived rate is unsupported.
     * @throws std::runtime_error If trigger setup, verification, or camera start fails.
     */
    void armDaqClock(const DaqClockConfig& config, bool laserOn = false);

    /**
     * @brief Retrieve a DAQ-clocked frame from a single caller.
     *
     * @param out Receives a complete frame on success.
     * @param timeout Maximum wait for a frame. Timeout leaves acquisition armed.
     * @return COMPLETE, INCOMPLETE, or TIMEOUT. Only COMPLETE changes out.
     * @throws std::logic_error If the DAQ-clock mode is disarmed.
     * @throws std::invalid_argument If the timeout is negative.
     * @throws std::runtime_error If retrieval fails. The camera attempts to disarm before rethrowing.
     */
    GrabStatus grabDaqClockFrame(Frame& out, std::chrono::milliseconds timeout);

    /**
     * @brief Disarm acquisition and restore the camera settings modified by the active mode.
     */
    void stopAcquisition();

    /**
     * @brief Query the trigger and event choices exposed by the open camera.
     *
     * @return Available selectors and events, plus sources and activations for the selected trigger.
     */
    TriggerCapabilities triggerCapabilities();

private:
    SoftwareTriggeredAcquisition engine_;
    BGAPI2::Events::DeviceEvent event_;
    bool registered_ = false;
    std::array<std::optional<std::string>, 3> savedNotifications_{};
    std::optional<std::string> savedSelector_;
    bool armed_ = false, laserOn_ = false, initialHigh_ = false;
    bool cycleOpen_ = false, startPending_ = false;
    std::optional<std::uint64_t> fallingTicks_;
    std::uint64_t cycle_ = 0;
    std::uint64_t armTicks_ = 0;
    std::int64_t lostEvents_ = 0;
    std::chrono::steady_clock::time_point lastCheck_;
    bool levelMismatch_ = false;
    bool daqClockArmed_ = false;
    // Undo actions run in reverse order to restore settings before their selectors.
    std::vector<std::function<void()>> daqClockRestore_;

    /**
     * @brief Process pending edges, acquisition commands, and buffered frames for the armed gate.
     *
     * @param out Destination for a complete frame.
     * @param timeout Time budget for polling the device.
     * @return Next cycle boundary, frame status, or timeout.
     */
    GateResult service(Frame& out, std::chrono::milliseconds timeout);
};


#endif //_GRABENGINE_H_
