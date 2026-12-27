// The compile-time checks of foundation/core/Life.h.

#include <foundation/core/Life.h>

#include <foundation/Brand.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Ref.h>

#include <concepts>
#include <cstddef>
#include <meta>

namespace foundation::core {

namespace detail::life_checks {

using ::foundation::brand::arena_family_brand;
using ::foundation::brand::arena_member_brand;
using ::foundation::brand::CallLife;
using ::foundation::brand::DefaultBrand;
using ::foundation::brand::outlived_by;

// Three arenas in an order that the statements of their tags give, and an arena whose
// tag states nothing.  The tag of a node states both of the others.  A second tag at the
// end of the chain states the region alone, and a chain of two statements proves nothing
// about its ends (the fixture neg_core_bump_arena_keeps_a_loan_by_a_chain).
struct[[= arena_family_brand{}]] KernelTag final {};
struct[[= arena_family_brand{}]][[= outlived_by<KernelTag>{}]] RegionTag final {};
struct[[= arena_family_brand{}]][[= outlived_by<RegionTag>{}]][[= outlived_by<KernelTag>{}]] NodeTag final {};
struct[[= arena_family_brand{}]][[= outlived_by<RegionTag>{}]] ChainTag final {};
struct[[= arena_family_brand{}]] LoneTag final {};

// An owner with an epoch arena, whose tag states the kernel arena too.
struct Stage {
    struct[[= arena_member_brand{}]][[= outlived_by<KernelTag>{}]] Tag final {
        static consteval ByteCount epoch_budget() noexcept { return ByteCount{4096}; }
    };
    ::foundation::alloc::EpochArena<Tag> arena =
        ::foundation::alloc::mint_epoch_arena<Tag>(Quantity<unit::Byte, std::size_t>{4096});
};
using StageEpoch = ::foundation::alloc::EpochOf<Stage::Tag>;

// A tag that states an epoch.  An epoch is no named tag, so the statement is no order.
struct[[= arena_family_brand{}]][[= outlived_by<StageEpoch>{}]] StatesAnEpoch final {};

// A body of a call that holds one value of each type.
template <class... Held>
struct Body final {
    [[no_unique_address]] Record<Held...> held;
};

// ── The lives ─────────────────────────────────────────────────────────

static_assert(Life<StaticStorageBrand> && Life<KernelTag> && Life<Stage::Tag> && Life<StageEpoch>);
static_assert(!Life<DefaultBrand> && !Life<int> && !Life<Lives<KernelTag>>);
consteval bool tells_a_life_from_a_brand() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Object = CRUCIBLE_FRESH_BRAND;
    using Call = CallLife<Name>;
    return Life<Call> && !Life<Object> && !Life<BrandedElement<Call>> && !Life<ScopedObjectBrand<Call>>;
}

// The bare scope brand of a door that names no body is the life of its call.  A body
// that names it shows the order, and the name of a life in its own type shows none.
consteval bool takes_a_bare_scope_brand_for_a_call() {
    using Bare = CRUCIBLE_SCOPE_BRAND;
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Inner = CallLife<Name, Body<Ref<int, Bare>>>;
    return Life<Bare> && Outlives<Bare, Bare> && Outlives<Bare, Inner> && !Outlives<Inner, Bare>
        && !Outlives<Name, Inner> && !Outlives<Bare, KernelTag>;
}
static_assert(takes_a_bare_scope_brand_for_a_call());
static_assert(tells_a_life_from_a_brand());

// The order goes on through a call that names its body.  It ends at a call with a bare
// scope brand, because no type shows what encloses that one.  A body that names both
// calls shows both.
consteval bool ends_the_order_at_a_bare_scope_brand() {
    using Bare = CRUCIBLE_SCOPE_BRAND;
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using LastName = CRUCIBLE_SCOPE_BRAND;
    using Outer = CallLife<OuterName, Body<int>>;
    using BesideBare = CallLife<InnerName, Body<BrandedIndex<Bare>>>;
    using NamesBoth = CallLife<InnerName, Body<BrandedIndex<Bare>, Ref<int, Outer>>>;
    using Last = CallLife<LastName, Body<Ref<int, NamesBoth>>>;
    return Outlives<Bare, BesideBare> && !Outlives<Outer, BesideBare> && Outlives<Bare, NamesBoth>
        && Outlives<Outer, NamesBoth> && Outlives<Outer, Last> && Outlives<Bare, Last>;
}
static_assert(ends_the_order_at_a_bare_scope_brand());

// ── The place of a life in the order ──────────────────────────────────

// A tag states each arena that outlives its own arena.
static_assert(Outlives<KernelTag, RegionTag> && !Outlives<RegionTag, KernelTag>);
static_assert(Outlives<RegionTag, NodeTag> && Outlives<KernelTag, NodeTag>);
static_assert(!Outlives<LoneTag, RegionTag> && !Outlives<KernelTag, LoneTag>);
static_assert(Outlives<RegionTag, ChainTag> && !Outlives<KernelTag, ChainTag>);

// A tag that is only declared is no life, and a unit keeps that answer.  So a tag has its
// definition before its first use, and a use that comes too early refuses.
struct LateTag;
struct[[= arena_family_brand{}]][[= outlived_by<LateTag>{}]] StatesLateTag final {};
static_assert(!Life<LateTag> && !Outlives<LateTag, StatesLateTag>);
struct[[= arena_family_brand{}]] LateTag final {};
static_assert(!Life<LateTag> && !Outlives<LateTag, StatesLateTag>);

// A loan with the tag of an epoch arena is of a different arena, so the tag does not
// outlive the epoch, and what the tag states does not reach the epoch.
static_assert(!Outlives<Stage::Tag, StageEpoch> && !Outlives<StageEpoch, Stage::Tag>);
static_assert(Outlives<KernelTag, Stage::Tag> && !Outlives<KernelTag, StageEpoch>);
static_assert(Life<StatesAnEpoch> && !Outlives<StageEpoch, StatesAnEpoch>);

// A brand that names one run outlives itself.  A named tag can name many arenas at one
// time, so it does not.
static_assert(Outlives<StaticStorageBrand, StaticStorageBrand> && Outlives<StageEpoch, StageEpoch>);
static_assert(!Outlives<KernelTag, KernelTag> && !Outlives<Stage::Tag, Stage::Tag>);

// No mark makes a life longer.  A tag of an arena that carries the mark of an epoch
// too can name two arenas, and a class that states its own life can be the brand of a
// local object.  A cv qualifier makes no second process.
struct[[= arena_family_brand{}]][[= ::foundation::brand::epoch_brand{}]] MarkedTwice final {};
struct[[= ::foundation::brand::life{}]] StatedLife final {};
static_assert(Life<MarkedTwice> && !Outlives<MarkedTwice, MarkedTwice> && !Outlives<MarkedTwice, KernelTag>);
static_assert(Life<StatedLife> && !Outlives<StatedLife, StatedLife> && !Outlives<StatedLife, KernelTag>);
static_assert(!Outlives<StatedLife, Lives<>> && Outlives<StaticStorageBrand const, StatedLife>);

// The order goes on through a call and not through a tag.  A tag whose argument names a
// call is inside the call.  A second tag that states the first one shows nothing about
// the call, because no arena of the first tag must be alive.
template <class Owner>
struct[[= arena_family_brand{}]] ShelfTag final {};
template <class Outer>
consteval bool ends_the_order_at_a_tag() {
    struct[[= arena_family_brand{}]][[= outlived_by<ShelfTag<Outer>>{}]] BesideTag final {};
    return Outlives<Outer, ShelfTag<Outer>> && Outlives<ShelfTag<Outer>, BesideTag> && !Outlives<Outer, BesideTag>;
}
consteval bool ends_the_order_at_a_tag_of_a_call() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    return ends_the_order_at_a_tag<CallLife<Name, Body<int>>>();
}
static_assert(ends_the_order_at_a_tag_of_a_call());

