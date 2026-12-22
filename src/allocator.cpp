#include "fabric/allocator.hpp"
#include <algorithm>
#include <set>
#include <utility>
namespace fabric {
namespace {
std::uint64_t available(const DeviceBudget& b, std::uint64_t reserve) {
    if(b.device<0 || b.free_bytes>b.total_bytes)
        throw std::invalid_argument("invalid device budget");
    return b.free_bytes>reserve ? b.free_bytes-reserve : 0;
}
void validate(const AllocationPlan& plan){
    if(!plan.bytes || plan.shards.empty())throw std::invalid_argument("empty allocation plan");
    std::set<int> seen;
    std::uint64_t offset=0;
    for(const auto& shard:plan.shards){
        if(shard.device<0 || !seen.insert(shard.device).second || !shard.bytes ||
           shard.offset!=offset || shard.bytes>plan.bytes-offset)
            throw std::invalid_argument("invalid shard layout");
        offset+=shard.bytes;
    }
    if(offset!=plan.bytes)throw std::invalid_argument("plan size mismatch");
}
}
AllocationPlan plan_allocation(std::uint64_t bytes,std::uint64_t reserve,const std::vector<DeviceBudget>& budgets){
    if(!bytes||budgets.empty())throw std::invalid_argument("positive bytes and at least one device required");
    std::set<int> seen;
    std::vector<std::uint64_t> caps,assigned(budgets.size(),0);
    caps.reserve(budgets.size());
    std::uint64_t needed=bytes;
    for(const auto& b:budgets){
        if(!seen.insert(b.device).second)throw std::invalid_argument("duplicate device budget");
        const auto cap=available(b,reserve);
        caps.push_back(cap);
        needed-=std::min(needed,cap); // saturating: sum of capacities may overflow uint64
    }
    if(needed)throw std::runtime_error("insufficient VRAM budget after per-device reserve");
    std::uint64_t left=bytes;
    // Water-fill by removing constrained devices and sharing the remainder.
    std::vector<std::size_t> active;
    for(std::size_t i=0;i<caps.size();++i)if(caps[i])active.push_back(i);
    while(left){
        if(active.empty())throw std::logic_error("allocator planner exhausted capacity");
        const auto q=left/active.size(), extra=left%active.size();
        bool capped=false;
        std::vector<std::size_t> next;
        next.reserve(active.size());
        for(std::size_t k=0;k<active.size();++k){
            auto i=active[k];
            const auto target=q+(k<extra?1:0);
            if(caps[i]<target){assigned[i]=caps[i];left-=caps[i];capped=true;}
            else next.push_back(i);
        }
        if(!capped){
            for(std::size_t k=0;k<active.size();++k)assigned[active[k]]=q+(k<extra?1:0);
            left=0;
        }else active=std::move(next);
    }
    AllocationPlan plan{bytes,reserve,{}};
    std::uint64_t offset=0;
    for(std::size_t i=0;i<assigned.size();++i)if(assigned[i]){
        plan.shards.push_back({budgets[i].device,offset,assigned[i]});
        offset+=assigned[i];
    }
    validate(plan);return plan;
}
AllocationError::AllocationError(std::string message,std::size_t allocated_,CleanupReport cleanup_)
    :std::runtime_error(std::move(message)),allocated(allocated_),cleanup(cleanup_){}
DistributedAllocation::DistributedAllocation(AllocationBackend& backend,const AllocationPlan& plan):backend_(backend){
    validate(plan);
    shards_.reserve(plan.shards.size()); // no vector growth after any device allocation
    try{
        for(const auto& s:plan.shards){
            const auto b=backend_.budget(s.device);
            if(b.device!=s.device || available(b,plan.reserve_bytes)<s.bytes)
                throw std::runtime_error("VRAM budget changed or insufficient on GPU "+std::to_string(s.device));
            void* p=backend_.allocate(s.device,s.bytes);
            if(!p)throw std::runtime_error("backend returned null allocation");
            shards_.push_back({s,p});
        }
    }catch(const std::exception& e){
        const auto count=shards_.size();
        auto cleanup=close();
        throw AllocationError(e.what(),count,cleanup);
    }catch(...){
        const auto count=shards_.size();
        auto cleanup=close();
        throw AllocationError("unknown backend allocation failure",count,cleanup);
    }
}
DistributedAllocation::~DistributedAllocation() noexcept { (void)close(); }
CleanupReport DistributedAllocation::close() noexcept{
    CleanupReport report{};
    for(auto it=shards_.rbegin();it!=shards_.rend();++it){
        int rc=backend_.release(it->plan.device,it->pointer);
        if(rc){++report.failed;if(!report.first_error)report.first_error=rc;}
        else ++report.released;
    }
    shards_.clear();
    return report;
}
}
