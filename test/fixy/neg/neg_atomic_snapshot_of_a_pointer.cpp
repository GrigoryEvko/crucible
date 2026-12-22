// Negative compile test.  This file must fail to compile.
//
// A reader of a snapshot takes a copy of the payload, and no type ties that
// copy to the object of an address in it.  The owner of the object can end it
// while a reader holds the copy.  So a payload that is a pointer has no
// snapshot.

#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>

class SnapshotOwner;
struct PublishRole {};

int main() {
    return sizeof(::fixy::concurrent::AtomicSnapshot<std::uint64_t const*,
                                                     ::foundation::SoleWriterProof<SnapshotOwner, PublishRole>>)
                == 0
             ? 1
             : 0;
}
