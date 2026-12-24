// Negative-compile test. This file must fail to compile.
//
// A HandoffSlot keeps its value in an array of plain bytes, with no member of
// the type of the value.  The rule of the byte doors reads the type argument of
// the slot, so a slot of a secret holds a secret, and the refusal names that
// reason first.
//
// Expected diagnostic: the concept CopyElement refuses the kind secret.

#include <foundation/core/CopyElement.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

class[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word_ = 0;

public:
    constexpr Key() noexcept = default;
    Key(Key const&) = delete;
    Key& operator=(Key const&) = delete;
    constexpr Key(Key&& other) noexcept : word_{other.word_} { other.word_ = 0; }
    Key& operator=(Key&&) = delete;
    constexpr ~Key() { ::foundation::core::zeroize_bytes(word_); }
};

class Filler final {};
class Role final {};

template <::foundation::core::CopyElement T>
void copy_as_bytes(T const& element) noexcept;

inline void copy_the_slot(::foundation::core::HandoffSlot<Key, Filler, Role> const& slot) noexcept {
    copy_as_bytes(slot);
}

int main() {}
