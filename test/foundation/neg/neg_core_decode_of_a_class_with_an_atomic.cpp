// Negative compile test.  This file must fail to compile.
//
// A class with an Atomic member holds a word that threads write.  decode copies the
// bytes of its source with plain loads, so it refuses the class as it refuses the
// Atomic alone (HoldsSharedCell of foundation/core/ByteFacts.h).

#include <foundation/core/Atomic.h>
#include <foundation/core/Scalar.h>

namespace {
struct Counter {
    ::foundation::core::Atomic<unsigned> hits{3};
};
}  // namespace

int main() {
    Counter const counter{};
    return ::foundation::core::decode<unsigned>(counter).is_some() ? 0 : 1;
}
