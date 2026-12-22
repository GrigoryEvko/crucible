#pragma once

// The recorder of the model form: it stands between the model of x86-64 and
// the table of the terms, and it judges each instruction.
//
// The model carries the number of a term in the place of each float
// (order_terms.h).  The recorder answers each float operation and each compare
// of floats with a term, and it sees each access to memory.  It refuses a run
// at the first of these events:
//   - an instruction with no rule, or a jump out of the library
//   - an access outside of the buffers of the case, a write into an input, and
//     an address that depends on a number
//   - an integer instruction that reads a number, apart from the known forms
//     of a test for a NaN
//   - a float operation on a number with a changed sign, or on a part of one
//   - an instruction whose result differs between processors
//   - a control word of the floating-point unit that is not the standard one
// Then a second run with other numbers gives the same terms in each register,
// each mask and each written word, after each instruction.  A difference is a
// refusal too.  So a refusal never says that a kernel is wrong.  It says that
// the check cannot judge it.
//
// Forms of a test for a NaN
//   The magnitude of a value is a value with its sign bit cleared.  Each form
//   compares a magnitude with infinity as integers:
//     - CMP with a condition that parts the NaNs from infinity
//     - a compare of lanes with such a predicate
//     - the same compare with the sign bit changed on both sides, for a target
//       with only the signed compare
//     - the minimum with infinity, and then the test for equality
//
// Bytes of a number
//   A copy of a few bytes can move a number byte by byte.  The recorder keeps
//   the origin of each such byte.  The word is whole again when its four bytes
//   come from one word, each at its place.

#include "host_memory.h"
#include "order_terms.h"
#include "x86_code.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

using VectorWords = ::fixy::FixedArray<std::uint32_t, 16>;

// The state of the machine that a user program sees.
struct MachineState {
    ::fixy::FixedArray<std::uint64_t, 16> general{};
    ::fixy::FixedArray<std::uint64_t, 8> masks{};
    ::fixy::FixedArray<VectorWords, 32> vectors{};
    // The address of the next instruction.
    std::uint64_t next = 0;
    // The control and status word of the floating-point unit.
    std::uint32_t float_control = 0;
    // True after a fault, a system call or a halt.
    bool has_left_user_code = false;
};

class X86Recorder {
    static constexpr std::size_t kMaxRanges = 64;
    static constexpr std::size_t kMaxSteps = std::size_t{1} << 20;
    static constexpr std::size_t kMaxChangedWords = std::size_t{1} << 14;
    static constexpr std::size_t kMaxStepWords = 64;
    static constexpr std::size_t kMaxTornBytes = 256;
    static constexpr std::size_t kLastReadWords = 16;

    struct AddressRange {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        bool is_writable = false;
    };
    struct ChangedWord {
        std::uint64_t address = 0;
        std::uint32_t value = 0;
        std::uint32_t padding = 0;
    };
    // A word that the running instruction writes.
    struct StepWrite {
        std::uint64_t word = 0;
        // The origin of the first byte of the number that the word held, or 0.
        std::uint64_t held = 0;
        // The mask of the written bytes.
        std::uint32_t written = 0;
        std::uint32_t padding = 0;
    };
    // A byte of a word that is not whole.  The origin is the canonical form of
    // the word of its number, times 4, plus the place of the byte.  It is 0
    // for the rest of a number that a narrow write tore.
    struct TornByte {
        std::uint64_t address = 0;
        std::uint64_t origin = 0;
    };
    // What the flags depend on.
    enum class Flags : std::uint8_t {
        Clean,
        // CMP of a magnitude with infinity, and of infinity with a magnitude.
        NanOnLeft,
        NanOnRight,
        // The bits of a number.
        Tainted,
    };
    // What the step before the model runs keeps for the step after it.
    struct Pending {
        bool reads_number = false;
        std::uint8_t torn_after = 0;
        std::uint64_t carried = 0;
        std::uint64_t left = 0;
        std::uint64_t right = 0;
    };

    TermTable& terms_;
    ::fixy::HeapArray<std::uint64_t> trace_;
    ::fixy::HeapArray<ChangedWord> changed_;
    ::fixy::FixedList<AddressRange, kMaxRanges> library_{};
    ::fixy::FixedList<AddressRange, kMaxRanges> buffers_{};
    AddressRange code_{};

    // The state of a run.
    RunSide side_ = RunSide::First;
    std::size_t steps_ = 0;
    std::size_t traced_ = 0;
    std::size_t changed_count_ = 0;
    std::uint64_t hash_ = 0;
    ::fixy::FixedArray<VectorWords, 32> vectors_{};
    ::fixy::FixedArray<std::uint64_t, 32> vector_hashes_{};
    Flags flags_ = Flags::Clean;
    // The bytes of each general register that are the rest of a torn number,
    // and the origin of its low byte after a narrow load, or 0.
    ::fixy::FixedArray<std::uint8_t, 16> torn_{};
    ::fixy::FixedArray<std::uint64_t, 16> carried_{};
    ::fixy::FixedList<TornByte, kMaxTornBytes> torn_bytes_{};

    // The state of a step.
    Pending pending_{};
    ::fixy::FixedList<StepWrite, kMaxStepWords> writes_{};
    ::fixy::FixedArray<std::uint32_t, kLastReadWords> last_read_{};
    std::size_t last_read_bytes_ = 0;
    std::uint64_t read_origin_ = 0;
    bool has_read_number_ = false;
    std::size_t float_events_ = 0;
    std::size_t step_float_events_ = 0;

