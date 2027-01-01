#pragma once

// The completion of one request that runs outside of the thread that starts it, such as a
// read of io_uring, a work request of a network card or a copy of a device.  The request uses
// buffers while it runs, and no code of the program can touch them in that time.
//
//   auto got = mint_completion<Policy, ReadEnd>([&](auto& cell, auto source) noexcept {
//       auto [completion, filler] = std::move(source).hold(std::move(buffer));
//       ... start the request, and give the filler to the side that learns of its end ...
//       auto [end, own_buffer] = std::move(completion).wait(ctx);
//       ...
//   });
//
// Rights of a request
//   source      The right to start the one request of the cell.  hold(held) takes what the
//               request uses, such as the owner of a buffer, and it gives the two other rights.
//               try_start does the same for an outside that can refuse the request.
//   completion  The right to the end of the request.  It owns what the request uses, so the
//               caller has no owner and no token of the buffer before the end.  wait(ctx) gives
//               the value of the end and the held object back together.
//   filler      The right to say one time that the request ended.  fill(ctx, value) writes the
//               value and wakes the waiter.  It goes to the side that learns of the end, such as
//               the thread that reads the completion queue.
//   Each right is linear and owes a consume, so a code path that forgets one does not compile
//   (the end of a right of fixy/concurrent/SlotScope.h).
//   The body also gets the cell, and it can ask the cell for its state.  Each other door of the
//   cell takes the key of a right, so only the rights call it.
//
// Held object
//   hold takes an owner, and a Unit for a request with no buffer.  Three facts of the type hold
//   while the request writes the buffer:
//     - The owner does not copy, so no second owner stays with the caller.
//     - It holds no borrow (HoldsNoBorrow of foundation/core/Choice.h), also in a member.  The
//       caller could write or end what it lent.
//     - Its elements stand behind a pointer.  An owner with elements in its own bytes, such as a
//       SmallList or a FixedList, moves them with each move of the completion, and the request
//       writes to the old place.  hold refuses an array in the bytes of the owner.  It sees no
//       single number there, so a request writes no such member.
//   The second fact also refuses an OwnedRegion, a LocalBox, a ViewMut and a
//   SharedPermissionGuard, which borrow their storage or their pool.  The borrow rule ends no older
//   View of a region at hold, because a region owns no storage.
//   The caller takes the address of the buffer for the request before hold, as a number, or from the
//   loan of try_start.
//
// Older View
//   The caller can have a View that it took before the request started.  The borrow rule ends each
//   such View that it follows at hold, so a later read of it does not compile (RequestHold).  It
//   loses the View in two forms, and the read then compiles and races with the request:
//     - The owner moves into a closure that also captures the View, by value or by reference.  The
//       body of the mint is such a closure when the buffer comes from outside of it.  Take the View
//       inside of the body, or take none.
//     - The owner moves into a temporary Record at hold.  Give the Record a name first.
//
// Request that does not start
//   From hold on, the request counts as started, and the held object comes back only with its end.
//   The outside can refuse a request, such as a submission queue that is full.  No end comes then.
//   So a caller of such an outside starts with try_start(held, submit).  It calls submit(held,
//   filler) one time.  The body takes the address of the buffer from held, and it asks the outside
//   to start the request.  Its result is the answer of the outside:
//     - A Unit when the outside took the request.  The body gave the filler away before that, and
//       try_start gives the completion.
//     - The filler when the outside refused.  try_start then gives the source and the held object
//       back, and the caller can start a next time.
//   So no right takes a buffer out of a request that runs.
//   The end can come before the body returns, from another thread.  The cell is pending before the
//   call, so the completion finds that end.
//   The held object is a loan for the call.  The door refuses a body that can keep a borrow of it
//   in an object of the caller (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
//   No type sees if the answer is right.  A body that gives the filler back although the outside
//   took the request gets the buffer back while the request runs.  So take the answer only from the
//   call that starts the request.
//
// Order
//   The word of the cell holds idle, pending or full.  The filler writes the value, and
//   then it exchanges the word to full, with acquire and release order.  The waiter reads full
//   with acquire order.  So the writes of the filler, and each write that the filler saw, reach
//   the waiter before it reads the value or the buffer.  The waiter takes the value and sets the
//   word back to idle.
//
// Waits
//   wait spins for the time of the Policy and then parks (fixy/concurrent/EventCount.h).  The word
//   is a SleeperWord (foundation/os/SleeperWord.h), so the waiter sleeps on the word itself, and the
//   filler makes the system call of the wake only when the waiter sleeps.  A wait has no time limit.
//   A caller that must not block calls try_take, which gives the completion back while the request
//   runs.  Its answer depends on the time, so it takes the tag of Nondet.
//
// Scope of a cell
//   The mint holds the cell in its frame, and the filler writes there.  The completion stays inside of
//   the body, and it ends only after the fill, so the cell lives until the last write.  A completion
//   that lives past the body, as in a raw thread, would reach a cell that is gone, so the mint ends
//   the process.  A thread that ends itself inside of the body, as with pthread_exit, runs no
//   destructor and no end of the mint.  The filler then writes into a frame that is gone.
//
// Lost rights
//   A right can be lost where no rule sees it, such as in a holder whose own && member returns early.
//     completion  The request could write into a buffer that is gone.  So the destructor of the
//                 completion ends the process before it ends the buffer.
//     filler      The waiter would wait for ever.  So the destructor of the filler ends the process.
//   One case stays open.  A filler that stands on the thread of the waiter neither fills nor ends
//   while that thread waits, so the wait has no end.  A thread that learns of the end itself calls
//   wait_by(step).  It calls step until the request ended, and step fills the cells of the requests
//   that ended.
//   A child after a fork has only the thread that forked.  So a request whose filler stands on another
//   thread of the parent has no end in the child, and the child must not wait for it.
//
// Place of a filler
//   Two cells of two mints are two types.  A holder that keeps fillers of many cells, such as the
//   requests of a ring (fixy/concurrent/RingRequests.h), has a FillerPlace<Value> for each one.  The
//   place takes a filler and hides the type of its cell.  Its fill is the fill of that filler, and
//   its destructor ends the process while it holds one.  The place names no brand of the cell, and it
//   can live longer than the scope of the cell.  This is safe for the reason of the scope of a cell:
//   the completion ends only after the fill, and the fill empties the place.
//
// Last touch
//   The exchange of the filler ends the wait, and the mint can then return and end the cell
//   before the filler goes on.  So the exchange is the last touch of the cell by the filler.  The
//   wake uses the address of the word and reads no byte there (the last touch of
//   foundation/os/SleeperWord.h).
//
// Limit
//   A thread of the program fills the cell.  A device that only writes a growing number into
//   memory calls no code, so a thread reads that number and fills the cell.

