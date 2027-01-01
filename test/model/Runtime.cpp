// The calls of the model checker: the doors of test/model/Runtime.h, and the
// functions that -fsanitize=thread makes the compiler call.
//
// This unit becomes a shared library with hidden symbols and with no
// instrumentation.  The runtime uses the base types, and the program uses them
// too.  In one binary the linker keeps one copy of an inline function, and it
// could keep the copy with no instrumentation for the program.  An atomic
// operation of the program would then escape the model with no sign.  Here each
// side holds its own copies.

#include "Engine.h"
#include "Orders.h"
#include "ProgramMemory.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/CounterTrap.h>
#include <fixy/os/SignalTesting.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/SignalDoor.h>
#include <foundation/os/SignalWords.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace crucible::test::model {

namespace {

constinit Engine engine{};
constinit OrderSites order_sites{};

// The order of the compiler.  consume counts as acquire, as GCC compiles it.
[[nodiscard]] Order order_of(int raw) noexcept {
    switch (raw) {
        case __ATOMIC_RELAXED:
            return Order::relaxed;
        case __ATOMIC_CONSUME:
        case __ATOMIC_ACQUIRE:
            return Order::acquire;
        case __ATOMIC_RELEASE:
            return Order::release;
        case __ATOMIC_ACQ_REL:
            return Order::acq_rel;
        case __ATOMIC_SEQ_CST:
        default:
            return Order::seq_cst;
    }
}
// The order of an operation, or the weaker one that a check of the orders gives it.
[[nodiscard]] Order order_at(OrderUse use, Site site, int raw) noexcept {
    return order_sites.order_at(use, site, order_of(raw));
}

// The accesses and the operations of the program.  Outside an execution one thread runs
// (test/model/ProgramMemory.h), so an atomic operation there is a read and a write, and
// a fence and a pause have no effect.

void note_access(Address address, std::size_t size, Access access, Site site) noexcept {
    if (engine.is_running() && size != 0) engine.access(address, size, access, site);
}
[[nodiscard]] std::uint64_t run_load(Address cell, WordSize size, int order, Site site) noexcept {
    if (!engine.is_running()) return read_word(cell, size);
    return engine.load(cell, size, order_at(OrderUse::load, site, order), site);
}
void run_store(Address cell, WordSize size, std::uint64_t value, int order, Site site) noexcept {
    if (!engine.is_running()) return write_word(cell, size, value);
    engine.store(cell, size, value, order_at(OrderUse::store, site, order), site);
}
[[nodiscard]] std::uint64_t run_change(Address cell, WordSize size, Change change, std::uint64_t operand, int order,
                                       Site site) noexcept {
    if (engine.is_running())
        return engine.exchange(cell, size, change, operand, order_at(OrderUse::change, site, order), site);
    std::uint64_t const before = read_word(cell, size);
    write_word(cell, size, changed(change, before, operand));
    return before;
}
// Writes the value that the operation read to expected when it does not store.
[[nodiscard]] bool run_compare(Address cell, WordSize size, Address expected, std::uint64_t desired, Strength strength,
                               int success, int failure, Site site) noexcept {
    std::uint64_t const wanted = read_word(expected, size);
    Compared result{};
    if (engine.is_running()) {
        result = engine.compare_exchange(cell, size, wanted, desired, strength, order_at(OrderUse::cas, site, success),
                                         order_at(OrderUse::cas_failure, site, failure), site);
    } else {
        result.before = read_word(cell, size);
        result.has_stored = result.before == wanted;
        if (result.has_stored) write_word(cell, size, desired);
    }
    if (!result.has_stored) write_word(expected, size, result.before);
    return result.has_stored;
}
void run_fence(int order, Site site) noexcept {
    if (engine.is_running()) engine.fence(order_at(OrderUse::fence, site, order), site);
}
void run_pause(Site site) noexcept {
    if (engine.is_running()) engine.pause(site);
}

// The signals of the program.

// The bytes of the read of the counter of the core at code, whose fault the kernel gave as
// a refused instruction.  Each other fault is a failure of the execution.  Zero outside
// an execution, for a defect of the runtime.
[[nodiscard]] std::uint64_t size_of_counter_read(Address code, bool is_refused) noexcept {
    if (!engine.is_running()) return 0;
    // The bytes 0F 31 are rdtsc, and the bytes 0F 01 F9 are rdtscp.
    std::uint64_t const first = is_refused ? read_word(code, WordSize::two) : 0;
    bool const is_rdtsc = first == 0x310F;
    bool const is_rdtscp = first == 0x010F && read_word(address_after(code, 2), WordSize::one) == 0xF9;
    if (!is_rdtsc && !is_rdtscp) engine.fail("the program makes an access to memory that it does not have");
    if (!engine.is_counter_still())
        engine.fail("the program reads the counter of the core, which the model checker does not model");
    return is_rdtsc ? 2 : 3;
}

// While the object lives, an abort of the program, a wrong access to memory and a read
// of the counter of the core are failures of the execution.  The kernel turns a read
// of the counter into a signal, because the instruction calls no function.  A handler
// runs on the fiber that made the signal, so it leaves the fiber as each other failure
// does.  It returns there only after a read of a counter that stands still and after the
// first write to a page of the data of the program, and SignalFlag::no_defer keeps the
// signal open for the next one.
//
// The handler of a fault stays until the process ends, because the program also writes its
// data between two searches (the copy of the data of test/model/Fibers.h).
class CaughtSignals final {
public:
    CaughtSignals() noexcept { catch_faults_(); }
    ~CaughtSignals() = default;
    CaughtSignals(CaughtSignals const&) = delete("the object holds the handlers of the process");
    CaughtSignals& operator=(CaughtSignals const&) = delete("the object holds the handlers of the process");

private:
    using SignalNumber = ::foundation::os::SignalNumber;
    using Action = ::foundation::os::KernelSignalAction;

