// Negative-compile test. This file must fail to compile.
//
// A sum of more than 16 bytes writes no byte after a shorter alternative, so
// those bytes keep what an earlier value left there.  The sum of two words and
// one word is such a sum, although no alternative of it has padding.
//
// Expected diagnostic: the concept CopyElement refuses the kind padded.

#include <foundation/core/CopyElement.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>

#include <cstdint>

using TwoWords = ::foundation::core::Record<std::uint64_t, std::uint64_t>;

template <::foundation::core::CopyElement T>
void copy_as_bytes(T const& element) noexcept;

inline void copy_the_sum(::foundation::core::OneOf<TwoWords, std::uint64_t> const& sum) noexcept { copy_as_bytes(sum); }

int main() {}
