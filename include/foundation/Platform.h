#pragma once

// The compiler floor, the platform floor, the attribute vocabulary and the
// invariant macros for the foundation layer.  This header names nothing above
// foundation:: and std::, so every foundation header can include it.
//
// The macro prefix stays CRUCIBLE_ on purpose.  Macros have no namespace, the
// repository is crucible, and the layer rule (the rules layer-boundary and layer-residual)
// is stated over namespace roots and include roots, not over macro names.  A
// crucible/ consumer that flips to this header keeps every spelling it has.

// The platform floor.  The tree assumes a 64-bit, little-endian x86_64 or
// aarch64 target with 64-byte cache lines.  These checks refuse a target that
// breaks one of these assumptions.  Each message states the rule and the code
// to audit before the rule changes.  The two #error checks come before the
// first include.  On a target outside the floor, a system header can fail
// first, with a message that names no rule.

#if !defined(__x86_64__) && !defined(__aarch64__)
#error \
    "foundation supports x86_64 and aarch64 only. Before you add an architecture, audit each alignas(64), CRUCIBLE_SPIN_PAUSE, each counter read in fixy/os/Time.h, and each SIMD path and intrinsic."
#endif

// Apple aarch64 cores have 128-byte cache lines.  No macro identifies an
// Apple core under Linux.  This check refuses only a target that defines
// __APPLE__.
#if defined(__APPLE__) && defined(__aarch64__)
#error \
    "Apple aarch64 cores have 128-byte cache lines, and the tree assumes 64-byte lines. Before you add this target, audit each alignas(64) and each struct whose size is one cache line."
#endif

// The floor of aarch64 is Armv8.1-A, which brings the LSE atomics (the floor
// of aarch64 of CMakeLists.txt).  An atomic read-modify-write or
// compare-and-swap is then one instruction in line.  GCC defines
// __ARM_FEATURE_ATOMICS for a target with LSE.
#if defined(__aarch64__) && !defined(__ARM_FEATURE_ATOMICS)
#error \
    "the floor of aarch64 is Armv8.1-A with the LSE atomics, and the target has no LSE. Give no -march and no -mcpu word, so CMakeLists.txt gives -march=armv8.1-a, or give the word of a core with LSE."
#endif

#include <type_traits>

// GCC reports 202400L for `-std=c++26`, the draft value. The floor sits there
// rather than at the published 202600L.
static_assert(__cplusplus >= 202400L, "foundation requires C++26 (-std=c++26)");

#if !defined(__clang__)
static_assert(__GNUC__ >= 16, "foundation requires GCC 16 for -fcontracts and -freflection");
#endif

static_assert(sizeof(void*) == 8,
              "foundation supports 64-bit targets only. Before you add a 32-bit target, audit each size and offset "
              "calculation, each struct with a fixed size, and each tag in the bits of a pointer.");

// GCC gives the byte order of the target as a predefined macro, so the check
// includes no header.
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__,
              "foundation supports little-endian targets only. Before you add a big-endian target, audit each file "
              "format and wire format that the tree reads or writes as raw bytes, and each hash of raw bytes.");

// The null page
//   No process maps the first null_page_bytes bytes from the address zero:
//   the smallest page of x86-64 and of aarch64.  So a read of an object of at
//   most that size through a null address faults, and some doors of the base
//   test no address: the read of a Box that holds no object
//   (foundation/core/Ref.h), and the read of a ViewMut of a fixed extent that
//   gave its run up (foundation/core/Region.h).  Each unit compiles with
//   -fno-delete-null-pointer-checks (cmake/CodeFlags.cmake), so GCC emits
//   each such read as a load and drops no later test of the address.  The
//   host setting vm.mmap_min_addr gives the lowest address that a process
//   can map, and a process with the rights to map page zero would break the
//   fact.  The start-up check of foundation/os/NullPage.h reads the setting
//   one time, and it ends the process when the setting is below this size.
namespace foundation {

inline constexpr std::size_t null_page_bytes = 4096;

}  // namespace foundation

