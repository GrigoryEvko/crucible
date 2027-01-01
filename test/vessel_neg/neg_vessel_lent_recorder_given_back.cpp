// Negative-compile test.  This file must fail to compile.
//
// with_recorder lends the recorder of a Vigil to the record of one op.  This body gives the recorder
// back in an Option of a Ref, and the end of the Vigil would end the recorder under that Ref.

#include "../../vessel/torch/vigil_slots.h"

namespace {
using Kept = ::fixy::Option<::fixy::Ref<crucible::VigilRecorder>>;

[[maybe_unused, nodiscard]] Kept find_recorder(crucible::vessel::VigilHandleTable<2>& table,
                                               crucible::vessel::VigilHandle handle) noexcept {
    return table.with_recorder(
        handle,
        [](crucible::VigilRecorder& lent) noexcept { return Kept::some(::fixy::erase_brand(::fixy::to(lent))); },
        [] noexcept { return Kept{::fixy::none}; });
}
}  // namespace

int main() { return 0; }
