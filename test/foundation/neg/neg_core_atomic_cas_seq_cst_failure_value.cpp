// The swap of the sequentially consistent order reads with relaxed order on
// failure, so its error holds no value.  A relaxed read of a cell that
// publishes data is not a read for a value, and the error has no member
// observed.

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

[[nodiscard]] std::uint64_t observed_top() {
    ::foundation::core::Atomic<std::uint64_t> top{0};
    return top.cas_seq_cst(1, 2).err().expect("the cell holds 0, so the swap fails").observed;
}

}  // namespace

int main() { return observed_top() == 0 ? 0 : 1; }
