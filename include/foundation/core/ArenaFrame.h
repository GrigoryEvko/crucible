#pragma once

// The frame of an arena of a family tag: a store of a link proves at compile
// time that its target is in the arena of its holder.
//
//   with_arena_frame(arena, body)   body takes ArenaFrame<Family, Fresh>&, a
//                                   frame on the arena with the scope brand
//                                   Fresh of the call site
//   with_arena_frame(std::move(box), body)
//                                   the same frame on the arena of a Box.  The
//                                   door gives the Box back
//   frame.make<T>(alloc, args...)   one T in the arena, as a FrameRef.  A
//                                   FrameRef of a derived class converts to a
//                                   FrameRef of a base of the family
//   frame.array(alloc, count, fill), frame.build_array<T>(alloc, count, make),
//   frame.write_array<T>(alloc, count, writer)
//                                   a run in the arena, as a FrameRun
//   run.element(start)              the FrameElement of one element of a run
//   run.window(start, count)        a part of a run, as a FrameRun of the same
//                                   frame
//   run.parallel(scope)             the run with the brand of a branded scope
//                                   of the same count, as a BrandedFrameRun:
//                                   one compare
//   branded.element(index)          the element at an index of the scope, as
//                                   a holder of a store: no compare
//   mint_partition_plan<Shapes...>(scope, count_of, alloc, scratch)
//                                   the counts that count_of gives for each
//                                   index of a branded scope, with the start
//                                   and the total of each PartShape, in one
//                                   pass, as a Result of a PartitionPlan and
//                                   a PartitionRefusal
//   mint_frame_partition<RunShapes<...>>(plan, runs...)
//                                   the runs cut by the plan, each by one
//                                   shape, as an Option of a FramePartition:
//                                   one compare for each run
//   partition.parts(index)          the parts of an index of the scope in each
//                                   run, as runs of the frame: no compare
//   frame.store(holder, &H::slot, value)
//                                   fills a FrameLink or a FrameRunSlot of the
//                                   holder with a value of the same frame
//   frame.clear(holder, &H::slot)   empties a FrameLink of the holder
//   frame.follow(holder, &H::slot)  the object of a FrameLink of the holder, as
//                                   a FrameRef of the frame
//   frame.store_runs<Slot, Is...>(holder, &H::slot, runs...)
//                                   fills one slot of counts of a
//                                   FrameRunSetSlot and its runs Is, and gives
//                                   StoredRuns<Is...>, an empty object
//   frame.keep_runs<Is...>(holder, &H::slot)
//                                   writes nothing, and gives StoredRuns<Is...>
//                                   for runs that stay as they are on a path
//   SetSlot::require_each_run(stored...)
//                                   stops the build unless the calls that gave
//                                   stored named each run of the set SetSlot
//   frame.seal(runs...)             the runs, sealed for a parcel
//   mint_arena_parcel(std::move(box), body)
//                                   an ArenaParcel: the Box of an arena and the
//                                   runs that a frame on it sealed
//   with_arena_frame(std::move(parcel), body)
//                                   a new frame on the arena of the parcel,
//                                   with each run of the parcel as a FrameRun
//                                   of the new frame.  The door gives the parcel
//                                   back
//   parcel.view<I>()                the elements of run I of a parcel, as const
//   parcel.retained_bytes()         the bytes of each block of the arena of a
//                                   parcel
//
// Family
//   Two arenas of one family tag share the tag (foundation/core/BumpArena.h).
//   So a Ref, a Link or an ArenaRun of the tag can name an object of any arena
//   of the family.  Two arenas of two objects of one owner class share a member
//   tag in the same way.  So an object of an arena holds none of the three with
//   the tag of its own arena (ArenaKeeps of that header), and it links to a
//   different object of the arena only through a slot.  A frame gives each object
//   that it makes the scope brand of its call site in the type: a FrameRef, a
//   FrameRun or a FrameElement.  A slot, FrameLink, FrameRunSlot or
//   FrameRunSetSlot, keeps the family form.
//   Its store is private, and ArenaFrame is its one friend, so only a store of
//   a frame fills a slot, and that store takes the holder and the value of one
//   frame.  No member of the class of a holder fills a slot.  One frame is on
//   one arena, so the target of each link of a slot is in the arena of its
//   holder, and it lives as long as the holder.  A family Ref that to() gives
//   fills no slot.  A slot has no public store, so a class shows its slots as
//   public members.  A slot befriends the class template ArenaFrame, and the
//   rule specialization-home refuses an explicit specialization of it outside
//   this header, so no specialization reaches the store of a slot.
//
// Scope brand
//   Each call site of a door gives its frame a brand of its own
//   (CRUCIBLE_SCOPE_BRAND of foundation/Brand.h), and no caller names it.  The
//   gate LeavesScope, the return type scope_result_t of foundation/core/
//   ScopeMint.h and the rule brand-escape keep a value that names the brand in
//   its frame: no result of a body, no member and no object of static storage
//   holds one.  So
//   a class holds a FrameRef, a FrameRun or a FrameElement only when its
//   template arguments give the brand, as FramePartition does, and no object
//   of an arena holds one.  weaken() gives the family form of
//   a FrameRef or a FrameRun for a read or for a result, and no door gives the
//   brand back.  Two frames on one arena are two proofs of the same fact, so a
//   frame in a frame on one arena is sound.  A call site that runs two times,
//   in a loop or in a recursion, gives its two frames one brand.  That is sound
//   too: no value of the brand outlives the call of its door, so no value of the
//   first run reaches a store of the second.
//
// Parcel
//   A frame lives in one call, and a callee in a source file cannot name its
//   brand.  A build that crosses the stages of a pipeline seals its runs into
//   a parcel: mint_arena_parcel takes the Box of the arena by move, its body
//   makes the runs in a frame on the Box, and the body gives frame.seal(runs).
//   The seal names the brand of that frame, and the mint takes only a seal of
//   its own frame.  So each run of a parcel is in the arena of its Box.  The
//   parcel moves with the Box, and with_arena_frame of a parcel opens a new
//   frame on the same Box and gives each run as a FrameRun of the new frame.
//   The proof is in the type of the parcel, so no door tests an address.
//
// Cost
//   A FrameRef and a FrameElement are one address, a FrameRun is the run, and
//   a store writes the family form of its value.  The brands are types, so the
//   checks cost no instruction.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Link.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/RunSet.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/reflect/TypeList.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

template <class Family, class Fresh>
class ArenaFrame;

template <class Family, class... Ts>
class ArenaParcel;

// The one builder of a frame and of a parcel (the doors below).
class ArenaFrameDoor;

// A slot of a link: one object of the family, or no object, as a Link is.
// Its reads are the reads of a Link, and only a frame fills it (the family).
// An empty slot states the absence of its object, and option() gives that
// absence as an Option for a match.  A slot does not copy or move, because a
// copy would carry its link into an object of a different arena with no store
// of a frame.  Each slot of this header states filled_by_frame{} of
// foundation/core/TypeParts.h, so the store check of a body reads no borrow of
// a slot as a borrow slot, and the check file of this header pins the doors.
template <RefTarget T, ::foundation::brand::IsBrand Family>
class[[= ::foundation::transfer::refers_deep{^^T}]][[= detail::names_owner_second{}]][[= filled_by_frame{}]]
    FrameLink final {
public:
    constexpr FrameLink() noexcept = default;
    FrameLink(FrameLink const&) = delete("a slot takes a link only through a store of a frame");
    FrameLink& operator=(FrameLink const&) = delete("a slot takes a link only through a store of a frame");
    constexpr ~FrameLink() = default;

    [[nodiscard]] constexpr bool is_some() const noexcept { return link_.is_some(); }
    [[nodiscard]] constexpr bool is_none() const noexcept { return link_.is_none(); }

    // The slot as an Option of a Ref.  A const slot gives a Ref of const.
    [[nodiscard]] constexpr Option<Ref<T, Family>> option() & noexcept { return link_.option(); }
    [[nodiscard]] constexpr Option<Ref<T const, Family>> option() const& noexcept { return link_.option(); }

    // The Ref, or the end of the process with the reason why.
    [[nodiscard]] constexpr Ref<T, Family> expect(Fmt<> why) & noexcept { return link_.expect(why); }
    [[nodiscard]] constexpr Ref<T const, Family> expect(Fmt<> why) const& noexcept { return link_.expect(why); }

    // One pass over the object, or no pass.  A const slot gives a Ref of const.
    [[nodiscard]] constexpr LinkCursor<T, Family> begin() & noexcept { return link_.begin(); }
    [[nodiscard]] constexpr LinkCursor<T, Family> end() & noexcept { return link_.end(); }
    [[nodiscard]] constexpr LinkCursor<T const, Family> begin() const& noexcept { return link_.begin(); }
    [[nodiscard]] constexpr LinkCursor<T const, Family> end() const& noexcept { return link_.end(); }

    // on_some with the Ref, or on_none, as match of a Link.  A const slot gives
    // on_some a Ref of const.  The constraint is the call of the match of the
    // Link, so arms that a match of a Link refuses make no candidate here, and
    // a requires test of such arms gives false.  The deduced result type of
    // the forward would else read the refused call in the body, and stop the
    // build.
    template <class OnSome, class OnNone>
        requires requires(Link<T, Family>& link, OnSome&& on_some, OnNone&& on_none) {
            link.match(static_cast<OnSome&&>(on_some), static_cast<OnNone&&>(on_none));
        }
    constexpr auto match(OnSome&& on_some, OnNone&& on_none) & {
        return link_.match(static_cast<OnSome&&>(on_some), static_cast<OnNone&&>(on_none));
    }
    template <class OnSome, class OnNone>
        requires requires(Link<T, Family> const& link, OnSome&& on_some, OnNone&& on_none) {
            link.match(static_cast<OnSome&&>(on_some), static_cast<OnNone&&>(on_none));
        }
    constexpr auto match(OnSome&& on_some, OnNone&& on_none) const& {
        return link_.match(static_cast<OnSome&&>(on_some), static_cast<OnNone&&>(on_none));
    }

    // True when the slot holds an object and holds gives true for its Ref of
    // const, as is_some_and of a Link.
    template <class Holds>
    [[nodiscard]] constexpr bool is_some_and(Holds&& holds) const {
        return link_.is_some_and(static_cast<Holds&&>(holds));
    }

private:
    template <class FrameFamily, class Fresh>
    friend class ArenaFrame;

    // The store of a frame (the family).
    constexpr void set_(Option<Ref<T, Family>> target) noexcept { link_ = Link<T, Family>{target}; }

    Link<T, Family> link_{};
};

