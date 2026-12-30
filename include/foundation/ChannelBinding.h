#pragma once

// The binding of a channel handle to its channel: a pointer that a move
// clears.  ChannelIdentity names the instance of a binding by equality
// only.  EndpointClaim, at the foot of this file, keeps one live handle of
// each linear role of a channel.
//
// A handle that holds its channel by reference or by plain pointer keeps
// that binding when it is moved from, because a defaulted move copies a
// pointer and cannot reseat a reference.  The moved-from handle then goes
// on pushing and popping, although its Permission or its pool share now
// belongs to the handle it was moved into.  Two producers run where the
// type counted one.  On a pool-backed channel the moved-from producer
// also pushes during the exclusive window, which assumes that every
// producer is out.
//
// A C++ move is an affine use of the source: the source can still be
// dropped, and it must not be used again.  The language checks the first
// half and not the second.  This binding makes the second half hold at
// run time.  The move hands the pointer on and leaves the source empty,
// and every use checks that the binding is still there.  The check is one
// comparison on the pointer that the operation loads anyway, and a failed
// check ends the process through a cold path that does not return.
//
// The check is a fatal invariant and not a contract, because it must hold
// under every contract semantic.  Under ignore a contract check is absent.
// Under observe and enforce GCC does not treat the violation as the end of
// the path, and at -O3 it then sees the use go on through the null pointer.
// A use through a null pointer is undefined behaviour, and no build flag
// makes it a reliable trap: it reads or writes the channel member at its
// offset from address zero, and the member of a large channel lies far
// past the unmapped first page.  The failed check calls a function that
// does not return, and no path reaches the use.
//
// The check stays at run time because the compile-time rules do not refuse
// each route to a moved-from handle.  The rule use-after-move refuses a use
// of a moved local and of a plain reference to it.  The kind moved-use of
// the rule view-escape also refuses a use after these routes:
//
//   - a move through a callee that takes the handle by lvalue reference
//   - a read through a pointer local of the handle
//   - a try_ call that takes the handle by value and does not succeed
//   - a consuming member that unbinds the handle and moves no whole object,
//     such as release() && or close() &&, then a use through a second name,
//     after a callee that makes the call, or after a closure that makes it
//   - a move or an unbind through a callee with no body in the unit that takes
//     the handle by lvalue reference: the kind hidden-move refuses such a body
//     in its own unit, so the caller reads the call as no move with reason
//   - a consuming call of a callee with no body in the unit that is no try_
//     door, then a use through a second name: the call counts as a move
//   - a callee that takes the handle by a raw pointer
//   - a callee that takes a holder by lvalue reference and moves or closes one
//     handle that the holder has as a member
//   - a move of an element of an array at an index that the unit does not know
//   - a Ref of foundation::core::to(handle), taken before the move
//   - a handle that an owner of the base holds, when the move and the use each
//     take it through a door of the owner, as *box of a Box or at() of a Record
//   - a function that takes the handle by lvalue reference and moves it out,
//     when the code takes that function as a value, as a function pointer
//   - a closure that captures the handle by reference, and a call of the
//     closure after the move
//   - a function with no body in the unit that takes a holder by lvalue
//     reference and moves the handle out of a public member of the holder: the
//     kind hidden-move refuses such a body in its own unit
//
// These routes to a moved-from or unbound handle compile:
//
//   - a handle that a class holds as a member, when a member function moves it
//     and the same function or a later call uses it: the order of two member
//     calls is a state of the object, and only the run time knows it
//   - a destructor that uses the handle, as the destructor of a scope guard
//     does, when the guard took the handle by reference before the move: the
//     end of a scope is no use that the walk reads
//
// So the check runs in each build, Release too.  It stays, because the first
// route has no answer before the run time.
//
// A handle that declares its own move operations defaulted gets this
// behaviour with no further code.  A handle that turns into a handle of
// another state, such as a close() that consumes the open handle, moves
// the binding into the new handle so that the consumed one is left empty.
//
// The permissioned channels of fixy/concurrent and crucible/
// PermissionedMetaLog.h hold their channel through this binding.

