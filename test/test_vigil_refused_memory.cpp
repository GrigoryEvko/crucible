// A host that refuses the memory of a Vigil (mint_boxed_vigil of crucible/Vigil.h).
//
// The program links with a wrapper of each door that asks the host for memory and can give a refusal: the take of the
// heap that can refuse, its second request, and the two reserves of pages.  A case names one request of a create.  The
// wrappers refuse it and each later request of that create, as a host at its limit does.
//
//   - A table names each request of a create in its order, with the outcome of its refusal.  A create with one request
//     more or less than the table fails the test, so a new take gets a row here.
//   - Each refusal gives an error, and the next create works.
//   - The first create of a process loads the host facts, which takes more than one request for each CPU.  Requests across
//     that load get a refusal, and each one gives an error.
//   - A create that opens a store gives an error for each refused request of the open, and never a Vigil with no store.
//   - A store that opens past a damage gives the same error for each refused request, and it keeps each whole record.
//   - The refused creates leave no mapped bytes and no thread behind.
//   - An op with more tensors than its frame keeps its records in a block that grows (crucible/OpRecords.h).  A refusal of
//     any growth ends the run of that op, and the op around it keeps its run.
//   - A Vigil that a mint gives in place cannot give a refusal, so that mint ends the process with its text.  So does the
//     mint with a watchdog for the box of the watchdog.
//
// The wrappers do not see a take with a door that cannot refuse, such as the takes of a stage thread.  Such a refusal ends
// the process in the heap.  Only the thread of a create counts its requests, because the stage threads of a Vigil take
// memory at any time.

#include "cipher_store_files.h"
#include "scratch_dir.h"
#include "threads_at_rest.h"

#include <crucible/Cipher.h>
#include <crucible/OpRecords.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// What one create gave.
enum class Created : std::uint8_t {
    a_vigil,
    no_thread,
    no_memory,
};

// One request of a create, and what the create gives when the host refuses it.
struct Request {
    ::fixy::TextView part;
    Created outcome = Created::no_memory;
};

// The requests of a create in their order, with no pages of the ring, which come right before its box.  The cache of
// released spans gives those pages to a later create, until they reach its age limit or the thread runs on another node.
// So they have a case of their own, and no other case counts them.
constexpr ::fixy::FixedArray<Request, 11> kRequests{
    Request{.part = "the records of the metadata log", .outcome = Created::no_memory},
    Request{.part = "the tails of the metadata log", .outcome = Created::no_memory},
    Request{.part = "the box of the metadata log", .outcome = Created::no_memory},
    Request{.part = "the box of the ring", .outcome = Created::no_memory},
    Request{.part = "the scratch of the build stage", .outcome = Created::no_memory},
    Request{.part = "the box of the Vigil", .outcome = Created::no_memory},
    Request{.part = "the table of the held regions", .outcome = Created::no_memory},
    Request{.part = "the region store", .outcome = Created::no_memory},
    Request{.part = "the keys of a sweep", .outcome = Created::no_memory},
    Request{.part = "the queue of the uncompiled regions", .outcome = Created::no_memory},
    Request{.part = "the frame of the pipeline thread", .outcome = Created::no_thread},
};

// The requests that the host refuses in a create.
enum class Refuses : std::uint8_t {
    // The request of the case and each later one, as a host at its limit does.
    the_rest,
    // The request of the case only, as when another program gives memory back at that time.  So a step that drops its
    // refusal shows as a create that works.
    one,
};

// The pages of the slots of a ring take more than this.
constexpr std::size_t kBytesOfARing = std::size_t{4} << 20;

// True on the thread of a create, while the create runs.
constinit thread_local bool counts_requests = false;
// The requests that the create made, and the first one that the host refuses, or zero for none.
constinit std::uint32_t requests_of_the_create = 0;
constinit std::uint32_t refused_request = 0;
constinit Refuses refused_requests = Refuses::the_rest;
// True from the refused request to the end of the create, or to the next request with Refuses::one.
constinit bool is_at_the_limit = false;
// True in the case of the pages of the ring, which then count as a request.
constinit bool counts_pages_of_the_ring = false;

void start_counting(std::uint32_t refused, Refuses requests) noexcept {
    refused_request = refused;
    refused_requests = requests;
    requests_of_the_create = 0;
    is_at_the_limit = false;
    counts_requests = true;
}

