// The probes of the shape check of the core families and of the linear
// values.
//
// The rule codegen-shapes (utils/assay/guard/engines/elf/codegen_shapes.py) reads the disassembly of this unit.  Each
// probe is a pair of functions.  The first function does one hot operation of a
// family of include/foundation/core, of fixy::Linear, of a counter of
// fixy/Mutation.h or of a permission token.
// The second function does the same work in the raw form that the family
// replaces: a std::atomic operation, a raw pointer loop, memcpy or memset, a
// std::unique_ptr or std::optional access, std::unreachable, a plain value,
// an empty class or a contract_assert.  The check compares the instructions of the two functions
// of each pair, and the probe of the pair in the rule declares the
// differences that the family function can add.
//
// test/shape/CMakeLists.txt compiles this unit with the flags of the
// foundation library.  Each build then compares the pairs with its own flags.
// Each function takes its operands as parameters, and the optimizer cannot
// fold an operand into the code.  Each function is [[gnu::used]] in an
// unnamed namespace.  The compiler then emits it with the signature that it
// declares, and its name stays in this unit.
//
// The raw forms are in one opt-out region of the class ORACLE.  Each raw form
// is the reference for the shape of its family operation, so it must stay raw.
// The one exception is a combinator of Option or Result: its reference is the
// hand match that it replaces, beside it, and the match has its own pair.
//
// A test build arms the consume tracker of fixy/Qtt.h on each unit, as a test
// oracle of the rule must-consume.  The probes read the Release form of a
// Linear in each build, so this unit takes back the flag of the build, and
// has_test_oracles of foundation/Platform.h is false in it.  The unit is an
// object of its own, and no target links it.
#undef CRUCIBLE_QTT_TRACK_CONSUME

// The probes of an owner read the pop and the push of the inline door
// (foundation/core/Storage.h) in each build.  Only a link of foundation gives this
// define, and this unit has no such link, so it states the define itself.  The
// assertion below the includes refuses the unit without it: a probe of the door would
// then compare two calls with the raw pop and the raw push, and find nothing.
#define CRUCIBLE_HEAP_DOOR_INLINE 1

#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Protocol.h>
#include <fixy/Qtt.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <fixy/concurrent/TurnWire.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/contracts/Post.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/CyclicCursor.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/OwnLines.h>
#include <foundation/core/Paired.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/RecallSlots.h>
#include <foundation/core/Seat.h>
#include <foundation/core/StreamLines.h>
#include <foundation/core/TurnLines.h>
#include <foundation/core/WindowStack.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/permissions/Permission.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <compare>
#include <expected>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <utility>

static_assert(foundation::core::detail::kIsHeapDoorInline,
              "the probes of an owner read the inline door: define CRUCIBLE_HEAP_DOOR_INLINE above the includes");

namespace dialog_probe {

// The one maker of the proofs of the wire of the probes of a dialog.  It stands in a named
// namespace, so the function that a receive calls has a symbol of its own.
struct DialogOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};

}  // namespace dialog_probe

namespace {

// A value of two words.  The cell of an Atomic holds it as one 64-bit integer.
struct WordPair final {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

struct Payload final {
    std::uint32_t value = 0;
};

// The brand of the Ref of a probe.  A brand is an empty class.
struct RefProbeBrand final {};

// A word that only moves.  An Option of it takes the owning form, and it has
// no linear marker, so the end of an Option of it drops it.
struct MovedWord final {
    std::uint64_t value = 0;

    constexpr explicit MovedWord(std::uint64_t word) noexcept : value{word} {}
    MovedWord(MovedWord&&) noexcept = default;
    MovedWord(MovedWord const&) = delete("a moved word only moves, so an Option of it takes the owning form");
    MovedWord& operator=(MovedWord&&) noexcept = default;
    MovedWord& operator=(MovedWord const&) = delete("a moved word only moves");
};

// A payload of 64 bytes.  An Option of it goes through memory.
struct Block64 final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    std::uint64_t fourth = 0;
    std::uint64_t fifth = 0;
    std::uint64_t sixth = 0;
    std::uint64_t seventh = 0;
    std::uint64_t eighth = 0;
};

enum class Kind : std::uint8_t {
    first,
    second,
    third,
    fourth
};

// An error of four bytes.
enum class Code32 : std::uint32_t {
    gone = 1,
    late = 2
};

// An error of one byte, and the error of a caller that takes it through an
// implicit conversion.
enum class Code8 : std::uint8_t {
    lost = 1
};

struct NetError8 final {
    Code8 code = Code8::lost;
    constexpr NetError8(Code8 from) noexcept : code{from} {}
};

// ── Atomic ──────────────────────────────────────────────────────────────────

[[gnu::used]] std::uint64_t atomic_load(fixy::Atomic<std::uint64_t> const& cell) noexcept {
    return cell.load_acquire();
}

[[gnu::used]] void atomic_store(fixy::Atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    cell.store_release(value);
}

[[gnu::used]] std::uint64_t atomic_exchange(fixy::Atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.exchange_acq_rel(value);
}

[[gnu::used]] bool atomic_cas(fixy::Atomic<std::uint64_t>& cell, std::uint64_t expected,
                              std::uint64_t desired) noexcept {
    return cell.cas_acq_rel(expected, desired).is_ok();
}

[[gnu::used]] bool atomic_cas_pair(fixy::Atomic<WordPair>& cell, WordPair expected, WordPair desired) noexcept {
    return cell.cas_acq_rel(expected, desired).is_ok();
}

[[gnu::used]] std::uint64_t atomic_fetch_add(fixy::Atomic<std::uint64_t>& cell, std::uint64_t delta) noexcept {
    return cell.fetch_add_acq_rel(delta);
}

[[gnu::used]] std::uint64_t atomic_fetch_sub(fixy::Atomic<std::uint64_t>& cell, std::uint64_t delta) noexcept {
    return cell.fetch_sub_acq_rel(delta);
}

[[gnu::used]] std::uint64_t atomic_fetch_or(fixy::Atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_or_acq_rel(bits);
}

[[gnu::used]] std::uint64_t atomic_fetch_and(fixy::Atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_and_acq_rel(bits);
}

[[gnu::used]] std::uint64_t atomic_fetch_max(fixy::Atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.fetch_max_acq_rel(value);
}

[[gnu::used]] std::uint64_t atomic_fetch_min(fixy::Atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.fetch_min_acq_rel(value);
}

[[gnu::used]] bool atomic_cas_weak(fixy::Atomic<std::uint64_t>& cell, std::uint64_t expected,
                                   std::uint64_t desired) noexcept {
    return cell.cas_weak_acq_rel(expected, desired).is_ok();
}

[[gnu::used]] std::uint64_t atomic_fetch_xor(fixy::Atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_xor_acq_rel(bits);
}

[[gnu::used]] std::uint64_t count_fetch_add(fixy::Atomic<std::uint64_t, fixy::Counter>& count,
                                            std::uint64_t delta) noexcept {
    return count.fetch_add_relaxed(delta);
}

[[gnu::used]] std::uint64_t count_load(fixy::Atomic<std::uint64_t, fixy::Counter> const& count) noexcept {
    return count.load_acquire();
}

[[gnu::used]] void tally_add(fixy::Tally& tally, std::uint64_t amount) noexcept { tally.add(amount); }

[[gnu::used]] std::uint64_t tally_read(fixy::Tally const& tally) noexcept { return tally.read(); }

[[gnu::used]] bool atomic_cas_seq_cst(fixy::Atomic<std::int64_t>& cell, std::int64_t expected,
                                      std::int64_t desired) noexcept {
    return cell.cas_seq_cst(expected, desired).is_ok();
}

// One claim of a ticket of a count, as a producer of a ring of many producers
// takes its ticket.
[[gnu::used]] std::uint64_t count_seed_claim(fixy::Atomic<std::uint64_t, fixy::Counter>& count) noexcept {
    auto seed = count.load_seed();
    while (!seed.cas_weak_relaxed(seed.value() + 1)) {}
    return seed.value();
}

[[gnu::used]] bool claim_is_held(fixy::Atomic<fixy::ThreadIdentity, fixy::ThreadClaim> const& claim) noexcept {
    return claim.is_held_by_caller();
}

[[gnu::used]] bool claim_try(fixy::Atomic<fixy::ThreadIdentity, fixy::ThreadClaim>& claim) noexcept {
    return claim.try_claim_by_caller();
}

// The bump of a WideMonotonic holds no compare: its type bounds the start and
// the step, so the bump cannot wrap the count.
[[gnu::used]] void wide_monotonic_bump(fixy::WideMonotonic<1>& counter) noexcept { counter.bump(); }

// The owner of a counter of one writer that a wide copy publishes, as a ring
// publishes its head and its tail.  Only the owner makes the proof of the
// one writer.
struct WidePublishOwner final {
    struct Role final {};
    using proof = fixy::SoleWriterProof<WidePublishOwner, Role>;
    using counter = fixy::AtomicMonotonic<std::uint64_t, proof>;
    static constexpr std::uint64_t kMaxStep = 1024;

    static void publish(counter& value, fixy::WideMonotonic<kMaxStep>& own,
                        fixy::WideStep<kMaxStep> const& step) noexcept {
        value.advance_sole_writer_by_wide_step(proof{}, own, step);
    }
};

// The publish of the one writer by a wide step holds no compare: the type of
// the copy bounds its start and the type of the step bounds the step.  The
// copy steps with one add, and the counter takes the copy with a release
// store.
[[gnu::used]] void wide_step_publish(WidePublishOwner::counter& counter,
                                     fixy::WideMonotonic<WidePublishOwner::kMaxStep>& own,
                                     fixy::WideStep<WidePublishOwner::kMaxStep> const& step) noexcept {
    WidePublishOwner::publish(counter, own, step);
}

// A read of a cyclic cursor holds no test of the end, and its step holds one
// compare: the test of the wrap.
[[gnu::used]] std::uint64_t
cyclic_cursor_read_step(foundation::core::CyclicCursor<std::uint64_t const>& cursor) noexcept {
    std::uint64_t const value = *cursor;
    static_cast<void>(cursor.step());
    return value;
}

[[gnu::used]] std::uint64_t cache_line_load(fixy::CacheLine<fixy::Atomic<std::uint64_t>> const& line) noexcept {
    return line->load_acquire();
}

// The cell of one writer.  The proof is a token of one word, its run-time id,
// and the read and the write of the writer compare it with the id that the
// cell keeps.  A fresh brand stays in the scope that made it, so no alias
// names the writer.
// Each probe names its cell in its first parameter, and the second parameter
// takes the writer of that cell.
struct ShapeHeadRole final {};

template <class CellReference>
struct writer_of;

template <class T, class Writer>
struct writer_of<fixy::Atomic<T, Writer> const&> {
    using type = Writer;
};

template <class T, class Writer>
struct writer_of<fixy::Atomic<T, Writer>&> {
    using type = Writer;
};

[[gnu::used]] std::uint64_t
sole_load_owned(fixy::Atomic<std::uint64_t, decltype(fixy::mint_sole_writer<ShapeHeadRole>())> const& cell,
                typename writer_of<decltype(cell)>::type const& writer) noexcept {
    return cell.load_owned(writer);
}

[[gnu::used]] void sole_store(fixy::Atomic<std::uint64_t, decltype(fixy::mint_sole_writer<ShapeHeadRole>())>& cell,
                              typename writer_of<decltype(cell)>::type const& writer, std::uint64_t value) noexcept {
    cell.store_release(writer, value);
}

[[gnu::used]] std::uint64_t
sole_load(fixy::Atomic<std::uint64_t, decltype(fixy::mint_sole_writer<ShapeHeadRole>())> const& cell) noexcept {
    return cell.load_acquire();
}

// A seat number that is never zero, a value that keeps an invariant.  Its
// word is the number, and zero is its empty word and the empty value of its
// niche, so the cell of an Option of a seat holds one 32-bit word.  The
// optimizer then removes the check of the niche on a load and the check of
// the empty word on a store.
class ShapeSeat final {
    std::uint32_t number_ = 1;
    constexpr explicit ShapeSeat(std::uint32_t number) noexcept : number_{number} {}

public:
    constexpr ShapeSeat(ShapeSeat const&) noexcept = default;
    constexpr ShapeSeat& operator=(ShapeSeat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }
    [[nodiscard]] static constexpr ShapeSeat niche_empty(fixy::niche_key<ShapeSeat> const&) noexcept {
        return ShapeSeat{0};
    }
    [[nodiscard]] constexpr bool is_niche_empty(fixy::niche_key<ShapeSeat> const&) const noexcept {
        return number_ == 0;
    }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr ShapeSeat from_atomic_word(fixy::atomic_word_key<ShapeSeat> const&,
                                                              atomic_word_type word) noexcept {
        return ShapeSeat{word};
    }
};

[[gnu::used]] fixy::Option<ShapeSeat> word_option_load(fixy::Atomic<fixy::Option<ShapeSeat>> const& cell) noexcept {
    return cell.load_acquire();
}

[[gnu::used]] void word_option_store(fixy::Atomic<fixy::Option<ShapeSeat>>& cell,
                                     fixy::Option<ShapeSeat> value) noexcept {
    cell.store_release(value);
}

// some of a size class is the byte of the class.  The niche of a class
// states that no door builds the byte zero, so the storage of a full Option
// tests no payload.
[[gnu::used]] fixy::Option<foundation::alloc::SizeClass>
size_class_some(foundation::alloc::SizeClass size_class) noexcept {
    return fixy::Option<foundation::alloc::SizeClass>::some(size_class);
}

// The class of a run-time size: the arithmetic of one formula, and one compare
// that gives zero for a size past the largest class.
[[gnu::used]] fixy::Option<foundation::alloc::SizeClass> size_class_of_bytes(std::size_t bytes) noexcept {
    return foundation::alloc::class_of_rounded_bytes(foundation::core::ByteCount{bytes});
}

// The cell of an Option of a Ref holds the pointer of the object, and the
// null pointer is the empty Option.
using ShapeRefOption = fixy::Option<fixy::Ref<Payload, RefProbeBrand>>;

[[gnu::used]] ShapeRefOption ref_option_load(fixy::Atomic<ShapeRefOption> const& cell) noexcept {
    return cell.load_acquire();
}

[[gnu::used]] void ref_option_store(fixy::Atomic<ShapeRefOption>& cell, ShapeRefOption value) noexcept {
    cell.store_release(value);
}

// ── The lines of a dialog ───────────────────────────────────────────────────

using DialogLines = foundation::core::TurnLines<std::uint64_t>;

[[gnu::used]] void turn_publish(DialogLines& lines, foundation::core::TurnCount turn, std::uint64_t item) noexcept {
    lines.publish(turn, item);
}

[[gnu::used]] void turn_own_ahead(DialogLines const& lines, foundation::core::TurnCount turn) noexcept {
    lines.own_ahead(turn);
}

[[gnu::used]] fixy::Option<std::uint64_t> turn_look(DialogLines const& lines, foundation::core::TurnCount turn,
                                                    DialogLines::LookIndex at) noexcept {
    return lines.look(turn, at);
}

[[gnu::used]] fixy::Option<std::uint64_t> turn_poll(DialogLines const& lines,
                                                    foundation::core::TurnCount turn) noexcept {
    return lines.poll(turn);
}

// ── The slots that a second thread can recall ───────────────────────────────

struct RecalledWord final {
    std::uint64_t value = 0;
};
using RecalledBin = foundation::core::RecallSlots<foundation::core::Ref<RecalledWord>, 1>;

[[gnu::used]] fixy::Option<fixy::Ref<RecalledWord>> recall_slot_take(RecalledBin& bin) noexcept {
    return bin.take(fixy::index<0>());
}

[[gnu::used]] fixy::Option<fixy::Ref<RecalledWord>> recall_slot_put(RecalledBin& bin,
                                                                    fixy::Ref<RecalledWord> word) noexcept {
    return bin.put(fixy::index<0>(), word);
}

// Plain state behind a gate.
struct RecalledCount final {
    foundation::core::RecallGate<> gate{};
    std::uint64_t held = 0;
};

[[gnu::used]] bool recall_gate_own(RecalledCount& count) noexcept {
    return count.gate.own([&count]() noexcept { ++count.held; });
}

using dialog_probe::DialogOwner;
using DialogWire = fixy::concurrent::TurnWire<std::uint64_t, std::uint64_t, DialogOwner>;

[[gnu::used]] void dialog_send(DialogWire& wire, DialogWire::AskerPosition& own, std::uint64_t item) noexcept {
    wire.ask_proven(DialogOwner::prove<DialogWire::asker_proof>(), own, item);
}

// The looks of a receive stand in one function for all sites, so this probe holds the part
// that each site has: the check of the turn, and the call.
[[gnu::used]] bool dialog_hear(DialogWire const& wire, DialogWire::AskerPosition& own) noexcept {
    return wire.try_hear_answer_proven(DialogOwner::prove<DialogWire::asker_proof>(), own).is_some();
}

// ── The lines of a stream ───────────────────────────────────────────────────

// Eight items of three words fill a line of 192 bytes, which is no power of two.  The visit, the
// pop and the push of a stream ring go over such lines in the loop of their caller.  So each
// probe is a loop, and a division in the address of a line is an instruction of the loop.  The
// same door in a function of its own hides that cost.  The body of the visit is a chain over the
// items, so the optimizer keeps their order.
struct WideItem final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};
using WideLines = foundation::core::StreamLines<WideItem, 128, foundation::core::CountPlace::in_its_own_line>;

[[gnu::used]] std::uint64_t stream_lines_visit(WideLines const& lines, WideLines::LinePlace line,
                                               std::size_t count) noexcept {
    std::uint64_t mark = 0;
    for (std::size_t left = count; left != 0; --left) {
        lines.lend_line(line, [&mark](fixy::View<WideItem const> items) noexcept {
            for (WideItem const& item : items)
                mark = (mark << 1) ^ item.second;
        });
        line = line.next();
    }
    return mark;
}

[[gnu::used]] void stream_lines_pop(WideLines const& lines, WideLines::LinePlace line, std::size_t count,
                                    fixy::View<WideItem, 8> out) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        lines.load_line(line, out);
        line = line.next();
    }
}

[[gnu::used]] void stream_lines_push(WideLines& lines, WideLines::LinePlace line, std::size_t count,
                                     fixy::View<WideItem const, 8> items) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        lines.store_line(line, items);
        line = line.next();
    }
}

// Seven items of one word fill a line of 64 bytes with the count after them.  A side reads or
// writes that count for each line, and a mask in the address of a line is an instruction of the
// loop.  A count of zero ends a walk.
using CountedLines = foundation::core::StreamLines<std::uint64_t, 128, foundation::core::CountPlace::in_the_line>;

[[gnu::used]] std::uint64_t counted_lines_visit(CountedLines const& lines, CountedLines::LinePlace line) noexcept {
    std::uint64_t mark = 0;
    while (lines.published_count(line) != 0) {
        lines.lend_line(line, [&mark](fixy::View<std::uint64_t const> items) noexcept {
            for (std::uint64_t const item : items)
                mark = (mark << 1) ^ item;
        });
        line = line.next();
    }
    return mark;
}

[[gnu::used]] void counted_lines_pop(CountedLines const& lines, CountedLines::LinePlace line,
                                     fixy::View<std::uint64_t, 7> out) noexcept {
    while (lines.published_count(line) != 0) {
        lines.load_line(line, out);
        line = line.next();
    }
}

[[gnu::used]] void counted_lines_push(CountedLines& lines, CountedLines::LinePlace line, std::size_t count,
                                      fixy::View<std::uint64_t const, 7> items) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        lines.store_line(line, items);
        lines.publish(line, left);
        line = line.next();
    }
}

// ── Region ──────────────────────────────────────────────────────────────────

[[gnu::used]] std::uint32_t view_sum(fixy::View<std::uint32_t const> view) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t element : view) {
        sum += element;
    }
    return sum;
}

// The sink of the probes of a loop with an opaque call.  noipa keeps its body
// out of each caller, so a call of it is opaque, as a call of a function of a
// different unit is.
[[gnu::noipa]] void shape_sink(std::uint32_t element) noexcept { static_cast<void>(element); }

// A range-for over a View with an opaque call in its body.  The cursor stays
// in registers, so the loop tests the end one time for each step, and the
// optimizer removes the checks of the read and of the step.  The View has a
// fixed extent, so neither side tests for an empty run before the loop, and
// the compare reads the loop alone.
[[gnu::used]] void view_loop_opaque(fixy::View<std::uint32_t const, 64> view) noexcept {
    for (std::uint32_t const element : view) {
        shape_sink(element);
    }
}

// The next element of a cursor that a holder keeps in memory between two
// calls.  take_next tests the end one time, and the read and the step fold
// into that test.  The step comes before the opaque call.
[[gnu::used]] bool kept_cursor_next(::foundation::core::ViewCursor<std::uint32_t const>& cursor) noexcept {
    return take_next(cursor).match(
        [](auto element) noexcept {
            shape_sink(*element);
            return true;
        },
        [] noexcept { return false; });
}

[[gnu::used]] fixy::Option<fixy::View<std::uint32_t const>>
view_window(fixy::View<std::uint32_t const> view, std::size_t offset, std::size_t count) noexcept {
    return view.window(offset, count);
}

// The window that a read filled: the prefix of the count of the read, with no
// Option.
[[gnu::used]] fixy::View<std::uint32_t const> view_prefix_up_to(fixy::View<std::uint32_t const> view,
                                                                std::size_t count) noexcept {
    return view.prefix_up_to(count);
}

// The append path of a producer: the window of the run in the segment, then
// the copy of the run into the window.
[[gnu::used]] bool view_append(fixy::View<std::uint8_t> segment, std::size_t used,
                               fixy::View<std::uint8_t const> run) noexcept {
    bool is_appended = false;
    for (fixy::View<std::uint8_t> window : segment.window(used, run.size())) {
        is_appended = fixy::copy(window, run).is_ok();
    }
    return is_appended;
}

[[gnu::used]] void view_fill(fixy::View<std::uint8_t> view) noexcept { fixy::fill(view, std::uint8_t{0}); }

// A class of three words with members of 8, 4 and 1 byte, and the fill of a run of it.  The value
// comes from its three words, so no element goes through the frame.
struct ShapeSlot final {
    std::uint64_t bytes = 0;
    std::uint32_t birth = 0xFFFFFFFFU;
    std::uint32_t death = 0xFFFFFFFFU;
    std::int8_t dtype = -1;
    std::uint8_t device = 0;
    std::int8_t index = -1;
    fixy::FixedArray<std::uint8_t, 5> pad{};
};
[[gnu::used]] void class_run_fill(fixy::FixedArray<ShapeSlot, 5>& run) noexcept { run.fill(ShapeSlot{}); }

// The search of a View for a value: the scan of contains and of find.
[[gnu::used]] bool view_contains(fixy::View<std::uint32_t const> view, std::uint32_t value) noexcept {
    return view.contains(value);
}

// The brand of the run of the copy probe.
struct ShapeRunBrand final {};

// A copy of a part of the run of a frame to a different place of the same
// run, as a reader moves the rest of its buffer to the front: the fit test of
// the two windows and one memmove.
[[gnu::used]] bool view_mut_copy_within(fixy::ViewMut<std::uint32_t, ShapeRunBrand>& run, std::size_t source,
                                        std::size_t count, std::size_t target) noexcept {
    return fixy::copy_within(run, fixy::CopySource{fixy::ElementCount{source}}, fixy::ElementCount{count},
                             fixy::CopyTarget{fixy::ElementCount{target}})
        .is_ok();
}

[[gnu::used]] std::uint32_t fixed_array_at(::foundation::core::FixedArray<std::uint32_t, 16> const& array,
                                           fixy::Index<16> position) noexcept {
    return array.at(position);
}

// The brand of the holder of the element probes.
struct ShapeElementBrand final {};

// The or of a bit into one element of a HeapArray through the element door of
// its holder Keyed, which is the one door that writes a plain element of a
// HeapArray in place.  A position at or past the count takes the fatal exit,
// as the write through get() and expect did.
[[gnu::used]] void heap_array_with_element(
    ::foundation::core::Keyed<::foundation::core::HeapArray<std::uint32_t>, ShapeElementBrand>& array,
    std::size_t position, std::uint32_t bit) noexcept {
    array.with_element(
        position, [bit](std::uint32_t& element) noexcept { element |= bit; },
        [] noexcept { ::foundation::core::fatal("the probe gets a position below the count"); });
}

