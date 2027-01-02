#pragma once

// The epoch arenas of the Ref family: one reservation of address space of the
// budget of a member tag, whose bytes live in epochs.
//
//   Tag::epoch_budget()                the budget of a member tag: a static
//                                      consteval function with no throw that
//                                      gives a ByteCount above zero and at
//                                      most kMaxEpochBudgetBytes
//   Tag::epoch_plan_budget()           the most bytes of the plans of the
//                                      epochs of a tag that states it (Plans
//                                      below)
//   epoch_run_bytes<T>(count)          the most bytes that an array of count
//                                      elements of T takes of an epoch, for
//                                      the sum of a budget
//   EpochPlan<T...>                    the constant spends of an epoch: one
//                                      slot of each listed type
//   epoch_plan_bytes<Plan>()           the most bytes that the slots of a plan
//                                      take of an epoch, for the sum of a
//                                      budget
//   mint_epoch_arena<Tag>(first_step)  an EpochArena<Tag> of a member tag with
//                                      a budget.  It reserves the budget and
//                                      commits the first step
//   try_back_epoch_arena<Tag>(first_step)
//                                      the memory of such an arena, an
//                                      EpochBacking, or the refusal of the host
//   mint_epoch_arena<Tag>(std::move(backing))
//                                      the arena of that memory
//   arena.with_epoch(body)             calls body with the Epoch of a new
//                                      epoch, and then ends each byte that the
//                                      epoch gave out
//   arena.with_epoch<Plan>(body)       the same, and body takes one EpochSlot
//                                      of each type of the plan after the
//                                      Epoch
//   std::move(slot).make(alloc, args...)
//                                      the one object of a slot, as a Ref of
//                                      the brand EpochOf<Tag>
//   epoch.array(alloc, count, fill), epoch.build_array<T>(alloc, count, make),
//   epoch.write_array<T>(alloc, count, writer)
//                                      the run doors of a BumpArena of
//                                      foundation/core/BumpArena.h, with the
//                                      brand EpochOf<Tag>.  Each gives an
//                                      EpochSpend: the run, or EpochFull for
//                                      a run past the budget, and for a run
//                                      whose commit the host refuses
//   epoch.commit_refusal()             the error of the host at the last
//                                      refused run, or none for the budget
//   retained_bytes()                   the bytes that can hold a frame after
//                                      the last epoch
//   committed_bytes(), reserved_bytes()
//                                      the bytes with access, and the bytes
//                                      of the reservation
//   set_retained_limit(limit)          the bytes that can hold a frame when an
//                                      epoch ends
//
// Memory
//   The mint reserves the budget of the tag, rounded up to whole pages, with
//   no access and no reserve of swap (reserve of foundation/os/PageSource.h),
//   so the reservation counts toward no limit of committed memory.  It
//   commits the first step for reads and writes, rounded up to whole pages.
//   When a spend passes the committed bytes, the cold path commits the prefix
//   of the reservation to at least twice the committed bytes and at most to
//   the budget, with one mprotect.  A run of epochs with one peak thus commits
//   in its first epoch, and no later epoch makes a call for it.  A page takes
//   a frame at its first touch.  At the end of an epoch, one MADV_DONTNEED
//   gives back the frames of the pages past the retained limit that the arena
//   touched.  Those pages keep their access, so the next epoch makes no call
//   to touch them again.  An epoch whose high-water mark stays at or below the
//   limit makes no call at its end, apart from the one of a row (Rows below).
//   The limit is default_retained_bytes_limit until set_retained_limit sets a
//   different one.  A decommit that the kernel refuses leaves the frames, and
//   refused_decommits() counts it.
//
//   A run past the budget gives EpochFull, with the bytes of the run and the
//   bytes that the epoch gave out.  The refused run takes no byte, so the body
//   gives the refusal back to its caller and the epoch ends as before.  The
//   budget of a tag bounds each epoch of its arenas, so an owner states the
//   bound of its work in the type of its tag.
//
//   A host that refuses the commit of a later step first gets a request of the bytes of
//   the run alone.  When it refuses that one too, the run gives EpochFull, and
//   epoch.commit_refusal() gives the error of the host.  The arena keeps its bytes, and a
//   later run asks again.
//
//   A host that refuses the reservation or the commit of the first step ends the process.
//   An owner that goes on after a refusal takes the memory first (try_back_epoch_arena),
//   and it mints the arena of the EpochBacking.  So each arena has its memory, and no
//   arena stands for a refusal.  The slots of a plan give no refusal: a host that refuses
//   their commit ends the process, so the first step of such an arena holds its plans.
//
// Rows
//   An arena whose large epochs are rare would keep the frames of the largest one up to the
//   retained limit, and nobody would use them.  So the arena counts its epochs in rows of
//   kEpochRow.  The end of a row gives back the frame of each page past kEpochRowFloor that no
//   epoch of the row touched, with the same call as the limit.  An arena with a large epoch in
//   each row takes no page fault for it again.  An arena of small epochs makes no call.
//   Nothing ends a row of an arena that opens no more epochs.  So a program that stops in the
//   middle of a row keeps the pages that it held then.
//
// Plans
//   An epoch gives an object only through a slot of its plan.  with_epoch of
//   a plan bumps the bytes of each slot of the plan before the body runs, so
//   the slots take the first bytes of the epoch, in the order of the plan, at
//   offsets that the plan fixes at compile time.  The slots of a plan take at
//   most epoch_plan_bytes of the plan, and a plan whose bytes pass the plan
//   budget of the tag does not compile.  The plan budget is
//   epoch_plan_budget() of the tag, or the budget of the tag when the tag
//   states none.  A tag whose budget has its body in one source file states a
//   plan budget with a body in the class, so each unit that opens an epoch of
//   a plan can read it.  The two budgets are constants, and the mint compares
//   them at compile time, in the unit of the mint, which reads the body of the
//   budget: a plan budget past the budget does not compile.  No check of a
//   budget runs at run time.  So no spend of the body takes the bytes of a
//   slot, and a constant spend never meets the end of the budget.  A slot
//   builds one object: make takes the slot as an rvalue and leaves it empty.
//   A second make of one name is then a use after a move, which the rule
//   use-after-move refuses, and a make of an empty slot ends the process.
//   The bytes of a slot that the body does not build stay unused until the
//   epoch ends.
//
// An EpochArena<Tag> has no make, no array and no build_array.  It gives
// bytes only in with_epoch(body), through the Epoch<EpochOf<Tag>> that the
// body takes by reference and the slots of the plan.  So the arena holds no
// byte when an epoch opens, and the epoch covers each byte that the arena
// gives out during the body.  After the body, each of those bytes dies.  The
// brand EpochOf<Tag> is the same for each epoch of the tag, so a callee in a
// source file takes Epoch<EpochOf<Tag>>& and EpochSlot<T, EpochOf<Tag>> with
// concrete types.
//
// The door refuses at compile time:
//   - a result of the body that holds a borrow that is no loan of a call
//     (BorrowsOnlyFromCalls of foundation/core/Choice.h), or names the epoch brand
//   - a capture that reaches a place that is not const and whose type can
//     hold the epoch brand, by value, through a reference, a pointer or a
//     borrow such as a Ref
//   - a capture that reaches the arena in a place that is not const, because
//     a body that reaches the arena could open a second epoch.  A const arena
//     opens no epoch, because with_epoch is a door of an arena that is not
//     const
//   - a capture that reaches a borrow slot in a place that the caller can
//     read after the epoch, such as a View that a body could keep
//     (StoresNoEpochBorrowOutside of foundation/core/CaptureStore.h).  A
//     borrow of the base whose owner is an arena tag holds no borrow of the
//     epoch, and neither does a stated address, so the gate reads them as
//     ArenaKeeps reads them, with the same readers of
//     foundation/core/TypeParts.h
// C++ const is shallow: a const place makes const only the parts that it
// holds by value.  The target of a pointer, a reference or a borrow keeps its
// own const, so a const pointer to an owner still reaches its arena.  The
// walk of the captures gives no answer for a class whose members it cannot
// read, and for a capture that reaches more types than the bound of the walk
// engine (foundation/core/TypeWalk.h): it stops the build there.  An array of
// a class behind a reference or a pointer is a refusal, with no read of its
// element.  The rule brand-escape refuses the epoch brand in an object of
// static or thread storage duration, and in a member of a class that does
// not state it as its brand_type (a carrier of the epoch).  So a body reaches
// no arena and no value of an epoch through a static object.  A plain View
// that view() of an ArenaRun gives carries no brand, so the store gate above
// keeps it inside the epoch.
//
// With AddressSanitizer, a new step and the end of an epoch poison the bytes
// of the arena, and each allocation unpoisons only the bytes that it gives
// (foundation/os/Poison.h).  A read of an ended epoch, or past the bytes of an
// allocation, then ends the process with a report.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The cold
// bodies are in src/foundation/alloc/EpochArena.cpp.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <new>
#include <type_traits>

