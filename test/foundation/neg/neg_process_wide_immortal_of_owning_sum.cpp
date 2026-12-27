// Negative-compile test. This file must fail to compile.
//
// An Immortal keeps its object in raw words and names it through a pointer.
// The check of the marked objects enters that object too, so an owning sum at
// any depth behind an Immortal is a finding (the process-wide objects of
// foundation/core/Choice.h).  Many threads can match such a sum at one time,
// and its lend count takes plain steps.
//
// Expected diagnostic: a marked object holds an owning sum behind an Immortal.

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>

namespace planted {

// A payload with a destructor, so an Option of it is an owning sum.
struct Held {
    int value = 0;
    ~Held() {}
};

// A source that lives behind the Immortal of the process, as the chunk source
// of the root of the allocator does.
struct Source {
    ::foundation::core::FixedArray<::foundation::core::Option<Held>, 4> slots{};
};

// The object is const, so the rule of the quarantine plugin for the owners behind a
// static object of a test gives no second error.  The check reads the type alone.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Immortal<Source> const process_source{};

}  // namespace planted

static_assert(::foundation::core::detail::first_process_wide_owning_sum_(^^planted) == std::meta::info{},
              "a marked object holds an owning sum behind an Immortal");

int main() { return 0; }
