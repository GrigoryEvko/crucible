#pragma once

// The Walk family: a lazy chain of steps over the elements of a run.
//
// A walk is a value: a nest of stages over a View, with no allocation and no
// type erasure.  view.walk() gives the head of a chain, and an owner gives
// its walk through view().walk().  The iteration verbs reverse(),
// windows<W>(), chunks<W>() and enumerate() of a View and of an owner give a
// walk too.  Each adapter gives a new walk, and a terminal gives the result:
//
//   map(fn)            each element through fn
//   filter(keep)       the elements that keep accepts
//   limit(count)       at most the first count elements
//   skip(count)        the elements after the first count, of an exact walk
//   zip(second)        the pairs of two walks of one fixed extent
//   try_zip(second)    the pairs of two exact walks when one of them has a
//                      dynamic extent, or LengthMismatch when their counts
//                      differ
//   flat_map(fn)       the elements of the walk that fn gives for each
//                      element, one walk after the other
//
//   fold(init, step)   step(... step(step(init, x0), x1) ..., xn-1)
//   size()             the count of an exact walk, with no walk of the
//                      elements
//   count()            the count of a walk of unknown count, by a walk of
//                      each element
//   any_of(holds)      true when holds accepts an element
//   all_of(holds)      true when holds accepts each element
//   for (x : walk)     the cursor loop
//   rest()             the View of the elements after the last run of a walk
//                      of chunks<W>(), which no run holds
//
// Each adapter and each terminal takes the walk through &&, so a chain reads
// as one expression, and a named walk moves into its next step.  The walk of
// a View borrows the elements of the View: a step gives T& or T const&, and
// it consumes nothing.  A walk lives no longer than the run that it walks.
//
// Push
//   Each terminal pushes each element through the nest, as Iterator::fold of
//   Rust does: the root stage runs the counted loop of its run, and each
//   stage calls the next stage for each element.  The optimizer inlines the
//   nest, so a chain compiles to the loop of the raw form.  The probes walk_*
//   of test/shape/core_shapes.cpp compare each shape with its raw loop.
//
// Count
//   A stage of a known count is exact: the root, map, limit, skip and zip.  An
//   exact walk gives size() and no count().  A walk with a filter or a
//   flat_map has an unknown count, and it gives count() and no size(), so the
//   cost is in the name.  A limit of an exact walk keeps the counted loop.  A
//   limit of a walk of unknown count stops the walk after count elements.
//
// Order
//   fold runs left to right, always.  No adapter changes the order of a float
//   sum.  The tree order is reduce_by_tree and sum_by_tree of
//   foundation/core/Reduce.h, and a parallel fold exists only through those
//   reductions.  fold gives the bits of its step.  GCC can swap the two
//   operands of an add, and x86 keeps the payload of one operand, so the
//   payload of a NaN can differ between two compiled steps.  A step that can
//   give a NaN states its rule, such as the canonical NaN quiet_nan_of<T> of
//   foundation/core/Number.h.
//
// Functions
//   map, filter, flat_map, fold, any_of and all_of call their function
//   through a const reference, and the function does not throw.  So a
//   function holds no state that changes along the walk: such a state goes
//   into the accumulator of fold.  filter, any_of and all_of read each
//   element through a const reference.  A function holds no linear value by
//   value, because the walk ends it with no consume (LinearWalkFunction).  A
//   function stores no borrow outside the walk, because an element can be a
//   value of the walk (StoringWalkFunction).
//
// Cursor loop
//   `for (x : walk)` gives the cursor of the root stage, wrapped by each
//   stage.  A cursor of a map or a zip is the counted loop.  A cursor of a
//   filter skips the refused elements in its step, so a loop over it is a
//   loop nest, and GCC does not vectorize it: the probe
//   walk_filter_count_cursor shows a scalar loop with a branch for each
//   element, where filter(keep).count() gives the vector loop.  That loop is
//   for a body with a side effect.  A flat_map walk has no cursor: its
//   terminals push through the nest.  A cursor of a map, a filter or a zip
//   points into its walk, so the cursor of such a temporary walk is refused.
//   A cursor of a root stage holds only places of the run.  A holder that
//   keeps the cursor of a zip between two calls reads each pair with
//   take_next(cursor), one end test for each pair.
//
// Stages
//   A stage is a value of detail that gives its elements in two ways:
//
//     for_each_(sink)   pushes each element to sink, in order, with no stop.
//                       fold and count use it
//     try_each_(sink)   the same, but sink gives Flow::stop to stop the walk.
//                       any_of, all_of and a limit of a stage of unknown
//                       count use it
//
//   A stage states element_reference, the type that it gives, is_exact, and
//   extent, which is dynamic_extent unless the type proves the count.  An
//   exact stage also gives size_(), at_(position), and the smaller stages
//   limited_(count) and skipped_(count).  A stage with a cursor gives
//   begin_() and end_(), and cursor_borrows_stage states whether its cursor
//   points into the stage.  The root stages of the Region family are in
//   foundation/core/Region.h.
//
//   A stage type is a part of the type of its walk, so a caller can deduce
//   it.  Thus each public constructor of a stage takes parts whose types
//   prove the invariant of the stage: a View, an inner stage, a function or a
//   count that only limits.  at_(key, position) reads no bound of its own,
//   because its caller proves the position below size_().  So at_ takes the
//   key StageKey, which only the zip stage builds.  A map stage passes the
//   key of its caller to its inner stage.  A zip reads its two stages at one
//   position, so only a walk builds a zip: zip proves the two counts equal in
//   the type, and try_zip compares them.  A cursor of an adapter holds the
//   address of its stage, so only its stage builds it.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Cursor.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <type_traits>

