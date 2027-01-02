#include <crucible/SchemaTable.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include "padding_bytes.h"
#include "write_section_overlap.h"
#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;
namespace source = ::fixy::tags::source;

static constexpr SchemaHash H(uint64_t v) { return SchemaHash{v}; }

// The inputs here are string literals in the source on constant hashes, so
// crucible produced them: they register as internal names.  The constructor
// of an internal name is consteval, so this helper is consteval too, and it
// takes only a constant hash and a text of the program image.
static consteval InternalSchemaName S(SchemaHash hash, ::fixy::TextView s) { return InternalSchemaName{hash, s}; }

static bool missing(::fixy::Option<InternedSchemaName> const& name) { return name.is_none(); }

// True when the table gives the expected characters.
static bool eq(::fixy::Option<InternedSchemaName> const& name, ::fixy::TextView expected) {
    return name.match([expected](InternedSchemaName const& found) noexcept { return found.value().view() == expected; },
                      [] noexcept { return false; });
}

// A registration into an open table always lands, on the hash of the name.
template <SchemaNameSource NameType>
static void reg(SchemaTable& t, SchemaTable::MutableView const& view, NameType const& name) {
    const bool was_registered = register_schema_name_in(t, kTest, view, name).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, was_registered);
}

// The Sanitized name of a name from outside, through the one door that
// gives it.  Each name of the cases passes the validator.
static SanitizedSchemaName sanitize_outside_name(SchemaHash hash, ::fixy::TextView name) {
    return sanitize_schema_name(hash, ::fixy::mint_tagged<source::External>(name))
        .expect("each name of the case passes the validator");
}

// The table admits exactly two types of a name, and a looked-up name claims
// neither of them: it is the table's interned copy.  A Sanitized tag that a
// retag gave, with no run of sanitize_schema_name, is no Sanitized name.
template <typename Tag>
using TaggedName = ::fixy::Tagged<::fixy::TextView, Tag>;
static_assert(SchemaNameSource<SanitizedSchemaName>);
static_assert(SchemaNameSource<InternalSchemaName>);
static_assert(!SchemaNameSource<TaggedName<source::Sanitized>>);
static_assert(!SchemaNameSource<TaggedName<source::External>>);
static_assert(!SchemaNameSource<TaggedName<source::ABIBoundary>>);
static_assert(!SchemaNameSource<InternedSchemaName>);
static_assert(std::is_same_v<InternedSchemaName::tag_type, source::Interned>);
static_assert(std::is_same_v<decltype(sanitize_schema_name(
                                 SchemaHash{1}, ::fixy::mint_tagged<source::External>(::fixy::TextView{"aten::mm"}))),
                             ::fixy::Result<SanitizedSchemaName, SchemaNameError>>);

template <typename NameType>
concept registers_name = requires(SchemaTable& t, WriteSection<SchemaTable>& s, SchemaTable::MutableView const& v,
                                  NameType const& n) { t.register_name(s, v, n); };
template <typename Tag>
concept registers_as = registers_name<TaggedName<Tag>>;
static_assert(registers_name<SanitizedSchemaName>);
static_assert(registers_name<InternalSchemaName>);
static_assert(!registers_as<source::FromInternal>, "a FromInternal tag can wrap a text of the run time");
static_assert(!registers_as<source::Sanitized>, "a retag to Sanitized skips sanitize_schema_name");
static_assert(!registers_as<source::External>, "a raw external name must not reach the table");
static_assert(!registers_as<source::ABIBoundary>, "a C ABI name must pass its boundary check first");

// The writer of a registration is the producer claim of a Vigil, or a
// context that owns Div, and the claim door of the section takes it.  The
// cold init context and the foreground context with no brand are neither.
template <typename Ctx>
concept enters_section_with = requires(SchemaTable& t, Ctx const& ctx) { t.try_enter_write_section(ctx); };
static_assert(enters_section_with<crucible::VigilFgCtx>);
static_assert(enters_section_with<::fixy::BgLoadCtx>);
static_assert(!enters_section_with<::fixy::ColdInitCtx>);
static_assert(!enters_section_with<::fixy::HotFgCtx>);

// An internal name has no default value, so each one comes from its
// consteval constructor.  The constructor takes the hash with the name, so
// no name exists apart from its hash, and a table takes no second hash.
static_assert(!std::is_default_constructible_v<InternalSchemaName>);
static_assert(!std::is_constructible_v<InternalSchemaName, TaggedName<source::FromInternal>>);
static_assert(!std::is_constructible_v<InternalSchemaName, ::fixy::TextView>);
static_assert(S(H(0x9), "aten::mm").hash() == H(0x9));

// A registration takes the name alone: a hash beside a name is no argument of
// the table.
template <typename NameType>
concept registers_with_separate_hash =
    requires(SchemaTable& t, WriteSection<SchemaTable>& s, SchemaTable::MutableView const& v, NameType const& n) {
        t.register_name(s, v, SchemaHash{1}, n);
    };
static_assert(!registers_with_separate_hash<InternalSchemaName>);
static_assert(!registers_with_separate_hash<SanitizedSchemaName>);

// The seal waits with no exit, so its context owns Div.
template <typename Ctx>
concept seals_with = requires(SchemaTable& t, Ctx const& ctx) { t.seal(ctx); };
static_assert(seals_with<::fixy::TestRunnerCtx> && seals_with<::fixy::InitLoadCtx>);
static_assert(!seals_with<::fixy::ColdInitCtx> && !seals_with<crucible::VigilFgCtx> && !seals_with<::fixy::HotFgCtx>);

// A writer door takes the write section of its own table type and no
// context, so a writer with no section does not compile.  A section of the
// late table reaches no door of the global table.
template <class Writer>
concept registers_name_with = requires(SchemaTable& table, Writer& writer, SchemaTable::MutableView const& view,
                                       InternalSchemaName const& name) { table.register_name(writer, view, name); };
static_assert(registers_name_with<WriteSection<SchemaTable>>);
static_assert(!registers_name_with<VigilFgCtx const>);
static_assert(!registers_name_with<::foundation::effects::Test const>);
static_assert(!registers_name_with<WriteSection<LateSchemaTable>>);

