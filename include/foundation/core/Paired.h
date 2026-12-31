#pragma once

// An owner of storage and an object that borrows from that storage, in one
// object that changes the two together.
//
//   Paired<Owner, Dependent>
//                       the owner and the dependent.  An empty pair holds the
//                       default value of each
//   pair.replace(std::move(owner), run, project, build)
//                       ends the old dependent and then the old owner, builds
//                       the new dependent from the storage of the new owner and
//                       the values that project gives for the elements of run,
//                       and keeps the two
//   pair.adopt(std::move(owner), run, project, fill)
//                       gives a pair whose owner has no storage its owner,
//                       and keeps the dependent.  fill writes borrows of the
//                       storage and the values of run into the dependent
//   pair.end()          ends the dependent and then the owner
//   pair.take()         ends the dependent, and gives the owner to the caller
//   pair.peek()         the dependent, for a read
//   pair.update_dependent(body)
//                       body changes the dependent in place
//   pair.storage()      the View of the storage of the owner, for a read
//   pair.with_storage_mut(body)
//                       body writes the storage of the owner through a ViewMut,
//                       and the dependent stays
//   pair.with_owner_out(body)
//                       body takes the owner and gives it back with its answer,
//                       for a door of the owner that takes it by move
//
// Why a class cannot hold the two as members of its own
//   A class with a HeapArray and a View of it can give the array new storage
//   in one member function and read the View in another one.  No type of the
//   two members tells that they belong together, so the read of the old
//   storage compiles.  A pair has no door that changes the owner and keeps the
//   dependent.
//
// Owner
//   A pair takes an owner whose move leaves its storage at its address
//   (keeps_storage_in_move of foundation/core/Owner.h), such as a HeapArray and
//   an AlignedBytes.  A FixedArray holds its elements in itself, so it is no
//   such owner.  replace can also take a part that the owner is made of, such
//   as an AlignedBytes for an owner that holds one of two blocks.  The part
//   states the mark too, so its storage stays at its address in the owner.  The
//   mark is a statement of the class.  The test builds compare the place of the
//   storage before and after each move (OracleKind::restated_write).
//
// Build
//   build gets the View of the storage, and never the owner, so it cannot give
//   the owner new storage.  It holds no borrow in its captures.  What it reads
//   from outside comes through a ValueSource, whose doors give values that hold
//   no borrow.  So each borrow that build puts in the dependent names the
//   storage of the owner, or static storage.
//
//   The caller gives a run, such as the slots of a plan, and project, a closure
//   that takes one element of the run and gives a value.  build never sees the
//   run, so no borrow of the plan can reach the dependent.  The count of the
//   values is the count of the run, so for_each of the source has no check of a
//   position.  A build with nothing to read takes an empty run.  The source has no
//   copy and no move, so the dependent cannot keep it, and build takes it by value.
//   A build that takes it by reference could keep a Ref of it, so the gate refuses
//   that build.
//
//   A borrow of an object of build itself, such as a local, a capture or the
//   source, is a fact of the flow and not of the type.  The kind
//   escaped-borrow of the quarantine plugin refuses it.
//
//   A build that can refuse gives a Result of the dependent.  After a refusal
//   the pair is empty, the new owner stays with the caller, and replace gives
//   the error.
//
// Late owner
//   A dependent can stand before its storage, such as a table of addresses with
//   no address yet.  An owner of no storage lends no element, so such a dependent
//   holds no borrow of it, and adopt can change the owner and keep the
//   dependent.  An owner with storage ends the process there.  fill has the gates
//   of a build, and it gives nothing, so it cannot refuse: a caller takes the
//   storage first, and a refused take leaves the pair as it was.
//   adopt fills the dependent outside of the pair and puts the two parts back
//   together, because the checker of the borrows refuses a store beside the owner.
//
// Second name of a pair
//   While update_dependent, with_storage_mut or with_owner_out calls its body, the
//   body has a part of the pair.  A body that ends or replaces the pair by a second
//   name would leave the dependent, or itself, with a borrow of ended storage.  So
//   no body reaches a pair of its type, on any way:
//     - A capture that names the pair, or an object that holds it, is a borrow
//       that the body can write.  The gate of the frame doors refuses it, and
//       LeadsToNoPair reads the same captures for a writer of the pair.
//     - A capture of an erased object, such as a CallRef, hides the pair behind
//       it.  LeadsToNoPair refuses each erased object.
//     - What the door lends, the owner or the dependent, can hold elements that
//       name the object of the pair.  LeadsToNoPair reads their types too.
//     - A pair in static or thread storage, also inside a different object, is a
//       finding of the quarantine plugin.
//   The gate reads the type, so it cannot tell one pair of a type from a second
//   one, and it refuses a body that reaches either.
//
// Order of the ends
//   The dependent always ends before the owner whose storage it names: in
//   replace, in end, in take, and at the end of the pair, where the members end
//   from the last one.
//
// Address
//   A pair does not copy and does not move, so a borrow of the pair itself
//   stays at one address.  A Box of a pair moves.
//
// Cost
//   peek() is a read of a member, and the pair holds no other byte than
//   its two parts.  Each other door costs the ends and the build that it
//   states.  No door allocates.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

