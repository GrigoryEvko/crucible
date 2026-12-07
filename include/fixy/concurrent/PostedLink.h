#pragma once

// The wait door of one posted link (post_and_wait).  A thread posts a link of
// an object of its frame into a slot that a reader thread reads, and it waits
// until the reader is done with the object.  The link names an object that
// ends with the frame of the poster, so the door holds the whole lend: it
// stores the link, calls the wait body one time, and reads the slot at its end.
// The reader takes the link from the slot, and it clears the slot before it
// signals the end that the wait body waits for.  When the slot still names
// the posted object at the end of the door, the door ends the process.  The
// end of the lend is a fact of the other thread, so no type carries it: the
// door checks it one time, at the boundary of the two threads.
//
// The part that no check sees: the reader must not use the link after it
// signals the end.  The poster then returns, and its frame ends the object.
// A copy of the link that the reader keeps past its signal names a dead
// object.  The end check reads the slot, and no copy of the link.
//
// The rule view-escape reads a call of the door as no store of the posted
// object: the slot keeps an Option of a Ref of T const, and the posted object comes in
// at T const&, so the class of the slot does not keep the class of the object
// (the stores into a holder of utils/tools/quarantine/escape.cpp).  So the
// parameter of the posted object takes no lifetime mark: the mark states a
// store that outlives the call, and this store ends in the call.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Ref.h>

#include <type_traits>

namespace fixy::concurrent {

// The link of an object of T that a slot holds, on the brand that T states as
// its brand_type: to() gives a link of each object of T that brand, so the slot
// takes no link of an object of a different kind.
template <class T>
    requires ::foundation::brand::IsBranded<T>
using PostedLink = ::foundation::core::Option<::foundation::core::Ref<T const, ::foundation::brand::brand_of_t<T>>>;

// A wait body of post_and_wait: the door calls it with no argument and no
// throw, and it passes the gates of a frame body (FrameGates of
// foundation/core/DoorGates.h): it holds no linear value, and it stores no
// borrow outside the frame.
template <class Wait>
concept PostWait = std::is_nothrow_invocable_v<Wait&> && ::foundation::core::FrameGates<Wait>;

namespace detail {

// The fatal exit of a door whose slot still names the posted object after the
// wait body returned.
[[noreturn]] CRUCIBLE_COLD inline void refuse_held_link_() noexcept {
    ::foundation::core::fatal(
        "post_and_wait: the slot still names the posted object after the wait: the reader must take the link and "
        "clear the slot before it signals the end");
}

}  // namespace detail

// Stores the link of posted into slot when slot holds expected, calls wait one
// time, and gives Unit.  A refused compare stores nothing, calls no wait, and
// gives the refusal with the value that slot held.  After the wait, the door
// reads slot with acquire order, and it ends the process when slot still names
// posted.  Complexity: one compare-and-swap, one call of wait, and one load.
template <class T, class Wait>
    requires PostWait<Wait>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<PostedLink<T>>>
post_and_wait(::foundation::core::Atomic<PostedLink<T>>& slot, PostedLink<T> expected, T const& posted,
              Wait&& wait) noexcept {
    PostedLink<T> const link = ::foundation::core::some(::foundation::core::to(posted));
    auto stored = slot.cas_acq_rel(expected, link);
    if (stored.is_err()) {
        return stored;
    }
    ::foundation::linear::call_lent(wait);
    if (::foundation::core::same_target(slot.load_acquire(), link)) [[unlikely]] {
        detail::refuse_held_link_();
    }
    return stored;
}

// A posted temporary ends at the end of the full expression, before the
// reader takes the link.
template <class T, class Wait>
void post_and_wait(::foundation::core::Atomic<PostedLink<T>>& slot, PostedLink<T> expected, T const&& posted,
                   Wait&& wait) = delete("a posted link of a temporary names an object that ends at the end of the "
                                         "full expression: post an object of the frame of the caller");

}  // namespace fixy::concurrent
