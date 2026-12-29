// The visit of the read past the damage of a framed log is an rvalue that holds
// a View by value, and its call is not const.  The read calls it for each frame,
// so a call can store a payload in the visit, and the next call reads it after
// the read wrote its buffer again.  read_frames_past_damage_at refuses it
// (RepeatGates of foundation/core/DoorGates.h).

#include <fixy/os/Fs.h>
#include <foundation/core/Quantity.h>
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
    auto const read =
        fs::read_frames_past_damage_at(ctx, dir.ref(), "log", foundation::core::ByteCount{4096},
                                       [kept = foundation::core::View<std::byte const>{}](
                                           foundation::core::View<std::byte const> payload) mutable noexcept {
                                           static_cast<void>(payload);
                                           kept = foundation::core::View<std::byte const>{};
                                           return foundation::os::Visit::proceed;
                                       });
    return static_cast<int>(read.is_ok());
}
