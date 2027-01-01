#pragma once

// The FP control door of the base.  It is the only code of the base that
// reads or writes the floating-point control register of a thread: MXCSR on
// x86_64, FPCR on aarch64.
//
// Register
//   x86_64, MXCSR (32 bits):
//     bits 0-5    the sticky exception flags (IE DE ZE OE UE PE)
//     bit 6       DAZ, a subnormal input reads as zero
//     bits 7-12   the exception masks, each set at process start
//     bits 13-14  RC, the rounding: 00 nearest, 01 down, 10 up, 11 toward zero
//     bit 15      FTZ, a subnormal result is zero
//   aarch64, FPCR (64 bits, the high half is reserved and zero):
//     bit 19      FZ16, the flush of half precision
//     bits 8-12, 15  the traps of the exceptions, each clear at process start
//     bits 22-23  RMode: 00 nearest, 01 up, 10 down, 11 toward zero
//     bit 24      FZ, the flush of subnormal inputs and results of single and
//                 double precision, while FPCR.AH is zero
//   The exception flags of aarch64 are in FPSR, not in FPCR.
//
// Encoding
//   FpControlWord::with_mode puts a mode into a word.  It also masks each
//   exception: it sets the masks of x86_64 and clears the traps of aarch64.
//   It keeps each other bit, apart from two.  On x86_64 it clears the sticky
//   flags.  On aarch64 it clears FZ16, because a half result is never flushed
//   on x86_64 either (the F16C conversions ignore FTZ and DAZ).  On aarch64
//   without FEAT_AFP one bit, FZ, flushes the inputs and the results.  So a
//   mode whose two flush settings differ has no word there, and
//   is_encodable_fp_mode is false for it.  FpControlWord::mode reads the three
//   settings back, so a compare of two modes ignores the sticky flags, the
//   masks and each other bit.
//
// Scope
//   FpScope<Mode> sets the register of the calling thread to Mode for its
//   life, and it writes back the word of before at its end.  Only the frame
//   door with_fp_scope opens a scope, and it ends the scope when its body
//   returns.  So scopes nest by calls, and no reference to a scope leaves its
//   frame.  A scope is a frame of the register (FpRegisterFrame), which holds
//   the one write of the control of the base as a private member.
//   Each scope takes a new epoch, which is unique in the process, and the
//   thread keeps the epoch of its innermost scope in a thread-local slot.  So
//   the compare is_innermost_fp_scope(epoch) tells that the calling thread is
//   the thread of the scope and that no inner scope of another mode is open.
//   A kernel context holds the address of the scope that it came from
//   (foundation/effects/Ctx.h).  A write from outside the base, such as an op
//   of PyTorch or fesetround of the C library, leaves each epoch as it was.
//   So a door that runs base code after foreign code reads the register one
//   time (FpScope::require_register_mode), and a kernel reads it at no call.
//
// Jobs of other threads
//   A thread that gives a job to another thread gives the control of its
//   register with it, and the other thread runs the job in that control.  So
//   the thread that runs a job changes no bit of its result.  A worker of a
//   pool does both parts (fixy/concurrent/WorkerPool.h).  A job can come from
//   each thread and with each mode, so its control is a value and not a type.
//     - The giver holds a FpThreadControl, which reads the register one time
//       and keeps the control with the epoch of the innermost frame.  Each
//       later job costs one compare of the epoch, until a scope starts or ends
//       on the thread.
//     - The taker calls run_in_fp_control, which reads the register at each
//       job.  When the control differs, the job runs in a frame of the register
//       with an epoch of its own, as a scope does.  So no kernel context of the
//       taker passes in the job.
//   A foreign write of the register changes no epoch.  The FpThreadControl of
//   a caller of a pool lives for one run, and it reads the register at the
//   start of the run.  So the jobs of a run have the mode that a foreign write
//   before the run set, such as torch.set_flush_denormal(True).  Only a foreign
//   write inside a run stays unseen, and the test builds end the process for
//   it.
//
// Exceptions
//   No exception traps in a scope, also when the caller unmasked it.  An
//   operation of the base can raise the invalid flag in the form of one level
//   and not in the form of another, so a trap would let the level decide
//   whether the process lives.  The end of the scope gives the masks of the
//   caller back.  A scope that wrote the register also gives the sticky flags
//   of x86_64 back, so the flags that its body raised are gone.  A scope that
//   wrote nothing leaves them.  So a caller reads no flag after a scope.
//
// Cost
//   A write of MXCSR can serialize the FP pipeline, so a scope writes the
//   register only when the control of the register differs from the control of
//   its word.  Its end reads the register one time, and writes it only when the
//   control differs from the word of before.  A scope also makes two calls (the
//   order).  bench/bench_fp_control.cpp measures one read, and a scope that
//   writes nothing and a scope that writes two times.
//
// Order
//   The register is a state of the thread that GCC does not model.  An FP
//   operation on registers has no dependence on a write of the register, also
//   with -frounding-math.  So GCC can move an operation across a write, and it
//   can use the result of one operation for an equal one on the other side of
//   a write.  Two calls that GCC does not see into (noipa) stop both:
//     - The caller calls with_fp_scope, which holds the two writes and no FP
//       operation.  So each operation of the caller runs before the first
//       write or after the second one, in the mode of the caller.
//     - with_fp_scope calls the body in a function of its own.  So each
//       operation of the body runs between the two writes, in Mode.
//   GCC still moves and merges the operations on one side of a call, which all
//   run in one mode.  The body reads its operands through its captures, and
//   its result leaves as a value, with no FP operation on the way.  A kernel of
//   run_kernel (foundation/effects/Ctx.h) runs inside such a body, so it needs
//   no call of its own.
//
//   GCC folds an operation on constants also under -frounding-math when its
//   result is exact.  The fold gives the result of the nearest rounding with
//   no flush.  An exact result is the same in each mode, apart from two cases:
//     - Under a flush, 0x1p-100F * 0x1p-40F folds to the subnormal value
//       0x1p-140F.  The operation at run time gives zero.
//     - Under the downward rounding, 1.0F - 1.0F folds to +0.  The operation
//       at run time gives -0.
//   A body of kFpModeIeee has neither case.  For another mode, the caller gives
//   each operand through a parameter or a capture, so the body reads its value
//   at run time.  A literal in the body folds, and so does a constexpr value
//   that the body names.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  It needs no
// system header: each access is a builtin or one instruction.

