#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>
namespace fabric {
using Bytes = std::optional<std::uint64_t>;
struct Pci {
    std::string bdf, vendor, device, driver, link, max_link, numa, iommu;
    std::vector<std::string> path;
    Bytes vram, used;
};
struct Gpu {
    std::string name, type, bdf, api, driver;
    std::uint32_t vendor{}, device{};
    Bytes local_heap, budget, usage;
    bool discrete{};
};
struct Vulkan {
    std::string status;
    std::vector<Gpu> devices;
};
struct Hip {
    std::string status;
    std::vector<std::string> devices;
    std::vector<std::vector<std::optional<bool>>> peer;
};
struct Report {
    Vulkan vulkan;
    Hip hip;
    std::vector<Pci> pci;
    std::string pci_status;
    bool simulated{};
};
std::vector<Pci> scan_pci(const std::filesystem::path& root);
Vulkan probe_vulkan();
Hip probe_hip();
std::string common_bridge(const Pci&, const Pci&);
std::string json(const Report&);
std::string human(const Report&);
}
