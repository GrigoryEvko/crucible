// Negative-compile test.  This file must fail to compile.
//
// The name of an entry is a part of a path with the bound kMaxEntryNameBytes
// in its type.  A join into a path whose capacity holds less than the bounds
// of the parts could cut a name, so the join does not compile, and no check
// at run time stands in for the bound.
//
// The name is taken by reference, so nothing here has to build one.
//
// Expected diagnostic: the bounds of the parts sum to more than the capacity.

#include <foundation/core/TextJoin.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/PathText.h>

namespace {

[[maybe_unused]] std::size_t attempt(::foundation::os::EntryName const& name) {
    auto const path = ::foundation::os::join_absolute_path<64>(::foundation::core::TextLiteral{"proc/"}, name);
    return path.size();
}

}  // namespace

int main() { return 0; }
