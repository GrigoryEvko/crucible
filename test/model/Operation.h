#pragma once

// The operations of an execution, and which two of them need both orders.
//
// Two steps of two threads often give the same state in each order.  Then one
// order is enough, and the search leaves the other one out.  It keeps this rule at
// each point where it chooses a thread:
//
//   When the search comes back to a point and takes a different thread, it covered
//   the next operation of each thread that it took there before.  A covered
//   operation gets no turn until a step of a different thread makes its result new.
//   When only covered operations are left, the execution ran before, and it stops.
//
// That is the sleep set of the partial-order reduction.  What makes a result new:
//
//   conflict   a futex wake and a different futex operation of the same word, or the
//              barrier of the process and each operation.  The covered operation then
//              has its full result again
//   message    a store gives a covered load of the cell one more message to read.
//              Each older message ran before, so the load reads only a message that
//              is younger than its cover
//
// A store needs no order with a load, because the load can read the old message
// after the store too.  Two stores need no order, because the second one can go
// before the first one in the modification order.  The order of the seq_cst
// operations is a property of the messages and the places, and not of the turns
// (test/model/SeqCst.h).  A fence is a step of its thread alone, so it takes no
// turn.  The barrier of the process puts a fence at the place where each other thread
// stands, so its result depends on each step before it.  It takes a turn, and that turn
// is in conflict with each operation.  Programs with the reduction and without it have
// the same outcomes (test/model/test_model_axioms.cpp).

#include "Knowledge.h"

#include <fixy/Core.h>

#include <cstdint>

namespace crucible::test::model {

enum class Kind : std::uint8_t {
    load,
    store,
    // A read-modify-write, also one that can fail.
    change,
    // A sleep on a futex word, the end of a sleep with no wake, and a wake.
    sleep,
    sleep_end,
    wake,
    // The barrier of the process, which has no cell.
    barrier,
};

struct Operation final {
    Kind kind = Kind::load;
    Order order = Order::relaxed;
    LocationIndex location = ::fixy::index<0>();
};

// True when the result of the operation has a value from the cell.
[[nodiscard]] constexpr bool reads(Kind kind) noexcept {
    return kind == Kind::load || kind == Kind::change || kind == Kind::sleep;
}
[[nodiscard]] constexpr bool is_futex(Kind kind) noexcept {
    return kind == Kind::sleep || kind == Kind::sleep_end || kind == Kind::wake;
}

// True when the two orders of the operations can give two states.
[[nodiscard]] constexpr bool has_conflict(Operation const& first, Operation const& second) noexcept {
    if (first.kind == Kind::barrier || second.kind == Kind::barrier) return true;
    return first.location == second.location && is_futex(first.kind) && is_futex(second.kind)
        && (first.kind == Kind::wake || second.kind == Kind::wake);
}

}  // namespace crucible::test::model
