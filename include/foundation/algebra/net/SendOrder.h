#pragma once

// The order of the sends into a cell whose send does not wait, such as the store of a flag
// (foundation/algebra/net/Priority.h holds the system and its liveness check).
//
//   KeptContents<C>           for each of C channels, the contents that the channel keeps when its
//                             send replaces the oldest one, or 0 for a channel whose send waits
//   PeriodMaps<P, C>          the process and the channel of a second system for each of a first one
//   SendOrderFault            a send that can replace a content that nobody took
//   find_replaced_send(protocol, kept)
//                             the first such send of a system whose processes each run in a loop
//   find_replaced_send(before, after, kept, maps)
//                             the first such send of a period of after, when a period of before
//                             came earlier
//   explain_replaced_send(protocol, fault)
//                             the text of the refusal
//
// Rule
//   A send into a cell of n contents replaces content s - n with content s.  Nobody loses a content
//   when receive s - n always comes before send s.  The cell does not make that order, because its
//   send waits for nothing.  So the other waits of the system must make it.
//
//   An action waits on another one along these edges:
//     - from an action to the next action of its process
//     - from a send to its receive, for each channel
//     - between the send and the receive of a rendezvous, which are one step
//   Receive s - n comes before send s in each run when a path of these edges goes from the one to
//   the other.  The check looks for that path.
//
//   It reads no edge from a receive to a later send through the room of a channel, although the
//   liveness check does.  The capacity of a channel in the system is its sure room, which is the
//   smallest one.  The channel can hold more, and then the send does not wait for that receive.
//
//   The liveness check gives such a cell no limit, because its send never waits.  The caller checks the
//   liveness first, so each channel has as many sends as receives in a period.
//
// Two periods
//   Send s of a period with s below n replaces a content of an earlier period.  Each action of a
//   process comes before each action of that process in a later period.  So the order holds when the
//   receive reaches an action of some process in its period, and the first action of that process
//   reaches the send in the later period.  With an arm between the two periods that does not use the
//   cell, each process that the receive reached still comes later, so the order stays.
//
//   Limit: when the receive lies more than one period back, the check takes the first receive of the
//   period before.  That occurs only for a cell of two contents or more.  So the check refuses some
//   loops over such a cell that lose nothing, and it accepts none that loses a content.  For a cell of
//   one content it refuses only loops where a run loses a content.
//
// Costs
//   One walk of the actions for each send into such a cell, and none for a system with no such cell.
//   Each function is constexpr, and it makes no text.

#include <foundation/algebra/net/Net.h>
#include <foundation/algebra/net/Priority.h>

#include <cstddef>
#include <cstdint>

namespace foundation::algebra::net {

// The contents that each channel of a system keeps, when its send replaces the oldest one.  0 is a
// channel whose send waits for room.
template <std::size_t Channels>
struct KeptContents {
    std::uint32_t of[Channels]{};
};

// The place of a process or of a channel that a system does not have.
inline constexpr std::uint32_t not_in_system = detail::no_index;

// The place of each process and of each channel of a first system in a second one, or not_in_system
// for one that the second system does not have.
template <std::size_t Processes, std::size_t Channels>
struct PeriodMaps {
    std::uint32_t process_to[Processes]{};
    std::uint32_t channel_to[Channels]{};
};

// A send that can replace a content that nobody took.  The steps count the sends, and the receives,
// of the channel in one period.
struct SendOrderFault {
    bool is_found = false;
    // True when the receive belongs to a period before the one of the send.
    bool does_cross_periods = false;
    std::uint8_t reserved[2]{};
    ChannelId channel{};
    std::uint32_t send_step = 0;
    std::uint32_t receive_step = 0;
};

namespace detail {

// The actions that a walk reached.
template <std::size_t Actions>
struct ReachedActions {
    bool is_reached[Actions]{};
};

// The edges of one period of a system that passed the liveness check (the rule), as arrays over its
// actions.
template <std::size_t Processes, std::size_t Channels, std::size_t Actions>
class PeriodOrder {
    using system_type = ProcessSystem<Processes, Channels, Actions>;

