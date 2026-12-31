// The hooks of a fork for the registration tables of the process (the fork of
// crucible/RegistrationSeal.h), and the two waits of the seal of a table.
//
// The prepare hook takes the global schema table, the late schema table and the kernel
// table, in that order.  The parent hook and the child hook give them back.  A new table of
// the process that takes registrations gets a line in the two functions below.

#include <crucible/CKernel.h>
#include <crucible/RegistrationSeal.h>
#include <crucible/SchemaTable.h>

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/os/Fork.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace crucible {

namespace detail {

// One after the first start step registered the hooks.  The word is one for the process: two
// shared libraries with these hooks would hold a table two times, and the second hold would
// wait for the first one.
CRUCIBLE_PROCESS_WIDE inline constinit ::fixy::Atomic<std::uint32_t> table_hooks_word{0U};

}  // namespace detail

void TableForkHooks::hold_tables_() noexcept {
    TableForkKey const key{};
    global_schema_table().hold_for_fork(key);
    late_schema_table().hold_for_fork(key);
    global_ckernel_table().value()->hold_for_fork(key);
}

void TableForkHooks::give_tables_() noexcept {
    TableForkKey const key{};
    global_ckernel_table().value()->give_after_fork(key);
    late_schema_table().give_after_fork(key);
    global_schema_table().give_after_fork(key);
}

// Each library that holds this file runs the step, and the exchange gives the registration to
// the first one.
void TableForkHooks::register_at_start_() noexcept {
    if (detail::table_hooks_word.exchange_acq_rel(1U) != 0) return;
    ::foundation::os::register_fork_hooks(
        ::foundation::os::ForkHooks{.prepare = &hold_tables_, .parent = &give_tables_, .child = &give_tables_})
        .expect("the C library registers the fork handlers of the registration tables");
}

namespace {

// The answer of a waiter for its outbox before it sleeps.  The holder is another thread, and it
// waits for no block of this one.
[[nodiscard]] ::foundation::os::KeepsOutbox keep_outbox() noexcept {
    return ::foundation::os::KeepsOutbox{
        "one short registration or one fork ends the wait, and the prepare hook of a fork has no context"};
}

}  // namespace

RegistrationSeal::Phase RegistrationSeal::swap_after_the_holder_(Phase next) noexcept {
    for (;;) {
        Phase const observed = phase_.swap_from<Phase::Open>(next);
        if (observed == Phase::Open || observed == Phase::Sealed) return observed;
        ::foundation::os::wait_until_ended(phase_, ::foundation::os::DozeSpin{}, keep_outbox);
    }
}

void RegistrationSeal::wait_for_the_fork_() noexcept {
    ::foundation::os::wait_while<Phase::HeldByFork>(phase_, ::foundation::os::DozeSpin{}, keep_outbox);
}

}  // namespace crucible