#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/os/Futex.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/reflect/TypeComponents.h>

#include <concepts>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// A value of the end of a request.  It crosses from the thread of the filler to the thread of
// the waiter.  A cell that nobody reads ends it, so it holds no linear value.
template <class Value>
concept CompletionValue = ::foundation::core::ChoicePayload<Value> && ::foundation::linear::HoldsNoLinearValue<Value>
                       && ::foundation::transfer::Sendable<Value> && ::foundation::transfer::SendableOwned<Value>;

namespace detail::completion {

// True when a value of the class keeps elements in its own bytes: a member that is an array, at
// each depth of the bases, the members and the unions.  An array of an empty class, such as a
// token, has no element that a request can write.  Complexity: linear in the parts that the value
// holds.
[[nodiscard]] consteval bool keeps_elements_inside(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{refl::bare_type(type), true})) {
        if (!part.is_held_by_value) continue;
        if (!std::meta::is_array_type(part.type)) {
            if (keeps_elements_inside(part.type)) return true;
            continue;
        }
        std::meta::info const element = refl::bare_type(std::meta::remove_all_extents(part.type));
        if (!std::meta::is_class_type(element) || !std::meta::is_empty_type(element)) return true;
    }
    return false;
}

}  // namespace detail::completion

// What a request uses while it runs (the held object).
template <class Held>
concept HeldByRequest = ::foundation::core::ChoicePayload<Held>
                     && (std::same_as<Held, ::foundation::core::Unit>
                         || (!std::is_copy_constructible_v<Held> && ::foundation::core::HoldsNoBorrow<Held>
                             && !detail::completion::keeps_elements_inside(^^Held)));

