#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>
namespace fabric {
int async_cli(int argc,char** argv);
enum class TransferRoute { staged, peer };
struct TransferRequest {
    std::uint64_t source_offset, destination_offset, bytes;
    TransferRoute route;
};
struct TransferCompletion { std::uint64_t ticket; TransferRequest request; };

// Backend binds separate source and destination buffers and owns all resources.
// A slot may host only one request at a time. ready()/wait() consume its event;
// finish_staged() must not be called before the source event has completed.
class AsyncBackend {
public:
    virtual ~AsyncBackend()=default;
    virtual std::size_t slots() const noexcept=0;
    virtual std::uint64_t capacity() const noexcept=0;
    virtual std::uint64_t max_chunk() const noexcept=0;
    virtual void begin(std::size_t slot,const TransferRequest&)=0;
    virtual void finish_staged(std::size_t slot,const TransferRequest&)=0;
    virtual bool ready(std::size_t slot)=0;
    virtual void wait(std::size_t slot)=0;
    // Synchronize submitted operations, including partially enqueued failures.
    // May discard unsubmitted second legs. Nonzero means safety is unconfirmed.
    virtual int drain() noexcept=0;
};

// Single-host-thread bounded queue; backend and bound buffers outlive the engine.
// No background thread: callers drive progress via poll/wait_one.
// Completed tickets are returned once, and slots may be reused immediately.
class AsyncTransferEngine {
public:
    explicit AsyncTransferEngine(AsyncBackend&);
    ~AsyncTransferEngine() noexcept;
    AsyncTransferEngine(const AsyncTransferEngine&)=delete;
    AsyncTransferEngine& operator=(const AsyncTransferEngine&)=delete;
    AsyncTransferEngine(AsyncTransferEngine&&)=delete;
    AsyncTransferEngine& operator=(AsyncTransferEngine&&)=delete;
    std::optional<std::uint64_t> submit(const TransferRequest&);
    std::vector<TransferCompletion> poll();
    std::vector<TransferCompletion> wait_one();
    std::size_t in_flight() const noexcept;
    // Idempotent: cancels outstanding tickets (does not promise completion).
    // A prior failed drain is cached; callers must not free potentially live buffers.
    int close() noexcept;
private:
    struct Job { TransferCompletion completion{}; bool active=false,first_leg=false; };
    AsyncBackend& backend_;
    std::vector<Job> jobs_;
    std::uint64_t next_ticket_=1;
    bool closed_=false;
    int drain_status_=0;
    void advance(std::size_t,std::vector<TransferCompletion>&);
};
}
