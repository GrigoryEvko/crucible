// Negative compile test.  This file must fail to compile.
//
// An erased job runs on a thief while its joiner runs the other half, so its
// body passes the closure check of a body that runs at the same time as
// others.  A body that writes a plain int of its caller through a reference
// races the joiner, and the mint refuses it.
//
// Expected diagnostic: no candidate of mint_erased_job, with a note on
// ErasableJobBody.

#include <fixy/concurrent/ErasedJob.h>

namespace {
struct Worker {};
}  // namespace

int main() {
    int count = 0;
    auto body = [&count](Worker& /*worker*/) noexcept { ++count; };
    auto const job = ::fixy::concurrent::mint_erased_job<Worker>(body);
    static_cast<void>(job);
    return count;
}
