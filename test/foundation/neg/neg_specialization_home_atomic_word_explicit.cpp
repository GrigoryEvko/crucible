// An explicit specialization of the word reader for a base type, in a file
// outside the base, would give the cell of that type a word that the type
// does not state.  A class states its word only with the members of its own
// definition, and only foundation/core/Atomic.h specializes atomic_word, so
// the rule specialization-home refuses the specialization.

#include <foundation/core/Atomic.h>
#include <foundation/core/Text.h>

template <>
struct foundation::core::atomic_word<foundation::core::TextView> {
    using word_type = unsigned long;
    static constexpr word_type empty_word = 0;
};

int main() { return 0; }
