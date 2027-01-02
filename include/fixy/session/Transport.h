#pragma once

// The transport of a session handle: the shapes of a transport callable,
// the value of a keyed message, and the word that a choice puts on a
// wire.
//
// fixy/session/Handle.h moves each message through a transport of one of
// these shapes.  The transport moves the bytes, and the handle decides if
// the step is legal at its protocol position.

#include <fixy/Core.h>
#include <fixy/session/Admission.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Registry.h>
#include <fixy/session/Watch.h>
#include <fixy/session/Wire.h>
#include <foundation/Linear.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Ref.h>
#include <foundation/os/WakeWord.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::session {

// ── The shapes of a transport ────────────────────────────────────────
//
// A transport never waits where the watch of fixy/session/Watch.h cannot
// see the wait.  Each shape either returns at once, or takes the
// wait_scope that the handle opened before the call:
//
//   a trying write     bool(Resource&, T&)     false while it has no room,
//                                              and the value stays as it was
//   a trying write     fixy::Option<T>(Resource&, T&&)    of a linear T, on a
//                                              class with a call operator,
//                                              such as a closure: the value
//                                              back while it has no room, and
//                                              no value when it took the value
//   a declared write   void(Resource&, T&&, watch::wait_scope&)
//   a polling read     fixy::Option<T>(Resource&)    no value while nothing
//                                                    is there
//   a declared read    T(Resource&, watch::wait_scope&)
//
// Resource& stands for the form of the loan, LentResource<Resource>& of
// fixy/session/Admission.h.  It is const for a Resource with a borrow slot, so
// a transport over such a Resource takes Resource const&, and it writes only
// what a pointer or a borrow of the Resource names.
//
// The word of a choice or of a keyed message is a LabelWord of
// fixy/session/Wire.h, with the same shapes.  When a trying write finds no room, or a polling read finds
// nothing, the handle waits through the watch and tries again.  A declared
// call waits inside the transport, and it calls poll() on the scope while
// it waits.  A transport of any other shape could wait where the watch does
// not see it, so each operation refuses it with [Transport_Shape].
//
// A wait of the handle sleeps after a short spin when the context of the step
// owns Effect::Div, and it only spins else (the polls of wait_scope).  Such a
// context owns Effect::Alloc too, because the thread posts its outbox before
// each sleep.  The step
// over a transport of the caller names no context, so it spins.  A declared call
// whose thread can sleep gives a context of its own to poll(ctx).
//
// A transport and a stop test hold no linear value by value
// (HoldsNoLinearValue of foundation/Linear.h).  A step calls them again
// while it waits, and a call is no consume, so a linear value that one of
// them holds would end with no consume.
//
// A transport and a stop test also store no borrow outside the call
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).  A step lends
// the Resource and the message to the transport for one call.  So a
// transport that writes a borrow of either into an object that it captures
// by reference keeps the borrow past the step, and each gate refuses it.  A
// call that is not const could keep a borrow of its own local in the transport
// for its next try, and each gate refuses that too.
//
// The two facts are the gates of a body that runs many times (RepeatGates of
// foundation/core/DoorGates.h), and each concept below states them under the
// name StepGates.  A declared call runs one time, so it passes the gates of a body
// that runs one time (FrameGates of that header).
//
// The gates read types, so they also refuse a correct transport that only reads its
// View and changes something else, such as a count of its tries.  No type tells such a
// call from one that writes the View.  A transport with a View that is const passes:
// name a const View outside the lambda and capture that name, or hold it in a class as
// a const member.  One limit stays: the gates read the captures of a transport, so they
// do not see a View of static storage that its body names.

// The gates of a transport and of a stop test that a step calls with the arguments
// Arguments.  A closure of the base, such as the one of observed_write below, holds a
// transport that its own door asked, and its call is not const, because the call of
// that transport can be.  So such a closure passes the gates of a body that runs one
// time (FrameGates), which read each capture of the transport as a capture of the
// closure.
template <typename F, typename... Arguments>
concept StepGates = ::foundation::core::RepeatGates<F, Arguments...>
                 || (::foundation::core::ClosureOfTheBase<F> && ::foundation::core::FrameGates<F>);

// A transport or a stop test that holds no linear value by value and does not pass
// StepGates: the store twin of each step binds to it.
template <typename F, typename... Arguments>
concept StoringStepBody = ::foundation::linear::HoldsNoLinearValue<F> && (!StepGates<F, Arguments...>);

namespace detail {

// The type through which a step tries a transport or calls a stop test, which can be const
// (repeat_body_t of foundation/core/DoorGates.h).  Each try casts its transport to this
// type inside call_lent, so the gate and the call read the transport in one way.  A
// declared call takes the transport as it is.
template <typename F, typename... Arguments>
using step_body_t = ::foundation::core::repeat_body_t<F, Arguments...>;

}  // namespace detail

