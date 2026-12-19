#pragma once

// The epoch arenas of the Ref family: one reservation of address space of the
// budget of a member tag, whose bytes live in epochs.
//
//   Tag::epoch_budget()                the budget of a member tag: a static
//                                      consteval function with no throw that
//                                      gives a ByteCount above zero and at
//                                      most kMaxEpochBudgetBytes
//   epoch_run_bytes<T>(count)          the most bytes that an array of count
//                                      elements of T takes of an epoch, for
//                                      the sum of a budget
//   mint_epoch_arena<Tag>(first_step)  an EpochArena<Tag> of a member tag with
//                                      a budget.  It reserves the budget and
//                                      commits the first step
//   arena.with_epoch(body)             calls body with the Epoch of a new
//                                      epoch, and then ends each byte that the
//                                      epoch gave out
//   epoch.make<T>(alloc, args...), epoch.array(alloc, count, fill),
//   epoch.build_array<T>(alloc, count, make),
//   epoch.write_array<T>(alloc, count, writer)
//                                      the doors of a BumpArena of
//                                      foundation/core/BumpArena.h, with the
//                                      brand EpochOf<Tag>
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
//   limit makes no call at its end.  The limit is default_retained_bytes_limit
//   until set_retained_limit sets a different one.  A decommit that the
//   kernel refuses leaves the frames, and refused_decommits() counts it.
//
//   A spend past the budget ends the process, with the bytes of the spend,
//   the bytes that the epoch gave out and the budget in its report.  The
//   budget of a tag bounds each epoch of its arenas, so an owner states the
//   bound of its work in the type of its tag.
//
// An EpochArena<Tag> has no make, no array and no build_array.  It gives them
// only in with_epoch(body), through the Epoch<EpochOf<Tag>> that the body
// takes by reference.  So the arena holds no byte when an epoch opens, and
// the epoch covers each byte that the arena gives out during the body.  After
// the body, each of those bytes dies.  The brand EpochOf<Tag> is the same for
// each epoch of the tag, so a callee in a source file takes
// Epoch<EpochOf<Tag>>& with a concrete type.
//
// The door refuses at compile time:
//   - a result of the body that holds a borrow or names the epoch brand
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

