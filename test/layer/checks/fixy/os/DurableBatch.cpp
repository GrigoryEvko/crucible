// The compile-time checks of fixy/os/DurableBatch.h.

#include <fixy/os/DurableBatch.h>

#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>

#include <foundation/Linear.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <type_traits>

namespace fixy::fs::durable_batch_checks {

constexpr io::RingShape kOwnThread{.sq_entries = 64,
                                   .cq_entries = 128,
                                   .flag_bits =
                                       io::detail::ring_setup_single_issuer | io::detail::ring_setup_defer_taskrun};
constexpr io::RingShape kPolled{
    .sq_entries = 64, .cq_entries = 128, .flag_bits = kOwnThread.flag_bits | io::detail::ring_setup_io_poll};
constexpr io::RingShape kAnyThread{.sq_entries = 64, .cq_entries = 128};

// A batch has at most one file for each entry, and the thread of the ring collects the ends.
static_assert(RingHoldsBatch<kOwnThread, 1> && RingHoldsBatch<kOwnThread, 64>);
static_assert(!RingHoldsBatch<kOwnThread, 0> && !RingHoldsBatch<kOwnThread, 65>);
static_assert(!RingHoldsBatch<kPolled, 8> && !RingHoldsBatch<kAnyThread, 8>);

// The list of each step holds linear results, so no path of a caller loses a file or the end of one.
template <class Commit>
constexpr bool is_each_list_linear_ = ::foundation::linear::is_linear_type(^^OpenFiles<Commit, 4>)
                                   && ::foundation::linear::is_linear_type(^^SyncedFiles<Commit, 4>)
                                   && ::foundation::linear::is_linear_type(^^NamedFiles<Commit, 4>);
static_assert(is_each_list_linear_<atomicity::Rename> && is_each_list_linear_<atomicity::RenameAt2NoReplace>);

// The bytes and the name of a file come from a function of its place.
struct Bytes final {
    [[nodiscard]] static ::foundation::core::View<std::byte const> operator()(std::size_t) noexcept { return {}; }
};
struct Name final {
    [[nodiscard]] static ::foundation::core::CText operator()(std::size_t) noexcept { return "name"; }
};
static_assert(BytesOfEachFile<Bytes> && !BytesOfEachFile<Name>);
static_assert(NameOfEachFile<Name> && !NameOfEachFile<Bytes>);

}  // namespace fixy::fs::durable_batch_checks