[[nodiscard]] bool refuses_this_request() noexcept {
    if (!counts_requests) return false;
    ++requests_of_the_create;
    bool const stays_at_the_limit = is_at_the_limit && refused_requests == Refuses::the_rest;
    is_at_the_limit = stays_at_the_limit || requests_of_the_create == refused_request;
    return is_at_the_limit;
}

// The same for a request of pages for reads and writes.
[[nodiscard]] bool refuses_these_pages(::fixy::ByteCount bytes) noexcept {
    if (bytes.raw() >= kBytesOfARing && !counts_pages_of_the_ring) return false;
    return refuses_this_request();
}

// The time of one call of the heap, in which no request counts.
class UncountedTime final {
public:
    UncountedTime() noexcept { counts_requests = false; }
    UncountedTime(UncountedTime const&) = delete("the end of the time restores the count one time");
    UncountedTime& operator=(UncountedTime const&) = delete("the end of the time restores the count one time");
    ~UncountedTime() { counts_requests = did_count_; }

private:
    bool const did_count_ = counts_requests;
};

// Gives what the door of the heap gives, and counts no request that the heap makes for the take.
template <class Ask>
[[nodiscard]] auto ask_the_heap(Ask ask) noexcept -> decltype(ask()) {
    UncountedTime const uncounted{};
    return ask();
}

// The second request of the heap for a take that the first one refused.
[[nodiscard]] bool refuses_the_second_request() noexcept { return counts_requests && is_at_the_limit; }

// The answer of a wrapper: the refusal, or what the door gives.
template <class Refusal, class Ask>
[[nodiscard]] auto answer(bool is_refused, Refusal refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused) return refusal;
    return ask();
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-vigil-memory]: the linker wrap of the doors to the heap and to the pages refuses the requests of a create")
extern "C" {
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;
using Reserved = ::foundation::core::Result<::foundation::os::Reservation, ::foundation::os::Errno>;

void* __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
HeapTake __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Reserved __real__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept;
Reserved __real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Reserved __wrap__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept;
Reserved __wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(refuses_this_request(), nullptr, [bytes, alignment] noexcept {
        return ask_the_heap([bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
    });
}
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(
        refuses_the_second_request(), ::fixy::err(::foundation::alloc::AllocError::out_of_memory),
        [bytes, alignment] noexcept {
            return ask_the_heap([bytes, alignment] noexcept {
                return __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                    bytes, alignment);
            });
        });
}
Reserved __wrap__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept {
    return answer(refuses_these_pages(bytes), ::fixy::err(::foundation::os::Errno::enomem), [bytes, alignment] noexcept {
        return __real__ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
            bytes, alignment);
    });
}
Reserved __wrap__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(
    ::fixy::ByteCount bytes, ::foundation::os::ReserveAlignment alignment) noexcept {
    return answer(refuses_this_request(), ::fixy::err(::foundation::os::Errno::enomem), [bytes, alignment] noexcept {
        return __real__ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE(bytes,
                                                                                                             alignment);
    });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// One create, which ends its Vigil.  The host refuses the request of that number, and each later one with
// Refuses::the_rest, or none for zero.  A created Vigil has a store when its configuration names a root.
[[nodiscard]] Created create_one(std::uint32_t refused, crucible::Vigil::Config config = crucible::Vigil::Config{},
                                 Refuses requests = Refuses::the_rest) noexcept {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    bool const names_a_root = config.cipher_root.is_some();
    start_counting(refused, requests);
    auto made = crucible::mint_boxed_vigil(startup, std::move(config));
    counts_requests = false;
    return std::move(made).match(
        [names_a_root](::fixy::Box<crucible::Vigil> vigil) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, vigil->has_store() == names_a_root);
            return Created::a_vigil;
        },
        [](crucible::VigilRefusal refusal) noexcept {
            return refusal == crucible::VigilRefusal::no_memory ? Created::no_memory : Created::no_thread;
        });
}

