// Negative-compile test.  This file must fail to compile.
//
// The fields of the build stage are a StageState, which only the proof of the
// build stage opens.  The detect stage holds the proof of its own stage, and
// that proof does not open the state of the build stage: a write of the
// detect stage would change the scratch of a build in flight.
//
// Expected diagnostic: the proof of the detect stage is no proof of the build
// stage.

#include <crucible/BackgroundThread.h>

#include <cstdint>

struct BuildCounts {
    uint64_t works = 0;
};

void reset_with_the_detect_proof(crucible::StageState<crucible::BackgroundThread::BuildStage, BuildCounts>& state,
                                 crucible::BackgroundThread::DetectStage const& stage) noexcept;

void reset_with_the_detect_proof(crucible::StageState<crucible::BackgroundThread::BuildStage, BuildCounts>& state,
                                 crucible::BackgroundThread::DetectStage const& stage) noexcept {
    state.open(stage).works = 0;
}

int main() { return 0; }