// The clear takes the proof of a reopen, which only the test context builds,
// and no context.
template <class Proof>
concept clears_with = requires(SchemaTable& table, Proof&& proof) { table.clear(static_cast<Proof&&>(proof)); };
static_assert(clears_with<TableReopen<SchemaTable>>);
static_assert(!clears_with<::foundation::effects::Test const&>);
static_assert(!clears_with<TableReopen<LateSchemaTable>>);

// A named table lends its entries, and a temporary table does not.
template <class Table>
concept lends_entries = requires { std::declval<Table>().entries(); };
static_assert(lends_entries<SchemaTable const&> && !lends_entries<SchemaTable>);

// The test context that lets a test reopen a table it reuses.
static ::foundation::effects::Test test_ctx() { return ::foundation::effects::testing::test(); }

// Empties a table that a test reuses and opens it again, with the proof of a
// reopen that the test context builds.
template <uint32_t Capacity, std::size_t PoolBytes>
static void clear_table(SchemaTableOf<Capacity, PoolBytes>& table) {
    table.clear(TableReopen<SchemaTableOf<Capacity, PoolBytes>>{test_ctx()});
}

// A mutable view asks for the context of a Vigil's producer claim.  These
// tests use no Vigil, so they take that context from the test door.
[[nodiscard]] static constexpr VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<Vigil>();
}

static void test_empty_lookup_returns_nullptr() {
    SchemaTable t;
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(H(0xDEAD))));
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.short_name(H(0xDEAD))));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 0);
    ::fixy::check::pass(kTest, "  test_empty:                     PASSED\n");
}

static void test_register_and_lookup() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x100), "aten::mm"));
    reg(t, mv, S(H(0x200), "aten::add.Tensor"));
    reg(t, mv, S(H(0x300), "aten::linear"));

    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x100)), "aten::mm"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x200)), "aten::add.Tensor"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x300)), "aten::linear"));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 3);
    ::fixy::check::pass(kTest, "  test_register_lookup:           PASSED\n");
}

static void test_short_name_strips_aten_prefix() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x100), "aten::mm"));
    reg(t, mv, S(H(0x200), "aten::scaled_dot_product_attention"));
    reg(t, mv, S(H(0x300), "prim::TupleConstruct"));  // non-aten

    CRUCIBLE_TEST_ASSERT(kTest, eq(t.short_name(H(0x100)), "mm"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.short_name(H(0x200)), "scaled_dot_product_attention"));
    // Non-aten names pass through unchanged.
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.short_name(H(0x300)), "prim::TupleConstruct"));
    ::fixy::check::pass(kTest, "  test_short_name:                PASSED\n");
}

// A second registration of one hash with the same name writes nothing.  The
// table keeps its first copy, so a looked-up name that a caller holds stays
// valid, and a lookup gives the same characters at the same address.
static void test_same_name_registers_once() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x42), "first"));
    const InternedSchemaName held = t.lookup(H(0x42)).expect("the hash is registered");
    reg(t, mv, S(H(0x42), "first"));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1);
    const InternedSchemaName again = t.lookup(H(0x42)).expect("the hash is registered");
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[reads-name-lookup]: the test reads a name of a lookup after a registration, which keeps the name")
    CRUCIBLE_TEST_ASSERT(kTest, held.value().view() == ::fixy::TextView{"first"});
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::foreign_c_str(again.value())
                                    == ::foundation::core::foreign_c_str(held.value()));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    ::fixy::check::pass(kTest, "  test_same_name_registers_once:  PASSED\n");
}

// Registers two names for one hash.
static void register_two_names_of_one_hash() noexcept {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x42), "first"));
    reg(t, mv, S(H(0x42), "second"));
}

// A name from outside the process can be wrong, so a different name of a
// held hash is refused with collision, and the table keeps its first name.
// The same name from outside registers as an internal name does.
static void test_outside_name_collision_is_refused() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x42), "first"));
    const SanitizedSchemaName other = sanitize_outside_name(H(0x42), "second");
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_schema_name_in(t, kTest, mv, other)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1 && eq(t.lookup(H(0x42)), "first"));
    const SanitizedSchemaName same = sanitize_outside_name(H(0x42), "first");
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name_in(t, kTest, mv, same).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1 && eq(t.lookup(H(0x42)), "first"));
    ::fixy::check::pass(kTest, "  test_outside_name_collision:    PASSED\n");
}

// A different internal name of a held hash is a collision of two schemas, a
// defect of the program, and the registration ends the process with the two
// names, in a child process of expect_dies.
static void test_other_name_of_one_hash_is_a_collision() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(test, register_two_names_of_one_hash,
                               ::fixy::TextView{"crucible: the schema hash 66 names two schemas, first and second"});
    ::fixy::check::pass(kTest, "  test_other_name_is_a_collision: PASSED\n");
}

// The name of operation i of the search test.
static ::fixy::FixedText<16> op_name(uint32_t i) {
    ::fixy::FixedText<16> name{};
    static_cast<void>(::fixy::format(name, "op_{}", i).expect("op_ and a 32-bit number fit in 16 characters"));
    return name;
}

// The hash of filler i of a full table.  Each hash of a filler is above the
// hash that the full table refuses.
static constexpr SchemaHash filler_hash(uint32_t i) { return H(0x1000 + i); }

// The most names from outside of a table of SCHEMA_TABLE_CAP names: the
// places before its room of internal names.
constexpr uint32_t kOutsideNames = SCHEMA_TABLE_CAP - SchemaTable::kInternalRoomNames;

// Registers the internal names of the room from Position to the end of a
// table of SCHEMA_TABLE_CAP names, each on the filler hash of its position.
// The hash of an internal name is a constant, so each position is a template
// argument.
template <uint32_t Position>
static void fill_room(SchemaTable& t, SchemaTable::MutableView const& view) {
    reg(t, view, S(filler_hash(Position), "aten::filler"));
    if constexpr (Position + 1 < SCHEMA_TABLE_CAP) fill_room<Position + 1>(t, view);
}

