#pragma once

// Clock and counter readers, each minted against an execution context.
//
// The header also holds the gate that keeps a clock read off the
// replay-bound foreground path, and the clamp that keeps two reads
// through one reader from regressing.
//
// The PTP hardware clock has a reader of its own, PtpClockReader.  The
// reader owns the /dev/ptpN descriptor, stamps only what clock_gettime
// returned on it, and refuses a negative field.  It clamps no field to
// zero, because a stamp of a clamped value claims a reading that the
// clock never returned.
//
// A clock has the strong id ClockId of fixy/os/MonotonicClock.h, and the
// query of the capabilities of a PTP clock is in src/fixy/os/Time.cpp, the
// one includer of <linux/ptp_clock.h>.  So this header includes no system
// header.

#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/MonotonicClock.h>
#include <foundation/Lifetime.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/reflect/Instance.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

// The id of a thread, which fixy/os/Process.h defines.  ClockReader::read_of
// takes one, and this header does not include the process doors for it.
namespace fixy::process {
enum class ThreadId : std::uint32_t;
}  // namespace fixy::process

namespace fixy::time {

// sf names ::fixy, where the clock-source wrapper and the pin proof live.
namespace sf = ::fixy;
namespace eff = ::foundation::effects;
namespace ml = ::foundation::algebra::lattices;

using sf::ClockSource_v;
using sf::MonotonicClockBytes;

enum class TscMode : std::uint8_t {
    NotAllowed,
    SerializedPinned,  // rdtscp + lfence
    Raw,  // rdtsc, not serialized
};

// Returns ClockId::unbacked for the sources this reader cannot serve, for two
// disjoint reasons. The TSC and PMU sources are not clock_gettime-backed at
// all. The PTP hardware clock is clock_gettime-backed, but its clockid is
// derived per-fd as (~fd << 3) | 3 from an open /dev/ptpN descriptor, so no
// static constant exists for it.
[[nodiscard]] consteval ClockId clockid_for(ClockSource_v source) noexcept {
    switch (source) {
        case ClockSource_v::Realtime:
            return ClockId::realtime;
        case ClockSource_v::Monotonic:
            return ClockId::monotonic;
        case ClockSource_v::MonotonicRaw:
            return ClockId::monotonic_raw;
        case ClockSource_v::Boot:
            return ClockId::boot;
        case ClockSource_v::ThreadCpu:
            return ClockId::thread_cpu;
        case ClockSource_v::ProcessCpu:
            return ClockId::process_cpu;
        case ClockSource_v::TscRaw:
        case ClockSource_v::TscSerialized:
        case ClockSource_v::PmuCounter:
            return ClockId::unbacked;
        case ClockSource_v::PtpHwClock:
            return ClockId::unbacked;
        default:
            return ClockId::unbacked;
    }
}

template <ClockSource_v Source>
concept ClockBacked = (clockid_for(Source) != ClockId::unbacked);

namespace detail {

// The two x86_64 reads call the builtins that __rdtsc, __rdtscp and
// _mm_lfence wrap, so no includer pays for the parse of an intrinsics header.
[[nodiscard]] CRUCIBLE_INLINE std::uint64_t read_raw_tsc() noexcept {
#if defined(__x86_64__)
    return __builtin_ia32_rdtsc();
#elif defined(__aarch64__)
    std::uint64_t value = 0;
    asm volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
#else
#error "fixy/os/Time.h: TSC read is supported on x86_64 and aarch64 only."
#endif
}

[[nodiscard]] CRUCIBLE_INLINE std::uint64_t read_raw_tsc_serialized() noexcept {
#if defined(__x86_64__)
    unsigned aux = 0;
    const std::uint64_t value = __builtin_ia32_rdtscp(&aux);  // ordered against earlier instructions
    __builtin_ia32_lfence();  // ordered against later instructions
    return value;
#elif defined(__aarch64__)
    asm volatile("isb" ::: "memory");  // the counter read must not float above earlier work
    std::uint64_t value = 0;
    asm volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
#else
#error "fixy/os/Time.h: TSC read is supported on x86_64 and aarch64 only."
#endif
}

template <TscMode Mode>
[[nodiscard]] consteval ClockSource_v tsc_source() noexcept {
    return Mode == TscMode::SerializedPinned ? ClockSource_v::TscSerialized : ClockSource_v::TscRaw;
}

// The kernel names the clock behind an open /dev/ptpN descriptor as
// (~fd << 3) | CLOCKFD, where CLOCKFD is 3.  No userspace header defines
// the macro, and this function does the arithmetic itself.  It uses
// unsigned arithmetic, and it shifts no signed value.  The conversion
// back to a ClockId keeps all 32 bits, and the kernel decodes them.
inline constexpr unsigned int ptp_clockfd_tag = 3u;

[[nodiscard]] constexpr ClockId ptp_clockid_from_fd(int fd) noexcept {
    const unsigned int complemented = ~static_cast<unsigned int>(fd);
    return static_cast<ClockId>(static_cast<std::int32_t>((complemented << 3u) | ptp_clockfd_tag));
}

// The kernel names the CPU clock of one thread as (~tid << 3) | 6: the
// complement of the thread id from bit 3 up, then CPUCLOCK_PERTHREAD_MASK (4)
// and CPUCLOCK_SCHED (2).  The source is make_thread_cpuclock() of
// include/linux/posix-timers_types.h, and pthread_getcpuclockid() of glibc
// gives the same id.  The kernel decodes the thread id as ~(clock >> 3) with
// a shift of a signed value, so each id below thread_cpuclock_ids decodes
// back to itself.  The arithmetic is unsigned, and the id keeps the same 32
// bits as a signed value (wrapping_narrow).
inline constexpr std::uint32_t thread_cpuclock_tag = 6u;
inline constexpr std::uint32_t thread_cpuclock_ids = std::uint32_t{1} << 28u;

[[nodiscard]] constexpr ClockId thread_cpu_clockid_of(std::uint32_t thread) noexcept {
    const std::uint32_t complemented = ~thread;
    return static_cast<ClockId>(
        ::foundation::core::wrapping_narrow<std::int32_t>((complemented << 3u) | thread_cpuclock_tag));
}

}  // namespace detail

// The nanosecond count of one clock reading, or the reason there is none.
// The function refuses a negative second or nanosecond field, and a
// nanosecond field of a full second or more, with Errno::erange.  A
// Realtime reading before 1970 has a negative second field, and it is
// refused.  The function clamps no value into range, because a stamp must
// hold what the clock returned.  It refuses a count that does not fit in
// 64 bits with Errno::eoverflow.  It is a pure function of the reading,
// and a test can give it the values that no working clock returns.  Each
// reader converts each read with it, and so does a caller that reads a
// stamp of a socket receive (fixy::net::ReceiveStamps).
[[nodiscard]] constexpr ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno>
nanos_from_timespec(::foundation::os::KernelTimespec const& reading) noexcept {
    constexpr std::uint64_t nanos_per_second = 1000000000ULL;
    if (reading.seconds < 0 || reading.nanoseconds < 0
        || reading.nanoseconds >= static_cast<std::int64_t>(nanos_per_second)) {
        return ::foundation::core::err(::foundation::os::Errno::erange);
    }
    const auto seconds = static_cast<std::uint64_t>(reading.seconds);
    const auto nanos = static_cast<std::uint64_t>(reading.nanoseconds);
    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    if (seconds > (limit - nanos) / nanos_per_second) {
        return ::foundation::core::err(::foundation::os::Errno::eoverflow);
    }
    return seconds * nanos_per_second + nanos;
}

namespace detail {

// Reads one clock through the door of fixy/os/MonotonicClock.h, and converts
// the reading with nanos_from_timespec.  A failed read gives the error of the
// kernel, and a value that the count cannot hold gives the error of the
// conversion.  ClockReader::read and PtpClockReader::read are its callers,
// and a mint gate keeps each reader off the replay-bound foreground path.
[[nodiscard]] inline ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno>
read_clock_nanos(ClockReadKey key, ClockId clock) noexcept {
    CRUCIBLE_TRY(reading, read_clock_(key, clock));
    return nanos_from_timespec(reading);
}

// Reads the PTP hardware clock behind the /dev/ptpN file that descriptor names,
// as read_clock_nanos does.  The number is open (the open number of
// foundation/os/Errno.h).  The clock id of descriptor -1 is
// CLOCK_THREAD_CPUTIME_ID and names no PTP clock, so PtpClockReader::read, its
// caller, admits the number of its device first, and a reader that a move
// emptied gives ebadf and reads no clock.
[[nodiscard]] inline ::foundation::core::Result<std::uint64_t, ::foundation::os::Errno>
read_ptp_clock_nanos(ClockReadKey key, ::foundation::os::OpenNumber descriptor) noexcept {
    return read_clock_nanos(key, ptp_clockid_from_fd(descriptor.raw()));
}

}  // namespace detail

// A multi-core mask still lets the thread migrate, and the counter is
// per-core, so only a single-core pin makes two reads comparable.
//
// This concept reads the mask off the type, and the type is enough.
// CpuPinned has one constructor, it is private, and its sole friend is
// fixy::sched::mint_affinity, which hands a proof back only after
// sched_setaffinity returned 0 for that same mask.  So a PinT that
// satisfies this concept was pinned, and the gate stands on the pin
// rather than on the shape of a token anyone could build.
//
// A forged single-core pin passes this concept on a thread that can
// migrate, and two TSC reads then come from two different counters,
// with no crash and no diagnostic to say so.
// test/fixy/neg/neg_os_cpu_pinned_*.cpp is the standing witness that each
// route to a forged pin is closed.
//
// The recognition is the reflection query of foundation/reflect/
// Instance.h, which no translation unit can specialize.  A variable
// template in its place could be specialized for a fake class that
// declares is_singleton_pin, and that class would pass this concept
// with no pin behind it.
template <typename T>
concept IsSingletonCpuPin =
    ::foundation::reflect::IsInstanceOf<T, ^^sf::CpuPinned> && std::remove_cvref_t<T>::is_singleton_pin;

// The pin that a TSC reader takes.  It is a single-core pin with the
// explicit posture, because an auto pin can still migrate.  The reader
// owns it, so the caller gives up its pin: an lvalue or a const pin is
// refused, and the call site names the move.  A forwarding reference
// that takes an lvalue moves the caller's pin out with no std::move in
// sight.
template <typename PinT>
concept IsOwnedExplicitSingletonPin = IsSingletonCpuPin<PinT> && !std::is_reference_v<PinT> && !std::is_const_v<PinT>
                                   && sf::pin_meets_posture(^^PinT, sf::PinningPosture::PinnedExplicit);

// The clamp: if the underlying clock goes backward, the previously observed
// value is returned instead, so two reads through one reader never
// regress.  Detecting the clock fault is the host monitoring layer's
// job, not this one's.  It is a free function over the caller's floor so
// that a test can hand it a regressing value, which no real clock will.
// The floor belongs to the thread of its reader, so the step is a plain
// compare and store, with no locked instruction.
[[nodiscard]] inline std::uint64_t clamp_non_decreasing(sf::Monotonic<std::uint64_t>& last,
                                                        std::uint64_t raw) noexcept {
    static_cast<void>(last.try_advance(raw));
    return last.get();
}

// A clock gives a value that changes from run to run, so a reader is
// minted only by a context whose row holds Nondet.  A foreground, replay
// or kernel context holds no Nondet, so no clock value reaches the result
// of such a context.  The name says monotonic, but the gate holds for
// every source, the counter and the PTP clock too, because the argument
// does not depend on which clock diverges.  The gate is on the mint and on
// each read.  The read of each reader takes the bare tag of Nondet, which
// only a context whose row holds Nondet gives.  So a reader that a reference
// takes into a body with no Nondet does not read there.
template <typename Ctx>
concept CtxFitsMonotonicClock = eff::CtxOwnsCapability<Ctx, eff::Effect::Nondet>;

// The mint of a reader of a kernel clock also mints the key of clock_gettime
// from the context, so the row of the context admits the row of that call.
template <typename Ctx>
concept CtxAdmitsClockRead = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::clock_gettime, Ctx>;

template <typename Ctx, ClockSource_v Source>
concept CtxFitsClockReaderMint = CtxFitsMonotonicClock<Ctx> && CtxAdmitsClockRead<Ctx> && ClockBacked<Source>;

template <ClockSource_v Source>
    requires ClockBacked<Source>
struct ClockReader;

template <TscMode Mode, typename PinT>
    requires(Mode != TscMode::NotAllowed) && IsSingletonCpuPin<PinT>
struct TscReader;

struct PtpClockReader;

class PtpDeviceDoor;

// The one door that stamps a value with the clock it came from.  The
// constructor of ClockSource is private and this struct is its sole
// friend.  The stamp here is private too, and the only friends are the
// three readers below, each of which calls it on the value it has just
// read from that same clock.  A reading of Boot therefore holds a value
// that CLOCK_BOOTTIME returned, which is the fact the SuspendBehavior
// and DetSafe folds rest on.
namespace detail {
struct clock_stamp_access final {
private:
    template <ClockSource_v Source, typename T>
    [[nodiscard]] static constexpr sf::ClockSource<Source, T>
    stamp(T raw) noexcept(std::is_nothrow_move_constructible_v<T>) {
        return sf::ClockSource<Source, T>{std::move(raw)};
    }

