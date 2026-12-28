#pragma once

// The record of the bytes of a type: what each byte of a value is, where it
// comes from, and how the value moves.
//
//   byte_facts_of(type)     the record of a type.  A type whose bytes have no
//                           answer stops the build
//   facts.holds(kinds)      true when a byte of the value has one of the kinds
//   facts.comes_from(source)
//                           true when a byte of the value has the source
//   facts.movement          what a copy and a move of the value may do
//   facts.owns_storage(count)
//                           true when a class in the value owns storage
//                           elsewhere with such a count
//   facts.run_count(), facts.run(index)
//                           the bytes of the value in their order
//   OutsideData<T>          a value whose bytes come from outside the process
//
// Each check that asks something about the bytes of a type asks this record.
// It has no walk of its own over the parts of the type.  The unit keeps one
// record for each class (the fold of foundation/core/TypeFold.h), so a second
// question about a class costs almost nothing.
//
// Kinds
//   A byte of a value has at least one kind.  A union and raw words can hold
//   more than one value, so their bytes have the kinds of each one.
//
//   any_value        each bit pattern is a value: an integer, an enumeration
//                    with no enumerator or with the mark open_values
//   checked_value    some bit patterns are no value: a bool, a closed
//                    enumeration, and a class that declares a niche
//   real_value       a float.  Two equal values can have different bytes
//   address          a pointer or a reference of a class that states nothing
//   borrow           a word of a class that states refers{}, refers_unique{}
//                    or refers_deep{}
//   owner            a word of an owner of the base that names its storage
//   handle           the number of a resource of the kernel that the class owns
//   shared           a word of a cell that threads write with atomic steps
//   handed           a word of a cell that one thread hands to the next one
//   alternative      a byte of a union
//   sum_tag          a byte of a class with the mark closed_tag: the tag of a sum,
//                    or the union whose member such a tag names
//   slot             raw words that can hold a value of a type argument, and the
//                    slots of a list, whose count tells which ones hold one
//   named_padding    a member of plain integers with the mark pad_part, or zero
//                    words that fill a union
//   unnamed_padding  a byte or a bit that no member names
//
//   The kinds follow from the marks of foundation/Transfer.h,
//   foundation/ByteSeal.h and foundation/core/Owner.h.  A mark of an owner or of
//   a cell counts only on a class of the base.  One rule names classes by their
//   name: std::atomic and std::atomic_flag state no mark, and each one is a
//   shared cell.
//
// Source
//   secret   a class with the mark secret_payload holds the byte
//   sealed   a class with the mark no_start_over_bytes holds the byte, or the
//            value holds an empty class that not each code can build, such as a
//            token.  So only a door makes the value
//   outside  the byte comes from outside the process, and no check has passed
//            it.  The carrier of a source says so (outside_when of
//            foundation/core/ByteMarks.h)
//   A value with none of the three is own data.
//
// Movement
//   The class decides its movement, and no part decides it: a class can copy as
//   bytes although a part of it alone deletes its copy.  So a value has one
//   movement, and no run has one.
//
// Storage elsewhere
//   The record speaks of the own bytes of a value.  An owner also keeps storage
//   elsewhere, and that storage can lead back to the owner, so the record holds
//   no fact about its elements.  It tells that such storage exists, and whether
//   the type of the owner states the largest count of its elements: counted for
//   facts with a constant layout, such as those of a Box or of a
//   FixedHeapArray, and uncounted for each other owner.  A reader that adds up
//   bytes takes the count from the facts of the owner.
//
// Types with no answer
//   byte_facts_of stops the build, with the name of the class that is at fault,
//   for each of these:
//     - A class that reflection cannot read (foundation/core/TypeWalk.h).
//     - A leaf type that no rule below names, such as a decimal number.  The
//       message names the type, the class that holds it and the member.
//     - A union with no mark closed_tag and no mark counted_slots.  Nothing
//       tells which member lives.
//     - A class with a table pointer: a virtual function or a virtual base.
//     - A mark of foundation/core/ByteMarks.h that its class cannot state: a
//       source outside the base, and slots whose holder keeps no count.
//   A gate that must answer for each type, such as copy_kind_v of
//   foundation/core/CopyElement.h, reads detail::read_byte_facts_.  It gives the
//   union and the table pointer as facts and goes on.  The others stop the
//   build there too.  The gates of foundation/core/Scalar.h answer no at a class
//   that hides its state, so they read detail::read_each_byte_facts_.
//
// Runs
//   A run is some bytes of one kind set in their order: a base, a member, the
//   elements of an array, the bits of some bit-fields, or a gap.  A run of a
//   class names the class, whose own record tells more.  An empty base and an
//   empty member share the place of another part, so they have no run.  The
//   members of a union stand at offset 0, one run for each.  An array type has
//   the record of its element.

#include <foundation/ByteSeal.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/StatedValues.h>
#include <foundation/core/TypeFold.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/Refusal.h>

#include <cstddef>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

// A set of facts of one enumeration, one bit for each enumerator.
template <class Fact>
class FactSet final {
    unsigned bits_ = 0;

