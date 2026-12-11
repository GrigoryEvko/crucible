#pragma once

// The door of bench_session_log_merge to the reference of the standard
// library: std::ranges::merge of two runs of session events by their step,
// the cost of a merge of two inputs with no tree.  A unit of its own holds the
// standard containers and the algorithm (bench_session_log_merge_reference.cpp).

#include <fixy/Core.h>
#include <fixy/session/EventLog.h>

#include "bench_harness.h"

namespace bench_session_log_merge_reference {

// Copies the two runs into two standard vectors, and gives the row of
// std::ranges::merge of the two vectors into a third, by step, with the left
// run first for a tie.
[[nodiscard]] bench::Report std_merge_of_two_logs(::fixy::View<::fixy::session::SessionEvent const> left,
                                                  ::fixy::View<::fixy::session::SessionEvent const> right);

}  // namespace bench_session_log_merge_reference
