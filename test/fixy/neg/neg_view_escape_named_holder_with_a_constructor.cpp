// A function gives back a named holder that its constructor builds from a View
// of a local array.  The declaration calls the constructor in place, so the
// holder takes the borrow of the array, and the rule view-escape refuses the
// return.

#include <fixy/Core.h>

namespace {

using Ints = ::fixy::View<int const>;

class Holder {
public:
    explicit Holder(Ints given) noexcept : ints_{given} {}
    [[nodiscard]] Ints ints() const noexcept { return ints_; }

private:
    Ints ints_;
};

[[nodiscard]] Holder holder_of_a_local() noexcept {
    ::fixy::FixedArray<int, 4> items{1, 2, 3, 4};
    Holder holder{items.view()};
    return holder;
}

}  // namespace

int main() { return holder_of_a_local().ints().size() == 4 ? 0 : 1; }
