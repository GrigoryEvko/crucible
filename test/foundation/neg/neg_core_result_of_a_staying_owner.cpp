// A Result hands its value on, so its payload is an owner that moves.  An owner
// that ends with its holder does not pass the gate.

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

int main() { return static_cast<int>(sizeof(core::Result<Kept, core::Unit>)); }
