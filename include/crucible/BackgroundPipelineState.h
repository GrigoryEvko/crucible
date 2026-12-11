#pragma once

// The data of the pipeline of a BackgroundThread.
//
//   detail::BackgroundPipelineState   the data members of the pipeline
//
// src/BackgroundThread.cpp defines the stage functions and the channel types
// of the pipeline, so no other translation unit compiles them.  Its data
// lives here, so each unit that includes crucible/BackgroundThread.h sees a
// complete type.  The check of the statement of synchronized{} of
// BackgroundThread then reads the data of the pipeline as it reads each other
// plain private part (the plain state of a synchronized class of
// foundation/Transfer.h).

namespace crucible::detail {

// The data of the pipeline.  Only the start of the BackgroundThread, on the
// thread that owns it, reads and writes it.
struct BackgroundPipelineState {
    // True after the first start.
    bool has_started = false;
};

}  // namespace crucible::detail
