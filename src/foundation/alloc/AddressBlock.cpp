// The cold steps of the blocks that go back by their address alone (the blocks of an address of
// foundation/alloc/AmbientBlock.h).

#include <foundation/alloc/AmbientBlock.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc::detail {

namespace {

// The two words at the first byte of a span.  The block starts kSpanFrontBytes after them.  The mark holds the address of
// the span, so no other memory has it by chance, and the release takes it away.
struct SpanFront final {
    std::uint64_t bytes = 0;
    std::uint64_t mark = 0;
};
[[nodiscard]] constexpr std::uint64_t mark_of_span(std::uint64_t span) noexcept {
    constexpr std::uint64_t kSalt = 0x6B9F3D1C57A2E84DU;
    return span ^ kSalt;
}
void write_front(std::uint64_t span, SpanFront front) noexcept { *__builtin_bit_cast(SpanFront*, span) = front; }
// The two words of a span of the source, before the mark tells if the span is live.  AddressSanitizer poisons a free
// span, and its report would end the process in place of the refusal of this file.  So it checks no read here.
[[nodiscard, gnu::no_sanitize_address]] SpanFront read_front(std::uint64_t span) noexcept {
    return *__builtin_bit_cast(SpanFront const*, span);
}
// The front of the span whose block starts at the address, or none when no such block starts there.  A span starts at a
// whole count of 2 MiB, and the unit table names each span of the source.  So this reads no memory of another owner, who
// can write it at that time.  The mark refuses a block that went back, because a free span keeps its record.
[[nodiscard]] core::Option<SpanFront> front_of_block(std::uint64_t address) noexcept {
    if (address % core::kHugePageBytes.raw() != kSpanFrontBytes || !alloc_root_.is_ready()) return core::none;
    std::uint64_t const span = address - kSpanFrontBytes;
    if (process_span_source_().record_at(AddressWord{span}).is_none()) return core::none;
    SpanFront const front = read_front(span);
    if (front.mark != mark_of_span(span)) return core::none;
    return core::Option<SpanFront>::some(front);
}

// The place of an address in the host window, or none for an address outside of it.
[[nodiscard]] core::Option<core::ByteCount> offset_in_window(AddressWord word) noexcept {
    if (!alloc_root_.is_ready()) return core::none;
    WindowRecord const window = alloc_root_.window(kHostWindow);
    core::ByteCount const offset{static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(window.base())};
    if (offset >= window.length()) return core::none;
    return core::Option<core::ByteCount>::some(offset);
}

[[noreturn]] CRUCIBLE_COLD void refuse_address(AddressWord first) noexcept {
    core::fatal("foundation: a release by the address {} names no block of the allocator.  The address is wrong, or "
                "the block went back before",
                static_cast<std::uint64_t>(first));
}

// The class of a slot of the host window.  An address of no live block ends the process.
[[nodiscard]] SizeClass class_of_slot(AddressWord word, core::ByteCount offset) noexcept {
    if (heap_of(alloc_root_.window(kHostWindow).chunk_map().owner_of(word)).is_none()) refuse_address(word);
    return ChunkVoucher::class_of_live_block(window_slab_view_(), offset)
        .match([](SizeClass found) noexcept { return found; }, [word] noexcept -> SizeClass { refuse_address(word); });
}

// A block of more than 2 MiB, or the address 0 for a refusal.
[[nodiscard]] AddressWord take_span_of_address(core::ByteCount bytes) noexcept {
    if (bytes.raw() > kMaxBlockBytes - kSpanFrontBytes) return AddressWord{0};
    core::ByteCount const with_front{bytes.raw() + kSpanFrontBytes};
    auto const span = static_cast<std::uint64_t>(try_take_block_span_(with_front));
    if (span == 0) return AddressWord{0};
    write_front(span, SpanFront{.bytes = with_front.raw(), .mark = mark_of_span(span)});
    return AddressWord{span + kSpanFrontBytes};
}

}  // namespace

AddressWord take_of_address_cold_(core::ByteCount bytes) noexcept {
    core::Option<SizeClass> const size_class = class_of_rounded_bytes(bytes);
    if (size_class.is_none()) return take_span_of_address(bytes);
    // The door asks no bin for a class past kLargestDoorSlotBytes, and such a slot can lie in one.
    SizeClass const found = core::Option<SizeClass>{size_class}.expect("the test above found a class");
    HeapFront& front = current_front();
    if (ConstantBlockDoor::holds_block(front, found)) return ConstantBlockDoor::pop(front, found);
    if (is_window_at_reserve_()) return AddressWord{0};
    return AmbientBlockDoor::take(bytes);
}

AddressWord take_large_of_address_(core::ByteCount bytes) noexcept {
    AddressWord const block = AmbientBlockDoor::try_take_large(bytes);
    if (block == AddressWord{0}) [[unlikely]] {
        return take_of_address_cold_(bytes);
    }
    return block;
}

bool holds_address_(AddressWord first) noexcept {
    AddressWord const word = strip_tag(first);
    return process_large_blocks.holds(word) || offset_in_window(word).is_some()
        || front_of_block(static_cast<std::uint64_t>(word)).is_some();
}

void release_address_cold_(AddressWord first) noexcept {
    AddressWord const word = strip_tag(first);
    if (GranuleRun const run = process_large_blocks.run_of_address(word); !run.is_empty()) {
        AmbientBlockDoor::give_large(current_front(), run);
        return;
    }
    offset_in_window(word).match(
        [word](core::ByteCount offset) noexcept {
            AmbientBlockDoor::release(word, slot_bytes(class_of_slot(word, offset)));
        },
        [word]() noexcept {
            auto const address = static_cast<std::uint64_t>(word);
            front_of_block(address).match(
                [address](SpanFront front) noexcept {
                    std::uint64_t const span = address - kSpanFrontBytes;
                    write_front(span, SpanFront{});
                    give_block_span_(AddressWord{span}, core::ByteCount{front.bytes});
                },
                [word]() noexcept { refuse_address(word); });
        });
}

}  // namespace foundation::alloc::detail
