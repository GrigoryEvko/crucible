// A cell that takes the proof of one writer has no step for two roles.

#include <foundation/SoleWriterProof.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Filler final {};
struct Owner {
    core::Atomic<unsigned, ::foundation::SoleWriterProof<Owner, Filler>> refusals{0};

    using First = core::PartRole<core::WritesShared<^^Owner::refusals>>;
    using Second = core::PartRole<core::WritesShared<^^Owner::refusals>, core::Reads<>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    return static_cast<int>(core::mint_owner_parts<Owner::First>(owner).get<^^Owner::refusals>().load_acquire());
}
