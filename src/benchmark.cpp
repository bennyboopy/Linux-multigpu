#include "fabric/benchmark.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace fabric {
namespace {
constexpr int h2d=1,d2h=2; // hipMemcpyKind values
constexpr std::size_t max_bytes=256ULL*1024*1024;
struct Options {
    int src=0,dst=1,iterations=5;
    bool reverse=false,json=false;
    std::string mode="both";
    std::vector<std::size_t> sizes{4096,1048576,67108864};
};
struct Result {
    int src,dst;
    std::size_t bytes;
    std::string mode,status="ok",detail;
    std::vector<double> us;
    int verified=0;
};
std::uint64_t integer(std::string_view v,std::uint64_t max){
    std::uint64_t n=0; auto [end,ec]=std::from_chars(v.data(),v.data()+v.size(),n);
    if(v.empty()||ec!=std::errc{}||end!=v.data()+v.size()||n>max)throw std::invalid_argument("invalid numeric argument");
    return n;
}
Options parse(int argc,char** argv){
    Options o;
    for(int i=2;i<argc;++i){
        std::string_view a=argv[i];
        auto next=[&](){if(++i>=argc)throw std::invalid_argument("missing argument for "+std::string(a));return std::string_view(argv[i]);};
        if(a=="--src")o.src=static_cast<int>(integer(next(),1023));
        else if(a=="--dst")o.dst=static_cast<int>(integer(next(),1023));
        else if(a=="--iterations")o.iterations=static_cast<int>(integer(next(),100));
        else if(a=="--mode")o.mode=next();
        else if(a=="--sizes"){
            auto s=next();o.sizes.clear();
            for(;;){auto pos=s.find(',');auto n=integer(s.substr(0,pos),max_bytes);if(!n)throw std::invalid_argument("size must be positive");
                o.sizes.push_back(n);if(o.sizes.size()>16)throw std::invalid_argument("at most 16 sizes");
                if(pos==std::string_view::npos)break;
                s.remove_prefix(pos+1);
            }
        }else if(a=="--reverse")o.reverse=true;
        else if(a=="--json")o.json=true;
        else throw std::invalid_argument("unknown benchmark option: "+std::string(a));
    }
    if(o.src==o.dst||!o.iterations||(o.mode!="both"&&o.mode!="staged"&&o.mode!="peer"))
        throw std::invalid_argument("distinct GPU indices, positive iterations and mode staged|peer|both required");
    return o;
}
struct Library {
    void* handle=nullptr;
    Library(){for(auto name:{"libamdhip64.so","libamdhip64.so.7","libamdhip64.so.6","libamdhip64.so.5"})if((handle=dlopen(name,RTLD_NOW|RTLD_LOCAL)))break;}
    ~Library(){if(handle)dlclose(handle);}
    Library(const Library&)=delete; Library& operator=(const Library&)=delete;
    template<class T>T symbol(const char* name)const{return reinterpret_cast<T>(handle?dlsym(handle,name):nullptr);}
};
struct Api {
    Library lib;
    int(*count)(int*)=lib.symbol<decltype(count)>("hipGetDeviceCount");
    int(*set)(int)=lib.symbol<decltype(set)>("hipSetDevice");
    int(*sync)()=lib.symbol<decltype(sync)>("hipDeviceSynchronize");
    int(*alloc)(void**,std::size_t)=lib.symbol<decltype(alloc)>("hipMalloc");
    int(*free)(void*)=lib.symbol<decltype(free)>("hipFree");
    int(*host_alloc)(void**,std::size_t,unsigned)=lib.symbol<decltype(host_alloc)>("hipHostMalloc");
    int(*host_free)(void*)=lib.symbol<decltype(host_free)>("hipHostFree");
    int(*copy)(void*,const void*,std::size_t,int)=lib.symbol<decltype(copy)>("hipMemcpy");
    int(*fill)(void*,int,std::size_t)=lib.symbol<decltype(fill)>("hipMemset");
    int(*can)(int*,int,int)=lib.symbol<decltype(can)>("hipDeviceCanAccessPeer");
    int(*enable)(int,unsigned)=lib.symbol<decltype(enable)>("hipDeviceEnablePeerAccess");
    int(*disable)(int)=lib.symbol<decltype(disable)>("hipDeviceDisablePeerAccess");
    int(*peer_copy)(void*,int,const void*,int,std::size_t)=lib.symbol<decltype(peer_copy)>("hipMemcpyPeer");
    int(*bdf)(char*,int,int)=lib.symbol<decltype(bdf)>("hipDeviceGetPCIBusId");
    bool synthetic=lib.symbol<void*>("fabric_mock_hip_marker")!=nullptr;
    bool ready()const{return count&&set&&sync&&alloc&&free&&host_alloc&&host_free&&copy&&fill;}
};
void checked(int rc,const char* op){if(rc)throw std::runtime_error(std::string(op)+" failed (HIP "+std::to_string(rc)+")");}
struct Cleanup { int rc=0; void record(int value){if(value&&!rc)rc=value;} };
struct Memory {
    Api& a; Cleanup& cleanup; void* p=nullptr; int device;
    Memory(Api& a_,Cleanup& c,int d,std::size_t size):a(a_),cleanup(c),device(d){
        if(d<0)checked(a.host_alloc(&p,size,1),"hipHostMalloc");
        else{checked(a.set(d),"hipSetDevice");checked(a.alloc(&p,size),"hipMalloc");}
    }
    ~Memory(){if(p){if(device<0)cleanup.record(a.host_free(p));else{int rc=a.set(device);cleanup.record(rc);if(!rc)cleanup.record(a.free(p));}}}
    Memory(const Memory&)=delete; Memory& operator=(const Memory&)=delete;
};
struct Peer {
    Api& a; Cleanup& cleanup; int src,dst;bool enabled=false;
    Peer(Api& a_,Cleanup& c,int s,int d):a(a_),cleanup(c),src(s),dst(d){}
    ~Peer(){if(enabled){int rc=a.set(src);cleanup.record(rc);if(!rc)cleanup.record(a.disable(dst));}}
};
void select(Api& a,int d){checked(a.set(d),"hipSetDevice");}
void sync(Api& a){checked(a.sync(),"hipDeviceSynchronize");}
std::string identity(Api& a,int d){char out[64]{};if(a.bdf&&a.bdf(out,sizeof(out),d)==0){out[63]=0;return out;}return "";}
Result measure(Api& a,int s,int d,std::size_t n,int iterations,bool peer_mode){
    Result r{s,d,n,peer_mode?"hip_peer":"pinned_staged","ok","",{},0};
    Cleanup cleanup;
    try{
        Peer access(a,cleanup,s,d);
        if(peer_mode){
            int capable=0;
            if(!a.can||!a.enable||!a.disable||!a.peer_copy){r.status="skipped";r.detail="peer API unavailable";return r;}
            checked(a.can(&capable,s,d),"hipDeviceCanAccessPeer");
            if(!capable){r.status="skipped";r.detail="directional peer capability not reported";return r;}
            select(a,s);checked(a.enable(d,0),"hipDeviceEnablePeerAccess");access.enabled=true;
        }
        Memory source(a,cleanup,s,n),dest(a,cleanup,d,n),host(a,cleanup,-1,n);
        auto* bytes=static_cast<unsigned char*>(host.p);
        // Change the expected byte pattern each iteration. A stale destination cannot pass.
        for(int i=-1;i<iterations;++i){
            const unsigned seed=static_cast<unsigned>(i+2);
            auto expected=[&](std::size_t pos){return static_cast<unsigned char>((pos*131u+(pos>>8)+seed*17u)&255u);};
            for(std::size_t k=0;k<n;++k)bytes[k]=expected(k);
            select(a,s);checked(a.copy(source.p,host.p,n,h2d),"source upload");sync(a);
            select(a,d);checked(a.fill(dest.p,expected(0)^0xffu,n),"destination poison");sync(a);
            // Poison staging buffer too: verify later that a stale source copy cannot pass.
            std::memset(host.p,expected(0)^0xffu,n);
            select(a,s);
            const auto start=std::chrono::steady_clock::now();
            if(peer_mode){
                checked(a.peer_copy(dest.p,d,source.p,s,n),"hipMemcpyPeer");sync(a);
                select(a,d);sync(a);
            }else{
                checked(a.copy(host.p,source.p,n,d2h),"staged D2H");sync(a);
                select(a,d);checked(a.copy(dest.p,host.p,n,h2d),"staged H2D");sync(a);
            }
            const auto end=std::chrono::steady_clock::now();
            std::memset(host.p,expected(0)^0xffu,n);
            select(a,d);checked(a.copy(host.p,dest.p,n,d2h),"verification readback");sync(a);
            for(std::size_t k=0;k<n;++k)if(bytes[k]!=expected(k))throw std::runtime_error("integrity mismatch at byte "+std::to_string(k)+" iteration "+std::to_string(i));
            if(i>=0){
                auto us=std::chrono::duration<double,std::micro>(end-start).count();
                if(us<=0)throw std::runtime_error("nonpositive measured duration");
                r.us.push_back(us);++r.verified;
            }
        }
    }catch(const std::exception& e){r.status="error";r.detail=e.what();}
    if(cleanup.rc){r.status="error";r.detail+=(r.detail.empty()?"":"; ")+std::string("cleanup failed (HIP ")+std::to_string(cleanup.rc)+")";}
    return r;
}
std::string quote(std::string_view s){
    std::string out="\""; for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32)out+='?';else out+=c;}return out+'"';
}
void results(const std::vector<Result>& rows,Api& a,const Options& o){
    std::cout<<std::setprecision(9);
    if(o.json)std::cout<<"{\"schema_version\":1,\"version\":\"0.2.0\",\"synthetic\":"<<(a.synthetic?"true":"false")<<",\"physical_route_verified\":false,\"results\":[";
    else std::cout<<"OpenGPU Fabric 0.2.0 "<<(a.synthetic?"SYNTHETIC HIP MOCK (NOT GPU MEASUREMENTS)":"HIP runtime measurements (physical PCIe route not verified)")<<"\n";
    bool first=true;
    for(const auto& r:rows){
        auto sorted=r.us;std::sort(sorted.begin(),sorted.end());
        const double avg=r.us.empty()?0:std::accumulate(r.us.begin(),r.us.end(),0.0)/r.us.size();
        const double median=sorted.empty()?0:(sorted[(sorted.size()-1)/2]+sorted[sorted.size()/2])/2;
        const double bw=avg>0?r.bytes/avg/1000.0:0;
        const bool ok=r.status=="ok"&&r.verified==o.iterations;
        std::string sid=identity(a,r.src),did=identity(a,r.dst);
        if(o.json){
            if(!first)std::cout<<',';
            std::cout<<"{\"src\":"<<r.src<<",\"dst\":"<<r.dst<<",\"src_bdf\":"<<(sid.empty()?"null":quote(sid))
            <<",\"dst_bdf\":"<<(did.empty()?"null":quote(did))<<",\"bytes\":"<<r.bytes<<",\"mode\":"<<quote(r.mode)<<",\"status\":"<<quote(r.status)
            <<",\"detail\":"<<quote(r.detail)<<",\"verified_iterations\":"<<r.verified<<",\"integrity_pass\":"<<(ok?"true":"false");
            if(ok)std::cout<<",\"average_us\":"<<avg<<",\"median_us\":"<<median<<",\"min_us\":"<<sorted.front()<<",\"effective_GBps\":"<<bw;
            else std::cout<<",\"average_us\":null,\"median_us\":null,\"min_us\":null,\"effective_GBps\":null";
            std::cout<<'}';
        }else{
            std::cout<<r.src<<" ("<<sid<<") -> "<<r.dst<<" ("<<did<<") "<<r.mode<<" "<<r.bytes<<" bytes: "<<r.status;
            if(ok)std::cout<<", median "<<median<<" us, "<<bw<<" GB/s, "<<r.verified<<" verified";
            else std::cout<<" ("<<r.detail<<")";
            std::cout<<'\n';
        }
        first=false;
    }
    if(o.json)std::cout<<"]}\n";
}
}
int benchmark_cli(int argc,char** argv){
    try{
        auto o=parse(argc,argv);
        Api a;
        if(!a.ready()){std::cerr<<"HIP transfer runtime unavailable or missing required symbols; no benchmark performed\n";return 1;}
        int n=0;checked(a.count(&n),"hipGetDeviceCount");
        if(o.src>=n||o.dst>=n)throw std::runtime_error("requested device index unavailable; use fabricctl scan");
        std::vector<Result> rows;
        auto direction=[&](int s,int d){for(auto size:o.sizes){
            if(o.mode!="peer")rows.push_back(measure(a,s,d,size,o.iterations,false));
            if(o.mode!="staged")rows.push_back(measure(a,s,d,size,o.iterations,true));
        }};
        direction(o.src,o.dst);if(o.reverse)direction(o.dst,o.src);
        results(rows,a,o);
        if(std::any_of(rows.begin(),rows.end(),[](auto& r){return r.status=="error";}))return 1;
        if(std::none_of(rows.begin(),rows.end(),[](auto& r){return r.status=="ok";}))return 3;
        return 0;
    }catch(const std::invalid_argument& e){std::cerr<<e.what()<<'\n';return 2;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
}
