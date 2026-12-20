# C350 Camera Library — Functional Specification

**Project:** Smart Melting / Self-Driving Lab (UW–Madison)
**Component:** `libc350`: C++ control and recording library for the Cavitar C350 welding camera
**Host:** Edge PC (HP Z2 Mini G1i, Ubuntu), code root `~/SmartMelting/Firmware/C350CameraControl`
**Status:** Draft v0.1 (2026-11-27)

This document retains design requirements and proposed interfaces. For current library usage and output, see the [README](../../README.md), [integration guide](../LIBRARY_INTEGRATION.md), and [recording format](../RECORDING_FORMAT.md).

---

## 1. Purpose and scope

`libc350` is the C++ library for controlling the C350 camera and recording its images to the SSD. It is built to run alongside a separate V/I DAQ library: a top-level program will use both libraries together so the camera and the V/I data are captured simultaneously.

**In scope (v1)**
- Find the camera, open it, configure it, and verify the settings by reading them back. The settings are applied on every open, because the camera cannot store them as its startup defaults.
- Control the integrated laser, with a safe shutdown.
- Trigger modes:
  - free-run
  - software trigger
  - **Case 1: repeated PLC HIGH intervals on Line0, one recording per interval**
- A capture engine that never blocks on the disk, feeding any number of consumers ("frame sinks").
- Recording to `/data`: a raw binary stream, a per-frame index, and a run-metadata file.
- Timing metadata so the frames can be lined up with the DAQ data afterwards.
- Health monitoring: dropped frames, gaps in frame IDs, buffer occupancy, disk throughput.

**Out of scope (v1)**
- The V/I DAQ library (a separate component, which shares only the conventions in §9).
- Image processing, segmentation and classification (these plug in later as frame sinks).
- Live viewer GUI.
- **Case 2: the camera taking its frame clock from the DAQ.** Its design is in §12, and the v1 code must not prevent it.

---

## 2. Confirmed hardware facts (basis for the design)

| Item | Value | Source |
|---|---|---|
| Camera electronics | Baumer VCXU.2-15M, Sony IMX273, 1440×1080, global shutter, USB3 | Datasheet / probe |
| Lines | Line0 = opto-isolated input · Line1, Line2 = GPIO (non-isolated) · Line3 = opto-isolated output | Datasheet / probe |
| Line0 input | Low 0–4.5 V, high 11–30 V, 3–10 mA, min pulse 2 µs → standard **24 V PLC output** | Datasheet |
| Line3 output | U_EXT 5–30 V (pin 5), ≤50 mA, t_on ≈3 µs, t_off ≈40 µs | Datasheet |
| Trigger sources | Line0/1/2, Software, Counter1End, Counter2End | Datasheet |
| Trigger → exposure delay | Fixed 44.8 µs (10-bit) / 49.1 µs (12-bit) | Datasheet |
| Exposure modes | **Timed only.** A trigger starts the exposure; the trigger pulse width does not set its length | Datasheet |
| Max frame rate | 225 fps full frame (trigger mode); 200 fps confirmed at Mono8 | Datasheet / test |
| Mono12p limit | ~158–166 fps full frame; 200 fps requires ROI height ≤ ~850 | Calculation |
| Startup defaults | `UserSetDefault` can only be "Default": **all settings must be applied by software on every open** | Probe |
| Host prerequisite | `usbcore.usbfs_memory_mb=1000` (otherwise frames stall); `GENICAM_GENTL64_PATH=/opt/baumer/lib` | Test |

### 2.1 Laser (confirmed by test, 2026-11-25)

- **The laser fires one pulse on each falling edge (1→0) of Line2.** Holding Line2 high or low does nothing.
- The laser sets its own pulse length: **≤ 2.7 µs and ≤ 22.9 µJ per pulse**, with average power under 5 mW. It is a Class 3R laser.
- Configuration: `Line2: Output, LineSource=ExposureActive, LineInverter=true`. This puts the falling edge at the start of every exposure, so **every exposure fires one laser pulse automatically**, whatever started it (free-run, software trigger or hardware trigger).
- A 3 µs exposure captures 100% of the pulse; 2 µs captures about 90%. The brightness stays the same at 3, 5 and 10 µs.
- **Safe off:** set `LineSource=Off` while `LineInverter=true`. Line2 then stays at 1, so no edge occurs and no stray pulse fires. Turning the inverter off afterwards would create a falling edge and fire one pulse.
- Full test history: `docs/C350_laser_tests.md`.

