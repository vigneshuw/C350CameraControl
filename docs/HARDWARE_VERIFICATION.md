# Camera hardware verification

Use the Linux EdgePC with the USB3 Vision camera connected, the Baumer SDK installed, and `GENICAM_GENTL64_PATH=/opt/baumer/lib`. For a high-rate test, verify the USB transfer memory setting with `cat /sys/module/usbcore/parameters/usbfs_memory_mb`. The endurance tests ran with 1000 MiB available and full-resolution Mono8 on NVMe.

## Select a tool

Run tools from the build directory or select the corresponding target in remote CLion.

| Target and arguments | Purpose |
|---|---|
| `c350_io_probe --capabilities` | Read available trigger selectors, sources, activations, and events. |
| `c350_grabEngineTest [camera-serial]` | Capture one frame in each of two software start/stop cycles with illumination off. |
| `c350_recordTest RUN_DIRECTORY` | Press Enter to start and again to stop recording with the camera's internal frame clock. |
| `c350_plcRecord NEW_RUN_DIRECTORY` | Arm once and record separate Line0 HIGH cycles in `cycle-0001`, `cycle-0002`, and so on. Ctrl+C ends the session. |
| `c350_daqClockRecord RUN_DIRECTORY 10000 100` | Wait for **Armed on Line0**, start the external DAQ clock, stop it at the end, and enter the final count of complete multichannel V/I scans. |
| `c350_throughputTest --laser-off NEW_RUN_DIRECTORY` | Run 10 seconds at 30 and 100 fps and five minutes at 200 fps, followed by the standalone SSD writer test. Requires at least 100 GB free. Successful stages discard temporary raw frames after verification and retain `throughput.json`. |

The recording and throughput tools above default to illumination off. They accept `--allow-laser` as the first argument to enable it. The legacy `C350Camera_PulsedAcquire` utility configures illumination when run. Use the site's laser procedure for any illuminated capture.

## Recorded evidence and open checks

- **Software recording:** Full-resolution 200 fps tests saved 60,001 frames over five minutes with illumination off and 60,000 with illumination on. Both reported zero frame-ID discontinuities, incomplete frames, timeouts, and queue overflows. See the [laser-off report](../tests/hil/results/throughput-20261203T214551Z.json) and [laser-on report](../tests/hil/results/throughput-laser-20261203T215639Z.json).
- **PLC-level camera gate:** Laser-off Line0 edge tests generated separate cycle recordings. This mode services USB events and starts or stops exposures with host commands, so the interval boundaries have host and USB latency. [Case 1 evidence](ImplementationSpec/CASE_1_PROGRESS.md)
- **DAQ-clock integration:** Paired controller runs were commissioned with the arc isolated, with illumination off and on in separate tests. The first-frame phase and location of the small surplus of clock edges remain open. The timing-trace check is deferred. Use the [controller commissioning record](../../AcquisitionController/docs/CASE2_COMMISSIONING.md) for the latest paired results and acceptance checks.
