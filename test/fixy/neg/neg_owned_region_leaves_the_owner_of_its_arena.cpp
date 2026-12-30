// Negative compile test.  This file must fail to compile.
//
// The arena releases the elements of a region at its own end.  So a function that owns
// the arena cannot give a region of it to its caller, because each read of the region
// would read released memory.  mint_owned_region marks its arena, and a region holds a
// borrow of the storage of its run (the rule view-escape).

#include "../owned_region.h"

namespace {

[[nodiscard, maybe_unused]] auto make_region() noexcept {
    test_owned_region::Arena arena = test_owned_region::region_arena();
    return ::fixy::mint_owned_region<std::uint64_t>(
        test_owned_region::test_alloc_token(), arena, ::foundation::core::ElementCount{4},
        ::foundation::permissions::mint_permission_root<test_owned_region::DataA>());
}

}  // namespace

int main() { return 0; }
