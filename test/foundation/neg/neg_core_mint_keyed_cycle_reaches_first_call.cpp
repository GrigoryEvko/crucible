// A cycle of two function templates: cycle_first calls cycle_second, which
// calls cycle_first again, and each call gets the holders of its callers by
// reference.  The mint call of cycle_first depends on no template parameter,
// so its two calls have one class of a holder.  In the second call a body of
// its own holder captures the holder of the first call.  The gate reads types
// and cannot tell the two holders apart, so it refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <type_traits>

namespace core = ::foundation::core;

namespace {

struct NoHolder final {};
struct TagA final {};
struct TagB final {};

template <class Tag>
int cycle_second(auto& from_first);

template <class Tag>
int cycle_first(auto& from_first, auto& from_second) {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4>);
    static_cast<void>(from_second);
    if constexpr (std::is_same_v<std::remove_cvref_t<decltype(from_first)>, NoHolder>) {
        return cycle_second<TagB>(holder);
    } else {
        static_assert(std::is_same_v<std::remove_cvref_t<decltype(from_first)>, decltype(holder)>);
        holder.with_mut([&from_first](auto run) noexcept {
            from_first.with_mut([](auto inner) noexcept {
                for (int& element : inner) {
                    element = 2;
                }
            });
            for (int& element : run) {
                element = 1;
            }
        });
        return holder.read(core::index<0>());
    }
}

template <class Tag>
int cycle_second(auto& from_first) {
    auto holder = core::mint_keyed(core::fixed_array_owner<int, 4>);
    return cycle_first<TagA>(from_first, holder);
}

}  // namespace

int main() {
    NoHolder none{};
    return cycle_first<TagA>(none, none);
}
