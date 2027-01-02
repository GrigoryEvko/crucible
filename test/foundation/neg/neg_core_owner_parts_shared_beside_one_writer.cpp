// A role that names a member in Writes is its one writer, so no other role shares the writes of it.

#include <foundation/core/Atomic.h>
#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    core::Atomic<unsigned> count{0};

    using First = core::PartRole<core::Writes<^^Owner::count>>;
    using Second = core::PartRole<core::WritesShared<^^Owner::count>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    return static_cast<int>(core::mint_owner_parts<Owner::First>(owner).get<^^Owner::count>().load_acquire());
}
