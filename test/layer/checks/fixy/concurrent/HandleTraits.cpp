// The compile-time checks of fixy/concurrent/HandleTraits.h.

#include <fixy/concurrent/HandleTraits.h>
#include <foundation/Pinned.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Ref.h>

namespace fixy::concurrent {

namespace detail::handle_traits_self_test {

// ── the consumer and producer poles ─────────────────────────────────

struct synthetic_consumer {
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
};

struct synthetic_producer {
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

struct synthetic_hybrid {
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

struct synthetic_bool_pop {
    [[nodiscard]] bool try_pop() noexcept { return false; }
};

struct synthetic_value_pop {
    [[nodiscard]] int try_pop() noexcept { return 0; }
};

struct synthetic_overloaded_pop {
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
    [[nodiscard]] ::foundation::core::Option<int> try_pop(int) noexcept { return {}; }
};

struct synthetic_double_consumer {
    [[nodiscard]] ::foundation::core::Option<double> try_pop() noexcept { return {}; }
};

struct synthetic_void_push {
    void try_push(int const&) noexcept {}
};

struct synthetic_overloaded_push {
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
    [[nodiscard]] bool try_push(float const&) noexcept { return true; }
};

struct synthetic_non_const_ref_push {
    [[nodiscard]] bool try_push(int&) noexcept { return true; }
};

struct synthetic_by_value_push {
    [[nodiscard]] bool try_push(int) noexcept { return true; }
};

struct synthetic_double_producer {
    [[nodiscard]] bool try_push(double const&) noexcept { return true; }
};

static_assert(is_consumer_handle_v<synthetic_consumer>);
static_assert(IsConsumerHandle<synthetic_consumer>);
static_assert(is_consumer_handle_v<synthetic_double_consumer>);

static_assert(is_consumer_handle_v<synthetic_consumer&>);
static_assert(is_consumer_handle_v<synthetic_consumer&&>);
static_assert(is_consumer_handle_v<synthetic_consumer const&>);

static_assert(!is_consumer_handle_v<int>);
static_assert(!is_consumer_handle_v<int*>);
static_assert(!is_consumer_handle_v<void>);
static_assert(!is_consumer_handle_v<synthetic_producer>);
static_assert(!is_consumer_handle_v<synthetic_hybrid>);
static_assert(!is_consumer_handle_v<synthetic_bool_pop>);
static_assert(!is_consumer_handle_v<synthetic_value_pop>);
static_assert(!is_consumer_handle_v<synthetic_overloaded_pop>);
static_assert(!is_consumer_handle_v<synthetic_consumer*>);

static_assert(std::is_same_v<consumer_handle_value_t<synthetic_consumer>, int>);
static_assert(std::is_same_v<consumer_handle_value_t<synthetic_double_consumer>, double>);
static_assert(std::is_same_v<consumer_handle_value_t<synthetic_consumer&>, int>);
static_assert(std::is_same_v<consumer_handle_value_t<synthetic_consumer const&>, int>);

static_assert(is_producer_handle_v<synthetic_producer>);
static_assert(IsProducerHandle<synthetic_producer>);
static_assert(is_producer_handle_v<synthetic_double_producer>);

static_assert(is_producer_handle_v<synthetic_producer&>);
static_assert(is_producer_handle_v<synthetic_producer&&>);
static_assert(is_producer_handle_v<synthetic_producer const&>);

static_assert(!is_producer_handle_v<int>);
static_assert(!is_producer_handle_v<int*>);
static_assert(!is_producer_handle_v<void>);
static_assert(!is_producer_handle_v<synthetic_consumer>);
static_assert(!is_producer_handle_v<synthetic_hybrid>);
static_assert(!is_producer_handle_v<synthetic_void_push>);
static_assert(!is_producer_handle_v<synthetic_overloaded_push>);
static_assert(!is_producer_handle_v<synthetic_non_const_ref_push>);
static_assert(!is_producer_handle_v<synthetic_by_value_push>);
static_assert(!is_producer_handle_v<synthetic_producer*>);

static_assert(std::is_same_v<producer_handle_value_t<synthetic_producer>, int>);
static_assert(std::is_same_v<producer_handle_value_t<synthetic_double_producer>, double>);
static_assert(std::is_same_v<producer_handle_value_t<synthetic_producer&>, int>);
static_assert(std::is_same_v<producer_handle_value_t<synthetic_producer const&>, int>);

// ── the context form of the two poles ───────────────────────────────

struct synthetic_ctx_consumer {
    template <class Ctx>
    [[nodiscard]] ::foundation::core::Option<int> try_pop(Ctx const&) noexcept {
        return {};
    }
};

struct synthetic_ctx_producer {
    using value_type = int;
    template <class Ctx>
    [[nodiscard]] bool try_push(Ctx const&, int const&) noexcept {
        return true;
    }
};

// The push of an owner, which moves and does not copy, takes it by move.
struct synthetic_owner {
    synthetic_owner() noexcept = default;
    synthetic_owner(synthetic_owner&&) noexcept = default;
    synthetic_owner(synthetic_owner const&) = delete("an owner has one holder");
    synthetic_owner& operator=(synthetic_owner&&) noexcept = default;
    synthetic_owner& operator=(synthetic_owner const&) = delete("an owner has one holder");
    ~synthetic_owner() = default;
};

struct synthetic_ctx_owner_producer {
    using value_type = synthetic_owner;
    template <class Ctx>
    [[nodiscard]] bool try_push(Ctx const&, synthetic_owner&&) noexcept {
        return true;
    }
};

struct synthetic_ctx_bool_pop {
    template <class Ctx>
    [[nodiscard]] bool try_pop(Ctx const&) noexcept {
        return false;
    }
};

struct synthetic_ctx_void_push {
    using value_type = int;
    template <class Ctx>
    void try_push(Ctx const&, int const&) noexcept {}
};

// A push that names no payload.
struct synthetic_ctx_unnamed_push {
    template <class Ctx>
    [[nodiscard]] bool try_push(Ctx const&, int const&) noexcept {
        return true;
    }
};

struct synthetic_ctx_hybrid {
    using value_type = int;
    template <class Ctx>
    [[nodiscard]] ::foundation::core::Option<int> try_pop(Ctx const&) noexcept {
        return {};
    }
    template <class Ctx>
    [[nodiscard]] bool try_push(Ctx const&, int const&) noexcept {
        return true;
    }
};

// A plain pop beside a context push, and a plain push beside a context pop.
struct synthetic_plain_pop_ctx_push {
    using value_type = int;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
    template <class Ctx>
    [[nodiscard]] bool try_push(Ctx const&, int const&) noexcept {
        return true;
    }
};

struct synthetic_ctx_pop_plain_push {
    template <class Ctx>
    [[nodiscard]] ::foundation::core::Option<int> try_pop(Ctx const&) noexcept {
        return {};
    }
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};

static_assert(is_ctx_consumer_handle_v<synthetic_ctx_consumer> && is_ctx_consumer_handle_v<synthetic_ctx_consumer&&>);
static_assert(is_ctx_producer_handle_v<synthetic_ctx_producer> && is_ctx_producer_handle_v<synthetic_ctx_producer&&>);
static_assert(is_ctx_producer_handle_v<synthetic_ctx_owner_producer>);

// The plain predicates read no context door, and the context predicates read
// no plain door.
static_assert(!is_consumer_handle_v<synthetic_ctx_consumer> && !is_producer_handle_v<synthetic_ctx_producer>);
static_assert(!is_ctx_consumer_handle_v<synthetic_consumer> && !is_ctx_producer_handle_v<synthetic_producer>);
static_assert(!is_ctx_consumer_handle_v<synthetic_ctx_producer> && !is_ctx_producer_handle_v<synthetic_ctx_consumer>);

static_assert(!is_ctx_consumer_handle_v<int> && !is_ctx_consumer_handle_v<void>);
static_assert(!is_ctx_producer_handle_v<int> && !is_ctx_producer_handle_v<void>);
static_assert(!is_ctx_consumer_handle_v<synthetic_ctx_bool_pop>);
static_assert(!is_ctx_producer_handle_v<synthetic_ctx_void_push>);
static_assert(!is_ctx_producer_handle_v<synthetic_ctx_unnamed_push>);

// A type that shows a door of both poles is no handle of either form.
static_assert(!is_ctx_consumer_handle_v<synthetic_ctx_hybrid> && !is_ctx_producer_handle_v<synthetic_ctx_hybrid>);
static_assert(!is_consumer_handle_v<synthetic_plain_pop_ctx_push>
              && !is_ctx_producer_handle_v<synthetic_plain_pop_ctx_push>);
static_assert(!is_ctx_consumer_handle_v<synthetic_ctx_pop_plain_push>
              && !is_producer_handle_v<synthetic_ctx_pop_plain_push>);

static_assert(is_stage_input_handle_v<synthetic_consumer> && is_stage_input_handle_v<synthetic_ctx_consumer>);
static_assert(is_stage_output_handle_v<synthetic_producer> && is_stage_output_handle_v<synthetic_ctx_producer>);
static_assert(!is_stage_input_handle_v<synthetic_ctx_hybrid> && !is_stage_output_handle_v<synthetic_ctx_hybrid>);
static_assert(std::is_same_v<stage_input_handle_value_t<synthetic_ctx_consumer&&>, int>);
static_assert(std::is_same_v<stage_input_handle_value_t<synthetic_double_consumer>, double>);
static_assert(std::is_same_v<stage_output_handle_value_t<synthetic_ctx_owner_producer&&>, synthetic_owner>);
static_assert(std::is_same_v<stage_output_handle_value_t<synthetic_double_producer>, double>);

// ── the single-writer poles ─────────────────────────────────────────

struct synthetic_writer {
    void publish(int const&) noexcept {}
};

// A reader whose load spins with no exit takes a context that owns Div, so
// its load is a template over the context.
struct synthetic_reader {
    template <class Ctx>
    [[nodiscard]] int load(Ctx const&) const noexcept {
        return 0;
    }
};

struct synthetic_swmr_hybrid {
    void publish(int const&) noexcept {}
    template <class Ctx>
    [[nodiscard]] int load(Ctx const&) const noexcept {
        return 0;
    }
};

// A reader whose load waits for nothing has the plain shape.  A plain load
// also keeps a publisher from the writer pole.
struct synthetic_plain_load {
    [[nodiscard]] int load() const noexcept { return 0; }
};

struct synthetic_plain_load_hybrid {
    void publish(int const&) noexcept {}
    [[nodiscard]] int load() const noexcept { return 0; }
};

struct synthetic_bool_publish {
    [[nodiscard]] bool publish(int const&) noexcept { return true; }
};

struct synthetic_by_value_publish {
    void publish(int) noexcept {}
};

struct synthetic_non_const_load {
    template <class Ctx>
    [[nodiscard]] int load(Ctx const&) noexcept {
        return 0;
    }
};

struct synthetic_void_load {
    template <class Ctx>
    void load(Ctx const&) const noexcept {}
};

struct synthetic_double_writer {
    void publish(double const&) noexcept {}
};

struct synthetic_double_reader {
    template <class Ctx>
    [[nodiscard]] double load(Ctx const&) const noexcept {
        return 0.0;
    }
};

static_assert(is_swmr_writer_v<synthetic_writer>);
static_assert(IsSwmrWriter<synthetic_writer>);
static_assert(is_swmr_writer_v<synthetic_double_writer>);
static_assert(is_swmr_writer_v<synthetic_writer&>);
static_assert(is_swmr_writer_v<synthetic_writer&&>);
static_assert(is_swmr_writer_v<synthetic_writer const&>);

static_assert(!is_swmr_writer_v<int>);
static_assert(!is_swmr_writer_v<void>);
static_assert(!is_swmr_writer_v<synthetic_reader>);
static_assert(!is_swmr_writer_v<synthetic_swmr_hybrid>);
static_assert(!is_swmr_writer_v<synthetic_bool_publish>);
static_assert(!is_swmr_writer_v<synthetic_by_value_publish>);
static_assert(!is_swmr_writer_v<synthetic_producer>);
static_assert(!is_swmr_writer_v<synthetic_value_pop>);
static_assert(!is_swmr_writer_v<synthetic_writer*>);

static_assert(is_swmr_reader_v<synthetic_reader>);
static_assert(IsSwmrReader<synthetic_reader>);
static_assert(is_swmr_reader_v<synthetic_double_reader>);
static_assert(is_swmr_reader_v<synthetic_reader&>);
static_assert(is_swmr_reader_v<synthetic_reader&&>);
static_assert(is_swmr_reader_v<synthetic_reader const&>);

static_assert(!is_swmr_reader_v<int>);
static_assert(!is_swmr_reader_v<void>);
static_assert(!is_swmr_reader_v<synthetic_writer>);
static_assert(!is_swmr_reader_v<synthetic_swmr_hybrid>);
static_assert(!is_swmr_reader_v<synthetic_non_const_load>);
static_assert(!is_swmr_reader_v<synthetic_void_load>);
static_assert(!is_swmr_reader_v<synthetic_producer>);
static_assert(!is_swmr_reader_v<synthetic_value_pop>);
static_assert(!is_swmr_reader_v<synthetic_reader*>);
static_assert(is_swmr_reader_v<synthetic_plain_load>);
static_assert(std::is_same_v<swmr_reader_value_t<synthetic_plain_load>, int>);
static_assert(!is_swmr_writer_v<synthetic_plain_load_hybrid> && !is_swmr_reader_v<synthetic_plain_load_hybrid>);

static_assert(std::is_same_v<swmr_writer_value_t<synthetic_writer>, int>);
static_assert(std::is_same_v<swmr_writer_value_t<synthetic_double_writer>, double>);
static_assert(std::is_same_v<swmr_writer_value_t<synthetic_writer const&>, int>);

static_assert(std::is_same_v<swmr_reader_value_t<synthetic_reader>, int>);
static_assert(std::is_same_v<swmr_reader_value_t<synthetic_double_reader>, double>);
static_assert(std::is_same_v<swmr_reader_value_t<synthetic_reader const&>, int>);

// ── the four poles are mutually exclusive ───────────────────────────
//
// Each synthetic above answers yes to exactly one predicate.  The four
// predicates share one header, so the whole matrix is one claim.

static_assert(is_consumer_handle_v<synthetic_consumer> && !is_producer_handle_v<synthetic_consumer>
              && !is_swmr_writer_v<synthetic_consumer> && !is_swmr_reader_v<synthetic_consumer>);
static_assert(!is_consumer_handle_v<synthetic_producer> && is_producer_handle_v<synthetic_producer>
              && !is_swmr_writer_v<synthetic_producer> && !is_swmr_reader_v<synthetic_producer>);
static_assert(!is_consumer_handle_v<synthetic_writer> && !is_producer_handle_v<synthetic_writer>
              && is_swmr_writer_v<synthetic_writer> && !is_swmr_reader_v<synthetic_writer>);
static_assert(!is_consumer_handle_v<synthetic_reader> && !is_producer_handle_v<synthetic_reader>
              && !is_swmr_writer_v<synthetic_reader> && is_swmr_reader_v<synthetic_reader>);

// ── the channel a handle names ──────────────────────────────────────

struct channel_a {};
struct channel_b {};

struct producer_on_a {
    using channel_type = channel_a;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
};
struct consumer_on_a {
    using channel_type = channel_a;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
};
struct consumer_on_b {
    using channel_type = channel_b;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
};

// A consumer and a producer on channel a that report their identity.
struct reporting_consumer_on_a {
    using channel_type = channel_a;
    [[nodiscard]] ::foundation::core::Option<int> try_pop() noexcept { return {}; }
    [[nodiscard]] ::foundation::ChannelIdentity<channel_a> channel_identity() const noexcept { return {}; }
};
struct reporting_producer_on_a {
    using channel_type = channel_a;
    [[nodiscard]] bool try_push(int const&) noexcept { return true; }
    [[nodiscard]] ::foundation::ChannelIdentity<channel_a> channel_identity() const noexcept { return {}; }
};

static_assert(NamesItsChannel<producer_on_a> && NamesItsChannel<consumer_on_b const&>);
static_assert(!NamesItsChannel<synthetic_producer>);
static_assert(HandlesShareChannel<producer_on_a, consumer_on_a>);
static_assert(!HandlesShareChannel<producer_on_a, consumer_on_b>, "one payload, two channels");
static_assert(!HandlesShareChannel<synthetic_producer, synthetic_consumer>,
              "a handle that names no channel meets none");
static_assert(ReportsChannelIdentity<reporting_consumer_on_a> && !ReportsChannelIdentity<consumer_on_a>);
static_assert(HandlesShareChannel<reporting_producer_on_a, reporting_consumer_on_a>);
static_assert(!HandlesShareChannel<producer_on_a, reporting_consumer_on_a>,
              "a handle that reports its identity meets no handle that hides it");

// ── the owner of a channel behind a body ────────────────────────────

// Two channels that do not move, and an end of the first one.
template <class Item>
struct pinned_channel : ::foundation::Pinned<pinned_channel<Item>> {
    static constexpr int channel_form = 0;
    using whole_tag = channel_a;
    Item item{};
};
using channel_of_int = pinned_channel<int>;
struct end_of_int {
    static constexpr int channel_form = 0;
};

template <class Part>
struct holds {
    Part part{};
};
using box_of_int = ::foundation::core::Box<channel_of_int>;
using box_of_holder = ::foundation::core::Box<holds<channel_of_int>>;

// A body with one capture, by value or by reference.  No code calls the two functions.
template <class Capture>
auto capture_value(Capture held) noexcept {
    return [held = static_cast<Capture&&>(held)]() noexcept {};
}
template <class Object>
auto capture_reference(Object& held) noexcept {
    return [&held]() noexcept {};
}
template <class Capture>
using value_body = decltype(capture_value(std::declval<Capture>()));
template <class Object>
using reference_body = decltype(capture_reference(std::declval<Object&>()));

// An owner that the body holds or can write is a hit, also behind a pointer, in a
// class that a capture names, in a closure behind a capture, and through a class that
// the owner owns.
static_assert(!ReachesNoOwnerOf<value_body<box_of_int>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_int>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<box_of_int*>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<reference_body<::foundation::core::Option<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<holds<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_holder>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<reference_body<::foundation::core::Box<holds<box_of_int>>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<reference_body<box_of_int>>, channel_of_int>);

// A reference to the channel, an end, a const owner, and an owner of a different
// class end no channel of the class.
static_assert(ReachesNoOwnerOf<reference_body<channel_of_int>, channel_of_int>
              && ReachesNoOwnerOf<value_body<end_of_int>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<holds<channel_of_int>>, channel_of_int>);
static_assert(ReachesNoOwnerOf<reference_body<box_of_int const>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<box_of_int>, pinned_channel<long>>);
// The walk goes one borrow deep, so it does not follow the pointer of an object.
static_assert(ReachesNoOwnerOf<reference_body<holds<box_of_int*>>, channel_of_int>);

// A const pointer and a const Ref still give a write of the owner, in a capture by value
// and by reference, and inside a class or an Option that the body holds.
struct ref_brand {};
using ref_of_box = ::foundation::core::Ref<box_of_int, ref_brand>;
static_assert(!ReachesNoOwnerOf<reference_body<box_of_int* const>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<box_of_int*>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<holds<box_of_int* const>>, channel_of_int>);
static_assert(!ReachesNoOwnerOf<value_body<ref_of_box>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<ref_of_box const>, channel_of_int>
              && !ReachesNoOwnerOf<value_body<::foundation::core::Option<ref_of_box>>, channel_of_int>);
// A pointer and a Ref of a const owner give no write.
static_assert(ReachesNoOwnerOf<value_body<box_of_int const*>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<box_of_int const* const>, channel_of_int>
              && ReachesNoOwnerOf<value_body<::foundation::core::Ref<box_of_int const, ref_brand>>, channel_of_int>);

// A class that the unit only declares is clear, also behind an owner, and the answer
// stops no build.
struct declared_only;
static_assert(ReachesNoOwnerOf<value_body<declared_only*>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<declared_only>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<holds<declared_only*>>, channel_of_int>);
// After the definition of the class, a second body that names it gets the answer of the
// definition.
struct declared_first;
static_assert(ReachesNoOwnerOf<value_body<declared_first*>, channel_of_int>);
struct declared_first {
    explicit declared_first(box_of_int&& wire) noexcept : wire_{static_cast<box_of_int&&>(wire)} {}

private:
    box_of_int wire_;
};
static_assert(!ReachesNoOwnerOf<reference_body<declared_first*>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<declared_first>, channel_of_int>);

// A HandoffSlot holds its value in raw words, and the gate reads that value too.
struct slot_filler {};
struct slot_role {};
template <class Value>
using slot_of = ::foundation::core::HandoffSlot<Value, slot_filler, slot_role>;
static_assert(!ReachesNoOwnerOf<reference_body<slot_of<box_of_int>>, channel_of_int>
              && !ReachesNoOwnerOf<reference_body<slot_of<holds<box_of_int>>>, channel_of_int>
              && ReachesNoOwnerOf<reference_body<slot_of<::foundation::core::Box<int>>>, channel_of_int>);

}  // namespace detail::handle_traits_self_test

}  // namespace fixy::concurrent
