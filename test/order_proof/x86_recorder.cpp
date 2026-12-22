// The judgement of each instruction and the terms of each float operation
// (x86_recorder.h).

#include "x86_recorder.h"

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

namespace {

constexpr std::uint32_t kInfinity = 0x7F800000u;
constexpr std::uint64_t kWideInfinity = 0x7FF0000000000000u;
// The masks of the exceptions and the round to nearest, with no flush to zero.
// The low six bits are the flags of the exceptions.
constexpr std::uint32_t kStandardControl = 0x1F80u;
constexpr std::uint32_t kFlagBits = 0x3Fu;

[[nodiscard]] constexpr std::uint32_t low_of(std::uint64_t word) noexcept {
    return ::fixy::wrapping_narrow<std::uint32_t>(word);
}
[[nodiscard]] constexpr std::uint32_t high_of(std::uint64_t word) noexcept { return low_of(word >> 32); }
[[nodiscard]] constexpr std::uint64_t word_at(std::uint64_t address) noexcept { return address & ~std::uint64_t{3}; }

template <std::size_t N, class T>
[[nodiscard]] T at(::fixy::FixedArray<T, N> const& array, std::size_t place) noexcept {
    return *array.get(place).expect("the place is a register or a lane");
}
template <std::size_t N, class T>
void put(::fixy::FixedArray<T, N>& array, std::size_t place, T const& value) noexcept {
    array.set(::fixy::Index<N>::check(place).expect("the place is a register or a lane"), value);
}

[[nodiscard]] ::fixy::TextView reason_of(OperandFault fault) noexcept {
    switch (fault) {
        case OperandFault::HalfOfDouble:
            return "a float operation reads one half of a double";
        case OperandFault::ChangedSign:
            return "a float operation reads a number with a changed sign";
        case OperandFault::TornDouble:
            return "a float operation reads a torn double";
        default:
            ::fixy::unreachable();
    }
}

// The operation on values, with the arithmetic of this processor.
template <class T>
[[nodiscard]] T compute(TermKind kind, T a, T b, T c) noexcept {
    switch (kind) {
        case TermKind::Add:
            return a + b;
        case TermKind::Subtract:
            return a - b;
        case TermKind::Multiply:
            return a * b;
        case TermKind::Divide:
            return a / b;
        case TermKind::SquareRoot:
            return ::fixy::fp::sqrt(a);
        case TermKind::Fuse:
            return ::fixy::fp::fma(a, b, c);
        case TermKind::FuseSubtract:
            return ::fixy::fp::fma(a, b, -c);
        case TermKind::NegatedFuse:
            return ::fixy::fp::fma(-a, b, c);
        case TermKind::NegatedFuseSubtract:
            return ::fixy::fp::fma(-a, b, -c);
        case TermKind::Leaf:
        case TermKind::Constant:
        case TermKind::Widen:
        case TermKind::Narrow:
        default:
            ::fixy::unreachable();
    }
}

template <class T>
[[nodiscard]] std::uint64_t compute_word(TermKind kind, std::uint64_t a, std::uint64_t b, std::uint64_t c) noexcept {
    return word_of(compute(kind, float_of<T>(a), float_of<T>(b), float_of<T>(c)));
}

[[nodiscard]] std::uint64_t compute_bits(TermKind kind, Width width, std::uint64_t a, std::uint64_t b,
                                         std::uint64_t c) noexcept {
    if (kind == TermKind::Widen) return word_of(static_cast<double>(float_of<float>(a)));
    if (kind == TermKind::Narrow) return word_of(static_cast<float>(float_of<double>(a)));
    return width == Width::Single ? compute_word<float>(kind, a, b, c) : compute_word<double>(kind, a, b, c);
}

// The value of a constant operand, which a double holds exactly.
[[nodiscard]] double value_of(std::uint64_t bits, Width width) noexcept {
    return width == Width::Single ? static_cast<double>(float_of<float>(bits)) : float_of<double>(bits);
}

}  // namespace

X86Recorder::X86Recorder(TermTable& terms CRUCIBLE_LIFETIMEBOUND) noexcept
    : terms_{terms},
      trace_{::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                     ::fixy::HeapCount<std::uint64_t>::template constant<kMaxSteps>(),
                                     std::uint64_t{0})},
      changed_{::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                       ::fixy::HeapCount<ChangedWord>::template constant<kMaxChangedWords>(),
                                       ChangedWord{})} {}