namespace foundation::core {

// The extent of a run whose count is a value and not a part of its type.
inline constexpr std::size_t dynamic_extent = ~std::size_t{0};

// The error of an operation of two runs whose counts differ: a copy between
// two Views of a dynamic extent, and try_zip of two walks.
struct LengthMismatch final {};

template <class Stage>
class Walk;

namespace detail {

template <class First, class Second, class Brand>
class ZipStage;

}  // namespace detail

// The door of the stage of a zip to the door of a Ref (the doors of the owners
// above foundation/core/Ref.h).  Its one member is private, and ZipStage is
// its one friend.  The invariant: the stage gives a Ref only of an element
// that one of its two stages gave as a reference, which names a live object
// of that stage, and the brand is the brand of the call of zip that made the
// stage.  A home owner row of utils/rule-table.txt keeps this definition in
// this header.
class WalkRefDoor final : ::foundation::NoObject<WalkRefDoor> {
    template <class First, class Second, class Brand>
    friend class detail::ZipStage;

    // The element of a stage of the zip, as a Ref of the brand of the zip.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

namespace detail {

// The answer of a sink of try_each_: go on to the next element, or stop the
// walk.
enum class Flow : bool {
    go = false,
    stop = true,
};

// The element that a walk of Stage gives, as a plain value type, for a
// function that reads it through a const reference.
template <class Stage>
using walk_value_t = std::remove_cvref_t<typename Stage::element_reference>;

// A function of map: it takes an element and gives a value, with no throw.
// Each function of a walk passes the gates of a body that a door calls many
// times as const (RepeatGates of foundation/core/DoorGates.h).  It holds no
// linear value by value: the walk calls it and ends it with the walk, and a
// call is no consume.  It stores no borrow outside the walk, and it keeps none
// for its next call: an element of a map, a filter or a flat map can be a value
// of the walk, which ends at the next element.
template <class Fn, class Element>
concept WalkMapping = ::foundation::linear::LentNothrowCall<Fn const&, Element>
                   && !std::is_void_v<::foundation::linear::lent_result_t<Fn const&, Element>>
                   && std::is_nothrow_move_constructible_v<Fn> && RepeatGates<Fn const>;

// A test of filter, any_of and all_of: it reads an element through a const
// reference and gives a bool, with no throw.
template <class Fn, class Value>
concept WalkPredicate = ::foundation::linear::LentNothrowCall<Fn const&, Value const&>
                     && std::same_as<::foundation::linear::lent_result_t<Fn const&, Value const&>, bool>
                     && std::is_nothrow_move_constructible_v<Fn> && RepeatGates<Fn const>;

// A function of flat_map: it takes an element and gives a walk, with no
// throw.
template <class Fn, class Element>
concept WalkExpansion =
    ::foundation::linear::LentNothrowCall<Fn const&, Element>
    && ::foundation::reflect::IsInstanceOf<::foundation::linear::lent_result_t<Fn const&, Element>, ^^Walk>
    && std::is_nothrow_move_constructible_v<Fn> && RepeatGates<Fn const>;

// A function of a walk that holds a linear value by value (LinearBody of
// foundation/core/DoorGates.h): the deleted twin of each adapter and each
// terminal binds to it.  The test reads no call, as the twin of call_lent
// does, so it holds for each list of arguments.
template <class Fn, class... Arguments>
concept LinearWalkFunction = LinearBody<Fn>;

// A function of a walk that holds no linear value by value and stores a
// borrow outside the walk or for its next call (StoringRepeatBody of
// foundation/core/DoorGates.h): the store twin of each adapter and each
// terminal binds to it.  The capture facts come before the call.
template <class Fn, class... Arguments>
concept StoringWalkFunction = StoringRepeatBody<Fn const> && ::foundation::linear::LentCall<Fn const&, Arguments...>;

// A stage that gives the cursor of `for (x : walk)`.
template <class Stage>
concept CursorStage = requires(Stage const& stage) {
    stage.begin_();
    stage.end_();
};

template <class First, class Second, class Brand>
class ZipStage;

// The key of at_(key, position) of each stage (the stages).  at_ reads no
// bound of its own, so only the zip stage, which proves the position below
// size_(), builds the key.  A map stage reads its inner stage with the key of
// its caller, so it is no friend.  The friend is in this header, and the root
// stages of foundation/core/Region.h take the key with no friend line of
// their own.
class [[nodiscard]] StageKey final {
    template <class First, class Second, class Brand>
    friend class ZipStage;

    constexpr StageKey() noexcept {}
    constexpr StageKey(StageKey const&) noexcept {}

public:
    StageKey& operator=(StageKey const&) = delete("a key of a stage lives for one read");
};

// The elements of Inner through fn.  An exact Inner gives an exact stage.
template <class Inner, class Fn>
class MapStage final {
    Inner inner_;
    [[no_unique_address]] Fn fn_;

    using InnerElement = typename Inner::element_reference;

public:
    using element_reference = ::foundation::linear::lent_result_t<Fn const&, InnerElement>;
    static constexpr bool is_exact = Inner::is_exact;
    static constexpr std::size_t extent = Inner::extent;
    static constexpr bool cursor_borrows_stage = true;

    // The element at position through fn, which the caller proves below
    // size_() (the stages).
    [[nodiscard]] constexpr element_reference at_(StageKey const& key, std::size_t position) const noexcept
        requires Inner::is_exact
    {
        return ::foundation::linear::call_lent(fn_, inner_.at_(key, position));
    }

    constexpr MapStage(Inner inner, Fn fn) noexcept : inner_{static_cast<Inner&&>(inner)}, fn_{static_cast<Fn&&>(fn)} {}

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        auto mapped = [this, &sink] [[gnu::always_inline]] (InnerElement element) noexcept {
            sink(::foundation::linear::call_lent(fn_, static_cast<InnerElement&&>(element)));
        };
        inner_.for_each_(mapped);
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        auto mapped = [this, &sink] [[gnu::always_inline]] (InnerElement element) noexcept {
            return sink(::foundation::linear::call_lent(fn_, static_cast<InnerElement&&>(element)));
        };
        return inner_.try_each_(mapped);
    }

    [[nodiscard]] constexpr std::size_t size_() const noexcept
        requires Inner::is_exact
    {
        return inner_.size_();
    }

