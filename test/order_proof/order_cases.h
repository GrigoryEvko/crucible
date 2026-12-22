#pragma once

// The cases of the proof of the order: the sizes and the strides of the calls
// of each kernel, and the stated value of each output of a call.
//
// state_case gives the outputs of a case as nodes of an algebra
// (stated_order.h).  Each statement comes from the comment of the header of
// its kernel.  Nothing here reads the code of the library, apart from
// combine_fused_chains, the one text of the order of the fused chains.  Nothing
// names a machine.
//
// A case with is_proved takes part in the proof of the machine code too.  The
// proved cases of a kernel hit each count of the elements that remain after
// the last whole register, the edges of the blocks, and each path of the form.

#include "kernel_call.h"
#include "stated_order.h"

#include <fixy/Core.h>
#include <fixy/Reductions.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test::order {

// The layout of a matrix in its buffer.
enum class Layout : std::uint8_t {
    // The elements of a row are consecutive.
    Rows = 0,
    // The elements of a column are consecutive.
    Columns = 1,
    // Each row starts three elements after the end of the row before it.
    PaddedRows = 2,
    // The elements of a row are two apart, and the rows are apart.
    Spread = 3,
};

inline constexpr ::fixy::FixedArray<Layout, 4> kLayouts{Layout::Rows, Layout::Columns, Layout::PaddedRows,
                                                        Layout::Spread};

// One call of a kernel.
struct Case {
    Kernel kernel = Kernel::Sum;
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::size_t depth = 0;
    Layout first = Layout::Rows;
    Layout second = Layout::Rows;
    Layout output = Layout::Rows;
    // The stride of the outputs of a form of one row of outputs.
    std::size_t step = 1;
    // True when the output is also the run of the middle (SumRuns).
    bool is_in_place = false;
    bool is_proved = false;
};

// The strides of a matrix of the sizes [rows, columns] in a layout.
[[nodiscard]] constexpr Strides strides_of(Layout layout, std::size_t rows, std::size_t columns) noexcept {
    switch (layout) {
        case Layout::Rows:
            return Strides{::fixy::max(columns, std::size_t{1}), 1};
        case Layout::Columns:
            return Strides{1, ::fixy::max(rows, std::size_t{1})};
        case Layout::PaddedRows:
            return Strides{columns + 3, 1};
        case Layout::Spread:
            return Strides{2 * columns + 5, 2};
        default:
            ::fixy::unreachable();
    }
}

// The count of the elements of the buffer of a matrix.
[[nodiscard]] constexpr std::size_t count_elements(Strides strides, std::size_t rows, std::size_t columns) noexcept {
    return rows == 0 || columns == 0 ? 1 : (rows - 1) * strides.row + (columns - 1) * strides.column + 1;
}

// The offsets of the segments of the segment forms.  The case holds the
// number of a list as its rows.  The lists hold empty segments, segments of
// some elements, and segments past a block of 256 elements.
inline constexpr std::size_t kSegmentLists = 3;
[[nodiscard]] ::fixy::View<std::size_t const> segment_offsets(std::size_t list) noexcept;

// True for a kernel of the family that the scalar input enters.
[[nodiscard]] constexpr bool is_element_kernel(Kernel kernel) noexcept {
    return kernel >= Kernel::BackendClampBelowAtZero && kernel <= Kernel::BackendAddScaledInPlace;
}
[[nodiscard]] constexpr bool is_product_kernel(Kernel kernel) noexcept {
    return kernel == Kernel::Product || kernel == Kernel::BackendMultiply || kernel == Kernel::BackendMultiplyAddBias
        || kernel == Kernel::ChainedProduct;
}
[[nodiscard]] constexpr bool is_strided_run_kernel(Kernel kernel) noexcept {
    return kernel == Kernel::SumStridedRuns || kernel == Kernel::BackendSumLeading;
}
[[nodiscard]] constexpr bool is_segment_kernel(Kernel kernel) noexcept {
    return kernel == Kernel::SumSegments || kernel == Kernel::ReduceSegments;
}
[[nodiscard]] constexpr bool is_grain_kernel(Kernel kernel) noexcept {
    return kernel == Kernel::SumGrains || kernel == Kernel::DotGrains;
}
[[nodiscard]] constexpr bool is_scan_kernel(Kernel kernel) noexcept {
    return kernel >= Kernel::ScanInclusiveSums && kernel <= Kernel::ScanExclusiveGrains;
}
// True for a form whose combine comes from the caller, so a NaN keeps the bits
// that the combine gives.
[[nodiscard]] constexpr bool is_caller_combine(Kernel kernel) noexcept {
    return kernel == Kernel::Reduce || kernel == Kernel::ReduceSegments || kernel == Kernel::ScanInclusive
        || kernel == Kernel::ScanExclusive;
}

