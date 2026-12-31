// The compile-time checks of foundation/core/Storage.h.

#include <foundation/core/Storage.h>

#include "../../../../foundation/owner_states.h"

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Owner.h>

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

// Some runs of one count: each run starts at its alignment after the run before it, and
// the bytes round up to the alignment of the block.  Three rows of a byte, a word of 32
// bits and a word of 16 bits have the bytes 0 to 2, 4 to 15 and 16 to 21.
using Runs = SharedRuns<Alloc, 1, std::uint8_t, std::uint32_t, std::uint16_t>;
inline constexpr auto kThreeRows = Runs::count::constant<3>();
static_assert(Runs::alignment == 4 && std::same_as<Runs::element, std::uint8_t>);
static_assert(std::same_as<Runs::run<1>, std::uint32_t> && std::same_as<Runs::run<2>, std::uint16_t>);
static_assert(Runs::offset_of<0>(kThreeRows.elements()) == 0 && Runs::offset_of<1>(kThreeRows.elements()) == 4);
static_assert(Runs::offset_of<2>(kThreeRows.elements()) == 16 && Runs::offset_of<3>(kThreeRows.elements()) == 22);
static_assert(Runs::bytes_of(kThreeRows.elements()).raw() == 24);
static_assert(Runs::layout_of(kThreeRows) == ::foundation::alloc::Layout::of_bytes<24, 4>());

// A wider alignment of the block moves no run, and it rounds the bytes up.
static_assert(SharedRuns<Alloc, 64, std::uint8_t, std::uint32_t>::alignment == 64);
static_assert(SharedRuns<Alloc, 64, std::uint8_t, std::uint32_t>::offset_of<1>(ElementCount{3}) == 4);
static_assert(SharedRuns<Alloc, 64, std::uint8_t, std::uint32_t>::bytes_of(ElementCount{3}).raw() == 64);

// The largest count of rows has a layout, so the take of a count finds no refusal.  A
// count past it is no count of these rows.
using OneRow = RunsRow<std::uint8_t, std::uint32_t, std::uint16_t>;
inline constexpr std::size_t kMostRows = ::foundation::alloc::kMostLayoutObjects<OneRow, Runs::alignment>;
static_assert(Runs::layout_of(Runs::count::constant<kMostRows>()).bytes().raw() <= ::foundation::alloc::kMaxBlockBytes);
static_assert(Runs::count::check(kMostRows + 1).is_none());

// Each run counts for the secret of the block.
static_assert(!Runs::holds_secret);

// Each form is a constant layout or a count of the run time, and not both.
static_assert(BoundedStorage<Runs> && !ConstantStorage<Runs> && !BoundedStorage<SharedRuns<int, 1, int, int>>);
static_assert(ConstantStorage<OneObject<Record>> && !BoundedStorage<OneObject<Record>>);
static_assert(ConstantStorage<ConstantCount<int, 3>> && ConstantStorage<UntypedBytes<8, 8>>);
static_assert(BoundedStorage<Bounded> && !ConstantStorage<Bounded>);

// Alloc is a place, and its class states it too, so its short cut in the gate
// gives the answer that the statement gives.
static_assert(StoragePlace<Alloc> && states_place_<Alloc>());
static_assert(!StoragePlace<int> && !StoragePlace<Record> && !StoragePlace<Alloc const>);
static_assert(!ConstantStorage<OneObject<Record, int>> && !BoundedStorage<BoundedCount<int, 8, int>>);

// The words of a member are no places of storage, so no mint and no take gets one, and no
// object of a word exists.  Each word names the heap, and HandedOn is the heap itself.
template <class Word>
concept IsWordOfAStayingMember = StayingPlace<Word> && OwnerPlace<Word> && !StoragePlace<Word>
                              && !AllocationCapability<Word> && std::same_as<block_place_t<Word>, Alloc>
                              && !std::is_default_constructible_v<Word> && !std::is_copy_constructible_v<Word>
                              && !std::is_move_constructible_v<Word> && !std::is_trivially_copyable_v<Word>;
static_assert(IsWordOfAStayingMember<WithHolder> && IsWordOfAStayingMember<UntilReplaced>);
static_assert(std::same_as<HandedOn, Alloc> && OwnerPlace<HandedOn> && !StayingPlace<HandedOn>);
static_assert(!OwnerPlace<int> && !OwnerPlace<Record> && !OwnerPlace<WithHolder const>);
static_assert(!ConstantStorage<OneObject<Record, WithHolder>> && !BoundedStorage<BoundedCount<int, 8, WithHolder>>);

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
static_assert(OwnerPlace<PlaceWithState> && std::same_as<block_place_t<PlaceWithState>, PlaceWithState>);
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

// hand_on_ takes a right and gives one for a further call.  Its parameter is a right,
// so it takes no token, and a holder of the token passes the token itself.
static_assert(std::same_as<decltype(&hand_on_<Alloc>), Right (*)(Right const&) noexcept>);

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