// An owner whose move leaves its storage at its address (the owner).
template <class Owner>
concept KeepsStorageInMove =
    std::is_class_v<Owner> && ::foundation::reflect::carries_annotation(^^Owner, ^^keeps_storage_in_move);

// The owner of a pair (the owner).  The pair ends it with no consume, so it
// holds no linear value.  view() of a const owner gives its storage for a read.
template <class Owner>
concept PairOwner = KeepsStorageInMove<Owner> && std::is_nothrow_default_constructible_v<Owner>
                 && std::is_nothrow_move_constructible_v<Owner> && std::is_nothrow_move_assignable_v<Owner>
                 && ::foundation::linear::HoldsNoLinearValue<Owner> && requires(Owner const& owner) {
                        { owner.view() } noexcept;
                    };

// What replace takes for the new owner: the owner, or a part that an owner is
// made of by one move.  view() gives its storage, writable where the part lends
// it so.
template <class Part, class Owner>
concept PairOwnerPart = KeepsStorageInMove<Part> && std::is_nothrow_constructible_v<Owner, Part&&>
                     && std::is_nothrow_move_constructible_v<Part> && requires(Part& part) {
                            { part.view() } noexcept;
                        };

// The dependent of a pair: a value that the pair makes empty and assigns.
template <class Dependent>
concept PairDependent =
    std::is_nothrow_default_constructible_v<Dependent> && std::is_nothrow_move_assignable_v<Dependent>
    && std::is_nothrow_move_constructible_v<Dependent> && ::foundation::linear::HoldsNoLinearValue<Dependent>;

template <class Owner, class Dependent>
    requires PairOwner<Owner> && PairDependent<Dependent>
class Paired;

// A body of a door of a pair, or a value that the door lends to it, that leads to
// no pair of the type Pair (the second name of a pair): it reaches no writer of
// such a pair, and no erased object, which could hide one.
template <class Root, class Pair>
concept LeadsToNoPair = ReachesNoWriterOf<std::remove_cvref_t<Root>, Pair> && ReachesNoErasedObject<Root>;

// The door of a pair to the key of the frame doors (the doors of the owners above
// foundation/core/Frame.h).  Its one member is private, and Paired is its one
// friend.  The invariant: with_storage_mut lends the storage of the owner in place,
// with the scope brand of the call, and the gates of the door refuse a body that
// leads to a pair of the type.  So no second frame of the storage is open, and no
// code ends the storage while a body has its ViewMut.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class PairedFrameKeyDoor final : ::foundation::NoObject<PairedFrameKeyDoor> {
    template <class Owner, class Dependent>
        requires PairOwner<Owner> && PairDependent<Dependent>
    friend class Paired;

    // The key of the frame doors, for the storage of the owner of a pair.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

