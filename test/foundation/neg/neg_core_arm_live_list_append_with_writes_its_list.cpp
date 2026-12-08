// The make of append_with of a LiveList builds the element in a slot that the
// list holds.  A make that captures the list and appends to it could give
// that slot to a second element.  The arm gate of append_with refuses a make
// that reaches a writer of a LiveList of the type of the receiver.

#include <foundation/SoleWriterProof.h>
#include <foundation/core/LiveList.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace core = ::foundation::core;

namespace {

// The one writer of the list of the fixture.
class ListWriter final {
    struct AppendRole final {};

public:
    using Proof = ::foundation::SoleWriterProof<ListWriter, AppendRole>;

    static void append_twice(core::LiveList<std::uint64_t, Proof>& list) noexcept {
        ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
        list.append_with(Proof{}, alloc, [&list, alloc](std::size_t) noexcept {
            list.append(Proof{}, alloc, std::uint64_t{2});
            return std::uint64_t{1};
        });
    }
};

}  // namespace

int main() {
    core::LiveList<std::uint64_t, ListWriter::Proof> list{};
    ListWriter::append_twice(list);
    return 0;
}
