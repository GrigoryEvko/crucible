// A step of a doze can sleep, and the thread posts its outbox before a sleep or says why it
// keeps its open envelopes.
//
// Violation: the body of the second doze gives nothing, so nobody knows that the blocks of
// other heaps wait in the outbox while the thread sleeps.
//
// The first doze gives a reason, and it is the correct twin, which compiles.
//
// Expected diagnostic: no step takes the body, because AnswersForTheOutbox of
// foundation/os/OutboxAnswer.h refuses it.

#include <foundation/os/WaitEngine.h>

int main() {
    namespace os = ::foundation::os;
    os::Doze says_why{};
    static_cast<void>(says_why.step([]() noexcept { return os::KeepsOutbox{"this thread frees nothing"}; }));
    os::Doze says_nothing{};
    static_cast<void>(says_nothing.step([]() noexcept {}));
    return 0;
}