    template <ClockSource_v Source>
        requires ClockBacked<Source>
    friend struct ::fixy::time::ClockReader;

    template <TscMode Mode, typename PinT>
        requires(Mode != TscMode::NotAllowed) && IsSingletonCpuPin<PinT>
    friend struct ::fixy::time::TscReader;

    friend struct ::fixy::time::PtpClockReader;
};
}  // namespace detail

// A reader belongs to the thread that minted it, so it states thread_bound{}
// of foundation/Transfer.h.  The read of a clamped reader writes its floor
// with a plain store, so two threads do not read one reader through a
// reference to const either, and the reader states not_shareable{}.  The
// doors of a thread thus refuse a body that captures a reader, and each
// thread mints its own.
template <ClockSource_v Source>
    requires ClockBacked<Source>
struct[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] ClockReader final {
    using result_type = sf::ClockSource<Source, std::uint64_t>;
    static constexpr ClockSource_v source = Source;
    static constexpr bool is_clamped = is_non_decreasing(Source);

    // A read that fails, or that returns a value the stamp cannot hold,
    // gives an error and no reading.  The floor of a clamped reader does
    // not move on a failed read.  The read takes the bare tag of Nondet, so
    // a reader that a reference takes into a body whose context holds no
    // Nondet does not read there.  The arm of a reading advances the floor of
    // a clamped reader, so the read is a match and not a map.
    [[nodiscard]] ::foundation::core::Result<result_type, ::foundation::os::Errno>
    read(eff::cap::Nondet) const noexcept {
        using Reading = ::foundation::core::Result<result_type, ::foundation::os::Errno>;
        return detail::read_clock_nanos(key_, clockid_for(Source))
            .match(
                [this](std::uint64_t raw) noexcept -> Reading {
                    if constexpr (is_clamped) {
                        return detail::clock_stamp_access::stamp<Source>(clamp_non_decreasing(last_, raw));
                    } else {
                        return detail::clock_stamp_access::stamp<Source>(raw);
                    }
                },
                [](::foundation::os::Errno error) noexcept -> Reading { return ::foundation::core::err(error); });
    }