---

## 3. Synchronization model

### 3.1 Case 1 (v1): PLC level gate, independent clocks

```text
PLC DO (24 V) ──┬──► Camera Line0 (pins 3/4)              → camera start reference
                └──► 24→5 V shifter ──► iDAQ-974 PFP0      → DAQ start trigger
During HIGH the host starts continuous camera acquisition at the configured rate. LOW requests stop.
```

- **Shared time zero:** the PLC's edge. The library records exactly when that edge happened, measured on the camera's clock (§5.3).
- **Frame times:** each frame's camera timestamp, measured from that edge.
- **Drift:** the camera's and the DAQ's crystals typically differ by 20–100 ppm. Over the maximum 5-minute run that is 6–30 ms, or 0.6–3 frames at 100 fps. This is **accepted in v1**, and the run file includes a field for a drift-correction factor (`clock.drift_ppm`) measured in a calibration run.
- **Alignment (done outside the library):** `k_n = (t_n − t_0) · f_s · (1 + drift_ppm·1e-6)`, where k_n is frame n's fractional DAQ sample index.

### 3.2 Requirements this places on the camera library
1. Record **t_0**, the time of the start edge on the camera's clock, as precisely as the camera allows.
2. Record a **camera timestamp for every frame**, plus its frame ID.
3. Record **frame IDs without gaps**, or flag any gaps.
4. Record the **camera clock's tick frequency** and periodic pairs of camera-time and PC-time readings, for diagnostics.

---

## 4. Architecture

```text
            ┌───────────────────────────────────────────────────────┐
 config ──► │ c350::Camera                                          │
            │  ├─ DeviceSession   (BGAPI2 open/close, feature I/O)   │
            │  ├─ Configurator    (apply + read-back verify)         │
            │  ├─ LaserControl    (Line2 edge-trigger, safe off)     │
            │  ├─ TriggerControl  (FreeRun/Software/ExtStart/...)    │
            │  └─ GrabEngine      (grab thread, buffer pool)         │
            └───────────────┬───────────────────────────────────────┘
                            │ FrameView (zero-copy, ref-counted slot)
                    ┌───────▼────────┐
                    │ FrameRingBuffer│  preallocated, drop-oldest/drop-new policy
                    └───┬───────┬────┘
                        │       │
                 ┌──────▼──┐ ┌──▼──────────┐
                 │Recorder │ │ Other sinks │  (preview, processing; later)
                 │ (writer │ └─────────────┘
                 │ thread) │──► /data/runs/<run_id>/
                 └─────────┘
```

**Threading rules**
- **Capture thread:** pulls frames from BGAPI2, stamps metadata and pushes them into the ring buffer. **It never waits on the disk or on a consumer.**
- **Writer thread:** saves to disk in large sequential blocks.
- **Consumers:** each has its own read position and a declared policy for when it falls behind. The recorder must never be skipped silently; if it falls behind, that is counted as an overflow and reported.
- The public API is thread-safe. Changing settings is only allowed in the `Configured` state.

---

## 5. Functional requirements

### 5.1 Device management
| ID | Requirement |
|---|---|
| DM-1 | List connected C350s (model, serial number, firmware). Open by serial number, or the first one found. |
| DM-2 | On open: abort any acquisition left running by an earlier crashed run (`AcquisitionAbort`, then `AcquisitionStop`), then apply the full configuration. |
| DM-3 | Detect the camera being unplugged or disconnected during a run; enter the `Fault` state and close the recording cleanly. |
| DM-4 | Report camera temperature (`DeviceTemperature`, if the camera has it) and the link speed. |

