// The compile-time checks of foundation/alloc/Envelope.h.

#include <foundation/alloc/Envelope.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Domain.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// An envelope is 8 cache lines: a header of 24 bytes and 61 words.  The
// header holds the link of the inbox, the key, the count, the origin, and
// the links of the envelope table (the envelope table).
static_assert(sizeof(Envelope) == 512 && alignof(Envelope) == 64);
static_assert(offsetof(Envelope, link) == 0 && offsetof(Envelope, key) == 8 && offsetof(Envelope, count) == 12
              && offsetof(Envelope, origin) == 14);
static_assert(offsetof(Envelope, self) == 16 && offsetof(Envelope, next_listed) == 20);
// An open slot and a spare list name an envelope by a link of 32 bits, and
// zero is none, so a heap of zero bytes names no envelope.
static_assert(sizeof(EnvelopeLink) == 4 && sizeof(SpareHead) == 8);
static_assert(EnvelopeLink{}.is_none() && OutboxSlot{}.envelope.is_none() && Envelope{}.self.is_none());
static_assert(::foundation::reflect::NamedBytes<Envelope> && ::foundation::reflect::NamedBytes<OutboxSlot>);

// A fresh envelope of the envelope table starts in zero bytes, and so does
// the outbox of a new heap: zero pages hold each value-initialized record.
static_assert(::foundation::reflect::ZeroImage<Envelope> && ::foundation::reflect::ZeroImage<OutboxSlot>);
static_assert(sizeof(EnvelopeWords) == sizeof(std::uint16_t) && std::is_trivially_copyable_v<EnvelopeWords>);
static_assert(offsetof(Envelope, blocks) == kEnvelopeHeaderBytes);
static_assert(kEnvelopeHeaderBytes + kEnvelopeBlocks.raw() * sizeof(AddressWord) == sizeof(Envelope));

// The words of an envelope of each class name at most kEnvelopeSlotBytes of
// slots, or one slot, and one more word would pass that count or the words of an
// envelope.  Each class to 1 KiB fills an envelope, and each class above 32 KiB
// posts each block at once.
static_assert([] consteval {
    for (std::uint8_t value = 1; value <= kSizeClassCount; ++value) {
        SizeClass const size_class = SizeClass::check(value).expect("a check names a class of 1 to 64");
        std::size_t const slot = slot_bytes(size_class).raw();
        std::size_t const words = envelope_words_of(size_class).raw();
        std::size_t const fitting = kEnvelopeSlotBytes / slot;
        if (words == 0 || words > kEnvelopeBlocks.raw()) return false;
        if (words != 1 && words > fitting) return false;
        if (words != kEnvelopeBlocks.raw() && words < fitting) return false;
        if ((slot <= 1024) != (words == kEnvelopeBlocks.raw())) return false;
        if ((slot > 32768) != (words == 1)) return false;
    }
    return true;
}());

// An envelope lives at its place in one queue or one outbox.
static_assert(!std::is_copy_constructible_v<Envelope> && !std::is_copy_assignable_v<Envelope>);
static_assert(std::is_trivially_destructible_v<Envelope>);

// A slot of the outbox is 32 bytes, so two slots fill one cache line, and
// the slot of a key is a mask of the power of two of kOutboxSlots.
static_assert(sizeof(OutboxSlot) == 32);
static_assert(kOutboxSlots.value() == 64 && kOutboxSlots.low_mask() == 63);

// The slots that the 20 waiting classes of some neighbour owners use (the outbox
// slot).  The keys of two neighbours have a slot each, for each first owner, and
// the 80 keys of four neighbours use 61 of the 64 slots.
namespace outbox_slot_check {
[[nodiscard]] consteval int count_slots(std::uint32_t first_owner, std::uint32_t owners) {
    std::uint64_t used = 0;
    for (std::uint32_t owner = first_owner; owner < first_owner + owners; ++owner) {
        ChunkOwner const entry =
            owner_entry_of(HeapId{core::narrow<std::uint16_t>(owner).expect("a check names an owner below 128")});
        for (std::uint8_t value = 1; value <= 20; ++value) {
            SizeClass const size_class = SizeClass::check(value).expect("a check names a class of 1 to 64");
            used |= std::uint64_t{1} << outbox_slot_of(entry, size_class);
        }
    }
    return core::popcount(used);
}
[[nodiscard]] consteval bool gives_each_first_owner(std::uint32_t owners, int slots) {
    for (std::uint32_t owner = 1; owner <= 64; ++owner)
        if (count_slots(owner, owners) != slots) return false;
    return true;
}
}  // namespace outbox_slot_check
static_assert(outbox_slot_check::gives_each_first_owner(2, 40));
static_assert(outbox_slot_check::gives_each_first_owner(4, 61));

