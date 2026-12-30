// A FixedArray of owners that end with their holder has a free move for each
// trait, but the key refuses the use of it.  The array is a wrapper of the
// owners, and its move would take each of them out of the holder.

#include <foundation/core/Array.h>

#include <meta>

namespace core = ::foundation::core;

struct Kept {
    int handle = 0;
    Kept() noexcept = default;
    Kept(Kept&& from, core::WholeMove const& = core::whole_move_at(std::meta::access_context::current())) noexcept
        : handle{from.handle} {
        from.handle = 0;
    }
};

struct Holder {
    core::FixedArray<Kept, 2> kept{};
};

int main() {
    Holder holder{};
    core::FixedArray<Kept, 2> const out{static_cast<core::FixedArray<Kept, 2>&&>(holder.kept)};
    return static_cast<int>(out.size());
}
