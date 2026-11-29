// Negative-compile test. This file must fail to compile.
//
// A split of a parent into two shards gives two tokens.  A combine of the
// first shard alone into the parent would give the token of the parent while
// the second shard lives.  A second split of that parent would then give a
// second token of the second shard on the same brand: two owners of one
// region.  A shard names the count of its split, so one shard of two is no
// split of the parent.
//
// Expected diagnostic: the static_assert of mint_permission_combine_n that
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
    auto [first, second] =
        perm::mint_permission_split_n<fixy::Slice<Whole, 0, 2, Name>, fixy::Slice<Whole, 1, 2, Name>>(std::move(whole));
    auto whole_again = perm::mint_permission_combine_n<Whole>(std::move(first));
    ::foundation::linear::drop(std::move(whole_again));
    ::foundation::linear::drop(std::move(second));
    return 0;
}
