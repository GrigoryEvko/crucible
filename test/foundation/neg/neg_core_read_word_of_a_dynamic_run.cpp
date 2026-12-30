// A run with a count that only the run time knows has no word, because the type does not tell
// how many bytes to read.

#include <foundation/core/Array.h>
#include <foundation/core/ByteWord.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<std::byte, 7> const bytes{};
    core::View<std::byte const> const run = bytes.view();
    static_cast<void>(core::read_word<core::ByteOrder::little>(run));
    return 0;
}
