#pragma once

// The two results of a load of the events of a session, for a test that knows which one
// it must get (crucible/cipher/SessionLoad.h).

#include <crucible/cipher/SessionLoad.h>
#include <fixy/Core.h>

namespace crucible::test {

// The gapless result of a load.  A partial one ends the test.
[[nodiscard]] inline cipher::GaplessSession const& gapless(cipher::SessionLoad const& load) {
    return load.match([](cipher::GaplessSession const& session) -> cipher::GaplessSession const& { return session; },
                      [](cipher::PartialSession const&) -> cipher::GaplessSession const& {
                          ::fixy::fatal("the load of the test lacks an event");
                      });
}
void gapless(cipher::SessionLoad const&&) = delete("the session lives in the result of the load, so name that result");

// The partial result of a load.  A gapless one ends the test.
[[nodiscard]] inline cipher::PartialSession const& partial(cipher::SessionLoad const& load) {
    return load.match(
        [](cipher::GaplessSession const&) -> cipher::PartialSession const& {
            ::fixy::fatal("the load of the test must lack an event, and it says that it lacks none");
        },
        [](cipher::PartialSession const& session) -> cipher::PartialSession const& { return session; });
}
void partial(cipher::SessionLoad const&&) = delete("the session lives in the result of the load, so name that result");

}  // namespace crucible::test
