// The compile-time checks of foundation/core/ChannelOwner.h.

#include <foundation/core/ChannelOwner.h>

#include <foundation/Pinned.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Ref.h>

#include <utility>

namespace foundation::core::detail::channel_owner_self_test {

// Two channels that do not move, and an end of the first one.
struct whole_of_channel {};
template <class Item>
struct pinned_channel : ::foundation::Pinned<pinned_channel<Item>> {
    static constexpr int channel_form = 0;
    using whole_tag = whole_of_channel;
    Item item{};
};
using channel_of_int = pinned_channel<int>;
struct end_of_int {
    static constexpr int channel_form = 0;
};

template <class Part>
struct holds {
    Part part{};
};
using box_of_int = Box<channel_of_int>;
using box_of_holder = Box<holds<channel_of_int>>;

// A body with one capture, by value or by reference.  No code calls the two functions.
template <class Capture>
auto capture_value(Capture held) noexcept {
    return [held = static_cast<Capture&&>(held)]() noexcept {};
}
template <class Object>
auto capture_reference(Object& held) noexcept {
    return [&held]() noexcept {};
}
template <class Capture>
using value_body = decltype(capture_value(std::declval<Capture>()));
template <class Object>
using reference_body = decltype(capture_reference(std::declval<Object&>()));

// ── a body that reaches an owner ────────────────────────────────────

// An owner that the body holds or can write is a hit, also behind a pointer, in a
// class that a capture names, in a closure behind a capture, and through a class that
// the owner owns.
static_assert(!ReachesNoOwnerOf<value_body<box_of_int>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_int>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<box_of_int*>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<reference_body<Option<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<holds<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_holder>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<reference_body<Box<holds<box_of_int>>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<reference_body<box_of_int>>, channel_of_int>);

// A reference to the channel, an end, a const owner, and an owner of a different
// class end no channel of the class.
static_assert(ReachesNoOwnerOf<reference_body<channel_of_int>, channel_of_int>
              && ReachesNoOwnerOf<value_body<end_of_int>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<holds<channel_of_int>>, channel_of_int>);
static_assert(ReachesNoOwnerOf<reference_body<box_of_int const>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<box_of_int>, pinned_channel<long>>);
// The walk goes one borrow deep, so it does not follow the pointer of an object.
static_assert(ReachesNoOwnerOf<reference_body<holds<box_of_int*>>, channel_of_int>);

// A const pointer and a const Ref still give a write of the owner, in a capture by value
// and by reference, and inside a class or an Option that the body holds.
struct ref_brand {};
using ref_of_box = Ref<box_of_int, ref_brand>;
static_assert(!ReachesNoOwnerOf<reference_body<box_of_int* const>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_int*>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<holds<box_of_int* const>>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<value_body<ref_of_box>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<ref_of_box const>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<Option<ref_of_box>>, channel_of_int>);
// A pointer and a Ref of a const owner give no write.
static_assert(ReachesNoOwnerOf<value_body<box_of_int const*>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<box_of_int const* const>, channel_of_int>
              && ReachesNoOwnerOf<value_body<Ref<box_of_int const, ref_brand>>, channel_of_int>);

// A class that the unit only declares is clear, also behind an owner, and the answer
// stops no build.
struct declared_only;
static_assert(ReachesNoOwnerOf<value_body<declared_only*>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<declared_only>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<holds<declared_only*>>, channel_of_int>);
// After the definition of the class, a second body that names it gets the answer of the
// definition.
struct declared_first;
static_assert(ReachesNoOwnerOf<value_body<declared_first*>, channel_of_int>);
struct declared_first {
    explicit declared_first(box_of_int&& wire) noexcept : wire_{static_cast<box_of_int&&>(wire)} {}

private:
    box_of_int wire_;
};
static_assert(!ReachesNoOwnerOf<reference_body<declared_first*>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<declared_first>, channel_of_int>);

// A HandoffSlot holds its value in raw words, and the gate reads that value too.
struct slot_filler {};
struct slot_role {};
template <class Value>
using slot_of = HandoffSlot<Value, slot_filler, slot_role>;
static_assert(!ReachesNoOwnerOf<reference_body<slot_of<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<slot_of<holds<box_of_int>>>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<slot_of<Box<int>>>, channel_of_int>);

// ── two bodies of one call ──────────────────────────────────────────

using borrows_channel = reference_body<channel_of_int>;
using owns_channel = value_body<box_of_int>;

// One body owns the channel that the other one names, in each order, and also when a
// third body stands between them.
static_assert(!EndNoChannelOfAnother<borrows_channel, owns_channel>
              && !EndNoChannelOfAnother<owns_channel, borrows_channel>
              && !EndNoChannelOfAnother<borrows_channel, value_body<int>, owns_channel>);
// The other body can name the channel as const, through a pointer or a Ref, in a class, in a
// closure, and through the owner.
static_assert(!EndNoChannelOfAnother<reference_body<channel_of_int const>, owns_channel>
              && !EndNoChannelOfAnother<value_body<channel_of_int const*>, owns_channel>
              && !EndNoChannelOfAnother<value_body<Ref<channel_of_int, ref_brand>>, owns_channel>);
static_assert(!EndNoChannelOfAnother<reference_body<holds<channel_of_int>>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<borrows_channel>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<box_of_int const>, owns_channel>
              && !EndNoChannelOfAnother<owns_channel, value_body<box_of_int const*>>);

// The other body can also name the channel behind a borrow that an object holds: a class with
// a pointer, a reference or a Ref, a list of Refs, and a pointer to a pointer.
using ref_of_channel = Ref<channel_of_int, ref_brand>;
struct borrowing_side {
    channel_of_int& wire;
    int sent = 0;
};
struct side_in_a_class {
    borrowing_side side;
};
static_assert(!EndNoChannelOfAnother<reference_body<holds<channel_of_int*>>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<borrowing_side>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<side_in_a_class const>, owns_channel>
              && !EndNoChannelOfAnother<value_body<holds<ref_of_channel>*>, owns_channel>);
static_assert(!EndNoChannelOfAnother<reference_body<FixedArray<ref_of_channel, 2>>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<HeapArray<ref_of_channel>>, owns_channel>
              && !EndNoChannelOfAnother<reference_body<Option<ref_of_channel>>, owns_channel>
              && !EndNoChannelOfAnother<value_body<channel_of_int* const*>, owns_channel>);
// The walk stops at an object that names itself, and a borrow of a different channel is no hit.
struct links_itself : holds<links_itself*> {};
static_assert(EndNoChannelOfAnother<reference_body<links_itself>, owns_channel>
              && EndNoChannelOfAnother<reference_body<holds<pinned_channel<long>*>>, owns_channel>);

// Two bodies that borrow the channel leave its owner in the frame around the call.
static_assert(EndNoChannelOfAnother<borrows_channel, borrows_channel>
              && EndNoChannelOfAnother<borrows_channel, reference_body<box_of_int const>>);
// A body that captures the object around the call, as a capture of this does, reaches the owner
// in it.  The body that captures only the members that it needs reaches none.
struct station {
    box_of_int wire;
    int got = 0;
};
static_assert(!EndNoChannelOfAnother<borrows_channel, value_body<station*>>
              && EndNoChannelOfAnother<borrows_channel, reference_body<int>>);
// A body can own a channel that no other body names: a channel of a different class, and a
// channel of its own beside an owner of a second one.
static_assert(EndNoChannelOfAnother<borrows_channel, value_body<Box<pinned_channel<long>>>>
              && EndNoChannelOfAnother<owns_channel, owns_channel>);
static_assert(EndNoChannelOfAnother<owns_channel, value_body<int>> && EndNoChannelOfAnother<owns_channel>);

}  // namespace foundation::core::detail::channel_owner_self_test
