// The element that build_at makes borrows no part of a value that the door reads into its frame.
//
// Violation: the argument is a named object that lives on, and the element keeps a Ref of it.  The
// argument has the type of a part of the element, so the door gives the function a copy in its own
// frame, and the Ref would name that copy.
//
// Expected diagnostic: the twin of the door tells that the element can borrow the copy.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>

#include <cstdint>

namespace {
namespace core = ::foundation::core;

struct Row final {
    std::uint64_t id = 0;
    std::uint64_t count = 0;
    core::Option<core::Ref<std::uint64_t const>> name{};
};
}  // namespace

int main() {
    core::FixedArray<Row, 2> rows{};
    std::uint64_t const id = 7;
    rows.build_at(
        core::index<0>(),
        [](std::uint64_t const& given) noexcept {
            return Row{.id = given, .count = 0, .name = core::some(core::erase_brand(core::to(given)))};
        },
        id);
    return static_cast<int>(rows.size());
}