// GCC gives two interference sizes as predefined macros.  For each x86
// target, GCC sets the two sizes to 64.  For an aarch64 core whose GCC tuning
// gives an L1 line, GCC sets the two sizes to that line.  For each other
// aarch64 target, GCC sets the constructive size to 64 and the destructive
// size to 256, which covers the range of aarch64 lines and names no line.
// Only a tuned core with a longer line gives a constructive size other than
// 64.  The checks read the macros and not
// std::hardware_destructive_interference_size, because -Winterference-size
// refuses a use of that constant in a header.
static_assert(__GCC_CONSTRUCTIVE_SIZE == 64,
              "the tree assumes 64-byte cache lines, and GCC gives a longer line for the target core. Before you "
              "add this target, audit each alignas(64) and each struct whose size is one cache line.");

#if defined(__x86_64__)
static_assert(__GCC_DESTRUCTIVE_SIZE == 64,
              "the tree separates two shared atomics by 64 bytes, and --param destructive-interference-size gives "
              "GCC another distance. Before you change the distance, audit each alignas(64).");
#endif

// Target namespace
//   The source of some inline functions of the base reads the vector
//   extensions of the target: an arm on a macro such as __AVX512F__, or a
//   constant that such an arm sets, such as simd::native_lanes.  If a program
//   links two units that two -march flags compile, such a function has two
//   bodies with one name.  The link keeps one body for the two units, so a
//   body of AVX-512 can run in the unit of a smaller target.
//
//   So each such function, and each such constant, is in the inline namespace
//   CRUCIBLE_SIMD_TARGET of its namespace.  The name of its symbol then holds
//   the target, and each unit keeps its own body.  A name of the outer
//   namespace finds it, so no caller writes the target.  foundation/Simd.h
//   gives the rule for new code.
//
//   The name of the target is the highest step of the ladder of the macros
//   that the arms read: sse2, sse42, avx, avx2, avx512f and avx512bw on
//   x86_64, and neon on aarch64.  A build with no step has the name
//   target_scalar.  GCC sets each lower step with a higher step, so the steps
//   of a build are a prefix of the ladder, and the check below refuses each
//   other set.  An arm on a macro outside the ladder needs a step of its own
//   first.
//
//   The namespace holds only a function whose source reads the target, and
//   an out-of-line function that such a function calls, such as the exact
//   form of fp::fma (foundation/core/Float.h).  GCC also picks the
//   instructions of each other inline function from the flags, and no name
//   holds that choice.  So a binary compiles each of its units for one
//   target, and a test links two targets only to probe the namespace.
//
//   A function that a source of a library defines, and that a header
//   declares for other units, is not in the namespace.  Its name then holds
//   no target, so a unit of another level links a call of it, and the call
//   runs the body of the level of the library.  Its body calls the helpers of
//   its source in the namespace.  An example is detail::compute_keyed_hash_
//   of foundation/core/KeyedHash.h.
#if defined(__x86_64__)
#if (defined(__AVX512BW__) && !defined(__AVX512F__)) || (defined(__AVX512F__) && !defined(__AVX2__)) \
    || (defined(__AVX2__) && !defined(__AVX__)) || (defined(__AVX__) && !defined(__SSE4_2__))        \
    || (defined(__SSE4_2__) && !defined(__SSE2__))
#error \
    "the vector extensions of the target skip a step of the ladder sse2, sse42, avx, avx2, avx512f, avx512bw. Each step implies the steps below it, and CRUCIBLE_SIMD_TARGET names the highest step. Before you add such a target, give it a step of its own."
#endif
#if defined(__AVX512BW__)
#define CRUCIBLE_SIMD_TARGET target_avx512bw
#elif defined(__AVX512F__)
#define CRUCIBLE_SIMD_TARGET target_avx512f
#elif defined(__AVX2__)
#define CRUCIBLE_SIMD_TARGET target_avx2
#elif defined(__AVX__)
#define CRUCIBLE_SIMD_TARGET target_avx
#elif defined(__SSE4_2__)
#define CRUCIBLE_SIMD_TARGET target_sse42
#elif defined(__SSE2__)
#define CRUCIBLE_SIMD_TARGET target_sse2
#else
#define CRUCIBLE_SIMD_TARGET target_scalar
#endif
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#define CRUCIBLE_SIMD_TARGET target_neon
#else
#define CRUCIBLE_SIMD_TARGET target_scalar
#endif

