# OpenGPU Fabric v0.3.0

Linux multi-GPU AI userspace runtime foundation. Target: Linux Mint, AMD Radeon RX 6800 (RDNA2/gfx1030), eventually dual cards. The stock AMDGPU/KFD driver remains untouched.

**This release discovers hardware, benchmarks transfers and plans/allocates a logical memory object split across separate GPU-owned VRAM shards using optional HIP. It does not create a contiguous shared VRAM address space, accelerate inference, or modify kernel drivers.**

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

## v0.3 — Distributed VRAM allocator

The planner takes an exact byte request, device-local free/total memory snapshots and a reserve **per GPU** (default 512 MiB). It balances bytes across selected devices, redistributes around constrained devices and returns non-overlapping logical byte offsets. The actual device allocations are separate; the offsets are not addresses.

```bash
# Plan a 24 GiB logical buffer across GPU 0 and 1. No memory is allocated.
./build/fabricctl alloc --bytes 25769803776 --devices 0,1 --reserve 1073741824 --json

# Small allocate-and-release smoke test (64 MiB total). Explicit opt-in.
./build/fabricctl alloc --bytes 67108864 --devices 0,1 --commit --json
```

- Plan-only default; omit `--devices` in plan mode to include all visible HIP devices. Commit mode requires explicit indices from `scan`; duplicate known physical BDFs are rejected. Missing BDFs remain unknown.
- `--bytes` and `--reserve` are integer byte counts. Planner supports 64-bit sizes and checks combined capacity without overflowing.
- Commit mode rechecks free capacity before each shard, allocates with HIP, then releases in reverse order before the process exits. If any step fails, earlier shards are rolled back. Confirmed releases and ambiguous/failed cleanup are separate counters; no automatic retry of a potentially freed pointer.
- `include/fabric/allocator.hpp` exposes the reusable planner and RAII owner with an abstract backend. Device-local pointers are valid only through the live owner and its backend; no cross-GPU pointer arithmetic. Caller must synchronize GPU work before release; use explicit `close()` to inspect cleanup errors. The implementation is single-threaded; caller/backend handle synchronization and backend lifetime.
- The CLI does not leave a pool running, perform inference, test memory contents or prove residency. Capacity snapshots can change; even a feasible plan may fail at commit due to competing allocations, driver overhead or fragmentation. Treat zero reserve cautiously.

Exit codes: 0 successful plan or complete allocate/release; 1 runtime, capacity, allocation or cleanup failure; 2 invalid syntax. Synthetic HIP fixture is labeled in output; no mock capacity is evidence of actual RX 6800 capacity.

## Validation

See [Engineering Manual](docs/Engineering_Manual.md), [Validation Register](docs/Validation_Register.md) and [Roadmap](docs/Roadmap.md). The v0.1 and v0.2 baseline CI passed. v0.3 direct compilation, planner/RAII tests and synthetic HIP tests passed locally; see the register for release validation. No physical GPU or working Vulkan ICD was exposed to the development environment. Physical dual-RX6800 transfer measurements are pending.

## Repository

The official source repository is [bennyboopy/Linux-multigpu](https://github.com/bennyboopy/Linux-multigpu), distributed under the MIT license. Clone it with:

```bash
git clone https://github.com/bennyboopy/Linux-multigpu.git
cd Linux-multigpu
```