    // The refusal of the run.
    using Reason = ::fixy::FixedText<96>;
    Reason reason_{};
    std::uint64_t detail_ = 0;
    bool is_refused_ = false;

    [[nodiscard]] static bool is_inside(::fixy::View<AddressRange const> ranges, std::uint64_t address,
                                        std::size_t bytes, bool is_write) noexcept;
    [[nodiscard]] bool is_number(std::uint32_t value) const noexcept {
        return terms_.word(value).kind != WordKind::Raw;
    }
    [[nodiscard]] std::uint64_t canonical_of(std::uint32_t value) const noexcept;
    [[nodiscard]] ::fixy::Option<std::uint64_t> torn_origin(std::uint64_t address) const noexcept;
    [[nodiscard]] bool is_torn(std::uint64_t word) const noexcept;
    void tear_byte(std::uint64_t address, std::uint64_t origin) noexcept;
    void mend_byte(std::uint64_t address) noexcept;
    [[nodiscard]] std::uint64_t origin_of_byte(std::uint64_t address) noexcept;
    void note_narrow_read(std::uint64_t address, std::size_t bytes) noexcept;
    // Judges an access, and gives true when it can happen.
    [[nodiscard]] bool note_read(std::uint64_t address, std::size_t bytes) noexcept;
    [[nodiscard]] bool note_write(std::uint64_t address, std::size_t bytes) noexcept;

    [[nodiscard]] bool holds_number(MachineState const& state, CodeRegister const& reg) const noexcept;
    [[nodiscard]] bool is_magnitude(std::uint64_t value, bool is_wide) const noexcept;
    [[nodiscard]] bool is_biased(std::uint64_t value, bool is_wide) const noexcept;
    [[nodiscard]] bool has_form(std::uint64_t value, bool is_wide, WordKind form) const noexcept;
    void judge_reads(Instruction const& instruction, MachineState const& state) noexcept;
    void judge_compare(Instruction const& instruction, Flags& flags) noexcept;
    [[nodiscard]] VectorWords lanes_of(CodeOperand const& operand) noexcept;
    [[nodiscard]] bool is_known_lane(Instruction const& instruction, std::uint64_t left,
                                     std::uint64_t right) const noexcept;
    void judge_lanes(Instruction const& instruction) noexcept;
    void judge_narrow_read(Instruction const& instruction) noexcept;
    [[nodiscard]] std::uint64_t finish_writes() noexcept;
    void hash_state(MachineState const& state) noexcept;
    void trace_state() noexcept;

    [[nodiscard]] std::uint64_t operand_value(CodeOperand const& operand, std::uint64_t immediate,
                                              MachineState const& state) const noexcept;

public:
    explicit X86Recorder(TermTable& terms CRUCIBLE_LIFETIMEBOUND) noexcept;
    explicit X86Recorder(TermTable&& terms) = delete("the recorder writes the table after the call");

    // States the code and the data of a library, which each run can read.
    void add_code(std::uint64_t begin, std::uint64_t end) noexcept;
    void add_library_data(std::uint64_t begin, std::uint64_t end, bool is_writable) noexcept;
    // Drops the buffers of the last case, and states one buffer of the next.
    void clear_buffers() noexcept { buffers_.clear(); }
    void add_buffer(std::uint64_t begin, std::uint64_t end, bool is_writable) noexcept;

    // Starts a run from a clean state.  The first run of a pair writes the
    // trace of its states, and the second one compares its states with it.
    void start_run(RunSide side) noexcept;
    // Judges the instruction before the model runs it.
    void begin_step(Instruction const& instruction, MachineState const& state) noexcept;
    // Judges what the instruction did, and compares or writes the trace.
    void end_step(Instruction const& instruction, MachineState const& state) noexcept;
    // Ends the run, and puts back each word of the library that it changed.
    void end_run() noexcept;

    // The calls of the model.
    [[nodiscard]] std::uint64_t record(TermKind kind, Width width, std::uint64_t a, std::uint64_t b = 0,
                                       std::uint64_t c = 0) noexcept;
    [[nodiscard]] Relation compare(Width width, std::uint64_t left, std::uint64_t right) noexcept;
    // The bytes at an address, and a write of them.  An access that the
    // recorder refuses does not happen, and a refused read gives zero.
    [[nodiscard]] AccessWords read_memory(std::uint64_t address, std::size_t bytes) noexcept;
    void write_memory(std::uint64_t address, std::size_t bytes, AccessWords const& words) noexcept;
    // Refuses the run.  The first refusal of a run stays.
    void refuse(::fixy::TextView reason, std::uint64_t detail = 0) noexcept;
    // The same for an operation of the model, whose result is then zero.
    [[nodiscard]] std::uint64_t refuse_operation(::fixy::TextView reason) noexcept;

    [[nodiscard]] bool is_refused() const noexcept { return is_refused_; }
    // The reason of the refusal, or no character for a run with none.
    [[nodiscard]] ::fixy::TextView reason() const& noexcept { return reason_.view(); }
    void reason() const&& = delete("the reason ends with its temporary recorder");
    [[nodiscard]] std::uint64_t detail() const noexcept { return detail_; }
};

}  // namespace crucible::test::order