// An owner that gives the run of its storage to a frame door of the base, such as a
// HeapArray, an AlignedBytes and an AnyAlignedBytes.
template <class Owner>
concept LendsPairStorage = requires(detail::FrameKey const& key, Owner& owner) {
    { frame_run_(key, owner) } noexcept;
};

namespace detail {

// The element of the storage that an owner gives to a frame door.  The class of a
// pair forms the return type of with_storage_mut for each owner, so an owner that
// gives no run gets a byte here, and the constraint of the door refuses it.
template <class Owner>
[[nodiscard]] consteval auto name_pair_element_() noexcept {
    if constexpr (LendsPairStorage<Owner>) {
        using Run = decltype(frame_run_(std::declval<FrameKey const&>(), std::declval<Owner&>()));
        return std::type_identity<typename Run::element_type>{};
    } else {
        return std::type_identity<std::byte>{};
    }
}
template <class Owner>
using pair_element_t = typename decltype(name_pair_element_<Owner>())::type;

}  // namespace detail

// A closure that gives a value for an element, and no borrow of the element
// (BorrowsOnlyFromCalls of foundation/core/Choice.h).
template <class Project, class Element>
concept GivesPlainValue = std::is_nothrow_invocable_v<Project const&, Element const&>
                       && (!std::is_void_v<std::invoke_result_t<Project const&, Element const&>>)
                       && BorrowsOnlyFromCalls<std::invoke_result_t<Project const&, Element const&>>;

// The source of the values that a build reads (the build): one value for each
// element of a run.  Only a pair makes one, for the call of one build.  The
// constructor takes the closure by a reference, so the pointer is never null.
template <class Element, class Project>
    requires GivesPlainValue<Project, Element>
class [[nodiscard]][[= ::foundation::transfer::refers{}]] ValueSource final {
    View<Element const> run_;
    Project const* project_;

    template <class Owner, class Dependent>
        requires PairOwner<Owner> && PairDependent<Dependent>
    friend class Paired;

    CRUCIBLE_INLINE ValueSource(View<Element const> run, Project const& project CRUCIBLE_LIFETIMEBOUND) noexcept
        : run_{run}, project_{__builtin_addressof(project)} {}
    ValueSource(View<Element const>, Project const&&) = delete("the source names the projection of the caller");

public:
    using value_type = std::invoke_result_t<Project const&, Element const&>;

    ValueSource(ValueSource const&) = delete("a source of values stays in the build that it serves");
    ValueSource& operator=(ValueSource const&) = delete("a source of values stays in the build that it serves");
    ~ValueSource() = default;

    // The count of the values.
    [[nodiscard]] CRUCIBLE_INLINE std::size_t size() const noexcept { return run_.size(); }

    // The value at a position.  A position at or past the count ends the
    // process.
    [[nodiscard]] CRUCIBLE_INLINE value_type at(std::size_t position) const noexcept {
        return (*project_)(*run_.get(position).expect("the position is below the count of the source of a build"));
    }

    // Calls body with each position and the value there, in order.  The loop walks
    // the run, so it has no check of a position.  A build writes borrows of the owner
    // into the columns of the dependent that body captures, so the door asks no capture
    // of body, and it does not see a body that stores a borrow of its own local there.
    // Complexity: size() calls of the projection and of body.
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&, std::size_t, value_type>
    CRUCIBLE_INLINE void for_each(Body body) const noexcept {
        std::size_t position = 0;
        for (Element const& element : run_) {
            ::foundation::linear::call_lent(body, std::size_t{position}, (*project_)(element));
            ++position;
        }
    }
};