// The marks of the place of a function
//   CRUCIBLE_INLINE puts a door of a hot operation into its caller.  A door
//   with no mark has no stated place.  GCC stops at a limit: a function past
//   2,700 instructions grows to two times its size at most, and each inline
//   function with no mark that would pass this limit stays a call.  So the
//   same door is some instructions in a small caller and a call in a large
//   one.  A hot door of the base thus carries the mark, and its cold part
//   stands in a function with CRUCIBLE_COLD.
//   A door has no mark when its body is large next to a call: a door that
//   allocates a run, or the end of an owner that holds a large object.
//   With AddressSanitizer or ThreadSanitizer the two marks force nothing.
//   Such a build is a test build, and the sanitizer instruments each copy of a
//   door, so a forced copy costs compile time and gives no speed.  The level
//   cannot tell this, because a test build compiles at -O1.
//   So the marks are for speed only.  Where a correct program needs a function
//   in its caller, such as the start of the memory symbols, which call no
//   function of the C library, the function names the attribute always_inline.
//   One program holds one form of the mark, because the language asks for the
//   same tokens in each definition of an inline function.  So a unit with no
//   sanitizer whose program links objects with one states that with the define
//   CRUCIBLE_LINKS_SANITIZED_OBJECTS (test/CMakeLists.txt gives it to
//   test_atomic_reads_per_turn).  No link checks the rule.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(CRUCIBLE_LINKS_SANITIZED_OBJECTS)
#define CRUCIBLE_INLINE inline
#define CRUCIBLE_HOT [[gnu::hot]] inline
#else
#define CRUCIBLE_INLINE [[gnu::always_inline]] inline
#define CRUCIBLE_HOT [[gnu::hot, gnu::always_inline]] inline
#endif
#define CRUCIBLE_COLD [[gnu::cold, gnu::noinline]]
#define CRUCIBLE_FLATTEN [[gnu::flatten]]
#define CRUCIBLE_NOINLINE [[gnu::noinline]]

// A pure function writes nothing, and it can read memory.  The base has no macro
// for the attribute const, which states that a function reads no memory.  A
// class can hold a reference, so a signature does not show a read, and GCC can
// drop the stores that such a read needs.  GCC finds a function that reads no
// memory by itself, from its body.
#define CRUCIBLE_PURE [[gnu::pure, nodiscard]]

#define CRUCIBLE_NONNULL [[gnu::nonnull]]
#define CRUCIBLE_RETURNS_NONNULL [[gnu::returns_nonnull]]
#define CRUCIBLE_MALLOC [[gnu::malloc]]
#define CRUCIBLE_ALLOC_SIZE(n) [[gnu::alloc_size(n)]]
#define CRUCIBLE_ASSUME_ALIGNED(n) [[gnu::assume_aligned(n)]]

// This is a requirement, not a hint. A call the compiler cannot turn into a
// tail call is a compile error.
#define CRUCIBLE_MUSTTAIL [[gnu::musttail]]

#define CRUCIBLE_API __attribute__((visibility("default")))

// One object for the whole process, whatever shared library reads it.  The
// build hides symbols by default, so each shared library that compiles a
// header holds its own copy of each inline variable and of each static of an
// inline function in that header.  With default visibility, GCC emits such an
// object, and the guard of a static local, as a unique global symbol.  The
// dynamic linker binds every copy of a unique symbol to the first copy that
// it loads, also across RTLD_LOCAL, which is how Python loads the vessel.
//
// A program that links the base and loads a library that also links it holds
// one more copy.  The dynamic linker binds the library to the copy of the
// program only when the dynamic symbol table of the program names the object,
// and a linker puts no symbol of a program there by itself.  So the marker puts
// an ABI tag into the symbol of each marked object, and the link option of
// foundation (CMakeLists.txt) exports each symbol of a program with that tag.
// The program and its libraries then share one allocator, and a Box crosses
// between them.  test/test_process_wide_across_libraries.cpp shows it.
// A marked object holds addresses of code of the library that wrote it, such
// as a fork hook, so each library that links foundation stays loaded to the
// end of the process (the link option nodelete there).
//
// Put the marker on an inline variable, or on the inline function that holds
// the object as a static local.  On a thread_local object, each thread then
// has one object for the process.  The marker has no effect in a template: an
// instantiation takes the smallest visibility of the template and of its
// arguments, and each type of this tree is hidden.  A templated object that
// must be one per process goes through a non-template object with a key.
// The rule process-wide-state of the quarantine plugin reads every object with
// static storage duration, and holds each one to this marker or to its ledger.
// With the plugin, the marker also carries the attribute
// quarantine::process_wide, which the plugin reads.  The attribute visibility
// can also export a function, so the plugin does not read it.  A marked
// object that holds an owner of the base with an end is a claim of its
// reviewer: no function that a body can call ends or replaces that owner while
// a frame of the owner lends it.  So the rule does not refuse that owner in a
// marked object, and it still refuses a loan key and a keyed owner there.
//
// The marker also gives the entity the annotation foundation::process_wide in
// each build, so a check of reflection reads the marker with
// std::meta::annotations_of.  No query reads a vendor attribute.
namespace foundation {

// The annotation of an object that CRUCIBLE_PROCESS_WIDE marks: an inline
// variable, or the inline function that holds the object as a static local.
struct process_wide final {};

}  // namespace foundation

