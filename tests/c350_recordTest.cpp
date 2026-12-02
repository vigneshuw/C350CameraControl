#include "GrabEngine.hpp"
#include "SsdRecorder.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <poll.h>
#include <string_view>
#include <system_error>
#include <unistd.h>

namespace
{
using namespace std::chrono_literals;
volatile std::sig_atomic_t interrupted = 0;

void requestStop(int)
{
    interrupted = 1;
}

enum class Input { Waiting, Enter, Closed };

// Use the same unbuffered input for both prompts, including in the CLion console.
Input readInput(int waitMs)
{
    pollfd input{STDIN_FILENO, POLLIN, 0};
    const int ready = ::poll(&input, 1, waitMs);
    if (ready < 0 && errno != EINTR)
        throw std::system_error(errno, std::generic_category(), "Polling terminal");
    if (ready <= 0)
        return Input::Waiting;

    char key;
    const auto count = ::read(STDIN_FILENO, &key, 1);
    if (count < 0 && errno != EINTR)
        throw std::system_error(errno, std::generic_category(), "Reading terminal");
    if (count == 0)
        return Input::Closed;
    return count == 1 && key == '\n' ? Input::Enter : Input::Waiting;
}

int record(const std::filesystem::path& directory, bool laserOn)
{
    struct sigaction action{};
    action.sa_handler = requestStop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, nullptr) < 0 || sigaction(SIGTERM, &action, nullptr) < 0)
        throw std::system_error(errno, std::generic_category(), "Installing stop handler");

    std::cout << "Output: " << directory << "\nPress Enter to start recording with the laser "
              << (laserOn ? "ON" : "OFF") << ".\n" << std::flush;
    Input input = Input::Waiting;
    while (!interrupted && input == Input::Waiting)
        input = readInput(100);
    if (interrupted || input == Input::Closed)
    {
        std::cout << "Cancelled before recording.\n";
        return EXIT_SUCCESS;
    }

    // On a write or grab failure the camera unwinds first and disables illumination.
    SsdRecorder recorder;
    SoftwareTriggeredAcquisition camera;
    camera.initializeDevice();
    const auto config = camera.configureDevice(CameraConfig{});
    recorder.open(directory, config, laserOn);
    if (interrupted || readInput(0) != Input::Waiting)
    {
        recorder.finish();
        std::cout << "Stopped during setup. Saved 0 frames.\n";
        return EXIT_SUCCESS;
    }

    camera.startAcquisition(laserOn);
    std::cout << (laserOn ? "CLASS 3R LASER ACTIVE. " : "Laser off. ")
              << "Recording. Press Enter to stop.\n" << std::flush;

    const auto deadline = std::chrono::steady_clock::now() + 5min;
    Frame frame;
    std::uint64_t saved = 0, incomplete = 0, timeouts = 0;
    while (!interrupted && readInput(0) == Input::Waiting &&
           std::chrono::steady_clock::now() < deadline)
    {
        switch (camera.grabOneFrame(frame, 100ms))
        {
        case GrabStatus::COMPLETE:
            recorder.writeFrame(frame);
            ++saved;
            break;
        case GrabStatus::INCOMPLETE:
            ++incomplete;
            break;
        case GrabStatus::TIMEOUT:
            ++timeouts;
            break;
        }
    }

    camera.stopAcquisition();
    recorder.finish();
    std::cout << "Stopped. Saved " << saved << " frames to " << directory / "camera"
              << " (" << incomplete << " incomplete, " << timeouts << " grab timeouts).\n";
    return saved > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
}

int main(int argc, char* argv[])
{
    const bool laserOn = argc == 3 && std::string_view(argv[1]) == "--allow-laser";
    if ((!laserOn && argc != 2) || std::string_view(argv[argc - 1]).empty() ||
        argv[argc - 1][0] == '-')
    {
        std::cerr << "Usage: c350_recordTest [--allow-laser] RUN_DIRECTORY\n";
        return EXIT_FAILURE;
    }
    try
    {
        return record(std::filesystem::absolute(argv[argc - 1]), laserOn);
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        std::cerr << error.GetFunctionName().get() << ": " << error.GetErrorDescription().get() << '\n';
    }
    catch (const std::exception& error)
    {
        std::cerr << "Recording failed: " << error.what() << '\n';
    }
    return EXIT_FAILURE;
}
