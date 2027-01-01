// Negative-compile test. This file must fail to compile.
//
// The door bump of a nested class takes a Ref of the class that states synchronized{} by a
// reference to const.  The const belongs to the Ref, and not to the class that the Ref names.
// The door writes the plain count through it with no proof (OwnerWriter of
// foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct LoanBrand final {};

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
    public:
        void bump(::foundation::core::Ref<Counter, LoanBrand> const& owner) noexcept { ++owner->count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
