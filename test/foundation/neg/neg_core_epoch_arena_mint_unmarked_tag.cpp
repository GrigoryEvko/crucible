// mint_epoch_arena takes a member tag only.  A class with no mark of an arena
// tag names no kind of arena, so the mint refuses it.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>

struct Unmarked final {};

int main() {
    auto const arena = ::foundation::alloc::mint_epoch_arena<Unmarked>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
    return static_cast<int>(arena.retained_bytes());
}