    consteval explicit FactSet(unsigned bits) noexcept : bits_{bits} {}

public:
    consteval FactSet() noexcept = default;
    // One fact is a set, so a reader writes holds(ByteKind::address).
    consteval FactSet(Fact fact) noexcept : bits_{1U << static_cast<unsigned>(fact)} {}

    // The set and its word, for an array of words that a constant keeps.
    [[nodiscard]] static consteval FactSet of_word(unsigned word) noexcept { return FactSet{word}; }
    [[nodiscard]] consteval unsigned word() const noexcept { return bits_; }

    [[nodiscard]] consteval bool is_empty() const noexcept { return bits_ == 0; }
    // True when the two sets share a fact.
    [[nodiscard]] consteval bool meets(FactSet other) const noexcept { return (bits_ & other.bits_) != 0; }
    [[nodiscard]] consteval FactSet without(FactSet other) const noexcept { return FactSet{bits_ & ~other.bits_}; }
    consteval void add(FactSet other) noexcept { bits_ |= other.bits_; }

    [[nodiscard]] friend consteval FactSet operator|(FactSet left, FactSet right) noexcept {
        return FactSet{left.bits_ | right.bits_};
    }
    [[nodiscard]] friend consteval bool operator==(FactSet, FactSet) noexcept = default;
};

// What a byte of a value is (the kinds).
enum class ByteKind : unsigned char {
    any_value,
    checked_value,
    real_value,
    address,
    borrow,
    owner,
    handle,
    shared,
    handed,
    alternative,
    sum_tag,
    slot,
    named_padding,
    unnamed_padding,
};
using ByteKinds = FactSet<ByteKind>;

[[nodiscard]] consteval ByteKinds operator|(ByteKind left, ByteKind right) noexcept {
    return ByteKinds{left} | ByteKinds{right};
}

// Where a byte of a value comes from, when it is not own data (the source).
enum class ByteSource : unsigned char {
    secret,
    sealed,
    outside,
};
using ByteSources = FactSet<ByteSource>;

// What a copy and a move of a value may do.  Each enumerator lets the value do
// more than the one before it.
enum class ByteMovement : unsigned char {
    stays,  // no move: the value stays at its address
    by_code,  // the move, the copy or the end of the value runs code
    deleted_copy,  // the language lets a memcpy copy it, and the class deletes its copy or its assignment
    as_bytes,  // a copy of the bytes is a copy of the value
};

// What the type of an owner states about the storage that it keeps elsewhere.
enum class OwnedStorage : unsigned char {
    counted,  // the type states the largest count of the elements
    uncounted,  // only the run knows the count
};

// Why the bytes of a class have no answer, where a gate can still go on.
enum class ByteStop : unsigned char {
    hidden_state,  // the class is not empty, and reflection shows no part of it
    open_union,
    table_pointer,
};

// What a class holds that a reader of its runs does not see as a value at a byte
// of its own (the shapes).
enum class ByteShape : unsigned char {
    bit_field,  // a named bit-field, which has no byte offset
    empty_member,  // a member of an empty class, whose value is its type alone
};

// Some bytes of a value (the runs).  part is the class of the bytes, or a null
// reflection for a leaf and for a gap.
struct ByteRun final {
    std::size_t first = 0;
    std::size_t bytes = 0;
    std::size_t count = 1;
    ByteKinds kinds{};
    std::meta::info part{};
};

namespace detail {

// The runs that stand in the record, and the most runs of one class.
inline constexpr std::size_t near_run_room = 16;
inline constexpr std::size_t wide_run_room = 512;

// The fields of some runs, in one array for each field, for the reason that
// PartRows of foundation/core/TypeParts.h gives.
template <std::size_t Room>
struct ByteRunRows final {
    std::size_t first[Room]{};
    std::size_t bytes[Room]{};
    std::size_t count[Room]{};
    unsigned kinds[Room]{};
    std::meta::info part[Room]{};

    [[nodiscard]] consteval ByteRun at(std::size_t index) const {
        return ByteRun{first[index], bytes[index], count[index], ByteKinds::of_word(kinds[index]), part[index]};
    }
};

}  // namespace detail

// The record of a type.
struct ByteFacts final {
    detail::ByteRunRows<detail::near_run_room> near{};
    // The kept rows of a class with more than near_run_room runs.
    std::meta::info wide{};
    std::size_t runs = 0;
    ByteKinds kinds{};
    ByteSources sources{};
    FactSet<OwnedStorage> storage{};
    ByteMovement movement = ByteMovement::stays;
    FactSet<ByteShape> shapes{};
    // The reasons of a stop at each depth, and the class of the first one.  A
    // class that hides its state comes before each other one.
    FactSet<ByteStop> stops{};
    std::meta::info stop_class{};
    // An array of bytes or a word cell at a depth, whose words can hold a value
    // of a type argument.
    bool has_raw_words = false;
    // A class that fills a union (fills_union), and a union of slots whose
    // holder keeps the count (counted_slots).
    bool is_union_fill = false;
    bool needs_a_count = false;

