// The delay of a retry of foundation/core/Backoff.h at run time: each
// refusal doubles the delay up to its bound, and a success starts again at
// the first delay.  The count of retries comes from a volatile read, so the
// compiler folds no step.

#include <foundation/core/Backoff.h>

#include <foundation/Platform.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;

using RetryBackoff = core::Backoff<core::unit::Millisecond, 100, 30000>;

void test_each_refusal_doubles_up_to_the_bound() {
    volatile int retries = 12;
    RetryBackoff backoff = RetryBackoff::first();
    std::int64_t expected = 100;
    for (int retry = 0; retry < retries; ++retry) {
        CRUCIBLE_FATAL_INVARIANT(backoff.count().raw() == expected);
        backoff = backoff.doubled();
        expected = expected * 2 > 30000 ? 30000 : expected * 2;
    }
    CRUCIBLE_FATAL_INVARIANT(backoff.count().raw() == 30000);
    CRUCIBLE_FATAL_INVARIANT((backoff.delay() == core::Quantity<core::unit::Millisecond, std::uint64_t>{30000}));
}

void test_a_success_starts_at_the_first_delay() {
    RetryBackoff backoff = RetryBackoff::first().doubled().doubled();
    CRUCIBLE_FATAL_INVARIANT(backoff.count().raw() == 400);
    backoff = RetryBackoff::first();
    CRUCIBLE_FATAL_INVARIANT(backoff == RetryBackoff::first() && backoff.count().raw() == 100);
}

}  // namespace

int main() {
    test_each_refusal_doubles_up_to_the_bound();
    test_a_success_starts_at_the_first_delay();
    return 0;
}
