// The compile-time checks of foundation/core/Storage.h.

#include <foundation/core/Storage.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/alloc/Layout.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail {

namespace storage_checks {

struct Declared;

struct Record final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::uint64_t third = 0;
    std::uint16_t tail = 0;
};

// The facts name the layout of the element and of nothing else.
static_assert(OneObject<Record>::layout == ::foundation::alloc::Layout::of<Record>());
static_assert(ConstantCount<std::uint32_t, 5, 64>::layout == ::foundation::alloc::Layout::of_bytes<64, 64>());
static_assert(UntypedBytes<40, 8>::layout == ::foundation::alloc::Layout::of_bytes<40, 8>());

// The two layouts of a count of the run time are one layout: the take reads the
// count that its type proves, and the give reads the raw word of it.
using Bounded = BoundedCount<std::uint16_t, 32>;
inline constexpr auto kSeven = Bounded::count::constant<7>();
static_assert(Bounded::layout_of(kSeven).bytes() == Bounded::bytes_of(kSeven.elements()));
static_assert(Bounded::bytes_of(kSeven.elements()).raw() == 32);

// Each form is a constant layout or a count of the run time, and not both.
static_assert(ConstantStorage<OneObject<Record>> && !BoundedStorage<OneObject<Record>>);
static_assert(ConstantStorage<ConstantCount<int, 3>> && ConstantStorage<UntypedBytes<8, 8>>);
static_assert(BoundedStorage<Bounded> && !ConstantStorage<Bounded>);

// Alloc is a place, and its class states it too, so its short cut in the gate
// gives the answer that the statement gives.
static_assert(StoragePlace<Alloc> && states_place_<Alloc>());
static_assert(!StoragePlace<int> && !StoragePlace<Record> && !StoragePlace<Alloc const>);
static_assert(!ConstantStorage<OneObject<Record, int>> && !BoundedStorage<BoundedCount<int, 8, int>>);

