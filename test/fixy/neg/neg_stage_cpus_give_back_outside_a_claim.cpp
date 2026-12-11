// Only the end of a claim of the CPUs of a run gives a CPU back to the table,
// and a claim holds only the CPUs that it claimed.  The give-back of the table
// is private, so no code gives back a CPU that it did not claim, or a CPU two
// times.

#include <fixy/concurrent/StageCpus.h>

namespace {

[[maybe_unused]] void attempt() {
    ::fixy::concurrent::StageCpuClaims claims{};
    claims.give_back_(::foundation::algebra::lattices::CpuIndex{3});
}

}  // namespace

int main() { return 0; }
