// The compile-time checks of foundation/algebra/net/SendOrder.h.  test_algebra_net_send_order compares
// the check with a search through each run.

#include <foundation/algebra/net/SendOrder.h>

#include <foundation/algebra/net/Priority.h>

#include <cstdint>

namespace foundation::algebra::net {

namespace detail::send_order_self_test {

inline constexpr ProcessId sender{0};
inline constexpr ProcessId receiver{1};
inline constexpr ChannelId flag{0};
inline constexpr ChannelId answer{1};
inline constexpr std::uint32_t no_limit = 0xFFFFFFFFu;

[[nodiscard]] consteval Action send_on(ProcessId process, ChannelId channel) noexcept {
    return Action{.process = process, .channel = channel, .move = Move::Send};
}
[[nodiscard]] consteval Action receive_on(ProcessId process, ChannelId channel) noexcept {
    return Action{.process = process, .channel = channel, .move = Move::Receive};
}

// A flag that the sender sets, and an answer of the receiver, which the sender waits for.
inline constexpr ProcessSystem<2, 2, 4> answered{
    .process_names = {"sender", "receiver"},
    .channels = {{.name = "flag", .capacity = no_limit}, {.name = "answer", .capacity = 1}},
    .actions = {send_on(sender, flag), receive_on(sender, answer), receive_on(receiver, flag),
                send_on(receiver, answer)}};
inline constexpr KeptContents<2> flag_keeps_one{.of = {1, 0}};
static_assert(!find_replaced_send(answered, flag_keeps_one).is_found);
static_assert(explain_replaced_send(answered, find_replaced_send(answered, flag_keeps_one)).is_admitted());

// The receiver answers before it takes the signal.  Then the answer tells nothing about the signal.
inline constexpr ProcessSystem<2, 2, 4> answered_early{
    .process_names = {"sender", "receiver"},
    .channels = {{.name = "flag", .capacity = no_limit}, {.name = "answer", .capacity = 1}},
    .actions = {send_on(sender, flag), receive_on(sender, answer), send_on(receiver, answer),
                receive_on(receiver, flag)}};
static_assert(
    explain_replaced_send(answered_early, find_replaced_send(answered_early, flag_keeps_one))
        .says("order: sender sends 'flag' step 0 with no wait, and nothing makes sure that receiver took step "
              "0 of the period before it.  The send can replace a content that nobody took."));
// A cell of two contents loses none there, but the check looks one period back only, so it refuses it.
static_assert(find_replaced_send(answered_early, KeptContents<2>{.of = {2, 0}}).is_found);
// With no cell whose send replaces, the check finds nothing.
static_assert(!find_replaced_send(answered_early, KeptContents<2>{}).is_found);

// A rendezvous is one step of its two processes, so the sender gets the order from a meeting that it
// sends itself.  Through a channel with a place, the same message tells it nothing.
inline constexpr auto met_after = [](std::uint32_t capacity) consteval noexcept {
    return ProcessSystem<2, 2, 4>{
        .process_names = {"sender", "receiver"},
        .channels = {{.name = "flag", .capacity = no_limit}, {.name = "meeting", .capacity = capacity}},
        .actions = {send_on(sender, flag), send_on(sender, answer), receive_on(receiver, flag),
                    receive_on(receiver, answer)}};
};
static_assert(!find_replaced_send(met_after(0), flag_keeps_one).is_found);
// The liveness check counts one place here, but the channel can hold more, so its room gives no order.
static_assert(find_replaced_send(met_after(1), flag_keeps_one).is_found);

// The step from a period of one system to a period of another one.  The map names the places in the
// second system, and a cell that the second system does not have gives no fault.
inline constexpr PeriodMaps<2, 2> same_places{.process_to = {0, 1}, .channel_to = {0, 1}};
static_assert(!find_replaced_send(answered, answered, flag_keeps_one, same_places).is_found);
static_assert(find_replaced_send(answered_early, answered, flag_keeps_one, same_places).does_cross_periods);
inline constexpr PeriodMaps<2, 2> no_flag_later{.process_to = {0, 1}, .channel_to = {not_in_system, 1}};
static_assert(!find_replaced_send(answered_early, answered, flag_keeps_one, no_flag_later).is_found);

}  // namespace detail::send_order_self_test

}  // namespace foundation::algebra::net
