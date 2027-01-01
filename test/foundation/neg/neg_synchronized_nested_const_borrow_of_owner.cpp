// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a const Ref of the class.  A Ref is
// a shallow borrow: a const Ref still gives a reference to the class that can write.  The door
// bump writes the plain count through it with no proof (OwnerWriter of foundation/Transfer.h).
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
        friend class Counter;
        ::foundation::core::Ref<Counter, LoanBrand> const owner_;

        explicit Handle(::foundation::core::Ref<Counter, LoanBrand> owner) noexcept : owner_{owner} {}

    public:
        void bump() noexcept { ++owner_->count_; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
