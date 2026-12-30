// The compile-time checks of foundation/core/EndOrder.h.

#include <foundation/core/EndOrder.h>

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace foundation::core::detail::end_order_checks {

struct ItemsBrand final {};

struct Items {
    HeapArray<int> list{};
};

// A borrow of the items whose end writes them.
struct Writer {
    Ref<Items, ItemsBrand> items;
    ~Writer() { items->list = HeapArray<int>{}; }
};

// A borrow of the items whose end reads nothing.
struct Quiet {
    Ref<Items, ItemsBrand> items;
};

// A borrow beside an owner: the end of the owner reads no borrow.
struct QuietBesideOwner {
    Quiet quiet;
    HeapArray<int> own{};
};

// A callable behind an erased call, which the end calls.
struct Caller {
    ErasedCall call{};
    ~Caller() { call(); }
};

struct WriterLast {
    Items items{};
    Writer writer;
};
struct WriterFirst {
    Writer writer;
    Items items{};
};
struct NestedWriterFirst {
    Option<Box<Writer>> writer;
    Items items{};
};
struct NestedWriterLast {
    Items items{};
    Option<Box<Writer>> writer;
};
struct QuietFirst {
    Quiet quiet;
    QuietBesideOwner beside;
    Items items{};
};
struct CallerFirst {
    Caller caller{};
    int count = 0;
};
struct CallerLast {
    int count = 0;
    Caller caller{};
};

// The writer can borrow the items of its own holder, so the later items ask for no
// order.
struct WriterWithItsItems {
    WriterLast own;
    Items items{};
};

static_assert(ends_in_order<WriterLast>() && !ends_in_order<WriterFirst>());
static_assert(ends_in_order<NestedWriterLast>() && !ends_in_order<NestedWriterFirst>());
static_assert(ends_in_order<CallerLast>() && !ends_in_order<CallerFirst>());
static_assert(ends_in_order<QuietFirst>());
static_assert(ends_in_order<WriterWithItsItems>());
static_assert(check_end_order<WriterLast>());

}  // namespace foundation::core::detail::end_order_checks