// Fills the table with SCHEMA_TABLE_CAP names.  The first kOutsideNames names
// are texts of the run time, so they come from outside, through
// sanitize_schema_name.  The internal names of the room take the rest.
static void fill_table(SchemaTable& t, SchemaTable::MutableView const& view) {
    for (uint32_t i = 0; i < kOutsideNames; ++i) {
        const ::fixy::FixedText<16> name = op_name(i);
        reg(t, view, sanitize_outside_name(filler_hash(i), name.view()));
    }
    fill_room<kOutsideNames>(t, view);
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == SCHEMA_TABLE_CAP);
}

// A full table refuses a new hash from outside with full, and the process
// lives.  The refused hash is below each held hash, so a refusal after the
// pass of the order would lose the entry of the largest hash.  The table keeps
// each name, and a held hash still gives its first name or a collision.
static void test_outside_name_at_full_table_is_refused() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    fill_table(t, mv);
    const SanitizedSchemaName outside = sanitize_outside_name(H(1), "aten::outside");
    CRUCIBLE_TEST_ASSERT(kTest, is_full(register_schema_name_in(t, kTest, mv, outside)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == SCHEMA_TABLE_CAP);
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(H(1))));
    const ::fixy::FixedText<16> first = op_name(0);
    const ::fixy::FixedText<16> last = op_name(kOutsideNames - 1);
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(filler_hash(0)), first.view()));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(filler_hash(kOutsideNames - 1)), last.view()));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(filler_hash(SCHEMA_TABLE_CAP - 1)), "aten::filler"));
    const SanitizedSchemaName same = sanitize_outside_name(filler_hash(0), first.view());
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name_in(t, kTest, mv, same).is_ok());
    const SanitizedSchemaName other = sanitize_outside_name(filler_hash(0), "aten::outside");
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_schema_name_in(t, kTest, mv, other)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == SCHEMA_TABLE_CAP);
    ::fixy::check::pass(kTest, "  test_outside_name_at_full_table: PASSED\n");
}

// Fills a table and registers one more internal name.
static void register_past_a_full_table() noexcept {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    fill_table(t, mv);
    reg(t, mv, S(H(1), "aten::one_too_many"));
}

// A full table has no place for an internal name, a defect of the program,
// and the registration ends the process with the reason, in a child process
// of expect_dies.
static void test_internal_name_at_full_table_ends_the_process() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test, register_past_a_full_table,
        ::fixy::TextView{"crucible: the schema table holds 512 of 512 names and 3666 of 131072 bytes of names, so it "
                         "has no place for the schema aten::one_too_many"});
    ::fixy::check::pass(kTest, "  test_internal_name_at_full_table: PASSED\n");
}

// Names from outside take the places of a table up to its room of internal
// names, and then each new one gets full.  An internal name still finds a
// place in the room, so no name from outside ends the process.  On the old
// table the names from outside took each place, and the internal name then
// ended the process: "the schema table holds 512 names, so it has no place
// for the schema aten::internal".
static void test_outside_names_leave_the_room_of_internal_names() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    uint32_t registered = 0;
    for (; registered <= SCHEMA_TABLE_CAP; ++registered) {
        const ::fixy::FixedText<16> name = op_name(registered);
        const SanitizedSchemaName outside = sanitize_outside_name(filler_hash(registered), name.view());
        if (!register_schema_name_in(t, kTest, mv, outside).is_ok()) break;
    }
    reg(t, mv, S(H(1), "aten::internal"));
    CRUCIBLE_TEST_ASSERT(kTest, registered == kOutsideNames);
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == kOutsideNames + 1 && eq(t.lookup(H(1)), "aten::internal"));
    ::fixy::check::pass(kTest, "  test_outside_names_leave_room:  PASSED\n");
}

static void test_binary_search_across_many() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    constexpr uint32_t N = 256;
    for (uint32_t i = 0; i < N; ++i) {
        // Deterministic but shuffled — test sort-on-insert.
        const uint64_t key = 0x9E3779B97F4A7C15ULL * (i + 1);
        const ::fixy::FixedText<16> name = op_name(i);
        reg(t, mv, sanitize_outside_name(SchemaHash{key}, name.view()));
    }
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == N);
    for (uint32_t i = 0; i < N; ++i) {
        const uint64_t key = 0x9E3779B97F4A7C15ULL * (i + 1);
        const ::fixy::FixedText<16> name = op_name(i);
        CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(SchemaHash{key}), name.view()));
    }
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(H(0xCAFEBABEDEADBEEFULL))));
    ::fixy::check::pass(kTest, "  test_binary_search:             PASSED\n");
}

static void test_global_table_convenience() {
    clear_table(global_schema_table);  // this table outlives the test
    const auto gv = global_schema_table.mint_mutable_view(grant_foreground()).expect("a cleared table is open");
    const bool was_registered = register_schema_name(kTest, gv, S(H(0xAA), "aten::relu")).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, was_registered);
    CRUCIBLE_TEST_ASSERT(kTest, eq(schema_name(H(0xAA)), "aten::relu"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(schema_short_name(H(0xAA)), "relu"));
    CRUCIBLE_TEST_ASSERT(kTest, missing(schema_name(H(0xBB))));
    clear_table(global_schema_table);
    ::fixy::check::pass(kTest, "  test_global_helpers:            PASSED\n");
}

// No door gives an empty name.  The validator refuses an empty name from
// outside, and the consteval constructor of an internal name refuses one at
// compile time.
static void test_empty_name_is_refused() {
    SchemaTable t;
    CRUCIBLE_TEST_ASSERT(kTest,
                         sanitize_schema_name(H(0x77), ::fixy::mint_tagged<source::External>(::fixy::TextView{})).err()
                             == ::fixy::some(SchemaNameError::empty));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(H(0x77))));
    ::fixy::check::pass(kTest, "  test_empty_name:                PASSED\n");
}