void X86Recorder::add_code(std::uint64_t begin, std::uint64_t end) noexcept {
    if (code_.end != 0) ::fixy::fatal("a library of kernels has one segment of code");
    code_ = AddressRange{begin, end, false};
}

void X86Recorder::add_library_data(std::uint64_t begin, std::uint64_t end, bool is_writable) noexcept {
    static_cast<void>(
        library_.append(AddressRange{begin, end, is_writable}).expect("a library has at most 64 segments"));
}

void X86Recorder::add_buffer(std::uint64_t begin, std::uint64_t end, bool is_writable) noexcept {
    static_cast<void>(buffers_.append(AddressRange{begin, end, is_writable}).expect("a case has at most 64 buffers"));
}

void X86Recorder::refuse(::fixy::TextView reason, std::uint64_t detail) noexcept {
    if (is_refused_) return;
    is_refused_ = true;
    reason_ = Reason{};
    reason_.append(reason).expect("the text of a refusal fits its room");
    detail_ = detail;
}

std::uint64_t X86Recorder::refuse_operation(::fixy::TextView reason) noexcept {
    refuse(reason);
    return 0;
}

AccessWords X86Recorder::read_memory(std::uint64_t address, std::size_t bytes) noexcept {
    if (bytes > kAccessBytes) refuse("one access reads more than 64 bytes", address);
    return note_read(address, bytes) ? load_bytes(address, bytes) : AccessWords{};
}

void X86Recorder::write_memory(std::uint64_t address, std::size_t bytes, AccessWords const& words) noexcept {
    if (bytes > kAccessBytes) refuse("one access writes more than 64 bytes", address);
    if (note_write(address, bytes)) store_bytes(address, bytes, words);
}

void X86Recorder::start_run(RunSide side) noexcept {
    side_ = side;
    steps_ = 0;
    if (side == RunSide::First) traced_ = 0;
    changed_count_ = 0;
    hash_ = 0;
    vectors_.fill(VectorWords{});
    vector_hashes_.fill(0);
    flags_ = Flags::Clean;
    torn_.fill(0);
    carried_.fill(0);
    torn_bytes_.clear();
    writes_.clear();
    float_events_ = 0;
    is_refused_ = false;
}

void X86Recorder::end_run() noexcept {
    if (!is_refused_ && side_ == RunSide::Second && steps_ != traced_) {
        refuse("two numberings end after a different count of instructions", steps_);
    }
    while (changed_count_ != 0) {
        --changed_count_;
        ChangedWord const word = *changed_.get(changed_count_).expect("the count is at most the changes of the run");
        store_word(word.address, sizeof word.value, word.value);
    }
}

// ── The memory ─────────────────────────────────────────────────────

bool X86Recorder::is_inside(::fixy::View<AddressRange const> ranges, std::uint64_t address, std::size_t bytes,
                            bool is_write) noexcept {
    for (AddressRange const& range : ranges) {
        bool const is_in = address >= range.begin && address < range.end && bytes <= range.end - address;
        if (is_in && (!is_write || range.is_writable)) return true;
    }
    return false;
}

// The term of a word that holds a number, or its bits.
std::uint64_t X86Recorder::canonical_of(std::uint32_t value) const noexcept {
    Word const word = terms_.word(value);
    if (word.kind == WordKind::Raw) return value;
    return std::uint64_t{1} << 40 | std::uint64_t{word.is_high} << 32 | word.term.value;
}

::fixy::Option<std::uint64_t> X86Recorder::torn_origin(std::uint64_t address) const noexcept {
    for (TornByte const& byte : torn_bytes_) {
        if (byte.address == address) return ::fixy::some(byte.origin);
    }
    return ::fixy::none;
}

bool X86Recorder::is_torn(std::uint64_t word) const noexcept {
    for (TornByte const& byte : torn_bytes_) {
        if (word_at(byte.address) == word) return true;
    }
    return false;
}

void X86Recorder::mend_byte(std::uint64_t address) noexcept {
    bool const is_held =
        torn_bytes_.move_to_back_if([address](TornByte const& byte) noexcept { return byte.address == address; })
            .is_some();
    if (is_held) static_cast<void>(torn_bytes_.take_last());
}

void X86Recorder::tear_byte(std::uint64_t address, std::uint64_t origin) noexcept {
    mend_byte(address);
    if (torn_bytes_.append(TornByte{address, origin}).is_err())
        refuse("the run tears more numbers than the check holds");
}

