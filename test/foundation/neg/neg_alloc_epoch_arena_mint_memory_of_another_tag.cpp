// The memory of an epoch arena names the tag whose budget it holds.  So the mint of
// an arena of another tag refuses it, because the two budgets can differ.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>
#include <utility>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Small final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{4096};
        }
    };
    struct[[= ::foundation::brand::arena_member_brand{}]] Large final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{std::size_t{1} << 20};
        }
    };
    ::foundation::alloc::EpochArena<Small> small = ::foundation::alloc::mint_epoch_arena<Small>(Bytes{4096});
    ::foundation::alloc::EpochArena<Large> large = ::foundation::alloc::mint_epoch_arena<Large>(Bytes{4096});
};

int main() {
    auto memory = ::foundation::alloc::try_back_epoch_arena<Owner::Small>(Bytes{4096}).expect("the host has a page");
    auto const arena = ::foundation::alloc::mint_epoch_arena<Owner::Large>(std::move(memory));
    return static_cast<int>(arena.retained_bytes());
}