    [[nodiscard]] constexpr auto limited_(std::size_t count) && noexcept
        requires Inner::is_exact
    {
        using Limited = decltype(static_cast<Inner&&>(inner_).limited_(count));
        return MapStage<Limited, Fn>{static_cast<Inner&&>(inner_).limited_(count), static_cast<Fn&&>(fn_)};
    }

    [[nodiscard]] constexpr auto skipped_(std::size_t count) && noexcept
        requires Inner::is_exact
    {
        using Skipped = decltype(static_cast<Inner&&>(inner_).skipped_(count));
        return MapStage<Skipped, Fn>{static_cast<Inner&&>(inner_).skipped_(count), static_cast<Fn&&>(fn_)};
    }

    // The cursor of `for (x : walk)`: the cursor of Inner, and fn on each read.
    class Cursor final {
        decltype(std::declval<Inner const&>().begin_()) at_;
        MapStage const* stage_ = nullptr;

        friend class MapStage;

        constexpr Cursor(decltype(at_) at, MapStage const* stage) noexcept : at_{at}, stage_{stage} {}

    public:
        [[nodiscard]] CRUCIBLE_INLINE constexpr element_reference operator*() const noexcept {
            return ::foundation::linear::call_lent(stage_->fn_, *at_);
        }

        CRUCIBLE_INLINE constexpr Cursor& operator++() noexcept {
            ++at_;
            return *this;
        }

        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& left,
                                                                       Cursor const& right) noexcept {
            return left.at_ == right.at_;
        }
    };

    [[nodiscard]] constexpr Cursor begin_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.begin_(), this};
    }

    [[nodiscard]] constexpr Cursor end_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.end_(), this};
    }
};

// The elements of Inner that keep accepts.  The count is not known.
template <class Inner, class Keep>
class FilterStage final {
    Inner inner_;
    [[no_unique_address]] Keep keep_;

public:
    using element_reference = typename Inner::element_reference;
    static constexpr bool is_exact = false;
    static constexpr std::size_t extent = dynamic_extent;
    static constexpr bool cursor_borrows_stage = true;

    constexpr FilterStage(Inner inner, Keep keep) noexcept
        : inner_{static_cast<Inner&&>(inner)}, keep_{static_cast<Keep&&>(keep)} {}

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        auto kept = [this, &sink] [[gnu::always_inline]] (element_reference element) noexcept {
            if (::foundation::linear::call_lent(keep_, static_cast<walk_value_t<Inner> const&>(element))) {
                sink(static_cast<element_reference&&>(element));
            }
        };
        inner_.for_each_(kept);
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        auto kept = [this, &sink] [[gnu::always_inline]] (element_reference element) noexcept {
            if (!::foundation::linear::call_lent(keep_, static_cast<walk_value_t<Inner> const&>(element))) {
                return Flow::go;
            }
            return sink(static_cast<element_reference&&>(element));
        };
        return inner_.try_each_(kept);
    }

    // The cursor of `for (x : walk)`.  Each step skips the refused elements,
    // so a loop over it is a loop nest (the cursor loop).
    class Cursor final {
        decltype(std::declval<Inner const&>().begin_()) at_;
        decltype(std::declval<Inner const&>().end_()) end_;
        FilterStage const* stage_ = nullptr;

        CRUCIBLE_INLINE constexpr void skip_refused_() noexcept {
            while (!(at_ == end_)
                   && !::foundation::linear::call_lent(stage_->keep_, static_cast<walk_value_t<Inner> const&>(*at_))) {
                ++at_;
            }
        }

        friend class FilterStage;

        constexpr Cursor(decltype(at_) at, decltype(end_) end, FilterStage const* stage) noexcept
            : at_{at}, end_{end}, stage_{stage} {
            skip_refused_();
        }

    public:
        [[nodiscard]] CRUCIBLE_INLINE constexpr element_reference operator*() const noexcept { return *at_; }

        CRUCIBLE_INLINE constexpr Cursor& operator++() noexcept {
            ++at_;
            skip_refused_();
            return *this;
        }

        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& left,
                                                                       Cursor const& right) noexcept {
            return left.at_ == right.at_;
        }
    };

    [[nodiscard]] constexpr Cursor begin_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.begin_(), inner_.end_(), this};
    }

    [[nodiscard]] constexpr Cursor end_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.end_(), inner_.end_(), this};
    }
};

// The first count elements of a stage of unknown count: a stop after count
// elements.  A limit of an exact stage is the smaller stage limited_(count).
template <class Inner>
class LimitStage final {
    Inner inner_;
    std::size_t count_ = 0;

public:
    using element_reference = typename Inner::element_reference;
    static constexpr bool is_exact = false;
    static constexpr std::size_t extent = dynamic_extent;
    static constexpr bool cursor_borrows_stage = Inner::cursor_borrows_stage;

    constexpr LimitStage(Inner inner, std::size_t count) noexcept
        : inner_{static_cast<Inner&&>(inner)}, count_{count} {}

