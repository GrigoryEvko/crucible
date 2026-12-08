// A replay window records only a nonce that its admit found fresh, so a record
// takes a FreshNonce and no raw Nonce.  A raw nonce would skip the verdict.

#include <fixy/Federation.h>

int main() {
    ::fixy::federation::ReplayWindow window{};
    window.record(::fixy::federation::Nonce{5});
    return 0;
}
