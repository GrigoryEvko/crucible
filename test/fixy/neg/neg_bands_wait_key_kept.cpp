// A key of a band serves one call: it does not copy and does not move.  A
// caller can keep the key of the door in a variable, but a mint that takes
// the variable, also through std::move, does not compile.

#include <fixy/Bands.h>

int main() {
    auto key = fixy::mint_wait_key();
    return fixy::mint_band<fixy::wait::UmwaitC01<int>>(std::move(key), 7).peek();
}
