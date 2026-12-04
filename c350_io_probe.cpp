// c350_io_probe.cpp
// Probe the digital I/O, timer and user-set configuration of the Cavitar C350
// (Baumer VCXU.2-15M inside) to find which output drives the integrated laser.
//
// Usage:
//   ./c350_io_probe                 read-only: print every line, timer and user set
//   ./c350_io_probe --capabilities     list trigger choices on the idle camera
//   ./c350_io_probe --test <Line> [Source] [invert 0|1] [exposure_us] [timer_us]
//       e.g. --test Line3 ExposureActive 1 3     (inverted)
//            --test Line3 Timer1Active 0 3 4     (4 us timer pulse at exposure start; camera min 4 us)
//            --test Line1 ExposureActive 0 100   (longer gate)
//   Streams ~5 s, prints mean brightness, then sets the line back to Off.
//
// SAFETY: test mode may fire a Class 3R laser. Point the camera at a matte target,
// keep everyone out of the beam path, never look into the aperture.

#include "GrabEngine.hpp"

#include <iostream>
#include <iomanip>
#include <string>
#include <chrono>
#include <thread>
#include "bgapi2_genicam/bgapi2_genicam.hpp"

static BGAPI2::Device* g_dev = nullptr;

static bool has(const char* name) {
    return g_dev->GetRemoteNodeList()->GetNodePresent(name);
}

static std::string val(const char* name) {
    try {
        if (!has(name)) return "<not present>";
        BGAPI2::Node* n = g_dev->GetRemoteNode(name);
        if (!n->IsReadable()) return "<not readable>";
        return std::string(n->GetValue().get());
    } catch (BGAPI2::Exceptions::IException& e) {
        return std::string("<err: ") + e.GetErrorDescription().get() + ">";
    }
}

static void setStr(const char* name, const std::string& v) {
    g_dev->GetRemoteNode(name)->SetString(v.c_str());
}

static void printEnumEntries(const char* name, const char* indent) {
    if (!has(name)) return;
    BGAPI2::NodeMap* entries = g_dev->GetRemoteNode(name)->GetEnumNodeList();
    std::cout << indent << name << " options:";
    for (bo_uint64 i = 0; i < entries->GetNodeCount(); i++) {
        BGAPI2::Node* e = entries->GetNodeByIndex(i);
        if (e->IsReadable()) std::cout << " " << e->GetValue();
    }
    std::cout << std::endl;
}

static void probe() {
    std::cout << "\n=== DEVICE ===\n"
              << "Model:            " << val("DeviceModelName") << "\n"
              << "Firmware:         " << val("DeviceFirmwareVersion") << "\n"
              << "UserSetDefault:   " << val("UserSetDefault") << "\n"
              << "PixelFormat:      " << val("PixelFormat") << "\n"
              << "ExposureTime:     " << val("ExposureTime") << " us\n"
              << "ShortExposureTimeEnable: " << val("ShortExposureTimeEnable") << "\n"
              << "LineStatusAll:    " << val("LineStatusAll") << "\n";

    std::cout << "\n=== DIGITAL I/O (per line) ===\n";
    if (has("LineSelector")) {
        std::string saved = val("LineSelector");
        BGAPI2::NodeMap* lines = g_dev->GetRemoteNode("LineSelector")->GetEnumNodeList();
        for (bo_uint64 i = 0; i < lines->GetNodeCount(); i++) {
            BGAPI2::Node* e = lines->GetNodeByIndex(i);
            if (!e->IsReadable()) continue;
            std::string line = e->GetValue().get();
            setStr("LineSelector", line);
            std::cout << line << ":\n"
                      << "    LineMode:     " << val("LineMode") << "\n"
                      << "    LineSource:   " << val("LineSource") << "\n"
                      << "    LineInverter: " << val("LineInverter") << "\n"
                      << "    LineStatus:   " << val("LineStatus") << "\n";
            printEnumEntries("LineMode", "    ");
            printEnumEntries("LineSource", "    ");
        }
        setStr("LineSelector", saved);
    }

    std::cout << "\n=== USER OUTPUTS ===\n";
    if (has("UserOutputSelector")) {
        std::string saved = val("UserOutputSelector");
        BGAPI2::NodeMap* outs = g_dev->GetRemoteNode("UserOutputSelector")->GetEnumNodeList();
        for (bo_uint64 i = 0; i < outs->GetNodeCount(); i++) {
            BGAPI2::Node* e = outs->GetNodeByIndex(i);
            if (!e->IsReadable()) continue;
            setStr("UserOutputSelector", e->GetValue().get());
            std::cout << e->GetValue() << ": UserOutputValue=" << val("UserOutputValue") << "\n";
        }
        setStr("UserOutputSelector", saved);
    }

    std::cout << "\n=== TIMERS ===\n";
    if (has("TimerSelector")) {
        std::string saved = val("TimerSelector");
        BGAPI2::NodeMap* timers = g_dev->GetRemoteNode("TimerSelector")->GetEnumNodeList();
        for (bo_uint64 i = 0; i < timers->GetNodeCount(); i++) {
            BGAPI2::Node* e = timers->GetNodeByIndex(i);
            if (!e->IsReadable()) continue;
            setStr("TimerSelector", e->GetValue().get());
            std::cout << e->GetValue() << ": TriggerSource=" << val("TimerTriggerSource")
                      << "  Delay=" << val("TimerDelay") << " us"
                      << "  Duration=" << val("TimerDuration") << " us"
                      << "  Activation=" << val("TimerTriggerActivation") << "\n";
        }
        setStr("TimerSelector", saved);
        printEnumEntries("TimerTriggerSource", "");
    }

    std::cout << "\n=== USER SETS ===\n";
    printEnumEntries("UserSetSelector", "");
    printEnumEntries("UserSetDefault", "");
}