    system_type const& protocol_;
    std::uint32_t step_of_[Actions]{};
    std::uint32_t next_of_[Actions]{};
    std::uint32_t first_of_[Processes]{};
    std::uint32_t step_first_[Channels]{};
    std::uint32_t steps_[Channels]{};
    std::uint32_t send_at_[Actions]{};
    std::uint32_t receive_at_[Actions]{};

public:
    // Complexity: linear in the actions, the processes and the channels.
    explicit constexpr PeriodOrder(system_type const& protocol) noexcept : protocol_{protocol} {
        std::uint32_t receives[Channels]{};
        for (Action const& act : protocol.actions) {
            if (act.move == Move::Send) ++steps_[static_cast<std::uint32_t>(act.channel)];
        }
        std::uint32_t first = 0;
        for (std::uint32_t channel = 0; channel < Channels; ++channel) {
            step_first_[channel] = first;
            first += steps_[channel];
        }
        std::uint32_t sends[Channels]{};
        std::uint32_t last_of_process[Processes]{};
        for (std::uint32_t process = 0; process < Processes; ++process)
            first_of_[process] = last_of_process[process] = no_index;
        for (std::uint32_t index = 0; index < Actions; ++index) {
            Action const& act = protocol.actions[index];
            auto const channel = static_cast<std::uint32_t>(act.channel);
            auto const process = static_cast<std::uint32_t>(act.process);
            bool const is_send = act.move == Move::Send;
            std::uint32_t& step = is_send ? sends[channel] : receives[channel];
            step_of_[index] = step;
            (is_send ? send_at_ : receive_at_)[step_first_[channel] + step] = index;
            ++step;
            next_of_[index] = no_index;
            if (last_of_process[process] == no_index) {
                first_of_[process] = index;
            } else {
                next_of_[last_of_process[process]] = index;
            }
            last_of_process[process] = index;
        }
    }

    [[nodiscard]] constexpr std::uint32_t steps_of(std::uint32_t channel) const noexcept { return steps_[channel]; }
    [[nodiscard]] constexpr std::uint32_t send_at(std::uint32_t channel, std::uint32_t step) const noexcept {
        return send_at_[step_first_[channel] + step];
    }
    [[nodiscard]] constexpr std::uint32_t receive_at(std::uint32_t channel, std::uint32_t step) const noexcept {
        return receive_at_[step_first_[channel] + step];
    }
    // The first action of a process in the period, or no_index for a process with none.
    [[nodiscard]] constexpr std::uint32_t first_of(std::uint32_t process) const noexcept { return first_of_[process]; }

