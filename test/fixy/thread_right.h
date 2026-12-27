#pragma once

// The right that the tests and the fixtures of run_beside_rights of
// fixy/os/ThreadTasks.h give to a thread.
//
//   Ticket<Brand>             a right with a number, of the object that Brand names
//   std::move(ticket).end_at(ended)
//                             its one consumer, which adds one to a count

#include <foundation/ByteSeal.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace fixy_test::thread_right {

template <class Brand>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] Ticket final {
    std::uint32_t number_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    constexpr explicit Ticket(std::uint32_t number) noexcept : number_{number} {}
    Ticket(Ticket const&) = delete("a ticket is one right");
    Ticket& operator=(Ticket const&) = delete("a ticket is one right");
    constexpr Ticket(Ticket&&) noexcept = default;
    Ticket& operator=(Ticket&&) = delete("a ticket keeps its number for its life");
    ~Ticket() = default;

    [[nodiscard]] constexpr std::uint32_t number() const noexcept { return number_; }

    ::foundation::EndProof<Ticket> end_at(::foundation::core::Atomic<std::uint32_t>& ended) && noexcept {
        static_cast<void>(ended.fetch_add_acq_rel(1));
        return {};
    }
};

}  // namespace fixy_test::thread_right
