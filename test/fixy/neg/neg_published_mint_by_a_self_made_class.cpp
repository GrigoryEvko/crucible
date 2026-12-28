// Negative compile test.  This file must fail to compile.
//
// The class names the published type, and each caller can build one.  It proves
// nothing about the last write of the object, so mint_published refuses it
// (StageToken of fixy/handle/Published.h).

#include <fixy/handle/Published.h>

#include <foundation/core/Ref.h>

namespace {

struct Store final {};

struct Plain {
    using brand_type = Store;
    int value = 0;
};

struct SelfMade {
    using published_type = Plain;
};

}  // namespace

int main() {
    Plain const object{};
    ::fixy::handle::mint_published(SelfMade{}, ::foundation::core::to(object));
    return 0;
}