#if defined(CRUCIBLE_QUARANTINE_ACTIVE)
#define CRUCIBLE_PROCESS_WIDE                                   \
    [[gnu::visibility("default"), gnu::abi_tag("process_wide"), \
      quarantine::process_wide]][[= ::foundation::process_wide{}]]
#else
#define CRUCIBLE_PROCESS_WIDE \
    [[gnu::visibility("default"), gnu::abi_tag("process_wide")]][[= ::foundation::process_wide{}]]
#endif

// The one spelling of a thread-local cell of the tree: the initial-exec model
// of its storage.  Each use writes constinit beside it, so the cell needs no
// init function and no guard:
//
//   CRUCIBLE_THREAD_CELL inline constinit thread_local T cell{};
//
// An access in the initial-exec model is one load relative to the thread
// pointer, so no access calls __tls_get_addr, and no access can allocate the
// TLS block of a module that the process loads with dlopen.  The model puts
// the full TLS block of a shared library into the static TLS of the process,
// which dlopen takes from the part that glibc keeps free.  The measure of
// 2026-12-20 with glibc 2.43, Python 3.14.10 and the patched PyTorch: after
// import torch and the libraries of the vessel, 1080 bytes stay free for a
// library that Python opens later, and the blocks of the vessel take 396
// bytes.  The rule static-tls holds the block of each library to its limit.
#define CRUCIBLE_THREAD_CELL [[gnu::tls_model("initial-exec")]]

// The pause hint tells the core that the loop it is in is a spin. It changes
// power draw and the pipeline-flush penalty on loop exit, not the wait itself.
// The platform floor admits x86_64 and aarch64 only, and each has a hint.
// The x86_64 hint is the builtin that _mm_pause wraps, so no translation unit
// pays for the parse of an intrinsics header.
//
// Only a test of the model checker defines CRUCIBLE_MODEL_CHECK
// (test/model/CMakeLists.txt).  There the hint calls the runtime of the checker, which
// gives the turn of the spin to a different thread (test/model/Runtime.h).

#if defined(CRUCIBLE_MODEL_CHECK)
extern "C" void crucible_model_pause() noexcept;
#define CRUCIBLE_SPIN_PAUSE crucible_model_pause()
#elif defined(__x86_64__)
#define CRUCIBLE_SPIN_PAUSE __builtin_ia32_pause()
#elif defined(__aarch64__)
#define CRUCIBLE_SPIN_PAUSE __asm__ volatile("yield")
#endif

#if defined(__clang__)
#define CRUCIBLE_CAPABILITY(name) __attribute__((capability(name)))

#define CRUCIBLE_GUARDED_BY(cap) __attribute__((guarded_by(cap)))
#define CRUCIBLE_PT_GUARDED_BY(cap) __attribute__((pt_guarded_by(cap)))

#define CRUCIBLE_REQUIRES(...) __attribute__((requires_capability(__VA_ARGS__)))
#define CRUCIBLE_REQUIRES_SHARED(...) __attribute__((requires_shared_capability(__VA_ARGS__)))
#define CRUCIBLE_EXCLUDES(...) __attribute__((locks_excluded(__VA_ARGS__)))