static void testLine(const std::string& line, const std::string& source, bool invert, double expUs, double timerUs) {
    std::cout << "\n*** TEST MODE on " << line << " source=" << source << " invert=" << invert
              << " exposure=" << expUs << " us - Class 3R laser may fire ***\n"
              << "Starting in 5 s (Ctrl+C to abort)...\n";
    std::this_thread::sleep_for(std::chrono::seconds(5));

    // Clear a stream left running by an interrupted earlier run (it locks some features)
    try { if (has("AcquisitionAbort")) g_dev->GetRemoteNode("AcquisitionAbort")->Execute(); } catch (...) {}
    try { g_dev->GetRemoteNode("AcquisitionStop")->Execute(); } catch (...) {}

    setStr("LineSelector", line);
    std::string oldMode = val("LineMode"), oldSrc = val("LineSource");

    if (val("LineMode") != "Output") setStr("LineMode", "Output");   // Line3 is output-only
    if (source == "Timer1Active") {   // short pulse at exposure start
        setStr("TimerSelector", "Timer1");
        g_dev->GetRemoteNode("TimerDelay")->SetDouble(0.0);
        BGAPI2::Node* td = g_dev->GetRemoteNode("TimerDuration");
        double dur = timerUs < td->GetDoubleMin() ? td->GetDoubleMin() : timerUs;   // camera min is 4 us
        td->SetDouble(dur);
        std::cout << "Timer1: ExposureStart -> pulse " << dur << " us\n";
        setStr("TimerTriggerSource", "ExposureStart");
    }
    setStr("LineSource", source);
    g_dev->GetRemoteNode("LineInverter")->SetBool(invert);
    if (has("ShortExposureTimeEnable")) {
        BGAPI2::Node* se = g_dev->GetRemoteNode("ShortExposureTimeEnable");
        if (!se->GetBool()) {
            if (se->IsWriteable()) se->SetBool(true);
            else std::cout << "Warning: ShortExposureTimeEnable not writable - power-cycle the camera and retry\n";
        }
    }
    g_dev->GetRemoteNode("ExposureTime")->SetDouble(expUs);
    if (has("AcquisitionFrameRateEnable")) {
        g_dev->GetRemoteNode("AcquisitionFrameRateEnable")->SetBool(true);
        g_dev->GetRemoteNode("AcquisitionFrameRate")->SetDouble(50.0);
    }
    std::cout << "Set " << line << ": LineMode=" << val("LineMode") << " LineSource=" << val("LineSource")
              << " LineInverter=" << val("LineInverter") << " ExposureTime=" << val("ExposureTime") << " us\n";

    BGAPI2::DataStreamList* dsl = g_dev->GetDataStreams();
    dsl->Refresh();
    BGAPI2::DataStream* ds = (*dsl)[0];
    ds->Open();
    BGAPI2::BufferList* bl = ds->GetBufferList();
    for (int i = 0; i < 8; i++) { BGAPI2::Buffer* b = new BGAPI2::Buffer(); bl->Add(b); b->QueueBuffer(); }
    ds->StartAcquisitionContinuous();
    g_dev->GetRemoteNode("AcquisitionStart")->Execute();

    std::cout << "Streaming 5 s - look for pulsed red light on the TARGET (not the aperture)...\n";
    auto t0 = std::chrono::steady_clock::now();
    int frames = 0;
    double sumMean = 0;
    while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5)) {
        BGAPI2::Buffer* f = ds->GetFilledBuffer(1000);
        if (f && !f->GetIsIncomplete()) {
            // mean pixel value (Mono8) as a crude "is anything illuminated" indicator
            const unsigned char* p = static_cast<const unsigned char*>(f->GetMemPtr()) + f->GetImageOffset();
            bo_uint64 n = f->GetWidth() * f->GetHeight();
            double s = 0; for (bo_uint64 k = 0; k < n; k += 97) s += p[k];
            sumMean += s / (n / 97.0);
            frames++;
        }
        if (f) f->QueueBuffer();
    }
    std::cout << "Frames: " << frames << "  mean pixel value (Mono8): "
              << (frames ? sumMean / frames : 0) << "\n";

    if (has("AcquisitionAbort")) g_dev->GetRemoteNode("AcquisitionAbort")->Execute();
    g_dev->GetRemoteNode("AcquisitionStop")->Execute();
    ds->StopAcquisition();
    bl->DiscardAllBuffers();
    while (bl->size() > 0) { BGAPI2::Buffer* b = *(bl->begin()); bl->RevokeBuffer(b); delete b; }
    ds->Close();

    // restore the line
    setStr("LineSelector", line);
    setStr("LineSource", "Off");                                  // never leave the laser armed
    g_dev->GetRemoteNode("LineInverter")->SetBool(false);
    if (source == "Timer1Active") { setStr("TimerSelector", "Timer1"); setStr("TimerTriggerSource", "Off"); }
    if (val("LineMode") != oldMode && oldMode != "<not readable>") setStr("LineMode", oldMode);
    std::cout << "Restored " << line << ": LineMode=" << val("LineMode") << " LineSource=" << val("LineSource") << "\n";
}

