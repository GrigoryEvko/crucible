// Negative compile test.  This file must fail to compile.
//
// An empty snapshot holds zero bytes, and a load before the first publish gives them.
// Limits{} has three retries, so the first reader would get a value that no code
// wrote.  Such a payload has no empty snapshot (AtomicSnapshot of
// fixy/concurrent/AtomicSnapshot.h).

#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

namespace {
struct Limits {
    std::uint64_t retries = 3;
};
class LimitsOwner;
struct PublishRole {};
}  // namespace

int main() {
    ::fixy::concurrent::AtomicSnapshot<Limits, ::foundation::SoleWriterProof<LimitsOwner, PublishRole>> const limits{};
    return static_cast<int>(limits.version());
}
