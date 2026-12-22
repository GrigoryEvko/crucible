// The compile-time checks of foundation/alloc/AmbientBlock.h.

#include <foundation/alloc/AmbientBlock.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <type_traits>

namespace foundation::alloc {

namespace ambient_block_check {

using Door = detail::AmbientBlockDoor;

// The door takes a count of bytes, and no call gives it a raw number.  The
// take gives one word, the second take gives the refusal, and the release
// gives nothing.
static_assert(std::is_same_v<decltype(&Door::take), AddressWord (*)(core::ByteCount) noexcept>);
static_assert(std::is_same_v<decltype(&Door::take_or_refusal),
                             core::Result<AddressWord, TakeRefusal> (*)(core::ByteCount) noexcept>);
static_assert(std::is_same_v<decltype(&Door::release), void (*)(AddressWord, core::ByteCount) noexcept>);
static_assert(!std::is_invocable_v<decltype(&Door::take), std::size_t>);
static_assert(!std::is_default_constructible_v<Door>);

// The rounded bytes of a layout name the class of the layout.  A block of
// 2 MiB is the largest slot, and one step more is a span.
[[nodiscard]] consteval bool names_the_class_of(Layout layout) {
    return class_of_rounded_bytes(rounded_bytes_of(layout)) == class_for(layout);
}
static_assert(names_the_class_of(Layout::of_bytes<1, 1>()) && names_the_class_of(Layout::of_bytes<100, 64>()));
static_assert(names_the_class_of(Layout::of_bytes<100, 4096>()));
static_assert(rounded_bytes_of(Layout::of_bytes<100, 64>()).raw() == 128);
static_assert(class_of_rounded_bytes(core::ByteCount{kLargestSlotBytes}).is_some());
static_assert(class_of_rounded_bytes(core::ByteCount{kLargestSlotBytes + 16}).is_none());

}  // namespace ambient_block_check

}  // namespace foundation::alloc
