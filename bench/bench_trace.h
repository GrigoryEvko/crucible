#pragma once

// The metadata of a recorded trace, for the benches that run build_trace on
// a .crtrace file.

#include <crucible/MetaLog.h>
#include <crucible/TraceLoader.h>

#include "../test/trace_rig.h"

#include <cstdint>

namespace bench {

// Empties the metadata log and appends the metas of each op of the trace, in
// the order of the ops.  An op with no metas, or with metas past the end of
// LoadedTrace::metas, appends nothing.  build_trace reads the metas at the
// metadata starts of the rows of LoadedTrace::ops, so the function ignores
// the index that each append returns.  O(number of metas).
inline void refill_meta_log(crucible::test::OpenLog& meta_log, const crucible::LoadedTrace& trace) noexcept {
    meta_log.reset();
    uint32_t cursor = 0;
    for (const crucible::TraceRing::Entry& entry : trace.ops.view().column(::fixy::index<0>())) {
        const uint16_t meta_count = static_cast<uint16_t>(entry.num_inputs + entry.num_outputs);
        if (meta_count > 0 && cursor + meta_count <= trace.num_metas) {
            (void)meta_log.try_append(crucible::mint_checked_meta_run(
                trace.metas.view().window(cursor, meta_count).expect("the run of the op fits the metas")));
            cursor += meta_count;
        }
    }
}

}  // namespace bench