### 5.2 Configuration
| ID | Requirement |
|---|---|
| CF-1 | A single `CameraConfig` structure holds all settings and can be saved to and loaded from JSON. |
| CF-2 | Settings are applied in an order that respects their dependencies: stop acquisition → pixel format and ROI → `ShortExposureTimeEnable` → exposure → frame rate → lines and laser → trigger. |
| CF-3 | After applying, **every setting is read back**; any mismatch is an error, with the requested and actual values both reported. |
| CF-4 | Settings are checked before being applied: exposure within its min/max, ROI alignment, and frame rate within the maximum for this format and ROI. Requests that can't be met are rejected rather than silently clamped. |
| CF-5 | Escape hatch: `getFeature/setFeature` for any GenICam feature by name. Changes made this way are logged in the run metadata. |

**Default `CameraConfig` (v1)**

```text
pixelFormat=Mono8  roi=full(1440×1080)  exposure_us=3.0  shortExposure=true
frameRate=100      gain=default         laser=On
trigger=ExternalStart{line=Line0, edge=Rising, debounce_us=5}
buffers=64         ring_slots=512
```

### 5.3 Trigger modes
| Mode | Behavior | v1 |
|---|---|---|
| `FreeRun` | Camera clock at `frameRate`; started and stopped by software | ✅ |
| `SoftwareFrame` | One frame per `trigger()` call (snapshots, tests) | ✅ |
| `ExternalStart` (**Case 1**) | Line0 HIGH starts a recording; LOW ends it. The USB event handler controls camera free-run at `frameRate`. | ✅ |
| `ExternalFrame` | One frame per Line0 edge (PLC pulse train) | ✅ (low cost) |
| `CounterDivided` (**Case 2**) | Line0 = DAQ sample clock; Counter1 divides by N → FrameStart | ⏳ §12 |

The VCXU.2-15M exposes rising and falling Line0 events while idle. The edge PC arms once and services them using `HardwareTriggeredAcquisition::next()`. A rising edge requests continuous acquisition and a falling edge requests stop. USB and host scheduling introduce latency at both boundaries. When armed with Line0 already HIGH, the first cycle has an unknown rising-edge timestamp.

The manual recorder `c350_plcRecord [--allow-laser] NEW_RUN_DIRECTORY` writes each interval to `cycle-NNNN/camera/`. The single writer consumes cycle markers and frames in order. The per-cycle `events.jsonl` stores camera-clock edge timestamps. A HIGH interval shorter than the host response time can have an empty index. Ctrl+C disarms the recorder.

### 5.4 Laser control
| ID | Requirement |
|---|---|
| LZ-1 | `laser=On` → Line2 is set to Output, `LineInverter=true` and `LineSource=ExposureActive`. The inverter is set **before** the source, so no edge occurs while configuring. |
| LZ-2 | `laser=Off` → `LineSource=Off` with the inverter left on (no edge). |
| LZ-3 | Laser off is applied on stop, on close, on any error, on Ctrl+C (SIGINT/SIGTERM handler) and in the destructor. |
| LZ-4 | If the requested exposure is under 3 µs with the laser on, warn that it captures only part of the pulse. |
| LZ-5 | Record the laser state in every frame's metadata and in the run file. |

### 5.5 Capture engine
| ID | Requirement |
|---|---|
| GE-1 | A pool of BGAPI2 buffers (default 64) is allocated once. No allocation happens while frames are being captured. |
| GE-2 | Each frame carries a `FrameMeta` (§7.2). |
| GE-3 | Frames are passed to consumers without copying: a slot in the ring buffer is returned to the camera once every consumer has released it. |
| GE-4 | Incomplete frames are counted and flagged, never silently dropped. Gaps in frame IDs are counted. |
| GE-5 | Sustain 200 fps Mono8 full frame (≈311 MB/s) with no losses for 5 minutes. |

### 5.6 Recorder
| ID | Requirement |
|---|---|
| RC-1 | Each run is written to `/data/runs/<run_id>/` (§7). |
| RC-2 | The file is reserved at full size in advance (`fallocate`) from the expected size (resolution × fps × duration) plus 5%. |
| RC-3 | Writes are large and sequential (≥ 8 MB). `O_DIRECT` is optional and configurable. No compression in real time. |
| RC-4 | Disk space is checked before recording; if there isn't enough room for the requested length, recording is refused. |
| RC-5 | Recording stops at whichever comes first: `stop()`, `max_duration` (default and cap: **5 min**), `max_frames`, or an error. |
| RC-6 | Rolling ("pre-trigger") mode, optional for v1.1: keep the last T seconds in RAM or on disk, and save them when told to. |
| RC-7 | After a run, the stored files are checked against the index: the frame count matches, offsets are in order, and there's a checksum for every chunk file. |