namespace foundation::alloc {

// The largest budget of the epochs of a tag: 1 TiB of address space.
inline constexpr std::size_t kMaxEpochBudgetBytes = std::size_t{1} << 40;

// The epochs of one row of an arena, and the bytes that the end of a row never gives back
// (Rows above).  The page faults of these bytes would cost more than their frames.
inline constexpr std::uint32_t kEpochRow = 8;
inline constexpr core::ByteCount kEpochRowFloor{std::size_t{256} << 10};

// A member tag whose epochs have a budget: the tag states epoch_budget(), a
// static consteval function with no throw that gives a ByteCount.  The mint
// of an arena of the tag reads it at compile time, and refuses a budget of
// zero bytes or of more than kMaxEpochBudgetBytes.
template <class Tag>
concept EpochBudgetTag = core::ArenaMemberTag<Tag> && requires {
    { Tag::epoch_budget() } noexcept -> std::same_as<core::ByteCount>;
};

// A budget tag that states the plan budget of its epochs: epoch_plan_budget(),
// a static consteval function with no throw that gives a ByteCount, with a
// body in the class (Plans below).  The budget of the tag holds it, or the
// mint does not compile.
template <class Tag>
concept StatesEpochPlanBudget = EpochBudgetTag<Tag> && requires {
    { Tag::epoch_plan_budget() } noexcept -> std::same_as<core::ByteCount>;
};

// The most bytes that an array of count elements of T takes of an epoch: the
// bytes of the elements and, for the bump of its first element, the alignment
// of T.  A sum of such runs gives the budget of a tag (epoch_budget).  A
// count whose bytes pass 64 bits does not compile.
template <class T>
[[nodiscard]] consteval std::size_t epoch_run_bytes(std::size_t count) noexcept {
    return core::checked_add(core::checked_mul(count, sizeof(T)).expect("the bytes of a run of a budget fit 64 bits"),
                             alignof(T))
        .expect("the bytes of a run of a budget fit 64 bits");
}

// A type that a plan of an epoch can hold: an object of an arena (RefTarget and
// ArenaHolds of foundation/core/BumpArena.h).  The end of an epoch ends no object
// and clears no byte.
template <class T>
concept EpochPlanned = core::RefTarget<T> && core::ArenaHolds<T>;

// The constant spends of an epoch: one slot of each listed type, in the order
// of the list (Plans above).  A type can stand in the list more than one time,
// for more than one object of it.  A plan is a type only, and no code builds
// one.
template <EpochPlanned... Planned>
class EpochPlan final : ::foundation::NoObject<EpochPlan<Planned...>> {};

namespace detail {

template <class Plan>
inline constexpr bool is_epoch_plan_ = false;

template <class... Planned>
inline constexpr bool is_epoch_plan_<EpochPlan<Planned...>> = true;

template <std::size_t... Index>
struct EpochPlanIndices final {};

// The layout of the slots of a plan: one block, at the largest alignment of
// its types, with each slot at the alignment of its type after the slot
// before it.  The layout is a constant, so the place of each slot is a
// constant offset from the start of the block.
template <class Plan>
struct EpochPlanLayout;

template <class... Planned>
struct EpochPlanLayout<EpochPlan<Planned...>> final : ::foundation::NoObject<EpochPlanLayout<EpochPlan<Planned...>>> {
    // The offset of the slot at index, or the bytes of the block for the index
    // of the count of the plan.  Complexity: O(count of the plan), at compile
    // time.
    [[nodiscard]] static consteval std::size_t offset_(std::size_t index) noexcept {
        std::size_t offset = 0;
        std::size_t position = 0;
        std::size_t at_index = 0;
        [[maybe_unused]] auto const place = [&offset, &position, &at_index, index](std::size_t size,
                                                                                   std::size_t alignment) noexcept {
            offset = (offset + alignment - 1) & ~(alignment - 1);
            if (position == index) at_index = offset;
            offset += size;
            ++position;
        };
        (place(sizeof(Planned), alignof(Planned)), ...);
        return index == position ? offset : at_index;
    }

    // The largest alignment of a type of the plan, and one for an empty plan.
    [[nodiscard]] static consteval std::size_t alignment_() noexcept {
        std::size_t largest = 1;
        ((largest = alignof(Planned) > largest ? alignof(Planned) : largest), ...);
        return largest;
    }

    // The most bytes that the slots take of an epoch: epoch_run_bytes of one
    // element of each type.  The sum holds the bytes of the block and the
    // padding before its start.
    [[nodiscard]] static consteval std::size_t bound_() noexcept {
        std::size_t total = 0;
        ((total = core::checked_add(total, epoch_run_bytes<Planned>(1))
                      .expect("the bytes of the slots of a plan fit 64 bits")),
         ...);
        return total;
    }

