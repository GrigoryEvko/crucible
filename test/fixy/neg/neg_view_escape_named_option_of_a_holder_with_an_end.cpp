// A function gives back a named Option of a holder with an end, and the holder
// holds a View of a local array.  The return of a named object with an end also
// sets the sentinel of the return, and the rule view-escape reads the value of
// the return there too, so it refuses the return.

#include <fixy/Core.h>

namespace {

using Ints = ::fixy::View<int const>;

class Holder {
public:
    explicit Holder(Ints given) noexcept : ints_{given} {}
    Holder(Holder&&) noexcept = default;
    Holder(Holder const&) = delete("the holder moves");
    ~Holder() { ints_ = Ints{}; }
    [[nodiscard]] Ints ints() const noexcept { return ints_; }

private:
    Ints ints_;
};

[[nodiscard]] ::fixy::Option<Holder> option_of_a_local() noexcept {
    ::fixy::FixedArray<int, 4> items{1, 2, 3, 4};
    auto option = ::fixy::Option<Holder>::some(Holder{items.view()});
    return option;
}

}  // namespace

int main() { return option_of_a_local().is_some() ? 0 : 1; }
