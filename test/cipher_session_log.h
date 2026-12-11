#pragma once

// A persisted session log for the tests of the Cipher: one numbered session
// that ticks, recorded by a recorder that hashes by number.  Each tick is one
// Select event, so a log of count ticks holds the steps 1 to count, and a
// window of the log is one batch of consecutive steps.

#include <fixy/Ctx.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Recording.h>
#include <foundation/reflect/StableNumber.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace cipher_session_log {

namespace s = ::fixy::session;

struct[[= ::foundation::reflect::stable_number{1}]] Tick {};
struct[[= ::foundation::reflect::stable_number{2}]] Halt {};

// The protocol of the session: a tick goes on, and a halt ends it.
using Ticker =
    s::Loop<s::Select<s::Send<s::Labelled<Tick, void>, s::Continue>, s::Send<s::Labelled<Halt, void>, s::End>>>;

// The carrier of the session: it keeps the last word that the session wrote.
struct Wire {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    std::uint64_t written = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

inline constexpr auto write_word = [](Wire& own, s::LabelWord word) noexcept {
    own.written = static_cast<std::uint64_t>(word);
    return true;
};

// The session tag of the log of the tests.
inline constexpr s::SessionTagId kSession{0x5E55};

// Records count ticks and then a halt into the log, so the log holds the
// Select events of the steps 1 to count + 1 and the Close event after them.
// Complexity: linear in count.
template <typename Ctx>
void record_ticks(Ctx const& ctx, ::foundation::core::Alloc allocation, s::PersistedSessionEventLog& log,
                  std::size_t count) {
    auto recorded = s::mint_recorded_session(s::mint_session<Ticker>(ctx, Wire{}),
                                             s::mint_persisted_session_event_writer(allocation, log), s::RoleTagId{1},
                                             s::RoleTagId{2});
    for (std::size_t tick = 0; tick < count; ++tick) {
        recorded = std::move(recorded).template select<0>(write_word);
    }
    static_cast<void>(std::move(recorded).template select<1>(write_word).close());
}

// The persisted log of a test of test_cipher.cpp: one numbered session of 40
// ticks, so the log holds the steps 1 to 41 and its close.  The body is in
// test_cipher_ticks.cpp, so the recorder does not grow the unit of the tests.
void record_test_ticks(s::PersistedSessionEventLog& log);

}  // namespace cipher_session_log
