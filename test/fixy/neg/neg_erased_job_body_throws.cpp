// Negative compile test.  This file must fail to compile.
//
// A thief runs an erased job in the loop of its worker, and no exception may
// leave a worker, so the body of a job does not throw.  A body that can throw
// gives no job.
//
// Expected diagnostic: no candidate of mint_erased_job, with a note on
// ErasableJobBody.

#include <fixy/concurrent/ErasedJob.h>

namespace {
struct Worker {};
}  // namespace

int main() {
    auto body = [](Worker& /*worker*/) {};
    auto const job = ::fixy::concurrent::mint_erased_job<Worker>(body);
    static_cast<void>(job);
    return 0;
}