// The or of a bit into the element of a masked key of a MaskedArray through
// the element door of its holder Keyed.  An array that holds no storage has
// the mask zero, so the or works on the null page and faults, as a read
// through at_masked does.
[[gnu::used]] void masked_array_with_masked(
    ::foundation::core::Keyed<::foundation::core::MaskedArray<std::uint32_t>, ShapeElementBrand>& array,
    std::uint64_t key_of_element, std::uint32_t bit) noexcept {
    array.with_masked(key_of_element, [bit](std::uint32_t& element) noexcept { element |= bit; });
}

// The or of a bit into one element of a HeapArray through the update door.
// A position at or past the count takes the fatal exit.
[[gnu::used]] void heap_array_update(::foundation::core::HeapArray<std::uint32_t>& array, std::size_t position,
                                     std::uint32_t bit) noexcept {
    array.update(position, [bit](std::uint32_t& element) noexcept { element |= bit; });
}

// The or of a bit into the element of a masked key of a MaskedArray through
// the update door.  An array that holds no storage has the mask zero, so the
// or works on the null page and faults, as a read through at_masked does.
[[gnu::used]] void masked_array_update_masked(::foundation::core::MaskedArray<std::uint32_t>& array, std::uint64_t key,
                                              std::uint32_t bit) noexcept {
    array.update_masked(key, [bit](std::uint32_t& element) noexcept { element |= bit; });
}

// Two arrays of a batch, as the batch of the drain stage holds them.  Each array has
// 512 bytes, so its copy is a call with the flags of each build.  A door keeps a copy of
// at most 256 bytes in line, and the raw form calls memmove for 256 bytes at -O1.
struct ShapeBatch final {
    ::foundation::core::FixedArray<std::uint64_t, 64> words{};
    ::foundation::core::FixedArray<std::uint32_t, 128> halves{};
};

// The fill of a batch: a copy of a run into each array of the batch, each
// through its value door.
[[gnu::used]] void fixed_array_copy_from(ShapeBatch& batch, fixy::View<std::uint64_t const, 64> words,
                                         fixy::View<std::uint32_t const, 128> halves) noexcept {
    batch.words.copy_from(words);
    batch.halves.copy_from(halves);
}

// The brands of the holders of the probes, one for each holder.
struct ShapeWordsBrand final {};
struct ShapeHalvesBrand final {};
struct ShapeSourceBrand final {};
struct ShapeTargetBrand final {};

// The batch of the probe below: each array stands in a holder Keyed with a
// brand of its own, as the batch of the drain stage holds its arrays.
struct HeldShapeBatch final {
    ::foundation::core::Keyed<::foundation::core::FixedArray<std::uint64_t, 64>, ShapeWordsBrand> words{};
    ::foundation::core::Keyed<::foundation::core::FixedArray<std::uint32_t, 128>, ShapeHalvesBrand> halves{};
};

// The pop of a batch of two holders, as the drain stage pops the ring: a copy
// of a run into each array of the batch, each through the frame door of its
// holder in place.  No door takes a key.  The outer body names the holder that
// it opens next, and no body reaches the batch.  The code is the two copies.
// At -O2 and -O3 the function also stores the pointers of its two source views
// on the stack.
[[gnu::used]] void keyed_holder_frame_pop(HeldShapeBatch& batch, fixy::View<std::uint64_t const, 64> words,
                                          fixy::View<std::uint32_t const, 128> halves) noexcept {
    batch.words.with_mut([&half_holder = batch.halves, words, halves](auto word_run) noexcept {
        half_holder.with_mut([&word_run, words, halves](auto half_run) noexcept {
            fixy::copy(std::move(word_run), words);
            fixy::copy(std::move(half_run), halves);
        });
    });
}

// An op that doubles its input, for write_each.
struct ShapeTwice final {
    int operator()(int const& value) const noexcept { return value * 2; }
};

// An op that adds its input to the element of the output, for update_each.
struct ShapeAdd final {
    int operator()(int const& old, int const& value) const noexcept { return old + value; }
};

// The brand of the holder of the heap array probe.
struct ShapeHeapBrand final {};

// The probes of the holders: each array stands in a holder Keyed with a brand
// of its own, and no door takes a key.

// The or of a bit into one word of the FixedArray of a holder through its
// element door.  The key of a holder is an empty member, so the door adds no
// load and no argument.
[[gnu::used]] void keyed_holder_with_element(
    ::foundation::core::Keyed<::foundation::core::FixedArray<std::uint64_t, 128>, ShapeElementBrand>& words,
    fixy::Index<128> position, std::uint64_t bit) noexcept {
    words.with_element(position, [bit](std::uint64_t& word) noexcept { word |= bit; });
}

// The holders of the probes of two frames, one brand for each holder.
using ShapeSourceHolder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 64>, ShapeSourceBrand>;
using ShapeTargetHolder = ::foundation::core::Keyed<::foundation::core::FixedArray<int, 64>, ShapeTargetBrand>;

// A copy from the frame of one holder into the frame of another: the two
// frames have two brands, so the copy is the one of two runs apart (the alias
// proof of foundation/core/Frame.h).
[[gnu::used]] void keyed_holder_frame_copy(ShapeSourceHolder& source, ShapeTargetHolder& target) noexcept {
    source.with_mut([&target](auto source_run) noexcept {
        target.with_mut(
            [&source_run](auto target_run) noexcept { ::foundation::core::copy(std::move(target_run), source_run); });
    });
}

// write_each from the frame of one holder into the frame of another: the two
// brands give the loop of restrict pointers.
[[gnu::used]] void keyed_holder_frame_write_each(ShapeSourceHolder& source, ShapeTargetHolder& target) noexcept {
    source.with_mut([&target](auto source_run) noexcept {
        target.with_mut([&source_run](auto target_run) noexcept {
            static_cast<void>(::foundation::core::write_each(std::move(target_run), ShapeTwice{}, source_run).is_ok());
        });
    });
}

// update_each from the frame of one holder into the frame of another: the
// door reads the output as its first input, so it takes the loop of plain
// pointers.
[[gnu::used]] void keyed_holder_frame_update_each(ShapeSourceHolder& source, ShapeTargetHolder& target) noexcept {
    source.with_mut([&target](auto source_run) noexcept {
        target.with_mut([&source_run](auto target_run) noexcept {
            static_cast<void>(::foundation::core::update_each(std::move(target_run), ShapeAdd{}, source_run).is_ok());
        });
    });
}

// A copy of a run into the FixedHeapArray of a holder through its frame door,
// as the metadata log writes its ring.  The array holds a pointer and a
// count, so the code loads the pointer and copies the run.
[[gnu::used]] void keyed_holder_heap_frame_copy(
    ::foundation::core::Keyed<::foundation::core::FixedHeapArray<std::uint64_t, 64>, ShapeHeapBrand>& target,
    fixy::View<std::uint64_t const, 64> words) noexcept {
    target.with_mut([words](auto run) noexcept { fixy::copy(std::move(run), words); });
}

// An element of eight words.
struct SlotOfWords {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    std::uint64_t fourth = 0;
    std::uint64_t fifth = 0;
    std::uint64_t sixth = 0;
    std::uint64_t seventh = 0;
    std::uint64_t eighth = 0;
};

// One element through the value door set, as the trace ring writes its slot.
[[gnu::used]] void fixed_array_set(fixy::FixedArray<std::uint64_t, 64>& array, fixy::Index<64> index,
                                   std::uint64_t value) noexcept {
    array.set(index, value);
}

// One word of an element of eight words through the update door.
[[gnu::used]] void fixed_array_update(fixy::FixedArray<SlotOfWords, 64>& array, fixy::Index<64> index,
                                      std::uint64_t word) noexcept {
    array.update(index, [word](SlotOfWords& slot) noexcept { slot.third += word; });
}

// A run into a window of a heap array through the value door copy_window, as
// the metadata log writes its ring.
[[gnu::used]] bool heap_array_copy_window(::foundation::core::FixedHeapArray<std::uint64_t, 64>& target,
                                          std::size_t start, fixy::View<std::uint64_t const> words) noexcept {
    return target.copy_window(start, words).is_ok();
}

// Eight words of one value through the build door, which builds the array in
// the object of the result.
[[gnu::used]] fixy::FixedArray<std::uint64_t, 8> build_array_words(std::uint64_t word) noexcept {
    return fixy::build_fixed_array<std::uint64_t, 8>([word](auto run) noexcept {
        for (std::uint64_t& element : run) {
            element = word;
        }
    });
}

// The open of a window of count elements through the window door, a read of
// its count, and its end, as the record of one op opens its frame of records.
[[gnu::used]] std::uint64_t window_loan_open(::foundation::core::WindowStack<std::uint64_t, 64>& stack,
                                             ::foundation::core::WindowCount count) noexcept {
    return stack.with_window(
        count, [](auto window) noexcept { return std::uint64_t{window.size()}; },
        [] noexcept { return std::uint64_t{0}; });
}

[[gnu::used]] fixy::Option<fixy::Index<16>> index_check(std::size_t position) noexcept {
    return fixy::Index<16>::check(position);
}

// The cyclic step of a ring of a power-of-two count and of another count.
[[gnu::used]] fixy::Index<8> index_next_cyclic(fixy::Index<8> index) noexcept { return index.next_cyclic(); }

[[gnu::used]] fixy::Index<5> index_next_cyclic_odd(fixy::Index<5> index) noexcept { return index.next_cyclic(); }

[[gnu::used]] fixy::Option<fixy::TextView> text_window(fixy::TextView text, std::size_t offset,
                                                       std::size_t count) noexcept {
    return text.window(offset, count);
}

// The query of a window: the two address ranges compared as integers.
[[gnu::used]] bool text_is_window_of(fixy::TextView part, fixy::TextView whole) noexcept {
    return fixy::is_window_of(fixy::WindowPartText{part}, fixy::WindowWholeText{whole});
}

// The value of the digits of a run of a text: a loop over the Option of the
// window of the run, and a loop over the characters of the window.
[[gnu::used]] std::uint32_t text_window_digits(fixy::TextView text, std::size_t offset, std::size_t count) noexcept {
    std::uint32_t value = 0;
    for (fixy::TextView run : text.window(offset, count)) {
        for (char const character : run) {
            value = value * 10u + static_cast<std::uint32_t>(character - '0');
        }
    }
    return value;
}

// The element of a View at a position, or zero past the count.
[[gnu::used]] std::uint32_t view_get(fixy::View<std::uint32_t const> view, std::size_t position) noexcept {
    return view.get(position).match([](auto element) noexcept { return *element; }, [] noexcept { return 0u; });
}

// The sum of a run of a View: a loop over the Option of the window of the
// run, and a loop over the elements of the window.
[[gnu::used]] std::uint32_t view_window_sum(fixy::View<std::uint32_t const> view, std::size_t offset,
                                            std::size_t count) noexcept {
    std::uint32_t sum = 0;
    for (fixy::View<std::uint32_t const> run : view.window(offset, count)) {
        for (std::uint32_t const element : run) {
            sum += element;
        }
    }
    return sum;
}

// The first and the last element of a run of four elements: a loop over the
// Option of the window<4>, and two reads at constant indexes of the run.
[[gnu::used]] std::uint32_t view_window_fixed(fixy::View<std::uint32_t const> view, std::size_t offset) noexcept {
    std::uint32_t value = 0;
    for (fixy::View<std::uint32_t const, 4> run : view.window<4>(offset)) {
        value = run.at(fixy::index<0>()) ^ run.at(fixy::index<3>());
    }
    return value;
}

[[gnu::used]] std::uint32_t view_reverse_sum(fixy::View<std::uint32_t const> view) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t element : view.reverse()) {
        sum += element;
    }
    return sum;
}

// Each run of two consecutive elements, with a step of one element.
[[gnu::used]] std::uint32_t view_windows_sum(fixy::View<std::uint32_t const> view) noexcept {
    std::uint32_t sum = 0;
    for (fixy::View<std::uint32_t const, 2> run : view.windows<2>()) {
        sum += run.at(fixy::index<0>()) ^ run.at(fixy::index<1>());
    }
    return sum;
}

// Each run of four elements, with a step of four elements.
[[gnu::used]] std::uint32_t view_chunks_sum(fixy::View<std::uint32_t const> view) noexcept {
    std::uint32_t sum = 0;
    for (fixy::View<std::uint32_t const, 4> run : view.chunks<4>()) {
        sum += run.at(fixy::index<0>()) ^ run.at(fixy::index<3>());
    }
    return sum;
}

// Each element of a View of a fixed extent with its proven index.
[[gnu::used]] std::uint32_t view_enumerate_sum(fixy::View<std::uint32_t const, 64> view) noexcept {
    std::uint32_t sum = 0;
    for (auto const [position, element] : view.enumerate()) {
        sum += *element * static_cast<std::uint32_t>(position.raw());
    }
    return sum;
}

// The pairs of two walks of one fixed extent: the type proves the counts
// equal, so the loop has no compare before its first step.
[[gnu::used]] std::uint32_t view_zip_fixed_sum(fixy::View<std::uint32_t const, 64> left,
                                               fixy::View<std::uint32_t const, 64> right) noexcept {
    std::uint32_t sum = 0;
    for (auto const [first, second] : left.walk().zip(right.walk())) {
        sum += *first * *second;
    }
    return sum;
}

// The pairs of two walks of a dynamic extent: the compare of the counts, and
// the fold over the pairs.  The fold pushes each pair through the walk.  The
// cursor loop of a zip has the pair view_zip_fixed_sum.
[[gnu::used]] std::uint32_t view_zip_sum(fixy::View<std::uint32_t const> left,
                                         fixy::View<std::uint32_t const> right) noexcept {
    return left.walk()
        .try_zip(right.walk())
        .match(
            [](auto pairs) noexcept {
                return static_cast<decltype(pairs)&&>(pairs).fold(std::uint32_t{0},
                                                                  [](std::uint32_t sum, auto const& pair) noexcept {
                                                                      auto const& [first, second] = pair;
                                                                      return sum + *first * *second;
                                                                  });
            },
            [](fixy::LengthMismatch) noexcept { return std::uint32_t{0}; });
}

// ── The walks ───────────────────────────────────────────────────────────────
//
// Each terminal of a walk pushes each element through the nest of its stages,
// so a chain compiles to the loop of its raw form.  A float fold stays left
// to right: the raw loop and the chain multiply in lanes and add the products
// in order.

// The sum of the squares of a run of floats, left to right.
[[gnu::used]] float walk_map_fold_f32(fixy::View<float const> view) noexcept {
    return view.walk()
        .map([](float const& value) noexcept { return value * value; })
        .fold(0.0f, [](float sum, float square) noexcept { return sum + square; });
}

// The same over 32-bit words, whose add the optimizer can reorder.
[[gnu::used]] std::uint32_t walk_map_fold_u32(fixy::View<std::uint32_t const> view) noexcept {
    return view.walk()
        .map([](std::uint32_t const& value) noexcept { return value * value; })
        .fold(std::uint32_t{0}, [](std::uint32_t sum, std::uint32_t square) noexcept { return sum + square; });
}

// The count of the floats above a limit.
[[gnu::used]] std::size_t walk_filter_count_f32(fixy::View<float const> view) noexcept {
    return view.walk().filter([](float const& value) noexcept { return value > 0.5f; }).count();
}

// The count of the words that three divides.
[[gnu::used]] std::size_t walk_filter_count_u32(fixy::View<std::uint32_t const> view) noexcept {
    return view.walk().filter([](std::uint32_t const& value) noexcept { return value % 3 == 0; }).count();
}

// The dot product of two runs of one fixed extent, left to right.
[[gnu::used]] float walk_zip_fold_f32(fixy::View<float const, 64> left, fixy::View<float const, 64> right) noexcept {
    return left.walk()
        .zip(right.walk())
        .map([](auto const& pair) noexcept {
            auto const& [first, second] = pair;
            return *first * *second;
        })
        .fold(0.0f, [](float sum, float product) noexcept { return sum + product; });
}

// The dot product of two runs of a dynamic extent: the compare of the counts,
// and the loop over the pairs.
[[gnu::used]] float walk_try_zip_fold_f32(fixy::View<float const> left, fixy::View<float const> right) noexcept {
    return left.walk()
        .try_zip(right.walk())
        .match(
            [](auto pairs) noexcept {
                return static_cast<decltype(pairs)&&>(pairs)
                    .map([](auto const& pair) noexcept {
                        auto const& [first, second] = pair;
                        return *first * *second;
                    })
                    .fold(0.0f, [](float sum, float product) noexcept { return sum + product; });
            },
            [](fixy::LengthMismatch) noexcept { return -1.0f; });
}

// The hash of the first rank extents of a fixed array of 8: the shape of the
// loops of the record path over the extents of a tensor.
[[gnu::used]] std::uint64_t walk_limit_fold_u64(fixy::View<std::uint64_t const, 8> extents,
                                                std::uint8_t rank) noexcept {
    return extents.walk()
        .limit(fixy::ElementCount{rank})
        .fold(std::uint64_t{0xcbf29ce484222325ULL}, [](std::uint64_t hash, std::uint64_t const& extent) noexcept {
            return (hash ^ extent) * 0x100000001b3ULL;
        });
}

// A long exact chain: two maps on one side, a map on the other side, a zip, a
// map of the pair and a fold.
[[gnu::used]] std::uint32_t walk_long_chain_u32(fixy::View<std::uint32_t const, 64> left,
                                                fixy::View<std::uint32_t const, 64> right) noexcept {
    return left.walk()
        .map([](std::uint32_t const& value) noexcept { return value + 3; })
        .map([](std::uint32_t value) noexcept { return value * 5; })
        .zip(right.walk().map([](std::uint32_t const& value) noexcept { return value ^ 0x55u; }))
        .map([](auto const& pair) noexcept {
            auto const& [first, second] = pair;
            return first * second + 1;
        })
        .fold(std::uint32_t{0}, [](std::uint32_t sum, std::uint32_t term) noexcept { return sum + term; });
}

// A map, a filter, a limit and a fold: the stop of a limit of a walk of
// unknown count, inside a fold.
[[gnu::used]] std::uint32_t walk_filter_limit_fold_u32(fixy::View<std::uint32_t const> view,
                                                       std::uint32_t limit) noexcept {
    return view.walk()
        .map([](std::uint32_t const& value) noexcept { return value * 3; })
        .filter([](std::uint32_t const& value) noexcept { return value % 7 == 0; })
        .limit(fixy::ElementCount{limit})
        .fold(std::uint32_t{0}, [](std::uint32_t sum, std::uint32_t value) noexcept { return sum + value; });
}

// any_of after a map, over a run of a fixed extent: the stop of the push.
[[gnu::used]] bool walk_map_any_u32(fixy::View<std::uint32_t const, 64> view) noexcept {
    return view.walk()
        .map([](std::uint32_t const& value) noexcept { return value >> 3; })
        .any_of([](std::uint32_t const& shifted) noexcept { return shifted == 17; });
}

// all_of: the stop at the first refusal.
[[gnu::used]] bool walk_all_u32(fixy::View<std::uint32_t const> view) noexcept {
    return view.walk().all_of([](std::uint32_t const& value) noexcept { return value < 1000; });
}

// The sum of the words of each run of a run of runs, one run after the other.
[[gnu::used]] std::uint32_t walk_flat_map_fold_u32(fixy::View<fixy::View<std::uint32_t const> const> runs) noexcept {
    return runs.walk()
        .flat_map([](fixy::View<std::uint32_t const> const& run) noexcept { return run.walk(); })
        .fold(std::uint32_t{0}, [](std::uint32_t sum, std::uint32_t const& value) noexcept { return sum + value; });
}

// The cursor loop over a map: the counted loop of the View.
[[gnu::used]] float walk_map_fold_cursor_f32(fixy::View<float const> view) noexcept {
    float sum = 0.0f;
    for (float const square : view.walk().map([](float const& value) noexcept { return value * value; })) {
        sum += square;
    }
    return sum;
}

// The cursor loop over a filter: a scalar loop nest (the cursor loop of
// foundation/core/Walk.h).
[[gnu::used]] std::size_t walk_filter_count_cursor_f32(fixy::View<float const> view) noexcept {
    std::size_t kept = 0;
    for ([[maybe_unused]] float const& value :
         view.walk().filter([](float const& candidate) noexcept { return candidate > 0.5f; })) {
        ++kept;
    }
    return kept;
}

// The parallel columns of one branded scope, as a helper of the scope takes
// them: each column by value.  A probe function is compiled and never
// called, so its brand is a named empty class.
struct BrandedProbeBrand final {};
using BrandedColumn = fixy::BrandedView<std::uint32_t const, BrandedProbeBrand>;

// A loop over three parallel columns, with a release store of the sum of
// each row.  Each read keeps the base pointer of its column in a register,
// so the loop loads and stores no column on the stack.  The release store
// is one plain store on x86-64, and the vectorizer leaves the loop as it is
// on each side.
[[gnu::used]] void branded_columns(fixy::Atomic<std::uint32_t>& cell, BrandedColumn first, BrandedColumn second,
                                   BrandedColumn third) noexcept {
    for (auto const index : first.indices()) {
        cell.store_release(first.at(index) + second.at(index) + third.at(index));
    }
}

// An append into a FixedList: one compare of the count, the store of the
// element, and the step of the count.
[[gnu::used]] bool fixed_list_append(fixy::FixedList<std::uint32_t, 64>& list, std::uint32_t value) noexcept {
    return list.append(value).is_ok();
}

// The last element of a FixedList, or zero for an empty list.
[[gnu::used]] std::uint32_t fixed_list_take_last(fixy::FixedList<std::uint32_t, 64>& list) noexcept {
    return list.take_last().value_or(0u);
}

// The sum of the elements of a FixedArray: the loop of a raw pointer over the
// elements, with no test of the address of the array.
[[gnu::used]] std::uint32_t fixed_array_sum(::foundation::core::FixedArray<std::uint32_t, 16> const& array) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const element : array) {
        sum += element;
    }
    return sum;
}

// The sum of the elements of a HeapArray: the loop of a raw pointer up to the
// count, with no test of the pointer.
[[gnu::used]] std::uint32_t heap_array_sum(::foundation::core::HeapArray<std::uint32_t> const& array) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const element : array) {
        sum += element;
    }
    return sum;
}

// The end of a HeapArray that the caller gives: the take of its two words,
// the zero words in the source, and the test of the storage with a call of
// the release door with the bytes of the count.  A word is trivially
// destructible, so the release ends no element, and it tests no layout.
[[gnu::used]] void heap_array_end(::foundation::core::HeapArray<std::uint64_t>& held) noexcept {
    ::foundation::core::HeapArray<std::uint64_t> const ended{std::move(held)};
}

// A write of the storage of a pair: the loop of a raw pointer over the storage of the
// owner in the pair, with no move of the owner and no compare of its storage.
[[gnu::used]] void paired_storage_mut(
    ::foundation::core::Paired<::foundation::core::HeapArray<std::uint64_t>, fixy::View<std::uint64_t const>>& pair,
    std::uint64_t value) noexcept {
    pair.with_storage_mut([value](auto run) noexcept {
        for (std::uint64_t& element : run) {
            element = value;
        }
    });
}

// The sum of the elements of a FixedList: the loop of a raw pointer up to the
// count, with no test of the address of the list.
[[gnu::used]] std::uint32_t fixed_list_sum(fixy::FixedList<std::uint32_t, 64> const& list) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const element : list) {
        sum += element;
    }
    return sum;
}

// A copy of each window of a named list through a function that gives its end: the
// loop of two raw lists up to the count, with no copy of the source list.
[[gnu::used]] void fixed_list_map_copies(fixy::FixedList<foundation::ByteWindow, 8> const& list,
                                         fixy::FixedList<std::size_t, 8>& mapped) noexcept {
    mapped = fixy::map_list_copies(
        list, [](foundation::ByteWindow window) noexcept { return window.start().raw() + window.length().raw(); });
}

// The drain of a list that the caller gives up: the loop of a raw list, which reads
// each element in its slot, with no move of the list into a frame.
[[gnu::used]] std::uint32_t fixed_list_drain(fixy::FixedList<std::uint32_t, 64>& list) noexcept {
    std::uint32_t sum = 0;
    std::move(list).drain([&sum](std::uint32_t element) noexcept { sum += element; });
    return sum;
}

// ── The bit sets and the slot map ──────────────────────────────────────────

