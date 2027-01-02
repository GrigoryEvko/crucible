# Tests for the foundation layer.
#
# A foundation test links `foundation` and nothing above it.  The sanitizer
# flags come from the enclosing test/CMakeLists.txt, which adds this
# directory after it computes them.

# The program of a foundation test, with no test of its own: a caller that
# gives its program arguments registers each test itself.
function(foundation_program name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE foundation)
  # Assertions stay armed in every configuration; see crucible_test.
  target_compile_options(${name} PRIVATE -UNDEBUG)
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(${name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()
endfunction()

# foundation_test(<name> [<source>...] [PARTS <part>...])
function(foundation_test name)
  cmake_parse_arguments(PARSE_ARGV 1 _test "" "" "PARTS")
  if(_test_UNPARSED_ARGUMENTS)
    set(_sources ${_test_UNPARSED_ARGUMENTS})
  else()
    set(_sources ${name}.cpp)
  endif()
  foundation_program(${name} ${_sources})
  crucible_register_test(${name} "foundation" ${_test_PARTS})
endfunction()

# Counts the calls that a test makes to the allocation door of
# foundation/core/Heap.h (heap_call_counts.h).  Each reference of the link to a
# take or a release of the door, and to the allocator of the C library, goes to
# a wrapper of heap_call_counts.cpp.  The names are the symbols of the door, so
# a door with another signature fails the link.
function(crucible_counted_heap_test name)
  target_sources(${name} PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/heap_call_counts.cpp)
  target_link_libraries(${name} PRIVATE fixy)
  foreach(_door
      _ZN10foundation4core6detail16heap_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
      _ZN10foundation4core6detail23heap_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
      _ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
      _ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE
      _ZN10foundation4core6detail27heap_try_take_zeroed_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
      _ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE
      _ZN10foundation4core6detail21heap_release_storage_EPvNS1_12RawDoorWords5BytesE
      malloc aligned_alloc calloc free)
    target_link_options(${name} PRIVATE "-Wl,--wrap=${_door}")
  endforeach()
endfunction()

foundation_test(test_platform)
foundation_test(test_signature)
# The two sentinels count their failed checks in a Tally of the Check family,
# whose cold reports are in the library fixy.
foundation_test(test_algebra_core)
target_link_libraries(test_algebra_core PRIVATE fixy)
foundation_test(test_lattices_core)
target_link_libraries(test_lattices_core PRIVATE fixy)
# Each operation of each lattice keeps its carrier or refuses.  The test
# runs add and mul under the abort probe.
foundation_test(test_lattice_closure)
foundation_test(test_lattices_bands)
# The laws of each float lattice hold bit for bit at the infinities, the
# two zeros and the subnormals.
foundation_test(test_float_lattice_laws)
foundation_test(test_lattices_counters)
foundation_test(test_counter_clock_attacks)
foundation_test(test_effects_core)
foundation_test(test_effects_resources)
foundation_test(test_ctx)
foundation_test(test_capability)
foundation_test(test_moved_from_token)
foundation_test(test_computation)
foundation_test(test_diag)
# The JSON emitter keeps a small stack frame.  A frame larger than 8 KiB in
# a function that the test instantiates stops the build of the test.
foundation_test(test_json_emitter_frame)
target_compile_options(test_json_emitter_frame PRIVATE -Werror=frame-larger-than=8192)
foundation_test(test_pinned)
foundation_test(test_brand)
# The singleton root of a tag: a release clears its live count, and a second
# live root of one tag ends the process in a child.
foundation_test(test_singleton_root)
# The claim of the one live holder of a tag: its end frees the tag, a moved
# claim keeps it for its owner, and a claim and a singleton root stay apart.
foundation_test(test_singleton_claim)
target_link_libraries(test_singleton_claim PRIVATE fixy)
# A box of cells in a region of MADV_WIPEONFORK: the parent keeps its cells,
# and a child reads each one at T{}.
foundation_test(test_os_wipe_on_fork_box)
target_link_libraries(test_os_wipe_on_fork_box PRIVATE fixy)
# Each reduction of foundation/Simd.h at the limits of each lane type.  In
# the preset ubsan-strict, a signed overflow ends the test.
foundation_test(test_simd_reduction_limits)
# The add, the subtract, the multiply and the negate of foundation/Simd.h at
# the limits of each lane type.  In the preset ubsan-strict, a signed overflow
# ends the test.
foundation_test(test_simd_operator_limits)
# Each comparison, the prefix mask, the questions about a mask and the sum of
# foundation/Simd.h, at 32 to 128 bytes, against the scalar operation.  The first
# program runs the registers of the level of the build.  Two programs more compile
# for the registers of SSE2 and for those of AVX-512.
foundation_test(test_simd_wide_masks)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_test(test_simd_wide_masks_v1 test_simd_wide_masks.cpp)
  target_compile_options(test_simd_wide_masks_v1 PRIVATE -march=x86-64)
  foundation_test(test_simd_wide_masks_v4 test_simd_wide_masks.cpp)
  target_compile_options(test_simd_wide_masks_v4 PRIVATE -march=x86-64-v4)
endif()
# The shifts of foundation/Simd.h for each count of each lane type against the
# scalar shift, and the refusals of mint_shift_count.  The digest of the
# results is the same at each x86 level.
foundation_test(test_simd_shift)
target_link_libraries(test_simd_shift PRIVATE fixy)
set_property(TEST test_simd_shift APPEND PROPERTY LABELS output_digest)
# move_lanes_up and scan_max of foundation/Simd.h against a scalar loop, for
# each count of places and for each place of the highest lane.
foundation_test(test_simd_lanes)
target_link_libraries(test_simd_lanes PRIVATE fixy)
# lookup_nibbles of foundation/Simd.h against a scalar loop, for each of the
# 256 index bytes in each lane, at 16, 32 and 64 lanes.  The Debug build runs
# the generic shuffle, and the Release build runs vpshufb of AVX2 and of
# AVX-512BW.
foundation_test(test_simd_lookup_nibbles)
# The prefix load and the prefix store of foundation/Simd.h for each count, at
# 16, 32 and 64 bytes, and the division of floating lanes.  The Debug build
# runs the copy arm under the address sanitizer, and the Release build runs
# the masked arm of AVX-512BW.  One program more compiles for x86-64-v4, so a
# build with a sanitizer runs the masked arm too, whose bytes the arm gives to
# the sanitizer (foundation/core/BuiltinAccess.h).
foundation_test(test_simd_prefix)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_test(test_simd_prefix_v4 test_simd_prefix.cpp)
  target_compile_options(test_simd_prefix_v4 PRIVATE -march=x86-64-v4)
endif()
# An access of a target builtin past a block, for which GCC emits no check:
# a masked load, a masked store and a store past the caches.  Each one ends
# with the report of AddressSanitizer.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  add_executable(test_builtin_access_overrun test_builtin_access_overrun.cpp)
  target_link_libraries(test_builtin_access_overrun PRIVATE fixy)
  target_compile_options(test_builtin_access_overrun PRIVATE -march=x86-64-v4)
  foreach(_access IN ITEMS "load;READ of size 48" "store;WRITE of size 48" "line;WRITE of size 64")
    list(POP_FRONT _access _word)
    crucible_part_test(test_builtin_access_overrun_${_word} test_builtin_access_overrun ${_word})
    set_tests_properties(test_builtin_access_overrun_${_word} PROPERTIES LABELS "foundation"
                         PASS_REGULAR_EXPRESSION "AddressSanitizer: heap-buffer-overflow[^\n]*\n${_access}")
  endforeach()
endif()

# Negative-compile fixtures for the foundation layer.
#
# A fixture is a translation unit that must fail to compile.  The test
# passes only when every regex given here appears in what the compiler
# itself said (`loop fixture` reads the SARIF log of the compile, which
# holds no source line, so the source of a fixture cannot satisfy a regex).
#
# Two regexes are the minimum, by construction: the boilerplate reason
# and a project-specific token.  A gate made of one bare identifier is
# satisfied by "'X' was not declared in this scope", which proves that
# the fixture failed, not that it failed for the documented reason.
#
# CRUCIBLE_NEG_STRICT_SINGLE_ERROR=1 is set on every fixture, so a file
# that rejects at two distinct lines is red: a fixture documents one
# rejection, and a second one means the regexes may be witnessing the
# wrong thing.
crucible_fixture_template(fixture_template_foundation foundation)
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_foundation)
cmake_language(DEFER CALL crucible_label_strict_fixtures foundation_neg)
function(foundation_neg_compile_test name)
  math(EXPR _written "${ARGC} - 1")
  crucible_add_fixture(${name} "${CMAKE_CURRENT_SOURCE_DIR}/neg/${name}.cpp" ${_written} ${ARGN})
endfunction()

# The fixture that proves the harness fires: a concept the argument does
# not satisfy, gated on the reason and on the concept's name as the
# compiler spells it in its satisfaction note.
foundation_neg_compile_test(neg_constraint_failure_names_the_concept
  "constraints not satisfied"
  "satisfaction of .HalvesEvenly<T>.")

# check_end_order of foundation/core/EndOrder.h refuses a holder whose borrower
# stands before its lender, so the borrower ends after its lender and uses it.
foundation_neg_compile_test(neg_end_order_borrower_before_its_lender
  "static assertion failed: end order: the end of a member runs code and can use a later member of the class"
  "static assertion failed: .anonymous.::Holder::writer"
  "static assertion failed: .anonymous.::Holder::items"
  "neg_end_order_borrower_before_its_lender\\.cpp:[0-9]+:[0-9]+: error: static assertion failed")

# The platform floor of foundation/Platform.h refuses a target that breaks
# one of its assumptions.  Each fixture includes the header, and the test
# gives the compiler the flags of the refused target in
# CRUCIBLE_NEG_EXTRA_FLAGS.  The flags do not go on the fixture target: the
# compile database then holds a unit of the host, which each guard that
# preprocesses the database can read.
#
# GCC lets -U remove a predefined macro.  The first two fixtures set the
# architecture macros of an unsupported architecture and of an Apple aarch64
# target.  The first regex names the #error of the header, and the second
# names its rule.  With these macros, a system header of an x86_64 host looks
# for the headers of a 32-bit target, and a fixture must fail only for its own
# reason.  So -Wfatal-errors stops each compile at the #error.
foundation_neg_compile_test(neg_platform_unsupported_architecture
  "Platform\\.h:[0-9]+:[0-9]+: error: #error"
  "foundation supports x86_64 and aarch64 only")
set_property(TEST neg_platform_unsupported_architecture APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-U__x86_64__ -U__aarch64__ -Wfatal-errors")
foundation_neg_compile_test(neg_platform_apple_aarch64
  "Platform\\.h:[0-9]+:[0-9]+: error: #error"
  "Apple aarch64 cores have 128-byte cache lines")
set_property(TEST neg_platform_apple_aarch64 APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-U__x86_64__ -D__aarch64__ -D__APPLE__ -Wfatal-errors")
# The floor also reads the interference sizes that GCC gives the target, and
# a --param option sets each of them.  The first regex names the static
# assertion of the header, and the second names its rule.  The destructive
# check applies only on x86_64, because GCC gives most aarch64 targets a
# destructive size of 256 that names no cache line.  So the fixture of that
# check exists only on x86_64.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_neg_compile_test(neg_platform_destructive_interference_size
    "Platform\\.h:[0-9]+:[0-9]+: error: static assertion failed"
    "the tree separates two shared atomics by 64 bytes")
  set_property(TEST neg_platform_destructive_interference_size APPEND PROPERTY ENVIRONMENT
    "CRUCIBLE_NEG_EXTRA_FLAGS=--param=destructive-interference-size=128")
  # The name of the target namespace is the highest step of a ladder of
  # vector extensions, so a set that skips a step has no name.
  foundation_neg_compile_test(neg_platform_simd_target_gap
    "Platform\\.h:[0-9]+:[0-9]+: error: #error"
    "the vector extensions of the target skip a step of the ladder")
  set_property(TEST neg_platform_simd_target_gap APPEND PROPERTY ENVIRONMENT
    "CRUCIBLE_NEG_EXTRA_FLAGS=-mavx512f -U__AVX2__ -Wfatal-errors")
endif()
foundation_neg_compile_test(neg_platform_longer_cache_line
  "Platform\\.h:[0-9]+:[0-9]+: error: static assertion failed"
  "the tree assumes 64-byte cache lines, and GCC gives a longer line")
set_property(TEST neg_platform_longer_cache_line APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=--param=l1-cache-line-size=128 --param=constructive-interference-size=128")
# The base has three check forms: CRUCIBLE_PRE, CRUCIBLE_POST and
# CRUCIBLE_FATAL_INVARIANT.  A check that NDEBUG removes, or that becomes an
# assumption, has no macro.  The first regex names the refusal, and the
# second names the macro.
foundation_neg_compile_test(neg_platform_assert_is_gone
  "was not declared in this scope"
  ".CRUCIBLE_ASSERT.")
foundation_neg_compile_test(neg_platform_debug_assert_is_gone
  "was not declared in this scope"
  ".CRUCIBLE_DEBUG_ASSERT.")
foundation_neg_compile_test(neg_platform_invariant_is_gone
  "was not declared in this scope"
  ".CRUCIBLE_INVARIANT.")

# Two lattices that pass every law comparing elements through leq alone.
# The first has a leq that runs against its join, the second has bottom()
# above top().  The laws that tie the order to join, meet and the bounds
# refuse both, at a verify helper and at Graded.  The second regex of each
# names the law function and the refused lattice.
foundation_neg_compile_test(neg_lattice_order_against_join
  "no matching function for call to .verify_lattice_axioms_at<Inverted>"
  "the expression .\\(laws_hold<L>\\)\\(\\) \\[with L = foundation::algebra::detail::InvertedOrder\\]. evaluated to .false.")
foundation_neg_compile_test(neg_lattice_bottom_above_top
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "the expression .\\(laws_hold<L>\\)\\(\\) \\[with L = foundation::algebra::detail::ExchangedBounds\\]. evaluated to .false.")
# A lattice whose name() gives a type other than a TextView.  lattice_name
# refuses it, so the name never falls back to the sentinel with no error.
foundation_neg_compile_test(neg_lattice_name_of_another_type
  "static assertion failed: foundation::algebra::lattice_name: the name\\(\\) of a lattice gives a foundation::core::TextView"
  "\\[with L = ForeignNamedLattice\\]")
# Two operation pairs with the signature of a semiring and not its laws:
# subtraction for add, and the maximum for both add and mul.  The laws at
# zero() and one() refuse both at the verify helper.
foundation_neg_compile_test(neg_semiring_subtraction_for_add
  "no matching function for call to .verify_semiring_axioms_at<Subtraction>"
  "the expression .\\(semiring_laws_hold<S>\\)\\(\\) \\[with S = foundation::algebra::detail::SubtractionSemiring\\]. evaluated to .false.")
foundation_neg_compile_test(neg_semiring_zero_does_not_annihilate
  "no matching function for call to .verify_semiring_axioms_at<\\{anonymous\\}::MaxMax>"
  "the expression .\\(semiring_laws_hold<S>\\)\\(\\) \\[with S = <unnamed>::MaxMax\\]. evaluated to .false.")
# An interval of use counts with its low end above its high end, and a write to
# a count of a grade after the check of its constructor.
foundation_neg_compile_test(neg_qtt_grade_low_end_above_high_end
  "non-constant condition for static assertion"
  "foundation/algebra/lattices/QttSemiring\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression")
foundation_neg_compile_test(neg_qtt_grade_count_written
  "assignment of read-only member .foundation::algebra::lattices::QttGrade::high."
  "neg_qtt_grade_count_written\\.cpp:[0-9]+:[0-9]+: error:")
# Two shapes that are no partial commutative monoid: an add that is not
# commutative, which the claim at its witnesses refuses, and a carrier with
# no unit, which the signature of the claim refuses.
foundation_neg_compile_test(neg_partial_monoid_not_commutative
  "use of invalid variable template .is_claimed<\\{anonymous\\}::LeftChoice>."
  "the expression .\\(verify_partial_commutative_monoid_over<Monoid>\\)\\(<unnamed>::kNone, <unnamed>::kFirst, <unnamed>::kSecond\\) \\[with Monoid = <unnamed>::LeftChoice\\]. evaluated to .false.")
foundation_neg_compile_test(neg_partial_monoid_no_unit
  "no matching function for call to .verify_partial_commutative_monoid_over<\\{anonymous\\}::PositiveCount>"
  "required for the satisfaction of .PartialMonoidShape<M>. \\[with M = <unnamed>::PositiveCount\\]")

# A grade outside the lattice's order is rejected during constant
# evaluation by the in-body CRUCIBLE_PRE: a stored grade at the keyed
# constructor, and a value that is its own grade at the constructor from
# the value alone.  The first regex of each proves the trap came from the
# guard in Graded.h, and the second names the constructor it refused.
foundation_neg_compile_test(neg_graded_stored_grade_outside_the_order
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "Graded<foundation::algebra::detail::self_test_authority>\\(foundation::algebra::detail::self_test_authority::key\\(\\), .*, 9\\)")
foundation_neg_compile_test(neg_graded_set_grade_outside_the_order
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "Graded<.*OneByteValue>::set_grade<foundation::algebra::detail::self_test_authority>\\(foundation::algebra::detail::self_test_authority::key\\(\\), 9\\)")
foundation_neg_compile_test(neg_graded_element_grade_outside_the_order
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "TrivialChainLattice, unsigned char>::Graded\\(9\\)")

# Where the grade is the value, the grade that the keyed constructor
# takes is a witness.  The same guard refuses a witness inside the order
# that names another grade.
foundation_neg_compile_test(neg_graded_witness_names_another_grade
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "MonotoneLattice<int(, foundation::core::Ascending)?>, int>::Graded<\\{anonymous\\}::fixture_authority>\\(\\{anonymous\\}::fixture_authority::key\\(\\), 5, 10\\)")

# An order states that it is strict and total.  A comparison with <= has the
# signature of an order and no statement, so it makes no lattice.
foundation_neg_compile_test(neg_core_order_lattice_of_an_order_with_no_statement
  "error: template constraint failure for .template<class T, class Cmp>  requires  OrderOf<Cmp, T> struct foundation::algebra::lattices::MonotoneLattice."
  "required for the satisfaction of .StatesTotalOrder<Order>. \\[with Order = .*NotStrict\\]")

# A stored grade is a claim about the value, and each door that makes one
# asks for a grade_key<Authority>.  Braces with no key meet no
# constructor, a key built outside its authority meets the private
# constructor, and a lattice that states nothing about its grade opens
# neither the keyless write in place nor a default value.  The second
# regex of each names the refused candidate or the claim-subject gate.
foundation_neg_compile_test(neg_graded_grade_without_key
  "no matching function for call to .foundation::algebra::Graded<.*OneByteValue>::Graded\\(<brace-enclosed initializer list>\\)."
  "candidate [0-9]+: .template<class Authority> +requires +admits_authority_<Authority> constexpr foundation::algebra::Graded<M, L, T, Door>::Graded\\(const foundation::algebra::grade_key<Authority>&, T, grade_type\\)")
foundation_neg_compile_test(neg_graded_set_grade_without_key
  "no matching function for call to .foundation::algebra::Graded<.*OneByteValue>::set_grade\\(bool\\)."
  "candidate [0-9]+: .template<class Authority> constexpr void foundation::algebra::Graded<M, L, T, Door>::set_grade\\(const foundation::algebra::grade_key<Authority>&, grade_type\\) &")
foundation_neg_compile_test(neg_graded_key_outside_its_authority
  "grade_key<Authority>::grade_key\\(\\) \\[with Authority = \\{anonymous\\}::Stranger\\]. is private within this context"
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_graded_peek_mut_without_key
  "no matching function for call to .foundation::algebra::Graded<.*OneByteValue>::peek_mut\\(\\)."
  "required for the satisfaction of .GradeIgnoresBytes<L>. \\[with L = foundation::algebra::detail::TrivialBoolLattice\\]"
  "the expression .as_one_constraint\\(bool\\)\\(StatesSlot<L>\\) \\[with L = foundation::algebra::detail::TrivialBoolLattice\\]. evaluated to .false.")

# The orientation and the subject of a lattice are concepts and alias
# templates, which no unit can specialize.  A specialization of the concept
# that a gate or the orientation of a product reads does not compile, and
# the gate keeps its verdict.
foundation_neg_compile_test(neg_claim_orientation_specialized
  "template-id .OrientedWeakerIsHigher<\\{anonymous\\}::Stronger>. used as a declarator"
  "neg_claim_orientation_specialized\\.cpp:22:[0-9]+: error:")
foundation_neg_compile_test(neg_claim_subject_specialized
  "template-id .StatesSlot<\\{anonymous\\}::AboutTheBytes>. used as a declarator"
  "neg_claim_subject_specialized\\.cpp:19:[0-9]+: error:")
foundation_neg_compile_test(neg_product_orientation_specialized
  "template-id .OrientedStrongerIsHigher<\\{anonymous\\}::Stronger>. used as a declarator"
  "neg_product_orientation_specialized\\.cpp:24:[0-9]+: error:")
# The old variable and function template spellings of the orientation and
# the subject compile on the tree before the concepts, in a PROBE region,
# and they name nothing on this tree.
foundation_neg_compile_test(neg_claim_orientation_v_specialized
  "expected initializer before .<. token"
  "neg_claim_orientation_v_specialized\\.cpp:25:[0-9]+: error:")
foundation_neg_compile_test(neg_claim_subject_v_specialized
  "expected initializer before .<. token"
  "neg_claim_subject_v_specialized\\.cpp:22:[0-9]+: error:")
foundation_neg_compile_test(neg_product_orientation_function_specialized
  "expected initializer before .<. token"
  "neg_product_orientation_function_specialized\\.cpp:25:[0-9]+: error:")

# A member claim_orientation or claim_subject of another type is a misspelt
# statement.  The gate stops the build at a call whose name gives the fix,
# and the member does not fall back to a derived answer.
foundation_neg_compile_test(neg_claim_orientation_mistyped
  "call to non-.constexpr. function .void foundation::algebra::detail::claim_orientation_must_be_a_ClaimOrientation_so_state_weaker_or_stronger_or_remove_the_member\\(\\)."
  "neg_claim_orientation_mistyped\\.cpp:19:[0-9]+: error: non-constant condition for static assertion")
foundation_neg_compile_test(neg_claim_subject_mistyped
  "call to non-.constexpr. function .void foundation::algebra::detail::claim_subject_must_be_a_ClaimSubject_so_state_bytes_or_slot_or_remove_the_member\\(\\)."
  "neg_claim_subject_mistyped\\.cpp:19:[0-9]+: error: non-constant condition for static assertion")

# The mask of an effect row is a function at namespace scope that is not a
# template, so an explicit specialization of the function matches no
# template.
foundation_neg_compile_test(neg_row_descriptor_specialized
  "template-id .row_descriptor<>. for .consteval foundation::effects::EffectRowLattice::element_type foundation::effects::row_descriptor\\(std::meta::info\\). does not match any template declaration"
  "neg_row_descriptor_specialized\\.cpp:12:[0-9]+: error:")
# The old variable spelling of the mask compiles on the tree before the
# function, in a PROBE region, and it names nothing on this tree.
foundation_neg_compile_test(neg_row_descriptor_v_specialized
  "expected initializer before .<. token"
  "neg_row_descriptor_v_specialized\\.cpp:13:[0-9]+: error:")
# The member type of a pointer to member comes from a member of a class that
# is not a template, and the argument of its return type is the answer.  An
# explicit specialization that states a different member type does not keep
# that return type, so the language refuses it.
foundation_neg_compile_test(neg_type_components_forged_member_type
  "template-id .member_of<\\{anonymous\\}::Needle, \\{anonymous\\}::Holder>. for .constexpr std::type_identity<long int> foundation::reflect::detail::member_pointer_parts_::member_of\\("
  "does not match any template declaration")
# The observable atoms come from a function at namespace scope that is not
# a template, so an explicit specialization of the function matches no
# template.
foundation_neg_compile_test(neg_effect_forged_is_observable
  "template-id .is_observable<>. for .consteval bool foundation::effects::is_observable\\(Effect\\). does not match any template declaration"
  "neg_effect_forged_is_observable\\.cpp:10:[0-9]+: error:")
foundation_neg_compile_test(neg_graded_default_value_claims_bytes
  "no matching function for call to .foundation::algebra::Graded<.*OneByteValue>::Graded\\(\\)."
  "required by the constraints of .template<foundation::algebra::ModalityKind M, class L, class T, class Door> constexpr foundation::algebra::Graded<M, L, T, Door>::Graded\\(\\) requires ! foundation::algebra::Graded<M, L, T, Door>::stores_grade_ \\|\\| \\(GradeIgnoresBytes<L>\\).")

# Weakening down the lattice is rejected during constant evaluation by
# the in-body CRUCIBLE_PRE.  The first regex is the trap the shim uses to
# poison the evaluation, and the second proves the trap came from the
# guard in weaken rather than from anywhere else.
foundation_neg_compile_test(neg_graded_weaken_below_current_grade
  "is not a constant expression"
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro")

# Two counter axes are one lattice under two tags.  The element types
# have no conversion, so comparing an epoch with a generation has no
# candidate.  The second regex names the two operand types.
foundation_neg_compile_test(neg_strong_counter_axes_do_not_mix
  "no match for .operator==."
  "operand types are .const foundation::algebra::lattices::Epoch. .aka .const foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::element_type")

# A clock slot at the largest value cannot advance, because the
# increment would wrap.  The CRUCIBLE_PRE guard in successor_at poisons
# the constant evaluation, and the location regex proves the trap came
# from that guard.
foundation_neg_compile_test(neg_happens_before_successor_overflows
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .foundation::algebra::lattices::HappensBeforeLattice<2>::successor_at\\("
  "foundation/algebra/lattices/HappensBefore\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# The attacks on the counters and the clock that the compiler refuses.
# test_counter_clock_attacks holds the ones that compile.
#
# The largest count has no successor, because the step would wrap.
foundation_neg_compile_test(neg_strong_counter_successor_overflows
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::peak_bytes>::successor\\("
  "foundation/algebra/lattices/StrongCounterLattice\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
# A version axis has no top, so no call names its newest count, either on
# the axis or as the bottom of its dual.  A vector clock has no top.
foundation_neg_compile_test(neg_strong_counter_top_of_version
  "no matching function for call to .foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::top\\(\\)."
  "the expression ..Tag::claim_orientation. == foundation::algebra::ClaimOrientation::weaker_is_higher .with Tag = foundation::algebra::lattices::counter_tags::epoch.. evaluated to .false.")
foundation_neg_compile_test(neg_strong_counter_dual_bottom_of_version
  "no matching function for call to .foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch> >::bottom\\(\\)."
  "required for the satisfaction of .BoundedAboveLattice<L>. .with L = foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>.")
foundation_neg_compile_test(neg_happens_before_top
  ".top. is not a member of .HB. .aka .foundation::algebra::lattices::HappensBeforeLattice<2>.."
  "neg_happens_before_top\\.cpp:[0-9]+:[0-9]+: error:")
# A counter that exists cannot be edited in place.
foundation_neg_compile_test(neg_strong_counter_count_is_private
  "is private within this context"
  "StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::element_type::value_.")
# No integer states a count, no bytes of another axis rebuild one, the
# checked lifetime start refuses one, and the checked image read needs a
# context that owns IO.  Two versions have no sum.
foundation_neg_compile_test(neg_strong_counter_from_integer
  "element_type::element_type\\(uint64_t\\) .with Tag = foundation::algebra::lattices::counter_tags::epoch.* is private within this context"
  "StrongCounterLattice<Tag>::element_type::element_type")

# A concurrent row admits resource tags only, and it refuses a pack whose
# sum on one axis wraps.  A pair whose sum wraps on one axis is not
# schedulable together and has no sum type.  A tag whose kind names no
# axis is not a tag, and neither is a lookalike of a real axis.  The
# second regex of each names the constraint that refused.
foundation_neg_compile_test(neg_concurrent_row_refuses_a_non_tag
  "template constraint failure for .template<class ... Tags> +requires"
  "the expression .\\(\\.\\.\\. && ResourceTag<Tags>\\) \\[with Tags = \\{int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_concurrent_row_that_wraps_on_one_axis
  "template constraint failure for .template<class ... Tags> +requires"
  "the expression .\\(pack_sums_fit_<Tags \\.\\.\\.>\\)\\(\\) \\[with Tags = \\{foundation::effects::resource::SmBudget<18446744073709551615>, foundation::effects::resource::SmBudget<2>\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_concurrent_rows_that_wrap_are_not_schedulable
  "constraints not satisfied"
  "satisfaction of .ConcurrentlySchedulable<First, Second>.")
foundation_neg_compile_test(neg_concurrent_row_sum_that_wraps
  "template constraint failure for .template<class R1, class R2> +requires +ConcurrentlySchedulable<R1, R2> using foundation::effects::concurrent_row_sum_t"
  "the expression .\\(sums_fit_pairwise_<R1, R2>\\)\\(\\) .with R1 = foundation::effects::ConcurrentRow<foundation::effects::resource::HbmBytes<18446744073709551615> >")
# The sum of any number of rows has no type when a partial sum wraps or an
# argument is not a row.  The constraint refuses at the call site, before
# the fold names a partial sum.
foundation_neg_compile_test(neg_concurrent_row_n_that_wraps
  "template constraint failure for .template<class \\.\\.\\. Rs> +requires \\(rows_sum_fit_<Rs \\.\\.\\.>\\)\\(\\) using foundation::effects::concurrent_row_n_t"
  "the expression .\\(rows_sum_fit_<Rs \\.\\.\\.>\\)\\(\\) \\[with Rs = \\{foundation::effects::ConcurrentRow<foundation::effects::resource::SmBudget<18446744073709551615> >, foundation::effects::ConcurrentRow<foundation::effects::resource::SmBudget<1> >, foundation::effects::ConcurrentRow<>\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_concurrent_row_n_refuses_a_non_row
  "template constraint failure for .template<class \\.\\.\\. Rs> +requires \\(rows_sum_fit_<Rs \\.\\.\\.>\\)\\(\\) using foundation::effects::concurrent_row_n_t"
  "the expression .\\(rows_sum_fit_<Rs \\.\\.\\.>\\)\\(\\) \\[with Rs = \\{int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_resource_tag_refuses_a_forged_kind
  "constraints not satisfied"
  "nested requirement .IsResourceKind<.*>. is not satisfied")
foundation_neg_compile_test(neg_resource_tag_refuses_a_lookalike
  "no matching function for call to .admit_tag<LookalikeSmBudget>\\(\\)."
  "nested requirement .is_axis_tag_<T>\\(\\). is not satisfied")

# The check file of Resources.h asks each class template in namespace
# resource for a top-level alias of its name.  The fixture plants a class
# template with no alias and includes the check file after it.
foundation_neg_compile_test(neg_resource_tag_template_without_an_alias
  "static assertion failed: A tag template in namespace resource has no top-level alias of its name in foundation::effects"
  "layer/checks/foundation/effects/Resources\\.cpp:[0-9]+:[0-9]+: error: static assertion failed")

# A mask built during constant evaluation from a bit that names no
# effect atom reaches the trap in from_raw.  The location regex proves
# the trap came from Row.h rather than from the fixture.
foundation_neg_compile_test(neg_effect_mask_from_raw_refuses_a_high_bit
  "is not a constant expression"
  "foundation/effects/Row\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\).")
# The byte seal of a mask refuses each route from bytes to a mask, which calls
# no constructor and so could build a mask with a bit that names no atom:
# decode, and the checked lifetime start.
foundation_neg_compile_test(neg_effect_mask_decode
  "no matching function for call to .decode<Mask>"
  "EffectMask")
foundation_neg_compile_test(neg_effect_mask_lifetime_start
  "no matching function for call to .start_as_array<foundation::effects::EffectMask>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::effects::EffectMask\\]")
foundation_neg_compile_test(neg_strong_counter_bit_cast_retag
  "no matching function for call to .bit_cast<foundation::algebra::lattices::Generation>"
  "the expression .is_trivially_copyable_v<_To> .with _To = foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::generation>::element_type.. evaluated to .false.")
foundation_neg_compile_test(neg_strong_counter_start_as_array
  "no matching function for call to .start_as_array<foundation::algebra::lattices::Epoch>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::element_type.")
foundation_neg_compile_test(neg_strong_counter_image_without_io
  "no matching function for call to .mint_from_image<foundation::algebra::lattices::EpochLattice>\\("
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::IO>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
foundation_neg_compile_test(neg_strong_counter_image_in_test_scope_without_io
  "no matching function for call to .mint_from_image<foundation::algebra::lattices::GenerationLattice>\\("
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::IO>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >.")
foundation_neg_compile_test(neg_strong_counter_sum_on_version
  "no matching function for call to .foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::saturating_sum"
  "the expression .\\(Tag::claim_orientation\\) == foundation::algebra::ClaimOrientation::weaker_is_higher .with Tag = foundation::algebra::lattices::counter_tags::epoch.. evaluated to .false.")
# A generation cannot be built from an epoch.
foundation_neg_compile_test(neg_strong_counter_retag_by_construction
  "no matching function for call to .foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::generation>::element_type::element_type\\(<brace-enclosed initializer list>\\)."
  "no known conversion for argument 1 from .const foundation::algebra::lattices::Epoch. .aka .const foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>::element_type.. to .uint64_t.")
# The join of one axis takes that axis only.
foundation_neg_compile_test(neg_strong_counter_join_across_axes
  "cannot convert .element_type<foundation::algebra::lattices::counter_tags::generation>. to .element_type<foundation::algebra::lattices::counter_tags::epoch>."
  "initializing argument 2 of .static constexpr foundation::algebra::lattices::StrongCounterLattice<Tag>::element_type foundation::algebra::lattices::StrongCounterLattice<Tag>::join\\(")
# In Graded, up is the weaker claim.  A version counter in its numeric
# order, a product with one such component, the dual of a use counter and
# the determinism chain each put the stronger claim higher, and the
# orientation of a chain that states none is unknown.  Graded refuses
# each of them as a stored grade.  The second regex names the refused
# lattice beside a payload that it does not name, and the third says that
# neither the orientation nor a grade derived from the value admits it.
foundation_neg_compile_test(neg_graded_version_counter_numeric_order
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "satisfaction of .LatticeGradesValue<L, T>. .with L = foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>. T = int."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_graded_version_counter_in_product
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "satisfaction of .LatticeGradesValue<L, T>. .with L = foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch> >, foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::generation> >. T = int."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_graded_use_counter_dual
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "satisfaction of .LatticeGradesValue<L, T>. .with L = foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::peak_bytes> >. T = int."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_graded_stored_grade_in_a_stronger_up_chain
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "satisfaction of .LatticeGradesValue<L, T>. .with L = foundation::algebra::lattices::DetSafeLattice. T = int."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_graded_stored_grade_in_an_unstated_order
  "template constraint failure for .template<foundation::algebra::ModalityKind M, class L, class T, class Door> +requires +LatticeGradesValue<L, T> class foundation::algebra::Graded."
  "satisfaction of .LatticeGradesValue<L, T>. .with L = <unnamed>::UnstatedChain. T = int."
  "no operand of the disjunction is satisfied")
# A counter tag that does not state its claim orientation is refused.
foundation_neg_compile_test(neg_counter_tag_without_orientation
  "template constraint failure for .template<class Tag> +requires +CounterTag<Tag> struct foundation::algebra::lattices::StrongCounterLattice."
  "the required expression .Tag::claim_orientation. is invalid")
# A counter tag that states a name and an orientation but carries a data
# member is refused by the emptiness check of CounterTag.
foundation_neg_compile_test(neg_counter_tag_with_state
  "template constraint failure for .template<class Tag> +requires +CounterTag<Tag> struct foundation::algebra::lattices::StrongCounterLattice."
  "the expression .is_empty_v<Tag> \\[with Tag = stateful_step\\]. evaluated to .false.")
# No array of integers states a clock, and no bytes rebuild one.
foundation_neg_compile_test(neg_happens_before_clock_from_integers
  "element_type::element_type\\(const std::array<long unsigned int, N>&\\) .with long unsigned int N = 2. Tag = void.* is private within this context"
  "HappensBeforeLattice<N, Tag>::element_type::element_type")
foundation_neg_compile_test(neg_happens_before_image_without_io
  "no matching function for call to .mint_from_image<HB>\\(.*foundation::algebra::lattices::HappensBeforeLattice<2>::image_type\\)"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::IO>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >.")
# A clock over a tag with no number has no image door, even under IO.
foundation_neg_compile_test(neg_happens_before_image_without_number
  "no matching function for call to .mint_from_image<HB>\\(.*foundation::algebra::lattices::HappensBeforeLattice<2, neg_happens_before_image_without_number_types::UnnumberedClock>::image_type&\\)"
  "required for the satisfaction of .ImageLattice<Lattice>. .with Lattice = foundation::algebra::lattices::HappensBeforeLattice<2, neg_happens_before_image_without_number_types::UnnumberedClock>.")
foundation_neg_compile_test(neg_happens_before_bit_cast
  "no matching function for call to .bit_cast<foundation::algebra::lattices::HappensBeforeLattice<2>::element_type>"
  "the expression .is_trivially_copyable_v<_To> .with _To = foundation::algebra::lattices::HappensBeforeLattice<2, void>::element_type.. evaluated to .false.")
# A clock of two slots has no slot two.
foundation_neg_compile_test(neg_happens_before_slot_out_of_range
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .\\{anonymous\\}::clock\\.foundation::algebra::lattices::HappensBeforeLattice<2>::element_type::operator..\\(2\\)."
  "foundation/algebra/lattices/HappensBefore\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_FATAL_INVARIANT.")
# A receive onto a slot at the largest count cannot count the receive.
foundation_neg_compile_test(neg_happens_before_merge_overflows
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .foundation::algebra::lattices::HappensBeforeLattice<2>::causal_merge\\(local, received, 0\\)."
  "in .constexpr. expansion of .foundation::algebra::lattices::HappensBeforeLattice<2>::successor_at\\("
  "foundation/algebra/lattices/HappensBefore\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
# A clock that exists cannot be edited in place.
foundation_neg_compile_test(neg_happens_before_clock_is_private
  "is private within this context"
  "HappensBeforeLattice<2>::element_type::clock_.")
# Clocks of two protocols do not join.
foundation_neg_compile_test(neg_happens_before_tags_do_not_join
  "cannot convert .element_type<.*KernelOrderClock>. to .element_type<.*ReplayClock>."
  "initializing argument 2 of .static constexpr foundation::algebra::lattices::HappensBeforeLattice<N, Tag>::element_type foundation::algebra::lattices::HappensBeforeLattice<N, Tag>::join\\(")

# A capability source authorizes only its permitted row.
foundation_neg_compile_test(neg_mint_cap_outside_permitted_row
  "constraints not satisfied"
  "CanMintCap")

# The row of a context is the bound of mint_from_ctx, not what its source
# permits, and a source is not a context.  The second regex of each names
# the conjunct of the gate and the type that it refused.
foundation_neg_compile_test(neg_mint_from_ctx_atom_outside_the_row
  "no matching function for call to .mint_from_ctx<foundation::effects::Effect::IO>\\(const foundation::effects::detail::ctx_witnesses::BgWitness&\\)."
  "required for the satisfaction of .CtxOwnsCapability<Ctx, E>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >; E = foundation::effects::Effect::IO\\]")
foundation_neg_compile_test(neg_mint_from_ctx_source_is_not_a_context
  "no matching function for call to .mint_from_ctx<foundation::effects::Effect::Alloc>\\(const foundation::effects::Bg&\\)."
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = foundation::effects::Bg\\]")
# The tag door reads the source of the context, and the row is its bound.
foundation_neg_compile_test(neg_extract_bare_from_ctx_atom_outside_the_row
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::IO>\\(const ObserveCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Nondet> >; E = foundation::effects::Effect::IO\\]")

# The mint of a held context takes a level above the level that the context
# holds, and a level of the enum of a layer.  The second regex of each names
# the concept that refuses.
foundation_neg_compile_test(neg_held_context_below_its_level
  "no matching function for call to .mint_held_context<\\(foundation::GateLevel\\)1>\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(foundation::GateLevel\\)2>, "
  "required for the satisfaction of .CtxHoldsBelow<CtxT, Level>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(foundation::GateLevel\\)2>, .*; Level = \\(foundation::GateLevel\\)1\\]")
foundation_neg_compile_test(neg_held_context_level_of_no_layer
  "no matching function for call to .mint_held_context<probe_layer::GateLevel::first>\\(const .anonymous.::BlockCtx&\\)."
  "required for the satisfaction of .IsGateLevel<decltype \\(Level\\)>. \\[with Level = probe_layer::GateLevel::first\\]")

# A held context of one thread keeps its brand: no route gives the bare source.
foundation_neg_compile_test(neg_held_thread_ctx_loses_its_brand
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, [^>]*> >::Ctx\\(const foundation::effects::ctx_cap::Held<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, \\{anonymous\\}::DriverThread>, \\(foundation::GateLevel\\)1>&\\)."
  "neg_held_thread_ctx_loses_its_brand.cpp:26:[0-9]+: error")
# The erase of a brand takes only a context of a thread source, so a held
# context keeps its gate level.
foundation_neg_compile_test(neg_held_thread_ctx_erases_nothing
  "no matching function for call to .erase_thread\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, \\{anonymous\\}::DriverThread>"
  "neg_held_thread_ctx_erases_nothing.cpp:26:[0-9]+: error")

# The init door mints the brand of the main thread only with the key of the
# main thread, and only the grant of fixy/os/Process.h builds that key.
foundation_neg_compile_test(neg_main_thread_init_without_key
  "no matching function for call to .foundation::effects::host::InitOwner::mint_init_context<foundation::effects::main_thread>\\(\\)."
  "required for the satisfaction of .OtherThanMainThread<Brand>. \\[with Brand = foundation::effects::main_thread\\]")
foundation_neg_compile_test(neg_main_thread_key_built_outside_its_grant
  "constexpr foundation::effects::MainThreadKey::MainThreadKey\\(\\). is private within this context"
  "neg_main_thread_key_built_outside_its_grant.cpp:12:[0-9]+: error")

# A context lends its source only when its row covers the source, and it
# narrows its row but never widens it.  The second regex of each names the
# row check and the two rows it compared.
foundation_neg_compile_test(neg_ctx_cap_from_a_narrower_row
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >::cap\\(\\) const."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div>; R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_ctx_cap_from_init_without_block
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >::cap\\(\\) const."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div>; R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_ctx_in_row_widens_the_drain_row
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >::in_row<foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\(\\) const."
  "required for the satisfaction of .Subrow<NewRow, Row>. \\[with NewRow = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>; Row = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>\\]")
foundation_neg_compile_test(neg_ctx_in_row_widens_the_init_row
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >::in_row<foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block> >\\(\\) const."
  "required for the satisfaction of .Subrow<NewRow, Row>. \\[with NewRow = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>; Row = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>\\]")

# Each source of a context states no_static_storage{}, so no object of static
# storage holds a context: not a const one at namespace scope, and not a static
# local of a class with a member that is a context.
foundation_neg_compile_test(neg_ctx_in_static_storage
  "an object with static storage duration holds a value of a class that states .thread_bound. or .no_static_storage., so each thread reaches it: .anonymous namespace.::of_background"
  "neg_ctx_in_static_storage\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_ctx_in_a_static_local
  "an object with static storage duration holds a value of a class that states .thread_bound. or .no_static_storage., so each thread reaches it: .anonymous namespace.::count_rounds\\(\\)::driver"
  "neg_ctx_in_a_static_local\\.cpp:[0-9]+:[0-9]+: error:")

# The passkey constructor is the only one Permission declares, so a
# translation unit that cannot make a key cannot make a token.  The
# second regex proves the rejection is on Permission's own constructor
# and not on the fixture's tag type.  The token has static storage duration,
# so the kind static-linear of the rule must-consume refuses it too (the
# third regex).
foundation_neg_compile_test(neg_permission_forged_without_key
  "no matching function for call to"
  "Permission<.*ForgedTag>::Permission"
  "neg_permission_forged_without_key\\.cpp:16:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume: .anonymous namespace.::forged")

# The fork keeps the child tokens and lends each body a view, so the
# parent it combines after the join exists beside no live child.  A body
# that asks for its token is refused at the door, a body that keeps its
# view past its frame is refused at the copy, and a body that asks for the
# view of another region of the tag is refused at the door.
foundation_neg_compile_test(neg_permission_fork_body_gives_a_borrow
  "no matching function for call to .mint_permission_fork_inline<"
  "the expression .\\(LentValue<decltype\\(\\(declval<typename std::decay<[A-Za-z_][A-Za-z0-9_]*>::type&>\\)\\(\\)\\(\\(declval<const foundation::permissions::WriteView<")
# A body of the inline fork that keeps a Ref of its view in a capture, and a
# body that holds a linear value by value: the twins of the fork refuse them
# with their reasons.
foundation_neg_compile_test(neg_permission_fork_body_stores_a_ref_of_its_view
  "use of deleted function .void foundation::permissions::mint_permission_fork_inline\\("
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_permission_fork_body_holds_a_linear_value
  "use of deleted function .void foundation::permissions::mint_permission_fork_inline\\("
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_permission_fork_body_takes_the_token
  "constraints not satisfied"
  "each_body_takes_its_child\\(.*\\^\\^ std::tuple<Callables \\.\\.\\.>\\) \\[with .*evaluated to .false.")
foundation_neg_compile_test(neg_permission_fork_body_keeps_its_view
  "use of deleted function"
  "a WriteView lives in the frame of its body. A copy could outlive the join")
foundation_neg_compile_test(neg_permission_fork_body_of_another_region
  "constraints not satisfied"
  "each_body_takes_its_child\\(.*\\^\\^ std::tuple<Callables \\.\\.\\.>\\) \\[with .*evaluated to .false.")

# Route one: a context is not evidence of a capability, so naming a
# specialization and building it from nothing is refused.  The
# second regex proves the refusal is on Ctx's own constructor and not
# on the fixture's row type.
foundation_neg_compile_test(neg_ctx_forged_specialization
  "no matching function for call to"
  "Ctx<foundation::effects::Init, .*>::Ctx.<brace-enclosed initializer list>.")

# Route two: promotion takes the capability, not its name.
# Closing one route and not the other leaves the gate open, so these two
# fixtures are a pair.
foundation_neg_compile_test(neg_ctx_with_cap_needs_the_capability
  "no matching function for call to"
  "with_cap<")

# Route three: an explicit specialization replaces the whole class, so a
# name match would admit a forged scope.  IsCtx reads the structure of
# the class by reflection.  The first specialization holds no source, and
# the second holds a source that does not permit its row.  The second
# regex of each names the specialization that the concept refused.
foundation_neg_compile_test(neg_ctx_specialization_without_source
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Bg, foundation::effects::Effect::IO> >\\]"
  "the expression .is_ctx\\(.* \\[with T = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Bg, foundation::effects::Effect::IO> >\\]. evaluated to .false.")
foundation_neg_compile_test(neg_ctx_specialization_outside_permitted_row
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::Init> >\\]"
  "the expression .is_ctx\\(.* \\[with T = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::Init> >\\]. evaluated to .false.")
# IsCtx reads a function that is not a template, so an explicit
# specialization of that function that makes each type a context matches
# no template.
foundation_neg_compile_test(neg_ctx_specialized_trait
  "template-id .is_ctx<>. for .consteval bool foundation::effects::is_ctx\\(std::meta::info\\). does not match any template declaration"
  "neg_ctx_specialized_trait\\.cpp:12:[0-9]+: error:")

# Each answer about a row, an atom or a context is a function at namespace
# scope that is not a template.  Each fixture below writes an explicit
# specialization of one of them that says yes for every argument, and no
# template matches it.
foundation_neg_compile_test(neg_effects_row_contains_specialized
  "template-id .row_contains<>. for .consteval bool foundation::effects::row_contains\\(std::meta::info, Effect\\). does not match any template declaration"
  "neg_effects_row_contains_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_subrow_specialized
  "template-id .is_subrow<>. for .consteval bool foundation::effects::is_subrow\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_effects_is_subrow_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_effect_row_specialized
  "template-id .is_effect_row<>. for .consteval bool foundation::effects::is_effect_row\\(std::meta::info\\). does not match any template declaration"
  "neg_effects_is_effect_row_specialized\\.cpp:11:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_size_specialized
  "template-id .row_size<>. for .consteval std::size_t foundation::effects::row_size\\(std::meta::info\\). does not match any template declaration"
  "neg_effects_row_size_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_concurrent_row_specialized
  "template-id .is_concurrent_row<>. for .consteval bool foundation::effects::is_concurrent_row\\(std::meta::info\\). does not match any template declaration"
  "neg_effects_is_concurrent_row_specialized\\.cpp:11:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_effect_atom_specialized
  "template-id .is_effect_atom<>. for .consteval bool foundation::effects::is_effect_atom\\(Effect\\). does not match any template declaration"
  "neg_effects_is_effect_atom_specialized\\.cpp:10:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_rostered_context_specialized
  "template-id .is_rostered_context<>. for .consteval bool foundation::effects::is_rostered_context\\(std::meta::info\\). does not match any template declaration"
  "neg_effects_is_rostered_context_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_resource_kind_atom_specialized
  "template-id .is_resource_kind_atom<>. for .consteval bool foundation::effects::is_resource_kind_atom\\(ResourceKind\\). does not match any template declaration"
  "neg_effects_is_resource_kind_atom_specialized\\.cpp:11:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_is_branded_foreground_specialized
  "template-id .is_branded_foreground<>. for .consteval bool foundation::effects::is_branded_foreground\\(std::meta::info\\). does not match any template declaration"
  "neg_effects_is_branded_foreground_specialized\\.cpp:12:[0-9]+: error:")

# The algebra of rows is four functions that are not templates, and four
# alias templates that splice them.  Each fixture below forges one of the
# templates that the algebra had, in an opt-out region of the class PROBE.
# The forge changed an answer of a row, and no such template exists now.
foundation_neg_compile_test(neg_effects_row_forged_canonical_row
  ".canonical_row. is not a class template"
  "neg_effects_row_forged_canonical_row\\.cpp:17:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_canonical_effect_pack
  "expected initializer before .<. token"
  "neg_effects_row_forged_canonical_effect_pack\\.cpp:18:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_insert_unique
  ".row_insert_unique. is not a class template"
  "neg_effects_row_forged_insert_unique\\.cpp:18:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_union_recursive
  ".row_union_recursive. is not a class template"
  "neg_effects_row_forged_union_recursive\\.cpp:17:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_concat
  ".row_concat. is not a class template"
  "neg_effects_row_forged_concat\\.cpp:18:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_difference
  ".row_difference_impl. is not a class template"
  "neg_effects_row_forged_difference\\.cpp:16:[0-9]+: error:")
foundation_neg_compile_test(neg_effects_row_forged_intersection
  ".row_intersection_impl. is not a class template"
  "neg_effects_row_forged_intersection\\.cpp:16:[0-9]+: error:")

# A foreground context states that its holder runs on the thread that won
# the producer claim, so each route that builds one without the claim's
# key is refused: braces, the key itself, a byte, and a lifetime started
# over a buffer.  The key refuses the last two routes on its way into the
# mint.  The witness roster refuses a source and a key built with braces.
foundation_neg_compile_test(neg_foreground_ctx_default_built
  "no matching function for call to"
  "ctx_cap::Fg, foundation::effects::Row<> >::Ctx.<brace-enclosed initializer list>.")
foundation_neg_compile_test(neg_foreground_key_built
  "is private within this context"
  "foundation::effects::detail::ctx_mint::fg_key::fg_key..")
foundation_neg_compile_test(neg_foreground_ctx_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >")
foundation_neg_compile_test(neg_foreground_ctx_start_as_array
  "no matching function for call to .start_as_array<foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
foundation_neg_compile_test(neg_foreground_key_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::detail::ctx_mint::fg_key"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::detail::ctx_mint::fg_key")
foundation_neg_compile_test(neg_foreground_key_start_as_array
  "no matching function for call to .start_as_array<foundation::effects::detail::ctx_mint::fg_key"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::effects::detail::ctx_mint::fg_key.")

# The one door of the contexts, mint_context, has one constraint, and
# these two fixtures stand on its two atoms.  The key is a reference the
# fixture never builds, so the refusal is the constraint's and not the
# passkey's.  The wrong key: a background key cannot mint an init
# context, because the binding is the context's own key_type.  The
# lookalike: deriving from the family base with a real key is not
# membership, because IsContext reads the roster and nothing else.
foundation_neg_compile_test(neg_mint_context_wrong_key
  "no matching function for call to .mint_context<foundation::effects::Init>\\(foundation::effects::detail::ctx_mint::bg_key\\)."
  "required for the satisfaction of .CanMintContext<CtxT, Key>. \\[with CtxT = foundation::effects::Init; Key = foundation::effects::detail::ctx_mint::bg_key\\]")
foundation_neg_compile_test(neg_mint_context_lookalike_context
  "no matching function for call to .mint_context<\\{anonymous\\}::Lookalike>\\(foundation::effects::detail::ctx_mint::bg_key\\)."
  "required for the satisfaction of .IsContext<CtxT>. \\[with CtxT = <unnamed>::Lookalike\\]")

# A thread atom has no value-level tag, so the one extract_bare template
# leaves the overload set by substitution failure on HasBareTag.  The
# first regex proves the call found no candidate, and the second proves
# the reason was the constraint rather than a hard error in the body.
foundation_neg_compile_test(neg_extract_bare_thread_atom
  "no matching function for call to .extract_bare"
  "satisfaction of .HasBareTag<E>.")

# The witnessed lift reads the context's row, not the caller's word, and
# a capability source is not a context.
foundation_neg_compile_test(neg_lift_in_ctx_without_the_effect
  "constraints not satisfied"
  "row_contains\\(.*\\(\\^\\^ typename CtxT::row_type, Cap\\) \\[with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >; Cap = foundation::effects::Effect::IO\\]")
foundation_neg_compile_test(neg_mint_computation_in_ctx_source_is_not_a_context
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<>, int>::mint_computation_in_ctx<foundation::effects::Effect::Bg>\\(const foundation::effects::Bg&, int\\)."
  "required for the satisfaction of .IsCtx<CtxT>. \\[with CtxT = foundation::effects::Bg\\]")

# extract must not hand out an authority the carrier's row never names.
# Two fixtures, because the relation enumerates the authority kinds and
# each kind reaches it through its own specialization: a repair that
# covered capabilities alone would satisfy the first and leave the
# second open.  The second regex in each names the payload type the
# relation refused, so a fixture that rejected on the wrong type would
# be red.  The admitting direction is pinned in Computation.h, so a
# blanket refusal cannot satisfy these.
foundation_neg_compile_test(neg_computation_extract_capability_payload
  "constraints not satisfied"
  "extract_admits_payload_v<T> .with T = foundation::effects::Capability")

foundation_neg_compile_test(neg_computation_extract_permission_payload
  "constraints not satisfied"
  "extract_admits_payload_v<T> .with T = foundation::permissions::Permission")

# The gate reads the annotation authority on a complete class.  A unit
# that only declares Permission cannot answer, so the gate stops the build.
foundation_neg_compile_test(neg_computation_extract_declared_specialization
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "the payload names a specialization with no definition"
  "Phantom<foundation::permissions::Permission<")

# Two more, for a carrier that no list names.  The first holds a
# capability in a member of a plain class, which the walk over
# components reads.  The second is a lambda with a capture, which the
# walk cannot read and so refuses.
foundation_neg_compile_test(neg_computation_extract_capability_in_member
  "constraints not satisfied"
  "extract_admits_payload_v<T> .with T = <unnamed>::HoldsCapability")

foundation_neg_compile_test(neg_computation_extract_capturing_lambda
  "constraints not satisfied"
  "Computation<foundation::effects::Row<>, main\\(\\)::<lambda\\(\\)> >::extract\\(\\)")

# The substrate is a private base, so its unchecked consume and peek_mut
# are not members of a Computation.  The second regex of each names the
# base that the access check refused.
foundation_neg_compile_test(neg_computation_consume_is_not_a_member
  "constexpr T foundation::algebra::Graded<M, L, T, Door>::consume\\(\\) && \\[with foundation::algebra::ModalityKind M = foundation::algebra::ModalityKind::Relative; L = foundation::effects::EffectRowLattice::At<>; T = foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test>; Door = foundation::algebra::any_authority\\]. is inaccessible within this context"
  "is not an accessible base of .std::remove_reference<foundation::effects::Computation<foundation::effects::Row<>, foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test> >&>::type.")
foundation_neg_compile_test(neg_computation_peek_mut_is_not_a_member
  "constexpr T& foundation::algebra::Graded<M, L, T, Door>::peek_mut\\(const foundation::algebra::grade_key<Authority>&\\) & requires .* \\[with Authority = \\{anonymous\\}::outside_authority; foundation::algebra::ModalityKind M = foundation::algebra::ModalityKind::Relative; L = foundation::effects::EffectRowLattice::At<foundation::effects::Effect::Bg>; T = int; Door = foundation::algebra::any_authority\\]. is inaccessible within this context"
  ".foundation::algebra::Graded<foundation::algebra::ModalityKind::Relative, foundation::effects::EffectRowLattice::At<foundation::effects::Effect::Bg>, int, foundation::algebra::any_authority>. is not an accessible base of .foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int>.")

# An engaged row is built only by the witnessed mint: the constructor from
# a value is private, and the default constructor admits the empty row
# alone.
foundation_neg_compile_test(neg_computation_engaged_row_from_a_value
  "constexpr foundation::effects::Computation<R, T>::Computation\\(T\\) \\[with R = foundation::effects::Row<foundation::effects::Effect::IO>; T = int\\]. is private within this context"
  "foundation/effects/Computation\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_computation_engaged_row_default_built
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>::Computation\\(\\)."
  "the expression .row_size\\(.*\\(\\^\\^ R\\) == 0 \\[with R = foundation::effects::Row<foundation::effects::Effect::IO>\\]. evaluated to .false.")

# Each route that hands the payload out carries the payload constraint of
# extract: the substrate view in both forms, map and then.  The second
# regex of each names the payload that the constraint refused.
foundation_neg_compile_test(neg_computation_graded_move_of_a_capability
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<>, foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test> >::graded\\(\\)."
  "the expression .extract_admits_payload_v<T> \\[with T = foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test>\\]. evaluated to .false.")
# An engaged row has no substrate view, and its payload leaves only through
# run, into a context whose row covers it.
foundation_neg_compile_test(neg_computation_graded_peek_of_engaged_row
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int>::graded\\(\\) const."
  "== 0 .with R = foundation::effects::Row<foundation::effects::Effect::Bg>.. evaluated to .false.")
foundation_neg_compile_test(neg_computation_graded_consume_of_engaged_row
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int>::graded\\(\\)."
  "== 0 .with R = foundation::effects::Row<foundation::effects::Effect::Bg>.. evaluated to .false.")
foundation_neg_compile_test(neg_computation_run_outside_its_row
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int>::run\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >&\\) const."
  "required for the satisfaction of .CtxAdmits<CtxT, R>. .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. R = foundation::effects::Row<foundation::effects::Effect::Bg>.")
foundation_neg_compile_test(neg_computation_graded_view_of_a_context
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<>, foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> > >::graded\\(\\) const."
  "the expression .extract_admits_payload_v<T> \\[with T = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]. evaluated to .false.")
foundation_neg_compile_test(neg_computation_map_hands_out_a_capability
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<>, foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test> >::map\\(main\\(\\)::<lambda\\(IoCap\\)>\\)."
  "the expression .extract_admits_payload_v<T> \\[with T = foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_computation_then_hands_out_a_capability
  "no matching function for call to .foundation::effects::Computation<foundation::effects::Row<>, foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test> >::then\\(main\\(\\)::<lambda\\(IoCap\\)>\\)."
  "the expression .extract_admits_payload_v<T> \\[with T = foundation::effects::Capability<foundation::effects::Effect::IO, foundation::effects::Test>\\]. evaluated to .false.")

foundation_test(test_decide)
foundation_test(test_decide_fuzz)
crucible_property_test(test_decide_fuzz)
foundation_test(test_pre_post)

# The contract handler of src/foundation/ContractHandler.cpp, in child
# processes.  A report names the condition and its position, and the
# condition of a message form holds its message.  A second violation that
# interrupts a blocked report on the same thread aborts at once.  The first
# two cases start their child through the child door of fixy/os/Process.h.
# For the blocked report, the parent sleeps between two waits for the child
# through the bounded sleeper of fixy/os/Time.h.  So the test links fixy.
foundation_test(test_contract_handler)
target_link_libraries(test_contract_handler PRIVATE fixy)
# qemu user mode writes its own line of an uncaught signal into the full pipe
# of a blocked report, so it blocks.  The test skips the three cases of a
# blocked report only under the emulator.
crucible_test_reads_emulator(test_contract_handler)

# CRUCIBLE_PRE under the ignore semantic must compile to the same machine
# code as a bare [[assume]].  This target is built with -O3 and
# CRUCIBLE_CONTRACT_IGNORE_OPTIONS instead of the preset's debug flags,
# and the sanitizer flags are left off because they change code
# generation.  Each function goes in its own section so the __start_ and
# __stop_ symbols bound one probe each.  See test_pre_post_cost.cpp.
add_executable(test_pre_post_cost test_pre_post_cost.cpp)
target_link_libraries(test_pre_post_cost PRIVATE foundation)
target_compile_options(test_pre_post_cost PRIVATE -O3 -ffunction-sections)
crucible_contract_ignore_target(test_pre_post_cost)
add_test(NAME test_pre_post_cost COMMAND test_pre_post_cost)
set_tests_properties(test_pre_post_cost PROPERTIES LABELS "foundation")

# CRUCIBLE_PRE on a struct by const reference, violated in a constant
# expression: the shape a native pre() clause skips.  The location regex
# proves the trap fired inside Pre.h, and the note regex that it was
# reached through the macro.
# The message of the message form is a string literal.
foundation_neg_compile_test(neg_pre_msg_message_not_a_literal
  "neg_pre_msg_message_not_a_literal\\.cpp:13:[0-9]+: error: expected .\\). before .reason_code."
  "in expansion of macro .CRUCIBLE_PRE_MSG.")
foundation_neg_compile_test(neg_pre_violated_at_consteval
  "non-constant condition for static assertion"
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression"
  "in expansion of macro .CRUCIBLE_PRE.")

# CRUCIBLE_POST on a field of a returned struct, violated in a constant
# expression.  The two note regexes prove the trap was reached through
# CRUCIBLE_POST in Post.h and not through a CRUCIBLE_PRE of the fixture.
foundation_neg_compile_test(neg_post_violated_at_consteval
  "non-constant condition for static assertion"
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression"
  "foundation/contracts/Post\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "in expansion of macro .CRUCIBLE_POST.")

# The contract rule of utils/tools/quarantine/contract.cpp rejects each
# P2900 contract specifier, and each build loads a plugin that applies it.
# The fixture driver keeps the plugin in each compile of a fixture, and the
# error of this rule is no finding, so the regexes read it.
# One fixture for each form: a precondition on a function, a postcondition on
# a function, and a precondition on a member of a class template.  The first
# regex gives the place and the specifier, the second the macro that replaces
# it, and the last the reason.
foundation_neg_compile_test(neg_contract_specifier_pre
  "neg_contract_specifier_pre\\.cpp:13:[0-9]+: error: the .pre. contract specifier is not permitted in this tree"
  "write .CRUCIBLE_PRE\\(condition\\). of .foundation/contracts/Pre\\.h. as the first statement"
  "does not keep the contract specifier of a template in a header unit or in a precompiled header")
foundation_neg_compile_test(neg_contract_specifier_post
  "neg_contract_specifier_post\\.cpp:12:[0-9]+: error: the .post. contract specifier is not permitted in this tree"
  "write .CRUCIBLE_POST\\(result, condition\\). of .foundation/contracts/Post\\.h. before each return statement"
  "does not keep the contract specifier of a template in a header unit or in a precompiled header")
foundation_neg_compile_test(neg_contract_specifier_template_member
  "neg_contract_specifier_template_member\\.cpp:12:[0-9]+: error: the .pre. contract specifier is not permitted"
  "write .CRUCIBLE_PRE\\(condition\\). of .foundation/contracts/Pre\\.h."
  "does not keep the contract specifier of a template in a header unit or in a precompiled header")

# The rule specialization-home of utils/tools/quarantine/specialization.cpp
# makes each of its findings a compile error in each build.  Its error does
# not start with "quarantine: ", so the regexes read it, as they read the
# error of the contract rule.  One fixture for each kind: a specialization
# outside the home of its template, and a variable template that a file
# declares with extern before its header.  The first regex gives the place
# and the error, and the second the forged template.  The variable template
# of the last fixture is a template of the base, so its declaration is also a
# declaration in a namespace of the base outside the base, which the rule
# base-namespace refuses.  Each of its two regexes then gives one of the two
# errors, with the place and the template.
# Four fixtures hold the home of the two readers of the protocols that a
# class states with its own members: a niche of a base type, which forges a
# null Ref through the niche key, a niche of each pointer type, and the same
# two shapes of atomic_word.  Only Choice.h and Atomic.h specialize them.
foundation_neg_compile_test(neg_specialization_home_explicit
  "neg_specialization_home_explicit\\.cpp:10:[0-9]+: error: this file specializes the template .* outside its home .include/foundation/effects/Resources\\.h."
  "the template .foundation::effects::resource::SmBudget. outside its home")
# The kind, the count and the index type of the owner of a holder of
# foundation/core/Keyed.h are functions that are not templates.  Each fixture
# below forges one of the templates that gave them, in an opt-out region of
# the class PROBE.  The forge changed an answer of a gate, and no such
# template exists now, so the language refuses it.
foundation_neg_compile_test(neg_keyed_forged_owner_kind
  "neg_keyed_forged_owner_kind\\.cpp:16:[0-9]+: error: expected initializer before .<. token"
  "neg_keyed_forged_owner_kind\\.cpp:16:[0-9]+: error:")
foundation_neg_compile_test(neg_keyed_forged_owner_extent
  "neg_keyed_forged_owner_extent\\.cpp:17:[0-9]+: error: expected initializer before .<. token"
  "neg_keyed_forged_owner_extent\\.cpp:17:[0-9]+: error:")
foundation_neg_compile_test(neg_keyed_forged_owner_index
  "neg_keyed_forged_owner_index\\.cpp:14:[0-9]+: error: .keyed_owner_index_. is not a class template"
  "neg_keyed_forged_owner_index\\.cpp:14:[0-9]+: error:")
foundation_neg_compile_test(neg_specialization_home_forward_declaration
  "neg_specialization_home_forward_declaration\\.cpp:12:[0-9]+: error: this file declares the variable template .foundation::algebra::is_graded_v. with .extern. before its definition"
  "neg_specialization_home_forward_declaration\\.cpp:12:[0-9]+: error: this file declares .foundation::algebra::is_graded_v. in a namespace of the base, outside the base")
foundation_neg_compile_test(neg_specialization_home_niche_ref
  "neg_specialization_home_niche_ref\\.cpp:19:[0-9]+: error: this file specializes the template .foundation::core::niche. outside its home .include/foundation/core/Choice\\.h."
  "C\\+\\+ has no orphan rule")
foundation_neg_compile_test(neg_specialization_home_atomic_word_explicit
  "neg_specialization_home_atomic_word_explicit\\.cpp:11:[0-9]+: error: this file specializes the template .foundation::core::atomic_word. outside its home .include/foundation/core/Atomic\\.h."
  "C\\+\\+ has no orphan rule")
foundation_neg_compile_test(neg_specialization_home_atomic_word_partial
  "neg_specialization_home_atomic_word_partial\\.cpp:10:[0-9]+: error: this file specializes the template .foundation::core::atomic_word. outside its home .include/foundation/core/Atomic\\.h."
  "C\\+\\+ has no orphan rule")
# An explicit specialization of a function template outside its home is a
# site of the rule too.  A friend function template of a class of the
# language, a member template of a door and a befriended detail template give
# each specialization the private members of the class.  Each fixture reads
# only the texts of the rule, so a change of the class does not change it.
foundation_neg_compile_test(neg_specialization_home_member_ref_door
  "neg_specialization_home_member_ref_door\\.cpp:17:[0-9]+: error: this file specializes the template .foundation::core::detail::RefDoor::lend. outside its home .include/foundation/core/Ref\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_friend_box
  "neg_specialization_home_friend_box\\.cpp:14:[0-9]+: error: this file specializes the template .foundation::core::mint_box. outside its home .include/foundation/core/Ref\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_friend_address_of
  "neg_specialization_home_friend_address_of\\.cpp:15:[0-9]+: error: this file specializes the template .foundation::core::address_of. outside its home .include/foundation/core/Ref\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_run_read_key_built_outside_the_verbs
  "neg_run_read_key_built_outside_the_verbs\\.cpp:9:[0-9]+: error: .constexpr foundation::core::RunReadKey::RunReadKey\\(\\). is private within this context"
  "include/foundation/core/Array\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_run_read_key_forged_by_derivation
  "neg_run_read_key_forged_by_derivation\\.cpp:7:[0-9]+: error: cannot derive from .final. base .foundation::core::RunReadKey."
  "in derived type .ForgedKey.")
foundation_neg_compile_test(neg_specialization_home_friend_heap_array
  "neg_specialization_home_friend_heap_array\\.cpp:15:[0-9]+: error: this file specializes the template .foundation::core::mint_heap_array. outside its home .include/foundation/core/Array\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_detail_view_of_object
  "neg_specialization_home_detail_view_of_object\\.cpp:11:[0-9]+: error: this file specializes the template .foundation::core::detail::view_of_object_. outside its home .include/foundation/core/Region\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_detail_text_bytes
  "neg_specialization_home_detail_text_bytes\\.cpp:11:[0-9]+: error: this file specializes the template .foundation::core::detail::text_bytes_. outside its home .include/foundation/core/Text\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_detail_alternative_of
  "neg_specialization_home_detail_alternative_of\\.cpp:15:[0-9]+: error: this file specializes the template .foundation::core::detail::alternative_of_. outside its home .include/foundation/core/Choice\\.h."
  "an explicit specialization gives the function a different body")
foundation_neg_compile_test(neg_specialization_home_niche_partial
  "neg_specialization_home_niche_partial\\.cpp:10:[0-9]+: error: this file specializes the template .foundation::core::niche. outside its home .include/foundation/core/Choice\\.h."
  "C\\+\\+ has no orphan rule")

# The rule base-namespace of utils/tools/quarantine/namespace.cpp makes each
# declaration in a namespace of the base outside the base a compile error in
# each build.  Its error does not start with "quarantine: ", so the regexes
# read it.  The fixtures hold a new template of the base, a new overload
# before the header, the body of a member that the base only declares, and a
# using-directive of the global namespace before a header of the base.  The
# first regex gives the place and the error, and the second the action.
foundation_neg_compile_test(neg_base_namespace_planted_template
  "neg_base_namespace_planted_template\\.cpp:10:[0-9]+: error: this file declares .foundation::forged::planted_trait. in a namespace of the base, outside the base"
  "declare the entity in a namespace of this file")
foundation_neg_compile_test(neg_base_namespace_overload_before_header
  "neg_base_namespace_overload_before_header\\.cpp:9:[0-9]+: error: this file declares .foundation::core::unreachable. in a namespace of the base, outside the base"
  "a new overload changes which function a call of the base reaches")
foundation_neg_compile_test(neg_base_namespace_fatal_exit_body
  "neg_base_namespace_fatal_exit_body\\.cpp:12:[0-9]+: error: this file declares .foundation::core::detail::report_fatal_. in a namespace of the base, outside the base"
  "a body of a function that the base only declares replaces the code of the base")
foundation_neg_compile_test(neg_base_namespace_global_directive
  "neg_base_namespace_global_directive\\.cpp:11:[0-9]+: error: this using-directive of the namespace .planted. can change a lookup of the base, outside the base"
  "at the global scope before a file of the base")

# test/CMakeLists.txt registers test_reflect for test/test_reflect.cpp,
# and a CMake target name is global.  This target carries the name of
# its layer.
foundation_test(test_reflect_foundation test_reflect.cpp)

# The value walk of the enumerators calls its callback with a value, so a
# callback of another arity meets no call.  bits_to_string admits a null
# buffer only with a capacity of 0, and its check stops a constant
# evaluation that breaks the rule.  The second regex of that fixture names
# the call and its arguments, and the third names the header that holds the
# check.
foundation_neg_compile_test(neg_reflect_for_each_enumerator_zero_arg_callback
  "foundation/reflect/EnumName\\.h:[0-9]+:[0-9]+: error: no matching function for call to .call_lent\\(main\\(\\)::<lambda\\(\\)>&, const \\{anonymous\\}::Signal&\\)."
  "error: no match for call to .\\(main\\(\\)::<lambda\\(\\)>\\) \\(const \\{anonymous\\}::Signal&\\).")
foundation_neg_compile_test(neg_reflect_bits_to_string_null_buffer_with_capacity
  "call to non-.constexpr. function .void foundation::detail::fail_invariant"
  "foundation::reflect::bits_to_string<\\{anonymous\\}::Signal>\\(.*, 0, 100\\)"
  "foundation/reflect/Enumerate\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_FATAL_INVARIANT.")
# The rule open-field refuses a field, an object and a local that can keep a byte
# with no value (utils/tools/quarantine/initializer.cpp).  The fixture
# neg_vessel_c_object_without_value holds the object of a class of the C header.
foundation_neg_compile_test(neg_open_field_of_a_class_with_no_constructor
  "neg_open_field_of_a_class_with_no_constructor\\.cpp:8:[0-9]+: error: this field has no initializer, and an object of the class can keep it with no value: .*Limit::count"
  "plain class: write a constructor that takes the value.  Class template: write .must_be_given."
  "Do not write .= nullptr. only to end this error.  foundation/core/MustBeGiven\\.h tells what each form")
foundation_neg_compile_test(neg_open_field_after_a_constructor
  "neg_open_field_after_a_constructor\\.cpp:8:[0-9]+: error: this constructor gives no value to: .*Limit::count_"
  "name each field and each base in the member initializers, before the body")
foundation_neg_compile_test(neg_open_object_in_an_instance
  "neg_open_object_in_an_instance\\.cpp:18:[0-9]+: error: this object has no initializer, and its class leaves a field with no value: records of RecordOfC"
  "so that each byte has a value before the first read")
foundation_neg_compile_test(neg_open_local_on_one_path
  "neg_open_local_on_one_path\\.cpp:7:[0-9]+: error: this local has no initializer, so a read can find no value: limit of int"
  "declare the local where its value is known")
foundation_neg_compile_test(neg_open_local_array
  "neg_open_local_array\\.cpp:7:[0-9]+: error: this local has no initializer, so a read can find no value: cells of"
  "declare the local where its value is known")
# must_be_given is the initializer of a field that each builder gives.  A builder
# that leaves the field out, an object with no initializer, and a use in a class
# that is no template do not compile.
foundation_neg_compile_test(neg_core_must_be_given_left_out
  "neg_core_must_be_given_left_out\\.cpp:12:[0-9]+: error: use of deleted function .consteval Field foundation::core::must_be_given\\(\\)"
  "a caller gives this field")
foundation_neg_compile_test(neg_core_must_be_given_no_initializer
  "neg_core_must_be_given_no_initializer\\.cpp:10:[0-9]+: error: use of deleted function .consteval Field foundation::core::must_be_given\\(\\)"
  "a caller gives this field")
foundation_neg_compile_test(neg_core_must_be_given_in_a_plain_class
  "neg_core_must_be_given_in_a_plain_class\\.cpp:10:[0-9]+: error: use of deleted function .consteval Field foundation::core::must_be_given\\(\\)"
  "In a class that is no template, write a constructor that takes the value")
# A row of a pin table gives each of its fields, which are const.
foundation_neg_compile_test(neg_reflect_enum_value_pin_leaves_out_value
  "missing initializer for member .foundation::reflect::enum_value_pin<neg_reflect_enum_value_pin_leaves_out_value_types::Phase>::value."
  "Werror=.*missing-field-initializers")

# The namespace-member relation of foundation/diag/FailClosed.h.
foundation_test(test_fail_closed)

# The only Raw -> Checked edge is declared outside the relation's
# namespace, so the pair is not admitted.  The satisfaction note names
# the concept and the namespace the check was given.
foundation_neg_compile_test(neg_fail_closed_edge_outside_the_namespace
  "constraints not satisfied"
  "satisfaction of .Admitted<\\^\\^.*ingest, From, To>. \\[with From = .*Raw; To = .*Checked\\]")

# A struct named edge declared inside the relation's namespace is not
# foundation::fail_closed::edge, so a variable of that type is skipped.
# The evaluation note shows admits answering false for the pair.
foundation_neg_compile_test(neg_fail_closed_foreign_edge_type
  "constraints not satisfied"
  "the expression .admits\\(.*\\[with Ns = \\^\\^ namespace .*ingest.*From = .*Raw; To = .*Checked\\]. evaluated to .false.")

# admits is a function at namespace scope that is not a template, so an
# explicit specialization that admits a pair of the caller matches no
# template.
foundation_neg_compile_test(neg_fail_closed_admits_specialized
  "template-id .admits<>. for .consteval bool foundation::fail_closed::admits\\(std::meta::info, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_fail_closed_admits_specialized\\.cpp:12:[0-9]+: error:")

# A derived permission tag has the row of its parent.  An edge in
# permission_rows, or a permission_row member, that gives a shard a row of
# its own is refused, so a shard of an IO region cannot claim the empty row.
# The seal of permission_rows refuses the planted edge.
foundation_neg_compile_test(neg_permission_row_edge_for_a_derived_tag
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::edges_of\\(\\^\\^foundation::permissions::permission_rows\\)."
  "using foundation::permissions::permission_row_t = .* \\[with Tag = user_code::shard\\]")
foundation_neg_compile_test(neg_permission_row_member_for_a_derived_tag
  "constexpr message: permission_row: a derived tag declares a row of its own"
  "using foundation::permissions::permission_row_t = .* \\[with Tag = user_code::shard\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# A sealed relation counts its members at every read.  An edge added from
# another file, and a second seal that tries to widen the count, each stop
# the build with the name of the fault.
foundation_neg_compile_test(neg_fail_closed_edge_after_the_seal
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\).")
foundation_neg_compile_test(neg_fail_closed_relation_sealed_twice
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_relation_holds_two_seals\\(\\).")

# Each query of a relation asks for the reflection of a namespace.  A
# class that holds a static member of type edge is not one, and each
# query refuses it on its own.
foundation_neg_compile_test(neg_fail_closed_admits_of_a_class
  "call to non-.constexpr. function .void foundation::fail_closed::detail::admits_reads_the_reflection_of_a_namespace\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::admits\\(\\^\\^\\{anonymous\\}::NotARelation, \\^\\^\\{anonymous\\}::Raw, \\^\\^\\{anonymous\\}::Checked\\).")
foundation_neg_compile_test(neg_fail_closed_edge_count_of_a_class
  "static assertion failed: fail_closed::edge_count<Ns>: Ns must be the reflection of a namespace"
  "is_namespace\\(\\^\\^\\{anonymous\\}::NotARelation\\). evaluates to false")
foundation_neg_compile_test(neg_fail_closed_is_antisymmetric_of_a_class
  "static assertion failed: fail_closed::is_antisymmetric<Ns>: Ns must be the reflection of a namespace"
  "is_namespace\\(\\^\\^\\{anonymous\\}::NotARelation\\). evaluates to false")
foundation_neg_compile_test(neg_fail_closed_is_intra_namespace_of_a_class
  "static assertion failed: fail_closed::is_intra_namespace<Ns>: Ns must be the reflection of a namespace"
  "is_namespace\\(\\^\\^\\{anonymous\\}::NotARelation\\). evaluates to false")
foundation_neg_compile_test(neg_fail_closed_has_edge_from_of_a_class
  "constexpr message: fail_closed::has_edge_from: the first argument must be the reflection of a namespace"
  "neg_fail_closed_has_edge_from_of_a_class\\.cpp:24:[0-9]+: +in .constexpr. expansion of"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_fail_closed_has_edge_to_of_a_class
  "constexpr message: fail_closed::has_edge_to: the first argument must be the reflection of a namespace"
  "neg_fail_closed_has_edge_to_of_a_class\\.cpp:24:[0-9]+: +in .constexpr. expansion of"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_fail_closed_edge_count_from_of_a_class
  "constexpr message: fail_closed::edge_count_from: the first argument must be the reflection of a namespace"
  "neg_fail_closed_edge_count_from_of_a_class\\.cpp:24:[0-9]+: +in .constexpr. expansion of"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_fail_closed_every_class_in_has_edge_of_a_class
  "static assertion failed: fail_closed::every_class_in_has_edge<Ns, TagNs, End, Excluded\\.\\.\\.>: Ns and TagNs must be reflections of namespaces"
  "is_namespace\\(\\^\\^\\{anonymous\\}::NotARelation\\)")
foundation_neg_compile_test(neg_fail_closed_every_edge_is_admitted_of_a_class
  "static assertion failed: fail_closed::every_edge_is_admitted<Ns>: Ns must be the reflection of a namespace"
  "is_namespace\\(\\^\\^\\{anonymous\\}::NotARelation\\). evaluates to false")

# Each query reads the seal before it answers, so a member added after
# the header stops the build at every query, not only at admits.
foundation_neg_compile_test(neg_fail_closed_edge_count_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::edge_count<\\^\\^\\{anonymous\\}::ingest>\\(\\).")
foundation_neg_compile_test(neg_fail_closed_is_antisymmetric_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::is_antisymmetric<\\^\\^\\{anonymous\\}::ingest>\\(\\).")
foundation_neg_compile_test(neg_fail_closed_is_intra_namespace_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::is_intra_namespace<\\^\\^\\{anonymous\\}::ingest>\\(\\).")
foundation_neg_compile_test(neg_fail_closed_has_edge_from_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::has_edge_from\\(\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::Raw\\).")
foundation_neg_compile_test(neg_fail_closed_has_edge_to_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::has_edge_to\\(\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::Checked\\).")
foundation_neg_compile_test(neg_fail_closed_edge_count_from_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::edge_count_from\\(\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::Raw\\).")
foundation_neg_compile_test(neg_fail_closed_every_class_in_has_edge_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::every_class_in_has_edge<\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::vacant")
foundation_neg_compile_test(neg_fail_closed_every_edge_is_admitted_after_the_seal
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::every_edge_is_admitted<\\^\\^\\{anonymous\\}::ingest>\\(\\).")

# A query reads one walk for each count of the members of a relation, so
# a member added after a read changes the count, and the next read walks
# again and finds the member outside the seal.
foundation_neg_compile_test(neg_fail_closed_edge_after_a_read
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::admits\\(\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::Checked, \\^\\^\\{anonymous\\}::Stored\\).")

# The walk of a relation is the value of a variable template, which a
# translation unit can specialize.  A specialization cannot build or copy
# the cells or the view of a walk, and a view of the cells of another walk
# names another namespace, which the read refuses.
foundation_neg_compile_test(neg_fail_closed_state_forged_by_copy
  "relation_state::relation_state\\(const foundation::fail_closed::detail::relation_state&\\). is private within this context"
  "neg_fail_closed_state_forged_by_copy\\.cpp:36:[0-9]+: error:")
foundation_neg_compile_test(neg_fail_closed_state_views_other_cells
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_relation_state_stands_for_another_reading\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::admits\\(\\^\\^\\{anonymous\\}::ingest, \\^\\^\\{anonymous\\}::Checked, \\^\\^\\{anonymous\\}::Raw\\).")
foundation_neg_compile_test(neg_fail_closed_cells_forged_by_copy
  "relation_cells<Capacity>::relation_cells\\(const foundation::fail_closed::detail::relation_cells<Capacity>&\\) \\[with long unsigned int Capacity = 1\\]. is private within this context"
  "neg_fail_closed_cells_forged_by_copy\\.cpp:37:[0-9]+: error:")

# unique_target reads a relation as a function of its From, so it
# refuses a From with no edge and a From with two.
foundation_neg_compile_test(neg_fail_closed_unique_target_without_an_edge
  "constexpr message: fail_closed::unique_target: the relation declares no edge from the type"
  "using foundation::fail_closed::unique_target_t = .* \\[with std::meta::info Ns = \\^\\^\\{anonymous\\}::ingest. T = \\{anonymous\\}::Stored\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_fail_closed_unique_target_of_two_edges
  "constexpr message: fail_closed::unique_target: the relation declares more than one edge from the type"
  "using foundation::fail_closed::unique_target_t = .* \\[with std::meta::info Ns = \\^\\^\\{anonymous\\}::ingest. T = \\{anonymous\\}::Raw\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# Each answer of the permission layer that a mint reads is a function at
# namespace scope that is not a template, or an alias over one call, so no
# specialization matches it.
foundation_neg_compile_test(neg_permission_tags_are_distinct_specialized
  "template-id .tags_are_distinct<>. for .consteval bool foundation::permissions::tags_are_distinct\\(std::initializer_list<std::meta::info>\\). does not match any template declaration"
  "neg_permission_tags_are_distinct_specialized\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_has_row_specialized
  "template-id .has_permission_row<>. for .consteval bool foundation::permissions::has_permission_row\\(std::meta::info\\). does not match any template declaration"
  "neg_permission_has_row_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_row_empty_specialized
  "template-id .permission_row_empty<>. for .consteval bool foundation::permissions::permission_row_empty\\(std::meta::info\\). does not match any template declaration"
  "neg_permission_row_empty_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_mint_args_shaped_specialized
  "template-id .permission_mint_args_shaped<>. for .consteval bool foundation::permissions::detail::permission_mint_args_shaped\\(std::size_t, std::size_t, std::initializer_list<std::meta::info>\\). does not match any template declaration"
  "neg_permission_mint_args_shaped_specialized\\.cpp:14:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_brands_agree_specialized
  "template-id .perm_brands_agree<>. for .consteval bool foundation::permissions::detail::perm_brands_agree\\(std::initializer_list<std::meta::info>\\). does not match any template declaration"
  "neg_permission_brands_agree_specialized\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_ctx_admits_each_tag_of_specialized
  "template-id .ctx_admits_each_tag_of<>. for .consteval bool foundation::permissions::detail::ctx_admits_each_tag_of\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_permission_ctx_admits_each_tag_of_specialized\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_combine_n_facts_specialized
  "template-id .combine_n_facts<>. for .consteval foundation::permissions::detail::combine_n_manifest foundation::permissions::detail::combine_n_facts\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_permission_combine_n_facts_specialized\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_shared_read_shaped_specialized
  "template-id .with_shared_read_shaped<>. for .consteval bool foundation::permissions::detail::with_shared_read_shaped\\(std::initializer_list<std::meta::info>\\). does not match any template declaration"
  "neg_shared_read_shaped_specialized\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_fork_each_body_specialized
  "template-id .each_body_takes_its_child<>. for .consteval bool foundation::permissions::detail::each_body_takes_its_child\\(std::meta::info, std::meta::info, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_permission_fork_each_body_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_perm_set_contains_specialized
  "template-id .perm_set_contains<>. for .consteval bool foundation::permissions::perm_set_contains\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_perm_set_contains_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_perm_set_subset_specialized
  "template-id .perm_set_subset<>. for .consteval bool foundation::permissions::perm_set_subset\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_perm_set_subset_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_perm_set_equal_specialized
  "template-id .perm_set_equal<>. for .consteval bool foundation::permissions::perm_set_equal\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_perm_set_equal_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_perm_set_union_alias_specialized
  "specialization of alias template .template<class PS1, class PS2> using foundation::permissions::perm_set_union_t = "
  "neg_perm_set_union_alias_specialized\\.cpp:15:[0-9]+: error:")
foundation_neg_compile_test(neg_fail_closed_has_edge_from_specialized
  "template-id .has_edge_from<>. for .consteval bool foundation::fail_closed::has_edge_from\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_fail_closed_has_edge_from_specialized\\.cpp:12:[0-9]+: error:")
foundation_neg_compile_test(neg_fail_closed_unique_target_specialized
  "template-id .unique_target<>. for .consteval std::meta::info foundation::fail_closed::unique_target\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_fail_closed_unique_target_specialized\\.cpp:12:[0-9]+: error:")

foundation_test(test_permissions_compile)
foundation_test(test_permission_shared)
foundation_test(test_permission_shared_xor_exclusive)
# The reader of a loan runs on the thread door of fixy.
foundation_test(test_read_view)
target_link_libraries(test_read_view PRIVATE fixy)
# The identity check of a loan holds under the ignore semantic, where a
# CRUCIBLE_PRE is only an assumption.
foundation_test(test_read_view_ignore test_read_view.cpp)
target_link_libraries(test_read_view_ignore PRIVATE fixy)
crucible_contract_ignore_target(test_read_view_ignore)
# Legal C++ that tries to carry a view out of the door.  An attack that
# still succeeds is a row of the shrink-only ledger in the file.
foundation_test(test_read_view_escape_attacks)

# A token split into subregions that no tag states as a split.  The
# location regex proves the rejection came from the refusal of a split in
# Permission.h.
foundation_neg_compile_test(neg_permission_split_undeclared_subregion
  "foundation/permissions/Permission\\.h:[0-9]+:[0-9]+: error: static assertion failed: a split of a permission: the parent tag does not state these children"
  "static assertion failed: a split of a permission: a child tag does not state this parent"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")

# The forge of a split and the shards (the split statement of
# foundation/permissions/Permission.h).  A class that states a parent of a
# different owner is no child of it, and a class that states the members of
# a shard is no shard.  A set of shards with an index past the count, or of
# two split names, is no split.
foundation_neg_compile_test(neg_permission_combine_of_a_forged_child
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "refuse_split_\\(\\) .with Parent = owner::Victim. Children = \\{.anonymous.::Forged\\}")
foundation_neg_compile_test(neg_slice_combine_of_a_class_that_is_no_shard
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "refuse_split_\\(\\) .with Parent = owner::Victim. Children = \\{.anonymous.::Lookalike\\}")
foundation_neg_compile_test(neg_slice_split_with_an_index_past_the_count
  "static assertion failed: a split of a permission: the shards are not the full set of one split of the parent"
  "Slice<.anonymous.::Whole, 2, 2, .anonymous.::Name>")
foundation_neg_compile_test(neg_slice_split_into_shards_of_two_names
  "static assertion failed: a split of a permission: the shards are not the full set of one split of the parent"
  "Slice<.anonymous.::Whole, 1, 2, .anonymous.::Second>")

# A union of two permission sets that share a tag.  The location regex
# proves the refusal came from the union alias in PermSet.h.
foundation_neg_compile_test(neg_perm_set_union_shared_tag
  "constexpr message: foundation::permissions \\[PermissionImbalance\\]: perm_set_union_t requires disjoint operands"
  "foundation/permissions/PermSet\\.h:[0-9]+:[0-9]+: +in .constexpr. expansion of .foundation::reflect::refuse_at_compile_time"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "using foundation::permissions::perm_set_union_t = .* \\[with PS1 = foundation::permissions::PermSet<user_code::Alpha, user_code::Beta>. PS2 = foundation::permissions::PermSet<user_code::Alpha>\\]")

# Each conjunct of the inline arm's fit, refused at the door.  Without
# the conjunct the call passes the door and fails later, inside the body,
# with a message that names no fork, so each note below tells the two
# apart.
foundation_neg_compile_test(neg_permission_fork_parent_row_not_admitted
  "constraints not satisfied"
  "satisfaction of .CtxAdmitsPermission<Parent, Ctx>.")
foundation_neg_compile_test(neg_permission_fork_child_row_not_admitted
  "constraints not satisfied"
  "\\(CtxAdmitsPermission<Children, Ctx> && \\.\\.\\.\\)")
foundation_neg_compile_test(neg_permission_fork_child_does_not_state_the_parent
  "constraints not satisfied"
  "satisfaction of .CtxFitsPermissionForkInline<Ctx, Parent, Children \\.\\.\\.>."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_permission_fork_body_may_throw
  "constraints not satisfied"
  "each_body_takes_its_child\\(.*\\^\\^ std::tuple<Callables \\.\\.\\.>\\) \\[with .*evaluated to .false.")

# A manifest that lists one child twice passes the door, and the fork's
# own check refuses it with a message that names the arm.
foundation_neg_compile_test(neg_permission_fork_duplicate_child_names_the_fork
  "static assertion failed"
  "mint_permission_fork_inline: the tags of the child regions must be distinct")

# The write borrow door lends a token that the caller gives up for the
# time of the body.  A named token stays with the caller, so the door
# refuses it, and a context that does not admit the row of the tag is
# refused at the door.
foundation_neg_compile_test(neg_with_write_view_named_token
  "use of deleted function"
  "with_write_view lends its token to the body and hands the token back")
foundation_neg_compile_test(neg_with_write_view_row_not_admitted
  "no matching function for call to .with_write_view"
  "satisfaction of .CtxAdmitsPermission<Tag, Ctx>.")
# A body that holds a linear value by value, and a body that stores a borrow
# outside the call, bind to the deleted twins of the door.
foundation_neg_compile_test(neg_with_write_view_body_holds_a_linear_value
  "use of deleted function .void foundation::permissions::with_write_view\\("
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_with_write_view_body_stores_a_borrow
  "use of deleted function .void foundation::permissions::with_write_view\\("
  "a body of a frame door stores no borrow outside the frame")
# A scope brand in the type of a class of the caller hides no View of that class,
# and an Option of such a class hides none either.  A View of branded values and
# a Ref with a brand that only names the scope are slots themselves.
foundation_neg_compile_test(neg_with_write_view_body_stores_a_view_beside_a_loan
  "use of deleted function .void foundation::permissions::with_write_view\\("
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_with_mut_body_stores_a_view_in_a_branded_option
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_with_mut_body_stores_a_view_of_branded_values
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")
# A door lends no element that can keep a borrow of a local of the body
# (LentElement of foundation/core/CaptureStore.h).  Each body has no capture.
foundation_neg_compile_test(neg_core_lent_list_element_keeps_a_view
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "no element of the frame can keep a borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_element_keeps_a_loan_of_a_named_tag
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "no element of the frame can keep a borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_element_keeps_a_loan_of_a_stated_brand
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "no element of the frame can keep a borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_box_object_keeps_a_view
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_option_payload_keeps_a_view
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) &"
  "no part can keep a borrow of a local of the arm")
foundation_neg_compile_test(neg_core_lent_result_value_keeps_a_view
  "use of deleted function .void foundation::core::Result<T, E>::with_mut\\(OnOk&&, OnErr&&\\) &"
  "no part can keep a borrow of a local of the arm")
foundation_neg_compile_test(neg_core_lent_one_of_part_keeps_a_view
  "use of deleted function .void foundation::core::OneOf<Ts>::with_mut\\(Arms&& ...\\) &"
  "no part can keep a borrow of a local of the arm")
foundation_neg_compile_test(neg_core_lent_update_copy_keeps_a_view
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::update\\(this Owner&, "
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_keyed_element_keeps_a_view
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_window_element_keeps_a_view
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_window\\(foundation::core::WindowCount, OnOpen&&, OnClosed&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_atomic_slot_keeps_a_ref
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_reborrow_keeps_a_view
  "use of deleted function .void foundation::core::reborrow\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_slot_map_value_keeps_a_view
  "use of deleted function .void foundation::core::SlotMap<.*>::for_each_value\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_lent_column_keeps_a_view
  "use of deleted function .void foundation::core::FixedColumns<N, Ts>::fill_tail\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
# An argument that a door forwards to its body is a capture that comes in through
# another door (LentArgument of foundation/core/CaptureStore.h).  Each door refuses
# an object of the caller that can keep a borrow of a local of the body.
foundation_neg_compile_test(neg_core_lent_argument_of_with_mut_keeps_a_view
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&, Args&& \\.\\.\\.\\)"
  "an argument of a frame door is a writer of an object of the type of the receiver.*or it can keep a borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_ref_argument_of_with_view_keeps_a_view
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "a body of the read frame of a Box reaches a writer.*also keeps no borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_argument_of_with_element_keeps_a_view
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\("
  "an argument of a frame door is a writer of an object of the type of the receiver.*or it can keep a borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_argument_of_with_rows_keeps_a_view
  "use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts \\.\\.\\.>, Body&&, Args&& \\.\\.\\.\\)"
  "a body or an argument of the rows of a scope reaches a writer.*also keeps no borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_argument_of_fixed_rows_keeps_a_view
  "use of deleted function .void foundation::core::with_rows\\(const FixedColumns<N, Ts \\.\\.\\.>&, Body&&, Args&& \\.\\.\\.\\)"
  "a body or an argument of the rows of a FixedColumns reaches a writer.*also keeps no borrow of a local of the body")
foundation_neg_compile_test(neg_core_lent_argument_of_build_at_keeps_a_view
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\(foundation::core::Index<Count>, Fn&&, Args&& \\.\\.\\.\\) &"
  "a body of a frame door stores no borrow outside the frame.*same holds for an argument that the door forwards")
foundation_neg_compile_test(neg_core_lent_argument_of_mint_keyed_keeps_a_view
  "no matching function for call to .mint_keyed\\("
  "the expression .\\(LentArgument<Arguments> && \\.\\.\\.\\) \\[with Arguments = \\{<unnamed>::Holder&\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_os_wait_engine_argument_keeps_a_view
  "no matching function for call to .foundation::os::WaitEngine::spin_then_park_lent\\("
  "required for the satisfaction of .LentArgument<Lent&>. \\[with Lent = <unnamed>::Holder\\]")
# No capture of a body of the wait engine keeps a borrow of a local of that body
# (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
foundation_neg_compile_test(neg_os_wait_engine_predicate_stores_a_view_in_a_capture
  "use of deleted function .static void foundation::os::WaitEngine::spin_then_park\\("
  "a body of a wait keeps no borrow of its own local past the call")
foundation_neg_compile_test(neg_os_wait_engine_back_off_stores_a_view_in_a_capture
  "use of deleted function .static void foundation::os::WaitEngine::back_off_until\\("
  "a body of a wait keeps no borrow of its own local past the call")
# A step of a doze can sleep, so its body answers for the outbox of the thread
# (foundation/os/OutboxAnswer.h).
foundation_neg_compile_test(neg_os_doze_gives_no_answer
  "neg_os_doze_gives_no_answer\\.cpp:19:[0-9]+: error: no matching function for call to .foundation::os::Doze::step\\("
  "required for the satisfaction of .AnswersForTheOutbox<BeforeSleep>")
# The body owns an rvalue argument that can keep a borrow.  So the argument moves with no
# throw, and the result of the body borrows no part of it (BorrowsNoRvalueArgument of
# foundation/core/Choice.h).  test_moved_argument of test/fixy gives such an argument to
# each door.
foundation_neg_compile_test(neg_core_moved_argument_with_a_throwing_move
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "also keeps no borrow of a local of the body.*give it up as an rvalue whose move throws nothing")
foundation_neg_compile_test(neg_core_result_of_rows_borrows_a_moved_argument
  "use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts \\.\\.\\.>, Body&&, Args&& \\.\\.\\.\\)"
  "the result of the body can borrow a part of an argument that the caller gives as an rvalue")
foundation_neg_compile_test(neg_core_result_of_fixed_rows_borrows_a_moved_argument
  "use of deleted function .void foundation::core::with_rows\\(const FixedColumns<N, Ts \\.\\.\\.>&, Body&&, Args&& \\.\\.\\.\\)"
  "the result of the body can borrow a part of an argument that the caller gives as an rvalue")
foundation_neg_compile_test(neg_core_element_of_build_at_borrows_a_moved_argument
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\(foundation::core::Index<Count>, Fn&&, Args&& \\.\\.\\.\\) &"
  "the result of the body can borrow a part of an argument that the caller gives as an rvalue")
# A door that builds an element from a function gives it values of its own frame, and the element
# keeps no borrow of them: the copy of an argument, the position, the key and the old payload.
foundation_neg_compile_test(neg_core_element_of_build_at_borrows_a_read_argument
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\(foundation::core::Index<Count>, Fn&&, Args&& \\.\\.\\.\\) &"
  "gives the function a copy in its frame, and the element can borrow that copy, which ends with the call")
foundation_neg_compile_test(neg_core_heap_array_element_borrows_its_position
  "foundation/Linear\\.h:[0-9]+:[0-9]+: error: this function gives back a borrow of the parameter arguments#0"
  "that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_slot_map_value_borrows_its_key
  "foundation/Linear\\.h:[0-9]+:[0-9]+: error: this function gives back a borrow of the parameter arguments#0"
  "that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_seat_payload_borrows_the_old_payload
  "use of deleted function .void foundation::core::Seat<T>::step\\(Fn&&\\) &"
  "the next payload takes the storage of the old one, so such a borrow would read the next payload")
foundation_neg_compile_test(neg_core_owner_of_mint_keyed_borrows_a_moved_argument
  "no matching function for call to .mint_keyed\\("
  "required for the satisfaction of .BorrowsNoRvalueArgument<")
foundation_neg_compile_test(neg_core_own_holder_borrows_a_moved_argument
  "no matching function for call to .mint_keyed\\("
  "required for the satisfaction of .BorrowsNoRvalueArgument<")
foundation_neg_compile_test(neg_core_with_mut_body_stores_a_ref_of_a_scoped_local
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")

# ── The lift from a marker to its effect row ─────────────────────────
foundation_test(test_lift)

# ── The folded permission mints ──────────────────────────────────────
#
# Each permission mint is one template gated by the shape of its
# argument list.  A token passed as an lvalue is not consumed, so it is
# not a split argument; the notes name the split's fit concept and the
# shape check that answered false.
foundation_neg_compile_test(neg_permission_split_lvalue_token
  "constraints not satisfied"
  "satisfaction of .PermissionSplitArgs<L, R, Args \\.\\.\\.>."
  "permission_mint_args_shaped\\(std::size_t, std::size_t, std::initializer_list<std::meta::info>\\)\\(MaxCtx, NPerms, \\{\\^\\^ Args \\.\\.\\.\\}\\) \\[with MaxCtx = 2. NPerms = 1. .*evaluated to .false.")

# The ctx-bound root mint in a context whose row does not cover the
# tag's row: the one root template's fit concept names the tag and the
# context it refused.
# ── The signature reflection ──────────────────────────────────────────
#
# param_type_t names one parameter by index, bounded by the function's
# own arity.  The two fixtures stand on the two ends of that bound: an
# index past the parameters of a function that has some, and any index at
# all on a function that has none.  An off-by-one in the bound would
# admit the second while still rejecting the first, so neither fixture
# covers the other.  Each is matched on the constraint as the compiler
# spells it, which the fixture source never contains.
foundation_neg_compile_test(neg_signature_param_index_overflow
  "template constraint failure"
  "the expression .I < foundation::reflect::signature_traits<FnPtr>::arity \\[with I = 2; FnPtr = &witness_binary\\(int, double\\)\\]. evaluated to .false.")
foundation_neg_compile_test(neg_signature_param_index_on_nullary
  "template constraint failure"
  "the expression .I < foundation::reflect::signature_traits<FnPtr>::arity \\[with I = 0; FnPtr = &witness_nullary\\(\\)\\]. evaluated to .false.")
# A list of reflections comes only from reflection_list, so no caller states
# a pointer and a count that pass the array.
foundation_neg_compile_test(neg_reflection_list_forged
  "is private within this context"
  "consteval foundation::reflect::ReflectionList::ReflectionList\\(const std::meta::info\\*, std::size_t\\)")

foundation_neg_compile_test(neg_permission_root_ctx_refuses_row
  "constraints not satisfied"
  "satisfaction of .PermissionRootArgs<Tag, Args \\.\\.\\.>. \\[with Tag = .*NeedsIo.*ctx_cap::Fg")

# ── The borrow's row gate ────────────────────────────────────────────
#
# A view is a proof about a region, so a borrow is bounded by who may
# hold that region.  A door that reads no context is sound only for the
# empty row, which is the rule SharedPermissionPool::lend states for the
# pooled share of the same region.  The first fixture is a declared row
# that names IO, and the second is a region that declares no row.  A read
# loan opens views through the same door, so its mint carries the gate
# too.
#
# Each second regex names the concept and the source or the tag it was
# checked for, which no fixture source spells.
foundation_neg_compile_test(neg_read_view_effectful_row_without_ctx
  "no matching function for call to .with_read_view\\("
  "required for the satisfaction of .ReadViewNeedsNoCtx<typename Source::tag_type>. .with Source = foundation::permissions::Permission<<unnamed>::MappedRegion")
foundation_neg_compile_test(neg_read_view_undeclared_row_without_ctx
  "no matching function for call to .with_read_view\\("
  "required for the satisfaction of .ReadViewNeedsNoCtx<typename Source::tag_type>. .with Source = foundation::permissions::Permission<<unnamed>::UndecidedRegion")
foundation_neg_compile_test(neg_read_loan_effectful_row_without_ctx
  "no matching function for call to .mint_read_loan\\("
  "required for the satisfaction of .ReadViewNeedsNoCtx<Tag>. .with Tag = <unnamed>::MappedRegion")
foundation_neg_compile_test(neg_read_loan_from_named_token
  "use of deleted function"
  "mint_read_loan parks the token until the loan comes back")

# ── The frame of a borrow ────────────────────────────────────────────
#
# A view lives only inside the body that with_read_view runs, so no view
# leaves the frame of its door.  Each fixture below is one way out: a
# named source that the body could end, a body that asks for a copy, a
# result that carries the view, and a view built in place in a
# longer-lived object.  A read loan is one read right, so it does not
# copy, and a loan ends only the loan of its own region.
foundation_neg_compile_test(neg_read_view_named_source_refused
  "use of deleted function"
  "with_read_view lends its source to the body and hands the source back")
# A body that keeps a Ref of its view in a capture: the storing twin of the
# door refuses it with its reason.
foundation_neg_compile_test(neg_read_view_address_kept_past_its_frame
  "use of deleted function .constexpr void foundation::permissions::with_read_view\\("
  "a body of a frame door stores no borrow outside the frame")
# A body that holds a linear value by value: the linear twin of the door
# refuses it with its reason.
foundation_neg_compile_test(neg_read_view_body_holds_a_linear_value
  "use of deleted function .constexpr void foundation::permissions::with_read_view\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# A class that copies a source's member types is not a source.  The door
# refuses it by family, so the unsatisfied check names is_read_view_source.
foundation_neg_compile_test(neg_read_view_look_alike_source_refused
  "no matching function for call to .*with_read_view"
  "is_read_view_source")
# Only an empty class can brand a view, so ReadView<Region, int> fails the
# IsBrand check inside ReadView.
foundation_neg_compile_test(neg_read_view_brand_not_empty
  "static assertion failed"
  "Brand must be an empty class type")
# A const source is refused by the deleted twin and its std::move message.
# Without the non-const condition on the primary door the call is ambiguous.
foundation_neg_compile_test(neg_read_view_const_source_refused
  "use of deleted function"
  "Pass the source with std::move")
# The deleted twin asks for a real source with an empty row, so a named
# look-alike and a named effectful source meet the rule they break, not the
# std::move message.
foundation_neg_compile_test(neg_read_view_named_look_alike_refused
  "no matching function for call to .*with_read_view"
  "is_read_view_source")
foundation_neg_compile_test(neg_read_view_named_effectful_source_refused
  "no matching function for call to .*with_read_view"
  "ReadViewNeedsNoCtx")
# A read loan names a region and a brand, as a Permission does, and a parked
# token keeps its brand: no conversion drops or changes it.
foundation_neg_compile_test(neg_read_loan_tag_not_empty
  "static assertion failed"
  "ReadLoan<Tag>: Tag must be an empty non-union class type")
foundation_neg_compile_test(neg_read_loan_brand_not_empty
  "static assertion failed"
  "ReadLoan<Tag, Brand>: Brand must be an empty class type")
foundation_neg_compile_test(neg_lent_permission_does_not_rebrand
  "no matching function for call to .foundation::permissions::LentPermission<"
  "no known conversion for argument 1 from .* to .foundation::permissions::LentPermission<neg_lent_permission_does_not_rebrand::Region, foundation::permissions::<lambda\\(\\)> >&&.")
foundation_neg_compile_test(neg_read_view_body_by_value
  "no matching function for call to .with_read_view\\("
  "required for the satisfaction of .ReadViewBody<Body, typename Source::tag_type, typename Source::brand_type>.")
foundation_neg_compile_test(neg_read_view_returned_from_the_body
  "static assertion failed"
  "the body returns a reference, a type that names a ReadView, a type that holds an untyped address")
# A result that holds an untyped address carries the view out of the door
# through type erasure: std::function and a pointer to void name no view.
foundation_neg_compile_test(neg_read_view_body_returns_a_type_erased_callable
  "static assertion failed"
  "a type that holds an untyped address .a pointer to void or to a function")
foundation_neg_compile_test(neg_read_view_body_returns_an_untyped_pointer
  "static assertion failed"
  "a type that holds an untyped address .a pointer to void or to a function")
foundation_neg_compile_test(neg_read_view_body_result_moves_with_throw
  "static assertion failed"
  "the body returns a value whose move or end can throw")
foundation_neg_compile_test(neg_read_view_stored_past_the_callback
  "no matching function for call to .std::optional<foundation::permissions::ReadView<neg_read_view_stored_past_the_callback_types::Region> >::emplace\\("
  "enable_if<false, foundation::permissions::ReadView<neg_read_view_stored_past_the_callback_types::Region>&>")
foundation_neg_compile_test(neg_read_loan_copied
  "use of deleted function"
  "a ReadLoan is one read right. A copy is a second right")
foundation_neg_compile_test(neg_loan_end_with_the_loan_of_another_region
  "no matching function for call to .mint_permission_after_loan\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::permissions::<lambda\\(\\)>. and .foundation::permissions::<lambda\\(\\)>.\\)")
foundation_neg_compile_test(neg_loan_end_with_the_loan_of_another_tag
  "no matching function for call to .mint_permission_after_loan\\("
  "deduced conflicting types for parameter .Tag. \\(.neg_loan_end_with_the_loan_of_another_tag_types::Region. and .neg_loan_end_with_the_loan_of_another_tag_types::Other.\\)")

# ── Brands: identity per mint ────────────────────────────────────────
#
# A root mint gives every call site a fresh brand, and every derived
# token carries it.  Each fixture below names one thing the brand
# refuses, and its second regex is the compiler's own rendering of the
# refusal, which the fixture source never spells: the two closure types
# a callee's one Brand parameter was deduced to, the constraint on a
# constructor that answered false, or a sentence from a header's
# static_assert.  Every fixture was proven live by a mutant that
# removes its mechanism and lets it compile.

# Two tokens of one tag from two roots are two brands.
foundation_neg_compile_test(neg_brand_permission_cross_brand
  "no matching function for call to .same_region\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::permissions::<lambda\\(\\)>. and .foundation::permissions::<lambda\\(\\)>.\\)")

# A share carries the brand of its exclusive.
foundation_neg_compile_test(neg_brand_shared_permission_cross_brand
  "no matching function for call to .same_region\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::permissions::<lambda\\(\\)>. and .foundation::permissions::<lambda\\(\\)>.\\)")

# A share, a loan and a view of one region are not a share, a loan and a
# view of the erased identity: no conversion drops the brand.
foundation_neg_compile_test(neg_brand_shared_permission_does_not_erase
  "could not convert .branded. from .SharedPermission<"
  ",foundation::permissions::<lambda\\(\\)>>. to .SharedPermission<\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>.")
foundation_neg_compile_test(neg_brand_read_loan_does_not_erase
  "conversion from .ReadLoan<\\[\\.\\.\\.\\],foundation::permissions::<lambda\\(\\)>>."
  "to non-scalar type .ReadLoan<\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested")
foundation_neg_compile_test(neg_brand_read_view_body_asks_the_erased_view
  "no matching function for call to .with_read_view\\("
  "no known conversion for argument 1 from .const foundation::permissions::ReadView<\\{anonymous\\}::Region, foundation::permissions::<lambda\\(\\)> >. to .const foundation::permissions::ReadView<\\{anonymous\\}::Region>&.")

# A branded token does not erase, and no constructor takes a token of
# another brand.
foundation_neg_compile_test(neg_brand_permission_does_not_erase_implicitly
  "conversion from .Permission<\\[\\.\\.\\.\\],foundation::permissions::<lambda\\(\\)>>."
  "to non-scalar type .Permission<\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested")

# A borrow proof is about the region it was borrowed from: the refusal
# by identity.
foundation_neg_compile_test(neg_brand_read_view_proves_another_region
  "no matching function for call to .read_under\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::permissions::<lambda\\(\\)>. and .foundation::permissions::<lambda\\(\\)>.\\)")

# A read proof comes from a door, and from nothing else.  A program that
# defines foundation::permissions::host::BorrowIssuer reaches a private
# constructor, because no friend names that type.
foundation_neg_compile_test(neg_read_view_host_door_closed
  "is private within this context"
  "ReadView<Tag, Brand>::ReadView\\(\\) .with Tag = .*Region")

# No route builds a token, a share, the mint key or a read proof without
# a constructor.  std::bit_cast needs a trivially copyable type, and
# std::start_lifetime_as an implicit-lifetime one.  The key and a read
# proof have user-provided constructors and no trivial one.  A token, a
# share and a loan keep a trivial move constructor, so the ABI passes them
# in a register, and a user-provided assignment refuses std::bit_cast.
# That trivial constructor makes them implicit-lifetime: the rule
# owners refuses std::start_lifetime_as in the tree, and their
# annotation no_start_over_bytes refuses the checked lifetime start.
foundation_neg_compile_test(neg_permission_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::Permission<.*Region"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_shared_permission_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::SharedPermission<.*Region"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_mint_key_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::perm_mint_key>"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_read_view_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::ReadView<.*Region"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_read_view_forged_by_start_lifetime_as
  "static assertion failed"
  "foundation::permissions::ReadView<.*Region.*. is not an implicit-lifetime type")
foundation_neg_compile_test(neg_read_loan_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::ReadLoan<.*Region"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_lent_permission_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::permissions::LentPermission<.*Region"
  "is_trivially_copyable_v<_To>")
foundation_neg_compile_test(neg_lent_permission_forged_by_start_lifetime_as
  "static assertion failed"
  "foundation::permissions::LentPermission<.*Region.*. is not an implicit-lifetime type")

# The marker CRUCIBLE_PROCESS_WIDE of foundation/Platform.h states the
# attribute visibility default.  GCC refuses that attribute on a declaration
# with internal linkage, a static variable and a static function that holds a
# static local, and each warning is an error.
foundation_neg_compile_test(neg_process_wide_static_variable
  "neg_process_wide_static_variable\\.cpp:[0-9]+:[0-9]+: error:"
  ".visibility. attribute ignored")
foundation_neg_compile_test(neg_process_wide_static_function
  "neg_process_wide_static_function\\.cpp:[0-9]+:[0-9]+: error:"
  ".visibility. attribute ignored")
# The linear marker of foundation/Linear.h.  A class that carries the
# annotation linear has the shape of a linear class, or the trait refuses
# it.  The drop door takes only a value that the caller gives up.
foundation_neg_compile_test(neg_linear_marked_class_without_the_shape
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class carries the annotation linear and does not have the shape of a linear class"
  "non-constant condition for static assertion")
# The lent door call_lent refuses a body that holds a linear value: a closure
# with a linear capture by value, and a linear functor.  Its deleted twin gives
# the reason.
foundation_neg_compile_test(neg_linear_call_lent_closure_holds_linear
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_linear_call_lent_linear_functor
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body holds a linear value by value, and the door calls it with no consume")
# The lent door for an argument with no move refuses such a body too, and it refuses
# each body whose result is a reference, because the made argument ends with the call.
foundation_neg_compile_test(neg_linear_call_lent_with_made_linear_functor
  "use of deleted function .constexpr void foundation::linear::call_lent_with_made"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_linear_call_lent_with_made_reference_result
  "no matching function for call to .call_lent_with_made\\("
  "required for the satisfaction of .LentCallOfMade<Body&&, Make, Arguments&& ...>.")
# The lent door refuses a call whose reference result can name the storage of
# a temporary argument: a member of a temporary record, and a temporary scalar
# that the body takes by a reference.  Its deleted twin gives the reason.
foundation_neg_compile_test(neg_linear_call_lent_reference_into_temporary
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body returns a reference into the storage of an argument that the caller passes as an rvalue")
foundation_neg_compile_test(neg_linear_call_lent_reference_into_temporary_scalar
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body returns a reference into the storage of an argument that the caller passes as an rvalue")
# A union gets the answer of a class with the same members: as an argument that holds the
# result, and as a body that can consume a linear value.
foundation_neg_compile_test(neg_linear_call_lent_reference_into_temporary_union
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body returns a reference into the storage of an argument that the caller passes as an rvalue")
foundation_neg_compile_test(neg_linear_call_lent_union_borrows_linear_to_consume
  "use of deleted function .constexpr void foundation::linear::call_lent"
  "the body holds a linear value by value, and the door calls it with no consume")
# The lent check lend_kept of a door that keeps a body refuses the same two
# bodies.
foundation_neg_compile_test(neg_linear_lend_kept_closure_holds_linear
  "use of deleted function .constexpr void foundation::linear::lend_kept"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_linear_lend_kept_linear_functor
  "use of deleted function .constexpr void foundation::linear::lend_kept"
  "the body holds a linear value by value, and the door calls it with no consume")
# A holder of a linear part that cannot move and whose end is no door pins the
# part, and a holder that can copy makes a second holder of the part.  The
# trait refuses the two holders.
foundation_neg_compile_test(neg_linear_pinned_holder_without_a_door
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class holds a linear part by value, it cannot move, and the end of its scope is no door"
  "non-constant condition for static assertion")
foundation_neg_compile_test(neg_linear_pinned_holder_through_a_base
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class holds a linear part by value, it cannot move, and the end of its scope is no door"
  "non-constant condition for static assertion")
foundation_neg_compile_test(neg_linear_copyable_holder_by_its_constructor
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class holds a linear part by value and has a copy constructor or a copy assignment that is not deleted"
  "non-constant condition for static assertion")
foundation_neg_compile_test(neg_linear_copyable_holder_by_its_assignment
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class holds a linear part by value and has a copy constructor or a copy assignment that is not deleted"
  "non-constant condition for static assertion")
# A class of the standard library that holds a linear part can drop it with
# no door.  The trait refuses it.
foundation_neg_compile_test(neg_linear_library_holder_optional
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class of the standard library holds a linear part by value"
  "non-constant condition for static assertion")
foundation_neg_compile_test(neg_linear_library_holder_pair
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "a class of the standard library holds a linear part by value"
  "non-constant condition for static assertion")
foundation_neg_compile_test(neg_linear_drop_of_a_named_value
  "use of deleted function .constexpr void foundation::linear::drop\\(T&\\)"
  "the drop door ends a linear value that the caller gives up.  Pass it with std::move")
# A door that ends a value ends each linear value that the value holds, so
# each such value states its own end.  An Option of a token states none: the
# drop door refuses a class that holds one as a data member, and the door
# end_unrun_body refuses a body that captures one.
foundation_neg_compile_test(neg_linear_drop_of_a_sum_holder
  "use of deleted function .constexpr void foundation::linear::drop\\(T&&\\) \\[with T = \\{anonymous\\}::Holder\\]"
  "the drop door ends a class only when each linear value that it holds states its own end")
foundation_neg_compile_test(neg_linear_unrun_body_holds_a_sum
  "use of deleted function .constexpr void foundation::linear::end_unrun_body\\(Body&&, UnrunReason\\)"
  "the door ends a body only when each linear value that the body holds states its own end")

# A token and a share guard live in a scope or a handle.  Each deletes its
# class-scope operator new, so a new-expression and std::make_unique reach
# a deleted function.  The second regex is the reason that the header
# gives for the refusal.
foundation_neg_compile_test(neg_permission_heap_new
  "use of deleted function .static void\\* foundation::permissions::Permission<Tag, Brand>::operator new\\(std::size_t\\)"
  "a Permission lives in a scope or a handle, not on the heap")
foundation_neg_compile_test(neg_permission_make_unique
  "use of deleted function .static void\\* foundation::permissions::Permission<Tag, Brand>::operator new\\(std::size_t\\)"
  "a Permission lives in a scope or a handle, not on the heap"
  "use of deleted function .static void foundation::permissions::Permission<Tag, Brand>::operator delete\\(void\\*\\)")
foundation_neg_compile_test(neg_shared_permission_guard_heap_new
  "use of deleted function .static void\\* foundation::permissions::SharedPermissionGuard<Tag, Brand>::operator new\\(std::size_t\\)"
  "a SharedPermissionGuard lives in the scope that holds its share, not on the heap")

# No route builds a context, a context key, the capability key, a
# capability or an execution context over Bg without a constructor.
# Each has user-provided constructors and no trivial one, for the same
# reason as the token above.  The second regex names the type that the
# trait or the mandate refused.
foundation_neg_compile_test(neg_bg_context_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Bg"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Bg")
foundation_neg_compile_test(neg_bg_context_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::Bg.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_init_context_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Init"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Init")
foundation_neg_compile_test(neg_init_context_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::Init.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_test_context_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Test"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Test")
foundation_neg_compile_test(neg_test_context_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::Test.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_bg_key_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::detail::ctx_mint::bg_key"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::detail::ctx_mint::bg_key")
foundation_neg_compile_test(neg_bg_key_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::detail::ctx_mint::bg_key.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_init_key_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::detail::ctx_mint::init_key"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::detail::ctx_mint::init_key")
foundation_neg_compile_test(neg_init_key_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::detail::ctx_mint::init_key.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_test_key_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::detail::ctx_mint::test_key"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::detail::ctx_mint::test_key")
foundation_neg_compile_test(neg_test_key_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::detail::ctx_mint::test_key.* is not an implicit-lifetime type")
foundation_neg_compile_test(neg_cap_mint_key_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::cap_mint_key"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::cap_mint_key")
foundation_neg_compile_test(neg_cap_mint_key_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::cap_mint_key.* is not an implicit-lifetime type")
# A bare value atom is an authority.  No spelling builds one from nothing.
# The witness rows of the rule table hold the fixtures of the plain
# constructor of each atom, and the check files pin that no atom is
# trivially copyable, so std::bit_cast builds none.  The owner of the atoms
# builds the three atoms and no other type.
foundation_neg_compile_test(neg_alloc_tag_forged_through_effects_alias
  ".constexpr foundation::core::Alloc::Alloc\\(\\). is private within this context"
  "neg_alloc_tag_forged_through_effects_alias\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_atom_owner_mints_a_number
  "no matching function for call to .foundation::effects::host::AtomOwner::mint_atom<int>\\(\\) const."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_atom_owner_mints_a_context
  "no matching function for call to .foundation::effects::host::AtomOwner::mint_atom<foundation::effects::Bg>\\(\\) const."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_capability_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Capability<foundation::effects::Effect::Block, foundation::effects::Bg"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Capability<foundation::effects::Effect::Block, foundation::effects::Bg")
# A capability is linear, so a call that gives one token to two parameters does
# not compile.
foundation_neg_compile_test(neg_capability_for_two_parameters
  "this call gives one object to two parameters: argument 0 and argument 1 of allocate_two name token, a linear foundation::effects::Capability<foundation::effects::Effect::Alloc, foundation::effects::Bg>"
  "the object is linear or a unique borrow, so the callee can write or move it under one name")
foundation_neg_compile_test(neg_capability_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::Capability<foundation::effects::Effect::Block, foundation::effects::Bg.* is not an implicit-lifetime type")
# IsCapability and the instance query are concepts, and the template-id of
# a concept declares nothing.  The effect of a capability is a function
# that is not a template, so an explicit specialization of it matches no
# template.
foundation_neg_compile_test(neg_capability_specialized_trait
  "template-id .IsCapability<.anonymous.::Fake>. used as a declarator"
  "neg_capability_specialized_trait\\.cpp:18:[0-9]+: error: too many template headers for .foundation::effects::IsCapability. \\(should be 0\\)")
foundation_neg_compile_test(neg_capability_effect_specialized_trait
  "template-id .cap_of<>. for .consteval foundation::effects::Effect foundation::effects::cap_of\\(std::meta::info\\). does not match any template declaration"
  "neg_capability_effect_specialized_trait\\.cpp:13:[0-9]+: error:")
foundation_neg_compile_test(neg_instance_of_specialized_trait
  "template-id .IsInstanceOf<.anonymous.::Fake, \\^\\^template<foundation::effects::Effect Cap, class Source> class foundation::effects::Capability>. used as a declarator"
  "neg_instance_of_specialized_trait\\.cpp:19:[0-9]+: error: too many template headers for .foundation::reflect::IsInstanceOf. \\(should be 0\\)")
foundation_neg_compile_test(neg_bg_ctx_forged_by_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<")
foundation_neg_compile_test(neg_bg_ctx_forged_by_start_lifetime_as
  "static assertion failed"
  ".foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<.* is not an implicit-lifetime type")

# The checked lifetime start walks each subobject.  An aggregate that
# holds a token passes the mandate of std::start_lifetime_as, and
# std::start_lifetime_as_array checks nothing about a token.  The checked
# start refuses each of the two.
foundation_neg_compile_test(neg_lifetime_start_as_array_proof_holder
  "no matching function for call to .start_as_array<.*HoldsToken>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = .*HoldsToken\\]")
foundation_neg_compile_test(neg_lifetime_start_as_proof_array
  "no matching function for call to .start_as_array<foundation::permissions::Permission<.*Region"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::permissions::Permission<")
# A closure with captures is implicit-lifetime, and GCC 16 reflects no
# capture, so a walk over bases and members finds nothing in it.  The
# checked start refuses a class whose state the walk cannot read.
foundation_neg_compile_test(neg_lifetime_start_as_capturing_closure
  "no matching function for call to .start_as_array<.*EpochCarrier>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = <unnamed>::._anon_[0-9]+\\]")
# A new object over bytes holds the bytes of the last store to them, also
# when that store has a different type.  The read runs in a function that
# GCC does not inline, so a Release build of a start with no barrier reads
# the first store.  The two refusals of the start run in a child process
# through expect_dies of the Check family, so the test links fixy.
foundation_test(test_lifetime_start)
target_link_libraries(test_lifetime_start PRIVATE fixy)

# A pool that ends while a share is out aborts.  The attack runs in a
# child process through expect_dies of the Check family, so the test links
# fixy, and the test passes only on that diagnostic.
foundation_test(test_share_pool_outlived_aborts)
target_link_libraries(test_share_pool_outlived_aborts PRIVATE fixy)
# The plugin refuses the same program, because the destructor of the share
# reads its borrow of the pool.
foundation_neg_compile_test(neg_share_holder_outlives_pool
  "neg_share_holder_outlives_pool\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of pool"
  "in the destructor of holder after the end of the scope of pool")

# A share guard that gave its share away cannot lend a read view: the door
# checks holds_share() and aborts.  The attack runs in a child process
# through expect_dies, so the test links fixy.  A positive control lends
# from a guard that holds its share.
foundation_test(test_read_view_lend_needs_a_share)
target_link_libraries(test_read_view_lend_needs_a_share PRIVATE fixy)
# The check of the share holds under the ignore semantic, where a CRUCIBLE_PRE
# is only an assumption.
foundation_test(test_read_view_lend_needs_a_share_ignore test_read_view_lend_needs_a_share.cpp)
target_link_libraries(test_read_view_lend_needs_a_share_ignore PRIVATE fixy)
crucible_contract_ignore_target(test_read_view_lend_needs_a_share_ignore)

# The children of two regions do not fold into one parent.
foundation_neg_compile_test(neg_brand_combine_children_of_two_regions
  "static assertion failed"
  "the two children carry different brands, so they do not come from one split"
  "detail::perm_brands_agree\\(std::initializer_list<std::meta::info>\\{.*\\^\\^foundation::permissions::Permission<\\{anonymous\\}::Left")

# The fresh brand sits after the argument pack, so a spelled brand is
# read as a context and refused by the root's fit concept.
foundation_neg_compile_test(neg_brand_root_mint_refuses_spelled_brand
  "no matching function for call to .mint_permission_root<\\{anonymous\\}::Region, \\{anonymous\\}::HeldBrand>\\(\\)."
  "constraints not satisfied"
  "PermissionRootArgs<Tag, Args \\.\\.\\.>")

# The result type holds the brand in undeducible_brand_t, so the target type
# of the root mint as a function sets no brand, and a binding to a target
# with a held brand is refused.
foundation_neg_compile_test(neg_brand_root_mint_address
  "invalid initialization of non-const reference of type .foundation::permissions::Permission<\\{anonymous\\}::Region, foundation::permissions::<lambda\\(\\)> > \\(&\\)\\(\\) noexcept. from an rvalue of type .<unresolved overloaded function type>."
  "neg_brand_root_mint_address\\.cpp:21:[0-9]+: error:")

# Erasure runs one way.
foundation_neg_compile_test(neg_brand_erased_token_does_not_rebrand
  "no matching function for call to .foundation::permissions::Permission<neg_brand_erased_token_does_not_rebrand_types::Region, neg_brand_erased_token_does_not_rebrand_types::HeldBrand>::Permission\\("
  "no known conversion for argument 1 from .std::remove_reference<foundation::permissions::Permission<neg_brand_erased_token_does_not_rebrand_types::Region(, foundation::brand::DefaultBrand)?>&>::type.")

# ── The row relation is closed ───────────────────────────────────────

# A tag with no declared row has none, and the root mint says so.
foundation_neg_compile_test(neg_permission_row_undeclared_tag
  "static assertion failed: mint_permission_root<Tag>: no effect row is declared for Tag"
  "foundation::permissions::has_permission_row\\(\\^\\^\\{anonymous\\}::Undeclared\\). evaluates to false")

# One row has one source.  The seal of permission_rows refuses an edge that
# another file plants, before the row is read twice.
foundation_neg_compile_test(neg_permission_row_declared_twice
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::edges_of\\(\\^\\^foundation::permissions::permission_rows\\)."
  "neg_permission_row_declared_twice\\.cpp:22:[0-9]+: error: non-constant condition for static assertion")

# The public row alias refuses a tag with no row, rather than read as
# void, and it refuses a member that names a type which is not a row.
foundation_neg_compile_test(neg_permission_row_t_undeclared_tag
  "constexpr message: permission_row: no effect row is declared for this permission tag"
  "using foundation::permissions::permission_row_t = .* \\[with Tag = \\{anonymous\\}::Undeclared\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_permission_row_not_a_row
  "constexpr message: permission_row: the row declared for this permission tag is not a foundation::effects::Row"
  "using foundation::permissions::permission_row_t = .* \\[with Tag = \\{anonymous\\}::RowIsAnInt\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# The row of a tag is the walk that the variable template row_cell_at
# keeps, which a translation unit can specialize.  A specialization cannot
# copy a cell, and the walk of another tag names that tag, which the read
# refuses.
foundation_neg_compile_test(neg_permission_row_cell_forged_by_copy
  "row_cell::row_cell\\(const foundation::permissions::detail::row_cell&\\). is private within this context"
  "neg_permission_row_cell_forged_by_copy\\.cpp:35:[0-9]+: error:")
foundation_neg_compile_test(neg_permission_row_cell_of_another_tag
  "call to non-.constexpr. function .void foundation::permissions::detail::a_row_cell_names_another_tag\\(\\)."
  "in .constexpr. expansion of .foundation::permissions::permission_row_empty\\(\\^\\^\\{anonymous\\}::IoTag\\).")

# ── The tag, the context and the token concepts ───────────────────────

# A tag with a data member is a class, and the emptiness half of
# PermissionTag is what refuses it.
foundation_neg_compile_test(neg_permission_tag_not_empty
  "static assertion failed: Permission<Tag>: Tag must be an empty non-union class type"
  "is_empty_v<T> \\[with T = <unnamed>::Stateful\\]. evaluated to .false."
  ".\\{anonymous\\}::Stateful. is not an empty class")

# A class that declares a row_type is not an execution context, so it
# cannot claim an effect for a root mint.
foundation_neg_compile_test(neg_permission_root_ctx_forged
  "constraints not satisfied"
  "satisfaction of .PermissionRootArgs<Tag, Args \\.\\.\\.>. \\[with Tag = <unnamed>::NeedsIo. Args = \\{<unnamed>::LooksLikeACtx\\}\\]")

# IsPermission holds for an exclusive token only, and IsSharedPermission
# for a shared token only.
foundation_neg_compile_test(neg_permission_is_permission_refuses_plain
  "no matching function for call to .takes_a_token\\(int\\)."
  "required for the satisfaction of .IsPermission<T>. \\[with T = int\\]"
  "required for the satisfaction of .IsInstanceOf<T, \\^\\^foundation::permissions::Permission>. \\[with T = int\\]")
foundation_neg_compile_test(neg_permission_is_shared_permission_refuses_exclusive
  "no matching function for call to .takes_a_shared_token"
  "required for the satisfaction of .IsSharedPermission<T>. \\[with T = foundation::permissions::Permission<<unnamed>::Region, .*\\]"
  "template_of\\(.*\\) == Template \\[with T = foundation::permissions::Permission<<unnamed>::Region, .*evaluated to .false.")

# ── The fit of a combine and of the n-ary mints ───────────────────────

# A ctx-bound combine rebuilds the parent under its context, so the
# context must admit every row the call names.
foundation_neg_compile_test(neg_permission_combine_ctx_refuses_row
  "constraints not satisfied"
  "satisfaction of .PermissionCombineArgs<In, Args \\.\\.\\.>. \\[with In = <unnamed>::Whole. Args = \\{foundation::effects::Ctx<foundation::effects::ctx_cap::Fg")

# The n-ary mints consume their tokens, so an lvalue token would stay
# live beside what the mint returns.  The shape check refuses it.
foundation_neg_compile_test(neg_permission_split_n_lvalue_token
  "satisfaction of .PermissionSplitNArgs<(foundation::reflect::)?Pack<[A-Za-z_]+ \\.\\.\\.>, Args \\.\\.\\.>."
  "permission_mint_args_shaped\\(.*\\)\\(MaxCtx, NPerms, \\{\\^\\^ Args \\.\\.\\.\\}\\) \\[with MaxCtx = 1. NPerms = 1. Args = \\{foundation::permissions::Permission<<unnamed>::Whole, [^}]*>&\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_permission_combine_n_lvalue_token
  "satisfaction of .PermissionCombineNArgs<Parent, Args \\.\\.\\.>."
  "permission_mint_args_shaped\\(.*\\)\\(MaxCtx, NPerms, \\{\\^\\^ Args \\.\\.\\.\\}\\) \\[with MaxCtx = 1. NPerms = 0. Args = \\{foundation::permissions::Permission<<unnamed>::Left, [^}]*>&, ")

# ── The brand, the root and the admission doors ───────────────────────

# A brand with a data member is a class, and the emptiness check in
# Permission's class body is what refuses it.
foundation_neg_compile_test(neg_permission_brand_not_empty
  "static assertion failed: Permission<Tag, Brand>: Brand must be an empty class type"
  "is_empty_v<B> \\[with B = <unnamed>::StatefulBrand\\]. evaluated to .false.")

# The token form of the root mint has no context to compare a row
# against, so the static_assert in its body refuses an effectful tag.
foundation_neg_compile_test(neg_permission_root_without_ctx_refuses_row
  "static assertion failed: mint_permission_root<Tag>\\(\\) without a Ctx is only valid"
  "foundation::permissions::permission_row_empty\\(\\^\\^foundation::permissions::tag::HugePageTag\\)\\). evaluates to false")

# A federation peer token comes only from a verified handshake.  The root
# mint refuses the tag without a context and with one.
foundation_neg_compile_test(neg_permission_root_refuses_federated_peer
  "no matching function for call to .mint_permission_root<foundation::permissions::tag::FederatedPeer<\\{anonymous\\}::PeerOrg> >\\(\\)."
  "required for the satisfaction of .RootMintableTag<Tag>. \\[with Tag = foundation::permissions::tag::FederatedPeer<<unnamed>::PeerOrg>\\]"
  "the expression .!\\(IsFederatedPeerTag<Tag>\\) \\[with Tag = foundation::permissions::tag::FederatedPeer<<unnamed>::PeerOrg>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_permission_root_ctx_refuses_federated_peer
  "no matching function for call to .mint_permission_root<foundation::permissions::tag::FederatedPeer<\\{anonymous\\}::PeerOrg> >\\(\\{anonymous\\}::IoCtx&\\)."
  "required for the satisfaction of .RootMintableTag<Tag>. \\[with Tag = foundation::permissions::tag::FederatedPeer<<unnamed>::PeerOrg>\\]"
  "the expression .!\\(IsFederatedPeerTag<Tag>\\) \\[with Tag = foundation::permissions::tag::FederatedPeer<<unnamed>::PeerOrg>\\]. evaluated to .false.")

# ── The singleton root ───────────────────────────────────────────────
#
# The claim of a singleton root refuses a federation peer tag and a context
# that does not admit the row of the tag, as the plain root mint does.  The
# body of a claim gives the root of its own tag back, so the door ends the
# claim on each path.  A split and a combine refuse a token on the erased
# identity.
foundation_neg_compile_test(neg_singleton_root_refuses_federated_peer
  "no matching function for call to .with_singleton_root<\\{anonymous\\}::Peer>\\("
  "required for the satisfaction of .RootMintableTag<Tag>. \\[with Tag = foundation::permissions::tag::FederatedPeer<<unnamed>::PeerOrg>\\]")
foundation_neg_compile_test(neg_singleton_root_outside_the_ctx_row
  "no matching function for call to .with_singleton_root<neg_singleton_root_outside_the_ctx_row_types::IoRegion>\\(\\{anonymous\\}::BgOnlyCtx&, "
  "required for the satisfaction of .PermissionRootArgs<Tag, Args \\.\\.\\.>. \\[with Tag = neg_singleton_root_outside_the_ctx_row_types::IoRegion. Args = \\{foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\}\\]")
foundation_neg_compile_test(neg_singleton_root_body_gives_no_root_back
  "use of deleted function"
  "the body of with_singleton_root gives the root back")
foundation_neg_compile_test(neg_singleton_root_body_gives_a_root_of_another_tag
  "use of deleted function"
  "the body of with_singleton_root gives the root back")
foundation_neg_compile_test(neg_singleton_root_body_holds_a_linear_value
  "use of deleted function"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_permission_split_of_a_singleton_root
  "static assertion failed: mint_permission_split<L, R>: the parent is on the erased identity DefaultBrand"
  "the expression .!\\(is_same_v<B, foundation::brand::DefaultBrand>\\) \\[with B = foundation::brand::DefaultBrand\\]. evaluated to .false.")
foundation_neg_compile_test(neg_permission_combine_of_singleton_roots
  "use of deleted function .*with_singleton_root"
  "A capture by a reference that is not const holds the value too")

# Only an admission builds the key of the federation peer token.
foundation_neg_compile_test(neg_federation_admission_key_outside_admission
  ".constexpr foundation::permissions::federation_admission_key::federation_admission_key\\(\\). is private within this context"
  "foundation/permissions/FederationDoor\\.h:[0-9]+:[0-9]+: note: declared private here")

# The admission refuses a context that does not admit the row of the tag, at
# its own door.
foundation_neg_compile_test(neg_permission_admit_ctx_refuses_row
  "no matching function for call to .admit_permission\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "required for the satisfaction of .CtxAdmitsPermission<Tag, CtxT>. \\[with Tag = <unnamed>::NeedsIo")

# ── The checks in the bodies of split and combine ─────────────────────
#
# The fit concepts of the token forms compare no row, so each check
# below is the only one that refuses its program.
foundation_neg_compile_test(neg_permission_split_child_row_undeclared
  "static assertion failed: mint_permission_split<L, R>: a tag named here declares no effect row"
  "foundation::permissions::has_permission_row\\(\\^\\^.anonymous.::RowlessRight\\). evaluates to false")
foundation_neg_compile_test(neg_permission_split_without_ctx_refuses_row
  "static assertion failed: mint_permission_split<L, R>\\(Permission<In>&&\\) without Ctx is only valid"
  "mint_permission_split\\(Args&& \\.\\.\\.\\) .with L = .anonymous.::Left. R = .anonymous.::Right. Args = \\{Permission<.anonymous.::Whole, "
  "foundation::permissions::permission_row_empty\\(\\^\\^.anonymous.::Left\\)\\) && foundation::permissions::permission_row_empty\\(\\^\\^.anonymous.::Right\\)\\)\\). evaluates to false")
foundation_neg_compile_test(neg_permission_split_child_does_not_state_the_parent
  "static assertion failed: a split of a permission: a child tag does not state this parent"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")
foundation_neg_compile_test(neg_permission_split_duplicate_child
  "static assertion failed: mint_permission_split<L, R> requires L and R to be DISTINCT region tags"
  "foundation::permissions::tags_are_distinct\\(std::initializer_list<std::meta::info>\\{.*\\{\\^\\^.anonymous.::Half, \\^\\^.anonymous.::Half\\}.*\\). evaluates to false")
foundation_neg_compile_test(neg_permission_combine_child_row_undeclared
  "static assertion failed: mint_permission_combine<In>: a tag named here declares no effect row"
  "foundation::permissions::has_permission_row\\(\\^\\^.anonymous.::RowlessWhole\\). evaluates to false"
  "static assertion failed: a split of a permission: a child tag does not state this parent")
foundation_neg_compile_test(neg_permission_combine_without_ctx_refuses_row
  "static assertion failed: mint_permission_combine<In>\\(Permission<L>&&, Permission<R>&&\\) without Ctx is only valid"
  "mint_permission_combine\\(Args&& \\.\\.\\.\\) \\[with In = .anonymous.::Whole")
# The halves of a split of one parent do not combine into a second parent:
# a parent that names no child, and a parent that names the children of the
# first one.
foundation_neg_compile_test(neg_permission_combine_undeclared_parent
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "static assertion failed: a split of a permission: a child tag does not state this parent"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Other. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")
foundation_neg_compile_test(neg_permission_combine_into_a_second_parent
  "static assertion failed: a split of a permission: a child tag does not state this parent"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Other. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")
# A brand names a mint site, so two root mints through one site are two
# tokens of one tag that the brand agreement admits.  The distinctness
# check of the binary combine refuses them, in the form with no context
# and in the ctx-bound form.
foundation_neg_compile_test(neg_permission_combine_duplicate_child
  "static assertion failed: mint_permission_combine<In> requires L and R to be DISTINCT region tags"
  "mint_permission_combine\\(Args&& \\.\\.\\.\\) .with In = .anonymous.::Whole. Args = \\{Permission<.anonymous.::Half, ")
foundation_neg_compile_test(neg_permission_combine_duplicate_child_with_ctx
  "static assertion failed: mint_permission_combine<In> requires L and R to be DISTINCT region tags"
  "mint_permission_combine\\(Args&& \\.\\.\\.\\) .with In = .anonymous.::Whole. Args = \\{foundation::effects::Ctx<")

# The same four checks in the body of split_n, and the five in the body
# of combine_n.
foundation_neg_compile_test(neg_permission_split_n_child_row_undeclared
  "static assertion failed: mint_permission_split_n<Children\\.\\.\\.>: a tag named here declares no effect row"
  "foundation::permissions::has_permission_row\\(\\^\\^.anonymous.::RowlessRight\\). evaluates to false")
foundation_neg_compile_test(neg_permission_split_n_without_ctx_refuses_row
  "static assertion failed: mint_permission_split_n<Children\\.\\.\\.>\\(Permission<In>&&\\) without Ctx is only valid"
  "mint_permission_split_n\\(Args&& \\.\\.\\.\\) .with Children = \\{.anonymous.::Left, .anonymous.::Right\\}. Args = \\{Permission<.anonymous.::Whole, "
  "foundation::permissions::permission_row_empty\\(\\^\\^.anonymous.::Left\\) && foundation::permissions::permission_row_empty\\(\\^\\^.anonymous.::Right\\)\\)\\)\\). evaluates to false")
foundation_neg_compile_test(neg_permission_split_n_undeclared_pack
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")
foundation_neg_compile_test(neg_permission_split_n_order_of_children_differs
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{.anonymous.::Right, .anonymous.::Left\\}")
foundation_neg_compile_test(neg_permission_split_n_duplicate_child
  "static assertion failed: mint_permission_split_n<Children\\.\\.\\.> requires distinct child tags"
  "foundation::permissions::tags_are_distinct\\(std::initializer_list<std::meta::info>\\{.*\\{\\^\\^.anonymous.::Half, \\^\\^.anonymous.::Half\\}.*\\). evaluates to false")
foundation_neg_compile_test(neg_permission_combine_n_parent_row_undeclared
  "static assertion failed: mint_permission_combine_n<Parent, Children\\.\\.\\.>: a tag named here declares no effect row"
  "mint_permission_combine_n\\(Args&& \\.\\.\\.\\) .with Parent = .anonymous.::RowlessWhole. Args = \\{Permission<.anonymous.::Left, "
  "manifest.foundation::permissions::detail::combine_n_manifest::rows_declared. evaluates to false"
  "static assertion failed: a split of a permission: a child tag does not state this parent")
foundation_neg_compile_test(neg_permission_combine_n_without_ctx_refuses_row
  "static assertion failed: mint_permission_combine_n<Parent, Children\\.\\.\\.>\\(\\.\\.\\.\\) without Ctx is only valid"
  "mint_permission_combine_n\\(Args&& \\.\\.\\.\\) .with Parent = .anonymous.::Whole. Args = \\{Permission<.anonymous.::Left, "
  "\\(\\(\\(!\\(bool\\)manifest.foundation::permissions::detail::combine_n_manifest::rows_declared\\) \\|\\| ")
foundation_neg_compile_test(neg_permission_combine_n_undeclared_parent
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "static assertion failed: a split of a permission: a child tag does not state this parent"
  "mint_permission_combine_n\\(Args&& \\.\\.\\.\\) .with Parent = .anonymous.::Other. Args = \\{Permission<.anonymous.::Left, "
  "refuse_split_\\(\\) .with Parent = .anonymous.::Other. Children = \\{.anonymous.::Left, .anonymous.::Right\\}")
foundation_neg_compile_test(neg_permission_combine_n_count_of_children_differs
  "static assertion failed: a split of a permission: the parent tag does not state these children"
  "mint_permission_combine_n\\(Args&& \\.\\.\\.\\) .with Parent = .anonymous.::Whole. Args = \\{Permission<.anonymous.::Left, "
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{.anonymous.::Left, .anonymous.::Middle\\}")
foundation_neg_compile_test(neg_permission_combine_n_children_of_two_regions
  "static assertion failed: mint_permission_combine_n<Parent, Children\\.\\.\\.>\\(\\.\\.\\.\\): the children carry different brands"
  "detail::perm_brands_agree\\(std::initializer_list<std::meta::info>\\{.*\\^\\^foundation::permissions::Permission<.anonymous.::Left")
# A brand names a mint site, so two root mints through one site are two
# tokens of one tag that the brand agreement admits.  The distinctness
# check is what refuses them.
foundation_neg_compile_test(neg_permission_combine_n_duplicate_child
  "static assertion failed: mint_permission_combine_n<Parent, Children\\.\\.\\.> requires distinct child tags"
  "mint_permission_combine_n\\(Args&& \\.\\.\\.\\) .with Parent = .anonymous.::Whole. Args = \\{Permission<.anonymous.::Half, "
  "manifest.foundation::permissions::detail::combine_n_manifest::distinct. evaluates to false")

# ── The share, the guard and the pool ─────────────────────────────────

# A share proof carries a brand, and a brand with a data member is
# refused by the emptiness check in the class body.
foundation_neg_compile_test(neg_shared_permission_brand_not_empty
  "static assertion failed: SharedPermission<Tag, Brand>: Brand must be an empty class type"
  "is_empty_v<B> \\[with B = <unnamed>::StatefulBrand\\]. evaluated to .false.")
# The token form of the share compares no row in its fit concept, so the
# two checks in its body are the only ones that refuse a row.
foundation_neg_compile_test(neg_permission_share_row_undeclared
  "static assertion failed: mint_permission_share: the tag declares no effect row"
  "mint_permission_share\\(Args&& \\.\\.\\.\\) .with Args = \\{Permission<.anonymous.::RowlessRegion, "
  "foundation::permissions::has_permission_row\\(\\^\\^Tag\\). evaluates to false")
foundation_neg_compile_test(neg_permission_share_without_ctx_refuses_row
  "static assertion failed: mint_permission_share\\(Permission<Tag>&&\\) without Ctx is only valid"
  "mint_permission_share\\(Args&& \\.\\.\\.\\) .with Args = \\{Permission<.anonymous.::NeedsIo, "
  "foundation::permissions::permission_row_empty\\(\\^\\^Tag\\)\\). evaluates to false")
# A token minted from a guard that dies at the end of the statement
# proves a share that is gone.  Only the deleted const&& twin refuses it.
foundation_neg_compile_test(neg_share_token_from_temporary_guard
  "use of deleted function .constexpr foundation::permissions::SharedPermission<Tag, Brand> foundation::permissions::SharedPermissionGuard<Tag, Brand>::token\\(\\) const &&"
  "a share proof minted from a temporary guard outlives the share")
# The pool's context check refuses a lend and an upgrade under a
# context that does not admit the tag's row, and the checks in their
# bodies refuse an effectful tag when no context is passed.
foundation_neg_compile_test(neg_share_pool_lend_ctx_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::lend\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "required for the satisfaction of .PoolCtx<Tag, CtxT>. \\[with Tag = <unnamed>::NeedsIo")
foundation_neg_compile_test(neg_share_pool_upgrade_ctx_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::try_upgrade\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "required for the satisfaction of .PoolCtx<Tag, CtxT>. \\[with Tag = <unnamed>::NeedsIo")
# The outcome of a lend and of an upgrade reads the schedule, so a context
# that admits the row of the tag and holds no Nondet fits no pool operation.
foundation_neg_compile_test(neg_share_pool_lend_ctx_without_nondet
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::lend\\(const .anonymous.::CompileCtx&\\)."
  "required for the satisfaction of .PoolCtx<Tag, CtxT>. \\[with Tag = <unnamed>::NeedsIo; CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
foundation_neg_compile_test(neg_share_pool_upgrade_ctx_without_nondet
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::try_upgrade\\(const .anonymous.::CompileCtx&\\)."
  "required for the satisfaction of .PoolCtx<Tag, CtxT>. \\[with Tag = <unnamed>::NeedsIo; CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
# A lend and an upgrade take a context, for a tag with effects and for a
# pure tag.  A pure tag also takes the bare tag of Nondet, and a tag with a
# row refuses that form.
foundation_neg_compile_test(neg_share_pool_lend_without_ctx_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::lend\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_share_pool_upgrade_without_ctx_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::try_upgrade\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_share_pool_lend_without_ctx_pure_tag
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::Pure, .*>::lend\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_share_pool_upgrade_without_ctx_pure_tag
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::Pure, .*>::try_upgrade\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_share_pool_lend_nondet_tag_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::lend\\(foundation::effects::cap::Nondet&?\\)."
  "::lend\\(foundation::effects::cap::Nondet\\) requires +permission_row_empty")
foundation_neg_compile_test(neg_share_pool_upgrade_nondet_tag_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::try_upgrade\\(foundation::effects::cap::Nondet&?\\)."
  "::try_upgrade\\(foundation::effects::cap::Nondet\\) requires +permission_row_empty")
# The claim at rest takes no context, so only a tag with an empty row has it.
foundation_neg_compile_test(neg_share_pool_claim_at_rest_refuses_row
  "no matching function for call to .foundation::permissions::SharedPermissionPool<.anonymous.::NeedsIo, .*>::claim_exclusive_at_rest\\(\\)."
  "constraints not satisfied")
# The check of a statement of synchronized{} reads the doors of the class: a
# door with no proof, a mutable plain member, a token of an unrelated class, a
# LoanKey, a template door with no proof, a template door that the probe body
# cannot fill, and a static door that writes the object each refuse.
foundation_neg_compile_test(neg_synchronized_door_without_proof
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_mutable_plain_member
  "a private member of it is mutable, but two threads cannot write the member"
  "failed: .anonymous.::Counter"
  "Counter::count_")
# A plain private part with plain state deeper down, and a one-field class
# with no thread proof, which is no cell of one proven value, each refuse.
foundation_neg_compile_test(neg_synchronized_owning_sum_in_plain_part
  "a plain private part of it holds a mutable member that two threads cannot write"
  "failed: .anonymous.::HeldOnce"
  "failed: .anonymous.::HeldOnce::held_"
  "failed: foundation::core::detail::OptionSlot<.anonymous.::Held, foundation::core::detail::OptionForm::owning>")
foundation_neg_compile_test(neg_synchronized_mutable_word_in_plain_part
  "a plain private part of it holds a mutable member that two threads cannot write"
  "failed: .anonymous.::CachedOnce"
  "failed: .anonymous.::CachedOnce::holder_"
  "failed: .anonymous.::Cached")
# An object that CRUCIBLE_PROCESS_WIDE marks, the object that a marked
# function gives, and the object behind a marked Immortal each refuse an
# owning sum by value.
foundation_neg_compile_test(neg_process_wide_owning_sum
  "static assertion failed"
  "a marked object holds an owning sum by value")
foundation_neg_compile_test(neg_process_wide_holder_of_owning_sum
  "static assertion failed"
  "a marked function gives an object that holds an owning sum by value")
foundation_neg_compile_test(neg_process_wide_immortal_of_owning_sum
  "static assertion failed"
  "a marked object holds an owning sum behind an Immortal")
foundation_neg_compile_test(neg_synchronized_ring_cell_of_unsendable
  "a plain private part of it holds a mutable member that two threads cannot write"
  "failed: .anonymous.::LocalRing"
  "failed: .anonymous.::LocalRing::cells_"
  "failed: foundation::core::RingCells<.anonymous.::LocalWord, 4>")
foundation_neg_compile_test(neg_synchronized_door_unrelated_thread_token
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::bump\\(.anonymous.::UnrelatedKey&\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_door_loan_key
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::bump\\(foundation::core::LoanKey<.anonymous.::CounterBrand>&\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_template_door_without_proof
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::visit\\(Body&&\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_template_door_unreadable
  "has no specialization for the probe body"
  "failed: .anonymous.::Counter"
  "Counter::set\\(Value\\)")
# A deleted member template is unreadable, so the check fails closed and names
# the route of a deleted overload that is no template.
foundation_neg_compile_test(neg_synchronized_deleted_template_door
  "has no specialization for the probe body"
  "write its deleted form as a deleted overload"
  "failed: .anonymous.::Counter"
  "Counter::drain\\(Body&&\\)")
# A nested class template counts through its instance for the probe brand, and
# a template with no instance for a probe fails closed.
foundation_neg_compile_test(neg_synchronized_nested_template_door
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle<Scope>::bump\\(\\) \\[with Scope = foundation::transfer::detail::door_probe_brand\\]"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_template_unreadable
  "and a nested class template of it has no specialization for the probe brand"
  "failed: .anonymous.::Counter"
  "template<int Lane> class .anonymous.::Counter::Handle")
# A door of a nested class that can write a synchronized class takes a proof
# of the class, or its class holds one by value: the guard of another tag, a
# token by reference, a const door and a public constructor each refuse.
foundation_neg_compile_test(neg_synchronized_nested_guard_of_another_tag
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_token_by_reference
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_door
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\) const"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_constructor
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::Handle\\(.anonymous.::Counter&\\)"
  "Counter::count_")
# Many holders hold a share at one time, so a share proves no door: as a
# parameter of a door and as a member of a nested class (the share).
foundation_neg_compile_test(neg_synchronized_door_takes_a_share
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::add_shared\\(foundation::permissions::SharedPermissionGuard<Region, CounterBrand>&\\)"
  "Counter::count_")
# A door template of a context reads as its specialization for a probe
# context, and a context proves no door (the probe of a context door).
foundation_neg_compile_test(neg_synchronized_context_door_writes_plain
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "CtxOwnsCapability<Ctx, foundation::effects::Effect::Div> void .anonymous.::Counter::add\\(const Ctx&\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_holds_a_share
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_deep_borrow
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::levels_")
foundation_neg_compile_test(neg_synchronized_nested_part_reference
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
# An array hides no writer: the check looks into an array of pointers to the class, and into
# an array of pointers to a plain part of it.
foundation_neg_compile_test(neg_synchronized_nested_array_of_owners
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_array_of_plain_borrows
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
# A const hides no writer: it holds for the bytes of its object, and not for what a pointer or
# a borrow in them names.
foundation_neg_compile_test(neg_synchronized_nested_const_pointer_to_owner
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_pointer_to_plain
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_borrow_of_owner
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_object_with_borrow
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_parameter
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(const foundation::core::Ref<"
  "Counter::count_")
# The const of an object does not hold for a mutable member, and a class that the unit only
# declares can hold one.
foundation_neg_compile_test(neg_synchronized_nested_mutable_member_of_const
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_mutable_owner_of_const
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(const .anonymous.::HoldsCounter"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_const_declared_class
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(\\)"
  "Counter::count_")
foundation_neg_compile_test(neg_synchronized_nested_declared_parameter
  "and a door of a nested class of it can write the class"
  "failed: .anonymous.::Counter"
  "Counter::Handle::bump\\(const .anonymous.::DefinedElsewhere"
  "Counter::count_")
# The cell of an owner names its writer in its type, so a proof of another
# owner of the same role does not store.
foundation_neg_compile_test(neg_atomic_owner_cell_proof_of_another_owner
  "cannot convert .foundation::SoleWriterProof<.anonymous.::OtherOwner, .anonymous.::Role>. to"
  "Atomic<long unsigned int, foundation::SoleWriterProof<.anonymous.::Owner, .anonymous.::Role> >::proof_type&")
# The cell of one filler names its filler in its type, so a proof of another
# owner does not fill, and no taker stores.
foundation_neg_compile_test(neg_atomic_filler_cell_proof_of_another_owner
  "cannot convert .foundation::SoleWriterProof<.anonymous.::OtherOwner, .anonymous.::Role>. to"
  "Atomic<.anonymous.::Slot, foundation::core::SoleFiller<.anonymous.::Owner, .anonymous.::Role> >::proof_type&")
foundation_neg_compile_test(neg_atomic_filler_cell_store
  "has no member named .store_release."
  "neg_atomic_filler_cell_store\\.cpp:33:")
foundation_neg_compile_test(neg_synchronized_static_door_without_proof
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "static void .anonymous.::Counter::reset\\(.anonymous.::Counter&\\)"
  "Counter::count_")
# The deposit takes only a lease of the pool, so a second root of one call
# site has no door into the pool.
foundation_neg_compile_test(neg_share_pool_deposit_of_a_second_root
  "cannot convert .foundation::permissions::Permission<.anonymous.::Region, .*>. to"
  "foundation::permissions::ExclusiveLease<.anonymous.::Region, .*>&&")
# A second name of a lease reaches the deposit after the deposit of the first
# name: a Ref of the lease, and a reference that a call gives.  The loan check
# of the plugin refuses each use after the move of the owner.
foundation_neg_compile_test(neg_share_pool_deposit_through_a_ref_after_a_move
  "neg_share_pool_deposit_through_a_ref_after_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of lease in alias"
  "after a move of lease")
foundation_neg_compile_test(neg_share_pool_deposit_through_a_returned_reference_after_a_move
  "neg_share_pool_deposit_through_a_returned_reference_after_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of lease in alias"
  "after a move of lease")
# with_shared_read lends from an lvalue pool only, in its value form and
# in its void form.
foundation_neg_compile_test(neg_shared_read_of_a_temporary_pool
  "no matching function for call to .with_shared_read\\("
  "required for the satisfaction of .WithSharedReadArgs<Args \\.\\.\\.>. \\[with Args = \\{const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Nondet> >&, foundation::permissions::SharedPermissionPool<<unnamed>::Region")
foundation_neg_compile_test(neg_shared_read_of_a_temporary_pool_void_body
  "no matching function for call to .with_shared_read\\("
  "required for the satisfaction of .WithSharedReadArgs<Args \\.\\.\\.>. \\[with Args = \\{const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Nondet> >&, foundation::permissions::SharedPermissionPool<<unnamed>::Region")
# with_shared_read calls its body with no consume, and lends the share for
# the time of the call: a body that holds a linear value by value, and a body
# that stores a borrow outside the call, bind to the deleted twins.
foundation_neg_compile_test(neg_shared_read_body_holds_a_linear_value
  "use of deleted function .void foundation::permissions::with_shared_read\\("
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_shared_read_body_stores_a_borrow
  "use of deleted function .void foundation::permissions::with_shared_read\\("
  "a body of a frame door stores no borrow outside the frame")

# A pool that still parks its exclusive refuses a second deposit, and a pool
# that lends a share refuses a deposit.  Each attack runs in a child
# process through expect_dies of the Check family, so the test links fixy.
# The test passes only on the violated condition.
foundation_test(test_share_pool_double_deposit_aborts)
target_link_libraries(test_share_pool_double_deposit_aborts PRIVATE fixy)

# The same two refusals in a unit with the ignore semantic.  There a
# precondition is only an assumption, so the checks of the pool are fatal
# invariants.
foundation_test(test_share_pool_deposit_under_ignore test_share_pool_double_deposit_aborts.cpp)
target_link_libraries(test_share_pool_deposit_under_ignore PRIVATE fixy)
crucible_contract_ignore_target(test_share_pool_deposit_under_ignore)

# A pool refuses a lease that a door already took, through a callee and
# through a try_ function, which the rule use-after-move does not see, and
# the lease of an ended pool.  Each attack runs in a child process through
# expect_dies of the Check family, so the test links fixy.
foundation_test(test_share_pool_spent_lease_aborts)
target_link_libraries(test_share_pool_spent_lease_aborts PRIVATE fixy)

# The claim of the exclusive of a pool at rest ends the process while a share
# or the lease is out, and gives the exclusive of an idle pool.  Each attack
# runs in a child process through expect_dies of the Check family, so the
# test links fixy.
foundation_test(test_share_pool_claim_at_rest)
target_link_libraries(test_share_pool_claim_at_rest PRIVATE fixy)

# The reader indicator of a pool: a guard that ends on another thread than
# its lend, a refused lend that gives its count back, the shares of 8 threads
# that block the upgrade, and readers and a writer that race over plain words
# that the pool guards.  The tsan preset reads the race with no suppression.
foundation_test(test_share_pool_reader_slots)
target_link_libraries(test_share_pool_reader_slots PRIVATE fixy)

# ── The row-mismatch message builder ──────────────────────────────────
#
# The static_assert message a mint hands the compiler when a row is not
# admitted: the site, the caller's row, the row the callee requires and
# the offending atoms, built at compile time.  The first case reads the
# message from a running program.
foundation_test(test_row_mismatch)

# A type that is not a diagnostic tag in the tag slot reaches the routed
# static_assert, whose wording is the header's.  The second regex is the
# instantiation as the compiler spells it, with the boolean the primary
# template dispatched on, which the fixture source does not contain.
foundation_neg_compile_test(neg_row_mismatch_tag_not_a_tag
  "static assertion failed: foundation::diag \\[RowMismatchTag_NonTag\\]"
  "row_message_check<int, some_function, int, float, double, false>"
  "is_diagnostic_class_v<int>. evaluates to false")

# mint_diagnostic admits a class that derives from tag_base and is not
# tag_base itself.  A class without the lineage and the root tag_base are
# the two ways to miss.  The second regex names the refused constraint.
foundation_neg_compile_test(neg_diag_mint_diagnostic_refuses_a_class_without_the_tag_base
  "no matching function for call to .mint_diagnostic<LooksLikeADiagnosticTag>\\(\\)."
  "the expression .is_diagnostic_class_v<Tag> \\[with Tag = LooksLikeADiagnosticTag\\]. evaluated to .false.")
foundation_neg_compile_test(neg_diag_mint_diagnostic_refuses_the_tag_base_itself
  "no matching function for call to .mint_diagnostic<foundation::diag::tag_base>\\(\\)."
  "the expression .is_diagnostic_class_v<Tag> \\[with Tag = foundation::diag::tag_base\\]. evaluated to .false.")
# CRUCIBLE_DIAG_ASSERT names its tag through an enumerator of Category, the
# closed set of the catalog, so a tag class outside the catalog does not
# compile, also when the condition holds.
foundation_neg_compile_test(neg_diag_assert_refuses_a_tag_outside_the_catalog
  ".LooksLikeACatalogTag. is not a member of .foundation::diag::Category."
  "neg_diag_assert_refuses_a_tag_outside_the_catalog\\.cpp:15:[0-9]+: error:")

# A tag accessor over a plain type, and category_of_v over a tag that the
# closed Catalog does not hold, each reach a static_assert in the header.
# The second regex names the instantiation the compiler refused.
foundation_neg_compile_test(neg_diag_accessor_refuses_a_non_tag
  "static assertion failed: foundation::diag \\[DiagnosticAccessor_NonTag\\]"
  "required from .constexpr const foundation::core::TextView foundation::diag::diagnostic_name_v<int>.")
foundation_neg_compile_test(neg_diag_category_of_refuses_an_unregistered_tag
  "static assertion failed: category_of_v<Tag>: Tag is not registered in the foundation Catalog"
  "In instantiation of .struct foundation::diag::detail::category_of_impl<\\{anonymous\\}::user_local_tag>.")
# An insight field of a tag is a TextView.  A field of another text type,
# here a FixedText, stops the build at the reader with the name of the field,
# so no reader gives the prose of such a tag as empty.
foundation_neg_compile_test(neg_diag_insight_field_of_another_type
  "static assertion failed: foundation::diag \\[InsightField_NotText\\]: the field why_this_matters of a tag"
  "In instantiation of .consteval foundation::core::TextView foundation::diag::detail::why_this_matters_of_\\(\\) \\[with Tag = \\{anonymous\\}::text_of_another_type_tag\\].")

# ── The row hash, as one fold ─────────────────────────────────────────
#
# The half of the cache key that separates one effect regime from
# another.  One specialisation over Graded covers each wrapper, because
# a wrapper in this tree is a spelling over Graded.
#
# Almost everything that the header owes a consumer is a constant, so
# the test is mostly static assertions.  Two cases are not constants,
# and a header cannot check them on its own: the folded values reach a
# running program.
#
# The wire-format literals in that file are the published on-the-wire
# contract.  The test fails when the fold moves a row that a peer
# already holds in its cache.
foundation_test(test_row_hash)

# Legal C++ that tries to give two types one stable id.  An attack that
# still succeeds is a row of the shrink-only ledger in the file.
foundation_test(test_identity_attacks)
# Two translation units each build a class local to f<UnitLocal>, where
# UnitLocal has internal linkage.  The two classes print one name and
# hold two numbers, so a stable id refuses each of them.
foundation_test(test_stable_id_function_local
  test_stable_id_function_local.cpp
  test_stable_id_function_local_second_unit.cpp)

# Each host owner is defined beside its key, so a second definition is a
# redefinition, and the foreground key is private to the producer claim.
# Only the brand of a claim builds it, and the context of one brand
# passes no gate of another, nor the gate that asks for no brand.  A
# branded context, like the unbranded one, is not built from a byte or
# over a buffer.  The second thread of a probe runs on the thread door of
# fixy.
foundation_test(test_host_owner_attacks)
target_link_libraries(test_host_owner_attacks PRIVATE fixy)
# A producer claim that one shared object wins and a second shared object
# destroys, as the PyTorch vessel does with a Vigil.  Under -fvisibility=hidden
# each shared object holds its own record of a brand, so the destructor must
# leave the record that the win entered.
foreach(_claim_library producer_claim_winner producer_claim_owner)
  add_library(test_${_claim_library} SHARED ${_claim_library}.cpp)
  target_link_libraries(test_${_claim_library} PRIVATE foundation)
endforeach()
# Each door of a producer claim calls the closure of the owner one time, on the thread of the
# claim and while that thread holds it.
foundation_test(test_producer_claim_calls)
target_link_libraries(test_producer_claim_calls PRIVATE fixy)
foundation_test(test_producer_claim_across_libraries)
target_link_libraries(test_producer_claim_across_libraries PRIVATE
  test_producer_claim_winner test_producer_claim_owner fixy)
foundation_neg_compile_test(neg_host_owner_defined_again
  "redefinition of .struct foundation::effects::host::ForegroundOwner."
  "neg_host_owner_defined_again.cpp:9")
foundation_neg_compile_test(neg_host_background_owner_defined_again
  "redefinition of .struct foundation::effects::host::BackgroundOwner."
  "neg_host_background_owner_defined_again.cpp:9")
foundation_neg_compile_test(neg_host_owner_key_private
  "is private within this context"
  "foundation::effects::host::ForegroundOwner::key\\(\\)")
# The init owner is the one production door of the init context.  No
# second definition of it compiles, no translation unit builds the init
# key for a door of its own, and no free function opens the door.
foundation_neg_compile_test(neg_host_init_owner_defined_again
  "redefinition of .struct foundation::effects::host::InitOwner."
  "neg_host_init_owner_defined_again.cpp:9")
foundation_neg_compile_test(neg_init_door_forged_outside_owner
  "is private within this context"
  "foundation::effects::detail::ctx_mint::init_key::init_key\\(\\)")
foundation_neg_compile_test(neg_init_door_without_owner
  "is not a member of .foundation::effects."
  ".mint_init_context.")
# The background owner is the one production door of the background
# context, on the same terms: no translation unit builds the background
# key for a door of its own, and no free function opens the door.
foundation_neg_compile_test(neg_bg_door_forged_outside_owner
  "is private within this context"
  "foundation::effects::detail::ctx_mint::bg_key::bg_key\\(\\)")
foundation_neg_compile_test(neg_bg_door_without_owner
  "is not a member of .foundation::effects."
  ".mint_background_context.")
foundation_neg_compile_test(neg_producer_claim_default_built
  "is private within this context"
  "ProducerClaim<Brand>::ProducerClaim\\(\\) .with Brand = .anonymous.::Brand")
# The two doors of a claim with a closure refuse a closure that holds a linear value.
foundation_neg_compile_test(neg_producer_claim_try_body_holds_linear
  "use of deleted function .void foundation::effects::host::ProducerClaim<Brand>::try_claim\\(OnClaim\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_producer_claim_release_body_holds_linear
  "use of deleted function .void foundation::effects::host::ProducerClaim<Brand>::release_claim\\(OnRelease\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_producer_claim_mint_body_holds_linear
  "use of deleted function .void foundation::effects::host::ProducerClaim<Brand>::mint_producer_context\\(OnClaim\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# The door of the proof of the one writer is private to the brand of the claim.
foundation_neg_compile_test(neg_producer_claim_proof_outside_brand
  "is private within this context"
  "ProducerClaim<Brand>::prove_sole_writer\\(.*\\) const .with Role = neg_fixture::WriterRole. Brand = neg_fixture::Brand.")
foundation_neg_compile_test(neg_producer_claim_outside_brand
  "is private within this context"
  "ProducerClaim<Brand>::ProducerClaim\\(\\) .with Brand = .anonymous.::Brand"
  "neg_producer_claim_outside_brand.cpp:10")
# A claim keys its brand in the process-wide registry by the stable id of
# the brand, so a brand with no stable identity is refused where it mints.
foundation_neg_compile_test(neg_producer_claim_brand_internal_linkage
  "a stable id refuses the type [^,]*Hidden>?, because its part .anonymous.::Hidden has internal linkage"
  "In instantiation of .constexpr const foundation::os::RegistryIds foundation::effects::host::ProducerClaim<.anonymous.::Hidden>::brand_key_."
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_producer_claim_brand_in_closure
  "because its part main\\(\\)::<lambda\\(\\)>::InClosure is declared in a function body"
  "In instantiation of .constexpr const foundation::os::RegistryIds foundation::effects::host::ProducerClaim<main\\(\\)::<lambda\\(\\)>::InClosure>::brand_key_."
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_branded_ctx_other_brand
  "invalid initialization of reference"
  "ctx_cap::BrandedFg<other_brand_probe::Stranger>")
foundation_neg_compile_test(neg_branded_ctx_to_unbranded_gate
  "invalid initialization of reference"
  "ctx_cap::BrandedFg<unbranded_gate_probe::SelfDeclared>")
foundation_neg_compile_test(neg_branded_foreground_ctx_bit_cast
  "no matching function for call to .bit_cast<foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<"
  "is_trivially_copyable_v<_To> .with _To = foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<")
foundation_neg_compile_test(neg_branded_foreground_ctx_start_as_array
  "no matching function for call to .start_as_array<foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<")
foundation_neg_compile_test(neg_branded_ctx_lambda_capture_copy
  "use of deleted function .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Brand>, foundation::effects::Row<> >::Ctx.const foundation::effects::Ctx<"
  "use of deleted function .foundation::effects::ctx_cap::BrandedFg<Brand>::BrandedFg.const foundation::effects::ctx_cap::BrandedFg<Brand>&. .with Brand = .anonymous.::Brand..: a copy of a branded source can go to a thread that holds no claim")
foundation_neg_compile_test(neg_branded_ctx_jthread_argument
  "no matching function for call to .std::tuple<void .{4}const foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Brand>, foundation::effects::Row<> >&. noexcept, foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Brand>, foundation::effects::Row<> > >::tuple"
  "neg_branded_ctx_jthread_argument.cpp:25:[0-9]+: +required from here")

# A stable id refuses a template argument that names an object by address
# or by reference, a class value that holds an address, and a reflection
# of an entity with internal linkage.
foundation_neg_compile_test(neg_stable_id_refuses_an_object_address
  "a stable id refuses the type"
  "names an object by its address or by a reference"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_stable_id_refuses_an_address_inside_a_class_value
  "a stable id refuses the type"
  "cannot be read back to a declared name"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_stable_id_refuses_a_reflection_of_an_internal_entity
  "a stable id refuses the type"
  "has internal linkage"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# A class that a function body declares prints the name of its function,
# so two local classes of one name in one function print one name.
foundation_neg_compile_test(neg_stable_id_refuses_a_function_local_class
  "a stable id refuses the type main\\(\\)::Local"
  "because its part main\\(\\)::Local is declared in a function body"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# A NaN prints without its payload and a union value without its active
# member, so two different values print one text.
foundation_neg_compile_test(neg_stable_id_refuses_a_nan_value
  "a stable id refuses the type"
  "prints a text that a different value also prints"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_stable_id_refuses_a_union_value
  "a stable id refuses the type"
  "prints a text that a different value also prints"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The gate calls the identity walk itself, so a translation unit cannot
# put a verdict of no fault in front of the walk for a closure type.
foundation_neg_compile_test(neg_stable_identity_verdict_forged
  "expected initializer before .<. token"
  "neg_stable_identity_verdict_forged\\.cpp:22:[0-9]+: error:")
# Each stable id is a function that is not a template, and the identity
# walk reads the function of a pointer through an alias template.  A unit
# has no template to specialize there, so no unit can forge an id.
foundation_neg_compile_test(neg_stable_type_id_specialized
  "expected initializer before .<. token"
  "neg_stable_type_id_specialized\\.cpp:19:[0-9]+: error:")
# The canonical identity of a lattice is a function at namespace scope that
# is not a template, and a type states a second identity only in its own
# definition.  A class specialization of its name does not compile, so no
# unit merges two cache slots.
foundation_neg_compile_test(neg_lattice_canonical_id_specialized
  ".lattice_canonical_id. is not a class template"
  "neg_lattice_canonical_id_specialized\\.cpp:21:[0-9]+: error:")

# The identity of a type is cached in a cell that only its build makes.  A
# specialization of canonical_id_cell_of can hold the cell of another
# type, and the read refuses that cell.
foundation_neg_compile_test(neg_canonical_id_cell_of_another_type
  "call to non-.constexpr. function .void foundation::diag::detail::a_canonical_id_cell_stands_for_another_type\\(\\)."
  "neg_canonical_id_cell_of_another_type\\.cpp:27:[0-9]+: error: non-constant condition for static assertion")

# The class of a pointer to member comes from the return type of a
# deduction that is a member of a class.  The variable spelling of the old
# answer does not exist, and an explicit specialization of the deduction
# keeps the return type of the template, so no unit gives a pointer to a
# member of one class the class of another.
foundation_neg_compile_test(neg_member_pointer_class_v_specialized
  "expected initializer before .<. token"
  "neg_member_pointer_class_v_specialized\\.cpp:23:[0-9]+: error:")
foundation_neg_compile_test(neg_member_pointer_class_deduction_specialized
  "template-id .class_of<int, forged_member::Forged>. for .forged_member::Honest\\* foundation::reflect::detail::member_pointer_parts_::class_of\\(int forged_member::Forged::\\*\\). does not match any template declaration"
  "neg_member_pointer_class_deduction_specialized\\.cpp:19:[0-9]+: error:")
foundation_neg_compile_test(neg_stable_identity_function_reader_specialized
  "expected initializer before .<. token"
  "neg_stable_identity_function_reader_specialized\\.cpp:21:[0-9]+: error:")
foundation_neg_compile_test(neg_stable_function_name_id_specialized
  "expected initializer before .<. token"
  "neg_stable_function_name_id_specialized\\.cpp:18:[0-9]+: error:")
# Only function_key makes a key, so a holder that pairs one function with
# a pointer to a different function is refused.
foundation_neg_compile_test(neg_stable_function_name_id_of_a_forged_holder
  "constexpr message: foundation::reflect: a function id takes the reflection of a function key"
  "neg_stable_function_name_id_of_a_forged_holder\\.cpp:21:[0-9]+: +in .constexpr. expansion of"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# refuse_at_compile_time of foundation/reflect/Refusal.h ends a constant
# evaluation, and the compiler prints its text as an error and the name of the
# culprit as a note.  The second fixture compiles with exceptions and RTTI, as
# a vessel unit does, and it gets the same message, so each header of the base
# has one form on both sides.
foundation_neg_compile_test(neg_reflect_refusal_prints_its_text
  "error: constexpr message: the fixture takes a namespace$"
  "note: constexpr message: NotANamespace$"
  "neg_reflect_refusal_prints_its_text\\.cpp:20:[0-9]+: error: non-constant condition for static assertion"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_reflect_refusal_with_exceptions
  "error: constexpr message: the fixture takes a namespace$"
  "note: constexpr message: NotANamespace$"
  "neg_reflect_refusal_with_exceptions\\.cpp:25:[0-9]+: error: non-constant condition for static assertion"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
set_property(TEST neg_reflect_refusal_with_exceptions APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fexceptions -frtti")

# ── The owned buffers ─────────────────────────────────────────────────
#
# A table starts the lifetime of its slots through the checked start, so a
# proof slot is refused, and a copy, which would free one allocation twice,
# is deleted.  The second regex of each fixture is the constraint or the
# deletion as the compiler spells it, which the fixture source does not
# contain.
foundation_test(test_swiss_table_buffer)

# The same Swiss table test under the ignore semantic, where no contract
# clause checks anything.  The capacity check and the size check are plain
# code, so each still aborts.
foundation_test(test_swiss_table_buffer_ignore test_swiss_table_buffer.cpp)
crucible_contract_ignore_target(test_swiss_table_buffer_ignore)

foundation_neg_compile_test(neg_swiss_table_buffer_proof_slot
  "template constraint failure for .template<class SlotPtr, class Place>  requires .SwissTableSlot<SlotPtr>. && .OwnerPlace<Place>. class foundation::SwissTableBuffer."
  "required for the satisfaction of .ImplicitLifetimeThroughout<SlotPtr>. .with SlotPtr = <unnamed>::HoldsToken\\]")
foundation_neg_compile_test(neg_swiss_table_buffer_overaligned_slot
  "template constraint failure for .template<class SlotPtr, class Place>  requires .SwissTableSlot<SlotPtr>. && .OwnerPlace<Place>. class foundation::SwissTableBuffer."
  "the expression .alignof \\(SlotPtr\\) <= foundation::swiss_table_group_width \\[with SlotPtr = <unnamed>::WideSlot\\]. evaluated to .false.")
foundation_neg_compile_test(neg_swiss_table_buffer_slot_names_no_zero
  "template constraint failure for .template<class SlotPtr, class Place>  requires .SwissTableSlot<SlotPtr>. && .OwnerPlace<Place>. class foundation::SwissTableBuffer."
  "required for the satisfaction of .ZeroBytesAreASlot<SlotPtr>. .with SlotPtr = <unnamed>::Weekday")
foundation_neg_compile_test(neg_swiss_table_buffer_copied
  "use of deleted function .foundation::SwissTableBuffer<SlotPtr, Place>::SwissTableBuffer\\(const foundation::SwissTableBuffer<SlotPtr, Place>&\\) \\[with SlotPtr = const int\\*; Place = foundation::core::Alloc\\]."
  "SwissTableBuffer is move-only")
foundation_neg_compile_test(neg_swiss_table_buffer_view_of_temporary
  "use of deleted function .void foundation::SwissTableBuffer<SlotPtr, Place>::slots\\(\\) && \\[with SlotPtr = const int\\*; Place = foundation::core::Alloc\\]."
  "a view of a temporary SwissTableBuffer points into storage that the full expression frees")
# A table takes its storage with the token of its place, so a call with the
# capacity alone finds no function.
foundation_neg_compile_test(neg_swiss_table_buffer_without_token
  "no matching function for call to .foundation::SwissTableBuffer<const int\\*>::allocate\\(int\\)."
  "candidate expects 2 arguments, 1 provided")

# A block of bytes at an alignment of the run: the mint takes the
# allocation capability and no other tag, and a View of a block that a
# full expression gives back is deleted.
foundation_test(test_aligned_bytes)
# A block has no public default constructor, so a caller holds an empty block
# only after a move.  The one constructor of the empty value takes the key of
# the emptied niche.
foundation_neg_compile_test(neg_aligned_bytes_default_construction
  "neg_aligned_bytes_default_construction\\.cpp:8:[0-9]+: error: no matching function for call to .foundation::AlignedBytes<64>::AlignedBytes\\(<brace-enclosed initializer list>\\)."
  "candidate [0-9]+: .constexpr foundation::AlignedBytes<Align, Place>::AlignedBytes\\(const foundation::core::emptied_key<foundation::AlignedBytes<Align, Place> >&\\)")
foundation_neg_compile_test(neg_aligned_bytes_without_allocation_marker
  "no matching function for call to .mint_aligned_bytes\\(foundation::effects::cap::IO, foundation::alloc::SlotCount<unsigned char, 8>\\)."
  "required for the satisfaction of .CanMintAlignedBytes<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_foreign_block_without_allocation_marker
  "no matching function for call to .try_mint_foreign_block\\(foundation::effects::cap::IO, foundation::alloc::SlotCount<unsigned char, 64>\\)."
  "required for the satisfaction of .CanMintForeignBlock<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_foreign_block_of_a_raw_count
  "no matching function for call to .try_mint_foreign_block\\(foundation::core::Alloc, std::size_t\\)."
  "cannot convert .100. \\(type .std::size_t. \\{aka .long unsigned int.\\}\\) to type .foundation::core::ForeignBlockBytes.")
foundation_neg_compile_test(neg_aligned_bytes_view_of_temporary
  "use of deleted function .void foundation::AlignedBytes<Align, Place>::view\\(\\) && \\[with long unsigned int Align = 8; Place = foundation::core::Alloc\\]."
  "a view of a temporary AlignedBytes points into a block that the full expression gives back")
# with_mut_windows lends its ViewMuts for the call of the body only, and it
# takes the block by move, so a body opens no second frame of the block.
foundation_neg_compile_test(neg_aligned_bytes_window_view_leaves_frame
  "use of deleted function .void foundation::with_mut_windows"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_aligned_bytes_windows_of_named_block
  "use of deleted function .void foundation::with_mut_windows\\(AlignedBytes<Align, Place>&, const core::FixedArray<ByteWindow, N>&, Body&&\\)"
  "with_mut_windows takes the block into its frame and gives it back after the Result")
# The static form over a FixedArray of windows has the same gates: a body
# result that names the brand of the frame, and more windows than the check
# of overlap compares.
foundation_neg_compile_test(neg_aligned_bytes_static_window_view_leaves_frame
  "use of deleted function .void foundation::with_mut_windows"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# The bytes of a block hold values that no element wrote, so the element of a
# window holds a value for each bit pattern: a bool binds to the deleted
# overload.
foundation_neg_compile_test(neg_aligned_bytes_window_of_bool
  "use of deleted function .void foundation::with_mut_windows"
  "the element of a window holds a value for each bit pattern")
foundation_neg_compile_test(neg_aligned_bytes_static_windows_too_many
  "use of deleted function .void foundation::with_mut_windows"
  "with_mut_windows takes at most max_block_windows windows")
# The door of the windows of a ViewMut takes the ViewMut by move, and no view of a
# window leaves its frame.
foundation_neg_compile_test(neg_view_mut_windows_of_named_bytes
  "use of deleted function .void foundation::with_mut_windows\\(core::ViewMut<unsigned char, Outer, Extent>&, "
  "with_mut_windows takes the ViewMut into its frame, so the bytes keep one writer")
foundation_neg_compile_test(neg_view_mut_windows_view_leaves_frame
  "use of deleted function .void foundation::with_mut_windows\\(core::ViewMut<unsigned char, Outer, Extent>&&, "
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# A keyed block holds its own key (the holder key of
# foundation/core/KeyedMint.h), and the gate of its window doors refuses a body
# that reaches the block: a body that moves the block or opens a second frame
# of its windows.  The maker of a keyed block takes the block only by move.  A
# keyed block takes no assignment, so no code ends its bytes under a frame.
foundation_neg_compile_test(neg_core_keyed_bytes_moved_in_its_frame
  "use of deleted function .void foundation::KeyedBytes<Brand, Align, Place>::with_mut_windows\\(const foundation::core::FixedArray<foundation::ByteWindow, N>&, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_windows_nested
  "use of deleted function .void foundation::KeyedBytes<Brand, Align, Place>::with_mut_windows\\(const foundation::core::FixedArray<foundation::ByteWindow, N>&, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_bytes_assigned
  "use of deleted function .foundation::KeyedBytes<.*>& foundation::KeyedBytes<.*>::operator=\\(foundation::KeyedBytes<.*>&&\\)."
  "a holder does not move, so a body of a door finds no second holder of its storage")
foundation_neg_compile_test(neg_core_keyed_bytes_owner_named_block
  "no matching function for call to .mint_keyed\\(const foundation::KeyedBytesOwner&, foundation::AlignedBytes<64, foundation::core::Alloc>&\\)."
  "keyed_bytes_owner takes the block into the keyed block: pass std::move\\(block\\)")
# No number converts to a ByteCount or to an Alignment, so the doors of a
# Layout refuse two bare numbers, a swapped pair, and a count of elements.  A
# type that is only declared has no layout.
foundation_neg_compile_test(neg_layout_from_two_integers
  "could not convert .16. from .int. to .foundation::core::ByteCount."
  "explicit conversion function was not considered")
foundation_neg_compile_test(neg_layout_swapped_with_alignment
  "could not convert .foundation::core::PowerOfTwo<foundation::alloc::AlignmentTag, long unsigned int>.8.."
  "from .foundation::alloc::Alignment. .aka .foundation::core::PowerOfTwo<foundation::alloc::AlignmentTag, long unsigned int>.. to .foundation::core::ByteCount.")
foundation_neg_compile_test(neg_alignment_from_integer_literal
  "could not convert .16. from .int. to .foundation::core::ByteCount."
  "explicit conversion function was not considered")
foundation_neg_compile_test(neg_alignment_from_element_count
  "could not convert .foundation::core::Quantity<foundation::core::unit::Element, long unsigned int>.16.."
  "to .Quantity<foundation::core::unit::Byte,\\[...\\]>.")
foundation_neg_compile_test(neg_layout_of_incomplete_type
  "no matching function for call to .foundation::alloc::Layout::of<Opaque>\\(\\)."
  "required for the satisfaction of .LayoutType<T>. \\[with T = Opaque\\]")
# The two constant doors of a Layout state the facts of a layout in their
# constraints: no object, no byte, and storage past kMaxBlockBytes do not
# compile.
foundation_neg_compile_test(neg_layout_constant_array_of_no_object
  "no matching function for call to .foundation::alloc::Layout::of_array<uint64_t, 0>\\(\\)."
  "the expression .Count >= 1 \\[with Count = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_layout_constant_array_past_bound
  "no matching function for call to .foundation::alloc::Layout::of_array<uint64_t, kPastBound>\\(\\)."
  "required for the satisfaction of .ArrayLayoutShape<T, Count>. \\[with T = long unsigned int; Count = 137438953472\\]")
foundation_neg_compile_test(neg_layout_constant_bytes_of_zero
  "no matching function for call to .foundation::alloc::Layout::of_bytes<0, 8>\\(\\)."
  "required for the satisfaction of .BytesLayoutShape<Bytes, Align>. \\[with Bytes = 0; Align = 8\\]")
foundation_neg_compile_test(neg_layout_constant_bytes_past_storage
  "no matching function for call to .foundation::alloc::Layout::of_bytes<foundation::alloc::kMaxBlockBytes, 64>\\(\\)."
  "required for the satisfaction of .BytesLayoutShape<Bytes, Align>. \\[with Bytes = 1099511627776; Align = 64\\]")
# A constant alignment past 2 MiB stops the build with the text of
# check_block_alignment, at a constant layout and at a block of bytes.
foundation_neg_compile_test(neg_layout_alignment_past_a_huge_page
  "a block has an alignment of at most 2 MiB, the start of each block of more than 2 MiB"
  "neg_layout_alignment_past_a_huge_page\\.cpp:")
foundation_neg_compile_test(neg_aligned_bytes_alignment_past_a_huge_page
  "a block has an alignment of at most 2 MiB, the start of each block of more than 2 MiB"
  "neg_aligned_bytes_alignment_past_a_huge_page\\.cpp:")
# An owner of a block of a run-time alignment states the least alignment of its
# block, so it takes no block at a smaller one.
foundation_neg_compile_test(neg_any_aligned_bytes_other_alignment
  "no matching function for call to .foundation::AnyAlignedBytes<256>::AnyAlignedBytes\\("
  "neg_any_aligned_bytes_other_alignment\\.cpp:")
# The next region of bytes stands in the block of the one before it, with the ranges that it
# still reads.  Some plans run in a child with room for one range of a cycle.
foundation_test(test_region_moves)
target_link_libraries(test_region_moves PRIVATE fixy)
# No View of the old region reads the next one after a move.
foundation_neg_compile_test(neg_region_moves_view_past_the_move
  "neg_region_moves_view_past_the_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of block in old_bytes"
  "after a call of foundation::move_region")
# A SlotCount holds 1 to the most slots of a layout: its constant door
# refuses zero and one slot more, and an alignment below the alignment of its
# type names no count.
foundation_neg_compile_test(neg_slot_count_constant_of_zero
  "no matching function for call to .foundation::alloc::SlotCount<long unsigned int>::constant<0>\\(\\)."
  "the expression .Count >= 1 \\[with Count = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_slot_count_constant_past_bound
  "no matching function for call to .foundation::alloc::SlotCount<long unsigned int>::constant<\\(137438953471 \\+ 1\\)>\\(\\)."
  "the expression .Count <= foundation::alloc::SlotCount<T, Align>::kMostSlots \\[with Count = 137438953472; T = long unsigned int; Align = 8\\]. evaluated to .false.")
# A MaskedCount is a power of two from 1 to 2^31: its constant door refuses
# a count that is no power of two and a count past 2^31.
foundation_neg_compile_test(neg_masked_count_constant_not_power_of_two
  "no matching function for call to .foundation::core::MaskedCount::constant<3>\\(\\)."
  "the expression .\\(Count & Count - 1\\) == 0 \\[with Count = 3\\]. evaluated to .false.")
foundation_neg_compile_test(neg_masked_count_constant_past_bound
  "no matching function for call to .foundation::core::MaskedCount::constant<\\(1 << 32\\)>\\(\\)."
  "the expression .Count <= foundation::core::MaskedCount::kMostElements \\[with Count = 4294967296\\]. evaluated to .false.")
foundation_neg_compile_test(neg_heap_count_constant_past_bound
  "no matching function for call to .foundation::core::HeapCount<long unsigned int>::constant<\\(1 << 40\\)>\\(\\)."
  "the expression .Count <= foundation::core::HeapCount<T, Align>::kMostElements \\[with Count = 1099511627776; T = long unsigned int; Align = 8\\]. evaluated to .false.")
foundation_neg_compile_test(neg_heap_count_of_another_element
  "no matching function for call to .mint_heap_array<uint64_t>\\(foundation::core::Alloc, foundation::core::HeapCount<unsigned int>, uint64_t\\)."
  "mismatched types .long unsigned int. and .unsigned int.")
foundation_neg_compile_test(neg_slot_count_below_type_alignment
  "template constraint failure for .template<class T, long unsigned int Align>  requires  SlotLayoutShape<T, Align> class foundation::alloc::SlotCount."
  "the expression .Align >= alignof \\(T\\) \\[with Align = 4; T = long unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_aligned_bytes_zeroed_without_allocation_marker
  "no matching function for call to .mint_aligned_bytes_zeroed\\(foundation::effects::cap::IO, foundation::alloc::SlotCount<unsigned char, 8>\\)."
  "required for the satisfaction of .CanMintAlignedBytes<Marker>. \\[with Marker = foundation::core::IO\\]")
# The bytes of a new block hold no value, so the block has no view until a
# door writes each byte.
foundation_neg_compile_test(neg_aligned_bytes_unwritten_view
  "use of deleted function .void foundation::UnwrittenBytes<Align, Place>::view\\(\\) const \\[with long unsigned int Align = 8; Place = foundation::core::Alloc\\]."
  "the bytes of an UnwrittenBytes hold no value: fill or write them first")
# The lease of a write is a local of the door, so the door refuses a writer
# that captures by reference an Option of a View, and the store twin gives the
# reason.
foundation_neg_compile_test(neg_aligned_bytes_write_keeps_a_view
  "use of deleted function .void foundation::UnwrittenBytes<Align, Place>::write\\(Writer\\) &&"
  "a body of a frame door stores no borrow outside the frame")

# ── The thread-local cell ─────────────────────────────────────────────
#
# The cell is built on the first access of each thread, with no argument,
# so its value type is default-constructible, and a store takes only a
# value the cell type is assignable from.
foundation_test(test_thread_local_ref)

foundation_neg_compile_test(neg_thread_local_ref_needs_a_default
  "template constraint failure for .template<class Tag, class T>  requires"
  "is_nothrow_default_constructible_v<T> \\[with T = thread_local_ref_default_fixture::NeedsSeed\\]. evaluated to .false.")
foundation_neg_compile_test(neg_thread_local_ref_store_of_another_type
  "no matching function for call to .foundation::ThreadLocalRef<thread_local_ref_store_fixture::CounterTag, int>::store\\(thread_local_ref_store_fixture::Label\\) const."
  "the expression .is_assignable_v<T&, U&&> \\[with T = int; U = thread_local_ref_store_fixture::Label\\]. evaluated to .false.")
# A cell holds thread_local_cell_bytes bytes, and peek() and store() copy them,
# so the handle refuses a value of more bytes and a value whose copy runs code.
foundation_neg_compile_test(neg_thread_local_ref_value_of_sixteen_bytes
  "template constraint failure for .template<class Tag, class T>  requires"
  "sizeof \\(T\\) <= foundation::thread_local_cell_bytes \\[with T = thread_local_ref_size_fixture::SixteenBytes\\]. evaluated to .false.")
foundation_neg_compile_test(neg_thread_local_ref_value_not_trivially_copyable
  "satisfaction of .CopyElement<T>. \\[with T = thread_local_ref_copy_fixture::CountsCopies\\]"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::not_byte_copy\\]. evaluated to .false.")
# A cell of a thread lives longer than each borrow, so the handle refuses a
# value that holds an address: a pointer to an object, and a pointer to a member
# in a member or in a base, whose T{} is not zero bytes either.
foundation_neg_compile_test(neg_thread_local_ref_value_holds_pointer
  "satisfaction of .CopyElement<T>. \\[with T = const int\\*\\]"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
foundation_neg_compile_test(neg_thread_local_ref_value_holds_member_pointer
  "satisfaction of .CopyElement<T>. \\[with T = thread_local_ref_member_fixture::HoldsMemberPointer\\]"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
foundation_neg_compile_test(neg_thread_local_ref_value_base_holds_member_pointer
  "satisfaction of .CopyElement<T>. \\[with T = thread_local_ref_base_fixture::DerivesMemberPointer\\]"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")

# ── The Report family: texts, reports and the fatal exit ─────────────
#
# A text of a report is a string literal with one placeholder `{}` for each
# argument, and with `{{` and `}}` for a brace.  An argument is an integer,
# a bool, a TextView, a float or a double.  fatal and unreachable end the
# process in each build.  format() writes into a FixedText and gives a
# Result, and it refuses a temporary FixedText.  test_core_float_format
# compares the text of each float with the text of std::to_chars.  parse()
# reads an integer of a text, and test_core_parse compares it with a
# reference of the grammar and with std::from_chars.
foundation_test(test_core_report)
# assume_unreachable traps under UBSan, and it costs nothing in Release.  Its
# test runs only in a build whose test units take UBSan: the preset default
# and the preset ubsan-strict.
if(CRUCIBLE_SAN_COMPILE_FLAGS OR CRUCIBLE_UBSAN_STRICT)
  foundation_test(test_core_assume_unreachable)
  target_link_libraries(test_core_assume_unreachable PRIVATE fixy)
endif()
# The pointer pair checks of AddressSanitizer end a child that subtracts or
# compares the addresses of two arrays.  The checks need the two compile
# flags of the default preset and the run-time option of the test launcher,
# so only a build with AddressSanitizer has the test.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  foundation_test(test_asan_pointer_pairs)
  target_link_libraries(test_asan_pointer_pairs PRIVATE fixy)
endif()
# A local with no initializer holds the fill of the build
# (CRUCIBLE_LOCAL_FILL of cmake/CodeFlags.cmake): the byte 0xFE in the preset
# ubsan-strict, and zero in each other preset.  The test reads such a local,
# and the writer of the local is a unit of its own, so the compiler gives no
# warning for the read.
foundation_test(test_local_fill test_local_fill.cpp local_fill_writer.cpp)
target_link_libraries(test_local_fill PRIVATE fixy)
if(CRUCIBLE_LOCAL_FILL STREQUAL "pattern")
  target_compile_definitions(test_local_fill PRIVATE CRUCIBLE_TEST_LOCAL_FILL=0xFEFEFEFEU)
else()
  target_compile_definitions(test_local_fill PRIVATE CRUCIBLE_TEST_LOCAL_FILL=0U)
endif()
# A report and a fatal exit to a standard error with no reader raise no
# SIGPIPE in the thread, and the mask of the thread after the write is the
# mask before it.
foundation_test(test_report_sink_pipe)
foundation_test(test_core_text)
foundation_test(test_core_float_format)
crucible_property_test(test_core_float_format)
foundation_test(test_core_parse)
crucible_property_test(test_core_parse)

foundation_neg_compile_test(neg_core_parse_character_type
  "no matching function for call to .parse<char>\\(const char \\[2\\]\\)."
  "the expression .!\\(same_as<T, char>\\) \\[with T = char\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_parse_floating_type
  "no matching function for call to .parse<double>\\(const char \\[2\\]\\)."
  "required for the satisfaction of .Integer<T>. \\[with T = double\\]")

# A proof over a small integer domain names the first input where its
# predicate is false or gives no constant, and a pair holds at most 16 bits.
foundation_neg_compile_test(neg_core_domain_value_names_the_failing_value
  "static assertion failed"
  "for_each_value: the predicate gives false at the value 4242")
foundation_neg_compile_test(neg_core_domain_value_names_the_value_of_no_constant
  "static assertion failed"
  "for_each_value: the predicate gives no constant at the value 200: an undefined operation")
foundation_neg_compile_test(neg_core_domain_pair_wider_than_sixteen_bits
  "no matching function for call to .for_each_pair<uint8_t, uint16_t, each_pair_holds>\\(\\)."
  "the expression .sizeof \\(T\\) \\+ sizeof \\(U\\) <= 2 \\[with T = unsigned char; U = short unsigned int\\]. evaluated to .false.")

foundation_neg_compile_test(neg_core_fmt_more_placeholders_than_arguments
  "call to consteval function .foundation::core::Fmt<>\\(\"the queue holds \\{\\} items\", __builtin_FILE\\(\\), __builtin_LINE\\(\\), __builtin_FUNCTION\\(\\)\\). is not a constant expression"
  "call to non-.constexpr. function .void foundation::core::detail::fmt_text_has_more_placeholders_than_arguments\\(\\).")
foundation_neg_compile_test(neg_core_fmt_fewer_placeholders_than_arguments
  "call to consteval function .foundation::core::Fmt<int>\\(\"the queue is full\", __builtin_FILE\\(\\), __builtin_LINE\\(\\), __builtin_FUNCTION\\(\\)\\). is not a constant expression"
  "call to non-.constexpr. function .void foundation::core::detail::fmt_text_has_fewer_placeholders_than_arguments\\(\\).")
foundation_neg_compile_test(neg_core_fmt_lone_brace
  "call to consteval function .foundation::core::Fmt<>\\(\"the set \\{ a, b.012\", __builtin_FILE\\(\\), __builtin_LINE\\(\\), __builtin_FUNCTION\\(\\)\\). is not a constant expression"
  "call to non-.constexpr. function .void foundation::core::detail::fmt_text_holds_a_brace_that_is_no_placeholder_and_no_escape\\(\\).")
foundation_neg_compile_test(neg_core_fmt_brace_spec
  "call to consteval function .foundation::core::Fmt<int>\\(\"the mask is \\{:x\\}\", __builtin_FILE\\(\\), __builtin_LINE\\(\\), __builtin_FUNCTION\\(\\)\\). is not a constant expression"
  "call to non-.constexpr. function .void foundation::core::detail::fmt_text_holds_a_brace_that_is_no_placeholder_and_no_escape\\(\\).")
foundation_neg_compile_test(neg_core_fmt_door_specialized
  "template-id .fmt_text_<>. for .constexpr const char\\* foundation::core::detail::fmt_text_\\(const foundation::core::Fmt<long int>&\\). does not match any template declaration"
  "candidate is: .constexpr const char\\* foundation::core::detail::fmt_text_\\(const FmtParts&\\).")
foundation_neg_compile_test(neg_core_fmt_parts_assigned
  "use of deleted function .foundation::core::detail::FmtParts& foundation::core::detail::FmtParts::operator=\\(const foundation::core::detail::FmtParts&\\)."
  "the parts of a Fmt come only from the check of its constructor")
foundation_neg_compile_test(neg_core_fmt_argument_long_double
  "no matching function for call to .fatal\\(const char \\[16\\], long double\\)."
  "required for the satisfaction of .Formattable<First>. \\[with First = long double\\]")
foundation_neg_compile_test(neg_core_fmt_argument_float16
  "no matching function for call to .fatal\\(const char \\[16\\], const _Float16&\\)."
  "required for the satisfaction of .Formattable<First>. \\[with First = _Float16\\]")
foundation_neg_compile_test(neg_core_fmt_argument_pointer
  "no matching function for call to .report\\(foundation::core::Sink, const char \\[20\\], int\\*\\)."
  "required for the satisfaction of .Formattable<First>. \\[with First = int\\*\\]")
foundation_neg_compile_test(neg_core_hex_width_cuts_digits
  "use of deleted function .foundation::core::Hex<Width>::Hex\\(T\\) \\[with T = (long unsigned int|unsigned long); long unsigned int Width = 8\\]."
  "the width of this Hex holds fewer digits than a value of this type")
foundation_neg_compile_test(neg_core_hex_signed_value
  "use of deleted function .foundation::core::Hex<Width>::Hex\\(T\\) \\[with T = (long int|long); long unsigned int Width = 16\\]."
  "a Hex takes an unsigned integer")
foundation_neg_compile_test(neg_core_fixed_integer_value
  "use of deleted function .foundation::core::Fixed<"
  "a Fixed takes a float or a double")
foundation_neg_compile_test(neg_core_padded_float_value
  "use of deleted function .foundation::core::Padded<"
  "a Padded takes a TextView or an integer")
foundation_neg_compile_test(neg_core_fatal_runtime_text
  "no matching function for call to .fatal\\(const char\\*\\)."
  "no known conversion for argument 1 from .const char\\*. to .foundation::core::Fmt<>.")
foundation_neg_compile_test(neg_core_text_view_no_terminating_zero
  "in .constexpr. expansion of .*foundation::core::TextView::TextView<3>\\(letters\\)."
  "call to non-.constexpr. function .void foundation::core::detail::text_literal_has_no_terminating_zero\\(\\).")
foundation_neg_compile_test(neg_core_text_view_list_with_a_zero_before_its_end
  "in .constexpr. expansion of .*foundation::core::TextView::TextView<4>\\(.*\\)."
  "call to non-.constexpr. function .void foundation::core::detail::text_literal_holds_a_zero_byte_before_its_end\\(\\).")
foundation_neg_compile_test(neg_consteval_text_kept_past_its_evaluation
  "ConstevalText<5>\\(.kept.\\)\\)?. is not a constant expression because it refers to a result of .operator new"
  "allocated here")
foundation_neg_compile_test(neg_consteval_text_refuses_with_its_text
  "error: constexpr message: the door refuses Culprit, which has 1 byte\\.$"
  "note: constexpr message: .*Culprit$"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_refusal_parts_refuse_with_the_joined_text
  "error: constexpr message: the door refuses int beside .*Holder<.*Culprit>, for its reason\\.$"
  "note: constexpr message: .*Holder<.*Culprit>$"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_build_message_address_at_run_time
  "call to consteval function .*foundation::core::BuildMessage::data\\(\\). is not a constant expression"
  "const foundation::core::BuildMessage\\*\\)this. is not a constant expression")
foundation_neg_compile_test(neg_core_text_view_from_pointer
  "no matching function for call to .foundation::core::TextView::TextView\\(<brace-enclosed initializer list>\\)."
  "mismatched types .const char \\[Length\\]. and .const char\\*.")
foundation_neg_compile_test(neg_core_static_text_from_runtime_pointer
  "call to consteval function .foundation::core::mint_static_text\\(.*letter.*\\). is not a constant expression"
  "the value of .letter. is not usable in a constant expression")
foundation_neg_compile_test(neg_core_static_text_no_terminating_zero
  ".\\*\\(text \\+ \\(\\(sizetype\\)size\\)\\). is not a constant expression"
  "mint_static_text")
foundation_neg_compile_test(neg_core_c_text_no_terminating_zero
  "in .constexpr. expansion of .*foundation::core::CText::CText<3>\\(letters\\)."
  "in .constexpr. expansion of .*foundation::core::StaticText::StaticText<3>\\(letters\\)."
  "call to non-.constexpr. function .void foundation::core::detail::text_literal_has_no_terminating_zero\\(\\).")
foundation_neg_compile_test(neg_core_c_text_zero_before_its_end
  "in .constexpr. expansion of .*foundation::core::CText::CText<19>\\(.*\\)."
  "call to non-.constexpr. function .void foundation::core::detail::text_literal_holds_a_zero_byte_before_its_end\\(\\).")
foundation_neg_compile_test(neg_core_view_window_at_past_extent
  "no matching function for call to .foundation::core::View<const int, 5>::window_at<3, 3>\\(\\)."
  "Count <= Extent - Offset")
foundation_neg_compile_test(neg_core_join_text_over_capacity
  "use of deleted function .void foundation::core::join_text\\(const Parts& ...\\) \\[with long unsigned int Capacity = 16. Parts = \\{HexText<16>, TextLiteral<1>\\}\\]"
  "the bounds of the parts sum to more than the capacity of the text: give a larger capacity, or a part with a smaller bound")
foundation_neg_compile_test(neg_os_join_path_over_capacity
  "use of deleted function .void foundation::os::join_path\\(const Parts& ...\\) \\[with long unsigned int Capacity = 24. Parts = \\{foundation::core::TextLiteral<8>, foundation::core::DecimalText<long unsigned int>\\}\\]"
  "the bounds of the parts sum to more than the capacity of the path: give a larger capacity, or a part with a smaller bound")
foundation_neg_compile_test(neg_os_numa_node_from_raw_integer
  "foundation::os::NumaNodeId::NumaNodeId\\(uint32_t\\). is private within this context"
  "declared private here")
foundation_neg_compile_test(neg_os_placement_on_any_node
  "cannot convert .foundation::algebra::lattices::NumaNodeClaim. to .foundation::os::NumaNodeId."
  "initializing argument 1 of .static constexpr foundation::os::Placement foundation::os::Placement::on_node")
foundation_neg_compile_test(neg_singleton_claim_copied
  "use of deleted function .foundation::permissions::SingletonClaim<Tag>::SingletonClaim\\(const foundation::permissions::SingletonClaim<Tag>&\\)"
  "a claim names the one live holder of its tag")
foundation_neg_compile_test(neg_singleton_claim_of_internal_tag
  "no matching function for call to .mint_singleton_claim<.anonymous.::Broker>\\(\\)."
  "required for the satisfaction of .SingletonClaimTag<")
foundation_neg_compile_test(neg_os_flag_admitted_from_bool
  "no matching function for call to .foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan>::FlagAdmitted\\(<brace-enclosed initializer list>\\)."
  "candidate")
foundation_neg_compile_test(neg_os_flag_admitted_mint_of_a_syscall
  "no matching function for call to .mint_flag_admitted<"
  "neg_os_flag_admitted_mint_of_a_syscall\\.cpp:13:")
foundation_neg_compile_test(neg_os_flag_admitted_mint_of_a_number
  "neg_os_flag_admitted_mint_of_a_number\\.cpp:11:"
  "KernelVersion")
foundation_neg_compile_test(neg_os_census_without_proof
  "no matching function for call to .foundation::os::Reservation::census\\(foundation::core::IO&, foundation::core::Block&, const foundation::os::RootSetRef&, const foundation::os::CommittedRange&\\)."
  "neg_os_census_without_proof\\.cpp:19:")
foundation_neg_compile_test(neg_os_booking_arm_of_a_release
  "invalid initialization of reference of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::per_vma_anonymous_fault>&. from expression of type .foundation::os::KernelVersion."
  "neg_os_booking_arm_of_a_release\\.cpp:13:")
foundation_neg_compile_test(neg_os_step_with_locked_advice_from_a_verdict
  "invalid initialization of reference of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::advise_dont_need_locked>&. from expression of type .foundation::os::FlagVerdict."
  "neg_os_step_with_locked_advice_from_a_verdict\\.cpp:13:")
foundation_neg_compile_test(neg_os_populate_einval_with_another_proof
  "invalid initialization of reference of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::advise_populate_write>&. from expression of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::pagemap_scan>."
  "neg_os_populate_einval_with_another_proof\\.cpp:16:")
foundation_neg_compile_test(neg_os_regular_only_word_from_a_verdict
  "invalid initialization of reference of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::open_regular_only>&. from expression of type .foundation::os::FlagVerdict."
  "neg_os_regular_only_word_from_a_verdict\\.cpp:13:")
foundation_neg_compile_test(neg_os_open_word_regular_only_without_door
  ".constexpr foundation::os::OpenHowFlags foundation::os::OpenHowFlags::with_regular_only_\\(\\) const. is private within this context"
  "neg_os_open_word_regular_only_without_door\\.cpp:13:")
foundation_neg_compile_test(neg_os_close_with_range_from_a_verdict
  "invalid initialization of reference of type .const foundation::os::FlagAdmitted<foundation::os::KernelFlag::close_descriptor_range>&. from expression of type .foundation::os::FlagVerdict."
  "neg_os_close_with_range_from_a_verdict\\.cpp:13:")
foundation_neg_compile_test(neg_os_wipe_on_fork_region_copied
  "use of deleted function .foundation::os::WipeOnForkRegion::WipeOnForkRegion\\(const foundation::os::WipeOnForkRegion&\\)"
  "a region has one owner, because its reservation unmaps it")
foundation_neg_compile_test(neg_os_booked_span_copied
  "use of deleted function .foundation::os::BookedSpan::BookedSpan\\(const foundation::os::BookedSpan&\\)"
  "a span has one owner, because its reservation unmaps it")
foundation_neg_compile_test(neg_os_join_path_fixed_text_part
  "use of deleted function .void foundation::os::join_path\\(const Parts& ...\\) \\[with long unsigned int Capacity = 16. Parts = \\{foundation::core::TextLiteral<5>, foundation::core::FixedText<8>\\}\\]"
  "a FixedText can hold a zero byte, which cuts the path for the kernel: give a PathText or a TextLiteral")
foundation_neg_compile_test(neg_core_format_temporary_text
  "use of deleted function .void foundation::core::format\\(FixedText<Capacity>&&, const Fmt<typename std::type_identity<[A-Za-z]+>::type ...>&, Args ...\\) \\[with long unsigned int Capacity = 16. Args = \\{int\\}\\]"
  "format\\(\\) gives a view of its FixedText, and a temporary FixedText ends with the full expression")
foundation_neg_compile_test(neg_core_format_result_dropped
  "ignoring return value of .foundation::core::Result<foundation::core::TextView, foundation::core::Full<char> > foundation::core::format\\("
  "declared with attribute .nodiscard.")
# A door that writes a text again first clears it, so each older view of the
# characters ends at the call.
foundation_neg_compile_test(neg_core_format_under_an_older_view
  "neg_core_format_under_an_older_view\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of buffer in first"
  "after a call of foundation::core::format with buffer")
foundation_neg_compile_test(neg_os_read_file_under_an_older_view
  "neg_os_read_file_under_an_older_view\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of text in load"
  "after a call of foundation::os::read_file with text")
foundation_neg_compile_test(neg_core_format_argument_long_double
  "no matching function for call to .format\\(foundation::core::FixedText<32>&, const char \\[16\\], long double\\)."
  "the expression .\\(Formattable<Args> && ...\\) \\[with Args = \\{long double\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_fixed_text_view_of_temporary
  "use of deleted function .foundation::core::TextView foundation::core::FixedText<Capacity>::view\\(\\) const && \\[with long unsigned int Capacity = 8\\]."
  "a view of a temporary FixedText points into an object that the full expression ends")
foundation_neg_compile_test(neg_core_fixed_text_zero_capacity
  "template constraint failure for .template<long unsigned int Capacity>  requires  Capacity > 0 && Capacity <= static_cast<std::size_t>\\(9223372036854775807\\) class foundation::core::FixedText."
  "the expression .Capacity > 0 \\[with Capacity = 0\\]. evaluated to .false.")

# ── The Choice family ─────────────────────────────────────────────────
#
# An Option holds an object whose move does not throw.  The reason of
# expect() is a text of a report.  A cursor of a temporary and a copy of an
# owning Option are refused.  The error of a Result is a scoped enum or a
# small trivially copyable class.  An Err is neither a payload nor an error,
# and a niche that a payload declares must be well formed.  An Err of a
# different error converts only through an implicit conversion that does not
# throw, and an Option and a Result do not convert to each other.
# CRUCIBLE_TRY consumes an rvalue of an Option or a Result, in a function
# whose return takes the failure.
foundation_test(test_core_call_ref)
# The call of an empty ErasedCall runs in a child process of fixy.
target_link_libraries(test_core_call_ref PRIVATE fixy)
# The delay of a retry: each refusal doubles it up to its bound, and a
# success starts again at the first delay.
foundation_test(test_core_backoff)
foundation_test(test_core_choice)
crucible_property_test(test_core_choice)
foundation_test(test_core_try)
foundation_test(test_core_one_of)
crucible_property_test(test_core_one_of)
# The differential test of the sums against std::optional, std::expected and
# std::variant, on the steps of a property.
foundation_test(test_core_choice_oracle)
crucible_property_test(test_core_choice_oracle)

# Each constructor of an Option and of a marked linear class is [[nodiscard]],
# so a temporary that an expression statement drops is a compile error.
foundation_neg_compile_test(neg_core_option_temporary_discarded
  "ignoring return value of .constexpr foundation::core::Option<T>::Option\\(\\)"
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_heap_array_temporary_discarded
  "ignoring return value of .constexpr foundation::core::HeapArray<T, Place, Align>::HeapArray\\(\\)"
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_option_reference_payload
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "the expression .is_object_v<T> \\[with T = int&\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_option_throwing_move_payload
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "the expression .is_nothrow_move_constructible_v<typename std::conditional<MovesWithHolder<T>, foundation::core::NoValue, T>::type> \\[with T = ThrowingMove\\]. evaluated to .false.")
# An owner that ends with its holder moves only as a part of the holder
# (foundation/core/WholeMove.h).  A move at each other place gets no key: a
# local, a capture, an Option and a door that gives the payload out.  A class
# template around the owner, such as a FixedArray, has no move that the key takes.
# A holder has no move assignment.
foreach(_staying IN ITEMS "whole_move_out_of_its_holder;26" "whole_move_into_a_capture;26"
                          "option_of_a_staying_owner_moves_out;28")
  list(POP_FRONT _staying _name)
  foundation_neg_compile_test(neg_core_${_name}
    "error: constexpr message: this owner ends with its holder, so it moves only as a part of its holder: move the holder, or hold an owner that moves"
    "neg_core_${_name}\\.cpp:${_staying}:[0-9]+: error: call to consteval function .* is not a constant expression"
    "${CRUCIBLE_REFUSAL_STOP_REGEX}")
endforeach()
foundation_neg_compile_test(neg_core_option_of_a_staying_owner_takes
  "error: constexpr message: this owner ends with its holder, so it moves only as a part of its holder: move the holder, or hold an owner that moves"
  "neg_core_option_of_a_staying_owner_takes\\.cpp:27:[0-9]+: error: call to consteval function .* is not a constant expression")
foundation_neg_compile_test(neg_core_whole_move_out_of_a_wrapper
  "error: constexpr message: this class template wraps an owner that ends with its holder, so a free move of the wrapper would take the owner out"
  "neg_core_whole_move_out_of_a_wrapper\\.cpp:30:[0-9]+: error: call to consteval function .Wrapper<Kept>\\(holder\\.Holder::wrapped\\). is not a constant expression"
  "error: call to non-.constexpr. function .Wrapper<Kept>::Wrapper\\(Wrapper<Kept>&&\\).")
foundation_neg_compile_test(neg_core_fixed_array_of_staying_owners_moves_out
  "error: constexpr message: this class template wraps an owner that ends with its holder, so a free move of the wrapper would take the owner out"
  "neg_core_fixed_array_of_staying_owners_moves_out\\.cpp:26:[0-9]+: error: call to consteval function .* is not a constant expression"
  "error: call to non-.constexpr. function .foundation::core::FixedArray<Kept, 2>::FixedArray\\(foundation::core::FixedArray<Kept, 2>&&\\).")
foundation_neg_compile_test(neg_core_whole_move_of_an_owner_that_can_throw
  "error: constexpr message: this class takes the key of a whole move, but it is no owner that ends with its holder: its move with the key and its end must be noexcept, and it must have no assignment from its own class"
  "neg_core_whole_move_of_an_owner_that_can_throw\\.cpp:26:[0-9]+: error: call to consteval function .Holder\\(first\\). is not a constant expression"
  "error: call to non-.constexpr. function .Holder::Holder\\(Holder&&\\).")
foundation_neg_compile_test(neg_core_option_of_a_staying_linear_part_assigned
  "use of deleted function .foundation::core::Option<T>& foundation::core::Option<T>::operator=\\(foundation::core::Option<From>&&\\) \\[with From = Ticket; T = Kept\\]."
  "hold an owner that a new one can replace and that has no linear part, which an assignment would drop")
foundation_neg_compile_test(neg_core_whole_move_assigns_a_holder
  "error: static assertion failed: the fixture assigns a holder"
  "use of deleted function .Holder& Holder::operator=\\(Holder&&\\)."
  "use of deleted function .constexpr Kept& Kept::operator=\\(const Kept&\\).")
foundation_neg_compile_test(neg_core_option_of_a_staying_owner_assigned
  "use of deleted function .foundation::core::Option<T>& foundation::core::Option<T>::operator=\\(foundation::core::Option<From>&&\\)"
  "the payload ends with its holder, so no other owner takes its place")
foundation_neg_compile_test(neg_core_result_of_a_staying_owner
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "the expression .is_nothrow_move_constructible_v<T> \\[with T = Kept\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_option_expect_runtime_reason
  "cannot convert .const char\\*. to .foundation::core::Fmt<>."
  "initializing argument 1 of .constexpr T foundation::core::Option<T>::expect\\(foundation::core::Fmt<>\\) && \\[with T = int\\].")
foundation_neg_compile_test(neg_core_option_expect_reason_with_zero
  "call to consteval function .foundation::core::Fmt<>\\(\"the option.000 holds a value\", __builtin_FILE\\(\\), __builtin_LINE\\(\\), __builtin_FUNCTION\\(\\)\\). is not a constant expression"
  "call to non-.constexpr. function .void foundation::core::detail::fmt_text_holds_a_zero_byte_before_its_end\\(\\).")
foundation_neg_compile_test(neg_core_option_cursor_of_temporary
  "use of deleted function .void foundation::core::Option<T>::begin\\(\\) && \\[with T = int\\]."
  "a cursor of a temporary Option points into an object that the full expression ends")
# A mutable loop over an Option of a niche payload that a door can build as
# its empty value gives only the const cursor.
foundation_neg_compile_test(neg_core_option_loop_writes_niche
  "binding reference of type .SlotId&."
  "to .const foundation::core::Id<.anonymous.::SlotTag, unsigned int>. discards qualifiers")
foundation_neg_compile_test(neg_core_option_owning_copied
  "use of deleted function .foundation::core::Option<Owner>::Option\\(const foundation::core::Option<Owner>&\\)."
  "an owning Option is move-only: a copy would duplicate what the payload owns")
foundation_neg_compile_test(neg_core_result_integer_error
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "class foundation::core::Result \\[with T = int. E = int\\]")
foundation_neg_compile_test(neg_core_result_owning_error
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "class foundation::core::Result \\[with T = int. E = CountedError\\]")
# The error gate admits a class of at most 16 bytes whose copy, move and end
# are those of its bytes.  The gate is a disjunction, so each fixture takes
# a concept depth of 3, and its regex names the part of the shape that fails.
foundation_neg_compile_test(neg_core_result_error_nontrivial_destructor
  "required for the satisfaction of .TrivialCopyShape<E>. \\[with E = LoggedError\\]"
  "the expression .is_trivially_copy_constructible_v<T> \\[with T = LoggedError\\]. evaluated to .false.")
set_property(TEST neg_core_result_error_nontrivial_destructor APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=3")
foundation_neg_compile_test(neg_core_result_error_sealed_too_wide
  "required for the satisfaction of .ErrorValue<E>. \\[with E = WideSealedError\\]"
  "the expression .sizeof \\(E\\) <= 16 \\[with E = WideSealedError\\]. evaluated to .false.")
set_property(TEST neg_core_result_error_sealed_too_wide APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=3")
foundation_neg_compile_test(neg_core_result_err_payload
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "the expression .!\\(ErrMark<T>\\) \\[with T = foundation::core::Err<Code>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_option_match_one_arm
  "no matching function for call to .foundation::core::Option<int>::match\\(main\\(\\)::<lambda\\(int\\)>\\)."
  "candidate expects 2 arguments, 1 provided")
foundation_neg_compile_test(neg_core_option_match_returns_reference
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) && \\[with OnSome = main\\(\\)::<lambda\\(int\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; T = int\\]."
  "the result of the rvalue match borrows no part of the payload, because the payload ends in the match")
foundation_neg_compile_test(neg_core_option_match_arm_takes_reference
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) && \\[with OnSome = main\\(\\)::<lambda\\(Numbers&&\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; T = foundation::core::FixedArray<int, 4>\\]."
  "an arm of the rvalue match takes its payload by value, so it names no object that the match ends")
foundation_neg_compile_test(neg_core_result_match_gives_borrow
  "use of deleted function .void foundation::core::Result<T, E>::match\\(OnOk&&, OnErr&&\\) && \\[with OnOk = main\\(\\)::<lambda\\(Numbers\\)>; OnErr = main\\(\\)::<lambda\\(Code\\)>; T = foundation::core::FixedArray<int, 4>; E = Code\\]."
  "the result of the rvalue match borrows no part of the payload, because each part ends in its arm")
# An arm of a borrow match takes the payload type, as a value or a const
# reference, so no implicit constructor reads the payload as another class.
foundation_neg_compile_test(neg_core_option_borrow_match_converting_arm
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) const & \\[with OnSome = main\\(\\)::<lambda\\(Feet\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; T = Meters\\]."
  "an arm of the borrow match takes the payload type, as a value or a const reference")
foundation_neg_compile_test(neg_core_result_borrow_match_converting_arm
  "use of deleted function .void foundation::core::Result<T, E>::match\\(OnOk&&, OnErr&&\\) const & \\[with OnOk = main\\(\\)::<lambda\\(Feet\\)>; OnErr = main\\(\\)::<lambda\\(Refusal\\)>; T = Meters; E = Refusal\\]."
  "an arm of the borrow match takes its part type, as a value or a const reference")
# An arm of a match holds no linear value by value: the match calls the arm,
# and a call is no consume.  The rvalue match of an Option, the borrow match
# of a Result and the rvalue match of a OneOf each refuse such an arm.
foundation_neg_compile_test(neg_core_option_match_linear_arm
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_option_match_arm_borrows_a_linear
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&"
  "A capture by a reference that is not const holds the value too")
foundation_neg_compile_test(neg_core_option_match_arm_borrows_a_linear_by_ref
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&"
  "A capture by a reference that is not const holds the value too")
foundation_neg_compile_test(neg_core_result_match_linear_arm
  "use of deleted function .void foundation::core::Result<T, E>::match\\(OnOk&&, OnErr&&\\) const &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_one_of_match_linear_arm
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
# A combinator is a match with one arm fixed, and a scope mint calls its body
# one time: each refuses a function that holds a linear value by value.
foundation_neg_compile_test(neg_core_option_map_linear_capture
  "use of deleted function .void foundation::core::Option<T>::map\\(Fn&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_result_map_err_linear_capture
  "use of deleted function .void foundation::core::Result<T, E>::map_err\\(Fn&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_branded_scope_linear_capture
  "use of deleted function .void foundation::core::mint_branded_scope\\("
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_option_map_takes_reference
  "use of deleted function .void foundation::core::Option<T>::map\\(Fn&&\\) &&"
  "the function of map takes the payload by value, so it names no object that map ends")
foundation_neg_compile_test(neg_core_option_and_then_takes_reference
  "use of deleted function .void foundation::core::Option<T>::and_then\\(Fn&&\\) &&"
  "the function of and_then takes the payload by value, so it names no object that and_then ends")
foundation_neg_compile_test(neg_core_result_map_takes_reference
  "use of deleted function .void foundation::core::Result<T, E>::map\\(Fn&&\\) &&"
  "the function of map takes the value by value, so it names no object that map ends")
foundation_neg_compile_test(neg_core_result_map_err_takes_reference
  "use of deleted function .void foundation::core::Result<T, E>::map_err\\(Fn&&\\) &&"
  "the function of map_err takes the error by value, so it names no object that map_err ends")
foundation_neg_compile_test(neg_core_result_and_then_takes_reference
  "use of deleted function .void foundation::core::Result<T, E>::and_then\\(Fn&&\\) &&"
  "the function of and_then takes the value by value, so it names no object that and_then ends")
foundation_neg_compile_test(neg_core_result_or_else_takes_reference
  "use of deleted function .void foundation::core::Result<T, E>::or_else\\(Fn&&\\) &&"
  "the function of or_else takes the error by value, so it names no object that or_else ends")
foundation_neg_compile_test(neg_core_option_filter_linear
  "no matching function for call to .foundation::core::Option<Descriptor>::filter"
  "DroppablePayload<T>")
foundation_neg_compile_test(neg_core_result_map_err_integer
  "no matching function for call to .foundation::core::Result<int, Code>::map_err"
  "ErrorValue<")
foundation_neg_compile_test(neg_core_as_ref_temporary
  "use of deleted function .void foundation::core::as_ref\\(const Option<.>&&\\)"
  "a Ref into a temporary Option dangles at the end of the full expression")
# An owning Option has no as_ref, because the Ref would outlive each lend that
# the Option counts.
foundation_neg_compile_test(neg_core_as_ref_owning
  "neg_core_as_ref_owning\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::as_ref\\(const Option<.>&\\)"
  "a Ref of the payload of an owning Option outlives each lend that the Option counts")
# An owning Option has no loop, because a cursor counts no lend of its
# payload.  The two forms of the loop that end the payload in the body stop
# at the loop itself.
foundation_neg_compile_test(neg_core_option_loop_owning_assigns
  "neg_core_option_loop_owning_assigns\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::Option<T>::begin\\(\\) const &"
  "a loop over an owning Option counts no lend of its payload")
foundation_neg_compile_test(neg_core_option_loop_owning_reads_after_reset
  "neg_core_option_loop_owning_reads_after_reset\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::Option<T>::begin\\(\\) const &"
  "a loop over an owning Option counts no lend of its payload")
# An emptied Option holds an owner, so it has no loop, no as_ref and no frame
# door: each names the owner past each read of its state.
foundation_neg_compile_test(neg_core_option_loop_emptied
  "neg_core_option_loop_emptied\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::Option<T>::begin\\(\\) const & requires .option_form_of<T>. == foundation::core::detail::OptionForm::emptied"
  "a loop over an Option of an owner names the owner past each read of its state")
foundation_neg_compile_test(neg_core_as_ref_emptied
  "neg_core_as_ref_emptied\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::as_ref\\(const Option<.>&\\) \\[with Refused = \\{\\}; T = foundation::AlignedBytes<64>\\]"
  "a Ref of the owner of an Option outlives each read of its state")
foundation_neg_compile_test(neg_core_option_with_mut_emptied
  "error: static assertion failed: Option::with_mut: a move or a reset of the owner through the RefMut writes its emptied state"
  "Take the owner with take\\(\\), change it, and fill the Option again")
foundation_neg_compile_test(neg_core_option_match_arm_types
  "no matching function for call to .foundation::core::Option<int>::match\\(main\\(\\)::<lambda\\(int\\)>, main\\(\\)::<lambda\\(\\)>\\)."
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = int. _Up = long int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_option_err_payload
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "the expression .!\\(ErrMark<T>\\) \\[with T = foundation::core::Err<Code>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_result_other_err_payload
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "the expression .!\\(ErrMark<T>\\) \\[with T = foundation::core::Err<Other>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_result_err_mark_error
  "template constraint failure for .template<class T, class E>  requires \\(ChoicePayload<T>\\) && \\(ErrorValue<E>\\)"
  "the expression .!\\(ErrMark<E>\\) \\[with E = foundation::core::Err<Code>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_option_niche_throwing_empty
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = SlotNumber\\]")
foundation_neg_compile_test(neg_core_option_niche_owning_payload
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = Handle\\]")
foundation_neg_compile_test(neg_core_option_niche_member_half_protocol
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = SlotNumber\\]")
# The statement of the member protocol is a bool, and it names the protocol,
# so a statement with no member pair is a niche that is not well formed.
foundation_neg_compile_test(neg_core_option_niche_member_statement_not_bool
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = SlotNumber\\]")
foundation_neg_compile_test(neg_core_option_niche_member_statement_alone
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = SlotNumber\\]")
foundation_neg_compile_test(neg_core_option_niche_member_wrong_type
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "required for the satisfaction of .WellFormedNiche<T>. \\[with T = SlotNumber\\]")
# The payload gate holds three checks of the statement that no door builds
# the empty value (the check of the statement of foundation/core/Choice.h):
# the walk of the constructors, the walk of the members, and the place of the
# statement in the base.  The gate is a disjunction, and CheckedStatement
# joins the three checks, so each fixture takes a concept depth of 4, and its
# regex names the part of the check that fails.  A public default
# constructor, a public constructor from a pointer with no key, a voucher that
# each caller builds and a plain class around the raw word each build the
# empty value through a constructor.
foundation_neg_compile_test(neg_core_option_niche_statement_default_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = SlotNumber\\]"
  "the expression .!\\(is_default_constructible_v<T>\\) \\[with T = SlotNumber\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_default_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_pointer_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = SlotNumber\\]"
  "the expression .!\\(is_constructible_v<T, std::nullptr_t>\\) \\[with T = SlotNumber\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_pointer_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_any_voucher
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = VoucherSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = VoucherSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_any_voucher APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_outside_key
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = KeyedSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = KeyedSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_outside_key APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_open_key
  "neg_core_option_niche_statement_open_key\\.cpp:17:[0-9]+: error: this file specializes the template .foundation::core::niche. outside its home .include/foundation/core/Choice\\.h."
  "C\\+\\+ has no orphan rule")
foundation_neg_compile_test(neg_core_option_niche_statement_wrapped_raw
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = WrappedRawSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = WrappedRawSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_wrapped_raw APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# A public member function that is not const, and a public member function
# template, each write the empty value into a value that a door built.
foundation_neg_compile_test(neg_core_option_niche_statement_mutator
  "required for the satisfaction of .WritesNoEmptyValue<T>. \\[with T = MutatorSlot\\]"
  "the expression .writes_no_payload\\(.*\\(\\^\\^ T\\) \\[with T = MutatorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_mutator APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_member_template
  "required for the satisfaction of .WritesNoEmptyValue<T>. \\[with T = MemberTemplateSlot\\]"
  "the expression .writes_no_payload\\(.*\\(\\^\\^ T\\) \\[with T = MemberTemplateSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_member_template APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# A class outside the base passes the two walks, but a static door over a
# private constructor and a constructor template each build the empty value,
# and a reflection sees neither.  So only a type of the base states the fact.
foundation_neg_compile_test(neg_core_option_niche_statement_static_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = StaticDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = StaticDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_static_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_static_value
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = StaticValueSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = StaticValueSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_static_value APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# Each door takes a voucher, so a constructor and a static door from an
# empty tag are refused as a door from nothing is.  The walks judge each
# member that is not private, so a protected door and a protected writer are
# refused.  A static door that gives a plain class with a field of the slot
# gives the slot, and a private static value is a door for a friend.  On the
# old walk each of these classes failed only the place of the statement.
foundation_neg_compile_test(neg_core_option_niche_statement_tag_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = TagDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = TagDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_tag_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_tag_static_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = TagStaticSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = TagStaticSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_tag_static_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_protected_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = ProtectedDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = ProtectedDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_protected_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_protected_writer
  "required for the satisfaction of .WritesNoEmptyValue<T>. \\[with T = ProtectedWriterSlot\\]"
  "the expression .writes_no_payload\\(.*\\(\\^\\^ T\\) \\[with T = ProtectedWriterSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_protected_writer APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_holder_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = HolderDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = HolderDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_holder_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_private_value
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = PrivateValueSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = PrivateValueSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_private_value APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# A door that gives a class with no definition at the gate fails closed, and
# the diagnostic names the class.
foundation_neg_compile_test(neg_core_option_niche_statement_incomplete_holder
  "static assertion failed: the check of the statement of a type that states its niche meets an incomplete class"
  "In instantiation of .struct foundation::core::detail::IncompleteCheckedClass<LaterBox>."
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option.")
# A door that gives a class whose state reflection does not show, such as a
# class that holds only an unnamed bit-field: the walk of the doors cannot tell
# if the door gives a value that holds the stated class.  The walk engine stops
# the build and names the class.
foundation_neg_compile_test(neg_core_option_niche_statement_unread_holder
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unshown_holder::Unshown"
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option.")
# A nested class has the access of the class, so each nested class of each
# access passes the arms of the own doors: a static door, a member function
# of a private nested class, a conversion function, a field, a writable
# parameter and a member class template each build or write the empty word.
# On the old walk each of these classes failed only the place of the
# statement.  An incomplete nested class fails closed, and the diagnostic
# names it.
foundation_neg_compile_test(neg_core_option_niche_statement_nested_door
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_door APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_maker
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedMakerSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedMakerSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_maker APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_conversion
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedConversionSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedConversionSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_conversion APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_field
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedFieldSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedFieldSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_field APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_writer
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedWriterSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedWriterSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_writer APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_template
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = NestedTemplateSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = NestedTemplateSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_nested_template APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_option_niche_statement_nested_incomplete
  "static assertion failed: the check of the statement of a type that states its niche meets an incomplete class"
  "In instantiation of .struct foundation::core::detail::IncompleteCheckedClass<NestedLaterSlot::Later>."
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option.")
foundation_neg_compile_test(neg_core_option_niche_statement_constructor_template
  "required for the satisfaction of .BuildsNoEmptyValue<T>. \\[with T = TemplateDoorSlot\\]"
  "the expression .vouches_each_door\\(.*\\(\\^\\^ T\\) \\[with T = TemplateDoorSlot\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_constructor_template APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# A class template outside the base, which the gate forms first.  The mark of
# a statement reads the file of its declaration.  The witness row of
# NicheStatementPlace holds that a place that a caller names does not
# compile.
foundation_neg_compile_test(neg_core_option_niche_statement_class_template
  "required for the satisfaction of .StatedInBase<T>. \\[with T = TemplateSlot<0>\\]"
  "the expression .is_stated_in_base\\(.*\\(\\^\\^ T\\) \\[with T = TemplateSlot<0>\\]. evaluated to .false.")
set_property(TEST neg_core_option_niche_statement_class_template APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
# A class that takes the statement of a base class by inheritance or by a
# using-declaration states nothing, because the niche protocol reads only the
# own members of a class.  So the frame door with_mut, which needs the
# statement, refuses the payload.
foundation_neg_compile_test(neg_core_option_niche_statement_inherited
  "static assertion failed: Option::with_mut: a write through the RefMut can write the empty value of the niche"
  "T = InheritedSlot")
foundation_neg_compile_test(neg_core_option_niche_statement_using
  "static assertion failed: Option::with_mut: a write through the RefMut can write the empty value of the niche"
  "T = UsingSlot")
# A word protocol states that only the empty value of the niche gives the
# empty word (the word of a stated payload of foundation/core/Atomic.h).  The
# gate refuses the statement for a value whose niche states nothing, and a
# statement that is not a niche_statement.
foundation_neg_compile_test(neg_core_atomic_word_statement_unstated_niche
  "required for the satisfaction of .AtomicWordMembers<T>. \\[with T = UnstatedSeat\\]"
  "the expression .word_statement_of\\(.*\\(\\^\\^ T\\) != foundation::core::detail::WordStatement::refused \\[with T = UnstatedSeat\\]. evaluated to .false.")
set_property(TEST neg_core_atomic_word_statement_unstated_niche APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_atomic_word_statement_not_bool
  "required for the satisfaction of .AtomicWordProtocol<T>. \\[with T = CountedSeat\\]"
  "the expression .word_statement_of\\(.*\\(\\^\\^ T\\) != foundation::core::detail::WordStatement::refused \\[with T = CountedSeat\\]. evaluated to .false.")
set_property(TEST neg_core_atomic_word_statement_not_bool APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=4")
foundation_neg_compile_test(neg_core_niche_ref_forge
  "no matching function for call to .foundation::core::niche<foundation::core::Ref<int, ForgeBrand> >::empty\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_core_niche_ref_brace_key
  ".constexpr foundation::core::niche_key<T>::niche_key\\(\\) \\[with T = foundation::core::Ref<int, ForgeBrand>\\]. is private within this context"
  "foundation/core/Choice.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_niche_member_no_key
  "no matching function for call to .SlotNumber::niche_empty\\(\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_core_niche_key_of_other_type
  "cannot convert .const foundation::core::niche_key<SlotNumber>. to .const foundation::core::niche_key<foundation::core::Ref<int, ForgeBrand> >&."
  "initializing argument 1 of .static constexpr T foundation::core::niche<T>::empty\\(")
foundation_neg_compile_test(neg_core_ref_door_forges_null
  ".int\\* foundation::core::Ref<int, ForgeBrand>::object_. is private within this context"
  "foundation/core/Ref.h:[0-9]+:[0-9]+: note: declared private here")
# The door of a Ref is private to the friends that prove each object and each
# brand: a unit that is no friend, a function with the name of a friend in
# another namespace, and a unit that is not the owner of a door class do not
# reach it.  The door of static storage takes no local object.
foundation_neg_compile_test(neg_core_ref_door_private
  "static constexpr foundation::core::Ref<T, Brand> foundation::core::detail::RefDoor::lend\\(T&\\) \\[with Brand = ArenaBrand; T = int\\]. is private within this context"
  "Ref\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_ref_door_lookalike
  "static constexpr foundation::core::Ref<T, Brand> foundation::core::detail::RefDoor::lend\\(T&\\) \\[with Brand = ArenaBrand; T = int\\]. is private within this context"
  "Ref\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_slot_map_ref_door_private
  "static constexpr foundation::core::Ref<T, Brand> foundation::core::SlotMapRefDoor::lend_\\(T&\\) \\[with Brand = ArenaBrand; T = int\\]. is private within this context"
  "SlotMap\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_segment_ref_door_private
  "static constexpr foundation::core::Ref<T, Brand> foundation::core::SegmentRefDoor::lend_\\(T&\\) \\[with Brand = ArenaBrand; T = int\\]. is private within this context"
  "SegmentList\\.h:[0-9]+:[0-9]+: note: declared private here")
# ref_of_static reads from the reflection of an object that the object is in place for the
# whole process.  An object of a function, an object of a thread and an object with a
# destructor are not, and each refusal gives its reason.
foundation_neg_compile_test(neg_core_ref_of_static_local
  "ref_of_static: an object of a function is not in place for the whole process: a local one ends with its block"
  "use of local variable with automatic storage from containing function")
foundation_neg_compile_test(neg_core_ref_of_static_before_the_first_call
  "ref_of_static: an object of a function is not in place for the whole process"
  "a static one starts at the first call.  Put the object at namespace scope")
foundation_neg_compile_test(neg_core_ref_of_static_thread_local
  "ref_of_static: an object of thread storage ends with its thread, and the borrow would outlive it"
  "ref_of_static\\(\\) .with std::meta::info Object = \\^\\^[^;]*each_thread")
foundation_neg_compile_test(neg_core_ref_of_static_thread_local_member
  "ref_of_static: an object of thread storage ends with its thread, and the borrow would outlive it"
  "ref_of_static\\(\\) .with std::meta::info Object = \\^\\^Counter::own")
foundation_neg_compile_test(neg_core_ref_of_static_with_a_destructor
  "ref_of_static: this object has a destructor, so it ends at the exit of the process"
  "hold it in an Immortal of foundation/core/Immortal.h or in a ProcessLazy of fixy/handle/Once.h")
# A holder lends its object with the brand of static storage only to ref_of_static, which
# proves the storage of the holder.
foundation_neg_compile_test(neg_core_immortal_lends_from_a_frame
  "foundation::core::StaticHolderKey::StaticHolderKey\\(\\). is private within this context"
  "Ref\\.h:[0-9]+:[0-9]+: note: declared private here")
# A class of the program with a member lend_static gets no key.
foundation_neg_compile_test(neg_core_ref_of_static_own_holder
  "conversion from .Ref<.anonymous.::OwnHolder,\\[\\.\\.\\.\\]>. to non-scalar type .Ref<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_ref_of_static_own_holder\\.cpp:[0-9]+:[0-9]+: error: ")
# The rule view-escape trusts the brand of static storage only on a borrow of the base.
foundation_neg_compile_test(neg_core_static_brand_on_a_class_of_the_program
  "neg_core_static_brand_on_a_class_of_the_program\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local local"
  "that object ends with the frame of the function")
# The rule view-escape reads that brand as the owner of a borrow, and never as its element.
foundation_neg_compile_test(neg_core_view_of_static_brands_leaves_its_function
  "neg_core_view_of_static_brands_leaves_its_function\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local local"
  "that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_static_keeps_a_view_of_static_brands
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_brands"
  "neg_core_static_keeps_a_view_of_static_brands\\.cpp:[0-9]+:[0-9]+: error")
# The rule also reads the object that an Immortal keeps in its raw words.
foundation_neg_compile_test(neg_core_static_immortal_keeps_a_view
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_keeper"
  "neg_core_static_immortal_keeps_a_view\\.cpp:[0-9]+:[0-9]+: error")
# The rule trusts the brand of a call in the same way.  A local whose class states that
# brand has no loan of the call.
foundation_neg_compile_test(neg_core_ref_of_a_scoped_local_leaves_its_function
  "neg_core_ref_of_a_scoped_local_leaves_its_function\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local local"
  "that object ends with the frame of the function")
# A door takes the loan of an object of the process.  A borrow with a similar form whose
# object can end, or start late, has no brand of static storage, so the door refuses it.
foundation_neg_compile_test(neg_core_list_frame_gives_a_ref_of_a_function_static
  "neg_core_list_frame_gives_a_ref_of_a_function_static\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "give a plain value, a loan of an outer call, or the Ref of ref_of_static for an object of the process")
foundation_neg_compile_test(neg_with_write_view_gives_a_ref_of_a_replaced_payload
  "no matching function for call to .with_write_view\\("
  "required for the satisfaction of .LentValue<")
# The door of the key of the frame doors is private to the door classes of the
# owners above Frame.h: a unit that is no friend and a class with the name of a
# friend in another namespace do not reach it.  The member of the door class
# of each header is private to the owners of that header, so a unit that is no
# owner builds no ViewMut of a brand that it names.
foundation_neg_compile_test(neg_core_frame_door_private
  "static constexpr foundation::core::detail::FrameKey foundation::core::detail::FrameDoor::key\\(\\). is private within this context"
  "Frame\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_frame_door_lookalike
  "static constexpr foundation::core::detail::FrameKey foundation::core::detail::FrameDoor::key\\(\\). is private within this context"
  "Frame\\.h:[0-9]+:[0-9]+: note: declared private here")
foreach(_frame_key_door region:Region array:Array box:Box choice:Choice one_of:OneOf
        window_loan:WindowLoan sort:Sort reduce:Reduce protocol:Protocol aligned_bytes:AlignedBytes
        keyed_mint:KeyedMint paired:Paired)
  string(REPLACE ":" ";" _frame_key_parts "${_frame_key_door}")
  list(GET _frame_key_parts 0 _frame_key_file)
  list(GET _frame_key_parts 1 _frame_key_class)
  foundation_neg_compile_test(neg_core_${_frame_key_file}_frame_key_door_private
    "static constexpr foundation::core::detail::FrameKey foundation::core::${_frame_key_class}FrameKeyDoor::key_\\(\\). is private within this context"
    "neg_core_${_frame_key_file}_frame_key_door_private\\.cpp:[0-9]+:[0-9]+: error")
endforeach()
# The free frame door takes only an owner that owns its run alone (OwnsLentRun
# of foundation/core/Array.h): a class of the base with the friend of a moved
# owner that copies a View, holds a View with no copy, or copies an address of
# its storage meets the refused twin of with_mut.  So does a partial
# specialization or a specialized base that holds a View of a foreign run, and
# an owner of an element that holds a View of a run of its own type.
foreach(_frame_owner_fixture neg_core_frame_owner_copies_a_view neg_core_frame_owner_holds_a_view
        neg_core_frame_owner_copies_a_pointer neg_core_frame_owner_partial_holds_a_view
        neg_core_frame_owner_base_holds_a_view neg_core_frame_owner_element_names_its_run)
  foundation_neg_compile_test(${_frame_owner_fixture}
    "the free frame door takes an owner that owns its run alone"
    "${_frame_owner_fixture}\\.cpp:[0-9]+:[0-9]+: error")
endforeach()
foundation_neg_compile_test(neg_core_niche_ref_outside_specialization
  "no matching function for call to .foundation::core::Ref<Forged, ForgeBrand>::Ref\\(<brace-enclosed initializer list>\\)."
  "no known conversion for argument 1 from .Forged\\*. to .foundation::core::detail::RefNullTag.")
foundation_neg_compile_test(neg_core_option_niche_lifetime_start
  "no matching function for call to .start_as_array<foundation::core::Option<SlotNumber> >"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::core::Option<SlotNumber>\\]")
foundation_neg_compile_test(neg_core_result_lifetime_start
  "no matching function for call to .start_as_array<foundation::core::Result<unsigned int, Code> >"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::core::Result<unsigned int, Code>\\]")
foundation_neg_compile_test(neg_core_result_error_unrelated
  "use of deleted function .foundation::core::Result<T, E>::Result\\(foundation::core::Err<F>\\) \\[with F = Other. T = int. E = Code\\]."
  "the error type does not convert to the error type of this Result: give E a noexcept implicit constructor from F, or convert the error with map_err")
foundation_neg_compile_test(neg_core_result_error_explicit_conversion
  "use of deleted function .foundation::core::Result<T, E>::Result\\(foundation::core::Err<F>\\) \\[with F = Code. T = int. E = NetError\\]."
  "the error type does not convert to the error type of this Result")
foundation_neg_compile_test(neg_core_result_error_throwing_conversion
  "use of deleted function .foundation::core::Result<T, E>::Result\\(foundation::core::Err<F>\\) \\[with F = Code. T = int. E = NetError\\]."
  "give E a noexcept implicit constructor from F")
foundation_neg_compile_test(neg_core_option_from_err
  "use of deleted function .foundation::core::Option<T>::Option\\(foundation::core::Err<F>\\) \\[with F = Code. T = int\\]."
  "a Result carries an error that an Option drops: write std::move\\(result\\).ok\\(\\)")
foundation_neg_compile_test(neg_core_result_from_none
  "use of deleted function .foundation::core::Result<T, E>::Result\\(foundation::core::NoValue\\) \\[with T = int. E = Code\\]."
  "an empty Option has no error for a Result: write std::move\\(option\\).ok_or\\(error\\)")
foundation_neg_compile_test(neg_core_option_ok_or_integer_error
  "no matching function for call to .foundation::core::Option<int>::ok_or\\(int\\)."
  "required for the satisfaction of .ErrorValue<E>. \\[with E = int\\]")
foundation_neg_compile_test(neg_core_try_lvalue_operand
  "static assertion failed: CRUCIBLE_TRY consumes a Result or an Option: give it a temporary or std::move\\(name\\)"
  "in expansion of macro .CRUCIBLE_TRY.")
foundation_neg_compile_test(neg_core_try_non_choice_operand
  "static assertion failed: CRUCIBLE_TRY consumes a Result or an Option: give it a temporary or std::move\\(name\\)"
  "in expansion of macro .CRUCIBLE_TRY.")
foundation_neg_compile_test(neg_core_try_result_in_option_function
  "use of deleted function .foundation::core::Option<T>::Option\\(foundation::core::Err<F>\\) \\[with F = Code. T = int\\]."
  "a Result carries an error that an Option drops")
foundation_neg_compile_test(neg_core_try_option_in_result_function
  "use of deleted function .foundation::core::Result<T, E>::Result\\(foundation::core::NoValue\\) \\[with T = int. E = Code\\]."
  "an empty Option has no error for a Result")
foundation_neg_compile_test(neg_core_try_void_function
  "return-statement with a value, in function returning .void."
  "in expansion of macro .CRUCIBLE_TRY.")
foundation_neg_compile_test(neg_core_try_constructor
  "returning a value from a constructor"
  "in expansion of macro .CRUCIBLE_TRY.")
foundation_neg_compile_test(neg_core_try_twice_on_one_line
  "conflicting declaration .auto&& crucible_try_hold_[0-9]+."
  "in expansion of macro .CRUCIBLE_TRY.")
foundation_neg_compile_test(neg_core_try_unbraced_if
  ".crucible_try_hold_[0-9]+. was not declared in this scope"
  "template argument 1 is invalid"
  "unused variable .crucible_try_hold_[0-9]+.")
foundation_neg_compile_test(neg_core_let_else_non_choice_operand
  "static assertion failed: CRUCIBLE_LET_ELSE consumes a Result or an Option and drops a failure"
  "in expansion of macro .CRUCIBLE_LET_ELSE.")
foundation_neg_compile_test(neg_core_let_else_name_in_early_value
  "neg_core_let_else_name_in_early_value\\.cpp:14:[0-9]+: error: .kept. was not declared in this scope"
  "in definition of macro .CRUCIBLE_LET_ELSE.")
foundation_neg_compile_test(neg_core_let_else_linear_error
  "static assertion failed: CRUCIBLE_LET_ELSE consumes a Result or an Option and drops a failure"
  "in expansion of macro .CRUCIBLE_LET_ELSE.")
foundation_neg_compile_test(neg_core_one_of_single
  "template constraint failure for .template<class \\.\\.\\. Ts>  requires  OneOfAlternatives<Ts \\.\\.\\.> class foundation::core::OneOf."
  "the expression .sizeof \\.\\.\\. \\(Ts \\.\\.\\.\\) >= 2 \\[with Ts = \\{int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_one_of_duplicate
  "template constraint failure for .template<class \\.\\.\\. Ts>  requires  OneOfAlternatives<Ts \\.\\.\\.> class foundation::core::OneOf."
  "the expression .\\(OccursOnce<Ts, Ts \\.\\.\\.> && \\.\\.\\.\\) \\[with Ts = \\{int, long int, int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_one_of_reference
  "template constraint failure for .template<class \\.\\.\\. Ts>  requires  OneOfAlternatives<Ts \\.\\.\\.> class foundation::core::OneOf."
  "the expression .\\(ChoicePayload<Ts> && \\.\\.\\.\\) \\[with Ts = \\{int&, long int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_one_of_non_member_value
  "no matching function for call to .foundation::core::OneOf<int, long int>::OneOf\\(<brace-enclosed initializer list>\\)."
  "the expression .\\(is_same_v<T, Ts> \\|\\| \\.\\.\\.\\) \\[with T = unsigned int. Ts = \\{int, long int\\}\\]. evaluated to .false.")
# The assignment of a sum ends the old alternative before the new one starts, so a
# sum whose alternative moves with code of its class has none.
foundation_neg_compile_test(neg_core_one_of_assignment_of_code
  "use of deleted function .foundation::core::OneOf<Handle, int>& foundation::core::OneOf<Handle, int>::operator=\\("
  "an assignment of a sum ends the old alternative before the new one starts")
foundation_neg_compile_test(neg_core_result_assignment_of_code
  "use of deleted function .foundation::core::Result<Moved, Refusal>& foundation::core::Result<Moved, Refusal>::operator=\\("
  "use of deleted function .foundation::core::detail::ResultSlot<Moved, Refusal>& foundation::core::detail::ResultSlot<Moved, Refusal>::operator=\\("
  "an assignment of a sum ends the old alternative before the new one starts")
foundation_neg_compile_test(neg_core_one_of_no_default
  "no matching function for call to .foundation::core::OneOf<int, long int>::OneOf\\(<brace-enclosed initializer list>\\)."
  "candidate expects 1 argument, 0 provided")
foundation_neg_compile_test(neg_core_one_of_match_missing_arm
  "no matching function for call to .foundation::core::OneOf<int, Code, long int>::match\\(main\\(\\)::<lambda\\(int\\)>, main\\(\\)::<lambda\\(Code\\)>\\)."
  "the expression .sizeof \\.\\.\\. \\(Arms \\.\\.\\.\\) == sizeof \\.\\.\\. \\(Ts \\.\\.\\.\\) \\[with Arms = \\{main::._anon_[0-9]+, main::._anon_[0-9]+\\}. Ts = \\{int, Code, long int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_one_of_match_arm_types
  "no matching function for call to .foundation::core::OneOf<int, Code>::match\\(main\\(\\)::<lambda\\(int\\)>, main\\(\\)::<lambda\\(Code\\)>\\)."
  "the expression .\\(same_as<decltype\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*>\\)\\(\\)\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*&&>\\)\\(\\)\\)\\), decltype\\(\\(declval<[A-Za-z_][A-Za-z0-9_]* \\.\\.\\.\\[0\\]>\\)\\(\\)")
foundation_neg_compile_test(neg_core_one_of_match_returns_reference
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) && \\[with Arms = \\{main\\(\\)::<lambda\\(int\\)>, main\\(\\)::<lambda\\(Code\\)>\\}; Ts = \\{int, Code\\}\\]."
  "the result of the rvalue match borrows no part of the payload, because each alternative ends in its arm")
foundation_neg_compile_test(neg_core_one_of_match_gives_borrow
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) && \\[with Arms = \\{main\\(\\)::<lambda\\(int\\)>, main\\(\\)::<lambda\\(Code\\)>\\}; Ts = \\{int, Code\\}\\]."
  "the result of the rvalue match borrows no part of the payload, because each alternative ends in its arm")
foundation_neg_compile_test(neg_core_one_of_match_arm_takes_reference
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) && \\[with Arms = \\{main\\(\\)::<lambda\\(auto:[0-9]+&&\\)>, main\\(\\)::<lambda\\(Code\\)>\\}; Ts = \\{int, Code\\}\\]."
  "an arm of the rvalue match takes its alternative by value, so it names no object that the match ends")
foundation_neg_compile_test(neg_core_one_of_borrow_match_swapped_arms
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) const & \\[with Arms = \\{main\\(\\)::<lambda\\(Kelvin\\)>, main\\(\\)::<lambda\\(Celsius\\)>\\}; Ts = \\{Celsius, Kelvin\\}\\]."
  "an arm of the borrow match takes the alternative at its position, as a value or a const reference")
foundation_neg_compile_test(neg_core_one_of_is_non_member
  "no matching function for call to .foundation::core::OneOf<int, long int>::is<short int>\\(\\) const."
  "required for the satisfaction of .OccursIn<T, Ts \\.\\.\\.>. \\[with T = short int. Ts = \\{int, long int\\}\\]")
foundation_neg_compile_test(neg_core_one_of_expect_non_member
  "no matching function for call to .foundation::core::OneOf<int, long int>::expect<short int>\\(const char \\[8\\]\\)."
  "required for the satisfaction of .OccursIn<T, Ts \\.\\.\\.>. \\[with T = short int. Ts = \\{int, long int\\}\\]")
foundation_neg_compile_test(neg_core_one_of_get_non_member
  "no matching function for call to .foundation::core::OneOf<int, long int>::get<short int>\\(\\)."
  "required for the satisfaction of .OccursIn<T, Ts \\.\\.\\.>. \\[with T = short int. Ts = \\{int, long int\\}\\]")
foundation_neg_compile_test(neg_core_one_of_get_of_temporary
  "use of deleted function .void foundation::core::OneOf<Ts>::get\\(\\) && \\[with T = int; Refused = \\{\\}; Ts = \\{int, Code\\}\\]."
  "an alternative of a temporary OneOf dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_one_of_bit_cast_forged_tag
  "this bit copy makes a .foundation::core::OneOf<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
# A memcpy, a memset and a member of a union reach the tag of a plain sum
# too, and the checked lifetime start refuses a plain Option over bytes.
foundation_neg_compile_test(neg_core_option_memcpy_forged_tag
  "this copy of bytes writes a .foundation::core::Option<[^>]*>. from bytes of a different type"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_result_memset_forged_tag
  "this copy of bytes writes a .Reply. from bytes of a different type"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_option_union_forged_tag
  "this member of a union is a .foundation::core::Option<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_one_of_union_member_forged_tag
  "this member of a union is a .foundation::core::OneOf<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
# The same byte routes reach the tag of a plain OneOf: a memcpy onto it, a
# memset onto a class that holds it, and a lifetime start over bytes.
foundation_neg_compile_test(neg_core_one_of_memcpy_forged_tag
  "this copy of bytes writes a .Reading. from bytes of a different type"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_one_of_memcpy_forged_tag_by_reference
  "this copy of bytes writes a .Reading. from bytes of a different type"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_one_of_memset_forged_tag
  "this copy of bytes writes a .Frame. from bytes of a different type"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
# A pointer to bytes or to void that can write the bytes of a sum is the view
# of bytes, so no local pointer carries a copy of bytes onto a sum.
foundation_neg_compile_test(neg_core_option_view_through_void_local
  "this conversion makes a pointer that can write the bytes of a .foundation::core::Option<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_one_of_view_through_byte_local
  "this conversion makes a pointer that can write the bytes of a .Reading., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_one_of_lifetime_start
  "no matching function for call to .start_as_array<Reading>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::core::OneOf<")
foundation_neg_compile_test(neg_core_option_plain_lifetime_start
  "no matching function for call to .start_as_array<foundation::core::Option<long unsigned int> >"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::core::Option<long unsigned int>\\]")
foundation_neg_compile_test(neg_core_option_member_lifetime_start
  "no matching function for call to .start_as_array<Record>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = Record\\]")
# Bytes from outside the program give no object of a type with a bit pattern that is no
# value of it (BitValid of foundation/core/Scalar.h).
foundation_neg_compile_test(neg_core_start_over_checked_bits
  "use of deleted function .void foundation::lifetime::start_as_array\\(foundation::core::View<Element, Count>\\)"
  "some bytes are no value of this type, such as a bool of the byte 7")
foundation_neg_compile_test(neg_core_start_over_pointer_bits
  "use of deleted function .void foundation::lifetime::start_as_array\\(Storage\\*, std::size_t\\)"
  "some bytes are no value of this type, such as a bool of the byte 7")
# A linear class, alone and as a member, has no lifetime start over bytes.
foundation_neg_compile_test(neg_core_linear_class_lifetime_start
  "no matching function for call to .start_as_array<Token>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = Token\\]")
foundation_neg_compile_test(neg_core_linear_member_lifetime_start
  "no matching function for call to .start_as_array<Holder>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = Holder\\]")
foundation_neg_compile_test(neg_core_bit_cast_into_one_of
  "no matching function for call to .bit_cast<Reading>\\(ForgedReading\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::OneOf<")
# A cell that threads write takes no plain access to its bytes, alone or as a member
# (HoldsSharedCell of foundation/core/ByteFacts.h).
foundation_neg_compile_test(neg_core_bit_cast_of_an_atomic
  "use of deleted function .void foundation::core::bit_cast\\(const From&\\)"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_decode_of_a_class_with_an_atomic
  "use of deleted function .void foundation::core::decode\\(const From&\\)"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_bytes_of_an_atomic
  "use of deleted function .void foundation::core::bytes\\(const T&\\)"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_bytes_of_a_class_with_an_atomic
  "use of deleted function .void foundation::core::bytes\\(const T&\\) .with T = .*::Row"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_zeroize_of_an_atomic
  "use of deleted function .void foundation::core::zeroize_bytes\\(T&\\)"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_zeroize_of_a_class_with_an_atomic
  "use of deleted function .void foundation::core::zeroize_bytes\\(T&\\) .with T = .*::CountedKey"
  "In a class with a key and such a cell, clear the member with the key words")
# A cell that one thread hands to the next one, and an atomic of the standard library.
foundation_neg_compile_test(neg_core_zeroize_of_a_ring_cell
  "use of deleted function .void foundation::core::zeroize_bytes\\(T&\\) .with T = .*RingCell<"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
foundation_neg_compile_test(neg_core_bytes_of_a_library_atomic
  "use of deleted function .void foundation::core::bytes\\(const T&\\) .with T = .*::Counted"
  "these bytes hold a cell that other threads write, so a plain access of them is a data race")
# Each sum refuses the two bit copies: std::bit_cast through the rule
# forged-tag, and the bit copy door of the Scalar family through BitValid.
foundation_neg_compile_test(neg_core_option_bit_cast_forged_tag
  "this bit copy makes a .foundation::core::Option<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_result_bit_cast_forged_tag
  "this bit copy makes a .foundation::core::Result<[^>]*>., whose bytes hold the tag of a sum"
  "a class that carries the annotation .foundation::core::closed_tag. holds the tag")
foundation_neg_compile_test(neg_core_bit_cast_into_option
  "no matching function for call to .bit_cast<Word>\\(ForgedWords\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::Option<")
foundation_neg_compile_test(neg_core_bit_cast_into_result
  "no matching function for call to .bit_cast<Word>\\(ForgedWords\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::Result<")
# niche_key has no open mark, so the rule specialization-home refuses an
# explicit and a partial specialization of it outside Choice.h.
foundation_neg_compile_test(neg_core_niche_key_explicit_specialization
  "this file specializes the template .foundation::core::niche_key. outside its home .include/foundation/core/Choice\\.h."
  "C\\+\\+ has no orphan rule")
foundation_neg_compile_test(neg_core_niche_key_partial_specialization
  "this file specializes the template .foundation::core::niche_key. outside its home .include/foundation/core/Choice\\.h."
  "C\\+\\+ has no orphan rule")
foundation_neg_compile_test(neg_core_text_niche_key_forged
  "error: redefinition of .class foundation::core::niche_key<T>."
  "Choice\\.h:[0-9]+:[0-9]+: note: previous definition of .class foundation::core::niche_key<T>.")
foundation_neg_compile_test(neg_core_sum_slot_forged_one_of
  "error: .constexpr const std::size_t foundation::core::detail::SumSlotOf<false, Owner, int>::row_size_. is private within this context"
  "Choice\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_one_of_owning_copied
  "use of deleted function .foundation::core::OneOf<Owner, int>::OneOf\\(const foundation::core::OneOf<Owner, int>&\\)."
  "an owning sum is move-only: a copy would duplicate what an alternative owns")
foundation_neg_compile_test(neg_core_one_of_temporary_borrow_match
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) const && \\[with Arms = \\{main\\(\\)::<lambda\\(const int&\\)>, main\\(\\)::<lambda\\(const Code&\\)>\\}. Ts = \\{int, Code\\}\\]."
  "a borrow match of a temporary OneOf gives a reference into an object that the full expression ends")
foundation_neg_compile_test(neg_core_option_temporary_borrow_match
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) const && \\[with OnSome = main\\(\\)::<lambda\\(const int&\\)>. OnNone = main\\(\\)::<lambda\\(\\)>. T = int\\]."
  "a borrow match of a temporary Option gives a reference into an object that the full expression ends")
foundation_neg_compile_test(neg_core_result_temporary_borrow_match
  "use of deleted function .void foundation::core::Result<T, E>::match\\(OnOk&&, OnErr&&\\) const && \\[with OnOk = main\\(\\)::<lambda\\(const int&\\)>. OnErr = main\\(\\)::<lambda\\(const Code&\\)>. T = int. E = Code\\]."
  "a borrow match of a temporary Result gives a reference into an object that the full expression ends")
# A move assignment drops what the target holds, so a sum with a linear
# part has none.
foundation_neg_compile_test(neg_core_option_linear_assign
  "use of deleted function .foundation::core::Option<Token>& foundation::core::Option<Token>::operator=\\(foundation::core::Option<Token>&&\\)."
  "an assignment drops the payload that the Option holds, and a linear payload must not be dropped")
# The rule must-consume refuses the dropped result too, at compile time in
# each build.
foundation_neg_compile_test(neg_core_option_replace_result_dropped
  "ignoring return value of .constexpr foundation::core::Option<T> foundation::core::Option<T>::replace"
  "declared with attribute .nodiscard."
  "the code discards a temporary linear sum, so its payload can drop: main: temporary")
foundation_neg_compile_test(neg_core_result_linear_assign
  "use of deleted function .foundation::core::Result<int, Token>& foundation::core::Result<int, Token>::operator=\\(foundation::core::Result<int, Token>&&\\)."
  "use of deleted function .foundation::core::detail::ResultSlot<int, Token>& foundation::core::detail::ResultSlot<int, Token>::operator=\\(foundation::core::detail::ResultSlot<int, Token>&&\\)."
  "an assignment drops the alternative that the sum holds, and a linear alternative must not be dropped")
# A sum compares only with a sum of its own type, and a floating-point part
# has no compare.
foundation_neg_compile_test(neg_core_option_compare_none
  "use of deleted function .bool foundation::core::operator==\\(const Option<T>&, const Other&\\) \\[with Other = NoValue. T = int\\]."
  "an Option compares only with an Option of its own payload type")
foundation_neg_compile_test(neg_core_option_compare_other_type
  "use of deleted function .bool foundation::core::operator==\\(const Option<T>&, const Other&\\) \\[with Other = Option<long int>. T = int\\]."
  "an Option compares only with an Option of its own payload type")
foundation_neg_compile_test(neg_core_option_compare_long_double
  "no match for .operator==. \\(operand types are .const foundation::core::Option<long double>. and .const foundation::core::Option<long double>.\\)"
  "the expression .compares_at\\(.*\\) \\[with T = long double\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_result_compare_value
  "use of deleted function .bool foundation::core::operator==\\(const Result<T, E>&, const Other&\\) \\[with Other = int. T = int. E = Code\\]."
  "a Result compares only with a Result of its own value and error types")
foundation_neg_compile_test(neg_core_one_of_compare_value
  "use of deleted function .bool foundation::core::operator==\\(const OneOf<Ts>&, const Other&\\) \\[with Other = int. Ts = \\{int, long int\\}\\]."
  "a OneOf compares only with a OneOf of its own alternatives")
# The borrow match of each sum calls its arm through the arm gate call_arm, and
# an arm that writes the sum through a capture meets its deleted twin.  An arm
# that the call gets by name, as a closure or as an object of a class, and an
# arm that takes its payload by value, meet the gate too.
foreach(_sum_arm option_borrow_match_arm_assigns result_borrow_match_arm_moves one_of_borrow_match_arm_assigns
    option_borrow_match_named_arm_assigns option_borrow_match_object_arm_assigns
    option_borrow_match_value_arm_assigns)
  foundation_neg_compile_test(neg_core_${_sum_arm}
    "use of deleted function .constexpr void foundation::core::(call_arm|admit_arm)\\(const Receiver&"
    "an arm of a borrow match reaches a writer of an object of the type of the sum")
endforeach()
# The loop door of an Option carries the annotation borrow_match too, so the
# rule reads the body of a loop over a niche or a plain Option as an arm.
foundation_neg_compile_test(neg_core_option_loop_body_assigns
  "neg_core_option_loop_body_assigns\\.cpp:21:[0-9]+: error: this body of a loop over a sum writes the sum that the loop reads \\(assignment held\\)"
  "the loop gives its body a reference into the sum")
foundation_neg_compile_test(neg_core_option_loop_body_moves
  "neg_core_option_loop_body_moves\\.cpp:16:[0-9]+: error: this body of a loop over a sum writes the sum that the loop reads \\(move held\\)"
  "the loop gives its body a reference into the sum")
foundation_neg_compile_test(neg_core_surface_open_name
  "static assertion failed: the public member constexpr bool Probe::has_value\\(\\) const of Probe is no shared verb, no language protocol and no name of the family list"
  "in expansion of macro .CRUCIBLE_CLOSED_SURFACE.")
foundation_neg_compile_test(neg_core_surface_open_base
  "static assertion failed: the public member Base::raw of Probe is no shared verb, no language protocol and no name of the family list"
  "in expansion of macro .CRUCIBLE_CLOSED_SURFACE.")
foundation_neg_compile_test(neg_core_surface_member_type
  "static assertion failed: the public member Probe<int>::value_type \\{aka int\\} of Probe<int> is no shared verb, no language protocol and no name of the family list"
  "in expansion of macro .CRUCIBLE_CLOSED_SURFACE.")
foundation_neg_compile_test(neg_core_surface_ungranted_dereference
  "static assertion failed: the public member constexpr int Probe::operator\\*\\(\\) const of Probe is no shared verb, no language protocol and no name of the family list"
  "in expansion of macro .CRUCIBLE_CLOSED_SURFACE.")
foundation_neg_compile_test(neg_core_surface_unknown_grant
  "no matching function for call to .closed_surface<Probe, CallProtocol>\\(const foundation::core::TextView&\\)."
  "the expression .\\(\\.\\.\\. && LanguageProtocolGrant<Grants>\\) \\[with Grants = \\{CallProtocol\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_surface_not_class
  "no matching function for call to .closed_surface<int>\\(foundation::core::TextView\\)."
  "the expression .is_class_v<T> \\[with T = int\\]. evaluated to .false.")

# ── The Record family ─────────────────────────────────────────────────
#
# A Record is an aggregate of parts that are objects, not arrays and not
# cv-qualified, with a move that does not throw.  It has no converting
# constructor, and its list initialization refuses a narrowing conversion.
# A structured binding names each part, and at() takes a constant index below
# the count of parts on a named Record only.  == and <=> compare two Records of
# one type only, and only when each part has the operator.  The Pack
# operations take a Pack only, an index below the count, and a type that is
# in the Pack one time.
foundation_test(test_core_record)
crucible_property_test(test_core_record)
foundation_test(test_core_record_oracle)
crucible_property_test(test_core_record_oracle)

# ── The Protocol family ───────────────────────────────────────────────
#
# equal, order, hash, encode, decode and format of a class that derives them
# from its parts, against hand forms of each operation over the same fields.
# The walk refuses a named bit-field.  order refuses a pointer, and the image
# refuses a pointer, a base with one, and a part with no annotation.  decode
# refuses a const member.
foundation_test(test_core_protocol)
crucible_property_test(test_core_protocol)
# The heap parts of the family: the image of a class with a HeapArray and a
# HeapText part against a hand image, its hash against a hand fold, each
# refusal of decode with its offset, and the format.
foundation_test(test_core_protocol_heap)
crucible_property_test(test_core_protocol_heap)
# keyed_hash against the vectors of the official BLAKE3, at run time and in a
# constant evaluation.  It prints the digest line of the hashes of Philox
# inputs (the label output_digest of `loop evidence levels`).  The write of a
# digest line and the heap pad are in the library fixy.
foundation_test(test_core_keyed_hash)
target_link_libraries(test_core_keyed_hash PRIVATE fixy)
set_property(TEST test_core_keyed_hash APPEND PROPERTY LABELS output_digest)
# The arms of the other x86-64 levels in a build with a sanitizer.  The arms of
# v1 and v2 rotate the lanes in other ways than the arm of the build, and the
# masked load of a partial block of v4 gives its bytes to the sanitizer
# (foundation/core/BuiltinAccess.h).  Each program compiles the source of the
# arm itself, so its definition wins over the member of the archive, which has
# the level of the build.
if(_crucible_sanitizers AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foreach(_level IN ITEMS v1 v2 v4)
    foundation_test(test_core_keyed_hash_${_level} test_core_keyed_hash.cpp
                    ${CMAKE_SOURCE_DIR}/src/foundation/core/KeyedHash.cpp)
    target_link_libraries(test_core_keyed_hash_${_level} PRIVATE fixy)
  endforeach()
  target_compile_options(test_core_keyed_hash_v1 PRIVATE -march=x86-64)
  target_compile_options(test_core_keyed_hash_v2 PRIVATE -march=x86-64-v2)
  target_compile_options(test_core_keyed_hash_v4 PRIVATE -march=x86-64-v4)
endif()
# The stable identity image: the stable names of a function and of a list of
# types, each after its count of bytes.
foundation_test(test_core_stable_identity)
foundation_neg_compile_test(neg_core_protocol_equal_bit_field
  "no matching function for call to .equal\\(const HoldsBitField&, const HoldsBitField&\\)."
  "required for the satisfaction of .Equatable<T>. \\[with T = HoldsBitField\\]")
foundation_neg_compile_test(neg_core_protocol_order_pointer
  "no matching function for call to .order\\(const HoldsAddress<const int\\*>&, const HoldsAddress<const int\\*>&\\)."
  "required for the satisfaction of .Orderable<T>. \\[with T = HoldsAddress<const int\\*>\\]")
foundation_neg_compile_test(neg_core_protocol_hash_pointer_part
  "no matching function for call to .hash\\(const HoldsAddress<const int\\*>&\\)."
  "required for the satisfaction of .Hashable<T>. \\[with T = HoldsAddress<const int\\*>\\]")
foundation_neg_compile_test(neg_core_protocol_hash_pointer_leaf
  "no matching function for call to .hash\\(const int\\*&\\)."
  "required for the satisfaction of .Hashable<T>. \\[with T = const int\\*\\]")
foundation_neg_compile_test(neg_core_protocol_hash_pointer_in_base
  "no matching function for call to .hash\\(const DerivedFromView&\\)."
  "required for the satisfaction of .Hashable<T>. \\[with T = DerivedFromView\\]")
foundation_neg_compile_test(neg_core_protocol_encode_unmarked_part
  "no matching function for call to .encode\\(const HoldsUnmarked&, std::remove_reference<foundation::core::ViewMut<std::byte, main\\(\\)::<lambda\\(\\)>, 4>&>::type\\)."
  "required for the satisfaction of .Encodable<T>. \\[with T = HoldsUnmarked\\]")
foundation_neg_compile_test(neg_core_protocol_decode_const_member
  "no matching function for call to .decode<HoldsConst>\\(foundation::core::View<const std::byte, 4>\\)."
  "required for the satisfaction of .Decodable<T>. \\[with T = HoldsConst\\]")
foundation_neg_compile_test(neg_core_protocol_decode_private_member
  "no matching function for call to .decode<LowFlags>\\(foundation::core::View<const std::byte, 1>\\)."
  "required for the satisfaction of .Decodable<T>. \\[with T = LowFlags\\]")
foundation_neg_compile_test(neg_core_protocol_decode_user_constructor
  "no matching function for call to .decode<SmallCount>\\(foundation::core::View<const std::byte, 1>\\)."
  "required for the satisfaction of .Decodable<T>. \\[with T = SmallCount\\]")
foundation_neg_compile_test(neg_core_protocol_heap_decode_without_budget
  "no matching function for call to .decode<HoldsWords>\\(foundation::core::Alloc, foundation::core::View<const std::byte>\\)."
  "decode\\(Marker, Quantity<unit::Byte, long unsigned int>, View<const std::byte>\\)"
  "candidate expects 3 arguments, 2 provided")
foundation_neg_compile_test(neg_core_protocol_heap_decode_raw_budget
  "no matching function for call to .decode<HoldsWords>\\(foundation::core::Alloc, std::size_t, foundation::core::View<const std::byte>\\)."
  "cannot convert .4096. \\(type .std::size_t. \\{aka .long unsigned int.\\}\\) to type .foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>.")
# The float rule of a class with its own ==: a defaulted == over a double
# compares by IEEE 754, so find and the == of an Option refuse the class.  A
# Quantity of a double has no ==, and equal compares its bits.
foundation_neg_compile_test(neg_core_equal_ieee_class_find
  "no matching function for call to .find\\(foundation::core::View<const \\{anonymous\\}::Rate, 2>, \\{anonymous\\}::Rate\\)."
  "CompareKind::equality, 0\\) \\[with T = <unnamed>::Rate\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_equal_ieee_class_option
  "no match for .operator==. \\(operand types are .const foundation::core::Option<\\{anonymous\\}::Rate>. and"
  "CompareKind::equality, 0\\) \\[with T = <unnamed>::Rate\\]. evaluated to .false.")
# The walk reads each member of a union part, so a class whose own == reads a
# double of a union member is refused.
foundation_neg_compile_test(neg_core_equal_ieee_union_option
  "no match for .operator==. \\(operand types are .const foundation::core::Option<\\{anonymous\\}::Rate>. and"
  "CompareKind::equality, 0\\) \\[with T = <unnamed>::Rate\\]. evaluated to .false.")
# The walk trusts the mark equal_parts only on a class of the base, so a class
# outside the base with the mark and a defaulted == over a double is refused.
foundation_neg_compile_test(neg_core_equal_parts_outside_base
  "no match for .operator==. \\(operand types are .const foundation::core::Option<\\{anonymous\\}::Rate>. and"
  "CompareKind::equality, 0\\) \\[with T = <unnamed>::Rate\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_quantity_float_equality
  "no match for .operator==. \\(operand types are .Seconds. \\{aka .foundation::core::Quantity<foundation::core::unit::Second, double>.\\}"
  "the expression .!\\(Float<Rep>\\) \\[with Rep = double\\]. evaluated to .false.")
# The secret rule: a value and an element that hold a secret have no equal and
# no order, also with an own == or <=>, and the refusal names ct::eq.  A class
# of a secret with a trivial copy stops the build at the first walk.
foundation_neg_compile_test(neg_core_equal_secret_value
  "use of deleted function .void foundation::core::equal\\(const T&, const T&\\) \\[with T = Key\\]."
  "compare the bytes of the two secrets with ct::eq of foundation/core/ConstantTime\\.h")
foundation_neg_compile_test(neg_core_equal_secret_element
  "use of deleted function .void foundation::core::equal\\(View<T, Extent>, View<Second, Width>\\) \\[with T = const Session.*\\].: the value holds a secret"
  "compare the bytes of the two secrets with ct::eq of foundation/core/ConstantTime\\.h")
foundation_neg_compile_test(neg_core_order_secret_element
  "use of deleted function .void foundation::core::order\\(View<T, Extent>, View<Second, Width>\\) \\[with T = const Key.*\\].: the value holds a secret"
  "compare the bytes of the two secrets with ct::eq of foundation/core/ConstantTime\\.h")
foundation_neg_compile_test(neg_core_secret_payload_trivial_copy
  "constexpr message: secret_payload: a class carries the annotation secret_payload and has a trivial copy"
  "constexpr message: Key"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The rule of the elements of a byte door reads the type of the element of an
# owner, and not the bytes that hold it: the slots of a FixedList, the bytes of
# a HandoffSlot and the alternatives of a large sum.  Each refusal names the
# kind of the element.
foundation_neg_compile_test(neg_copy_element_list_of_padded
  "no matching function for call to .copy_as_bytes\\(const foundation::core::FixedList<WithGap, 4>&\\)."
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::padded\\]. evaluated to .false.")
foundation_neg_compile_test(neg_copy_element_list_of_addresses
  "no matching function for call to .copy_as_bytes\\(const foundation::core::FixedList<foundation::core::Record<int\\*, int>, 4>&\\)."
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
foundation_neg_compile_test(neg_copy_element_list_of_owner_words
  "no matching function for call to .copy_as_bytes\\(const foundation::core::FixedList<foundation::core::BoxCell<int, Authority>, 4>&\\)."
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
foundation_neg_compile_test(neg_copy_element_slot_of_secret
  "no matching function for call to .copy_as_bytes\\(const foundation::core::HandoffSlot<Key, Filler, Role>&\\)."
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::secret\\]. evaluated to .false.")
foundation_neg_compile_test(neg_copy_element_wide_sum
  "no matching function for call to .copy_as_bytes\\(const foundation::core::OneOf<foundation::core::Record<"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::padded\\]. evaluated to .false.")

# The record of the bytes of a type gives no default answer.  Each type with no
# answer stops the build, and the messages name the class at fault: a union with
# no tag, a class with the address of a table, a leaf type that no rule names, a
# source that a class states by hand, slots whose holder is no class of the base
# with a count, and a class with no definition.
foundation_neg_compile_test(neg_core_byte_facts_open_union
  "constexpr message: byte_facts_of: a value holds a union with no mark closed_tag"
  "constexpr message: NumberOrReal"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_byte_facts_virtual_base
  "constexpr message: byte_facts_of: a class of the value has a virtual function or a virtual base"
  "constexpr message: WithVirtualBase"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_byte_facts_unruled_leaf
  "static assertion failed: byte_facts_of: a value holds bytes of a type that no rule of foundation/core/ByteFacts\\.h names"
  "static assertion failed: <unnamed-float:64>"
  "static assertion failed: HoldsDecimal"
  "static assertion failed: HoldsDecimal::amount")
foundation_neg_compile_test(neg_core_byte_facts_source_by_hand
  "constexpr message: outside_when: a class outside the base states the source of its bytes by hand"
  "constexpr message: BytesOfAFile"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_byte_facts_slots_with_no_count
  "constexpr message: counted_slots: a union of slots stands in no class of the base with a count of its own"
  "constexpr message: OwnList"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_byte_facts_slots_by_hand
  "constexpr message: counted_slots: a union outside the base states that a count tells which of its slots hold a value"
  "constexpr message: NumberOrReal"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
foundation_neg_compile_test(neg_core_byte_facts_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: Later")

foundation_neg_compile_test(neg_core_record_reference_part
  "template constraint failure for .template<class ... Ts>  requires \\(... && RecordElement<Ts>\\) struct foundation::core::Record."
  "the expression .\\(... && RecordElement<Ts>\\) \\[with Ts = \\{int&, int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_const_part
  "template constraint failure for .template<class ... Ts>  requires \\(... && RecordElement<Ts>\\) struct foundation::core::Record."
  "the expression .\\(... && RecordElement<Ts>\\) \\[with Ts = \\{const int, int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_array_part
  "template constraint failure for .template<class ... Ts>  requires \\(... && RecordElement<Ts>\\) struct foundation::core::Record."
  "the expression .\\(... && RecordElement<Ts>\\) \\[with Ts = \\{int.4.\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_throwing_move_part
  "template constraint failure for .template<class ... Ts>  requires \\(... && RecordElement<Ts>\\) struct foundation::core::Record."
  "the expression .\\(... && RecordElement<Ts>\\) \\[with Ts = \\{ThrowingMove\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_narrowing_init
  "narrowing conversion of .300. from .int. to .unsigned char."
  "neg_core_record_narrowing_init.cpp:10")
foundation_neg_compile_test(neg_core_record_from_other_parts
  "conversion from .Record<unsigned char, unsigned char>. to non-scalar type .Record<int, int>. requested"
  "neg_core_record_from_other_parts.cpp:10")
foundation_neg_compile_test(neg_core_record_binding_count
  "only 2 names provided for structured binding"
  "neg_core_record_binding_count.cpp:8")
foundation_neg_compile_test(neg_core_record_equal_needs_equal
  "no match for .operator==. \\(operand types are .const foundation::core::Record<int, NoEquality>. and .const foundation::core::Record<int, NoEquality>.\\)"
  "the expression .\\(Equatable<Ts> && ...\\) \\[with Ts = \\{int, NoEquality\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_equal_long_double_part
  "no match for .operator==. \\(operand types are .const foundation::core::Record<int, long double>. and .const foundation::core::Record<int, long double>.\\)"
  "the expression .\\(Equatable<Ts> && ...\\) \\[with Ts = \\{int, long double\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_equal_other_types
  "no match for .operator==. \\(operand types are .const foundation::core::Record<int, int>. and .const foundation::core::Record<long int, long int>.\\)"
  "neg_core_record_equal_other_types.cpp:9")
foundation_neg_compile_test(neg_core_record_order_other_category
  "no match for .operator<=>. \\(operand types are .const foundation::core::Record<int, SignedOrder>. and .const foundation::core::Record<int, SignedOrder>.\\)"
  "the expression .\\(Orderable<Ts> && ...\\) \\[with Ts = \\{int, SignedOrder\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_record_at_of_rvalue
  "use of deleted function .void foundation::core::Record<Ts>::at\\(foundation::core::StaticIndex<I>\\) && \\[with long unsigned int I = 0. Ts = \\{int, long int\\}\\].: write auto \\[first, second\\] = std::move\\(record\\), because a move of one part drops the others"
  "neg_core_record_at_of_rvalue.cpp:11")
foundation_neg_compile_test(neg_core_record_at_out_of_range
  "no matching function for call to .foundation::core::Record<int, long int>::at\\(foundation::core::StaticIndex<2>\\)."
  "the expression .I < sizeof ... \\(Ts ...\\) \\[with I = 2. Ts = \\{int, long int\\}\\]. evaluated to .false.")
# The hook get<I> of a binding carries the annotation binding_hook, and the
# rule binding-hook of the plugin refuses a direct call of it.
foundation_neg_compile_test(neg_core_record_hook_lvalue_call
  "neg_core_record_hook_lvalue_call\\.cpp:9:[0-9]+: error: this call names the hook .foundation::core::get. of a structured binding, and only a structured binding calls the hook"
  "a direct call is a second form of the access to a part, and a call on an rvalue moves one part out")
foundation_neg_compile_test(neg_core_record_hook_rvalue_call
  "neg_core_record_hook_rvalue_call\\.cpp:11:[0-9]+: error: this call names the hook .foundation::core::get. of a structured binding, and only a structured binding calls the hook"
  "a direct call is a second form of the access to a part, and a call on an rvalue moves one part out")
# A Record that a declaration builds is one store for each cell, and each cell is
# a member of a base.  The borrow check gives the loan of each such store to the
# local, as for a member of a member of a plain struct.
foundation_neg_compile_test(neg_core_record_keeps_a_view_past_its_owner
  "neg_core_record_keeps_a_view_past_its_owner\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in kept"
  "after an assignment of items")
foundation_neg_compile_test(neg_core_nested_struct_keeps_a_view_past_its_owner
  "neg_core_nested_struct_keeps_a_view_past_its_owner\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in kept"
  "after an assignment of items")
foundation_neg_compile_test(neg_core_pack_size_not_a_pack
  "use of invalid variable template .pack_size_v<foundation::core::Record<int, long int> >."
  "required for the satisfaction of .PackType<P>. \\[with P = foundation::core::Record<int, long int>\\]")
foundation_neg_compile_test(neg_core_pack_concat_not_a_pack
  "template constraint failure for .template<class ... Ps>  requires \\(... && PackType<Ps>\\) using foundation::reflect::pack_concat_t"
  "the expression .\\(... && PackType<Ps>\\) \\[with Ps = \\{foundation::reflect::Pack<int>, long int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_pack_at_out_of_range
  "template constraint failure for .template<class ... Ts> template<long unsigned int I>  requires  I < sizeof ... \\(Ts ...\\) using foundation::reflect::detail::PackParts<foundation::reflect::Pack<Ts ...> >::at = typename foundation::reflect::detail::PackAt<[A-Za-z_][A-Za-z0-9_]*, [A-Za-z_][A-Za-z0-9_]* ...>::type."
  "the expression .I < sizeof ... \\(Ts ...\\) \\[with I = 2; Ts = \\{int, long int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_pack_index_of_absent
  "no matching function for call to .foundation::reflect::detail::PackParts<foundation::reflect::Pack<int, long int> >::index_of<char>\\(\\)."
  "required for the satisfaction of .OccursOnce<T, Ts ...>. \\[with T = char; Ts = \\{int, long int\\}\\]")
foundation_neg_compile_test(neg_core_pack_index_of_twice
  "no matching function for call to .foundation::reflect::detail::PackParts<foundation::reflect::Pack<int, long int, int> >::index_of<int>\\(\\)."
  "required for the satisfaction of .OccursOnce<T, Ts ...>. \\[with T = int; Ts = \\{int, long int, int\\}\\]")

# ── The Ref family: the allocation door and Box ───────────────────────
#
# The allocation door takes a Layout, whose doors refuse zero bytes and an
# alignment that is not a power of two.  The run-time path of the size
# classes of the layout agrees with the slots of the classes for each size to
# 2 MiB.  A Box owns one object on the heap and comes only from mint_box,
# which takes the allocation capability.  A copy and a borrow of a temporary
# are refused.
foundation_test(test_core_heap)
foundation_test(test_alloc_size_class)
foundation_test(test_alloc_slot_count)
# The window door of foundation/alloc/Window.h: the ladder under a cap, a map
# that reads no owner, the records inside the region, the fault of a guard
# chunk, and a count of mappings that follows the extents.  The death test of
# the guard chunk runs through the Check family of fixy.  qemu-user gives one
# line of /proc/self/maps for each mprotect call, so the test skips the two
# counts of the lines under the emulator.
foundation_test(test_alloc_chunk_map)
target_link_libraries(test_alloc_chunk_map PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_chunk_map)
# The chunk source of foundation/alloc/Window.h: eight threads of the thread
# door of fixy claim and commit the chunks of one window at the same time, and
# each chunk has one claim.  The tsan preset runs it with no suppression.
foundation_test(test_alloc_chunk_source)
target_link_libraries(test_alloc_chunk_source PRIVATE fixy)
# The claim of an extent of foundation/alloc/Window.h: a commit that finds the
# claim of its own process waits until the winner ends it, and a child of a
# fork takes the claim over the mark of its parent.
foundation_test(test_alloc_extent_claim)
target_link_libraries(test_alloc_extent_claim PRIVATE fixy)
# The rate cell and the facts of the process of foundation/os/WaitBudget.h: a
# new cell holds no rate, the first write fixes the rate, a held rate skips
# the calibration, a lost swap takes the rate of the winner, two hooks that
# race end with one rate, and the process holds a rate through the link of
# the start-up hook of fixy.
foundation_test(test_os_wait_budget)
target_link_libraries(test_os_wait_budget PRIVATE fixy)
# The word waits of foundation/os/WordWait.h: a wait on another value returns,
# and a wake ends the wait of each waiter of a word.
foundation_test(test_os_word_wait)
target_link_libraries(test_os_word_wait PRIVATE fixy)
# The word of a park on its own state (foundation/os/SleeperWord.h): the answers
# of its doors on one thread, and two waiters that sleep until a change.
foundation_test(test_os_sleeper_word)
target_link_libraries(test_os_sleeper_word PRIVATE fixy)
# An enum with a state that gives no answer fits no word, and neither do an enum with two
# names of one number and a number state with a second member.  A changer stores no state
# that a thread waits on, and no number that the enum does not name.
foundation_neg_compile_test(neg_sleeper_word_state_with_no_answer
  "template constraint failure for .template<class State> *requires *SleeperState<State>"
  "required for the satisfaction of .SleeperState<State>. .with State = .*DoorState")
foundation_neg_compile_test(neg_sleeper_word_two_names_of_one_number
  "template constraint failure for .template<class State> *requires *SleeperState<State>"
  "required for the satisfaction of .SleeperState<State>. .with State = .*DoorState")
foundation_neg_compile_test(neg_sleeper_word_state_with_a_second_member
  "template constraint failure for .template<class State> *requires *SleeperState<State>"
  "required for the satisfaction of .SleeperState<State>. .with State = .*PartsLeft")
foundation_neg_compile_test(neg_sleeper_word_change_to_a_waited_state
  "no matching function for call to .foundation::os::SleeperWord<.*DoorState>::change_to<.*DoorState::half_open>"
  "required for the satisfaction of .EndsWaits<kNext>. .with kNext = .*DoorState::half_open")
foundation_neg_compile_test(neg_sleeper_word_change_to_a_number_with_no_name
  "no matching function for call to .foundation::os::SleeperWord<.*DoorState>::change_to<.*DoorState.7>"
  "the expression .foundation::os::detail::is_state.kState. .with kState = .*DoorState.7.. evaluated to .false.")
# The barrier of foundation/os/ProcessBarrier.h: two registrations, a child of a
# fork that runs the barrier with the registration of its parent, and the question
# for one thread behind filters that refuse it.  Such a child reads the folder of
# its threads, and it is not dumpable, so the far host gets no path of that read.
foundation_test(test_os_process_barrier)
crucible_near_target(test_os_process_barrier)
target_link_libraries(test_os_process_barrier PRIVATE fixy)
# The claim registry of foundation/os/ClaimRegistry.h: claims and finds on one
# thread, four racers on eight keys, a waiter that parks on a claim in the
# middle, and a child of a fork that takes a claim of its parent over.
foundation_test(test_os_claim_registry)
target_link_libraries(test_os_claim_registry PRIVATE fixy)
# The dirty chunks of foundation/alloc/Window.h: the census of a release, the
# new life of a take, the stacks of the nodes, and eight threads that send
# chunks through one stack.  The tsan preset runs it with no suppression.
foundation_test(test_alloc_dirty_chunks)
target_link_libraries(test_alloc_dirty_chunks PRIVATE fixy)
# The purge of foundation/alloc/Window.h: a chunk waits one generation, runs
# of adjacent chunks at each end of an extent, a node with 200 chunks, a
# refused decommit through the test door of fixy/os/ChunkSourceTesting.h,
# and four threads beside a purger.  The tsan preset runs it with no
# suppression.  The user mode emulator gives a child no filter of its calls.
foundation_test(test_alloc_chunk_purge)
target_link_libraries(test_alloc_chunk_purge PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_chunk_purge)
# The count of the held memory: a span from its take to the purge, a purged span
# that a take counts again, a span past the largest class, and four threads
# whose takes and returns leave no rest.
foundation_test(test_alloc_held_memory)
target_link_libraries(test_alloc_held_memory PRIVATE fixy)
# The census of a slab (foundation/alloc/FreePages.h) against its definition.
foundation_test(test_alloc_page_census)
target_link_libraries(test_alloc_page_census PRIVATE fixy)
# The box marks of the slabs (foundation/alloc/Metadata.h): a random program over all
# 64 classes beside a purger, with the rule of the marks after each call.
foundation_test(test_alloc_box_marks)
target_link_libraries(test_alloc_box_marks PRIVATE fixy)
# The turns of foundation/alloc/SegmentTurns.h with one thread.  The search of
# test/model/test_model_segment_turns.cpp runs the threads.
foundation_test(test_alloc_segment_turns)
target_link_libraries(test_alloc_segment_turns PRIVATE fixy)
# The ring of foundation/alloc/ReservedRing.h: a run and a wrap, a window, the
# populate of each segment, and a populate thread beside a writer thread that
# wraps the ring.  The tsan preset runs it with no suppression.
foundation_test(test_alloc_reserved_ring)
target_link_libraries(test_alloc_reserved_ring PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_reserved_ring)
# The mint of a ring takes only a mutable record with no destructor, and only
# the Owner of a ring reads its slots.
foundation_neg_compile_test(neg_alloc_reserved_ring_of_const_records
  "no matching function for call to .mint_reserved_ring<const uint64_t"
  "required for the satisfaction of .ReservedRingElement<T>. \\[with T = const long unsigned int\\]")
foundation_neg_compile_test(neg_alloc_reserved_ring_of_records_with_destructor
  "no matching function for call to .mint_reserved_ring<.anonymous.::Counted"
  "required for the satisfaction of .ReservedRingElement<T>. \\[with T = <unnamed>::Counted\\]")
foundation_neg_compile_test(neg_alloc_reserved_ring_window_outside_the_owner
  "is private within this context"
  "ReservedRing<.*>::window_parts")
foundation_neg_compile_test(neg_alloc_reserved_ring_write_outside_the_owner
  "is private within this context"
  "ReservedRing<.*>::try_put_run")
# A write into a ring tests no count: the type of the run bounds it by the least
# capacity of the ring, and the door of a fixed extent bounds the run.
foundation_neg_compile_test(neg_alloc_reserved_ring_run_past_the_least
  "no matching function for call to .foundation::alloc::ReservedRing<.*, 1024>::try_put_run\\("
  "the expression .Most <= Least \\[with Most = 1025; Least = 1024\\]. evaluated to .false.")
foundation_neg_compile_test(neg_alloc_ring_run_of_an_extent_past_its_most
  "no matching function for call to .foundation::alloc::RingRun<long unsigned int, 2>::of\\("
  "the expression .Extent <= Most \\[with Extent = 3; Most = 2\\]. evaluated to .false.")
# The cache of released spans and the owners of pages: the limits of the
# cache, the reuse of a span after the end of an owner, and the zero bytes of
# a mint over a dirty span.
foundation_test(test_alloc_span_cache)
target_link_libraries(test_alloc_span_cache PRIVATE fixy)
# The placement of the pages of a ring, a box and an array: the policy that the
# kernel holds for them, a child of a fork, and a refused bind.
foundation_test(test_alloc_first_touch)
target_link_libraries(test_alloc_first_touch PRIVATE fixy)
# A Locked runs each body under its lock, with_turns gives up after its turns
# while another thread holds the lock, sixteen threads add with no lost add,
# and a take by the holder ends the process.
foundation_test(test_locked)
target_link_libraries(test_locked PRIVATE fixy)
# The door with refuses a body that gives a reference to the guarded value:
# BorrowsOnlyFromCalls refuses the result, so no borrow of the value leaves the lock.
foundation_neg_compile_test(neg_locked_with_gives_a_ref_of_the_value
  "no matching function for call to .foundation::Locked<long unsigned int>::with\\("
  "required for the satisfaction of .LeavesTheLock<foundation::linear::lent_result_t<Body&&, T&> >. \\[with Body = main::._anon_[0-9]+; T = long unsigned int\\]")
# The engine of a budgeted wait of foundation/os/WaitEngine.h, with a counter
# of the test that fakes each gap, and the private read of its counter.
foundation_test(test_os_wait_engine)
target_link_libraries(test_os_wait_engine PRIVATE fixy)
foundation_neg_compile_test(neg_os_wait_engine_counter_read_outside_the_engine
  ".static uint64_t foundation::os::EngineCounter::read_\\(\\). is private within this context"
  "neg_os_wait_engine_counter_read_outside_the_engine\\.cpp:[0-9]+:[0-9]+: error:")
# The zero mint takes only an element whose T{} is zero bytes, and the box
# mint only a build of its own type and an object with no destructor.
foundation_neg_compile_test(neg_alloc_zero_page_array_of_a_nonzero_default
  "no matching function for call to .mint_zero_page_array<.anonymous.::CountFromSeven, 64>"
  "required for the satisfaction of .CanMintZeroPageArray<T, N>.")
foundation_neg_compile_test(neg_alloc_zero_page_array_of_padded_rows
  "no matching function for call to .mint_zero_page_array<.anonymous.::TagThenCount, 64>"
  "required for the satisfaction of .CanMintZeroPageArray<T, N>.")
foundation_neg_compile_test(neg_alloc_page_box_of_another_type
  "no matching function for call to .mint_page_box<uint64_t>"
  "required for the satisfaction of .CanMintPageBox<T, Build>.")
foundation_neg_compile_test(neg_alloc_page_box_with_a_destructor
  "no matching function for call to .mint_page_box<.anonymous.::EndsWithAReport>"
  "required for the satisfaction of .PageObject<T>.")
# A bound of the memory of a type tells the reason and names the class with no bound, and no part
# without a bound of its places has one.
foundation_neg_compile_test(neg_alloc_most_memory_of_an_unbounded_run
  "static assertion failed: a block of this type has a count of the run time, and no class around it states the most rows"
  "static assertion failed: foundation::core::.*HeapArrayState<")
foundation_neg_compile_test(neg_alloc_most_memory_of_a_private_count
  "static assertion failed: this class declares most_rows in a wrong form"
  "static assertion failed: .*Message")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_with_many_starters
  "static assertion failed: bound_part: many threads start or end the contents of this part, and each one has a hand"
  "In instantiation of .consteval foundation::alloc::PartBound foundation::alloc::bound_part\\(\\)")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_with_a_missing_limit
  "static assertion failed: bound_part: the contents of this part share a limit, and the caller gives no such limit"
  "In instantiation of .consteval foundation::alloc::PartBound foundation::alloc::bound_part\\(\\)")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_with_an_unnamed_limit
  "static assertion failed: bound_part: the contents of this part name no shared limit"
  "In instantiation of .consteval foundation::alloc::PartBound foundation::alloc::bound_part\\(\\)")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_of_boxes_with_no_hand
  "static assertion failed: bound_part: the contents of this part hold memory, and a side takes it along"
  "In instantiation of .consteval foundation::alloc::PartBound foundation::alloc::bound_part\\(\\)")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_of_boxes_with_one_hand
  "static assertion failed: bound_part: the contents of this part hold memory, and a side takes it along"
  "In instantiation of .consteval foundation::alloc::PartBound foundation::alloc::bound_part\\(\\)")
foundation_neg_compile_test(neg_alloc_bound_of_a_part_with_no_places
  "no matching function for call to .bound_part<.anonymous.::Endless>"
  "required for the satisfaction of .StatesPlaces<Part>.")
foundation_neg_compile_test(neg_alloc_slots_of_a_hand_with_a_run
  "static assertion failed: the hand holds a run of contents whose count comes at run time"
  "static assertion failed: foundation::core::.*HeapArrayState<")
# An owner whose end runs no code for its object holds no linear value.
foundation_neg_compile_test(neg_alloc_page_box_of_a_linear_value
  "static assertion failed: PageBox: the release of the pages runs no code of the object, so a linear object would be lost"
  "In instantiation of .static foundation::alloc::PageBox<T> foundation::alloc::detail::PageOwnerBuild::box")
foundation_neg_compile_test(neg_core_immortal_of_a_linear_value
  "static assertion failed: Immortal: the object never ends, so no code consumes a linear value that it holds"
  "In instantiation of .foundation::core::Ref<.*> foundation::core::Immortal<T, Proof>::fill")
foundation_neg_compile_test(neg_core_immortal_of_a_copy_over_a_token
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "linear: a class holds a linear part by value and has a copy constructor or a copy assignment that is not deleted"
  "foundation/core/Immortal\\.h:[0-9]+:[0-9]+: error: non-constant condition for static assertion")
# One window has one set of the commit words: a source takes its window by
# move, it does not copy, and a window alone has no door that claims a chunk.
foundation_neg_compile_test(neg_alloc_chunk_source_of_a_borrowed_window
  "use of deleted function .foundation::alloc::ChunkSource::ChunkSource\\(const foundation::alloc::Window&\\)"
  "a source takes its window by move, so one window has one set of commit words")
foundation_neg_compile_test(neg_alloc_chunk_source_copied
  "use of deleted function .foundation::alloc::ChunkSource::ChunkSource\\(const foundation::alloc::ChunkSource&\\)"
  "a source holds the one set of the commit words of its window")
foundation_neg_compile_test(neg_alloc_window_claims_without_its_source
  "class foundation::alloc::Window. has no member named .claim_chunk."
  "neg_alloc_window_claims_without_its_source\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_start_chunk_by_index
  "cannot convert .foundation::alloc::ChunkIndex. .* to .foundation::alloc::ClaimedChunk."
  "neg_alloc_start_chunk_by_index\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_claimed_chunk_copied
  "use of deleted function .*foundation::alloc::ClaimedChunk::ClaimedChunk\\(const foundation::alloc::ClaimedChunk&\\)"
  "a claim is for one start: a copy would start the chunk two times")
# Each write of the window table takes the proof of its one writer, and only
# the owner of the table makes one.
foundation_neg_compile_test(neg_alloc_window_table_writer_outside_its_owner
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = .anonymous.::TableOwner. Role = foundation::alloc::WindowTable.. is private within this context"
  "neg_alloc_window_table_writer_outside_its_owner\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_window_publish_with_no_writer
  "no matching function for call to .publish_host_window\\(foundation::alloc::WindowRecord, foundation::alloc::WindowTable&\\)."
  "neg_alloc_window_publish_with_no_writer\\.cpp:[0-9]+:[0-9]+: error:")
# Each purge of a chunk source takes the proof of its one purger, and only the
# owner of the purger makes one.
foundation_neg_compile_test(neg_alloc_purge_writer_outside_its_owner
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = .anonymous.::PurgeOwner. Role = foundation::alloc::ChunkSourcePurge.. is private within this context"
  "neg_alloc_purge_writer_outside_its_owner\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_purge_with_no_writer
  "no matching function for call to .foundation::alloc::ChunkSource::purge_step\\(\\)."
  "neg_alloc_purge_with_no_writer\\.cpp:[0-9]+:[0-9]+: error:")
# The purge of the host source is a private member, and only the door of the
# one purger of the host reaches it.
foundation_neg_compile_test(neg_alloc_host_purge_outside_its_door
  "static foundation::alloc::PurgeStep foundation::alloc::HostChunkPurge::step_\\(foundation::alloc::FlipNews\\). is private within this context"
  "neg_alloc_host_purge_outside_its_door\\.cpp:[0-9]+:[0-9]+: error:")
# Each change of the start of the memory helper takes the proof of its turn, and
# only the class of the turn makes one.
foundation_neg_compile_test(neg_alloc_helper_turn_outside_its_class
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = foundation::alloc::MemoryHelperTurn. Role = foundation::alloc::MemoryHelperStart.. is private within this context"
  "neg_alloc_helper_turn_outside_its_class\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_helper_start_with_no_turn
  "no matching function for call to .foundation::alloc::HeldMemory::arm\\("
  "neg_alloc_helper_start_with_no_turn\\.cpp:[0-9]+:[0-9]+: error:")
# A heap keeps only a live word of the look as seen, so no child of a fork
# passes over its repair.
foundation_neg_compile_test(neg_alloc_wiped_look_kept_as_seen
  "no match for .operator=. \\(operand types are .foundation::alloc::SeenLook. and .foundation::alloc::LookWord.\\)"
  "neg_alloc_wiped_look_kept_as_seen\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_seen_look_from_the_bits_of_a_number
  ".__builtin_bit_cast. destination type .foundation::alloc::SeenLook. is not trivially copyable"
  "neg_alloc_seen_look_from_the_bits_of_a_number\\.cpp:[0-9]+:[0-9]+: error:")
# A span source takes only the registry that reserve_span_registry makes, so
# no source holds a reservation of more records than a link names.
foundation_neg_compile_test(neg_alloc_span_source_over_a_plain_reservation
  "no matching function for call to .foundation::alloc::SpanSource::SpanSource\\(<brace-enclosed initializer list>\\)."
  "neg_alloc_span_source_over_a_plain_reservation\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_span_registry_outside_its_reserve
  ".foundation::alloc::SpanRegistry::SpanRegistry\\(foundation::os::Reservation&&\\). is private within this context"
  "neg_alloc_span_registry_outside_its_reserve\\.cpp:[0-9]+:[0-9]+: error:")
# The slab heap of foundation/alloc/SlabHeap.h over the records of a window
# of 1 GiB: a Philox sequence of inserts, pops and removals against an oracle,
# with a walk of each link of the tree.
foundation_test(test_alloc_slab_heap)
target_link_libraries(test_alloc_slab_heap PRIVATE fixy)
# The heap state of foundation/alloc/HeapState.h: each class in the order of
# the stack and of the allocations, a Philox order with the census after each
# step, the same layout on the heaps of two threads, the claim through the
# sentinel, and the three bad releases that die at the flush in a child
# process.
foundation_test(test_alloc_heap_state)
target_link_libraries(test_alloc_heap_state PRIVATE fixy)
# The large runs of foundation/alloc/HeapState.h: the runs of each large class
# fill their chunk lowest first, a freed run is the next one that a refill
# takes, a Philox order of the large classes lays out the same on the heaps
# of two threads, and the bad releases of a run die in a child process.
foundation_test(test_alloc_large_runs)
target_link_libraries(test_alloc_large_runs PRIVATE fixy)
# The give-back of the free pages of a heap (foundation/alloc/FreePages.h): for each
# class, the second step gives back each page that only free blocks used, a live
# block keeps its bytes, a refused page goes back later, and the steps change no
# address that a later take gives.  A heap runs one step for each flip of the purge
# epoch, from its next tick or from the end of a task on.  The parts are the steps
# of a heap, the boxes of a heap beside a purger, and the pace of both.
foundation_test(test_alloc_page_return PARTS steps boxes paces)
target_link_libraries(test_alloc_page_return PRIVATE fixy)
# The visits of the purger to the heaps whose thread sleeps (foundation/alloc/HeapState.h):
# the free pages of a sleeping thread and of an ended one go back, a later take gets the
# same addresses, a host with no barrier of the process keeps the pages, stuck threads and
# waiting boxes hold no flip, and a child of a fork ends the visit of its parent.
foundation_test(test_alloc_heaps_at_rest)
target_link_libraries(test_alloc_heaps_at_rest PRIVATE fixy)
# Work with drawn sizes, posts between two threads, ends of threads and forks beside a
# purger that steps with no pause.  The tsan preset runs it with no suppression.
foundation_test(test_alloc_rest_stress)
target_link_libraries(test_alloc_rest_stress PRIVATE fixy)
# The bins of a heap beside a model of the ticks and of the idle bins of large
# blocks (foundation/alloc/HeapState.h): a Philox order of takes and releases of
# all 64 classes, with no flip, with flips and with ends of tasks.
foundation_test(test_alloc_bin_turns)
target_link_libraries(test_alloc_bin_turns PRIVATE fixy)
# The addresses of the blocks of a heap: random takes and releases of all 64
# classes mix the chunks, and after each take the block lies at the alignment
# of its class and overlaps no live block.
foundation_test(test_alloc_slot_addresses)
target_link_libraries(test_alloc_slot_addresses PRIVATE fixy)
# The record table of foundation/alloc/RecordTable.h: a build gives the Built
# that reads its record, the commit stops at the step of the record, a link
# gives back its Built, and eight threads build one table.  The fixtures: a
# Built made from a number, and a read by a raw index, do not compile.
foundation_test(test_alloc_record_table)
target_link_libraries(test_alloc_record_table PRIVATE fixy)
# The state leases of foundation/alloc/RecordLease.h: each edge moves the state
# word, the end of a life steps the generation, a mint on a held record dies
# in a child process, a parked lease resumes, a resume in another state and a
# second resume die, and two threads run lives on disjoint records.  The
# fixtures: an edge with the wrong proofs, a copy of a lease, a mint of a
# state with no edge from the start, and a mint of a record with no cell.
foundation_test(test_alloc_record_lease)
target_link_libraries(test_alloc_record_lease PRIVATE fixy)
foundation_neg_compile_test(neg_alloc_record_lease_edge_not_listed
  "no matching function for call to .*to<.*Spent"
  "neg_alloc_record_lease_edge_not_listed\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_record_lease_copied
  "use of deleted function .foundation::alloc::RecordLease<T, Tag, State>::RecordLease\\(const foundation::alloc::RecordLease<T, Tag, State>&\\)"
  "neg_alloc_record_lease_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_record_lease_mint_past_the_start_edges
  "no matching function for call to .mint_record_lease<.*Spent>"
  "neg_alloc_record_lease_mint_past_the_start_edges\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_record_lease_mint_of_a_record_with_no_cell
  "no matching function for call to .mint_record_lease<.*Held>"
  "neg_alloc_record_lease_mint_of_a_record_with_no_cell\\.cpp:[0-9]+:[0-9]+: error:")
# Only envelope_key_of builds an envelope key, and an envelope is in one
# queue or one outbox at a time.
foundation_neg_compile_test(neg_alloc_envelope_key_from_a_number
  "no matching function for call to .foundation::alloc::EnvelopeKey::EnvelopeKey\\(<brace-enclosed initializer list>\\)."
  "neg_alloc_envelope_key_from_a_number\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_envelope_key_from_its_word
  ".constexpr foundation::alloc::EnvelopeKey::EnvelopeKey\\(foundation::alloc::EnvelopeKeyWord\\). is private within this context"
  "neg_alloc_envelope_key_from_its_word\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_envelope_copied
  "use of deleted function .foundation::alloc::Envelope::Envelope\\(const foundation::alloc::Envelope&\\)."
  "use of deleted function .foundation::core::MpscLink<Node>::MpscLink\\(const foundation::core::MpscLink<Node>&\\)"
  "neg_alloc_envelope_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_record_table_built_from_number
  "is private within this context"
  "neg_record_table_built_from_number\\.cpp:[0-9]+:[0-9]+: error:")
# Only the claim of the envelope table makes the Built of an envelope, so no
# raw word names an envelope.
foundation_neg_compile_test(neg_alloc_envelope_from_a_raw_word
  "Built<T, Tag>::Built\\(uint32_t\\) .with T = foundation::alloc::Envelope. Tag = foundation::alloc::EnvelopeTableTag.* is private within this context"
  "neg_alloc_envelope_from_a_raw_word\\.cpp:[0-9]+:[0-9]+: error:")
# Only the doors of SlabHeap make the proof that a slab is in no heap, a proof
# enters one heap, and only SlabHeap writes the mark of a record.  So one slab
# is in one heap at most.
foundation_neg_compile_test(neg_alloc_detached_slab_from_a_built
  ".constexpr foundation::alloc::DetachedSlab::DetachedSlab\\(foundation::alloc::SlabBuilt\\). is private within this context"
  "neg_alloc_detached_slab_from_a_built\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_detached_slab_copied
  "use of deleted function .foundation::alloc::DetachedSlab::DetachedSlab\\(const foundation::alloc::DetachedSlab&\\).: a detached slab enters one heap"
  "neg_alloc_detached_slab_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_slab_heap_insert_of_a_named_proof
  "use of deleted function .void foundation::alloc::SlabHeap::insert\\(foundation::alloc::SlabView, foundation::alloc::DetachedSlab&\\).: an insert takes the proof that the caller gives up"
  "neg_alloc_slab_heap_insert_of_a_named_proof\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_slab_heap_mark_written_outside_the_heap
  ".constexpr void foundation::alloc::SlabMeta::set_heap_mark\\(foundation::alloc::SlabHeapId\\). is private within this context"
  "neg_alloc_slab_heap_mark_written_outside_the_heap\\.cpp:[0-9]+:[0-9]+: error:")
# A slab heap holds the id of its mark, so no heap has no id, and it lives at
# its place, so no two roots name one tree.
foundation_neg_compile_test(neg_alloc_slab_heap_with_no_id
  "no matching function for call to .foundation::alloc::SlabHeap::SlabHeap\\(<brace-enclosed initializer list>\\)."
  "neg_alloc_slab_heap_with_no_id\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_slab_heap_copied
  "use of deleted function .foundation::alloc::SlabHeap::SlabHeap\\(const foundation::alloc::SlabHeap&\\).: a heap lives at its place"
  "neg_alloc_slab_heap_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_record_table_read_by_index
  "no matching function for call to .foundation::alloc::RecordView<.*>::at\\("
  "neg_record_table_read_by_index\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_record_table_tagged_link_from_words
  "is private within this context"
  "neg_record_table_tagged_link_from_words\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_record_table_copied
  "use of deleted function .foundation::alloc::RecordTable<.*>::RecordTable\\(const foundation::alloc::RecordTable<.*>&\\)"
  "a table holds the one front of the commits of its section")
foundation_neg_compile_test(neg_chunk_voucher_slab_of_index
  "cannot convert .foundation::alloc::ChunkIndex. .* to .foundation::alloc::ChunkBuilt."
  "neg_chunk_voucher_slab_of_index\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_span_voucher_from_word
  "is private within this context"
  "neg_span_voucher_from_word\\.cpp:[0-9]+:[0-9]+: error:")
# The huge spans of foundation/alloc/Spans.h: each class at the alignment of
# 2 MiB and zero, a stacked span zero again at its address, one size mapped
# one time over 1000 takes, the sizes past the classes, the tag of a head
# against a stale head, eight threads on one stack, the poison of a stacked
# span, and the mint of the source of the process.  The fixtures: a NodeSpan
# does not copy, and a temporary NodeSpan gives no view.
foundation_test(test_alloc_spans PARTS cases maps stack)
target_link_libraries(test_alloc_spans PRIVATE fixy)
# The purge of the free spans: the pages after two flips, the parts of a long span, a
# refused decommit, a refused take, and four threads beside a purger.  The tsan preset
# runs it with no suppression.
foundation_test(test_alloc_span_purge PARTS large_spans small_spans cases)
target_link_libraries(test_alloc_span_purge PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_span_purge)
# The blocks that go back by their address alone: each class, the large blocks, the spans, the blocks of
# another thread and of a thread with no heap, and wrong addresses.  The tsan preset runs it with no
# suppression.
foundation_test(test_alloc_address_blocks)
target_link_libraries(test_alloc_address_blocks PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_address_blocks)
# The habit of a program for its large blocks: the written part, the answers that change it and the waits.
foundation_test(test_alloc_block_habit)
target_link_libraries(test_alloc_block_habit PRIVATE fixy)
# A space of the large blocks beside a model of it: each place, each frame bit, the notes, the pass of the
# purge and a full space.
foundation_test(test_alloc_large_space)
target_link_libraries(test_alloc_large_space PRIVATE fixy)
# The slots of such a space: the starts, the frames that a slot keeps, a change of the program, and a random program.
foundation_test(test_alloc_large_slots)
target_link_libraries(test_alloc_large_slots PRIVATE fixy)
# The large blocks of the process: the pages of a block and their purge, a refused reservation, a busy
# space, and a fork in the middle of the start, of a purge step and of the calls of four threads.
foundation_test(test_alloc_large_blocks PARTS starts slots forks pages)
target_link_libraries(test_alloc_large_blocks PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_large_blocks)
# The large blocks of the process in a drawn order, with a pattern in each block: one thread alone, two threads beside the
# purge, and eight threads with blocks of three nodes, a purger and forks.  The nightly entry searches each one with more
# seeds.
foreach(_program IN ITEMS alone pair crowd)
  foundation_test(test_alloc_large_${_program})
  target_link_libraries(test_alloc_large_${_program} PRIVATE fixy)
  crucible_property_test(test_alloc_large_${_program})
endforeach()
# The spans with no stack whose unmap the kernel refuses: a give goes on, a later take gets
# the span, a later unmap or a flip ends it, and four threads share such spans beside a
# purger.  The tsan preset runs it with no suppression.
foundation_test(test_alloc_kept_spans)
target_link_libraries(test_alloc_kept_spans PRIVATE fixy)
crucible_test_reads_emulator(test_alloc_kept_spans)
foundation_neg_compile_test(neg_node_span_copy
  "use of deleted function .*NodeSpan::NodeSpan\\(const foundation::alloc::NodeSpan&\\)"
  "neg_node_span_copy\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_node_span_view_of_temporary
  "use of deleted function .void foundation::alloc::NodeSpan::view\\(\\) &&."
  "neg_node_span_view_of_temporary\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_unwritten_span_view
  "use of deleted function .void foundation::alloc::UnwrittenSpan::view\\(\\) const."
  "neg_unwritten_span_view\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_unwritten_span_as_node_span
  "conversion from .foundation::alloc::UnwrittenSpan. to non-scalar type .const foundation::alloc::NodeSpan. requested"
  "neg_unwritten_span_as_node_span\\.cpp:[0-9]+:[0-9]+: error:")
# The allocation door on the allocator of the base in each build
# (cmake/HeapDoor.cmake).  heap_door_of_the_other_arm holds the object of
# src/foundation/os/Heap.cpp with the arm that the library foundation of this
# build does not take.  fixy_on_hearth gives a test the library fixy on the
# allocator of the base.
#   - When foundation takes that allocator, fixy_on_hearth is fixy, so the
#     tests run on the library of the product.
#   - In a build with AddressSanitizer or ThreadSanitizer,
#     foundation_on_hearth holds each object of foundation with the other
#     arm.  fixy_on_hearth names no target foundation or fixy for the link,
#     because their link takes the arm of the C library.
add_library(heap_door_of_the_other_arm OBJECT ${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp)
target_link_libraries(heap_door_of_the_other_arm PRIVATE crucible_dialect "$<COMPILE_ONLY:foundation>")
add_library(fixy_on_hearth INTERFACE)
get_target_property(_foundation_is_on_hearth foundation ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY})
if(_foundation_is_on_hearth)
  target_link_libraries(fixy_on_hearth INTERFACE fixy)
else()
  crucible_heap_on_hearth_target(heap_door_of_the_other_arm)
  add_library(foundation_on_hearth STATIC
    $<TARGET_OBJECTS:heap_door_of_the_other_arm>
    "$<FILTER:$<TARGET_OBJECTS:foundation>,EXCLUDE,/foundation/os/Heap\\.cpp\\.o$>")
  target_link_libraries(foundation_on_hearth PUBLIC
    crucible_dialect "$<COMPILE_ONLY:foundation>" "$<LINK_LIBRARY:WHOLE_ARCHIVE,foundation_memory>")
  set_target_properties(foundation_on_hearth PROPERTIES LINKER_LANGUAGE CXX)
  target_link_libraries(fixy_on_hearth INTERFACE "$<COMPILE_ONLY:fixy>" "$<TARGET_FILE:fixy>" foundation_on_hearth)
  # The own link options of fixy: its start-up hook.  A generator expression
  # would also give the options of foundation, with its link guard.
  get_target_property(_fixy_link_options fixy INTERFACE_LINK_OPTIONS)
  target_link_options(fixy_on_hearth INTERFACE ${_fixy_link_options})
  add_dependencies(fixy_on_hearth fixy)
endif()
# The owners of the base on that door: each size around 2 MiB at each
# alignment, a block that ends on another thread or in a child of a fork, the
# releases that a wrong count or address ends, and a refused table of the
# spans at a plain door and at a door that can fail.  qemu-user ignores a limit
# of the address space, so the test skips the refused table under the emulator.
add_executable(test_heap_door_on_hearth test_heap_door_on_hearth.cpp)
target_link_libraries(test_heap_door_on_hearth PRIVATE fixy_on_hearth)
target_compile_options(test_heap_door_on_hearth PRIVATE -UNDEBUG)
crucible_test_reads_emulator(test_heap_door_on_hearth)
if(CRUCIBLE_SAN_COMPILE_FLAGS)
  target_compile_options(test_heap_door_on_hearth PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
  target_link_options(test_heap_door_on_hearth PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
endif()
add_test(NAME test_heap_door_on_hearth COMMAND test_heap_door_on_hearth)
set_tests_properties(test_heap_door_on_hearth PROPERTIES LABELS "foundation")
if(CRUCIBLE_TSAN)
  set_tests_properties(test_heap_door_on_hearth PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
endif()
# The refused takes on that door: each request that the first take of a
# process makes to the host, a full window, a full heap table and a refused
# start that eight threads share.  Each door to the host goes to a wrapper of
# the test, which refuses the requests of a case.  The refused takes of a span
# also go through wrappers of the unmap, of the clock and of the sleep.  The names
# are the symbols of the doors of foundation/os/PageSource.h, so a door with another
# signature fails the link of the test.  qemu-user ignores a limit of the
# address space, so the test skips each case with such a limit under the
# emulator.
add_executable(test_alloc_take_refusals test_alloc_take_refusals.cpp)
target_link_libraries(test_alloc_take_refusals PRIVATE fixy_on_hearth)
target_compile_options(test_alloc_take_refusals PRIVATE -UNDEBUG)
crucible_test_reads_emulator(test_alloc_take_refusals)
foreach(_door
    _ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE
    _ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentENS1_2IdINS0_13ReserveCapTagEmEE
    _ZN10foundation2os15reserve_countedENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE
    _ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE
    _ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE
    _ZN10foundation2os11Reservation19advise_wipe_on_forkERKNS0_13ReservedRangeE
    _ZN10foundation2os11Reservation9try_unmapEv
    _ZN10foundation2os13decommit_eachERKNS_4core9FixedListINS0_14CommittedRangeELm64EEERKNS1_7CallRefIDoFvmRKNS7_IDoFvRNS0_11ReservationEEEEEEE
    _ZN10foundation2os21monotonic_nanosecondsEv
    _ZN10foundation2os9sleep_forENS0_15RefusalSleepKeyENS_4core8QuantityINS2_4unit10NanosecondEmEE
    pthread_setspecific)
  target_link_options(test_alloc_take_refusals PRIVATE "-Wl,--wrap=${_door}")
endforeach()
if(CRUCIBLE_SAN_COMPILE_FLAGS)
  target_compile_options(test_alloc_take_refusals PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
  target_link_options(test_alloc_take_refusals PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
endif()
crucible_register_test(test_alloc_take_refusals "foundation" limits flips threads)
# A link that holds the library foundation and a body of the other arm fails
# with a duplicate symbol (test/shape/check_heap_door_link.py).  The test reads
# the link commands of Ninja, so another generator registers no test.
if(CMAKE_GENERATOR MATCHES "Ninja")
  crucible_script_test(NAME heap_door_link_guard
    COMMAND python3 ${CMAKE_SOURCE_DIR}/test/shape/check_heap_door_link.py ${CMAKE_BINARY_DIR} ${CMAKE_MAKE_PROGRAM}
            $<TARGET_OBJECTS:heap_door_of_the_other_arm>)
endif()
# The heap pad of a test with a digest line moves the first block of each size
# class (src/fixy/check/Digest.cpp).  The program prints the offset of each
# block in its page.  The allocator of a sanitizer takes the slots of a class
# in a random order, so the check runs only on the allocator of the base.
if(_foundation_is_on_hearth)
  add_executable(print_first_blocks print_first_blocks.cpp)
  target_link_libraries(print_first_blocks PRIVATE fixy)
  crucible_script_test(NAME heap_pad_moves_each_class
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:print_first_blocks>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_heap_pad.cmake)
  set_tests_properties(heap_pad_moves_each_class PROPERTIES LABELS "foundation")
endif()
# The typed testing door of foundation/heap/HeapScope.h: a scope claims the
# heap of its thread, its blocks of each slab kind lie in chunks of that heap,
# and two scopes of one thread name one heap.  The fixtures: a block does not
# pass to a scope of another brand, a value that names no class does not
# compile, the mint refuses a body whose result names the brand and a body
# that can throw, and the rule brand-escape refuses a block in a static and a
# block in a capture of the result.
foundation_test(test_heap_scope)
target_link_libraries(test_heap_scope PRIVATE fixy)
# The claim cell of foundation/effects/ThreadClaim.h: a free cell goes to the
# first caller, another thread gets false and changes nothing, and of four
# threads that claim one free cell at one time, one gets true.
foundation_test(test_thread_claim)
target_link_libraries(test_thread_claim PRIVATE fixy)
foundation_neg_compile_test(neg_outbox_flushed_made_outside_the_flush
  "foundation::alloc::OutboxFlushed::OutboxFlushed\\(\\).* is private within this context"
  "neg_outbox_flushed_made_outside_the_flush\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_outbox_flushed_copied
  "use of deleted function .foundation::alloc::OutboxFlushed::OutboxFlushed\\(const foundation::alloc::OutboxFlushed&\\)"
  "neg_outbox_flushed_copied\\.cpp:[0-9]+:[0-9]+: error:")
# The flush of the outbox takes the allocation capability: a flush with no tag
# and a flush with the IO tag do not compile.
foundation_neg_compile_test(neg_outbox_flush_without_alloc
  "too few arguments to function .*foundation::alloc::flush_thread_outbox\\(const foundation::core::Alloc&\\)"
  "neg_outbox_flush_without_alloc\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_outbox_flush_with_io_tag
  "invalid initialization of reference of type .const foundation::core::Alloc&."
  "neg_outbox_flush_with_io_tag\\.cpp:[0-9]+:[0-9]+: error:")
# The duty of a thread to end its heap (foundation/alloc/Root.h) does not copy,
# and its begin refuses a caller that keeps no duty.
foundation_neg_compile_test(neg_thread_heap_duty_copied
  "use of deleted function .foundation::alloc::ThreadHeapDuty::ThreadHeapDuty\\(const foundation::alloc::ThreadHeapDuty&\\)"
  "neg_thread_heap_duty_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_thread_heap_duty_discarded
  "ignoring return value of .foundation::alloc::ThreadHeapDuty foundation::alloc::begin_thread_heap\\(\\)."
  "neg_thread_heap_duty_discarded\\.cpp:[0-9]+:[0-9]+: error:")
# A thread that gives its heap up keeps the proof of it, wakes one time with it,
# and reads the word of the watcher only with it.  Only the watcher steps, and
# its step has an idle heap alone (foundation/alloc/HeapSeat.h).
foundation_neg_compile_test(neg_alloc_heap_seat_step_with_no_duty
  "no matching function for call to .foundation::alloc::HeapSeat::try_purge\\(foundation::alloc::SeatEpoch\\)."
  "neg_alloc_heap_seat_step_with_no_duty\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_heap_seat_park_dropped
  "ignoring return value of .foundation::alloc::ParkedHeap foundation::alloc::HeapSeat::park\\(foundation::alloc::SeatEpoch\\) &."
  "neg_alloc_heap_seat_park_dropped\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_heap_seat_wake_of_a_named_proof
  "passing .foundation::alloc::ParkedHeap. as .this. argument discards qualifiers"
  "neg_alloc_heap_seat_wake_of_a_named_proof\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_heap_seat_watch_before_the_park
  "cannot convert .foundation::alloc::HeapSeat. to .const foundation::alloc::ParkedHeap&."
  "neg_alloc_heap_seat_watch_before_the_park\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_heap_seat_purge_copied
  "use of deleted function .foundation::alloc::PurgingHeap::PurgingHeap\\(const foundation::alloc::PurgingHeap&\\).: one step has the heap"
  "neg_alloc_heap_seat_purge_copied\\.cpp:[0-9]+:[0-9]+: error:")
# Only a claimed heap reaches a chunk path: the proof of a claim has no
# constructor outside the test of a heap, and no bit cast builds one.
foundation_neg_compile_test(neg_claimed_heap_made_for_the_sentinel
  "foundation::alloc::ClaimedHeap::ClaimedHeap\\(foundation::alloc::ChunkOwner\\).* is private within this context"
  "neg_claimed_heap_made_for_the_sentinel\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_claimed_heap_from_bytes
  "__builtin_bit_cast.*foundation::alloc::ClaimedHeap.*is not trivially copyable"
  "neg_claimed_heap_from_bytes\\.cpp:[0-9]+:[0-9]+: error:")
# The runs of free pages hold in the frame of the step that found them, and the
# door that gives them back takes the proof of the claim of their heap
# (foundation/alloc/FreePages.h).
foundation_neg_compile_test(neg_alloc_free_pages_copied
  "use of deleted function .foundation::alloc::FreePages::FreePages\\(const foundation::alloc::FreePages&\\).: the runs of free pages hold in the frame of the step that found them"
  "neg_alloc_free_pages_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_alloc_window_pages_returned_with_no_claim
  "invalid initialization of reference of type .const foundation::alloc::ClaimedHeap&. from expression of type .const foundation::alloc::HeapState."
  "neg_alloc_window_pages_returned_with_no_claim\\.cpp:[0-9]+:[0-9]+: error:")
# The inbox of a heap has one consumer: only a HeapState makes the token,
# and a take of an intrusive queue needs the token of its consumer.
foundation_neg_compile_test(neg_heap_inbox_consumer_made_outside_the_heap
  "foundation::alloc::HeapInboxConsumer::HeapInboxConsumer\\(\\).* is private within this context"
  "neg_heap_inbox_consumer_made_outside_the_heap\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_mpsc_queue_take_with_no_consumer
  "no matching function for call to .foundation::core::IntrusiveMpscQueue<.*>::take\\("
  "neg_mpsc_queue_take_with_no_consumer\\.cpp:[0-9]+:[0-9]+: error:")
# A lease of a node does not copy, and its mint takes only the MpscLink
# member of the node as the link.
foundation_neg_compile_test(neg_core_node_lease_copied
  "use of deleted function .foundation::core::NodeLease<Node, Link>::NodeLease\\(const foundation::core::NodeLease<Node, Link>&\\)"
  "neg_core_node_lease_copied\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_core_node_lease_of_a_member_that_is_no_link
  "no matching function for call to .mint_node_lease<.*Node::value>\\("
  "neg_core_node_lease_of_a_member_that_is_no_link\\.cpp:[0-9]+:[0-9]+: error:")
# The raw doors of a heap: private to the door of a HeapScope and to the
# testing door, which takes the Test context.
foundation_neg_compile_test(neg_heap_front_allocate_outside_its_doors
  "foundation::alloc::AddressWord foundation::alloc::HeapFront::allocate\\(foundation::alloc::SizeClass\\).* is private within this context"
  "neg_heap_front_allocate_outside_its_doors\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_raw_heap_with_a_background_context
  "cannot convert .foundation::effects::Bg. to .const foundation::effects::Test&."
  "neg_raw_heap_with_a_background_context\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_raw_heap_write_with_a_background_context
  "cannot convert .foundation::effects::Bg. to .const foundation::effects::Test&."
  "neg_raw_heap_write_with_a_background_context\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_heap_scope_release_into_other_brand
  "no matching function for call to .foundation::heap::HeapScope<.*>::release\\("
  "neg_heap_scope_release_into_other_brand\\.cpp:[0-9]+:[0-9]+: error:")
# The class of a place states the brand of its scope, and a copy of the place can
# be a local of an inner call.  So a Ref of the copy is no loan of the scope.
foundation_neg_compile_test(neg_heap_scope_ref_of_a_local_place
  "no matching function for call to .read_loan_of_scope\\(foundation::heap::HeapScope<foundation::heap::<lambda\\(\\)> >&, foundation::core::Ref<foundation::heap::HeapPlace<foundation::heap::<lambda\\(\\)> >, foundation::core::ScopedObjectBrand<foundation::heap::<lambda\\(\\)> > >\\)"
  "neg_heap_scope_ref_of_a_local_place\\.cpp:[0-9]+:[0-9]+: error:")
# A block owes its consume, so the drop door does not end it: only the release
# of its scope does.
foundation_neg_compile_test(neg_heap_scope_drop_of_a_block
  "the drop door ends no class that owes a consume at its end"
  "neg_heap_scope_drop_of_a_block\\.cpp:[0-9]+:[0-9]+:")
foundation_neg_compile_test(neg_heap_scope_class_out_of_range
  "no matching function for call to .foundation::alloc::SizeClass::constant<65>\\(\\)."
  "neg_heap_scope_class_out_of_range\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_heap_scope_result_names_brand
  "neg_heap_scope_result_names_brand\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "the result of the body holds a box, a block or the place of the scope, and each of them ends with the scope")
foundation_neg_compile_test(neg_heap_scope_body_can_throw
  "the expression .__is_nothrow_invocable\\(Callee, Arguments \\.\\.\\.\\) \\[with Callee = main::._anon_[0-9]+&&; Arguments = \\{foundation::heap::HeapScope<foundation::heap::._anon_[0-9]+>&\\}\\]. evaluated to .false."
  "neg_heap_scope_body_can_throw\\.cpp:[0-9]+:[0-9]+: error:")
# The mint refuses a body that captures by reference an Option of a View, which
# the caller reads after the scope, and the store twin gives the reason.
foundation_neg_compile_test(neg_heap_scope_body_keeps_a_view
  "use of deleted function .void foundation::heap::mint_heap_scope\\(const foundation::core::Alloc&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_heap_scope_block_in_static
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "KeepsBlock::operator\\(\\): kept"
  "holds a linear value, and the end of the process or of the thread ends it with no consume")
foundation_neg_compile_test(neg_heap_scope_block_in_returned_closure
  "neg_heap_scope_block_in_returned_closure\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "the result of the body holds a box, a block or the place of the scope, and each of them ends with the scope")
# A box in the place of a heap scope ends on the thread of the scope and before the
# scope: each fixture takes one route out, and one gate refuses it.
foundation_neg_compile_test(neg_heap_scope_box_in_result
  "neg_heap_scope_box_in_result\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "the result of the body holds a box, a block or the place of the scope, and each of them ends with the scope")
foundation_neg_compile_test(neg_heap_scope_box_in_returned_closure
  "neg_heap_scope_box_in_returned_closure\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "the result of the body holds a box, a block or the place of the scope, and each of them ends with the scope")
foundation_neg_compile_test(neg_heap_scope_box_in_static
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "KeepsBox::operator\\(\\): kept"
  "an object of static or thread storage duration holds a borrow that names no object of static storage")
foundation_neg_compile_test(neg_heap_scope_box_on_other_thread
  "run_joined: the body captures .box. .field __box, type foundation::core::Box<int, foundation::heap::HeapPlace<"
  "The value moves to another thread, and its type is not Sendable")
foundation_neg_compile_test(neg_heap_scope_box_lent_to_thread
  "run_joined: the body captures .box. .field __box, type foundation::core::Box<int, foundation::heap::HeapPlace<"
  "The body uses it on another thread through a borrow that is not const, and its type is not Sendable")
foundation_neg_compile_test(neg_heap_scope_box_into_outer_scope
  "neg_heap_scope_box_into_outer_scope\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .foundation::core::Box<T, Place>::Box\\(foundation::core::Box<T, [A-Za-z]+>&&\\) .with Other = foundation::heap::HeapPlace<"
  "no Box of a different place goes into this one, and each heap scope is a place of its own")
foundation_neg_compile_test(neg_heap_scope_box_into_heap_box
  "neg_heap_scope_box_into_heap_box\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .foundation::core::Box<T, Place>::Box\\(foundation::core::Box<T, [A-Za-z]+>&&\\) .with Other = foundation::heap::HeapPlace<"
  "no Box of a different place goes into this one, and each heap scope is a place of its own")
foundation_neg_compile_test(neg_heap_scope_box_behind_call_ref
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand"
  "neg_heap_scope_box_behind_call_ref\\.cpp:[0-9]+:[0-9]+: error:")
# The scope mint of foundation/permissions/Permission.h: it refuses the erased
# brand and a tag with an effect row, also from the door of the tag, and the
# key of a tag does not build outside the door that the tag names.
foundation_neg_compile_test(neg_scope_permission_erased_brand
  "required for the satisfaction of .IsFreshBrand<Brand>. .with Brand = foundation::brand::DefaultBrand."
  "neg_scope_permission_erased_brand\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_scope_permission_tag_with_row
  "required for the satisfaction of .ScopeMintableTag<Tag>."
  "neg_scope_permission_tag_with_row\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_scope_permission_key_outside_door
  "scope_mint_key<Tag>::scope_mint_key\\(\\) .with Tag = foundation::heap::heap_tag::Owner.. is private within this context"
  "neg_scope_permission_key_outside_door\\.cpp:[0-9]+:[0-9]+: error:")
# The root of foundation/alloc/Root.h in one process: the sentinel before the
# init, the map that the init writes into it, the sentinel of a new thread,
# and the claims of the heap table.  The threads come from the thread door of
# fixy.
foundation_test(test_alloc_root)
target_link_libraries(test_alloc_root PRIVATE fixy)
# The orphan stacks of foundation/alloc/Orphans.h over a table of four fake
# records on two nodes: each node last in first out, the order of a claim
# with a remote orphan only at a full table, and eight threads that claim and
# give back six records with no double hold.
foundation_test(test_alloc_orphans)
target_link_libraries(test_alloc_orphans PRIVATE fixy)
# The life of a heap of foundation/alloc/Root.h: a remote free into an orphan
# that its adopter holds again, the exit hook of a foreign thread, the lend of
# a HeapScope, and a detach in an open scope that dies in a child process.
foundation_test(test_alloc_heap_life)
target_link_libraries(test_alloc_heap_life PRIVATE fixy)
# Threads reuse the heaps of ended threads while the heap table reads full, and
# the run loses no heap.
foundation_test(test_alloc_heap_reuse)
target_link_libraries(test_alloc_heap_reuse PRIVATE fixy)
# The fork of a process that holds the allocator: a child of a fork during the
# init of the root ends with the report and does not spin.
foundation_test(test_alloc_fork)
target_link_libraries(test_alloc_fork PRIVATE fixy)
# The remote free of foundation/alloc/HeapState.h: 63 threads free into one
# heap while its owner drains, the first free of a new thread claims its
# heap, an envelope fills a bin with no bitmap work, envelopes split between
# a bin and the slabs, flush_outbox posts, and a second remote free of one
# block dies at the drain in a child process.
foundation_test(test_alloc_remote)
target_link_libraries(test_alloc_remote PRIVATE fixy)
# The remote free with a full envelope table.  The test writes the count of the
# claimed envelopes through the testing door.
foundation_test(test_alloc_returned_blocks)
target_link_libraries(test_alloc_returned_blocks PRIVATE fixy)
foundation_test(test_core_ref)
crucible_property_test(test_core_ref)
# The holder of foundation/core/Immortal.h: a fill and a read through a Ref,
# no destructor of the payload at the end of the holder, and the two
# refusals in a child process through the Check family of fixy.
foundation_test(test_core_immortal)
target_link_libraries(test_core_immortal PRIVATE fixy)
# The owner of a block whose foreign holder keeps only its address.
foundation_test(test_core_foreign_block)
target_link_libraries(test_core_foreign_block PRIVATE fixy)
# The holder of foundation/core/Seat.h: a loop of steps and the take at its
# end, one move of the payload for each step, one end of each payload, and the
# linear marker of a Seat of a linear payload.
foundation_test(test_core_seat)
target_link_libraries(test_core_seat PRIVATE fixy)
# A step to another payload type, a copy of a Seat and a step of a temporary
# Seat do not compile.  The mint refuses a const payload and a payload whose
# move can throw.
foundation_neg_compile_test(neg_core_seat_step_other_type
  "no matching function for call to .foundation::core::Seat<long unsigned int>::step"
  "required for the satisfaction of .StepOf<Fn, T>.")
foundation_neg_compile_test(neg_core_seat_copy
  "use of deleted function .foundation::core::Seat<T>::Seat.const foundation::core::Seat<T>&."
  "a copy would give the payload a second holder")
foundation_neg_compile_test(neg_core_seat_step_rvalue
  "use of deleted function .void foundation::core::Seat<T>::step.Fn&&. &&"
  "a step of a temporary Seat builds a payload that the full expression ends")
foundation_neg_compile_test(neg_core_seat_mint_const
  "no matching function for call to .mint_seat<const uint64_t>"
  "the expression .!.is_const_v<T>.")
foundation_neg_compile_test(neg_core_seat_mint_throwing_move
  "no matching function for call to .mint_seat"
  "the expression .is_nothrow_move_constructible_v<T>")

# A Link gives its object as a Ref of const through a const Link, and its
# expect of no object ends the process.
foundation_test(test_core_link)
foundation_test(test_core_identity)
foundation_neg_compile_test(neg_core_identity_ordered
  "no match for .operator<."
  "operand types are .const foundation::core::Identity. and .const foundation::core::Identity.")
foundation_neg_compile_test(neg_core_identity_from_integer
  "constexpr foundation::core::Identity::Identity\\([a-z_:0-9]+\\). is private within this context"
  "declared private here")
# A UniqueValue holds a value whose copy and end are those of its bytes, so a
# value that owns something is refused.
foundation_neg_compile_test(neg_core_unique_value_of_an_owner
  "template constraint failure for .template<class T>  requires  UniqueValuePayload<T> class foundation::core::UniqueValue."
  "is_trivially_copy_constructible_v<T> \\[with T = foundation::core::Box<int, foundation::core::Alloc>\\]. evaluated to .false.")
# The empty value of a UniqueValue is a constant, so a payload whose default
# constructor runs code of a caller is refused.
foundation_neg_compile_test(neg_core_unique_value_payload_default_runs_code
  "template constraint failure for .template<class T>  requires  UniqueValuePayload<T> class foundation::core::UniqueValue."
  "StartsWithCode")
# The walk of MoveRunsCode trusts the statement of the type of the code of a
# class only on a class of the base, and only for a template argument of the
# class: a statement outside the base and a statement of another type are no
# statement, and a written move stays code.
foundation_neg_compile_test(neg_core_runs_code_of_outside_the_base
  "neg_core_runs_code_of_outside_the_base\\.cpp:[0-9]+:[0-9]+: error: static assertion failed"
  "a statement outside the base makes a written move no code")
foundation_neg_compile_test(neg_core_runs_code_of_names_no_argument
  "neg_core_runs_code_of_names_no_argument\\.cpp:[0-9]+:[0-9]+: error: static assertion failed"
  "a statement of a type that the class does not hold makes a written move no code")
# The walk of AssignRunsCode reads the same statement under the same two
# conditions, so a written assignment of a class outside the base stays code.
# The check file of Owner.h holds the second condition for the assign event.
foundation_neg_compile_test(neg_core_runs_code_of_assignment_outside_the_base
  "neg_core_runs_code_of_assignment_outside_the_base\\.cpp:[0-9]+:[0-9]+: error: static assertion failed"
  "a statement outside the base makes a written assignment no code")
foundation_test(test_core_box)
crucible_property_test(test_core_box)
# A node that holds a Box of its own type compiles and builds, in each order of
# the first question of a unit (box_self_node.h).  GCC keeps the results of
# constraints in a cache that its garbage collector empties, and a later read
# of the members of a class then checks the constraints of its member
# functions again.  In the default configuration, the unit of the transfer
# walk compiles with a collection at each opportunity from a heap of 70,000 KB,
# so each build empties the cache at each question of that unit.  The headers
# of the unit leave about 77 MB of live heap, so the collections start before
# the unit asks its first question.  A start at an empty heap gives the unit
# the same 443 collections, and it adds 5,000 more inside the headers, which
# double the time of the compile.  If the live heap of the headers goes below
# 70,000 KB, lower the number.  `g++ -Q` prints each collection.  The other
# units compile with the usual settings of the compiler.
foundation_test(test_core_box_self_node test_core_box_self_node.cpp box_self_node_send.cpp box_self_node_owned.cpp
  box_self_node_linear.cpp box_self_node_droppable.cpp box_self_node_build.cpp)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE AND NOT CRUCIBLE_BENCH AND NOT CRUCIBLE_SYNTAX_ONLY)
  set_source_files_properties(box_self_node_send.cpp
    PROPERTIES COMPILE_OPTIONS "--param=ggc-min-expand=0;--param=ggc-min-heapsize=70000")
endif()
# The test counts the calls of the allocation door.
foundation_test(test_core_hole)
crucible_counted_heap_test(test_core_hole)

# The arena of the Ref family.  The first poison test reads a View of an
# ended epoch.  The second reads the bytes after the first allocation of a
# new block, before an epoch ends.  Each passes only on the text of the
# report of AddressSanitizer, and only a build with AddressSanitizer
# registers them.
foundation_test(test_core_bump_arena)
foundation_test(test_core_class_fill)
crucible_property_test(test_core_bump_arena)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  foundation_test(test_core_bump_arena_poison)
  set_tests_properties(test_core_bump_arena_poison PROPERTIES
    PASS_REGULAR_EXPRESSION "AddressSanitizer: use-after-poison")
  foundation_test(test_core_bump_arena_poison_new_block)
  set_tests_properties(test_core_bump_arena_poison_new_block PROPERTIES
    PASS_REGULAR_EXPRESSION "AddressSanitizer: use-after-poison")
endif()

# An arena that ends with its last share, and the slots of an arena that own one.
foundation_test(test_core_shared_arena)
target_link_libraries(test_core_shared_arena PRIVATE fixy)
# A slot takes a share and no Ref.  A share does not copy, and each owner of a share can use the
# object on its own thread.
foundation_neg_compile_test(neg_core_kept_slot_takes_a_ref
  "neg_core_kept_slot_takes_a_ref\\.cpp:[0-9]+:[0-9]+: error: cannot convert .foundation::core::Ref<const Kernel, KernelTag>."
  "to .foundation::core::ArenaKept<const Kernel, KernelTag>.")
foundation_neg_compile_test(neg_core_arena_kept_copied
  "use of deleted function .foundation::core::ArenaKept<T, Tag>::ArenaKept\\(const foundation::core::ArenaKept<T, Tag>&\\)"
  "a copy would hide the step that takes a share: call another\\(\\)")
foundation_neg_compile_test(neg_core_shared_arena_make_writable
  "use of deleted function .void foundation::core::SharedArena<Tag>::make\\(Marker, Args&& ...\\) .with T = Kernel. "
  "each owner of a share can use the object on its own thread")
foundation_neg_compile_test(neg_core_shared_arena_make_mutable_part
  "use of deleted function .void foundation::core::SharedArena<Tag>::make\\(Marker, Args&& ...\\) .with T = const .anonymous.::Counted. "
  "each owner of a share can use the object on its own thread")
# A Ref of a share is read after the share ends or changes, a Ref of a slot after the arena of the
# slot, and a Ref of a word after its table.  A View and a reference to one word that came through a
# temporary Ref end at the same points.
foundation_neg_compile_test(neg_core_arena_kept_ref_after_an_assignment
  "neg_core_arena_kept_ref_after_an_assignment\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of held in old"
  "after an assignment of held")
foundation_neg_compile_test(neg_core_arena_kept_ref_after_its_end
  "neg_core_arena_kept_ref_after_its_end\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in late"
  "after the end of the scope of last")
foundation_neg_compile_test(neg_core_arena_kept_view_past_its_scope
  "neg_core_arena_kept_view_past_its_scope\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in words"
  "after the end of the scope of last")
foundation_neg_compile_test(neg_core_arena_kept_view_through_the_star
  "neg_core_arena_kept_view_through_the_star\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in words"
  "after the end of the scope of last")
foundation_neg_compile_test(neg_core_arena_kept_view_past_an_assignment
  "neg_core_arena_kept_view_past_an_assignment\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in words"
  "after an assignment of last")
foundation_neg_compile_test(neg_core_arena_kept_view_past_a_call
  "neg_core_arena_kept_view_past_a_call\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in words"
  "after a call of .*end_share with last")
foundation_neg_compile_test(neg_core_arena_kept_word_past_an_assignment
  "neg_core_arena_kept_word_past_an_assignment\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of last in word"
  "after an assignment of last")
foundation_neg_compile_test(neg_core_kept_slot_ref_after_its_arena
  "neg_core_kept_slot_ref_after_its_arena\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of nodes in late"
  "after the end of the scope of nodes")
foundation_neg_compile_test(neg_core_kept_slot_view_after_its_arena
  "neg_core_kept_slot_view_after_its_arena\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of nodes in late"
  "after the end of the scope of nodes")
foundation_neg_compile_test(neg_core_kept_word_ref_after_its_table
  "neg_core_kept_word_ref_after_its_table\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of table.word in late"
  "after the end of the scope of table")
# Only an object that an arena builds holds a slot, and only a member of the object builds the key of
# the slot.  A slot in each other place would keep its share for ever.
foundation_neg_compile_test(neg_core_kept_slot_on_a_frame
  "use of deleted function .foundation::core::KeptSlot<T, Tag>::KeptSlot\\(\\) .with T = const Kernel. Tag = KernelTag.."
  "a slot takes its holder, which only an arena builds")
foundation_neg_compile_test(neg_core_kept_slot_beside_a_node
  "neg_core_kept_slot_beside_a_node\\.cpp:[0-9]+:[0-9]+: error: "
  "foundation::core::kept_slot_key<Holder, Home>::kept_slot_key\\(\\) .with Holder = Node. Home = NodeTag.. is private within this context")
foundation_neg_compile_test(neg_core_kept_slot_in_a_run
  "neg_core_kept_slot_in_a_run\\.cpp:[0-9]+:[0-9]+: error: "
  "foundation::core::kept_slot_key<Holder, Home>::kept_slot_key\\(\\) .with Holder = Node. Home = NodeTag.. is private within this context")
foundation_neg_compile_test(neg_core_kept_slot_in_an_open_class
  "use of deleted function .foundation::core::KeptSlot<T, Tag>::KeptSlot\\(const foundation::core::kept_slot_key<Holder, Home>&, const Holder&\\) .with Holder = .anonymous.::Open. Home = NodeTag."
  "only the end of an arena releases the share of a slot")
foundation_neg_compile_test(neg_core_kept_slot_in_a_shared_arena
  "use of deleted function .foundation::core::KeptSlot<T, Tag>::KeptSlot\\(const foundation::core::kept_slot_key<Holder, Home>&, const Holder&\\) .with Holder = .anonymous.::Ring. Home = KernelTag."
  "only the end of an arena releases the share of a slot")
foundation_neg_compile_test(neg_core_kept_slot_in_an_epoch
  "use of deleted function .foundation::core::KeptSlot<T, Tag>::KeptSlot\\(const foundation::core::kept_slot_key<Holder, Home>&, const Holder&\\) .with Holder = .anonymous.::Loose. Home = NodeTag."
  "only the end of an arena releases the share of a slot")
# Only the class that holds a word and the list of its replaced shares replaces the share.
foundation_neg_compile_test(neg_core_kept_word_replace_with_no_key
  "neg_core_kept_word_replace_with_no_key\\.cpp:[0-9]+:[0-9]+: error: "
  "foundation::core::kept_word_key<Authority>::kept_word_key\\(\\) .with Authority = .anonymous.::Table.. is private within this context")
# The mint asks the capability of an allocation and a named tag of an arena.
foundation_neg_compile_test(neg_core_mint_shared_arena_no_alloc
  "no matching function for call to .mint_shared_arena<KernelTag>\\(foundation::effects::cap::Nondet, const foundation::core::ArenaBlockSize&\\)."
  "constraints not satisfied")
foundation_neg_compile_test(neg_core_mint_shared_arena_of_no_tag
  "no matching function for call to .mint_shared_arena<Kernel>\\(const foundation::effects::Alloc&, const foundation::core::ArenaBlockSize&\\)."
  "NamedArenaTag")

# The frame of an arena of a family: the stores into the slots of objects of
# its arena, the setter of many slots, a window of a run, a follow of a slot, a
# link to a base, and a parcel.
foundation_test(test_core_arena_frame)
target_link_libraries(test_core_arena_frame PRIVATE fixy)
# A store takes no family Ref from to() and no value of another frame, also a
# window of a run of another frame, a slot takes no store outside a frame,
# also from a member of its holder, and a parcel holds only the runs that the
# frame of its mint sealed.
foundation_neg_compile_test(neg_core_arena_frame_store_family_ref
  "no matching function for call to .foundation::core::ArenaFrame<.*>::store"
  ".foundation::core::Ref<.anonymous.::Base, .anonymous.::TestFamily>. is not derived from .const foundation::core::FrameRef<Made, .anonymous.::TestFamily, foundation::core::<lambda\\(\\)> >.")
foreach(_arena_frame_fixture neg_core_arena_frame_store_across_frames neg_core_arena_frame_run_into_other_frame
        neg_core_arena_frame_window_into_other_frame)
  foundation_neg_compile_test(${_arena_frame_fixture}
    "no matching function for call to .foundation::core::ArenaFrame<.*>::store"
    "mismatched types .foundation::core::<lambda\\(\\)>. and .foundation::core::<lambda\\(\\)>.")
endforeach()
# A follow takes only a holder of its own frame: no FrameRef of another frame
# and no family Ref, each of which can name an object of another arena.
foundation_neg_compile_test(neg_core_arena_frame_follow_other_frame
  "no matching function for call to .foundation::core::ArenaFrame<.*>::follow"
  "is_frame_holder_<.*Holder = foundation::core::FrameRef<.*evaluated to .false.")
foundation_neg_compile_test(neg_core_arena_frame_follow_family_ref
  "no matching function for call to .foundation::core::ArenaFrame<.*>::follow"
  "is_frame_holder_<.*Holder = foundation::core::Ref<.*evaluated to .false.")
# A FrameRef converts only to a FrameRef of a base of its family, of the same
# frame: no downcast, no base of another family, and no other frame.
foundation_neg_compile_test(neg_core_arena_frame_ref_downcast
  "conversion from .FrameRef<.anonymous.::Base,.* to non-scalar type .FrameRef<.anonymous.::Derived,"
  "neg_core_arena_frame_ref_downcast\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_arena_frame_ref_upcast_other_family
  "conversion from .FrameRef<.anonymous.::Mixed,.* to non-scalar type .FrameRef<.anonymous.::ForeignBase,"
  "neg_core_arena_frame_ref_upcast_other_family\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_arena_frame_ref_upcast_across_frames
  "conversion from .FrameRef<.anonymous.::Derived,.*<lambda\\(\\)>>. to non-scalar type .FrameRef<.anonymous.::Base,.*<lambda\\(\\)>>."
  "neg_core_arena_frame_ref_upcast_across_frames\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_arena_frame_run_set_of_other_frame
  "no matching function for call to .foundation::core::ArenaFrame<.*>::store_runs"
  "mismatched types .foundation::core::<lambda\\(\\)>. and .foundation::core::<lambda\\(\\)>.")
# A code that must fill each run of a set gives what its stores gave to the check.
foundation_neg_compile_test(neg_core_arena_frame_run_with_no_store
  "static assertion failed: no store filled the run of the set at this index"
  "the comparison reduces to .\\(1 == 2\\).")
# The write lease of write_array takes only an element of its type, also when
# a value converts to the element.
foundation_neg_compile_test(neg_core_arena_write_lease_other_type
  "use of deleted function .*put"
  "a lease of T takes only a T")
foreach(_arena_frame_fixture neg_core_arena_parcel_seal_of_other_frame neg_core_arena_parcel_body_gives_no_seal)
  foundation_neg_compile_test(${_arena_frame_fixture}
    "no matching function for call to .mint_arena_parcel"
    "required for the satisfaction of .ArenaParcelBody<Body, Family, Fresh>."
    "is_seal_of_<.*evaluated to .false.")
endforeach()
# A plan takes the counts of the indexes of its own scope, each an
# ElementCount, so its parts are the parts of its indexes.
foreach(_arena_frame_fixture neg_core_partition_plan_raw_count neg_core_partition_plan_other_scope)
  foundation_neg_compile_test(${_arena_frame_fixture}
    "no matching function for call to .mint_partition_plan"
    "required for the satisfaction of .CanMintPartitionPlan<CountOf, Scope, Marker, Scratch, Shapes ...>.")
endforeach()
# The plan reads its words in the scratch arena, so a temporary arena binds to
# the deleted twin of the mint.
foundation_neg_compile_test(neg_core_partition_plan_temporary_scratch
  "use of deleted function .*mint_partition_plan"
  "the plan reads its words in the scratch arena: name the arena, so it outlives the plan")
# A partition takes one shape of its plan for each run.
foreach(_arena_frame_fixture neg_core_frame_partition_shape_past_plan neg_core_frame_partition_run_count)
  foundation_neg_compile_test(${_arena_frame_fixture}
    "no matching function for call to .mint_frame_partition"
    "required for the satisfaction of .CanMintFramePartition<Plan, Shapes, sizeof... \\(Ts\\)>.")
endforeach()
foundation_neg_compile_test(neg_core_arena_parcel_outside_frame
  "foundation::core::ArenaParcel<Family, Ts>::ArenaParcel\\(.*. is private within this context"
  "neg_core_arena_parcel_outside_frame\\.cpp:[0-9]+:[0-9]+: error")
foreach(_arena_frame_fixture neg_core_arena_frame_body_gives_a_frame_ref neg_core_arena_frame_body_gives_a_seal)
  foundation_neg_compile_test(${_arena_frame_fixture}
    "no matching function for call to .with_arena_frame"
    "required for the satisfaction of .ArenaFrameResult<")
endforeach()
foundation_neg_compile_test(neg_core_arena_frame_door_private
  "foundation::core::ArenaFrameDoor::open\\(.*. is private within this context"
  "neg_core_arena_frame_door_private\\.cpp:[0-9]+:[0-9]+: error")
# A class that can hold a value of its type argument in raw words, names the
# argument in no part and states no ownership stops the build in each gate of
# a borrow: HoldsNoBorrow, ArenaKeeps and the store gate.
foundation_neg_compile_test(neg_core_raw_words_holds_no_borrow
  "static assertion failed: this class holds raw words \\(an array of bytes or an atomic word\\)"
  "refuse_unstated_raw_words_of_\\(\\) \\[with Class = .anonymous.::RawCell<foundation::core::TextView>\\]")
foundation_neg_compile_test(neg_core_raw_words_arena_keeps
  "static assertion failed: this class holds raw words \\(an array of bytes or an atomic word\\)"
  "refuse_unstated_raw_words_of_\\(\\) \\[with Class = .anonymous.::RawCell<foundation::core::TextView>\\]")
foundation_neg_compile_test(neg_core_raw_words_store_gate
  "static assertion failed: this class holds raw words \\(an array of bytes or an atomic word\\)"
  "refuse_unstated_raw_words_of_\\(\\) \\[with Class = .anonymous.::RawCell<foundation::core::TextView>\\]")
foundation_neg_compile_test(neg_core_arena_frame_box_as_an_lvalue
  "use of deleted function .void foundation::core::with_arena_frame"
  "with_arena_frame takes a Box by move and gives it back")
foundation_neg_compile_test(neg_core_arena_frame_parcel_as_an_lvalue
  "use of deleted function .void foundation::core::with_arena_frame"
  "with_arena_frame takes a parcel by move and gives it back")
foreach(_arena_frame_fixture neg_core_arena_slot_set_outside_a_frame neg_core_arena_slot_member_copies_a_foreign_ref)
  foundation_neg_compile_test(${_arena_frame_fixture}
    ".constexpr void foundation::core::FrameLink<T, Family>::set_\\(.*. is private within this context"
    "${_arena_frame_fixture}\\.cpp:[0-9]+:[0-9]+: error")
endforeach()

# The spare storage of the growable owners (the spare storage of
# foundation/core/Heap.h).  Each program reads a slot of its owner that holds
# no element: a GrowText after a clear, a SmallList on the heap after take_last,
# a SegmentList past its count, and a SlotMap after remove.  Each passes only on
# the text of the report of AddressSanitizer, and only a build with
# AddressSanitizer registers them.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  foreach(_poison_test test_core_grow_text_poison test_core_segment_list_poison test_core_small_list_poison
                       test_core_slot_map_poison)
    foundation_test(${_poison_test})
    set_tests_properties(${_poison_test} PROPERTIES PASS_REGULAR_EXPRESSION "AddressSanitizer: use-after-poison")
  endforeach()
endif()
# The linear twin of the free frame door with_mut, for each owner kind that it
# takes: a body that holds a linear value by value binds to the twin.
foundation_neg_compile_test(neg_core_heap_array_frame_body_holds_a_linear_value
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = HeapArray<int>"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_small_list_frame_body_holds_a_linear_value
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = SmallList<int, 4>"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_fixed_list_frame_body_holds_a_linear_value
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = FixedList<int, 4>"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_fixed_list_frame_body_borrows_a_linear
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = FixedList<int, 4>"
  "A capture by a reference that is not const holds the value too")
# The store check of a frame body (StoresNoBorrowOutside of
# foundation/core/CaptureStore.h): a body that keeps a View or a Ref of its
# frame in a variable that it captures by reference does not compile, at
# each kind of frame door.  The element, Option and Box chain forms are the
# routes of the child move of test_core_owner_probe.cpp, and the view forms
# are the routes of the poison tests above, so these fixtures prove that the
# routes are closed.
foundation_neg_compile_test(neg_core_heap_array_frame_view_kept_past_its_frame
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_heap_array_element_ref_kept_past_its_frame
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_masked_array_element_ref_kept_past_its_frame
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
# The store twin of each element door and each update door of an array
# refuses a body that keeps a Ref of its element in a capture.
foundation_neg_compile_test(neg_core_fixed_array_element_keeps_a_ref
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\(this Owner&, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_fixed_array_const_element_keeps_a_ref
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\(this const Owner&, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_heap_array_const_element_keeps_a_ref
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_heap_array_update_stores_reference
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::update\\(std::size_t, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_masked_array_const_element_keeps_a_ref
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::with_masked\\(uint64_t, Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_masked_array_update_stores_reference
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::update_masked\\(uint64_t, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_option_frame_ref_kept_past_its_frame
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) & \\[with OnSome = main\\(\\)::<lambda\\(auto:[0-9]+\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; Refused = \\{\\}; Fresh = main\\(\\)::<lambda\\(\\)>; T = foundation::core::Box<.anonymous.::Node>\\]."
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_chain_ref_kept_past_its_frame
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) & \\[with OnSome = main\\(\\)::<lambda\\(auto:[0-9]+\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; Refused = \\{\\}; Fresh = main\\(\\)::<lambda\\(\\)>; T = .anonymous.::Link\\]."
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_small_list_view_kept_past_its_frame
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_grow_text_view_kept_past_its_frame
  "use of deleted function .void foundation::core::GrowTextOf<Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
# C++ const does not go through a reference member, a pointer or a mutable
# member, so the store check reads each of them as writable also in a const
# object: a body that calls a const closure that keeps the View (the control
# gives that closure as the body itself), the pointer of [this] of a const
# closure, and a mutable member of a part of a const object.  A capture that
# reaches a class with no visible definition stops the build with its name.
foundation_neg_compile_test(neg_core_store_const_closure_keeps_the_view
  "neg_core_store_const_closure_keeps_the_view\\.cpp:2[0-9]:[0-9]+: error: use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_store_closure_body_keeps_the_view
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_store_pointer_member_of_a_const_object
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_store_mutable_member_of_a_const_part
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
# The caller reads the members of a named body after the call: a mutable member
# of a const body, and a member of a body whose class is a specialization.
foundation_neg_compile_test(neg_core_store_mutable_member_of_a_const_body
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_store_member_of_a_template_body
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
# The next call of a named mutable lambda reads the captures that this call wrote.
foundation_neg_compile_test(neg_core_store_capture_of_a_mutable_lambda
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")
# After the stop of the store check, the check reads as a hit, so the store
# twin of the door binds and gives its reason as one more error.
foundation_neg_compile_test(neg_core_store_capture_reaches_an_incomplete_class
  "a capture of the body reaches a class, and the definition of that class is not visible in this unit"
  "static assertion failed: .anonymous.::Hidden"
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &")
# The store check of a frame body reads the element of an array, so a capture
# of an array of a class that the unit only declares stops the build.
foundation_neg_compile_test(neg_core_store_capture_reaches_an_array_of_an_incomplete_class
  "a capture of the body reaches a class, and the definition of that class is not visible in this unit"
  "static assertion failed: .anonymous.::Hidden"
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &")
# The value door build_at of a FixedArray builds an element in its place, so
# its function holds no state and no argument reaches the array.
foundation_neg_compile_test(neg_core_fixed_array_build_at_fn_with_state
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\("
  "the function of build_at holds no state, so the door sees each value that it reads")
foundation_neg_compile_test(neg_core_fixed_array_build_at_argument_reaches_element
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\("
  "an argument of build_at names the array or an element of it, or holds a reference, a pointer or a borrow of")
# A const reference of the type of a part of the element, whose copy runs a
# constructor: the door cannot read it into its frame as bytes.
foundation_neg_compile_test(neg_core_fixed_array_build_at_part_with_code_copy
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\("
  "an argument of build_at is a const reference of the element type or of the type of a part of it")
# An argument that names an owner of an owner of the array: the walk reads
# each part that the referent holds by value, at each depth.
foundation_neg_compile_test(neg_core_fixed_array_build_at_argument_holds_array_two_deep
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\("
  "an argument of build_at names the array or an element of it, or holds a reference, a pointer or a borrow of")
# An argument of a class that the unit only declares: the walk of the door
# reads no member of it, so it stops the build and names the class
# (foundation/core/TypeWalk.h).
foundation_neg_compile_test(neg_core_fixed_array_build_at_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: later_holder::Later"
  "use of deleted function .void foundation::core::FixedArray<T, N>::build_at\\(")
# The exchange of a HeapArray moves a value into an element with no body.
# A temporary array and a const array have no exchange.
foundation_neg_compile_test(neg_core_heap_array_exchange_on_temporary
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::exchange\\(std::size_t, T\\) &&"
  "an exchange in a temporary HeapArray writes storage that the full expression frees")
foundation_neg_compile_test(neg_core_heap_array_exchange_on_const
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::exchange\\(std::size_t, T\\) const &"
  "a const HeapArray has no writer of its elements")
# The update doors of a HeapArray and of a MaskedArray copy the element out of
# the heap storage and put it back while the array holds the storage, so they
# take only a trivially copyable element: code of a copy or of an assignment
# could free the storage under the slot.
foundation_neg_compile_test(neg_core_heap_array_update_element_code
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::update\\(std::size_t, Body&&\\) &"
  "update of a HeapArray copies the element out of the storage and puts it back while the array holds the")
foundation_neg_compile_test(neg_core_masked_array_update_element_code
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::update_masked\\([a-z:]*uint64_t, Body&&\\) &"
  "update_masked copies the element out of the storage and puts it back while the array holds the storage")
# The position of an object of a BumpArena: only position_of builds one, and
# a temporary arena gives no object of a position.
foundation_neg_compile_test(neg_core_arena_position_built_by_hand
  "constexpr foundation::core::ArenaPosition<T, Brand>::ArenaPosition"
  "is private within this context")
foundation_neg_compile_test(neg_core_arena_position_at_on_temporary
  "use of deleted function .void foundation::core::BumpArena<Brand>::at\\(this foundation::core::BumpArena<Brand>&&"
  "a temporary arena gives back its blocks at the end of the statement")
foundation_neg_compile_test(neg_core_bump_arena_make_on_temporary
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&&, Rest&& ...\\) \\[with T = int; Rest = \\{foundation::core::Alloc, int\\}; Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "a temporary arena gives back its blocks at the end of the statement")
foundation_neg_compile_test(neg_core_bump_arena_make_with_destructor
  "no matching function for call to .foundation::core::BumpArena<Family>::make<Ended>\\(foundation::core::Alloc\\)."
  "the expression .is_trivially_destructible_v<T> \\[with T = Ended\\]. evaluated to .false.")
# The arena and the epoch clear no byte, so each one refuses a type that holds a
# secret, also when the end of the type runs no code.
foundation_neg_compile_test(neg_core_bump_arena_make_of_a_secret
  "no matching function for call to .foundation::core::BumpArena<Family>::make<KeyWord>\\(foundation::core::Alloc\\)."
  "the expression .!\\(HoldsSecret<T>\\) \\[with T = KeyWord\\]. evaluated to .false.")
foundation_neg_compile_test(neg_alloc_epoch_plan_of_a_secret
  "template constraint failure for .template<class ... Planned>  requires \\(... && EpochPlanned<Planned>\\) class foundation::alloc::EpochPlan."
  "the expression .\\(... && EpochPlanned<Planned>\\) \\[with Planned = \\{KeyWord\\}\\]. evaluated to .false.")
# The raw doors of the heap take types that only the storage door names, and the
# members of the storage door are private.  So no code takes storage with no token.
foundation_neg_compile_test(neg_core_raw_heap_take_with_numbers
  "cannot convert .int. to .foundation::core::detail::RawDoorWords::Bytes."
  "initializing argument 1 of .void\\* foundation::core::detail::heap_take_words_\\(RawDoorWords::Bytes, RawDoorWords::Alignment\\).")
foundation_neg_compile_test(neg_core_storage_door_take_from_outside
  "static void\\* foundation::core::detail::StorageDoor::take_by_call_\\(foundation::alloc::Layout\\)"
  "is private within this context")
# The arena ends no object, so make of an arena and of an epoch refuses a type
# that holds a linear value: a linear class, and a class linear by its member.
foundation_neg_compile_test(neg_core_bump_arena_make_linear_token
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::End; Marker = foundation::core::Alloc; Args = \\{\\{anonymous\\}::End\\}; Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an arena ends no object, so a linear value that make builds in it ends with no consume")
foundation_neg_compile_test(neg_core_bump_arena_make_linear_holder
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder; Marker = foundation::core::Alloc; Args = \\{\\{anonymous\\}::Holder\\}; Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an arena ends no object, so a linear value that make builds in it ends with no consume")
foundation_neg_compile_test(neg_alloc_epoch_slot_make_linear_token
  "use of deleted function .void foundation::alloc::EpochSlot<T, Brand>::make\\(this foundation::alloc::EpochSlot<T, Brand>&&, Marker, Args&& ...\\) \\[with Marker = foundation::core::Alloc; Args = \\{\\{anonymous\\}::End\\}; T = \\{anonymous\\}::End; Brand = foundation::alloc::EpochOf<Owner::Scratch>\\]."
  "an arena ends no object, so a linear value that make builds in it ends with no consume")
# An object of an arena lives until the arena or the epoch ends, so it holds no
# borrow of a different owner: a View, a reference to a scalar, an erased Ref, a
# Ref of an epoch in a named arena, a Ref of a second family that the tag of the
# arena does not state, a Ref of a family, a run of a member tag and a Ref of a
# scope in an epoch, and a class outside the base that states the mark of a
# borrow and an arena tag.
foundation_neg_compile_test(neg_core_bump_arena_make_holder_of_a_view
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_make_holder_of_a_scalar_reference
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_make_ref_of_an_epoch
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# The walk of the objects of an arena cannot read a class that is not empty and
# that shows no base and no member.  It gives no answer for such a class: the
# walk engine stops the build and names the class.  The walk for a secret is the
# first one that meets the class, so no door of the arena binds after the stop.
foundation_neg_compile_test(neg_core_bump_arena_make_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unshown_object::Unshown"
  "no matching function for call to .foundation::core::BumpArena<Family>::make<unshown_object::Unshown>\\(foundation::core::Alloc, unshown_object::Unshown\\).")
foundation_neg_compile_test(neg_core_bump_arena_make_ref_of_another_family
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<First>; Brand = First\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# Two arenas can have one named tag, and one of them can end first.  So an object
# of an arena holds no Ref with the tag of its own arena: two arenas of a family,
# the same store through a frame, and the arenas of two objects of one owner.
foundation_neg_compile_test(neg_core_bump_arena_make_ref_of_own_family
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "can have one named tag: link through a slot of a frame, which fills the holder and the target from one arena")
foundation_neg_compile_test(neg_core_arena_frame_make_ref_of_own_family
  "use of deleted function .void foundation::core::ArenaFrame<Family, Fresh>::make\\(Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Family = Family; Fresh = foundation::core::<lambda\\(\\)>\\]."
  "can have one named tag: link through a slot of a frame, which fills the holder and the target from one arena")
foundation_neg_compile_test(neg_core_bump_arena_make_ref_of_own_member_tag
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::Holder. .*Arena = foundation::core::BumpArena<Owner::Values>; Brand = Owner::Values\\]."
  "can have one named tag: link through a slot of a frame, which fills the holder and the target from one arena")
foundation_neg_compile_test(neg_alloc_epoch_slot_make_ref_of_a_family
  "use of deleted function .void foundation::alloc::EpochSlot<T, Brand>::make\\(this foundation::alloc::EpochSlot<T, Brand>&&, Marker, Args&& ...\\) \\[with .*T = \\{anonymous\\}::Holder; Brand = foundation::alloc::EpochOf<Owner::Scratch>\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_alloc_epoch_slot_make_run_of_a_member_tag
  "use of deleted function .void foundation::alloc::EpochSlot<T, Brand>::make\\(this foundation::alloc::EpochSlot<T, Brand>&&, Marker, Args&& ...\\) \\[with .*T = \\{anonymous\\}::Holder; Brand = foundation::alloc::EpochOf<Owner::Scratch>\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_make_marked_borrow
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::OwnRef<int, Family>. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_array_of_views
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::array\\(this Arena&, Marker, std::size_t, const T&\\) \\[with T = foundation::core::View<const int>. .*Arena = foundation::core::BumpArena<Family>; Brand = Family.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_build_array_of_erased_refs
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::build_array\\(this Arena&, Marker, foundation::core::ElementCount, Make&&\\) \\[with T = foundation::core::Ref<int, foundation::brand::DefaultBrand>. .*Arena = foundation::core::BumpArena<Family>; Brand = Family.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# A make that holds a linear value by value binds to the linear twin of
# build_array, which tests no call of the make.
foundation_neg_compile_test(neg_core_bump_arena_build_array_linear_make
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::build_array\\(this Arena&, Marker, foundation::core::ElementCount, Make&&\\) \\[with T = int. .*Arena = foundation::core::BumpArena<Family>; Brand = Family.*\\]."
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_alloc_epoch_slot_make_ref_of_a_scope
  "use of deleted function .void foundation::alloc::EpochSlot<T, Brand>::make\\(this foundation::alloc::EpochSlot<T, Brand>&&, Marker, Args&& ...\\) \\[with .*T = foundation::core::Ref<int, foundation::brand::CallLife<foundation::core::<lambda\\(\\)>, .*>; Brand = foundation::alloc::EpochOf<Owner::Scratch>\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# A slot builds one object: its make takes the slot as an rvalue, and a plan
# takes at most the budget of the tag.
foundation_neg_compile_test(neg_alloc_epoch_slot_make_of_a_named_slot
  "use of deleted function .void foundation::alloc::EpochSlot<T, Brand>::make\\(this foundation::alloc::EpochSlot<T, Brand>&, Marker, Args&& ...\\)"
  "a slot builds one object: give the slot to make as an rvalue, through std::move")
foundation_neg_compile_test(neg_alloc_epoch_plan_past_the_budget
  "call to non-.constexpr. function .void foundation::alloc::detail::epoch_plan_must_fit_the_plan_budget_of_the_tag\\(\\)."
  "planned_bytes_of_\\(\\) \\[with Tag = Owner::Scratch; Plan = foundation::alloc::EpochPlan<long unsigned int>; std::size_t = long unsigned int\\]. called in a constant expression")
foundation_neg_compile_test(neg_alloc_epoch_plan_past_the_plan_budget
  "call to non-.constexpr. function .void foundation::alloc::detail::epoch_plan_must_fit_the_plan_budget_of_the_tag\\(\\)."
  "planned_bytes_of_\\(\\) \\[with Tag = Owner::Scratch; Plan = foundation::alloc::EpochPlan<long unsigned int>; std::size_t = long unsigned int\\]. called in a constant expression")
foundation_neg_compile_test(neg_alloc_epoch_arena_mint_plan_budget_past_the_budget
  "call to non-.constexpr. function .void foundation::alloc::detail::epoch_plan_budget_must_fit_the_budget_of_the_tag\\(\\)."
  "call to consteval function .foundation::alloc::detail::budget_bytes_of_<Owner::Scratch>\\(\\). is not a constant expression"
  "budget_bytes_of_\\(\\) \\[with Tag = Owner::Scratch; std::size_t = long unsigned int\\]. called in a constant expression")
foundation_neg_compile_test(neg_core_epoch_array_of_views
  "use of deleted function .void foundation::alloc::Epoch<Brand>::array\\(this foundation::alloc::Epoch<Brand>&, Marker, std::size_t, const T&\\) \\[with T = foundation::core::View<const int>. .*Brand = foundation::alloc::EpochOf<Owner::Scratch>.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_epoch_build_array_of_erased_refs
  "use of deleted function .void foundation::alloc::Epoch<Brand>::build_array\\(this foundation::alloc::Epoch<Brand>&, Marker, foundation::core::ElementCount, Make&&\\) \\[with T = foundation::core::Ref<int, foundation::brand::DefaultBrand>. .*Brand = foundation::alloc::EpochOf<Owner::Scratch>.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_epoch_build_array_linear_make
  "use of deleted function .void foundation::alloc::Epoch<Brand>::build_array\\(this foundation::alloc::Epoch<Brand>&, Marker, foundation::core::ElementCount, Make&&\\) \\[with T = int. .*Brand = foundation::alloc::EpochOf<Owner::Scratch>.*\\]."
  "the body holds a linear value by value, and the door calls it with no consume")
# A class that states the brand of static storage can have local objects, so to()
# gives an object of it a fresh brand, which is not the brand of static storage.
foundation_neg_compile_test(neg_core_to_of_a_stated_static_brand
  "could not convert .foundation::core::to<, const .anonymous.::Table>\\(table\\). from .Ref<.*foundation::core::<lambda\\(\\)>>. to "
  "to .Ref<.*foundation::core::StaticStorageBrand>.")
# A class that states an arena tag gives a Ref of the tag for each object, so only
# an arena of the tag builds one.  The doors refuse each other class that states the
# tag, and the key of the build does not leave its constructor: a member, a static,
# a second object, a closure, a Ref, a class that is no base and a key made by hand.
foundation_neg_compile_test(neg_core_to_of_a_stated_arena_tag
  "static assertion failed: a class states an arena tag as its brand_type, and code outside the arena can build an object of it"
  "In instantiation of .struct foundation::core::carrier_brand<.anonymous.::Loan, ")
foundation_neg_compile_test(neg_core_to_of_a_product_class_with_branded_arena
  "static assertion failed: a class states an arena tag as its brand_type, and code outside the arena can build an object of it"
  "In instantiation of .struct foundation::core::carrier_brand<.anonymous.::LookAlike, ")
foundation_neg_compile_test(neg_core_immortal_fill_of_a_stated_arena_tag
  "static assertion failed: a class states an arena tag as its brand_type, and code outside the arena can build an object of it"
  "In instantiation of .struct foundation::core::carrier_brand<.anonymous.::Loan, ")
foundation_neg_compile_test(neg_core_build_key_kept_in_a_member
  "use of deleted function .foundation::core::ArenaBuildKey<Tag, T>::ArenaBuildKey\\(foundation::core::ArenaBuildKey<Tag, T>&&\\)"
  "a build key is for one object: the constructor takes it in its place")
foundation_neg_compile_test(neg_core_build_key_kept_in_a_static
  "use of deleted function .foundation::core::ArenaBuildKey<Tag, T>::ArenaBuildKey\\(foundation::core::ArenaBuildKey<Tag, T>&&\\)"
  "a build key is for one object: the constructor takes it in its place")
foundation_neg_compile_test(neg_core_build_key_builds_a_second_object
  "use of deleted function .foundation::core::ArenaBuildKey<Tag, T>::ArenaBuildKey\\(foundation::core::ArenaBuildKey<Tag, T>&&\\)"
  "a build key is for one object: the constructor takes it in its place")
foundation_neg_compile_test(neg_core_build_key_kept_by_a_closure
  "this function stores a borrow of the parameter .*key.* into the object of the member function"
  "the borrowed object can end before the object that keeps the borrow")
# A static closure that captures a parameter by reference, and a static
# reference bound to a parameter.  The first call binds the static to the
# object of its caller, and a later call reads that object after its end, so
# the store walk of the rule view-escape refuses each store.
foundation_neg_compile_test(neg_core_static_closure_of_a_parameter
  "neg_core_static_closure_of_a_parameter\\.cpp:14:[0-9]+: error: this function stores a borrow of the parameter counter into the static look"
  "and the borrowed object can end before the object that keeps the borrow")
foundation_neg_compile_test(neg_core_static_reference_of_a_parameter
  "neg_core_static_reference_of_a_parameter\\.cpp:13:[0-9]+: error: this function stores a borrow of the parameter counter into the static alias"
  "and the borrowed object can end before the object that keeps the borrow")
foundation_neg_compile_test(neg_core_build_key_ref_kept
  "static assertion failed: a Ref of a build key would keep a borrow of the key past the constructor that takes it"
  "In instantiation of .class foundation::core::Ref<foundation::core::ArenaBuildKey<Family, .anonymous.::Node>")
foundation_neg_compile_test(neg_core_build_key_for_a_class_that_is_no_base
  "no matching function for call to .foundation::core::ArenaBuildKey<Family, .anonymous.::Maker>::for_base<.anonymous.::Node>\\(\\)"
  "constraints not satisfied")
foundation_neg_compile_test(neg_core_build_key_made_by_hand
  "foundation::core::ArenaBuildKey<Tag, T>::ArenaBuildKey\\(\\) .with Tag = Family. T = .anonymous.::Node.. is private within this context"
  "neg_core_build_key_made_by_hand\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_core_bump_arena_keeps_a_ref_of_an_arena
  "could not convert .foundation::core::to<, .*BumpArena<Family> ?>\\(short_lived\\)"
  "neg_core_bump_arena_keeps_a_ref_of_an_arena\\.cpp:[0-9]+:[0-9]+: error:")
# A class can state the scope brand of an arena, and a local object of it stands in
# no arena.  So a Ref of the local is no loan of the arena.
foundation_neg_compile_test(neg_core_bump_arena_keeps_a_ref_of_a_local
  "no matching function for call to .foundation::core::BumpArena<foundation::brand::CallLife<foundation::core::<lambda\\(\\)>, main\\(\\)::<lambda\\(Arena&\\)> > >::make<Loan>\\("
  "neg_core_bump_arena_keeps_a_ref_of_a_local\\.cpp:[0-9]+:[0-9]+: error:")
# The brands of an arena: the two mints take a named tag of one kind, a Ref
# of one family does not fit a different family, an arena has no public
# constructor, and the view-escape rule refuses a Ref of a local arena that
# leaves through erase_brand.
foundation_neg_compile_test(neg_core_bump_arena_mint_unmarked_tag
  "no matching function for call to .mint_bump_arena<Unmarked>\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\)."
  "required for the satisfaction of .ArenaBrand<Brand>. \\[with Brand = Unmarked\\]")
foundation_neg_compile_test(neg_core_bump_arena_mint_both_marks
  "no matching function for call to .mint_bump_arena<Both>\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\)."
  "required for the satisfaction of .ArenaBrand<Brand>. \\[with Brand = Both\\]")
foundation_neg_compile_test(neg_core_epoch_arena_mint_family_tag
  "no matching function for call to .mint_epoch_arena<Family>\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\)."
  "required for the satisfaction of .ArenaMemberTag<Tag>. \\[with Tag = Family\\]")
foundation_neg_compile_test(neg_core_epoch_arena_mint_unmarked_tag
  "no matching function for call to .mint_epoch_arena<Unmarked>\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\)."
  "required for the satisfaction of .ArenaMemberTag<Tag>. \\[with Tag = Unmarked\\]")
# The mint of an epoch arena takes a member tag with a budget only, and the
# budget is above zero bytes: a member tag that states no budget and a budget
# of zero bytes do not compile.
foundation_neg_compile_test(neg_alloc_epoch_arena_mint_tag_with_no_budget
  "no matching function for call to .mint_epoch_arena<Owner::Scratch>\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\)."
  "required for the satisfaction of .EpochBudgetTag<Tag>. \\[with Tag = Owner::Scratch\\]")
foundation_neg_compile_test(neg_alloc_epoch_arena_mint_budget_of_zero_bytes
  "call to non-.constexpr. function .void foundation::alloc::detail::epoch_budget_must_be_above_zero_and_at_most_one_tebibyte\\(\\)."
  "call to consteval function .foundation::alloc::detail::budget_bytes_of_<Owner::Scratch>\\(\\). is not a constant expression"
  "budget_bytes_of_\\(\\) \\[with Tag = Owner::Scratch; std::size_t = long unsigned int\\]. called in a constant expression")
# The memory that an owner took first goes only into an arena of its tag.
foundation_neg_compile_test(neg_alloc_epoch_arena_mint_memory_of_another_tag
  "no matching function for call to .mint_epoch_arena<Owner::Large>\\([^\\n]*EpochBacking<Owner::Small>"
  "cannot convert [^\\n]*EpochBacking<Owner::Small>[^\\n]* to type .foundation::alloc::EpochBacking<Owner::Large>&&.")
# The take of a first block with huge pages can wait, so it takes the tag Block
# beside the allocation capability.
foundation_neg_compile_test(neg_core_bump_arena_first_block_without_block
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::Block>\\(const \\{anonymous\\}::BuildCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >; E = foundation::effects::Effect::Block\\]")
foundation_neg_compile_test(neg_core_bump_arena_first_block_alloc_twice
  "no matching function for call to .foundation::core::BumpArena<Family>::try_take_block\\(const foundation::core::Alloc&, const foundation::core::Alloc&"
  "neg_core_bump_arena_first_block_alloc_twice\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_bump_arena_cross_family
  "conversion from .Ref<\\[...\\],Family>. to non-scalar type .Ref<\\[...\\],Other>. requested"
  "neg_core_bump_arena_cross_family\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_bump_arena_public_constructor
  "foundation::core::BumpArena<Brand>::BumpArena\\(foundation::core::ArenaBlockSize\\) \\[with Brand = Family\\]. is private within this context"
  "BumpArena\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_bump_arena_ref_of_dead_arena
  "this function gives back a borrow of the local arena, and that object ends with the frame of the function"
  "neg_core_bump_arena_ref_of_dead_arena\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_ref
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "the end of the scope of with_bump_arena ends the arena, so the result of the body holds no reference")
# Each of these results holds a loan of the arena, and its type names the loan in a
# place that is no type argument of a class: an argument of a union, a union of a local
# class, an argument of a class that encloses the class, a reflection, and a callable
# that gives the loan.
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_union_of_a_loan
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_local_class_with_a_union
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_row_of_a_table
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_loan_by_reflection
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_loan_by_callable
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
# A class takes the type of its member from an argument that shows no loan: one
# fixture for each kind of argument that hides a type (hidden types of
# foundation/core/ScopeMint.h).
foreach(_hiding_argument local_names wrapped_names signature wrapped_signature function_pointer member_pointer
        closure_type local_enumeration wrapped_enumeration enumerator enumeration_of_a_table life_of_a_call
        friend_function)
  foundation_neg_compile_test(neg_core_bump_arena_scope_gives_a_loan_by_${_hiding_argument}
    "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
    "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
endforeach()
# A loan of an outer call leaves the scope of an arena and the frame of an owner.  A
# loan of the inner call, a Ref of a local object and a Ref of an element of a local
# array do not, also when they name the outer call in a brand_type or in an argument.
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_both_loans
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_bump_arena_scope_gives_an_element_of_a_local
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "it names no brand of the arena: give a plain value, or a Ref of the arena of an outer scope")
foundation_neg_compile_test(neg_core_keyed_frame_gives_a_ref_of_a_local
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_core_keyed_frame_gives_an_element_of_a_local
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# The block size of an arena is above zero by its type: a constant of zero
# bytes and a size of run time do not convert to ArenaBlockSize.
foundation_neg_compile_test(neg_core_arena_block_size_zero
  "call to non-.constexpr. function .void foundation::core::detail::arena_block_size_must_be_above_zero\\(\\)."
  "neg_core_arena_block_size_zero\\.cpp:[0-9]+:[0-9]+:")
foundation_neg_compile_test(neg_core_arena_block_size_run_time
  "call to consteval function .foundation::core::ArenaBlockSize\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\(counted\\)\\). is not a constant expression"
  "the value of .counted. is not usable in a constant expression")
foundation_neg_compile_test(neg_core_bump_arena_scope_erase
  "no matching function for call to .erase_brand\\(foundation::core::Ref<int, foundation::brand::CallLife<foundation::core::<lambda\\(\\)>, main\\(\\)::<lambda\\(auto:[0-9]+&\\)> > >\\)."
  "required for the satisfaction of .ErasableBrand<Brand>.")
foundation_neg_compile_test(neg_core_bump_arena_family_erase
  "no matching function for call to .erase_brand\\(foundation::core::Ref<int, .anonymous.::Family>\\)."
  "required for the satisfaction of .ErasableBrand<Brand>.")
foundation_neg_compile_test(neg_core_bump_arena_scope_linear_body
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# An arena keeps a loan only when the life of its owner outlives the life of the
# arena.  The arena of an inner call ends before the arena of the outer call and
# before an arena of a family, so neither one keeps a loan of it.
foundation_neg_compile_test(neg_core_bump_arena_outer_scope_keeps_an_inner_loan
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Ref<int, foundation::brand::CallLife<.*Arena = foundation::core::BumpArena<foundation::brand::CallLife<.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_outer_scope_keeps_an_option_of_an_inner_loan
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Option<foundation::core::Ref<int, foundation::brand::CallLife<.*Arena = foundation::core::BumpArena<foundation::brand::CallLife<.*\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_family_keeps_a_loan_of_a_call
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Ref<int, foundation::brand::CallLife<.*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# Three loans with no proof of their order.  An arena of kernels can end before an arena
# of nodes, the mark of an epoch does not make a tag name one arena, and the mark of a
# life does not make a local object live longer.
foundation_neg_compile_test(neg_core_bump_arena_keeps_a_loan_of_an_ended_arena
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Ref<int, Kernel>. .*Arena = foundation::core::BumpArena<Node>; Brand = Node\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_bump_arena_tag_with_the_mark_of_an_epoch
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Ref<int, MarkedTwice>. .*Arena = foundation::core::BumpArena<MarkedTwice>; Brand = MarkedTwice\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# A tag with no name stays a tag when its call operator has the mark of a scope brand.
foreach(_unnamed_tag_fixture neg_core_bump_arena_keeps_a_loan_of_an_unnamed_tag
        neg_core_bump_arena_scope_keeps_a_loan_of_an_unnamed_tag)
  foundation_neg_compile_test(${_unnamed_tag_fixture}
    "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) .with T = foundation::core::Ref<int, <unnamed struct> >. "
    "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
endforeach()
foundation_neg_compile_test(neg_core_bump_arena_keeps_a_loan_of_a_stated_life
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = foundation::core::Ref<const Settings, StatedLife>. .*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
# The arena of the scope ends with the scope, so a body that keeps the View of a
# run in an Option that it captures by reference would give the caller a View
# of freed bytes.  The store twin refuses it.
foundation_neg_compile_test(neg_core_bump_arena_scope_keeps_a_view
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# The field walk refuses a class that hides an address: a Ref, a View, a Box
# and a class with a private View.
foundation_neg_compile_test(neg_core_for_each_field_ref
  "no matching function for call to .for_each_field\\(const foundation::core::Ref<int, "
  "required for the satisfaction of .FieldWalkable<T>. \\[with T = foundation::core::Ref<int, ")
foundation_neg_compile_test(neg_core_for_each_field_view
  "no matching function for call to .for_each_field\\(const foundation::core::View<int>&"
  "required for the satisfaction of .FieldWalkable<T>. \\[with T = foundation::core::View<int, ")
foundation_neg_compile_test(neg_core_for_each_field_box
  "no matching function for call to .for_each_field\\(const foundation::core::Box<int>&"
  "required for the satisfaction of .FieldWalkable<T>. \\[with T = foundation::core::Box<int, foundation::core::Alloc>\\]")
foundation_neg_compile_test(neg_core_for_each_field_private_address
  "no matching function for call to .for_each_field\\(const .anonymous.::Cursor&"
  "required for the satisfaction of .FieldWalkable<T>. \\[with T = <unnamed>::Cursor\\]")
# The result of an epoch holds no borrow: a Ref, a run, or a class that
# holds a View of the epoch does not leave it.  The body captures no owner of
# the arena and no writer of a type that can hold the epoch brand, and the
# arena gives no make outside an epoch.
foundation_neg_compile_test(neg_core_bump_arena_epoch_gives_ref
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the result of an epoch holds no borrow and names no epoch brand, because the end of the epoch ends each byte")
foundation_neg_compile_test(neg_core_bump_arena_epoch_gives_view
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the result of an epoch holds no borrow and names no epoch brand, because the end of the epoch ends each byte")
foundation_neg_compile_test(neg_core_bump_arena_epoch_gives_holder
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the result of an epoch holds no borrow and names no epoch brand, because the end of the epoch ends each byte")
foundation_neg_compile_test(neg_core_epoch_arena_capture_owner
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the body of an epoch captures a writer of a type that can hold the epoch brand, or reaches the arena")
foundation_neg_compile_test(neg_core_epoch_arena_public_constructor
  "foundation::alloc::EpochArena<Tag>::EpochArena\\(foundation::core::ArenaBlockSize\\) \\[with Tag = Owner::Scratch\\]. is private within this context"
  "EpochArena\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_epoch_handle_from_arena
  "no matching function for call to .foundation::alloc::Epoch<foundation::alloc::EpochOf<Owner::Scratch> >::Epoch\\(<brace-enclosed initializer list>\\)."
  "neg_core_epoch_handle_from_arena\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_epoch_arena_capture_const_ref
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the body of an epoch captures a writer of a type that can hold the epoch brand, or reaches the arena")
foundation_neg_compile_test(neg_core_epoch_arena_capture_kept_ref
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "the body of an epoch captures a writer of a type that can hold the epoch brand, or reaches the arena")
# The gate of the captures cannot read a class that is not empty and that shows
# no base and no member.  It gives no answer for such a class: the walk engine
# stops the build and names the class.  The refused twin of with_epoch binds
# after the stop.
foundation_neg_compile_test(neg_core_epoch_arena_capture_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unshown_capture::Unshown"
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &")
# A View carries no brand, so the gate of the captures admits a capture of a
# View by reference.  The store gate of the epoch refuses a body that can keep
# a View of a run of the epoch in it.
foundation_neg_compile_test(neg_core_epoch_body_keeps_a_view_of_a_run
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_epoch_arena_make_outside_epoch
  "class foundation::alloc::EpochArena<Owner::Scratch>. has no member named .make."
  "neg_core_epoch_arena_make_outside_epoch\\.cpp:[0-9]+:[0-9]+: error")

# Runs that share a table of counts.  A write of a View of a different count
# ends the process, and the test catches the abort.
foundation_test(test_core_run_set)

foundation_neg_compile_test(neg_core_ref_of_temporary
  "use of deleted function .void foundation::core::to\\(T&&\\) \\[with Refused = \\{\\}; T = int\\]."
  "a Ref of a temporary dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_call_ref_of_temporary
  "use of deleted function .foundation::core::CallRef<R\\(Args \\.\\.\\.\\) noexcept>::CallRef\\(F&&\\)"
  "a CallRef of a temporary callable dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_call_ref_wrong_signature
  "no matching function for call to .foundation::core::CallRef<int\\(int\\) noexcept>::CallRef\\("
  "required for the satisfaction of .CallRefTarget<F, R, Args \\.\\.\\.>.")
# An erased address has no member that reads it back as a type that the
# caller names: only the door of detail of the holders of the base does.
foundation_neg_compile_test(neg_core_erased_address_member_restore
  ".const class foundation::core::ErasedAddress. has no member named .restore."
  "error: .const class foundation::core::ErasedAddress. has no member named")
# An erased call takes a frame and a function of exactly that frame, and it borrows
# the frame.
foundation_neg_compile_test(neg_core_erased_call_of_another_frame
  "no matching function for call to .foundation::core::ErasedCall::of<.*run_large.*>\\(.*SmallFrame&\\)."
  "required for the satisfaction of .FrameFunction<Run, Frame>.")
foundation_neg_compile_test(neg_core_erased_call_of_temporary
  "use of deleted function .static void foundation::core::ErasedCall::of\\(Frame&&\\)"
  "a call of a temporary frame dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_erased_call_outlives_its_frame
  "this function gives back a borrow of the local frame, and that object ends with the frame of the function"
  "neg_core_erased_call_outlives_its_frame\\.cpp:19:[0-9]+: error")
# The mint of an erased address refuses an object of bytes and a const
# object, so no erased address names bytes or writes a const object.
foundation_neg_compile_test(neg_core_erased_address_of_bytes
  "no matching function for call to .mint_erased_address\\(unsigned char&\\)."
  "required for the satisfaction of .ErasableObject<T>. \\[with T = unsigned char\\]")
foundation_neg_compile_test(neg_core_erased_address_of_const
  "no matching function for call to .mint_erased_address\\(const int&\\)."
  "required for the satisfaction of .ErasableObject<T>. \\[with T = const int\\]")
# An erased address is a borrow of its object, so no object of static or
# thread storage duration holds one (the kind static-borrow of the rule
# view-escape).  Each fixture reaches an object through such a static after
# the end of the object, or inside a frame of its owner.
foundation_neg_compile_test(neg_core_erased_address_in_static_after_frame
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_address"
  "neg_core_erased_address_in_static_after_frame.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_erased_address_in_thread_local_after_frame
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_address"
  "neg_core_erased_address_in_thread_local_after_frame.cpp:[0-9]+:[0-9]+: error")
# In an optimized build, GCC inlines the assignment of the erased address and
# reads the same store: -Wdangling-pointer names the address of the local in
# the static at the class ErasedAddress.  So the last regex also takes that
# line of the planted store.
foundation_neg_compile_test(neg_core_erased_address_in_static_reaches_walked_map
  "an object of static or thread storage duration holds a borrow that names no object of static storage: main\\(\\)::kept_table"
  "(neg_core_erased_address_in_static_reaches_walked_map\\.cpp:[0-9]+:[0-9]+: error|CallRef\\.h:[0-9]+:[0-9]+: error: storing the address of local variable .table. in .main\\(\\)::kept_table\\.foundation::core::ErasedAddress::address_.)")
# The last regex also takes the line of -Wdangling-pointer of an optimized
# build for the planted store, as in the fixture of the walked map.  The
# warning is true: the fixture plants the store of the address of the local
# box into a static, and the store dangles at the end of the block.  GCC
# names the static by its own name, kept, the static local of kept_box().
foundation_neg_compile_test(neg_core_erased_address_in_static_refills_its_box
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_box"
  "(neg_core_erased_address_in_static_refills_its_box\\.cpp:[0-9]+:[0-9]+: error|CallRef\\.h:[0-9]+:[0-9]+: error: storing the address of local variable .box. in .kept\\.foundation::core::ErasedAddress::address_.)")
foundation_neg_compile_test(neg_core_erased_address_in_function_static
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::read_first_seen\\(\\)::kept_first"
  "neg_core_erased_address_in_function_static.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_erased_address_in_static_member
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_holder"
  "neg_core_erased_address_in_static_member.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_erased_address_in_static_option
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_option"
  "neg_core_erased_address_in_static_option.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_call_ref_in_static_of_local_closure
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::read_first_value\\(\\)::kept_call"
  "neg_core_call_ref_in_static_of_local_closure.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_erased_address_in_const_static_mutable_member
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .anonymous namespace.::kept_holder"
  "neg_core_erased_address_in_const_static_mutable_member.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_link_const_writes
  "conversion from .Ref<const \\{anonymous\\}::Node,\\[\\.\\.\\.\\]>. to non-scalar type .Ref<\\{anonymous\\}::Node,\\[\\.\\.\\.\\]>. requested"
  "neg_core_link_const_writes.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_link_match_linear_arm
  "use of deleted function .void foundation::core::Link<T, Brand>::match\\(OnSome&&, OnNone&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_link_other_brand
  "no match for .operator=. \\(operand types are .foundation::core::Link<\\{anonymous\\}::Node, \\{anonymous\\}::First>. and .const foundation::core::Ref<\\{anonymous\\}::Node, \\{anonymous\\}::Second>.\\)"
  "neg_core_link_other_brand.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_link_const_of_a_written_process_object
  "use of deleted function .void foundation::core::Link<T, Brand>::is_some_and\\(Holds&&\\) const"
  "a const Ref with the brand of static storage tells that no thread writes the object")
foundation_neg_compile_test(neg_core_ref_drops_const
  "no matching function for call to .foundation::core::Ref<int, foundation::core::<lambda\\(\\)> >::Ref\\(<brace-enclosed initializer list>\\)."
  "the expression .is_const_v<T> \\[with T = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_ref_changes_brand
  "no matching function for call to .foundation::core::Ref<const int, foundation::core::<lambda\\(\\)> >::Ref\\(<brace-enclosed initializer list>\\)."
  "no known conversion for argument 1 from .Ref<\\[\\.\\.\\.\\],foundation::core::<lambda\\(\\)>>. to .Ref<\\[\\.\\.\\.\\],foundation::core::<lambda\\(\\)>>.")
# The erase door refuses a scope brand, so no Ref of a scope leaves it on the
# erased brand.
foundation_neg_compile_test(neg_core_ref_erase_scope_brand
  "no matching function for call to .erase_brand\\(.*foundation::core::Ref<const int, foundation::core::BrandedElement<foundation::core::<lambda\\(\\)> > >"
  "required for the satisfaction of .ErasableBrand<Brand>.")
# No conversion drops the brand of a Ref, and a named brand keeps its brand
# too.  erase_brand(ref) is the one door to the erased brand.
foundation_neg_compile_test(neg_core_ref_erases_implicitly
  "conversion from .Ref<\\[\\.\\.\\.\\],.anonymous.::NamedBrand>. to non-scalar type .Ref<\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested"
  "neg_core_ref_erases_implicitly\\.cpp:23:[0-9]+: error")
foundation_neg_compile_test(neg_core_ref_names_brand
  "no matching function for call to .to<int, ArenaBrand>\\(int&\\)."
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{int, ArenaBrand\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_ref_array_target
  "template constraint failure for .template<class T, class Brand>  requires \\(RefTarget<T>\\) && \\(IsBrand<Brand>\\) class foundation::core::Ref."
  "the expression .!\\(is_array_v<T>\\) \\[with T = int\\[2\\]\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_ref_volatile_target
  "template constraint failure for .template<class T, class Brand>  requires \\(RefTarget<T>\\) && \\(IsBrand<Brand>\\) class foundation::core::Ref."
  "the expression .!\\(is_volatile_v<T>\\) \\[with T = volatile int\\]. evaluated to .false.")
# A brand has no data member, so the IsBrand constraint refuses one that does.
foundation_neg_compile_test(neg_core_ref_brand_not_empty
  "template constraint failure for .template<class T, class Brand>  requires \\(RefTarget<T>\\) && \\(IsBrand<Brand>\\) class foundation::core::Ref."
  "required for the satisfaction of .IsBrand<Brand>. \\[with Brand = <unnamed>::StatefulBrand\\]")
foundation_neg_compile_test(neg_core_address_alignment_not_power_of_two
  "no matching function for call to .foundation::core::Address::is_aligned<24>\\(\\)."
  "the expression .\\(Alignment & Alignment - 1\\) == 0 \\[with Alignment = 24\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_address_ordered
  "no match for .operator<."
  "operand types are .const foundation::core::Address. and .const foundation::core::Address.")
foundation_neg_compile_test(neg_core_address_of_pointer
  "no matching function for call to .address_of\\(int\\*\\)."
  "mismatched types .foundation::core::Ref<[A-Za-z]+, [A-Za-z]+>. and .int\\*.")
foundation_neg_compile_test(neg_core_address_key_ordered
  "no match for .operator<."
  "operand types are .const foundation::core::AddressKey. and .const foundation::core::AddressKey.")
foundation_neg_compile_test(neg_core_address_key_of_function
  "no matching function for call to .mint_address_key\\(int \\(\\*\\)\\(\\) noexcept\\)."
  "types .const T. and .int\\(\\) noexcept. have incompatible cv-qualifiers")
foundation_neg_compile_test(neg_core_address_key_of_integer
  "no matching function for call to .mint_address_key\\(const uintptr_t&\\)."
  "mismatched types .const T\\*. and .long unsigned int.")
foundation_neg_compile_test(neg_core_address_key_of_word
  "foundation::core::atomic_word_key<T>::atomic_word_key\\(\\)"
  "with T = foundation::core::AddressKey\\]. is private within this context")
# The address of a run of data, alone and with its device.  The gate of a
# device and the gate of a run of bytes are disjunctions, so their fixtures
# take a concept depth of 3, and each regex names the part that fails.
foundation_test(test_core_data_address)
crucible_property_test(test_core_data_address)
# The == of an Option of a niche payload whose equal is the identity of its
# bytes compares the bytes of the two slots.  Each door that empties a slot
# leaves the bytes of the empty value, and the == agrees with the form of two
# states.
foundation_test(test_core_option_niche_equality)
crucible_property_test(test_core_option_niche_equality)
# The key of a foreign address.  No byte door makes one, no pointer and no
# order comes back from one, only the members of its owner re-mint its
# address or make the key of a word, and its mint takes a class as the owner
# and a RunAddress as the address.  An object of an arena keeps a key and no
# RunAddress.
foundation_neg_compile_test(neg_core_foreign_address_key_bit_cast
  "no matching function for call to .bit_cast<foundation::core::ForeignAddressKey<\\{anonymous\\}::Owner> >\\(const uintptr_t&\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::ForeignAddressKey<<unnamed>::Owner>\\]")
foundation_neg_compile_test(neg_core_foreign_address_key_pointer
  "could not convert .key. from .const foundation::core::ForeignAddressKey<\\{anonymous\\}::Owner>. to .foundation::core::RunAddress."
  "neg_core_foreign_address_key_pointer\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_foreign_address_key_ordered
  "no match for .operator<."
  "operand types are .const foundation::core::ForeignAddressKey<\\{anonymous\\}::Owner>. and .const foundation::core::ForeignAddressKey<\\{anonymous\\}::Owner>.")
foundation_neg_compile_test(neg_core_foreign_address_key_remint_outside
  "foundation::core::ForeignAddressKey<Owner>::remint_\\(foundation::core::ForeignAddressKey<Owner>, std::size_t\\) .with Owner = \\{anonymous\\}::Owner"
  "is private within this context")
foundation_neg_compile_test(neg_core_foreign_address_key_word_outside
  "foundation::core::ForeignAddressKey<Owner>::of_word_\\(uintptr_t\\) .with Owner = \\{anonymous\\}::Owner"
  "is private within this context")
foundation_neg_compile_test(neg_core_foreign_address_key_owner_not_class
  "no matching function for call to .mint_foreign_address_key<int>\\(foundation::core::RunAddress\\)."
  "required for the satisfaction of .ForeignAddressOwner<Owner>. \\[with Owner = int\\]")
foundation_neg_compile_test(neg_core_foreign_address_key_from_pointer
  "could not convert .& byte. from .unsigned char\\*. to .foundation::core::RunAddress."
  "neg_core_foreign_address_key_from_pointer\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_bump_arena_make_run_address
  "use of deleted function .void foundation::core::ArenaBuilds<Arena, Brand>::make\\(this Arena&, Marker, Args&& ...\\) \\[with T = \\{anonymous\\}::HoldsAddress.*Arena = foundation::core::BumpArena<Family>; Brand = Family\\]."
  "an object of an arena lives until the arena ends, so it holds no borrow of a different owner")
foundation_neg_compile_test(neg_core_data_address_null_through_key
  "static constexpr foundation::core::detail::RunAddressKey foundation::core::detail::RunAddressDoor::key\\(\\). is private within this context"
  "is_null_address")
foundation_neg_compile_test(neg_core_data_address_integer_device
  "template constraint failure for .template<class Device>  requires  DeviceIdentity<Device> class foundation::core::DataAddress."
  "the expression .is_enum_v<Device> \\[with Device = int\\]. evaluated to .false.")
set_property(TEST neg_core_data_address_integer_device APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=3")
foundation_neg_compile_test(neg_core_data_address_wide_device
  "template constraint failure for .template<class Device>  requires  DeviceIdentity<Device> class foundation::core::DataAddress."
  "the expression .sizeof \\(Device\\) < sizeof \\(void\\*\\) \\[with Device = WideDevice\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_run_address_const_bytes
  "no matching function for call to .mint_run_address\\(const foundation::core::View<const unsigned char(, 18446744073709551615)?>&, int\\)."
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = const unsigned char; _Up = unsigned char\\]. evaluated to .false.")
set_property(TEST neg_core_run_address_const_bytes APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=3")
foundation_neg_compile_test(neg_core_run_address_int_bytes
  "no matching function for call to .mint_run_address\\(foundation::core::ViewMut<int, main\\(\\)::<lambda\\(\\)>, 8>&, int\\)."
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = int; _Up = unsigned char\\]. evaluated to .false.")
set_property(TEST neg_core_run_address_int_bytes APPEND PROPERTY ENVIRONMENT
  "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=3")
foundation_neg_compile_test(neg_core_run_address_const_pointer
  "no matching function for call to .mint_foreign_run_address\\(const unsigned char\\*\\)."
  "the expression .!\\(is_const_v<typename std::remove_pointer<_Tp>::type>\\) \\[with Pointer = const unsigned char\\*\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_run_address_from_integer
  "no matching function for call to .mint_foreign_run_address\\(long unsigned int\\)."
  "the expression .is_pointer_v<Pointer> \\[with Pointer = long unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_run_address_ordered
  "no match for .operator<."
  "operand types are .const foundation::core::RunAddress. and .const foundation::core::RunAddress.")
foundation_neg_compile_test(neg_core_ref_compared
  "no match for .operator==."
  "operand types are .const foundation::core::Ref<int, foundation::core::<lambda\\(\\)> >. and .const foundation::core::Ref<int, foundation::core::<lambda\\(\\)> >.")

foundation_neg_compile_test(neg_core_box_without_allocation_marker
  "no matching function for call to .mint_box<int>\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_box_homemade_marker
  "no matching function for call to .mint_box<int>\\(HomemadeMarker, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = HomemadeMarker\\]")
foundation_neg_compile_test(neg_core_box_not_constructible
  "no matching function for call to .mint_box<int>\\(foundation::core::Alloc, const char \\[6\\]\\)."
  ".int. is not constructible from .const char \\(&\\)\\[6\\].")
foundation_neg_compile_test(neg_core_box_array_payload
  "template constraint failure for .template<class T, class Place>  requires \\(BoxPayload<T>\\) && \\(OwnerPlace<Place>\\) class foundation::core::Box."
  "the expression .!\\(is_array_v<T>\\) \\[with T = int\\[4\\]\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_box_copied
  "use of deleted function .foundation::core::Box<T, Place>::Box\\(const foundation::core::Box<T, Place>&\\) \\[with T = int; Place = foundation::core::Alloc\\]."
  "a Box owns its object alone: a copy would free the object two times")
# A Box and a list refuse an object that lives only in the frame that builds it.
foundation_neg_compile_test(neg_core_box_of_a_call_ref
  "no matching function for call to .mint_box<.anonymous.::Call>\\(foundation::core::Alloc&,"
  "required for the satisfaction of .StorableObject<T>. \\[with T = foundation::core::CallRef<int\\(int\\)")
foundation_neg_compile_test(neg_core_segment_list_of_a_call_ref
  "template constraint failure for .template<class T, class Place>  requires \\(SegmentElement<T>\\) && \\(OwnerPlace<Place>\\) class foundation::core::SegmentList."
  "required for the satisfaction of .StorableObject<T>. \\[with T = foundation::core::CallRef<int\\(int\\)")
# mint_box_built takes only a build that gives the payload as a prvalue and
# does not throw.
foundation_neg_compile_test(neg_core_box_built_of_another_type
  "no matching function for call to .mint_box_built<int>\\(foundation::core::Alloc, main\\(\\)::<lambda\\(\\)>\\)."
  "required for the satisfaction of .__same_as<_Tp, _Up>. \\[with _Tp = long int; _Up = int\\]")
foundation_neg_compile_test(neg_core_box_built_of_a_throwing_build
  "no matching function for call to .mint_box_built<int>\\(foundation::core::Alloc, main\\(\\)::<lambda\\(\\)>\\)."
  "the expression .__is_nothrow_invocable\\(Callee, Arguments ...\\) \\[with Callee = main::._anon_[0-9]+&&; Arguments = \\{\\}\\]. evaluated to .false.")
# The try form takes the same builds.
foundation_neg_compile_test(neg_core_box_try_built_of_another_type
  "no matching function for call to .try_mint_box_built<int>\\(foundation::core::Alloc, main\\(\\)::<lambda\\(\\)>\\)."
  "required for the satisfaction of .__same_as<_Tp, _Up>. \\[with _Tp = long int; _Up = int\\]")
foundation_neg_compile_test(neg_core_box_try_built_holds_a_linear_value
  "use of deleted function .void foundation::core::try_mint_box_built\\(Marker, Build&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# Only a member of the authority builds the key of its box words, and a key
# of a second authority claims no word of the first.
foundation_neg_compile_test(neg_core_box_word_key_outside_authority
  "is private within this context"
  "foundation::core::box_word_key<Authority>::box_word_key\\(\\) \\[with Authority = Channel\\]")
foundation_neg_compile_test(neg_core_box_word_claim_by_another_authority
  "no matching function for call to .claim_box\\(std::remove_reference<foundation::core::BoxWord<int, Channel>&>::type, foundation::core::box_word_key<Thief>\\)."
  "deduced conflicting types for parameter .Authority. \\(.Channel. and .Thief.\\)")
# A claim takes the word that the authority gives up and leaves it empty, so a
# claim of a named word with no move is refused.  The fixture holds the two
# claims of one named word that freed one object two times.
foundation_neg_compile_test(neg_core_box_word_second_claim
  "use of deleted function .void foundation::core::claim_box\\(Word&&, const box_word_key<Authority>&\\) \\[with Word = BoxWord<int, Table>&. Authority = Table\\]."
  "claim_box takes the word that the authority gives up and leaves the word empty")
# The borrow of a word takes the key of its own authority and a body, so a
# call with no key and a call with the key of another authority find no door.
# The unchecked borrow of a cell takes the key of a grant of the hatch, and
# only a grant makes that key.
foundation_neg_compile_test(neg_core_box_cell_unchecked_borrow_without_grant
  "use of deleted function .void foundation::core::BoxCell<T, Authority>::borrow_unchecked\\(const foundation::core::box_word_key<Authority>&\\) const"
  "takes the key of a grant of the hatch beside the key of the authority")
foundation_neg_compile_test(neg_core_box_cell_unchecked_borrow_key_forged
  "constexpr foundation::core::BoxCellUncheckedBorrowKey::BoxCellUncheckedBorrowKey\\(\\). is private within this context"
  "neg_core_box_cell_unchecked_borrow_key_forged\\.cpp:10:[0-9]+: error:")
foundation_neg_compile_test(neg_core_box_word_borrow_with_no_key
  "no matching function for call to .foundation::core::BoxWord<int, Channel>::borrow\\(main\\(\\)::<lambda\\(int&\\)>\\) const."
  "candidate expects 2 arguments, 1 provided")
foundation_neg_compile_test(neg_core_box_word_borrow_by_another_authority
  "no matching function for call to .foundation::core::BoxWord<int, Channel>::borrow\\(foundation::core::box_word_key<Thief>, Thief::peek\\(foundation::core::BoxWord<int, Channel>\\)::<lambda\\(int&\\)>\\)."
  "cannot convert .foundation::core::box_word_key<Thief>\\(\\). \\(type .foundation::core::box_word_key<Thief>.\\) to type .const foundation::core::box_word_key<Channel>&.")
# A borrow lends the object of a word to a body for the time of one call.  A
# borrow with no body, a body that gives a reference, a body that stores a Ref
# outside the call and a body that claims the word that it borrows are each
# refused, so no Ref of the object outlives the call.  The first fixture holds
# the read through a Ref after the claim of its word.
foundation_neg_compile_test(neg_core_box_word_ref_after_claim
  "use of deleted function .void foundation::core::BoxWord<T, Authority>::borrow\\(const foundation::core::box_word_key<Authority>&\\) const \\[with T = int. Authority = Table\\]."
  "a borrow of a box word gives no Ref out of the call")
foundation_neg_compile_test(neg_core_box_word_borrow_result_keeps_reference
  "use of deleted function .void foundation::core::BoxWord<T, Authority>::borrow\\(const foundation::core::box_word_key<Authority>&, Body&&\\) const \\[with Body = Table::keep\\(foundation::core::BoxWord<int, Table>\\)::<lambda\\(int&\\)>. T = int. Authority = Table\\]."
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_core_box_word_borrow_body_stores_ref
  "use of deleted function .void foundation::core::BoxWord<T, Authority>::borrow\\(const foundation::core::box_word_key<Authority>&, Body&&\\) const \\[with Body = Table::keep\\(foundation::core::BoxWord<int, Table>\\)::<lambda\\(int&\\)>. T = int. Authority = Table\\]."
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_word_borrow_body_claims_word
  "use of deleted function .void foundation::core::BoxWord<T, Authority>::borrow"
  "A capture by a reference that is not const holds the value too")
# A word names its object alone, so a word has no copy.  The first fixture
# copies a word and claims the two names, which freed one object two times.
# The second fixture copies a word into the body of its borrow and claims the
# copy there, which freed the object that the door lent.
foundation_neg_compile_test(neg_core_box_word_copy_claimed_two_times
  "neg_core_box_word_copy_claimed_two_times\\.cpp:13:[0-9]+: error: use of deleted function .foundation::core::BoxWord<T, Authority>::BoxWord\\(const foundation::core::BoxWord<T, Authority>&\\) \\[with T = int. Authority = Table\\]."
  "a word names its object alone: a copy would let two claims free the object")
foundation_neg_compile_test(neg_core_box_word_copy_into_borrow_body
  "neg_core_box_word_copy_into_borrow_body\\.cpp:15:[0-9]+: error: use of deleted function .foundation::core::BoxWord<T, Authority>::BoxWord\\(const foundation::core::BoxWord<T, Authority>&\\) \\[with T = int. Authority = Table\\]."
  "a word names its object alone: a copy would let two claims free the object")
# The end of an authority ends the object of each word that it holds with no
# consume, so a Box of a linear payload gives no word.
foundation_neg_compile_test(neg_core_box_word_of_linear_payload
  "no matching function for call to .foundation::core::Box<foundation::core::Hole<8, 8> >::release_to_word\\(foundation::core::box_word_key<Channel>\\)."
  "required for the satisfaction of .DroppableBoxPayload<T>. \\[with T = foundation::core::Hole<8, 8, foundation::core::Alloc>\\]")
# Only a member of the owner builds the key of the owner door of a Box, and the
# door refuses a temporary Box.  A view of a holder that reads its private Box
# through the door is a borrow of the holder, so stale-borrow ends it at a move
# and at a move assignment of the holder.
foundation_neg_compile_test(neg_core_box_owner_key_from_other_class
  "is private within this context"
  "foundation::core::box_owner_key<Owner>::box_owner_key\\(\\) \\[with Owner = Holder\\]")
foundation_neg_compile_test(neg_core_box_borrow_owned_of_temporary
  "use of deleted function"
  "the owner door of a Box gives a borrow of its object, and a temporary Box ends the object at the end of the full expression: name the Box")
foundation_neg_compile_test(neg_core_box_owner_view_past_the_end_of_a_move
  "neg_core_box_owner_view_past_the_end_of_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder in kept"
  "after the end of the scope of moved")
foundation_neg_compile_test(neg_core_box_owner_view_past_assignment
  "neg_core_box_owner_view_past_assignment\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder in kept"
  "after an assignment of holder")
# A local of a callee that got an owner of the caller by a move holds the storage of
# that owner.  So a change of the local, also through a callee or a body of a frame
# door, ends each borrow of the owner that is older than the call.
foundation_neg_compile_test(neg_core_view_past_a_call_that_moves_its_owner
  "neg_core_view_past_a_call_that_moves_its_owner\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in old"
  "after a call of .*replace_items with items")
foundation_neg_compile_test(neg_core_view_past_a_frame_of_its_box
  "neg_core_view_past_a_frame_of_its_box\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of box in old"
  "after a call of foundation::core::with_mut with box")
foundation_neg_compile_test(neg_core_view_past_a_refill_in_a_different_unit
  "neg_core_view_past_a_refill_in_a_different_unit\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in old"
  "after a call of .*refill with items, which reaches a function with no body in this unit")
# A borrow of one object that a body got as a parameter names an object with no name
# in the body.  A helper that takes the borrow by value can still end the storage of
# that object.
foundation_neg_compile_test(neg_core_view_past_a_helper_of_a_ref_by_value
  "neg_core_view_past_a_helper_of_a_ref_by_value\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*items in old"
  "after a call of .*replace_items with \\*items")
foundation_neg_compile_test(neg_core_view_past_a_helper_of_a_ref_mut_by_value
  "neg_core_view_past_a_helper_of_a_ref_mut_by_value\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*items in old"
  "after a call of .*replace_items with \\*items")
# Each value that a body takes from a parameter of a borrow class names the object or
# the run of that parameter.  So two references out of one ViewMut, a copy of a Ref, a
# moved RefMut and a handle with a Ref all name one place.
foundation_neg_compile_test(neg_core_view_past_a_walk_of_its_run
  "neg_core_view_past_a_walk_of_its_run\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*run in old"
  "after an assignment of \\*run")
foundation_neg_compile_test(neg_core_view_past_a_writer_of_its_element
  "neg_core_view_past_a_writer_of_its_element\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*run in old"
  "after an assignment of \\*run")
foundation_neg_compile_test(neg_core_view_of_a_copied_ref_past_a_helper
  "neg_core_view_of_a_copied_ref_past_a_helper\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*items in old"
  "after a call of .*renew_items with \\*items")
foundation_neg_compile_test(neg_core_view_of_a_moved_ref_mut_past_a_helper
  "neg_core_view_of_a_moved_ref_mut_past_a_helper\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*items in old"
  "after a call of .*renew_items with \\*items")
foundation_neg_compile_test(neg_core_view_past_a_door_of_a_handle
  "neg_core_view_past_a_door_of_a_handle\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*rows in old"
  "after a call of .*Handle::drop_rows with \\*rows")
foundation_neg_compile_test(neg_core_one_ref_gives_a_writer_and_a_reader
  "neg_core_one_ref_gives_a_writer_and_a_reader\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of \\*items in an argument of the call"
  "after a call of .*write_then_read with \\*items")
# A temporary object ends with its full expression.  A borrow that surely names its
# storage ends there too: a door of the object gives it, or a lifetime mark says so.
foundation_neg_compile_test(neg_core_view_of_a_temporary_owner
  "neg_core_view_of_a_temporary_owner\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of a temporary in kept"
  "after the end of the scope of a temporary")
foundation_neg_compile_test(neg_core_window_of_the_bytes_of_a_temporary
  "neg_core_window_of_the_bytes_of_a_temporary\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of a temporary in kept"
  "after the end of the scope of a temporary")
foundation_neg_compile_test(neg_core_view_by_a_marked_function_of_a_temporary
  "neg_core_view_by_a_marked_function_of_a_temporary\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of a temporary in kept"
  "after the end of the scope of a temporary")
foundation_neg_compile_test(neg_core_view_by_the_marked_second_argument
  "neg_core_view_by_the_marked_second_argument\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of a temporary in kept"
  "after the end of the scope of a temporary")
# A call that stores a borrow of one argument into its object or into a
# different argument gives that object a loan, so stale-borrow ends the borrow
# at the end of the borrowed object.
foundation_neg_compile_test(neg_core_ref_stored_into_the_holder_past_its_end
  "neg_core_ref_stored_into_the_holder_past_its_end\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of pool in holder"
  "after the end of the scope of pool")
foundation_neg_compile_test(neg_core_view_stored_into_the_cursor_past_an_assignment
  "neg_core_view_stored_into_the_cursor_past_an_assignment\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in cursor"
  "after an assignment of items")
foundation_neg_compile_test(neg_core_ref_stored_into_an_argument_past_its_end
  "neg_core_ref_stored_into_an_argument_past_its_end\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of pool in holder"
  "after the end of the scope of pool")
# A guard of a share holds a Ref of the state of its pool, so a guard does not
# outlive the scope of its pool, and no function gives back a guard of a local
# pool.
foundation_neg_compile_test(neg_shared_permission_guard_past_the_scope_of_its_pool
  "neg_shared_permission_guard_past_the_scope_of_its_pool\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of pool"
  "in kept after the end of the scope of pool")
foundation_neg_compile_test(neg_shared_permission_guard_of_a_local_pool
  "neg_shared_permission_guard_of_a_local_pool\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the"
  "local pool, and that object ends with the frame of the function")
# A move of an object that holds its elements in its own bytes ends each borrow
# of those bytes, because the borrow then names the moved-from source.
foundation_neg_compile_test(neg_core_fixed_array_view_past_a_move
  "neg_core_fixed_array_view_past_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of source in kept"
  "after a move of source")
foundation_neg_compile_test(neg_core_fixed_text_view_past_a_move
  "neg_core_fixed_text_view_past_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of source in kept"
  "after a move of source")
foundation_neg_compile_test(neg_core_ref_of_a_moved_object
  "neg_core_ref_of_a_moved_object\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of senses in profiler"
  "after a move of senses")
foundation_neg_compile_test(neg_core_ref_of_a_moved_owner
  "neg_core_ref_of_a_moved_owner\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in alias"
  "after a move of items")
foundation_neg_compile_test(neg_core_returned_pair_of_an_object_and_its_borrow
  "neg_core_returned_pair_of_an_object_and_its_borrow\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of senses in profiler after a move of senses"
  "neg_core_returned_pair_of_an_object_and_its_borrow\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local senses")
# A trivial move of a holder into a returned aggregate carries the borrow that
# the holder keeps, so escaped-borrow refuses a borrow of a local in it.
foundation_neg_compile_test(neg_core_returned_pair_with_the_holder_first
  "neg_core_returned_pair_with_the_holder_first\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local senses"
  "and that object ends with the frame of the function")
# A callee that gives its body a unique Ref, by a forwarding reference or by
# value, lends the object of the Ref, so stale-borrow refuses a borrow of the
# object that a closure beside the Ref reads.
foundation_neg_compile_test(neg_core_view_beside_a_unique_ref_given_to_a_body
  "neg_core_view_beside_a_unique_ref_given_to_a_body\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder.items"
  "which lends the object to a closure under a unique borrow")
foundation_neg_compile_test(neg_core_view_beside_a_named_unique_ref_given_to_a_body
  "neg_core_view_beside_a_named_unique_ref_given_to_a_body\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder.items"
  "which lends the object to a closure under a unique borrow")
foundation_neg_compile_test(neg_core_view_beside_a_unique_ref_by_value
  "neg_core_view_beside_a_unique_ref_by_value\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder.items"
  "after a call of .*lend_a_ref with holder")
foundation_neg_compile_test(neg_core_ref_beside_a_unique_ref_given_to_a_body
  "neg_core_ref_beside_a_unique_ref_given_to_a_body\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of holder.items"
  "which lends the object to a closure under a unique borrow")
# A callee that replaces an object through a unique Ref, by value or by a
# forwarding reference, ends each borrow of the object that the caller holds.
foundation_neg_compile_test(neg_core_view_past_a_change_through_a_ref_by_value
  "neg_core_view_past_a_change_through_a_ref_by_value\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in view"
  "after a call of .*reset_by_value")
foundation_neg_compile_test(neg_core_view_past_a_change_through_a_forwarded_ref
  "neg_core_view_past_a_change_through_a_forwarded_ref\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of items in view"
  "after a call of .*reset_through")
# A Ref names one object, so a move of the object of an arena through its Ref
# leaves that object moved from, and moved-use refuses a later read through the
# Ref.
foundation_neg_compile_test(neg_view_escape_arena_object_moved_through_its_ref
  "neg_view_escape_arena_object_moved_through_its_ref\\.cpp:[0-9]+:[0-9]+: error: this use reads token->value"
  "after a call of .*take_token with \\*token, which can move it")
foundation_neg_compile_test(neg_view_escape_arena_object_moved_out_of_its_ref
  "neg_view_escape_arena_object_moved_out_of_its_ref\\.cpp:[0-9]+:[0-9]+: error: this use reads token->value"
  "after a move of \\*token")
foundation_neg_compile_test(neg_view_escape_arena_object_read_whole_after_a_move
  "neg_view_escape_arena_object_read_whole_after_a_move\\.cpp:[0-9]+:[0-9]+: error: this use reads \\*token"
  "after a call of .*take_token with \\*token, which can move it")
foundation_neg_compile_test(neg_core_box_borrow_of_temporary
  "use of deleted function .T& foundation::core::Box<T, Place>::operator\\*\\(\\) && \\[with T = int; Place = foundation::core::Alloc\\]."
  "a borrow of a temporary Box dangles at the end of the full expression")
# A Box gives no Ref of its object, so no kept Ref outlives a move or the end
# of the Box.
foundation_neg_compile_test(neg_core_box_gives_no_view
  "use of deleted function .void foundation::core::Box<T, Place>::view\\(Arguments&& ...\\) const"
  "a Box gives no Ref of its object, because a later move or end of the Box ends the object that the Ref names")
foundation_neg_compile_test(neg_core_box_consume_lvalue
  "passing .foundation::core::Box<int>. as .this. argument discards qualifiers"
  "in call to .T foundation::core::Box<T, Place>::consume\\(\\) && \\[with Payload = int; T = int; Place = foundation::core::Alloc\\].")
foundation_neg_compile_test(neg_core_box_consume_not_movable
  "no matching function for call to .foundation::core::Box<Fixed, foundation::core::Alloc>::consume\\(\\)."
  "the expression .is_nothrow_move_constructible_v<Payload> \\[with Payload = Fixed\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_box_mint_of_declared_type
  "no matching function for call to .mint_box<Engine>\\(foundation::core::Alloc\\)."
  "required for the satisfaction of .CompleteBoxPayload<T>. \\[with T = Engine\\]")
foundation_neg_compile_test(neg_core_box_end_of_declared_type
  "static assertion failed: a Box ends its object only where the type of the object is complete"
  "define the destructor of the owner where the type is defined")
# The frame door of a Box takes the Box into its frame: a named Box and a
# result that holds a borrow do not compile, and the arm gate call_arm refuses
# a body that reaches a writer of the Box, such as the mint of a Hole of it.
foundation_neg_compile_test(neg_core_box_frame_named
  "neg_core_box_frame_named\\.cpp:12:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\)"
  "with_mut takes the Box into its frame and gives it back")
foundation_neg_compile_test(neg_core_box_frame_borrow_result
  "neg_core_box_frame_borrow_result\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&\\)"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# A body of a frame door or of a read frame of a Box, and the build of
# mint_box_built, that holds a linear value by value binds to the linear twin
# of the door (LinearBody of foundation/core/DoorGates.h).
foundation_neg_compile_test(neg_core_box_frame_body_holds_a_linear_value
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_box_frame_with_arguments_holds_a_linear_value
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&, Args&& \\.\\.\\.\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_box_read_body_holds_a_linear_value
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_box_read_with_arguments_holds_a_linear_value
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_box_built_holds_a_linear_value
  "use of deleted function .void foundation::core::mint_box_built\\(Marker, Build&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# A body of a frame door or of a read frame of a Box that keeps a Ref of the
# object in a capture binds to the store twin of the door (StoringBody of
# foundation/core/DoorGates.h).
foundation_neg_compile_test(neg_core_box_frame_body_keeps_a_ref
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_frame_with_arguments_keeps_a_ref
  "use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&, Args&& \\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_read_body_keeps_a_ref
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_read_with_arguments_keeps_a_ref
  "use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_box_frame_hole_of_lent
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# The read frame of a Box lends a const reference in place: its result holds
# no borrow, and the rule borrow-match refuses a body that consumes the Box or
# gives its storage to a Hole while the reference lives.
foundation_neg_compile_test(neg_core_box_read_borrow_result
  "neg_core_box_read_borrow_result\\.cpp:13:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "the result of the read frame of a Box holds no reference and no address")
# A body that captures the Box by a reference that is not const reaches a
# writer of it, so the gate of the captures refuses the call first.
foundation_neg_compile_test(neg_core_box_read_consume_in_body
  "neg_core_box_read_consume_in_body\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "a body of the read frame of a Box reaches a writer of a Box of the type of the frame")
foundation_neg_compile_test(neg_core_box_read_hole_of_lent
  "neg_core_box_read_hole_of_lent\\.cpp:17:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "a body of the read frame of a Box reaches a writer of a Box of the type of the frame")
# A body that reaches a static Box with no capture passes the gate of the
# captures of the read frame, and the rule borrow-match refuses its move of
# the Box.
foundation_neg_compile_test(neg_core_box_read_consume_static_box
  "neg_core_box_read_consume_static_box\\.cpp:23:[0-9]+: error: this arm of a borrow match writes the sum that the match reads \\(move box\\)"
  "the payload that the arm borrows can end while the arm holds its reference")
foundation_neg_compile_test(neg_core_box_read_hole_of_static_box
  "neg_core_box_read_hole_of_static_box\\.cpp:24:[0-9]+: error: this arm of a borrow match writes the sum that the match reads \\(move box\\)"
  "the payload that the arm borrows can end while the arm holds its reference")
# A body that reaches a writer of the Box of its frame through a closure that it
# captures, an erased object, or an argument of the door does not compile:
# each one compiles with no gate and reads freed storage.
foundation_neg_compile_test(neg_core_box_read_nested_closure
  "neg_core_box_read_nested_closure\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "a body of the read frame of a Box reaches a writer of a Box of the type of the frame")
foundation_neg_compile_test(neg_core_box_read_erased_closure
  "neg_core_box_read_erased_closure\\.cpp:18:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&\\)"
  "A CallRef hides the captures of its callable, so give the door the callable itself")
foundation_neg_compile_test(neg_core_box_read_argument_box
  "neg_core_box_read_argument_box\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "a body of the read frame of a Box reaches a writer of a Box of the type of the frame")
foundation_neg_compile_test(neg_core_box_read_argument_closure
  "neg_core_box_read_argument_closure\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::core::with_view\\(const Box<T, Place>&, Body&&, Args&& \\.\\.\\.\\)"
  "a body of the read frame of a Box reaches a writer of a Box of the type of the frame")
# A Box of a linear payload has no frame door, as an Option of a linear
# payload has none: the body could move the object out and leave the Box full.
foundation_neg_compile_test(neg_core_box_frame_linear_payload
  "neg_core_box_frame_linear_payload\\.cpp:17:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&\\) .with T = Hole<8, 8>"
  "a Box of a linear payload has no frame door")
# The frame of a Box with arguments refuses an argument that is a writer of a
# Box of the type of the frame: a Box that is not const, and a closure that
# captures such a Box (GivesNoBoxWriter of foundation/core/Ref.h).
foreach(_frame_argument box closure)
  foundation_neg_compile_test(neg_core_box_frame_argument_${_frame_argument}
    "neg_core_box_frame_argument_${_frame_argument}\\.cpp:18:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&, Args&& \\.\\.\\.\\)"
    "an argument of a frame door is a writer of an object of the type of the receiver")
endforeach()

# A borrow match calls each arm that gets a reference into its receiver
# through the arm door call_arm of foundation/core/DoorGates.h, and a frame
# door states the same gate with admit_arm.  An arm that reaches a writer of an
# object of the type of the receiver meets the deleted twin of the door: a
# sum, an array, a list, a text and a Box.
foreach(_arm_fixture
    option_match_writes_its_option option_match_writes_an_alias option_match_given_arm
    option_match_ref_by_copy option_match_captures_this result_is_ok_and_writes_its_result
    one_of_match_writes_its_one_of fixed_array_update_writes_its_array
    masked_array_with_masked_replaces_its_array small_list_with_view_writes_its_list
    grow_text_with_view_writes_its_text segment_list_append_with_writes_its_list
    live_list_append_with_writes_its_list box_frame_moves_a_second_box)
  foundation_neg_compile_test(neg_core_arm_${_arm_fixture}
    "use of deleted function .constexpr void foundation::core::(call_arm|admit_arm)\\(const Receiver&"
    "an arm of a borrow match reaches a writer of an object of the type of the sum")
endforeach()
# The receiver stands behind the operator-> of a Box that the arm ends.  The
# arm door refuses the arm, and the kind stale-borrow of the rule view-escape
# refuses the read of the receiver after the call of the closure.
foundation_neg_compile_test(neg_core_arm_heap_array_element_ends_its_box
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum"
  "this use reads a borrow of box\\.array in held after a call of a closure that captures box")

# A Hole holds the storage of one object with no object in it.  Its mint
# from the allocation door takes the allocation tag and a shape of a power
# of two.  Its mint from a Box takes a Box that the caller gives up.  A Box
# builds in a Hole of its exact size and alignment that the caller gives up.
foundation_neg_compile_test(neg_core_hole_without_allocation_tag
  "no matching function for call to .mint_hole<8, 8>\\(foundation::effects::cap::IO\\)."
  "required for the satisfaction of .CanMintHole<Size, Align, Marker>. \\[with Size = 8; Align = 8; Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_hole_alignment_not_power
  "no matching function for call to .mint_hole<24, 12>\\(foundation::core::Alloc\\)."
  "the expression .holds_layout_facts\\(std::size_t, std::size_t\\)\\(Bytes, Align\\) \\[with Bytes = 24; Align = 12\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_hole_of_lvalue_box
  "no matching function for call to .mint_hole\\(foundation::core::Box<long unsigned int>&\\)."
  "cannot bind rvalue reference of type .foundation::core::Box<long unsigned int>&&. to lvalue of type .foundation::core::Box<long unsigned int>.")
foundation_neg_compile_test(neg_core_hole_of_const_box
  "no matching function for call to .mint_hole\\(std::remove_reference<const foundation::core::Box<long unsigned int>&>::type\\)."
  "have incompatible cv-qualifiers")
foundation_neg_compile_test(neg_core_box_in_hole_of_other_size
  "no matching function for call to .mint_box<uint64_t>\\(std::remove_reference<foundation::core::Hole<16, 8, foundation::core::Alloc>&>::type, uint64_t\\)."
  "the expression .Size == sizeof \\(T\\) \\[with Size = 16; T = long unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_box_in_hole_of_other_alignment
  "no matching function for call to .mint_box<TwoWords>\\(std::remove_reference<foundation::core::Hole<8, 8, foundation::core::Alloc>&>::type\\)."
  "the expression .Align == alignof \\(T\\) \\[with Align = 8; T = TwoWords\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_box_in_lvalue_hole
  "no matching function for call to .mint_box<uint64_t>\\(foundation::core::Hole<8, 8, foundation::core::Alloc>&, uint64_t\\)."
  "cannot bind rvalue reference of type .foundation::core::Hole<8, 8, foundation::core::Alloc>&&. to lvalue of type .foundation::core::Hole<8, 8, foundation::core::Alloc>.")
foundation_neg_compile_test(neg_core_hole_forged_box
  "redefinition of .class foundation::core::Box<T, Place>."
  "previous definition of .class foundation::core::Box<T, Place>.")
foundation_neg_compile_test(neg_core_hole_copied
  "use of deleted function .foundation::core::Hole<Size, Align, Place>::Hole\\(const foundation::core::Hole<Size, Align, Place>&\\) \\[with long unsigned int Size = 8; long unsigned int Align = 8; Place = foundation::core::Alloc\\]."
  "a Hole owns its storage alone: a copy would free the storage two times")

# A Box of a linear payload is linear.  Its assignment and the mint of a
# Hole from it end the payload with no consume, so each of the two is
# refused.
foundation_neg_compile_test(neg_core_box_of_linear_payload_assigned
  "use of deleted function .foundation::core::Box<T, Place>& foundation::core::Box<T, Place>::operator=\\(foundation::core::Box<T, Place>&&\\) requires +is_linear_box<T> \\[with T = foundation::core::Hole<8, 8>; Place = foundation::core::Alloc\\]."
  "an assignment ends the linear payload that the target Box holds")
foundation_neg_compile_test(neg_core_hole_of_box_of_linear_payload
  "no matching function for call to .mint_hole\\(std::remove_reference<foundation::core::Box<foundation::core::Hole<8, 8> >&>::type\\)."
  "required for the satisfaction of .DroppableBoxPayload<T>. \\[with T = foundation::core::Hole<8, 8, foundation::core::Alloc>\\]")
# A Box that a unit first names before its linear payload is complete is not
# linear, so its end stops the build.
foundation_neg_compile_test(neg_core_box_of_linear_payload_named_early
  "static assertion failed: a Box of a linear payload is linear only when a unit first names the Box where the payload is complete"
  "name the Box first after the definition of the payload")
# The two assignments of such a Box read the fact of its first naming, so the
# assignment is no deleted function.  It ends the payload of the target, and
# that end stops the build: the one error is the static assertion.
foundation_neg_compile_test(neg_core_box_of_linear_payload_named_early_assigned
  "static assertion failed: a Box of a linear payload is linear only when a unit first names the Box where the payload is complete"
  "In instantiation of .static constexpr void foundation::core::detail::owner::BoxState<T, Place>::end_elements\\(const foundation::core::detail::owner::BoxState<T, Place>&\\) \\[with T = Node; Place = foundation::core::Alloc\\].")

foundation_neg_compile_test(neg_core_box_mint_forged_body
  "no matching function for call to .foundation::core::Box<int>::Box\\(<brace-enclosed initializer list>\\)."
  "candidate expects at least 2 arguments, 1 provided")
foundation_neg_compile_test(neg_core_address_of_forged_body
  "no matching function for call to .foundation::core::Address::Address\\(<brace-enclosed initializer list>\\)."
  "candidate expects 2 arguments, 1 provided")

# ── The Atomic family ─────────────────────────────────────────────────
#
# An Atomic holds a lock-free value with one bit pattern for each value, or
# the word of a value that declares one, and each operation names its memory
# order.  The runtime test runs four threads, and foundation starts no thread,
# so test/fixy holds it.
#
# Each gate of a value is a disjunction of the three roads of a value.  At
# the default depth, GCC names the gate that refuses the value, and it gives
# the part that the value misses only at depth 2.  So each fixture of the
# value gate compiles at depth 2.

set(CRUCIBLE_ATOMIC_GATE_FIXTURES
  neg_core_atomic_padded_payload neg_core_atomic_float_payload neg_core_atomic_not_lock_free
  neg_core_atomic_word_without_key neg_core_atomic_word_incomplete neg_core_atomic_word_without_empty_word)
foundation_neg_compile_test(neg_core_atomic_padded_payload
  "required for the satisfaction of .OtherValueHasOwnBits<T>. \\[with T = Padded\\]"
  "the expression .has_unique_object_representations_v<T> \\[with T = Padded\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_atomic_float_payload
  "required for the satisfaction of .OtherValueHasOwnBits<T>. \\[with T = float\\]"
  "the expression .has_unique_object_representations_v<T> \\[with T = float\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_atomic_not_lock_free
  "required for the satisfaction of .OtherValueHasOwnBits<T>. \\[with T = WidePhase\\]"
  "the expression .__atomic_always_lock_free\\(long unsigned int, const volatile void\\*\\)\\(sizeof \\(T\\), 0\\) \\[with T = WidePhase\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_atomic_word_without_key
  "required for the satisfaction of .DeclaredWordIsComplete<T>. \\[with T = .*Seat\\]"
  "the required expression .foundation::core::atomic_word<T>::from_word\\(key, word\\). is invalid")
foundation_neg_compile_test(neg_core_atomic_word_incomplete
  "required for the satisfaction of .DeclaredWordIsComplete<T>. \\[with T = .*Seat\\]"
  "the required expression .foundation::core::atomic_word<T>::to_word\\(value\\). is invalid")
foundation_neg_compile_test(neg_core_atomic_word_without_empty_word
  "required for the satisfaction of .DeclaredWordIsComplete<T>. \\[with T = .*Seat\\]"
  ".empty_word. is not a member of .foundation::core::atomic_word<.*Seat>.")
foreach(_fixture IN LISTS CRUCIBLE_ATOMIC_GATE_FIXTURES)
  set_property(TEST ${_fixture} APPEND PROPERTY ENVIRONMENT "CRUCIBLE_NEG_EXTRA_FLAGS=-fconcepts-diagnostics-depth=2")
endforeach()
foundation_neg_compile_test(neg_core_atomic_fetch_add_enum
  "no matching function for call to .foundation::core::Atomic<Phase>::fetch_add_acq_rel\\(Phase\\)."
  "the expression .is_integral_v<_Tp> \\[with _Tp = Phase\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_atomic_fetch_or_signed
  "no matching function for call to .foundation::core::Atomic<int>::fetch_or_acq_rel\\(int\\)."
  "required for the satisfaction of .AtomicBits<T>. \\[with T = int\\]")
foundation_neg_compile_test(neg_core_atomic_copied
  "use of deleted function .foundation::core::Atomic<int>::Atomic\\(const foundation::core::Atomic<int>&\\)."
  "Pinned<T>: stable address")
foundation_neg_compile_test(neg_core_cache_line_borrow_of_temporary
  "use of deleted function .T& foundation::core::CacheLine<T>::operator\\*\\(\\) && \\[with T = int\\]."
  "a borrow of a temporary CacheLine dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_cache_line_arrow_of_temporary
  "use of deleted function .T\\* foundation::core::CacheLine<T>::operator->\\(\\) && \\[with T = foundation::core::Tally\\]."
  "a borrow of a temporary CacheLine dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_cache_line_get
  "has no member named .get."
  ".class foundation::core::CacheLine<int>.")
foundation_neg_compile_test(neg_core_sole_writer_mint_role_not_class
  "no matching function for call to .mint_sole_writer<int>\\(\\)."
  "the expression .is_class_v<Role> \\[with Role = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_sole_writer_mint_named_brand
  "no matching function for call to .mint_sole_writer<.*HeadRole, HeldBrand>\\(\\)."
  "the expression .sizeof ... \\(Arguments ...\\) == 0 \\[with Arguments = .*\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_sole_writer_bound_to_held_brand
  "invalid initialization of non-const reference of type .foundation::core::SoleWriter<\\{anonymous\\}::HeadRole, foundation::core::<lambda\\(\\)> > \\(&\\)\\(\\) noexcept. from an rvalue of type .<unresolved overloaded function type>."
  "neg_core_sole_writer_bound_to_held_brand\\.cpp:18:[0-9]+: error:")
foundation_neg_compile_test(neg_core_sole_writer_forged_specialization
  "template-id .mint_sole_writer<\\{anonymous\\}::OtherRole>. for .constexpr foundation::core::SoleWriter<\\{anonymous\\}::OtherRole, foundation::core::<lambda\\(\\)> > foundation::core::mint_sole_writer\\(\\). does not match any template declaration"
  "candidate is: .template<class Role, class ... Arguments, class Brand>  requires  SoleWriterMint<Role, Arguments ...> foundation::core::SoleWriter<Role, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> foundation::core::mint_sole_writer\\(\\).")
foundation_neg_compile_test(neg_core_sole_writer_copied
  "use of deleted function .foundation::core::SoleWriter<Role, Brand>::SoleWriter\\(const foundation::core::SoleWriter<Role, Brand>&\\)"
  "SoleWriter: a copy gives the cell a second writer")
foundation_neg_compile_test(neg_core_sole_writer_forged_key
  ".constexpr foundation::core::sole_writer_key::sole_writer_key\\(\\). is private within this context"
  "declared private here")
foundation_neg_compile_test(neg_core_sole_writer_store_without_proof
  "no matching function for call to .foundation::core::Atomic<long unsigned int, foundation::core::SoleWriter<.*HeadRole, .*> >::store_release\\(int\\)."
  "candidate expects 2 arguments, 1 provided")
foundation_neg_compile_test(neg_core_sole_writer_other_role
  "cannot convert .foundation::core::SoleWriter<.*TailRole, .*>. to .const foundation::core::SoleWriter<.*HeadRole, .*>&."
  "initializing argument 1 of .void foundation::core::Atomic<T, foundation::core::SoleWriter<Role, Identity> >::store_release")
foundation_neg_compile_test(neg_core_atomic_load_owned_shared
  ".class foundation::core::Atomic<long unsigned int>. has no member named .load_owned."
  "has no member named .load_owned.")
# The swap of the sequentially consistent order reads with relaxed order on
# failure, so its error holds no value.
foundation_neg_compile_test(neg_core_atomic_cas_seq_cst_failure_value
  ".struct foundation::core::CasLost. has no member named .observed."
  "has no member named .observed.")
# A seed reads its count when it is built, from a count with a name, and the
# swap of relaxed order is a door of the seed alone.
foundation_neg_compile_test(neg_core_atomic_count_seed_without_load_seed
  "no matching function for call to .foundation::core::Atomic<long unsigned int, foundation::core::Counter>::Seed::Seed\\(<brace-enclosed initializer list>\\)."
  "candidate expects 1 argument, 2 provided")
foundation_neg_compile_test(neg_core_atomic_count_seed_of_temporary
  "use of deleted function"
  "a seed refers to its count, and a temporary count ends at the end of the full expression")
foundation_neg_compile_test(neg_core_atomic_count_seed_swap_of_another_count
  ".class foundation::core::Atomic<long unsigned int, foundation::core::Counter>. has no member named .cas_weak_relaxed."
  "has no member named .cas_weak_relaxed.")
# A claim cell gives no holder with relaxed order, and it has no store that
# takes an identity.
foundation_neg_compile_test(neg_core_atomic_claim_relaxed_holder
  "use of deleted function"
  "a claim cell gives no holder with relaxed order")
foundation_neg_compile_test(neg_core_atomic_claim_store_of_an_identity
  ".class foundation::core::Atomic<foundation::core::ThreadIdentity, foundation::core::ThreadClaim>. has no member named .store_release."
  "has no member named .store_release.")
foundation_neg_compile_test(neg_core_sole_writer_default_brand
  "the brand is the identity of one writer.  DefaultBrand would give each writer of the role one type"
  "static assertion failed")
foundation_neg_compile_test(neg_core_sole_writer_exchange
  ".class foundation::core::Atomic<long unsigned int, foundation::core::SoleWriter<.*HeadRole, .*> >. has no member named .exchange_acq_rel."
  "has no member named .exchange_acq_rel.")
foundation_neg_compile_test(neg_core_atomic_writer_not_sole_writer
  "the writer is void, for a cell that each thread can write, Counter, for a count that each thread adds to, ThreadClaim, for the claim of a thread, SoleWriter<Role, Brand>, for a cell of one writer, SoleWriterProof<Owner, Role>, for the cell of an owner, or SoleFiller<Owner, Role>, for the cell of one filler"
  "static assertion failed")
# Only a count adds with relaxed order.  A count holds an integer that is
# not bool, and it has no store, so no thread publishes data through it.
foundation_neg_compile_test(neg_core_atomic_fetch_add_relaxed_shared
  ".class foundation::core::Atomic<long unsigned int>. has no member named .fetch_add_relaxed."
  "has no member named .fetch_add_relaxed.")
foundation_neg_compile_test(neg_core_atomic_count_of_bool
  "Atomic<T, Counter>: a count is an integer that is not bool, because only an integer has an addition"
  "static assertion failed")
foundation_neg_compile_test(neg_core_atomic_count_store
  ".class foundation::core::Atomic<long unsigned int, foundation::core::Counter>. has no member named .store_release."
  "has no member named .store_release.")
# share_atomic_cells of foundation/core/AtomicCells.h lends a shared View of
# the run of a frame only when each element is a cell of the base.
foundation_neg_compile_test(neg_core_atomic_cells_plain_element
  "no matching function for call to .share_atomic_cells\\(foundation::core::ViewMut<int, .*, 4>&\\)."
  "required for the satisfaction of .AtomicCell<T>. \\[with T = int\\]")
foundation_neg_compile_test(neg_core_atomic_cells_class_with_cell
  "no matching function for call to .share_atomic_cells\\(foundation::core::ViewMut<.*CountedSlot, .*, 4>&\\)."
  "required for the satisfaction of .AtomicCell<T>. \\[with T = .*CountedSlot\\]")

# The cell of 128 bits of foundation/os/WideAtomic.h holds a value of 16
# bytes with one bit pattern for each value, as its compare-and-swap compares
# the bits of the value.
foundation_neg_compile_test(neg_os_wide_atomic_twelve_bytes
  "required for the satisfaction of .WideAtomicValue<T>. \\[with T = .*ThreeWords\\]"
  "the expression .sizeof \\(T\\) == 16 \\[with T = .*ThreeWords\\]. evaluated to .false.")
foundation_neg_compile_test(neg_os_wide_atomic_padded_value
  "required for the satisfaction of .WideAtomicValue<T>. \\[with T = .*AddressAndTag\\]"
  "the expression .has_unique_object_representations_v<T> \\[with T = .*AddressAndTag\\]. evaluated to .false.")

# ── The Scalar family: decode and enum_from ───────────────────────────
#
# decode gives a value only when each bool byte is 0 or 1 and each value of
# a closed enumeration names an enumerator.  The two types have one size, the
# source has no padding, and a part whose bytes are not its whole value is
# refused: an address, a union, a bit-field, an empty class and a sealed
# class.  enum_from and enum_at refuse an enumeration with no enumerator.
foundation_test(test_core_scalar)
crucible_property_test(test_core_scalar)
# Each operation of the family gives the answer of its std form for each
# input that the std form defines.
foundation_test(test_core_scalar_oracle)
crucible_property_test(test_core_scalar_oracle)
# The fixed text and the padded text of the Report family give the text of
# printf for each value, count of decimals, width, side and sign.
foundation_test(test_core_fixed_text)
crucible_property_test(test_core_fixed_text)

foundation_neg_compile_test(neg_core_decode_pointer_member
  "no matching function for call to .decode<HoldsAddress>\\(uint64_t\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ To\\) \\[with To = HoldsAddress\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_decode_union
  "no matching function for call to .decode<PhaseOrByte>\\(uint8_t\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ To\\) \\[with To = PhaseOrByte\\]. evaluated to .false.")
# An empty base holds no byte of its class.  A member that cannot share the
# place of the empty base starts past it, so the class holds padding, and it is
# no source of bit_cast.  An empty base that only its own class builds is a
# key, so decode refuses its class.
foundation_neg_compile_test(neg_core_bit_cast_from_padding_of_a_base
  "no matching function for call to .bit_cast<uint64_t>\\(PaddedByBase\\)."
  "the expression .has_no_padding_bit_at\\(.*\\(\\^\\^ From\\) \\[with From = PaddedByBase\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_decode_into_a_class_with_a_key_base
  "no matching function for call to .decode<WordWithKey>\\(uint32_t\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ To\\) \\[with To = WordWithKey\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_decode_size_mismatch
  "no matching function for call to .decode<uint32_t>\\(uint16_t\\)."
  "the expression .sizeof \\(To\\) == sizeof \\(From\\) \\[with To = unsigned int; From = short unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_decode_padded_source
  "no matching function for call to .decode<uint64_t>\\(Padded\\)."
  "the expression .has_no_padding_bit_at\\(.*\\(\\^\\^ From\\) \\[with From = Padded\\]. evaluated to .false.")
# A fixed list of more than padded_list_limit elements with a padding bit, as
# one array and as an array of arrays, is refused in the body of the array.
foundation_neg_compile_test(neg_core_fixed_array_of_padded_elements
  "In instantiation of .class foundation::core::detail::ArrayStorage<Padded, 64"
  "static assertion failed: FixedArray<T, N> holds a list of more than padded_list_limit \\(63\\) elements with a padding bit")
foundation_neg_compile_test(neg_core_fixed_array_of_padded_lists
  "In instantiation of .class foundation::core::detail::ArrayStorage<foundation::core::FixedArray<Padded, 8>, 8"
  "static assertion failed: FixedArray<T, N> holds a list of more than padded_list_limit \\(63\\) elements with a padding bit")
foundation_neg_compile_test(neg_core_scalar_bit_cast_bool
  "no matching function for call to .bit_cast<bool>\\(uint8_t\\)."
  "the expression .!has_checked_leaf_at\\(.*\\(\\^\\^ T\\) \\[with T = bool\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_bit_cast_enumeration
  "no matching function for call to .bit_cast<Phase>\\(uint8_t\\)."
  "the expression .!has_checked_leaf_at\\(.*\\(\\^\\^ T\\) \\[with T = Phase\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_bit_cast_niche
  "no matching function for call to .bit_cast<NicheWord>\\(uint32_t\\)."
  "the expression .!has_checked_leaf_at\\(.*\\(\\^\\^ T\\) \\[with T = NicheWord\\]. evaluated to .false.")
# read_word and write_low_bytes take a run whose count is in the type, from 1 to 8 bytes.  A
# word does not come from a run of narrower elements by its bits, because the read waits for
# each store that filled the run.
foundation_test(test_core_byte_word)
foundation_neg_compile_test(neg_core_read_word_of_a_dynamic_run
  "error: use of deleted function .void foundation::core::read_word\\(.*T = const std::byte.*Count = 18446744073709551615"
  "read_word takes a run of 1 to 8 bytes whose count is in the type: take window<N>\\(offset\\) of the View")
foundation_neg_compile_test(neg_core_read_word_of_nine_bytes
  "error: use of deleted function .void foundation::core::read_word\\(.*T = const std::byte.*Count = 9"
  "read_word takes a run of 1 to 8 bytes whose count is in the type.*read each 8 bytes of a longer run by itself")
foundation_neg_compile_test(neg_core_write_low_bytes_of_a_dynamic_run
  "error: use of deleted function .void foundation::core::write_low_bytes\\("
  "write_low_bytes takes a run of 1 to 8 bytes whose count is in the type: take_window<N>\\(run, offset\\)")
foundation_neg_compile_test(neg_core_bit_cast_word_from_bytes
  "error: use of deleted function .void foundation::core::bit_cast\\(.*To = long unsigned int"
  "a word does not come from a run of narrower elements.*call read_word<ByteOrder::little>\\(run.view\\(\\)\\)")
foundation_neg_compile_test(neg_core_decode_word_from_narrow_elements
  "error: use of deleted function .void foundation::core::decode\\(.*To = long unsigned int"
  "a word does not come from a run of narrower elements.*Join two wider elements with a shift")
foundation_neg_compile_test(neg_core_enum_from_no_enumerator
  "no matching function for call to .enum_from<Strong>\\(int\\)."
  "the expression .has_enumerators\\(.*\\(\\^\\^ E\\) \\[with E = Strong\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_enum_at_no_enumerator
  "no matching function for call to .enum_at<Strong>\\(int\\)."
  "the expression .has_enumerators\\(.*\\(\\^\\^ E\\) \\[with E = Strong\\]. evaluated to .false.")
# enum_from of an open enumeration is total, so its result is no Option.
foundation_neg_compile_test(neg_core_enum_from_open_option
  "request for member .is_some. in .*which is of non-class type .Code."
  "enum_from<Code>\\(300\\)")
# enum_from_field reads only a field whose each value names an enumerator,
# from a word that is no bool.
foundation_neg_compile_test(neg_core_enum_from_field_too_wide
  "no matching function for call to .enum_from_field<Phase, 3>\\(uint8_t\\)."
  "required for the satisfaction of .FullField<E, Width>. \\[with E = Phase; Width = 3\\]"
  "the expression .\\(is_full_field<E, Width>\\)\\(\\) \\[with E = Phase; Width = 3\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_enum_from_field_bool_word
  "no matching function for call to .enum_from_field<Side, 1>\\(const bool&\\)."
  "the expression .!\\(same_as<Word, bool>\\) \\[with Word = bool\\]. evaluated to .false.")

# ── The EnumMatch family: match_enum, arm, otherwise and enumerators ──
#
# A match over a closed enumeration names each enumerator in one arm, and a
# match over an open enumeration takes one arm otherwise.  A stated set names
# each enumerator one time.  A forged value of a closed enumeration ends the
# process.
foundation_test(test_core_enum_match)
foundation_neg_compile_test(neg_core_match_enum_missing_enumerator
  "static assertion failed: match_enum: no arm names the enumerator"
  "the enumerator seq_cst of Strength")
# An arm of a closed enumeration names no value with no enumerator, and the
# arms of an open enumeration name no such value two times.
foundation_neg_compile_test(neg_core_match_enum_closed_value_without_enumerator
  "static assertion failed: match_enum: an arm of a closed enumeration names a value that no enumerator names"
  "so the arm never runs for it")
foundation_neg_compile_test(neg_core_match_enum_open_value_twice
  "static assertion failed: match_enum: the arms name one value with no enumerator two times"
  "so only the first of them runs for it")
foundation_neg_compile_test(neg_core_match_enum_named_twice
  "static assertion failed: match_enum: the arms name one value two times"
  "the enumerator acquire of Strength")
foundation_neg_compile_test(neg_core_match_enum_otherwise_closed
  "static assertion failed: match_enum: a closed enumeration takes no arm otherwise"
  "name each enumerator in an arm")
foundation_neg_compile_test(neg_core_match_enum_open_without_otherwise
  "static assertion failed: match_enum: an open enumeration takes one arm otherwise"
  "for each value that no other arm names")
foundation_neg_compile_test(neg_core_match_enum_foreign_arm
  "no matching function for call to .match_enum\\(Strength"
  "ArmOf<E, typename std::remove_cvref<Arms>::type> && \\.\\.\\.\\) .with E = Strength")
foundation_neg_compile_test(neg_core_match_enum_result_types
  "static assertion failed: match_enum: each arm gives one result type"
  "match_enum\\(E, Arms&& \\.\\.\\.\\) .with E = Strength")
foundation_neg_compile_test(neg_core_enumerators_twice
  "static assertion failed: enumerators: a stated set names each enumerator of its enumeration one time"
  "make_enumerators_\\(\\) .with auto First = Strength::acquire")
foundation_neg_compile_test(neg_core_match_enum_linear_capture
  "use of deleted function .void foundation::core::arm\\(Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")

# The gates of a number and the arithmetic.  bool, a character type and
# long double are no number of the family.  The two operands of an
# operation have one type, and widening_mul takes unsigned operands.
foundation_test(test_core_scalar_arith)
crucible_property_test(test_core_scalar_arith)

# The tree divides 128 bits by 64 bits through divide_wide of
# foundation/core/Arithmetic.h, and converts 128 bits to double through
# fp::convert_wide_to_double of foundation/core/Float.h.  So no archive of the
# tree imports a helper of 128 bits of libgcc.  check_no_wide_helper.cmake
# reads the undefined symbols of the archives of the base and of the product,
# and of a control object that imports each helper.
add_library(wide_helper_control OBJECT wide_helper_control.cpp)
target_link_libraries(wide_helper_control PRIVATE foundation)
crucible_script_test(NAME no_wide_helper_import
  COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM}
          "-DARCHIVES=$<TARGET_FILE:foundation>|$<TARGET_FILE:fixy>|$<TARGET_FILE:crucible>|$<TARGET_FILE:crucible_cipher>|$<TARGET_FILE:crucible_perf>|$<TARGET_FILE:crucible_vigil>"
          -DCONTROL=$<TARGET_OBJECTS:wide_helper_control>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_no_wide_helper.cmake)
set_tests_properties(no_wide_helper_import PROPERTIES LABELS "foundation")

foundation_neg_compile_test(neg_core_scalar_max_of_bool
  "use of invalid variable template .max_of<bool>."
  "required for the satisfaction of .Arithmetic<T>. \\[with T = bool\\]")
foundation_neg_compile_test(neg_core_scalar_max_of_char
  "use of invalid variable template .max_of<char>."
  "required for the satisfaction of .Arithmetic<T>. \\[with T = char\\]")
foundation_neg_compile_test(neg_core_scalar_epsilon_of_long_double
  "use of invalid variable template .epsilon_of<long double>."
  "required for the satisfaction of .Float<T>. \\[with T = long double\\]")
foundation_neg_compile_test(neg_core_scalar_epsilon_of_integer
  "use of invalid variable template .epsilon_of<int>."
  "required for the satisfaction of .Float<T>. \\[with T = int\\]")
foundation_neg_compile_test(neg_core_scalar_checked_add_char
  "no matching function for call to .checked_add\\(char, char\\)."
  "the expression .!\\(same_as<T, char>\\) \\[with T = char\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_checked_add_mixed
  "no matching function for call to .checked_add\\(int, unsigned int\\)."
  "deduced conflicting types for parameter .T. \\(.int. and .unsigned int.\\)")
foundation_neg_compile_test(neg_core_scalar_gcd_float
  "no matching function for call to .gcd\\(double, double\\)."
  "required for the satisfaction of .Integer<T>. \\[with T = double\\]")
foundation_neg_compile_test(neg_core_scalar_widening_mul_signed
  "no matching function for call to .widening_mul\\(int, int\\)."
  "the expression .is_unsigned_v<T> \\[with T = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_wide_product_signed
  "template constraint failure for .template<class T>  requires  UnsignedInteger<T> struct foundation::core::WideProduct."
  "the expression .is_unsigned_v<T> \\[with T = int\\]. evaluated to .false.")

# A Strict has no implicit conversion from or to its integer, and it takes
# only a value of its own type.  Two Strict of different types, and a Strict
# and a plain integer, do not mix in an operation.
foundation_neg_compile_test(neg_core_strict_mixed_types
  "no match for .operator\\+. \\(operand types are .const foundation::core::Strict<unsigned int>. and .const foundation::core::Strict<long unsigned int>.\\)"
  "neg_core_strict_mixed_types.cpp:12:")
foundation_neg_compile_test(neg_core_strict_add_integer
  "no match for .operator\\+. \\(operand types are .const foundation::core::Strict<long unsigned int>. and .uint64_t."
  "neg_core_strict_add_integer.cpp:11:")
foundation_neg_compile_test(neg_core_strict_to_integer
  "cannot convert .const foundation::core::Strict<long unsigned int>. to .const uint64_t."
  "neg_core_strict_to_integer.cpp:10:")
foundation_neg_compile_test(neg_core_strict_from_integer
  "conversion from .uint64_t. .aka .long unsigned int.. to non-scalar type .const foundation::core::Strict<long unsigned int>. requested"
  "explicit conversion function was not considered")
foundation_neg_compile_test(neg_core_strict_from_narrower_integer
  "use of deleted function .foundation::core::Strict<T>::Strict\\(Other\\) \\[with Other = unsigned int; T = long unsigned int\\].: a Strict takes a value of its own type"
  "neg_core_strict_from_narrower_integer.cpp:10:")

# Compare, select and convert.  compare takes two integers, a Bounds comes
# only from its two doors, widen takes only a pair whose values all fit, and
# narrow gives an integer.
foundation_test(test_core_scalar_convert)
crucible_property_test(test_core_scalar_convert)

foundation_neg_compile_test(neg_core_scalar_compare_float
  "no matching function for call to .compare\\(double, double\\)."
  "required for the satisfaction of .Integer<Left>. \\[with Left = double\\]")
foundation_neg_compile_test(neg_core_scalar_compare_bool
  "no matching function for call to .compare\\(bool, int\\)."
  "the expression .!\\(same_as<T, bool>\\) \\[with T = bool\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_bounds_swapped
  "no matching function for call to .bounds<10, 0>\\(\\)."
  "the expression .Lo <= Hi \\[with Lo = 10; Hi = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_bounds_nan
  "no matching function for call to .bounds<foundation::core::quiet_nan_of<double>, 1.0e\\+0>\\(\\)."
  "the expression .Lo <= Hi \\[with Lo = \\+QNaN; Hi = 1.0e\\+0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_bounds_constructor
  ".constexpr foundation::core::Bounds<T>::Bounds\\(T, T\\) \\[with T = int\\]. is private within this context"
  "neg_core_scalar_bounds_constructor.cpp:8:")
foundation_neg_compile_test(neg_core_scalar_bounds_decode
  "no matching function for call to .decode<foundation::core::Bounds<int> >\\(const uint64_t&\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ To\\) \\[with To = foundation::core::Bounds<int>\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_widen_signed_to_unsigned
  "no matching function for call to .widen<unsigned int>\\(int\\)."
  "the expression .fits_each_value_in\\(.*\\)\\(\\{Float<From>, is_signed_v<From>, sizeof \\(From\\)\\}, \\{Float<To>, is_signed_v<To>, sizeof \\(To\\)\\}\\) \\[with From = int; To = unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_widen_to_narrower
  "no matching function for call to .widen<uint8_t>\\(unsigned int\\)."
  "the expression .fits_each_value_in\\(.*\\)\\(\\{Float<From>, is_signed_v<From>, sizeof \\(From\\)\\}, \\{Float<To>, is_signed_v<To>, sizeof \\(To\\)\\}\\) \\[with From = unsigned int; To = unsigned char\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_narrow_to_float
  "no matching function for call to .narrow<double>\\(int\\)."
  "required for the satisfaction of .Integer<To>. \\[with To = double\\]")
foundation_neg_compile_test(neg_core_scalar_unsigned_abs_unsigned
  "no matching function for call to .unsigned_abs\\(unsigned int\\)."
  "the expression .is_signed_v<T> \\[with T = unsigned int\\]. evaluated to .false.")

# The bit operations.  Each operation other than byteswap takes an unsigned
# value, and the Integer gate refuses bool.  On x86_64 the unit
# popcount_unit_baseline.cpp compiles for x86-64, which has no POPCNT, so the
# SWAR form of popcount runs in each build beside the unit of the test.  The
# baseline unit comes first on the link line, so the link keeps its copy of
# each shared body.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_test(test_core_scalar_bits popcount_unit_baseline.cpp test_core_scalar_bits.cpp)
  set_source_files_properties(popcount_unit_baseline.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
  target_compile_definitions(test_core_scalar_bits PRIVATE CRUCIBLE_TEST_HAS_BASELINE_UNIT=1)
else()
  foundation_test(test_core_scalar_bits)
  target_compile_definitions(test_core_scalar_bits PRIVATE CRUCIBLE_TEST_HAS_BASELINE_UNIT=0)
endif()
crucible_property_test(test_core_scalar_bits)

foundation_neg_compile_test(neg_core_scalar_popcount_signed
  "no matching function for call to .popcount\\(int\\)."
  "the expression .is_unsigned_v<T> \\[with T = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_rotl_bool
  "no matching function for call to .rotl\\(bool, int\\)."
  "the expression .!\\(same_as<T, bool>\\) \\[with T = bool\\]. evaluated to .false.")

# The operations of a floating value.  Each one takes float or double, so
# long double and an integer do not compile.
foundation_test(test_core_scalar_float)
crucible_property_test(test_core_scalar_float)

foundation_neg_compile_test(neg_core_scalar_fp_long_double
  "no matching function for call to .is_nan\\(long double\\)."
  "required for the satisfaction of .Float<T>. \\[with T = long double\\]")
foundation_neg_compile_test(neg_core_scalar_fp_sqrt_integer
  "no matching function for call to .sqrt\\(int\\)."
  "required for the satisfaction of .Float<T>. \\[with T = int\\]")

# exchange and swap move a value with no throw.  A Pinned type does not
# move, and a const object cannot take a value.
foundation_test(test_core_scalar_values)
crucible_property_test(test_core_scalar_values)

foundation_neg_compile_test(neg_core_scalar_exchange_pinned
  "no matching function for call to .exchange\\(Anchored&, Anchored\\)."
  "the expression .is_nothrow_move_constructible_v<T> \\[with T = Anchored\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_swap_const
  "no match for call to .\\(const foundation::core::detail::SwapValues\\) \\(const int&, const int&\\)."
  "required for the satisfaction of .Exchangeable<T>. \\[with T = const int\\]")
foundation_neg_compile_test(neg_closure_race_at_concurrent_door
  "static assertion failed: run_concurrently: the body captures .count. \\(field count, type int&\\)"
  "The first part that refuses it: int")
foundation_neg_compile_test(neg_closure_view_mut_at_concurrent_door
  "static assertion failed: run_concurrently: the body captures .run. \\(field run, type const foundation::core::ViewMut<int, \\{anonymous\\}::RunBrand>&\\)"
  "The first part that refuses it: foundation::core::ViewMut<int, \\{anonymous\\}::RunBrand>")
foundation_neg_compile_test(neg_closure_borrow_at_escaping_door
  "static assertion failed: run_later: the body captures .values. \\(field values, type foundation::core::View<const int>\\)"
  "so a borrow dangles")
foundation_neg_compile_test(neg_closure_policy_states_no_stores
  "DoorPolicy: a policy states in its field stores what the door does"
  "in .constexpr. expansion of .foundation::closure::refuse_unstated_stores"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
# An answer that the policy itself shows as false stops the build too.
foundation_neg_compile_test(neg_closure_policy_reaches_no_caller_beside
  "DoorPolicy: the field stores says ReachesNoCaller, but the door does not escape"
  "in .constexpr. expansion of .foundation::closure::check_closure"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
foundation_neg_compile_test(neg_closure_policy_answer_is_no_enumerator
  "DoorPolicy: the value of the field stores is no answer"
  "in .constexpr. expansion of .foundation::closure::check_closure"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
foundation_neg_compile_test(neg_closure_index_of_a_call_at_escaping_door
  "static assertion failed: run_later: the body captures .position. \\(field position, type foundation::core::BrandedIndex<"
  "The type names the brand of a call, and the door runs the body past the end of that call")
foundation_neg_compile_test(neg_transfer_lends_no_wait_outside_the_base
  "a_class_outside_the_base_states_lends_no_wait"
  "non-constant condition for static assertion")
# The list of the walk engine drops a vector type, and the walk judges it before the list.
foundation_neg_compile_test(neg_transfer_vector_member_is_not_sendable
  "static assertion failed"
  "foundation::transfer::Property::Send. .with T = .unnamed.::LaneBatch.. evaluated to .false.")
foundation_neg_compile_test(neg_transfer_statement_outside_its_seal
  "a_statement_of_transfer_facts_stands_outside_its_seal"
  "foundation::transfer::detail::statement_of"
  "non-constant condition for static assertion")
# A class that copies from a const object holds a transfer property only when
# its statement of refers_deep names a const target.  A const first type
# argument names no target.
foundation_neg_compile_test(neg_transfer_deep_copy_names_a_writable_target
  "static assertion failed"
  "deep_target::WritesOtherTarget<const int, int>")
# The target of a borrow is the type that its statement names, also when the
# first type argument is const, in the transfer rule and in the store check.
foundation_neg_compile_test(neg_transfer_borrow_names_a_writable_target
  "static assertion failed"
  "borrow_target::WritesNamedTarget<const int, int>")
# A borrow class that holds no pointer and no reference, at each depth, and
# states no refers_by_number{} with a resource names no object.  The kind
# number-borrow of the quarantine plugin gives its own line for each.
foundation_neg_compile_test(neg_transfer_borrow_holds_a_bare_number
  "static assertion failed: transfer: a class states refers\\{\\}, refers_unique\\{\\} or refers_deep\\{\\}, and it holds no pointer and no reference"
  "static assertion failed: BareNumberRef"
  "this borrow class names no object by a pointer: BareNumberRef")
foundation_neg_compile_test(neg_transfer_unique_borrow_holds_a_nested_number
  "static assertion failed: transfer: a class states refers\\{\\}, refers_unique\\{\\} or refers_deep\\{\\}, and it holds no pointer and no reference"
  "static assertion failed: NestedNumberRef"
  "this borrow class names no object by a pointer: NestedNumberRef")
foundation_neg_compile_test(neg_transfer_number_borrow_names_no_resource
  "static assertion failed: transfer: a class states refers\\{\\}, refers_unique\\{\\} or refers_deep\\{\\}, and it holds no pointer and no reference"
  "static assertion failed: NoResourceRef"
  "this borrow class names no object by a pointer: NoResourceRef")
# The read of the parts of a named class checks the brands of its members
# (check_member_brands_ of foundation/core/TypeParts.h).  Each refusal gives
# its rule and then the member.
foundation_neg_compile_test(neg_core_member_holds_a_scope_brand
  "static assertion failed: brand: a member of this named class holds a scope brand"
  "static assertion failed: Holder::stamp")
foundation_neg_compile_test(neg_core_member_holds_a_nested_scope_brand
  "static assertion failed: brand: a member of this named class holds a scope brand"
  "static assertion failed: Holder::stamp")
foundation_neg_compile_test(neg_core_nested_class_holds_a_scope_brand
  "write it beside that template, as a class template that takes the outer class as its argument"
  "static assertion failed: Latch<.*>::Seat::stamp")
foundation_neg_compile_test(neg_core_member_holds_a_fresh_brand
  "static assertion failed: brand: a member of this named class holds the fresh brand of one mint site"
  "static assertion failed: Holder::stamp")
foundation_neg_compile_test(neg_core_member_holds_a_nested_fresh_brand
  "static assertion failed: brand: a member of this named class holds the fresh brand of one mint site"
  "static assertion failed: Holder::stamp")
foundation_neg_compile_test(neg_core_member_holds_an_unstated_epoch_brand
  "static assertion failed: brand: a member of this class holds an epoch brand"
  "static assertion failed: Holder::stamp"
  "a member holds an epoch brand that its class does not state: Holder: stamp")
foundation_neg_compile_test(neg_core_member_holds_a_second_epoch_brand
  "static assertion failed: brand: a member of this class holds an epoch brand"
  "static assertion failed: Holder::second"
  "a member holds an epoch brand that its class does not state: Holder: second")
foundation_neg_compile_test(neg_core_member_arena_in_a_wrapper
  "static assertion failed: brand: a member of this class holds an arena of a member tag inside a different type"
  "static assertion failed: Holder::scratch"
  "Holder: scratch, the arena of the member tag Holder::Scratch inside a different type")
foundation_neg_compile_test(neg_core_member_arena_in_a_nested_wrapper
  "static assertion failed: brand: a member of this class holds an arena of a member tag inside a different type"
  "static assertion failed: Holder::scratch"
  "Holder: scratch, the arena of the member tag Holder::Scratch inside a different type")
foundation_neg_compile_test(neg_core_member_arena_of_a_foreign_tag
  "static assertion failed: brand: a member of this class is an arena of a member tag that is no nested class"
  "static assertion failed: Holder::scratch"
  "Holder: scratch, the member tag Other::Scratch is no nested class of the class")
foundation_neg_compile_test(neg_core_member_arena_of_a_namespace_tag
  "static assertion failed: brand: a member of this class is an arena of a member tag that is no nested class"
  "static assertion failed: Holder::scratch"
  "Holder: scratch, the member tag Scratch is no nested class of the class")
foundation_neg_compile_test(neg_core_member_arenas_share_a_tag
  "static assertion failed: brand: two members of this class hold an arena of one member tag"
  "static assertion failed: Holder::second"
  "Holder: second, a second member of the member tag Holder::Scratch")
foundation_neg_compile_test(neg_core_member_arenas_of_two_kinds_share_a_tag
  "static assertion failed: brand: two members of this class hold an arena of one member tag"
  "static assertion failed: Holder::epochs"
  "Holder: epochs, a second member of the member tag Holder::Scratch")
foundation_neg_compile_test(neg_core_member_tag_names_no_member
  "static assertion failed: brand: this class nests a member tag"
  "static assertion failed: Holder::Scratch"
  "Holder: the member tag Holder::Scratch names no member")
foundation_neg_compile_test(neg_core_member_second_tag_names_no_member
  "static assertion failed: brand: this class nests a member tag"
  "static assertion failed: Holder::Spare"
  "Holder: the member tag Holder::Spare names no member")
foundation_neg_compile_test(neg_core_store_borrow_names_a_writable_target
  "use of deleted function .void foundation::core::with_bump_arena\\(Marker, ArenaBlockSize, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# A binding takes the key of its channel, and only the channel builds the
# key, so code outside the channel binds nothing.
foundation_neg_compile_test(neg_channel_binding_with_a_key_from_outside_its_channel
  "foundation::BindingKey<Channel>::BindingKey\\(\\) \\[with Channel = outside_key::Plain\\]. is private within this context"
  "neg_channel_binding_with_a_key_from_outside_its_channel\\.cpp:21:[0-9]+: error:")
# A class that states synchronized{} keeps each part that a holder writes
# with no order private, and the walk names a public plain member.
foundation_neg_compile_test(neg_transfer_synchronized_with_a_public_plain_member
  "static assertion failed: transfer: a class states synchronized\\{\\}, but a part of it that is not private"
  "static assertion failed: public_member::PublicCount"
  "static assertion failed: public_member::PublicCount::count")
# A statement of sendable{} moves no object of a class that states
# thread_bound{}: the walk names the class and the bound class, for a member
# and for the target of a pointer.
foundation_neg_compile_test(neg_transfer_sendable_over_a_bound_member
  "static assertion failed: transfer: a class states sendable\\{\\}, but a part of it reaches a class that states"
  "static assertion failed: bound_member::Parcel"
  "static assertion failed: bound_member::Sink")
foundation_neg_compile_test(neg_transfer_sendable_over_a_bound_pointer
  "static assertion failed: transfer: a class states sendable\\{\\}, but a part of it reaches a class that states"
  "static assertion failed: bound_pointer::Courier"
  "static assertion failed: bound_pointer::Sink")
foundation_neg_compile_test(neg_core_values_as_const_temporary
  "use of deleted function .void foundation::core::as_const\\(const T&&\\) \\[with T = int\\]."
  "as_const of a temporary gives a reference that dangles at the end of the full expression")

# An Id holds an unsigned word of a tag class, with no default constructor
# and no arithmetic.  Its highest word is the niche of its Option.
foundation_test(test_core_scalar_id)
crucible_property_test(test_core_scalar_id)

foundation_neg_compile_test(neg_core_scalar_id_signed_word
  "template constraint failure for .template<class Tag, class Word>  requires \\(UnsignedInteger<Word>\\) && \\(is_class_v<Tag>\\) class foundation::core::Id."
  "required for the satisfaction of .UnsignedInteger<Word>. \\[with Word = int\\]")
foundation_neg_compile_test(neg_core_scalar_id_tag_not_a_class
  "template constraint failure for .template<class Tag, class Word>  requires \\(UnsignedInteger<Word>\\) && \\(is_class_v<Tag>\\) class foundation::core::Id."
  "the expression .is_class_v<Tag> \\[with Tag = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_scalar_id_arithmetic
  "no match for .operator\\+. \\(operand types are .const SlotId. \\{aka .const foundation::core::Id<SlotTag, unsigned int>.\\} and .const SlotId."
  "neg_core_scalar_id_arithmetic.cpp:12:")
foundation_neg_compile_test(neg_core_scalar_id_default
  "no matching function for call to .foundation::core::Id<SlotTag, unsigned int>::Id\\(\\)."
  "neg_core_scalar_id_default.cpp:11:")

# A Quantity holds an Integer or a Float in one unit of namespace unit.  Two
# units do not meet in a sum or a compare, a product has the product of the
# units, a conversion keeps the dimension, and a float quantity and an
# integer quantity do not meet in one operation.
foundation_test(test_core_scalar_quantity)
crucible_property_test(test_core_scalar_quantity)

foundation_neg_compile_test(neg_core_scalar_quantity_not_a_unit
  "template constraint failure for .template<class UnitTag, class Rep>  requires \\(QuantityUnit<UnitTag>\\) && \\(Arithmetic<Rep>\\) class foundation::core::Quantity."
  "required for the satisfaction of .QuantityUnit<UnitTag>. \\[with UnitTag = Kilobyte\\]")
foundation_neg_compile_test(neg_core_scalar_quantity_checked_add_of_float
  "no matching function for call to .checked_add\\(const foundation::core::Quantity<foundation::core::unit::Byte, double>&, const foundation::core::Quantity<foundation::core::unit::Byte, double>&\\)."
  "required for the satisfaction of .Integer<Rep>. \\[with Rep = double\\]")
foundation_neg_compile_test(neg_core_scalar_quantity_float_and_integer
  "no matching function for call to .add\\(const foundation::core::Quantity<foundation::core::unit::Byte, double>&, const foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>&\\)."
  "deduced conflicting types for parameter .Rep. \\(.double. and .long unsigned int.\\)")
foundation_neg_compile_test(neg_core_scalar_quantity_product_plus_seconds
  "no matching function for call to .checked_add\\(const foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>&, const foundation::core::Quantity<foundation::core::unit::Second, long unsigned int>&\\)."
  "deduced conflicting types for parameter .UnitTag. \\(.foundation::core::unit::Byte. and .foundation::core::unit::Second.\\)")
foundation_neg_compile_test(neg_core_scalar_quantity_rate_compare
  "no match for .operator==. \\(operand types are .const foundation::core::Quantity<foundation::core::unit::BytePerSecond, long unsigned int>. and .const foundation::core::Quantity<foundation::core::unit::FlopPerSecond, long unsigned int>.\\)"
  "constexpr bool foundation::core::operator==\\(Quantity<unit::FlopPerSecond, long unsigned int>, Quantity<unit::FlopPerSecond, long unsigned int>\\)")
foundation_neg_compile_test(neg_core_scalar_quantity_two_units
  "no matching function for call to .checked_add\\(const foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>&, const foundation::core::Quantity<foundation::core::unit::Element, long unsigned int>&\\)."
  "deduced conflicting types for parameter .UnitTag. \\(.foundation::core::unit::Byte. and .foundation::core::unit::Element.\\)")
foundation_neg_compile_test(neg_core_scalar_quantity_two_dimensions
  "no matching function for call to .convert<foundation::core::unit::Byte>\\(const foundation::core::Quantity<foundation::core::unit::Second, long int>&\\)."
  "required for the satisfaction of .ConvertibleUnits<FromUnit, ToUnit>. \\[with FromUnit = foundation::core::unit::Second; ToUnit = foundation::core::unit::Byte\\]")

# ── The Region family: View, copy and fill ────────────────────────────
#
# A View borrows a run of objects with a fixed or a dynamic extent.  A
# const is never dropped, and copy and fill write only an element whose
# assignment is a byte copy.  test/fixy/test_core_region.cpp runs the
# operations over a mapping, because a mapping is the owner of a View.
foundation_neg_compile_test(neg_core_view_reference_element
  "template constraint failure for .template<class T, long unsigned int Extent>  requires \\(ViewElement<T>\\) && \\(ViewExtent<T, Extent>\\) class foundation::core::View."
  "the expression .is_object_v<T> \\[with T = int&\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_view_zero_extent
  "template constraint failure for .template<class T, long unsigned int Extent>  requires \\(ViewElement<T>\\) && \\(ViewExtent<T, Extent>\\) class foundation::core::View."
  "required for the satisfaction of .ViewExtent<T, Extent>. \\[with T = int; Extent = 0\\]")
foundation_neg_compile_test(neg_core_view_mutable_from_const
  "conversion from .View<const int>. to non-scalar type .View<int>. requested"
  "In function .void write_through\\(foundation::core::View<const int>\\).")
foundation_neg_compile_test(neg_core_offset_of_different_elements
  "no matching function for call to .offset_of\\(const foundation::core::View<int>&, const foundation::core::View<long int>&\\)."
  "required for the satisfaction of .SameElement<Whole, Part>. \\[with Whole = int; Part = long int\\]")
foundation_neg_compile_test(neg_core_offset_of_pointer
  "no matching function for call to .offset_of\\(int\\*, int\\*\\)."
  "mismatched types .foundation::core::View<T, Extent>. and .int\\*.")
foundation_neg_compile_test(neg_core_offset_of_temporary
  "use of deleted function .void foundation::core::offset_of\\("
  "a temporary is no element of a View, so it has no position in one")
foundation_neg_compile_test(neg_core_copy_extent_mismatch
  "no matching function for call to .copy\\(foundation::core::View<int, 4>&, foundation::core::View<const int, 8>&\\)."
  "In function .void copy_four_from_eight\\(foundation::core::View<int, 4>, foundation::core::View<const int, 8>\\).")
foundation_neg_compile_test(neg_core_copy_into_const
  "no matching function for call to .copy\\(foundation::core::View<const int>&, foundation::core::View<const int>&\\)."
  "required for the satisfaction of .CopyElement<T>. .with T = const int.")
set(_byte_door_refusal
  "the door copies the bytes of the element, and the kind of the element \\(Kind\\) refuses that")
foundation_neg_compile_test(neg_core_copy_not_byte_copyable
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = Counted.*CopyKind::not_byte_copy\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_core_copy_result_discarded
  "ignoring return value of .constexpr foundation::core::Result<foundation::core::Unit, foundation::core::LengthMismatch> foundation::core::target_[a-z0-9]+::copy"
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_fill_const
  "no matching function for call to .fill\\(foundation::core::View<const int>&, int\\)."
  "required for the satisfaction of .FillElement<T>. .with T = const int.")
# Each byte door refuses an element whose bytes are not its whole value, and the
# refusal names the kind of the element: a borrow at each depth of the element
# and the owner word of a Box, a byte with no name in a gap, at the tail and
# beside a bit-field, a class with no copy, and a secret.
foundation_neg_compile_test(neg_byte_door_copy_pointer
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = int\\*.*CopyKind::borrow\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_function_pointer
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = void \\(\\*\\)\\(\\) noexcept.*CopyKind::borrow\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_member_pointer
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = int .anonymous.::Holder::\\*.*CopyKind::borrow\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_record_of_pointer
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = Record<int\\*, int>.*CopyKind::borrow\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_array_of_pointers
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = FixedArray<int\\*, 4>.*CopyKind::borrow\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_from_owner_words
  "deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::copy_from\\(this Owner&, foundation::core::View<const T, N>\\) \\[with foundation::core::CopyKind Kind = foundation::core::CopyKind::borrow.*T = foundation::core::BoxCell<int, Authority>.*\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_gap
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = WithGap.*CopyKind::padded\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_tail_padding
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = WithTail.*CopyKind::padded\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_bit_field_gap
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = WithBitGap.*CopyKind::padded\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_deleted_copy
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = MovesAlone.*CopyKind::deleted_copy\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_secret
  "deleted function .void foundation::core::copy\\(View<T, Extent>, const Source&\\) \\[with T = Key.*CopyKind::secret\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_fill_gap
  "deleted function .void foundation::core::fill\\(View<T, Extent>, .*\\) \\[with T = WithGap.*CopyKind::padded.*\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_within_of_pointers
  "deleted function .void foundation::core::copy_within\\(ViewMut<T, Brand, Extent>&, CopySource, ElementCount, CopyTarget\\) \\[with T = int\\*.*CopyKind::borrow.*\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_written_array_of_gap
  "deleted function .void foundation::core::mint_heap_array_written\\(Marker, HeapCount<T, Align>, Writer\\) \\[with T = WithGap.*CopyKind::padded\\]"
  "${_byte_door_refusal}")
foundation_neg_compile_test(neg_byte_door_copy_prefix_of_gap
  "deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::copy_prefix_at\\(.*\\[with foundation::core::CopyKind Kind = foundation::core::CopyKind::padded.*T = WithGap.*\\]"
  "${_byte_door_refusal}")
unset(_byte_door_refusal)
# The bytes of a run of unsigned chars as std::byte: a run of another
# element has no bytes view, and the const of the run stays.
foundation_test(test_byte_view)
foundation_neg_compile_test(neg_byte_view_of_int
  "no matching function for call to .byte_view\\(foundation::core::View<const int, 4>\\)."
  "required for the satisfaction of .same_as<typename std::remove_const<_Tp>::type, unsigned char>. \\[with T = const int\\]")
# GCC elides the extent of a View that the header itself instantiates, as
# the View of bytes of HexBytes, so the extent part of each type is optional.
foundation_neg_compile_test(neg_byte_view_drops_const
  "conversion from .View<const std::byte(,\\[\\.\\.\\.\\])?>. to non-scalar type .View<std::byte(,\\[\\.\\.\\.\\])?>. requested"
  "In function .void \\{anonymous\\}::write_through\\(foundation::core::View<const unsigned char>\\).")

# An Index<N> proves a number below N: only its check, a constant index
# below N and an index of a smaller count make one.  A FixedArray fills each
# element, reads only at a proven index, and refuses a view of a temporary.
# The reads of a TextView live in Region.h, and the free operations refuse
# a predicate that can throw, a key with no total order and the bytes of a
# padded or a temporary object.
foundation_test(test_core_array)
crucible_property_test(test_core_array)
foundation_test(test_core_window_stack)
# The arm of a foreign door raises, as an operator of PyTorch raises in a
# vessel unit.  So the test keeps exceptions and RTTI, as a vessel unit does.
foundation_test(test_core_window_stack_raise)
target_compile_options(test_core_window_stack_raise PRIVATE -fexceptions -frtti)
foundation_test(test_core_lap_sealed)
foundation_test(test_core_algorithms)
crucible_property_test(test_core_algorithms)
# The doors that ask GCC if it knows a count keep the arm for each other count.
# Only a build at -O2 or -O3 puts the functions of the test in line, so a
# release preset judges the claim and a debug preset runs the same code.
foundation_test(test_core_known_count)
target_link_libraries(test_core_known_count PRIVATE fixy)
# The words of a text: each run of characters with no space and no tab, in
# order, and the tail after the last word that the cursor gave.
foundation_test(test_core_word_cursor)
# The pairs of the fields of two or more classes by name.  Each fixture is one field
# that a conversion by hand would lose, or one pair that moves no plain value.
foundation_test(test_core_field_pairs)
foundation_neg_compile_test(neg_core_field_pairs_new_field_of_a_source
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::is_view has no partner")
foundation_neg_compile_test(neg_core_field_pairs_new_field_of_the_target
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field OpImage::is_view has no partner")
foundation_neg_compile_test(neg_core_field_pairs_name_in_two_sources
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field OpImage::kernel has more than one partner")
foundation_neg_compile_test(neg_core_field_pairs_mark_on_a_paired_field
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field OpImage::is_view has the mark local_part or pad_part or is in left_out, and it has a partner"
  "the field Op::is_view has a partner with the mark local_part or pad_part or in left_out, so its value would be lost")
foundation_neg_compile_test(neg_core_field_pairs_local_part_past_left_out
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Handle::owner has no partner")
foundation_neg_compile_test(neg_core_field_pairs_check_alone_name_with_no_field
  "neg_core_field_pairs_check_alone_name_with_no_field\\.cpp:[0-9]+:[0-9]+: error: non-constant condition for static assertion"
  "the field ReadNames::depth has no partner")
foundation_neg_compile_test(neg_core_field_pairs_check_alone_value_with_a_pad_mark
  "neg_core_field_pairs_check_alone_value_with_a_pad_mark\\.cpp:[0-9]+:[0-9]+: error: non-constant condition for static assertion"
  "the field Source::rounding_mode has the mark pad_part, and left_out of the rule does not name it")
foundation_neg_compile_test(neg_core_public_field_private
  "neg_core_public_field_private\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .write_public_field<"
  "the expression .is_public\\(.*uses_left_.* evaluated to .false")
foundation_neg_compile_test(neg_core_public_field_private_copy
  "neg_core_public_field_private_copy\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .read_public_field<"
  "is_copy_constructible_v<.* evaluated to .false")
foundation_neg_compile_test(neg_core_public_field_anonymous_union
  "neg_core_public_field_anonymous_union\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .read_public_field<"
  "the expression .has_identifier\\(.* evaluated to .false")
foundation_neg_compile_test(neg_core_public_field_borrow
  "neg_core_public_field_borrow\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .read_public_field<"
  "the expression .is_plain_field_<.* evaluated to .false")
foundation_neg_compile_test(neg_core_field_pairs_combine_type_with_no_call
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Reading::host has the type Host, and the rule has no call with no throw that takes two values of this type itself and gives one")
foundation_neg_compile_test(neg_core_field_pairs_equal_private_field
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Handle::owner is not public, so it needs the mark local_part or pad_part")
foundation_neg_compile_test(neg_core_field_pairs_equal_type_with_no_equality
  "error: no matching function for call to .equal\\(const Limits&, const Limits&\\)."
  "requires +Equatable<T> constexpr bool foundation::core::equal\\(")
foundation_neg_compile_test(neg_core_field_pairs_equal_value_with_a_pad_mark
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Setting::rounding_mode has the mark pad_part, and left_out of the rule does not name it")
foundation_neg_compile_test(neg_core_field_pairs_private_field
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::runs_ is not public, so it needs the mark local_part or pad_part")
foundation_neg_compile_test(neg_core_field_pairs_two_types_with_no_rule
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::kernel has the type .*, its partner has the type .*, and the rule has no call with no throw")
foundation_neg_compile_test(neg_core_field_pairs_enum_into_a_byte_rule
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::kernel has the type Kernel, its partner has the type .*, and the rule has no call with no throw")
foundation_neg_compile_test(neg_core_field_pairs_derived_into_a_base_rule
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::shape has the type StridedShape, its partner has the type .*, and the rule has no call with no throw")
foundation_neg_compile_test(neg_core_field_pairs_base_class
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Node::parent has no partner")
foundation_neg_compile_test(neg_core_field_pairs_private_base_class
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the class Op has a base class that is not public, so it takes no pair")
foundation_neg_compile_test(neg_core_field_pairs_const_field_with_no_rule
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field OpImage::kind has a partner that takes no assignment, and no call of the rule puts the value into it")
foundation_neg_compile_test(neg_core_field_pairs_borrow
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::inputs or its partner holds a borrow")
foundation_neg_compile_test(neg_core_field_pairs_owner
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field Op::ticket or its partner is a C array or is not trivially copyable")
foundation_neg_compile_test(neg_core_field_pairs_rule_with_a_state
  "constraints not satisfied"
  "satisfaction of .FieldRule<Rule>.")
foundation_test(test_core_iteration)
crucible_property_test(test_core_iteration)
foundation_test(test_core_verbs)
crucible_property_test(test_core_verbs)
foundation_test(test_core_walk)
crucible_property_test(test_core_walk)

# The tree reduce, the scans and the sorts have one stated order each.  The
# tests compare each fast form with a naive form of the same order, for each
# count of SIMD lanes, each split into grains and each drawn order of the
# grains.
foundation_test(test_core_reduce)
crucible_property_test(test_core_reduce)
foundation_test(test_core_scan)
crucible_property_test(test_core_scan)
# The sort test prints the digest line of the sorted runs of each sort form
# with a Philox input (the label output_digest of `loop evidence levels`).
# The write of a digest line and the heap pad are in the library fixy.
foundation_test(test_core_sort)
target_link_libraries(test_core_sort PRIVATE fixy)
set_property(TEST test_core_sort APPEND PROPERTY LABELS output_digest)

# The golden bits: a digest of the bits of each output of each form, against
# a digest that the test holds.  One digest holds for each target and each
# count of SIMD lanes.  It prints the digest line of each form, which the
# level leg of `loop evidence levels` compares across x86 levels (the label
# output_digest).  The write of a digest line and the heap pad are in the
# library fixy.
foundation_test(test_core_golden_bits)
target_link_libraries(test_core_golden_bits PRIVATE fixy)
set_property(TEST test_core_golden_bits APPEND PROPERTY LABELS output_digest)

# Two units of one program, built for x86-64 and for x86-64-v4, keep their
# own body of each function whose source reads the vector width (the target
# namespace of foundation/Platform.h).  The flags name x86 targets, so the
# test exists only on x86_64.  The unit of the baseline target comes first on
# the link line, so the link keeps its copy of each other shared body.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_test(test_target_units test_target_units.cpp target_unit_baseline.cpp target_unit_wide.cpp)
  set_source_files_properties(target_unit_baseline.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
  set_source_files_properties(target_unit_wide.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64-v4)
endif()

# The tree products of foundation/core/Product.h against the scalar model of
# the tree and the exact oracle of test/exact_sum.h.  On x86_64 the units of
# the levels x86-64-v3 and x86-64-v4 compute the digests of the fixed draws
# with their own bodies.  The build compiles the unit of a level only when the
# level of the build is a different level: the unit of the test takes the
# level of the build, so the unit of that level would compile the same bodies
# again.  The unit of the test comes first on the link line, so the link keeps
# its copy of each shared body.
set(_product_units test_core_product.cpp)
set(_product_has_v3_unit 0)
set(_product_has_v4_unit 0)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foreach(_product_level v3 v4)
    if(NOT "${CRUCIBLE_X86_LEVEL}" STREQUAL "${_product_level}")
      set(_product_has_${_product_level}_unit 1)
      list(APPEND _product_units product_unit_${_product_level}.cpp)
      set_source_files_properties(product_unit_${_product_level}.cpp PROPERTIES COMPILE_OPTIONS
                                                                     -march=x86-64-${_product_level})
    endif()
  endforeach()
endif()
foundation_test(test_core_product ${_product_units})
target_compile_definitions(test_core_product PRIVATE CRUCIBLE_TEST_HAS_V3_UNIT=${_product_has_v3_unit}
                                                     CRUCIBLE_TEST_HAS_V4_UNIT=${_product_has_v4_unit})

# The product in fused chains of foundation/core/Product.h against its model and
# the exact oracle of test/exact_sum.h.  On x86_64 the units of the levels
# x86-64 to x86-64-v4 compute the digests of the fixed draws with their own
# bodies, by the rules of the test above.  The levels v1 and v2 have no fma
# instruction, so their units run the forms of foundation/core/Float.h.  The
# checks of the doubles have a unit of their own (fused_product_checks.h).
set(_fused_units test_core_fused_product.cpp fused_product_unit_double.cpp)
set(_fused_definitions "")
set(_fused_march_v1 x86-64)
set(_fused_march_v2 x86-64-v2)
set(_fused_march_v3 x86-64-v3)
set(_fused_march_v4 x86-64-v4)
foreach(_fused_level v1 v2 v3 v4)
  string(TOUPPER ${_fused_level} _fused_name)
  set(_fused_has_unit 0)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND NOT "${CRUCIBLE_X86_LEVEL}" STREQUAL "${_fused_level}")
    set(_fused_has_unit 1)
    list(APPEND _fused_units fused_product_unit_${_fused_level}.cpp)
    set_source_files_properties(fused_product_unit_${_fused_level}.cpp PROPERTIES COMPILE_OPTIONS
                                                                       -march=${_fused_march_${_fused_level}})
  endif()
  list(APPEND _fused_definitions CRUCIBLE_TEST_HAS_${_fused_name}_UNIT=${_fused_has_unit})
endforeach()
foundation_test(test_core_fused_product ${_fused_units})
target_compile_definitions(test_core_fused_product PRIVATE ${_fused_definitions})
# The text of that order against the digest of a program that shares no code
# with the tree.
foundation_test(test_core_fused_product_witness)

# The element ops of foundation/core/Elementwise.h against an oracle of a
# higher precision, on a dense layout and on a spread layout.  Each op costs
# much machine code, so the tests compile in six units (elementwise_rig.h).
foundation_test(test_core_elementwise test_core_elementwise.cpp elementwise_unit_selects_float.cpp
                elementwise_unit_selects_double.cpp elementwise_unit_rounds_float.cpp
                elementwise_unit_rounds_double.cpp elementwise_unit_squares.cpp)

# fp::fma against the exact oracle of test/exact_sum.h.  The unit of the test
# takes the target of its preset, x86-64-v3 in the build of the preset
# default.  On x86_64 two more units run the two forms in each build: the unit
# of x86-64-v3 runs the instruction, and the unit of x86-64 runs the form in
# doubles, the fp::fma of a build at x86-64 or x86-64-v2.  The
# baseline unit comes first on the link line, so the link keeps its copy of
# each shared body.  On aarch64 the three units run the instruction.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foundation_test(test_core_fma fma_unit_baseline.cpp test_core_fma.cpp fma_unit_wide.cpp)
  set_source_files_properties(fma_unit_baseline.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
  set_source_files_properties(fma_unit_wide.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64-v3)
else()
  foundation_test(test_core_fma test_core_fma.cpp fma_unit_baseline.cpp fma_unit_wide.cpp)
endif()

# The memory forms of foundation/core/MemoryForms.h and the C symbols of
# src/foundation/os/Memory.cpp, against a loop of one byte
# (memory_harness.h).  On x86_64 the build compiles test_os_memory.cpp one
# time for each of x86-64, x86-64-v2, x86-64-v3 and x86-64-v4, so each build
# tests the forms of each level, and the test launcher skips a program whose
# level the host does not have.  Each of these programs also runs the copies of
# two ranges apart, the fills past the caches and the forms of a constant
# count of its level.  One program more runs the harness on the C symbols and
# on the typed entries of foundation/core/MemoryRuns.h, whose bodies have the
# level of the build.  Each phase of a program is one test.
# Each program compiles with -fno-tree-loop-distribute-patterns, so each loop
# of a form stays the loop of its level and turns into no call of memmove.  A
# Debug build compiles it at -O2, because the harness reads each byte in
# loops.  CRUCIBLE_MEMORY_HARNESS gives the scope.
function(crucible_memory_program name)
  foundation_program(${name} test_os_memory.cpp)
  target_link_libraries(${name} PRIVATE fixy)
  target_compile_options(${name} PRIVATE ${ARGN} -fno-tree-loop-distribute-patterns $<$<CONFIG:Debug>:-O2>)
endfunction()
# The tests of the phases after forms, with the name prefix_PHASE.
function(crucible_memory_phases program forms prefix)
  foreach(_phase IN LISTS ARGN)
    crucible_part_test(${prefix}_${_phase} ${program} ${_phase} ${forms} ${CRUCIBLE_MEMORY_HARNESS})
    set_tests_properties(${prefix}_${_phase} PROPERTIES LABELS "foundation")
  endforeach()
endfunction()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  crucible_memory_program(test_os_memory_v1 -march=x86-64)
  crucible_memory_program(test_os_memory_v2 -march=x86-64-v2)
  crucible_memory_program(test_os_memory_v3 -march=x86-64-v3)
  crucible_memory_program(test_os_memory_v4 -march=x86-64-v4)
  set(_memory_levels v1 v2 v3 v4)
else()
  crucible_memory_program(test_os_memory_level)
  set(_memory_levels level)
endif()
foreach(_level IN LISTS _memory_levels)
  crucible_memory_phases(test_os_memory_${_level} level test_os_memory_${_level}
                         copy move fill compare places searches fence doors)
  crucible_memory_phases(test_os_memory_${_level} apart test_os_memory_${_level}_apart copy fill fence doors)
endforeach()
crucible_memory_program(test_os_memory_symbols)
crucible_memory_phases(test_os_memory_symbols symbols test_os_memory_symbols
                       copy move fill compare places fence doors)
crucible_memory_phases(test_os_memory_symbols entries test_os_memory_entries copy move fill compare places searches fence)

# The refusals of the typed entries (foundation/core/MemoryRuns.h): an element
# that an entry does not take, a relation that its stores do not hold for, and
# the defects that a constant evaluation of an entry sees.
foundation_neg_compile_test(neg_memory_run_overlap_past_caches
  "no matching function for call to .copy_run<foundation::os::RunRelation::may_overlap, foundation::os::StoreClass::past_caches>"
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_memory_run_of_padded
  "no matching function for call to .copy_run<foundation::os::RunRelation::apart>\\(WithGap\\*, const WithGap\\*, int\\)."
  "with Kind = foundation::core::CopyKind::padded\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_run_of_secret
  "no matching function for call to .copy_fixed<sizeof \\(Key\\), foundation::os::RunRelation::apart>\\(Key\\*, const Key\\*\\)."
  "with Kind = foundation::core::CopyKind::secret\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_fixed_part_of_element
  "no matching function for call to .copy_fixed<12, foundation::os::RunRelation::apart>"
  "the expression .Bytes % +sizeof \\(T\\) == 0 \\[with Bytes = 12. T = long unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_fill_of_wide_element
  "no matching function for call to .fill_run\\(uint16_t\\*, uint16_t, int\\)."
  "the expression .sizeof \\(T\\) == 1 \\[with T = short unsigned int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_compare_of_address
  "no matching function for call to .compare_run\\(const Addresses\\*, const Addresses\\*, int\\)."
  "with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_word_of_three_bytes
  "no matching function for call to .load_word<3>\\(const std::byte\\*\\)."
  "required for the satisfaction of .WordWidth<Width>. \\[with Width = 3\\]")
foundation_neg_compile_test(neg_memory_run_past_target_object
  "call to .foundation::os::detail::run_past_target_. declared with attribute error: a memory run writes past the end of the object of its target"
  "copy_two_words")
foundation_neg_compile_test(neg_memory_run_past_source_object
  "call to .foundation::os::detail::run_past_source_. declared with attribute error: a memory run reads past the end of the object of its source"
  "copy_two_words")
foundation_neg_compile_test(neg_memory_constant_copy_past_target
  "non-constant condition for static assertion"
  "build_fixed_array::held\\[1\\].*is not a constant expression")
foundation_neg_compile_test(neg_memory_constant_copy_of_no_value
  "non-constant condition for static assertion"
  "accessing uninitialized member .Unwritten::word.")
foundation_neg_compile_test(neg_memory_constant_overlap_of_apart
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::os::detail::two_runs_apart_overlap_\\(\\).")
foundation_neg_compile_test(neg_memory_short_run_overlap
  "no matching function for call to .copy_short<4, foundation::os::RunRelation::may_overlap>\\(uint64_t\\*, const uint64_t\\*, std::size_t&\\)."
  "the expression .Relation == foundation::os::RunRelation::apart \\[with Relation = foundation::os::RunRelation::may_overlap\\]. evaluated to .false.")
foundation_neg_compile_test(neg_memory_short_run_of_long_type
  "no matching function for call to .copy_short<17, foundation::os::RunRelation::apart>\\(uint64_t\\*, const uint64_t\\*, std::size_t&\\)."
  "Most <= .*kShortRunBytes.*Most = 17.* evaluated to .false.")
foundation_neg_compile_test(neg_memory_short_run_past_most
  "call to .foundation::os::detail::run_past_most_. declared with attribute error: a short run has more elements than its type gives"
  "copy_five_of_four")
foundation_neg_compile_test(neg_memory_batch_moved_out
  "use of deleted function .foundation::os::StreamBatch::StreamBatch\\(const foundation::os::StreamBatch&\\)."
  "the end of the batch fences its stores in the scope of the batch")

# The power of the harness and of the check of the store fence.  Each test
# plants one defect at a time in a copy of MemoryForms.h, and one of the two
# must refuse each copy (test/foundation/check_memory_mutants.py).  One test
# has the defects of the functions that only read, one has those of the forms of
# a constant count and of a short run, and one has those of the other functions
# that write.  Some rows need AddressSanitizer, and the others
# compile their programs with no sanitizer, so one build runs the tests.  Each
# test uses at most eight processes at a time.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foreach(_group IN ITEMS reads writes doors)
    crucible_script_test(NAME memory_form_mutants_${_group}
      COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_memory_mutants.py
              ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR} ${_group})
    set_tests_properties(memory_form_mutants_${_group} PROPERTIES PROCESSORS 8)
  endforeach()
endif()

# A copy before the start step memory_facts and the same copy after it, which
# stores past the caches, each give the bytes of the source.
foundation_test(test_os_memory_start)

# The checks of the C symbols: a memcpy of an overlap ends the process in a
# build with a sanitizer and gives the bytes of the source in the lean
# build, and AddressSanitizer names the first bad byte of each range.  Each
# violation runs in a child process, whose doors are in the library fixy.
foundation_test(test_os_memory_checks)
target_link_libraries(test_os_memory_checks PRIVATE fixy)

# A copy past a block through the memmove of the base ends with the report of
# AddressSanitizer, whose first frame is in Memory.cpp of the program and not
# in the interceptor of libasan.  So the hidden symbol of the base wins over
# the interceptor, and its check of the whole range names the first byte past
# the block.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  foundation_test(test_os_memory_overrun)
  set_tests_properties(test_os_memory_overrun PROPERTIES PASS_REGULAR_EXPRESSION
                       "AddressSanitizer: heap-buffer-overflow[^\n]*\nREAD of size 1[^\n]*\n *#0 [^\n]*Memory[.]cpp")
endif()

foundation_neg_compile_test(neg_core_view_windows_zero_width
  "no matching function for call to .foundation::core::View<int>::windows<0>\\(\\)."
  "required for the satisfaction of .ViewExtent<T, Width>. \\[with T = int; Width = 0\\]")
foundation_neg_compile_test(neg_core_view_windows_past_extent
  "no matching function for call to .foundation::core::View<int, 4>::windows<5>\\(\\)."
  "constexpr auto foundation::core::View<T, Extent>::windows\\(\\) const \\[with long unsigned int Width = Width; T = int; long unsigned int Extent = 4\\].")
foundation_neg_compile_test(neg_core_fixed_array_reverse_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::reverse\\(this const Owner&&\\) requires .* .with Owner = foundation::core::FixedArray<int, 4>."
  "a loop over a temporary owner points into elements that the full expression ends: name the owner first")
foundation_neg_compile_test(neg_core_fixed_array_chunks_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::chunks\\(this const Owner&&\\) .with long unsigned int Width = 2. Owner = foundation::core::FixedArray<int, 4>."
  "a loop over a temporary owner points into elements that the full expression ends: name the owner first")

foundation_neg_compile_test(neg_core_index_zero_count
  "template constraint failure for .template<long unsigned int Count>  requires  IndexCount<Count> class foundation::core::Index."
  "the expression .Count > 0 \\[with Count = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_index_narrowing
  "could not convert .wide. from .Index<8>. to .Index<4>."
  "In function .foundation::core::Index<4> narrow\\(foundation::core::Index<8>\\).")
foundation_neg_compile_test(neg_core_index_mask_not_power_of_two
  "no matching function for call to .foundation::core::Index<6>::mask\\(std::size_t&\\)."
  "mask.std::size_t. requires .Count & Count - 1. == 0 .with long unsigned int Count = 6")
foundation_neg_compile_test(neg_core_index_door_key_forged
  ".foundation::core::detail::IndexDoor. has not been declared"
  "forged")
foundation_neg_compile_test(neg_core_index_static_past_count
  "could not convert .foundation::core::index<4>\\(\\). from .foundation::core::StaticIndex<4>. to .foundation::core::Index<4>."
  "In function .foundation::core::Index<4> past_the_end\\(\\).")
# The end of an IndexRange is the End of its loop, so a read of it does not
# compile.
foundation_neg_compile_test(neg_core_index_range_end_read
  "no match for .operator\\*. .operand type is .foundation::core::IndexCursor<3>::End. .aka .foundation::core::detail::CursorPlaces<foundation::core::IndexCursor<3>, unsigned int, foundation::core::detail::CursorEndTest::at_count, 3>::End.."
  "neg_core_index_range_end_read\\.cpp:7:")
# A drop of a cyclic index with no live position gives a refusal, so a call
# that does not read the result does not compile.
foundation_neg_compile_test(neg_core_cyclic_index_drop_unread
  "ignoring return value of .constexpr foundation::core::Result<foundation::core::Unit, foundation::core::NoLivePosition> foundation::core::CyclicIndex<Count>::drop\\(\\) \\[with long unsigned int Count = 4\\]., declared with attribute .nodiscard."
  "neg_core_cyclic_index_drop_unread\\.cpp:9:")
# The road of the walk of the keys of a bit set gives an Index with no check,
# so only the cursor of that walk reaches it.
foundation_neg_compile_test(neg_core_index_bit_road_is_private
  "of_bit_of_set_\\(std::size_t\\) \\[with long unsigned int Count = 8; std::size_t = long unsigned int\\]. is private within this context"
  "neg_core_index_bit_road_is_private\\.cpp:10:")

# The intrusive queue of many producers and one consumer: the order on one
# thread, a missing link, a stress run of two producers, and the control of
# a planted drain that loses nodes.
foundation_test(test_core_intrusive_mpsc_queue)
target_link_libraries(test_core_intrusive_mpsc_queue PRIVATE fixy)

# The proof that a count is not zero.  The constant door takes no zero, and
# no number becomes a count with no check.
foundation_test(test_core_non_zero_count)
foundation_neg_compile_test(neg_core_non_zero_count_of_zero
  "no matching function for call to .foundation::core::NonZeroCount::of<0>\\(\\)."
  "neg_core_non_zero_count_of_zero\\.cpp:7:")
foundation_neg_compile_test(neg_core_non_zero_count_from_number
  "is private within this context"
  "neg_core_non_zero_count_from_number\\.cpp:9:")

# The cyclic steps of an Index and the ranges of a Ranged.  A sum whose range
# is past std::int64_t does not compile, a Ranged<0, N> does not convert to an
# Index<N>, and no number becomes a Ranged with no check.
foundation_test(test_core_index_steps)
foundation_neg_compile_test(neg_core_ranged_sum_past_range
  "no match for .operator\\+. \\(operand types are .foundation::core::Ranged<0, 9223372036854775807>. and .foundation::core::Ranged<0, 1>.\\)"
  "neg_core_ranged_sum_past_range\\.cpp:11:")
foundation_neg_compile_test(neg_core_ranged_to_index_past_count
  "conversion from .foundation::core::Ranged<0, 8>. to non-scalar type .const foundation::core::Index<8>. requested"
  "neg_core_ranged_to_index_past_count\\.cpp:7:")
foundation_neg_compile_test(neg_core_ranged_from_number
  ".constexpr foundation::core::Ranged<Lo, Hi>::Ranged\\(Word\\) \\[with long int Lo = 0; long int Hi = 7; Word = unsigned char\\]. is private within this context"
  "neg_core_ranged_from_number\\.cpp:9:")
# A set has no begin(): a cursor that a caller held could outlive the set.
# The frame door with_keys lends the walk to a body.
foundation_neg_compile_test(neg_core_bit_set_walk_outside_frame
  "use of deleted function .void foundation::core::BitSet<N, Key>::begin\\(\\) const"
  "a cursor that a caller holds could outlive its set: walk the keys in the body of with_keys")
# A cursor of the walk does not copy, so no copy leaves the frame.
foundation_neg_compile_test(neg_core_bit_cursor_copied_out_of_frame
  "use of deleted function .foundation::core::BitCursor<Member, Word>::BitCursor\\(const foundation::core::BitCursor<Member, Word>&\\)"
  "a cursor borrows the words of its set: a copy could outlive the set")
# A change of the set in the body of its walk would drop or add later keys.
foundation_neg_compile_test(neg_core_bit_set_keys_clears_the_set
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
foundation_neg_compile_test(neg_core_fixed_array_partial_list
  "no matching function for call to .foundation::core::FixedArray<int, 3>::FixedArray\\(<brace-enclosed initializer list>\\)."
  "ArrayStorage\\(foundation::core::detail::ArrayParameter<T, Positions>\\.\\.\\.\\) requires  N <= foundation::core::detail::max_listed_array_count && \\(is_nothrow_move_constructible_v<T>\\) \\[with T = int; long unsigned int N = 3; long unsigned int \\.\\.\\.Positions = \\{0, 1, 2\\}\\]."
  "candidate expects 3 arguments, 2 provided")
foundation_neg_compile_test(neg_core_fixed_array_list_past_bound
  "no matching function for call to .foundation::core::FixedArray<int, 257>::FixedArray\\(<brace-enclosed initializer list>\\)."
  "FixedArray\\(\\) requires  is_nothrow_default_constructible_v<T> \\[with T = int; long unsigned int N = 257\\]."
  "candidate expects 0 arguments, 257 provided")
foundation_neg_compile_test(neg_core_fixed_array_view_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::view\\(this const Owner&&\\) .with Owner = foundation::core::FixedArray<int, 4>."
  "a view of a temporary owner points into elements that the full expression ends: name the owner first")
foundation_neg_compile_test(neg_core_fixed_array_subscript
  "no match for .operator\\[\\]. \\(operand types are .const foundation::core::FixedArray<int, 4>. and .std::size_t."
  "In function .int unchecked_read\\(const foundation::core::FixedArray<int, 4>&, std::size_t\\).")
foundation_neg_compile_test(neg_core_fixed_array_at_wider_index
  "no matching function for call to .foundation::core::FixedArray<int, 4>::at\\(foundation::core::Index<8>&\\) const."
  "In function .int read_past\\(const foundation::core::FixedArray<int, 4>&, foundation::core::Index<8>\\).")
# The element door with no key calls its body through the arm gate call_arm,
# so a body that reaches a writer of the array, such as a second door of the
# same array, meets its deleted twin.
foundation_neg_compile_test(neg_core_fixed_array_nested_element_door
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# The element door with arguments refuses an argument that is a writer of an
# array of the type of the receiver: the array itself, and a closure that
# captures it (GivesNoWriterOf of foundation/core/DoorGates.h).
foreach(_element_argument array closure)
  foundation_neg_compile_test(neg_core_fixed_array_element_argument_${_element_argument}
    "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\(this Owner&, foundation::core::Index<Extent>, Body&&, Args&& \\.\\.\\.\\)"
    "an argument of a frame door is a writer of an object of the type of the receiver")
endforeach()
# An array with no key opens no frame, also when the second frame comes
# through a closure, a helper or a Ref that no rule reads.
foreach(_second_frame nested_frame_door frame_in_nested_closure frame_in_closure_with_parameter
        frame_through_helper frame_through_ref write_each_of_two_frames)
  foundation_neg_compile_test(neg_core_fixed_array_${_second_frame}
    "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_mut\\(this Owner&, Body&&\\) .with Body = .*. Owner = foundation::core::FixedArray<"
    "an array with no key opens no frame, because another name of the array could open a second frame")
endforeach()
# An array with no key lends no element that a body writes, unless two threads
# can write the element at the same time.
foundation_neg_compile_test(neg_core_fixed_array_element_in_nested_closure
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\(this Owner&, foundation::core::Index<[A-Za-z]+>, Body&&\\) .with Body = .*. Owner = foundation::core::FixedArray<"
  "an array with no key lends no element that a body writes, because another name of the array could lend")
# The proof of the mint of a holder is private (foundation/core/KeyedMint.h).
foundation_neg_compile_test(neg_core_keyed_mint_proof_private
  "static constexpr foundation::core::MintedBrand<Brand> foundation::core::KeyedMintFrameKeyDoor::proof_\\(\\) \\[with Brand = NamedBrand\\]. is private within this context"
  "neg_core_keyed_mint_proof_private\\.cpp:[0-9]+:[0-9]+: error")
# The value doors of a FixedArray: set ends the old value, so it takes no
# linear element, and a const array has no writer.
foundation_neg_compile_test(neg_core_fixed_array_set_linear
  "no matching function for call to .foundation::core::FixedArray<.anonymous.::End, 2>::set\\("
  "DroppablePayload")
foundation_neg_compile_test(neg_core_fixed_array_set_on_const
  "binding reference of type .foundation::core::FixedArray<int, 4>&. to .const foundation::core::FixedArray<int, 4>. discards qualifiers"
  "neg_core_fixed_array_set_on_const\\.cpp:[0-9]+:[0-9]+: error")
# The update door gives its body a copy of the element: the element copies,
# the result of the body holds no borrow of the copy, the body stores none of
# it outside, and the body writes the array through no name.  An element with
# no nothrow assignment puts its copy back with no code of its own.
foundation_neg_compile_test(neg_core_fixed_array_update_move_only
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::update\\(this Owner&, foundation::core::Index<[A-Za-z]+>, Body&&\\) .with Body = .*. Owner = foundation::core::FixedArray<"
  "update gives the body a copy of the element and moves the copy back")
foreach(_update_in_slot ends moves)
  foundation_neg_compile_test(neg_core_fixed_array_update_${_update_in_slot}_in_slot
    "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::update\\(this Owner&, foundation::core::Index<[A-Za-z]+>, Body&&\\) .with Body = .*. Owner = foundation::core::FixedArray<"
    "update of an element with no nothrow assignment ends the element in its slot and starts the copy there")
endforeach()
foundation_neg_compile_test(neg_core_fixed_array_update_gives_reference
  "no matching function for call to .foundation::core::FixedArray<int, 2>::update\\("
  "BorrowsOnlyFromCalls")
foundation_neg_compile_test(neg_core_fixed_array_update_stores_reference
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::update\\(this Owner&, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_fixed_array_nested_update
  "use of deleted function .constexpr void foundation::core::admit_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# build_fixed_array: the gates of each frame body, and a body that could write
# the object that the array initializes.
foundation_neg_compile_test(neg_core_build_fixed_array_gives_view_mut
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_core_build_fixed_array_body_can_throw
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "the body of a frame door takes the ViewMut and throws nothing")
foundation_neg_compile_test(neg_core_build_fixed_array_linear_capture
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_build_fixed_array_view_kept
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_build_fixed_array_names_array
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "a body of build_fixed_array reaches a place that is not const of the type of the array that it builds")
foundation_neg_compile_test(neg_core_build_fixed_array_names_holder
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "a body of build_fixed_array reaches a place that is not const of the type of the array that it builds")
# The gate reads each element of an array that the body holds, and the target
# of a borrow by its members, also when the target is a specialization.
foundation_neg_compile_test(neg_core_build_fixed_array_array_of_holders
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "a body of build_fixed_array reaches a place that is not const of the type of the array that it builds")
foundation_neg_compile_test(neg_core_build_fixed_array_view_of_a_wrapped_holder
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "a body of build_fixed_array reaches a place that is not const of the type of the array that it builds")
# The gate reads no element of an array of a class behind a reference, so it
# refuses the body, and the reason states that case.
foundation_neg_compile_test(neg_core_build_fixed_array_array_behind_a_reference
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)"
  "or reaches an array of a class behind a reference or a pointer, which the gate does not read")
# The walk of the gate on the walk engine of foundation/core/TypeWalk.h gives
# no verdict for a class that it cannot read, and for a root past its bound:
# each stops the build with one message, and the next message names the class
# or the root.  The walk then ends as a hit, so the refused twin of the door
# binds after the stop.  The store check of the door refuses a capture of a
# class that the unit only declares too, with its own message.
foundation_neg_compile_test(neg_core_build_fixed_array_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: later_holder::Later"
  "static assertion failed: the store check of a frame door: a capture of the body reaches a class"
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)")
foundation_neg_compile_test(neg_core_build_fixed_array_past_walk_bound
  "static assertion failed: the walk of a gate takes at most 512 types from one root"
  "static assertion failed: .anonymous.::Rows<23>"
  "use of deleted function .void foundation::core::build_fixed_array\\(Body&&\\)")
# The kept answer of a walk and the class that reads it are templates of
# foundation/core/TypeWalk.h.  The rule specialization-home refuses a
# specialization of each one in another file, so no unit forges an answer.
foundation_neg_compile_test(neg_core_type_walk_kept_answer_forged
  "neg_core_type_walk_kept_answer_forged\\.cpp:15:[0-9]+: error: this file specializes the template .foundation::core::detail::kept_walk_v. outside its home .include/foundation/core/TypeWalk\\.h."
  "C\\+\\+ has no orphan rule, so a specialization in a different file changes what each gate that reads the template admits")
foundation_neg_compile_test(neg_core_type_walk_clear_test_forged
  "neg_core_type_walk_clear_test_forged\\.cpp:14:[0-9]+: error: this file specializes the template .foundation::core::detail::ClearWalkTest. outside its home .include/foundation/core/TypeWalk\\.h."
  "C\\+\\+ has no orphan rule, so a specialization in a different file changes what each gate that reads the template admits")
# The same holds for the kept answer of a fold (foundation/core/TypeFold.h).
foundation_neg_compile_test(neg_core_type_fold_kept_answer_forged
  "neg_core_type_fold_kept_answer_forged\\.cpp:16:[0-9]+: error: this file specializes the template .foundation::core::detail::kept_fact_v. outside its home .include/foundation/core/TypeFold\\.h."
  "C\\+\\+ has no orphan rule, so a specialization in a different file changes what each gate that reads the template admits")
foundation_neg_compile_test(neg_core_build_fixed_array_names_brand
  "no matching function for call to .build_fixed_array<int, 4, .anonymous.::HeldBrand>\\("
  "Refused = .<unnamed>::HeldBrand.")
# A window stack does not copy, because each open window points into it.  Only
# the window doors of a stack make a loan: the witness fixture of WindowLoan
# in test/fixy/neg refuses a loan outside them.
foundation_neg_compile_test(neg_core_window_stack_copied
  "use of deleted function .foundation::core::WindowStack<T, N>::WindowStack\\(const foundation::core::WindowStack<T, N>&\\)"
  "each open window points into its stack")
# The arms of a window door keep no borrow of the window past the door: the
# store twin and the result twin of the door give their reasons.  A window
# of a fixed extent past the stack never fits, so its count is refused.  A
# foreign door checks no result and no capture, and it still refuses a
# temporary stack and an arm that holds a linear value.
foundation_neg_compile_test(neg_core_window_stack_view_kept_past_its_frame
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_window\\(foundation::core::WindowCount, OnOpen&&, OnClosed&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_window_stack_frame_gives_view
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_window\\(foundation::core::WindowCount, OnOpen&&, OnClosed&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_core_window_stack_window_past_capacity
  "no matching function for call to .foundation::core::WindowStack<int, 8>::with_window<9>"
  "required for the satisfaction of .WindowExtent<T, Count, N>. \\[with T = int; Count = 9; N = 8\\]")
foundation_neg_compile_test(neg_core_window_stack_foreign_window_of_temporary
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_foreign_window\\(Arguments&& ...\\) &&"
  "a window door of a temporary stack lends a window that the full expression ends")
foundation_neg_compile_test(neg_core_window_stack_foreign_window_linear_arm
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_foreign_window\\(OnOpen&&, OnClosed&&\\) & .with long unsigned int Count = 4"
  "the body holds a linear value by value, and the door calls it with no consume")
# view() of a FixedArray gives a View of the const elements, so no two Views
# of one array write its elements.
foundation_neg_compile_test(neg_core_fixed_array_two_mutable_views
  "conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_fixed_array_two_mutable_views\\.cpp:10:")
foundation_neg_compile_test(neg_core_text_view_window_member_forged
  "no declaration matches .constexpr auto foundation::core::TextView::window\\(std::size_t, std::size_t\\) const."
  ".class foundation::core::TextView. defined here")
# A cyclic cursor comes only from its door, which takes a run that its type
# or its count proves not empty, and it has no state with no run.  A View of a
# dynamic extent gives an Option of a cursor, and no cursor.
foundation_neg_compile_test(neg_core_cyclic_cursor_of_dynamic_run
  "conversion from .foundation::core::Option<foundation::core::CyclicCursor<const long unsigned int> >. to non-scalar type .foundation::core::CyclicCursor<const long unsigned int>. requested"
  "neg_core_cyclic_cursor_of_dynamic_run\\.cpp:14:")
foundation_neg_compile_test(neg_core_cyclic_cursor_from_an_end
  "constexpr foundation::core::CyclicCursor<Element>::CyclicCursor\\(Element\\*, std::size_t\\) \\[with Element = long unsigned int.*\\]. is private within this context"
  "neg_core_cyclic_cursor_from_an_end\\.cpp")
foundation_neg_compile_test(neg_core_cyclic_cursor_default
  "no matching function for call to .foundation::core::CyclicCursor<long unsigned int>::CyclicCursor\\(\\)."
  "neg_core_cyclic_cursor_default\\.cpp")
foundation_neg_compile_test(neg_core_text_view_cursor_member_forged
  "redefinition of .constexpr foundation::core::ViewCursor<const char> foundation::core::TextView::begin\\(\\) const."
  "foundation::core::TextView::begin\\(\\) const. previously defined here")
# The doors of the key of a cursor are private to the owners of a run: View
# and ViewMut for the door of Region.h, TextView for the door of Text.h.
foundation_neg_compile_test(neg_core_view_cursor_door_private
  "static constexpr foundation::core::detail::ViewCursorKey foundation::core::detail::ViewCursorDoor::key\\(\\). is private within this context"
  "Region\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_view_cursor_door_lookalike
  "static constexpr foundation::core::detail::ViewCursorKey foundation::core::detail::ViewCursorDoor::key\\(\\). is private within this context"
  "Region\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_view_cursor_door_from_text
  "incomplete type .foundation::core::detail::ViewCursorDoor. used in nested name specifier"
  "neg_core_view_cursor_door_from_text\\.cpp:9:[0-9]+: error")
foundation_neg_compile_test(neg_core_text_cursor_door_private
  "static constexpr foundation::core::detail::ViewCursorKey foundation::core::detail::TextCursorDoor::key\\(\\). is private within this context"
  "Text\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_text_cursor_door_lookalike
  "static constexpr foundation::core::detail::ViewCursorKey foundation::core::detail::TextCursorDoor::key\\(\\). is private within this context"
  "Text\\.h:[0-9]+:[0-9]+: note: declared private here")
# Each road to the raw constructors of a TextView and a CText names the proof
# of its characters.  The two free doors are gone, and each door that stays is
# private to its friends.  The static mint of a run reads its last character.
foundation_neg_compile_test(neg_core_text_over_removed
  ".text_over_. is not a member of .foundation::core::detail."
  "neg_core_text_over_removed\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_foreign_text_over_removed
  ".foreign_text_over_. is not a member of .foundation::core::detail."
  "neg_core_foreign_text_over_removed\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_c_text_over_removed
  ".c_text_over_. is not a member of .foundation::core::detail."
  "neg_core_c_text_over_removed\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_text_parts_door_private
  "static constexpr foundation::core::TextView foundation::core::detail::TextPartsDoor::text_\\(const char\\*, std::size_t\\). is private within this context"
  "Text\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_text_parts_door_lookalike
  "static constexpr foundation::core::CText foundation::core::detail::TextPartsDoor::c_text_\\(const char\\*, std::size_t\\). is private within this context"
  "Text\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_grow_text_door_private
  "static constexpr foundation::core::TextView foundation::core::GrowTextDoor::text_\\(const char\\*, std::size_t\\). is private within this context"
  "Grow\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_foreign_text_door_lookalike
  "static constexpr foundation::core::ForeignText foundation::core::ForeignTextDoor::text_\\(const char\\*, std::size_t\\). is private within this context"
  "Region\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_static_text_run_past_object
  "array subscript value .7. is outside the bounds of array type .const char \\[4\\]."
  "expansion of .foundation::core::mint_static_text\\(")
# A StaticText holds no borrow (refers_static{}), but a record that holds one
# beside a TextView of a local run is still a borrow of the run.
foundation_neg_compile_test(neg_core_static_text_beside_a_borrowed_run
  "neg_core_static_text_beside_a_borrowed_run\\.cpp:24:[0-9]+: error: this use reads a borrow of local in kept"
  "after the end of the scope of local")
foundation_neg_compile_test(neg_core_view_enumerate_range_forged
  "redefinition of .class foundation::core::detail::EnumerateStage<Element, Count, Brand, Extent>."
  "previous definition of .class foundation::core::detail::EnumerateStage<Element, Count, Brand, Extent>.")
foundation_neg_compile_test(neg_core_index_enumerate_cursor_forged
  "constexpr foundation::core::Index<Count>::Index\\(Word\\) \\[with long unsigned int Count = 4; Word = unsigned int\\]. is private within this context"
  "In instantiation of .static constexpr foundation::core::Index<Count> foundation::core::detail::EnumerateCursor<Element, Count, Brand>::past_the_end\\(\\)")
foundation_neg_compile_test(neg_core_fixed_text_cursor_member_forged
  "redefinition of .constexpr foundation::core::ViewCursor<const char> foundation::core::FixedText<Capacity>::begin\\(\\) const &."
  "foundation::core::FixedText<Capacity>::begin\\(\\) const &. previously declared here")
foundation_neg_compile_test(neg_core_bytes_of_padded
  "no matching function for call to .bytes\\(const Padded&\\)."
  "the expression .has_unique_object_representations_v<T> \\[with T = Padded\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_bytes_of_temporary
  "use of deleted function .void foundation::core::bytes\\(const T&&\\) \\[with T = long unsigned int\\]."
  "the bytes of a temporary object dangle at the end of the full expression")
foundation_neg_compile_test(neg_core_find_if_throwing_predicate
  "no matching function for call to .find_if\\(foundation::core::View<const int, 4>, has_large\\(const foundation::core::FixedArray<int, 4>&\\)::<lambda\\(int\\)>\\)."
  "the expression .__is_nothrow_invocable\\(Callee, Arguments ...\\) \\[with Callee = has_large::._anon_[0-9]+&; Arguments = \\{const int&\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_lower_bound_float_key
  "no matching function for call to .find_lower_bound_by_key\\(foundation::core::View<const float, 4>, bound_of\\(const foundation::core::FixedArray<float, 4>&\\)::<lambda\\(float\\)>, float\\)."
  "required for the satisfaction of .KeyOf<Key, typename std::remove_const<[A-Za-z_][A-Za-z0-9_]*>::type>. \\[with Key = bound_of::._anon_[0-9]+; T = const float\\]")

# get of a View and of an owner gives an Option of a Ref: Array.h defines
# it, so Region.h alone cannot call it, and get of a temporary owner is
# refused.  A HeapArray comes only from mint_heap_array, which takes the
# allocation capability, an element that copies and an alignment that is a
# power of two.  It does not copy, and a view of a temporary is refused.
foundation_test(test_core_heap_array)
crucible_property_test(test_core_heap_array)
foundation_test(test_core_fixed_heap_array)
# A ChunkQueue agrees with an oracle, gives each chunk back at the drop of its last
# row, and ends the process at a row that it does not hold.
foundation_test(test_core_chunk_queue)
crucible_counted_heap_test(test_core_chunk_queue)
# The owners that go on after a refused block: a masked array, columns in runs, a ChunkQueue
# beside an oracle, a bump arena with an early first block and the commits of an epoch arena.
# Each door to the memory goes to a wrapper of the test, which refuses the requests of a case.
# The names are the symbols of the doors, so a door with another signature fails the link.
foundation_test(test_core_refused_takes)
target_link_libraries(test_core_refused_takes PRIVATE fixy)
foreach(_door
    _ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE
    _ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE)
  target_link_options(test_core_refused_takes PRIVATE "-Wl,--wrap=${_door}")
endforeach()
# A queue does not copy and does not move, its append takes the allocation
# capability, and a const queue has no writer and gives no front.  The rows of a
# chunk are a power of two, and a column copies by its bytes.
foundation_neg_compile_test(neg_core_chunk_queue_copied
  "use of deleted function .foundation::core::ChunkQueue<N, Ts>::ChunkQueue\\(const foundation::core::ChunkQueue<N, Ts>&\\)"
  "a copy would allocate with no allocation capability at its call")
foundation_neg_compile_test(neg_core_chunk_queue_moved
  "use of deleted function .foundation::core::ChunkQueue<N, Ts>::ChunkQueue\\(const foundation::core::ChunkQueue<N, Ts>&\\)"
  "a copy would allocate with no allocation capability at its call")
foundation_neg_compile_test(neg_core_chunk_queue_take_front_of_const
  "passing .const foundation::core::ChunkQueue<8, int>. as .this. argument discards qualifiers"
  "in call to .foundation::core::ChunkQueue<N, Ts> foundation::core::ChunkQueue<N, Ts>::take_front")
foundation_neg_compile_test(neg_core_chunk_queue_assigned
  "use of deleted function .foundation::core::ChunkQueue<N, Ts>& foundation::core::ChunkQueue<N, Ts>::operator=\\(const foundation::core::ChunkQueue<N, Ts>&\\)"
  "a copy would allocate with no allocation capability at its call")
foundation_neg_compile_test(neg_core_chunk_queue_append_without_allocation_marker
  "cannot convert .foundation::effects::cap::IO. \\{aka .foundation::core::IO.\\} to .foundation::core::Alloc."
  "initializing argument 1 of .void foundation::core::ChunkQueue<N, Ts>::append")
foundation_neg_compile_test(neg_core_chunk_queue_append_to_const
  "passing .const foundation::core::ChunkQueue<8, int>. as .this. argument discards qualifiers"
  "in call to .void foundation::core::ChunkQueue<N, Ts>::append")
# A caller reads the result of a try append.  A cut consumes its blocks, and only the
# blocks cut, so no queue takes the blocks of another one.
foundation_neg_compile_test(neg_core_chunk_queue_refusal_dropped
  "ignoring return value of .foundation::core::Result<foundation::core::Unit, foundation::alloc::AllocError> foundation::core::ChunkQueue<N, Ts>::try_append"
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_chunk_queue_cut_with_named_blocks
  "passing .foundation::core::ChunkQueue<8, int>::FrontBlocks. as .this. argument discards qualifiers"
  "in call to .foundation::core::ChunkQueue<N, Ts> foundation::core::ChunkQueue<N, Ts>::FrontBlocks::cut\\(\\) &&")
foundation_neg_compile_test(neg_core_chunk_queue_cut_by_another_queue
  ".class foundation::core::ChunkQueue<8, int>. has no member named .cut."
  "neg_core_chunk_queue_cut_by_another_queue.cpp:15:")
foundation_neg_compile_test(neg_core_chunk_queue_rows_not_power_of_two
  "template constraint failure for .template<long unsigned int N, class ... Ts>  requires  ChunkColumnSet<N, Ts ...> class foundation::core::ChunkQueue."
  "required for the satisfaction of .ChunkRowCount<N>. \\[with N = 12\\]")
foundation_neg_compile_test(neg_core_chunk_queue_of_owners
  "template constraint failure for .template<long unsigned int N, class ... Ts>  requires  ChunkColumnSet<N, Ts ...> class foundation::core::ChunkQueue."
  "the expression .\\(ChunkColumnElement<Ts, N> && \\.\\.\\.\\) \\[with Ts = \\{foundation::core::Box<int, foundation::core::Alloc>\\}; N = 8\\]. evaluated to .false.")

# A Paired holds an owner of storage and an object that borrows from it.  Each
# door that changes the owner ends the borrow first.  The build of the borrow
# reads the storage and a source of plain values, so it can keep a borrow of
# nothing else: a View of the plan is refused as a capture and as a value of the
# source.  The build cannot keep the source, by a reference, by a copy or by a
# Ref of its own parameter.  The children of the test end through expect_dies of
# the Check family, whose cold parts are in fixy.
foundation_test(test_core_paired)
target_link_libraries(test_core_paired PRIVATE fixy)
foundation_neg_compile_test(neg_paired_build_captures_plan_view
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::replace\\("
  "required for the satisfaction of .HoldsNoBorrow<Build>.")
foundation_neg_compile_test(neg_paired_source_gives_plan_view
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::replace\\("
  "required for the satisfaction of .GivesPlainValue<Project, Element>.")
foundation_neg_compile_test(neg_paired_source_by_reference
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::replace\\("
  "required for the satisfaction of .TakesSourceByValue<Build, Part, Source>.")
foundation_neg_compile_test(neg_paired_adopt_captures_plan_view
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::adopt\\("
  "required for the satisfaction of .HoldsNoBorrow<Fill>.")
foundation_neg_compile_test(neg_paired_adopt_source_by_reference
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::adopt\\("
  "required for the satisfaction of .PairFill<Fill, Owner, Dependent, ")
foundation_neg_compile_test(neg_paired_keeps_source_copy
  "use of deleted function .foundation::core::ValueSource<Element, Project>::ValueSource\\(const foundation::core::ValueSource<Element, Project>&\\) \\[with Element = int; Project = SameRow\\]."
  "a source of values stays in the build that it serves")
foundation_neg_compile_test(neg_paired_keeps_source_ref
  "neg_paired_keeps_source_ref\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the parameter source"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_paired_inline_owner
  "template constraint failure for .template<class Owner, class Dependent>  requires \\(PairOwner<Owner>\\) && \\(PairDependent<Dependent>\\) class foundation::core::Paired."
  "required for the satisfaction of .KeepsStorageInMove<Owner>. \\[with Owner = foundation::core::FixedArray<int, 4>\\]")
# The ways of a body to a second name of its pair: a capture of the pair, an erased
# object, an element of the owner or of the dependent that names the object of the
# pair, and a pair in static storage.  A way that compiles lets a body end the
# storage that the dependent names.
foundation_neg_compile_test(neg_paired_owner_out_captures_pair
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::with_owner_out\\("
  "required for the satisfaction of .StoresNoBorrowOutside<Body>.")
foundation_neg_compile_test(neg_paired_owner_out_erased_capture
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::with_owner_out\\("
  "required for the satisfaction of .ReachesNoErasedObject<Root>.")
foundation_neg_compile_test(neg_paired_owner_out_element_names_pair
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<foundation::core::Option<foundation::core::Ref<\\{anonymous\\}::Node, \\{anonymous\\}::NodeBrand> > >, foundation::core::Option<long unsigned int> >::with_owner_out\\("
  "required for the satisfaction of .LeadsToNoPair<Owner, foundation::core::Paired<Owner, Dependent> >.")
foundation_neg_compile_test(neg_paired_storage_mut_captures_pair
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::with_storage_mut\\("
  "required for the satisfaction of .StoresNoBorrowOutside<Body>.")
foundation_neg_compile_test(neg_paired_storage_mut_leaves_frame
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::View<const int> >::with_storage_mut\\("
  "required for the satisfaction of .FrameCallable<Body, T, Brand, Extent>.")
foundation_neg_compile_test(neg_paired_update_dependent_names_pair
  "no matching function for call to .foundation::core::Paired<foundation::core::HeapArray<int>, foundation::core::HeapArray<foundation::core::Option<foundation::core::Ref<\\{anonymous\\}::Node, \\{anonymous\\}::NodeBrand> > > >::update_dependent\\("
  "required for the satisfaction of .LeadsToNoPair<Dependent, foundation::core::Paired<Owner, Dependent> >.")
foundation_neg_compile_test(neg_paired_static_storage
  "an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const, so a body with no capture reaches it: .anonymous namespace.::kept_pair"
  "neg_paired_static_storage\\.cpp:[0-9]+:[0-9]+: error")

# A holder Keyed owns a HeapArray, a MaskedArray or a FixedArray and the one
# key of its frames.  Its doors take no key, and a body of a door reaches no
# part of the holder.
foundation_test(test_core_keyed)
# A value write past the count of a heap array ends the process in a child,
# through expect_dies of the Check family, whose cold parts are in fixy.
target_link_libraries(test_core_keyed PRIVATE fixy)

# A MaskedArray holds a power-of-two count of elements from their default
# constructor, so a pinned element passes.  A key at or past the count reads
# the element of its low bits, a move leaves the source empty, and a bad
# count ends the process.
foundation_test(test_core_masked_array)
crucible_property_test(test_core_masked_array)

# Each owner of heap storage of the base meets the hazards of a move: a
# self-move, a move from a child that the old value owns, a moved-from
# source, and a linear element.  The owner of a mapping is in fixy, so the
# probe links fixy for the map door.
foundation_test(test_core_owner_probe)
target_link_libraries(test_core_owner_probe PRIVATE fixy)

# Each owner of a block of the heap, with each word of a member (the owner of a
# member of foundation/core/Storage.h): it builds from an owner of a function, moves
# along with its holder and ends with it.  UntilReplaced also takes a new block.
foundation_test(test_core_owner_of_a_member)
# A member of the libraries that owns a block and has no word shows nothing about the
# end of the block.  The check counts such members, names each new one, and fails for
# each other count than its own.  It stops at a place that it cannot read.
crucible_script_test(NAME member_words
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_member_words.py ${CMAKE_SOURCE_DIR})
# No code takes the block out of a member with the word WithHolder or
# UntilReplaced: no build of an owner of a function, no call, and no frame door that
# takes an owner and gives it back.
set(_block_stays "the owner of a member with the word WithHolder or UntilReplaced ends with its holder, so its block goes to no other owner: move the whole holder, or give the member the word HandedOn")
foundation_neg_compile_test(neg_core_owner_with_holder_moves_out
  "neg_core_owner_with_holder_moves_out\\.cpp:18:[0-9]+: error: use of deleted function .foundation::core::Box<T, Place>::Box\\(foundation::core::Box<T, End>&&\\) \\[with End = foundation::core::WithHolder; T = int; Place = foundation::core::Alloc\\]."
  "${_block_stays}")
foundation_neg_compile_test(neg_core_owner_until_replaced_moves_into_a_call
  "neg_core_owner_until_replaced_moves_into_a_call\\.cpp:23:[0-9]+: error: use of deleted function .foundation::core::HeapArray<T, Place, Align>::HeapArray\\(.*.with End = foundation::core::UntilReplaced. T = int. Place = foundation::core::Alloc."
  "${_block_stays}")
foundation_neg_compile_test(neg_core_box_with_holder_in_a_write_frame
  "neg_core_box_with_holder_in_a_write_frame\\.cpp:18:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Box<T, Place>&&, Body&&, Args&& ...\\) .with T = int. Place = WithHolder."
  "${_block_stays}")
foundation_neg_compile_test(neg_core_array_until_replaced_in_a_write_frame
  "neg_core_array_until_replaced_in_a_write_frame\\.cpp:19:[0-9]+: error: use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Owner = HeapArray<int, UntilReplaced>."
  "${_block_stays}")
# A member with the word WithHolder takes no new block, a member with the word
# UntilReplaced takes only an owner of a function, and a linear object does not end at a
# replacement.
set(_block_replaced "no other block takes the place of this one: a member with the word UntilReplaced takes an owner of a function, a member with the word WithHolder takes none, and an owner of a linear element takes none")
foundation_neg_compile_test(neg_core_owner_with_holder_replaced
  "neg_core_owner_with_holder_replaced\\.cpp:16:[0-9]+: error: use of deleted function .foundation::core::Box<T, Place>& foundation::core::Box<T, Place>::operator=\\(foundation::core::Box<T, End>&&\\) \\[with End = foundation::core::Alloc; T = int; Place = foundation::core::WithHolder\\]."
  "${_block_replaced}")
foundation_neg_compile_test(neg_core_columns_with_holder_replaced
  "neg_core_columns_with_holder_replaced\\.cpp:24:[0-9]+: error: use of deleted function .foundation::core::HeapColumnsOf<Place, Ts>& foundation::core::HeapColumnsOf<Place, Ts>::operator=\\("
  "${_block_replaced}")
foundation_neg_compile_test(neg_core_owner_until_replaced_takes_a_member
  "neg_core_owner_until_replaced_takes_a_member\\.cpp:18:[0-9]+: error: use of deleted function .foundation::core::HeapTextOf<Place>& foundation::core::HeapTextOf<Place>::operator=\\(foundation::core::HeapTextOf<End>&&\\) \\[with End = foundation::core::UntilReplaced; Place = foundation::core::UntilReplaced\\]."
  "${_block_replaced}")
foundation_neg_compile_test(neg_core_owner_of_a_linear_part_replaced
  "neg_core_owner_of_a_linear_part_replaced\\.cpp:22:[0-9]+: error: use of deleted function .foundation::core::Box<T, Place>& foundation::core::Box<T, Place>::operator=\\(foundation::core::Box<T, End>&&\\) \\[with End = foundation::core::Alloc; T = Ticket; Place = foundation::core::UntilReplaced\\]."
  "${_block_replaced}")
# The doors that end a block before its holder ends do not serve such a member.
foundation_neg_compile_test(neg_core_box_until_replaced_consumed
  "neg_core_box_until_replaced_consumed\\.cpp:18:[0-9]+: error: no matching function for call to .foundation::core::Box<int, foundation::core::UntilReplaced>::consume\\(\\)."
  "required for the satisfaction of .StoragePlace<Place>. \\[with Place = foundation::core::UntilReplaced\\]")
foundation_neg_compile_test(neg_core_segment_list_with_holder_drained
  "neg_core_segment_list_with_holder_drained\\.cpp:20:[0-9]+: error: no matching function for call to .foundation::core::SegmentList<int, foundation::core::WithHolder>::drain\\("
  "required for the satisfaction of .StoragePlace<Place>. \\[with Place = foundation::core::WithHolder\\]")
foundation_neg_compile_test(neg_core_aligned_bytes_with_holder_reset
  "neg_core_aligned_bytes_with_holder_reset\\.cpp:18:[0-9]+: error: no matching function for call to .foundation::AlignedBytes<64, foundation::core::WithHolder>::reset\\(\\)."
  "constraints not satisfied")
foundation_neg_compile_test(neg_swiss_table_buffer_with_holder_reset
  "neg_swiss_table_buffer_with_holder_reset\\.cpp:16:[0-9]+: error: no matching function for call to .foundation::SwissTableBuffer<int\\*, foundation::core::WithHolder>::reset\\(\\)."
  "constraints not satisfied")
# A masked array in an Option has no write frame.  For one that stays, the refusal names
# a way that compiles (test_masked_array_that_comes_late of test_core_owner_of_a_member).
foundation_neg_compile_test(neg_core_option_of_a_masked_array_that_stays_written
  "error: static assertion failed: Option::with_mut: this owner ends with its holder and lends no part of itself, so no code writes it in an Option"
  "hold an Option of a Box of that class: the frame then lends the class, and the owner in it takes each write")
# The replacement ends the old block, so the walk of the borrows ends each borrow of it.
# A body of the rows of such columns reaches no writer of them.
foundation_neg_compile_test(neg_core_box_borrow_past_a_replacement
  "neg_core_box_borrow_past_a_replacement\\.cpp:18:[0-9]+: error: this use reads a borrow of holder.part in old"
  "after an assignment of holder.part")
foundation_neg_compile_test(neg_core_array_view_past_a_replacement
  "neg_core_array_view_past_a_replacement\\.cpp:27:[0-9]+: error: this use reads a borrow of holder.part in old"
  "after an assignment of holder.part")
foundation_neg_compile_test(neg_core_columns_rows_body_replaces_a_member
  "neg_core_columns_rows_body_replaces_a_member\\.cpp:25:[0-9]+: error: use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts ...>, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a scope reaches a writer of a HeapColumns or of a FixedColumns of the types")

# Each owner state that names the facts of its storage takes a block of the
# storage door, shows it, and gives it back.  The test walks the home of the
# states, so it names no owner (test/foundation/owner_states.h).
foundation_test(test_core_storage_owners)

# The core takes a state from each namespace when the state has the marker
# and the operations of the core.  A record with no marker, and a marked
# record with no release, do not compile as the state of an owner.
foundation_neg_compile_test(neg_core_owner_state_no_mark
  "template constraint failure for .template<class State, class Owner>  requires \\(OwnerState<State>\\) && \\(OwnerOfTheBase<Owner>\\) class foundation::core::OwnerCore."
  "required for the satisfaction of .MarksOwnerState<State>. \\[with State = <unnamed>::RecordWithNoMark\\]")
foundation_neg_compile_test(neg_core_owner_state_mark_no_release
  "template constraint failure for .template<class State, class Owner>  requires \\(OwnerState<State>\\) && \\(OwnerOfTheBase<Owner>\\) class foundation::core::OwnerCore."
  "required for the satisfaction of .GivesOwnerOperations<State>. \\[with State = <unnamed>::MarkedRecordWithNoRelease\\]")

# A FixedList holds at most N elements, and an append into a full list
# gives Full, which holds the value of a linear element.  Each element ends one
# time, and the model of a FixedArray and a count agrees with each step.
foundation_test(test_core_list)
crucible_property_test(test_core_list)

# An IndexOrder holds each key of N positions one time, in the order of its
# first insert, and the count of its list is the count of its set bits.
foundation_test(test_core_index_order)

# The verdict of each door of an owner on the code of an element, by the std
# traits and by MoveRunsCode, EndRunsCode and AssignRunsCode: each row is one
# element shape, and it holds at compile time.
foundation_test(test_core_element_code_verdicts)

# The kit of a test oracle: the report door ends the process with the text of
# its kind and its site, and a check whose fact is false ends it in a build with
# the test oracles.  The test runs each end in a child, so it links fixy.
foundation_test(test_core_oracle)
target_link_libraries(test_core_oracle PRIVATE fixy)
# A check of an oracle takes no Site that its call builds: a constant
# evaluation would build and walk that Site at each call.
foundation_neg_compile_test(neg_core_oracle_check_with_temporary_site
  "use of deleted function .const foundation::core::Site& foundation::core::detail::oracle_site_\\(foundation::core::Site&&\\)"
  "a check of an oracle takes no Site that its call builds")
# The fact of a check of an oracle is a bool, so a count does not pass as a
# test of zero.
foundation_neg_compile_test(neg_core_oracle_fact_not_bool
  "use of deleted function .void foundation::core::detail::oracle_fact_\\(const Fact&\\)"
  "the fact of an oracle is an expression of the type bool")
# A build with the test oracles reads the primary template OracleCellOf<T,
# IsChecked>, and each other build reads its partial specialization
# OracleCellOf<T, false>.  The two forms delete the same overload, so the regex
# takes the two spellings.
foundation_neg_compile_test(neg_core_oracle_cell_check_with_temporary_site
  "use of deleted function .void foundation::core::detail::OracleCellOf<T, (IsChecked|false)>::require\\(Holds&&, foundation::core::OracleKind, foundation::core::Site&&\\) const"
  "a check of an oracle takes no Site that its call builds")

# The take of cache lines by the last reader: it changes no byte, and it takes neither a
# view of const elements nor a view of atomic cells.
foundation_test(test_core_own_lines)
target_link_libraries(test_core_own_lines PRIVATE fixy)
foundation_neg_compile_test(neg_core_own_lines_of_a_const_view
  "no matching function for call to .own_lines\\(foundation::core::View<const int, 4>\\)"
  ".foundation::core::View<const int, 4>. is not derived from .foundation::core::ViewMut<T, Brand, Extent>")
foundation_neg_compile_test(neg_core_own_lines_of_atomic_cells
  "no matching function for call to .own_lines\\(.anonymous.::Cells\\)"
  "required for the satisfaction of .OwnableElement<T>. .with T = foundation::core::Atomic<long unsigned int, void>")

# The count of the lends of an owner: the lends nest, and a word of one byte
# ends the process at the lend that it cannot count.  A lend comes from a named
# count, and it does not copy.
foundation_test(test_core_lend_count)
# The plain cells of a ring: a cell gives back its store, a run wraps at the
# end of the cells, and a run longer than the cells ends the process.
foundation_test(test_core_ring_cells)
# The copy of a value part by part, for each shape of a type that its walk knows.
foundation_test(test_core_fresh_copy)
# The chain of work and the lines of a dialog, with each kind of item.
foundation_test(test_core_turn_lines)
# The cells of a ring line by line, with the count in each line and with one count for
# all lines.
foundation_test(test_core_stream_lines)
# The gate between an owner thread and a recall, and the slots behind it, on one thread
# and with the barrier of the process on two.
foundation_test(test_core_recall_gate)
target_link_libraries(test_core_recall_gate PRIVATE fixy)
foundation_neg_compile_test(neg_core_recall_gate_closed_gate_copied
  "use of deleted function .foundation::core::ClosedGate<Gate>::ClosedGate\\(const foundation::core::ClosedGate<Gate>&\\)"
  "one recall opens its gate one time")
foundation_neg_compile_test(neg_core_recall_gate_body_gives_a_value
  "no matching function for call to .foundation::core::RecallGate<>::own"
  "GateBody<Body>")
foundation_neg_compile_test(neg_core_recall_gate_last_step_of_a_name
  "passing .foundation::core::SettledGate<foundation::core::RecallGate<foundation::core::ProcessorLight> >. as .this. argument discards qualifiers"
  "bool foundation::core::SettledGate<Gate>::recall\\(Body&&\\) &&")
# The last step of a recall stands at the gate that comes back from a barrier, so no order of the
# calls reaches it with no barrier behind the close.  One settled gate has one last step.
foundation_neg_compile_test(neg_core_recall_gate_last_step_with_no_barrier
  "use of deleted function .void foundation::core::ClosedGate<Gate>::recall\\(Body&&\\) &&"
  "no barrier ran behind the close of this gate, so the owner can still be inside")
foundation_neg_compile_test(neg_core_recall_gate_barrier_before_the_close
  "neg_core_recall_gate_barrier_before_the_close\\.cpp:14:[0-9]+: error: use of deleted function .void foundation::core::ClosedGate<Gate>::recall\\(Body&&\\) &&"
  "no barrier ran behind the close of this gate, so the owner can still be inside")
foundation_neg_compile_test(neg_core_recall_gate_settled_gate_used_twice
  "neg_core_recall_gate_settled_gate_used_twice\\.cpp:14:[0-9]+: error: a door that needs a full linear sum runs on a sum that each path shows empty"
  "main: settled \\(foundation::core::SettledGate<foundation::core::RecallGate<")
foundation_neg_compile_test(neg_core_recall_gate_settled_gate_dropped
  "neg_core_recall_gate_settled_gate_dropped\\.cpp:12:[0-9]+: error: a linear sum can end with a payload that no consumer took"
  "main: settled \\(foundation::core::SettledGate<foundation::core::RecallGate<")
foundation_neg_compile_test(neg_core_recall_gate_callable_as_barrier
  "no matching function for call to .foundation::core::RecallGate<>::recall\\("
  "RecallBarrier<Barrier, foundation::core::RecallGate<")
# A list of closed gates runs its barrier behind the last append, and it gives its gates away one time.
foundation_neg_compile_test(neg_core_closed_gates_append_in_the_walk
  "no matching function for call to .foundation::core::ClosedGates<int, 2>::try_settle_each\\("
  "required for the satisfaction of .HoldsNoLinearValue<Callee>")
foundation_neg_compile_test(neg_core_closed_gates_walked_twice
  "neg_core_closed_gates_walked_twice\\.cpp:[0-9]+:[0-9]+: error: a door that needs a full linear sum runs on a sum that each path shows empty"
  "main: gates \\(foundation::core::ClosedGates<int, 2")
foundation_neg_compile_test(neg_core_closed_gates_callable_as_barrier
  "no matching function for call to .foundation::core::ClosedGates<int, 2>::settle_each\\("
  "is not derived from .const foundation::TestGateBarrier<Run>|mismatched types .const foundation::TestGateBarrier<Run>.")
# The parts of an owner.  A role reaches only the members of its lists, and the plan refuses each list that
# lets two threads use one member with no synchronization.
foundation_neg_compile_test(neg_core_owner_parts_member_of_another_role
  "use of deleted function .void foundation::core::OwnerParts<Owner, Role>::get\\(\\) const .with std::meta::info Member = ..Owner::second"
  "this role names the member in none of its lists")
foundation_neg_compile_test(neg_core_owner_parts_write_through_a_read_list
  "neg_core_owner_parts_write_through_a_read_list\\.cpp:19:[0-9]+: error: assignment of read-only location"
  "::get<..Owner::budget>\\(\\)")
foundation_neg_compile_test(neg_core_owner_parts_member_with_no_home
  "static assertion failed: owner parts: a member of the owner stands in no list of the plan"
  "static assertion failed: Owner::forgotten")
foundation_neg_compile_test(neg_core_owner_parts_two_writers
  "static assertion failed: owner parts: a member stands in the write lists of two roles"
  "static assertion failed: Owner::count")
foundation_neg_compile_test(neg_core_owner_parts_shared_beside_one_writer
  "static assertion failed: owner parts: a member stands in the write lists of two roles"
  "static assertion failed: Owner::count")
foundation_neg_compile_test(neg_core_owner_parts_shared_cell_of_one_writer
  "static assertion failed: owner parts: WritesShared names a member whose type does not take the write of each"
  "static assertion failed: Owner::refusals")
foundation_neg_compile_test(neg_core_owner_parts_shared_class_of_two_cells
  "static assertion failed: owner parts: WritesShared names a member whose type does not take the write of each"
  "static assertion failed: Owner::span")
foundation_neg_compile_test(neg_core_owner_parts_plain_beside_a_writer
  "static assertion failed: owner parts: one thread writes a member while another one uses it"
  "static assertion failed: Owner::shared")
foundation_neg_compile_test(neg_core_owner_parts_two_readers_of_a_writer
  "static assertion failed: owner parts: two threads read a member, and its type is not Shareable"
  "static assertion failed: Owner::number")
foundation_neg_compile_test(neg_core_owner_parts_member_at_rest_and_in_a_role
  "static assertion failed: owner parts: a member stands two times in the lists of one role, or it is at rest"
  "static assertion failed: Owner::thread")
foundation_neg_compile_test(neg_core_owner_parts_member_of_a_stranger
  "static assertion failed: owner parts: a list of the plan names an entity that is no data member of the owner"
  "static assertion failed: Stranger::state")
foundation_neg_compile_test(neg_core_owner_parts_base_with_data
  "static assertion failed: owner parts: a base of the owner holds data, and the plan reads only the members of"
  "static assertion failed: Counts")
foundation_neg_compile_test(neg_mint_owner_parts_role_of_no_plan
  "no matching function for call to .mint_owner_parts<Forged>\\(Owner&\\)."
  "required for the satisfaction of .RoleOfOwner<Owner, Role>")
foundation_neg_compile_test(neg_mint_owner_parts_role_of_a_second_plan
  "no matching function for call to .mint_owner_parts<Second>\\(Owner&\\)."
  "required for the satisfaction of .RoleOfOwner<Owner, Role>")
foundation_neg_compile_test(neg_mint_owner_parts_of_a_temporary
  "cannot bind non-const lvalue reference of type .Owner&. to an rvalue of type .Owner."
  "initializing argument 1 of .constexpr foundation::core::OwnerParts<Owner, Role> foundation::core::mint_owner_parts\\(Owner&\\)")
foundation_neg_compile_test(neg_core_recall_slots_of_a_raw_pointer
  "template constraint failure for .template<class T, long unsigned int Count, class Light, foundation::core::SlotSpread Spread>"
  "OtherValueHasOwnBits<T>. .with T = foundation::core::Option<int\\*>")
foundation_neg_compile_test(neg_core_lend_count_lend_of_temporary
  "use of deleted function .foundation::core::LendCount<Word, Step>::Lend foundation::core::LendCount<Word, Step>::lend\\(\\) &&"
  "a lend of a temporary LendCount counts in an object that the full expression ends")
foundation_neg_compile_test(neg_core_lend_count_lend_copied
  "use of deleted function .foundation::core::LendCount<Word, Step>::Lend::Lend\\(const foundation::core::LendCount<Word, Step>::Lend&\\)"
  "a lend lives in one frame door, so no copy of it counts a second one")

# A GrowText grows through many doublings up to the maximum of its mint, and
# refuses an append past it.  The foreign doors give a View and a TextView of a
# run that a caller holds.  The test counts the calls of the allocation door.
foundation_test(test_core_grow)
crucible_property_test(test_core_grow)
crucible_counted_heap_test(test_core_grow)

# An append takes the allocation capability, and a text does not copy.
foundation_neg_compile_test(neg_core_grow_text_append_without_allocation_marker
  "no matching function for call to .foundation::core::GrowTextOf<foundation::core::Alloc>::append\\(foundation::effects::cap::IO, const char \\[9\\]\\)."
  "required for the satisfaction of .AllocationCapability<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_grow_text_copied
  "use of deleted function .foundation::core::GrowTextOf<Place>::GrowTextOf\\(const foundation::core::GrowTextOf<Place>&\\)"
  "a copy of a GrowText allocates, and no allocation capability shows at a copy")
# A growth ends each borrow of the text.  The arm gate call_arm refuses a body
# of the frame door that reaches a writer of the text, and the text gives no
# view.
foundation_neg_compile_test(neg_core_grow_text_append_in_frame
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
foundation_neg_compile_test(neg_core_grow_text_view_across_append
  "has no member named .view."
  "foundation::core::GrowText")

# A SegmentList agrees with an oracle around each edge of its segments, keeps
# each element at its address across appends and a move of the list, builds a
# pinned element in place, drains a linear element to its consumer, and lets
# two threads read it through the typed thread door.
foundation_test(test_core_segment_list)
crucible_property_test(test_core_segment_list)

# An append takes the allocation capability, a list does not copy, and append
# refuses an element whose address is its identity.
foundation_neg_compile_test(neg_core_segment_list_append_without_allocation_marker
  "no matching function for call to .foundation::core::SegmentList<int>::append\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_segment_list_append_with_without_allocation_marker
  "no matching function for call to .foundation::core::SegmentList<int>::append_with\\(foundation::effects::cap::IO,"
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_segment_list_copied
  "use of deleted function .foundation::core::SegmentList<T, Place>::SegmentList\\(const foundation::core::SegmentList<T, Place>&\\)"
  "a copy of a SegmentList allocates, and no allocation capability shows at a copy")
foundation_neg_compile_test(neg_core_segment_list_append_of_pinned_element
  "use of deleted function .void foundation::core::SegmentList<T, Place>::append\\(Marker, const T&\\) &"
  "append moves the value into its slot, and this element does not move: build it in place with append_with")
# append_with takes a make that gives the element type, holds no linear value
# and does not change the list.  The arm gate call_arm refuses a make that
# reaches a writer of the list.
foundation_neg_compile_test(neg_core_segment_list_make_of_other_type
  "no matching function for call to .foundation::core::SegmentList<long int>::append_with\\(foundation::core::Alloc,"
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = int; _Up = long int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_segment_list_make_with_linear_capture
  "use of deleted function .void foundation::core::SegmentList<T, Place>::append_with\\(Marker, Make&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_segment_list_append_in_make
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# A read of a temporary list gives nothing, a function gives back no borrow of
# a local list, and a function of a walk keeps no View of a segment.
foundation_neg_compile_test(neg_core_segment_list_get_of_temporary
  "use of deleted function .void foundation::core::SegmentList<T, Place>::get\\(std::size_t\\) &&"
  "an element of a temporary SegmentList dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_segment_list_segments_of_temporary
  "use of deleted function .void foundation::core::SegmentList<T, Place>::segments\\(\\) &&"
  "a walk of a temporary SegmentList dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_segment_list_returned_ref_of_local
  "neg_core_segment_list_returned_ref_of_local\\.cpp:14:[0-9]+: error: this function gives back a borrow of the local list"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_segment_list_returned_run_of_local
  "neg_core_segment_list_returned_run_of_local\\.cpp:14:[0-9]+: error: this function gives back a borrow of the local list"
  "and that object ends with the frame of the function")
# A class with a SegmentList of Views as a member keeps the View that a call
# gives it, as the list does.
foundation_neg_compile_test(neg_core_segment_list_member_keeps_a_view_of_local
  "neg_core_segment_list_member_keeps_a_view_of_local\\.cpp:25:[0-9]+: error: this function stores a borrow of the local list into the parameter registry"
  "and the borrowed object can end before the object that keeps the borrow")
foundation_neg_compile_test(neg_core_segment_list_run_kept_past_the_walk
  "use of deleted function .void foundation::core::Walk<Stage>::any_of\\(Holds\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# A drain takes a list that the caller moves, and its body takes each element
# by value.
foundation_neg_compile_test(neg_core_segment_list_drain_of_named
  "use of deleted function .void foundation::core::SegmentList<T, Place>::drain\\(Body&&\\) &"
  "drain gives each element away and ends the list: drain std::move\\(list\\)")
foundation_neg_compile_test(neg_core_segment_list_drain_by_reference
  "use of deleted function .void foundation::core::SegmentList<T, Place>::drain\\(Body&&\\) &&"
  "the body of drain takes each element by value, so it names no object that drain ends")
# A drain and an assignment end each borrow of an element.  An append ends none,
# because each list states keeps_its_blocks{}, as the test reads.  The rule
# trusts that mark only on a class of the base.
foundation_neg_compile_test(neg_core_segment_list_ref_after_drain
  "neg_core_segment_list_ref_after_drain\\.cpp:17:[0-9]+: error: this use reads a borrow of list in element after a call of foundation::core::SegmentList::drain with list"
  "neg_core_segment_list_ref_after_drain\\.cpp:16:")
foundation_neg_compile_test(neg_core_segment_list_run_after_assignment
  "neg_core_segment_list_run_after_assignment\\.cpp:14:[0-9]+: error: this use reads a borrow of list in run after an assignment of list"
  "neg_core_segment_list_run_after_assignment\\.cpp:13:")
foundation_neg_compile_test(neg_core_keeps_its_blocks_outside_the_base
  "neg_core_keeps_its_blocks_outside_the_base\\.cpp:27:[0-9]+: error: this use reads a borrow of renewed in view after a call of .*Renewed::renew with renewed"
  "neg_core_keeps_its_blocks_outside_the_base\\.cpp:26:")
# The kind two-names trusts the annotation two_names_door only in a base file.
foundation_neg_compile_test(neg_core_two_names_door_outside_the_base
  "neg_core_two_names_door_outside_the_base\\.cpp:27:[0-9]+: error: this call gives one object to two parameters: argument 0 and a capture of argument 1 of .*write_beside name token"
  "the object is linear or a unique borrow")
# A Sealed gives its object only as a const object, so no code appends to a
# sealed list.  It does not move, a temporary gives no object, and an object
# that a read writes and a linear object do not seal.  test/fixy has the test.
foundation_neg_compile_test(neg_core_sealed_list_append
  "no matching function for call to .foundation::core::SegmentList<int>::append\\(foundation::core::Alloc, int\\) const."
  "passing .const foundation::core::SegmentList<int>. as .this. argument discards qualifiers")
foundation_neg_compile_test(neg_core_sealed_moved
  "use of deleted function .foundation::core::Sealed<T>::Sealed\\(const foundation::core::Sealed<T>&\\)"
  "a move would write the object that a reader on another thread reads")
foundation_neg_compile_test(neg_core_sealed_read_of_temporary
  "use of deleted function .void foundation::core::Sealed<T>::operator\\*\\(\\) &&"
  "the object of a temporary Sealed dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_sealed_of_lent_list
  "template constraint failure for .template<class T>  requires  SealableObject<T> class foundation::core::Sealed."
  "required for the satisfaction of .Shareable<T>. \\[with T = foundation::core::SmallList<int, 2, foundation::core::Alloc>\\]")
foundation_neg_compile_test(neg_core_sealed_of_linear_list
  "template constraint failure for .template<class T>  requires  SealableObject<T> class foundation::core::Sealed."
  "required for the satisfaction of .DroppablePayload<T>. \\[with T = foundation::core::SegmentList<")

# The Ref of a lap of a LapSealed lives only in the body of its door: the
# result of the body holds no borrow, the body stores the Ref in no captured
# object, and no code in the body starts a second lap.
foundation_neg_compile_test(neg_core_lap_sealed_ref_leaves_body
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "the result of a frame door leaves the frame")
foundation_neg_compile_test(neg_core_lap_sealed_ref_stored_in_member
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_lap_sealed_next_lap_inside_body
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A body that holds a linear value by value binds to the linear twin, and a
# linear body that reaches the holder or an erased object binds to the twin of
# that reach.  These twins test no call of the body.
foundation_neg_compile_test(neg_core_lap_sealed_linear_body
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_lap_sealed_linear_body_reaches_the_holder
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_lap_sealed_linear_body_reaches_an_erased_object
  "use of deleted function .void foundation::core::LapSealed<T, N>::with_next_lap"
  "a body of a door of a keyed holder reaches an erased object")

# A LiveList agrees with an oracle around each edge of its segments for each of
# its appends, and one writer appends while three readers compare each prefix
# with the oracle.
foundation_test(test_core_live_list)
crucible_property_test(test_core_live_list)

# An append takes the proof of the one writer, and a proof of another owner names
# another writer.  The list does not move.  test/fixy has the fixtures of the
# thread doors.
foundation_neg_compile_test(neg_core_live_list_append_without_proof
  "no matching function for call to .foundation::core::LiveList<int, foundation::SoleWriterProof<LogWriter, AppendRole> >::append\\(foundation::core::Alloc, int\\)."
  "neg_core_live_list_append_without_proof\\.cpp:14:")
foundation_neg_compile_test(neg_core_live_list_second_writer
  "no matching function for call to .foundation::core::LiveList<int, foundation::SoleWriterProof<FirstWriter, AppendRole> >::append\\(foundation::SoleWriterProof<SecondWriter, AppendRole>,"
  "neg_core_live_list_second_writer\\.cpp:25:")
foundation_neg_compile_test(neg_core_live_list_moved
  "use of deleted function .foundation::core::LiveList<T, Writer, Place>::LiveList\\(const foundation::core::LiveList<T, Writer, Place>&\\)"
  "a LiveList does not copy and does not move: a reader on another thread reads its directory")
# A make holds no linear value and does not change the list.  The arm gate
# call_arm refuses a make that reaches a writer of the list.
foundation_neg_compile_test(neg_core_live_list_append_in_make
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
foundation_neg_compile_test(neg_core_live_list_make_with_linear_capture
  "use of deleted function .void foundation::core::LiveList<T, Writer, Place>::append_with\\(const Writer&, Marker, Make&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
# A temporary list gives no prefix, and a function gives back no borrow of a
# local list, also through a prefix.
foundation_neg_compile_test(neg_core_live_list_prefix_of_temporary
  "use of deleted function .void foundation::core::LiveList<T, Writer, Place>::prefix\\(\\) &&"
  "a prefix of a temporary LiveList dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_live_list_returned_prefix_of_local
  "neg_core_live_list_returned_prefix_of_local\\.cpp:16:[0-9]+: error: this function gives back a borrow of the local list"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_live_list_returned_ref_of_local
  "neg_core_live_list_returned_ref_of_local\\.cpp:17:[0-9]+: error: this function gives back a borrow of the local list"
  "and that object ends with the frame of the function")
# An element holds no borrow, and the end of a list drops it.
foundation_neg_compile_test(neg_core_live_list_of_borrowing_element
  "template constraint failure for .template<class T, class Writer, class Place>  requires .LiveListElement<T>. && .LiveListWriter<Writer>. && .StoragePlace<Place>. class foundation::core::LiveList."
  "required for the satisfaction of .SendableOwned<T>. \\[with T = foundation::core::View<const int")
foundation_neg_compile_test(neg_core_live_list_of_linear_element
  "template constraint failure for .template<class T, class Writer, class Place>  requires .LiveListElement<T>. && .LiveListWriter<Writer>. && .StoragePlace<Place>. class foundation::core::LiveList."
  "required for the satisfaction of .DroppablePayload<T>. \\[with T = .*End\\]")

# A BitSet and a HeapBitSet set, reset and test each index, walk the indexes
# in their order, and agree with a model of plain flags at counts that end
# inside a word, at a word and past a word.  An id past the count of a heap
# set ends the process.
foundation_test(test_core_bit_set)
crucible_property_test(test_core_bit_set)
# An AtomicBitSet sets, takes and tests each key, takes the first key of a
# run, claims the first free key, and gives each key to one of four threads
# that claim or take at the same time.
foundation_test(test_core_atomic_bit_set)
target_link_libraries(test_core_atomic_bit_set PRIVATE fixy)
# A SharedRow gives a reference that names its object for the life of the
# row, and four threads count in the objects of one row at the same time.  A
# HeadedRow starts only the objects of its count.
foundation_test(test_core_shared_row)
target_link_libraries(test_core_shared_row PRIVATE fixy)
# lowest, take_lowest, first_run and longest_run agree with a plain walk of
# the positions, for each set of 16 positions and for sets of three words.
foundation_test(test_core_bit_set_runs)
# The counter of a Cyclic is free-running, its slot is the masked low bits,
# and the wrap at the ceiling of its type keeps the slot exact.
foundation_test(test_core_cyclic)
# zeroize_range writes zero to each byte of a window of a block, and to no
# byte outside it, through a View of unsigned char, a View of std::byte and
# the run of a build.
foundation_test(test_core_zeroize)
# Two counts of two domains do not add, and convert takes no step from one
# domain to another.
foundation_neg_compile_test(neg_core_count_of_two_domains_added
  "no matching function for call to .checked_add\\(foundation::core::CountOf<.anonymous.::SlotDomain, short unsigned int>&, foundation::core::CountOf<.anonymous.::WordDomain, short unsigned int>&\\)."
  "deduced conflicting types for parameter .T.")
foundation_neg_compile_test(neg_core_count_converted_to_another_domain
  "no matching function for call to .convert<foundation::core::unit::Count<.anonymous.::WordDomain> >"
  "required for the satisfaction of .ConvertibleUnits<FromUnit, ToUnit>. \\[with FromUnit = foundation::core::unit::Count<<unnamed>::SlotDomain>; ToUnit = foundation::core::unit::Count<<unnamed>::WordDomain>\\]")
# The distance of two stamps of a clock is their difference or no value, the
# order of stamps is the order of their words, and a step past the top of the
# word ends a child.
foundation_test(test_core_stamp)
target_link_libraries(test_core_stamp PRIVATE fixy)
# A stamp meets no stamp of another clock, and no word becomes a stamp in
# silence.
foundation_neg_compile_test(neg_core_stamp_of_another_clock
  "cannot convert .Stamp<.anonymous.::TickTag,\\[...\\]>. to .Stamp<.anonymous.::NanosecondTag,\\[...\\]>."
  "neg_core_stamp_of_another_clock\\.cpp:19:")
foundation_neg_compile_test(neg_core_stamp_from_a_word_in_silence
  "could not convert .bytes. from .const uint64_t. .aka .const long unsigned int.. to ..anonymous.::Nanoseconds."
  "foundation::core::Stamp<.anonymous.::NanosecondTag, long unsigned int>")
# The mint of a marked address takes each address with clear mark bits, and
# each mark of each address reads back and survives a step.
foundation_test(test_core_marked_address)
# A marked address takes a dense unsigned mark enum, and no raw word.
foundation_neg_compile_test(neg_core_marked_address_mark_with_a_gap
  "no matching function for call to .mint_marked_address<.anonymous.::HeadTag, .anonymous.::Gap>\\(uint64_t\\)."
  "the expression ..is_dense_enum<E>.\\(\\) \\[with E = <unnamed>::Gap\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_marked_address_signed_mark
  "no matching function for call to .mint_marked_address<.anonymous.::HeadTag, .anonymous.::SignedMark>\\(uint64_t\\)."
  "required for the satisfaction of .UnsignedInteger<typename std::underlying_type<Mark>::type>. \\[with Mark = <unnamed>::SignedMark\\]")
foundation_neg_compile_test(neg_core_marked_address_from_a_raw_word
  "no matching function for call to .foundation::core::MarkedAddress<.anonymous.::HeadTag, .anonymous.::Erased>::MarkedAddress\\(<brace-enclosed initializer list>\\)."
  "neg_core_marked_address_from_a_raw_word\\.cpp:23:")
# The mint of a power of two takes each power of a word and no other word,
# and each read of a power agrees with the plain arithmetic at each word.
foundation_test(test_core_power_of_two)
# The mint of a power of two takes a class tag and an unsigned word, and its
# constructor takes only a constant with one bit.
foundation_neg_compile_test(neg_core_power_of_two_mint_signed_word
  "no matching function for call to .mint_power_of_two<.anonymous.::RingTag>\\(int\\)."
  "required for the satisfaction of .UnsignedInteger<Word>. \\[with Word = int\\]")
foundation_neg_compile_test(neg_core_power_of_two_mint_tag_not_a_class
  "no matching function for call to .mint_power_of_two<int>\\(uint32_t\\)."
  "the expression .is_class_v<Tag> \\[with Tag = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_power_of_two_constant_with_two_bits
  "call to non-.constexpr. function .void foundation::core::detail::a_power_of_two_holds_one_bit\\(\\)."
  "foundation::core::PowerOfTwo<.anonymous.::RingTag, unsigned int>::PowerOfTwo\\(48\\)")
foundation_neg_compile_test(neg_core_power_of_two_word_of_the_run_time
  "call to consteval function .*foundation::core::PowerOfTwo<.anonymous.::RingTag, unsigned int>"
  "the value of .word. is not usable in a constant expression")

# Each compile-time gate of foundation/core/Checked.h stops the build at a
# value the destination type cannot hold.  The first regex is the bracketed
# tag of the gate, and the second names the instantiation that fired it.
foundation_neg_compile_test(neg_safe_add_overflow
  "static assertion failed: \\[Checked_Capacity_Overflow\\] safe_add: A \\+ B overflows the destination integer type"
  "In instantiation of .struct foundation::core::detail::safe_add_impl<unsigned int, 4294967295, 1>.")
foundation_neg_compile_test(neg_safe_sub_underflow
  "static assertion failed: \\[Checked_Capacity_Overflow\\] safe_sub: A - B underflows the destination integer type"
  "In instantiation of .struct foundation::core::detail::safe_sub_impl<long unsigned int, 10, 100>.")
foundation_neg_compile_test(neg_safe_capacity_overflow
  "static assertion failed: \\[Checked_Capacity_Overflow\\] safe_mul: A \\* B overflows the destination integer type"
  "required from .constexpr const std::size_t foundation::core::safe_capacity<18446744073709551615, 2>.")
foundation_neg_compile_test(neg_safe_add_all_partial_sum_overflow
  "static assertion failed: \\[Checked_Capacity_Overflow\\] safe_add_all: partial sum overflows the destination integer type"
  "In instantiation of .struct foundation::core::detail::safe_add_all_impl<unsigned int, 2147483648, 2147483648, 100>.")
foundation_neg_compile_test(neg_bytes_fit_exceeded
  "static assertion failed: \\[Byte_Budget_Exceeded\\] ensure_bytes_fit<Budget, Used>\\(\\): the computed byte usage exceeds the declared budget"
  "foundation::core::bytes_fit_v<64, 72>. evaluates to false")

# A BitSet takes an Index of its own count or of a smaller one, and no number.
# A HeapBitSet takes the id of its own domain, does not copy, and its mint
# takes the allocation capability and a count of elements.
foundation_neg_compile_test(neg_core_bit_set_index_of_larger_set
  "cannot convert .Index<128>. to .Index<64>."
  "initializing argument 1 of .constexpr void foundation::core::BitSet<N, Key>::set\\(Key\\) & \\[with long unsigned int N = 64; Key = foundation::core::Index<64>\\]")
foundation_neg_compile_test(neg_core_bit_set_raw_number
  "cannot convert .int. to .foundation::core::Index<64>."
  "initializing argument 1 of .constexpr bool foundation::core::BitSet<N, Key>::test\\(Key\\) const \\[with long unsigned int N = 64; Key = foundation::core::Index<64>\\]")
# A BitSet takes the key type of its domain, whose enumerators lie below its
# count, and its word goes out and comes back only for a set of one word, in
# the word type of that set.
foundation_neg_compile_test(neg_core_bit_set_key_of_other_domain
  "cannot convert .ArgumentPosition. to .ScalarSlot."
  "initializing argument 1 of .constexpr void foundation::core::BitSet<N, Key>::set\\(Key\\) & \\[with long unsigned int N = 5; Key = ScalarSlot\\]")
foundation_neg_compile_test(neg_core_bit_set_enumerator_past_count
  "static assertion failed: each enumerator of the key of a BitSet lies below the count of its positions"
  "neg_core_bit_set_enumerator_past_count.cpp:17:.*required from here")
foundation_neg_compile_test(neg_core_bit_set_from_bits_wide_word
  "no matching function for call to .mint_bit_set_from_bits<5>\\(uint16_t\\)."
  "required for the satisfaction of .CanMintBitSetFromBits<N, Key, Word>. \\[with N = 5; Key = foundation::core::Index<5>; Word = short unsigned int\\]")
foundation_neg_compile_test(neg_core_bit_set_from_bits_past_one_word
  "no matching function for call to .mint_bit_set_from_bits<65>\\(uint64_t\\)."
  "the expression .N <= 64 \\[with N = 65\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_bit_set_id_of_other_domain
  "cannot convert .Id<OpTag,.....>. to .Id<SlotTag,.....>."
  "initializing argument 1 of .constexpr void foundation::core::HeapBitSet<Tag, Place>::set\\(foundation::core::BitId<Tag>\\) &")
foundation_neg_compile_test(neg_core_heap_bit_set_copied
  "use of deleted function .foundation::core::HeapBitSet<Tag, Place>::HeapBitSet\\(const foundation::core::HeapBitSet<Tag, Place>&\\)"
  "a copy of a HeapBitSet allocates, and no allocation capability shows at a copy")
foundation_neg_compile_test(neg_core_heap_bit_set_mint_without_allocation_marker
  "no matching function for call to .mint_heap_bit_set<SlotTag>\\(foundation::effects::cap::IO,"
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_bit_set_mint_raw_count
  "no matching function for call to .mint_heap_bit_set<SlotTag>\\(foundation::core::Alloc, uint32_t\\)."
  "cannot convert .8. \\(type .uint32_t. \\{aka .unsigned int.\\}\\) to type .foundation::core::Quantity<foundation::core::unit::Element, unsigned int>.")

# A PackedWord reads and writes each field, refuses a word with a bit above
# its last field and a value past the width of a field, and agrees with the
# shift and the mask of a hand-written word.
foundation_test(test_core_packed_word)
crucible_property_test(test_core_packed_word)

# A layout of a PackedWord fits its word and names each tag one time, and get
# and with take only a tag of the layout.
foundation_neg_compile_test(neg_core_packed_word_widths_past_word
  "template constraint failure for .template<class Word, class \\.\\.\\. Fields>  requires  PackedLayout<Word, Fields \\.\\.\\.> class foundation::core::PackedWord."
  "the expression .\\(\\(Fields::width \\+ \\.\\.\\. \\+0\\)\\) <= sizeof \\(Word\\) \\* 8 \\[with Fields = \\{foundation::core::BitField<Tags, 5>, foundation::core::BitField<Data, 4>\\}; Word = unsigned char\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_packed_word_tag_twice
  "template constraint failure for .template<class Word, class \\.\\.\\. Fields>  requires  PackedLayout<Word, Fields \\.\\.\\.> class foundation::core::PackedWord."
  "the expression .\\(\\(tag_count_<typename Fields::tag_type, Fields \\.\\.\\.>\\) == 1 && \\.\\.\\.\\) \\[with Fields = \\{foundation::core::BitField<Tags, 4>, foundation::core::BitField<Tags, 4>\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_packed_word_tag_of_no_field
  "no matching function for call to .foundation::core::PackedWord<short unsigned int, foundation::core::BitField<Tags, 10>, foundation::core::BitField<Data, 5> >::get<Other>\\(\\) const."
  "required for the satisfaction of .NamesOneField<Tag, Fields \\.\\.\\.>. \\[with Tag = Other;")
# with_fitting takes only an unsigned value whose type has no more bits than
# the field: a wider type and a signed type do not compile.
foundation_neg_compile_test(neg_core_packed_word_fitting_wider_value
  "no matching function for call to .*with_fitting<Data>\\(uint8_t\\)."
  "the expression .sizeof \\(Value\\) \\* 8 <= \\(width_of_<Tag>\\) \\[with Value = unsigned char;.* Tag = Data\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_packed_word_fitting_signed_value
  "no matching function for call to .*with_fitting<Tags>\\(int8_t\\)."
  "UnsignedInteger<Value>.*\\[with Value = signed char\\]")
# with_low_bits takes only an unsigned value and a tag of the layout.
foundation_neg_compile_test(neg_core_packed_word_low_bits_signed_value
  "no matching function for call to .*with_low_bits<Data>\\(int16_t\\)."
  "UnsignedInteger<Value>.*\\[with Value = short int\\]")
foundation_neg_compile_test(neg_core_packed_word_low_bits_tag_of_no_field
  "no matching function for call to .*with_low_bits<Other>\\(uint8_t\\)."
  "NamesOneField<Tag, Fields \\.\\.\\.>.*\\[with Tag = Other")

# The generation of a slot steps by one at each start and each end of a value,
# retires at the largest even word of 8, 16 and 32 bits, has exactly one state
# for each word, and its check door takes only a live word from outside.
foundation_test(test_core_generation)
# A generation holds a byte seal, so the bit cast of the Scalar family builds
# no live generation from the bytes of a word.
foundation_neg_compile_test(neg_core_generation_live_bit_cast
  "no matching function for call to .bit_cast<foundation::core::LiveGeneration<unsigned int> >\\(uint32_t\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::LiveGeneration<unsigned int>\\]")

# A SlotMap gives each value a key of its map, its slot and its generation,
# gives no value for a key of a second map of its type, for a key of slots
# that ended and for a removed key, admits a word from outside only when the
# word names a value, retires a slot at its last generation, walks its
# values in the order of the slots, and agrees with a model of the slots under
# random inserts, removes and reads.
foundation_test(test_core_slot_map)
crucible_property_test(test_core_slot_map)

# A SlotMap takes the key of its own domain and no number, does not copy, and
# its mint takes the allocation capability, a value that moves with no throw
# and a word of a generation of at most 32 bits.
foundation_neg_compile_test(neg_core_slot_map_key_of_other_domain
  "no matching function for call to .foundation::core::SlotMap<int, HandleTag, foundation::core::<lambda\\(\\)>, unsigned int, foundation::core::Alloc>::get\\(const foundation::core::SlotKey<OtherTag, "
  "cannot convert .key. \\(type .const foundation::core::SlotKey<OtherTag, foundation::core::<lambda\\(\\)> >.\\) to type .foundation::core::SlotKey<HandleTag, ")
# Two maps of one domain from two calls of the mint: each call gives its own
# brand, so the key of one does not compile against the other.  A caller that
# names a brand of its own is refused by the pack of the mint.
foundation_neg_compile_test(neg_core_slot_map_key_of_other_map
  "cannot convert .SlotKey<"
  "remove\\(foundation::core::SlotKey<Tag, Brand>\\)")
# Only a map builds a key.  The constructor of a key of a slot takes the
# identity of a map, an index and a live generation, so a word alone builds
# none.  A key holds a byte seal, so it is not bit valid, and the bit cast of
# the Scalar family builds none from bytes.
foundation_neg_compile_test(neg_core_slot_map_key_forged_from_word
  "no matching function for call to .foundation::core::SlotKey<HandleTag, foundation::core::<lambda\\(\\)> >::SlotKey\\(<brace-enclosed initializer list>\\)."
  "constexpr foundation::core::SlotKey<Tag, Brand>::SlotKey\\(foundation::core::SlotMapIdentity, uint32_t, foundation::core::LiveGeneration<Word>\\)")
foundation_neg_compile_test(neg_core_slot_map_key_bit_cast
  "no matching function for call to .bit_cast<Key>\\(TwoWords\\)."
  "required for the satisfaction of .BitValid<To>. \\[with To = foundation::core::SlotKey<HandleTag, ")
foundation_neg_compile_test(neg_core_slot_map_named_brand
  "no matching function for call to .mint_slot_map<int, HandleTag, uint32_t, HeldBrand>\\(foundation::core::Alloc,"
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{HeldBrand\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_slot_map_raw_key
  "no matching function for call to .foundation::core::SlotMap<int, HandleTag, foundation::core::<lambda\\(\\)>, unsigned int, foundation::core::Alloc>::get\\(uint64_t\\)."
  "cannot convert .1. \\(type .uint64_t. \\{aka .long unsigned int.\\}\\) to type .foundation::core::SlotKey<HandleTag, ")
foundation_neg_compile_test(neg_core_slot_map_copied
  "use of deleted function .foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::SlotMap\\(const foundation::core::SlotMap<T, Tag, Brand, Generation, Place>&\\)"
  "a copy of a SlotMap allocates, and no allocation capability shows at a copy")
foundation_neg_compile_test(neg_core_slot_map_mint_without_allocation_marker
  "no matching function for call to .mint_slot_map<int, HandleTag>\\(foundation::effects::cap::IO,"
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_slot_map_wide_generation
  "no matching function for call to .mint_slot_map<int, HandleTag, uint64_t>\\(foundation::core::Alloc,"
  "required for the satisfaction of .GenerationWord<Generation>. \\[with Generation = long unsigned int\\]")
foundation_neg_compile_test(neg_core_slot_map_throwing_move
  "no matching function for call to .mint_slot_map<ThrowingMove, HandleTag>\\(foundation::core::Alloc,"
  "the expression .is_nothrow_move_constructible_v<T> \\[with T = ThrowingMove\\]. evaluated to .false.")
# The map of a member takes a member tag as its brand.  A class with no mark
# and a family tag name no one member, so the mint refuses them.
foundation_neg_compile_test(neg_core_slot_map_member_unmarked_tag
  "no matching function for call to .mint_member_slot_map<int, HandleTag, Unmarked>\\(foundation::core::Alloc,"
  "required for the satisfaction of .ArenaMemberTag<MemberTag>. \\[with MemberTag = Unmarked\\]")
foundation_neg_compile_test(neg_core_slot_map_member_family_tag
  "no matching function for call to .mint_member_slot_map<int, HandleTag, Family>\\(foundation::core::Alloc,"
  "required for the satisfaction of .ArenaMemberTag<MemberTag>. \\[with MemberTag = Family\\]")
# A walk of a SlotMap is a body door, and its gate refuses a body that reaches
# the map: a remove, an insert, an assignment and a move of the map in the
# body, and a reach through an object that holds the map.  A static that
# reaches a map is refused, because a body with no capture reaches it.  The
# walk of the values also refuses a body that can store a borrow outside its
# call, and a value that reaches its map.
foreach(_slot_walk_fixture neg_core_slot_map_key_walk_removes neg_core_slot_map_key_walk_inserts
                           neg_core_slot_map_key_walk_assigns neg_core_slot_map_key_walk_moves
                           neg_core_slot_map_key_walk_through_holder)
  foundation_neg_compile_test(${_slot_walk_fixture}
    "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::for_each_key\\(Body&&\\) const &"
    "a body of a walk of a SlotMap reaches a SlotMap of the same value type and generation word")
endforeach()
foundation_neg_compile_test(neg_core_slot_map_key_walk_static_map
  "neg_core_slot_map_key_walk_static_map\\.cpp:22:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base"
  "shared_map\\(\\)::map")
foundation_neg_compile_test(neg_core_slot_map_value_walk_inserts
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::for_each_value\\(Body&&\\) &"
  "a body of a walk of a SlotMap reaches a SlotMap of the same value type and generation word")
foundation_neg_compile_test(neg_core_slot_map_value_walk_keeps_a_borrow
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::for_each_value\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_slot_map_value_walk_value_reaches_its_map
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::for_each_value\\(Body&&\\) &"
  "the value of a SlotMap reaches a SlotMap of the same value type and generation word")
# insert_with_key runs its build while the slot of the build has no value, so
# its gate refuses a build that reaches the map.  An insert into a temporary
# map gives a key of a map that the full expression ends.  A build that holds a
# linear value would end it with no consume when no slot is free.
foundation_neg_compile_test(neg_core_slot_map_build_holds_a_linear_value
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::insert_with_key\\(Build&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_slot_map_build_reaches_its_map
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::insert_with_key\\(Build&&\\) &"
  "a build of insert_with_key reaches a SlotMap of the same value type and generation word")
foundation_neg_compile_test(neg_core_slot_map_build_into_temporary_map
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::insert_with_key\\(Build&&\\) &&"
  "an insert into a temporary SlotMap gives a key of a map that the full expression ends")

# A SmallList appends its first Inline elements with no allocation, spills to
# the heap past them, doubles its storage up to its maximum, lends its
# elements only through its frame doors, and agrees with a model of a
# FixedArray and a count.  The test counts each allocation of the door, as
# test_core_hole does.
foundation_test(test_core_small_list)
crucible_property_test(test_core_small_list)
crucible_counted_heap_test(test_core_small_list)

# A SmallList takes the allocation capability at an append, does not copy,
# and gives no borrow out of a frame door: an append or a move can move its
# elements.  Its mint refuses an element that is not bytewise and an inline
# count of zero.
foundation_neg_compile_test(neg_core_small_list_append_without_allocation_marker
  "no matching function for call to .foundation::core::SmallList<int, 4, foundation::core::Alloc>::append\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_small_list_copied
  "use of deleted function .foundation::core::SmallList<T, Inline, Place>::SmallList\\(const foundation::core::SmallList<T, Inline, Place>&\\)"
  "a copy of a SmallList past its inline slots allocates, and no allocation capability shows at a copy")
foundation_neg_compile_test(neg_core_small_list_owner_element
  "no matching function for call to .mint_small_list<foundation::core::Box<int, foundation::core::Alloc>, 2>"
  "is_byte_copy_or_borrow_\\(foundation::core::CopyKind\\)\\(Kind\\) \\[with Kind = foundation::core::CopyKind::not_byte_copy\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_small_list_no_inline_slot
  "no matching function for call to .mint_small_list<int, 0>"
  "required for the satisfaction of .SmallListInline<T, Inline>. \\[with T = int; Inline = 0\\]")
foundation_neg_compile_test(neg_core_small_list_append_in_frame
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
foundation_neg_compile_test(neg_core_small_list_ref_across_append
  "has no member named .get."
  "foundation::core::SmallList<int, 2, foundation::core::Alloc>")
foundation_neg_compile_test(neg_core_small_list_view_across_move
  "has no member named .view."
  "foundation::core::SmallList<int, 4, foundation::core::Alloc>")
foundation_neg_compile_test(neg_core_small_list_frame_gives_view
  "use of deleted function .void foundation::core::SmallList<T, Inline, Place>::with_view\\(Body&&\\) const &"
  "the result of a frame door holds no borrow: the next append can move the elements of the list")
# The frame doors and the element doors refuse a body whose result holds a
# borrow of what they lend: BorrowsOnlyFromCalls of foundation/core/Choice.h
# refuses each reference and each address in the result.
foundation_neg_compile_test(neg_core_bit_set_keys_gives_the_keys_out
  "no matching function for call to .foundation::core::BitSet<8>::with_keys\\("
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<Body, const foundation::core::BitKeys<")
foundation_neg_compile_test(neg_core_heap_bit_set_keys_gives_the_keys_out
  "no matching function for call to .foundation::core::HeapBitSet<\\{anonymous\\}::SlotTag, foundation::core::Alloc>::with_keys\\("
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<Body, const foundation::core::BitKeys<")
foundation_neg_compile_test(neg_core_grow_text_view_gives_the_view_out
  "use of deleted function .void foundation::core::GrowTextOf<Place>::with_view\\(Body&&\\) const &"
  "the result of a frame door holds no borrow: the next append can end the storage of the text")
foundation_neg_compile_test(neg_core_heap_array_element_gives_a_ref_out
  "no matching function for call to .foundation::core::HeapArray<\\{anonymous\\}::Node>::with_element\\(int, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<[A-Za-z]+> >.")
foundation_neg_compile_test(neg_core_heap_array_const_element_gives_a_ref_out
  "no matching function for call to .foundation::core::HeapArray<\\{anonymous\\}::Score>::with_element\\(int, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<[A-Za-z]+> >.")
foundation_neg_compile_test(neg_core_masked_array_element_gives_a_ref_out
  "no matching function for call to .foundation::core::MaskedArray<\\{anonymous\\}::Node>::with_masked\\(int, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<[A-Za-z]+, T&> >.")
# The door ref_masked gives a Ref only of a Synchronized element, and the plugin
# follows the Ref as a borrow of the array.
foundation_neg_compile_test(neg_core_masked_array_ref_of_a_plain_element
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::ref_masked\\(uint64_t\\) &"
  "a MaskedArray gives a Ref of an element only when two threads can write the element")
foundation_neg_compile_test(neg_core_masked_array_ref_of_a_partly_plain_element
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::ref_masked\\(uint64_t\\) &"
  "a MaskedArray gives a Ref of an element only when two threads can write the element")
foundation_neg_compile_test(neg_core_masked_array_ref_used_after_a_replace
  "neg_core_masked_array_ref_used_after_a_replace\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of table in kept"
  "after an assignment of table")
foundation_neg_compile_test(neg_core_masked_array_const_element_gives_a_ref_out
  "no matching function for call to .foundation::core::MaskedArray<int>::with_masked\\(uint64_t, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<[A-Za-z]+, const T&> >.")
# The rvalue doors and_then and or_else end the payload, so BorrowsNoPart of
# foundation/core/Choice.h refuses a result that borrows a part of it.
foundation_neg_compile_test(neg_core_option_and_then_gives_a_ref_of_its_payload
  "no matching function for call to .foundation::core::Option<\\{anonymous\\}::Length>::and_then\\("
  "required for the satisfaction of .BorrowsNoPart<foundation::linear::lent_result_t<Fn, T&&>, T, Fn>. \\[with Fn = main::._anon_[0-9]+; T = <unnamed>::Length\\]")
foundation_neg_compile_test(neg_core_result_and_then_gives_a_ref_of_its_value
  "no matching function for call to .foundation::core::Result<\\{anonymous\\}::Length, \\{anonymous\\}::Code>::and_then\\("
  "required for the satisfaction of .BorrowsNoPart<foundation::linear::lent_result_t<Fn, T&&>, T, Fn>. \\[with Fn = main::._anon_[0-9]+; T = <unnamed>::Length\\]")
foundation_neg_compile_test(neg_core_result_or_else_gives_a_ref_of_its_error
  "no matching function for call to .foundation::core::Result<int, \\{anonymous\\}::Fault>::or_else\\("
  "required for the satisfaction of .BorrowsNoPart<foundation::linear::lent_result_t<Fn, E&&>, E, Fn>. \\[with Fn = main::._anon_[0-9]+; E = <unnamed>::Fault\\]")
# A borrow match of a named sum gives a reference into its payload, and the
# borrow check of the plugin refuses a return of such a reference of a local.
foundation_neg_compile_test(neg_core_option_borrow_match_gives_a_ref_of_a_local
  "neg_core_option_borrow_match_gives_a_ref_of_a_local\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local local"
  "and that object ends with the frame of the function")
# A map stage gives a reference only into an element that the walk borrows:
# call_lent refuses a reference into an element that an earlier map gives as
# a value (ReturnsIntoRvalueArgument of foundation/Linear.h).
foundation_neg_compile_test(neg_core_walk_map_gives_a_ref_into_a_value_element
  "In instantiation of .constexpr foundation::core::detail::MapStage<Inner, Fn>::element_reference foundation::core::detail::MapStage<Inner, Fn>::at_\\("
  "use of deleted function .constexpr void foundation::linear::call_lent\\(Body&&, Arguments&& \\.\\.\\.\\) \\[with Body = const main\\(\\)::<lambda\\(const int&\\)>&; Arguments = \\{int\\}\\].: the body returns a reference into the storage of an argument")
# with_view lends only the View of the const elements, so no two Views of a
# list write its elements: a body that writes takes with_mut.  The door calls
# its body through the arm gate call_arm, so a body that reaches a writer of
# the list, such as a frame of the same list, meets its deleted twin.
foundation_neg_compile_test(neg_core_small_list_view_writes
  "no matching function for call to .foundation::core::SmallList<int, 2, foundation::core::Alloc>::with_view\\(main\\(\\)::<lambda\\(foundation::core::View<int>\\)>\\)."
  "no match for call to .\\(main\\(\\)::<lambda\\(foundation::core::View<int>\\)>\\) \\(foundation::core::View<const int")
foundation_neg_compile_test(neg_core_small_list_nested_frame_door
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")

# The frame doors of foundation/core/Frame.h write each owner of the Region
# family and each sum of the Choice family.  The door of an owner gives the
# owner back, and the name that the caller moved from holds no storage while
# the body runs.  The frames of two call sites have two brands.  The death
# tests of a ViewMut that gave its run up run in a child process of fixy.
foundation_test(test_core_frame)
target_link_libraries(test_core_frame PRIVATE fixy)
# split_by covers each run at drawn cuts.  The property has its own unit,
# because the main of test_core_frame is part of a test.
foundation_test(test_core_frame_split_by)
crucible_property_test(test_core_frame_split_by)
# The doors copy and fill over a run of a frame, with each store fact.  Their
# cases are many, so they have a program of their own.
foundation_test(test_core_run_doors)
target_link_libraries(test_core_run_doors PRIVATE fixy)

# A body holds one unique borrow of its frame: a ViewMut and a RefMut have no
# copy, a frame door takes an owner only by move, and a second frame of one
# sum in an arm reaches a writer of the sum, which the arm gate call_arm
# refuses.
foundation_neg_compile_test(neg_core_view_mut_copied
  "use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "a ViewMut is the one writer of its run: a copy would be a second writer")
# A split takes its ViewMut by move, so its parts are the only writers of the
# run.  A split of a named ViewMut and of a const one do not compile.
foundation_neg_compile_test(neg_core_view_mut_split_of_named
  "use of deleted function .void foundation::core::split_at\\(ViewMut<T, Brand, Extent>&, std::size_t\\)"
  "a split takes the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_split_of_const
  "use of deleted function .void foundation::core::split_chunks\\(const ViewMut<T, Brand, Extent>&, std::size_t\\)"
  "a const ViewMut writes nothing, so it gives no writer of a part")
# A function gives back no borrow of an object that ends with its frame: the
# rule view-escape refuses the Ref of a local, its erased Ref, the View of a
# local list for reading and for writing, and the Ref of an element of a
# parameter by value.
foundation_neg_compile_test(neg_core_return_ref_of_local
  "neg_core_return_ref_of_local\\.cpp:14:[0-9]+: error: this function gives back a borrow of the local value"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_return_erased_ref_of_local
  "neg_core_return_erased_ref_of_local\\.cpp:13:[0-9]+: error: this function gives back a borrow of the local value"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_return_view_of_local_list
  "neg_core_return_view_of_local_list\\.cpp:17:[0-9]+: error: this function gives back a borrow of the local list"
  "and that object ends with the frame of the function")
foundation_neg_compile_test(neg_core_return_ref_of_parameter
  "neg_core_return_ref_of_parameter\\.cpp:14:[0-9]+: error: this function gives back a borrow of the parameter list"
  "and that object ends with the frame of the function")
# A forwarding parameter that a temporary binds is an rvalue reference in its
# instance, and the rule view-escape refuses a View of it.
foundation_neg_compile_test(neg_core_return_view_of_forwarded_temporary
  "neg_core_return_view_of_forwarded_temporary\\.cpp:17:[0-9]+: error: this function gives back a borrow of the parameter list"
  "and that object ends with the frame of the function")
# A parameter by a const reference that the result borrows carries the mark
# CRUCIBLE_LIFETIMEBOUND, and its deleted twin refuses a temporary argument.
foundation_neg_compile_test(neg_core_borrow_of_temporary
  "neg_core_borrow_of_temporary\\.cpp:26:[0-9]+: error: use of deleted function"
  "the View borrows the list, and a temporary list ends with the full expression")
# get_mut gives a RefMut, which does not copy, and a const ViewMut gives none.
foundation_neg_compile_test(neg_core_view_mut_get_mut_copied
  "neg_core_view_mut_get_mut_copied\\.cpp:16:[0-9]+: error: use of deleted function .foundation::core::RefMut<T, Brand>::RefMut\\(const foundation::core::RefMut<T, Brand>&\\)"
  "a RefMut is the one writer of its object: a copy would be a second writer")
foundation_neg_compile_test(neg_core_view_mut_get_mut_of_const
  "neg_core_view_mut_get_mut_of_const\\.cpp:13:[0-9]+: error: use of deleted function .void foundation::core::ViewMut<T, Brand, Extent>::get_mut\\(std::size_t\\) const &"
  "a const ViewMut writes nothing, so it gives no writer of an element")
# swap_at exchanges two elements of the run of a ViewMut, which it borrows by
# its name.  A const ViewMut exchanges none, a moved ViewMut would end with
# the call, and a ViewMut of a fixed extent takes two proven indexes and no
# offset.
foundation_neg_compile_test(neg_core_view_mut_swap_at_of_const
  "neg_core_view_mut_swap_at_of_const\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::swap_at\\(const ViewMut<T, Brand, Extent>&"
  "a const ViewMut writes nothing, so it exchanges no elements")
foundation_neg_compile_test(neg_core_view_mut_swap_at_of_temporary
  "neg_core_view_mut_swap_at_of_temporary\\.cpp:13:[0-9]+: error: use of deleted function .void foundation::core::swap_at\\(ViewMut<T, Brand, Extent>&&"
  "the door borrows the writer: pass the ViewMut by its name")
foundation_neg_compile_test(neg_core_view_mut_swap_at_offsets_of_fixed_extent
  "neg_core_view_mut_swap_at_offsets_of_fixed_extent\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::swap_at\\(ViewMut<T, Brand, Extent>&, ElementCount, ElementCount\\)"
  "a ViewMut of a fixed extent exchanges two elements at proven indexes: take Index<N>::check\\(position\\) of each position first")
# copy_within copies elements inside the run of a ViewMut, which it borrows by
# its name.  A const ViewMut copies none, and a moved ViewMut would end with
# the call.
foundation_neg_compile_test(neg_core_view_mut_copy_within_of_const
  "neg_core_view_mut_copy_within_of_const\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::copy_within\\(const ViewMut<T, Brand, Extent>&"
  "a const ViewMut writes nothing, so it copies no elements in its run")
foundation_neg_compile_test(neg_core_view_mut_copy_within_of_temporary
  "neg_core_view_mut_copy_within_of_temporary\\.cpp:17:[0-9]+: error: use of deleted function .void foundation::core::copy_within\\(ViewMut<T, Brand, Extent>&&"
  "the door borrows the writer: pass the ViewMut by its name")
# A reborrow takes its ViewMut by move, and its result holds no borrow.  The
# fill of a ViewMut takes it by value.
foundation_neg_compile_test(neg_core_view_mut_reborrow_of_named
  "neg_core_view_mut_reborrow_of_named\\.cpp:13:[0-9]+: error: use of deleted function .void foundation::core::reborrow\\(ViewMut<T, Brand, Extent>&, Body&&\\)"
  "a reborrow takes the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_reborrow_borrow_result
  "neg_core_view_mut_reborrow_borrow_result\\.cpp:13:[0-9]+: error: use of deleted function .void foundation::core::reborrow\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "the result of a reborrow leaves the frame")
# The body of a reborrow keeps no writer of the brand of the parent in a slot
# of its caller.
foundation_neg_compile_test(neg_core_view_mut_reborrow_keeps_view
  "use of deleted function .void foundation::core::reborrow\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "a body of a reborrow reaches a ViewMut or a reference of the brand of the parent that it can write")
foundation_neg_compile_test(neg_core_view_mut_fill_of_named
  "neg_core_view_mut_fill_of_named\\.cpp:10:[0-9]+: error: use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "a ViewMut is the one writer of its run: a copy would be a second writer")
# A window takes its ViewMut by move, so the window is the one writer of its
# elements.  A window of a named ViewMut and of a const one do not compile.
foundation_neg_compile_test(neg_core_view_mut_take_window_of_named
  "neg_core_view_mut_take_window_of_named\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::take_window\\(ViewMut<T, Brand, Extent>&, std::size_t, std::size_t\\)"
  "a window takes the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_take_window_of_const
  "neg_core_view_mut_take_window_of_const\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::take_window\\(const ViewMut<T, Brand, Extent>&, std::size_t\\)"
  "a const ViewMut writes nothing, so it gives no writer of a window")
# The parts of a fixed width of a ViewMut take it by move, so each part is
# the one writer of its elements.  The parts of a named ViewMut and of a const
# one do not compile.
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_of_named
  "neg_core_view_mut_for_each_chunk_of_named\\.cpp:10:[0-9]+: error: use of deleted function .void foundation::core::for_each_chunk\\(ViewMut<T, Brand, Extent>&, Body\\)"
  "the parts take the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_of_const
  "neg_core_view_mut_for_each_chunk_of_const\\.cpp:10:[0-9]+: error: use of deleted function .void foundation::core::for_each_chunk\\(const ViewMut<T, Brand, Extent>&, Body\\)"
  "a const ViewMut writes nothing, so it gives no writer of a part")
# The parts of a walk refuse a body that captures by reference an Option of a
# View, because the door gives the rest of the run back to the caller as its
# one writer.  The store twin of each walk gives the reason, also for the run
# of a frame of for_each_register_run.
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_keeps_a_part
  "use of deleted function .void foundation::core::for_each_chunk\\(ViewMut<T, Brand, Extent>&&, Body\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_pair_keeps_a_part
  "use of deleted function .void foundation::core::for_each_chunk_pair\\(ViewMut<T, Brand, Extent>&&, View<U>, Body\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_simd_register_run_mut_keeps_a_view
  "use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(foundation::core::ViewMut<T, Brand, Extent>&&, foundation::core::View<U>, Body\\)"
  "a body of a frame door stores no borrow outside the frame")
# The total prefix of a ViewMut takes it by move, so the prefix is the one
# writer of its part.  The prefix of a named ViewMut and of a const one do
# not compile.
foundation_neg_compile_test(neg_core_view_mut_take_prefix_up_to_of_named
  "neg_core_view_mut_take_prefix_up_to_of_named\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::take_prefix_up_to\\(ViewMut<T, Brand, Extent>&, std::size_t\\)"
  "a prefix takes the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_take_prefix_up_to_of_const
  "neg_core_view_mut_take_prefix_up_to_of_const\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::take_prefix_up_to\\(const ViewMut<T, Brand, Extent>&, std::size_t\\)"
  "a const ViewMut writes nothing, so it gives no writer of a prefix")
# The parts of a ViewMut and of a View in lockstep take the ViewMut by move
# too.  The parts of a named ViewMut and of a const one do not compile.
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_pair_of_named
  "neg_core_view_mut_for_each_chunk_pair_of_named\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::for_each_chunk_pair\\(ViewMut<T, Brand, Extent>&, View<U>, Body\\)"
  "the parts take the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_pair_of_const
  "neg_core_view_mut_for_each_chunk_pair_of_const\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::for_each_chunk_pair\\(const ViewMut<T, Brand, Extent>&, View<U>, Body\\)"
  "a const ViewMut writes nothing, so it gives no writer of a part")
# The View of a ViewMut reads its run, also from a ViewMut that is not const.
# A copy of it that writes, and two plain Views that write the run and leave
# the body, do not compile.
foundation_neg_compile_test(neg_core_view_mut_view_writes_through_copy
  "neg_core_view_mut_view_writes_through_copy\\.cpp:13:[0-9]+: error: assignment of read-only location .second\\.foundation::core::View<const int, 4>::at<0>"
  "View<const int, 4>")
foundation_neg_compile_test(neg_core_view_mut_two_view_writers
  "neg_core_view_mut_two_view_writers\\.cpp:19:[0-9]+: error: conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "to non-scalar type .View<int,")
# The bytes of a ViewMut take it by move, so the bytes are the one writer of
# the run.  The bytes of a named ViewMut and of a const one do not compile.
foundation_neg_compile_test(neg_core_view_mut_byte_view_of_named
  "neg_core_view_mut_byte_view_of_named\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::byte_view\\(ViewMut<T, Brand, Extent>&\\)"
  "the bytes take the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_byte_view_of_const
  "neg_core_view_mut_byte_view_of_const\\.cpp:11:[0-9]+: error: use of deleted function .void foundation::core::byte_view\\(const ViewMut<T, Brand, Extent>&\\)"
  "a const ViewMut writes nothing, so it gives no writer of its bytes")
# The copy of a View into a ViewMut of one fixed extent takes the ViewMut by
# value, and only one fixed extent on the two sides gives the copy that
# cannot fail.  Two other counts give a Result that the body must read.
foundation_neg_compile_test(neg_core_view_mut_copy_fixed_of_named
  "neg_core_view_mut_copy_fixed_of_named\\.cpp:10:[0-9]+: error: use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "a ViewMut is the one writer of its run: a copy would be a second writer")
foundation_neg_compile_test(neg_core_view_mut_copy_fixed_other_extent
  "neg_core_view_mut_copy_fixed_other_extent\\.cpp:14:[0-9]+: error: ignoring return value of .constexpr foundation::core::Result<foundation::core::Unit, foundation::core::LengthMismatch> foundation::core::target_[a-z0-9]+::copy\\(foundation::core::ViewMut<T, Brand, Extent>, std::type_identity_t<foundation::core::View<const T> >\\)"
  "declared with attribute .nodiscard.")
# The copy between two frames of one fixed extent cannot fail, so it gives no
# Result.  It takes its target by value too, and two fixed extents that differ
# have no copy.
foundation_neg_compile_test(neg_core_view_mut_copy_fixed_two_brands_gives_no_result
  "neg_core_view_mut_copy_fixed_two_brands_gives_no_result\\.cpp:14:[0-9]+: error: invalid use of .void."
  "invalid use of .void.")
foundation_neg_compile_test(neg_core_view_mut_copy_two_frames_of_named
  "neg_core_view_mut_copy_two_frames_of_named\\.cpp:12:[0-9]+: error: use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "a ViewMut is the one writer of its run: a copy would be a second writer")
foundation_neg_compile_test(neg_core_view_mut_copy_two_frames_other_extent
  "neg_core_view_mut_copy_two_frames_other_extent\\.cpp:14:[0-9]+: error: use of deleted function .void foundation::core::copy\\(const ViewMut<T, Brand, Extent>&, const ViewMut<T, SourceBrand, SourceExtent>&\\)"
  "the two runs have two fixed extents that differ, so no call can copy one into the other")
# A store fact needs two runs apart, which only two brands prove, and it is a
# type.
foundation_neg_compile_test(neg_core_copy_stream_one_brand
  "neg_core_copy_stream_one_brand\\.cpp:15:[0-9]+: error: use of deleted function .void foundation::core::copy\\(const ViewMut<T, Brand, Extent>&, const ViewMut<T, Brand, SourceExtent>&, StoreFact<Store>\\)"
  "a store fact needs two runs apart, and one brand proves no difference of the two runs")
foundation_neg_compile_test(neg_core_copy_stream_from_view
  "neg_core_copy_stream_from_view\\.cpp:14:[0-9]+: error: use of deleted function .void foundation::core::copy\\(const ViewMut<T, Brand, Extent>&, View<U, Width>, StoreFact<Store>\\)"
  "a store fact needs two runs apart, and a View has no brand, so it proves no difference of the two runs")
foundation_neg_compile_test(neg_core_copy_stream_within_run
  "neg_core_copy_stream_within_run\\.cpp:14:[0-9]+: error: use of deleted function .void foundation::core::copy_within\\(ViewMut<T, Brand, Extent>&, CopySource, ElementCount, CopyTarget, StoreFact<Store>\\)"
  "a store fact needs two runs apart, and two windows of one run can overlap")
foundation_neg_compile_test(neg_core_fill_stream_of_words
  "neg_core_fill_stream_of_words\\.cpp:10:[0-9]+: error: use of deleted function .void foundation::core::fill\\(View<T, Extent>, std::type_identity_t<_T1>&, StoreFact<Store>\\)"
  "a store fact names the stores of a fill of bytes, and a fill of a wider element is a loop of its element")
foundation_neg_compile_test(neg_core_copy_store_class_from_bool
  "neg_core_copy_store_class_from_bool\\.cpp:13:[0-9]+: error: no matching function for call to .copy\\("
  "types .foundation::core::StoreFact<Store>. and .bool. have incompatible cv-qualifiers|mismatched types .foundation::core::StoreFact<Store>. and .bool.")
foundation_neg_compile_test(neg_core_with_mut_named_owner
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Owner = .*HeapArray<int>&"
  "with_mut takes the owner into its frame and gives it back: pass std::move\\(owner\\)")
# A RefMut states that it refers to one object as its one writer, so a move
# through it is a move of that object.
foundation_neg_compile_test(neg_core_ref_mut_object_read_after_its_move
  "neg_core_ref_mut_object_read_after_its_move\\.cpp:[0-9]+:[0-9]+: error: this use reads \\*items"
  "after a move of \\*items")
foundation_neg_compile_test(neg_core_ref_mut_copied
  "use of deleted function .foundation::core::RefMut<T, Brand>::RefMut\\(const foundation::core::RefMut<T, Brand>&\\)"
  "a RefMut is the one writer of its object: a copy would be a second writer")
foundation_neg_compile_test(neg_core_with_mut_sum_second_frame
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# No unique borrow leaves its frame: the result of a frame door holds no
# borrow and names no brand of the frame, and no object of static storage
# duration holds a value of the brand.
foundation_neg_compile_test(neg_core_with_mut_gives_view_mut
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = HeapArray<int>"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
foundation_neg_compile_test(neg_core_heap_array_frame_body_can_throw
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = HeapArray<int>"
  "the body of a frame door takes the ViewMut and throws nothing")
foundation_neg_compile_test(neg_core_with_mut_gives_brand
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Refused = \\{\\}. Owner = FixedList<int, 4>"
  "and it names no brand of the frame: give a plain value")
foundation_neg_compile_test(neg_core_with_mut_sum_gives_reference
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# An arm of a frame door of a sum that can throw passes the gates and is no
# arm of the door, so the twin of the gates alone refuses it with its reason.
foundation_neg_compile_test(neg_core_with_mut_sum_arm_can_throw
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) &"
  "an arm of the frame door of a sum takes the RefMut of its part and throws nothing")
foundation_neg_compile_test(neg_core_with_mut_result_arm_can_throw
  "use of deleted function .void foundation::core::Result<T, E>::with_mut\\(OnOk&&, OnErr&&\\) &"
  "an arm of the frame door of a sum takes the RefMut of its part and throws nothing")
foundation_neg_compile_test(neg_core_with_mut_one_of_arm_can_throw
  "use of deleted function .void foundation::core::OneOf<Ts>::with_mut\\(Arms&& \\.\\.\\.\\) &"
  "an arm of the frame door of a sum takes the RefMut of its part and throws nothing")
foundation_neg_compile_test(neg_core_with_mut_static_borrow
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "KeepsFirst::operator\\(\\): kept"
  "holds a borrow that names no object of static storage")
# A write through the RefMut of a niche payload can write the empty value of
# the niche, so the frame door of an Option refuses a niche that does not
# state that no door builds its empty value.
foundation_neg_compile_test(neg_core_with_mut_niche_view
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) &"
  "no part can keep a borrow of a local of the arm")
foundation_neg_compile_test(neg_core_with_mut_niche_member
  "static assertion failed: Option::with_mut: a write through the RefMut can write the empty value of the niche"
  "T = .anonymous.::Slot")
# The op of a door of a kernel holds no state, so no capture reaches the run
# that the restrict loop writes.
foundation_neg_compile_test(neg_core_write_each_op_with_state
  "no matching function for call to .write_each\\("
  "the expression .is_empty_v<Op> .with Op = main::")
foundation_neg_compile_test(neg_core_write_each_op_with_reference
  "no matching function for call to .write_each\\("
  "the expression .is_empty_v<Op> .with Op = main::")

# A foreign run holds each bit pattern, so its View refuses a bool and an
# enumeration with enumerators.  The text door takes a run of char, and its
# result is the one TextView of the run.
foundation_neg_compile_test(neg_core_foreign_view_bool_element
  "no matching function for call to .mint_foreign_view\\(const bool\\*, foundation::core::ElementCount\\)."
  "required for the satisfaction of .BitValid<T>. \\[with T = bool\\]")
foundation_neg_compile_test(neg_core_foreign_view_enumeration_element
  "no matching function for call to .mint_foreign_view\\(const Mode\\*, foundation::core::ElementCount\\)."
  "required for the satisfaction of .BitValid<T>. \\[with T = Mode\\]")
# A polymorphic class and a class with a virtual base hold a pointer to a
# virtual table that no member shows, so a foreign run of such a class would
# forge an address.  The plain walk refuses the two.
foundation_neg_compile_test(neg_core_foreign_view_polymorphic_element
  "no matching function for call to .mint_foreign_view\\(const Record\\*, foundation::core::ElementCount\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ T\\) \\[with T = Record\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_foreign_view_virtual_base_element
  "no matching function for call to .mint_foreign_view\\(const Record\\*, foundation::core::ElementCount\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ T\\) \\[with T = Record\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_foreign_text_result_dropped
  "ignoring return value of .foundation::core::ForeignText foundation::core::mint_foreign_text\\(const char\\*, ElementCount\\)."
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_foreign_text_byte_run
  "invalid conversion from .const unsigned char\\*. to .const char\\*."
  "initializing argument 1 of .foundation::core::ForeignText foundation::core::mint_foreign_text\\(const char\\*, ElementCount\\).")
foundation_neg_compile_test(neg_core_foreign_c_text_result_dropped
  "ignoring return value of .* foundation::core::mint_foreign_c_text\\(const char\\*, ElementCount\\)."
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_foreign_c_text_byte_run
  "invalid conversion from .const unsigned char\\*. to .const char\\*."
  "initializing argument 1 of .* foundation::core::mint_foreign_c_text\\(const char\\*, ElementCount\\).")
foundation_neg_compile_test(neg_core_text_of_bytes_word_view
  "could not convert .* from .View<const short unsigned int>. to .View<const std::byte>."
  "neg_core_text_of_bytes_word_view.cpp:10")
foundation_neg_compile_test(neg_core_text_of_bytes_of_an_address
  "could not convert .* from .const char\\*. to .foundation::core::View<const std::byte>."
  "neg_core_text_of_bytes_of_an_address.cpp:9")

# The CText of a view that holds its zero is the one CText of that view, and
# a bare address gives no count, so the mint takes a view and no address.
foundation_neg_compile_test(neg_core_c_text_mint_result_dropped
  "ignoring return value of .constexpr foundation::core::Option<foundation::core::CText> foundation::core::mint_c_text\\(TextView\\)."
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_core_c_text_mint_from_pointer
  "could not convert .0. from .const char\\*. to .foundation::core::TextView."
  "neg_core_c_text_mint_from_pointer.cpp:7")

# An absolute path starts with "/", because the kernel reads a relative path
# from the current directory.  The mint takes a PathText and gives a Result
# that a caller reads, and a literal proves its slash at the build.
foundation_neg_compile_test(neg_os_absolute_path_mint_result_dropped
  "ignoring return value of .constexpr foundation::core::Result<foundation::os::AbsolutePathText<Path::capacity>, foundation::os::Errno> foundation::os::mint_absolute_path_text"
  "declared with attribute .nodiscard.")
foundation_neg_compile_test(neg_os_absolute_path_mint_from_text_view
  "no matching function for call to .mint_absolute_path_text\\(foundation::core::TextView\\)."
  "neg_os_absolute_path_mint_from_text_view.cpp:7")
foundation_neg_compile_test(neg_os_absolute_c_text_relative_literal
  "call to consteval function .foundation::os::AbsoluteCText\\(\"proc/self/stat\"\\). is not a constant expression"
  "absolute_path_literal_does_not_start_with_a_slash")
foundation_neg_compile_test(neg_os_absolute_path_text_relative_literal
  "call to consteval function .foundation::os::AbsolutePathText<32>\\(\"sys/devices\"\\). is not a constant expression"
  "absolute_path_literal_does_not_start_with_a_slash")

# The branded scope gives proven indexes of a View of a dynamic extent: each
# index reads the element of the model, and a cursor never leaves its loop.
foundation_test(test_core_branded)
crucible_property_test(test_core_branded)

# The columns of one count: the mint builds each element from one call of the
# init of its column, one row of a scope reads each column, and the fill door
# of the fixed columns counts only the prefix of the tail that its body gives
# back.
foundation_test(test_core_columns)

# mint_heap_columns takes one init for each column, which gives the element of
# its column by value.  An init that holds a linear value by value, an init
# with no const call and an init that reaches a place that it could write
# each bind to a deleted twin.
foundation_neg_compile_test(neg_core_heap_columns_init_of_no_element
  "no matching function for call to .mint_heap_columns\\(foundation::core::Alloc, foundation::core::ElementCount, main\\(\\)::<lambda\\(std::size_t\\)>\\)."
  "gives_heap_columns_<")
foundation_neg_compile_test(neg_core_heap_columns_linear_capture
  "use of deleted function .void foundation::core::mint_heap_columns\\(Marker, ElementCount, Inits ...\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_heap_columns_mutable_init
  "use of deleted function .void foundation::core::mint_heap_columns\\(Marker, ElementCount, Inits ...\\)"
  "the mint of a HeapColumns calls each init as a const object, and this init has no const call")
foundation_neg_compile_test(neg_core_heap_columns_init_bumps_a_counter
  "use of deleted function .void foundation::core::mint_heap_columns\\(Marker, ElementCount, Inits ...\\)"
  "an init of the mint of a HeapColumns reaches a place that it could write")

# The mint in runs takes a run of at least one row, and inits that only read.
foundation_neg_compile_test(neg_core_heap_columns_in_runs_of_no_row
  "no matching function for call to .mint_heap_columns_in_runs<0>\\("
  "the expression .RunRows > 0 \\[with RunRows = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_columns_in_runs_init_writes
  "no matching function for call to .mint_heap_columns_in_runs<2>\\("
  "InitOnlyReads<")
# The try form takes the arguments of the plain mint in runs.
foundation_neg_compile_test(neg_core_heap_columns_try_in_runs_of_no_row
  "no matching function for call to .try_mint_heap_columns_in_runs<0>\\("
  "the expression .RunRows > 0 \\[with RunRows = 0\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_columns_try_in_runs_init_writes
  "no matching function for call to .try_mint_heap_columns_in_runs<2>\\("
  "InitOnlyReads<")

# try_mint_heap_columns takes the inits of mint_heap_columns, and an init that
# holds a linear value by value binds to its deleted twin.
foundation_neg_compile_test(neg_core_heap_columns_try_init_of_no_element
  "no matching function for call to .try_mint_heap_columns\\(foundation::core::Alloc, foundation::core::ElementCount, main\\(\\)::<lambda\\(std::size_t\\)>\\)."
  "gives_heap_columns_<")
foundation_neg_compile_test(neg_core_heap_columns_try_linear_capture
  "use of deleted function .void foundation::core::try_mint_heap_columns\\(Marker, ElementCount, Inits ...\\)"
  "the body holds a linear value by value, and the door calls it with no consume")

# A body or an argument of the rows of heap columns that reaches a writer of
# the columns could give them new storage under the rows, so with_rows
# refuses it.
foundation_neg_compile_test(neg_core_columns_rows_body_writes_the_columns
  "use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts ...>, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a scope reaches a writer of a HeapColumns or of a FixedColumns of the types")
foundation_neg_compile_test(neg_core_columns_rows_argument_writes_the_columns
  "use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts ...>, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a scope reaches a writer of a HeapColumns or of a FixedColumns of the types")
foundation_neg_compile_test(neg_core_columns_rows_argument_replaces_the_box
  "use of deleted function .void foundation::core::with_rows\\(ColumnsView<Ts ...>, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a scope reaches a writer of a HeapColumns or of a FixedColumns of the types")
# The owner form of with_rows reads the rows of a FixedColumns in place, so it
# refuses temporary columns, whose rows end with the full expression.
foundation_neg_compile_test(neg_core_fixed_columns_rows_of_a_temporary
  "use of deleted function .void foundation::core::with_rows\\(const FixedColumns<N, Ts ...>&&, Body&&, Args&& ...\\)"
  "the rows of temporary columns end with the full expression")
# A body or an argument of the rows of a FixedColumns that reaches a writer of
# an owner of such columns, such as an Option of a Box of a class that holds
# them, could end the columns under the rows, so with_rows refuses it.
foundation_neg_compile_test(neg_core_fixed_columns_rows_argument_resets_an_option_holder
  "use of deleted function .void foundation::core::with_rows\\(const FixedColumns<N, Ts ...>&, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a FixedColumns reaches a writer of a FixedColumns of the types of the columns")
foundation_neg_compile_test(neg_core_fixed_columns_rows_body_resets_an_option_holder
  "use of deleted function .void foundation::core::with_rows\\(const FixedColumns<N, Ts ...>&, Body&&, Args&& ...\\)"
  "a body or an argument of the rows of a FixedColumns reaches a writer of a FixedColumns of the types of the columns")

# The end of a View is the End of its loop, so a read of it does not compile.
foundation_neg_compile_test(neg_core_view_end_read
  "no match for .operator\\*. .operand type is .foundation::core::ViewCursor<const int>::End"
  "neg_core_view_end_read\\.cpp:11:")
# take_next steps the cursor that a holder keeps, so a const cursor and a
# temporary cursor take nothing.
foundation_neg_compile_test(neg_core_view_take_next_const_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_view_take_next_const_cursor\\.cpp:10:")
foundation_neg_compile_test(neg_core_view_take_next_temporary_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_view_take_next_temporary_cursor\\.cpp:10:")
foundation_neg_compile_test(neg_core_index_range_take_next_const_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_index_range_take_next_const_cursor\\.cpp:9:")
foundation_neg_compile_test(neg_core_branded_take_next_const_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_branded_take_next_const_cursor\\.cpp:12:")
foundation_neg_compile_test(neg_core_branded_enumerate_take_next_const_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_branded_enumerate_take_next_const_cursor\\.cpp:12:")
foundation_neg_compile_test(neg_core_walk_zip_take_next_const_cursor
  "use of deleted function .*take_next.*take_next steps the cursor, so a const cursor or a temporary one keeps no step"
  "neg_core_walk_zip_take_next_const_cursor\\.cpp:12:")
# The end of a zip walk is the End of its loop, so a read of it does not
# compile.
foundation_neg_compile_test(neg_core_walk_zip_end_read
  "no match for .operator\\*. .operand type is .const foundation::core::detail::.*ZipStage<"
  "neg_core_walk_zip_end_read\\.cpp:12:")
# The end of the indexes of a branded view is the End of its loop, so a read
# of it does not compile.
foundation_neg_compile_test(neg_core_branded_range_end_read
  "no match for .operator\\*. .operand type is .const foundation::core::detail::.*BrandedIndexCursor<"
  "neg_core_branded_range_end_read\\.cpp:15:")
# The end of an enumerate loop over a branded view is the End of its loop, so
# a read of it does not compile.
foundation_neg_compile_test(neg_core_branded_enumerate_end_read
  "no match for .operator\\*. .operand type is .const foundation::core::detail::.*BrandedEnumerateCursor<"
  "neg_core_branded_enumerate_end_read\\.cpp:15:")
# The brand of a scope proves a position and not a life, so a Ref of an element has
# a brand of its own.
foundation_neg_compile_test(neg_core_branded_parallel_element_as_a_loan_of_the_scope
  "no matching function for call to .read_loan_of_scope\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::core::<lambda\\(\\)>. and .foundation::core::BrandedElement<foundation::core::<lambda\\(\\)> >.\\)")
# The mint refuses a body whose result holds the brand and an explicit
# template argument, and an index of one scope is no index of another.
foundation_neg_compile_test(neg_core_branded_scope_gives_index
  "no matching function for call to .mint_branded_scope\\(foundation::core::View<const int, 4>, main\\(\\)::<lambda\\(auto:[0-9]+\\)>\\)."
  "template argument deduction/substitution failed")
foundation_neg_compile_test(neg_core_branded_scope_names_brand
  "no matching function for call to .mint_branded_scope<int>\\(foundation::core::View<const int, 4>, main\\(\\)::<lambda\\(auto:[0-9]+\\)>\\)."
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_branded_index_of_other_scope
  "cannot convert .BrandedIndex<foundation::core::<lambda\\(\\)>>. to .BrandedIndex<foundation::core::<lambda\\(\\)>>."
  "initializing argument 1 of .constexpr T& foundation::core::BrandedView<T, Brand>::at\\(foundation::core::BrandedIndex<Brand>\\) const \\[with T = const int; Brand = foundation::core::<lambda\\(\\)>\\].")
# The scope over a ViewMut proves each write.  An index of another scope writes
# nothing, and no index leaves the scope.  The writer is the one writer of the
# run: the mint takes the ViewMut by move, and the writer does not copy.  The mint
# has the gates of the scope over a View.
foundation_neg_compile_test(neg_core_branded_writes_index_of_other_scope
  "no matching function for call to .foundation::core::BrandedViewMut<int, foundation::core::<lambda\\(\\)> >::set\\("
  "no known conversion for argument 1 from .BrandedIndex<foundation::core::<lambda\\(\\)>>. to .BrandedIndex<foundation::core::<lambda\\(\\)>>.")
foundation_neg_compile_test(neg_core_branded_writes_gives_index
  "no matching function for call to .mint_branded_scope\\(std::remove_reference<foundation::core::ViewMut<int, main\\(\\)::<lambda\\(\\)>, 4>&>::type, "
  "required for the satisfaction of .LeavesScope<")
foundation_neg_compile_test(neg_core_branded_writes_by_value
  "use of deleted function .foundation::core::BrandedViewMut<T, Brand>::BrandedViewMut\\(const foundation::core::BrandedViewMut<T, Brand>&\\)"
  "a BrandedViewMut is the one writer of its run: a body takes it by reference")
foundation_neg_compile_test(neg_core_branded_writes_named_run
  "no matching function for call to .mint_branded_scope\\(foundation::core::ViewMut<int, main\\(\\)::<lambda\\(\\)>, 4>&, "
  "cannot bind rvalue reference of type .foundation::core::ViewMut<int, main\\(\\)::<lambda\\(\\)>, 4>&&. to lvalue of type")
foundation_neg_compile_test(neg_core_branded_writes_keeps_a_view
  "use of deleted function .void foundation::core::mint_branded_scope\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_branded_writes_element_keeps_a_view
  "use of deleted function .void foundation::core::mint_branded_scope\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
foundation_neg_compile_test(neg_core_branded_writes_element_frees_storage
  "use of deleted function .void foundation::core::BrandedViewMut<T, Brand>::set\\(foundation::core::BrandedIndex<Brand>, T\\) & "
  "its set takes no element whose end can free storage")
foundation_neg_compile_test(neg_core_branded_writes_linear_capture
  "use of deleted function .void foundation::core::mint_branded_scope\\(ViewMut<T, Brand, Extent>&&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")

# The brand of a branded scope is a scope brand, so no value of it outlives a
# call of the mint: the rule brand-escape refuses a static local of the body
# that keeps an index for the next call.  The gate of the mint (LeavesScope of
# foundation/core/ScopeMint.h) refuses a result that holds an index in a
# capture of a closure.
foundation_neg_compile_test(neg_branded_scope_static_local
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "KeepsLastIndex::operator\\(\\): kept")
# The rule reads the members of the static object too, because a class can take the
# type of a member from an argument that does not show the brand.
foreach(_hiding_argument an_enumeration a_closure)
  foundation_neg_compile_test(neg_branded_scope_static_hidden_by_${_hiding_argument}
    "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
    "KeepsLastIndex::operator\\(\\): kept")
endforeach()
foundation_neg_compile_test(neg_branded_scope_returns_closure
  "no matching function for call to .mint_branded_scope\\(foundation::core::View<const int, [0-9]+>, .anonymous.::ReturnsClosure\\)."
  "required for the satisfaction of .LeavesScope<")
# The gate of the mint reads the fields of a local class that the body gives,
# and it refuses the body before the return type of the mint reads the result.
foundation_neg_compile_test(neg_branded_scope_returns_local_class
  "no matching function for call to .mint_branded_scope\\(foundation::core::View<const int, [0-9]+>, .anonymous.::ReturnsLocalClass\\)."
  "required for the satisfaction of .LeavesScope<")
# The return type scope_result_t of foundation/core/ScopeMint.h refuses a
# result that holds the brand of the mint, directly or at a depth of the
# template arguments, when the own gate of the mint states nothing about its
# result.
foundation_neg_compile_test(neg_scope_mint_result_holds_brand
  "scope_result_t: the result of a scope mint holds the brand of the mint"
  "neg_scope_mint_result_holds_brand\\.cpp:[0-9]+:[0-9]+:   required from here")
foundation_neg_compile_test(neg_scope_mint_result_names_brand_deep
  "scope_result_t: the result of a scope mint holds the brand of the mint"
  "neg_scope_mint_result_names_brand_deep\\.cpp:[0-9]+:[0-9]+:   required from here")

# The door of a strided view takes sizes and strides of std::size_t, of one
# rank.  An int can be negative, and two fixed extents that differ name no
# rank.
foundation_neg_compile_test(neg_core_strided_view_sizes_of_int
  "no matching function for call to .mint_strided_view\\(foundation::core::View<const int, 4>, foundation::core::View<const int, 1>"
  "satisfaction of .CanMintStridedView<S, SizesExtent, D, StridesExtent>.")
foundation_neg_compile_test(neg_core_strided_view_rank_mismatch
  "no matching function for call to .mint_strided_view\\(foundation::core::View<const int, 6>, foundation::core::View<const long unsigned int, 2>, foundation::core::View<const long unsigned int, 3>"
  "satisfaction of .CanMintStridedView<S, SizesExtent, D, StridesExtent>.")

# The scope mint refuses an explicit template argument and a body whose
# result holds the brand, an index of one scope is no index of another, and
# a walk over branded views takes the views of one scope.  The rule
# brand-escape refuses a static local that keeps an index for the next call,
# and a closure that holds an index in a capture.
foundation_neg_compile_test(neg_core_strided_scope_names_brand
  "no matching function for call to .mint_strided_scope<int>\\(const foundation::core::StridedView<const int, 1>&"
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{int\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_strided_scope_gives_index
  "no matching function for call to .mint_strided_scope\\(const foundation::core::StridedView<const int, 1>&, main\\(\\)::<lambda\\(auto:[0-9]+\\)>\\)."
  "template argument deduction/substitution failed")
foundation_neg_compile_test(neg_core_strided_index_of_other_scope
  "cannot convert .const foundation::core::StridedIndex<1, foundation::core::<lambda\\(\\)> >. to .const foundation::core::StridedIndex<1, foundation::core::<lambda\\(\\)> >&."
  "initializing argument 1 of .constexpr T& foundation::core::BrandedStridedView<T, Rank, Brand>::at\\(const foundation::core::StridedIndex<Rank, Brand>&\\) const")
foundation_neg_compile_test(neg_core_strided_walk_other_scope
  "no matching function for call to .walk\\(main\\(\\)::<lambda\\(auto:[0-9]+\\)>::<lambda\\(auto:[0-9]+\\)>::<lambda\\(const int&, const int&\\)>, foundation::core::BrandedStridedView<const int, 1, foundation::core::<lambda\\(\\)> >&, foundation::core::BrandedStridedView<const int, 1, foundation::core::<lambda\\(\\)> >&\\)."
  "deduced conflicting types for parameter .Brand.")
foundation_neg_compile_test(neg_strided_scope_static_local
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "KeepsLastIndex::operator\\(\\): kept")
# A branded view states refers{}, so the store walk names the elements behind it.  A const element
# can still have a mutable member that keeps a borrow.
foundation_neg_compile_test(neg_core_branded_scope_stores_in_mutable_member
  "this function stores a borrow of the local numbers into the target of the parameter view"
  "the borrowed object can end before the object that keeps the borrow")
foundation_neg_compile_test(neg_strided_scope_stores_in_mutable_member
  "this function stores a borrow of the local numbers into the target of the parameter view"
  "the borrowed object can end before the object that keeps the borrow")
# GCC gives no note of the constraint for this call, so the check file of
# foundation/core/Strided.h pins the gate on the same closure.
foundation_neg_compile_test(neg_strided_scope_returns_closure
  "no matching function for call to .mint_strided_scope\\(const foundation::core::StridedView<const int, 1>&, .anonymous.::ReturnsClosure\\)."
  "template argument deduction/substitution failed")
# The function of a walk and the body of a strided walk hold no linear value
# by value: the walk calls them, and a call is no consume.
foundation_neg_compile_test(neg_core_walk_map_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::map\\(Fn\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_filter_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::filter\\(Keep\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_flat_map_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::flat_map\\(Fn\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_fold_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::fold\\(Accumulator, Step\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_any_of_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::any_of\\(Holds\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_all_of_linear_capture
  "use of deleted function .void foundation::core::Walk<Stage>::all_of\\(Holds\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_walk_chain_step_linear_capture
  "use of deleted function .void foundation::core::walk_chain\\(Option<T>, Step\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_strided_walk_linear_capture
  "use of deleted function .void foundation::core::walk\\(Body&&, StridedView<First, Rank>, StridedView<Rest, Rank>\\.\\.\\.\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# The combine of a tree or a scan and the predicate or the key of a search
# hold no linear value by value: the door calls them many times, and a call
# is no consume.
foundation_neg_compile_test(neg_core_reduce_combine_linear_capture
  "use of deleted function .void foundation::core::reduce_by_tree\\(View<T, Extent>, Combine\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_find_if_linear_capture
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# A sort, a step, a walk of the fields or the keys, a builder of an array, an
# op, a combinator of a computation, a restarted call and a generator of a vec
# each call a body of the caller with no consume, so each refuses a body that
# holds a linear value, and its deleted twin gives the reason.
foundation_neg_compile_test(neg_core_sort_less_linear_capture
  "use of deleted function .void foundation::core::find_lower_bound\\(View<T, Extent>, "
  "the body holds a linear value by value, and the door calls it with no consume")
# The function of a walk, the less function of a sort or a search, and the
# combine of a tree or a scan store no borrow outside the door: each can read
# a value that ends in the door (StoresNoBorrowOutside of
# foundation/core/CaptureStore.h).  The store twin of each adapter and each
# terminal of a walk, of each sort and each search, and of each door of a
# tree and of a scan gives the reason (StoringBody of
# foundation/core/DoorGates.h).
foundation_neg_compile_test(neg_core_walk_map_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::map\\(Fn\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_filter_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::filter\\(Keep\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_flat_map_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::flat_map\\(Fn\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_fold_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::fold\\(Accumulator, Step\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_any_of_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::any_of\\(Holds\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_all_of_keeps_an_element
  "use of deleted function .void foundation::core::Walk<Stage>::all_of\\(Holds\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_sort_less_keeps_an_element
  "use of deleted function .void foundation::core::find_lower_bound\\(View<T, Extent>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_find_equivalent_less_keeps_an_element
  "use of deleted function .void foundation::core::find_equivalent\\(View<T, Extent>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_sort_network_less_keeps_an_element
  "use of deleted function .void foundation::core::sort_by_network\\(ViewMut<T, Brand, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_sort_stably_less_keeps_an_element
  "use of deleted function .void foundation::core::sort_stably\\(ViewMut<T, Brand, Extent>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_sort_stably_float_less
  "use of deleted function .void foundation::core::sort_stably\\(ViewMut<T, Brand, Extent>, "
  "a less function of floats with < puts a NaN in no order")
foundation_neg_compile_test(neg_core_sort_search_float_less
  "use of deleted function .void foundation::core::find_lower_bound\\(View<T, Extent>, "
  "a less function of floats with < puts a NaN in no order")
foundation_neg_compile_test(neg_core_reduce_value_borrows_an_operand
  "no matching function for call to .reduce_by_tree\\("
  "required for the satisfaction of .BorrowsNoPart<T, T>")
foundation_neg_compile_test(neg_core_reduce_combine_keeps_an_operand
  "use of deleted function .void foundation::core::reduce_by_tree\\(View<T, Extent>, Combine\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_reduce_segments_combine_keeps_an_operand
  "use of deleted function .void foundation::core::reduce_segments_by_tree\\(View<const T>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_reduce_grains_combine_keeps_an_operand
  "use of deleted function .void foundation::core::reduce_grains_by_tree\\(GrainRange<foundation::core::GrainInputs::Run, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_tree_plan_combine_keeps_an_operand
  "use of deleted function .void foundation::core::evaluate_tree_plan\\(View<const TreeStep>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_scan_inclusive_combine_keeps_an_operand
  "use of deleted function .void foundation::core::scan_inclusive\\(View<const T>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_scan_exclusive_combine_keeps_an_operand
  "use of deleted function .void foundation::core::scan_exclusive\\(View<const T>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_scan_inclusive_grains_combine_keeps_an_operand
  "use of deleted function .void foundation::core::scan_inclusive_grains\\(GrainRange<foundation::core::GrainInputs::RunAndCarries, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_scan_exclusive_grains_combine_keeps_an_operand
  "use of deleted function .void foundation::core::scan_exclusive_grains\\(GrainRange<foundation::core::GrainInputs::RunAndCarries, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_scan_plan_combine_keeps_an_operand
  "use of deleted function .void foundation::core::evaluate_scan_plan\\(View<const TreeStep>, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_walk_chain_step_keeps_a_link
  "use of deleted function .void foundation::core::walk_chain\\(Option<T>, Step\\)"
  "a body of a frame door stores no borrow outside the frame")
# A combine whose call is not const can change its next call, and a tree and a scan
# state no sequence of the calls.
foundation_neg_compile_test(neg_core_reduce_combine_counts_its_calls
  "use of deleted function .void foundation::core::reduce_by_tree\\(View<T, Extent>, Combine\\)"
  "the call of the combine is not const, so a call can change the next one")
foundation_neg_compile_test(neg_core_reduce_combine_writes_in_its_noexcept_call
  "use of deleted function .void foundation::core::reduce_by_tree\\(View<T, Extent>, Combine\\)"
  "make the noexcept call operator const")
foundation_neg_compile_test(neg_core_scan_combine_draws_a_number
  "use of deleted function .void foundation::core::scan_inclusive\\(View<const T>, ViewMut<T, Brand, Extent>, Combine\\)"
  "the call of the combine is not const, so a call can change the next one")
# A door that lends a part of a sum, find_if and the strided walk refuse a body
# that can store a borrow of what they lend outside the door, and the store
# twin of each door gives the reason (LentArmStoresNoBorrow of
# foundation/core/Choice.h, StoresNoBorrowOutside of
# foundation/core/CaptureStore.h).  The gate tests a generic arm with a
# substitution of the part, so an arm of the form auto&& that refuses an
# rvalue stops the build with its own error.
foundation_neg_compile_test(neg_core_option_match_arm_writes_through_a_ref
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_option_is_some_and_keeps_a_ref
  "use of deleted function .void foundation::core::Option<T>::is_some_and\\(Holds&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_option_is_none_or_keeps_a_ref
  "use of deleted function .void foundation::core::Option<T>::is_none_or\\(Holds&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_result_match_arm_keeps_a_ref
  "use of deleted function .void foundation::core::Result<T, E>::match\\(OnOk&&, OnErr&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_result_is_ok_and_keeps_a_ref
  "use of deleted function .void foundation::core::Result<T, E>::is_ok_and\\(Holds&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_result_is_err_and_keeps_a_ref
  "use of deleted function .void foundation::core::Result<T, E>::is_err_and\\(Holds&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_one_of_match_arm_keeps_a_ref
  "use of deleted function .void foundation::core::OneOf<Ts>::match\\(Arms&& \\.\\.\\.\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_link_is_some_and_keeps_a_ref
  "use of deleted function .void foundation::core::Link<T, Brand>::is_some_and\\(Holds&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_link_is_some_and_linear_capture
  "use of deleted function .void foundation::core::Link<T, Brand>::is_some_and\\(Holds&&\\) const"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_link_match_arm_keeps_a_ref
  "use of deleted function .void foundation::core::Link<T, Brand>::match\\(OnSome&&, OnNone&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_find_if_keeps_an_element
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "a body of a frame door stores no borrow outside the frame")
# The store check trusts the mark keeps_own_borrows of foundation/core/TypeParts.h
# only in a class of the base, so a marked class outside the base with a View in
# it is a borrow slot.
foundation_neg_compile_test(neg_core_store_mark_outside_the_base
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "a body of a frame door stores no borrow outside the frame")
# The read of refers_static{} of foundation/Transfer.h checks each part of a
# class of the base that states it: a constexpr constructor of a pointer, a
# constructor of a class that fails the rule, a constructor with a key that
# each caller builds, a public pointer and a member function that keeps a
# pointer can each give the class a pointer of the run time.
foundation_neg_compile_test(neg_core_static_storage_constructor_takes_a_pointer
  "static assertion failed: transfer: a class states refers_static\\{\\}, so each pointer that it holds names static storage"
  "static assertion failed: foundation::core::static_storage_probe::LooseText"
  "static assertion failed: constexpr foundation::core::static_storage_probe::LooseText::LooseText\\(const char\\*\\)")
foundation_neg_compile_test(neg_core_static_storage_constructor_takes_an_open_class
  "static assertion failed: transfer: a class states refers_static\\{\\}, so each pointer that it holds names static storage"
  "static assertion failed: foundation::core::static_storage_probe::TextOfALooseSite"
  "static assertion failed: constexpr foundation::core::static_storage_probe::TextOfALooseSite::TextOfALooseSite\\(const foundation::core::static_storage_probe::LooseSite&\\)")
foundation_neg_compile_test(neg_core_static_storage_key_has_a_public_maker
  "static assertion failed: transfer: a class states refers_static\\{\\}, so each pointer that it holds names static storage"
  "static assertion failed: foundation::core::static_storage_probe::KeyedText"
  "static assertion failed: constexpr foundation::core::static_storage_probe::KeyedText::KeyedText\\(const char\\*, const foundation::core::static_storage_probe::OpenTextKey<")
foundation_neg_compile_test(neg_core_static_storage_public_pointer
  "static assertion failed: transfer: a class states refers_static\\{\\}, so each pointer that it holds names static storage"
  "static assertion failed: foundation::core::static_storage_probe::PublicText"
  "static assertion failed: foundation::core::static_storage_probe::PublicText::first")
foundation_neg_compile_test(neg_core_static_storage_member_keeps_a_pointer
  "static assertion failed: transfer: a class states refers_static\\{\\}, so each pointer that it holds names static storage"
  "static assertion failed: foundation::core::static_storage_probe::KeepingText"
  "static assertion failed: constexpr void foundation::core::static_storage_probe::KeepingText::keep\\(const char\\*\\)")
# The store check trusts the mark synchronized_by_proof of
# foundation/core/TypeParts.h after its check, which refuses a door, a const
# door, a constructor, a door of a base, a door of a nested class, a copy or a
# door template that can keep a borrow that its caller gives, a door that takes
# an erased target, a result that reaches a borrow slot, a public member, a
# class with no synchronized{}, also a plain one, and a nested class deeper
# than the check reads.
foundation_neg_compile_test(neg_core_proof_mark_door_keeps_a_given_borrow
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_door_keeps_a_given_borrow_types::Stash"
  "static assertion failed: void neg_core_proof_mark_door_keeps_a_given_borrow_types::Stash::keep\\(Key&, foundation::core::View<long int>\\)"
  "static assertion failed: <parameter view of void neg_core_proof_mark_door_keeps_a_given_borrow_types::Stash::keep")
foundation_neg_compile_test(neg_core_proof_mark_door_takes_an_erased_target
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_door_takes_an_erased_target_types::Stash"
  "static assertion failed: void neg_core_proof_mark_door_takes_an_erased_target_types::Stash::note\\(Key&, foundation::core::TextView\\)"
  "static assertion failed: <parameter text of void neg_core_proof_mark_door_takes_an_erased_target_types::Stash::note")
foundation_neg_compile_test(neg_core_proof_mark_constructor_keeps_a_borrow
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_constructor_keeps_a_borrow_types::Stash"
  "static assertion failed: neg_core_proof_mark_constructor_keeps_a_borrow_types::Stash::Stash\\(foundation::core::View<long int>\\)"
  "static assertion failed: <parameter view of neg_core_proof_mark_constructor_keeps_a_borrow_types::Stash::Stash")
foundation_neg_compile_test(neg_core_proof_mark_result_exposes_a_slot
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class gives a result that reaches a borrow slot in the writable region"
  "static assertion failed: neg_core_proof_mark_result_exposes_a_slot_types::Stash"
  "static assertion failed: foundation::core::Option<foundation::core::View<long int> >& neg_core_proof_mark_result_exposes_a_slot_types::Stash::held\\(Key&\\)")
foundation_neg_compile_test(neg_core_proof_mark_public_member
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a data member of the class or of a base is not private"
  "static assertion failed: neg_core_proof_mark_public_member_types::Stash"
  "static assertion failed: neg_core_proof_mark_public_member_types::Stash::limit")
foundation_neg_compile_test(neg_core_proof_mark_base_door
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_base_door_types::Stash"
  "static assertion failed: void neg_core_proof_mark_base_door_types::Hook::take\\(foundation::core::View<long int>\\)"
  "static assertion failed: <parameter view of void neg_core_proof_mark_base_door_types::Hook::take")
foundation_neg_compile_test(neg_core_proof_mark_body_door
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_body_door_types::Stash"
  "static assertion failed: template<class Body> void neg_core_proof_mark_body_door_types::Stash::visit\\(Key&, Body&&\\)"
  "static assertion failed: <parameter body of void neg_core_proof_mark_body_door_types::Stash::visit\\(Key&, Body&&\\) \\[with Body = foundation::transfer::detail::door_probe_body\\]>")
foundation_neg_compile_test(neg_core_proof_mark_without_synchronized
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and it states no synchronized\\{\\} of foundation/Transfer.h"
  "static assertion failed: neg_core_proof_mark_without_synchronized_types::Stash")
foundation_neg_compile_test(neg_core_proof_mark_copies
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_copies_types::Stash"
  "static assertion failed: constexpr neg_core_proof_mark_copies_types::Stash::Stash\\(const neg_core_proof_mark_copies_types::Stash&\\)"
  "static assertion failed: <unnamed parameter 1 of constexpr neg_core_proof_mark_copies_types::Stash::Stash")
foundation_neg_compile_test(neg_core_proof_mark_const_door
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_const_door_types::Stash"
  "static assertion failed: std::size_t neg_core_proof_mark_const_door_types::Stash::note\\(foundation::core::View<long int>\\) const"
  "static assertion failed: <parameter view of std::size_t neg_core_proof_mark_const_door_types::Stash::note")
foundation_neg_compile_test(neg_core_proof_mark_nested_door
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and a door of the class takes a parameter that gives storage of its caller"
  "static assertion failed: neg_core_proof_mark_nested_door_types::Stash"
  "static assertion failed: std::size_t neg_core_proof_mark_nested_door_types::Stash::Feeder::feed\\(foundation::core::View<long int>\\) const"
  "static assertion failed: <parameter view of std::size_t neg_core_proof_mark_nested_door_types::Stash::Feeder::feed")
foundation_neg_compile_test(neg_core_proof_mark_plain_without_synchronized
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and it states no synchronized\\{\\} of foundation/Transfer.h"
  "static assertion failed: neg_core_proof_mark_plain_without_synchronized_types::Counter")
foundation_neg_compile_test(neg_core_proof_mark_nested_too_deep
  "static assertion failed: the store check: a class states synchronized_by_proof\\{\\} of foundation/core/TypeParts.h, and the check cannot read one of its doors"
  "static assertion failed: neg_core_proof_mark_nested_too_deep_types::Stash"
  "static assertion failed: neg_core_proof_mark_nested_too_deep_types::Stash::First::Second::Third::Fourth::Fifth")
# The borrow walk reads an owner of the base by its type arguments, so a Box of
# a View of int borrows an int, and it trusts an owner mark only in the base,
# so a marked class with a View of int outside the base borrows one too.  The
# rvalue match of an Option of int refuses each as the result of an arm.
foundation_neg_compile_test(neg_core_match_gives_a_box_of_a_view
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&"
  "the result of the rvalue match borrows no part of the payload")
foundation_neg_compile_test(neg_core_owner_mark_outside_the_base
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&"
  "the result of the rvalue match borrows no part of the payload")
# The rvalue match admits a borrow of an object that it does not end, and it
# judges that object by its type: a reference of the type of a member of the
# payload, and a Ref of the type of the object that a Box in the payload owns,
# are each refused.
foundation_neg_compile_test(neg_core_match_gives_a_reference_into_the_payload
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) && \\[with OnSome = main\\(\\)::<lambda\\(into_payload::Reading\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; T = into_payload::Reading\\]."
  "the result of the rvalue match borrows no part of the payload, because the payload ends in the match")
foundation_neg_compile_test(neg_core_match_gives_a_ref_of_an_owned_object
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) && \\[with OnSome = main\\(\\)::<lambda\\(owned_object::Owned\\)>; OnNone = main\\(\\)::<lambda\\(\\)>; T = foundation::core::Box<owned_object::Length>\\]."
  "the result of the rvalue match borrows no part of the payload, because the payload ends in the match")
# The borrow walk cannot read a class that is not empty and that shows no base
# and no member, such as a class that holds only an unnamed bit-field.  It
# gives no answer for such a result of an arm: the walk engine stops the build
# and names the class.  The refused twin of the match binds after the stop.
foundation_neg_compile_test(neg_core_match_gives_an_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unshown_result::Unshown"
  "use of deleted function .void foundation::core::Option<T>::match\\(OnSome&&, OnNone&&\\) &&")
# A guard of a share holds the address of its pool, which it does not own, so
# the store check reads it as a borrow, and find_if refuses a body that
# captures by reference an Option of a guard.
foundation_neg_compile_test(neg_shared_permission_guard_kept_by_a_body
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "a body of a frame door stores no borrow outside the frame")
# Each door that lends a borrow to a body for the time of a call refuses a body
# that captures by reference an Option of a View, a slot that the caller reads
# after the call, and the store twin of the door gives the reason.
foundation_neg_compile_test(neg_core_branded_scope_keeps_a_view
  "use of deleted function .void foundation::core::mint_branded_scope\\(View<Element, Count>, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_strided_rows_keeps_a_view
  "use of deleted function .void foundation::core::mint_strided_rows\\(StridedViewMut<T, Rank, Brand>&, Body, const Inputs& \\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_simd_register_run_keeps_a_view
  "use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(foundation::core::View<First>, foundation::core::View<Second>, Body\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_lower_bound_key_keeps_a_view
  "use of deleted function .void foundation::core::find_lower_bound_by_key\\(View<T, Extent>, Key, Probe\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_bit_set_keys_keeps_a_view
  "use of deleted function .void foundation::core::BitSet<N, Key>::with_keys\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_heap_bit_set_keys_keeps_a_view
  "use of deleted function .void foundation::core::HeapBitSet<Tag, Place>::with_keys\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_seat_step_keeps_a_view
  "use of deleted function .void foundation::core::Seat<T>::step\\(Fn&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_for_each_field_keeps_a_view
  "use of deleted function .void foundation::core::for_each_field\\(const T&, Visit&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_for_each_base_keeps_a_view
  "use of deleted function .void foundation::core::for_each_base\\(const T&, Visit&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_os_for_each_entry_keeps_a_name
  "use of deleted function .void foundation::os::for_each_entry\\(foundation::core::IO, foundation::core::Block, foundation::core::Nondet, AbsoluteCText, Visitor&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# A door that calls its body many times refuses an rvalue that holds a View by value
# and whose call is not const, because a call could keep a View of its own local for the
# next one (RepeatGates of foundation/core/DoorGates.h).  The correct twin of each body
# stands in the check file of that header.
foundation_neg_compile_test(neg_core_find_if_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_find_if_union_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_find_if_two_templates_hide_which_call_runs
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_lower_bound_key_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::find_lower_bound_by_key\\(View<T, Extent>, Key, Probe\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_sort_stably_less_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::sort_stably\\(ViewMut<T, Brand, Extent>, "
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_sort_network_less_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::sort_by_network\\(ViewMut<T, Brand, "
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::for_each_chunk\\(ViewMut<T, Brand, Extent>&&, Body\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_view_mut_for_each_chunk_pair_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::for_each_chunk_pair\\(ViewMut<T, Brand, Extent>&&, View<U>, Body\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_simd_register_run_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(foundation::core::View<First>, foundation::core::View<Second>, Body\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_simd_register_run_mut_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(foundation::core::ViewMut<T, Brand, Extent>&&, foundation::core::View<U>, Body\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_slot_map_value_walk_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::SlotMap<T, Tag, Brand, Generation, Place>::for_each_value\\(Body&&\\) &"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_for_each_field_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::for_each_field\\(const T&, Visit&&\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_for_each_base_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::for_each_base\\(const T&, Visit&&\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_strided_walk_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::walk\\(Body&&, StridedView<First, Rank>, StridedView<Rest, Rank>\\.\\.\\.\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_strided_rows_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::mint_strided_rows\\(StridedViewMut<T, Rank, Brand>&, Body, const Inputs& \\.\\.\\.\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_fixed_list_drain_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::FixedList<T, N>::drain\\(Body&&\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_os_for_each_entry_keeps_a_name_for_its_next_call
  "use of deleted function .void foundation::os::for_each_entry\\(foundation::core::IO, foundation::core::Block, foundation::core::Nondet, AbsoluteCText, Visitor&&\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
# The functions with a const call own a memory with a mutable View.  map_list has no
# deleted twin for the store gate, so its failed constraint names the gate.
foundation_neg_compile_test(neg_core_walk_map_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::Walk<Stage>::map\\(Fn\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
foundation_neg_compile_test(neg_core_fixed_list_map_keeps_a_view_for_its_next_call
  "no matching function for call to .map_list\\("
  "required for the satisfaction of .RepeatGates<const Fn>")
foundation_neg_compile_test(neg_core_reduce_combine_keeps_a_view_for_its_next_call
  "use of deleted function .void foundation::core::reduce_by_tree\\(View<T, Extent>, Combine\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
# The streaming listing gives the order of the file system, so it takes the
# tag Nondet, and a call with only IO and Block finds no door.  The name of an
# entry joins only into a path whose capacity holds its bound.  The visit of a
# temporary sorted list gives no entry that borrows a list that ends.
foundation_neg_compile_test(neg_os_for_each_entry_without_nondet
  "no matching function for call to .for_each_entry\\("
  "neg_os_for_each_entry_without_nondet\\.cpp:16:")
foundation_neg_compile_test(neg_os_entry_name_join_too_small
  "no matching function for call to .join_absolute_path<64>\\(foundation::core::TextLiteral<5>, const foundation::os::EntryName&\\)."
  "neg_os_entry_name_join_too_small\\.cpp:19:")
# The check of the name of a caller gives an Option, so a text that the check
# refused is no name.
foundation_neg_compile_test(neg_os_entry_name_try_without_match
  "conversion from .foundation::core::Option<foundation::os::EntryName>. to non-scalar type .const foundation::os::EntryName. requested"
  "neg_os_entry_name_try_without_match\\.cpp:10:")
# The current directory has no name in a header, so no door reads a relative
# path from it.
foundation_neg_compile_test(neg_os_current_directory_has_no_name
  ".kAtCurrentDirectory. is not a member of .foundation::os."
  "neg_os_current_directory_has_no_name\\.cpp:13:")
foundation_neg_compile_test(neg_os_entry_list_of_a_temporary
  "use of deleted function .void foundation::os::EntryList::for_each\\(Visitor&&\\) const &&"
  "the entries borrow the list, and the full expression ends a temporary list")
# The body of a scoped read can store no borrow outside the call, so no
# reference to the reads outlives the close of the file.
foundation_neg_compile_test(neg_os_file_reads_keeps_the_reads
  "use of deleted function .void foundation::os::with_file_reads\\(foundation::core::IO, foundation::core::Block, AbsoluteCText, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# The file door takes the tags IO and Block, and only a context gives them.  A
# call with no tag finds no door, and a context whose row has no IO gives no
# tag IO.
foundation_neg_compile_test(neg_os_read_file_without_tags
  "no matching function for call to .read_file\\(const char \\[18\\], foundation::core::FixedText<64>&\\)."
  "foundation::os::read_file\\(foundation::core::IO, foundation::core::Block, AbsoluteCText, foundation::core::View<char>\\)")
foundation_neg_compile_test(neg_os_read_file_from_a_context_without_io
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::IO>\\(const \\{anonymous\\}::RecordCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >; E = foundation::effects::Effect::IO\\]")
foundation_neg_compile_test(neg_kernel_keeps_a_view
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_kernel_takes_a_box_by_value
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a kernel takes no owner and no class that holds one by value")
foundation_neg_compile_test(neg_kernel_takes_a_record_with_a_heap_array
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a kernel takes no owner and no class that holds one by value")
foundation_neg_compile_test(neg_computation_map_keeps_a_view
  "use of deleted function .void foundation::effects::Computation<R, T>::map\\(F&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_computation_then_keeps_a_view
  "use of deleted function .void foundation::effects::Computation<R, T>::then\\(F&&\\) &&"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_strided_walk_keeps_an_element
  "use of deleted function .void foundation::core::walk\\(Body&&, StridedView<First, Rank>, StridedView<Rest, Rank>\\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_match_generic_arm_refuses_an_rvalue
  "neg_core_match_generic_arm_refuses_an_rvalue\\.cpp:[0-9]+:[0-9]+: error: static assertion failed"
  "the arm refuses an rvalue")
foundation_neg_compile_test(neg_core_seat_step_linear_capture
  "use of deleted function .void foundation::core::Seat<T>::step\\(Fn&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_for_each_field_linear_capture
  "use of deleted function .void foundation::core::for_each_field\\(const T&, Visit&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_bitset_keys_linear_capture
  "use of deleted function .void foundation::core::BitSet<N, Key>::with_keys\\(Body&&\\) const &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_heap_array_with_linear_capture
  "use of deleted function .void foundation::core::mint_heap_array_with\\(Marker, HeapCount<T, Align>, Init\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_write_each_linear_op
  "use of deleted function .void foundation::core::write_each\\(ViewMut<T, Brand, Extent>, Op, "
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_computation_map_linear_capture
  "use of deleted function .void foundation::effects::Computation<R, T>::map\\(F&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_os_result_of_restarted_linear_capture
  "use of deleted function .void foundation::os::result_of_restarted\\(Call\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_simd_vec_generator_linear_capture
  "use of deleted function .foundation::simd::[a-z0-9_]+::vec<ElementType, Lanes>::vec\\(Generator&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
# An address proves no count and no alignment of the lanes at it, so the forms over an
# address take the tag of the base.
foundation_neg_compile_test(neg_simd_load_of_an_address
  "use of deleted function .void foundation::simd::[a-z0-9_]+::load\\(const typename V::value_type\\*\\)"
  "no type proves that a run holds the lanes at an address")
foundation_neg_compile_test(neg_simd_aligned_load_of_an_address
  "use of deleted function .void foundation::simd::[a-z0-9_]+::load_aligned\\(const typename V::value_type\\*\\)"
  "or that the address has the alignment of a register")
# The register runs of the run of a frame take its ViewMut by move, so each
# run has one writer.  The runs of a named ViewMut and of a const one do not
# compile.
foundation_neg_compile_test(neg_simd_register_run_of_named
  "neg_simd_register_run_of_named\\.cpp:17:[0-9]+: error: use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(foundation::core::ViewMut<T, Brand, Extent>&, foundation::core::View<U>, Body\\)"
  "the runs take the ViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_simd_register_run_of_const
  "neg_simd_register_run_of_const\\.cpp:16:[0-9]+: error: use of deleted function .void foundation::simd::[a-z0-9_]+::for_each_register_run\\(const foundation::core::ViewMut<T, Brand, Extent>&, foundation::core::View<U>, Body\\)"
  "a const ViewMut writes nothing, so it gives no writer of a run")

# The types of a strided view refuse each misuse that they can see: an axis
# past a static rank, a write through a broadcast, a broadcast to fewer axes,
# a count of coordinates other than the rank, a walk over two rank
# parameters, the sizes of a temporary view, and a dynamic rank as a static
# rank.
foundation_neg_compile_test(neg_core_strided_axis_past_rank
  "no matching function for call to .foundation::core::StridedView<const int, 2>::transpose\\(foundation::core::StaticIndex<0>, foundation::core::StaticIndex<2>\\) const."
  "no known conversion for argument 2 from .foundation::core::StaticIndex<2>. to .foundation::core::StridedView<const int, 2>::Axis.")
foundation_neg_compile_test(neg_core_strided_broadcast_writes
  "no matching function for call to .walk\\(main\\(\\)::<lambda\\(int&\\)>, const foundation::core::StridedView<const int, 2>&\\)."
  "binding reference of type .int&. to .const int. discards qualifiers")
foundation_neg_compile_test(neg_core_strided_broadcast_below_rank
  "no matching function for call to .foundation::core::StridedView<const int, 2>::broadcast_to\\(foundation::core::View<const long unsigned int, 1>\\) const."
  "no operand of the disjunction is satisfied")
foundation_neg_compile_test(neg_core_strided_index_count
  "no matching function for call to .foundation::core::BrandedStridedView<const int, 2, foundation::core::<lambda\\(\\)> >::index\\(std::size_t, std::size_t, std::size_t\\)."
  "the expression .sizeof \\.\\.\\. \\(Coordinates \\.\\.\\.\\) == Rank \\[with Coordinates = \\{long unsigned int, long unsigned int, long unsigned int\\}; Rank = 2\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_strided_walk_mixed_ranks
  "no matching function for call to .walk\\(main\\(\\)::<lambda\\(const int&, const int&\\)>, const foundation::core::StridedView<const int, 2>&, const foundation::core::StridedView<const int, 18446744073709551615>&\\)."
  "deduced conflicting values for non-type parameter .Rank. \\(.2. and .18446744073709551615.\\)")
foundation_neg_compile_test(neg_core_strided_sizes_of_temporary
  "use of deleted function .void foundation::core::StridedView<T, Rank>::sizes\\(\\) const && \\[with T = const int; long unsigned int Rank = 2\\]."
  "the sizes of a temporary view dangle at the end of the full expression")
foundation_neg_compile_test(neg_core_strided_dynamic_to_static
  "conversion from .StridedView<\\[\\.\\.\\.\\],18446744073709551615>."
  "to non-scalar type .StridedView<\\[\\.\\.\\.\\],2>. requested")
# A strided view and a unique strided view of raw parts check nothing, so no
# unit of the base reaches their constructors through a key: only the mints
# and the operations of a view make one.
foundation_neg_compile_test(neg_core_strided_view_forged_through_key
  ".foundation::core::detail::StridedDoor. has not been declared"
  "no matching function for call to .foundation::core::StridedView<int, 1>::StridedView\\(<brace-enclosed initializer list>\\).")
foundation_neg_compile_test(neg_core_strided_view_mut_forged_through_key
  ".foundation::core::detail::StridedDoor. has not been declared"
  "no matching function for call to .foundation::core::StridedViewMut<int, 2, forge::brand>::StridedViewMut\\(<brace-enclosed initializer list>\\).")

# The door of a unique strided view takes only the ViewMut of a frame, and a
# unique view does not copy.
foundation_neg_compile_test(neg_core_strided_view_mut_of_view
  "no matching function for call to .mint_strided_view_mut\\(foundation::core::View<const int, 6>"
  ".foundation::core::View<const int, 6>. is not derived from .foundation::core::ViewMut<T, Brand, Extent>.")
foundation_neg_compile_test(neg_core_strided_view_mut_copies
  "use of deleted function"
  "a StridedViewMut is the one writer of its elements: a copy would be a second writer")

# The plain view of a unique strided view reads, so no copy of it writes.  The
# walk and the scope of a unique view borrow a named unique view that is not
# const, and the body of the scope gives no plain view that writes.
foundation_neg_compile_test(neg_core_strided_view_mut_view_writes
  "conversion from .StridedView<const int,\\[\\.\\.\\.\\]>. to non-scalar type .StridedView<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_strided_view_mut_view_writes\\.cpp:20:[0-9]+: error:")
foundation_neg_compile_test(neg_core_strided_walk_const_unique
  "use of deleted function .void foundation::core::walk\\(Body&&, const StridedViewMut<First, Rank, Brand>&, StridedView<Rest, Rank>\\.\\.\\.\\)"
  "a const StridedViewMut writes nothing, so it gives no writer to the walk: walk its view\\(\\) to read")
foundation_neg_compile_test(neg_core_strided_walk_moved_unique
  "use of deleted function .void foundation::core::walk\\(Body&&, StridedViewMut<First, Rank, Brand>&&, StridedView<Rest, Rank>\\.\\.\\.\\)"
  "the walk borrows a named StridedViewMut for the call: pass the view, not std::move\\(view\\)")
foundation_neg_compile_test(neg_core_strided_scope_const_unique
  "use of deleted function .void foundation::core::mint_strided_scope\\(const StridedViewMut<T, Rank, Brand>&, Body&&\\)"
  "a const StridedViewMut writes nothing, so it gives no writer to a scope: give its view\\(\\) to read")
foundation_neg_compile_test(neg_core_strided_scope_gives_writer
  "no matching function for call to .mint_strided_scope\\(foundation::core::StridedViewMut<int, 2, main\\(\\)::<lambda\\(\\)> >&, "
  "CanMintUniqueStridedScope<T, Rank, Body, Fresh>\\)\\) constexpr foundation::core::scope_result_t<Fresh, .*> foundation::core::mint_strided_scope\\(StridedViewMut<T, Rank, Brand>&, Body&&\\)")
# The plain view of a branded view reads, so a body that holds it writes
# nothing.  erase_brand consumes the one writer, so it refuses a named and a
# const unique view.
foundation_neg_compile_test(neg_core_strided_scope_view_writes_after
  "no matching function for call to .foundation::core::StridedView<int, 2>::StridedView\\(foundation::core::StridedView<const int, 2>\\)."
  "neg_core_strided_scope_view_writes_after\\.cpp:23:[0-9]+: error:")
# Each form of the scope refuses a body that captures by reference an Option of
# a view, a slot that the caller reads after the scope, and its store twin gives
# the reason.
foundation_neg_compile_test(neg_core_strided_scope_keeps_a_view
  "use of deleted function .void foundation::core::mint_strided_scope\\(StridedView<T, Rank>, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_strided_scope_mut_keeps_a_view
  "use of deleted function .void foundation::core::mint_strided_scope\\(StridedViewMut<T, Rank, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_strided_erase_brand_named
  "use of deleted function .void foundation::core::erase_brand\\(StridedViewMut<T, Rank, Brand>&\\)"
  "erase_brand consumes the one writer, and a named StridedViewMut stays with its holder: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_strided_erase_brand_const
  "use of deleted function .void foundation::core::erase_brand\\(const StridedViewMut<T, Rank, Brand>&\\)"
  "a const StridedViewMut writes nothing, so it gives no writer to erase_brand")
# split_at consumes the one writer of a unique view, so it refuses a named
# and a const unique view.
# A range of grains takes its output by move, an output of the elements of its
# run, a first grain of the type GrainId, and the carries of a scan in their
# role.
foundation_neg_compile_test(neg_core_grain_range_named_output
  "use of deleted function .void foundation::core::mint_grain_range\\("
  "a range of grains is the one writer of its output: pass the output with std::move")
foundation_neg_compile_test(neg_core_grain_range_other_element
  "no matching function for call to .mint_grain_range<2>\\("
  "GrainOutput")
# The checked segments take their output by move, an output of the elements of
# their run.
foundation_neg_compile_test(neg_core_checked_segments_named_output
  "use of deleted function .void foundation::core::mint_checked_segments\\("
  "the segments are the one writer of their output: pass the output with std::move")
foundation_neg_compile_test(neg_core_checked_segments_other_element
  "no matching function for call to .mint_checked_segments\\("
  "GrainOutput")
foundation_neg_compile_test(neg_core_product_grain_range_named_output
  "use of deleted function .void foundation::core::mint_product_grain_range\\("
  "a range of grains is the one writer of its output: pass the output with std::move")
foundation_neg_compile_test(neg_core_product_grain_range_raw_first
  "no matching function for call to .mint_product_grain_range<2>\\("
  "cannot convert .0. \\(type .std::size_t.* to type .foundation::core::GrainId.")
foundation_neg_compile_test(neg_core_scan_grain_range_named_output
  "use of deleted function .void foundation::core::mint_scan_grain_range\\("
  "a range of grains is the one writer of its output: pass the output with std::move")
foundation_neg_compile_test(neg_core_scan_grain_range_plain_carries
  "no matching function for call to .mint_scan_grain_range<2>\\("
  "is not derived from .foundation::core::Side<foundation::core::side::Carries, foundation::core::View<const T> >.")
# The scan in place takes the ViewMut by move, so the scan is the one writer of
# the run.  A named ViewMut and a const one do not compile.
foundation_neg_compile_test(neg_core_scan_in_place_named_run
  "use of deleted function .void foundation::core::(target_[a-z0-9]+::)?scan_exclusive_sums_in_place\\(foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "the scan in place takes the one writer of the run by move: pass std::move\\(run\\)")
foundation_neg_compile_test(neg_core_scan_in_place_const_run
  "use of deleted function .void foundation::core::(target_[a-z0-9]+::)?scan_exclusive_sums_in_place\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "a const ViewMut writes nothing, so it gives no writer to the scan in place")
foundation_neg_compile_test(neg_core_strided_split_named
  "use of deleted function .void foundation::core::split_at\\(StridedViewMut<T, Rank, Brand>&,"
  "a split takes the StridedViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_strided_split_const
  "use of deleted function .void foundation::core::split_at\\(const StridedViewMut<T, Rank, Brand>&,"
  "a const StridedViewMut writes nothing, so it gives no writer of a part")
# The reborrow of a unique view takes it by move, its body gives a result
# that holds no part of the lent view, and its body stores no part outside.
foundation_neg_compile_test(neg_core_strided_reborrow_named
  "use of deleted function .void foundation::core::reborrow\\(StridedViewMut<T, Rank, Brand>&, Body&&\\)"
  "a reborrow takes the StridedViewMut by move: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_strided_reborrow_const
  "use of deleted function .void foundation::core::reborrow\\(const StridedViewMut<T, Rank, Brand>&, Body&&\\)"
  "a const StridedViewMut writes nothing, so it gives no writer to a body")
foundation_neg_compile_test(neg_core_strided_reborrow_gives_part
  "use of deleted function .void foundation::core::reborrow\\(StridedViewMut<T, Rank, Brand>&&, Body&&\\)"
  "the result of a reborrow leaves the frame: give a value with no reference, no address and no brand of the frame")
foundation_neg_compile_test(neg_core_strided_reborrow_keeps_part
  "use of deleted function .void foundation::core::reborrow\\(StridedViewMut<T, Rank, Brand>&&, Body&&\\)"
  "a body of a reborrow reaches a StridedViewMut of the parent type that it can write")
# erase_brand of a ViewMut consumes the one writer of the run too, so it
# refuses a named and a const ViewMut.  The erased view takes no brand back,
# so it enters no door that names the brand of another run.
foundation_neg_compile_test(neg_core_view_mut_erased_takes_no_brand
  "conversion from .ViewMut<\\[\\.\\.\\.\\],foundation::brand::DefaultBrand,\\[\\.\\.\\.\\]>. to non-scalar type .ViewMut<\\[\\.\\.\\.\\],main\\(\\)::<lambda\\(\\)>,\\[\\.\\.\\.\\]>. requested"
  "neg_core_view_mut_erased_takes_no_brand\\.cpp:19:[0-9]+: error: conversion from")
foundation_neg_compile_test(neg_core_view_mut_erase_brand_named
  "use of deleted function .void foundation::core::erase_brand\\(ViewMut<T, Brand, Extent>&\\)"
  "erase_brand consumes the one writer, and a named ViewMut stays with its holder: pass std::move\\(view\\)")
foundation_neg_compile_test(neg_core_view_mut_erase_brand_const
  "use of deleted function .void foundation::core::erase_brand\\(const ViewMut<T, Brand, Extent>&\\)"
  "a const ViewMut writes nothing, so it gives no writer to erase_brand")

# The offset of a row in one view does not read another view, and the body
# of a walk of rows gives no value, so no index of the walk leaves it.
foundation_neg_compile_test(neg_core_rows_offset_of_other_view
  "cannot convert .RowOffset<RowViewBrand<\\[\\.\\.\\.\\],1>>. to .RowOffset<RowViewBrand<\\[\\.\\.\\.\\],0>>."
  "RowOffset<RowViewBrand<")
foundation_neg_compile_test(neg_core_rows_index_out_of_body
  "no matching function for call to .mint_strided_rows\\(foundation::core::StridedViewMut<float, 1, "
  "template argument deduction/substitution failed")

# The member nan_rule of a pointwise op has the type NanRule.
foundation_neg_compile_test(neg_core_side_swap
  "invalid initialization of reference of type .std::type_identity_t<foundation::core::Side<foundation::core::side::LeftFactor, foundation::core::StridedView<const float, 2> > >&."
  "from expression of type .foundation::core::Side<foundation::core::side::RightFactor, foundation::core::StridedView<const float, 2> >.")
foundation_neg_compile_test(neg_core_side_aggregate_init
  "converting to .foundation::core::Side<Count, int>. from initializer list would use explicit constructor"
  "foundation::core::Side<Tag, T>::Side\\(T\\) \\[with Tag = Count; T = int\\]")
foundation_neg_compile_test(neg_core_side_from_payload
  "could not convert .3. from .int. to .foundation::core::Side<Count, int>."
  "neg_core_side_from_payload.cpp")
foundation_neg_compile_test(neg_core_side_compare
  "no match for .operator==. \\(operand types are .const foundation::core::Side<Count, int>. and"
  "neg_core_side_compare.cpp")

# The doors of a class family take only a member class of a base whose
# statement holds, and the role of a build takes only a class of the family.
foundation_neg_compile_test(neg_core_class_family_door_of_no_family
  "no matching function for call to .try_member<.anonymous.::Derived>\\(.anonymous.::Plain&\\)."
  "the expression .states_class_family_v<Base> \\[with Base = <unnamed>::Plain\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_class_family_door_of_a_class_outside_the_statement
  "no matching function for call to .expect_member<.anonymous.::Stray>\\(.anonymous.::Shape&\\)."
  "names_member<Member> \\[with Base = <unnamed>::Shape; Member = <unnamed>::Stray\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_class_family_statement_outside_its_class
  "no matching function for call to .try_member<.anonymous.::Sum>\\(.anonymous.::Wrapper&\\)."
  "the expression .states_class_family_v<Base> \\[with Base = <unnamed>::Wrapper\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_class_family_role_of_a_class_outside_the_statement
  "no matching function for call to .mint_family_role<.anonymous.::Shape>\\(const foundation::core::ArenaBuildKey<.anonymous.::Family, .anonymous.::Stray>&\\)."
  "required for the satisfaction of .FamilyRoleKey<Member, Base, Refused ...>. \\[with Member = <unnamed>::Stray; Base = <unnamed>::Shape")
foundation_neg_compile_test(neg_core_class_family_role_of_a_base_with_no_family
  "no matching function for call to .mint_family_role<.anonymous.::Plain>\\(const foundation::core::ArenaBuildKey<.anonymous.::Family, .anonymous.::Derived>&\\)."
  "the expression .states_class_family_v<Base> \\[with Base = <unnamed>::Plain\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_pointwise_nan_rule_of_bool
  "cannot convert .const bool. to .foundation::core::NanRule. in return"
  "CanonicalNanOp<\\{anonymous\\}::Copy, float>")
foundation_neg_compile_test(neg_core_pointwise_op_is_linear
  "use of deleted function .void foundation::core::.*write_pointwise\\("
  "the body holds a linear value by value, and the door calls it with no consume")

# An append into or a view of a temporary list is refused, and a list of a
# linear element has no clear().
foundation_neg_compile_test(neg_core_fixed_list_append_to_temporary
  "use of deleted function .void foundation::core::FixedList<T, N>::append\\(T\\) && \\[with T = int; long unsigned int N = 4\\]."
  "an append into a temporary FixedList puts a value into an object that the full expression ends")
# A list lends no written element in place: append gives an index, and the
# loop, view() and get() give const elements.  set, update and drain refuse an
# element that they would drop or that does not copy, and drain takes the list
# by move.
foundation_neg_compile_test(neg_core_fixed_list_append_gives_no_reference
  "neg_core_fixed_list_append_gives_no_reference\\.cpp:[0-9]+:[0-9]+: error"
  "no match for .operator\\*. .operand type is .foundation::core::Index<2>.")
foundation_neg_compile_test(neg_core_fixed_list_written_in_loop
  "neg_core_fixed_list_written_in_loop\\.cpp:[0-9]+:[0-9]+: error"
  "binding reference of type .foundation::core::HeapArray<int>&. to .const foundation::core::HeapArray<int>. discards qualifiers")
foundation_neg_compile_test(neg_core_fixed_list_written_through_view
  "neg_core_fixed_list_written_through_view\\.cpp:[0-9]+:[0-9]+: error"
  "assignment of read-only location")
foundation_neg_compile_test(neg_core_fixed_list_written_through_get
  "neg_core_fixed_list_written_through_get\\.cpp:[0-9]+:[0-9]+: error: no match for .operator=."
  "operand types are .const foundation::core::HeapArray<int>. and .foundation::core::HeapArray<int>.")
foundation_neg_compile_test(neg_core_fixed_list_set_linear
  "no matching function for call to .foundation::core::FixedList<.anonymous.::End, 2>::set\\("
  "DroppablePayload")
foundation_neg_compile_test(neg_core_fixed_list_update_move_only
  "use of deleted function .void foundation::core::FixedList<T, N>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "update gives the body a copy of the element and assigns the copy back")
# The drain gives each element from the list that the door holds and ends.  It
# refuses a body that takes the element by reference and captures by reference
# an Option of a View, and the store twin gives the reason.
foundation_neg_compile_test(neg_core_fixed_list_drain_keeps_an_element
  "use of deleted function .void foundation::core::FixedList<T, N>::drain\\(Body&&\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# move_to_back_if gives a Ref of a const element into the list: a temporary
# list is refused, and a write through the Ref does not compile.
foundation_neg_compile_test(neg_core_fixed_list_move_to_back_of_temporary
  "use of deleted function .*move_to_back_if"
  "a Ref into a temporary FixedList dangles at the end of the full expression")
foundation_neg_compile_test(neg_core_fixed_list_move_to_back_writes
  "assignment of read-only location"
  "neg_core_fixed_list_move_to_back_writes\\.cpp:11:")
# map_list takes the list by move, and try_map_list takes a function that
# gives a Result.
foundation_neg_compile_test(neg_core_fixed_list_map_of_named_list
  "use of deleted function .*map_list"
  "map_list takes the list by move, so fn reaches no element of it through a different name")
# map_list_copies takes a named list whose elements copy as their bytes, and a
# function that cannot change that list.
foundation_neg_compile_test(neg_core_fixed_list_map_copies_of_an_owner
  "use of deleted function .*map_list_copies"
  "map_list_copies gives fn a copy of each element, so the element copies as its bytes")
foundation_neg_compile_test(neg_core_fixed_list_map_copies_writes_the_list
  "use of deleted function .*map_list_copies"
  "fn of map_list_copies reaches a list of the type of the source for a write")
foundation_neg_compile_test(neg_core_fixed_list_try_map_without_result
  "no matching function for call to .try_map_list"
  "neg_core_fixed_list_try_map_without_result\\.cpp:10:")
# widen_list refuses a capacity below the capacity of the list, and it takes
# the list by move.
foundation_neg_compile_test(neg_core_fixed_list_widen_to_smaller
  "use of deleted function .*widen_list"
  "a smaller capacity can hold fewer elements than the list")
foundation_neg_compile_test(neg_core_fixed_list_widen_of_named_list
  "use of deleted function .*widen_list"
  "widen_list takes the list by move, as map_list does")
# fill_list takes a function that gives an Option for each position.
foundation_neg_compile_test(neg_core_fixed_list_fill_without_option
  "use of deleted function .*fill_list"
  "fill_list takes a function that gives an Option for each position of the list")
foundation_neg_compile_test(neg_core_fixed_list_update_without_assignment
  "use of deleted function .void foundation::core::FixedList<T, N>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "update gives the body a copy of the element and assigns the copy back")
foundation_neg_compile_test(neg_core_fixed_list_update_gives_reference
  "no matching function for call to .foundation::core::FixedList<int, 2>::update\\("
  "BorrowsOnlyFromCalls")
foundation_neg_compile_test(neg_core_fixed_list_nested_update
  "use of deleted function .constexpr void foundation::core::admit_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
foundation_neg_compile_test(neg_core_fixed_list_drain_of_named_list
  "use of deleted function .void foundation::core::FixedList<T, N>::drain\\(Body&&\\) &"
  "drain gives each element away and ends the list: drain std::move\\(list\\)")
foundation_neg_compile_test(neg_core_fixed_list_drain_linear
  "no matching function for call to .foundation::core::FixedList<.anonymous.::End, 2>::drain\\("
  "DroppablePayload")
foundation_neg_compile_test(neg_core_fixed_list_clear_of_linear
  "no matching function for call to .foundation::core::FixedList<Token, 2>::clear\\(\\)."
  "required for the satisfaction of .DroppablePayload<T>. \\[with T = Token\\]")
foundation_neg_compile_test(neg_core_fixed_list_view_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::view\\(this const Owner&&\\) .with Owner = foundation::core::FixedList<int, 4>."
  "a view of a temporary owner points into elements that the full expression ends: name the owner first")

# Region.h defines the body of get of a View, so a unit that includes only
# Region.h cannot give it a body of its own.
foundation_neg_compile_test(neg_core_view_get_forged_body
  "redefinition of .static constexpr auto foundation::core::RegionRefDoor::element_at_\\(T\\*, std::size_t, std::size_t\\)."
  "previously declared here")
foundation_neg_compile_test(neg_core_fixed_array_get_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::get\\(this const Owner&&, std::size_t\\) requires .* .with Owner = foundation::core::FixedArray<int, 4>."
  "an element of a temporary owner dangles at the end of the full expression: name the owner first")
foundation_neg_compile_test(neg_core_heap_array_without_allocation_marker
  "no matching function for call to .mint_heap_array\\(foundation::effects::cap::IO, foundation::core::HeapCount<int>, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_array_fill_not_copyable
  "no matching function for call to .mint_heap_array\\(foundation::core::Alloc, foundation::core::HeapCount<MoveOnly>, const MoveOnly&\\)."
  "the expression .is_nothrow_copy_constructible_v<T> \\[with T = MoveOnly\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_array_alignment_not_power
  "no matching function for call to .mint_heap_array<int, 12>\\(foundation::core::Alloc, foundation::core::HeapCount<int>, int\\)."
  "the expression .\\(Align & Align - 1\\) == 0 \\[with Align = 12\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_array_copied
  "use of deleted function .foundation::core::HeapArray<T, Place, Align>::HeapArray\\(const foundation::core::HeapArray<T, Place, Align>&\\) \\[with T = int; Place = foundation::core::Alloc; long unsigned int Align = 4\\]."
  "a HeapArray owns its storage alone: a copy would free the storage two times")
foundation_neg_compile_test(neg_core_heap_array_view_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::view\\(this const Owner&&\\) .with Owner = foundation::core::HeapArray<int, foundation::core::Alloc, 4>."
  "a view of a temporary owner points into elements that the full expression ends: name the owner first")
# The element door of a HeapArray calls its arm through the arm gate call_arm,
# so an arm that reaches a writer of the array, such as a second door of the
# same array, meets its deleted twin.
foundation_neg_compile_test(neg_core_heap_array_nested_element_door
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# A HeapArray lends a plain element in place to no body, so a body that
# replaces the array through a captured Ref of it, or that opens the door of
# the array again and replaces the element, does not compile.
foundation_neg_compile_test(neg_core_heap_array_plain_element_written_in_place
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a HeapArray lends an element that an arm writes in place only when two threads can write the element")
foundation_neg_compile_test(neg_core_heap_array_owner_element_written_in_place
  "use of deleted function .void foundation::core::HeapArray<T, Place, Align>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "T = foundation::core::HeapArray<long unsigned int>")
# view() of a HeapArray gives a View of the const elements, so two Views of
# one array write no element.
foundation_neg_compile_test(neg_core_heap_array_two_mutable_views
  "conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_heap_array_two_mutable_views\\.cpp:12:")
# The frame door takes a HeapArray by move, so a body that opens the door of
# the same named array gets the deleted twin of a named owner.
foundation_neg_compile_test(neg_core_heap_array_nested_frame_door
  "use of deleted function .void foundation::core::with_mut\\(Owner&&, Body&&\\) .with Owner = .*HeapArray<int>&"
  "with_mut takes the owner into its frame and gives it back: pass std::move\\(owner\\)")
# A FixedHeapArray takes the gates of a HeapArray at its mint, and it does not
# move.  view() gives its const elements, and its member frame door carries the
# annotation borrow_match.
foundation_neg_compile_test(neg_core_fixed_heap_array_without_allocation_marker
  "no matching function for call to .mint_fixed_heap_array<int, 4>\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_fixed_heap_array_alignment_not_power
  "no matching function for call to .mint_fixed_heap_array<int, 4, 12>\\(foundation::core::Alloc, int\\)."
  "the expression .\\(Align & Align - 1\\) == 0 \\[with Align = 12\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_fixed_heap_array_past_layout
  "no matching function for call to .mint_fixed_heap_array<uint64_t, \\(1 << 37\\)>\\(foundation::core::Alloc, uint64_t\\)."
  "the expression .N <= \\(kMostLayoutObjects<T, Align>\\) \\[with N = 137438953472; T = long unsigned int; Align = 8\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_fixed_heap_array_moved
  "use of deleted function .foundation::core::FixedHeapArray<T, N, Align, Place>::FixedHeapArray\\(foundation::core::FixedHeapArray<T, N, Align, Place>&&\\)"
  "a FixedHeapArray holds its storage from its mint to its end, so no door tests a null pointer")
foundation_neg_compile_test(neg_core_heap_pick_read_outside_its_file
  "attempt to use poisoned .CRUCIBLE_HEAP_ON_HEARTH."
  "neg_core_heap_pick_read_outside_its_file\\.cpp:9:")
foundation_neg_compile_test(neg_core_storage_inline_door_read_outside_its_header
  "attempt to use poisoned .CRUCIBLE_HEAP_DOOR_INLINE."
  "neg_core_storage_inline_door_read_outside_its_header\\.cpp:9:")
# A place of storage is a class of the base.  The storage door takes the facts of
# its own templates only, and the right of a place serves one call.
foundation_neg_compile_test(neg_core_storage_place_outside_the_base
  "no matching function for call to .mint_box<int>\\(neg_storage::OwnPlace, int\\)."
  "neg_core_storage_place_outside_the_base\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_core_storage_facts_of_an_owner
  "no matching function for call to .take_storage_<neg_storage::OwnFacts>"
  "neg_core_storage_facts_of_an_owner\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_core_storage_right_kept
  "constexpr foundation::core::detail::PlaceRight<Place>::PlaceRight\\(const foundation::core::detail::PlaceRight<Place>&\\) \\[with Place = foundation::core::Alloc\\]. is private within this context"
  "neg_core_storage_right_kept\\.cpp:[0-9]+:[0-9]+: error:")
# The core of the owners gives each block back.  An owner state shows a block of its
# own facts, it writes no release beside them, and no other code reaches a give.
foundation_neg_compile_test(neg_core_owner_state_with_two_ends
  "template constraint failure for .template<class State, class Owner>  requires \\(OwnerState<State>\\) && \\(OwnerOfTheBase<Owner>\\) class foundation::core::OwnerCore."
  "\\(NamesItsFacts<State>\\) != \\(ReleasesItself<State>\\) \\[with State = neg_storage::TwoEnds\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_owner_blocks_of_other_facts
  "no matching function for call to .foundation::core::detail::OwnerBlocks::release\\(neg_storage::OtherFacts\\)."
  "required for the satisfaction of .ShowsItsBlocks<State>. \\[with State = neg_storage::OtherFacts\\]")
foundation_neg_compile_test(neg_core_owner_blocks_not_shown
  "no matching function for call to .foundation::core::detail::OwnerBlocks::release\\(neg_storage::ShowsNoBlock\\)."
  "required for the satisfaction of .ShowsItsBlocks<State>. \\[with State = neg_storage::ShowsNoBlock\\]")
foundation_neg_compile_test(neg_core_owner_blocks_give_named
  "static void foundation::core::detail::OwnerBlocks::give_\\(foundation::core::detail::HeldBlock<Facts>\\) \\[with Facts = foundation::core::detail::BoundedCount<long unsigned int>\\]. is private within this context"
  "neg_core_owner_blocks_give_named\\.cpp:[0-9]+:[0-9]+: error:")
foundation_neg_compile_test(neg_core_fixed_heap_array_assigned
  "use of deleted function .foundation::core::FixedHeapArray<T, N, Align, Place>& foundation::core::FixedHeapArray<T, N, Align, Place>::operator=\\(foundation::core::FixedHeapArray<T, N, Align, Place>&&\\)"
  "a FixedHeapArray holds its storage from its mint to its end, so no door tests a null pointer")
foundation_neg_compile_test(neg_core_fixed_heap_array_two_mutable_views
  "conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_fixed_heap_array_two_mutable_views\\.cpp:12:")
foundation_neg_compile_test(neg_core_fixed_heap_array_nested_frame_door
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_mut\\(this Owner&, Body&&\\) .with Body = .*. Owner = foundation::core::FixedHeapArray<"
  "an array with no key opens no frame, because another name of the array could open a second frame")
foundation_neg_compile_test(neg_core_fixed_heap_array_element_written_with_no_key
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_element\\(this Owner&, foundation::core::Index<[A-Za-z]+>, Body&&\\) .with Body = .*. Owner = foundation::core::FixedHeapArray<"
  "an array with no key lends no element that a body writes, because another name of the array could lend")
foundation_neg_compile_test(neg_core_fixed_heap_array_update_ends_in_slot
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::update\\(this Owner&, foundation::core::Index<[A-Za-z]+>, Body&&\\) .with Body = .*. Owner = foundation::core::FixedHeapArray<"
  "update of an element with no nothrow assignment ends the element in its slot and starts the copy there")
# The statement names_data_bytes of a class of the base: the gate of an erased
# object (ReachesNoErasedObject of foundation/core/Frame.h) does not trust it
# on a class outside the base, and not on a class with a public member
# function that can give an object back.
foundation_neg_compile_test(neg_core_data_bytes_statement_outside_the_base
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a door of a keyed holder reaches an erased object")
foundation_neg_compile_test(neg_core_data_bytes_statement_gives_object_back
  "static assertion failed: the element of a keyed holder reaches an erased object"
  "Keyed\\.h:[0-9]+:[0-9]+: error")
# The holder template Keyed (foundation/core/Keyed.h) holds its owner and the
# one key of its frames.  A body of a door reaches no part of the holder: not
# the holder itself (to open a second frame, or to give it new storage), not
# the object that holds it through this, a second holder of the same class, an
# object that holds the holder, or the holder from a frame body or a none arm.
foundation_neg_compile_test(neg_core_keyed_body_opens_second_frame
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_body_replaces_its_storage
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_body_captures_this
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_body_captures_second_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_body_captures_holding_object
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A Box that holds a holder is an object that holds it: a body that captures
# the Box could end it while the frame is open.
foundation_neg_compile_test(neg_core_keyed_body_captures_its_box
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# No door of a holder gives a borrow of an element out of a call, and a holder
# takes only an element that it can drop.
foundation_neg_compile_test(neg_core_keyed_element_gives_a_borrow_out
  "no matching function for call to .foundation::core::Keyed<.*>::with_element\\("
  "required for the satisfaction of .KeyedElementBody<Body, typename Owner::element_type")
foundation_neg_compile_test(neg_core_keyed_linear_element
  "static assertion failed: a keyed holder ends the elements of its owner, so an element is droppable"
  "neg_core_keyed_linear_element\\.cpp:[0-9]+:[0-9]+:")
foundation_neg_compile_test(neg_core_keyed_arm_captures_its_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A body or an arm of an element door of a keyed holder that keeps a Ref of
# its element in a capture binds to the store twin of the door (StoringBody of
# foundation/core/DoorGates.h).
foundation_neg_compile_test(neg_core_keyed_masked_element_keeps_a_ref
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_keyed_heap_element_keeps_a_ref
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_keyed_fixed_element_keeps_a_ref
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
# An arm that reaches its holder and holds a linear value binds to the key
# twin alone: the linear twin states that each arm reaches no key.
foundation_neg_compile_test(neg_core_keyed_heap_linear_arm_reaches_its_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_frame_body_captures_its_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A holder mints its one key itself.  Its brand is no dispatch brand, the brand
# of its key and the key are private, and no door takes a key.
foundation_neg_compile_test(neg_core_keyed_brand_is_no_key_brand
  "static assertion failed: the brand of a keyed holder is a named class or the fresh brand of mint_keyed, and no dispatch brand"
  "Keyed\\.h:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_keyed_key_brand_private
  "TableBrand>::key_brand = struct foundation::core::HolderKey<.*>::brand. is private within this context"
  "neg_core_keyed_key_brand_private\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_keyed_key_private
  "TableBrand>::key_. is private within this context"
  "neg_core_keyed_key_private\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_keyed_door_takes_no_key
  "no matching function for call to .foundation::core::Keyed<foundation::core::MaskedArray<long unsigned int>, \\{anonymous\\}::TableBrand>::replace\\(foundation::core::LoanKey<\\{anonymous\\}::TableBrand>&"
  "candidate expects 1 argument, 2 provided")
# The gate of an erased object at each body door of a holder, and the check of
# its element.  Each of the four compiles without the gate, and its run writes
# into storage that the holder gave back.
foundation_neg_compile_test(neg_core_keyed_body_reaches_call_ref
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "A CallRef hides the captures of its callable, so give the door the callable itself")
foundation_neg_compile_test(neg_core_keyed_body_reaches_call_ref_parameter
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_masked\\(uint64_t, Body&&\\) &"
  "A CallRef hides the captures of its callable, so give the door the callable itself")
foundation_neg_compile_test(neg_core_keyed_arm_reaches_erased_address
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) &"
  "a body of a door of a keyed holder reaches an erased object")
foundation_neg_compile_test(neg_core_keyed_element_is_erased_address
  "static assertion failed: the element of a keyed holder reaches an erased object"
  "Keyed\\.h:[0-9]+:[0-9]+: error")
# A holder does not move and takes no assignment, get of a temporary holder
# gives no Ref, and a const holder opens no frame.
foundation_neg_compile_test(neg_core_keyed_moved
  "use of deleted function .foundation::core::Keyed<.*>::Keyed\\(foundation::core::Keyed<.*>&&\\)."
  "a holder does not move, so a body of a door finds no second holder of its storage")
foundation_neg_compile_test(neg_core_keyed_assigned
  "use of deleted function .foundation::core::Keyed<.*>& foundation::core::Keyed<.*>::operator=\\(foundation::core::Keyed<.*>&&\\)."
  "a holder does not move, so a body of a door finds no second holder of its storage")
foundation_neg_compile_test(neg_core_keyed_read_door_of_temporary
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_view\\(Body&&\\) &&"
  "a read door of a temporary keyed holder lends elements that the full expression ends")
foundation_neg_compile_test(neg_core_keyed_frame_of_const_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) const &"
  "a const keyed holder lends no writer of its elements")
# A holder has no door set.  Its value write is write, the verb of the table.
foundation_neg_compile_test(neg_core_keyed_has_no_value_door
  "WordsBrand>. has no member named .set."
  "neg_core_keyed_has_no_value_door\\.cpp:[0-9]+:[0-9]+: error")
# A holder of a FixedHeapArray has the doors of a holder of a FixedArray, with
# the same gates: the gate of the key at the element door and at the frame
# door, the gate of an erased object, and the linear twin.  The array has no
# default value, so the holder has no default constructor.
foundation_neg_compile_test(neg_core_keyed_fixed_heap_element_body_captures_its_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) & .with Body = main\\(\\)::<lambda\\(int&\\)>. Owner = foundation::core::FixedHeapArray<int, 4>"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_frame_body_captures_its_holder
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused = ... Body = main\\(\\)::<lambda\\(auto:[0-9]+\\)>. Fresh = main\\(\\)::<lambda\\(\\)>. Owner = foundation::core::FixedHeapArray<int, 4>"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_body_reaches_erased_address
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) & .with Body = main\\(\\)::<lambda\\(int&\\)>. Owner = foundation::core::FixedHeapArray<int, 4>"
  "a body of a door of a keyed holder reaches an erased object")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_body_holds_linear_value
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) & .with Body = main\\(\\)::<lambda\\(int&\\)>. Owner = foundation::core::FixedHeapArray<int, 4>"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_with_no_maker
  "no matching function for call to .foundation::core::Keyed<foundation::core::FixedHeapArray<int, 4>, \\{anonymous\\}::WordsBrand>::Keyed\\(\\)."
  "neg_core_keyed_fixed_heap_with_no_maker\\.cpp:18:[0-9]+: error")
# A View of a holder lives only in a body of its read door, and that body
# reaches no door of the holder.  So a View of the holder in a body of the
# element door or of the frame door does not compile, with no rule of the
# plugin.
foundation_neg_compile_test(neg_core_keyed_fixed_heap_element_reads_a_view
  "neg_core_keyed_fixed_heap_element_reads_a_view\\.cpp:23:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_view\\(Body&&\\) const &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_frame_reads_a_view
  "neg_core_keyed_fixed_heap_frame_reads_a_view\\.cpp:23:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_view\\(Body&&\\) const &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# The fixtures of mint_keyed (foundation/core/Keyed.h): a brand that the
# caller names, a maker that takes only the proof of a key brand, a maker that
# holds a linear value, and a move of the minted holder.
foundation_neg_compile_test(neg_core_mint_keyed_names_brand
  "no matching function for call to .mint_keyed<.anonymous.::HeldBrand>\\(const foundation::core::FixedArrayOwner<int, 4>&\\)."
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = .<unnamed>::HeldBrand.\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_mint_keyed_maker_gives_keyed_owner
  "no matching function for call to .mint_keyed\\(.anonymous.::KeyedArrayOwner\\)."
  "the expression .__is_nothrow_invocable\\(Callee, Arguments ...\\) \\[with Callee = const <unnamed>::KeyedArrayOwner&; Arguments = \\{foundation::core::MintedBrand<foundation::core::Unkeyed>\\}\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_mint_keyed_linear_maker
  "use of deleted function .void foundation::core::mint_keyed\\(const Make&, Arguments&& ...\\) \\[with Refused = \\{\\}; Make = TokenArrayOwner; Arguments = \\{\\}\\]."
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_mint_keyed_moved
  "use of deleted function .foundation::core::Keyed<foundation::core::FixedArray<int, 4>, foundation::core::<lambda\\(\\)> >::Keyed\\(foundation::core::Keyed<foundation::core::FixedArray<int, 4>, foundation::core::<lambda\\(\\)> >&&\\)."
  "a holder does not move, so a body of a door finds no second holder of its storage")
# Recursion shape of a local holder.  A function template calls itself from a
# body of a door of its holder and gives the holder to the inner call, which
# would open a second frame of it.  The gate of the key refuses each nested
# arm: the frame door and the element door, with a holder of a named brand and
# with a minted holder.
foundation_neg_compile_test(neg_core_keyed_recursion_nested_frame
  "neg_core_keyed_recursion_nested_frame\\.cpp:32:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_recursion_nested_element
  "neg_core_keyed_recursion_nested_element\\.cpp:29:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_mint_keyed_recursion_nested_frame
  "neg_core_mint_keyed_recursion_nested_frame\\.cpp:29:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_mint_keyed_recursion_nested_element
  "neg_core_mint_keyed_recursion_nested_element\\.cpp:29:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_element\\(index_type_, Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A mint call that depends on a template parameter gives each instance a class
# of a holder of its own, and a body of the outer frame still cannot give its
# own holder to the inner instance.  In a cycle of two function templates the
# second call of one of them cannot capture the holder of its first call in a
# body of its own holder: the two holders have one class.
foundation_neg_compile_test(neg_core_mint_keyed_dependent_nested_frame
  "neg_core_mint_keyed_dependent_nested_frame\\.cpp:21:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_mint_keyed_cycle_reaches_first_call
  "neg_core_mint_keyed_cycle_reaches_first_call\\.cpp:32:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A holder with static storage duration: a body of its door reaches it with no
# capture, and the kind loan-key-static refuses the object.  The holder holds
# the linear key of its frames, so the kind static-linear of the rule
# must-consume refuses it too.
foundation_neg_compile_test(neg_core_keyed_static_holder
  "neg_core_keyed_static_holder\\.cpp:14:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const, so a body with no capture reaches it: planted::g_holder"
  "neg_core_keyed_static_holder\\.cpp:14:[0-9]+: error"
  "neg_core_keyed_static_holder\\.cpp:14:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume: planted::g_holder")
# An object of static or thread storage duration that is or holds a linear
# value with no sum: a token at namespace scope, a static holder of a token, a
# thread_local token, a static Box of a token and a static closure that holds
# a token by value.  No path of a body consumes such a value, so the kind
# static-linear of the rule must-consume refuses each object.  The kind
# loan-key-static of the rule process-wide-state refuses the Box too.
foundation_neg_compile_test(neg_linear_static_token
  "neg_linear_static_token\\.cpp:14:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  ".anonymous namespace.::g_token .foundation::permissions::Permission<.anonymous.::StaticTag")
foundation_neg_compile_test(neg_linear_static_holder
  "neg_linear_static_holder\\.cpp:21:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  "main\\(\\)::holder ..anonymous.::Holder<foundation::permissions::Permission<.anonymous.::HolderTag")
foundation_neg_compile_test(neg_linear_thread_local_token
  "neg_linear_thread_local_token\\.cpp:16:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  "main\\(\\)::token .foundation::permissions::Permission<.anonymous.::ThreadTag")
foundation_neg_compile_test(neg_linear_static_box
  "neg_linear_static_box\\.cpp:24:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  "main\\(\\)::boxed .foundation::core::Box<foundation::permissions::Permission<.anonymous.::BoxTag"
  "neg_linear_static_box\\.cpp:24:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const, so a body with no capture reaches it: main\\(\\)::boxed")
foundation_neg_compile_test(neg_linear_static_closure
  "neg_linear_static_closure\\.cpp:16:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  "main\\(\\)::reader .main\\(\\)::<lambda\\(\\)>")
# A value read of a holder copies an element by its bytes, so an element with
# an end of its own has none.  The read door gives no View out: a body that
# gives its View back, and a body that writes it into a holder of Views, are
# refused by the type, with no rule of the plugin.
foundation_neg_compile_test(neg_core_keyed_read_of_an_element_that_ends_itself
  "neg_core_keyed_read_of_an_element_that_ends_itself\\.cpp:30:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::read\\(std::size_t\\) const"
  "a value read and a value write of a keyed holder copy an element by its bytes, and this element does not copy by its bytes")
foundation_neg_compile_test(neg_core_keyed_view_kept_past_take
  "neg_core_keyed_view_kept_past_take\\.cpp:22:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_view\\(Body&&\\) const &"
  "the body of the read door of a keyed holder takes the View of the const elements and throws nothing, and its result leaves the door")
foundation_neg_compile_test(neg_core_keyed_view_body_writes_its_view
  "neg_core_keyed_view_body_writes_its_view\\.cpp:27:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_view\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
# The routes of a keyed holder of a FixedArray or of a FixedHeapArray that no
# other fixture of a holder holds: a View kept past the frame, a result that
# names the brand of the frame, a body that holds a linear value or can throw,
# a Ref and a reference member that reach the holder, an erased address in a
# static object, and the makers and the mint that the gate of a holder refuses.
foundation_neg_compile_test(neg_core_keyed_frame_view_kept_past_its_frame
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_keyed_fixed_array_owner_no_default
  "no matching function for call to .mint_keyed\\(const foundation::core::FixedArrayOwner<.anonymous.::NoDefault, 4>&\\)."
  "is_nothrow_default_constructible_v<T>")
foundation_neg_compile_test(neg_core_keyed_frame_gives_brand
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "and it names no brand of the frame: give a plain value")
foundation_neg_compile_test(neg_core_keyed_frame_body_holds_linear_value
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
foundation_neg_compile_test(neg_core_keyed_frame_body_can_throw
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "the body of a frame door takes the ViewMut and throws nothing")
foundation_neg_compile_test(neg_core_keyed_body_reaches_holder_through_ref
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_body_reaches_holder_through_reference
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
foundation_neg_compile_test(neg_core_keyed_fixed_heap_owner_without_allocation
  "no matching function for call to .mint_keyed\\(const foundation::core::FixedHeapArrayOwner<int, 4, 4>&, foundation::effects::cap::IO, int\\)."
  "CanMintFixedHeapArray")
foundation_neg_compile_test(neg_core_mint_keyed_maker_with_state
  "no matching function for call to .mint_keyed\\(.anonymous.::FilledArrayOwner\\)."
  "the expression .is_empty_v<Make> \\[with Make = <unnamed>::FilledArrayOwner\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_ref_names_a_loan_key
  "static assertion failed: a Ref of a LoanKey would keep a borrow of the key past the frame that lent"
  "neg_core_ref_names_a_loan_key\\.cpp")
foundation_neg_compile_test(neg_core_keyed_erased_address_in_static_opens_second_frame
  "an object of static or thread storage duration holds a borrow that names no object of static storage: main\\(\\)::kept_reach"
  "neg_core_keyed_erased_address_in_static_opens_second_frame.cpp:[0-9]+:[0-9]+: error")
# Box, View, ViewMut and RefMut refuse a LoanKey of each brand as their
# element, so no body keeps a borrow of a key past the frame that lent it.
# neg_core_ref_names_a_loan_key holds the same fact of a Ref.
foreach(loan_key_borrow box view view_mut ref_mut)
  foundation_neg_compile_test(neg_core_${loan_key_borrow}_of_a_loan_key
    "static assertion failed: a [A-Za-z]+ of (a )?LoanKeys? would (keep a borrow of the keys?|carry the key) past the frame that lent"
    "neg_core_${loan_key_borrow}_of_a_loan_key\\.cpp")
endforeach()
# LoanKey takes only a key brand: Unkeyed names no owner, so a helper or a
# class with the brand of no key that names a key of it does not compile.  A
# spelling of the erased identity DefaultBrand is a site of the rule
# erased-brand already.
foreach(loan_key_fixture of_unkeyed in_a_class_of_no_key)
  foundation_neg_compile_test(neg_core_loan_key_${loan_key_fixture}
    "neg_core_loan_key_${loan_key_fixture}\\.cpp:11:[0-9]+: error: template constraint failure for .template<class Brand> +requires +IsKeyBrand<Brand> class foundation::core::LoanKey."
    "IsKeyBrand<Brand>")
endforeach()
foundation_neg_compile_test(neg_core_heap_array_mint_forged_body
  "no matching function for call to .foundation::core::HeapArray<int>::HeapArray\\(<brace-enclosed initializer list>\\)."
  "HeapArray\\(const foundation::core::detail::HeapArrayKey&, Fresh, const T&\\) requires  is_nothrow_copy_constructible_v<T>")
# Each of the four other mints of a HeapArray takes the allocation capability
# first.  mint_heap_array_with takes an init whose result is exactly the
# element, mint_heap_array_copy an element that copies, mint_heap_array_zeroed
# an element of which each bit pattern is a value, and
# mint_heap_array_written an element whose lifetime starts over its bytes.
# The WriteLease of the writer has no read.
foundation_neg_compile_test(neg_core_heap_array_with_without_allocation_marker
  "no matching function for call to .mint_heap_array_with<int>\\(foundation::effects::cap::IO, foundation::core::HeapCount<int>, main\\(\\)::<lambda\\(std::size_t\\)>\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_array_with_init_of_other_type
  "no matching function for call to .mint_heap_array_with<int>\\(foundation::core::Alloc, foundation::core::HeapCount<int>, main\\(\\)::<lambda\\(std::size_t\\)>\\)."
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = long int; _Up = int\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_array_copy_without_allocation_marker
  "no matching function for call to .mint_heap_array_copy<int>\\(foundation::effects::cap::IO, foundation::core::View<const int, 18446744073709551615>\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_array_copy_not_copyable
  "no matching function for call to .mint_heap_array_copy<MoveOnly>\\(foundation::core::Alloc, const foundation::core::View<const MoveOnly>&\\)."
  "the expression .is_nothrow_copy_constructible_v<T> \\[with T = MoveOnly\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_heap_array_zeroed_without_allocation_marker
  "no matching function for call to .mint_heap_array_zeroed<int>\\(foundation::effects::cap::IO, foundation::core::HeapCount<int>\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_array_zeroed_enumeration
  "no matching function for call to .mint_heap_array_zeroed<Mode>\\(foundation::core::Alloc, foundation::core::HeapCount<Mode>\\)."
  "required for the satisfaction of .BitValid<T>. \\[with T = Mode\\]")
foundation_neg_compile_test(neg_core_heap_array_written_without_allocation_marker
  "no matching function for call to .mint_heap_array_written<int>\\(foundation::effects::cap::IO, foundation::core::HeapCount<int>, main\\(\\)::<lambda\\(foundation::core::WriteLease<int>&\\)>\\)."
  "required for the satisfaction of .StoragePlace<Marker>. \\[with Marker = foundation::core::IO\\]")
foundation_neg_compile_test(neg_core_heap_array_written_proof_element
  "no matching function for call to .mint_heap_array_written<.anonymous.::HoldsToken>\\(foundation::core::Alloc, foundation::core::HeapCount<.anonymous.::HoldsToken>, .anonymous.::WritesNothing\\)."
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = <unnamed>::HoldsToken\\]")
foundation_neg_compile_test(neg_core_heap_array_written_read_before_write
  "neg_core_heap_array_written_read_before_write\\.cpp:14:[0-9]+: error: .class foundation::core::WriteLease<unsigned int>. has no member named .get."
  "has no member named .get.")
# The lease of the mint is a local of the mint, so the mint refuses a writer
# that captures by reference an Option of a View, and the store twin gives the
# reason.
foundation_neg_compile_test(neg_core_heap_array_written_keeps_a_view
  "use of deleted function .void foundation::core::mint_heap_array_written\\(Marker, HeapCount<T, Align>, Writer\\)"
  "a body of a frame door stores no borrow outside the frame")
foundation_neg_compile_test(neg_core_masked_array_copied
  "use of deleted function .foundation::core::MaskedArray<T, Place, Align>::MaskedArray\\(const foundation::core::MaskedArray<T, Place, Align>&\\) \\[with T = int; Place = foundation::core::Alloc; long unsigned int Align = 4\\]."
  "a MaskedArray owns its storage alone: a copy would free the storage two times")
foundation_neg_compile_test(neg_core_masked_array_element_not_default_constructible
  "no matching function for call to .mint_masked_array<NoDefault>\\(foundation::core::Alloc, foundation::core::MaskedCount\\)."
  "the expression .is_nothrow_default_constructible_v<T> \\[with T = NoDefault\\]. evaluated to .false.")
# The try form takes the element and the count of the plain mint.
foundation_neg_compile_test(neg_core_masked_array_try_element_not_default_constructible
  "no matching function for call to .try_mint_masked_array<NoDefault>\\(foundation::core::Alloc, foundation::core::MaskedCount\\)."
  "the expression .is_nothrow_default_constructible_v<T> \\[with T = NoDefault\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_masked_array_try_plain_count
  "use of deleted function .void foundation::core::try_mint_masked_array\\(Marker, ElementCount\\)"
  "check a count at its boundary with MaskedCount::check")
# view() of a MaskedArray gives a View of the const elements, so two Views of
# one array write no element.
foundation_neg_compile_test(neg_core_masked_array_two_mutable_views
  "conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "neg_core_masked_array_two_mutable_views\\.cpp:12:")
# The element door of a MaskedArray calls its body through the arm gate
# call_arm, so a body that reaches a writer of the array, such as a second door
# of the same array, meets its deleted twin.
foundation_neg_compile_test(neg_core_masked_array_nested_element_door
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# A MaskedArray lends a plain element in place to no body, so a body that
# opens the door of the table again and replaces the element does not
# compile.
foundation_neg_compile_test(neg_core_masked_array_owner_element_written_in_place
  "use of deleted function .void foundation::core::MaskedArray<T, Place, Align>::with_masked\\(uint64_t, Body&&\\) &"
  "a MaskedArray lends an element that a body writes in place only when two threads can write the element")
# The header instantiates the View of bytes of HexBytes, and with it the
# friend first_of_ of that View, which is no template.  GCC then names the
# refusal as a template-id that matches no template, in place of a function
# that is no template, so each pattern takes the two forms.
foundation_neg_compile_test(neg_core_view_first_of_specialized
  "int\\* foundation::core::first_of_\\(const detail::BaseLayerRead&, View<int>\\). (should have been declared inside .foundation::core.|does not match any template declaration)"
  "(.first_of_. is not a template function|template-id .first_of_<>. for .constexpr int\\* foundation::core::first_of_)")
# The tag of first_of_ has an explicit constructor, so an empty brace in its
# place does not compile, and each call names detail::BaseLayerRead.
foundation_neg_compile_test(neg_core_view_first_of_unnamed_tag
  "converting to .const foundation::core::detail::BaseLayerRead. from initializer list would use explicit constructor"
  "constexpr foundation::core::detail::BaseLayerRead::BaseLayerRead\\(\\). declared here")
# The key of an owner on the core comes only from the private run_key_() of
# OwnerCore, whose one friend is its Owner, a class of the base.  So a unit
# that is no Owner makes no View of raw parts: a unit that asks the core for
# the key, the two routes of the core of one argument, a thief outside the
# base that names itself as Owner, with its own state or with the state of a
# Box, and a thief that names the Box as Owner and takes the key or builds the
# core.
foundation_neg_compile_test(neg_core_owner_run_key_outside_owner
  "OwnerRunKey foundation::core::OwnerCore<State, Owner>::run_key_\\(\\) \\[with State = \\{anonymous\\}::LoneState; Owner = foundation::core::View<int>\\]. is private within this context"
  "declared private here")
foundation_neg_compile_test(neg_core_owner_core_derive_own_state
  "wrong number of template arguments \\(1, should be 2\\)"
  "OwnerCore")
foundation_neg_compile_test(neg_core_owner_core_deduced_state
  "wrong number of template arguments \\(1, should be 2\\)"
  "OwnerCore")
foundation_neg_compile_test(neg_core_owner_core_thief_names_itself
  "template constraint failure for .template<class State, class Owner>  requires \\(OwnerState<State>\\) && \\(OwnerOfTheBase<Owner>\\) class foundation::core::OwnerCore."
  "required for the satisfaction of .OwnerOfTheBase<Owner>. \\[with Owner = crucible::probe::Thief\\]")
foundation_neg_compile_test(neg_core_owner_core_thief_on_base_state
  "template constraint failure for .template<class State, class Owner>  requires \\(OwnerState<State>\\) && \\(OwnerOfTheBase<Owner>\\) class foundation::core::OwnerCore."
  "required for the satisfaction of .OwnerOfTheBase<Owner>. \\[with Owner = crucible::probe::Thief\\]")
foundation_neg_compile_test(neg_core_owner_core_thief_names_base_owner
  "OwnerRunKey foundation::core::OwnerCore<State, Owner>::run_key_\\(\\) \\[with State = foundation::core::detail::owner::BoxState<int, foundation::core::Alloc>; Owner = foundation::core::Box<int>\\]. is private within this context"
  "declared private here")
foundation_neg_compile_test(neg_core_owner_core_thief_builds_core
  "foundation::core::OwnerCore<State, Owner>::.*OwnerCore.*\\(\\) .*is private within this context"
  "Owner = foundation::core::Box<int>\\]")
# Each door of an owner above Region.h gives the raw constructors of a View
# only to its owner, so a unit of another group calls no member of the door.
foundation_neg_compile_test(neg_core_fixed_list_slots_door_forged
  "foundation::core::FixedListSlotsDoor::live_slots_\\(T\\*, std::size_t\\) \\[with T = int; std::size_t = long unsigned int\\]. is private within this context"
  "List\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_fixed_heap_array_count_door_forged
  "foundation::core::FixedHeapArrayCountDoor::held_run_\\(T\\*\\) \\[with long unsigned int N = 4; T = int\\]. is private within this context"
  "FixedHeapArray\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_run_set_layout_door_forged
  "foundation::core::RunSetLayoutDoor::held_run_\\(Element\\*, std::size_t\\) \\[with Element = int; std::size_t = long unsigned int\\]. is private within this context"
  "RunSet\\.h:[0-9]+:[0-9]+: note: declared private here")
# A RunSet lends no writing View of a run: two calls of view<I>() would give
# two writers of one element, and a copy of the set refers to the same run.
foundation_neg_compile_test(neg_core_run_set_two_writing_views
  "assignment of read-only location .second\\."
  "neg_core_run_set_two_writing_views\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_run_set_writing_view_taken
  "conversion from .View<const int,\\[...\\]>. to non-scalar type .View<int,\\[...\\]>. requested"
  "neg_core_run_set_writing_view_taken\\.cpp:[0-9]+:[0-9]+: error")
# A set of runs of an arena keeps only runs of that arena, so a record of the
# set names the owner of its arrays.
foundation_neg_compile_test(neg_core_arena_run_set_takes_a_view
  "use of deleted function .void foundation::core::ArenaRunSet<Count, Brand, Runs>::set\\(foundation::core::View<"
  "a View names no arena, and a set of an arena keeps only runs of that arena")
foundation_neg_compile_test(neg_core_arena_run_set_takes_a_run_of_another_arena
  "no matching function for call to .foundation::core::ArenaRunSet<short unsigned int, SetArena, foundation::core::RunOf<const int, 0> >::set<0>\\(foundation::core::ArenaRun<const int, OtherArena>&\\)"
  "neg_core_arena_run_set_takes_a_run_of_another_arena\\.cpp:[0-9]+:[0-9]+: error")
foundation_neg_compile_test(neg_core_tested_window_door_forged
  "foundation::core::TestedWindowDoor::started_run_\\(uint8_t\\*, foundation::ByteWindow\\) \\[with T = int; uint8_t = unsigned char\\]. is private within this context"
  "AlignedBytes\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_arena_array_door_forged
  "foundation::core::ArenaArrayDoor::built_run_\\(T\\*, std::size_t\\) \\[with T = int; Brand = Family; std::size_t = long unsigned int\\]. is private within this context"
  "BumpArena\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_committed_range_door_forged
  "foundation::core::CommittedRangeDoor::committed_bytes_\\(uint8_t\\*, std::size_t\\). is private within this context"
  "PageSource\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_sort_run_door_forged
  "foundation::core::SortRunDoor::run_\\(Element\\*, foundation::core::ElementCount\\) \\[with Element = int; foundation::core::ElementCount = foundation::core::Quantity<foundation::core::unit::Element, long unsigned int>\\]. is private within this context"
  "Sort\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_sort_run_door_not_friend
  "foundation::core::SortRunDoor::fixed_run_\\(Element\\*\\) \\[with long unsigned int Count = 4; Element = int\\]. is private within this context"
  "Sort\\.h:[0-9]+:[0-9]+: note: declared private here")
# The concept RadixKeyOrder selects the radix sort of sort_stably, and a
# concept has no specialization.  A unit that states the answer yes for a
# comparator of its own, in an explicit specialization in the form of a
# variable template, is refused by the language.  The compiler then reads a
# new variable of the namespace of the base, so the rule base-namespace gives
# the third error.
foundation_neg_compile_test(neg_core_sort_forged_radix_order
  "neg_core_sort_forged_radix_order\\.cpp:22:[0-9]+: error: template-id .RadixKeyOrder<LargestFirstOrder, unsigned int>. used as a declarator"
  "neg_core_sort_forged_radix_order\\.cpp:22:[0-9]+: error: too many template headers for .foundation::core::RadixKeyOrder."
  "neg_core_sort_forged_radix_order\\.cpp:22:[0-9]+: error: this file declares .foundation::core::RadixKeyOrder. in a namespace of the base, outside the base")
# The former door of the branded scope built a BrandedView of any brand and
# any count.  The mint and parallel() are the only builders of a BrandedView.
foundation_neg_compile_test(neg_core_branded_scope_door_removed
  ".BrandedScopeDoor. in namespace .foundation::core::detail. does not name a type"
  "neg_core_branded_scope_door_removed\\.cpp:9:[0-9]+: error:")
# The former roads to the raw constructors of a View: the generic key, the
# checked door from raw parts, the free run of the sort, and the start of
# objects over an address as a View.  Each one fails on its own name.
foundation_neg_compile_test(neg_core_view_door_removed
  ".foundation::core::detail::ViewDoor. has not been declared"
  "neg_core_view_door_removed\\.cpp:9:[0-9]+: error:")
foundation_neg_compile_test(neg_core_view_over_removed
  ".view_over_. is not a member of .foundation::core::detail."
  "neg_core_view_over_removed\\.cpp:10:[0-9]+: error:")
foundation_neg_compile_test(neg_core_sort_run_of_removed
  "no matching function for call to .run_of_\\(int\\*, foundation::core::ElementCount\\)."
  "neg_core_sort_run_of_removed\\.cpp:10:[0-9]+: error:")
foundation_neg_compile_test(neg_core_start_as_array_gives_address
  "conversion from .foundation::lifetime::element_for_storage_t<const unsigned char, int>\\*. .aka .const int\\*.. to non-scalar type .const foundation::core::View<int>. requested"
  "neg_core_start_as_array_gives_address\\.cpp:12:[0-9]+: error:")
# The scope mints of a branded strided view and of a heap scope are the only
# doors that build a scope on a brand: a former door and a lookalike of each
# mint are refused.
foundation_neg_compile_test(neg_core_strided_scope_door_removed
  ".StridedScopeDoor. in namespace .foundation::core::detail. does not name a type"
  "neg_core_strided_scope_door_removed\\.cpp:9:[0-9]+: error:")
foundation_neg_compile_test(neg_core_strided_scope_not_friend
  "foundation::core::BrandedStridedView<T, Rank, Brand>::BrandedStridedView\\(foundation::core::StridedView<T, Rank>\\) \\[with T = int; long unsigned int Rank = 2; Brand = lookalike::ForgedBrand\\]. is private within this context"
  "Strided\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_heap_scope_door_outside_mint
  "foundation::heap::detail::HeapScopeDoor::open\\(foundation::alloc::HeapState&\\) \\[with Brand = ForgedBrand\\]. is private within this context"
  "HeapScope\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_heap_scope_not_friend
  "foundation::heap::detail::HeapScopeDoor::open\\(foundation::alloc::HeapState&\\) \\[with Brand = lookalike::ForgedBrand\\]. is private within this context"
  "HeapScope\\.h:[0-9]+:[0-9]+: note: declared private here")

# The address of a function that gives a Ref with a target type, and an
# explicit specialization with a declared type, set no brand.  The result
# type holds the brand in undeducible_brand_t, so the fresh default applies,
# and a type that names a held brand matches no function.
foundation_neg_compile_test(neg_core_fixed_array_get_const_brand_from_target_type
  "invalid .static_cast. from type .<unresolved overloaded function type>. to type .Pick."
  "foundation::core::Option<foundation::core::Ref<const int, \\{anonymous\\}::Held> > \\(\\*\\)\\(const foundation::core::FixedArray<int, 4>&, long unsigned int\\) noexcept")
foundation_neg_compile_test(neg_core_heap_array_get_const_brand_from_target_type
  "invalid .static_cast. from type .<unresolved overloaded function type>. to type .Pick."
  "foundation::core::Option<foundation::core::Ref<const int, \\{anonymous\\}::Held> > \\(\\*\\)\\(const foundation::core::HeapArray<int, foundation::core::Alloc, 4>&, long unsigned int\\) noexcept")
foundation_neg_compile_test(neg_core_fixed_list_get_const_brand_from_target_type
  "invalid .static_cast. from type .<unresolved overloaded function type>. to type .Pick."
  "foundation::core::Option<foundation::core::Ref<const int, \\{anonymous\\}::Held> > \\(\\*\\)\\(const foundation::core::FixedList<int, 4>&, long unsigned int\\) noexcept")
foundation_neg_compile_test(neg_core_zip_fixed_brand_from_target_type
  "no matches converting function .zip. to type .using Pick = using Pairs = class foundation::core::Walk<foundation::core::detail::ZipStage<foundation::core::detail::ViewStage<const int, 4>, foundation::core::detail::ViewStage<const int, 4>, \\{anonymous\\}::Held> >"
  "foundation::core::Walk<foundation::core::detail::ZipStage<Stage, Other, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> > foundation::core::Walk<Stage>::zip")
foundation_neg_compile_test(neg_core_zip_dynamic_brand_from_target_type
  "no matches converting function .try_zip. to type .using Pick = using Pairs = class foundation::core::Result<foundation::core::Walk<foundation::core::detail::ZipStage<foundation::core::detail::ViewStage<const int, 18446744073709551615>, foundation::core::detail::ViewStage<const int, 4>, \\{anonymous\\}::Held> >"
  "foundation::core::Result<foundation::core::Walk<foundation::core::detail::ZipStage<Stage, Other, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> >, foundation::core::LengthMismatch> foundation::core::Walk<Stage>::try_zip")
foundation_neg_compile_test(neg_core_zip_fixed_brand_from_specialization
  "template-id .zip<>. for .constexpr foundation::core::Walk<foundation::core::detail::ZipStage<foundation::core::detail::ViewStage<const int, 4>, foundation::core::detail::ViewStage<const int, 4>, \\{anonymous\\}::Held> > foundation::core::Walk<foundation::core::detail::ViewStage<const int, 4> >::zip\\([^)]*&&\\) &&. does not match any template declaration"
  "foundation::core::Walk<foundation::core::detail::ZipStage<Stage, Other, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> > foundation::core::Walk<Stage>::zip")
foundation_neg_compile_test(neg_core_zip_dynamic_brand_from_specialization
  "template-id .try_zip<>. for .constexpr foundation::core::Result<foundation::core::Walk<foundation::core::detail::ZipStage<foundation::core::detail::ViewStage<const int, 18446744073709551615>, foundation::core::detail::ViewStage<const int, 4>, \\{anonymous\\}::Held> >, foundation::core::LengthMismatch> foundation::core::Walk<foundation::core::detail::ViewStage<const int, 18446744073709551615> >::try_zip\\([^)]*&&\\) &&. does not match any template declaration"
  "foundation::core::Result<foundation::core::Walk<foundation::core::detail::ZipStage<Stage, Other, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> >, foundation::core::LengthMismatch> foundation::core::Walk<Stage>::try_zip")

# The type of a stage and of a cursor of a walk is a part of the type of the
# walk, so a caller deduces it with no name of namespace detail.  Each
# fixture deduces one and reaches a part that takes raw facts: a start or an
# extent of an enumerate stage, at_ of each stage kind, the constructor of a
# zip, and the constructor of each cursor of an adapter.
foundation_neg_compile_test(neg_core_walk_enumerate_stage_start_forged
  "EnumerateStage\\(foundation::core::View<Element, Extent>, std::size_t\\).*is private within this context"
  "count_forged")
# The root stage of enumerate() over a whole View comes only from the
# enumerate() verbs of a View and of a FixedArray, with the fresh brand of
# their call, so a unit that names a brand builds no stage of it.
foundation_neg_compile_test(neg_core_enumerate_stage_named_brand
  "EnumerateStage\\(foundation::core::View<T, Extent>\\) requires +Extent == Count .with Element = int. long unsigned int Count = 4. Brand = NamedBrand. long unsigned int Extent = 4.. is private within this context"
  "Region\\.h:[0-9]+:[0-9]+: note: declared private here")
foundation_neg_compile_test(neg_core_walk_enumerate_stage_extent_forged
  "no matching function for call to .foundation::core::detail::EnumerateStage<const int, 4, .*, 18446744073709551615>::EnumerateStage"
  "count_forged")
foundation_neg_compile_test(neg_core_walk_view_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_reverse_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_window_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_chunk_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_enumerate_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_map_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_zip_stage_at_forged
  "foundation::core::detail::StageKey::StageKey\\(\\). is private within this context"
  "read_past")
foundation_neg_compile_test(neg_core_walk_zip_stage_counts_forged
  "ZipStage<First, Second, Brand>::ZipStage\\(First, Second\\).*is private within this context"
  "count_forged")
foundation_neg_compile_test(neg_core_walk_zip_cursor_forged
  "ZipStage<First, Second, Brand>::Cursor::Cursor\\(const foundation::core::detail::ZipStage<First, Second, Brand>\\*, std::size_t\\).*is private within this context"
  "read_forged")
foundation_neg_compile_test(neg_core_walk_map_cursor_forged
  "MapStage<Inner, Fn>::Cursor::Cursor\\(.*\\).*is private within this context"
  "read_forged")
foundation_neg_compile_test(neg_core_walk_filter_cursor_forged
  "FilterStage<Inner, Keep>::Cursor::Cursor\\(.*\\).*is private within this context"
  "read_forged")
foundation_neg_compile_test(neg_core_walk_limit_cursor_forged
  "LimitStage<Inner>::Cursor::Cursor\\(.*\\).*is private within this context"
  "read_forged")

# enumerate() needs the proven indexes of indices(), so a View of a dynamic
# extent has none.  zip of two Views of different fixed extents is refused
# at compile time, and the loop of a temporary array is refused.
foundation_neg_compile_test(neg_core_view_enumerate_dynamic_extent
  "no matching function for call to .foundation::core::View<const int(, 18446744073709551615)?>::enumerate\\(\\) const."
  "the expression .Extent != foundation::core::dynamic_extent \\[with Extent = 18446744073709551615\\]. evaluated to .false.")
foundation_neg_compile_test(neg_core_zip_different_fixed_extents
  "use of deleted function .void foundation::core::Walk<Stage>::zip\\(foundation::core::Walk<Other>&&\\) &&"
  "\\[with Other = foundation::core::detail::ViewStage<const int, 5>; Stage = foundation::core::detail::ViewStage<const int, 4>\\]"
  "two walks of different fixed extents have different counts, so the longer walk has elements with no pair")
foundation_neg_compile_test(neg_core_fixed_array_enumerate_of_temporary
  "use of deleted function .void foundation::core::RunReadVerbs<Owner, T, Extent, Bound, Verbs>::enumerate\\(this const Owner&&\\) requires .* .with Owner = foundation::core::FixedArray<int, 4>."
  "a loop over a temporary owner points into elements that the full expression ends: name the owner first")

# ── The door directory of the base floor: foundation/os ───────────────
#
# The file door reads a file of /proc into a FixedText, gives the error of
# the open and of the read, and closes each descriptor.  A PathText refuses
# an append that does not fit and a zero byte.  The kernel floor judges each
# kind of release text.  qemu user mode drops OPENAT2_REGULAR with no error,
# and the test expects the open of a directory only under the emulator.
foundation_test(test_os_floor)
crucible_test_reads_emulator(test_os_floor)

# The doors of a directory listing: the walk of crafted records of
# getdents64 and each check of a record, the listing of /proc/self with the
# types of its entries, its stop, its errors and the close of each
# descriptor, the sorted listing with its order, its bound and its errors,
# and the join of the name of an entry into a path.
foundation_test(test_os_directory)

# The scoped read of a file: the reads in small rooms give the bytes of
# read_file, the value of a body and the unit, the error of the open with no
# call of the body, and the close after the body, counted in /proc/self/fd.
foundation_test(test_os_file_reads)

# The sleep of a thread on event files: its own table of descriptors, the end
# of a sleep at its time, at a wake of another thread and at an event of a child
# cgroup, the ways of a report to the standard error of the process, a file of
# the process that feels the close of a copy, and the errors of a watch.
foundation_test(test_os_event_files test_os_event_files.cpp child_group.cpp program_files.cpp)
target_link_libraries(test_os_event_files PRIVATE fixy)

# The hypervisor door: the decode of crafted leaves of CPUID for a core with
# no hypervisor, a KVM guest, KVM under the leaves of Hyper-V, VMware, an
# unknown signature, unnamed bits and out-of-range largest leaves, and the
# live read, whose facts agree with its presence.
foundation_test(test_os_hypervisor)

# The readers of the processor facts on 61 processors that this host is not
# (processor_profiles.h): the x86-64 level, the caches, the start of the stores
# past the caches, the rate of the counter and the hypervisor.
foundation_test(test_os_processor_profiles)

# The ELF reader: each record against the record of <elf.h>, and the reads of
# a relocatable object that the test builds with those records: its sections,
# their names and bytes, its symbols and their names, and the refusal of each
# broken image and of each read past its bytes.
foundation_test(test_os_elf)

# The vDSO door: the parse of ELF images that the test builds with the records
# of <elf.h>, with the refusal of each broken image, the parse of the vDSO of
# the process, a clock read of the vDSO between two reads of the system call,
# and the CPU of a pinned thread through the vDSO and through the system call.
foundation_test(test_os_vdso)
target_link_libraries(test_os_vdso PRIVATE fixy)

# The signal door of foundation/os/SignalDoor.h: a handler that returns, a
# blocked signal, the alternate stack and a send to one process.  Against the
# C library and libgcc: the words of <signal.h>, the bytes of the restorer, a
# backtrace through the frame of a signal, and an action of the C library
# that comes back.  The key comes from the test door of
# fixy/os/SignalTesting.h, so the test links fixy.
foundation_test(test_os_signal_door)
target_link_libraries(test_os_signal_door PRIVATE fixy)

# The death tests of the abort door of foundation/os/Abort.h, each in a child
# of the child door of fixy/os/Process.h: the end by the signal 6 with the core
# flag of an abort of the C library, a handler that runs first on the thread of
# the call, a handler that does not return, an ignored and a blocked SIGABRT.
foundation_test(test_os_abort_door)
target_link_libraries(test_os_abort_door PRIVATE fixy)

# The wait and the exit of the child door of foundation/os/ChildProcess.h,
# each in a child of the child door of fixy/os/Process.h: a wait that only a
# handler of the parent ends, and an exit that flushes no stream.  Against
# the C library: the decode of each status word, and the probes of the
# interceptors of wait4 and _exit, whose routes a build with ThreadSanitizer
# takes.
foundation_test(test_os_child_door)
target_link_libraries(test_os_child_door PRIVATE fixy)

# The two error doors of foundation/os/Errno.h: the error of each end of the
# range of a word of the kernel and of a code of the C library, and the end of
# a child for a number out of the range, so the test links fixy.
foundation_test(test_os_errno)
target_link_libraries(test_os_errno PRIVATE fixy)

# The door of the end of a thread: the hooks of a thread run on it at its end,
# before the join returns, in the reverse order of their registration, and a
# thread runs only its own hooks.  The threads come from the thread door of
# fixy.
foundation_test(test_os_thread_exit)
target_link_libraries(test_os_thread_exit PRIVATE fixy)

# The door of the fork: a fork raises the epoch of the child and leaves the
# epoch of the parent, and the prepare, the parent and the child hooks run in
# their order.  Two threads fork at one time, an owner registers inside a fork,
# a hook forks, and the kernel refuses a fork.  The forks come from the child
# door of fixy.
foundation_test(test_os_fork)
target_link_libraries(test_os_fork PRIVATE fixy)
target_sources(test_os_fork PRIVATE $<TARGET_OBJECTS:fixy_test_thread_limit>)

# The dense slot of a thread: one slot for each live thread, the free of a
# slot at the end of its thread with a later generation, the bind of a slot,
# the sweep of the slots in the child of a fork, and the end of the process
# at a full table.  The threads come from the thread door of fixy.
foundation_test(test_thread_slot)
target_link_libraries(test_thread_slot PRIVATE fixy)
# The mint of a slot offset takes only a cell whose T{} is zero bytes and
# whose run fits one word of the map of the offsets.
foundation_neg_compile_test(neg_thread_slot_offset_of_a_nonzero_default
  "no matching function for call to .mint_slot_offset<.anonymous.::CountFromSeven>"
  "required for the satisfaction of .SlotCell<T>.")
foundation_neg_compile_test(neg_thread_slot_offset_of_a_wide_cell
  "no matching function for call to .mint_slot_offset<.anonymous.::WideCell>"
  "required for the satisfaction of .SlotCell<T>.")
# The end of an offset is the one release of its run.
foundation_neg_compile_test(neg_thread_slot_offset_released_by_hand
  "error: .release_slot_offset. is not a member of .foundation."
  "neg_thread_slot_offset_released_by_hand\\.cpp:16:[0-9]+: error")
# The walk over the slots gives the value of one word, and no reference.
foundation_neg_compile_test(neg_thread_slot_walk_of_two_words
  "no matching function for call to .for_each_slot_word"
  "required for the satisfaction of .RawAtomicWord<T>.")

# The cells with one shard for each thread: the serial sum of 1, 8 and 64
# threads, the maximum, the minimum and the or, the value of an ended thread
# in a reused slot, and the zero shards after the end of a cell.  A cell
# takes only an unsigned word and a monoid of the closed set.
foundation_test(test_sharded_cell)
target_link_libraries(test_sharded_cell PRIVATE fixy)
foundation_neg_compile_test(neg_sharded_cell_of_a_signed_word
  "template constraint failure for .template<class Monoid, class T>  requires"
  "ShardWordType<T>")
foundation_neg_compile_test(neg_sharded_cell_of_a_foreign_monoid
  "template constraint failure for .template<class Monoid, class T>  requires"
  "ShardMonoid<Monoid>")

# The ids in batches of each thread slot: the ids of 64 threads in two rounds
# are each taken one time, the ids of one thread follow each other across the
# batches, and a reused slot takes the rest of the range of its last owner.
# A static cell gives each thread a cell of its own.
foundation_test(test_id_batch)
target_link_libraries(test_id_batch PRIVATE fixy)

# The rows of words of each thread slot: zero words, a row of each thread,
# the walk of the rows, a warm row, and the words of an ended thread in a
# reused slot.  The mint takes only an unsigned word and a row of at most
# 1 MiB.
foundation_test(test_slot_rows)
target_link_libraries(test_slot_rows PRIVATE fixy)
foundation_neg_compile_test(neg_slot_rows_of_a_signed_word
  "no matching function for call to .mint_slot_rows<int64_t, 16>"
  "required for the satisfaction of .SlotRowsShape<T, N>.")
foundation_neg_compile_test(neg_slot_rows_of_a_wide_row
  "no matching function for call to .mint_slot_rows<uint64_t, "
  "required for the satisfaction of .SlotRowsShape<T, N>.")

# The random stream of one op of a region: the golden key and blocks, a key
# that each part moves, and a random kernel with the serial bits on 1, 2, 4
# and 64 workers.  A stream that a raw worker index keys and a draw at a grain
# do not compile.
foundation_test(test_random_stream)
target_link_libraries(test_random_stream PRIVATE fixy)
foundation_neg_compile_test(neg_random_stream_keyed_by_a_worker_index
  "no matching function for call to .mint_random_stream"
  "RandomStreamKey")
foundation_neg_compile_test(neg_random_stream_drawn_at_a_grain
  "cannot convert .Id<foundation::core::GrainTag"
  "initializing argument 1 of .constexpr uint32_t foundation::core::RandomStream::word")
foundation_neg_compile_test(neg_random_stream_swaps_element_and_draw
  "no matching function for call to .foundation::core::RandomStream::block"
  "Id<foundation::core::RandomDrawTag")

# The x86-64 level door: the level of words that lack one feature, the level
# of this host against the probes of GCC, and the pick of a requested level.
# A request above the host ends the process in a child.
foundation_test(test_os_x86_level)

# The page source door: the reserve, the ranges, the commit and the decommit,
# the populate, the huge page calls, the bind on one node and on two, the
# grow, and the refusals of each.  A read of a reserved page faults in a
# child of the child door, and a range of a different reservation ends a
# child through expect_dies, so the test links fixy.  A refused collapse
# needs the THP door of fixy/os/Pages.h.
foundation_test(test_os_page_source)
target_link_libraries(test_os_page_source PRIVATE fixy)
crucible_test_reads_emulator(test_os_page_source)

# The end of a range whose unmap the kernel refuses.  A filter of the system calls
# gives the refusal in each build.  A build with no sanitizer also fills the
# mappings of a child up to vm.max_map_count, one time for each kind of an owner.
foundation_test(test_os_range_end)
target_link_libraries(test_os_range_end PRIVATE fixy)

# The fixed map of the guarded memory door: an ended range maps again at its
# address, a live range gives eexist, and the refusals of a bad address and
# of a count that does not round.
foundation_test(test_os_guarded_region)
target_link_libraries(test_os_guarded_region PRIVATE fixy)

# The region with a guard on each side: each guard and each read-only byte
# refuses its access, and a move leaves one owner of the map.
foundation_test(test_os_fenced_region)
target_link_libraries(test_os_fenced_region PRIVATE fixy)

# The CText of a temporary PathText would point into an object that the
# full expression ends.
foundation_neg_compile_test(neg_os_path_text_of_temporary
  "use of deleted function .*foundation::os::PathText<Capacity>::c_text\\(\\) const &&"
  "a CText of a temporary PathText points into an object that the full expression ends")

# No enumerator of Syscall names rt_sigprocmask, so a door cannot change the
# signal mask with a set other than the set of SIGPIPE of PipeSignal.h.
foundation_neg_compile_test(neg_os_raw_signal_mask_call
  ".rt_sigprocmask. is not a member of .foundation::os::Syscall."
  "block_each_signal")
foundation_neg_compile_test(neg_os_raw_syscall_without_key
  "no matching function for call to .raw_syscall\\(foundation::os::Syscall, int\\)."
  "read_with_no_key")
foundation_neg_compile_test(neg_os_primitive_door_is_private
  ".* foundation::os::detail::PrimitiveDoor::issue_\\(.*\\). is private within this context"
  "read_through_the_door")

# ── The attack ledger of the primitive families ───────────────────────
#
# Each attack that type-checks and that a family cannot refuse in C++, with
# a pin that fails when a repair refuses it.
foundation_test(test_core_attack_ledger)

# ── Hard errors in a body ─────────────────────────────────────────────
#
# Neither template has a constraint.  The refusal is an error in the body
# of the template, and no concept can read it.  For that reason each
# refusal has a fixture.
foundation_neg_compile_test(neg_signature_traits_of_a_non_function
  "In instantiation of .struct foundation::reflect::signature_traits<42>."
  "reflection does not represent a function or function type")
foundation_neg_compile_test(neg_simd_iota_of_a_scalar
  "In instantiation of .constexpr V foundation::simd::target_[a-z0-9]+::iota_v\\(\\) \\[with V = int\\]."
  ".int. is not a class, struct, or union type")
foundation_neg_compile_test(neg_simd_shift_operator_by_a_count
  "use of deleted function .foundation::simd::target_[a-z0-9]+::vec<long int, 4> foundation::simd::target_[a-z0-9]+::operator>>\\(vec<long int, 4>, int\\)."
  "a shift count can reach the width of a lane: use shift_right<S>")
foundation_neg_compile_test(neg_simd_shift_by_the_lane_width
  "no matching function for call to .shift_right<64>\\(foundation::simd::target_[a-z0-9]+::u64x4\\)."
  "required for the satisfaction of .ShiftCountOf<Count, ElementType>. \\[with Count = 64; ElementType = long unsigned int\\]")
foundation_neg_compile_test(neg_simd_shift_count_of_a_float
  "no matching function for call to .mint_shift_count<float>\\(int\\)."
  "required for the satisfaction of .ShiftLane<ElementType>. \\[with ElementType = float\\]")
foundation_neg_compile_test(neg_simd_shift_count_of_a_bool
  "no matching function for call to .mint_shift_count<bool>\\(int\\)."
  "required for the satisfaction of .ShiftLane<ElementType>. \\[with ElementType = bool\\]")
foundation_neg_compile_test(neg_simd_vec_lane_of_an_int
  "use of deleted function .ElementType foundation::simd::target_[a-z0-9]+::vec<ElementType, Lanes>::operator\\[\\]\\(int\\) const \\[with ElementType = int; int Lanes = 4\\]."
  "a lane of a vector is an Index of the lane count")
foundation_neg_compile_test(neg_simd_mask_lane_of_an_int
  "use of deleted function .bool foundation::simd::target_[a-z0-9]+::mask<MaskElement, Lanes>::operator\\[\\]\\(int\\) const \\[with MaskElement = int; int Lanes = 4\\]."
  "a lane of a mask is an Index of the lane count")

# ── The interaction nets of foundation/algebra/net ────────────────────
#
# The positive checks of each header are in its check file under
# test/layer/checks.  The scale test runs each check on the nets of about
# 1,000 agents of probe E4.  The test of the send order compares the order
# check with a search through each run of small drawn systems.  The match test builds the net of each plan of
# the reductions, the scans and the sort, and runs each implementation on the
# agents of its net.  Each fixture holds a net, a system or a rule table that
# one check refuses.  The first regex names the refusal, and the second names
# the agent, the node or the rule and the port.
foundation_test(test_algebra_net_scale)
foundation_test(test_algebra_net_send_order)
foundation_test(test_net_reductions_match_checks)
foundation_test(test_net_reductions_match_product)
foundation_test(test_net_reductions_match_tree_bits)
foundation_test(test_net_reductions_match_scan_bits)
foundation_neg_compile_test(neg_net_port_without_wire
  "static assertion failed: net: port 'out' of agent 'drain' \\(node 1\\)"
  "has no wire\\.  Each port has exactly one wire\\.")
foundation_neg_compile_test(neg_net_forest_cycle
  "static assertion failed: net: wire 1 from port 's2' of agent 'P' \\(node 0\\)"
  "to port 's2' of agent 'Q' \\(node 1\\) closes a cycle\\.")
foundation_neg_compile_test(neg_net_proof_net_cycle
  "static assertion failed: net: a cycle closes at port 'right' of agent 'tensor' \\(node 0\\)"
  "Each switching of the net keeps this cycle")
foundation_neg_compile_test(neg_net_vicious_circle
  "static assertion failed: net: vicious circle: agent 'P' \\(node 0\\) -> agent 'Q' \\(node 1\\)"
  "Each principal port meets an auxiliary port, so no rule can fire\\.")
foundation_neg_compile_test(neg_net_dataflow_cycle
  "static assertion failed: net: a cycle of waits closes at port 'right' of agent 'add' \\(node 2\\)"
  "agent 'add' \\(node 2\\) <- agent 'add' \\(node 3\\)")
foundation_neg_compile_test(neg_net_liveness_crossed_ring
  "static assertion failed: liveness: a cycle of waits holds no token: 'pq' step 0 from P to Q"
  "<- 'rp' step 0 from R to P <- 'qr' step 0 from Q to R\\.  No action of the cycle can start\\.")
foundation_neg_compile_test(neg_net_liveness_pipeline_loop
  "static assertion failed: liveness: a cycle of waits holds no token: vigil receives 'processed' step 0"
  "<- publish sends 'processed' step 0 <- publish receives 'graphs' step 0")
foundation_neg_compile_test(neg_net_liveness_full_buffer
  "static assertion failed: liveness: a cycle of waits holds no token: P sends 'c' step 1"
  "<- Q receives 'c' step 0 <- Q receives 'd' step 0 <- P sends 'd' step 0\\.")
foundation_neg_compile_test(neg_net_rules_second_rule
  "static assertion failed: rules: rule 'num_meets_add_again' is a second rule for the pair 'num', 'add'"
  "after rule 'add_meets_num'\\.  A pair has at most one rule")
foundation_neg_compile_test(neg_net_rules_stuck_pair
  "static assertion failed: rules: the agents 'num' and 'negate' have dual principal ports and no rule"
  "A net with this pair stops\\.")
foundation_neg_compile_test(neg_net_rules_dropped_port
  "static assertion failed: rules: rule 'probe_drops_out': the right side gives no wire"
  "to port 'out' of the left agent 'probe', which the pair leaves free\\.")
foundation_neg_compile_test(neg_net_rules_changed_type
  "static assertion failed: rules: rule 'probe_takes_a_value': wire 0 of the right side"
  "port 'in' of the new agent 'dup' \\(agent 0 of the right side\\) of type Value. with port 'out'")
foundation_neg_compile_test(neg_net_rules_growth_without_door
  "static assertion failed: rules: rule 'relay_grows' replaces 2 agents with 3"
  "only the door allow_growth admits a rule that adds agents\\.")
foundation_neg_compile_test(neg_net_rules_active_pair
  "static assertion failed: rules: rule 'ping_meets_pong': wire 0 of the right side joins the principal ports"
  "of the new agents 'ping' \\(agent 0\\) and 'pong' \\(agent 1\\)\\.  A right side holds no active pair")
foundation_neg_compile_test(neg_net_rules_asymmetric
  "static assertion failed: rules: rule 'pivots_twist' for the pair 'pivot', 'pivot'"
  "changes when the two agents change places\\.")
foundation_neg_compile_test(neg_net_rules_new_dependency
  "static assertion failed: rules: rule 'maker_meets_user': the right side lets port 'u' of the right agent 'user'"
  "reach port 'y' of the left agent 'maker'\\.  The pair has no such path")
foundation_neg_compile_test(neg_net_rules_waiting_knot
  "static assertion failed: rules: rule 'origin_meets_taker': the new agent 'second_knot' \\(agent 1 of the right"
  "waits on itself through the new agents\\.  A step makes no cycle of waits\\.")
foundation_neg_compile_test(neg_net_rules_token_ring
  "static assertion failed: rules: rule 'token_meets_node' replaces a pair of weight 2 with agents of weight 2"
  "each step lowers the weight of the net, so each reduction ends\\.")
foundation_neg_compile_test(neg_net_rules_growth_beyond_credit
  "static assertion failed: rules: rule 'relay_grows' replaces a pair of weight 2 with agents of weight 3"
  "An agent weighs 1 plus the step weight of its kind")
foundation_neg_compile_test(neg_net_merge_without_reason
  "call to non-.constexpr. function"
  "foundation::algebra::net::detail::merge_door_has_no_reason")
foundation_neg_compile_test(neg_net_merge_door_forged
  "is private within this context"
  "foundation::algebra::net::MergeDoor::reason_")
foundation_neg_compile_test(neg_net_sealed_by_hand
  "is private within this context"
  "foundation::algebra::net::SealedNet<Types, Kinds, Agents, Wires>::")
foundation_neg_compile_test(neg_net_sealed_net_written
  "in read-only object"
  "foundation::algebra::net::PortRef::port")
foundation_neg_compile_test(neg_net_sealed_system_by_hand
  "is private within this context"
  "foundation::algebra::net::SealedSystem<Processes, Channels, Actions>::")
foundation_neg_compile_test(neg_net_sealed_system_written
  "in read-only object"
  "foundation::algebra::net::Action::channel")
foundation_neg_compile_test(neg_net_reflect_stray_member
  "static assertion failed: net: member 'count' of agent 'num' is no port"
  "A port is a member of the type Give<T>, Take<T> or Meet<T>\\.")
foundation_neg_compile_test(neg_net_reflect_growth_without_door
  "static assertion failed: rules: rule 'relay_grows' replaces 2 agents with 3"
  "only the door allow_growth admits a rule that adds agents\\.")

# ── The death tests of the base ───────────────────────────────────────
#
# Each of these tests runs a guard that ends the process in a child, through
# expect_dies of the Check family (fixy/check/Check.h) or the child door of
# fixy/os/Process.h.  The two hold their cold parts in fixy, so each test
# links fixy.
foreach(_death_test
    test_aligned_bytes test_core_array test_core_bit_set test_core_box test_core_branded test_core_bump_arena test_core_choice
    test_core_columns test_core_enum_match test_core_grow test_core_heap test_core_heap_array test_core_hole test_core_iteration test_core_lend_count test_core_link test_core_list
    test_core_masked_array test_core_one_of test_core_report test_core_ring_cells test_core_run_set test_core_scalar_arith test_core_stream_lines test_core_text test_diag
    test_core_live_list test_core_segment_list test_core_slot_map test_core_small_list test_core_sort test_core_walk test_lattice_closure test_moved_from_token test_os_x86_level test_platform test_report_sink_pipe
    test_singleton_root test_swiss_table_buffer test_swiss_table_buffer_ignore test_thread_local_ref
    test_core_window_stack test_core_window_stack_raise)
  target_link_libraries(${_death_test} PRIVATE fixy)
endforeach()

# A program of the layer foundation has no memory helper, so no test of it has one.  A
# test counts the spans, the chunks and the address space of its process, and no thread
# of fixy may change them.
get_property(_foundation_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_foundation_target ${_foundation_targets})
  set_target_properties(${_foundation_target} PROPERTIES CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)
endforeach()
