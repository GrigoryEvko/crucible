// The compile-time checks of crucible/ScalarTail.h.

#include <crucible/ScalarTail.h>

#include <cstddef>
#include <type_traits>

namespace crucible {

// A tail is one record of the tail ring of the metadata log and one record of
// a trace file, 176 bytes with no implicit pad, so a copy of its bytes is the
// record:
//   bytes   0 to 127   the values
//   bytes 128 to 143   the positions
//   bytes 144 to 159   the tags
//   byte  160          the count
//   bytes 161 to 167   the pad
//   bytes 168 to 175   the position of the op
static_assert(sizeof(ScalarTail) == 176);
static_assert(alignof(ScalarTail) == 8);
static_assert(std::is_trivially_copyable_v<ScalarTail>);
static_assert(std::has_unique_object_representations_v<ScalarTail>);

// A scalar of the tail of an op of a region: the value, the position, the tag
// and six bytes of pad.
static_assert(sizeof(ScalarTailSlot) == 16);
static_assert(std::is_trivially_copyable_v<ScalarTailSlot>);
static_assert(std::has_unique_object_representations_v<ScalarTailSlot>);

// The tail of an op of a run of ops is one word.
static_assert(sizeof(OpTail) == sizeof(uint32_t));
static_assert(std::is_trivially_copyable_v<OpTail>);

// A new tail is empty and well formed, and a full tail takes no more scalars.
static_assert([] {
    ScalarTail tail{};
    if (!tail.empty() || !tail.is_well_formed()) return false;
    for (uint8_t position = 4; position < 4 + kScalarTailCapacity; ++position) {
        if (!tail.try_append(int64_t{position}, position, ScalarType2::FLOAT)) return false;
    }
    return tail.size() == kScalarTailCapacity && !tail.try_append(0, 99, ScalarType2::INT) && tail.is_well_formed();
}());

// A position before the fifth argument, or a position out of order, is no
// tail of a recording path.
static_assert([] {
    ScalarTail early{};
    static_cast<void>(early.try_append(1, 3, ScalarType2::FLOAT));
    ScalarTail reversed{};
    static_cast<void>(reversed.try_append(1, 9, ScalarType2::FLOAT));
    static_cast<void>(reversed.try_append(2, 8, ScalarType2::FLOAT));
    return !early.is_well_formed() && !reversed.is_well_formed();
}());

// The tail of no op names no index.
static_assert(!OpTail{}.has_tail() && OpTail{}.index().is_none());
static_assert(OpTail::at(3).index().value_or(0) == 3);

}  // namespace crucible
