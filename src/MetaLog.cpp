// Two steps of the metadata log (crucible/MetaLog.h) that run one time for each segment or less, so
// each unit that uses the log holds only their calls: the step of the producer into the next segment of
// the two buffers, and the step of the provisioner to the memory node of the producer.

#include <crucible/LogRows.h>
#include <crucible/MetaLog.h>
#include <fixy/Core.h>
#include <foundation/os/NumaNode.h>

namespace crucible::detail {

// The stage that gives the segments back asks for the CPU and for the memory node of the producer
// (MetaLog::producer_cpu, MetaLog::provision_step).  The note after the records stands for the tails too.
void enter_next_turn(MetaRecordRows& rows, MetaRecordRows::Cursor& cursor) noexcept {
    rows.enter(cursor);
    rows.note_writer();
}

void enter_next_turn(MetaTailRows& rows, MetaTailRows::Cursor& cursor) noexcept { rows.enter(cursor); }

}  // namespace crucible::detail

namespace crucible {

void MetaLog::follow_producer_(MetaIndex tail) noexcept {
    for (::foundation::os::NumaNodeId const home : records_.writer_home(tail.raw())) {
        records_.bind_to(home);
        tails_.bind_to(home);
    }
}

}  // namespace crucible
