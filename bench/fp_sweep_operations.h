#pragma once

// The operations of a pair hi + lo of a fast path of fixy/fp, changed one at a
// time (`bench_fp_sweep operations exp|log|erf`).
//
// A form is a copy of the function that computes the pair.  Its Steps count each
// place that has another form: a fused step as two rounds, two rounds as one,
// another order of the terms, and a low part that is left out.  With no change,
// the copy must give the pair of the header.
//
// A list of witnesses names the changes: the first input of the list whose pair
// a change moves has the name of the changed variable.  The sweep proves that
// the list does so for each change.  When a change has no name, the sweep
// searches an input on a walk with a fixed seed and writes its row.  The rows of
// the output, in their order, are the right list.

#include <fixy/Core.h>
#include <fixy/fp/DoubleWord.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fp_sweep::operations {

using ::fixy::fp::detail::DoubleWord;
using ::fixy::fp::detail::fma_of_finite;

// A copy with no changed step.
inline constexpr std::size_t kNoChange = ~std::size_t{0};

// The inputs of a form that the sweep compares with no change.
inline constexpr std::uint64_t kCopyCount = std::uint64_t{1} << 20;

// The search takes 2^20 inputs for each change with no name, then 2^5 times
// more, and it stops after 2^40.  A change of a deep term moves about one pair
// in 2^35.  So a search from an empty list takes about 15 minutes for erf.
inline constexpr std::uint64_t kFirstSearchCount = std::uint64_t{1} << 20;
inline constexpr std::uint64_t kLastSearchCount = std::uint64_t{1} << 40;

[[nodiscard]] constexpr std::uint64_t bits_of(double value) noexcept { return ::fixy::bit_cast<std::uint64_t>(value); }

// One evaluation of a pair, with the changed form of the step Change.
template <std::size_t Change>
struct Steps {
    std::size_t next = 0;
    ::fixy::TextView variable{};
    ::fixy::TextView changed_variable{};
    bool is_moved = false;

    [[nodiscard]] constexpr double either(double right, double changed) noexcept {
        if (next++ != Change) return right;
        changed_variable = variable;
        is_moved = is_moved || bits_of(right) != bits_of(changed);
        return changed;
    }
    [[nodiscard]] constexpr DoubleWord either(DoubleWord right, DoubleWord changed) noexcept {
        if (next++ != Change) return right;
        changed_variable = variable;
        is_moved =
            is_moved || bits_of(right.high) != bits_of(changed.high) || bits_of(right.low) != bits_of(changed.low);
        return changed;
    }
    [[nodiscard]] constexpr double fused(double left, double right, double addend) noexcept {
        return either(fma_of_finite(left, right, addend), left * right + addend);
    }
    // FastTwoSum of first and product, the round of left * right.
    [[nodiscard]] constexpr DoubleWord sum(double first, double left, double right, double product) noexcept {
        double const high = either(first + product, fma_of_finite(left, right, first));
        return DoubleWord{high, either(product - (high - first), 0.0)};
    }
    // first + (second + (third + fourth)).
    [[nodiscard]] constexpr double low_sum(double first, double second, double third, double fourth) noexcept {
        double value = first + (second + (third + fourth));
        value = either(value, first + ((second + third) + fourth));
        value = either(value, first + ((second + fourth) + third));
        value = either(value, (first + second) + (third + fourth));
        return either(value, (first + (third + fourth)) + second);
    }
    // The change is behind, and it changed no value, so the pair is right.
    [[nodiscard]] constexpr bool is_harmless() const noexcept { return Change < next && !is_moved; }
};

// Whether the change moves the pair at an input.
template <class Form, std::size_t Change>
[[nodiscard]] bool is_moved_by(double input) noexcept {
    Steps<Change> steps{};
    DoubleWord const pair = Form::pair(input, steps);
    if (steps.is_harmless()) return false;
    DoubleWord const right = Form::right_pair(input);
    return bits_of(pair.high) != bits_of(right.high) || bits_of(pair.low) != bits_of(right.low);
}

// The steps of a form after one evaluation with a change.
template <class Form, std::size_t Change>
[[nodiscard]] consteval Steps<Change> steps_of() noexcept {
    Steps<Change> steps{};
    static_cast<void>(Form::pair(Form::kSample, steps));
    return steps;
}

template <class Form, class Changes = std::make_index_sequence<steps_of<Form, kNoChange>().next>>
class Naming;

// The changes of a form that no input names yet.  An input names each of them
// that moves its pair, when all of these have one name.  So the first input of
// the output that a change moves has its name.
template <class Form, std::size_t... Change>
class Naming<Form, std::index_sequence<Change...>> {
public:
    static_assert(sizeof...(Change) < 64, "a mask of 64 bits holds the changes");