// Sets the sizes and the strides of the call of a case.
template <class T>
void shape_call(Case const& test, KernelCall<T>& call) noexcept {
    call.rows = is_segment_kernel(test.kernel) ? segment_offsets(test.rows).size() - 1 : test.rows;
    call.columns = test.columns;
    call.depth = test.depth;
    call.first_strides = strides_of(test.first, test.rows, is_product_kernel(test.kernel) ? test.depth : test.columns);
    call.second_strides =
        strides_of(test.second, is_product_kernel(test.kernel) ? test.depth : test.rows, test.columns);
    // The third input is one row, which each row of the output reads.
    call.third_strides = Strides{0, 1};
    call.output_strides = strides_of(test.output, test.rows, test.columns);
    if (is_strided_run_kernel(test.kernel)) call.output_strides = Strides{0, test.step};
}

// The count of the elements of a buffer of a case, or zero for a buffer that
// the kernel does not read.  call holds the shape of the case.
template <class T>
[[nodiscard]] std::size_t count_buffer(Case const& test, KernelCall<T> const& call, BufferKind buffer) noexcept {
    Kernel const kernel = test.kernel;
    std::size_t const grains = (test.columns + kGrain - 1) / kGrain;
    bool const is_matrix = is_product_kernel(kernel) || is_element_kernel(kernel);
    switch (buffer) {
        case BufferKind::First:
            if (is_product_kernel(kernel)) return count_elements(call.first_strides, test.rows, test.depth);
            if (is_element_kernel(kernel) || is_strided_run_kernel(kernel) || kernel == Kernel::BackendSumAll) {
                return count_elements(call.first_strides, test.rows, test.columns);
            }
            // The buffer goes past the last segment, and no segment reads its end.
            if (is_segment_kernel(kernel))
                return *segment_offsets(test.rows).get(call.rows).expect("a last offset") + 3;
            return kernel == Kernel::SumRuns || kernel == Kernel::ScanExclusiveInPlace ? 0 : test.columns;
        case BufferKind::Second:
            if (is_product_kernel(kernel)) return count_elements(call.second_strides, test.depth, test.columns);
            if (is_element_kernel(kernel)) return count_elements(call.second_strides, test.rows, test.columns);
            if (kernel == Kernel::ScanInclusiveGrains || kernel == Kernel::ScanExclusiveGrains) return grains;
            return kernel == Kernel::Dot || kernel == Kernel::DotGrains ? test.columns : 0;
        case BufferKind::Third:
            return kernel == Kernel::BackendMultiplyAddBias || kernel == Kernel::BackendScaleProductOfDifference
                     ? test.columns
                     : 0;
        case BufferKind::Scalar:
            return is_element_kernel(kernel) || kernel == Kernel::ReduceSegments || kernel == Kernel::ScanExclusive ? 1
                                                                                                                    : 0;
        case BufferKind::Output:
            if (is_matrix) return count_elements(call.output_strides, test.rows, test.columns);
            if (is_strided_run_kernel(kernel)) return (test.columns - 1) * test.step + 1;
            if (is_segment_kernel(kernel)) return call.rows;
            if (is_grain_kernel(kernel)) return grains;
            return is_scan_kernel(kernel) || kernel == Kernel::SumRuns ? test.columns : 1;
        case BufferKind::Run:
            return kernel == Kernel::SumRuns ? test.columns : 0;
        default:
            ::fixy::unreachable();
    }
}

