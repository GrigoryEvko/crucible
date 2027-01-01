// Negative-compile test. This file must fail to compile.
//
// The door bump of a nested class takes a const object whose class this unit only declares.  The
// definition can hold a Ref of the class that states synchronized{}, and the check cannot read
// it.  So the door can write the plain count, and it takes no proof (OwnerWriter of
// foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>

namespace {

struct DefinedElsewhere;

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        int uses_ = 0;

    public:
        void bump(DefinedElsewhere const& /*way*/) noexcept { ++uses_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