// A trying write of a copyable payload reads the value through a reference,
// and the caller keeps it while the write has no room.  A trying write of a
// linear payload takes the value by move and gives it back while it has no
// room, so each call consumes its value one time and no write moves a value
// out of a reference.  A linear payload with the reference shape is no trying
// write.  A plain send and a recorded send refuse it with [Transport_Shape],
// and a crash send refuses it with [Crash_Write_Must_Try].
//
// Each shape below reads the call alone, as a requires-expression, as
// StepStop and TryWriteByMove do.  WriteTransport and ReadTransport add the
// gates of a step (StepGates), so a transport that holds a linear value
// meets the gates, and no twin of a shape refuses it with a reason of a shape.
template <typename F, typename Resource, typename T>
concept TryWriteByReference = requires(F& write, LentResource<Resource>& resource, T& value) {
    { write(resource, value) } -> std::same_as<bool>;
};

// The write of the move shape is a class with a call operator, such as a
// closure, and the doors call it as a plain call.  So the call names the body
// that takes the linear value.  A function and a pointer to a function are no
// such class: a pointer can be null, and a call through one names no body.
template <typename F, typename Resource, typename T>
concept TryWriteByMove = std::is_class_v<F> && requires(F& write, LentResource<Resource>& resource, T&& value) {
    { write(resource, static_cast<T&&>(value)) } -> std::same_as<::fixy::Option<T>>;
};

template <typename F, typename Resource, typename T>
concept TryWrite = (::foundation::linear::LinearValue<T> && TryWriteByMove<F, Resource, T>)
                || (!::foundation::linear::LinearValue<T> && TryWriteByReference<F, Resource, T>);

template <typename F, typename Resource, typename T>
concept DeclaredWrite = !TryWrite<F, Resource, T>
                     && requires(F& write, LentResource<Resource>& resource, T&& value, watch::wait_scope& scope) {
                            { write(resource, static_cast<T&&>(value), scope) } -> std::same_as<void>;
                        };

// A write of one of the two shapes.  A door refuses a write of another shape
// with [Transport_Shape].
template <typename F, typename Resource, typename T>
concept WriteShape = TryWrite<F, Resource, T> || DeclaredWrite<F, Resource, T>;

namespace detail {

// The answer of WriteGates.  A trying write gets the gates of a step with the arguments of
// its shape.  A declared write runs one time and ends with its step, and a write of no
// shape does not run, so each one gets the gates of a body that runs one time.  The door of
// a write of no shape then gives the reason of the shape.
template <typename F, typename Resource, typename T>
[[nodiscard]] consteval bool passes_write_gates_() {
    using Lent = LentResource<Resource>;
    if constexpr (TryWrite<F, Resource, T> && ::foundation::linear::LinearValue<T>) {
        return StepGates<F, Lent&, T>;
    } else if constexpr (TryWrite<F, Resource, T>) {
        return StepGates<F, Lent&, T&>;
    } else {
        return ::foundation::core::FrameGates<F>;
    }
}

}  // namespace detail

// The gates of a write of T, and a write of a write shape that holds no linear value and
// does not pass them.
template <typename F, typename Resource, typename T>
concept WriteGates = detail::passes_write_gates_<F, Resource, T>();
template <typename F, typename Resource, typename T>
concept StoringWrite =
    WriteShape<F, Resource, T> && ::foundation::linear::HoldsNoLinearValue<F> && (!WriteGates<F, Resource, T>);

template <typename F, typename Resource, typename T>
concept WriteTransport = WriteShape<F, Resource, T> && WriteGates<F, Resource, T>;

// The way out for a transport that takes a Resource with a borrow slot for
// writing.  The reason of each refused shape ends with it.
#define CRUCIBLE_LENT_RESOURCE_CURE                                                                            \
    "  A step lends a Resource that has a borrow slot as const, so a transport over it takes Resource const& " \
    "(LentResource of fixy/session/Admission.h).  A plain count that such a transport moves is a mutable "     \
    "member of the Resource."

// The reason of the deleted twin of each send of a linear payload, for a
// write that has no write shape of a linear payload.
#define CRUCIBLE_LINEAR_WRITE_REFUSAL                                                                                \
    "[Transport_Shape] a trying write of a linear payload is a closure, or a class with a call operator, of the "    \
    "shape fixy::Option<T>(Resource&, T&&): it takes the value, and it gives the value back while it has no room.  " \
    "A write of a linear payload can also declare its wait, as void(Resource&, T&&, "                                \
    "fixy::session::watch::wait_scope&).  A write through a reference leaves the handle a moved-out value, or a "    \
    "value that ends with no consume.  A function and a pointer to a function are no closure, because a pointer "    \
    "can be null." CRUCIBLE_LENT_RESOURCE_CURE

// A stop test of a trying write or of a polling read: bool(), true when the
// step must stop.  A send gives the value back to the caller, and a receive
// gives the handle back.  A step with a stop test calls the test and the
// transport as plain calls, so each is a callable object.
template <typename F>
concept StepStop = StepGates<F> && requires(F& stop) {
    { stop() } -> std::same_as<bool>;
};

template <typename F, typename Resource, typename T>
concept CallableTryWrite =
    TryWrite<F, Resource, T>
    && (requires(F& write, LentResource<Resource>& resource, T& value) {
           { write(resource, value) } -> std::same_as<bool>;
       } || requires(F& write, LentResource<Resource>& resource, T&& value) {
           { write(resource, static_cast<T&&>(value)) } -> std::same_as<::fixy::Option<T>>;
       });