// A slot of a run of the family: the run, or the empty run.  Its reads are
// the reads of an ArenaRun, and only a frame fills it, as for FrameLink.
template <ViewElement T, ::foundation::brand::IsBrand Family>
class[[= ::foundation::transfer::refers_deep{^^T}]][[= detail::names_owner_second{}]][[= filled_by_frame{}]]
    FrameRunSlot final {
public:
    constexpr FrameRunSlot() noexcept = default;
    FrameRunSlot(FrameRunSlot const&) = delete("a slot takes a run only through a store of a frame");
    FrameRunSlot& operator=(FrameRunSlot const&) = delete("a slot takes a run only through a store of a frame");
    constexpr ~FrameRunSlot() = default;

    // The elements of the run, as const from a const slot.
    [[nodiscard]] constexpr View<T> view() & noexcept { return run_.view(); }
    [[nodiscard]] constexpr View<T const> view() const& noexcept { return run_.view(); }
    void view() const&& = delete("a View of a temporary slot outlives the name of the slot: name the slot first");

    // The count of the elements.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }

    // The count elements from start, as a run of the family, or no run when
    // they do not fit, as window of an ArenaRun.  A const slot gives a run of
    // const elements.
    [[nodiscard]] constexpr auto window(RunStart start, ElementCount count) & noexcept {
        return run_.window(start, count);
    }
    [[nodiscard]] constexpr auto window(RunStart start, ElementCount count) const& noexcept {
        return run_.window(start, count);
    }

private:
    template <class FrameFamily, class Fresh>
    friend class ArenaFrame;

    // The store of a frame (the family).
    constexpr void set_(ArenaRun<T, Family> run) noexcept { run_ = run; }

    ArenaRun<T, Family> run_{};
};

// The indexes of the runs of a set that one store of a frame filled, as a fact of the
// type, or of the runs that keep_runs named.  Only the two make the object, and the
// object is empty.  It names no holder, so a code that fills many holders gives the
// objects of one holder to one call of require_each_run.
template <std::size_t... Is>
class StoredRuns final {
    template <class FrameFamily, class Fresh>
    friend class ArenaFrame;

    explicit constexpr StoredRuns() noexcept = default;

    // The seal makes the class no image of bytes, so no byte route builds one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail {

template <class Stored>
inline constexpr bool is_stored_runs_ = false;
template <std::size_t... Is>
inline constexpr bool is_stored_runs_<StoredRuns<Is...>> = true;

template <std::size_t I, class Stored>
inline constexpr bool stores_run_ = false;
template <std::size_t I, std::size_t... Is>
inline constexpr bool stores_run_<I, StoredRuns<Is...>> = ((I == Is) || ...);

// True when one of the stores filled the run at the index I.
template <std::size_t I, class... Stored>
inline constexpr bool has_store_ = (stores_run_<I, Stored> || ...);

// The first of the runs that no store filled, or the count of the runs.
template <class... Stored, std::size_t... Positions>
[[nodiscard]] consteval std::size_t first_run_with_no_store_(std::index_sequence<Positions...> /*runs*/) noexcept {
    std::size_t filled = 0;
    static_cast<void>(((has_store_<Positions, Stored...> && ++filled != 0) && ...));
    return filled;
}

}  // namespace detail

// A slot of a set of runs of the family (foundation/core/RunSet.h): a table of
// counts and the first element of each run.  Its reads are the reads of the
// ArenaRunSet, and only a frame fills it, as for FrameLink: frame.store_runs
// sets the count of one slot of counts and each run of that slot together.
template <UnsignedInteger Count, ::foundation::brand::IsFreshBrand Family, class... Runs>
    requires detail::RunsOfSet<Runs...>
class[[= detail::names_owner_second{}]][[= filled_by_frame{}]] FrameRunSetSlot final {
public:
    constexpr FrameRunSetSlot() noexcept = default;
    FrameRunSetSlot(FrameRunSetSlot const&) = delete("a slot takes its runs only through a store of a frame");
    FrameRunSetSlot&
    operator=(FrameRunSetSlot const&) = delete("a slot takes its runs only through a store of a frame");
    constexpr ~FrameRunSetSlot() = default;

    // What the slot borrows, for the payload walk of
    // fixy/concurrent/PayloadRow.h: the value_type of its set, which names
    // each element type of the set.
    using value_type = typename ArenaRunSet<Count, Family, Runs...>::value_type;

    // The count at the slot of counts.
    template <std::size_t Slot>
    [[nodiscard]] constexpr Count count() const noexcept {
        return set_.template count<Slot>();
    }

    // True when the run at index I holds the count of its slot.
    template <std::size_t I>
    [[nodiscard]] constexpr bool has_run() const noexcept {
        return set_.template has_run<I>();
    }

    // The run at index I, as a View of const elements.
    template <std::size_t I>
    [[nodiscard]] constexpr auto view() const& noexcept {
        return set_.template view<I>();
    }
    template <std::size_t I>
    void view() const&& = delete("a View of a temporary slot dangles when the owner of its runs ends");

    // The index of each run, in the order of the set.
    [[nodiscard]] static consteval auto indexes() noexcept { return ArenaRunSet<Count, Family, Runs...>::indexes(); }

    // Stops the build unless the calls that gave the objects named each run of the set.
    // So a run that a person adds to the set stops the build at each call, until a store
    // fills it or keep_runs names it.  The error compares the index of the run with the
    // count of the runs.
    template <class... Stored>
        requires(detail::is_stored_runs_<Stored> && ...)
    [[gnu::always_inline]] static constexpr void require_each_run(Stored const&... /*stored*/) noexcept {
        static_assert(detail::first_run_with_no_store_<Stored...>(std::index_sequence_for<Runs...>{})
                          == sizeof...(Runs),
                      "no store filled the run of the set at this index");
    }

private:
    template <class FrameFamily, class Fresh>
    friend class ArenaFrame;

    // The set may overlap, so the members that follow a slot of an object
    // take the bytes of pad at the end of the set, as they take them after
    // the set itself.  The slot then keeps the size of its object.
    [[no_unique_address]] ArenaRunSet<Count, Family, Runs...> set_{};
};

namespace detail {

// True when a FrameRef of Derived converts to a FrameRef of Base: Base is a
// public and unambiguous base of Derived, or that base as const, and it
// states the family as its brand_type.  So to() of the base gives a Ref of
// the family, as for a link to a base (LinkTakes below).
template <class Base, class Derived, class Family>
concept FrameUpcast =
    (!std::same_as<std::remove_cv_t<Base>, std::remove_cv_t<Derived>>)
    && std::is_convertible_v<Derived*, Base*> && requires { typename std::remove_const_t<Base>::brand_type; }
    && std::same_as<typename std::remove_const_t<Base>::brand_type, Family>;

// The family Ref of the base of the object of a family Ref.
template <class Base, class Derived, class Family>
[[nodiscard]] constexpr Ref<Base, Family> base_ref_(Ref<Derived, Family> const& derived) noexcept {
    Base& base = *derived;
    return to(base);
}

}  // namespace detail

// One object that a frame made, with the brand of the frame.  It gives the
// object, and weaken() gives the family Ref (the scope brand).
template <RefTarget T, ::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh>
class[[= ::foundation::transfer::refers{^^T}]][[= ::foundation::transfer::names_one_object{}]] FrameRef final {
public:
    // The FrameRef of a public base of the object, of the same frame
    // (detail::FrameUpcast).  The object and the frame stay the same, so the
    // FrameRef is sound.  No door converts a base to a derived class, and no
    // conversion changes the family or the frame.
    template <class Derived>
        requires detail::FrameUpcast<T, Derived, Family>
    constexpr FrameRef(FrameRef<Derived, Family, Fresh> const& derived) noexcept
        : ref_{detail::base_ref_<T>(derived.weaken())} {}

    [[nodiscard]] constexpr T& operator*() const noexcept { return *ref_; }
    [[nodiscard]] constexpr T* operator->() const noexcept { return __builtin_addressof(*ref_); }

    // The family Ref of the object, for a read or a result.
    [[nodiscard]] constexpr Ref<T, Family> weaken() const noexcept { return ref_; }

private:
    friend class ArenaFrame<Family, Fresh>;

    constexpr explicit FrameRef(Ref<T, Family> ref) noexcept : ref_{ref} {}

