// Negative compile test.  This file must fail to compile.
//
// The copy of a Ticket runs code of its class, as the copy of an owner does.  A pair
// copies plain values alone, so it takes no field of such a type.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Ticket {
    std::uint32_t number = 0;

    Ticket() noexcept = default;
    Ticket(Ticket const& other) noexcept : number{other.number + 1} {}
    Ticket& operator=(Ticket const& other) noexcept {
        number = other.number + 1;
        return *this;
    }
};

struct Op {
    Ticket ticket{};
};

struct OpImage {
    Ticket ticket{};
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).ticket.number);
}