// The first create of the process, so no span of an ended ring serves its pages.  They are its request behind the three
// requests of the metadata log.
void refused_pages_of_the_ring_give_no_memory() {
    constexpr std::uint32_t kPagesOfTheRing = 4;
    counts_pages_of_the_ring = true;
    CRUCIBLE_TEST_ASSERT(kTest, create_one(kPagesOfTheRing) == Created::no_memory);
    CRUCIBLE_TEST_ASSERT(kTest, requests_of_the_create == kPagesOfTheRing);
    counts_pages_of_the_ring = false;
    ::fixy::check::pass(kTest, "  refused_pages_of_the_ring_give_no_memory: PASSED\n");
}

// The host facts are not loaded yet, so each create loads them after the scratch of the build stage, up to its refused
// request.  The case ends with the first create that has fewer requests than the refused one, and the facts are loaded
// then.  test_host_facts_refused of the base refuses each request of a load, and this case takes a few of them, because
// the load of a host with many CPUs has more than a thousand.
void refused_host_facts_give_no_memory() {
    // The first request of the load, and the step of the refused requests.
    constexpr std::uint32_t kFirstOfTheFacts = 6;
    constexpr std::uint32_t kStep = 211;
    auto const has_facts = [] noexcept {
        return ::fixy::concurrent::ParallelismRule::are_host_facts_loaded(kTest.cap().nondet);
    };
    CRUCIBLE_TEST_ASSERT(kTest, create_one(kFirstOfTheFacts) == Created::no_memory);
    CRUCIBLE_TEST_ASSERT(kTest, requests_of_the_create == kFirstOfTheFacts && !has_facts());
    std::uint32_t refusals = 1;
    std::uint32_t refused = kFirstOfTheFacts + kStep;
    for (Created created = create_one(refused); created == Created::no_memory; created = create_one(refused)) {
        CRUCIBLE_TEST_ASSERT(kTest, requests_of_the_create >= refused);
        ++refusals;
        refused += kStep;
    }
    CRUCIBLE_TEST_ASSERT(kTest, requests_of_the_create < refused && has_facts());
    CRUCIBLE_TEST_ASSERT(kTest, create_one(0) == Created::a_vigil);
    ::fixy::check::pass(kTest, "  refused_host_facts_give_no_memory: PASSED for {} requests\n", refusals);
}

// The number of a request in its create, from one.
[[nodiscard]] constexpr std::uint32_t number_of(::fixy::Index<kRequests.size()> position) noexcept {
    return ::fixy::narrow<std::uint32_t>(position.raw()).expect("the table has few requests") + 1U;
}

// Refuses each request of the table in turn, with a good create after each one.
void refuse_each_request() {
    for (::fixy::Index<kRequests.size()> const position : kRequests.indices()) {
        Request const& request = kRequests.at(position);
        Created const created = create_one(number_of(position));
        if (created != request.outcome) {
            ::foundation::core::fatal("the refusal of {} gives {}, and the table says {}", request.part,
                                      ::fixy::enum_name_text(created), ::fixy::enum_name_text(request.outcome));
        }
        CRUCIBLE_TEST_ASSERT(kTest,
                             create_one(number_of(position), crucible::Vigil::Config{}, Refuses::one) == created);
        CRUCIBLE_TEST_ASSERT(kTest, create_one(0) == Created::a_vigil);
    }
}

void each_refused_request_has_its_outcome() {
    CRUCIBLE_TEST_ASSERT(kTest, create_one(0) == Created::a_vigil);
    if (requests_of_the_create != kRequests.size()) {
        ::foundation::core::fatal("a create makes {} requests of the host, and the table of the test has {}",
                                  requests_of_the_create, kRequests.size());
    }
    refuse_each_request();
    ::fixy::check::pass(kTest, "  each_refused_request_has_its_outcome: PASSED for {} requests\n", kRequests.size());
}

// The key of the root of the store at path in plan.  The store exists.
[[nodiscard]] crucible::Cipher::RootKey plan_root_of(::fixy::fs::RootPlan& plan, ::fixy::TextView path) noexcept {
    return plan
        .add<::fixy::fs::directory_rights>(
            ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path))
                .expect("the path of the store is absolute"))
        .expect("the plan holds the root of the store");
}

