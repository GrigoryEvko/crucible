// The compile-time checks of foundation/core/BumpArena.h.

#include <foundation/core/BumpArena.h>

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Branded.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/DataAddress.h>
#include <foundation/core/Link.h>
#include <foundation/core/List.h>
#include <foundation/core/RunSet.h>
#include <foundation/core/StaticText.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

// Nodes of a caller, which stand outside of the base.  Each one takes the brand of a loan.
namespace arena_caller {

template <class Brand>
struct NodeOf {
    ::foundation::core::Link<int, Brand> value{};
    int count = 0;
};

template <class Brand>
struct NodeWithReference {
    ::foundation::core::Link<int, Brand> value{};
    int& target;
};

template <class Brand>
struct NodeWithView {
    ::foundation::core::Link<int, Brand> value{};
    ::foundation::core::View<int const> numbers{};
};

}  // namespace arena_caller

namespace foundation::core {

namespace detail::bump_arena_checks {

struct NoMarker final {};

struct Plain {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

struct Ended {
    int value = 0;
    ~Ended() {}
};

struct MoveOnly {
    int value = 0;
    MoveOnly() noexcept = default;
    MoveOnly(MoveOnly&&) noexcept = default;
    MoveOnly(MoveOnly const&) = delete;
};

struct Throws {
    explicit Throws(int /*value*/) noexcept(false) {}
};

using Bytes = Quantity<unit::Byte, std::size_t>;

// The tags of the checks: a member tag nested in its owner, a family tag, a
// tag with no mark, and a tag with both marks.  The checks of the epoch
// arenas are in the check file of foundation/alloc/EpochArena.h.
struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Member final {};
    BumpArena<Member> arena = mint_bump_arena<Member>(Bytes{4096});
};
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
struct Unmarked final {};
struct[[= ::foundation::brand::arena_member_brand{}]][[= ::foundation::brand::arena_family_brand{}]] Both final {};

static_assert(ArenaMemberTag<Owner::Member> && !ArenaFamilyTag<Owner::Member>);
static_assert(ArenaFamilyTag<Family> && !ArenaMemberTag<Family>);
static_assert(!NamedArenaTag<Unmarked> && !NamedArenaTag<Both>);
static_assert(!ArenaBrand<Unmarked> && !ArenaBrand<::foundation::brand::DefaultBrand>);

// A block size comes only from a constant Quantity or from plus, so it has no
// default value and no constructor from a plain number.  It is one size_t.
static_assert(!std::is_default_constructible_v<ArenaBlockSize>);
static_assert(!std::is_constructible_v<ArenaBlockSize, std::size_t>);
static_assert(std::is_trivially_copyable_v<ArenaBlockSize> && sizeof(ArenaBlockSize) == sizeof(std::size_t));
static_assert(ArenaBlockSize{Bytes{64}}.plus(Bytes{64}).bytes() == Bytes{128});

// The core of an arena keeps its fields first, in one cache line, and the
// table of blocks follows them.  Each bump reads only the first three
// fields.  A BumpArena is its core and the identity that its positions
// carry.
static_assert(sizeof(BumpArenaCore) <= 64 + BumpArenaCore::max_blocks * (sizeof(std::byte*) + sizeof(std::size_t)));
static_assert(sizeof(BumpArena<Family>) == sizeof(BumpArenaCore) + sizeof(Identity));
static_assert(sizeof(ArenaRun<int, Family>) == sizeof(View<int>));

// An arena does not copy, does not move, and has no public constructor.
static_assert(!std::is_copy_constructible_v<BumpArena<Family>> && !std::is_copy_assignable_v<BumpArena<Family>>);
static_assert(!std::is_move_constructible_v<BumpArena<Family>> && !std::is_move_assignable_v<BumpArena<Family>>);
static_assert(!std::is_constructible_v<BumpArena<Family>, Bytes> && !std::is_constructible_v<BumpArena<Family>>);
static_assert(!std::is_constructible_v<ArenaRun<int, Family>, View<int>>);

// A run converts to a run of const elements with the same brand, also from a
// const run, and to no run of a different brand, and no run of const gives
// back a writable run.  A window of a run keeps the type of the run.
static_assert(std::is_convertible_v<ArenaRun<int, Family>, ArenaRun<int const, Family>>);
static_assert(std::is_convertible_v<ArenaRun<int, Family> const&, ArenaRun<int const, Family>>);
static_assert(!std::is_convertible_v<ArenaRun<int const, Family>, ArenaRun<int, Family>>);
// A run copies only from a run that is not const, and so does an array of runs.
using Runs = FixedArray<ArenaRun<int, Family>, 2>;
static_assert(std::is_constructible_v<Runs, Runs&> && std::is_assignable_v<Runs&, Runs&>);
static_assert(!std::is_copy_constructible_v<Runs> && !std::is_copy_assignable_v<Runs>);
static_assert(!std::is_constructible_v<ArenaRun<int, Owner::Member>, ArenaRun<int, Family>>);
static_assert(!std::is_constructible_v<ArenaRun<int const, Owner::Member>, ArenaRun<int, Family>>);
static_assert(
    std::is_same_v<decltype(std::declval<ArenaRun<int, Family>&>().window(RunStart{ElementCount{0}}, ElementCount{0})),
                   Option<ArenaRun<int, Family>>>);

// A const run gives only const access, as each class that states
// refers_deep{} does (the store check of foundation/core/CaptureStore.h
// trusts the mark): each const door gives a const element, and a const run
// of elements that are not const does not copy.
static_assert(std::is_same_v<decltype(std::declval<ArenaRun<int, Family>&>().view()), View<int>>);
static_assert(std::is_same_v<decltype(std::declval<ArenaRun<int, Family> const&>().view()), View<int const>>);
static_assert(std::is_same_v<decltype(std::declval<ArenaRun<int, Family> const&>().window(RunStart{ElementCount{0}},
                                                                                          ElementCount{0})),
                             Option<ArenaRun<int const, Family>>>);
static_assert(!std::is_constructible_v<ArenaRun<int, Family>, ArenaRun<int, Family> const&>);
static_assert(std::is_constructible_v<ArenaRun<int, Family>, ArenaRun<int, Family>&>);
static_assert(!std::is_assignable_v<ArenaRun<int, Family>&, ArenaRun<int, Family> const&>);
static_assert(sizeof(ArenaRun<int const, Family>) == sizeof(View<int const>));
static_assert(sizeof(ArenaRun<int, Family>) == sizeof(View<int>));

// A run of const elements copies also from a const run, because the copy
// gives only const elements too.  A class that holds a run gets the copy of
// its run.  The copy keeps the transfer facts of a reference to const.
struct HoldsWritableRun {
    ArenaRun<int, Family> run{};
};
struct HoldsConstRun {
    ArenaRun<int const, Family> run{};
};
static_assert(std::is_copy_constructible_v<ArenaRun<int const, Family>>
              && std::is_copy_assignable_v<ArenaRun<int const, Family>>);
static_assert(std::is_constructible_v<HoldsWritableRun, HoldsWritableRun&>
              && !std::is_constructible_v<HoldsWritableRun, HoldsWritableRun const&>);
static_assert(std::is_assignable_v<HoldsWritableRun&, HoldsWritableRun&>
              && !std::is_assignable_v<HoldsWritableRun&, HoldsWritableRun const&>);
static_assert(std::is_copy_constructible_v<HoldsConstRun> && std::is_copy_assignable_v<HoldsConstRun>);
static_assert(::foundation::transfer::Sendable<ArenaRun<int const, Family>>
              && ::foundation::transfer::Shareable<ArenaRun<int const, Family>>);
static_assert(!::foundation::transfer::Sendable<ArenaRun<int, Family>>);
// The closed surface of a run makes a new door of it come with its own pin
// of the const form here.
inline constexpr TextView arena_run_names{"ArenaRun brand_type view window size"};
CRUCIBLE_CLOSED_SURFACE(arena_run_names, ArenaRun<int, Family>);

// A window takes its start and its count in two types, so no call swaps the
// two, and a plain number is neither.  The start is a Side of the count, and
// both have the size of one size_t.
template <class Start, class Count>
constexpr bool window_takes =
    requires(ArenaRun<int, Family> const& run, Start start, Count count) { run.window(start, count); };
static_assert(window_takes<RunStart, ElementCount>);
static_assert(!window_takes<ElementCount, RunStart>);
static_assert(!window_takes<ElementCount, ElementCount>);
static_assert(!window_takes<std::size_t, std::size_t>);
static_assert(!window_takes<RunStart, std::size_t>);
static_assert(sizeof(RunStart) == sizeof(std::size_t) && std::is_trivially_copyable_v<RunStart>);

// make takes a type with a trivial destructor that the arguments build with
// no throw, and the allocation tag only.
static_assert(CanMakeInArena<Plain, Alloc>);
static_assert(CanMakeInArena<Plain, Alloc, Plain const&>);
static_assert(CanMakeInArena<int, Alloc, int>);
static_assert(!CanMakeInArena<Plain, NoMarker>);
static_assert(!CanMakeInArena<Ended, Alloc>);
static_assert(!CanMakeInArena<Throws, Alloc, int>);
static_assert(!CanMakeInArena<int const, Alloc, int>);
static_assert(!CanMakeInArena<int[2], Alloc>);

// An arena clears no byte, so no gate of it takes a type that holds a secret, also
// when the end of the type runs no code.  A twin of the type with no mark of a secret
// passes, so the secret alone decides.
struct[[= secret_payload{}]] KeyWord final {
    std::uint64_t word = 0;
    constexpr KeyWord() noexcept {}
    KeyWord(KeyWord const&) = delete("a secret has one holder");
    KeyWord& operator=(KeyWord const&) = delete("a secret has one holder");
    constexpr KeyWord(KeyWord&& other) noexcept : word{other.word} { other.word = 0; }
};
struct PlainWord final {
    std::uint64_t word = 0;
    constexpr PlainWord() noexcept {}
    PlainWord(PlainWord const&) = delete("the twin of KeyWord with no secret");
    PlainWord& operator=(PlainWord const&) = delete("the twin of KeyWord with no secret");
    constexpr PlainWord(PlainWord&& other) noexcept : word{other.word} { other.word = 0; }
};
struct HoldsKeyWord final {
    std::uint32_t tag = 0;
    KeyWord key{};
};
inline constexpr auto kMakesKeyWord = [](RunStart) noexcept { return KeyWord{}; };
inline constexpr auto kMakesPlainWord = [](RunStart) noexcept { return PlainWord{}; };
static_assert(std::is_trivially_destructible_v<KeyWord> && std::is_trivially_destructible_v<HoldsKeyWord>);
static_assert(ArenaHolds<PlainWord> && !ArenaHolds<KeyWord> && !ArenaHolds<HoldsKeyWord>);
static_assert(CanMakeInArena<PlainWord, Alloc> && !CanMakeInArena<KeyWord, Alloc>
              && !CanMakeInArena<HoldsKeyWord, Alloc>);
static_assert(CanBuildArenaArray<PlainWord, Alloc, decltype(kMakesPlainWord)>
              && !CanBuildArenaArray<KeyWord, Alloc, decltype(kMakesKeyWord)>);

// array takes an element with a trivial destructor that copies with no
// throw, and the allocation tag only.
static_assert(CanFillArenaArray<Plain, Alloc>);
static_assert(!CanFillArenaArray<Plain, NoMarker>);
static_assert(!CanFillArenaArray<Ended, Alloc>);
static_assert(!CanFillArenaArray<MoveOnly, Alloc>);
static_assert(!CanFillArenaArray<int const, Alloc>);

// make gives a Ref of the brand of the arena, array gives a run of it, and
// an arena of a temporary is refused.
template <class Arena>
concept MakesInt = requires { std::declval<Arena>().template make<int>(std::declval<Alloc>(), 5); };
template <class Arena>
concept FillsInts = requires { std::declval<Arena>().array(std::declval<Alloc>(), std::size_t{4}, 0); };
static_assert(MakesInt<BumpArena<Family>&> && FillsInts<BumpArena<Family>&>);
static_assert(!MakesInt<BumpArena<Family>&&> && !FillsInts<BumpArena<Family>&&>);
static_assert(
    std::is_same_v<decltype(std::declval<BumpArena<Family>&>().make<int>(std::declval<Alloc>(), 5)), Ref<int, Family>>);
static_assert(
    std::is_same_v<decltype(std::declval<BumpArena<Family>&>().array(std::declval<Alloc>(), std::size_t{4}, 0)),
                   ArenaRun<int, Family>>);

// build_array takes an element with a trivial destructor that holds no
// linear value, and a callable that gives each element as a value of the
// element type with no throw, from the position of the element.  The element
// needs no copy, so a class that copies only from an object that is not
// const fits, and the fill of array does not take it.
struct CopiesFromWritable {
    int value = 0;
    CopiesFromWritable() noexcept = default;
    CopiesFromWritable(CopiesFromWritable&) noexcept = default;
    CopiesFromWritable(CopiesFromWritable&&) noexcept = default;
};

// A linear class.  A make that holds one by value binds to the deleted twin
// of build_array, and a run does not hold one as an element.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearEnd {
    int handle = 0;
    constexpr explicit LinearEnd(int value) noexcept : handle{value} {}
    constexpr LinearEnd(LinearEnd&&) noexcept = default;
    constexpr LinearEnd& operator=(LinearEnd&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    LinearEnd(LinearEnd const&) = delete("a linear end of the check does not copy");
    LinearEnd& operator=(LinearEnd const&) = delete("a linear end of the check does not copy");
};

using MakesPlain = decltype([](RunStart) noexcept { return Plain{}; });
using MakesCopier = decltype([](RunStart) noexcept { return CopiesFromWritable{}; });
using MakesMoveOnly = decltype([](RunStart) noexcept { return MoveOnly{}; });
using MakesEnded = decltype([](RunStart) noexcept { return Ended{}; });
using MakesLinear = decltype([](RunStart) noexcept { return LinearEnd{1}; });
using MakesThrowing = decltype([](RunStart) { return Plain{}; });
using TakesNoPosition = decltype([]() noexcept { return Plain{}; });
using HoldsEnd = decltype([held = LinearEnd{1}](RunStart) noexcept {
    return Plain{.key = static_cast<std::uint64_t>(held.handle), .count = 0, .flags = 0};
});
using GivesReference = decltype([](Plain const& kept) noexcept {
    return [&kept](RunStart) noexcept -> Plain const& { return kept; };
}(std::declval<Plain const&>()));
static_assert(CanBuildArenaArray<Plain, Alloc, MakesPlain>);
static_assert(CanBuildArenaArray<CopiesFromWritable, Alloc, MakesCopier>);
static_assert(CanBuildArenaArray<MoveOnly, Alloc, MakesMoveOnly>);
static_assert(!CanFillArenaArray<CopiesFromWritable, Alloc>);
static_assert(!CanBuildArenaArray<Plain, NoMarker, MakesPlain>);
static_assert(!CanBuildArenaArray<Plain const, Alloc, MakesPlain>);
static_assert(!CanBuildArenaArray<Ended, Alloc, MakesEnded>);
static_assert(!CanBuildArenaArray<LinearEnd, Alloc, MakesLinear>);
static_assert(!CanBuildArenaArray<Plain, Alloc, MakesThrowing>);
static_assert(!CanBuildArenaArray<Plain, Alloc, TakesNoPosition>);
static_assert(!CanBuildArenaArray<Plain, Alloc, GivesReference>);
static_assert(!CanBuildArenaArray<CopiesFromWritable, Alloc, MakesPlain>);

// build_array gives a run of the brand of the arena.  It takes the count as
// an ElementCount, and no arena of a temporary and no make that holds a
// linear value.
template <class Arena, class Make, class Count = ElementCount>
concept BuildsPlains = requires {
    std::declval<Arena>().template build_array<Plain>(std::declval<Alloc>(), std::declval<Count>(),
                                                      std::declval<Make>());
};
static_assert(BuildsPlains<BumpArena<Family>&, MakesPlain> && !BuildsPlains<BumpArena<Family>&&, MakesPlain>);
static_assert(!BuildsPlains<BumpArena<Family>&, MakesPlain, std::size_t>);

// make takes no type that holds a linear value, because the arena ends no
// object: a linear class, and a class that is linear by its member.  The make
// of such a class binds to the deleted twin of make.  array takes no such type
// either.  A class that holds a linear value
// and copies is refused by the rule linear-containment of the plugin, so no
// check of this file names one.
struct HoldsLinearEnd {
    LinearEnd end{1};
    int count = 0;
};
static_assert(std::is_trivially_destructible_v<LinearEnd> && std::is_trivially_destructible_v<HoldsLinearEnd>);
static_assert(!CanMakeInArena<LinearEnd, Alloc, LinearEnd&&> && MakesLinearInArena<LinearEnd, Alloc, LinearEnd&&>);
static_assert(!CanMakeInArena<HoldsLinearEnd, Alloc, HoldsLinearEnd&&>
              && MakesLinearInArena<HoldsLinearEnd, Alloc, HoldsLinearEnd&&>);
static_assert(!MakesLinearInArena<Plain, Alloc> && !MakesLinearInArena<LinearEnd, NoMarker, LinearEnd&&>);
template <class Arena, class T>
concept MakesHeld = requires { std::declval<Arena>().template make<T>(std::declval<Alloc>(), std::declval<T>()); };
static_assert(MakesHeld<BumpArena<Family>&, Plain>);
static_assert(!MakesHeld<BumpArena<Family>&, LinearEnd> && !MakesHeld<BumpArena<Family>&, HoldsLinearEnd>);
static_assert(!BuildsPlains<BumpArena<Family>&, HoldsEnd> && !BuildsPlains<BumpArena<Family>&, HoldsEnd&>);
static_assert(std::is_same_v<decltype(std::declval<BumpArena<Family>&>().build_array<Plain>(
                                 std::declval<Alloc>(), ElementCount{2}, std::declval<MakesPlain>())),
                             ArenaRun<Plain, Family>>);

// The objects of an arena.  A class of scalars passes, and so does a position,
// which is no borrow.
struct[[= ::foundation::brand::arena_family_brand{}]] OtherFamily final {};
static_assert(ArenaKeeps<int, Family> && ArenaKeeps<Plain, Family> && ArenaKeeps<FixedArray<Plain, 3>, Family>);
static_assert(ArenaKeeps<ArenaPosition<int, OtherFamily>, Family> && ArenaKeeps<ArenaPosition<int, Family>, Family>,
              "a position of an object is no borrow");

// A class with one borrow of the brand in each form: alone, in an Option, in a
// list, in a cell and in a run set, and the same at a depth.
template <class Brand>
struct HoldsBorrows {
    Ref<int, Brand> ref;
    Link<Plain, Brand> link{};
    ArenaRun<Plain const, Brand> run{};
    Option<Ref<int const, Brand>> option{none};
    FixedList<Ref<int, Brand>, 2> list{};
    Atomic<Option<Ref<int const, Brand>>> cell{};
    ArenaRunSet<std::uint16_t, Brand, RunOf<int const, 0>> set{};
};
template <class Brand>
struct HoldsBorrowsDeep : HoldsBorrows<Brand> {
    FixedArray<HoldsBorrows<Brand>, 2> array;
};

// Two arenas can have one named tag, so an arena of a tag keeps no borrow of its
// own tag, in each form alone, for a family tag and for a member tag.
template <class Brand>
constexpr bool keeps_one_form_of_its_own_v =
    ArenaKeeps<Ref<int, Brand>, Brand> || ArenaKeeps<Link<Plain, Brand>, Brand>
    || ArenaKeeps<ArenaRun<int, Brand>, Brand> || ArenaKeeps<Option<Ref<int const, Brand>>, Brand>
    || ArenaKeeps<FixedList<Ref<int, Brand>, 2>, Brand> || ArenaKeeps<Atomic<Option<Ref<int const, Brand>>>, Brand>
    || ArenaKeeps<ArenaRunSet<std::uint16_t, Brand, RunOf<int const, 0>>, Brand>
    || ArenaKeeps<Ref<int, Brand>[2], Brand> || ArenaKeeps<HoldsBorrows<Brand>, Brand>
    || ArenaKeeps<HoldsBorrowsDeep<Brand>, Brand>;
static_assert(!keeps_one_form_of_its_own_v<Family> && !keeps_one_form_of_its_own_v<Owner::Member>);

// A borrow of a different named tag passes in no arena, also at a depth.
struct HoldsOtherTags {
    Link<Plain, OtherFamily> link{};
    ArenaRun<Plain const, Owner::Member> run{};
    Option<Ref<int const, OtherFamily>> option{none};
    ArenaRunSet<std::uint16_t, OtherFamily, RunOf<int const, 0>> set{};
};
static_assert(!ArenaKeeps<HoldsBorrows<OtherFamily>, Family> && !ArenaKeeps<HoldsBorrowsDeep<OtherFamily>, Family>);
static_assert(!ArenaKeeps<HoldsOtherTags, Family> && !ArenaKeeps<HoldsOtherTags, OtherFamily>);
static_assert(!ArenaKeeps<Ref<int, OtherFamily>, Family> && !ArenaKeeps<Ref<int, Owner::Member>, Family>);
static_assert(!ArenaKeeps<Ref<int, Family>, Owner::Member>);
static_assert(!ArenaKeeps<Link<int, OtherFamily>, Family> && !ArenaKeeps<ArenaRun<int, Owner::Member>, Family>);

// A slot that owns a share of a different arena passes, and a share alone does not: an
// arena ends no object, so nothing would give the share back.
struct KeepsAShare final {
    explicit KeepsAShare(ArenaBuildKey<Family, KeepsAShare> /*key*/) noexcept
        : slot{kept_slot_key<KeepsAShare, Family>{}, *this} {}
    KeptSlot<int const, OtherFamily> slot;
};
static_assert(ArenaKeeps<KeepsAShare, Family> && ArenaMakes<KeepsAShare, Family, Alloc>);
static_assert(!ArenaMakes<KeepsAShare, OtherFamily, Alloc>
              && !ArenaMakes<ArenaKept<int const, OtherFamily>, Family, Alloc>);

// One row for each edge of the order (foundation/core/Life.h) that an arena asks: the
// owner of the loan, and then the arena that keeps it.  The check file of
// foundation/alloc/EpochArena.h holds the rows of an epoch.  ViewBrand is the call of a
// door that names no body.  Outer, Middle and Inner are arenas of calls, each inside the
// one before it.
template <class Named>
struct[[= ::foundation::brand::arena_family_brand{}]] ShelfOf final {};
[[nodiscard]] consteval bool keeps_the_loans_that_last_longer() {
    using ViewBrand = CRUCIBLE_SCOPE_BRAND;
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using MiddleName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using SiblingName = CRUCIBLE_SCOPE_BRAND;
    using Outer = ::foundation::brand::CallLife<OuterName, int>;
    using Middle = ::foundation::brand::CallLife<MiddleName, Record<Ref<int, Outer>, Ref<int, ViewBrand>>>;
    using Inner = ::foundation::brand::CallLife<InnerName, Link<int, Middle>>;
    using Sibling = ::foundation::brand::CallLife<SiblingName, Ref<int, Outer>>;
    using Static = Ref<int, StaticStorageBrand>;
    // The process outlives a family arena, the arena of a member and the arena of a call.
    static_assert(ArenaKeeps<Static, Family>);
    static_assert(ArenaKeeps<Static, Owner::Member>);
    static_assert(ArenaKeeps<Static, Inner> && ArenaKeeps<Option<Static>, Inner>);
    // A call outlives itself, each call whose body names it, and a call inside that one.
    static_assert(ArenaKeeps<Ref<int, Inner>, Inner>);
    static_assert(ArenaKeeps<Ref<int, Middle>, Inner>);
    static_assert(ArenaKeeps<Link<Plain, Outer>, Inner>);
    // The call of a door that names no body outlives each call that names it.
    static_assert(ArenaKeeps<Ref<int, ViewBrand>, Middle> && ArenaKeeps<Ref<int, ViewBrand>, Inner>);
    // A call outlives each arena whose tag names it in an argument.
    static_assert(ArenaKeeps<Ref<int, Outer>, ShelfOf<Outer>>);
    // No call outlives a call around it, a call beside it, or an arena of a tag.
    static_assert(!ArenaKeeps<Ref<int, Inner>, Middle> && !ArenaKeeps<Ref<int, Inner>, Outer>);
    static_assert(!ArenaKeeps<Ref<int, Middle>, Sibling> && !ArenaKeeps<Ref<int, Middle>, ViewBrand>);
    static_assert(!ArenaKeeps<Ref<int, Outer>, Family> && !ArenaKeeps<Ref<int, Outer>, Owner::Member>);
    // No arena of a tag outlives a call.
    static_assert(!ArenaKeeps<Ref<int, Family>, Inner> && !ArenaKeeps<Ref<int, Owner::Member>, Inner>);
    static_assert(!ArenaKeeps<Ref<int, ShelfOf<Outer>>, Outer>);
    return true;
}
static_assert(keeps_the_loans_that_last_longer());

// A holder of a loan names the call of the loan in an argument.  It passes when the call
// outlives the arena and each part of the holder passes.  So does a node of a caller.
[[nodiscard]] consteval bool keeps_a_holder_of_a_longer_loan() {
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using Outer = ::foundation::brand::CallLife<OuterName, int>;
    using Loan = Ref<int, Outer>;
    using Inner = ::foundation::brand::CallLife<InnerName, Loan>;
    static_assert(ArenaKeeps<Loan, Inner> && ArenaKeeps<Link<int, Outer>, Inner> && ArenaKeeps<Loan[2], Inner>);
    static_assert(ArenaKeeps<Option<Loan>, Inner> && ArenaKeeps<Result<int, Loan>, Inner>);
    static_assert(ArenaKeeps<Record<Loan, int>, Inner> && ArenaKeeps<Option<Record<Loan, int>>, Inner>);
    static_assert(ArenaKeeps<FixedArray<Loan, 2>, Inner> && ArenaKeeps<FixedList<Loan, 2>, Inner>);
    static_assert(ArenaKeeps<::arena_caller::NodeOf<Outer>, Inner> && ArenaKeeps<Option<Loan>, Outer>);
    // The loan of the inner call ends before the outer arena, and no call outlives an arena
    // of a tag.
    using ShortLoan = Ref<int, Inner>;
    static_assert(!ArenaKeeps<Option<ShortLoan>, Outer> && !ArenaKeeps<Record<Loan, ShortLoan>, Outer>);
    static_assert(!ArenaKeeps<::arena_caller::NodeOf<Inner>, Outer> && !ArenaKeeps<Option<Loan>, Family>);
    static_assert(!ArenaKeeps<FixedList<ShortLoan, 2>, Outer> && !ArenaKeeps<Option<Option<ShortLoan>>, Outer>);
    static_assert(BorrowsOutlive<Option<Loan>, Inner> && !BorrowsOutlive<Option<ShortLoan>, Outer>);
    // A holder of a longer loan gives no way in for a second borrow: a View, a Ref with no
    // brand of a life, and a reference.
    static_assert(!ArenaKeeps<Record<Loan, View<int const>>, Inner>);
    static_assert(!ArenaKeeps<Record<Loan, Ref<int, Unmarked>>, Inner>);
    static_assert(!ArenaKeeps<::arena_caller::NodeWithReference<Outer>, Inner>);
    static_assert(!ArenaKeeps<::arena_caller::NodeWithView<Outer>, Inner>);
    // A class of the base that takes the brand of a call proves a fact of its frame, also
    // inside of a holder.
    static_assert(!ArenaKeeps<BrandedIndex<Outer>, Inner> && !ArenaKeeps<Option<BrandedIndex<Outer>>, Inner>);
    static_assert(!ArenaKeeps<ViewMut<int, Outer>, Inner> && !ArenaKeeps<Record<int, ViewMut<int, Outer>>, Inner>);
    static_assert(!ArenaKeeps<Ref<int, ScopedObjectBrand<Outer>>, Inner>);
    static_assert(!ArenaKeeps<Option<Ref<int, ScopedObjectBrand<Outer>>>, Inner>);
    return true;
}
static_assert(keeps_a_holder_of_a_longer_loan());

// An object of the arena of a scope that names no body keeps only borrows of that scope
// and of static storage, and a class that names a scope brand proves a fact of a frame.
template <class Brand>
struct Proof {};
[[nodiscard]] consteval bool keeps_a_scope_brand_in_its_arena() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    return ArenaKeeps<Ref<int, Scope>, Scope> && ArenaKeeps<ArenaRun<int, Scope>, Scope>
        && ArenaKeeps<Link<Plain, Scope>, Scope> && !ArenaKeeps<Ref<int, Scope>, Family>
        && !ArenaKeeps<Ref<int, Scope>, Owner::Member> && !ArenaKeeps<Ref<int, Family>, Scope>
        && !ArenaKeeps<ViewMut<int, Scope>, Scope> && !ArenaKeeps<Proof<Scope>, Family>;
}
static_assert(keeps_a_scope_brand_in_its_arena());

// A borrow that names no arena is a refusal: a View, a Ref of a brand that is
// no arena tag, an erased Ref, a CallRef, a set of runs of any owner, and each
// class that holds one by value.
struct HoldsView {
    View<int const> view{};
};
struct HoldsViewDeep {
    FixedArray<HoldsView, 2> array{};
};
struct DerivedOfView : HoldsView {};
using ErasedRef = decltype(erase_brand(std::declval<Ref<int, Unmarked>>()));
static_assert(!ArenaKeeps<View<int const>, Family> && !ArenaKeeps<TextView, Family>);
static_assert(!ArenaKeeps<Ref<int, Unmarked>, Family> && !ArenaKeeps<ErasedRef, Family>);
static_assert(!ArenaKeeps<Link<int, Unmarked>, Family> && !ArenaKeeps<ArenaRun<int, Unmarked>, Family>);
static_assert(!ArenaKeeps<HoldsView, Family> && !ArenaKeeps<HoldsViewDeep, Family>);
static_assert(!ArenaKeeps<DerivedOfView, Family> && !ArenaKeeps<Option<View<int const>>, Family>);
static_assert(!ArenaKeeps<FixedList<View<int const>, 2>, Family>);
static_assert(!ArenaKeeps<Atomic<Option<Ref<int const, Unmarked>>>, Family>);
static_assert(!ArenaKeeps<RunSet<std::uint16_t, RunOf<int const, 0>>, Family>);
static_assert(!ArenaKeeps<CallRef<int() noexcept>, Family>);
static_assert(!ArenaKeeps<RunAddress, Family>, "it holds a pointer that its type arguments do not name");
// The pointer of a StaticText names static storage (refers_static{} of
// foundation/Transfer.h), so an arena keeps it.
static_assert(ArenaKeeps<StaticText, Family>);

// A reference member, a pointer to an object and an incomplete class are
// refusals.  A pointer to a function and a pointer to member pass.  A void*
// passes only as the first type argument of a class of the base that states
// stated_address{}, such as a Tagged<void*, Tag>.  The check file of
// fixy/Tagged.h pins that form, and the check file of
// foundation/core/TypeParts.h pins that a class outside the base gains
// nothing from the mark.
struct HoldsReference {
    Plain& target;
};
struct Declared;
template <class Value>
struct Stated {
    Value value{};
};

// The brand of a call names its body and holds nothing of it.  So a borrow of the call
// is not linear when the body holds a linear value, and it moves between threads as a
// borrow of a call with an empty body does, also when the body holds a pointer.
[[nodiscard]] consteval bool holds_nothing_of_a_body() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Empty = ::foundation::brand::CallLife<Name, MakesPlain>;
    using Linear = ::foundation::brand::CallLife<Name, HoldsEnd>;
    using Pointing = ::foundation::brand::CallLife<Name, Stated<int*>>;
    return !::foundation::linear::HoldsNoLinearValue<HoldsEnd>
        && ::foundation::linear::HoldsNoLinearValue<Ref<int, Linear>>
        && ::foundation::linear::HoldsNoLinearValue<BumpArena<Linear>>
        && ::foundation::transfer::Sendable<Ref<int, Pointing>> == ::foundation::transfer::Sendable<Ref<int, Empty>>
        && ::foundation::transfer::SendableBeside<Ref<int, Pointing>>
               == ::foundation::transfer::SendableBeside<Ref<int, Empty>>;
}
static_assert(holds_nothing_of_a_body());