#include <foundation/IdBatch.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/TypeWalk.h>

#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation::os {

namespace detail {

#if defined(__x86_64__)
inline constexpr std::uint64_t kMxcsrFlags = 0x3F;
inline constexpr std::uint64_t kMxcsrDaz = std::uint64_t{1} << 6;
inline constexpr std::uint64_t kMxcsrMasks = std::uint64_t{0x3F} << 7;
inline constexpr std::uint64_t kMxcsrRoundingShift = 13;
inline constexpr std::uint64_t kMxcsrRounding = std::uint64_t{3} << kMxcsrRoundingShift;
inline constexpr std::uint64_t kMxcsrFtz = std::uint64_t{1} << 15;
#elif defined(__aarch64__)
inline constexpr std::uint64_t kFpcrFz16 = std::uint64_t{1} << 19;
inline constexpr std::uint64_t kFpcrRoundingShift = 22;
inline constexpr std::uint64_t kFpcrRounding = std::uint64_t{3} << kFpcrRoundingShift;
inline constexpr std::uint64_t kFpcrFz = std::uint64_t{1} << 24;
inline constexpr std::uint64_t kFpcrTraps = (std::uint64_t{0x1F} << 8) | (std::uint64_t{1} << 15);
#else
#error "foundation/os/FpControl.h: the FP control door covers x86_64 and aarch64 only."
#endif

// The two bits of the rounding field for a mode, and the mode of two bits.
// The two targets order the directions differently.
[[nodiscard]] constexpr std::uint64_t rounding_bits_of(core::RoundingMode rounding) noexcept {
#if defined(__x86_64__)
    switch (rounding) {
        case core::RoundingMode::RN:
            return 0;
        case core::RoundingMode::RM:
            return 1;
        case core::RoundingMode::RP:
            return 2;
        case core::RoundingMode::RZ:
            return 3;
        default:
            return 0;
    }
#else
    switch (rounding) {
        case core::RoundingMode::RN:
            return 0;
        case core::RoundingMode::RP:
            return 1;
        case core::RoundingMode::RM:
            return 2;
        case core::RoundingMode::RZ:
            return 3;
        default:
            return 0;
    }
#endif
}

[[nodiscard]] constexpr core::RoundingMode rounding_of_bits(std::uint64_t bits) noexcept {
#if defined(__x86_64__)
    constexpr core::RoundingMode order[] = {core::RoundingMode::RN, core::RoundingMode::RM, core::RoundingMode::RP,
                                            core::RoundingMode::RZ};
#else
    constexpr core::RoundingMode order[] = {core::RoundingMode::RN, core::RoundingMode::RP, core::RoundingMode::RM,
                                            core::RoundingMode::RZ};
#endif
    return order[bits & 3];
}

}  // namespace detail