    [[nodiscard]] consteval bool holds(ByteKinds asked) const noexcept { return kinds.meets(asked); }
    [[nodiscard]] consteval bool comes_from(ByteSources asked) const noexcept { return sources.meets(asked); }
    [[nodiscard]] consteval bool owns_storage(FactSet<OwnedStorage> asked) const noexcept {
        return storage.meets(asked);
    }
    [[nodiscard]] consteval std::size_t run_count() const noexcept { return runs; }
    [[nodiscard]] consteval ByteRun run(std::size_t index) const {
        if (runs <= detail::near_run_room) return near.at(index);
        return std::meta::extract<detail::ByteRunRows<detail::wide_run_room> const&>(wide).at(index);
    }
};

namespace detail {

// The refusal of a leaf type that no rule names.  The walk instantiates it only
// for such a type, and the messages after the first one name the type, the
// class that holds it and the member.  The condition is false for each type.
template <std::meta::info Leaf, std::meta::info Class, std::meta::info Member>
consteval bool refuse_unruled_leaf_() {
    static_assert(Leaf == std::meta::info{},
                  "byte_facts_of: a value holds bytes of a type that no rule of foundation/core/ByteFacts.h names, so "
                  "no record tells what they are.  Hold the value in a type that a rule names, or add a rule to "
                  "kinds_of_leaf_.  The next messages name the type, the class that holds it, and the member");
    static_assert(Leaf == std::meta::info{}, std::meta::display_string_of(Leaf));
    if constexpr (Class != std::meta::info{}) {
        static_assert(Leaf == std::meta::info{}, std::meta::display_string_of(Class));
        static_assert(Leaf == std::meta::info{}, std::meta::display_string_of(Member));
    }
    return true;
}

template <std::meta::info Leaf, std::meta::info Class, std::meta::info Member>
inline constexpr bool refuses_unruled_leaf_v = refuse_unruled_leaf_<Leaf, Class, Member>();

consteval void stop_at_unruled_leaf_(std::meta::info leaf, std::meta::info holder, std::meta::info member) {
    std::meta::info const arguments[] = {std::meta::reflect_constant(leaf), std::meta::reflect_constant(holder),
                                         std::meta::reflect_constant(member)};
    static_cast<void>(std::meta::extract<bool>(std::meta::substitute(^^refuses_unruled_leaf_v, arguments)));
}

// The refusal of a class with more than wide_run_room runs.
template <class Class>
consteval bool refuse_class_of_many_runs_() {
    static_assert(sizeof(Class) == 0,
                  "the record of the bytes of a class holds at most 512 runs, and this class has more: divide the "
                  "class, or raise wide_run_room of foundation/core/ByteFacts.h");
    return false;
}

template <class Class>
inline constexpr bool refuses_class_of_many_runs_v = refuse_class_of_many_runs_<Class>();

// The type of the numbers that fill a number of several parts, or void for each
// other type.  Reflection names neither form:
//   - The lane of a vector type.  An index reads it, and the type is no array
//     and no pointer.
//   - The part of a complex number, which is its real part and then its imaginary
//     part.  The class std::complex holds one such number.  The operator of GCC
//     also takes a real number and gives the number itself, which has no parts.
//     It refuses a vector with an error, so the index goes first.
template <class Number>
concept HoldsLanes = requires(Number const& lanes) { lanes[0]; };
template <class Number>
struct LaneOf final {
    using type = void;
};
template <HoldsLanes Number>
struct LaneOf<Number> final {
    using type = __remove_cvref(decltype(std::declval<Number const&>()[0]));
};
template <class Number>
    requires(!HoldsLanes<Number>) && requires(Number const& number) {
        requires !std::is_same_v<__remove_cvref(decltype(__real__ number)), Number>;
    }
struct LaneOf<Number> final {
    using type = __remove_cvref(decltype(__real__ std::declval<Number const&>()));
};
template <class Number>
using lane_of_t = typename LaneOf<Number>::type;

// True for a floating type each of whose bits is a value bit.  A type of two,
// four or eight bytes is an interchange format of IEEE 754 or the format of a
// brain float, which fill their bytes.  Each wider one counts as padded, which
// is safe: a long double of x86-64 holds 80 value bits in 16 bytes.
[[nodiscard]] consteval bool is_full_float_(std::meta::info type) { return std::meta::size_of(type) <= 8; }

// The kinds of a type that is no class and no union, or no kind for a type that
// no rule names.  The type is bare, or it is a reference.
[[nodiscard]] consteval ByteKinds kinds_of_leaf_(std::meta::info type) {
    if (type == ^^bool) return ByteKind::checked_value;
    if (type == ^^float || type == ^^double) return ByteKind::real_value;
    if (std::meta::is_integral_type(type) || std::meta::is_reflection_type(type)) return ByteKind::any_value;
    if (std::meta::is_enum_type(type)) {
        return is_checked_enumeration_at(type) ? ByteKind::checked_value : ByteKind::any_value;
    }
    if (std::meta::is_pointer_type(type) || std::meta::is_member_pointer_type(type)
        || std::meta::is_reference_type(type)) {
        return ByteKind::address;
    }
    // A null pointer has one value, and none of its bytes holds it.
    if (std::meta::is_null_pointer_type(type)) return ByteKind::unnamed_padding;
    if (std::meta::is_void_type(type) || std::meta::is_function_type(type)) return ByteKinds{};
    std::meta::info const lane = std::meta::dealias(std::meta::substitute(^^lane_of_t, {type}));
    if (std::meta::is_arithmetic_type(lane)) return kinds_of_leaf_(lane);
    // The query is_floating_point_type of GCC 16 is also true for a complex
    // number, a decimal number and a vector.  The trait is not.
    if (!std::meta::extract<bool>(std::meta::substitute(^^std::is_floating_point_v, {type}))) return ByteKinds{};
    return is_full_float_(type) ? ByteKinds{ByteKind::real_value} : ByteKind::real_value | ByteKind::unnamed_padding;
}

// The movement of a value of the type.  The type keeps its const and its extent,
// because a const value and an array have no assignment.
[[nodiscard]] consteval ByteMovement movement_of_(std::meta::info type) {
    if (std::meta::is_trivially_copyable_type(type) && std::meta::is_trivially_destructible_type(type)
        && std::meta::is_implicit_lifetime_type(type)) {
        bool const has_copy =
            std::meta::is_trivially_copy_constructible_type(type) && std::meta::is_trivially_copy_assignable_type(type);
        return has_copy ? ByteMovement::as_bytes : ByteMovement::deleted_copy;
    }
    return std::meta::is_move_constructible_type(type) ? ByteMovement::by_code : ByteMovement::stays;
}

// True when the state of an owner names facts with a constant layout, so the
// type of the owner states the largest count of its elements.  Such facts hold
// the layout as a static data member.  The facts of a count of the run time have
// only a function that gives the layout of a count (foundation/core/Storage.h).
// The question asks for the type of the address of the member and not for its
// value, so the element of the owner can be a class that the unit only declares.
template <class State>
inline constexpr bool states_constant_layout_v = requires {
    requires std::is_pointer_v<decltype(&State::facts::layout)>
                 && std::is_object_v<std::remove_pointer_t<decltype(&State::facts::layout)>>;
};

// The class that a pointer to a class with a niche of its own converts to, as
// PlainClassTest of foundation/core/TypeParts.h is for a plain class.
struct MemberNicheTest final {
    template <class Class>
        requires NamesMemberNiche<Class>
    consteval MemberNicheTest(Class*) noexcept {}
};

// True when a type argument of the class is the type.  Complexity: linear in
// the template arguments.
[[nodiscard]] consteval bool is_type_argument_(std::meta::info type, std::meta::info specialization) {
    if (!std::meta::has_template_arguments(specialization)) return false;
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(specialization);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (std::meta::is_type(arguments[index]) && ::foundation::reflect::bare_type(arguments[index]) == type) {
            return true;
        }
    }
    return false;
}