    // The CPU time of one thread of the calling process, in nanoseconds: the
    // clock that pthread_getcpuclockid() names (detail::thread_cpu_clockid_of).
    // The kernel reads it with task_sched_runtime(), which adds the current
    // slice of a thread that runs.  So a thread that spins on a core with no
    // tick reads its CPU time up to the read.  The first number of the
    // schedstat file of a thread in procfs moves only at a tick or at a
    // switch, so on a nohz_full core it can be late by up to 1 s.
    //
    // The kernel refuses with EINVAL the thread of another process and a
    // thread that exited.  It reads the calling thread for the id 0, and an id
    // from detail::thread_cpuclock_ids up does not decode back.  So the read
    // refuses these two with EINVAL and reads no clock.  The read of the
    // thread of the reader itself reads the same clock as read().  A thread
    // CPU clock is not clamped, so a reading here moves no floor.
    [[nodiscard]] ::foundation::core::Result<result_type, ::foundation::os::Errno>
    read_of(eff::cap::Nondet, ::fixy::process::ThreadId thread) const noexcept
        requires(Source == ClockSource_v::ThreadCpu)
    {
        using Reading = ::foundation::core::Result<result_type, ::foundation::os::Errno>;
        const auto number = static_cast<std::uint32_t>(thread);
        if (number == 0 || number >= detail::thread_cpuclock_ids) {
            return ::foundation::core::err(::foundation::os::Errno::einval);
        }
        return detail::read_clock_nanos(key_, detail::thread_cpu_clockid_of(number))
            .match([](std::uint64_t raw) noexcept -> Reading { return detail::clock_stamp_access::stamp<Source>(raw); },
                   [](::foundation::os::Errno error) noexcept -> Reading { return ::foundation::core::err(error); });
    }

