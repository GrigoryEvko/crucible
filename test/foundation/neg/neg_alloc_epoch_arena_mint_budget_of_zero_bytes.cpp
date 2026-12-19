// The budget of a tag is above zero bytes and at most kMaxEpochBudgetBytes.
// The mint reads the budget at compile time, so a tag that states a budget of
// zero bytes does not compile, and the error names the rule.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{0};
        }
    };
    ::foundation::alloc::EpochArena<Scratch> scratch = ::foundation::alloc::mint_epoch_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() {
    Owner const owner{};
    return static_cast<int>(owner.scratch.retained_bytes());
}