    static constexpr std::size_t bytes = offset_(sizeof...(Planned));
    static constexpr std::size_t alignment = alignment_();
    using indices = EpochPlanIndices<__integer_pack(sizeof...(Planned))...>;
};

// The type of the slot at index of a plan.
template <class Plan, std::size_t Index>
struct EpochPlanned_;

template <class... Planned, std::size_t Index>
struct EpochPlanned_<EpochPlan<Planned...>, Index> final
    : ::foundation::NoObject<EpochPlanned_<EpochPlan<Planned...>, Index>> {
    using type = Planned...[Index];
};

}  // namespace detail

// A plan of an epoch: an EpochPlan of the types of its slots.
template <class Plan>
concept EpochPlanList = detail::is_epoch_plan_<Plan>;

// The most bytes that the slots of a plan take of an epoch, for the sum of a
// budget (epoch_budget): epoch_run_bytes of one element of each type of the
// plan.
template <EpochPlanList Plan>
[[nodiscard]] consteval std::size_t epoch_plan_bytes() noexcept {
    return detail::EpochPlanLayout<Plan>::bound_();
}

template <EpochBudgetTag Tag>
class EpochArena;

template <EpochBudgetTag Tag>
class EpochBacking;

// The brand of the bytes of the epochs of an EpochArena<Tag>.  The
// annotation epoch_brand marks it for the rule brand-escape.
template <core::ArenaMemberTag Tag>
struct[[= ::foundation::brand::epoch_brand{}]] EpochOf final {};

namespace detail {

template <class Brand>
struct epoch_tag_of {};

template <class Tag>
struct epoch_tag_of<EpochOf<Tag>> {
    using type = Tag;
};

}  // namespace detail

// An epoch brand: EpochOf<Tag> of a member tag.
template <class Brand>
concept EpochBrand = requires { typename detail::epoch_tag_of<Brand>::type; };

// The refusal of a run of an epoch (Memory above): the bytes of the run, and the
// bytes that the epoch gave out before it.  The run passes the budget of its tag, or
// the host refused its commit (Epoch::commit_refusal).  The refused run takes no
// byte, so the epoch is as it was before the spend.
struct EpochFull final {
    core::ByteCount spend = core::ByteCount{0};
    core::ByteCount spent = core::ByteCount{0};
};

// The run of an epoch of the brand, or the refusal of its spend.
template <class T, EpochBrand Brand>
using EpochSpend = core::Result<core::ArenaRun<T, Brand>, EpochFull>;

template <EpochBrand Brand>
class Epoch;

template <EpochPlanned T, EpochBrand Brand>
class EpochSlot;

namespace detail {

class EpochCore;

}  // namespace detail

// The door of the epoch arenas to the private doors of
// foundation/core/BumpArena.h: the lend of a Ref, the build key of an object,
// the run of an arena and the lease of write_array.  The invariant: only the
// core of an epoch arena and a slot of its plan call it, for bytes that its
// bump gave in an open epoch, with the epoch brand.  Epoch, EpochSlot,
// EpochArena and the core are its friends, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class EpochCoreDoor final : ::foundation::NoObject<EpochCoreDoor> {
    template <EpochBrand Brand>
    friend class Epoch;
    template <EpochPlanned T, EpochBrand Brand>
    friend class EpochSlot;
    template <EpochBudgetTag Tag>
    friend class EpochArena;
    friend class detail::EpochCore;

    // An object of the bytes of the arena, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, core::RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr core::Ref<T, Brand> lend_(T& object) noexcept {
        return core::ArenaRefDoor::lend_<Brand>(object);
    }

    // The build key of one T in an arena of the brand.
    template <class Brand, class T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr core::ArenaBuildKey<Brand, T> build_key_() noexcept {
        return core::ArenaRefDoor::build_key_<Brand, T>();
    }

    // The count elements that the bump built from first, as a run of the
    // brand.
    template <class T, class Brand>
    [[nodiscard]] static core::ArenaRun<T, Brand> built_run_(T* first, std::size_t count) noexcept {
        return core::ArenaArrayDoor::built_run_<T, Brand>(first, count);
    }

    // The lease of the count new elements from first, and the one compare at
    // its end: an element with no write, or a write past the last element,
    // ends the process.
    template <class T>
    [[nodiscard]] static core::ArenaWriteLease<T> lease_(T* first, std::size_t count) noexcept {
        return core::ArenaWriteLease<T>{first, count};
    }

    template <class T>
    static void close_lease_(core::ArenaWriteLease<T> const& lease, std::size_t count) noexcept {
        if (!lease.is_fully_written_()) [[unlikely]] {
            core::detail::refuse_written_arena_run_(count, lease.remaining_, lease.refused_);
        }
    }
};

namespace detail {

// The mint calls this function for a budget of zero bytes or of more than
// kMaxEpochBudgetBytes.  It has no definition, so the call is no constant
// expression, and the error of the compiler names the rule.
void epoch_budget_must_be_above_zero_and_at_most_one_tebibyte() noexcept;

// The mint calls this function for a plan budget of more bytes than the
// budget of the tag.  It has no definition, so the call is no constant
// expression, and the error of the compiler names the rule.
void epoch_plan_budget_must_fit_the_budget_of_the_tag() noexcept;

// The bytes of the budget of the tag, checked at compile time: above zero, at
// most kMaxEpochBudgetBytes, and at least the plan budget that the tag
// states.
template <EpochBudgetTag Tag>
[[nodiscard]] consteval std::size_t budget_bytes_of_() noexcept {
    std::size_t const bytes = Tag::epoch_budget().raw();
    if (bytes == 0 || bytes > kMaxEpochBudgetBytes) epoch_budget_must_be_above_zero_and_at_most_one_tebibyte();
    if constexpr (StatesEpochPlanBudget<Tag>) {
        if (Tag::epoch_plan_budget().raw() > bytes) epoch_plan_budget_must_fit_the_budget_of_the_tag();
    }
    return bytes;
}

// The most bytes of the plans of the epochs of the tag: the plan budget that
// the tag states, or else its budget.
template <EpochBudgetTag Tag>
[[nodiscard]] consteval std::size_t plan_budget_bytes_of_() noexcept {
    if constexpr (StatesEpochPlanBudget<Tag>) {
        return Tag::epoch_plan_budget().raw();
    } else {
        return budget_bytes_of_<Tag>();
    }
}

// with_epoch calls this function for a plan whose bytes pass the plan budget
// of the tag.  It has no definition, so the call is no constant expression,
// and the error of the compiler names the rule.
void epoch_plan_must_fit_the_plan_budget_of_the_tag() noexcept;

// The bytes of the block of the slots of the plan, checked at compile time:
// epoch_plan_bytes of the plan is at most the plan budget of the tag.  An
// empty plan reads no budget, so an epoch with no plan opens in a unit that
// cannot read the budget of its tag.
template <EpochBudgetTag Tag, EpochPlanList Plan>
[[nodiscard]] consteval std::size_t planned_bytes_of_() noexcept {
    if constexpr (epoch_plan_bytes<Plan>() == 0) {
        return 0;
    } else {
        if (epoch_plan_bytes<Plan>() > plan_budget_bytes_of_<Tag>()) epoch_plan_must_fit_the_plan_budget_of_the_tag();
        return EpochPlanLayout<Plan>::bytes;
    }
}

// The end of the process for a make of an empty slot: a slot that a make or a
// move left empty.
[[noreturn, gnu::cold]] void refuse_empty_epoch_slot_() noexcept;

// The end of the process for a host that refuses the commit of the slots of a plan.
[[noreturn, gnu::cold]] void refuse_planned_commit_(std::size_t bytes, core::Option<os::Errno> refusal) noexcept;

// The pages of an epoch arena: the reservation of its budget, and the committed first
// step.
struct EpochPages final {
    os::Reservation reservation;
    os::CommittedRange committed;
};

// The state of an epoch arena and its cold bodies (memory above): the
// reservation, its committed prefix, and the bump of the open epoch.  Only
// EpochArena and Epoch reach it.  The arena owns its reservation, and no door
// stores a pointer or a borrow that a caller gives.  The core of each tag is
// this one class, so each tag shares one copy of the cold code.
class EpochCore final {
public:
    // The bytes that can hold a frame when an epoch ends, until
    // set_retained_limit sets a different limit.
    static constexpr std::size_t default_retained_bytes_limit = std::size_t{64} << 20;

