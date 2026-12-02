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
    Configurator();
    ~Configurator() noexcept;

    AppliedCameraConfig apply(c350::DeviceSession& session, const CameraConfig& requestedConfig);
    // Set a linear multiplier (1.0 = unity) and return the camera readback.
    static double analogGainUpdate(c350::DeviceSession& session, double newGainMultiplier);

private:
    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }

};


class LaserControl
{
public:
    LaserControl();
    ~LaserControl() noexcept;

    static void laserDisable(c350::DeviceSession& session);
    static void laserEnable(c350::DeviceSession& session);

private:
    static BGAPI2::Node* N(BGAPI2::Device* device, const char* name) { return device->GetRemoteNode(name); }

};


#endif //_CONFIGURATOR_H_