// The origin of a byte of memory, or 0 for a byte of no number.
std::uint64_t X86Recorder::origin_of_byte(std::uint64_t address) noexcept {
    std::uint64_t const word = word_at(address);
    if (torn_origin(address).is_some()) {
        std::uint64_t const origin = torn_origin(address).value_or(0);
        if (origin == 0) refuse("a read of the bytes of a torn number", address);
        return origin;
    }
    if (is_torn(word)) return 0;
    std::uint32_t const value = load_word(word);
    return is_number(value) ? canonical_of(value) * 4 + (address - word) : 0;
}

void X86Recorder::note_narrow_read(std::uint64_t address, std::size_t bytes) noexcept {
    for (std::uint64_t byte = address; byte < address + bytes; ++byte) {
        std::uint64_t const origin = origin_of_byte(byte);
        if (byte == address) {
            read_origin_ = origin;
        } else if ((origin != 0 || read_origin_ != 0) && origin != read_origin_ + (byte - address)) {
            refuse("a narrow read of the bytes of two numbers", address);
        }
    }
}

bool X86Recorder::note_read(std::uint64_t address, std::size_t bytes) noexcept {
    if (is_refused_) return false;
    // A fetch of the model reads the code.
    if (address >= code_.begin && address < code_.end && bytes <= code_.end - address) return true;
    if (!is_inside(buffers_.view(), address, bytes, false) && !is_inside(library_.view(), address, bytes, false)) {
        refuse("a read outside of the buffers of the kernel", address);
        return false;
    }
    if (bytes <= 2) {
        note_narrow_read(address, bytes);
    } else {
        for (std::uint64_t word = word_at(address); word < address + bytes; word += 4) {
            if (!is_torn(word) && is_number(load_word(word))) has_read_number_ = true;
        }
        for (TornByte const& byte : torn_bytes_) {
            if (byte.address >= address && byte.address < address + bytes) {
                refuse("a read of the bytes of a torn number", byte.address);
            }
        }
    }
    last_read_bytes_ = bytes;
    for (std::size_t place = 0; place < kLastReadWords && 4 * place + 4 <= bytes; ++place) {
        put(last_read_, place, load_word(address + 4 * place));
    }
    return !is_refused_;
}

bool X86Recorder::note_write(std::uint64_t address, std::size_t bytes) noexcept {
    if (is_refused_) return false;
    if (!is_inside(buffers_.view(), address, bytes, true)) {
        if (!is_inside(library_.view(), address, bytes, true)) {
            refuse("a write outside of the output of the kernel", address);
            return false;
        }
        for (std::uint64_t word = word_at(address); word < address + bytes; word += 4) {
            if (changed_count_ == kMaxChangedWords) {
                refuse("the run changes more words of the library than the check holds", address);
                return false;
            }
            changed_.set(changed_count_, ChangedWord{word, load_word(word), 0});
            ++changed_count_;
        }
    }
    for (std::uint64_t word = word_at(address); word < address + bytes; word += 4) {
        std::uint32_t written = 0;
        for (std::uint64_t byte = word; byte < word + 4; ++byte) {
            if (byte >= address && byte < address + bytes) written |= std::uint32_t{1} << (byte - word);
        }
        std::size_t place = 0;
        for (StepWrite const& write : writes_) {
            if (write.word == word) break;
            ++place;
        }
        if (place < writes_.size()) {
            writes_.update(::fixy::Index<kMaxStepWords>::check(place).expect("the write is in the list"),
                           [written](StepWrite& write) noexcept { write.written |= written; });
            continue;
        }
        std::uint32_t const value = load_word(word);
        std::uint64_t const held = !is_torn(word) && is_number(value) ? canonical_of(value) * 4 : 0;
        if (writes_.append(StepWrite{word, held, written, 0}).is_err()) {
            refuse("one instruction writes more words than the check holds", address);
            return false;
        }
    }
    return true;
}

