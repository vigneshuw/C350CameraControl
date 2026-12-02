//
// Created by Vignesh Selvaraj on 11/29/26.
//

#include "Configurator.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace
{
const char* pixelFormatName(PixelFormat format)
{
    switch (format)
    {
        case PixelFormat::Mono8: return "Mono8";
        case PixelFormat::Mono12: return "Mono12";
    }
    throw std::invalid_argument("Unsupported pixel format");
}

void requirePositive(const char* name, double value)
{
    if (!std::isfinite(value) || value <= 0)
        throw std::invalid_argument(std::string(name) + " must be finite and positive");
}

std::uint16_t resolveSize(const char* name, std::uint16_t size, std::uint16_t offset,
                          std::int64_t maximum)
{
    const std::int64_t resolved = size == 0 ? maximum : size;
    if (resolved <= 0 || resolved > std::numeric_limits<std::uint16_t>::max() ||
        resolved + offset > maximum)
    {
        std::ostringstream message;
        message << name << " " << resolved << " at offset " << offset
                << " exceeds the available dimension " << maximum;
        throw std::invalid_argument(message.str());
    }
    return static_cast<std::uint16_t>(resolved);
}

void setInteger(BGAPI2::Node* node, std::int64_t value)
{
    const auto minimum = node->GetIntMin();
    const auto maximum = node->GetIntMax();
    const auto increment = node->HasInc() ? node->GetIntInc() : 1;
    if (value < minimum || value > maximum ||
        (increment > 1 && (value - minimum) % increment != 0))
    {
        std::ostringstream message;
        message << node->GetName().get() << " requested " << value << ", allowed "
                << minimum << " to " << maximum << " in steps of " << increment;
        throw std::invalid_argument(message.str());
    }
    if (node->GetInt() != value)
        node->SetInt(value);
}

void setFloat(BGAPI2::Node* node, double value)
{
    const auto minimum = node->GetDoubleMin();
    const auto maximum = node->GetDoubleMax();
    if (value < minimum || value > maximum)
    {
        std::ostringstream message;
        message << node->GetName().get() << " requested " << value << ", allowed "
                << minimum << " to " << maximum;
        throw std::invalid_argument(message.str());
    }
    node->SetDouble(value);
}

template <typename T>
void requireMatch(const char* name, const T& requested, const T& actual)
{
    if (actual != requested)
    {
        std::ostringstream message;
        message << name << " requested " << requested << ", read back " << actual;
        throw std::runtime_error(message.str());
    }
}

std::uint16_t readInteger(BGAPI2::Node* node, std::uint16_t requested)
{
    const std::int64_t actual = node->GetInt();
    requireMatch(node->GetName().get(), static_cast<std::int64_t>(requested), actual);
    return static_cast<std::uint16_t>(actual);
}

double readFloat(BGAPI2::Node* node, double requested)
{
    const double actual = node->GetDouble();
    const double tolerance = node->HasInc() ? node->GetDoubleInc() / 2.0 : 0.01;
    if (!std::isfinite(actual) || std::abs(actual - requested) > tolerance)
    {
        std::ostringstream message;
        message << node->GetName().get() << " requested " << requested << ", read back "
                << actual << " (tolerance " << tolerance << ")";
        throw std::runtime_error(message.str());
    }
    return actual;
}
}


/*
 * Configuration - Methods
 */

Configurator::Configurator() = default;

Configurator::~Configurator() = default;


