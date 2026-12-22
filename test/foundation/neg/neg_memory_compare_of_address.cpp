// Negative-compile test. This file must fail to compile.
//
// The bytes of an address change from run to run, so an order of addresses
// gives another answer in each run.
//
// Expected diagnostic: the concept CompareElement refuses the kind borrow.

#include <foundation/core/Array.h>
#include <foundation/core/MemoryRuns.h>

using Addresses = ::foundation::core::FixedArray<int const*, 1>;

[[nodiscard]] inline int order_the_addresses(Addresses const& left, Addresses const& right) noexcept {
    return ::foundation::os::compare_run(&left, &right, 1);
}

int main() {}
