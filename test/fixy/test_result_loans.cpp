// The results of the doors that lend an object to a body.
//
//   - A body gives a Ref of an object of the process, or a loan of an arena of an outer
//     call, back through each such door.  Nothing ends the object while a program holds
//     the result, so the read after the door is good.
//   - A borrow of the lent object stays refused at each door: a Ref with the brand of an
//     object, a View, a reference and an address.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/CyclicBuffer.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/SpscEnds.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Loader.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/SpinLock.h>
#include <fixy/os/Stdio.h>
#include <foundation/Brand.h>
#include <foundation/Locked.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Grow.h>
#include <foundation/core/LapSealed.h>
#include <foundation/core/List.h>
#include <foundation/core/Paired.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/SmallList.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/FileReads.h>
#include <foundation/os/FpControl.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr int process_number = 7;
using ProcessLoan = core::Ref<int const, core::StaticStorageBrand>;

// A body that gives a loan of the process for each object that a door lends to it.
struct GivesProcessLoan final {
    [[nodiscard]] ProcessLoan operator()(auto&&...) const noexcept { return core::ref_of_static<^^process_number>(); }
};

// Bodies that give a borrow with no life: a reference to the lent object, and a View.
struct GivesLentReference final {
    template <class Lent>
    [[nodiscard]] Lent& operator()(Lent& lent, auto&&...) const noexcept {
        return lent;
    }
};
struct GivesView final {
    [[nodiscard]] core::View<int const> operator()(auto&&...) const noexcept { return {}; }
};

// The gate of each door that takes the type of a body or of a result.  The tests below
// call the doors of the containers.
struct[[= ::foundation::brand::arena_member_brand{}]] GateTag final {};
// The brand of one object, which names no life.
struct ObjectBrand final {};
template <class Given>
inline constexpr bool leaves_each_door =
    ::foundation::LeavesTheLock<Given> && ::fixy::spin::LeavesTheGate<Given>
    && ::fixy::concurrent::SpscFrameValue<Given> && ::fixy::thread::OwnedThreadValue<Given>
    && ::foundation::alloc::EpochResult<Given, GateTag>;
template <class Given>
inline constexpr bool leaves_one_door =
    ::foundation::LeavesTheLock<Given> || ::fixy::spin::LeavesTheGate<Given>
    || ::fixy::concurrent::SpscFrameValue<Given> || ::fixy::thread::OwnedThreadValue<Given>
    || ::foundation::alloc::EpochResult<Given, GateTag>;
static_assert(leaves_each_door<ProcessLoan> && leaves_each_door<core::Option<ProcessLoan>> && leaves_each_door<int>);
static_assert(!leaves_one_door<core::View<int const>> && !leaves_one_door<int const*>
              && !leaves_one_door<core::Ref<int const, ObjectBrand>>);

template <class Body>
inline constexpr bool runs_in_each_door =
    ::fixy::CyclicBody<Body, int> && core::BoxReadCallable<Body, int> && core::BoxFrameCallable<Body, int>
    && core::BoxFrameCallableWith<Body, int, int> && core::BoxReadCallableWith<Body, int, int>
    && core::BoxWordCallable<Body, int> && ::foundation::os::FpScopeBody<Body, core::FpMode{}>
    && core::LapResultLeaves<Body, int> && core::GivesPlainValue<Body, int>;
static_assert(runs_in_each_door<GivesProcessLoan>);
static_assert(!::fixy::CyclicBody<GivesLentReference, int> && !::fixy::CyclicBody<GivesView, int>);
static_assert(!core::BoxReadCallable<GivesLentReference, int> && !core::BoxReadCallable<GivesView, int>);
static_assert(!core::BoxFrameCallable<GivesLentReference, int> && !core::BoxFrameCallable<GivesView, int>);
static_assert(!core::BoxWordCallable<GivesLentReference, int> && !core::BoxWordCallable<GivesView, int>);
static_assert(!core::GivesPlainValue<GivesLentReference, int> && !core::GivesPlainValue<GivesView, int>);

// The context of a wait for a lock: the row of the test context narrowed to Test, Alloc and
// Div.
[[nodiscard]] auto spin_ctx() noexcept {
    return TestRunnerCtx{eff::testing::test()}
        .in_row<eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::Div>>();
}

[[nodiscard]] core::Alloc allocation() noexcept { return eff::testing::test().alloc; }

