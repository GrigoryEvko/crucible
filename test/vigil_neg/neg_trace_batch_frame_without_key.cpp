// Negative-compile test.  This file must fail to compile.
//
// A second fill of fixed columns of the ops of a trace, inside the first one.
// The two fills give two writers of the free tails of the columns.  The columns
// hold the one key of their frames, and no door takes a key from its caller.
// The gate of the fill door refuses a body that reaches the key or an object
// that holds it.  The outer body captures the batch, so it does not compile,
// and no code in a body opens the second fill.

#include <crucible/BackgroundThread.h>

namespace {

struct Batch {
    ::fixy::FixedColumns<64, crucible::TraceRing::Entry, crucible::MetaIndex, crucible::ScopeHash,
                         crucible::CallsiteHash, crucible::OpDepth>
        ops{};
};

[[maybe_unused]] void open_two_fills(Batch& batch) noexcept {
    static_cast<void>(batch.ops.fill_tail([&batch](auto entries, auto, auto, auto, auto) noexcept {
        static_cast<void>(batch.ops.fill_tail([](auto inner, auto, auto, auto, auto) noexcept {
            return ::fixy::take_prefix_up_to(std::move(inner), 0);
        }));
        return ::fixy::take_prefix_up_to(std::move(entries), 0);
    }));
}

}  // namespace

int main() { return 0; }
