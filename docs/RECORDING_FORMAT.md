# Camera recording format

The caller chooses the run directory. The camera recorder creates its `camera/` subdirectory and rejects an existing camera recording there.

| File | Contents |
|---|---|
| `camera/config.json` | Width, height, ROI offsets, pixel format, exposure in µs, linear gain, frame rate, and illumination state. In DAQ-clock mode the rate is nominal from the requested clock and divisor. |
| `camera/frames_000.bin`, `frames_001.bin`, … | Consecutive frames with tightly packed rows. A chunk rolls over before a complete frame would cross the default 4,000,000,000-byte limit. |
| `camera/index.bin` | One packed 64-byte little-endian record for each saved frame. |
| `camera/daq-clock.json` | Written on DAQ-clock finalization. Includes run ID, nominal clock and frame rates, divisor, edge, DAQ scan count, expected/received/saved frames, incomplete frame count, frame-ID discontinuities, and strict match result. |
| `camera/events.jsonl` | Written by the standalone PLC recorder. Includes cycle boundaries and device tick values when available. |

For a paired acquisition, the controller writes the run-level manifest and the DAQ library writes the V/I data. [Paired output and analysis](../../AcquisitionController/docs/RECORDING_AND_ANALYSIS.md)

## Binary index

Offsets below are relative to the beginning of a 64-byte record. All fields are little-endian.

| Byte offset | Type | Value |
|---:|---|---|
| 0 | uint64 | Device frame ID |
| 8 | uint64 | Device timestamp in raw ticks |
| 16 | int64 | Host monotonic time in ns when the SDK delivered the buffer |
| 24 | uint32 | Zero-based chunk number |
| 28 | uint64 | Byte offset within that chunk |
| 36 | uint32 | Frame payload length in bytes |
| 40 | uint16 | Width in pixels |
| 42 | uint16 | Height in pixels |
| 44 | uint16 | Pixel format code (0 = Mono8, 1 = Mono12) |
| 46 | uint16 | Flags. Zero-based bit 1 indicates illumination was enabled. Other bits are currently zero. |
| 48 | uint32 | Exposure in ns |
| 52 | 12 bytes | Reserved, zero-filled |

Mono8 uses one byte per pixel. Mono12 uses two bytes per pixel in the camera's native representation. The recorder writes complete frames. Check run statistics for incomplete frames and missing IDs. IDs and device timestamps describe acquisition, while host delivery time includes transfer and scheduling delay.

## Read the first saved frame

```python
from pathlib import Path
import struct

camera = Path("my-run/camera")
record_format = struct.Struct("<QQqIQIHHHHI12x")
with (camera / "index.bin").open("rb") as index:
    record = index.read(record_format.size)
if len(record) != record_format.size:
    raise ValueError("Recording has no complete index record")
frame_id, device_ticks, host_ns, chunk, offset, size, width, height, fmt, flags, exposure = (
    record_format.unpack(record)
)
with (camera / f"frames_{chunk:03d}.bin").open("rb") as pixels:
    pixels.seek(offset)
    payload = pixels.read(size)
if len(payload) != size:
    raise ValueError("Frame payload is truncated")
```

The index also supports random access. Seek to `frame_number * 64` for a zero-based position in the recording. To check a run, verify that the index length is a multiple of 64, that the byte ranges fit their chunks, and that the record count agrees with the saved-frame total when metadata is available.
