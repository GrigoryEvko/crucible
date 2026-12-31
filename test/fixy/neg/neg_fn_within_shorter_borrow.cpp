// within states that a value is good for the whole process, and the payload is a Ref of an
// object of an arena.  The arena ends first, so a holder that trusts the binding would
// read an ended object.  The gate compares the brand of each borrow in the payload with the
// stated life, and it refuses the binding.

#include <fixy/Core.h>
#include <fixy/Fn.h>
#include <foundation/Brand.h>

namespace neg_fn_within_shorter_borrow_types {
struct[[= ::foundation::brand::arena_family_brand{}]] BufferTag final {};
using FrameRef = ::fixy::Ref<int const, BufferTag>;
}  // namespace neg_fn_within_shorter_borrow_types

using Refused =
    ::fixy::fn<neg_fn_within_shorter_borrow_types::FrameRef, ::fixy::atom::within<::fixy::StaticStorageBrand>>;

int main() { return static_cast<int>(sizeof(Refused)); }
