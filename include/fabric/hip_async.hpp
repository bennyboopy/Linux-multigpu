#pragma once

#include "fabric/async.hpp"

#include <memory>
#include <stdexcept>
#include <string>

namespace fabric {

class PeerUnavailable : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class HipAsyncBackend final : public AsyncBackend {
public:
    HipAsyncBackend(int src, int dst, std::uint64_t bytes, std::uint64_t chunk,
                    std::size_t slots, TransferRoute route);
    ~HipAsyncBackend() override;

    std::size_t slots() const noexcept override;
    std::uint64_t capacity() const noexcept override;
    std::uint64_t max_chunk() const noexcept override;
    void begin(std::size_t slot, const TransferRequest& request) override;
    void finish_staged(std::size_t slot, const TransferRequest& request) override;
    bool ready(std::size_t slot) override;
    void wait(std::size_t slot) override;
    int drain() noexcept override;

    bool synthetic() const noexcept;
    static bool runtime_is_synthetic() noexcept;
    std::string src_bdf() const;
    std::string dst_bdf() const;
    bool peer_supported() const noexcept;
    void initialize();
    // Verify a full-buffer transfer whose source and destination offsets match.
    void verify();
    int close() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fabric
