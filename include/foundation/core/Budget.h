#pragma once

// Budget<Domain, Rep>: a cap of a count of one domain (CountOf of
// foundation/core/Quantity.h) and the part of the cap that is spent.
//
//   Budget<Domain>{cap}      a budget with nothing spent
//   budget.spend(amount)     spends the amount when it fits in what is left,
//                            and gives the count that is left after the
//                            spend, or no value, and then the budget does
//                            not change
//   budget.refund(amount)    gives back an amount that a spend took.  A
//                            refund of more than the spent count ends the
//                            process
//   budget.cap(), budget.spent(), budget.left()
//                            the cap, the spent count and the count that is
//                            left
//
// The cap and the counts are counts of one domain, so a budget of the bytes
// of a cache takes no count of elements and no count of another domain.  The
// spent count never passes the cap, so no sum of a door can wrap.  A budget
// is a plain value of one owner, which keeps it under its own lock, as the
// cache of spans of foundation/alloc/SpanCache.h does.

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace foundation::core {

template <class Domain, Integer Rep = std::size_t>
class Budget final {
public:
    using count_type = CountOf<Domain, Rep>;

    // A budget of the cap with nothing spent.
    constexpr explicit Budget(count_type cap) noexcept : cap_{cap} {}

    [[nodiscard]] constexpr count_type cap() const noexcept { return cap_; }

    [[nodiscard]] constexpr count_type spent() const noexcept { return spent_; }

    // The count that is left: the cap less the spent count.  The spent count
    // never passes the cap, so the difference does not wrap.
    [[nodiscard]] constexpr count_type left() const noexcept { return ::foundation::core::wrapping_sub(cap_, spent_); }

    // Spends the amount when it fits in what is left, and gives the count
    // that is left after the spend.  An amount above what is left gives no
    // value, and the budget does not change.  The sum stays at most the cap,
    // so it does not wrap.  Complexity: O(1).
    [[nodiscard]] constexpr Option<count_type> spend(count_type amount) noexcept {
        if (amount > left()) return none;
        spent_ = ::foundation::core::wrapping_add(spent_, amount);
        return Option<count_type>::some(left());
    }

    // Gives back an amount that a spend took.  An amount above the spent
    // count is a defect of the owner, and it ends the process in each build:
    // the check is a fatal invariant and no contract, so an owner in a
    // library unit imports no handler of a contract.  Complexity: O(1).
    constexpr void refund(count_type amount) noexcept {
        CRUCIBLE_FATAL_INVARIANT(amount <= spent_);
        spent_ = ::foundation::core::wrapping_sub(spent_, amount);
    }

private:
    count_type cap_;
    count_type spent_{Rep{0}};
};

}  // namespace foundation::core
