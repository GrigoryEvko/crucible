// The body of the frame door with_mut of a keyed holder of a FixedArray keeps
// the View of its ViewMut in a variable that it captures by reference.  The
// View outlives the frame, so a read through it sees the elements while a
// second frame of the holder writes them.  The store twin of the door binds to
// the body, so the refusal gives the reason of the store check.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::Option<::foundation::core::View<int const>> kept{::foundation::core::none};
    auto holder = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>);
    holder.with_mut([&kept](auto run) noexcept {
        kept = ::foundation::core::Option<::foundation::core::View<int const>>::some(run.view());
    });
    return kept.is_some() ? 0 : 1;
}