// True when the register of this target has a word for the mode.  x86_64
// has one for each mode.  aarch64 without FEAT_AFP has one bit for the two
// flush settings, so they must agree there.
[[nodiscard]] constexpr bool is_encodable_fp_mode(core::FpMode mode) noexcept {
#if defined(__x86_64__)
    static_cast<void>(mode);
    return true;
#else
    return (mode.ftz == core::FpFtz::FlushToZero) == (mode.denormal_input == core::FpDenormalInput::DenormalsAreZero);
#endif
}

template <core::FpMode Mode>
concept EncodableFpMode = is_encodable_fp_mode(Mode);

// The word of the FP control register of one thread.  A word comes from a
// read of the register or from a word and a mode, never from free bits.
// The copy is user-provided, so the word is not trivially copyable, and
// std::bit_cast does not build one from free bits.
class FpControlWord {
public:
    constexpr FpControlWord(FpControlWord const& other) noexcept : bits_{other.bits_} {}
    constexpr FpControlWord& operator=(FpControlWord const& other) noexcept {
        bits_ = other.bits_;
        return *this;
    }
    ~FpControlWord() = default;

    // The word of the calling thread.
    [[nodiscard]] CRUCIBLE_INLINE static FpControlWord read() noexcept {
#if defined(__x86_64__)
        return FpControlWord{std::uint64_t{__builtin_ia32_stmxcsr()}};
#else
        std::uint64_t value = 0;
        asm volatile("mrs %0, fpcr" : "=r"(value));
        return FpControlWord{value};
#endif
    }

    // The word of the calling thread with no sticky flag, which another thread
    // takes over (the jobs of other threads).
    [[nodiscard]] CRUCIBLE_INLINE static FpControlWord read_control() noexcept {
#if defined(__x86_64__)
        return FpControlWord{read().bits_ & ~detail::kMxcsrFlags};
#else
        return read();
#endif
    }

    // The word of the first thread at the start of a process: the mode
    // kFpModeIeee, and no exception traps.
    [[nodiscard]] static constexpr FpControlWord at_process_start() noexcept {
#if defined(__x86_64__)
        return FpControlWord{detail::kMxcsrMasks};
#else
        return FpControlWord{std::uint64_t{0}};
#endif
    }

    // This word with the three settings of MODE and with no exception that
    // traps (the encoding).  The register of this target has a word for the
    // mode (is_encodable_fp_mode).
    [[nodiscard]] constexpr FpControlWord with_mode(core::FpMode mode) const noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_encodable_fp_mode(mode));
#if defined(__x86_64__)
        std::uint64_t bits =
            bits_ & ~(detail::kMxcsrFlags | detail::kMxcsrDaz | detail::kMxcsrRounding | detail::kMxcsrFtz);
        bits |= detail::kMxcsrMasks;
        bits |= detail::rounding_bits_of(mode.rounding) << detail::kMxcsrRoundingShift;
        if (mode.ftz == core::FpFtz::FlushToZero) bits |= detail::kMxcsrFtz;
        if (mode.denormal_input == core::FpDenormalInput::DenormalsAreZero) bits |= detail::kMxcsrDaz;
