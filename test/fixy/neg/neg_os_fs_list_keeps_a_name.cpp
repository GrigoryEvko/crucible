// The visitor of a listing over the handle of a directory captures by
// reference an Option of a TextView, which the caller reads after the
// listing.  The visitor can keep the name of an entry there, but the name
// borrows the buffer of the door and lives only in its call.  for_each_entry
// refuses a visitor that can store a borrow outside the listing
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h), as the listing
// of a path of foundation/os/Directory.h does.

#include <fixy/os/Fs.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO, Block and Nondet: each effect of the listing.
using ReadCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    ReadCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    foundation::core::Option<foundation::core::TextView> kept{foundation::core::none};
    auto visit = [&kept](foundation::os::DirectoryEntry const& entry) noexcept {
        static_cast<void>(entry);
        static_cast<void>(kept.is_some());
        return foundation::os::Visit::proceed;
    };
    auto const listed = fs::for_each_entry(ctx, dir.ref(), visit);
    return static_cast<int>(listed.is_ok());
}