#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>

#include <type_traits>
#include <utility>

namespace foundation {

// The identity of the channel instance that a binding names.  Two
// identities compare equal when they name one instance, and an identity
// gives no access to the channel.  A pipeline compares the identity of the
// producer of one stage with the identity of the consumer of the next.
// An identity holds the address of its channel as an AddressKey of
// foundation/core/Ref.h, which compares and gives no pointer back.  So no
// code reads the channel through it, it moves between threads and two
// threads read it at once (foundation/Transfer.h).  The identity holds no
// borrow, so a channel that holds its own identity holds no borrow either,
// and the rule view-escape reads a Ref of a local channel as a borrow of
// that channel.
template <typename Channel>
class[[= ::foundation::transfer::sendable{}]][[= ::foundation::transfer::shareable{}]] ChannelIdentity {
public:
    constexpr ChannelIdentity() noexcept = default;
    explicit ChannelIdentity(Channel const* instance) noexcept
        : instance_{::foundation::core::mint_address_key(instance)} {}

    // False for the identity of a handle that was moved from or consumed.
    [[nodiscard]] constexpr bool is_bound() const noexcept {
        return !(instance_ == ::foundation::core::AddressKey::of_null());
    }

    [[nodiscard]] friend constexpr bool operator==(ChannelIdentity const& left, ChannelIdentity const& right) noexcept {
        return left.instance_ == right.instance_;
    }

private:
    ::foundation::core::AddressKey instance_ = ::foundation::core::AddressKey::of_null();
};

// The key of a binding to a channel of the type Channel.  Only Channel and
// its nested handles build one, for the handles that the channel makes, so
// no other code binds a handle to an object that is no channel.  The seal
// closes the byte routes to a key.
template <typename Channel>
class BindingKey final {
    friend Channel;
    constexpr BindingKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A binding points at a channel that its handles on several threads use at
// once by design.  So it moves between threads as a reference to its
// channel does: only when two threads can write the channel
// (foundation/Transfer.h).  Each channel states that with synchronized{}
// and its reason.  A binding owns nothing, so a value that holds one is not
// SendableOwned, and no channel takes a handle as its value.
//
// The constructor takes the key of the channel, BindingKey<Channel>, which
// only the channel builds.
template <typename Channel>
class[[= ::foundation::transfer::refers{^^Channel}]][[= ::foundation::transfer::names_one_object{}]] ChannelBinding {
public:
    using channel_type = Channel;

    explicit constexpr ChannelBinding(Channel& channel, BindingKey<Channel> /*key*/) noexcept : channel_{&channel} {}

    ChannelBinding(const ChannelBinding&) = delete("a copy would bind a second handle to the channel of the first one");
    ChannelBinding&
    operator=(const ChannelBinding&) = delete("a copy would bind a second handle to the channel of the first one");

    constexpr ChannelBinding(ChannelBinding&& other) noexcept : channel_{std::exchange(other.channel_, nullptr)} {}

    // Kept for the handles that allow move assignment.  A handle that
    // binds to one channel for life deletes its own.
    constexpr ChannelBinding& operator=(ChannelBinding&& other) noexcept {
        channel_ = std::exchange(other.channel_, nullptr);
        return *this;
    }

    ~ChannelBinding() = default;

    // The check sits in the run-time branch only.  A constant evaluation
    // cannot read through a null pointer anyway, and GCC refuses a contract
    // whose condition reads a run-time object while it tries to fold a
    // const initializer, which every inline function here is exposed to.
    // The report of a failed check is an out-of-line cold function, so the
    // use holds one test and one branch, and no setup of the report.
    [[nodiscard, gnu::always_inline]] constexpr Channel* operator->() const noexcept {
        if !consteval {
            if (channel_ == nullptr) [[unlikely]] {
                unbound_abort_();
            }
        }
        return channel_;
    }

    [[nodiscard, gnu::always_inline]] constexpr Channel& operator*() const noexcept {
        if !consteval {
            if (channel_ == nullptr) [[unlikely]] {
                unbound_abort_();
            }
        }
        return *channel_;
    }