    // The walk stops for two causes: the sink stops it, or count elements went
    // through.  Only the first cause is a stop for the caller, so a stop of
    // any_of after a limit of a filter reaches the caller.
    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        std::size_t left = count_;
        if (left == 0) return Flow::go;
        Flow from_sink = Flow::go;
        auto counted = [&left, &sink, &from_sink] [[gnu::always_inline]] (element_reference element) noexcept {
            if (sink(static_cast<element_reference&&>(element)) == Flow::stop) {
                from_sink = Flow::stop;
                return Flow::stop;
            }
            --left;
            return left == 0 ? Flow::stop : Flow::go;
        };
        static_cast<void>(inner_.try_each_(counted));
        return from_sink;
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        auto going = [&sink] [[gnu::always_inline]] (element_reference element) noexcept {
            sink(static_cast<element_reference&&>(element));
            return Flow::go;
        };
        static_cast<void>(try_each_(going));
    }

    // The cursor of `for (x : walk)`: the cursor of Inner and the count of
    // the elements that it can still give.  Each cursor at its end equals each
    // other cursor at its end.
    class Cursor final {
        decltype(std::declval<Inner const&>().begin_()) at_;
        decltype(std::declval<Inner const&>().end_()) end_;
        std::size_t left_ = 0;

        [[nodiscard]] CRUCIBLE_INLINE constexpr bool is_done_() const noexcept { return left_ == 0 || at_ == end_; }

        friend class LimitStage;

        constexpr Cursor(decltype(at_) at, decltype(end_) end, std::size_t left) noexcept
            : at_{at}, end_{end}, left_{left} {}

    public:
        [[nodiscard]] CRUCIBLE_INLINE constexpr element_reference operator*() const noexcept {
            if (left_ == 0) [[unlikely]] {
                fatal("a read through the end cursor of a limit of a walk");
            }
            return *at_;
        }

        CRUCIBLE_INLINE constexpr Cursor& operator++() noexcept {
            if (left_ == 0) [[unlikely]] {
                fatal("a step past the end cursor of a limit of a walk");
            }
            ++at_;
            --left_;
            return *this;
        }

        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& left,
                                                                       Cursor const& right) noexcept {
            bool const is_left_done = left.is_done_();
            if (is_left_done || right.is_done_()) return is_left_done == right.is_done_();
            return left.at_ == right.at_;
        }
    };

    [[nodiscard]] constexpr Cursor begin_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.begin_(), inner_.end_(), count_};
    }

    [[nodiscard]] constexpr Cursor end_() const noexcept
        requires CursorStage<Inner>
    {
        return Cursor{inner_.end_(), inner_.end_(), 0};
    }
};

// The part of a pair of a zip for an element of a stage: a Ref with the brand
// of the call of zip for an element that is a reference, and the element
// itself for a value.  A Record refuses a reference part.
template <class Element, class Brand>
struct ZipPart {
    using type = Element;
};

template <class Element, class Brand>
    requires std::is_lvalue_reference_v<Element>
struct ZipPart<Element, Brand> {
    using type = Ref<std::remove_reference_t<Element>, Brand>;
};

// The part of a pair that take_next of a zip cursor gives: a Ref of a const
// target for a Ref part, with the same brand, and the part itself for each
// other part.  A Ref copies, so a Ref that writes would be a second writer of
// the element.
template <class Part>
struct ReadPart {
    using type = Part;
};

template <class Target, class Brand>
struct ReadPart<Ref<Target, Brand>> {
    using type = Ref<Target const, Brand>;
};

// The pairs of two exact stages of one count, as Records of the two parts.
// The zip or the try_zip that made the stage proved the two counts equal.
// The extent is the fixed extent of one of the two, when one of them has one.
template <class First, class Second, class Brand>
class ZipStage final {
    First first_;
    Second second_;

    using FirstElement = typename First::element_reference;
    using SecondElement = typename Second::element_reference;
    using FirstPart = typename ZipPart<FirstElement, Brand>::type;
    using SecondPart = typename ZipPart<SecondElement, Brand>::type;

    template <class Element>
    [[nodiscard]] static constexpr typename ZipPart<Element, Brand>::type part_(Element&& element) noexcept {
        if constexpr (std::is_lvalue_reference_v<Element>) {
            return WalkRefDoor::lend_<Brand>(element);
        } else {
            return static_cast<Element&&>(element);
        }
    }

    template <class Stage>
    friend class ::foundation::core::Walk;
    template <class OtherFirst, class OtherSecond, class OtherBrand>
    friend class ZipStage;

    // The pair of the stages first and second, which the caller proves of
    // one count: zip and try_zip of a walk, and a limit or a skip of a zip.
    constexpr ZipStage(First first, Second second) noexcept
        : first_{static_cast<First&&>(first)}, second_{static_cast<Second&&>(second)} {}

    // The pair at position below size_(), for the loops and the cursor.
    [[nodiscard]] constexpr Record<FirstPart, SecondPart> pair_(std::size_t position) const noexcept {
        return at_(StageKey{}, position);
    }

public:
    using element_reference = Record<FirstPart, SecondPart>;
    static constexpr bool is_exact = true;
    static constexpr std::size_t extent = First::extent != dynamic_extent ? First::extent : Second::extent;
    static constexpr bool cursor_borrows_stage = true;

    // The pair at position, which the caller proves below size_() (the
    // stages).
    [[nodiscard]] constexpr element_reference at_(StageKey const& key, std::size_t position) const noexcept {
        return element_reference{part_<FirstElement>(first_.at_(key, position)),
                                 part_<SecondElement>(second_.at_(key, position))};
    }

    [[nodiscard]] constexpr std::size_t size_() const noexcept {
        if constexpr (extent != dynamic_extent) {
            return extent;
        } else {
            return first_.size_();
        }
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        std::size_t const count = size_();
        for (std::size_t position = 0; position < count; ++position) {
            sink(pair_(position));
        }
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        std::size_t const count = size_();
        for (std::size_t position = 0; position < count; ++position) {
            if (sink(pair_(position)) == Flow::stop) return Flow::stop;
        }
        return Flow::go;
    }

    [[nodiscard]] constexpr auto limited_(std::size_t count) && noexcept {
        using FirstLimited = decltype(static_cast<First&&>(first_).limited_(count));
        using SecondLimited = decltype(static_cast<Second&&>(second_).limited_(count));
        return ZipStage<FirstLimited, SecondLimited, Brand>{static_cast<First&&>(first_).limited_(count),
                                                            static_cast<Second&&>(second_).limited_(count)};
    }

    [[nodiscard]] constexpr auto skipped_(std::size_t count) && noexcept {
        using FirstSkipped = decltype(static_cast<First&&>(first_).skipped_(count));
        using SecondSkipped = decltype(static_cast<Second&&>(second_).skipped_(count));
        return ZipStage<FirstSkipped, SecondSkipped, Brand>{static_cast<First&&>(first_).skipped_(count),
                                                            static_cast<Second&&>(second_).skipped_(count)};
    }

