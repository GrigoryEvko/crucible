// Negative-compile test.  This file must fail to compile.
//
// A View of a mapping starts the lifetime of its elements over bytes that a
// file, a peer or the kernel wrote.  A closed enumeration there would hold a
// value that names no enumerator, and match_enum would run its last arm for
// it.  So the element holds a value for each bit pattern (BitValid), and the
// gate refuses a closed enumeration.

#include <fixy/os/OwnedMmap.h>
#include <foundation/core/Parse.h>

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
using Mapping = ::fixy::OwnedMmap<Region, ::fixy::mmap::prot::ReadWrite, ::fixy::mmap::share::Anonymous, RegionBrand>;
}  // namespace

int main() {
    Mapping mapping{};
    return static_cast<int>(mapping.view<::foundation::core::ParseErrorKind>().size());
}
