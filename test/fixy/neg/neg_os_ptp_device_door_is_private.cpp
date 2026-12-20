// The one open of a /dev/ptpN node is a private member of PtpDeviceDoor,
// and its one friend is fixy::time::mint_ptp_clock_reader.  A direct call
// to the door is refused, also with a key of clock_gettime and the keys of
// the open from a context that admits them.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Time.h>

#include <cstdint>

int main() {
    std::uint16_t device = 0;
    auto const index = fixy::mint_refined<fixy::bounded_above<std::uint16_t{255}>>(device);
    const fixy::TestRunnerCtx ctx{foundation::effects::testing::test()};
    foundation::os::RootSet const set = fixy::fs::mint_test_root_set(ctx, fixy::fs::RootPlan{});
    [[maybe_unused]] auto opened = fixy::time::PtpDeviceDoor::open_(
        index, fixy::mint_grant_key<fixy::atom::syscall::SyscallId::clock_gettime>(ctx),
        fixy::mint_grant_keys<fixy::atom::syscall::SyscallId::statx, fixy::atom::syscall::SyscallId::ioctl>(ctx),
        foundation::effects::extract_bare_from_ctx<foundation::effects::Effect::IO>(ctx),
        foundation::effects::extract_bare_from_ctx<foundation::effects::Effect::Block>(ctx), set.ref());
    return 0;
}
