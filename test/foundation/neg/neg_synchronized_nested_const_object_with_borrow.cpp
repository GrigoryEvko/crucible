// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a const object, and that object
// holds a Ref of a plain int.  The const protects the bytes of the object, and not the int that
// its Ref names, which can be the plain count of the class.  The door bump writes through the
// Ref with no proof (PlainBorrow of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct LoanBrand final {};
struct HoldsLoan final {
    ::foundation::core::Ref<int, LoanBrand> count;
};

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        HoldsLoan const loan_;

    public:
        void bump() noexcept { ++*loan_.count; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
