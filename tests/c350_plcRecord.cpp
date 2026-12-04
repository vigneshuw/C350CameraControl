#include "FrameQueue.hpp"
#include "SsdRecorder.hpp"

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace
{
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int) { interrupted = 1; }

void saveCycles(FrameQueue& queue, const fs::path& root, const AppliedCameraConfig& config, bool laser)
{
    FrameQueue::Item item;
    SsdRecorder recorder;
    std::uint64_t active = 0, saved = 0, incomplete = 0;
    std::ofstream events;
    events.exceptions(std::ios::failbit | std::ios::badbit);
    auto logEdge = [&](const char* kind, std::optional<std::uint64_t> ticks) {
        events << "{\"event\":\"" << kind << "\",\"device_ticks\":";
        if (ticks) events << *ticks;
        else events << "null";
        events << "}\n";
    };
    while (queue.waitPop(item))
    {
        const auto& gate = item.gate;
        if (gate.status == GateStatus::CycleStarted)
        {
            if (active || !gate.cycle) throw std::logic_error("Unexpected cycle start");
            std::ostringstream name;
            name << "cycle-" << std::setw(4) << std::setfill('0') << gate.cycle;
            const auto dir = root / name.str();
            recorder.open(dir, config, laser);
            events.open(dir / "camera/events.jsonl");
            logEdge(gate.edgeTicks ? "rising" : "high_at_arm", gate.edgeTicks);
            active = gate.cycle;
            saved = incomplete = 0;
            std::cout << "Recording " << dir << std::endl;
        }
        else
        {
            if (!active || active != gate.cycle)
                throw std::logic_error("Cycle boundary out of order");
            switch (gate.status)
            {
            case GateStatus::FrameReady:
                recorder.writeFrame(item.frame);
                ++saved;
                break;
            case GateStatus::Incomplete:
                ++incomplete;
                break;
            case GateStatus::CycleEnded:
                recorder.finish();
                logEdge("falling", gate.edgeTicks);
                events.close();
                std::cout << "Closed cycle " << active << ": " << saved << " saved, "
                          << incomplete << " incomplete" << std::endl;
                active = 0;
                break;
            default:
                throw std::logic_error("Unexpected queued gate status");
            }
        }
    }
    if (active)
    {
        recorder.finish();
        logEdge("disarmed", {});
        events.close();
    }
}

void record(const fs::path& root, bool laser)
{
    HardwareTriggeredAcquisition camera;
    camera.initializeDevice();
    const auto config = camera.configureDevice({});
    fs::create_directories(root.parent_path());
    if (!fs::create_directory(root))
        throw std::runtime_error("Choose a new run directory");
    FrameQueue queue(512);
    auto writer = std::async(std::launch::async, [&] { saveCycles(queue, root, config, laser); });
    std::exception_ptr error;
    try
    {
        if (!interrupted)
        {
            camera.arm(laser);
            std::cout << "Armed on Line0. "
                      << (laser ? "Class 3R laser enabled during acquisition." : "Laser off.")
                      << " Ctrl+C disarms." << std::endl;
        }
        FrameQueue::Item item;
        while (!interrupted && writer.wait_for(0ms) != std::future_status::ready)
        {
            item.gate = camera.next(item.frame, 20ms);
            if (item.gate.status != GateStatus::Timeout &&
                queue.tryPush(item) != FrameQueue::PushResult::Queued)
                throw std::runtime_error("PLC writer queue overflow");
        }
    }
    catch (...) { error = std::current_exception(); }
    try { camera.stopAcquisition(); }
    catch (...) { if (!error) error = std::current_exception(); }
    queue.close();
    writer.get();
    if (error) std::rethrow_exception(error);
}
}

int main(int argc, char** argv)
{
    const bool laser = argc == 3 && std::string_view(argv[1]) == "--allow-laser";
    if ((!laser && argc != 2) || !argv[argc-1][0] || argv[argc-1][0] == '-')
    {
        std::cerr << "Usage: c350_plcRecord [--allow-laser] NEW_RUN_DIRECTORY\n";
        return EXIT_FAILURE;
    }
    try
    {
        if (std::signal(SIGINT, interrupt) == SIG_ERR || std::signal(SIGTERM, interrupt) == SIG_ERR)
            throw std::runtime_error("Cannot install stop handlers");
        record(fs::absolute(argv[argc-1]), laser);
        return EXIT_SUCCESS;
    }
    catch (BGAPI2::Exceptions::IException& e)
    {
        std::cerr << e.GetFunctionName().get() << ": " << e.GetErrorDescription().get() << '\n';
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
    return EXIT_FAILURE;
}
