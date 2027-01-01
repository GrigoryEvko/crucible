// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a Ref of a const object whose class
// this unit only declares.  The definition can hold a mutable member or a pointer to the count,
// and the check cannot read it.  So the door bump has no proof (PlainBorrow of
// foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct LoanBrand final {};
struct DefinedElsewhere;

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        ::foundation::core::Ref<DefinedElsewhere const, LoanBrand> state_;
        int uses_ = 0;

    public:
        void bump() noexcept { ++uses_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
