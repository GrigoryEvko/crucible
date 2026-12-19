#pragma once

// The epoch arenas of the Ref family: an arena of a member tag whose bytes
// live in epochs.
//
//   mint_epoch_arena<Tag>(block_size)  an EpochArena<Tag> of a member tag
//   arena.with_epoch(body)             calls body with the Epoch of a new
//                                      epoch, and then ends each byte that the
//                                      epoch gave out
//   epoch.make<T>(alloc, args...), epoch.array(alloc, count, fill),
//   epoch.build_array<T>(alloc, count, make),
//   epoch.write_array<T>(alloc, count, writer)
//                                      the doors of a BumpArena of
//                                      foundation/core/BumpArena.h, with the
//                                      brand EpochOf<Tag>
//   retained_bytes()                   the bytes of each block of the arena
//   set_retained_limit(limit)          the bytes of blocks that the arena
//                                      keeps when an epoch ends
//
// An EpochArena<Tag> of a member tag has no make, no array and no
// build_array.  It gives them only in with_epoch(body), through the
// Epoch<EpochOf<Tag>> that the body takes by reference.  So the arena holds
// no byte when an epoch opens, and the epoch covers each byte that the arena
// gives out during the body.  After the body, each of those bytes dies, and
// the arena keeps its blocks for the next epoch.  A loop that runs an epoch
// in each turn thus takes no block in its steady state.  An arena that holds
// more than its retained limit at the end gives back each block but the
// first.  The limit is default_retained_bytes_limit until set_retained_limit
// sets a different one.  The brand EpochOf<Tag> is the same for each epoch of
// the tag, so a callee in a source file takes Epoch<EpochOf<Tag>>& with a
// concrete type.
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
// The arena is the core of a BumpArena (detail::BumpArenaCore of
// foundation/core/BumpArena.h), and EpochCoreDoor is the one door of this
// header to that core.  With AddressSanitizer, a new block and the end of an
// epoch poison each block, and each allocation unpoisons only the bytes that
// it gives.  A read of an ended epoch, or past the bytes of an allocation,
// then ends the process with a report.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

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

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::alloc {

template <core::ArenaMemberTag Tag>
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

// The door of the epoch arenas to the core of a BumpArena, whose members are
// private.  The invariant: only an EpochArena builds a core and opens an
// epoch on it, and only an Epoch, which with_epoch builds in its own frame,
// gives bytes of the core, each with the epoch brand.  So each byte that the
// core gives out lies in an open epoch.  EpochArena and Epoch are its
// friends, and a home owner row of utils/rule-table.txt keeps this definition
// in this header.
class EpochCoreDoor final : ::foundation::NoObject<EpochCoreDoor> {
    template <EpochBrand Brand>
    friend class Epoch;
    template <core::ArenaMemberTag Tag>
    friend class EpochArena;

    using Core = core::detail::BumpArenaCore;

    // The core as a Ref of the epoch brand.
    template <EpochBrand Brand>
    [[nodiscard]] CRUCIBLE_INLINE static core::Ref<Core, Brand> lend_(Core& arena_core) noexcept {
        return core::ArenaRefDoor::lend_<Brand>(arena_core);
    }

    // The bump doors of the core (make_, fill_, build_run_ and write_run_ of
    // BumpArenaCore).
    template <class Brand, class T, class... Args>
    [[nodiscard, gnu::always_inline]] static core::Ref<T, Brand> make_(Core& arena_core, Args&&... args) noexcept {
        return arena_core.template make_<Brand, T>(static_cast<Args&&>(args)...);
    }

    template <class T, class Brand>
    [[nodiscard]] static core::ArenaRun<T, Brand> fill_(Core& arena_core, std::size_t count, T const& fill) noexcept {
        return arena_core.template fill_<T, Brand>(count, fill);
    }

    template <class T, class Brand, class Make>
    [[nodiscard]] static core::ArenaRun<T, Brand> build_run_(Core& arena_core, std::size_t count, Make& make) noexcept {
        return arena_core.template build_run_<T, Brand>(count, make);
    }

    template <class T, class Brand, class Writer>
    [[nodiscard]] static core::ArenaRun<T, Brand> write_run_(Core& arena_core, std::size_t count,
                                                             Writer& writer) noexcept {
        return arena_core.template write_run_<T, Brand>(count, writer);
    }

    // The end of an epoch, and the fields of the retained limit.
    static void end_epoch_(Core& arena_core) noexcept { arena_core.end_epoch_(); }

    [[nodiscard]] static std::size_t retained_bytes_(Core const& arena_core) noexcept {
        return arena_core.retained_bytes_;
    }

    [[nodiscard]] static std::size_t retained_limit_(Core const& arena_core) noexcept {
        return arena_core.retained_limit_;
    }

    static void set_retained_limit_(Core& arena_core, std::size_t limit) noexcept {
        arena_core.retained_limit_ = limit;
    }
};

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
        return EpochCoreDoor::make_<Brand, T>(*self.core_, static_cast<Args&&>(args)...);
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
        return EpochCoreDoor::fill_<T, Brand>(*self.core_, count, fill);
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
        return EpochCoreDoor::build_run_<T, Brand>(*self.core_, count.raw(), make);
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
    void build_array(this Epoch&& self, Marker, core::ElementCount,
                     Make&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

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
        return EpochCoreDoor::write_run_<T, Brand>(*self.core_, count.raw(), writer);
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
    template <core::ArenaMemberTag Tag>
    friend class EpochArena;

    explicit Epoch(core::detail::BumpArenaCore& arena_core) noexcept
        : core_{EpochCoreDoor::lend_<Brand>(arena_core)} {}

    core::Ref<core::detail::BumpArenaCore, Brand> core_;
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
concept EpochBody = EpochCall<Body, Tag> && EpochCaptures<Body, Tag>
                 && EpochResult<std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&>, Tag>
                 && core::StoresNoEpochBorrowOutside<Body>;

namespace detail {

// The one builder of an epoch arena: mint_epoch_arena calls it.  The arena is
// a prvalue, so the caller builds it in place by guaranteed elision.
struct EpochArenaDoor final : ::foundation::NoObject<EpochArenaDoor> {
    template <core::ArenaMemberTag Tag>
    [[nodiscard]] static EpochArena<Tag> open(core::ArenaBlockSize block_size) noexcept {
        return EpochArena<Tag>{block_size};
    }
};

}  // namespace detail

// An arena of a member tag whose bytes live in epochs.  It cannot copy or
// move.  Only the door builds it.
template <core::ArenaMemberTag Tag>
class[[= core::owns_its_storage{}]][[= ::foundation::brand::branded_arena{}]] EpochArena final {
public:
    using brand_type = Tag;

    // The bytes of blocks that the arena keeps when an epoch ends, until
    // set_retained_limit sets a different limit.
    static constexpr std::size_t default_retained_bytes_limit =
        core::detail::BumpArenaCore::default_retained_bytes_limit;

    // The count of blocks that one arena can hold, and the alignment of each.
    static constexpr std::uint32_t max_blocks = core::detail::BumpArenaCore::max_blocks;
    static constexpr std::size_t block_alignment = core::detail::BumpArenaCore::block_alignment;

    EpochArena(EpochArena const&) = delete("an EpochArena owns its blocks alone: a copy would free them two times");
    EpochArena& operator=(EpochArena const&) = delete("an EpochArena owns its blocks alone: a copy would free them two "
                                                      "times");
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
            EpochCoreDoor::end_epoch_(core_);
        } else {
            std::invoke_result_t<Body&&, Epoch<EpochOf<Tag>>&> result =
                ::foundation::linear::call_lent(static_cast<Body&&>(body), epoch);
            EpochCoreDoor::end_epoch_(core_);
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
    void with_epoch(Body&&) && = delete("a temporary arena gives back its blocks at the end of the statement");

    // The bytes of each block that the arena holds, also the blocks that it
    // keeps for the next epoch.
    [[nodiscard]] std::size_t retained_bytes() const noexcept { return EpochCoreDoor::retained_bytes_(core_); }

    // The bytes of blocks that the arena keeps when an epoch ends.  The end
    // of each later epoch reads the limit.  A limit of zero keeps only the
    // first block.
    void set_retained_limit(core::Quantity<core::unit::Byte, std::size_t> limit) & noexcept {
        EpochCoreDoor::set_retained_limit_(core_, limit.raw());
    }

    [[nodiscard]] core::Quantity<core::unit::Byte, std::size_t> retained_limit() const noexcept {
        return core::Quantity<core::unit::Byte, std::size_t>{EpochCoreDoor::retained_limit_(core_)};
    }

private:
    friend struct detail::EpochArenaDoor;

    explicit EpochArena(core::ArenaBlockSize block_size) noexcept : core_{block_size} {}

    core::detail::BumpArenaCore core_;
};

// The epoch arena of a member tag, built in place by guaranteed elision.
template <class Tag, class... Refused>
    requires core::ArenaMemberTag<Tag> && (sizeof...(Refused) == 0)
[[nodiscard]] EpochArena<Tag> mint_epoch_arena(core::ArenaBlockSize block_size) noexcept {
    return detail::EpochArenaDoor::open<Tag>(block_size);
}

}  // namespace foundation::alloc
