// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a const pointer to a plain int.  The
// pointer can name the plain count of the class, and no type tells which object it names.  The
// const keeps the pointer set, and it does not protect the int behind it.  The door bump
// writes through the pointer with no proof (PlainBorrow of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[const-pointer-to-plain]: the check must refuse a raw pointer that is const itself")

namespace {

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        int* const count_ = nullptr;

    public:
        void bump() noexcept { ++*count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
