// The instructions of the embedded perf programs hold two rules of the
// sources in include/crucible/perf/bpf/.  The test reads the program text of
// each object and loads no program, so it needs no capability.
//
// Ring writers
//   A program of a perf ring writes a slot as ring_ticket.h beside the
//   programs does, and as the shared view of fixy/os/OwnedMmap.h reads it.  It
//   takes the slot with one or two compare-exchanges of the commit word, and
//   it counts a dropped event when none of them takes the slot.  It stores
//   each field, and it exchanges the commit word to the whole commit of its
//   ticket.  A reader drops a copy that a write overlaps, and two programs are
//   never in one slot, only when each program writes in that form.  The walk
//   holds the form on each path of each program:
//     * a take is a compare-exchange of the commit word, at most two of them
//       in one write, and no field store and no dropped count before them
//     * each path that takes no slot counts a dropped event with an atomic add
//       at kDroppedOffset of the header, with no field store before it.  The
//       count ends the write: after it the path can store to other memory,
//       but it takes no slot, and it exchanges and stores no commit word
//     * each path that takes the slot stores exactly the bytes of the fields,
//       with no plain store of the commit word, and then exchanges the same
//       commit word
//     * each program that takes a slot counts a dropped event on some path.
//
// Deleted elements
//   A program that ends an interval looks up the element of its start, reads
//   it and deletes it.  The delete gives the element to the next insert of
//   each CPU, so a read after the delete can give the data of another thread.
//   The walk refuses a load through the address of the first element that
//   the program looks up, on a path after a delete.
//
// The walk
//   The walk judges the control flow of the protocol, and not the layout of
//   the code.  So a change of the compiler or of its flags needs no change of
//   the walk.  It reads each program of a section from the entry that the
//   symbol table gives, and it follows each jump.  It has two passes:
//     * The value numbering gives each register and each slot of 8 bytes of
//       the stack, at each instruction, a value: a term and an offset that
//       adds to it.  A term names a value that the walk does not compute: the
//       value of a register at the entry, the result of one instruction, the
//       sum of two terms, or the merge of two values at one instruction.  A
//       move copies a value, an add of a constant moves its offset, and a
//       store to the stack and a load from it keep the value of the slot.  So
//       two accesses of one address have one value, also when the compiler
//       computes the address into a register or puts it on the stack.
//     * A state pass gives each instruction the set of the states that reach
//       it, and it applies the rules to each state.  A state of a write is no
//       write, or a write with its takes, its stored bytes and its dropped
//       count.  A state of a delete is before the lookup, after it, or after
//       a delete.
//   Each pass is a fixpoint over the control flow graph.  A value of the
//   numbering goes from no value to one value to the merge of its
//   instruction, so it changes at most two times.  A set of states of one
//   instruction only grows, and it holds at most kWriteStates states, and a
//   state pass applies the rules to each state of each instruction one time.
//   So each pass ends.  A pass that runs past its bound of steps refuses the
//   text with a report, and it never passes it.

#include <crucible/perf/detail/BpfLoader.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "bpf_object_reader.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace perf = crucible::perf::detail;

namespace {

namespace elf = ::foundation::os::elf;
using ::crucible::test::LittleEndian;
using ::crucible::test::ObjectBytes;

// An instruction has eight bytes: the opcode, the two registers, an offset of
// two bytes and an immediate of four bytes (include/uapi/linux/bpf.h).
inline constexpr std::size_t kInstructionBytes = 8;

// The helpers that the walks name, by their number.
enum class Helper : std::uint8_t {
    map_lookup_elem = 1,
    map_delete_elem = 3,
};

// A register, by its number of four bits.  A call gives its result in r0, and
// the source of a call of a helper is 0 too.  r10 is the frame pointer.
using Register = ::fixy::Index<16>;
inline constexpr Register kResult = ::fixy::index<0>();

// One instruction, with the fields that the walks read.  The low three bits
// of an opcode are its class: 0 for a load of an immediate, 1 for a load of
// memory, 2 and 3 for a store, 4 and 7 for arithmetic, 5 and 6 for a jump.
struct Instruction {
    std::uint64_t opcode = 0;
    Register destination = kResult;
    Register source = kResult;
    std::uint64_t offset = 0;
    std::uint64_t immediate = 0;

    // The instruction at the byte offset of text.
    [[nodiscard]] static Instruction at(LittleEndian text, std::size_t byte_offset) noexcept {
        std::uint64_t const registers = text.word<1>(byte_offset + 1);
        return Instruction{.opcode = text.word<1>(byte_offset),
                           .destination = Register::mask(registers),
                           .source = Register::mask(registers >> 4),
                           .offset = text.word<2>(byte_offset + 2),
                           .immediate = text.word<4>(byte_offset + 4)};
    }

    [[nodiscard]] std::uint64_t opcode_class() const noexcept { return opcode & 0x07u; }

    // The offset and the immediate, sign-extended to 64 bits in two's
    // complement.
    [[nodiscard]] std::uint64_t signed_offset() const noexcept { return (offset ^ 0x8000u) - 0x8000u; }
    [[nodiscard]] std::uint64_t signed_immediate() const noexcept { return (immediate ^ 0x80000000u) - 0x80000000u; }

    // BPF_STX | BPF_ATOMIC: an atomic operation.  With BPF_DW, BPF_XCHG,
    // BPF_CMPXCHG, and BPF_ADD with and without BPF_FETCH.
    [[nodiscard]] bool is_atomic() const noexcept { return opcode_class() == 3 && (opcode & 0xE0u) == 0xC0u; }
    [[nodiscard]] bool is_exchange() const noexcept { return opcode == 0xDBu && immediate == 0xE1u; }
    [[nodiscard]] bool is_compare_exchange() const noexcept { return opcode == 0xDBu && immediate == 0xF1u; }
    [[nodiscard]] bool is_atomic_add() const noexcept {
        return opcode == 0xDBu && (immediate == 0x00u || immediate == 0x01u);
    }

    [[nodiscard]] bool is_call() const noexcept { return opcode == 0x85u; }
    [[nodiscard]] bool is_call_of(Helper helper) const noexcept {
        return is_call() && source == kResult && immediate == static_cast<std::uint64_t>(helper);
    }
    [[nodiscard]] bool is_exit() const noexcept { return opcode == 0x95u; }

    // A jump of the classes 5 and 6 that is no call and no exit.  0x05 is a
    // jump with no condition by the offset, and 0x06 one by the immediate.
    [[nodiscard]] bool is_jump() const noexcept {
        return (opcode_class() == 5 || opcode_class() == 6) && !is_call() && !is_exit();
    }
    [[nodiscard]] bool is_unconditional_jump() const noexcept { return opcode == 0x05u || opcode == 0x06u; }
    [[nodiscard]] std::uint64_t jump_distance() const noexcept {
        return opcode == 0x06u ? signed_immediate() : signed_offset();
    }

