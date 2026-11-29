// Negative-compile test. This file must fail to compile.
//
// The shards of a split of two have the indexes 0 and 1.  A pack with the
// indexes 0 and 2 holds two shards that name the count two, and it is not
// the full set: the shard with the index 1 is not in it.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the full set of the shards.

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
    [[maybe_unused]] auto parts =
        perm::mint_permission_split_n<perm::Slice<Whole, 0, 2, Name>, perm::Slice<Whole, 2, 2, Name>>(std::move(whole));
    return 0;
}