// The run that is also the output of a case of SumRuns, or the count of the
// runs when the output is apart.
[[nodiscard]] constexpr std::size_t output_run_of_case(Case const& test) noexcept {
    return test.is_in_place ? test.rows / 2 : test.rows;
}

// The output of an element: its stated node, and the path that the element
// took of the paths that the statement knows.
template <class Algebra>
struct StatedOutput {
    std::size_t element = 0;
    typename Algebra::Node node{};
    std::uint8_t path = 0;
    std::uint8_t paths = 1;
};

// Gives each stated output of a case to the sink, which takes a StatedOutput.
// An element of the output buffer with no statement keeps its value.
template <class T, class Algebra, class Sink>
class CaseStatement {
public:
    // The objects of the statement, which outlive it.
    Case const& test_;
    KernelCall<T> const& call_;
    Algebra& algebra_;
    Sink& sink_;

private:
    using Node = typename Algebra::Node;

    [[nodiscard]] Node leaf(BufferKind buffer, std::size_t element, std::size_t run = 0) noexcept {
        return algebra_.leaf(Place{buffer, ::fixy::narrow<std::uint32_t>(run).expect("a run fits 32 bits"),
                                   ::fixy::narrow<std::uint32_t>(element).expect("an element fits 32 bits")});
    }
    [[nodiscard]] auto leaves_of(BufferKind buffer) noexcept {
        return [this, buffer](std::size_t element) noexcept { return leaf(buffer, element); };
    }

    void give(std::size_t element, Node node) noexcept { sink_(StatedOutput<Algebra>{element, node, 0, 1}); }
    // The output of an arithmetic form takes the canonical NaN for a NaN.
    void give_canonical(std::size_t element, Node node) noexcept {
        std::uint8_t const path = algebra_.is_nan(node) ? 1 : 0;
        sink_(StatedOutput<Algebra>{element, state_canonical(algebra_, node), path, 2});
    }
    void give_sum(std::size_t element, Node node) noexcept {
        is_caller_combine(test_.kernel) ? give(element, node) : give_canonical(element, node);
    }

    // One tree over the whole run.  An empty run gives +0, and the form with a
    // combine of the caller has no case of an empty run.
    template <class Leaf>
    void state_one_tree(Leaf const& leaf_of, std::size_t count) noexcept {
        count == 0 ? give(0, algebra_.zero()) : give_sum(0, state_tree(algebra_, leaf_of, 0, count));
    }

    void state_segments() noexcept {
        ::fixy::View<std::size_t const> const offsets = segment_offsets(test_.rows);
        for (std::size_t segment = 0; segment + 1 < offsets.size(); ++segment) {
            std::size_t const first = *offsets.get(segment).expect("a segment has its start");
            std::size_t const count = *offsets.get(segment + 1).expect("a segment has its end") - first;
            if (count == 0) {
                give(segment, test_.kernel == Kernel::SumSegments ? algebra_.zero() : leaf(BufferKind::Scalar, 0));
            } else {
                give_sum(segment, state_tree(algebra_, leaves_of(BufferKind::First), first, count));
            }
        }
    }

    template <class Leaf>
    void state_grains(Leaf const& leaf_of) noexcept {
        for (std::size_t first = 0; first < test_.columns; first += kGrain) {
            give_sum(first / kGrain, state_tree(algebra_, leaf_of, first, ::fixy::min(kGrain, test_.columns - first)));
        }
    }

    void state_runs() noexcept {
        std::size_t const output_run = output_run_of_case(test_);
        for (std::size_t element = 0; element < test_.columns; ++element) {
            if (test_.rows == 0) {
                give(element, algebra_.zero());
                continue;
            }
            auto const leaf_of = [this, output_run, element](std::size_t run) noexcept {
                return run == output_run ? leaf(BufferKind::Output, element) : leaf(BufferKind::Run, element, run);
            };
            give_sum(element, state_tree(algebra_, leaf_of, 0, test_.rows));
        }
    }

