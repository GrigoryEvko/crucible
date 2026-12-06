// A partial specialization of the word reader for each pointer type, in a
// file outside the base, would give a word to types that no class states.  A
// class states its word only with the members of its own definition, and
// only foundation/core/Atomic.h specializes atomic_word, so the rule
// specialization-home refuses the specialization.

#include <foundation/core/Atomic.h>

template <class T>
struct foundation::core::atomic_word<T*> {
    using word_type = T*;
    static constexpr word_type empty_word = nullptr;
};

int main() { return 0; }
