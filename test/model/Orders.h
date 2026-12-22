#pragma once

// The orders of the atomic operations of a program, and the search for the ones that
// a program needs (check_orders of test/model/Runtime.h).
//
//   OrderSites    the operations that a search met, each with its place in the
//                 program, and one weaker order that the next search takes
//   weaker_of     each order below the order of an operation
//   OrderGroup    the operations that come from one line of the source.  The compiler
//                 can put one line at many places, and each of them gets the weaker
//                 order at the same time

#include "Knowledge.h"
#include "Lines.h"
#include "Runtime.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// What an order belongs to.  A compare-and-swap has an order for each of its ends.
enum class OrderUse : std::uint8_t {
    load,
    store,
    change,
    cas,
    cas_failure,
    fence,
};

[[nodiscard]] constexpr ::fixy::TextView name_of(OrderUse use) noexcept {
    switch (use) {
        case OrderUse::load:
            return "load";
        case OrderUse::store:
            return "store";
        case OrderUse::change:
            return "read-modify-write";
        case OrderUse::cas:
            return "cas";
        case OrderUse::cas_failure:
            return "failed cas";
        case OrderUse::fence:
        default:
            return "fence";
    }
}

struct OrderSite final {
    Site site{std::uint64_t{0}};
    OrderUse use = OrderUse::load;
    Order order = Order::relaxed;
};

// Each order below order, from the strongest one.  A fence with relaxed order has no
// effect, so it stands for a fence that is away.
using WeakerOrders = ::fixy::FixedList<Order, 4>;
[[nodiscard]] inline WeakerOrders weaker_of(OrderUse use, Order order) noexcept {
    WeakerOrders found{};
    bool const is_seq_cst = order == Order::seq_cst;
    bool const can_acquire = use != OrderUse::store;
    bool const can_release = use != OrderUse::load && use != OrderUse::cas_failure;
    if (is_seq_cst && can_acquire && can_release) keep(found, Order::acq_rel);
    if ((is_seq_cst || order == Order::acq_rel) && can_acquire) keep(found, Order::acquire);
    if ((is_seq_cst || order == Order::acq_rel) && can_release) keep(found, Order::release);
    if (order != Order::relaxed) keep(found, Order::relaxed);
    return found;
}
[[nodiscard]] constexpr ::fixy::TextView name_of_weaker(OrderUse use, Order order) noexcept {
    return use == OrderUse::fence && order == Order::relaxed ? ::fixy::TextView{"no fence"} : name_of(order);
}

class OrderSites final {
public:
    using List = ::fixy::FixedList<OrderSite, kMostSites>;

    // Keeps each operation that the next searches meet.
    void collect() noexcept {
        sites_.clear();
        is_collecting_ = true;
    }
    void stop() noexcept { is_collecting_ = false; }
    [[nodiscard]] List const& sites() const noexcept { return sites_; }

    // Gives each operation of use at one of sites the order in the next searches.
    void weaken(SiteList const& sites, OrderUse use, Order order) noexcept {
        weakened_ = sites;
        use_ = use;
        order_ = order;
    }
    void restore() noexcept { weakened_.clear(); }

    // The order that an operation takes.
    [[nodiscard]] Order order_at(OrderUse use, Site site, Order order) noexcept {
        if (is_collecting_) note_(OrderSite{.site = site, .use = use, .order = order});
        if (use != use_) return order;
        for (Site const weakened : weakened_)
            if (weakened == site) return order_;
        return order;
    }

private:
    void note_(OrderSite const& found) noexcept {
        for (OrderSite const& known : sites_)
            if (known.site == found.site && known.use == found.use) return;
        keep(sites_, found);
    }

    List sites_{};
    SiteList weakened_{};
    OrderUse use_ = OrderUse::load;
    Order order_ = Order::relaxed;
    bool is_collecting_ = false;
};

struct OrderGroup final {
    ::fixy::FixedText<64> function{};
    std::uint32_t line = 0;
    OrderUse use = OrderUse::load;
    Order order = Order::relaxed;
    SiteList sites{};
};
inline constexpr std::size_t kMostGroups = 64;
using OrderGroups = ::fixy::FixedList<OrderGroup, kMostGroups>;

