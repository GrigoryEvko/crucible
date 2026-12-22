#pragma once

// The load of a library of kernels, and the entries of kernel_call.h in it.

#include "kernel_call.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Loader.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace crucible::test::order {

// The context of the tests of the order, which each check takes.
inline constexpr ::fixy::TestRunnerCtx kOrderTest{::foundation::effects::testing::test()};

// The function name of the library.  A library with no such function ends the
// test with the text of the loader.
template <class Signature, class Brand>
[[nodiscard]] ::fixy::os::LibraryFunction<Signature, Brand> find_entry(::fixy::os::Library<Brand> const& library,
                                                                       ::fixy::CText name) noexcept {
    ::fixy::os::LoaderDiagnostic diagnostic{};
    return ::fixy::os::find_function<Signature>(kOrderTest, library, name, ::fixy::to(diagnostic))
        .match(
            [](::fixy::os::LibraryFunction<Signature, Brand> function) noexcept { return function; },
            [&diagnostic, name](::fixy::os::LoaderFailure) noexcept -> ::fixy::os::LibraryFunction<Signature, Brand> {
                ::fixy::report(::fixy::Sink::Err, "the library has no {}: {}\n", name.view(), diagnostic.text());
                ::fixy::fatal("the test finds each entry of its library");
            });
}

// Calls body(library) with the library at the path, and closes it after the
// body.  A load that the loader refuses ends the test.
template <class Body>
void with_kernel_library(::fixy::CText path, Body&& body) noexcept {
    ::fixy::os::LoaderDiagnostic diagnostic{};
    ::fixy::os::with_library(kOrderTest, path, ::fixy::to(diagnostic), static_cast<Body&&>(body))
        .match([](::fixy::Unit) noexcept {},
               [&diagnostic, path](::fixy::os::LoaderFailure) noexcept {
                   ::fixy::report(::fixy::Sink::Err, "the load of {} failed: {}\n", path.view(), diagnostic.text());
                   ::fixy::fatal("the test loads its library");
               });
}

}  // namespace crucible::test::order
