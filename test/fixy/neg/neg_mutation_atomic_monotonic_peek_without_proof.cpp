// The relaxed read of a counter of one writer takes the proof of that writer.
// Only its own value needs no order, and a thread with no proof reads a value
// that a different thread stored, so it reads with get().

#include <fixy/Mutation.h>

#include <cstdint>

struct CounterOwner {
    struct Role {};
};

namespace {

[[nodiscard]] std::uint64_t peek_counter() {
    auto counter =
        fixy::mint_atomic_monotonic<std::uint64_t, fixy::SoleWriterProof<CounterOwner, CounterOwner::Role>>(0);
    return counter.peek_relaxed();
}

}  // namespace

int main() { return peek_counter() == 0 ? 0 : 1; }