namespace detail::completion {

// The state of a cell (the order).  The one waiter waits on a pending request.
enum class CellState : std::uint32_t {
    idle[[= ::foundation::os::ends_waits{}]] = 0,
    pending[[= ::foundation::os::waited_on{}]] = 1,
    full[[= ::foundation::os::ends_waits{}]] = 2,
};

// The held object of a request, from the start of the request to its end.
template <HeldByRequest Held>
class RequestHold final {
    [[no_unique_address]] Held held_;

public:
    [[nodiscard]] constexpr explicit RequestHold(Held&& held) noexcept : held_{std::move(held)} {}

    // The request can write the buffer after this call, so a View or a Ref that is older than the
    // call reads what the request writes.  The borrow rule sees no body behind a call through a
    // pointer, so it reads the call as one that can change each owner in the held object.  It then
    // refuses each later use of such a View that it still follows (the older View).  The compiler
    // inlines the call, so it runs no code.
    constexpr void give_to_request() noexcept {
        void (*const outside)(Held&) noexcept = [](Held& /*held*/) noexcept {};
        outside(held_);
    }

    // Calls the body that starts the request, with the held object on loan for this one call.
    template <class Submit, class Filler>
    [[nodiscard]] constexpr auto start_by(Submit& submit, Filler filler) noexcept {
        return ::foundation::linear::call_lent(submit, held_, std::move(filler));
    }

    [[nodiscard]] constexpr Held take() && noexcept { return std::move(held_); }
};

}  // namespace detail::completion

template <CompletionValue Value>
class FillerPlace;

template <class Policy, CompletionValue Value, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy>
class CompletionCell;

namespace detail::completion {

// True for a specialization of CompletionCell.  A function of a reflection and not a template, because
// a caller can specialize a template for a class of its own.
[[nodiscard]] consteval bool is_completion_cell(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^CompletionCell;
}

}  // namespace detail::completion

// The cell that a right binds.  Each right asks for it, because a wait gives the held object back when
// its cell says that the request ended.  A class of a caller could say so while the request runs.
template <class Cell>
concept CellOfARequest = detail::completion::is_completion_cell(^^Cell);

// The right to say one time that the request ended (the rights of a request).
template <CellOfARequest Cell>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    CompletionFiller final {
    ::foundation::ChannelBinding<Cell> cell_;

public:
    [[nodiscard]] constexpr CompletionFiller(Cell& cell, ::foundation::BindingKey<Cell> key) noexcept
        : cell_{cell, key} {}
    CompletionFiller(CompletionFiller const&) = delete("one request ends one time");
    CompletionFiller& operator=(CompletionFiller const&) = delete("one request ends one time");
    [[nodiscard]] constexpr CompletionFiller(CompletionFiller&&) noexcept = default;
    CompletionFiller& operator=(CompletionFiller&&) = delete("a filler binds one cell for its life");
    // A filler that is lost ends the process here, because its waiter would wait for ever (the lost
    // rights).
    constexpr ~CompletionFiller() { CRUCIBLE_FATAL_INVARIANT(!cell_.is_bound()); }

    // Writes the value of the end, and wakes the waiter when it sleeps.  The filler ends here,
    // and the proof says so.  Complexity: one exchange, and one futex wake for a waiter that
    // sleeps.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    auto fill(Ctx const& ctx, typename Cell::value_type value) && noexcept -> ::foundation::EndProof<CompletionFiller> {
        return std::move(*this).fill(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx),
                                     std::move(value));
    }
    // The same for a holder that made the key of the wake from its context.
    auto fill(::fixy::futex::FutexKey key, typename Cell::value_type value) && noexcept
        -> ::foundation::EndProof<CompletionFiller> {
        cell_->fill(*this, ::foundation::algebra::grade_key<CompletionFiller>{}, key, std::move(value));
        cell_.unbind();
        return {};
    }

    // Ends the filler and gives its cell to a place, which makes the filler again for the fill (the
    // place of a filler).  Only the place makes the key.
    [[nodiscard]] ::foundation::core::ErasedAddress
    leave_cell(::foundation::algebra::grade_key<FillerPlace<typename Cell::value_type>> const& /*key*/) && noexcept {
        ::foundation::core::ErasedAddress const cell = ::foundation::core::mint_erased_address(*cell_);
        cell_.unbind();
        return cell;
    }

    // Ends the filler of a request that did not start, and names its cell.  Only the end of the
    // request calls it (the request that does not start).
    [[nodiscard]] ::foundation::ChannelIdentity<Cell> give_up(typename Cell::End const& /*right*/) && noexcept {
        ::foundation::ChannelIdentity<Cell> const identity = cell_.identity();
        cell_.unbind();
        return identity;
    }
};

