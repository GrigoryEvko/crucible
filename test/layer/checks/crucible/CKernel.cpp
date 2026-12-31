// The compile-time checks of crucible/CKernel.h.

#include <crucible/CKernel.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>
#include <foundation/core/Array.h>
#include <foundation/reflect/EnumPins.h>

#include <type_traits>

namespace crucible {

CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(CKernelEntry);

static_assert(::fixy::no_scoped_view_field_check<CKernelTable>());

// The table states synchronized{}, and each door of the table holds the
// check of the statement (foundation/Transfer.h).
static_assert(::foundation::transfer::Synchronized<CKernelTable>);

// register_op takes the write section of the table and no context, so a
// writer with no section does not compile.
template <class Writer>
concept registers_op_with = requires(CKernelTable& table, Writer& writer, CKernelTable::MutableView const& view) {
    table.register_op(writer, view, SchemaHash{1}, CKernelId::GEMM_MM);
};
static_assert(registers_op_with<WriteSection<CKernelTable>>);
static_assert(!registers_op_with<VigilFgCtx const>);
static_assert(!registers_op_with<::foundation::effects::Test const>);

// The section is the one token of a write section: no default constructor,
// no copy and no assignment.  It moves, and the move leaves the source with
// no binding.
static_assert(!std::is_default_constructible_v<WriteSection<CKernelTable>>);
static_assert(!std::is_copy_constructible_v<WriteSection<CKernelTable>>);
static_assert(!std::is_copy_assignable_v<WriteSection<CKernelTable>>
              && !std::is_move_assignable_v<WriteSection<CKernelTable>>);
static_assert(std::is_nothrow_move_constructible_v<WriteSection<CKernelTable>>);

// The clear takes the proof of a reopen, which only the test context builds,
// and no context.
template <class Proof>
concept clears_with = requires(CKernelTable& table, Proof&& proof) { table.clear(static_cast<Proof&&>(proof)); };
static_assert(clears_with<TableReopen<CKernelTable>>);
static_assert(!clears_with<::foundation::effects::Test const&>);

static_assert(sizeof(::fixy::ref_of_static<^^global_ckernel_table>()) == sizeof(CKernelTable*));

// Each byte below ckernel_id_count names a kernel, and the count names none,
// so enum_from widens exactly the bytes of the ids.
[[nodiscard]] consteval bool names_each_byte_below_the_count() {
    for (uint8_t raw = 0; std::size_t{raw} < ckernel_id_count; ++raw) {
        if (::fixy::enum_from<CKernelId>(raw).is_none()) return false;
    }
    return ::fixy::enum_from<CKernelId>(static_cast<uint8_t>(ckernel_id_count)).is_none();
}
static_assert(names_each_byte_below_the_count());

// The CDAG writes the value of a kernel id in each op record, so each value
// is a format.  A value pin holds each value and lets a rename pass.
namespace ckernel_id_pins {
namespace fr = ::foundation::reflect;
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<CKernelId>, 147>{
    {CKernelId::OPAQUE, 0},
    {CKernelId::GEMM_MM, 1},
    {CKernelId::GEMM_BMM, 2},
    {CKernelId::GEMM_MATMUL, 3},
    {CKernelId::GEMM_ADDMM, 4},
    {CKernelId::GEMM_LINEAR, 5},
    {CKernelId::GEMM_ADDBMM, 6},
    {CKernelId::GEMM_BADDBMM, 7},
    {CKernelId::GEMM_EINSUM, 8},
    {CKernelId::CONV1D, 9},
    {CKernelId::CONV2D, 10},
    {CKernelId::CONV3D, 11},
    {CKernelId::CONV_TRANSPOSE1D, 12},
    {CKernelId::CONV_TRANSPOSE2D, 13},
    {CKernelId::CONV_TRANSPOSE3D, 14},
    {CKernelId::SDPA, 15},
    {CKernelId::MHA, 16},
    {CKernelId::ROPE, 17},
    {CKernelId::POSITION_BIAS, 18},
    {CKernelId::LAYER_NORM, 19},
    {CKernelId::BATCH_NORM_TRAIN, 20},
    {CKernelId::BATCH_NORM_EVAL, 21},
    {CKernelId::GROUP_NORM, 22},
    {CKernelId::INSTANCE_NORM, 23},
    {CKernelId::RMS_NORM, 24},
    {CKernelId::ACT_RELU, 25},
    {CKernelId::ACT_GELU, 26},
    {CKernelId::ACT_SILU, 27},
    {CKernelId::ACT_SIGMOID, 28},
    {CKernelId::ACT_TANH, 29},
    {CKernelId::ACT_HARDSWISH, 30},
    {CKernelId::ACT_LEAKY_RELU, 31},
    {CKernelId::ACT_ELU, 32},
    {CKernelId::ACT_SOFTMAX, 33},
    {CKernelId::ACT_LOG_SOFTMAX, 34},
    {CKernelId::ACT_DROPOUT, 35},
    {CKernelId::ACT_CLAMP, 36},
    {CKernelId::ACT_MISH, 37},
    {CKernelId::EWISE_ADD, 38},
    {CKernelId::EWISE_MUL, 39},
    {CKernelId::EWISE_SUB, 40},
    {CKernelId::EWISE_DIV, 41},
    {CKernelId::EWISE_POW, 42},
    {CKernelId::EWISE_MAX, 43},
    {CKernelId::EWISE_MIN, 44},
    {CKernelId::EWISE_MOD, 45},
    {CKernelId::EWISE_WHERE, 46},
    {CKernelId::EWISE_EXP, 47},
    {CKernelId::EWISE_LOG, 48},
    {CKernelId::EWISE_SQRT, 49},
    {CKernelId::EWISE_RSQRT, 50},
    {CKernelId::EWISE_ABS, 51},
    {CKernelId::EWISE_NEG, 52},
    {CKernelId::EWISE_SIGN, 53},
    {CKernelId::EWISE_FLOOR, 54},
    {CKernelId::EWISE_CAST, 55},
    {CKernelId::EWISE_FILL, 56},
    {CKernelId::REDUCE_SUM, 57},
    {CKernelId::REDUCE_MEAN, 58},
    {CKernelId::REDUCE_MAX, 59},
    {CKernelId::REDUCE_MIN, 60},
    {CKernelId::REDUCE_ARGMAX, 61},
    {CKernelId::REDUCE_ARGMIN, 62},
    {CKernelId::REDUCE_CUMSUM, 63},
    {CKernelId::REDUCE_TOPK, 64},
    {CKernelId::POOL_MAX1D, 65},
    {CKernelId::POOL_MAX2D, 66},
    {CKernelId::POOL_MAX3D, 67},
    {CKernelId::POOL_AVG1D, 68},
    {CKernelId::POOL_AVG2D, 69},
    {CKernelId::POOL_AVG3D, 70},
    {CKernelId::POOL_ADAPTIVE_MAX, 71},
    {CKernelId::POOL_ADAPTIVE_AVG, 72},
    {CKernelId::VIEW, 73},
    {CKernelId::RESHAPE, 74},
    {CKernelId::PERMUTE, 75},
    {CKernelId::TRANSPOSE, 76},
    {CKernelId::CONTIGUOUS, 77},
    {CKernelId::EXPAND, 78},
    {CKernelId::SQUEEZE, 79},
    {CKernelId::SLICE, 80},
    {CKernelId::INDEX_SELECT, 81},
    {CKernelId::INDEX, 82},
    {CKernelId::SCATTER, 83},
    {CKernelId::MASKED_FILL, 84},
    {CKernelId::PAD, 85},
    {CKernelId::CAT, 86},
    {CKernelId::STACK, 87},
    {CKernelId::UNFOLD, 88},
    {CKernelId::EMBEDDING, 89},
    {CKernelId::EMBEDDING_BAG, 90},
    {CKernelId::COPY_, 91},
    {CKernelId::CLONE, 92},
    {CKernelId::INTERPOLATE, 93},
    {CKernelId::GRID_SAMPLE, 94},
    {CKernelId::IM2COL, 95},
    {CKernelId::FUSED_ATTENTION, 96},
    {CKernelId::FUSED_LINEAR_ACT, 97},
    {CKernelId::FUSED_NORM_LINEAR, 98},
    {CKernelId::FUSED_SOFTMAX_DROP, 99},
    {CKernelId::LINALG_SVD, 100},
    {CKernelId::LINALG_CHOLESKY, 101},
    {CKernelId::LINALG_QR, 102},
    {CKernelId::LINALG_SOLVE, 103},
    {CKernelId::LINALG_EIGH, 104},
    {CKernelId::LINALG_NORM, 105},
    {CKernelId::LINALG_CROSS, 106},
    {CKernelId::CDIST, 107},
    {CKernelId::FFT, 108},
    {CKernelId::ASSOC_SCAN, 109},
    {CKernelId::SELECTIVE_SCAN, 110},
    {CKernelId::SSD_CHUNK, 111},
    {CKernelId::WKV_RECURRENCE, 112},
    {CKernelId::RETENTION, 113},
    {CKernelId::MLSTM_RECURRENCE, 114},
    {CKernelId::DEQUANT_GEMM, 115},
    {CKernelId::MOE_ROUTE_GEMM, 116},
    {CKernelId::PAGED_ATTENTION, 117},
    {CKernelId::FUSED_CROSS_ENTROPY, 118},
    {CKernelId::LINEAR_ATTN_CAUSAL, 119},
    {CKernelId::RAGGED_ATTN, 120},
    {CKernelId::GAUSSIAN_RASTERIZE, 121},
    {CKernelId::HASH_GRID_ENCODE, 122},
    {CKernelId::VOLUME_RENDER, 123},
    {CKernelId::SH_EVAL, 124},
    {CKernelId::FFT_CONV, 125},
    {CKernelId::MONARCH_MATMUL, 126},
    {CKernelId::SPMM_GNN, 127},
    {CKernelId::SDDMM_GNN, 128},
    {CKernelId::SINKHORN, 129},
    {CKernelId::COMM_ALLREDUCE, 130},
    {CKernelId::COMM_ALLGATHER, 131},
    {CKernelId::COMM_REDUCE_SCATTER, 132},
    {CKernelId::COMM_BROADCAST, 133},
    {CKernelId::COMM_ALL_TO_ALL, 134},
    {CKernelId::COMM_SEND, 135},
    {CKernelId::COMM_RECV, 136},
    {CKernelId::COMM_REDUCE, 137},
    {CKernelId::COMM_GATHER, 138},
    {CKernelId::COMM_SCATTER, 139},
    {CKernelId::IO_LOAD, 140},
    {CKernelId::IO_PREFETCH, 141},
    {CKernelId::IO_CHECKPOINT_SAVE, 142},
    {CKernelId::IO_CHECKPOINT_LOAD, 143},
    {CKernelId::RNG_UNIFORM, 144},
    {CKernelId::RNG_NORMAL, 145},
    {CKernelId::COMM_BARRIER, 146},
}));
}  // namespace ckernel_id_pins

}  // namespace crucible
