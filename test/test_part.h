#pragma once

// A test program whose cases divide into parts.
//
//   TestPart part{};
//   if (part.runs("steps")) test_steps();
//   if (part.runs("boxes")) test_boxes();
//   part.expect_some();
//
// The first argument of the program names one part, and with no argument each part runs.  CTest gives each part a
// test of its own (crucible_register_test of test/CMakeLists.txt), so the parts run beside each other.

#include <fixy/Core.h>
#include <fixy/os/Args.h>

namespace crucible::test {

// The part that the command of the program names.  One thread uses it.
class TestPart final {
public:
    // True when the program runs the part of this name.
    [[nodiscard]] bool runs(::fixy::TextView name) noexcept {
        ::fixy::CText const wanted = ::fixy::os::args().get(1).value_or(::fixy::CText{""});
        bool const is_wanted = wanted.view().size() == 0 || wanted.view() == name;
        has_run_ = has_run_ || is_wanted;
        return is_wanted;
    }

    // Ends the process when the argument named no part, so a wrong name in a command is no green test.
    void expect_some() const noexcept {
        if (!has_run_) ::fixy::fatal("the argument of the program names no part of the test");
    }

private:
    bool has_run_ = false;
};

}  // namespace crucible::test
