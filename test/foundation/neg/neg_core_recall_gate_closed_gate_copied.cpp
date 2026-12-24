// A closed gate holds the one right to the last step of a recall.  A copy would open the
// gate two times, the second time beside a different recall.

#include <foundation/core/RecallGate.h>

int main() {
    ::foundation::core::RecallGate<> gate{};
    auto const closed = gate.try_close().expect("no other recall runs");
    auto const copied = closed;
    static_cast<void>(copied);
    return 0;
}