// A Vigil whose configuration names the root of a store.  The store has a log with commits, a HEAD and a damaged log that a
// call set aside, so its open does each of its reads.  Each refused request of the create gives an error, and never a Vigil
// with no store.
void a_refused_store_gives_no_memory() {
    ::fixy::fs::TemporaryDirectory const scratch =
        crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory");
    static_cast<void>(crucible::test::make_damaged_store(scratch, "store", "store", crucible::test::record_at(2) + 4,
                                                         std::byte{'7'}));
    {
        crucible::Cipher cipher =
            crucible::test::open_past(scratch, "store", crucible::test::damage_of(scratch, "store"))
                .expect("the store opens past the damage of its log");
        crucible::test::commit(cipher, 6, 6);
    }
    auto const path = crucible::test::store_path(scratch, "store");
    ::fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key = plan_root_of(plan, path.c_text().view());
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, plan);
    auto const create = [&roots, &key](std::uint32_t refused, Refuses requests) noexcept {
        return create_one(refused,
                          crucible::Vigil::Config{.cipher_root = ::fixy::some(
                                                      crucible::Vigil::CipherRoot{.roots = roots.ref(), .key = key})},
                          requests);
    };
    CRUCIBLE_TEST_ASSERT(kTest, create(0, Refuses::the_rest) == Created::a_vigil);
    // The frame of the pipeline thread is the last request.  A create with no store makes only the requests of the table.
    std::uint32_t const requests_with_a_store = requests_of_the_create;
    CRUCIBLE_TEST_ASSERT(kTest, requests_with_a_store > kRequests.size());
    for (std::uint32_t refused = 1; refused <= requests_with_a_store; ++refused) {
        Created const outcome = refused == requests_with_a_store ? Created::no_thread : Created::no_memory;
        CRUCIBLE_TEST_ASSERT(kTest, create(refused, Refuses::the_rest) == outcome);
        CRUCIBLE_TEST_ASSERT(kTest, create(refused, Refuses::one) == outcome);
    }
    CRUCIBLE_TEST_ASSERT(kTest, create(0, Refuses::the_rest) == Created::a_vigil);
    ::fixy::check::pass(kTest, "  a_refused_store_gives_no_memory: PASSED for {} requests, {} of them of the store\n",
                        requests_with_a_store, requests_with_a_store - kRequests.size());
}

// The open that sets a damaged log aside.  Each refused request gives the reason no_memory, before the exchange of the two
// logs or after it.  Then the store holds each whole record: the damaged log still refuses an open, or the new log opens.
void a_refused_open_past_a_damage_keeps_each_record() {
    std::uint32_t refusals = 0;
    std::uint32_t refusals_before_the_exchange = 0;
    for (;;) {
        ::fixy::fs::TemporaryDirectory const scratch =
            crucible::test::make_scratch_directory(kTest).expect("the test makes a scratch directory");
        static_cast<void>(crucible::test::make_damaged_store(scratch, "past", "past", crucible::test::record_at(2) + 4,
                                                             std::byte{'7'}));
        crucible::cipher::DamagedLog const damage = crucible::test::damage_of(scratch, "past");
        auto const path = crucible::test::store_path(scratch, "past");
        ::fixy::fs::RootPlan plan{};
        crucible::Cipher::RootKey const key = plan_root_of(plan, path.c_text().view());
        ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, plan);
        start_counting(refusals + 1, Refuses::one);
        crucible::CipherOpenResult const opened =
            crucible::Cipher::open_past_damage(kTest, kTest.cap().alloc, roots.ref(), key, damage);
        counts_requests = false;
        // The open of the last round makes fewer requests than the refused one.
        CRUCIBLE_TEST_ASSERT(kTest, opened.is_ok() == (requests_of_the_create <= refusals));
        if (opened.is_ok()) break;
        ++refusals;
        CRUCIBLE_TEST_ASSERT(kTest, opened.is_err_and([](crucible::Cipher::OpenRefusal const& refusal) noexcept {
            return refusal.reason() == crucible::StoreOpenError::no_memory;
        }));
        crucible::test::open_result(scratch, "past")
            .match(
                [](crucible::Cipher store) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, store.head() == crucible::test::hash_of(5));
                },
                [&scratch, &damage, &refusals_before_the_exchange](crucible::Cipher::OpenRefusal refusal) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, refusal.reason() == crucible::StoreOpenError::log_damaged);
                    crucible::Cipher const store =
                        crucible::test::open_past(scratch, "past", damage).expect("a later open goes past the damage");
                    CRUCIBLE_TEST_ASSERT(kTest, store.head() == crucible::test::hash_of(5));
                    ++refusals_before_the_exchange;
                });
    }
    // The image of the new log is a request before the exchange, and the lines of the new log are requests after it.
    CRUCIBLE_TEST_ASSERT(kTest, refusals_before_the_exchange > 0 && refusals_before_the_exchange < refusals);
    ::fixy::check::pass(kTest, "  a_refused_open_past_a_damage_keeps_each_record: PASSED for {} requests\n", refusals);
}

