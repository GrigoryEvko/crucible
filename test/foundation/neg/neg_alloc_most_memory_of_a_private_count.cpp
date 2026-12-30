// Negative compile test.  This file must fail to compile.
//
// The message states its most rows in private, so no walk can read the count, and the class
// around it states 16.  The walk does not take the 16 for the message.  It stops the build and
// names the class and the member.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

namespace {
class Message final {
    static constexpr ::foundation::core::ElementCount most_rows{std::size_t{100000}};

public:
    ::foundation::core::HeapArray<std::uint64_t> values;
};
struct Report final {
    static constexpr ::foundation::core::ElementCount most_rows{std::size_t{16}};
    Message message;
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::MemoryBound bound = ::foundation::alloc::most_memory_of<Report>();
    return bound.heap.raw() == 0 ? 0 : 1;
}
