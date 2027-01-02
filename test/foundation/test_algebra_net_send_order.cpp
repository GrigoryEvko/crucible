// The order check of foundation/algebra/net/SendOrder.h beside a search through each interleaving of
// small drawn systems.
//
// A drawn system has channels whose send replaces the oldest content, channels with room for each
// send, and rendezvous.  The search takes some periods one after the other, as the processes run them,
// and it marks each state that a run reaches.  A run loses a content when a process sends into a cell
// that is full of contents that nobody took.
//
//   match_one_loop     a system that repeats one period: the check finds a fault exactly when a run
//                      loses a content, for cells of one content
//   match_two_arms     two periods over the same channels, in each of the four orders: the checks of
//                      the two arms and of the two steps between them find a fault exactly when a run
//                      loses a content
//   refuse_no_less     cells of two contents: each system that the check admits loses none
//
// The liveness check refuses some drawn systems, and the test takes the others only.

#include "philox_stream.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/algebra/net/Priority.h>
#include <foundation/algebra/net/SendOrder.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace net = ::foundation::algebra::net;
using ::crucible::test::PhiloxStream;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The capacity of a channel whose send never waits.
constexpr std::uint32_t kNoLimit = 0xFFFFFFFFu;

// The element of a fixed array at a place that the test computed.
template <class T, std::size_t Count>
[[nodiscard]] T at(::fixy::FixedArray<T, Count> const& values, std::size_t place) noexcept {
    return values.at(::fixy::Index<Count>::check(place).expect("the place is below the count"));
}
template <class T, std::size_t Count>
void put(::fixy::FixedArray<T, Count>& values, std::size_t place, T const& value) noexcept {
    values.set(::fixy::Index<Count>::check(place).expect("the place is below the count"), value);
}

template <std::uint32_t Processes, std::uint32_t Channels, std::uint32_t Steps>
struct Shape {
    static constexpr std::uint32_t actions = 2 * Channels * Steps;
    using System = net::ProcessSystem<Processes, Channels, actions>;
    using Kept = net::KeptContents<Channels>;
    using Maps = net::PeriodMaps<Processes, Channels>;

    // The channels of a loop: the two processes of each one, its capacity and the contents that it keeps.
    // Each period of the loop uses the same channels.
    struct Loop {
        System form{};
        Kept kept{};
    };

    // Draws the channels.  The first one keeps the contents that the caller names.
    [[nodiscard]] static Loop draw_loop(PhiloxStream& draws, std::uint32_t kept_contents) noexcept {
        Loop loop{};
        for (net::NetName& name : loop.form.process_names)
            name = net::NetName{"process"};
        std::uint32_t next = 0;
        for (std::uint32_t channel = 0; channel < Channels; ++channel) {
            net::NetChannel& form = loop.form.channels[channel];
            form.name = net::NetName{"channel"};
            bool const is_cell = channel == 0 || draws.next_word() % 4 == 0;
            if (is_cell) loop.kept.of[channel] = kept_contents;
            form.capacity = is_cell || draws.next_word() % 4 != 0 ? kNoLimit : 0;
            std::uint32_t const sender = draws.next_word() % Processes;
            std::uint32_t const receiver = (sender + 1 + draws.next_word() % (Processes - 1)) % Processes;
            for (std::uint32_t step = 0; step < Steps; ++step) {
                loop.form.actions[next++] = net::Action{
                    .process = net::ProcessId{sender}, .channel = net::ChannelId{channel}, .move = net::Move::Send};
                loop.form.actions[next++] = net::Action{.process = net::ProcessId{receiver},
                                                        .channel = net::ChannelId{channel},
                                                        .move = net::Move::Receive};
            }
        }
        return loop;
    }

    // Draws the order of the actions of one period.
    [[nodiscard]] static System draw_period(PhiloxStream& draws, Loop const& loop) noexcept {
        System period = loop.form;
        for (std::uint32_t left = actions; left > 1; --left) {
            std::uint32_t const other = draws.next_word() % left;
            net::Action const moved = period.actions[left - 1];
            period.actions[left - 1] = period.actions[other];
            period.actions[other] = moved;
        }
        return period;
    }

