#pragma once

// The steal clock of the host for the CPUs of a list: the nanoseconds that a
// KVM host gave the vCPU of each CPU to other work (steal_clock.bpf.c).
//
// The host writes the steal of a vCPU at each entry of the vCPU, so a read
// sees it as of that entry, in nanoseconds.  The steal column of /proc/stat
// holds the same steal, but the guest adds to it only at a tick or at the
// exit of an idle span, in ticks of 10 ms.  So the column of a core that
// idled gives the steal of the idle span to the first tick of the next run on
// the core, and the clock does not.
//
// One read is one BPF_PROG_TEST_RUN of a syscall program: one bpf system call
// of about 1.6 us for 16 CPUs on luks-a.  The program takes no lock and never
// sleeps.  The read of one CPU tries kStealClockTries times under the version
// of its record.  After the last try it gives an error for that CPU, and
// never a value of two writes of the host.
//
// The facade loads only on an x86 KVM guest whose kernel shares the record.
// SensesMask::all() does not set its bit, so the product loads no program of
// it.  A bench and its tools set the bit.

#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/GrantKey.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

namespace detail {
struct FacadeDoor;
}  // namespace detail

// The most CPUs of one read, and the tries of the read of one CPU.  The
// program of steal_clock.bpf.c holds the same numbers.
inline constexpr std::size_t kStealClockMaxCpus = 64;
inline constexpr std::uint32_t kStealClockTries = 4;

// The state of the read of one CPU, as the program writes it.
enum class StealState : std::uint8_t {
    not_read = 0,
    whole = 1,
    torn = 2,
    no_cpu = 3,
};

// The context of the program: the wire layout that steal_clock.bpf.c shares.
// The check file of the header holds its size and its offsets.  The kernel
// writes each state as a byte, and the read decodes it into a StealState.
struct StealClockArgs {
    std::uint32_t count = 0;
    std::uint32_t pad_after_count = 0;
    ::fixy::FixedArray<std::uint32_t, kStealClockMaxCpus> cpus{};
    ::fixy::FixedArray<std::uint64_t, kStealClockMaxCpus> steal_ns{};
    ::fixy::FixedArray<std::uint8_t, kStealClockMaxCpus> states{};
};

// Why one CPU of a read has no steal: the host wrote its record in each try,
// or the kernel has no such CPU.
enum class StealCoreError : std::uint8_t {
    torn,
    no_cpu,
};

// The steal of one CPU in one read: the state of its read and the
// nanoseconds since the start of its vCPU.  steal() gives the value only for
// a read that is whole.  The list of a reading holds plain values, so the
// record holds the state and the value, and not a sum.
struct CoreSteal {
    ::fixy::CpuIndex cpu{0};
    StealState state = StealState::not_read;
    ::fixy::FixedArray<std::uint8_t, 3> pad_after_state{};
    std::uint64_t steal_ns = 0;

    // The steal of the CPU, or why the read has none.  A CPU that the program
    // did not read reads as torn.
    [[nodiscard]] constexpr ::fixy::Result<std::uint64_t, StealCoreError> steal() const noexcept {
        switch (state) {
            case StealState::whole:
                return steal_ns;
            case StealState::no_cpu:
                return ::fixy::err(StealCoreError::no_cpu);
            case StealState::not_read:
            case StealState::torn:
            default:
                return ::fixy::err(StealCoreError::torn);
        }
    }
};

// Why a read gives no steal at all.
enum class StealReadError : std::uint8_t {
    // The list holds more than kStealClockMaxCpus CPUs.
    too_many_cpus,
    // The bpf system call of the read failed.
    test_run_failed,
    // The facade was moved from.
    moved_from,
};

// The steal of each CPU of one read, in the order of the list of the read.
using StealReading = ::fixy::FixedList<CoreSteal, kStealClockMaxCpus>;

// The key of the bpf system call of a read.
using StealReadKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf>;

// A read is one bpf system call, and the host changes its value from read to
// read.
template <class Ctx>
concept CtxFitsStealRead = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::bpf, Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>;

class StealClock {
public:
    // The steal of each CPU of cpus, in one bpf system call.  The read of
    // each CPU gives its steal or the error of that CPU.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsStealRead<Ctx>
    [[nodiscard]] ::fixy::Result<StealReading, StealReadError>
    read(Ctx const& ctx, ::fixy::View<::fixy::CpuIndex const> cpus) const noexcept {
        return read_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx), cpus);
    }

    StealClock(const StealClock&) = delete("StealClock owns a unique BPF object, and a copy would close it two times");
    StealClock&
    operator=(const StealClock&) = delete("StealClock owns a unique BPF object, and a copy would close it two times");
    StealClock(StealClock&&) noexcept;
    StealClock& operator=(StealClock&&) noexcept;
    ~StealClock();

private:
    // The door builds the facade in each load.
    friend struct detail::FacadeDoor;
    struct State;
    explicit StealClock(::fixy::Box<State> state) noexcept;

    // The read of cpus with the key of its call.
    [[nodiscard]] ::fixy::Result<StealReading, StealReadError>
    read_(StealReadKey key, ::fixy::View<::fixy::CpuIndex const> cpus) const noexcept;

    // A moved-from facade holds no state.  Each constructor sets the member,
    // so it has no default initializer: one here would end a Box in each unit
    // that sees only the declaration of State.
    ::fixy::Option<::fixy::Box<State>> state_;
};

// Loads the program of the steal clock.  Returns none when CAP_BPF or
// CAP_PERFMON is missing, when the kernel shares no record of KVM steal time
// (bare metal, another hypervisor, aarch64), or when the verifier rejects the
// program.
//
// The load takes the startup load context.  Its row carries Block, because
// the load waits in the kernel while the verifier examines the program.
[[nodiscard]] ::fixy::Option<StealClock> load_steal_clock(::fixy::InitLoadCtx const&,
                                                          LoadOptions const& options = LoadOptions{}) noexcept;

// The load calls bpf(BPF_PROG_LOAD), which waits while the verifier walks the
// program, so the row carries Block.  IO covers the bpf traffic, and Alloc
// covers the state that the load takes from the heap.
using steal_clock_required_row =
    ::foundation::effects::Row<::foundation::effects::Effect::Alloc, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>;

template <class Ctx>
concept CtxFitsStealClockMint = ::foundation::effects::IsCtx<Ctx>
                             && ::foundation::effects::Subrow<steal_clock_required_row, typename Ctx::row_type>;

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsStealClockMint<Ctx>
[[nodiscard]] inline ::fixy::Option<StealClock> mint_steal_clock(Ctx const&, ::fixy::InitLoadCtx const& init,
                                                                 LoadOptions const& options = LoadOptions{}) noexcept {
    return load_steal_clock(init, options);
}

}  // namespace crucible::perf