// An internal name of two parts is the name, a dot and the overload.  The same
// parts again, and the full name as one text, are the same name of the hash,
// so the table keeps one entry.  The overload of an empty overload adds no dot.
static void test_internal_name_of_two_parts() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    constexpr InternalSchemaName add_tensor{H(0x61),
                                            ::fixy::side_as<side::SchemaBaseName>(::fixy::TextView{"aten::add"}),
                                            ::fixy::side_as<side::SchemaOverload>(::fixy::TextView{"Tensor"})};
    constexpr InternalSchemaName relu{H(0x62), ::fixy::side_as<side::SchemaBaseName>(::fixy::TextView{"aten::relu"}),
                                      ::fixy::side_as<side::SchemaOverload>(::fixy::TextView{})};
    reg(t, mv, add_tensor);
    reg(t, mv, add_tensor);
    reg(t, mv, S(H(0x61), "aten::add.Tensor"));
    reg(t, mv, relu);
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x61)), "aten::add.Tensor"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.short_name(H(0x61)), "add.Tensor"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x62)), "aten::relu"));
    const SanitizedSchemaName other_overload = sanitize_outside_name(H(0x61), "aten::add.Scalar");
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_schema_name_in(t, kTest, mv, other_overload)));
    const SanitizedSchemaName no_overload = sanitize_outside_name(H(0x61), "aten::add");
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_schema_name_in(t, kTest, mv, no_overload)));
    ::fixy::check::pass(kTest, "  test_internal_name_of_two_parts: PASSED\n");
}

// Registers an internal name of two parts on the hash of a different full
// name.
static void register_other_overload_of_one_hash() noexcept {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x63), "aten::add.Tensor"));
    reg(t, mv,
        InternalSchemaName{H(0x63), ::fixy::side_as<side::SchemaBaseName>(::fixy::TextView{"aten::add"}),
                           ::fixy::side_as<side::SchemaOverload>(::fixy::TextView{"Scalar"})});
}

// A second internal name of one hash is a collision, a defect of the
// program, and the registration ends the process with the reason, in a child
// process of expect_dies.  A name on the hash zero, with no character or with
// a zero is a refusal of the compile (the fixtures neg_schema_internal_name_*).
static void test_refused_internal_name_ends_the_process() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test, register_other_overload_of_one_hash,
        ::fixy::TextView{"crucible: the schema hash 99 names two schemas, aten::add.Tensor and aten::add.Scalar"});
    ::fixy::check::pass(kTest, "  test_refused_internal_name:     PASSED\n");
}

static void test_default_is_mutable_and_seal_flips() {
    SchemaTable t;
    CRUCIBLE_TEST_ASSERT(kTest, !t.is_sealed());
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, t.is_sealed());
    // Idempotent: re-seal keeps the state sealed.
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, t.is_sealed());
    ::fixy::check::pass(kTest, "  test_seal_flips:                PASSED\n");
}

static void test_sealed_table_mints_no_mutable_view() {
    // The check is a plain branch, so it holds in a build with NDEBUG as
    // well: a sealed table hands out no view that could write to it.
    SchemaTable t;
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, t.mint_mutable_view(grant_foreground()).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 0);
    ::fixy::check::pass(kTest, "  test_sealed_no_mutable_view:    PASSED\n");
}

static void test_clear_resets_seal() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0xAB), "aten::matmul"));
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, t.is_sealed());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1);

    clear_table(t);
    CRUCIBLE_TEST_ASSERT(kTest, !t.is_sealed());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 0);
    // After clear, the table is Mutable again — register works.
    const auto mv_after_clear = t.mint_mutable_view(grant_foreground()).expect("a cleared table is open");
    reg(t, mv_after_clear, S(H(0xCD), "aten::add"));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0xCD)), "aten::add"));
    ::fixy::check::pass(kTest, "  test_clear_resets_seal:         PASSED\n");
}

static void test_write_after_seal_through_an_older_view_is_refused() {
    // The view proves only that the table was open when it was minted.  A
    // seal that lands between the mint and the write must refuse the write.
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x10), "aten::before"));
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, is_sealed_refusal(register_schema_name_in(t, kTest, mv, S(H(0x20), "aten::after"))));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(H(0x20))));
    // A write to an existing hash is refused too, and keeps the old name.
    CRUCIBLE_TEST_ASSERT(kTest, is_sealed_refusal(register_schema_name_in(t, kTest, mv, S(H(0x10), "aten::renamed"))));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x10)), "aten::before"));
    ::fixy::check::pass(kTest, "  test_write_after_seal_refused:  PASSED\n");
}

static void test_typed_register_with_mutable_view() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0xBEEF), "aten::conv2d"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0xBEEF)), "aten::conv2d"));
    ::fixy::check::pass(kTest, "  test_typed_register:            PASSED\n");
}

static void test_sanitized_boundary_name_registers() {
    // A name from the C ABI registers only after the boundary check, which
    // sanitize_schema_name runs, and which its Sanitized name records.
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    const SanitizedSchemaName sanitized =
        sanitize_schema_name(H(0xAB1), ::fixy::mint_tagged<source::ABIBoundary>(::fixy::TextView{"aten::from_abi"}))
            .expect("a valid name of the C interface passes");
    CRUCIBLE_TEST_ASSERT(kTest, sanitized.hash() == H(0xAB1));
    reg(t, mv, sanitized);
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0xAB1)), "aten::from_abi"));
    ::fixy::check::pass(kTest, "  test_sanitized_boundary_name:   PASSED\n");
}

static void test_lookup_works_post_seal() {
    // Sealing stops writers, not readers.  Lookup is the background
    // thread's path and has to keep working afterwards.
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x111), "aten::sum"));
    reg(t, mv, S(H(0x222), "aten::mean"));
    // An open table gives no sealed view.
    CRUCIBLE_TEST_ASSERT(kTest, t.mint_sealed_view().is_none());
    t.seal(kTest);

    const auto sv = t.mint_sealed_view().expect("a sealed table gives a sealed view");
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(sv, H(0x111)), "aten::sum"));
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.short_name(H(0x222)), "mean"));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 2);
    (void)sv;
    ::fixy::check::pass(kTest, "  test_lookup_post_seal:          PASSED\n");
}

// The writer of a Vigil's producer claim takes the section with one
// compare-exchange.  It registers into an open table, and it gets the refusal
// sealed from a table that a seal closed after the mint of its view.
static void test_sole_writer_registers_with_one_exchange() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name_in(t, grant_foreground(), mv, S(H(0x51), "aten::sole")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(0x51)), "aten::sole"));
    t.seal(kTest);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_sealed_refusal(register_schema_name_in(t, grant_foreground(), mv, S(H(0x52), "aten::late"))));
    ::fixy::check::pass(kTest, "  test_sole_writer:               PASSED\n");
}