// The head of a door takes the life of its own name and bodies, and no other one.
consteval bool takes_the_life_of_its_own_call() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Other = CRUCIBLE_SCOPE_BRAND;
    using ::foundation::brand::LifeOfCall;
    return LifeOfCall<CallLife<Name, Body<int>>, Name, Body<int>> && !LifeOfCall<CallLife<Name>, Name, Body<int>>
        && !LifeOfCall<CallLife<Other, Body<int>>, Name, Body<int>> && !LifeOfCall<Name, Name, Body<int>>;
}
static_assert(takes_the_life_of_its_own_call());

// A kind of life that no file of the base names.  Its mark makes it a life, and its
// arguments give it a place.  A mark proves no single run, so a lane does not outlive
// itself.
struct lane_life : ::foundation::brand::life {};
template <class Parent, std::size_t Index>
struct[[= lane_life{}]] Lane final {};
consteval bool gives_a_new_kind_its_place() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Call = CallLife<Name>;
    using First = Lane<Call, 0>;
    using Second = Lane<Call, 1>;
    using Nested = Lane<First, 0>;
    bool const is_inside = Outlives<Call, First> && Outlives<Call, Nested> && !Outlives<First, Call>;
    return Life<First> && is_inside && !Outlives<First, First> && !Outlives<First, Second>
        && !Outlives<Lane<KernelTag, 0>, KernelTag> && !Outlives<KernelTag, Lane<KernelTag, 0>>;
}
static_assert(gives_a_new_kind_its_place());

