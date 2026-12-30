// The compile-time checks of foundation/core/RunSet.h.

#include <foundation/core/RunSet.h>

#include <foundation/Brand.h>
#include <foundation/core/Array.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::run_set_checks {

struct Wide {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// Two runs at slot 0 and one run at slot 1.
using Mixed = RunSet<std::uint16_t, RunOf<std::uint32_t, 0>, RunOf<Wide, 0>, RunOf<std::uint64_t, 1>>;

// The shape of the arrays of one traced op: three runs of the inputs, two
// runs of the outputs and one run of the scalars.
using SixRuns = RunSet<std::uint16_t, RunOf<std::uint32_t, 1>, RunOf<std::uint32_t, 0>, RunOf<std::uint32_t, 0>,
                       RunOf<Wide, 0>, RunOf<Wide, 1>, RunOf<std::int64_t, 2>>;

// The table of counts holds one count for each slot, and the pointers come
// first.  So six runs with three counts of two bytes hold 54 bytes.
static_assert(Mixed::slot_count == 2 && Mixed::run_count == 3);
static_assert(SixRuns::slot_count == 3 && SixRuns::run_count == 6);
static_assert(sizeof(Mixed) == 3 * sizeof(void*) + 8 && alignof(Mixed) == alignof(void*));
static_assert(sizeof(SixRuns) == 56);
static_assert(Mixed::slot_of<0> == 0 && Mixed::slot_of<1> == 0 && Mixed::slot_of<2> == 1);
static_assert(std::is_same_v<Mixed::element_t<1>, Wide>);

// The indexes of a set name each run in the order of the set, and the record of them
// holds no byte of a run.
static_assert(std::is_same_v<decltype(Mixed::indexes()), Record<StaticIndex<0>, StaticIndex<1>, StaticIndex<2>>>);
static_assert(std::is_empty_v<decltype(SixRuns::indexes())>);

// A set copies, and it ends with no work.  The seal refuses a byte copy, so
// the set is not trivially copyable, as a View is not.
static_assert(std::is_nothrow_default_constructible_v<Mixed> && std::is_trivially_destructible_v<Mixed>);
static_assert(std::is_nothrow_copy_constructible_v<Mixed> && std::is_nothrow_copy_assignable_v<Mixed>);
static_assert(!std::is_trivially_copyable_v<Mixed>);

// A run takes an element that a View takes.  A run of const elements gives
// only const elements.  A set takes an unsigned count and runs only.
template <class T>
concept CanRun = requires { typename RunOf<T, 0>; };
static_assert(CanRun<Wide> && CanRun<Wide const> && !CanRun<int[2]> && !CanRun<int&>);
template <class Count, class... Runs>
concept CanSet = requires { typename RunSet<Count, Runs...>; };
static_assert(CanSet<std::uint16_t, RunOf<int, 0>> && CanSet<std::size_t, RunOf<int, 2>>);
static_assert(!CanSet<int, RunOf<int, 0>> && !CanSet<bool, RunOf<int, 0>> && !CanSet<std::uint16_t, int>);
static_assert(!CanSet<std::uint16_t>);

// A set of an arena has the layout of a set of any owner, and it copies as
// that set does.  Only the two sets keep a run in their table, so a class that
// derives from a table keeps none.
struct[[= ::foundation::brand::arena_family_brand{}]] CheckArena final {};
struct[[= ::foundation::brand::arena_family_brand{}]] OtherArena final {};
template <class Brand>
using MixedOf = ArenaRunSet<std::uint16_t, Brand, RunOf<std::uint32_t, 0>, RunOf<Wide, 0>, RunOf<std::uint64_t, 1>>;
using ArenaMixed = MixedOf<CheckArena>;
static_assert(sizeof(ArenaMixed) == sizeof(Mixed) && alignof(ArenaMixed) == alignof(Mixed));
static_assert(ArenaMixed::slot_count == 2 && ArenaMixed::run_count == 3 && ArenaMixed::slot_of<2> == 1);
static_assert(std::is_nothrow_copy_constructible_v<ArenaMixed> && std::is_nothrow_copy_assignable_v<ArenaMixed>);
static_assert(std::is_trivially_destructible_v<ArenaMixed> && !std::is_trivially_copyable_v<ArenaMixed>);
static_assert(std::is_same_v<ArenaMixed::brand_type, CheckArena>);
struct DerivedTable : RunTable_<std::uint16_t, CheckArena, RunOf<std::uint32_t, 0>> {
    template <class Self>
    static constexpr bool keeps = requires(Self& self, View<std::uint32_t> run) { self.template keep_run_<0>(run); };
};
static_assert(!DerivedTable::keeps<DerivedTable>);

// Only an ArenaRun of the brand of the set gives a run to it.  A run of the
// elements of another arena, a View, and a run of other elements do not.  The
// set of any owner takes a View and no ArenaRun.  A set names an arena, so the
// erased brand gives no set of an arena.
template <class Set, class Run>
concept TakesSecond = requires(Set& set, Run& run) { set.template set<1>(run); };
static_assert(TakesSecond<ArenaMixed, ArenaRun<Wide, CheckArena>> && TakesSecond<Mixed, View<Wide>>);
static_assert(!TakesSecond<ArenaMixed, ArenaRun<Wide, OtherArena>> && !TakesSecond<ArenaMixed, View<Wide>>);
static_assert(!TakesSecond<ArenaMixed, ArenaRun<Wide const, CheckArena>>);
static_assert(!TakesSecond<ArenaMixed, ArenaRun<std::uint32_t, CheckArena>>);
static_assert(!TakesSecond<Mixed, ArenaRun<Wide, CheckArena>>);
template <class Brand>
concept CanNameArena = requires { typename MixedOf<Brand>; };
static_assert(CanNameArena<CheckArena> && !CanNameArena<::foundation::brand::DefaultBrand> && !CanNameArena<int>);

// view<I>() gives a View of const elements, also of a set that is not const,
// so no door of a set writes an element.  The View of a temporary set is
// refused.
static_assert(std::is_same_v<decltype(std::declval<Mixed&>().view<1>()), View<Wide const>>);
static_assert(std::is_same_v<decltype(std::declval<Mixed const&>().view<1>()), View<Wide const>>);
static_assert(std::is_same_v<decltype(std::declval<ArenaMixed&>().view<1>()), View<Wide const>>);
template <class Set>
concept ViewsFirst = requires { std::declval<Set>().template view<0>(); };
static_assert(ViewsFirst<Mixed&> && ViewsFirst<Mixed const&>);
static_assert(!ViewsFirst<Mixed&&> && !ViewsFirst<Mixed const&&>);
static_assert(ViewsFirst<ArenaMixed const&> && !ViewsFirst<ArenaMixed&&> && !ViewsFirst<ArenaMixed const&&>);

// An index past the runs and a slot past the table do not compile.
template <class Set>
concept ViewsFourth = requires { std::declval<Set&>().template view<3>(); };
template <class Set>
concept CountsThird = requires { std::declval<Set&>().template count<2>(); };
static_assert(!ViewsFourth<Mixed> && !CountsThird<Mixed>);

// The three states of a run: no elements at a count above zero, a count of
// zero, and the elements of the count.  A new count drops the runs of its
// slot only.  The runs hold const elements, so the View of each array gives
// them.
[[nodiscard]] consteval bool states_of_a_run() noexcept {
    using ReadMixed =
        RunSet<std::uint16_t, RunOf<std::uint32_t const, 0>, RunOf<Wide const, 0>, RunOf<std::uint64_t const, 1>>;
    FixedArray<std::uint32_t, 3> const numbers{1, 2, 3};
    FixedArray<std::uint64_t, 2> const wide_numbers{7, 8};
    ReadMixed set{};
    bool const starts_empty = set.has_run<0>() && set.view<0>().size() == 0 && set.count<0>() == 0;
    set.set_count<0>(3);
    set.set_count<1>(2);
    bool const absent = !set.has_run<0>() && set.view<0>().size() == 0 && set.count<0>() == 3;
    set.set<0>(numbers.view());
    set.set<2>(wide_numbers.view());
    bool const full = set.has_run<0>() && set.view<0>().size() == 3 && !set.has_run<1>() && set.has_run<2>();
    set.set_count<0>(2);
    bool const dropped = !set.has_run<0>() && set.view<0>().size() == 0 && set.view<2>().size() == 2;
    set.set_count<0>(0);
    bool const zero = set.has_run<0>() && set.has_run<1>() && set.view<1>().size() == 0;
    return starts_empty && absent && full && dropped && zero;
}
static_assert(states_of_a_run());

}  // namespace detail::run_set_checks

}  // namespace foundation::core
