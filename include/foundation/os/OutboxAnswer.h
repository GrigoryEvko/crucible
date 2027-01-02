#pragma once

// The answer of a thread for its outbox before a sleep.
//
//   KeepsOutbox{reason}              the thread keeps its open envelopes, for a reason
//   OutboxAnswer<Outbox>             an answer: the proof of a flush, or such a reason
//   AnswersForTheOutbox<BeforeSleep> a body that gives an answer
//
// A thread that sleeps posts the open envelopes of its heap first, so no block of
// another heap waits in its outbox while it sleeps (foundation/alloc/Outbox.h).  So each
// door of the base that sleeps takes a body that gives the answer, and it calls the body
// before each sleep.  The type of the answer decides: a body that gives nothing fits no
// door, so no caller forgets the outbox.
//
// A flush with no open envelope costs one call and some loads, and the shortest sleep of
// the base takes 50 microseconds.  So a door calls the body before each sleep, and not
// only before the first one.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Linear.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/StaticText.h>

#include <concepts>
#include <type_traits>

namespace foundation::os {

// The reason why a thread sleeps with open envelopes in its outbox.
struct KeepsOutbox final {
    ::foundation::core::StaticText reason;
};

// What a thread did with its outbox before its sleep.
template <class Outbox>
concept OutboxAnswer = std::same_as<Outbox, ::foundation::alloc::OutboxFlushed> || std::same_as<Outbox, KeepsOutbox>;

// A body that answers for the outbox of its thread before a sleep.  The wait calls it
// before each sleep, so it holds no linear value by value (LentCall of
// foundation/Linear.h).  A wait can give a copy of it to a cold function, so the copy
// throws nothing.  A function goes there as its address.
template <class BeforeSleep>
concept AnswersForTheOutbox =
    ::foundation::linear::LentNothrowCall<BeforeSleep const&>
    && std::is_nothrow_copy_constructible_v<std::decay_t<BeforeSleep>> && requires(BeforeSleep const& before_sleep) {
           { before_sleep() } noexcept -> OutboxAnswer;
       };

}  // namespace foundation::os