// The place of one filler, with no type of its cell (the place of a filler).  The class states
// keeps_own_borrows{} of foundation/core/TypeParts.h, so the body of a cell can capture it.  The one
// borrow that it keeps is the cell of its filler, and that borrow leaves the place with the fill,
// before the scope of the cell can end.
template <CompletionValue Value>
class[[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::keeps_own_borrows{}]] FillerPlace final
    : public ::foundation::Pinned<FillerPlace<Value>> {
    using Key = ::foundation::algebra::grade_key<FillerPlace>;
    using Erased = ::foundation::core::ErasedAddress;
    using Fill = void (*)(Erased cell, ::fixy::futex::FutexKey key, Value&& value) noexcept;

    // The cell of the filler, and the fill that knows its class.
    Erased cell_{};
    Fill fill_ = nullptr;

    // Gives the filler of the cell back, and fills with it.
    template <CellOfARequest Cell>
    static void fill_cell_(Erased erased, ::fixy::futex::FutexKey key, Value&& value) noexcept {
        Cell& cell = ::foundation::core::detail::restore_erased_<Cell>(erased);
        static_cast<void>(CompletionFiller<Cell>{cell, Cell::binding_key(Key{})}.fill(key, std::move(value)));
    }

public:
    // The place of no filler.
    constexpr FillerPlace() noexcept = default;
    // A filler that is lost with its place ends the process here (the lost rights).
    constexpr ~FillerPlace() { CRUCIBLE_FATAL_INVARIANT(is_empty()); }

    [[nodiscard]] constexpr bool is_empty() const noexcept { return fill_ == nullptr; }

    // Takes a filler.  A place that holds one already ends the process.
    template <CellOfARequest Cell>
        requires std::same_as<typename Cell::value_type, Value>
    void put(CompletionFiller<Cell>&& filler) & noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_empty());
        cell_ = std::move(filler).leave_cell(Key{});
        fill_ = &fill_cell_<Cell>;
    }

    // Fills the cell of the filler, and the place is empty then.  An empty place ends the process.
    // Complexity: the fill of a filler, through one indirect call.
    void fill(::fixy::futex::FutexKey key, Value value) & noexcept {
        CRUCIBLE_FATAL_INVARIANT(!is_empty());
        Fill const fill_cell = ::foundation::core::exchange(fill_, nullptr);
        fill_cell(::foundation::core::exchange(cell_, Erased{}), key, std::move(value));
    }
};