    Ref<T, Family> ref_;
};

template <class T, ::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh,
          ::foundation::brand::IsBrand Brand>
class BrandedFrameRun;

// One element of a run that a frame made, with the brand of the frame.  It is
// a holder of a store, as a FrameRef is.  It has no family Ref, because the
// run gives no Ref of one element, so the element is no value of a store.
template <class T, ::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh>
class[[= ::foundation::transfer::refers{^^T}]][[= ::foundation::transfer::names_one_object{}]] FrameElement final {
public:
    [[nodiscard]] constexpr T& operator*() const noexcept { return *object_; }
    [[nodiscard]] constexpr T* operator->() const noexcept { return object_; }

private:
    template <ViewElement, ::foundation::brand::IsBrand, ::foundation::brand::IsBrand>
    friend class FrameRun;
    template <class, ::foundation::brand::IsBrand, ::foundation::brand::IsBrand, ::foundation::brand::IsBrand>
    friend class BrandedFrameRun;

    constexpr explicit FrameElement(T& object) noexcept : object_{__builtin_addressof(object)} {}

    T* object_ = nullptr;
    // The seal makes the class no image of bytes, so no byte route builds one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A run that a frame made, with the brand of the frame.  weaken() gives the
// family run (the scope brand), and element() gives one element as a holder of
// a store.  It copies as its ArenaRun does: a run of elements that are not
// const only from a run that is not const, and a run of const elements also
// from a const run.  It names T as its target, as the ArenaRun does.
template <ViewElement T, ::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh>
class[[= ::foundation::transfer::refers_deep{^^T}]] FrameRun final {
public:
    // The run of the same elements as const, of the same frame.
    template <class Writable>
        requires std::same_as<Writable const, T> && (!std::same_as<Writable, T>)
    constexpr FrameRun(FrameRun<Writable, Family, Fresh> const& other) noexcept : run_{other.run_} {}

    [[nodiscard]] constexpr View<T> view() & noexcept { return run_.view(); }
    [[nodiscard]] constexpr View<T const> view() const& noexcept { return run_.view(); }
    void view() const&& = delete("a View of a temporary run outlives the name of the run: name the run first");

    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }

    // The family run, for a read, a result or a seal.  A const run gives a
    // run of const elements: the conversion of a const ArenaRun, or the copy
    // of a const ArenaRun of const elements.
    [[nodiscard]] constexpr ArenaRun<T, Family> weaken() & noexcept { return run_; }
    [[nodiscard]] constexpr ArenaRun<T const, Family> weaken() const& noexcept {
        return ArenaRun<T const, Family>{run_};
    }

    // The element at start, or no value at or past the count.  A build loop
    // takes an element for each store, so the door always inlines.
    // Complexity: one compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Option<FrameElement<T, Family, Fresh>> element(RunStart start) noexcept {
        using Element = FrameElement<T, Family, Fresh>;
        auto const found = run_.view().get(start.value().raw());
        return found.match([](auto const& object) noexcept { return Option<Element>::some(Element{*object}); },
                           []() noexcept { return Option<Element>{}; });
    }

    // The count elements from start, as a run of this frame, or no run when
    // they do not fit in this run (window of an ArenaRun).  A window holds
    // elements of this run, so it is in the arena of the frame too.  A const
    // run gives a run of const elements.  The result is an Option<FrameRun>,
    // which the class cannot name before it is complete.  A build loop takes
    // windows for each store, so the door always inlines.  Complexity: one
    // compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr auto window(RunStart start, ElementCount count) & noexcept {
        CRUCIBLE_LET_ELSE(part, run_.window(start, count), Option<FrameRun>{});
        return Option<FrameRun>::some(FrameRun{part});
    }
    [[nodiscard]] CRUCIBLE_INLINE constexpr auto window(RunStart start, ElementCount count) const& noexcept {
        using ConstRun = FrameRun<T const, Family, Fresh>;
        CRUCIBLE_LET_ELSE(part, run_.window(start, count), Option<ConstRun>{});
        return Option<ConstRun>::some(ConstRun{part});
    }

    // This run with the brand of a branded scope (foundation/core/Branded.h),
    // or no value when the count of the run is not the count of the scope:
    // one compare, as parallel of a BrandedView.  Then each index of the scope
    // names an element of this run with no check.  A loop over the indices of
    // a scope takes the holder of each element in this way.
    template <class U, ::foundation::brand::IsBrand Brand>
    [[nodiscard]] CRUCIBLE_INLINE constexpr Option<BrandedFrameRun<T, Family, Fresh, Brand>>
    parallel(BrandedView<U, Brand> const& scope) & noexcept {
        using Branded = BrandedFrameRun<T, Family, Fresh, Brand>;
        auto const elements = scope.parallel(run_.view());
        return elements.match(
            [](BrandedView<T, Brand> const& found) noexcept { return Option<Branded>::some(Branded{found}); },
            []() noexcept { return Option<Branded>{}; });
    }

private:
    friend class ArenaFrame<Family, Fresh>;
    friend class ArenaFrameDoor;
    template <ViewElement, ::foundation::brand::IsBrand, ::foundation::brand::IsBrand>
    friend class FrameRun;

    constexpr explicit FrameRun(ArenaRun<T, Family> run) noexcept : run_{run} {}

    ArenaRun<T, Family> run_{};
};

// A run of a frame with the brand of a branded scope (foundation/core/
// Branded.h): its count is the count of the scope, so each index of the scope
// names an element of the run with no check.  parallel() of a FrameRun makes
// one with one compare.  It names the brand of the scope, so it stays in the
// scope.
template <class T, ::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh,
          ::foundation::brand::IsBrand Brand>
class[[= ::foundation::transfer::refers_deep{^^T}]] BrandedFrameRun final {
public:
    // The element at the index, as a holder of a store of the frame.  The
    // index is below the count of the scope, which is the count of the run.
    // Complexity: no compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr FrameElement<T, Family, Fresh>
    element(BrandedIndex<Brand> index) const noexcept {
        return FrameElement<T, Family, Fresh>{elements_.at(index)};
    }

private:
    template <ViewElement, ::foundation::brand::IsBrand, ::foundation::brand::IsBrand>
    friend class FrameRun;

    constexpr explicit BrandedFrameRun(BrandedView<T, Brand> elements) noexcept : elements_{elements} {}

    BrandedView<T, Brand> elements_;
};

// The positions of the counts of an index that cut one run of a partition, in
// order: the shape of the parts of the run.  A shape <1, 2> cuts the part of
// the count at position 1 and then the part of the count at position 2 from
// the run, for each index.
template <std::size_t... Positions>
    requires(sizeof...(Positions) > 0)
struct PartShape final {};

// The shape of each run of a frame partition, as its position among the
// shapes of the plan, in the order of the runs.
template <std::size_t... ShapeOfRun>
    requires(sizeof...(ShapeOfRun) > 0)
struct RunShapes final {};

namespace detail {

// The count of the counts of each index that the counter of a plan gives
// (PartitionPlan below): one for an ElementCount, and the count of the
// elements of a Record of more than one ElementCount.  Each other type gives
// zero, which no plan takes.
template <class Counts>
inline constexpr std::size_t count_width_v_ = 0;
template <>
inline constexpr std::size_t count_width_v_<ElementCount> = 1;
template <class... Counts>
    requires(sizeof...(Counts) > 1 && (std::same_as<Counts, ElementCount> && ...))
inline constexpr std::size_t count_width_v_<Record<Counts...>> = sizeof...(Counts);

// The count of the counts of each index that the counter CountOf gives for an
// index of the scope Scope.
template <class CountOf, class Scope>
inline constexpr std::size_t count_width_of_ =
    count_width_v_<std::remove_cvref_t<::foundation::linear::lent_result_t<CountOf const&, BrandedIndex<Scope>>>>;

// True when Shape is a PartShape whose positions are each below Width.
template <class Shape, std::size_t Width>
inline constexpr bool is_shape_within_ = false;
template <std::size_t... Positions, std::size_t Width>
inline constexpr bool is_shape_within_<PartShape<Positions...>, Width> = ((Positions < Width) && ...);

// True when the runs of RunShapes are Runs runs, and each names a shape of
// the Shapes shapes of a plan.
template <class Shapes, std::size_t ShapeCount, std::size_t Runs>
inline constexpr bool fits_shapes_ = false;
template <std::size_t... ShapeOfRun, std::size_t ShapeCount, std::size_t Runs>
inline constexpr bool fits_shapes_<RunShapes<ShapeOfRun...>, ShapeCount, Runs> =
    sizeof...(ShapeOfRun) == Runs && ((ShapeOfRun < ShapeCount) && ...);

// The count of the parts of a shape.
template <class Shape>
inline constexpr std::size_t shape_parts_v_ = 0;
template <std::size_t... Positions>
inline constexpr std::size_t shape_parts_v_<PartShape<Positions...>> = sizeof...(Positions);

}  // namespace detail

// The arguments of mint_partition_plan: a counter that gives, with no throw,
// the counts of each index of the scope Scope as one ElementCount or as a
// Record of more than one ElementCount, and that passes the gates of a body
// (FrameGates of foundation/core/DoorGates.h), because the mint calls it for
// each index; one shape or more, each of the positions of those counts; the
// allocation capability; and a scratch arena whose array holds the plan.
template <class CountOf, class Scope, class Marker, class Scratch, class... Shapes>
concept CanMintPartitionPlan =
    ::foundation::brand::IsBrand<Scope> && ::foundation::linear::LentNothrowCall<CountOf const&, BrandedIndex<Scope>>
    && (detail::count_width_of_<CountOf, Scope> > 0) && (sizeof...(Shapes) > 0)
    && (detail::is_shape_within_<Shapes, detail::count_width_of_<CountOf, Scope>> && ...)
    && FrameGates<CountOf> && AllocationCapability<Marker>
    && requires(Scratch& scratch, Marker allocation) { scratch.array(allocation, std::size_t{1}, std::size_t{0}); };

