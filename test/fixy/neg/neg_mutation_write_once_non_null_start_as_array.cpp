// Negative-compile test.  This file must fail to compile.
//
// Violation: start_as_array of a WriteOnceNonNull over bytes.
//
// The slot takes its address from a Ref, so the address names an object, and
// get() lends a Ref to that object.  Bytes can hold each other address.  The
// annotation of the slot refuses the lifetime start, so no slot holds an
// address that no Ref named.

#include <fixy/Mutation.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    using Forged = ::fixy::WriteOnceNonNull<int*>;
    ::foundation::core::FixedArray<unsigned char, sizeof(Forged)> bytes{};
    auto const forged = ::foundation::lifetime::start_as_array<Forged>(bytes.view());
    return forged.size() == 1 ? 0 : 1;
}