    // The cursor of `for (auto [x, y] : walk)`: the position of the next pair
    // and the count of the pairs, which is the position of the end, in the
    // places of foundation/core/Cursor.h.  A read or a step at the end ends
    // the process in each build.  The check is the compare of the loop with
    // the End of the stage, so the optimizer removes it.  A cursor at the End
    // holds no stage, and it reads no pair.
    class Cursor final {
        using Places = CursorPlaces<Cursor, std::size_t>;

    public:
        // The End of a loop over the pairs: it gives no read and no step.
        using End = typename Places::End;

    private:
        ZipStage const* stage_ = nullptr;
        Places places_{0, 0};

        friend class ZipStage;

        static constexpr char read_at_end_[] = "a read through the end cursor of a zip walk";
        static constexpr char step_at_end_[] = "a step past the end cursor of a zip walk";

        constexpr Cursor(ZipStage const* stage, std::size_t at) noexcept : stage_{stage}, places_{at, stage->size_()} {}

    public:
        // The cursor at the end of a loop.
        constexpr Cursor(End end) noexcept : places_{end} {}

        [[nodiscard]] CRUCIBLE_INLINE constexpr element_reference operator*() const noexcept {
            return stage_->pair_(places_.template at_for_read<read_at_end_>());
        }

        CRUCIBLE_INLINE constexpr Cursor& operator++() noexcept {
            places_.template step<step_at_end_>();
            return *this;
        }

        // The pair at the cursor, and a step of the cursor past it, or no
        // value at the end.  A holder that keeps a cursor between two calls
        // reads each pair with it, and it keeps the walk alive, because the
        // cursor points into the stage.  The read and the step test the end
        // again, and the optimizer folds the two tests into the first one.
        // Each Ref part reads a const target with the brand of the call of
        // zip (ReadPart).  The door is a hidden friend, which
        // argument-dependent lookup finds: write take_next(cursor) with no
        // qualifier.  Complexity: O(1).
        [[nodiscard]] friend constexpr Option<
            Record<typename ReadPart<FirstPart>::type, typename ReadPart<SecondPart>::type>>
        take_next(Cursor& cursor) noexcept {
            using Pair = Record<typename ReadPart<FirstPart>::type, typename ReadPart<SecondPart>::type>;
            if (cursor.places_.is_at_end()) {
                return none;
            }
            auto [first, second] = *cursor;
            ++cursor;
            return Option<Pair>::some(Pair{static_cast<FirstPart&&>(first), static_cast<SecondPart&&>(second)});
        }

        // A const cursor and a temporary cursor bind to this overload, so the
        // refusal gives its reason.
        friend void take_next(Cursor const& cursor) = delete(
            "take_next steps the cursor, so a const cursor or a temporary one keeps no step: give the cursor "
            "that the holder keeps");

        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& left,
                                                                       Cursor const& right) noexcept {
            return left.places_ == right.places_;
        }

        // True when the cursor is at the end of its loop.  The compare reads
        // no part of the End.
        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& cursor,
                                                                       End const& /*end*/) noexcept {
            return cursor.places_.is_at_end();
        }
    };

    [[nodiscard]] constexpr Cursor begin_() const noexcept { return Cursor{this, 0}; }
    [[nodiscard]] constexpr typename Cursor::End end_() const noexcept { return Cursor::Places::end_at(size_()); }
};

// The elements of the walks that fn gives, one for each element of Inner, one
// walk after the other.  The count is not known.  The stage has no cursor
// (the cursor loop).
template <class Inner, class Fn>
class FlatMapStage final {
    Inner inner_;
    [[no_unique_address]] Fn fn_;

    using InnerElement = typename Inner::element_reference;
    using Expanded = ::foundation::linear::lent_result_t<Fn const&, InnerElement>;

public:
    using element_reference = typename decltype(std::declval<Expanded&>().stage_)::element_reference;
    static constexpr bool is_exact = false;
    static constexpr std::size_t extent = dynamic_extent;
    static constexpr bool cursor_borrows_stage = true;

    constexpr FlatMapStage(Inner inner, Fn fn) noexcept
        : inner_{static_cast<Inner&&>(inner)}, fn_{static_cast<Fn&&>(fn)} {}

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        auto expanded = [this, &sink] [[gnu::always_inline]] (InnerElement element) noexcept {
            Expanded const walk = ::foundation::linear::call_lent(fn_, static_cast<InnerElement&&>(element));
            walk.stage_.for_each_(sink);
        };
        inner_.for_each_(expanded);
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        auto expanded = [this, &sink] [[gnu::always_inline]] (InnerElement element) noexcept {
            Expanded const walk = ::foundation::linear::call_lent(fn_, static_cast<InnerElement&&>(element));
            return walk.stage_.try_each_(sink);
        };
        return inner_.try_each_(expanded);
    }
};

// A link of a chain of walk_chain: a value that copies, such as a Ref of a
// node, and not a reference.
template <class Link>
concept ChainLink = std::is_object_v<Link> && std::is_nothrow_copy_constructible_v<Link>
                 && std::is_nothrow_copy_assignable_v<Link> && ChoicePayload<Link>;

// A step of walk_chain: it reads a link and gives the next link of the chain,
// or no link at the end of the chain, with no throw.  It passes the gates of a
// repeated body, as each function of a walk does (RepeatGates of
// foundation/core/DoorGates.h): the link that it reads is a value of the walk.
template <class Fn, class Link>
concept ChainStep =
    ::foundation::linear::LentNothrowCall<Fn const&, Link const&>
    && std::same_as<::foundation::linear::lent_result_t<Fn const&, Link const&>, Option<Link>>
    && std::is_nothrow_copy_constructible_v<Fn> && std::is_nothrow_move_constructible_v<Fn> && RepeatGates<Fn const>;