    // The load of a 64-bit immediate, which takes two instruction slots.
    [[nodiscard]] bool is_wide_load() const noexcept { return opcode == 0x18u; }

    // A plain store of a register or of an immediate (BPF_MEM is 0x60).
    [[nodiscard]] bool is_plain_store() const noexcept {
        return (opcode_class() == 2 || opcode_class() == 3) && (opcode & 0xE0u) == 0x60u;
    }

    // The bytes of the access of a load or a store.
    [[nodiscard]] std::uint64_t access_bytes() const noexcept {
        switch (opcode & 0x18u) {
            case 0x00u:
                return 4;
            case 0x08u:
                return 2;
            case 0x10u:
                return 1;
            default:
                return 8;
        }
    }

    [[nodiscard]] bool is_load() const noexcept { return opcode_class() == 1; }
};

// A value of the walk: a term and an offset that adds to it, in two's
// complement.  The term kConstant has the value of the offset itself.
struct Value {
    std::uint64_t term = 0;
    std::uint64_t offset = 0;

    [[nodiscard]] friend constexpr bool operator==(Value const&, Value const&) noexcept = default;
};

// The terms of the walk.  kUnreached marks a slot of an instruction that no
// path reaches yet.  kFrame is the frame pointer r10 at the entry.  Each other
// term has its kind in the bits from kKindShift, and its index below them.
inline constexpr std::uint64_t kUnreached = 0;
inline constexpr std::uint64_t kConstant = 1;
inline constexpr std::uint64_t kFrame = 2;
inline constexpr std::uint64_t kKindShift = 48;

enum class TermKind : std::uint8_t {
    // The value of a register or of a stack slot at the entry of a program.
    entry = 1,
    // The value that one instruction gives one slot.
    result = 2,
    // The merge of two values of one slot at one instruction.
    merge = 3,
    // The sum of two terms, by its place in the table of the sums.
    sum = 4,
};

[[nodiscard]] constexpr std::uint64_t term_of(TermKind kind, std::uint64_t index) noexcept {
    return (static_cast<std::uint64_t>(kind) << kKindShift) | index;
}

[[nodiscard]] constexpr Value constant(std::uint64_t value) noexcept {
    return Value{.term = kConstant, .offset = value};
}

// The slots of the values of one instruction: the eleven registers r0 to r10,
// and the 64 slots of 8 bytes of the stack of 512 bytes below r10.
inline constexpr std::size_t kRegisterSlots = 11;
inline constexpr std::size_t kStackSlots = 64;
inline constexpr std::size_t kSlots = kRegisterSlots + kStackSlots;
inline constexpr std::uint64_t kStackBytes = 512;
inline constexpr std::size_t kFrameSlot = 10;

// The value that the instruction at place gives the slot.
[[nodiscard]] constexpr Value result_of(std::uint64_t place, std::size_t slot) noexcept {
    return Value{.term = term_of(TermKind::result, place * kSlots + slot), .offset = 0};
}

// The table of the sums: one entry for each sum of two terms, found by
// linear probing.  The table holds kSumEntries entries, and a walk that fills
// it refuses its text.
struct SumEntry {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    bool is_used = false;
};
inline constexpr std::size_t kSumEntries = std::size_t{1} << 14;

// The bound of the steps of one pass.  The largest text of the test takes
// some thousands of steps.
inline constexpr std::size_t kWalkSteps = std::size_t{1} << 22;

// The words of the set of the states of one instruction, of 64 states each.
inline constexpr std::size_t kStateWords = 5;

// The most programs in one section, and the most commits in one section.
inline constexpr std::size_t kMostPrograms = 16;
inline constexpr std::size_t kMostCommits = 64;

// The place of the first instruction of each program of a text.
using Entries = ::fixy::FixedList<std::uint64_t, kMostPrograms>;

// The end of a pass of the walk.
enum class WalkEnd : std::uint8_t {
    // The fixpoint holds, and no state broke a rule.
    done = 0,
    // A state broke a rule of the pass.
    refused = 1,
    // The pass ran past its bound of steps.
    past_bound = 2,
    // The table of the sums is full.
    table_full = 3,
    // An instruction names a register past r10, or an entry is outside the
    // text.
    bad_text = 4,
};

// The places that can follow one instruction, and whether a path can end
// at it: at an exit, or at a jump or a step out of the text.
struct Successors {
    ::fixy::FixedList<std::uint64_t, 2> places{};
    bool ends_path = false;
};

// The allocation capability of the tables of the walk.
[[nodiscard]] auto allocation() noexcept { return ::foundation::effects::testing::test().alloc; }

// The two passes of the walk over one text.  The value numbering runs first,
// and each state pass reads its values.
class ProgramWalk {
public:
    ProgramWalk(ObjectBytes text, Entries const& entries, std::size_t step_limit) noexcept
        : text_{text},
          entries_{entries},
          places_{text.size() / kInstructionBytes},
          step_limit_{step_limit},
          values_{::fixy::mint_heap_array(
              allocation(),
              ::fixy::HeapCount<Value>::expect_fits(places_ * kSlots, "the count of the test fits a layout"), Value{})},
          scratch_{::fixy::mint_heap_array(allocation(), ::fixy::HeapCount<Value>::constant<kSlots>(), Value{})},
          sums_{
              ::fixy::mint_heap_array(allocation(), ::fixy::HeapCount<SumEntry>::constant<kSumEntries>(), SumEntry{})},
          queue_{::fixy::mint_heap_array(
              allocation(),
              ::fixy::HeapCount<std::uint64_t>::expect_fits(places_, "the count of the test fits a layout"),
              std::uint64_t{0})},
          is_queued_{::fixy::mint_heap_array(
              allocation(),
              ::fixy::HeapCount<std::uint8_t>::expect_fits(places_, "the count of the test fits a layout"),
              std::uint8_t{0})} {}

    ProgramWalk(ProgramWalk const&) = delete("a walk owns its tables");
    ProgramWalk& operator=(ProgramWalk const&) = delete("a walk owns its tables");

    [[nodiscard]] Instruction instruction(std::uint64_t place) const noexcept {
        return Instruction::at(LittleEndian{text_}, place * kInstructionBytes);
    }

    // The value of the register at place, before its instruction.
    [[nodiscard]] Value register_value(std::uint64_t place, Register held) const noexcept {
        return value_at(place, held.raw() < kRegisterSlots ? held.raw() : 0);
    }

    // The address of the access of the instruction at place: its register
    // and its offset.
    [[nodiscard]] Value address(std::uint64_t place, Register base, Instruction const& access) const noexcept {
        Value const held = register_value(place, base);
        return Value{.term = held.term, .offset = held.offset + access.signed_offset()};
    }

    // True when the access of the instruction at place is of the stack.
    [[nodiscard]] bool is_of_stack(std::uint64_t place, Instruction const& access) const noexcept {
        return register_value(place, access.destination).term == kFrame;
    }