// The domains of the ids of a heap set and of the keys of a slot map, and the
// brand of the slot map of the probe.
struct ShapeSlotTag final {};
struct ShapeHandleTag final {};
struct ShapeMapBrand final {};

// test and set of a BitSet with an Index: the load of the word and the test
// or the write of the bit, with no bounds test.
[[gnu::used]] bool bit_set_test(fixy::BitSet<256> const& set, fixy::Index<256> index) noexcept {
    return set.test(index);
}

[[gnu::used]] void bit_set_set(fixy::BitSet<256>& set, fixy::Index<256> index) noexcept { set.set(index); }

// The lanes of a packed word of 16 bits: a domain key of a scoped enum.
enum class ShapeLane : std::uint8_t {
    first,
    last = 15
};

// test of a BitSet of 16 positions with a key of a scoped enum: the compare
// of the key with the count, and the shift and the mask of the word of 16
// bits.
[[gnu::used]] bool bit_set_lane_test(fixy::BitSet<16, ShapeLane> const& set, ShapeLane lane) noexcept {
    return set.test(lane);
}

// test of a HeapBitSet with an id: the compare of the id with the count, and
// the load of the word and the test of the bit.
[[gnu::used]] bool heap_bit_set_test(fixy::HeapBitSet<ShapeSlotTag> const& set, fixy::BitId<ShapeSlotTag> id) noexcept {
    return set.test(id);
}

// The packed word of the kinds of the scalar slots of an op: ten bits of tags
// and five bits of data slots.
struct ShapeTagsField final {};
struct ShapeDataField final {};
using ShapeKinds =
    fixy::PackedWord<std::uint16_t, fixy::BitField<ShapeTagsField, 10>, fixy::BitField<ShapeDataField, 5>>;

// get of a PackedWord: the shift and the mask of the word.
[[gnu::used]] std::uint8_t packed_word_get(ShapeKinds kinds) noexcept { return kinds.get<ShapeDataField>(); }

// with of a PackedWord: the compare of the value with the width of the field,
// and the mask and the or of the word.  A refused value gives zero.
[[gnu::used]] std::uint16_t packed_word_with(ShapeKinds kinds, std::uint8_t data) noexcept {
    std::uint16_t word = 0;
    for (ShapeKinds const changed : kinds.with<ShapeDataField>(data)) {
        word = changed.bits();
    }
    return word;
}

// get of a SlotMap: the compare of the identity of the key with the identity
// of the map, the load of the generation of the slot, its compare with the
// key, and the load of the value.
[[gnu::used]] std::uint32_t slot_map_get(fixy::SlotMap<std::uint32_t, ShapeHandleTag, ShapeMapBrand> const& map,
                                         fixy::SlotKey<ShapeHandleTag, ShapeMapBrand> key) noexcept {
    std::uint32_t value = 0;
    for (auto const found : map.get(key)) {
        value = *found;
    }
    return value;
}

// A holder of a map of eight slots, whose member tag gives the map its brand.
struct ShapeMapHolder final {
    struct[[= ::foundation::brand::arena_member_brand{}]] MapTag final {};
    fixy::SlotMap<std::uint32_t, ShapeHandleTag, MapTag> map;

    explicit ShapeMapHolder(foundation::core::Alloc const& alloc) noexcept
        : map{foundation::core::mint_member_slot_map<std::uint32_t, ShapeHandleTag, MapTag>(
              alloc, foundation::core::Quantity<foundation::core::unit::Element, std::uint32_t>{8})} {}
};

// The mint of a SlotMap into its holder: the call of the take, the call for the
// identity, and the stores of the fields of the state in the result.  No temporary holds
// the state, because the copy of one loads 32 bytes over stores of 8 and 4 bytes and
// waits for them (the copy of a state of foundation/core/Owner.h).
[[gnu::used]] ShapeMapHolder slot_map_mint(foundation::core::Alloc const& alloc) noexcept {
    return ShapeMapHolder{alloc};
}

// ── The owner core ──────────────────────────────────────────────────────────

// The release of a probe owner adds two words of its state to this cell, so
// the optimizer keeps each read of the state.
constinit fixy::Atomic<std::uint64_t> released_words{std::uint64_t{0}};

}  // namespace

// The owner of the probe owner_take_and_end is a class of the base, as the
// core asks of its Owner (OwnerOfTheBase of foundation/core/Owner.h).  No
// owner of the base has a state of three words with a release that makes no
// call: the release of a block checks its stored layout and calls the release
// door.  So the probe declares its own owner in a namespace of the base,
// inside a PROBE region.  The namespace is no detail namespace, so the probe
// names no private name of the base.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[measures-moves-core](declaration): the probe measures the moves of the core state of an owner through registers")

namespace foundation::core::shape_probe {

// The state of the probe owner on the core: three words, as the state of
// AlignedBytes.
struct ThreeWordState final {
    using owner_state_mark = OwnerStateMark;

    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;

    [[nodiscard]] static constexpr ThreeWordState emptied(ThreeWordState const& /*state*/) noexcept {
        return ThreeWordState{};
    }

    static void release(ThreeWordState const& state) noexcept {
        if (state.first != 0) static_cast<void>(released_words.fetch_add_acq_rel(state.second + state.third));
    }
};

class ThreeWordOwner final : public OwnerCore<ThreeWordState, ThreeWordOwner> {
public:
    ThreeWordOwner(ThreeWordOwner&&) noexcept = default;
    ThreeWordOwner& operator=(ThreeWordOwner&&) noexcept = default;

    [[nodiscard]] std::uint64_t second() const noexcept { return state_.second; }
};

}  // namespace foundation::core::shape_probe

namespace {

using ThreeWordOwner = foundation::core::shape_probe::ThreeWordOwner;

// The take of an owner out of its place, a read of one field, and the end of
// the owner through a const local.  The core moves the state through a local
// that is not const, so the state stays in registers, and no copy of it goes
// to the stack (the copy of a state of foundation/core/Owner.h).
[[gnu::used]] std::uint64_t owner_take_and_end(ThreeWordOwner& source) noexcept {
    ThreeWordOwner taken{std::move(source)};
    std::uint64_t const second = taken.second();
    ThreeWordOwner const ended{std::move(taken)};
    return second;
}

}  // namespace

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// Two mints of a block whose bytes hold no value, and their ends.  The mint,
// the constructor of the block and the take of its storage are always
// inline, so the fields stay in registers.  A function that is not always
// inline and has two calls in a unit stays out of line at -O1, as it does in
// a caller at its inline budget at -O3.  Its result then goes through memory
// one word at a time, and a caller that reads two fields with one 16-byte
// load waits for a store forward that cannot occur.  The two counts can swap
// with no change of the result.
[[gnu::used]] std::size_t aligned_bytes_mint_two(foundation::core::Alloc alloc, fixy::BlockBytes<64> first,
                                                 fixy::BlockBytes<64> second) noexcept {
    foundation::UnwrittenBytes<64> const one = foundation::mint_aligned_bytes(alloc, first);
    foundation::UnwrittenBytes<64> const two = foundation::mint_aligned_bytes(alloc, second);
    return one.size() + two.size();
}

// The output windows of one op through the door of a ViewMut, for a list of a run-time
// count.  The body adds the counts of the views, or the call gives the largest number
// for a refused list.
[[gnu::used]] std::size_t view_mut_lent_windows(fixy::ViewMut<std::uint8_t, ShapeRunBrand>& run,
                                                fixy::FixedList<foundation::ByteWindow, 8> const& windows) noexcept {
    return foundation::with_mut_windows<float>(std::move(run), windows,
                                               [](auto& views) noexcept {
                                                   std::size_t total = 0;
                                                   std::move(views).drain(
                                                       [&total](auto view) noexcept { total += view.size(); });
                                                   return total;
                                               })
        .value_or(~std::size_t{0});
}

// The output windows of one op with two outputs.  The probe builds the list
// of the two windows, so its count is two at compile time.  The door checks
// the two windows in one pass, and the body writes value into the first element
// of each window that holds one.
[[gnu::used]] bool aligned_bytes_two_windows(foundation::AlignedBytes<64>& block, foundation::ByteWindow first,
                                             foundation::ByteWindow second, float value) noexcept {
    fixy::FixedList<foundation::ByteWindow, 2> windows{};
    static_cast<void>(windows.append(first).is_ok());
    static_cast<void>(windows.append(second).is_ok());
    auto const write_first = [value](auto& views) noexcept {
        std::move(views).drain([value](auto view) noexcept {
            view.get_mut(0).match([value](auto element) noexcept { *element = value; }, []() noexcept {});
        });
    };
    auto [written, back] = foundation::with_mut_windows<float>(std::move(block), windows, write_first);
    block = std::move(back);
    return written.is_ok();
}

// The same two output windows through the door of a static count.  The
// FixedArray holds the two windows, and the body gets one ViewMut for each
// window as an argument.  The body writes value into the first element of
// each window that holds one.
[[gnu::used]] bool aligned_bytes_two_windows_static(foundation::AlignedBytes<64>& block,
                                                    fixy::FixedArray<foundation::ByteWindow, 2> const& windows,
                                                    float value) noexcept {
    auto const write_first = [value](auto first_view, auto second_view) noexcept {
        first_view.get_mut(0).match([value](auto element) noexcept { *element = value; }, []() noexcept {});
        second_view.get_mut(0).match([value](auto element) noexcept { *element = value; }, []() noexcept {});
    };
    auto [written, back] = foundation::with_mut_windows<float>(std::move(block), windows, write_first);
    block = std::move(back);
    return written.is_ok();
}

// The test of an Option of a block is the null test of the storage word.  The
// emptied state of the block is the empty value of the Option (the emptied
// niche of foundation/core/Owner.h), so the Option holds no tag.
[[gnu::used]] bool aligned_bytes_option_is_some(fixy::Option<foundation::AlignedBytes<64>> const& held) noexcept {
    return held.is_some();
}

// The move assignment of an Option of a block is the move assignment of the
// block: the two words of the source, the two zero words in the source, the
// old words of the target, the new words in the target, and the test of the
// old storage with a call of the release door.  The Option adds no tag.
[[gnu::used]] void aligned_bytes_option_move(fixy::Option<foundation::AlignedBytes<64>>& target,
                                             fixy::Option<foundation::AlignedBytes<64>>& source) noexcept {
    target = std::move(source);
}

// The end of an Option of a block that the caller gives is the take of the
// two words, the two zero words in the source, and the test of the storage
// with a call of the release door.
[[gnu::used]] void aligned_bytes_option_end(fixy::Option<foundation::AlignedBytes<64>>& held) noexcept {
    fixy::Option<foundation::AlignedBytes<64>> const ended{std::move(held)};
}

// The test of an Option of a Box is the null test of the address of its
// object.  The emptied state of the Box is the empty value of the Option (the
// emptied niche of foundation/core/Owner.h), so the Option holds no tag.
[[gnu::used]] bool box_option_is_some(fixy::Option<fixy::Box<Payload>> const& held) noexcept { return held.is_some(); }

// The move assignment of an Option of a Box is the move assignment of the
// Box: the address of the source, the null address in the source, the old
// address of the target, the new address in the target, and the test of the
// old address with a call of the release door.  The Option adds no tag.
[[gnu::used]] void box_option_move(fixy::Option<fixy::Box<Payload>>& target,
                                   fixy::Option<fixy::Box<Payload>>& source) noexcept {
    target = std::move(source);
}

// The end of an Option of a Box that the caller gives is the take of the
// address, the null address in the source, and the test of the address with
// a call of the release door.
[[gnu::used]] void box_option_end(fixy::Option<fixy::Box<Payload>>& held) noexcept {
    fixy::Option<fixy::Box<Payload>> const ended{std::move(held)};
}

// ── Ref, Choice and Report ──────────────────────────────────────────────────

[[gnu::used]] std::uint32_t box_read(fixy::Box<Payload>& box) noexcept { return box->value; }

// A read through an Immortal: one load of the address of its object, one test
// with a branch to a cold call, and the read.
[[gnu::used]] std::uint32_t immortal_read(foundation::core::Immortal<Payload>& holder) noexcept {
    return holder.get()->value;
}

// The fast paths of a bin of the heap state of the allocator: the load of
// head, one compare with a branch to the cold refill or flush, and the load or
// store of the block and of head.
[[gnu::used]] foundation::alloc::AddressWord heap_allocate(foundation::alloc::HeapState& heap) noexcept {
    return foundation::heap::RawHeap::allocate(foundation::effects::testing::test(), heap,
                                               foundation::alloc::SizeClass::constant<1>());
}

[[gnu::used]] void heap_release(foundation::alloc::HeapState& heap, foundation::alloc::AddressWord block) noexcept {
    foundation::heap::RawHeap::release(foundation::effects::testing::test(), heap,
                                       foundation::alloc::SizeClass::constant<1>(), block);
}

// The take of a constant layout in the unit of its owner: the read of the cell
// of the thread, and the pop of the bin of the class, which is a constant.  An
// empty bin calls the raw door.
[[gnu::used]] std::uint8_t& constant_block_take() noexcept {
    using Facts = foundation::core::detail::UntypedBytes<16, 8>;
    return *static_cast<std::uint8_t*>(
        foundation::core::detail::take_storage_<Facts>(foundation::effects::testing::test().alloc));
}

// The release of a constant layout in the unit of its owner: the test that the
// state holds a block, the read of the cell, the test of the window, the test of
// the owner of the chunk, and the push into the bin of the class.  Each other case
// calls the raw door.
[[gnu::used]] void constant_block_release(std::uint8_t& block) noexcept {
    using State = foundation::core::detail::owner::HoleState<16, 8, foundation::core::Alloc>;
    foundation::core::detail::OwnerBlocks::give_blocks(State{&block});
}

// The family of the arena of the probe, and an object of two words that a make
// builds in it.
struct[[= ::foundation::brand::arena_family_brand{}]] ShapeArenaFamily final {};
struct ArenaNode final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

// The make of one object in an arena: the load of the block and of the offset, the
// round up to the alignment, one compare with the end of the block and its branch to
// the cold path, the store of the offset and the two stores of the object.  Only the
// cold path takes storage from the heap, so the right of the place reaches no hot
// instruction.
[[gnu::used]] ArenaNode& arena_make(foundation::core::BumpArena<ShapeArenaFamily>& arena,
                                    foundation::core::Alloc const& alloc, std::uint64_t word) noexcept {
    return *arena.make<ArenaNode>(alloc, word, word);
}

// An object of 64 bytes that a mint copies into its Box.
struct CopiedPayload final {
    fixy::FixedArray<std::uint64_t, 8> words{};
};

// A mint of a Box from a source, a read of the object, and the end of the Box:
// the call of the take, the copy of the 64 bytes into the storage, the load of
// one word and the call of the release.  The object is built in its storage, so
// no temporary lies in the frame, no zero comes before the copy, and no test of
// null follows the take.
[[gnu::used]] std::uint64_t box_round_trip(CopiedPayload const& source) noexcept {
    fixy::Box<CopiedPayload> const box =
        fixy::mint_box<CopiedPayload>(foundation::effects::testing::test().alloc, source);
    return box->words.at(fixy::index<7>());
}

// The same round trip in the place of an open scope.  The take reads the bin of the
// place, and the end pushes the block with no test of the window and no read of the
// owner entry.
[[gnu::used]] std::uint64_t local_box_round_trip(foundation::heap::HeapPlace<ShapeRunBrand> const& place,
                                                 CopiedPayload const& source) noexcept {
    foundation::heap::LocalBox<CopiedPayload, ShapeRunBrand> const box = fixy::mint_box<CopiedPayload>(place, source);
    return box->words.at(fixy::index<7>());
}

// A loop of pairs in the body of a scope of the heap of the thread: the read
// of the cell, one compare with the sentinel and its branch to the cold
// claim, then the two fast paths for each pair, with the heap in a register,
// and one test of the block with a branch to the fatal exit.
[[gnu::used]] std::uint64_t heap_scope_pairs(std::uint32_t pairs) noexcept {
    return foundation::heap::mint_heap_scope(foundation::effects::testing::test().alloc, [pairs](auto& scope) noexcept {
        std::uint64_t sum = 0;
        for (std::uint32_t index = 0; index < pairs; ++index) {
            auto block = scope.template allocate<foundation::alloc::SizeClass::constant<1>()>();
            sum += static_cast<std::uint64_t>(block.address());
            scope.release(std::move(block));
        }
        return sum;
    });
}

// A linear handle of one word, whose send gives the next handle, as the send
// of a session handle gives the handle of the next step.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] StepHandle final {
    std::uint64_t state = 0;

    explicit StepHandle(std::uint64_t value) noexcept : state{value} {}
    StepHandle(StepHandle&&) noexcept = default;
    StepHandle& operator=(StepHandle&& source) noexcept {
        state = source.state;
        return *this;
    }
    StepHandle(StepHandle const&) = delete("a handle of a step is linear");
    StepHandle& operator=(StepHandle const&) = delete("a handle of a step is linear");
    ~StepHandle() = default;

    [[nodiscard]] StepHandle send(std::uint64_t item) && noexcept { return StepHandle{state + item}; }
};

// One turn of a send loop over a Seat: the send on the payload in place, and
// the next handle in the same storage.  The raw form is the emplace of a
// std::optional, which tests and clears its flag first.
[[gnu::used]] void seat_step_send(foundation::core::Seat<StepHandle>& seat, std::uint64_t item) noexcept {
    seat.step([item](StepHandle&& handle) noexcept { return static_cast<StepHandle&&>(handle).send(item); });
}

// A Box built in a Hole: one test of the storage of the Hole with a branch
// to a cold call, the clear of the Hole, and the build of the object in the
// storage.  No call of the allocation door.
[[gnu::used]] fixy::Box<Payload> box_in_hole(fixy::Hole<sizeof(Payload), alignof(Payload)>&& hole,
                                             std::uint32_t value) noexcept {
    return fixy::mint_box<Payload>(std::move(hole), value);
}

// A read through a Ref is the load of a raw pointer.  A Ref has no empty
// state, so the read has no test.
[[gnu::used]] std::uint32_t ref_read(fixy::Ref<Payload const, RefProbeBrand> ref) noexcept { return ref->value; }

// A call through a CallRef: the load of the erased address and of the
// thunk, and one indirect call of the thunk with the address in the first
// register.  The raw form is the pair of a pointer to void and a function
// pointer.
[[gnu::used]] std::uint32_t call_ref_call(foundation::core::CallRef<std::uint32_t(std::uint32_t) noexcept> const& call,
                                          std::uint32_t value) noexcept {
    return call(value);
}

// An Option of a plain payload, as a function gives it back: in a register.
// expect adds one test and one branch to a cold call.  For a payload of four
// bytes, the payload is the low word of the register and the flag is bit 32,
// as in std::optional, so the test of the flag takes a shift.
[[gnu::used]] std::uint32_t option_expect(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).expect("the probe gets a full Option");
}

// An Option whose payload has a niche, so the Option has no flag.  expect
// adds one compare and one branch to a cold call.
[[gnu::used]] fixy::View<std::uint32_t const>
option_expect_niche(fixy::Option<fixy::View<std::uint32_t const>> option) noexcept {
    return std::move(option).expect("the probe gets a full Option");
}

// The match of an Option is one test of the tag.
[[gnu::used]] std::uint32_t option_match(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).match([](std::uint32_t value) noexcept { return value * 3u; },
                                   []() noexcept { return 0u; });
}

// A loop over an Option makes zero turns or one turn.
[[gnu::used]] std::uint32_t option_loop(fixy::Option<std::uint32_t> option, std::uint32_t total) noexcept {
    for (std::uint32_t const& value : option) {
        total += value;
    }
    return total;
}

[[gnu::used]] std::uint32_t option_value_or(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).value_or(7u);
}

// A take of an Option of a word through a reference moves the payload out,
// and the Option is empty after it.
[[gnu::used]] std::uint64_t option_take(fixy::Option<std::uint64_t>& held) noexcept {
    return std::move(held).value_or(0u);
}

// is_some of an Option of a word that the caller keeps in memory reads the
// tag word after the payload.
[[gnu::used]] bool option_is_some(fixy::Option<std::uint64_t> const& option) noexcept { return option.is_some(); }

// The == of two Options of a niche payload whose equal is the identity of its
// bytes compares the words of the two slots.
using ProbeNicheId = fixy::Id<struct ProbeNicheTag, std::uint64_t>;

[[gnu::used]] bool option_niche_equal(fixy::Option<ProbeNicheId> const& left,
                                      fixy::Option<ProbeNicheId> const& right) noexcept {
    return left == right;
}

// A clear of an Option of a payload of 64 bytes writes only its tag.  Its sum
// goes through memory, so its empty marker writes no zero word.
[[gnu::used]] void option_clear_block(fixy::Option<Block64>& held) noexcept { held = {}; }

// A fill of an empty Option of a linear word builds the word in place.  The
// word is linear, so the Option takes the owning form, with a flag byte as
// std::optional has.
[[gnu::used]] void option_fill_linear(fixy::Option<fixy::Linear<std::uint64_t>>& held, std::uint64_t value) noexcept {
    held.fill(fixy::mint_linear<std::uint64_t>(value));
}

// expect_none ends an empty Option of a linear word.  It tests the flag, and
// a full Option ends the process, so no word drops.
[[gnu::used]] void option_end_linear(fixy::Option<fixy::Linear<std::uint64_t>>&& held) noexcept {
    std::move(held).expect_none("the caller gives an empty Option");
}

// The twin of option_end_linear with a droppable payload: a word that only
// moves takes the owning form too, and its end drops it.
[[gnu::used]] void option_end_owned(fixy::Option<MovedWord>&& held) noexcept {
    fixy::Option<MovedWord> const ended{std::move(held)};
}

// An empty Option of a word, and an Option that an inlined function gives,
// come back in two registers with no store to the stack.  The tag fills the
// word after the storage, so the cells hold no padding byte that a copy
// carries.
namespace {

[[nodiscard]] constexpr fixy::Option<std::size_t> word_below(std::size_t value, std::size_t limit) noexcept {
    if (value >= limit) return fixy::none;
    return fixy::Option<std::size_t>::some(value);
}

}  // namespace

[[gnu::used]] fixy::Option<std::size_t> option_empty_word() noexcept { return fixy::none; }

[[gnu::used]] fixy::Option<std::size_t> option_word_below(std::size_t value, std::size_t limit) noexcept {
    return word_below(value, limit);
}

// A sealed word, as an Address or a Tagged pointer of an earned tag is.  The
// seal makes its assignment user-provided, so it is not trivially copyable.
// Its copy, move and end are those of its bytes, so an Option of it keeps the
// plain slot.  The Option comes back in two registers, and a match of it is
// one test of the tag, as for an Option of a plain word.
struct SealedWord final {
    std::size_t raw = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal{};
};

namespace {

[[nodiscard]] constexpr fixy::Option<SealedWord> sealed_word_below(std::size_t value, std::size_t limit) noexcept {
    if (value >= limit) return fixy::none;
    return fixy::Option<SealedWord>::some(SealedWord{.raw = value});
}

}  // namespace

[[gnu::used]] fixy::Option<SealedWord> option_sealed_word_below(std::size_t value, std::size_t limit) noexcept {
    return sealed_word_below(value, limit);
}

[[gnu::used]] std::size_t option_sealed_match(fixy::Option<SealedWord> option) noexcept {
    return std::move(option).match([](SealedWord word) noexcept { return word.raw * 3u; },
                                   []() noexcept { return std::size_t{0}; });
}

// A compare of two Options tests the two states, and compares the payloads
// only when both hold one.
[[gnu::used]] bool option_equal(fixy::Option<std::uint32_t> left, fixy::Option<std::uint32_t> right) noexcept {
    return left == right;
}

[[gnu::used]] bool option_equal_word(fixy::Option<std::uint64_t> left, fixy::Option<std::uint64_t> right) noexcept {
    return left == right;
}

// A full Option of a Ref is the address in one register, with no test of
// the null pointer.
[[gnu::used]] fixy::Option<fixy::Ref<std::uint32_t>> option_ref_some(std::uint32_t& slot) noexcept {
    return fixy::some(fixy::erase_brand(fixy::to(slot)));
}

// ok_or gives the payload of an Option as a Result, in the same register.
[[gnu::used]] fixy::Result<std::uint32_t, Code32> option_ok_or(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).ok_or(Code32::gone);
}

