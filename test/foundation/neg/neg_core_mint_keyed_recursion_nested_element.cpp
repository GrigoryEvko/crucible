// A function template calls itself from the body of the element door of a
// minted holder, and gives the holder to the inner call.  The mint call
// depends on no template parameter, so the two instances of the function have
// one class of a holder, and the inner call would open the element door of the
// holder of the outer call at the same index: two live references to one
// element.  The body must capture its holder to give it away, and a holder
// holds its key, so the gate of the key refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <type_traits>

namespace core = ::foundation::core;

namespace {

struct NoHolder final {};

enum class Turn : unsigned char {
    outer,
    inner
};

int write_first_word(Turn turn, auto& outer) {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4>);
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
