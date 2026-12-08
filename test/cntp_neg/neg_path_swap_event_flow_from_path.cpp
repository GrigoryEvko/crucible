#include <crucible/cntp/PathSwap.h>

// An event of the audit log holds the id of its flow as a flow id.  The id
// of a path is a different kind, so it cannot stand for the flow of an event.

int main() {
    namespace cntp = crucible::cntp;

    auto path = cntp::admit_path_id(cntp::PathId{2}).expect("2 is positive");
    cntp::PathSwapEvent const event{.flow_id = path,
                                    .old_path = cntp::OldPathId{path},
                                    .new_path = cntp::NewPathId{path},
                                    .from = cntp::SwapFromState{cntp::SwapState::Stable},
                                    .to = cntp::SwapToState{cntp::SwapState::Draining},
                                    .at = cntp::SwapNanoseconds{1},
                                    .sequence = cntp::SwapSequence{1}};
    (void)event;
    return 0;
}