namespace detail {

// The View that a build gets: the storage of the part, as the part lends it.
template <class Part>
using pair_storage_t = decltype(std::declval<Part&>().view());

// The result of a build for a source, which the call builds in the parameter of
// build.  The source has no move, so std::invoke_result cannot name the call.
template <class Build, class Part, class Source>
using pair_build_result_t = decltype(std::declval<Build const&>()(std::declval<pair_storage_t<Part>>(),
                                                                  std::declval<Source (*)() noexcept>()()));

// True when the build takes its source by value.  A parameter that is a
// reference to const also binds to an lvalue, and a parameter by value cannot,
// because the source has no copy.
template <class Build, class Part, class Source>
concept TakesSourceByValue =
    !requires(Build const& build, pair_storage_t<Part> storage, Source const& source) { build(storage, source); };

// The result of replace for the result of its build: void, or a Result of no
// value with the error of the build.
template <class Given>
struct PairReplaceResult {
    using type = void;
};
template <class Dependent, class Error>
struct PairReplaceResult<Result<Dependent, Error>> {
    using type = Result<Unit, Error>;
};
template <class Given>
using pair_replace_result_t = typename PairReplaceResult<Given>::type;

template <class Given, class Dependent>
inline constexpr bool gives_dependent_v_ = std::same_as<Given, Dependent>;
template <class Dependent, class Error>
inline constexpr bool gives_dependent_v_<Result<Dependent, Error>, Dependent> = true;

// A build that a call with its source cannot throw out of.
template <class Build, class Part, class Source>
concept CallsBuild = requires(Build const& build, pair_storage_t<Part> storage, Source (*make)() noexcept) {
    { build(storage, make()) } noexcept;
};

// A build whose result is the dependent, or a Result of it.
template <class Build, class Part, class Dependent, class Source>
concept GivesDependent = gives_dependent_v_<pair_build_result_t<Build, Part, Source>, Dependent>;

}  // namespace detail

// The build of a pair (the build), for the ValueSource that the pair gives it.
template <class Build, class Part, class Dependent, class Source>
concept PairBuild =
    HoldsNoBorrow<Build> && ::foundation::linear::HoldsNoLinearValue<Build> && detail::CallsBuild<Build, Part, Source>
    && detail::TakesSourceByValue<Build, Part, Source> && detail::GivesDependent<Build, Part, Dependent, Source>;

// The fill of adopt (the late owner): it takes the storage, the dependent by reference
// and the source by value, throws nothing, gives nothing, and holds no borrow.
template <class Fill, class Owner, class Dependent, class Source>
concept PairFill =
    HoldsNoBorrow<Fill> && ::foundation::linear::HoldsNoLinearValue<Fill>
    && requires(Fill const& fill, detail::pair_storage_t<Owner> storage, Dependent& dependent, Source (*make)() noexcept) {
           { fill(storage, dependent, make()) } noexcept -> std::same_as<void>;
       } && !requires(Fill const& fill, detail::pair_storage_t<Owner> storage, Dependent& dependent, Source const& source) {
           fill(storage, dependent, source);
       };

template <class Owner, class Dependent>
    requires PairOwner<Owner> && PairDependent<Dependent>
class [[nodiscard]] Paired final : ::foundation::Pinned<Paired<Owner, Dependent>> {
    // The two parts.  The owner stands first, so it ends last.
    class Parts_ final {
        Owner owner_{};
        Dependent dependent_{};
        friend class Paired;

    public:
        constexpr Parts_() noexcept = default;
        // The owner that part makes, and the dependent that a build made from
        // the storage of part.  The move leaves the storage at its address, so
        // the dependent names the storage of the owner after it.
        template <class Part>
        CRUCIBLE_INLINE Parts_(Part&& part, Dependent&& built) noexcept
            : owner_{static_cast<Part&&>(part)}, dependent_{std::move(built)} {}
    };
    Parts_ parts_{};

public:
    using owner_type = Owner;
    using dependent_type = Dependent;

    constexpr Paired() noexcept = default;
    ~Paired() = default;

    // The dependent, for a read.  Complexity: O(1), with no check.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Dependent const& peek() const& noexcept { return parts_.dependent_; }
    void peek() const&& = delete("a temporary pair ends its storage at the end of the full expression");

    // The storage of the owner, for a read.
    [[nodiscard]] CRUCIBLE_INLINE auto storage() const& noexcept { return parts_.owner_.view(); }
    void storage() const&& = delete("a temporary pair ends its storage at the end of the full expression");

    // Ends the dependent and then the owner.  The pair is empty after it.
    // Complexity: the cost of the two ends.
    CRUCIBLE_INLINE void end() noexcept {
        parts_.dependent_ = Dependent{};
        parts_.owner_ = Owner{};
    }