    // Marks the action and each action that comes after it in each run.  A marked action keeps its
    // mark, and the walk does not go on from it.  Complexity: linear in the actions.
    constexpr void mark_after(std::uint32_t start, ReachedActions<Actions>& reached) const noexcept {
        std::uint32_t waiting[Actions]{};
        std::uint32_t count = 0;
        auto const visit = [&](std::uint32_t action) constexpr noexcept {
            if (action == no_index || reached.is_reached[action]) return;
            reached.is_reached[action] = true;
            waiting[count] = action;
            ++count;
        };
        visit(start);
        while (count != 0) {
            --count;
            std::uint32_t const index = waiting[count];
            Action const& act = protocol_.actions[index];
            auto const channel = static_cast<std::uint32_t>(act.channel);
            std::uint32_t const step = step_of_[index];
            visit(next_of_[index]);
            if (act.move == Move::Send) {
                visit(receive_at(channel, step));
            } else if (protocol_.channels[channel].capacity == 0) {
                visit(send_at(channel, step));
            }
        }
    }
};

// The maps of a system to itself.
template <std::size_t Processes, std::size_t Channels>
[[nodiscard]] constexpr PeriodMaps<Processes, Channels> map_to_itself_() noexcept {
    PeriodMaps<Processes, Channels> maps{};
    for (std::uint32_t process = 0; process < Processes; ++process)
        maps.process_to[process] = process;
    for (std::uint32_t channel = 0; channel < Channels; ++channel)
        maps.channel_to[channel] = channel;
    return maps;
}

}  // namespace detail

// The first send of a period of after that can replace a content of an earlier period of before (two
// periods), or no fault.  kept holds the contents of the channels of before.  The fault names the channel
// of after.  Complexity: two walks of the actions for each such send.
template <std::size_t Processes, std::size_t Channels, std::size_t Actions, std::size_t LaterProcesses,
          std::size_t LaterChannels, std::size_t LaterActions>
[[nodiscard]] constexpr SendOrderFault
find_replaced_send(ProcessSystem<Processes, Channels, Actions> const& before,
                   ProcessSystem<LaterProcesses, LaterChannels, LaterActions> const& after,
                   KeptContents<Channels> const& kept, PeriodMaps<Processes, Channels> const& maps) noexcept {
    bool has_cell = false;
    for (std::uint32_t channel = 0; channel < Channels; ++channel)
        has_cell = has_cell || (maps.channel_to[channel] != not_in_system && kept.of[channel] != 0);
    if (!has_cell) return SendOrderFault{};
    detail::PeriodOrder<Processes, Channels, Actions> const earlier_order{before};
    detail::PeriodOrder<LaterProcesses, LaterChannels, LaterActions> const later_order{after};
    for (std::uint32_t channel = 0; channel < Channels; ++channel) {
        std::uint32_t const later = maps.channel_to[channel];
        std::uint32_t const room = kept.of[channel];
        if (later == not_in_system || room == 0) continue;
        std::uint32_t const receives = earlier_order.steps_of(channel);
        std::uint32_t const sends = later_order.steps_of(later);
        for (std::uint32_t step = 0; step < sends && step < room && receives != 0; ++step) {
            std::uint32_t const back = room - step;
            std::uint32_t const receive_step = back < receives ? receives - back : 0;
            detail::ReachedActions<Actions> reached{};
            earlier_order.mark_after(earlier_order.receive_at(channel, receive_step), reached);
            detail::ReachedActions<LaterActions> later_reached{};
            for (std::uint32_t index = 0; index < Actions; ++index) {
                if (!reached.is_reached[index]) continue;
                std::uint32_t const process =
                    maps.process_to[static_cast<std::uint32_t>(before.actions[index].process)];
                if (process != not_in_system) later_order.mark_after(later_order.first_of(process), later_reached);
            }
            if (later_reached.is_reached[later_order.send_at(later, step)]) continue;
            return SendOrderFault{.is_found = true,
                                  .does_cross_periods = true,
                                  .channel = ChannelId{later},
                                  .send_step = step,
                                  .receive_step = receive_step};
        }
    }
    return SendOrderFault{};
}

// The first send of a system that can replace a content that nobody took (the rule), or no fault.  Each
// process of the system runs its actions in a loop.  Complexity: two walks of the actions for each send
// into a cell whose send replaces.
template <std::size_t Processes, std::size_t Channels, std::size_t Actions>
[[nodiscard]] constexpr SendOrderFault find_replaced_send(ProcessSystem<Processes, Channels, Actions> const& protocol,
                                                          KeptContents<Channels> const& kept) noexcept {
    bool has_cell = false;
    for (std::uint32_t const room : kept.of)
        has_cell = has_cell || room != 0;
    if (!has_cell) return SendOrderFault{};
    detail::PeriodOrder<Processes, Channels, Actions> const order{protocol};
    for (std::uint32_t channel = 0; channel < Channels; ++channel) {
        std::uint32_t const room = kept.of[channel];
        if (room == 0) continue;
        for (std::uint32_t step = room; step < order.steps_of(channel); ++step) {
            detail::ReachedActions<Actions> reached{};
            order.mark_after(order.receive_at(channel, step - room), reached);
            if (reached.is_reached[order.send_at(channel, step)]) continue;
            return SendOrderFault{
                .is_found = true, .channel = ChannelId{channel}, .send_step = step, .receive_step = step - room};
        }
    }
    return find_replaced_send(protocol, protocol, kept, detail::map_to_itself_<Processes, Channels>());
}

// The text of the refusal of a fault that find_replaced_send found in the system, after the words of the
// caller.  Complexity: linear in the actions.
template <std::size_t Processes, std::size_t Channels, std::size_t Actions>
constexpr void put_replaced_send(NetVerdict& text, ProcessSystem<Processes, Channels, Actions> const& protocol,
                                 SendOrderFault const& fault) noexcept {
    NetName sender{};
    NetName receiver{};
    for (Action const& act : protocol.actions) {
        if (act.channel != fault.channel) continue;
        (act.move == Move::Send ? sender : receiver) = protocol.process_names[static_cast<std::uint32_t>(act.process)];
    }
    text.put_name(sender)
        .put(" sends '")
        .put_name(protocol.channels[static_cast<std::uint32_t>(fault.channel)].name)
        .put("' step ")
        .put_number(fault.send_step)
        .put(" with no wait, and nothing makes sure that ")
        .put_name(receiver)
        .put(" took step ")
        .put_number(fault.receive_step)
        .put(fault.does_cross_periods ? " of the period before it" : " first")
        .put(".  The send can replace a content that nobody took.");
}

// The verdict of a fault: the refusal with its text, or the admitted verdict for no fault.
template <std::size_t Processes, std::size_t Channels, std::size_t Actions>
[[nodiscard]] constexpr NetVerdict explain_replaced_send(ProcessSystem<Processes, Channels, Actions> const& protocol,
                                                         SendOrderFault const& fault) noexcept {
    if (!fault.is_found) return NetVerdict{};
    NetVerdict text = NetVerdict::refuse("order: ");
    put_replaced_send(text, protocol, fault);
    return text;
}

}  // namespace foundation::algebra::net
