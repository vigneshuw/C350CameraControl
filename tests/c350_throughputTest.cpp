#include "queuedCapture.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <unistd.h>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace
{
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int) { interrupted = 1; }

void check(bool ok, const char* error)
{
    if (!ok)
        throw std::runtime_error(error);
}

void flushFiles(const fs::path& cameraDir)
{
    for (const auto& file : fs::directory_iterator(cameraDir))
    {
        const int fd = ::open(file.path().c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            throw std::system_error(errno, std::generic_category(), file.path().string());
        const int error = ::fsync(fd) == 0 ? 0 : errno;
        ::close(fd);
        if (error)
            throw std::system_error(error, std::generic_category(), file.path().string());
    }
}

// Decode the recorder's fixed 64-byte little-endian index independently.
using Record = std::array<unsigned char, 64>;
std::uint64_t field(const Record& record, unsigned offset, unsigned bytes)
{
    std::uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value |= std::uint64_t{record.at(offset+i)} << (8*i);
    return value;
}

struct Verification
{
    std::uint64_t frames = 0, bytes = 0, discontinuities = 0;
    double fps = 0;
};

Verification verify(const fs::path& cameraDir, bool laserOn)
{
    std::ifstream index(cameraDir / "index.bin", std::ios::binary);
    check(index.is_open(), "Missing index");
    Verification v;
    std::map<unsigned, std::uint64_t> offsets;
    std::uint64_t previous = 0, firstNs = 0, lastNs = 0;
    Record record{};
    while (index.read(reinterpret_cast<char*>(record.data()), record.size()))
    {
        const auto id = field(record, 0, 8);
        const auto ns = field(record, 16, 8);
        if (v.frames == 0)
            firstNs = ns;
        else
        {
            v.discontinuities += (id != previous + 1);
            check(ns >= lastNs, "Host timestamp went backwards");
        }
        previous = id;
        lastNs = ns;
        const auto chunk = static_cast<unsigned>(field(record, 24, 4));
        const auto size = field(record, 36, 4);
        check(field(record, 28, 8) == offsets[chunk], "Unexpected frame offset");
        check(field(record, 40, 2) == 1440 && field(record, 42, 2) == 1080 &&
              field(record, 44, 2) == 0 && size == 1440*1080, "Unexpected frame format");
        check(field(record, 46, 2) == (laserOn ? 2u : 0u), "Unexpected frame flags");
        offsets[chunk] += size;
        v.bytes += size;
        ++v.frames;
    }
    check(index.eof() && !index.bad() && index.gcount() == 0, "Unreadable or partial index");
    for (const auto& chunk : offsets)
    {
        std::ostringstream name;
        name << "frames_" << std::setw(3) << std::setfill('0') << chunk.first << ".bin";
        check(fs::file_size(cameraDir / name.str()) == chunk.second, "Chunk length disagrees with index");
    }
    if (v.frames > 1 && lastNs > firstNs)
        v.fps = (v.frames-1)*1e9/(lastNs-firstNs);
    return v;
}

// The caller has exclusively created this run, and only removes verified test data.
void removeVerifiedCameraFiles(const fs::path& dir)
{
    fs::remove_all(dir / "camera");
}

bool cameraStage(const fs::path& dir, int fps, std::chrono::seconds duration, bool laserOn,
                 std::ostream& report)
{
    SoftwareTriggeredAcquisition camera;
    camera.initializeDevice();
    CameraConfig request;
    request.frameRate = fps;
    auto config = camera.configureDevice(request);
    check(config.width == 1440 && config.height == 1080 && config.pixelFormat == PixelFormat::Mono8,
          "Throughput profile requires full-resolution Mono8");
    SsdRecorder recorder;
    recorder.open(dir, config, laserOn);
    check(!interrupted, "Interrupted before acquisition");
    std::cout << fps << " fps for " << duration.count() << " s" << std::endl;
    auto stats = queuedCapture(camera, recorder, laserOn, duration, "Timed recording.",
                               [] { return interrupted != 0; });
    flushFiles(dir / "camera");
    const double seconds = std::chrono::duration<double>(Clock::now()-stats.started).count();
    auto v = verify(dir / "camera", laserOn);
    const bool passed = !interrupted && stats.captured == stats.saved && stats.saved == v.frames &&
                        !v.discontinuities && !stats.incomplete && !stats.timeouts &&
                        !stats.queue.fullPushes && v.frames >= fps*duration.count()*0.99 &&
                        v.fps >= fps*0.99 && v.fps <= fps*1.01;
    std::ostringstream line;
    line << "{\"requested_fps\":" << fps << ",\"applied_fps\":" << config.actualFrameRate
         << ",\"target_seconds\":" << duration.count() << ",\"captured\":" << stats.captured
         << ",\"saved\":" << stats.saved << ",\"bytes\":" << v.bytes
         << ",\"observed_fps\":" << v.fps << ",\"frame_id_discontinuities\":" << v.discontinuities
         << ",\"incomplete\":" << stats.incomplete << ",\"timeouts\":" << stats.timeouts
         << ",\"overflows\":" << stats.queue.fullPushes << ",\"peak_queue\":" << stats.queue.peakOccupancy
         << ",\"disk_inclusive_MBps\":" << v.bytes/1e6/seconds
         << ",\"passed\":" << std::boolalpha << passed << "}";
    std::cout << line.str() << std::endl;
    report << line.str() << std::flush;
    if (passed)
        removeVerifiedCameraFiles(dir);
    return passed;
}

bool writerStage(const fs::path& dir, std::ostream& report)
{
    AppliedCameraConfig config{3,200,PixelFormat::Mono8,0,0,1440,1080,1};
    Frame frame;
    frame.width = config.width;
    frame.height = config.height;
    frame.pixels.resize(frame.width*frame.height);
    std::mt19937 random(123);
    for (auto& pixel : frame.pixels)
        pixel = static_cast<std::uint8_t>(random());

    SsdRecorder recorder;
    auto start = Clock::now();
    recorder.open(dir, config, false);
    for (unsigned i=0; i<8192 && !interrupted; ++i)
    {
        frame.frameId = i;
        frame.pixels.front() = static_cast<std::uint8_t>(i);
        recorder.writeFrame(frame);
    }
    recorder.finish();
    flushFiles(dir / "camera");
    const double seconds = std::chrono::duration<double>(Clock::now()-start).count();
    const auto v = verify(dir / "camera", false);
    const double speed = v.bytes/1e6/seconds;
    const bool passed = !interrupted && v.frames == 8192 && !v.discontinuities && speed >= 400;
    report << "{\"frames\":" << v.frames << ",\"MBps\":" << speed
           << ",\"passed\":" << std::boolalpha << passed << "}";
    std::cout << "Writer-only: " << speed << " MB/s including fsync" << std::endl;
    if (passed)
        removeVerifiedCameraFiles(dir);
    return passed;
}
}

