// The reader of the instruction table (x86_code.h).

#include "x86_code.h"

#include <fixy/Core.h>
#include <fixy/os/FileLines.h>
#include <foundation/core/Parse.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

namespace {

constexpr std::size_t kLineBytes = 512;
constexpr std::size_t kPathBytes = 4096;

// The marks of the script (MARK).
constexpr std::uint64_t kNarrowLoad = 1;
constexpr std::uint64_t kNarrowStore = 2;
constexpr std::uint64_t kStackProbe = 4;
constexpr std::uint64_t kZeroIdiom = 8;
constexpr std::uint64_t kWritesFlags = 16;
constexpr std::uint64_t kWide = 32;

// Gives the fields of a line in sequence.
class FieldReader {
    ::fixy::TextView rest_;

public:
    explicit FieldReader(::fixy::TextView line) noexcept : rest_{line} {}

    // The characters to the next separator, which the reader drops.
    [[nodiscard]] ::fixy::TextView next(char separator) noexcept {
        std::size_t count = 0;
        for (char const character : rest_) {
            if (character == separator) break;
            ++count;
        }
        ::fixy::TextView const field = rest_.prefix_up_to(count);
        rest_ = rest_.suffix_after(count + 1);
        return field;
    }
    [[nodiscard]] ::fixy::TextView rest() const noexcept { return rest_; }

    [[nodiscard]] std::uint64_t number() noexcept {
        return ::foundation::core::parse_hex<std::uint64_t>(next(' ')).expect(
            "each field of the instruction table is a hexadecimal number");
    }
    template <class Enum>
    [[nodiscard]] Enum enumerator() noexcept {
        std::uint8_t const raw = ::fixy::narrow<std::uint8_t>(number()).expect("an enumerator fits one byte");
        return ::fixy::enum_from<Enum>(raw).expect("the script and the reader name the same enumerators");
    }
    [[nodiscard]] std::uint8_t byte() noexcept {
        return ::fixy::narrow<std::uint8_t>(number()).expect("the field fits one byte");
    }
};

[[nodiscard]] CodeRegister register_of(std::uint64_t code) noexcept {
    return CodeRegister{.is_vector = ((code >> 24) & 0xFF) != 0,
                        .number = ::fixy::wrapping_narrow<std::uint8_t>(code >> 16),
                        .words = ::fixy::wrapping_narrow<std::uint8_t>(code >> 8),
                        .bytes = ::fixy::wrapping_narrow<std::uint8_t>(code)};
}

[[nodiscard]] CodeOperand operand_of(std::uint64_t code) noexcept {
    std::uint8_t const kind = ::fixy::narrow<std::uint8_t>(code >> 32).expect("the kind of an operand fits one byte");
    return CodeOperand{::fixy::enum_from<OperandKind>(kind).expect("the script names the kind of each operand"),
                       register_of(code)};
}

[[nodiscard]] CodeRegisters registers_of(::fixy::TextView field) noexcept {
    CodeRegisters registers{};
    if (field == ::fixy::TextView{"-"}) return registers;
    FieldReader items{field};
    while (items.rest().size() != 0) {
        std::uint64_t const code = ::foundation::core::parse_hex<std::uint64_t>(items.next(','))
                                       .expect("each register of the instruction table is a hexadecimal number");
        static_cast<void>(
            registers.append(register_of(code)).expect("an instruction names at most six registers in one use"));
    }
    return registers;
}

[[nodiscard]] Instruction instruction_of(::fixy::TextView line) noexcept {
    FieldReader fields{line};
    Instruction out{};
    out.offset = ::fixy::narrow<std::uint32_t>(fields.number()).expect("an offset fits 32 bits");
    out.kind = fields.enumerator<CodeClass>();
    std::uint64_t const marks = fields.number();
    out.is_narrow_load = (marks & kNarrowLoad) != 0;
    out.is_narrow_store = (marks & kNarrowStore) != 0;
    out.is_stack_probe = (marks & kStackProbe) != 0;
    out.is_zero_idiom = (marks & kZeroIdiom) != 0;
    out.writes_flags = (marks & kWritesFlags) != 0;
    out.is_wide = (marks & kWide) != 0;
    out.condition = fields.enumerator<CodeCondition>();
    out.written = fields.byte();
    out.written_bytes = fields.byte();
    out.predicate = fields.enumerator<LanePredicate>();
    out.left = operand_of(fields.number());
    out.right = operand_of(fields.number());
    out.immediate = fields.number();
    out.reads = registers_of(fields.next(' '));
    out.addresses = registers_of(fields.next(' '));
    out.control = registers_of(fields.next(' '));
    out.text.append(fields.rest()).expect("the script bounds the text of an instruction");
    return out;
}

// Gives each line of the table to visit(line).
template <class Visit>
void for_each_line(::fixy::CText path, Visit&& visit) noexcept {
    auto const caps = ::foundation::effects::testing::test();
    ::foundation::os::PathText<kPathBytes> text{};
    text.append(path.view()).expect("the path of a table fits a path text");
    auto const absolute = ::foundation::os::mint_absolute_path_text(text).expect("the path of a table is absolute");
    auto const read = ::fixy::os::for_each_file_line<kLineBytes>(caps.io, caps.block, absolute.c_text(), visit)
                          .expect("the instruction table is there, and the process can read it");
    if (read.long_lines.raw() != 0) ::fixy::fatal("the instruction table has a line past the buffer of its reader");
}

}  // namespace

