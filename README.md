# OpenGPU Fabric v0.2.0

Read-only Linux multi-GPU AI runtime foundation. Target: Linux Mint, AMD Radeon RX 6800 (RDNA2/gfx1030), eventually dual cards. The stock AMDGPU/KFD driver remains untouched.

**This release discovers hardware and measures directional GPU transfers using optional HIP. It does not allocate shared VRAM, accelerate inference, or modify kernel drivers.** The benchmark is a userspace diagnostic, not a replacement kernel driver.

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

## v0.2 — Transfer benchmark

HIP is required for transfer benchmarks, but not for Vulkan inventory. Use a compatible installed HIP runtime and verify device BDFs with `scan` first. A single card can run inventory; benchmarking needs two visible HIP GPUs.

```bash
./build/fabricctl scan
./build/fabricctl bench --src 0 --dst 1 --mode both --reverse --sizes 4096,1048576,67108864 --iterations 5 --json > transfers.json.local
```

- `staged`: two sequential copies through portable pinned host memory, explicitly synchronized.
- `peer`: directional capability query, explicit peer enable, HIP peer-copy API and synchronization; if unavailable, the row is skipped, not quietly relabeled.
- `both` (default): compare both methods. `--reverse` includes the opposite direction, sequentially (not simultaneous).
- One untimed warmup and full destination-byte integrity check on every iteration, with per-iteration source patterns and destination/staging poisoning. Timing excludes setup, warmup and readback.
- Reported effective GB/s is one logical payload divided by average elapsed time (decimal GB/s); median/min/average are end-to-end synchronous copy latency, including runtime overhead. Staged mode moves the payload twice physically. It is not aggregate bidirectional or raw PCIe bandwidth.
- The HIP peer API with peer access enabled is a candidate direct path; the actual physical route is not proven. The output never asserts physical PCIe P2P route verification.
- Bounds: 1 byte–256 MiB per transfer size, 1–100 measured iterations, up to 16 sizes. Default uses 64 MiB maximum. Space is allocated per row; VRAM and pinned RAM pressure can cause allocation failure.
- A synthetic HIP shared library exercises identical control flow using CPU memory; marked synthetic and its timings are not hardware performance.

Exit status: 0 at least one successful row and no failed rows; 1 runtime/transfer/integrity error; 2 invalid arguments; 3 all rows skipped. Check row status even when exit is 0. Runtime initialization failure emits stderr and no JSON.

## Validation

See [Engineering Manual](docs/Engineering_Manual.md), [Validation Register](docs/Validation_Register.md) and [Roadmap](docs/Roadmap.md). The v0.1 baseline passed GitHub CI. v0.2 direct compilation and synthetic HIP tests passed locally; see the register for release validation. No physical GPU or working Vulkan ICD was exposed to the development environment. Physical dual-RX6800 transfer measurements are pending.

## Repository

The official source repository is [bennyboopy/Linux-multigpu](https://github.com/bennyboopy/Linux-multigpu), distributed under the MIT license. Clone it with:

```bash
git clone https://github.com/bennyboopy/Linux-multigpu.git
cd Linux-multigpu
```
