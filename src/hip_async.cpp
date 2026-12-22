#include "fabric/hip_async.hpp"

#include <algorithm>
#include <cctype>
#include <dlfcn.h>
#include <limits>
#include <vector>

namespace fabric {
namespace {

constexpr int host_to_device = 1;
constexpr int device_to_host = 2;
constexpr unsigned portable_host = 1;
constexpr unsigned nonblocking_stream = 1;
constexpr unsigned disable_event_timing = 2;
constexpr int not_ready = 600;
constexpr int peer_access_unsupported = 217;

struct Library {
    void* handle = nullptr;

    Library() {
        for (const char* name : {"libamdhip64.so", "libamdhip64.so.7",
                                 "libamdhip64.so.6", "libamdhip64.so.5"}) {
            handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (handle) break;
        }
    }
    ~Library() { if (handle) dlclose(handle); }

    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    template<class T>
    T symbol(const char* name) const {
        return reinterpret_cast<T>(handle ? dlsym(handle, name) : nullptr);
    }
};

struct Api {
    Library lib;
    int (*count)(int*) = lib.symbol<decltype(count)>("hipGetDeviceCount");
    int (*set)(int) = lib.symbol<decltype(set)>("hipSetDevice");
    int (*device_sync)() = lib.symbol<decltype(device_sync)>("hipDeviceSynchronize");
    int (*alloc)(void**, std::size_t) = lib.symbol<decltype(alloc)>("hipMalloc");
    int (*free)(void*) = lib.symbol<decltype(free)>("hipFree");
    int (*host_alloc)(void**, std::size_t, unsigned) = lib.symbol<decltype(host_alloc)>("hipHostMalloc");
    int (*host_free)(void*) = lib.symbol<decltype(host_free)>("hipHostFree");
    int (*copy)(void*, const void*, std::size_t, int) = lib.symbol<decltype(copy)>("hipMemcpy");
    int (*copy_async)(void*, const void*, std::size_t, int, void*) =
        lib.symbol<decltype(copy_async)>("hipMemcpyAsync");
    int (*stream_create)(void**, unsigned) = lib.symbol<decltype(stream_create)>("hipStreamCreateWithFlags");
    int (*stream_destroy)(void*) = lib.symbol<decltype(stream_destroy)>("hipStreamDestroy");
    int (*stream_sync)(void*) = lib.symbol<decltype(stream_sync)>("hipStreamSynchronize");
    int (*event_create)(void**, unsigned) = lib.symbol<decltype(event_create)>("hipEventCreateWithFlags");
    int (*event_destroy)(void*) = lib.symbol<decltype(event_destroy)>("hipEventDestroy");
    int (*event_record)(void*, void*) = lib.symbol<decltype(event_record)>("hipEventRecord");
    int (*event_query)(void*) = lib.symbol<decltype(event_query)>("hipEventQuery");
    int (*event_sync)(void*) = lib.symbol<decltype(event_sync)>("hipEventSynchronize");
    int (*can_peer)(int*, int, int) = lib.symbol<decltype(can_peer)>("hipDeviceCanAccessPeer");
    int (*enable_peer)(int, unsigned) = lib.symbol<decltype(enable_peer)>("hipDeviceEnablePeerAccess");
    int (*disable_peer)(int) = lib.symbol<decltype(disable_peer)>("hipDeviceDisablePeerAccess");
    int (*peer_async)(void*, int, const void*, int, std::size_t, void*) =
        lib.symbol<decltype(peer_async)>("hipMemcpyPeerAsync");
    int (*bdf)(char*, int, int) = lib.symbol<decltype(bdf)>("hipDeviceGetPCIBusId");
    bool synthetic = lib.symbol<void*>("fabric_mock_hip_marker") != nullptr;

