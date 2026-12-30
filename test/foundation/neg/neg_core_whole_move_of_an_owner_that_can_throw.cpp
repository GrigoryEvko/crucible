// A class takes the key of a whole move, but its move with the key can throw, so
// it is no owner that ends with its holder.  The holder of it does not move, and
// the error names the class and the rule that it breaks.

#include <foundation/core/WholeMove.h>

#include <meta>

namespace core = ::foundation::core;

struct CanThrow {
    int handle = 0;
    explicit CanThrow(int value) noexcept : handle{value} {}
    CanThrow(CanThrow&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current()))
        : handle{from.handle} {
        from.handle = 0;
    }
};

struct Holder {
    CanThrow part;
};

int main() {
    Holder first{CanThrow{1}};
    Holder const second{static_cast<Holder&&>(first)};
    return second.part.handle;
}