    [[nodiscard]] std::uint64_t left() const noexcept { return left_; }

    // The name that the input gives to at least one change, or none.  The call
    // writes the row of the input.
    [[nodiscard]] ::fixy::Option<::fixy::TextView> name_with(double input) noexcept {
        std::uint64_t const moved = ((std::uint64_t{is_moved_by<Form, Change>(input)} << Change) | ...) & left_;
        ::fixy::TextView name{};
        bool is_first = true;
        bool is_single = true;
        auto const read = [&](std::size_t change, ::fixy::TextView variable) noexcept {
            if ((moved >> change & 1u) == 0) return;
            is_single = is_single && (is_first || variable == name);
            name = variable;
            is_first = false;
        };
        (read(Change, steps_of<Form, Change>().changed_variable), ...);
        if (is_first || !is_single) return ::fixy::none;
        left_ &= ~moved;
        DoubleWord const pair = Form::right_pair(input);
        ::fixy::report(::fixy::Sink::Out, "    PairWitness{{0x{}ULL, 0x{}ULL, 0x{}ULL, \"{}\"}},\n",
                       ::fixy::Hex<16>{bits_of(input)}, ::fixy::Hex<16>{bits_of(pair.high)},
                       ::fixy::Hex<16>{bits_of(pair.low)}, name);
        return ::fixy::some(name);
    }

    // Searches an input for each change with no name.
    template <class InputOf>
    void search(InputOf const& input_of) noexcept {
        std::uint64_t first = 0;
        for (std::uint64_t last = kFirstSearchCount; left_ != 0 && last <= kLastSearchCount; last <<= 5) {
            (search_one<Change>(input_of, first, last), ...);
            first = last;
        }
    }

private:
    template <std::size_t Wanted, class InputOf>
    void search_one(InputOf const& input_of, std::uint64_t first, std::uint64_t last) noexcept {
        for (std::uint64_t index = first; index < last && (left_ >> Wanted & 1u) != 0; ++index) {
            double const input = input_of(index);
            if (is_moved_by<Form, Wanted>(input)) static_cast<void>(name_with(input));
        }
    }

    std::uint64_t left_ = (std::uint64_t{1} << sizeof...(Change)) - 1;
};

// Whether the copy with no change gives the pair of the header at an input.
template <class Form>
[[nodiscard]] bool is_copy_right_at(double input) noexcept {
    if (!is_moved_by<Form, kNoChange>(input)) return true;
    ::fixy::report(::fixy::Sink::Out, "  the copy differs from the header at 0x{}: correct bench/{}\n",
                   ::fixy::Hex<16>{bits_of(input)}, Form::kFile);
    return false;
}

// Whether the copy is right and the list names each change with the pairs of
// the header.  A rare difference of the copy shows only at a witness.
// O(kCopyCount) pairs, and more only for a change with no name.
template <class Form, class Witnesses, class InputOf>
[[nodiscard]] bool prove_operations(Witnesses const& witnesses, InputOf const& input_of) noexcept {
    for (std::uint64_t index = 0; index < kCopyCount; ++index) {
        if (!is_copy_right_at<Form>(input_of(index))) return false;
    }
    Naming<Form> naming{};
    bool is_right = true;
    for (auto const& witness : witnesses) {
        double const input = ::fixy::bit_cast<double>(witness.input);
        if (!Form::is_input(input)) continue;
        if (!is_copy_right_at<Form>(input)) return false;
        DoubleWord const pair = Form::right_pair(input);
        bool const has_name = naming.name_with(input).match(
            [&witness](::fixy::TextView name) noexcept { return name == witness.operation; },
            []() noexcept { return false; });
        if (!has_name) {
            ::fixy::report(::fixy::Sink::Out,
                           "  the row 0x{} does not give the name `{}`: the rows before it name each change that "
                           "moves it, or changes of two names move it.  Put it at another place, or take it out\n",
                           ::fixy::Hex<16>{witness.input}, witness.operation);
        }
        bool const has_pair = bits_of(pair.high) == witness.high && bits_of(pair.low) == witness.low;
        if (!has_pair) {
            ::fixy::report(::fixy::Sink::Out, "  the row 0x{} does not hold the pair of the header\n",
                           ::fixy::Hex<16>{witness.input});
        }
        is_right = is_right && has_name && has_pair;
    }
    if (naming.left() == 0) return is_right;
    ::fixy::report(::fixy::Sink::Out, "  the list has no name for {} changes: the search adds rows\n",
                   ::fixy::popcount(naming.left()));
    naming.search(input_of);
    ::fixy::report(::fixy::Sink::Out, "  {} changes have no input\n", ::fixy::popcount(naming.left()));
    return false;
}

}  // namespace fp_sweep::operations
