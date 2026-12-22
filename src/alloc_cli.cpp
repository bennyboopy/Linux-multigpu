#include "fabric/allocator.hpp"
#include <charconv>
#include <dlfcn.h>
#include <iostream>
#include <limits>
#include <set>
#include <string_view>
namespace fabric {
namespace {
constexpr std::uint64_t default_reserve=512ULL*1024*1024;
struct Options {
    std::uint64_t bytes=0,reserve=default_reserve;
    std::vector<int> devices;
    bool commit=false,json=false;
};
std::uint64_t number(std::string_view s,std::uint64_t maximum=std::numeric_limits<std::uint64_t>::max()){
    std::uint64_t n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||ec!=std::errc{}||end!=s.data()+s.size()||n>maximum)
        throw std::invalid_argument("invalid numeric argument");
    return n;
}
Options parse(int argc,char** argv){
    Options o;
    std::set<std::string> flags;
    for(int i=2;i<argc;++i){
        std::string_view a=argv[i];
        if(!flags.insert(std::string(a)).second)throw std::invalid_argument("duplicate option: "+std::string(a));
        auto next=[&](){if(++i>=argc)throw std::invalid_argument("missing value for "+std::string(a));return std::string_view(argv[i]);};
        if(a=="--bytes")o.bytes=number(next());
        else if(a=="--reserve")o.reserve=number(next());
        else if(a=="--devices"){
            auto s=next();std::set<int> seen;
            for(;;){
                auto pos=s.find(',');auto d=static_cast<int>(number(s.substr(0,pos),1023));
                if(!seen.insert(d).second)throw std::invalid_argument("duplicate GPU index");
                o.devices.push_back(d);
                if(pos==std::string_view::npos)break;
                s.remove_prefix(pos+1);
            }
        }else if(a=="--commit")o.commit=true;
        else if(a=="--json")o.json=true;
        else throw std::invalid_argument("unknown allocation option: "+std::string(a));
    }
    if(!o.bytes)throw std::invalid_argument("--bytes must be positive");
    if(o.commit&&o.devices.empty())throw std::invalid_argument("--commit requires explicit --devices");
    return o;
}
struct Library {
    void* handle=nullptr;
    Library(){for(auto name:{"libamdhip64.so","libamdhip64.so.7","libamdhip64.so.6","libamdhip64.so.5"})if((handle=dlopen(name,RTLD_NOW|RTLD_LOCAL)))break;}
    ~Library(){if(handle)dlclose(handle);}
    Library(const Library&)=delete;
    Library& operator=(const Library&)=delete;
    template<class T>T symbol(const char* name)const{return reinterpret_cast<T>(handle?dlsym(handle,name):nullptr);}
};
void check(int rc,const char* operation){
    if(rc)throw std::runtime_error(std::string(operation)+" failed (HIP "+std::to_string(rc)+")");
}
class HipBackend final : public AllocationBackend {
    Library lib_;
    int(*count_)(int*)=lib_.symbol<decltype(count_)>("hipGetDeviceCount");
    int(*set_)(int)=lib_.symbol<decltype(set_)>("hipSetDevice");
    int(*info_)(std::size_t*,std::size_t*)=lib_.symbol<decltype(info_)>("hipMemGetInfo");
    int(*alloc_)(void**,std::size_t)=lib_.symbol<decltype(alloc_)>("hipMalloc");
    int(*free_)(void*)=lib_.symbol<decltype(free_)>("hipFree");
    int(*bdf_)(char*,int,int)=lib_.symbol<decltype(bdf_)>("hipDeviceGetPCIBusId");
public:
    bool synthetic()const{return lib_.symbol<void*>("fabric_mock_hip_marker")!=nullptr;}
    int count(){
        if(!count_||!set_||!info_)throw std::runtime_error("HIP memory-query runtime unavailable");
        int n=0;check(count_(&n),"hipGetDeviceCount");
        if(n<=0||n>1024)throw std::runtime_error("no valid HIP GPU inventory");
        return n;
    }
    bool allocation_ready()const{return alloc_&&free_;}
    std::string bdf(int d)const{
        char text[64]{};
        if(!bdf_||bdf_(text,sizeof(text),d))return "";
        text[63]=0;return text;
    }
    DeviceBudget budget(int d)override{
        check(set_(d),"hipSetDevice");
        std::size_t free=0,total=0;check(info_(&free,&total),"hipMemGetInfo");
        return {d,free,total};
    }
    void* allocate(int d,std::uint64_t bytes)override{
        if(!allocation_ready()||!bytes||bytes>std::numeric_limits<std::size_t>::max())
            throw std::runtime_error("HIP allocation unavailable or size not representable");
        check(set_(d),"hipSetDevice");
        void* p=nullptr;check(alloc_(&p,static_cast<std::size_t>(bytes)),"hipMalloc");
        return p;
    }
    int release(int d,void* p)noexcept override{
        if(!free_||!set_)return -1;
        auto rc=set_(d);return rc?rc:free_(p);
    }
};
struct Row {DeviceBudget budget;std::string bdf;};
struct Outcome{
    std::string status="ok",detail;
    std::vector<Row> budgets;
    AllocationPlan plan{};
    std::size_t allocated=0;
    CleanupReport cleanup{};
};
std::string quote(std::string_view s){
    std::string out="\"";
    for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32||c>=127)out+='?';else out+=c;}
    return out+'"';
}
void report(const Options& o,const Outcome& r,bool synthetic){
    if(o.json){
        std::cout<<"{\"schema_version\":1,\"version\":\"0.4.0\",\"synthetic\":"<<(synthetic?"true":"false")
                 <<",\"mode\":"<<quote(o.commit?"commit":"plan")<<",\"status\":"<<quote(r.status)
                 <<",\"requested_bytes\":"<<o.bytes<<",\"reserve_bytes\":"<<o.reserve<<",\"budgets\":[";
        bool first=true;
        for(const auto& row:r.budgets){
            if(!first)std::cout<<',';
            first=false;
            std::cout<<"{\"device\":"<<row.budget.device<<",\"free_bytes\":"<<row.budget.free_bytes<<",\"total_bytes\":"<<row.budget.total_bytes<<",\"bdf\":"<<(row.bdf.empty()?"null":quote(row.bdf))<<'}';
        }
        first=true;std::cout<<"],\"shards\":[";
        for(const auto& s:r.plan.shards){
            if(!first)std::cout<<',';
            first=false;
            std::cout<<"{\"device\":"<<s.device<<",\"offset\":"<<s.offset<<",\"bytes\":"<<s.bytes<<'}';
        }
        std::cout<<"],\"allocated_shards\":"<<r.allocated<<",\"released_shards\":"<<r.cleanup.released
                 <<",\"cleanup_failures\":"<<r.cleanup.failed<<",\"first_cleanup_error\":"<<r.cleanup.first_error
                 <<",\"contiguous_address_space\":false,\"detail\":"<<quote(r.detail)<<"}\n";
    }else{
        std::cout<<"OpenGPU Fabric 0.4.0 "<<(synthetic?"SYNTHETIC HIP MOCK (NOT HARDWARE)":"HIP memory snapshot")<<"\n"
                 <<(o.commit?"Allocate/release":"Plan only")<<": "<<r.status<<" | "<<o.bytes<<" bytes requested, "<<o.reserve<<" bytes reserve per GPU\n";
        for(const auto& row:r.budgets)std::cout<<"GPU "<<row.budget.device<<" ("<<row.bdf<<") free "<<row.budget.free_bytes<<" / "<<row.budget.total_bytes<<" bytes\n";
        for(const auto& s:r.plan.shards)std::cout<<"  GPU "<<s.device<<": logical offset "<<s.offset<<", "<<s.bytes<<" bytes\n";
        std::cout<<"Separate device-local shards; no contiguous address space.\n"
                 <<"Allocated "<<r.allocated<<", released "<<r.cleanup.released<<", cleanup failures "<<r.cleanup.failed<<"\n";
        if(!r.detail.empty())std::cout<<r.detail<<'\n';
    }
}
}
int allocation_cli(int argc,char** argv){
    Options o;
    try{o=parse(argc,argv);}catch(const std::invalid_argument& e){std::cerr<<e.what()<<'\n';return 2;}
    HipBackend backend;
    Outcome r;
    try{
        int n=backend.count();
        if(o.devices.empty())for(int i=0;i<n;++i)o.devices.push_back(i);
        std::vector<DeviceBudget> budgets;
        std::set<std::string> bdfs;
        for(int d:o.devices){
            if(d>=n)throw std::runtime_error("requested HIP device unavailable; use fabricctl scan");
            const auto b=backend.budget(d);
            const auto bdf=backend.bdf(d);
            if(!bdf.empty()&&!bdfs.insert(bdf).second)throw std::runtime_error("duplicate physical PCI identity; cannot assume independent memory budgets");
            budgets.push_back(b);r.budgets.push_back({b,bdf});
        }
        r.plan=plan_allocation(o.bytes,o.reserve,budgets);
        if(o.commit){
            if(!backend.allocation_ready())throw std::runtime_error("HIP allocation symbols unavailable");
            DistributedAllocation memory(backend,r.plan);
            r.allocated=memory.shards().size();
            r.cleanup=memory.close();
            if(r.cleanup.failed){r.status="error";r.detail="HIP allocation cleanup failed; failed frees have ambiguous ownership";}
            else r.detail="Allocated and released device-local shards; no GPU workload or memory integrity test performed.";
        }else r.detail="Planning snapshot only; no VRAM allocated.";
    }catch(const AllocationError& e){
        r.status="error";r.detail=e.what();r.allocated=e.allocated;r.cleanup=e.cleanup;
        if(r.cleanup.failed)r.detail+="; rollback release failed or ambiguous";
    }catch(const std::exception& e){r.status="error";r.detail=e.what();}
    report(o,r,backend.synthetic());
    return r.status=="ok"?0:1;
}
}