### 5.7 Health and telemetry
Statistics available both during a run and in `run.json`:
- frames received, incomplete, missing (from frame-ID gaps), and dropped by the ring buffer
- `TriggerSkipped` count, if available
- highest ring-buffer occupancy, writer throughput (MB/s), writer lag
- actual frame rate vs. requested, and the spread of frame intervals measured from camera timestamps

### 5.8 Error handling and states

```text
Closed ─open()→ Opened ─configure()→ Configured ─arm()→ Armed ─(edge / start())→ Acquiring
   ▲                                     ▲                                   │
   └──────────── close() ────────────────┴────── stop() / max_duration ──────┘
Any state ──error──► Fault (laser off, recording closed, reason recorded) ─reset()→ Opened
```

---

## 6. Public API (sketch)

```cpp
namespace c350 {

struct CameraConfig { /* §5.2 */ };
enum class TriggerMode { FreeRun, SoftwareFrame, ExternalStart, ExternalFrame, CounterDivided };

struct FrameMeta {
  uint64_t frameId;          // camera frame ID
  uint64_t devTimestampTicks;// camera timestamp
  int64_t  hostMonoNs;       // CLOCK_MONOTONIC at buffer delivery
  uint32_t width, height;  PixelFormat fmt;
  float    exposureUs;  bool laserOn;  bool incomplete;  bool preStart;
};

class FrameView { /* const uint8_t* data(); size_t size(); const FrameMeta& meta(); */ };

class IFrameSink {
 public:
  virtual ~IFrameSink() = default;
  virtual void onFrame(const FrameView&) = 0;   // must be fast, never block
  virtual void onStop(const RunStats&) {}
};

class Camera {
 public:
  static std::vector<DeviceInfo> enumerate();
  void open(const std::string& serial = {});
  void configure(const CameraConfig&);           // apply + read back and verify
  void addSink(std::shared_ptr<IFrameSink>);
  void arm();                                     // ExternalStart/Frame: wait for edge
  void start();                                   // FreeRun / SoftwareFrame
  void trigger();                                 // SoftwareFrame
  void stop();                                    // laser off, flush
  void close();
  SyncInfo syncInfo() const;                      // t0, tick freq, start_method
  RunStats stats() const;
  std::string getFeature(const std::string&);  void setFeature(const std::string&, const std::string&);
};

class Recorder : public IFrameSink {
 public:
  Recorder(const RecorderConfig&);               // root=/data/runs, max_duration=300 s
  std::string runDir() const;
};

} // namespace c350
```

Python bindings (pybind11) will be added in Phase 5. The same API, with a NumPy view of each frame.

---

## 7. On-disk format

### 7.1 Run directory
```text
/data/runs/<run_id>/            run_id = YYYYMMDD-HHMMSS_<shortuuid> (shared with the DAQ run)
  run.json                      run metadata (below)
  camera/
    frames_000.bin …            raw frames, 4 GB chunk files, no per-frame header
    index.bin                   fixed-size records, one per frame (§7.2)
    config.json                 settings as applied and read back from the camera
    events.jsonl                start edge, faults, anything set via setFeature
```

### 7.2 Index record (packed, little-endian, 64 B)
`frameId u64 · devTs u64 · hostMonoNs i64 · fileNo u32 · offset u64 · bytes u32 · width u16 · height u16 · fmt u16 · flags u16 (incomplete, laser, preStart) · exposure_ns u32 · reserved`

