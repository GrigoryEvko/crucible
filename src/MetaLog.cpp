// The step of the producer into the next segment of the two buffers of the metadata log
// (crucible/MetaLog.h).  A producer takes it one time for each segment, so its code is here, and
// each unit that records an op holds only the call.

#include <crucible/LogRows.h>
#include <crucible/MetaLog.h>

namespace crucible::detail {

void enter_next_turn(MetaRecordRows& rows, MetaRecordRows::Cursor& cursor) noexcept { rows.enter(cursor); }

void enter_next_turn(MetaTailRows& rows, MetaTailRows::Cursor& cursor) noexcept { rows.enter(cursor); }

}  // namespace crucible::detail