template <typename F, typename Resource, typename T>
concept PollRead = requires(F& read, LentResource<Resource>& resource) {
    { read(resource) } -> std::same_as<::fixy::Option<T>>;
};

template <typename F, typename Resource, typename T>
concept DeclaredRead =
    !PollRead<F, Resource, T> && requires(F& read, LentResource<Resource>& resource, watch::wait_scope& scope) {
        { read(resource, scope) } -> std::same_as<T>;
    };

// A read of one of the two shapes.  A door refuses a read of another shape
// with [Transport_Shape].
template <typename F, typename Resource, typename T>
concept ReadShape = PollRead<F, Resource, T> || DeclaredRead<F, Resource, T>;

namespace detail {

// The answer of ReadGates, as passes_write_gates_ gives it for a write.  Each step takes
// its read by value or makes a copy of a named read, so no call writes the object of the
// caller.
template <typename F, typename Resource, typename T>
[[nodiscard]] consteval bool passes_read_gates_() {
    if constexpr (PollRead<F, Resource, T>) {
        return StepGates<F, LentResource<Resource>&>;
    } else {
        return ::foundation::core::FrameGates<F>;
    }
}

}  // namespace detail

// The gates of a read of T, and a read that holds no linear value and does not pass them.
template <typename F, typename Resource, typename T>
concept ReadGates = detail::passes_read_gates_<F, Resource, T>();
template <typename F, typename Resource, typename T>
concept StoringRead = ::foundation::linear::HoldsNoLinearValue<F> && (!ReadGates<F, Resource, T>);

template <typename F, typename Resource, typename T>
concept ReadTransport = ReadShape<F, Resource, T> && ReadGates<F, Resource, T>;

// The reason of the deleted twin of each step that writes a word, for a
// write that has no write shape.
#define CRUCIBLE_WORD_WRITE_SHAPE_REFUSAL                                                                          \
    "[Transport_Shape] a write of a word either tries, as bool(Resource&, fixy::session::LabelWord), or declares " \
    "its wait, as void(Resource&, fixy::session::LabelWord, fixy::session::watch::wait_scope&).  A write of "      \
    "another shape can wait where the watch of fixy/session/Watch.h does not see it." CRUCIBLE_LENT_RESOURCE_CURE

// The reason of the deleted twin of each step that reads a word (a label of
// a choice or of a keyed message), for a read that has no read shape.
#define CRUCIBLE_WORD_READ_SHAPE_REFUSAL                                                                         \
    "[Transport_Shape] a read of a word either polls, as fixy::Option<fixy::session::LabelWord>(Resource&), or " \
    "declares its wait, as fixy::session::LabelWord(Resource&, fixy::session::watch::wait_scope&).  A read of "  \
    "another shape can wait where the watch of fixy/session/Watch.h does not see it." CRUCIBLE_LENT_RESOURCE_CURE

// The borrow of the word on which the thread of a waiting pole naps.  The table of the pole
// gives it (the pole table of fixy/session/Admission.h).
using WaitWordRef = ::foundation::core::Ref<::foundation::os::NapWord const, ::foundation::os::NapWordBrand>;

