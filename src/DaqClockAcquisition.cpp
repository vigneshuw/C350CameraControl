#include "GrabEngine.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

double DaqClockConfig::frameRate() const
{
    if (!std::isfinite(sampleClockHz) || sampleClockHz <= 0 || pulsesPerFrame == 0)
        throw std::invalid_argument("DAQ clock frequency and pulses per frame must be positive");
    const double fps = sampleClockHz / pulsesPerFrame;
    if (fps <= 0)
        throw std::invalid_argument("Derived DAQ-clock frame rate is too small");
    return fps;
}

void HardwareTriggeredAcquisition::armDaqClock(const DaqClockConfig& config, bool laserOn)
{
    const double fps = config.frameRate();
    if (engine_.state_ != DeviceState::READY || armed_ || daqClockArmed_ ||
        savedSelector_ || registered_ || !daqClockRestore_.empty())
        throw std::logic_error("DAQ clock arming requires a configured, disarmed camera");

    auto* device = engine_.deviceSession.getDevice();
    const auto node = [device](const char* name) { return device->GetRemoteNode(name); };

    // Save the old value before writing because the device may apply a write
    // even when the SDK reports an error. Read back each write before continuing.
    const auto change = [this, &node](const char* name, auto value, auto read, auto write) {
        try
        {
            auto* feature = node(name);
            const auto previous = read(feature);
            if (previous == value)
                return;
            daqClockRestore_.emplace_back([feature, previous, read, write, name] {
                if (read(feature) != previous)
                    write(feature, previous);
                if (read(feature) != previous)
                    throw std::runtime_error(std::string("Could not restore ") + name);
            });
            write(feature, value);
            if (read(feature) != value)
                throw std::runtime_error(std::string("Could not verify ") + name);
        }
        catch (BGAPI2::Exceptions::IException& error)
        {
            throw std::runtime_error(std::string(name) + ": " + error.GetErrorDescription().get());
        }
    };
    const auto setEnum = [&change](const char* name, const char* value) {
        change(name, std::string(value),
               [](auto* feature) { return std::string(feature->GetString().get()); },
               [](auto* feature, const std::string& v) { feature->SetString(v.c_str()); });
    };
    const auto setBool = [&change](const char* name, bool value) {
        change(name, value, [](auto* feature) { return static_cast<bool>(feature->GetBool()); },
               [](auto* feature, bool v) { feature->SetBool(v); });
    };
    try
    {
        // Check the camera's configured rate limit and the exposure time budget.
        const double exposureUs = node("ExposureTime")->GetDouble();
        const double maxFps = std::min(node("AcquisitionFrameRate")->GetDoubleMax(), 1e6 / exposureUs);
        if (!std::isfinite(maxFps) || fps > maxFps)
            throw std::invalid_argument("Derived DAQ-clock frame rate exceeds the configured camera limit");

        auto* lineSelector = node("LineSelector");
        const std::string previousLine = lineSelector->GetString().get();
        daqClockRestore_.emplace_back([lineSelector, previousLine] {
            lineSelector->SetString(previousLine.c_str());
        });

        // Prepare while idle. LaserControl selects Line2, so configure Line0 after this.
        engine_.state_ = DeviceState::FAULT;
        engine_.prepareStream(64);
        engine_.state_ = DeviceState::RUN;

        lineSelector->SetString("Line0");
        if (std::string(lineSelector->GetString().get()) != "Line0")
            throw std::runtime_error("Could not select Line0");
        if (std::string(node("LineMode")->GetString().get()) != "Input")
            throw std::runtime_error("DAQ clock requires Line0 configured as an input");
        change("LineInverter", false, [lineSelector](auto* feature) {
                   // Laser shutdown leaves Line2 selected. Read back the Line0 inverter.
                   if (std::string(lineSelector->GetString().get()) != "Line0")
                       lineSelector->SetString("Line0");
                   if (std::string(lineSelector->GetString().get()) != "Line0")
                       throw std::runtime_error("Could not select Line0 for inverter update");
                   return static_cast<bool>(feature->GetBool());
               },
               [](auto* feature, bool value) { feature->SetBool(value); });

        // Counter1End fires on the Nth rising edge. Route it back to the counter
        // reset input so the next group of N edges can trigger another frame.
        setEnum("CounterSelector", "Counter1");
        auto* duration = node("CounterDuration");
        const auto divisor = static_cast<bo_int64>(config.pulsesPerFrame);
        if (divisor < duration->GetIntMin() || divisor > duration->GetIntMax())
            throw std::invalid_argument("Pulses per frame outside CounterDuration limits");
        change("CounterDuration", divisor, [](auto* feature) { return feature->GetInt(); },
               [](auto* feature, bo_int64 v) { feature->SetInt(v); });
        setEnum("CounterEventSource", "Line0");
        setEnum("CounterEventActivation", "RisingEdge");
        setEnum("CounterResetSource", "Counter1End");
        setEnum("CounterResetActivation", "RisingEdge");

        // Keep the camera armed for repeated FrameStart events. The DAQ clock
        // sets the cadence through Counter1End, so disable the internal rate limiter.
        setEnum("AcquisitionMode", "Continuous");
        setBool("AcquisitionFrameRateEnable", false);
        setEnum("TriggerSelector", "FrameStart");
        setEnum("TriggerMode", "Off");
        setEnum("TriggerSource", "Counter1End");
        auto* activation = node("TriggerActivation");
        if (activation->IsReadable())
            setEnum("TriggerActivation", "RisingEdge");
        setEnum("TriggerMode", "On");

        // Discard any partial count before the new DAQ run. AcquisitionStart
        // arms the configured FrameStart trigger while the clock is still stopped.
        node("CounterReset")->Execute();
        engine_.startExposures(laserOn);
        // A nonzero count catches some early clock activity. The caller must
        // wait until armDaqClock returns before starting the DAQ.
        if (node("CounterValue")->GetInt() != 0)
            throw std::runtime_error("Counter1 advanced before arming completed; stop the DAQ clock");
        daqClockArmed_ = true;
    }
    catch (...)
    {
        try { stopAcquisition(); } catch (...) {}
        try { throw; }
        catch (BGAPI2::Exceptions::IException& error)
        {
            throw std::runtime_error(std::string("DAQ clock arming: ") + error.GetFunctionName().get() +
                                     ": " + error.GetErrorDescription().get());
        }
    }
}

GrabStatus HardwareTriggeredAcquisition::grabDaqClockFrame(Frame& out, std::chrono::milliseconds timeout)
{
    if (!daqClockArmed_)
        throw std::logic_error("Call armDaqClock before retrieving clocked frames");
    if (timeout.count() < 0)
        throw std::invalid_argument("Frame timeout must be nonnegative");
    try { return engine_.grabOneFrame(out, timeout); }
    catch (...)
    {
        try { stopAcquisition(); } catch (...) {}
        throw;
    }
}
