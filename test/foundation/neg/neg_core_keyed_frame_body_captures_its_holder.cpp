// A body of the frame door of a keyed holder of a FixedArray captures its
// holder by a reference to const and opens a second frame of it.  The second
// frame would give a second ViewMut over the run of the first one.  A holder
// holds its key, so the gate of the key refuses a body that reaches the holder,
// also through a reference to const.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct LineBrand final {};
using Line = core::Keyed<core::FixedArray<std::uint64_t, 4>, LineBrand>;

}  // namespace

int main() {
    Line line{};
    Line const& same = line;
    line.with_mut([&same](auto run) noexcept {
        for (std::uint64_t& word : run) {
            word = same.size();
        }
    });
    return static_cast<int>(line.read(core::index<0>()));
}
