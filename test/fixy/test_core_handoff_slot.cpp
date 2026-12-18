// The slot of a handoff of foundation/core/HandoffSlot.h.  A fill of an empty
// slot moves its value in, a fill of a full slot gives its value back, and a
// take moves the value out once.  Under contention one filler hands the
// tickets 1 to N through one slot to three takers, and each ticket reaches
// one taker: the count and the sum of the taken tickets agree with the
// tickets of the filler.  The tsan preset runs the same binary.

#include <foundation/core/HandoffSlot.h>

#include <fixy/Core.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;

constexpr std::uint64_t kTickets = 20000;

// A value that moves and does not copy.  Its number is never zero, and a
// moved-from ticket holds zero.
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

struct TicketRole final {};

// The one filler of the slots of the test: only it makes the proof.
class TicketFiller final {
public:
    using Slot = core::HandoffSlot<Ticket, TicketFiller, TicketRole>;

    [[nodiscard]] static core::Option<Ticket> fill(Slot& slot, std::uint64_t number) noexcept {
        return slot.fill(::foundation::SoleWriterProof<TicketFiller, TicketRole>{}, Ticket{number});
    }
};

// The number of a taken ticket, or zero for no ticket.
[[nodiscard]] std::uint64_t number_of(core::Option<Ticket>&& taken) noexcept {
    return std::move(taken).match([](Ticket ticket) noexcept { return ticket.number(); },
                                  []() noexcept { return std::uint64_t{0}; });
}

void test_one_thread_fills_and_takes() {
    TicketFiller::Slot slot{};
    CRUCIBLE_FATAL_INVARIANT(!slot.is_full() && number_of(slot.take()) == 0);
    CRUCIBLE_FATAL_INVARIANT(TicketFiller::fill(slot, 4).is_none() && slot.is_full());
    CRUCIBLE_FATAL_INVARIANT(number_of(TicketFiller::fill(slot, 9)) == 9);
    CRUCIBLE_FATAL_INVARIANT(number_of(slot.take()) == 4);
    CRUCIBLE_FATAL_INVARIANT(!slot.is_full() && number_of(slot.take()) == 0);
    CRUCIBLE_FATAL_INVARIANT(TicketFiller::fill(slot, 9).is_none());
}

void test_each_ticket_reaches_one_taker() {
    core::CacheLine<TicketFiller::Slot> slot{};
    core::CacheLine<core::Tally> taken{};
    core::CacheLine<core::Tally> taken_sum{};
    auto fill = [&slot]() noexcept {
        for (std::uint64_t number = 1; number <= kTickets; ++number) {
            while (TicketFiller::fill(*slot, number).is_some())
                CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto take = [&slot, &taken, &taken_sum]() noexcept {
        while (taken->read() < kTickets) {
            std::uint64_t const number = number_of(slot->take());
            if (number == 0) {
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            taken_sum->add(number);
            taken->add(1);
        }
    };
    WorkerCtx const ctx{eff::testing::bg()};
    auto take_on_three_threads = [&ctx, &take]() noexcept {
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, auto{take}, auto{take}, auto{take})
            .expect("the door starts the three takers with the default options");
    };
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(fill), take_on_three_threads)
        .expect("the door starts the filler with the default options");
    CRUCIBLE_FATAL_INVARIANT(taken->read() == kTickets);
    CRUCIBLE_FATAL_INVARIANT(taken_sum->read() == kTickets * (kTickets + 1) / 2);
    CRUCIBLE_FATAL_INVARIANT(!slot->is_full());
}

}  // namespace

int main() {
    test_one_thread_fills_and_takes();
    test_each_ticket_reaches_one_taker();
    return 0;
}