    // The scans.  The grain forms start each grain from its carry, and the
    // carry of grain 0 is not read.
    void state_scan(bool is_inclusive) noexcept {
        bool const is_in_grains =
            test_.kernel == Kernel::ScanInclusiveGrains || test_.kernel == Kernel::ScanExclusiveGrains;
        bool const is_in_place = test_.kernel == Kernel::ScanExclusiveInPlace;
        auto const leaf_of = leaves_of(is_in_place ? BufferKind::Output : BufferKind::First);
        for (std::size_t position = 0; position < test_.columns; ++position) {
            std::size_t const grain = is_in_grains ? position / kGrain : 0;
            std::size_t const first = grain * kGrain;
            ::fixy::Option<Node> const carry =
                grain == 0 ? ::fixy::Option<Node>{::fixy::none} : ::fixy::some(leaf(BufferKind::Second, grain));
            ::fixy::Option<Node> prefix = state_prefix(algebra_, leaf_of, first, position - first, carry);
            bool const has_prefix = prefix.is_some();
            Node const element = leaf_of(position);
            Node const before = std::move(prefix).value_or(element);
            if (is_inclusive) {
                give_sum(position, has_prefix ? algebra_.add(before, element) : element);
            } else if (has_prefix) {
                give_sum(position, before);
            } else {
                give(position, test_.kernel == Kernel::ScanExclusive ? leaf(BufferKind::Scalar, 0) : algebra_.zero());
            }
        }
    }

    // The factors of one output as nodes, for combine_fused_chains.
    struct OutputFactors {
        CaseStatement& statement;
        std::size_t row = 0;
        std::size_t column = 0;

        [[nodiscard]] Node left(std::size_t inner) const noexcept { return statement.left_factor(row, inner); }
        [[nodiscard]] Node right(std::size_t inner) const noexcept { return statement.right_factor(inner, column); }
    };

    // One output of a matrix product: the tree of the rounded products, or the
    // tree of the fused chains.  A depth of zero gives +0.
    [[nodiscard]] Node state_product_sum(std::size_t row, std::size_t column) noexcept {
        if (test_.depth == 0) return algebra_.zero();
        if (test_.kernel == Kernel::ChainedProduct) {
            return ::fixy::combine_fused_chains<Node>(OutputFactors{*this, row, column}, test_.depth, algebra_);
        }
        return state_tree(
            algebra_,
            [this, row, column](std::size_t inner) noexcept {
                return algebra_.multiply(left_factor(row, inner), right_factor(inner, column));
            },
            0, test_.depth);
    }
    [[nodiscard]] Node left_factor(std::size_t row, std::size_t inner) noexcept {
        return leaf(BufferKind::First, row * call_.first_strides.row + inner * call_.first_strides.column);
    }
    [[nodiscard]] Node right_factor(std::size_t inner, std::size_t column) noexcept {
        return leaf(BufferKind::Second, inner * call_.second_strides.row + column * call_.second_strides.column);
    }

    void state_product() noexcept {
        for (std::size_t row = 0; row < test_.rows; ++row) {
            for (std::size_t column = 0; column < test_.columns; ++column) {
                std::size_t const element = row * call_.output_strides.row + column * call_.output_strides.column;
                Node const sum = state_product_sum(row, column);
                if (test_.kernel == Kernel::BackendMultiplyAddBias) {
                    // The output takes its canonical NaN before the bias.
                    give_canonical(element,
                                   algebra_.add(state_canonical(algebra_, sum), leaf(BufferKind::Third, column)));
                } else if (test_.depth == 0) {
                    give(element, sum);
                } else {
                    give_canonical(element, sum);
                }
            }
        }
    }

    void state_strided_runs() noexcept {
        for (std::size_t column = 0; column < test_.columns; ++column) {
            auto const leaf_of = [this, column](std::size_t row) noexcept {
                return leaf(BufferKind::First, row * call_.first_strides.row + column * call_.first_strides.column);
            };
            if (test_.rows == 0) {
                give(column * test_.step, algebra_.zero());
            } else {
                give_canonical(column * test_.step, state_tree(algebra_, leaf_of, 0, test_.rows));
            }
        }
    }

