// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds an array of pointers to the
// class.  The door bump writes the plain count through an element of the array with no proof,
// so two threads that each hold a handle race.  The check looks into the array and behind the
// pointer (OwnerWriter of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Array.h>

namespace {

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        ::foundation::core::FixedArray<Counter*, 2> owners_{};

    public:
        void bump() noexcept { ++owners_.at(::foundation::core::index<0>())->count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