### 7.3 `run.json` (camera section)
```json
{
  "run_id": "...", "schema": "c350-run/1",
  "host": {"realtime_start": "...", "mono_start_ns": 0},
  "camera": {"model": "VCXU.2-15M", "serial": "...", "firmware": "...",
             "config": {...}, "laser": {"line": "Line2", "mode": "falling-edge@ExposureStart"}},
  "sync": {"case": 1, "start_method": "event_timestamp", "start_line": "Line0",
           "t0_dev_ticks": 0, "tick_hz": 1e9, "trigger_latency_us": 44.8,
           "dev_host_pairs": [[dev, host], ...]},
  "clock": {"drift_ppm": null},
  "stats": {"frames": 0, "incomplete": 0, "missing": 0, "ring_drops": 0, "max_ring_fill": 0}
}
```

**Storage check:** at 100 fps Mono8 a 5-minute run is about **47 GB**; at 200 fps it's about 93 GB. At 100 fps in Mono12p, full frame, it's about 70 GB. A `/data` partition of roughly 600 GB holds 6 to 12 runs, so a retention policy will be needed.

---

## 8. Laser safety requirements
1. Any exposure fires the Class 3R laser, so **tests that need the camera are opt-in** (`--allow-laser`, or the `C350_ALLOW_LASER=1` environment variable).
2. The safe-off path (LZ-2, LZ-3) runs on every way out of the program.
3. The command-line tools print a laser-active banner, and the tools that only change settings default to `laser=Off`.
4. Recommended later: a hardware interlock enable from the PLC (e.g. gating Line2 or the laser supply) that doesn't depend on software.

---

## 9. Conventions shared with the DAQ library
- **One `run_id`** for the whole run, created by the program that runs both, and used for both libraries' output folders.
- **One `run.json`**, merged from each library's section. The DAQ library writes `daq.start_trigger`, `daq.fs`, `daq.samples` and `daq.clock_out`.
- **PC timestamps** use `CLOCK_MONOTONIC` in ns, and each library records one realtime/monotonic pair at the start.
- **Start order for Case 1:** DAQ armed and waiting for PFP0 → camera `arm()` → PLC edge → both running → `stop()` on the camera, then the DAQ (or the DAQ stops itself in finite mode) → merge the metadata.

---

## 10. Implementation plan

| Phase | Deliverable | Acceptance criteria |
|---|---|---|
| **0. Find out what the camera supports** | Extend `c350_io_probe` with `--capabilities`: list `TriggerSelector/Source/Activation/Delay`, `LineDebouncerTime`, `Counter*`, `Event*` (Line0 edge events), `Chunk*` (LineStatusAll, Timestamp, FrameID), the camera timestamp tick frequency, `TimestampLatch`, `DeviceTemperature`, and the frame-rate maximum for each format and ROI | Report saved as `docs/capabilities_VCXU2-15M.md`; `ExternalStart` method chosen (§5.3) |
| **1. Core** | `DeviceSession`, `Configurator` (apply + read back), `LaserControl`, `FreeRun` + `SoftwareFrame`; CLI `c350_snap` | Reaches `Configured` with every setting confirmed; laser on/off verified; SIGINT leaves the laser off |
| **2. Capture engine** | `GrabEngine`, `FrameRingBuffer`, `IFrameSink`, stats | 5 min at 200 fps Mono8: 0 incomplete, 0 missing, 0 ring drops |
| **3. Recorder** | Chunk files, index, `run.json`, space checks, post-run check; CLI `c350_record` | 5 min at 200 fps recorded with no losses; post-run check passes; ≥ 400 MB/s writer headroom measured |
| **4. Case 1 sync** | `ExternalStart` (best method from Phase 0), `ExternalFrame`; t_0 capture; camera-to-PC timestamp pairs | Bench test: a function generator (or the PLC) gives one edge; t_0 is repeatable to within ≤ 10 µs (hw/event method); frame intervals spread ≤ 1 µs |
| **5. Integration** | pybind11 module; example program running camera and DAQ together; tool to line up frames with V/I using `run.json` | End-to-end run with the DAQ; alignment checked against a known event visible in both (e.g. arc ignition) |
| **6. Hardening** | Disconnect handling, Fault recovery, retention tool, logging, docs | Plug pulled mid-run → clean `Fault`, files still readable |

