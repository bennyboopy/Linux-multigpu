#pragma once
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
namespace fabric {

struct DeviceBudget {
    int device;
    std::uint64_t free_bytes, total_bytes;
};
struct ShardPlan {
    int device;
    std::uint64_t offset, bytes; // logical offset, never a cross-GPU pointer
};
struct AllocationPlan {
    std::uint64_t bytes, reserve_bytes;
    std::vector<ShardPlan> shards;
};

// Deterministic capacity-constrained equal partition in input-device order.
// Up to one nonempty shard per device. Throws on invalid or insufficient budgets.
AllocationPlan plan_allocation(std::uint64_t bytes, std::uint64_t reserve_bytes,
                               const std::vector<DeviceBudget>& budgets);

class AllocationBackend {
public:
    virtual ~AllocationBackend() = default;
    virtual DeviceBudget budget(int device) = 0;
    // Returns a non-null, exclusively owned device-local pointer or throws.
    // On throw, ownership remains with the backend (no pointer handed to caller).
    virtual void* allocate(int device, std::uint64_t bytes) = 0;
    // 0 on confirmed release, nonzero on failure/ambiguous outcome.
    virtual int release(int device, void* pointer) noexcept = 0;
};

struct DeviceShard { ShardPlan plan; void* pointer; };
struct CleanupReport { std::size_t released{}, failed{}; int first_error{}; };

class AllocationError : public std::runtime_error {
public:
    std::size_t allocated;
    CleanupReport cleanup;
    AllocationError(std::string message, std::size_t allocated_, CleanupReport cleanup_);
};

// Exclusive ownership of one logical allocation. Backend must outlive owner.
// Single-threaded; caller must synchronize all GPU work before close/destruction.
class DistributedAllocation {
public:
    DistributedAllocation(AllocationBackend&, const AllocationPlan&);
    ~DistributedAllocation() noexcept;
    DistributedAllocation(const DistributedAllocation&) = delete;
    DistributedAllocation& operator=(const DistributedAllocation&) = delete;
    DistributedAllocation(DistributedAllocation&&) = delete;
    DistributedAllocation& operator=(DistributedAllocation&&) = delete;
    const std::vector<DeviceShard>& shards() const noexcept { return shards_; }
    // Idempotent, reverse-order best effort. Ambiguous failures are not retried; explicit close is required for error reporting.
    // If any release is ambiguous, stop using that allocation and recover the process/context;
    // retrying a possibly freed address could double-free.
    CleanupReport close() noexcept;
private:
    AllocationBackend& backend_;
    std::vector<DeviceShard> shards_;
};
int allocation_cli(int argc, char** argv);
}
