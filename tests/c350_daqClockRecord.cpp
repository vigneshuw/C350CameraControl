#include "DaqClockRecording.hpp"

#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unistd.h>

using namespace std::chrono_literals;

namespace
{
volatile std::sig_atomic_t interrupted = 0;

void interrupt(int) { interrupted = 1; }

template<typename UInt>
UInt parseCount(std::string_view input)
{
    UInt count{};
    const auto end = input.data() + input.size();
    const auto result = std::from_chars(input.data(), end, count);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::invalid_argument("Expected an unsigned integer");
    return count;
}

// Poll stdin so the capture loop can keep receiving frames while it waits
// for the operator to submit the DAQ's final scan count.
std::optional<std::uint64_t> readScanCount(std::string& input)
{
    pollfd fd{STDIN_FILENO, POLLIN, 0};
    const int ready = ::poll(&fd, 1, 0);
    if (ready < 0 && errno != EINTR)
        throw std::system_error(errno, std::generic_category(), "Polling for final DAQ scan count");
    if (ready <= 0)
        return {};

    char ch;
    const auto n = ::read(STDIN_FILENO, &ch, 1);
    if (n < 0)
    {
        if (errno != EINTR)
            throw std::system_error(errno, std::generic_category(), "Reading final DAQ scan count");
        return {};
    }
    if (n == 0)
        throw std::runtime_error("Input closed before final DAQ scan count");
    if (ch == '\n')
        return parseCount<std::uint64_t>(input);
    if (input.size() >= 20 || ch < '0' || ch > '9')
        throw std::invalid_argument("Enter the final DAQ scan count as an unsigned integer");
    input.push_back(ch);
    return {};
}
}

int main(int argc, char** argv)
{
    const bool laserOn = argc > 1 && std::string_view(argv[1]) == "--allow-laser";
    const int first = laserOn ? 2 : 1;
    if (argc != first + 3)
    {
        std::cerr << "Usage: c350_daqClockRecord [--allow-laser] RUN_DIRECTORY CLOCK_HZ PULSES_PER_FRAME\n";
        return EXIT_FAILURE;
    }
    try
    {
        DaqClockConfig clock;
        const std::string rate = argv[first + 1];
        std::size_t parsed = 0;
        clock.sampleClockHz = std::stod(rate, &parsed);
        if (parsed != rate.size())
            throw std::invalid_argument("Invalid DAQ clock frequency");
        clock.pulsesPerFrame = parseCount<std::uint32_t>(argv[first + 2]);
        const double fps = clock.frameRate();
        if (std::signal(SIGINT, interrupt) == SIG_ERR || std::signal(SIGTERM, interrupt) == SIG_ERR)
            throw std::runtime_error("Could not install stop handlers");

        HardwareTriggeredAcquisition camera;
        camera.initializeDevice();
        const auto applied = camera.configureDevice({});
        if (interrupted)
            return EXIT_FAILURE;
        DaqClockRecording recording(camera, argv[first], applied, clock, laserOn);
        std::cout << "Armed on Line0 at " << fps << " fps. Start the DAQ clock.\n"
                  << "After stopping the DAQ, enter the total number of complete DAQ scans.\n"
                  << (laserOn ? "CLASS 3R LASER ENABLED ON EXPOSURE." : "Laser off.") << std::endl;

        std::string input;
        while (!interrupted)
        {
            // Use the DAQ's final count of complete multichannel scans
            // (framesLogged()). Each scan includes one reading per enabled channel.
            if (const auto scans = readScanCount(input))
            {
                const auto stats = recording.finish(*scans);
                std::cout << "Saved " << stats.savedFrames << " of " << stats.expectedFrames
                          << " expected frames. Incomplete: " << stats.incompleteFrames
                          << ". Frame-ID discontinuities: " << stats.frameIdDiscontinuities << ".\n";
                return stats.matchesDaq() ? EXIT_SUCCESS : EXIT_FAILURE;
            }
            recording.captureOne(20ms);
        }
        std::cerr << "Interrupted before DAQ scan count was supplied. Partial recording retained.\n";
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        std::cerr << error.GetFunctionName().get() << ": " << error.GetErrorDescription().get() << '\n';
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
    }
    return EXIT_FAILURE;
}
