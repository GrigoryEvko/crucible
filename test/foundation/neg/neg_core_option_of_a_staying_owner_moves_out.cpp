// An Option of an owner that ends with its holder is such an owner too.  With an
// implicit move the Option would be a holder of its own, and a move of the
// Option would take the owner out of the object around it.

#include <foundation/core/Choice.h>

#include <meta>

namespace core = ::foundation::core;

struct Kept {
    int handle = 0;
    explicit Kept(int value) noexcept : handle{value} {}
    Kept(Kept&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : handle{from.handle} {
        from.handle = 0;
    }
    ~Kept() {}
};

struct Holder {
    core::Option<Kept> kept{};
};

int main() {
    Holder holder{};
    holder.kept.fill(1);
    core::Option<Kept> const out{static_cast<core::Option<Kept>&&>(holder.kept)};
    return out.is_some() ? 0 : 1;
}
