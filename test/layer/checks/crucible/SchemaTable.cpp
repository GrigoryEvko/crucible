// The compile-time checks of crucible/SchemaTable.h.

#include <crucible/SchemaTable.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

#include <type_traits>
#include <utility>

namespace crucible {

// An entry names the place of its name in the pool of its table and holds no
// storage, so it copies as its bytes, and its end runs no code.  A table
// holds its names in its own bytes, so its end runs no code either, and a
// constant initializer builds each table of the process.  The variables are
// const, because a static outside the base reaches no owner of the base
// through a path that is not const.
static_assert(std::is_trivially_copyable_v<SchemaEntry> && std::is_trivially_destructible_v<SchemaEntry>);
static_assert(std::is_trivially_destructible_v<SchemaTable> && std::is_trivially_destructible_v<LateSchemaTable>);
[[maybe_unused]] constinit SchemaTable const constinit_global_table{};
[[maybe_unused]] constinit LateSchemaTable const constinit_late_table{};

// The part of each pool for names from outside holds at least one name of
// SCHEMA_NAME_MAX characters with its zero, and the room of the internal
// names is one part in SCHEMA_INTERNAL_ROOM_SHARE of the pool.  Each pool
// follows the rule of its comment: a power of two of at least 64 KiB and at
// most 8 MiB.
template <class Table>
consteval bool follows_the_pool_rule() {
    constexpr std::size_t pool = Table::kPoolBytes.raw();
    constexpr std::size_t room = Table::kInternalRoomBytes.raw();
    return pool - room > SCHEMA_NAME_MAX && room * SCHEMA_INTERNAL_ROOM_SHARE == pool && ::fixy::has_single_bit(pool)
        && pool >= (std::size_t{64} << 10) && pool <= (std::size_t{8} << 20);
}
static_assert(follows_the_pool_rule<SchemaTable>() && follows_the_pool_rule<LateSchemaTable>());

static_assert(::fixy::no_scoped_view_field_check<SchemaTable>());

// The two tables state synchronized{}, and each door of each table holds the
// check of the statement (foundation/Transfer.h).
static_assert(::foundation::transfer::Synchronized<SchemaTable>);
static_assert(::foundation::transfer::Synchronized<LateSchemaTable>);

// The two tables of the process live as long as the process, and two threads can
// write each one.  So their loans cross to each thread.
using GlobalLoan = decltype(::fixy::ref_of_static<^^global_schema_table>());
using LateLoan = decltype(::fixy::ref_of_static<^^late_schema_table>());
static_assert(::foundation::transfer::SendableBeside<GlobalLoan> && ::foundation::transfer::SendableOwned<GlobalLoan>);
static_assert(::foundation::transfer::SendableBeside<LateLoan> && ::foundation::transfer::SendableOwned<LateLoan>);

// The section is the one token of a write section: no default constructor,
// no copy and no assignment.  It moves, and the move leaves the source with
// no binding.
static_assert(!std::is_default_constructible_v<WriteSection<SchemaTable>>);
static_assert(!std::is_copy_constructible_v<WriteSection<SchemaTable>>);
static_assert(!std::is_copy_assignable_v<WriteSection<SchemaTable>>
              && !std::is_move_assignable_v<WriteSection<SchemaTable>>);
static_assert(std::is_nothrow_move_constructible_v<WriteSection<SchemaTable>>);

// The claim door gives an Option of a section, which is empty for a sealed
// table.
static_assert(
    std::is_same_v<decltype(std::declval<SchemaTable&>().try_enter_write_section(std::declval<VigilFgCtx const&>())),
                   ::fixy::Option<WriteSection<SchemaTable>>>);

// The proof of a reopen comes only from the test context.  The doors that
// take a section or the proof are pinned in test/test_schema_table.cpp: a
// concept of this file that reads a member of the table template reads the
// open templates of each signature of the table.
static_assert(std::is_constructible_v<TableReopen<SchemaTable>, ::foundation::effects::Test const&>);
static_assert(!std::is_default_constructible_v<TableReopen<SchemaTable>>);
static_assert(!std::is_constructible_v<TableReopen<SchemaTable>, VigilFgCtx const&>);

}  // namespace crucible