    // True when a run of the periods, one after the other, loses a content.  Complexity: the product of the
    // actions of the processes, times the processes and the channels.
    template <std::size_t Periods>
    [[nodiscard]] static bool loses_a_content(::fixy::FixedArray<System, Periods> const& periods,
                                              Kept const& kept) noexcept {
        constexpr std::size_t length = Periods * actions;
        constexpr std::size_t most_states = 4096;
        // The actions of each process, and the contents that it added to each channel before each of them.
        ::fixy::FixedArray<net::Action, Processes * length> program{};
        ::fixy::FixedArray<std::int32_t, Processes*(length + 1) * Channels> added{};
        ::fixy::FixedArray<std::size_t, Processes> count{};
        for (System const& period : periods) {
            for (net::Action const& act : period.actions) {
                auto const process = static_cast<std::size_t>(act.process);
                std::size_t const place = at(count, process);
                put(program, process * length + place, act);
                for (std::size_t channel = 0; channel < Channels; ++channel) {
                    std::int32_t value = at(added, (process * (length + 1) + place) * Channels + channel);
                    if (channel == static_cast<std::size_t>(act.channel)) value += act.move == net::Move::Send ? 1 : -1;
                    put(added, (process * (length + 1) + place + 1) * Channels + channel, value);
                }
                put(count, process, place + 1);
            }
        }
        // A state is the place of each process in its actions, as one number.  Each step adds to it, so one
        // pass in the order of the numbers meets each state after the states before it.
        ::fixy::FixedArray<std::size_t, Processes> weight{};
        std::size_t states = 1;
        for (std::size_t process = 0; process < Processes; ++process) {
            put(weight, process, states);
            states *= at(count, process) + 1;
        }
        CRUCIBLE_TEST_ASSERT(kTest, states <= most_states);
        ::fixy::FixedArray<bool, most_states> is_reached{};
        put(is_reached, 0, true);
        for (std::size_t state = 0; state < states; ++state) {
            if (!at(is_reached, state)) continue;
            auto const place_of = [&](std::size_t process) noexcept {
                return state / at(weight, process) % (at(count, process) + 1);
            };
            for (std::size_t process = 0; process < Processes; ++process) {
                std::size_t const place = place_of(process);
                if (place == at(count, process)) continue;
                net::Action const act = at(program, process * length + place);
                auto const channel = static_cast<std::size_t>(act.channel);
                std::int32_t held = 0;
                for (std::size_t other = 0; other < Processes; ++other)
                    held += at(added, (other * (length + 1) + place_of(other)) * Channels + channel);
                bool const is_send = act.move == net::Move::Send;
                if (periods.at(::fixy::index<0>()).channels[channel].capacity == 0) {
                    // The two sides of a rendezvous step together, and the sender stands for both.
                    if (!is_send) continue;
                    for (std::size_t other = 0; other < Processes; ++other) {
                        std::size_t const peer_place = place_of(other);
                        if (other == process || peer_place == at(count, other)) continue;
                        net::Action const peer = at(program, other * length + peer_place);
                        if (peer.channel == act.channel && peer.move == net::Move::Receive)
                            put(is_reached, state + at(weight, process) + at(weight, other), true);
                    }
                    continue;
                }
                if (!is_send && held == 0) continue;
                std::int32_t const room =
                    ::fixy::narrow<std::int32_t>(kept.of[channel]).expect("a cell of the test keeps few contents");
                if (is_send && room != 0 && held >= room) return true;
                put(is_reached, state + at(weight, process), true);
            }
        }
        return false;
    }

    // The maps of an arm to another arm with the same processes and channels.  Each channel keeps its place.
    [[nodiscard]] static Maps map_same_places() noexcept {
        Maps maps{};
        for (std::uint32_t process = 0; process < Processes; ++process)
            maps.process_to[process] = process;
        for (std::uint32_t channel = 0; channel < Channels; ++channel)
            maps.channel_to[channel] = channel;
        return maps;
    }
};

// The count of the drawn systems that were live, and of the ones where a run loses a content.
struct Tally {
    std::uint32_t live = 0;
    std::uint32_t losing = 0;
    std::uint32_t refused = 0;
};

// Each test needs systems of the two kinds, so a check that always gives one answer fails it.
void expect_both_kinds(::fixy::TextView name, Tally tally) noexcept {
    ::fixy::report(::fixy::Sink::Out, "  {}: {} live systems, a run loses a content in {}, the check refuses {}\n",
                   name, tally.live, tally.losing, tally.refused);
    CRUCIBLE_TEST_ASSERT(kTest, tally.losing > 50 && tally.live - tally.losing > 50);
}

