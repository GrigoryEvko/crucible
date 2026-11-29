// A function opens the frame door of a keyed holder of a FixedArray through a
// reference to const.  A const holder lends no writer of its elements: a reader
// takes view().

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct LineBrand final {};
using Line = core::Keyed<core::FixedArray<std::uint64_t, 4>, LineBrand>;

void write_each(Line const& line) noexcept {
    line.with_mut([](auto run) noexcept {
        for (std::uint64_t& word : run) {
            word = 1;
        }
    });
}

}  // namespace

int main() {
    Line line{};
    write_each(line);
    return static_cast<int>(line.read(core::index<0>()));
}
