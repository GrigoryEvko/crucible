// Negative-compile test. This file must fail to compile.
//
// A class of this file states each member of a shard of Victim, and it
// states Victim as its parent.  It is no specialization of the template
// Slice.  The relation of the shards names that template and reads no
// member of a child, so the class is no shard.  Victim states no split, so
// the class is no stated child either.
//
// Expected diagnostic: the assertion of the refusal of a split that asks for
// the statement of the parent.

#include <foundation/Linear.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace owner {
struct Victim {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace owner

namespace {
struct Name {};
struct Lookalike {
    using parent_type = owner::Victim;
    using permission_parent = owner::Victim;
    using split_name_type = Name;
    static constexpr std::size_t index = 0;
    static constexpr std::size_t count = 1;
};
}  // namespace

int main() {
    namespace perm = ::foundation::permissions;
    auto forged = perm::mint_permission_root<Lookalike>();
    auto victim = perm::mint_permission_combine_n<owner::Victim>(std::move(forged));
    ::foundation::linear::drop(std::move(victim));
    return 0;
}