#define CRUCIBLE_ACQUIRE(...) __attribute__((acquire_capability(__VA_ARGS__)))
#define CRUCIBLE_RELEASE(...) __attribute__((release_capability(__VA_ARGS__)))
#define CRUCIBLE_TRY_ACQUIRE(...) __attribute__((try_acquire_capability(__VA_ARGS__)))

#define CRUCIBLE_NO_THREAD_SAFETY __attribute__((no_thread_safety_analysis))

#define CRUCIBLE_ASSERT_CAPABILITY(cap) __attribute__((assert_capability(cap)))
#else
#define CRUCIBLE_CAPABILITY(name)
#define CRUCIBLE_GUARDED_BY(cap)
#define CRUCIBLE_PT_GUARDED_BY(cap)
#define CRUCIBLE_REQUIRES(...)
#define CRUCIBLE_REQUIRES_SHARED(...)
#define CRUCIBLE_EXCLUDES(...)
#define CRUCIBLE_ACQUIRE(...)
#define CRUCIBLE_RELEASE(...)
#define CRUCIBLE_TRY_ACQUIRE(...)
#define CRUCIBLE_NO_THREAD_SAFETY
#define CRUCIBLE_ASSERT_CAPABILITY(cap)
#endif

// The last three of these four expand to nothing, on every build this
// project produces, and that is stated here rather than left to be
// discovered.  CRUCIBLE_LIFETIMEBOUND expands to the annotation
// foundation::lifetime_bound in each build, and also to the attribute
// quarantine::lifetimebound when the build loads the quarantine plugin.  No
// code generator reads the attribute or the annotation.
//
// The previous definition guarded a clang attribute behind
// `#if defined(__clang__)`, which read as "two compilers, one of them
// arms this".  Both halves were false.  GCC 16 is the only supported
// compiler, and it recognises none of these: __has_cpp_attribute
// answers 0 for clang::lifetimebound, gnu::lifetimebound, the
// unqualified lifetimebound, gsl::Owner, gsl::Pointer and
// clang::unsafe_buffer_usage.  So 121 annotated sites across the two
// trees had never once been armed, and the shape of the definition hid
// that behind a compiler nobody builds with.
//
// CRUCIBLE_LIFETIMEBOUND is therefore a claim, not a mechanism.  What
// enforces it is ordinary C++ that GCC does honour: a deleted overload
// taking an rvalue reference in the annotated position, which refuses a
// temporary at the call site.  The rule lifetime-twin of the quarantine
// plugin reads the attribute and requires that overload, so the claim is
// checked although no code generator understands it.  Where no overload
// can refuse the argument, as with a raw pointer whose pointee's lifetime no overload
// set can see, the site states the reason instead and carries no
// annotation: an annotation that enforces nothing is a decoration.
//
// The other three have no consumer in this tree and are kept as names
// so a clang build, if one is ever made, does not fail to compile.
//
// The annotation lets a check of reflection read the mark of a parameter
// with std::meta::annotations_of, because no query reads a vendor
// attribute.  A parameter collects the annotations of each of its
// declarations that a unit sees.
namespace foundation {

// The annotation of a parameter that CRUCIBLE_LIFETIMEBOUND marks: a result
// of its function borrows the argument of the parameter.
struct lifetime_bound final {};

}  // namespace foundation

#if defined(CRUCIBLE_QUARANTINE_ACTIVE)
#define CRUCIBLE_LIFETIMEBOUND [[quarantine::lifetimebound]][[= ::foundation::lifetime_bound{}]]
#else
#define CRUCIBLE_LIFETIMEBOUND [[= ::foundation::lifetime_bound{}]]
#endif
#define CRUCIBLE_OWNER
#define CRUCIBLE_POINTER
#define CRUCIBLE_UNSAFE_BUFFER_USAGE

