// No word holds a run of nine bytes.

#include <foundation/core/Array.h>
#include <foundation/core/ByteWord.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<std::byte, 9> const bytes{};
    static_cast<void>(core::read_word<core::ByteOrder::big>(bytes.view()));
    return 0;
}
