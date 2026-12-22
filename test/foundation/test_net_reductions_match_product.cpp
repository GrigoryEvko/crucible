// The match of the matrix product in fused chains and its net.  The net of one
// output comes from reductions_net.h, and the text of the order is
// combine_fused_chains of foundation/core/Product.h.
//
//   The checks            wiring, dataflow, the vicious circle and the forest for
//                         each net that this test reads
//   The symbolic run      the text does the steps of the net, in port order, one
//                         time each, for one chain and for some chains with a
//                         full and a short last chain
//   The bits              multiply_by_fused_chains gives the bits of the
//                         evaluation of the net, for each count of lanes
//
// Two controls show that the tests can refuse a wrong net.  A net with the
// operands of its first add swapped, and a net of chains of 8 products, pass
// each structural check, and the symbolic run refuses them.  The net of chains
// of 8 also gives different bits.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/algebra/net/Net.h>
#include <foundation/core/Product.h>
#include <foundation/effects/Effect.h>

#include "../fused_product_rig.h"
#include "../product_rig.h"
#include "philox_stream.h"
#include "reductions_net.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using namespace ::crucible::test::reductions_net;

// The order states chains of 16 products.
static_assert(core::fused_chain_length == 16);

template <auto const& Graph>
inline constexpr bool is_forest_net = net::check_wiring(Graph).is_admitted() && net::check_dataflow(Graph).is_admitted()
                                   && net::check_vicious(Graph).is_admitted() && net::check_forest(Graph).is_admitted();

static_assert(is_forest_net<product_net_of<1>> && is_forest_net<product_net_of<5>>);
static_assert(is_forest_net<product_net_of<16>> && is_forest_net<product_net_of<17>>);
static_assert(is_forest_net<product_net_of<40>> && is_forest_net<product_net_of<64>>);

// One product, a short chain, a full chain, one product in a second chain, a
// short third chain, and a tree of four full chains.
static_assert(do_fused_chains_follow<1>() && do_fused_chains_follow<5>());
static_assert(do_fused_chains_follow<16>() && do_fused_chains_follow<17>());
static_assert(do_fused_chains_follow<40>() && do_fused_chains_follow<64>());

// The controls pass each structural check, and the run refuses them.
static_assert(is_forest_net<product_net_of<40, 16, FirstAdd::Swapped>>);
static_assert(!do_fused_chains_follow<40, 16, FirstAdd::Swapped>());
static_assert(is_forest_net<product_net_of<40, 8>>);
static_assert(!do_fused_chains_follow<40, 8>());

using ::crucible::test::FusedLanes;
using ::crucible::test::Layout;
using ::crucible::test::make_matrix;
using ::crucible::test::Matrix;
using ::crucible::test::MatrixFactors;
using ::crucible::test::MatrixShape;

// The fma of the evaluation: the exact one of test/exact_sum.h.
struct ExactFuse {
    template <class T>
    [[nodiscard]] T operator()(T left, T right, T addend) const noexcept {
        return ::crucible::test::exact_fma(left, right, addend);
    }
};

// The outputs of the tests of the bits: the count, and the count of those whose
// net of chains of 8 products gives different bits.
struct NetRecord {
    std::size_t outputs = 0;
    std::size_t differ = 0;
};

// Each output of a drawn product of Depth products has the bits of the net, on
// the row path with each count of lanes and on the scalar path.
template <class T, std::size_t Depth>
void check_bits_of_the_net(std::uint64_t seed, NetRecord& record) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    Matrix<T> left = make_matrix<T>(MatrixShape{2, Depth}, Layout::RowMajor, 0);
    Matrix<T> right = make_matrix<T>(MatrixShape{Depth, 19}, Layout::RowMajor, 0);
    ::crucible::test::fill_matrix(left, stream, 12);
    ::crucible::test::fill_matrix(right, stream, 12);
    Matrix<T> from_net = make_matrix<T>(MatrixShape{2, 19}, Layout::RowMajor, 0);
    ::crucible::test::edit_matrix(from_net, [&](std::size_t row, std::size_t column, T& value) noexcept {
        MatrixFactors<T> const factors{left, right, row, column};
        value = evaluate_product_net<T>(product_net_of<Depth>, factors, ExactFuse{});
        T const short_chains = evaluate_product_net<T>(product_net_of<Depth, 8>, factors, ExactFuse{});
        ++record.outputs;
        if (!has_same_bits(value, short_chains)) ++record.differ;
    });
    for (Layout const layout : ::fixy::FixedArray<Layout, 2>{Layout::RowMajor, Layout::Spread}) {
        for (FusedLanes const lanes : ::crucible::test::kFusedLanes) {
            Matrix<T> out = make_matrix<T>(MatrixShape{2, 19}, layout, 0);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ::crucible::test::multiply_fused_into(out, left.view(), right.view(), lanes).is_ok());
            for (std::size_t row = 0; row < 2; ++row) {
                for (std::size_t column = 0; column < 19; ++column) {
                    CRUCIBLE_TEST_ASSERT(kTest, has_same_bits(out.at(row, column), from_net.at(row, column)));
                }
            }
        }
    }
}

template <class T>
void test_products_have_the_bits_of_the_net(std::uint64_t seed) noexcept {
    NetRecord record{};
    check_bits_of_the_net<T, 1>(seed, record);
    check_bits_of_the_net<T, 5>(seed + 1, record);
    check_bits_of_the_net<T, 16>(seed + 2, record);
    check_bits_of_the_net<T, 17>(seed + 3, record);
    check_bits_of_the_net<T, 40>(seed + 4, record);
    check_bits_of_the_net<T, 64>(seed + 5, record);
    CRUCIBLE_TEST_ASSERT(kTest, record.differ > 0);
    ::fixy::check::pass(kTest,
                        "test_net_reductions_match_product: {} outputs of {} bytes have the bits of the net, and the "
                        "net of chains of 8 products differs at {} outputs\n",
                        record.outputs, sizeof(T), record.differ);
}

}  // namespace

int main() {
    test_products_have_the_bits_of_the_net<float>(0x9D0C000000000021u);
    test_products_have_the_bits_of_the_net<double>(0x9D0C000000000031u);
    return 0;
}