// The links of a chain: the first link, and then the link that the step gives
// for each link, up to the first step that gives no link.  The count is not
// known.  The stage gives each link by value, and it reads the step of a link
// after the sink took the link.  Each read of a link is the one test of its
// Option.
template <class Link, class Step>
class ChainStage final {
    Option<Link> first_;
    [[no_unique_address]] Step step_;

public:
    using element_reference = Link;
    static constexpr bool is_exact = false;
    static constexpr std::size_t extent = dynamic_extent;
    static constexpr bool cursor_borrows_stage = false;

    constexpr ChainStage(Option<Link> first, Step step) noexcept
        : first_{static_cast<Option<Link>&&>(first)}, step_{static_cast<Step&&>(step)} {}

    template <class Sink>
    [[gnu::always_inline]] constexpr void for_each_(Sink& sink) const noexcept {
        Option<Link> at = first_;
        for (;;) {
            CRUCIBLE_LET_ELSE(link, static_cast<Option<Link>&&>(at), );
            sink(Link{link});
            at = ::foundation::linear::call_lent(step_, static_cast<Link const&>(link));
        }
    }

    template <class Sink>
    [[gnu::always_inline]] constexpr Flow try_each_(Sink& sink) const noexcept {
        Option<Link> at = first_;
        for (;;) {
            CRUCIBLE_LET_ELSE(link, static_cast<Option<Link>&&>(at), Flow::go);
            if (sink(Link{link}) == Flow::stop) return Flow::stop;
            at = ::foundation::linear::call_lent(step_, static_cast<Link const&>(link));
        }
    }

    // The cursor of `for (x : walk)`: the link that the loop reads, or no link
    // at the end, a copy of the step, and the count of the steps that it took.
    // The cursor holds no place of its stage, so each cursor is a walk of the
    // chain from its link, and its constructor needs no door.  Two cursors are
    // equal when the two are at the end, or when the two took one count of
    // steps.  A read or a step at the end ends the process in each build.  The
    // check is the compare of the loop with the end cursor, so the optimizer
    // removes it.
    class Cursor final {
        Option<Link> at_;
        [[no_unique_address]] Step step_;
        std::size_t steps_ = 0;

    public:
        constexpr Cursor(Option<Link> at, Step step) noexcept
            : at_{static_cast<Option<Link>&&>(at)}, step_{static_cast<Step&&>(step)} {}

        [[nodiscard]] CRUCIBLE_INLINE constexpr element_reference operator*() const noexcept {
            return at_.match([](Link const& link) noexcept { return link; },
                             []() noexcept -> Link { fatal("a read through the end cursor of a chain walk"); });
        }

        CRUCIBLE_INLINE constexpr Cursor& operator++() noexcept {
            Option<Link> next =
                at_.match([&step = step_](Link link) noexcept { return ::foundation::linear::call_lent(step, link); },
                          []() noexcept -> Option<Link> { fatal("a step past the end cursor of a chain walk"); });
            at_ = static_cast<Option<Link>&&>(next);
            ++steps_;
            return *this;
        }

        [[nodiscard]] CRUCIBLE_INLINE friend constexpr bool operator==(Cursor const& left,
                                                                       Cursor const& right) noexcept {
            bool const is_left_end = left.at_.is_none();
            if (is_left_end || right.at_.is_none()) return is_left_end == right.at_.is_none();
            return left.steps_ == right.steps_;
        }
    };

    [[nodiscard]] constexpr Cursor begin_() const noexcept { return Cursor{first_, Step{step_}}; }
    [[nodiscard]] constexpr Cursor end_() const noexcept { return Cursor{Option<Link>{none}, Step{step_}}; }
};

}  // namespace detail

// A walk: the stages of a chain, with the adapters and the terminals.
template <class Stage>
class [[nodiscard]] Walk final {
    Stage stage_;

    template <class Other>
    friend class Walk;
    template <class Inner, class Fn>
    friend class detail::FlatMapStage;

    using Element = typename Stage::element_reference;
    using Value = detail::walk_value_t<Stage>;

    static constexpr bool is_exact_ = Stage::is_exact;
    static constexpr bool is_fixed_ = Stage::extent != dynamic_extent;

public:
    // The walk of a stage.  A root stage comes from a View or an iteration
    // verb of a View, and each other stage from an adapter.
    constexpr explicit Walk(Stage stage) noexcept : stage_{static_cast<Stage&&>(stage)} {}

    // ── The adapters ──

    // Each element through fn.
    template <class Fn>
        requires detail::WalkMapping<Fn, Element>
    [[nodiscard]] constexpr Walk<detail::MapStage<Stage, Fn>> map(Fn fn) && noexcept {
        ::foundation::linear::lend_kept(fn);
        return Walk<detail::MapStage<Stage, Fn>>{
            detail::MapStage<Stage, Fn>{static_cast<Stage&&>(stage_), static_cast<Fn&&>(fn)}};
    }

