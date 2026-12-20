# Integrating the C350 library

## Link the library

In a downstream CMake build, add the camera project and link its target to your executable:

```cmake
add_subdirectory(/path/to/C350CameraControl c350-build)
target_link_libraries(my_camera_app PRIVATE c350)
```

The target supplies the public headers, `bgapi::bgapi2_genicam`, and `Threads::Threads`. Keep the Baumer SDK available at runtime. For a build that consumes an existing `libc350.a`, use the matching `src/` headers and link those dependencies explicitly. AcquisitionController imports the sibling archive this way. Rebuild the archive when the source or headers change. [Controller build](../../AcquisitionController/README.md)

## Choose a capture mode

| Mode | API | Who starts and stops capture |
|---|---|---|
| Software-controlled live capture | [`SoftwareTriggeredAcquisition`](../src/GrabEngine.hpp) | Your app calls `startAcquisition()` and `stopAcquisition()`. Frames arrive at the configured camera rate. |
| PLC HIGH/LOW gate on Line0 | [`HardwareTriggeredAcquisition::arm()`](../src/GrabEngine.hpp) | Your loop services `next()`. Rising and falling USB device events start and stop exposures through host commands. |
| External DAQ sample clock on Line0 | [`HardwareTriggeredAcquisition::armDaqClock()`](../src/GrabEngine.hpp) or [`DaqClockRecording`](../src/DaqClockRecording.hpp) | Your app owns the run boundary. Camera Counter1 triggers FrameStart every N rising edges while armed. |

### Grab and save one frame

```cpp
#include "SsdRecorder.hpp"

void recordOne(const std::filesystem::path& runDirectory)
{
    SoftwareTriggeredAcquisition camera;
    camera.initializeDevice();
    const auto applied = camera.configureDevice(CameraConfig{});

    SsdRecorder recorder;
    recorder.open(runDirectory, applied, false);
    camera.startAcquisition();

    Frame frame;
    const auto status = camera.grabOneFrame(frame, std::chrono::milliseconds(1000));
    camera.stopAcquisition();
    if (status == GrabStatus::COMPLETE)
        recorder.writeFrame(frame);
    recorder.finish();
}
```

The example stops capture before writing a single frame. For continuous recording, use [`FrameQueue`](../src/FrameQueue.hpp) to pass frames to an SSD writer. Use the applied configuration when opening the recorder. If you change gain on a configured, idle software acquisition object, update the stored gain from the return value of `analogGainUpdate()` before opening the recording.

### Record repeated PLC HIGH intervals

Open and configure the camera once, call `arm()`, and repeatedly call `next(frame, timeout)` on the camera thread. Start a recording on `CycleStarted`, save `FrameReady` frames, count `Incomplete`, and finalize on `CycleEnded`. Pass the cycle markers through the same queue as the frames so the writer closes the right recording. The recorder can produce an empty cycle if the PLC returns LOW before a frame is captured. A cycle already HIGH at arm has no rising-edge timestamp. Call `stopAcquisition()` to disarm after the last cycle. [PLC recorder example](../tests/c350_plcRecord.cpp)

### Record against the DAQ clock

1. Choose one run directory for the DAQ and camera, and configure both devices. At 10,000 Hz and 100 pulses per frame, the nominal camera rate is 100 fps.
2. Construct `DaqClockRecording` on the camera thread with the clock stopped. Its constructor opens the camera files, configures the trigger, resets the counter, and arms the stream. Start the DAQ after the constructor returns.
3. Keep calling `captureOne()` while the clock runs. An idle clock causes timeouts. For a preview, the optional observer receives a borrowed view of each complete frame from this loop. Copy any data you need after the callback and return promptly.
4. Stop the DAQ while continuing camera capture. Once the DAQ has stopped and finalized its scan count, call `finish(scans)` on the camera thread. It receives frames still in transit for up to 500 ms by default, joins the writer, and writes `camera/daq-clock.json`. The drain timeout limits camera polling. Closing files and joining the writer can take longer.

`matchesDaq()` requires equality with `floor(scans / pulsesPerFrame)`, zero incomplete frames, and continuous frame IDs. The caller owns any tolerance policy. AcquisitionController can accept one or two otherwise intact surplus frames with a warning. The camera library reports the exact counts and retains all captured frames. [Controller commissioning status](../../AcquisitionController/docs/CASE2_COMMISSIONING.md)

## Ownership and errors

- **Camera session.** An acquisition object owns its `DeviceSession` and stream resources. Keep camera operations on one thread. Open once for repeated cycles and disarm before switching modes or applying new settings.
- **Low-level SDK access.** `DeviceSession::getDevice()` returns a borrowed pointer. Keep the session open for every use and let the session close the device.
- **Frames and queue.** A complete grab populates a caller-owned `Frame`. The pixel vector owns its storage independently of the SDK buffers. A successful queue push exchanges storage with a reusable slot. A full or closed queue leaves the frame with the caller. Close the queue to wake waiting consumers and join them before destroying it.
- **Recording.** `SsdRecorder::writeFrame()` reads a caller-owned frame synchronously. `DaqClockRecording` owns the queue and writer and borrows the acquisition object, which must outlive it. Use one caller for construction, capture, and finalization.
- **Status and failure.** Treat timeout as an ordinary polling result and count incomplete frames separately. Handle C++ exceptions for invalid state or input, device errors, and file errors. Some low-level SDK calls can propagate `BGAPI2::Exceptions::IException`. Call `stopAcquisition()` or `finish()` explicitly to observe cleanup errors. Destructors attempt cleanup during stack unwinding.