#else
        std::uint64_t bits =
            bits_ & ~(detail::kFpcrFz16 | detail::kFpcrRounding | detail::kFpcrFz | detail::kFpcrTraps);
        bits |= detail::rounding_bits_of(mode.rounding) << detail::kFpcrRoundingShift;
        if (mode.ftz == core::FpFtz::FlushToZero) bits |= detail::kFpcrFz;
#endif
        return FpControlWord{bits};
    }

    // The three settings of this word.
    [[nodiscard]] constexpr core::FpMode mode() const noexcept {
#if defined(__x86_64__)
        return core::FpMode{
            .rounding = detail::rounding_of_bits(bits_ >> detail::kMxcsrRoundingShift),
            .ftz = (bits_ & detail::kMxcsrFtz) != 0 ? core::FpFtz::FlushToZero : core::FpFtz::PreserveSubnormals,
            .denormal_input = (bits_ & detail::kMxcsrDaz) != 0 ? core::FpDenormalInput::DenormalsAreZero
                                                               : core::FpDenormalInput::HonorDenormals,
        };
#else
        bool const is_flushed = (bits_ & detail::kFpcrFz) != 0;
        return core::FpMode{
            .rounding = detail::rounding_of_bits(bits_ >> detail::kFpcrRoundingShift),
            .ftz = is_flushed ? core::FpFtz::FlushToZero : core::FpFtz::PreserveSubnormals,
            .denormal_input =
                is_flushed ? core::FpDenormalInput::DenormalsAreZero : core::FpDenormalInput::HonorDenormals,
        };
#endif
    }

    // The bits of the register, for a report.
    [[nodiscard]] constexpr std::uint64_t bits() const noexcept { return bits_; }

    // True when the two words agree in each bit apart from the sticky
    // exception flags of x86_64, which an FP operation sets.  FPCR of aarch64
    // holds no such flag, so there each bit counts.
    [[nodiscard]] constexpr bool has_same_control(FpControlWord const& other) const noexcept {
#if defined(__x86_64__)
        return (bits_ & ~detail::kMxcsrFlags) == (other.bits_ & ~detail::kMxcsrFlags);
#else
        return bits_ == other.bits_;
#endif
    }

    [[nodiscard]] friend constexpr bool operator==(FpControlWord, FpControlWord) noexcept = default;

private:
    explicit constexpr FpControlWord(std::uint64_t bits) noexcept : bits_{bits} {}

    std::uint64_t bits_ = 0;
};

namespace detail {

// The epoch of the innermost FP scope of the calling thread, or zero when
// the thread holds no scope.  One slot for each thread of the process.  The
// initial-exec model makes each access one load relative to the thread
// pointer.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local std::uint64_t fp_scope_epoch_of_thread = 0;

// The source of the epochs: a domain of ids of the process
// (foundation/IdBatch.h), in a batch for each thread slot.  Each scope of the
// process takes the next id of the range of its thread, so no two scopes of
// the process share an epoch.  No id is zero, so zero names no scope.  A
// reader compares an epoch only for equality.
CRUCIBLE_PROCESS_WIDE inline constinit IdDomain const fp_scope_epochs{};

}  // namespace detail

// True when the scope of EPOCH is the innermost FP scope of the calling
// thread (the scope).
[[nodiscard]] CRUCIBLE_INLINE bool is_innermost_fp_scope(std::uint64_t epoch) noexcept {
    return epoch != 0 && detail::fp_scope_epoch_of_thread == epoch;
}

template <core::FpMode Mode>
    requires EncodableFpMode<Mode>
class FpScope;

// The body of an FP scope of Mode: it takes the scope by const reference, it
// passes the gates of a frame body (FrameGates of foundation/core/DoorGates.h),
// and it gives void or a value that borrows only from calls (BorrowsOnlyFromCalls of
// foundation/core/Choice.h).  So no reference or address of the scope leaves
// the frame, such as a kernel context of foundation/effects/Ctx.h, which holds
// the address of its scope.
template <class Body, core::FpMode Mode>
concept FpScopeBody = core::FrameGates<Body> && ::foundation::linear::LentNothrowCall<Body&, FpScope<Mode> const&>
                   && core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body&, FpScope<Mode> const&>>;