// The bytes that the process maps: the first field of /proc/self/statm, in pages.  The kernel merges two mappings that
// touch, so a count of the mappings hides a lost one, and the bytes do not.
[[nodiscard]] std::uint64_t count_mapped_bytes() noexcept {
    ::fixy::FixedText<128> text{};
    ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/statm", text)
        .expect("the test reads the memory of its process");
    ::fixy::TextView const fields = text.view();
    std::size_t const end = ::foundation::core::find(fields, ' ').expect("statm has more than one field");
    std::uint64_t const pages =
        ::foundation::core::parse<std::uint64_t>(fields.window(0, end).expect("the field is inside the text"))
            .expect("the first field of statm is a number");
    return pages * ::foundation::os::host_page_bytes().raw();
}

// The count of the records that a run of crucible/OpRecords.h keeps, up to the most inputs of an op, while the host refuses
// a request of its growth and each later one.  The run is inside of another one, which keeps its records.
[[nodiscard]] std::uint32_t count_kept_records(std::uint32_t refused) noexcept {
    constexpr std::uint32_t kAround = 40;
    crucible::WideRecords wide{};
    auto const add = [&wide](crucible::OpDepth depth, std::uint32_t number) noexcept {
        crucible::TensorMeta meta{};
        meta.storage_offset = std::int64_t{number} + 1;
        return wide.add(kTest.cap().alloc, depth, crucible::RecordSide::input, meta, {}, {})
            == crucible::WideRecords::Added::kept;
    };
    for (std::uint32_t number = 0; number < kAround; ++number)
        CRUCIBLE_TEST_ASSERT(kTest, add(crucible::OpDepth{}, number));
    crucible::OpDepth const inside = crucible::OpDepth{}.nested();
    start_counting(refused, Refuses::the_rest);
    std::uint32_t kept = 0;
    while (kept < crucible::kMaxOpInputs && add(inside, kept))
        ++kept;
    counts_requests = false;
    CRUCIBLE_TEST_ASSERT(kTest, wide.has_run(inside) == (kept == crucible::kMaxOpInputs));
    wide.end_runs(inside);
    CRUCIBLE_TEST_ASSERT(kTest,
                         wide.with_last_run(crucible::OpDepth{}, [](crucible::OpRecordBlock const& records) noexcept {
                             std::int64_t next = 0;
                             for (crucible::TensorMeta const& meta : records.view())
                                 if (meta.storage_offset != ++next) return false;
                             return next == kAround;
                         }));
    return kept;
}

void a_refused_growth_ends_the_run_of_an_op() {
    CRUCIBLE_TEST_ASSERT(kTest, count_kept_records(0) == crucible::kMaxOpInputs);
    std::uint32_t const growths = requests_of_the_create;
    CRUCIBLE_TEST_ASSERT(kTest, growths >= 5 && "a run of 4,096 records grows its block some times");
    std::uint32_t before = 0;
    for (std::uint32_t refused = 1; refused <= growths; ++refused) {
        std::uint32_t const kept = count_kept_records(refused);
        CRUCIBLE_TEST_ASSERT(kTest, kept >= before && kept < crucible::kMaxOpInputs);
        before = kept;
    }
    ::fixy::check::pass(kTest, "  a_refused_growth_ends_the_run_of_an_op: PASSED for {} growths\n", growths);
}

