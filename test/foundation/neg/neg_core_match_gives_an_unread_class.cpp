// An arm of an rvalue match gives a class that holds only an unnamed
// bit-field.  The class is not empty, and reflection shows no base and no
// member of it, so the borrow walk cannot tell what it holds (HoldsNoBorrow of
// foundation/core/Choice.h).  The walk gives no answer for such a class: it
// stops the build and names the class.

#include <foundation/core/Choice.h>

#include <utility>

namespace unshown_result {

struct Unshown {
    unsigned : 8;
};

}  // namespace unshown_result

int main() {
    ::foundation::core::Option<int> held{::foundation::core::none};
    auto const kept = std::move(held).match([](int) noexcept { return unshown_result::Unshown{}; },
                                            []() noexcept { return unshown_result::Unshown{}; });
    static_cast<void>(kept);
    return 0;
}
