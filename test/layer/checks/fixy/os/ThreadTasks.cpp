// The compile-time checks of fixy/os/ThreadTasks.h: the proof that a thread gives for its rights.

#include <fixy/os/ThreadTasks.h>

#include <fixy/Ctx.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/EndProof.h>
#include <foundation/core/Record.h>

namespace fixy::thread::thread_tasks_checks {

struct CheckBrand final {};
using ::foundation::EndProof;
using ::foundation::core::Record;
using In =
    concurrent::BroadcastOf<int, concurrent::LaneCells{8}, concurrent::LaneCount{2}>::channel<CheckBrand>::ConsumerEnd;
using Out =
    concurrent::MergeOf<int, concurrent::LaneCells{8}, concurrent::LaneCount{2}>::channel<CheckBrand>::ProducerEnd;

// A body that takes Right and gives Answer.
template <class Right, class Answer>
struct Gives final {
    template <class Ctx>
    Answer operator()(BesideIndex, Right, Ctx const&) const noexcept;
};
template <class Right, class Answer>
inline constexpr bool proves = BesideRightBody<Gives<Right, Answer>, Right, BgLoadCtx>;

// One right needs its own proof.
static_assert(ThreadRight<In> && proves<In, EndProof<In>> && !proves<In, EndProof<Out>> && !proves<In, void>);

// A Record of rights is a right, and it needs the proof of each part in the order of the parts.
using Both = Record<In, Out>;
static_assert(ThreadRight<Both> && proves<Both, Record<EndProof<In>, EndProof<Out>>>);
static_assert(!proves<Both, EndProof<In>> && !proves<Both, Record<EndProof<In>>> && !proves<Both, EndProof<Both>>);
static_assert(!proves<Both, Record<EndProof<In>, EndProof<In>>> && !proves<Both, Record<EndProof<Out>, EndProof<In>>>);

// A Record inside a Record keeps its form.
using Nested = Record<Both, In>;
static_assert(ThreadRight<Nested> && proves<Nested, Record<Record<EndProof<In>, EndProof<Out>>, EndProof<In>>>);
static_assert(!proves<Nested, Record<EndProof<In>, EndProof<Out>, EndProof<In>>>);

}  // namespace fixy::thread::thread_tasks_checks