    // The value of one element of an element kernel.  A select keeps the bits
    // of its value, and its path is the relation of its compare.
    void state_element(std::size_t row, std::size_t column) noexcept {
        std::size_t const element = row * call_.output_strides.row + column * call_.output_strides.column;
        Node const first = leaf(BufferKind::First, row * call_.first_strides.row + column * call_.first_strides.column);
        auto const second = [this, row, column]() noexcept {
            return leaf(BufferKind::Second, row * call_.second_strides.row + column * call_.second_strides.column);
        };
        auto const scalar = [this]() noexcept { return leaf(BufferKind::Scalar, 0); };
        auto const select = [this, element](Relation relation, bool is_zero, Node kept) noexcept {
            sink_(StatedOutput<Algebra>{element, is_zero ? algebra_.zero() : kept, static_cast<std::uint8_t>(relation),
                                        4});
        };
        if (test_.kernel == Kernel::BackendClampBelowAtZero) {
            Relation const relation = algebra_.compare(first, algebra_.zero());
            select(relation, relation == Relation::Less, first);
        } else if (test_.kernel == Kernel::BackendZeroAtOrBelowThreshold) {
            Relation const relation = algebra_.compare(second(), scalar());
            select(relation, relation == Relation::Less || relation == Relation::Equal, first);
        } else if (test_.kernel == Kernel::BackendSquareDifference) {
            Node const difference = algebra_.subtract(first, second());
            give_canonical(element, algebra_.multiply(difference, difference));
        } else if (test_.kernel == Kernel::BackendDivideInPlace) {
            give_canonical(element, algebra_.divide(leaf(BufferKind::Output, element), scalar()));
        } else if (test_.kernel == Kernel::BackendScaleProductOfDifference) {
            Node const difference = algebra_.subtract(first, second());
            give_canonical(element,
                           algebra_.multiply(algebra_.multiply(scalar(), difference), leaf(BufferKind::Third, column)));
        } else if (test_.kernel == Kernel::BackendFill) {
            give(element, scalar());
        } else {
            give_canonical(element, algebra_.fuse(scalar(), first, leaf(BufferKind::Output, element)));
        }
    }

public:
    void state() noexcept {
        Kernel const kernel = test_.kernel;
        auto const products = [this](std::size_t element) noexcept {
            return algebra_.multiply(leaf(BufferKind::First, element), leaf(BufferKind::Second, element));
        };
        if (kernel <= Kernel::Reduce) {
            state_one_tree(leaves_of(BufferKind::First), test_.columns);
        } else if (kernel == Kernel::BackendSumAll) {
            state_one_tree(leaves_of(BufferKind::First), test_.rows * test_.columns);
        } else if (kernel == Kernel::Dot) {
            state_one_tree(products, test_.columns);
        } else if (kernel == Kernel::SumRuns) {
            state_runs();
        } else if (is_segment_kernel(kernel)) {
            state_segments();
        } else if (kernel == Kernel::SumGrains) {
            state_grains(leaves_of(BufferKind::First));
        } else if (kernel == Kernel::DotGrains) {
            state_grains(products);
        } else if (is_scan_kernel(kernel)) {
            state_scan(kernel == Kernel::ScanInclusiveSums || kernel == Kernel::ScanInclusive
                       || kernel == Kernel::ScanInclusiveGrains);
        } else if (is_product_kernel(kernel)) {
            state_product();
        } else if (is_strided_run_kernel(kernel)) {
            state_strided_runs();
        } else {
            for (std::size_t row = 0; row < test_.rows; ++row) {
                for (std::size_t column = 0; column < test_.columns; ++column)
                    state_element(row, column);
            }
        }
    }
};

// Gives each stated output of the case to sink(output).  Complexity: linear in
// the leaves of the outputs.
template <class T, class Algebra, class Sink>
void state_case(Case const& test, KernelCall<T> const& call, Algebra& algebra, Sink&& sink) noexcept {
    CaseStatement<T, Algebra, Sink>{test, call, algebra, sink}.state();
}

// Gives each case of the kernel to visit(test).
template <class Visit>
void for_each_case(Kernel kernel, Visit const& visit) noexcept;

