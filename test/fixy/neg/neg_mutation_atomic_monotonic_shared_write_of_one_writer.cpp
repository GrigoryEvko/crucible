// A counter of one writer takes no write of many writers.  Its one writer
// publishes with a plain release store that reads no counter, so a second
// writer that advanced the counter would see it move backward.  Its cell is the
// cell of an owner of the Atomic family, which has no read-modify-write, and
// advance is deleted on it.

#include <fixy/Mutation.h>

#include <cstdint>

struct CounterOwner {
    struct Role {};
};

namespace {

[[nodiscard]] std::uint64_t advance_counter() {
    auto counter =
        fixy::mint_atomic_monotonic<std::uint64_t, fixy::SoleWriterProof<CounterOwner, CounterOwner::Role>>(0);
    counter.advance(1);
    return counter.get();
}

}  // namespace

int main() { return advance_counter() == 1 ? 0 : 1; }
