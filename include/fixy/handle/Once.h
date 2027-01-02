#pragma once

// Two initialize-once handles: a cross-thread once-gate whose losers wake by
// themselves, and a lazily-constructed value built on top of it.
//
//   Lazy<T>          a value built at the first get_or_init, ended with the
//                    Lazy
//   ProcessLazy<T>   the same value for the whole process: a constinit
//                    variable of it runs no code at the start of the
//                    process, and its destructor is trivial, so the value
//                    lives until the end of the process and no unit
//                    registers an end with the C library.
//                    ref_of_static<^^cell>() of foundation/core/Ref.h lends the
//                    value with the brand of static storage

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/DozeRight.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ClaimRegistry.h>
#include <foundation/os/WaitEngine.h>

#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

// The claim the carrier in this header makes that no lattice grades.
// foundation/diag/RowHash.h folds the identity, so the carrier takes a
// cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct lazy;
}  // namespace fixy::row_discipline

namespace fixy::handle {
namespace detail {
// The end of the value of a Lazy: with the Lazy, or never, for a value of the
// whole process (ProcessLazy).
enum class LazyEnd : std::uint8_t {
    with_the_lazy,
    never,
};
}  // namespace detail
template <typename T, detail::LazyEnd End>
class Lazy;
}  // namespace fixy::handle

namespace foundation::core {

// The door of a Lazy to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and Lazy is its one
// friend.  The invariant: a Lazy lends its value only after the gate reads
// the end of the build, the value lives as long as the pinned Lazy, and the
// brand is the brand of the value or the fresh brand of the call.  A home
// owner row of utils/rule-table.txt keeps this definition in this header.
class LazyRefDoor final : ::foundation::NoObject<LazyRefDoor> {
    template <typename T, ::fixy::handle::detail::LazyEnd End>
    friend class ::fixy::handle::Lazy;

    // The value of a built Lazy, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace fixy::handle {

// std::call_once is rejected here.  The library implementation reaches
// pthread_once, which parks a losing thread in the kernel at once, and the winner
// then pays the call that wakes it.  The losers below spin first, because most
// winners run a short startup registration.
//
// A loser waits until the winner ends, with no exit: a winner that never
// ends its body leaves each loser in the wait.  The reads of the wait back
// off and count each sign of a lost core (back_off_until of
// foundation/os/WaitEngine.h), and a call after the end of the body reads no
// counter of the core.  A long body, such as the load of the facts of a host, takes
// milliseconds, and the losers then sleep between two reads (long back-off of that
// header).  A wait with no exit carries Div (foundation/effects/Effect.h), and a
// loser posts its outbox before each sleep.  So call and get_or_init take the
// context of the caller, and the context owns Div and Alloc
// (foundation/effects/DozeRight.h).  The context of the hot path owns no atom.
//
// The word of a gate holds the states of a claim of foundation/os/ClaimRegistry.h:
// free before the body, a claim with the mark of the process while the body runs,
// and published after it.  The end of the Lazy that holds the gate closes it with a
// word of its own.
//
// A fork in the middle of the body copies the claim into the child, where no thread
// ends the body.  The child has a different mark, so its first call takes the claim
// over and runs its own body.  A Lazy then builds its value again over the bytes of
// the build that stopped, and what that build held stays lost in the child.  A body
// does not fork: a second thread of the child would run the body beside it.

// The reason of the twin that refuses a build with a worker or a host of a pool.
#define CRUCIBLE_PARKING_BUILD_REFUSAL                                                                               \
    "the body of a gate that runs one time reaches no worker and no host of a pool: a join there can help with a "   \
    "job that calls the same gate, and that call waits for the end of the body on the thread of the body.  Compute " \
    "the parts of the value before the gate, and let the body put them together"

namespace detail {

// The word of a gate that the end of its Lazy closed.  No claiming word has this
// value, because a mark has at most 31 bits.
inline constexpr std::uint32_t kGateClosed = ~std::uint32_t{0};

// The fatal exit of a call of a gate whose Lazy ends its value.
[[noreturn]] CRUCIBLE_COLD inline void report_call_of_an_ended_lazy_() noexcept {
    ::foundation::core::fatal("get_or_init of a Lazy runs in the code of its value, while the Lazy ends that value");
}

}  // namespace detail

class Once : ::foundation::Pinned<Once> {
    alignas(64)::foundation::core::Atomic<std::uint32_t> state_{::foundation::os::detail::kClaimFree};

