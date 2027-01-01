// Negative-compile test. This file must fail to compile.
//
// A nested class of a class that states synchronized{} holds a Ref of a const object, and that
// object holds a mutable int.  The const does not hold for a mutable member, and two handles can
// name one object.  So two threads that call the door bump race on the int, and the door has no
// proof (PlainBorrow of foundation/Transfer.h).
//
// Expected diagnostic: a door of a nested class can write the class, and the diagnostic names
// the door bump.

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct LoanBrand final {};
struct ReadCount final {
    mutable int reads = 0;
};

class[[= ::foundation::transfer::synchronized{}]] Counter {
public:
    Counter() = default;
    Counter(Counter const&) = delete("a count of two threads does not copy");
    Counter& operator=(Counter const&) = delete("a count of two threads does not copy");

    class Handle {
        ::foundation::core::Ref<ReadCount const, LoanBrand> reads_;

    public:
        void bump() noexcept { ++reads_->reads; }
    };

private:
    int count_ = 0;
};

}  // namespace

static_assert(::foundation::transfer::Synchronized<Counter>);

int main() { return 0; }
