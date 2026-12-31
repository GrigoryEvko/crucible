// Negative compile test.  This file must fail to compile.
//
// equal_fields compares each field of a class that the rule does not leave out
// (foundation/core/FieldPairs.h).  A person adds the private field owner.  A compare that
// skips it would call two handles of two owners equal in silence.
//
// Expected diagnostic: the field owner has no partner.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

class Handle {
public:
    std::uint64_t key = 0;

private:
    std::uint64_t owner = 0;
};

struct SameHandle {
    using left_out = ::foundation::core::LeftOut<>;
};

int main() { return ::foundation::core::equal_fields<SameHandle>(Handle{}, Handle{}) ? 0 : 1; }
