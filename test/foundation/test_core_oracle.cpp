// Tests of foundation/core/Oracle.h: the report door ends the process with the
// text of its kind and its site.  A cell or a check with no state ends the
// process when its fact is false, only in a build with the test oracles.
// admits reads the fact where a cell holds a state, and gives true elsewhere.

#include <foundation/core/Oracle.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

namespace fc = ::foundation::core;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

void test_the_report_names_its_kind_and_its_site() {
    ::fixy::check::expect_dies(
        kTest, [] noexcept { fc::report_oracle(fc::OracleKind::lost_update); },
        ::fixy::TextView{"foundation: fatal: a body of update wrote the element that the door then puts back"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { fc::report_oracle(fc::OracleKind::consumed_twice); },
        ::fixy::TextView{"foundation: fatal: a Linear, an Affine or a parked end of a channel was consumed twice\n  at "
                         "test/foundation/test_core_oracle.cpp:"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { fc::report_oracle(fc::OracleKind::restated_write); },
        ::fixy::TextView{"foundation: fatal: a door did not hold a fact that its own writes state: a write went to "
                         "another place, or a later write changed it"});
    ::fixy::check::expect_dies(
        kTest, [] noexcept { fc::report_oracle(fc::OracleKind::aliased_brands); },
        ::fixy::TextView{"foundation: fatal: two runs of two brands share a byte, so the alias proof of the brands "
                         "is false"});
}

// The fatal exit of an oracle whose fact is false: a cell and a check with no
// state.  Each check takes the site of its caller as a static constant.
void require_a_false_mark() noexcept {
    static constexpr fc::Site here{};
    fc::OracleCell<bool> const mark{false};
    mark.require([](bool is_spent) noexcept { return is_spent; }, fc::OracleKind::owed_alternative_end, here);
}

void require_a_false_fact() noexcept { CRUCIBLE_ORACLE(fc::OracleKind::forged_tag, false); }

void require_a_false_fact_at_a_site() noexcept {
    static constexpr fc::Site here{};
    CRUCIBLE_ORACLE_AT(fc::OracleKind::restated_write, here, false);
}

void test_a_false_fact_ends_the_process_with_the_oracles() {
    static constexpr fc::Site here{};
    fc::OracleCell<bool> mark{false};
    mark.write([](bool& is_spent) noexcept { is_spent = true; });
    mark.require([](bool is_spent) noexcept { return is_spent; }, fc::OracleKind::owed_alternative_end, here);
    CRUCIBLE_ORACLE(fc::OracleKind::forged_tag, true);
    CRUCIBLE_ORACLE_AT(fc::OracleKind::forged_tag, here, true);
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            kTest, [] noexcept { require_a_false_mark(); },
            ::fixy::TextView{
                "foundation: fatal: a Result or a OneOf ended with a linear alternative that no consumer took"});
        ::fixy::check::expect_dies(
            kTest, [] noexcept { require_a_false_fact(); },
            ::fixy::TextView{"foundation: fatal: a sum of the Choice family: the tag names no alternative"});
        ::fixy::check::expect_dies(
            kTest, [] noexcept { require_a_false_fact(); }, ::fixy::TextView{" in require_a_false_fact\n"});
        ::fixy::check::expect_dies(
            kTest, [] noexcept { require_a_false_fact_at_a_site(); },
            ::fixy::TextView{"foundation: fatal: a door did not hold a fact that its own writes state"});
        ::fixy::check::expect_dies(
            kTest, [] noexcept { require_a_false_fact_at_a_site(); },
            ::fixy::TextView{" in require_a_false_fact_at_a_site\n"});
    } else {
        require_a_false_mark();
        require_a_false_fact();
        require_a_false_fact_at_a_site();
    }
}

// admits reads the state of a cell with the oracles, and gives true in each
// other build.
void test_admits_gives_the_fact_or_true() {
    fc::OracleCell<bool> mark{false};
    bool const is_clear = mark.admits([](bool is_spent) noexcept { return !is_spent; });
    mark.write([](bool& is_spent) noexcept { is_spent = true; });
    bool const is_spent_now = mark.admits([](bool is_spent) noexcept { return is_spent; });
    bool const is_clear_now = mark.admits([](bool is_spent) noexcept { return !is_spent; });
    CRUCIBLE_TEST_ASSERT(kTest, is_clear && is_spent_now && is_clear_now == !::foundation::has_test_oracles);
}

}  // namespace

int main() {
    test_the_report_names_its_kind_and_its_site();
    test_a_false_fact_ends_the_process_with_the_oracles();
    test_admits_gives_the_fact_or_true();
    ::fixy::check::pass(kTest, "test_core_oracle: all tests passed\n");
    return 0;
}