namespace detail {

template <typename F, typename Resource, typename T>
consteval bool write_is_nothrow() noexcept {
    using Lent = LentResource<Resource>;
    if constexpr (TryWrite<F, Resource, T> && ::foundation::linear::LinearValue<T>) {
        return ::foundation::linear::LentNothrowCall<F&, Lent&, T&&> && std::is_nothrow_move_constructible_v<T>;
    } else if constexpr (TryWrite<F, Resource, T>) {
        return ::foundation::linear::LentNothrowCall<F&, Lent&, T&>;
    } else {
        return ::foundation::linear::LentNothrowCall<F&, Lent&, T&&, watch::wait_scope&>;
    }
}

template <typename F, typename Resource, typename T>
consteval bool read_is_nothrow() noexcept {
    using Lent = LentResource<Resource>;
    if constexpr (PollRead<F, Resource, T>) {
        return ::foundation::linear::LentNothrowCall<F&, Lent&> && std::is_nothrow_move_constructible_v<T>;
    } else {
        return ::foundation::linear::LentNothrowCall<F&, Lent&, watch::wait_scope&>;
    }
}

// The stop test of a step that has none.  It never reports.  A wait with it
// has no stop test.
struct no_stop {
    [[nodiscard]] constexpr bool operator()() const noexcept { return false; }
};

// The context of a step over a transport of the caller, which names none.  Its wait only
// spins (the polls of wait_scope of fixy/session/Watch.h).
struct no_context final {};

// What a wait of a step waits for.
enum class WaitsFor : std::uint8_t {
    message,
    room,
};

// A Resource whose peer notifies a word when it ends the wait: a pole whose table has the
// member wait_word for a message, or room_word for room (the pole table of
// fixy/session/Admission.h).  Each one gives a WaitWordRef.
template <typename Resource>
concept WakesItsReader = ChannelPole<std::remove_const_t<Resource>> && HasPoleTable<std::remove_const_t<Resource>>
                      && requires(Resource const& pole) {
                             {
                                 pole_table_t<std::remove_const_t<Resource>>::wait_word(pole)
                             } noexcept -> std::same_as<WaitWordRef>;
                         };
template <typename Resource>
concept WakesItsWriter = ChannelPole<std::remove_const_t<Resource>> && HasPoleTable<std::remove_const_t<Resource>>
                      && requires(Resource const& pole) {
                             {
                                 pole_table_t<std::remove_const_t<Resource>>::room_word(pole)
                             } noexcept -> std::same_as<WaitWordRef>;
                         };

// A step whose thread sleeps in a long wait: its context owns Div.  A poll that sleeps asks
// for Alloc too (CtxMayDoze of foundation/effects/DozeRight.h).  So a context with Div and no
// Alloc meets the refused twin of that poll, and it gets no spin with no end in its place.
template <typename Ctx>
concept WaitsInSleeps = ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Div>;

// One poll of a wait on the Resource, in the context of the step: a pause, a doze, or a
// sleep that the peer ends when it notifies the word of the cause.  The type of the context
// decides if the thread can sleep.
template <WaitsFor Cause, typename Ctx, typename Resource>
[[gnu::always_inline]] inline void poll_wait([[maybe_unused]] Ctx const& ctx, watch::wait_scope& wait,
                                             [[maybe_unused]] Resource const& resource) noexcept {
    if constexpr (!WaitsInSleeps<Ctx>) {
        wait.poll();
    } else if constexpr (Cause == WaitsFor::message && WakesItsReader<Resource>) {
        wait.poll_on(ctx, *pole_table_t<Resource>::wait_word(resource));
    } else if constexpr (Cause == WaitsFor::room && WakesItsWriter<Resource>) {
        wait.poll_on(ctx, *pole_table_t<Resource>::room_word(resource));
    } else {
        wait.poll(ctx);
    }
}

// The end of a wait on the Resource.  It takes the mark of the word back, so the next step
// of the peer makes no call of the kernel, and it notes in the word how long the wait took,
// for the next one.  A wait that cannot sleep marks no word.
template <WaitsFor Cause, typename Ctx, typename Resource>
[[gnu::always_inline]] inline void end_wait([[maybe_unused]] watch::wait_scope& wait,
                                            [[maybe_unused]] Resource const& resource) noexcept {
    if constexpr (WaitsInSleeps<Ctx> && Cause == WaitsFor::message && WakesItsReader<Resource>) {
        wait.end_on(*pole_table_t<Resource>::wait_word(resource));
    } else if constexpr (WaitsInSleeps<Ctx> && Cause == WaitsFor::room && WakesItsWriter<Resource>) {
        wait.end_on(*pole_table_t<Resource>::room_word(resource));
    }
}

// Retries a polling read until it gives a value or `stop` reports.  It runs
// only after the first read found nothing, so it is outlined and cold.  It
// waits through a watch::wait_scope, which refuses a wait that breaks the
// priority order and aborts on a cycle of waits across sessions.  It pauses
// before each try, also before the first one, because the read before the
// wait has just found nothing.  It tests `stop` before each try.  The result
// holds the value, and no value when `stop` reported.  With no_stop the wait
// has no test of `stop`, and it gives the value itself.  The expect stands
// right after the test of the same Option, so the compiler folds its check.
// The type of `ctx`, the context of the step, decides if the wait can sleep.
//
// The wait keeps the cold mark also for a receiver that waits at each step.
// With no mark the polls of the loop stand closer together.  In a ping-pong of
// two threads that wait at each step, a round trip through wait_for_payload of
// fixy/session/CrashTransport.h then takes 278 ticks in place of 239.  The
// probable cause is that a tighter poll takes the line from the writer more
// often.
template <typename T, typename Ctx, typename Transport, typename Stop, typename Resource>
    requires IsLentForm<Resource>
[[gnu::cold, gnu::noinline]] auto
wait_for_arrival(Ctx const& ctx, Transport& transport, Stop& stop, Resource& resource,
                 watch::endpoint_id endpoint) noexcept(read_is_nothrow<Transport, Resource, T>()
                                                       && ::foundation::linear::LentNothrowCall<Stop&>) {
    constexpr bool can_stop = !std::is_same_v<Stop, no_stop>;
    watch::wait_scope wait{endpoint};
    for (;;) {
        ::fixy::session::detail::poll_wait<WaitsFor::message>(ctx, wait, resource);
        if constexpr (can_stop) {
            if (::foundation::linear::call_lent(static_cast<step_body_t<Stop>&>(stop))) {
                ::fixy::session::detail::end_wait<WaitsFor::message, Ctx>(wait, resource);
                return ::fixy::Option<T>{};
            }
        }
        ::fixy::Option<T> arrived =
            ::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&>&>(transport), resource);
        if (arrived.is_some()) {
            ::fixy::session::detail::end_wait<WaitsFor::message, Ctx>(wait, resource);
            if constexpr (can_stop) {
                return arrived;
            } else {
                return std::move(arrived).expect("the read gave a value");
            }
        }
    }
}

