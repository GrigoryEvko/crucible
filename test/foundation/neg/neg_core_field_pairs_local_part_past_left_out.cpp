// Negative compile test.  This file must fail to compile.
//
// A rule with left_out takes each local part that the list does not name
// (foundation/core/FieldPairs.h).  The rule names the address of a handle, and a person then
// adds the local part owner.  A rule with no list would leave it out in silence.
//
// Expected diagnostic: the field owner has no partner.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Handle {
    std::uint32_t version = 0;
    [[= ::foundation::core::local_part{}]] std::uint64_t address = 0;
    [[= ::foundation::core::local_part{}]] std::uint64_t owner = 0;
};

struct HandleCopy {
    std::uint32_t version = 0;
};

struct Rule {
    using left_out = ::foundation::core::LeftOut<^^Handle::address>;
};

int main() {
    Handle const handle{};
    return static_cast<int>(::foundation::core::gather_fields<HandleCopy, Rule>(handle).version);
}