    // The place of the first call of helper in text order, from entry to the
    // next entry, or no value.
    [[nodiscard]] ::fixy::Option<std::uint64_t> first_call_of(std::uint64_t entry, Helper helper) const noexcept {
        std::uint64_t end = places_;
        for (std::uint64_t const other : entries_) {
            if (other > entry && other < end) end = other;
        }
        for (std::uint64_t place = entry; place < end; ++place) {
            if (instruction(place).is_call_of(helper)) return ::fixy::some(place);
        }
        return ::fixy::none;
    }

    // The value numbering.  Complexity: each of the kSlots values of each
    // instruction changes at most two times, so the pass takes at most
    // (2 * kSlots + 1) steps for each instruction, each of kSlots work.
    [[nodiscard]] WalkEnd number_values() noexcept {
        clear_queue();
        for (std::uint64_t const entry : entries_) {
            if (entry >= places_) return WalkEnd::bad_text;
            for (std::size_t slot = 0; slot < kSlots; ++slot) {
                values_.set(entry * kSlots + slot, entry_value(slot));
            }
            push(entry);
        }
        std::size_t steps = 0;
        while (top_ != 0) {
            std::uint64_t const place = pop();
            if (++steps > step_limit_) return WalkEnd::past_bound;
            for (std::size_t slot = 0; slot < kSlots; ++slot) {
                scratch_.set(slot, value_at(place, slot));
            }
            Instruction const step = instruction(place);
            apply(place, step);
            for (std::uint64_t const target : successors_of(place, step).places) {
                if (merge_into(target)) push(target);
            }
        }
        if (has_bad_register_) return WalkEnd::bad_text;
        if (is_sum_table_full_) return WalkEnd::table_full;
        return WalkEnd::done;
    }

    // A state pass from entry with the state initial.  after(place,
    // instruction, state) gives the state after the instruction, or no value
    // when the state breaks a rule.  may_end(state) tells whether a path can
    // end in the state.  Each state is below kStateWords * 64.  Complexity:
    // the pass applies after one time to each state of each instruction.
    template <class After, class MayEnd>
    [[nodiscard]] WalkEnd run_states(std::uint64_t entry, std::uint64_t initial, After&& after,
                                     MayEnd&& may_end) noexcept {
        clear_queue();
        if (entry >= places_) return WalkEnd::bad_text;
        ::fixy::HeapArray<std::uint64_t> seen = ::fixy::mint_heap_array(
            allocation(),
            ::fixy::HeapCount<std::uint64_t>::expect_fits(places_ * kStateWords, "the count of the test fits a layout"),
            std::uint64_t{0});
        ::fixy::HeapArray<std::uint64_t> pending =
            ::fixy::mint_heap_array(allocation(), ::fixy::HeapCount<std::uint64_t>::of(seen), std::uint64_t{0});
        if (add_state(seen, pending, entry, initial)) push(entry);
        std::size_t steps = 0;
        while (top_ != 0) {
            std::uint64_t const place = pop();
            Instruction const step = instruction(place);
            Successors const next = successors_of(place, step);
            for (std::size_t word = 0; word < kStateWords; ++word) {
                std::uint64_t const bits = pending.exchange(place * kStateWords + word, 0);
                for (std::size_t bit = 0; bit < 64; ++bit) {
                    if (((bits >> bit) & 1u) == 0) continue;
                    if (++steps > step_limit_) return WalkEnd::past_bound;
                    bool const is_kept = after(place, step, std::uint64_t{word * 64 + bit})
                                             .match(
                                                 [&](std::uint64_t state) noexcept {
                                                     if (next.ends_path && !may_end(state)) return false;
                                                     for (std::uint64_t const target : next.places) {
                                                         if (add_state(seen, pending, target, state)) push(target);
                                                     }
                                                     return true;
                                                 },
                                                 [] noexcept { return false; });
                    if (!is_kept) return WalkEnd::refused;
                }
            }
        }
        return WalkEnd::done;
    }

private:
    [[nodiscard]] Value value_at(std::uint64_t place, std::size_t slot) const noexcept {
        return *values_.get(place * kSlots + slot).expect("the walk reads a value of its table");
    }

    [[nodiscard]] Value scratch(std::size_t slot) const noexcept {
        return *scratch_.get(slot).expect("the walk reads a slot of its scratch");
    }

    [[nodiscard]] static Value entry_value(std::size_t slot) noexcept {
        if (slot == kFrameSlot) return Value{.term = kFrame, .offset = 0};
        return Value{.term = term_of(TermKind::entry, slot), .offset = 0};
    }

    [[nodiscard]] std::size_t register_slot(Register held) noexcept {
        if (held.raw() < kRegisterSlots) return held.raw();
        has_bad_register_ = true;
        return 0;
    }

    // The slot of the 8 bytes of the stack that hold the byte at base plus
    // displacement, or no value outside the stack.  aligned tells whether the
    // access starts at the slot.
    struct StackPlace {
        std::size_t slot = 0;
        bool is_aligned = false;
    };
    [[nodiscard]] static ::fixy::Option<StackPlace> stack_place(Value base, std::uint64_t displacement) noexcept {
        if (base.term != kFrame) return ::fixy::none;
        std::uint64_t const from_bottom = base.offset + displacement + kStackBytes;
        if (from_bottom >= kStackBytes) return ::fixy::none;
        return ::fixy::some(StackPlace{.slot = kRegisterSlots + from_bottom / 8, .is_aligned = from_bottom % 8 == 0});
    }

    [[nodiscard]] std::uint64_t sum_term(std::uint64_t first, std::uint64_t second) noexcept {
        std::uint64_t place = ((first * 0x9E3779B97F4A7C15u) ^ (second * 0xC2B2AE3D27D4EB4Fu)) & (kSumEntries - 1);
        for (std::size_t probe = 0; probe < kSumEntries; ++probe) {
            SumEntry const entry = *sums_.get(place).expect("the walk reads an entry of its table of sums");
            if (!entry.is_used) {
                sums_.set(place, SumEntry{.first = first, .second = second, .is_used = true});
                return term_of(TermKind::sum, place);
            }
            if (entry.first == first && entry.second == second) return term_of(TermKind::sum, place);
            place = (place + 1) & (kSumEntries - 1);
        }
        is_sum_table_full_ = true;
        return term_of(TermKind::sum, kSumEntries);
    }

    [[nodiscard]] Value sum(Value left, Value right) noexcept {
        if (left.term == kConstant) return Value{.term = right.term, .offset = right.offset + left.offset};
        if (right.term == kConstant) return Value{.term = left.term, .offset = left.offset + right.offset};
        std::uint64_t const low = ::fixy::min(left.term, right.term);
        std::uint64_t const high = ::fixy::max(left.term, right.term);
        return Value{.term = sum_term(low, high), .offset = left.offset + right.offset};
    }

