// Negative-compile test.  This file must fail to compile.
//
// Violation: start_as_array of a band over bytes.
//
// A gate reads the tier Pure of a DetSafe band as evidence, so the mint of the
// band takes a key.  Bytes hold a value and no key.  A band names its door, so
// the annotation of Graded refuses the lifetime start, and no arbitrary bytes
// become a value that a replay trusts.

#include <fixy/Bands.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

#include <cstdint>

int main() {
    using Forged = ::fixy::det_safe::Pure<std::uint64_t>;
    ::foundation::core::FixedArray<unsigned char, sizeof(Forged)> bytes{};
    auto const forged = ::foundation::lifetime::start_as_array<Forged>(bytes.view());
    return forged.size() == 1 ? 0 : 1;
}