// A call ends inside each call that its body names, directly or through others, and
// the depth of the name in the type of a capture makes no difference.
consteval bool orders_calls_by_their_captures() {
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using MiddleName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using Outer = CallLife<OuterName, Body<int>>;
    using Middle = CallLife<MiddleName, Body<int, Ref<int, Outer>>>;
    using Inner = CallLife<InnerName, Body<Option<BrandedIndex<Middle>>>>;
    using Beside = CallLife<InnerName, Body<int>>;
    bool const is_ordered = Outlives<Outer, Middle> && Outlives<Middle, Inner> && Outlives<Outer, Inner>;
    bool const is_reversed = Outlives<Middle, Outer> || Outlives<Inner, Middle> || Outlives<Inner, Outer>;
    bool const is_guessed = Outlives<Outer, Beside> || Outlives<Beside, Outer> || Outlives<Middle, Beside>;
    return is_ordered && !is_reversed && !is_guessed;
}
static_assert(orders_calls_by_their_captures());

// A capture that names a tag or an epoch shows no order: a second arena has the same
// tag, and the body can hold that one.  A capture that names a call only in an
// argument of its brand shows the call.
consteval bool reads_only_calls_in_a_body() {
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using Outer = CallLife<OuterName, Body<int>>;
    using HoldsATag = CallLife<InnerName, Body<Ref<int, KernelTag>, Ref<int, StageEpoch>>>;
    using HoldsAnElement = CallLife<InnerName, Body<Ref<int, BrandedElement<Outer>>>>;
    return !Outlives<KernelTag, HoldsATag> && !Outlives<StageEpoch, HoldsATag> && Outlives<Outer, HoldsAnElement>;
}
static_assert(reads_only_calls_in_a_body());

// ── The laws ──────────────────────────────────────────────────────────

inline constexpr std::meta::info kProcess = ^^StaticStorageBrand;

// The lives, with no alias, as a list.
template <std::same_as<std::meta::info>... Each>
[[nodiscard]] consteval LifeList list_of(Each... lives) {
    LifeList list;
    (list.push(std::meta::dealias(lives)), ...);
    return list;
}

// A tag that states the shelf of a call, and that names the call nowhere itself.
template <class Outer>
[[nodiscard]] consteval std::meta::info tag_beside_a_shelf() {
    struct[[= arena_family_brand{}]][[= outlived_by<ShelfTag<Outer>>{}]] BesideTag final {};
    return ^^BesideTag;
}

// A call, the tag of an arena inside it, and a tag that states that tag.
[[nodiscard]] consteval LifeList sample_shelf() {
    using Name = CRUCIBLE_SCOPE_BRAND;
    using Outer = CallLife<Name, Body<int>>;
    return list_of(^^Outer, ^^ShelfTag<Outer>, tag_beside_a_shelf<Outer>());
}

// The lives that the laws read: each kind, with the chains and with lives of no order.
[[nodiscard]] consteval LifeList sample_lives() {
    using OuterName = CRUCIBLE_SCOPE_BRAND;
    using InnerName = CRUCIBLE_SCOPE_BRAND;
    using Outer = CallLife<OuterName, Body<int>>;
    using Inner = CallLife<InnerName, Body<Ref<int, Outer>>>;
    LifeList lives = list_of(kProcess, ^^KernelTag, ^^RegionTag, ^^NodeTag, ^^ChainTag, ^^LoneTag, ^^Stage::Tag,
                             ^^StageEpoch, ^^StatesAnEpoch, ^^Outer, ^^Inner);
    for (std::meta::info const life : sample_shelf()) {
        lives.push(life);
    }
    return lives;
}

// The rows that the laws read: the empty row, each life alone, and each pair.
[[nodiscard]] consteval LifeList rows_of(LifeList const& lives) {
    LifeList rows;
    rows.push(^^Lives<>);
    for (std::size_t first = 0; first < lives.size(); ++first) {
        for (std::size_t second = first; second < lives.size(); ++second) {
            rows.push(std::meta::substitute(^^Lives, list_of(lives[first], lives[second])));
        }
    }
    return rows;
}

// True when the first row holds each life of the second one.
[[nodiscard]] consteval bool holds_each_life_of(std::meta::info row, std::meta::info part) {
    LifeList held;
    LifeList asked;
    list_row_(held, row);
    list_row_(asked, part);
    for (std::meta::info const life : asked) {
        if (!held.contains(life)) return false;
    }
    return true;
}

// True when the two rows hold the same lives, in any order.
[[nodiscard]] consteval bool are_equal_rows(std::meta::info left, std::meta::info right) {
    return holds_each_life_of(left, right) && holds_each_life_of(right, left);
}

