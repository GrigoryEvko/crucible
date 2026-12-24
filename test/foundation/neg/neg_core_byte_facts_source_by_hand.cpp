// Negative-compile test. This file must fail to compile.
//
// The source of a value follows from its type: a Tagged of fixy/Tagged.h names
// it.  This class outside the base states by hand that its bytes are own data,
// so a reader would take bytes of a file as checked.

#include <foundation/core/ByteFacts.h>
#include <foundation/core/ByteMarks.h>

#include <cstdint>

struct[[= ::foundation::core::outside_when<false>{}]] BytesOfAFile {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

int main() {
    constexpr bool is_outside =
        ::foundation::core::byte_facts_of(^^BytesOfAFile).comes_from(::foundation::core::ByteSource::outside);
    return is_outside ? 1 : 0;
}
