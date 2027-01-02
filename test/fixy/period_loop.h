#pragma once

// A loop of two processes that stops when its channel has too little room (the loop of
// fixy/concurrent/StageNet.h).
//
// The sender pushes some items into a channel, and then it signals on a wire of one cell.  The
// receiver takes some of the items first, waits for the signal, and then takes the rest.  A period
// with more items than room stops: the sender waits for a place, and the receiver waits for the
// signal.
//
// test_loop_room.cpp runs such periods on real channels.  Each fixture neg_stage_loop_counts_*
// checks a period of one item more than the longest one that the proof admits.  The fixture
// neg_stage_loop_states_no_room checks a channel that states no sure room.

#include <fixy/Core.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/StageNet.h>
#include <foundation/algebra/net/Net.h>

#include <cstddef>
#include <utility>

namespace period_loop {

namespace cc = ::fixy::concurrent;
namespace net = ::foundation::algebra::net;

// The names of the two processes.
struct SenderName {
    static constexpr net::NetName process_name{"sender"};
};
struct ReceiverName {
    static constexpr net::NetName process_name{"receiver"};
};
// The signal: one cell, whose consumer gives its place back at each pop.
struct SignalCell {
    static constexpr std::size_t channel_capacity = 1;
    static constexpr std::size_t sure_room = channel_capacity;
};

// One end for each index of a pack.
template <class End, std::size_t>
using end_at = End;

template <class Channel, class First, class Rest>
struct loop_of;
template <class Channel, std::size_t... First, std::size_t... Rest>
struct loop_of<Channel, std::index_sequence<First...>, std::index_sequence<Rest...>> {
    using type = cc::StageLoop<cc::LoopProcess<SenderName, end_at<cc::SendsOn<Channel>, First>...,
                                               end_at<cc::SendsOn<Channel>, Rest>..., cc::SendsOn<SignalCell>>,
                               cc::LoopProcess<ReceiverName, end_at<cc::ReceivesOn<Channel>, First>...,
                                               cc::ReceivesOn<SignalCell>, end_at<cc::ReceivesOn<Channel>, Rest>...>>;
};

// The loop whose receiver takes First items before it waits for the signal, and Rest items after it.
template <class Channel, std::size_t First, std::size_t Rest>
using Loop = typename loop_of<Channel, std::make_index_sequence<First>, std::make_index_sequence<Rest>>::type;

// A channel that states eight places and no sure room, and the same channel with its sure room.
struct EightPlaces {
    static constexpr std::size_t channel_capacity = 8;
};
struct EightSurePlaces {
    static constexpr std::size_t channel_capacity = 8;
    static constexpr std::size_t sure_room = channel_capacity;
};

// A flag, whose store waits for nothing and replaces a signal that nobody took.
struct FlagName {};
using Flag = cc::LoopCell<FlagName, ::fixy::Atomic<bool>>;

// The loop over a flag whose sender waits for an answer, so the receiver takes each signal before the
// next one.
struct AnswerName {};
using Answer = cc::LoopCell<AnswerName, ::fixy::Atomic<bool>>;
using AnsweredLoop = cc::StageLoop<cc::LoopProcess<SenderName, cc::SendsOn<Flag>, cc::ReceivesOn<Answer>>,
                                   cc::LoopProcess<ReceiverName, cc::ReceivesOn<Flag>, cc::SendsOn<Answer>>>;

// The same answered loop with a second sender, which sets the flag in the same period.
struct SecondSenderName {
    static constexpr net::NetName process_name{"second sender"};
};
using TwoSenderLoop =
    cc::StageLoop<cc::LoopProcess<SenderName, cc::SendsOn<Flag>, cc::ReceivesOn<Answer>>,
                  cc::LoopProcess<SecondSenderName, cc::SendsOn<Flag>>,
                  cc::LoopProcess<ReceiverName, cc::ReceivesOn<Flag>, cc::SendsOn<Answer>, cc::ReceivesOn<Flag>>>;

// A ring of Lanes lanes of Cells cells, which states its facts.
struct RingOwner {};
template <std::size_t Lanes, std::size_t Cells>
using Ring = cc::LaneRing<int, Cells, cc::LaneCount{Lanes}, RingOwner>;

}  // namespace period_loop