    static constexpr ::fixy::TestRunnerCtx kContext{::foundation::effects::testing::test()};

    // The code of a fault of a refused instruction (SI_KERNEL), and the one of an access
    // that the rights of a page refuse (SEGV_ACCERR), whose first field is the address.
    static constexpr std::int32_t kRefusedInstruction = 0x80;
    static constexpr std::int32_t kRefusedAccess = 2;

    // The registers of the interrupted code stand in the record of the kernel after 40
    // bytes, eight bytes for each one, in the order of the enumeration greg_t of
    // <sys/ucontext.h>.
    enum class Register : std::uint64_t {
        rdx = 12,
        rax = 13,
        rcx = 14,
        rip = 16,
    };
    [[nodiscard]] static Address address_of_(::foundation::os::SignalContext& context, Register name) noexcept {
        return address_after(address_of_object(context), 40 + 8 * static_cast<std::uint64_t>(name));
    }

    // Puts action on the signal, and gives the one before it.
    [[nodiscard]] static Action exchange_(SignalNumber number, Action const& action) noexcept {
        return ::foundation::os::exchange_signal_action(::fixy::signal::mint_test_signal_key(kContext), number, action)
            .expect("the kernel takes a handler of the model checker");
    }

    // The handler of one signal, whose end puts the action from before back.
    class Caught final {
    public:
        Caught(SignalNumber number, Action const& action) noexcept
            : number_{number}, before_{exchange_(number, action)} {}
        ~Caught() { static_cast<void>(exchange_(number_, before_)); }
        Caught(Caught const&) = delete("the object holds a handler of the process");
        Caught& operator=(Caught const&) = delete("the object holds a handler of the process");

    private:
        SignalNumber number_;
        Action before_;
    };

    // The trap on a read of the counter.  On a host that has none, the program reads the
    // counter with no sign.  A green search would then hide it, so the report says so, one
    // time for each process.
    [[nodiscard]] static ::fixy::Option<::fixy::counter::CounterTrap> set_trap_() noexcept {
        static constinit bool has_told = false;
        ::fixy::Result<::fixy::counter::CounterTrap, ::foundation::os::Errno> trap =
            ::fixy::counter::mint_counter_trap(kContext);
        if (trap.is_err() && !has_told) {
            ::fixy::report(::fixy::Sink::Err,
                           "the model checker: this host has no trap for a read of the counter of the core.  No search "
                           "of this process sees such a read, and its answer does not cover it.\n");
            has_told = true;
        }
        return std::move(trap).ok();
    }