// Ends the writes of one instruction.  The model writes a masked store byte by
// byte, so only the words after the last write count.  A narrow write over a
// number leaves the rest of its bytes torn, and only a copy byte by byte can
// read them.
std::uint64_t X86Recorder::finish_writes() noexcept {
    std::uint64_t hash = 0;
    std::uint64_t carried = pending_.carried;
    for (StepWrite const& write : writes_) {
        for (std::uint64_t place = 0; place < 4; ++place) {
            std::uint64_t const byte = write.word + place;
            bool const is_written = ((write.written >> place) & 1) != 0;
            if (is_written && carried != 0) {
                tear_byte(byte, carried++);
            } else if (is_written) {
                mend_byte(byte);
            } else if (write.held != 0) {
                tear_byte(byte, write.held + place);
            }
        }
        std::uint32_t kept = load_word(write.word);
        if (!is_torn(write.word)) {
            hash = mix_word(hash ^ mix_word(write.word) ^ canonical_of(kept));
            continue;
        }
        std::uint64_t const first = torn_origin(write.word).value_or(0);
        bool is_whole = first != 0 && first % 4 == 0;
        for (std::uint64_t place = 0; place < 4; ++place) {
            std::uint64_t const byte = write.word + place;
            is_whole = is_whole && torn_origin(byte).value_or(0) == first + place;
        }
        for (std::uint64_t place = 0; place < 4; ++place) {
            std::uint64_t const byte = write.word + place;
            torn_origin(byte).match(
                [&kept, &hash, place](std::uint64_t origin) noexcept {
                    kept &= ~(std::uint32_t{0xFF} << (8 * place));
                    hash = mix_word(hash ^ origin ^ place);
                },
                [] noexcept {});
            if (is_whole) mend_byte(byte);
        }
        hash = mix_word(hash ^ mix_word(write.word) ^ kept);
    }
    writes_.clear();
    return hash;
}

// ── The float operations ───────────────────────────────────────────

std::uint64_t X86Recorder::record(TermKind kind, Width width, std::uint64_t a, std::uint64_t b,
                                  std::uint64_t c) noexcept {
    if (is_refused_) return 0;
    ++float_events_;
    bool const is_fused = kind >= TermKind::Fuse && kind <= TermKind::NegatedFuseSubtract;
    bool const has_second = is_fused || (kind >= TermKind::Add && kind <= TermKind::Divide);
    Width const source = kind == TermKind::Widen ? Width::Single : kind == TermKind::Narrow ? Width::Double : width;
    bool is_constant = true;
    auto const term_of = [this, source, &is_constant](std::uint64_t bits) noexcept {
        return terms_.operand(bits, source)
            .match(
                [this, &is_constant](TermId term) noexcept {
                    is_constant = is_constant && terms_.at(term).kind == TermKind::Constant;
                    return term;
                },
                [this](OperandFault fault) noexcept {
                    refuse(reason_of(fault));
                    return TermId{};
                });
    };
    TermId const first = term_of(a);
    TermId const second = has_second ? term_of(b) : TermId{};
    TermId const third = is_fused ? term_of(c) : TermId{};
    if (is_refused_) return 0;
    if (is_constant) return compute_bits(kind, width, a, b, c);
    return terms_.number(terms_.make(kind, width, first, second, third));
}

Relation X86Recorder::compare(Width width, std::uint64_t left, std::uint64_t right) noexcept {
    if (is_refused_) return Relation::Unordered;
    ++float_events_;
    auto const term_of = [this, width](std::uint64_t bits) noexcept {
        return terms_.operand(bits, width)
            .match([](TermId term) noexcept { return term; },
                   [this](OperandFault fault) noexcept {
                       refuse(reason_of(fault));
                       return TermId{};
                   });
    };
    TermId const first = term_of(left);
    TermId const second = term_of(right);
    if (is_refused_) return Relation::Unordered;
    bool const are_constants =
        terms_.at(first).kind == TermKind::Constant && terms_.at(second).kind == TermKind::Constant;
    if (!are_constants) return terms_.compare(first, second);
    double const first_value = value_of(left, width);
    double const second_value = value_of(right, width);
    if (first_value < second_value) return Relation::Less;
    if (first_value > second_value) return Relation::Greater;
    return terms_.is_nan(first) || terms_.is_nan(second) ? Relation::Unordered : Relation::Equal;
}

// ── The judgement ──────────────────────────────────────────────────

bool X86Recorder::holds_number(MachineState const& state, CodeRegister const& reg) const noexcept {
    if (!reg.is_vector) {
        std::uint64_t const value = at(state.general, reg.number);
        bool const is_low = (at(torn_, reg.number) & 0x0F) == 0 && is_number(low_of(value));
        return is_low || (reg.words == 2 && is_number(high_of(value)));
    }
    VectorWords const words = at(state.vectors, reg.number);
    for (std::uint32_t const word : words.view().prefix_up_to(reg.words)) {
        if (is_number(word)) return true;
    }
    return false;
}