// The part of a completion that reaches the cell: the right to read the end of the request one
// time.  It names no held object, so the doors of the cell take one class of proof.
template <CellOfARequest Cell>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    RequestEnd final {
    ::foundation::ChannelBinding<Cell> cell_;

public:
    [[nodiscard]] constexpr RequestEnd(Cell& cell, ::foundation::BindingKey<Cell> key) noexcept : cell_{cell, key} {}
    RequestEnd(RequestEnd const&) = delete("one waiter reads the end of a request");
    RequestEnd& operator=(RequestEnd const&) = delete("one waiter reads the end of a request");
    [[nodiscard]] constexpr RequestEnd(RequestEnd&&) noexcept = default;
    RequestEnd& operator=(RequestEnd&&) = delete("the end of a request binds one cell for its life");
    ~RequestEnd() = default;

    // True until a consumer took the end, or a move took the right.
    [[nodiscard]] constexpr bool is_open() const noexcept { return cell_.is_bound(); }

    // True when the request ended, with acquire order (the order).
    [[nodiscard]] bool has_come() const noexcept { return cell_->is_full(); }

    // Waits until the request ended, and gives its value.
    template <class Ctx>
        requires CtxFitsWaitPolicy<Ctx, typename Cell::policy_type>
    [[nodiscard]] typename Cell::value_type wait(Ctx const& ctx) && noexcept {
        if (!has_come()) cell_->park_until_full(*this, ::foundation::algebra::grade_key<RequestEnd>{}, ctx);
        return std::move(*this).take();
    }

    // Gives the value of a request that ended.
    [[nodiscard]] typename Cell::value_type take() && noexcept {
        typename Cell::value_type value = cell_->take_value(*this, ::foundation::algebra::grade_key<RequestEnd>{});
        cell_.unbind();
        return value;
    }

    // Ends the two rights of a request that did not start.  A filler of a different cell ends
    // the process.
    auto forget(CompletionFiller<Cell>&& filler) && noexcept -> ::foundation::EndProof<RequestEnd> {
        ::foundation::ChannelIdentity<Cell> const other = std::move(filler).give_up(*this);
        CRUCIBLE_FATAL_INVARIANT(other == cell_.identity());
        cell_->forget_request(*this, ::foundation::algebra::grade_key<RequestEnd>{});
        cell_.unbind();
        return {};
    }
};

// The right to the end of the request, with what the request uses (the rights of a request).
template <CellOfARequest Cell, HeldByRequest Held>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    RequestCompletion final {
    RequestEnd<Cell> end_;
    [[no_unique_address]] detail::completion::RequestHold<Held> held_;

public:
    using value_type = typename Cell::value_type;
    using held_type = Held;
    // What the end of the request gives: its value and the held object.
    using Ended = ::foundation::core::Record<value_type, Held>;

    [[nodiscard]] constexpr RequestCompletion(RequestEnd<Cell>&& end,
                                              detail::completion::RequestHold<Held>&& held) noexcept
        : end_{std::move(end)}, held_{std::move(held)} {}
    RequestCompletion(RequestCompletion const&) = delete("one completion owns the buffers of its request");
    RequestCompletion& operator=(RequestCompletion const&) = delete("one completion owns the buffers of its request");
    [[nodiscard]] constexpr RequestCompletion(RequestCompletion&&) noexcept = default;
    RequestCompletion& operator=(RequestCompletion&&) = delete("a completion binds one cell for its life");
    // A completion that is lost ends the process here, before its buffer ends (the lost rights).
    constexpr ~RequestCompletion() { CRUCIBLE_FATAL_INVARIANT(!end_.is_open()); }

    // Waits until the request ended, and gives its value and the held object (the waits).
    template <class Ctx>
        requires CtxFitsWaitPolicy<Ctx, typename Cell::policy_type>
    [[nodiscard]] Ended wait(Ctx const& ctx) && noexcept {
        value_type value = std::move(end_).wait(ctx);
        return Ended{std::move(value), std::move(held_).take()};
    }

    // The same for a thread that learns of the end itself: it calls step until the request ended (the
    // lost rights).  The thread sleeps only inside of step.
    template <class Step>
        requires ::foundation::linear::LentNothrowCall<Step&>
              && std::is_void_v<::foundation::linear::lent_result_t<Step&>>
    [[nodiscard]] Ended wait_by(Step&& step) && noexcept {
        while (!end_.has_come()) {
            ::foundation::linear::call_lent(step);
        }
        value_type value = std::move(end_).take();
        return Ended{std::move(value), std::move(held_).take()};
    }

    // The same with no wait: the completion comes back while the request runs.
    [[nodiscard]] auto try_take(::foundation::effects::cap::Nondet /*nondet*/) && noexcept {
        using Answer = ::foundation::core::Result<Ended, RequestCompletion>;
        if (!end_.has_come()) return Answer{::foundation::core::err(std::move(*this))};
        value_type value = std::move(end_).take();
        return Answer{Ended{std::move(value), std::move(held_).take()}};
    }
};

