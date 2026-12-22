#pragma once

// The instructions of a library of kernels, as the recorder judges them.
//
// instruction_table.py reads the disassembly of the library, gives each
// instruction its class, and writes a table.  X86Code reads that table.  The
// text at the start of the script states each field, and the enumerations here
// hold the same numbers.

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

// What the check knows of an instruction (the classes of the script).
enum class CodeClass : std::uint8_t {
    Move,
    Logic,
    Float,
    Compare,
    Lanes,
    Bias,
    Other,
    Unknown,
};

// The condition that an instruction reads from the flags.
enum class CodeCondition : std::uint8_t {
    None,
    Above,
    Below,
    Other,
};

// The predicate of a compare of lanes, or the operation of a bias.
enum class LanePredicate : std::uint8_t {
    None,
    Equal,
    Above,
    Below,
    Subtract,
    Add,
    Minimum,
};

enum class OperandKind : std::uint8_t {
    None,
    Register,
    Memory,
    Immediate,
};

// A data register: its number, the count of its 32-bit words, and the mask of
// the bytes of a general register.
struct CodeRegister {
    bool is_vector = false;
    std::uint8_t number = 0;
    std::uint8_t words = 0;
    std::uint8_t bytes = 0;
};

struct CodeOperand {
    OperandKind kind = OperandKind::None;
    CodeRegister reg{};
};

// The registers of an instruction in one use.
inline constexpr std::size_t kMaxCodeRegisters = 6;
using CodeRegisters = ::fixy::FixedList<CodeRegister, kMaxCodeRegisters>;

// The longest text of an instruction (TEXT_LIMIT of the script).
inline constexpr std::size_t kCodeText = 160;

inline constexpr std::uint8_t kNoRegister = 0xFF;

struct Instruction {
    std::uint32_t offset = 0;
    CodeClass kind = CodeClass::Unknown;
    CodeCondition condition = CodeCondition::None;
    LanePredicate predicate = LanePredicate::None;
    // The general register that the first operand writes, or kNoRegister, and
    // the mask of the bytes that the instruction writes.
    std::uint8_t written = kNoRegister;
    std::uint8_t written_bytes = 0;
    bool is_narrow_load = false;
    bool is_narrow_store = false;
    bool is_stack_probe = false;
    bool is_zero_idiom = false;
    bool writes_flags = false;
    bool is_wide = false;
    CodeOperand left{};
    CodeOperand right{};
    std::uint64_t immediate = 0;
    CodeRegisters reads{};
    CodeRegisters addresses{};
    CodeRegisters control{};
    ::fixy::FixedText<kCodeText> text{};
};

enum class SegmentAccess : std::uint8_t {
    ReadOnly,
    Writable,
    Code,
};

// A loaded segment of the library, as offsets from its base address.
struct CodeSegment {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    SegmentAccess access = SegmentAccess::ReadOnly;
};

// The exported entries of a library, in the order of ENTRIES of the script.
enum class CodeEntry : std::uint8_t {
    RunFloat,
    RunDouble,
    RunControl,
};
inline constexpr std::size_t kCodeEntries = 3;

// The table of one library.  One thread builds it, and it then does not
// change.
class X86Code {
    static constexpr std::size_t kMaxSegments = 16;

    ::fixy::HeapArray<Instruction> instructions_;
    // The place of the instruction at each offset, plus one, or zero.
    ::fixy::HeapArray<std::uint32_t> places_;
    ::fixy::FixedList<CodeSegment, kMaxSegments> segments_{};
    ::fixy::FixedArray<::fixy::Option<std::uint64_t>, kCodeEntries> entries_{};

    struct Counts {
        std::size_t instructions = 0;
        std::size_t end = 0;
    };
    explicit X86Code(Counts counts) noexcept;
    [[nodiscard]] static Counts read_counts(::fixy::CText path) noexcept;
    void read_layout(::fixy::TextView line) noexcept;

public:
    // Reads the table at the absolute path.  A table that the grammar does not
    // hold ends the process, because its script then has a defect.
    [[nodiscard]] static X86Code read(::fixy::CText path) noexcept;

    // True when an instruction starts at an offset from the base of the
    // library.
    [[nodiscard]] bool has_instruction(std::uint64_t offset) const noexcept {
        return offset < places_.size() && *places_.get(offset).expect("the offset is checked") != 0;
    }
    // The instruction at an offset where one starts.
    [[nodiscard]] Instruction instruction_at(std::uint64_t offset) const noexcept {
        std::uint32_t const place = *places_.get(offset).expect("the offset is in the code");
        return *instructions_.get(::fixy::wrapping_sub(place, 1u)).expect("an instruction starts at the offset");
    }

    // The offset of an entry.  A library with no such entry ends the process.
    [[nodiscard]] std::uint64_t offset_of(CodeEntry entry) const noexcept;

    [[nodiscard]] ::fixy::View<CodeSegment const> segments() const& noexcept { return segments_.view(); }
    void segments() const&& = delete("the segments end with their temporary table");
};

}  // namespace crucible::test::order