template <::foundation::brand::IsBrand Scope, std::size_t Width, class... Shapes>
    requires(Width > 0 && sizeof...(Shapes) > 0 && (detail::is_shape_within_<Shapes, Width> && ...))
class PartitionPlan;

namespace detail {

// The count of the shapes of a PartitionPlan, and zero for each other type.
template <class Plan>
inline constexpr std::size_t plan_shape_count_ = 0;
template <class Scope, std::size_t Width, class... Shapes>
inline constexpr std::size_t plan_shape_count_<PartitionPlan<Scope, Width, Shapes...>> = sizeof...(Shapes);

}  // namespace detail

// The arguments of mint_frame_partition: a PartitionPlan, the shape of each
// run as a RunShapes that names one shape of the plan for each run, and the
// count of the runs.
template <class Plan, class Shapes, std::size_t Runs>
concept CanMintFramePartition =
    (detail::plan_shape_count_<Plan> > 0) && detail::fits_shapes_<Shapes, detail::plan_shape_count_<Plan>, Runs>;

template <class Family, class Fresh, class Plan, class Shapes, class... Ts>
class FramePartition;

// Why mint_partition_plan gives no plan.
enum class PartitionRefusal : std::uint8_t {
    // The words of the plan pass the largest View.
    RowsPastTheView,
    // The scratch is an epoch that refuses the run of the words: it passes the budget, or the
    // host gives no page for it (Epoch::commit_refusal of foundation/alloc/EpochArena.h).
    ScratchFull,
};

// The two mints of a partition (the definitions below).  The classes name
// them as friends, so these declarations stand before the classes.
template <class... Shapes, class U, ::foundation::brand::IsBrand Scope, class CountOf, class Marker, class Scratch>
    requires CanMintPartitionPlan<CountOf, Scope, Marker, Scratch, Shapes...>
[[nodiscard]] Result<PartitionPlan<Scope, detail::count_width_of_<CountOf, Scope>, Shapes...>, PartitionRefusal>
mint_partition_plan(BrandedView<U, Scope> const& scope, CountOf const& count_of, Marker allocation,
                    Scratch& scratch CRUCIBLE_LIFETIMEBOUND) noexcept;

template <class Shapes, class Plan, ViewElement... Ts, ::foundation::brand::IsBrand Family,
          ::foundation::brand::IsBrand Fresh>
    requires CanMintFramePartition<Plan, Shapes, sizeof...(Ts)>
[[nodiscard]] Option<FramePartition<Family, Fresh, Plan, Shapes, Ts...>>
mint_frame_partition(Plan const& plan, FrameRun<Ts, Family, Fresh>... runs) noexcept;

// The plan of a partition: the counts of each index of a branded scope, kept
// one time, and for each shape the start of the parts of each index and the
// total of the counts of the shape.  mint_partition_plan writes it in one pass
// over the scope, in a run of a scratch arena: for each index, Width counts
// and then one start for each shape.  The sums saturate, so a total that
// passes the largest std::size_t stays there, and it is never the count of a
// run.  The plan names the brand of the scope, so it stays in the scope, and
// it reads its words while the scratch arena lives (CRUCIBLE_LIFETIMEBOUND of
// the mint).  A plan copies, and each copy reads the same words.
template <::foundation::brand::IsBrand Scope, std::size_t Width, class... Shapes>
    requires(Width > 0 && sizeof...(Shapes) > 0 && (detail::is_shape_within_<Shapes, Width> && ...))
class PartitionPlan final {
public:
    // The words of one index: Width counts, then one start for each shape.
    static constexpr std::size_t row_words = Width + sizeof...(Shapes);

private:
    template <class... OtherShapes, class U, ::foundation::brand::IsBrand OtherScope, class CountOf, class Marker,
              class Scratch>
        requires CanMintPartitionPlan<CountOf, OtherScope, Marker, Scratch, OtherShapes...>
    friend Result<PartitionPlan<OtherScope, detail::count_width_of_<CountOf, OtherScope>, OtherShapes...>,
                  PartitionRefusal>
    mint_partition_plan(BrandedView<U, OtherScope> const& scope, CountOf const& count_of, Marker allocation,
                        Scratch& scratch) noexcept;
    template <class RunShapeList, class Plan, ViewElement... Ts, ::foundation::brand::IsBrand Family,
              ::foundation::brand::IsBrand Fresh>
        requires CanMintFramePartition<Plan, RunShapeList, sizeof...(Ts)>
    friend Option<FramePartition<Family, Fresh, Plan, RunShapeList, Ts...>>
    mint_frame_partition(Plan const& plan, FrameRun<Ts, Family, Fresh>... runs) noexcept;

    constexpr PartitionPlan(View<std::size_t const> rows, FixedArray<std::size_t, sizeof...(Shapes)> totals) noexcept
        : rows_{rows}, totals_{totals} {}

    View<std::size_t const> rows_;
    FixedArray<std::size_t, sizeof...(Shapes)> totals_;
};

// A partition of runs of a frame: the parts of each index of a branded scope
// in each run, by the plan of the scope.  Each run takes the parts of one
// shape of the plan (Shapes), in the order of the indexes, and the parts of
// one index in the order of the shape.  mint_frame_partition checks one time
// that each run holds the total of its shape.  So each part is a window of its
// run with no Option and no check.  The partition names the brand of the frame
// and of the scope, so it stays in the two of them.
//
// Cost: parts(index) reads the counts and the starts of one index, one load
// each, for each run at one time.  So two runs that take one count get parts
// of one size, and a check that compares those sizes folds.  The window of a
// part has no compare in Release.
template <::foundation::brand::IsBrand Family, ::foundation::brand::IsBrand Fresh, ::foundation::brand::IsBrand Scope,
          std::size_t Width, class... Shapes, std::size_t... ShapeOfRun, ViewElement... Ts>
class FramePartition<Family, Fresh, PartitionPlan<Scope, Width, Shapes...>, RunShapes<ShapeOfRun...>, Ts...> final {
    using Plan = PartitionPlan<Scope, Width, Shapes...>;

    // The shape of the run at Run.
    template <std::size_t Run>
    using shape_of_run_ = ::foundation::reflect::pack_at_t<
        ::foundation::reflect::pack_at_t<
            Run, ::foundation::reflect::Pack<std::integral_constant<std::size_t, ShapeOfRun>...>>::value,
        ::foundation::reflect::Pack<Shapes...>>;

public:
    // The parts of one index: for each run, the runs of its shape.
    using Parts =
        Record<SplitParts<FrameRun<Ts, Family, Fresh>, detail::shape_parts_v_<::foundation::reflect::pack_at_t<
                                                           ShapeOfRun, ::foundation::reflect::Pack<Shapes...>>>>...>;

    // The parts of the index in each run, in the order of the runs.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Parts parts(BrandedIndex<Scope> index) & noexcept {
        std::size_t const* const row = first_of_(detail::BaseLayerRead{}, rows_) + index.raw() * Plan::row_words;
        return parts_of_(row, std::index_sequence_for<Ts...>{});
    }

private:
    template <class RunShapeList, class OtherPlan, ViewElement... Us, ::foundation::brand::IsBrand OtherFamily,
              ::foundation::brand::IsBrand OtherFresh>
        requires CanMintFramePartition<OtherPlan, RunShapeList, sizeof...(Us)>
    friend Option<FramePartition<OtherFamily, OtherFresh, OtherPlan, RunShapeList, Us...>>
    mint_frame_partition(OtherPlan const& plan, FrameRun<Us, OtherFamily, OtherFresh>... runs) noexcept;

    constexpr FramePartition(View<std::size_t const> rows, Record<FrameRun<Ts, Family, Fresh>...> runs) noexcept
        : rows_{rows}, runs_{runs} {}

    // The point that the mint proves unreachable: a window of a part that
    // does not fit in its run.
    template <class Run>
    [[noreturn]] static Run unproven_part_() noexcept {
        assume_unreachable();
    }

    // The window of count elements of run from offset, and offset past it.
    // The plan wrote starts that do not decrease and counts whose sums are
    // the starts of the next index, and the mint checked that the total of the
    // shape is the count of the run.  So the window fits, and its none arm is
    // the point that the mint proves unreachable: the optimizer removes the
    // compare of the window.
    template <class Element>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr FrameRun<Element, Family, Fresh>
    take_part_(FrameRun<Element, Family, Fresh>& run, std::size_t& offset, std::size_t count) noexcept {
        std::size_t const start = offset;
        offset = start + count;
        CRUCIBLE_LET_ELSE(part, run.window(RunStart{ElementCount{start}}, ElementCount{count}),
                          unproven_part_<FrameRun<Element, Family, Fresh>>());
        return part;
    }

    // The parts of the run at Run for the row of one index, by the positions
    // of its shape.  The braces take the parts in their order.
    template <std::size_t Run, std::size_t... Positions>
    [[nodiscard]] CRUCIBLE_INLINE constexpr auto run_parts_(std::size_t const* row,
                                                            PartShape<Positions...> /*shape*/) noexcept {
        using Element = ::foundation::reflect::pack_at_t<Run, ::foundation::reflect::Pack<Ts...>>;
        constexpr std::size_t shape = ::foundation::reflect::pack_at_t<
            Run, ::foundation::reflect::Pack<std::integral_constant<std::size_t, ShapeOfRun>...>>::value;
        std::size_t offset = row[Width + shape];
        FrameRun<Element, Family, Fresh>& run = runs_.at(index<Run>());
        return SplitParts<FrameRun<Element, Family, Fresh>, sizeof...(Positions)>{
            take_part_(run, offset, row[Positions])...};
    }

    // The parts of each run for the row of one index.  A member with the
    // order as its argument, and no lambda, so the door inlines into a build
    // loop.
    template <std::size_t... Runs>
    [[nodiscard]] CRUCIBLE_INLINE constexpr Parts parts_of_(std::size_t const* row,
                                                            std::index_sequence<Runs...> /*order*/) noexcept {
        return Parts{run_parts_<Runs>(row, shape_of_run_<Runs>{})...};
    }

    View<std::size_t const> rows_;
    Record<FrameRun<Ts, Family, Fresh>...> runs_;
};