// CRUCIBLE_TRY is one test of the tag.  The value takes a second test of
// the tag, which the optimizer removes.
[[gnu::used]] fixy::Option<std::uint32_t> option_try(fixy::Option<std::uint32_t> option) noexcept {
    CRUCIBLE_TRY(value, std::move(option));
    return fixy::some(value + 1u);
}

[[gnu::used]] fixy::Result<std::uint32_t, Code32> result_try(fixy::Result<std::uint32_t, Code32> result) noexcept {
    CRUCIBLE_TRY(value, std::move(result));
    return value + 1u;
}

// The error of the callee converts to the error of the caller.
[[gnu::used]] fixy::Result<std::uint32_t, NetError8>
result_try_convert(fixy::Result<std::uint32_t, Code8> result) noexcept {
    CRUCIBLE_TRY(value, std::move(result));
    return value + 1u;
}

// A Result of a value of four bytes and an error of four bytes, as a
// function gives it back: in one register.  The value is the low word and
// the tag is bit 32, as in std::expected.  expect adds one test and one
// branch to a cold call.
[[gnu::used]] std::uint32_t result_expect(fixy::Result<std::uint32_t, Code32> result) noexcept {
    return std::move(result).expect("the probe gets a value");
}

// The match of a Result is one test of the tag.
[[gnu::used]] std::uint32_t result_match(fixy::Result<std::uint32_t, Code32> result) noexcept {
    return std::move(result).match([](std::uint32_t value) noexcept { return value * 3u; },
                                   [](Code32 code) noexcept { return static_cast<std::uint32_t>(code); });
}

// ── The combinators of Option and Result ─────────────────────────────────
//
// Each pair compares a combinator with the hand match that it replaces, so
// the function NAME_raw of these pairs is a match of the family and not raw
// code.  It needs no opt-out region.  The match pairs with its raw form in
// option_match and result_match.

namespace {

[[nodiscard]] constexpr fixy::Option<std::uint32_t> half_when_even(std::uint32_t value) noexcept {
    if (value % 2u != 0u) return fixy::none;
    return fixy::Option<std::uint32_t>::some(value / 2u);
}

[[nodiscard]] constexpr fixy::Result<std::uint32_t, NetError8> checked_half(std::uint32_t value) noexcept {
    if (value % 2u != 0u) return fixy::err(Code8::lost);
    return value / 2u;
}

}  // namespace

// map of an Option of a plain payload.
[[gnu::used]] fixy::Option<std::uint64_t> option_map(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).map([](std::uint32_t slot) noexcept { return std::uint64_t{slot} * 24u; });
}

[[gnu::used]] fixy::Option<std::uint64_t> option_map_raw(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).match([](std::uint32_t slot) noexcept { return fixy::some(std::uint64_t{slot} * 24u); },
                                   []() noexcept { return fixy::Option<std::uint64_t>{fixy::none}; });
}

// map of an Option of a niche payload, an Index.
[[gnu::used]] fixy::Option<std::uint32_t> option_map_niche(fixy::Option<fixy::Index<1024>> option) noexcept {
    return std::move(option).map(
        [](fixy::Index<1024> index) noexcept { return static_cast<std::uint32_t>(index.raw() * 3u); });
}

[[gnu::used]] fixy::Option<std::uint32_t> option_map_niche_raw(fixy::Option<fixy::Index<1024>> option) noexcept {
    return std::move(option).match(
        [](fixy::Index<1024> index) noexcept { return fixy::some(static_cast<std::uint32_t>(index.raw() * 3u)); },
        []() noexcept { return fixy::Option<std::uint32_t>{fixy::none}; });
}

// map and then value_or, the form of a map with a default.
[[gnu::used]] std::uint64_t option_map_value_or(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).map([](std::uint32_t slot) noexcept { return std::uint64_t{slot} * 24u; }).value_or(7u);
}

[[gnu::used]] std::uint64_t option_map_value_or_raw(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).match([](std::uint32_t slot) noexcept { return std::uint64_t{slot} * 24u; },
                                   []() noexcept { return std::uint64_t{7}; });
}

// and_then of an Option: a second step that can miss.
[[gnu::used]] fixy::Option<std::uint32_t> option_and_then(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).and_then([](std::uint32_t value) noexcept { return half_when_even(value); });
}

[[gnu::used]] fixy::Option<std::uint32_t> option_and_then_raw(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).match([](std::uint32_t value) noexcept { return half_when_even(value); },
                                   []() noexcept { return fixy::Option<std::uint32_t>{fixy::none}; });
}

// filter of an Option.
[[gnu::used]] fixy::Option<std::uint32_t> option_filter(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).filter([](std::uint32_t const& slot) noexcept { return slot % 2u == 0u; });
}

[[gnu::used]] fixy::Option<std::uint32_t> option_filter_raw(fixy::Option<std::uint32_t> option) noexcept {
    return std::move(option).match(
        [](std::uint32_t slot) noexcept {
            if (slot % 2u != 0u) return fixy::Option<std::uint32_t>{fixy::none};
            return fixy::some(slot);
        },
        []() noexcept { return fixy::Option<std::uint32_t>{fixy::none}; });
}

// is_some_and and is_none_or of an Option that the caller keeps in memory.
[[gnu::used]] bool option_is_some_and(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return option.is_some_and([limit](std::uint32_t const& slot) noexcept { return slot < limit; });
}

[[gnu::used]] bool option_is_some_and_raw(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return option.match([limit](std::uint32_t const& slot) noexcept { return slot < limit; },
                        []() noexcept { return false; });
}

// is_some_and of an owning Option: the borrow match counts its lend in the
// plain lend count of the slot, with no locked instruction.
[[gnu::used]] bool option_owning_is_some_and(fixy::Option<MovedWord> const& option, std::uint64_t limit) noexcept {
    return option.is_some_and([limit](MovedWord const& word) noexcept { return word.value < limit; });
}

[[gnu::used]] bool option_is_none_or(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return option.is_none_or([limit](std::uint32_t const& slot) noexcept { return slot < limit; });
}

[[gnu::used]] bool option_is_none_or_raw(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return option.match([limit](std::uint32_t const& slot) noexcept { return slot < limit; },
                        []() noexcept { return true; });
}

// A read through as_ref against the same read through the borrow match.
// The Ref of the payload has an address that is not null, so the Option of
// the Ref takes no test of the null pointer.
[[gnu::used]] bool option_as_ref(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return fixy::as_ref(option).is_some_and([limit](auto const& slot) noexcept { return *slot < limit; });
}

[[gnu::used]] bool option_as_ref_raw(fixy::Option<std::uint32_t> const& option, std::uint32_t limit) noexcept {
    return option.match([limit](std::uint32_t const& slot) noexcept { return slot < limit; },
                        []() noexcept { return false; });
}

// map of a Result: the error passes.
[[gnu::used]] fixy::Result<std::uint32_t, Code32> result_map(fixy::Result<std::uint64_t, Code32> result) noexcept {
    return std::move(result).map([](std::uint64_t value) noexcept { return static_cast<std::uint32_t>(value >> 3u); });
}

[[gnu::used]] fixy::Result<std::uint32_t, Code32> result_map_raw(fixy::Result<std::uint64_t, Code32> result) noexcept {
    using Mapped = fixy::Result<std::uint32_t, Code32>;
    return std::move(result).match(
        [](std::uint64_t value) noexcept -> Mapped { return static_cast<std::uint32_t>(value >> 3u); },
        [](Code32 code) noexcept -> Mapped { return fixy::err(code); });
}

// map_err of a Result: the value passes.
[[gnu::used]] fixy::Result<std::uint64_t, NetError8>
result_map_err(fixy::Result<std::uint64_t, Code32> result) noexcept {
    return std::move(result).map_err(
        [](Code32 code) noexcept { return NetError8{code == Code32::gone ? Code8::lost : Code8{2}}; });
}

[[gnu::used]] fixy::Result<std::uint64_t, NetError8>
result_map_err_raw(fixy::Result<std::uint64_t, Code32> result) noexcept {
    using Converted = fixy::Result<std::uint64_t, NetError8>;
    return std::move(result).match([](std::uint64_t value) noexcept -> Converted { return value; },
                                   [](Code32 code) noexcept -> Converted {
                                       return fixy::err(NetError8{code == Code32::gone ? Code8::lost : Code8{2}});
                                   });
}

// CRUCIBLE_TRY over map_err, against the hand test of the error and the
// return of a converted error.
[[gnu::used]] fixy::Result<std::uint64_t, Code8>
result_try_map_err(fixy::Result<std::uint32_t, Code32> result) noexcept {
    CRUCIBLE_TRY(value, std::move(result).map_err([](Code32) noexcept { return Code8::lost; }));
    return std::uint64_t{value} + 1u;
}

[[gnu::used]] fixy::Result<std::uint64_t, Code8>
result_try_map_err_raw(fixy::Result<std::uint32_t, Code32> result) noexcept {
    if (result.is_err()) return fixy::err(Code8::lost);
    return std::uint64_t{std::move(result).expect("the test above found a value")} + 1u;
}

// and_then of a Result, whose error converts as CRUCIBLE_TRY converts it.
[[gnu::used]] fixy::Result<std::uint32_t, NetError8>
result_and_then(fixy::Result<std::uint32_t, Code8> result) noexcept {
    return std::move(result).and_then([](std::uint32_t value) noexcept { return checked_half(value); });
}

[[gnu::used]] fixy::Result<std::uint32_t, NetError8>
result_and_then_raw(fixy::Result<std::uint32_t, Code8> result) noexcept {
    using Chained = fixy::Result<std::uint32_t, NetError8>;
    return std::move(result).match([](std::uint32_t value) noexcept -> Chained { return checked_half(value); },
                                   [](Code8 code) noexcept -> Chained { return fixy::err(code); });
}

// or_else of a Result: a recovery from the error.
[[gnu::used]] fixy::Result<std::uint32_t, NetError8>
result_or_else(fixy::Result<std::uint32_t, Code32> result) noexcept {
    return std::move(result).or_else(
        [](Code32 code) noexcept { return checked_half(static_cast<std::uint32_t>(code)); });
}

[[gnu::used]] fixy::Result<std::uint32_t, NetError8>
result_or_else_raw(fixy::Result<std::uint32_t, Code32> result) noexcept {
    using Recovered = fixy::Result<std::uint32_t, NetError8>;
    return std::move(result).match(
        [](std::uint32_t value) noexcept -> Recovered { return value; },
        [](Code32 code) noexcept -> Recovered { return checked_half(static_cast<std::uint32_t>(code)); });
}

// is_ok_and and is_err_and of a Result that the caller keeps in memory.
[[gnu::used]] bool result_is_ok_and(fixy::Result<std::uint32_t, Code32> const& result, std::uint32_t limit) noexcept {
    return result.is_ok_and([limit](std::uint32_t const& value) noexcept { return value < limit; });
}

[[gnu::used]] bool result_is_ok_and_raw(fixy::Result<std::uint32_t, Code32> const& result,
                                        std::uint32_t limit) noexcept {
    return result.match([limit](std::uint32_t const& value) noexcept { return value < limit; },
                        [](Code32 const&) noexcept { return false; });
}

[[gnu::used]] bool result_is_err_and(fixy::Result<std::uint32_t, Code32> const& result) noexcept {
    return result.is_err_and([](Code32 const& code) noexcept { return code == Code32::late; });
}

[[gnu::used]] bool result_is_err_and_raw(fixy::Result<std::uint32_t, Code32> const& result) noexcept {
    return result.match([](std::uint32_t const&) noexcept { return false; },
                        [](Code32 const& code) noexcept { return code == Code32::late; });
}

// The match of a OneOf of three alternatives compares the tag with the first
// two indices, and it takes the last alternative with no compare.
[[gnu::used]] std::uint32_t one_of_match(fixy::OneOf<std::uint32_t, Code32, std::uint16_t> reading) noexcept {
    return std::move(reading).match([](std::uint32_t word) noexcept { return word * 3u; },
                                    [](Code32 code) noexcept { return static_cast<std::uint32_t>(code); },
                                    [](std::uint16_t half) noexcept { return std::uint32_t{half} + 5u; });
}

// which() of a OneOf is the load of its tag.
[[gnu::used]] std::size_t one_of_which(fixy::OneOf<std::uint32_t, Code32, std::uint16_t> const& reading) noexcept {
    return reading.which().raw();
}

// get<T>() of a OneOf compares the tag with the index of T one time.  The
// Option of the Ref is the address of the storage or null, and the read
// through it is the read of the storage when the tag agrees.
[[gnu::used]] std::uint32_t one_of_get(fixy::OneOf<std::uint32_t, Code32, std::uint16_t> const& reading) noexcept {
    return reading.get<std::uint32_t>().match([](auto word) noexcept { return *word; },
                                              [] noexcept { return std::uint32_t{0}; });
}

[[gnu::used]] std::uint32_t switch_unreachable(Kind kind) noexcept {
    switch (kind) {
        case Kind::first:
            return 11;
        case Kind::second:
            return 23;
        case Kind::third:
            return 37;
        case Kind::fourth:
            return 41;
        default:
            fixy::unreachable();
    }
}

// match_enum over the four kinds, one arm each: one compare for each kind
// but the last, and the last kind takes each other value, where the hand
// switch reads a table of values.
[[gnu::used]] std::uint32_t enum_match_kind(Kind kind) noexcept {
    return fixy::match_enum(kind, fixy::arm<Kind::first>([] noexcept { return std::uint32_t{11}; }),
                            fixy::arm<Kind::second>([] noexcept { return std::uint32_t{23}; }),
                            fixy::arm<Kind::third>([] noexcept { return std::uint32_t{37}; }),
                            fixy::arm<Kind::fourth>([] noexcept { return std::uint32_t{41}; }));
}

// ── Record ──────────────────────────────────────────────────────────────────

// Two empty parts of different types.
struct TokenA final {};
struct TokenB final {};

// A Record of two words, as a function gives it back: in two registers.
[[gnu::used]] fixy::Record<std::uint64_t, std::uint64_t> record_return(std::uint64_t first,
                                                                       std::uint64_t second) noexcept {
    return {first, second};
}

// A binding reads the parts in place.
[[gnu::used]] std::uint64_t record_binding(fixy::Record<std::uint64_t, std::uint64_t> record) noexcept {
    auto const& [low, high] = record;
    return low + high;
}

// == compares each part in order.
[[gnu::used]] bool record_equal(fixy::Record<std::uint32_t, std::uint32_t> const& left,
                                fixy::Record<std::uint32_t, std::uint32_t> const& right) noexcept {
    return left == right;
}

// <=> compares the parts in order, and it stops at the first part that is not
// equivalent.
[[gnu::used]] bool record_order(fixy::Record<std::uint32_t, std::uint32_t> left,
                                fixy::Record<std::uint32_t, std::uint32_t> right) noexcept {
    return std::is_lt(left <=> right);
}

// Two empty parts take one byte, and a pass moves no byte.
[[gnu::used]] fixy::Record<TokenA, TokenB> record_pass_tokens(fixy::Record<TokenA, TokenB> tokens) noexcept {
    return tokens;
}

// ── Protocol ────────────────────────────────────────────────────────────────

// A record that derives its operations from its parts: 16 bytes, in the
// order of their sizes, with no padding byte.
struct[[= fixy::derive_protocol{}]] ProtocolRecord final {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint16_t lane = 0;
    Kind kind = Kind::first;
    bool flag = false;
};

// equal compares each part in declaration order.
[[gnu::used]] bool protocol_equal(ProtocolRecord const& left, ProtocolRecord const& right) noexcept {
    return fixy::equal(left, right);
}

// order compares the parts in declaration order, and it stops at the first
// part that differs.
[[gnu::used]] bool protocol_order(ProtocolRecord const& left, ProtocolRecord const& right) noexcept {
    return std::is_lt(fixy::order(left, right));
}

// hash puts the 16 bytes of the image into one block and folds it with one
// multiply.
[[gnu::used]] std::uint64_t protocol_hash(ProtocolRecord const& value) noexcept { return fixy::hash(value).raw(); }

// The brand of the holder of the image of the probe.
struct ShapeImageBrand final {};

// encode writes each part as its bytes into the run of the frame of the holder
// out.  The key of a holder is an empty member, so the door adds no load and no
// argument.
[[gnu::used]] void
protocol_encode(ProtocolRecord const& value,
                ::foundation::core::Keyed<fixy::FixedArray<std::byte, 16>, ShapeImageBrand>& out) noexcept {
    out.with_mut([&value](auto run) noexcept { fixy::encode(value, std::move(run)); });
}

// decode reads each part, and it refuses an enumeration value that names no
// enumerator and a bool byte other than 0 and 1.
[[gnu::used]] fixy::Result<ProtocolRecord, fixy::DecodeFault>
protocol_decode(fixy::View<std::byte const, 16> image) noexcept {
    return fixy::decode<ProtocolRecord>(image);
}

// format of the Protocol family has no probe.  Each append of a text stores
// a byte at an address with an index register, which the rule refuses with
// no declaration, and format is no part of a hot path.  test_core_protocol
// checks the text that it writes.

// equal of a double compares its bits.
[[gnu::used]] bool protocol_equal_double(double left, double right) noexcept { return fixy::equal(left, right); }

// <=> of a FixedArray is lexicographic over its elements.
[[gnu::used]] bool fixed_array_order(fixy::FixedArray<std::uint32_t, 4> const& left,
                                     fixy::FixedArray<std::uint32_t, 4> const& right) noexcept {
    return std::is_lt(left <=> right);
}

// ── MemoryRuns ──────────────────────────────────────────────────────────────

using ::foundation::core::foreign_first;

// A copy of a constant count is the inline copy of GCC.  A count of 32 bytes is
// one that GCC copies in line at each level.
[[gnu::used]] void memory_copy_fixed(fixy::View<std::uint64_t, 4> to,
                                     fixy::View<std::uint64_t const, 4> from) noexcept {
    ::foundation::os::copy_fixed<32, ::foundation::os::RunRelation::may_overlap>(foreign_first(to),
                                                                                 foreign_first(from));
}

// A copy of a run-time count is one call of its body, with no compare of the
// count and no test of an overlap.
[[gnu::used]] void memory_copy_run(fixy::View<std::uint32_t> to, fixy::View<std::uint32_t const> from) noexcept {
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(foreign_first(to), foreign_first(from),
                                                                     from.size());
}

// The take of the lines of a run is one load, one store and the step to the next line.
[[gnu::used]] void own_lines_run(fixy::ViewMut<std::uint32_t, ShapeRunBrand>& run) noexcept {
    ::foundation::core::own_lines(std::move(run));
}

// A copy of a short run is one test for each power of two in the count and one
// move for each element, with no call and no loop.
[[gnu::used]] void memory_copy_short(fixy::View<std::uint32_t> to, fixy::View<std::uint32_t const> from) noexcept {
    ::foundation::os::copy_short<7, ::foundation::os::RunRelation::apart>(foreign_first(to), foreign_first(from),
                                                                          from.size());
}

[[gnu::used]] bool memory_equal_fixed(fixy::View<std::uint64_t const, 4> left,
                                      fixy::View<std::uint64_t const, 4> right) noexcept {
    return ::foundation::os::equal_fixed<32>(foreign_first(left), foreign_first(right));
}

[[gnu::used]] std::uint64_t memory_load_word(fixy::View<std::byte const, 8> bytes) noexcept {
    return ::foundation::os::load_word<8>(foreign_first(bytes));
}

[[gnu::used]] void memory_store_word(fixy::View<std::byte, 2> bytes, std::uint16_t word) noexcept {
    ::foundation::os::store_word<2>(foreign_first(bytes), word);
}

[[gnu::used]] std::uint64_t byte_word_read(fixy::View<std::byte const, 7> bytes) noexcept {
    return fixy::read_word<fixy::ByteOrder::little>(bytes);
}

// The brand of the holder of the seven bytes of the probe.
struct ShapeBytesBrand final {};

[[gnu::used]] void byte_word_write(::foundation::core::Keyed<fixy::FixedArray<std::byte, 7>, ShapeBytesBrand>& bytes,
                                   std::uint64_t word) noexcept {
    bytes.with_mut([word](auto run) noexcept { fixy::write_low_bytes<fixy::ByteOrder::little>(run, word); });
}

// A read of a snapshot writes each word into the storage of the Option, with no buffer in the
// frame.  The payload holds an array, which a copy out of a buffer moves with wide loads.
struct ShapeThreeWords final {
    fixy::FixedArray<std::uint64_t, 3> words{};
};
class ShapeSnapshotOwner;
struct ShapeSnapshotRole final {};
using ShapeSnapshot =
    fixy::concurrent::AtomicSnapshot<ShapeThreeWords,
                                     ::foundation::SoleWriterProof<ShapeSnapshotOwner, ShapeSnapshotRole>>;

[[gnu::used]] fixy::Option<ShapeThreeWords> snapshot_try_load(ShapeSnapshot const& cell) noexcept {
    return cell.try_load();
}

// ── Scalar ──────────────────────────────────────────────────────────────────

[[gnu::used]] fixy::Option<std::uint32_t> scalar_checked_add(std::uint32_t left, std::uint32_t right) noexcept {
    return fixy::checked_add(left, right);
}

// An Option of a word has 16 bytes, and it comes back in two registers.
[[gnu::used]] fixy::Option<std::uint64_t> scalar_checked_add_wide(std::uint64_t left, std::uint64_t right) noexcept {
    return fixy::checked_add(left, right);
}

[[gnu::used]] fixy::Option<std::int32_t> scalar_checked_div(std::int32_t dividend, std::int32_t divisor) noexcept {
    return fixy::checked_div(dividend, divisor);
}

[[gnu::used]] std::uint64_t scalar_wrapping_shl(std::uint64_t value, int count) noexcept {
    return fixy::wrapping_shl(value, count);
}

[[gnu::used]] std::int64_t scalar_saturating_add(std::int64_t left, std::int64_t right) noexcept {
    return fixy::saturating_add(left, right);
}

// A strict form is the operation of the raw form and one test of its flag,
// whose failure path is the cold report of the operands.
[[gnu::used]] std::uint64_t scalar_strict_add(std::uint64_t left, std::uint64_t right) noexcept {
    return fixy::strict_add(left, right);
}

[[gnu::used]] std::uint64_t scalar_strict_mul(std::uint64_t left, std::uint64_t right) noexcept {
    return (fixy::Strict<std::uint64_t>{left} * fixy::Strict<std::uint64_t>{right}).raw();
}

// The bytes of an array of 24-byte elements at an alignment of 64, as the
// layout of a HeapArray computes them.
[[gnu::used]] std::size_t scalar_strict_layout(std::size_t count) noexcept {
    return fixy::strict_align_up(fixy::strict_mul(count, std::size_t{24}), std::size_t{64});
}

// The floor of the mean of two words, the midpoint of a binary search.
[[gnu::used]] std::uint64_t scalar_midpoint(std::uint64_t first, std::uint64_t second) noexcept {
    return fixy::midpoint(first, second);
}

// The quotient of a word of 128 bits by a word, with the high half below the
// divisor.
[[gnu::used]] std::uint64_t scalar_divide_wide(std::uint64_t high, std::uint64_t low, std::uint64_t divisor) noexcept {
    return ::foundation::core::divide_wide(high, low, divisor);
}

[[gnu::used]] ::foundation::core::WideProduct<std::uint64_t> scalar_widening_mul(std::uint64_t left,
                                                                                 std::uint64_t right) noexcept {
    return ::foundation::core::widening_mul(left, right);
}

[[gnu::used]] double scalar_min_float(double left, double right) noexcept { return fixy::min(left, right); }

[[gnu::used]] std::int32_t scalar_clamp_bounds(std::int32_t value, fixy::Bounds<std::int32_t> range) noexcept {
    return fixy::clamp(value, range);
}

[[gnu::used]] bool scalar_compare_mixed(std::int64_t left, std::uint64_t right) noexcept {
    return std::is_lt(fixy::compare(left, right));
}

[[gnu::used]] bool scalar_fits(std::int32_t value) noexcept { return fixy::fits<std::uint8_t>(value); }

[[gnu::used]] std::uint32_t scalar_unsigned_abs(std::int32_t value) noexcept { return fixy::unsigned_abs(value); }

[[gnu::used]] fixy::Option<std::uint32_t> scalar_narrow_checked(std::uint64_t value) noexcept {
    return fixy::narrow<std::uint32_t>(value);
}

[[gnu::used]] fixy::Option<std::int32_t> scalar_narrow_float(double value) noexcept {
    return fixy::narrow<std::int32_t>(value);
}