    template <typename T, detail::LazyEnd End>
    friend class Lazy;

    // Closes the gate for the end of its Lazy: done() is then false, and a call of
    // the Lazy ends the process.  No other thread uses the gate at the end of its
    // Lazy.
    void close_() noexcept { state_.store_release(detail::kGateClosed); }

    // The wait of a call that lost the claim: it backs off until the body
    // ends.  The wait is a function of its own, so its locals are not in the
    // scope of the call of the body.  A body that can throw then needs no
    // cleanup of them in a caller with noexcept, which under ThreadSanitizer
    // would call __cxa_call_terminate of libstdc++.  The tag is for the post of the
    // outbox before a sleep.
    template <bool OfALazy>
    void wait_for_the_body_(::foundation::effects::cap::Alloc alloc) const noexcept {
        auto const has_run = [this]() noexcept {
            std::uint32_t const seen = state_.load_acquire();
            if constexpr (OfALazy) {
                if (seen == detail::kGateClosed) [[unlikely]] {
                    detail::report_call_of_an_ended_lazy_();
                }
            }
            return seen == ::foundation::os::detail::kClaimPublished;
        };
        ::foundation::os::BackOffTurns backoff = ::foundation::os::BackOffTurns::first();
        // One thread runs the body for the whole wait, so the state is the progress.
        auto const state = [this]() noexcept {
            return ::foundation::core::widen<std::uint64_t>(state_.load_acquire());
        };
        auto const before_sleep = [alloc]() noexcept { return ::foundation::alloc::flush_thread_outbox(alloc); };
        ::foundation::os::WaitEngine::back_off_until(::foundation::os::SpinSite::once_wait, backoff, has_run, state,
                                                     before_sleep);
    }

    // True when the calling thread claimed the body, and false after the end of the
    // body of another thread.  A claim of a different mark is one of a parent whose
    // thread this process lacks, so the call takes it over.  Only the end of a Lazy
    // closes a gate, so only the call of a Lazy tests the closed state.
    template <bool OfALazy>
    [[nodiscard, gnu::cold, gnu::noinline]] bool claim_or_wait_(::foundation::effects::cap::Alloc alloc) noexcept {
        std::uint32_t const mark = ::foundation::os::detail::claim_mark_after_arm();
        for (;;) {
            std::uint32_t const seen = state_.load_acquire();
            if (seen == ::foundation::os::detail::kClaimPublished) return false;
            if constexpr (OfALazy) {
                if (seen == detail::kGateClosed) [[unlikely]] {
                    detail::report_call_of_an_ended_lazy_();
                }
            }
            if (::foundation::os::detail::is_claim_of(seen, mark)) {
                wait_for_the_body_<OfALazy>(alloc);
                return false;
            }
            if (state_.cas_acq_rel(seen, ::foundation::os::detail::claiming_word(mark)).is_ok()) return true;
        }
    }

    // The body of call.  A call after the end of the body is one load.
    template <bool OfALazy, ::foundation::effects::CtxMayDoze Ctx, typename F>
    void run_once_(Ctx const& ctx, F&& f) noexcept(noexcept(std::forward<F>(f)())) {
        if (done()) [[likely]] {
            return;
        }
        if (claim_or_wait_<OfALazy>(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx))) {
            ::foundation::linear::call_lent(std::forward<F>(f));
            state_.store_release(::foundation::os::detail::kClaimPublished);
        }
        // This is a template, so a postcondition would pull the
        // contract-failure symbol into every instantiating translation
        // unit and break the link for a static library that does not
        // carry the handler.  Each path to this line leaves the gate
        // published.
    }

public:
    constexpr Once() noexcept = default;

    // Runs f on the first call of the gate, and waits for its end on each
    // other call.  A call that loses runs no f, and no call consumes f, so f
    // holds no linear value by value (HoldsNoLinearValue of
    // foundation/Linear.h).  f reaches no worker and no host of a pool
    // (parks_its_caller of foundation/Transfer.h): a join in f could help with a
    // job that calls the same gate, and that call would wait for its own thread.
    template <typename Ctx, typename F>
        requires ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::linear::LentCall<F>
              && ::foundation::linear::HoldsNoLinearValue<F> && ::foundation::transfer::ReachesNoParkingDoor<F>
    void call(Ctx const& ctx, F&& f) noexcept(noexcept(std::forward<F>(f)())) {
        run_once_<false>(ctx, std::forward<F>(f));
    }

