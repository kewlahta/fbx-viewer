# fbx-viewer

A lightweight Windows DirectX 12 application for viewing FBX 3D models with interactive camera and lighting controls.

![FBX Viewer screenshot](screenshot.png)

## Motivation

The built-in Windows FBX viewer never works. I got tired of fighting it mid-workflow and just wanted something that would open a file and show me the model with no fuss. This was built as a lightweight utility to slot into my modeling pipeline. Oh, and it was vibe coded.

## Build Requirements

- **OS:** Windows 10 or later
- **Compiler:** MSVC (Visual Studio 2022 or later)
- **CMake:** 3.20+
- **vcpkg** with the following package installed:
  - `assimp` (model loading)
- **Windows SDK** with DirectX 12 headers (`d3d12`, `dxgi`, `d3dcompiler`)

### Configure and Build

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<path/to/vcpkg>/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

The executable and required DLLs are output to `build/Release/fbx_viewer.exe`.

## Controls

### Camera

| Input | Action |
|-------|--------|
| Left mouse drag | Rotate the model |
| Right mouse drag | Zoom in / out |

### Light

| Control | Action |
|---------|--------|
| **Light Z slider** | Move the light up (slider up) or down (slider down) along the vertical axis |
| **Rotation slider** | Orbit the light around the model |
| **Intensity slider** | Increase (slider up) or decrease (slider down) the light brightness |

### General

| Control | Action |
|---------|--------|
| **Load Model** button | Open a file picker to load a new FBX file, replacing the current model |