    EpochCore(EpochCore const&) = delete("an epoch arena owns its reservation alone: a copy would unmap it two times");
    EpochCore& operator=(EpochCore const&) = delete("an epoch arena owns its reservation alone: a copy would unmap it "
                                                    "two times");
    EpochCore(EpochCore&&) = delete("a Ref of an epoch names the bytes of its arena: build a new arena instead");
    EpochCore& operator=(EpochCore&&) = delete("a Ref of an epoch names the bytes of its arena: build a new arena "
                                               "instead");

    // The reservation unmaps its whole range, which resets its shadow in a
    // build with a sanitizer (the sanitizers of foundation/os/PageSource.h).
    ~EpochCore() = default;

private:
    template <EpochBudgetTag Tag>
    friend class ::foundation::alloc::EpochArena;
    template <EpochBrand Brand>
    friend class ::foundation::alloc::Epoch;

    EpochCore(os::Reservation&& reservation, os::CommittedRange committed) noexcept;
    explicit EpochCore(EpochPages&& pages) noexcept
        : EpochCore{static_cast<os::Reservation&&>(pages.reservation), pages.committed} {}

    // A reservation of budget bytes, with first_step bytes of it committed.
    // Complexity: two calls of the kernel.
    [[nodiscard]] static core::Result<EpochPages, os::Errno> try_map_(std::size_t budget,
                                                                      std::size_t first_step) noexcept;

    // The same pages.  A host that refuses them ends the process, as an allocation
    // that the host refuses does.
    [[nodiscard]] static EpochPages map_(std::size_t budget, std::size_t first_step) noexcept;

    // count copies of fill in new bytes, at the alignment of T, as a run of
    // the brand.  A count of zero gives the empty run and takes no bytes.  A
    // spend past the budget gives EpochFull and builds no element.
    // Complexity: O(count).
    template <class T, class Brand>
    [[nodiscard]] EpochSpend<T, Brand> fill_(std::size_t count, T const& fill) noexcept {
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(count);
        if (first == nullptr) [[unlikely]] {
            return core::err(full_(count, sizeof(T)));
        }
        core::detail::build_copies_(first, count, fill);
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, each the value that make gives for its
    // position, built in its place.  A count of zero calls make no time.  A
    // spend past the budget gives EpochFull and calls make no time.
    // Complexity: O(count) calls of make.
    template <class T, class Brand, class Make>
    [[nodiscard]] EpochSpend<T, Brand> build_run_(std::size_t count, Make& make) noexcept {
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(count);
        if (first == nullptr) [[unlikely]] {
            return core::err(full_(count, sizeof(T)));
        }
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(first + position))
                T(::foundation::linear::call_lent(make, core::RunStart{core::ElementCount{position}}));
        }
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, with no fill, that writer copies through a
    // lease.  A spend past the budget gives EpochFull and calls the writer no
    // time.  Complexity: the writes of the writer.
    template <class T, class Brand, class Writer>
    [[nodiscard]] EpochSpend<T, Brand> write_run_(std::size_t count, Writer& writer) noexcept {
        T* const first = count == 0 ? nullptr : run_storage_<T>(count);
        if (count != 0 && first == nullptr) [[unlikely]] {
            return core::err(full_(count, sizeof(T)));
        }
        core::ArenaWriteLease<T> lease = EpochCoreDoor::lease_<T>(first, count);
        ::foundation::linear::call_lent(writer, lease);
        EpochCoreDoor::close_lease_(lease, count);
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // The bytes of count elements of T, above zero, at the alignment of T, or
    // null for a spend past the budget.  A count past the largest count of a
    // View passes each budget too.
    template <class T>
    [[nodiscard, gnu::always_inline]] T* run_storage_(std::size_t count) noexcept {
        if (count > core::max_view_count(sizeof(T))) [[unlikely]] {
            commit_refusal_ = core::none;
            return nullptr;
        }
        std::size_t const bytes =
            core::checked_mul(count, sizeof(T)).expect("the bytes of an array below the largest View fit in size_t");
        return static_cast<T*>(static_cast<void*>(bump_(bytes, alignof(T))));
    }

    // The refusal of a spend of count elements of size bytes each.  The
    // product saturates, so a count past the largest View gives the largest
    // size_t.
    [[nodiscard]] EpochFull full_(std::size_t count, std::size_t size) const noexcept {
        return EpochFull{.spend = core::ByteCount{core::saturating_mul(count, size)},
                         .spent = core::ByteCount{offset_}};
    }

    // The bytes of the slots of a plan at the start of an epoch.  The plan
    // passes no budget (planned_bytes_of_), so only the host can refuse them.
    [[nodiscard]] std::uint8_t* bump_planned_(std::size_t bytes, std::size_t alignment) noexcept {
        std::uint8_t* const block = bump_(bytes, alignment);
        if (block == nullptr) [[unlikely]] {
            refuse_planned_commit_(bytes, commit_refusal_);
        }
        return block;
    }

    // The bump: bytes bytes at the alignment, from the committed prefix, or
    // null for a spend past the budget.  bytes is above zero and at most
    // __PTRDIFF_MAX__, the alignment is a power of two, and the offset is at
    // most the budget, so the sum does not wrap.  A spend past the committed
    // bytes takes the cold path.
    [[nodiscard, gnu::always_inline]] std::uint8_t* bump_(std::size_t bytes, std::size_t alignment) noexcept {
        std::uintptr_t const base = __builtin_bit_cast(std::uintptr_t, base_);
        std::uintptr_t const aligned_address = core::detail::arena_aligned_(base + offset_, alignment);
        std::size_t const aligned = aligned_address - base;
        if (aligned + bytes <= committed_) [[likely]] {
            std::uint8_t* const storage = base_ + aligned;
            offset_ = aligned + bytes;
            ::foundation::os::unpoison_bytes(storage, bytes);
            return storage;
        }
        return bump_slow_(aligned, bytes);
    }

    // The bytes from aligned to aligned + bytes: the cold path commits the
    // prefix of the reservation that holds them.  It gives null for a spend
    // past the budget, and for a commit that the host refuses.  It then changes
    // only commit_refusal_.
    [[nodiscard, gnu::cold, gnu::noinline]] std::uint8_t* bump_slow_(std::size_t aligned, std::size_t bytes) noexcept;

    // Each byte that the epoch gave out dies.  The touched pages past the
    // retained limit, and at the end of a row the ones that no epoch of it
    // touched, give back their frames.  The bump starts again at the first byte.
    void end_epoch_() noexcept;

    // Counts an epoch that touched so many bytes in its row.  The result bounds the bytes that
    // keep their frames: at the end of a row, the most bytes that an epoch of the row touched
    // and at least kEpochRowFloor, and else the whole reservation.
    [[nodiscard]] std::size_t count_epoch_(std::size_t touched) noexcept;

    // The bytes that can hold a frame: each page that an epoch touched, up to
    // the retained limit after the epoch ends.
    [[nodiscard]] std::size_t retained_bytes_() const noexcept;

    // The hot fields, read on each bump, share one cache line.
    std::uint8_t* base_ = nullptr;
    std::size_t offset_ = 0;
    std::size_t committed_ = 0;

    // The cold fields, read on the cold path, by the end of an epoch and by
    // the queries.
    std::size_t reserved_ = 0;
    std::size_t page_ = 0;
    std::size_t resident_ = 0;
    std::size_t retained_limit_ = default_retained_bytes_limit;
    std::uint64_t refused_decommits_ = 0;
    // The most bytes that an epoch of the open row touched, and the count of its epochs.
    std::size_t row_most_ = 0;
    std::uint64_t row_epochs_ = 0;
    // The error of the host at the last refused run of the open epoch, or none
    // (Epoch::commit_refusal).
    core::Option<os::Errno> commit_refusal_{};
    os::Reservation reservation_;
    os::CommittedRange committed_range_;
};

}  // namespace detail

// The slot of one object of a plan in an epoch (Plans above): the bytes of a
// T that with_epoch took before the body ran.  It moves and does not copy,
// and a move leaves the source empty.  make builds the one object of the
// slot: it takes the slot as an rvalue and leaves it empty, and a make of an
// empty slot ends the process.  The slot names the epoch brand, so the gates
// of the body refuse it in a result and in a capture that can keep it, as
// they refuse a Ref of the epoch.  Only with_epoch builds a slot.
template <EpochPlanned T, EpochBrand Brand>
class [[nodiscard]] EpochSlot final {
public:
    using brand_type = Brand;