// A member tag whose epochs have a budget: the tag states epoch_budget(), a
// static consteval function with no throw that gives a ByteCount.  The mint
// of an arena of the tag reads it at compile time, and refuses a budget of
// zero bytes or of more than kMaxEpochBudgetBytes.
template <class Tag>
concept EpochBudgetTag = core::ArenaMemberTag<Tag> && requires {
    { Tag::epoch_budget() } noexcept -> std::same_as<core::ByteCount>;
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

template <EpochBudgetTag Tag>
class EpochArena;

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

template <EpochBrand Brand>
class Epoch;

namespace detail {

class EpochCore;

}  // namespace detail

// The door of the epoch arenas to the private doors of
// foundation/core/BumpArena.h: the lend of a Ref, the build key of an object,
// the run of an arena and the lease of write_array.  The invariant: only the
// core of an epoch arena calls it, for bytes that its bump gave in an open
// epoch, with the epoch brand.  Epoch, EpochArena and the core are its
// friends, and a home owner row of utils/rule-table.txt keeps this definition
// in this header.
class EpochCoreDoor final : ::foundation::NoObject<EpochCoreDoor> {
    template <EpochBrand Brand>
    friend class Epoch;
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

// The bytes of the budget of the tag, checked at compile time.
template <EpochBudgetTag Tag>
[[nodiscard]] consteval std::size_t budget_bytes_of_() noexcept {
    std::size_t const bytes = Tag::epoch_budget().raw();
    if (bytes == 0 || bytes > kMaxEpochBudgetBytes) epoch_budget_must_be_above_zero_and_at_most_one_tebibyte();
    return bytes;
}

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

    // The core of a reservation of budget bytes, with first_step bytes of it
    // committed.  A host that refuses the reservation or the commit ends the
    // process, as an allocation that the host refuses does.  Complexity: two
    // calls of the kernel.
    [[nodiscard]] static EpochCore open_(std::size_t budget, std::size_t first_step) noexcept;

    // One T that the arguments build in new bytes, at the alignment of T, as a
    // Ref of the brand.  A T that takes the build key of the tag gets it before
    // the arguments (ArenaMakes of foundation/core/BumpArena.h).
    template <class Brand, class T, class... Args>
    [[nodiscard, gnu::always_inline]] core::Ref<T, Brand> make_(Args&&... args) noexcept {
        if constexpr (std::is_nothrow_constructible_v<T, Args&&...>) {
            return EpochCoreDoor::lend_<Brand>(*::new(bump_(sizeof(T), alignof(T))) T(static_cast<Args&&>(args)...));
        } else {
            return EpochCoreDoor::lend_<Brand>(*::new(bump_(sizeof(T), alignof(T))) T(
                EpochCoreDoor::build_key_<Brand, T>(), static_cast<Args&&>(args)...));
        }
    }

    // count copies of fill in new bytes, at the alignment of T, as a run of
    // the brand.  A count of zero gives the empty run and takes no bytes.
    // Complexity: O(count).
    template <class T, class Brand>
    [[nodiscard]] core::ArenaRun<T, Brand> fill_(std::size_t count, T const& fill) noexcept {
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(count);
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(first + position)) T(fill);
        }
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, each the value that make gives for its
    // position, built in its place.  A count of zero calls make no time.
    // Complexity: O(count) calls of make.
    template <class T, class Brand, class Make>
    [[nodiscard]] core::ArenaRun<T, Brand> build_run_(std::size_t count, Make& make) noexcept {
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(count);
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(first + position))
                T(::foundation::linear::call_lent(make, core::RunStart{core::ElementCount{position}}));
        }
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, with no fill, that writer copies through a
    // lease.  Complexity: the writes of the writer.
    template <class T, class Brand, class Writer>
    [[nodiscard]] core::ArenaRun<T, Brand> write_run_(std::size_t count, Writer& writer) noexcept {
        T* const first = count == 0 ? nullptr : run_storage_<T>(count);
        core::ArenaWriteLease<T> lease = EpochCoreDoor::lease_<T>(first, count);
        ::foundation::linear::call_lent(writer, lease);
        EpochCoreDoor::close_lease_(lease, count);
        if (count == 0) {
            return core::ArenaRun<T, Brand>{};
        }
        return EpochCoreDoor::built_run_<T, Brand>(first, count);
    }

    // The bytes of count elements of T, above zero, at the alignment of T.  A
    // count past the largest count of a View ends the process.
    template <class T>
    [[nodiscard, gnu::always_inline]] T* run_storage_(std::size_t count) noexcept {
        if (count > core::max_view_count(sizeof(T))) [[unlikely]] {
            core::detail::refuse_arena_array_(count, sizeof(T));
        }
        std::size_t const bytes =
            core::checked_mul(count, sizeof(T)).expect("the bytes of an array below the largest View fit in size_t");
        return static_cast<T*>(static_cast<void*>(bump_(bytes, alignof(T))));
    }

    // The bump: bytes bytes at the alignment, from the committed prefix.
    // bytes is above zero and at most __PTRDIFF_MAX__, the alignment is a
    // power of two, and the offset is at most the budget, so the sum does not
    // wrap.  A spend past the committed bytes takes the cold path.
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
    // prefix of the reservation that holds them, or ends the process for a
    // spend past the budget.
    [[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] std::uint8_t* bump_slow_(std::size_t aligned,
                                                                                           std::size_t bytes) noexcept;

    // Each byte that the epoch gave out dies.  The touched pages past the
    // retained limit give back their frames, and the bump starts again at
    // the first byte.
    void end_epoch_() noexcept;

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
    os::Reservation reservation_;
    os::CommittedRange committed_range_;
};

}  // namespace detail

// The epoch of an EpochArena: the one door of make, array, build_array and
// write_array of the arena while the body of with_epoch runs.  It cannot copy
// or move, and only with_epoch builds it, in its own frame.  Each door runs
// ArenaKeeps, and no door writes a member of the epoch, so the epoch states
// keeps_own_borrows{} (foundation/core/TypeParts.h).  Each door takes the
// epoch by a parameter that CRUCIBLE_LIFETIMEBOUND marks, so the rule
// view-escape refuses a return of a Ref or a run of the epoch, and a
// temporary epoch binds to the deleted twin of the door.  The check file pins
// the list of its doors.
template <EpochBrand Brand>
class[[= ::foundation::brand::branded_arena{}]][[= core::keeps_own_borrows{}]] Epoch final {
public:
    using brand_type = Brand;

    Epoch(Epoch const&) = delete("an epoch lives in the frame of with_epoch, and the body takes it by reference");
    Epoch& operator=(Epoch const&) = delete("an epoch names one epoch of one arena");
    Epoch(Epoch&&) = delete("an epoch lives in the frame of with_epoch, and the body takes it by reference");
    Epoch& operator=(Epoch&&) = delete("an epoch names one epoch of one arena");
    ~Epoch() = default;