    // The reader stays in the frame that minted it.  The gate of the mint
    // says that the frame is off the replay-bound foreground path, and a
    // copy or a move could carry the reader onto that path.
    ClockReader(const ClockReader&) = delete("a clock reader stays in the frame whose context the mint read");
    ClockReader(ClockReader&&) = delete("a clock reader stays in the frame whose context the mint read");
    ClockReader& operator=(const ClockReader&) = delete("a clock reader is not assignable");
    ClockReader& operator=(ClockReader&&) = delete("a clock reader is not assignable");
    ~ClockReader() = default;

private:
    // One door.  The mint's requires-clause is the whole gate, and the
    // mint is the only friend, so a reader cannot be built anywhere the
    // evidence of being off the replay path was not checked.
    constexpr explicit ClockReader(ClockReadKey key) noexcept : last_{make_clamp_state()}, key_{key} {}

    template <ClockSource_v S, eff::IsCtx Ctx>
        requires CtxFitsClockReaderMint<Ctx, S>
    friend constexpr ClockReader<S> mint_clock_reader(Ctx const&) noexcept;

    // The floor of every value this reader has returned.  Advancing it is
    // the read's own bookkeeping, which is why it is mutable behind a
    // const read.  Only the thread of the reader reads and writes it, so it
    // is a plain Monotonic.  An unclamped reader carries nothing.
    struct NoClamp final {};
    using clamp_state = std::conditional_t<is_clamped, sf::Monotonic<std::uint64_t>, NoClamp>;

    static constexpr clamp_state make_clamp_state() noexcept {
        if constexpr (is_clamped) {
            return sf::mint_monotonic<std::uint64_t>(0);
        } else {
            return NoClamp{};
        }
    }