static_assert(!ArenaKeeps<HoldsReference, Family> && !ArenaKeeps<Declared, Family>);
// A reference to a scalar or to a byte borrows its target too, at each depth.
struct HoldsScalarReference {
    int& number;
};
struct HoldsByteReference {
    unsigned char const& byte;
};
struct HoldsScalarReferenceDeep {
    HoldsScalarReference inner;
};
struct DerivedOfScalarReference : HoldsScalarReference {};
enum class Shade : unsigned char {
    dark,
};
struct HoldsEnumReference {
    Shade& shade;
};
static_assert(!ArenaKeeps<HoldsScalarReference, Family> && !ArenaKeeps<HoldsByteReference, Family>);
static_assert(!ArenaKeeps<HoldsEnumReference, Family> && !ArenaKeeps<DerivedOfScalarReference, Family>);
static_assert(!ArenaKeeps<HoldsScalarReferenceDeep, Family> && !ArenaKeeps<FixedList<HoldsScalarReference, 2>, Family>);
static_assert(!ArenaKeeps<Option<HoldsByteReference>, Family> && !ArenaKeeps<HoldsByteReference, OtherFamily>);
template <class Value>
struct[[= stated_address{}]] StatedAddress {
    Value value{};
};
static_assert(!holds_loose_borrow_(^^void (*)(int), ^^Family));
static_assert(!holds_loose_borrow_(^^int Plain::*, ^^Family));
static_assert(holds_loose_borrow_(^^int*, ^^Family) && holds_loose_borrow_(^^void*, ^^Family));
static_assert(holds_loose_borrow_(^^Stated<void*>, ^^Family) && holds_loose_borrow_(^^Stated<int*>, ^^Family));
static_assert(!holds_loose_borrow_(^^StatedAddress<void*>, ^^Family));
static_assert(!holds_loose_borrow_(^^StatedAddress<void const*>, ^^Family));
static_assert(holds_loose_borrow_(^^StatedAddress<int*>, ^^Family));
static_assert(!ArenaKeeps<Option<void*>, Family>, "an Option names a void* with no mark: a borrow with no type");

