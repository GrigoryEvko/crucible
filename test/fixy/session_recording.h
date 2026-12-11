#pragma once

// The shared part of test_session_recording: the roles of the events,
// the queues, the transports, and the checks that
// test_session_recording_decorators.cpp holds.

#include <fixy/session/Delegate.h>
#include <fixy/session/Projection.h>
#include <fixy/session/Recording.h>

#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <optional>

namespace test_session_recording_types {

namespace s = ::fixy::session;

inline int fail(const char* what) {
    std::fprintf(stderr, "test_session_recording: %s\n", what);
    return 1;
}

// The context of each session of the test.  No payload here carries an
// effect row, so the background context admits every protocol.
using BgCtx = ::foundation::effects::detail::ctx_witnesses::BgWitness;
[[nodiscard]] inline BgCtx bg_ctx() noexcept { return BgCtx{::foundation::effects::testing::bg()}; }

// The allocation capability of the test, which the writer of each log takes.
[[nodiscard]] inline ::foundation::effects::Alloc test_alloc() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

inline constexpr s::RoleTagId kSelf{11};
inline constexpr s::RoleTagId kPeer{22};

// ── The wire ────────────────────────────────────────────────────────

struct Mailbox {
    std::deque<std::uint64_t> slots;
};

struct Port {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    Mailbox* in = nullptr;
    Mailbox* out = nullptr;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// A write tries, and the queue has no bound, so each try takes the value.
// A read polls: the slot when one is queued, and no value otherwise.
inline constexpr auto push_label = [](Port& port, s::LabelWord label) noexcept {
    port.out->slots.push_back(std::to_underlying(label));
    return true;
};
inline constexpr auto push_int = [](Port& port, int& value) noexcept {
    port.out->slots.push_back(static_cast<std::uint64_t>(value));
    return true;
};
inline constexpr auto pop_slot = [](Port& port) noexcept -> ::fixy::Option<std::uint64_t> {
    if (port.in->slots.empty()) return ::fixy::none;
    const std::uint64_t slot = port.in->slots.front();
    port.in->slots.pop_front();
    return ::fixy::some(slot);
};
inline constexpr auto pop_label = [](Port& port) noexcept -> ::fixy::Option<s::LabelWord> {
    return pop_slot(port).match([](std::uint64_t slot) noexcept { return ::fixy::some(s::LabelWord{slot}); },
                                []() noexcept { return ::fixy::Option<s::LabelWord>{}; });
};
inline constexpr auto pop_int = [](Port& port) noexcept -> ::fixy::Option<int> {
    return pop_slot(port).match([](std::uint64_t slot) noexcept { return ::fixy::some(static_cast<int>(slot)); },
                                []() noexcept { return ::fixy::Option<int>{}; });
};

// The roles and the labels of a keyed choice.
struct Carol {};
struct Yes {};
struct No {};

// test_session_recording_decorators.cpp: the recorder outside a crash
// transport and outside a checkpoint session.  Each returns 0 when its
// claims hold.
int check_crash_recording();
int check_checkpoint_recording();
int check_pinned_roll_recording();
int check_keyed_checkpoint();

// The region of the token that the check of a fresh brand moves.  Each unit
// of the test mints a root of the region at a site of its own, so each unit
// holds a brand of its own.  The region carries no effect.
struct RecordedRegion {
    using permission_row = ::foundation::effects::Row<>;
};

// The schema hash that the recorder gives a marker of the region, with the
// brand of a root site of test_session_recording_decorators.cpp.
s::SchemaHash schema_of_a_marker_of_the_second_unit();

}  // namespace test_session_recording_types
