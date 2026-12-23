// The body of with_keys clears the set whose keys it walks.  The cursor holds the
// bits of one word and reads each later word from the set, so the walk would give
// the keys 3 and 5 and lose the keys 70 and 200 in silence.  The door calls the body
// through the arm door, which refuses a body that reaches a writer of the set.

#include <foundation/core/BitSet.h>
#include <foundation/core/Index.h>

int main() {
    ::foundation::core::BitSet<256> bits{};
    bits.set(::foundation::core::index<3>());
    bits.set(::foundation::core::index<5>());
    bits.set(::foundation::core::index<70>());
    bits.set(::foundation::core::index<200>());
    return bits.with_keys([&bits](auto const& keys) noexcept {
        int count = 0;
        for (auto const key : keys) {
            static_cast<void>(key);
            bits.clear();
            ++count;
        }
        return count;
    });
}