int main(int argc, char** argv)
{
    const std::string_view flag = argc > 1 ? argv[1] : "";
    const bool laserOn = flag == "--allow-laser";
    const bool hasMode = laserOn || flag == "--laser-off";
    if (argc != (hasMode ? 3 : 2) || argv[argc-1][0] == '-' || !argv[argc-1][0])
    {
        std::cerr << "Usage: c350_throughputTest [--laser-off | --allow-laser] NEW_RUN_DIRECTORY\n";
        return EXIT_FAILURE;
    }
    try
    {
        const auto dir = fs::absolute(argv[argc-1]);
        fs::create_directories(dir.parent_path());
        check(fs::space(dir.parent_path()).available >= 100'000'000'000ULL,
              "Test requires 100 GB free on the selected filesystem");
        check(fs::create_directory(dir), "Use a new test directory");
        check(std::signal(SIGINT, interrupt) != SIG_ERR && std::signal(SIGTERM, interrupt) != SIG_ERR,
              "Cannot install stop handlers");
        std::ofstream report;
        report.exceptions(std::ios::badbit | std::ios::failbit);
        report.open(dir / "throughput.json");
        std::cout << "Throughput report: " << dir / "throughput.json" << std::endl;
        report << "{\"laser_on\":" << std::boolalpha << laserOn << ",\"runs\":[";
        bool passed = true;
        for (int fps : {30,100,200})
        {
            if (interrupted || !passed)
                break;
            if (fps != 30)
                report << ',';
            std::ostringstream stage;
            try
            {
                passed = cameraStage(dir / std::to_string(fps), fps, fps == 200 ? 300s : 10s,
                                     laserOn, stage);
            }
            catch (...)
            {
                report << "{\"requested_fps\":" << fps << ",\"passed\":false}],\"passed\":false}\n";
                report.close();
                throw;
            }
            report << stage.str() << std::flush;
        }
        report << "]";
        if (passed && !interrupted)
        {
            report << ",\"synthetic_writer\":";
            std::ostringstream stage;
            try
            {
                passed = writerStage(dir / "writer", stage);
            }
            catch (...)
            {
                report << "{\"passed\":false},\"passed\":false}\n";
                report.close();
                throw;
            }
            report << stage.str();
        }
        report << ",\"passed\":" << (passed && !interrupted) << "}\n";
        report.close();
        return passed && !interrupted ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    catch (BGAPI2::Exceptions::IException& e)
    {
        std::cerr << e.GetFunctionName().get() << ": " << e.GetErrorDescription().get() << '\n';
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
    }
    return EXIT_FAILURE;
}