    bool available(TransferRoute route) const noexcept {
        return count && set && device_sync && alloc && free && host_alloc && host_free &&
               copy && (route == TransferRoute::peer || copy_async) && stream_create &&
               stream_destroy && stream_sync && event_create && event_destroy &&
               event_record && event_query && event_sync;
    }
};

void checked(int rc, const char* operation) {
    if (rc) {
        throw std::runtime_error(std::string(operation) + " failed (HIP " +
                                 std::to_string(rc) + ")");
    }
}

void record_error(int& first_error, int rc) noexcept {
    if (!first_error) first_error = rc;
}

unsigned char pattern(std::uint64_t offset) noexcept {
    offset ^= offset >> 32;
    offset ^= offset >> 16;
    offset ^= offset >> 8;
    return static_cast<unsigned char>(offset * 131u + 43u);
}

enum class Phase { idle, source_pending, host_ready, final_pending, failed };

struct Queue {
    void* stream = nullptr;
    void* event = nullptr;
    bool pending = false;
};

struct Slot {
    void* host = nullptr;
    Queue source;
    Queue destination;
    Phase phase = Phase::idle;
    TransferRequest request{};
};

} // namespace

struct HipAsyncBackend::Impl {
    Api api;
    const int src;
    const int dst;
    const std::uint64_t bytes;
    const std::uint64_t chunk;
    const TransferRoute route;
    std::vector<Slot> staging;
    std::string source_bdf;
    std::string destination_bdf;
    unsigned char* source = nullptr;
    unsigned char* destination = nullptr;
    bool peer_capable = false;
    bool peer_enabled = false;
    bool source_sync_pending = false;
    bool destination_sync_pending = false;
    bool initialized = false;
    bool closed = false;
    int drain_error = 0;
    int close_error = 0;

    Impl(int s, int d, std::uint64_t n, std::uint64_t c, TransferRoute r)
        : src(s), dst(d), bytes(n), chunk(c), route(r) {}

    ~Impl() { close(); }

    void select(int device) { checked(api.set(device), "hipSetDevice"); }

    std::string identity(int device) {
        char id[64]{};
        if (!api.bdf) return {};
        select(device);
        if (api.bdf(id, sizeof(id), device)) return {};
        id[sizeof(id) - 1] = '\0';
        std::string result(id);
        std::transform(result.begin(), result.end(), result.begin(),
                       [](unsigned char ch) { return std::tolower(ch); });
        return result;
    }

    void setup(std::size_t slot_count) {
        if (!api.available(route)) {
            throw std::runtime_error("HIP async runtime unavailable or missing required symbols");
        }
        int count = 0;
        checked(api.count(&count), "hipGetDeviceCount");
        if (src >= count || dst >= count) {
            throw std::invalid_argument("requested HIP device index unavailable");
        }

        source_bdf = identity(src);
        destination_bdf = identity(dst);
        if (!source_bdf.empty() && source_bdf == destination_bdf) {
            throw std::invalid_argument("source and destination have the same PCI BDF");
        }

        if (route == TransferRoute::peer &&
            (!api.can_peer || !api.enable_peer || !api.disable_peer || !api.peer_async)) {
            throw PeerUnavailable("HIP async peer API unavailable");
        }
        if (api.can_peer) {
            int capable = 0;
            select(src);
            const int rc = api.can_peer(&capable, src, dst);
            if (route == TransferRoute::peer) {
                if (rc == peer_access_unsupported) {
                    throw PeerUnavailable("directional HIP peer access unsupported");
                }
                checked(rc, "hipDeviceCanAccessPeer");
            }
            peer_capable = rc == 0 && capable != 0;
        }
        if (route == TransferRoute::peer) {
            if (!peer_capable) throw PeerUnavailable("directional HIP peer access unsupported");
            select(src);
            const int rc = api.enable_peer(dst, 0);
            if (rc == peer_access_unsupported) {
                throw PeerUnavailable("directional HIP peer access unsupported");
            }
            checked(rc, "hipDeviceEnablePeerAccess");
            peer_enabled = true;
        }

        staging.resize(slot_count);
        source = allocate(src);
        destination = allocate(dst);
        for (auto& slot : staging) {
            select(src);
            checked(api.host_alloc(&slot.host, static_cast<std::size_t>(chunk), portable_host),
                    "hipHostMalloc");
            if (!slot.host) throw std::runtime_error("hipHostMalloc returned null");
            create_queue(slot.source, src);
            create_queue(slot.destination, dst);
        }
    }

