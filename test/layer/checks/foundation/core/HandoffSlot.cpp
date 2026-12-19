// The compile-time checks of foundation/core/HandoffSlot.h.

#include <foundation/core/HandoffSlot.h>

#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::handoff_slot_self_test {

class SlotOwner;
class OtherOwner;
struct SlotRole final {};

// A value that moves and does not copy, as an owner of a span does.
class Ticket final {
public:
    explicit constexpr Ticket(std::uint64_t number) noexcept : number_{number} {}
    constexpr Ticket(Ticket&& other) noexcept : number_{other.number_} { other.number_ = 0; }
    Ticket(Ticket const&) = delete("a ticket has one holder");
    Ticket& operator=(Ticket const&) = delete("a ticket has one holder");
    Ticket& operator=(Ticket&&) = delete("a ticket is built once");
    ~Ticket() = default;

    [[nodiscard]] constexpr std::uint64_t number() const noexcept { return number_; }

private:
    std::uint64_t number_ = 0;
};

using TicketSlot = HandoffSlot<Ticket, SlotOwner, SlotRole>;

template <class Slot, class Proof>
concept FillsWith = requires(Slot& slot, Proof const& proof) { slot.fill(proof, Ticket{1}); };

// The slot is pinned, the fill takes the proof of its one filler and of no
// other owner, and each thread takes.
static_assert(!std::is_copy_constructible_v<TicketSlot> && !std::is_move_constructible_v<TicketSlot>);
static_assert(FillsWith<TicketSlot, ::foundation::SoleWriterProof<SlotOwner, SlotRole>>);
static_assert(!FillsWith<TicketSlot, ::foundation::SoleWriterProof<OtherOwner, SlotRole>>);
static_assert(std::is_same_v<decltype(std::declval<TicketSlot&>().take()), Option<Ticket>>);

// An empty slot reads zero, so a slot in a region that a child reads as zeros
// holds no value there, and two threads write a slot at the same time.
static_assert(::foundation::reflect::ZeroImage<TicketSlot>);
static_assert(::foundation::transfer::Synchronized<TicketSlot>);
static_assert(static_cast<std::uint32_t>(HandoffState::empty) == 0);

// The key of a held take comes only from its door, and no copy of bytes
// builds one.
static_assert(!std::is_default_constructible_v<HeldTakeKey>);
static_assert(!std::is_trivially_copyable_v<HeldTakeKey>);

// A held take takes the key and a body with no throw, and gives the value as
// take does.
template <class Slot, class Body>
concept HoldsWith = requires(Slot& slot, HeldTakeKey const& key, Body& body) { slot.take_held(key, body); };
static_assert(HoldsWith<TicketSlot, decltype([]() noexcept {})>);
static_assert(std::is_same_v<decltype(std::declval<TicketSlot&>().take_held(std::declval<HeldTakeKey const&>(),
                                                                            []() noexcept {})),
                             Option<Ticket>>);

}  // namespace foundation::core::detail::handoff_slot_self_test