    mutable clamp_state last_;
    // The key of the read of the clock, which the mint took from its context.
    [[no_unique_address]] ClockReadKey key_;
    // No byte route builds a reader, so a reader exists only in a frame
    // whose context the mint read.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The clamped, gated monotonic reader.
using MonotonicClock = ClockReader<ClockSource_v::Monotonic>;

template <typename Ctx, TscMode Mode, typename PinT>
concept CtxFitsTscReaderMint =
    CtxFitsMonotonicClock<Ctx> && (Mode != TscMode::NotAllowed) && IsOwnedExplicitSingletonPin<PinT>;

// The reader owns the pin proof for its whole lifetime, so the pin cannot be
// released while a read is still possible.
//
// The counter belongs to one core, and the pin to one thread.  So each
// read asks the pin whether it is in force on the calling thread, and
// gives an error and no reading when it is not.  A reader that a
// reference or a move took to another thread, and a reader whose thread
// pinned again, read nothing.  The check is one load of a thread-local
// value and one comparison.  It is not on the foreground path, because
// the mint refuses a foreground context.
template <TscMode Mode, typename PinT>
    requires(Mode != TscMode::NotAllowed) && IsSingletonCpuPin<PinT>
struct TscReader final {
    using result_type = std::conditional_t<Mode == TscMode::SerializedPinned, sf::TscSerializedBytes<std::uint64_t>,
                                           sf::TscBytes<std::uint64_t>>;
    static constexpr TscMode mode = Mode;

    TscReader(const TscReader&) = delete("a TSC reader owns its pin proof, and a pin claim is never held two times");
    TscReader& operator=(const TscReader&) = delete("a TSC reader owns its pin proof");
    TscReader(TscReader&&) noexcept = default;
    TscReader& operator=(TscReader&&) noexcept = default;
    ~TscReader() = default;

    // The read takes the bare tag of Nondet, as the read of a clock reader
    // does.
    [[nodiscard]] ::foundation::core::Result<result_type, ::foundation::os::Errno>
    read(eff::cap::Nondet) const noexcept {
        if (!pin_.is_in_force()) [[unlikely]] {
            return ::foundation::core::err(::foundation::os::Errno::eperm);
        }
        if constexpr (Mode == TscMode::SerializedPinned) {
            return detail::clock_stamp_access::stamp<result_type::source>(detail::read_raw_tsc_serialized());
        } else {
            return detail::clock_stamp_access::stamp<result_type::source>(detail::read_raw_tsc());
        }
    }

    [[nodiscard]] PinT const& pin() const& noexcept { return pin_; }

private:
    // One door.  The mint checks that the pin is in force on the calling
    // thread, and then gives the pin to this constructor.  The mint is
    // the only friend.
    explicit constexpr TscReader(PinT&& pin) noexcept : pin_{std::move(pin)} {}

    template <TscMode FriendMode, eff::IsCtx FriendCtx, typename FriendPinT>
        requires CtxFitsTscReaderMint<FriendCtx, FriendMode, FriendPinT>
    friend auto mint_tsc_reader(FriendCtx const&, FriendPinT&&) noexcept
        -> ::foundation::core::Result<TscReader<FriendMode, std::remove_cvref_t<FriendPinT>>, ::foundation::os::Errno>;