// Retries a trying write until it takes the value or `stop` reports, as
// wait_for_arrival retries a read.  It tests `stop` before each try.  The
// result holds the value when `stop` reported, and no value when the
// transport took it.  With no_stop the wait has no test of `stop` and
// no result.  It keeps the cold mark, as wait_for_arrival does: a tighter poll
// can take the line from the writer more often.
template <typename Ctx, typename Transport, typename Stop, typename Resource, typename T>
    requires IsLentForm<Resource>
[[gnu::cold, gnu::noinline]] auto
wait_for_room(Ctx const& ctx, Transport& transport, Stop& stop, Resource& resource, T& value,
              watch::endpoint_id endpoint) noexcept(::foundation::linear::LentNothrowCall<Transport&, Resource&, T&>
                                                    && ::foundation::linear::LentNothrowCall<Stop&>
                                                    && (std::is_same_v<Stop, no_stop>
                                                        || std::is_nothrow_move_constructible_v<T>)) {
    constexpr bool can_stop = !std::is_same_v<Stop, no_stop>;
    watch::wait_scope wait{endpoint};
    for (;;) {
        if constexpr (can_stop) {
            if (::foundation::linear::call_lent(static_cast<step_body_t<Stop>&>(stop))) {
                ::fixy::session::detail::end_wait<WaitsFor::room, Ctx>(wait, resource);
                return ::fixy::Option<T>::some(std::move(value));
            }
        }
        if (::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&, T&>&>(transport), resource,
                                            value)) {
            ::fixy::session::detail::end_wait<WaitsFor::room, Ctx>(wait, resource);
            if constexpr (can_stop) {
                return ::fixy::Option<T>{};
            } else {
                return;
            }
        }
        ::fixy::session::detail::poll_wait<WaitsFor::room>(ctx, wait, resource);
    }
}

// The same for a trying write of a linear payload, which the write gave
// back at the first try.  Each try moves the value in again.  The first
// retry comes before the first pause, as in wait_for_room, so room that
// came while the scope opened costs no pause.
//
// `back` holds the value at each try: the wait fills it before the first
// try, and a try that the write refuses fills it again with the value that
// the write gave back.  An Option of a linear value takes no assignment, so
// each try takes the value out and fills the Option again.  The wait is
// flat, so the take, the expect and the fill inline into it, and the fill
// stands in view of the expect of the next try.  The compiler then folds the
// check of the expect.  A cold function inlines a shared member only so.
// `back` is returned at one return only, so it is no return slot that the
// stop test can reach, and the compiler keeps its fill in view.  The wait keeps
// the cold mark, as wait_for_arrival does: a tighter poll can take the line
// from the writer more often.
template <typename Ctx, typename Transport, typename Stop, typename Resource, typename T>
    requires IsLentForm<Resource>
[[gnu::cold, gnu::noinline, gnu::flatten]] auto wait_for_room_moved(
    Ctx const& ctx, Transport& transport, Stop& stop, Resource& resource, T value,
    watch::endpoint_id endpoint) noexcept(::foundation::linear::LentNothrowCall<Transport&, Resource&, T&&>
                                          && ::foundation::linear::LentNothrowCall<Stop&>
                                          && std::is_nothrow_move_constructible_v<T>) {
    constexpr bool can_stop = !std::is_same_v<Stop, no_stop>;
    watch::wait_scope wait{endpoint};
    ::fixy::Option<T> back = ::fixy::Option<T>::some(static_cast<T&&>(value));
    for (;;) {
        if constexpr (can_stop) {
            if (::foundation::linear::call_lent(static_cast<step_body_t<Stop>&>(stop))) {
                ::fixy::session::detail::end_wait<WaitsFor::room, Ctx>(wait, resource);
                return back;
            }
        }
        ::fixy::Option<T> returned =
            ::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&, T>&>(transport), resource,
                                            back.take().expect("the wait holds the value"));
        if (returned.is_none()) {
            ::fixy::session::detail::end_wait<WaitsFor::room, Ctx>(wait, resource);
            if constexpr (can_stop) {
                return ::fixy::Option<T>{};
            } else {
                return;
            }
        }
        back.fill(std::move(returned).expect("the write gave the value back"));
        ::fixy::session::detail::poll_wait<WaitsFor::room>(ctx, wait, resource);
    }
}

// Writes `value` through a trying write, unless `stop` reports before a
// try.  The result holds the value when `stop` reported, and no value when
// the transport took it.  A write that finds room costs one test of `stop`
// and one call.  The caller gives the value by move, and a write of a
// copyable payload reads it through a reference.
template <typename T, typename Ctx, typename Transport, typename Stop, typename Resource>
    requires IsLentForm<Resource>
