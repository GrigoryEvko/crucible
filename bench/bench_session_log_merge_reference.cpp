// The reference of the standard library for bench_session_log_merge:
// std::ranges::merge of two runs of session events by their step.  The
// algorithm keeps the left run first for a tie, as the tree keeps the earlier
// log.  The vectors hold the copies of the runs before the timed body, and the
// body writes the merge into a vector that it holds at its full size.

#include "bench_session_log_merge_reference.h"

#include <foundation/Quarantine.h>

#include <algorithm>
#include <cstddef>
#include <vector>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[std-ranges-merge]: std::ranges::merge is the reference of the merge of two session event logs")

namespace bench_session_log_merge_reference {

namespace {

namespace s = ::fixy::session;

[[nodiscard]] std::vector<s::SessionEvent> copy_of(::fixy::View<s::SessionEvent const> run) {
    std::vector<s::SessionEvent> events;
    for (s::SessionEvent const& event : run)
        events.push_back(event);
    return events;
}

}  // namespace

bench::Report std_merge_of_two_logs(::fixy::View<s::SessionEvent const> left,
                                    ::fixy::View<s::SessionEvent const> right) {
    std::vector<s::SessionEvent> const left_events = copy_of(left);
    std::vector<s::SessionEvent> const right_events = copy_of(right);
    std::vector<s::SessionEvent> merged = copy_of(left);
    for (s::SessionEvent const& event : right)
        merged.push_back(event);
    return bench::run(::fixy::TextView{"merge 2 logs of 10^4 events: std::ranges::merge"},
                      [&left_events, &right_events, &merged] {
                          std::ranges::merge(left_events, right_events, merged.begin(), ::fixy::Ascending{},
                                             s::StepIdKeyFn{}, s::StepIdKeyFn{});
                          bench::do_not_optimize(merged.front().step_id());
                      });
}

}  // namespace bench_session_log_merge_reference
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