// A second writer in the section breaks the claim of one writer.  The inner
// entry of the writer of the producer claim finds the section held, and it
// ends the process, in a child process of expect_dies.
static void enter_the_held_section_as_the_sole_writer() noexcept {
    SchemaTable table;
    static_cast<void>(table.try_enter_write_section(kTest).match(
        [&table](WriteSection<SchemaTable> /*held*/) noexcept {
            return table.try_enter_write_section(grant_foreground()).is_some();
        },
        [] noexcept { return false; }));
}

static void test_second_writer_beside_the_sole_writer_ends_the_process() {
    ::fixy::check::expect_dies(kTest, enter_the_held_section_as_the_sole_writer,
                               ::fixy::TextView{"two writers entered the write section of a table"});
    ::fixy::check::pass(kTest, "  test_second_writer_ends:        PASSED\n");
}

// Takes the section away from its caller.  The move leaves the section of
// the caller with no binding.  The rule use-after-move reads no move through
// a callee that takes the section by an lvalue reference.  The kind moved-use
// of the rule view-escape refuses the use after the call, so the use stands in
// a PROBE region, and the precondition of a writer door refuses it at run time.
static void take_section_away(WriteSection<SchemaTable>& section) noexcept {
    WriteSection<SchemaTable> const taken{std::move(section)};
}

// A writer door refuses a section that a move emptied, in a child process of
// expect_dies.  The end of the taken section gave the phase back, so the
// moved-from section names no seal.
static void register_through_a_moved_section() noexcept {
    SchemaTable table;
    const auto view = table.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    static_cast<void>(table.try_enter_write_section(kTest).match(
        [&table, &view](WriteSection<SchemaTable> section) noexcept {
            take_section_away(section);
            CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[register-moved-section](moved-use): a writer door refuses a section that a move emptied")
            bool const is_registered = table.register_name(section, view, S(H(0x61), "aten::moved")).is_ok();
            CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            return is_registered;
        },
        [] noexcept { return false; }));
}

static void test_writer_door_refuses_a_moved_section() {
    ::fixy::check::expect_dies(kTest, register_through_a_moved_section,
                               ::fixy::TextView{"contract violation: section.names(seal_)"});
    ::fixy::check::pass(kTest, "  test_moved_section_refused:     PASSED\n");
}

// Two writers on two threads take the section of one table again and again,
// and no two sections of the table exist at once (write_section_overlap.h).
static void test_two_sections_never_overlap() {
    SchemaTable table;
    const crucible::test::SectionOverlap counted = crucible::test::run_two_writers(table);
    CRUCIBLE_TEST_ASSERT(kTest, counted.taken == 2 * crucible::test::kSectionRounds);
    CRUCIBLE_TEST_ASSERT(kTest, counted.overlaps == 0 && counted.inside == 0);
    ::fixy::check::pass(kTest, "  test_two_sections_never_overlap: PASSED\n");
}

// The validator of a name from outside takes a name of a boundary tag only:
// a name that crossed no boundary, or that passed it, does not go through it.
static_assert(SchemaNameBoundary<source::External> && SchemaNameBoundary<source::ABIBoundary>);
static_assert(!SchemaNameBoundary<source::Sanitized> && !SchemaNameBoundary<source::FromInternal>);

// The refusal of sanitize_schema_name for a name of the tag External, or no
// value when it gives the Sanitized name.
static ::fixy::Option<SchemaNameError> refusal_of(SchemaHash hash, ::fixy::TextView name) {
    return sanitize_schema_name(hash, ::fixy::mint_tagged<source::External>(name)).err();
}

// sanitize_schema_name refuses a hash of zero, an empty name, a name past
// SCHEMA_NAME_MAX characters and a name that holds a zero, and it gives each
// other name with its characters.  A name of the C interface passes the same
// checks.
static void test_sanitize_schema_name_refuses_each_bad_name() {
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0), "aten::x") == ::fixy::some(SchemaNameError::zero_hash));
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0x7), ::fixy::TextView{}) == ::fixy::some(SchemaNameError::empty));
    ::fixy::FixedText<SCHEMA_NAME_MAX + 1> longest{};
    for (std::size_t character = 0; character < SCHEMA_NAME_MAX; ++character) {
        CRUCIBLE_TEST_ASSERT(kTest, longest.append('n').is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0x7), longest.view()).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, longest.append('n').is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0x7), longest.view()) == ::fixy::some(SchemaNameError::too_long));
    ::fixy::FixedText<8> leading_zero{};
    ::fixy::FixedText<8> inner_zero{};
    CRUCIBLE_TEST_ASSERT(kTest, leading_zero.append('\0').is_ok() && leading_zero.append('x').is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, inner_zero.append('y').is_ok() && inner_zero.append('\0').is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0x7), leading_zero.view()) == ::fixy::some(SchemaNameError::holds_zero));
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(H(0x7), inner_zero.view()) == ::fixy::some(SchemaNameError::holds_zero));
    const SanitizedSchemaName from_abi =
        sanitize_schema_name(H(0x7), ::fixy::mint_tagged<source::ABIBoundary>(::fixy::TextView{"aten::abi"}))
            .expect("a valid name of the C interface passes");
    CRUCIBLE_TEST_ASSERT(kTest, from_abi.parts().name() == ::fixy::TextView{"aten::abi"});
    ::fixy::check::pass(kTest, "  test_sanitize_schema_name:      PASSED\n");
}

// One name of a walk of register_names.
struct WalkName {
    SchemaHash hash{};
    ::fixy::TextView name{};
};

