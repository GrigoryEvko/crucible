// Negative-compile test.  This file must fail to compile.
//
// The voucher of the span registry turns the word of the record of a
// NodeSpan back into its Built at the end of the span.  Only the door of the
// span source calls it, so no other code makes the Built of a record from a
// number.
//
// Expected diagnostic: the private door of SpanVoucher.

#include <foundation/alloc/Spans.h>

#include <cstdint>

int main() {
    ::foundation::alloc::SpanBuilt const built = ::foundation::alloc::SpanVoucher::built_of_word_(std::uint32_t{1});
    return static_cast<int>(built.index().raw());
}
