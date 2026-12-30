#pragma once

// The middle one of three reports of a row that runs at three places.
//
// A row with an object on the stack, or with more than one thread, can be slow at one place and
// not at another one: a load can wait for a store whose low 12 address bits are equal (the start
// of a position of fixy/concurrent/SpscRing.h), and a core can lie farther from the other ones.
// Such a place stays for the life of a row, so more samples do not show it.  A bench runs the row
// at three places and keeps this report.

#include "bench_harness.h"

#include <utility>

namespace bench {

// The report with the middle p50 of three.
[[nodiscard]] inline Report middle_of(Report first, Report second, Report third) noexcept {
    bool const is_second_slower = second.pct.p50 > first.pct.p50;
    bool const is_third_slower = third.pct.p50 > first.pct.p50;
    if (is_second_slower != is_third_slower) return first;
    bool const is_third_past_second = third.pct.p50 > second.pct.p50;
    return is_second_slower == is_third_past_second ? std::move(second) : std::move(third);
}

}  // namespace bench