[[nodiscard]] constexpr ::fixy::Option<T>
write_unless(Ctx const& ctx, Transport& transport, Stop& stop, Resource& resource, T&& value,
             watch::endpoint_id endpoint) noexcept(write_is_nothrow<Transport, Resource, T>()
                                                   && ::foundation::linear::LentNothrowCall<Stop&>
                                                   && std::is_nothrow_move_constructible_v<T>) {
    if (::foundation::linear::call_lent(static_cast<step_body_t<Stop>&>(stop))) [[unlikely]]
        return ::fixy::Option<T>::some(std::move(value));
    if constexpr (::foundation::linear::LinearValue<T>) {
        // The expect stands right after the test of the same Option, so the
        // compiler folds its check.
        ::fixy::Option<T> back = ::foundation::linear::call_lent(
            static_cast<step_body_t<Transport, Resource&, T>&>(transport), resource, std::move(value));
        if (back.is_none()) [[likely]]
            return back;
        return ::fixy::session::detail::wait_for_room_moved(
            ctx, transport, stop, resource, std::move(back).expect("the write gave the value back"), endpoint);
    } else {
        if (::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&, T&>&>(transport), resource,
                                            value)) [[likely]]
            return ::fixy::none;
        return ::fixy::session::detail::wait_for_room(ctx, transport, stop, resource, value, endpoint);
    }
}

// Writes `value` through either write shape.  A trying write that finds
// room costs one call.  A declared write gets the scope opened for it.  The
// caller gives the value by move, and a write of a copyable payload reads it
// through a reference.  `ctx` is the context of the step, or no_context.
template <typename T, typename Ctx, typename Transport, typename Resource>
    requires IsLentForm<Resource>
[[gnu::always_inline]] constexpr void
write_through([[maybe_unused]] Ctx const& ctx, Transport& transport, Resource& resource, T&& value,
              watch::endpoint_id endpoint) noexcept(write_is_nothrow<Transport, Resource, T>()) {
    if constexpr (TryWrite<Transport, Resource, T> && ::foundation::linear::LinearValue<T>) {
        // The call is qualified, so argument-dependent lookup finds no
        // overload of a different file, and a gate that reads this body
        // reads no open template.  The expect stands right after the test of
        // the same Option, so the compiler folds its check.
        ::fixy::Option<T> back = ::foundation::linear::call_lent(
            static_cast<step_body_t<Transport, Resource&, T>&>(transport), resource, std::move(value));
        if (back.is_some()) [[unlikely]] {
            no_stop never{};
            ::fixy::session::detail::wait_for_room_moved(
                ctx, transport, never, resource, std::move(back).expect("the write gave the value back"), endpoint);
        }
    } else if constexpr (TryWrite<Transport, Resource, T>) {
        if (!::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&, T&>&>(transport), resource,
                                             value)) [[unlikely]] {
            no_stop never{};
            ::fixy::session::detail::wait_for_room(ctx, transport, never, resource, value, endpoint);
        }
    } else {
        watch::wait_scope wait{endpoint};
        ::foundation::linear::call_lent(transport, resource, std::move(value), wait);
    }
}

// Reads a value through either read shape.  An empty first Option of a
// polling read goes to the cold wait, which gives the value.  The expect
// stands right after the test of the same Option, so the compiler folds its
// check.
template <typename T, typename Ctx, typename Transport, typename Resource>
    requires IsLentForm<Resource>
[[nodiscard, gnu::always_inline]] constexpr T
read_through([[maybe_unused]] Ctx const& ctx, Transport& transport, Resource& resource,
             watch::endpoint_id endpoint) noexcept(read_is_nothrow<Transport, Resource, T>()) {
    if constexpr (PollRead<Transport, Resource, T>) {
        ::fixy::Option<T> arrived =
            ::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&>&>(transport), resource);
        if (arrived.is_none()) [[unlikely]] {
            no_stop never{};
            return ::fixy::session::detail::wait_for_arrival<T>(ctx, transport, never, resource, endpoint);
        }
        return std::move(arrived).expect("the first read gave a value");
    } else {
        watch::wait_scope wait{endpoint};
        return ::foundation::linear::call_lent(transport, resource, wait);
    }
}

// Reads a value through a polling read, unless `stop` reports before a try.
// The result holds the value, and no value when `stop` reported.  A read
// that finds the message costs one test of `stop` and one call.  A declared
// read waits inside its call, where no test of `stop` runs, so this read
// takes only a polling read.
template <typename T, typename Ctx, typename Transport, typename Stop, typename Resource>
    requires IsLentForm<Resource> && PollRead<Transport, Resource, T>
[[nodiscard]] constexpr ::fixy::Option<T>
read_unless(Ctx const& ctx, Transport& transport, Stop& stop, Resource& resource,
            watch::endpoint_id endpoint) noexcept(read_is_nothrow<Transport, Resource, T>()
                                                  && ::foundation::linear::LentNothrowCall<Stop&>) {
    if (::foundation::linear::call_lent(static_cast<step_body_t<Stop>&>(stop))) [[unlikely]]
        return ::fixy::Option<T>{};
    ::fixy::Option<T> arrived =
        ::foundation::linear::call_lent(static_cast<step_body_t<Transport, Resource&>&>(transport), resource);
    if (arrived.is_some()) [[likely]]
        return arrived;
    return ::fixy::session::detail::wait_for_arrival<T>(ctx, transport, stop, resource, endpoint);
}