AppliedCameraConfig Configurator::apply(c350::DeviceSession& session, const CameraConfig& requested)
{
    requirePositive("Gain", requested.gainMultiplier);
    requirePositive("ExposureTime", requested.exposureUs);
    requirePositive("AcquisitionFrameRate", requested.frameRate);
    const std::string format = pixelFormatName(requested.pixelFormat);
    auto* device = session.getDevice();

    try
    {
        const auto width = resolveSize("Width", requested.width, requested.offsetX,
                                       N(device, "WidthMax")->GetInt());
        const auto height = resolveSize("Height", requested.height, requested.offsetY,
                                        N(device, "HeightMax")->GetInt());

        // Recover from an earlier acquisition. An already idle camera may reject these commands.
        try { N(device, "AcquisitionAbort")->Execute(); } catch (BGAPI2::Exceptions::IException&) {}
        try { N(device, "AcquisitionStop")->Execute(); } catch (BGAPI2::Exceptions::IException&) {}
        auto* trigger = N(device, "TriggerMode");
        auto* pixelFormat = N(device, "PixelFormat");
        trigger->SetString("Off");
        pixelFormat->SetString(format.c_str());

        auto* widthNode = N(device, "Width");
        auto* heightNode = N(device, "Height");
        auto* offsetX = N(device, "OffsetX");
        auto* offsetY = N(device, "OffsetY");
        setInteger(offsetX, offsetX->GetIntMin());
        setInteger(offsetY, offsetY->GetIntMin());
        setInteger(widthNode, width);
        setInteger(heightNode, height);
        setInteger(offsetX, requested.offsetX);
        setInteger(offsetY, requested.offsetY);

        auto* shortExposure = N(device, "ShortExposureTimeEnable");
        if (!shortExposure->GetBool())
            shortExposure->SetBool(true);
        auto* exposure = N(device, "ExposureTime");
        setFloat(exposure, requested.exposureUs);

        auto* rateEnabled = N(device, "AcquisitionFrameRateEnable");
        rateEnabled->SetBool(true);
        auto* frameRate = N(device, "AcquisitionFrameRate");
        setFloat(frameRate, requested.frameRate);

        const double appliedGain = analogGainUpdate(session, requested.gainMultiplier);

        requireMatch("TriggerMode", std::string("Off"), std::string(trigger->GetString().get()));
        requireMatch("ShortExposureTimeEnable", true, static_cast<bool>(shortExposure->GetBool()));
        requireMatch("AcquisitionFrameRateEnable", true, static_cast<bool>(rateEnabled->GetBool()));
        const std::string actualFormat = pixelFormat->GetString().get();
        requireMatch("PixelFormat", format, actualFormat);

        AppliedCameraConfig applied{};
        applied.pixelFormat = actualFormat == "Mono8" ? PixelFormat::Mono8 : PixelFormat::Mono12;
        applied.offsetX = readInteger(offsetX, requested.offsetX);
        applied.offsetY = readInteger(offsetY, requested.offsetY);
        applied.width = readInteger(widthNode, width);
        applied.height = readInteger(heightNode, height);
        applied.exposureTime = readFloat(exposure, requested.exposureUs);
        applied.actualFrameRate = readFloat(frameRate, requested.frameRate);
        applied.gainMultiplier = appliedGain;
        return applied;
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        throw std::runtime_error(std::string("BGAPI2 ") + error.GetFunctionName().get() +
                                 ": " + error.GetErrorDescription().get());
    }
}

double Configurator::analogGainUpdate(c350::DeviceSession& session, double newGainMultiplier)
{
    requirePositive("Gain", newGainMultiplier);
    auto* device = session.getDevice();
    try
    {
        auto setMode = [device](const char* name, const char* value) {
            auto* node = N(device, name);
            if (std::string(node->GetString().get()) != value)
                node->SetString(value);
            requireMatch(name, std::string(value), std::string(node->GetString().get()));
        };
        setMode("GainSelector", "All");
        setMode("GainAuto", "Off");

        auto* gain = N(device, "Gain");
        setFloat(gain, newGainMultiplier);
        return readFloat(gain, newGainMultiplier);
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        throw std::runtime_error(std::string("BGAPI2 ") + error.GetFunctionName().get() +
                                 ": " + error.GetErrorDescription().get());
    }
}


/*
 * Laser Control - Methods
 */

LaserControl::LaserControl() = default;
LaserControl::~LaserControl() = default;

void LaserControl::laserEnable(c350::DeviceSession& session)
{
    auto* device = session.getDevice();
    try
    {
        laserDisable(session);
        auto* source = N(device, "LineSource");
        source->SetString("ExposureActive");
        requireMatch("Line2 LineSource", std::string("ExposureActive"),
                     std::string(source->GetString().get()));
    }
    catch (...)
    {
        // A failed SDK write may already have reached the camera.
        try { laserDisable(session); } catch (...) { /* Preserve the original error. */ }
        throw;
    }
}

void LaserControl::laserDisable(c350::DeviceSession& session)
{
    auto* device = session.getDevice();
    auto* selector = N(device, "LineSelector");
    selector->SetString("Line2");
    requireMatch("LineSelector", std::string("Line2"), std::string(selector->GetString().get()));

    auto* mode = N(device, "LineMode");
    if (std::string(mode->GetString().get()) != "Output")
        mode->SetString("Output");
    requireMatch("Line2 LineMode", std::string("Output"), std::string(mode->GetString().get()));

    // With inversion enabled, the Off source holds the idle output high.
    auto* inverter = N(device, "LineInverter");
    if (!inverter->GetBool())
        inverter->SetBool(true);
    requireMatch("Line2 LineInverter", true, static_cast<bool>(inverter->GetBool()));

    auto* source = N(device, "LineSource");
    source->SetString("Off");
    requireMatch("Line2 LineSource", std::string("Off"), std::string(source->GetString().get()));
}
