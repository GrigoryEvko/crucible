// A body of the read door of a ring of Unkeyed keeps a Ref of its element in
// an Option that it captures by reference.  A later claim reuses the slot,
// so the kept Ref would name a later element.  The store twin of the read
// door refuses the body with its reason.

#include <fixy/Core.h>
#include <fixy/CyclicBuffer.h>

#include <cstdint>
#include <utility>

int main() {
    ::fixy::CyclicBuffer<std::uint64_t, 4> ring{};
    ::fixy::Option<::fixy::Ref<std::uint64_t const>> kept{::fixy::none};
    std::as_const(ring).with_slot(ring.next_slot(), [&kept](std::uint64_t const& value) noexcept {
        kept = ::fixy::some(::fixy::erase_brand(::fixy::to(value)));
    });
    return kept.is_some() ? 1 : 0;
}
