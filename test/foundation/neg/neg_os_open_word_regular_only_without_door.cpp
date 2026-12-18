// Negative-compile test.  This file must fail to compile.
//
// The open word reaches OPENAT2_REGULAR only through its door, which takes
// the proof of the row open_regular_only (regular_only_word).  A call of the
// word itself skips the proof, so the word keeps it private.
//
// Expected diagnostic: the word with the bit is private.

#include <foundation/os/OpenFlags.h>

int main() {
    foundation::os::OpenHowFlags const word =
        foundation::os::OpenHowFlags{foundation::os::kOpenReadOnly}.with_regular_only_();
    return word.is_regular_only() ? 0 : 1;
}
