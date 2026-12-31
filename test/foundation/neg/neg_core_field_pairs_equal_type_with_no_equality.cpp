// Negative compile test.  This file must fail to compile.
//
// equal_fields compares each field of a class with equal (foundation/core/FieldPairs.h).  A
// person adds a field of a class that has no equality.  A compare that leaves the field out
// would call two records equal that differ there.
//
// Expected diagnostic: the family has no equal for the type of the field limits.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Limits {
    std::uint64_t most = 0;
};

struct Record {
    std::uint64_t key = 0;
    Limits limits{};
};

struct SameRecord {
    using left_out = ::foundation::core::LeftOut<>;
};

int main() { return ::foundation::core::equal_fields<SameRecord>(Record{}, Record{}) ? 0 : 1; }