    unsigned char* allocate(int device) {
        select(device);
        void* pointer = nullptr;
        checked(api.alloc(&pointer, static_cast<std::size_t>(bytes)), "hipMalloc");
        if (!pointer) throw std::runtime_error("hipMalloc returned null");
        return static_cast<unsigned char*>(pointer);
    }

    void create_queue(Queue& queue, int device) {
        select(device);
        checked(api.stream_create(&queue.stream, nonblocking_stream), "hipStreamCreateWithFlags");
        if (!queue.stream) throw std::runtime_error("hipStreamCreateWithFlags returned null");
        checked(api.event_create(&queue.event, disable_event_timing), "hipEventCreateWithFlags");
        if (!queue.event) throw std::runtime_error("hipEventCreateWithFlags returned null");
    }

    void require_open() const {
        if (closed || drain_error) throw std::logic_error("HIP async backend is unavailable");
    }

    Slot& get_slot(std::size_t index) {
        require_open();
        return staging.at(index);
    }

    void check_request(const TransferRequest& request) const {
        if (request.route != route || request.bytes == 0 || request.bytes > chunk ||
            request.source_offset > bytes - request.bytes ||
            request.destination_offset > bytes - request.bytes) {
            throw std::invalid_argument("invalid HIP async transfer request");
        }
    }

    void require_idle() const {
        require_open();
        if (source_sync_pending || destination_sync_pending ||
            std::any_of(staging.begin(), staging.end(), [](const Slot& slot) {
                return slot.phase != Phase::idle;
            })) {
            throw std::logic_error("HIP async transfers must be drained first");
        }
    }

    void sync_copy(int device, bool& pending, void* to, const void* from,
                   std::size_t size, int kind, const char* operation) {
        select(device);
        pending = true;
        checked(api.copy(to, from, size, kind), operation);
        checked(api.device_sync(), "hipDeviceSynchronize");
        pending = false;
    }

    void initialize() {
        require_idle();
        initialized = false;
        auto* host = static_cast<unsigned char*>(staging.front().host);
        for (std::uint64_t offset = 0; offset < bytes;) {
            const auto size = static_cast<std::size_t>(std::min(chunk, bytes - offset));
            for (std::size_t i = 0; i < size; ++i) host[i] = pattern(offset + i);
            sync_copy(src, source_sync_pending, source + offset, host, size, host_to_device,
                      "HIP source upload");
            for (std::size_t i = 0; i < size; ++i) host[i] ^= 0xffu;
            sync_copy(dst, destination_sync_pending, destination + offset, host, size,
                      host_to_device, "HIP destination poison");
            offset += size;
        }
        initialized = true;
    }

    void verify() {
        require_idle();
        if (!initialized) throw std::logic_error("HIP async buffers must be initialized first");

        auto* host = static_cast<unsigned char*>(staging.front().host);
        for (std::uint64_t offset = 0; offset < bytes;) {
            const auto size = static_cast<std::size_t>(std::min(chunk, bytes - offset));
            for (std::size_t i = 0; i < size; ++i) host[i] = pattern(offset + i) ^ 0xffu;
            sync_copy(dst, destination_sync_pending, host, destination + offset, size,
                      device_to_host, "HIP verification readback");
            for (std::size_t i = 0; i < size; ++i) {
                if (host[i] != pattern(offset + i)) {
                    throw std::runtime_error("integrity mismatch at byte " +
                                             std::to_string(offset + i));
                }
            }
            offset += size;
        }
    }

