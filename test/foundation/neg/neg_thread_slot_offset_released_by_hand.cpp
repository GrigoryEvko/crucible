// Negative-compile test. This file must fail to compile.
//
// The end of a slot offset is the one release of its run.  The base has no
// door that releases the run of a live offset, so no program releases a run
// two times and frees the cell of a later owner.
//
// Expected diagnostic: the namespace foundation has no release_slot_offset.

#include <foundation/SlotCell.h>

#include <cstdint>
#include <utility>

int main() {
    auto first = ::foundation::mint_slot_offset<std::uint64_t>();
    auto const release = [&first]() noexcept { ::foundation::release_slot_offset(std::move(first)); };
    release();
    auto const later_owner = ::foundation::mint_slot_offset<std::uint64_t>();
    release();
    return static_cast<int>(later_owner.byte_offset());
}