namespace detail {

// The count at Position of the counts of one index.
template <std::size_t Position>
    requires(Position == 0)
[[nodiscard]] CRUCIBLE_INLINE constexpr std::size_t count_at_(ElementCount count) noexcept {
    return count.raw();
}
template <std::size_t Position, class... Counts>
[[nodiscard]] CRUCIBLE_INLINE constexpr std::size_t count_at_(Record<Counts...> const& counts) noexcept {
    return counts.at(index<Position>()).raw();
}

// The sum of the counts of a shape in the row of one index, which saturates.
template <std::size_t... Positions>
[[nodiscard]] CRUCIBLE_INLINE constexpr std::size_t shape_sum_(std::size_t const* row,
                                                               PartShape<Positions...> /*shape*/) noexcept {
    std::size_t sum = 0;
    ((sum = saturating_add(sum, row[Positions])), ...);
    return sum;
}

// True when each run holds the total of its shape: one compare for each run.
template <std::size_t ShapeCount, std::size_t... ShapeOfRun, class... Runs>
[[nodiscard]] constexpr bool plan_fits_runs_(FixedArray<std::size_t, ShapeCount> const& totals,
                                             RunShapes<ShapeOfRun...> /*shapes*/, Runs const&... runs) noexcept {
    return ((runs.size() == totals.at(index<ShapeOfRun>())) && ...);
}

// Writes the row of one index: the Width counts, and then for each shape its
// total so far as the start of the index, and adds the sum of the counts of
// the shape to its total.  Members with the order as their argument, and no
// lambda, so the writer inlines into the pass of the mint.
template <class... Shapes, class Counts, std::size_t... Positions, std::size_t... Starts>
CRUCIBLE_INLINE constexpr void
write_plan_row_(Counts const& counts, std::size_t* row, FixedArray<std::size_t, sizeof...(Shapes)>& totals,
                std::index_sequence<Positions...> /*counts*/, std::index_sequence<Starts...> /*shapes*/) noexcept {
    ((row[Positions] = count_at_<Positions>(counts)), ...);
    constexpr std::size_t width = sizeof...(Positions);
    ((row[width + Starts] = totals.at(index<Starts>()),
      totals.set(index<Starts>(), saturating_add(totals.at(index<Starts>()), shape_sum_(row, Shapes{})))),
     ...);
}

// The run of a spend of a scratch arena: the run of a BumpArena as it is, and
// the run of a Result that an epoch gives, which the caller found.
template <class Spend>
[[nodiscard]] CRUCIBLE_INLINE constexpr auto spent_run_(Spend&& spend) noexcept {
    if constexpr (requires { spend.is_err(); }) {
        return static_cast<Spend&&>(spend).expect("the mint of the plan found the run of the scratch");
    } else {
        return static_cast<Spend&&>(spend);
    }
}

}  // namespace detail

// The plan of the counts that count_of gives for each index of scope, with
// the starts and the totals of each shape of Shapes, or the refusal: the plan
// does not fit in a View (RowsPastTheView), or the scratch is an epoch that
// refuses the run of the plan (ScratchFull).  The mint calls count_of
// one time for each index, in the order of the indexes, so a pass that the
// caller makes over the scope can be the body of count_of.  The explicit
// arguments are the shapes, so no caller names the brand of the scope.  A
// refusal calls count_of no time.  Complexity: one call of count_of for each
// index, O((Width + shapes) * count).
template <class... Shapes, class U, ::foundation::brand::IsBrand Scope, class CountOf, class Marker, class Scratch>
    requires CanMintPartitionPlan<CountOf, Scope, Marker, Scratch, Shapes...>
[[nodiscard]] Result<PartitionPlan<Scope, detail::count_width_of_<CountOf, Scope>, Shapes...>, PartitionRefusal>
mint_partition_plan(BrandedView<U, Scope> const& scope, CountOf const& count_of, Marker allocation,
                    Scratch& scratch CRUCIBLE_LIFETIMEBOUND) noexcept {
    constexpr std::size_t width = detail::count_width_of_<CountOf, Scope>;
    using Plan = PartitionPlan<Scope, width, Shapes...>;
    std::size_t const count = scope.size();
    if (count > max_view_count(sizeof(std::size_t)) / Plan::row_words) return err(PartitionRefusal::RowsPastTheView);
    auto rows_spend = scratch.array(allocation, count * Plan::row_words, std::size_t{0});
    if constexpr (requires { rows_spend.is_err(); }) {
        if (rows_spend.is_err()) [[unlikely]] {
            return err(PartitionRefusal::ScratchFull);
        }
    }
    auto rows_run = detail::spent_run_(static_cast<decltype(rows_spend)&&>(rows_spend));
    View<std::size_t> const rows = rows_run.view();
    std::size_t* row = first_of_(detail::BaseLayerRead{}, rows);
    FixedArray<std::size_t, sizeof...(Shapes)> totals{};
    for (BrandedIndex<Scope> const index : scope.indices()) {
        detail::write_plan_row_<Shapes...>(::foundation::linear::call_lent(count_of, index), row, totals,
                                           std::make_index_sequence<width>{}, std::index_sequence_for<Shapes...>{});
        row += Plan::row_words;
    }
    return Plan{View<std::size_t const>{rows}, totals};
}

// A temporary scratch arena ends at the end of the statement, before the plan
// reads its words.
template <class... Shapes, class U, ::foundation::brand::IsBrand Scope, class CountOf, class Marker, class Scratch>
    requires(!std::is_lvalue_reference_v<Scratch>)
void mint_partition_plan(BrandedView<U, Scope> const& scope, CountOf const& count_of, Marker allocation,
                         Scratch&& scratch) =
    delete("the plan reads its words in the scratch arena: name the arena, so it outlives the plan");

// The partition of the runs by the plan, each run with the shape that Shapes
// names for it, or no value when a run does not hold the total of its shape:
// one compare for each run.  The runs are runs of one frame.
template <class Shapes, class Plan, ViewElement... Ts, ::foundation::brand::IsBrand Family,
          ::foundation::brand::IsBrand Fresh>
    requires CanMintFramePartition<Plan, Shapes, sizeof...(Ts)>
[[nodiscard]] Option<FramePartition<Family, Fresh, Plan, Shapes, Ts...>>
mint_frame_partition(Plan const& plan, FrameRun<Ts, Family, Fresh>... runs) noexcept {
    using Partition = FramePartition<Family, Fresh, Plan, Shapes, Ts...>;
    return detail::plan_fits_runs_(plan.totals_, Shapes{}, runs...)
             ? Option<Partition>::some(Partition{plan.rows_, Record<FrameRun<Ts, Family, Fresh>...>{runs...}})
             : Option<Partition>{};
}

// The runs that one frame sealed for a parcel (the parcel).  It names the
// brand of its frame, so it stays in the body that made it.
template <class Family, class Fresh, class... Ts>
class [[nodiscard]] ArenaSeal final {
public:
    ArenaSeal(ArenaSeal&&) noexcept = default;
    ArenaSeal(ArenaSeal const&) = delete("a seal goes to one parcel");
    ArenaSeal& operator=(ArenaSeal const&) = delete("a seal goes to one parcel");
    ArenaSeal& operator=(ArenaSeal&&) = delete("a seal goes to one parcel");

private:
    friend class ArenaFrame<Family, Fresh>;
    friend class ArenaFrameDoor;

    constexpr explicit ArenaSeal(ArenaRun<Ts, Family>... runs) noexcept : runs_{runs...} {}

    Record<ArenaRun<Ts, Family>...> runs_;
};