    static void on_abort_(SignalNumber, ::foundation::os::SignalInfo const&,
                          ::foundation::os::SignalContext&) noexcept {
        if (engine.is_running()) engine.fail("the program ended the process, and its report stands before this one");
    }
    static void on_fault_(SignalNumber, ::foundation::os::SignalInfo const& info,
                          ::foundation::os::SignalContext& context) noexcept {
        if (info.code == kRefusedAccess && engine.admit_write(Address{info.fields[0]})) return;
        Address const next = address_of_(context, Register::rip);
        Address const code{read_word(next, WordSize::eight)};
        std::uint64_t const skipped = size_of_counter_read(code, info.code == kRefusedInstruction);
        if (skipped == 0) {
            // The access of a defect runs again with no handler, and ends the process.
            static_cast<void>(exchange_(SignalNumber::segmentation_fault, ::foundation::os::default_signal_action()));
            return;
        }
        // The program goes on after the instruction, with the value zero.
        write_word(address_of_(context, Register::rax), WordSize::eight, 0);
        write_word(address_of_(context, Register::rdx), WordSize::eight, 0);
        if (skipped == 3) write_word(address_of_(context, Register::rcx), WordSize::eight, 0);
        write_word(next, WordSize::eight, address_after(code, skipped).raw());
    }

    static constexpr std::uint64_t kFlags = static_cast<std::uint64_t>(::foundation::os::SignalFlag::no_defer);

    // Puts the handler of a fault on the process.
    static void catch_faults_() noexcept {
        static_cast<void>(
            exchange_(SignalNumber::segmentation_fault,
                      ::foundation::os::signal_action_of(on_fault_, kFlags, ::foundation::os::SignalMask::empty())));
    }

    // The trap ends first, and then the handler of an abort.
    Caught abort_{SignalNumber::abort,
                  ::foundation::os::signal_action_of(on_abort_, kFlags, ::foundation::os::SignalMask::empty())};
    ::fixy::Option<::fixy::counter::CounterTrap> trap_ = set_trap_();
};

}  // namespace

void run_fiber() noexcept { engine.run_thread(); }

}  // namespace crucible::test::model

namespace model = crucible::test::model;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[thread-sanitizer-calls]: the compiler calls the runtime by the C names and the raw addresses of ThreadSanitizer, and the switch of a fiber is assembly")

#if defined(__x86_64__)
__asm__(R"(
.text
.globl crucible_model_switch
.hidden crucible_model_switch
.type crucible_model_switch, @function
crucible_model_switch:
    endbr64
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    wrfsbase %rdx
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.size crucible_model_switch, .-crucible_model_switch
)");
#else
#error "The model checker has a switch of fibers for x86-64 only."
#endif

namespace {

// The text of CRUCIBLE_MODEL_REPLAY in the environment.
[[nodiscard]] auto replay_of_environment() noexcept {
    return ::fixy::mint_foreign_c_text(std::getenv("CRUCIBLE_MODEL_REPLAY"), ::fixy::ElementCount{2 * model::kChoices});
}
[[noreturn]] void leave_process() noexcept { std::_Exit(1); }

}  // namespace

// The declaration and the head of the definition of one call.
#define CRUCIBLE_MODEL_CALL(result, name, parameters)                          \
    extern "C" [[gnu::visibility("default")]] result name parameters noexcept; \
    result name parameters noexcept
#define CRUCIBLE_MODEL_SITE \
    model::Site { model::address_of(__builtin_return_address(0)).raw() }

// The plain accesses.

#define CRUCIBLE_MODEL_PLAIN(name, size, kind)                                                                 \
    CRUCIBLE_MODEL_CALL(void, name, (void* address)) {                                                         \
        return model::note_access(model::address_of(address), size, model::Access::kind, CRUCIBLE_MODEL_SITE); \
    }
