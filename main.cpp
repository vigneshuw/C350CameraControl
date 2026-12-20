// main.cpp: C350 capture with the integrated laser, 200 fps, Mono8.
//
// Confirmed laser behaviour (on-camera tests, 2026-11-25):
//   The laser emits one short pulse on each FALLING edge (logic 1 -> 0) of Line2.
//   Line level does not matter. LineSource=ExposureActive with LineInverter=true
//   puts that falling edge exactly at exposure start, so one pulse lands in every frame.
//   A 3 us exposure captures 100 % of the pulse (2 us captures ~89 %).
//
// The camera cannot boot with these settings (UserSetDefault = Default only),
// so they are applied on every open.
//
// Usage: C350Camera_PulsedAcquire [exposure_us=3] [seconds=2] [fps=200]
// Writes laser_frame.pgm (last complete frame) to the working directory.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include "bgapi2_genicam/bgapi2_genicam.hpp"

static BGAPI2::Device* g_dev = nullptr;
static BGAPI2::Node* N(const char* name) { return g_dev->GetRemoteNode(name); }

static void configureLaser(double exposureUs) {
    // Stop any acquisition left running by an aborted run; otherwise ShortExposureTimeEnable is locked.
    try { N("AcquisitionAbort")->Execute(); } catch (...) {}
    try { N("AcquisitionStop")->Execute(); } catch (...) {}

    N("TriggerMode")->SetString("Off");
    N("PixelFormat")->SetString("Mono8");

    // Short-exposure mode must be enabled before setting a µs-range exposure.
    if (!N("ShortExposureTimeEnable")->GetBool()) N("ShortExposureTimeEnable")->SetBool(true);
    N("ExposureTime")->SetDouble(exposureUs);

    // Laser trigger: Line2, falling edge at exposure start.
    N("LineSelector")->SetString("Line2");
    N("LineMode")->SetString("Output");
    N("LineInverter")->SetBool(true);              // set inverter first: Off + inverted = logic 1, no edge
    N("LineSource")->SetString("ExposureActive");  // idle 1 -> 0 at exposure start (laser fires)
}

static void laserOff() {
    // Off with the inverter still set holds logic 1, so no falling edge (no stray pulse).
    try {
        N("LineSelector")->SetString("Line2");
        N("LineSource")->SetString("Off");
    } catch (...) {}
}

static void savePGM(const std::string& path, const uint8_t* p, uint64_t w, uint64_t h) {
    std::ofstream f(path, std::ios::binary);
    f << "P5\n" << w << " " << h << "\n255\n";
    f.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(w * h));
}

int main(int argc, char** argv) {
    const double exposureUs = argc > 1 ? std::atof(argv[1]) : 3.0;
    const double seconds    = argc > 2 ? std::atof(argv[2]) : 2.0;
    const double fps        = argc > 3 ? std::atof(argv[3]) : 200.0;

    BGAPI2::SystemList* systems = BGAPI2::SystemList::GetInstance();
    try {
        systems->Refresh();
        for (auto s = systems->begin(); s != systems->end() && !g_dev; s++) {
            BGAPI2::System* sys = *s;
            if (std::string(sys->GetTLType().get()) != "U3V") continue;
            sys->Open();
            BGAPI2::InterfaceList* ifaces = sys->GetInterfaces();
            ifaces->Refresh(100);
            for (auto i = ifaces->begin(); i != ifaces->end() && !g_dev; i++) {
                BGAPI2::Interface* itf = *i;
                itf->Open();
                BGAPI2::DeviceList* devs = itf->GetDevices();
                devs->Refresh(100);
                if (devs->size() > 0) { g_dev = *(devs->begin()); g_dev->Open(); }
            }
        }
        if (!g_dev) { std::cout << "No camera found\n"; BGAPI2::SystemList::ReleaseInstance(); return 1; }
        std::cout << "Camera: " << g_dev->GetModel() << "  SN " << g_dev->GetSerialNumber() << "\n";

        configureLaser(exposureUs);
        N("AcquisitionFrameRateEnable")->SetBool(true);
        N("AcquisitionFrameRate")->SetDouble(fps);
        std::cout << "Exposure " << N("ExposureTime")->GetDouble() << " us, "
                  << N("AcquisitionFrameRate")->GetDouble() << " fps, laser on Line2 (falling edge)\n"
                  << "*** Class 3R laser active: beam on target, nobody in the beam path ***\n";

        BGAPI2::DataStreamList* streams = g_dev->GetDataStreams();
        streams->Refresh();
        BGAPI2::DataStream* ds = (*streams)[0];
        ds->Open();
        BGAPI2::BufferList* bufs = ds->GetBufferList();
        for (int i = 0; i < 32; i++) { auto* b = new BGAPI2::Buffer(); bufs->Add(b); b->QueueBuffer(); }

        ds->StartAcquisitionContinuous();
        N("AcquisitionStart")->Execute();

        int ok = 0, bad = 0, timeouts = 0;
        double sumMean = 0;
        std::vector<uint8_t> last;
        uint64_t W = 0, H = 0;
        auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - t0 < std::chrono::duration<double>(seconds)) {
            BGAPI2::Buffer* f = ds->GetFilledBuffer(1000);
            if (!f) { timeouts++; continue; }
            if (f->GetIsIncomplete()) { bad++; f->QueueBuffer(); continue; }
            ok++;
            const uint8_t* p = static_cast<const uint8_t*>(f->GetMemPtr()) + f->GetImageOffset();
            W = f->GetWidth(); H = f->GetHeight();
            const uint64_t n = W * H;
            double s = 0; for (uint64_t k = 0; k < n; k += 97) s += p[k];   // cheap per-frame mean
            sumMean += s / (n / 97.0);
            last.assign(p, p + n);                                         // keep last good frame
            f->QueueBuffer();
        }
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

        N("AcquisitionStop")->Execute();
        ds->StopAcquisition();
        laserOff();
        bufs->DiscardAllBuffers();
        while (bufs->size() > 0) { auto* b = *(bufs->begin()); bufs->RevokeBuffer(b); delete b; }
        ds->Close();

        std::cout << "Frames OK: " << ok << "  incomplete: " << bad << "  timeouts: " << timeouts
                  << "  ->  " << ok / secs << " fps\n";
        if (!last.empty()) {
            std::array<uint64_t, 256> hist{};
            for (uint8_t v : last) hist[v]++;
            uint64_t acc = 0; int p99 = 0;
            for (int v = 0; v < 256; v++) { acc += hist[v]; if (acc >= 0.99 * last.size()) { p99 = v; break; } }
            int mx = 255; while (mx > 0 && hist[mx] == 0) mx--;
            std::cout << "Mean (all frames): " << sumMean / ok << " DN   Last frame: p99 " << p99
                      << " DN, max " << mx << " DN, saturated px " << hist[255] << "\n";
            savePGM("laser_frame.pgm", last.data(), W, H);
            std::cout << "Saved laser_frame.pgm (" << W << "x" << H << ")\n";
        }
        g_dev->Close();
    } catch (BGAPI2::Exceptions::IException& e) {
        std::cout << "GAPI error: " << e.GetFunctionName() << " - " << e.GetErrorDescription() << "\n";
        if (g_dev) laserOff();
    }
    BGAPI2::SystemList::ReleaseInstance();
    return 0;
}