bool X86Recorder::has_form(std::uint64_t value, bool is_wide, WordKind form) const noexcept {
    Word const low = terms_.word(low_of(value));
    if (!is_wide) return low.kind == form && terms_.at(low.term).width == Width::Single;
    Word const high = terms_.word(high_of(value));
    return high.kind == form && high.is_high && low.kind == WordKind::Number && !low.is_high && low.term == high.term;
}

// True for a number with its sign bit cleared.  A number of a run with no
// signs is its own magnitude.
bool X86Recorder::is_magnitude(std::uint64_t value, bool is_wide) const noexcept {
    return has_form(value, is_wide, side_ == RunSide::Second ? WordKind::Unsigned : WordKind::Number);
}

// True for a magnitude with the sign bit set: the biased form of the unsigned
// compare on a target that has only the signed one.
bool X86Recorder::is_biased(std::uint64_t value, bool is_wide) const noexcept {
    return has_form(value, is_wide, side_ == RunSide::Second ? WordKind::Number : WordKind::Negated);
}

// The value of an operand of CMP before the step.  The value of a memory
// operand is known after it.
std::uint64_t X86Recorder::operand_value(CodeOperand const& operand, std::uint64_t immediate,
                                         MachineState const& state) const noexcept {
    if (operand.kind == OperandKind::Immediate) return immediate;
    if (operand.kind != OperandKind::Register || operand.reg.is_vector) return 0;
    std::uint64_t const value = at(state.general, operand.reg.number);
    return operand.reg.words == 2 ? value : low_of(value);
}

void X86Recorder::judge_reads(Instruction const& instruction, MachineState const& state) noexcept {
    for (CodeRegister const& reg : instruction.addresses) {
        if (holds_number(state, reg)) refuse("an address depends on a number");
        if (!reg.is_vector && ((at(torn_, reg.number) & reg.bytes) != 0 || at(carried_, reg.number) != 0)) {
            refuse("an address depends on a part of a number");
        }
    }
    for (CodeRegister const& reg : instruction.control) {
        if (holds_number(state, reg)) refuse("a blend picks its lanes by the bits of a number");
    }
    if (instruction.is_zero_idiom) return;
    for (CodeRegister const& reg : instruction.reads) {
        if (holds_number(state, reg)) pending_.reads_number = true;
        if (reg.is_vector) continue;
        // The one register that a narrow store reads is its source.
        if (instruction.is_narrow_store) pending_.carried = at(carried_, reg.number);
        if ((at(torn_, reg.number) & reg.bytes) != 0) refuse("a read of the rest of a number that a narrow write tore");
        if (at(carried_, reg.number) != 0 && pending_.carried == 0) refuse("an operation on one byte of a number");
    }
}

void X86Recorder::begin_step(Instruction const& instruction, MachineState const& state) noexcept {
    pending_ = Pending{};
    last_read_bytes_ = 0;
    read_origin_ = 0;
    has_read_number_ = false;
    step_float_events_ = float_events_;
    if (instruction.kind == CodeClass::Unknown) return refuse("the check has no rule for the instruction");
    if (steps_ == kMaxSteps) return refuse("the kernel runs more instructions than the check holds", steps_);
    judge_reads(instruction, state);
    if (instruction.written != kNoRegister) {
        std::uint8_t torn = at(torn_, instruction.written);
        bool const holds_low = (torn & 0x0F) == 0 && is_number(low_of(at(state.general, instruction.written)));
        if (holds_low || at(carried_, instruction.written) != 0) torn |= 0x0F;
        pending_.torn_after = ::fixy::wrapping_narrow<std::uint8_t>(torn & ~std::uint32_t{instruction.written_bytes});
    }
    if (instruction.kind == CodeClass::Compare) {
        pending_.left = operand_value(instruction.left, instruction.immediate, state);
        pending_.right = operand_value(instruction.right, instruction.immediate, state);
    }
    if (instruction.condition != CodeCondition::None && flags_ != Flags::Clean) {
        bool const is_nan_test = (flags_ == Flags::NanOnLeft && instruction.condition == CodeCondition::Above)
                              || (flags_ == Flags::NanOnRight && instruction.condition == CodeCondition::Below);
        if (!is_nan_test) refuse("a condition reads flags that depend on the bits of a number");
    }
}