    EpochSlot(EpochSlot const&) = delete("a slot builds one object: a copy would build a second object in its bytes");
    EpochSlot& operator=(EpochSlot const&) = delete("a slot builds one object: a copy would build a second object in "
                                                    "its bytes");
    [[nodiscard]] EpochSlot(EpochSlot&& other) noexcept : place_{other.place_} { other.place_ = nullptr; }
    EpochSlot& operator=(EpochSlot&&) = delete("a slot names the bytes of one object of its epoch: build the object "
                                               "of each slot, and let the slot end");
    ~EpochSlot() = default;

    // The one object of the slot, that the arguments build in the bytes of
    // the slot, as a Ref of the epoch brand.  A T that takes the build key of
    // the tag gets it before the arguments (ArenaMakes of
    // foundation/core/BumpArena.h).  The slot is empty after the make.
    template <class Marker, class... Args>
        requires core::ArenaMakes<T, Brand, Marker, Args...> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] core::Ref<T, Brand> make(this EpochSlot&& self, Marker /*allocation*/, Args&&... args) noexcept {
        void* const place = self.take_();
        if constexpr (std::is_nothrow_constructible_v<T, Args&&...>) {
            return EpochCoreDoor::lend_<Brand>(*::new(place) T(static_cast<Args&&>(args)...));
        } else {
            return EpochCoreDoor::lend_<Brand>(
                *::new(place) T(EpochCoreDoor::build_key_<Brand, T>(), static_cast<Args&&>(args)...));
        }
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class Marker, class... Args>
        requires core::ArenaMakes<T, Brand, Marker, Args...> && (!core::ArenaKeeps<T, Brand>)
    void make(this EpochSlot&& self, Marker, Args&&...) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A T that holds a linear value binds to this overload, so the refusal
    // gives its reason (CanMakeInArena).
    template <class Marker, class... Args>
        requires core::MakesLinearInArena<T, Marker, Args...>
    void make(this EpochSlot&& self, Marker, Args&&...) = delete(
        "an arena ends no object, so a linear value that make builds in it ends with no consume: keep the linear "
        "value with its consumer, or in an owner whose end consumes it");

    template <class Marker, class... Args>
    void make(this EpochSlot& self, Marker, Args&&...) = delete(
        "a slot builds one object: give the slot to make as an rvalue, through std::move, so that its name is spent");

private:
    template <EpochBudgetTag Tag>
    friend class EpochArena;

    explicit EpochSlot(std::uint8_t* place) noexcept : place_{place} {}

    // The bytes of the slot, which leaves the slot empty.  An empty slot ends
    // the process.
    [[nodiscard]] void* take_() noexcept {
        if (place_ == nullptr) [[unlikely]] {
            detail::refuse_empty_epoch_slot_();
        }
        std::uint8_t* const place = place_;
        place_ = nullptr;
        return place;
    }

    // The first byte of the slot, at the alignment of T, with no object of T
    // in it until the make.  The field points to bytes, so it names no type
    // of the plan, holds no brand that its T states, and erases no object for
    // the gates of foundation/core/TypeParts.h.
    std::uint8_t* place_ = nullptr;
};

// The epoch of an EpochArena: the one door of array, build_array and
// write_array of the arena while the body of with_epoch runs.  An object of
// the epoch comes from a slot of its plan (EpochSlot).  The epoch cannot copy
// or move, and only with_epoch builds it, in its own frame.  Each door runs
// ArenaKeeps, and no door writes a member of the epoch, so the epoch states
// keeps_own_borrows{} (foundation/core/TypeParts.h).  Each door takes the
// epoch by a parameter that CRUCIBLE_LIFETIMEBOUND marks, so the rule
// view-escape refuses a return of a run of the epoch, and a temporary epoch
// binds to the deleted twin of the door.  The check file pins the list of
// its doors.
template <EpochBrand Brand>
class[[= ::foundation::brand::branded_arena{}]][[= core::keeps_own_borrows{}]] Epoch final {
public:
    using brand_type = Brand;

