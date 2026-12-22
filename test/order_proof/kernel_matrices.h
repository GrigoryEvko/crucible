#pragma once

// The strided views of the matrices of a call, for the units of the products
// and of the backend.

#include "kernel_call.h"

#include <fixy/Core.h>

#include <cstddef>
#include <utility>

namespace crucible::test::order {

// The matrix of the sizes [rows, columns] over the elements of an input.
template <class T>
[[nodiscard]] ::fixy::StridedView<T const, 2> matrix_of(::fixy::View<T const> elements, std::size_t rows,
                                                        std::size_t columns, Strides strides) noexcept {
    ::fixy::FixedArray<std::size_t, 2> const sizes{rows, columns};
    ::fixy::FixedArray<std::size_t, 2> const steps{strides.row, strides.column};
    return ::fixy::mint_strided_view(elements, sizes.view(), steps.view(), 0).expect("the matrix fits its buffer");
}

// The matrix of the sizes of the output over the run of a frame.
template <class T, class Run>
[[nodiscard]] auto output_matrix_of(KernelCall<T> const& call, Run run) noexcept {
    ::fixy::FixedArray<std::size_t, 2> const sizes{call.rows, call.columns};
    ::fixy::FixedArray<std::size_t, 2> const steps{call.output_strides.row, call.output_strides.column};
    return ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), steps.view(), 0)
        .expect("the output fits its buffer");
}

// The run of columns outputs, one column stride apart, over the run of a frame.
template <class T, class Run>
[[nodiscard]] auto output_run_of(KernelCall<T> const& call, Run run) noexcept {
    ::fixy::FixedArray<std::size_t, 1> const sizes{call.columns};
    ::fixy::FixedArray<std::size_t, 1> const steps{call.output_strides.column};
    return ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), steps.view(), 0)
        .expect("the output fits its buffer");
}

}  // namespace crucible::test::order