// A budget gives the envelopes that it names and no more, and the budget of all
// does not end after many envelopes.
static_assert([] consteval {
    EnvelopeBudget some{DrainedEnvelopes{std::uint32_t{3}}};
    bool const gives_three = some.try_spend() && some.try_spend() && some.try_spend();
    EnvelopeBudget none{DrainedEnvelopes{std::uint32_t{0}}};
    EnvelopeBudget all = EnvelopeBudget::all();
    for (std::uint32_t taken = 0; taken < 1000; ++taken)
        if (!all.try_spend()) return false;
    return gives_three && !some.try_spend() && !none.try_spend();
}());

// The key holds the owner entry and the class, and no key of a heap is none.
static_assert(owner_of_key(envelope_key_of(ChunkOwner{std::uint16_t{0x1234}}, SizeClass::constant<7>()))
              == ChunkOwner{std::uint16_t{0x1234}});
static_assert(class_of_key(envelope_key_of(ChunkOwner{std::uint16_t{0x1234}}, SizeClass::constant<7>()))
              == core::Option<SizeClass>::some(SizeClass::constant<7>()));
static_assert(!envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<1>()).is_none());
static_assert(EnvelopeKey{}.is_none() && EnvelopeKey{} == Envelope{}.key && OutboxSlot{}.key.is_none());
// The key none names no class.
static_assert(class_of_key(EnvelopeKey{}).is_none() && !is_host_key(EnvelopeKey{}));
// The key of the last heap entry and the last class leaves the kind bit 31
// of the device design clear.
static_assert(!envelope_key_of(ChunkOwner{std::uint16_t{0xFFFE}}, SizeClass::constant<64>()).is_device_kind());

// A key comes only from envelope_key_of: no number and no word converts to a
// key, and the seal of the key refuses a copy of bytes.  The key is the word
// of its four fields.
static_assert(!std::is_constructible_v<EnvelopeKey, std::uint32_t>);
static_assert(!std::is_constructible_v<EnvelopeKey, EnvelopeKeyWord>);
static_assert(sizeof(EnvelopeKey) == sizeof(std::uint32_t) && !std::is_trivially_copyable_v<EnvelopeKey>);

// Each byte of 0 to 255 with the owner entry of a span: a byte that decodes
// to a class gives a key that keeps the owner and the class, is not none, and
// is a host key.  The byte 0 and the bytes 65 to 255 decode to no class, so
// no key holds them.
inline constexpr auto keeps_each_class_of_a_span = [](std::uint8_t raw) noexcept {
    for (SizeClass const size_class : SizeClass::check(raw)) {
        EnvelopeKey const key = envelope_key_of(ChunkOwner::span, size_class);
        return owner_of_key(key) == ChunkOwner::span && class_of_key(key) == core::Option<SizeClass>::some(size_class)
            && !key.is_none() && !key.is_device_kind() && is_host_key(key);
    }
    return raw == 0 || raw > kSizeClassCount;
};
constexpr auto each_class_of_a_span = core::for_each_value<std::uint8_t, keeps_each_class_of_a_span>();
static_assert(each_class_of_a_span.holds(), each_class_of_a_span.report());

// The pairs (1, 22) and (2, 1) share a slot of the outbox, and their keys
// differ, so a post compares the key of the slot and not only the slot.
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<22>())
              == outbox_slot_of(ChunkOwner{std::uint16_t{2}}, SizeClass::constant<1>()));
static_assert(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<22>())
              != envelope_key_of(ChunkOwner{std::uint16_t{2}}, SizeClass::constant<1>()));

// A drain reads the words of a key of the host kind and of a class of the
// heap only: each key of a class passes.  No door sets the kind bit.
static_assert(is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<1>())));
static_assert(is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{0xFFFE}}, SizeClass::constant<64>())));

// The slot of (owner, class) is (owner * 21 + class) & 63, so the next owner of a
// class takes a slot 21 places on.
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<1>()) == 22);
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{3}}, SizeClass::constant<1>()) == 0);
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{2}}, SizeClass::constant<1>())
              != outbox_slot_of(ChunkOwner{std::uint16_t{1}}, SizeClass::constant<1>()));

}  // namespace foundation::alloc
