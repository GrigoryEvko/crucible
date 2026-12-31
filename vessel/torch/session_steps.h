#pragma once

// The order of the steps of a session of a Vigil (CrucibleSession of
// vessel_api.h), apart from the code that does each step.  The entries
// crucible_dispatch_open_session and crucible_dispatch_close_session of
// crucible_fallback.cpp give the steps of the two libraries, and
// test_vessel_session_steps gives steps that fail at each step in turn.
//
// The open reads the eager word of the thread, creates the Vigil, and sets
// the TLS mode RECORD and the TLS context (the option RECORD).  When a step
// does not give LIVE, the open undoes each step before it in the reverse
// order, so a failed open leaves no live Vigil and no TLS state.  The open
// ran each of these steps on this thread just before, so an undo can fail
// only through a defect, and such a defect ends the process: a failed undo
// would leave a live Vigil with no owner.
//
// The last step gives the wish of the configuration for the memory of the CPU
// tensors to the process (tensor_memory.h), and it cannot fail.  A failed open
// does not reach it, so such an open decides nothing for the process.  The
// thread holds its Vigil in this step, and the create refuses each other thread
// while a Vigil has a holder (vigil_handles.h).  So no two opens run it at the
// same time.
//
// The close clears the TLS state and ends the Vigil.  It writes the handle 0
// after the end of the Vigil.  So a second close, after a close that stopped
// at the end, does only the step that is left.
//
// The create takes the block, and it gives the record of the configuration
// of the block to the library, which refuses a null record and a record
// that breaks its rule (CrucibleConfiguration of vessel_api.h).
//
// Steps is a type with these members, each noexcept, and each status a
// CRUCIBLE_HANDLE_* code:
//   uint32_t read_eager_numerics(uint32_t& eager)
//   uint32_t create(uint32_t eager, const CrucibleSession& session, CrucibleHandle& handle)
//   uint32_t set_record_mode()
//   uint32_t set_context(CrucibleHandle handle)
//   void     settle_tensor_memory(uint32_t wanted)
//   void     clear_tls()
//   uint32_t destroy(CrucibleHandle handle)

#include "vessel_api.h"

#include <foundation/Platform.h>

#include <cstdint>

namespace crucible::vessel {

// The option bits that a session names.
inline constexpr uint8_t kSessionOptions = CRUCIBLE_SESSION_OPTION_RECORD;

// True when the block of a session has only named option bits and a pad word
// of zero.
[[nodiscard]] constexpr bool is_session_block(const CrucibleSession& session) noexcept {
    return (session.options & ~kSessionOptions) == 0 && session.pad0 == 0;
}

// True when the options of the session hold the bit option.
[[nodiscard]] constexpr bool has_session_option(const CrucibleSession& session, uint8_t option) noexcept {
    return (session.options & option) != 0;
}

// The open of a session on the steps of Steps (the open above).  A block that
// breaks its rule gives REFUSED, and the open writes nothing.
template <class Steps>
[[nodiscard]] uint32_t open_session(Steps& steps, CrucibleSession& session) noexcept {
    if (!is_session_block(session)) return CRUCIBLE_HANDLE_REFUSED;
    const auto fail = [&session](uint8_t step, uint32_t status) noexcept {
        session.handle = 0;
        session.step = step;
        return status;
    };
    uint32_t eager = 0;
    const uint32_t eager_status = steps.read_eager_numerics(eager);
    if (eager_status != CRUCIBLE_HANDLE_LIVE) return fail(CRUCIBLE_SESSION_STEP_EAGER_NUMERICS, eager_status);
    CrucibleHandle handle = 0;
    const uint32_t create_status = steps.create(eager, session, handle);
    if (create_status != CRUCIBLE_HANDLE_LIVE) return fail(CRUCIBLE_SESSION_STEP_CREATE, create_status);

    const auto undo = [&steps, handle]() noexcept {
        steps.clear_tls();
        CRUCIBLE_FATAL_INVARIANT(steps.destroy(handle) == CRUCIBLE_HANDLE_LIVE);
    };
    if (has_session_option(session, CRUCIBLE_SESSION_OPTION_RECORD)) {
        const uint32_t mode_status = steps.set_record_mode();
        if (mode_status != CRUCIBLE_HANDLE_LIVE) {
            undo();
            return fail(CRUCIBLE_SESSION_STEP_TLS_MODE, mode_status);
        }
        const uint32_t context_status = steps.set_context(handle);
        if (context_status != CRUCIBLE_HANDLE_LIVE) {
            undo();
            return fail(CRUCIBLE_SESSION_STEP_TLS_CONTEXT, context_status);
        }
    }
    // The create checked the record of the configuration, so it is there.
    steps.settle_tensor_memory(session.configuration->tensor_memory);
    session.handle = handle;
    session.eager_numerics = eager;
    session.step = CRUCIBLE_SESSION_STEP_DONE;
    return CRUCIBLE_HANDLE_LIVE;
}

// The close of a session on the steps of Steps (the close above).  A block
// that breaks its rule gives REFUSED, and the close writes nothing.
template <class Steps>
[[nodiscard]] uint32_t close_session(Steps& steps, CrucibleSession& session) noexcept {
    if (!is_session_block(session)) return CRUCIBLE_HANDLE_REFUSED;
    if (has_session_option(session, CRUCIBLE_SESSION_OPTION_RECORD)) steps.clear_tls();
    if (session.handle != 0) {
        const uint32_t status = steps.destroy(session.handle);
        if (status != CRUCIBLE_HANDLE_LIVE) {
            session.step = CRUCIBLE_SESSION_STEP_DESTROY;
            return status;
        }
        session.handle = 0;
    }
    session.step = CRUCIBLE_SESSION_STEP_DONE;
    return CRUCIBLE_HANDLE_LIVE;
}

}  // namespace crucible::vessel