void refused_creates_leave_nothing_behind(crucible::test::ThreadsAtRest const& at_rest) {
    constexpr std::uint32_t kRounds = 5;
    at_rest.wait_until_reached();
    std::uint64_t const bytes = count_mapped_bytes();
    for (std::uint32_t round = 0; round < kRounds; ++round)
        refuse_each_request();
    at_rest.wait_until_reached();
    // The smallest map that one refusal can lose is a ring, and a loss in one place of the create gives kRounds of them.
    // The heap of a sanitizer keeps ended blocks for some time.  They are about the bytes of two rings at most, for each
    // count of rounds.
    std::uint64_t const bytes_after = count_mapped_bytes();
    if (bytes_after >= bytes + kRounds * kBytesOfARing) {
        ::foundation::core::fatal("the process mapped {} bytes before the refused creates, and it maps {} after them",
                                  bytes, bytes_after);
    }
    ::fixy::check::pass(kTest, "  refused_creates_leave_nothing_behind: PASSED\n");
}

// Refuses one request of a mint that gives a Vigil in place, which ends the process with the text.
void refuse_a_mint_in_place(std::uint32_t refused, ::fixy::TextView text) {
    ::fixy::check::expect_dies(
        kTest,
        [refused] noexcept {
            ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
            start_counting(refused, Refuses::the_rest);
            [[maybe_unused]] crucible::Vigil const vigil = crucible::mint_vigil(startup, crucible::Vigil::Config{});
        },
        text);
}

// The number of the table of the held regions in a mint in place, and the text of a refused table, store or watchdog.
constexpr std::uint32_t kFirstTableInPlace = 6;
constexpr ::fixy::TextView kTablesText =
    "the host refused the memory of a table, of the store or of the watchdog of a Vigil with the error out_of_memory";

// The requests of this mint are the ones of the table with no box of the Vigil: the records of the metadata log are the
// first one, the scratch the fifth one, and the table of the held regions the sixth one.
void a_mint_in_place_ends_the_process() {
    constexpr ::fixy::TextView kPartsText =
        "the host gives the memory of the trace ring, of the metadata log and of the scratch of a Vigil";
    refuse_a_mint_in_place(1, kPartsText);
    refuse_a_mint_in_place(5, kPartsText);
    refuse_a_mint_in_place(kFirstTableInPlace, kTablesText);
    ::fixy::check::pass(kTest, "  a_mint_in_place_ends_the_process: PASSED\n");
}

// One Vigil in place with a watchdog, whose host refuses the request of that number, or none for zero.
void mint_with_a_watchdog(::foundation::os::RootSetRef roots, std::uint32_t refused) noexcept {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    start_counting(refused, Refuses::one);
    crucible::Vigil const vigil = crucible::mint_vigil_with_deadline_watchdog(startup, crucible::Vigil::Config{}, roots,
                                                                              ::crucible::warden::Policy::production());
    counts_requests = false;
    CRUCIBLE_TEST_ASSERT(kTest, vigil.watchdog_enabled());
}

// The box of the watchdog is one of the requests from the first table to the frame of the pipeline thread, which is the last
// request.  Each of them ends the process with the text of the Vigil, and not with the text of the heap.
void a_refused_watchdog_ends_the_process_with_its_text() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(kTest, ::fixy::fs::RootPlan{});
    mint_with_a_watchdog(roots.ref(), 0);
    std::uint32_t const last_request = requests_of_the_create;
    // The table of the requests has the box of the Vigil, which a Vigil in place does not have, and no watchdog.
    CRUCIBLE_TEST_ASSERT(kTest, last_request >= kRequests.size());
    for (std::uint32_t refused = kFirstTableInPlace; refused < last_request; ++refused) {
        ::fixy::check::expect_dies(
            kTest, [&roots, refused] noexcept { mint_with_a_watchdog(roots.ref(), refused); }, kTablesText);
    }
    ::fixy::check::pass(kTest, "  a_refused_watchdog_ends_the_process_with_its_text: PASSED\n");
}

}  // namespace

int main() {
    crucible::test::ThreadsAtRest const at_rest{};
    refused_pages_of_the_ring_give_no_memory();
    refused_host_facts_give_no_memory();
    each_refused_request_has_its_outcome();
    a_refused_store_gives_no_memory();
    a_refused_open_past_a_damage_keeps_each_record();
    refused_creates_leave_nothing_behind(at_rest);
    a_refused_growth_ends_the_run_of_an_op();
    a_mint_in_place_ends_the_process();
    a_refused_watchdog_ends_the_process_with_its_text();
    ::fixy::check::pass(kTest, "test_vigil_refused_memory: PASSED\n");
    return 0;
}