// Judges a CMP that reads a number: one side is a magnitude, and the other is
// infinity.
void X86Recorder::judge_compare(Instruction const& instruction, Flags& flags) noexcept {
    std::uint64_t const loaded = std::uint64_t{last_read_bytes_ == 8 ? at(last_read_, 1) : 0} << 32 | at(last_read_, 0);
    auto const is_wide_register = [](CodeOperand const& operand) noexcept {
        return operand.kind == OperandKind::Register && operand.reg.words == 2;
    };
    bool const is_wide =
        last_read_bytes_ == 8 || is_wide_register(instruction.left) || is_wide_register(instruction.right);
    std::uint64_t const infinity = is_wide ? kWideInfinity : kInfinity;
    std::uint64_t const left = instruction.left.kind == OperandKind::Memory ? loaded : pending_.left;
    std::uint64_t const right = instruction.right.kind == OperandKind::Memory ? loaded : pending_.right;
    if (right == infinity && is_magnitude(left, is_wide)) {
        flags = Flags::NanOnLeft;
    } else if (left == infinity && is_magnitude(right, is_wide)) {
        flags = Flags::NanOnRight;
    } else {
        refuse("an integer compare of the bits of a number that is not the test of a NaN");
    }
}

// The words of an operand of a compare of lanes: a register before the step,
// or the last read, which a broadcast gives to each lane.
VectorWords X86Recorder::lanes_of(CodeOperand const& operand) noexcept {
    if (operand.kind == OperandKind::Register) return at(vectors_, operand.reg.number);
    VectorWords words{};
    std::size_t const unit = last_read_bytes_ / 4;
    if (operand.kind != OperandKind::Memory || unit == 0) {
        refuse("a compare of lanes has an operand that the check did not see");
        return words;
    }
    for (std::size_t place = 0; place < 16; ++place)
        put(words, place, at(last_read_, place % unit));
    return words;
}

bool X86Recorder::is_known_lane(Instruction const& instruction, std::uint64_t left,
                                std::uint64_t right) const noexcept {
    bool const is_wide = instruction.is_wide;
    std::uint64_t const infinity = is_wide ? kWideInfinity : kInfinity;
    std::uint64_t const sign = std::uint64_t{1} << (is_wide ? 63 : 31);
    auto const is_pair = [this, left, right, is_wide](std::uint64_t other) noexcept {
        return (right == other && is_magnitude(left, is_wide)) || (left == other && is_magnitude(right, is_wide));
    };
    switch (instruction.predicate) {
        case LanePredicate::Subtract:
            return right == sign && is_magnitude(left, is_wide);
        case LanePredicate::Add:
            return is_pair(sign);
        case LanePredicate::Minimum:
            return is_pair(infinity);
        case LanePredicate::Equal: {
            // The magnitude with the minimum of it and infinity: the same word
            // for each value that is no NaN, and infinity for a NaN.
            std::uint64_t const magnitude = left == infinity ? right : left;
            std::uint64_t const other = left == infinity ? left : right;
            if (!is_magnitude(magnitude, is_wide)) return false;
            return other == magnitude || (other == infinity && terms_.is_nan(terms_.word(low_of(magnitude)).term));
        }
        case LanePredicate::Above:
            return (right == infinity && is_magnitude(left, is_wide))
                || (right == (infinity | sign) && is_biased(left, is_wide));
        case LanePredicate::Below:
            return left == infinity && is_magnitude(right, is_wide);
        case LanePredicate::None:
        default:
            return false;
    }
}

void X86Recorder::judge_lanes(Instruction const& instruction) noexcept {
    VectorWords const left = lanes_of(instruction.left);
    VectorWords const right = lanes_of(instruction.right);
    if (is_refused_) return;
    auto const words_of = [](CodeOperand const& operand) noexcept -> std::size_t {
        return operand.kind == OperandKind::Register ? operand.reg.words : 0;
    };
    std::size_t const count = ::fixy::max(words_of(instruction.left), words_of(instruction.right));
    std::size_t const step = instruction.is_wide ? 2 : 1;
    auto const lane_of = [step](VectorWords const& words, std::size_t place) noexcept {
        std::uint64_t const high = step == 2 ? at(words, place + 1) : 0;
        return high << 32 | at(words, place);
    };
    for (std::size_t place = 0; place < count; place += step) {
        std::uint64_t const first = lane_of(left, place);
        std::uint64_t const second = lane_of(right, place);
        bool const has_number = is_number(low_of(first)) || is_number(low_of(second))
                             || (step == 2 && (is_number(high_of(first)) || is_number(high_of(second))));
        if (has_number && !is_known_lane(instruction, first, second)) {
            return refuse("an integer operation on the bits of a number that is not the test of a NaN");
        }
    }
}

