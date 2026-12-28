// Negative compile test.  This file must fail to compile.
//
// An empty snapshot gives zero bytes to its first reader, and no enumerator of Speed has
// the value zero.  So the reader would get a Speed with no name, which no arm of a
// switch takes.  Such a payload has no empty snapshot (EmptySnapshotValue of
// fixy/concurrent/AtomicSnapshot.h).

#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

namespace {
enum class Speed : std::uint32_t {
    slow = 1,
    fast = 2
};
class SpeedOwner;
struct PublishRole {};
}  // namespace

int main() {
    ::fixy::concurrent::AtomicSnapshot<Speed, ::foundation::SoleWriterProof<SpeedOwner, PublishRole>> const speed{};
    return static_cast<int>(speed.version());
}