namespace detail {

// True for a holder of a store of the frame: a FrameRef or a FrameElement of
// the family and the brand.
template <class Holder, class Family, class Fresh>
inline constexpr bool is_frame_holder_ = false;
template <class T, class Family, class Fresh>
inline constexpr bool is_frame_holder_<FrameRef<T, Family, Fresh>, Family, Fresh> = true;
template <class T, class Family, class Fresh>
inline constexpr bool is_frame_holder_<FrameElement<T, Family, Fresh>, Family, Fresh> = true;

// The object of a holder.
template <class Holder>
using held_t_ = std::remove_reference_t<decltype(*std::declval<Holder const&>())>;

// True when a link of type Target takes an object of type Made of the family:
// the same type, the type with const, or a base that states the family as its
// brand_type, so that to() gives the Ref of the base with the family brand.
template <class Target, class Made, class Family>
concept LinkTakes = std::same_as<Target, Made> || std::same_as<Target, Made const>
                 || (std::is_base_of_v<std::remove_const_t<Target>, Made> && requires { typename Target::brand_type; }
                     && std::same_as<typename std::remove_const_t<Target>::brand_type, Family>);

// The Ref of a link of type Target to the object of a family Ref of type Made.
template <class Target, class Made, class Family>
[[nodiscard]] constexpr Ref<Target, Family> link_ref_(Ref<Made, Family> const& made) noexcept {
    if constexpr (std::same_as<Target, Made>) {
        return made;
    } else if constexpr (std::same_as<Target, Made const>) {
        return Ref<Target, Family>{made};
    } else {
        Target& base = *made;
        return to(base);
    }
}

}  // namespace detail

// A holder of a store of the frame: a FrameRef or a FrameElement of its
// family and its brand.
template <class Holder, class Family, class Fresh>
concept FrameHolder = detail::is_frame_holder_<std::remove_cvref_t<Holder>, Family, Fresh>;

// The run at index I of a set of the runs Runs has its count at the slot Slot.
template <std::size_t Slot, std::size_t I, class... Runs>
concept RunOfSlot =
    (I < sizeof...(Runs)) && (::foundation::reflect::pack_at_t<I, ::foundation::reflect::Pack<Runs...>>::slot == Slot);

// The frame of one arena of a family, with the scope brand Fresh of the call
// site of its door (the family).  Only the doors of this header build a frame,
// and the frame lives in the frame of the door.  It has no copy and no move.
template <class Family, class Fresh>
class [[nodiscard]] ArenaFrame final {
public:
    ArenaFrame(ArenaFrame const&) = delete("a frame of an arena lives in the frame of its door");
    ArenaFrame& operator=(ArenaFrame const&) = delete("a frame of an arena lives in the frame of its door");

    // One T in the arena, as a FrameRef (make of BumpArena).
    template <class T, class Marker, class... Args>
        requires ArenaMakes<T, Family, Marker, Args...> && ArenaKeeps<T, Family>
    [[nodiscard]] FrameRef<T, Family, Fresh> make(Marker allocation, Args&&... args) noexcept {
        return FrameRef<T, Family, Fresh>{arena_->template make<T>(allocation, static_cast<Args&&>(args)...)};
    }

