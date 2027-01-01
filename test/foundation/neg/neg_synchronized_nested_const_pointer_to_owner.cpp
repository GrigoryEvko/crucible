// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a const pointer to the class.  The
// const keeps the pointer set, and it does not protect the class behind it.  The door bump
// writes the plain count through the pointer with no proof, so two threads that each hold a
// handle race (OwnerWriter of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[const-pointer-to-owner]: the check must refuse a raw pointer that is const itself")

namespace {

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        Counter* const owner_ = nullptr;

    public:
        void bump() noexcept { ++owner_->count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
