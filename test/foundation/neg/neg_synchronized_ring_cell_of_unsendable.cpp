// Negative-compile test. This file must fail to compile.
//
// The cells of a ring state handoff_cell{}: the protocol of the ring hands
// each value of a cell from one thread to another.  A class that states
// synchronized{} and holds such cells in a plain private part then hands a
// value to a second thread, so the value must be Sendable.  A value that
// states not_sendable{} is refused (the plain state of a synchronized class
// of foundation/Transfer.h).
//
// Expected diagnostic: a plain private part holds a cell that states
// handoff_cell{} with a value that is not Sendable, and the diagnostic names
// the part cells_.

#include <foundation/Transfer.h>
#include <foundation/core/RingCells.h>

namespace {

// A value of one thread, which a memcpy copies.
struct[[= ::foundation::transfer::not_sendable{}]] LocalWord {
    unsigned value = 0;
};

class[[= ::foundation::transfer::synchronized{}]] LocalRing {
public:
    LocalRing() = default;
    LocalRing(LocalRing const&) = delete("a ring of two threads does not copy");
    LocalRing& operator=(LocalRing const&) = delete("a ring of two threads does not copy");

private:
    ::foundation::core::RingCells<LocalWord, 4> cells_{};
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<LocalRing>);

int main() { return 0; }
