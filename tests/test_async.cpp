#include "fabric/async.hpp"
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>
namespace {
#define CHECK(expr) do { if (!(expr)) { std::cerr << __FILE__ << ':' << __LINE__ << ": check failed: " #expr "\n"; return false; } } while (false)
using namespace fabric;
struct MockBackend final : AsyncBackend {
 struct Op { TransferRequest req{}; bool active=false,done=false; };
 size_t count=3; uint64_t cap=4096,chunk=1024; std::vector<Op> ops; int drain_result=0;
 bool throw_begin=false,throw_finish=false,throw_ready=false; size_t waits=0,drains=0,begins=0,finishes=0;
 MockBackend():ops(count){} size_t slots() const noexcept override{return count;} uint64_t capacity() const noexcept override{return cap;} uint64_t max_chunk() const noexcept override{return chunk;}
 void begin(size_t s,const TransferRequest&r) override{++begins;if(throw_begin)throw std::runtime_error("begin");ops.at(s)={r,true,false};}
 void finish_staged(size_t s,const TransferRequest&) override{++finishes;if(throw_finish)throw std::runtime_error("finish");ops.at(s).done=false;}
 bool ready(size_t s) override{if(throw_ready)throw std::runtime_error("ready");return ops.at(s).done;}
 void wait(size_t s) override{++waits;ops.at(s).done=true;} int drain() noexcept override{++drains;return drain_result;}
 void complete(size_t s){ops.at(s).done=true;}
};
TransferRequest req(uint64_t s,uint64_t d,uint64_t n,TransferRoute r=TransferRoute::peer){return{s,d,n,r};}
bool deferred_stages(){MockBackend b;AsyncTransferEngine e(b);auto t=e.submit(req(0,0,64,TransferRoute::staged));CHECK(t);CHECK(b.begins==1&&b.finishes==0&&e.in_flight()==1);CHECK(e.poll().empty());CHECK(b.finishes==0);b.complete(0);auto c=e.poll();CHECK(c.empty()&&b.finishes==1&&e.in_flight()==1);b.complete(0);c=e.poll();CHECK(c.size()==1&&c[0].ticket==*t&&c[0].request.bytes==64);CHECK(e.in_flight()==0);return true;}
bool backpressure_tickets_wait(){MockBackend b;b.count=2;b.ops.resize(2);AsyncTransferEngine e(b);auto a=e.submit(req(0,0,1));auto d=e.submit(req(1,1,1));CHECK(a&&d&&*a!=*d);CHECK(!e.submit(req(2,2,1)));b.complete(1);auto c=e.poll();CHECK(c.size()==1&&c[0].ticket==*d);auto x=e.submit(req(3,3,1));CHECK(x&&*x!=*a&&*x!=*d);c=e.wait_one();CHECK(!c.empty()&&b.waits>=1);CHECK(e.close()==0&&e.in_flight()==0&&b.drains==1);return true;}
bool validation_overlap(){MockBackend b;AsyncTransferEngine e(b);auto bad=[&](TransferRequest r){try{(void)e.submit(r);}catch(const std::invalid_argument&){return true;}return false;};CHECK(bad(req(4096,0,1)));CHECK(bad(req(0,4096,1)));CHECK(bad(req(0,0,0)));CHECK(bad(req(0,0,1025)));CHECK(bad(req(std::numeric_limits<uint64_t>::max(),0,2)));CHECK(bad(req(0,std::numeric_limits<uint64_t>::max(),2)));auto a=e.submit(req(0,100,100));CHECK(a);CHECK(bad(req(0,150,10)));CHECK(e.submit(req(0,200,10)));CHECK(e.close()==0);return true;}
bool out_of_order_close_raii(){MockBackend b;{AsyncTransferEngine e(b);auto a=e.submit(req(0,0,10));auto d=e.submit(req(10,20,10));CHECK(a&&d);b.complete(1);auto c=e.poll();CHECK(c.size()==1&&c[0].ticket==*d);CHECK(e.close()==0&&e.close()==0&&b.drains==1);try{(void)e.submit(req(0,0,1));return false;}catch(const std::logic_error&){}}MockBackend b2;{AsyncTransferEngine e(b2);CHECK(e.submit(req(0,0,1)));}CHECK(b2.drains==1);MockBackend b3;b3.drain_result=7;AsyncTransferEngine e3(b3);CHECK(e3.close()==7&&e3.close()==7);return true;}
bool backend_failures(){MockBackend b;b.throw_begin=true;AsyncTransferEngine e(b);bool threw=false;try{(void)e.submit(req(0,0,1));}catch(const std::runtime_error&){threw=true;}CHECK(threw&&b.drains==1);CHECK(e.close()==0);try{(void)e.submit(req(0,0,1));return false;}catch(const std::logic_error&){}MockBackend b2;AsyncTransferEngine e2(b2);auto t=e2.submit(req(0,0,1,TransferRoute::staged));CHECK(t);b2.complete(0);b2.throw_finish=true;threw=false;try{(void)e2.poll();}catch(const std::runtime_error&){threw=true;}CHECK(threw&&b2.drains==1);return true;}
}
int main(){const std::vector<std::pair<const char*,bool(*)()>> tests={{"deferred_stages",deferred_stages},{"backpressure_tickets_wait",backpressure_tickets_wait},{"validation_overlap",validation_overlap},{"out_of_order_close_raii",out_of_order_close_raii},{"backend_failures",backend_failures}};for(const auto&[name,test]:tests)if(!test()){std::cerr<<"FAILED: "<<name<<'\n';return 1;}return 0;}
