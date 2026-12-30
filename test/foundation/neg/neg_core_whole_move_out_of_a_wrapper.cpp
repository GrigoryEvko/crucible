// A class template that only wraps an owner is no holder of it.  Its implicit
// move constructor would take the owner out of the object around the wrapper.

#include <foundation/core/WholeMove.h>

#include <meta>

namespace core = ::foundation::core;

struct Kept {
    int handle = 0;
    explicit Kept(int value) noexcept : handle{value} {}
    Kept(Kept&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : handle{from.handle} {
        from.handle = 0;
    }
};

template <class T>
struct Wrapper {
    T value;
};

struct Holder {
    Wrapper<Kept> wrapped;
};

int main() {
    Holder holder{Wrapper<Kept>{Kept{1}}};
    Wrapper<Kept> const out{static_cast<Wrapper<Kept>&&>(holder.wrapped)};
    return out.value.handle;
}
