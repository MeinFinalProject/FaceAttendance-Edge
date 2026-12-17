# FaceRuntime: Edge Face Attendance

FaceRuntime is the edge application of a walk-through student attendance system. It runs natively on a Windows laptop at the classroom door, detects and tracks multiple faces at once, rejects presentation attacks, identifies students against a local face gallery, and sends attendance records to the FaceAttendance backend. All inference runs on the GPU, and camera frames never leave the device.

This repository is the final project *"Implementasi Multi-Face Tracking pada Sistem Presensi Mahasiswa dengan Skenario Walk-Through di Perangkat Edge"* (Politeknik Elektronika Negeri Surabaya). The server and web portal live in [FaceAttendance-Backend](https://github.com/MeinFinalProject/FaceAttendance-Backend).

## Pipeline

```
Camera (NV12, GPU texture)
  └─ SCRFD            face detection + 5 landmarks
      └─ ByteTrack    multi-face tracking (tracklets)
          └─ Liveness + SPRT    passive anti-spoofing, sequential decision
              └─ ArcFace        512-d embedding, gallery matching (cosine)
                  └─ Outbox     one record per tracklet (Identified or Spoof) → sync agent → backend
```

Each tracklet moves through the states `Pending → Live → Identified`, or ends as `Spoof`. Liveness and recognition run only until a tracklet reaches a final state, so a face that stays in front of the camera does not keep triggering inference.

### Technical highlights

- **Zero-copy frames.** Camera frames arrive as Direct3D 11 NV12 textures and are shared with Direct3D 12 through a shared handle, so pixels are never copied to the CPU.
- **One preprocessing shader.** A single compute shader performs the warp (letterbox or similarity transform), NV12→RGB (BT.709) conversion, and normalization for all three models.
- **GPU inference.** Windows ML runs on DirectML, on the same D3D12 command queue as the shader.
- **Tracking in C++.** ByteTrack is implemented from scratch: Kalman filter, Hungarian assignment on 1 − IoU, and two-stage association.
- **SPRT liveness decision.** Per-frame logits are clipped to ±c and accumulated until they cross the bounds derived from α and β.
- **Offline-first sync.** Records are written to a local SQLite outbox first. A background agent sends them in batches of up to 50 with per-record receipts, retries with persisted exponential backoff, downloads the versioned gallery with ETag, and reports device status over WebSocket. Every record is stored exactly once on the server, even when the network drops.
- **Preview window or headless.** Enroll, record, and live show the camera with coloured tracklet boxes in a Win32 + Direct2D window on its own thread; headless mode skips all preview work and is used for evaluation.

## Requirements

- Windows 10/11 x64 with a DirectX 12 capable GPU (integrated is fine)
- Visual Studio 2022 with the **Desktop development with C++** workload
- Windows SDK 10.0.22621 or newer (provides `fxc.exe`, Windows ML, and C++/WinRT)
- CMake 3.21 or newer
- A webcam that supports 1280×720 at 30 fps
- For sync: a running [FaceAttendance-Backend](https://github.com/MeinFinalProject/FaceAttendance-Backend)

## Setup

### 1. Models

Model weights are not tracked in Git. Place them under `models/` as follows:

```
models/
  insightface/
    buffalo_l/
      det_10g.onnx       SCRFD detector       (InsightFace buffalo_l release)
      w600k_r50.onnx     ArcFace ResNet-50    (InsightFace buffalo_l release)
    addons/
      liveness.onnx      passive anti-spoofing, 80×80 input   (InsightFace add-on)
```

The build copies `models/` next to the executable. The backend must use the same ArcFace model: its SHA-256 is checked on every gallery download.

### 2. Build

```bat
cmake --preset windows-x64
cmake --build --preset release
```

The executable is written to `build\windows-x64\Release\FaceRuntime.exe`. If CMake cannot find `fxc.exe`, run the commands from a *Developer Command Prompt for VS 2022*.

### 3. Connect to the backend (optional)

Without this step the edge runs offline: records stay in the local outbox and are sent once a connection is configured.

The device identity lives in `data/device.json` (git-ignored, because the token is a secret). Two ways to create it:

- **Development:** run the backend's seed script. It registers a device and writes the file for you:
  ```powershell
  # in the FaceAttendance-Backend repository, with the server running
  .\scripts\seed-dev.ps1 -EdgeData C:\path\to\FaceAttendance-Edge\data
  ```
- **Manually:** register a device through the backend admin API, then copy [`device.example.json`](device.example.json) to `data/device.json` and fill in:

  | Key | Value |
  |---|---|
  | `server_url` | backend base address, without a trailing slash |
  | `token` | the device token shown once when the device is registered |

## Usage

Run `FaceRuntime.exe` without arguments for the interactive menu:

| Menu | Mode | What it does | Output |
|---|---|---|---|
| 1 | Enroll | Captures five poses per student (frontal, right, left, up, down) | `data/enroll/<nrp>/` |
| 2 | Record | Writes uncompressed NV12 test videos with scenario metadata | `data/recordings/` |
| 3 | Gallery | Lists enrolled students | console |
| 4 | Live | Full pipeline from the camera; writes the outbox and runs the sync agent when `data/device.json` exists | `data/results/`, `data/edge.db` |
| 5 | Replay | Same pipeline on every recording, headless, for evaluation | `data/results/` |
| 6 | Upload | Sends `data/enroll` registrations to the backend for advisor approval | backend |
| v | View | Switches enroll, record, and live between the preview window and headless | – |

Each mode is also available from the command line, for scripts:

```bat
FaceRuntime.exe daftar                  :: enroll students
FaceRuntime.exe rekam                   :: record test videos
FaceRuntime.exe galeri                  :: list enrolled students
FaceRuntime.exe live [seconds]          :: live pipeline (q or close the window to stop)
FaceRuntime.exe replay <file|folder>    :: replay .nv12 recordings
FaceRuntime.exe unggah                  :: upload enrollments
```

Add `--headless` to run enroll, record, or live without the window, or `--window` to show a window during replay.

Results are written as one CSV row per tracklet per frame, plus an evidence crop each time a tracklet becomes Identified (112×112, ArcFace input) or Spoof (80×80, liveness input).

## Configuration

Every setting has exactly one place:

| Where | What |
|---|---|
| `Pipeline::Config` (`src/vision/pipeline.hpp`) | detection, tracking, SPRT, and recognition thresholds; minimum face width |
| `CameraConfig` (`src/capture/camera.hpp`) | resolution, frame rate, GPU or CPU frames |
| `Sync::Routes`, `Sync::Settings` (`src/sync/sync_config.hpp`) | backend API paths, batch size, intervals, timeouts, backoff |
| `App::Settings` (`src/app/app_config.hpp`) | enroll warnings, record disk limits, live shutdown drain, preview rate |
| `Ui::Settings` (`src/ui/ui_config.hpp`) | window size, fonts, background colour |
| `data/device.json` | backend address and device token (per device, not in Git) |
| `FACE_DATA_DIR` | data folder location (default `<repo>/data`) |
| `FACE_*` experiment overrides | `FACE_MIN_FACE_WIDTH`, `FACE_TAU`, `FACE_RESULT_TAG`, `FACE_REPLAY_OUTBOX` (read in `src/app/run_mode.cpp`) |

### Data directory

```
data/
  device.json     backend address + device token
  edge.db         SQLite: attendance outbox, server gallery
  enroll/         local enrollments (five poses per student)
  recordings/     .nv12 test videos + index.csv
  results/        per-frame CSV + evidence crops
```

The folder sits outside `build/`, so cleaning a build never deletes the dataset, and it is git-ignored.

### Recording format

A `.nv12` file is a 16-byte header (`"NV12RAW1"`, `uint32` width, `uint32` height) followed by tightly packed NV12 frames (`width × height × 1.5` bytes each, no timestamps). At 1280×720 and 30 fps this is about 41.5 MB/s, so record to an internal SSD.

## Project structure

```
src/
  app/        entry point, menu, modes (enroll, record, live, replay, upload), app settings, preview presenter
  ui/         preview window (Win32 + Direct2D) or headless
  sync/       device config, HTTP client, WebSocket channel, sync agent, API routes and settings
  storage/    gallery store interface, enrollment folder store, SQLite outbox + gallery
  vision/
    preprocess/   warp shader, similarity transform, preview snapshot
    models/       SCRFD, liveness + SPRT, ArcFace + gallery
    tracking/     ByteTrack
    pipeline.*    per-frame pipeline and Pipeline::Config
  capture/    camera, frame mailbox, frame sources, raw NV12 writer/reader
  gpu/        D3D12 context, NV12 bridge, compute kernels, tensors
  common/     paths, text, image types, image encoding, NV12 conversion, SHA-256, UUID
```

Dependencies point one way: `app → ui → common` and `app → sync → storage, vision, capture → gpu → common`.

## Status

- **v0.1-data-collection (part 1):** enrollment, recording, live and replay, for data collection and offline evaluation.
- **v0.2-sync (part 2):** SQLite outbox and gallery, sync agent, upload mode, and preview window, verified against the backend (including a network outage with no lost or duplicated records).