#define CRUCIBLE_MODEL_PLAIN_SIZES(size)                                \
    CRUCIBLE_MODEL_PLAIN(__tsan_read##size, size, plain_read)           \
    CRUCIBLE_MODEL_PLAIN(__tsan_write##size, size, plain_write)         \
    CRUCIBLE_MODEL_PLAIN(__tsan_unaligned_read##size, size, plain_read) \
    CRUCIBLE_MODEL_PLAIN(__tsan_unaligned_write##size, size, plain_write)
CRUCIBLE_MODEL_PLAIN_SIZES(1)
CRUCIBLE_MODEL_PLAIN_SIZES(2)
CRUCIBLE_MODEL_PLAIN_SIZES(4)
CRUCIBLE_MODEL_PLAIN_SIZES(8)
CRUCIBLE_MODEL_PLAIN_SIZES(16)

CRUCIBLE_MODEL_CALL(void, __tsan_init, ()) {}
CRUCIBLE_MODEL_CALL(void, __tsan_func_entry, (void*)) {}
CRUCIBLE_MODEL_CALL(void, __tsan_func_exit, ()) {}
#define CRUCIBLE_MODEL_RANGE(name, kind)                                                                    \
    CRUCIBLE_MODEL_CALL(void, name, (void* address, long size)) {                                           \
        return model::note_access(model::address_of(address), ::fixy::saturating_narrow<std::size_t>(size), \
                                  model::Access::kind, CRUCIBLE_MODEL_SITE);                                \
    }
CRUCIBLE_MODEL_RANGE(__tsan_read_range, plain_read)
CRUCIBLE_MODEL_RANGE(__tsan_write_range, plain_write)

// The atomic operations.

CRUCIBLE_MODEL_CALL(void, __tsan_atomic_thread_fence, (int order)) {
    return model::run_fence(order, CRUCIBLE_MODEL_SITE);
}
CRUCIBLE_MODEL_CALL(void, __tsan_atomic_signal_fence, (int)) {}

#define CRUCIBLE_MODEL_CHANGE(bits, bytes, name)                                                                       \
    CRUCIBLE_MODEL_CALL(std::uint##bits##_t, __tsan_atomic##bits##_##name,                                             \
                        (std::uint##bits##_t volatile * cell, std::uint##bits##_t value, int order)) {                 \
        return ::fixy::wrapping_narrow<std::uint##bits##_t>(model::run_change(                                         \
            model::address_of(cell), model::WordSize::bytes, model::Change::name, value, order, CRUCIBLE_MODEL_SITE)); \
    }
#define CRUCIBLE_MODEL_COMPARE(bits, bytes, name)                                                               \
    CRUCIBLE_MODEL_CALL(int, __tsan_atomic##bits##_compare_exchange_##name,                                     \
                        (std::uint##bits##_t volatile * cell, std::uint##bits##_t * expected,                   \
                         std::uint##bits##_t desired, int success, int failure)) {                              \
        return model::run_compare(model::address_of(cell), model::WordSize::bytes, model::address_of(expected), \
                                  desired, model::Strength::name, success, failure, CRUCIBLE_MODEL_SITE);       \
    }

#define CRUCIBLE_MODEL_ATOMICS(bits, bytes)                                                                          \
    CRUCIBLE_MODEL_CALL(std::uint##bits##_t, __tsan_atomic##bits##_load,                                             \
                        (std::uint##bits##_t const volatile* cell, int order)) {                                     \
        return ::fixy::wrapping_narrow<std::uint##bits##_t>(                                                         \
            model::run_load(model::address_of(cell), model::WordSize::bytes, order, CRUCIBLE_MODEL_SITE));           \
    }                                                                                                                \
    CRUCIBLE_MODEL_CALL(void, __tsan_atomic##bits##_store,                                                           \
                        (std::uint##bits##_t volatile * cell, std::uint##bits##_t value, int order)) {               \
        return model::run_store(model::address_of(cell), model::WordSize::bytes, value, order, CRUCIBLE_MODEL_SITE); \
    }                                                                                                                \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, exchange)                                                                     \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, fetch_add)                                                                    \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, fetch_sub)                                                                    \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, fetch_and)                                                                    \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, fetch_or)                                                                     \
    CRUCIBLE_MODEL_CHANGE(bits, bytes, fetch_xor)                                                                    \
    CRUCIBLE_MODEL_COMPARE(bits, bytes, strong)                                                                      \
    CRUCIBLE_MODEL_COMPARE(bits, bytes, weak)