// A take asks for the allocation token, and it gives a pointer to the element of its
// facts.  Bytes with no object give a pointer to void, and they hold no secret.
template <class Facts, class... Arguments>
concept Takes = requires(Arguments const&... arguments) {
    {
        ::foundation::core::detail::take_storage_<Facts>(arguments...)
    } noexcept -> std::same_as<typename Facts::element*>;
};
static_assert(std::same_as<UntypedBytes<64, 8>::element, void> && Takes<UntypedBytes<64, 8>, Alloc>);
static_assert(Takes<OneObject<Record>, Alloc> && !Takes<OneObject<Record>> && !Takes<OneObject<Record>, int>);
static_assert(Takes<Bounded, Alloc, Bounded::count>);
static_assert(!Takes<Bounded, Alloc> && !Takes<Bounded, Alloc, std::size_t> && !Takes<Bounded, Bounded::count>);
static_assert(!UntypedBytes<64, 8>::holds_secret);

// The states of some stand-in owners (the blocks of an owner).  The one below holds
// one block of a count, and it has no defect.
struct OneBlockState {
    using owner_state_mark = OwnerStateMark;
    using facts = Bounded;
    HeldBlock<facts> block{};
    [[nodiscard]] static constexpr OneBlockState emptied(OneBlockState const& /*state*/) noexcept { return {}; }
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(OneBlockState const& state) noexcept {
        return state.block;
    }
    [[nodiscard]] static constexpr OneBlockState with_block(OneBlockState const& /*state*/,
                                                            HeldBlock<facts> block) noexcept {
        return OneBlockState{block};
    }
};

// A state with two blocks visits each one.
struct TwoBlockState {
    using facts = OneObject<Record>;
    HeldBlock<facts> left{};
    HeldBlock<facts> right{};
    template <class Visit>
    static constexpr void for_each_block(TwoBlockState const& state, Visit const& visit) noexcept {
        visit(state.left);
        visit(state.right);
    }
};

// Each state below has one defect: a block of other facts, no block, and one block
// beside a visit of each block.
struct OtherFactsState {
    using facts = Bounded;
    HeldBlock<BoundedCount<std::uint16_t>> block{};
    [[nodiscard]] static constexpr HeldBlock<BoundedCount<std::uint16_t>>
    block_of(OtherFactsState const& state) noexcept {
        return state.block;
    }
};
struct NoBlockState {
    using facts = Bounded;
    HeldBlock<facts> block{};
};
struct BothFormsState : OneBlockState {
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(BothFormsState const& state) noexcept {
        return OneBlockState::block_of(state);
    }
    template <class Visit>
    static constexpr void for_each_block(BothFormsState const& /*state*/, Visit const& /*visit*/) noexcept {}
};
static_assert(ShowsItsBlocks<OneBlockState> && ShowsItsBlocks<TwoBlockState>);
static_assert(ShowsOneBlock<OneBlockState> && !ShowsEachBlock<OneBlockState>);
static_assert(ShowsEachBlock<TwoBlockState> && !ShowsOneBlock<TwoBlockState>);
static_assert(!ShowsItsBlocks<OtherFactsState> && !ShowsItsBlocks<NoBlockState> && !ShowsItsBlocks<BothFormsState>);

// The law of a state holds for the first one, and for no state that shows a count of
// its own in place of the count that it took.
struct ShowsItsSizeState : OneBlockState {
    std::size_t size = 0;
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(ShowsItsSizeState const& state) noexcept {
        return HeldBlock<facts>{state.block.first, ElementCount{state.size}};
    }
    [[nodiscard]] static constexpr ShowsItsSizeState with_block(ShowsItsSizeState const& state,
                                                                HeldBlock<facts> block) noexcept {
        return ShowsItsSizeState{OneBlockState{block}, state.size};
    }
};
namespace proofs = ::crucible::test::detail;
static_assert(proofs::keeps_each_block<OneBlockState>() && !proofs::keeps_each_block<ShowsItsSizeState>());

// The facts have the alignment and the secret of each element that a pointer names.
// Bytes with the alignment of a word do not cover a line, and bytes with no object
// deny the secret of a SecretSample.
using LineBlock = HeldBlock<OneObject<::crucible::test::LineSample>>;
using SecretBlock = HeldBlock<OneObject<::crucible::test::SecretSample>>;
static_assert(proofs::covers_each_pointer<LineBlock, UntypedBytes<64, 64>>());
static_assert(!proofs::covers_each_pointer<LineBlock, UntypedBytes<64, 8>>());
static_assert(proofs::covers_each_pointer<SecretBlock, BoundedCount<::crucible::test::SecretSample>>());
static_assert(!proofs::covers_each_pointer<SecretBlock, UntypedBytes<8, 8>>());

// A state is the sum of its members, and it keeps no token and no right.
struct PaddedState {
    HeldBlock<Bounded> block{};
    std::uint32_t count = 0;
};
struct KeepsTokenState {
    HeldBlock<Bounded> block{};
    [[no_unique_address]] Alloc alloc;
};
struct KeepsRightState {
    HeldBlock<Bounded> block{};
    [[no_unique_address]] Right right;
};
static_assert(proofs::is_sum_of_its_members<OneBlockState>() && proofs::is_sum_of_its_members<TwoBlockState>());
static_assert(!proofs::is_sum_of_its_members<PaddedState>());
static_assert(!proofs::is_sum_of_its_members<KeepsTokenState>() && !proofs::is_sum_of_its_members<KeepsRightState>());

