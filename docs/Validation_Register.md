# Validation Register — R0.4.0
2026-12-21

| ID | Evidence / test | Status | Details |
|---|---|---|---|
| V01 | C++20 direct compile, native Vulkan | PASS (build only) | g++ -Wall -Wextra -Wpedantic -Werror; official v1.3.280 headers from temporary directory and system libvulkan.so.1 |
| V02 | Direct compile, Vulkan disabled | PASS | Same compiler flags, no Vulkan dependencies |
| V03 | CLI fixture Python suite, both binaries | PASS (simulated) | Tests version, options, 2 GPU classes + audio exclusion, x16/x4, VRAM parse, missing fields, bridge path, empty/missing roots, JSON |
| V04 | Mock HIP ABI | PASS (synthetic) | Runtime library deliberately simulated; directed true/false/null plus failed BDF. No hardware claims. |
| V05 | Native loader failure path | PASS (environment limitation) | vkCreateInstance returned -9; no usable ICD. Report captured failure; no GPU enumerated |
| V06 | Live PCI absence path | PASS (environment limitation) | /sys/bus/pci/devices unavailable; status reports failure rather than inventing hardware |
| V07 | CMake / CTest on development Linux host | PASS (3/3 per variant) | 2026-12-22; CMake 4.5.1, GNU 14.2, Vulkan ON and OFF; tests use fixtures, synthetic HIP, and an inventory smoke check. Native Vulkan failed to create an instance (-9, no usable ICD); PCI sysfs was absent. Mint hardware testing remains pending. |
| V08 | Actual RX 6800 Vulkan enumeration | PENDING | Requires physical Mint target |
| V09 | Actual HIP enumeration / peer matrix | PENDING | Requires compatible runtime and real GPUs |
| V10 | Real P2P throughput, latency, integrity | NOT IMPLEMENTED | v0.2 scope |
| V11 | Multi-GPU distributed memory/inference | NOT IMPLEMENTED | Subsequent versions |
| V12 | Independent source review | COMPLETE | Findings incorporated or documented in engineering manual |
| V13 | GitHub v0.1 publication and CI | PASS | All 20 files verified: 18 archive-identical, README and register publication/test updates. Run 50953482749 success. Tag v0.1.0 confirmed at 696e8630cc98062daaf210b6c06d270f99c1edc5. |

## Physical evidence collection template

- Date, Mint version, kernel, Mesa/ICD, HIP version (if applicable)
- GPU count, model, BDF, link width/speed, device-local heap, sysfs VRAM
- PCI topology, IOMMU group, peer matrix from HIP when available
- Attach JSON scan, lspci -tv, vulkaninfo --summary. Redact local hostnames if sharing.
- Compare one GPU and dual GPU; classify unsupported, unavailable, capability reported, measured separately.

## v0.2 evidence register — 2026-12-22

| ID | Evidence / test | Status | Details |
|---|---|---|---|
| B01 | Direct C++20 fallback build | PASS | g++ -Wall -Wextra -Wpedantic -Werror; no Vulkan headers in current shell |
| B02 | Existing inventory and HIP tests | PASS (synthetic) | PCI fixture and synthetic HIP discovery |
| B03 | Transfer mock: sizes/directions/modes | PASS (synthetic) | CPU-backed HIP ABI; owner validation, staged and peer, reverse unsupported path, bounds, byte integrity |
| B04 | Corruption, HIP API and cleanup failure injection | PASS (synthetic) | Nonzero exit, no throughput published for invalid row |
| B05 | v0.2 GitHub CI | PASS (software/fixture only) | Run 50971446339; Vulkan ON and OFF matrix completed successfully, including synthetic benchmark. No physical GPU measurements. |
| B06 | Dual physical RX 6800 pinned staging | PENDING | Requires HIP-compatible system and two devices |
| B07 | Physical HIP peer API / route proof | PENDING | Peer access may be unavailable; HIP API success does not prove PCIe route |
| B08 | Inference speedup and shared VRAM | NOT IMPLEMENTED | Future releases |

Independent v0.2 review completed; findings addressed or recorded in Engineering Manual Chapter 7.

## v0.3 evidence register — 2026-12-22

| ID | Evidence / test | Status | Details |
|---|---|---|---|
| A01 | C++20 fallback compile | PASS | g++ -Wall -Wextra -Wpedantic -Werror |
| A02 | Core planner / ownership tests | PASS (software) | Balanced/capped/overflow/invalid layouts, stale budget, rollback, ownership, idempotent close, destructor and cleanup failure |
| A03 | Synthetic HIP allocation CLI | PASS (synthetic) | Distinct capacities, 64-bit plan, insufficient budget, invalid targets, small commit, allocation and rollback failure, ambiguous cleanup |
| A04 | Prior inventory and transfer regression | PASS (synthetic) | All v0.1/v0.2 fixture and transfer tests re-run; no physical GPU claims |
| A05 | Independent code review | COMPLETE | Corrected cleanup-counter assertions; documented ambiguous ownership and backend constraints |
| A06 | GitHub Actions v0.3 matrix | PASS | Run 51161541190 completed successfully (both variants). Local non-Vulkan compile and synthetic tests also passed. |
| A07 | Physical RX 6800 allocation | PENDING | Needs compatible HIP runtime and real hardware |
| A08 | Distributed CUDA/HIP/Vulkan pointer space, workload or inference | NOT IMPLEMENTED | Explicit independent HIP allocations only; model partitioning and scheduling in future |

Live development-shell check: HIP runtime count returned error 100 (no visible device); allocation command emitted an error report with zero allocated shards. No physical GPU used.

## v0.4 evidence register — 2026-12-22

| ID | Evidence / test | Status | Details |
|---|---|---|---|
| T01 | Direct fallback C++20 compile | PASS | -Wall -Wextra -Wpedantic -Werror |
| T02 | Bounded queue core tests | PASS (software) | Deferred stages, out-of-order tickets, slot reuse, overlap/bounds, close, enqueue failure and failed drain |
| T03 | Deferred HIP mock staged and peer | PASS (synthetic) | Separate stream/event ownership, odd-sized payload and tail, three in-flight chunks, full integrity verification |
| T04 | Injected async failures/corruption | PASS (synthetic) | Enqueue, event recording/query, drain and integrity failure; no throughput on invalid row |
| T05 | v0.1–v0.3 regressions | PASS (synthetic) | Discovery, benchmark, planner and allocation tests |
| T06 | Independent review | COMPLETE | Ambiguous drain/cleanup quarantine; no resource reuse until confirmed event, documentation updated |
| T07 | GitHub CI v0.4 | PARTIAL PASS / IN PROGRESS | Run 51164580164: Vulkan ON passed; Vulkan OFF still installing dependencies at last check. Direct fallback compile and tests passed locally. |
| T08 | Physical async performance | PENDING | Requires physical dual GPU HIP-compatible Mint setup |
| T09 | Compute overlap, persistent allocator integration, actual PCIe routing | NOT IMPLEMENTED / UNVERIFIED | Later milestones; no claimed acceleration |