// The answer of the outside to the start of a request: a Unit when it took the request, or the filler
// when it refused (the request that does not start).
template <CellOfARequest Cell>
using StartAnswer = ::foundation::core::Result<::foundation::core::Unit, CompletionFiller<Cell>>;

// A body that starts a request.  It takes the held object by a loan and the filler by value, it gives
// the answer of the outside, and it stores no borrow outside of the call.
template <class Submit, class Cell, class Held>
concept SubmitsRequest =
    CellOfARequest<Cell> && ::foundation::linear::LentNothrowCall<Submit&, Held&, CompletionFiller<Cell>>
    && std::same_as<::foundation::linear::lent_result_t<Submit&, Held&, CompletionFiller<Cell>>, StartAnswer<Cell>>
    && ::foundation::core::StoresNoBorrowOutside<Submit>;

// The right to start the one request of a cell (the rights of a request).
template <CellOfARequest Cell>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    CompletionSource final {
    ::foundation::ChannelBinding<Cell> cell_;

public:
    [[nodiscard]] constexpr CompletionSource(Cell& cell, ::foundation::BindingKey<Cell> key) noexcept
        : cell_{cell, key} {}
    CompletionSource(CompletionSource const&) = delete("a cell takes one request");
    CompletionSource& operator=(CompletionSource const&) = delete("a cell takes one request");
    [[nodiscard]] constexpr CompletionSource(CompletionSource&&) noexcept = default;
    CompletionSource& operator=(CompletionSource&&) = delete("a source binds one cell for its life");
    ~CompletionSource() = default;

    // Takes what the request uses, and gives the completion and the filler of the request.
    template <HeldByRequest Held>
    [[nodiscard]] typename Cell::template Opened<Held> hold(Held held) && noexcept {
        detail::completion::RequestHold<Held> own{std::move(held)};
        own.give_to_request();
        auto [end, filler] = cell_->open_request(*this, ::foundation::algebra::grade_key<CompletionSource>{});
        cell_.unbind();
        return {typename Cell::template Completion<Held>{std::move(end), std::move(own)}, std::move(filler)};
    }

    // The refusals of hold, one for each fact of the held object that does not hold.
    template <class Held>
        requires std::is_copy_constructible_v<Held> && (!std::same_as<Held, ::foundation::core::Unit>)
    void hold(Held held) && = delete(
        "CompletionSource::hold: the held object copies, so the caller keeps a second one while the request runs.  Give "
        "the owner of the buffer, such as a HeapArray, or a Unit for a request with no buffer");
    template <class Held>
        requires(!std::is_copy_constructible_v<Held>) && (!::foundation::core::HoldsNoBorrow<Held>)
    void hold(Held held) && = delete(
        "CompletionSource::hold: the held object holds a borrow, such as a View in a member, a region or the box of a "
        "heap scope.  The caller can write or end the borrowed object while the request runs.  Give the owner of the "
        "buffer, such as a HeapArray");
    template <class Held>
        requires(!std::is_copy_constructible_v<Held>)
                 && ::foundation::core::HoldsNoBorrow<Held> && (detail::completion::keeps_elements_inside(^^Held))
    void hold(Held held) && = delete(
        "CompletionSource::hold: the held object keeps elements in its own bytes, as a SmallList and a FixedList do.  "
        "They move with the completion, and the request writes to their old place.  Give an owner whose elements stand "
        "behind a pointer, such as a HeapArray");

    // Calls submit(held, filler) one time, which asks the outside to start the request.  Gives the
    // completion when the outside took it, or the source and the held object when it refused (the
    // request that does not start).
    template <HeldByRequest Held, class Submit>
        requires SubmitsRequest<Submit, Cell, Held>
    [[nodiscard]] auto try_start(Held held, Submit&& submit) && noexcept {
        using Completion = typename Cell::template Completion<Held>;
        using NotStarted = ::foundation::core::Record<CompletionSource, Held>;
        using Started = ::foundation::core::Result<Completion, NotStarted>;
        detail::completion::RequestHold<Held> own{std::move(held)};
        auto [end, filler] = cell_->open_request(*this, ::foundation::algebra::grade_key<CompletionSource>{});
        ::foundation::core::Option<CompletionFiller<Cell>> refused = own.start_by(submit, std::move(filler)).err();
        own.give_to_request();
        if (refused.is_none()) [[likely]] {
            cell_.unbind();
            return Started{Completion{std::move(end), std::move(own)}};
        }
        static_cast<void>(std::move(end).forget(std::move(refused).expect("the test for no filler returned")));
        return Started{::foundation::core::err(NotStarted{std::move(*this), std::move(own).take()})};
    }

    // The refusals of try_start, one for the held object and one for the body.
    template <class Held, class Submit>
        requires(!HeldByRequest<Held>)
    void try_start(Held held, Submit&& submit) && = delete(
        "CompletionSource::try_start: a request holds an owner that does not copy, that holds no borrow, and whose "
        "elements stand behind a pointer, such as a HeapArray, or a Unit for a request with no buffer");
    template <HeldByRequest Held, class Submit>
        requires(!SubmitsRequest<Submit, Cell, Held>)
    void try_start(Held held, Submit&& submit) && = delete(
        "CompletionSource::try_start: the body does not start a request.  It is noexcept, it takes the held object by a "
        "reference and the filler by value, and it gives a StartAnswer: a Unit when the outside took the request, or "
        "the filler when the outside refused.  It holds no linear value, and no capture of it can keep a borrow of the "
        "held object after the call");

    // Ends a source with no request, on a path that starts none.
    auto start_none() && noexcept -> ::foundation::EndProof<CompletionSource> {
        cell_.unbind();
        return {};
    }
};

