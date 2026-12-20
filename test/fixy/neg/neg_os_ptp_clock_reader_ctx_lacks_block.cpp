// A background context can read a clock.  But the PTP reader also opens
// /dev/ptpN, and that open is a file system call that can hold the
// caller.  This context owns Bg and IO, and it does not own Block.  The
// clock half of the gate admits it, and the file system half refuses it.
// The mint's requires-clause is the whole gate: the reader's constructor
// is private, and the mint is its only friend.
//
// The function takes the context and the root set by reference and the
// index by value.  Nothing here then builds any of them.  The failure is
// the mint's constraint, at the call.

#include <fixy/os/Time.h>

namespace eff = foundation::effects;

namespace {

using BackgroundIoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Nondet>>;

[[maybe_unused]] void attempt(BackgroundIoCtx const& background, foundation::os::RootSetRef const& roots,
                              fixy::time::PtpDeviceIndex index) {
    [[maybe_unused]] auto reader = fixy::time::mint_ptp_clock_reader(background, roots, index);
}

}  // namespace

int main() { return 0; }
