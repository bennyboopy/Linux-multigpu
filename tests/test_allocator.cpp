#include "fabric/allocator.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
        ++failures;
    }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

template <class Fn>
void check_throws(Fn&& fn, const char* expression, int line) {
    bool threw = false;
    try {
        fn();
    } catch (const std::exception&) {
        threw = true;
    } catch (...) {
        threw = true;
    }
    if (!threw) {
        std::cerr << "FAIL line " << line << ": expected exception: " << expression << '\n';
        ++failures;
    }
}

#define CHECK_THROWS(expr) check_throws([&]() { (void)(expr); }, #expr, __LINE__)

using fabric::AllocationPlan;
using fabric::DeviceBudget;
using fabric::DeviceShard;
using fabric::ShardPlan;

class FakeBackend final : public fabric::AllocationBackend {
public:
    std::unordered_map<int, DeviceBudget> budgets;
    std::unordered_map<int, int> allocation_failures;
    std::unordered_map<int, int> release_errors;
    std::vector<int> allocated_devices;
    std::vector<int> released_devices;
    std::vector<void*> allocated_pointers;
    int live = 0;

    DeviceBudget budget(int device) override {
        auto it = budgets.find(device);
        if (it == budgets.end()) throw std::runtime_error("unknown device");
        return it->second;
    }

    void* allocate(int device, std::uint64_t) override {
        allocated_devices.push_back(device);
        auto fail = allocation_failures.find(device);
        if (fail != allocation_failures.end() && fail->second-- > 0)
            throw std::runtime_error("injected allocation failure");
        // Distinct stable sentinel addresses; never dereferenced.
        void* pointer = reinterpret_cast<void*>(static_cast<std::uintptr_t>(allocated_pointers.size() + 1));
        allocated_pointers.push_back(pointer);
        ++live;
        return pointer;
    }

    int release(int device, void*) noexcept override {
        released_devices.push_back(device);
        auto error = release_errors.find(device);
        if (error != release_errors.end()) return error->second;
        --live;
        return 0;
    }
};

void planner_tests() {
    {
        const auto plan = fabric::plan_allocation(100, 0, {{0, 100, 100}, {1, 100, 100}});
        CHECK(plan.bytes == 100);
        CHECK(plan.reserve_bytes == 0);
        CHECK(plan.shards.size() == 2);
        CHECK(plan.shards[0].device == 0 && plan.shards[0].offset == 0 && plan.shards[0].bytes == 50);
        CHECK(plan.shards[1].device == 1 && plan.shards[1].offset == 50 && plan.shards[1].bytes == 50);
    }
    {
        // Capacity caps force an uneven split while offsets remain contiguous.
        const auto plan = fabric::plan_allocation(100, 10, {{4, 30, 50}, {7, 90, 100}});
        CHECK(plan.shards.size() == 2);
        CHECK(plan.shards[0].device == 4 && plan.shards[0].offset == 0 && plan.shards[0].bytes == 20);
        CHECK(plan.shards[1].device == 7 && plan.shards[1].offset == 20 && plan.shards[1].bytes == 80);
    }
    {
        const auto plan = fabric::plan_allocation(70, 10, {{8, 30, 50}, {3, 60, 80}});
        CHECK(plan.shards.size() == 2);
        CHECK(plan.shards[0].device == 8 && plan.shards[0].offset == 0 && plan.shards[0].bytes == 20);
        CHECK(plan.shards[1].device == 3 && plan.shards[1].offset == 20 && plan.shards[1].bytes == 50);
    }
    {
        // Combined caps overflow uint64, but requested total fits exactly.
        auto huge=std::numeric_limits<std::uint64_t>::max();
        const auto plan=fabric::plan_allocation(huge,0,{{0,huge,huge},{1,huge,huge}});
        CHECK(plan.shards.size()==2);
        CHECK(plan.shards[0].bytes==huge/2+1);
        CHECK(plan.shards[1].bytes==huge/2);
        CHECK(plan.shards[1].offset==plan.shards[0].bytes);
    }
    CHECK_THROWS(fabric::plan_allocation(0, 0, {{0, 1, 1}}));
    CHECK_THROWS(fabric::plan_allocation(1, 0, {{-1, 1, 1}}));
    CHECK_THROWS(fabric::plan_allocation(1, 0, {{0, 2, 1}}));
    CHECK_THROWS(fabric::plan_allocation(1, 0, {{0, 1, 1}, {0, 1, 1}}));
    CHECK_THROWS(fabric::plan_allocation(2, 1, {{0, 2, 2}}));
    CHECK_THROWS(fabric::plan_allocation(std::numeric_limits<std::uint64_t>::max(), 1,
                                         {{0, std::numeric_limits<std::uint64_t>::max(),
                                           std::numeric_limits<std::uint64_t>::max()}}));
}

