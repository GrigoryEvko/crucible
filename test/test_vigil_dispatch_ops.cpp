// The synthetic op stream of the dispatch tests, and the helpers that feed it to
// a Vigil (vigil_dispatch.h).  Each program of these tests includes this file by
// name.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <bit>
#include <cstdint>

using namespace crucible;

namespace test_vigil_dispatch {

void* fake_ptr(uint32_t iter, uint32_t op) {
    return std::bit_cast<void*>(static_cast<std::uintptr_t>((iter + 1) * 0x100000 + (op + 1) * 0x1000));
}

TensorMeta make_meta(void* data_ptr) {
    TensorMeta m{};
    m.set_shape(::crucible::vector_tensor_shape(::crucible::tensor_dim(1024)));
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CPU;
    m.device_idx = 0;
    m.layout = Layout::Strided;
    m.data_ptr = external_data_ptr(data_ptr);
    return m;
}

OpData make_op(uint32_t iter, uint32_t op_idx) {
    OpData d;
    d.entry.schema_hash = SCHEMA[op_idx];
    d.entry.shape_hash = SHAPE[op_idx];
    d.entry.num_inputs = (op_idx == 0) ? 0 : 1;
    d.entry.num_outputs = 1;

    d.metas = ::fixy::build_fixed_array<TensorMeta, decltype(d.metas)::size()>([iter, op_idx](auto run) noexcept {
        uint16_t idx = 0;
        if (op_idx > 0) {
            auto input = run.get_mut(idx++).expect("a test reads an element at or past the count of its array");
            *input = make_meta(fake_ptr(iter, op_idx - 1));
        }
        auto output = run.get_mut(idx++).expect("a test reads an element at or past the count of its array");
        *output = make_meta(fake_ptr(iter, op_idx));
    });
    d.n_metas = static_cast<uint16_t>(d.entry.num_inputs + d.entry.num_outputs);
    return d;
}

void feed_record(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < NUM_OPS; i++) {
        auto d = make_op(iter, i);
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

void feed_trigger(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < IterationDetector::K; i++) {
        auto d = make_op(iter, i);
        (void)crucible::test::record_synthetic(vigil, d.entry, d.metas, d.n_metas);
    }
}

void align_and_activate(Vigil& vigil, uint32_t iter) {
    for (uint32_t i = 0; i < K; i++) {
        // The mode reports the replay, not the publication, so it stays
        // RECORDING through every alignment op before the last one.
        CRUCIBLE_TEST_ASSERT(kTest,
                             !vigil.is_compiled() && "the mode must not report a replay before the context activates");
        auto d = make_op(iter, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_record() && "alignment ops should return RECORD");
        CRUCIBLE_FATAL_INVARIANT(r.compiled().is_none());
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         vigil.context().is_compiled() && "CrucibleContext should be compiled after K alignment ops");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.is_compiled() && "the mode must report the replay once the context activates");

    for (uint32_t i = K; i < NUM_OPS; i++) {
        auto d = make_op(iter, i);
        auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, r.is_compiled());
        CRUCIBLE_FATAL_INVARIANT(crucible::test::compiled_op_index_of(r) == OpIndex{i});
    }
}

}  // namespace test_vigil_dispatch