[[gnu::used]] std::int16_t scalar_narrow_saturating(std::int64_t value) noexcept {
    return fixy::saturating_narrow<std::int16_t>(value);
}

[[gnu::used]] std::uint64_t scalar_widen(std::uint32_t value) noexcept { return fixy::widen<std::uint64_t>(value); }

[[gnu::used]] int scalar_popcount(std::uint64_t value) noexcept { return fixy::popcount(value); }

[[gnu::used]] int scalar_countl_zero(std::uint64_t value) noexcept { return fixy::countl_zero(value); }

[[gnu::used]] std::uint64_t scalar_rotl(std::uint64_t value, int count) noexcept { return fixy::rotl(value, count); }

[[gnu::used]] std::uint32_t scalar_byteswap(std::uint32_t value) noexcept { return fixy::byteswap(value); }

[[gnu::used]] fixy::Option<std::uint32_t> scalar_bit_ceil(std::uint32_t value) noexcept {
    return fixy::bit_ceil(value);
}

[[gnu::used]] std::uint64_t scalar_low_mask(int count) noexcept { return fixy::low_mask<std::uint64_t>(count); }

[[gnu::used]] std::uint64_t scalar_bit_cast(double value) noexcept { return fixy::bit_cast<std::uint64_t>(value); }

[[gnu::used]] fixy::Option<bool> scalar_decode_bool(std::uint8_t byte) noexcept { return fixy::decode<bool>(byte); }

using ProbeSlotId = fixy::Id<struct ProbeSlotTag, std::uint32_t>;

[[gnu::used]] fixy::Option<ProbeSlotId> scalar_id_decode(std::uint32_t word) noexcept {
    return fixy::decode<ProbeSlotId>(word);
}

[[gnu::used]] bool scalar_fp_is_nan(double value) noexcept { return fixy::fp::is_nan(value); }

[[gnu::used]] double scalar_fp_abs(double value) noexcept { return fixy::fp::abs(value); }

[[gnu::used]] double scalar_fp_sqrt(double value) noexcept { return fixy::fp::sqrt(value); }

[[gnu::used]] double scalar_fp_fma(double left, double right, double addend) noexcept {
    return fixy::fp::fma(left, right, addend);
}

[[gnu::used]] std::uint64_t scalar_fp_total_key(double value) noexcept { return fixy::fp::total_key(value); }

[[gnu::used]] std::uint64_t scalar_exchange(std::uint64_t& slot, std::uint64_t value) noexcept {
    return fixy::exchange(slot, value);
}

[[gnu::used]] void scalar_swap(std::uint64_t& left, std::uint64_t& right) noexcept { fixy::swap(left, right); }

using ProbeBytes = fixy::Quantity<fixy::unit::Byte, std::uint32_t>;

[[gnu::used]] fixy::Option<ProbeBytes> scalar_quantity_add(ProbeBytes left, ProbeBytes right) noexcept {
    return fixy::checked_add(left, right);
}

[[gnu::used]] fixy::Option<fixy::Quantity<fixy::unit::Nanosecond, std::uint32_t>>
scalar_quantity_to_finer(fixy::Quantity<fixy::unit::Microsecond, std::uint32_t> value) noexcept {
    return fixy::convert<fixy::unit::Nanosecond>(value);
}

[[gnu::used]] fixy::Option<fixy::Quantity<fixy::unit::Second, std::uint32_t>>
scalar_quantity_to_coarser(fixy::Quantity<fixy::unit::Millisecond, std::uint32_t> value) noexcept {
    return fixy::convert<fixy::unit::Second>(value);
}

[[gnu::used]] fixy::Option<ProbeBytes>
scalar_quantity_product(fixy::Quantity<fixy::unit::BytePerSecond, std::uint32_t> rate,
                        fixy::Quantity<fixy::unit::Second, std::uint32_t> seconds) noexcept {
    return checked_mul(rate, seconds);
}

[[gnu::used]] fixy::Quantity<fixy::unit::FlopPerByte, double>
scalar_quantity_float_quotient(fixy::Quantity<fixy::unit::FlopPerSecond, double> peak,
                               fixy::Quantity<fixy::unit::BytePerSecond, double> bandwidth) noexcept {
    return divide(peak, bandwidth);
}

[[gnu::used]] std::uint32_t scalar_philox_generate(std::uint64_t offset, std::uint64_t key) noexcept {
    fixy::Philox4x32::Counter const block = fixy::Philox4x32::generate(offset, key);
    return block.at(fixy::index<0>()) ^ block.at(fixy::index<1>()) ^ block.at(fixy::index<2>())
         ^ block.at(fixy::index<3>());
}

// ── Linear and the permission tokens ────────────────────────────────────────

struct ProbeRegion final {
    using permission_row = ::foundation::effects::Row<>;
};
struct ProbeBrand final {};
using ProbeToken = ::foundation::permissions::Permission<ProbeRegion, ProbeBrand>;

// The move constructor and the destructor of a Linear are trivial, so the
// ABI passes a Linear in a register, as it passes its value.
[[gnu::used]] int linear_consume(fixy::Linear<int> value) noexcept { return std::move(value).consume(); }

// A Linear of a word has the size of the word, so the ABI passes it in one
// register, and consume is the move of the register.
[[gnu::used]] std::uint64_t linear_consume_word(fixy::Linear<std::uint64_t> value) noexcept {
    return std::move(value).consume();
}

// The move assignment of a Linear is user-provided, so the class is not
// trivially copyable.  It stores the value, as the assignment of the value
// does.
[[gnu::used]] void linear_assign(fixy::Linear<int>& target, fixy::Linear<int>&& source) noexcept {
    target = std::move(source);
}

// A token is empty, and its move constructor is trivial, so a pass and a
// return move no byte.
[[gnu::used]] ProbeToken token_pass(ProbeToken token) noexcept { return token; }

// The move assignment of a token is user-provided, and it moves no byte.
[[gnu::used]] void token_assign(ProbeToken& target, ProbeToken&& source) noexcept { target = std::move(source); }

// ── The contract checks ─────────────────────────────────────────────────────

// A precondition evaluates its condition one time.  Its runtime arm is the
// contract_assert of the raw form, under the same contract semantic.
[[gnu::used]] std::uint64_t contract_pre(std::uint64_t index, std::uint64_t count) noexcept {
    CRUCIBLE_PRE(index < count);
    return index * 3;
}

// A postcondition is a precondition before the return, and it also
// evaluates its condition one time.
[[gnu::used]] std::uint64_t contract_post(std::uint64_t index, std::uint64_t count) noexcept {
    std::uint64_t const tripled = index * 3;
    CRUCIBLE_POST(tripled, tripled != count);
    return tripled;
}

// The message form is a precondition whose condition carries the message.
// The compiler folds the message out of the condition, so the message is
// only a constant of the report.
[[gnu::used]] std::uint64_t contract_pre_msg(std::uint64_t index, std::uint64_t count) noexcept {
    CRUCIBLE_PRE_MSG(index < count, "the index is less than the count");
    return index * 3;
}

// ── The raw forms ───────────────────────────────────────────────────────────

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[raw-form-shape](enum-cast, open-field): the raw form that the shape of each family probe is compared with, whose fields have no initializer, because a first value can add a store to the raw form")

struct RawWindow final {
    std::uint32_t const* first;
    std::size_t count;
};

struct RawText final {
    char const* first;
    std::size_t count;
};

struct RawList final {
    std::uint32_t slots[64];
    std::uint32_t count;
};

struct RawHeap final {
    std::uint32_t* first;
    std::size_t count;
};

struct RawMasked final {
    std::uint32_t* first;
    std::size_t mask;
};

// The two words of a BrandedView: the base pointer and the count.
struct RawColumn final {
    std::uint32_t const* first;
    std::size_t count;
};

// The two words of the cursor of indices() of a BrandedView.
struct RawIndexCursor final {
    std::size_t at;
    std::size_t count;
};

[[gnu::used]] std::uint64_t atomic_load_raw(std::atomic<std::uint64_t> const& cell) noexcept {
    return cell.load(std::memory_order_acquire);
}

[[gnu::used]] void atomic_store_raw(std::atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    cell.store(value, std::memory_order_release);
}

[[gnu::used]] std::uint64_t atomic_exchange_raw(std::atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.exchange(value, std::memory_order_acq_rel);
}

[[gnu::used]] bool atomic_cas_raw(std::atomic<std::uint64_t>& cell, std::uint64_t expected,
                                  std::uint64_t desired) noexcept {
    return cell.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
}

[[gnu::used]] bool atomic_cas_pair_raw(std::atomic<WordPair>& cell, WordPair expected, WordPair desired) noexcept {
    return cell.compare_exchange_strong(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
}

[[gnu::used]] std::uint64_t atomic_fetch_add_raw(std::atomic<std::uint64_t>& cell, std::uint64_t delta) noexcept {
    return cell.fetch_add(delta, std::memory_order_acq_rel);
}

[[gnu::used]] std::uint64_t atomic_fetch_sub_raw(std::atomic<std::uint64_t>& cell, std::uint64_t delta) noexcept {
    return cell.fetch_sub(delta, std::memory_order_acq_rel);
}

[[gnu::used]] std::uint64_t atomic_fetch_or_raw(std::atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_or(bits, std::memory_order_acq_rel);
}

[[gnu::used]] std::uint64_t atomic_fetch_and_raw(std::atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_and(bits, std::memory_order_acq_rel);
}

[[gnu::used]] std::uint64_t atomic_fetch_max_raw(std::atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.fetch_max(value, std::memory_order_acq_rel);
}

[[gnu::used]] std::uint64_t atomic_fetch_min_raw(std::atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    return cell.fetch_min(value, std::memory_order_acq_rel);
}

[[gnu::used]] bool atomic_cas_weak_raw(std::atomic<std::uint64_t>& cell, std::uint64_t expected,
                                       std::uint64_t desired) noexcept {
    return cell.compare_exchange_weak(expected, desired, std::memory_order_acq_rel, std::memory_order_acquire);
}

[[gnu::used]] std::uint64_t atomic_fetch_xor_raw(std::atomic<std::uint64_t>& cell, std::uint64_t bits) noexcept {
    return cell.fetch_xor(bits, std::memory_order_acq_rel);
}

// A count replaces a relaxed counter of std::atomic.
[[gnu::used]] std::uint64_t count_fetch_add_raw(std::atomic<std::uint64_t>& counter, std::uint64_t delta) noexcept {
    return counter.fetch_add(delta, std::memory_order_relaxed);
}

[[gnu::used]] std::uint64_t count_load_raw(std::atomic<std::uint64_t> const& counter) noexcept {
    return counter.load(std::memory_order_relaxed);
}

// A statistics counter that a Tally replaces is a relaxed counter.
[[gnu::used]] void tally_add_raw(std::atomic<std::uint64_t>& counter, std::uint64_t amount) noexcept {
    counter.fetch_add(amount, std::memory_order_relaxed);
}

[[gnu::used]] std::uint64_t tally_read_raw(std::atomic<std::uint64_t> const& counter) noexcept {
    return counter.load(std::memory_order_relaxed);
}

[[gnu::used]] bool atomic_cas_seq_cst_raw(std::atomic<std::int64_t>& cell, std::int64_t expected,
                                          std::int64_t desired) noexcept {
    return cell.compare_exchange_strong(expected, desired, std::memory_order_seq_cst, std::memory_order_relaxed);
}

[[gnu::used]] std::uint64_t count_seed_claim_raw(std::atomic<std::uint64_t>& count) noexcept {
    std::uint64_t seen = count.load(std::memory_order_relaxed);
    while (!count.compare_exchange_weak(seen, seen + 1, std::memory_order_relaxed, std::memory_order_relaxed)) {}
    return seen;
}

[[gnu::used]] bool claim_is_held_raw(std::atomic<std::uintptr_t> const& holder) noexcept {
    return holder.load(std::memory_order_relaxed) == std::bit_cast<std::uintptr_t>(__builtin_thread_pointer());
}

[[gnu::used]] bool claim_try_raw(std::atomic<std::uintptr_t>& holder) noexcept {
    std::uintptr_t free = 0;
    return holder.compare_exchange_strong(free, std::bit_cast<std::uintptr_t>(__builtin_thread_pointer()),
                                          std::memory_order_acquire, std::memory_order_relaxed);
}

// The count that a WideMonotonic replaces is a plain 64-bit integer that the
// code adds one to.
[[gnu::used]] void wide_monotonic_bump_raw(std::uint64_t& counter) noexcept { ++counter; }

// The publish that a wide step replaces: the add of the step to the copy of
// the one writer, and a release store of the copy.
[[gnu::used]] void wide_step_publish_raw(std::atomic<std::uint64_t>& counter, std::uint64_t& own,
                                         std::uint64_t const& step) noexcept {
    own += step;
    counter.store(own, std::memory_order_release);
}

// The loop that a cyclic cursor replaces: three pointers, a read, a step and
// the wrap to the first element at the end.
struct RawCycle {
    std::uint64_t const* first;
    std::uint64_t const* at;
    std::uint64_t const* end;
};

[[gnu::used]] std::uint64_t cyclic_cursor_read_step_raw(RawCycle& cursor) noexcept {
    std::uint64_t const value = *cursor.at;
    ++cursor.at;
    if (cursor.at == cursor.end) cursor.at = cursor.first;
    return value;
}

// A CacheLine replaces a cell that the code aligns by hand, so the raw form
// reads the cell with no CacheLine around it.
[[gnu::used]] std::uint64_t cache_line_load_raw(fixy::Atomic<std::uint64_t> const& cell) noexcept {
    return cell.load_acquire();
}

// The read of its own variable by the one thread that writes it is a
// relaxed load.
[[gnu::used]] std::uint64_t sole_load_owned_raw(std::atomic<std::uint64_t> const& cell) noexcept {
    return cell.load(std::memory_order_relaxed);
}

[[gnu::used]] void sole_store_raw(std::atomic<std::uint64_t>& cell, std::uint64_t value) noexcept {
    cell.store(value, std::memory_order_release);
}

[[gnu::used]] std::uint64_t sole_load_raw(std::atomic<std::uint64_t> const& cell) noexcept {
    return cell.load(std::memory_order_acquire);
}

// The raw form of a cell of an Option of a seat is a cell of the number, with
// zero for no seat.
[[gnu::used]] std::uint32_t word_option_load_raw(std::atomic<std::uint32_t> const& cell) noexcept {
    return cell.load(std::memory_order_acquire);
}

[[gnu::used]] void word_option_store_raw(std::atomic<std::uint32_t>& cell, std::uint32_t value) noexcept {
    cell.store(value, std::memory_order_release);
}

// The raw form of an Option of a size class is the byte of the class, with
// zero for no class.
[[gnu::used]] std::uint8_t size_class_some_raw(std::uint8_t number) noexcept { return number; }

// The raw form of the class of a run-time size: the key from the index of the
// highest bit, and the key plus one or zero for no class.
[[gnu::used]] std::uint8_t size_class_of_bytes_raw(std::size_t bytes) noexcept {
    std::size_t const last = bytes - 1;
    std::size_t const top = fixy::wrapping_narrow<std::size_t>(63 ^ __builtin_clzll(last | 64));
    std::size_t const key = 4 * top + ((last << 2) >> top) - 24;
    if (key >= 64) return 0;
    return fixy::wrapping_narrow<std::uint8_t>(key + 1);
}

// The raw form of a cell of an Option of a Ref is a cell of a pointer, with
// the null pointer for no object.
[[gnu::used]] Payload* ref_option_load_raw(std::atomic<Payload*> const& cell) noexcept {
    return cell.load(std::memory_order_acquire);
}

[[gnu::used]] void ref_option_store_raw(std::atomic<Payload*>& cell, Payload* value) noexcept {
    cell.store(value, std::memory_order_release);
}

[[gnu::used]] std::uint32_t view_sum_raw(std::uint32_t const* first, std::size_t count) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const* cursor = first; cursor != first + count; ++cursor) {
        sum += *cursor;
    }
    return sum;
}

[[gnu::used]] void view_loop_opaque_raw(std::uint32_t const* first) noexcept {
    for (std::uint32_t const* cursor = first; cursor != first + 64; ++cursor) {
        shape_sink(*cursor);
    }
}

// The cursor that a holder keeps: the position and the end.
struct RawCursor final {
    std::uint32_t const* at;
    std::uint32_t const* end;
};

[[gnu::used]] bool kept_cursor_next_raw(RawCursor& cursor) noexcept {
    if (cursor.at == cursor.end) return false;
    std::uint32_t const* const element = cursor.at;
    ++cursor.at;
    shape_sink(*element);
    return true;
}

[[gnu::used]] RawWindow view_window_raw(std::uint32_t const* first, std::size_t size, std::size_t offset,
                                        std::size_t count) noexcept {
    if (offset > size || count > size - offset) [[unlikely]] {
        return RawWindow{nullptr, ~std::size_t{0}};
    }
    return RawWindow{first + offset, count};
}

[[gnu::used]] RawWindow view_prefix_up_to_raw(std::uint32_t const* first, std::size_t size,
                                              std::size_t count) noexcept {
    return RawWindow{first, count < size ? count : size};
}

[[gnu::used]] bool view_append_raw(std::uint8_t* segment, std::size_t size, std::size_t used, std::uint8_t const* run,
                                   std::size_t run_size) noexcept {
    if (used > size || run_size > size - used) [[unlikely]] {
        return false;
    }
    std::memcpy(segment + used, run, run_size);
    return true;
}

[[gnu::used]] bool view_contains_raw(RawWindow run, std::uint32_t value) noexcept {
    for (std::size_t index = 0; index < run.count; ++index) {
        if (run.first[index] == value) return true;
    }
    return false;
}

[[gnu::used]] bool view_mut_copy_within_raw(RawHeap& run, std::size_t source, std::size_t count,
                                            std::size_t target) noexcept {
    if (source > run.count || count > run.count - source || target > run.count || count > run.count - target)
        [[unlikely]] {
        return false;
    }
    std::memmove(run.first + target, run.first + source, count * sizeof(std::uint32_t));
    return true;
}

[[gnu::used]] void view_fill_raw(std::uint8_t* first, std::size_t count) noexcept { std::memset(first, 0, count); }

// The three words of a ShapeSlot.
struct RawSlotWords final {
    std::uint64_t bytes{};
    std::uint64_t life{};
    std::uint64_t kind{};
};
[[gnu::used]] void class_run_fill_raw(RawSlotWords (&run)[5]) noexcept {
    for (RawSlotWords& slot : run) {
        slot.bytes = 0;
        slot.life = ~std::uint64_t{0};
        slot.kind = 0xFF00FF;
    }
}

[[gnu::used]] std::uint32_t fixed_array_at_raw(std::uint32_t const* first, std::uint32_t position) noexcept {
    return first[position];
}

[[gnu::used]] void heap_array_with_element_raw(RawHeap& array, std::size_t position, std::uint32_t bit) noexcept {
    array.first[position] |= bit;
}

[[gnu::used]] void masked_array_with_masked_raw(RawMasked& array, std::uint64_t key, std::uint32_t bit) noexcept {
    array.first[key & array.mask] |= bit;
}

[[gnu::used]] void heap_array_update_raw(RawHeap& array, std::size_t position, std::uint32_t bit) noexcept {
    array.first[position] |= bit;
}

[[gnu::used]] void masked_array_update_masked_raw(RawMasked& array, std::uint64_t key, std::uint32_t bit) noexcept {
    array.first[key & array.mask] |= bit;
}

struct RawShapeBatch final {
    std::uint64_t words[64];
    std::uint32_t halves[128];
};

[[gnu::used]] void fixed_array_copy_from_raw(RawShapeBatch& batch, std::uint64_t const* words,
                                             std::uint32_t const* halves) noexcept {
    std::memmove(batch.words, words, sizeof batch.words);
    std::memmove(batch.halves, halves, sizeof batch.halves);
}

// The pop of a batch of two holders: the same two copies.
[[gnu::used]] void keyed_holder_frame_pop_raw(RawShapeBatch& batch, std::uint64_t const* words,
                                              std::uint32_t const* halves) noexcept {
    std::memmove(batch.words, words, sizeof batch.words);
    std::memmove(batch.halves, halves, sizeof batch.halves);
}

// The pointer and the count of a heap array of words.
struct RawHeapWords final {
    std::uint64_t* first;
    std::size_t count;
};

// The raw twins of the holder probes.  The or of a bit at a position.
[[gnu::used]] void keyed_holder_with_element_raw(std::uint64_t* first, std::uint32_t position,
                                                 std::uint64_t bit) noexcept {
    first[position] |= bit;
}

// A copy between two arrays that do not overlap: one memcpy.
[[gnu::used]] void keyed_holder_frame_copy_raw(int* target, int const* source) noexcept {
    std::memcpy(target, source, 64 * sizeof(int));
}

// The loop of write_each over two runs that do not overlap, with restrict
// pointers.
[[gnu::used]] void keyed_holder_frame_write_each_raw(int* __restrict target, int const* __restrict source) noexcept {
    for (std::size_t position = 0; position != 64; ++position) {
        target[position] = source[position] * 2;
    }
}

// The loop of update_each: it reads the output at a position before it writes
// there, through plain pointers.
[[gnu::used]] void keyed_holder_frame_update_each_raw(int* target, int const* source) noexcept {
    for (std::size_t position = 0; position != 64; ++position) {
        target[position] = target[position] + source[position];
    }
}

// The copy into a heap array of a holder: the load of the pointer and one
// copy.
[[gnu::used]] void keyed_holder_heap_frame_copy_raw(RawHeapWords& target, std::uint64_t const* words) noexcept {
    std::memmove(target.first, words, 64 * sizeof(std::uint64_t));
}

// One store at a proven index.
[[gnu::used]] void fixed_array_set_raw(std::array<std::uint64_t, 64>& array, std::uint32_t index,
                                       std::uint64_t value) noexcept {
    array[index] = value;
}

// One read and one store of the word of the element.
[[gnu::used]] void fixed_array_update_raw(std::array<SlotOfWords, 64>& array, std::uint32_t index,
                                          std::uint64_t word) noexcept {
    array[index].third += word;
}

// The bound test of a window and one copy.
[[gnu::used]] bool heap_array_copy_window_raw(RawHeapWords& target, std::size_t start, std::uint64_t const* words,
                                              std::size_t count) noexcept {
    if (start > 64 || count > 64 - start) return false;
    std::memmove(target.first + start, words, count * sizeof(std::uint64_t));
    return true;
}

// Eight stores into the object of the result.
[[gnu::used]] std::array<std::uint64_t, 8> build_array_words_raw(std::uint64_t word) noexcept {
    std::array<std::uint64_t, 8> words{};
    for (std::uint64_t& element : words) {
        element = word;
    }
    return words;
}

// The stack and the frame of the records of an op before the window stack:
// the window test and the step of the top.
struct RawWindowStack final {
    std::uint64_t slots[64];
    std::size_t top;
};

[[gnu::used]] std::uint64_t window_loan_open_raw(RawWindowStack& stack, std::uint32_t count) noexcept {
    std::size_t const base = stack.top;
    [[assume(base <= 64)]];
    if (count > 64 - base) return 0;
    stack.top = base + count;
    stack.top = base;
    return count;
}

// An Option of an Index has the niche of the count: 16 is the empty value.
[[gnu::used]] std::uint32_t index_check_raw(std::size_t position) noexcept {
    return position < 16 ? static_cast<std::uint32_t>(position) : 16u;
}

// The raw step of a ring is the remainder of the next position.
[[gnu::used]] std::uint32_t index_next_cyclic_raw(std::uint32_t index) noexcept { return (index + 1u) % 8u; }

[[gnu::used]] std::uint32_t index_next_cyclic_odd_raw(std::uint32_t index) noexcept { return (index + 1u) % 5u; }

[[gnu::used]] RawText text_window_raw(char const* first, std::size_t size, std::size_t offset,
                                      std::size_t count) noexcept {
    if (offset > size || count > size - offset) [[unlikely]] {
        return RawText{nullptr, ~std::size_t{0}};
    }
    return RawText{first + offset, count};
}

// The raw form compares the two pointers, as the code that the query replaces
// did.  A bitwise or of the two compares has no branch, as the family side has
// none.  The hardening of a compare then tests the same compares on the two
// sides.
[[gnu::used]] bool text_is_window_of_raw(RawText part, RawText whole) noexcept {
    return !((part.first < whole.first) | (part.first + part.count > whole.first + whole.count));
}