// The cell of one request (the order).  Only its mint builds one.
template <class Policy, CompletionValue Value, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy>
class[[= ::foundation::transfer::synchronized{}]] CompletionCell
    : public ::foundation::Pinned<CompletionCell<Policy, Value, Brand>> {
    using State = detail::completion::CellState;

public:
    using policy_type = Policy;
    using value_type = Value;
    using brand_type = Brand;
    using Source = CompletionSource<CompletionCell>;
    using Filler = CompletionFiller<CompletionCell>;
    using End = RequestEnd<CompletionCell>;
    template <HeldByRequest Held>
    using Completion = RequestCompletion<CompletionCell, Held>;
    // The two rights of a request that starts.
    template <HeldByRequest Held>
    using Opened = ::foundation::core::Record<Completion<Held>, Filler>;
    // The one right that the scope gives to its body (the object of a scope of
    // fixy/concurrent/SlotScope.h).
    using Rights = Source;

    CompletionCell(detail::slot_scope::ScopeKey const& /*key*/, ::foundation::core::Unit /*shape*/) noexcept {}

    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return Source{*this, ::foundation::BindingKey<CompletionCell>{}};
    }

    // True when the request ended.  The acquire order gives the writes of the filler to the
    // caller.
    [[nodiscard]] bool is_full() const noexcept { return word_.template holds<State::full>(); }

    // True when no request started, or when a completion took its end.  The mint asks it after the
    // body (the scope of a cell).
    [[nodiscard]] bool has_no_open_request() const noexcept { return word_.template holds<State::idle>(); }

    // The key of a binding to a cell, for the place that holds the one filler of it (the place of a
    // filler).  Only the place makes the key that this door takes.
    [[nodiscard]] static ::foundation::BindingKey<CompletionCell>
    binding_key(::foundation::algebra::grade_key<FillerPlace<Value>> const& /*key*/) noexcept {
        return {};
    }

    // Each door after this line takes the right that calls it and the key of that right.  The right
    // gives one thread at a time the value.  Only the class of the right makes the key, so the body,
    // which holds the cell and the rights, calls no door itself.  So a filler that still stands
    // never filled, and no request has two fillers.

    // The two rights of the request that starts, a Record of an End and a Filler.  The return type
    // is deduced, because each right reads the class of its cell, so code can name a right before
    // the cell.
    [[nodiscard]] auto open_request(Source const& /*right*/,
                                    ::foundation::algebra::grade_key<Source> const& /*key*/) noexcept {
        word_.restart(State::pending);
        return ::foundation::core::Record<End, Filler>{End{*this, ::foundation::BindingKey<CompletionCell>{}},
                                                       Filler{*this, ::foundation::BindingKey<CompletionCell>{}}};
    }

    // The fill of the filler (the order, the last touch).  The key of the futex shows that the
    // context of the filler can make the wake.
    void fill(Filler const& /*right*/, ::foundation::algebra::grade_key<Filler> const& /*key*/,
              ::fixy::futex::FutexKey const& /*can_wake*/, Value value) noexcept {
        value_.fill(std::move(value));
        word_.template change_to<State::full>();
    }

    // The wait of the one waiter: a spin of the time of the policy, and then sleeps on the word
    // (the waits).  Each sleep posts the open envelopes of the thread first
    // (foundation/alloc/Outbox.h).  Only the waiter moves the word to idle, so the wait ends at
    // full.
    template <class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    void park_until_full(End const& /*right*/, ::foundation::algebra::grade_key<End> const& /*key*/,
                         Ctx const& ctx) noexcept {
        ::foundation::os::WaitBudget const budget = wait_budget_of<Policy>(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));
        ::foundation::os::wait_until_ended(word_, budget, [&ctx]() noexcept {
            return ::foundation::alloc::flush_thread_outbox(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        });
    }

    // The value of the end, for the one waiter.
    [[nodiscard]] Value take_value(End const& /*right*/,
                                   ::foundation::algebra::grade_key<End> const& /*key*/) noexcept {
        Value value = value_.take().expect("a full cell holds the value of the end of its request");
        word_.restart(State::idle);
        return value;
    }

    // The request did not start, and its filler is gone.
    void forget_request(End const& /*right*/, ::foundation::algebra::grade_key<End> const& /*key*/) noexcept {
        word_.restart(State::idle);
    }

