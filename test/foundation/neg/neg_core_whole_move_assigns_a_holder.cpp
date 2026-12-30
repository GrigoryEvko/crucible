// A holder of an owner that ends with it has no move assignment.  An
// assignment would end the old owner while the holder still lives, and it would
// need a run-time flag for that time.  An Option of the holder has the flag.

#include <foundation/core/WholeMove.h>

#include <meta>
#include <type_traits>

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

static_assert(std::is_move_assignable_v<Holder>, "the fixture assigns a holder");

int main() { return 0; }