// A home with one state of each kind: a state with facts, a state with no storage of
// the heap, a state that names nothing, and a template that no sample fits.
namespace stand_in_home {
struct NamesFacts : OneBlockState {};
struct HoldsAMapping {
    using facts = NoHeapStorage;
};
struct NamesNothing {};
template <template <class> class Parameter>
struct TakesATemplate {};
}  // namespace stand_in_home
namespace states = ::crucible::test;
inline constexpr std::meta::access_context kHere = std::meta::access_context::current();
static_assert(states::count_storage_states(std::meta::members_of(^^stand_in_home, kHere)) == 1);
static_assert(states::count_silent_states(std::meta::members_of(^^stand_in_home, kHere)) == 1);
static_assert(states::count_unsampled_states(std::meta::members_of(^^stand_in_home, kHere)) == 1);

// The facts of each owner state of foundation that this unit declares, in the home of
// the owners that move and in the home of those that do not.  The unit itself includes
// no owner, so it proves nothing alone.  The walk units of test/layer compile this file
// after each header of the tree, and they then read each state.
static_assert(states::proves_each_state(std::meta::members_of(owner_state_home, kHere)));
static_assert(states::proves_each_state(std::meta::members_of(still_owner_state_home, kHere)));
static_assert(states::count_unsampled_states(std::meta::members_of(owner_state_home, kHere)) == 0
                  && states::count_unsampled_states(std::meta::members_of(still_owner_state_home, kHere)) == 0,
              "an owner state takes template arguments of a shape that no sample of owner_states.h has");
static_assert(states::count_silent_states(std::meta::members_of(owner_state_home, kHere)) <= states::kSilentStates
                  && states::count_silent_states(std::meta::members_of(still_owner_state_home, kHere)) == 0,
              "an owner state names the facts of its storage, or it says NoHeapStorage");

// The core takes a state in one form of its end.  A state that names facts and
// writes a release of its own has two, and a state with neither has none.
struct TwoEndsState : OneBlockState {
    [[nodiscard]] static constexpr TwoEndsState emptied(TwoEndsState const& /*state*/) noexcept { return {}; }
    static constexpr void release(TwoEndsState const& /*state*/) noexcept {}
};
struct NoEndState {
    using owner_state_mark = OwnerStateMark;
    [[nodiscard]] static constexpr NoEndState emptied(NoEndState const& /*state*/) noexcept { return {}; }
};
static_assert(OwnerState<OneBlockState> && !OwnerState<TwoEndsState> && !OwnerState<NoEndState>);

// A state with no storage of the heap names NoHeapStorage and keeps its release.  It
// names no facts of the door, so the core gives no block of it back.
struct NoHeapState {
    using owner_state_mark = OwnerStateMark;
    using facts = NoHeapStorage;
    static constexpr bool runs_element_code = false;
    [[nodiscard]] static constexpr NoHeapState emptied(NoHeapState const& /*state*/) noexcept { return {}; }
    static constexpr void release(NoHeapState const& /*state*/) noexcept {}
};
static_assert(OwnerState<NoHeapState> && HoldsNoHeapStorage<NoHeapState> && !NamesItsFacts<NoHeapState>);
static_assert(!HoldsNoHeapStorage<OneBlockState> && !HoldsNoHeapStorage<NoEndState>);
static_assert(!RunsElementCode<NoHeapState>);

// The release of a state runs code of an element when the element of its facts does,
// and bytes with no object have no such element.
struct EndsWithCode final {
    ~EndsWithCode() {}
};
template <class Facts>
struct StateOfFacts {
    using facts = Facts;
};
static_assert(!RunsElementCode<OneBlockState> && !RunsElementCode<StateOfFacts<UntypedBytes<8, 8>>>);
static_assert(RunsElementCode<StateOfFacts<OneObject<EndsWithCode>>>);
static_assert(RunsElementCode<StateOfFacts<OneObject<Declared>>>);

// The object of an owner.  A pinned class that states nothing about its operator new
// passes.  The checks of foundation/core/Ref.h and of foundation/permissions/ReadView.h
// hold the classes that live in a frame.
struct PinnedAnywhere final {
    PinnedAnywhere() = default;
    PinnedAnywhere(PinnedAnywhere&&) = delete("a PinnedAnywhere keeps its address");
};
static_assert(StorableObject<int> && StorableObject<Record> && StorableObject<PinnedAnywhere>);

// No code outside OwnerBlocks reaches a give, also not with a block that it built.
template <class Doors>
concept GivesABlock = requires(HeldBlock<Bounded> block) { Doors::give_(block); };
static_assert(!GivesABlock<OwnerBlocks>);

}  // namespace storage_checks

}  // namespace foundation::core::detail
