// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds an array of pointers to a plain
// int.  An element can name the plain count of the class, and no type tells which object it
// names.  The door bump writes through it with no proof.  The check looks into the array and
// behind the pointer (PlainBorrow of foundation/Transfer.h).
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
        ::foundation::core::FixedArray<int*, 2> counts_{};

    public:
        void bump() noexcept { ++*counts_.at(::foundation::core::index<0>()); }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
