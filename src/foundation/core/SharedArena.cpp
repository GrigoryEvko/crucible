// The start and the end of the block of a shared arena (foundation/core/SharedArena.h).

#include <foundation/core/SharedArena.h>

#include <foundation/core/AllocTag.h>
#include <foundation/core/ArenaShare.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace foundation::core::detail {

// Only a SharedArenaBlock builds a count, as its base, so the count is a part of a block.
void ArenaShareCount::end_block_() noexcept { SharedArenaBlock::end_(static_cast<SharedArenaBlock&>(*this)); }

// The end of the Box runs the end of the arena, and then it gives the storage of the block back.
void SharedArenaBlock::end_(SharedArenaBlock& block) noexcept {
    using Key = box_word_key<SharedArenaBlock>;
    BoxCell<SharedArenaBlock, SharedArenaBlock> cell = block.self_;
    Box<SharedArenaBlock> const last = claim_box(std::move(cell).open(Key{}), Key{});
}

owner::SharedArenaState SharedArenaBlock::open_(Alloc allocation, ArenaBlockSize block_size) noexcept {
    using Key = box_word_key<SharedArenaBlock>;
    SharedArenaBlock* place = nullptr;
    Box<SharedArenaBlock> box = mint_box<SharedArenaBlock>(allocation, block_size, place);
    place->self_ = std::move(box).release_to_word(Key{}).seal(Key{});
    return owner::SharedArenaState{place};
}

}  // namespace foundation::core::detail
