// The compile-time checks of crucible/ScalarTail.h.

#include <crucible/ScalarTail.h>

#include <foundation/reflect/ReflectionList.h>

#include <cstddef>
#include <type_traits>

namespace crucible {

// A tail is one record of the tail ring of the metadata log and one record of
// a trace file, 176 bytes with no implicit pad, so a copy of its bytes is the
// record:
//   bytes   0 to 127   the values
//   bytes 128 to 143   the positions
//   bytes 144 to 159   the kind bytes
//   byte  160          the count
//   bytes 161 to 167   the pad
//   bytes 168 to 175   the position of the op
static_assert(sizeof(ScalarTail) == 176);
static_assert(alignof(ScalarTail) == 8);
static_assert(std::is_trivially_copyable_v<ScalarTail>);
static_assert(std::has_unique_object_representations_v<ScalarTail>);

// A scalar of the tail of an op of a region: the value, the position, the
// tag, the role and five bytes of pad.
static_assert(sizeof(ScalarTailSlot) == 16);
static_assert(std::is_trivially_copyable_v<ScalarTailSlot>);
static_assert(std::has_unique_object_representations_v<ScalarTailSlot>);

// The tail of an op of a run of ops is one word.
static_assert(sizeof(OpTail) == sizeof(uint32_t));
static_assert(std::is_trivially_copyable_v<OpTail>);

// The largest value of an enumerator of ScalarType2, from the enumerators
// that the type declares.  A new tag above it moves the bound.
[[nodiscard]] consteval uint32_t largest_tag() noexcept {
    static constexpr ::foundation::reflect::ReflectionList enumerators =
        ::foundation::reflect::reflection_list(std::meta::enumerators_of(^^ScalarType2));
    uint32_t largest = 0;
    for (const std::meta::info enumerator : enumerators) {
        const uint32_t value = ::fixy::bit_cast<uint8_t>(std::meta::extract<ScalarType2>(enumerator));
        if (value > largest) largest = value;
    }
    return largest;
}

// Each tag fits below the role in a kind byte: no tag uses bit 6 or 7.  And
// each role fits in the two bits above the tag.
static_assert(largest_tag() < (uint32_t{1} << kTailTagBits));
static_assert(::fixy::bit_cast<uint8_t>(TailRole::LEFT_OUT) < (1u << (8 - kTailTagBits)));

// Each tag and each role gives a kind byte that decodes to them, and a byte
// with a tag bit past the names decodes to nothing, for each role.
static_assert(tail_kind_of(tail_kind_byte(ScalarType2::NONE, TailRole::LENGTH))
                  .match(
                      [](ScalarTailSlot slot) noexcept {
                          return slot.tag == ScalarType2::NONE && slot.role == TailRole::LENGTH;
                      },
                      [] noexcept { return false; }));
static_assert(tail_kind_of(0x04).is_none() && tail_kind_of(0xC4).is_none());

// The slot of the count of the tensors with no record.
[[nodiscard]] constexpr ScalarTailSlot left_out_slot(int64_t count) noexcept {
    return ScalarTailSlot{.value = count, .role = TailRole::LEFT_OUT};
}

// A new tail is empty and well formed.  The value scalars stop at
// kTailValueCapacity, so the mark of the lengths and the count of the tensors
// with no record keep their slots, and a full tail takes no more scalars.
static_assert([] {
    ScalarTail tail{};
    if (!tail.empty() || !tail.is_well_formed()) return false;
    for (uint8_t position = 4; position < 4 + kTailValueCapacity; ++position) {
        if (!tail.try_append(int64_t{position}, position, ScalarType2::FLOAT)) return false;
    }
    if (tail.try_append(0, 99, ScalarType2::INT)) return false;
    const bool is_marked =
        tail.try_append_slot(ScalarTailSlot{.position = kSaturatedLengths, .role = TailRole::LENGTH});
    if (!is_marked || tail.size() != kTailListCapacity || !tail.is_well_formed()) return false;
    return tail.try_append_slot(left_out_slot(3)) && tail.size() == kScalarTailCapacity
        && tail.data_count() == kTailValueCapacity && tail.is_well_formed() && !tail.try_append_slot(left_out_slot(3));
}());

// The count of the tensors with no record is the last scalar of a tail, at the
// position 0, above zero, and alone.  It needs no scalar before it.
static_assert([] {
    const auto tail_of = [](::fixy::View<const ScalarTailSlot> slots) noexcept {
        ScalarTail tail{};
        for (const ScalarTailSlot& slot : slots)
            static_cast<void>(tail.try_append_slot(slot));
        return tail;
    };
    const ScalarTailSlot value{.value = 1, .position = 9, .tag = ScalarType2::FLOAT};
    const ::fixy::FixedArray<ScalarTailSlot, 1> alone{left_out_slot(9)};
    const ::fixy::FixedArray<ScalarTailSlot, 2> after_value{value, left_out_slot(1)};
    const ::fixy::FixedArray<ScalarTailSlot, 2> before_value{left_out_slot(1), value};
    const ::fixy::FixedArray<ScalarTailSlot, 2> twice{left_out_slot(1), left_out_slot(1)};
    const ::fixy::FixedArray<ScalarTailSlot, 1> zero{left_out_slot(0)};
    const ::fixy::FixedArray<ScalarTailSlot, 1> placed{
        ScalarTailSlot{.value = 1, .position = 1, .role = TailRole::LEFT_OUT}};
    return tail_of(alone.view()).is_well_formed() && tail_of(after_value.view()).is_well_formed()
        && !tail_of(before_value.view()).is_well_formed() && !tail_of(twice.view()).is_well_formed()
        && !tail_of(zero.view()).is_well_formed() && !tail_of(placed.view()).is_well_formed();
}());

// The values and the marks of the scalars of a tail give the same tail again, for
// each count of scalars and each role.  The copy has no position in the trace ring.
// Each fourth scalar is a data scalar, and data_count counts no other one.
static_assert(sizeof(TailMark) == 2 && std::has_unique_object_representations_v<TailMark>);
static_assert([] {
    ScalarTail tail{};
    for (uint32_t count = 0;; ++count) {
        if (tail.data_count() != (count + 3) / 4) return false;
        ScalarTail again{};
        for (const TailIndex index : ::fixy::IndexRange<kScalarTailCapacity>{}) {
            if (index.raw() < tail.size()) again.append_marked(tail.value(index), tail.mark(index));
        }
        if (!(again == tail)) return false;
        const bool is_appended = tail.try_append_slot(ScalarTailSlot{
            .value = -int64_t{count} - 1,
            .position = ::fixy::wrapping_narrow<uint8_t>(250 + count),
            .tag = count % 2 == 0 ? ScalarType2::FLOAT : ScalarType2::NONE,
            .role =
                ::fixy::enum_from<TailRole>(::fixy::wrapping_narrow<uint8_t>(count % 4)).expect("a role is below 4")});
        if (!is_appended) return tail.size() == kScalarTailCapacity;
    }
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

// The tail of an op with a data scalar and two lists.
[[nodiscard]] constexpr ScalarTail tail_of_lengths(::fixy::View<const ScalarTailSlot> lengths) noexcept {
    ScalarTail tail{};
    static_cast<void>(tail.try_append(7, 5, ScalarType2::FLOAT));
    for (const ScalarTailSlot& length : lengths)
        static_cast<void>(tail.try_append_slot(length));
    return tail;
}

[[nodiscard]] constexpr ScalarTailSlot length_slot(uint8_t list, int64_t length) noexcept {
    return ScalarTailSlot{.value = length, .position = list, .role = TailRole::LENGTH};
}

// The lengths of each list in the order of the lists are well formed, and so
// is the mark alone.  One length, a list out of order, a length past
// kMaxTailLength, a mark with a length, and a value scalar after a length
// are not.  The follow binds only the data scalar.
static_assert([] {
    const ::fixy::FixedArray<ScalarTailSlot, 2> two{length_slot(0, 3), length_slot(1, 255)};
    const ::fixy::FixedArray<ScalarTailSlot, 1> mark{length_slot(kSaturatedLengths, 0)};
    const ::fixy::FixedArray<ScalarTailSlot, 1> one{length_slot(0, 3)};
    const ::fixy::FixedArray<ScalarTailSlot, 2> swapped{length_slot(1, 3), length_slot(0, 3)};
    const ::fixy::FixedArray<ScalarTailSlot, 2> long_list{length_slot(0, 3), length_slot(1, 256)};
    const ::fixy::FixedArray<ScalarTailSlot, 3> marked_too{length_slot(0, 3), length_slot(1, 3),
                                                           length_slot(kSaturatedLengths, 0)};
    const ::fixy::FixedArray<ScalarTailSlot, 3> value_after{
        length_slot(0, 3), length_slot(1, 3), ScalarTailSlot{.value = 1, .position = 9, .tag = ScalarType2::FLOAT}};
    const ScalarTail held = tail_of_lengths(two.view());
    return held.is_well_formed() && held.data_count() == 1 && held.size() == 3
        && tail_of_lengths(mark.view()).is_well_formed() && !tail_of_lengths(one.view()).is_well_formed()
        && !tail_of_lengths(swapped.view()).is_well_formed() && !tail_of_lengths(long_list.view()).is_well_formed()
        && !tail_of_lengths(marked_too.view()).is_well_formed()
        && !tail_of_lengths(value_after.view()).is_well_formed();
}());

// The tail of no op names no index.
static_assert(!OpTail{}.has_tail() && OpTail{}.index().is_none());
static_assert(OpTail::at(3).index().value_or(0) == 3);

}  // namespace crucible