// A narrow read of a number must be a copy of its bytes.  The model also reads
// a masked load byte by byte, and such a load moves whole lanes into a vector.
void X86Recorder::judge_narrow_read(Instruction const& instruction) noexcept {
    if (instruction.is_stack_probe) {
        // The probe of a new page writes back the byte that it read.
        if (read_origin_ != 0) pending_.reads_number = true;
        read_origin_ = 0;
        writes_.clear();
    }
    if (read_origin_ == 0 || instruction.is_narrow_load) return;
    if (instruction.kind != CodeClass::Move || instruction.written != kNoRegister || writes_.size() != 0) {
        return refuse("a narrow read of the bits of a number");
    }
    read_origin_ = 0;
}

void X86Recorder::hash_state(MachineState const& state) noexcept {
    hash_ = mix_word(hash_ ^ state.next);
    for (std::size_t reg = 0; reg < 16; ++reg) {
        std::uint64_t value = at(state.general, reg);
        if (at(carried_, reg) != 0) {
            hash_ = mix_word(hash_ ^ mix_word(at(carried_, reg)));
            continue;
        }
        for (unsigned byte = 0; byte < 8; ++byte) {
            if (((at(torn_, reg) >> byte) & 1) != 0) value &= ~(std::uint64_t{0xFF} << (8 * byte));
        }
        hash_ = mix_word(hash_ ^ canonical_of(low_of(value)) ^ mix_word(canonical_of(high_of(value)) + 1));
    }
    for (std::uint64_t const mask : state.masks)
        hash_ = mix_word(hash_ ^ mask);
    for (std::size_t reg = 0; reg < 32; ++reg) {
        VectorWords const words = at(state.vectors, reg);
        if (!(words == at(vectors_, reg))) {
            put(vectors_, reg, words);
            std::uint64_t part = reg;
            for (std::uint32_t const word : words)
                part = mix_word(part ^ canonical_of(word));
            put(vector_hashes_, reg, part);
        }
        // Each register counts at each step.  A change alone can depend on the
        // numbering, because a magnitude equals its number when the numbers
        // have no sign.
        hash_ = ::fixy::wrapping_mul(hash_, std::uint64_t{0x100000001B3}) ^ at(vector_hashes_, reg);
    }
}

void X86Recorder::trace_state() noexcept {
    if (side_ == RunSide::First) {
        trace_.set(steps_, hash_);
        traced_ = steps_ + 1;
    } else if (steps_ >= traced_ || *trace_.get(steps_).expect("the step is below the most steps") != hash_) {
        refuse("two numberings differ after the instruction");
    }
    ++steps_;
}

void X86Recorder::end_step(Instruction const& instruction, MachineState const& state) noexcept {
    if (is_refused_) return;
    if (state.has_left_user_code) return refuse("the instruction faults or leaves the user code");
    judge_narrow_read(instruction);
    bool const reads = pending_.reads_number || (has_read_number_ && !instruction.is_zero_idiom);
    if (float_events_ != step_float_events_) {
        if (instruction.kind != CodeClass::Float) return refuse("a float operation in an instruction of another class");
        if ((state.float_control & ~kFlagBits) != kStandardControl) {
            return refuse("a float operation with a changed control word", state.float_control);
        }
    }
    Flags flags = Flags::Clean;
    if (reads) {
        if (instruction.kind == CodeClass::Other) return refuse("an integer instruction reads the bits of a number");
        if (instruction.kind == CodeClass::Logic) flags = Flags::Tainted;
        if (instruction.kind == CodeClass::Lanes || instruction.kind == CodeClass::Bias) judge_lanes(instruction);
        if (instruction.kind == CodeClass::Compare) judge_compare(instruction, flags);
    }
    if (is_refused_) return;
    if (instruction.writes_flags) flags_ = flags;
    if (instruction.written != kNoRegister) {
        put(torn_, instruction.written, pending_.torn_after);
        put(carried_, instruction.written, read_origin_);
    }
    hash_state(state);
    hash_ = mix_word(mix_word(hash_) ^ finish_writes());
    trace_state();
}

}  // namespace crucible::test::order
