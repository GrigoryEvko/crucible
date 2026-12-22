#pragma once

// The model of an embedded BPF object (crucible/perf/detail/BpfModel.h), for
// a test that expects each embedded object to have one.

#include <crucible/perf/detail/BpfLoader.h>
#include <crucible/perf/detail/BpfModel.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace crucible::test {

// The model of the object of name.  A refusal gives its reason and its place
// in a report, and ends the test.
[[nodiscard]] inline ::crucible::perf::detail::ObjectModel
model_of(::fixy::TextView name, ::crucible::perf::detail::ForeignBytes bytes) noexcept {
    namespace perf = ::crucible::perf::detail;
    ::fixy::Result<perf::ObjectModel, perf::ModelError> read =
        perf::read_object_model(::foundation::effects::testing::test().alloc, perf::view_bytes(bytes));
    if (read.is_err()) {
        perf::ModelError const error = read.err().expect("a refused read holds its refusal");
        perf::ModelName const place = perf::name_model_place(perf::view_bytes(bytes), error);
        ::fixy::report(::fixy::Sink::Err, "  {}: no model, {} at \"{}\"\n", name,
                       ::fixy::enumerator_name_text(error.reason).value_or("an unknown reason"), place.view());
        ::fixy::fatal("each embedded object has a model");
    }
    return std::move(read).expect("a read with no refusal holds its model");
}

}  // namespace crucible::test
