// Two threads can write a class of two cells, but the write of both is no one step, so no two roles share it.

#include <foundation/core/Atomic.h>
#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Span {
    core::Atomic<unsigned> first{0};
    core::Atomic<unsigned> last{0};
};
struct Owner {
    Span span{};

    using First = core::PartRole<core::WritesShared<^^Owner::span>>;
    using Second = core::PartRole<core::WritesShared<^^Owner::span>, core::Reads<>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    return static_cast<int>(core::mint_owner_parts<Owner::First>(owner).get<^^Owner::span>().first.load_acquire());
}