    // One T that the arguments build in new bytes of the epoch, at the
    // alignment of T, as a Ref of the epoch brand.
    template <class T, class Marker, class... Args>
        requires core::ArenaMakes<T, Brand, Marker, Args...> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] core::Ref<T, Brand> make(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
                                           Args&&... args) noexcept {
        return self.core_->template make_<Brand, T>(static_cast<Args&&>(args)...);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class... Args>
        requires core::ArenaMakes<T, Brand, Marker, Args...> && (!core::ArenaKeeps<T, Brand>)
    void make(this Epoch& self, Marker, Args&&...) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A T that holds a linear value binds to this overload, so the refusal
    // gives its reason (CanMakeInArena).
    template <class T, class Marker, class... Args>
        requires core::MakesLinearInArena<T, Marker, Args...>
    void make(this Epoch& self, Marker, Args&&...) = delete(
        "an arena ends no object, so a linear value that make builds in it ends with no consume: keep the linear "
        "value with its consumer, or in an owner whose end consumes it");

    template <class T, class... Rest>
    void make(this Epoch&& self, Rest&&...) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count copies of fill in new bytes of the epoch, at the alignment of T,
    // as a run of the epoch brand.  A count of zero gives the empty run and
    // takes no bytes.  A count past the largest count of a View ends the
    // process.  Complexity: O(count).
    template <class T, class Marker>
        requires core::CanFillArenaArray<T, Marker> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] core::ArenaRun<T, Brand> array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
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
    // calls make no time.  A count past the largest count of a View ends the
    // process.  Complexity: O(count) calls of make.
    template <class T, class Marker, class Make>
        requires core::CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
              && core::ArenaKeeps<T, Brand>
    [[nodiscard]] core::ArenaRun<T, Brand> build_array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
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
    // the refusal gives its reason.
    template <class T, class Marker, class Make>
        requires core::CanBuildArenaArray<T, Marker, Make> && (!::foundation::linear::HoldsNoLinearValue<Make>)
    void build_array(this Epoch& self, Marker, core::ElementCount, Make&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class T, class Marker, class Make>
    void build_array(this Epoch&& self, Marker, core::ElementCount, Make&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count elements in new bytes of the epoch, at the alignment of T, as a
    // run of the epoch brand, that writer copies through an ArenaWriteLease,
    // in order.  A writer that leaves an element with no write, or that gives
    // an element past the last one, ends the process when it returns.
    // Complexity: the writes of the writer.
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker> && std::is_nothrow_invocable_v<Writer&, core::ArenaWriteLease<T>&>
              && ::foundation::linear::HoldsNoLinearValue<Writer> && core::ArenaKeeps<T, Brand>
    [[nodiscard]] core::ArenaRun<T, Brand> write_array(this Epoch& self CRUCIBLE_LIFETIMEBOUND, Marker /*allocation*/,
                                                       core::ElementCount count, Writer&& writer) noexcept {
        ::foundation::linear::lend_kept(writer);
        return self.core_->template write_run_<T, Brand>(count.raw(), writer);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker> && std::is_nothrow_invocable_v<Writer&, core::ArenaWriteLease<T>&>
                  && (!core::ArenaKeeps<T, Brand>)
    void write_array(this Epoch& self, Marker, core::ElementCount, Writer&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A writer that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.
    template <class T, class Marker, class Writer>
        requires core::CanFillArenaArray<T, Marker> && std::is_nothrow_invocable_v<Writer&, core::ArenaWriteLease<T>&>
                  && (!::foundation::linear::HoldsNoLinearValue<Writer>)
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

// The result of the body of an epoch: void, or a value that holds no borrow,
// names no epoch brand of the tag and states none.
template <class Given, class Tag>
concept EpochResult =
    std::is_void_v<Given>
    || (core::HoldsNoBorrow<Given> && !core::detail::names_brand(^^Given, ^^EpochOf<Tag>)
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

// The call of the body of an epoch of the tag: a call with the Epoch by
// reference and no throw, of a callable that holds no linear value by value.
template <class Body, class Tag>
concept EpochCall =
    std::is_nothrow_invocable_v<Body&&, Epoch<EpochOf<Tag>>&> && ::foundation::linear::HoldsNoLinearValue<Body>;

// The body of an epoch of the tag.  It stores no borrow of the bytes of the
// epoch outside the epoch (StoresNoEpochBorrowOutside of
// foundation/core/CaptureStore.h), so a View of a run of the epoch that a
// captured place keeps is a refusal.
template <class Body, class Tag>
concept EpochBody =
    EpochCall<Body, Tag> && EpochCaptures<Body, Tag>
    && EpochResult<std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&>, Tag> && core::StoresNoEpochBorrowOutside<Body>;

namespace detail {

// The one builder of an epoch arena: mint_epoch_arena calls it.  The arena is
// a prvalue, so the caller builds it in place by guaranteed elision.
struct EpochArenaDoor final : ::foundation::NoObject<EpochArenaDoor> {
    template <EpochBudgetTag Tag>
    [[nodiscard]] static EpochArena<Tag> open(core::ArenaBlockSize first_step) noexcept {
        return EpochArena<Tag>{first_step};
    }
};

}  // namespace detail

// An arena of a member tag with a budget whose bytes live in epochs (memory
// above).  It cannot copy or move.  Only the door builds it.
template <EpochBudgetTag Tag>
class[[= core::owns_its_storage{}]][[= ::foundation::brand::branded_arena{}]] EpochArena final {
public:
    using brand_type = Tag;

    // The bytes that can hold a frame when an epoch ends, until
    // set_retained_limit sets a different limit.
    static constexpr std::size_t default_retained_bytes_limit = detail::EpochCore::default_retained_bytes_limit;

    EpochArena(EpochArena const&) = delete("an EpochArena owns its reservation alone: a copy would unmap it two "
                                           "times");
    EpochArena& operator=(EpochArena const&) = delete("an EpochArena owns its reservation alone: a copy would unmap "
                                                      "it two times");
    EpochArena(EpochArena&&) = delete("an epoch names its arena: build a new arena instead");
    EpochArena& operator=(EpochArena&&) = delete("an epoch names its arena: build a new arena instead");
    ~EpochArena() = default;

    // Calls body with the Epoch of a new epoch, and gives its result.  After
    // the body, each byte that the epoch gave out dies.  The arena holds no
    // byte here, because only an epoch gives bytes and each epoch ends them.
    // No second epoch of the arena is open, because the gate refuses a body
    // that reaches the arena and the rule brand-escape refuses a static that
    // reaches it.  So the door checks neither at run time.
    template <class Body>
        requires EpochBody<Body, Tag>
    std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&> with_epoch(Body&& body) & noexcept {
        Epoch<EpochOf<Tag>> epoch{core_};
        if constexpr (std::is_void_v<std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), epoch);
            core_.end_epoch_();
        } else {
            std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&> result =
                ::foundation::linear::call_lent(static_cast<Body&&>(body), epoch);
            core_.end_epoch_();
            return result;
        }
    }

    // A body whose result holds a borrow or names the epoch brand binds to
    // this overload, so the refusal gives its reason.
    template <class Body>
        requires EpochCall<Body, Tag> && (!EpochResult<std::invoke_result_t<Body &&, Epoch<EpochOf<Tag>>&>, Tag>)
    void with_epoch(Body&&) & = delete(
        "the result of an epoch holds no borrow and names no epoch brand, because the end of the epoch ends each "
        "byte that the epoch gave out: give a value with no reference and no address, or write a value that owns "
        "its storage to a variable that the body captures");

    // A body whose captures can keep a value of the epoch or reach the arena
    // binds to this overload, so the refusal gives its reason.
    template <class Body>
        requires EpochCall<Body, Tag> && EpochResult<std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&>, Tag>
                  && (!EpochCaptures<Body, Tag>)
    void with_epoch(Body&&) & =
        delete("the body of an epoch captures a writer of a type that can hold the epoch brand, or reaches the arena "
               "through a path that is not const: capture each value that the body needs, by value or by a const "
               "reference, and not the owner of the arena");

    // A body that can store a borrow of the bytes of the epoch in a place that
    // it captures binds to this overload, so the refusal gives its reason.
    template <class Body>
        requires EpochCall<Body, Tag> && EpochResult<std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&>, Tag>
                  && EpochCaptures<Body, Tag> && (!core::StoresNoEpochBorrowOutside<Body>)
    void with_epoch(Body&&) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A body that holds a linear value by value binds to this overload, so
    // the refusal gives its reason (LinearBody of foundation/core/DoorGates.h).
    // The test of the linear value comes before the call, so the twin reads
    // no call of a body that holds none.
    template <class Body>
        requires core::LinearBody<Body> && std::is_invocable_v<Body&&, Epoch<EpochOf<Tag>>&>
    void with_epoch(Body&&) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Body>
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
        : core_{detail::EpochCore::open_(detail::budget_bytes_of_<Tag>(), first_step.bytes().raw())} {}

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

}  // namespace foundation::alloc