template <core::FpMode Mode, class Body>
    requires EncodableFpMode<Mode> && FpScopeBody<Body, Mode>
auto with_fp_scope(Body&& body) noexcept -> ::foundation::linear::lent_result_t<Body&, FpScope<Mode> const&>;

// The body of a run in a mode with the arguments of the caller.  The door gives
// the body no scope, so the result cannot name the scope.  The result borrows
// no part of the body, which can be a temporary (BorrowsNoPart of
// foundation/core/Choice.h).  So a borrow in the result names an object of the
// caller, such as the slots of a region that the caller gave.  The test goes by
// type: a body whose result borrows elements of a type takes each value that
// can own such an element as an argument, and not as a capture.  The body owns an
// rvalue argument, so the result borrows no part of it either
// (BorrowsNoRvalueArgument).  A closure of the base takes no such test: the tree forms
// of fixy/concurrent/ParallelTree.h take a region by a move and give it back, and a
// region borrows slots that it does not own.  No capture and no argument can keep a
// borrow of a local of the body (StoresNoBorrowOutside and LentArgument of
// foundation/core/CaptureStore.h).
template <class Body, class... Arguments>
concept FpModeBody =
    ::foundation::linear::LentNothrowCall<Body&, Arguments&&...>
    && core::BorrowsNoPart<::foundation::linear::lent_result_t<Body&, Arguments&&...>, std::remove_cvref_t<Body>>
    && core::StoresNoBorrowOutside<Body> && (core::LentArgument<Arguments> && ...)
    && (core::ClosureOfTheBase<Body>
        || core::BorrowsNoRvalueArgument<::foundation::linear::lent_result_t<Body&, Arguments&&...>, Arguments...>);

// A body of a run in a mode that can store a borrow of its own local in a capture
// or in an argument: the store twin of run_in_fp_mode binds to it.
template <class Body, class... Arguments>
concept StoringFpModeBody = ::foundation::linear::LentNothrowCall<Body&, Arguments&&...>
                         && !(core::StoresNoBorrowOutside<Body> && (core::LentArgument<Arguments> && ...));

namespace detail {

template <class Body, class... Arguments>
void run_in_frame_of_control(FpControlWord const& control, Body const& body, Arguments&... arguments) noexcept;

}  // namespace detail

// The register and the epoch of the calling thread for one frame (the scope).
// The start takes a new epoch, and it writes the register when its control
// differs from the control of the frame.  The end gives the word and the epoch
// of before back.  Only FpScope and detail::run_in_frame_of_control build a
// frame, each in a function that calls the body of the frame.
class [[nodiscard]] FpRegisterFrame {
public:
    FpRegisterFrame(FpRegisterFrame const&) = delete("a frame restores the register of one thread, one time");
    FpRegisterFrame&
    operator=(FpRegisterFrame const&) = delete("a frame restores the register of one thread, one time");

    // The frames of a thread end in the reverse order of their start, so the
    // test builds hold the order as an oracle.  The end reads the register, and
    // it writes the word of before when the register holds another control
    // (has_same_control).  So a write of foreign code in the frame ends with
    // the frame, also when the start wrote nothing.  When the register holds
    // the control of before, the end writes nothing, and the sticky flags that
    // the body raised stay.
    ~FpRegisterFrame() noexcept {
        if constexpr (::foundation::has_test_oracles) {
            CRUCIBLE_FATAL_INVARIANT(detail::fp_scope_epoch_of_thread == epoch_);
        }
        detail::fp_scope_epoch_of_thread = previous_epoch_;
        if (!FpControlWord::read().has_same_control(previous_word_)) write_(previous_word_);
    }

private:
    template <core::FpMode Mode>
        requires EncodableFpMode<Mode>
    friend class FpScope;
    template <class Body, class... Arguments>
    friend void detail::run_in_frame_of_control(FpControlWord const& control, Body const& body,
                                                Arguments&... arguments) noexcept;

    // A frame of the mode, which keeps each other setting of the word of
    // before that with_mode keeps.
    explicit FpRegisterFrame(core::FpMode mode) noexcept : FpRegisterFrame{} { start_(previous_word_.with_mode(mode)); }