// Registers the names of a walk through register_names.  Each name goes
// through sanitize_schema_name, as a name from outside does.
template <std::size_t Count>
static SchemaRegistration register_walk(SchemaTable& t, SchemaTable::MutableView const& view,
                                        ::fixy::FixedArray<WalkName, Count> const& names) {
    const auto walk_names = [&names](AddSchemaName const& add_name) noexcept {
        for (const WalkName& entry : names) {
            add_name(sanitize_outside_name(entry.hash, entry.name));
        }
    };
    return t.try_enter_write_section(kTest).match(
        [&t, &view, &walk_names](WriteSection<SchemaTable> section) {
            return t.register_names(section, view, walk_names);
        },
        [] { return SchemaRegistration{::fixy::err(SchemaRefusal::sealed)}; });
}

// register_names writes each name of a walk or none.  A walk that gives a
// held hash a different name, a walk that gives one hash two times, and a walk
// of more new hashes than the table has places for write nothing, also not
// the names before the refused one.  A walk of held names and new names
// writes each new name, also into the last place.  A sealed table refuses the
// walk.
static void test_register_names_writes_each_name_or_none() {
    SchemaTable t;
    const auto mv = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    reg(t, mv, S(H(0x42), "first"));
    const ::fixy::FixedArray<WalkName, 2> held_hash_renamed{WalkName{.hash = H(0x41), .name = "aten::a"},
                                                            WalkName{.hash = H(0x42), .name = "second"}};
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_walk(t, mv, held_hash_renamed)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1 && missing(t.lookup(H(0x41))) && eq(t.lookup(H(0x42)), "first"));
    const ::fixy::FixedArray<WalkName, 2> hash_two_times{WalkName{.hash = H(0x43), .name = "aten::b"},
                                                         WalkName{.hash = H(0x43), .name = "aten::b"}};
    CRUCIBLE_TEST_ASSERT(kTest, is_collision(register_walk(t, mv, hash_two_times)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 1 && missing(t.lookup(H(0x43))));
    const ::fixy::FixedArray<WalkName, 2> held_and_new{WalkName{.hash = H(0x42), .name = "first"},
                                                       WalkName{.hash = H(0x44), .name = "aten::c"}};
    CRUCIBLE_TEST_ASSERT(kTest, register_walk(t, mv, held_and_new).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == 2 && eq(t.lookup(H(0x44)), "aten::c"));

    // The table takes fillers until it has one place for a name from outside.
    for (uint32_t i = 0; t.count() < kOutsideNames - 1; ++i) {
        const ::fixy::FixedText<16> name = op_name(i);
        reg(t, mv, sanitize_outside_name(filler_hash(i), name.view()));
    }
    const ::fixy::FixedArray<WalkName, 2> two_new{WalkName{.hash = H(0x45), .name = "aten::d"},
                                                  WalkName{.hash = H(0x46), .name = "aten::e"}};
    CRUCIBLE_TEST_ASSERT(kTest, is_full(register_walk(t, mv, two_new)));
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == kOutsideNames - 1 && missing(t.lookup(H(0x45))));
    const ::fixy::FixedArray<WalkName, 2> held_and_last{WalkName{.hash = H(0x44), .name = "aten::c"},
                                                        WalkName{.hash = H(0x45), .name = "aten::d"}};
    CRUCIBLE_TEST_ASSERT(kTest, register_walk(t, mv, held_and_last).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == kOutsideNames && eq(t.lookup(H(0x45)), "aten::d"));

    t.seal(kTest);
    const ::fixy::FixedArray<WalkName, 1> held_only{WalkName{.hash = H(0x42), .name = "first"}};
    CRUCIBLE_TEST_ASSERT(kTest, is_sealed_refusal(register_walk(t, mv, held_only)));
    ::fixy::check::pass(kTest, "  test_register_names_or_none:    PASSED\n");
}

// The late table holds LATE_SCHEMA_TABLE_CAP names, so it takes names from
// outside past the 512 places of the global table.  The hashes come in no
// order, so each new name moves the entries of the larger hashes, and a name
// that a lookup gave before those moves keeps its characters.  The old late
// table refused the 513th name with full.
static void test_late_table_holds_many_names() {
    LateSchemaTable& late = late_schema_table;
    clear_table(late);
    const auto view = late.mint_mutable_view(grant_foreground()).expect("nothing seals the late table");
    constexpr uint64_t kSpread = 0x9E3779B97F4A7C15ULL;
    constexpr uint32_t kNames = 2 * SCHEMA_TABLE_CAP + 76;
    const auto hash_at = [](uint32_t i) noexcept { return SchemaHash{kSpread * (uint64_t{i} + 1)}; };
    ::fixy::Option<InternedSchemaName> first = ::fixy::none;
    for (uint32_t i = 0; i < kNames; ++i) {
        const ::fixy::FixedText<16> name = op_name(i);
        const bool was_registered =
            register_schema_name_in(late, kTest, view, sanitize_outside_name(hash_at(i), name.view())).is_ok();
        CRUCIBLE_TEST_ASSERT(kTest, was_registered);
        if (i == 0) first = late.lookup(hash_at(0));
    }
    CRUCIBLE_TEST_ASSERT(kTest, late.count() == kNames);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[late-table-holds-many-names]: the test reads a name of a lookup after a registration, which keeps the name")
    CRUCIBLE_TEST_ASSERT(kTest, eq(first, "op_0"));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    for (uint32_t i = 0; i < kNames; ++i) {
        const ::fixy::FixedText<16> name = op_name(i);
        CRUCIBLE_TEST_ASSERT(kTest, eq(late.lookup(hash_at(i)), name.view()));
    }
    clear_table(late);
    ::fixy::check::pass(kTest, "  test_late_table_holds_many:     PASSED\n");
}

