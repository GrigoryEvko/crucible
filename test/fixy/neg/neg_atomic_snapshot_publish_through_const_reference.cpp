// Negative-compile test. This file must fail to compile.
//
// Two threads share a snapshot through a reference to const, and each const
// door of it only reads atomic words.  The one door that writes, publish, is
// no const member, so a holder of a reference to const cannot publish, also
// with the proof of the writer in hand.

#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

struct PublishRole final {};

class SnapshotOwner {
public:
    using Snapshot =
        ::fixy::concurrent::AtomicSnapshot<std::uint64_t, ::foundation::SoleWriterProof<SnapshotOwner, PublishRole>>;

    void publish_through_a_shared_reference(Snapshot const& shared) noexcept {
        shared.publish(::foundation::SoleWriterProof<SnapshotOwner, PublishRole>{}, std::uint64_t{7});
    }
};

int main() {
    static_cast<void>(&SnapshotOwner::publish_through_a_shared_reference);
    return 0;
}