    PinT pin_;
};

// A PTP hardware clock sits behind an open /dev/ptpN descriptor, and the
// open is a file system call that can hold the caller.  The mint needs
// the monotonic-clock gate, which keeps a clock read off the
// replay-bound foreground path.  It also admits the calls of the device: the
// open, the read of the type of the node, and the query of the
// capabilities, whose key the reader holds.
template <typename Ctx>
concept CtxFitsPtpClockReaderMint =
    CtxFitsMonotonicClock<Ctx> && CtxAdmitsClockRead<Ctx>
    && ::fixy::fs::CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat,
                                   ::fixy::atom::syscall::SyscallId::statx, ::fixy::atom::syscall::SyscallId::ioctl>;

// The reader of no device is for a test of the code that holds a reader, on
// a host with no /dev/ptpN.  So only a context that owns the Test capability
// gets one.  Each reader holds the key of a clock read, so the context also
// admits the row of clock_gettime.
template <typename Ctx>
concept CtxFitsEmptyPtpClockReaderMint = eff::CtxOwnsCapability<Ctx, eff::Effect::Test> && CtxAdmitsClockRead<Ctx>;

// The index of a /dev/ptpN device.  The kernel numbers PTP clocks from
// zero, and the bound keeps the device path in the fixed buffer that the
// mint builds it in.
using PtpDeviceIndex = sf::Capped<std::uint16_t{255}, std::uint16_t>;

// The capabilities of a PTP hardware clock, as PTP_CLOCK_GETCAPS2 reports
// them.  The reader reads the struct of the kernel and gives this one, so a
// caller names no type of the kernel.  The six counts come first and the
// three flags after them, and a named byte fills the last word, so the
// struct has no padding.
struct PtpClockCaps {
    std::int32_t max_adjustment_ppb = 0;
    std::int32_t alarms = 0;
    std::int32_t external_timestamp_channels = 0;
    std::int32_t periodic_outputs = 0;
    std::int32_t pins = 0;
    std::int32_t max_phase_adjustment_ns = 0;
    bool pps = false;
    bool cross_timestamping = false;
    bool adjust_phase = false;
    std::uint8_t pad = 0;
};

namespace detail {

// The capabilities of the PTP hardware clock behind the /dev/ptpN descriptor
// descriptor (the ioctl PTP_CLOCK_GETCAPS2), or the error of the query.  The
// body is in src/fixy/os/Time.cpp, the one includer of <linux/ptp_clock.h>.
// PtpClockReader::caps is its caller.
[[nodiscard]] ::foundation::core::Result<PtpClockCaps, ::foundation::os::Errno>
read_ptp_caps_(::fixy::fs::DeviceQueryKey key, int descriptor) noexcept;

}  // namespace detail

// The rights of a PTP clock device: the read of its time, and the family of
// the PTP ioctls.
inline constexpr ::fixy::os::RightSet ptp_clock_rights = ::fixy::os::RightSet::read | ::fixy::os::RightSet::ioctl_ptp;

// The handle of a /dev/ptpN device.
using PtpClockHandle = ::fixy::os::Handle<::fixy::os::kind::PtpClock, ptp_clock_rights>;

// The reader of one PTP hardware clock.  It owns the handle of the
// device.  The clock id that it reads through then names a descriptor
// that is still open.  A move takes the descriptor, and each call of the
// reader that the move emptied gives ebadf.
//
// The reader clamps no read.  The servo that disciplines a PHC can step
// it.  For that reason is_non_decreasing(PtpHwClock) is false, and a floor
// here invents an order that the clock does not have.  A read that fails,
// or that returns a value the stamp cannot hold, gives an error and no
// reading.
struct PtpClockReader final {
    using result_type = sf::PtpHwClockBytes<std::uint64_t>;
    static constexpr ClockSource_v source = ClockSource_v::PtpHwClock;
    static constexpr bool is_clamped = is_non_decreasing(ClockSource_v::PtpHwClock);
    static_assert(!is_clamped, "a clock that can step must not have a floor, because the floor invents an order");

    PtpClockReader(const PtpClockReader&) =
        delete("the reader owns its device descriptor, and a copy closes it two times");
    PtpClockReader& operator=(const PtpClockReader&) = delete("the reader owns its device descriptor");
    PtpClockReader(PtpClockReader&&) noexcept = default;
    PtpClockReader& operator=(PtpClockReader&&) noexcept = default;
    ~PtpClockReader() = default;

    // The read takes the bare tag of Nondet, as the read of a clock reader
    // does.
    [[nodiscard]] ::foundation::core::Result<result_type, ::foundation::os::Errno>
    read(eff::cap::Nondet) const noexcept {
        CRUCIBLE_TRY(device,
                     ::foundation::os::OpenNumber::admit(::fixy::os::detail::HandleDoor::owned_descriptor_of(device_)));
        return detail::read_ptp_clock_nanos(key_, device).map([](std::uint64_t nanos) noexcept {
            return detail::clock_stamp_access::stamp<ClockSource_v::PtpHwClock>(nanos);
        });
    }

    // The capabilities of the clock, as PTP_CLOCK_GETCAPS2 reports them, or
    // the error of a failed query.  The reader owns the descriptor, so the
    // query names a device that is still open.  A reader that a move emptied
    // gives ebadf and makes no query.
    [[nodiscard]] ::foundation::core::Result<PtpClockCaps, ::foundation::os::Errno> caps() const noexcept {
        using Caps = ::foundation::core::Result<PtpClockCaps, ::foundation::os::Errno>;
        if (!device_.is_open()) [[unlikely]] {
            return ::foundation::core::err(::foundation::os::Errno::ebadf);
        }
        int const descriptor = ::fixy::os::detail::HandleDoor::owned_descriptor_of(device_);
        return caps_key_.match(
            [descriptor](::fixy::fs::DeviceQueryKey const& caps_key) noexcept -> Caps {
                return detail::read_ptp_caps_(caps_key, descriptor);
            },
            [] noexcept -> Caps { return ::foundation::core::err(::foundation::os::Errno::ebadf); });
    }

private:
    // One door.  PtpDeviceDoor opens the device and gives its handle to
    // this constructor.  The door is the only friend.  A Result of a reader
    // needs the complete class, so the door, which comes after the class,
    // builds the reader.
    PtpClockReader(PtpClockHandle device, ClockReadKey key,
                   ::foundation::core::Option<::fixy::fs::DeviceQueryKey> caps_key) noexcept
        : device_{std::move(device)}, key_{key}, caps_key_{caps_key} {}

    friend class PtpDeviceDoor;

