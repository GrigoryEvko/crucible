// A key of the trusted mints serves one call: it does not copy and does not
// move.  A caller can keep the key of the door in a variable, but a trusted
// mint that takes the variable, also through std::move, does not compile.

#include <fixy/Refined.h>

int main() {
    auto key = fixy::mint_trusted_refinement_key();
    return fixy::mint_refined_trusted<fixy::positive>(std::move(key), -1).value();
}
