// A borrow of the base with the brand of static storage names an object that nothing
// ends, because only ref_of_static gives that brand.  A class of the program can take the
// brand as an argument and still name a local.  So the return of its object below is a
// borrow of the local, and the borrow check refuses it.

#include <foundation/core/Ref.h>

namespace {

template <class T, class Brand>
class[[= ::foundation::transfer::refers{^^T}]] OwnRef final {
    T const* object_ = nullptr;

public:
    explicit OwnRef(T const& object) noexcept : object_{__builtin_addressof(object)} {}

    [[nodiscard]] T const& operator*() const noexcept { return *object_; }
};

using ProcessNumber = OwnRef<int, ::foundation::core::StaticStorageBrand>;

[[nodiscard]] ProcessNumber give_number() noexcept {
    int const local = 7;
    return ProcessNumber{local};
}

}  // namespace

int main() {
    // No read of the number: the optimizer of Release would report it as one of a dead local.
    static_cast<void>(give_number());
    return 0;
}
