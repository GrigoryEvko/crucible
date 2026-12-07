// Negative compile test.  This file must fail to compile.
//
// A body can reach its reader through a member of a class that it holds, and
// through a reference to const.  The walk of the gate reads each member at
// each depth, so the reach twin of with_next_line refuses the body with its
// reason at the call (ReachesNoLineReader of fixy/os/Stdio.h).

#include <fixy/Core.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
namespace eff = ::foundation::effects;
using ReadCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

// A class that holds a reference to const of a reader.
struct ReaderNote final {
    ::fixy::os::LineReader<8> const& reader;
};
}  // namespace

int main() {
    ReadCtx const ctx{eff::testing::test()};
    ::fixy::os::LineReader<8> reader;
    ReaderNote const note{reader};
    static_cast<void>(
        reader.with_next_line(ctx, [note](::fixy::TextView line) noexcept -> std::size_t { return line.size(); }));
    return 0;
}
