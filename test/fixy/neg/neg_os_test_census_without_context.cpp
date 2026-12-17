// The test door of a census takes a context that owns Test.  A call with no
// context does not compile, and no other door makes a stated census.

#include <fixy/os/SpanCensus.h>

[[maybe_unused]] static void state(::foundation::os::CommittedRange const& range) {
    [[maybe_unused]] auto refused = ::fixy::pages::mint_test_census(range, ::foundation::os::SpanUnitSet{});
}

int main() { return 0; }