// A read of the same shape as `read` that gives each value it reads to
// `seen` first.  A decorator uses it to learn what its inner handle read.
// The read moves into the result, so the gate of the inner handle reads each
// capture of the read as its own, as the gate of the decorator read it.
template <typename T, typename Resource, typename Read, typename Seen>
[[nodiscard]] constexpr auto observed_read(Read read, Seen seen) noexcept {
    using Lent = LentResource<Resource>;
    if constexpr (PollRead<Read, Resource, T>) {
        return [read = std::move(read),
                seen](Lent& resource) mutable noexcept(read_is_nothrow<Read, Resource, T>()) -> ::fixy::Option<T> {
            ::fixy::Option<T> got =
                ::foundation::linear::call_lent(static_cast<step_body_t<Read, Lent&>&>(read), resource);
            for (T const& value : got)
                ::foundation::linear::call_lent(seen, value);
            return got;
        };
    } else {
        return [read = std::move(read), seen](Lent& resource, watch::wait_scope& wait) mutable noexcept(
                   read_is_nothrow<Read, Resource, T>()) -> T {
            T got = ::foundation::linear::call_lent(read, resource, wait);
            ::foundation::linear::call_lent(seen, got);
            return got;
        };
    }
}

// A write of the same shape as `write` that calls `taken` once the
// transport took the value.  The write moves into the result, as the read
// of observed_read does.
template <typename T, typename Resource, typename Write, typename Taken>
[[nodiscard]] constexpr auto observed_write(Write write, Taken taken) noexcept {
    using Lent = LentResource<Resource>;
    if constexpr (TryWrite<Write, Resource, T> && ::foundation::linear::LinearValue<T>) {
        return [write = std::move(write), taken](Lent& resource, T&& value) mutable noexcept(
                   write_is_nothrow<Write, Resource, T>()) -> ::fixy::Option<T> {
            ::fixy::Option<T> back = ::foundation::linear::call_lent(static_cast<step_body_t<Write, Lent&, T>&>(write),
                                                                     resource, std::move(value));
            if (back.is_none()) ::foundation::linear::call_lent(taken);
            return back;
        };
    } else if constexpr (TryWrite<Write, Resource, T>) {
        return [write = std::move(write),
                taken](Lent& resource, T& value) mutable noexcept(write_is_nothrow<Write, Resource, T>()) -> bool {
            const bool is_taken =
                ::foundation::linear::call_lent(static_cast<step_body_t<Write, Lent&, T&>&>(write), resource, value);
            if (is_taken) ::foundation::linear::call_lent(taken);
            return is_taken;
        };
    } else {
        return [write = std::move(write), taken](Lent& resource, T&& value, watch::wait_scope& wait) mutable noexcept(
                   write_is_nothrow<Write, Resource, T>()) {
            ::foundation::linear::call_lent(write, resource, std::move(value), wait);
            ::foundation::linear::call_lent(taken);
        };
    }
}

}  // namespace detail

// ── The value of a keyed message ─────────────────────────────────────
//
// A keyed message, a PeerMsg or a Labelled, is its label word and then
// the value of its payload.  The label step sends or reads the word.  The
// handle then stands at the value step, a plain Send or Recv of the
// payload, which moves the value through a transport of that type.  A
// payload of void has no value.  The label word is then the whole
// message, and the handle stands past the label step.
//
// The label step and the value step are one message.  The crash transport
// of fixy/session/CrashTransport.h counts them as one message, and it
// refuses a crash between them.  The label step does not change the
// permission set.  The value step changes it, as each plain Send or Recv
// of the payload does.  The payload walk of fixy/session/Classification.h
// reads the payload of a keyed message, so the permission flow of the
// whole protocol changes the set at the same message.

// The two metafunctions live in detail, so no program specializes them:
// the handle, the crash transport and the checkpoint read the landing of
// a keyed step here, and a specialization would move one end past a value
// that the peer sends.
namespace detail {

// Has no constant definition.  A call to it stops the constant evaluation,
// and the diagnostic names it.
void a_keyed_step_carries_no_message() noexcept;

// True when the payload rule of the family of `message` has the role
// message (fixy/session/Registry.h).
[[nodiscard]] consteval bool is_keyed_message(std::meta::info message) {
    namespace tr = ::fixy::session::transition;
    const tr::payload_lookup rule = tr::lookup_payload_rule(protocol_registry, message);
    return rule.is_found && rule.entry.role == tr::payload_role::message;
}

// The payload of a keyed message: the value that its payload rule names.
[[nodiscard]] consteval std::meta::info keyed_value_of(std::meta::info message) {
    namespace tr = ::fixy::session::transition;
    const tr::payload_lookup rule = tr::lookup_payload_rule(protocol_registry, message);
    const tr::static_run<std::meta::info> argument = tr::template_arguments_run(std::meta::dealias(message));
    if (rule.entry.value_argument >= argument.size()) a_keyed_step_carries_no_message();
    return std::meta::dealias(argument[rule.entry.value_argument]);
}

// The payload of a keyed message, the value of its rule.  The primary has
// no definition, so a message of another family has no member type, and a
// reader that needs one stops the build.
template <typename Message, bool IsKeyed = is_keyed_message(^^Message)>
struct keyed_value;
template <typename Message>
struct keyed_value<Message, true> {
    using type = typename[:keyed_value_of(^^Message):];
};

// The position after the label word of a keyed step: the value step, or
// the continuation when the payload is void.  The template parameters of
// the partial specializations have the names that the handle classes use,
// because GCC can print a Send or a Recv with the names of another
// specialization, and the fixtures match the printed names.
template <typename Step>
struct keyed_landing;
template <typename T, typename R>
struct keyed_landing<Send<T, R>> {
    using type =
        std::conditional_t<std::is_void_v<typename keyed_value<T>::type>, R, Send<typename keyed_value<T>::type, R>>;
};
template <typename T, typename R>
struct keyed_landing<Recv<T, R>> {
    using type =
        std::conditional_t<std::is_void_v<typename keyed_value<T>::type>, R, Recv<typename keyed_value<T>::type, R>>;
};

}  // namespace detail