// The key of a foreign address holds a word and no pointer, and it gives no
// pointer back, so an object of an arena keeps it, alone and in an Option.
struct ForeignKeyOwner {};
static_assert(ArenaKeeps<ForeignAddressKey<ForeignKeyOwner>, Family>
              && ArenaKeeps<Option<ForeignAddressKey<ForeignKeyOwner>>, Family>);

// The rule in_arena of the predicate HoldsBorrow of foundation/core/Choice.h,
// one row for each node of its table that the rows above do not name.
// The roots: const and an array change nothing, and the entry reads a
// reference as a leaf.  No door gives a reference, because RefTarget refuses
// one.
static_assert(ArenaKeeps<Plain const, Family> && ArenaKeeps<Plain[2], Family> && ArenaKeeps<int[2], Family>);
static_assert(ArenaKeeps<Plain&, Family> && ArenaKeeps<int const&, Family> && ArenaKeeps<View<int const>&, Family>);
static_assert(!ArenaKeeps<View<int const>[2], Family> && !ArenaKeeps<View<int const> const, Family>);
static_assert(!ArenaKeeps<Stated<int*>[2], Family> && ArenaKeeps<Ref<int, StaticStorageBrand>[2], Family>);
static_assert(!ArenaKeeps<Ref<int, OtherFamily>[2], Family>);
// A pointer to a function and a pointer to member pass at each depth, in a
// sum and in a list.  A pointer to an object passes at no depth.
using HoldsCall = Stated<void (*)(int)>;
using HoldsMemberPointer = Stated<int Plain::*>;
struct HoldsCallDeep {
    HoldsCall call{};
    FixedArray<HoldsMemberPointer, 2> members{};
};
static_assert(ArenaKeeps<HoldsCall, Family> && ArenaKeeps<HoldsMemberPointer, Family>);
static_assert(ArenaKeeps<HoldsCallDeep, Family> && ArenaKeeps<Option<HoldsCall>, Family>);
static_assert(ArenaKeeps<FixedList<HoldsCall, 2>, Family> && ArenaKeeps<Option<HoldsMemberPointer>, Family>);
static_assert(ArenaKeeps<Stated<void (*[2])(int)>, Family> && !ArenaKeeps<Stated<int* [2]>, Family>);
static_assert(!ArenaKeeps<Stated<Stated<int*>>, Family> && !ArenaKeeps<Option<Stated<int*>>, Family>);
static_assert(!ArenaKeeps<FixedList<Stated<Plain*>, 2>, Family>);
// A class with raw storage states its ownership, and then it gives its type
// arguments.  The same class with no statement stops the build when a walk
// reads its parts (neg_core_raw_words_arena_keeps).  A type argument that is
// an incomplete class is a tag, which holds no value, also behind a reference.
template <class Held, class Bytes = unsigned char[sizeof(Held)]>
struct[[= ::foundation::transfer::by_arguments{}]] RawSlot {
    alignas(Held) Bytes bytes{};
};
template <class Held, class Tag, class Bytes = unsigned char[sizeof(Held)]>
struct[[= ::foundation::transfer::by_arguments{}]] RawTagged {
    alignas(Held) Bytes bytes{};
};
static_assert(type_parts_v<RawSlot<Plain>>.is_storage_owner && held_parts_v<RawSlot<Plain>>.holds_bytes
              && held_parts_v<RawSlot<Plain>>.holds_raw_words);
