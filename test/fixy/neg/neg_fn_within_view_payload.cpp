// within states that a value is good while the arena of the tag lives, and the payload
// holds a View.  A View names no owner, so nothing proves that its run lives as long as the
// arena.  The gate refuses the binding.

#include <fixy/Core.h>
#include <fixy/Fn.h>
#include <foundation/Brand.h>

namespace neg_fn_within_view_payload_types {
struct[[= ::foundation::brand::arena_family_brand{}]] BufferTag final {};
struct Frame {
    ::fixy::View<int const> words{};
};
}  // namespace neg_fn_within_view_payload_types

using Refused = ::fixy::fn<neg_fn_within_view_payload_types::Frame,
                           ::fixy::atom::within<neg_fn_within_view_payload_types::BufferTag>>;

int main() { return static_cast<int>(sizeof(Refused)); }