int main(int argc, char** argv) {
    int rc = 0;
    try {
        if (argc == 2 && std::string(argv[1]) == "--capabilities") {
            HardwareTriggeredAcquisition camera;
            camera.initializeDevice();
            const auto caps = camera.triggerCapabilities();
            auto print = [](const char* name, const std::vector<std::string>& entries) {
                std::cout << name << ":";
                for (const auto& entry : entries) std::cout << " " << entry;
                std::cout << "\n";
            };
            print("TriggerSelector", caps.selectors);
            print("TriggerSource", caps.sources);
            print("TriggerActivation", caps.activations);
            print("EventSelector", caps.events);
            return 0;
        }

        BGAPI2::SystemList* sl = BGAPI2::SystemList::GetInstance();
        sl->Refresh();
        for (auto it = sl->begin(); it != sl->end() && !g_dev; it++) {
            BGAPI2::System* sys = *it;
            if (std::string(sys->GetTLType().get()) != "U3V") continue;
            sys->Open();
            BGAPI2::InterfaceList* il = sys->GetInterfaces();
            il->Refresh(100);
            for (auto ii = il->begin(); ii != il->end() && !g_dev; ii++) {
                BGAPI2::Interface* itf = *ii;
                itf->Open();
                BGAPI2::DeviceList* dl = itf->GetDevices();
                dl->Refresh(100);
                if (dl->size() > 0) {
                    g_dev = *(dl->begin());
                    g_dev->Open();
                }
            }
        }
        if (!g_dev) { std::cout << "No USB3 camera found.\n"; BGAPI2::SystemList::ReleaseInstance(); return 1; }

        probe();
        // --test <Line> [Source=ExposureActive] [invert 0|1] [exposure_us=3] [timer_us=4]
        if (argc >= 3 && std::string(argv[1]) == "--test")
            testLine(argv[2], argc > 3 ? argv[3] : "ExposureActive",
                     argc > 4 && std::string(argv[4]) == "1", argc > 5 ? std::stod(argv[5]) : 3.0,
                     argc > 6 ? std::stod(argv[6]) : 4.0);

        g_dev->Close();
    } catch (BGAPI2::Exceptions::IException& ex) {
        rc = 1;
        std::cout << "GAPI error in " << ex.GetFunctionName() << ": " << ex.GetErrorDescription() << std::endl;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    BGAPI2::SystemList::ReleaseInstance();
    return rc;
}