    // A type that the arena cannot keep binds to the deleted twin of each door,
    // so the refusal names the slots of a frame (objects of an arena of
    // foundation/core/BumpArena.h).
    template <class T, class Marker, class... Args>
        requires ArenaMakes<T, Family, Marker, Args...> && (!ArenaKeeps<T, Family>)
    void make(Marker, Args&&...) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // count copies of fill, as a FrameRun (array of BumpArena).
    template <class T, class Marker>
        requires CanFillArenaArray<T, Marker> && ArenaKeeps<T, Family>
    [[nodiscard]] FrameRun<T, Family, Fresh> array(Marker allocation, std::size_t count, T const& fill) noexcept {
        return FrameRun<T, Family, Fresh>{arena_->array(allocation, count, fill)};
    }
    template <class T, class Marker>
        requires CanFillArenaArray<T, Marker> && (!ArenaKeeps<T, Family>)
    void array(Marker, std::size_t, T const&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // count elements, each the value that make gives for its position, as a
    // FrameRun (build_array of BumpArena).
    template <class T, class Marker, class Make>
        requires CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
              && ArenaKeeps<T, Family>
    [[nodiscard]] FrameRun<T, Family, Fresh> build_array(Marker allocation, ElementCount count, Make&& make) noexcept {
        ::foundation::linear::lend_kept(make);
        return FrameRun<T, Family, Fresh>{
            arena_->template build_array<T>(allocation, count, static_cast<Make&&>(make))};
    }
    template <class T, class Marker, class Make>
        requires CanBuildArenaArray<T, Marker, Make> && (!ArenaKeeps<T, Family>)
    void build_array(Marker, ElementCount, Make&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // count elements with no fill, that writer copies through an
    // ArenaWriteLease, each one time, as a FrameRun (write_array of
    // BumpArena).
    template <class T, class Marker, class Writer>
        requires CanFillArenaArray<T, Marker> && ::foundation::linear::LentNothrowCall<Writer&, ArenaWriteLease<T>&>
              && ::foundation::linear::HoldsNoLinearValue<Writer> && ArenaKeeps<T, Family>
    [[nodiscard]] FrameRun<T, Family, Fresh> write_array(Marker allocation, ElementCount count,
                                                         Writer&& writer) noexcept {
        ::foundation::linear::lend_kept(writer);
        return FrameRun<T, Family, Fresh>{
            arena_->template write_array<T>(allocation, count, static_cast<Writer&&>(writer))};
    }
    template <class T, class Marker, class Writer>
        requires CanFillArenaArray<T, Marker> && ::foundation::linear::LentNothrowCall<Writer&, ArenaWriteLease<T>&>
                  && (!ArenaKeeps<T, Family>)
    void write_array(Marker, ElementCount, Writer&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // Fills the link slot of the holder with the object of value.  The two are
    // of this frame, so the object is in the arena of the holder.
    template <class Holder, class Base, class Target, class Made>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
              && detail::LinkTakes<Target, Made, Family>
    constexpr void store(Holder const& holder, FrameLink<Target, Family> Base::* slot,
                         FrameRef<Made, Family, Fresh> const& value) noexcept {
        ((*holder).*slot).set_(some(detail::link_ref_<Target>(value.weaken())));
    }

    // Fills the run slot of the holder with the run.  The two are of this
    // frame, so the run is in the arena of the holder.
    template <class Holder, class Base, class Element, class Made>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
              && (std::same_as<Element, Made> || std::same_as<Element, Made const>)
    constexpr void store(Holder const& holder, FrameRunSlot<Element, Family> Base::* slot,
                         FrameRun<Made, Family, Fresh> value) noexcept {
        FrameRun<Element, Family, Fresh> run{value};
        ((*holder).*slot).set_(run.weaken());
    }

    // Empties the link slot of the holder.
    template <class Holder, class Base, class Target>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
    constexpr void clear(Holder const& holder, FrameLink<Target, Family> Base::* slot) noexcept {
        ((*holder).*slot).set_(Option<Ref<Target, Family>>{});
    }

    // The object of the link slot of the holder, as a FrameRef of this frame,
    // or no value for an empty slot.  A walk in a frame takes each node of a
    // chain through it.  Complexity: one load.
    //
    // The proof is an induction over the steps of each frame on the arenas of
    // the family.  The claim holds two facts.  A FrameRef or a FrameElement
    // of a frame names an object in the arena of the frame.  And the object of
    // each link slot is in the arena of the holder of the slot.
    //   - A new slot is empty.  A slot has no copy, and only a store or a
    //     clear of a frame fills it.
    //   - make, array, build_array, window and element of a frame give objects
    //     of its own arena.  A parcel gives back runs that a frame on its Box
    //     sealed, and the Box holds that one arena.
    //   - A store takes a holder and a value of one frame, so both are in the
    //     arena of that frame, and the object of the slot is in the arena of
    //     its holder.
    //   - A follow takes a holder of this frame, which is in the arena of this
    //     frame.  The object of its slot is in the arena of the holder, so it
    //     is in the arena of this frame too, and the FrameRef is sound.
    // No other step makes a FrameRef or fills a slot, so each step keeps the
    // two facts.
    template <class Holder, class Base, class Target>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
    [[nodiscard]] constexpr Option<FrameRef<Target, Family, Fresh>>
    follow(Holder const& holder, FrameLink<Target, Family> Base::* slot) const noexcept {
        Option<Ref<Target, Family>> const target = ((*holder).*slot).link_.option();
        return target.match(
            [](Ref<Target, Family> const& object) noexcept {
                return Option<FrameRef<Target, Family, Fresh>>::some(FrameRef<Target, Family, Fresh>{object});
            },
            []() noexcept { return Option<FrameRef<Target, Family, Fresh>>{}; });
    }

    // Fills one slot of counts of a set of runs of the holder: the count of
    // the slot Slot takes the size of the first run, and the run at each index
    // of Is takes the run at the same position of runs.  Each index names a
    // run of the slot Slot, and each run is of this frame.  A run of another
    // size, or a size above the count type, ends the process in each build,
    // as set of the ArenaRunSet does.  The result names the runs Is, for a caller that
    // gives it to require_each_run of the set.
    template <std::size_t Slot, std::size_t... Is, class Holder, class Base, class Count, class... Runs, class... Mades>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
              && (sizeof...(Is) == sizeof...(Mades)) && (sizeof...(Is) > 0) && (RunOfSlot<Slot, Is, Runs...> && ...)
    constexpr StoredRuns<Is...> store_runs(Holder const& holder, FrameRunSetSlot<Count, Family, Runs...> Base::* slot,
                                           FrameRun<Mades, Family, Fresh>... runs) noexcept {
        using Set = ArenaRunSet<Count, Family, Runs...>;
        Set& set = ((*holder).*slot).set_;
        Record<FrameRun<Mades, Family, Fresh>...> all{runs...};
        std::size_t const size = all.at(index<0>()).size();
        set.template set_count<Slot>(
            narrow<Count>(size).expect("a run of a set holds more elements than the count type of the set holds"));
        auto const put = [&set]<std::size_t I, class Made>(FrameRun<Made, Family, Fresh>& made) noexcept {
            FrameRun<typename Set::template element_t<I>, Family, Fresh> run{made};
            set.template set<I>(run.weaken());
        };
        [&put, &all]<std::size_t... Positions>(std::index_sequence<Positions...> /*order*/) noexcept {
            (put.template operator()<Is>(all.at(index<Positions>())), ...);
        }(std::index_sequence_for<Mades...>{});
        return StoredRuns<Is...>{};
    }

    // Names the runs Is of a set of the holder that stay as they are, such as the empty
    // runs of a new object on a path with no elements for them.  The function writes
    // nothing and reads nothing.  The result is for require_each_run, as the result of
    // store_runs is, so each path of a fill answers for each run.
    template <std::size_t... Is, class Holder, class Base, class Count, class... Runs>
        requires FrameHolder<Holder, Family, Fresh> && std::is_base_of_v<Base, detail::held_t_<Holder>>
              && (sizeof...(Is) > 0) && ((Is < sizeof...(Runs)) && ...)
    [[nodiscard, gnu::always_inline]] static constexpr StoredRuns<Is...>
    keep_runs(Holder const& /*holder*/, FrameRunSetSlot<Count, Family, Runs...> Base::* /*slot*/) noexcept {
        return StoredRuns<Is...>{};
    }

    // The runs, sealed for the parcel of this frame (the parcel).
    template <class... Ts>
    [[nodiscard]] constexpr ArenaSeal<Family, Fresh, Ts...> seal(FrameRun<Ts, Family, Fresh>... runs) noexcept {
        return ArenaSeal<Family, Fresh, Ts...>{runs.weaken()...};
    }

private:
    friend class ArenaFrameDoor;

    constexpr explicit ArenaFrame(BumpArena<Family>& arena) noexcept : arena_{__builtin_addressof(arena)} {}

    BumpArena<Family>* arena_ = nullptr;
    // The seal makes the class no image of bytes, so no byte route builds one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The parcel of an arena: the Box of the arena and the runs that a frame on
// it sealed (the parcel).  Only mint_arena_parcel builds one.  The parcel moves
// with its Box, and a move moves no run.  view<I>() gives the elements of run
// I as const for a read outside a frame.
//
// The parcel owns its family tag and an object of each element type
// (by_arguments{}, rule 6 of foundation/Transfer.h).  So it holds a transfer
// property when each element type holds it, and the walk reads no member.
// The walk refuses a BumpArena, because its pointers name its blocks.  Thus
// the arena is the one part of the parcel that the walk does not ask.  The
// parcel holds the one Box of the arena, and the brand of a frame keeps each
// FrameRef in its frame.  So no object outside the parcel points into the
// arena.
//
// The walk also reads a Link, a Ref or an ArenaRun of the family in an element
// as a borrow, also when its target is in the same arena.  Thus a parcel of the
// nodes of crucible/MerkleDag.h is not SendableOwned: TraceNode, RegionNode,
// BranchNode, LoopNode, MemoryPlan and TraceEntry hold such borrows.  The four
// node classes are also not Sendable.  A walk that reads a frame slot of the
// family in a parcel as a part of the parcel gives these properties.
template <class Family, class... Ts>
class [[nodiscard]][[= ::foundation::transfer::by_arguments{}]] ArenaParcel final {
public:
    ArenaParcel(ArenaParcel&&) noexcept = default;
    ArenaParcel(ArenaParcel const&) = delete("a parcel owns its arena alone: a copy would free it two times");
    ArenaParcel&
    operator=(ArenaParcel const&) = delete("a parcel owns its arena alone: a copy would free it two times");
    ~ArenaParcel() = default;

    // The elements of run I, as const.
    template <std::size_t I>
        requires(I < sizeof...(Ts))
    [[nodiscard]] constexpr auto view() const& noexcept {
        return runs_.at(index<I>()).view();
    }
    template <std::size_t I>
    void view() const&& = delete("a View of a temporary parcel outlives its arena: name the parcel first");

    // The bytes of each block of the arena of the parcel.
    [[nodiscard]] constexpr std::size_t retained_bytes() const noexcept {
        return with_view(arena_, [](BumpArena<Family> const& arena) noexcept { return arena.retained_bytes(); });
    }

private:
    friend class ArenaFrameDoor;

    // seal_runs gives the runs of a frame on the arena in its member.
    template <class SealRuns>
    ArenaParcel(Box<BumpArena<Family>>&& arena, SealRuns&& seal_runs) noexcept
        : arena_{static_cast<Box<BumpArena<Family>>&&>(arena)},
          runs_{::foundation::linear::call_lent(static_cast<SealRuns&&>(seal_runs), *arena_)} {}

    Box<BumpArena<Family>, WithHolder> arena_;
    Record<ArenaRun<Ts, Family>...> runs_;
};

namespace detail {

// True for a seal of the frame of the family and the brand (the parcel).
template <class Sealed, class Family, class Fresh>
inline constexpr bool is_seal_of_ = false;
template <class Family, class Fresh, class... Ts>
inline constexpr bool is_seal_of_<ArenaSeal<Family, Fresh, Ts...>, Family, Fresh> = true;

// The parcel of a seal.
template <class Sealed>
struct parcel_of_;
template <class Family, class Fresh, class... Ts>
struct parcel_of_<ArenaSeal<Family, Fresh, Ts...>> {
    using type = ArenaParcel<Family, Ts...>;
};

}  // namespace detail

// A result of the body of a frame: void, or a value that is no reference and
// holds no value of the brand of the frame (LeavesScope of
// foundation/core/ScopeMint.h).  It can hold a family Ref, because the arena
// outlives the frame.
template <class Given, class Fresh>
concept ArenaFrameResult = std::is_void_v<Given> || (!std::is_reference_v<Given> && LeavesScope<Given, Fresh>);

// The body of with_arena_frame: it takes the frame by reference with no throw,
// it holds no linear value, because the door calls it and a call is no consume,
// and its result names no brand of the frame.
template <class Body, class Family, class Fresh>
concept ArenaFrameBody =
    ::foundation::linear::LentNothrowCall<Body&&, ArenaFrame<Family, Fresh>&>
    && ::foundation::linear::HoldsNoLinearValue<Body>
    && ArenaFrameResult<::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Fresh>&>, Fresh>;

// The body of mint_arena_parcel: as ArenaFrameBody, and it gives a seal of its
// own frame (the parcel).
template <class Body, class Family, class Fresh>
concept ArenaParcelBody =
    ::foundation::linear::LentNothrowCall<Body&&, ArenaFrame<Family, Fresh>&>
    && ::foundation::linear::HoldsNoLinearValue<Body>
    && detail::is_seal_of_<::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Fresh>&>, Family, Fresh>;

// The body of with_arena_frame of a parcel: it takes the frame and one FrameRun
// of each run of the parcel, as ArenaFrameBody.
template <class Body, class Family, class Fresh, class... Ts>
concept ParcelFrameBody =
    ::foundation::linear::LentNothrowCall<Body&&, ArenaFrame<Family, Fresh>&, FrameRun<Ts, Family, Fresh>&...>
    && ::foundation::linear::HoldsNoLinearValue<Body>
    && ArenaFrameResult<
        ::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Fresh>&, FrameRun<Ts, Family, Fresh>&...>,
        Fresh>;

namespace detail {

// The result of the body of a frame, and the result of the body of a frame on
// a parcel.
template <class Body, class Family, class Brand>
using arena_frame_result_t = ::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Brand>&>;
template <class Body, class Family, class Brand, class... Ts>
using parcel_frame_result_t =
    ::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Brand>&, FrameRun<Ts, Family, Brand>&...>;

// The result of a door of this header: the owner of the arena alone for a
// body that gives nothing, and else a Record of the value and the owner.
template <class Body, class Family, class Brand>
using boxed_frame_return_t = frame_return_t<arena_frame_result_t<Body, Family, Brand>, Box<BumpArena<Family>>>;
template <class Body, class Family, class Brand, class... Ts>
using parcel_frame_return_t =
    frame_return_t<parcel_frame_result_t<Body, Family, Brand, Ts...>, ArenaParcel<Family, Ts...>>;
template <class Body, class Family, class Brand>
using minted_parcel_t = typename parcel_of_<arena_frame_result_t<Body, Family, Brand>>::type;

}  // namespace detail

// The four doors of this header (the definitions below).  The door class
// ArenaFrameDoor names them as friends, so these declarations stand before it.
template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
scope_result_t<Fresh, detail::arena_frame_result_t<Body, Family, Fresh>>
with_arena_frame(BumpArena<Family>& arena CRUCIBLE_LIFETIMEBOUND, Body&& body) noexcept;

template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
[[nodiscard]] scope_result_t<Fresh, detail::boxed_frame_return_t<Body, Family, Fresh>>
with_arena_frame(Box<BumpArena<Family>>&& arena, Body&& body) noexcept;

template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ArenaParcelBody<Body, Family, Fresh>
[[nodiscard]] scope_result_t<Fresh, detail::minted_parcel_t<Body, Family, Fresh>>
mint_arena_parcel(Box<BumpArena<Family>>&& arena, Body&& body) noexcept;

template <class... Refused, class Family, class... Ts, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ParcelFrameBody<Body, Family, Fresh, Ts...>
[[nodiscard]] scope_result_t<Fresh, detail::parcel_frame_return_t<Body, Family, Fresh, Ts...>>
with_arena_frame(ArenaParcel<Family, Ts...>&& parcel, Body&& body) noexcept;

// The one builder of a frame and of a parcel.  Its members are private, and
// the four doors of this header are its friends: each door opens a frame of
// the scope brand of its own call site, on an arena that it holds, and only
// the mint seals a Box with the seal of its own frame.  A frame is a
// prvalue, so a door builds it in place by guaranteed elision.
// detail::FrameDoor (foundation/core/Frame.h) befriends it, so it reads the
// arena of the Box that such a door holds by value.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class ArenaFrameDoor final : ::foundation::NoObject<ArenaFrameDoor> {
    template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
    friend auto ::foundation::core::with_arena_frame(BumpArena<Family>& arena, Body&& body) noexcept
        -> scope_result_t<Fresh, detail::arena_frame_result_t<Body, Family, Fresh>>;
    template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
    friend auto ::foundation::core::with_arena_frame(Box<BumpArena<Family>>&& arena, Body&& body) noexcept
        -> scope_result_t<Fresh, detail::boxed_frame_return_t<Body, Family, Fresh>>;
    template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && ArenaParcelBody<Body, Family, Fresh>
    friend auto ::foundation::core::mint_arena_parcel(Box<BumpArena<Family>>&& arena, Body&& body) noexcept
        -> scope_result_t<Fresh, detail::minted_parcel_t<Body, Family, Fresh>>;
    template <class... Refused, class Family, class... Ts, class Body, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && ParcelFrameBody<Body, Family, Fresh, Ts...>
    friend auto ::foundation::core::with_arena_frame(ArenaParcel<Family, Ts...>&& parcel, Body&& body) noexcept
        -> scope_result_t<Fresh, detail::parcel_frame_return_t<Body, Family, Fresh, Ts...>>;

    template <class Family, class Fresh>
    [[nodiscard]] static ArenaFrame<Family, Fresh> open(BumpArena<Family>& arena) noexcept {
        return ArenaFrame<Family, Fresh>{arena};
    }

    // A frame on the arena of a Box.  The door that calls it holds the Box by
    // value, so no other name of the Box can end the arena while the frame is
    // open.  frame_object_ of the Box gives the arena that the Box holds, with
    // the key of the frame doors (foundation/core/Frame.h), which this door
    // takes only for the Box of such a door.
    template <class Family, class Fresh>
    [[nodiscard]] static ArenaFrame<Family, Fresh> open(Box<BumpArena<Family>>& arena) noexcept {
        return ArenaFrame<Family, Fresh>{frame_object_(detail::FrameDoor::key(), arena)};
    }

    // A frame on the arena of the Box of a parcel.
    template <class Family, class Fresh, class... Ts>
    [[nodiscard]] static ArenaFrame<Family, Fresh> open(ArenaParcel<Family, Ts...>& parcel) noexcept {
        return ArenaFrame<Family, Fresh>{frame_object_(detail::FrameDoor::key(), parcel.arena_)};
    }

    // The parcel of the arena.  The body seals its runs in a frame on the arena
    // in the parcel, so the arena changes its owner before a run borrows it.
    template <class Parcel, class Fresh, class Family, class Body>
    [[nodiscard]] static Parcel seal(Box<BumpArena<Family>>&& arena, Body&& body) noexcept {
        return Parcel{static_cast<Box<BumpArena<Family>>&&>(arena), [&body](BumpArena<Family>& held) noexcept {
                          ArenaFrame<Family, Fresh> frame = open<Family, Fresh>(held);
                          ::foundation::linear::lent_result_t<Body&&, ArenaFrame<Family, Fresh>&> sealed =
                              ::foundation::linear::call_lent(static_cast<Body&&>(body), frame);
                          return sealed.runs_;
                      }};
    }

    // Calls the body with the frame and each run of the parcel as a FrameRun
    // of the frame, and gives the value of the body.
    template <class Fresh, class Family, class... Ts, class Body, std::size_t... Is>
    static auto call_with_runs(ArenaParcel<Family, Ts...>& parcel, ArenaFrame<Family, Fresh>& frame, Body&& body,
                               std::index_sequence<Is...> /*order*/) noexcept {
        Record<FrameRun<Ts, Family, Fresh>...> runs{FrameRun<Ts, Family, Fresh>{parcel.runs_.at(index<Is>())}...};
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), frame, runs.at(index<Is>())...);
    }
};

// Calls body with a frame on the arena, of the scope brand of this call site,
// and gives the result of body (the family).  The pack refuses each explicit
// argument, so no caller names the brand.  CRUCIBLE_LIFETIMEBOUND marks the
// arena, so the rule view-escape refuses a return of a family Ref of a local
// arena that the result holds.
template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
scope_result_t<Fresh, detail::arena_frame_result_t<Body, Family, Fresh>>
with_arena_frame(BumpArena<Family>& arena CRUCIBLE_LIFETIMEBOUND, Body&& body) noexcept {
    ArenaFrame<Family, Fresh> frame = ArenaFrameDoor::open<Family, Fresh>(arena);
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), frame);
}

