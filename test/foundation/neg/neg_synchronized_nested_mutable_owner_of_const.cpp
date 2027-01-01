// Negative-compile test. This file must fail to compile.
//
// The door bump of a nested class takes a const object that holds a mutable Box of the class that
// states synchronized{}.  A const Box gives only const access to its object, but the const does
// not hold for a mutable member.  The door writes the plain count through the Box with no proof
// (OwnerWriter of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

class Counter;
struct HoldsCounter final {
    mutable ::foundation::core::Box<Counter> counter;
};

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
    public:
        void bump(HoldsCounter const& holder) noexcept { ++holder.counter->count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
