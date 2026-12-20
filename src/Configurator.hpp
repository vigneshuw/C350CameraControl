//
// Created by aam-edge on 11/29/26.
//

#ifndef _CONFIGURATOR_H_
#define _CONFIGURATOR_H_


#include "DeviceSession.hpp"


enum class PixelFormat
{
    Mono8,
    Mono12
};

/** @brief Requested camera settings. ROI values are in pixels and a zero size requests the full sensor extent. */
struct CameraConfig
{
    double exposureUs = 3.0;
    double frameRate = 30.0;
    PixelFormat pixelFormat = PixelFormat::Mono8;
    uint16_t offsetX = 0;
    uint16_t offsetY = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    double gainMultiplier = 1.0;

};

/** @brief Applied camera settings. Exposure is in microseconds, rate is in Hz, and gain is a linear multiplier. */
struct AppliedCameraConfig
{
    double exposureTime;
    double actualFrameRate;
    PixelFormat pixelFormat;
    uint16_t offsetX;
    uint16_t offsetY;
    uint16_t width;
    uint16_t height;
    double gainMultiplier = 1.0;
};


class Configurator
{
public:
    /**
     * @brief Create a configurator for applying settings to an open session.
     */
    Configurator();

    /**
     * @brief Destroy the configurator. The caller owns the camera session.
     */
    ~Configurator() noexcept;

    /**
     * @brief Apply the requested settings and verify them against camera readback.
     *
     * @param session Caller-owned, open and idle camera session.
     * @param requestedConfig Exposure, frame rate, pixel format, ROI, and linear gain to request.
     * @return Settings read back from the device after configuration.
     * @throws std::invalid_argument If a setting is invalid or outside its supported range.
     * @throws std::logic_error If the session is closed.
     * @throws std::runtime_error If a device write or readback check fails.
     */
    AppliedCameraConfig apply(c350::DeviceSession& session, const CameraConfig& requestedConfig);

    /**
     * @brief Select manual gain for all channels, set the multiplier, and verify the readback.
     *
     * @param session Caller-owned, open and idle camera session.
     * @param newGainMultiplier Requested linear gain factor, with 1.0 representing unity gain.
     * @return Gain multiplier read back from the camera.
     * @throws std::invalid_argument If the gain is invalid or outside the camera range.
     * @throws std::logic_error If the session is closed.
     * @throws std::runtime_error If the device update or readback check fails.
     */
    static double analogGainUpdate(c350::DeviceSession& session, double newGainMultiplier);

private:
    /**
     * @brief Look up a GenICam feature in the camera’s remote node map.
     *
     * @param device Open SDK device that owns the node.
     * @param name GenICam feature name.
     * @return Borrowed pointer to the requested node.
     */
    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }

};


class LaserControl
{
public:
    /**
     * @brief Create a helper for controlling illumination through Line2.
     */
    LaserControl();

    /**
     * @brief Destroy the helper. Session and acquisition code manage the laser state.
     */
    ~LaserControl() noexcept;

    /**
     * @brief Set Line2 to its inverted idle level and verify the output configuration.
     *
     * @param session Caller-owned, open camera session whose laser output is to be disabled.
     * @throws std::logic_error If the session is closed.
     * @throws std::runtime_error If the requested output settings fail readback verification.
     * @throws BGAPI2::Exceptions::IException If the SDK rejects a Line2 operation.
     */
    static void laserDisable(c350::DeviceSession& session);

    /**
     * @brief Configure inverted ExposureActive on Line2 to trigger illumination at exposure start.
     *
     * @param session Caller-owned, open camera session whose laser output is to be enabled.
     * @throws std::logic_error If the session is closed.
     * @throws std::runtime_error If the requested output settings fail readback verification.
     * @throws BGAPI2::Exceptions::IException If the SDK rejects a Line2 operation.
     */
    static void laserEnable(c350::DeviceSession& session);

private:
    /**
     * @brief Look up a GenICam feature in the camera’s remote node map.
     *
     * @param device Open SDK device that owns the node.
     * @param name GenICam feature name.
     * @return Borrowed pointer to the requested node.
     */
    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }

};


#endif //_CONFIGURATOR_H_
