// A capture of a lambda is a member of the closure, but the function that
// writes the lambda builds it.  So the capture gets no key of a whole move, and
// an owner that ends with its holder does not move into a closure.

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
    Holder holder{Kept{1}};
    auto const read = [kept = static_cast<Kept&&>(holder.kept)] noexcept { return kept.handle; };
    return read();
}