    // A frame of the control of the word.
    explicit FpRegisterFrame(FpControlWord const& control) noexcept : FpRegisterFrame{} { start_(control); }

    // The frame takes its epoch first, so it holds no value live across the
    // cold refill of the range of its thread (the take of foundation/IdBatch.h).
    // The word and the epoch of before then stay in registers.
    FpRegisterFrame() noexcept
        : epoch_{detail::fp_scope_epochs.take()},
          previous_word_{FpControlWord::read()},
          previous_epoch_{detail::fp_scope_epoch_of_thread} {}

    CRUCIBLE_INLINE void start_(FpControlWord const& word) const noexcept {
        if (!word.has_same_control(previous_word_)) write_(word);
        detail::fp_scope_epoch_of_thread = epoch_;
    }

    // Writes the word to the register of the calling thread.  It is the one
    // write of the control in the tree, so each write of the base has a frame,
    // and the epoch of the innermost frame names the control that the register
    // holds.
    CRUCIBLE_INLINE static void write_(FpControlWord word) noexcept {
#if defined(__x86_64__)
        // The register has 32 bits, and each word of it comes from a read.
        __builtin_ia32_ldmxcsr(core::wrapping_narrow<std::uint32_t>(word.bits()));
#else
        asm volatile("msr fpcr, %0" : : "r"(word.bits()) : "memory");
#endif
    }

    // The epoch comes first, so the constructor takes it before it reads the
    // register and the epoch of before.
    std::uint64_t epoch_ = 0;
    FpControlWord previous_word_;
    std::uint64_t previous_epoch_ = 0;
};

// The FP mode Mode on the calling thread, for the life of the scope (the
// scope).  Only the frame door with_fp_scope builds a scope, in its own
// frame, and it ends the scope when its body returns.  The scope has no copy
// and no move.  So the thread that opens a scope also ends it, and scopes end
// in the reverse order of their start.
template <core::FpMode Mode>
    requires EncodableFpMode<Mode>
class [[nodiscard]] FpScope {
public:
    static constexpr core::FpMode mode = Mode;

    FpScope(const FpScope&) = delete("a scope restores the register of one thread, one time");
    FpScope(FpScope&&) = delete("a scope restores the register of the thread that opened it");
    FpScope& operator=(const FpScope&) = delete("a scope restores the register of one thread, one time");
    FpScope& operator=(FpScope&&) = delete("a scope restores the register of one thread, one time");
    ~FpScope() = default;

    // The epoch of this scope, unique in the process.
    [[nodiscard]] std::uint64_t epoch() const noexcept { return frame_.epoch_; }

    // The read of the register at a foreign boundary.  Code outside the base
    // can write the register under a live scope, such as an op of PyTorch that
    // sets the flush of subnormals, or fesetround of the C library.  Such a
    // write leaves the epoch as it was.  So a door that runs base code after
    // foreign code under a scope calls this one time, and the process ends when
    // the register no longer holds Mode.  The cost is one read of the register.
    void require_register_mode() const noexcept { CRUCIBLE_FATAL_INVARIANT(FpControlWord::read().mode() == Mode); }

private:
    FpScope() noexcept : frame_{Mode} {}

    // The call of the body of a scope, which GCC does not see into from the
    // function that holds the scope (the order).  So each operation of the body
    // stays between the two writes of the scope.
    template <class Body, class... Arguments>
    [[gnu::noipa]] static auto run_body_(Body& body, Arguments&&... arguments) noexcept
        -> ::foundation::linear::lent_result_t<Body&, Arguments&&...> {
        return core::detail::call_with_arguments_(body, static_cast<Arguments&&>(arguments)...);
    }

    template <core::FpMode FriendMode, class Body>
        requires EncodableFpMode<FriendMode> && FpScopeBody<Body, FriendMode>
    friend auto with_fp_scope(Body&& body) noexcept
        -> ::foundation::linear::lent_result_t<Body&, FpScope<FriendMode> const&>;
    template <core::FpMode FriendMode, class Body, class... Arguments>
        requires EncodableFpMode<FriendMode> && FpModeBody<Body, Arguments...>
    friend auto run_in_fp_mode(Body&& body, Arguments&&... arguments) noexcept
        -> ::foundation::linear::lent_result_t<Body&, Arguments&&...>;

