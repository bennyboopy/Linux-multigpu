#include <cstdio>
// Synthetic ABI fixture; never represents a physical GPU.
extern "C" int hipGetDeviceCount(int* n){*n=3;return 0;}
extern "C" int hipDeviceGetPCIBusId(char* id,int len,int device){
    if(device==2)return 1;
    std::snprintf(id,len,"0000:0%d:00.0",device+2);return 0;
}
extern "C" int hipDeviceCanAccessPeer(int* value,int a,int b){
    if(a==2 || b==2)return 1;
    *value=a==0 && b==1;return 0;
}

#include <cstdlib>
#include <cstring>
#include <map>
#include <cstdint>
#include <vector>
#include <functional>
#include <algorithm>
namespace {
int current=0;
std::map<void*,int> allocations;
std::map<void*,std::size_t> lengths;
constexpr std::size_t GiB=std::size_t{1}<<30;
constexpr std::size_t totals[]={16*GiB,8*GiB,4*GiB};
constexpr std::size_t frees[]={14*GiB,6*GiB,3*GiB};
bool peer_enabled=false;
struct Stream { int owner; bool alive=true; };
struct Event { int owner; Stream* stream=nullptr; int polls=0; bool alive=true,done=false; };
std::vector<Stream*> streams;
std::vector<Event*> events;
std::map<Stream*,std::vector<std::function<void()>>> pending;
bool has_env(const char* n){return std::getenv(n)!=nullptr;}
bool env_device(const char* name,int device){const char* s=std::getenv(name);return s&&std::atoi(s)==device;}
bool valid(const void* p,int owner,std::size_t n){
    auto q=reinterpret_cast<std::uintptr_t>(p);
    for(const auto& x:allocations){auto b=reinterpret_cast<std::uintptr_t>(x.first);auto len=lengths.at(x.first);
        if(q>=b&&q-b<=len&&n<=len-(q-b)&&x.second==owner)return true;
    }
    return false;
}
bool valid_event(void* p){auto e=static_cast<Event*>(p);return e&&std::find(events.begin(),events.end(),e)!=events.end()&&e->alive&&e->owner==current;}
bool valid_stream(void* p){auto s=static_cast<Stream*>(p);return s&&std::find(streams.begin(),streams.end(),s)!=streams.end()&&s->alive&&s->owner==current;}
int allocate(void** p,std::size_t n,int owner){
    if(owner>=0&&env_device("FABRIC_MOCK_ALLOC_FAIL_DEVICE",owner))return 2;
    *p=std::malloc(n);if(!*p)return 2;
    allocations[*p]=owner; lengths[*p]=n;return 0;
}
int release(void* p,int owner){
    if(allocations.find(p)==allocations.end()||allocations.at(p)!=owner)return 1;
    allocations.erase(p);lengths.erase(p);std::free(p);return 0;
}
std::size_t live_bytes(int device){std::size_t n=0;for(const auto& x:lengths)if(allocations.at(x.first)==device)n+=x.second;return n;}
}
extern "C" int fabric_mock_hip_marker(){return 1;}
extern "C" int hipSetDevice(int d){if(d<0||d>=3)return 1;current=d;return 0;}
extern "C" int hipDeviceSynchronize(){return 0;}
extern "C" int hipMemGetInfo(std::size_t* free_bytes,std::size_t* total_bytes){
    if(!free_bytes||!total_bytes)return 1;
    *total_bytes=totals[current];const auto used=live_bytes(current);
    *free_bytes=used>=frees[current]?0:frees[current]-used;return 0;
}
extern "C" int hipMalloc(void** p,std::size_t n){return allocate(p,n,current);}
extern "C" int hipFree(void* p){int owner=current;int rc=release(p,owner);return rc?rc:(env_device("FABRIC_MOCK_ALLOC_FREE_FAIL_DEVICE",owner)?9:0);}
extern "C" int hipHostMalloc(void** p,std::size_t n,unsigned){return allocate(p,n,-1);}
extern "C" int hipHostFree(void* p){int rc=release(p,-1);return rc?rc:(std::getenv("FABRIC_MOCK_CLEANUP_FAIL")?9:0);}
extern "C" int hipMemset(void* p,int x,std::size_t n){if(!valid(p,current,n))return 1;std::memset(p,x,n);return 0;}
extern "C" int hipMemcpy(void* d,const void* s,std::size_t n,int kind){
    if(kind==1){if(!valid(s,-1,n)||!valid(d,current,n))return 1;}
    else if(kind==2){if(!valid(d,-1,n)||!valid(s,current,n))return 1;}
    else return 1;
    std::memcpy(d,s,n);return 0;
}
extern "C" int hipDeviceEnablePeerAccess(int d,unsigned){
    if(current!=0||d!=1||peer_enabled)return 1;
    peer_enabled=true;return 0;
}
extern "C" int hipDeviceDisablePeerAccess(int d){
    if(current!=0||d!=1||!peer_enabled)return 1;
    peer_enabled=false;return 0;
}
extern "C" int hipMemcpyPeer(void* d,int dst,const void* s,int src,std::size_t n){
    if(!peer_enabled||current!=src||src!=0||dst!=1||!valid(s,src,n)||!valid(d,dst,n))return 1;
    if(std::getenv("FABRIC_MOCK_PEER_FAIL"))return 9;
    std::memcpy(d,s,n);
    if(std::getenv("FABRIC_MOCK_CORRUPT"))static_cast<unsigned char*>(d)[n-1]^=1;
    return 0;
}
extern "C" int hipStreamCreateWithFlags(void** p,unsigned){if(!p)return 1;auto s=new Stream{current,true};streams.push_back(s);pending[s];*p=s;return 0;}
extern "C" int hipStreamDestroy(void* p){if(!valid_stream(p))return 1;auto s=static_cast<Stream*>(p);if(!pending[s].empty())return 1;s->alive=false;pending.erase(s);streams.erase(std::find(streams.begin(),streams.end(),s));delete s;return 0;}
extern "C" int hipStreamSynchronize(void* p){if(!valid_stream(p))return 1;if(has_env("FABRIC_MOCK_ASYNC_DRAIN_FAIL"))return 9;auto& q=pending[static_cast<Stream*>(p)];for(auto& f:q)f();q.clear();return 0;}
extern "C" int hipEventCreateWithFlags(void** p,unsigned){if(!p)return 1;auto e=new Event{current};events.push_back(e);*p=e;return 0;}
extern "C" int hipEventRecord(void* ep,void* sp){auto e=static_cast<Event*>(ep);if(!valid_event(ep)||!valid_stream(sp))return 1;if(has_env("FABRIC_MOCK_ASYNC_RECORD_FAIL"))return 9;e->stream=static_cast<Stream*>(sp);e->polls=0;e->done=false;return 0;}
extern "C" int hipEventQuery(void* ep){auto e=static_cast<Event*>(ep);if(!valid_event(ep)||!e->stream)return 1;if(has_env("FABRIC_MOCK_ASYNC_EVENT_FAIL"))return 9;if(!e->done&&++e->polls==1)return 600;if(!e->done){auto& q=pending[e->stream];for(auto& f:q)f();q.clear();e->done=true;}return 0;}
extern "C" int hipEventSynchronize(void* ep){auto e=static_cast<Event*>(ep);if(!valid_event(ep)||!e->stream)return 1;auto& q=pending[e->stream];for(auto& f:q)f();q.clear();e->done=true;return has_env("FABRIC_MOCK_ASYNC_DRAIN_FAIL")?9:0;}
extern "C" int hipEventDestroy(void* ep){auto e=static_cast<Event*>(ep);if(!valid_event(ep))return 1;e->alive=false;events.erase(std::find(events.begin(),events.end(),e));delete e;return 0;}
extern "C" int hipMemcpyAsync(void* d,const void* s,std::size_t n,int kind,void* sp){
    if(!valid_stream(sp)||has_env("FABRIC_MOCK_ASYNC_FAIL"))return 9;
    if((kind==1&&(!valid(s,-1,n)||!valid(d,current,n)))||(kind==2&&(!valid(d,-1,n)||!valid(s,current,n)))||(kind!=1&&kind!=2))return 1;
    auto st=static_cast<Stream*>(sp);pending[st].push_back([=]{std::memcpy(d,s,n);if(kind==1&&has_env("FABRIC_MOCK_ASYNC_CORRUPT")&&n)static_cast<unsigned char*>(d)[n-1]^=1;});return 0;
}
extern "C" int hipMemcpyPeerAsync(void* d,int dst,const void* s,int src,std::size_t n,void* sp){
    if(!valid_stream(sp)||has_env("FABRIC_MOCK_ASYNC_FAIL"))return 9;
    if(!peer_enabled||src!=current||src!=0||dst!=1||!valid(s,src,n)||!valid(d,dst,n))return 1;
    auto st=static_cast<Stream*>(sp);pending[st].push_back([=]{std::memcpy(d,s,n);if(has_env("FABRIC_MOCK_ASYNC_CORRUPT")&&n)static_cast<unsigned char*>(d)[n-1]^=1;});return 0;
}