// The late table holds at most the bytes of its pool, each name with its
// zero, and names from outside stop at that bound minus the room of internal
// names.  Names of SCHEMA_NAME_MAX characters reach it far below the capacity
// of the table.  Then a new name from outside, long or short, gets full, the
// table keeps each name that it holds, and an internal name still finds a
// place.
static void test_late_table_refuses_names_past_its_bytes() {
    LateSchemaTable& late = late_schema_table;
    clear_table(late);
    const auto view = late.mint_mutable_view(grant_foreground()).expect("nothing seals the late table");
    ::fixy::FixedText<SCHEMA_NAME_MAX> longest{};
    for (std::size_t character = 0; character < SCHEMA_NAME_MAX; ++character) {
        CRUCIBLE_TEST_ASSERT(kTest, longest.append('n').is_ok());
    }
    uint32_t registered = 0;
    for (; registered < LATE_SCHEMA_TABLE_CAP; ++registered) {
        const SchemaHash hash = filler_hash(registered);
        if (!register_schema_name_in(late, kTest, view, sanitize_outside_name(hash, longest.view())).is_ok()) break;
    }
    constexpr std::size_t kStoredBytes = SCHEMA_NAME_MAX + 1;
    CRUCIBLE_TEST_ASSERT(
        kTest,
        registered == (LateSchemaTable::kPoolBytes.raw() - LateSchemaTable::kInternalRoomBytes.raw()) / kStoredBytes);
    CRUCIBLE_TEST_ASSERT(kTest, late.name_bytes() == ::fixy::ByteCount{registered * kStoredBytes});
    const SchemaHash next = filler_hash(registered);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_full(register_schema_name_in(late, kTest, view, sanitize_outside_name(next, longest.view()))));
    CRUCIBLE_TEST_ASSERT(
        kTest, is_full(register_schema_name_in(late, kTest, view, sanitize_outside_name(H(1), "aten::short"))));
    CRUCIBLE_TEST_ASSERT(kTest, late.count() == registered && missing(late.lookup(H(1))));
    CRUCIBLE_TEST_ASSERT(kTest, eq(late.lookup(filler_hash(0)), longest.view()));
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name_in(late, kTest, view, S(H(2), "aten::internal")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, eq(late.lookup(H(2)), "aten::internal"));
    clear_table(late);
    ::fixy::check::pass(kTest, "  test_late_table_bytes_bound:    PASSED\n");
}

// The global table holds at most the bytes of its pool, as the late table
// does.  Names of 4095 characters fill the pool to the bound of names from
// outside far below the 512 places of the table.  Then a new name from
// outside gets full, and an internal name still finds a place in the room.
static void test_global_table_refuses_names_past_its_pool() {
    SchemaTable t;
    const auto view = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    constexpr std::size_t kLength = 4095;
    ::fixy::FixedText<kLength> name{};
    for (std::size_t character = 0; character < kLength; ++character) {
        CRUCIBLE_TEST_ASSERT(kTest, name.append('g').is_ok());
    }
    uint32_t registered = 0;
    for (; registered < SCHEMA_TABLE_CAP; ++registered) {
        if (!register_schema_name_in(t, kTest, view, sanitize_outside_name(filler_hash(registered), name.view()))
                 .is_ok())
            break;
    }
    constexpr std::size_t kStoredBytes = kLength + 1;
    CRUCIBLE_TEST_ASSERT(
        kTest, registered == (SchemaTable::kPoolBytes.raw() - SchemaTable::kInternalRoomBytes.raw()) / kStoredBytes);
    CRUCIBLE_TEST_ASSERT(kTest, registered < SCHEMA_TABLE_CAP);
    CRUCIBLE_TEST_ASSERT(kTest, t.name_bytes() == ::fixy::ByteCount{registered * kStoredBytes});
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_full(register_schema_name_in(t, kTest, view, sanitize_outside_name(H(1), "aten::short"))));
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name_in(t, kTest, view, S(H(2), "aten::internal")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, eq(t.lookup(H(2)), "aten::internal"));
    ::fixy::check::pass(kTest, "  test_global_table_pool_bound:   PASSED\n");
}

// A name of SCHEMA_NAME_MAX characters, 2^16 - 1.  A copy of it with its zero
// takes 64 KiB of a pool, and each pool holds a whole count of such copies.
// Each append doubles the text, so the build of the constant takes 16
// copies, not one append for each character.
static constexpr ::fixy::FixedText<SCHEMA_NAME_MAX> kLongestName = [] {
    ::fixy::FixedText<SCHEMA_NAME_MAX> text{"i"};
    while (2 * text.size() <= SCHEMA_NAME_MAX)
        text.append(text.view()).expect("the double fits the text");
    const ::fixy::TextView rest =
        text.view().window(0, SCHEMA_NAME_MAX - text.size()).expect("the rest is a part of the text");
    text.append(rest).expect("the rest fills the text");
    return text;
}();

// The count of copies of kLongestName that fill the pool of Table.
template <class Table>
inline constexpr uint32_t kLongestInPool = static_cast<uint32_t>(Table::kPoolBytes.raw() / (SCHEMA_NAME_MAX + 1));

// Registers a copy of kLongestName on the filler hash of each position
// from Position to kLongestInPool<Table> - 1.  The hash of an internal name is
// a constant, so the walk is a recursion at compile time.
template <class Table, uint32_t Position>
static void register_longest_from(Table& table, typename Table::MutableView const& view) noexcept {
    if constexpr (Position < kLongestInPool<Table>) {
        const bool was_registered =
            register_schema_name_in(table, kTest, view, S(filler_hash(Position), kLongestName.view())).is_ok();
        CRUCIBLE_TEST_ASSERT(kTest, was_registered);
        register_longest_from<Table, Position + 1>(table, view);
    }
}

// Fills the pool of table to its last byte with copies of kLongestName,
// each on its own hash, and then registers one more internal name.
template <class Table>
static void register_past_the_pool_of(Table& table) noexcept {
    const auto view = table.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    register_longest_from<Table, 0>(table, view);
    CRUCIBLE_TEST_ASSERT(kTest, table.name_bytes() == Table::kPoolBytes);
    static_cast<void>(register_schema_name_in(table, kTest, view, S(H(1), "aten::past_the_pool")));
}

static void register_past_the_global_pool() noexcept {
    SchemaTable t;
    register_past_the_pool_of(t);
}

static void register_past_the_late_pool() noexcept {
    clear_table(late_schema_table);
    register_past_the_pool_of(late_schema_table);
}