    // The value of the scratch slots after the instruction at place.
    void apply(std::uint64_t place, Instruction const& step) noexcept {
        std::size_t const destination = register_slot(step.destination);
        std::size_t const source = register_slot(step.source);
        std::uint64_t const group = step.opcode_class();
        if (group == 0) {
            std::size_t const written = step.is_wide_load() ? destination : 0;
            scratch_.set(written, result_of(place, written));
        } else if (group == 1) {
            scratch_.set(destination, loaded(place, step, source, destination));
        } else if (group == 2 || group == 3) {
            store(place, step, destination, source);
        } else if (group == 5 || group == 6) {
            if (!step.is_call()) return;
            for (std::size_t clobbered = 0; clobbered <= 5; ++clobbered) {
                scratch_.set(clobbered, result_of(place, clobbered));
            }
        } else if (group == 7) {
            scratch_.set(destination, arithmetic(place, step, destination, source));
        } else {
            bool const is_constant_move = (step.opcode & 0xF8u) == 0xB0u;
            scratch_.set(destination,
                         is_constant_move ? constant(step.immediate & 0xFFFFFFFFu) : result_of(place, destination));
        }
    }

    [[nodiscard]] Value loaded(std::uint64_t place, Instruction const& step, std::size_t source,
                               std::size_t destination) const noexcept {
        bool const is_plain_load = (step.opcode & 0xE0u) == 0x60u && step.access_bytes() == 8;
        return stack_place(scratch(source), step.signed_offset())
            .match(
                [&](StackPlace held) noexcept {
                    return is_plain_load && held.is_aligned ? scratch(held.slot) : result_of(place, destination);
                },
                [&] noexcept { return result_of(place, destination); });
    }

    void store(std::uint64_t place, Instruction const& step, std::size_t destination, std::size_t source) noexcept {
        if (step.is_atomic()) {
            if (step.immediate == 0xF1u) {
                scratch_.set(0, result_of(place, 0));
            } else if ((step.immediate & 0x01u) != 0) {
                scratch_.set(source, result_of(place, source));
            }
            return;
        }
        if ((step.opcode & 0xE0u) != 0x60u) return;
        stack_place(scratch(destination), step.signed_offset())
            .match(
                [&](StackPlace held) noexcept {
                    bool const is_whole_slot = held.is_aligned && step.access_bytes() == 8;
                    Value const written =
                        step.opcode_class() == 2 ? constant(step.signed_immediate()) : scratch(source);
                    scratch_.set(held.slot, is_whole_slot ? written : result_of(place, held.slot));
                },
                [] noexcept {});
    }

    [[nodiscard]] Value arithmetic(std::uint64_t place, Instruction const& step, std::size_t destination,
                                   std::size_t source) noexcept {
        std::uint64_t const operation = step.opcode & 0xF0u;
        bool const is_register = (step.opcode & 0x08u) != 0;
        Value const operand = is_register ? scratch(source) : constant(step.signed_immediate());
        Value const current = scratch(destination);
        if (operation == 0xB0u && (!is_register || step.offset == 0)) return operand;
        if (operation == 0x00u) return sum(current, operand);
        if (operation == 0x10u && operand.term == kConstant) {
            return Value{.term = current.term, .offset = current.offset - operand.offset};
        }
        return result_of(place, destination);
    }

    [[nodiscard]] Successors successors_of(std::uint64_t place, Instruction const& step) const noexcept {
        Successors next{};
        if (step.is_exit()) {
            next.ends_path = true;
            return next;
        }
        std::uint64_t const following = place + (step.is_wide_load() ? 2 : 1);
        auto const add = [this, &next](std::uint64_t target) noexcept {
            if (target < places_ && next.places.append(target).is_ok()) return;
            next.ends_path = true;
        };
        if (step.is_jump()) {
            add(place + 1 + step.jump_distance());
            if (!step.is_unconditional_jump()) add(following);
        } else {
            add(following);
        }
        return next;
    }

    // Merges the scratch slots into the values of target.  True when a value
    // of target changed.
    [[nodiscard]] bool merge_into(std::uint64_t target) noexcept {
        bool has_changed = false;
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            Value const held = value_at(target, slot);
            Value const incoming = scratch(slot);
            Value const merged{.term = term_of(TermKind::merge, target * kSlots + slot), .offset = 0};
            Value const next = held.term == kUnreached || held == incoming ? incoming : merged;
            if (next == held) continue;
            values_.set(target * kSlots + slot, next);
            has_changed = true;
        }
        return has_changed;
    }

    [[nodiscard]] bool add_state(::fixy::HeapArray<std::uint64_t>& seen, ::fixy::HeapArray<std::uint64_t>& pending,
                                 std::uint64_t place, std::uint64_t state) noexcept {
        std::uint64_t const position = place * kStateWords + state / 64;
        std::uint64_t const bit = std::uint64_t{1} << (state % 64);
        std::uint64_t const known = *seen.get(position).expect("the walk reads a set of its table");
        if ((known & bit) != 0) return false;
        seen.set(position, known | bit);
        pending.set(position, *pending.get(position).expect("the walk reads a set of its table") | bit);
        return true;
    }

    void push(std::uint64_t place) noexcept {
        if (*is_queued_.get(place).expect("the walk reads a flag of its queue") != 0) return;
        is_queued_.set(place, 1);
        queue_.set(top_, place);
        ++top_;
    }

    [[nodiscard]] std::uint64_t pop() noexcept {
        --top_;
        std::uint64_t const place = *queue_.get(top_).expect("the walk reads its queue");
        is_queued_.set(place, 0);
        return place;
    }

    void clear_queue() noexcept {
        while (top_ != 0) {
            (void)pop();
        }
    }

    ObjectBytes text_;
    Entries entries_;
    std::uint64_t places_ = 0;
    std::size_t step_limit_ = 0;
    ::fixy::HeapArray<Value> values_;
    ::fixy::HeapArray<Value> scratch_;
    ::fixy::HeapArray<SumEntry> sums_;
    ::fixy::HeapArray<std::uint64_t> queue_;
    ::fixy::HeapArray<std::uint8_t> is_queued_;
    std::size_t top_ = 0;
    bool has_bad_register_ = false;
    bool is_sum_table_full_ = false;
};

// True when the pass ended at its fixpoint.  A pass that did not reach it
// writes the reason, and the walk refuses its text.
[[nodiscard]] bool reaches_fixpoint(WalkEnd end, ::fixy::TextView name) noexcept {
    switch (end) {
        case WalkEnd::done:
            return true;
        case WalkEnd::refused:
            return false;
        case WalkEnd::past_bound:
            ::fixy::report(::fixy::Sink::Err, "  {}: the walk ran past its bound of steps, so it refuses the text\n",
                           name);
            return false;
        case WalkEnd::table_full:
            ::fixy::report(::fixy::Sink::Err, "  {}: the table of the sums of the walk is full\n", name);
            return false;
        case WalkEnd::bad_text:
            ::fixy::report(::fixy::Sink::Err, "  {}: the text names a register past r10 or an entry past its end\n",
                           name);
            return false;
        default:
            return false;
    }
}