// True for a class or a union with a byte of its own that raw words of the
// holder can hold (fits_in_words_ of foundation/core/TypeParts.h).  A class that
// leads back to the holder does not pass, so the fold does not ask for its own
// answer.
[[nodiscard]] consteval bool stands_in_words_(std::meta::info type, std::meta::info holder) {
    return is_class_or_union_(type) && std::meta::is_complete_type(type) && !std::meta::is_empty_type(type)
        && fits_in_words_(type, holder);
}

// True when raw words of the class can hold a value of one of its type
// arguments.  Most classes with raw words name no such argument, and they need
// no list of their arguments.
[[nodiscard]] consteval bool names_a_held_class_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)) return false;
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    std::meta::info const* const first = arguments.data();
    std::size_t const count = arguments.size();
    for (std::size_t index = 0; index < count; ++index) {
        if (!std::meta::is_type(first[index])) continue;
        if (stands_in_words_(::foundation::reflect::bare_type(first[index]), type)) return true;
    }
    return false;
}

// True when the holder of a union with the mark counted_slots can keep the count
// that the mark states: a class of the base with an unsigned member whose
// largest value is not less than the number of the slots.  Complexity: linear
// in the members of the holder.
[[nodiscard]] consteval bool counts_slots_(FoldedClass const& holder, std::size_t slots) {
    if (!::foundation::reflect::is_class_of_the_base_(holder.type)) return false;
    for (std::size_t index = 0; index < holder.members.size(); ++index) {
        std::meta::info const type =
            std::meta::dealias(std::meta::remove_cv(std::meta::type_of(holder.members[index])));
        if (type == ^^bool || !std::meta::is_unsigned_type(type)) continue;
        std::size_t const bits = std::meta::size_of(type) * 8;
        if (bits >= 64 || slots < (std::size_t{1} << bits)) return true;
    }
    return false;
}

// Stops the build at a union with the mark counted_slots that has no such
// holder.  culprit is the holder, or the union itself when it stands alone.
consteval void refuse_slots_with_no_count_(std::meta::info culprit) {
    ::foundation::reflect::refuse_at_compile_time(
        u8"counted_slots: a union of slots stands in no class of the base with a count of its own, so nothing tells "
        u8"which slots hold a value.  Hold the values in a FixedList or a SmallList.  The next message names the class "
        u8"that holds the union",
        culprit);
}

// Adds one run to the rows, which keep the first Room of them.
template <std::size_t Room>
consteval void put_run_(ByteRunRows<Room>& rows, std::size_t index, ByteRun const& run) {
    if (index >= Room) return;
    rows.first[index] = run.first;
    rows.bytes[index] = run.bytes;
    rows.count[index] = run.count;
    rows.kinds[index] = run.kinds.word();
    rows.part[index] = run.part;
}

