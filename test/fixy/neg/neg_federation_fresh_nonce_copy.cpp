// One admit of a replay window gives one fresh nonce, and one record ends it.
// A copy would record the nonce two times, so a fresh nonce has no copy.

#include <fixy/Federation.h>

int main() {
    ::fixy::federation::ReplayWindow const window{};
    ::fixy::federation::FreshNonce const fresh =
        window.admit(::fixy::federation::Nonce{5}).expect("a new window admits the nonce");
    [[maybe_unused]] ::fixy::federation::FreshNonce const copy = fresh;
    return 0;
}
