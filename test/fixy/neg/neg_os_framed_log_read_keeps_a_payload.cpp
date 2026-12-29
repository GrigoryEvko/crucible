// The visit of the read of a framed log captures by reference an Option of a
// View, which the caller reads after the read.  The visit can keep a payload
// there, but the payload lies in the buffer of the read and lives only in its
// call.  read_frames_at refuses a visit that can store a borrow outside the
// read (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <fixy/os/Fs.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

#include <cstddef>

namespace eff = foundation::effects;
namespace fs = fixy::fs;

namespace {
// Admits IO and Block: each effect of the read.
using ReadCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;
}  // namespace

int main() {
    ReadCtx ctx{eff::testing::test()};
    fs::DirectoryHandle const dir{};
    foundation::core::Option<foundation::core::View<std::byte const>> kept{foundation::core::none};
    auto visit = [&kept](foundation::core::View<std::byte const> payload) noexcept {
        static_cast<void>(payload);
        static_cast<void>(kept.is_some());
        return foundation::os::Visit::proceed;
    };
    auto const read = fs::read_frames_at(ctx, dir.ref(), "log", visit);
    return static_cast<int>(read.is_ok());
}
