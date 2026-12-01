// The compile-time checks of foundation/core/Scan.h.

#include <foundation/core/Scan.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::core {

namespace detail::scan_checks {

// A combine that is neither associative nor commutative.
struct Mix {
    [[nodiscard]] constexpr std::uint64_t operator()(std::uint64_t const& left,
                                                     std::uint64_t const& right) const noexcept {
        return rotl(left, 7) * 0x9E3779B97F4A7C15u + (right ^ 0xD1B54A32D192ED03u);
    }
};

inline constexpr std::uint64_t empty_value = 0xE3E3E3E3u;

// The depths of the error bound.
static_assert(count_exclusive_scan_depth(0) == 0 && count_exclusive_scan_depth(1) == 0
              && count_exclusive_scan_depth(2) == 1);
static_assert(count_exclusive_scan_depth(3) == 2 && count_exclusive_scan_depth(4) == 2
              && count_exclusive_scan_depth(7) == 4);
static_assert(count_inclusive_scan_depth(0) == 0 && count_inclusive_scan_depth(1) == 1
              && count_inclusive_scan_depth(3) == 3);
static_assert(count_inclusive_scan_depth(7) == 5 && count_inclusive_scan_depth(8) == 4);

template <std::size_t N>
[[nodiscard]] consteval FixedArray<std::uint64_t, N> leaves_of() noexcept {
    return build_fixed_array<std::uint64_t, N>([](auto run) noexcept {
        std::uint64_t next = 1;
        for (std::uint64_t& leaf : run) {
            leaf = next++;
        }
    });
}

// Runs write on the ViewMut of the count first elements of a run of N words,
// through the build door of an array and a split of its ViewMut.  Gives the
// bool of write and the array.
template <std::size_t N, class Write>
[[nodiscard]] consteval auto write_first(std::size_t count, Write write) noexcept {
    return build_fixed_array<std::uint64_t, N>([count, &write](auto whole) noexcept {
        auto [part, rest] = split_at(std::move(whole), count).expect("the part fits the array");
        static_cast<void>(rest.size());
        return write(std::move(part));
    });
}

// Writes the plan of kind into the count first steps of a run of StepCount
// steps and into a run of N outputs, through the build door of each array.
// Gives the bool of the write with the outputs, and the steps.
template <std::size_t StepCount, std::size_t N>
[[nodiscard]] consteval auto write_plan(ScanKind kind, std::size_t count) noexcept {
    return build_fixed_array<TreeStep, StepCount>([kind, count](auto step_out) noexcept {
        auto [part, rest] = split_at(std::move(step_out), count).expect("the steps fit");
        static_cast<void>(rest.size());
        return build_fixed_array<PlanNode, N>([kind, &part](auto output_out) noexcept {
            return write_scan_plan(kind, std::move(part), std::move(output_out)).is_ok();
        });
    });
}

// The outputs of a plan as a run of N words, with the count first slots of a
// scratch run of ScratchCount words, through the build door of each array.
// Gives the bool of the evaluation and the outputs.
template <std::size_t N, std::size_t ScratchCount>
[[nodiscard]] consteval auto evaluate_plan(View<TreeStep const> steps, View<PlanNode const> outputs,
                                           View<std::uint64_t const> leaves, std::size_t count) noexcept {
    return build_fixed_array<std::uint64_t, N>([steps, outputs, leaves, count](auto out_part) noexcept {
        auto const [is_evaluated, scratch] = build_fixed_array<std::uint64_t, ScratchCount>(
            [steps, outputs, leaves, count, &out_part](auto scratch_out) noexcept {
                auto [part, rest] = split_at(std::move(scratch_out), count).expect("the scratch fits");
                static_cast<void>(rest.size());
                return evaluate_scan_plan(steps, outputs, leaves, std::move(part), std::move(out_part), empty_value,
                                          Mix{})
                    .is_ok();
            });
        return is_evaluated;
    });
}

// The plan of an exclusive scan of four: out[0] is empty, out[1] is x0, out[2]
// is the pair (x0, x1), and out[3] is that pair with x2.
[[nodiscard]] consteval bool exclusive_plan_of_four_is_stated() noexcept {
    auto const [planned, steps] = write_plan<2, 4>(ScanKind::Exclusive, 2);
    auto const& [is_written, outputs] = planned;
    return is_written && steps.at(index<0>()) == TreeStep{PlanNode{0}, PlanNode{1}}
        && steps.at(index<1>()) == TreeStep{PlanNode{4}, PlanNode{2}} && outputs.at(index<0>()) == empty_plan_node
        && outputs.at(index<1>()) == PlanNode{0} && outputs.at(index<2>()) == PlanNode{4}
        && outputs.at(index<3>()) == PlanNode{5};
}
static_assert(count_scan_plan_steps(4, ScanKind::Exclusive).value_or(0) == 2);
static_assert(exclusive_plan_of_four_is_stated());

// The plan of an inclusive scan of four: x0, (x0, x1), ((x0, x1), x2), and
// that with x3.
[[nodiscard]] consteval bool inclusive_plan_of_four_is_stated() noexcept {
    auto const [planned, steps] = write_plan<3, 4>(ScanKind::Inclusive, 3);
    auto const& [is_written, outputs] = planned;
    return is_written && steps.at(index<0>()) == TreeStep{PlanNode{0}, PlanNode{1}}
        && steps.at(index<1>()) == TreeStep{PlanNode{4}, PlanNode{2}}
        && steps.at(index<2>()) == TreeStep{PlanNode{5}, PlanNode{3}} && outputs.at(index<0>()) == PlanNode{0}
        && outputs.at(index<1>()) == PlanNode{4} && outputs.at(index<2>()) == PlanNode{5}
        && outputs.at(index<3>()) == PlanNode{6};
}
static_assert(count_scan_plan_steps(4, ScanKind::Inclusive).value_or(0) == 3);
static_assert(inclusive_plan_of_four_is_stated());

// The plan of a scan of N leaves gives the outputs of the scan for the
// combine Mix.  Each step feeds a later step or an output, and no two steps
// are the same.
template <std::size_t N, ScanKind Kind>
[[nodiscard]] consteval bool plan_agrees_with_scan() noexcept {
    constexpr std::size_t step_count = count_scan_plan_steps(N, Kind).value_or(0);
    auto const leaves = leaves_of<N>();
    auto const [planned, step_storage] = write_plan<step_count + 1, N>(Kind, step_count);
    auto const& [is_written, outputs] = planned;
    if (!is_written) return false;
    View<TreeStep const> const steps =
        View<TreeStep const>{step_storage.view()}.window(0, step_count).expect("the steps fit");
    View<PlanNode const> const output_view{outputs.view()};
    View<std::uint64_t const> const leaf_view{leaves.view()};
    auto const [is_evaluated, from_plan] = evaluate_plan<N, step_count + 1>(steps, output_view, leaf_view, step_count);
    if (!is_evaluated) return false;
    auto const [is_scanned, from_scan] = write_first<N>(N, [&](auto out) noexcept {
        if constexpr (Kind == ScanKind::Inclusive) {
            return scan_inclusive(leaf_view, std::move(out), Mix{}).is_ok();
        } else {
            return scan_exclusive(leaf_view, std::move(out), empty_value, Mix{}).is_ok();
        }
    });
    if (!is_scanned || !equal(from_plan.view(), from_scan.view())) return false;
    // Each step has a reader: a later step or an output.
    FixedArray<bool, N + step_count> const is_read =
        build_fixed_array<bool, N + step_count>([steps, output_view](auto run) noexcept {
            for (TreeStep const step : steps) {
                auto left = run.get_mut(static_cast<std::size_t>(step.left)).expect("an operand is a node of the plan");
                *left = true;
                auto right =
                    run.get_mut(static_cast<std::size_t>(step.right)).expect("an operand is a node of the plan");
                *right = true;
            }
            for (PlanNode const output : output_view) {
                if (output != empty_plan_node) {
                    auto mark = run.get_mut(static_cast<std::size_t>(output)).expect("an output is a node of the plan");
                    *mark = true;
                }
            }
        });
    View<bool const> const read_marks = is_read.view();
    for (std::size_t index = N; index < N + step_count; ++index) {
        if (!*read_marks.get(index).expect("the node is inside the plan")) return false;
    }
    // No step repeats another.  The check is quadratic, so it runs on the
    // smaller plans.
    if constexpr (N <= 20) {
        for (std::size_t index = 0; index < step_count; ++index) {
            for (std::size_t later = index + 1; later < step_count; ++later) {
                if (*steps.get(later).expect("the step is inside the plan")
                    == *steps.get(index).expect("the step is inside the plan")) {
                    return false;
                }
            }
        }
    }
    return true;
}

template <std::size_t... N>
[[nodiscard]] consteval bool plans_agree(std::index_sequence<N...> /*counts*/) noexcept {
    return ((plan_agrees_with_scan<N + 1, ScanKind::Inclusive>() && plan_agrees_with_scan<N + 1, ScanKind::Exclusive>())
            && ...);
}

// The runtime test of the scans proves the plans of larger counts, so the
// check of each count here stops at 20.
static_assert(plans_agree(std::make_index_sequence<20>{}));
static_assert(plan_agrees_with_scan<63, ScanKind::Inclusive>() && plan_agrees_with_scan<64, ScanKind::Exclusive>());
static_assert(plan_agrees_with_scan<65, ScanKind::Inclusive>() && plan_agrees_with_scan<65, ScanKind::Exclusive>());

// out[k] depends only on the elements before it: the scan of six gives the
// first five outputs of the scan of five.
[[nodiscard]] consteval bool scan_is_stable_under_append() noexcept {
    auto const leaves = leaves_of<6>();
    View<std::uint64_t const> const all{leaves.view()};
    auto const [is_longer_scanned, longer] = write_first<6>(
        6, [&](auto out) noexcept { return scan_exclusive(all, std::move(out), empty_value, Mix{}).is_ok(); });
    auto const [is_shorter_scanned, shorter] = write_first<5>(5, [&](auto out) noexcept {
        return scan_exclusive(all.window(0, 5).expect("five leaves fit"), std::move(out), empty_value, Mix{}).is_ok();
    });
    return is_longer_scanned && is_shorter_scanned
        && equal(View<std::uint64_t const>{longer.view()}.window(0, 5).expect("five outputs fit"), shorter.view());
}
static_assert(scan_is_stable_under_append());

// A scan into a View of another count writes nothing.
[[nodiscard]] consteval bool mismatched_scan_is_refused() noexcept {
    auto const leaves = leaves_of<4>();
    auto const [is_refused, out] = write_first<3>(3, [&](auto part) noexcept {
        return scan_inclusive(View<std::uint64_t const>{leaves.view()}, std::move(part), Mix{}).is_err();
    });
    return is_refused;
}
static_assert(mismatched_scan_is_refused());

// A scan of an input one element before its output in one run gives
// PartialOverlap and writes nothing.  A constant evaluation compares each
// address of the two runs, which no run-time check reaches.
[[nodiscard]] consteval bool shifted_scan_is_refused() noexcept {
    auto const [is_refused, words] = build_fixed_array<std::uint64_t, 6>([](auto whole) noexcept {
        View<std::uint64_t const> const in =
            View<std::uint64_t const>{whole.view()}.window(0, 5).expect("the input fits the run");
        auto [head, out] = split_at(std::move(whole), 1).expect("the cut fits the run");
        static_cast<void>(head.size());
        return scan_inclusive(in, std::move(out), Mix{}).err() == Option<ScanError>::some(ScanError::PartialOverlap);
    });
    bool is_unwritten = true;
    for (std::uint64_t const word : words) {
        is_unwritten = is_unwritten && word == 0;
    }
    return is_refused && is_unwritten;
}
static_assert(shifted_scan_is_refused());

}  // namespace detail::scan_checks

}  // namespace foundation::core