    // An f that holds a linear value by value binds to this overload, so the
    // refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
    // The overload tests no call, as the twin of call_lent does.
    template <typename Ctx, typename F>
        requires ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::core::LinearBody<F>
    void call(Ctx const& ctx, F&& f) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // An f that reaches a door that parks its caller binds to this overload, so the
    // refusal gives its reason.
    template <typename Ctx, typename F>
        requires ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::linear::LentCall<F>
                  && ::foundation::linear::HoldsNoLinearValue<F> && (!::foundation::transfer::ReachesNoParkingDoor<F>)
    void call(Ctx const& ctx, F&& f) = delete(CRUCIBLE_PARKING_BUILD_REFUSAL);

    [[nodiscard]] bool done() const noexcept {
        return state_.load_acquire() == ::foundation::os::detail::kClaimPublished;
    }
};

// A Lazy owns one object of its type argument, in its own bytes.  No member has
// the type of that object, so the class states by_arguments{} of
// foundation/Transfer.h: each walk by type then reads the type argument in
// place of the bytes.  A Lazy of a View holds a borrow, and a Lazy of a value
// that two threads cannot share is no value that they can share.
//
// End states when the value ends.  A Lazy ends its value with the Lazy.  A
// ProcessLazy never ends it, so its destructor is trivial: a process-wide
// variable of it holds a value that code at the end of the process can still
// read, and no unit registers an end with the C library.
template <typename T, detail::LazyEnd End = detail::LazyEnd::with_the_lazy>
class[[= ::foundation::transfer::by_arguments{}]] Lazy : ::foundation::Pinned<Lazy<T, End>> {
    alignas(T) unsigned char storage_[sizeof(T)]{};
    Once once_{};

    // These bytes hold a T whose lifetime begins at the placement new
    // inside get_or_init.  The character array storage_ provides the
    // storage.  __builtin_launder re-establishes the new object, which the
    // optimizer cannot see: under strict aliasing it is otherwise free to
    // assume the character array is still the live object.
    //
    // start_lifetime_as is the wrong tool here.  It would create a
    // fresh T at the address, ending the placement-new object's
    // lifetime and leaving the destructor below to run against a
    // different object.  It suits an implicit-lifetime T that is never
    // placement-new'd, and T here is arbitrary.
    [[nodiscard]] T* storage_ptr_() noexcept {
        return __builtin_launder(static_cast<T*>(static_cast<void*>(storage_)));
    }
    [[nodiscard]] const T* storage_ptr_() const noexcept {
        return __builtin_launder(static_cast<const T*>(static_cast<const void*>(storage_)));
    }

public:
    using row_discipline = ::fixy::row_discipline::lazy;
    using row_payload = T;

    constexpr Lazy() noexcept = default;

    // The gate closes before the value ends, so the code of the value that reaches
    // its Lazy through a second name finds no value, and a get_or_init by it ends
    // the process (the code of an element of foundation/core/Owner.h).  The gate
    // stays open for a value whose end runs no code of a caller (EndRunsCode),
    // also when the end is not trivial, as for a Box of an int.
    ~Lazy()
        requires(End == detail::LazyEnd::with_the_lazy)
    {
        if (once_.done()) {
            if constexpr (::foundation::core::EndRunsCode<T>) {
                once_.close_();
            }
            storage_ptr_()->~T();
        }
    }

    // A value of the whole process lives until the end of the process.
    ~Lazy()
        requires(End == detail::LazyEnd::never)
    = default;