X86Code::X86Code(Counts counts) noexcept
    : instructions_{::fixy::mint_heap_array(
          ::foundation::effects::testing::test().alloc,
          ::fixy::HeapCount<Instruction>::expect_fits(counts.instructions, "the instructions fit in memory"),
          Instruction{})},
      places_{::fixy::mint_heap_array(
          ::foundation::effects::testing::test().alloc,
          ::fixy::HeapCount<std::uint32_t>::expect_fits(counts.end, "the offsets fit in memory"), std::uint32_t{0})} {}

X86Code::Counts X86Code::read_counts(::fixy::CText path) noexcept {
    Counts counts{};
    for_each_line(path, [&counts](::fixy::TextView line) noexcept {
        FieldReader fields{line};
        if (!(fields.next(' ') == ::fixy::TextView{"order-instructions"}) || fields.number() != 1) {
            ::fixy::fatal("the instruction table has a different format");
        }
        counts.instructions = fields.number();
        counts.end = fields.number();
        return ::foundation::os::Visit::stop;
    });
    return counts;
}

void X86Code::read_layout(::fixy::TextView line) noexcept {
    FieldReader fields{line};
    if (fields.next(' ') == ::fixy::TextView{"@segment"}) {
        std::uint64_t const begin = fields.number();
        std::uint64_t const end = fields.number();
        static_cast<void>(segments_.append(CodeSegment{begin, end, fields.enumerator<SegmentAccess>()})
                              .expect("a library has at most sixteen loaded segments"));
        return;
    }
    std::size_t const entry = fields.number();
    entries_.set(::fixy::Index<kCodeEntries>::check(entry).expect("the script and the reader name the same entries"),
                 ::fixy::some(fields.number()));
}

X86Code X86Code::read(::fixy::CText path) noexcept {
    X86Code code{read_counts(path)};
    std::size_t line_number = 0;
    std::uint32_t count = 0;
    for_each_line(path, [&code, &line_number, &count](::fixy::TextView line) noexcept {
        if (line_number++ == 0) return ::foundation::os::Visit::proceed;
        if (line.prefix_up_to(1) == ::fixy::TextView{"@"}) {
            code.read_layout(line);
            return ::foundation::os::Visit::proceed;
        }
        Instruction const instruction = instruction_of(line);
        if (count == code.instructions_.size()) ::fixy::fatal("the instruction table holds more lines than its count");
        code.instructions_.set(count, instruction);
        ++count;
        code.places_.set(instruction.offset, count);
        return ::foundation::os::Visit::proceed;
    });
    if (count != code.instructions_.size()) ::fixy::fatal("the instruction table holds fewer lines than its count");
    return code;
}

std::uint64_t X86Code::offset_of(CodeEntry entry) const noexcept {
    return entries_.get(static_cast<std::size_t>(entry))
        .expect("each entry has a place")
        ->match([](std::uint64_t offset) noexcept { return offset; },
                [] noexcept -> std::uint64_t { ::fixy::fatal("the library exports no such entry"); });
}

}  // namespace crucible::test::order