    void begin(std::size_t index, const TransferRequest& request) {
        auto& slot = get_slot(index);
        check_request(request);
        if (!initialized || source_sync_pending || destination_sync_pending ||
            slot.phase != Phase::idle) {
            throw std::logic_error("HIP async slot is unavailable for submission");
        }

        select(src);
        slot.request = request;
        slot.phase = Phase::failed;
        slot.source.pending = true;
        const auto size = static_cast<std::size_t>(request.bytes);
        const auto* from = source + request.source_offset;
        if (route == TransferRoute::peer) {
            checked(api.peer_async(destination + request.destination_offset, dst, from, src,
                                   size, slot.source.stream), "hipMemcpyPeerAsync");
        } else {
            checked(api.copy_async(slot.host, from, size, device_to_host, slot.source.stream),
                    "staged HIP D2H");
        }
        checked(api.event_record(slot.source.event, slot.source.stream), "hipEventRecord");
        slot.phase = route == TransferRoute::peer ? Phase::final_pending : Phase::source_pending;
    }

    void finish_staged(std::size_t index, const TransferRequest& request) {
        auto& slot = get_slot(index);
        check_request(request);
        if (route != TransferRoute::staged || slot.phase != Phase::host_ready ||
            request.source_offset != slot.request.source_offset ||
            request.destination_offset != slot.request.destination_offset ||
            request.bytes != slot.request.bytes) {
            throw std::logic_error("HIP async slot has no matching completed D2H transfer");
        }

        select(dst);
        slot.phase = Phase::failed;
        slot.destination.pending = true;
        checked(api.copy_async(destination + request.destination_offset, slot.host,
                               static_cast<std::size_t>(request.bytes), host_to_device,
                               slot.destination.stream), "staged HIP H2D");
        checked(api.event_record(slot.destination.event, slot.destination.stream), "hipEventRecord");
        slot.phase = Phase::final_pending;
    }

    bool complete(std::size_t index, bool block) {
        auto& slot = get_slot(index);
        if (slot.phase == Phase::idle || slot.phase == Phase::host_ready) return true;
        if (slot.phase == Phase::failed) throw std::logic_error("HIP async slot must be drained");

        const bool source_stage = slot.phase == Phase::source_pending;
        const bool use_source = source_stage || route == TransferRoute::peer;
        auto& queue = use_source ? slot.source : slot.destination;
        select(use_source ? src : dst);
        const int rc = block ? api.event_sync(queue.event) : api.event_query(queue.event);
        if (!block && rc == not_ready) return false;
        checked(rc, block ? "hipEventSynchronize" : "hipEventQuery");

        queue.pending = false;
        slot.phase = source_stage ? Phase::host_ready : Phase::idle;
        return true;
    }

    int sync_pending(bool& pending, int device, void* stream) noexcept {
        if (!pending) return 0;
        int rc = api.set(device);
        if (!rc) rc = stream ? api.stream_sync(stream) : api.device_sync();
        if (!rc) pending = false;
        return rc;
    }

    int drain() noexcept {
        if (closed || drain_error) return drain_error;

        record_error(drain_error, sync_pending(source_sync_pending, src, nullptr));
        record_error(drain_error, sync_pending(destination_sync_pending, dst, nullptr));
        for (auto& slot : staging) {
            record_error(drain_error, sync_pending(slot.source.pending, src, slot.source.stream));
            record_error(drain_error, sync_pending(slot.destination.pending, dst,
                                                   slot.destination.stream));
            if (!slot.source.pending && !slot.destination.pending) slot.phase = Phase::idle;
        }
        return drain_error;
    }

    void destroy_queue(Queue& queue, int device) noexcept {
        if (!queue.event && !queue.stream) return;
        const int rc = api.set(device);
        record_error(close_error, rc);
        if (rc) return;
        if (queue.event) record_error(close_error, api.event_destroy(queue.event));
        if (queue.stream) record_error(close_error, api.stream_destroy(queue.stream));
    }

