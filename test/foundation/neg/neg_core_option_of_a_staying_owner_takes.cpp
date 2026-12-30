// take gives the payload out, so an Option of an owner that ends with its
// holder refuses it.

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
    auto const out = holder.kept.take();
    return out.is_some() ? 0 : 1;
}
