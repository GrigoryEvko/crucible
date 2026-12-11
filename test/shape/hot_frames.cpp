// The probes of the frames of the hot paths.
//
// check_frames.py compiles this unit with its own command of the compile
// database, and it reads the entry block of each probe.  A probe is one call
// of a hot path, so its frame is the frame of that path where a caller
// inlines it.

#include <crucible/Vigil.h>

#include <cstdint>

namespace crucible::shape {

// One dispatch of an op: the replay arm and the record arm of
// Vigil::dispatch_op in one frame.
[[gnu::used, gnu::noinline]] static DispatchResult dispatch_frame_probe(Vigil& vigil, ValidatedOp const& op) {
    return vigil.dispatch_op(op);
}

// A step that the optimizer cannot see into, for the control below.
[[gnu::noipa]] static std::uint64_t opaque_step(std::uint64_t value) noexcept { return value + 1; }

// The control of the check.  Each argument stays live across a call, so the
// frame keeps the arguments in callee-saved registers and saves them.
[[gnu::used, gnu::noinline]] static std::uint64_t saved_frame_control(std::uint64_t first, std::uint64_t second,
                                                                      std::uint64_t third, std::uint64_t fourth,
                                                                      std::uint64_t fifth) noexcept {
    std::uint64_t const step = opaque_step(first);
    return step + first * second + third * fourth + fifth * (second + third);
}

}  // namespace crucible::shape
