// The singleton root of a permission tag: the one live root of the tag on
// the erased identity, which with_singleton_root lends to a body for its
// call.  The body gives the root back, and the end of the claim clears the
// live count of the tag, so a later claim takes the tag again.  The count of
// one tag says nothing about another tag.  A claim of a tag inside a claim of
// the same tag ends the process, and that claim runs in a child process
// through expect_dies of the Check family.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/core/Record.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <type_traits>
#include <utility>

// A tag of a singleton root has a stable identity, so it has external
// linkage.
namespace test_singleton_root_tags {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct Other {
    using permission_row = ::foundation::effects::Row<>;
};
struct IoRegion {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};
}  // namespace test_singleton_root_tags

namespace {

namespace fp = ::foundation::permissions;

using test_singleton_root_tags::IoRegion;
using test_singleton_root_tags::Other;
using test_singleton_root_tags::Region;

// A class with internal linkage has no stable identity, so the registry of
// the live counts has no key for it, and the door refuses it.
struct InternalRegion {
    using permission_row = ::foundation::effects::Row<>;
};
static_assert(fp::SingletonRootTag<Region> && !fp::SingletonRootTag<InternalRegion>);

// The root is on the erased identity of its tag.  The end of a claim clears
// the count, so the next claim of the tag succeeds.
void a_claim_ends_with_its_body() {
    fp::with_singleton_root<Region>([](fp::ErasedPermission<Region>&& root) noexcept {
        static_assert(::foundation::brand::IsErased<std::remove_cvref_t<decltype(root)>>);
        static_assert(fp::IsPermissionFor<std::remove_cvref_t<decltype(root)>, Region>);
        return std::move(root);
    });
    fp::with_singleton_root<Region>([](fp::ErasedPermission<Region>&& root) noexcept { return std::move(root); });
}

// A body that gives a value gives it beside the root, and the door gives the
// value.
void a_claim_gives_the_value_of_its_body(::fixy::TestRunnerCtx const& test) {
    int const value = fp::with_singleton_root<Region>(
        [](fp::ErasedPermission<Region>&& root) noexcept { return ::foundation::core::Record{42, std::move(root)}; });
    CRUCIBLE_TEST_ASSERT(test, value == 42);
}

// Each tag has its own count, so a live claim of one tag does not stop the
// claim of another.
void tags_count_apart() {
    fp::with_singleton_root<Region>([](fp::ErasedPermission<Region>&& region) noexcept {
        fp::with_singleton_root<Other>([](fp::ErasedPermission<Other>&& other) noexcept { return std::move(other); });
        return std::move(region);
    });
}

// An effectful tag claims its singleton root under a context that admits its
// row, as the plain root mint does.
void ctx_admits_the_row(::fixy::TestRunnerCtx const& ctx) {
    fp::with_singleton_root<IoRegion>(ctx,
                                      [](fp::ErasedPermission<IoRegion>&& root) noexcept { return std::move(root); });
}

// A plain root of the tag does not take the count, so it lives beside the
// singleton root, on a brand of its own.
void plain_root_keeps_its_brand() {
    auto plain = fp::mint_permission_root<Region>();
    using Plain = decltype(plain);
    fp::with_singleton_root<Region>([](fp::ErasedPermission<Region>&& single) noexcept {
        static_assert(!std::is_same_v<Plain, std::remove_cvref_t<decltype(single)>>);
        return std::move(single);
    });
    ::foundation::linear::drop(std::move(plain));
}

void claim_inside_a_claim_of_one_tag() {
    fp::with_singleton_root<Region>([](fp::ErasedPermission<Region>&& first) noexcept {
        fp::with_singleton_root<Region>(
            [](fp::ErasedPermission<Region>&& second) noexcept { return std::move(second); });
        return std::move(first);
    });
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_claim_ends_with_its_body();
    a_claim_gives_the_value_of_its_body(test);
    tags_count_apart();
    ctx_admits_the_row(test);
    plain_root_keeps_its_brand();

    ::fixy::check::expect_dies(
        test, claim_inside_a_claim_of_one_tag,
        ::foundation::core::TextView{"LinearityViolation: a second live singleton root of the permission tag"});
    // The count stays clear in this process, because the second claim ran in
    // the child.
    a_claim_ends_with_its_body();
    ::fixy::check::pass(test, "test_singleton_root: OK\n");
    return 0;
}