static_assert(ArenaKeeps<RawSlot<Plain>, Family> && ArenaKeeps<RawSlot<Ref<int, StaticStorageBrand>>, Family>);
static_assert(!ArenaKeeps<RawSlot<Ref<int, Family>>, Family>);
static_assert(!ArenaKeeps<RawSlot<View<int const>>, Family> && !ArenaKeeps<RawSlot<Ref<int, OtherFamily>>, Family>);
static_assert(!ArenaKeeps<RawSlot<Stated<int*>>, Family> && ArenaKeeps<RawSlot<HoldsCall>, Family>);
static_assert(ArenaKeeps<RawTagged<Plain, Declared>, Family> && ArenaKeeps<RawTagged<Plain, Declared&>, Family>);
static_assert(!ArenaKeeps<RawTagged<Plain, Plain&>, Family> && !ArenaKeeps<RawTagged<Plain, View<int const>>, Family>);
static_assert(!ArenaKeeps<RawTagged<Stated<int*>, Declared>, Family>);
// An owner of the base gives its type arguments.  The walk reads each type one
// time, so a class that holds itself through an owner ends the walk.  No door
// makes such a class in an arena, because its end is not trivial.
struct SelfNode {
    Option<Box<SelfNode>> next;
};
static_assert(ArenaKeeps<SelfNode, Family> && ArenaKeeps<Box<SelfNode>, Family> && ArenaKeeps<Box<Plain>, Family>);
static_assert(!ArenaKeeps<Box<View<int const>>, Family> && !ArenaKeeps<Box<Stated<int*>>, Family>);
// A closure is an object as a class is: it gives its captures.
[[nodiscard]] consteval bool keeps_a_closure_by_its_captures() {
    Plain plain{};
    Stated<void (*)(int)> call{};
    Stated<int*> address{};
    auto copies = [plain, call] noexcept { return plain.count; };
    auto copies_address = [address] noexcept { return address.value == nullptr; };
    auto reads = [&plain] noexcept { return plain.count; };
    auto copies_nothing = [] noexcept { return 0; };
    return ArenaKeeps<decltype(copies), Family> && !ArenaKeeps<decltype(copies_address), Family>
        && !ArenaKeeps<decltype(reads), Family> && ArenaKeeps<decltype(copies_nothing), Family>
        && ArenaKeeps<Stated<decltype(copies)>, Family> && !ArenaKeeps<Stated<decltype(reads)>, Family>;
}
static_assert(keeps_a_closure_by_its_captures());

