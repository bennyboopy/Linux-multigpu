# Roadmap

| Release | Scope | Gate |
|---|---|---|
| 0.1 | Read-only inventory and diagnostics | Source builds, synthetic tests, then Mint baseline |
| 0.2 | HIP peer and pinned host-staged transfer benchmarks (implemented) | Full-byte verification and synthetic tests pass; physical Mint baseline pending |
| 0.3 | Distributed VRAM allocator (implemented) | Capacity, ownership, rollback, synthetic regression tests; physical validation pending |
| 0.4 | Asynchronous transfer engine (implemented) | Bounded slot queue, event sequencing, synthetic integrity and failure tests; physical validation pending |
| 0.5 | Compute scheduling experiments | Measured gains vs one GPU |
| 0.6 | llama.cpp adapter and benchmark harness | Baseline comparison with existing layer split |
| 0.7 | Tensor parallel / collective experiments | Correctness and performance across models |
| 0.8 | Topology-aware strategy selection | Validation of predicted vs measured performance |
| 0.9 | Ollama monitoring/integration | Stable deployment |
| 1.0 | Validated Mint release | Physical dual RX 6800 test matrix |
| 2.x | Optional PCIe switching hardware | Only if measurements justify it |