template <typename Message>
using keyed_value_t = typename detail::keyed_value<Message>::type;

template <typename Step>
using keyed_landing_t = typename detail::keyed_landing<Step>::type;

// True when the message of a keyed step has a value.
template <typename Step>
concept keyed_step_has_value_v = !std::is_void_v<keyed_value_t<typename Step::message_type>>;

// ── Wire words ───────────────────────────────────────────────────────
//
// The Transport carries a word as a LabelWord of fixy/session/Wire.h,
// which holds the 64 bits of a label word.

// True when each label branch of the Select or the Offer names a label
// key, so its wire words are label words.  It is a concept, so no program
// specializes it: branch_of_wire_word reads it to decode a received word.
template <typename Choice>
concept is_keyed_choice_v = ::fixy::session::transition::is_keyed_choice_type(detail::protocol_registry, ^^Choice);

namespace detail {

// The word of branch I.  A branch that is no label has no word, because
// the peer never picks it: the endpoint enters it on an event.
template <typename Choice, std::size_t I>
consteval LabelWord branch_wire_word_of() {
    constexpr ::fixy::session::transition::wire_word word =
        ::fixy::session::transition::wire_word_of(protocol_registry, ^^Choice, I);
    static_assert(word.is_wired, "fixy::session::diagnostic [Branch_Has_No_Wire_Word]: branch I of the choice is no "
                                 "label, so no endpoint picks it with a word.  The endpoint enters such a branch on "
                                 "an event, for example the detection of a crash.");
    return word.value;
}

// The word of each branch of the choice, and whether the branch has one.
template <typename Choice>
consteval ::fixy::session::transition::static_run<::fixy::session::transition::wire_word> wire_words_of() {
    ::fixy::session::transition::stack<::fixy::session::transition::wire_word> words{};
    for (std::size_t index = 0; index < Choice::branch_count; ++index) {
        ::fixy::session::transition::push(
            words, ::fixy::session::transition::wire_word_of(protocol_registry, ^^Choice, index));
    }
    return ::fixy::session::transition::to_static_run(words);
}

template <typename Choice>
inline constexpr auto wire_words_v = wire_words_of<Choice>();

}  // namespace detail

// The word that select<I>() sends for branch I of Choice.  The handle reads
// the registry and not this spelling, so a specialization of it changes
// only what its author reads.
template <typename Choice, std::size_t I>
inline constexpr LabelWord branch_wire_word_v = detail::branch_wire_word_of<Choice, I>();

inline constexpr std::size_t no_branch = static_cast<std::size_t>(-1);

// The branch of Choice that a received word names, or no_branch.  A keyed
// choice compares the word with the label word of each label branch, so
// a word that no label of Choice has names no branch.  A positional
// choice reads the word as a position.  In either kind a branch that is
// no label has no word, so the wire never enters it: the crash transport
// of fixy/session/CrashTransport.h enters a crash branch with
// HandleFactory::recover.
// Complexity: linear in the branches, each step a compare with a
// constant.
template <typename Choice>
[[nodiscard]] constexpr std::size_t branch_of_wire_word(LabelWord word) noexcept {
    constexpr std::size_t count = Choice::branch_count;
    if constexpr (!is_keyed_choice_v<Choice>) {
        constexpr auto& words = detail::wire_words_v<Choice>;
        const std::uint64_t position = std::to_underlying(word);
        if (position >= count || !words[static_cast<std::size_t>(position)].is_wired) return no_branch;
        return static_cast<std::size_t>(position);
    } else {
        constexpr auto& words = detail::wire_words_v<Choice>;
        for (std::size_t index = 0; index < count; ++index) {
            if (words[index].is_wired && words[index].value == word) return index;
        }
        return no_branch;
    }
}

namespace detail {

template <typename Choice, std::size_t I>
consteval auto branch_landing_of() {
    using Branch = branch_at_t<Choice, I>;
    if constexpr (is_keyed_choice_v<Choice> && wire_words_v<Choice>[I].is_wired) {
        return std::type_identity<keyed_landing_t<Branch>>{};
    } else {
        return std::type_identity<Branch>{};
    }
}

}  // namespace detail

// The protocol at which a choice enters branch I.  A label branch of a
// keyed choice enters past its label word: at the value step, or past the
// message when its payload is void.  Every other branch enters at the
// branch.  A decorator that tracks the protocol of its inner handle reads
// it here.
template <typename Choice, std::size_t I>
using branch_landing_t = typename decltype(detail::branch_landing_of<Choice, I>())::type;

}  // namespace fixy::session
