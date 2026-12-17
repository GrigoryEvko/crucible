// Negative compile test.  This file must fail to compile.
//
// The facts of the host differ from host to host, and a load on another
// thread can end between two reads.  So a read of the facts takes the bare
// tag of Nondet, and a read with no tag has no candidate.
//
// Expected diagnostic: no candidate of host_facts with no argument.

#include <fixy/concurrent/ParallelismRule.h>

int main() {
    ::fixy::concurrent::HostFacts const facts = ::fixy::concurrent::ParallelismRule::host_facts();
    return facts.process_cpus == 0 ? 1 : 0;
}