**Code layout**
```text
C350CameraControl/
  CMakeLists.txt  CMakePresets.json  CLAUDE.md  FUNCTIONAL_SPEC.md
  include/c350/   Camera.hpp  Config.hpp  Frame.hpp  Recorder.hpp  Sync.hpp
  src/            camera/ engine/ recorder/ util/
  tools/          c350_io_probe/  c350_snap/  c350_record/
  python/         (Phase 5) pybind11 bindings
  tests/          unit/ (no hardware)  hil/ (camera required, opt-in laser)
  docs/           C350_laser_tests.md  capabilities_VCXU2-15M.md
```

**Dependencies:** C++17, CMake ≥ 3.16, Baumer GAPI 2.17 (`bgapi::bgapi2_genicam`), Threads, nlohmann/json (header-only), GoogleTest (tests only), pybind11 (Phase 5).

---

## 11. Verification

- **Unit tests (no hardware):** ring buffer under load, writer using fake frames (throughput, chunk rollover, index correctness), checks on settings, JSON round-trip.
- **Hardware tests (opt-in):** settings round-trip; laser on/off brightness (white target: ≈25.5 DN mean, max < 255); throughput soak (5 min, 200 fps); `ExternalStart` start precision with a known edge.
- **Regression record:** every hardware test writes its results to `tests/hil/results/<date>.json`.

---

## 12. Case 2 — DAQ sample clock on Line0

The PLC reports melting-cycle start and end through Moxa. The Edge PC arms the camera and then starts the V/I DAQ in software. The DAQ exports its sample clock on PFP1 to camera Line0 through the appropriate level shifter. At cycle end the Edge PC stops the DAQ first, then drains and finalizes the camera recording. Both recordings use the same run directory, with V/I data in `vi.bin` and camera data under `camera/`.

`HardwareTriggeredAcquisition::armDaqClock()` configures Counter1 to count rising edges and routes Counter1End to FrameStart and the counter's reset input. The DAQ clock must be stopped during arm. A 10,000 Hz clock and divisor of 100 request 100 fps. `DaqClockRecording` owns the camera-side writer for one cycle. Call `captureOne()` while the DAQ runs and `finish(daqScans)` after its clock stops. The recorder drains for up to 500 ms by default, then checks the saved count against `daqScans / pulsesPerFrame` using integer division. A pause in the clock within a run leaves the recording open. Each new recording resets the counter.

`camera/daq-clock.json` records the run ID, clock frequency, divisor, trigger edge, and expected and received counts. Per-frame IDs and timestamps remain in `camera/index.bin`. AcquisitionController handles the Moxa messages and coordinates both libraries. Paired PLC HMI tests completed with arc power isolated, with illumination off and on in separate tests. Exact trigger-to-scan alignment remains open. [Case 2 commissioning results](../../../AcquisitionController/docs/CASE2_COMMISSIONING.md)

### Camera-side bench test

From the project directory, run:

```bash
GENICAM_GENTL64_PATH=/opt/baumer/lib ./cmake-build-debug/c350_daqClockRecord /home/aam-edge/recordings/daq-clock-001 10000 100
```

Wait for `Armed on Line0` before starting the external clock. After stopping the DAQ, enter the total number of complete multichannel scans. The command exits unsuccessfully on a count discrepancy or frame discontinuity and preserves the recording. It defaults to laser off.

Verify one PFP1 rising edge per V/I scan, the first Camera FrameStart on pulse 100, and repeated counter reset. Check 99, 100, 250, and 1,000 pulses for 0, 1, 2, and 10 frames respectively. Follow the 250-pulse run with a 100-pulse run to check counter phase reset. Measure the exposure delay separately before assigning precise frame-to-sample offsets.

---

## 13. Open items (external)

**Cavitar**
- Can the integrated laser's pulse length or power be set (e.g. through the External COM Control Guide)?
- How does the laser behave above 200 fps (does it skip pulses or lower their energy)?
- C350 connector pinout and electrical specs for Line0 (input) and Line3 (output).
- Optional: the delay between trigger and laser emission, and the pulse shape.

**Deferred camera tests**
- Back-to-back 30 / 100 / 200 fps on the same target, to see whether pulse energy depends on the rate.
- Review `laser_frame.pgm`; evaluate Mono12p.
