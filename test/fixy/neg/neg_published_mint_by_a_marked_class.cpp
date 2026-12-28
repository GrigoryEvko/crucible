// Negative compile test.  This file must fail to compile.
//
// The class states the two marks of a token of one thread, and it is still an aggregate
// that each caller can build.  The marks alone prove no last write, so mint_published
// refuses it (StageToken of fixy/handle/Published.h).

#include <fixy/handle/Published.h>

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct Store final {};

struct Plain {
    using brand_type = Store;
    int value = 0;
};

struct[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Marked {
    using published_type = Plain;
};

}  // namespace

int main() {
    Plain const object{};
    ::fixy::handle::mint_published(Marked{}, ::foundation::core::to(object));
    return 0;
}
