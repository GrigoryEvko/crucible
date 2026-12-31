// Written by `loop derive witness-fixtures --write` from the witness row of
// fixy::concurrent::RingRequest<fixy::concurrent::RingRequests<fixy::io::RingShape{8, 16, 12288}, forge::brand>, fixy::concurrent::CompletionCell<fixy::concurrent::SpinFor<fixy::concurrent::SpinTime{}>, fixy::io::TransferEnd, forge::brand>, foundation::core::HeapArray<std::byte>> in utils/rule-table.txt.  Edit the row, not this file.
// clang-format off: the writer owns this layout, and --check compares it byte for byte.
//
// fixy::concurrent::RingRequest<fixy::concurrent::RingRequests<fixy::io::RingShape{8, 16, 12288}, forge::brand>, fixy::concurrent::CompletionCell<fixy::concurrent::SpinFor<fixy::concurrent::SpinTime{}>, fixy::io::TransferEnd, forge::brand>, foundation::core::HeapArray<std::byte>> attests to a fact that it cannot see.  The expression below is
// the raw data that a forger gives its constructor, and the fixture keeps the door
// shut: the compiler must refuse the construction with "no matching function for call".
//
// The second diagnostic is the constructor as the compiler writes it, with
// parentheses.  The source spells it with braces, so the text of the fixture
// cannot match it.

#include <fixy/concurrent/RingRequests.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace forge {
// Stand-ins for the values that a forger must give.  The compiler refuses the
// construction, so no fixture links, and neither stand-in has a body.
template <class T> T& lvalue() noexcept;
template <class T> T&& rvalue() noexcept;

// The brand that the expression names.  It is empty, which is all that
// foundation::brand::IsBrand asks of a brand.
struct brand {};
}  // namespace forge

int main() {
    [[maybe_unused]] auto forged = fixy::concurrent::RingRequest<fixy::concurrent::RingRequests<fixy::io::RingShape{8, 16, 12288}, forge::brand>, fixy::concurrent::CompletionCell<fixy::concurrent::SpinFor<fixy::concurrent::SpinTime{}>, fixy::io::TransferEnd, forge::brand>, foundation::core::HeapArray<std::byte>>{forge::rvalue<fixy::concurrent::RequestCompletion<fixy::concurrent::CompletionCell<fixy::concurrent::SpinFor<fixy::concurrent::SpinTime{}>, fixy::io::TransferEnd, forge::brand>, foundation::core::HeapArray<std::byte>>>()};
    return 0;
}
