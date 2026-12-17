// Tests of NonZeroCount of foundation/core/NonZeroCount.h at run time.  Each
// value comes through a call that the optimizer cannot read, so each check
// runs at run time and not in a constant evaluation.  check refuses zero and
// keeps each other count up to the largest word, an Option of a count keeps
// its value through its niche, and a loop of check(wanted - done) takes each
// element once and ends at the wanted count.

#include <foundation/core/NonZeroCount.h>

#include <foundation/Platform.h>

#include <cstddef>

namespace {

namespace core = ::foundation::core;

// The value, through a call that the optimizer cannot read.
template <class T>
[[gnu::noipa, nodiscard]] T opaque(T value) noexcept {
    return value;
}

// check keeps a count that is not zero.
void check_keeps(std::size_t raw) {
    core::NonZeroCount const count =
        core::NonZeroCount::check(core::ElementCount{opaque(raw)}).expect("the count is not zero");
    CRUCIBLE_FATAL_INVARIANT(count.raw() == raw);
    CRUCIBLE_FATAL_INVARIANT(count.count() == core::ElementCount{raw});
}

void test_check_refuses_only_zero() {
    CRUCIBLE_FATAL_INVARIANT(core::NonZeroCount::check(core::ElementCount{opaque(std::size_t{0})}).is_none());
    check_keeps(1);
    check_keeps(2);
    check_keeps(63);
    check_keeps(64);
    check_keeps(~std::size_t{0});
}

void test_option_keeps_its_value() {
    core::Option<core::NonZeroCount> held = core::NonZeroCount::check(core::ElementCount{opaque(std::size_t{5})});
    CRUCIBLE_FATAL_INVARIANT(held.is_some());
    CRUCIBLE_FATAL_INVARIANT(static_cast<core::Option<core::NonZeroCount>&&>(held).expect("five is not zero")
                             == core::NonZeroCount::of<5>());
    held = core::Option<core::NonZeroCount>{core::none};
    CRUCIBLE_FATAL_INVARIANT(held.is_none());
}

// The loop of a refill: each turn takes at most the rest, at least one, and
// the loop ends when the rest is zero.
void test_loop_of_the_rest() {
    std::size_t const wanted = opaque(std::size_t{10});
    std::size_t const step = opaque(std::size_t{3});
    std::size_t done = 0;
    std::size_t turns = 0;
    while (true) {
        core::Option<core::NonZeroCount> rest = core::NonZeroCount::check(core::ElementCount{wanted - done});
        if (rest.is_none()) break;
        std::size_t const left =
            static_cast<core::Option<core::NonZeroCount>&&>(rest).expect("the rest is not zero").raw();
        done += left < step ? left : step;
        ++turns;
    }
    CRUCIBLE_FATAL_INVARIANT(done == wanted);
    CRUCIBLE_FATAL_INVARIANT(turns == 4);
}

}  // namespace

int main() {
    test_check_refuses_only_zero();
    test_option_keeps_its_value();
    test_loop_of_the_rest();
    return 0;
}
