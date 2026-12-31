// Negative compile test.  This file must fail to compile.
//
// pairs_each_field asks for the pairs with no conversion (foundation/core/FieldPairs.h).  It
// refuses a name with no field too: the source lost the field depth, and the names of the code
// that reads the source still hold it.
//
// Expected diagnostic: the field ReadNames::depth has no partner.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Source {
    std::uint32_t version = 0;
    std::uint64_t address = 0;
};

struct ReadNames {
    std::uint32_t version = 0;
    std::uint16_t depth = 0;
};

struct Rule {
    using left_out = ::foundation::core::LeftOut<^^Source::address>;
};

static_assert(::foundation::core::pairs_each_field<ReadNames, Rule, Source>());

int main() { return 0; }
