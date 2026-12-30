// An owner that ends with its holder and that no new owner can replace: an
// assignment of its Option would end the owner while the holder still lives.

#include <foundation/core/Choice.h>

#include <meta>

namespace core = ::foundation::core;

struct Loose {
    int handle = 0;
    explicit Loose(int value) noexcept : handle{value} {}
    Loose(Loose&& from) noexcept : handle{from.handle} { from.handle = 0; }
    ~Loose() {}
};

struct Kept {
    int handle = 0;
    explicit Kept(Loose&& from) noexcept : handle{from.handle} { from.handle = 0; }
    Kept(Kept&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : handle{from.handle} {
        from.handle = 0;
    }
    ~Kept() {}
};

struct Holder {
    core::Option<Kept> kept{core::Option<Loose>::some(Loose{1})};
};

int main() {
    Holder holder{};
    holder.kept = core::Option<Loose>::some(Loose{2});
    return holder.kept.is_some() ? 0 : 1;
}