// An internal name fills the pool of each table to its last byte, and then a
// pool with no room for an internal name ends the process with the reason,
// in a child process of expect_dies, as a table with no free place does.
static void test_internal_name_past_each_pool_ends_the_process() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test, register_past_the_global_pool,
        ::fixy::TextView{"crucible: the schema table holds 2 of 512 names and 131072 of 131072 bytes of names, so it "
                         "has no place for the schema aten::past_the_pool"});
    ::fixy::check::expect_dies(
        test, register_past_the_late_pool,
        ::fixy::TextView{"crucible: the schema table holds 32 of 65536 names and 2097152 of 2097152 bytes of names, so "
                         "it has no place for the schema aten::past_the_pool"});
    ::fixy::check::pass(kTest, "  test_internal_name_past_pool:   PASSED\n");
}

// The part of the global pool for names from outside holds at least one name
// of SCHEMA_NAME_MAX characters, because a trace file can hold such a name.
// Such names fill that part to its bound, and then the next one gets full,
// and the table keeps each name that it holds.
static void test_global_table_takes_the_longest_outside_name() {
    SchemaTable t;
    const auto view = t.mint_mutable_view(grant_foreground()).expect("an open table mints a mutable view");
    uint32_t registered = 0;
    for (; registered < SCHEMA_TABLE_CAP; ++registered) {
        const SanitizedSchemaName longest = sanitize_outside_name(filler_hash(registered), kLongestName.view());
        if (!register_schema_name_in(t, kTest, view, longest).is_ok()) break;
    }
    constexpr std::size_t kStoredBytes = SCHEMA_NAME_MAX + 1;
    CRUCIBLE_TEST_ASSERT(kTest, registered >= 1);
    CRUCIBLE_TEST_ASSERT(
        kTest, registered == (SchemaTable::kPoolBytes.raw() - SchemaTable::kInternalRoomBytes.raw()) / kStoredBytes);
    CRUCIBLE_TEST_ASSERT(kTest, t.count() == registered && eq(t.lookup(filler_hash(0)), kLongestName.view()));
    CRUCIBLE_TEST_ASSERT(kTest, missing(t.lookup(filler_hash(registered))));
    ::fixy::check::pass(kTest, "  test_global_takes_longest_name: PASSED\n");
}

// The sealed global table holds aten::global on a hash, and then an internal
// name of the same hash registers late with another name.
static void register_other_internal_name_of_a_global_hash() noexcept {
    clear_table(global_schema_table);
    clear_table(late_schema_table);
    const auto gv = global_schema_table.mint_mutable_view(grant_foreground()).expect("a cleared table is open");
    reg(global_schema_table, gv, S(H(0x5A), "aten::global"));
    global_schema_table.seal(kTest);
    static_cast<void>(register_schema_name(grant_foreground(), S(H(0x5A), "aten::internal_other")));
}

// A hash that the sealed global table holds keeps its name there.  A late
// registration of the same name writes nothing, and a different name from
// outside gets collision, as in one table.  A different internal name ends
// the process with the two names.  On the old code the late table took the
// different name, so the lookup gave aten::global for an op that recorded
// aten::other, and the export skipped aten::other.
static void test_late_name_of_a_held_global_hash_is_a_collision() {
    clear_table(global_schema_table);
    clear_table(late_schema_table);
    const auto gv = global_schema_table.mint_mutable_view(grant_foreground()).expect("a cleared table is open");
    reg(global_schema_table, gv, S(H(0x5A), "aten::global"));
    global_schema_table.seal(kTest);
    CRUCIBLE_TEST_ASSERT(
        kTest, is_collision(register_schema_name(grant_foreground(), sanitize_outside_name(H(0x5A), "aten::other"))));
    CRUCIBLE_TEST_ASSERT(
        kTest, register_schema_name(grant_foreground(), sanitize_outside_name(H(0x5A), "aten::global")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, register_schema_name(grant_foreground(), S(H(0x5A), "aten::global")).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, late_schema_table.count() == 0 && eq(schema_name(H(0x5A)), "aten::global"));
    clear_table(global_schema_table);
    ::fixy::check::expect_dies(
        kTest, register_other_internal_name_of_a_global_hash,
        ::fixy::TextView{"crucible: the schema hash 90 names two schemas, aten::global and aten::internal_other"});
    ::fixy::check::pass(kTest, "  test_late_name_of_global_hash:  PASSED\n");
}

// A table holds 512 entries, and each padding byte of an entry costs one
// store at each initialization of an automatic table (padding_bytes.h).
static void test_entry_has_no_padding_byte() {
    crucible::test::expect_no_padding_byte<^^SchemaEntry>(kTest);
    ::fixy::check::pass(kTest, "  test_entry_has_no_padding_byte: PASSED\n");
}

int main() {
    test_empty_lookup_returns_nullptr();
    test_register_and_lookup();
    test_short_name_strips_aten_prefix();
    test_same_name_registers_once();
    test_other_name_of_one_hash_is_a_collision();
    test_outside_name_collision_is_refused();
    test_binary_search_across_many();
    test_outside_name_at_full_table_is_refused();
    test_internal_name_at_full_table_ends_the_process();
    test_outside_names_leave_the_room_of_internal_names();
    test_global_table_convenience();
    test_empty_name_is_refused();
    test_internal_name_of_two_parts();
    test_refused_internal_name_ends_the_process();
    test_default_is_mutable_and_seal_flips();
    test_sealed_table_mints_no_mutable_view();
    test_clear_resets_seal();
    test_write_after_seal_through_an_older_view_is_refused();
    test_typed_register_with_mutable_view();
    test_sanitized_boundary_name_registers();
    test_lookup_works_post_seal();
    test_sole_writer_registers_with_one_exchange();
    test_second_writer_beside_the_sole_writer_ends_the_process();
    test_writer_door_refuses_a_moved_section();
    test_two_sections_never_overlap();
    test_sanitize_schema_name_refuses_each_bad_name();
    test_register_names_writes_each_name_or_none();
    test_late_table_holds_many_names();
    test_late_table_refuses_names_past_its_bytes();
    test_global_table_refuses_names_past_its_pool();
    test_internal_name_past_each_pool_ends_the_process();
    test_global_table_takes_the_longest_outside_name();
    test_late_name_of_a_held_global_hash_is_a_collision();
    test_entry_has_no_padding_byte();
    ::fixy::check::pass(kTest, "test_schema_table: 31 groups, all passed\n");
    return 0;
}
