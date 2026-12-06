#pragma once

#include "workloads.hpp"

namespace order_book::benchmark {

struct Distribution {
    std::size_t count;
    double minimum, p50, p95, p99, maximum;
};
// Nearest-rank quantiles; rejects empty, negative, or non-finite samples.
Distribution summarize(std::vector<double> samples);

struct Run {
    double elapsed_ns = 0;
    std::uint64_t checksum = 0;
    std::size_t accepted = 0, rejected = 0, events = 0, fills = 0;
    Quantity traded_quantity = 0;
    std::size_t min_live = 0, max_live = 0, final_live = 0;
    // Command variant order: add, cancel, replace. Owned samples are allocated
    // before timing; each command is sampled in the separate latency pass.
    std::array<std::vector<double>, 3> latency;
};

// Fresh book and setup per call. Validates outcomes/invariants after timing;
// throws on mismatch so an incorrect engine cannot produce a successful report.
Run execute(const Workload& workload, bool sample_latency);
Distribution clock_overhead(std::size_t samples = 10000);

} // namespace order_book::benchmark
