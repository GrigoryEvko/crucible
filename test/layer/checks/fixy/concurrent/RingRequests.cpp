// The compile-time checks of fixy/concurrent/RingRequests.h.

#include <fixy/concurrent/RingRequests.h>

#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::ring_request_checks {

namespace eff = ::foundation::effects;
namespace io = ::fixy::io;
namespace os = ::fixy::os;

inline constexpr std::uint32_t both_flags = io::detail::ring_setup_single_issuer | io::detail::ring_setup_defer_taskrun;
inline constexpr io::RingShape shape{.sq_entries = 8, .cq_entries = 16, .flag_bits = both_flags};

struct CheckBrand final {};
struct OtherBrand final {};
using Requests = RingRequests<shape, CheckBrand>;
using Cell = CompletionCell<SpinFor<10_us>, io::TransferEnd, CheckBrand>;
using Bytes = ::foundation::core::HeapArray<std::byte>;
using Request = Requests::Request<Cell, Bytes>;
using WaitCtx = ::fixy::TestRunnerCtx;

// The thread of the ring collects, so the ring has the two flags and no thread of the kernel (the thread of
// a ring).
static_assert(RequestRing<shape>);
static_assert(!RequestRing<io::RingShape{8, 16, 0}>
              && !RequestRing<io::RingShape{8, 16, io::detail::ring_setup_single_issuer}>
              && !RequestRing<io::RingShape{8, 16, both_flags | io::detail::ring_setup_sq_poll}>
              && !RequestRing<io::RingShape{8, 16, both_flags | io::detail::ring_setup_io_poll}>
              && !RequestRing<io::RingShape{2048, 4096, both_flags}>);

// The right to a request ends only at a wait or at leave: it is linear, it owes a consume, and the drop door
// does not end it.  It adds no byte to the completion.
static_assert(::foundation::linear::is_linear_v<Request> && ::foundation::linear::owes_consume_at_end(^^Request)
              && !::foundation::linear::DroppableLinear<Request>);
static_assert(sizeof(Request) == sizeof(RequestCompletion<Cell, Bytes>));

// It names the brand of its scope, so no result of the body holds it.
static_assert(!::foundation::core::LeavesScope<Request, CheckBrand>);

// The requests and the right to one stay on the thread of the ring.  The completion that leaves goes to a
// waiter on another thread.
static_assert(!::foundation::transfer::Sendable<Requests&> && !::foundation::transfer::Synchronized<Requests>
              && !::foundation::transfer::Sendable<Request>
              && ::foundation::transfer::Sendable<RequestCompletion<Cell, Bytes>>);

// A cell is one of the base, whose value is the end of a transfer.  A class of a caller, which could say that a
// request ended while it runs, binds no right.
class CellOfACaller final {
public:
    using value_type = io::TransferEnd;
};
static_assert(TransferCell<Cell> && !TransferCell<CompletionCell<SpinFor<10_us>, std::uint32_t, CheckBrand>>
              && !TransferCell<CellOfACaller> && !CellOfARequest<CellOfACaller> && !CellOfARequest<int>);

// A buffer is an array of bytes on the heap.
static_assert(RequestBuffer<Bytes>
              && RequestBuffer<::foundation::core::HeapArray<std::byte, ::foundation::core::Alloc, 4096>>);
static_assert(!RequestBuffer<::foundation::core::HeapArray<std::uint32_t>>
              && !RequestBuffer<::foundation::core::HeapArray<unsigned char>>
              && !RequestBuffer<::foundation::core::Unit>);

// Each door asks for the right of its transfer, and for the seek, because a transfer names its offset.
template <class Given, os::RightSet Rights>
concept Reads =
    requires(Given& requests, CompletionSource<Cell> source, ::fixy::fs::FileRef<Rights> file, Bytes bytes) {
        requests.read(std::move(source), file, ::fixy::fs::FileOffset{0}, std::move(bytes));
    };
template <class Given, os::RightSet Rights>
concept Writes =
    requires(Given& requests, CompletionSource<Cell> source, ::fixy::fs::FileRef<Rights> file, Bytes bytes) {
        requests.write(std::move(source), file, ::fixy::fs::FileOffset{0}, std::move(bytes));
    };
static_assert(Reads<Requests, os::RightSet::read | os::RightSet::seek>
              && !Reads<Requests, os::RightSet::write | os::RightSet::seek> && !Reads<Requests, os::RightSet::read>);
static_assert(Writes<Requests, os::RightSet::write | os::RightSet::seek>
              && !Writes<Requests, os::RightSet::read | os::RightSet::seek> && !Writes<Requests, os::RightSet::write>);

// The wait takes a request of its own scope alone, and a context that can wait.
template <class Given, class Right, class Ctx>
concept Waits = requires(Given& requests, Ctx const& ctx, Right right) { requests.wait(ctx, std::move(right)); };
using OtherRequest = RingRequests<shape, OtherBrand>::Request<Cell, Bytes>;
using IoOnlyCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>>;
static_assert(Waits<Requests, Request, WaitCtx> && !Waits<Requests, OtherRequest, WaitCtx>
              && !Waits<Requests, Request, IoOnlyCtx>);

// Only the scope mint builds the requests, and they stay in place.
static_assert(!std::is_default_constructible_v<Requests> && !std::is_move_constructible_v<Requests>
              && !std::is_constructible_v<Requests, ring_requests::RingLoan<shape>>);

}  // namespace fixy::concurrent::detail::ring_request_checks
