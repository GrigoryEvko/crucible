// lock() is private, per design note 1 of fixy/os/SpinLock.h.  The only
// way in is a door of the gate, whose clause refuses a context that may not
// wait on the gate or that holds a deeper gate.  A public lock() would let a
// caller acquire the gate with no context, and the clause of the door would
// not apply to that caller.

#include <fixy/os/SpinLock.h>

namespace {
struct GateTag {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    fixy::spin::SpinLock<GateTag, fixy::GateLevel{1}> gate{};
    gate.lock();
    return 0;
}
