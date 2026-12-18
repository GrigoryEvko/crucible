// Negative-compile test.  This file must fail to compile.
//
// The open word of a regular file only takes the proof that the kernel has
// OPENAT2_REGULAR.  A kernel before 7.2 refuses each open with the word, and
// a verdict of the row is no proof.
//
// Expected diagnostic: no conversion of a FlagVerdict to the proof.

#include <foundation/os/File.h>

int main() {
    foundation::os::OpenHowFlags const word = foundation::os::regular_only_word(
        foundation::os::OpenHowFlags{foundation::os::kOpenReadOnly}, foundation::os::FlagVerdict::admitted);
    return word.is_regular_only() ? 0 : 1;
}
