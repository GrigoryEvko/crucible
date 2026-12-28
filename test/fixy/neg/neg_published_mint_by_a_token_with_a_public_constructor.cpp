// Negative compile test.  This file must fail to compile.
//
// The class states the two marks of a token of one thread, and it is no aggregate and
// has no default constructor.  Its constructor of a number is public, so each caller can
// build one, and mint_published refuses it (StageToken of fixy/handle/Published.h).

#include <fixy/handle/Published.h>

#include <foundation/Transfer.h>
#include <foundation/core/Ref.h>

namespace {

struct Store final {};

struct Plain {
    using brand_type = Store;
    int value = 0;
};

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Numbered {
    int number_ = 0;

public:
    using published_type = Plain;
    explicit Numbered(int number) noexcept : number_{number} {}
    [[nodiscard]] int number() const noexcept { return number_; }
};

}  // namespace

int main() {
    Plain const object{};
    ::fixy::handle::mint_published(Numbered{3}, ::foundation::core::to(object));
    return 0;
}
