// Negative-compile test.  This file must fail to compile.
//
// A counter keyed by the token of one stage takes the proof of that stage
// alone.  The proof that the token of the publish stage makes does not write
// a counter of the detect stage.

#include <crucible/BackgroundThread.h>

#include <cstdint>

namespace {

struct Role final {};

using DetectCounter =
    ::fixy::AtomicMonotonic<std::uint64_t, ::fixy::SoleWriterProof<crucible::BackgroundThread::DetectStage, Role>>;

// The token and the counter are parameters, so the fixture makes no token.
[[maybe_unused]] void publish_with(crucible::BackgroundThread::PublishStage const& stage, DetectCounter& counter) {
    counter.advance_sole_writer_by_proof_from(stage.prove_sole_writer<Role>(), std::uint64_t{0}, std::uint64_t{1});
}

}  // namespace

int main() { return 0; }