namespace detail {

// The name of a function without its scope, its result, its parameters and its
// template arguments.
[[nodiscard]] inline ::fixy::FixedText<64> short_name_of(::fixy::TextView function) noexcept {
    ::fixy::FixedText<64> name{};
    std::uint32_t depth = 0;
    for (char const letter : function) {
        if (letter == '<') ++depth;
        if (depth == 0 && letter == '(' && name.view() != ::fixy::TextView{"operator"}) break;
        if (depth == 0 && (letter == ':' || letter == ' '))
            name.clear();
        else if (depth == 0)
            static_cast<void>(name.append(letter));
        if (letter == '>' && depth != 0) --depth;
    }
    return name;
}

// The line of a place FILE:LINE, or no value for a place in a different file.
[[nodiscard]] inline ::fixy::Option<std::uint32_t> line_in(::fixy::TextView file, ::fixy::TextView place) noexcept {
    if (place.prefix_up_to(file.size()) != file) return ::fixy::none;
    ::fixy::TextView const rest = place.suffix_after(file.size());
    if (rest.prefix_up_to(1) != ::fixy::TextView{":"}) return ::fixy::none;
    std::size_t digits = 0;
    for (char const digit : rest.suffix_after(1)) {
        if (digit < '0' || digit > '9') break;
        ++digits;
    }
    return ::fixy::parse<std::uint32_t>(rest.suffix_after(1).prefix_up_to(digits)).ok();
}

// True for a place in a header of the atomic types of the base, which takes its order
// from its caller.
[[nodiscard]] inline bool is_of_atomic_type(::fixy::TextView place) noexcept {
    return line_in("Atomic.h", place).is_some() || line_in("AtomicWord.h", place).is_some()
        || line_in("Mutation.h", place).is_some();
}

// Puts site into the group of groups with the line and the use of group, or puts
// group with site at its place in the order of the lines.
inline void add_site(OrderGroups& groups, OrderGroup group, Site site) noexcept {
    std::size_t place = 0;
    for (OrderGroup const& known : groups) {
        bool const is_same = known.line == group.line && known.use == group.use;
        if (is_same || known.line > group.line || (known.line == group.line && known.use > group.use)) {
            auto const index = ::fixy::Index<kMostGroups>::check(place).expect("the place of a group");
            if (is_same) group = known;
            keep(group.sites, site);
            if (is_same)
                groups.set(index, group);
            else
                groups.insert(index, group).expect("a file has at most kMostGroups orders");
            return;
        }
        ++place;
    }
    keep(group.sites, site);
    keep(groups, group);
}

}  // namespace detail

// The operations of sites that a line of file writes, in the order of the lines.  The
// line of an operation is the innermost place outside the headers of the atomic types.
// So an operation of a condition that a caller gives to file is in no group.
[[nodiscard]] inline OrderGroups groups_in(::fixy::TextView file, OrderSites::List const& sites) noexcept {
    OrderGroups groups{};
    SiteList addresses{};
    for (OrderSite const& site : sites)
        keep(addresses, site.site);
    SourceLines lines{addresses, LineKind::function_and_line};
    for (OrderSite const& site : sites) {
        if (!lines.next_site()) ::fixy::fatal("the check of the orders needs addr2line and the debug lines");
        bool is_found = false;
        for (auto function = lines.next_line(); function.is_some() && !is_found; function = lines.next_line()) {
            ::fixy::FixedText<64> name{};
            for (::fixy::TextView const text : function)
                name = detail::short_name_of(text);
            for (::fixy::TextView const place : lines.next_line()) {
                is_found = !detail::is_of_atomic_type(place);
                if (!is_found) continue;
                for (std::uint32_t const line : detail::line_in(file, place))
                    detail::add_site(groups,
                                     OrderGroup{.function = name, .line = line, .use = site.use, .order = site.order},
                                     site.site);
            }
        }
    }
    return groups;
}

}  // namespace crucible::test::model
