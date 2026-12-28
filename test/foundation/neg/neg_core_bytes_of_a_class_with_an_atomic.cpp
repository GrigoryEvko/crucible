// Negative compile test.  This file must fail to compile.
//
// A class with a plain word and an Atomic word has no padding and no address, so only
// its cell stops a View of its bytes.  bytes refuses it, because another thread can
// write the cell during a read (HoldsSharedCell of foundation/core/ByteFacts.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Atomic.h>

namespace {
struct Row {
    unsigned index = 1;
    ::foundation::core::Atomic<unsigned> hits{};
};
}  // namespace

int main() {
    Row const row{};
    return ::foundation::core::bytes(row).size() == sizeof(Row) ? 0 : 1;
}
