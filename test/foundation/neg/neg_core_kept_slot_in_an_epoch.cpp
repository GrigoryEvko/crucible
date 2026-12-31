// An object of an epoch with a slot.  An epoch ends with no list of its slots, so the share would stay
// for ever.  The build key of an epoch names the epoch and no tag of an arena.

#include "../shared_arena_rig.h"

#include <foundation/alloc/EpochArena.h>

namespace {
struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Tag final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    ::foundation::alloc::EpochArena<Tag> arena = ::foundation::alloc::mint_epoch_arena<Tag>(kBlock);
};
using Epoch = ::foundation::alloc::EpochOf<Owner::Tag>;

struct Loose final {
    explicit Loose(::foundation::core::ArenaBuildKey<Epoch, Loose> /*key*/) noexcept
        : slot{::foundation::core::kept_slot_key<Loose, NodeTag>{}, *this} {}
    KernelSlot slot;
};
}  // namespace

int main() { return ::foundation::core::ArenaMakes<Loose, Epoch, ::foundation::core::Alloc> ? 0 : 1; }