    // A function that holds a linear value by value binds to this overload,
    // and to the same twin of each other adapter and terminal, so the refusal
    // gives its reason (LinearWalkFunction).
    template <class Fn>
        requires detail::LinearWalkFunction<Fn, Element>
    void map(Fn fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A function that holds no linear value and stores a borrow outside the
    // walk binds to this overload, and to the same twin of each other adapter
    // and terminal, so the refusal gives its reason (StoringWalkFunction).
    template <class Fn>
        requires detail::StoringWalkFunction<Fn, Element>
    void map(Fn fn) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The elements that keep accepts.
    template <class Keep>
        requires detail::WalkPredicate<Keep, Value>
    [[nodiscard]] constexpr Walk<detail::FilterStage<Stage, Keep>> filter(Keep keep) && noexcept {
        ::foundation::linear::lend_kept(keep);
        return Walk<detail::FilterStage<Stage, Keep>>{
            detail::FilterStage<Stage, Keep>{static_cast<Stage&&>(stage_), static_cast<Keep&&>(keep)}};
    }

    template <class Keep>
        requires detail::LinearWalkFunction<Keep, Value const&>
    void filter(Keep keep) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Keep>
        requires detail::StoringWalkFunction<Keep, Value const&>
    void filter(Keep keep) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // At most the first count elements.  An exact walk gets a smaller run, so
    // the loop keeps its counted form.  Each other walk stops after count
    // elements.
    [[nodiscard]] constexpr auto limit(ElementCount count) && noexcept {
        if constexpr (is_exact_) {
            using Limited = decltype(static_cast<Stage&&>(stage_).limited_(count.raw()));
            return Walk<Limited>{static_cast<Stage&&>(stage_).limited_(count.raw())};
        } else {
            return Walk<detail::LimitStage<Stage>>{
                detail::LimitStage<Stage>{static_cast<Stage&&>(stage_), count.raw()}};
        }
    }

    // The elements after the first count, or none when count is larger.
    [[nodiscard]] constexpr auto skip(ElementCount count) && noexcept
        requires is_exact_
    {
        using Skipped = decltype(static_cast<Stage&&>(stage_).skipped_(count.raw()));
        return Walk<Skipped>{static_cast<Stage&&>(stage_).skipped_(count.raw())};
    }

    void skip(ElementCount) && noexcept
        requires(!is_exact_)
    = delete("a walk of unknown count has no position to skip to: skip the elements before the filter or the flat_map");

    // The pairs of this walk and second, two exact walks of one fixed extent.
    // The type proves the counts equal, so the walk has no check.  A part of a
    // pair is a Ref with the fresh brand of the call for an element that is a
    // reference, and the pack refuses each explicit argument.
    template <class... Refused, class Other, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0 && is_exact_ && Other::is_exact && is_fixed_ && Stage::extent == Other::extent)
    [[nodiscard]] constexpr Walk<detail::ZipStage<Stage, Other, ::foundation::brand::undeducible_brand_t<Fresh>>>
    zip(Walk<Other>&& second) && noexcept {
        return Walk<detail::ZipStage<Stage, Other, Fresh>>{
            detail::ZipStage<Stage, Other, Fresh>{static_cast<Stage&&>(stage_), static_cast<Other&&>(second.stage_)}};
    }

    template <class Other>
        requires(is_exact_ && Other::is_exact && is_fixed_ && Other::extent != dynamic_extent
                 && Stage::extent != Other::extent)
    void zip(Walk<Other>&&) && noexcept = delete("two walks of different fixed extents have different counts, so the "
                                                 "longer walk has elements with no pair");

    template <class Other>
        requires(is_exact_ && Other::is_exact && (!is_fixed_ || Other::extent == dynamic_extent))
    void zip(Walk<Other>&&) && noexcept = delete("a walk of a dynamic extent can have a different count: try_zip "
                                                 "gives LengthMismatch for two counts that differ");

    template <class Other>
        requires(!is_exact_ || !Other::is_exact)
    void zip(Walk<Other>&&) && noexcept = delete("a walk with a filter or a flat_map has no position for a pair: zip "
                                                 "the exact walks first");

