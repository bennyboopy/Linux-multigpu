#include "fabric/async.hpp"
#include "fabric/hip_async.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <memory>
#include <set>
#include <string_view>
namespace fabric {
namespace {
struct Options{
    int src=-1,dst=-1;
    std::uint64_t bytes=0,chunk=4ULL*1024*1024;
    std::size_t slots=2;
    std::string mode="both";
    bool json=false;
};
std::uint64_t number(std::string_view s,std::uint64_t max){
    std::uint64_t n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||ec!=std::errc{}||end!=s.data()+s.size()||n>max)throw std::invalid_argument("invalid async numeric argument");
    return n;
}
Options parse(int argc,char** argv){
    Options o;std::set<std::string> seen;
    for(int i=2;i<argc;++i){
        std::string_view a=argv[i];
        if(!seen.insert(std::string(a)).second)throw std::invalid_argument("duplicate async option");
        auto next=[&](){if(++i>=argc)throw std::invalid_argument("missing value for "+std::string(a));return std::string_view(argv[i]);};
        if(a=="--src")o.src=static_cast<int>(number(next(),1023));
        else if(a=="--dst")o.dst=static_cast<int>(number(next(),1023));
        else if(a=="--bytes")o.bytes=number(next(),256ULL*1024*1024);
        else if(a=="--chunk")o.chunk=number(next(),16ULL*1024*1024);
        else if(a=="--slots")o.slots=number(next(),8);
        else if(a=="--mode")o.mode=next();
        else if(a=="--json")o.json=true;
        else throw std::invalid_argument("unknown async option: "+std::string(a));
    }
    if(o.src<0||o.dst<0||o.src==o.dst||!o.bytes||!o.chunk||!o.slots||
       (o.mode!="both"&&o.mode!="staged"&&o.mode!="peer"))
        throw std::invalid_argument("distinct explicit --src/--dst and positive --bytes, --chunk, --slots required; mode staged|peer|both");
    o.chunk=std::min(o.chunk,o.bytes);
    // Bound CLI work as well as pinned memory; tiny chunks on huge workload are not practical.
    if(1+(o.bytes-1)/o.chunk>1048576)throw std::invalid_argument("too many chunks (max 1048576)");
    return o;
}
struct Result{
    std::string mode,status="ok",detail,src_bdf,dst_bdf;
    std::uint64_t completed=0,verified_bytes=0;
    std::size_t peak=0;
    double us=0;
    int drain_error=0,cleanup_error=0;
    bool integrity=false;
};
std::string quote(std::string_view s){
    std::string out="\"";
    for(unsigned char c:s){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c<32||c>=127)out+='?';else out+=c;}
    return out+'"';
}
Result measure(const Options& o,TransferRoute route){
    Result r{};r.mode=route==TransferRoute::staged?"pinned_staged":"hip_peer";
    std::unique_ptr<HipAsyncBackend> backend;
    std::unique_ptr<AsyncTransferEngine> engine;
    try{
        backend=std::make_unique<HipAsyncBackend>(o.src,o.dst,o.bytes,o.chunk,o.slots,route);
        r.src_bdf=backend->src_bdf();r.dst_bdf=backend->dst_bdf();
        backend->initialize();
        engine=std::make_unique<AsyncTransferEngine>(*backend);
        std::uint64_t submitted=0,completed_bytes=0;
        const auto start=std::chrono::steady_clock::now();
        while(submitted<o.bytes||engine->in_flight()){
            while(submitted<o.bytes){
                const auto n=std::min(o.chunk,o.bytes-submitted);
                if(!engine->submit({submitted,submitted,n,route}))break;
                submitted+=n;r.peak=std::max(r.peak,engine->in_flight());
            }
            auto done=engine->poll();
            if(done.empty()&&engine->in_flight())done=engine->wait_one();
            for(const auto& c:done){++r.completed;completed_bytes+=c.request.bytes;}
        }
        const auto end=std::chrono::steady_clock::now();
        r.us=std::chrono::duration<double,std::micro>(end-start).count();
        if(r.us<=0||completed_bytes!=o.bytes)throw std::runtime_error("incomplete transfer or invalid elapsed time");
        r.drain_error=engine->close();
        if(r.drain_error)throw std::runtime_error("stream drain not confirmed");
        backend->verify();r.integrity=true;r.verified_bytes=o.bytes;
    }catch(const PeerUnavailable& e){r.status="skipped";r.detail=e.what();}
    catch(const std::exception& e){r.status="error";r.detail=e.what();}
    if(engine){r.drain_error=engine->close();engine.reset();}
    if(backend){r.cleanup_error=backend->close();backend.reset();}
    if(r.drain_error||r.cleanup_error){
        r.status="error";r.integrity=false;
        if(!r.detail.empty())r.detail+="; ";
        r.detail+="stream drain/cleanup failure; stop using the affected runtime context";
    }
    if(r.status=="ok"&&!r.integrity){r.status="error";r.detail="integrity not verified";}
    return r;
}
void report(const Options& o,const std::vector<Result>& rows,bool synthetic){
    std::cout<<std::setprecision(9);
    if(o.json)std::cout<<"{\"schema_version\":1,\"version\":\"0.4.0\",\"synthetic\":"<<(synthetic?"true":"false")<<",\"physical_route_verified\":false,\"results\":[";
    else std::cout<<"OpenGPU Fabric 0.4.0 "<<(synthetic?"SYNTHETIC HIP MOCK — NOT GPU MEASUREMENTS":"HIP async API measurements (physical route unverified)")<<"\n";
    bool first=true;
    for(const auto& r:rows){
        const bool ok=r.status=="ok";
        double gbps=ok?o.bytes/r.us/1000.0:0;
        if(o.json){
            if(!first)std::cout<<',';
            std::cout<<"{\"mode\":"<<quote(r.mode)<<",\"status\":"<<quote(r.status)
                     <<",\"src\":"<<o.src<<",\"dst\":"<<o.dst<<",\"src_bdf\":"<<(r.src_bdf.empty()?"null":quote(r.src_bdf))
                     <<",\"dst_bdf\":"<<(r.dst_bdf.empty()?"null":quote(r.dst_bdf))
                     <<",\"bytes\":"<<o.bytes<<",\"chunk_bytes\":"<<o.chunk<<",\"slots\":"<<o.slots
                     <<",\"peak_in_flight\":"<<r.peak<<",\"completed_chunks\":"<<r.completed
                     <<",\"verified_bytes\":"<<r.verified_bytes<<",\"integrity_pass\":"<<(r.integrity?"true":"false")
                     <<",\"drain_error\":"<<r.drain_error<<",\"cleanup_error\":"<<r.cleanup_error
                     <<",\"elapsed_us\":";
            if(ok)std::cout<<r.us<<",\"effective_GBps\":"<<gbps;
            else std::cout<<"null,\"effective_GBps\":null";
            std::cout<<",\"detail\":"<<quote(r.detail)<<'}';
        }else{
            std::cout<<o.src<<" -> "<<o.dst<<" "<<r.mode<<": "<<r.status<<" | "<<r.completed<<" chunks, peak "<<r.peak;
            if(ok)std::cout<<", "<<gbps<<" GB/s ("<<r.us<<" us), "<<r.verified_bytes<<" bytes verified";
            if(!r.detail.empty())std::cout<<" ("<<r.detail<<")";
            std::cout<<'\n';
        }
        first=false;
    }
    if(o.json)std::cout<<"]}\n";
}
}
int async_cli(int argc,char** argv){
    Options o;
    try{o=parse(argc,argv);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
    const bool synthetic=HipAsyncBackend::runtime_is_synthetic();
    std::vector<Result> results;
    if(o.mode!="peer")results.push_back(measure(o,TransferRoute::staged));
    // After any runtime error avoid starting additional work on a potentially bad context.
    if(o.mode!="staged"&&(results.empty()||results.back().status!="error"))results.push_back(measure(o,TransferRoute::peer));
    report(o,results,synthetic);
    if(std::any_of(results.begin(),results.end(),[](const auto& r){return r.status=="error";}))return 1;
    return std::any_of(results.begin(),results.end(),[](const auto& r){return r.status=="ok";})?0:3;
}
}
