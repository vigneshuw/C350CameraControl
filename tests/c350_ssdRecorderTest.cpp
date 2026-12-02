#include "SsdRecorder.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace
{
void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

Bytes readFile(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    check(file.is_open(), "Missing recording file");
    return Bytes(std::istreambuf_iterator<char>(file), {});
}

// Decode by field offset independently of the writer.
std::uint64_t readField(const Bytes& data, std::size_t offset, std::size_t size)
{
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i)
        value |= std::uint64_t{data.at(offset + i)} << (8 * i);
    return value;
}

void testRecording(const fs::path& run, PixelFormat format)
{
    const bool mono12 = format == PixelFormat::Mono12;
    const std::size_t size = mono12 ? 8 : 4;
    SsdRecorder writer(2 * size);
    const AppliedCameraConfig config{3.125, 30, format, 0, 0, 2, 2, 2.5};
    writer.open(run, config, mono12);

    Frame frame;
    frame.width = frame.height = 2;
    frame.pixelFormat = format;
    try
    {
        writer.writeFrame(frame); // Missing payload.
        throw std::runtime_error("Accepted an empty payload");
    }
    catch (const std::invalid_argument&) {}

    Bytes expected;
    for (unsigned i = 0; i < 3; ++i)
    {
        frame.frameId = 0x123456789ULL + i;
        frame.devTimestampTicks = 0x234567891ULL + 100 * i;
        frame.hostMonoNs = 0x345678912LL + 200 * i;
        frame.pixels.resize(size);
        for (std::size_t j = 0; j < size; ++j)
            frame.pixels[j] = static_cast<std::uint8_t>(1 + i * size + j);
        expected.insert(expected.end(), frame.pixels.begin(), frame.pixels.end());
        writer.writeFrame(frame);
    }
    writer.finish();
    writer.finish();

    bool rejected = false;
    try
    {
        writer.open(run, config, mono12);
    }
    catch (const std::runtime_error&)
    {
        // An existing camera directory belongs to the first recording.
        rejected = true;
    }
    check(rejected, "Reopened an existing recording");

    const fs::path camera = run / "camera";
    const auto index = readFile(camera / "index.bin");
    check(index.size() == 192, "Wrong index length");
    const auto first = readFile(camera / "frames_000.bin");
    const auto second = readFile(camera / "frames_001.bin");
    check(first.size() == 2 * size && second.size() == size, "Wrong chunk lengths");
    for (unsigned i = 0; i < 3; ++i)
    {
        const auto base = i * 64;
        const auto chunk = readField(index, base + 24, 4);
        const auto offset = readField(index, base + 28, 8);
        check(chunk == i / 2 && offset == (i % 2) * size, "Wrong frame location");
        const auto& pixels = chunk == 0 ? first : second;
        check(std::equal(expected.begin() + i * size, expected.begin() + (i + 1) * size,
                         pixels.begin() + offset), "Frame pixels differ");
        check(readField(index, base, 8) == 0x123456789ULL + i &&
              readField(index, base + 8, 8) == 0x234567891ULL + 100 * i &&
              readField(index, base + 16, 8) == 0x345678912ULL + 200 * i, "Wrong frame metadata");
        check(readField(index, base + 36, 4) == size && readField(index, base + 40, 2) == 2 &&
              readField(index, base + 42, 2) == 2 && readField(index, base + 44, 2) == mono12 &&
              readField(index, base + 46, 2) == (mono12 ? 2 : 0) &&
              readField(index, base + 48, 4) == 3125, "Wrong format, flags or exposure");
        check(std::all_of(index.begin() + base + 52, index.begin() + base + 64,
                          [](auto byte) { return byte == 0; }), "Reserved bytes differ");
    }
    const auto jsonBytes = readFile(camera / "config.json");
    const std::string json(jsonBytes.begin(), jsonBytes.end());
    check(json.find("\"gain_multiplier\": 2.5") != std::string::npos, "Wrong applied gain in config.json");
}
}

int main()
{
    std::string pattern = (fs::temp_directory_path() / "c350-recorder-XXXXXX").string();
    if (!::mkdtemp(pattern.data()))
        return EXIT_FAILURE;
    try
    {
        testRecording(fs::path(pattern) / "mono8", PixelFormat::Mono8);
        testRecording(fs::path(pattern) / "mono12", PixelFormat::Mono12);
        fs::remove_all(pattern);
        std::cout << "PASS: Mono8 and Mono12 index and pixel readback across chunk rollover\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << " (files in " << pattern << ")\n";
        return EXIT_FAILURE;
    }
}