// The owner of a borrow of the base is owner_brand of
// foundation/core/TypeParts.h: the second type argument of a Ref, a Link and
// an ArenaRun, which state names_owner_second.  A View names no owner.  An
// arena tag is a member tag or a family tag.
static_assert(type_parts_v<Ref<int, Family>>.owner_brand == ^^Family);
static_assert(type_parts_v<ArenaRun<int const, Family>>.owner_brand == ^^Family);
static_assert(type_parts_v<Link<Plain, Family>>.owner_brand == ^^Family);
static_assert(type_parts_v<View<int>>.owner_brand == std::meta::info{});
static_assert(is_arena_tag_(^^Family) && is_arena_tag_(^^Owner::Member));
static_assert(!is_arena_tag_(^^Unmarked));
static_assert(arena_brand_kind_(^^Family) == ArenaBrandKind::named_tag
              && arena_brand_kind_(^^Owner::Member) == ArenaBrandKind::named_tag);
static_assert(arena_brand_kind_(^^Unmarked) == ArenaBrandKind::none
              && arena_brand_kind_(^^int) == ArenaBrandKind::none);

// Each door of an arena takes a type that it can keep, and no other one.
template <class Arena, class T>
concept FillsHeld = requires { std::declval<Arena>().array(std::declval<Alloc>(), 2, std::declval<T const&>()); };
struct MakesView {
    [[nodiscard]] View<int const> operator()(RunStart) const noexcept { return {}; }
};
template <class Brand>
struct MakesRunOf {
    [[nodiscard]] ArenaRun<int, Brand> operator()(RunStart) const noexcept { return {}; }
};
template <class Arena, class T, class Make>
concept BuildsHeld = requires {
    std::declval<Arena>().template build_array<T>(std::declval<Alloc>(), ElementCount{2}, std::declval<Make>());
};
using FamilyArena = BumpArena<Family>&;
using StaticRef = Ref<int, StaticStorageBrand>;
using StaticRun = ArenaRun<int, StaticStorageBrand>;
static_assert(MakesHeld<FamilyArena, StaticRef> && !MakesHeld<FamilyArena, HoldsView>);
static_assert(!MakesHeld<FamilyArena, Ref<int, OtherFamily>> && !MakesHeld<FamilyArena, Ref<int, Family>>);
static_assert(FillsHeld<FamilyArena, StaticRef> && !FillsHeld<FamilyArena, Ref<int, OtherFamily>>);
static_assert(!FillsHeld<FamilyArena, HoldsView> && !FillsHeld<FamilyArena, Ref<int, Family>>);
static_assert(BuildsHeld<FamilyArena, StaticRun, MakesRunOf<StaticStorageBrand>>);
static_assert(!BuildsHeld<FamilyArena, View<int const>, MakesView>
              && !BuildsHeld<FamilyArena, ArenaRun<int, Family>, MakesRunOf<Family>>);