    template<class Action>
    void cleanup(int owner, Action action) noexcept {
        const int rc = api.set(owner);
        record_error(close_error, rc);
        if (!rc) record_error(close_error, action());
    }

    int close() noexcept {
        if (closed) return close_error;
        const int rc = drain();
        closed = true;
        if (rc) {
            // Pending HIP work may still hold references to all associated resources.
            api.lib.handle = nullptr;
            close_error = rc;
            return close_error;
        }

        for (auto slot = staging.rbegin(); slot != staging.rend(); ++slot) {
            destroy_queue(slot->destination, dst);
            destroy_queue(slot->source, src);
            if (slot->host) cleanup(src, [&] { return api.host_free(slot->host); });
        }
        if (destination) cleanup(dst, [&] { return api.free(destination); });
        if (source) cleanup(src, [&] { return api.free(source); });
        if (peer_enabled) cleanup(src, [&] { return api.disable_peer(dst); });
        if (api.lib.handle) {
            if (!close_error) record_error(close_error, dlclose(api.lib.handle));
            // On ambiguous cleanup, keep the runtime loaded until process exit.
            api.lib.handle = nullptr;
        }
        return close_error;
    }
};

HipAsyncBackend::HipAsyncBackend(int src, int dst, std::uint64_t bytes, std::uint64_t chunk,
                                 std::size_t slots, TransferRoute route) {
    if (src < 0 || dst < 0 || src == dst ||
        bytes == 0 || bytes > std::numeric_limits<std::size_t>::max() ||
        chunk == 0 || chunk > bytes || slots == 0 ||
        slots > std::numeric_limits<std::size_t>::max() / chunk ||
        (route != TransferRoute::staged && route != TransferRoute::peer)) {
        throw std::invalid_argument("invalid HIP async backend dimensions, devices, or route");
    }
    impl_ = std::make_unique<Impl>(src, dst, bytes, chunk, route);
    try { impl_->setup(slots); }
    catch (const std::exception& e) {
        const int cleanup=impl_->close();
        if (cleanup) throw std::runtime_error(std::string(e.what())+"; setup cleanup failed ("+std::to_string(cleanup)+")");
        throw;
    }
}

HipAsyncBackend::~HipAsyncBackend() = default;

std::size_t HipAsyncBackend::slots() const noexcept { return impl_->staging.size(); }
std::uint64_t HipAsyncBackend::capacity() const noexcept { return impl_->bytes; }
std::uint64_t HipAsyncBackend::max_chunk() const noexcept { return impl_->chunk; }
void HipAsyncBackend::begin(std::size_t slot, const TransferRequest& request) {
    impl_->begin(slot, request);
}
void HipAsyncBackend::finish_staged(std::size_t slot, const TransferRequest& request) {
    impl_->finish_staged(slot, request);
}
bool HipAsyncBackend::ready(std::size_t slot) { return impl_->complete(slot, false); }
void HipAsyncBackend::wait(std::size_t slot) { impl_->complete(slot, true); }
int HipAsyncBackend::drain() noexcept { return impl_->drain(); }
bool HipAsyncBackend::synthetic() const noexcept { return impl_->api.synthetic; }
bool HipAsyncBackend::runtime_is_synthetic() noexcept {
    const Library library;
    return library.symbol<void*>("fabric_mock_hip_marker") != nullptr;
}
std::string HipAsyncBackend::src_bdf() const { return impl_->source_bdf; }
std::string HipAsyncBackend::dst_bdf() const { return impl_->destination_bdf; }
bool HipAsyncBackend::peer_supported() const noexcept { return impl_->peer_capable; }
void HipAsyncBackend::initialize() { impl_->initialize(); }
void HipAsyncBackend::verify() { impl_->verify(); }
int HipAsyncBackend::close() noexcept { return impl_->close(); }

} // namespace fabric