    PtpClockHandle device_;
    // The key of the read of the clock, which the mint took from its context.
    [[no_unique_address]] ClockReadKey key_;
    // The key of the query of the capabilities, which the mint of a device
    // took from its context.  The reader of no device holds none.
    ::foundation::core::Option<::fixy::fs::DeviceQueryKey> caps_key_{};
};

// The door to the open of a /dev/ptpN node.  No object of it exists.  Its
// members are private, and its friends are mint_ptp_clock_reader and
// mint_empty_ptp_clock_reader.  A Handle and PtpClockReader befriend this
// class, so a descriptor of a PTP device and its reader come only from
// that mint, after its gate.  The door builds the device path from the index
// itself, so a caller cannot point it at a file that is not a PTP device
// node.
class PtpDeviceDoor final : ::foundation::NoObject<PtpDeviceDoor> {
    template <eff::IsCtx Ctx>
        requires CtxFitsPtpClockReaderMint<Ctx>
    friend ::foundation::core::Result<PtpClockReader, ::foundation::os::Errno>
    mint_ptp_clock_reader(Ctx const&, PtpDeviceIndex) noexcept;

    template <eff::IsCtx Ctx>
        requires CtxFitsEmptyPtpClockReaderMint<Ctx>
    friend PtpClockReader mint_empty_ptp_clock_reader(Ctx const&) noexcept;

    // The reader of the empty handle, which names no device.
    [[nodiscard]] static PtpClockReader empty_(ClockReadKey key) noexcept {
        return PtpClockReader{PtpClockHandle{}, key, ::foundation::core::none};
    }

    // Opens /dev/ptpN read-only and gives the reader that owns its
    // descriptor, or the error of a failed open.  A node that is no character
    // device gives eftype.
    [[nodiscard]] static ::foundation::core::Result<PtpClockReader, ::foundation::os::Errno>
    open_(PtpDeviceIndex index, ClockReadKey key,
          ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat, ::fixy::atom::syscall::SyscallId::statx,
                              ::fixy::atom::syscall::SyscallId::ioctl> open_keys) noexcept {
        // "/dev/ptp", a maximum of three digits for an index of 255 or
        // less, and the null at the end: 12 bytes, in a buffer of 16.
        std::array<char, 16> path{'/', 'd', 'e', 'v', '/', 'p', 't', 'p'};
        std::size_t length = 8;
        constexpr std::size_t kIndexDigits = 3;
        std::array<char, kIndexDigits> digits{};
        std::size_t digit_count = 0;
        std::uint16_t remaining = index.value();
        // The cap of the index gives at most three digits, so the second
        // test never stops the loop early.  It states the bound of the count
        // to the compiler, which the trap checks of a Release build otherwise
        // hide from the copy below.
        do {
            digits[digit_count++] = static_cast<char>('0' + remaining % 10u);
            remaining = static_cast<std::uint16_t>(remaining / 10u);
        } while (remaining != 0 && digit_count < kIndexDigits);
        while (digit_count > 0) {
            path[length++] = digits[--digit_count];
        }
        path[length] = '\0';

        return ::fixy::fs::detail::OpenedDescriptorDoor::admit<::fixy::fs::OpenedType::character_device>(
            open_keys.key<::fixy::atom::syscall::SyscallId::statx>(),
            ::fixy::fs::detail::open_descriptor_(open_keys.key<::fixy::atom::syscall::SyscallId::openat>(), path.data(),
                                                 ::foundation::os::kOpenReadOnly | ::foundation::os::kOpenCloseOnExec,
                                                 0),
            [key, caps_key = open_keys.key<::fixy::atom::syscall::SyscallId::ioctl>()](
                ::fixy::fs::OpenedDescriptor<::fixy::fs::OpenedType::character_device> descriptor) noexcept {
                return PtpClockReader{PtpClockHandle{std::move(descriptor)}, key,
                                      ::foundation::core::Option<::fixy::fs::DeviceQueryKey>::some(caps_key)};
            });
    }
};

// The largest bound a sleeper takes.  A deadline is the time of the
// monotonic clock plus the sleep, in nanoseconds.  The nanosecond field
// of the clock is below one second, so the sum fits in 64 bits for each
// bound up to 2^62.
inline constexpr std::uint64_t max_bounded_sleep_nanos = std::uint64_t{1} << 62;

template <std::uint64_t MaxNanos>
concept IsSleepBound = (MaxNanos > 0) && (MaxNanos <= max_bounded_sleep_nanos);

// The gate states the bound of the sleeper as well, so the concept is the
// whole rule of the mint.  A call with a bound out of range is a refused
// candidate: the return type BoundedSleeper<MaxNanos> fails its own
// constraint first.  The mint also mints the keys of the read of the clock
// and of the sleep from the context, so the row of the context admits the
// rows of clock_gettime and clock_nanosleep: Block and Nondet.
template <typename Ctx, std::uint64_t MaxNanos>
concept CtxFitsBoundedSleepMint =
    eff::CtxOwnsCapability<Ctx, eff::Effect::Block> && CtxAdmitsClockRead<Ctx>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::clock_nanosleep, Ctx> && IsSleepBound<MaxNanos>;

// The right to block the calling thread for at most MaxNanos in one call.
//
// The sleeper comes only from mint_bounded_sleep, whose gate asks for a
// context that owns Block.  Its constructor is private and the mint is
// the only friend.  It is neither copyable nor movable, so it stays in
// the frame whose context the gate read, and a thread that owns no Block
// does not get it by a copy or a move.
//
// The door of fixy/os/MonotonicClock.h sleeps to a deadline on the
// monotonic clock.  So a signal does not shorten the sleep, and a restart
// does not add the time already slept.  A failure gives its error, and the
// caller must look at it.
template <std::uint64_t MaxNanos>
    requires IsSleepBound<MaxNanos>
struct BoundedSleeper final {
    static constexpr std::uint64_t max_nanos = MaxNanos;