void allocation_tests() {
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}, {1, {1, 100, 100}}};
        AllocationPlan plan{80, 10, {{0, 0, 40}, {1, 40, 40}}};
        {
            fabric::DistributedAllocation allocation(backend, plan);
            CHECK(allocation.shards().size() == 2);
            CHECK(allocation.shards()[0].plan.device == 0);
            CHECK(allocation.shards()[0].pointer != nullptr);
            CHECK(backend.live == 2);
            const auto report = allocation.close();
            CHECK(report.released == 2 && report.failed == 0 && report.first_error == 0);
            CHECK(backend.live == 0);
            const auto again = allocation.close();
            CHECK(again.released == 0 && again.failed == 0 && again.first_error == 0);
        }
        CHECK(backend.released_devices.size() == 2);
    }
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}, {1, {1, 100, 100}}};
        backend.allocation_failures[1] = 1;
        AllocationPlan plan{80, 10, {{0, 0, 40}, {1, 40, 40}}};
        CHECK_THROWS(fabric::DistributedAllocation(backend, plan));
        CHECK(backend.live == 0);
        CHECK(backend.released_devices.size() == 1 && backend.released_devices[0] == 0);
    }
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}};
        AllocationPlan stale{80, 30, {{0, 0, 80}}};
        CHECK_THROWS(fabric::DistributedAllocation(backend, stale)); // insufficient after reserve
        CHECK(backend.allocated_devices.empty());
    }
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}};
        AllocationPlan gap{10, 0, {{0, 1, 10}}};
        CHECK_THROWS(fabric::DistributedAllocation(backend, gap));
        AllocationPlan mismatch{10, 0, {{0, 0, 9}}};
        CHECK_THROWS(fabric::DistributedAllocation(backend, mismatch));
        AllocationPlan duplicate{10, 0, {{0, 0, 5}, {0, 5, 5}}};
        CHECK_THROWS(fabric::DistributedAllocation(backend, duplicate));
        CHECK(backend.allocated_devices.empty());
    }
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}, {1, {1, 100, 100}}};
        backend.release_errors[1] = 17;
        AllocationPlan plan{20, 0, {{0, 0, 10}, {1, 10, 10}}};
        fabric::DistributedAllocation allocation(backend, plan);
        const auto report = allocation.close();
        CHECK(report.released == 1 && report.failed == 1 && report.first_error == 17);
        CHECK(allocation.close().failed == 0); // close is idempotent, including failed releases
    }
    {
        FakeBackend backend;
        backend.budgets = {{0, {0, 100, 100}}};
        AllocationPlan plan{10, 0, {{0, 0, 10}}};
        {
            fabric::DistributedAllocation allocation(backend, plan);
            CHECK(backend.live == 1);
        }
        CHECK(backend.live == 0); // destructor owns and releases allocation
    }
}

} // namespace

int main() {
    planner_tests();
    allocation_tests();
    if (failures != 0) {
        std::cerr << failures << " allocator test(s) failed\n";
        return 1;
    }
    std::cout << "allocator tests passed\n";
    return 0;
}
