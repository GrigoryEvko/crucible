// A signal during the load of a BPF program (fixy/os/Bpf.h).
//
// The verifier of the kernel ends its check with eagain when a signal waits for the thread.  The program links with a
// wrapper of the raw make of the bpf door, which plays the kernel: it gives eagain for a count of calls, and then the
// verdict eperm.  So the test needs no capability, and it counts each call.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/check/Check.h>
#include <fixy/os/Bpf.h>
#include <fixy/os/GrantKey.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace bpf = ::fixy::bpf;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
using ::foundation::os::Errno;
using BpfKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf>;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using IoBlockCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block>>;

// The calls that a signal still ends, and the calls of the make in the test.
constinit core::Atomic<std::uint32_t> g_signals_left{std::uint32_t{0}};
constinit core::Atomic<std::uint32_t> g_calls{std::uint32_t{0}};

// The answer of the kernel to one call of the make.
[[nodiscard]] core::Result<int, Errno> answer_of_the_kernel() noexcept {
    static_cast<void>(g_calls.fetch_add_acq_rel(1));
    std::uint32_t const left = g_signals_left.load_acquire();
    if (left == 0) return core::err(Errno::eperm);
    g_signals_left.store_release(left - 1);
    return core::err(Errno::eagain);
}

// A program that returns 7.
inline constexpr core::FixedArray<bpf::Instruction, 2> kReturnSeven{
    bpf::Instruction{.opcode = 0xB7, .registers = 0x00, .offset = 0, .immediate = 7},
    bpf::Instruction{.opcode = 0x95, .registers = 0x00, .offset = 0, .immediate = 0},
};

// The error of a load during which signals end the first calls.
[[nodiscard]] Errno error_of_a_load(std::uint32_t signals) {
    IoBlockCtx const ctx{eff::testing::test()};
    bpf::ProgramShape const shape{.instructions = kReturnSeven.view(), .license = "GPL", .name = "door_signal"};
    core::FixedText<bpf::kMinimumLogBytes> log{};
    g_calls.store_release(0);
    g_signals_left.store_release(signals);
    return bpf::mint_bpf_program(ctx, shape, log)
        .match(
            [](::fixy::Linear<bpf::ProgramHandle> held) noexcept {
                bpf::ProgramHandle const program = std::move(held).consume();
                return program.is_open() ? Errno::eexist : Errno::ebadf;
            },
            [](bpf::LoadRefusal refusal) noexcept { return refusal.error; });
}

// The load runs again after each signal, and gives the verdict of the check that no signal ended.  One more call asks
// for the log of the refusal.
void test_a_load_goes_on_past_signals() {
    Errno const error = error_of_a_load(2);
    CRUCIBLE_TEST_ASSERT(kTest, error == Errno::eperm);
    CRUCIBLE_TEST_ASSERT(kTest, g_calls.load_acquire() == 4);
}

// A thread whose signals never stop gets eagain after a bounded count of calls, for the load and for its log.
void test_endless_signals_end_the_load() {
    Errno const error = error_of_a_load(1000);
    CRUCIBLE_TEST_ASSERT(kTest, error == Errno::eagain);
    CRUCIBLE_TEST_ASSERT(kTest, g_calls.load_acquire() == 2 * bpf::kMostMakeCalls);
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-bpf-make]: the linker wrap of the raw make of the bpf door gives the answers of the test")
extern "C" {
using Made = core::Result<int, Errno>;

Made __wrap__ZN4fixy3bpf6detail12make_object_ENS_8GrantKeyILNS_4atom7syscall9SyscallIdE41EEEjN10foundation4core4ViewIKSt4byteLm18446744073709551615EEE(
    BpfKey key, std::uint32_t command, core::View<std::byte const> attributes) noexcept;

Made __wrap__ZN4fixy3bpf6detail12make_object_ENS_8GrantKeyILNS_4atom7syscall9SyscallIdE41EEEjN10foundation4core4ViewIKSt4byteLm18446744073709551615EEE(
    BpfKey /*key*/, std::uint32_t /*command*/, core::View<std::byte const> /*attributes*/) noexcept {
    return answer_of_the_kernel();
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() {
    test_a_load_goes_on_past_signals();
    test_endless_signals_end_the_load();
    ::fixy::check::pass(kTest, "test_os_bpf_signal: all tests passed\n");
    return 0;
}
