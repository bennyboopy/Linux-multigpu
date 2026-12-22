#include "fabric/fabric.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <regex>
namespace fabric {
namespace fs = std::filesystem;
static std::string read(const fs::path& p) {
    std::ifstream f(p); std::string s; std::getline(f,s);
    while (!s.empty() && (s.back()=='\r' || s.back()==' ' || s.back()=='\t')) s.pop_back();
    return s;
}
static Bytes number(const fs::path& p) {
    auto s=read(p); std::uint64_t n{};
    auto [end,err]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(err!=std::errc{} || end!=s.data()+s.size()) return {};
    return n;
}
static std::string linkname(const fs::path& p) {
    std::error_code ec; auto target=fs::read_symlink(p,ec);
    return ec ? "" : target.filename().string();
}
static std::string linkrate(const fs::path& p, const std::string& prefix) {
    auto speed=read(p/(prefix+"_link_speed")), width=read(p/(prefix+"_link_width"));
    return speed.empty() || width.empty() ? "" : speed+" x"+width;
}
std::vector<Pci> scan_pci(const fs::path& root) {
    std::vector<Pci> out; std::error_code ec;
    const std::regex bdf("[0-9a-fA-F]{4,8}:[0-9a-fA-F]{2}:[0-9a-fA-F]{2}\\.[0-7]");
    for(fs::directory_iterator it(root,ec),end; !ec && it!=end; it.increment(ec)) {
        auto p=it->path(); auto cls=read(p/"class");
        if(!cls.starts_with("0x03") || !std::regex_match(p.filename().string(),bdf)) continue;
        Pci d; d.bdf=p.filename(); d.vendor=read(p/"vendor"); d.device=read(p/"device");
        d.driver=linkname(p/"driver"); d.iommu=linkname(p/"iommu_group");
        d.link=linkrate(p,"current"); d.max_link=linkrate(p,"max"); d.numa=read(p/"numa_node");
        d.vram=number(p/"mem_info_vram_total"); d.used=number(p/"mem_info_vram_used");
        std::error_code ce; auto resolved=fs::canonical(p,ce);
        if(!ce) for(const auto& part:resolved) if(std::regex_match(part.string(),bdf)) d.path.push_back(part.string());
        out.push_back(std::move(d));
    }
    if(ec) throw fs::filesystem_error("PCI inventory",root,ec);
    std::sort(out.begin(),out.end(),[](auto& a,auto& b){return a.bdf<b.bdf;});
    return out;
}
std::string common_bridge(const Pci& a, const Pci& b) {
    std::string shared;
    for(std::size_t i=0;i<a.path.size() && i<b.path.size();++i) {
        if(a.path[i]!=b.path[i] || a.path[i]==a.bdf || b.path[i]==b.bdf) break;
        shared=a.path[i];
    }
    return shared;
}
}