// True for std::atomic of each type and for std::atomic_flag.  Complexity: two
// compares of a name.
[[nodiscard]] consteval bool is_library_atomic_(std::meta::info type) {
    std::meta::info const named = std::meta::has_template_arguments(type) ? std::meta::template_of(type) : type;
    return (::foundation::reflect::has_identifier_named(named, "atomic")
            || ::foundation::reflect::has_identifier_named(named, "atomic_flag"))
        && ::foundation::reflect::has_identifier_named(std::meta::parent_of(named), "std");
}

// The fact "what each byte of the class is" of foundation/core/TypeFold.h.  Its
// answer is the record, or the rows alone of a class with many runs.
template <class Kept>
struct ByteFold final {
    using Answer = Kept;
    using Inner = ByteFold<ByteFacts>;
    static constexpr FactKey key = FactKey::brand_free;
    static constexpr bool keeps_rows_alone = !__is_same(Kept, ByteFacts);

    struct State final {
        FoldedClass const& folded;
        ByteFacts facts{};
        ByteRunRows<keeps_rows_alone ? wide_run_room : 1> wide_rows{};
        // The first bit after each part so far, in the order of the places.
        std::size_t bit_end = 0;
        bool is_union = false;
        // An owner whose own addresses name its storage: no cell, whose value
        // can be the address of a different object.
        bool owns_words = false;
        bool ends_in_bit_field = false;
        // What the members of a union tell about the bytes after a shorter one.
        bool is_filled = false;
        bool is_each_member_full = true;
    };

    static consteval void add_run_(State& state, ByteRun const& run) {
        if constexpr (keeps_rows_alone) {
            put_run_(state.wide_rows, state.facts.runs, run);
        } else {
            put_run_(state.facts.near, state.facts.runs, run);
        }
        ++state.facts.runs;
        state.facts.kinds.add(run.kinds);
        state.ends_in_bit_field = false;
    }

    // Adds the kinds to the last run, and moves its end to the byte, when the
    // byte is past it.
    template <std::size_t Room>
    static consteval void widen_last_(ByteRunRows<Room>& rows, std::size_t runs, std::size_t end, ByteKinds kinds) {
        if (runs == 0 || runs > Room) return;
        std::size_t const last = runs - 1;
        if (end > rows.first[last] + rows.bytes[last]) rows.bytes[last] = end - rows.first[last];
        rows.kinds[last] |= kinds.word();
    }
    static consteval void widen_last_run_(State& state, std::size_t end, ByteKinds kinds) {
        state.facts.kinds.add(kinds);
        if constexpr (keeps_rows_alone) {
            widen_last_(state.wide_rows, state.facts.runs, end, kinds);
        } else {
            widen_last_(state.facts.near, state.facts.runs, end, kinds);
        }
    }

    // Names the bits up to the bit that no part holds.
    static consteval void close_gap_(State& state, std::size_t bit) {
        if (bit <= state.bit_end) return;
        // A gap inside a byte belongs to the run of the bit-field before it.
        if (state.bit_end % 8 != 0) widen_last_run_(state, 0, ByteKind::unnamed_padding);
        std::size_t const first = (state.bit_end + 7) / 8;
        if (bit / 8 > first) add_run_(state, ByteRun{first, bit / 8 - first, 1, ByteKind::unnamed_padding, {}});
        state.facts.kinds.add(ByteKind::unnamed_padding);
        state.bit_end = bit;
    }

    // Joins what a part at any place tells about the whole class.
    static consteval void join_summary_(ByteFacts& facts, ByteFacts const& inner) {
        facts.sources.add(inner.sources);
        facts.storage.add(inner.storage);
        facts.shapes.add(inner.shapes);
        bool const hides_first =
            inner.stops.meets(ByteStop::hidden_state) && !facts.stops.meets(ByteStop::hidden_state);
        if (facts.stops.is_empty() || hides_first) facts.stop_class = inner.stop_class;
        facts.stops.add(inner.stops);
        facts.has_raw_words = facts.has_raw_words || inner.has_raw_words;
    }

    static consteval void add_stop_(State& state, ByteStop stop) {
        if (state.facts.stops.is_empty()) state.facts.stop_class = state.folded.type;
        state.facts.stops.add(stop);
    }

    // The kinds of a part, with what the class that holds it states about its
    // own words.
    [[nodiscard]] static consteval ByteKinds kinds_in_class_(State const& state, PartPlace const& place,
                                                             ByteKinds kinds, bool is_class) {
        TypeParts const& marks = state.folded.marks;
        if (kinds.meets(ByteKind::address)) {
            if (marks.is_borrow) {
                kinds = kinds.without(ByteKind::address) | ByteKind::borrow;
            } else if (state.owns_words
                       && (!is_class || place.is_base || !is_type_argument_(place.type, state.folded.type))) {
                // A part of the type of an argument is an element, and its
                // address is no word of the owner.
                kinds = kinds.without(ByteKind::address) | ByteKind::owner;
            }
        }
        if (marks.owns_number && !is_class && kinds.meets(ByteKind::any_value)) kinds = ByteKind::handle;
        if (marks.is_payload_cell) kinds.add(ByteKind::shared);
        if (marks.is_handoff_cell) kinds.add(ByteKind::handed);
        if (state.is_union) kinds.add(ByteKind::alternative);
        if (marks.holds_closed_tag) kinds.add(ByteKind::sum_tag);
        if (marks.has_counted_slots) kinds.add(ByteKind::slot);
        return kinds;
    }

