#include "GrabEngine.hpp"

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>

int main(int argc, char* argv[])
{
    if (argc > 2)
    {
        std::cerr << "Usage: c350_grabEngineTest [camera-serial]\n";
        return EXIT_FAILURE;
    }

    try
    {
        SoftwareTriggeredAcquisition camera;
        camera.initializeDevice(argc == 2 ? argv[1] : "");
        const auto applied = camera.configureDevice(CameraConfig{});
        const std::size_t bytesPerPixel = applied.pixelFormat == PixelFormat::Mono8 ? 1 : 2;
        const auto expectedBytes = static_cast<std::size_t>(applied.width) * applied.height * bytesPerPixel;

        for (int cycle = 1; cycle <= 2; ++cycle)
        {
            std::cout << "Starting cycle " << cycle << " with the laser disabled\n";
            camera.startAcquisition(false);
            Frame frame;
            const auto status = camera.grabOneFrame(frame, std::chrono::seconds(2));
            camera.stopAcquisition();

            if (status == GrabStatus::TIMEOUT)
                throw std::runtime_error("Timed out waiting for a frame");
            if (status != GrabStatus::COMPLETE)
                throw std::runtime_error("Camera returned an incomplete frame");
            if (frame.width != applied.width || frame.height != applied.height ||
                frame.pixelFormat != applied.pixelFormat)
                throw std::runtime_error("Frame dimensions or pixel format differ from the applied configuration");
            if (frame.pixels.empty() || frame.pixels.size() != expectedBytes)
                throw std::runtime_error("Unexpected frame payload size");

            std::cout << "Received frame " << frame.frameId << " (" << frame.width << " x "
                      << frame.height << ", " << frame.pixels.size() << " bytes)\n";
        }
    }
    catch (BGAPI2::Exceptions::IException& error)
    {
        std::cerr << "FAIL: " << error.GetFunctionName().get() << ": "
                  << error.GetErrorDescription().get() << '\n';
        return EXIT_FAILURE;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << '\n';
        return EXIT_FAILURE;
    }

    std::cout << "PASS: two start/grab/stop cycles on one camera session\n";
    return EXIT_SUCCESS;
}
