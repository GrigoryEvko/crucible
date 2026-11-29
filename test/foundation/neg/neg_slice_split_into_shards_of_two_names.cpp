// Negative-compile test. This file must fail to compile.
//
// A shard names the split that cut it.  The shards of one split have one
// name.  A pack that takes shard 0 of the split First and shard 1 of the
// split Second is no set of one split.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the full set of the shards.

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
};
struct First {};
struct Second {};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    [[maybe_unused]] auto parts =
        perm::mint_permission_split_n<perm::Slice<Whole, 0, 2, First>, perm::Slice<Whole, 1, 2, Second>>(
            std::move(whole));
    return 0;
}
