// The unwind of an error of PyTorch through the record of one op
// (run_recorded_op of vessel/torch/record_kernel.h).
//
// An operator of PyTorch reports an error with a C++ exception.  The
// exception leaves the record of the op through its nest and through the
// frame or the list of its slots.  Each of them closes in the unwind: after
// the error, the record stack holds no slot and no open nest, and the nest
// gives the opaque op at the depth of the op.  The next op then opens its nest
// at the same depth and its frame at the start of the stack.  A parent op that
// catches the error of a child keeps its own frame and its depth.
//
// Each case runs with the slots in a frame of the record stack of the Vigil,
// and with the slots in a list on the stack of the call.

#include "../vessel/torch/record_kernel.h"

#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <ATen/ATen.h>
#include <c10/util/Exception.h>

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The slots of the record of one op of the test.
constexpr uint32_t kSlots = 4;

// The depth of an op at the top, and of an op inside it.
constexpr crucible::OpDepth kTop{uint16_t{0}};
constexpr crucible::OpDepth kChild{uint16_t{1}};

// A named operator name lends its C text, and a temporary name does not.
template <class Name>
concept LendsCText = requires { std::declval<Name>().c_text(); };
template <class Name>
concept LendsCStr = requires { std::declval<Name>().c_str(); };
using OpName = crucible::vessel::QualifiedOpName;
static_assert(LendsCText<OpName const&> && !LendsCText<OpName>);
static_assert(LendsCStr<OpName const&> && !LendsCStr<OpName>);

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[unwind-raises-pytorch]: the test raises an error of PyTorch through the record of one op and catches it")

// Runs one op whose record raises an error of PyTorch: the product of two
// matrices whose shapes do not fit.  Gives true when the error reached this
// frame.
template <bool RecordsInFrame>
[[nodiscard]] bool raise_through_record(crucible::Vigil& vigil) {
    auto record = [](crucible::VigilOpNest const&, auto) -> int {
        static_cast<void>(at::mm(at::ones({2, 3}), at::ones({4, 5})));
        return 0;
    };
    try {
        static_cast<void>(crucible::vessel::run_recorded_op<int, kSlots, RecordsInFrame>(vigil, record));
    } catch (c10::Error const&) {
        return true;
    }
    return false;
}

// The record of an op whose error the caller caught leaves no slot and no
// nest, and its nest gives the opaque op.  The next op then gets the depth of
// the top and the slots of the start of the stack.
template <bool RecordsInFrame>
void test_an_error_closes_the_record(crucible::Vigil& vigil) {
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    const crucible::OpRecordStack& stack = vigil.op_record_stack(fg);
    const uint64_t given = stack.given();

    CRUCIBLE_TEST_ASSERT(kTest, raise_through_record<RecordsInFrame>(vigil) && "the error reaches the caller");
    CRUCIBLE_TEST_ASSERT(kTest, stack.held() == 0 && "the unwind gives back the slots of the op");
    CRUCIBLE_TEST_ASSERT(kTest, stack.depth() == kTop && "the unwind closes the nest of the op");
    CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 1 && stack.last_given_depth() == kTop
                                    && "the nest gives the opaque op at the depth of the op");

    uint32_t held_in_next = 0;
    crucible::OpDepth depth_of_next{uint16_t{7}};
    auto next = [&](crucible::VigilOpNest const& nest, auto) -> int {
        held_in_next = stack.held();
        depth_of_next = nest.depth();
        return 1;
    };
    CRUCIBLE_TEST_ASSERT(kTest, (crucible::vessel::run_recorded_op<int, kSlots, RecordsInFrame>(vigil, next) == 1));
    CRUCIBLE_TEST_ASSERT(kTest, depth_of_next == kTop && "the next op opens its nest at the depth of the top");
    CRUCIBLE_TEST_ASSERT(kTest, held_in_next == (RecordsInFrame ? kSlots : 0u)
                                    && "the next op takes its slots at the start of the stack");
    CRUCIBLE_TEST_ASSERT(kTest, stack.held() == 0 && stack.depth() == kTop);
}

// A parent op catches the error of a child op.  The child closes its own
// nest and slots and gives the opaque op at its depth, and the parent keeps
// its frame and its depth.
template <bool RecordsInFrame>
void test_a_parent_catches_the_error_of_a_child(crucible::Vigil& vigil) {
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();
    const crucible::OpRecordStack& stack = vigil.op_record_stack(fg);
    const uint64_t given = stack.given();

    auto parent = [&](crucible::VigilOpNest const& nest, auto) -> int {
        const uint32_t held_by_parent = stack.held();
        CRUCIBLE_TEST_ASSERT(kTest, nest.depth() == kTop && stack.depth() == kChild);
        CRUCIBLE_TEST_ASSERT(kTest, raise_through_record<RecordsInFrame>(vigil) && "the child raises to the parent");
        CRUCIBLE_TEST_ASSERT(kTest, stack.held() == held_by_parent && "the child gives back only its own slots");
        CRUCIBLE_TEST_ASSERT(kTest, stack.depth() == kChild && "the child closes only its own nest");
        CRUCIBLE_TEST_ASSERT(kTest, stack.given() == given + 1 && stack.last_given_depth() == kChild
                                        && "the child gives the opaque op at its depth");
        return 2;
    };
    CRUCIBLE_TEST_ASSERT(kTest, (crucible::vessel::run_recorded_op<int, kSlots, RecordsInFrame>(vigil, parent) == 2));
    CRUCIBLE_TEST_ASSERT(kTest, stack.held() == 0 && stack.depth() == kTop);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

int main() {
    crucible::Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    test_an_error_closes_the_record<true>(vigil);
    test_an_error_closes_the_record<false>(vigil);
    test_a_parent_catches_the_error_of_a_child<true>(vigil);
    test_a_parent_catches_the_error_of_a_child<false>(vigil);
    ::fixy::report(::fixy::Sink::Out, "test_vessel_record_unwind: PASSED\n");
    return 0;
}