// The name says relocatable but the check is trivially-copyable. Trivial
// relocatability is a strictly larger set and is not portable across the
// supported compilers, and bulk memcpy needs only trivial copyability.
#define CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(T) \
    static_assert(std::is_trivially_copyable_v<T>, #T " must be trivially copyable for Arena memcpy safety")

// The strict variant is for a type whose fields are addressed by computed
// offset. A hierarchy carrying data members in both base and derived cannot
// satisfy it and takes the plain macro.
#define CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE_STRICT(T)                                                       \
    static_assert(std::is_trivially_copyable_v<T>, #T " must be trivially copyable for Arena memcpy safety"); \
    static_assert(std::is_standard_layout_v<T>, #T " must be standard-layout so offsetof() and "              \
                                                   "serialize/deserialize via per-field offsets is "          \
                                                   "well-defined")

// The standard library declares breakpoint, breakpoint_if_debugging and
// is_debugger_present in <debugging> but ships no definitions for them.
// These are stand-ins with the same behaviour.  No failure arm calls them:
// each failure arm ends by SIGABRT, also under a tracer, so the end of a
// death test does not depend on a debugger.
//
// src/foundation/Platform.cpp holds the bodies of is_debugger_present and
// fail_invariant.  So no includer of this header compiles them, and this
// header includes no system header and no stdio.  Each program that expands
// an assertion macro links the library foundation.

// Test oracles
//   A build with a sanitizer sets CRUCIBLE_QTT_TRACK_CONSUME=1 on each target
//   (the preset flags).  That build runs the test oracles of the base: the
//   consume tracker of fixy/Qtt.h, the mark of a linear end and the compare
//   of the tag of a sum of foundation/core/Choice.h, and the check of a proof
//   of fixy/Fn.h.  A build that sets nothing, or sets 0, runs none of them.
//   has_test_oracles reads the macro one time, and each oracle and each test
//   of an oracle reads has_test_oracles.  Two files read the macro again,
//   because no constant can stand there: fixy/Qtt.h for the ABI tag of a
//   tracked build, and src/foundation/os/Memory.cpp for an alias attribute.
namespace foundation {

#ifdef CRUCIBLE_QTT_TRACK_CONSUME
inline constexpr bool has_test_oracles = CRUCIBLE_QTT_TRACK_CONSUME != 0;
#else
inline constexpr bool has_test_oracles = false;
#endif

}  // namespace foundation

namespace foundation::detail {

// True when a tracer, such as a debugger, is attached to the process.  The
// probe reads TracerPid of /proc/self/status one time for each call.  A
// failed read gives false.
[[nodiscard, gnu::cold]] bool is_debugger_present() noexcept;

[[gnu::always_inline]] inline void breakpoint() noexcept { __builtin_trap(); }

[[gnu::always_inline]] inline void breakpoint_if_debugging() noexcept {
    if (is_debugger_present()) [[unlikely]]
        __builtin_trap();
}

// The failure arm of the check macro below.  It writes
// "foundation: WHAT failed: PREDICATE (FILE:LINE)" to standard error, and
// then it calls abort, also under a tracer.  A debugger stops at the
// SIGABRT, and its stack holds the frame of the failure.  The write uses the
// sink of the Report family and no stdio, so a call from a signal handler is
// safe.
//
// The call is cold and is not inline, so a use site keeps one compare and
// one call, and the arm stays out of the instruction lines of the hot code.
// noreturn lets the caller drop each instruction after the call.  A SIGABRT
// handler that jumps out, as the test probe does, leaves through the jump.
[[noreturn, gnu::cold]] void fail_invariant(const char* what, const char* predicate, const char* file,
                                            int line) noexcept;

}  // namespace foundation::detail

// The check of a fact in the middle of a body, which correct code always
// holds.  A precondition at the start of a body is CRUCIBLE_PRE, and a
// postcondition before a return is CRUCIBLE_POST (foundation/contracts/).
// This check does the test in each build, under NDEBUG and under each
// contract semantic.  So it gives the optimizer no assumption, also in a
// unit with the ignore semantic, where CRUCIBLE_PRE is an [[assume]].  A
// false predicate ends the process through fail_invariant.
//
// Use it in place of CRUCIBLE_PRE in two cases:
//   - The check must hold under the ignore semantic, for example a check
//     that reads a load, which an [[assume]] cannot hold.
//   - The check follows a test that the optimizer can fold it into, such
//     as a switch on the same kind.  GCC 16 folds this plain branch.  It
//     keeps the test of a contract_assert after such a switch.
#define CRUCIBLE_FATAL_INVARIANT(cond)                                                          \
    do {                                                                                        \
        if (!(cond)) [[unlikely]] {                                                             \
            ::foundation::detail::fail_invariant("fatal invariant", #cond, __FILE__, __LINE__); \
        }                                                                                       \
    } while (0)
