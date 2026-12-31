// Negative compile test.  This file must fail to compile.
//
// pairs_each_field asks the list of the rule for each pad part of a source
// (foundation/core/FieldPairs.h).  The rounding mode took the place of a pad byte and kept its
// mark.  A check that believes the mark would leave the value out of the hash in silence.
//
// Expected diagnostic: left_out does not name the field rounding_mode.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Source {
    std::uint32_t version = 0;
    std::uint16_t depth = 0;
    [[= ::foundation::core::pad_part{}]] std::uint8_t rounding_mode = 0;
    [[= ::foundation::core::pad_part{}]] std::uint8_t pad = 0;
};

struct ReadNames {
    std::uint32_t version = 0;
    std::uint16_t depth = 0;
};

struct Rule {
    using left_out = ::foundation::core::LeftOut<^^Source::pad>;
};

static_assert(::foundation::core::pairs_each_field<ReadNames, Rule, Source>());

int main() { return 0; }
