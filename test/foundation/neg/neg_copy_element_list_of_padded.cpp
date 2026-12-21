// Negative-compile test. This file must fail to compile.
//
// A FixedList keeps its elements in a union beside an array of plain bytes.
// The rule of the byte doors reads the type of the element and not those
// bytes, so the gap of WithGap makes the list padded.
//
// Expected diagnostic: the concept CopyElement refuses the kind padded.

#include <foundation/core/CopyElement.h>
#include <foundation/core/List.h>

#include <cstdint>

struct WithGap {
    std::uint8_t tag = 0;
    std::uint32_t word = 0;
};

template <::foundation::core::CopyElement T>
void copy_as_bytes(T const& element) noexcept;

inline void copy_the_list(::foundation::core::FixedList<WithGap, 4> const& list) noexcept { copy_as_bytes(list); }

int main() {}