// A Ref of a family arena converts to no Ref of a different family, and
// erase_brand refuses a member tag and a family tag, so a Ref of an arena
// keeps the brand of its arena.  The check file of
// foundation/alloc/EpochArena.h pins the refusal of an epoch brand.
static_assert(!std::is_convertible_v<Ref<int, Family>, Ref<int, Owner::Member>>);
static_assert(!ErasableBrand<Family> && !ErasableBrand<Owner::Member>);
static_assert(ErasableBrand<Unmarked>);

// The view of a run of a temporary is refused.
template <class Run>
concept GivesView = requires { std::declval<Run>().view(); };
static_assert(GivesView<ArenaRun<int, Family> const&> && !GivesView<ArenaRun<int, Family>&&>);

// The build key.  A class that states an arena tag gives that tag to each of its
// objects only when each constructor takes the key of the class and the tag by
// value, and when no copy, no move and no bytes build an object.  Each plant
// below breaks one part of the rule.
template <class T>
using FamilyKey = ArenaBuildKey<Family, T>;
struct Keyed {
    using brand_type = Family;
    explicit constexpr Keyed(FamilyKey<Keyed> /*key*/) noexcept {}
    Keyed(Keyed const&) = delete("an object of the arena stays in it");
    Keyed(Keyed&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    int value = 0;
};
struct DerivedKeyed : Keyed {
    explicit constexpr DerivedKeyed(FamilyKey<DerivedKeyed> key) noexcept : Keyed{std::move(key).for_base<Keyed>()} {}
};
struct Loan {
    using brand_type = Family;
    int value = 0;
};
struct NoSeal {
    using brand_type = Family;
    explicit constexpr NoSeal(FamilyKey<NoSeal> /*key*/) noexcept {}
    NoSeal(NoSeal const&) = delete("an object of the arena stays in it");
    NoSeal(NoSeal&&) = delete("an object of the arena stays in it");
};
struct OpenBeside : Keyed {
    explicit constexpr OpenBeside(FamilyKey<OpenBeside> key) noexcept : Keyed{std::move(key).for_base<Keyed>()} {}
    explicit constexpr OpenBeside(FamilyKey<Keyed>& /*key*/, int /*number*/) noexcept;
};
struct TemplateBuilt : Keyed {
    explicit constexpr TemplateBuilt(FamilyKey<TemplateBuilt> key) noexcept : Keyed{std::move(key).for_base<Keyed>()} {}
    template <class Given>
    explicit constexpr TemplateBuilt(Given const& given, int number) noexcept;
};
struct DefaultBuilt {
    using brand_type = Family;
    constexpr DefaultBuilt() noexcept {}
    explicit constexpr DefaultBuilt(FamilyKey<DefaultBuilt> /*key*/) noexcept {}
    DefaultBuilt(DefaultBuilt const&) = delete("an object of the arena stays in it");
    DefaultBuilt(DefaultBuilt&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct CopyBuilt {
    using brand_type = Family;
    explicit constexpr CopyBuilt(FamilyKey<CopyBuilt> /*key*/) noexcept {}
    constexpr CopyBuilt(CopyBuilt const& /*other*/) noexcept {}
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct MoveBuilt {
    using brand_type = Family;
    explicit constexpr MoveBuilt(FamilyKey<MoveBuilt> /*key*/) noexcept {}
    MoveBuilt(MoveBuilt const&) = delete("an object of the arena stays in it");
    constexpr MoveBuilt(MoveBuilt&& /*other*/) noexcept {}
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct OpenBase {
    explicit constexpr OpenBase(int number) noexcept : value{number} {}
    int value = 0;
};
struct InheritsOpen : OpenBase {
    using brand_type = Family;
    using OpenBase::OpenBase;
    explicit constexpr InheritsOpen(FamilyKey<InheritsOpen> /*key*/) noexcept : OpenBase{0} {}
    InheritsOpen(InheritsOpen const&) = delete("an object of the arena stays in it");
    InheritsOpen(InheritsOpen&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
// The open constructor stands two bases down, so the reading of the middle
// base gives it from the reading of its own base.
struct OpenMiddle : OpenBase {
    using OpenBase::OpenBase;
};
struct InheritsOpenDeep : OpenMiddle {
    using brand_type = Family;
    using OpenMiddle::OpenMiddle;
    explicit constexpr InheritsOpenDeep(FamilyKey<InheritsOpenDeep> /*key*/) noexcept : OpenMiddle{0} {}
    InheritsOpenDeep(InheritsOpenDeep const&) = delete("an object of the arena stays in it");
    InheritsOpenDeep(InheritsOpenDeep&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct OtherTagBuilt {
    using brand_type = Family;
    explicit constexpr OtherTagBuilt(ArenaBuildKey<OtherFamily, OtherTagBuilt> /*key*/) noexcept {}
    OtherTagBuilt(OtherTagBuilt const&) = delete("an object of the arena stays in it");
    OtherTagBuilt(OtherTagBuilt&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct OtherClassBuilt {
    using brand_type = Family;
    explicit constexpr OtherClassBuilt(FamilyKey<Keyed> /*key*/) noexcept {}
    OtherClassBuilt(OtherClassBuilt const&) = delete("an object of the arena stays in it");
    OtherClassBuilt(OtherClassBuilt&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct ReferenceBuilt {
    using brand_type = Family;
    explicit constexpr ReferenceBuilt(FamilyKey<ReferenceBuilt> const& /*key*/) noexcept {}
    ReferenceBuilt(ReferenceBuilt const&) = delete("an object of the arena stays in it");
    ReferenceBuilt(ReferenceBuilt&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
struct OwnKey final {};
struct OwnKeyBuilt {
    using brand_type = Family;
    explicit constexpr OwnKeyBuilt(OwnKey /*key*/) noexcept {}
    OwnKeyBuilt(OwnKeyBuilt const&) = delete("an object of the arena stays in it");
    OwnKeyBuilt(OwnKeyBuilt&&) = delete("an object of the arena stays in it");
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};
template <class T>
consteval bool is_built_by_family() {
    return is_built_only_by_arena_v<T, Family> && brand_statement_v<T> == BrandStatement::of_object
        && std::is_same_v<carrier_brand_t<T const&, NoMarker>, Family>;
}
template <class T>
consteval bool is_unproven() {
    return !is_built_only_by_arena_v<T, Family> && brand_statement_v<T> == BrandStatement::unproven;
}
static_assert(is_built_by_family<Keyed>() && is_built_by_family<DerivedKeyed>());
static_assert(is_unproven<Loan>() && is_unproven<NoSeal>() && is_unproven<OpenBeside>());
static_assert(is_unproven<TemplateBuilt>() && is_unproven<DefaultBuilt>() && is_unproven<CopyBuilt>());
static_assert(is_unproven<MoveBuilt>() && is_unproven<InheritsOpen>() && is_unproven<OtherTagBuilt>());
static_assert(is_unproven<OtherClassBuilt>() && is_unproven<ReferenceBuilt>() && is_unproven<OwnKeyBuilt>());
static_assert(is_unproven<InheritsOpenDeep>());
static_assert(std::is_same_v<decltype(to(std::declval<Keyed&>())), Ref<Keyed, Family>>);
static_assert(std::is_same_v<decltype(to(std::declval<DerivedKeyed const&>())), Ref<DerivedKeyed const, Family>>);

// An owner of an arena tag is no object of an arena, so a door gives it a fresh
// brand.  A class outside the base that states branded_arena stays unproven (the
// fixture neg_core_to_of_a_product_class_with_branded_arena).
static_assert(brand_statement_v<BumpArena<Family>> == BrandStatement::of_owner);
template <class Object, class Tag>
constexpr bool has_brand_of_tag = std::is_same_v<decltype(to(std::declval<Object&>())), Ref<Object, Tag>>;
static_assert(!has_brand_of_tag<BumpArena<Family>, Family> && has_brand_of_tag<Keyed, Family>);

// make gives the key to a class that takes it, with and with no arguments after
// it, and no other code makes one.  A key has no copy, no move and no bytes form.
struct KeyedWithValue : Keyed {
    constexpr KeyedWithValue(FamilyKey<KeyedWithValue> key, int number) noexcept
        : Keyed{std::move(key).for_base<Keyed>()} {
        value = number;
    }
};
template <class T, class... Args>
constexpr bool family_makes =
    requires(BumpArena<Family>& arena, Alloc alloc, Args... args) { arena.make<T>(alloc, args...); };
static_assert(family_makes<Keyed> && family_makes<DerivedKeyed> && family_makes<KeyedWithValue, int>);
static_assert(!family_makes<KeyedWithValue> && !family_makes<OtherTagBuilt> && !family_makes<OtherClassBuilt>);
static_assert(ArenaMakes<Plain, Family, Alloc> && !ArenaMakes<Keyed, OtherFamily, Alloc>);
static_assert(!std::is_default_constructible_v<FamilyKey<Keyed>> && !std::is_copy_constructible_v<FamilyKey<Keyed>>);
static_assert(!std::is_move_constructible_v<FamilyKey<Keyed>> && !std::is_trivially_copyable_v<FamilyKey<Keyed>>);
static_assert(!std::is_constructible_v<FamilyKey<Keyed>, FamilyKey<DerivedKeyed>>);
static_assert(!ChoicePayload<FamilyKey<Keyed>> && !std::is_constructible_v<Record<FamilyKey<Keyed>>, FamilyKey<Keyed>>);

// The closed surface of the arena.
inline constexpr TextView bump_arena_names{"BumpArena make array build_array write_array try_take_block retained_bytes "
                                           "max_blocks block_alignment brand_type position_of"};
CRUCIBLE_CLOSED_SURFACE(bump_arena_names, BumpArena<Family>);

// The doors make, array, build_array and write_array have one definition in
// ArenaBuilds, and only BumpArena takes them, with its own brand.  So no other
// class gets a Ref or a run of a brand from the core of an arena.  An Epoch of
// foundation/alloc/EpochArena.h has doors of its own, which its check file
// pins.
template <class Arena, class Brand>
concept TakesArenaBuilds = requires { typename ArenaBuilds<Arena, Brand>; };
static_assert(TakesArenaBuilds<BumpArena<Family>, Family> && !TakesArenaBuilds<BumpArena<Family>, OtherFamily>);
static_assert(!TakesArenaBuilds<Plain, Family>);
static_assert(std::is_base_of_v<ArenaBuilds<BumpArena<Family>, Family>, BumpArena<Family>>);
static_assert(!type_parts_v<BumpArena<Family>>.keeps_own_borrows);

// The arena of with_bump_arena ends with the scope, so the door refuses a body
// that can store a borrow outside the scope, such as a body with a reference to
// an Option of a View, and admits the same body with a reference to a count
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Kept>
struct KeepsByReference final {
    Kept& kept;
    void operator()(BumpArena<Family>& /*arena*/) const noexcept {}
};
static_assert(!BumpScopeBody<KeepsByReference<Option<View<int const>>>, Family>);
static_assert(BumpScopeBody<KeepsByReference<std::size_t>, Family>);

}  // namespace detail::bump_arena_checks

}  // namespace foundation::core