    Epoch(Epoch const&) = delete("an epoch lives in the frame of with_epoch, and the body takes it by reference");
    Epoch& operator=(Epoch const&) = delete("an epoch names one epoch of one arena");
    Epoch(Epoch&&) = delete("an epoch lives in the frame of with_epoch, and the body takes it by reference");
    Epoch& operator=(Epoch&&) = delete("an epoch names one epoch of one arena");
    ~Epoch() = default;

    // The error of the host that refused the commit of the last refused run, or none
    // when that run passed the budget of the tag, and in an epoch with no refused run.
    [[nodiscard]] core::Option<os::Errno> commit_refusal() const noexcept { return core_->commit_refusal_; }

    // count copies of fill in new bytes of the epoch, at the alignment of T,
    // as a run of the epoch brand, or EpochFull for a run past the budget of
    // the tag.  A count of zero gives the empty run and takes no bytes.
    // Complexity: O(count).
    template <class T, class Marker>
        requires core::CanFillArenaArray<T, Marker> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] EpochSpend<T, Brand> array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
                                             std::size_t count, T const& fill) noexcept {
        return self.core_->template fill_<T, Brand>(count, fill);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker>
        requires core::CanFillArenaArray<T, Marker> && (!core::ArenaKeeps<T, Brand>)
    void array(this Epoch& self, Marker, std::size_t, T const&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    template <class T, class Marker>
    void array(this Epoch&& self, Marker, std::size_t, T const&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count elements in new bytes of the epoch, at the alignment of T, as a
    // run of the epoch brand.  make gives the element of each position as a
    // value of T, from the first position to the last, and the value builds
    // the element in its place.  A count of zero gives the empty run and
    // calls make no time.  A run past the budget of the tag gives EpochFull
    // and calls make no time.  Complexity: O(count) calls of make.
    template <class T, class Marker, class Make>
        requires core::CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
              && core::ArenaKeeps<T, Brand>
    [[nodiscard]] EpochSpend<T, Brand> build_array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
                                                   core::ElementCount count, Make&& make) noexcept {
        ::foundation::linear::lend_kept(make);
        return self.core_->template build_run_<T, Brand>(count.raw(), make);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class Make>
        requires core::CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
                  && (!core::ArenaKeeps<T, Brand>)
    void build_array(this Epoch& self, Marker, core::ElementCount, Make&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A make that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.  The overload tests no call, as the twin
    // of call_lent does: CanBuildArenaArray refuses a linear make.
    template <class T, class Marker, class Make>
        requires(!::foundation::linear::HoldsNoLinearValue<Make>)
    void build_array(this Epoch& self, Marker, core::ElementCount, Make&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class T, class Marker, class Make>
    void build_array(this Epoch&& self, Marker, core::ElementCount, Make&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count elements in new bytes of the epoch, at the alignment of T, as a
    // run of the epoch brand, that writer copies through an ArenaWriteLease,
    // in order.  A writer that leaves an element with no write, or that gives
    // an element past the last one, ends the process when it returns.  A run
    // past the budget of the tag gives EpochFull and calls the writer no
    // time.  Complexity: the writes of the writer.
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker>
              && ::foundation::linear::LentNothrowCall<Writer&, core::ArenaWriteLease<T>&>
              && ::foundation::linear::HoldsNoLinearValue<Writer> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] EpochSpend<T, Brand> write_array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
                                                   core::ElementCount count, Writer&& writer) noexcept {
        ::foundation::linear::lend_kept(writer);
        return self.core_->template write_run_<T, Brand>(count.raw(), writer);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker>
                  && ::foundation::linear::LentNothrowCall<Writer&, core::ArenaWriteLease<T>&>
                  && (!core::ArenaKeeps<T, Brand>)
    void write_array(this Epoch& self, Marker, core::ElementCount, Writer&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A writer that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.  The overload tests no call, as the twin
    // of call_lent does.
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker> && (!::foundation::linear::HoldsNoLinearValue<Writer>)
    void write_array(this Epoch& self, Marker, core::ElementCount, Writer&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class T, class Marker, class Writer>
    void write_array(this Epoch&& self, Marker, core::ElementCount,
                     Writer&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

private:
    template <EpochBudgetTag Tag>
    friend class EpochArena;

    explicit Epoch(detail::EpochCore& arena_core) noexcept : core_{EpochCoreDoor::lend_<Brand>(arena_core)} {}

    core::Ref<detail::EpochCore, Brand> core_;
};

// The result of the body of an epoch: void, or a value that borrows only from calls,
// names no epoch brand of the tag and states none.
template <class Given, class Tag>
concept EpochResult =
    std::is_void_v<Given>
    || (core::BorrowsOnlyFromCalls<Given> && !core::detail::names_brand(^^Given, ^^EpochOf<Tag>)
        && !core::detail::states_brand_(std::meta::dealias(^^std::remove_cvref_t<Given>), ^^EpochOf<Tag>));

// The captures of the body of an epoch of the tag: no capture reaches a place
// that is not const of a type that can hold the epoch brand, and no capture
// reaches the arena in a place that is not const.  The gate is
// HoldsNoWriterOf of foundation/core/TypeWalk.h, with the arena as the holder
// and the epoch brand as the brand.  The body itself is a place, so a body
// that holds a Ref of the epoch by value is refused too.  One walk asks the
// two targets, and the unit keeps the answer of each capture type.
template <class Body, class Tag>
concept EpochCaptures = core::HoldsNoWriterOf<std::remove_cvref_t<Body>, EpochArena<Tag>, EpochOf<Tag>>;

namespace detail {

// The arguments of the body of an epoch of a plan: the Epoch by reference,
// then one EpochSlot of each type of the plan as an rvalue.
template <class Plan, class Brand>
struct EpochBodyCall;

template <class... Planned, class Brand>
struct EpochBodyCall<EpochPlan<Planned...>, Brand> final
    : ::foundation::NoObject<EpochBodyCall<EpochPlan<Planned...>, Brand>> {
    template <class Body>
    static constexpr bool is_lent_call =
        ::foundation::linear::LentCall<Body, Epoch<Brand>&, EpochSlot<Planned, Brand>...>;

    template <class Body>
    static constexpr bool is_lent_nothrow_call =
        ::foundation::linear::LentNothrowCall<Body, Epoch<Brand>&, EpochSlot<Planned, Brand>...>;

    template <class Body>
    using result = ::foundation::linear::lent_result_t<Body, Epoch<Brand>&, EpochSlot<Planned, Brand>...>;
};

}  // namespace detail

// The result of the body of an epoch of the tag and the plan.
template <class Body, class Tag, class Plan = EpochPlan<>>
using EpochBodyResult = typename detail::EpochBodyCall<Plan, EpochOf<Tag>>::template result<Body&&>;

// A body that the epoch of the tag and the plan can call as a lent call
// (LentCall of foundation/Linear.h), with no test of a throw.  So the body
// holds no linear value by value.
template <class Body, class Tag, class Plan = EpochPlan<>>
concept EpochInvocable = detail::EpochBodyCall<Plan, EpochOf<Tag>>::template is_lent_call<Body&&>;

// The call of the body of an epoch of the tag and the plan: a call with the
// Epoch by reference and a slot of each type of the plan, with no throw, of
// a callable that holds no linear value by value.
template <class Body, class Tag, class Plan = EpochPlan<>>
concept EpochCall = detail::EpochBodyCall<Plan, EpochOf<Tag>>::template is_lent_nothrow_call<Body&&>
                 && ::foundation::linear::HoldsNoLinearValue<Body>;

// The body of an epoch of the tag and the plan.  It stores no borrow of the
// bytes of the epoch outside the epoch (StoresNoEpochBorrowOutside of
// foundation/core/CaptureStore.h), so a View of a run of the epoch that a
// captured place keeps is a refusal.
template <class Body, class Tag, class Plan = EpochPlan<>>
concept EpochBody = EpochCall<Body, Tag, Plan> && EpochCaptures<Body, Tag>
                 && EpochResult<EpochBodyResult<Body, Tag, Plan>, Tag> && core::StoresNoEpochBorrowOutside<Body>;

namespace detail {

// The one builder of an epoch arena: mint_epoch_arena calls it.  The arena is
// a prvalue, so the caller builds it in place by guaranteed elision.
struct EpochArenaDoor final : ::foundation::NoObject<EpochArenaDoor> {
    template <EpochBudgetTag Tag>
    [[nodiscard]] static EpochArena<Tag> open(core::ArenaBlockSize first_step) noexcept {
        return EpochArena<Tag>{first_step};
    }
    template <EpochBudgetTag Tag>
    [[nodiscard]] static EpochArena<Tag> open(EpochBacking<Tag>&& backing) noexcept {
        return EpochArena<Tag>{static_cast<detail::EpochPages&&>(backing.pages_)};
    }
    template <EpochBudgetTag Tag>
    [[nodiscard]] static core::Result<EpochBacking<Tag>, os::Errno> try_back(core::ArenaBlockSize first_step) noexcept {
        CRUCIBLE_TRY(pages, EpochArena<Tag>::try_map_(first_step));
        return EpochBacking<Tag>{static_cast<decltype(pages)&&>(pages)};
    }
};

}  // namespace detail

// The memory of an epoch arena of the tag that no arena holds yet: the reservation of
// the budget, and its committed first step.  Only try_back_epoch_arena makes one.  Its
// end gives the memory back.  It states owns_its_storage{} of foundation/core/Owner.h,
// because no door of it stores a pointer that a caller gives.
template <EpochBudgetTag Tag>
class [[nodiscard]][[= core::owns_its_storage{}]] EpochBacking final {
public:
    EpochBacking(EpochBacking&&) noexcept = default;
    EpochBacking(EpochBacking const&) = delete("the memory of an arena has one owner: a copy would unmap it two times");
    EpochBacking& operator=(EpochBacking const&) = delete("the memory of an arena has one owner");
    EpochBacking& operator=(EpochBacking&&) = delete("the memory of an arena goes into one arena, and into no other "
                                                     "object");
    ~EpochBacking() = default;

    // The bytes of the reservation: the budget, rounded up to whole pages, or zero after
    // a move.
    [[nodiscard]] core::ByteCount reserved_bytes() const noexcept { return pages_.reservation.size(); }

private:
    friend struct detail::EpochArenaDoor;

    explicit EpochBacking(detail::EpochPages&& pages) noexcept : pages_{static_cast<detail::EpochPages&&>(pages)} {}

    detail::EpochPages pages_;
};

// An arena of a member tag with a budget whose bytes live in epochs (memory
// above).  It cannot copy or move.  Only the door builds it.
template <EpochBudgetTag Tag>
class[[= core::owns_its_storage{}]][[= ::foundation::brand::branded_arena{}]] EpochArena final {
public:
    using brand_type = Tag;

    // The bytes that can hold a frame when an epoch ends, until
    // set_retained_limit sets a different limit.
    static constexpr std::size_t default_retained_bytes_limit = detail::EpochCore::default_retained_bytes_limit;

    // The facts of the arena as a part that holds bytes (foundation/alloc/PlaceFacts.h).  A place is a
    // byte of the budget of the tag, and the end of an epoch ends each byte that it gave out.  A run past
    // the budget takes no byte, and its caller gets EpochFull.
    using value_type = std::uint8_t;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{
            .places = core::ElementCount{detail::budget_bytes_of_<Tag>()},
            .order = EndOrder::together,
            .when_full = FullAnswer::refuses,
        };
    }
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    // The pages of the reservation (foundation/alloc/Demand.h).
    [[nodiscard]] static consteval MemoryBound most_memory() noexcept {
        return MemoryBound{.own_pages = whole_pages(core::ByteCount{detail::budget_bytes_of_<Tag>()})};
    }

    EpochArena(EpochArena const&) = delete("an EpochArena owns its reservation alone: a copy would unmap it two "
                                           "times");
    EpochArena& operator=(EpochArena const&) = delete("an EpochArena owns its reservation alone: a copy would unmap "
                                                      "it two times");
    EpochArena(EpochArena&&) = delete("an epoch names its arena: build a new arena instead");
    EpochArena& operator=(EpochArena&&) = delete("an epoch names its arena: build a new arena instead");
    ~EpochArena() = default;

    // Calls body with the Epoch of a new epoch and one slot of each type of the
    // plan, and gives its result.  The slots take the first bytes of the epoch
    // (Plans above), and a plan whose bytes pass the budget of the tag does
    // not compile.  After the body, each byte that the epoch gave out dies.
    // The arena holds no byte here, because only an epoch gives bytes and each
    // epoch ends them.  No second epoch of the arena is open, because the gate
    // refuses a body that reaches the arena and the rule brand-escape refuses
    // a static that reaches it.  So the door checks neither at run time.
    template <class Plan = EpochPlan<>, class Body>
        requires EpochPlanList<Plan> && EpochBody<Body, Tag, Plan>
    EpochBodyResult<Body, Tag, Plan> with_epoch(Body&& body) & noexcept {
        using PlanLayout = detail::EpochPlanLayout<Plan>;
        constexpr std::size_t planned = detail::planned_bytes_of_<Tag, Plan>();
        Epoch<EpochOf<Tag>> epoch{core_};
        std::uint8_t* block = nullptr;
        if constexpr (planned != 0) {
            block = core_.bump_planned_(planned, PlanLayout::alignment);
        }
        if constexpr (std::is_void_v<EpochBodyResult<Body, Tag, Plan>>) {
            call_planned_<Plan>(epoch, block, static_cast<Body&&>(body), typename PlanLayout::indices{});
            core_.end_epoch_();
        } else {
            EpochBodyResult<Body, Tag, Plan> result =
                call_planned_<Plan>(epoch, block, static_cast<Body&&>(body), typename PlanLayout::indices{});
            core_.end_epoch_();
            return result;
        }
    }

    // A body whose result is no EpochResult binds to this overload, so the refusal
    // gives its reason.
    template <class Plan = EpochPlan<>, class Body>
        requires EpochPlanList<Plan> && EpochCall<Body, Tag, Plan>
                  && (!EpochResult<EpochBodyResult<Body, Tag, Plan>, Tag>)
    void with_epoch(Body&&) & = delete(
        "the result of an epoch holds no borrow and names no epoch brand, because the end of the epoch ends each "
        "byte that the epoch gave out: write a value that owns its storage to a variable that the body captures, "
        "or " CRUCIBLE_RESULT_ADVICE);

    // A body whose captures can keep a value of the epoch or reach the arena
    // binds to this overload, so the refusal gives its reason.
    template <class Plan = EpochPlan<>, class Body>
        requires EpochPlanList<Plan> && EpochCall<Body, Tag, Plan> && EpochResult<EpochBodyResult<Body, Tag, Plan>, Tag>
                  && (!EpochCaptures<Body, Tag>)
    void with_epoch(Body&&) & =
        delete("the body of an epoch captures a writer of a type that can hold the epoch brand, or reaches the arena "
               "through a path that is not const: capture each value that the body needs, by value or by a const "
               "reference, and not the owner of the arena");

    // A body that can store a borrow of the bytes of the epoch in a place that
    // it captures binds to this overload, so the refusal gives its reason.
    template <class Plan = EpochPlan<>, class Body>
        requires EpochPlanList<Plan> && EpochCall<Body, Tag, Plan> && EpochResult<EpochBodyResult<Body, Tag, Plan>, Tag>
                  && EpochCaptures<Body, Tag> && (!core::StoresNoEpochBorrowOutside<Body>)
    void with_epoch(Body&&) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A body that holds a linear value by value binds to this overload, so
    // the refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
    // The twin tests no call, as the twin of call_lent does: EpochCall refuses
    // a linear body.
    template <class Plan = EpochPlan<>, class Body>
        requires EpochPlanList<Plan> && core::LinearBody<Body>
    void with_epoch(Body&&) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Plan = EpochPlan<>, class Body>
    void with_epoch(Body&&) && = delete("a temporary arena unmaps its reservation at the end of the statement");

    // The bytes that can hold a frame: each page that an epoch touched, up to
    // the retained limit after the epoch ends.
    [[nodiscard]] std::size_t retained_bytes() const noexcept { return core_.retained_bytes_(); }

    // The bytes of the reservation that have read and write access.  They
    // only grow.
    [[nodiscard]] std::size_t committed_bytes() const noexcept { return core_.committed_; }

    // The bytes of the reservation: the budget of the tag, rounded up to whole
    // pages.  An epoch gives out at most these bytes.
    [[nodiscard]] std::size_t reserved_bytes() const noexcept { return core_.reserved_; }

    // The count of the ends of epochs whose decommit the kernel refused.  The
    // frames of such an epoch stay, and the arena is as before otherwise.
    [[nodiscard]] std::uint64_t refused_decommits() const noexcept { return core_.refused_decommits_; }

    // The bytes that can hold a frame when an epoch ends.  The end of each
    // later epoch reads the limit, rounded up to whole pages.  A limit of zero
    // gives back the frame of each touched page.
    void set_retained_limit(core::Quantity<core::unit::Byte, std::size_t> limit) & noexcept {
        core_.retained_limit_ = limit.raw();
    }

    [[nodiscard]] core::Quantity<core::unit::Byte, std::size_t> retained_limit() const noexcept {
        return core::Quantity<core::unit::Byte, std::size_t>{core_.retained_limit_};
    }

private:
    friend struct detail::EpochArenaDoor;

    // The arena of the budget of the tag, with first_step bytes committed.
    // The budget is a constant, so a budget out of range does not compile.
    explicit EpochArena(core::ArenaBlockSize first_step) noexcept
        : EpochArena{detail::EpochCore::map_(detail::budget_bytes_of_<Tag>(), first_step.bytes().raw())} {}
    explicit EpochArena(detail::EpochPages&& pages) noexcept : core_{static_cast<detail::EpochPages&&>(pages)} {}

    [[nodiscard]] static core::Result<detail::EpochPages, os::Errno>
    try_map_(core::ArenaBlockSize first_step) noexcept {
        return detail::EpochCore::try_map_(detail::budget_bytes_of_<Tag>(), first_step.bytes().raw());
    }

    // Calls body with the epoch and the slot of each type of the plan, at its
    // constant offset in block.  Each slot is a constant place, so the order
    // of the builds of the slots changes no byte.
    template <class Plan, class Body, std::size_t... Index>
    [[gnu::always_inline]] static decltype(auto) call_planned_(Epoch<EpochOf<Tag>>& epoch,
                                                               [[maybe_unused]] std::uint8_t* block, Body&& body,
                                                               detail::EpochPlanIndices<Index...> /*slots*/) noexcept {
        using PlanLayout = detail::EpochPlanLayout<Plan>;
        return ::foundation::linear::call_lent(
            static_cast<Body&&>(body), epoch,
            EpochSlot<typename detail::EpochPlanned_<Plan, Index>::type, EpochOf<Tag>>{
                block + PlanLayout::offset_(Index)}...);
    }

    detail::EpochCore core_;
};

// The epoch arena of a member tag with a budget, built in place by guaranteed
// elision.  first_step is the bytes that the mint commits, and the first step
// of the doubling of the committed bytes.
template <class Tag, class... Refused>
    requires EpochBudgetTag<Tag> && (sizeof...(Refused) == 0)
[[nodiscard]] EpochArena<Tag> mint_epoch_arena(core::ArenaBlockSize first_step) noexcept {
    return detail::EpochArenaDoor::open<Tag>(first_step);
}

// The memory of an arena of the tag, with first_step bytes committed, or the refusal of
// the host (Memory above).  The caller goes on after a refusal, and it mints the arena
// of the memory.  Complexity: two calls of the kernel.
template <class Tag, class... Refused>
    requires EpochBudgetTag<Tag> && (sizeof...(Refused) == 0)
[[nodiscard]] core::Result<EpochBacking<Tag>, os::Errno>
try_back_epoch_arena(core::ArenaBlockSize first_step) noexcept {
    return detail::EpochArenaDoor::try_back<Tag>(first_step);
}

// The arena of memory that try_back_epoch_arena gave for the tag.  The memory of another
// tag does not compile, and memory that a move emptied ends the process.
template <class Tag, class... Refused>
    requires EpochBudgetTag<Tag> && (sizeof...(Refused) == 0)
[[nodiscard]] EpochArena<Tag> mint_epoch_arena(EpochBacking<Tag>&& backing) noexcept {
    CRUCIBLE_PRE_MSG(backing.reserved_bytes() != core::ByteCount{0},
                     "an epoch arena takes memory that an EpochBacking holds, and a move emptied this one");
    return detail::EpochArenaDoor::open<Tag>(static_cast<EpochBacking<Tag>&&>(backing));
}

}  // namespace foundation::alloc
