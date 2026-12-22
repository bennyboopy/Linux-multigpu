# Validation Register — R0.1.0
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
| V13 | GitHub source publication and CI | CI result pending | Repository supplied by owner: bennyboopy/Linux-multigpu; CI matrix is included. Remote CI and physical GPU testing are separate. |

## Physical evidence collection template

- Date, Mint version, kernel, Mesa/ICD, HIP version (if applicable)
- GPU count, model, BDF, link width/speed, device-local heap, sysfs VRAM
- PCI topology, IOMMU group, peer matrix from HIP when available
- Attach JSON scan, lspci -tv, vulkaninfo --summary. Redact local hostnames if sharing.
- Compare one GPU and dual GPU; classify unsupported, unavailable, capability reported, measured separately.
