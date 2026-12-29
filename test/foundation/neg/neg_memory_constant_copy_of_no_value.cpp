// Negative-compile test. This file must fail to compile.
//
// No code wrote the word of the source.  A constant evaluation runs the loop
// over the elements, so it sees the read.
//
// Expected diagnostic: the evaluation reads an element with no value.

#include <foundation/Quarantine.h>
#include <foundation/core/MemoryRuns.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[source-with-no-value](open-field, open-object): the source of the copy must hold a word that no code wrote")
struct Unwritten {
    int word;
};

consteval int copy_what_no_code_wrote() noexcept {
    Unwritten from;
    int to = 0;
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(&to, &from.word, 1);
    return to;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

static_assert(copy_what_no_code_wrote() == 0);

int main() {}
