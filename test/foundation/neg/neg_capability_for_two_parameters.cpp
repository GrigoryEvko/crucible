// One capability for two parameters of one call.  Each parameter would get
// the authority of the token, so the call would authorize two operations with
// one token.  The capability is linear, and the rule view-escape refuses one
// linear object under two names of one call.

#include <foundation/effects/Capability.h>

#include <utility>

namespace fe = ::foundation::effects;

using AllocToken = fe::Capability<fe::Effect::Alloc, fe::Bg>;

static void allocate_two(AllocToken&& first, AllocToken&& second) noexcept {
    std::move(first).consume();
    std::move(second).consume();
}

int main() {
    AllocToken token = fe::mint_cap<fe::Effect::Alloc>(fe::testing::bg());
    allocate_two(std::move(token), std::move(token));
    return 0;
}
