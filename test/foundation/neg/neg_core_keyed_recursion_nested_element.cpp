// A function template calls itself from the body of the element door of a
// keyed holder that it holds as a local, and gives the holder to the inner
// call.  The inner call would open the element door of the holder of the outer
// call at the same index: two live references to one element.  The body must
// capture its holder to give it away, and a holder holds its key, so the gate
// of the key refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <type_traits>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};
struct NoHolder final {};

enum class Turn : unsigned char {
    outer,
    inner
};

int write_first_word(Turn turn, auto& outer) {
    core::Keyed<core::FixedArray<int, 4>, WordsBrand> holder{};
    using Holder = decltype(holder);
    if (turn == Turn::outer) {
        return holder.with_element(core::index<0>(), [&holder](int& element) noexcept {
            element = 10;
            int const inner = write_first_word(Turn::inner, holder);
            return inner + element;
        });
    }
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(outer)>, Holder>) {
        outer.with_element(core::index<0>(), [](int& element) noexcept { element = 77; });
        return 1;
    } else {
        return 0;
    }
}

}  // namespace

int main() {
    NoHolder none{};
    return write_first_word(Turn::outer, none);
}
