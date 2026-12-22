// The place of the library and the report of a proof (prove_case.h).

#include "prove_case.h"

#include <fixy/Core.h>
#include <foundation/os/GuardedRegion.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

namespace {

// The bytes of the thread block below and above its address that a kernel can
// reach: the thread-local variables of the library, and the canary.
constexpr std::uint64_t kThreadBytesBelow = 64 << 10;
constexpr std::uint64_t kThreadBytesAbove = 4 << 10;
// The offset of the canary of the stack in the thread block.
constexpr std::uint64_t kCanaryOffset = 0x28;

// A distance of two addresses divided by a power of two, with its sign.
[[nodiscard]] std::uint64_t divide_distance(std::uint64_t distance, unsigned shift) noexcept {
    return ::fixy::wrapping_narrow<std::uint64_t>(::fixy::wrapping_narrow<std::int64_t>(distance) >> shift);
}

[[nodiscard]] ::foundation::os::FencedRegion map_stack(std::size_t bytes) noexcept {
    return ::foundation::os::map_fenced_region(::fixy::ByteCount{bytes})
        .expect("the kernel maps the stack of the model");
}

}  // namespace

OrderProver::OrderProver(::fixy::CText table_path, CodeEntry entry, std::uint64_t entry_address,
                         X86Level level) noexcept
    : code_{X86Code::read(table_path)},
      stack_{map_stack(kStackBytes)},
      stack_address_{static_cast<std::uint64_t>(stack_.address())},
      base_{entry_address - code_.offset_of(entry)},
      level_{level} {
    auto const keep = [this](std::uint64_t begin, std::uint64_t end) noexcept {
        terms_.keep_addresses(TermTable::KeptFor::EachCase, begin, end);
    };
    for (CodeSegment const& segment : code_.segments()) {
        std::uint64_t const begin = base_ + segment.begin;
        std::uint64_t const end = base_ + segment.end;
        // The zero data of the library holds 16 MB of blocks for the threads,
        // more words than the patterns of a NaN.  A library at an address that
        // takes all of these patterns ends the first draw of a NaN.  So
        // prove_order.py starts this program with no random addresses.
        keep(begin, end);
        if (segment.access == SegmentAccess::Code) {
            recorder_.add_code(begin, end);
        } else {
            recorder_.add_library_data(begin, end, segment.access == SegmentAccess::Writable);
        }
    }
    std::uint64_t const thread = thread_block_address();
    recorder_.add_library_data(thread - kThreadBytesBelow, thread + kThreadBytesAbove, true);
    keep(thread - kThreadBytesBelow, thread + kThreadBytesAbove);
    keep(stack_address_, stack_address_ + kStackBytes);
    for (std::uint64_t const word : ::fixy::FixedArray<std::uint64_t, 2>{0, 4}) {
        std::uint32_t const canary = load_word(thread + kCanaryOffset + word);
        keep(canary, std::uint64_t{canary} + 1);
    }
}

// A kernel computes the addresses of its buffers, the distance between two of
// them, and that distance in elements.
void OrderProver::keep_buffer_addresses(::fixy::View<std::uint64_t const> begins,
                                        ::fixy::View<std::uint64_t const> ends) noexcept {
    terms_.drop_case_addresses();
    auto const keep = [this](std::uint64_t begin, std::uint64_t end) noexcept {
        terms_.keep_addresses(TermTable::KeptFor::OneCase, begin - kAddressSlack, end + kAddressSlack);
    };
    for (std::size_t place = 0; place < begins.size(); ++place) {
        std::uint64_t const begin = *begins.get(place).expect("each buffer has a begin");
        std::uint64_t const end = *ends.get(place).expect("each buffer has an end");
        keep(begin, end);
        for (std::size_t other = 0; other < begins.size(); ++other) {
            if (other == place) continue;
            std::uint64_t const low = begin - *ends.get(other).expect("each buffer has an end");
            std::uint64_t const high = end - *begins.get(other).expect("each buffer has a begin");
            for (unsigned shift = 0; shift <= 3; ++shift) {
                if (shift == 1) continue;
                keep(divide_distance(low, shift), divide_distance(high, shift));
            }
        }
    }
}

void OrderProver::report(CaseProof const& proof, Width width) noexcept {
    constexpr std::uint32_t depth = 5;
    std::uint32_t const run = 2 * proof.oracle + (proof.side == RunSide::Second ? 1 : 0);
    if (proof.verdict == CaseVerdict::Refused) {
        ::fixy::report(::fixy::Sink::Err, "refused in run {} at +0x{}: ", run, ::fixy::Hex<16>{proof.offset});
        if (code_.has_instruction(proof.offset)) {
            Instruction const instruction = code_.instruction_at(proof.offset);
            ::fixy::report(::fixy::Sink::Err, "{}: ", instruction.text.view());
        }
        ::fixy::report(::fixy::Sink::Err, "{} (0x{})\n", recorder_.reason(), ::fixy::Hex<16>{recorder_.detail()});
        return;
    }
    ::fixy::report(::fixy::Sink::Err, "wrong order in run {}: output {} is ", run, proof.element);
    terms_.operand(proof.found, width)
        .match([this](TermId term) noexcept { terms_.report_term(term, depth); },
               [](OperandFault) noexcept { ::fixy::report(::fixy::Sink::Err, "a changed number"); });
    ::fixy::report(::fixy::Sink::Err, ", and the header states ");
    terms_.report_term(proof.stated, depth);
    ::fixy::report(::fixy::Sink::Err, "\n");
}

}  // namespace crucible::test::order
