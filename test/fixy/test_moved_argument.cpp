// An argument that the caller moves into a door (LentArgument of
// foundation/core/CaptureStore.h).  The body owns such an argument.  So a body that
// takes it by an rvalue reference and stores a borrow of its own local in it writes no
// object of the caller.
//
// The first group gives an object with a View to each door that forwards its
// arguments.  The body writes a View of its own array into the argument, and the
// caller then reads the View that its own object still holds.  The second group counts
// the moves: one for a parameter by value and one for a parameter by reference, and
// none for an argument that can keep no borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/CyclicBuffer.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Columns.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>

#include <concepts>
#include <cstddef>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace eff = ::foundation::effects;

using ::fixy::TestRunnerCtx;

struct KernelBrand {};

struct Holder {
    core::View<int const> note{};
};

// An element that build_at builds in its slot, because it fits in no two registers.
struct Large {
    ::fixy::FixedArray<double, 8> parts{};
};

// Writes a View of an array of this call into the argument.
void store_a_local(Holder& other) noexcept {
    core::FixedArray<int, 4> const local{7, 7, 7, 7};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[moved-argument-store](stored-borrow): the test proves that a body cannot reach the object of its caller through an argument that the caller moved, so the body leaves a View of its own array in the moved object.  The array ends with this call, and the moved object ends with the call of the door, so no code reads the View")
    other.note = local.view();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

// The maker of a holder of its own key.  It writes its argument first.
struct RingMaker {
    template <class Brand>
        requires(!std::same_as<Brand, core::Unkeyed>)
    [[nodiscard]] auto operator()(core::MintedBrand<Brand> proof, Holder&& other) const noexcept {
        store_a_local(other);
        return ::fixy::cyclic_buffer_owner<int, 4>(proof);
    }
};

// Gives an object with a View of two elements to the door, and reads the View after
// the door.
template <class Door>
void expect_kept(TestRunnerCtx const& test, Door const& door) noexcept {
    core::FixedArray<int, 2> const numbers{1, 2};
    Holder outer{numbers.view()};
    door(outer);
    int sum = 0;
    for (int const number : outer.note)
        sum += number;
    CRUCIBLE_TEST_ASSERT(test, outer.note.size() == 2);
    CRUCIBLE_TEST_ASSERT(test, sum == 3);
}

void test_each_door_keeps_the_object_of_its_caller(TestRunnerCtx const& test) {
    eff::Alloc const alloc = eff::testing::test().alloc;
    expect_kept(test, [alloc](Holder& outer) noexcept {
        auto box = core::mint_box<int>(alloc, 3);
        box = core::with_mut(
            std::move(box), [](int&, Holder&& other) noexcept { store_a_local(other); }, std::move(outer));
    });
    expect_kept(test, [alloc](Holder& outer) noexcept {
        auto const box = core::mint_box<int>(alloc, 3);
        core::with_view(box, [](int const&, Holder&& other) noexcept { store_a_local(other); }, std::move(outer));
    });
    expect_kept(test, [](Holder& outer) noexcept {
        core::FixedArray<core::Atomic<int>, 2> cells{};
        cells.with_element(
            core::index<0>(), [](core::Atomic<int>&, Holder&& other) noexcept { store_a_local(other); },
            std::move(outer));
    });
    expect_kept(test, [alloc](Holder& outer) noexcept {
        auto const columns =
            core::mint_heap_columns(alloc, core::ElementCount{2}, [](std::size_t) noexcept { return 1; });
        static_cast<void>(core::with_rows(
            columns.view(),
            [](auto rows, Holder&& other) noexcept {
                store_a_local(other);
                return rows.size();
            },
            std::move(outer)));
    });
    expect_kept(test, [](Holder& outer) noexcept {
        core::FixedColumns<4, int> const columns{};
        static_cast<void>(core::with_rows(
            columns,
            [](auto rows, Holder&& other) noexcept {
                store_a_local(other);
                return rows.size();
            },
            std::move(outer)));
    });
    expect_kept(test, [](Holder& outer) noexcept {
        core::FixedArray<double, 2> numbers{};
        numbers.build_at(
            core::index<0>(),
            [](Holder&& other) noexcept {
                store_a_local(other);
                return 3.0;
            },
            std::move(outer));
    });
    expect_kept(test, [](Holder& outer) noexcept {
        core::FixedArray<Large, 2> rows{};
        rows.build_at(
            core::index<0>(),
            [](Holder&& other) noexcept {
                store_a_local(other);
                return Large{};
            },
            std::move(outer));
    });
    expect_kept(test, [](Holder& outer) noexcept {
        auto const kept = core::mint_keyed(
            [](core::MintedBrand<core::Unkeyed>, Holder&& other) noexcept {
                store_a_local(other);
                return core::FixedArray<int, 2>{};
            },
            std::move(outer));
        static_cast<void>(kept.size());
    });
    expect_kept(test, [](Holder& outer) noexcept {
        auto const ring = core::mint_keyed(RingMaker{}, std::move(outer));
        static_cast<void>(ring.size());
    });
    // The body of the scope makes the object, because it captures none that keeps a View.
    os::with_fp_scope<core::kFpModeIeee>([&test](os::FpScope<core::kFpModeIeee> const& scope) noexcept {
        auto const ctx = ::fixy::mint_kernel_context<KernelBrand>(scope);
        expect_kept(test, [&ctx](Holder& outer) noexcept {
            ::fixy::run_kernel(
                ctx, [](auto const&, Holder&& other) noexcept { store_a_local(other); }, std::move(outer));
        });
    });
    expect_kept(test, [](Holder& outer) noexcept {
        os::run_in_fp_mode<core::kFpModeIeee>([](Holder&& other) noexcept { store_a_local(other); }, std::move(outer));
    });
    ::fixy::check::pass(test, "no door lets its body write an object that the caller moved into it\n");
}

// A class that counts its moves.  A holder of a View can keep a borrow, and a holder of
// an int can not.
template <class Kept>
struct Counted {
    Kept kept{};
    int moves = 0;

    Counted() noexcept = default;
    Counted(Counted&& other) noexcept : kept{other.kept}, moves{other.moves + 1} {}
    Counted& operator=(Counted&&) = delete("the test moves a value into a new object only");
    Counted(Counted const&) = delete("the test counts the moves of one object");
    Counted& operator=(Counted const&) = delete("the test counts the moves of one object");
    ~Counted() = default;
};

using CountedView = Counted<core::View<int const>>;
using CountedInt = Counted<int>;

void test_a_door_moves_an_argument_one_time(TestRunnerCtx const& test) {
    auto const box = core::mint_box<int>(eff::testing::test().alloc, 3);
    int const by_value =
        core::with_view(box, [](int const&, CountedView other) noexcept { return other.moves; }, CountedView{});
    CRUCIBLE_TEST_ASSERT(test, by_value == 1);
    int const by_reference =
        core::with_view(box, [](int const&, CountedView&& other) noexcept { return other.moves; }, CountedView{});
    CRUCIBLE_TEST_ASSERT(test, by_reference == 1);
    CountedView named{};
    int const by_name = core::with_view(
        box, [](int const&, CountedView const& other) noexcept { return other.moves; }, std::as_const(named));
    CRUCIBLE_TEST_ASSERT(test, by_name == 0);
    int const with_no_slot =
        core::with_view(box, [](int const&, CountedInt&& other) noexcept { return other.moves; }, CountedInt{});
    CRUCIBLE_TEST_ASSERT(test, with_no_slot == 0);

    core::FixedColumns<4, int> const columns{};
    int const of_rows =
        core::with_rows(columns, [](auto, CountedView other) noexcept { return other.moves; }, CountedView{});
    CRUCIBLE_TEST_ASSERT(test, of_rows == 1);
    // The element is no int, because the argument names an int and could name an element.
    core::FixedArray<bool, 2> has_one_move{};
    has_one_move.build_at(core::index<0>(), [](CountedView other) noexcept { return other.moves == 1; }, CountedView{});
    CRUCIBLE_TEST_ASSERT(test, has_one_move.at(core::index<0>()));
    ::fixy::check::pass(test, "a door gives a value to its body with one move\n");
}

// A View of counts moves in and comes back.  The elements belong to the caller, and the count of
// the View that ended is no std::size_t, so the result borrows no part of it.
void test_a_view_of_counts_comes_back(TestRunnerCtx const& test) {
    core::FixedArray<std::size_t, 3> const counts{2, 3, 5};
    core::View<std::size_t const> given = counts.view();
    core::View<std::size_t const> const back = os::run_in_fp_mode<core::kFpModeIeee>(
        [](core::View<std::size_t const> other) noexcept { return other; }, std::move(given));
    std::size_t sum = 0;
    for (std::size_t const count : back)
        sum += count;
    CRUCIBLE_TEST_ASSERT(test, sum == 10);
    ::fixy::check::pass(test, "a View of counts moves into a door and comes back\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    test_each_door_keeps_the_object_of_its_caller(test);
    test_a_door_moves_an_argument_one_time(test);
    test_a_view_of_counts_comes_back(test);
    return 0;
}
