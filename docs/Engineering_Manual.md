# OpenGPU Fabric — Engineering Manual
Revision 0.4.0 | 2026-12-22 | Living project reference

## Chapter 1 — Objective and scope

The main objective is to enable larger and faster local AI inference using multiple commodity GPUs while preserving the stock kernel driver. Initial reference: Linux Mint, Ryzen 7 5700X3D, X570, a single RX 6800 16 GiB followed by two RX 6800 cards. Actual platform slot wiring, link negotiation, available VRAM and driver support must be measured. No board design or kernel patch is included.

v0.1 is the observability layer. Read-only enumeration must precede allocation, P2P, and distributed inference work. Two 16 GiB cards provide 32 GiB physically distributed capacity, not one contiguous allocation. Interconnect traffic and model scheduling determine performance.

## Chapter 2 — Open-source review (before implementation)

- Khronos Vulkan-Tools, [vulkaninfo source](https://github.com/KhronosGroup/Vulkan-Tools/blob/main/vulkaninfo/vulkaninfo.h) and [documentation](https://github.com/KhronosGroup/Vulkan-Tools/blob/main/vulkaninfo/vulkaninfo.md): enumerate instance and physical-device capabilities; separate extensions and properties. Adopt native loader calls rather than parsing terminal output. Source reviewed at public main; not copied.
- ggml-org [llama.cpp Vulkan backend](https://github.com/ggml-org/llama.cpp/blob/master/ggml/src/ggml-vulkan/ggml-vulkan.cpp), [build](https://github.com/ggml-org/llama.cpp/blob/master/docs/build.md) and [multi-GPU guide](https://github.com/ggml-org/llama.cpp/blob/master/docs/multi-gpu.md): existing backend architecture, selection, layer splits, and experimental tensor splits are baseline capabilities. Public implementation entry point and guides reviewed; no complete backend audit or fork. Do not duplicate existing inference engines before benchmarking them.
- ROCm [HIP device property and topology documentation](https://github.com/ROCm/HIP/blob/develop/docs/how-to/hipDeviceProperties.rst): independent runtime device enumeration, device properties and topology. HIP capability probes are optional, not a claim of RX 6800 official support for any specific ROCm version.
- Linux [PCI P2P DMA documentation](https://docs.kernel.org/driver-api/pci/p2pdma.html): upstream bridges, ACS, routing and driver cooperation determine P2P viability. A switch or common ancestor alone does not establish a direct path.
- Khronos [Vulkan-Headers v1.3.280](https://github.com/KhronosGroup/Vulkan-Headers/tree/v1.3.280): pinned headers used from a temporary development directory to compile the native branch. Not vendored in project; Mint uses system development package.

## Chapter 3 — Implementation architecture

```text
fabricctl scan
   |
   +--> Vulkan loader / ICD (native, no logical device created)
   |      physical devices + local heaps + optional PCI/budget extensions
   +--> Linux PCI sysfs (read-only)
   |      PCI display class + BDF + hierarchy + link + AMDGPU counters
   +--> Optional HIP runtime via dlopen
          device BDF + directed canAccessPeer capability
   |
   +--> structured Report --> human / JSON schema v1
```

C++20 static library plus CLI. No sysfs writes, PCI configuration writes, kernel module install, firmware changes, privileged device operations, or IOMMU/ACS changes. The v0.1 HIP inventory probes invoke existing runtime APIs only. The v0.2 benchmark uses temporary HIP allocations and peer-access mappings inside its own process. Optional runtime libraries use normal Linux dynamic-linker search rules; use a trusted environment / LD_LIBRARY_PATH. Mock HIP lives only under the test build directory.

### Identity and memory

BDF is domain:bus:device.function. Identical GPU names or vendor/device PCI IDs do not identify individual cards. Vulkan PCI extension may be unavailable; report null, do not guess. Vulkan IDs are decimal JSON numbers, sysfs IDs retain hexadecimal strings. Device-local heap size is a Vulkan abstraction, not always dedicated VRAM. Only discrete devices with BDF and heap size enter the human aggregated capacity estimate; duplicate BDF is counted once. AMDGPU sysfs values are separate device-wide counters. Vulkan memory budget and usage estimates are per-process driver reports; not guaranteed allocatable capacity. Each GPU owns its own memory.

### Topology and P2P

Canonical sysfs PCI path components are compared to identify the deepest shared PCI ancestor. Root complex names are not BDF components. No common BDF ancestor does not prove P2P impossible. Negotiated endpoint link is not the bottleneck of the whole path. GPU pairs may share root ports or switches; PCIe topology and IOMMU group do not measure ACS routing or DMA capability. HIP's directed query returns true/false/null; null includes unavailable APIs, failed query, and diagonal (not tested). No peer access is enabled and no DMA is submitted.

### API and output contract

`scan` probes Vulkan first, then PCI and HIP. `--json` produces schema v1, bytes as integer values, unavailable fields null, backend status strings. Exit 0 means the report was formed, not that all probes succeeded; exit 1 covers fatal errors including inaccessible fixture root, exit 2 invalid CLI syntax. `--fixture-pci` disables live GPU probing and labels output simulated. JSON `physical_p2p_tested` always false in v0.1.

## Chapter 4 — Mint commissioning

1. Install normal distribution development packages via install.sh. Do not replace AMDGPU. No ROCm needed for Vulkan.
2. Build, test and run as an ordinary user. Check permissions for /dev/dri/renderD*; if HIP is separately installed, /dev/kfd. Investigate missing device access before modifying permissions.
3. Capture results with:
```bash
./build/fabricctl scan --json > fabric-report.json.local
cat /etc/os-release
uname -r
lspci -nnk | grep -A3 -E 'VGA|3D|Display'
lspci -tv
vulkaninfo --summary
ls -l /dev/dri /dev/kfd
```
4. Validate device BDF, VRAM (16 GiB nominal per RX 6800), driver binding and current/max PCIe width against external tools. Check if a software Vulkan device is enumerated alongside real GPU. Observe that idle link speeds may differ from active link rates.
5. Repeat with second GPU; do not infer route support from slots or model IDs. Retain the exact kernel, Mesa, ICD, HIP version and BIOS settings with reports. Do not disable IOMMU or ACS to force P2P.
6. If HIP detects no devices, continue Vulkan development. Do not use architecture overrides as a substitute for measured support.

## Chapter 5 — Future experimental method

v0.2: first build staged-host and native peer-copy comparisons, with verified deterministic byte patterns, bidirectional throughput, transfer-size sweeps, synchronized timing, failure handling and topology recorded. No custom PCB until measured data establishes need. Establish llama.cpp one-GPU and layer-split baselines (prompt processing, generation, context, quantization, peak VRAM) before adding a scheduler. Tensor splitting requires synchronized collectives; layer splitting is a capacity solution before a speed solution.

## Chapter 6 — Review and release notes

Independent lightweight reviewer examined PCI, Vulkan, HIP, CMake and output semantics. Findings: no critical issue identified in inspected logic; fixture coverage missing HIP asymmetry/BDF failures, potential edge-case malformed non-UTF-8 device strings, and need to clarify P2P vs topology. Added mock HIP ABI test (one directional positive, one negative, failed BDF/query); added graceful live sysfs error status; clarified capability vs physical DMA and memory semantics. GPU/ICD paths are compiled but not physically validated. Future work may add mocked Vulkan extension/property cases, JSON UTF-8 sanitization and broader hardware coverage. No unsupported claim of production readiness.

## Chapter 7 — v0.2 transfer benchmark

### Architecture

```text
Pinned staging: GPU A VRAM --> portable HIP pinned host buffer --> GPU B VRAM
Peer API:       GPU A VRAM --> hipMemcpyPeer --> GPU B VRAM
Validation:    GPU B VRAM --> pinned host buffer --> full-byte comparison
```

Dynamic HIP symbols preserve optional ROCm dependency. Required staging symbols: count, device select, synchronize, malloc/free, host malloc/free, memcpy, memset. Peer mode additionally requires capability, enable, disable and peer memcpy. The source device is the current copy agent for peer mode, and the peer mapping is enabled in the requested direction. A false directional query skips peer; errors are reported without staging fallback. Both GPU contexts are synchronized for the peer copy; staging synchronizes D2H and H2D separately. Portable pinned host allocation uses HIP host allocation flag 1.

The benchmark is host-clock, synchronous, single transfer at a time. For each direction and size, allocate one buffer in each GPU context and one portable pinned host buffer; run an untimed warmup; then change source pattern, poison destination and host buffer, synchronize setup, time the logical transfer, synchronize completion, read back outside the timer and verify every byte. One logical payload divided by mean elapsed time gives decimal GB/s. Median/min/mean are latency metrics for that size, not bare wire latency. No concurrent transfer or collectives yet. API timing cannot prove actual PCIe routing even when peer access is enabled. Never infer physical route or hardware performance from a mock.

Reference: [HIP memory API](https://rocm.docs.amd.com/projects/HIP/en/latest/doxygen/html/group___memory.html) describes copy and pinned-memory operations and notes that peer access affects staging behavior. The benchmark preserves the stock kernel driver and avoids modifying ACS, IOMMU, PCI or firmware. Runtime-specific support remains empirical.

### Acceptance protocol

1. Save scan output on both GPUs, including BDF and topology. Confirm requested HIP indices; check current/max endpoint link and upstream bridge paths.
2. Run staged-only first with small sizes and 3 iterations; confirm complete integrity. Run both modes with 4 KiB, 1 MiB and 64 MiB, then reverse. Increase repetitions only after successful small tests.
3. Collect exact Mint, kernel, ROCm/ICD, GPU clocks and model. Run at idle and with representative load separately. Compare effective throughput and latency only for identical mode, size and direction. No result when a row fails integrity.
4. If peer mode is skipped, retain staged baseline. If peer API is successful but throughput suggests staging, investigate runtime behavior and collect hardware counters before claiming direct DMA. Do not force unsupported routing.
5. Use measured results to prioritize allocator and inference scheduling; no hardware bridge or driver patch yet.

### Release provenance

Published v0.1 baseline commit: 696e8630cc98062daaf210b6c06d270f99c1edc5. Verified source files by Git blob SHA; all source/build/tests/CI/manual files matched archive; README and validation register had documented publication/test updates. GitHub CI run 50953482749 passed. Tag workflow run 50970883099 passed and remote v0.1.0 resolves to baseline commit. v0.2 builds on that source; no baseline history rewritten.

### Independent v0.2 review

Reviewer checked transfer direction, HIP function ABI, synchronization, memory ownership and exception cleanup, mock fidelity, CLI/JSON error semantics and timing interpretations. Confirmed hipMemcpyPeer signature and hipHostMallocPortable flag against published HIP API. Source-side mapping is intentional; hardware direction and actual route remain pending. Added explicit cleanup-error reporting and test injection, complementary poisoning to prevent false matches for one-byte transfers, and labeled mock HIP inventory. Mock synchronization is a no-op and cannot validate hardware scheduling. No physical performance is claimed.


## Chapter 8 — v0.3 distributed memory ownership

### Concept and scope

Represent one logical byte array as a list of nonempty device-local allocations. For example, a feasible 24 GiB request on two 16 GiB cards (with adequate current free memory and reserve) yields two 12 GiB logical shards:

```text
Logical byte offsets:  [0 ........... 12 GiB) [12 GiB ........ 24 GiB)
    owner:                    GPU 0                   GPU 1
    native address:         pointer A               pointer B
```

These pointers are independent HIP allocations. No universal pointer, PCIe BAR remapping, oversubscription, host spill, tensor layout, asynchronous queue or GPU-to-GPU transfer is introduced by the allocator. The v0.2 benchmark remains a separate command.

### Memory budget and placement

Use `hipMemGetInfo(size_t*, size_t*)` after selecting each HIP device. Free/total are runtime allocatable-byte observations, not immutable installed VRAM. Reference: [HIP memory API](https://rocm.docs.amd.com/projects/HIP/en/latest/doxygen/html/group___memory.html).
For selected device i, capacity is max(0, free_i - reserve). Reject malformed budgets, duplicate device indices, zero requests and insufficient capacity. Check the requested capacity via saturating subtraction rather than summing potentially overflowing 64-bit capacities. Default reserve is 512 MiB per selected GPU; it is not a guarantee against races.

Deterministic integer water-fill gives near-equal byte shares to unconstrained devices (one-byte rounding assigned in input order), removes capped devices, and redistributes remaining bytes. Allocation offsets are exact and contiguous in logical space. Each device has at most one shard per logical allocation. A device with no share is not allocated. The CLI rejects duplicate known BDFs, as separate logical devices may otherwise expose a shared physical budget; if a BDF is absent, the identity remains unverified.

A `plan_allocation()` result is a snapshot, not a reservation. `DistributedAllocation` validates the entire layout before any allocation, rechecks each device budget and uses the backend to allocate sequentially. Allocation cannot be guaranteed from the snapshot: other processes may allocate, and a device may not satisfy one large contiguous allocation.

### Ownership and failure

The abstract AllocationBackend must return a non-null, exclusively owned pointer or throw without transferring ownership. The RAII owner is noncopyable/nonmovable; backend must outlive it; the caller is responsible for synchronizing all work using the shards before closing. Backend operations/owner are not internally thread-safe. Only the live owner has ownership; borrowed DeviceShard pointers and references become invalid after close/destruction. Multiple independent owners may use one backend sequentially; each rechecks current capacity.

If allocation fails mid-transaction, previously acquired shards are released in reverse order and AllocationError carries the count and cleanup outcomes. Explicit close returns confirmed releases, failed/ambiguous releases and the first error code, then invalidates all borrowed handles. Failed frees are not retried because a runtime may report an error even after freeing a pointer; retrying could double-free. If cleanup is ambiguous, stop using the affected allocation and recover the process/context. Destructors perform best-effort cleanup without exposing errors; use explicit close for observability. Runtime errors from hipMalloc are treated as no ownership transferred, according to the backend contract; no attempt to free unspecified error-output pointers.

### CLI commissioning

1. Scan to identify HIP device indices and PCI BDF. Verify hardware and selected runtime.
2. Plan-only with a 24 GiB request and 1 GiB per-GPU reserve as an example; no allocation occurs. Adjust based on measured free bytes.
3. Commit a small 64 MiB total with explicit devices first. Confirm allocated_shards equals released_shards and cleanup_failures is zero. This is only a temporary allocate/free smoke test; it does not write/read memory, prove residency or measure physical VRAM bandwidth.
4. Increase requested size in controlled steps if required, leaving headroom for model KV cache, scratch buffers, display and competing applications. Do not use reserve zero for normal workloads.
5. Keep output with the v0.2 transfer results. Physical validation on target Mint system remains pending; mock capacities and CPU allocations do not describe real GPUs.

### Review evidence

Independent reviewer examined water-fill, overflow, plan validity, ownership, rollback, HIP memory ABI and cleanup semantics. Core planner tests exercise maximum uint64 request across capacities whose sum exceeds uint64. Mock HIP CLI tests cover asymmetric capacities, no-allocation plans, small commit, rollback, and combined rollback/cleanup errors. Corrected test expectations to count only confirmed releases; ambiguous free results are flagged separately. Synthetic HIP exposes CPU memory, not physical VRAM. This is a small, synchronous allocator foundation for v0.4, not an OS-level VRAM pool.

## Chapter 9 — v0.4 bounded asynchronous transfer engine

### Goals and state machine

The v0.3 allocator owns explicitly separate GPU-local allocations. v0.4 adds a transport state machine, preparing for compute/communication scheduling. The diagnostic HipAsyncBackend currently owns its own pair of test buffers. The generic AsyncBackend contract binds two buffers by logical offsets; adapting to persistent v0.3 allocations is future integration, not a claim of current allocator/transfer interoperation.

```text
staged slot: idle -> source pending (D2H) -> source event complete
          -> destination pending (H2D) -> destination event complete -> idle
peer slot:   idle -> peer pending (source stream) -> completion event -> idle
```

Each slot has a portable pinned host buffer, nonblocking streams/events owned by source and destination devices, and at most one active request. Multiple slots can be outstanding at once; pipeline submission/polling can allow D2H of one chunk and H2D of another to overlap. The actual degree of hardware concurrency depends on device copy engines, topology and HIP runtime. Do not claim physical overlap or speedup from queue occupancy.

### API and correctness

AsyncTransferEngine is a single-host-thread bounded queue. Source and destination logical offsets and length are checked without arithmetic overflow. Reject overlapping active destination ranges and invalid routes. A full queue returns nullopt; a closed queue throws. Each accepted request receives a monotonically increasing ticket. poll() observes ready events and advances only the relevant stage; wait_one() may block on an active event if poll yields no completed ticket. Completions are delivered exactly once in observed completion order, not necessarily submission order. Backend must outlive engine; do not access bound buffers externally while work is pending.

HIP ABI uses hipStreamCreateWithFlags(1), hipEventCreateWithFlags(2), hipMemcpyAsync, hipMemcpyPeerAsync and hipEventQuery/hipEventSynchronize. hipErrorNotReady (600) is pending, not error. Peer capability and source-side mapping are explicitly checked; unsupported peer is skipped, rather than silently rerouted. References: [HIP streams](https://rocm.docs.amd.com/projects/HIP/en/latest/doxygen/html/group___stream.html), [HIP events](https://rocm.docs.amd.com/projects/HIP/en/latest/doxygen/html/group___event.html), [HIP errors](https://rocm.docs.amd.com/projects/HIP/en/latest/reference/error_codes.html). Neither HIP API success nor event completion proves physical PCIe route.

Before enqueue, record potentially active resources even if event recording or copy enqueue fails. Failure closes the engine and drains any potentially submitted operations; close() is idempotent and cancels outstanding logical tickets (only submitted legs are drained). A drain failure means resources might still be referenced by DMA. In that case the HIP diagnostic intentionally does not free streams, pinned memory, device allocations or unload HIP and does not retry ambiguous cleanup; terminate/recover process/context. The same conservative no-retry policy applies to ambiguous resource destruction. This is a fail-stop safety boundary, acceptable for a short-lived CLI, not for a long-lived service; a recoverable context strategy must precede such integration.

### Measurement and physical commissioning

The smoke benchmark initializes source using offset-dependent bytes and poisons destination with their complement. It submits a whole payload as identity-offset chunks, with a partial tail allowed, and verifies every destination byte using pinned readback after confirmation. Timing begins after setup and ends after all completions observed; no warmup, includes host submit/poll/wait overhead, excludes initialization, final verification and cleanup. Effective decimal GB/s is payload / single-pipeline elapsed time; staged copies move payload twice physically. Rows with error, incomplete copies or bad integrity suppress throughput. Peak in-flight measures outstanding tickets only.

1. On Mint run scan; establish HIP device IDs and BDF, and run v0.2 synchronous transfer baseline. Do not force peer capability.
2. Run v0.4 staged with small bytes/chunks, check integrity and confirmed cleanup.
3. Compare slots 1, 2 and 4 at fixed payload/chunk, then peer if supported. Repeat and collect elapsed time, direction, link data and runtime versions. Measure actual concurrency/compute overlap separately in later scheduling experiments.
4. Retain physical results and runtime error states. The simulated deferred-copy fixture intentionally returns NotReady before completion; no hardware timing or residency is inferred.

### Independent review

Reviewed stream/event direction and ABI, partial enqueue/record error pathways, deferred copy fixture integrity, bounds/backpressure and teardown. Confirmed closed queue throws instead of silently accepting; mock corruption is injected on the final staged leg so two bit flips cannot cancel. Explicit fail-stop drain policy documented; quarantine avoids premature destruction at the cost of resource retention until process exit. No production-ready or physical hardware claim.