    FpRegisterFrame const frame_;
};

// Opens an FP scope of Mode on the calling thread, calls the body with it, and
// ends the scope.  The register holds Mode while the body runs.  The body gets
// the scope through call_lent of foundation/Linear.h, and it gives its result
// back after the end of the scope.  A nest of calls nests the scopes, so the
// thread ends them in the reverse order of their start.  The caller does not
// see into this function, so each operation of the caller stays before or
// after both writes of the scope (the order).
template <core::FpMode Mode, class Body>
    requires EncodableFpMode<Mode> && FpScopeBody<Body, Mode>
[[gnu::noipa]] auto with_fp_scope(Body&& body) noexcept
    -> ::foundation::linear::lent_result_t<Body&, FpScope<Mode> const&> {
    FpScope<Mode> const scope{};
    return FpScope<Mode>::run_body_(body, scope);
}

// Calls the body with the arguments in the mode Mode, and gives its result
// (FpModeBody).  The body gets no scope, so it can take each value as an
// argument, also a linear one.  A body that needs a kernel context takes
// with_fp_scope.  A body can take the worker of a pool, and each job that it gives
// away carries the mode of the scope (the mode of a job of
// fixy/concurrent/WorkerPool.h).
template <core::FpMode Mode, class Body, class... Arguments>
    requires EncodableFpMode<Mode> && FpModeBody<Body, Arguments...>
[[gnu::noipa]] auto run_in_fp_mode(Body&& body, Arguments&&... arguments) noexcept
    -> ::foundation::linear::lent_result_t<Body&, Arguments&&...> {
    FpScope<Mode> const scope{};
    return FpScope<Mode>::run_body_(body, static_cast<Arguments&&>(arguments)...);
}

// A body that can store a borrow of its own local outside the run binds to this
// overload, so the refusal gives its reason (StoringFpModeBody).
template <core::FpMode Mode, class Body, class... Arguments>
    requires EncodableFpMode<Mode> && StoringFpModeBody<Body, Arguments...>
void run_in_fp_mode(Body&& body, Arguments&&... arguments) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// A body whose result can borrow a part of an rvalue argument binds to this overload.
template <core::FpMode Mode, class Body, class... Arguments>
    requires EncodableFpMode<Mode> && ::foundation::linear::LentNothrowCall<Body&, Arguments&&...>
              && (!StoringFpModeBody<Body, Arguments...>) && (!core::ClosureOfTheBase<Body>)
              && (!core::BorrowsNoRvalueArgument<::foundation::linear::lent_result_t<Body&, Arguments && ...>,
                                                 Arguments...>)
void run_in_fp_mode(Body&& body, Arguments&&... arguments) = delete(CRUCIBLE_RVALUE_ARGUMENT_RESULT_REFUSAL);

// The body of a job that a thread runs for another one: it takes the arguments
// of the job as lvalues, and it gives void.  It is a closure of the base, such as the
// one of a pool, so no caller of the base gives a body to the door.  The arguments of a
// pool are the frame of a job and its worker, which hold borrows on purpose, and no
// gate of the types tells them from another object that keeps one.
template <class Body, class... Arguments>
concept FpJobBody = core::ClosureOfTheBase<Body> && ::foundation::linear::LentNothrowCall<Body const&, Arguments&...>
                 && std::is_void_v<::foundation::linear::lent_result_t<Body const&, Arguments&...>>;

namespace detail {

// The body of a job in a frame of the control, by the two calls of the order.
template <class Body, class... Arguments>
[[gnu::noipa]] void call_job_apart(Body const& body, Arguments&... arguments) noexcept {
    ::foundation::linear::call_lent(body, arguments...);
}
template <class Body, class... Arguments>
[[gnu::noipa]] void run_in_frame_of_control(FpControlWord const& control, Body const& body,
                                            Arguments&... arguments) noexcept {
    FpRegisterFrame const frame{control};
    call_job_apart(body, arguments...);
}

}  // namespace detail