    // For a consuming member that ends the handle without moving it into
    // another handle, such as one that hands its Permission back.  A handle
    // that holds an EndpointClaim gives the claim back before it unbinds.
    // The annotation unbinds_holder makes the kind moved-use read the call as
    // the end of the handle that holds the binding.
    [[= ::foundation::linear::unbinds_holder{}]] constexpr void unbind() noexcept { channel_ = nullptr; }

    // False only for a handle that was moved from or consumed.  The annotation
    // tests_full makes it the state test that the kind moved-use permits after
    // a move or an unbind.
    [[= ::foundation::linear::tests_full{}]] [[nodiscard]] constexpr bool is_bound() const noexcept {
        return channel_ != nullptr;
    }

    // The identity of the channel instance.  The identity of a handle that
    // was moved from or consumed is not bound.
    [[nodiscard]] constexpr ChannelIdentity<Channel> identity() const noexcept {
        return ChannelIdentity<Channel>{channel_};
    }

private:
    // The report of a use of a binding that a move or an unbind emptied.  It
    // takes no argument, so the branch of a use calls it with no setup.
    [[noreturn]] CRUCIBLE_COLD static void unbound_abort_() noexcept {
        ::foundation::detail::fail_invariant("fatal invariant", "channel_ != nullptr", __FILE__, __LINE__);
    }

    Channel* channel_;
};

// One linear role of a channel, which at most one live handle holds.
//
// A permission brand tells apart two channels when their roots come from
// two call sites.  Nothing in a type tells apart two roots of one call site: a
// site that runs two times mints two tokens of one brand, and each token
// opens the role.  This is fact 2 of foundation/Brand.h: the brand of a mint
// that gives a value out names its call site, and a run-time id tells apart
// two runs of the site.  The claim is that run-time id here.  The channel takes
// the claim before it builds a handle, and the handle releases the claim
// when it ends.  So a second live handle of one role ends the process, and
// a handle made after the first one ended takes the role again.
//
// The claim costs one exchange when the channel builds a handle and one
// store when the handle ends, and nothing on a push or a pop.  The exchange acquires
// what the last holder released, so a new holder sees each write of the
// last one.
//
// Two threads take and release one claim at the same time through its one
// member, an Atomic of the base.  So the class is Synchronized by its
// structure, and it states no transfer fact (the shared write in
// foundation/Transfer.h).
class EndpointClaim {
public:
    constexpr EndpointClaim() noexcept = default;

    EndpointClaim(const EndpointClaim&) = delete("a claim belongs to one channel, and the channel does not move");
    EndpointClaim&
    operator=(const EndpointClaim&) = delete("a claim belongs to one channel, and the channel does not move");
    EndpointClaim(EndpointClaim&&) = delete("a claim belongs to one channel, and the channel does not move");
    EndpointClaim& operator=(EndpointClaim&&) = delete("a claim belongs to one channel, and the channel does not move");
    ~EndpointClaim() = default;

    // Takes the role for a new handle, or ends the process when a live
    // handle holds it.  The detail names the role in the report.
    // The check stands for fact 2 of foundation/Brand.h, because no type tells two runs of one site apart.
    void take(::foundation::core::TextView detail) noexcept {
        if (held_.exchange_acq_rel(true)) [[unlikely]] {
            second_holder_abort_(detail);
        }
    }

    // The handle that holds the role calls this when it ends.
    void release() noexcept { held_.store_release(false); }

    [[nodiscard]] bool is_held() const noexcept { return held_.load_acquire(); }

private:
    // The text names the category LinearityViolation of the diagnostic
    // catalog, which gives the remediation.
    [[noreturn]] CRUCIBLE_COLD static void second_holder_abort_(::foundation::core::TextView detail) noexcept {
        ::foundation::core::fatal("LinearityViolation: a second live handle took one linear role of a channel: {}",
                                  detail);
    }

    ::foundation::core::Atomic<bool> held_{false};
};

}  // namespace foundation
