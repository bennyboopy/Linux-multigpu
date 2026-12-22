#include "fabric/async.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace fabric {
AsyncTransferEngine::AsyncTransferEngine(AsyncBackend& b):backend_(b),jobs_(b.slots()){
    if(jobs_.empty()||!b.capacity()||!b.max_chunk())throw std::invalid_argument("invalid transfer backend limits");
}
AsyncTransferEngine::~AsyncTransferEngine() noexcept{(void)close();}
std::size_t AsyncTransferEngine::in_flight() const noexcept{
    return std::count_if(jobs_.begin(),jobs_.end(),[](const Job& j){return j.active;});
}
std::optional<std::uint64_t> AsyncTransferEngine::submit(const TransferRequest& r){
    if(closed_)throw std::logic_error("transfer engine closed");
    const auto capacity=backend_.capacity();
    if(!r.bytes||r.bytes>backend_.max_chunk()||r.source_offset>capacity||r.destination_offset>capacity||
       r.bytes>capacity-r.source_offset||r.bytes>capacity-r.destination_offset||
       (r.route!=TransferRoute::staged&&r.route!=TransferRoute::peer))
        throw std::invalid_argument("invalid transfer range or route");
    for(const auto& j:jobs_)if(j.active){
        const auto& q=j.completion.request;
        if(r.destination_offset<q.destination_offset+q.bytes&&q.destination_offset<r.destination_offset+r.bytes)
            throw std::invalid_argument("overlapping in-flight destination ranges");
    }
    auto it=std::find_if(jobs_.begin(),jobs_.end(),[](const Job& j){return !j.active;});
    if(it==jobs_.end())return std::nullopt;
    if(next_ticket_==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("transfer ticket space exhausted");
    auto slot=static_cast<std::size_t>(it-jobs_.begin());
    it->completion={next_ticket_,r};it->active=true;it->first_leg=r.route==TransferRoute::staged;
    try{backend_.begin(slot,r);}catch(...){close();throw;}
    return next_ticket_++;
}
void AsyncTransferEngine::advance(std::size_t slot,std::vector<TransferCompletion>& completed){
    auto& job=jobs_[slot];
    if(job.first_leg){
        // Source event completed; its pinned slot is now safe for destination DMA.
        backend_.finish_staged(slot,job.completion.request);
        job.first_leg=false;
    }else{
        completed.push_back(job.completion);job.active=false;
    }
}
std::vector<TransferCompletion> AsyncTransferEngine::poll(){
    if(closed_)throw std::logic_error("transfer engine closed");
    std::vector<TransferCompletion> done;
    done.reserve(jobs_.size());
    try{
        for(std::size_t i=0;i<jobs_.size();++i)if(jobs_[i].active&&backend_.ready(i))advance(i,done);
    }catch(...){close();throw;}
    return done;
}
std::vector<TransferCompletion> AsyncTransferEngine::wait_one(){
    if(closed_)throw std::logic_error("transfer engine closed");
    auto done=poll();
    while(done.empty()&&in_flight()){
        auto it=std::find_if(jobs_.begin(),jobs_.end(),[](const Job& j){return j.active;});
        auto slot=static_cast<std::size_t>(it-jobs_.begin());
        try{backend_.wait(slot);advance(slot,done);}catch(...){close();throw;}
        if(done.empty())done=poll();
    }
    return done;
}
int AsyncTransferEngine::close() noexcept{
    if(!closed_){
        closed_=true;drain_status_=backend_.drain();
        for(auto& j:jobs_)j.active=false;
    }
    return drain_status_;
}
}