namespace detail {

// The counts of the elements of the forms of one run: each count to kDense,
// and then the neighbors of the powers of two.
inline constexpr std::size_t kDense = 70;
inline constexpr ::fixy::FixedArray<std::size_t, 14> kSparseCounts{96,  100, 127, 128, 129, 200,  255,
                                                                   256, 257, 511, 512, 513, 1023, 1025};
// The proved counts: each rest of a register of up to sixteen lanes shows in
// one of them, and so does each edge of a block of vectors.
inline constexpr ::fixy::FixedArray<std::size_t, 15> kProvedCounts{0,  1,  2,  3,  5,  7,   8,  13,
                                                                   16, 21, 33, 64, 97, 129, 257};

[[nodiscard]] constexpr bool is_proved_count(std::size_t count) noexcept {
    for (std::size_t const proved : kProvedCounts) {
        if (proved == count) return true;
    }
    return false;
}

template <class Visit>
void visit_run_cases(Kernel kernel, Visit const& visit) noexcept {
    auto const give = [kernel, &visit](std::size_t count) noexcept {
        if (count == 0 && kernel == Kernel::Reduce) return;
        visit(Case{.kernel = kernel, .rows = 1, .columns = count, .is_proved = is_proved_count(count)});
    };
    for (std::size_t count = 0; count <= kDense; ++count)
        give(count);
    // A scan states a sum for each prefix, so its long runs stop at 257.
    for (std::size_t const count : kSparseCounts) {
        if (!is_scan_kernel(kernel) || count <= 257) give(count);
    }
}

template <class Visit>
void visit_runs_cases(Visit const& visit) noexcept {
    constexpr ::fixy::FixedArray<std::size_t, 13> run_counts{0, 1, 2, 3, 4, 5, 7, 8, 9, 13, 16, 17, kMaxRuns};
    constexpr ::fixy::FixedArray<std::size_t, 8> element_counts{1, 3, 4, 7, 8, 16, 19, 37};
    for (std::size_t const rows : run_counts) {
        for (std::size_t const columns : element_counts) {
            bool const is_proved = (rows == 0 && columns == 3) || (rows == 3 && columns != 8)
                                || (rows == 9 && columns == 19) || (rows == kMaxRuns && columns == 7);
            visit(Case{.kernel = Kernel::SumRuns, .rows = rows, .columns = columns, .is_proved = is_proved});
            if (rows != 0 && rows <= 9) {
                visit(Case{.kernel = Kernel::SumRuns,
                           .rows = rows,
                           .columns = columns,
                           .is_in_place = true,
                           .is_proved = rows == 5 && columns >= 16});
            }
        }
    }
}

template <class Visit>
void visit_product_cases(Kernel kernel, Visit const& visit) noexcept {
    auto const give = [kernel, &visit](std::size_t rows, std::size_t columns, std::size_t depth, Layout first,
                                       Layout second, Layout output, bool is_proved) noexcept {
        visit(Case{.kernel = kernel,
                   .rows = rows,
                   .columns = columns,
                   .depth = depth,
                   .first = first,
                   .second = second,
                   .output = output,
                   .is_proved = is_proved});
    };
    // The row path, with each count of the outputs that remain.
    constexpr ::fixy::FixedArray<std::size_t, 8> depths{0, 1, 2, 3, 4, 5, 8, 11};
    for (std::size_t columns = 1; columns <= 33; ++columns) {
        for (std::size_t const depth : depths) {
            bool const is_proved =
                (depth == 3 && (columns == 1 || columns == 7 || columns == 13 || columns == 16 || columns == 21))
                || (depth == 0 && columns == 5) || (depth == 1 && columns == 9) || (depth == 11 && columns == 6);
            give(2, columns, depth, Layout::Rows, Layout::Rows, Layout::Rows, is_proved);
        }
    }
    // The dot path, the scalar path, and the row path with other strides.
    constexpr ::fixy::FixedArray<std::size_t, 6> long_depths{2, 3, 7, 16, 21, 40};
    for (std::size_t const depth : long_depths) {
        give(3, 5, depth, Layout::Rows, Layout::Columns, Layout::Rows, depth == 21 || depth == 40);
        give(3, 5, depth, Layout::PaddedRows, Layout::Columns, Layout::Spread, depth == 7);
        give(3, 5, depth, Layout::Columns, Layout::Spread, Layout::Rows, depth == 3);
        give(3, 5, depth, Layout::Spread, Layout::Columns, Layout::Columns, depth == 16);
        give(3, 19, depth, Layout::Columns, Layout::PaddedRows, Layout::PaddedRows, depth == 2);
        give(2, 6, depth, Layout::Spread, Layout::Rows, Layout::Spread, depth == 7);
    }
    if (kernel != Kernel::ChainedProduct) return;
    // The edges of the chains and of the tree of the chains, on the row path and
    // on the scalar path.  The long depths run on the processor only, with the
    // columns that a buffer of the rig holds.
    constexpr ::fixy::FixedArray<std::size_t, 8> edge_depths{15, 17, 31, 32, 33, 64, 256, 257};
    for (std::size_t const depth : edge_depths) {
        std::size_t const columns = depth <= 64 ? 11 : 7;
        give(1, columns, depth, Layout::Rows, Layout::Rows, Layout::Rows, depth == 17 || depth == 32 || depth == 33);
        give(1, 2, depth, Layout::Rows, Layout::Columns, Layout::Rows, depth == 17 || depth == 64);
    }
}

template <class Visit>
void visit_strided_run_cases(Kernel kernel, Visit const& visit) noexcept {
    constexpr ::fixy::FixedArray<std::size_t, 8> run_counts{0, 1, 2, 3, 6, 9, 16, 20};
    constexpr ::fixy::FixedArray<std::size_t, 5> element_counts{1, 3, 8, 16, 21};
    for (std::size_t const rows : run_counts) {
        for (std::size_t const columns : element_counts) {
            for (Layout const layout : kLayouts) {
                for (std::size_t step = 1; step <= 2; ++step) {
                    bool const is_proved = columns == (step == 1 ? 21u : 3u) && (rows == 3 || rows == 20 || rows == 0)
                                        && (rows != 0 || layout == Layout::Rows);
                    visit(Case{.kernel = kernel,
                               .rows = rows,
                               .columns = columns,
                               .first = layout,
                               .step = step,
                               .is_proved = is_proved});
                }
            }
        }
    }
}

template <class Visit>
void visit_element_cases(Kernel kernel, Visit const& visit) noexcept {
    for (std::size_t columns = 1; columns <= 37; ++columns) {
        for (Layout const layout : kLayouts) {
            for (Layout const other : kLayouts) {
                if (other != Layout::Rows && other != Layout::Spread) continue;
                bool const is_plain = layout == Layout::Rows && other == Layout::Rows;
                bool const is_proved =
                    is_plain ? columns == 1 || columns == 7 || columns == 13 || columns == 21 || columns == 32
                             : columns == 5 || (columns == 17 && other == Layout::Spread);
                visit(Case{.kernel = kernel,
                           .rows = 3,
                           .columns = columns,
                           .first = layout,
                           .second = other,
                           .output = layout,
                           .is_proved = is_proved});
            }
        }
    }
}

}  // namespace detail

template <class Visit>
void for_each_case(Kernel kernel, Visit const& visit) noexcept {
    if (is_segment_kernel(kernel)) {
        for (std::size_t list = 0; list < kSegmentLists; ++list) {
            visit(Case{.kernel = kernel, .rows = list, .columns = 0, .is_proved = true});
        }
    } else if (kernel == Kernel::SumRuns) {
        detail::visit_runs_cases(visit);
    } else if (is_product_kernel(kernel)) {
        detail::visit_product_cases(kernel, visit);
    } else if (is_strided_run_kernel(kernel)) {
        detail::visit_strided_run_cases(kernel, visit);
    } else if (is_element_kernel(kernel)) {
        detail::visit_element_cases(kernel, visit);
    } else if (kernel == Kernel::BackendSumAll) {
        constexpr ::fixy::FixedArray<std::size_t, 5> element_counts{1, 7, 16, 33, 100};
        for (std::size_t rows = 1; rows <= 3; ++rows) {
            for (std::size_t const columns : element_counts) {
                visit(Case{.kernel = kernel, .rows = rows, .columns = columns, .is_proved = true});
            }
        }
    } else {
        detail::visit_run_cases(kernel, visit);
    }
}

}  // namespace crucible::test::order