CRUCIBLE_MODEL_ATOMICS(8, one)
CRUCIBLE_MODEL_ATOMICS(16, two)
CRUCIBLE_MODEL_ATOMICS(32, four)
CRUCIBLE_MODEL_ATOMICS(64, eight)

// The pause of a spin (CRUCIBLE_SPIN_PAUSE of foundation/Platform.h).
CRUCIBLE_MODEL_CALL(void, crucible_model_pause, ()) { return model::run_pause(CRUCIBLE_MODEL_SITE); }

// The calls that the base makes around a raw system call.  An execution stops before
// such a system call (test/model/Doors.cpp), so these calls have no work.

#define CRUCIBLE_MODEL_IDLE(name) \
    CRUCIBLE_MODEL_CALL(void, name, ()) {}
CRUCIBLE_MODEL_IDLE(__tsan_acquire)
CRUCIBLE_MODEL_IDLE(__tsan_release)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_pre_impl_clock_nanosleep)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_pre_impl_close)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_pre_impl_futex)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_pre_impl_openat)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_pre_impl_openat2)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_post_impl_clock_nanosleep)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_post_impl_close)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_post_impl_futex)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_post_impl_openat)
CRUCIBLE_MODEL_IDLE(__sanitizer_syscall_post_impl_openat2)

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace crucible::test::model {

namespace {

// The choices of CRUCIBLE_MODEL_REPLAY, whose text is NAME/CHOICES, when the name
// is the one of the search.
[[nodiscard]] ::fixy::Option<::fixy::TextView> choices_of_environment(::fixy::TextView name) noexcept {
    for (auto const& found : replay_of_environment().ok()) {
        for (auto const& known : found) {
            ::fixy::TextView const text = known.characters();
            ::fixy::TextView const rest = text.suffix_after(name.size());
            if (text.prefix_up_to(name.size()) == name && rest.prefix_up_to(1) == ::fixy::TextView{"/"})
                return ::fixy::some(rest.suffix_after(1));
        }
    }
    return ::fixy::none;
}

// Runs the execution of choices with its trace, reports it, and ends the process.
[[noreturn]] void explain(::fixy::TextView name, Limits limits, ::fixy::TextView choices,
                          BodyRef const& body) noexcept {
    ::fixy::Option<Failure> const failure = detail::replay_(limits, choices, body);
    for (Failure const& found : failure)
        ::fixy::report(::fixy::Sink::Err, "the model checker, {}: {}\n", name, found.reason.view());
    if (failure.is_none()) {
        ::fixy::report(::fixy::Sink::Err,
                       "the model checker, {}: a run of these choices alone gives no failure.  The failure depends on "
                       "state of an earlier execution that the runtime does not put back, such as state inside the C "
                       "library.  Or the choices are of a different program.  These are the steps with no failure:\n",
                       name);
    }
    engine.print_steps();
    ::fixy::report(::fixy::Sink::Err, "  run it again: CRUCIBLE_MODEL_REPLAY='{}/{}'\n", name, choices);
    // The steps say more than a core file, so no signal ends the process.
    leave_process();
}

}  // namespace

namespace detail {

Explored search_(Limits limits, BodyRef const& body) noexcept {
    CaughtSignals const signals{};
    return engine.search(limits, body);
}
::fixy::Option<Failure> replay_(Limits limits, ::fixy::TextView choices, BodyRef const& body) noexcept {
    CaughtSignals const signals{};
    return engine.replay(limits, choices, body);
}
Explored explore_(::fixy::TextView name, Limits limits, BodyRef const& body) noexcept {
    for (::fixy::TextView const choices : choices_of_environment(name))
        explain(name, limits, choices, body);
    Explored const explored = search_(limits, body);
    for (Failure const& failure : explored.failure) {
        ::fixy::report(::fixy::Sink::Err, "the model checker, {}: execution {} failed: {}\n", name,
                       explored.executions + explored.repeats, failure.reason.view());
        explain(name, limits, failure.choices.view(), body);
    }
    return explored;
}
OrderText check_orders_(::fixy::TextView name, ::fixy::TextView file, OrderRange range, Limits limits,
                        BodyRef const& body) noexcept {
    order_sites.collect();
    static_cast<void>(explore_(name, limits, body));
    order_sites.stop();
    OrderText questions{};
    ::fixy::report(::fixy::Sink::Out, "  the orders of {} that {} needs\n", file, name);
    bool is_inside = range.from.size() == 0;
    bool has_end = range.until.size() == 0;
    for (OrderGroup const& group : groups_in(file, order_sites.sites())) {
        if (!is_inside) is_inside = group.function.view() == range.from;
        if (!has_end && group.function.view() == range.until) {
            has_end = true;
            break;
        }
        if (!is_inside) continue;
        ::fixy::report(::fixy::Sink::Out, "    line {}, {}, {} {}\n", group.line, group.function.view(),
                       name_of(group.use), name_of(group.order));
        ::fixy::FixedText<64> question{};
        for (Order const weaker : weaker_of(group.use, group.order)) {
            order_sites.weaken(group.sites, group.use, weaker);
            Explored const explored = search_(limits, body);
            order_sites.restore();
            ::fixy::TextView const shown = name_of_weaker(group.use, weaker);
            for (Failure const& failure : explored.failure)
                ::fixy::report(::fixy::Sink::Out, "      {}: fails: {}\n", shown, failure.reason.view());
            if (explored.failure.is_some()) continue;
            ::fixy::report(::fixy::Sink::Out, "      {}: no failure in {} executions\n", shown, explored.executions);
            if (question.size() != 0) question.append(", ").expect("the names of the orders have room");
            question.append(shown).expect("the names of the orders have room");
        }
        if (question.size() == 0) continue;
        ::fixy::FixedText<256> line{};
        questions
            .append(::fixy::format(line, "{}: {} {}: {}\n", group.function.view(), name_of(group.use),
                                   name_of(group.order), question.view())
                        .expect("the line has room"))
            .expect("the text has room for each question");
    }
    if (!is_inside || !has_end) ::fixy::fatal("the range of the orders names a function with no atomic operation");
    ::fixy::report(::fixy::Sink::Out,
                   "    An order that fails is necessary.  An order with no failure is a question and no permission, "
                   "because this program is small.\n");
    return questions;
}
std::uint32_t pick_(std::uint32_t count) noexcept { return engine.pick(count); }
void start_thread_(BodyRef const& body) noexcept { engine.start_thread(body); }
void join_threads_() noexcept { engine.join_threads(); }
void fail_(::fixy::TextView reason) noexcept {
    if (!engine.is_running()) ::fixy::fatal("a run.require of a model test stands outside its execution");
    engine.fail(reason);
}
bool is_running_() noexcept { return engine.is_running(); }
SleepEnd futex_wait_(Address word, std::uint32_t expected, bool has_deadline, Site site) noexcept {
    return engine.sleep(word, expected, has_deadline, site);
}
std::uint32_t futex_wake_(Address word, std::uint32_t count, Site site) noexcept {
    return engine.wake(word, count, site);
}
void run_process_barrier_(Site site) noexcept { engine.barrier(site); }
Address take_block_(std::size_t size, std::size_t alignment) noexcept { return engine.take_block(size, alignment); }
bool release_block_(Address block, Site site) noexcept { return engine.release_block(block, site); }
void set_exit_hook_(ExitHook hook) noexcept { engine.set_exit_hook(hook); }
void refuse_call_(::fixy::TextView call) noexcept {
    ReasonText text{};
    static_cast<void>(::fixy::format(text, "the program calls {}, which the model checker does not model", call)
                          .expect("the text has room"));
    engine.fail_with(text);
}

}  // namespace detail

}  // namespace crucible::test::model
