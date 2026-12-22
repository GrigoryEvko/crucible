// Negative-compile test. This file must fail to compile.
//
// The member head holds one word, and the copy writes two.  The second word
// lands in the member tail, where no sanitizer sees it.
//
// Expected diagnostic: the attribute error of the write past the object.

#include <foundation/core/MemoryRuns.h>

#include <cstdint>

struct Frame {
    std::uint32_t head = 0;
    std::uint32_t tail = 0;
};

inline Frame frame{};

void copy_two_words(std::uint32_t const& from) noexcept;

void copy_two_words(std::uint32_t const& from) noexcept {
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(&frame.head, &from, 2);
}

int main() {}