    // Ends the dependent, and gives the owner to the caller.  The pair is empty
    // after it, so no borrow of the storage stays in it.
    [[nodiscard]] CRUCIBLE_INLINE Owner take() noexcept {
        parts_.dependent_ = Dependent{};
        Owner taken = std::move(parts_.owner_);
        parts_.owner_ = Owner{};
        return taken;
    }

    // Ends the old pair, builds the dependent from the storage of part and from the
    // values that project gives for the elements of run (the build), and keeps it
    // with the owner that part makes.  The result is void, or a Result<Unit, E>
    // for a build that gives a Result<Dependent, E>.  A refused build leaves the
    // pair empty, and part stays with the caller.  Complexity: the cost of the
    // ends and of build.
    template <class Part, class Element, std::size_t Extent, class Project, class Build>
        requires PairOwnerPart<Part, Owner> && GivesPlainValue<Project, Element>
              && PairBuild<Build, Part, Dependent, ValueSource<Element, Project>>
    CRUCIBLE_INLINE auto replace(Part&& part, View<Element const, Extent> run, Project const& project,
                                 Build const& build) noexcept
        -> detail::pair_replace_result_t<detail::pair_build_result_t<Build, Part, ValueSource<Element, Project>>> {
        using Source = ValueSource<Element, Project>;
        ::foundation::linear::lend_kept(project);
        auto const make_source = [&run, &project]() noexcept -> Source { return Source{run, project}; };
        end();
        [[maybe_unused]] StoragePlace_ const held = place_of_(part.view());
        if constexpr (std::same_as<detail::pair_build_result_t<Build, Part, Source>, Dependent>) {
            Dependent built = ::foundation::linear::call_lent_with_made(build, make_source, part.view());
            parts_ = Parts_{std::move(part), std::move(built)};
            CRUCIBLE_ORACLE(OracleKind::restated_write, held == place_of_(storage()));
        } else {
            CRUCIBLE_TRY(built, ::foundation::linear::call_lent_with_made(build, make_source, part.view()));
            parts_ = Parts_{std::move(part), std::move(built)};
            CRUCIBLE_ORACLE(OracleKind::restated_write, held == place_of_(storage()));
            return Unit{};
        }
    }

    // Keeps owner in place of an owner of no storage, and lets fill write borrows
    // of its storage and the values of run into the dependent (the late owner).  An
    // owner that holds storage ends the process in each build.  The dependent leads
    // to no pair of this type (the second name of a pair).  Complexity: two moves of
    // each part, and the cost of fill.
    template <class Element, std::size_t Extent, class Project, class Fill>
        requires GivesPlainValue<Project, Element> && PairFill<Fill, Owner, Dependent, ValueSource<Element, Project>>
              && LeadsToNoPair<Dependent, Paired>
    CRUCIBLE_INLINE void adopt(Owner&& owner, View<Element const, Extent> run, Project const& project,
                               Fill const& fill) noexcept {
        using Source = ValueSource<Element, Project>;
        ::foundation::linear::lend_kept(project);
        auto const make_source = [&run, &project]() noexcept -> Source { return Source{run, project}; };
        CRUCIBLE_FATAL_INVARIANT(storage().size() == 0);
        [[maybe_unused]] StoragePlace_ const held = place_of_(owner.view());
        Dependent standing = std::move(parts_.dependent_);
        ::foundation::linear::call_lent_with_made(fill, make_source, owner.view(), standing);
        parts_ = Parts_{std::move(owner), std::move(standing)};
        CRUCIBLE_ORACLE(OracleKind::restated_write, held == place_of_(storage()));
    }

