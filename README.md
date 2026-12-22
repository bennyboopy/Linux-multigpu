# OpenGPU Fabric v0.1.0

Read-only Linux multi-GPU AI runtime foundation. Target: Linux Mint, AMD Radeon RX 6800 (RDNA2/gfx1030), eventually dual cards. The stock AMDGPU/KFD driver remains untouched.

**This release discovers hardware and capabilities. It does not yet allocate shared VRAM, transfer data between GPUs, accelerate inference, or modify kernel drivers.** It is a userspace diagnostic foundation, not a replacement kernel driver.

## Quick start on Mint

```bash
./install.sh
./build.sh
./test.sh
./build/fabricctl scan
./build/fabricctl scan --json > fabric-report.json.local
```

Install the executable locally if desired:

```bash
cmake --install build --prefix "$HOME/.local"
~/.local/bin/fabricctl --version
```

Use `--no-hip` to avoid loading HIP. HIP is optional and is detected at runtime; no ROCm install or override is performed. For a PCI-only development build: `./build.sh -DFABRIC_ENABLE_VULKAN=OFF`. Default builds require Vulkan headers (provided by install.sh). No root is needed to run the CLI; dependency installation uses apt with sudo.

## What fabricctl reports

- Native Vulkan physical devices, API/driver IDs, device type, device-local heap capacity and optional per-process memory budget/usage.
- Linux PCI display-class devices: exact BDF, vendor/device IDs, driver, negotiated/max link, NUMA, IOMMU group, canonical bridge ancestry and AMDGPU VRAM total/usage when exposed.
- Shared PCI ancestor per pair; this is **not** proof of direct P2P.
- Optional HIP PCI identities and directional peer capability matrix; capability is not transfer validation.
- Human and schema-versioned JSON formats; unavailable values are null. Scan succeeds even if a live backend is unavailable; examine each status explicitly.
- Synthetic PCI fixture mode, disabling live Vulkan and HIP.

Correlate Vulkan, sysfs and HIP using exact PCI BDF; never use GPU index or a repeated model name as identity. Missing BDFs remain uncorrelated. Local heaps may differ from installed VRAM, especially integrated/CPU devices. Budget and usage are implementation estimates rather than PCI VRAM counters. No summed value represents a shared address space.

## Validation

See [Engineering Manual](docs/Engineering_Manual.md), [Validation Register](docs/Validation_Register.md) and [Roadmap](docs/Roadmap.md). Native and fallback direct C++ compilation and fixture tests passed. CMake/CTest passed all three tests with Vulkan enabled and disabled on the development Linux host. GitHub CI and physical RX 6800 validation are separate. No GPU or working Vulkan ICD was exposed to the development environment.

## Repository

The official source repository is [bennyboopy/Linux-multigpu](https://github.com/bennyboopy/Linux-multigpu), distributed under the MIT license. Clone it with:

```bash
git clone https://github.com/bennyboopy/Linux-multigpu.git
cd Linux-multigpu
```