    // The fields of a bit-field share a byte, so fields that touch make one run.
    // A field that starts inside a byte after a gap shares that byte with the
    // bits of the gap.
    static consteval void join_bit_field_(State& state, PartPlace const& place, ByteKinds kinds) {
        if (place.first_bit > state.bit_end && place.first_bit % 8 != 0) kinds.add(ByteKind::unnamed_padding);
        close_gap_(state, place.first_bit);
        std::size_t const first = place.first_bit / 8;
        std::size_t const end = (place.first_bit + place.bit_count + 7) / 8;
        state.facts.shapes.add(ByteShape::bit_field);
        if (state.ends_in_bit_field) {
            widen_last_run_(state, end, kinds);
        } else {
            add_run_(state, ByteRun{first, end - first, 1, kinds, {}});
        }
        state.ends_in_bit_field = true;
        state.bit_end = place.first_bit + place.bit_count;
    }

    static consteval void join_member_of_union_(State& state, PartPlace const& place, ByteKinds kinds, bool is_fill) {
        std::size_t const size = place.bytes * place.count;
        bool const is_full = !place.is_bit_field && size == std::meta::size_of(state.folded.type);
        state.is_filled = state.is_filled || (is_full && is_fill);
        state.is_each_member_full = state.is_each_member_full && is_full;
        std::meta::info const part = is_class_or_union_(place.type) ? place.type : std::meta::info{};
        add_run_(state, ByteRun{0, place.bytes, place.count, kinds, part});
    }

    static consteval void join_(State& state, PartPlace const& place, ByteKinds kinds, bool is_class, bool is_fill) {
        // Padding holds plain integers.  A marked member of another type keeps
        // its kinds, so the mark hides no gap and no address.
        bool const can_be_pad = !place.is_base && kinds == ByteKinds{ByteKind::any_value};
        if (can_be_pad && ::foundation::reflect::carries_annotation(place.part, ^^pad_part)) {
            kinds = ByteKind::named_padding;
        } else {
            kinds = kinds_in_class_(state, place, kinds, is_class);
        }
        if (state.is_union) return join_member_of_union_(state, place, kinds, is_fill);
        if (place.is_bit_field) return join_bit_field_(state, place, kinds);
        close_gap_(state, place.first * 8);
        add_run_(state,
                 ByteRun{place.first, place.bytes, place.count, kinds, is_class ? place.type : std::meta::info{}});
        std::size_t const end = (place.first + place.bytes * place.count) * 8;
        if (end > state.bit_end) state.bit_end = end;
    }

    // The record of a class that hides its state: no byte of it has a name, and
    // each one can come from each source.  So a gate that asks for a secret, for a
    // value that only a door makes or for a value from outside stays closed, also
    // after the stop of the build.
    [[nodiscard]] static consteval Kept answer_for_hidden_state(std::meta::info type) {
        if constexpr (keeps_rows_alone) {
            return Kept{};
        } else {
            ByteFacts facts{};
            facts.movement = movement_of_(type);
            facts.kinds = ByteKind::unnamed_padding;
            facts.sources = ByteSources{ByteSource::secret} | ByteSource::sealed | ByteSource::outside;
            facts.stops = ByteStop::hidden_state;
            facts.stop_class = type;
            facts.runs = 1;
            put_run_(facts.near, 0, ByteRun{0, std::meta::size_of(type), 1, facts.kinds, {}});
            return facts;
        }
    }

    static consteval void open_class(State& state) {
        FoldedClass const& folded = state.folded;
        TypeParts const& marks = folded.marks;
        state.is_union = std::meta::is_union_type(folded.type);
        state.owns_words = marks.is_storage_owner && !marks.states_cell && !state.is_union;
        ByteFacts& facts = state.facts;
        facts.movement = movement_of_(folded.type);
        facts.is_union_fill = marks.is_union_fill;
        facts.needs_a_count = state.is_union && marks.has_counted_slots;
        facts.has_raw_words = is_word_cell_(folded.type);
        // An atomic of the library has no copy and no move, so only a class that
        // stays asks for the compare of its name.
        if (facts.movement == ByteMovement::stays && is_library_atomic_(folded.type)) {
            facts.kinds.add(ByteKind::shared);
        }
        if (marks.states_secret) {
            check_secret_shape_(folded.type);
            facts.sources.add(ByteSource::secret);
        }
        if (marks.is_sealed) facts.sources.add(ByteSource::sealed);
        if (marks.is_from_outside) facts.sources.add(ByteSource::outside);
        if (state.is_union && !marks.holds_closed_tag && !marks.has_counted_slots) {
            add_stop_(state, ByteStop::open_union);
        }
        if (std::meta::is_polymorphic_type(folded.type)) {
            add_stop_(state, ByteStop::table_pointer);
            facts.kinds.add(ByteKind::address);
            state.bit_end = sizeof(void*) * 8;
        }
    }

