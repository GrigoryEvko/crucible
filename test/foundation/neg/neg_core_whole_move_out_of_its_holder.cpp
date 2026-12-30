// An owner that ends with its holder moves only as a part of the holder.  A
// function that moves the owner out gets no key of a whole move.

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

struct Holder {
    Kept kept;
};

int main() {
    Holder first{Kept{1}};
    Holder second{static_cast<Holder&&>(first)};
    Kept const out{static_cast<Kept&&>(second.kept)};
    return out.handle;
}
