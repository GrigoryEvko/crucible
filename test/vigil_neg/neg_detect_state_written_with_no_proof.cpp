// Negative-compile test.  This file must fail to compile.
//
// The fields of the detect stage are a StageState, which only the proof of
// the detect stage opens.  A write of a field with no proof, as a member of the
// background thread that skips the proof would write it, does not compile: the
// fields are private, and the class names no friend.
//
// Expected diagnostic: the fields are private.

#include <crucible/BackgroundThread.h>

#include <cstdint>

struct DetectCounts {
    uint64_t ops = 0;
};

void reset_with_no_proof(crucible::StageState<crucible::BackgroundThread::DetectStage, DetectCounts>& state) noexcept;

void reset_with_no_proof(crucible::StageState<crucible::BackgroundThread::DetectStage, DetectCounts>& state) noexcept {
    state.fields_.ops = 0;
}

int main() { return 0; }
