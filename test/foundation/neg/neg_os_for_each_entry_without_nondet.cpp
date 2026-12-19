// Negative-compile test.  This file must fail to compile.
//
// The streaming listing gives the entries in the order of the file system,
// which changes from host to host and from run to run, so it takes the tag
// Nondet.  A call with only the tags IO and Block finds no door, and a body
// whose row has no Nondet takes the sorted listing in its place.
//
// Expected diagnostic: no for_each_entry takes no Nondet tag.

#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

int main() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    auto visit = [](::foundation::os::DirectoryEntry const&) noexcept { return ::foundation::os::Visit::proceed; };
    auto const listed = ::foundation::os::for_each_entry(test.io, test.block, "/proc/self", visit);
    return static_cast<int>(listed.is_ok());
}
