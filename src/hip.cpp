#include "fabric/fabric.hpp"
#include <dlfcn.h>
#include <algorithm>
#include <cctype>
namespace fabric {
Hip probe_hip(){
    Hip out; out.status="HIP runtime not found";
    void* lib=nullptr;
    for(auto name:{"libamdhip64.so","libamdhip64.so.7","libamdhip64.so.6","libamdhip64.so.5"}){
        lib=dlopen(name,RTLD_NOW|RTLD_LOCAL); if(lib) break;
    }
    if(!lib)return out;
    struct Handle{void* lib;~Handle(){dlclose(lib);}} handle{lib};
    auto count=reinterpret_cast<int(*)(int*)>(dlsym(lib,"hipGetDeviceCount"));
    auto bdf=reinterpret_cast<int(*)(char*,int,int)>(dlsym(lib,"hipDeviceGetPCIBusId"));
    auto peer=reinterpret_cast<int(*)(int*,int,int)>(dlsym(lib,"hipDeviceCanAccessPeer"));
    if(!count){out.status="HIP runtime missing count API";return out;}
    int n=0; int rc=count(&n);
    if(rc!=0 || n<0 || n>1024){out.status="HIP count failed: "+std::to_string(rc);return out;}
    out.status=dlsym(lib,"fabric_mock_hip_marker")?"synthetic HIP mock (capability only, no DMA tested)":"ok (capability only, no DMA tested)";
    for(int i=0;i<n;++i){
        char id[64]{};
        if(bdf && bdf(id,sizeof(id),i)==0){
            id[sizeof(id)-1]=0; std::string s=id;
            std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return std::tolower(c);});
            out.devices.push_back(s);
        }else out.devices.push_back("");
    }
    out.peer.resize(n,std::vector<std::optional<bool>>(n));
    if(peer)for(int i=0;i<n;++i)for(int j=0;j<n;++j)if(i!=j){
        int p=0; if(peer(&p,i,j)==0)out.peer[i][j]=(p!=0);
    }
    return out;
}
}
