// The compile-time checks of foundation/alloc/Envelope.h.

#include <foundation/alloc/Envelope.h>

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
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
static_assert(offsetof(Envelope, self) == 16 && offsetof(Envelope, next_spare) == 20);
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

// An envelope lives at its place in one queue or one outbox.
static_assert(!std::is_copy_constructible_v<Envelope> && !std::is_copy_assignable_v<Envelope>);
static_assert(std::is_trivially_destructible_v<Envelope>);

// A slot of the outbox is 32 bytes, so two slots fill one cache line, and
// the slot of a key is a mask of the power of two of kOutboxSlots.
static_assert(sizeof(OutboxSlot) == 32);
static_assert(kOutboxSlots.value() == 64 && kOutboxSlots.low_mask() == 63);

// The key holds the owner entry and the class, and no key of a heap is none.
static_assert(owner_of_key(envelope_key_of(ChunkOwner{std::uint16_t{0x1234}}, SizeClass{7}))
              == ChunkOwner{std::uint16_t{0x1234}});
static_assert(class_of_key(envelope_key_of(ChunkOwner{std::uint16_t{0x1234}}, SizeClass{7})) == SizeClass{7});
static_assert(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass{0}) != EnvelopeKey::none);
// The key of the last heap entry and the last class is below the kind bit 31
// of the device design.
static_assert(envelope_key_of(ChunkOwner{std::uint16_t{0xFFFE}}, SizeClass{64}) < EnvelopeKey{std::uint32_t{1} << 31});

// A drain reads the words of a key of the host kind and of a class of the
// heap only: the classes 1 to 64 pass, and the class 0, the classes 65 to 255
// and the kind bit fail.
static_assert(is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass{1})));
static_assert(is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{0xFFFE}}, SizeClass{64})));
static_assert(!is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass{0})));
static_assert(!is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass{65})));
static_assert(!is_host_key(envelope_key_of(ChunkOwner{std::uint16_t{1}}, SizeClass{255})));
// The key of the entry 1 and the class 1, with the kind bit.
static_assert(!is_host_key(EnvelopeKey{kEnvelopeKindBit | (std::uint32_t{1} << 8) | std::uint32_t{1}}));

// The slot of (owner, class) is (owner + class) & 63, so the next owner of a
// class takes the next slot.
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{1}}, SizeClass{1}) == 2);
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{63}}, SizeClass{1}) == 0);
static_assert(outbox_slot_of(ChunkOwner{std::uint16_t{2}}, SizeClass{1})
              != outbox_slot_of(ChunkOwner{std::uint16_t{1}}, SizeClass{1}));

}  // namespace foundation::alloc