template <class Form>
void match_one_loop(std::uint32_t systems, std::uint64_t seed) noexcept {
    PhiloxStream draws{seed};
    Tally tally{};
    for (std::uint32_t drawn = 0; drawn < systems; ++drawn) {
        auto const loop = Form::draw_loop(draws, 1);
        auto const period = Form::draw_period(draws, loop);
        if (net::find_liveness_fault(period).is_fault()) continue;
        ++tally.live;
        bool const is_refused = net::find_replaced_send(period, loop.kept).is_found;
        bool const does_lose = Form::template loses_a_content<3>({period, period, period}, loop.kept);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused == does_lose);
        tally.losing += does_lose ? 1 : 0;
        tally.refused += is_refused ? 1 : 0;
    }
    expect_both_kinds("one loop", tally);
}

template <class Form>
void match_two_arms(std::uint32_t systems, std::uint64_t seed) noexcept {
    PhiloxStream draws{seed};
    Tally tally{};
    auto const maps = Form::map_same_places();
    for (std::uint32_t drawn = 0; drawn < systems; ++drawn) {
        auto const loop = Form::draw_loop(draws, 1);
        auto const first = Form::draw_period(draws, loop);
        auto const second = Form::draw_period(draws, loop);
        if (net::find_liveness_fault(first).is_fault() || net::find_liveness_fault(second).is_fault()) continue;
        ++tally.live;
        bool const is_refused = net::find_replaced_send(first, loop.kept).is_found
                             || net::find_replaced_send(second, loop.kept).is_found
                             || net::find_replaced_send(first, second, loop.kept, maps).is_found
                             || net::find_replaced_send(second, first, loop.kept, maps).is_found;
        bool const does_lose = Form::template loses_a_content<2>({first, first}, loop.kept)
                            || Form::template loses_a_content<2>({first, second}, loop.kept)
                            || Form::template loses_a_content<2>({second, first}, loop.kept)
                            || Form::template loses_a_content<2>({second, second}, loop.kept);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused == does_lose);
        tally.losing += does_lose ? 1 : 0;
        tally.refused += is_refused ? 1 : 0;
    }
    expect_both_kinds("two arms", tally);
}

template <class Form>
void refuse_no_less(std::uint32_t systems, std::uint64_t seed) noexcept {
    PhiloxStream draws{seed};
    Tally tally{};
    for (std::uint32_t drawn = 0; drawn < systems; ++drawn) {
        auto const loop = Form::draw_loop(draws, 2);
        auto const period = Form::draw_period(draws, loop);
        if (net::find_liveness_fault(period).is_fault()) continue;
        ++tally.live;
        bool const is_refused = net::find_replaced_send(period, loop.kept).is_found;
        bool const does_lose = Form::template loses_a_content<4>({period, period, period, period}, loop.kept);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused || !does_lose);
        tally.losing += does_lose ? 1 : 0;
        tally.refused += is_refused ? 1 : 0;
    }
    expect_both_kinds("cells of two contents", tally);
}

}  // namespace

int main() {
    match_one_loop<Shape<2, 2, 1>>(3000, 0x5E0D0001u);
    match_one_loop<Shape<2, 3, 1>>(3000, 0x5E0D0002u);
    match_one_loop<Shape<3, 3, 1>>(3000, 0x5E0D0003u);
    match_one_loop<Shape<2, 2, 2>>(3000, 0x5E0D0004u);
    match_one_loop<Shape<3, 4, 1>>(3000, 0x5E0D0005u);
    match_two_arms<Shape<2, 3, 1>>(3000, 0x5E0D0006u);
    match_two_arms<Shape<3, 3, 1>>(3000, 0x5E0D0007u);
    match_two_arms<Shape<2, 4, 1>>(3000, 0x5E0D0008u);
    refuse_no_less<Shape<2, 3, 1>>(3000, 0x5E0D0009u);
    refuse_no_less<Shape<2, 2, 2>>(3000, 0x5E0D000Au);
    ::fixy::check::pass(kTest, "test_algebra_net_send_order: all tests passed\n");
    return 0;
}