[[gnu::used]] std::uint32_t text_window_digits_raw(char const* first, std::size_t size, std::size_t offset,
                                                   std::size_t count) noexcept {
    std::uint32_t value = 0;
    if (offset > size || count > size - offset) [[unlikely]] {
        return value;
    }
    for (char const* cursor = first + offset; cursor != first + offset + count; ++cursor) {
        value = value * 10u + static_cast<std::uint32_t>(*cursor - '0');
    }
    return value;
}

[[gnu::used]] std::uint32_t view_get_raw(RawColumn view, std::size_t position) noexcept {
    if (position >= view.count) [[unlikely]] {
        return 0;
    }
    return view.first[position];
}

[[gnu::used]] std::uint32_t view_window_sum_raw(std::uint32_t const* first, std::size_t size, std::size_t offset,
                                                std::size_t count) noexcept {
    std::uint32_t sum = 0;
    if (offset > size || count > size - offset) [[unlikely]] {
        return sum;
    }
    for (std::uint32_t const* cursor = first + offset; cursor != first + offset + count; ++cursor) {
        sum += *cursor;
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_window_fixed_raw(std::uint32_t const* first, std::size_t size,
                                                  std::size_t offset) noexcept {
    if (offset > size || 4 > size - offset) [[unlikely]] {
        return 0;
    }
    return first[offset] ^ first[offset + 3];
}

[[gnu::used]] std::uint32_t view_reverse_sum_raw(std::uint32_t const* first, std::size_t count) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const* after = first + count; after != first; --after) {
        sum += after[-1];
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_windows_sum_raw(std::uint32_t const* first, std::size_t count) noexcept {
    std::uint32_t sum = 0;
    std::uint32_t const* const end = count < 2 ? first : first + (count - 1);
    for (std::uint32_t const* cursor = first; cursor != end; ++cursor) {
        sum += cursor[0] ^ cursor[1];
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_chunks_sum_raw(std::uint32_t const* first, std::size_t count) noexcept {
    std::uint32_t sum = 0;
    std::uint32_t const* const end = first + count / 4 * 4;
    for (std::uint32_t const* cursor = first; cursor != end; cursor += 4) {
        sum += cursor[0] ^ cursor[3];
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_enumerate_sum_raw(std::uint32_t const* first) noexcept {
    std::uint32_t sum = 0;
    std::uint32_t position = 0;
    for (std::uint32_t const* cursor = first; cursor != first + 64; ++cursor) {
        sum += *cursor * position;
        ++position;
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_zip_fixed_sum_raw(std::uint32_t const* left, std::uint32_t const* right) noexcept {
    std::uint32_t sum = 0;
    std::uint32_t const* other = right;
    for (std::uint32_t const* cursor = left; cursor != left + 64; ++cursor) {
        sum += *cursor * *other;
        ++other;
    }
    return sum;
}

[[gnu::used]] std::uint32_t view_zip_sum_raw(std::uint32_t const* left, std::size_t left_count,
                                             std::uint32_t const* right, std::size_t right_count) noexcept {
    std::uint32_t sum = 0;
    if (left_count != right_count) {
        return sum;
    }
    for (std::size_t index = 0; index < left_count; ++index) {
        sum += left[index] * right[index];
    }
    return sum;
}

[[gnu::used]] float walk_map_fold_f32_raw(float const* first, std::size_t count) noexcept {
    float sum = 0.0f;
    for (std::size_t index = 0; index < count; ++index) {
        sum += first[index] * first[index];
    }
    return sum;
}

[[gnu::used]] std::uint32_t walk_map_fold_u32_raw(RawWindow run) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < run.count; ++index) {
        sum += run.first[index] * run.first[index];
    }
    return sum;
}

[[gnu::used]] std::size_t walk_filter_count_f32_raw(float const* first, std::size_t count) noexcept {
    std::size_t kept = 0;
    for (std::size_t index = 0; index < count; ++index) {
        if (first[index] > 0.5f) ++kept;
    }
    return kept;
}

[[gnu::used]] std::size_t walk_filter_count_u32_raw(std::uint32_t const* first, std::size_t count) noexcept {
    std::size_t kept = 0;
    for (std::size_t index = 0; index < count; ++index) {
        if (first[index] % 3 == 0) ++kept;
    }
    return kept;
}

[[gnu::used]] float walk_zip_fold_f32_raw(float const* left, float const* right) noexcept {
    float sum = 0.0f;
    for (std::size_t index = 0; index < 64; ++index) {
        sum += left[index] * right[index];
    }
    return sum;
}

[[gnu::used]] float walk_try_zip_fold_f32_raw(float const* left, std::size_t left_count, float const* right,
                                              std::size_t right_count) noexcept {
    if (left_count != right_count) return -1.0f;
    float sum = 0.0f;
    for (std::size_t index = 0; index < left_count; ++index) {
        sum += left[index] * right[index];
    }
    return sum;
}

[[gnu::used]] std::uint64_t walk_limit_fold_u64_raw(std::uint64_t const* extents, std::uint8_t rank) noexcept {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (std::size_t index = 0; index < rank && index < 8; ++index) {
        hash = (hash ^ extents[index]) * 0x100000001b3ULL;
    }
    return hash;
}

[[gnu::used]] std::uint32_t walk_long_chain_u32_raw(std::uint32_t const* left, std::uint32_t const* right) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < 64; ++index) {
        std::uint32_t const first = (left[index] + 3) * 5;
        std::uint32_t const second = right[index] ^ 0x55u;
        sum += first * second + 1;
    }
    return sum;
}

[[gnu::used]] std::uint32_t walk_filter_limit_fold_u32_raw(std::uint32_t const* first, std::size_t count,
                                                           std::uint32_t limit) noexcept {
    std::size_t left = limit;
    std::uint32_t sum = 0;
    if (left == 0) return sum;
    for (std::uint32_t const* cursor = first; cursor != first + count; ++cursor) {
        std::uint32_t const value = *cursor * 3;
        if (value % 7 != 0) continue;
        sum += value;
        if (--left == 0) break;
    }
    return sum;
}

[[gnu::used]] bool walk_map_any_u32_raw(std::uint32_t const* first) noexcept {
    for (std::uint32_t const* cursor = first; cursor != first + 64; ++cursor) {
        if ((*cursor >> 3) == 17) return true;
    }
    return false;
}

[[gnu::used]] bool walk_all_u32_raw(std::uint32_t const* first, std::size_t count) noexcept {
    for (std::uint32_t const* cursor = first; cursor != first + count; ++cursor) {
        if (*cursor >= 1000) return false;
    }
    return true;
}

[[gnu::used]] std::uint32_t walk_flat_map_fold_u32_raw(RawWindow const* runs, std::size_t count) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t run = 0; run < count; ++run) {
        for (std::size_t index = 0; index < runs[run].count; ++index) {
            sum += runs[run].first[index];
        }
    }
    return sum;
}

[[gnu::used]] float walk_map_fold_cursor_f32_raw(float const* first, std::size_t count) noexcept {
    float sum = 0.0f;
    for (std::size_t index = 0; index < count; ++index) {
        sum += first[index] * first[index];
    }
    return sum;
}

// The raw form of a cursor that skips the refused elements in its step: a
// scalar loop nest.
[[gnu::used]] std::size_t walk_filter_count_cursor_f32_raw(float const* first, std::size_t count) noexcept {
    float const* const end = first + count;
    float const* cursor = first;
    while (cursor != end && !(*cursor > 0.5f)) {
        ++cursor;
    }
    std::size_t kept = 0;
    while (cursor != end) {
        ++kept;
        ++cursor;
        while (cursor != end && !(*cursor > 0.5f)) {
            ++cursor;
        }
    }
    return kept;
}

[[gnu::used]] void branded_columns_raw(std::atomic<std::uint32_t>& cell, RawColumn first, RawColumn second,
                                       RawColumn third) noexcept {
    // A View states that the bytes of its count do not wrap.
    std::size_t const count = first.count;
    [[assume(count <= static_cast<std::size_t>(__PTRDIFF_MAX__) / sizeof(std::uint32_t))]];
    for (RawIndexCursor cursor{0, count}; cursor.at < cursor.count; ++cursor.at) {
        cell.store(first.first[cursor.at] + second.first[cursor.at] + third.first[cursor.at],
                   std::memory_order_release);
    }
}

[[gnu::used]] bool fixed_list_append_raw(RawList& list, std::uint32_t value) noexcept {
    if (list.count == 64) {
        return false;
    }
    list.slots[list.count] = value;
    ++list.count;
    return true;
}

[[gnu::used]] std::uint32_t fixed_list_take_last_raw(RawList& list) noexcept {
    if (list.count == 0) {
        return 0;
    }
    --list.count;
    return list.slots[list.count];
}

[[gnu::used]] std::uint32_t fixed_array_sum_raw(std::array<std::uint32_t, 16> const& array) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const element : array) {
        sum += element;
    }
    return sum;
}

[[gnu::used]] std::uint32_t heap_array_sum_raw(RawHeap const& array) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const* cursor = array.first; cursor != array.first + array.count; ++cursor) {
        sum += *cursor;
    }
    return sum;
}

// Takes the address of a block and its bytes, and does nothing: a raw release
// of an owner that keeps its count, as the sized free of C is.  The compiler
// cannot see the body, so a call stays in the code of the caller.
[[gnu::noipa]] void give_block(void* /*block*/, std::size_t /*bytes*/) noexcept {}

// The raw end of an array of words: the take of the two words, the zero
// words in the source, and the test of the storage with a call of the sized
// release.
[[gnu::used]] void heap_array_end_raw(RawHeapWords& held) noexcept {
    RawHeapWords const taken = held;
    held = RawHeapWords{nullptr, 0};
    if (taken.first != nullptr) give_block(taken.first, taken.count * sizeof(std::uint64_t));
}

// The raw form of a pair: the two words of the owner, and then the two words of the
// View that borrows from it.
struct RawPair final {
    RawHeapWords owner;
    RawHeapWords window;
};
[[gnu::used]] void paired_storage_mut_raw(RawPair& pair, std::uint64_t value) noexcept {
    std::uint64_t* const last = pair.owner.first + pair.owner.count;
    for (std::uint64_t* element = pair.owner.first; element != last; ++element) {
        *element = value;
    }
}

[[gnu::used]] bool bit_set_test_raw(std::uint64_t const* words, std::uint32_t position) noexcept {
    return ((words[position / 64] >> (position % 64)) & 1u) != 0;
}

[[gnu::used]] void bit_set_set_raw(std::uint64_t* words, std::uint32_t position) noexcept {
    words[position / 64] |= std::uint64_t{1} << (position % 64);
}

[[gnu::used]] bool bit_set_lane_test_raw(std::uint16_t const& word, std::uint8_t lane) noexcept {
    return ((std::uint32_t{word} >> lane) & 1u) != 0;
}

[[gnu::used]] std::uint8_t packed_word_get_raw(std::uint16_t word) noexcept {
    return static_cast<std::uint8_t>((std::uint32_t{word} >> 10) & 0x1Fu);
}

[[gnu::used]] std::uint16_t packed_word_with_raw(std::uint16_t word, std::uint8_t data) noexcept {
    if ((std::uint32_t{data} & ~0x1Fu) != 0) {
        return 0;
    }
    return static_cast<std::uint16_t>((std::uint32_t{word} & ~0x7C00u) | (std::uint32_t{data} << 10));
}

// A bitmap on the heap with its count of bits.
struct RawBits final {
    std::uint64_t* words = nullptr;
    std::uint32_t count = 0;
};

[[gnu::used]] bool heap_bit_set_test_raw(RawBits const& set, std::uint32_t position) noexcept {
    return ((set.words[position / 64] >> (position % 64)) & 1u) != 0;
}

// A generational table: the values, the free indexes, the generations, the
// counts of the slots, and the identity of the table.
struct RawSlots final {
    std::uint32_t* values = nullptr;
    std::uint32_t* free_stack = nullptr;
    std::uint32_t* generations = nullptr;
    std::uint32_t capacity = 0;
    std::uint32_t used = 0;
    std::uint32_t free_count = 0;
    std::uint32_t live = 0;
    std::uint64_t identity = 0;
};

// A key of a generational table: the identity of its table, and the index and
// the generation of its slot in one word.
struct RawSlotKey final {
    std::uint64_t identity = 0;
    std::uint64_t word = 0;
};

[[gnu::used]] std::uint32_t slot_map_get_raw(RawSlots const& map, RawSlotKey key) noexcept {
    if (key.identity != map.identity) [[unlikely]] {
        return 0;
    }
    std::uint32_t const index = static_cast<std::uint32_t>(key.word);
    // A slot holds a 32-bit generation, so the lookup compares the high half
    // of the key word in 32 bits, as the family does.
    if (static_cast<std::uint32_t>(key.word >> 32) != map.generations[index]) {
        return 0;
    }
    return map.values[index];
}

// The raw mint of a table of eight slots: the storage of the three runs from the door of
// the base, the identity from the same source as the family side, and the fields in the
// result.
[[gnu::used]] RawSlots slot_map_mint_raw(foundation::core::Alloc const& alloc) noexcept {
    using Words = foundation::core::detail::BoundedCount<std::uint32_t>;
    std::uint32_t* const words =
        foundation::core::detail::take_storage_<Words>(alloc, Words::count::template constant<24>());
    std::uint64_t const identity = foundation::core::detail::take_identity_word();
    return RawSlots{
        .values = words, .free_stack = words + 8, .generations = words + 16, .capacity = 8, .identity = identity};
}

[[gnu::used]] std::uint32_t fixed_list_sum_raw(RawList const& list) noexcept {
    std::uint32_t sum = 0;
    for (std::uint32_t const* cursor = list.slots; cursor != list.slots + list.count; ++cursor) {
        sum += *cursor;
    }
    return sum;
}

[[gnu::used]] std::uint32_t fixed_list_drain_raw(RawList& list) noexcept {
    std::size_t const count = list.count;
    [[assume(count <= 64)]];
    list.count = 0;
    std::uint32_t sum = 0;
    for (std::size_t position = 0; position != count; ++position) {
        sum += list.slots[position];
    }
    return sum;
}

// The three words of a probe owner.  The release adds to the cell of the
// family side, so the two sides do the same atomic work.
struct RawOwnerWords final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
};

[[gnu::used]] std::uint64_t owner_take_and_end_raw(RawOwnerWords& source) noexcept {
    std::uint64_t const first = source.first;
    std::uint64_t const second = source.second;
    std::uint64_t const third = source.third;
    source.first = 0;
    source.second = 0;
    source.third = 0;
    if (first != 0) static_cast<void>(released_words.fetch_add_acq_rel(second + third));
    return second;
}

// Takes the address of a block and does nothing.  The compiler cannot see
// the body, so the address escapes, and an aligned_alloc and a free of the block
// stay in the code of the caller.  The parameter is not const, so the
// compiler does not read the call as a read of the unwritten bytes.
[[gnu::noipa]] void hold_block(void* /*block*/) noexcept {}

// The storage of a block holds its bytes rounded up to the alignment (the
// storage of foundation/AlignedBytes.h), at the alignment 64 of the family
// probe.  Each address goes to hold_block, so the compiler keeps the two
// allocations.  Each release gives the bytes of the allocation back with the
// address (give_block).
[[gnu::used]] std::size_t aligned_bytes_mint_two_raw(std::size_t first_bytes, std::size_t second_bytes) noexcept {
    std::size_t const first_rounded = (first_bytes + 63) & ~std::size_t{63};
    std::size_t const second_rounded = (second_bytes + 63) & ~std::size_t{63};
    void* const one = __builtin_aligned_alloc(64, first_rounded);
    void* const two = __builtin_aligned_alloc(64, second_rounded);
    hold_block(one);
    hold_block(two);
    give_block(two, second_rounded);
    give_block(one, first_rounded);
    return first_bytes + second_bytes;
}

// The fields of a named block at the alignment 64: its storage and its count
// of bytes (the storage of foundation/AlignedBytes.h).
struct RawBlock final {
    std::uint8_t* storage;
    std::size_t bytes;
};

// A window of a block: the offset of its first byte and its count of bytes.
struct RawByteWindow final {
    std::size_t start;
    std::size_t length;
};

// The bits of a start or of a length of a window of floats that one pass does not
// admit: the top bit, so no end wraps, and the bits of a part of a float.
constexpr std::size_t kRefusedWindowBits = (std::size_t{1} << 63) | (sizeof(float) - 1);

// True when the block cannot lend the windows: the tests of each window, and then
// each pair.  It stands out of line, as the finder of the family does.
[[gnu::noinline]] bool raw_refuses_windows(RawBlock const& block, RawByteWindow const* windows,
                                           std::size_t count) noexcept {
    for (std::size_t at = 0; at != count; ++at) {
        RawByteWindow const window = windows[at];
        if (window.start > block.bytes || window.length > block.bytes - window.start) return true;
        if (window.length % sizeof(float) != 0) return true;
        if ((__builtin_bit_cast(std::uintptr_t, block.storage + window.start) & (alignof(float) - 1)) != 0) return true;
        for (std::size_t early = 0; early != at; ++early) {
            RawByteWindow const other = windows[early];
            if (other.length != 0 && window.length != 0 && other.start < window.start + window.length
                && window.start < other.start + other.length) {
                return true;
            }
        }
    }
    return false;
}

// Two pointer windows of a block.  One pass proves two windows that rise: the second
// one starts at or after the end of the first one, its end is inside the block, and
// one mask holds each other test.  Else the tests out of line decide.  Then value goes
// into the first element of each window that holds one.
[[gnu::used]] bool aligned_bytes_two_windows_raw(RawBlock& block, RawByteWindow first, RawByteWindow second,
                                                 float value) noexcept {
    std::uint8_t* const base = block.storage;
    std::size_t const bits = first.start | first.length | second.start | second.length;
    if (second.start < first.start + first.length || second.start + second.length > block.bytes
        || (bits & kRefusedWindowBits) != 0) [[unlikely]] {
        RawByteWindow const both[2] = {first, second};
        if (raw_refuses_windows(block, both, 2)) return false;
    }
    if (first.length != 0) *static_cast<float*>(static_cast<void*>(base + first.start)) = value;
    if (second.length != 0) *static_cast<float*>(static_cast<void*>(base + second.start)) = value;
    return true;
}

// The raw form of the static door: the two pointer windows of the raw form
// above, read from an array of the caller, as the door reads them.
[[gnu::used]] bool aligned_bytes_two_windows_static_raw(RawBlock& block, RawByteWindow const (&windows)[2],
                                                        float value) noexcept {
    RawByteWindow const& first = windows[0];
    RawByteWindow const& second = windows[1];
    std::uint8_t* const base = block.storage;
    std::size_t const bits = first.start | first.length | second.start | second.length;
    if (second.start < first.start + first.length || second.start + second.length > block.bytes
        || (bits & kRefusedWindowBits) != 0) [[unlikely]] {
        if (raw_refuses_windows(block, windows, 2)) return false;
    }
    if (first.length != 0) *static_cast<float*>(static_cast<void*>(base + first.start)) = value;
    if (second.length != 0) *static_cast<float*>(static_cast<void*>(base + second.start)) = value;
    return true;
}

// The raw form of the door of a ViewMut: the one pass over a list of windows of a
// run-time count, the first byte and the count of the floats of each window in an array
// of the frame, and the sum of the counts.  The run is empty after the call.
struct RawWindows final {
    RawByteWindow slots[8];
    std::uint32_t count;
};
struct RawFloats final {
    std::uint8_t* first;
    std::size_t count;
};

// The ends of the windows of a raw list, in a raw list that the function gives by
// value, as the door does.
struct RawEnds final {
    std::size_t slots[8];
    std::uint32_t count;
};
[[gnu::used]] void fixed_list_map_copies_raw(RawWindows const& list, RawEnds& mapped) noexcept {
    RawEnds built{};
    RawByteWindow const* const first = list.slots;
    std::uint32_t const count = list.count;
    [[assume(count <= 8)]];
    for (std::size_t position = 0; position != count; ++position) {
        RawByteWindow const window = first[position];
        built.slots[position] = window.start + window.length;
    }
    built.count = count;
    mapped = built;
}

[[gnu::used]] std::size_t view_mut_lent_windows_raw(RawBlock& run, RawWindows const& windows) noexcept {
    RawBlock const held = run;
    run = RawBlock{nullptr, 0};
    std::size_t bits = __builtin_bit_cast(std::uintptr_t, held.storage);
    std::size_t end = 0;
    bool is_rising = true;
    for (std::size_t at = 0; at != windows.count; ++at) {
        RawByteWindow const window = windows.slots[at];
        if (window.start < end) {
            is_rising = false;
            break;
        }
        bits |= window.start | window.length;
        end = window.start + window.length;
    }
    if (!is_rising || end > held.bytes || (bits & kRefusedWindowBits) != 0) [[unlikely]] {
        if (raw_refuses_windows(held, windows.slots, windows.count)) return ~std::size_t{0};
    }
    RawFloats views[8]{};
    for (std::size_t at = 0; at != windows.count; ++at) {
        RawByteWindow const window = windows.slots[at];
        views[at] = RawFloats{held.storage + window.start, window.length / sizeof(float)};
    }
    std::size_t total = 0;
    for (std::size_t at = 0; at != windows.count; ++at) {
        total += views[at].count;
    }
    return total;
}

// The raw form of an Option of a block is the two words of the block, with
// the null storage for no block.
[[gnu::used]] bool aligned_bytes_option_is_some_raw(RawBlock const& block) noexcept { return block.storage != nullptr; }

// The raw move assignment of a block: the source words, the zero words in the
// source, the old target words, the new target words, and the release of the
// old storage with its bytes, the storage of the block above.  The release is
// a call that the compiler cannot see (give_block), so the raw form keeps its
// test and its call.
[[gnu::used]] void aligned_bytes_option_move_raw(RawBlock& target, RawBlock& source) noexcept {
    RawBlock const taken = source;
    source = RawBlock{nullptr, 0};
    RawBlock const held = target;
    target = taken;
    if (held.storage != nullptr) give_block(held.storage, (held.bytes + 63) & ~std::size_t{63});
}

// The raw end of a block that the caller gives: the take of the words, the
// zero words in the source, and the release of the storage, as above.
[[gnu::used]] void aligned_bytes_option_end_raw(RawBlock& held) noexcept {
    RawBlock const taken = held;
    held = RawBlock{nullptr, 0};
    if (taken.storage != nullptr) give_block(taken.storage, (taken.bytes + 63) & ~std::size_t{63});
}

[[gnu::used]] std::uint32_t box_read_raw(std::unique_ptr<Payload>& box) noexcept { return box->value; }

// The raw form of an Option of a Box: the address of its object, with the
// null address for no object.
struct RawBox final {
    Payload* object;
};

[[gnu::used]] bool box_option_is_some_raw(RawBox const& held) noexcept { return held.object != nullptr; }

[[gnu::used]] bool option_owning_is_some_and_raw(std::optional<MovedWord> const& option, std::uint64_t limit) noexcept {
    return option.has_value() && option->value < limit;
}

// The raw holder of an object of the whole process: its storage and the
// address of the object in it.
struct ImmortalRaw final {
    alignas(Payload) unsigned char storage[sizeof(Payload)]{};
    Payload* object = nullptr;
};

[[gnu::used]] std::uint32_t immortal_read_raw(ImmortalRaw& holder) noexcept { return holder.object->value; }

// The raw form of the bins of a heap: three addresses of a stack of words, at
// the offsets of the bins of a HeapState, and the cold bodies of an empty and of a
// full bin.
struct RawBinStack final {
    std::uint64_t head = 0;
    std::uint64_t empty_end = 0;
    std::uint64_t full_begin = 0;
    std::uint64_t spare = 0;
};

struct RawHeapState final {
    unsigned char header[64]{};
    RawBinStack bins[65]{};
};

[[gnu::noipa, gnu::cold]] std::uint64_t raw_refill(RawHeapState& heap, std::uint32_t size_class) noexcept {
    return heap.bins[size_class].head == 0 ? 0 : 1;
}

[[gnu::noipa, gnu::cold]] void raw_flush(RawHeapState& heap, std::uint32_t size_class, std::uint64_t block) noexcept {
    heap.bins[size_class].head = heap.bins[size_class].full_begin + (block & 1);
}