// The handle of a place with a state: one word, with a seal and a trivial copy.
class WordHandle final {
public:
    explicit WordHandle(std::uint64_t word) noexcept : word_{word} {}

private:
    std::uint64_t word_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Two classes of the base with the statement and a brand.  The first one names its
// handle, so it is a place, and its right is one word.  The second one forgets the
// handle, so it is no place.  Neither one opens a mint that asks for the
// allocation capability.
class[[= allocation_place{}]] PlaceWithState {
public:
    using brand_type = ::foundation::brand::DefaultBrand;
    PlaceWithState(PlaceWithState const&) noexcept {}
    [[nodiscard]] WordHandle storage_handle() const noexcept { return WordHandle{1}; }
};
class[[= allocation_place{}]] PlaceWithNoHandle {
public:
    using brand_type = ::foundation::brand::DefaultBrand;
    PlaceWithNoHandle(PlaceWithNoHandle const&) noexcept {}
};
static_assert(StoragePlace<PlaceWithState> && !StoragePlace<PlaceWithNoHandle>);
static_assert(!AllocationCapability<PlaceWithState>);
static_assert(sizeof(PlaceRight<PlaceWithState>) == sizeof(std::uint64_t));
static_assert(!SameStorage<OneObject<Record, PlaceWithState>, OneObject<Record>>);

// A class that an owner writes itself is no facts, although it has each member.
// This one gives back 72 bytes, the class 5, for the 128 bytes, the class 8, that
// it took.
struct ForgetsTheRoundUp final {
    using element = std::uint64_t;
    using place = Alloc;
    using count = ::foundation::alloc::SlotCount<std::uint64_t, 64>;
    static constexpr ::foundation::alloc::Layout layout_of(count slots) noexcept {
        return ::foundation::alloc::Layout::of_slots(slots);
    }
    static constexpr ByteCount bytes_of(ElementCount elements) noexcept { return ByteCount{elements.raw() * 8}; }
    static constexpr bool holds_secret = false;
};
static_assert(!BoundedStorage<ForgetsTheRoundUp> && !ConstantStorage<ForgetsTheRoundUp>);
static_assert(::foundation::alloc::class_of_rounded_bytes(ForgetsTheRoundUp::bytes_of(ElementCount{9}))
              != ::foundation::alloc::class_for(ForgetsTheRoundUp::layout_of(ForgetsTheRoundUp::count::constant<9>())));

// The right of a place comes from the token alone, and no holder copies, moves or
// assigns one, so nothing keeps it past its call.  std::bit_cast builds none, and
// it opens no mint.
using Right = PlaceRight<Alloc>;
static_assert(std::is_empty_v<Right> && std::is_convertible_v<Alloc const&, Right>);
static_assert(!std::is_default_constructible_v<Right> && !std::is_copy_assignable_v<Right>);
static_assert(!std::is_copy_constructible_v<Right> && !std::is_move_constructible_v<Right>);
static_assert(!std::is_trivially_copyable_v<Right> && !AllocationCapability<Right>);
static_assert(std::is_trivially_destructible_v<Right>);

// The place is an empty type, so no facts and no owner holds a byte for it.
static_assert(std::is_empty_v<OneObject<Record>::place> && std::is_empty_v<OneObject<Record>>);
static_assert(std::is_empty_v<Bounded> && std::is_empty_v<UntypedBytes<8, 8>>);

// The facts of an object of a declared type have a name.  The size of the type
// comes in only where a door reads the layout.
static_assert(std::same_as<OneObject<Declared>::element, Declared>);

// A block passes between a Box and a Hole, so the facts of an object and of its
// bytes name one layout, and thus one size class.  Bytes of another size or
// another alignment do not.
static_assert(SameStorage<OneObject<Record>, UntypedBytes<sizeof(Record), alignof(Record)>>);
static_assert(!SameStorage<OneObject<Record>, UntypedBytes<sizeof(Record) + 8, alignof(Record)>>);
static_assert(!SameStorage<OneObject<Record>, UntypedBytes<sizeof(Record), 2 * alignof(Record)>>);

// Only a constant layout with a size class can have the pop and the push in its
// unit, and only in a unit with the inline door.
static_assert(inline_class_<UntypedBytes<64, 8>>.is_some() == kIsHeapDoorInline);
static_assert(inline_class_<UntypedBytes<::foundation::alloc::kLargestSlotBytes, 64>>.is_some() == kIsHeapDoorInline);
static_assert(inline_class_<UntypedBytes<::foundation::alloc::kLargestSlotBytes + 1, 1>>.is_none());

// A take asks for the allocation token.  A give asks for the first element, and a
// count where the facts have one.  Bytes with no object hold no secret.
template <class Facts, class... Arguments>
concept Takes = requires(Arguments const&... arguments) {
    { ::foundation::core::detail::take_storage_<Facts>(arguments...) } noexcept -> std::same_as<void*>;
};
template <class Facts, class... Arguments>
concept Gives = requires(Arguments... arguments) {
    { ::foundation::core::detail::give_storage_<Facts>(arguments...) } noexcept -> std::same_as<void>;
};
static_assert(Takes<OneObject<Record>, Alloc> && !Takes<OneObject<Record>> && !Takes<OneObject<Record>, int>);
static_assert(Takes<Bounded, Alloc, Bounded::count>);
static_assert(!Takes<Bounded, Alloc> && !Takes<Bounded, Alloc, std::size_t> && !Takes<Bounded, Bounded::count>);
static_assert(Gives<OneObject<Record>, Record*> && !Gives<OneObject<Record>, void*>);
static_assert(!Gives<OneObject<Record>, Record*, ElementCount>);
static_assert(Gives<Bounded, std::uint16_t*, ElementCount> && !Gives<Bounded, std::uint16_t*>);
static_assert(!UntypedBytes<64, 8>::holds_secret);

}  // namespace storage_checks

}  // namespace foundation::core::detail
