// Negative compile test.  This file must fail to compile.
//
// A thief runs an erased job in the loop of its worker, and no exception may
// leave a worker, so the body of a job does not throw.  The bind of a slot
// refuses a body that can throw.
//
// Expected diagnostic: no candidate of bind, with a note on ErasableJobBody.

#include <fixy/concurrent/ErasedJob.h>

namespace {
struct Worker {};
}  // namespace

int main() {
    auto body = [](Worker& /*worker*/) {};
    ::fixy::concurrent::JobSlot<Worker> slot{};
    slot.bind(body);
    return 0;
}