[[gnu::used]] std::uint64_t heap_allocate_raw(RawHeapState& heap) noexcept {
    RawBinStack& bin = heap.bins[1];
    std::uint64_t const head = bin.head;
    if (head >= bin.empty_end) [[unlikely]]
        return raw_refill(heap, 1);
    bin.head = head + 8;
    return *__builtin_bit_cast(std::uint64_t*, head);
}

[[gnu::used]] void heap_release_raw(RawHeapState& heap, std::uint64_t block) noexcept {
    RawBinStack& bin = heap.bins[1];
    std::uint64_t const head = bin.head;
    if (head <= bin.full_begin) [[unlikely]] {
        raw_flush(heap, 1, block);
        return;
    }
    *__builtin_bit_cast(std::uint64_t*, head - 8) = block;
    bin.head = head - 8;
}

// The raw form of the front of a heap: the word of the chunk map, the own entry,
// the window and the bins, at the offsets of a HeapFront.
struct RawFront final {
    std::uint64_t chunk_map = 0;
    std::uint16_t own_entry = 0;
    unsigned char slow_path_fields[14]{};
    std::uint64_t window_base = 0;
    std::uint64_t window_bytes = 0;
    unsigned char other_fields[24]{};
    RawBinStack bins[65]{};
};

// The raw door out of line, for a miss of the bin: a take that gives its storage and
// never null, and a release with the words of the layout.  Both are cold, as the two
// functions of the storage door after a miss are.
[[nodiscard, gnu::noipa, gnu::cold, gnu::malloc, gnu::returns_nonnull]] void*
take_block(std::size_t /*bytes*/, std::size_t /*alignment*/) noexcept {
    alignas(64) static unsigned char storage[64];
    return storage;
}
[[gnu::noipa, gnu::cold]] void end_block(void* /*block*/, std::size_t /*bytes*/, std::size_t /*alignment*/) noexcept {}

// The raw pop of the bin of the class at the front of the thread, and the raw door
// for an empty bin.
template <std::size_t Class, std::size_t Bytes, std::size_t Align>
[[nodiscard, gnu::always_inline]] inline std::uint64_t pop_block() noexcept {
    RawBinStack& bin = __builtin_bit_cast(RawFront*, foundation::alloc::tls_heap_)->bins[Class];
    std::uint64_t const head = bin.head;
    if (head >= bin.empty_end) [[unlikely]]
        return __builtin_bit_cast(std::uint64_t, take_block(Bytes, Align));
    bin.head = head + 8;
    return *__builtin_bit_cast(std::uint64_t*, head);
}

// The raw push of an own block into the bin of its class, and the raw door for a block
// outside the window, for a block of another heap and for a full bin.
template <std::size_t Class, std::size_t Bytes, std::size_t Align>
[[gnu::always_inline]] inline void push_block(std::uint64_t block) noexcept {
    RawFront& front = *__builtin_bit_cast(RawFront*, foundation::alloc::tls_heap_);
    if (block - front.window_base >= front.window_bytes) [[unlikely]] {
        end_block(__builtin_bit_cast(void*, block), Bytes, Align);
        return;
    }
    // Another thread writes the map, so the raw form reads it with an acquire load
    // too, which GCC folds into no compare.
    if (__atomic_load_n(__builtin_bit_cast(std::uint16_t const*, front.chunk_map + (block >> 21) * 2), __ATOMIC_ACQUIRE)
        != front.own_entry) [[unlikely]] {
        end_block(__builtin_bit_cast(void*, block), Bytes, Align);
        return;
    }
    RawBinStack& bin = front.bins[Class];
    std::uint64_t const head = bin.head;
    if (head <= bin.full_begin) [[unlikely]] {
        end_block(__builtin_bit_cast(void*, block), Bytes, Align);
        return;
    }
    *__builtin_bit_cast(std::uint64_t*, head - 8) = block;
    bin.head = head - 8;
}

[[gnu::used]] std::uint64_t constant_block_take_raw() noexcept { return pop_block<1, 16, 8>(); }

[[gnu::used]] void constant_block_release_raw(std::uint64_t block) noexcept {
    // The state of an owner can hold no block, so the give tests its address.
    if (block != 0) push_block<1, 16, 8>(block);
}

// The raw move assignment of a Box: the source address, the null address in
// the source, the old target address, the new target address, and the
// push of the block of the old object.
[[gnu::used]] void box_option_move_raw(RawBox& target, RawBox& source) noexcept {
    RawBox const taken = source;
    source = RawBox{nullptr};
    RawBox const held = target;
    target = taken;
    if (held.object != nullptr) {
        push_block<1, sizeof(Payload), alignof(Payload)>(__builtin_bit_cast(std::uint64_t, held.object));
    }
}

// The raw end of a Box that the caller gives: the take of the address, the
// null address in the source, and the push of the block, as above.
[[gnu::used]] void box_option_end_raw(RawBox& held) noexcept {
    RawBox const taken = held;
    held = RawBox{nullptr};
    if (taken.object != nullptr) {
        push_block<1, sizeof(Payload), alignof(Payload)>(__builtin_bit_cast(std::uint64_t, taken.object));
    }
}

// The raw form of an arena: the first byte of the block, the offset of the next free
// byte and the end of the block, and the cold body that gets a new block.
struct RawArena final {
    unsigned char* block = nullptr;
    std::size_t offset = 0;
    std::size_t end = 0;
};

[[nodiscard, gnu::noipa, gnu::cold, gnu::returns_nonnull]] void* raw_arena_grow(RawArena& arena, std::size_t /*bytes*/,
                                                                                std::size_t /*alignment*/) noexcept {
    return &arena;
}

[[gnu::used]] ArenaNode& arena_make_raw(RawArena& arena, foundation::core::Alloc const& /*alloc*/,
                                        std::uint64_t word) noexcept {
    std::uint64_t const base = __builtin_bit_cast(std::uint64_t, arena.block);
    std::uint64_t const start = ((base + arena.offset + 7) & ~std::uint64_t{7}) - base;
    void* storage = nullptr;
    if (start + sizeof(ArenaNode) <= arena.end) [[likely]] {
        storage = arena.block + start;
        arena.offset = start + sizeof(ArenaNode);
    } else {
        storage = raw_arena_grow(arena, sizeof(ArenaNode), alignof(ArenaNode));
    }
    return *::new(storage) ArenaNode{word, word};
}

// The raw round trip of an object of 64 bytes: a pop, a memcpy, a load and a push.
struct RawCopied final {
    std::uint64_t words[8];
};

[[gnu::used]] std::uint64_t box_round_trip_raw(RawCopied const& source) noexcept {
    std::uint64_t const block = pop_block<4, sizeof(RawCopied), alignof(RawCopied)>();
    auto* const object = __builtin_bit_cast(RawCopied*, block);
    std::memcpy(object, &source, sizeof(RawCopied));
    std::uint64_t const word = object->words[7];
    push_block<4, sizeof(RawCopied), alignof(RawCopied)>(block);
    return word;
}

// The refill and the flush of a bin at a front, with the arguments that the heap gives
// them.
[[nodiscard, gnu::noipa, gnu::cold]] std::uint64_t refill_front(RawFront& front, std::uint8_t size_class) noexcept {
    return front.bins[size_class].head;
}
[[gnu::noipa, gnu::cold]] void flush_front(RawFront& front, std::uint8_t size_class, std::uint64_t block) noexcept {
    front.bins[size_class].head = block;
}

// The raw round trip in a scope: the pop from the bin at the front that the caller
// holds, and the push into the bin at the front of the thread, with one compare each.
[[gnu::used]] std::uint64_t local_box_round_trip_raw(RawFront* const& place, RawCopied const& source) noexcept {
    RawBinStack& from = place->bins[4];
    std::uint64_t const taken = from.head;
    std::uint64_t block = 0;
    if (taken >= from.empty_end) [[unlikely]] {
        block = refill_front(*place, 4);
    } else {
        from.head = taken + 8;
        block = *__builtin_bit_cast(std::uint64_t*, taken);
    }
    auto* const object = __builtin_bit_cast(RawCopied*, block);
    *object = source;
    std::uint64_t const word = object->words[7];
    RawFront& own = *__builtin_bit_cast(RawFront*, foundation::alloc::tls_heap_);
    RawBinStack& into = own.bins[4];
    std::uint64_t const head = into.head;
    if (head <= into.full_begin) [[unlikely]] {
        flush_front(own, 4, block);
        return word;
    }
    into.head = head - 8;
    *__builtin_bit_cast(std::uint64_t*, head - 8) = block;
    return word;
}

// The raw form of a loop of pairs on the heap of the thread: the cell read by
// hand, the cold claim for the sentinel, and the fast paths of the heap state
// with no scope, no brand and no block type.
[[gnu::used]] std::uint64_t heap_scope_pairs_raw(std::uint32_t pairs) noexcept {
    foundation::alloc::HeapFront* const front = foundation::alloc::tls_heap_;
    foundation::alloc::HeapState* heap = &foundation::alloc::HeapState::behind(*front);
    if (front == &foundation::alloc::sentinel_front_) [[unlikely]] {
        heap = &foundation::alloc::claim_thread_heap(foundation::effects::testing::test().alloc);
    }
    std::uint64_t sum = 0;
    for (std::uint32_t index = 0; index < pairs; ++index) {
        foundation::alloc::AddressWord const block = foundation::heap::RawHeap::allocate(
            foundation::effects::testing::test(), *heap, foundation::alloc::SizeClass::constant<1>());
        sum += static_cast<std::uint64_t>(block);
        foundation::heap::RawHeap::release(foundation::effects::testing::test(), *heap,
                                           foundation::alloc::SizeClass::constant<1>(), block);
    }
    return sum;
}

[[gnu::used]] void seat_step_send_raw(std::optional<StepHandle>& slot, std::uint64_t item) noexcept {
    slot.emplace(std::move(*slot).send(item));
}

[[gnu::used]] Payload* box_in_hole_raw(void* storage, std::uint32_t value) noexcept {
    return ::new(storage) Payload{value};
}

[[gnu::used]] std::uint32_t ref_read_raw(Payload const* payload) noexcept { return payload->value; }

// The two words of a CallRef with the address as a pointer to void, and its
// call, which takes the argument by value and gives the thunk a reference.
struct RawCallRef {
    void* object;
    std::uint32_t (*thunk)(void*, std::uint32_t&&) noexcept;

    std::uint32_t operator()(std::uint32_t value) const noexcept {
        return thunk(object, static_cast<std::uint32_t&&>(value));
    }
};

[[gnu::used]] std::uint32_t call_ref_call_raw(RawCallRef const& call, std::uint32_t value) noexcept {
    return call(value);
}

[[gnu::used]] std::uint32_t option_expect_raw(std::optional<std::uint32_t> option) noexcept { return *option; }

[[gnu::used]] RawWindow option_expect_niche_raw(RawWindow window) noexcept { return window; }

[[gnu::used]] std::uint32_t option_match_raw(std::optional<std::uint32_t> option) noexcept {
    return option ? *option * 3u : 0u;
}

[[gnu::used]] std::uint32_t option_loop_raw(std::optional<std::uint32_t> option, std::uint32_t total) noexcept {
    if (option) {
        total += *option;
    }
    return total;
}

[[gnu::used]] std::uint32_t option_value_or_raw(std::optional<std::uint32_t> option) noexcept {
    return option.value_or(7u);
}

[[gnu::used]] std::uint64_t option_take_raw(std::optional<std::uint64_t>& held) noexcept {
    std::uint64_t const value = held.value_or(0u);
    held.reset();
    return value;
}

[[gnu::used]] bool option_is_some_raw(std::optional<std::uint64_t> const& option) noexcept {
    return option.has_value();
}

[[gnu::used]] bool option_niche_equal_raw(std::uint64_t const& left, std::uint64_t const& right) noexcept {
    return left == right;
}

[[gnu::used]] void option_clear_block_raw(std::optional<Block64>& held) noexcept { held = std::nullopt; }

[[gnu::used]] void option_fill_linear_raw(std::optional<std::uint64_t>& held, std::uint64_t value) noexcept {
    held.emplace(value);
}

// The raw end empties the optional with no test, and a full optional drops
// its payload.
[[gnu::used]] void option_end_linear_raw(std::optional<std::uint64_t>&& held) noexcept { held.reset(); }

[[gnu::used]] void option_end_owned_raw(std::optional<std::uint64_t>&& held) noexcept {
    std::optional<std::uint64_t> const ended{std::move(held)};
    held.reset();
    static_cast<void>(ended);
}

// The raw form of an Option of a word is a size and a flag word, which come
// back in two registers.
struct RawWord final {
    std::size_t value;
    std::size_t holds;
};

[[gnu::used]] RawWord option_empty_word_raw() noexcept { return RawWord{0, 0}; }

[[gnu::used]] RawWord option_word_below_raw(std::size_t value, std::size_t limit) noexcept {
    if (value >= limit) return RawWord{0, 0};
    return RawWord{value, 1};
}

[[gnu::used]] RawWord option_sealed_word_below_raw(std::size_t value, std::size_t limit) noexcept {
    if (value >= limit) return RawWord{0, 0};
    return RawWord{value, 1};
}

[[gnu::used]] std::size_t option_sealed_match_raw(RawWord option) noexcept {
    return option.holds != 0 ? option.value * 3u : 0u;
}

[[gnu::used]] bool option_equal_raw(std::optional<std::uint32_t> left, std::optional<std::uint32_t> right) noexcept {
    return left == right;
}

[[gnu::used]] bool option_equal_word_raw(std::optional<std::uint64_t> left,
                                         std::optional<std::uint64_t> right) noexcept {
    return left == right;
}

[[gnu::used]] std::uint32_t* option_ref_some_raw(std::uint32_t& slot) noexcept { return &slot; }

[[gnu::used]] std::expected<std::uint32_t, Code32> option_ok_or_raw(std::optional<std::uint32_t> option) noexcept {
    if (option) return *option;
    return std::unexpected(Code32::gone);
}

[[gnu::used]] std::optional<std::uint32_t> option_try_raw(std::optional<std::uint32_t> option) noexcept {
    if (!option) return std::nullopt;
    return *option + 1u;
}

[[gnu::used]] std::expected<std::uint32_t, Code32>
result_try_raw(std::expected<std::uint32_t, Code32> result) noexcept {
    if (!result) return std::unexpected(result.error());
    return *result + 1u;
}

[[gnu::used]] std::expected<std::uint32_t, NetError8>
result_try_convert_raw(std::expected<std::uint32_t, Code8> result) noexcept {
    if (!result) return std::unexpected(NetError8{result.error()});
    return *result + 1u;
}

[[gnu::used]] std::uint32_t result_expect_raw(std::expected<std::uint32_t, Code32> result) noexcept { return *result; }

[[gnu::used]] std::uint32_t result_match_raw(std::expected<std::uint32_t, Code32> result) noexcept {
    return result ? *result * 3u : static_cast<std::uint32_t>(result.error());
}

// The raw form of a OneOf is a storage word that holds each alternative and
// a tag of one byte after it.  A union gives the same layout, but the rule
// proof-routes refuses a union, because it can hold a proof type.
struct RawReading final {
    std::uint32_t storage;
    std::uint8_t tag;
};

[[gnu::used]] std::uint32_t one_of_match_raw(RawReading reading) noexcept {
    if (reading.tag == 0) return reading.storage * 3u;
    if (reading.tag == 1) return reading.storage;
    return std::uint32_t{static_cast<std::uint16_t>(reading.storage)} + 5u;
}

[[gnu::used]] std::size_t one_of_which_raw(RawReading const& reading) noexcept { return reading.tag; }

[[gnu::used]] std::uint32_t one_of_get_raw(RawReading const& reading) noexcept {
    return reading.tag == 0 ? reading.storage : 0u;
}

[[gnu::used]] std::uint32_t switch_unreachable_raw(Kind kind) noexcept {
    switch (kind) {
        case Kind::first:
            return 11;
        case Kind::second:
            return 23;
        case Kind::third:
            return 37;
        case Kind::fourth:
            return 41;
        default:
            std::unreachable();
    }
}

// The raw form of a match over the four kinds is the hand switch.
[[gnu::used]] std::uint32_t enum_match_kind_raw(Kind kind) noexcept {
    switch (kind) {
        case Kind::first:
            return 11;
        case Kind::second:
            return 23;
        case Kind::third:
            return 37;
        case Kind::fourth:
            return 41;
        default:
            std::unreachable();
    }
}

// The raw form of a Record is a struct with the same members.
struct RawWords final {
    std::uint64_t first;
    std::uint64_t second;
};

// A hand-written struct.  Its == is the compare of the members by hand, and
// its <=> is the defaulted <=> of the struct.
struct RawPair32 final {
    std::uint32_t first;
    std::uint32_t second;

    friend std::strong_ordering operator<=>(RawPair32 const&, RawPair32 const&) noexcept = default;
};

struct RawTokens final {
    [[no_unique_address]] TokenA first;
    [[no_unique_address]] TokenB second;
};

[[gnu::used]] RawWords record_return_raw(std::uint64_t first, std::uint64_t second) noexcept {
    return RawWords{first, second};
}

[[gnu::used]] std::uint64_t record_binding_raw(RawWords record) noexcept { return record.first + record.second; }

[[gnu::used]] bool record_equal_raw(RawPair32 const& left, RawPair32 const& right) noexcept {
    return left.first == right.first && left.second == right.second;
}

[[gnu::used]] bool record_order_raw(RawPair32 left, RawPair32 right) noexcept { return std::is_lt(left <=> right); }

[[gnu::used]] RawTokens record_pass_tokens_raw(RawTokens tokens) noexcept { return tokens; }

struct RawProtocolRecord final {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint16_t lane = 0;
    Kind kind = Kind::first;
    bool flag = false;

    friend std::strong_ordering operator<=>(RawProtocolRecord const&, RawProtocolRecord const&) noexcept = default;
};

// The reason of a refused image, as a hand reader gives it.
struct RawDecodeFault final {
    std::uint32_t offset = 0;
    std::uint8_t reason = 0;
};

[[gnu::used]] bool protocol_equal_raw(RawProtocolRecord const& left, RawProtocolRecord const& right) noexcept {
    return left.key == right.key && left.count == right.count && left.lane == right.lane && left.kind == right.kind
        && left.flag == right.flag;
}

[[gnu::used]] bool protocol_order_raw(RawProtocolRecord const& left, RawProtocolRecord const& right) noexcept {
    return std::is_lt(left <=> right);
}

[[gnu::used]] std::uint64_t protocol_hash_raw(RawProtocolRecord const& value) noexcept {
    std::uint64_t const high = std::uint64_t{value.count} | (std::uint64_t{value.lane} << 32)
                             | (static_cast<std::uint64_t>(value.kind) << 48)
                             | (static_cast<std::uint64_t>(value.flag ? 1U : 0U) << 56);
    __extension__ using Wide = unsigned __int128;
    Wide const product =
        static_cast<Wide>(value.key ^ 0x13198a2e03707344ULL) * static_cast<Wide>(high ^ 0x243f6a8885a308d3ULL);
    return static_cast<std::uint64_t>(product) ^ static_cast<std::uint64_t>(product >> 64);
}

[[gnu::used]] void protocol_encode_raw(RawProtocolRecord const& value, std::byte* out) noexcept {
    std::uint8_t const flag = value.flag ? 1 : 0;
    std::memcpy(out, &value.key, 8);
    std::memcpy(out + 8, &value.count, 4);
    std::memcpy(out + 12, &value.lane, 2);
    std::memcpy(out + 14, &value.kind, 1);
    std::memcpy(out + 15, &flag, 1);
}

[[gnu::used]] std::expected<RawProtocolRecord, RawDecodeFault> protocol_decode_raw(std::byte const* image) noexcept {
    RawProtocolRecord value{};
    std::uint8_t kind = 0;
    std::uint8_t flag = 0;
    std::memcpy(&value.key, image, 8);
    std::memcpy(&value.count, image + 8, 4);
    std::memcpy(&value.lane, image + 12, 2);
    std::memcpy(&kind, image + 14, 1);
    if (kind > 3) return std::unexpected(RawDecodeFault{14, 1});
    std::memcpy(&flag, image + 15, 1);
    if (flag > 1) return std::unexpected(RawDecodeFault{15, 0});
    value.kind = static_cast<Kind>(kind);
    value.flag = flag == 1;
    return value;
}

[[gnu::used]] bool protocol_equal_double_raw(double left, double right) noexcept {
    return std::bit_cast<std::uint64_t>(left) == std::bit_cast<std::uint64_t>(right);
}

[[gnu::used]] bool fixed_array_order_raw(std::array<std::uint32_t, 4> const& left,
                                         std::array<std::uint32_t, 4> const& right) noexcept {
    return std::is_lt(left <=> right);
}

// Four words, and a word of 8 or 2 bytes at any address.
struct RawFourWords final {
    std::uint64_t first;
    std::uint64_t second;
    std::uint64_t third;
    std::uint64_t fourth;
};
typedef std::uint64_t RawLoadedWord __attribute__((aligned(1), may_alias));
typedef std::uint16_t RawStoredWord __attribute__((aligned(1), may_alias));

// Seven bytes at any address, as a part of 4, of 2 and of 1 byte.
struct [[gnu::packed, gnu::may_alias]] RawSevenBytes final {
    std::uint32_t low{};
    std::uint16_t middle{};
    std::uint8_t high{};
};

// A snapshot of three words and its counter.
struct RawSnapshot final {
    std::atomic<std::uint64_t> first{};
    std::atomic<std::uint64_t> second{};
    std::atomic<std::uint64_t> third{};
    alignas(64) std::atomic<std::uint64_t> counter{};
};
struct RawThreeWords final {
    std::uint64_t first{};
    std::uint64_t second{};
    std::uint64_t third{};
};

[[gnu::used]] void memory_copy_fixed_raw(RawFourWords& to, RawFourWords const& from) noexcept { to = from; }

[[gnu::used]] void memory_copy_run_raw(RawHeap to, RawWindow from) noexcept {
    std::memcpy(to.first, from.first, from.count * sizeof(std::uint32_t));
}

// One byte of each line, by one load and one store that GCC keeps.
[[gnu::used]] void own_lines_run_raw(RawHeap& run) noexcept {
    // The door takes the run by move, which leaves an empty run behind.
    RawHeap const taken = run;
    run = RawHeap{nullptr, 0};
    unsigned char volatile* const first = reinterpret_cast<unsigned char*>(taken.first);
    std::uintptr_t const address = reinterpret_cast<std::uintptr_t>(taken.first);
    std::size_t const bytes = taken.count * sizeof(std::uint32_t);
    for (std::size_t offset = 0; offset < bytes; offset += 64 - (address + offset) % 64) {
        unsigned char const kept = first[offset];
        first[offset] = kept;
    }
}

// One word, by one load and one store.  GCC joins no volatile access with its
// neighbors, so the moves of a run stay apart.
[[gnu::always_inline]] inline void move_word_raw(std::uint32_t volatile& to,
                                                 std::uint32_t const volatile& from) noexcept {
    std::uint32_t const word = from;
    to = word;
}

[[gnu::used]] void memory_copy_short_raw(RawHeap to, RawWindow from) noexcept {
    std::size_t const bytes = from.count * sizeof(std::uint32_t);
    if ((bytes & 16) != 0) {
        move_word_raw(to.first[0], from.first[0]);
        move_word_raw(to.first[1], from.first[1]);
        move_word_raw(to.first[2], from.first[2]);
        move_word_raw(to.first[3], from.first[3]);
    }
    if ((bytes & 8) != 0) {
        std::size_t const at = (bytes & ~std::size_t{15}) / 4;
        move_word_raw(to.first[at], from.first[at]);
        move_word_raw(to.first[at + 1], from.first[at + 1]);
    }
    if ((bytes & 4) != 0) {
        std::size_t const at = (bytes & ~std::size_t{7}) / 4;
        move_word_raw(to.first[at], from.first[at]);
    }
}

[[gnu::used]] bool memory_equal_fixed_raw(RawFourWords const& left, RawFourWords const& right) noexcept {
    return std::memcmp(&left, &right, sizeof(left)) == 0;
}

[[gnu::used]] std::uint64_t memory_load_word_raw(RawLoadedWord const& bytes) noexcept { return bytes; }

[[gnu::used]] void memory_store_word_raw(RawStoredWord& bytes, std::uint16_t word) noexcept { bytes = word; }

[[gnu::used]] std::uint64_t byte_word_read_raw(RawSevenBytes const& bytes) noexcept {
    std::uint64_t const low = bytes.low;
    std::uint64_t const middle = bytes.middle;
    std::uint64_t const high = bytes.high;
    return low | (middle << 32) | (high << 48);
}