// Runs the body of a job with its arguments, in the control of the thread that
// gave the job away (the jobs of other threads).  When the register holds that
// control, the body runs with no write.  The control comes by value, because
// the body can end the life of the slot that holds it.  The test builds end the
// process for a body that leaves another control in the register.
template <class Body, class... Arguments>
    requires FpJobBody<Body, Arguments...>
CRUCIBLE_INLINE void run_in_fp_control(FpControlWord control, Body const& body, Arguments&... arguments) noexcept {
    if (!FpControlWord::read().has_same_control(control)) [[unlikely]] {
        detail::run_in_frame_of_control(control, body, arguments...);
        return;
    }
    ::foundation::linear::call_lent(body, arguments...);
    if constexpr (::foundation::has_test_oracles) {
        CRUCIBLE_FATAL_INVARIANT(FpControlWord::read().has_same_control(control));
    }
}

// Clears the sticky exception flags of the calling thread, between two bodies of different
// callers on one thread (fixy/os/ParkedThreads.h).  The control stays as it is.  On x86_64 it
// clears the flags of MXCSR and of the x87 status word, because fetestexcept of the C library
// reads both.  On aarch64 it clears FPSR.  It writes only when a flag is set.  Complexity: two
// reads of the processor, and at most two writes.
CRUCIBLE_INLINE void clear_fp_exception_flags() noexcept {
#if defined(__x86_64__)
    std::uint32_t const word = __builtin_ia32_stmxcsr();
    std::uint32_t const flags = word & core::wrapping_narrow<std::uint32_t>(detail::kMxcsrFlags);
    if (flags != 0) __builtin_ia32_ldmxcsr(word & ~flags);
    // The flags of the x87 status word stand in the same six bits.
    std::uint16_t status = 0;
    asm volatile("fnstsw %0" : "=a"(status));
    if ((status & detail::kMxcsrFlags) != 0) asm volatile("fnclex");
#else
    std::uint64_t status = 0;
    asm volatile("mrs %0, fpsr" : "=r"(status));
    if (status != 0) asm volatile("msr fpsr, %0" : : "r"(std::uint64_t{0}) : "memory");
#endif
}

// A body that is no closure of the base binds to this overload, so the refusal gives
// its reason (FpJobBody).
template <class Body, class... Arguments>
    requires(!FpJobBody<Body, Arguments...>)
void run_in_fp_control(FpControlWord control, Body const& body, Arguments&... arguments) = delete(
    "run_in_fp_control runs the job of a pool, and only a closure of the base is such a body: it could store a borrow of "
    "its own local in an argument.  Run the work through a pool, or change the mode with run_in_fp_mode");

// The control of the register of one thread, for the jobs that the thread
// gives to other threads (the jobs of other threads).  The thread builds the
// object, and only that thread calls it.
class FpThreadControl {
public:
    FpThreadControl() noexcept : epoch_{detail::fp_scope_epoch_of_thread}, control_{FpControlWord::read_control()} {}
    FpThreadControl(FpThreadControl const&) = delete("the control of a thread names the register of that thread");
    FpThreadControl&
    operator=(FpThreadControl const&) = delete("the control of a thread names the register of that thread");
    ~FpThreadControl() = default;

    // The control of the calling thread.  The call reads the register only when
    // another frame is the innermost one of the thread than at the last read.
    // A write of foreign code changes no epoch, so the test builds compare the
    // register at each call.
    [[nodiscard]] CRUCIBLE_INLINE FpControlWord const& current() noexcept {
        if (detail::fp_scope_epoch_of_thread != epoch_) [[unlikely]] {
            control_ = FpControlWord::read_control();
            epoch_ = detail::fp_scope_epoch_of_thread;
        }
        if constexpr (::foundation::has_test_oracles) {
            CRUCIBLE_FATAL_INVARIANT(FpControlWord::read().has_same_control(control_));
        }
        return control_;
    }

private:
    // The epoch of the innermost frame of the thread at the last read of the
    // register, and the control that the read gave.
    std::uint64_t epoch_ = 0;
    FpControlWord control_;
};

}  // namespace foundation::os
