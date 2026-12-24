// The compile-time checks of fixy/concurrent/WireRing.h.

#include <fixy/concurrent/WireRing.h>

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::wire_ring_checks {

struct CheckOwner final {};
template <std::size_t Bytes>
struct Item final {
    ::foundation::core::FixedArray<std::uint8_t, Bytes> bytes{};
};
struct Signal final {};

// The ring of a wire that carries a stream.
template <class T, std::size_t Capacity>
using RingOfStream = WireRing<T, Capacity, CheckOwner, WireTraffic::stream>;
template <class T, std::size_t Capacity = 256>
inline constexpr bool is_stream = std::is_same_v<RingOfStream<T, Capacity>, StreamRing<T, Capacity, CheckOwner>>;
template <class T, std::size_t Capacity = 256>
inline constexpr bool is_spsc = std::is_same_v<RingOfStream<T, Capacity>, SpscRing<T, Capacity, CheckOwner>>;

// A wire whose tag states nothing keeps the ring with two published indexes, for each item.
template <class T>
inline constexpr bool keeps_the_spsc_ring =
    std::is_same_v<WireRing<T, 1024, CheckOwner>, SpscRing<T, 1024, CheckOwner>>
    && std::is_same_v<WireRing<T, 1024, CheckOwner, WireTraffic::unstated>, SpscRing<T, 1024, CheckOwner>>;
static_assert(keeps_the_spsc_ring<std::uint64_t> && keeps_the_spsc_ring<Item<16>> && keeps_the_spsc_ring<Item<24>>);

// The traffic comes from the annotation of the tag, and from no other annotation.
struct PlainTag final {};
struct[[= item_stream{}]] StreamTag final {};
struct[[= Signal{}]] OtherTag final {};
using AliasOfStreamTag = StreamTag;
static_assert(traffic_of<PlainTag> == WireTraffic::unstated && traffic_of<OtherTag> == WireTraffic::unstated);
static_assert(traffic_of<StreamTag> == WireTraffic::stream && traffic_of<AliasOfStreamTag> == WireTraffic::stream);

// The sizes with a measure.
static_assert(is_stream<Item<8>> && is_stream<Item<16>> && is_stream<Item<24>> && is_spsc<Item<32>>);
static_assert(is_stream<std::uint64_t> && is_stream<double>);

// The sizes with no measure, and a signal, keep the ring with two published indexes.
static_assert(is_spsc<std::uint8_t> && is_spsc<std::uint32_t> && is_spsc<Item<12>> && is_spsc<Item<20>>);
static_assert(is_spsc<Item<64>> && is_spsc<Item<256>> && is_spsc<Signal>);

// A value with the tag of a sum keeps that ring too, at a size with a measure.
struct HoldsOption final {
    std::uint64_t word = 0;
    ::foundation::core::Option<std::uint64_t> choice{};
};
static_assert(sizeof(::foundation::core::Option<std::uint64_t>) == 16 && sizeof(HoldsOption) == 24);
static_assert(is_spsc<::foundation::core::Option<std::uint64_t>> && is_spsc<HoldsOption>);

// The least capacity of a size: 64 cells for 8 and 24 bytes, and 256 cells for 16 bytes, whose
// visits lose to the SpscRing in a smaller ring.
static_assert(is_stream<Item<8>, 64> && is_stream<Item<24>, 64> && is_stream<Item<16>, 256>);
static_assert(is_stream<Item<8>, 1024> && is_stream<Item<16>, 512> && is_stream<Item<24>, 128>);
static_assert(is_spsc<Item<8>, 1> && is_spsc<Item<8>, 32> && is_spsc<Item<16>, 128> && is_spsc<Item<24>, 2>);

// The most cells of a size: 1024 cells for 8 bytes, whose batches lose to the SpscRing in a
// larger ring, and no limit for 16 and 24 bytes.
static_assert(is_spsc<Item<8>, 2048> && is_spsc<Item<8>, 4096> && is_spsc<std::uint64_t, 16384>);
static_assert(is_stream<Item<16>, 4096> && is_stream<Item<24>, 4096>);

// The most items that wait at one time: the capacity, or the capacity and one line.
static_assert(RingOfStream<Item<32>, 256>::most_items == 256);
static_assert(RingOfStream<Item<8>, 256>::most_items == 256 + 7);
static_assert(RingOfStream<Item<16>, 256>::most_items == 256 + 4);
static_assert(RingOfStream<Item<24>, 256>::most_items == 256 + 8);

// The same proofs and the same count of items, whatever the layout.
template <class T>
inline constexpr bool has_the_proofs_of_a_wire =
    std::is_same_v<typename RingOfStream<T, 256>::producer_proof, SoleWriterProof<CheckOwner, SpscProducerRole>>
    && std::is_same_v<typename RingOfStream<T, 256>::consumer_proof, SoleWriterProof<CheckOwner, SpscConsumerRole>>
    && RingOfStream<T, 256>::channel_capacity == 256;
static_assert(has_the_proofs_of_a_wire<Item<16>> && has_the_proofs_of_a_wire<Item<32>>);

}  // namespace fixy::concurrent::detail::wire_ring_checks