// The bytes of the header of a ring, which the records follow.  An access of a
// record can have the bytes of the header in its offset or in its register.
inline constexpr std::uint64_t kHeaderBytes = 64;

// The offset of the dropped count in the header of a ring.
inline constexpr std::uint64_t kDroppedOffset = 8;

// The compare-exchanges that one write can do to take its slot.
inline constexpr std::uint64_t kTakesOfWrite = 2;

// The writes that one object must hold.
struct RingWriter {
    ::fixy::TextView name{};
    // The count of the programs of the object that write its ring.
    std::size_t writers = 0;
    // The offset of the commit word in a record.
    std::uint64_t commit_offset = 0;
    // The bytes of the fields of a record, other than the commit word and the
    // padding.
    std::uint64_t field_bytes = 0;

    // True when an access at offset is one of the commit word.
    [[nodiscard]] bool is_commit(std::uint64_t offset) const noexcept {
        return offset == commit_offset || offset == commit_offset + kHeaderBytes;
    }
};

// The most bytes that one write can store, and the count of the states of a
// write: no write, or a write of one or two takes, 0 to kMostStored stored
// bytes, and a dropped count or none.
inline constexpr std::uint64_t kMostStored = 64;
inline constexpr std::uint64_t kNoWrite = 0;
inline constexpr std::uint64_t kWriteStates = 1 + kTakesOfWrite * (kMostStored + 1) * 2;
static_assert(kWriteStates <= kStateWords * 64, "the set of the states of one instruction holds each state of a write");

// One state of a write.  takes is 0 when no write is open.
struct WriteState {
    std::uint64_t takes = 0;
    std::uint64_t stored = 0;
    bool counts_a_drop = false;

    [[nodiscard]] static WriteState of(std::uint64_t state) noexcept {
        if (state == kNoWrite) return WriteState{};
        std::uint64_t const rest = state - 1;
        return WriteState{.takes = rest / (2 * (kMostStored + 1)) + 1,
                          .stored = (rest / 2) % (kMostStored + 1),
                          .counts_a_drop = rest % 2 == 1};
    }

    [[nodiscard]] std::uint64_t state() const noexcept {
        if (takes == 0) return kNoWrite;
        return 1 + ((takes - 1) * (kMostStored + 1) + stored) * 2 + (counts_a_drop ? 1 : 0);
    }

    [[nodiscard]] bool is_open() const noexcept { return takes > 0; }

    // True when a compare-exchange can be the next one of the write.
    [[nodiscard]] bool takes_again() const noexcept { return takes < kTakesOfWrite && stored == 0 && !counts_a_drop; }

    // True when the exchange can end the write.
    [[nodiscard]] bool is_whole(RingWriter const& ring) const noexcept {
        return takes > 0 && stored == ring.field_bytes && !counts_a_drop;
    }

    // True when a path can end in this state: with no write, or after a
    // dropped count and no field.
    [[nodiscard]] bool may_end() const noexcept { return takes == 0 || (counts_a_drop && stored == 0); }
};

// What the walk saw of one program: its commit word, and whether it takes a
// slot and counts a dropped event on some path.
struct ProgramWrites {
    Value commit{};
    bool has_take = false;
    bool has_drop = false;
    // The instruction and the state of the last rule that the pass applied,
    // for the report of a refusal.
    std::uint64_t last_place = 0;
    std::uint64_t last_state = kNoWrite;

    // True when word is the commit word of the program.  The first take
    // names it.
    [[nodiscard]] bool is_commit_word(Value word) noexcept {
        if (commit.term == kUnreached) commit = word;
        return commit == word;
    }
};

// The count of the exchanges of text that end a write of the form of the top
// of the file, or no value when a path of a program breaks the form.
// Complexity: the two passes of the walk, linear in the instructions of text
// times kSlots and kWriteStates.
[[nodiscard]] ::fixy::Option<std::size_t> count_committed_writes(ObjectBytes text, Entries const& entries,
                                                                 RingWriter const& ring,
                                                                 std::size_t step_limit = kWalkSteps) noexcept {
    if (ring.field_bytes > kMostStored) ::fixy::fatal("the fields of a ring are more than the states of the walk hold");
    ProgramWalk walk{text, entries, step_limit};
    if (!reaches_fixpoint(walk.number_values(), ring.name)) return ::fixy::none;
    ::fixy::FixedList<std::uint64_t, kMostCommits> commits{};
    for (std::uint64_t const entry : entries) {
        ProgramWrites program{};
        auto const after = [&](std::uint64_t place, Instruction const& step,
                               std::uint64_t state) noexcept -> ::fixy::Option<std::uint64_t> {
            program.last_place = place;
            program.last_state = state;
            WriteState const write = WriteState::of(state);
            if (step.is_compare_exchange()) {
                Value const word = walk.address(place, step.destination, step);
                if (!ring.is_commit(word.offset) || !program.is_commit_word(word)) return ::fixy::none;
                program.has_take = true;
                if (!write.is_open()) return ::fixy::some(WriteState{.takes = 1}.state());
                if (!write.takes_again()) return ::fixy::none;
                return ::fixy::some(WriteState{.takes = write.takes + 1}.state());
            }
            if (step.is_exchange()) {
                Value const word = walk.address(place, step.destination, step);
                if (!write.is_open() || !program.is_commit_word(word) || !write.is_whole(ring)) return ::fixy::none;
                bool is_known = false;
                for (std::uint64_t const known : commits) {
                    is_known = is_known || known == place;
                }
                if (!is_known && commits.append(place).is_err()) {
                    ::fixy::fatal("a section of the test holds more commits than the list of the walk");
                }
                return ::fixy::some(kNoWrite);
            }
            if (!write.is_open()) return ::fixy::some(state);
            if (step.is_atomic_add() && walk.address(place, step.destination, step).offset == kDroppedOffset) {
                if (write.stored != 0) return ::fixy::none;
                program.has_drop = true;
                return ::fixy::some(WriteState{.takes = write.takes, .counts_a_drop = true}.state());
            }
            if (step.is_plain_store() && !walk.is_of_stack(place, step)) {
                Value const word = walk.address(place, step.destination, step);
                if (word == program.commit) return ::fixy::none;
                if (write.counts_a_drop) return ::fixy::some(state);
                std::uint64_t const stored = write.stored + step.access_bytes();
                if (stored > ring.field_bytes) return ::fixy::none;
                return ::fixy::some(WriteState{.takes = write.takes, .stored = stored}.state());
            }
            return ::fixy::some(state);
        };
        auto const may_end = [](std::uint64_t state) noexcept { return WriteState::of(state).may_end(); };
        WalkEnd const end = walk.run_states(entry, kNoWrite, after, may_end);
        if (end == WalkEnd::refused) {
            WriteState const write = WriteState::of(program.last_state);
            ::fixy::report(::fixy::Sink::Err,
                           "  {}: a path breaks the form of a write at the instruction {}, after {} takes and {} "
                           "stored bytes\n",
                           ring.name, program.last_place, write.takes, write.stored);
        }
        if (!reaches_fixpoint(end, ring.name)) return ::fixy::none;
        if (program.has_take && !program.has_drop) return ::fixy::none;
    }
    return ::fixy::some(commits.size());
}