    static consteval void join_leaf(State& state, PartPlace const& place) {
        ByteKinds const kinds =
            place.is_reference ? ByteKinds{ByteKind::address} : ::foundation::core::detail::kinds_of_leaf_(place.type);
        if (kinds.is_empty()) stop_at_unruled_leaf_(place.type, state.folded.type, place.part);
        bool const is_raw = place.is_array && is_byte_type_(place.type);
        state.facts.has_raw_words = state.facts.has_raw_words || is_raw;
        join_(state, place, kinds, false, is_raw);
    }

    static consteval void join_class(State& state, PartPlace const& place, ByteFacts const& inner) {
        join_summary_(state.facts, inner);
        if (inner.needs_a_count && (place.is_array || !counts_slots_(state.folded, inner.run(0).count))) {
            refuse_slots_with_no_count_(state.folded.type);
        }
        if (place.is_virtual_base) {
            // The table of the class tells where the base stands.
            add_stop_(state, ByteStop::table_pointer);
            state.facts.kinds.add(inner.kinds | ByteKind::address);
            return;
        }
        bool const is_empty = std::meta::is_empty_type(place.type);
        if (is_empty && !place.is_base) state.facts.shapes.add(ByteShape::empty_member);
        // Only a door gives a value of such a class, so only a door gives a value
        // of its holder.
        if (is_empty && !is_free_empty_class_at(place.type)) state.facts.sources.add(ByteSource::sealed);
        if (is_empty && !place.is_array) {
            // While the empty member of a union lives, no byte of a longer one
            // has a name.
            if (state.is_union) state.is_each_member_full = false;
            return;
        }
        ByteKinds const kinds = inner.is_union_fill ? ByteKinds{ByteKind::named_padding} : inner.kinds;
        join_(state, place, kinds, true, inner.is_union_fill);
    }

    // Raw words hold a value of each type argument that the class states as its
    // element, and a class that states none can hold a value of each argument:
    // the rule of list_held_values_ of foundation/core/TypeWalk.h.
    static consteval void join_slots_(State& state) {
        FoldedClass const& folded = state.folded;
        TypeParts const& marks = folded.marks;
        TypeParts listed{};
        PartList<near_part_room> list{listed.near};
        list_arguments_(listed, list, folded.type);
        listed.size = list.size();
        TypeParts const& parts =
            listed.size <= near_part_room ? listed : std::meta::extract<TypeParts const&>(kept_parts_of(folded.type));
        PartRun const run = parts.run();
        for (std::size_t index = 0; index < parts.argument_count; ++index) {
            TypePart const argument = run[index];
            if (argument.has(PartFact::was_reference) || !stands_in_words_(argument.type, folded.type)) continue;
            if (marks.states_by_arguments && !argument.has(PartFact::is_owned)) continue;
            if (marks.is_payload_cell && !argument.has(PartFact::is_first)) continue;
            ByteFacts const inner = ::foundation::core::detail::fact_of_class_<ByteFold<ByteFacts>>(argument.type);
            join_summary_(state.facts, inner);
            state.facts.kinds.add(inner.kinds | ByteKind::slot);
        }
    }

    // Tells whether the owner states the count of its storage elsewhere.  An
    // owner with no core and with no address, such as a Lazy, keeps none.
    static consteval void join_storage_(State& state) {
        if (!state.owns_words) return;
        std::meta::info const storage_state = state.folded.storage_state;
        if (storage_state == std::meta::info{}) {
            if (state.facts.holds(ByteKind::owner) && state.facts.storage.is_empty()) {
                state.facts.storage.add(OwnedStorage::uncounted);
            }
            return;
        }
        bool const is_counted =
            std::meta::extract<bool>(std::meta::substitute(^^states_constant_layout_v, {storage_state}));
        state.facts.storage.add(is_counted ? OwnedStorage::counted : OwnedStorage::uncounted);
    }

    [[nodiscard]] static consteval Kept close_class(State& state) {
        ByteFacts& facts = state.facts;
        std::meta::info const type = state.folded.type;
        std::size_t const bits = std::meta::size_of(type) * 8;
        if (state.is_union) {
            bool const names_each_byte = state.is_filled || (state.is_each_member_full && facts.runs != 0);
            if (!names_each_byte) facts.kinds.add(ByteKind::unnamed_padding);
        } else {
            close_gap_(state, bits);
        }
        if (state.folded.marks.is_borrow) facts.kinds.add(ByteKind::borrow);
        if (std::meta::is_class_type(type)
            && std::meta::is_convertible_type(std::meta::add_pointer(type), ^^MemberNicheTest)) {
            facts.kinds.add(ByteKind::checked_value);
        }
        if (facts.has_raw_words && names_a_held_class_(type)) join_slots_(state);
        join_storage_(state);
        if constexpr (keeps_rows_alone) {
            return state.wide_rows;
        } else {
            if (facts.runs > near_run_room) {
                std::meta::info const arguments[] = {type};
                if (facts.runs > wide_run_room) {
                    static_cast<void>(
                        std::meta::extract<bool>(std::meta::substitute(^^refuses_class_of_many_runs_v, arguments)));
                }
                facts.wide = std::meta::substitute(^^kept_fact_v, {^^ByteFold<ByteRunRows<wide_run_room>>, type});
            }
            return facts;
        }
    }
};