// The number behind a loan of the process, which the test reads after the door.
[[nodiscard]] int read_number(ProcessLoan loan) noexcept { return *loan; }

void doors_of_containers_give_a_loan_of_the_process(TestRunnerCtx const& test) {
    GivesProcessLoan const body{};

    core::FixedArray<int, 2> fixed{1, 2};
    CRUCIBLE_TEST_ASSERT(test, read_number(fixed.update(core::index<0>(), body)) == process_number);
    CRUCIBLE_TEST_ASSERT(test,
                         read_number(std::as_const(fixed).with_element(core::index<1>(), body)) == process_number);

    core::HeapArray<int> heap = core::mint_heap_array(allocation(), core::HeapCount<int>::constant<4>(), 0);
    CRUCIBLE_TEST_ASSERT(test, read_number(heap.update(1, body)) == process_number);
    CRUCIBLE_TEST_ASSERT(test, read_number(std::as_const(heap).with_element(9, body, body)) == process_number);

    core::MaskedArray<int> masked = core::mint_masked_array<int>(allocation(), core::MaskedCount::constant<4>());
    CRUCIBLE_TEST_ASSERT(test, read_number(masked.update_masked(5, body)) == process_number);
    CRUCIBLE_TEST_ASSERT(test, read_number(std::as_const(masked).with_masked(5, body)) == process_number);

    core::BitSet<130> const bits{};
    CRUCIBLE_TEST_ASSERT(test, read_number(bits.with_keys(body)) == process_number);

    core::GrowText const text = core::mint_grow_text(16);
    CRUCIBLE_TEST_ASSERT(test, read_number(text.with_view(body)) == process_number);

    core::SmallList<int, 2> const list =
        core::mint_small_list<int, 2>(core::Quantity<core::unit::Element, std::size_t>{8});
    CRUCIBLE_TEST_ASSERT(test, read_number(list.with_view(body)) == process_number);

    ::foundation::Locked<int> locked{};
    CRUCIBLE_TEST_ASSERT(test, read_number(locked.with(spin_ctx(), body)) == process_number);
    pass(test, "  doors_of_containers_give_a_loan_of_the_process: PASSED\n");
}

void frames_of_a_box_give_a_loan_of_the_process(TestRunnerCtx const& test) {
    GivesProcessLoan const body{};
    core::Box<int> box = core::mint_box<int>(allocation(), 3);
    CRUCIBLE_TEST_ASSERT(test, read_number(core::with_view(box, body)) == process_number);
    auto [loan, back] = core::with_mut(std::move(box), body);
    CRUCIBLE_TEST_ASSERT(test, read_number(loan) == process_number && *back == 3);
    pass(test, "  frames_of_a_box_give_a_loan_of_the_process: PASSED\n");
}

// A loan of the arena of an outer call names an object of that call, so it leaves the
// doors that the body of the call runs.
void doors_give_a_loan_of_an_outer_call(TestRunnerCtx const& test) {
    using Bytes = core::Quantity<core::unit::Byte, std::size_t>;
    int const total = core::with_bump_arena(allocation(), Bytes{4096}, []<class Arena>(Arena& arena) noexcept -> int {
        using CallLoan = core::Ref<int const, typename Arena::brand_type>;
        auto const number = arena.template make<int>(allocation(), 3);
        auto const give = [loan = CallLoan{number}](auto&&...) noexcept { return loan; };
        core::HeapArray<int> heap = core::mint_heap_array(allocation(), core::HeapCount<int>::constant<4>(), 0);
        CallLoan const of_array = heap.update(1, give);
        ::foundation::Locked<int> locked{};
        CallLoan const of_lock = locked.with(spin_ctx(), give);
        static_assert(!::foundation::alloc::EpochResult<core::View<int const>, GateTag>
                      && ::foundation::alloc::EpochResult<CallLoan, GateTag>);
        *number = 20;
        return *of_array + *of_lock;
    });
    CRUCIBLE_TEST_ASSERT(test, total == 40);
    pass(test, "  doors_give_a_loan_of_an_outer_call: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    doors_of_containers_give_a_loan_of_the_process(test);
    frames_of_a_box_give_a_loan_of_the_process(test);
    doors_give_a_loan_of_an_outer_call(test);
    pass(test, "test_result_loans: PASSED\n");
    return 0;
}