// What a text does with the element of its first lookup.
enum class ElementReads : std::uint8_t {
    before_delete_only,
    after_delete,
    // The text looks up no element, reads none, or deletes none.
    no_interval,
    // A pass of the walk did not reach its fixpoint.
    walk_failed,
};

// The states of the delete pass.
inline constexpr std::uint64_t kBeforeLookup = 0;
inline constexpr std::uint64_t kLookedUp = 1;
inline constexpr std::uint64_t kDeleted = 2;

// What the delete pass saw of the programs of one text.
struct DeleteSeen {
    bool has_read = false;
    bool has_delete = false;
};

// The delete pass of the program of entry, whose first lookup is at the place
// lookup.  It refuses a load through the element on a path after a delete.
[[nodiscard]] WalkEnd walk_from_lookup(ProgramWalk& walk, std::uint64_t entry, std::uint64_t lookup,
                                       DeleteSeen& seen) noexcept {
    std::uint64_t const element = result_of(lookup, 0).term;
    auto const after = [&](std::uint64_t place, Instruction const& step,
                           std::uint64_t state) noexcept -> ::fixy::Option<std::uint64_t> {
        if (place == lookup) return ::fixy::some(kLookedUp);
        if (step.is_call_of(Helper::map_delete_elem) && state != kBeforeLookup) {
            seen.has_delete = true;
            return ::fixy::some(kDeleted);
        }
        if (step.is_load() && walk.register_value(place, step.source).term == element) {
            if (state == kDeleted) return ::fixy::none;
            seen.has_read = true;
        }
        return ::fixy::some(state);
    };
    return walk.run_states(entry, kBeforeLookup, after, [](std::uint64_t /*state*/) noexcept { return true; });
}

// The reads of the element that each program of text looks up first (the
// deleted elements).  Complexity: the two passes of the walk.
[[nodiscard]] ElementReads reads_of_first_element(ObjectBytes text, Entries const& entries,
                                                  std::size_t step_limit = kWalkSteps) noexcept {
    constexpr ::fixy::TextView kName = "the element walk";
    ProgramWalk walk{text, entries, step_limit};
    if (!reaches_fixpoint(walk.number_values(), kName)) return ElementReads::walk_failed;
    DeleteSeen seen{};
    for (std::uint64_t const entry : entries) {
        WalkEnd const end =
            walk.first_call_of(entry, Helper::map_lookup_elem)
                .match([&](std::uint64_t lookup) noexcept { return walk_from_lookup(walk, entry, lookup, seen); },
                       [] noexcept { return WalkEnd::done; });
        if (end == WalkEnd::refused) return ElementReads::after_delete;
        if (!reaches_fixpoint(end, kName)) return ElementReads::walk_failed;
    }
    return seen.has_read && seen.has_delete ? ElementReads::before_delete_only : ElementReads::no_interval;
}

// The place of the entry of each program of the section of index, from the
// function symbols of the object.  A section that the symbols name no entry
// of has its first place as its entry, and an empty section has none.
[[nodiscard]] Entries entries_of(elf::ElfImage const& object, elf::SectionIndex index) noexcept {
    Entries entries{};
    for (std::uint64_t const offset : ::crucible::test::function_offsets<kMostPrograms>(object, index)) {
        if (entries.append(offset / kInstructionBytes).is_err()) {
            ::fixy::fatal("a section holds more programs than the list of entries");
        }
    }
    bool const has_instructions =
        ::crucible::test::bytes_of(object, ::crucible::test::section_at(object, index)).size() >= kInstructionBytes;
    if (entries.size() == 0 && has_instructions && entries.append(0).is_err()) {
        ::fixy::fatal("an empty list holds no entry");
    }
    return entries;
}

// The entry of a text of one program at its first instruction.
[[nodiscard]] Entries first_entry() noexcept {
    Entries entries{};
    if (entries.append(0).is_err()) ::fixy::fatal("an empty list holds no entry");
    return entries;
}

// Compares the writes of each program section of object with ring.
void expect_ring_writes(perf::ForeignBytes object, RingWriter const& ring) noexcept {
    elf::ElfImage const image = ::crucible::test::object_image(perf::view_bytes(object));
    std::size_t writes = 0;
    for (std::uint32_t index = 0; index < image.section_count(); ++index) {
        elf::SectionHeader const section = ::crucible::test::section_at(image, elf::SectionIndex{index});
        if (!elf::has_flag(section, elf::SectionFlag::instructions)) continue;
        writes += count_committed_writes(::crucible::test::bytes_of(image, section),
                                         entries_of(image, elf::SectionIndex{index}), ring)
                      .expect("each write of the ring has the committed form");
    }
    if (writes != ring.writers) {
        ::fixy::report(::fixy::Sink::Err, "  {}: {} committed writes, and {} programs write the ring\n", ring.name,
                       writes, ring.writers);
    }
    CRUCIBLE_TEST_ASSERT(kTest, writes == ring.writers);
    ::fixy::check::pass(kTest, "  {}: {} committed writes\n", ring.name, writes);
}

void test_each_ring_program_commits_its_slots() {
    // off_cpu_ns, tid, on_cpu and ts_ns.
    expect_ring_writes(perf::sched_switch_bpf_object(),
                       RingWriter{.name = "sched_switch", .writers = 1, .commit_offset = 24, .field_bytes = 24});
    expect_ring_writes(perf::sched_tp_btf_bpf_object(),
                       RingWriter{.name = "sched_tp_btf", .writers = 1, .commit_offset = 24, .field_bytes = 24});
    // duration_ns, tid, syscall_nr and ts_ns.
    expect_ring_writes(perf::syscall_latency_bpf_object(),
                       RingWriter{.name = "syscall_latency", .writers = 1, .commit_offset = 24, .field_bytes = 24});
    expect_ring_writes(perf::syscall_tp_btf_bpf_object(),
                       RingWriter{.name = "syscall_tp_btf", .writers = 1, .commit_offset = 24, .field_bytes = 24});
    // futex_addr, wait_ns, tid and ts_ns.
    expect_ring_writes(perf::lock_contention_bpf_object(),
                       RingWriter{.name = "lock_contention", .writers = 1, .commit_offset = 32, .field_bytes = 28});
    // ip, tid, event_type and ts_ns, in each of the eight programs.
    expect_ring_writes(perf::pmu_sample_bpf_object(),
                       RingWriter{.name = "pmu_sample", .writers = 8, .commit_offset = 24, .field_bytes = 21});
    ::fixy::check::pass(kTest, "  test_each_ring_program_commits_its_slots: PASSED\n");
}

