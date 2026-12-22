# OpenGPU Fabric — Engineering Manual
Revision 0.1.0 | 2026-12-21 | Living project reference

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

C++20 static library plus CLI. No sysfs writes, PCI configuration writes, kernel module install, firmware changes, privileged device operations, or IOMMU/ACS changes. HIP probes invoke existing runtime APIs only. Optional runtime libraries use normal Linux dynamic-linker search rules; use a trusted environment / LD_LIBRARY_PATH. Mock HIP lives only under the test build directory.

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