    // The pairs of this walk and second, two exact walks when one of them has
    // a dynamic extent, or LengthMismatch when their counts differ.  One
    // compare.  The parts of a pair are as for zip.
    template <class... Refused, class Other, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0 && is_exact_ && Other::is_exact
                 && (!is_fixed_ || Other::extent == dynamic_extent))
    [[nodiscard]] constexpr Result<
        Walk<detail::ZipStage<Stage, Other, ::foundation::brand::undeducible_brand_t<Fresh>>>, LengthMismatch>
    try_zip(Walk<Other>&& second) && noexcept {
        if (stage_.size_() != second.stage_.size_()) {
            return err(LengthMismatch{});
        }
        return Walk<detail::ZipStage<Stage, Other, Fresh>>{
            detail::ZipStage<Stage, Other, Fresh>{static_cast<Stage&&>(stage_), static_cast<Other&&>(second.stage_)}};
    }

    template <class Other>
        requires(is_exact_ && Other::is_exact && is_fixed_ && Other::extent != dynamic_extent)
    void try_zip(Walk<Other>&&) && noexcept = delete("two walks of fixed extents prove their counts at compile "
                                                     "time: zip gives the pairs with no Result");

    template <class Other>
        requires(!is_exact_ || !Other::is_exact)
    void try_zip(Walk<Other>&&) && noexcept = delete("a walk with a filter or a flat_map has no position for a pair: "
                                                     "zip the exact walks first");

    // The elements of the walk that fn gives for each element, one walk after
    // the other.  fn gives a walk of a run that lives after the call, such as
    // a View of an element.
    template <class Fn>
        requires detail::WalkExpansion<Fn, Element>
    [[nodiscard]] constexpr Walk<detail::FlatMapStage<Stage, Fn>> flat_map(Fn fn) && noexcept {
        ::foundation::linear::lend_kept(fn);
        return Walk<detail::FlatMapStage<Stage, Fn>>{
            detail::FlatMapStage<Stage, Fn>{static_cast<Stage&&>(stage_), static_cast<Fn&&>(fn)}};
    }

    template <class Fn>
        requires detail::LinearWalkFunction<Fn, Element>
    void flat_map(Fn fn) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Fn>
        requires detail::StoringWalkFunction<Fn, Element>
    void flat_map(Fn fn) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // ── The terminals ──

    // step(... step(step(init, x0), x1) ..., xn-1), left to right (the order).
    // The step takes the accumulator and an element, in the order of
    // std::ranges::fold_left and of Iterator::fold of Rust.  The two can have
    // one type, such as the floats of a sum: the stated exception of the rule
    // of strong parameter types for a fold step.  Complexity: O(n) steps.
    template <class Accumulator, class Step>
        requires ::foundation::linear::LentNothrowCallTo<Accumulator, Step const&, Accumulator&&, Element>
              && std::is_nothrow_move_constructible_v<Accumulator> && std::is_nothrow_move_assignable_v<Accumulator>
              && RepeatGates<Step const>
    [[nodiscard]] constexpr Accumulator fold(Accumulator init, Step step) && noexcept {
        Accumulator acc = static_cast<Accumulator&&>(init);
        auto folded = [&acc, &step] [[gnu::always_inline]] (Element element) noexcept {
            acc =
                ::foundation::linear::call_lent(step, static_cast<Accumulator&&>(acc), static_cast<Element&&>(element));
        };
        stage_.for_each_(folded);
        return acc;
    }

    template <class Accumulator, class Step>
        requires detail::LinearWalkFunction<Step, Accumulator&&, Element>
    void fold(Accumulator init, Step step) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Accumulator, class Step>
        requires detail::StoringWalkFunction<Step, Accumulator&&, Element>
    void fold(Accumulator init, Step step) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The count of an exact walk, with no walk of the elements.  O(1).
    [[nodiscard]] constexpr std::size_t size() const noexcept
        requires is_exact_
    {
        return stage_.size_();
    }

    void size() const noexcept
        requires(!is_exact_)
    = delete("a walk with a filter or a flat_map has an unknown count: count() walks each element");

    // The count of a walk of unknown count: a walk of each element.  O(n).
    [[nodiscard]] constexpr std::size_t count() && noexcept
        requires(!is_exact_)
    {
        std::size_t counted = 0;
        auto tally = [&counted] [[gnu::always_inline]] (Element) noexcept { ++counted; };
        stage_.for_each_(tally);
        return counted;
    }

    void count() && noexcept
        requires is_exact_
    = delete("an exact walk knows its count: size() gives it with no walk of the elements");

    // The View of the elements after the last run of a walk of chunks<W>() of
    // a View, which no run holds.  O(1).
    [[nodiscard]] constexpr auto rest() const noexcept
        requires requires(Stage const& stage) { stage.rest_(); }
    {
        return stage_.rest_();
    }

    // True when holds accepts an element.  The walk stops at the first such
    // element, and an empty walk gives false.  O(n) calls of holds.
    template <class Holds>
        requires detail::WalkPredicate<Holds, Value>
    [[nodiscard]] constexpr bool any_of(Holds holds) && noexcept {
        auto probe = [&holds] [[gnu::always_inline]] (Element element) noexcept {
            return ::foundation::linear::call_lent(holds, static_cast<Value const&>(element)) ? detail::Flow::stop
                                                                                              : detail::Flow::go;
        };
        return stage_.try_each_(probe) == detail::Flow::stop;
    }

    template <class Holds>
        requires detail::LinearWalkFunction<Holds, Value const&>
    void any_of(Holds holds) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Holds>
        requires detail::StoringWalkFunction<Holds, Value const&>
    void any_of(Holds holds) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // True when holds accepts each element.  The walk stops at the first
    // element that holds refuses, and an empty walk gives true.  O(n) calls of
    // holds.
    template <class Holds>
        requires detail::WalkPredicate<Holds, Value>
    [[nodiscard]] constexpr bool all_of(Holds holds) && noexcept {
        auto probe = [&holds] [[gnu::always_inline]] (Element element) noexcept {
            return ::foundation::linear::call_lent(holds, static_cast<Value const&>(element)) ? detail::Flow::go
                                                                                              : detail::Flow::stop;
        };
        return stage_.try_each_(probe) == detail::Flow::go;
    }

    template <class Holds>
        requires detail::LinearWalkFunction<Holds, Value const&>
    void all_of(Holds holds) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class Holds>
        requires detail::StoringWalkFunction<Holds, Value const&>
    void all_of(Holds holds) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The loop `for (x : walk)` (the cursor loop).
    [[nodiscard]] constexpr auto begin() const& noexcept
        requires detail::CursorStage<Stage>
    {
        return stage_.begin_();
    }

    [[nodiscard]] constexpr auto end() const& noexcept
        requires detail::CursorStage<Stage>
    {
        return stage_.end_();
    }

    // A cursor of a root stage holds only places of the run, so a temporary
    // walk gives it too, such as view.reverse().begin().  The end of such a
    // walk is the End of its stage, and not a cursor.
    [[nodiscard]] constexpr auto begin() const&& noexcept
        requires detail::CursorStage<Stage> && (!Stage::cursor_borrows_stage)
    {
        return stage_.begin_();
    }

    [[nodiscard]] constexpr auto end() const&& noexcept
        requires detail::CursorStage<Stage> && (!Stage::cursor_borrows_stage)
    {
        return stage_.end_();
    }

    void begin() const&& noexcept
        requires detail::CursorStage<Stage>&& Stage::cursor_borrows_stage
    = delete(
        "a cursor of a map, a filter or a zip points into its walk, and the full expression ends a temporary walk");

    void end() const&& noexcept
        requires detail::CursorStage<Stage>&& Stage::cursor_borrows_stage
    = delete(
        "a cursor of a map, a filter or a zip points into its walk, and the full expression ends a temporary walk");
};

// The walk of a chain of links: the first link, and then the link that step
// gives for each link, up to the first step that gives no link (ChainStage).
// No first link gives an empty walk.  The walk reads each link one time, so a
// loop over a chain holds no test of an Option and no expect.  Complexity: one
// call of step for each link that the walk reads.
template <detail::ChainLink Link, class Step>
    requires detail::ChainStep<Step, Link>
[[nodiscard]] constexpr Walk<detail::ChainStage<Link, Step>> walk_chain(Option<Link> first, Step step) noexcept {
    ::foundation::linear::lend_kept(step);
    return Walk<detail::ChainStage<Link, Step>>{
        detail::ChainStage<Link, Step>{static_cast<Option<Link>&&>(first), static_cast<Step&&>(step)}};
}

// A step that holds a linear value by value binds to the first overload, and
// a step that stores a borrow outside the walk to the second, so each
// refusal gives its reason (LinearWalkFunction, StoringWalkFunction).
template <detail::ChainLink Link, class Step>
    requires detail::LinearWalkFunction<Step, Link const&>
void walk_chain(Option<Link> first, Step step) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <detail::ChainLink Link, class Step>
    requires detail::StoringWalkFunction<Step, Link const&>
void walk_chain(Option<Link> first, Step step) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::core
