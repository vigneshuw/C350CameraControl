# C350CameraControl

Linux C++17 library for the Cavitar C350 camera using the Baumer VCXU.2 USB3 Vision interface. CMake builds the static target `c350` (`libc350.a`). Applications can use the library for individual frames, camera-only recording, or capture synchronized to an external sample clock.

## Documentation

| Guide | Use it for |
|---|---|
| [Library integration](docs/LIBRARY_INTEGRATION.md) | Linking a new application, choosing a capture mode, and managing threads and object lifetimes |
| Public API headers | [Device session](src/DeviceSession.hpp), [configuration](src/Configurator.hpp), [capture](src/GrabEngine.hpp), [DAQ-clock recording](src/DaqClockRecording.hpp), [frame queue](src/FrameQueue.hpp), and [SSD recording](src/SsdRecorder.hpp) |
| [Recording format](docs/RECORDING_FORMAT.md) | Reading raw frames, timestamps, indexes, and run metadata |
| [Hardware verification](docs/HARDWARE_VERIFICATION.md) | Running local tools, checking the data path, and finding commissioning evidence |
| [Functional specification](docs/ImplementationSpec/FUNCTIONAL_SPEC.md) | Design history, requirements, and planned capabilities |

## Build and take a test capture

Install a Linux C++17 toolchain, CMake 3.16 or newer, and the Baumer BGAPI2 GenICam SDK 2.17 or newer. The project looks for the SDK's CMake package in `/opt/baumer/lib/cmake/bgapi`. The EdgePC also needs the SDK shared libraries and USB GenTL producer at runtime.

From this directory:

```sh
cmake -S . -B cmake-build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build cmake-build-debug --parallel
ctest --test-dir cmake-build-debug --output-on-failure
GENICAM_GENTL64_PATH=/opt/baumer/lib ./cmake-build-debug/c350_grabEngineTest
```

CTest runs the queue and SSD recorder tests without a camera. The final command opens the connected C350 and captures two frames across two start/stop cycles with illumination off.

To record a short clip, pass a fresh run directory on a writable SSD:

```sh
GENICAM_GENTL64_PATH=/opt/baumer/lib ./cmake-build-debug/c350_recordTest "$HOME/recordings/c350-test-001"
```

Press Enter to start and Enter again to finish. Find the raw recording under the run directory's `camera/` subdirectory. In remote CLion, select the same executable target and set the run directory in **Program arguments** and `GENICAM_GENTL64_PATH=/opt/baumer/lib` in **Environment variables**.

## Generate the API reference

After configuring the build directory, run `doxygen Doxyfile` from the project root and open `cmake-build-debug/doxygen/html/index.html`. Doxygen is optional for building and using the library.

## Project layout

- `src/` contains the library headers and implementations.
- `tests/` contains offline tests, camera bench tools, and saved throughput results.
- `docs/` contains the integration, format, and hardware guides.
- `main.cpp` and `c350_io_probe.cpp` provide lower-level camera tools.
