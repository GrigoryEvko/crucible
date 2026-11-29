// Negative-compile test.  This file must fail to compile.
//
// A second frame of the entries of a trace batch, inside the first one.  The
// two frames give two writers of one run.  The entries stand in a keyed
// holder, which holds the one key of its frames, and no door takes a key from
// its caller.  The gate of the frame door refuses a body that reaches the
// holder or an object that holds it.  The outer body captures the batch, so
// it does not compile, and no code in a body opens the second frame.

#include <crucible/BackgroundThread.h>

namespace {

using Batch = crucible::BackgroundThread::BgTraceBatch;

[[maybe_unused]] void open_two_frames(Batch& batch) noexcept {
    batch.entries.with_mut([&batch](auto first) noexcept {
        batch.entries.with_mut([&first](auto second) noexcept { static_cast<void>(first.size() + second.size()); });
    });
}

}  // namespace

int main() { return 0; }
