#include "fabric/fabric.hpp"
#include <sstream>
#include <iomanip>
#include <set>
namespace fabric {
namespace {
std::string q(const std::string& s){
    std::ostringstream o;o << '"';
    for(unsigned char c:s){
        if(c=='"' || c=='\\')o << '\\' << c;
        else if(c<32)o << "\\u" << std::hex << std::setw(4) << std::setfill('0') << int(c) << std::dec;
        else o << c;
    }
    o << '"';return o.str();
}
std::string val(const std::string& s){return s.empty()?"null":q(s);}
std::string num(Bytes n){return n?std::to_string(*n):"null";}
std::string gib(Bytes n){if(!n)return "unknown";std::ostringstream o;o<<std::fixed<<std::setprecision(2)<<(*n/1073741824.0)<<" GiB";return o.str();}
std::string show(const std::string& s){return s.empty()?"unknown":s;}
std::string boolean(std::optional<bool> b){return b?(*b?"true":"false"):"null";}
}
std::string json(const Report& r){
    std::ostringstream o;
    o<<"{\n\"schema_version\":1,\"version\":\"0.2.0\",\"simulated\":"<<(r.simulated?"true":"false")
      <<",\n\"vulkan\":{\"status\":"<<q(r.vulkan.status)<<",\"devices\":[";
    bool first=true;
    for(auto& d:r.vulkan.devices){
        if(!first)o<<',';
        first=false;
        o<<"{\"name\":"<<q(d.name)<<",\"type\":"<<q(d.type)<<",\"bdf\":"<<val(d.bdf)
         <<",\"vendor_id\":"<<d.vendor<<",\"device_id\":"<<d.device<<",\"api\":"<<q(d.api)<<",\"driver_raw\":"<<q(d.driver)
         <<",\"device_local_heap_bytes\":"<<num(d.local_heap)<<",\"budget_bytes\":"<<num(d.budget)<<",\"usage_bytes\":"<<num(d.usage)<<"}";
    }
    o<<"]},\n\"pci_status\":"<<q(r.pci_status)<<",\"pci\":[";first=true;
    for(auto& d:r.pci){
        if(!first)o<<',';
        first=false;
        o<<"{\"bdf\":"<<q(d.bdf)<<",\"vendor\":"<<val(d.vendor)<<",\"device\":"<<val(d.device)<<",\"driver\":"<<val(d.driver)
         <<",\"link\":"<<val(d.link)<<",\"max_link\":"<<val(d.max_link)<<",\"numa\":"<<val(d.numa)<<",\"iommu_group\":"<<val(d.iommu)
         <<",\"vram_bytes\":"<<num(d.vram)<<",\"vram_used_bytes\":"<<num(d.used)<<",\"path\":[";
        for(std::size_t i=0;i<d.path.size();++i){if(i)o<<',';o<<q(d.path[i]);}
        o<<"]}";
    }
    o<<"],\n\"topology_pairs\":[";first=true;
    for(std::size_t i=0;i<r.pci.size();++i)for(std::size_t j=i+1;j<r.pci.size();++j){
        if(!first)o<<',';
        first=false;
        o<<"{\"a\":"<<q(r.pci[i].bdf)<<",\"b\":"<<q(r.pci[j].bdf)<<",\"common_pci_ancestor\":"<<val(common_bridge(r.pci[i],r.pci[j]))
         <<",\"p2p_validated\":false}";
    }
    o<<"],\n\"hip\":{\"status\":"<<q(r.hip.status)<<",\"device_bdfs\":[";
    for(std::size_t i=0;i<r.hip.devices.size();++i){if(i)o<<',';o<<val(r.hip.devices[i]);}
    o<<"],\"peer_capability\":[";
    for(std::size_t i=0;i<r.hip.peer.size();++i){if(i)o<<',';o<<'[';for(std::size_t j=0;j<r.hip.peer[i].size();++j){if(j)o<<',';o<<boolean(r.hip.peer[i][j]);}o<<']';}
    o<<"]},\n\"physical_p2p_tested\":false\n}\n";return o.str();
}
std::string human(const Report& r){
    std::ostringstream o;o<<"OpenGPU Fabric 0.2.0"<<(r.simulated?" [SIMULATED PCI FIXTURE]":" [live inventory]")<<"\nVulkan: "<<r.vulkan.status<<'\n';
    std::set<std::string> counted;std::uint64_t sum=0;
    for(auto& d:r.vulkan.devices){
        o<<"  "<<d.name<<" ("<<d.type<<", "<<show(d.bdf)<<") Vulkan "<<d.api
         <<"\n    Local heaps "<<gib(d.local_heap)<<" | budget "<<gib(d.budget)<<" | usage "<<gib(d.usage)<<'\n';
        if(d.discrete && !d.bdf.empty() && d.local_heap && counted.insert(d.bdf).second)sum+=*d.local_heap;
    }
    o<<"Identified discrete GPU local heaps (not pooled): "<<gib(sum)<<"\nPCI inventory: "<<show(r.pci_status)<<"\nPCI display-class devices: "<<r.pci.size()<<'\n';
    for(auto& d:r.pci){
        o<<"  "<<d.bdf<<" "<<show(d.vendor)<<":"<<show(d.device)<<" driver "<<show(d.driver)
         <<"\n    Link "<<show(d.link)<<" (max "<<show(d.max_link)<<") NUMA "<<show(d.numa)<<" IOMMU group "<<show(d.iommu)
         <<"\n    sysfs VRAM "<<gib(d.vram)<<" | used "<<gib(d.used)<<"\n    Path:";
        for(auto& p:d.path)o<<" "<<p;
        o<<'\n';
    }
    for(std::size_t i=0;i<r.pci.size();++i)for(std::size_t j=i+1;j<r.pci.size();++j)
        o<<"  Pair "<<r.pci[i].bdf<<" / "<<r.pci[j].bdf<<" common PCI ancestor: "<<show(common_bridge(r.pci[i],r.pci[j]))<<" (not P2P proof)\n";
    o<<"HIP: "<<r.hip.status<<'\n';
    for(std::size_t i=0;i<r.hip.devices.size();++i)o<<"  HIP "<<i<<": "<<show(r.hip.devices[i])<<'\n';
    for(std::size_t i=0;i<r.hip.peer.size();++i)for(std::size_t j=0;j<r.hip.peer[i].size();++j)if(i!=j)o<<"  HIP "<<i<<" -> "<<j<<": "<<boolean(r.hip.peer[i][j])<<'\n';
    o<<"Physical P2P transfer test: NOT PERFORMED\n";return o.str();
}
}