private:
    // The filler writes the word and the value together, and the waiter reads them together, so
    // a small value shares the line of the word.
    alignas(64)::foundation::os::SleeperWord<State> word_{State::idle};
    ::foundation::core::Option<Value> value_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A policy, a value and a body that fit the scope of a cell.
template <class Policy, class Value, class Body, class Brand>
concept CompletionBody = WaitPolicy<Policy> && CompletionValue<Value>
                      && detail::slot_scope::BodyLeavesScope<Body, CompletionCell<Policy, Value, Brand>>;

// Builds the cell of one request, calls body(cell, source) one time, and gives the value of the
// body, or Unit (the scope of a cell).  The pack Refused takes each explicit template argument after
// the two named ones and refuses it, so no caller names the brand of the scope.
template <class Policy, class Value, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && CompletionBody<Policy, Value, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, CompletionCell<Policy, Value, Fresh>>
mint_completion(Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<CompletionCell<Policy, Value, Fresh>>(
        ::foundation::core::Unit{}, static_cast<Body&&>(body),
        [](auto const& cell, detail::slot_scope::ScopeKey const& /*key*/) noexcept {
            CRUCIBLE_FATAL_INVARIANT(cell.has_no_open_request());
        });
}

// A body that does not fit the scope binds to this overload, so the refusal gives the reasons.  It
// asks for less than the mint, and the mint wins each call that fits both (the refusal of a mint in
// fixy/concurrent/SlotScope.h).
template <class Policy, class Value, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && WaitPolicy<Policy> && CompletionValue<Value>
void mint_completion(Body&& body) = delete("mint_completion: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
