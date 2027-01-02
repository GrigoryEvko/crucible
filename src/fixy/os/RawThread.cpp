// The door of fixy/os/RawThread.h: the one owner of <pthread.h>.  POSIX makes
// <pthread.h> give the symbols of <sched.h>, so the set of CPUs needs no
// include of its own.

#include <fixy/os/RawThread.h>

#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>

#include <pthread.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::thread::detail {

// True after the first start of a thread.  A child of a fork keeps the word.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<bool> has_started{false};

namespace {

// Set of CPUs: a set of CPUs of the C library is an array of words of 64
// bits, with the bit of CPU N in the word N / 64 at the place N % 64, on
// x86_64 and aarch64.  An affinity mask has the same layout and the same
// size, so the bytes of the mask are the bytes of the set.
static_assert(::foundation::algebra::lattices::AffinityMask::kBits == CPU_SETSIZE,
              "an affinity mask must hold each CPU that a set of CPUs of the C library can name, and no more");
static_assert(sizeof(::foundation::algebra::lattices::AffinityMask) == sizeof(::cpu_set_t),
              "an affinity mask must have the bytes of a set of CPUs of the C library, and no more");
static_assert(std::is_trivially_copyable_v<::foundation::algebra::lattices::AffinityMask>
                  && std::is_trivially_copyable_v<::cpu_set_t>,
              "the door copies the bytes of an affinity mask into a set of CPUs");

// The handle of a task holds a pthread_t.
static_assert(sizeof(::pthread_t) == sizeof(std::uint64_t), "the handle of a task holds the pthread_t of its thread");

// The set of CPUs of the C library that holds each CPU of the mask (the set
// of CPUs).
void fill_cpu_set(::foundation::algebra::lattices::AffinityMask const& mask, ::cpu_set_t& set) noexcept {
    __builtin_memcpy(&set, &mask, sizeof(set));
}

// The set of the one CPU of the task at a position under OneCpuEach: the CPU
// at that position in the ascending CPUs of the mask, modulo their count.  An
// empty mask gives the empty set.  The walk reads the set of the C library
// with its macros, so it runs no contract check of the mask.  Complexity:
// linear in the CPUs of a set.
[[nodiscard]] ::cpu_set_t cpu_set_of_task(::foundation::algebra::lattices::AffinityMask const& mask,
                                          TaskPosition position) noexcept {
    ::cpu_set_t one{};
    std::uint64_t const count = mask.popcount();
    if (count == 0) return one;
    ::cpu_set_t all{};
    fill_cpu_set(mask, all);
    std::uint64_t remaining = position.raw() % count;
    for (std::size_t cpu = 0; cpu < std::size_t{CPU_SETSIZE}; ++cpu) {
        if (!CPU_ISSET(cpu, &all)) continue;
        if (remaining == 0) {
            CPU_SET(cpu, &one);
            return one;
        }
        --remaining;
    }
    return one;
}

}  // namespace

// The attributes of each thread of one call, or the code of the call that
// refused an option.  The destructor ends the attributes in each case.  Each
// thread starts joinable, the default of the attributes, and the join frees
// its stack and its record (the end of a thread of fixy/os/ThreadTasks.h).
// An ordinary start policy sets SCHED_OTHER and the priority 0 in the
// attributes.  The C library takes the policy and the priority of the starter
// unless the attributes set both.
class StartAttributes final {
public:
    StartAttributes(ThreadOptions const& options, StartPolicy policy) noexcept {
        code_ = ::pthread_attr_init(&attributes_);
        if (code_ != 0) return;
        is_initialized_ = true;
        code_ = ::pthread_attr_setstacksize(&attributes_, options.stack_bytes);
        if (code_ == 0) code_ = ::pthread_attr_setguardsize(&attributes_, options.guard_bytes);
        if (code_ == 0 && options.affinity != ::foundation::algebra::lattices::AffinityMask{}) {
            ::cpu_set_t set{};
            fill_cpu_set(options.affinity, set);
            code_ = ::pthread_attr_setaffinity_np(&attributes_, sizeof(set), &set);
        }
        if (code_ == 0 && policy == StartPolicy::ordinary) {
            ::sched_param const ordinary{};
            code_ = ::pthread_attr_setinheritsched(&attributes_, PTHREAD_EXPLICIT_SCHED);
            if (code_ == 0) code_ = ::pthread_attr_setschedpolicy(&attributes_, SCHED_OTHER);
            if (code_ == 0) code_ = ::pthread_attr_setschedparam(&attributes_, &ordinary);
        }
    }

    StartAttributes(StartAttributes const&) = delete("the attributes of one call end one time");
    StartAttributes& operator=(StartAttributes const&) = delete("the attributes of one call end one time");

    ~StartAttributes() {
        if (is_initialized_) static_cast<void>(::pthread_attr_destroy(&attributes_));
    }

    [[nodiscard]] int code() const noexcept { return code_; }
    [[nodiscard]] ::pthread_attr_t& attributes() noexcept { return attributes_; }
    [[nodiscard]] ::pthread_attr_t const& attributes() const noexcept { return attributes_; }

private:
    ::pthread_attr_t attributes_{};
    int code_ = 0;
    bool is_initialized_ = false;
};

int with_start_attributes(RawThreadKey, ThreadOptions const& options, StartPolicy policy,
                          AttributesCall const& call) noexcept {
    StartAttributes attributes{options, policy};
    return attributes.code() != 0 ? attributes.code() : call(attributes);
}

int place_task(StartAttributes& attributes, ThreadOptions const& options, TaskPosition position) noexcept {
    if (options.placement != ThreadPlacement::OneCpuEach) return 0;
    if (options.affinity == ::foundation::algebra::lattices::AffinityMask{}) return 0;
    ::cpu_set_t const one = cpu_set_of_task(options.affinity, position);
    return ::pthread_attr_setaffinity_np(&attributes.attributes(), sizeof(one), &one);
}

bool has_started_thread() noexcept { return has_started.load_acquire(); }

int start_thread(StartAttributes const& attributes, std::uint64_t& handle, void* (*routine)(void*),
                 void* argument) noexcept {
    ::pthread_t started{};
    int const code = ::pthread_create(&started, &attributes.attributes(), routine, argument);
    if (code != 0) return code;
    handle = started;
    has_started.store_release(true);
    return code;
}

int try_join_thread(RawThreadKey, std::uint64_t handle) noexcept { return ::pthread_tryjoin_np(handle, nullptr); }

void end_joins() noexcept {}

bool gives_signal_stack() noexcept { return false; }

void turn_cancellation_off() noexcept { static_cast<void>(::pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, nullptr)); }

// pthread_join is a cancellation point, and a host can cancel a thread of its
// own that waits here.  The C library then unwinds the frames of the caller.
// The frames of the base have no cleanup, so the joined thread would run on
// with borrows of frames that ended.  With the cancellation off, the join
// returns first, and the thread ends at its next cancellation point.
int join_thread(RawThreadKey, std::uint64_t handle) noexcept {
    int state = PTHREAD_CANCEL_ENABLE;
    static_cast<void>(::pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &state));
    int const code = ::pthread_join(handle, nullptr);
    static_cast<void>(::pthread_setcancelstate(state, nullptr));
    return code;
}

}  // namespace fixy::thread::detail
