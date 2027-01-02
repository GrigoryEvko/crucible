// The compile-time checks of foundation/os/OutboxAnswer.h.

#include <foundation/os/OutboxAnswer.h>

namespace foundation::os::detail::outbox_answer_checks {

// An answer is the proof of a flush or a reason, and nothing else.
static_assert(OutboxAnswer<::foundation::alloc::OutboxFlushed> && OutboxAnswer<KeepsOutbox>);
static_assert(!OutboxAnswer<void> && !OutboxAnswer<bool> && !OutboxAnswer<KeepsOutbox const&>);

// The body of a wait gives one of the two with no throw, and a wait calls it many times.
template <class Given>
struct Gives final {
    Given operator()() const noexcept;
};
struct MayThrow final {
    KeepsOutbox operator()() const;
};
struct ChangesItself final {
    KeepsOutbox operator()() noexcept;
};
static_assert(AnswersForTheOutbox<Gives<::foundation::alloc::OutboxFlushed>>
              && AnswersForTheOutbox<Gives<KeepsOutbox>>);
static_assert(!AnswersForTheOutbox<Gives<void>> && !AnswersForTheOutbox<Gives<bool>>);
static_assert(!AnswersForTheOutbox<MayThrow> && !AnswersForTheOutbox<ChangesItself> && !AnswersForTheOutbox<int>);

// A plain function is a body too, and a body whose copy can throw is none.
struct CopyMayThrow final {
    CopyMayThrow(CopyMayThrow const&) noexcept(false);
    KeepsOutbox operator()() const noexcept;
};
static_assert(AnswersForTheOutbox<KeepsOutbox() noexcept> && !AnswersForTheOutbox<KeepsOutbox()>);
static_assert(!AnswersForTheOutbox<CopyMayThrow>);

}  // namespace foundation::os::detail::outbox_answer_checks