// The same frame on the arena of a Box, and the Box back: alone for a body
// that gives nothing, and else in a Record after the value of the body.  The
// Box moves into the frame of the door, so no other name of it can end the
// arena while the frame is open.
template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && ArenaFrameBody<Body, Family, Fresh>
[[nodiscard]] scope_result_t<Fresh, detail::boxed_frame_return_t<Body, Family, Fresh>>
with_arena_frame(Box<BumpArena<Family>>&& arena, Body&& body) noexcept {
    Box<BumpArena<Family>> held = static_cast<Box<BumpArena<Family>>&&>(arena);
    ArenaFrame<Family, Fresh> frame = ArenaFrameDoor::open<Family, Fresh>(held);
    using Result = detail::arena_frame_result_t<Body, Family, Fresh>;
    if constexpr (std::is_void_v<Result>) {
        ::foundation::linear::call_lent(static_cast<Body&&>(body), frame);
        return held;
    } else {
        Result value = ::foundation::linear::call_lent(static_cast<Body&&>(body), frame);
        return detail::boxed_frame_return_t<Body, Family, Fresh>{static_cast<Result&&>(value),
                                                                 static_cast<Box<BumpArena<Family>>&&>(held)};
    }
}

// A Box that the caller names as an lvalue stays an object of the caller,
// which could end its arena while the frame is open.
template <class... Refused, class Family, class Body>
void with_arena_frame(Box<BumpArena<Family>>& arena, Body&& body) =
    delete("with_arena_frame takes a Box by move and gives it back: pass std::move(box)");

// A frame on a temporary arena would end the arena at the end of the statement.
template <class... Refused, class Family, class Body>
void with_arena_frame(BumpArena<Family>&& arena, Body&& body) =
    delete("a temporary arena gives back its blocks at the end of the statement: name the arena");

// An ArenaParcel: the Box of the arena and the runs that the body seals in a
// frame on it (the parcel).  The body gives frame.seal(runs...) of its own
// frame, so each run of the parcel is in the arena of its Box.
template <class... Refused, class Family, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && ArenaParcelBody<Body, Family, Fresh>
[[nodiscard]] scope_result_t<Fresh, detail::minted_parcel_t<Body, Family, Fresh>>
mint_arena_parcel(Box<BumpArena<Family>>&& arena, Body&& body) noexcept {
    return ArenaFrameDoor::seal<detail::minted_parcel_t<Body, Family, Fresh>, Fresh>(
        static_cast<Box<BumpArena<Family>>&&>(arena), static_cast<Body&&>(body));
}

// Calls body with a new frame on the arena of the parcel and each run of the
// parcel as a FrameRun of that frame, and gives the parcel back: alone for a
// body that gives nothing, and else in a Record after the value of the body.
// The parcel moves into the frame of the door, so no other name of it reaches
// the arena while the frame is open.
template <class... Refused, class Family, class... Ts, class Body, ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && ParcelFrameBody<Body, Family, Fresh, Ts...>
[[nodiscard]] scope_result_t<Fresh, detail::parcel_frame_return_t<Body, Family, Fresh, Ts...>>
with_arena_frame(ArenaParcel<Family, Ts...>&& parcel, Body&& body) noexcept {
    ArenaParcel<Family, Ts...> held = static_cast<ArenaParcel<Family, Ts...>&&>(parcel);
    ArenaFrame<Family, Fresh> frame = ArenaFrameDoor::open<Family, Fresh>(held);
    using Result = detail::parcel_frame_result_t<Body, Family, Fresh, Ts...>;
    if constexpr (std::is_void_v<Result>) {
        ArenaFrameDoor::call_with_runs<Fresh>(held, frame, static_cast<Body&&>(body), std::index_sequence_for<Ts...>{});
        return held;
    } else {
        Result value = ArenaFrameDoor::call_with_runs<Fresh>(held, frame, static_cast<Body&&>(body),
                                                             std::index_sequence_for<Ts...>{});
        return detail::parcel_frame_return_t<Body, Family, Fresh, Ts...>{
            static_cast<Result&&>(value), static_cast<ArenaParcel<Family, Ts...>&&>(held)};
    }
}

// A parcel that the caller names as an lvalue stays an object of the caller,
// which could end its arena while the frame is open.
template <class... Refused, class Family, class... Ts, class Body>
void with_arena_frame(ArenaParcel<Family, Ts...>& parcel, Body&& body) =
    delete("with_arena_frame takes a parcel by move and gives it back: pass std::move(parcel)");

}  // namespace foundation::core