// The record of a class or a union, whose type is bare.  The function names the
// fold through its reflection.  A call by the name instantiates the fold in each
// unit that includes this header, also in a unit that asks no question.
[[nodiscard]] consteval ByteFacts read_class_facts_(std::meta::info element) {
    using Reader = ByteFacts (*)(std::meta::info);
    std::meta::info const arguments[] = {^^ByteFold<ByteFacts>};
    return std::meta::extract<Reader>(std::meta::substitute(^^fact_of_class_, arguments))(element);
}

// The record of a type, also of a class that hides its state, for a gate that
// answers no at such a class.  The movement is that of the type as it is
// spelled.
[[nodiscard]] consteval ByteFacts read_each_byte_facts_(std::meta::info spelled) {
    std::meta::info const named = std::meta::dealias(spelled);
    std::meta::info const element =
        std::meta::dealias(std::meta::remove_cv(std::meta::remove_all_extents(std::meta::remove_cv(named))));
    ByteFacts facts{};
    if (is_class_or_union_(element)) {
        facts = read_class_facts_(element);
        if (element != named) facts.movement = movement_of_(named);
        return facts;
    }
    facts.kinds = kinds_of_leaf_(element);
    facts.movement = movement_of_(named);
    if (std::meta::is_void_type(element) || std::meta::is_function_type(element)) return facts;
    if (facts.kinds.is_empty()) stop_at_unruled_leaf_(element, std::meta::info{}, std::meta::info{});
    std::size_t const bytes = std::meta::is_reference_type(element) ? sizeof(void*) : std::meta::size_of(element);
    facts.runs = 1;
    put_run_(facts.near, 0, ByteRun{0, bytes, 1, facts.kinds, {}});
    return facts;
}

// The record of a type, for a gate that answers for each other type (the types
// with no answer).  A class that hides its state stops the build, with the
// message of the walk engine: it can hide a secret or an address.
[[nodiscard]] consteval ByteFacts read_byte_facts_(std::meta::info spelled) {
    ByteFacts const facts = read_each_byte_facts_(spelled);
    if (facts.stops.meets(ByteStop::hidden_state)) stop_at_unread_class_(facts.stop_class);
    return facts;
}

// Stops the build at a record with a reason to stop.
consteval void refuse_bytes_with_no_answer_(ByteFacts const& facts) {
    if (facts.stops.meets(ByteStop::open_union)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"byte_facts_of: a value holds a union with no mark closed_tag, so nothing tells which member its bytes "
            u8"hold.  Hold the value in a OneOf, an Option or a Result.  The next message names the union",
            facts.stop_class);
    }
    if (facts.stops.meets(ByteStop::table_pointer)) {
        ::foundation::reflect::refuse_at_compile_time(
            u8"byte_facts_of: a class of the value has a virtual function or a virtual base, so its bytes hold the "
            u8"address of a table of the program.  Dispatch on an enumeration in place of it.  The next message names "
            u8"the class",
            facts.stop_class);
    }
}

}  // namespace detail

// The record of the bytes of a type.  A type with no answer stops the build.
// Complexity: linear in the parts of each class that the unit asks about for
// the first time, and constant for each later question.
[[nodiscard]] consteval ByteFacts byte_facts_of(std::meta::info type) {
    ByteFacts const facts = detail::read_byte_facts_(type);
    if (facts.needs_a_count) detail::refuse_slots_with_no_count_(type);
    if (!facts.stops.is_empty()) detail::refuse_bytes_with_no_answer_(facts);
    return facts;
}

// A value whose bytes come from outside the process, as the tag of its carrier
// says, such as a Tagged of a BoundaryTag of fixy/Tagged.h.  A door at the
// boundary of the process asks it of what it gives, so no caller reads such
// bytes as own data.
template <class T>
concept OutsideData = byte_facts_of(^^T).comes_from(ByteSource::outside);

// A type that holds a word of a cell that threads write with atomic steps, such as
// an Atomic, or that one thread hands to the next one, such as a RingCell.  An array
// of such cells and a class with such a member are of this kind too.  GCC calls such a
// class trivially copyable when it deletes each copy, so that trait lets a plain
// read of its bytes through.  Each door that reads or writes the bytes of an object
// with plain accesses refuses such a type: bit_cast and decode of
// foundation/core/Scalar.h, bytes of foundation/core/Algorithms.h and zeroize_bytes
// of foundation/core/Zeroize.h.  A key class deletes its copies too, but it holds no
// such cell, so zeroize_bytes takes it.
template <class T>
concept HoldsSharedCell = detail::read_each_byte_facts_(^^T).holds(ByteKind::shared | ByteKind::handed);

// The reason of the deleted twin of such a door.
#define CRUCIBLE_SHARED_CELL_REFUSAL                                                                                 \
    "these bytes hold a cell that other threads write, so a plain access of them is a data race: load or store the " \
    "value through the doors of the cell"

}  // namespace foundation::core
