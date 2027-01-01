// The step of the producer into the next segment of the two buffers of the metadata log
// (crucible/MetaLog.h).  A producer takes it one time for each segment, so its code is here, and
// each unit that records an op holds only the call.

#include <crucible/LogRows.h>
#include <crucible/MetaLog.h>

namespace crucible::detail {

// The stage that gives the segments back asks for the CPU of the producer (MetaLog::producer_cpu).  The
// note after the records stands for the tails too.
void enter_next_turn(MetaRecordRows& rows, MetaRecordRows::Cursor& cursor) noexcept {
    rows.enter(cursor);
    rows.note_writer_cpu();
}

void enter_next_turn(MetaTailRows& rows, MetaTailRows::Cursor& cursor) noexcept { rows.enter(cursor); }

}  // namespace crucible::detail