[[gnu::used]] void byte_word_write_raw(RawSevenBytes& bytes, std::uint64_t word) noexcept {
    bytes.low = static_cast<std::uint32_t>(word & 0xffffffff);
    bytes.middle = static_cast<std::uint16_t>((word >> 32) & 0xffff);
    bytes.high = static_cast<std::uint8_t>((word >> 48) & 0xff);
}

[[gnu::used]] std::optional<RawThreeWords> snapshot_try_load_raw(RawSnapshot const& cell) noexcept {
    std::uint64_t const before = cell.counter.load(std::memory_order_acquire);
    if ((before & 1) != 0) [[unlikely]]
        return std::nullopt;
    std::uint64_t const first = cell.first.load(std::memory_order_acquire);
    std::uint64_t const second = cell.second.load(std::memory_order_acquire);
    std::uint64_t const third = cell.third.load(std::memory_order_acquire);
    if (before != cell.counter.load(std::memory_order_acquire)) [[unlikely]]
        return std::nullopt;
    return std::optional<RawThreeWords>{std::in_place, first, second, third};
}

[[gnu::used]] std::optional<std::uint32_t> scalar_checked_add_raw(std::uint32_t left, std::uint32_t right) noexcept {
    std::uint32_t sum = 0;
    if (__builtin_add_overflow(left, right, &sum)) return std::nullopt;
    return sum;
}

[[gnu::used]] std::optional<std::uint64_t> scalar_checked_add_wide_raw(std::uint64_t left,
                                                                       std::uint64_t right) noexcept {
    std::uint64_t sum = 0;
    if (__builtin_add_overflow(left, right, &sum)) return std::nullopt;
    return sum;
}

[[gnu::used]] std::optional<std::int32_t> scalar_checked_div_raw(std::int32_t dividend, std::int32_t divisor) noexcept {
    if (divisor == 0 || (dividend == std::numeric_limits<std::int32_t>::min() && divisor == -1)) return std::nullopt;
    return dividend / divisor;
}

[[gnu::used]] std::uint64_t scalar_wrapping_shl_raw(std::uint64_t value, int count) noexcept {
    return value << (static_cast<unsigned>(count) & 63u);
}

[[gnu::used]] std::int64_t scalar_saturating_add_raw(std::int64_t left, std::int64_t right) noexcept {
    return std::saturating_add(left, right);
}

// The raw form of a strict form is the plain operation, which wraps.
[[gnu::used]] std::uint64_t scalar_strict_add_raw(std::uint64_t left, std::uint64_t right) noexcept {
    return left + right;
}

[[gnu::used]] std::uint64_t scalar_strict_mul_raw(std::uint64_t left, std::uint64_t right) noexcept {
    return left * right;
}

[[gnu::used]] std::size_t scalar_strict_layout_raw(std::size_t count) noexcept {
    return (count * 24 + 63) & ~std::size_t{63};
}

// std::midpoint rounds toward its first operand, so it orders the two.
[[gnu::used]] std::uint64_t scalar_midpoint_raw(std::uint64_t first, std::uint64_t second) noexcept {
    return std::midpoint(first, second);
}

struct RawWideProduct final {
    std::uint64_t low;
    std::uint64_t high;
};

// The raw division of 128 bits by 64 bits is the one divq of RDX:RAX, which
// the caller keeps below the divisor in its high half.  A division of
// unsigned __int128 would call __udivti3 of libgcc, and the rule refuses a
// family side that adds a division that its raw side lacks.
[[gnu::used]] std::uint64_t scalar_divide_wide_raw(std::uint64_t high, std::uint64_t low,
                                                   std::uint64_t divisor) noexcept {
    std::uint64_t quotient = low;
    std::uint64_t remainder = high;
    __asm__("divq %[divisor]" : "+a"(quotient), "+d"(remainder) : [divisor] "rm"(divisor) : "cc");
    return quotient;
}

[[gnu::used]] RawWideProduct scalar_widening_mul_raw(std::uint64_t left, std::uint64_t right) noexcept {
    __extension__ using Wide = unsigned __int128;
    Wide const product = static_cast<Wide>(left) * static_cast<Wide>(right);
    return RawWideProduct{static_cast<std::uint64_t>(product), static_cast<std::uint64_t>(product >> 64)};
}

[[gnu::used]] double scalar_min_float_raw(double left, double right) noexcept { return std::min(left, right); }

struct RawBounds final {
    std::int32_t lo;
    std::int32_t hi;
};

[[gnu::used]] std::int32_t scalar_clamp_bounds_raw(std::int32_t value, RawBounds range) noexcept {
    return std::clamp(value, range.lo, range.hi);
}

[[gnu::used]] bool scalar_compare_mixed_raw(std::int64_t left, std::uint64_t right) noexcept {
    return std::cmp_less(left, right);
}

[[gnu::used]] bool scalar_fits_raw(std::int32_t value) noexcept { return std::in_range<std::uint8_t>(value); }

[[gnu::used]] std::uint32_t scalar_unsigned_abs_raw(std::int32_t value) noexcept {
    return value < 0 ? 0u - static_cast<std::uint32_t>(value) : static_cast<std::uint32_t>(value);
}

[[gnu::used]] std::optional<std::uint32_t> scalar_narrow_checked_raw(std::uint64_t value) noexcept {
    if (value > std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    return static_cast<std::uint32_t>(value);
}

[[gnu::used]] std::optional<std::int32_t> scalar_narrow_float_raw(double value) noexcept {
    if (!(value > -2147483649.0 && value < 2147483648.0)) return std::nullopt;
    return static_cast<std::int32_t>(value);
}

[[gnu::used]] std::int16_t scalar_narrow_saturating_raw(std::int64_t value) noexcept {
    if (value < std::numeric_limits<std::int16_t>::min()) return std::numeric_limits<std::int16_t>::min();
    if (value > std::numeric_limits<std::int16_t>::max()) return std::numeric_limits<std::int16_t>::max();
    return static_cast<std::int16_t>(value);
}

[[gnu::used]] std::uint64_t scalar_widen_raw(std::uint32_t value) noexcept { return value; }

[[gnu::used]] int scalar_popcount_raw(std::uint64_t value) noexcept { return std::popcount(value); }

[[gnu::used]] int scalar_countl_zero_raw(std::uint64_t value) noexcept { return std::countl_zero(value); }

[[gnu::used]] std::uint64_t scalar_rotl_raw(std::uint64_t value, int count) noexcept { return std::rotl(value, count); }

[[gnu::used]] std::uint32_t scalar_byteswap_raw(std::uint32_t value) noexcept { return std::byteswap(value); }

// std::bit_ceil is undefined past the top bit, so the raw form tests the
// range first.
[[gnu::used]] std::optional<std::uint32_t> scalar_bit_ceil_raw(std::uint32_t value) noexcept {
    if (value > (std::uint32_t{1} << 31)) return std::nullopt;
    return std::bit_ceil(value);
}

[[gnu::used]] std::uint64_t scalar_low_mask_raw(int count) noexcept {
    if (count <= 0) return 0;
    if (count >= 64) return ~std::uint64_t{0};
    return (std::uint64_t{1} << count) - 1;
}

[[gnu::used]] std::uint64_t scalar_bit_cast_raw(double value) noexcept { return std::bit_cast<std::uint64_t>(value); }

[[gnu::used]] std::optional<bool> scalar_decode_bool_raw(std::uint8_t byte) noexcept {
    if (byte > 1) return std::nullopt;
    return byte == 1;
}

[[gnu::used]] std::optional<std::uint32_t> scalar_id_decode_raw(std::uint32_t word) noexcept {
    if (word == std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
    return word;
}

[[gnu::used]] bool scalar_fp_is_nan_raw(double value) noexcept { return std::isnan(value); }

[[gnu::used]] double scalar_fp_abs_raw(double value) noexcept { return std::fabs(value); }

[[gnu::used]] double scalar_fp_sqrt_raw(double value) noexcept { return std::sqrt(value); }

[[gnu::used]] double scalar_fp_fma_raw(double left, double right, double addend) noexcept {
    return std::fma(left, right, addend);
}

[[gnu::used]] std::uint64_t scalar_fp_total_key_raw(double value) noexcept {
    auto const bits = std::bit_cast<std::uint64_t>(value);
    auto const spread = static_cast<std::uint64_t>(static_cast<std::int64_t>(bits) >> 63);
    return bits ^ (spread | (std::uint64_t{1} << 63));
}

[[gnu::used]] std::uint64_t scalar_exchange_raw(std::uint64_t& slot, std::uint64_t value) noexcept {
    return std::exchange(slot, value);
}

[[gnu::used]] void scalar_swap_raw(std::uint64_t& left, std::uint64_t& right) noexcept { std::swap(left, right); }

[[gnu::used]] std::optional<std::uint32_t> scalar_quantity_add_raw(std::uint32_t left, std::uint32_t right) noexcept {
    std::uint32_t sum = 0;
    if (__builtin_add_overflow(left, right, &sum)) return std::nullopt;
    return sum;
}

[[gnu::used]] std::optional<std::uint32_t> scalar_quantity_to_finer_raw(std::uint32_t value) noexcept {
    std::uint32_t product = 0;
    if (__builtin_mul_overflow(value, 1000u, &product)) return std::nullopt;
    return product;
}

[[gnu::used]] std::optional<std::uint32_t> scalar_quantity_to_coarser_raw(std::uint32_t value) noexcept {
    if (value % 1000u != 0) return std::nullopt;
    return value / 1000u;
}

[[gnu::used]] std::optional<std::uint32_t> scalar_quantity_product_raw(std::uint32_t rate,
                                                                       std::uint32_t seconds) noexcept {
    std::uint32_t product = 0;
    if (__builtin_mul_overflow(rate, seconds, &product)) return std::nullopt;
    return product;
}

// The one division, and the canonical NaN of the mask of the sign bit.
[[gnu::used]] double scalar_quantity_float_quotient_raw(double peak, double bandwidth) noexcept {
    double const quotient = peak / bandwidth;
    auto const magnitude = std::bit_cast<std::uint64_t>(quotient) & ~(std::uint64_t{1} << 63);
    return magnitude > std::uint64_t{0x7FF0000000000000} ? std::numeric_limits<double>::quiet_NaN() : quotient;
}

// The ten rounds of Philox4x32-10 over a std::array counter and key, with
// one 64-bit product for the two halves of each multiplied word.
[[gnu::used]] std::uint32_t scalar_philox_generate_raw(std::uint64_t offset, std::uint64_t key) noexcept {
    std::array<std::uint32_t, 4> counter{static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(offset >> 32),
                                         0u, 0u};
    std::array<std::uint32_t, 2> words{static_cast<std::uint32_t>(key), static_cast<std::uint32_t>(key >> 32)};
    for (int round = 0; round < 10; round++) {
        std::uint64_t const product0 = std::uint64_t{0xD2511F53u} * counter[0];
        std::uint64_t const product1 = std::uint64_t{0xCD9E8D57u} * counter[2];
        counter = {
            static_cast<std::uint32_t>(product1 >> 32) ^ counter[1] ^ words[0], static_cast<std::uint32_t>(product1),
            static_cast<std::uint32_t>(product0 >> 32) ^ counter[3] ^ words[1], static_cast<std::uint32_t>(product0)};
        words[0] += 0x9E3779B9u;
        words[1] += 0xBB67AE85u;
    }
    return counter[0] ^ counter[1] ^ counter[2] ^ counter[3];
}

// The raw form of a token is an empty class that the ABI passes in no
// register.
struct RawToken final {};

[[gnu::used]] int linear_consume_raw(int value) noexcept { return value; }

[[gnu::used]] std::uint64_t linear_consume_word_raw(std::uint64_t value) noexcept { return value; }

[[gnu::used]] void linear_assign_raw(int& target, int& source) noexcept { target = source; }

[[gnu::used]] RawToken token_pass_raw(RawToken token) noexcept { return token; }

[[gnu::used]] void token_assign_raw(RawToken& target, RawToken& source) noexcept { target = source; }

// The raw form of a contract check is the language assertion, which the
// contract semantic of the unit controls.
[[gnu::used]] std::uint64_t contract_pre_raw(std::uint64_t index, std::uint64_t count) noexcept {
    contract_assert(index < count);
    return index * 3;
}

[[gnu::used]] std::uint64_t contract_post_raw(std::uint64_t index, std::uint64_t count) noexcept {
    std::uint64_t const tripled = index * 3;
    contract_assert(tripled != count);
    return tripled;
}

[[gnu::used]] std::uint64_t contract_pre_msg_raw(std::uint64_t index, std::uint64_t count) noexcept {
    contract_assert(index < count);
    return index * 3;
}

// The lines of one direction of a dialog by hand: a turn and an item in each place, two sets
// of eight look places, and the poll place.
struct alignas(128) RawTurnPlace final {
    std::atomic<std::uint64_t> turn{0};
    std::uint64_t item = 0;
};
struct RawTurnLines final {
    RawTurnPlace looked[2][8]{};
    RawTurnPlace polled{};
};

[[gnu::always_inline]] inline void store_place_raw(RawTurnPlace& place, std::uint64_t turn,
                                                   std::uint64_t item) noexcept {
    place.item = item;
    place.turn.store(turn, std::memory_order_release);
}
[[gnu::always_inline]] inline void publish_raw(RawTurnLines& lines, std::uint64_t turn, std::uint64_t item) noexcept {
    store_place_raw(lines.polled, turn, item);
    RawTurnPlace(&set)[8] = lines.looked[turn & 1];
#pragma GCC unroll 8
    for (std::size_t left = 8; left != 0; --left)
        store_place_raw(set[left - 1], turn, item);
}
[[gnu::always_inline]] inline void own_ahead_raw(RawTurnLines const& lines, std::uint64_t turn) noexcept {
    RawTurnPlace const(&set)[8] = lines.looked[turn & 1];
#pragma GCC unroll 8
    for (std::size_t at = 0; at < 8; ++at)
        __asm__ __volatile__("prefetchw %a0" : : "p"(&set[at]));
}
// The item and whether the place holds the message, in two registers.
struct RawFound final {
    std::uint64_t item;
    std::uint64_t is_there;
};
[[gnu::always_inline]] inline RawFound load_place_raw(RawTurnPlace const& place, std::uint64_t turn) noexcept {
    if (place.turn.load(std::memory_order_acquire) != turn) return RawFound{0, 0};
    return RawFound{place.item, 1};
}

[[gnu::used]] void turn_publish_raw(RawTurnLines& lines, std::uint64_t turn, std::uint64_t item) noexcept {
    publish_raw(lines, turn, item);
}

[[gnu::used]] void turn_own_ahead_raw(RawTurnLines const& lines, std::uint64_t turn) noexcept {
    own_ahead_raw(lines, turn);
}

[[gnu::used]] RawFound turn_look_raw(RawTurnLines const& lines, std::uint64_t turn, std::uint32_t at) noexcept {
    return load_place_raw(lines.looked[turn & 1][at], turn);
}

[[gnu::used]] RawFound turn_poll_raw(RawTurnLines const& lines, std::uint64_t turn) noexcept {
    return load_place_raw(lines.polled, turn);
}

// One slot with the two marks of its gate, and a count behind such marks.  The mark of the
// owner is a release store, a barrier of the compiler, and the acquire load of the other mark.
struct RawRecalledBin final {
    std::atomic<RecalledWord*> slot{nullptr};
    std::atomic<std::uint32_t> inside{0};
    std::atomic<std::uint32_t> closed{0};
};
struct RawRecalledCount final {
    std::atomic<std::uint32_t> inside{0};
    std::atomic<std::uint32_t> closed{0};
    std::uint64_t held = 0;
};
// The marks of a gate that let the owner in are the open one and the one of a gate that the owner took back.
[[gnu::always_inline]] inline bool enter_raw(std::atomic<std::uint32_t>& inside,
                                             std::atomic<std::uint32_t> const& closed) noexcept {
    constexpr std::uint32_t kFirstClosed = 2;
    inside.store(1, std::memory_order_release);
    std::atomic_signal_fence(std::memory_order_seq_cst);
    return closed.load(std::memory_order_acquire) < kFirstClosed;
}

[[gnu::used]] RecalledWord* recall_slot_take_raw(RawRecalledBin& bin) noexcept {
    RecalledWord* held = nullptr;
    if (enter_raw(bin.inside, bin.closed)) [[likely]] {
        held = bin.slot.load(std::memory_order_acquire);
        if (held != nullptr) [[likely]]
            bin.slot.store(nullptr, std::memory_order_release);
    }
    bin.inside.store(0, std::memory_order_release);
    return held;
}

[[gnu::used]] RecalledWord* recall_slot_put_raw(RawRecalledBin& bin, RecalledWord& word) noexcept {
    RecalledWord* refused = &word;
    if (enter_raw(bin.inside, bin.closed)) [[likely]] {
        if (bin.slot.load(std::memory_order_acquire) == nullptr) [[likely]] {
            bin.slot.store(&word, std::memory_order_release);
            refused = nullptr;
        }
    }
    bin.inside.store(0, std::memory_order_release);
    return refused;
}

[[gnu::used]] bool recall_gate_own_raw(RawRecalledCount& count) noexcept {
    bool const is_open = enter_raw(count.inside, count.closed);
    if (is_open) [[likely]]
        ++count.held;
    count.inside.store(0, std::memory_order_release);
    return is_open;
}

// The send of the asker by hand: its count of the messages, the words that the next looks
// start from, the lines of the message, and the request for the lines of the next one.
struct RawAsker final {
    std::uint64_t sent = 0;
    std::uint64_t heard = 0;
    std::uint64_t last_words = 0;
};

[[gnu::used]] void dialog_send_raw(RawTurnLines& lines, RawAsker& own, std::uint64_t item) noexcept {
    contract_assert(own.sent == own.heard);
    std::uint64_t const turn = (own.sent + 1) & 3;
    own.sent = turn;
    own.last_words = item;
    publish_raw(lines, turn, item);
    own_ahead_raw(lines, (turn + 1) & 3);
}

// The receive of the asker by hand: the check that one question is under way, and the call of
// the looks at the lines of the answers.  The lines of the questions have 2176 bytes.
[[nodiscard]] RawFound look_for_message_raw(RawTurnLines const& lines, RawAsker& own, std::uint64_t known) noexcept;

[[gnu::used]] bool dialog_hear_raw(std::byte const& wire, RawAsker& own) noexcept {
    contract_assert(own.sent == ((own.heard + 1) & 3));
    return look_for_message_raw(*reinterpret_cast<RawTurnLines const*>(&wire + sizeof(RawTurnLines)), own, 0).is_there
        != 0;
}

[[gnu::noinline]] RawFound look_for_message_raw(RawTurnLines const& lines, RawAsker& own,
                                                std::uint64_t known) noexcept {
    own.last_words = known;
    return load_place_raw(lines.polled, own.heard);
}

// The lines of a stream by hand: the pair of cache lines of the one count, and 128 lines of eight
// items.  A place is the bytes from the first line, and the next line lies before it.  Both
// sides copy a line with copy_fixed, because these pairs compare the walk over the lines.  The
// pairs of MemoryRuns compare the copies.
struct RawWideItem final {
    std::uint64_t first;
    std::uint64_t second;
    std::uint64_t third;
};
struct RawWideLine final {
    RawWideItem items[8];
};
struct alignas(128) RawWideLines final {
    std::byte count[128];
    std::byte lines[128 * sizeof(RawWideLine)];
};

// The place of a line, and the line there, through the bytes of the lines.
struct RawLinePlace final {
    std::uint64_t bytes;
};
[[gnu::always_inline]] inline RawWideLine const& line_at_raw(RawWideLines const& lines, RawLinePlace place) noexcept {
    return *__builtin_launder(reinterpret_cast<RawWideLine const*>(lines.lines + place.bytes));
}
[[gnu::always_inline]] inline RawWideLine& line_at_raw(RawWideLines& lines, RawLinePlace place) noexcept {
    return *__builtin_launder(reinterpret_cast<RawWideLine*>(lines.lines + place.bytes));
}
[[gnu::always_inline]] inline RawLinePlace next_line_raw(RawLinePlace place) noexcept {
    if (place.bytes >= sizeof(RawWideLine)) [[likely]]
        return RawLinePlace{place.bytes - sizeof(RawWideLine)};
    return RawLinePlace{place.bytes + 127 * sizeof(RawWideLine)};
}

[[gnu::used]] std::uint64_t stream_lines_visit_raw(RawWideLines const& lines, RawLinePlace place,
                                                   std::size_t count) noexcept {
    std::uint64_t mark = 0;
    for (std::size_t left = count; left != 0; --left) {
        [&mark](std::span<RawWideItem const> items) noexcept {
            for (RawWideItem const& item : items)
                mark = (mark << 1) ^ item.second;
        }(line_at_raw(lines, place).items);
        place = next_line_raw(place);
    }
    return mark;
}

[[gnu::used]] void stream_lines_pop_raw(RawWideLines const& lines, RawLinePlace place, std::size_t count,
                                        RawWideLine& out) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        ::foundation::os::copy_fixed<192, ::foundation::os::RunRelation::apart>(out.items,
                                                                                line_at_raw(lines, place).items);
        place = next_line_raw(place);
    }
}

[[gnu::used]] void stream_lines_push_raw(RawWideLines& lines, RawLinePlace place, std::size_t count,
                                         RawWideLine const& items) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        ::foundation::os::copy_fixed<192, ::foundation::os::RunRelation::apart>(line_at_raw(lines, place).items,
                                                                                items.items);
        place = next_line_raw(place);
    }
}

// The same lines of one cache line each, with seven items and their count.
struct RawSevenItems final {
    std::uint64_t items[7];
};
struct RawCountedLine final {
    RawSevenItems seven;
    std::atomic<std::uint64_t> count;
};
struct alignas(128) RawCountedLines final {
    std::byte lines[128 * sizeof(RawCountedLine)];
};

[[gnu::always_inline]] inline RawCountedLine const& line_at_raw(RawCountedLines const& lines,
                                                                RawLinePlace place) noexcept {
    return *__builtin_launder(reinterpret_cast<RawCountedLine const*>(lines.lines + place.bytes));
}
[[gnu::always_inline]] inline RawCountedLine& line_at_raw(RawCountedLines& lines, RawLinePlace place) noexcept {
    return *__builtin_launder(reinterpret_cast<RawCountedLine*>(lines.lines + place.bytes));
}
[[gnu::always_inline]] inline RawLinePlace next_counted_line_raw(RawLinePlace place) noexcept {
    if (place.bytes >= sizeof(RawCountedLine)) [[likely]]
        return RawLinePlace{place.bytes - sizeof(RawCountedLine)};
    return RawLinePlace{place.bytes + 127 * sizeof(RawCountedLine)};
}

[[gnu::used]] std::uint64_t counted_lines_visit_raw(RawCountedLines const& lines, RawLinePlace place) noexcept {
    std::uint64_t mark = 0;
    while (line_at_raw(lines, place).count.load(std::memory_order_acquire) != 0) {
        [&mark](std::span<std::uint64_t const> items) noexcept {
            for (std::uint64_t const item : items)
                mark = (mark << 1) ^ item;
        }(line_at_raw(lines, place).seven.items);
        place = next_counted_line_raw(place);
    }
    return mark;
}

[[gnu::used]] void counted_lines_pop_raw(RawCountedLines const& lines, RawLinePlace place,
                                         RawSevenItems& out) noexcept {
    while (line_at_raw(lines, place).count.load(std::memory_order_acquire) != 0) {
        RawSevenItems const& seven = line_at_raw(lines, place).seven;
        ::foundation::os::copy_fixed<56, ::foundation::os::RunRelation::apart>(out.items, seven.items);
        place = next_counted_line_raw(place);
    }
}

[[gnu::used]] void counted_lines_push_raw(RawCountedLines& lines, RawLinePlace place, std::size_t count,
                                          RawSevenItems const& items) noexcept {
    for (std::size_t left = count; left != 0; --left) {
        RawSevenItems& seven = line_at_raw(lines, place).seven;
        ::foundation::os::copy_fixed<32, ::foundation::os::RunRelation::apart>(seven.items, items.items);
        ::foundation::os::copy_fixed<32, ::foundation::os::RunRelation::apart>(seven.items + 3, items.items + 3);
        line_at_raw(lines, place).count.store(left, std::memory_order_release);
        place = next_counted_line_raw(place);
    }
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace
