// Negative compile test.  This file must fail to compile.
//
// The member writer borrows the member items, and its destructor writes them.  It
// stands first, so it ends last, and it writes the items after their end.
//
// Expected diagnostic: check_end_order of foundation/core/EndOrder.h names the member
// that must stand later, and then the member that it can use.

#include <foundation/core/Array.h>
#include <foundation/core/EndOrder.h>
#include <foundation/core/Ref.h>

namespace {

namespace fc = ::foundation::core;

struct ItemsBrand final {};

struct Items {
    fc::HeapArray<int> list{};
};

struct Writer {
    fc::Ref<Items, ItemsBrand> items;
    ~Writer() { items->list = fc::HeapArray<int>{}; }
};

struct Holder {
    Writer writer;
    Items items{};
};

}  // namespace

static_assert(fc::check_end_order<Holder>());

int main() { return 0; }
