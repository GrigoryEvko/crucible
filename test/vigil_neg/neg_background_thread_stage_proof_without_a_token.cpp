// Negative-compile test.  This file must fail to compile.
//
// The proof of the one writer of a counter of a stage comes from the token of
// the stage (StageProof::prove_sole_writer), and only BackgroundThread makes a
// token.  So code with no token makes no proof of a stage.

#include <crucible/BackgroundThread.h>

namespace {

struct Role final {};

}  // namespace

int main() {
    ::foundation::SoleWriterProof<crucible::BackgroundThread::PublishStage, Role> const proof{};
    static_cast<void>(proof);
    return 0;
}
