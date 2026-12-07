#include "workloads.hpp"
#include "order_book/order_book.hpp"

#include <cstdlib>
#include <iostream>
#include <new>
#include <stdexcept>

namespace {
// This standalone, single-threaded diagnostic counts ordinary C++ allocation
// requests only while processing commands. No timing claims use this allocator.
// Setup, generation, output, invariant scans and book teardown are excluded.
bool recording = false;
std::size_t allocations = 0, requested_bytes = 0, deallocations = 0;
void* allocate(std::size_t size) {
    if (void* result = std::malloc(size == 0 ? 1 : size)) {
        if (recording) { ++allocations; requested_bytes += size; }
        return result;
    }
    throw std::bad_alloc();
}
void release(void* pointer) noexcept {
    if (recording && pointer) ++deallocations;
    std::free(pointer);
}
struct RecordingScope {
    RecordingScope() { recording = true; }
    ~RecordingScope() { recording = false; }
};
}

// All currently measured engine containers use ordinary alignment. C allocation,
// aligned new and allocator-internal bookkeeping are intentionally not counted.
void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void operator delete(void* pointer) noexcept { release(pointer); }
void operator delete[](void* pointer) noexcept { release(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { release(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { release(pointer); }

int main() {
    using namespace order_book;
    using namespace order_book::benchmark;
    try {
        for (const auto size : {1000U, 10000U}) {
            for (const auto kind : kinds) {
                const auto workload = generate(kind, size, 42);
                OrderBook book;
                for (const auto& command : workload.setup) {
                    const auto events = book.process(command);
                    if (events.size() != 1 || !std::holds_alternative<Accepted>(events.front().payload))
                        throw std::runtime_error("Unexpected setup result");
                }
                book.validate_invariants();
                allocations = requested_bytes = deallocations = 0;
                std::size_t accepted = 0, fills = 0;
                Quantity traded = 0;
                auto min_live = book.live_order_count(), max_live = min_live;
                for (const auto& command : workload.commands) {
                    // Events die before the scope ends: count their release as
                    // well as allocations inside process(), like throughput runs.
                    RecordingScope scope;
                    const auto events = book.process(command);
                    for (const auto& event : events) {
                        if (std::holds_alternative<Accepted>(event.payload)) ++accepted;
                        else if (const auto* trade = std::get_if<Trade>(&event.payload)) {
                            ++fills;
                            traded += trade->quantity;
                        } else throw std::runtime_error("Unexpected rejection");
                    }
                    const auto live = book.live_order_count();
                    if (live < min_live) min_live = live;
                    if (live > max_live) max_live = live;
                }
                book.validate_invariants();
                const auto& expected = workload.expected;
                if (accepted != workload.commands.size() || fills != expected.fills
                    || traded != expected.traded_quantity || min_live != expected.min_live
                    || max_live != expected.max_live || book.live_order_count() != expected.final_live)
                    throw std::runtime_error("Profile outcome mismatch");
                std::cout << "workload=" << name(kind) << " initial_live=" << size
                          << " seed=42 commands=" << workload.commands.size()
                          << " allocations=" << allocations << " requested_bytes=" << requested_bytes
                          << " deallocations=" << deallocations << " fills=" << fills
                          << " final_live=" << book.live_order_count() << '\n';
            }
        }
        std::cout.flush();
        return std::cout ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