    // body changes the dependent in place, for the time of the call, and the
    // door gives the result of body.  body can put a borrow of its caller in
    // the dependent, such as a window of external bytes, and the caller then
    // keeps that object alive.  body and the dependent lead to no pair of this type
    // (the second name of a pair), so body ends no owner.  Complexity: the cost of
    // body.
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body, Dependent&>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body, Dependent&>> && FrameGates<Body>
              && LeadsToNoPair<Body, Paired> && LeadsToNoPair<Dependent, Paired>
    CRUCIBLE_INLINE auto update_dependent(Body&& body) & noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), parts_.dependent_);
    }

    // body writes the storage of the owner, for the time of the call, through a
    // ViewMut with the brand of the frame, and the door gives the result of body.
    // The dependent stays, and its borrows stay valid, because no byte of the
    // storage moves.
    //
    // The owner stays in the pair, as the dependent does in update_dependent.  No code
    // of body opens a second frame of the storage or ends a part of the pair, and only
    // two proofs at compile time say so, because the door moves no owner and compares
    // nothing:
    //   - LeadsToNoPair of body and of the owner: neither holds a name that writes a
    //     pair of this type, or an erased object that could hide one.
    //   - The quarantine plugin refuses a pair in static or thread storage, which no
    //     type of a body shows.
    // Without one of the two, a body could end the storage under the dependent and
    // under its own ViewMut.  Complexity: O(1), and the cost of body.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires NamesNoArgument<Refused...> && LendsPairStorage<Owner>
              && FrameBody<Body, detail::pair_element_t<Owner>, Fresh> && LeadsToNoPair<Body, Paired>
              && LeadsToNoPair<Owner, Paired>
    CRUCIBLE_INLINE scope_result_t<
        Fresh, std::decay_t<::foundation::linear::lent_result_t<Body&&, ViewMut<detail::pair_element_t<Owner>, Fresh>>>>
    with_storage_mut(Body&& body) & noexcept {
        detail::FrameKey const key = PairedFrameKeyDoor::key_();
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), ViewMut<detail::pair_element_t<Owner>, Fresh>{
                                                                              key, frame_run_(key, parts_.owner_)});
    }

    // body takes the owner, and gives a Record of its answer and the owner.  The
    // door keeps that owner again and gives the answer.  The dependent stays, and
    // its borrows stay valid, because a move leaves the storage at its address
    // (the owner).  So body gives back the owner that it took, as a door does
    // that takes a block by move and gives it back.  An owner with different
    // storage would leave the dependent with a borrow of the old one.  The type of
    // the two owners is the same, so only the test builds find it: they compare the
    // storage of the two (OracleKind::restated_write).  A body that only writes the
    // storage takes with_storage_mut, where it holds no owner.
    // body and the owner lead to no pair of this type (the second name of a pair),
    // so body opens no second frame of the owner, and it ends no part of the pair.
    // Complexity: two moves of the owner, and the cost of body.
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&&, Owner&&> && FrameGates<Body>
              && LeadsToNoPair<Body, Paired> && LeadsToNoPair<Owner, Paired>
    [[nodiscard]] CRUCIBLE_INLINE auto with_owner_out(Body&& body) & noexcept {
        [[maybe_unused]] StoragePlace_ const held = place_of_(storage());
        auto [answer, given] = ::foundation::linear::call_lent(static_cast<Body&&>(body), std::move(parts_.owner_));
        static_assert(std::same_as<decltype(given), Owner>,
                      "the body of with_owner_out gives a Record of its answer and the owner that it took");
        parts_.owner_ = std::move(given);
        CRUCIBLE_ORACLE(OracleKind::restated_write, held == place_of_(storage()));
        return std::move(answer);
    }

private:
    // The place of a run as two numbers, which hold no borrow: the address of
    // the first element, or 0 for no element, and the count.
    struct StoragePlace_ {
        std::uintptr_t first = 0;
        std::size_t count = 0;
        bool operator==(StoragePlace_ const&) const noexcept = default;
    };
    template <class Run>
    [[nodiscard]] static StoragePlace_ place_of_(Run run) noexcept {
        if (run.size() == 0) return StoragePlace_{};
        auto const* const first = __builtin_addressof(*run.first().expect("the run holds an element"));
        return StoragePlace_{.first = __builtin_bit_cast(std::uintptr_t, first), .count = run.size()};
    }
};

}  // namespace foundation::core
