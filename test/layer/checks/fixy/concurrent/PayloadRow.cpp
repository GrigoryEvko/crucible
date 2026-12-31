// The compile-time checks of fixy/concurrent/PayloadRow.h.

#include <fixy/concurrent/PayloadRow.h>
#include <foundation/core/Keyed.h>

namespace fixy::concurrent {

namespace detail {

static_assert(rosters_are_disjoint(), "A payload family is on two of the four rosters, or twice on one, so the "
                                      "order in which payload_row checks them decides the answer.  Each family "
                                      "belongs to exactly one: it carries a row, it hides a payload, its parts "
                                      "are its type arguments, or it is a leaf.");

static_assert(sizeof(argument_carrying_payload_families) == 5 * sizeof(std::meta::info),
              "Five families have their type arguments as their parts: a Record, a OneOf, a FixedColumns, a "
              "ChunkQueue and an ArenaKept.  The walk reads each type argument and no value argument, such as the "
              "capacity of a FixedColumns.  A new family is one roster line plus this pin.");

}  // namespace detail

namespace detail::payload_row_self_test {

namespace eff = ::foundation::effects;

// ── leaves by construction: not specializations ──────────────────────
static_assert(std::is_same_v<payload_row_t<int>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<double>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<char>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<void*>, eff::Row<>>);

struct UserPod {
    int x = 0;
    double y = 0.0;
};
static_assert(std::is_same_v<payload_row_t<UserPod>, eff::Row<>>);

// ── a computation carries its own row ───────────────────────────────
static_assert(std::is_same_v<payload_row_t<eff::Computation<eff::Row<>, int>>, eff::Row<>>);
static_assert(
    std::is_same_v<payload_row_t<eff::Computation<eff::Row<eff::Effect::Bg>, int>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<eff::Computation<eff::Row<eff::Effect::Alloc, eff::Effect::IO>, int>>,
                             eff::Row<eff::Effect::Alloc, eff::Effect::IO>>);

// ── a capability conveys the effect ─────────────────────────────────
static_assert(
    std::is_same_v<payload_row_t<eff::Capability<eff::Effect::Alloc, eff::Bg>>, eff::Row<eff::Effect::Alloc>>);
static_assert(std::is_same_v<payload_row_t<eff::Capability<eff::Effect::IO, eff::Init>>, eff::Row<eff::Effect::IO>>);

// ── a bare tag carries the row of its effect ────────────────────────
static_assert(std::is_same_v<payload_row_t<eff::cap::Alloc>, eff::Row<eff::Effect::Alloc>>);
static_assert(std::is_same_v<payload_row_t<eff::cap::IO>, eff::Row<eff::Effect::IO>>);
static_assert(std::is_same_v<payload_row_t<eff::cap::Block>, eff::Row<eff::Effect::Block>>);
static_assert(std::is_same_v<payload_row_t<eff::cap::Nondet>, eff::Row<eff::Effect::Nondet>>);
static_assert(std::is_same_v<payload_row_t<eff::cap::Block const*>, eff::Row<eff::Effect::Block>>);
// The walk reads the tag of each effect that has one.
template <eff::Effect E>
[[nodiscard]] consteval bool reads_its_tag() {
    if constexpr (eff::HasBareTag<E>) {
        return effect_mask_of_bare_tag(std::meta::dealias(^^eff::bare_tag_t<E>)) == effect_bit(E);
    } else {
        return true;
    }
}
template <eff::Effect... Es>
[[nodiscard]] consteval bool reads_each_tag() {
    return sizeof...(Es) == eff::effect_count && (reads_its_tag<Es>() && ...);
}
static_assert(reads_each_tag<eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Bg,
                             eff::Effect::Init, eff::Effect::Test, eff::Effect::Nondet, eff::Effect::Div>());
class HoldsTag {
public:
    explicit HoldsTag(eff::cap::Block block) noexcept : block_{block} {}

private:
    eff::cap::Block block_;
};
static_assert(std::is_same_v<payload_row_t<HoldsTag>, eff::Row<eff::Effect::Block>>);
static_assert(
    std::is_same_v<payload_row_t<::foundation::core::Option<eff::cap::Nondet>>, eff::Row<eff::Effect::Nondet>>);
// An empty class that is no bare tag carries no row.
struct EmptyClass {};
static_assert(std::is_same_v<payload_row_t<EmptyClass>, eff::Row<>>);

// ── a transparent wrapper reports what it hides ─────────────────────
//
// One Graded entry covers every band, so no band needs an arm of its
// own.
using BgComp = eff::Computation<eff::Row<eff::Effect::Bg>, int>;

// A FixedArray reports the row of its element.
static_assert(std::is_same_v<payload_row_t<::foundation::core::FixedArray<BgComp, 2>>, eff::Row<eff::Effect::Bg>>);

// A holder Keyed reports what its owner reports: the row of the elements of a
// FixedArray or of a HeapArray, alone and as a member of a class.  The walk
// reads the owner by its own family, so it refuses a holder of an owner that
// it refuses alone: an array of borrows, an array of a wrapper on no roster,
// and an owner whose family is on no roster.
using ::foundation::core::FixedArray;
using ::foundation::core::Keyed;
struct PayloadKeyBrand final {};
static_assert(std::is_same_v<payload_row_t<Keyed<FixedArray<BgComp, 2>, PayloadKeyBrand>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<Keyed<FixedArray<int, 2>, PayloadKeyBrand>>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<Keyed<::foundation::core::HeapArray<BgComp>, PayloadKeyBrand>>,
                             eff::Row<eff::Effect::Bg>>);
struct HoldsHolder {
    int tag = 0;
    Keyed<FixedArray<BgComp, 2>, PayloadKeyBrand> held;
};
static_assert(std::is_same_v<payload_row_t<HoldsHolder>, eff::Row<eff::Effect::Bg>>);
using HeldBorrow = ::foundation::core::Ref<int, PayloadKeyBrand>;
static_assert(!payload_row_is_classified<FixedArray<HeldBorrow, 2>>()
                  && !payload_row_is_classified<Keyed<FixedArray<HeldBorrow, 2>, PayloadKeyBrand>>(),
              "an array of Refs holds borrows of objects that no part of the payload owns, alone and in a holder");
template <class T>
struct OnNoRoster {
    using value_type = T;
};
static_assert(!payload_row_is_classified<FixedArray<OnNoRoster<BgComp>, 2>>()
                  && !payload_row_is_classified<Keyed<FixedArray<OnNoRoster<BgComp>, 2>, PayloadKeyBrand>>(),
              "an array of a wrapper on no roster is refused, alone and in a holder: a holder adds no answer of its "
              "own");
static_assert(!payload_row_is_classified<Keyed<OnNoRoster<BgComp>, PayloadKeyBrand>>(),
              "a holder hides its owner and no more, so an owner on no roster is refused");

static_assert(std::is_same_v<payload_row_t<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, int>>, eff::Row<>>);
static_assert(
    std::is_same_v<payload_row_t<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, BgComp>>, eff::Row<eff::Effect::Bg>>,
    "A band over an engaged computation must report the computation's row.  A band that reported "
    "the empty row would hide the effect it wraps.");
static_assert(std::is_same_v<payload_row_t<::fixy::Secret<BgComp>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::fixy::Stale<BgComp>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::fixy::Secret<int>>, eff::Row<>>);

// A stack of wrappers reports the row at the bottom, however deep.
static_assert(std::is_same_v<payload_row_t<::fixy::Secret<::fixy::Stale<BgComp>>>, eff::Row<eff::Effect::Bg>>);
static_assert(
    std::is_same_v<payload_row_t<::fixy::Stale<::fixy::Secret<::fixy::DetSafe<::fixy::DetSafeTier_v::Pure, BgComp>>>>,
                   eff::Row<eff::Effect::Bg>>);

// ── an Option hides its payload, and refuses an address ─────────────
//
// An Option holds its payload by value, so an Option of an owner answers for
// what the owner holds.  An Option of an address is refused.  An Option of a
// borrow of the base is refused where the walk reaches the borrow, whose
// family is on no roster.
static_assert(std::is_same_v<payload_row_t<::foundation::core::Option<BgComp>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::foundation::core::Option<::foundation::core::Box<BgComp>>>,
                             eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::foundation::core::Option<int>>, eff::Row<>>);

// A share of a shared arena names one object, so it answers for that object.
struct[[= ::foundation::brand::arena_family_brand{}]] ShareTag final {};
static_assert(
    std::is_same_v<payload_row_t<::foundation::core::ArenaKept<BgComp const, ShareTag>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::foundation::core::ArenaKept<int const, ShareTag>>, eff::Row<>>);
static_assert(!payload_row_is_classified<::foundation::core::Option<int const*>>(),
              "an Option of an address holds a borrow of an object that no part of the payload owns");
struct borrowed_brand {};
static_assert(!payload_row_is_classified<::foundation::core::Option<::foundation::core::Ref<int, borrowed_brand>>>(),
              "an Option of a Ref holds a borrow of an object that no part of the payload owns");

// ── a run of an arena hides its elements, as a RunSet does ──────────
//
// A run reports the row of its element.  It opens the walk no wider than a
// RunSet: the walk refuses an element that it refuses alone, such as a
// borrow, also through a run and through a class that holds the run, as a
// BuiltRegion holds its runs.
struct run_brand {};
static_assert(
    std::is_same_v<payload_row_t<::foundation::core::ArenaRun<BgComp, run_brand>>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::foundation::core::ArenaRun<int const, run_brand>>, eff::Row<>>);
using RunOfBorrows = ::foundation::core::ArenaRun<::foundation::core::Ref<int, run_brand>, run_brand>;
static_assert(!payload_row_is_classified<RunOfBorrows>(),
              "a run of Refs holds borrows of objects that no part of the payload owns");
struct HoldsRunOfBorrows {
    RunOfBorrows run{};
};
static_assert(!payload_row_is_classified<HoldsRunOfBorrows>(),
              "a class that holds a run of Refs holds borrows of objects that no part of the payload owns");

// ── a parcel of an arena hides the elements of its runs ─────────────
//
// A parcel reports the row of each element type, and the walk refuses an
// element that it refuses alone.  A holder of an Option of a parcel, as a
// BuiltRegion holds its parcel, answers the same.  The walk opens no door
// that Sendable shuts: a parcel of an element that is not Sendable stays no
// payload of a Box channel (neg_box_channel_of_parcel_with_unsendable_second_element).
struct[[= ::foundation::brand::arena_family_brand{}]] parcel_family final {};
using RowParcel = ::foundation::core::ArenaParcel<parcel_family, BgComp, int>;
static_assert(std::is_same_v<payload_row_t<RowParcel>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<::foundation::core::ArenaParcel<parcel_family, int, double>>, eff::Row<>>);
struct HoldsParcel {
    ::foundation::core::Option<RowParcel> parcel{};
};
static_assert(std::is_same_v<payload_row_t<HoldsParcel>, eff::Row<eff::Effect::Bg>>);
using ParcelOfBorrows =
    ::foundation::core::ArenaParcel<parcel_family, int, ::foundation::core::Ref<int, parcel_family>>;
static_assert(!payload_row_is_classified<ParcelOfBorrows>(),
              "a parcel of Refs holds borrows of objects that no part of the payload owns");

// ── the parts of a product and of columns are their type arguments ──
//
// A Record, a FixedColumns and a ChunkQueue report the row of each type argument,
// and test/fixy/test_payload_row.cpp reads the first two.  The capacity of a
// FixedColumns and the rows of a chunk are values and hold no row.  A HeapColumns
// reports the row of the element of each column.  Its place is a type argument that
// is no part, so the token Alloc gives it no effect.  The walk refuses a part that it
// refuses alone, such as a borrow, in each of the four families.
struct columns_brand {};
using ColumnBorrow = ::foundation::core::Ref<int, columns_brand>;
static_assert(std::is_same_v<payload_row_t<::foundation::core::FixedColumns<4, int>>, eff::Row<>>,
              "the capacity of a FixedColumns is a value argument, and the walk reads no value argument");
static_assert(!payload_row_is_classified<::foundation::core::Record<int, ColumnBorrow>>(),
              "a Record of a Ref holds a borrow of an object that no part of the payload owns");
static_assert(std::is_same_v<payload_row_t<::foundation::core::OneOf<int, RowParcel>>, eff::Row<eff::Effect::Bg>>,
              "a OneOf reports the row of each alternative");
static_assert(!payload_row_is_classified<::foundation::core::OneOf<int, ColumnBorrow>>(),
              "a OneOf of a Ref holds a borrow of an object that no part of the payload owns");
static_assert(!payload_row_is_classified<::foundation::core::HeapColumns<int, ColumnBorrow>>(),
              "a column of Refs holds borrows of objects that no part of the payload owns");
static_assert(std::is_same_v<payload_row_t<::foundation::core::HeapColumns<int, double>>, eff::Row<>>,
              "the place of the columns is the token of an effect, and it is no part of the columns");

// The word of a member hides no payload: an owner with each word reports the row of an
// owner of a function.
template <class Word>
inline constexpr bool word_keeps_the_row =
    std::is_same_v<payload_row_t<::foundation::core::HeapColumnsOf<Word, int, RowParcel>>, eff::Row<eff::Effect::Bg>>
    && std::is_same_v<payload_row_t<::foundation::core::Box<RowParcel, Word>>, eff::Row<eff::Effect::Bg>>
    && std::is_same_v<payload_row_t<::foundation::core::HeapArray<RowParcel, Word>>, eff::Row<eff::Effect::Bg>>
    && !payload_row_is_classified<::foundation::core::Box<ColumnBorrow, Word>>();
static_assert(word_keeps_the_row<::foundation::core::HandedOn> && word_keeps_the_row<::foundation::core::WithHolder>
              && word_keeps_the_row<::foundation::core::UntilReplaced>);
static_assert(
    !payload_row_is_classified<::foundation::core::FixedColumns<4, int, ::foundation::core::Option<ColumnBorrow>>>(),
    "a column of Options of Refs holds borrows of objects that no part of the payload owns");
static_assert(std::is_same_v<payload_row_t<::foundation::core::ChunkQueue<4, int, double>>, eff::Row<>>,
              "the rows of a chunk are a value argument, and the walk reads no value argument");
static_assert(
    !payload_row_is_classified<::foundation::core::ChunkQueue<4, int, ::foundation::core::Option<ColumnBorrow>>>(),
    "a queue of Options of Refs holds borrows of objects that no part of the payload owns");

// ── a rostered leaf reports nothing, and says so deliberately ───────
static_assert(std::is_same_v<payload_row_t<::foundation::core::Saturated<unsigned>>, eff::Row<>>);

// A packed word holds one unsigned word, and its field tags are names only.
struct LowField final {};
struct HighField final {};
using TwoFieldWord = ::foundation::core::PackedWord<unsigned short, ::foundation::core::BitField<LowField, 4>,
                                                    ::foundation::core::BitField<HighField, 4>>;
static_assert(std::is_same_v<payload_row_t<TwoFieldWord>, eff::Row<>>);
static_assert(payload_row_is_classified<TwoFieldWord>());

// A plain class that holds a packed word answers for the word.
struct HoldsPackedWord {
    TwoFieldWord word{};
};
static_assert(std::is_same_v<payload_row_t<HoldsPackedWord>, eff::Row<>>);

// ── the gate itself ─────────────────────────────────────────────────
//
// What the gate admits, and what it refuses.  The refusals are the
// property the roster exists for: the primary template is not an answer.
static_assert(payload_row_is_classified<int>());
static_assert(payload_row_is_classified<UserPod>());
static_assert(payload_row_is_classified<eff::Computation<eff::Row<>, int>>());
static_assert(payload_row_is_classified<eff::Capability<eff::Effect::Alloc, eff::Bg>>());
static_assert(payload_row_is_classified<::fixy::Secret<int>>());
static_assert(payload_row_is_classified<::foundation::core::Saturated<unsigned>>());

// ── a plain class answers for what it holds ─────────────────────────
struct HoldsEngaged {
    int tag = 0;
    BgComp held;
};
struct DerivesEngaged : BgComp {};
struct PointsAtCapability {
    eff::Capability<eff::Effect::IO, eff::Init> const* held = nullptr;
};
struct HoldsTwoRows {
    HoldsEngaged first;
    ::fixy::DetSafe<::fixy::DetSafeTier_v::NonDeterministicSyscall, eff::Capability<eff::Effect::Alloc, eff::Bg>>
        second[2];
};
struct SelfReferential {
    SelfReferential* next = nullptr;
    int value = 0;
};
static_assert(std::is_same_v<payload_row_t<HoldsEngaged>, eff::Row<eff::Effect::Bg>>,
              "A member's row is the class's row.  The empty row here is the fail-open answer this walk "
              "replaced.");
static_assert(std::is_same_v<payload_row_t<DerivesEngaged>, eff::Row<eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<PointsAtCapability>, eff::Row<eff::Effect::IO>>);
static_assert(std::is_same_v<payload_row_t<HoldsTwoRows>, eff::Row<eff::Effect::Alloc, eff::Effect::Bg>>);
static_assert(std::is_same_v<payload_row_t<SelfReferential>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<eff::Capability<eff::Effect::IO, eff::Init>*>, eff::Row<eff::Effect::IO>>);

// A carrier at the empty row still conveys what its payload conveys.
static_assert(std::is_same_v<payload_row_t<eff::Computation<eff::Row<>, eff::Capability<eff::Effect::IO, eff::Bg>>>,
                             eff::Row<eff::Effect::IO>>);
static_assert(std::is_same_v<payload_row_t<eff::Computation<eff::Row<eff::Effect::Bg>, HoldsEngaged>>,
                             eff::Row<eff::Effect::Bg>>);

// ── what the walk refuses outside the rosters ───────────────────────
struct OnlyDeclared;
static_assert(!payload_row_is_classified<OnlyDeclared*>(),
              "a class that is only declared cannot say what it holds, so a pointer to it is refused.");
struct HoldsOnlyAnUnnamedBitField {
    unsigned : 8;
};
static_assert(!payload_row_is_classified<HoldsOnlyAnUnnamedBitField>(),
              "a class with state that the walk cannot read is refused.");

// A lambda is a class whose captures are its members, so it conveys the row
// of what it captures.
inline constexpr auto captures_state = [held = 7] { return held; };
inline constexpr auto captures_nothing = [] { return 7; };
inline auto capture_capability(eff::Capability<eff::Effect::IO, eff::Bg>&& capability) {
    return [held = std::move(capability)] { static_cast<void>(held); };
}
static_assert(std::is_same_v<payload_row_t<decltype(captures_state)>, eff::Row<>>);
static_assert(std::is_same_v<payload_row_t<decltype(captures_nothing)>, eff::Row<>>);
static_assert(std::is_same_v<
              payload_row_t<decltype(capture_capability(std::declval<eff::Capability<eff::Effect::IO, eff::Bg>&&>()))>,
              eff::Row<eff::Effect::IO>>);

// A template the rosters do not name is refused, whatever it holds.
template <class T>
struct UnclassifiedWrapper {
    using value_type = T;
};
static_assert(!payload_row_is_classified<UnclassifiedWrapper<int>>(),
              "A class template on none of the four rosters must be refused.  Admitting it as a leaf is "
              "the fail-open shape: it would report the empty row and satisfy every context, including "
              "when it hides an engaged computation.");
struct HoldsUnclassified {
    UnclassifiedWrapper<int> held;
};
static_assert(!payload_row_is_classified<HoldsUnclassified>(),
              "An unclassified wrapper in a member is refused as it is at the root.");
static_assert(!payload_row_is_classified<UnclassifiedWrapper<BgComp>>(),
              "The refusal must not depend on what the unclassified wrapper holds.  A wrapper hiding an "
              "engaged computation is the case that matters, and it is refused for the same reason as one "
              "hiding an int: nothing said what it hides.");

// ── a family with a rule of a layer above ───────────────────────────
//
// The rule names argument 0.  The walk reads it, and it does not read
// argument 1, which the rosters would refuse.
template <class Carried, class Named>
struct LayerCarrier {};
inline constexpr payload_family_rule stand_in_layer_rules[] = {
    {.family = ^^LayerCarrier, .carried_arguments = std::uint64_t{1}},
};
static_assert(std::is_same_v<payload_row_under_t<LayerCarrier<BgComp, UnclassifiedWrapper<int>>, stand_in_layer_rules>,
                             eff::Row<eff::Effect::Bg>>,
              "A family with a rule reports the row of the arguments that the rule names, and no other.");
static_assert(std::is_same_v<payload_row_under_t<HoldsTwoRows, stand_in_layer_rules>, payload_row_t<HoldsTwoRows>>,
              "A rule of a layer does not change the answer for a type that the rosters classify.");
static_assert(detail::walk_payload_row(^^LayerCarrier<int, int>).is_refused,
              "Without the rule of its layer, the family is on no roster, and the walk refuses it.");
inline constexpr payload_family_rule overlapping_layer_rules[] = {
    {.family = ^^::fixy::Secret, .carried_arguments = std::uint64_t{0}},
};
static_assert(!detail::layer_rules_are_disjoint(overlapping_layer_rules),
              "A rule that names a rostered family would change an answer of the rosters, so it is refused.");

}  // namespace detail::payload_row_self_test

}  // namespace fixy::concurrent