    BoundedSleeper(const BoundedSleeper&) = delete("a sleeper stays in the frame whose context the mint read");
    BoundedSleeper(BoundedSleeper&&) = delete("a sleeper stays in the frame whose context the mint read");
    BoundedSleeper& operator=(const BoundedSleeper&) = delete("a sleeper is not assignable");
    BoundedSleeper& operator=(BoundedSleeper&&) = delete("a sleeper is not assignable");
    ~BoundedSleeper() = default;

    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    sleep_for(std::uint64_t nanos) const noexcept {
        CRUCIBLE_PRE(nanos <= MaxNanos);
        return detail::sleep_monotonic_(keys_, nanos);
    }

private:
    // The keys of the read of the clock and of the sleep, which the mint took
    // from its context.
    [[no_unique_address]] ClockWaitKeys keys_;
    // No byte route builds a sleeper, so a thread that owns no Block does
    // not get one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit BoundedSleeper(ClockWaitKeys keys) noexcept : keys_{keys} {}

    template <std::uint64_t FriendMaxNanos, eff::IsCtx FriendCtx>
        requires CtxFitsBoundedSleepMint<FriendCtx, FriendMaxNanos>
    friend constexpr auto mint_bounded_sleep(FriendCtx const&) noexcept -> BoundedSleeper<FriendMaxNanos>;
};

template <ClockSource_v Source, eff::IsCtx Ctx>
    requires CtxFitsClockReaderMint<Ctx, Source>
[[nodiscard]] constexpr ClockReader<Source> mint_clock_reader(Ctx const& ctx) noexcept {
    return ClockReader<Source>{::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(ctx)};
}

// Gives a reader that owns the pin, or Errno::eperm when the pin is not in
// force on the calling thread.  A pin that another thread earned, and a
// pin whose thread pinned again, are refused.
template <TscMode Mode, eff::IsCtx Ctx, typename PinT>
    requires CtxFitsTscReaderMint<Ctx, Mode, PinT>
[[nodiscard]] ::foundation::core::Result<TscReader<Mode, std::remove_cvref_t<PinT>>, ::foundation::os::Errno>
mint_tsc_reader(Ctx const&, PinT&& pin) noexcept {
    if (!pin.is_in_force()) [[unlikely]] {
        return ::foundation::core::err(::foundation::os::Errno::eperm);
    }
    return TscReader<Mode, std::remove_cvref_t<PinT>>{std::forward<PinT>(pin)};
}

template <std::uint64_t MaxNanos, eff::IsCtx Ctx>
    requires CtxFitsBoundedSleepMint<Ctx, MaxNanos>
[[nodiscard]] constexpr BoundedSleeper<MaxNanos> mint_bounded_sleep(Ctx const& ctx) noexcept {
    return BoundedSleeper<MaxNanos>{
        ClockWaitKeys{.read = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(ctx),
                      .sleep = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_nanosleep>(ctx)}};
}

// Opens /dev/ptpN read-only through PtpDeviceDoor and returns its reader,
// or the error of a failed open.
template <eff::IsCtx Ctx>
    requires CtxFitsPtpClockReaderMint<Ctx>
[[nodiscard]] ::foundation::core::Result<PtpClockReader, ::foundation::os::Errno>
mint_ptp_clock_reader(Ctx const& ctx, PtpDeviceIndex index) noexcept {
    return PtpDeviceDoor::open_(
        index, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(ctx),
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat, ::fixy::atom::syscall::SyscallId::statx,
                                ::fixy::atom::syscall::SyscallId::ioctl>(ctx));
}

// The reader of no device.  It is the state of a reader that a move emptied:
// each call gives ebadf and makes no system call.  A test of the code that
// holds a reader takes it on a host with no /dev/ptpN.
template <eff::IsCtx Ctx>
    requires CtxFitsEmptyPtpClockReaderMint<Ctx>
[[nodiscard]] PtpClockReader mint_empty_ptp_clock_reader(Ctx const& ctx) noexcept {
    return PtpDeviceDoor::empty_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::clock_gettime>(ctx));
}

}  // namespace fixy::time
