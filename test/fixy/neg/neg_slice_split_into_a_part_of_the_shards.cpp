// Negative-compile test. This file must fail to compile.
//
// A split consumes the token of the parent and gives one token for each
// child.  A split into one shard of a split of two would leave the region of
// the second shard with no token, and a later combine of that one shard has
// no full set to rebuild the parent from.  A shard names the count of its
// split, so a pack with fewer shards than that count is no split.
//
// Expected diagnostic: the static_assert of mint_permission_split_n that
// asks for the split of the parent.

#include <fixy/OwnedRegion.h>

#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
};
struct Name {};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto whole = perm::mint_permission_root<Whole>();
    auto [first] = perm::mint_permission_split_n<fixy::Slice<Whole, 0, 2, Name>>(std::move(whole));
    ::foundation::linear::drop(std::move(first));
    return 0;
}