// The reads of the first element of the program of the section of name.
[[nodiscard]] ElementReads reads_of_section(perf::ForeignBytes object, ::fixy::TextView name) noexcept {
    elf::ElfImage const image = ::crucible::test::object_image(perf::view_bytes(object));
    elf::SectionIndex const index = image.find_section(name).expect("the object holds the program section");
    return reads_of_first_element(::crucible::test::bytes_of(image, ::crucible::test::section_at(image, index)),
                                  entries_of(image, index));
}

void test_no_program_reads_a_deleted_element() {
    CRUCIBLE_TEST_ASSERT(kTest,
                         reads_of_section(perf::lock_contention_bpf_object(), "tracepoint/syscalls/sys_exit_futex")
                             == ElementReads::before_delete_only);
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_section(perf::syscall_latency_bpf_object(), "tracepoint/raw_syscalls/sys_exit")
                                    == ElementReads::before_delete_only);
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_section(perf::syscall_tp_btf_bpf_object(), "tp_btf/sys_exit")
                                    == ElementReads::before_delete_only);
    ::fixy::check::pass(kTest, "  test_no_program_reads_a_deleted_element: PASSED\n");
}

// The ring of the texts below: the commit word at offset 8 of the record,
// and 8 bytes of fields.  r8 holds the record and r9 the header of the ring.
inline constexpr RingWriter kTextRing{.name = "text", .writers = 1, .commit_offset = 8, .field_bytes = 8};

template <std::size_t N>
[[nodiscard]] ::fixy::Option<std::size_t> commits_of(::fixy::FixedArray<unsigned char, N> const& text) noexcept {
    return count_committed_writes(text.view(), first_entry(), kTextRing);
}

// Each text is the encoding of some instructions, one for each row.  The
// register byte holds the source in its high half and the destination in its
// low half.  A jump goes to the row after it plus its offset.
void test_the_walks_refuse_a_wrong_text() {
    // Two takes, the dropped count on the path that takes no slot, and the
    // field and the exchange on the path that takes it.
    ::fixy::FixedArray<unsigned char, 72> const committed{
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 4, 0, 0,    0, 0, 0,  // if r0 == 0 goto +4
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(committed).value_or(0) == 1);

    // The write that the compare-exchange replaced: an exchange to zero, the
    // field, and an exchange of the commit word.
    ::fixy::FixedArray<unsigned char, 32> const exchange_to_zero{
        0xB7, 0x01, 0, 0, 0,    0, 0, 0,  // r1 = 0
        0xDB, 0x10, 8, 0, 0xE1, 0, 0, 0,  // r1 = xchg_64(r0 + 8, r1)
        0x7B, 0x60, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r0 + 0) = r6
        0xDB, 0x70, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r0 + 8, r7)
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(exchange_to_zero).is_none());

    // The last store is plain, so the write does not end.
    ::fixy::FixedArray<unsigned char, 56> const plain_commit{
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0x7B, 0x78, 8, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 8) = r7
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(plain_commit).is_none());

    // The path that takes no slot counts no dropped event.
    ::fixy::FixedArray<unsigned char, 48> const uncounted_drop{
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 1, 0, 0,    0, 0, 0,  // if r0 == 0 goto +1
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(uncounted_drop).is_none());

    // The field store is before the compare-exchange.
    ::fixy::FixedArray<unsigned char, 56> const field_first{
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(field_first).is_none());

    // The compare-exchange is of another word of the record.
    ::fixy::FixedArray<unsigned char, 56> const other_word{
        0xDB, 0x58, 16, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 16, r0, r5)
        0x15, 0x00, 2,  0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8,  0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0,  0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0,  0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8,  0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0,  0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(other_word).is_none());

    // A third compare-exchange after two that did not take the slot.
    ::fixy::FixedArray<unsigned char, 88> const third_take{
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 6, 0, 0,    0, 0, 0,  // if r0 == 0 goto +6
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 4, 0, 0,    0, 0, 0,  // if r0 == 0 goto +4
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(third_take).is_none());

    // After the dropped count, the path stores to other memory, as the
    // statistics of a program do.
    ::fixy::FixedArray<unsigned char, 64> const store_after_drop{
        0xDB, 0x58, 8,  0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 3,  0, 0,    0, 0, 0,  // if r0 == 0 goto +3
        0xDB, 0x19, 8,  0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x7B, 0x69, 16, 0, 0,    0, 0, 0,  // *(u64 *)(r9 + 16) = r6
        0x95, 0x00, 0,  0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0,  0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8,  0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0,  0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(store_after_drop).value_or(0) == 1);

    // After the dropped count, the path exchanges the commit word.
    ::fixy::FixedArray<unsigned char, 64> const exchange_after_drop{
        0xDB, 0x58, 8, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 3, 0, 0,    0, 0, 0,  // if r0 == 0 goto +3
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(exchange_after_drop).is_none());

    // A walk with a bound of two steps refuses the committed write, and it
    // reports the bound.
    CRUCIBLE_TEST_ASSERT(kTest, count_committed_writes(committed.view(), first_entry(), kTextRing, 2).is_none());
    ::fixy::check::pass(kTest, "  test_the_walks_refuse_a_wrong_text: PASSED\n");
}

