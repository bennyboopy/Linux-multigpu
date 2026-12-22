#include "fabric/fabric.hpp"
#ifdef FABRIC_VULKAN
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstring>
#include <cstdio>
namespace fabric {
namespace {
std::string version(std::uint32_t v) {
    return std::to_string(VK_VERSION_MAJOR(v))+"."+std::to_string(VK_VERSION_MINOR(v))+"."+std::to_string(VK_VERSION_PATCH(v));
}
struct Instance {
    VkInstance value{VK_NULL_HANDLE};
    ~Instance(){if(value) vkDestroyInstance(value,nullptr);}
};
}
Vulkan probe_vulkan(){
    Vulkan result;
    std::uint32_t supported=VK_API_VERSION_1_0;
    auto enumVersion=reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(nullptr,"vkEnumerateInstanceVersion"));
    if(enumVersion && enumVersion(&supported)!=VK_SUCCESS) {result.status="loader version query failed";return result;}
    if(supported<VK_API_VERSION_1_1){result.status="Vulkan 1.1 required";return result;}
    VkApplicationInfo app{}; app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO; app.pApplicationName="OpenGPU Fabric"; app.apiVersion=VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{}; ci.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ci.pApplicationInfo=&app;
    Instance inst;
    auto rc=vkCreateInstance(&ci,nullptr,&inst.value);
    if(rc!=VK_SUCCESS){result.status="vkCreateInstance failed: "+std::to_string(rc);return result;}
    std::uint32_t count=0;
    rc=vkEnumeratePhysicalDevices(inst.value,&count,nullptr);
    if(rc!=VK_SUCCESS){result.status="device count failed: "+std::to_string(rc);return result;}
    std::vector<VkPhysicalDevice> devices(count);
    if(count){
        rc=vkEnumeratePhysicalDevices(inst.value,&count,devices.data());
        if(rc!=VK_SUCCESS){result.status="device enumeration failed: "+std::to_string(rc);return result;}
        devices.resize(count);
    }
    for(auto dev:devices){
        VkPhysicalDeviceProperties basic{}; vkGetPhysicalDeviceProperties(dev,&basic);
        std::uint32_t n=0;
        auto er=vkEnumerateDeviceExtensionProperties(dev,nullptr,&n,nullptr);
        std::vector<VkExtensionProperties> extensions(n);
        if(er==VK_SUCCESS && n) er=vkEnumerateDeviceExtensionProperties(dev,nullptr,&n,extensions.data());
        if(er!=VK_SUCCESS) extensions.clear(); else extensions.resize(n);
        auto has=[&](const char* name){return std::any_of(extensions.begin(),extensions.end(),[&](auto& e){return std::strcmp(e.extensionName,name)==0;});};
        Gpu d; d.name=basic.deviceName; d.vendor=basic.vendorID; d.device=basic.deviceID; d.api=version(basic.apiVersion);
        d.driver=std::to_string(basic.driverVersion); d.discrete=basic.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        switch(basic.deviceType){
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:d.type="discrete";break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:d.type="integrated";break;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:d.type="cpu";break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:d.type="virtual";break;
            default:d.type="other";
        }
        bool extended=basic.apiVersion>=VK_API_VERSION_1_1;
        if(extended && has(VK_EXT_PCI_BUS_INFO_EXTENSION_NAME)){
            VkPhysicalDevicePCIBusInfoPropertiesEXT pci{}; pci.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
            VkPhysicalDeviceProperties2 props{}; props.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2; props.pNext=&pci;
            vkGetPhysicalDeviceProperties2(dev,&props);
            char bdf[32]{}; std::snprintf(bdf,sizeof(bdf),"%04x:%02x:%02x.%x",pci.pciDomain,pci.pciBus,pci.pciDevice,pci.pciFunction);
            d.bdf=bdf;
        }
        VkPhysicalDeviceMemoryProperties mem{};
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{}; budget.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        bool hasBudget=extended && has(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        if(hasBudget){
            VkPhysicalDeviceMemoryProperties2 props{}; props.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2; props.pNext=&budget;
            vkGetPhysicalDeviceMemoryProperties2(dev,&props); mem=props.memoryProperties;
        } else vkGetPhysicalDeviceMemoryProperties(dev,&mem);
        std::uint64_t total=0,b=0,u=0;
        for(std::uint32_t i=0;i<mem.memoryHeapCount;++i)
            if(mem.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT){
                total+=mem.memoryHeaps[i].size;
                if(hasBudget){b+=budget.heapBudget[i];u+=budget.heapUsage[i];}
            }
        d.local_heap=total; if(hasBudget){d.budget=b;d.usage=u;}
        result.devices.push_back(std::move(d));
    }
    result.status="ok";return result;
}
}
#else
namespace fabric { Vulkan probe_vulkan(){return {"not built (Vulkan development files missing or disabled)",{}};} }
#endif