    // Builds the value one time, and gives it as a Ref with the brand that to()
    // gives for a T (carrier_brand_t of foundation/core/Ref.h).  The call
    // returns after the build, so the read of the value needs no test.  The
    // pack refuses each explicit argument, so no caller names the brand.  A
    // call that loses runs no f, and no call consumes f, so f holds no linear
    // value by value (HoldsNoLinearValue of foundation/Linear.h).  f reaches no
    // worker and no host of a pool, as at the gate (Once::call).
    template <class... Refused, typename Ctx, typename F, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
             && ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::linear::LentCallTo<T, F>
             && ::foundation::linear::HoldsNoLinearValue<F> && ::foundation::transfer::ReachesNoParkingDoor<F>
    [[nodiscard]] ::foundation::core::Ref<T, ::foundation::core::carrier_brand_t<T, Fresh>>
    get_or_init(Ctx const& ctx, F&& f) noexcept {
        static_assert(::foundation::linear::HoldsNoLinearValue<T>,
                      "Lazy: the gate lends its value and never gives it out, so a linear value would be lost at its "
                      "end: keep the value in an owner that consumes it");
        // Exceptions are off for the build, so no path here throws.
        // Both specifiers are unconditional rather than derived from F.
        // A derived one reads false for a lambda whose call operator is
        // not itself declared noexcept, and the warning that infers
        // from the body then flags the mismatch.
        once_.template run_once_<true>(ctx, [&]() noexcept {
            ::new(static_cast<void*>(storage_)) T(::foundation::linear::call_lent(std::forward<F>(f)));
        });
        return ::foundation::core::LazyRefDoor::lend_<::foundation::core::carrier_brand_t<T, Fresh>>(*storage_ptr_());
    }

    // An f that holds a linear value by value binds to this overload, so the
    // refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
    // The overload tests no call, as the twin of call_lent does.
    template <class... Refused, typename Ctx, typename F>
        requires(sizeof...(Refused) == 0) && ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::core::LinearBody<F>
    void get_or_init(Ctx const& ctx, F&& f) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // An f that reaches a door that parks its caller binds to this overload, so the
    // refusal gives its reason.
    template <class... Refused, typename Ctx, typename F>
        requires(sizeof...(Refused) == 0)
                 && ::foundation::effects::CtxMayDoze<Ctx> && ::foundation::linear::LentCallTo<T, F>
                 && ::foundation::linear::HoldsNoLinearValue<F> && (!::foundation::transfer::ReachesNoParkingDoor<F>)
    void get_or_init(Ctx const& ctx, F&& f) = delete(CRUCIBLE_PARKING_BUILD_REFUSAL);

    // The value as a Ref, or none before the end of the build.  Another
    // thread can run the build at the same time, so a value can be absent.
    // One acquire load of the gate.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] ::foundation::core::Option<::foundation::core::Ref<T, ::foundation::core::carrier_brand_t<T, Fresh>>>
    get() & noexcept {
        using Brand = ::foundation::core::carrier_brand_t<T, Fresh>;
        using Held = ::foundation::core::Ref<T, Brand>;
        if (!once_.done()) return ::foundation::core::Option<Held>{::foundation::core::none};
        return ::foundation::core::Option<Held>::some(::foundation::core::LazyRefDoor::lend_<Brand>(*storage_ptr_()));
    }

    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] ::foundation::core::Option<
        ::foundation::core::Ref<T const, ::foundation::core::carrier_brand_t<T, Fresh>>>
    get() const& noexcept {
        using Brand = ::foundation::core::carrier_brand_t<T, Fresh>;
        using Held = ::foundation::core::Ref<T const, Brand>;
        if (!once_.done()) return ::foundation::core::Option<Held>{::foundation::core::none};
        return ::foundation::core::Option<Held>::some(::foundation::core::LazyRefDoor::lend_<Brand>(*storage_ptr_()));
    }

    // The value of a ProcessLazy as a Ref with the brand of static storage, or none
    // before the end of the build.  Only ref_of_static<^^cell>() of
    // foundation/core/Ref.h builds the key, and it proves that the cell itself has
    // static storage.  A ProcessLazy of a const T gives only const access, so its Ref
    // crosses to each thread that can read a T.  One acquire load of the gate.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::Ref<T, ::foundation::core::StaticStorageBrand>>
    lend_static(::foundation::core::StaticHolderKey const& /*key*/) noexcept
        requires(End == detail::LazyEnd::never)
    {
        using Held = ::foundation::core::Ref<T, ::foundation::core::StaticStorageBrand>;
        if (!once_.done()) return ::foundation::core::Option<Held>{::foundation::core::none};
        return ::foundation::core::Option<Held>::some(
            ::foundation::core::LazyRefDoor::lend_<::foundation::core::StaticStorageBrand>(*storage_ptr_()));
    }

    [[nodiscard]] bool initialized() const noexcept { return once_.done(); }
};

// A value of the whole process, built at the first get_or_init and never
// ended (End).
template <typename T>
using ProcessLazy = Lazy<T, detail::LazyEnd::never>;

}  // namespace fixy::handle