// The three shapes of the code of GCC: the record pointer on the stack, the
// commit tail out of line, and the address of the commit word in a register.
// Each shape has a text that keeps the form and a text that breaks it.
void test_the_walks_follow_the_shapes_of_gcc() {
    // The record pointer goes to the stack, and the write reads it back.
    ::fixy::FixedArray<unsigned char, 72> const spilled_pointer{
        0x7B, 0x8A, 0xF8, 0xFF, 0,    0, 0, 0,  // *(u64 *)(r10 - 8) = r8
        0x79, 0xA1, 0xF8, 0xFF, 0,    0, 0, 0,  // r1 = *(u64 *)(r10 - 8)
        0xDB, 0x51, 8,    0,    0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r1 + 8, r0, r5)
        0x15, 0x00, 2,    0,    0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8,    0,    0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
        0x7B, 0x61, 0,    0,    0,    0, 0, 0,  // *(u64 *)(r1 + 0) = r6
        0xDB, 0x71, 8,    0,    0xE1, 0, 0, 0,  // r7 = xchg_64(r1 + 8, r7)
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(spilled_pointer).value_or(0) == 1);

    // A store through the pointer from the stack before the take.
    ::fixy::FixedArray<unsigned char, 72> const spilled_store_first{
        0x7B, 0x8A, 0xF8, 0xFF, 0,    0, 0, 0,  // *(u64 *)(r10 - 8) = r8
        0x79, 0xA1, 0xF8, 0xFF, 0,    0, 0, 0,  // r1 = *(u64 *)(r10 - 8)
        0x7B, 0x61, 0,    0,    0,    0, 0, 0,  // *(u64 *)(r1 + 0) = r6
        0xDB, 0x51, 8,    0,    0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r1 + 8, r0, r5)
        0x15, 0x00, 2,    0,    0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8,    0,    0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
        0xDB, 0x71, 8,    0,    0xE1, 0, 0, 0,  // r7 = xchg_64(r1 + 8, r7)
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(spilled_store_first).is_none());

    // The commit tail is after the exit, and it jumps back to the exit.
    ::fixy::FixedArray<unsigned char, 64> const tail_out_of_line{
        0xDB, 0x58, 8,    0,    0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 3,    0,    0,    0, 0, 0,  // if r0 == 0 goto +3
        0xDB, 0x19, 8,    0,    0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0xB7, 0x00, 0,    0,    0,    0, 0, 0,  // r0 = 0
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
        0x7B, 0x68, 0,    0,    0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x78, 8,    0,    0xE1, 0, 0, 0,  // r7 = xchg_64(r8 + 8, r7)
        0x05, 0x00, 0xFB, 0xFF, 0,    0, 0, 0,  // goto -5
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(tail_out_of_line).value_or(0) == 1);

    // The tail out of line jumps back to the exit with no exchange.
    ::fixy::FixedArray<unsigned char, 56> const tail_skips_exchange{
        0xDB, 0x58, 8,    0,    0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r8 + 8, r0, r5)
        0x15, 0x00, 3,    0,    0,    0, 0, 0,  // if r0 == 0 goto +3
        0xDB, 0x19, 8,    0,    0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0xB7, 0x00, 0,    0,    0,    0, 0, 0,  // r0 = 0
        0x95, 0x00, 0,    0,    0,    0, 0, 0,  // exit
        0x7B, 0x68, 0,    0,    0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0x05, 0x00, 0xFC, 0xFF, 0,    0, 0, 0,  // goto -4
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(tail_skips_exchange).is_none());

    // The address of the commit word is in r3, and each atomic takes r3 + 0.
    ::fixy::FixedArray<unsigned char, 72> const computed_address{
        0xBF, 0x83, 0, 0, 0,    0, 0, 0,  // r3 = r8
        0x07, 0x03, 0, 0, 8,    0, 0, 0,  // r3 += 8
        0xDB, 0x53, 0, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r3 + 0, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x68, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r8 + 0) = r6
        0xDB, 0x73, 0, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r3 + 0, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(computed_address).value_or(0) == 1);

    // A plain store of the commit word through the address in r3.
    ::fixy::FixedArray<unsigned char, 72> const computed_commit_store{
        0xBF, 0x83, 0, 0, 0,    0, 0, 0,  // r3 = r8
        0x07, 0x03, 0, 0, 8,    0, 0, 0,  // r3 += 8
        0xDB, 0x53, 0, 0, 0xF1, 0, 0, 0,  // r0 = cmpxchg_64(r3 + 0, r0, r5)
        0x15, 0x00, 2, 0, 0,    0, 0, 0,  // if r0 == 0 goto +2
        0xDB, 0x19, 8, 0, 0x01, 0, 0, 0,  // r1 = atomic_fetch_add((u64 *)(r9 + 8), r1)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
        0x7B, 0x63, 0, 0, 0,    0, 0, 0,  // *(u64 *)(r3 + 0) = r6
        0xDB, 0x73, 0, 0, 0xE1, 0, 0, 0,  // r7 = xchg_64(r3 + 0, r7)
        0x95, 0x00, 0, 0, 0,    0, 0, 0,  // exit
    };
    CRUCIBLE_TEST_ASSERT(kTest, commits_of(computed_commit_store).is_none());
    ::fixy::check::pass(kTest, "  test_the_walks_follow_the_shapes_of_gcc: PASSED\n");
}

void test_the_element_walk_follows_the_stack() {
    // The load after the delete reads the element that r7 names.
    ::fixy::FixedArray<unsigned char, 40> const read_after_delete{
        0x85, 0x00, 0, 0, 1, 0, 0, 0,  // call map_lookup_elem
        0xBF, 0x07, 0, 0, 0, 0, 0, 0,  // r7 = r0
        0x79, 0x08, 8, 0, 0, 0, 0, 0,  // r8 = *(u64 *)(r0 + 8)
        0x85, 0x00, 0, 0, 3, 0, 0, 0,  // call map_delete_elem
        0x79, 0x71, 0, 0, 0, 0, 0, 0,  // r1 = *(u64 *)(r7 + 0)
    };
    CRUCIBLE_TEST_ASSERT(kTest,
                         reads_of_first_element(read_after_delete.view(), first_entry()) == ElementReads::after_delete);

    // The load after the delete reads a slot of the stack that holds no
    // element.
    ::fixy::FixedArray<unsigned char, 40> const read_of_the_stack{
        0x85, 0x00, 0,    0,    1, 0, 0, 0,  // call map_lookup_elem
        0xBF, 0x07, 0,    0,    0, 0, 0, 0,  // r7 = r0
        0x79, 0x08, 8,    0,    0, 0, 0, 0,  // r8 = *(u64 *)(r0 + 8)
        0x85, 0x00, 0,    0,    3, 0, 0, 0,  // call map_delete_elem
        0x79, 0xA1, 0xE8, 0xFF, 0, 0, 0, 0,  // r1 = *(u64 *)(r10 - 24)
    };
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_first_element(read_of_the_stack.view(), first_entry())
                                    == ElementReads::before_delete_only);

    // The element goes to the stack before the delete, and the load after the
    // delete reads it back.
    ::fixy::FixedArray<unsigned char, 48> const element_on_the_stack{
        0x85, 0x00, 0,    0,    1, 0, 0, 0,  // call map_lookup_elem
        0x7B, 0x0A, 0xF8, 0xFF, 0, 0, 0, 0,  // *(u64 *)(r10 - 8) = r0
        0x79, 0x08, 8,    0,    0, 0, 0, 0,  // r8 = *(u64 *)(r0 + 8)
        0x85, 0x00, 0,    0,    3, 0, 0, 0,  // call map_delete_elem
        0x79, 0xA7, 0xF8, 0xFF, 0, 0, 0, 0,  // r7 = *(u64 *)(r10 - 8)
        0x79, 0x71, 0,    0,    0, 0, 0, 0,  // r1 = *(u64 *)(r7 + 0)
    };
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_first_element(element_on_the_stack.view(), first_entry())
                                    == ElementReads::after_delete);

    // A walk with a bound of two steps does not pass the text.
    CRUCIBLE_TEST_ASSERT(kTest, reads_of_first_element(read_of_the_stack.view(), first_entry(), 2)
                                    == ElementReads::walk_failed);
    ::fixy::check::pass(kTest, "  test_the_element_walk_follows_the_stack: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_ring_writers:\n");
    test_the_walks_refuse_a_wrong_text();
    test_the_walks_follow_the_shapes_of_gcc();
    test_the_element_walk_follows_the_stack();
    test_each_ring_program_commits_its_slots();
    test_no_program_reads_a_deleted_element();
    ::fixy::check::pass(kTest, "test_bpf_ring_writers: all PASSED\n");
    return 0;
}