// True when the life is in the row, or when a chain of the order leads from it to a life
// of the row, through lives of the parts alone.
[[nodiscard]] consteval bool leads_to_a_life_of(std::meta::info row, std::meta::info life, LifeList const& parts) {
    LifeList kept;
    list_row_(kept, row);
    LifeList reached = list_of(life);
    for (std::size_t next = 0; next < reached.size(); ++next) {
        if (kept.contains(reached[next])) return true;
        for (std::meta::info const other : parts) {
            if (other != reached[next] && life_outlives_(reached[next], other)) push_once_(reached, other);
        }
    }
    return false;
}

// The laws of the order.  A life outlives itself exactly when its brand names one run,
// no two lives outlive each other, and the order goes through a third life that is no
// tag of an arena.  The process outlives each life, and only the process outlives the
// process.
consteval bool obeys_the_laws_of_an_order() {
    LifeList const lives = sample_lives();
    for (std::meta::info const one : lives) {
        if (outlives_(one, one) == is_arena_tag_(one) || !outlives_(kProcess, one)) return false;
        if (one != kProcess && outlives_(one, kProcess)) return false;
        for (std::meta::info const two : lives) {
            if (one != two && outlives_(one, two) && outlives_(two, one)) return false;
            if (is_arena_tag_(two) || !outlives_(one, two)) continue;
            for (std::meta::info const three : lives) {
                if (outlives_(two, three) && !outlives_(one, three)) return false;
            }
        }
    }
    return true;
}
static_assert(obeys_the_laws_of_an_order());

// The laws of the join.  It has no order of its parts, and a row joined with itself is the
// row joined with the empty row.  It drops a life only when a chain leads from that life to
// a life that stays, so a value of the parts is open while the join is.  It outlives each
// row that both parts outlive.  A second join with one of the parts keeps each life of the
// first one, and it can hold more, because the order ends at a tag.
consteval bool obeys_the_laws_of_a_join(LifeList const& lives) {
    LifeList const rows = rows_of(lives);
    for (std::meta::info const left : rows) {
        if (!are_equal_rows(join_lives_(left, left), join_lives_(left, ^^Lives<>))) return false;
        for (std::meta::info const right : rows) {
            std::meta::info const joined = join_lives_(left, right);
            if (!are_equal_rows(joined, join_lives_(right, left))) return false;
            if (!holds_each_life_of(join_lives_(joined, right), joined)) return false;
            LifeList parts;
            list_row_(parts, left);
            list_row_(parts, right);
            for (std::meta::info const life : parts) {
                if (life != kProcess && !leads_to_a_life_of(joined, life, parts)) return false;
            }
            for (std::meta::info const third : lives) {
                if (outlives_(left, third) && outlives_(right, third) && !outlives_(joined, third)) return false;
            }
        }
    }
    return true;
}
static_assert(obeys_the_laws_of_a_join(list_of(kProcess, ^^KernelTag, ^^RegionTag, ^^NodeTag, ^^LoneTag)));
static_assert(obeys_the_laws_of_a_join(list_of(^^KernelTag, ^^RegionTag, ^^ChainTag)));
static_assert(obeys_the_laws_of_a_join(sample_shelf()));

// With a chain that ends at a tag, the two rows that join first decide what stays.  Both
// rows are true, and the one with more lives proves less.
static_assert(__is_same(join_lives_t<join_lives_t<KernelTag, RegionTag>, ChainTag>, Lives<ChainTag>));
static_assert(__is_same(join_lives_t<KernelTag, join_lives_t<RegionTag, ChainTag>>, Lives<KernelTag, ChainTag>));

// A row holds one life of each chain, the shortest one, and it drops the process.
static_assert(__is_same(join_lives_t<KernelTag, RegionTag>, Lives<RegionTag>));
static_assert(__is_same(join_lives_t<Lives<RegionTag, LoneTag>, StageEpoch>, Lives<RegionTag, LoneTag, StageEpoch>));
static_assert(__is_same(join_lives_t<StaticStorageBrand, StaticStorageBrand>, Lives<>));
static_assert(Outlives<Lives<>, StaticStorageBrand> && Outlives<StaticStorageBrand, Lives<>>);

// A brand that is no life outlives nothing, also not itself, and a row that holds it
// outlives nothing either.  So a value with a loan of an unknown owner fits nowhere.
// Only the process outlives such a brand.
static_assert(!Outlives<DefaultBrand, DefaultBrand> && !Outlives<KernelTag, DefaultBrand>);
static_assert(Outlives<StaticStorageBrand, DefaultBrand>);
static_assert(Outlives<KernelTag, RegionTag> && !Outlives<join_lives_t<KernelTag, DefaultBrand>, RegionTag>);

}  // namespace detail::life_checks

}  // namespace foundation::core
