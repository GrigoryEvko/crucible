# Tests for the fixy layer.
#
# A fixy test links `fixy` (and through it `foundation`) and nothing above.
# The sanitizer flags come from the enclosing test/CMakeLists.txt.

function(fixy_test name)
  if(ARGN)
    set(_sources ${ARGN})
  else()
    set(_sources ${name}.cpp)
  endif()
  add_executable(${name} ${_sources})
  target_link_libraries(${name} PRIVATE fixy)
  target_compile_options(${name} PRIVATE -UNDEBUG)
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(${name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES LABELS "fixy")
  if(CRUCIBLE_TSAN)
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
  endif()
endfunction()

# A fixy test whose work divides into parts.  The program takes the
# arguments PART PARTS, and each part is the test ${name}_PART, so CTest runs
# the parts together.  Such a test runs one loop over each input, so a Debug
# build compiles it at -O2 and keeps each sanitizer and each contract.
function(fixy_parted_test name parts)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE fixy)
  target_compile_options(${name} PRIVATE -UNDEBUG $<$<CONFIG:Debug>:-O2>)
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(${name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()
  math(EXPR _last_part "${parts} - 1")
  foreach(_part RANGE ${_last_part})
    crucible_part_test(${name}_${_part} ${name} ${_part} ${parts})
    set_tests_properties(${name}_${_part} PROPERTIES LABELS "fixy")
    if(CRUCIBLE_TSAN)
      set_tests_properties(${name}_${_part} PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
    endif()
  endforeach()
endfunction()

# Negative-compile fixtures for the fixy layer (cmake/NegativeFixtures.cmake).
# The driver requires every regex, and the strict mode permits one error only.
# The label is fixy_neg.
crucible_fixture_template(fixture_template_fixy fixy)
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_fixy)
cmake_language(DEFER CALL crucible_label_strict_fixtures fixy_neg)
function(fixy_neg_compile_test name)
  math(EXPR _written "${ARGC} - 1")
  crucible_add_fixture(${name} "${CMAKE_CURRENT_SOURCE_DIR}/neg/${name}.cpp" ${_written} ${ARGN})
endfunction()

# The fixture that proves the harness fires through the fixy target.
fixy_neg_compile_test(neg_fixy_harness_probe
  "constraints not satisfied"
  "satisfaction of .HalvesEvenly<T>.")

fixy_test(test_qtt)
fixy_test(test_mutation)
# The first include of foundation/Platform.h sees NDEBUG, as in a Release
# library.  The option comes after the -UNDEBUG of fixy_test, so it wins.
fixy_test(test_checks_under_ndebug)
target_compile_options(test_checks_under_ndebug PRIVATE -DNDEBUG)
fixy_test(test_axis)

# A precondition and a postcondition do their checks in a Release build.
# This test compiles with NDEBUG and the observe semantic, as a Release
# library does.  The two options go on the source, after the -UNDEBUG of
# the factory, and the compiler uses the last of each.
fixy_test(test_precondition_checks_in_release)
set_property(SOURCE test_precondition_checks_in_release.cpp APPEND PROPERTY
  COMPILE_OPTIONS -DNDEBUG -fcontract-evaluation-semantic=observe)

# The axis table gives each axis a row, and a value with no row would get
# a pole that no author gave it.  A value one past the enum stands in for
# such a value.
fixy_neg_compile_test(neg_axis_unclassified_axis
  "static assertion failed: an axis with no row in the axis table is classified"
  "required by the constraints of .template<fixy::Axis A> concept fixy::AxisIsClassified."
  "the expression .axis_record\\(fixy::Axis\\)\\(A\\)\\.pole_source != fixy::PoleSource::Unclassified \\[with A = \\(fixy::Axis\\)33\\]. evaluated to .false.")

# The table is a function.  A class specialization of the old trait for an
# axis of the default row compiles on the tree before the table, in a PROBE
# region, and it names no class template on this tree.
fixy_neg_compile_test(neg_axis_traits_specialized
  ".axis_traits. is not a class template"
  "neg_axis_traits_specialized\\.cpp:13:[0-9]+: error:")

# The observability row of B002 is a deduction, and the failure that a
# payload returns is a function.  The old class spellings compile on the
# tree before them, in a PROBE region, and they name no class template on
# this tree.  An explicit specialization of a new form matches no template.
# The gate reads the verdict of a binding from its sealed cell, with the key
# of the binding.  A cell of another binding stops the read, and a forged
# view changes no verdict of the gate.
fixy_neg_compile_test(neg_collision_verdict_cell_of_another_binding
  "a_verdict_cell_stands_for_another_binding"
  "neg_collision_verdict_cell_of_another_binding\\.cpp:18:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_verdict_view_specialized
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 5\\]: the combination is refused"
  "Collision rule\\(s\\) L002")
# The record of a pack, the premises of a pack and the premises of a payload
# are sealed cells under a key, as the verdict is.  A cell of another key
# stops the read, and a cache cannot hold a value that the build did not
# give.  The verdict cell holds the premises of a binding, and no other
# cache of them exists.
fixy_neg_compile_test(neg_collision_record_cell_of_another_pack
  "a_cache_cell_stands_for_another_key"
  "neg_collision_record_cell_of_another_pack\\.cpp:17:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_record_value_forged
  "pack_record_cell::pack_record_cell\\(\\). is private within this context"
  "neg_collision_record_value_forged\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_pack_premises_cell_of_another_pack
  "a_cache_cell_stands_for_another_key"
  "neg_collision_pack_premises_cell_of_another_pack\\.cpp:18:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_pack_premises_value_forged
  "pack_premises_cell::pack_premises_cell\\(\\). is private within this context"
  "neg_collision_pack_premises_value_forged\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_payload_premises_cell_of_another_payload
  "a_cache_cell_stands_for_another_key"
  "neg_collision_payload_premises_cell_of_another_payload\\.cpp:24:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_payload_premises_value_forged
  "payload_premises_cell::payload_premises_cell\\(\\). is private within this context"
  "neg_collision_payload_premises_value_forged\\.cpp:18:[0-9]+: error:")
# The corpus gate reads the sealed premises of a binding with its key, and
# each matcher of the corpus is a member function that is not a template.
fixy_neg_compile_test(neg_corpus_verdict_cell_of_another_binding
  "a_verdict_cell_stands_for_another_binding"
  "neg_corpus_verdict_cell_of_another_binding\\.cpp:18:[0-9]+: error:")
fixy_neg_compile_test(neg_corpus_open_reader_removed
  "is_in_corpus_v. has not been declared in .fixy::corpus."
  "neg_corpus_open_reader_removed\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_binding_premises_specialized
  "binding_premises_v. has not been declared in .fixy::collision."
  "neg_collision_binding_premises_specialized\\.cpp:10:[0-9]+: error:")
# Each grade reader of the premises is a concept, a function that is not a
# template, or a deduction in a class that is not a template.  One fixture
# stands on each form, and each tries to give a grade another answer.
fixy_neg_compile_test(neg_collision_concept_reader_specialized
  "template-id .BurnsTheCore<fixy::atom::sync::block>. used as a declarator"
  "neg_collision_concept_reader_specialized\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_function_reader_specialized
  "template-id .spawn_outlives_frame_<>. for .consteval bool fixy::collision::detail::spawn_outlives_frame_\\(std::meta::info\\). does not match any template declaration"
  "neg_collision_function_reader_specialized\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_collision_deduction_reader_specialized
  "template-id .pointee_of<void\\(\\), callback_owner>. for .constexpr fixy::collision::detail::member_signature_box<void\\(\\) noexcept> fixy::collision::detail::member_pointer_parts_::pointee_of\\(void \\(callback_owner::\\*\\)\\(\\)\\). does not match any template declaration"
  "neg_collision_deduction_reader_specialized\\.cpp:14:[0-9]+: error:")
fixy_neg_compile_test(neg_observability_row_of_specialized
  ".observability_row_of_. is not a class template"
  "neg_observability_row_of_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_observability_row_deduction_specialized
  "template-id .row_of<foundation::effects::Effect::IO>. for .foundation::effects::Row<> fixy::collision::detail::observability_parts_::row_of\\(const fixy::atom::observe::surface<foundation::effects::Effect::IO>\\*\\). does not match any template declaration"
  "neg_observability_row_deduction_specialized\\.cpp:10:[0-9]+: error:")
fixy_neg_compile_test(neg_returned_failure_specialized
  ".returned_failure_. is not a class template"
  "neg_returned_failure_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_returned_failure_of_specialized
  "template-id .returned_failure_of<>. for .consteval fixy::collision::detail::ReturnedFailure fixy::collision::detail::returned_failure_of\\(std::meta::info\\). does not match any template declaration"
  "neg_returned_failure_of_specialized\\.cpp:12:[0-9]+: error:")

# The thrown failure and the payload after its bands are functions, and the
# read of the instruction tier is a concept.  The old class spellings
# compile on the tree before them, in a PROBE region, and they name no
# class template on this tree.  An explicit specialization of a function
# matches no template, and a concept has no specialization.
fixy_neg_compile_test(neg_thrown_failure_specialized
  ".thrown_failure_. is not a class template"
  "neg_thrown_failure_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_thrown_failure_of_specialized
  "template-id .thrown_failure_of<>. for .consteval fixy::collision::detail::ReturnedFailure fixy::collision::detail::thrown_failure_of\\(std::meta::info\\). does not match any template declaration"
  "neg_thrown_failure_of_specialized\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_unbanded_specialized
  ".unbanded_. is not a class template"
  "neg_unbanded_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_unbanded_of_specialized
  "template-id .unbanded_of<>. for .consteval std::meta::info fixy::collision::detail::unbanded_of\\(std::meta::info\\). does not match any template declaration"
  "neg_unbanded_of_specialized\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_hw_at_or_above_specialized
  ".is_hw_at_or_above_. is not a class template"
  "neg_hw_at_or_above_specialized\\.cpp:15:[0-9]+: error:")
fixy_neg_compile_test(neg_hw_tier_at_or_above_specialized
  ".HasHwTierAtOrAbove. is not a class template"
  "neg_hw_tier_at_or_above_specialized\\.cpp:13:[0-9]+: error:")

# The strict pole of each axis is its weakest claim.  A Fact pole that
# states a fact, and a Right pole that claims nothing, are refused.
fixy_neg_compile_test(neg_axis_fact_pole_claims_a_fact
  "static assertion failed: a Fact pole that names an internal source is the weakest claim"
  "required by the constraints of .template<fixy::Claim C, class Pole> concept fixy::PoleFitsClaim."
  "\\[with C = fixy::Claim::Fact. Pole = fixy::tags::source::FromInternal\\]. evaluated to .false.")
fixy_neg_compile_test(neg_axis_right_pole_grants_every_right
  "static assertion failed: a Right pole that claims nothing is the weakest claim"
  "required by the constraints of .template<fixy::Claim C, class Pole> concept fixy::PoleFitsClaim."
  "\\[with C = fixy::Claim::Right. Pole = fixy::pole::Unconstrained<fixy::Axis::Effect>\\]. evaluated to .false.")

# The copy constructor of Qtt is deleted with a reason; the compiler
# names the constructor and repeats the reason.
fixy_neg_compile_test(neg_qtt_copy_a_linear
  "use of deleted function"
  "fixy::Qtt<Grade, T>::Qtt\\(const fixy::Qtt<Grade, T>&\\)"
  "move-only")

# A live Linear owes a consume at its end, so the generic drop door and
# end_unrun_body refuse it, and each body that holds it.
fixy_neg_compile_test(neg_qtt_generic_drop_of_a_live_linear
  "use of deleted function"
  "the drop door ends no class that owes a consume at its end")

fixy_neg_compile_test(neg_qtt_unrun_body_holds_a_live_linear
  "use of deleted function"
  "the door ends a body only when each linear value that the body holds states its own end")

# A lend door ends a borrowing body in its frame on a refused lend, so it
# refuses a borrowing body that holds a Linear, which owes a consume.
fixy_neg_compile_test(neg_channel_lend_borrowing_body_holds_a_live_linear
  "no matching function for call to"
  "LendDoorBody")

# consume is rvalue-qualified and non-const; a const borrow cannot call it.
fixy_neg_compile_test(neg_qtt_consume_through_const_ref
  "discards qualifiers"
  "fixy::Qtt<Grade, T>::consume\\(\\) &&")

# A borrow of the value of a temporary Linear.  The reference would dangle at
# the end of the full expression, so peek() of an rvalue is deleted.
fixy_neg_compile_test(neg_qtt_peek_of_temporary
  "use of deleted function .const T& fixy::Qtt<Grade, T>::peek\\(\\) const && \\[with auto Grade = foundation::algebra::lattices::QttGrade\\{1, 1\\}. T = int\\]."
  "a reference into a temporary Linear or Affine dangles at the end of the full expression")

# A mutable reference to the value of a Linear.  A caller could move the value
# out through it with no consume, and the consume of the Linear would then give
# a moved-from value.  So peek_mut() of a Linear is deleted.
fixy_neg_compile_test(neg_qtt_linear_peek_mut_moves_the_value_out
  "use of deleted function .T& fixy::Qtt<Grade, T>::peek_mut\\(\\) & requires +Grade == \\(foundation::algebra::lattices::QttGrade::One\\) \\[with auto Grade = foundation::algebra::lattices::QttGrade\\{1, 1\\}. T = foundation::core::HeapArray<int>\\]."
  "a Linear gives no mutable reference to its value, because a caller could move the value out")

# A class that compares equal to the One grade is not a grade.  The
# value check of IsConsumeBound admits it, and the type check refuses it.
fixy_neg_compile_test(neg_qtt_grade_that_only_compares_equal
  "template constraint failure for .template<auto Grade, class T> +requires +IsConsumeBound<Grade> class fixy::Qtt."
  "required for the satisfaction of .same_as<decltype \\(Grade\\), foundation::algebra::lattices::QttGrade>. \\[with Grade = <unnamed>::LookalikeGrade\\{\\}\\]")

# A body CRUCIBLE_PRE reaches its consteval trap when a constant
# expression steps a Monotonic backward, or sets a WriteOnce or a
# WriteOnceNonNull twice.  The set of a WriteOnceNonNull takes a Ref, so no
# set of null compiles, and the set of a temporary WriteOnce is deleted.
fixy_neg_compile_test(neg_mutation_monotonic_step_backward
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .counter\\.fixy::Monotonic<unsigned int(, foundation::core::Ascending)?>::advance\\(5\\)."
  "fixy/Mutation\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_mutation_write_once_twice
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .slot\\.fixy::WriteOnce<int>::set(<>)?\\(2\\)."
  "fixy/Mutation\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_twice
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .slot\\.fixy::WriteOnceNonNull<int\\*>::set<"
  "fixy/Mutation\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_null
  "no matching function for call to .fixy::WriteOnceNonNull<int\\*>::set\\(std::nullptr_t\\)."
  "neg_mutation_write_once_non_null_null.cpp:9")
fixy_neg_compile_test(neg_mutation_write_once_view_of_temporary
  "use of deleted function .void fixy::WriteOnce<T>::set\\(Rest&& \\.\\.\\.\\) &&"
  "a temporary slot ends at the end of the statement")

# No mutation wrapper is assignable.  An assignment moves a counter
# backward, empties a set slot, or drops every element of a log, so each
# wrapper deletes both assignments with a message that names what the
# assignment would undo.  One fixture per wrapper and direction.
fixy_neg_compile_test(neg_mutation_monotonic_move_assign
  "use of deleted function .fixy::Monotonic<T, Cmp>& fixy::Monotonic<T, Cmp>::operator=\\(fixy::Monotonic<T, Cmp>&&\\)"
  "Monotonic only advances\\. An assignment would move it backward\\.")
fixy_neg_compile_test(neg_mutation_monotonic_copy_assign
  "use of deleted function .fixy::Monotonic<T, Cmp>& fixy::Monotonic<T, Cmp>::operator=\\(const fixy::Monotonic<T, Cmp>&\\)"
  "Monotonic only advances\\. An assignment would move it backward\\.")
fixy_neg_compile_test(neg_mutation_bounded_monotonic_move_assign
  "use of deleted function .fixy::BoundedMonotonic<T, Max, Cmp>& fixy::BoundedMonotonic<T, Max, Cmp>::operator=\\(fixy::BoundedMonotonic<T, Max, Cmp>&&\\)"
  "BoundedMonotonic only advances\\. An assignment would move it backward\\.")
fixy_neg_compile_test(neg_mutation_bounded_monotonic_copy_assign
  "use of deleted function .fixy::BoundedMonotonic<T, Max, Cmp>& fixy::BoundedMonotonic<T, Max, Cmp>::operator=\\(const fixy::BoundedMonotonic<T, Max, Cmp>&\\)"
  "BoundedMonotonic only advances\\. An assignment would move it backward\\.")
fixy_neg_compile_test(neg_mutation_write_once_move_assign
  "use of deleted function .fixy::WriteOnce<T>& fixy::WriteOnce<T>::operator=\\(fixy::WriteOnce<T>&&\\)"
  "WriteOnce is set at most once\\. An assignment would empty or overwrite a set slot\\.")
fixy_neg_compile_test(neg_mutation_write_once_copy_assign
  "use of deleted function .fixy::WriteOnce<T>& fixy::WriteOnce<T>::operator=\\(const fixy::WriteOnce<T>&\\)"
  "WriteOnce is set at most once\\. An assignment would empty or overwrite a set slot\\.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_move_assign
  "use of deleted function .fixy::WriteOnceNonNull<T\\*>& fixy::WriteOnceNonNull<T\\*>::operator=\\(fixy::WriteOnceNonNull<T\\*>&&\\)"
  "WriteOnceNonNull is set at most once\\. An assignment would empty or overwrite a set slot\\.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_copy_assign
  "use of deleted function .fixy::WriteOnceNonNull<T\\*>& fixy::WriteOnceNonNull<T\\*>::operator=\\(const fixy::WriteOnceNonNull<T\\*>&\\)"
  "WriteOnceNonNull is set at most once\\. An assignment would empty or overwrite a set slot\\.")
fixy_neg_compile_test(neg_mutation_append_only_move_assign
  "use of deleted function .fixy::AppendOnly<T>& fixy::AppendOnly<T>::operator=\\(fixy::AppendOnly<T>&&\\)"
  "AppendOnly never removes an element\\. An assignment would drop every element it holds\\.")
fixy_neg_compile_test(neg_mutation_append_only_copy_assign
  "use of deleted function .fixy::AppendOnly<T>& fixy::AppendOnly<T>::operator=\\(const fixy::AppendOnly<T>&\\)"
  "AppendOnly never removes an element\\. An assignment would drop every element it holds\\.")
fixy_neg_compile_test(neg_mutation_ordered_append_only_move_assign
  "use of deleted function .fixy::OrderedAppendOnly<T, KeyFn, Cmp>& fixy::OrderedAppendOnly<T, KeyFn, Cmp>::operator=\\(fixy::OrderedAppendOnly<T, KeyFn, Cmp>&&\\)"
  "OrderedAppendOnly never removes an element\\. An assignment would drop every element it holds\\.")
fixy_neg_compile_test(neg_mutation_ordered_append_only_copy_assign
  "use of deleted function .fixy::OrderedAppendOnly<T, KeyFn, Cmp>& fixy::OrderedAppendOnly<T, KeyFn, Cmp>::operator=\\(const fixy::OrderedAppendOnly<T, KeyFn, Cmp>&\\)"
  "OrderedAppendOnly never removes an element\\. An assignment would drop every element it holds\\.")

# A copy of a log would allocate with no capability at its call.  An append
# takes the allocation capability.  A log gives only const elements, a temporary
# log gives none, and no function gives back an element of a local log.
fixy_neg_compile_test(neg_mutation_append_only_copied
  "use of deleted function .fixy::AppendOnly<T>::AppendOnly\\(const fixy::AppendOnly<T>&\\)"
  "a copy of an AppendOnly allocates, and no allocation capability shows at a copy")
fixy_neg_compile_test(neg_mutation_ordered_append_only_copied
  "use of deleted function .fixy::OrderedAppendOnly<T, KeyFn, Cmp>::OrderedAppendOnly\\(const fixy::OrderedAppendOnly<T, KeyFn, Cmp>&\\)"
  "a copy of an OrderedAppendOnly allocates, and no allocation capability shows at a copy")
fixy_neg_compile_test(neg_mutation_append_only_append_without_allocation
  "no matching function for call to .fixy::AppendOnly<int>::append\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .AllocationCapability<Marker>. \\[with Marker = foundation::core::IO\\]")
fixy_neg_compile_test(neg_mutation_ordered_append_only_append_without_allocation
  "no matching function for call to .fixy::OrderedAppendOnly<int(, foundation::core::ByElement, foundation::core::Ascending)?>::append\\(foundation::effects::cap::IO, int\\)."
  "required for the satisfaction of .AllocationCapability<Marker>. \\[with Marker = foundation::core::IO\\]")
fixy_neg_compile_test(neg_mutation_append_only_write_through_subscript
  "binding reference of type .int&. to .const int. discards qualifiers"
  "neg_mutation_append_only_write_through_subscript\\.cpp:10:")
fixy_neg_compile_test(neg_mutation_append_only_write_through_peek
  "assignment of read-only location .\\(& log\\.fixy::AppendOnly<int>::peek\\(\\)\\)->foundation::core::SegmentList<int, foundation::core::Alloc>::get"
  "neg_mutation_append_only_write_through_peek\\.cpp:10:")
fixy_neg_compile_test(neg_mutation_append_only_append_in_make
  "use of deleted function .constexpr void foundation::core::admit_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
fixy_neg_compile_test(neg_mutation_append_only_read_of_temporary
  "use of deleted function .void fixy::AppendOnly<T>::operator.* const &&"
  "an element of a temporary log dangles at the end of the full expression")
fixy_neg_compile_test(neg_mutation_append_only_returned_element_of_local
  "neg_mutation_append_only_returned_element_of_local\\.cpp:13:[0-9]+: error: this function gives back a borrow of the local log"
  "and that object ends with the frame of the function")

# The bound of a BoundedMonotonic is an integer the carrier holds
# exactly, so no conversion changes it.  GCC separates template
# arguments with a semicolon, which CMake reads as a list separator, so
# the regexes match it with a dot.
fixy_neg_compile_test(neg_mutation_bounded_monotonic_bound_truncates
  "required for the satisfaction of .BoundedMonotoneCarrier<T, Max, Cmp>. \\[with T = unsigned char. Max = 256. Cmp = foundation::core::Ascending\\]"
  "the expression .\\(in_range<T>\\)\\(Max\\) \\[with T = unsigned char. Max = 256\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_bounded_monotonic_negative_bound
  "required for the satisfaction of .BoundedMonotoneCarrier<T, Max, Cmp>. \\[with T = unsigned int. Max = -1. Cmp = foundation::core::Ascending\\]"
  "the expression .\\(in_range<T>\\)\\(Max\\) \\[with T = unsigned int. Max = -1\\]. evaluated to .false.")

# A counter takes an order that states its laws, and an order of the standard
# library states none.
fixy_neg_compile_test(neg_mutation_monotonic_of_a_std_order
  "no matching function for call to .mint_monotonic<double, std::less<double> >\\(double\\)."
  "required for the satisfaction of .StatesTotalOrder<Order>. \\[with Order = std::less<double>\\]")

# At max(), the precondition of bump() refuses the step.  Under constant
# evaluation, the refusal stops the evaluation.
fixy_neg_compile_test(neg_mutation_bounded_monotonic_bump_past_max
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .counter\\.fixy::BoundedMonotonic<unsigned int, 2(, foundation::core::Ascending)?>::bump\\(\\)."
  ".__builtin_trap\\(\\). is not a constant expression")

# A WideMonotonic starts only from a WideStart, steps only by a step that its
# type bounds, and has a step bound of at least one.
fixy_neg_compile_test(neg_mutation_wide_monotonic_start_from_integer
  "could not convert .5. from .uint64_t. .aka .long unsigned int.. to .fixy::WideStart."
  "neg_mutation_wide_monotonic_start_from_integer\\.cpp")
fixy_neg_compile_test(neg_mutation_wide_monotonic_step_of_integer
  "use of deleted function .void fixy::WideMonotonic<MaxStep>::step\\(Count\\)"
  "WideMonotonic: a step of a plain integer has no bound in its type, so it can wrap the count\\. Use bump")
fixy_neg_compile_test(neg_mutation_wide_monotonic_zero_step_bound
  "required for the satisfaction of .WideStepBound<MaxStep>. \\[with MaxStep = 0\\]"
  "the expression .MaxStep >= 1 \\[with MaxStep = 0\\]. evaluated to .false.")
# A WideStep past its bound is no constant, and a counter takes no step of
# another bound.
fixy_neg_compile_test(neg_mutation_wide_step_past_its_bound
  "in .constexpr. expansion of .fixy::WideStep<4>::check_within_bound\\(5\\)."
  "call to non-.constexpr. function .void foundation::detail::fail_invariant")
# The door of a Ranged has no check, so its type must hold no value outside the
# bounds of the step.
fixy_neg_compile_test(neg_mutation_wide_step_of_a_count_from_zero
  "no matching function for call to .fixy::WideStep<4>::of\\(const foundation::core::Ranged<0, 4>&\\)"
  "the expression .Lo >= 1 \\[with Lo = 0\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_wide_step_of_a_count_past_its_bound
  "no matching function for call to .fixy::WideStep<4>::of\\(const foundation::core::Ranged<1, 5>&\\)"
  "<= MaxStep \\[with Hi = 5; MaxStep = 4\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_wide_step_of_another_bound
  "neg_mutation_wide_step_of_another_bound\\.cpp:9:[0-9]+: error: cannot convert .WideStep<2>. to .WideStep<1>."
  "initializing argument 1 of .constexpr void fixy::WideMonotonic<MaxStep>::advance\\(fixy::WideStep<MaxStep>\\).")

# The door of each mutation wrapper refuses a type argument its concept
# does not admit.  A log takes a pinned element and an element whose move can
# throw, and its append refuses the two.
fixy_neg_compile_test(neg_mutation_append_only_const_element
  "no matching function for call to .mint_append_only<const int>\\(\\)."
  "required for the satisfaction of .AppendOnlyElement<T>. \\[with T = const int\\]"
  "the expression .!\\(is_const_v<T>\\) \\[with T = const int\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_append_only_array_element
  "no matching function for call to .mint_append_only<int \\[2\\]>\\(\\)."
  "required for the satisfaction of .AppendOnlyElement<T>. \\[with T = int\\[2\\]\\]"
  "the expression .!\\(is_array_v<T>\\) \\[with T = int\\[2\\]\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_append_only_pinned_element
  "use of deleted function .void fixy::AppendOnly<T>::append\\(Marker, const T&\\) &"
  "append moves the item into the log, and this element does not move: build it in place with append_with")
fixy_neg_compile_test(neg_mutation_append_only_throwing_move
  "use of deleted function .void fixy::AppendOnly<T>::append\\(Marker, const T&\\) & \\[with Marker = foundation::core::Alloc; T = ThrowingMove\\]"
  "append moves the item into the log, and this element does not move: build it in place with append_with")
fixy_neg_compile_test(neg_mutation_ordered_append_only_pinned_element
  "no matching function for call to .mint_ordered_append_only<Cell, ValueOfCell>\\(\\)."
  "required for the satisfaction of .OrderedLogElement<T>. \\[with T = Cell\\]"
  "the expression .!\\(is_base_of_v<foundation::Pinned<T>, T>\\) \\[with T = Cell\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_ordered_append_only_throwing_move
  "no matching function for call to .mint_ordered_append_only<ThrowingMove, ValueOfMove>\\(\\)."
  "required for the satisfaction of .OrderedLogElement<T>. \\[with T = ThrowingMove\\]"
  "the expression .is_nothrow_move_constructible_v<T> \\[with T = ThrowingMove\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_string
  "fixy::mint_atomic_monotonic\\(T\\) .with T = std::__cxx11::basic_string<char>."
  ".std::__cxx11::basic_string<char>. is not trivially copyable")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_user_copy
  "fixy::mint_atomic_monotonic\\(T\\) .with T = .[a-z]+.::Stamp."
  "..[a-z]+.::Stamp. is not trivially copyable")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_peek_shared
  "a counter of many writers has no thread that reads its own last store"
  "fixy::AtomicMonotonic<T, Writer, Cmp>::peek_relaxed\\(\\) const")
# The relaxed read of a counter of one writer takes the proof of that writer,
# and the counter takes no write of many writers.
fixy_neg_compile_test(neg_mutation_atomic_monotonic_peek_without_proof
  "use of deleted function"
  "the relaxed read of a counter of one writer takes the proof of that writer")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_shared_write_of_one_writer
  "use of deleted function"
  "AtomicMonotonic::advance: the counter takes no write of many writers")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_sole_step_shared
  "a counter of many writers has no one writer"
  "fixy::AtomicMonotonic<T, Writer, Cmp>::advance_sole_writer_from\\(const foundation::SoleWriterProof<Owner, Role>&, T, T\\)")
# The checked publish that steps a copy belongs to the one writer too.
fixy_neg_compile_test(neg_mutation_atomic_monotonic_copy_step_shared
  "a counter of many writers has no one writer for a copy to follow"
  "fixy::AtomicMonotonic<T, Writer, Cmp>::advance_sole_writer_from\\(const foundation::SoleWriterProof<Owner, Role>&, T, T, fixy::Monotonic<T, Cmp>&\\)")
# The publish of the one writer takes the proof of that writer, so two bodies
# that borrow one counter and hold no proof have no overload.
fixy_neg_compile_test(neg_mutation_atomic_monotonic_sole_step_without_proof
  "no matching function for call to"
  "::advance_sole_writer_from\\(const uint64_t&, long unsigned int\\)")
# A proof of quiescence, which each thread can make, is no proof of a door of
# a synchronized class, and neither is the share guard of a tag that the class
# does not declare.  A joined body cannot borrow the key of the owner.
fixy_neg_compile_test(neg_synchronized_door_quiescence_proof
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::bump\\(const fixy::thread::QuiescenceProof<.anonymous.::Counter>&\\)"
  "Counter::count_")
fixy_neg_compile_test(neg_synchronized_claim_door_foreign_guard
  "but a door of it is not const, takes no proof of the class"
  "failed: .anonymous.::Counter"
  "Counter::lend\\(\\)"
  "Counter::count_")
# A key of the class that each thread can build proves no one holder, so two
# bodies of run_joined that each build one do not pass the door.
fixy_neg_compile_test(neg_synchronized_door_open_thread_token
  "takes or gives a token of the class that each thread can build"
  "failed: .anonymous.::Counter"
  "Counter::bump\\(Key&\\)"
  "failed: .anonymous.::Counter::Key")
fixy_neg_compile_test(neg_joined_body_passes_owner_token
  "run_joined: the body captures .key."
  "OwnerKey&")
# The type of the counter names the proof of its writer, so the proof of
# another owner does not advance it.
fixy_neg_compile_test(neg_mutation_atomic_monotonic_foreign_proof
  "no matching function for call to"
  "::advance_sole_writer_from\\(foundation::SoleWriterProof<OtherOwner, OtherOwner::Role>, int, int\\)")
# The step of a copy from a named value is private to that publish.
fixy_neg_compile_test(neg_mutation_monotonic_checked_step_outside
  "is private within this context"
  "fixy/Mutation\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_load_with_an_order
  "use of deleted function"
  "the order of a read is in its name")
fixy_neg_compile_test(neg_mutation_atomic_monotonic_cas_with_an_order
  "no matching function for call to .*compare_exchange_advance_acq_rel"
  "candidate expects 2 arguments, 4 provided")
fixy_neg_compile_test(neg_mutation_write_once_non_null_not_pointer
  "required for the satisfaction of .SlotPointer<Ptr>. \\[with Ptr = int\\]"
  "the expression .is_pointer_v<Ptr> \\[with Ptr = int\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_member_pointer
  "required for the satisfaction of .SlotPointer<Ptr>. \\[with Ptr = int .[a-z]+.::Holder::\\*\\]"
  "the expression .is_pointer_v<Ptr> \\[with Ptr = int .[a-z]+.::Holder::\\*\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mutation_write_once_non_null_void_pointee
  "required for the satisfaction of .SlotPointer<Ptr>. \\[with Ptr = void\\*\\]"
  "the expression .is_object_v<typename std::remove_pointer<_Tp>::type> \\[with Ptr = void\\*\\]. evaluated to .false.")
# The slot takes its address from a Ref, so no lifetime start over bytes gives
# a slot with an address that no Ref named.
fixy_neg_compile_test(neg_mutation_write_once_non_null_start_as_array
  "no matching function for call to .start_as_array<Forged>"
  "satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::WriteOnceNonNull<int\\*>\\]")
fixy_neg_compile_test(neg_mutation_monotonic_comparator_not_ordering
  "required for the satisfaction of .MonotoneCarrier<T, Cmp>. \\[with T = unsigned int. Cmp = int\\]"
  "required for the satisfaction of .OrderOf<Cmp, T>. \\[with Cmp = int. T = unsigned int\\]")
fixy_neg_compile_test(neg_mutation_write_once_not_movable
  "fixy::mint_write_once\\(\\) \\[with T = .[a-z]+.::Pinned\\]"
  "required for the satisfaction of .move_constructible<T>. \\[with T = .[a-z]+.::Pinned\\]")

# ── The atom catalog ──────────────────────────────────────────────────
fixy_test(test_atom)

# The row check of the hardware-axis blocks (test/fixy/hw_axis_pins.h).
# Each fixture plants a block and a row that disagree, and the report
# names exactly the axis that disagrees.
fixy_neg_compile_test(neg_hw_pins_listed_axis_without_atom
  "static assertion failed: the hardware-axis block planted::site_hw holds no atom alias of the listed axis SimdIsa\\.  Restore the alias"
  "hw_axis_pins::pinned_row<\\^\\^planted::site_hw, fixy::Axis::SimdIsa, fixy::Axis::HwInstruction>::report")
fixy_neg_compile_test(neg_hw_pins_atom_on_unlisted_axis
  "static assertion failed: the hardware-axis block planted::site_hw holds an atom alias of the unlisted axis BarrierStrength\\.  Add the axis to its row\\."
  "hw_axis_pins::pinned_row<\\^\\^planted::site_hw, fixy::Axis::HwInstruction>::report")
fixy_neg_compile_test(neg_hw_pins_row_without_axis
  "static assertion failed: the row of the hardware-axis block planted::site_hw lists no axis, so it states nothing\\."
  "hw_axis_pins::pinned_row<\\^\\^planted::site_hw>::report")

# register_bits gives a width only for an ISA with a fixed register
# width.  SVE is scalable and Portable names no register, so a call for
# either is not a constant expression.
fixy_neg_compile_test(neg_simd_register_bits_of_a_scalable_isa
  "call to consteval function .fixy::atom::simd::register_bits\\(fixy::atom::simd::SimdIsa::Sve\\). is not a constant expression"
  "call to non-.constexpr. function .void fixy::atom::detail::simd_isa_has_no_fixed_register_width\\(\\).")
fixy_neg_compile_test(neg_simd_register_bits_of_portable
  "call to consteval function .fixy::atom::simd::register_bits\\(fixy::atom::simd::SimdIsa::Portable\\). is not a constant expression"
  "call to non-.constexpr. function .void fixy::atom::detail::simd_isa_has_no_fixed_register_width\\(\\).")
# The register width is a function that is not a template, so an explicit
# specialization of it that gives each ISA another width matches no
# template.
fixy_neg_compile_test(neg_simd_register_bits_specialized_trait
  "template-id .register_bits<>. for .consteval uint16_t fixy::atom::simd::register_bits\\(SimdIsa\\). does not match any template declaration"
  "neg_simd_register_bits_specialized_trait\\.cpp:12:[0-9]+: error:")

# ── The fn gate ───────────────────────────────────────────────────────
# The resolver, the silent strict defaults and what the gate refuses.
# The negative fixtures for the tiers are in the gate-fixture section.
fixy_test(test_fn)

# ── The collision rules ───────────────────────────────────────────────
# Ten live rules, and twenty-two registered against the axis they wait
# on.  The per-rule negative fixtures are in the hand corpus below.
fixy_test(test_collision)

# ── The corpus, the roles, the insights, the contexts ─────────────────
# Six refused combinations wired into tier 5, seven roles over the
# atoms, one generated insight provider per axis plus six by hand, and
# the five production contexts.  The per-entry negative fixtures are
# in the hand corpus below.
fixy_test(test_corpus)
fixy_test(test_role)
fixy_test(test_insights)
# test_ctx is foundation's sentinel for Ctx; this one is fixy's for
# the five named contexts.
fixy_test(test_contexts)

# ── The hand corpus ───────────────────────────────────────────────────
#
# One fixture per rule that can fire and one per corpus entry: eleven
# and six.  The other forty-three rule codes get none, and the reason is
# data rather than a claim — collision::rule_corpus records each as
# Pending (twenty-two, waiting on an axis with no atom, so no pack can
# trip them) or Absent (twenty-one, not implemented, each with the note
# saying what is missing).  test_collision.cpp pins that accounting, and
# the day a pending axis gains its first atom
# every_pending_axis_is_still_empty() fires and names the rules that
# then need a fixture here.
#
# Each fixture floors on three compiler-produced regexes: the tier-5
# reason, its own rule code or entry name — which fn's message carries
# because tier 5 reports which rule or entry refused the pack
# — and the GCC bullet naming the member that evaluated false.  None of
# the three appears in the fixture's own source, so the source echo
# cannot satisfy the gate.
#
# Three rules share two packs, and the fixtures say so in their own
# text: L007's premises (borrow x Row<Bg>) and R002's (coroutine x
# borrow) are each a special case of L002's (borrow x concurrent), so no
# pack isolates them.  The message lists every code a pack trips, which
# is what lets each of the three stand on its own.

# The refusal prints the code and the theorem of each rule that the pack
# trips.  The fixtures of L002, H002 and I002 also match the text of their
# theorem, so a refusal that drops the theorem fails three rules of three
# families.
set(_fixy_tier5_reason "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 5\\]: the combination is refused")
set(_fixy_tier5_member "::tier5_composition_ok_.+ evaluates to false")

fixy_neg_compile_test(neg_rule_l002_borrow_async
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) .*L002"
  "L002: borrow x async\\. A borrowed reference's lifetime is tied to the caller's frame"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_l007_borrow_bg_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) .*L007"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_r002_coroutine_borrow
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) .*R002"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_r003_coroutine_bg_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) R003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_m012_monotonic_concurrent
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) M012:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_p010_ghost_observable_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) P010:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_p002_ghost_vdso_call
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) P002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_t001_capability_unverified
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) T001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_t001_capability_strict_trust_pole
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) T001:"
  "fixy::fn<int, fixy::atom::capability_usage>::tier5_composition_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_rule_l006_linear_longjmp
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) L006:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_g002_thread_local_atomic
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) G002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d002_recursion_unbounded_cost
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d002_recursion_unstated_cost
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D002:"
  "${_fixy_tier5_member}")

# ── The regime family ─────────────────────────────────────────────────
#
# Six rules that could not fire until fixy/atoms/Regime.h gave Axis::Regime
# its first atoms.  Each fixture but one is isolated to its own code, which
# takes work rather than luck: H001's and H002's premises are both
# Absences (the Complexity and Refinement strict poles), so a bare
# `regime::hot` pack trips both, and every other fixture in this group
# carries a cost grade and a refinement witness specifically to silence
# them.  Without those atoms each fixture would floor on a code it does
# not claim.
#
# H003 reads Alloc and IO in the row of the binding, and not the cost, so
# its three fixtures state a constant cost.  One states Alloc, one states
# IO, and one states getpid, a system call that lifts IO and cannot block.
#
# S001 is the one fixture that is not isolated.  A stdio write lifts IO
# and Block, so H003 and W001 refuse a hot write too, and no pack can
# avoid them.  The regex names the three codes, so a fourth code or a
# missing one fails the fixture.
fixy_neg_compile_test(neg_rule_h001_hot_unstated_cost
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_h002_hot_no_witness
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H002:"
  "H002: hot x no refinement witness\\. A hot body buys its nanoseconds by assuming an invariant"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_h003_hot_alloc_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_h003_hot_io_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_h003_hot_io_syscall
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_h010_hot_bg_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H010:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_r001_coroutine_hot
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) R001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_s001_stdio_hot
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) H003, S001, W001:"
  "${_fixy_tier5_member}")

# ── The wait family ───────────────────────────────────────────────────
#
# Two rules that need fixy/atoms/Sync.h.  W001 reads a tier and the row
# that the whole pack lifts to, so three kinds of atom put Block there: a
# wait strategy that enters the kernel, a stated with<Block>, and a
# system call that can park the caller.  Each has its own fixture.
#
# W001's packs carry a cost grade and a refinement witness, like the
# regime fixtures above, so they floor on W001 rather than on H001 or H002.
# W002's does not need them: its premises are a Bg row and a spin, and
# neither H rule reads a tier the pack never names.
fixy_neg_compile_test(neg_rule_w001_hot_kernel_wait
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_w001_hot_block_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_w001_hot_blocking_syscall
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W001:"
  "${_fixy_tier5_member}")
# A wait on a descriptor lifts Block through the ThreadSync family, as a
# futex call does, so W001 refuses it with no edit to the rule.
fixy_neg_compile_test(neg_rule_w001_hot_epoll_wait
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_w002_bg_row_core_burning_spin
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W002:"
  "${_fixy_tier5_member}")

# ── The observability family ──────────────────────────────────────────
#
# Two rules on one axis, and they are two theorems rather than one read
# two ways.  B002 is the containment — an observability row must be a
# Subrow of the binding's effect row, because Observability names which
# part of the declared row is observation and is not a second row.  B001
# is the back-pressure trap the catalog already recorded for this axis,
# kept rather than overwritten because a rule code here is stable API.
#
# Each fixture's pack satisfies the other rule, which is what shows the
# two are independent: B002's pack has no Bg row, and B001's declares Bg
# on the Effect axis so its surface is contained.
fixy_neg_compile_test(neg_rule_b002_surface_outside_effect_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) B002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_b001_bg_surface_unbounded
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) B001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_b001_bg_surface_unstated_space
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) B001:"
  "fixy::fn<int, fixy::atom::with<foundation::effects::Effect::Bg>, fixy::atom::observe::surface<foundation::effects::Effect::Bg>, fixy::atom::cost_linear<8>, fixy::atom::as_public>::tier5_composition_ok_.+ evaluates to false")

# ── The hardware-instruction family ───────────────────────────────────
#
# Three rules over one chain, each read at one boundary.  V201 is the hot
# path against a tier at or above the timestamp read; V202 is the
# privileged tier against an effect row with no Init; V203 is a
# replay-deterministic payload against the timestamp tier, and it is the
# first fixture that refuses on the payload rather than the pack.  Each
# pack trips exactly one of the three, which the cells in
# test_collision.cpp pin the other way around.
fixy_neg_compile_test(neg_rule_v201_hot_tsc
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V201:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_v202_privileged_msr_no_init
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V202:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_v203_replay_tsc
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V203:"
  "${_fixy_tier5_member}")

# ── The barrier-strength family ───────────────────────────────────────
#
# One rule at one boundary of the chain: the hot path against a fence at
# or above seq_cst.  The pack carries a cost grade and a refinement
# witness so H001 and H002 stand down, and names no wait strategy and no
# hardware tier, so W001 and V201 do too.
fixy_neg_compile_test(neg_rule_v301_hot_seq_cst
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V301:"
  "${_fixy_tier5_member}")

# ── The memory-scope family ───────────────────────────────────────────
#
# One rule that reads two of the new axes together: a scope at or above
# Cluster against a fence below AcqRel.  The pack names no regime, so
# V301 stands down on the same strength axis.
fixy_neg_compile_test(neg_rule_v401_wide_scope_weak_fence
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V401:"
  "${_fixy_tier5_member}")

# ── The SIMD-ISA family ───────────────────────────────────────────────
#
# Two rules.  V101 refuses on the payload, as V203 does: a replay-
# deterministic band against an ISA pinned to one vendor trunk.  V402
# reads two axes of the pack, a trunk-pinned scope against a trunk-pinned
# ISA.  Neither fixture is hot, so the regime rules stand down.
fixy_neg_compile_test(neg_rule_v101_replay_pinned_isa
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V101:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_v101_replay_under_alloc_class
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V101:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_v402_scope_across_trunk
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) V402:"
  "${_fixy_tier5_member}")

# ── The floating-point-mode family ────────────────────────────────────
#
# Both rules refuse on the payload's
# replay claim against one setting of the product atom: F101 on
# reassociation, F102 on contraction across statements.  Each fixture's
# mode names one setting and leaves the other at its strict pole, which
# is what makes each trip exactly one of the two.
fixy_neg_compile_test(neg_rule_f101_replay_reassociate
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F101:"
  "${_fixy_tier5_member}")
# A fine grade of the payload claims no more than the row.  A Stack grade
# with Alloc in the row trips A001, and a SpinPause grade with Block in the
# row trips W004.
fixy_neg_compile_test(neg_rule_a001_stack_grade_with_alloc_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) A001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_w004_spin_grade_with_block_row
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W004:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f101_replay_under_another_band
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F101:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f102_replay_contract_fast
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F102:"
  "${_fixy_tier5_member}")

# ── Three rules whose premise is a grade ──────────────────────────────
#
# Each premise is a grade, so each rule fires structurally.  Two
# fixtures per rule, one per mismatch class that the rule reads, and each
# pack trips its rule alone.  The packs of S011 state a trust grade, so
# T001 stands down.  The packs of L003 name no suspension and no Bg row,
# so L002 stands down.
fixy_neg_compile_test(neg_rule_s011_capability_replay_pure
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) S011:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_s011_capability_replay_philox
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) S011:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d001_indirect_call_free_function_throws
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d001_indirect_call_member_function_throws
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d001_indirect_call_opaque_family
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_d001_indirect_call_ref_qualified_member
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) D001:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_l003_borrow_detached_spawn
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) L003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_l003_borrow_raw_clone
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) L003:"
  "${_fixy_tier5_member}")

# D001 and L003 read their axes through closed relations.  A grade that a
# relation does not name stops the build with one message, so a new atom
# on the axis cannot read as a call that cannot throw, or as a spawn that
# a join ties to the frame.  The catalog of atoms is closed, so each
# fixture reads the reader directly with a type of the shape of an atom.
fixy_neg_compile_test(neg_collision_call_shape_without_reading
  "call to non-.constexpr. function .void fixy::collision::detail::a_call_shape_grade_has_no_reading_in_call_shape_reading_\\(\\)."
  "neg_collision_call_shape_without_reading\\.cpp:16:")
fixy_neg_compile_test(neg_collision_protocol_without_reading
  "call to non-.constexpr. function .void fixy::collision::detail::a_protocol_grade_has_no_reading_in_protocol_reading_\\(\\)."
  "neg_collision_protocol_without_reading\\.cpp:16:")
# The pass of the premises reads the CallShape, the Protocol and the Trust
# grade of a binding through an assertion that names the relation to extend.
# Each fixture reads the assertion directly with a type of the shape of an
# atom, because a pack cannot hold such a type.
fixy_neg_compile_test(neg_collision_call_shape_reading_refused
  "static assertion failed: fixy/Collision\\.h: the CallShape grade of this binding has no reading in fixy::collision::detail::call_shape_reading_"
  "call_shape_reading_or_refuse_\\(\\) \\[with G = fixture::virtual_dispatch\\]")
fixy_neg_compile_test(neg_collision_protocol_reading_refused
  "static assertion failed: fixy/Collision\\.h: the Protocol grade of this binding has no reading in fixy::collision::detail::protocol_reading_"
  "protocol_reading_or_refuse_\\(\\) \\[with G = fixture::detached_thread\\]")
fixy_neg_compile_test(neg_collision_trust_level_refused
  "static assertion failed: fixy/Collision\\.h: the Trust grade of this binding has no level in fixy::collision::detail::trust_level_of_"
  "trust_level_or_refuse_\\(\\) \\[with G = fixture::unlisted_trust;")
# The check file of fixy/Collision.h walks each reader of the two namespaces
# of the header and asks for a cell.  The fixture plants a reader with no cell
# before the check file, and the check names it.
fixy_neg_compile_test(neg_collision_reader_without_cell
  "static assertion failed: .*HasPlantedReading"
  "checks/fixy/Collision\\.cpp:")
# The check file of fixy/collision/Report.h walks each declaration of the
# spawn family, which is a sample set outside the roster.  The fixture plants
# a template with no reading before the check file, and the check names it.
fixy_neg_compile_test(neg_collision_spawn_declaration_without_reading
  "static assertion failed: fixy/Collision\\.h: a declaration of fixy::atom::spawn has no reading in protocol_reading_"
  "the comparison reduces to .\\(\\^\\^fixy::atom::spawn::probe_unread_spawn == \\^\\^void\\).")

# The constant-time family and the failure family.  The constant-time
# claim is the Security grade atom::constant_time, and a failure is the
# payload std::expected<T, E> or the ControlFlow grade ctrl::throws<E>.
# Two fixtures per rule, one per mismatch class the rule reads, and each
# pack trips its rule alone.  The S010 packs also match the corpus entry
# staleness_secret_without_declassify, because a constant-time binding is
# classified; S010 is still the only collision rule each one trips.
fixy_neg_compile_test(neg_rule_f103_ct_rewrite_unrestricted
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F103:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f103_ct_rewrite_with_fast_contraction
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F103:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f104_ct_denormals_unnamed
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F104:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f104_ct_denormals_honoured
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F104:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f105_ct_subnormals_unnamed
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F105:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_f105_ct_subnormals_preserved
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) F105:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_e044_ct_coroutine
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) E044:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_e044_ct_control_flow_suspension
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) E044:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_s010_ct_stale_narrow
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) S010:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_s010_ct_stale_wide
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) S010:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i004_classified_coroutine_session
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I004:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i004_secret_control_flow_session
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I004:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i003_ct_returned_failure
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i003_ct_thrown_failure
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i002_returned_plain_error
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I002:"
  "I002: classified x a failure whose error type is not fixy::Secret\\. The error value leaves the classified binding"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i002_thrown_unseen_family
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I002:"
  "${_fixy_tier5_member}")
# A Result and an Option are failure paths, as the std spelling is.  An
# Option carries no error value, so only I003 reads it.
fixy_neg_compile_test(neg_rule_i003_ct_returned_result
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I003, I002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i003_ct_returned_option
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i002_returned_result_plain_error
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I002:"
  "${_fixy_tier5_member}")

# A declassification discharges I002 and I004 only on a channel that the
# mask of its policy names.  No policy names the failure channel, and a
# policy that names no channel leaves the send of a session classified.
fixy_neg_compile_test(neg_rule_i002_declassified_plain_error
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I002:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_i004_declassify_without_send_license
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) I004:"
  "${_fixy_tier5_member}")

# R004: a suspension, a live session handle and a frame that is not
# linear.  One fixture states the handle with the session atom and
# suspends on ControlFlow.  The other has a session handle as its payload
# and suspends on Reentrancy, so the rule reads the handle from the type.
fixy_neg_compile_test(neg_rule_r004_affine_frame_holds_live_handle
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) R004:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_r004_copy_frame_suspends_handle_payload
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) R004:"
  "${_fixy_tier5_member}")

# W003: the hot regime, a live session handle and no stated wait.  One
# fixture states the handle as an atom, and one carries it as the payload.
fixy_neg_compile_test(neg_rule_w003_hot_live_handle_unstated_wait
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W003:"
  "${_fixy_tier5_member}")
fixy_neg_compile_test(neg_rule_w003_hot_session_payload_unstated_wait
  "${_fixy_tier5_reason}"
  "Collision rule\\(s\\) W003:"
  "${_fixy_tier5_member}")

# The Security grade is read through one closed relation, which gives no
# class for a type that it does not name.  An atom on the axis that the
# relation does not name stops the build with one message, rather than
# reading as public.
fixy_neg_compile_test(neg_security_grade_without_class
  "the Security grade of this binding has no entry in fixy::atom::detail::security_class_answer_of_"
  "security_class_or_refuse_.+unlisted_level")
# The relation and its reading are functions that are not templates, so an
# explicit specialization of either matches no template.  The two
# readings of a class are concepts, and the template-id of a concept
# declares nothing.
fixy_neg_compile_test(neg_security_class_specialized_trait
  "template-id .security_class_answer_of_<>. for .consteval fixy::atom::detail::security_class_answer fixy::atom::detail::security_class_answer_of_\\(std::meta::info\\). does not match any template declaration"
  "neg_security_class_specialized_trait\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_security_class_value_specialized_trait
  "template-id .security_class_of<>. for .consteval fixy::atom::SecurityClass fixy::atom::security_class_of\\(std::meta::info\\). does not match any template declaration"
  "neg_security_class_value_specialized_trait\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_security_carrier_specialized_trait
  "template-id .IsClassifiedCarrier<fixy::atom::as_secret>. used as a declarator"
  "neg_security_carrier_specialized_trait\\.cpp:12:[0-9]+: error: too many template headers for .fixy::atom::IsClassifiedCarrier. \\(should be 0\\)")
fixy_neg_compile_test(neg_security_constant_time_specialized_trait
  "template-id .IsConstantTime<fixy::atom::as_secret>. used as a declarator"
  "neg_security_constant_time_specialized_trait\\.cpp:12:[0-9]+: error: too many template headers for .fixy::atom::IsConstantTime. \\(should be 0\\)")

# The six corpus entries.  Each floors on its entry name and on a phrase
# of the citation the entry carries, so a fixture cannot pass against an
# entry that lost its literature reference.
fixy_neg_compile_test(neg_corpus_classified_io
  "${_fixy_tier5_reason}"
  "Corpus entry classified_io_without_declassify"
  "Sabelfeld-Myers 2003")
fixy_neg_compile_test(neg_corpus_classified_bg
  "${_fixy_tier5_reason}"
  "Corpus entry classified_bg_without_declassify"
  "Smith-Volpano 1998")
fixy_neg_compile_test(neg_corpus_staleness_secret
  "${_fixy_tier5_reason}"
  "Corpus entry staleness_secret_without_declassify"
  "Hunt-Sands 2008")
fixy_neg_compile_test(neg_corpus_ghost_runtime_observable
  "${_fixy_tier5_reason}"
  "Corpus entry ghost_runtime_observable"
  "Spirit of Ghost Code")
fixy_neg_compile_test(neg_corpus_internal_io
  "${_fixy_tier5_reason}"
  "Corpus entry internal_io_without_declassify"
  "Bell-LaPadula 1973")
fixy_neg_compile_test(neg_corpus_internal_bg
  "${_fixy_tier5_reason}"
  "Corpus entry internal_bg_without_declassify"
  "Bell-LaPadula 1973")

# A declassification licenses the channels its policy names and no
# other.  The replay policy leaves an IO row classified, and an export
# policy leaves a Bg crossing classified.
fixy_neg_compile_test(neg_corpus_classified_io_replay_policy
  "${_fixy_tier5_reason}"
  "Corpus entry classified_io_without_declassify"
  "fixy::fn<int, fixy::atom::with<foundation::effects::Effect::IO>, fixy::atom::declassify<fixy::tags::secret_policy::AuthorizedReplay> >::tier5_composition_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_corpus_classified_bg_export_policy
  "${_fixy_tier5_reason}"
  "Corpus entry classified_bg_without_declassify"
  "fixy::fn<int, fixy::atom::with<foundation::effects::Effect::Bg>, fixy::atom::declassify<fixy::tags::secret_policy::AuditedLogging> >::tier5_composition_ok_.+ evaluates to false")

# An entry declared under fixy::corpus and left out of Entries refuses
# nothing, so the walk over the declarations names it.  The walk reads each
# nested namespace, and it names each class template outside
# fixy::corpus::detail, because it cannot tell whether a specialization of
# a template is an entry.
fixy_neg_compile_test(neg_corpus_entry_declared_not_joined
  "static assertion failed: fixy/Corpus\\.h: these declarations under fixy::corpus refuse nothing: fixy::corpus::forgotten_entry\\."
  "Name each entry in the Entries list")
fixy_neg_compile_test(neg_corpus_entry_in_nested_namespace
  "static assertion failed: fixy/Corpus\\.h: these declarations under fixy::corpus refuse nothing: fixy::corpus::extra::nested_entry\\."
  "Name each entry in the Entries list")
fixy_neg_compile_test(neg_corpus_entry_template
  "static assertion failed: fixy/Corpus\\.h: these declarations under fixy::corpus refuse nothing: template<int Variant> struct fixy::corpus::generated_entry\\."
  "so it refuses a class template outside fixy::corpus::detail")

# The tier chain itself: one message per bad pack.  fn asks the tiers in
# order and stops at the first failure, because a later tier's question
# is a hard error on a pack an earlier one refused — the uniqueness walk
# and every rule read each atom's `axis` member.  Before that gating a
# malformed atom produced the tier-2 message and thirty-eight
# diagnostics from inside the walks, and an unholdable payload produced
# the tier-1 message and six from `const void&`.  These three fixtures
# are what hold each tier to exactly one error.
fixy_neg_compile_test(neg_fn_tier1_unholdable_payload
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 1\\]"
  "fixy::fn<void>::tier1_payload_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_fn_tier2_malformed_atom
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]"
  "fixy::fn<int, .anonymous.::not_an_atom>::tier2_atoms_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_fn_tier4_duplicate_axis
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 4\\]"
  "The axis graded twice here is Usage"
  "fixy::atom::copy, fixy::atom::affine>::tier4_unique_ok_.+ evaluates to false")

# The shape of an axis decides tier 4.  Each Lattice axis of fixy/Axis.h
# carries one grade, so tier 4 refuses two atoms on it, and one fixture
# stands on each.  The fixtures of SyscallSurface and Stdio hold the
# refusal of two axes whose atoms can state a set, because no design for a
# set of atoms exists.  A Row axis takes the union of its atoms, and its
# two fixtures hold the refusal of one atom stated twice.
foreach(_lattice_axis
    security:Security lifetime:Lifetime provenance:Provenance trust:Trust representation:Representation
    complexity:Complexity precision:Precision space:Space mutation:Mutation regime:Regime size:Size
    synchronization:Synchronization fp_mode:FpMode syscall_surface:SyscallSurface control_flow:ControlFlow
    call_shape:CallShape stack_use:StackUse global_state:GlobalState stdio:Stdio hw_instruction:HwInstruction
    barrier_strength:BarrierStrength simd_isa:SimdIsa memory_scope:MemoryScope)
  string(REPLACE ":" ";" _lattice_parts "${_lattice_axis}")
  list(GET _lattice_parts 0 _lattice_file)
  list(GET _lattice_parts 1 _lattice_name)
  fixy_neg_compile_test(neg_fn_tier4_pair_on_${_lattice_file}
    "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 4\\]: an axis carries one grade"
    "The axis graded twice here is ${_lattice_name}, and fixy::duplicate_atom_on<Axis> carries its insight")
endforeach()
fixy_neg_compile_test(neg_fn_tier4_effect_atom_twice
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 4\\]: a Row axis takes the union of its atoms"
  "The axis that names one atom twice here is Effect, and fixy::duplicate_atom_on<Axis> carries its insight")
fixy_neg_compile_test(neg_fn_tier4_observability_atom_twice
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 4\\]: a Row axis takes the union of its atoms"
  "The axis that names one atom twice here is Observability, and fixy::duplicate_atom_on<Axis> carries its insight")

# The Usage grade decides the copies of a binding.  The strict pole is the
# linear grade, so a binding with no Usage atom has no copy, and a binding
# at the affine grade has no copy assignment.
fixy_neg_compile_test(neg_fn_linear_copied
  "use of deleted function .fixy::fn<Type, Atoms>::fn\\(const fixy::fn<Type, Atoms>&\\) requires ! fixy::fn<Type, Atoms ...>::admits_copy \\[with Type = int; Atoms = \\{\\}\\]."
  "the Usage grade of this binding uses its value at most one time, so the binding has no copy")
fixy_neg_compile_test(neg_fn_affine_copy_assigned
  "use of deleted function .fixy::fn<Type, Atoms>& fixy::fn<Type, Atoms>::operator=\\(const fixy::fn<Type, Atoms>&\\) requires ! fixy::fn<Type, Atoms ...>::admits_copy \\[with Type = int; Atoms = \\{fixy::atom::affine\\}\\]."
  "the Usage grade of this binding uses its value at most one time, so the binding has no copy")

# A default binding holds Type{}, which no mint admitted.  A pack that
# names an atom states a fact about the value or grants a right over it, so
# it has no default constructor: one fixture for a fact, one for a right.
fixy_neg_compile_test(neg_fn_default_refined_binding
  "use of deleted function .fixy::fn<Type, Atoms>::fn\\(\\) requires ! fixy::fn<Type, Atoms ...>::admits_default \\[with Type = int; Atoms = \\{fixy::atom::refined_with<fixy::IsPositive>\\}\\]."
  "a default binding would hold Type\\{\\}, which no mint admitted")
# The mint of a refined pack takes a Refined of the predicate of the pack, so
# the type of the argument carries the fact.  A plain payload and a Refined of
# a different predicate do not reach it.
fixy_neg_compile_test(neg_fn_refined_plain_payload
  "no matching function for call to .mint_fn<int, fixy::atom::refined_with<fixy::IsPositive> >\\(const int&\\)."
  "required for the satisfaction of .IsUnrefinedBinding<")
fixy_neg_compile_test(neg_fn_refined_other_predicate
  "no matching function for call to .mint_fn<int, fixy::atom::refined_with<fixy::IsPositive> >\\(const fixy::Refinement<fixy::IsNonZero\\(\\), int, false>&\\)."
  "required for the satisfaction of .IsRefinedProofOf<")
# The role mint has the same two doors.  A role that states a refinement
# takes no Refined of a different predicate, and an alias that names the
# payload itself is no role.
fixy_neg_compile_test(neg_fn_role_refined_other_predicate
  "no matching function for call to .mint_fn_for<template<class T> using \\{anonymous\\}::positive_count"
  "required for the satisfaction of .IsRefinedProofForRole<")
fixy_neg_compile_test(neg_fn_role_refined_not_a_role
  "no matching function for call to .mint_fn_for<template<class T> using \\{anonymous\\}::bare_payload = T>"
  "required for the satisfaction of .IsRoleFor<")
fixy_neg_compile_test(neg_fn_default_copy_binding
  "use of deleted function .fixy::fn<Type, Atoms>::fn\\(\\) requires ! fixy::fn<Type, Atoms ...>::admits_default \\[with Type = int; Atoms = \\{fixy::atom::copy\\}\\]."
  "a default binding would hold Type\\{\\}, which no mint admitted")
# Bytes hold a payload and no proof, so no bit copy builds a binding that
# states a predicate: one fixture for the linear grade, one for a grade that
# copies and carries no linear mark.
fixy_neg_compile_test(neg_fn_refined_bit_cast
  "no matching function for call to .bit_cast<fixy::fn<int, fixy::atom::refined_with<fixy::IsPositive> > >\\(int\\)."
  "required for the satisfaction of .(BitValid|DecodableFrom)<")
fixy_neg_compile_test(neg_fn_refined_copy_bit_cast
  "no matching function for call to .bit_cast<fixy::fn<int, fixy::atom::refined_with<fixy::IsPositive>, fixy::atom::copy> >\\(int\\)."
  "required for the satisfaction of .(BitValid|DecodableFrom)<")

# ── The gate fixtures and the generated TU ────────────────────────────
#
# The hand corpus stands a fixture on each rule and each corpus entry,
# which is the tier-5 half.  This is the rest of the gate: the doors a reader walks into on
# the way to tier 5, and the combinatorial claims that are universal over
# the atom catalog rather than one file per case.
#
# The duplicate-axis fixture above gained a third regex in the same
# commit, because tier 4's message now spells the axis the pack graded
# twice — "The axis graded twice here is Usage" — instead of naming the
# template that names it.  first_duplicated_axis_ always returned an axis
# rather than a pack position; tier4_message_ in fixy/Reject.h is what
# spends that, the way tier5_message_ spends the rule codes.
#
# The eight hand fixtures are the cases not already covered elsewhere in
# this tree; the ones that were are listed in the commit message with the
# fixture that covers each, so this block does not duplicate them.  Two
# deserves naming here because the reason it is here is a gap rather
# than a choice:
#
#   neg_secret_transform_returns_reference is the Secret escape that
#   does not go through declassify.  Secret has no other public reader,
#   so transform is the only route, and a mapping function returning a
#   reference is the only way to walk around the policy tag.
fixy_neg_compile_test(neg_fn_ctad_attempt
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 0\\]"
  "fn_ctad_blocked_use_mint_fn>::tier0_not_ctad_sentinel_.+ evaluates to false"
  "no matching function for call to .fixy::fn<fixy::detail::ctad::fn_ctad_blocked_use_mint_fn>::fn\\(")

# Four payload shapes against one tier.  The second regex is what makes
# them four fixtures rather than four copies: each floors on the offending
# type as the compiler spells it, so a fixture cannot pass by tripping a
# sibling's case.
fixy_neg_compile_test(neg_fn_payload_array
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 1\\]"
  "fixy::fn<int \\[4\\]>::tier1_payload_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_fn_payload_reference
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 1\\]"
  "fixy::fn<int&>::tier1_payload_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_fn_payload_const
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 1\\]"
  "fixy::fn<const int>::tier1_payload_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_fn_payload_function
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 1\\]"
  "fixy::fn<int\\(\\)>::tier1_payload_ok_.+ evaluates to false")

# A role is an alias for a whole binding, so writing one inside a pack
# asks for a grade that is itself a binding.  The second regex floors on
# the expansion, which is how a reader sees what they actually wrote.
fixy_neg_compile_test(neg_fn_role_alias_as_atom
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]"
  "fixy::fn<int, fixy::fn<int, fixy::atom::copy> >::tier2_atoms_ok_.+ evaluates to false")

# The context gate, refused at the call site rather than inside the body.
# Both regexes name the row and the context in the compiler's own fully
# qualified spelling, which the fixture writes as `fe::` throughout, so
# neither can be satisfied by the quoted source.
fixy_neg_compile_test(neg_role_io_row_under_foreground_ctx
  "required for the satisfaction of .CtxAdmitsBinding<Ctx, Bound>."
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::IO>. R2 = foundation::effects::Row<>")

# The same gate reads the lifts of the atoms.  Each pack states no Effect
# atom, so its Effect grade is the empty row, and the atom alone puts the
# effect in the row the binding requires.  The second regex names that
# row and the row of the context, so each fixture fails for the one
# effect the context lacks: Block for the futex call, IO for the read of
# process state.
fixy_neg_compile_test(neg_fn_futex_row_under_compile_ctx
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::Block, foundation::effects::Effect::Nondet>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>")
fixy_neg_compile_test(neg_fn_io_syscall_row_under_drain_ctx
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Nondet>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>")
# A stdio write lifts IO and Block.  The context holds Block and not IO,
# so the fixture fails for IO alone.
fixy_neg_compile_test(neg_fn_stdio_row_under_block_ctx
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Block>")

# The same lift, pointing the other way.  An atom::with in an os mint
# pack widens the row the context has to admit, and this is the fixture
# for that direction: before with<Es...> lifted, the pack failed one
# conjunct earlier because the atom could not be folded at all.  The
# second regex is the folded row itself, IO and Block from the mode atom
# and Bg from the with atom, which is the evidence that the fold reached
# it.
fixy_neg_compile_test(neg_os_fs_mint_file_at_with_atom_widens_required_row
  "required for the satisfaction of .CtxAdmitsAtomRow<Ctx, Atoms ...>."
  "R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Bg>")
#   Both refusals are constraints, so the diagnostic names the
#   concept that failed and the atomic expression that decided it, and
#   Secret<int&> is never named because deduction stops before the
#   trailing return type.
fixy_neg_compile_test(neg_secret_transform_returns_reference
  "no matching function for call to .fixy::Secret<int>::transform\\("
  "required for the satisfaction of .TransformReturnsByValue<F, T>."
  "the expression .!\\(is_reference_v<decltype\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*>\\)\\(\\)\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*&&>\\)\\(\\)\\)\\)>\\) \\[with F = .*T = int\\]. evaluated to .false.")
fixy_neg_compile_test(neg_secret_transform_returns_void
  "no matching function for call to .fixy::Secret<int>::transform\\("
  "required for the satisfaction of .TransformReturnsNonVoid<F, T>."
  "the expression .!\\(is_void_v<decltype\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*>\\)\\(\\)\\(\\(declval<[A-Za-z_][A-Za-z0-9_]*&&>\\)\\(\\)\\)\\)>\\) \\[with F = .*T = int\\]. evaluated to .false.")
fixy_neg_compile_test(neg_secret_transform_takes_payload_by_value
  "use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = .*T = int\\]."
  "Secret_TransformCopiesPayload")
fixy_neg_compile_test(neg_secret_transform_takes_payload_by_value_generic
  "use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = .*T = long unsigned int\\]."
  "Secret_TransformCopiesPayload")
fixy_neg_compile_test(neg_secret_transform_takes_payload_by_converted_reference
  "use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = .*T = int\\]."
  "Secret_TransformCopiesPayload")
fixy_neg_compile_test(neg_secret_transform_with_two_call_operators
  "use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = .anonymous.::TwoCalls. T = int\\]."
  "Secret_TransformCopiesPayload")
# A callable of transform writes no object outside it.  A capture by
# reference of an object of the caller and a capture of this could take the
# payload out with no declassify<Policy>(), so each meets the deleted form.
fixy_neg_compile_test(neg_secret_transform_writes_reference_capture
  "neg_secret_transform_writes_reference_capture\\.cpp:11:[0-9]+: error: use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = main\\(\\)::<lambda\\(const int&\\)>. T = int\\]."
  "Secret_TransformWritesOutside")
fixy_neg_compile_test(neg_secret_transform_writes_this_capture
  "neg_secret_transform_writes_this_capture\\.cpp:14:[0-9]+: error: use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = .anonymous.::Session::rotate\\(fixy::Secret<int>&&\\)::<lambda\\(const int&\\)>. T = int\\]."
  "Secret_TransformWritesOutside")
# A callable that holds a token by value meets the linear twin of transform,
# and no other twin.
fixy_neg_compile_test(neg_secret_transform_holds_a_linear_value
  "use of deleted function .void fixy::Secret<T>::transform\\(F&&\\) && \\[with F = main\\(\\)::<lambda\\(int&&\\)>. T = int\\]."
  "the body holds a linear value by value, and the door calls it with no consume")
# A callable of derive writes no object outside it, as a callable of
# transform does.  A capture by reference of an object of the caller meets
# the refused twin of derive.
fixy_neg_compile_test(neg_secret_derive_writes_reference_capture
  "use of deleted function .void fixy::Secret<T>::derive\\(F&&\\) const & \\[with F = main\\(\\)::<lambda\\(const int&\\)>. T = int\\]."
  "Secret_DeriveRefused")
# A callable that holds a token by value meets the linear twin of derive,
# and not the refused twin.
fixy_neg_compile_test(neg_secret_derive_holds_a_linear_value
  "use of deleted function .void fixy::Secret<T>::derive\\(F&&\\) const & \\[with F = main\\(\\)::<lambda\\(const int&\\)>. T = int\\]."
  "the body holds a linear value by value, and the door calls it with no consume")

# The combinatorial half, as one walk over the atom catalog.
# Registered as a positive test: the claims are static_asserts, so the
# build failing is the failure, and the run prints the shape of the input
# set — how many atoms were walked, how many are refused alone and which
# they are, how many axes contributed a same-axis pair, how many atoms
# carry a lift — so a reader can judge whether the walk covered anything.
# The walk has eight parts, and each part is a source file of the one
# executable, so that no translation unit compiles for long.
fixy_test(rejections_generated rejections_generated.cpp rejections_generated_0.cpp rejections_generated_1.cpp
  rejections_generated_2.cpp rejections_generated_3.cpp rejections_generated_4.cpp rejections_generated_5.cpp
  rejections_generated_6.cpp rejections_generated_7.cpp)

# A cv-qualified atom fails the same-as clause of IsAtom; the compiler
# names the clause and the two types it compared.
fixy_neg_compile_test(neg_atom_cv_qualified_rejected
  "constraints not satisfied"
  "required for the satisfaction of .IsAtom<G>. \\[with G = const fixy::atom::affine\\]"
  ".const struct fixy::atom::affine. is not the same as .struct fixy::atom::affine.")

# Each family roster is a hand list, and the walk in the check file of
# its header reads the family namespace to catch an atom the list omits.
# The fixture plants one in two families and runs the two walks, so the
# refusal is shown to be per-namespace.
fixy_neg_compile_test(neg_atom_family_namespace_unrostered
  "static assertion failed: fixy/atoms/Ctrl\\.h: an atom declared in fixy::atom::ctrl is missing from ctrl_atom_roster"
  "static assertion failed: fixy/atoms/Stack\\.h: an atom declared in fixy::atom::stack is missing from stack_atom_roster")

# The check file of fixy/collision/Report.h holds the relation between the
# rosters and all_atom_roster in two checks, and the walk units compile it
# after each header (test/layer/walk-checks.txt).  Each fixture plants one
# offender and one look-alike before the check file.  The diagnostic must
# name the offender and only the offender.
fixy_neg_compile_test(neg_atom_roster_declared_not_joined
  "static assertion failed: fixy/collision/Report\\.h: the atom-population relation: declared in fixy::atom::detail and NOT joined"
  "check reads: probe_orphan_atom_roster\\.  Join each at the all_atom_roster alias in include/fixy/Collision\\.h")
fixy_neg_compile_test(neg_atom_roster_sample_set_joined
  "static assertion failed: fixy/collision/Report\\.h: the atom-population relation: these sample sets ARE joined"
  "fixy::collision::all_atom_roster: probe_wrong_atom_samples\\.  A sample set is a set of INSTANTIATIONS")

# A ladder family gives one atom to each enumerator of its enum, and the
# walk in fixy/Atom.h counts the claims on each enumerator.  The roster of
# the fixture has one atom for each enumerator, but it names warm two
# times and cold not at all.
fixy_neg_compile_test(neg_atom_ladder_enumerator_claimed_twice
  "static assertion failed: a regime roster that names warm two times claims each tier once"
  "the comparison reduces to .\\(0 == 1\\).")

# A final type that derives atom_base but names no axis fails the
# requires-expression of IsAtom on `G::axis`.
fixy_neg_compile_test(neg_atom_without_axis_rejected
  "constraints not satisfied"
  "required for the satisfaction of .IsAtom<G>."
  "the required expression .G::axis. is invalid")

# The catalog of atoms is closed.  A type with the whole shape of an atom
# is refused when it is declared outside fixy::atom and its families,
# and when it is declared in a file other than the one that seals its
# namespace.  Two fixtures refuse the namespace and two refuse the file.
fixy_neg_compile_test(neg_atom_forged_in_user_namespace
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "fixy::fn<int, user_code::forged_usage>::tier2_atoms_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_atom_forged_in_spoof_namespace
  "static assertion failed"
  "atom_refusal_of_\\(.*\\(\\^\\^ G\\) == fixy::atom::detail::atom_refusal::none \\[with G = user_code::fixy::atom::forged_effect\\]. evaluated to .false.")
fixy_neg_compile_test(neg_atom_planted_in_family
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "fixy::fn<int, fixy::atom::sync::planted_wait>::tier2_atoms_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_atom_specialized_outside_its_header
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "fixy::fn<int, fixy::atom::stdio::write<user_code::private_stream> >::tier2_atoms_ok_.+ evaluates to false")
# A unit that does not include the header of a family can declare the seal
# of the family and its own atoms in one file.  fixy/Atom.h names the header
# of each family, so a seal in any other file admits no atom.
fixy_neg_compile_test(neg_atom_forged_seal_in_family
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "refused because the seal of its namespace is declared in a file other than the header that fixy/Atom.h names for the family")
# The name of an atom is its key in the row hash, so IsAtom refuses an
# atom whose argument has no stable identity: a closure type, and a class
# with internal linkage.  The strict Refinement pole is no witness, so
# refined_with refuses it as its predicate.
fixy_neg_compile_test(neg_atom_refined_with_closure_predicate
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "The type fixy::atom::refined_with<<lambda\\(int\\)> > appears in a fixy::fn pack but is not an atom"
  "refused because an argument names a closure type, an unnamed class or an entity with internal linkage")
# IsAtom calls the refusal function itself, so a translation unit cannot
# put a verdict of no refusal in front of the reads for a closure atom.
fixy_neg_compile_test(neg_atom_verdict_forged
  "neg_atom_verdict_forged\\.cpp:[0-9]+:[0-9]+: error: expected initializer before .<. token"
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "refused because an argument names a closure type, an unnamed class or an entity with internal linkage")
fixy_neg_compile_test(neg_atom_from_source_internal_linkage
  "static assertion failed: fixy::fn<Type, Atoms...> \\[tier 2\\]: every entry in the pack must be an atom of the closed catalog"
  "The type fixy::atom::from_source<.anonymous.::private_source> appears in a fixy::fn pack but is not an atom"
  "refused because an argument names a closure type, an unnamed class or an entity with internal linkage")
fixy_neg_compile_test(neg_atom_refined_with_vacuous_predicate
  "template constraint failure for .template<class Pred> +requires +IsRefinementPredicate<Pred> struct fixy::atom::refined_with."
  "the expression .!is_vacuous_predicate_.+ \\[with Pred = fixy::pole::pred::True\\]. evaluated to .false.")
# A conjunction of no predicates holds for each value too, so refined_with
# refuses it as it refuses the strict pole.  A predicate whose call cannot
# run on the payload refines nothing there, and tier 5 refuses the binding.
fixy_neg_compile_test(neg_atom_refined_with_all_of_empty
  "template constraint failure for .template<class Pred> +requires +IsRefinementPredicate<Pred> struct fixy::atom::refined_with."
  "the expression .!is_vacuous_predicate_.+ \\[with Pred = fixy::refined_algebra::AllOf<>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_atom_refined_with_no_call_operator
  "${_fixy_tier5_reason}"
  "The predicate of refined_with has no sealed call on the payload int"
  "fixy::atom::refined_with<parser_bounds_proved> >::tier5_composition_ok_.+ evaluates to false")
fixy_neg_compile_test(neg_atom_refined_with_wrong_argument_type
  "${_fixy_tier5_reason}"
  "The predicate of refined_with has no sealed call on the payload int"
  "fixy::atom::refined_with<ratio_is_non_negative> >::tier5_composition_ok_.+ evaluates to false")
# within states the life of a value, and tier 5 asks that each borrow in the payload
# outlives it.  The atom takes only a life of foundation/core/Life.h.
fixy_neg_compile_test(neg_fn_within_shorter_borrow
  "${_fixy_tier5_reason}"
  "The payload foundation::core::Ref<const int, neg_fn_within_shorter_borrow_types::BufferTag> holds a borrow that can end before the life that within states")
fixy_neg_compile_test(neg_fn_within_view_payload
  "${_fixy_tier5_reason}"
  "The payload neg_fn_within_view_payload_types::Frame holds a borrow that can end before the life that within states")
fixy_neg_compile_test(neg_atom_within_no_life
  "template constraint failure for .template<class Span> +requires +Life<Span> struct fixy::atom::within."
  "is_life_.+ \\[with Brand = neg_atom_within_no_life_types::PlainTag\\]. evaluated to .false.")
# The answer of tier 5 on the predicate comes through alias templates and
# concepts, which have no specialization.  A unit that states the answer
# yes in an explicit specialization of the concept is refused by the
# language, and tier 5 still refuses the binding.  The fixture writes the
# specialization as a variable template, the form that the parse kit of the
# guard reads.  The compiler then reads a new variable of the namespace of
# the base, so the rule base-namespace gives the third error.
fixy_neg_compile_test(neg_reject_forged_refinement_on_payload
  "neg_reject_forged_refinement_on_payload\\.cpp:13:[0-9]+: error: template-id .RefinementDefinedOnPayload<int, fixy::atom::refined_with<parser_bounds_proved> >. used as a declarator"
  "neg_reject_forged_refinement_on_payload\\.cpp:13:[0-9]+: error: too many template headers for .fixy::RefinementDefinedOnPayload."
  "neg_reject_forged_refinement_on_payload\\.cpp:13:[0-9]+: error: this file declares .fixy::RefinementDefinedOnPayload. in a namespace of the base, outside the base"
  "The predicate of refined_with has no sealed call on the payload int")
# Tier 5 reads the grade of the pack from the sealed record of the pack, and
# not through the class template collision::grades.  A unit that states the
# grades of its pack in a specialization of the class template is refused by
# the rule specialization-home, and tier 5 still refuses the binding.
fixy_neg_compile_test(neg_reject_forged_grades
  "neg_reject_forged_grades\\.cpp:19:[0-9]+: error: this file specializes the template .fixy::collision::grades. outside its home .include/fixy/Collision\\.h."
  "${_fixy_tier5_reason}"
  "The predicate of refined_with has no sealed call on the payload int")

# The declassification policies are closed the same way: the namespace
# and the file of the declaration, read by IsDeclassificationPolicy.
fixy_neg_compile_test(neg_declassify_forged_policy
  "template constraint failure for .template<class Policy>  requires  IsDeclassificationPolicy<Policy> struct fixy::atom::declassify."
  "is_catalog_policy_.+\\[with Policy = user_code::forged_release\\]. evaluated to .false.")
fixy_neg_compile_test(neg_declassify_policy_planted_in_catalog
  "template constraint failure for .template<class Policy>  requires  IsDeclassificationPolicy<Policy> struct fixy::atom::declassify."
  "is_catalog_policy_.+\\[with Policy = fixy::tags::secret_policy::PlantedRelease\\]. evaluated to .false.")

# The syscall atoms are closed over the catalog of fixy/atoms/Syscall.h.
# A call id or a family that a cast makes from a number outside the
# catalog is refused at the constraint of its atom.
fixy_neg_compile_test(neg_syscall_per_outside_the_catalog
  "template constraint failure for .template<fixy::atom::syscall::SyscallId Id>  requires  is_catalogued_call_\\(fixy::atom::syscall::SyscallId\\)\\(Id\\) struct fixy::atom::syscall::per."
  "is_catalogued_call_\\(fixy::atom::syscall::SyscallId\\)\\(Id\\) \\[with Id = \\(fixy::atom::syscall::SyscallId\\)99\\]. evaluated to .false.")
fixy_neg_compile_test(neg_syscall_family_outside_the_chain
  "template constraint failure for .template<fixy::atom::syscall::SyscallFamily F>  requires  is_catalogued_family_\\(fixy::atom::syscall::SyscallFamily\\)\\(F\\) struct fixy::atom::syscall::family."
  "is_catalogued_family_\\(fixy::atom::syscall::SyscallFamily\\)\\(F\\) \\[with F = \\(fixy::atom::syscall::SyscallFamily\\)10\\]. evaluated to .false.")

# ── Fixy/Refined.h ────────────────────────────────────────────────────

fixy_test(test_refined)
fixy_test(test_refined_chain_attack)

# An alignment is a power of two that is not zero.  The test of Aligned
# reads the address under the mask N - 1, and the rule aligned_weakens
# proves Aligned<3> from Aligned<6>, which address 2 refutes.
fixy_neg_compile_test(neg_refined_aligned_not_power_of_two
  "template constraint failure for .template<long unsigned int Alignment> +requires +IsAlignment<Alignment> struct fixy::Aligned."
  "the expression .\\(Alignment & Alignment - 1\\) == 0 \\[with Alignment = 6\\]. evaluated to .false.")
fixy_neg_compile_test(neg_refined_aligned_zero
  "template constraint failure for .template<long unsigned int Alignment> +requires +IsAlignment<Alignment> struct fixy::Aligned."
  "the expression .Alignment != 0 \\[with Alignment = 0\\]. evaluated to .false.")

# A refinement of a reference would state a fact of an object that its owner can
# change or end after the check, so each refinement holds a value.
fixy_neg_compile_test(neg_refined_of_a_reference
  "static assertion failed: fixy::Refined holds a value of its own, so the refined type is an object type"
  "The owner of a referenced object can change it after the check: refine a copy of the value")
fixy_neg_compile_test(neg_sealed_refined_of_a_reference
  "static assertion failed: fixy::Refined holds a value of its own, so the refined type is an object type"
  "The owner of a referenced object can change it after the check: refine a copy of the value")

# The checked mint carries CRUCIBLE_PRE(Pred(v)); a refused value in a
# constant expression reaches the macro's consteval trap through the
# mint, and the expansion note names the macro inside Refined.h.
fixy_neg_compile_test(neg_refined_predicate_fails_at_consteval_mint
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::mint_refined<.*, int>\\(-1\\)."
  "fixy/Refined\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# A move of a refinement leaves the source with the value that the move of
# its payload leaves there.  A payload whose move clears its source would
# leave a source that the predicate refuses, so its refinement does not move.
fixy_neg_compile_test(neg_refined_member_move_clears_source
  "use of deleted function .*Refinement\\(fixy::Refinement<Pred, T, Sealed>&&\\)"
  "the move of the refined value changes its source")
fixy_neg_compile_test(neg_refined_assign_clears_source
  "use of deleted function .*operator=\\(fixy::Refinement<Pred, T, Sealed>&&\\)"
  "the move of the refined value changes its source")

# The constant mint runs the predicate on its template argument in its gate,
# so a refused constant does not compile, also in a default member
# initializer, and a predicate that does not take the type fails first.
fixy_neg_compile_test(neg_refined_constant_refused
  "no matching function for call to .mint_refined_constant<"
  "required for the satisfaction of .AdmittedConstant<Pred, Value>.")
fixy_neg_compile_test(neg_refined_constant_predicate_not_invocable
  "no matching function for call to .mint_refined_constant<fixy::non_empty, 4>\\(\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, decltype \\(Value\\)>.")

# non_negative ⇒ positive is not a member of admitted_implications, and
# the edge the fixture declares elsewhere is inert, so the constrained
# weakening fails its constraint and the note shows PredicateImplies false.
fixy_neg_compile_test(neg_refined_implication_not_admitted
  "constraints not satisfied"
  "required for the satisfaction of .PredicateImplies<P, Q>. \\[with P = fixy::IsNonNegative\\{\\}; Q = fixy::IsPositive\\{\\}\\]"
  "the expression .predicate_implies\\(.* evaluated to .false.")

# fixy/Refined.h does not include the relation of fixy/PredicateImplies.h,
# so a unit that names the relation with fixy/Refined.h alone finds no
# declaration.
fixy_neg_compile_test(neg_refined_relation_not_in_the_interface
  ".PredicateImplies. is not a member of .fixy."
  "neg_refined_relation_not_in_the_interface\\.cpp:9:[0-9]+: error:")

# The relation holds a seal that counts every member at the foot of the
# header.  An edge or a rule added after it stops the build at the first
# implication query that reads the seal after it.
fixy_neg_compile_test(neg_refined_edge_after_the_header
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .fixy::refined::predicate_implies\\(\\^\\^fixy::refined::predicate_t<fixy::InRange<0, 7>\\(\\)>, \\^\\^fixy::refined::predicate_t<fixy::IsPositive\\(\\)>\\).")
fixy_neg_compile_test(neg_refined_rule_after_the_header
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .fixy::refined::predicate_implies\\(\\^\\^fixy::refined::predicate_t<fixy::BoundedBelow<2>\\(\\)>, \\^\\^fixy::refined::predicate_t<fixy::IsNonZero\\(\\)>\\).")

# The closure and each rule are functions at namespace scope that are not
# templates, so an explicit specialization that forges an implication
# matches no template.
fixy_neg_compile_test(neg_refined_implies_specialized
  "template-id .predicate_implies<>. for .consteval bool fixy::refined::predicate_implies\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_refined_implies_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_refined_rule_specialized
  "template-id .bounded_above_weakens<>. for .consteval fixy::refined::rule_verdict fixy::refined::admitted_implications::bounded_above_weakens\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_refined_rule_specialized\\.cpp:12:[0-9]+: error:")

# The seal of a predicate.  A unit can specialize a predicate class
# template, a member template of a predicate class, and a member of a
# predicate instance.  The seal reads the file of each declaration on the
# path of a call, and the mint, each combinator and the relation stop the
# build when one stands outside the file of its class.
fixy_neg_compile_test(neg_refined_predicate_class_specialized
  "no matching function for call to .mint_refined<fixy::in_range<1, 4096> >\\(int\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::InRange<1, 4096>\\{\\}; T = int\\]"
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is fixy::InRange<1, 4096> in [^ ]*neg_refined_predicate_class_specialized\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_refined_predicate_partial_specialized
  "no matching function for call to .mint_refined<fixy::bounded_above<4096> >\\(int\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::BoundedAbove<4096>\\{\\}; T = int\\]"
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is fixy::BoundedAbove<4096> in [^ ]*neg_refined_predicate_partial_specialized\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_refined_predicate_call_specialized
  "no matching function for call to .mint_refined<fixy::positive>\\(int\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::IsPositive\\{\\}; T = int\\]"
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is constexpr bool fixy::IsPositive::operator\\(\\)\\(const V&\\) const \\[with V = int\\] in [^ ]*neg_refined_predicate_call_specialized\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_refined_predicate_instance_call_specialized
  "no matching function for call to .mint_refined<fixy::in_range<1, 9> >\\(int\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::InRange<1, 9>\\{\\}; T = int\\]"
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is constexpr bool fixy::InRange<Lo, Hi>::operator\\(\\)\\(const V&\\) const \\[with V = int; auto Lo = 1; auto Hi = 9\\] in [^ ]*neg_refined_predicate_instance_call_specialized\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_refined_combinator_names_specialized_predicate
  "no matching function for call to .mint_refined<fixy::refined_algebra::all_of<fixy::IsPositive\\(\\), fixy::BoundedAbove<9>\\(\\)> >\\(int\\)."
  "In substitution of .template<class V>  requires \\(PredicateInvocableOn<Preds, V> && \\.\\.\\.\\) constexpr bool fixy::refined_algebra::AllOf<fixy::IsPositive\\(\\), fixy::BoundedAbove<9>\\(\\)>::operator\\(\\)\\(const V&\\) const \\[with V = int\\]."
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is constexpr bool fixy::IsPositive::operator\\(\\)\\(const V&\\) const \\[with V = int\\] in [^ ]*neg_refined_combinator_names_specialized_predicate\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_refined_relation_reads_specialized_predicate
  "neg_refined_relation_reads_specialized_predicate\\.cpp:21:[0-9]+: error: non-constant condition for static assertion"
  "required by the constraints of .template<auto P, auto Q> concept fixy::PredicateImplies."
  "constexpr message: .*a predicate is specialized outside the file of its class.*The specialized declaration is fixy::InRange<1, 4096> in [^ ]*neg_refined_relation_reads_specialized_predicate\\.cpp"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# A call can run a call operator of a base class, which the seal does not
# read, so the seal gives false and the checked mint has no candidate.
fixy_neg_compile_test(neg_refined_predicate_with_base_class
  "no matching function for call to .mint_refined<\\{anonymous\\}::positive_twice>\\(int\\)."
  "the expression .is_sealed_call\\(.*\\[with Pred = <unnamed>::PositiveTwice\\{\\}; T = int\\]. evaluated to .false.")

# A bounded predicate calls no helper template, BoundFits holds its whole
# rule, and the relation reads a bound through a concept.  So a unit has
# no template to specialize there.
fixy_neg_compile_test(neg_refined_bound_helper_specialized
  "expected initializer before .<. token"
  "neg_refined_bound_helper_specialized\\.cpp:10:[0-9]+: error:")
fixy_neg_compile_test(neg_refined_bound_fit_specialized
  "expected initializer before .<. token"
  "neg_refined_bound_fit_specialized\\.cpp:11:[0-9]+: error:")
fixy_neg_compile_test(neg_refined_bound_reader_specialized
  "expected initializer before .<. token"
  "neg_refined_bound_reader_specialized\\.cpp:10:[0-9]+: error:")

# No public constructor takes a bare value; the candidates the compiler
# lists are the copy, the move and the two private doors.
fixy_neg_compile_test(neg_refined_direct_construction
  "no matching function for call to .fixy::Refinement<.*>::Refinement\\(<brace-enclosed initializer list>\\)."
  "candidate .*: .constexpr fixy::Refinement<Pred, T, Sealed>::Refinement\\(checked_door_, T\\) requires  PredicateInvocableOn<Pred, T>."
  "candidate .*: .constexpr fixy::Refinement<Pred, T, Sealed>::Refinement\\(trusted_door_, T\\).")

# The checked mint's gate names the concept at the call site instead of
# failing somewhere inside the contract clause.
fixy_neg_compile_test(neg_refined_mint_predicate_not_invocable
  "constraints not satisfied"
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = .*; T = int\\]")

# The fallible door carries the same predicate gate as the checked mint,
# and it takes its refusal as a scoped enum only.
fixy_neg_compile_test(neg_refined_admit_predicate_not_invocable
  "no matching function for call to .admit_refined<fixy::non_null>\\(int, Refusal\\)."
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::IsNonNull\\{\\}; T = int\\]")
fixy_neg_compile_test(neg_refined_admit_refusal_not_scoped_enum
  "no matching function for call to .admit_refined<fixy::positive>\\(int, int\\)."
  "the expression .is_scoped_enum_v<Error> \\[with Error = int\\]. evaluated to .false.")

# The sealed checked mint reaches the same consteval trap through its
# own door.
fixy_neg_compile_test(neg_refined_sealed_mint_predicate_fails_at_consteval
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::mint_sealed_refined<.*, int>\\(0\\)."
  "fixy/Refined\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# into() is declared once and constrained to the unsealed half, so the
# sealed refinement refuses it on the constraint rather than on name
# lookup.  The name is unreachable either way.
fixy_neg_compile_test(neg_refined_sealed_into_unreachable
  "no matching function for call to .fixy::Refinement<.*, true>::into\\(\\)."
  "constraints not satisfied"
  "the expression .!Sealed \\[with Sealed = true\\]. evaluated to .false.")

# A rule is a function of type rule_signature, and the walk calls each
# one.  A class, or a function of another type, in the namespace would
# decide nothing, so the edge walk refuses each where it walks the
# namespace.
fixy_neg_compile_test(neg_refined_class_in_the_relation
  "static assertion failed: a member of admitted_implications is an edge, a narrowing edge, the seal, or a rule of type refined::rule_signature"
  ".fixy::refined::is_rule\\(\\(\\(std::meta::info\\)m\\)\\). evaluates to false")
fixy_neg_compile_test(neg_refined_rule_of_the_wrong_type
  "static assertion failed: a member of admitted_implications is an edge, a narrowing edge, the seal, or a rule of type refined::rule_signature"
  ".fixy::refined::is_rule\\(\\(\\(std::meta::info\\)m\\)\\). evaluates to false")

# DivisibleBy<0> and Bounded<10, 5, int> are refused where the type is
# named, before any value is minted.
fixy_neg_compile_test(neg_refined_divisible_by_zero
  "static assertion failed: DivisibleBy<0> is undefined \\(modulo by zero\\)"
  "In instantiation of .struct fixy::DivisibleBy<0>.")
fixy_neg_compile_test(neg_refined_bounded_inverted
  "static assertion failed: Bounded<Lo, Hi, T>: range is empty \\(Lo > Hi\\)"
  "In instantiation of .struct fixy::detail::bounded_alias<10, 5, int>.")

# The two trusted mints take a key that only a grant and the test door make.
# A key that a caller builds, a key that a caller keeps past one call,
# and a trusted mint with no key do not compile.
fixy_neg_compile_test(neg_refined_trusted_key_outside_door
  "constexpr fixy::TrustedRefinementKey::TrustedRefinementKey\\(\\). is private within this context"
  "neg_refined_trusted_key_outside_door\\.cpp:8:[0-9]+: error:")
fixy_neg_compile_test(neg_refined_trusted_key_kept
  "constexpr fixy::TrustedRefinementKey::TrustedRefinementKey\\(const fixy::TrustedRefinementKey&\\). is private within this context"
  "neg_refined_trusted_key_kept\\.cpp:11:[0-9]+: error:")
# The test door of the key of the trusted mints takes a context that owns
# Test, and no door of the key takes no argument.
fixy_neg_compile_test(neg_refined_trusted_key_without_context
  "no matching function for call to .mint_trusted_refinement_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_refined_trusted_key_context_not_test
  "no matching function for call to .mint_trusted_refinement_key\\("
  "required for the satisfaction of .CtxMintsTestRefinementKey<Ctx>.")
fixy_neg_compile_test(neg_refined_trusted_no_key
  "no matching function for call to .mint_refined_trusted<fixy::positive>\\(int\\)."
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_refined_sealed_trusted_no_key
  "no matching function for call to .mint_sealed_refined_trusted<fixy::positive>\\(int\\)."
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_refined_sealed_trusted_not_a_key
  "no matching function for call to .mint_sealed_refined_trusted<fixy::positive>\\(int, int\\)."
  "cannot convert .0. \\(type .int.\\) to type .fixy::TrustedRefinementKey.")

# The implication relation is transitive, and a chain uses admitted
# steps only.  An edge declared outside admitted_implications does not
# extend a chain, and a chain runs one way.
fixy_neg_compile_test(neg_refined_chain_through_unadmitted_edge
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = fixy::InRange<5, 9>\\{\\}; Q = .*\\]. evaluated to .false.")
fixy_neg_compile_test(neg_refined_chain_wrong_direction
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = fixy::BoundedAbove<20>\\{\\}; Q = fixy::InRange<5, 9>\\{\\}\\]. evaluated to .false.")

# Two distinct predicates that imply each other through steps that do
# not narrow are two names for one predicate.  The walk of the header
# runs the closure from each edge, and the search stops on the cycle, of
# two steps or of three.  Each fixture calls the walk.  A planted edge
# also stands outside the seal of the relation, so each query of the
# walk also stops at the seal, and the last two regexes pin that refusal.
fixy_neg_compile_test(neg_refined_implication_cycle_edges
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void fixy::refined::implication_cycle_between_two_names_for_one_predicate\\(\\)."
  "in .constexpr. expansion of .fixy::refined::predicate_implies\\(\\^\\^planted::<lambda\\(auto:[0-9]+\\)>, \\^\\^fixy::detail::refined_edge_walk::unreachable_conclusion\\)."
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::require_seal_holds\\(\\^\\^fixy::refined::admitted_implications\\).")
fixy_neg_compile_test(neg_refined_implication_cycle_ring
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void fixy::refined::implication_cycle_between_two_names_for_one_predicate\\(\\)."
  "in .constexpr. expansion of .fixy::refined::predicate_implies\\(\\^\\^planted::<lambda\\(auto:[0-9]+\\)>, \\^\\^fixy::detail::refined_edge_walk::unreachable_conclusion\\)."
  "call to non-.constexpr. function .void foundation::fail_closed::detail::a_member_stands_outside_the_seal_of_its_relation\\(\\)."
  "in .constexpr. expansion of .foundation::fail_closed::require_seal_holds\\(\\^\\^fixy::refined::admitted_implications\\).")

# A predicate with a base class borrows none of its base's places in
# the relation, as a premise or as a conclusion.
fixy_neg_compile_test(neg_refined_derived_predicate_premise
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = <unnamed>::AcceptsEverything\\{\\}; Q = fixy::BoundedAbove<20>\\{\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_refined_derived_predicate_conclusion
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = fixy::InRange<5, 9>\\{\\}; Q = <unnamed>::AcceptsNothing\\{\\}\\]. evaluated to .false.")

# Bounds of different signedness are compared by value, so -1 never
# becomes the largest unsigned value inside a step.
fixy_neg_compile_test(neg_refined_mixed_sign_ceiling
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = fixy::BoundedAbove<9>\\{\\}; Q = fixy::BoundedAbove<-1>\\{\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_refined_mixed_sign_floor
  "constraints not satisfied"
  "the expression .predicate_implies\\(.*\\[with P = fixy::BoundedBelow<-1>\\{\\}; Q = fixy::BoundedBelow<9>\\{\\}\\]. evaluated to .false.")

# A bounded predicate compares a value with its bound by value, and it is
# defined only on a value type that holds the bound.  The checked mint
# refuses a bound that the value type would change on conversion.
fixy_neg_compile_test(neg_refined_bound_outside_value_type
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::BoundedBelow<256>\\{\\}; T = unsigned char\\]"
  "the required expression .Pred\\(v\\). is invalid")
fixy_neg_compile_test(neg_refined_negative_bound_on_unsigned
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::BoundedAbove<-1>\\{\\}; T = unsigned int\\]"
  "the required expression .Pred\\(v\\). is invalid")
fixy_neg_compile_test(neg_refined_divisor_outside_value_type
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = fixy::DivisibleBy<256>\\{\\}; T = unsigned char\\]"
  "the required expression .Pred\\(v\\). is invalid")

# The session payload order weakens a refinement only where the value
# type evaluates both predicates, so a trusted refinement whose bound the
# value type does not hold weakens to nothing.
fixy_neg_compile_test(neg_refined_weaken_bound_outside_value_type
  "the expression .is_payload_subsort_v<Sub, Super> \\[with Sub = fixy::Refinement<fixy::BoundedBelow<256>\\{\\}, unsigned char, false>; Super = fixy::Refinement<fixy::IsPositive\\{\\}, unsigned char, false>\\]. evaluated to .false."
  "no matching function for call to .accept_subsort<fixy::Refined<fixy::BoundedBelow<256>\\(\\), unsigned char>, fixy::Positive<unsigned char> >\\(\\).")
fixy_neg_compile_test(neg_refined_weaken_negative_bound_on_unsigned
  "the expression .is_payload_subsort_v<Sub, Super> \\[with Sub = fixy::Refinement<fixy::BoundedAbove<-1>\\{\\}, unsigned int, false>; Super = fixy::Refinement<fixy::BoundedAbove<0>\\{\\}, unsigned int, false>\\]. evaluated to .false."
  "no matching function for call to .accept_subsort<fixy::Refined<fixy::BoundedAbove<-1>\\(\\), unsigned int>, fixy::Refined<fixy::BoundedAbove<0>\\(\\), unsigned int> >\\(\\).")

# ── Fixy/Tagged.h and fixy/Secret.h ───────────────────────────────────

fixy_test(test_tagged)
fixy_test(test_secret)
fixy_test(test_secret_carrier_zeroize)
fixy_test(test_siphash)
fixy_test(test_federation)

# The admission of a federation peer needs a context whose row holds the
# IO row of the local cipher and of the peer token.  A foreground
# context holds no effect.
# A replay window records only the fresh nonce of its admit, which has no copy.
fixy_neg_compile_test(neg_federation_window_records_a_raw_nonce
  "cannot convert .fixy::federation::Nonce. .aka .fixy::federation::HandshakeWord<"
  "to .fixy::federation::FreshNonce.")
fixy_neg_compile_test(neg_federation_fresh_nonce_copy
  "use of deleted function"
  "a fresh nonce is recorded one time")
fixy_neg_compile_test(neg_federation_admission_foreground_ctx
  "no matching function for call to .foundation::permissions::FederationAdmission<NegFederationOrg>::mint_federation_admission<fixy::federation::policy::admit_orgs<NegFederationOrg> >\\(const \\{anonymous\\}::ForegroundCtx&"
  "required for the satisfaction of .CtxFitsFederationAdmission<Ctx, Org, Policy>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "required for the satisfaction of .CtxAdmitsPermission<fixy::federation::LocalCipherTag, Ctx>.")

# A policy that does not name the organization refuses its admission.
fixy_neg_compile_test(neg_federation_admission_policy_refuses_org
  "no matching function for call to .foundation::permissions::FederationAdmission<NegStrangerOrg>::mint_federation_admission<fixy::federation::policy::admit_orgs<NegAdmittedOrg> >"
  "required for the satisfaction of .CtxFitsFederationAdmission<Ctx, Org, Policy>."
  "the expression .policy_admits\\(.*\\(\\^\\^ Policy, \\^\\^ Org\\) \\[with Policy = fixy::federation::policy::admit_orgs<NegAdmittedOrg>. Org = NegStrangerOrg\\]. evaluated to .false.")
# A class of the caller is no policy, whatever members it declares, and a
# specialization that makes every policy admit every organization matches
# no template.
fixy_neg_compile_test(neg_federation_admission_policy_of_the_caller
  "no matching function for call to .foundation::permissions::FederationAdmission<NegAnyPolicyOrg>::mint_federation_admission<\\{anonymous\\}::AnyPolicy>"
  "the expression .policy_admits\\(.*\\(\\^\\^ Policy, \\^\\^ Org\\) \\[with Policy = <unnamed>::AnyPolicy. Org = NegAnyPolicyOrg\\]. evaluated to .false.")
fixy_neg_compile_test(neg_federation_policy_admits_specialized
  "template-id .policy_admits<>. for .consteval bool fixy::federation::policy_admits\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_federation_policy_admits_specialized\\.cpp:12:[0-9]+: error:")

# A caller cannot name the brand of an admitted peer token.
fixy_neg_compile_test(neg_federation_admittance_names_brand
  "no matching function for call to .foundation::permissions::FederationAdmission<NegBrandOrg>::mint_federation_admittance<\\{anonymous\\}::HeldBrand>"
  "required for the satisfaction of .AdmittanceNamesNoBrand<Explicit \\.\\.\\.>. \\[with Explicit = \\{<unnamed>::HeldBrand\\}\\]")
# The address of the admittance with a target type cannot deduce the brand
# of the peer token, because the result type holds it in undeducible_brand.
fixy_neg_compile_test(neg_federation_admittance_address_names_brand
  "no matches converting function .mint_federation_admittance. to type"
  "typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type")

# An admittance writes the replay window, so a const admission admits
# nobody.
fixy_neg_compile_test(neg_federation_admittance_const_admission
  "passing .const foundation::permissions::FederationAdmission<NegConstOrg>. as .this. argument discards qualifiers"
  "in call to .constexpr foundation::core::Record<foundation::permissions::Permission<fixy::federation::LocalCipherTag, LocalBrand>, foundation::core::Result<foundation::permissions::Permission<foundation::permissions::tag::FederatedPeer<Org>, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type>, fixy::federation::AdmittanceError> > foundation::permissions::FederationAdmission<Org>::mint_federation_admittance")

# Verified -> Unverified has no edge in admitted_retags; the member
# retag fails its constraint and the note names RetagAllowed with the
# two tags.
# The tag of an object by reference names the object, so the mint refuses a
# temporary, which ends at the end of the full expression.
fixy_neg_compile_test(neg_tagged_reference_of_temporary
  "use of deleted function .void fixy::mint_tagged\\(std::remove_reference_t<_Rhs>&&\\)"
  "the tag names its object by reference, and a temporary object ends at the end of the full expression")
fixy_neg_compile_test(neg_tagged_retag_not_admitted
  "constraints not satisfied"
  "satisfaction of .RetagAllowed<From, To>. \\[with From = fixy::tags::trust::Verified; To = fixy::tags::trust::Unverified\\]"
  "satisfaction of .RetagOpens<Tag, NewTag>. \\[with Tag = fixy::tags::trust::Verified; NewTag = fixy::tags::trust::Unverified\\]")

# An earned tag (a target of a discharge edge) is reached only by retag.
# The factory, the empty-slot door and std::bit_cast each refuse it.
fixy_neg_compile_test(neg_tagged_mint_earned_tag
  "no matching function for call to .mint_tagged<fixy::tags::source::Sanitized>"
  "satisfaction of .MintableTag<Tag>.")

# A foreign text takes only the tag of a boundary that the input sanitizer
# discharges.  A FromInternal tag on it fails the constraint of its door,
# also through a helper that deduces the type of the text.
fixy_neg_compile_test(neg_tagged_foreign_text_from_internal
  "no matching function for call to .mint_tagged<fixy::tags::source::FromInternal>\\(foundation::core::ForeignText\\)."
  "required for the satisfaction of .BoundaryTag<Tag>. \\[with Tag = fixy::tags::source::FromInternal\\]")
fixy_neg_compile_test(neg_tagged_foreign_text_through_helper
  "no matching function for call to .mint_tagged<fixy::tags::source::FromInternal>\\(foundation::core::ForeignText&\\)."
  "required for the satisfaction of .BoundaryTag<Tag>. \\[with Tag = fixy::tags::source::FromInternal\\]")

# The record of the bytes of a value takes its source from the tag of a Tagged.
# A door at the boundary refuses a class that names no source, and a tag that
# the catalog takes to no sanitizer, whatever the tag says about itself.
fixy_neg_compile_test(neg_tagged_boundary_takes_own_data
  "no matching function for call to .read_header_of_peer<PeerHeader>\\(\\)."
  "required for the satisfaction of .OutsideData<Header>. \\[with Header = PeerHeader\\]")
fixy_neg_compile_test(neg_tagged_own_tag_claims_outside
  "no matching function for call to .read_length\\(const fixy::Tagged<unsigned int, FromMyPeer>&\\)."
  "required for the satisfaction of .OutsideData<Value>. \\[with Value = fixy::Tagged<unsigned int, FromMyPeer>\\]")

fixy_neg_compile_test(neg_tagged_default_earned_tag
  "no matching function for call to .fixy::Tagged<int, fixy::tags::trust::Verified>::Tagged\\(<brace-enclosed initializer list>\\)."
  "satisfaction of .MintableTag<Tag>.")

fixy_neg_compile_test(neg_tagged_bit_cast_earned_tag
  "no matching function for call to .bit_cast<fixy::Tagged<int, fixy::tags::source::Sanitized> >"
  "is_trivially_copyable_v<_To>")

fixy_neg_compile_test(neg_tagged_start_as_array_earned_tag
  "no matching function for call to .start_as_array<Sanitized>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::Tagged<int, fixy::tags::source::Sanitized>\\]")

# A keyed tag lives beside the door of its check, and only the keyed retag
# with a key that only the door writes reaches it.  Each fixture is one path
# that builds a Tagged: the factory, the empty-slot door, the member and the
# free retag of one argument, a key outside its door, a key with a name, a
# source that is not earned_from, a key with a public constructor, bit_cast,
# a start over bytes, the private constructor, an inherited constructor and
# the door of a foreign text.
fixy_neg_compile_test(neg_tagged_keyed_mint
  "no matching function for call to .mint_tagged<Checked>\\(int\\)."
  "satisfaction of .MintableTag<Tag>. \\[with Tag = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_default
  "no matching function for call to .fixy::Tagged<int, Checked>::Tagged\\(<brace-enclosed initializer list>\\)."
  "satisfaction of .MintableTag<Tag>. \\[with Tag = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_plain_retag
  "no matching function for call to .fixy::Tagged<int, fixy::tags::source::FromUser>::retag<Checked>\\(\\)."
  "satisfaction of .RetagAllowed<From, To>. \\[with From = fixy::tags::source::FromUser; To = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_free_retag_no_key
  "no matching function for call to .retag<Checked>\\("
  "satisfaction of .RetagAllowed<From, To>. \\[with From = fixy::tags::source::FromUser; To = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_key_outside_door
  ".constexpr Key::Key\\(\\). is private within this context"
  "neg_tagged_keyed_key_outside_door.cpp:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_tagged_keyed_named_key
  "use of deleted function .Key::Key\\(Key&&\\)."
  "initializing argument 2 of .constexpr fixy::Tagged<T, Tag> fixy::retag\\(Tagged<T, typename To::earned_from>&&, typename To::retag_key\\)")
fixy_neg_compile_test(neg_tagged_keyed_wrong_source
  "no matching function for call to .retag<Checked>\\("
  "mismatched types .fixy::tags::source::External. and .fixy::tags::source::FromUser.")
fixy_neg_compile_test(neg_tagged_keyed_public_key
  "static assertion failed: a tag is a class, and a tag that names a retag_key is a KeyedTag"
  "required by the constraints of .template<class Tag> concept fixy::ValidTaggedTag.")
fixy_neg_compile_test(neg_tagged_keyed_bit_cast
  "no matching function for call to .bit_cast<fixy::Tagged<int, Checked> >\\(int\\)."
  "is_trivially_copyable_v<_To>")
fixy_neg_compile_test(neg_tagged_keyed_start_as_array
  "no matching function for call to .start_as_array<Forged>"
  "satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::Tagged<int, Checked>\\]")
fixy_neg_compile_test(neg_tagged_keyed_forge_by_constructor
  "is private within this context"
  "fixy::Tagged<T, Tag>::Tagged\\(T\\) \\[with T = int; Tag = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_derived_constructor
  "is private within this context"
  "fixy::Tagged<T, Tag>::Tagged\\(T\\) \\[with T = int; Tag = Checked\\]")
fixy_neg_compile_test(neg_tagged_keyed_foreign_text
  "no matching function for call to .mint_tagged<Checked>\\(foundation::core::ForeignText\\)."
  "satisfaction of .BoundaryTag<Tag>. \\[with Tag = Checked\\]")

# A validator opens a value only along an edge of the catalog from the tag of
# the value into its earned tag, and only with a check that does not throw.
fixy_neg_compile_test(neg_tagged_validate_no_edge
  "no matching function for call to .validate<PassThrough>\\(std::remove_reference<fixy::Tagged<int, fixy::tags::source::FromInternal>&>::type\\)."
  "satisfaction of .ValidatorEarnsFrom<V, From>. \\[with V = PassThrough; From = fixy::tags::source::FromInternal\\]")
# source::External is a tag that only a validator opens: no read of the
# payload, no compare and no retag out of the tag.  Each refusal names
# validate.
fixy_neg_compile_test(neg_tagged_external_value
  "use of deleted function .const T& fixy::Tagged<T, Tag>::value\\(\\) const"
  "Tagged_ValidatorOnly. a value from outside the process has no read before a check")
fixy_neg_compile_test(neg_tagged_external_into
  "use of deleted function .T fixy::Tagged<T, Tag>::into\\(\\) &&"
  "Tagged_ValidatorOnly. a value from outside the process has no read before a check")
fixy_neg_compile_test(neg_tagged_external_member_retag
  "use of deleted function .fixy::Tagged<T, NewTag> fixy::Tagged<T, Tag>::retag\\(\\) &&"
  "Tagged_ValidatorOnly. a value from outside the process takes no retag before a check")
fixy_neg_compile_test(neg_tagged_external_free_retag
  "use of deleted function .void fixy::retag\\(Tagged<T, From>&&\\)"
  "Tagged_ValidatorOnly. a value from outside the process takes no retag before a check")
fixy_neg_compile_test(neg_tagged_external_compare
  "use of deleted function .bool fixy::operator==\\(const Tagged<int, tags::source::External>&, const Tagged<int, tags::source::External>&\\)"
  "Tagged_ValidatorOnly. a compare reads the two values from outside the process before a check")
fixy_neg_compile_test(neg_tagged_validate_throwing_check
  "no matching function for call to .validate<ThrowingCheck>\\(std::remove_reference<fixy::Tagged<int, fixy::tags::source::External>&>::type\\)."
  "satisfaction of .ValidatorOf<V, T, Context ...>. \\[with V = ThrowingCheck; T = int; Context = \\{\\}\\]")

# declassify<Policy>() is the one way out of a Secret: std::bit_cast
# cannot read the value out, because a Secret is not trivially copyable.
fixy_neg_compile_test(neg_secret_bit_cast_out
  "no matching function for call to .bit_cast<int>.fixy::Secret<int>&."
  "is_trivially_copyable_v<_From>")

# A refined value is not trivially copyable, so no byte route builds one,
# and its predicate is a stateless class, so the predicate's type keys the
# row hash of exactly one claim.
fixy_neg_compile_test(neg_refined_bit_cast
  "no matching function for call to .bit_cast<fixy::Refined<"
  "is_trivially_copyable_v<_To>")

fixy_neg_compile_test(neg_refined_start_as_array
  "no matching function for call to .start_as_array<Positive>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::Refinement<fixy::IsPositive\\{\\}, int, false>\\]")

fixy_neg_compile_test(neg_refined_function_pointer_predicate
  "static assertion failed"
  "the predicate must be a stateless class")

fixy_neg_compile_test(neg_refined_stateful_predicate
  "static assertion failed"
  "A function pointer or a class with state gives two predicates one type")

# The value constructor is private, so a Sanitized tag cannot be forged
# around a raw value; the compiler names the constructor.
fixy_neg_compile_test(neg_tagged_forge_by_constructor
  "is private within this context"
  "fixy::Tagged<T, Tag>::Tagged\\(T\\)"
  "Tag = fixy::tags::source::Sanitized")

# A policy derived from the marker base with no edge in
# admitted_policies fails AdmittedDeclassification, and the note shows
# the fail-closed admission evaluating to false.
fixy_neg_compile_test(neg_secret_declassify_unlisted_policy
  "constraints not satisfied"
  "satisfaction of .AdmittedDeclassification<Policy>."
  "the expression .admits\\(.*evaluated to .false.")

# The copy constructor of Secret is deleted with a reason; the compiler
# names the constructor and repeats the reason.
fixy_neg_compile_test(neg_secret_copy
  "use of deleted function"
  "fixy::Secret<T>::Secret\\(const fixy::Secret<T>&\\)"
  "cannot be silently duplicated")

# A classified value cannot steer a branch, an address or an order.  Each
# flow has two fixtures.  The first regex names the deleted operator that
# the compiler selects, and the second is the reason it gives.
fixy_neg_compile_test(neg_secret_if_condition
  "use of deleted function .fixy::Secret<T>::operator bool\\(\\) const .with T = bool"
  "Secret_BranchCondition. a classified value cannot be a branch condition")
fixy_neg_compile_test(neg_secret_logical_not
  "use of deleted function .fixy::Secret<T>::operator bool\\(\\) const .with T = int"
  "Secret_BranchCondition. a classified value cannot be a branch condition")
fixy_neg_compile_test(neg_secret_array_index
  "use of deleted function .fixy::Secret<T>::operator I\\(\\) const .with I = long int. T = long unsigned int"
  "Secret_IndexOrArithmetic. a classified value cannot become an integer, an index or a pointer offset")
fixy_neg_compile_test(neg_secret_pointer_offset
  "use of deleted function .fixy::Secret<T>::operator I\\(\\) const .with I = long int. T = int"
  "Secret_IndexOrArithmetic. a classified value cannot become an integer, an index or a pointer offset")
fixy_neg_compile_test(neg_secret_container_index
  "use of deleted function .fixy::Secret<T>::operator I\\(\\) const .with I = long unsigned int"
  "Secret_IndexOrArithmetic. a classified value cannot become an integer, an index or a pointer offset")
fixy_neg_compile_test(neg_secret_equal_secret
  "use of deleted function .constexpr bool fixy::operator==\\(const Secret<T>&, const U&\\) .with U = Secret<int>"
  "Secret_Compare. a classified value cannot be compared with ==")
fixy_neg_compile_test(neg_secret_not_equal_value
  "use of deleted function .constexpr bool fixy::operator==\\(const Secret<T>&, const U&\\) .with U = int"
  "Secret_Compare. a classified value cannot be compared with ==")
fixy_neg_compile_test(neg_secret_less_than
  "use of deleted function .constexpr std::strong_ordering fixy::operator<=>\\(const Secret<T>&, const U&\\) .with U = Secret<unsigned int>"
  "Secret_Order. a classified value cannot be ordered with <, <=, >, >= or <=>")
fixy_neg_compile_test(neg_secret_three_way_value
  "use of deleted function .constexpr std::strong_ordering fixy::operator<=>\\(const Secret<T>&, const U&\\) .with U = int"
  "Secret_Order. a classified value cannot be ordered with <, <=, >, >= or <=>")

# The length of a classified container leaves only through the LengthOnly
# policy, and that policy releases a count and never the payload.
fixy_neg_compile_test(neg_secret_size_without_policy
  "use of deleted function .std::size_t fixy::Secret<T>::size\\(\\) const .with T = std::array<unsigned char, 16>"
  "Secret_LengthRelease. the length of a classified value is classified")
fixy_neg_compile_test(neg_secret_length_policy_releases_payload
  "conversion from .* to non-scalar type .std::array<unsigned char, 16>. requested"
  "conversion from .long unsigned int. to non-scalar type")

# The door of a call takes a call with no argument and no throw, which gives
# a prvalue of an object type.  A call that gives a reference, and a call
# that can throw, do not satisfy the concept of the mint.
fixy_neg_compile_test(neg_secret_mint_from_call_reference_result
  "no matching function for call to .mint_secret_from_call"
  "the expression .is_object_v<decltype\\(\\(declval<Make&&>\\)\\(\\)\\(\\)\\)> .with Make = .* evaluated to .false.")
fixy_neg_compile_test(neg_secret_mint_from_call_throwing_call
  "no matching function for call to .mint_secret_from_call"
  "the expression .__is_nothrow_invocable\\(Callee, Arguments \\.\\.\\.\\) \\[with Callee = main::._anon_[0-9]+&&; Arguments = \\{\\}\\]. evaluated to .false.")
# A call that holds a token by value: the linear twin of the mint refuses it
# at the call with its reason.
fixy_neg_compile_test(neg_secret_mint_from_call_holds_a_linear_value
  "use of deleted function .void fixy::mint_secret_from_call\\(Make\\)"
  "the body holds a linear value by value, and the door calls it with no consume")

# A Secret holds only a payload that it can clear after a move and at its
# end (ClearsOnEnd of foundation/core/Zeroize.h).  A payload with an owner
# member and no clear door, and a payload whose clear door can throw, do not
# compile.
fixy_neg_compile_test(neg_secret_payload_owner_without_clear_door
  "neg_secret_payload_owner_without_clear_door\\.cpp:18:[0-9]+: error: template constraint failure for .template<class T> +requires +SecretPayload<T> class fixy::Secret."
  "required for the satisfaction of .ClearsOnEnd<T>. \\[with T = <unnamed>::KeyRing\\]")
fixy_neg_compile_test(neg_secret_payload_clear_door_throws
  "neg_secret_payload_clear_door_throws\\.cpp:24:[0-9]+: error: template constraint failure for .template<class T> +requires +SecretPayload<T> class fixy::Secret."
  "required for the satisfaction of .ClearsOnEnd<T>. \\[with T = <unnamed>::ThrowingKey\\]")

# ── Stale, OwnedRegion, ScopedView, Machine ───────────────────────────
fixy_test(test_stale)
fixy_test(test_versioned_budgeted)
fixy_test(test_versioned_budgeted_attacks)
# Legal C++ that tries to make a payload claim a version no source vouched
# for.  An attack that still succeeds is a row of the shrink-only ledger.
fixy_test(test_version_attacks)
# Legal C++ that writes the private state of a proof through a splice.
# An attack that still succeeds is a row of the shrink-only ledger.
fixy_test(test_splice_access_attacks)
# The tests of an owned region are in several source files, by subject,
# and the split of every total into each shard count is in three of them,
# so that no translation unit compiles all of them.
fixy_test(test_owned_region test_owned_region.cpp test_owned_region_split.cpp test_owned_region_every_total_0.cpp
  test_owned_region_every_total_1.cpp test_owned_region_every_total_2.cpp)
# Each subscript of the base checks its index in each build, and each check
# ends the process in a child process of expect_dies, in the release preset
# too.
fixy_test(test_base_subscript_checks)
# Each check of the base that guards an index, a window or a count ends the
# process under the ignore semantic, where a CRUCIBLE_PRE is an assumption.
fixy_test(test_memory_checks_under_ignore)
crucible_contract_ignore_target(test_memory_checks_under_ignore)
fixy_test(test_scoped_view)
fixy_test(test_machine)
# A machine that a move or a transition emptied refuses each read, each
# extract and each transition, in a child process.
fixy_test(test_machine_moved_from)
# One object given to 2560 calls of distinct template instances in one body, the
# shape of the registration block of the vessel.  The test plugin_moved_use_growth
# pins the walk of the kind moved-use on this shape to a cost linear in the calls.
fixy_test(test_moved_use_many_calls)

# The escape audit reads private members: a carrier holding a view in a
# private field fails no_scoped_view_field_check with the audit's own
# message, and the note shows contains_scoped_view answering true.
fixy_neg_compile_test(neg_scoped_view_escapes_through_private_member
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "fixy/ScopedView\\.h:[0-9]+:[0-9]+: error"
  "fixy::contains_scoped_view<Holder>\\(\\). evaluates to false")
# A carrier or a value that states an arena tag and that code outside the arena
# builds is no object of an arena, so the mint of a view and the doors of a Lazy
# refuse it.
fixy_neg_compile_test(neg_scoped_view_of_a_stated_arena_tag
  "static assertion failed: a class states an arena tag as its brand_type, and code outside the arena can build an object of it"
  "In instantiation of .struct foundation::core::carrier_brand<.*Carrier")
fixy_neg_compile_test(neg_lazy_of_a_stated_arena_tag
  "static assertion failed: a class states an arena tag as its brand_type, and code outside the arena can build an object of it"
  "In instantiation of .struct foundation::core::carrier_brand<.*Loan, ")
# The audit reads a concept, and the template-id of a concept declares
# nothing, so an explicit specialization that hides a stored view from
# the audit is refused.
fixy_neg_compile_test(neg_scoped_view_specialized_trait
  "template-id .IsScopedView<fixy::ScopedView<.anonymous.::Carrier, .anonymous.::Ready, .anonymous.::ViewBrand> >. used as a declarator"
  "neg_scoped_view_specialized_trait\\.cpp:20:[0-9]+: error: too many template headers for .fixy::IsScopedView. \\(should be 0\\)")

# A transition whose edge is not declared in the namespace the machine
# names fails the MachineTransition constraint on transition_to.
fixy_neg_compile_test(neg_machine_transition_not_admitted
  "constraints not satisfied"
  "satisfaction of .MachineTransition<OldState, NewState, Edges>."
  "machine_transition_v<From, To, Edges>.*evaluated to .false.")
# A step of a machine that a callee moved out of a holder fails the check of
# the flag, so a constant evaluation of the step is not a constant
# expression.
fixy_neg_compile_test(neg_machine_step_after_move
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::transition_to<int, int, \\^\\^machine::no_edges>\\("
  "fixy/Machine\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# The borrow of a region is a View of its elements.  The deleted rvalue
# twin refuses a temporary region, and the mint takes only a region.
fixy_neg_compile_test(neg_borrowed_of_a_temporary_region
  "use of deleted function"
  "mint_borrowed\\(OwnedRegion<T, Tag, Brand>&&\\)"
  "a borrow of a temporary region outlives it")
fixy_neg_compile_test(neg_borrowed_of_an_array
  "no matching function for call to .mint_borrowed\\(foundation::core::FixedArray<int, 2>&\\)."
  ".foundation::core::FixedArray<int, 2>. is not derived from .fixy::OwnedRegion<T, Tag, Brand>.")

# weaken towards a fresher grade in a constant expression reaches the
# CRUCIBLE_PRE trap inside Stale::weaken.
fixy_neg_compile_test(neg_stale_weakened_downwards
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .eight_behind\\.fixy::Stale<int>::weaken\\("
  "fixy/Stale\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
# A stored grade comes only through a named door.  The constructors of Stale
# that take a grade are private, as the constructor of Budgeted that takes a
# budget is.
fixy_neg_compile_test(neg_stale_built_fresh_outside_its_door
  ".constexpr fixy::Stale<T>::Stale\\(T, staleness_t\\) .with T = int. staleness_t = foundation::algebra::lattices::StalenessSemiring::element_type.. is private within this context"
  "fixy/Stale\\.h:[0-9]+:[0-9]+: note: declared private here")
# at_in_place takes its grade from a source and a stamp of it.  A number in
# the place of the stamp, or a stamp with no source, gives no grade.
fixy_neg_compile_test(neg_stale_at_in_place_from_a_number
  "no matching function for call to .fixy::Stale<int>::at_in_place\\(const fixy::SequenceSource&, uint64_t, int\\)."
  "cannot convert .0. \\(type .uint64_t. \\{aka .long unsigned int.\\}\\) to type .const fixy::SequenceStamp&.")
fixy_neg_compile_test(neg_stale_at_in_place_without_a_source
  "no matching function for call to .fixy::Stale<int>::at_in_place\\(const fixy::SequenceStamp&, int\\)."
  "cannot convert .sampled. \\(type .const fixy::SequenceStamp.\\) to type .const fixy::SequenceSource&.")
# A change of the value in place brings no value of another age under the grade.
fixy_neg_compile_test(neg_stale_older_value_through_a_reference
  "has no member named .peek_mut."
  "neg_stale_older_value_through_a_reference\\.cpp:11:[0-9]+: error")
fixy_neg_compile_test(neg_stale_update_carries_an_older_value
  "use of deleted function .void fixy::Stale<T>::update\\(Body\\) &"
  "the body holds a value whose age the grade does not know")
fixy_neg_compile_test(neg_stale_update_of_a_copy
  "use of deleted function .void fixy::Stale<T>::update\\(Body\\) &"
  "so it works on a copy or changes nothing, and its change is lost: take the value as T&")
# A sequence source is minted only with a context that owns Init.
fixy_neg_compile_test(neg_sequence_source_without_init
  "no matching function for call to .mint_sequence_source"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_sequence_source_in_foreground
  "no matching function for call to .mint_sequence_source"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
fixy_neg_compile_test(neg_budgeted_built_at_zero_outside_its_door
  ".constexpr fixy::Budgeted<T>::Budgeted\\(T, budget_t\\) .with T = int. budget_t = .* is private within this context"
  "fixy/Budgeted\\.h:[0-9]+:[0-9]+: note: declared private here")
# A default count is the bottom of its use axis, the strongest claim.  It
# does not convert to the stamp that the public constructor takes as proof.
fixy_neg_compile_test(neg_budgeted_default_count_as_stamp
  "no matching function for call to .fixy::Budgeted<int>::Budgeted\\(<brace-enclosed initializer list>\\)."
  "no known conversion for argument 2 from .foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::bits_budget>::element_type. to .fixy::BudgetStamp&&.")

# EpochVersioned has no door that raises a version without new evidence.
# A default version, a combine that joins two versions into one payload,
# and a payload write under the current version each make a stale payload
# read as fresh.
fixy_neg_compile_test(neg_epoch_versioned_default_claims_no_version
  "use of deleted function .fixy::EpochVersioned<T>::EpochVersioned\\(\\) .with T = int.."
  "a value that was never produced at a version has no version to report")
fixy_neg_compile_test(neg_epoch_versioned_combine_marks_stale_fresh
  "has no member named .combine_max."
  ".const class fixy::EpochVersioned<int>.")
fixy_neg_compile_test(neg_epoch_versioned_payload_replaced_under_version
  "has no member named .peek_mut."
  ".class fixy::EpochVersioned<int>.")

# Budgeted has no door that claims less use than was measured.  A factory
# that grants the zero grade, a swapped pair of grades, and a payload
# write under the current grade each let a value pass a gate it must fail.
fixy_neg_compile_test(neg_budgeted_free_claims_zero
  ".free. is not a member of"
  ".fixy::Budgeted<int>.")
fixy_neg_compile_test(neg_budgeted_axes_swapped
  "cannot convert .bound_type<foundation::algebra::lattices::counter_tags::peak_bytes>. to .bound_type<foundation::algebra::lattices::counter_tags::bits_budget>."
  "initializing argument 1 of .constexpr fixy::BudgetStamp fixy::BudgetAuthority::grant\\(foundation::algebra::lattices::BitsBudgetBound, foundation::algebra::lattices::PeakBytesBound\\).")
fixy_neg_compile_test(neg_budgeted_payload_replaced_under_grade
  "has no member named .peek_mut."
  ".class fixy::Budgeted<int>.")

# The payload side and the substrate side.  A payload that reaches state
# outside itself, or that a const reference can write, could change under
# the claim with no cast, so each wrapper refuses it and the diagnostic
# names the way out.  The substrate under each wrapper weakens only toward
# the weaker claim, which is the older version and the larger use.
fixy_neg_compile_test(neg_epoch_versioned_reference_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::EpochVersioned."
  ".int&. is not an object type")
fixy_neg_compile_test(neg_epoch_versioned_mutable_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::EpochVersioned."
  "is_same_v<WayOut, fixy::detail::self_contained::nothing_reaches_out> .with WayOut = CachedValue.. evaluated to .false.")
fixy_neg_compile_test(neg_epoch_versioned_pointer_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::EpochVersioned."
  "is_same_v<WayOut, fixy::detail::self_contained::nothing_reaches_out> .with WayOut = int\\*.. evaluated to .false.")
fixy_neg_compile_test(neg_epoch_versioned_view_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::EpochVersioned."
  "is_same_v<WayOut, fixy::detail::self_contained::nothing_reaches_out> .with WayOut = const char\\*.. evaluated to .false.")
fixy_neg_compile_test(neg_budgeted_span_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::Budgeted."
  "is_same_v<WayOut, fixy::detail::self_contained::nothing_reaches_out> .with WayOut = const int\\*.. evaluated to .false.")
fixy_neg_compile_test(neg_budgeted_mutable_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::Budgeted."
  "is_same_v<WayOut, fixy::detail::self_contained::nothing_reaches_out> .with WayOut = Scratchpad.. evaluated to .false.")
fixy_neg_compile_test(neg_epoch_versioned_substrate_weaken_to_newer
  "non-constant condition for static assertion"
  "::weaken<const foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::epoch>.*\\(\\{anonymous\\}::stale, "
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_budgeted_reference_payload
  "template constraint failure for .template<class T>  requires  SelfContained<T> class fixy::Budgeted."
  ".int&. is not an object type")
fixy_neg_compile_test(neg_budgeted_substrate_weaken_below
  "non-constant condition for static assertion"
  "::weaken<const foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::StrongCounterLattice<foundation::algebra::lattices::counter_tags::bits_budget>.*\\(\\{anonymous\\}::measured, "
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# Two values at one version are one event only when their payloads are
# the same, and equal of the Protocol family decides that over a payload
# whose equality comes from its parts.  A payload whose operator== is
# hand-written is refused, in the payload or in a member of it.  The moving
# form fails the same constraint in both candidates.
fixy_neg_compile_test(neg_epoch_versioned_select_hand_written_equality
  "no matching function for call to .select_fresher\\(const fixy::EpochVersioned<Reading>&, const fixy::EpochVersioned<Reading>&\\)."
  "required for the satisfaction of .ObservablyEquatable<T>. \\[with T = Reading\\]")
fixy_neg_compile_test(neg_epoch_versioned_select_rvalue_hand_written_equality
  "no matching function for call to .select_fresher\\(std::remove_reference<fixy::EpochVersioned<Reading>&>::type, std::remove_reference<fixy::EpochVersioned<Reading>&>::type\\)."
  "(?s)required for the satisfaction of .ObservablyEquatable<T>. \\[with T = Reading\\].*required for the satisfaction of .ObservablyEquatable<T>. \\[with T = Reading\\]")

# No producer states a claim.  A version comes only from a stamp of a
# source, and a budget only from a grant of an authority.  A stamp has a
# private constructor and no trivial one, so it is built neither by a
# caller nor from bytes, and only a context that owns Init mints a source
# or an authority.
fixy_neg_compile_test(neg_epoch_versioned_from_counts
  "no matching function for call to .fixy::EpochVersioned<int>::EpochVersioned\\(<brace-enclosed initializer list>\\)."
  "candidate [0-9]+: .constexpr fixy::EpochVersioned<T>::EpochVersioned\\(T, const fixy::VersionStamp&\\) .with T = int.")
fixy_neg_compile_test(neg_version_stamp_forged
  ".constexpr fixy::VersionStamp::VersionStamp\\(foundation::algebra::lattices::Epoch, foundation::algebra::lattices::Generation\\). is private within this context"
  "fixy::VersionStamp::VersionStamp")
fixy_neg_compile_test(neg_version_stamp_bit_cast
  "no matching function for call to .bit_cast<fixy::VersionStamp>"
  "the expression .is_trivially_copyable_v<_To> .with _To = fixy::VersionStamp.. evaluated to .false.")
fixy_neg_compile_test(neg_version_stamp_start_as_array
  "no matching function for call to .start_as_array<fixy::VersionStamp>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = fixy::VersionStamp.")
fixy_neg_compile_test(neg_version_source_without_init
  "no matching function for call to .mint_version_source"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_version_source_in_foreground
  "no matching function for call to .mint_version_source"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
fixy_neg_compile_test(neg_budget_stamp_forged
  ".constexpr fixy::BudgetStamp::BudgetStamp\\(foundation::algebra::lattices::BitsBudget, foundation::algebra::lattices::PeakBytes\\). is private within this context"
  "fixy::BudgetStamp::BudgetStamp")
# An allowance is spent one time: a stamp does not copy, and a value takes
# it by rvalue only.
fixy_neg_compile_test(neg_budget_stamp_copied_onto_two_values
  "use of deleted function .fixy::BudgetStamp::BudgetStamp\\(const fixy::BudgetStamp&\\)."
  "an allowance is spent one time. a copy would put one grant on two payloads")
fixy_neg_compile_test(neg_budget_stamp_lvalue_grades_a_value
  "no matching function for call to .fixy::Budgeted<int>::Budgeted"
  "cannot bind rvalue reference of type .fixy::BudgetStamp&&. to lvalue of type .fixy::BudgetStamp.")
fixy_neg_compile_test(neg_budget_stamp_bit_cast
  "no matching function for call to .bit_cast<fixy::BudgetStamp>"
  "the expression .is_trivially_copyable_v<_To> .with _To = fixy::BudgetStamp.. evaluated to .false.")
fixy_neg_compile_test(neg_budget_stamp_start_as_array
  "no matching function for call to .start_as_array<fixy::BudgetStamp>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = fixy::BudgetStamp.")
fixy_neg_compile_test(neg_budget_authority_without_init
  "no matching function for call to .mint_budget_authority"
  "required for the satisfaction of .CtxOwnsCapability<CtxT, foundation::effects::Effect::Init>. .with CtxT = foundation::effects::Ctx<foundation::effects::Test,")
# The hooks of the session watch take a context that owns Init: a test
# context and a background context are refused.
fixy_neg_compile_test(neg_watch_hooks_test_context
  "no matching function for call to .mint_watch_hooks"
  "required for the satisfaction of .CtxFitsWatchHooks<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test,")
fixy_neg_compile_test(neg_watch_hooks_background_context
  "no matching function for call to .mint_watch_hooks"
  "required for the satisfaction of .CtxFitsWatchHooks<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_budget_authority_in_background
  "no matching function for call to .mint_budget_authority"
  "required for the satisfaction of .CtxOwnsCapability<CtxT, foundation::effects::Effect::Init>. .with CtxT = foundation::effects::Ctx<foundation::effects::Bg,")

# A source or an authority has no copy and no move, so no byte route
# builds a second one.
fixy_neg_compile_test(neg_version_source_bit_cast
  "no matching function for call to .bit_cast<fixy::VersionSource>"
  "the expression .is_trivially_copyable_v<_To> .with _To = fixy::VersionSource.. evaluated to .false.")
fixy_neg_compile_test(neg_version_source_start_as_array
  "no matching function for call to .start_as_array<fixy::VersionSource>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = fixy::VersionSource.")
fixy_neg_compile_test(neg_budget_authority_bit_cast
  "no matching function for call to .bit_cast<fixy::BudgetAuthority>"
  "the expression .is_trivially_copyable_v<_To> .with _To = fixy::BudgetAuthority.. evaluated to .false.")
fixy_neg_compile_test(neg_budget_authority_start_as_array
  "no matching function for call to .start_as_array<fixy::BudgetAuthority>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = fixy::BudgetAuthority.")

# ── The consumed bands and the F* aliases ─────────────────────────────
fixy_test(test_bands)
fixy_test(test_aliases)

# ── The canonical nesting order ───────────────────────────────────────
fixy_test(test_canonical_order)

# A stack must nest its canonical wrappers at strictly increasing
# positions.  Linear outside DetSafe runs the positions downward, and a
# DetSafe inside a DetSafe repeats one position.
fixy_neg_compile_test(neg_canonical_order_inverted_two_layer
  "no matching function for call to .accept_canonical_stack<"
  "satisfaction of .CanonicallyOrdered<Stack>. .with Stack = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, foundation::algebra::Graded<")
fixy_neg_compile_test(neg_canonical_order_duplicate_layer
  "no matching function for call to .accept_canonical_stack<"
  "satisfaction of .CanonicallyOrdered<Stack>. .with Stack = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DetSafeLattice::At<foundation::algebra::lattices::DetSafeTier::Pure>, foundation::algebra::Graded<")

# relax moves down the chain only.  Both relax overloads are rejected
# because the leq gate in their requires clause evaluates to false for
# the pair (PhiloxRng, Pure).
fixy_neg_compile_test(neg_bands_relax_up_the_chain
  "no matching function for call to .relax<foundation::algebra::lattices::DetSafeTier::Pure>"
  "band_lattice_t<B>::leq\\)\\(WeakerTier, band_tier_v<B>\\).*evaluated to .false.")

# relax on a const lvalue copies, so a move-only payload fails the
# copy_constructible clause of the lvalue overload, and the rvalue
# overload is not viable for an lvalue.
fixy_neg_compile_test(neg_bands_relax_lvalue_move_only
  "no matching function for call to .relax<foundation::algebra::lattices::DetSafeTier::PhiloxRng>"
  "required for the satisfaction of .copy_constructible<fixy::band_value_t<B> >."
  "!\\(is_lvalue_reference_v<B>\\).*evaluated to .false.")

# satisfies_v takes a tier of the band's own chain; a tier from another
# enum fails the same_as clause on the required tier's type.
fixy_neg_compile_test(neg_bands_satisfies_foreign_tier
  "use of invalid variable template .satisfies_v<"
  "satisfaction of .same_as<decltype \\(Required\\), fixy::band_tier_t<B> >."
  ".enum class foundation::algebra::lattices::HotPathTier. is not the same as .enum class foundation::algebra::lattices::DetSafeTier.")

# The coverage assertions in Bands.h all pass, so none of them
# shows what the walk does when a tier has no alias.  This namespace
# mirrors fixy::hot_path and leaves one of the three tiers out.
fixy_neg_compile_test(neg_bands_tier_without_an_alias
  "static assertion failed: a namespace missing one tier alias covers its enum"
  "the comparison reduces to .\\(0 == 1\\).")

# ScopedFence is a band over a partial order rather than a chain, so it
# can be asked to move to a tier that sits neither above nor below its
# own.  Cta is on the accelerator trunk and
# Inner on the ARM trunk, the two meet only at Thread and System, and the
# same leq gate that refuses a move up refuses this one.  The chain
# fixture above cannot produce the case.
fixy_neg_compile_test(neg_bands_relax_cross_trunk
  "no matching function for call to .relax<foundation::algebra::lattices::MemoryScope::Inner>"
  "band_lattice_t<B>::leq\\)\\(WeakerTier, band_tier_v<B>\\).*evaluated to .false."
  "MemoryScopeLattice::At<foundation::algebra::lattices::MemoryScope::Cta>")

# The admission direction across the same two trunks.  An inner-shareable
# provider is refused at a block-scope requirement, because leq is false
# both ways between the trunks and a gate that admitted it would offer
# the value to observers the fence never reached.
fixy_neg_compile_test(neg_bands_satisfies_cross_trunk
  "no matching function for call to .consume"
  "required for the satisfaction of .covers_cta_requirement<"
  "satisfies_v<Provider, foundation::algebra::lattices::MemoryScope::Cta>.*evaluated to .false.")

# Vendor is the second band over a partial order.  Portable is its top,
# so relax from a named backend up to Portable is a move up, and the leq
# gate refuses it: the value would claim to run on every backend.
fixy_neg_compile_test(neg_bands_vendor_relax_to_portable
  "no matching function for call to .relax<foundation::algebra::lattices::VendorBackend::Portable>"
  "band_lattice_t<B>::leq\\)\\(WeakerTier, band_tier_v<B>\\).*evaluated to .false."
  "VendorLattice::At<foundation::algebra::lattices::VendorBackend::NV>")

# The admission direction between two named backends.  NV and AMD are
# incomparable, so an AMD provider is refused at an NV requirement.
fixy_neg_compile_test(neg_bands_vendor_satisfies_other_backend
  "no matching function for call to .consume"
  "required for the satisfaction of .covers_nv_requirement<"
  "satisfies_v<Provider, foundation::algebra::lattices::VendorBackend::NV>.*evaluated to .false.")

# The residency chain refuses a move up: a Warm value must not claim that
# its working set sits in L1.
fixy_neg_compile_test(neg_bands_residency_heat_relax_up
  "no matching function for call to .relax<foundation::algebra::lattices::ResidencyHeatTag::Hot>"
  "band_lattice_t<B>::leq\\)\\(WeakerTier, band_tier_v<B>\\).*evaluated to .false."
  "ResidencyHeatLattice::At<foundation::algebra::lattices::ResidencyHeatTag::Warm>")

# The admission direction on the residency chain.  A Cold provider is
# refused at a Hot requirement, because the consumer did not budget for
# the cache miss.
fixy_neg_compile_test(neg_bands_residency_heat_cold_at_hot
  "no matching function for call to .consume"
  "required for the satisfaction of .covers_hot_requirement<"
  "satisfies_v<Provider, foundation::algebra::lattices::ResidencyHeatTag::Hot>.*evaluated to .false.")

# A band takes its tier at mint_band and nowhere else.  Braces that pair a
# value with the tier meet no constructor of the substrate, and the
# keyless write in place does not exist, because the tier is a claim about
# the bytes.  The door itself refuses a cv spelling of the band and a
# carrier that is not a band.  The second regex of each names the refused
# candidate or the clause that refused it.
fixy_neg_compile_test(neg_bands_braces_without_door
  "no matching function for call to .foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DetSafeLattice::At<foundation::algebra::lattices::DetSafeTier::Pure>, int, fixy::BandDoor>::Graded\\(<brace-enclosed initializer list>\\)."
  "candidate [0-9]+: .template<class Authority> +requires +admits_authority_<Authority> constexpr foundation::algebra::Graded<M, L, T, Door>::Graded\\(const foundation::algebra::grade_key<Authority>&, T, grade_type\\)")
fixy_neg_compile_test(neg_bands_peek_mut_rewrites_tier
  "no matching function for call to .foundation::algebra::Graded<.*DetSafeTier::Pure>, int, fixy::BandDoor>::peek_mut\\(\\)."
  "required for the satisfaction of .GradeIgnoresBytes<L>. \\[with L = foundation::algebra::lattices::DetSafeLattice::At<foundation::algebra::lattices::DetSafeTier::Pure>\\]"
  "the expression .as_one_constraint\\(bool\\)\\(StatesSlot<L>\\) \\[with L = foundation::algebra::lattices::DetSafeLattice::At<foundation::algebra::lattices::DetSafeTier::Pure>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_bands_mint_band_cv_band
  "required for the satisfaction of .ExactBand<B>. .with B = const foundation::algebra::Graded<"
  "required for the satisfaction of .same_as<B, typename std::remove_cvref<[A-Za-z_][A-Za-z0-9_]*>::type>. .with B = const foundation::algebra::Graded<")
fixy_neg_compile_test(neg_bands_mint_band_not_a_band
  "required for the satisfaction of .ExactBand<B>. .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<"
  "required for the satisfaction of .IsBand<B>. .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<")

# Bytes hold a value and no key, so no lifetime start over bytes gives a band
# whose tier a gate reads as evidence.
fixy_neg_compile_test(neg_bands_start_as_array
  "no matching function for call to .start_as_array<Forged>"
  "satisfaction of .ImplicitLifetimeThroughout<T>. .with T = foundation::algebra::Graded<.*DetSafeTier::Pure>, long unsigned int, fixy::BandDoor>")

# A band names BandDoor as its door, so each keyed door of the substrate
# takes only the key of BandDoor.  A class of the caller that builds a band
# with a key of its own, a key of BandDoor that the caller builds, and a write
# in place with a key of the caller do not compile.
fixy_neg_compile_test(neg_bands_door_forged_authority
  "neg_bands_door_forged_authority\\.cpp:12:[0-9]+: error: use of deleted function .foundation::algebra::Graded<M, L, T, Door>::Graded\\(const foundation::algebra::grade_key<Authority>&, T, grade_type\\) .with Authority = \\{anonymous\\}::my_door"
  "the type names its door, and only the key of that door pairs a value with a grade")
fixy_neg_compile_test(neg_bands_door_key_outside_door
  "neg_bands_door_key_outside_door\\.cpp:7:[0-9]+: error: .constexpr foundation::algebra::grade_key<Authority>::grade_key\\(\\) \\[with Authority = fixy::BandDoor\\]. is private within this context"
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_door_peek_mut_other_key
  "neg_bands_door_peek_mut_other_key\\.cpp:11:[0-9]+: error: no matching function for call to .foundation::algebra::Graded<.*, int, fixy::BandDoor>::peek_mut\\(foundation::algebra::grade_key<\\{anonymous\\}::my_door>\\)."
  "admits_authority_<Authority>")

# A gate reads the tier of a band of DetSafe, AllocClass, Wait or
# OpaqueLifetime above its bottom as evidence, so its mint takes the key of
# its lattice first.  Only the door of a key makes one, a key serves one
# call, a mint with no key meets the deleted form with its reason, and no
# other value converts to a key.
fixy_neg_compile_test(neg_bands_det_safe_key_outside_door
  "neg_bands_det_safe_key_outside_door\\.cpp:8:[0-9]+: error: .constexpr fixy::DetSafeKey::DetSafeKey\\(\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_det_safe_key_kept
  "neg_bands_det_safe_key_kept\\.cpp:11:[0-9]+: error: .constexpr fixy::DetSafeKey::DetSafeKey\\(const fixy::DetSafeKey&\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_det_safe_no_key
  "neg_bands_det_safe_no_key\\.cpp:7:[0-9]+: error: use of deleted function .B fixy::mint_band\\(band_value_t<B>\\) .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DetSafeLattice::At<foundation::algebra::lattices::DetSafeTier::Pure>"
  "a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first")
fixy_neg_compile_test(neg_bands_det_safe_not_a_key
  "no matching function for call to .mint_band<fixy::det_safe::Pure<int> >\\(int, int\\)."
  "no known conversion for argument 1 from .int. to .fixy::band_key_t<")
fixy_neg_compile_test(neg_bands_alloc_class_key_outside_door
  "neg_bands_alloc_class_key_outside_door\\.cpp:8:[0-9]+: error: .constexpr fixy::AllocClassKey::AllocClassKey\\(\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_alloc_class_key_kept
  "neg_bands_alloc_class_key_kept\\.cpp:11:[0-9]+: error: .constexpr fixy::AllocClassKey::AllocClassKey\\(const fixy::AllocClassKey&\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_alloc_class_no_key
  "neg_bands_alloc_class_no_key\\.cpp:7:[0-9]+: error: use of deleted function .B fixy::mint_band\\(band_value_t<B>\\) .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::AllocClassLattice::At<foundation::algebra::lattices::AllocClassTag::Pool>"
  "a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first")
fixy_neg_compile_test(neg_bands_wait_key_outside_door
  "neg_bands_wait_key_outside_door\\.cpp:8:[0-9]+: error: .constexpr fixy::WaitKey::WaitKey\\(\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_wait_key_kept
  "neg_bands_wait_key_kept\\.cpp:11:[0-9]+: error: .constexpr fixy::WaitKey::WaitKey\\(const fixy::WaitKey&\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_wait_no_key
  "neg_bands_wait_no_key\\.cpp:8:[0-9]+: error: use of deleted function .B fixy::mint_band\\(band_value_t<B>\\) .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::WaitLattice::At<foundation::algebra::lattices::WaitStrategy::UmwaitC01>"
  "a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first")
fixy_neg_compile_test(neg_bands_opaque_lifetime_key_outside_door
  "neg_bands_opaque_lifetime_key_outside_door\\.cpp:8:[0-9]+: error: .constexpr fixy::OpaqueLifetimeKey::OpaqueLifetimeKey\\(\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_opaque_lifetime_key_kept
  "neg_bands_opaque_lifetime_key_kept\\.cpp:11:[0-9]+: error: .constexpr fixy::OpaqueLifetimeKey::OpaqueLifetimeKey\\(const fixy::OpaqueLifetimeKey&\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
# The test door of each key takes a context that owns Test, and no door of a
# key takes no argument.
fixy_neg_compile_test(neg_bands_det_safe_key_without_context
  "no matching function for call to .mint_det_safe_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_bands_det_safe_key_context_not_test
  "no matching function for call to .mint_det_safe_key\\("
  "required for the satisfaction of .CtxMintsTestBandKey<Ctx>.")
fixy_neg_compile_test(neg_bands_alloc_class_key_without_context
  "no matching function for call to .mint_alloc_class_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_bands_alloc_class_key_context_not_test
  "no matching function for call to .mint_alloc_class_key\\("
  "required for the satisfaction of .CtxMintsTestBandKey<Ctx>.")
fixy_neg_compile_test(neg_bands_wait_key_without_context
  "no matching function for call to .mint_wait_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_bands_wait_key_context_not_test
  "no matching function for call to .mint_wait_key\\("
  "required for the satisfaction of .CtxMintsTestBandKey<Ctx>.")
fixy_neg_compile_test(neg_bands_opaque_lifetime_key_without_context
  "no matching function for call to .mint_opaque_lifetime_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_bands_opaque_lifetime_key_context_not_test
  "no matching function for call to .mint_opaque_lifetime_key\\("
  "required for the satisfaction of .CtxMintsTestBandKey<Ctx>.")
fixy_neg_compile_test(neg_bands_opaque_lifetime_no_key
  "neg_bands_opaque_lifetime_no_key\\.cpp:8:[0-9]+: error: use of deleted function .B fixy::mint_band\\(band_value_t<B>\\) .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DurabilityLattice::At<foundation::algebra::lattices::Lifetime::PER_FLEET>"
  "a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first")
fixy_neg_compile_test(neg_bands_page_backing_key_outside_door
  "neg_bands_page_backing_key_outside_door\\.cpp:8:[0-9]+: error: .constexpr fixy::PageBackingKey::PageBackingKey\\(\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_page_backing_key_kept
  "neg_bands_page_backing_key_kept\\.cpp:11:[0-9]+: error: .constexpr fixy::PageBackingKey::PageBackingKey\\(const fixy::PageBackingKey&\\). is private within this context"
  "fixy/Bands\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_bands_page_backing_key_without_context
  "no matching function for call to .mint_page_backing_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_bands_page_backing_key_context_not_test
  "no matching function for call to .mint_page_backing_key\\("
  "required for the satisfaction of .CtxMintsTestBandKey<Ctx>.")
fixy_neg_compile_test(neg_bands_page_backing_no_key
  "neg_bands_page_backing_no_key\\.cpp:7:[0-9]+: error: use of deleted function .B fixy::mint_band\\(band_value_t<B>\\) .with B = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::PageBackingLattice::At<foundation::algebra::lattices::PageBackingTag::Huge>"
  "a gate reads the tier of this band as evidence, so its mint takes the key of its lattice first")

# The test door of a census of a span takes a context that owns Test, and no
# other door states a census.
fixy_neg_compile_test(neg_os_test_census_without_context
  "no matching function for call to .mint_test_census\\(const foundation::os::CommittedRange&, foundation::core::BitSet<64, foundation::core::Index<64> >\\)."
  "candidate expects 3 arguments, 2 provided")
fixy_neg_compile_test(neg_os_test_census_context_not_test
  "no matching function for call to .mint_test_census\\("
  "required for the satisfaction of .CtxStatesCensus<Ctx>.")
# The key of a held take of a slot of a stash takes a context that owns Test,
# and a call with no context does not compile.
fixy_neg_compile_test(neg_concurrent_held_take_without_context
  "no matching function for call to .mint_held_take_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_concurrent_held_take_context_not_test
  "no matching function for call to .mint_held_take_key\\("
  "required for the satisfaction of .CtxHoldsTake<Ctx>.")
# The test door of a refused decommit takes a context that owns Test, and a
# reservation refuses its decommits only with the key of that door.
fixy_neg_compile_test(neg_os_refuse_decommits_context_not_test
  "no matching function for call to .refuse_decommits\\("
  "required for the satisfaction of .CtxRefusesDecommits<Ctx>.")
fixy_neg_compile_test(neg_os_refuse_decommits_without_key
  "no matching function for call to .foundation::os::Reservation::refuse_decommits\\(\\)."
  "candidate expects 1 argument, 0 provided")
# The test door of a planted clock takes a context that owns Test, and the
# vDSO door plants a clock only with the key of that door.
fixy_neg_compile_test(neg_os_plant_clock_context_not_test
  "no matching function for call to .plant_clock\\("
  "required for the satisfaction of .CtxPlantsClock<Ctx>.")
fixy_neg_compile_test(neg_os_plant_vdso_clock_without_key
  "could not convert .foundation::core::none. from .const foundation::core::NoValue."
  "to .foundation::os::VdsoClockPlantKey.")
# The key of the signal door takes a context that owns Test, and a call with
# no context does not compile.
fixy_neg_compile_test(neg_os_signal_key_without_context
  "no matching function for call to .mint_test_signal_key\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_os_signal_key_context_not_test
  "no matching function for call to .mint_test_signal_key\\("
  "required for the satisfaction of .CtxTestsSignals<Ctx>.")
# The mint of the purger of the host takes a context that admits the two calls of a
# purge and owns Alloc, and a decay time of the type of nanoseconds.
fixy_neg_compile_test(neg_os_chunk_purger_mint_on_foreground
  "no matching function for call to .mint_host_chunk_purger\\("
  "required for the satisfaction of .CtxMintsChunkPurger<Ctx>.")
fixy_neg_compile_test(neg_os_chunk_purger_mint_with_raw_decay
  "no matching function for call to .mint_host_chunk_purger\\("
  "cannot convert .10000000000. .type .uint64_t. .aka .long unsigned int... to type .foundation::os::Nanoseconds.")
# Each step of the purge of the host takes the proof of the turn of a step, and only
# the door of the purge makes one.
fixy_neg_compile_test(neg_os_purge_turn_outside_its_door
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = foundation::alloc::HostChunkPurgeDoor. Role = foundation::alloc::HostPurgeTurn.. is private within this context"
  "neg_os_purge_turn_outside_its_door\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_os_purge_step_with_no_turn
  "no matching function for call to .foundation::alloc::HostChunkPurgeDoor::purge_\\("
  "neg_os_purge_step_with_no_turn\\.cpp:[0-9]+:[0-9]+: error:")
# Each change of the state of the memory helper and each read of a handle of its
# threads takes the proof of its turn.
fixy_neg_compile_test(neg_os_memory_helper_state_with_no_turn
  "no matching function for call to .fixy::pages::MemoryHelperThread::set_run\\(fixy::pages::MemoryHelperRun\\)."
  "neg_os_memory_helper_state_with_no_turn\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_os_memory_helper_handle_with_no_turn
  "no matching function for call to .fixy::pages::MemoryHelperThread::present\\(\\) const."
  "neg_os_memory_helper_handle_with_no_turn\\.cpp:[0-9]+:[0-9]+: error:")

# A RecipeSpec takes its two axes at mint_recipe_spec and nowhere else.
# Braces meet no constructor, and the door refuses a reference payload and
# a payload that cannot move.
fixy_neg_compile_test(neg_recipe_spec_braces_without_door
  "no matching function for call to .foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::ToleranceLattice>, foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::RecipeFamilyLattice> >, int, fixy::BandDoor>::Graded\\(<brace-enclosed initializer list>\\)."
  "candidate [0-9]+: .template<class Authority> +requires +admits_authority_<Authority> constexpr foundation::algebra::Graded<M, L, T, Door>::Graded\\(const foundation::algebra::grade_key<Authority>&, T, grade_type\\)")
fixy_neg_compile_test(neg_mint_recipe_spec_reference_payload
  "required for the satisfaction of .RecipeSpecPayload<T>. \\[with T = int&\\]"
  "the expression .is_object_v<T> \\[with T = int&\\]. evaluated to .false.")
fixy_neg_compile_test(neg_mint_recipe_spec_immovable_payload
  "required for the satisfaction of .RecipeSpecPayload<T>. \\[with T = <unnamed>::Pinned\\]"
  "required for the satisfaction of .move_constructible<T>. \\[with T = <unnamed>::Pinned\\]")
# The two axes are stored through their order duals, so weaken() only
# relaxes a claim.  A move from RELAXED to BITEXACT stops the constant
# evaluation at the guard in weaken(), and the second regex names the
# dual lattice that the guard compared in.
fixy_neg_compile_test(neg_recipe_spec_weaken_to_a_tighter_tier
  "foundation/algebra/Graded\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE."
  "expansion of .foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::ToleranceLattice>, .*::weaken<")

# ── The eight value wrappers ──────────────────────────────────────────
fixy_test(test_os_temporary_file)
fixy_test(test_owned_mmap)
fixy_test(test_constant_time)

# A length mismatch in ct::eq is a caller bug.  The check stops a constant
# evaluation, and the expansion note names the macro inside the header.
fixy_neg_compile_test(neg_ct_eq_length_mismatch_at_consteval
  "non-constant condition for static assertion"
  "foundation/core/ConstantTime\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_FATAL_INVARIANT.")
# Two static extents that differ reach a deleted overload, so the
# mismatch stops the compile rather than the run.  The second regex is
# the reason that the deleted overload states.  GCC 16 prints a parameter
# type with the template parameter names of the first template that made
# the same type, so the first regex accepts each name.  The bindings after
# "with" still pin the two extents.
fixy_neg_compile_test(neg_ct_eq_static_view_extent_mismatch
  "use of deleted function .bool foundation::core::ct::eq\\(foundation::core::View<[A-Za-z]+, [A-Za-z]+>, foundation::core::View<[A-Za-z]+, [A-Za-z]+>\\) .with A = const std::byte. B = const std::byte. long unsigned int N = 3. long unsigned int M = 5."
  "ct::eq: the two views have static extents that differ, so they cannot hold one tag")
fixy_test(test_cyclic_buffer)
# A body of each door that lends an object gives a loan of the process or of an outer call
# back, and no borrow of the lent object.
fixy_test(test_result_loans)

# The ring rejects a capacity that is not a power of two.  Its cursor
# finds a slot with a mask, and a mask gives the remainder only for a
# power of two.  The ring also rejects a push of a const element, because
# a push writes into the slot that it gets.
# An update of a ring and a door of a lock lend no element that can keep a borrow
# of a local of the body (LentElement of foundation/core/CaptureStore.h).
fixy_neg_compile_test(neg_cyclic_buffer_update_keeps_a_view
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
fixy_neg_compile_test(neg_locked_data_keeps_a_view
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame.*lends no element that can keep a borrow of a local")
fixy_neg_compile_test(neg_locked_value_keeps_a_view
  "no matching function for call to .foundation::Locked<.anonymous.::Holder>::with\\("
  "required for the satisfaction of .LentElement<T>.")
# An argument that a door forwards to its body can keep no borrow of a local of the
# body (LentArgument of foundation/core/CaptureStore.h).  test_moved_argument moves an
# object with a View into each door, and it counts the moves.
fixy_test(test_moved_argument)
fixy_neg_compile_test(neg_mint_own_holder_argument_keeps_a_view
  "no matching function for call to .mint_keyed\\("
  "the expression .\\(LentArgument<Arguments> && \\.\\.\\.\\) \\[with Arguments = \\{<unnamed>::Holder&\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_run_kernel_argument_keeps_a_view
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a body of a frame door stores no borrow outside the frame.*same holds for an argument that the door forwards")
fixy_neg_compile_test(neg_spin_until_argument_keeps_a_view
  "no matching function for call to .spin_until\\("
  "the expression .\\(LentArgument<Lent&> && \\.\\.\\.\\) \\[with Lent = \\{<unnamed>::Holder\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_wait_for_argument_keeps_a_view
  "use of deleted function .void fixy::concurrent::wait_for\\(const Ctx&, EventCount&, Lent&, Condition&&\\)"
  "a body of a wait keeps no borrow of its own local past the call.*same holds for an object that the wait lends")
# No capture of the condition of a wait, of the predicate of a spin, of the poll
# of a latch and of the check of a park keeps a borrow of a local of that body
# (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
fixy_neg_compile_test(neg_wait_for_condition_stores_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::wait_for\\(const Ctx&, EventCount&, Condition&&\\)"
  "a body of a wait keeps no borrow of its own local past the call")
fixy_neg_compile_test(neg_wait_for_condition_keeps_a_view_for_its_next_call
  "use of deleted function .void fixy::concurrent::wait_for\\(const Ctx&, EventCount&, Condition&&\\)"
  "a body of a wait keeps no borrow of its own local past the call")
fixy_neg_compile_test(neg_spin_until_predicate_stores_a_view_in_a_capture
  "use of deleted function .void fixy::time::spin_until\\("
  "a body of a wait keeps no borrow of its own local past the call")
fixy_neg_compile_test(neg_pair_latch_poll_stores_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::PairLatch::wait\\(const Ctx&, Poll&&\\)"
  "a body of a wait keeps no borrow of its own local past the call")
fixy_neg_compile_test(neg_park_check_stores_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::ParkWord::park_unless\\("
  "a body of a wait keeps no borrow of its own local past the call")
# A part of a park has a reason of its own, and its cure stands first.
fixy_neg_compile_test(neg_park_part_stores_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::ParkWord::park_unless\\("
  "A lambda captures such an object as const, as in \\[&name = std::as_const\\(object\\)\\]")
fixy_neg_compile_test(neg_park_part_keeps_a_view_in_a_private_member
  "use of deleted function .void fixy::concurrent::ParkWord::park_unless\\("
  "make each View and each Ref of its class a const member")
fixy_neg_compile_test(neg_park_part_of_a_class_with_no_name
  "use of deleted function .void fixy::concurrent::ParkWord::park_unless\\("
  "give the part as std::as_const\\(part\\) when the check only reads it")
fixy_neg_compile_test(neg_wait_for_condition_gives_a_view_to_a_call_ref
  "use of deleted function .void fixy::concurrent::wait_for\\(const Ctx&, EventCount&, Condition&&\\)"
  "A CallRef hides the captures of its callable, so give the wait the callable itself, and capture no CallRef")
fixy_neg_compile_test(neg_cyclic_buffer_capacity_not_a_power_of_two
  "template constraint failure for .template<class T, long unsigned int N, class HolderBrand> +requires \\(IsBrand<HolderBrand>\\) && \\(N > 0"
  "== 0 && \\(DroppablePayload<T>\\)\\) class fixy::CyclicBuffer.")
# The member of the door class of each fixy header above foundation/core/Frame.h
# gives the key of the frame doors only to the owners of that header, so a unit
# that is no owner builds no ViewMut of a brand that it names.
foreach(_frame_key_door owned_region:OwnedRegion cyclic_buffer:CyclicBuffer thread_tasks:ThreadTasks
        parallel_for:ParallelFor lane_ring:LaneRing merge_ring:MergeRing)
  string(REPLACE ":" ";" _frame_key_parts "${_frame_key_door}")
  list(GET _frame_key_parts 0 _frame_key_file)
  list(GET _frame_key_parts 1 _frame_key_class)
  fixy_neg_compile_test(neg_${_frame_key_file}_frame_key_door_private
    "static constexpr foundation::core::detail::FrameKey foundation::core::${_frame_key_class}FrameKeyDoor::key_\\(\\). is private within this context"
    "neg_${_frame_key_file}_frame_key_door_private\\.cpp:[0-9]+:[0-9]+: error")
endforeach()
# The doors of a CyclicBuffer lend one slot to a body, and a held ring holds
# its own key.  A body that reaches the ring, through a capture, a helper or a
# member of a captured object, and a body that gives its slot out do not
# compile, a held ring does not copy or move, and the maker of a held ring
# refuses an element that can throw at its start.
foreach(_held_claim nested_slot_door helper_has_no_key)
  fixy_neg_compile_test(neg_cyclic_buffer_${_held_claim}
    "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_claim\\(Body&&\\) &"
    "a body of a door of a keyed holder reaches the holder or an object that holds it")
endforeach()
fixy_neg_compile_test(neg_cyclic_buffer_body_gives_its_slot_out
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_claim\\(Body&&\\) &"
  "a later claim reuses each slot of a CyclicBuffer, so the result of a door holds no reference and no address")
# A body of the update or the read of a ring of Unkeyed that reaches a writer
# of the ring meets the deleted twin of the arm door call_arm.
foreach(_cyclic_arm update_writes_its_ring read_writes_its_ring)
  fixy_neg_compile_test(neg_cyclic_buffer_${_cyclic_arm}
    "use of deleted function .constexpr void foundation::core::(call_arm|admit_arm)\\(const Receiver&"
    "an arm of a borrow match reaches a writer of an object of the type of the sum")
endforeach()
fixy_neg_compile_test(neg_cyclic_buffer_body_keeps_its_slot
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
# A body of a door of a ring that holds a token by value meets the linear
# twin of its door, and a body of the read of a ring of Unkeyed that keeps a
# Ref of its element meets the store twin of the read.
fixy_neg_compile_test(neg_cyclic_buffer_read_body_keeps_its_slot
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_slot\\(foundation::core::Index<Count>, Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
foreach(_cyclic_linear read keyed_read)
  fixy_neg_compile_test(neg_cyclic_buffer_${_cyclic_linear}_body_holds_a_linear_value
    "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_slot\\(foundation::core::Index<Count>, Body&&\\) const &"
    "the body holds a linear value by value, and the door calls it with no consume")
endforeach()
fixy_neg_compile_test(neg_cyclic_buffer_update_body_holds_a_linear_value
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_cyclic_buffer_keyed_claim_body_holds_a_linear_value
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_claim\\(Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_cyclic_buffer_keyed_fresh_claim_body_holds_a_linear_value
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_fresh_claim\\(Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_cyclic_buffer_keyed_slot_body_holds_a_linear_value
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_slot\\(foundation::core::Index<Count>, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
# A read of a held ring refuses a body that reaches the ring, because a claim
# in the body would end the element that it reads.
foreach(_keyed_read captures_the_key reaches_the_key_by_a_member)
  fixy_neg_compile_test(neg_cyclic_buffer_keyed_read_${_keyed_read}
    "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_slot\\(foundation::core::Index<Count>, Body&&\\) const &"
    "a body of a door of a keyed holder reaches the holder or an object that holds it")
endforeach()
# A move of a held ring would end the element that a body of a frame of the
# ring holds, so a held ring does not move.
fixy_neg_compile_test(neg_cyclic_buffer_keyed_move
  "use of deleted function .constexpr fixy::CyclicBuffer<T, N, HolderBrand>::CyclicBuffer\\(fixy::CyclicBuffer<T, N, HolderBrand>&&\\)"
  "a holder does not move, so a body of a door finds no second holder of its storage")
# A claim ends or replaces the element of its slot, so a ring holds no element
# that a holder cannot drop.
fixy_neg_compile_test(neg_cyclic_buffer_of_a_linear_element
  "template constraint failure for .template<class T, long unsigned int N, class HolderBrand> +requires \\(IsBrand<HolderBrand>\\) && \\(N > 0"
  "required for the satisfaction of .DroppablePayload<T>. \\[with T = test_cyclic_buffer_linear_element::Ticket\\]")
# A CyclicBuffer with no brand lends no slot that a body writes: a helper, a Ref
# and a push in the body ended the element that the body held.  Its value doors
# refuse an element that does not copy or that can throw at a move.  An update
# of an element with no nothrow assignment runs no code of the element while
# its slot holds no element.
fixy_neg_compile_test(neg_cyclic_buffer_unkeyed_claim_beside_a_helper
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_claim\\(Body&&\\) &"
  "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim the same slot")
fixy_neg_compile_test(neg_cyclic_buffer_unkeyed_fresh_claim_beside_a_ref
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_fresh_claim\\(Body&&\\) &"
  "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim the same slot")
fixy_neg_compile_test(neg_cyclic_buffer_unkeyed_slot_beside_a_push
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::with_slot\\(foundation::core::Index<Count>, Body&&\\) &"
  "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim the same slot")
fixy_neg_compile_test(neg_cyclic_buffer_update_of_an_element_that_moves_only
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "update gives the body a copy of the element and moves the copy back, so the element copies and moves with no throw")
fixy_neg_compile_test(neg_cyclic_buffer_update_ends_in_slot
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::update\\(foundation::core::Index<Count>, Body&&\\) &"
  "update of an element with no nothrow assignment ends the element in its slot and starts the copy there")
fixy_neg_compile_test(neg_cyclic_buffer_push_new_ends_in_slot
  "use of deleted function .void fixy::CyclicBuffer<T, N, HolderBrand>::push_new\\(T&&\\) &"
  "push_new of an element with no nothrow assignment ends the old element and starts the new one in its slot")
fixy_neg_compile_test(neg_cyclic_buffer_keyed_copy_of_element_code
  "use of deleted function .constexpr fixy::CyclicBuffer<T, N, HolderBrand>::CyclicBuffer\\(const fixy::CyclicBuffer<T, N, HolderBrand>&\\)"
  "a holder keeps the one key of its owner: a copy would be a second key")
fixy_neg_compile_test(neg_cyclic_buffer_owner_no_default
  "no matching function for call to .mint_keyed\\(const fixy::CyclicBufferOwner<.anonymous.::ThrowingDefault, 4>&\\)."
  "the expression .is_nothrow_default_constructible_v<T> \\[with T = <unnamed>::ThrowingDefault\\]. evaluated to .false.")
fixy_neg_compile_test(neg_cyclic_buffer_push_of_a_const_element
  "template constraint failure for .template<class T, long unsigned int N>  requires \\(OwnedElement<T>\\) && \\(IndexCount<N>\\)"
  "required for the satisfaction of .OwnedElement<T>. \\[with T = const test_cyclic_buffer_const_element::Reading\\]")
fixy_test(test_saturated)
fixy_test(test_saturate)

# The four refusals of fixy/Saturate.h.  Each fixture name starts with
# neg_sat_, the name of the namespace fixy::sat.  An into helper takes a
# mutable reference.  A from helper returns Saturated<T>, not T.  A det
# helper returns the pure band, not the Saturated<T> inside it.  A det
# result goes to another tier only through relax.  Each fixture is matched
# on the qualified type or signature that the compiler prints, and the
# source of the fixture never spells that form.
fixy_neg_compile_test(neg_sat_into_const_dest
  "no matching function for call to .add_sat_into\\(const foundation::core::Saturated<unsigned int>&, unsigned int\\)."
  "add_sat_into\\(const foundation::core::Saturated<unsigned int>&, unsigned int\\)")
fixy_neg_compile_test(neg_sat_checked_raw_escape
  "cannot convert .foundation::core::Saturated<unsigned int>. to .unsigned int. in initialization"
  "foundation::core::Saturated<unsigned int>")
fixy_neg_compile_test(neg_sat_det_raw_result_escape
  "conversion from .fixy::sat::DetSatPure<unsigned int>. \\{aka .foundation::algebra::Graded<"
  "to non-scalar type .foundation::core::Saturated<unsigned int>. requested")
fixy_neg_compile_test(neg_sat_det_cross_tier_assignment
  "conversion from .Graded<\\[\\.\\.\\.\\],At<foundation::algebra::lattices::DetSafeTier::Pure>,\\[\\.\\.\\.\\],\\[\\.\\.\\.\\]>."
  "to non-scalar type .Graded<\\[\\.\\.\\.\\],At<foundation::algebra::lattices::DetSafeTier::PhiloxRng>,\\[\\.\\.\\.\\],\\[\\.\\.\\.\\]>. requested")
fixy_test(test_checked)
fixy_test(test_bits)
# div_ceil, align_up and ilog2 hold their definitions on each pair of bytes,
# the edges of each width and the draws of a property.  A zero divisor and
# the minimum by -1 of div_ceil end the process.
fixy_test(test_core_integer_rounding)
crucible_property_test(test_core_integer_rounding)
# The storage formats f16, bf16, fp8_e4m3 and fp8_e5m2.  Each widen gives the
# bits of the PyTorch table of storage_float/, and each round holds the
# boundary table with each difference from PyTorch named.  F16C gives the
# bits of the portable code under each MXCSR state.
fixy_test(test_core_storage_float)
# Each round on each of the 2^32 binary32 inputs, against the rule of the
# header, the product arm, F16C, the half casts of GCC and AVX-512 BF16.  The
# test runs on one thread, so ThreadSanitizer finds no bug class in it, and
# the tsan preset does not build its 256 parts.  Each other preset runs them.
if(NOT CRUCIBLE_TSAN)
  fixy_parted_test(test_core_storage_float_exhaustive 256)
endif()
# A storage value has no compare, takes no float without a named round, and
# a round takes no double.
fixy_neg_compile_test(neg_core_storage_float_compare
  "use of deleted function .bool foundation::core::StorageFloatOf<Format>::operator==\\(const foundation::core::StorageFloatOf<Format>&\\) const \\[with Format = foundation::core::detail::Binary16Format\\]."
  "compare two storage values as numbers after widen, or as bits through raw\\(\\)")
fixy_neg_compile_test(neg_core_storage_float_from_float
  "conversion from .float. to non-scalar type .const foundation::core::fp8_e4m3."
  "neg_core_storage_float_from_float.cpp:7:")
fixy_neg_compile_test(neg_core_storage_float_round_double
  "no matching function for call to .round_nonsaturating<foundation::core::bf16>\\(const double&\\)."
  "required for the satisfaction of .same_as<From, float>. \\[with From = double\\]")

# The leak witness is one reflection query over the atom catalog, so no
# translation unit can mint an authorization out of a type of its own.
fixy_neg_compile_test(neg_owned_mmap_release_without_leak_atom
  "no matching function for call to .fixy::OwnedMmap<.*>::release\\("
  "constraints not satisfied"
  "required for the satisfaction of .IsLeakAtom<LeakAtom>."
  "required for the satisfaction of .IsInstanceOf<G, \\^\\^fixy::atom::leak::resource>. \\[with G = <unnamed>::NotALeakAtom\\]")
# The leak concept reads no trait, so a specialization that tries to add
# a class to the set of leak atoms has no template to name.
fixy_neg_compile_test(neg_leak_atom_specialized_trait
  "expected initializer before .<. token"
  "neg_leak_atom_specialized_trait\\.cpp:17:49: error:")

# The bit operators are hidden friends, so two Bits over different enums
# share none of them.
fixy_neg_compile_test(neg_bits_cross_enum_operand
  "no match for .operator\\|."
  "operand types are .const foundation::core::Bits<.*Perm>. and .const foundation::core::Bits<.*Colour>."
  "no known conversion for argument 2 from .const foundation::core::Bits<.*Colour>. to .*Perm.")

# The carrier admits a float; the three checked operations do not,
# because the clamp they report is the end of an integer range.
fixy_neg_compile_test(neg_saturated_checked_op_on_float
  "no matching function for call to .add_sat_checked\\(float, float\\)."
  "constraints not satisfied"
  "required for the satisfaction of .integral<T>. \\[with T = float\\]")

# The value of a Saturated is read-only after construction, so the flag
# keeps describing it.  The accessor gives a const reference, and a write
# through it does not compile.
fixy_neg_compile_test(neg_saturated_value_write_after_clamp
  "assignment of read-only location"
  "foundation::core::Saturated<unsigned char>::value\\(\\)")

# No plain value converts into a Saturated.  exact() states that no clamp
# made a value.  The witness fixture of Saturated refuses a flag that a
# caller states.
fixy_neg_compile_test(neg_saturated_implicit_from_value
  "conversion from .uint32_t. \\{aka .unsigned int.\\} to non-scalar type .const foundation::core::Saturated<unsigned int>. requested"
  "foundation::core::Saturated<unsigned int>")

# The ninth value-wrapper header.  fixy/os/Path.h holds the declarations
# and, after them, the sanitizer that reads them.
fixy_test(test_path)

# CipherPath has no edge into Sanitized, so its lane never reaches the
# sanitizer.
fixy_neg_compile_test(neg_path_sanitize_unadmitted_source
  "no matching function for call to .sanitize_path_no_dotdot\\("
  "constraints not satisfied"
  "required for the satisfaction of .RetagAllowed<From, typename V::earned_tag>. \\[with From = fixy::tags::source::CipherPath; V = fixy::sanitize::path_traversal::NoDotDotPath\\]"
  "no operand of the disjunction is satisfied")

# A Sanitized tag is the proof a predicate ran, so it cannot be minted
# around a raw path.
fixy_neg_compile_test(neg_path_forge_sanitized_tag
  "is private within this context"
  "fixy::Tagged<T, Tag>::Tagged\\(T\\)"
  "Tag = fixy::tags::source::Sanitized")

# ── The OS tag namespaces, walked ─────────────────────────────────────
#
# The check reads the nine namespaces rather than a hand roster, so the
# witness that it works is a class it was never told about.  The
# fixture plants one before the header, and both halves of the check
# answer: the shape walk refuses it, and the count pin sees 46 where it
# recorded 45.  fixy::mmap::advice is one of the ten namespaces, so one
# walk covers every tag namespace.
fixy_neg_compile_test(neg_os_tag_namespace_holds_a_non_tag
  "static assertion failed: fixy/atoms/Os\\.h: a class declared in one of the ten tag namespaces has state"
  "static assertion failed: fixy/atoms/Os\\.h: the ten tag namespaces hold a different number of tags"
  "the comparison reduces to .\\(48 == 47\\).")

# ── The binary session core ───────────────────────────────────────────
#
# Protocol.h is the type level: combinators, duality, composition,
# well-formedness.  Stepping.h adds the abandonment-check policy and
# the SteppingGraded contract that foundation/algebra/Modality.h
# reserved ModalityKind::Stepping for and never wrote down.
fixy_test(test_session_protocol)

# The pin of a handle: the body steps the handle under the pinned policy,
# which has no holder check, and the pin turns it back.  The test reads the
# count of the iterations across a pin, and a child shows that a dropped pinned
# handle still reports the drop.
fixy_test(test_session_pin)

# The limit of the threads of the user of thread_limit.h, in one object, so
# the tree holds one opt-out region for this oracle.  The tests of a refused
# thread start link it.
add_library(fixy_test_thread_limit OBJECT thread_limit.cpp)
target_link_libraries(fixy_test_thread_limit PRIVATE fixy)
target_compile_options(fixy_test_thread_limit PRIVATE -UNDEBUG)
if(CRUCIBLE_SAN_COMPILE_FLAGS)
  target_compile_options(fixy_test_thread_limit PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
endif()

# Handle.h is the runtime half.  The test forks a child to prove the
# abandonment policy's destructor really runs, so a passing run prints
# one abandonment banner on stderr from that child.  A child also shows that
# a forked channel whose threads do not start gives the refusal.
fixy_test(test_session_handle test_session_handle.cpp $<TARGET_OBJECTS:fixy_test_thread_limit>)

# A declared read or write under check::Off opens a wait scope that reads
# no clock, and a tracked scope reads it first at its first trace point.
fixy_test(test_session_watch_cost)

# The deadlock detector compares two traces of one wait link for link.  Two
# different cycles of one digest are no deadlock, and one cycle at two
# traces of one wait is.
fixy_test(test_session_watch_cycle)

# The hook of the end of a thread of the watch runs before the hook of the
# dense slot of the thread, so the watch clears its record while the slot
# still holds the generation of the owner token.
fixy_test(test_session_watch_thread_end)

# The end of a thread when the C library refuses its hooks, and at the most
# mappings of the process.  The C library allocates for the value of a thread
# key with an index of 32 or more, so the second program takes 40 keys before
# the base.  The programs link the arm of src/foundation/os/Heap.cpp that takes
# each block from the allocator of the base, and a wrapper refuses the values
# of the key.  A child of the test makes each mapping of the limit.
#
# The program test_thread_exit_no_key takes each key before the base, so the
# base registers its hooks through the other door of the C library.
foreach(_name test_thread_exit_refusals_0_keys test_thread_exit_refusals_40_keys test_thread_exit_no_key)
  if(_name MATCHES "refusals_([0-9]+)_keys")
    add_executable(${_name} test_thread_exit_refusals.cpp)
    target_compile_definitions(${_name} PRIVATE CRUCIBLE_TEST_KEYS_BEFORE=${CMAKE_MATCH_1})
    target_link_options(${_name} PRIVATE "-Wl,--wrap=pthread_setspecific")
    crucible_test_reads_emulator(${_name})
  else()
    add_executable(${_name} ${_name}.cpp)
  endif()
  target_link_libraries(${_name} PRIVATE fixy_on_hearth)
  target_compile_options(${_name} PRIVATE -UNDEBUG)
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(${_name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${_name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()
  add_test(NAME ${_name} COMMAND ${_name})
  set_tests_properties(${_name} PROPERTIES LABELS "fixy")
  if(CRUCIBLE_TSAN)
    set_tests_properties(${_name} PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
  endif()
endforeach()

# Entry.h holds the context-bound entry points with the empty permission
# set: mint_session, and with_session, which lends the Resource by move.
fixy_test(test_session_entry)

# The label word of a keyed branch is one value in every translation
# unit.  The two files include the headers in different orders and each
# registers a combinator of its own, and main compares their words.
fixy_test(test_session_wire_word test_session_wire_word.cpp test_session_wire_word_peer.cpp)

# A keyed message is its label word and then its value.  Two roles of a
# projected global type run on two threads over one channel, and each
# side checks the value that it reads.
fixy_test(test_session_projected_value)

# The adversarial campaign: legal code that tries to drop a protocol,
# reuse a handle or make a deadlock.  Each attack runs in a child process
# with a deadline, and the attacks that succeed are pinned on a ledger
# that can only shrink.
fixy_test(test_session_handle_attacks)
# A sanitizer gives a thread an alternate signal stack of its own, and it
# installs a handler of SIGSEGV.  With use_sigaltstack=0 and handle_segv=0,
# the cases of a stack overflow see only the alternate stacks of the watch
# hooks and of the thread door, so the test fails when the base gives none.
# The previous action of SIGSEGV is then the default action, and the overflow
# ends the child with SIGSEGV in each build.  A build with no sanitizer
# ignores the options.
set(_attacks_signal_options "use_sigaltstack=0:handle_segv=0")
if(CRUCIBLE_TSAN)
  set_property(TEST test_session_handle_attacks PROPERTY ENVIRONMENT
    "TSAN_OPTIONS=halt_on_error=1:${_attacks_signal_options}")
else()
  set_property(TEST test_session_handle_attacks PROPERTY ENVIRONMENT
    "ASAN_OPTIONS=${_attacks_signal_options}" "UBSAN_OPTIONS=${_attacks_signal_options}")
endif()
# qemu user mode runs no handler of the base on an overflowed thread of the
# thread door, and the attack test accepts that only under the emulator.
crucible_test_reads_emulator(test_session_handle_attacks)

# Delegation moves a live handle into a message and keeps its watch
# record live.  The keys of the private surfaces have the sealed shape of
# a passkey.
fixy_test(test_session_endpoint_transfer)

# The slots of a handle: each step that moves a token or a loan takes it out
# of the slots of the sender and puts it into the slots of the receiver, for
# each slot form.  A token slot takes no byte, and a loan slot takes the 8
# bytes of the Identity of its loan.  A release of another run of one mint site
# ends the process.
fixy_test(test_session_slot_forms)

# The handle factory builds a handle at a position that its caller names,
# and the door of the mints opens a session on it.  The builders are
# private, each class is final, and the keys befriend only classes that
# fixy/session/Handle.h defines.  A specialization of a template that
# stands beside the factory gets no access, and neither does a class that
# another translation unit defines under the name of a door.  A second
# definition of a befriended class is a redefinition error.  Each public
# member of the door of the mints states the whole gate of its mint.
fixy_neg_compile_test(neg_sess_handle_factory_called_outside
  "is private within this context"
  "fixy::session::HandleFactory::make_")
fixy_neg_compile_test(neg_sess_handle_factory_derived_look_alike
  "cannot derive from .final. base"
  "HandleFactory")
fixy_neg_compile_test(neg_sess_handle_factory_friend_specialized
  "is private within this context"
  "fixy::session::HandleFactory::make_.Resource, fixy::session::HoldSlots<PS>, fixy::session::detail::step_origin. .with Proto = fixy::session::Recv<int, fixy::session::End>. Resource = neg_sess_handle_factory_friend_specialized_types::Wire")
fixy_neg_compile_test(neg_sess_handle_base_sibling_specialized
  "is protected within this context"
  "fixy::session::SessionHandleBase<Proto, Derived, Policy>::mark_consumed_.. .with Proto = fixy::session::Send<int, fixy::session::End>")
fixy_neg_compile_test(neg_sess_handle_factory_door_defined_elsewhere
  "is private within this context"
  "fixy::session::HandleFactory::make_.Resource, fixy::session::HoldSlots<PS>, fixy::session::detail::step_origin. .with Proto = fixy::session::Recv<int, fixy::session::Continue>. Resource = neg_sess_handle_factory_door_defined_elsewhere_types::Wire")
fixy_neg_compile_test(neg_sess_session_open_key_door_defined_elsewhere
  "is private within this context"
  "constexpr fixy::session::SessionOpenKey::SessionOpenKey..")
fixy_neg_compile_test(neg_sess_handle_factory_redefined
  "redefinition of .class fixy::session::HandleFactory."
  "previous definition of .class fixy::session::HandleFactory.")
fixy_neg_compile_test(neg_sess_mint_door_states_the_gate
  "no matching function for call to .fixy::session::SessionMintDoor::open<fixy::session::Send<int, fixy::session::Continue>, fixy::session::DefaultAbandonmentPolicy, fixy::TestRunnerCtx, neg_sess_mint_door_states_the_gate_types::Wire"
  "satisfaction of .is_well_formed_v<Proto>. .with Proto = fixy::session::Send<int, fixy::session::Continue>.")
fixy_neg_compile_test(neg_sess_mint_door_derived_look_alike
  "cannot derive from .final. base"
  "SessionMintDoor")

# A rewind opens a session at a position inside a protocol, for the
# rollback of fixy/session/Checkpoint.h.  It refuses a position that no
# mint admits from its start, and a handle at End that a callback entry
# owns.
fixy_neg_compile_test(neg_sess_rewind_unresumable
  "no matching function for call to .fixy::session::HandleFactory::rewind<fixy::session::Continue, void>"
  "satisfaction of .ResumablePosition<R, LoopCtx>. \\[with R = fixy::session::Continue; LoopCtx = void\\]")
fixy_neg_compile_test(neg_sess_rewind_branded
  "no matching function for call to .fixy::session::HandleFactory::rewind<fixy::session::End, void>"
  "satisfaction of .carries_brand<EndLoopCtx, void>. .with EndLoopCtx = fixy::session::detail::LoopFrame<void, void, neg_sess_rewind_branded_types::Body>.")
# A rewind of a channel rewinds its two ends together and links the two new
# records.  The two ends of a channel share one priority.
fixy_neg_compile_test(neg_sess_rewind_channel_priorities_differ
  "no matching function for call to .fixy::session::HandleFactory::rewind_channel<fixy::session::End, void>"
  "satisfaction of .ChannelEndsShareAPriority<Resource, PeerResource>. \\[with Resource = neg_sess_rewind_channel_priorities_differ_types::LowWire; PeerResource = neg_sess_rewind_channel_priorities_differ_types::HighWire\\]")
# The loops around the two ends of a channel at End face each other.  An end
# in a loop and an end in no loop are the ends of two channels.
fixy_neg_compile_test(neg_sess_rewind_channel_loops_differ
  "no matching function for call to .fixy::session::HandleFactory::rewind_channel<fixy::session::End, void>"
  "satisfaction of .ChannelEndsShareALoop<EndLoopCtx, PeerEndLoopCtx>.")
# Each end of a test channel and of a rewound channel carries the brand of
# an end of a channel, so no end of a channel rewinds alone, and the rewind
# of a channel takes no end of no channel.
fixy_neg_compile_test(neg_sess_rewind_end_of_a_test_channel
  "no matching function for call to .fixy::session::HandleFactory::rewind<neg_sess_rewind_end_of_a_test_channel_types::Once, void>"
  "satisfaction of .carries_brand<EndLoopCtx, void>. .with EndLoopCtx = fixy::session::detail::LoopFrame<void, void, fixy::session::detail::channel_end_brand>.")
fixy_neg_compile_test(neg_sess_rewind_end_of_a_rewound_channel
  "no matching function for call to .fixy::session::HandleFactory::rewind<neg_sess_rewind_end_of_a_rewound_channel_types::Once, void>"
  "satisfaction of .carries_brand<EndLoopCtx, void>. .with EndLoopCtx = fixy::session::detail::LoopFrame<void, void, fixy::session::detail::channel_end_brand>.")
# The refusal of a test channel on a full table gives back the two
# Resources.  The refusal and its Resources are [[nodiscard]], so an arm that
# discards the Resources does not compile.
fixy_neg_compile_test(neg_sess_untracked_channel_dropped
  "ignoring return value of"
  "fixy::session::UntrackedChannel<ResourceA, ResourceB>::take_resources")
fixy_neg_compile_test(neg_sess_rewind_channel_end_of_no_channel
  "no matching function for call to .fixy::session::HandleFactory::rewind_channel<fixy::session::End, void>"
  "satisfaction of .carries_brand<EndLoopCtx, fixy::session::detail::channel_end_brand>. .with EndLoopCtx = void.")
# Each handle at End keeps the mark of its record, and the rewind of a
# channel refuses two ends whose marks do not name each other: two ends of
# two channels of one type.
fixy_test(test_session_rewind_channel)
# A receive with a stop test gives the handle back at the same Recv when the
# stop test reports before a value comes.  A declared read waits inside its
# call, where no stop test runs, so the receive refuses it.
fixy_test(test_session_recv_stop)
# A pole table that moves the label words of its channel: a select with a
# label, a keyed send, a keyed receive and a branch over a pole take the
# context of the step, and the table moves each word.
fixy_test(test_session_pole_words)
# The channel that comes from its protocol: a dialog, a dialog with labels, two questions
# for each answer, and a stream, each over two threads.  test_session_protocol_waits runs
# the same channel with sides that are late on purpose, and counts the wakes of each side.
fixy_test(test_session_protocol_channel)
fixy_test(test_session_protocol_waits)
# A wait of a session sleeps only in a context that owns Div and Alloc.  The foreground
# thread and a drain own no Div, so the two polls that sleep do not compile for them.  A
# thread whose context has Div alone could not post its outbox before a sleep.
fixy_neg_compile_test(neg_sess_wait_sleeps_on_the_foreground
  "use of deleted function .void fixy::session::watch::wait_scope::poll\\(const Ctx&\\) .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "\\[Wait_Sleeps_Without_Right\\] this poll can sleep in the kernel")
fixy_neg_compile_test(neg_sess_wait_naps_in_a_drain
  "use of deleted function .void fixy::session::watch::wait_scope::poll_on\\(const Ctx&, const foundation::os::NapWord&\\)"
  "\\[Wait_Sleeps_Without_Right\\] this poll can sleep in the kernel")
fixy_neg_compile_test(neg_sess_wait_sleeps_with_its_outbox
  "use of deleted function .void fixy::session::watch::wait_scope::poll\\(const Ctx&\\) .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Div> >"
  "the thread posts its outbox before each sleep")
fixy_neg_compile_test(neg_sess_recv_stop_declared_read
  "use of deleted function .*recv.*Transport_Shape. a receive with a stop test takes a polling read"
  "neg_sess_recv_stop_declared_read\\.cpp")
fixy_neg_compile_test(neg_sess_recv_stop_keyed_declared_read
  "use of deleted function .*recv.*Transport_Shape. a receive with a stop test takes a polling read"
  "neg_sess_recv_stop_keyed_declared_read\\.cpp")
fixy_neg_compile_test(neg_sess_branch_stop_declared_read
  "use of deleted function .*branch.*Transport_Shape. a branch with a stop test takes a polling read"
  "neg_sess_branch_stop_declared_read\\.cpp")
# A step calls its stop test, and a call is no consume.
fixy_neg_compile_test(neg_sess_branch_stop_holds_linear
  "use of deleted function .static void fixy::session::HandleFactory::branch"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_pole_send_stop_gives_no_bool
  "use of deleted function .static void fixy::session::HandleFactory::send\\(.*First&&, Second&&, Rest&& \\.\\.\\.\\)"
  "or send\\(handle, ctx, value, stop\\) with a stop test, a call with no argument that gives a bool")
fixy_neg_compile_test(neg_sess_pole_send_stop_holds_linear
  "use of deleted function .static void fixy::session::HandleFactory::send"
  "the body holds a linear value by value, and the door calls it with no consume")
# A full table of the watch gives an end of a channel no record, so the mint
# of a test channel and the rewind of a channel end the process.
fixy_test(test_session_watch_full_table)

# Delegate.h: a message that carries a live endpoint.  The test hands an
# endpoint over a channel, hands an endpoint with the token of its set in
# its slots, and checks the contravariant payload order and the refusal of
# a hand-off to a peer of the inner session.  Two fixtures for each
# refusal: no code but the delegation door builds a DelegatedSession, the
# door states the gate of the mint, no set of a sender or of a recipient
# names a region of an endpoint that it hands off, no protocol hands an
# endpoint to a peer of its session, and no handle inside a Loop or under a
# brand delegates.
fixy_test(test_session_delegation)
fixy_neg_compile_test(neg_sess_delegation_door_states_the_gate
  "no matching function for call to .fixy::session::DelegationDoor::give"
  "mismatched types .void. and .fixy::session::detail::LoopFrame<fixy::session::Loop<fixy::session::Send<int, fixy::session::Continue> >, foundation::permissions::PermSet<")
fixy_neg_compile_test(neg_sess_delegated_session_forged
  "no matching function for call to .fixy::session::DelegatedSession<fixy::session::Send<int, fixy::session::End>, neg_sess_delegated_session_forged_types::Wire"
  "DelegatedSession.const fixy::session::DelegationKey&, handle_type&&.")
fixy_neg_compile_test(neg_sess_hand_off_to_holder_of_region
  "no matching function for call to .mint_permissioned_session<neg_sess_hand_off_to_holder_of_region_types::TakesParcel>"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >")
fixy_neg_compile_test(neg_sess_hand_off_from_holder_of_region
  "no matching function for call to .mint_permissioned_session<neg_sess_hand_off_from_holder_of_region_types::GivesParcel>"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >")
fixy_neg_compile_test(neg_sess_delegated_session_forged_by_bit_cast
  "no matching function for call to .bit_cast<neg_sess_delegated_session_forged_by_bit_cast_types::Carried>"
  "is_trivially_copyable_v<_To>")
fixy_neg_compile_test(neg_sess_delegated_session_forged_by_start_lifetime_as
  "static assertion failed"
  "neg_sess_delegated_session_forged_by_start_lifetime_as_types::Wire, fixy::session::check::detail::tracked_policy<fixy::session::AbandonAction::Abort>, foundation::permissions::PermSet<> >. is not an implicit-lifetime type")
fixy_neg_compile_test(neg_sess_delegation_to_own_peer_send
  "the expression .!.delegates_to_own_peer_v<Proto>. .with Proto = fixy::session::Send<fixy::session::PeerMsg<neg_sess_delegation_to_own_peer_send_types::Bob, neg_sess_delegation_to_own_peer_send_types::Hand,"
  "evaluated to .false.")
fixy_neg_compile_test(neg_sess_delegation_to_own_peer_in_select
  "the expression .!.delegates_to_own_peer_v<Proto>. .with Proto = fixy::session::Select<fixy::session::Send<fixy::session::PeerMsg<neg_sess_delegation_to_own_peer_in_select_types::Carol, neg_sess_delegation_to_own_peer_in_select_types::Keep, int>"
  "evaluated to .false.")
fixy_neg_compile_test(neg_sess_delegation_loop_holds_an_entry_set
  "is_delegatable_handle\\(.*\\(\\^\\^ H\\) .with H = fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::Continue>, neg_sess_delegation_loop_holds_an_entry_set_types::Wire, fixy::session::detail::LoopFrame<fixy::session::Loop<"
  "evaluated to .false.")
fixy_neg_compile_test(neg_sess_delegation_branded_handle
  "is_delegatable_handle\\(.*\\(\\^\\^ H\\) .with H = fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>, neg_sess_delegation_branded_handle_types::Wire, fixy::session::detail::LoopFrame<void, void, neg_sess_delegation_branded_handle_types::Body>,"
  "evaluated to .false.")

# A channel whose two endpoints are not duals has no deadlock-freedom
# guarantee.  Both operands here are individually well-formed, so the
# refusal can only come from the duality clause.
fixy_neg_compile_test(neg_sess_dual_mismatch
  "static assertion failed"
  "fixy::session::diagnostic \\[Dual_Mismatch\\]"
  "ensure_dual<P1, P2>")

# Branch-asymmetric composition on a spine that holds no choice has no
# branch to compose into.  Walking Send -> Recv -> End reaches the End
# arm, which is the clause that refuses.
fixy_neg_compile_test(neg_sess_compose_at_branch_no_choice
  "static assertion failed"
  "fixy::session::diagnostic \\[Branch_Compose_No_Choice\\]"
  "compose_at_branch_t<P, I, Q>")

# ── The transition registry and subtyping ────────────────────────────
#
# Every operation of Protocol.h is one fold over the registry in
# fixy::session::combinators, so a node the registry does not know is
# refused where a query first meets it, and the message names it.  A
# primary template that answered for each type that it does not know
# would compile the involution and empty-choice fixtures.
fixy_neg_compile_test(neg_sess_unregistered_combinator_involutive
  "constexpr message: .*\\[Protocol_Unregistered_Combinator\\]"
  "the combinator .*Teleport<int, fixy::session::End> has no registration"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_unregistered_combinator_empty_choice
  "constexpr message: .*\\[Protocol_Unregistered_Combinator\\]"
  "the combinator .*Detour<fixy::session::Select<> > has no registration"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_unregistered_combinator_in_dual
  "constexpr message: .*\\[Protocol_Unregistered_Combinator\\]"
  "the combinator .*Teleport<int, fixy::session::End> has no registration"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# The transition algebra of fixy/session/Registry.h, Fold.h, Wire.h and
# Refinement.h: the coherence of a registry, the one fold, the payload
# preorder and the refinement preorder, over stand-in registries.
fixy_test(test_transition)

# A closure takes no label word: the word comes from a stable id, and a
# stable id refuses a type that names a closure, so two closure keys that
# print one name never share a word on the wire.
fixy_neg_compile_test(neg_label_word_of_a_closure_key
  "fixy::session::diagnostic \\[Label_Key_Without_Identity\\]: a label key of a keyed step has no stable identity"
  "rule 7 of the section on branches and labels, fixy/session/Fold.h"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# A combinator and its dual agree on whether a plain protocol may hold
# them.  The coherence check names the pair from each side.
fixy_neg_compile_test(neg_transition_plainness_differs_on_the_shape
  "the registration of template<class K> struct neg_transition_plainness_differs_on_the_shape_types::Mark is incoherent"
  "the dual disagrees on whether a plain protocol may hold it")
fixy_neg_compile_test(neg_transition_plainness_differs_on_the_dual
  "the registration of template<class K> struct neg_transition_plainness_differs_on_the_dual_types::Unmark is incoherent"
  "the dual disagrees on whether a plain protocol may hold it")

# A specialization of a combinator whose nested member disagrees with its
# template arguments is refused at the mint, and a specialized global node
# is refused at the projection.  test_session_node_members checks that the
# node reader of each layer claims each member of each combinator.
fixy_test(test_session_node_members)
fixy_neg_compile_test(neg_sess_combinator_specialized_member
  "fixy::session::diagnostic \\[Protocol_Specialized_Combinator\\]: the node fixy::session::Loop<fixy::session::Recv<int, fixy::session::Continue> >"
  "no matching function for call to .mint_session<fixy::session::Loop<fixy::session::Recv<int, fixy::session::Continue> > >"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The members_of of GCC 16 hides an alias member whose target is a closure
# type, and the check reads such a member on a copy with a stand-in.  An
# explicit specialization has its own source location, so the copy does
# not speak for it, and a member that lies behind a closure is refused.
fixy_neg_compile_test(neg_sess_combinator_closure_member_lie
  "fixy::session::diagnostic \\[Protocol_Specialized_Combinator\\]: the node fixy::session::Send<neg_sess_combinator_closure_member_lie_types::<lambda\\(\\)>, fixy::session::End>"
  "no matching function for call to .mint_session<fixy::session::Send<neg_sess_combinator_closure_member_lie_types::<lambda\\(\\)>, fixy::session::End> >"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_global_node_specialized
  "fixy::session::diagnostic \\[Projection_Specialized_Global_Node\\]: the node fixy::session::global::Branch<neg_sess_global_node_specialized_types::Hello, int, fixy::session::global::End>"
  "In instantiation of .consteval auto fixy::session::detail::proj::project_under\\(\\) \\[with G = fixy::session::global::Comm<")

# Duality keeps the Sender note, so a client and a server that name
# different roles for one choice are refused from either side.
fixy_neg_compile_test(neg_sess_compatible_server_wrong_role
  "fixy::session::diagnostic \\[Subtype_Annotation\\]: assert_compatible_server"
  "because the choice notes differ")
fixy_neg_compile_test(neg_sess_compatible_client_wrong_role
  "fixy::session::diagnostic \\[Subtype_Annotation\\]: assert_compatible_client"
  "because the choice notes differ")
# The combinators, the payload rules and the payload axioms of the
# session layer are sealed at the foot of their headers.  A registration
# that stands outside a seal stops the build: a second registration of
# Send before fixy/session/Protocol.h, and a new combinator from a user
# file after it.  The coherence rules of a registration have their
# witnesses in test/layer/checks/fixy/session/Refinement.cpp.
fixy_neg_compile_test(neg_sess_payload_rule_after_seal
  "a_registration_stands_outside_its_seal"
  "family_reading_v<.*fixy::session::combinators::core .*payload_rule>")
fixy_neg_compile_test(neg_sess_payload_rule_before_seal
  "a_registration_stands_outside_its_seal"
  "family_reading_v<.*fixy::session::combinators::core .*payload_rule>")
fixy_neg_compile_test(neg_sess_axiom_after_seal
  "a_registration_stands_outside_its_seal"
  "family_reading_v<.*fixy::session::payload_axioms::core .*subsort_axiom>")
fixy_neg_compile_test(neg_sess_combinator_registered_twice
  "a_registration_stands_outside_the_file_of_its_shape"
  "combinator_lookup_v<.*fixy::session::combinators .*struct fixy::session::Send>")
fixy_neg_compile_test(neg_sess_combinator_outside_seal
  "a_registry_root_holds_a_registration_of_its_own"
  "combinator_lookup_v<.*fixy::session::combinators .*Emit>")

# The registry of the session layer is a root of families
# (fixy/session/Registry.h).  A family is a declaration of the base, so the
# rule base-namespace refuses a family that a file outside the base plants.
# A family holds a seal for each kind of registration that it holds.  The
# home of a registration is the file of its shape, so a declaration of a
# family before its header, and a registration of a class that has no
# definition, are refused.
fixy_neg_compile_test(neg_sess_family_planted_outside_the_base
  "this file declares .fixy::session::combinators::planted::halt. in a namespace of the base, outside the base"
  "a test of this refusal is a fixture that must not compile")
fixy_neg_compile_test(neg_sess_family_declared_before_its_header
  "a_registration_stands_outside_the_file_of_its_shape"
  "combinator_lookup_v<.*struct fixy::session::Send>")
fixy_neg_compile_test(neg_sess_family_without_seal
  "a_family_holds_a_registration_with_no_seal"
  "family_reading_v<.*fixy::session::combinators::unsealed .*combinator>")
fixy_neg_compile_test(neg_sess_family_with_two_seals
  "a_kind_of_registration_has_two_seals"
  "family_reading_v<.*fixy::session::combinators::sealed_twice .*combinator>")
fixy_neg_compile_test(neg_sess_registered_class_without_definition
  "a_registered_class_has_no_definition_here"
  "combinator_lookup_v<.*Halt>")
# The rule of a payload stands in the header that defines the payload, so
# a payload class that is only declared has no rule that the unit can read.
fixy_neg_compile_test(neg_sess_payload_without_definition
  "a_payload_class_has_no_definition_here"
  "Declared")
# A pointer to void reaches something that the payload walk cannot read, so
# the walk fails closed in every session, unless the class that holds it
# states that it is data with a payload rule of its header.
fixy_neg_compile_test(neg_sess_payload_opaque_pointer
  "fixy::session::diagnostic \\[Payload_Refused\\]: the payload cannot travel on a session channel, because it holds a pointer to void"
  "The refused type: void.")

# No trait of fixy/session/Protocol.h, Delegate.h, Crash.h or
# Checkpoint.h is a template that a user can specialize.  A class
# spelling is an alias template, so each specialization below is a
# compile error, and the verdicts of the registry stand.  The protocol,
# crash and rollback tests check that each boolean spelling is a concept.
fixy_neg_compile_test(neg_sess_trait_spec_is_send
  "specialization of alias template .template<class P> using fixy::session::is_send = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Send\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_recv
  "specialization of alias template .template<class P> using fixy::session::is_recv = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Recv\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_select
  "specialization of alias template .template<class P> using fixy::session::is_select = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Select\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_offer
  "specialization of alias template .template<class P> using fixy::session::is_offer = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Offer\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_loop
  "specialization of alias template .template<class P> using fixy::session::is_loop = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Loop\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_end
  "specialization of alias template .template<class P> using fixy::session::is_end = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^fixy::session::End\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_continue
  "specialization of alias template .template<class P> using fixy::session::is_continue = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^fixy::session::Continue\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_vendor_pinned
  "specialization of alias template .template<class P> using fixy::session::is_vendor_pinned = "
  "= fixy::session::detail::vendor_view<P>.")
fixy_neg_compile_test(neg_sess_trait_spec_is_terminal_state
  "specialization of alias template .template<class P> using fixy::session::is_terminal_state = "
  "= std::bool_constant<fixy::session::detail::terminal_state_of\\(\\^\\^P\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_empty_choice
  "specialization of alias template .template<class P> using fixy::session::is_empty_choice = "
  "= std::bool_constant<fixy::session::detail::empty_choice_of\\(\\^\\^P\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_dual_of
  "specialization of alias template .template<class P> using fixy::session::dual_of = "
  "= fixy::session::detail::dual_view<P>.")
fixy_neg_compile_test(neg_sess_trait_spec_compose
  "specialization of alias template .template<class P, class Q> using fixy::session::compose = "
  "= fixy::session::detail::compose_view<P, Q>.")
fixy_neg_compile_test(neg_sess_trait_spec_compose_at_branch
  "specialization of alias template .template<class P, long unsigned int I, class Q> using fixy::session::compose_at_branch = "
  "= fixy::session::detail::compose_at_branch_view<P, I, Q>.")
fixy_neg_compile_test(neg_sess_trait_spec_is_well_formed
  "specialization of alias template .template<class P, class LoopCtx> using fixy::session::is_well_formed = "
  "= std::bool_constant<fixy::session::detail::well_formed_of\\(\\^\\^P, \\^\\^LoopCtx\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_offer_sender
  "specialization of alias template .template<class OfferType> using fixy::session::offer_sender = "
  "= std::type_identity<typename OfferType::sender>.")
fixy_neg_compile_test(neg_sess_trait_spec_is_delegate
  "specialization of alias template .template<class P> using fixy::session::is_delegate = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Delegate\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_accept
  "specialization of alias template .template<class P> using fixy::session::is_accept = "
  "= std::bool_constant<fixy::session::detail::head_is\\(\\^\\^P, \\^\\^struct fixy::session::Accept\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_reliable_set
  "specialization of alias template .template<class T> using fixy::session::is_reliable_set = "
  "= std::bool_constant<fixy::session::detail::crash::is_reliable_set_type\\(\\^\\^T\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_crash_well_formed
  "specialization of alias template .template<class P> using fixy::session::is_crash_well_formed = "
  "= std::bool_constant<is_crash_well_formed_v<P> >")
fixy_neg_compile_test(neg_sess_trait_spec_is_checkpoint_compliant
  "specialization of alias template .template<class Q> using fixy::session::is_checkpoint_compliant = "
  "= std::bool_constant<fixy::session::detail::checkpoint::pair_is_compliant\\(\\^\\^Q\\)>")
fixy_neg_compile_test(neg_sess_trait_spec_is_crash_session_admissible
  "specialization of alias template .template<class Q> using fixy::session::is_crash_session_admissible = "
  "= std::bool_constant<fixy::session::detail::crash_transport::crash_session_admitted\\(\\^\\^Q\\)>")
# The projection gate reads the concept is_global_well_formed_v, and the
# class spelling is an alias over it.
fixy_neg_compile_test(neg_sess_trait_spec_is_global_well_formed
  "specialization of alias template .template<class G> using fixy::session::global::is_global_well_formed = "
  "= std::bool_constant<is_global_well_formed_v<G> >")
# The inner loop context is an alias over a function that knows each form
# of a loop context, so no specialization sends a Continue elsewhere.
fixy_neg_compile_test(neg_sess_loop_ctx_inner_specialized
  "invalid class name in declaration of .using fixy::session::session_loop_ctx_inner_t = "
  "struct fixy::session::Loop<fixy::session::Recv<int, fixy::session::Continue> >.")
# Each answer of this layer that a gate reads is a function at namespace
# scope that is not a template, so no specialization matches it.
fixy_neg_compile_test(neg_sess_well_formed_of_specialized
  "template-id .well_formed_of<>. for .consteval bool fixy::session::detail::well_formed_of\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_well_formed_of_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_empty_choice_of_specialized
  "template-id .empty_choice_of<>. for .consteval bool fixy::session::detail::empty_choice_of\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_empty_choice_of_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_agreeing_members_specialized
  "template-id .require_agreeing_members<>. for .consteval bool fixy::session::detail::require_agreeing_members\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_agreeing_members_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_resource_is_copyable_specialized
  "template-id .resource_is_copyable<>. for .consteval bool fixy::session::resource_is_copyable\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_resource_is_copyable_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_session_priority_specialized
  "template-id .session_priority<>. for .consteval fixy::session::watch::priority fixy::session::session_priority\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_session_priority_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_has_session_network_specialized
  "template-id .has_session_network<>. for .consteval bool fixy::session::has_session_network\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_has_session_network_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_perm_set_is_empty_specialized
  "template-id .perm_set_is_empty<>. for .consteval bool fixy::session::detail::perm_set_is_empty\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_perm_set_is_empty_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_sync_verdict_specialized
  "template-id .sync_verdict<>. for .consteval fixy::session::transition::verdict fixy::session::detail::subtype::sync_verdict\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_sync_verdict_specialized\\.cpp:12:[0-9]+: error:")

# Each relation of the payload order is a function at namespace scope that
# is not a template, so an explicit specialization that forges an answer
# matches no template.
fixy_neg_compile_test(neg_sess_delegation_weakens_specialized
  "template-id .delegation_weakens<>. for .consteval bool fixy::session::detail::delegation::delegation_weakens\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_delegation_weakens_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_refinement_drops_specialized
  "template-id .refinement_drops<>. for .consteval bool fixy::session::detail::payload_order::refinement_drops\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_refinement_drops_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_refinement_value_specialized
  "template-id .refinement_value<>. for .consteval std::meta::info fixy::session::detail::payload_order::refinement_value\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_refinement_value_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_refinement_weakens_specialized
  "template-id .refinement_weakens<>. for .consteval bool fixy::session::detail::payload_order::refinement_weakens\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_refinement_weakens_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_tagged_drops_specialized
  "template-id .tagged_drops<>. for .consteval bool fixy::session::detail::payload_order::tagged_drops\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_tagged_drops_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_tagged_value_specialized
  "template-id .tagged_value<>. for .consteval std::meta::info fixy::session::detail::payload_order::tagged_value\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_tagged_value_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_tier_weakens_specialized
  "template-id .tier_weakens<>. for .consteval bool fixy::session::detail::payload_order::tier_weakens\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_tier_weakens_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_content_addressed_equivalent_specialized
  "template-id .is_content_addressed_equivalent<>. for .consteval bool fixy::session::is_content_addressed_equivalent\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_content_addressed_equivalent_specialized\\.cpp:12:[0-9]+: error:")

# The strip of the content-addressed marker is a function, so a class
# specialization of its name that strips an unmarked payload does not
# compile, and the forged pair stays outside the order.
fixy_neg_compile_test(neg_sess_unwrap_content_addressed_class_specialized
  ".unwrap_content_addressed. is not a class template"
  "neg_sess_unwrap_content_addressed_class_specialized\\.cpp:13:[0-9]+: error:")

# The marker holds no value, so its axiom relates only a plain payload
# with the layout of the marker.  The marker of a token payload and a
# payload with a value stay outside the order.
fixy_neg_compile_test(neg_sess_content_addressed_token_subsort
  "no matching function for call to .accept_subsort<fixy::session::ContentAddressed<fixy::session::Transferable<int, .anonymous.::Region, .anonymous.::RegionBrand> >, .anonymous.::TokenPayload>\\(\\)."
  "the expression .is_payload_subsort_v<Sub, Super> \\[with Sub = fixy::session::ContentAddressed<fixy::session::Transferable<int, <unnamed>::Region, <unnamed>::RegionBrand> >; Super = fixy::session::Transferable<int, <unnamed>::Region, <unnamed>::RegionBrand>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_content_addressed_value_subsort
  "no matching function for call to .accept_subsort<.anonymous.::Sized, fixy::session::ContentAddressed<.anonymous.::Sized> >\\(\\)."
  "the expression .is_payload_subsort_v<Sub, Super> \\[with Sub = <unnamed>::Sized; Super = fixy::session::ContentAddressed<<unnamed>::Sized>\\]. evaluated to .false.")

# The order gives the answer of a pair through a function that is not a
# template, so an explicit specialization of it matches no template.  The
# function keeps the answer in a cell that only its walk builds, and
# test_transition checks that no code outside the walk builds or copies a
# cell.
fixy_neg_compile_test(neg_sess_subsorts_specialized
  "template-id .subsorts<>. for .consteval bool fixy::session::transition::subsorts\\(std::meta::info, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_subsorts_specialized\\.cpp:12:[0-9]+: error:")
# The old variable spelling of the answer compiles on the tree before the
# cell, in a PROBE region, and it names nothing on this tree.
fixy_neg_compile_test(neg_sess_subsorts_v_specialized
  "expected initializer before .<. token"
  "neg_sess_subsorts_v_specialized\\.cpp:15:[0-9]+: error:")

# A specialization of subsort_cell_at can hold only a cell that the walk
# builds, and that cell holds the pair that it answers.  The read compares
# that pair with the pair that it asks for, and it refuses the cell of
# another pair.
fixy_neg_compile_test(neg_sess_subsort_cell_of_another_pair
  "call to non-.constexpr. function .void fixy::session::transition::detail::a_subsort_cell_stands_for_another_pair\\(\\)."
  "neg_sess_subsort_cell_of_another_pair\\.cpp:23:[0-9]+: error: non-constant condition for static assertion")

# An axiom that names a variable template would read a specialization of
# it, so the first query of the order refuses the axiom.
fixy_neg_compile_test(neg_sess_axiom_names_a_variable_template
  "a subsort axiom names a template that a translation unit can specialize"
  "neg_sess_axiom_names_a_variable_template\\.cpp:18:[0-9]+: error: non-constant condition for static assertion"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_bounded_specialized
  "template-id .bounded<>. for .consteval bool fixy::session::detail::async::bounded\\(std::meta::info, std::meta::info, std::size_t, bool\\). does not match any template declaration"
  "neg_sess_bounded_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_recover_admits_specialized
  "template-id .recover_admits<>. for .consteval bool fixy::session::detail::recover_admits\\(std::meta::info, std::meta::info, std::size_t, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_recover_admits_specialized\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_delegatable_handle_specialized
  "template-id .is_delegatable_handle<>. for .consteval bool fixy::session::detail::is_delegatable_handle\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_delegatable_handle_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_permission_flow_closes_specialized
  "template-id .permission_flow_closes<>. for .consteval bool fixy::session::detail::permission_flow_closes\\(std::meta::info, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_permission_flow_closes_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_permission_rows_of_set_specialized
  "template-id .permission_rows_of_set<>. for .consteval std::meta::info fixy::session::detail::permission_rows_of_set\\(std::meta::info\\). does not match any template declaration"
  "neg_sess_permission_rows_of_set_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_spawn_fits_specialized
  "template-id .spawn_fits<>. for .consteval bool fixy::spawn::detail::spawn_fits\\(std::meta::info, std::meta::info, std::meta::info, std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_spawn_fits_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_checkpoint_verdict_of_specialized
  "template-id .checkpoint_verdict_of<>. for .consteval fixy::session::CheckpointVerdict fixy::session::checkpoint_verdict_of\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_sess_checkpoint_verdict_of_specialized\\.cpp:12:[0-9]+: error:")

# Commit is a marker that the registry marks as not plain.  The
# well-formedness algebra refuses it at every depth, so a plain mint
# refuses a protocol that commits below a step.
fixy_neg_compile_test(neg_sess_marker_not_plain
  "no matching function for call to .mint_session<Commits>"
  "required for the satisfaction of .is_well_formed_v<Proto>. \\[with Proto = fixy::session::Send<int, fixy::session::Commit<fixy::session::Recv<int, fixy::session::End> > >\\]")

# Well-formedness now asks for a guard between a Continue and its Loop,
# and refuses VendorBackend::None.  Before, the mint gate admitted all
# three and the build failed later inside the handle.
fixy_neg_compile_test(neg_sess_mint_unguarded_loop
  "no matching function for call to .mint_session<Spin>"
  "well_formed_of\\(.*\\(\\^\\^ P, \\^\\^ void\\) \\[with P = fixy::session::Loop<fixy::session::Continue>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_mint_unguarded_pinned_loop
  "no matching function for call to .mint_session<Spin>"
  "Loop<fixy::session::VendorPinned<foundation::algebra::lattices::VendorBackend::NV, fixy::session::Continue> >\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_mint_unguarded_loop_under_pin
  "no matching function for call to .mint_session<Spin>"
  "with P = fixy::session::VendorPinned<foundation::algebra::lattices::VendorBackend::NV, fixy::session::Loop<fixy::session::Continue> >\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_mint_vendor_none
  "no matching function for call to .mint_session<Nowhere>"
  "VendorPinned<foundation::algebra::lattices::VendorBackend::None, fixy::session::Send<.*Ping, fixy::session::End> >\\]. evaluated to .false.")

# Subtyping: one walk gives the verdict and its reason, and each refusal
# names the class of the failure and the failed pair.  The checks are in
# several source files, by group, so that no translation unit compiles
# all of them.
fixy_test(test_session_subtype test_session_subtype.cpp test_session_subtype_closure_0.cpp
  test_session_subtype_closure_1.cpp test_session_subtype_closure_2.cpp test_session_subtype_relation.cpp
  test_session_subtype_reason.cpp test_session_subtype_payload.cpp test_session_subtype_async.cpp)

# The content-addressed marker and its payload are subsorts of each
# other, at any depth.
fixy_test(test_session_content_addressed)
fixy_neg_compile_test(neg_sess_subtype_branch_count
  "\\[Subtype_BranchCount\\]: assert_subtype_sync"
  "because the branch counts are in the wrong direction")
fixy_neg_compile_test(neg_sess_subtype_payload
  "\\[Subtype_Payload\\]: assert_subtype_sync"
  "The failed pair is int against fixy::Refinement<")
fixy_neg_compile_test(neg_sess_subtype_vendor
  "\\[Subtype_Vendor\\]: assert_subtype_sync"
  "VendorBackend::Portable, fixy::session::Send<int, fixy::session::End> > against")
fixy_neg_compile_test(neg_sess_subtype_annotation
  "\\[Subtype_Annotation\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Offer<fixy::session::Sender<.*Alice>")
fixy_neg_compile_test(neg_sess_subtype_evolution_adds_select_branch
  "\\[Subtype_BranchCount\\]: check_protocol_evolution"
  "the new protocol must refine the old one")
fixy_neg_compile_test(neg_sess_subtype_client_not_dual
  "\\[Subtype_Shape\\]: assert_compatible_client"
  "the client must refine the dual of the server")
fixy_neg_compile_test(neg_sess_subtype_external_tag_drop
  "\\[Subtype_Payload\\]: assert_subtype_sync"
  "The failed pair is fixy::Tagged<int, fixy::tags::source::External> against int")
# The two class traits that the armed cells of the subtype relations read.
# No gate reads them, and the language has no fence for them, so the rule
# specialization-home is the one fence, and each fixture reads its text.
fixy_neg_compile_test(neg_sess_subtype_forged_sync_trait
  "neg_sess_subtype_forged_sync_trait\\.cpp:[0-9]+:[0-9]+: error: this file specializes the template .fixy::session::is_sync_subtype. outside its home .include/fixy/session/Subtype\\.h."
  "the template .fixy::session::is_sync_subtype. outside its home")
fixy_neg_compile_test(neg_sess_subtype_forged_async_trait
  "neg_sess_subtype_forged_async_trait\\.cpp:[0-9]+:[0-9]+: error: this file specializes the template .fixy::session::is_async_subtype. outside its home .include/fixy/session/Subtype\\.h."
  "the template .fixy::session::is_async_subtype. outside its home")
fixy_neg_compile_test(neg_sess_subtype_sealed_refined_drop
  "\\[Subtype_Payload\\]: assert_subtype_sync"
  "fixy::Refinement<.*, int, true> against int")
fixy_neg_compile_test(neg_sess_subtype_ill_formed_operand
  "\\[Subtype_IllFormed\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Loop<fixy::session::Continue> against \\(none\\)")
fixy_neg_compile_test(neg_sess_subtype_unregistered_node
  "fixy::session::diagnostic \\[Subtype_Unregistered_Combinator\\]"
  "the combinator .*Teleport<int, fixy::session::End> has no registration"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_subtype_unregistered_in_async
  "fixy::session::diagnostic \\[Subtype_Unregistered_Combinator\\]"
  "the combinator .*Detour<fixy::session::End> has no registration"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# The bounded asynchronous check refuses what it cannot prove: two
# messages ahead on a channel of capacity one, and an input ahead of an
# output at any capacity.
fixy_neg_compile_test(neg_sess_subtype_async_capacity_one
  "fixy::session::diagnostic \\[Subtype_Async_Not_Proven\\]"
  "Channel = .*OneSlot\\]")
fixy_neg_compile_test(neg_sess_subtype_async_input_ahead
  "fixy::session::diagnostic \\[Subtype_Async_Not_Proven\\]"
  "Channel = .*EightSlots\\]")

# The capacity of the check is a property of the channel type.  A number
# in its place does not compile, and a channel type that states no
# capacity is refused before the check runs.
fixy_neg_compile_test(neg_sess_subtype_async_number_capacity
  "type/value mismatch at argument 3"
  "is_subtype_async_v")
fixy_neg_compile_test(neg_sess_subtype_async_silent_channel
  "constraints not satisfied"
  "satisfaction of .StatesChannelCapacity<Channel>. .with Channel = .*SilentEnd")

# A capacity alone does not tell how many places a peer holds back while it waits.
fixy_neg_compile_test(neg_sess_subtype_async_states_no_room
  "static assertion failed: .Channel_States_No_Sure_Room. this channel type states a capacity and no sure room"
  "with Channel = .*UnsureSlot")

# Fair termination.  Composition refuses to let a Loop of the prefix
# capture an open Continue of the suffix, refinement keeps each exit of
# the supertype, and compatibility asks for refinement both ways.
fixy_neg_compile_test(neg_sess_compose_captures_continue
  "fixy::session::diagnostic \\[Compose_Captures_Continue\\]: compose_t<P, Q>"
  "with P = fixy::session::Loop<fixy::session::Select<fixy::session::Send<.*Job, fixy::session::Continue>, fixy::session::End> >. Q = fixy::session::Continue")
fixy_neg_compile_test(neg_sess_compose_captures_under_nested_loop
  "fixy::session::diagnostic \\[Compose_Captures_Continue\\]: compose_t<P, Q>"
  "with P = fixy::session::Send<.*Hello, fixy::session::Loop<")
fixy_neg_compile_test(neg_sess_compose_at_branch_captures_continue
  "fixy::session::diagnostic \\[Compose_Captures_Continue\\]: compose_at_branch_t<P, I, Q>"
  "long unsigned int I = 1. Q = fixy::session::Send<.*Retry, fixy::session::Continue>")
fixy_neg_compile_test(neg_sess_subtype_loses_exit
  "fixy::session::diagnostic \\[Subtype_LosesTermination\\]: assert_subtype_sync"
  "the supertype can end from this pair and the subtype cannot")
fixy_neg_compile_test(neg_sess_compatible_client_never_stopped
  "fixy::session::diagnostic \\[Subtype_LosesTermination\\]: assert_compatible_client: the server must refine the dual of the client"
  "the supertype can end from this pair and the subtype cannot")
fixy_neg_compile_test(neg_sess_subtype_async_loses_exit
  "fixy::session::diagnostic \\[Subtype_Async_Not_Proven\\]: assert_subtype_async"
  "with Sub = .*Loop<.*Select<.*Send<.*Job, .*Recv<.*Tick, .*Continue> > > >. Super = .*Loop<.*Recv<.*Tick")
fixy_neg_compile_test(neg_sess_subtype_async_endless_loop
  "fixy::session::diagnostic \\[Subtype_Async_Not_Proven\\]: assert_subtype_async"
  "with Sub = .*Loop<.*Select<.*Send<.*Job, .*Continue> > >. Super = .*Loop<.*Select<.*Send<.*Job, .*Continue>, .*Send<.*StopCmd, .*End> > >")

# An empty choice is not well-formed: under the branch rule it refines
# each larger Select, and a substitute of that type never sends.  Each
# relation refuses it as an operand, the note of an Offer included.
fixy_neg_compile_test(neg_sess_subtype_empty_select
  "\\[Subtype_IllFormed\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Select<> against \\(none\\)")
fixy_neg_compile_test(neg_sess_subtype_empty_offer_note
  "\\[Subtype_IllFormed\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Offer<fixy::session::Sender<.*Alice> > against \\(none\\)")
fixy_neg_compile_test(neg_sess_subtype_async_empty_select
  "fixy::session::diagnostic \\[Subtype_Async_Not_Proven\\]"
  "with Sub = Select<>. Super = Select<Send<")

# The branches of a choice.  A positional choice sends the position of a
# branch as its wire label, so its branches pair by position and a
# permutation of them is refused.  A crash branch pairs by the payload it
# receives, and a subtype that loses one is refused.
fixy_neg_compile_test(neg_sess_subtype_permuted_labels
  "\\[Subtype_Payload\\]: assert_subtype_sync"
  "The failed pair is .*Bye against .*Hello\\.")
fixy_neg_compile_test(neg_sess_subtype_missing_crash_branch
  "\\[Subtype_MissingNonLabelBranch\\]: assert_subtype_sync"
  "because a branch of the supertype that is no label has no branch in the subtype")

# A keyed choice sends a label word, so its branches pair by label in any
# order.  The relation refuses a label that the peer does not accept, and
# a keyed choice against a positional one.  A closure label is the one
# route to one label word with two keys.  It has no stable identity, so
# the well-formedness of its choice refuses it before the relation runs.
fixy_neg_compile_test(neg_sess_subtype_label_set_output
  "fixy::session::diagnostic \\[Subtype_LabelSet\\]: assert_subtype_sync"
  "The failed pair is .*Select<.*Retry, int>.* against .*Select<.*Bye, int>")
fixy_neg_compile_test(neg_sess_subtype_label_set_input
  "fixy::session::diagnostic \\[Subtype_LabelSet\\]: assert_subtype_sync"
  "The failed pair is .*Offer<.*Sender<.*Bob>, .*Recv<.*Hello, int>, .*End> > against .*Offer<.*Bye, int>")
fixy_neg_compile_test(neg_sess_subtype_label_discipline_keyed
  "fixy::session::diagnostic \\[Subtype_LabelDiscipline\\]: assert_subtype_sync"
  "The failed pair is .*Select<.*PeerMsg<.*Hello, int>, .*End> > against fixy::session::Select<fixy::session::Send<int, fixy::session::End> >")
fixy_neg_compile_test(neg_sess_subtype_label_discipline_positional
  "fixy::session::diagnostic \\[Subtype_LabelDiscipline\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Offer<fixy::session::Recv<int, fixy::session::End> > against .*Offer<.*PeerMsg<.*Hello, int>")
fixy_neg_compile_test(neg_sess_subtype_label_without_identity_output
  "fixy::session::diagnostic \\[Subtype_IllFormed\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Select<fixy::session::Send<fixy::session::PeerMsg<neg_sess_subtype_label_without_identity_output_types::Bob, neg_sess_subtype_label_without_identity_output_types::<lambda\\(\\)>, int>")
fixy_neg_compile_test(neg_sess_subtype_label_without_identity_input
  "fixy::session::diagnostic \\[Subtype_IllFormed\\]: assert_subtype_sync"
  "The failed pair is fixy::session::Offer<fixy::session::Recv<fixy::session::PeerMsg<neg_sess_subtype_label_without_identity_input_types::Bob, neg_sess_subtype_label_without_identity_input_types::<lambda\\(\\)>, int>")

# Well-formedness of a choice: no message branch after a crash branch,
# no two crash branches with one payload, and no two branches that name
# one label.  The mint gate refuses each through is_well_formed_v.
fixy_neg_compile_test(neg_sess_wf_label_after_crash_branch
  "no matching function for call to .mint_session<CrashFirst>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Offer<fixy::session::Recv<fixy::session::Crash<")
fixy_neg_compile_test(neg_sess_wf_repeated_crash_branch
  "no matching function for call to .mint_session<TwoRecoveries>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Offer<fixy::session::Recv<.*Ping, fixy::session::End>, fixy::session::Recv<fixy::session::Crash<")
fixy_neg_compile_test(neg_sess_wf_repeated_label
  "no matching function for call to .mint_session<SameLabel>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Select<fixy::session::Send<fixy::session::PeerMsg<.*Hello, int>")

# A keyed branch sends its label word and a positional branch sends its
# position, so a choice that mixes the two is refused.  Two closure types
# print one name, so a closure label key has no stable identity and no
# word, and the choice check refuses it before it reads a word.
fixy_neg_compile_test(neg_sess_wf_mixed_label_keys
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]"
  "some label branches name a label key and some do not")
fixy_neg_compile_test(neg_sess_wf_label_key_without_identity
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Select<fixy::session::Send<fixy::session::PeerMsg<neg_sess_wf_label_key_without_identity_types::Bob, neg_sess_wf_label_key_without_identity_types::<lambda\\(\\)>, int>"
  "a label key of the choice has no stable identity, so it has no label word")
# A keyed step outside a choice reads the label word of its key when it
# moves its message.  A key with no stable identity stops that read with a
# refusal that names rule 7 of the section on branches and labels.
fixy_neg_compile_test(neg_sess_keyed_send_label_without_identity
  "fixy::session::diagnostic \\[Label_Key_Without_Identity\\]: a label key of a keyed step has no stable identity, so it has no label word \\(rule 7 of the section on branches and labels, fixy/session/Fold.h\\)"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "\\[with T = fixy::session::PeerMsg<neg_sess_keyed_send_label_without_identity_types::Q, neg_sess_keyed_send_label_without_identity_types::.anonymous.::Hidden, void>")
fixy_neg_compile_test(neg_sess_keyed_recv_label_without_identity
  "fixy::session::diagnostic \\[Label_Key_Without_Identity\\]: a label key of a keyed step has no stable identity, so it has no label word \\(rule 7 of the section on branches and labels, fixy/session/Fold.h\\)"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}"
  "\\[with T = fixy::session::PeerMsg<neg_sess_keyed_recv_label_without_identity_types::Q, neg_sess_keyed_recv_label_without_identity_types::.anonymous.::Hidden, void>")
fixy_neg_compile_test(neg_sess_mint_mixed_label_keys
  "no matching function for call to .mint_session<Mixed>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Select<fixy::session::Send<fixy::session::PeerMsg<.*Hello, int>, fixy::session::End>, fixy::session::Send<int, fixy::session::End>")

# A label can declare its wire number, so a rename keeps its word (rule 8 of
# the section on branches and labels of fixy/session/Fold.h).  The labels of
# a keyed choice each declare a number or none does, no two declare one
# number, and a number is below 2^63.  A Retired above a keyed choice retires
# a number that no label of the choice declares (rule 9).
fixy_neg_compile_test(neg_sess_label_number_repeated
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Select<fixy::session::Send<fixy::session::Labelled<neg_sess_label_number_repeated_types::Grow, void>"
  "two labels of the choice declare one wire number, so the peer cannot tell the two labels apart")
fixy_neg_compile_test(neg_sess_persisted_recorder_of_an_unnumbered_payload
  "the type neg_sess_persisted_recorder_of_an_unnumbered_payload_types::Unnumbered of the family a persisted session protocol declares no number"
  "no matching function for call to .mint_recorded_session"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_otherwise_not_last
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Offer<fixy::session::Recv<fixy::session::Labelled<neg_sess_otherwise_not_last_types::Grow, void>"
  "a label branch follows a branch that is no label, so its wire label is not its position")
fixy_neg_compile_test(neg_sess_otherwise_twice
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Offer<fixy::session::Recv<fixy::session::Labelled<neg_sess_otherwise_twice_types::Grow, void>"
  "two branches that are no label receive the same payload, so the event that enters one is ambiguous")
fixy_neg_compile_test(neg_sess_otherwise_in_a_select
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Select<fixy::session::Send<fixy::session::Labelled<neg_sess_otherwise_in_a_select_types::Grow, void>"
  "an internal choice holds a branch that is no label, which no endpoint can pick")
fixy_neg_compile_test(neg_sess_branch_result_dropped_on_a_wire
  "ignoring returned value of type .foundation::core::Result<foundation::core::Unit, fixy::session::UnknownLabel<neg_sess_branch_result_dropped_on_a_wire_types::Socket> >., declared with attribute .nodiscard."
  "unused-result"
  "the code discards a temporary linear sum, so its payload can drop: main: temporary")
fixy_neg_compile_test(neg_sess_label_numbers_mixed
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]"
  "some labels of the choice declare a wire number and some do not")
fixy_neg_compile_test(neg_sess_label_number_not_valid
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]"
  "a label of the choice declares a number that is 2\\^63 or more, or declares two numbers")
fixy_neg_compile_test(neg_sess_keyed_step_label_number_not_valid
  "fixy::session::diagnostic \\[Label_Number_Not_Valid\\]: the label of a keyed step declares a number that is 2\\^63 or more, or declares two numbers"
  "step_wire_word_v<fixy::session::Send<fixy::session::Labelled<neg_sess_keyed_step_label_number_not_valid_types::Twice, int>"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_retired_number_in_use
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Retired<7, "
  "a label of the choice declares a number that a Retired above the choice retires")
fixy_neg_compile_test(neg_sess_retired_over_unnumbered_labels
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]: the choice fixy::session::Retired<4, "
  "a Retired stands above a node that is no keyed choice or keyed step whose labels each declare a wire number")
fixy_neg_compile_test(neg_sess_mint_retired_number_in_use
  "no matching function for call to .mint_session<Menu>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Retired<9, fixy::session::Select<")

# A Versioned at the root declares the versions of its protocol, and each
# label declares its wire number and the versions that have it (the section
# on versions of fixy/session/Fold.h).  The protocol of a version keeps the
# labels of that version.
fixy_neg_compile_test(neg_sess_versioned_positional_choice
  "fixy::session::diagnostic \\[Versioned_Positional_Choice\\]: the node fixy::session::Select<fixy::session::Send<int, fixy::session::End>"
  "a choice of a versioned protocol sends the position of a branch")
fixy_neg_compile_test(neg_sess_versioned_label_without_number
  "fixy::session::diagnostic \\[Versioned_Label_Without_Number\\]"
  "a label of a versioned protocol declares no stable_number")
fixy_neg_compile_test(neg_sess_versioned_since_after_current
  "fixy::session::diagnostic \\[Label_Since_After_Current\\]"
  "a label declares a label_since after the current version of the protocol")
fixy_neg_compile_test(neg_sess_versioned_until_not_after_since
  "fixy::session::diagnostic \\[Label_Span_Not_Valid\\]"
  "or its label_until is not after its label_since")
fixy_neg_compile_test(neg_sess_versioned_not_at_root
  "fixy::session::diagnostic \\[Versioned_Not_At_Root\\]: the node fixy::session::Versioned<fixy::session::Versions\\{1, 1\\}"
  "a Versioned stands below the root of the protocol")
fixy_neg_compile_test(neg_sess_versions_out_of_order
  "fixy::session::diagnostic \\[Versions_Out_Of_Order\\]: the node fixy::session::Versioned<fixy::session::Versions\\{3, 1\\}"
  "the oldest version is after the current version")
fixy_neg_compile_test(neg_sess_versioned_choice_empty_in_a_version
  "fixy::session::diagnostic \\[Choice_Empty_In_A_Version\\]"
  "a choice keeps no label branch in a version that the protocol speaks")
fixy_neg_compile_test(neg_sess_versioned_keyed_step_dropped
  "fixy::session::diagnostic \\[Keyed_Step_Not_In_Every_Version\\]: the node fixy::session::Send<fixy::session::Labelled<neg_sess_versioned_keyed_step_dropped_types::Pause, int>"
  "a version cannot drop a step from a sequence")
fixy_neg_compile_test(neg_sess_at_version_outside_versions
  "template constraint failure for .template<class P, unsigned int V>  requires  speaks_version_v<P, V> struct fixy::session::detail::protocol_at_version."
  "required for the satisfaction of .speaks_version_v<P, V>. \\[with P = fixy::session::Versioned<fixy::session::Versions\\{2, 3\\}, .*; V = 1\\]")
fixy_neg_compile_test(neg_sess_select_dropped_in_a_version
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches ...>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) && .with long unsigned int I = 2."
  "\\[Branch_Index_Out_Of_Range\\] select<I> names a branch past the last branch of this Select")
# The carrier of a session states its reach, and a carrier that leaves its
# process carries only a Versioned protocol (CarrierFitsReach of
# fixy/session/Admission.h).
fixy_neg_compile_test(neg_sess_carrier_states_no_reach
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  "\\[Carrier_States_No_Reach\\] the carrier of a session states how far it moves a message")
fixy_neg_compile_test(neg_sess_unversioned_protocol_on_a_wire
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  "\\[Unversioned_Protocol_On_A_Wire\\] the carrier leaves its process")
fixy_neg_compile_test(neg_sess_wire_label_without_number
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  "\\[Wire_Label_Without_Number\\] the carrier leaves its process, and a label of the protocol declares no stable_number")
fixy_neg_compile_test(neg_sess_versioned_digest_of_an_unnumbered_payload
  "Identity_Not_Numbered"
  "the type neg_sess_versioned_digest_of_an_unnumbered_payload_types::Reading of the family a versioned session protocol declares no number"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_versioned_open_of_an_unversioned_protocol
  "no matching function for call to .mint_versioned_session<fixy::session::Send<int, fixy::session::End> >"
  "required for the satisfaction of .is_versioned_v<P>. \\[with P = fixy::session::Send<int, fixy::session::End>\\]")
fixy_neg_compile_test(neg_sess_versioned_open_of_a_local_type_with_peers
  "no matching function for call to .mint_versioned_session<neg_sess_versioned_open_of_a_local_type_with_peers_types::SenderLocal>"
  "required for the satisfaction of .is_binary_protocol_v<P>.")
fixy_neg_compile_test(neg_sess_pair_view_of_a_choice_with_two_views
  "invalid use of incomplete type .struct fixy::session::detail::proj::one_view<"
  "PeerMsg<neg_sess_pair_view_of_a_choice_with_two_views_types::Store, neg_sess_pair_view_of_a_choice_with_two_views_types::Load, int>")
fixy_neg_compile_test(neg_sess_versioned_open_ill_formed_protocol
  "no matching function for call to .mint_versioned_session<Proto>"
  "required for the satisfaction of .CtxFitsSession<Ctx, P, Resource>.")
fixy_neg_compile_test(neg_sess_mint_versioned_positional_choice
  "no matching function for call to .mint_session<Proto>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Versioned<fixy::session::Versions\\{1, 2\\}, fixy::session::Select<fixy::session::Send<int, fixy::session::End>")

# A keyed step is a choice of one branch.  A keyed label branch is its
# label step, and the label step of a keyed Send takes no value: the value
# step after it sends the value.  A keyed step refines a choice by label.
# The rule that a keyed step needs a keyed choice in its registration has
# its witness in test/layer/checks/fixy/session/Refinement.cpp.
fixy_neg_compile_test(neg_sess_wf_keyed_label_under_loop
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]"
  "a label branch of a keyed choice starts with a wrapper or a binder")
fixy_neg_compile_test(neg_sess_wf_keyed_label_under_vendor_pin
  "fixy::session::diagnostic \\[Protocol_Choice_Ill_Formed\\]"
  "a label branch of a keyed choice starts with a wrapper or a binder")
fixy_neg_compile_test(neg_sess_keyed_send_with_value
  "use of deleted function"
  "Keyed_Label_Takes_No_Value\\] a Send of a PeerMsg or a Labelled is keyed")
fixy_neg_compile_test(neg_sess_keyed_send_with_value_peer_msg
  "use of deleted function"
  "Keyed_Label_Takes_No_Value\\] a Send of a PeerMsg or a Labelled is keyed")
fixy_neg_compile_test(neg_sess_subtype_keyed_step_label_set_input
  "fixy::session::diagnostic \\[Subtype_LabelSet\\]: assert_subtype_sync"
  "The failed pair is .*Offer<.*L1, int>.* against .*Recv<.*L2, int>")
fixy_neg_compile_test(neg_sess_subtype_keyed_step_label_set_output
  "fixy::session::diagnostic \\[Subtype_LabelSet\\]: assert_subtype_sync"
  "The failed pair is .*Send<.*L2, int>.* against .*Select<.*L0, int>")

# The adversarial campaign against the algebra and the relations.  The
# runtime half runs two threads over bounded queues with a watchdog, so
# a deadlock ends the run with a verdict and never hangs.  The attacks
# that succeed are pinned on a ledger that can only shrink.  The attacks
# are in several source files, by group, so that no translation unit
# compiles all of them.
fixy_test(test_session_subtype_attack test_session_subtype_attack.cpp test_session_subtype_attack_recursion.cpp
  test_session_subtype_attack_generated.cpp test_session_subtype_attack_choices.cpp
  test_session_subtype_attack_keyed.cpp test_session_subtype_attack_fuel.cpp
  test_session_subtype_attack_ledger.cpp)

# HS14 for mint_session.  Its requires-clause is the whole
# admission gate, so each clause gets a fixture that fails through it
# and through no other: an ill-formed protocol, a protocol with an empty
# choice, and a resource whose address is not stable.
fixy_neg_compile_test(neg_sess_mint_ill_formed
  "no matching function for call to .mint_session<Orphan>"
  "constraints not satisfied"
  "is_well_formed_v<Proto>")

fixy_neg_compile_test(neg_sess_mint_empty_choice
  "no matching function for call to .mint_session<DeadEnd>"
  "constraints not satisfied"
  "is_empty_choice_v<Proto>")

fixy_neg_compile_test(neg_sess_mint_unpinned_reference
  "no matching function for call to .mint_session<Once"
  "constraints not satisfied"
  "satisfaction of .SessionResource<Resource>.")

# A copyable Resource that reaches a channel is a second channel to the
# peer, so SessionResource refuses it: once for a struct that holds a
# pointer, and once for a raw pointer.
fixy_neg_compile_test(neg_sess_resource_copy_reaches_channel
  "no matching function for call to .mint_session<Once>\\(const fixy::TestRunnerCtx&, resource_copy_fixture::SharedWire\\)"
  "satisfaction of .SessionResource<Resource>. \\[with Resource = resource_copy_fixture::SharedWire\\]"
  "no operand of the disjunction is satisfied")
fixy_neg_compile_test(neg_sess_resource_raw_pointer
  "no matching function for call to .mint_session<Once, fixy::session::DefaultAbandonmentPolicy, fixy::TestRunnerCtx, resource_pointer_fixture::Queue\\*>"
  "satisfaction of .SessionResource<Resource>. \\[with Resource = resource_pointer_fixture::Queue\\*\\]"
  "no operand of the disjunction is satisfied")

# A new-expression gives a handle storage that nothing has to free, so
# the protocol never ends.  The handle deletes its allocation functions,
# and a smart pointer that allocates reaches the same deleted function.
fixy_neg_compile_test(neg_sess_handle_heap_new
  "use of deleted function .static void\\* fixy::session::SessionHandleBase<"
  "\\[Session_Handle_On_Heap\\]")
fixy_neg_compile_test(neg_sess_handle_make_unique
  "use of deleted function .static void\\* fixy::session::SessionHandleBase<"
  "\\[Session_Handle_On_Heap\\]")

# A move assignment of a handle from itself keeps nothing that the handle
# owes.  The kind self-move of the rule must-consume refuses it in each mode.
fixy_neg_compile_test(neg_sess_self_move_assign
  "a move assignment moves an object into itself"
  "so the move keeps nothing that the target owes: main: handle")

# No public mint gives the two endpoints of one channel to one caller.
# The resource-only form is deleted, and the test hatch refuses the
# background and the foreground contexts, which hold no Test capability.
fixy_neg_compile_test(neg_sess_channel_resource_only_mint_is_deleted
  "use of deleted function .void fixy::session::mint_channel"
  "\\[Channel_Needs_A_Fork\\]")
fixy_neg_compile_test(neg_sess_test_channel_outside_a_test
  "no matching function for call to .mint_test_channel"
  "required for the satisfaction of .CtxFitsTestChannel<Ctx, Proto>."
  "CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>")
fixy_neg_compile_test(neg_sess_test_channel_from_the_foreground
  "no matching function for call to .mint_test_channel"
  "required for the satisfaction of .CtxFitsTestChannel<Ctx, Proto>."
  "ctx_cap::Fg")

# The fork-shaped mint starts two threads, so its context must hold Bg,
# and each body must return its endpoint at End.
fixy_neg_compile_test(neg_sess_forked_channel_without_bg
  "no matching function for call to .mint_forked_channel"
  "CtxFitsPermissionFork<Ctx, Parent, SelfTag, PeerTag>"
  "CtxOwnsCapability<Ctx, foundation::effects::Effect::Bg>")
fixy_neg_compile_test(neg_sess_forked_channel_body_stops_early
  "no matching function for call to .mint_forked_channel"
  "ForkedEndpointBody<PeerBody"
  "the required expression .std::move\\(handle\\).close\\(\\). is invalid")
# The channel that comes from its protocol.  The handle has no step out of turn: no second
# send, no second receive and no end with a message under way.  A protocol that moves a
# session gets no such channel.
fixy_neg_compile_test(neg_sess_protocol_channel_two_sends
  "fixy::session::SessionHandle<fixy::session::Recv<int, fixy::session::End>"
  "has no member named .send")
fixy_neg_compile_test(neg_sess_protocol_channel_two_receives
  "fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>"
  "has no member named .recv")
fixy_neg_compile_test(neg_sess_protocol_channel_end_with_a_message_under_way
  "no matching function for call to .mint_forked_channel"
  "ForkedEndpointBody<SelfBody"
  "the required expression .std::move\\(handle\\).close\\(\\). is invalid")
fixy_neg_compile_test(neg_sess_protocol_channel_of_a_delegation
  "no matching function for call to .mint_forked_channel"
  "ChannelCarriesProtocol<Proto>. .with Proto = fixy::session::Delegate"
  "is_plain")
# A body of a forked channel that holds a token by value, and one that
# captures a View by reference: the linear twin and the store twin of the
# mint refuse them at the call with their reasons, as the threads fork does.
fixy_neg_compile_test(neg_sess_forked_channel_body_holds_a_linear_value
  "use of deleted function .void fixy::session::mint_forked_channel\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_forked_channel_body_stores_a_borrow
  "use of deleted function .void fixy::session::mint_forked_channel\\("
  "a body of a frame door stores no borrow outside the frame")
# One context runs the two sides of a channel, so each channel mint reads
# the row gate of a session for each side (CtxAdmitsChannelRow).  A
# payload whose row the context does not hold is refused.
fixy_neg_compile_test(neg_sess_forked_channel_row_outside_ctx
  "no matching function for call to .mint_forked_channel<forked_row_fixture::Proto, forked_row_fixture::Left, forked_row_fixture::Right>"
  "satisfaction of .CtxAdmitsChannelRow<Ctx, SelfProto, PeerProto>."
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, SelfProto>. .with Ctx = .*SelfProto = fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")
fixy_neg_compile_test(neg_sess_test_channel_row_outside_ctx
  "no matching function for call to .mint_test_channel<test_row_fixture::Proto>"
  "satisfaction of .CtxAdmitsChannelRow<Ctx, Proto, typename fixy::session::detail::dual_view<[A-Za-z0-9]+>::type>."
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, SelfProto>. .with Ctx = .*SelfProto = fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int>, fixy::session::End>.")

# A forked channel whose sides are related by asynchronous subtyping runs
# the check at the capacity that its two ends state.  A pair that sends
# further ahead than that capacity is refused, and an end that states no
# capacity is refused.
fixy_test(test_session_async_channel)
fixy_neg_compile_test(neg_sess_async_channel_capacity_too_small
  "no matching function for call to .mint_forked_async_channel"
  "SubtypeAsync<SelfProto, typename fixy::session::detail::dual_view<[A-Za-z_][A-Za-z0-9_]*>::type, ResourceSelf>")
fixy_neg_compile_test(neg_sess_async_channel_without_capacity
  "no matching function for call to .mint_forked_async_channel"
  "StatesOneChannelCapacity<ResourceSelf, ResourcePeer>. \\[with ResourceSelf = .unnamed.::SilentEnd")
# Refinement keeps each exit, and duality does not keep that property, so
# the gate asks for refinement in each direction.  A pair in which one
# side never sends the stop that the other waits for is refused in each
# order.  GCC prints the parameter of dual_of under a name that can drift.
fixy_neg_compile_test(neg_sess_async_channel_peer_drops_the_exit
  "no matching function for call to .mint_forked_async_channel"
  "SubtypeAsync<PeerProto, typename fixy::session::detail::dual_view<[A-Za-z0-9]+>::type, ResourcePeer>. \\[with PeerProto = fixy::session::Loop<fixy::session::Select<fixy::session::Send<.unnamed.::Job, fixy::session::Continue> > >")
fixy_neg_compile_test(neg_sess_async_channel_self_drops_the_exit
  "no matching function for call to .mint_forked_async_channel"
  "SubtypeAsync<SelfProto, typename fixy::session::detail::dual_view<[A-Za-z_][A-Za-z0-9_]*>::type, ResourceSelf>. \\[with SelfProto = fixy::session::Loop<fixy::session::Select<fixy::session::Send<.unnamed.::Job, fixy::session::Continue> > >")
# A body of a forked async channel that holds a token by value, and one that
# captures a View by reference: the linear twin and the store twin of the
# mint refuse them at the call with their reasons.
fixy_neg_compile_test(neg_sess_async_channel_body_holds_a_linear_value
  "use of deleted function .void fixy::session::mint_forked_async_channel\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_async_channel_body_stores_a_borrow
  "use of deleted function .void fixy::session::mint_forked_async_channel\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_async_channel_row_outside_ctx
  "no matching function for call to .mint_forked_async_channel<async_row_fixture::LeftProto, async_row_fixture::RightProto, async_row_fixture::Left, async_row_fixture::Right>"
  "satisfaction of .CtxAdmitsChannelRow<Ctx, SelfProto, PeerProto>."
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, SelfProto>. .with Ctx = .*SelfProto = fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")

# The callback entry point closes the handle the body returns, so the
# body must return it at End.
fixy_neg_compile_test(neg_sess_with_session_body_stops_early
  "no matching function for call to .with_session"
  "SessionBody<Body, Proto, Resource, Policy, foundation::effects::brand_of_t<CtxT> >"
  "the required expression .std::move\\(handle\\).close\\(\\). is invalid")
fixy_neg_compile_test(neg_sess_with_session_forged_end_handle
  "no matching function for call to .with_session"
  "SessionBody<Body, Proto, Resource, Policy, foundation::effects::brand_of_t<CtxT> >"
  "satisfaction of .carries_brand<typename H::loop_ctx, Brand>.")

# check::Cancel needs a Resource that can send a cancellation.
fixy_neg_compile_test(neg_sess_cancel_policy_without_channel
  "static assertion failed: fixy::session::diagnostic \\[Cancel_Needs_A_Channel\\]"
  "CancellableResource<.anonymous.::SilentWire>")

# The permission set.  End refuses an open loan.  The mint walks every
# path of the protocol, so it refuses a send of a region the set does not
# hold, an iteration that changes the set, and an arm that leaves a loan
# open, also when no run selects that arm.
fixy_neg_compile_test(neg_sess_end_with_open_loan
  "static assertion failed: fixy::session::diagnostic \\[PermissionImbalance\\]: the protocol reaches End"
  "the expression .!.perm_set_has_open_loan_v<PS>. .with PS = foundation::permissions::PermSet<fixy::session::LentOut<.unnamed.::Region, .unnamed.::RegionBrand> >")
fixy_neg_compile_test(neg_sess_send_unheld_permission
  "no matching function for call to .mint_session<.anonymous.::Proto>"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens \\.\\.\\.> >. \\[with Proto = fixy::session::Send<foundation::permissions::Permission<.*. Tokens = \\{\\}\\]")
fixy_neg_compile_test(neg_sess_mint_unselected_arm_sends_unheld_permission
  "no matching function for call to .mint_session<.anonymous.::Proto>"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens \\.\\.\\.> >. \\[with Proto = fixy::session::Select<fixy::session::End, fixy::session::Send<.*. Tokens = \\{\\}\\]")
# HS14 for mint_permissioned_session.  Its gate is one concept, and each
# fixture fails one clause of it: the permission flow on three shapes of
# protocol, the row of a tag, and the empty set.  A token passed as an
# lvalue fails at its copy, before the gate.
fixy_neg_compile_test(neg_sess_loop_iteration_sends_permission
  "no matching function for call to .mint_permissioned_session<loop_iteration_fixture::Forever>"
  "satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >. .with Proto = fixy::session::Loop<fixy::session::Send<"
  "permission_flow_closes\\(.*\\)\\(\\^\\^ Proto, \\^\\^ PS, \\^\\^ void\\) .with Proto = fixy::session::Loop<.*evaluated to .false.")
fixy_neg_compile_test(neg_sess_unselected_arm_leaves_loan_open
  "no matching function for call to .mint_permissioned_session<unselected_arm_fixture::Proto>"
  "satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >. .with Proto = fixy::session::Select<fixy::session::End, fixy::session::Send<fixy::session::Borrowed<int, unselected_arm_fixture::Region, "
  "permission_flow_closes\\(.*\\)\\(\\^\\^ Proto, \\^\\^ PS, \\^\\^ void\\) .with Proto = fixy::session::Select<.*evaluated to .false.")
fixy_neg_compile_test(neg_sess_permissioned_session_flow_open
  "no matching function for call to .mint_permissioned_session<flow_open_fixture::SendsTwice>"
  "satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >. .with Proto = fixy::session::Send<foundation::permissions::Permission<flow_open_fixture::Region"
  "permission_flow_closes\\(.*\\)\\(\\^\\^ Proto, \\^\\^ PS, \\^\\^ void\\) .with Proto = fixy::session::Send<.*evaluated to .false.")
fixy_neg_compile_test(neg_sess_permissioned_session_row_refused
  "no matching function for call to .mint_permissioned_session<row_refused_fixture::SendsRegion>"
  "CtxAdmitsPermission<typename std::remove_cvref<Tokens>::remove_cvref_t<Tokens>::tag_type, Ctx> && \\.\\.\\.\\) .with Tokens = \\{foundation::permissions::Permission<row_refused_fixture::DiskRegion, "
  "evaluated to .false.")
fixy_neg_compile_test(neg_sess_permissioned_session_no_tokens
  "no matching function for call to .mint_permissioned_session<no_tokens_fixture::SendsPing>\\(const foundation::effects::detail::ctx_witnesses::BgWitness&, no_tokens_fixture::Wire, fixy::session::PermHold<foundation::permissions::PermSet<> >\\)"
  "sizeof \\.\\.\\. \\(Tokens \\.\\.\\.\\) != 0 .with Tokens = \\{\\}"
  "evaluated to .false.")
fixy_neg_compile_test(neg_sess_permissioned_session_token_kept
  "use of deleted function .foundation::permissions::Permission<Tag, Brand>::Permission\\(const foundation::permissions::Permission<Tag, Brand>&\\) .with Tag = token_kept_fixture::Region"
  "duplicating creates two simultaneous owners of the same region"
  "initializing argument 1 of .constexpr fixy::session::PermHold<foundation::permissions::PermSet<foundation::permissions::Permission<Tags, Brands>...> > fixy::session::mint_permission_hold")
# The mint spends a hold whose set holds only tokens, so a hold that lent
# its region and holds a loan state is refused.
fixy_neg_compile_test(neg_sess_permissioned_session_hold_with_open_loan
  "no matching function for call to .mint_permissioned_session<open_loan_fixture::SendsPing>"
  "the expression .\\(IsPermission<Tokens> && \\.\\.\\.\\) .with Tokens = \\{fixy::session::LentOut<open_loan_fixture::Region, "
  "evaluated to .false.")
# The handle keeps the tokens of its set in its slots, and each step that
# moves a token takes it out of the slots or puts it in.  A send takes no
# marker and no token from the caller, a receive gives no token to the
# caller, and a payload that holds a token outside a marker is refused at
# the mint.  Each fixture compiles on the tree before the slots.
fixy_neg_compile_test(neg_sess_send_token_from_outside_the_hold
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send"
  "\\[Marker_From_The_Slots\\]")
fixy_neg_compile_test(neg_sess_send_bare_token_from_outside_the_hold
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send"
  "\\[Token_From_The_Slots\\]")
fixy_neg_compile_test(neg_sess_recv_token_to_the_caller
  "cannot decompose"
  "fixy::session::SessionHandle<fixy::session::End, neg_sess_recv_token_to_the_caller_types::Wire")
fixy_neg_compile_test(neg_sess_token_in_a_member_of_a_payload
  "no matching function for call to .mint_permissioned_session<neg_sess_token_in_a_member_of_a_payload_types::SendsCarrier>"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >")
# HS14 for mint_session of Entry.h.  Its gate is CtxFitsSessionFrom with no
# tag, and each fixture fails one clause: the context, the permission flow
# from the empty set, and the Resource.
fixy_neg_compile_test(neg_sess_mint_session_not_a_context
  "no matching function for call to .mint_session<not_a_context_fixture::Proto>"
  "satisfaction of .IsCtx<Ctx>. .with Ctx = int."
  "satisfaction of .CtxFitsSession<Ctx, Proto, Resource>.")
fixy_neg_compile_test(neg_sess_mint_session_flow_open
  "no matching function for call to .mint_session<flow_open_fixture::SendsRegion>"
  "satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens ...> >. .with Proto = fixy::session::Send<fixy::session::Transferable<int, flow_open_fixture::Region, flow_open_fixture::RegionBrand>, fixy::session::End>. Tokens = \\{\\}"
  "permission_flow_closes\\(.*\\)\\(\\^\\^ Proto, \\^\\^ PS, \\^\\^ void\\) .with Proto = fixy::session::Send<.*PS = foundation::permissions::PermSet<>.*evaluated to .false.")
fixy_neg_compile_test(neg_sess_mint_session_pointer_resource
  "no matching function for call to .mint_session<pointer_resource_fixture::Proto>"
  "satisfaction of .SessionResource<Resource>. .with Resource = pointer_resource_fixture::Channel\\*."
  "satisfaction of .CtxFitsSession<Ctx, Proto, Resource>.")
# The context must hold each effect that a payload of the session carries:
# a sent payload, a received payload, and a payload of a protocol that
# the session delegates.  A payload that the walk cannot classify stops
# the build.
fixy_neg_compile_test(neg_sess_mint_session_send_row_outside_ctx
  "no matching function for call to .mint_session<send_row_fixture::Proto>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*. Proto = fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")
fixy_neg_compile_test(neg_sess_mint_session_recv_row_outside_ctx
  "no matching function for call to .mint_session<recv_row_fixture::Proto>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*. Proto = fixy::session::Recv<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")
fixy_neg_compile_test(neg_sess_mint_session_delegated_row_outside_ctx
  "no matching function for call to .mint_session<delegated_row_fixture::Proto>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*. Proto = fixy::session::Send<int, fixy::session::Send<fixy::session::DelegatedSession<fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>")
fixy_neg_compile_test(neg_sess_mint_session_payload_unclassified
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "The refused type: unclassified_fixture::Envelope<int>"
  "In instantiation of .struct fixy::concurrent::payload_row_under<fixy::session::Send<unclassified_fixture::Envelope<int>, fixy::session::End>, fixy::session::session_payload_families<fixy::session::Send<unclassified_fixture::Envelope<int>, fixy::session::End> > >.")
# A transport can give a payload to a thread that runs after the sender
# ends.  So each payload of a protocol moves to another thread and holds no
# borrow, as a value of a channel does.  The transfer gate stands before the
# row walk, so its refusal is the one that the build gives.
fixy_neg_compile_test(neg_sess_send_weak_ref
  "no matching function for call to .mint_session<neg_sess_send_weak_ref_types::Proto>"
  "Payload_Not_Owned.: a payload of the protocol cannot move to another thread, or it holds a borrow"
  "satisfaction of .ProtocolPayloadsTransfer<Proto>. \\[with Proto = fixy::session::Send<foundation::core::Option<foundation::core::Ref<const int, neg_sess_send_weak_ref_types::CounterBrand> >, fixy::session::End>\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_send_a_pinned_handle
  "run_joined: the body captures .moved."
  "its type is not Sendable")
# A bound handle and a handle of a session that opens under check::Pinned stay
# on their thread, as a pinned handle does.
fixy_neg_compile_test(neg_sess_send_a_bound_handle
  "run_joined: the body captures .moved."
  "its type is not Sendable")
fixy_neg_compile_test(neg_sess_send_a_pinned_mint
  "run_joined: the body captures .moved."
  "its type is not Sendable")
# with_session and each side of a forked channel open their sessions pinned,
# so a handle of the body stays on the thread of the body.
fixy_neg_compile_test(neg_sess_send_a_with_session_handle
  "run_joined: the body captures .moved."
  "its type is not Sendable")
fixy_neg_compile_test(neg_sess_send_a_forked_head
  "run_joined: the body captures .moved."
  "its type is not Sendable")
# A bound handle carries the brand of the thread of its context, and its
# release takes only a context of that brand.  A pin takes only a context of
# a brand that names one thread, so a context of calling_thread pins nothing.
fixy_neg_compile_test(neg_sess_release_under_another_thread
  "no matching function for call to .fixy::session::HandleFactory::release\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, neg_sess_release_under_another_thread_types::Elsewhere>"
  "the expression .is_same_v<_Tp, _Up> \\[with _Tp = neg_sess_release_under_another_thread_types::Elsewhere. _Up = neg_sess_release_under_another_thread_types::Here\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_pin_under_calling_thread
  "no matching function for call to .fixy::session::HandleFactory::pin\\(const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<"
  "the expression .!\\(same_as<Brand, foundation::effects::calling_thread>\\) \\[with Brand = foundation::effects::calling_thread\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_pin_body_captures_the_handle
  "use of deleted function"
  "Pin_Body_Holds_A_Handle. the body of a pin captures a session handle")
# A pin and a transport hold no linear value by value: the door calls them
# and does not own them, and a call is no consume.
fixy_neg_compile_test(neg_sess_pin_body_holds_linear
  "use of deleted function .static void fixy::session::HandleFactory::pin"
  "the body holds a linear value by value, and the door calls it with no consume")
# The release of a pin moves the pinned handle on, so a body that keeps a View
# of its Resource in an Option that it captures by reference keeps a borrow
# past the pin.  The store twin of the pin refuses it with its reason
# (StoringBody of foundation/core/DoorGates.h).
fixy_neg_compile_test(neg_sess_pin_body_keeps_a_view_of_the_resource
  "use of deleted function .static void fixy::session::HandleFactory::pin\\("
  "a body of a frame door stores no borrow outside the frame")
# A read of a handle and the read of the factory lend a view of a borrowed
# region to the body, so a body that keeps a View in an Option that it
# captures by reference keeps a borrow past the read.  The store twin of each
# read refuses it with its reason.
fixy_neg_compile_test(neg_sess_handle_read_body_keeps_a_view
  "use of deleted function .void fixy::session::detail::handle_core<Proto, Resource, LoopCtx, Policy, PS>::read\\(this Self&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_factory_read_body_keeps_a_view
  "use of deleted function .static void fixy::session::HandleFactory::read\\(fixy::session::SessionHandle<Proto, Resource, LoopCtx, Policy, PS>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# A read of a hold lends a view of a borrowed region to its body, so a body
# that keeps a View in an Option that it captures by reference keeps a borrow
# past the read.  The store twin of the read of the hold refuses it at its own
# call, and the store twin of the read of a SharedReader refuses the same
# shape.
fixy_neg_compile_test(neg_sess_hold_read_body_keeps_a_view
  "use of deleted function .void fixy::session::PermHold<foundation::permissions::PermSet<Tags \\.\\.\\.> >::read\\(Body&&\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_session_shared_reader_read_keeps_a_view
  "use of deleted function .void fixy::session::SharedReader<Tag, Brand>::read\\(Body&&\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# A step calls its transport again while it waits, and a call is no consume,
# so a transport that holds a linear value by value would end it with no
# consume.  A step lends the Resource to its transport for one call, so a
# transport that keeps a View of the Resource in an Option that it captures
# by reference keeps a borrow past the step.  Each send, receive, select and
# branch of a session handle and of a crash-watched handle has a linear twin
# and a store twin that refuse the two at the call (LinearBody and
# StoringBody of foundation/core/DoorGates.h).
fixy_neg_compile_test(neg_sess_transport_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_transport_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# A step lends a Resource that has a borrow slot to its transport as const, and
# a mint refuses a Resource that can keep a borrow also behind const
# (LentResource and KeepsNoLentBorrow of fixy/session/Admission.h).  So no
# transport leaves a View of its own local in the Resource.
fixy_neg_compile_test(neg_sess_send_writes_a_view_into_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "A step lends a Resource that has a borrow slot as const, so a transport over it takes Resource const&")
fixy_neg_compile_test(neg_sess_send_writes_a_view_into_a_pinned_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "A step lends a Resource that has a borrow slot as const, so a transport over it takes Resource const&")
fixy_neg_compile_test(neg_sess_recv_writes_a_view_into_the_resource
  "main\\(\\)::<lambda\\(auto:[0-9]+&\\)> \\[with auto:[0-9]+ = const neg_sess_recv_writes_a_view_into_the_resource_types::Wire\\]"
  "passing .const foundation::core::View<const int>. as .this. argument discards qualifiers")
fixy_neg_compile_test(neg_sess_crash_branch_writes_a_view_into_the_resource
  "main\\(\\)::<lambda\\(auto:[0-9]+&\\)> \\[with auto:[0-9]+ = const neg_sess_crash_branch_writes_a_view_into_the_resource_types::Wire\\]"
  "passing .const foundation::core::View<const int>. as .this. argument discards qualifiers")
fixy_neg_compile_test(neg_sess_resource_names_a_mailbox_of_views
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  ": \\[Resource_Keeps_A_Borrow\\] a transport of the session can write a borrow slot of the Resource"
  "Resource = neg_sess_resource_names_a_mailbox_of_views_types::Port")
fixy_neg_compile_test(neg_sess_resource_holds_a_mutable_view
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  ": \\[Resource_Keeps_A_Borrow\\] a transport of the session can write a borrow slot of the Resource"
  "Resource = neg_sess_resource_holds_a_mutable_view_types::Wire")
fixy_neg_compile_test(neg_sess_resource_gives_a_slot_through_a_callback
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  "or behind an erased object, such as a CallRef or a pointer to void"
  "Resource = neg_sess_resource_gives_a_slot_through_a_callback_types::Port")
fixy_neg_compile_test(neg_sess_resource_hands_a_view_to_a_callback
  "use of deleted function .void fixy::session::mint_session\\(const Ctx&, Resource, MintSite\\)"
  "or behind an erased object, such as a CallRef or a pointer to void"
  "Resource = neg_sess_resource_hands_a_view_to_a_callback_types::Port")
# A handle shows such a Resource as const to the code that holds the handle, and
# cancel_session gets it as const too (ShownResource of
# fixy/session/Admission.h).  detach_with_resource gives the Resource out only
# from a handle that the call consumes, and its caller keeps the result.
fixy_neg_compile_test(neg_sess_with_session_body_writes_a_view_into_the_resource
  "binding reference of type .neg_sess_with_session_body_writes_a_view_into_the_resource_types::Wire&. to .fixy::session::ShownResource<.*const.* discards qualifiers"
  "neg_sess_with_session_body_writes_a_view_into_the_resource\\.cpp:34:[0-9]+: error")
fixy_neg_compile_test(neg_sess_branch_handler_writes_a_view_into_the_resource
  "binding reference of type .neg_sess_branch_handler_writes_a_view_into_the_resource_types::Wire&. to .fixy::session::ShownResource<.*const.* discards qualifiers"
  "neg_sess_branch_handler_writes_a_view_into_the_resource\\.cpp:36:[0-9]+: error")
fixy_neg_compile_test(neg_sess_pin_body_writes_a_view_into_the_resource
  "binding reference of type .neg_sess_pin_body_writes_a_view_into_the_resource_types::Wire&. to .fixy::session::ShownResource<.*const.* discards qualifiers"
  "neg_sess_pin_body_writes_a_view_into_the_resource\\.cpp:35:[0-9]+: error")
fixy_neg_compile_test(neg_sess_cancel_session_writes_a_view_into_a_pinned_resource
  "no matching function for call to .fixy::session::SessionHandle<.*neg_sess_cancel_session_writes_a_view_into_a_pinned_resource_types::Storage&.*>::cancel\\(\\)"
  "satisfaction of .CancellableResource<")
fixy_neg_compile_test(neg_sess_const_handle_shows_a_pinned_resource_for_writing
  "binding reference of type .neg_sess_const_handle_shows_a_pinned_resource_for_writing_types::Storage&. to .*const.* discards qualifiers"
  "neg_sess_const_handle_shows_a_pinned_resource_for_writing\\.cpp:36:[0-9]+: error")
fixy_neg_compile_test(neg_sess_detach_with_resource_of_a_live_handle
  "no matching function for call to .fixy::session::SessionHandle<.*neg_sess_detach_with_resource_of_a_live_handle_types::Wire.*>::detach_with_resource\\("
  "derived_from<")
fixy_neg_compile_test(neg_sess_detach_with_resource_dropped
  "ignoring return value of .constexpr Resource fixy::session::detail::handle_core<.*>::detach_with_resource\\("
  "the Resource leaves the session here, and it ends when the caller drops it")
fixy_neg_compile_test(neg_sess_linear_resource_lost_after_detach_with_resource
  "a linear sum can end with a payload that no consumer took"
  "lose_a_ticket: held .foundation::core::Option<neg_sess_linear_resource_lost_after_detach_with_resource_types::Ticket>")
# The handler of a branch and the body of with_session store no borrow outside
# their call, as a transport does (StoresNoBorrowOutside of
# foundation/core/CaptureStore.h).
fixy_neg_compile_test(neg_sess_branch_handler_stores_a_view_in_a_capture
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<.*>::branch\\(Transport, Handler\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_with_session_body_stores_a_view_in_a_capture
  "use of deleted function .void fixy::session::with_session\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_token_send_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_token_send_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_keyed_send_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_keyed_send_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_recv_read_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Source&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_recv_read_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Source&&\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_keyed_recv_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_keyed_recv_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_select_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_select_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_branch_read_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch\\(Transport, Handler\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_read_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch\\(Transport, Handler\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_branch_indexed_read_holds_linear
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch_indexed\\(Transport, Handler\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_branch_indexed_read_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch_indexed\\(Transport, Handler\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_transport_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_transport_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_keyed_send_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_keyed_send_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_select_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::select\\(Transport\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_select_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::select\\(Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_recv_read_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Read\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_recv_read_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Read\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_keyed_recv_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Poll\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_keyed_recv_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Poll\\) &&"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_sess_crash_branch_read_holds_linear
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::branch\\(Poll, Handler\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_sess_crash_branch_read_keeps_a_view_of_the_resource
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::branch\\(Poll, Handler\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# A step calls its transport again while it waits, so it refuses a transport whose call
# can keep a View of its own local for the next try (StepGates of
# fixy/session/Transport.h).  The correct twins stand in the check file of that header, and
# the test runs correct sessions with such a View.
fixy_test(test_session_view_transport)
fixy_neg_compile_test(neg_sess_send_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_recv_read_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Source&&\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_select_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_branch_read_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch\\(Transport, Handler\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_send_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_recv_read_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Read\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_keyed_send_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_select_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::select\\(Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_keyed_recv_read_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Poll\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_crash_branch_read_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::branch\\(Poll, Handler\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_token_send_write_keeps_a_view_for_its_next_try
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
# A declared write runs one time, and it still stores no View in an object of its caller.
fixy_neg_compile_test(neg_sess_declared_write_stores_a_view_outside
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "a body of a frame door stores no borrow outside the frame")
# A class with no name can have a second call, so it is no lambda whose call is const.
fixy_neg_compile_test(neg_sess_send_write_of_a_class_with_no_name
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\) &&"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_sess_send_view
  "no matching function for call to .mint_session<neg_sess_send_view_types::Proto>"
  "Payload_Not_Owned.: a payload of the protocol cannot move to another thread, or it holds a borrow"
  "satisfaction of .ProtocolPayloadsTransfer<Proto>. \\[with Proto = fixy::session::Send<foundation::core::View<const int[^>]*>, fixy::session::End>\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_send_raw_pointer
  "no matching function for call to .mint_session<neg_sess_send_raw_pointer_types::Proto>"
  "Payload_Not_Owned.: a payload of the protocol cannot move to another thread, or it holds a borrow"
  "satisfaction of .ProtocolPayloadsTransfer<Proto>. \\[with Proto = fixy::session::Recv<int, fixy::session::Send<int\\*, fixy::session::End> >\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# A rewind names a protocol of its own and takes no context, so its gate
# asks the transfer itself.
fixy_neg_compile_test(neg_sess_rewind_to_a_view_payload
  "no matching function for call to .fixy::session::HandleFactory::rewind<neg_sess_rewind_to_a_view_payload_types::SendsAView, void>"
  "Payload_Not_Owned.: a payload of the protocol cannot move to another thread, or it holds a borrow"
  "satisfaction of .ProtocolPayloadsTransfer<R>. \\[with R = fixy::session::Send<foundation::core::View<const int[^>]*>, fixy::session::End>\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# A receive can deliver a permission, in a message or in the set of a
# delegated endpoint.  The context must admit the row of each delivered
# region, and a delivered tag that declares no row stops the build.
fixy_neg_compile_test(neg_sess_mint_session_receives_region_outside_ctx
  "no matching function for call to .mint_session<receives_region_fixture::Proto>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*Proto = fixy::session::Recv<fixy::session::Transferable<int, receives_region_fixture::IoRegion, receives_region_fixture::IoBrand>, fixy::session::End>."
  "is_subrow\\(.*\\^\\^ typename Ctx::row_type\\) .with Proto = fixy::session::Recv<fixy::session::Transferable<int, receives_region_fixture::IoRegion, receives_region_fixture::IoBrand>, fixy::session::End>")
fixy_neg_compile_test(neg_sess_mint_session_delegated_region_outside_ctx
  "no matching function for call to .mint_session<delegated_region_fixture::Proto>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*Proto = fixy::session::Recv<fixy::session::DelegatedSession<fixy::session::End, delegated_region_fixture::Wire, "
  "is_subrow\\(.*\\^\\^ typename Ctx::row_type\\) .with Proto = fixy::session::Recv<fixy::session::DelegatedSession<")
fixy_neg_compile_test(neg_sess_mint_session_delivered_region_without_row
  "no matching function for call to .mint_session<region_without_row_fixture::Proto>"
  "constexpr message: fixy::session::diagnostic \\[Delivered_Region_Without_Row\\]: a receive of the protocol delivers a permission of the region region_without_row_fixture::BareRegion, and its tag declares no permission row"
  "using fixy::session::protocol_delivered_permission_row_t = .* \\[with Proto = fixy::session::Recv<fixy::session::Transferable<int, region_without_row_fixture::BareRegion, region_without_row_fixture::BareBrand>, fixy::session::End>\\]"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The context-bound with_session lends its Resource for the body only.
# A body that returns before End, keeps the handle, or returns the End
# handle of another session fails the body gate, and a Resource passed as
# an lvalue fails at its copy.
fixy_neg_compile_test(neg_sess_ctx_with_session_returns_open_handle
  "no matching function for call to .with_session<returns_open_fixture::Stream>"
  "satisfaction of .CtxFitsSessionBody<Ctx, Proto, Resource, Policy, Body>."
  "the required expression .std::move\\(handle\\).close\\(\\). is invalid")
fixy_neg_compile_test(neg_sess_ctx_with_session_keeps_handle
  "no matching function for call to .with_session<keeps_handle_fixture::Stream>"
  "satisfaction of .CtxFitsSessionBody<Ctx, Proto, Resource, Policy, Body>."
  "the required type .typename H::loop_ctx. is invalid")
fixy_neg_compile_test(neg_sess_ctx_with_session_foreign_end
  "no matching function for call to .with_session<foreign_end_fixture::Stream>"
  "satisfaction of .CtxFitsSessionBody<Ctx, Proto, Resource, Policy, Body>."
  "satisfaction of .carries_brand<typename H::loop_ctx, Brand>.")
# A body that names its own type through deducing this cannot open a first
# handle under its own brand: the opener takes a key that only the door of the
# mints makes.
fixy_neg_compile_test(neg_sess_ctx_with_session_body_mints_its_own_brand
  ".constexpr fixy::session::SessionOpenKey::SessionOpenKey\\(\\). is private within this context"
  "neg_sess_ctx_with_session_body_mints_its_own_brand\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_ctx_with_session_copies_resource
  "use of deleted function .copies_resource_fixture::Channel::Channel\\(const copies_resource_fixture::Channel&\\)."
  "initializing argument 2 of .constexpr Resource fixy::session::with_session\\(const Ctx&, Resource, Body, MintSite\\)")
# Each session mint takes the execution context of the caller, and the
# door of the mints states the gate of each mint, the row of the protocol
# too.  A call with no context is not viable, and the door refuses a
# context that does not hold the row of the protocol.
fixy_neg_compile_test(neg_sess_mint_session_without_ctx
  "no matching function for call to .mint_session<without_ctx_fixture::SendsIo>\\(without_ctx_fixture::Channel\\)."
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_sess_with_session_without_ctx
  "no matching function for call to .with_session<with_without_ctx_fixture::ReceivesIo>\\(with_without_ctx_fixture::Channel, "
  "candidate expects 3 arguments, 2 provided")
fixy_neg_compile_test(neg_sess_mint_door_open_without_ctx
  "no matching function for call to .fixy::session::SessionMintDoor::open<door_without_ctx_fixture::SendsIo, fixy::session::DefaultAbandonmentPolicy>\\(door_without_ctx_fixture::Channel, <brace-enclosed initializer list>\\)."
  "candidate expects 3 arguments, 2 provided")
fixy_neg_compile_test(neg_sess_mint_door_open_ctx_lacks_row
  "no matching function for call to .fixy::session::SessionMintDoor::open<door_row_fixture::SendsIo, fixy::session::DefaultAbandonmentPolicy>\\(const BgCtx&, door_row_fixture::Channel, <brace-enclosed initializer list>\\)."
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*. Proto = fixy::session::Send<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")
fixy_neg_compile_test(neg_sess_mint_door_run_ctx_lacks_row
  "no matching function for call to .fixy::session::SessionMintDoor::run<door_run_row_fixture::ReceivesIo, fixy::session::DefaultAbandonmentPolicy>\\(const BgCtx&, door_run_row_fixture::Channel, "
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. .with Ctx = .*. Proto = fixy::session::Recv<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int>, fixy::session::End>.")

# ── The machine and Vigil-mode session bridges ────────────────────────
fixy_test(test_session_bridges)
# The owner writes with the mode writer that it lent to a session, on
# purpose, and the write aborts.
fixy_test(test_session_vigil_mode_writer_lent)
# The one writer of the mode cell and a reader on a second thread, for many
# rounds, through the publishers of the cell and through the edges of a
# session that holds the lent writer.  The tsan preset runs it under
# ThreadSanitizer.
fixy_test(test_session_vigil_mode_race)

# A view of a machine bridge runs its protocol over a lease of the machine
# inside a body with no state.
fixy_test(test_session_machine_view)

# HS14 for mint_session_from_machine: one fixture per clause of its
# gate — the protocol it will mint handles over, and the arguments it
# builds the state from.
fixy_neg_compile_test(neg_sess_machine_bridge_ill_formed
  "no matching function for call to .mint_session_from_machine"
  "constraints not satisfied"
  "is_well_formed_v<Proto>")

fixy_neg_compile_test(neg_sess_machine_bridge_state_args
  "no matching function for call to .mint_session_from_machine"
  "constraints not satisfied"
  "is_constructible_v<State")

# HS14 for mint_atomic_session: the cell's read shape, and the protocol.
fixy_neg_compile_test(neg_sess_atomic_not_a_cell
  "no matching function for call to .mint_atomic_session"
  "constraints not satisfied"
  "satisfaction of .AtomicMachineCell<Cell>.")

fixy_neg_compile_test(neg_sess_atomic_ill_formed
  "no matching function for call to .mint_atomic_session"
  "constraints not satisfied"
  "is_well_formed_v<Proto>")

# The address of a cell is its identity, so a cell with the read shape
# that is not Pinned is refused by the same concept.
fixy_neg_compile_test(neg_sess_atomic_cell_not_pinned
  "no matching function for call to .mint_atomic_session<Once>\\(const foundation::effects::detail::ctx_witnesses::BgWitness&, loose_cell_fixture::LoosePhaseCell&\\)"
  "satisfaction of .AtomicMachineCell<Cell>. \\[with Cell = loose_cell_fixture::LoosePhaseCell\\]"
  "_Base = foundation::Pinned<loose_cell_fixture::LoosePhaseCell>")

# An atomic session and a view of a machine are sessions, so the context
# admits the effect row of each payload, as the context of mint_session
# does.
fixy_neg_compile_test(neg_sess_atomic_ctx_row_refused
  "no matching function for call to .mint_atomic_session<SendsIo>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_sess_machine_view_ctx_row_refused
  "no matching function for call to .fixy::session::SessionFromMachine<neg_sess_machine_view_ctx_row_refused_types::Payload,"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")

# A view is a borrow of the machine of the bridge, and one view lives at a
# time.  A body that captures the bridge could open a second view or
# extract the state while the view lives, so the gate of a view takes only
# a body with no state.
fixy_neg_compile_test(neg_sess_machine_second_view_during_view
  "no matching function for call to .fixy::session::SessionFromMachine<second_view_fixture::Payload,"
  "required for the satisfaction of .CtxFitsMachineView<Ctx, Proto, fixy::session::MachineLease<State, Edges>, Body>."
  "__is_empty\\(Body\\)")
fixy_neg_compile_test(neg_sess_machine_extract_during_view
  "no matching function for call to .fixy::session::SessionFromMachine<extract_fixture::Payload,"
  "required for the satisfaction of .CtxFitsMachineView<Ctx, Proto, fixy::session::MachineLease<State, Edges>, Body>."
  "__is_empty\\(Body\\)")

# The bridge is pinned, and extract() && is the one door that takes its
# state.  machine() lends the machine only as const, so neither an extract
# nor a move through it takes the state.
fixy_neg_compile_test(neg_sess_machine_extract_through_accessor
  "passing .std::remove_reference<const fixy::Machine<extract_accessor_fixture::Payload,"
  "as .this. argument discards qualifiers")
fixy_neg_compile_test(neg_sess_machine_move_through_accessor
  "no match for call to .\\(const move_accessor_fixture::<lambda\\(fixy::Machine<move_accessor_fixture::Payload>&&\\)>\\)"
  "binding reference of type .fixy::Machine<move_accessor_fixture::Payload>&&. to .std::remove_reference<const fixy::Machine<move_accessor_fixture::Payload>&>::type. .aka .const fixy::Machine<move_accessor_fixture::Payload>.. discards qualifiers")

# HS14 for mint_vigil_mode_bridge.  The two fixtures separate the two
# ways to fail the cell clause: an unrelated type, and a cell that
# satisfies the structural concept and is still refused, which is what
# says the gate is nominal rather than structural.
fixy_neg_compile_test(neg_sess_vigil_bridge_wrong_cell
  "no matching function for call to .mint_vigil_mode_bridge"
  "satisfaction of .CtxFitsVigilModeBridge<Ctx, Cell>."
  "long unsigned int")

fixy_neg_compile_test(neg_sess_vigil_bridge_lookalike_cell
  "no matching function for call to .mint_vigil_mode_bridge"
  "satisfaction of .CtxFitsVigilModeBridge<Ctx, Cell>."
  "LookalikeCell")

# HS14 for mint_mode_writer.  The mode cell has one writer at each time: the
# writer does not copy, and each write of the cell takes the writer.
fixy_neg_compile_test(neg_sess_vigil_mode_writer_copied
  "use of deleted function .fixy::session::vigil_mode::ModeWriter::ModeWriter\\(const fixy::session::vigil_mode::ModeWriter&\\)"
  "a copy gives the mode cell a second writer")
fixy_neg_compile_test(neg_sess_vigil_mode_publish_without_writer
  "no matching function for call to .fixy::session::vigil_mode::ModeCell::publish_compiled\\(\\)"
  "candidate expects 1 argument, 0 provided")

# The transition relation itself: DIVERGED has no edge in either
# direction, so forming the transition type is where the pair is
# refused.
fixy_neg_compile_test(neg_sess_vigil_illegal_transition
  "static assertion failed"
  "fixy::session::diagnostic \\[VigilModeBridge_IllegalTransition\\]"
  "admitted_mode_transitions")

# ── Crash-stop sessions ───────────────────────────────────────────────
#
# Crash.h holds the rules of Barwell, Hou, Yoshida and Zhou (LMCS 2025),
# and CrashTransport.h runs a handle under them.  The test runs the
# paper's Example 3.2 under three schedules.
fixy_test(test_session_crash_stop)

# A crash report on one thread races the session on another: during a
# send, inside the transport of a send, inside the poll of a branch, and
# as the one edge that publishes the messages before the crash.  The
# tsan preset runs it under ThreadSanitizer.
fixy_test(test_session_crash_race)

# HS14 for mint_crash_session.  Rule 3 refuses a bare reception from an
# unreliable peer, also when the reception hides in a loop body.  Rule 5
# refuses a crash branch for a reliable peer.  The cell must outlive the
# session, so a temporary cell is refused.
fixy_neg_compile_test(neg_sess_crash_bare_recv_unreliable
  "no matching function for call to .mint_crash_session"
  "every_reception_handles_crash_v<Proto, Peer, Reliable>. \\[with Proto = fixy::session::Send<int, fixy::session::Recv<int")

fixy_neg_compile_test(neg_sess_crash_hidden_in_loop
  "no matching function for call to .mint_crash_session"
  "every_reception_handles_crash_v<Proto, Peer, Reliable>. \\[with Proto = fixy::session::Loop<")

fixy_neg_compile_test(neg_sess_crash_branch_for_reliable
  "no matching function for call to .mint_crash_session"
  "every_reception_handles_crash_v<Proto, Peer, Reliable>"
  "Reliable = fixy::session::ReliableSet<.unnamed.::Bob>")

fixy_neg_compile_test(neg_sess_crash_cell_temporary
  "use of deleted function .void fixy::session::mint_crash_session"
  "Crash_Cell_Temporary")

# The context of a crash session admits the effect row of each payload.
fixy_neg_compile_test(neg_sess_crash_ctx_row_refused
  "no matching function for call to .mint_crash_session<ReceivesIo,"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, Proto>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")

# The door of the crash session builds each decorator and does each step.
# Its opening member states the whole gate of the mint, and the class is
# final.  The decorator befriends the door alone, so a specialization of
# the decorator reaches no constructor of another.
fixy_neg_compile_test(neg_sess_crash_door_states_the_gate
  "no matching function for call to .fixy::session::CrashSessionDoor::open<fixy::session::Recv<int, fixy::session::End>,"
  "satisfaction of .every_reception_handles_crash_v<Proto, Peer, Reliable>. \\[with Proto = fixy::session::Recv<int, fixy::session::End>")
fixy_neg_compile_test(neg_sess_crash_door_derived_look_alike
  "cannot derive from .final. base"
  "CrashSessionDoor")
fixy_neg_compile_test(neg_sess_crash_watched_friend_specialized
  "is private within this context"
  "fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::CrashWatched\\(Handle, const fixy::session::CrashCellCore&")

# Rules 1 and 2, and Stop as runtime syntax, hold in every session, so
# the plain handle factory refuses them.
fixy_neg_compile_test(neg_sess_crash_label_sent
  "no matching function for call to .mint_session<fixy::session::dual_of_t<"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Select<fixy::session::Send<int, fixy::session::End>, fixy::session::Send<fixy::session::Crash<")

fixy_neg_compile_test(neg_sess_crash_pure_choice
  "no matching function for call to .mint_session<Proto>"
  "is_empty_choice_v<Proto>\\) \\[with Proto = fixy::session::Send<int, fixy::session::Offer<fixy::session::Recv<fixy::session::Crash<")

fixy_neg_compile_test(neg_sess_crash_stop_at_design_time
  "no matching function for call to .mint_session<Proto>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Send<int, fixy::session::Stop>\\]")

# HS14 for crash(): a reliable role cannot crash, and an ended process
# cannot crash.
fixy_neg_compile_test(neg_sess_crash_reliable_role_crashes
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Of_Reliable_Role\\]")

fixy_neg_compile_test(neg_sess_crash_after_end
  "no matching function for call to .fixy::session::CrashWatched<"
  "is_terminal_state_v<P>\\) \\[with P = fixy::session::End\\]")

fixy_neg_compile_test(neg_sess_crash_branch_index_missing
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Branch_Missing\\]")

# The crash-stop theory has no delegation, so no payload may hold a
# delegated endpoint, alone or in a member.  The mint starts from the
# empty set, so a token it never received cannot be sent.
fixy_neg_compile_test(neg_sess_crash_hidden_in_delegation
  "no matching function for call to .mint_crash_session"
  "satisfaction of .is_delegation_free_v<Proto>. \\[with Proto = fixy::session::Offer<fixy::session::Recv<fixy::session::DelegatedSession")
fixy_neg_compile_test(neg_sess_crash_delegation_in_a_member
  "no matching function for call to .mint_crash_session"
  "satisfaction of .is_delegation_free_v<Proto>. \\[with Proto = fixy::session::Offer<fixy::session::Recv<.*Envelope")
# A handle and a pointer to one delegate as the hand-off marker does.  The
# payload walk refuses each in every session, so the permission flow of
# the crash mint does not close.  A pointer to void names no endpoint, and
# only the crash theory, which has no delegation, refuses it.
fixy_neg_compile_test(neg_sess_crash_delegation_by_handle
  "no matching function for call to .mint_crash_session"
  "required for the satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<> >. .with Proto = fixy::session::Offer<fixy::session::Recv<fixy::session::SessionHandle<")
fixy_neg_compile_test(neg_sess_crash_delegation_behind_pointer
  "no matching function for call to .mint_crash_session"
  "required for the satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<> >. .with Proto = fixy::session::Offer<fixy::session::Recv<.*Envelope")
fixy_neg_compile_test(neg_sess_crash_delegation_opaque_pointer
  "no matching function for call to .mint_crash_session"
  "satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<> >. \\[with Proto = fixy::session::Offer<fixy::session::Recv<void\\*, fixy::session::End>")
fixy_neg_compile_test(neg_sess_crash_token_not_held
  "no matching function for call to .mint_crash_session"
  "PermissionFlowCloses<Proto, foundation::permissions::PermSet<> >. \\[with Proto = fixy::session::Select<fixy::session::Send<fixy::session::Transferable<")
# A keyed message names its sender or its target, and the crash gate
# refuses one that is not the watched peer and not reliable.
fixy_neg_compile_test(neg_sess_crash_keyed_sender_unwatched
  "no matching function for call to .mint_crash_session<neg_sess_crash_keyed_sender_unwatched_types::FromQ,"
  "required for the satisfaction of .every_reception_handles_crash_v<Proto, Peer, Reliable>. \\[with Proto = fixy::session::Recv<fixy::session::PeerMsg<neg_sess_crash_keyed_sender_unwatched_types::Q,")
fixy_neg_compile_test(neg_sess_crash_keyed_target_unwatched
  "no matching function for call to .mint_crash_session<neg_sess_crash_keyed_target_unwatched_types::ToQ,"
  "required for the satisfaction of .is_every_sender_watched_v<Proto, Peer, Reliable>. \\[with Proto = fixy::session::Send<fixy::session::PeerMsg<neg_sess_crash_keyed_target_unwatched_types::Q,")
# Each pair of a sender and a receiver has its own crash cell, and the type
# of a cell names its pair.  A third role cannot read the cell of another
# pair, and a protocol that sends to a third role takes the writer of the
# cell of that pair.
fixy_neg_compile_test(neg_sess_crash_cell_of_another_pair
  "no matching function for call to .mint_crash_session<neg_sess_crash_cell_of_another_pair_types::FromPOrCrashOfP,"
  "cannot convert .cell_of_p_for_q. \\(type .const fixy::session::CrashCell<neg_sess_crash_cell_of_another_pair_types::P, neg_sess_crash_cell_of_another_pair_types::Q>.\\) to type .const fixy::session::CrashCell<neg_sess_crash_cell_of_another_pair_types::P, neg_sess_crash_cell_of_another_pair_types::Third>&.")
# A crash send gives a payload back in the base Option, and no assignment
# over it drops a token.
fixy_neg_compile_test(neg_sess_crash_undelivered_token_assigned
  "an assignment drops the payload that the Option holds, and a linear payload must not be dropped"
  "Option<fixy::session::Transferable<int, neg_sess_crash_undelivered_token_assigned_types::TokenTag, neg_sess_crash_undelivered_token_assigned_types::TokenBrand> >")
fixy_neg_compile_test(neg_sess_crash_third_pair_missing
  "no matching function for call to .mint_crash_session<neg_sess_crash_third_pair_missing_types::ToThird,"
  "is_third_receiver\\(.*\\)\\(\\^\\^ Proto, \\^\\^ Peer, \\^\\^ Third\\) \\[with Proto = fixy::session::Send<fixy::session::PeerMsg<neg_sess_crash_third_pair_missing_types::Third, .*Third = fixy::session::NoThirdRole\\]. evaluated to .false.")
fixy_neg_compile_test(neg_sess_crash_between_label_and_payload
  "fixy::session::diagnostic \\[Crash_Splits_A_Message\\]"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::crash\\(")
# The label word of a keyed message and its value are one message too.
fixy_neg_compile_test(neg_sess_crash_between_keyed_label_and_value
  "fixy::session::diagnostic \\[Crash_Splits_A_Message\\]"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::crash\\(.*\\[with P = fixy::session::Send<int, fixy::session::End>. Handle = fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>, neg_sess_crash_between_keyed_label_and_value_types::Wire")
fixy_neg_compile_test(neg_sess_crash_recorded_between_label_and_payload
  "fixy::session::diagnostic \\[Crash_Splits_A_Message\\]"
  "required from .fixy::session::Recorded<Inner, Hashing>::resource_type fixy::session::Recorded<Inner, Hashing>::crash\\(")
fixy_neg_compile_test(neg_sess_crash_recv_blocking_read
  "fixy::session::diagnostic \\[Crash_Read_Must_Poll\\]: recv\\(\\)"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Read\\)")
fixy_neg_compile_test(neg_sess_crash_branch_blocking_poll
  "fixy::session::diagnostic \\[Crash_Read_Must_Poll\\]: branch\\(\\)"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::branch\\(Poll, Handler\\)")
# A read of a wrong shape that also holds a View gets the reason of its shape.
fixy_neg_compile_test(neg_sess_crash_recv_blocking_read_with_a_view
  "fixy::session::diagnostic \\[Crash_Read_Must_Poll\\]: recv\\(\\)"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::recv\\(Read\\)")
fixy_neg_compile_test(neg_sess_crash_branch_blocking_poll_with_a_view
  "fixy::session::diagnostic \\[Crash_Read_Must_Poll\\]: branch\\(\\)"
  "CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::branch\\(Poll, Handler\\)")
fixy_neg_compile_test(neg_sess_crash_token_send_without_refusal
  ": \\[Crash_Write_Must_Try\\] the write of a crash session is a trying write"
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\)")
fixy_neg_compile_test(neg_sess_crash_recorded_token_send_without_refusal
  ": \\[Crash_Write_Must_Try\\] the write of a crash session is a trying write"
  "In instantiation of .static constexpr auto fixy::session::RecordingDoor::send\\(fixy::session::Recorded<Inner, Hashing>&&, T&&, Transport\\)")
fixy_neg_compile_test(neg_sess_crash_send_transport_result
  ": \\[Crash_Write_Must_Try\\] the write of a crash session is a trying write"
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\)")
fixy_neg_compile_test(neg_sess_crash_recorded_send_transport_result
  ": \\[Transport_Shape\\] a write either tries, as bool\\(Resource&, T&\\)"
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::send\\(T, Transport\\)")
fixy_neg_compile_test(neg_sess_crash_delegation_undefined_template
  "Payload_Refused.: the payload cannot travel on a session channel, because it reaches a class or a template that is only declared"
  "In instantiation of .struct fixy::session::detail::payload_readable_gate<.anonymous.::Names<.anonymous.::OpaqueChannel<int> > >.")
fixy_neg_compile_test(neg_sess_crash_delegation_declared_class
  "fixy::session::diagnostic \\[Payload_Delegation_Unreadable\\]: the payload reaches .anonymous.::OpaqueChannel,"
  "In instantiation of .struct fixy::session::detail::delegation_readable_gate<.anonymous.::Frame>.")
fixy_neg_compile_test(neg_sess_crash_delegation_specialized_after_query
  "specialization of ..anonymous.::Frame<int>. after instantiation"
  "neg_sess_crash_delegation_specialized_after_query\\.cpp:20:[0-9]+: error:")

# ── Checkpoint and rollback ───────────────────────────────────────────
#
# Checkpoint.h checks a pair of protocols against the compliance of
# Mezzina, Tiezzi and Yoshida (LMCS 2025), with each primitive as a
# coordinated label.  The test runs their Video-on-Demand example.
fixy_test(test_session_rollback)

# The walk of a checkpoint pair counts its work and stops at a bound, so a
# large pair gets TooManyConfigurations before the operation limit of a
# constant evaluation.
fixy_test(test_session_checkpoint_bound)

# The check of the shape of a checkpoint pair visits each node of a protocol
# with shared arms one time, so a long row of wide choices is compliant.  Each
# choice of the row is a named state, so the type of a choice, its display
# text and the debug name of each type that names it stay linear in the row.
# The test mints a session over each row and walks its first choices.
fixy_test(test_session_checkpoint_shared_arms)

# A named state stands for the member type protocol of its name.  The walks
# see through a name, the type-building operations keep it, and a name hides
# nothing from a gate.  A cycle of names is refused with its own diagnostic.
fixy_test(test_session_named_state)
# A named binder Rec<Name, Body> binds each Var<Name> below it, also across an
# inner binder.  A Var with no binder of its name, a Var with no step since
# its binder, and a Rec inside a Rec of the same name are refused, each with
# its own diagnostic.
fixy_test(test_session_named_recursion)
fixy_test(test_session_label_number)
fixy_test(test_session_versioned)
fixy_test(test_session_hello)
fixy_test(test_session_versioned_open)
fixy_test(test_session_otherwise)
fixy_test(test_session_combinator_numbers)
fixy_test(test_federated_numbers)
fixy_neg_compile_test(neg_sess_var_has_no_binder
  "static assertion failed"
  "fixy::session::diagnostic \\[Var_Has_No_Binder\\]: the node fixy::session::Var<neg_sess_var_has_no_binder_types::Outer>")
fixy_neg_compile_test(neg_sess_var_not_guarded
  "static assertion failed"
  "fixy::session::diagnostic \\[Var_Not_Guarded\\]: the node fixy::session::Var<neg_sess_var_not_guarded_types::Outer>")
fixy_neg_compile_test(neg_sess_rec_name_shadowed
  "static assertion failed"
  "fixy::session::diagnostic \\[Rec_Name_Shadowed\\]: the node fixy::session::Rec<neg_sess_rec_name_shadowed_types::Outer")
# A sub-protocol call inlines its protocol with each role renamed, and goes
# on with the protocol after it.  An open sub-protocol, one that never
# returns, and a role map that names an unknown role, leaves a role out or
# maps two roles to one are refused.
fixy_test(test_session_do)
fixy_neg_compile_test(neg_sess_do_sub_open
  "static assertion failed"
  "fixy::session::diagnostic \\[Do_Sub_Open\\]: the sub-protocol holds a Continue or a Var that it does not bind")
fixy_neg_compile_test(neg_sess_do_sub_never_returns
  "static assertion failed"
  "fixy::session::diagnostic \\[Do_Sub_Never_Returns\\]: the sub-protocol reaches no End")
fixy_neg_compile_test(neg_sess_do_role_unknown
  "static assertion failed"
  "fixy::session::diagnostic \\[Do_Role_Unknown\\]: an As names a role that the sub-protocol does not name")
fixy_neg_compile_test(neg_sess_do_role_unmapped
  "static assertion failed"
  "fixy::session::diagnostic \\[Do_Role_Unmapped\\]: a role of the sub-protocol has no As")
fixy_neg_compile_test(neg_sess_do_role_map_not_injective
  "static assertion failed"
  "fixy::session::diagnostic \\[Do_Role_Map_Not_Injective\\]: one role of the sub-protocol is mapped two times")
fixy_neg_compile_test(neg_sess_mint_var_has_no_binder
  "no matching function for call to .mint_session<fixy::session::Send<int, fixy::session::Var<neg_sess_mint_var_has_no_binder_types::Outer> > >"
  "required for the satisfaction of .is_well_formed_v<Proto>.")
# A recorded session and a recorded crash session step through a named
# state as through its protocol.
fixy_test(test_session_named_decorators)
# An explicit specialization of Named that lies about its protocol is
# refused by the member claims of the node reader.
fixy_neg_compile_test(neg_sess_named_state_specialization_lies
  "fixy::session::diagnostic \\[Protocol_Specialized_Combinator\\]: the node fixy::session::Named<named_lie_types::Rest>"
  "has a nested member or a base that its template arguments do not give"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_named_state_cycle
  "no matching function for call to .mint_session<fixy::session::Named<neg_sess_named_state_cycle_types::Ping> >"
  "fixy::session::diagnostic \\[Protocol_Named_State_Cycle\\]: the named state .*Named<neg_sess_named_state_cycle_types::P[io]ng> reaches itself"
  "a recursion is a Loop with its Continue inside the protocol of one name"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_received_endpoint_with_a_cycle_of_names
  "no matching function for call to .mint_session<neg_sess_received_endpoint_with_a_cycle_of_names_types::Receiver>"
  "fixy::session::diagnostic \\[Protocol_Named_State_Cycle\\]: the named state .*Named<neg_sess_received_endpoint_with_a_cycle_of_names_types::P[io]ng> reaches itself"
  "a recursion is a Loop with its Continue inside the protocol of one name"
  "fixy/session/Flow\\.h:[0-9]+:[0-9]+: error: non-constant condition for static assertion"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_named_state_hides_a_pin
  "no matching function for call to .mint_session<fixy::session::Named<fixy::session::VendorPinned<"
  "fixy::session::diagnostic \\[Protocol_Unregistered_Combinator\\]: the combinator fixy::session::Named<fixy::session::VendorPinned<"
  "has no registration in the transition registry, or its template arguments do not match the layout of its kind"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# The bound of the work of the checkpoint check is the template argument
# WorkBound of the gate and the mint.  A pair past the default bound is
# compliant under a larger bound, and the refusal of a pair past its bound
# names the bound and the constant of the default.
fixy_test(test_session_checkpoint_work_bound)
fixy_neg_compile_test(neg_sess_checkpoint_work_bound
  "no matching function for call to .mint_checkpoint_session<Decide, Follow, fixy::session::DefaultAbandonmentPolicy, 64>"
  "fixy::session::diagnostic \\[Checkpoint_Work_Bound\\]: the compliance check of the checkpoint pair needs more work than its bound, the template argument WorkBound.*fixy::session::checkpoint_work_bound"
  "WorkBound = 64"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The cache of the verdict runs a walk that failed in its cell again, so the
# refusal of a bound past the operation limit names the operation limit.
fixy_neg_compile_test(neg_sess_checkpoint_operation_limit
  "no matching function for call to .mint_checkpoint_session<neg_sess_checkpoint_operation_limit_types::Sender"
  "evaluation operation count exceeds limit of [0-9]+ \\(use .-fconstexpr-ops-limit=. to increase the limit\\)")

# HS14 for mint_checkpoint_session and for the one-endpoint refusal.
# Each fixture is one way for one side to choose alone, or one rule of
# the compliance check.
fixy_neg_compile_test(neg_sess_checkpoint_single_endpoint
  "no matching function for call to .mint_session<Decide>"
  "is_well_formed_v<Proto>. \\[with Proto = fixy::session::Select<fixy::session::Commit<")

fixy_neg_compile_test(neg_sess_checkpoint_labels_disagree
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::LabelsDisagree")

# Two equal labels of one choice that lead to two different branches of the
# peer name no one continuation, so the walk refuses the choice.
fixy_neg_compile_test(neg_sess_checkpoint_ambiguous_labels
  "no matching function for call to .mint_checkpoint_session<neg_sess_checkpoint_ambiguous_labels_types::Decide"
  "!= fixy::session::CheckpointVerdict::AmbiguousLabels")

fixy_neg_compile_test(neg_sess_checkpoint_both_choose
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::Stuck")

fixy_neg_compile_test(neg_sess_checkpoint_local_roll
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::NotCheckpointShaped \\[with Proto = fixy::session::Send<int, fixy::session::Roll>")

fixy_neg_compile_test(neg_sess_checkpoint_roll_to_imposed
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::RollToImposedCheckpoint")

fixy_neg_compile_test(neg_sess_checkpoint_permission_payload
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::NotCheckpointShaped \\[with Proto = fixy::session::Select<fixy::session::Commit<fixy::session::Send<fixy::session::Transferable<")

fixy_neg_compile_test(neg_sess_checkpoint_delegation_payload
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::NotCheckpointShaped \\[with Proto = fixy::session::Select<fixy::session::Commit<fixy::session::Send<fixy::session::DelegatedSession<")
fixy_neg_compile_test(neg_sess_checkpoint_delegation_owned_handle
  "no matching function for call to .mint_checkpoint_session"
  "!= fixy::session::CheckpointVerdict::NotCheckpointShaped \\[with Proto = fixy::session::Select<fixy::session::Commit<fixy::session::Send<std::unique_ptr<fixy::session::SessionHandle<")

# The context of a checkpoint session admits the effect row of each
# payload.
fixy_neg_compile_test(neg_sess_checkpoint_ctx_row_refused
  "no matching function for call to .mint_checkpoint_session<Decide, Follow>"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, .: fixy::session::detail::checkpoint::erased_of\\(\\^\\^[A-Za-z]+\\) :.>.")

# The checkpoint door builds each checkpoint handle and does each step.
# Its opening member states the whole gate of the mint, and the class is
# final.  The checkpoint handle befriends the door alone.  A rollback
# rebuilds the plain handle through the rewind of fixy/session/Handle.h,
# and the fixtures of the rewind stand beside the handle factory.
fixy_neg_compile_test(neg_sess_checkpoint_door_states_the_gate
  "no matching function for call to .fixy::session::CheckpointDoor::open<Decide, Decide,"
  "!= fixy::session::CheckpointVerdict::Stuck")
fixy_neg_compile_test(neg_sess_checkpoint_door_derived_look_alike
  "cannot derive from .final. base"
  "CheckpointDoor")
fixy_neg_compile_test(neg_sess_checkpoint_handle_friend_specialized
  "is private within this context"
  "fixy::session::CheckpointHandle<Inner, Head, HeadLoop, Frame>::CheckpointHandle\\(Inner\\)")

# ── The event log and the recorder ────────────────────────────────────
#
# EventLog.h decodes bytes only through a check of every control byte,
# and Recording.h writes each step of a plain, crash-watched or
# checkpoint session.  The test corrupts records one byte at a time.  The
# recorder outside a crash transport and a checkpoint session is in a
# source file of its own.
fixy_test(test_session_recording test_session_recording.cpp test_session_recording_decorators.cpp)

# Replay.h drives a handle from the log of a recorded session.  A replay
# gives the recorded values, reads an image across the edge of a segment, and
# a step that diverges from the log ends the process with the place of its
# event.
fixy_test(test_session_replay test_session_replay.cpp)

# The mint of a replay takes a cursor of a log and a context.  The cursor
# reads a log that outlives it, a replay refuses a payload with no image, and
# a replayed handle refuses a crash-watched inner handle.
fixy_neg_compile_test(neg_sess_replay_mint_from_a_log
  "no matching function for call to .mint_replayed_session<fixy::session::Send<int, fixy::session::End> >"
  ".fixy::session::SessionEventLog. is not derived from .fixy::session::ReplayCursor<Hashing>.")
fixy_neg_compile_test(neg_sess_replay_mint_not_a_context
  "no matching function for call to .mint_replayed_session<fixy::session::Send<int, fixy::session::End> >\\(const int&"
  "requires  CtxFitsSession<Ctx, Proto, fixy::session::ReplayCursor<Hashing> >")
fixy_neg_compile_test(neg_sess_replay_cursor_of_a_temporary_log
  "use of deleted function .fixy::session::ReplayCursor<Hashing>::ReplayCursor\\(const fixy::session::SessionEventLog&&\\)"
  "\\[Replay_Log_Temporary\\] the log is a temporary")
fixy_neg_compile_test(neg_sess_replay_payload_has_no_image
  "use of deleted function .void fixy::session::Replayed<H>::send\\(T&&\\) &&"
  "\\[Replay_Payload_Has_No_Image\\] the payload has no byte image")
fixy_neg_compile_test(neg_sess_replay_crash_watched_inner
  "static assertion failed"
  "\\[Replay_Inner_Handle\\]: a replay drives a plain handle over a ReplayCursor")

# A log has one writer, and a second writer for it ends the process.  Two
# threads record into two logs, and the merge of the two logs gives the
# same sequence on each run.  The tsan preset runs the same test.
fixy_test(test_session_event_log_writers)
# The merge of 1, 8 and 224 logs by the loser tree gives the bits of a scan
# that takes the first least head for each event.
fixy_test(test_session_event_log_merge)
# The shared lanes of a session event: an accessor reads its lane only for a
# kind that has its reading, and a read for another kind ends the process.
fixy_test(test_session_event_lanes)

# HS14 for mint_recorded_session: a value that is no handle, a handle
# that already has a recorder, and a log that dies before the recorder
# does.
fixy_neg_compile_test(neg_sess_record_not_a_handle
  "no matching function for call to .mint_recorded_session"
  "required for the satisfaction of .RecordableHandle<H>. \\[with H = int\\]")

fixy_neg_compile_test(neg_sess_record_recorded_handle
  "no matching function for call to .mint_recorded_session"
  "the required type .typename fixy::session::detail::recording::wire_protocol<[A-Za-z_][A-Za-z0-9_]*>::type. is invalid")

# The recording door builds each recorder and does each step.  Its
# opening member states the whole gate of the mint, and the class is
# final.  The recorder befriends the door alone, so a specialization of
# the recorder reaches no inner handle of another.
fixy_neg_compile_test(neg_sess_record_door_states_the_gate
  "no matching function for call to .fixy::session::RecordingDoor::make<neg_sess_record_door_states_the_gate_types::NotAHandle>"
  "required for the satisfaction of .RecordableHandle<H>. \\[with H = neg_sess_record_door_states_the_gate_types::NotAHandle\\]")
fixy_neg_compile_test(neg_sess_record_door_derived_look_alike
  "cannot derive from .final. base"
  "RecordingDoor")
fixy_neg_compile_test(neg_sess_recorded_friend_specialized
  "is private within this context"
  "fixy::session::Recorded<fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>, neg_sess_recorded_friend_specialized_types::Wire")

fixy_neg_compile_test(neg_sess_record_temporary_log
  "use of deleted function .void fixy::session::mint_session_event_writer\\(foundation::core::Alloc, SessionEventLog&&\\)"
  "\\[Event_Log_Writer_From_Temporary_Log\\] the log is a temporary")

# A log has one writer, so no two recorders append to one log from two
# threads.  The recorder mint takes the writer, and a log alone gives no
# right to append.  The writer does not copy, and a const log mints none.  The
# mint of the writer takes the allocation capability for its appends.
fixy_neg_compile_test(neg_sess_event_writer_without_allocation
  "no matching function for call to .mint_session_event_writer\\(foundation::effects::cap::IO, fixy::session::SessionEventLog&\\)"
  "no known conversion for argument 1 from .foundation::effects::cap::IO. \\{aka .foundation::core::IO.\\} to .foundation::core::Alloc.")
fixy_neg_compile_test(neg_sess_record_log_without_writer
  "use of deleted function .void fixy::session::mint_recorded_session\\(H, SessionEventLog&, RoleTagId, RoleTagId\\)"
  "\\[Event_Log_Needs_Its_Writer\\] mint_recorded_session takes the one writer of a log")
fixy_neg_compile_test(neg_sess_event_writer_copied
  "use of deleted function .fixy::session::SessionEventWriter::SessionEventWriter\\(const fixy::session::SessionEventWriter&\\)"
  "a session event log has one writer, and a copy is a second")
fixy_neg_compile_test(neg_sess_event_writer_from_const_log
  "use of deleted function .void fixy::session::mint_session_event_writer\\(foundation::core::Alloc, const SessionEventLog&\\)"
  "\\[Event_Log_Writer_From_Const_Log\\] a const log is a view of the record")
fixy_neg_compile_test(neg_sess_persisted_writer_from_const_log
  "use of deleted function .void fixy::session::mint_persisted_session_event_writer\\(foundation::core::Alloc, const PersistedSessionEventLog&\\)"
  "\\[Event_Log_Writer_From_Const_Log\\] a const log is a view of the record")
fixy_neg_compile_test(neg_sess_persisted_writer_from_temporary_log
  "use of deleted function .void fixy::session::mint_persisted_session_event_writer\\(foundation::core::Alloc, PersistedSessionEventLog&&\\)"
  "\\[Event_Log_Writer_From_Temporary_Log\\] the log is a temporary")

# A temporary log gives no event.  A body of a frame door reaches a log, and
# keeps no View of events past its frame.
fixy_neg_compile_test(neg_sess_event_log_event_of_temporary
  "use of deleted function .void fixy::session::SessionEventLog::operator.* const &&"
  "an element of a temporary log dangles at the end of the full expression")
fixy_neg_compile_test(neg_sess_event_log_returned_events_of_local
  "neg_sess_event_log_returned_events_of_local\\.cpp:19:[0-9]+: error: this function gives back a borrow of the local log"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_locked_body_keeps_a_view_of_events
  "neg_locked_body_keeps_a_view_of_events\\.cpp:43:16: error: use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")

# An event exists only through a factory or the decoder, and a log does
# not copy its step counter.
fixy_neg_compile_test(neg_sess_event_forged
  "is private within this context"
  "fixy::session::SessionEvent::SessionEvent\\(fixy::session::SessionOp")

fixy_neg_compile_test(neg_sess_event_log_copied
  "use of deleted function .fixy::session::SessionEventLog::SessionEventLog\\(const fixy::session::SessionEventLog&\\)"
  "the step counter is the ordering identity of a session event log, and a copy would fork the counter")

# No byte route builds an event: the event is not trivially copyable, and the
# checked lifetime start refuses its seal, so the decoder is the one door.
fixy_neg_compile_test(neg_sess_event_forged_by_bit_cast
  "no matching function for call to .bit_cast<fixy::session::SessionEvent>"
  "is_trivially_copyable_v<_To>")
fixy_neg_compile_test(neg_sess_event_start_as_array
  "no matching function for call to .start_as_array<fixy::session::SessionEvent>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = fixy::session::SessionEvent.")

# A persistence event takes the place of a count that its store keeps, and
# a bare integer such as a clock reading is no place.
fixy_neg_compile_test(neg_sess_cipher_event_order_bare_integer
  "cannot convert .const uint64_t. \\{aka .const long unsigned int.\\} to .fixy::session::CipherEventOrder."
  "foundation::core::Id<fixy::session::CipherEventOrderTag, long unsigned int>")

# ── Crash and checkpoint attacks ──────────────────────────────────────

# The crash reporter is the one author of a cell's report.  No byte route
# builds one, a const cell mints none, and it does not copy.
fixy_neg_compile_test(neg_sess_crash_reporter_by_bit_cast
  "no matching function for call to .bit_cast<fixy::session::CrashReporter>"
  "is_trivially_copyable_v<_To>")
fixy_neg_compile_test(neg_sess_crash_reporter_by_start_lifetime_as
  "static assertion failed"
  "fixy::session::CrashReporter. is not an implicit-lifetime type")
fixy_neg_compile_test(neg_sess_crash_reporter_from_const_cell
  "use of deleted function .void fixy::session::mint_crash_reporter"
  "\\[Crash_Reporter_From_Const_Cell\\]")
fixy_neg_compile_test(neg_sess_crash_reporter_copied
  "use of deleted function .fixy::session::CrashReporter::CrashReporter\\(const fixy::session::CrashReporter&\\)"
  "a cell has one reporter, so a report has one author")
# The count of a crash report comes from the session of the endpoint.  A
# report takes no count, and the one writer of a cell is move-only and
# comes only from a cell that is not const.
fixy_neg_compile_test(neg_sess_crash_writer_from_const_cell
  "use of deleted function .void fixy::session::mint_crash_writer"
  "\\[Crash_Writer_From_Const_Cell\\]")
fixy_neg_compile_test(neg_sess_crash_writer_copied
  "use of deleted function .fixy::session::CrashWriter<Sender, Receiver>::CrashWriter\\(const fixy::session::CrashWriter<Sender, Receiver>&\\)"
  "one session counts into a cell, so the cell has one writer")
fixy_neg_compile_test(neg_sess_crash_report_with_count
  "no matching function for call to .fixy::session::CrashReporter::report"
  "report\\(fixy::session::CrashCause, fixy::session::MessageCount\\)")
#
# The priority order of fixy/session/Watch.h: the two ends of a channel
# state one priority, and a Resource states it with its own type.
fixy_neg_compile_test(neg_sess_channel_ends_disagree_on_priority
  "no matching function for call to .mint_test_channel"
  "session_priority\\(.*\\(\\^\\^ ResourceA\\) == session_priority\\(.*\\(\\^\\^ ResourceB\\)")
fixy_neg_compile_test(neg_sess_session_priority_untyped
  "fixy::session::diagnostic \\[Session_Priority_Type\\]"
  "declares session_priority with a type other than fixy::session::watch::priority"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_sess_send_write_waits_in_secret
  ": \\[Transport_Shape\\] a write either tries, as bool\\(Resource&, T&\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\)")
# The write of a linear payload takes it by move and gives it back while it
# has no room, and it is a class with a call operator.  A write of the shape
# of a copyable payload, a function and a pointer to a function are refused.
fixy_neg_compile_test(neg_sess_send_marker_write_by_reference
  ": \\[Transport_Shape\\] a trying write of a linear payload is a closure"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\)")
fixy_neg_compile_test(neg_sess_send_marker_write_only_reads
  ": \\[Transport_Shape\\] a trying write of a linear payload is a closure"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\)")
fixy_neg_compile_test(neg_sess_crash_marker_write_only_reads
  ": \\[Crash_Write_Must_Try\\] the write of a crash session is a trying write"
  "use of deleted function .void fixy::session::CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>::send\\(fixy::session::detail::sent_value_t<typename P::message_type>, Transport\\)")
fixy_neg_compile_test(neg_sess_token_send_write_by_reference
  ": \\[Transport_Shape\\] a trying write of a linear payload is a closure"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Transport\\)")
fixy_neg_compile_test(neg_sess_send_linear_write_is_a_function
  ": \\[Transport_Shape\\] a trying write of a linear payload is a closure"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(fixy::session::detail::sent_value_t<T>, Transport\\).*\\[with Transport = foundation::core::Option<.*\\(\\*\\)\\(")
fixy_neg_compile_test(neg_sess_recorded_linear_write_is_a_null_pointer
  ": \\[Transport_Shape\\] a trying write of a linear payload is a closure"
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::send\\(T, Transport\\).*Transport = foundation::core::Option<.*\\(\\*\\)\\(")
# A handle over a plain Resource is linear at each position that owes a
# message, so an Option of it is a linear sum that cannot end full.
fixy_neg_compile_test(neg_sess_handle_in_option_dropped
  "a linear sum can end with a payload that no consumer took"
  "keep_a_handle: held .foundation::core::Option<fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>, neg_sess_handle_in_option_dropped_types::Wire")
fixy_neg_compile_test(neg_sess_recv_read_waits_in_secret
  ": \\[Transport_Shape\\] a read either polls, as fixy::Option<T>\\(Resource&\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Transport\\)")
fixy_neg_compile_test(neg_sess_select_write_waits_in_secret
  ": \\[Transport_Shape\\] a write of a word either tries, as bool\\(Resource&, fixy::session::LabelWord\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches ...>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\)")
fixy_neg_compile_test(neg_sess_select_writes_a_raw_word
  ": \\[Transport_Shape\\] a write of a word either tries, as bool\\(Resource&, fixy::session::LabelWord\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches ...>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\)")
fixy_neg_compile_test(neg_sess_branch_read_waits_in_secret
  ": \\[Transport_Shape\\] a read of a word either polls, as fixy::Option<fixy::session::LabelWord>\\(Resource&\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches ...>, Resource, LoopCtx, Policy, PS>::branch\\(Transport, Handler\\)")
fixy_neg_compile_test(neg_sess_branch_indexed_read_waits_in_secret
  ": \\[Transport_Shape\\] a read of a word either polls, as fixy::Option<fixy::session::LabelWord>\\(Resource&\\)"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches ...>, Resource, LoopCtx, Policy, PS>::branch_indexed\\(Transport, Handler\\)")
#
# Legal code that tries to defeat the crash transport, the checkpoint
# session and the event log.  Each runtime attack runs in a child under
# a watchdog, and the attacks that succeed are pinned on a ledger that
# can only shrink.  The attacks are in several source files, by subject,
# so that no translation unit compiles all of them.
fixy_test(test_session_crash_attack test_session_crash_attack.cpp test_session_crash_attack_detection.cpp
  test_session_crash_attack_fabrication.cpp test_session_crash_attack_cells.cpp)

# ── Global types, projection and liveness ─────────────────────────────
#
# Global.h checks well-formedness and balanced+, Projection.h projects
# onto each role and checks association, and Liveness.h joins the chain
# (Pischke, Masters and Yoshida, arXiv 2505.17676 version 4).  The first
# test holds the paper's examples.  The second runs an explorer of the
# asynchronous context semantics against the paper's non-live contexts,
# the accepted types, the contexts each refusal prevents, generated
# global types and a grid of merges, and it pins the one attack that
# succeeds on purpose.  Its attacks are in several source files, by
# group, so that no translation unit compiles all of them.
fixy_test(test_session_global_types)
fixy_test(test_session_global_attack test_session_global_attack.cpp test_session_global_attack_hand.cpp
  test_session_global_attack_generated.cpp test_session_global_attack_three_roles_0.cpp
  test_session_global_attack_three_roles_1.cpp test_session_global_attack_four_roles_0.cpp
  test_session_global_attack_four_roles_1.cpp test_session_global_attack_two_roles_0.cpp test_session_global_attack_two_roles_1.cpp
  test_session_global_attack_two_roles_2.cpp test_session_global_attack_two_roles_3.cpp
  test_session_global_attack_two_roles_4.cpp test_session_global_attack_two_roles_5.cpp
  test_session_global_attack_two_roles_6.cpp test_session_global_attack_grid_0.cpp
  test_session_global_attack_grid_1.cpp test_session_global_attack_grid_2.cpp
  test_session_global_attack_grid_3.cpp test_session_global_attack_grid_4.cpp
  test_session_global_attack_grid_5.cpp test_session_global_attack_grid_6.cpp)

# ── Transition systems and operational correspondence ─────────────────
#
# Semantics.h gives the transition systems of global types and of
# configurations under crash-stop failures (Barwell, Hou, Yoshida and
# Zhou, LMCS 2025, Definitions 4.12 and 4.18).  The test checks each rule,
# and it checks operational correspondence on a corpus of global types.
# The checks are in several source files, by group, so that no
# translation unit compiles all of them.
fixy_test(test_session_semantics test_session_semantics.cpp test_session_semantics_global.cpp
  test_session_semantics_config.cpp test_session_semantics_corpus.cpp test_session_semantics_sender.cpp
  test_session_semantics_sender_tirore3.cpp)

# The rules that read the local type of one role are functions over
# reflections.  Each fixture specializes one old class template of a rule
# in a PROBE region.  It compiles on the tree before the functions, so its
# test fails there.  On this tree the old name names nothing.
fixy_neg_compile_test(neg_sess_role_actions_specialized
  ".role_actions. is not a class template"
  "neg_sess_role_actions_specialized\\.cpp:21:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_receipt_specialized
  ".receipt. is not a class template"
  "neg_sess_receipt_specialized\\.cpp:21:[0-9]+: error:")
fixy_neg_compile_test(neg_sess_detection_specialized
  ".detection. is not a class template"
  "neg_sess_detection_specialized\\.cpp:22:[0-9]+: error:")

# Two fixtures for each input predicate of the public aliases.  A state
# holds a well-formed global type and a set of crashed roles.
fixy_neg_compile_test(neg_sess_semantics_state_self_communication
  "template constraint failure for .template<class S, class Reliable>  requires \\(is_global_state_v<S>\\)"
  "the expression .is_global_state_v<S> .with S = fixy::session::global::State<fixy::session::global::Roles<>, fixy::session::global::Comm<neg_sess_semantics_state_self_communication_types::P, neg_sess_semantics_state_self_communication_types::P,")
fixy_neg_compile_test(neg_sess_semantics_state_crashed_twice
  "template constraint failure for .template<class S, class A, class Reliable>  requires \\(is_global_state_v<S>\\)"
  "the expression .is_global_state_v<S> .with S = fixy::session::global::State<fixy::session::global::Roles<neg_sess_semantics_state_crashed_twice_types::P, neg_sess_semantics_state_crashed_twice_types::P>,")

# A configuration holds local types that the rules read.
fixy_neg_compile_test(neg_sess_semantics_config_bare_payload
  "template constraint failure for .template<class Ctx, class Reliable>  requires \\(is_configuration_v<Ctx>\\)"
  "the expression .is_configuration_v<Ctx> .with Ctx = fixy::session::TypingContext<fixy::session::RoleState<neg_sess_semantics_config_bare_payload_types::P, fixy::session::OutQueue<>, fixy::session::Recv<int, fixy::session::End> > >.. evaluated to .false.")
fixy_neg_compile_test(neg_sess_semantics_config_unguarded_loop
  "template constraint failure for .template<class Ctx, class A, class Reliable>  requires \\(is_configuration_v<Ctx>\\)"
  "the expression .is_configuration_v<Ctx> .with Ctx = fixy::session::TypingContext<fixy::session::RoleState<neg_sess_semantics_config_unguarded_loop_types::P, fixy::session::OutQueue<>, fixy::session::Loop<fixy::session::Continue> > >.. evaluated to .false.")

# A step takes a label of Definition 4.9.
fixy_neg_compile_test(neg_sess_semantics_global_step_not_a_label
  "template constraint failure for .template<class S, class A, class Reliable>  requires"
  "the expression .is_transition_label_v<A> .with A = int.. evaluated to .false.")
fixy_neg_compile_test(neg_sess_semantics_config_step_not_a_label
  "template constraint failure for .template<class Ctx, class A, class Reliable>  requires"
  "the expression .is_transition_label_v<A> .with A = fixy::session::global::Actions<>.. evaluated to .false.")

# The reliability assumption is a ReliableSet or EveryRoleReliable.
fixy_neg_compile_test(neg_sess_semantics_global_reliability_malformed
  "template constraint failure for .template<class S, class Reliable>  requires"
  "the expression .is_reliability_v<Reliable> .with Reliable = fixy::session::global::Roles<neg_sess_semantics_global_reliability_malformed_types::P>.. evaluated to .false.")
fixy_neg_compile_test(neg_sess_semantics_config_reliability_malformed
  "template constraint failure for .template<class Ctx, class Reliable>  requires"
  "the expression .is_reliability_v<Reliable> .with Reliable = neg_sess_semantics_config_reliability_malformed_types::P.. evaluated to .false.")

# CrashAssociation.h relates a configuration to a state under crash-stop
# failures (Definition 4.19 of the crash-stop paper).  The test checks
# each clause, and it walks the corpus with crashes to check operational
# correspondence.
fixy_test(test_session_crash_association)

# Two fixtures for each fault of the gate.  Each fixture breaks one
# clause and keeps the clauses before it.
fixy_neg_compile_test(neg_sess_crash_assoc_malformed_context
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Malformed\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = fixy::session::TypingContext<fixy::session::RoleState<neg_sess_crash_assoc_malformed_context_types::P, fixy::session::OutQueue<>, fixy::session::Recv<int, fixy::session::End> > >")
fixy_neg_compile_test(neg_sess_crash_assoc_malformed_reliability
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Malformed\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = fixy::session::TypingContext<>; S = .*; Reliable = fixy::session::global::Roles<neg_sess_crash_assoc_malformed_reliability_types::P>\\]")
fixy_neg_compile_test(neg_sess_crash_assoc_reliable_role_crashed
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Not_Well_Annotated\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*; Reliable = fixy::session::ReliableSet<neg_sess_crash_assoc_reliable_role_crashed_types::P, neg_sess_crash_assoc_reliable_role_crashed_types::Q>\\]")
fixy_neg_compile_test(neg_sess_crash_assoc_annotation_not_crashed
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Not_Well_Annotated\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*; S = fixy::session::global::State<fixy::session::global::Roles<>, fixy::session::global::EnRouteChoice<fixy::session::global::Crashed<")
fixy_neg_compile_test(neg_sess_crash_assoc_not_balanced_plus
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Not_Balanced_Plus\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*; S = fixy::session::global::State<fixy::session::global::Roles<>, fixy::session::global::Comm<")
fixy_neg_compile_test(neg_sess_crash_assoc_loop_starves_a_role
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Not_Balanced_Plus\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = fixy::session::TypingContext<>; S = fixy::session::global::State<fixy::session::global::Roles<>, fixy::session::global::Rec<")
fixy_neg_compile_test(neg_sess_crash_assoc_stopped_but_live
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Crashed_Role_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*fixy::session::Stop.*; S = fixy::session::global::State<fixy::session::global::Roles<>,")
fixy_neg_compile_test(neg_sess_crash_assoc_crashed_but_running
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Crashed_Role_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*; S = fixy::session::global::State<fixy::session::global::Roles<neg_sess_crash_assoc_crashed_but_running_types::P>,")
fixy_neg_compile_test(neg_sess_crash_assoc_drops_crash_branch
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Live_Role_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*fixy::session::Recv<fixy::session::PeerMsg<neg_sess_crash_assoc_drops_crash_branch_types::P, neg_sess_crash_assoc_drops_crash_branch_types::M, int>, fixy::session::End> > >;")
fixy_neg_compile_test(neg_sess_crash_assoc_live_role_missing
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Live_Role_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = fixy::session::TypingContext<fixy::session::RoleState<neg_sess_crash_assoc_live_role_missing_types::P, fixy::session::OutQueue<>, [^;]*> >;")
fixy_neg_compile_test(neg_sess_crash_assoc_stray_role
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Unfinished_Role\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*fixy::session::RoleState<neg_sess_crash_assoc_stray_role_types::R,")
fixy_neg_compile_test(neg_sess_crash_assoc_role_after_end
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Unfinished_Role\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*; S = fixy::session::global::State<fixy::session::global::Roles<>, fixy::session::global::End>;")
fixy_neg_compile_test(neg_sess_crash_assoc_early_message
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Queue_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = fixy::session::TypingContext<fixy::session::RoleState<neg_sess_crash_assoc_early_message_types::P, fixy::session::OutQueue<fixy::session::Queued<")
fixy_neg_compile_test(neg_sess_crash_assoc_message_to_crashed
  "static assertion failed"
  "fixy::session::diagnostic \\[Crash_Association_Queue_Mismatch\\]"
  "ensure_crash_associated\\(\\) \\[with Ctx = .*fixy::session::Stop.*; S = fixy::session::global::State<fixy::session::global::Roles<neg_sess_crash_assoc_message_to_crashed_types::Q>,")

# Two fixtures for each gate.  Each refused type satisfies each earlier
# clause of its gate, so only the named clause can refuse it.
fixy_neg_compile_test(neg_sess_global_self_communication
  "static assertion failed"
  "fixy::session::diagnostic \\[Global_Self_Communication\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_duplicate_label
  "static assertion failed"
  "fixy::session::diagnostic \\[Global_Duplicate_Label\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_unbalanced_loop
  "static assertion failed"
  "fixy::session::diagnostic \\[Global_Not_Balanced\\]"
  "ensure_balanced_plus\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_en_route_under_loop
  "static assertion failed"
  "fixy::session::diagnostic \\[Global_EnRoute_Count_Undefined\\]"
  "ensure_balanced_plus\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_project_unbound_variable
  "template constraint failure for .template<class G, class R>"
  "is_global_well_formed_v<G>"
  "fixy::session::project_t")

fixy_neg_compile_test(neg_sess_project_not_a_global_type
  "template constraint failure for .template<class G, class R>"
  "is_global_well_formed_v<G>"
  "fixy::session::project_t")

fixy_neg_compile_test(neg_sess_project_merge_label_mismatch
  "static assertion failed"
  "fixy::session::diagnostic \\[Projection_Merge_Label_Set_Mismatch\\]"
  "ensure_projectable\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_project_merge_shape_mismatch
  "static assertion failed"
  "fixy::session::diagnostic \\[Projection_Merge_Shape_Mismatch\\]"
  "ensure_projectable\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_project_queue_differs
  "static assertion failed"
  "fixy::session::diagnostic \\[Projection_Queue_Differs_Across_Branches\\]"
  "ensure_projectable\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_assoc_missing_role
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Missing_Role\\]"
  "ensure_associated\\(\\) \\[with Ctx")

fixy_neg_compile_test(neg_sess_assoc_local_mismatch
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Local_Mismatch\\]"
  "ensure_associated\\(\\) \\[with Ctx")

fixy_neg_compile_test(neg_sess_assoc_not_balanced_plus
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Global_Not_Balanced_Plus\\]"
  "ensure_associated\\(\\) \\[with Ctx")

fixy_neg_compile_test(neg_sess_assoc_select_widened
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Local_Mismatch\\]"
  "PeerMsg<neg_sess_assoc_select_widened_types::Carol, neg_sess_assoc_select_widened_types::Stop, int>")

fixy_neg_compile_test(neg_sess_assoc_offer_narrowed
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Local_Mismatch\\]"
  "RoleState<neg_sess_assoc_offer_narrowed_types::Carol, OutQueue<>, Offer<Sender<neg_sess_assoc_offer_narrowed_types::Bob>, Recv<PeerMsg<neg_sess_assoc_offer_narrowed_types::Bob, neg_sess_assoc_offer_narrowed_types::Left, int>, End> > >")

fixy_neg_compile_test(neg_sess_assoc_untrusted_payload
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Local_Mismatch\\]"
  "Tagged<int, fixy::tags::source::FromUser>")

fixy_neg_compile_test(neg_sess_live_unbalanced
  "static assertion failed"
  "fixy::session::diagnostic \\[Global_Not_Balanced\\]"
  "Liveness\\.h:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_live_unprojectable
  "static assertion failed"
  "fixy::session::diagnostic \\[Projection_Merge_Shape_Mismatch\\]"
  "Liveness\\.h:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_live_extra_role
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Extra_Role_Not_Terminated\\]"
  "Liveness\\.h:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_live_queue_mismatch
  "static assertion failed"
  "fixy::session::diagnostic \\[Association_Queue_Mismatch\\]"
  "Liveness\\.h:[0-9]+:[0-9]+: +required from here")

# The door of the marked system of a context (fixy/session/ContextNet.h):
# two contexts whose waits make a cycle, two contexts outside the model of
# the check, and three contexts past the bound of a reading: one each for
# the roles, the actions and the channels.
fixy_neg_compile_test(neg_sess_context_net_crossed_sessions
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Not_Live\\]: liveness: a cycle of waits holds no token: P receives 'Q to P' step 0 <- Q sends 'Q to P' step 0 <- Q receives 'P to Q' step 0 <- P sends 'P to Q' step 0\\."
  "neg_sess_context_net_crossed_sessions\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_crossed_ring
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Not_Live\\]: liveness: a cycle of waits holds no token: P receives 'R to P' step 0 <- R sends 'R to P' step 0 <- R receives 'Q to R' step 0"
  "neg_sess_context_net_crossed_ring\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_queued_message
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Outside_Marked_Model\\]: context: the role 'P' holds a message in its queue\\."
  "neg_sess_context_net_queued_message\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_peer_outside
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Outside_Marked_Model\\]: context: the local type of the role 'P' names the peer 'R', which is no role of the context\\."
  "neg_sess_context_net_peer_outside\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_past_bound
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Outside_Marked_Model\\]: context: the context holds 33 roles, and the check reads at most 32 roles \\(role_bound\\)\\.  The first role past the bound is 'neg_sess_context_net_past_bound_types::Numbered<33>'\\."
  "neg_sess_context_net_past_bound\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_past_action_bound
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Outside_Marked_Model\\]: context: the context holds 261 actions, and the check reads at most 256 actions \\(action_bound\\)\\.  The first action past the bound is a step of the role 'neg_sess_context_net_past_action_bound_types::Numbered<29>'\\."
  "neg_sess_context_net_past_action_bound\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_context_net_past_channel_bound
  "static assertion failed"
  "fixy::session::diagnostic \\[Context_Outside_Marked_Model\\]: context: the context holds 81 channels, and the check reads at most 64 channels \\(channel_bound\\)\\.  The first channel past the bound goes from the role 'neg_sess_context_net_past_channel_bound_types::Numbered<8>'\\."
  "neg_sess_context_net_past_channel_bound\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_sess_strip_peers_two_peers
  "template constraint failure for .template<class Local>"
  "fixy::session::strip_peers_t"
  "local_peers_t<Local>::size\\) <= 1")

# The network model of a carrier (fixy/session/Network.h).  A mailbox
# refuses a receiver with two senders.  A bag refuses a choice, and two
# messages to one receiver with one label that no receive orders: two
# payload types, two senders, or a stream.  A carrier that states no
# network, or states it with another type, is refused.  A session mint
# refuses a local type that names two peers.
fixy_test(test_session_network)
fixy_neg_compile_test(neg_sess_network_mailbox_two_senders
  "fixy::session::diagnostic \\[Network_Mailbox_Receiver_Has_Two_Senders\\]"
  "the senders of one receiver share one FIFO queue")
fixy_neg_compile_test(neg_sess_network_mailbox_head_blocks
  "fixy::session::diagnostic \\[Network_Mailbox_Receiver_Has_Two_Senders\\]"
  "can reach the head while the receiver waits for the other sender")
fixy_neg_compile_test(neg_sess_network_mailbox_loop
  "fixy::session::diagnostic \\[Network_Mailbox_Receiver_Has_Two_Senders\\]"
  "Give each receiver one sender, or bind to a per-pair FIFO carrier")
fixy_neg_compile_test(neg_sess_network_bag_choice
  "fixy::session::diagnostic \\[Network_Bag_Choice\\]"
  "a later label of a choice can overtake an earlier one")
fixy_neg_compile_test(neg_sess_network_bag_repeated_label_two_payloads
  "fixy::session::diagnostic \\[Network_Bag_Repeated_Word\\]"
  "types::X\\(int\\) from [a-z_:]+::R0 to [a-z_:]+::R1 and the message [a-z_:]+::X\\(double\\) from [a-z_:]+::R0 to [a-z_:]+::R1 go to one receiver with one word")
fixy_neg_compile_test(neg_sess_network_bag_repeated_label_two_senders
  "fixy::session::diagnostic \\[Network_Bag_Repeated_Word\\]"
  "types::X\\(int\\) from [a-z_:]+::R0 to [a-z_:]+::R2 and the message [a-z_:]+::X\\(int\\) from [a-z_:]+::R1 to [a-z_:]+::R2 go to one receiver with one word")
fixy_neg_compile_test(neg_sess_network_bag_repeated_label_stream
  "fixy::session::diagnostic \\[Network_Bag_Repeated_Word\\]"
  "types::X\\(int\\) from [a-z_:]+::R0 to [a-z_:]+::R1 and the message [a-z_:]+::X\\(int\\) from [a-z_:]+::R0 to [a-z_:]+::R1 go to one receiver with one word")
fixy_neg_compile_test(neg_sess_network_carrier_undeclared
  "fixy::session::diagnostic \\[Carrier_Network_Undeclared\\]"
  "the carrier states no network model")
fixy_neg_compile_test(neg_sess_network_carrier_wrong_type
  "fixy::session::diagnostic \\[Session_Network_Type\\]"
  "declares session_network with a type other than fixy::session::Network")
fixy_neg_compile_test(neg_sess_network_crash_stop_on_mailbox
  "fixy::session::diagnostic \\[Network_Crash_Stop_Needs_Per_Pair_Fifo\\]"
  "a crash-stop protocol binds only to a per-pair FIFO carrier")
fixy_neg_compile_test(neg_sess_mint_local_names_two_peers
  "no matching function for call to .mint_session<ReceivesFromTwo>"
  "satisfaction of .NamesAtMostOnePeer<Proto>.")
fixy_neg_compile_test(neg_sess_with_session_local_names_two_peers
  "no matching function for call to .with_session"
  "satisfaction of .NamesAtMostOnePeer<Proto>.")

# A choice that puts no label on the wire needs a carrier that states the
# Local network, and a Local carrier refuses a protocol with a peer.  The
# crash transport enters a crash branch through recover, which refuses a
# label branch and a held permission.
fixy_neg_compile_test(neg_sess_select_no_label_on_a_channel
  "\\[Local_Choice_Needs_A_Local_Carrier\\] select<I>\\(no_label\\) puts no word on the wire"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches ...>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) && \\[with long unsigned int I = 1. Transport = fixy::session::no_label_t")
# A local choice whose loop body names a peer before the choice is refused
# through the session brand of the callback entry.
fixy_neg_compile_test(neg_sess_local_choice_peer_in_branded_loop_body
  "\\[Local_Choice_Needs_A_Local_Carrier\\] select<I>\\(no_label\\) puts no word on the wire"
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches ...>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) && \\[with long unsigned int I = 1. Transport = fixy::session::no_label_t")
# The admission of a local choice stops the build at a loop context of no
# known form, and does not count it as a loop with no peer.
fixy_neg_compile_test(neg_sess_local_choice_unknown_loop_context
  "call to non-.constexpr. function .void fixy::session::detail::a_loop_context_has_no_known_form\\(\\)."
  "required by the constraints of .template<class Resource, class Proto, class LoopCtx> concept fixy::session::AdmitsLocalChoice.")
# A loop frame holds a set or a brand, and a set only beside its Loop.  The
# reader of a loop context refuses a frame with no part and a frame with a
# set and no Loop, so each context has one spelling.
fixy_neg_compile_test(neg_sess_loop_frame_with_no_part
  "call to non-.constexpr. function .void fixy::session::detail::a_loop_context_has_no_known_form\\(\\)."
  "in .constexpr. expansion of .fixy::session::detail::frame_part_of\\(")
fixy_neg_compile_test(neg_sess_loop_frame_set_with_no_loop
  "call to non-.constexpr. function .void fixy::session::detail::a_loop_context_has_no_known_form\\(\\)."
  "in .constexpr. expansion of .fixy::session::detail::frame_part_of\\(")
# A loop context holds one brand at most, so a brand around a branded
# context is refused.
fixy_neg_compile_test(neg_sess_loop_frame_brand_in_a_brand
  "call to non-.constexpr. function .void fixy::session::detail::a_loop_context_has_no_known_form\\(\\)."
  "in .constexpr. expansion of .fixy::session::detail::loop_of_inner\\(")
fixy_neg_compile_test(neg_sess_network_local_two_roles
  "fixy::session::diagnostic \\[Network_Local_Has_A_Peer\\]"
  "the carrier states the Local network, so it has no peer")
fixy_neg_compile_test(neg_sess_recover_label_branch
  "no matching function for call to .fixy::session::HandleFactory::recover<0>"
  "I = 0. LoopCtx = void. PS = foundation::permissions::PermSet<>.. evaluated to .false.")
fixy_neg_compile_test(neg_sess_recover_permission_held
  "no matching function for call to .fixy::session::HandleFactory::recover<1>"
  "I = 1. LoopCtx = void. PS = foundation::permissions::PermSet<foundation::permissions::Permission<neg_sess_recover_permission_held_types::Region, .*evaluated to .false.")

fixy_neg_compile_test(neg_sess_strip_peers_not_a_local_type
  "invalid use of incomplete type .struct fixy::session::detail::proj::peer_walk<"
  "fixy::session::strip_peers_t")

# ── Crash-stop global types ───────────────────────────────────────────
#
# The crash label, the crash annotation, role removal, crash-stop
# projection and the liveness predicate of Theorem 4.31, on the examples
# of the crash-stop paper.  Each gate has fixtures for the faults it
# names.
fixy_test(test_session_global_crash)

fixy_neg_compile_test(neg_sess_global_crash_only_choice
  "fixy::session::diagnostic \\[Global_Crash_Only_Choice\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_crash_label_payload
  "fixy::session::diagnostic \\[Global_Crash_Label_Payload\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_crashed_sender_of_comm
  "fixy::session::diagnostic \\[Global_Misplaced_Crash_Annotation\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_live_role_sends_crash_label
  "fixy::session::diagnostic \\[Global_Misplaced_Crash_Annotation\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_unknown_chosen_label
  "fixy::session::diagnostic \\[Global_Unknown_Chosen_Label\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_global_unknown_chosen_label_crashed_sender
  "fixy::session::diagnostic \\[Global_Unknown_Chosen_Label\\]"
  "ensure_global_well_formed\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_projection_missing_crash_branch
  "fixy::session::diagnostic \\[Projection_Missing_Crash_Branch\\]"
  "expansion of .fixy::session::ensure_crash_projectable<")

fixy_neg_compile_test(neg_sess_projection_crash_branch_hidden_in_loop
  "fixy::session::diagnostic \\[Projection_Missing_Crash_Branch\\]"
  "expansion of .fixy::session::ensure_crash_live_by_construction<"
  "expansion of .fixy::session::ensure_crash_projectable<")

fixy_neg_compile_test(neg_sess_projection_crash_branch_from_reliable
  "fixy::session::diagnostic \\[Projection_Crash_Branch_From_Reliable_Sender\\]"
  "expansion of .fixy::session::ensure_crash_projectable<")

fixy_neg_compile_test(neg_sess_projection_crash_branch_in_crash_free_projection
  "fixy::session::diagnostic \\[Projection_Crash_Branch_From_Reliable_Sender\\]"
  "In instantiation of .consteval void fixy::session::ensure_projectable\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_projection_onto_crashed_role
  "fixy::session::diagnostic \\[Projection_Onto_Crashed_Role\\]"
  "expansion of .fixy::session::ensure_crash_projectable<")

fixy_neg_compile_test(neg_sess_projection_en_route_unreliable
  "fixy::session::diagnostic \\[Projection_EnRoute_From_Unreliable_Sender\\]"
  "expansion of .fixy::session::ensure_crash_projectable<")

fixy_neg_compile_test(neg_sess_crash_live_runtime_construct
  "fixy::session::diagnostic \\[Crash_Liveness_Runtime_Construct\\]"
  "ensure_crash_live_by_construction\\(\\) \\[with G")

fixy_neg_compile_test(neg_sess_crash_live_reliable_set_malformed
  "fixy::session::diagnostic \\[Projection_Reliable_Set_Malformed\\]"
  "expansion of .fixy::session::ensure_crash_live_by_construction<")

# ── Every gate predicate is armed ─────────────────────────────────────
#
# The walk in test_armed_roster.cpp reads every predicate the two layers
# declare, so the translation unit has to see every header they ship.
# The list is the glob, not a hand list: a header added to either layer
# joins the walk at the next configure.  A predicate with no armed cell
# and no ledger entry fails the build of that one test.
file(GLOB_RECURSE _armed_roster_headers CONFIGURE_DEPENDS
  RELATIVE ${CMAKE_SOURCE_DIR}/include
  ${CMAKE_SOURCE_DIR}/include/foundation/*.h
  ${CMAKE_SOURCE_DIR}/include/fixy/*.h)
list(SORT _armed_roster_headers)
set(_armed_roster_include_lines "")
foreach(_armed_roster_header IN LISTS _armed_roster_headers)
  string(APPEND _armed_roster_include_lines "#include <${_armed_roster_header}>\n")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/armed_roster/every_header.h
  CONTENT "#pragma once\n${_armed_roster_include_lines}")
fixy_test(test_armed_roster)
target_include_directories(test_armed_roster PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/armed_roster)

# No proof type is built without a constructor.  std::bit_cast and
# std::start_lifetime_as build an object with no constructor call, so a
# trivially copyable or implicit-lifetime proof type is forgeable.  The
# walk reads the same generated header as the armed roster.
fixy_test(test_forgeable_proofs)
target_include_directories(test_forgeable_proofs PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/armed_roster)

# The witness rows of utils/rule-table.txt, for the byte-route walk of
# test_forgeable_proofs and for the negative fixtures of the rows below.
# Reflection cannot list the specializations of a template, so the build
# writes the type of each row into witness_roster.h, with the header of each
# type.  `loop derive witness-fixtures --write` writes the manifest
# neg/witness-fixtures.json from the rows, and a change of the manifest runs
# the configure step again.
set(_witness_manifest ${CMAKE_CURRENT_SOURCE_DIR}/neg/witness-fixtures.json)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_witness_manifest})
file(READ ${_witness_manifest} _witness_json)
string(JSON _witness_roster_count ERROR_VARIABLE _witness_error LENGTH "${_witness_json}" roster)
if(_witness_error OR _witness_roster_count EQUAL 0)
  message(FATAL_ERROR "${_witness_manifest}: the manifest gives no roster (${_witness_error}).  "
    "Run python3 utils/bin/loop derive witness-fixtures --write.")
endif()
# Set OUT to the text of each record of the array MEMBER of the manifest, in
# the sequence of the array.  string(JSON) parses its whole text on each
# call, so a loop reads the values from the text of one record and not from
# the manifest.  The pattern is a brace, texts in quotes, and a brace, so a
# brace in a text, as in GateLevel{1}, ends no record.  An unbalanced bracket
# in a text joins two elements of a CMake list.  The count of the records is
# then different, and the configure stops.
function(_crucible_witness_records out member)
  string(JSON _count LENGTH "${_witness_json}" ${member})
  string(JSON _array GET "${_witness_json}" ${member})
  string(REGEX MATCHALL [=[{[^{}"]*("[^"\\]*(\\.[^"\\]*)*"[^{}"]*)*}]=] _records "${_array}")
  list(LENGTH _records _found)
  if(NOT _found EQUAL _count)
    message(FATAL_ERROR "${_witness_manifest}: ${member} has ${_count} records, and the search finds ${_found}.  "
      "Balance the brackets in each text of a witness row.")
  endif()
  set(${out} "${_records}" PARENT_SCOPE)
endfunction()
set(_witness_roster_types "")
set(_witness_roster_separator "")
set(_witness_roster_headers "")
_crucible_witness_records(_witness_roster_records roster)
foreach(_witness_roster_record IN LISTS _witness_roster_records)
  string(JSON _witness_roster_type GET "${_witness_roster_record}" type)
  string(JSON _witness_roster_header GET "${_witness_roster_record}" header)
  string(APPEND _witness_roster_types "${_witness_roster_separator}    ^^${_witness_roster_type}")
  set(_witness_roster_separator ",\n")
  list(APPEND _witness_roster_headers "${_witness_roster_header}")
endforeach()
list(REMOVE_DUPLICATES _witness_roster_headers)
list(SORT _witness_roster_headers)
set(_witness_roster_include_lines "")
foreach(_witness_roster_header IN LISTS _witness_roster_headers)
  string(APPEND _witness_roster_include_lines "#include <${_witness_roster_header}>\n")
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/armed_roster/witness_roster.h
  CONTENT "#pragma once\n${_witness_roster_include_lines}\n#include <foundation/core/Array.h>\n\n#include <meta>\n\n// The brand and the tags of arenas that a witness row spells.  The owner\n// holds the one member arena of its member tag.\nnamespace forge {\nstruct brand {};\nstruct [[= ::foundation::brand::arena_family_brand{}]] arena final {};\nstruct owner {\n    struct [[= ::foundation::brand::arena_member_brand{}]] arena final {\n        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {\n            return ::foundation::core::ByteCount{64};\n        }\n    };\n    ::foundation::core::BumpArena<arena> member =\n        ::foundation::core::mint_bump_arena<arena>(::foundation::core::ByteCount{64});\n};\n}  // namespace forge\n\nnamespace witness_roster {\n\n// The roster as one FixedArray, with each type at the position of its row in\n// the manifest.  The list constructor of a FixedArray takes 256 elements at\n// most, so a cursor of the run of the build door writes each type into a full\n// array.\ntemplate <std::meta::info... Listed>\n[[nodiscard]] consteval ::foundation::core::FixedArray<std::meta::info, sizeof...(Listed)> list_roster() noexcept {\n    return ::foundation::core::build_fixed_array<std::meta::info, sizeof...(Listed)>([](auto run) noexcept {\n        auto cursor = run.begin();\n        ((*cursor = Listed, ++cursor), ...);\n    });\n}\n\ninline constexpr auto types = list_roster<\n${_witness_roster_types}>();\n\n}  // namespace witness_roster\n")

# Attacks on ownership transfer that use the discipline correctly.  The
# threaded half runs under a watchdog, and it is the half that means
# anything under the tsan preset.
fixy_test(test_session_ownership_attacks)

# A user specialization of each view, gate and cache cell of the payload
# walk changes no verdict of the session layer.
fixy_test(test_session_payload_seal)

# A hold used after a move, a hold dropped with a loan open, and a hold that
# ends its loan with the release of another hold of its site each abort with a
# named diagnostic.  Each attack runs in a child process through expect_dies,
# and each test passes only on its diagnostic.
fixy_test(test_session_hold_consumed_aborts)
fixy_test(test_session_hold_open_loan_aborts)
fixy_test(test_session_hold_loan_of_another_run_aborts)
# A hold keeps the brand of each token, so a token leaves the hold with the
# brand of its root, and a singleton root leaves as the same root.
fixy_test(test_session_hold_keeps_the_brand)
# A marker moves the token of the brand that it names, so a protocol that
# names another brand of the tag of the token of a session does not close.
fixy_neg_compile_test(neg_sess_send_marker_of_another_brand
  "no matching function for call to .mint_permissioned_session<fixy::session::Send<fixy::session::Transferable<int, neg_sess_send_marker_of_another_brand_types::Region, neg_sess_send_marker_of_another_brand_types::OtherRootBrand>"
  "required for the satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens \\.\\.\\.> >.")
# A held set names a token form for each region, so a bare tag in a held
# set stops the build.
fixy_neg_compile_test(neg_sess_held_set_of_a_bare_tag
  "PermissionImbalance.: an element of a held permission set is no token form"
  "A bare tag names a region and no brand"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")

# An accept after a move, a delegation with a consumed hold, and an
# assignment over a live delegated endpoint each abort with a named
# diagnostic, in a child process.
fixy_test(test_session_delegation_aborts)

# An assignment over a live Released would drop the read loan of the target,
# so the move assignment of the marker is deleted.
fixy_neg_compile_test(neg_session_released_assigned_over_live
  "use of deleted function .fixy::session::Released<T, Tag, Brand>& fixy::session::Released<T, Tag, Brand>::operator=\\(fixy::session::Released<T, Tag, Brand>&&\\)"
  "Released carries one read loan back, and an assignment would drop the loan of the target")

# The payload walk refuses a token laundered through a pair, behind a
# pointer or inside a std::optional, and a payload behind type erasure.
fixy_neg_compile_test(neg_session_payload_token_behind_pointer
  "Payload_Refused.: the payload cannot travel on a session channel"
  "reaches a permission token through a pointer or a reference")
fixy_neg_compile_test(neg_session_payload_token_in_optional
  "Payload_Refused.: the payload cannot travel on a session channel"
  "holds a permission token in a union, a std::optional or a std::variant")
fixy_neg_compile_test(neg_session_payload_type_erased
  "Payload_Refused.: the payload cannot travel on a session channel"
  "holds a type-erasure family")
# The refusal compares the name of the class.  Each unit includes <functional>
# itself, and the walk finds the class by its own name, behind an alias of the
# user and in a member of a class of the user.
fixy_neg_compile_test(neg_session_payload_function_by_name
  "Payload_Refused.: .* because it holds a type-erasure family\\..* The refused type: std::function<void\\(\\)>"
  "payload_perm_delta<std::function<void\\(\\)> >")
fixy_neg_compile_test(neg_session_payload_function_by_alias
  "Payload_Refused.: .* because it holds a type-erasure family\\..* The refused type: std::move_only_function<void\\(\\)>"
  "payload_perm_delta<std::move_only_function<void\\(\\)> >")
fixy_neg_compile_test(neg_session_payload_function_as_member
  "Payload_Refused.: .* because it holds a type-erasure family\\..* The refused type: std::move_only_function<void\\(\\)>"
  "payload_perm_delta<.anonymous.::Job>")
fixy_neg_compile_test(neg_session_payload_token_in_boxed_pointee
  "Payload_Refused.: the payload cannot travel on a session channel, because it reaches a permission token through a pointer or a reference"
  "payload_perm_delta<std::unique_ptr<.anonymous.::Box<int> > >")
fixy_neg_compile_test(neg_session_payload_declared_template_behind_pointer
  "Payload_Refused.: the payload cannot travel on a session channel, because it reaches a class or a template that is only declared"
  "In instantiation of .struct fixy::session::detail::payload_readable_gate<.anonymous.::OpaqueFrame<int>\\*>.")

# An endpoint travels only as a DelegatedSession held by value.  A bare
# endpoint and a hand-off behind a pointer are refused in every session,
# and a plain mint refuses a protocol that carries a bare handle.
fixy_neg_compile_test(neg_sess_payload_bare_endpoint
  "Payload_Refused.: the payload cannot travel on a session channel, because it holds, points at or names a session endpoint outside DelegatedSession"
  "payload_perm_delta<neg_sess_payload_bare_endpoint_types::Envelope>")
fixy_neg_compile_test(neg_sess_payload_bare_endpoint_mint
  "no matching function for call to .mint_session<neg_sess_payload_bare_endpoint_mint_types::Carrier"
  "required for the satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens \\.\\.\\.> >. .with Proto = fixy::session::Send<fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::Continue>.*. Tokens = \\{\\}.")
# A class that states that it is data admits only a pointer that the walk
# cannot read.  A token and an endpoint below it keep their rules.
fixy_neg_compile_test(neg_sess_payload_stated_data_token
  "no matching function for call to .mint_session<neg_sess_payload_stated_data_token_types::Carrier>"
  "required for the satisfaction of .PermissionFlowCloses<Proto, foundation::permissions::PermSet<Tokens \\.\\.\\.> >. .with Proto = fixy::session::Send<neg_sess_payload_stated_data_token_types::StatedBox, fixy::session::End>. Tokens = \\{\\}.")
fixy_neg_compile_test(neg_sess_payload_stated_data_endpoint
  "Payload_Refused.: the payload cannot travel on a session channel, because it holds, points at or names a session endpoint outside DelegatedSession"
  "payload_perm_delta<neg_sess_payload_stated_data_endpoint_types::StatedBox>")
# Each verdict of the payload walk is a concept, so a user specialization
# of one no longer compiles.  Each of these specializations compiled while
# the verdict was a variable template, and it flipped a send, a receive,
# a close, a delegation or a classification.
fixy_neg_compile_test(neg_sess_seal_is_permission_classified
  "template-id .is_permission_classified_v<neg_sess_seal_is_permission_classified_types::Evil>. used as a declarator"
  "too many template headers for .fixy::session::is_permission_classified_v.")
fixy_neg_compile_test(neg_sess_seal_is_plain_payload
  "template-id .is_plain_payload_v<fixy::session::Transferable<int, neg_sess_seal_is_plain_payload_types::Region, neg_sess_seal_is_plain_payload_types::RegionBrand> >. used as a declarator"
  "too many template headers for .fixy::session::is_plain_payload_v.")
fixy_neg_compile_test(neg_sess_seal_payload_conveys_delegation
  "template-id .payload_conveys_delegation_v<fixy::session::DelegatedSession<fixy::session::End, neg_sess_seal_payload_conveys_delegation_types::Wire"
  "too many template headers for .fixy::session::payload_conveys_delegation_v.")
fixy_neg_compile_test(neg_sess_seal_delegates_to_own_peer
  "template-id .delegates_to_own_peer_v<fixy::session::Send<fixy::session::PeerMsg<neg_sess_seal_delegates_to_own_peer_types::Bob"
  "too many template headers for .fixy::session::delegates_to_own_peer_v.")
fixy_neg_compile_test(neg_sess_seal_perm_set_has_open_loan
  "template-id .perm_set_has_open_loan_v<foundation::permissions::PermSet<fixy::session::LentOut<neg_sess_seal_perm_set_has_open_loan_types::Region, neg_sess_seal_perm_set_has_open_loan_types::RegionBrand> > >. used as a declarator"
  "too many template headers for .fixy::session::perm_set_has_open_loan_v.")
fixy_neg_compile_test(neg_sess_seal_plain_tag
  "template-id .PlainTag<fixy::session::LentOut<neg_sess_seal_plain_tag_types::Region, neg_sess_seal_plain_tag_types::RegionBrand> >. used as a declarator"
  "too many template headers for .fixy::session::detail::PlainTag.")
fixy_neg_compile_test(neg_sess_seal_handle_admits_send
  "template-id .handle_admits_send_v<foundation::permissions::PermSet<>, fixy::session::Transferable<int, neg_sess_seal_handle_admits_send_types::Region, neg_sess_seal_handle_admits_send_types::RegionBrand> >. used as a declarator"
  "too many template headers for .fixy::session::detail::handle_admits_send_v.")
fixy_neg_compile_test(neg_sess_seal_handle_admits_recv
  "template-id .handle_admits_recv_v<foundation::permissions::PermSet<foundation::permissions::Permission<neg_sess_seal_handle_admits_recv_types::Region, neg_sess_seal_handle_admits_recv_types::RegionBrand> >, fixy::session::Transferable<int, neg_sess_seal_handle_admits_recv_types::Region, neg_sess_seal_handle_admits_recv_types::RegionBrand"
  "too many template headers for .fixy::session::detail::handle_admits_recv_v.")
fixy_neg_compile_test(neg_sess_seal_perm_set_admits_close
  "template-id .perm_set_admits_close_v<foundation::permissions::PermSet<fixy::session::LentOut<neg_sess_seal_perm_set_admits_close_types::Region, neg_sess_seal_perm_set_admits_close_types::RegionBrand> > >. used as a declarator"
  "too many template headers for .fixy::session::detail::perm_set_admits_close_v.")
fixy_neg_compile_test(neg_sess_payload_hand_off_behind_pointer
  "Payload_Refused.: the payload cannot travel on a session channel, because it reaches a DelegatedSession through a pointer"
  "The refused type: fixy::session::DelegatedSession<fixy::session::End, neg_sess_payload_hand_off_behind_pointer_types::Wire")

# A token reaches a hold once: never by name, and never twice by tag.
fixy_neg_compile_test(neg_session_hold_lvalue_token
  "use of deleted function .foundation::permissions::Permission<Tag, Brand>::Permission\\(const foundation::permissions::Permission<Tag, Brand>&\\)"
  "Permission<Tag>: linear")
fixy_neg_compile_test(neg_session_hold_duplicate_tag
  "no matching function for call to .mint_permission_hold\\("
  "tags_are_distinct\\(std::initializer_list<std::meta::info>\\)\\(\\{\\^\\^ Tags \\.\\.\\.\\}\\) .with Tags = .<unnamed>::Region, <unnamed>::Region.*evaluated to .false")

# A hold and the loan markers befriend only HoldFactory, which the header
# defines and which is not a template.  A specialization of PermHold reads
# neither the tokens of a hold nor the loan of a marker, and a second
# definition of the factory is a redefinition.
fixy_neg_compile_test(neg_sess_hold_friend_specialized
  "is private within this context"
  "fixy::session::PermHold<foundation::permissions::PermSet<foundation::permissions::Permission<neg_sess_hold_friend_specialized_types::Region, neg_sess_hold_friend_specialized_types::RegionBrand> > >::slots_")
fixy_neg_compile_test(neg_sess_hold_loan_by_specialization
  "is private within this context"
  "fixy::session::Borrowed<int, neg_sess_hold_loan_by_specialization_types::Region, neg_sess_hold_loan_by_specialization_types::RegionBrand>::loan_")
fixy_neg_compile_test(neg_sess_hold_factory_redefined
  "redefinition of .class fixy::session::HoldFactory."
  "previous definition of .class fixy::session::HoldFactory.")

# A read loan carries a read proof of its own region, and a hold lends
# only a region it holds.
fixy_neg_compile_test(neg_session_borrowed_without_proof
  "no matching function for call to .fixy::session::Borrowed<int, .anonymous.::Region, .anonymous.::RegionBrand>::Borrowed\\("
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_session_borrowed_proof_of_another_region
  "no matching function for call to .fixy::session::Borrowed<int, neg_session_borrowed_proof_of_another_region_types::Region, "
  "no known conversion for argument 2 from .std::remove_reference<foundation::permissions::ReadLoan<neg_session_borrowed_proof_of_another_region_types::Other, ")
fixy_neg_compile_test(neg_session_hold_lend_without_token
  "no matching function for call to .fixy::session::PermHold<foundation::permissions::PermSet<foundation::permissions::Permission<.anonymous.::Other, "
  "the expression .holds_token_of\\(.*\\)\\(\\^\\^ Set, \\^\\^ Tag\\) .with Set = foundation::permissions::PermSet<foundation::permissions::Permission<<unnamed>::Other, .*Tag = <unnamed>::Region.*evaluated to .false.")

# A read through a reader or a hold that stays named.  read consumes the
# object for the call and hands it back, so a body cannot end the share
# or spend the hold through a capture while the view lives.
fixy_neg_compile_test(neg_session_shared_reader_read_by_name
  "passing .fixy::session::SharedReader<.anonymous.::Region.* as .this. argument discards qualifiers"
  "candidate 1: .auto fixy::session::SharedReader<Tag, Brand>::read\\(Body&&\\) &&")
fixy_neg_compile_test(neg_session_hold_read_by_name
  "as .this. argument discards qualifiers"
  "candidate 1: .constexpr auto fixy::session::PermHold<foundation::permissions::PermSet<Tags \\.\\.\\.> >::read\\(Body&&\\) &&")
# A body of a read through a hold holds a linear value by value.  The read
# calls the body, and a call is no consume, so the read refuses the body.
fixy_neg_compile_test(neg_session_hold_read_linear_capture
  "use of deleted function .void fixy::session::PermHold<foundation::permissions::PermSet<Tags \\.\\.\\.> >::read\\(Body&&\\) &&"
  "the body holds a linear value by value, and the door calls it with no consume")

# A read of a region the hold does not borrow.  read is gated by the set.
fixy_neg_compile_test(neg_session_hold_read_without_borrow
  "no matching function for call to .fixy::session::PermHold<foundation::permissions::PermSet<foundation::permissions::Permission<.anonymous.::Region, "
  "holds_loan_of\\(.*\\)\\(\\^\\^ foundation::permissions::Set, \\^\\^ Tag\\) .*evaluated to .false.")

# A release with no loan.  The release carries the loan back, and the
# lender gets its token only with that loan.
fixy_neg_compile_test(neg_session_released_without_loan
  "no matching function for call to .fixy::session::Released<int, .anonymous.::Region, .anonymous.::RegionBrand>::Released\\("
  "candidate expects 2 arguments, 1 provided")

# A borrow of the payload of a temporary marker.  The reference would
# dangle at the end of the full expression, so peek() of an rvalue is deleted.
fixy_neg_compile_test(neg_session_marker_peek_of_temporary
  "use of deleted function .const T& fixy::session::Transferable<T, Tag, Brand>::peek\\(\\) const &&"
  "a reference into a temporary marker dangles at the end of the full expression")

# A classified value travels only in DeclassifyOnSend under an admitted
# policy, and a constant-time value only in CTPayload, which has no ==.
fixy_neg_compile_test(neg_session_payload_secret_bare
  "Payload_Refused.: the payload cannot travel on a session channel"
  "holds a fixy::Secret outside DeclassifyOnSend")
fixy_neg_compile_test(neg_session_payload_secret_in_optional
  "Payload_Refused.: the payload cannot travel on a session channel"
  "holds a fixy::Secret outside DeclassifyOnSend")
fixy_neg_compile_test(neg_session_payload_constant_time_bare
  "Payload_Refused.: the payload cannot travel on a session channel"
  "holds a constant-time value outside CTPayload")
fixy_neg_compile_test(neg_session_ctpayload_equality
  "use of deleted function .bool fixy::session::CTPayload<T>::operator==\\(const fixy::session::CTPayload<T>&\\) const"
  "a CTPayload compares only through fixy::session::eq")
# The bytes of a constant-time carrier are private to fixy::session::eq,
# and the carrier builds its value in its place from a call, so no caller
# copies the bytes past the zeroize and no parameter holds a copy.
fixy_neg_compile_test(neg_session_ctpayload_bytes_outside_eq
  "neg_session_ctpayload_bytes_outside_eq\\.cpp:20:[0-9]+: error: .foundation::core::View<const std::byte, sizeof \\(T\\)> fixy::session::CTPayload<T>::bytes\\(\\) const &.*is private within this context"
  "fixy/session/Classified\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_session_ctpayload_value_by_copy
  "neg_session_ctpayload_value_by_copy\\.cpp:19:[0-9]+: error: use of deleted function .fixy::session::CTPayload<T>::CTPayload\\(const T&\\)"
  "build the value of a CTPayload in its place from a call")
# A call that builds the value of a CTPayload and holds a token by value
# meets the linear twin of the constructor.
fixy_neg_compile_test(neg_session_ctpayload_call_holds_a_linear_value
  "use of deleted function .fixy::session::CTPayload<T>::CTPayload\\(Make&&\\) \\[with Make = main\\(\\)::<lambda\\(\\)>. T = .anonymous.::AuthTag\\]."
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_session_declassify_unadmitted_policy
  "template constraint failure for .template<class T, class Policy>  requires  PayloadDeclassification<Policy> class fixy::session::DeclassifyOnSend"
  "required for the satisfaction of .AdmittedDeclassification<Policy>. .with Policy = <unnamed>::UnadmittedPolicy")

# ── The lock-free rings ───────────────────────────────────────────────
#
# The threaded half of this test is what checks the ordering claim, so
# it is the half that means anything under the tsan preset.  The never-full
# round starts 64 producer threads and a consumer thread, and each one runs
# without a stop until its round ends.  The round finds a stale head only
# when many producers operate at the same time.  PROCESSORS gives that count
# to CTest, so CTest starts no other test on those processors.
fixy_test(test_concurrent_rings)
set_tests_properties(test_concurrent_rings PROPERTIES PROCESSORS 64)

# Each ring with each kind of item of test/foundation/ring_items.h, on one thread.  Each ring
# has a unit of its own, so an edit of one ring compiles one of them.
fixy_test(test_ring_items_spsc)
fixy_test(test_ring_items_stream)
fixy_test(test_ring_items_wire)
fixy_test(test_ring_items_mpsc)
fixy_test(test_ring_items_mpmc)
fixy_test(test_ring_items_lane)
fixy_test(test_ring_items_merge)

# The wire of turns runs two threads, each on a spin of its own.
fixy_test(test_turn_wire)
set_tests_properties(test_turn_wire PROPERTIES PROCESSORS 2)

# The ring over lines of items: walks on one thread with the count in the line and in a line of
# its own, a full ring, two threads that hand items and roles to each other, and two threads
# around the tail of a consumer that stores into the lines that it read.
fixy_test(test_stream_ring)
fixy_test(test_stream_ring_wide_items)
fixy_test(test_stream_ring_full)
fixy_test(test_stream_ring_threads)
fixy_test(test_stream_ring_takes)
set_tests_properties(test_stream_ring_threads test_stream_ring_takes PROPERTIES PROCESSORS 2)

# The MPMC ring runs up to ten threads at a time, each on a spin of its own.
fixy_test(test_concurrent_mpmc_ring)
set_tests_properties(test_concurrent_mpmc_ring PROPERTIES PROCESSORS 10)

# The merge ring runs up to 64 producers and the consumer, each on a spin of
# its own.
fixy_test(test_merge_ring)
set_tests_properties(test_merge_ring PROPERTIES PROCESSORS 64)
# The same ring with the count of its lanes from the constructor.
fixy_test(test_merge_lane_block)
# The pauses of the consumer of one lane in a stream.
fixy_test(test_merge_rest)

# The merge channel, whose producers each close directly after their last push.  Its
# largest race has 64 producers beside the consumer.
fixy_test(test_merge_channel)
set_tests_properties(test_merge_channel PROPERTIES PROCESSORS 65)

# The merge channel of Boxes, with up to 16 producers beside the consumer.
fixy_test(test_merge_box_channel)
set_tests_properties(test_merge_box_channel PROPERTIES PROCESSORS 17)

# The broadcast ring with a producer and up to 15 consumers, each on a spin of its own.
fixy_test(test_broadcast_ring)
set_tests_properties(test_broadcast_ring PROPERTIES PROCESSORS 16)

# The broadcast channel with the producer and up to 15 consumers.
fixy_test(test_broadcast_channel)
set_tests_properties(test_broadcast_channel PROPERTIES PROCESSORS 16)

# The loop of chunks between a writer and a reader.
fixy_test(test_chunk_loop)
set_tests_properties(test_chunk_loop PROPERTIES PROCESSORS 2)
# A content past the address space of its child goes through the loop.
fixy_test(test_chunk_loop_memory)
set_tests_properties(test_chunk_loop_memory PROPERTIES PROCESSORS 2)
# A close of each side at each point, and items whose size divides neither a chunk nor a View.
fixy_test(test_chunk_loop_closes)
set_tests_properties(test_chunk_loop_closes PROPERTIES PROCESSORS 2)
# A run of one item, which an optimized build must compile.
fixy_test(test_chunk_loop_short_run)

# The farm of a broadcast channel and a merge channel, with up to 15 workers.
fixy_test(test_channel_farm)
set_tests_properties(test_channel_farm PROPERTIES PROCESSORS 16)

# Each end of a broadcast channel and of a merge channel, lost while the other side sleeps.
fixy_test(test_lost_ends)
set_tests_properties(test_lost_ends PROPERTIES PROCESSORS 2)

# The parked merge channel with 64 producers of 10^6 items each, and the
# consumer, in four races of a quarter of the items.  Only the tsan preset
# builds it: there, a missing order of a lane, a wake or the ends of the
# producers is a race that ThreadSanitizer reports.  The other presets run the
# smaller races of test_merge_channel and test_parked_merge_channel.
if(CRUCIBLE_TSAN)
  fixy_parted_test(test_merge_channel_race 4)
  set_tests_properties(test_merge_channel_race_0 test_merge_channel_race_1 test_merge_channel_race_2
    test_merge_channel_race_3 PROPERTIES PROCESSORS 65)
endif()

# A pop of the MPMC ring is a merge, so it takes the tag of Nondet.  The ring
# takes a power of two of at most 2^32 cells.
fixy_neg_compile_test(neg_mpmc_ring_pop_without_nondet_tag
  "no matching function for call to .fixy::concurrent::MpmcRing<int, 8>::try_pop\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_mpmc_ring_capacity_not_power_of_two
  "static assertion failed: fixy::concurrent::MpmcRing<T, Capacity>: Capacity must be a power of two"
  "In instantiation of .class fixy::concurrent::MpmcRing<int, 12>."
  "static assertion failed: fixy::concurrent::SequenceCells<T, Capacity>: Capacity must be a power of two")
fixy_neg_compile_test(neg_mpmc_ring_capacity_past_the_step_bound
  "template constraint failure for .template<class T, long unsigned int Capacity, fixy::concurrent::CellSpacing Spacing>  requires \\(RingValue<T>\\) && \\(WideStepBound<Capacity>\\) class fixy::concurrent::MpmcRing."
  "constraints not satisfied")

# The two barriers and the count latch, and then the phaser, each with its planted
# defects.  The runs of slot_rig.h start up to 25 threads, which spin or park.
fixy_test(test_concurrent_barrier)
fixy_test(test_concurrent_phaser)
set_tests_properties(test_concurrent_barrier test_concurrent_phaser PROPERTIES PROCESSORS 25)
# The completion of a request that runs outside: a thread takes the role of the outside.
fixy_test(test_completion)
set_tests_properties(test_completion PROPERTIES PROCESSORS 2)
# The requests of a ring of io_uring, with files in a scratch directory.  The children of the second test
# run with a filter that refuses a call of the ring, as a container does.
fixy_test(test_ring_requests)
fixy_test(test_ring_requests_refused)
set_tests_properties(test_ring_requests PROPERTIES PROCESSORS 2)
# test_slot_right_last_touch ends a count latch while the thread of its last arrival still runs, a
# phaser while the thread of a party that left still runs, and the cell of a request while the
# thread of its filler still runs.  With an argument, that thread also
# reads the object after its end, and ThreadSanitizer must report it.  A build with no
# ThreadSanitizer skips that run.
fixy_test(test_slot_right_last_touch)
crucible_part_test(test_slot_right_last_touch_planted_read test_slot_right_last_touch planted_read)
set_tests_properties(test_slot_right_last_touch test_slot_right_last_touch_planted_read PROPERTIES
                     LABELS "fixy" PROCESSORS 2)
set_property(TEST test_slot_right_last_touch_planted_read PROPERTY SKIP_RETURN_CODE 77)

# Two threads copy into one block with no order through the memmove of the
# base.  ThreadSanitizer reports the race with its first frame in the form
# of the base, and not in the interceptor of libtsan.  So the hidden symbol of
# the base wins over the interceptor, and TSan checks each access of its
# forms.  The cold copy of a count that is not constant gives the same
# report, because GCC compiles it as a call of the symbol and not as an
# inline rep movsb.  A copy past the caches and a run of PastCacheStores each
# race with a plain store of one byte in the middle of their range.  The byte
# comes first, so the first frame of the report is the check of the store past
# the caches.  On a host with no stream threshold the copy takes its plain
# stores, and the first frame is the form.
if(CRUCIBLE_TSAN)
  fixy_test(test_os_memory_race)
  fixy_test(test_os_memory_cold_race)
  set_tests_properties(test_os_memory_race test_os_memory_cold_race PROPERTIES PASS_REGULAR_EXPRESSION
                       "ThreadSanitizer: data race[^\n]*\n[^\n]*\n *#0 [^\n]*(MemoryForms[.]h|Memory[.]cpp)")
  fixy_test(test_os_memory_stream_race)
  crucible_part_test(test_os_memory_stream_race_lines test_os_memory_stream_race lines)
  set_tests_properties(test_os_memory_stream_race_lines PROPERTIES
                       LABELS "fixy" ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
  set_tests_properties(test_os_memory_stream_race test_os_memory_stream_race_lines PROPERTIES PASS_REGULAR_EXPRESSION
                       "ThreadSanitizer: data race[^\n]*\n[^\n]*\n *#0 [^\n]*(BuiltinAccess|MemoryForms)[.]h")
endif()

# A struct that a call takes by value and a struct that a call returns have a
# check of ThreadSanitizer (the patch 0016 of utils/toolchain/gcc/patches).
# The program races on each of them, so the test needs both reports, and the
# first report does not end the program.  ThreadSanitizer reports an access of
# 16 bytes as one of its two words.
if(CRUCIBLE_TSAN)
  fixy_test(test_call_operand_race)
  set_tests_properties(test_call_operand_race PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=0"
                       PASS_REGULAR_EXPRESSION
                       "[Rr]ead of size 8 [^\n]*\n *#0 [^\n]*pass_argument.*[Ww]rite of size 8 [^\n]*\n *#0 [^\n]*store_result")
endif()

# A copy past the caches in one thread, which a release store publishes, gives
# the bytes of the source to a second thread that reads the flag with acquire
# loads.  The store fence of the copy keeps the order of a plain copy.
fixy_test(test_os_memory_publish)

# The ring of lanes gives the same merged stream under each schedule.  Each
# run starts four producer threads and a consumer thread.
fixy_test(test_lane_ring)
set_tests_properties(test_lane_ring PROPERTIES PROCESSORS 5)

# The Chase-Lev deque maps a position to a cell with a mask, and a thief
# reads a cell without a lock.  So a capacity that is not a power of two
# and a value that is not always lock-free are refused.
fixy_neg_compile_test(neg_chase_lev_deque_capacity_not_power_of_two
  "static assertion failed: Capacity must be a power of two"
  "In instantiation of .class fixy::concurrent::ChaseLevDeque<int, 12>.")
fixy_neg_compile_test(neg_chase_lev_deque_value_not_lock_free
  "template constraint failure for .template<class T, long unsigned int Capacity>  requires  DequeValue<T> class fixy::concurrent::ChaseLevDeque."
  "required for the satisfaction of .AtomicValue<T>. .with T = <unnamed>::WideValue.")
# The ends split the deque (the ends of fixy/concurrent/ChaseLevDeque.h): the
# OwnerEnd does not copy, so no second owner pushes, a StealerEnd has no push,
# and a raw pointer, which moves an object with no transfer check, is no value
# of a deque.
fixy_neg_compile_test(neg_chase_lev_deque_second_owner
  "use of deleted function .fixy::concurrent::ChaseLevDeque<T, Capacity>::OwnerEnd::OwnerEnd\\(const"
  "an OwnerEnd is the one writer of the bottom of its deque, and a copy is a second")
# The stealer mint takes a deque that is not const, of a DequeValue.
fixy_neg_compile_test(neg_chase_lev_deque_stealer_of_a_const_deque
  "no matching function for call to .mint_chase_lev_stealer"
  "types .fixy::concurrent::ChaseLevDeque<T, Capacity>. and .const fixy::concurrent::ChaseLevDeque<long unsigned int, 8>. have incompatible cv-qualifiers")
fixy_neg_compile_test(neg_chase_lev_deque_stealer_of_a_value
  "no matching function for call to .mint_chase_lev_stealer.int&.."
  "mismatched types .fixy::concurrent::ChaseLevDeque<T, Capacity>. and .int.")
fixy_neg_compile_test(neg_chase_lev_deque_push_from_stealer
  "has no member named .push_bottom."
  "class fixy::concurrent::ChaseLevDeque<long unsigned int, 8>::StealerEnd")
fixy_neg_compile_test(neg_chase_lev_deque_raw_pointer
  "template constraint failure for .template<class T, long unsigned int Capacity>  requires  DequeValue<T> class fixy::concurrent::ChaseLevDeque."
  "required for the satisfaction of .Sendable<T>. .with T = int\\*.")
# The OwnerEnd is linear, so a move of it ends each borrow of it, and the
# plugin refuses a push through a Ref or a pointer that names the source of
# the move.  The binding of the end ends the process for the two shapes that
# compile (test_channel_moved_from).  The kind moved-use also refuses the push
# through the pointer local, which names the moved object.
fixy_neg_compile_test(neg_chase_lev_deque_owner_end_ref_after_move
  "this use reads a borrow of ends.owner in alias after a move of ends.owner"
  "the borrowed object can end here, so the use reads dead storage")
fixy_neg_compile_test(neg_chase_lev_deque_owner_end_pointer_after_move
  "this use reads a borrow of ends.owner in alias after a move of ends.owner"
  "the borrowed object can end here, so the use reads dead storage"
  "this use reads alias after a move of ends.owner")

# A capacity that is not a power of two makes the mask drop bits, and
# two live positions collide on one slot with nothing to detect it.
fixy_neg_compile_test(neg_ring_capacity_not_power_of_two
  "static assertion failed"
  "fixy::concurrent::SpscRing<T, Capacity>: Capacity must be a power"
  "index modulo Capacity")
# A ring takes at most 2^32 cells, so a step of the own index of a side is a
# step of a wide count.  The MPSC ring takes the same bound.
fixy_neg_compile_test(neg_spsc_ring_capacity_past_the_step_bound
  "template constraint failure for .template<class T, long unsigned int Capacity, class Owner>  requires \\(RingValue<T>\\) && \\(\\(WideStepBound<Capacity>\\) && \\(is_class_v<Owner>\\)\\) class fixy::concurrent::SpscRing."
  "constraints not satisfied")
fixy_neg_compile_test(neg_mpsc_ring_capacity_past_the_step_bound
  "template constraint failure for .template<class T, long unsigned int Capacity, class Owner, fixy::concurrent::CellSpacing Spacing>  requires \\(RingValue<T>\\) && \\(WideStepBound<Capacity>\\) class fixy::concurrent::MpscRing."
  "constraints not satisfied")

# Only the owner of a ring makes the proof of the one writer of a side, each
# ring names an owner class, and each door of a side takes its proof.  So no
# caller publishes an index unless a type proves its one writer.
fixy_neg_compile_test(neg_sole_writer_proof_outside_owner
  "is private within this context"
  "SoleWriterProof")
fixy_neg_compile_test(neg_spsc_ring_of_a_void_owner
  "template constraint failure for .template<class T, long unsigned int Capacity, class Owner>  requires \\(RingValue<T>\\) && \\(\\(WideStepBound<Capacity>\\) && \\(is_class_v<Owner>\\)\\) class fixy::concurrent::SpscRing."
  "constraints not satisfied")
fixy_neg_compile_test(neg_spsc_ring_push_without_producer_proof
  "class fixy::concurrent::SpscRing<int, 8, .anonymous.::Owner>. has no member named .try_push."
  "neg_spsc_ring_push_without_producer_proof\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spsc_ring_pop_without_consumer_proof
  "class fixy::concurrent::SpscRing<int, 8, .anonymous.::Owner>. has no member named .try_pop."
  "neg_spsc_ring_pop_without_consumer_proof\\.cpp:[0-9]+:[0-9]+: error")
# The position of a side of an SPSC ring lives with the holder of the side.  A
# side has one position, and a consumer that defers the publish of its tail keeps
# its position beside the ring.
# The sides of a wire of turns: one position and one proof for each.
fixy_neg_compile_test(neg_turn_wire_position_copied
  "use of deleted function .fixy::concurrent::TurnWire<Question, Answer, Owner>::Position<Heard, Role>::Position\\(const "
  "a wire of turns has one side of each role, and a copy of its position is a second")
fixy_neg_compile_test(neg_turn_wire_answer_with_the_proof_of_the_asker
  "cannot convert .foundation::SoleWriterProof<.anonymous.::Owner, fixy::concurrent::TurnAskerRole>. to .const fixy::concurrent::TurnWire<int, int, .anonymous.::Owner>::answerer_proof&"
  "initializing argument 1 of")
fixy_neg_compile_test(neg_turn_wire_count_of_the_polls_in_a_worker
  "no matching function for call to .fixy::concurrent::TurnWire<int, int, .anonymous.::Owner>::Position<.*::count_polled"
  "CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>")
fixy_neg_compile_test(neg_turn_wires_in_a_plain_array
  "use of deleted function .fixy::concurrent::TurnWire<Question, Answer, Owner>::TurnWire\\(\\)"
  "the wires of one thread stand in a WireRow of fixy/concurrent/WireRow.h"
  "ArrayStorage\\(\\) .with T = fixy::concurrent::TurnWire<int, int, .*is protected within this context")
fixy_neg_compile_test(neg_spsc_ring_position_copied
  "use of deleted function .fixy::concurrent::SpscRing<T, Capacity, Owner>::ProducerPosition::ProducerPosition\\(const "
  "a ring has one producer, and a copy of its position is a second")
fixy_neg_compile_test(neg_spsc_ring_deferred_pop_from_a_consumer_position
  "cannot convert .own. .type .fixy::concurrent::SpscRing<int, 8, .anonymous.::Owner>::ConsumerPosition.. to type .fixy::concurrent::SpscRing<int, 8, .anonymous.::Owner>::DeferredPosition&"
  "neg_spsc_ring_deferred_pop_from_a_consumer_position\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spsc_ring_deferred_position_moved
  "use of deleted function .fixy::concurrent::SpscRing<int, 8, .anonymous.::Owner>::DeferredPosition::DeferredPosition\\("
  "stable address")
# A stream ring has the same proofs.  Its lines hold the bytes of the items, so it
# takes no signal.  The type of a position names the owner of its ring.
fixy_neg_compile_test(neg_stream_ring_of_a_void_owner
  "neg_stream_ring_of_a_void_owner\\.cpp:[0-9]+:[0-9]+: error: template constraint failure"
  "the expression .is_class_v<Owner> \\[with Owner = void\\]. evaluated to .false.")
fixy_neg_compile_test(neg_stream_ring_of_a_signal
  "neg_stream_ring_of_a_signal\\.cpp:[0-9]+:[0-9]+: error: template constraint failure"
  "the expression .!\\(SignalElement<T>\\) \\[with T = .*StartSignal\\]. evaluated to .false.")
fixy_neg_compile_test(neg_wire_tag_with_no_definition
  "use of invalid variable template .traffic_of<.anonymous.::DeclaredTag>"
  "\\[with Tag = <unnamed>::DeclaredTag\\]. evaluated to .false.")
fixy_neg_compile_test(neg_stream_ring_of_an_option
  "neg_stream_ring_of_an_option\\.cpp:[0-9]+:[0-9]+: error: template constraint failure"
  "the expression .!\\(holds_sum_tag_v<T>\\) \\[with T = foundation::core::Option<long unsigned int>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_stream_ring_position_copied
  "use of deleted function .fixy::concurrent::StreamRing<T, Capacity, Owner, Where>::ConsumerPosition::ConsumerPosition\\(const "
  "a ring has one consumer, and a copy of its position is a second")
fixy_neg_compile_test(neg_stream_ring_position_of_another_owner
  "cannot convert .fixy::concurrent::StreamRing<int, 8, .anonymous.::Other>::ProducerPosition. to .fixy::concurrent::StreamRing<int, 8, .anonymous.::Owner>::ProducerPosition&"
  "neg_stream_ring_position_of_another_owner\\.cpp:[0-9]+:[0-9]+: error")
# No body of a visit reaches a pop of the ring that lends to it.  The body holds no
# position of the consumer and no erased object, and no position stands in static or
# thread storage, where a body with no capture reaches it.
fixy_neg_compile_test(neg_stream_ring_visit_body_holds_the_position
  "no matching function for call to .fixy::concurrent::StreamRing<long unsigned int, 64, .anonymous.::Owner>::try_visit_proven\\("
  "the expression .\\(ReachesNoWriterOf<typename std::remove_cvref<_Tp>::type, Positions> && \\.\\.\\.\\) .*::ConsumerPosition}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_spsc_ring_visit_body_holds_the_position
  "no matching function for call to .fixy::concurrent::SpscRing<long unsigned int, 64, .anonymous.::Owner>::try_visit_deferred_proven\\("
  "the expression .\\(ReachesNoWriterOf<typename std::remove_cvref<_Tp>::type, Positions> && \\.\\.\\.\\) .*::DeferredPosition}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_spsc_ring_visit_body_can_sleep
  "no matching function for call to .fixy::concurrent::SpscRing<long unsigned int, 64, .anonymous.::Owner>::try_visit_deferred_proven\\("
  "required for the satisfaction of .ReachesNoWaitContext<Body>")
fixy_neg_compile_test(neg_stream_ring_visit_body_holds_an_erased_object
  "no matching function for call to .fixy::concurrent::StreamRing<long unsigned int, 64, .anonymous.::Owner>::try_visit_proven\\("
  "required for the satisfaction of .ReachesNoErasedObject<Body>")
fixy_neg_compile_test(neg_stream_ring_position_in_static_storage
  "neg_stream_ring_position_in_static_storage\\.cpp:[0-9]+:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const"
  "so a body with no capture reaches it: .anonymous namespace.::Owner::kept_position\\(\\)::own")
fixy_neg_compile_test(neg_spsc_ring_position_in_thread_storage
  "neg_spsc_ring_position_in_thread_storage\\.cpp:[0-9]+:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const"
  "so a body with no capture reaches it: .anonymous namespace.::t_kept_position")
# A counter of many writers takes no proof of one writer.
fixy_neg_compile_test(neg_sole_writer_proof_many_writers
  "use of deleted function"
  "a counter of many writers has no one writer for a proof")

# A cell is overwritten in place and never destroyed, so a value that
# owns anything leaks once per slot per lap.
fixy_neg_compile_test(neg_ring_value_owns_a_resource
  "template constraint failure"
  "satisfaction of .RingValue<T>. \\[with T = <unnamed>::Owns\\]"
  "is_cell_kind_.*\\[with Kind = foundation::core::CopyKind::not_byte_copy.*\\]. evaluated to .false.")
# A push copies each byte of a value, so a value with a byte that has no name
# has no ring.
fixy_neg_compile_test(neg_ring_value_with_a_gap
  "satisfaction of .RingValue<T>. \\[with T = <unnamed>::WithGap\\]"
  "is_cell_kind_.*\\[with Kind = foundation::core::CopyKind::padded.*\\]. evaluated to .false.")

# ── The permissioned channels ─────────────────────────────────────────
#
# The three tags of a channel state their split in their own members, in the
# header of the channel.
fixy_test(test_concurrent_channels)
fixy_test(test_channel_moved_from)
fixy_test(test_channel_identity)
# The SPSC channel of Box values moves each object one time and ends each
# object that its ring holds at its end.  The tsan preset runs its threads.
fixy_test(test_spsc_box_channel)
# The ends of an SPSC owner: the mint builds the owner, the split that holds
# it with its two ends, and the token of each side, and a body borrows an end
# through a frame door of the split.  An end does not copy or move, the split
# does not move, the owner builds no end and points no end elsewhere, a body
# reaches no token of its side and gives no borrow out, an owner that exists
# does not split again, and an owner that moves does not split.  A token does
# not copy, only the mint builds one, and it opens only its side of its split.
# The tsan preset runs the two threads of the test.
fixy_test(test_spsc_ends)
# The identity check of a token holds under the ignore semantic, where a
# CRUCIBLE_PRE is only an assumption.
fixy_test(test_spsc_ends_ignore test_spsc_ends.cpp)
crucible_contract_ignore_target(test_spsc_ends_ignore)
fixy_neg_compile_test(neg_spsc_ends_copy_of_an_end
  "use of deleted function .fixy::concurrent::SpscEnd<Owner, Side>::SpscEnd\\(const fixy::concurrent::SpscEnd<Owner, Side>&\\)"
  "an end of an owner is the one holder of its side, so a copy would give a second writer of that side")
fixy_neg_compile_test(neg_spsc_ends_move_through_a_helper
  "In function .fixy::concurrent::ProducerEnd<.anonymous.::Owner> .anonymous.::hand_over"
  "use of deleted function .fixy::concurrent::SpscEnd<Owner, Side>::SpscEnd\\(fixy::concurrent::SpscEnd<Owner, Side>&&\\)"
  "an end lives in its split beside its owner, so a move would let the end outlive the owner or give a second holder of its side")
fixy_neg_compile_test(neg_spsc_ends_holder_gives_the_end_out
  "In member function .fixy::concurrent::ProducerEnd<.anonymous.::Owner> .anonymous.::ProducerStage::give_end"
  "use of deleted function .fixy::concurrent::SpscEnd<Owner, Side>::SpscEnd\\(fixy::concurrent::SpscEnd<Owner, Side>&&\\)"
  "an end lives in its split beside its owner, so a move would let the end outlive the owner")
fixy_neg_compile_test(neg_spsc_ends_split_that_moves
  "use of deleted function .fixy::concurrent::SpscSplit<Owner, Brand>::SpscSplit\\(fixy::concurrent::SpscSplit<Owner, Brand>&&\\)"
  "the ends of a split live beside the Box of their owner, so a split does not move, and no code moves its Box out while an end lives")
# A body of a door of a split, of a side or of a held split that keeps a Ref
# of its end or of its owner in a capture: the store twin of the door refuses
# it with its reason.
fixy_neg_compile_test(neg_spsc_ends_body_keeps_its_end
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_moved_token_body_keeps_its_end
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_consumer_body_keeps_its_end
  "use of deleted function .void fixy::concurrent::with_consumer\\(SpscSplit<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_moved_consumer_token_body_keeps_its_end
  "use of deleted function .void fixy::concurrent::with_consumer\\(SpscSplit<Owner, Brand>&, ConsumerToken<Owner, Brand>&&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_ends_body_keeps_an_end
  "use of deleted function .void fixy::concurrent::with_ends\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_owner_body_keeps_its_owner
  "use of deleted function .void fixy::concurrent::with_owner\\(const SpscSplit<Owner, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_held_body_keeps_its_end
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(const Proof&, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_held_owner_body_keeps_its_owner
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_owner\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_held_split_owner_body_keeps_its_owner
  "use of deleted function .void fixy::concurrent::SpscHeldSplit<Owner, Brand>::with_owner\\(Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
# A body of each door of a split, of a side or of a held split that holds a
# linear token by value: the linear twin of the door refuses it with its
# reason.
fixy_neg_compile_test(neg_spsc_ends_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_moved_token_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_consumer_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_consumer\\(SpscSplit<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_moved_consumer_token_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_consumer\\(SpscSplit<Owner, Brand>&, ConsumerToken<Owner, Brand>&&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_ends_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_ends\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_end_pair_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_end_pair\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_owner_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_owner\\(const SpscSplit<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_held_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(const Proof&, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_held_owner_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_owner\\(Body&&\\) const &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_end_pair_held_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::SpscHeldSplit<Owner, Brand>::with_end_pair\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_held_split_owner_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::SpscHeldSplit<Owner, Brand>::with_owner\\(Body&&\\) const &"
  "the body holds a linear value by value, and the door calls it with no consume")
# A body of the producer door that captures the split and the producer token,
# to open a second frame of that side through a helper: the gate of the door
# refuses a body that reaches the token of its side.
fixy_neg_compile_test(neg_spsc_ends_body_reaches_its_split
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, Body&&\\)"
  "a body of a frame door of a split reaches the token of its side, so code in the body could open a second frame")
# The view of the owner of a held split: only the consumer side gives one, it
# names the owner as const, and a temporary side gives none.
fixy_neg_compile_test(neg_spsc_ends_owner_view_on_a_producer_side
  "use of deleted function .foundation::core::Ref<const Owner, fixy::concurrent::SpscSplitBrand<Owner> > fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::owner_view\\(\\) const &"
  "the producer side gives no view of its owner")
fixy_neg_compile_test(neg_spsc_ends_owner_view_writes_the_owner
  "assignment of member .\\{anonymous\\}::Owner::count. in read-only object"
  "neg_spsc_ends_owner_view_writes_the_owner\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spsc_ends_owner_view_of_a_temporary_side
  "use of deleted function .foundation::core::Ref<const Owner, fixy::concurrent::SpscSplitBrand<Owner> > fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::owner_view\\(\\) const &&"
  "a temporary side gives no view of its owner")
# An owner whose producer state holds a borrow: a side state holds no borrow,
# so the mint refuses the owner (the store mark of an end).
fixy_neg_compile_test(neg_spsc_ends_state_holds_a_borrow
  "no matching function for call to .mint_spsc_split<.anonymous.::Owner>\\("
  "required for the satisfaction of .HoldsNoBorrow<State>. \\[with State = <unnamed>::BorrowState\\]")
fixy_neg_compile_test(neg_spsc_ends_end_in_an_outer_option
  "template constraint failure for .template<class T>  requires  OptionPayload<T> class foundation::core::Option."
  "an end lives in its split beside its owner, so a move would let the end outlive the owner")
fixy_neg_compile_test(neg_spsc_ends_owner_builds_a_second_end
  ".constexpr fixy::concurrent::SpscEndKey<Owner>::SpscEndKey\\(\\) \\[with Owner = .anonymous.::Owner\\]. is private within this context"
  "In static member function .static void .anonymous.::Owner::second_end")
fixy_neg_compile_test(neg_spsc_ends_owner_points_an_end_elsewhere
  "passing .const fixy::concurrent::SpscEnd<.anonymous.::Owner, fixy::concurrent::SpscSide::producer>::owner_ref."
  "as .this. argument discards qualifiers")
fixy_neg_compile_test(neg_spsc_ends_nested_door
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&&, Body&&\\)"
  "a body of a frame door of a split reaches the token of its side, so code in the body could open a second frame of that side")
fixy_neg_compile_test(neg_spsc_ends_helper_has_no_key
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, Body&&\\)"
  "a split lends its producer end only with the producer token of its mint")
fixy_neg_compile_test(neg_spsc_ends_called_closure
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&&, Body&&\\)"
  "a body of a frame door of a split reaches the token of its side")
# Two threads cannot write a split whose owner holds a plain part, so two
# bodies of run_joined that borrow one such split are refused, also when each
# holds the token of a different side.
fixy_neg_compile_test(neg_spsc_ends_split_on_two_threads
  "static assertion failed: run_joined: the body captures .split. .field [_a-z]*, type fixy::concurrent::SpscSplit<.anonymous.::PlainLog"
  "a write through this reference that is not const races")
fixy_neg_compile_test(neg_spsc_ends_ref_alias
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, Body&&\\)"
  "a split lends its producer end only with the producer token of its mint: call with_producer")
fixy_neg_compile_test(neg_spsc_ends_body_gives_its_end_out
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, Body&&\\)"
  "the result of a frame door leaves the frame, so it holds no reference and no address, and it names no brand of the frame")
# Each other frame door of a split refuses a body whose result borrows a part of
# the split: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses a Ref of an
# end or of the owner in the result.
fixy_neg_compile_test(neg_spsc_ends_consumer_body_gives_its_end_out
  "use of deleted function .void fixy::concurrent::with_consumer\\(SpscSplit<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "the result of a frame door leaves the frame, so it holds no reference and no address, and it names no brand of the frame")
fixy_neg_compile_test(neg_spsc_ends_ends_body_gives_an_end_out
  "no matching function for call to .with_ends\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<Body&&, [A-Za-z]+&, [A-Za-z]+&> >.")
fixy_neg_compile_test(neg_spsc_ends_owner_body_gives_the_owner_out
  "no matching function for call to .with_owner\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<Body&&, const [A-Za-z]+&> >.")
fixy_neg_compile_test(neg_spsc_ends_held_ends_body_gives_an_end_out
  "no matching function for call to .with_held_ends\\(fixy::concurrent::SpscHeldSplit<.anonymous.::Owner, .anonymous.::HeldBrand>::producer_side_type&, "
  "required for the satisfaction of .SpscFrameValue<foundation::linear::lent_result_t<Body&&, [A-Za-z]+&, [A-Za-z]+&> >.")
# A side token does not copy, only the door of the mint builds one, the
# token of one side opens no other side, the token of one split opens no
# other split, the member door of an end takes the key of the frame doors,
# and the door of the two ends takes the token of each side.
fixy_neg_compile_test(neg_spsc_ends_token_copy
  "use of deleted function .fixy::concurrent::SpscSideToken<Owner, Brand, Side>::SpscSideToken\\(const fixy::concurrent::SpscSideToken<Owner, Brand, Side>&\\) .with Owner = .anonymous.::Owner. Brand = .*. fixy::concurrent::SpscSide Side = fixy::concurrent::SpscSide::producer."
  "a side token is the authority over one side: a copy would give a second holder of the side")
fixy_neg_compile_test(neg_spsc_ends_second_token
  ".constexpr fixy::concurrent::SpscSideToken<Owner, Brand, Side>::SpscSideToken\\(foundation::core::Identity\\) .with Owner = .anonymous.::Owner. Brand = .*. fixy::concurrent::SpscSide Side = fixy::concurrent::SpscSide::producer."
  "is private within this context")
fixy_neg_compile_test(neg_spsc_ends_consumer_token_at_the_producer_door
  "no matching function for call to .with_producer\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "fixy::concurrent::ConsumerToken<.anonymous.::Owner, ")
fixy_neg_compile_test(neg_spsc_ends_token_of_another_split
  "no matching function for call to .with_producer\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "neg_spsc_ends_token_of_another_split\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spsc_ends_member_door_outside_a_frame
  ".constexpr fixy::concurrent::SpscFrameKey::SpscFrameKey\\(\\). is private within this context"
  "neg_spsc_ends_member_door_outside_a_frame\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spsc_ends_ends_door_with_one_token
  "no matching function for call to .with_ends\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "fixy::concurrent::ProducerToken<.anonymous.::Owner, fixy::concurrent::<lambda\\(\\)> >&, fixy::concurrent::ProducerToken<")
fixy_neg_compile_test(neg_spsc_ends_split_of_an_owner_that_exists
  "no matching function for call to .mint_spsc_split<.*Owner>\\("
  "the expression .is_constructible_v<_Tp, _Args ...>")
fixy_neg_compile_test(neg_spsc_ends_owner_that_moves
  "no matching function for call to .mint_spsc_split<.*MovableOwner>\\("
  "the expression .!\\(is_move_constructible_v<Owner>\\) \\[with Owner = <unnamed>::MovableOwner\\]. evaluated to .false.")
# A held split names a proof for each side in its brand, opens a side only
# with the proof of that side, refuses a body that reaches a side of the
# proof, gives no borrow out, lends no side of a temporary, does not move, and
# opens through no frame door of a split with tokens.
fixy_neg_compile_test(neg_spsc_ends_held_brand_without_proofs
  "no matching function for call to .mint_held_spsc_split<.*Owner, .*PlainBrand>\\("
  "SpscHeldBrand")
fixy_neg_compile_test(neg_spsc_ends_held_split_of_a_box_without_proofs
  "no matching function for call to .mint_held_spsc_split<.*Owner, .*PlainBrand>\\(foundation::core::Box<.*Owner, foundation::core::Alloc>\\)"
  "SpscHeldBrand")
fixy_neg_compile_test(neg_spsc_ends_held_split_of_a_named_box
  "no matching function for call to .mint_held_spsc_split<.*Owner, .*HeldBrand>\\(foundation::core::Box<.*Owner>&\\)"
  "cannot bind rvalue reference of type .foundation::core::Box<.*Owner>&&. to lvalue of type .foundation::core::Box<.*Owner>.")
fixy_neg_compile_test(neg_spsc_ends_held_proof_of_the_other_side
  "no matching function for call to .fixy::concurrent::SpscHeldSide<.*Owner, fixy::concurrent::SpscSide::producer, .*ProducerProof>::with_end\\("
  "ConsumerProof")
fixy_neg_compile_test(neg_spsc_ends_held_nested_door
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(const Proof&, Body&&\\) &"
  "a body of the door of a side of a held split reaches a side of its proof through a borrow")
fixy_neg_compile_test(neg_spsc_ends_held_side_with_no_proof
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(Body&&\\) &"
  "a side of a held split lends its end only with the proof of the side")
# A pair of ends names the two ends of one split for the frame of its door.
# Only a pair door builds one, it does not copy and does not move, and the
# body of its door keeps no borrow of it and gives none out.  The pair door
# of a held split refuses a body that reaches a side of its proofs.
fixy_neg_compile_test(neg_spsc_end_pair_construct
  "fixy::concurrent::SpscEndPair<Owner>::SpscEndPair\\(fixy::concurrent::ProducerEnd<Owner>&, fixy::concurrent::ConsumerEnd<Owner>&\\)"
  "is private within this context")
fixy_neg_compile_test(neg_spsc_end_pair_copy
  "use of deleted function .fixy::concurrent::SpscEndPair<Owner>::SpscEndPair\\(const fixy::concurrent::SpscEndPair<Owner>&\\)"
  "a pair of ends lives in the frame of one door call")
fixy_neg_compile_test(neg_spsc_end_pair_move
  "use of deleted function .fixy::concurrent::SpscEndPair<Owner>::SpscEndPair\\(const fixy::concurrent::SpscEndPair<Owner>&\\)"
  "neg_spsc_end_pair_move\\.cpp:27:[0-9]+: error:")
fixy_neg_compile_test(neg_spsc_end_pair_kept_past_its_frame
  "use of deleted function .void fixy::concurrent::with_end_pair\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, ConsumerToken<Owner, Brand>&, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_end_pair_held_body_keeps_an_end
  "use of deleted function .void fixy::concurrent::SpscHeldSplit<Owner, Brand>::with_end_pair\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_end_pair_returned
  "no matching function for call to .with_end_pair\\(fixy::concurrent::SpscSplit<.anonymous.::Owner, "
  "BorrowsOnlyFromCalls")
fixy_neg_compile_test(neg_spsc_end_pair_held_nested_door
  "use of deleted function .void fixy::concurrent::SpscHeldSplit<Owner, Brand>::with_end_pair\\("
  "a body of the pair door of a held split reaches a side of its proofs through a borrow")
fixy_neg_compile_test(neg_spsc_ends_held_body_gives_its_end_out
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(const Proof&, Body&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address, and it names no brand of the frame")
fixy_neg_compile_test(neg_spsc_ends_side_of_a_temporary_held_split
  "use of deleted function .fixy::concurrent::SpscHeldSplit<Owner, Brand>::consumer_side_type& fixy::concurrent::SpscHeldSplit<Owner, Brand>::consumer_side\\(\\) &&"
  "a temporary held split ends at the end of the statement, and its side with it")
fixy_neg_compile_test(neg_spsc_ends_held_split_that_moves
  "use of deleted function .fixy::concurrent::SpscHeldSplit<Owner, Brand>::SpscHeldSplit\\(fixy::concurrent::SpscHeldSplit<Owner, Brand>&&\\)"
  "the sides of a held split live beside the Box of their owner, so a held split does not move")
fixy_neg_compile_test(neg_spsc_ends_frame_door_on_a_held_split
  "no matching function for call to .with_producer\\(fixy::concurrent::SpscHeldSplit<.anonymous.::Owner, .anonymous.::HeldBrand>&"
  "neg_spsc_ends_frame_door_on_a_held_split\\.cpp:[0-9]+:[0-9]+: error")
# The door of two held sides takes two sides of two types, and it refuses a
# body that reaches a side of either proof, also through the holder.
fixy_neg_compile_test(neg_spsc_ends_held_ends_of_one_side_type
  "use of deleted function .void fixy::concurrent::with_held_ends\\("
  "the door of two held sides takes two sides of one type, so the two can be one side")
fixy_neg_compile_test(neg_spsc_ends_held_ends_body_reaches_a_side
  "no matching function for call to .with_held_ends\\(fixy::concurrent::SpscHeldSplit<.anonymous.::Owner, .anonymous.::HeldBrand>::producer_side_type&"
  "SpscReachesHeldSide")
# A body of the door of two held sides that keeps a Ref of an end in a
# capture, or that holds a linear token by value: the store twin and the
# linear twin of the door refuse it with their reasons.
fixy_neg_compile_test(neg_spsc_ends_held_ends_body_keeps_an_end
  "use of deleted function .void fixy::concurrent::with_held_ends\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_spsc_ends_held_ends_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::with_held_ends\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# The end of the channel ends each object that its ring holds, so the channel
# holds no linear payload.
fixy_neg_compile_test(neg_spsc_box_channel_of_linear_payload
  "template constraint failure for .template<class T, long unsigned int Capacity, class Root, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>  requires  DroppableBoxPayload<T> using fixy::concurrent::box_channel_t"
  "required for the satisfaction of .DroppableBoxPayload<T>. \\[with T = foundation::core::Hole<8, 8, foundation::core::Alloc>\\]")
# A value of a channel and the payload of a Box channel move to another
# thread, so each is Sendable (foundation/Transfer.h).  A raw pointer is not,
# and neither is a payload that refers to a plain int.
fixy_neg_compile_test(neg_channel_of_unsendable_payload
  "required for the satisfaction of .ChannelValue<T>. \\[with T = int\\*\\]"
  "required for the satisfaction of .Sendable<T>. \\[with T = int\\*\\]")
# A producer can end before the consumer pops its value, so a value of a
# channel holds no borrow at any depth.
fixy_neg_compile_test(neg_channel_of_a_weak_reference
  "required for the satisfaction of .ChannelValue<T>. \\[with T = .*WeakWord<const int>\\]"
  "required for the satisfaction of .SendableOwned<T>. \\[with T = .*WeakWord<const int>\\]")
fixy_neg_compile_test(neg_channel_of_a_message_with_a_borrow
  "required for the satisfaction of .ChannelValue<T>. \\[with T = .*Message\\]"
  "required for the satisfaction of .SendableOwned<T>. \\[with T = .*Message\\]")
fixy_neg_compile_test(neg_box_channel_of_unsendable_payload
  "template constraint failure for .template<fixy::concurrent::ChannelForm Form, class T, long unsigned int Capacity, class UserTag, class Brand, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>"
  "required for the satisfaction of .Sendable<T>. \\[with T = .*Parcel\\]")
fixy_neg_compile_test(neg_box_channel_of_parcel_with_unsendable_second_element
  "template constraint failure for .template<fixy::concurrent::ChannelForm Form, class T, long unsigned int Capacity, class UserTag, class Brand, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>"
  "required for the satisfaction of .Sendable<T>. \\[with T = foundation::core::ArenaParcel<.*ParcelFamily, unsigned int, .*Shared>\\]")
fixy_neg_compile_test(neg_box_channel_of_outside_owner_mark
  "template constraint failure for .template<fixy::concurrent::ChannelForm Form, class T, long unsigned int Capacity, class UserTag, class Brand, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>"
  "required for the satisfaction of .Sendable<T>. \\[with T = .*OutsideOwner<int>\\]")
fixy_neg_compile_test(neg_box_channel_of_owner_of_a_value_position
  "an_owned_position_names_no_type_argument"
  "an_owned_position_names_no_type_argument")
# A tag that names a class that is only declared answers for the tag alone, and
# a Box of that class beside the tag still refuses.
fixy_neg_compile_test(neg_box_channel_of_a_declared_box_beside_its_tag
  "template constraint failure for .template<fixy::concurrent::ChannelForm Form, class T, long unsigned int Capacity, class UserTag, class Brand, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>"
  "required for the satisfaction of .Sendable<T>. \\[with T = .*Parcel\\]")
# A stage can run on a thread of its own, so each handle of its body is
# Sendable.  A handle that refers to a plain int is not, and neither is a
# handle that refers to a branded foreground context, which belongs to one
# thread.
fixy_neg_compile_test(neg_stage_handle_not_sendable
  "no matching function for call to .mint_stage<\\{anonymous\\}::pass_through>"
  "required for the satisfaction of .StageCrossesThreads<FnPtr, Ctx>. \\[with FnPtr = &pass_through\\(<unnamed>::ReferringConsumer<int>&&")
fixy_neg_compile_test(neg_stage_handle_with_thread_affinity
  "no matching function for call to .mint_stage<\\{anonymous\\}::pass_through>"
  "required for the satisfaction of .StageHandlesReachNoEffect<FnPtr>. \\[with FnPtr = &pass_through\\(<unnamed>::ForegroundConsumer<int>&&")
# The end of the stream: the close and the open of the SPSC and the MPSC
# channel, many threaded rounds, and pipelines with no sentinel.
fixy_test(test_channel_close)

# The batch doors of the ends of a wire and of a merge.  The race runs up to 16
# producers and the consumer, and a side that waits parks after 2 us.
fixy_test(test_channel_batches)
set_tests_properties(test_channel_batches PROPERTIES PROCESSORS 17)

# A row of ends on one channel: each end opens its position from the ring, and
# the end before it leaves after single pops, after a batch, with an early return
# or in the middle of a walk over the lanes.
fixy_test(test_channel_positions)

# A batch receive of a merge takes the tag of Nondet, as its pop does, and a
# batch push keeps its rest in the View of its caller, so it takes no temporary
# View.
fixy_neg_compile_test(neg_merge_channel_batch_receive_without_nondet
  "no matching function for call to .fixy::concurrent::MergeConsumer<fixy::concurrent::MergeChannel<int, .*::try_receive_batch\\("
  "neg_merge_channel_batch_receive_without_nondet\\.cpp")
fixy_neg_compile_test(neg_channel_item_of_an_open_answer
  "use of deleted function .constexpr foundation::core::Option<T> fixy::concurrent::item_before_the_end\\("
  "no value would mean an empty ring and also the end of the stream")
fixy_neg_compile_test(neg_channel_batch_push_of_a_temporary
  "cannot bind non-const lvalue reference of type .foundation::core::View<const long unsigned int[^>]*>&. to an rvalue of type"
  "neg_channel_batch_push_of_a_temporary\\.cpp")
# The body of a batch receive reads the cells of the ring in place.  It stores
# no borrow of them, it reaches no consumer end and no erased object, and a ring
# lends no value that holds an address.
fixy_neg_compile_test(neg_channel_batch_body_stores_its_view
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .RepeatGates<Body, foundation::core::View<const T")
fixy_neg_compile_test(neg_channel_batch_body_keeps_a_view_for_its_next_call
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .RepeatGates<Body, foundation::core::View<const T")
fixy_neg_compile_test(neg_channel_batch_body_reaches_its_consumer
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .HoldsNoLinearValue<")
fixy_neg_compile_test(neg_channel_batch_body_holds_an_erased_object
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .ReachesNoErasedObject<Body>")
fixy_neg_compile_test(neg_channel_batch_body_can_spin
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .ReachesNoWaitContext<Body>")
fixy_neg_compile_test(neg_channel_batch_of_a_box_word
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, "
  "required for the satisfaction of .RingLendValue<")

# The pool form of the channel: shares of a pool on each side, over the MPMC
# ring.  Each run starts up to eight threads, each on a spin of its own.
fixy_test(test_pool_channel)
set_tests_properties(test_pool_channel PROPERTIES PROCESSORS 8)

# A pop of a pool channel takes the tag of Nondet, and its consumer door lends
# a share and takes no token.
fixy_neg_compile_test(neg_pool_channel_pop_without_nondet_tag
  "no matching function for call to .fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, "
  "no matching function for call to .with_consumer\\(Pool&, const foundation::core::Nondet&")
fixy_neg_compile_test(neg_pool_channel_consumer_with_a_token
  "no matching function for call to .with_consumer\\(.anonymous.::Pool&, std::remove_reference<foundation::permissions::Permission<fixy::concurrent::channel_tag::Consumer<fixy::concurrent::ChannelForm::pool, "
  "the expression .!\\(PooledConsumerChannel<Channel>\\) \\[with Channel = fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, ")

# The lanes form of the channel on one thread: the door of each lane, the
# order of the lanes, the end of each lane, the drain and the refusals.
fixy_test(test_lanes_channel)

# The wait of the consumer handle: each item in order, then the end, with no
# lost wake, and no policy that parks for a context of the hot path.
fixy_test(test_channel_wait)
# The parked form owns the counts of its waits: no lost wake for each pop
# door, the end of the consumer ends a parked producer, and a release keeps
# the stream open.
fixy_test(test_parked_channel)
# The parked form of a wire of Box objects: a refused push gives its Box
# back with the reason, and no parcel leaks.
fixy_test(test_parked_box_channel)
# The parked merge channel: three producers through full lanes, a consumer close
# that wakes each parked producer, and the end of the process for a lost end.
fixy_test(test_parked_merge_channel)
# The pool of a merge channel, plain and parked: the lanes that go to later producers, the withdrawal,
# four threads that let producers join, and the end of the process for a lost pool.
fixy_test(test_merge_late_join)
fixy_test(test_parked_late_join)
# The lanes form of the parked channel: the order of the lanes through full
# lanes, and a wake at each notify of a lane, of its end and of the close of
# the consumer.
fixy_test(test_parked_lanes_channel)
# A pipeline over parked channels: each stage gives its own context to the
# doors of its handles, and each item comes out in order.
fixy_test(test_parked_pipeline)
# A body of a parked handle names its context, the context of the body is the
# context of its stage, and a stage of a context with no Block parks in no
# door.
fixy_neg_compile_test(neg_stage_ctx_handle_body_names_no_ctx
  "no matching function for call to .mint_stage<neg_stage_ctx_handle_body_names_no_ctx_types::body>"
  "required for the satisfaction of .StageNamesCtxOfItsHandles<FnPtr>.")
fixy_neg_compile_test(neg_stage_body_names_another_ctx
  "no matching function for call to .mint_stage<neg_stage_body_names_another_ctx_types::body>"
  "required for the satisfaction of .StageBodyTakesCtx<FnPtr, Ctx>.")
fixy_neg_compile_test(neg_stage_parks_with_no_block
  "no matching function for call to .fixy::concurrent::ParkedConsumerHandle<.*receive_waiting<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.> >\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, fixy::concurrent::stage_thread<neg_stage_parks_with_no_block_types::DrainStage> >, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >&\\)"
  "required from .void neg_stage_parks_with_no_block_types::drain\\(Input&&, Sink&&, const Ctx&\\)")
# A handle that reaches a context or a bare tag is no handle of a stage, so a
# body takes no effect that the context of its stage does not own.
fixy_neg_compile_test(neg_stage_handle_holds_a_context
  "no matching function for call to .mint_stage<neg_stage_handle_holds_a_context_types::body>"
  "required for the satisfaction of .StageHandlesReachNoEffect<FnPtr>.")
fixy_neg_compile_test(neg_stage_handle_holds_a_tag
  "no matching function for call to .mint_stage<neg_stage_handle_holds_a_tag_types::body>"
  "required for the satisfaction of .StageHandlesReachNoEffect<FnPtr>.")
fixy_neg_compile_test(neg_stage_handles_park_through_their_context
  "no matching function for call to .mint_stage<\\(& body<neg_stage_handles_park_through_their_context_types::WaitingConsumer<.*\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .StageHandlesReachNoEffect<FnPtr>.")
# A receive of a parked merge channel takes a context that owns Nondet.  Its
# producer has no release, and no close that wakes nobody.
fixy_neg_compile_test(neg_parked_merge_pop_without_nondet
  "no matching function for call to .fixy::concurrent::ParkedMergeConsumer<.*try_receive\\(const NoScheduleCtx&\\)"
  "required for the satisfaction of .CtxReceivesParked<Ctx>.")
fixy_neg_compile_test(neg_parked_merge_producer_release
  "class fixy::concurrent::ParkedMergeProducer<.*has no member named .release."
  "neg_parked_merge_producer_release\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_parked_merge_close_without_a_context
  "no matching function for call to .fixy::concurrent::ParkedMergeProducer<.*::close\\(\\)"
  "neg_parked_merge_close_without_a_context\\.cpp:[0-9]+:[0-9]+: error")
# A parked producer of a lane has no release, and its producer door takes the
# token of the lane.
fixy_neg_compile_test(neg_parked_lanes_producer_release
  "no matching function for call to .*release"
  "is_lanes")
fixy_neg_compile_test(neg_parked_lanes_producer_without_a_lane
  "no matching function for call to .with_producer\\("
  "PooledProducerChannel<Channel>")
fixy_neg_compile_test(neg_parked_box_refusal_dropped
  "ignoring return value of"
  "the code discards a temporary linear sum, so its payload can drop")
# No door of a parked end takes an event count, and a parked handle keeps the
# scope brand of its frame.
fixy_neg_compile_test(neg_parked_receive_waiting_with_a_count
  "no matching function for call to .*receive_waiting<ParkAtOnce>"
  "candidate expects 1 argument, 2 provided")
fixy_neg_compile_test(neg_parked_push_waiting_with_a_count
  "no matching function for call to .*push_waiting<ParkAtOnce>"
  "candidate expects 2 arguments, 3 provided")
fixy_neg_compile_test(neg_parked_handle_leaves_its_frame
  "no matching function for call to .with_producer\\("
  "FrameResult")
# A parked handle owes a consume, so the generic drop door and end_unrun_body
# refuse it.
fixy_neg_compile_test(neg_parked_handle_generic_drop
  "use of deleted function"
  "the drop door ends no class that owes a consume at its end")
fixy_neg_compile_test(neg_parked_handle_unrun_body
  "use of deleted function"
  "the door ends a body only when each linear value that the body holds states its own end")
fixy_neg_compile_test(neg_channel_receive_waiting_park_from_the_foreground
  "template constraint failure|constraints not satisfied|no matching function"
  "CtxFitsWaitPolicy")
# The producer handle refuses a park to the foreground in the same way.
fixy_neg_compile_test(neg_channel_push_waiting_park_from_the_foreground
  "template constraint failure|constraints not satisfied|no matching function"
  "CtxFitsWaitPolicy")

# A handle owns a linear token or a pool share; copying it would
# duplicate the one and double-count the other.
fixy_neg_compile_test(neg_channel_producer_handle_copied
  "use of deleted function .fixy::concurrent::ProducerHandle<Channel, Scope>::ProducerHandle\\(const fixy::concurrent::ProducerHandle<Channel, Scope>&\\)"
  "a producer handle owns the producer token or one pool share"
  "copy would duplicate it")

# The frame doors of a channel: a handle does not leave the frame of its
# door.  Plant 08 of the audit of the threads in door form, for a wire and
# for a pool: an Option of the end outside the body takes no handle.
fixy_neg_compile_test(neg_channel_frame_end_kept_past_its_frame
  "is an inaccessible base of"
  "ProducerEnd")
fixy_neg_compile_test(neg_pool_frame_end_kept_past_its_frame
  "is an inaccessible base of"
  "ProducerEnd")
# A result that holds the handle, by value or in a closure, does not leave.
# The result gate is a constraint of the door, with no deleted twin.
fixy_neg_compile_test(neg_channel_frame_result_holds_the_handle
  "no matching function for call to"
  "required for the satisfaction of .FrameResult<")
fixy_neg_compile_test(neg_channel_frame_result_holds_a_closure_of_the_handle
  "no matching function for call to"
  "required for the satisfaction of .FrameResult<")
# The two fixtures of a pool name the lend door of a pool, and the layer check of fixy/concurrent/PermissionedChannel.h holds
# the reason: the door refuses the body by its result alone.
fixy_neg_compile_test(neg_pool_frame_result_holds_the_handle
  "no matching function for call to .with_producer\\(Channel&, foundation::effects::cap::Nondet, main\\(\\)::<lambda"
  "PooledProducerChannel<Channel>. && .HandleFrameLeaves<Body, Scope, typename Channel::producer_handle<Scope> >. && .LendDoorBody<Body>.")
fixy_neg_compile_test(neg_pool_frame_result_holds_a_closure_of_the_handle
  "no matching function for call to .with_producer\\(Channel&, foundation::effects::cap::Nondet, main\\(\\)::<lambda"
  "PooledProducerChannel<Channel>. && .HandleFrameLeaves<Body, Scope, typename Channel::producer_handle<Scope> >. && .LendDoorBody<Body>.")
# An object of static storage duration holds no handle of a frame.  The slot
# is the static local of an instance of a function template, and the static
# kinds read each instance: the handle is a borrow, and the Option of the
# producer handle is a linear sum.
fixy_neg_compile_test(neg_channel_frame_handle_in_a_static_slot
  "static or thread storage duration holds a value of a scope brand"
  "slot_of"
  "holds a borrow that names no object of static storage"
  "holds a linear sum, and the end of the process or of the thread ends it with no consume")
fixy_neg_compile_test(neg_pool_frame_handle_in_a_static_slot
  "static or thread storage duration holds a value of a scope brand"
  "slot_of"
  "holds a borrow that names no object of static storage")
# An object of static storage duration holds no linear value of a session: the
# two slots of the two ends of a cycle of two sessions, and a static data
# member of a token of a payload.  No path of a body consumes such a value, and
# no check of a cycle sees an end in a slot, so the kind static-linear of the
# rule must-consume refuses each object.  The kind loan-key-static of the rule
# process-wide-state refuses each slot too.
fixy_neg_compile_test(neg_session_static_slots_of_a_cycle
  "neg_session_static_slots_of_a_cycle\\.cpp:45:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume: .anonymous namespace.::g_cycle_end_a"
  "neg_session_static_slots_of_a_cycle\\.cpp:45:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume: .anonymous namespace.::g_cycle_end_b"
  "neg_session_static_slots_of_a_cycle\\.cpp:45:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const")
fixy_neg_compile_test(neg_session_static_member_of_a_transferable
  "neg_session_static_member_of_a_transferable\\.cpp:19:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume"
  "HoldsStatic::token .fixy::session::Transferable<int, .anonymous.::Region, .anonymous.::RegionBrand>")
# A frame door owns its body and calls it one time, so a named body is
# refused with its reason.
fixy_neg_compile_test(neg_channel_frame_named_body
  "use of deleted function"
  "a frame door of a channel owns its body")
# The owner of a channel stands outside both sides.  Each frame door refuses a
# body that reaches a Box of its channel, or a Box of a class that holds it.
fixy_neg_compile_test(neg_channel_frame_body_owns_its_channel
  "use of deleted function .void fixy::concurrent::with_ends\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_channel_producer_body_owns_its_channel
  "use of deleted function .void fixy::concurrent::with_producer\\(Channel&"
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_lanes_frame_body_owns_a_holder
  "use of deleted function .void fixy::concurrent::with_consumer\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_lanes_producer_body_owns_a_holder
  "use of deleted function .void fixy::concurrent::with_producer\\(foundation::effects::cap::Nondet"
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
# A const pointer and a const Ref still give a write of the owner behind them,
# in a capture by copy and in a capture by reference.
fixy_neg_compile_test(neg_channel_body_copies_const_pointer_to_owner
  "use of deleted function .void fixy::concurrent::with_ends\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_channel_body_names_const_pointer_to_owner
  "use of deleted function .void fixy::concurrent::with_ends\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_channel_body_copies_const_ref_to_owner
  "use of deleted function .void fixy::concurrent::with_ends\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
fixy_neg_compile_test(neg_channel_body_names_const_ref_to_owner
  "use of deleted function .void fixy::concurrent::with_ends\\("
  "a body of a frame door of a channel reaches an owner of a channel of this type that it can write")
# No code outside the frame doors opens an end, and no caller names the
# scope brand of a door.
fixy_neg_compile_test(neg_channel_claim_door_without_the_key
  "no matching function for call to"
  "ChannelFrameKey")
fixy_neg_compile_test(neg_channel_frame_named_scope_brand
  "no matching function for call to"
  "Refused = .*NamedScope")
# The drain and the recombined access borrow their body, so a body that
# holds a linear value by value finds no door.
fixy_neg_compile_test(neg_channel_drain_drop_holds_a_linear_value
  "no matching function for call to"
  "HoldsNoLinearValue")
# The identity of a channel is an address key and no pointer, so a Ref of a
# local channel is a borrow of that channel, and its return does not compile.
fixy_neg_compile_test(neg_channel_ref_of_a_local_channel
  "neg_channel_ref_of_a_local_channel\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local "
  "channel, and that object ends with the frame of the function")
# The drain claim holds a Ref of its channel, so a claim of a local channel
# does not leave the frame of the channel.
fixy_neg_compile_test(neg_channel_drain_claim_of_a_local_channel
  "neg_channel_drain_claim_of_a_local_channel\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the "
  "local channel, and that object ends with the frame of the function")
# The drain is a door of its claim, which holds its channel, so no drain of
# one channel takes the claim of another channel of the same type.
fixy_neg_compile_test(neg_channel_drain_with_the_claim_of_another_channel
  "neg_channel_drain_with_the_claim_of_another_channel\\.cpp:[0-9]+:[0-9]+: error: "
  "class fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>.* has no member named .drain.")
fixy_neg_compile_test(neg_channel_recombined_access_body_holds_a_linear_value
  "no matching function for call to"
  "HoldsNoLinearValue")

# The role is in the handle type: a producer has no pop.
fixy_neg_compile_test(neg_channel_pop_from_producer_handle
  "has no member named .try_pop."
  "ProducerHandle")

# Two channels with the same value type and capacity still have
# distinct tags, so an endpoint token from one cannot open the other.
fixy_neg_compile_test(neg_channel_foreign_tag_permission
  "no matching function for call to .with_producer\\(MetaChannel&, "
  "no known conversion for argument 2 from .*channel_tag::Producer<fixy::concurrent::ChannelForm::wire, .*TraceTag"
  "to .foundation::permissions::Permission<fixy::concurrent::channel_tag::Producer<fixy::concurrent::ChannelForm::wire, .*MetaTag>")

# Two root sites of one tag give two brands.  The token of the second site
# does not open the channel of the first at its frame door, although the tag
# is the same.  The conversion names one tag on the two sides.
fixy_neg_compile_test(neg_channel_foreign_brand_permission
  "no matching function for call to .with_producer\\(FirstChannel&, "
  "no known conversion for argument 2 from .*Producer<fixy::concurrent::ChannelForm::wire, \\{anonymous\\}::TraceTag>.* to .foundation::permissions::Permission<fixy::concurrent::channel_tag::Producer<fixy::concurrent::ChannelForm::wire, \\{anonymous\\}::TraceTag>, foundation::permissions::<lambda\\(\\)> >&&."
  "fixy::concurrent::with_producer\\(Channel&, foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&, Body&&\\) .with Refused = \\{\\}. Channel = PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, \\{anonymous\\}::TraceTag, foundation::permissions::<lambda\\(\\)> >")

# ── The channel sessions, the endpoints and the stage bridge ──────────
#
# A channel handle bridges to a session of its role, an endpoint binds the
# handle to a context, and the stage mints consume endpoints by move.
fixy_test(test_endpoint)
# A session over the ends of a merge channel runs to its exit, where each end comes back for its
# close.  A detach, a cancel, the cancel policy and a fork refuse a Resource that owes a consume.
fixy_test(test_merge_session)
fixy_test(test_merge_session_race)
set_tests_properties(test_merge_session_race PROPERTIES PROCESSORS 16)
fixy_neg_compile_test(neg_merge_session_detach_loses_the_producer
  "use of deleted function .void fixy::session::detail::handle_core<.*>::detach\\("
  "this door ends the session and drops its Resource, and the Resource owes a consume")
fixy_neg_compile_test(neg_merge_session_close_gives_an_end_to_nobody
  "ignoring return value of .constexpr Resource fixy::session::SessionHandle<fixy::session::End"
  "neg_merge_session_close_gives_an_end_to_nobody\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_sess_cancel_loses_an_owing_resource
  "use of deleted function .void fixy::session::detail::handle_core<.*>::cancel\\("
  "this door ends the session and drops its Resource, and the Resource owes a consume")
fixy_neg_compile_test(neg_sess_cancel_policy_over_an_owing_resource
  "static assertion failed: fixy::session::diagnostic \\[Cancel_Drops_Its_Resource\\]"
  "drops its Resource, and the Resource owes a consume")
fixy_neg_compile_test(neg_sess_fork_drops_an_owing_resource
  "use of deleted function .void fixy::session::mint_forked_channel\\("
  "so the fork takes no linear Resource, such as a socket")
fixy_neg_compile_test(neg_sess_detach_loses_the_file_of_a_log_pole
  "use of deleted function .void fixy::session::detail::handle_core<.*>::detach\\("
  "this door ends the session and drops its Resource, and the Resource owes a consume")
fixy_neg_compile_test(neg_sess_detach_loses_a_wire_that_owes_its_close
  "use of deleted function .void fixy::session::detail::handle_core<.*>::detach\\("
  "this door ends the session and drops its Resource, and the Resource owes a consume")
fixy_neg_compile_test(neg_recording_endpoint_over_a_merge
  "no matching function for call to .mint_recording_endpoint\\("
  "satisfaction of .RecordableEndpoint<Substr, Dir, Ctx, Handle>.")
fixy_neg_compile_test(neg_substrate_session_over_a_merge_of_boxes
  "no matching function for call to .mint_substrate_session<"
  "satisfaction of .HasEndFor<Substr, Dir>.")
fixy_neg_compile_test(neg_recorded_session_over_a_merge
  "use of deleted function .void fixy::session::mint_recorded_session\\("
  "The recorder has no event for either step")

# The session of a channel handle admits each effect that its payload
# carries, it owns the handle, and the table names only its two channels.
fixy_neg_compile_test(neg_substrate_session_payload_row_outside_ctx
  "no matching function for call to .mint_substrate_session<substrate_row_fixture::Channel"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, fixy::session::pole_protocol_t<Pole> >."
  "satisfaction of .CtxFitsSubstrateSessionMint<Substr, Dir, Ctx>.")
fixy_neg_compile_test(neg_sess_pole_send_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(First&&, Second&&\\) &&"
  "Pole_Owns_Its_Transport. a session over a pole of a channel sends through the write that the pole table")
fixy_neg_compile_test(neg_sess_pole_recv_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a session over a pole of a channel receives through the read that the pole table")
fixy_neg_compile_test(neg_sess_factory_pole_send_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::send\\(fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>&&, First&&, Second&&, Rest&& \\.\\.\\.\\)"
  "Pole_Owns_Its_Transport. a session over a pole of a channel sends through the write that the pole table")
fixy_neg_compile_test(neg_sess_factory_pole_recv_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::recv\\(fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>&&, Arg&&, Stop \\.\\.\\.\\)"
  "Pole_Owns_Its_Transport. a session over a pole of a channel receives through the read that the pole table")
fixy_neg_compile_test(neg_sess_pole_select_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Select<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::select\\(Transport\\) &&"
  "Pole_Owns_Its_Transport. a select over a pole of a channel writes its label word through the member write_word<Next>")
fixy_neg_compile_test(neg_sess_factory_pole_select_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::select\\(fixy::session::SessionHandle<fixy::session::Select<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>&&, Transport\\)"
  "Pole_Owns_Its_Transport. a select over a pole of a channel writes its label word through the member write_word<Next>")
fixy_neg_compile_test(neg_sess_pole_keyed_send_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a step over a pole of a channel writes a label word through the member write_word<Next>")
fixy_neg_compile_test(neg_sess_factory_pole_keyed_send_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::send\\(fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>&&, Arg&&\\)"
  "Pole_Owns_Its_Transport. a step over a pole of a channel writes a label word through the member write_word<Next>")
fixy_neg_compile_test(neg_sess_pole_keyed_recv_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>::recv\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_factory_pole_keyed_recv_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::recv\\(fixy::session::SessionHandle<fixy::session::Recv<T, R>, Resource, LoopCtx, Policy, PS>&&, Args&& \\.\\.\\.\\)"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_pole_token_send_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>::send\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a token send over a pole of a channel writes the marker of the token")
fixy_neg_compile_test(neg_sess_factory_pole_token_send_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::send\\(fixy::session::SessionHandle<fixy::session::Send<T, R>, Resource, LoopCtx, Policy, PS>&&, Arg&&\\)"
  "Pole_Owns_Its_Transport. a token send over a pole of a channel writes the marker of the token")
fixy_neg_compile_test(neg_sess_pole_branch_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch\\(Transport, Handler\\) &&"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_factory_pole_branch_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::branch\\(fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>&&, Transport, Handler\\)"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_pole_branch_indexed_with_a_caller_transport
  "use of deleted function .void fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>::branch_indexed\\(Transport, Handler\\) &&"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_factory_pole_branch_indexed_with_a_caller_transport
  "use of deleted function .static void fixy::session::HandleFactory::branch_indexed\\(fixy::session::SessionHandle<fixy::session::Offer<Branches \\.\\.\\.>, Resource, LoopCtx, Policy, PS>&&, Transport, Handler\\)"
  "Pole_Owns_Its_Transport. a step over a pole of a channel reads a label word through the member read_word")
fixy_neg_compile_test(neg_sess_mint_site_from_a_run_time_location
  "call to consteval function .fixy::session::MintSite\\(\\(is_this_file \\?.*\\). is not a constant expression"
  "the value of .is_this_file. is not usable in a constant expression")
fixy_neg_compile_test(neg_sess_recorded_pole_send_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::send\\(First&&, Second&&\\) &&"
  "Pole_Owns_Its_Transport. a session over a pole of a channel sends through the write that the pole table")
fixy_neg_compile_test(neg_sess_recorded_pole_recv_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::recv\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a session over a pole of a channel receives through the read that the pole table")
fixy_neg_compile_test(neg_sess_recorded_pole_select_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::select\\(Transport\\) &&"
  "Pole_Owns_Its_Transport. a select over a pole of a channel puts no label on the wire")
fixy_neg_compile_test(neg_sess_recorded_pole_keyed_send_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::send\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a keyed send over a pole of a channel writes a label word")
fixy_neg_compile_test(neg_sess_recorded_pole_keyed_recv_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::recv\\(Arg&&\\) &&"
  "Pole_Owns_Its_Transport. a keyed receive over a pole of a channel reads a label word")
fixy_neg_compile_test(neg_sess_recorded_pole_branch_with_a_caller_transport
  "use of deleted function .void fixy::session::Recorded<Inner, Hashing>::branch\\(Reader, Handler\\) &&"
  "Pole_Owns_Its_Transport. a branch over a pole of a channel reads a label word")
fixy_neg_compile_test(neg_substrate_session_lvalue_handle
  "no matching function for call to .mint_substrate_session<substrate_lvalue_fixture::Channel"
  "satisfaction of .FrameHandleOfDirection<Handle, Substr, Dir>. .with Handle = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, substrate_lvalue_fixture::Tag, foundation::permissions::._anon_[0-9]+>, fixy::concurrent::._anon_[0-9]+>&. Substr =")
fixy_neg_compile_test(neg_substrate_session_not_bridgeable
  "no matching function for call to .mint_substrate_session<substrate_table_fixture::FakeChannel"
  "satisfaction of .HasEndFor<Substr, Dir>. .with Substr = substrate_table_fixture::FakeChannel. Dir =")
# The consumer end of a channel runs the dual of the producer end, and the
# protocol of each end is an alias, so no unit gives one end a protocol of its
# own: not through a specialization in a probe region, and not through a
# specialization of the alias.
fixy_neg_compile_test(neg_substrate_session_probe_gives_one_end_a_protocol
  ".default_proto_for. is not a class template"
  "explicit specialization of non-template .fixy::channels::default_proto_for.")
fixy_neg_compile_test(neg_substrate_session_one_end_protocol
  "invalid class name in declaration of .using fixy::channels::default_proto_for_t = "
  "fixy::session::Loop<fixy::session::Send<int, fixy::session::Continue> >")
# A pole of a channel enters a session only through the pole door, which
# takes the two protocols of the channel from its pole table.  No mint of one
# end admits a Resource that reaches a pole: not the pole, not a class that
# holds it, and not a crash or a checkpoint session.  The fork asks the
# relation of the two sides.
fixy_neg_compile_test(neg_sess_plain_session_over_a_channel_pole
  "no matching function for call to .mint_session<fixy::session::Loop<fixy::session::Send<long int"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, plain_pole_fixture::Tag, foundation::permissions::._anon_[0-9]+>, fixy::concurrent::._anon_[0-9]+>")
fixy_neg_compile_test(neg_sess_session_over_a_held_channel_pole
  "no matching function for call to .mint_session<fixy::session::Loop<fixy::session::Send<long int"
  "ReachesAChannelPole<Resource>. .with Resource = held_pole_fixture::HeldPole")
# A class that binds a channel is a pole too, and the walk sees a binding
# behind a reference by its template, with no instantiation.
fixy_neg_compile_test(neg_sess_session_over_a_channel_binding
  "no matching function for call to .mint_session<fixy::session::Send<int, fixy::session::End> >"
  "ReachesAChannelPole<Resource>. .with Resource = binding_fixture::BindsALog<")
# The walk reads a specialization behind a pointer, a reference or a template
# argument with the instantiating read, so a pole that is a specialization is
# seen there.  A class that the walk cannot read stops the build.
fixy_neg_compile_test(neg_sess_session_over_a_template_pole_in_an_argument
  "no matching function for call to .mint_session<fixy::session::Send<int, fixy::session::End> >"
  "ReachesAChannelPole<Resource>. .with Resource = template_pole_fixture::NamesAPole<")
fixy_neg_compile_test(neg_sess_session_over_an_unreadable_class
  "the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unreadable_fixture::Opaque"
  "no matching function for call to .mint_session<fixy::session::Send<int, fixy::session::End> >")
# Each other door that takes a protocol from its caller refuses a pole too:
# the permissioned mint, the callback, the test channel, the asynchronous
# fork and the rewind of a handle at End.
fixy_neg_compile_test(neg_sess_permissioned_session_over_a_channel_pole
  "no matching function for call to .mint_permissioned_session<fixy::session::Loop<fixy::session::Send<long int"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, permissioned_pole_fixture::Tag, foundation::permissions::._anon_[0-9]+>, fixy::concurrent::._anon_[0-9]+>")
fixy_neg_compile_test(neg_sess_callback_session_over_a_channel_pole
  "no matching function for call to .with_session<fixy::session::End"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, callback_pole_fixture::Tag, foundation::permissions::._anon_[0-9]+>, fixy::concurrent::._anon_[0-9]+>")
fixy_neg_compile_test(neg_sess_test_channel_over_channel_poles
  "no matching function for call to .mint_test_channel<fixy::session::Loop<fixy::session::Send<long int"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, test_channel_pole_fixture::Tag, foundation::permissions::._anon_[0-9]+>, fixy::concurrent::._anon_[0-9]+>")
fixy_neg_compile_test(neg_sess_async_channel_over_channel_poles
  "no matching function for call to .mint_forked_async_channel<"
  "ReachesAChannelPole<Resource>. .with Resource = async_pole_fixture::HeldProducer")
fixy_neg_compile_test(neg_sess_rewind_over_a_channel_pole
  "no matching function for call to .fixy::session::HandleFactory::rewind<fixy::session::Loop<fixy::session::Send<long int"
  "ReachesAChannelPole<Resource>. .with Resource = rewind_pole_fixture::IntLog::ProducerEnd")
# A pole table stands in the file of its template.  A table that names the
# template of another header stops the build.
fixy_neg_compile_test(neg_sess_pole_table_outside_its_template_file
  "call to non-.constexpr. function .void fixy::session::detail::a_pole_table_stands_outside_the_file_of_its_template"
  "no matching function for call to .mint_substrate_session<borrowed_table_fixture::Channel")
fixy_neg_compile_test(neg_sess_crash_session_over_a_channel_pole
  "no matching function for call to .mint_crash_session<Proto, crash_pole_fixture::Alice, crash_pole_fixture::Bob>"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<")
fixy_neg_compile_test(neg_sess_checkpoint_session_over_a_channel_pole
  "no matching function for call to .mint_checkpoint_session<checkpoint_pole_fixture::Decider"
  "ReachesAChannelPole<Resource>. .with Resource = fixy::concurrent::ProducerHandle<fixy::concurrent::PermissionedChannel<")
fixy_neg_compile_test(neg_sess_second_pole_table_for_a_bridged_pole
  "call to non-.constexpr. function .void fixy::session::detail::two_pole_tables_know_one_pole"
  "no matching function for call to .mint_substrate_session<second_table_fixture::Channel")
fixy_neg_compile_test(neg_sess_forked_sides_not_duals
  "no matching function for call to .fixy::session::SessionMintDoor::fork_channel<"
  "required for the satisfaction of .ChannelSidesAgree<SelfProto, PeerProto, ResourceSelf, ResourcePeer>. .with SelfProto = fixy::session::Send<<unnamed>::Msg, fixy::session::End>. PeerProto = fixy::session::Send<<unnamed>::Msg")

# An endpoint binds a handle to an execution context, and its gate is the
# gate of the session that the endpoint can start.
fixy_neg_compile_test(neg_endpoint_int_as_ctx
  "no matching function for call to .mint_endpoint<endpoint_ctx_fixture::Channel"
  "satisfaction of .IsCtx<CtxT>. .with CtxT = int.")
fixy_neg_compile_test(neg_endpoint_payload_row_outside_ctx
  "no matching function for call to .mint_endpoint<endpoint_row_fixture::Channel"
  "satisfaction of .CtxAdmitsProtocolRow<Ctx, fixy::session::pole_protocol_t<Pole> >."
  "satisfaction of .CtxFitsEndpointMint<Substr, Dir, CtxT>.")

# The stage mints consume their endpoints by move, in the direction the
# body names, one endpoint for each parameter of the body.
fixy_neg_compile_test(neg_stage_from_endpoints_lvalue_endpoint
  "no matching function for call to .mint_stage_from_endpoints<.& body<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, stage_lvalue_fixture::InTag,"
  "satisfaction of .IsMovedEndpoint<ConsumerEp>.")
fixy_neg_compile_test(neg_stage_from_endpoints_swapped_direction
  "no matching function for call to .mint_stage_from_endpoints<.& body<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, stage_swap_fixture::InTag,"
  "satisfaction of .IsConsumerEndpoint<ConsumerEp>.")
fixy_neg_compile_test(neg_mpmc_stage_from_endpoints_arity_mismatch
  "no matching function for call to .mint_mpmc_stage_from_endpoints<\\(& fan_in<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, mpmc_arity_fixture::InTag, "
  "satisfaction of .CtxFitsMpmcStageFromEndpoints<FnPtr, Ctx, Endpoints ...>."
  "Row<> >&, fixy::channels::Endpoint<(?:(?!Endpoint<).)*mpmc_arity_fixture::InTag(?:(?!Endpoint<).)*Direction::Consumer(?:(?!Endpoint<).)*, fixy::channels::Endpoint<(?:(?!Endpoint<).)*mpmc_arity_fixture::OutTag(?:(?!Endpoint<).)*Direction::Producer(?:(?!Endpoint<).)*\\).$")
fixy_neg_compile_test(neg_mpmc_stage_from_endpoints_lvalue_endpoint
  "no matching function for call to .mint_mpmc_stage_from_endpoints<\\(& fan_in<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, mpmc_lvalue_fixture::LeftTag, "
  "satisfaction of .CtxFitsMpmcStageFromEndpoints<FnPtr, Ctx, Endpoints ...>."
  "> >&, fixy::channels::Endpoint<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, mpmc_lvalue_fixture::RightTag, ")

# The mint of a stage with more than one input or output takes the handles
# themselves.  A handle of a different channel does not name its parameter,
# and a payload row that the context does not admit is refused, as for
# mint_stage.
fixy_neg_compile_test(neg_mpmc_stage_mint_handle_type_mismatch
  "no matching function for call to .mint_mpmc_stage<mpmc_mismatch_fixture::fan_in>"
  "required for the satisfaction of .VariadicStageHandlesMatch<FnPtr, Handles \\.\\.\\.>."
  "mpmc_mismatch_fixture::OtherTag, mpmc_mismatch_fixture::FixtureBrand>::ConsumerEnd")
fixy_neg_compile_test(neg_mpmc_stage_mint_row_not_admitted
  "no matching function for call to .mint_mpmc_stage<mpmc_row_fixture::fan_in>"
  "required for the satisfaction of .CtxFitsVariadicStage<FnPtr, Ctx>."
  "variadic_stage_rows_admitted<FnPtr, Ctx>")
fixy_neg_compile_test(neg_swmr_stage_non_writer
  "no matching function for call to .mint_swmr_stage_from_endpoint<\\(& body<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, swmr_writer_fixture::InTag, "
  "satisfaction of .CtxFitsSwmrStageFromEndpoint<FnPtr, Ctx, ConsumerEp, Writer>."
  "fixy::channels::Direction::Consumer, .*, swmr_writer_fixture::NotAWriter\\).")
fixy_neg_compile_test(neg_swmr_stage_producer_endpoint
  "no matching function for call to .mint_swmr_stage_from_endpoint<\\(& body<fixy::concurrent::ConsumerHandle<fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, swmr_direction_fixture::InTag, "
  "satisfaction of .CtxFitsSwmrStageFromEndpoint<FnPtr, Ctx, ConsumerEp, Writer>."
  "fixy::channels::Direction::Producer, .*, swmr_direction_fixture::Writer\\).")

# The mint of a single-writer stage takes the consumer handle and the
# writer.  A body whose second parameter has no publish is not a publish
# stage, and a payload row that the context does not admit is refused, as
# for mint_stage.
fixy_neg_compile_test(neg_swmr_stage_mint_body_not_a_publish_stage
  "no matching function for call to .mint_swmr_stage<swmr_body_fixture::body>"
  "required for the satisfaction of .SwmrPublishStageBody<FnPtr>."
  "the expression .is_swmr_writer_v<.* evaluated to .false.")
fixy_neg_compile_test(neg_swmr_stage_mint_row_not_admitted
  "no matching function for call to .mint_swmr_stage<swmr_row_fixture::body>"
  "required for the satisfaction of .CtxFitsSwmrPublishStage<FnPtr, Ctx>."
  "the expression .is_subrow\\(.* evaluated to .false.")

# The recording wrapper takes an endpoint and a session event log.
fixy_neg_compile_test(neg_recording_endpoint_non_endpoint
  "no matching function for call to .mint_recording_endpoint"
  "is not derived from .fixy::channels::Endpoint<Substr, Dir, CtxT, Handle>.")
fixy_neg_compile_test(neg_recording_endpoint_wrong_log_type
  "no matching function for call to .mint_recording_endpoint"
  "cannot convert .not_a_log. .type .int.. to type .fixy::session::SessionEventWriter.")

# ── The event count and the wait policies ─────────────────────────────
#
# test_concurrent_event_count holds the entry of a waiter, the wait that a
# notify or a deadline ends, and no lost wake in 3000 rounds with random
# delays of a Philox stream, for one waiter and for two.  A foreground context
# takes no policy and no notify, because each of them can make a system call,
# and a context with no Nondet takes no policy, because the spin before the park
# reads the counter of the core.
fixy_test(test_concurrent_event_count)
set_tests_properties(test_concurrent_event_count PROPERTIES PROCESSORS 3)

# test_concurrent_default_spin sets the default spin of its process and runs each door
# that waits with no policy.  Only a context of the start sets the default.
fixy_test(test_concurrent_default_spin)
set_tests_properties(test_concurrent_default_spin PROPERTIES PROCESSORS 2)
fixy_neg_compile_test(neg_default_spin_from_a_worker
  "no matching function for call to .fix_default_spin"
  "required for the satisfaction of .CtxSetsDefaultSpin<")

# test_concurrent_asymmetric_fence runs the race of the store and the load of
# two threads on the kind of fence that the host gives, and on the fenced
# kind: no round loses the order.  The membarrier door registers the process
# one time.  Two fixtures for each mint of fixy/os/Membarrier.h and
# fixy/concurrent/AsymmetricFence.h, each refused by the constraint of the
# mint: the foreground context and a test context, which own no Block, and
# two values that are no context.  The witness rows of utils/rule-table.txt
# forge the barrier, its door and the fence.
fixy_test(test_concurrent_asymmetric_fence)
set_tests_properties(test_concurrent_asymmetric_fence PROPERTIES PROCESSORS 2)
fixy_neg_compile_test(neg_os_membarrier_mint_foreground_ctx
  "no matching function for call to .mint_expedited_barrier"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_os_membarrier_mint_test_ctx
  "no matching function for call to .mint_expedited_barrier"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_concurrent_asymmetric_fence_mint_foreground_ctx
  "no matching function for call to .mint_asymmetric_fence"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_concurrent_asymmetric_fence_mint_test_ctx
  "no matching function for call to .mint_asymmetric_fence"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_concurrent_late_asymmetric_fence_mint_foreground_ctx
  "no matching function for call to .mint_late_asymmetric_fence"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_concurrent_late_asymmetric_fence_mint_test_ctx
  "no matching function for call to .mint_late_asymmetric_fence"
  "CtxAdmitsMembarrier")
fixy_neg_compile_test(neg_concurrent_mint_fenced_fence_not_a_ctx
  "no matching function for call to .mint_fenced_fence"
  "IsCtx")
fixy_neg_compile_test(neg_concurrent_mint_fenced_fence_plain_struct
  "no matching function for call to .mint_fenced_fence"
  "IsCtx")

# test_range_snapshot puts the pages of an object back after a write, two times,
# with one fault for each page, and it reads the refusal of each wrong range.  The mint of
# fixy/os/RangeSnapshot.h has two fixtures that its constraint refuses: the
# context of a background thread, which owns no Test, and a value that is no
# context.  The third fixture copies a snapshot.  The witness rows of
# utils/rule-table.txt forge the right, the snapshot and its door.
#
# A range is the range of an object that stays until the process ends, and each
# range has one right.  So a local, an object of a thread and a const object give
# no right, a plain range is no right, and a second snapshot does not take the
# right of the first one.
fixy_test(test_range_snapshot)
fixy_neg_compile_test(neg_range_right_of_a_local
  "ref_of_static: an object of a function is not in place for the whole process: a local one ends with its block"
  "use of local variable with automatic storage from containing function")
fixy_neg_compile_test(neg_range_right_of_a_thread_object
  "ref_of_static: an object of thread storage ends with its thread, and the borrow would outlive it"
  "mint_range_right\\(const Ctx&\\) .with std::meta::info Object = \\^\\^[^;]*pages_of_thread")
fixy_neg_compile_test(neg_range_right_of_a_const_object
  "mint_range_right: a rewind writes the object, and this one is const"
  "mint_range_right\\(const Ctx&\\) .with std::meta::info Object = \\^\\^[^;]*pages")
fixy_neg_compile_test(neg_range_right_of_a_constexpr_object
  "mint_range_right: a rewind writes the object, and this one is const"
  "mint_range_right\\(const Ctx&\\) .with std::meta::info Object = \\^\\^[^;]*kPages")
fixy_neg_compile_test(neg_range_right_from_the_background
  "no matching function for call to .mint_range_right<"
  "CtxTakesSnapshots")
fixy_neg_compile_test(neg_process_range_right_from_the_background
  "no matching function for call to .mint_process_range_right"
  "CtxTakesSnapshots")
fixy_neg_compile_test(neg_process_range_right_from_a_plain_struct
  "no matching function for call to .mint_process_range_right"
  "CtxTakesSnapshots")
fixy_neg_compile_test(neg_range_snapshot_of_a_plain_range
  "no matching function for call to .mint_range_snapshot\\(const fixy::TestRunnerCtx&, fixy::snapshot::PageRange&\\)."
  "cannot convert .range. \\(type .fixy::snapshot::PageRange.\\) to type .fixy::snapshot::RangeRight.")
fixy_neg_compile_test(neg_range_snapshot_second_of_one_right
  "use of deleted function .fixy::snapshot::RangeRight::RangeRight\\(const fixy::snapshot::RangeRight&\\)"
  "a second snapshot takes the right that open_range\\(\\) of the first one gives")
fixy_neg_compile_test(neg_range_snapshot_from_the_background
  "no matching function for call to .mint_range_snapshot"
  "CtxTakesSnapshots")
fixy_neg_compile_test(neg_range_snapshot_from_a_plain_struct
  "no matching function for call to .mint_range_snapshot"
  "CtxTakesSnapshots")
fixy_neg_compile_test(neg_range_snapshot_copy
  "use of deleted function"
  "a second owner would rewind the range")

# test_counter_trap reads the counter of the core under a trap, in a child that
# must end by SIGSEGV, and after the end of a trap.  The mint of
# fixy/os/CounterTrap.h has two fixtures that its constraint refuses: the
# context of a background thread, which owns no Test, and a value that is no
# context.  The witness rows of utils/rule-table.txt forge the trap and its
# door.
fixy_test(test_counter_trap)
fixy_neg_compile_test(neg_counter_trap_from_the_background
  "no matching function for call to .mint_counter_trap"
  "CtxTrapsCounter")
fixy_neg_compile_test(neg_counter_trap_from_a_plain_struct
  "no matching function for call to .mint_counter_trap"
  "CtxTrapsCounter")

# test_thread_block takes the thread-local blocks of five threads that sleep, and
# the process then ends with these threads.  The mint of fixy/os/ThreadBlock.h
# has two fixtures that its constraint refuses: the context of a background
# thread, which owns no Test, and a value that is no context.  The witness rows
# of utils/rule-table.txt forge the block, its door and the key of the raw start
# of a thread (fixy/os/RawThread.h).
fixy_test(test_thread_block)
fixy_neg_compile_test(neg_thread_block_from_the_background
  "no matching function for call to .mint_thread_block"
  "CtxTakesThreadBlocks")
fixy_neg_compile_test(neg_thread_block_from_a_plain_struct
  "no matching function for call to .mint_thread_block"
  "CtxTakesThreadBlocks")

# test_concurrent_park_word runs one consumer that parks with no deadline
# against three notifiers, two that notify and one that wakes, on the kind of
# fence of the host and on the fenced kind.  Two runs share one word, so the
# second starts on the word that the first left.  A lost wake leaves the
# consumer parked, and the timeout of the test reports it.  mint_park_seed has
# two fixtures that its constraint refuses: the foreground context and a test
# context, which own no Block.
fixy_test(test_concurrent_park_word)
set_tests_properties(test_concurrent_park_word PROPERTIES PROCESSORS 4)
# The broker of huge pages: a span whose census of its own range holds each
# unit huge is admitted under the tier Huge, and each other span comes back.
# The thread of a broker fills the stash of a node for its standing demand.
fixy_test(test_concurrent_huge_page_broker)
set_tests_properties(test_concurrent_huge_page_broker PROPERTIES PROCESSORS 2)
fixy_neg_compile_test(neg_concurrent_huge_page_broker_mint_test_ctx
  "no matching function for call to .mint_huge_page_broker"
  "CtxStartsBrokerOf")
fixy_neg_compile_test(neg_concurrent_huge_page_broker_mint_keyless_source
  "no matching function for call to .mint_huge_page_broker"
  "HugePageSource")
fixy_neg_compile_test(neg_concurrent_park_seed_mint_foreground_ctx
  "no matching function for call to .mint_park_seed"
  "CtxMayUseFutex")
fixy_neg_compile_test(neg_concurrent_park_seed_mint_test_ctx
  "no matching function for call to .mint_park_seed"
  "CtxMayUseFutex")
# A park on a word flushes the outbox of the heap first, so park_unless
# refuses a context with no Alloc.
fixy_neg_compile_test(neg_concurrent_park_word_park_without_alloc
  "no matching function for call to .*park_unless"
  "CtxMayParkOnWord")
# test_pair_latch runs the latch of two parties: an open before the wait, an
# open after the spin budget that wakes a parked waiter, opens that race a
# wait that parks and a wait that spins, and opens that land between the test
# and the CAS of a waiter that parks at once, whose read of a plain value
# ThreadSanitizer checks.
fixy_test(test_pair_latch)
set_tests_properties(test_pair_latch PROPERTIES PROCESSORS 2)

# Only the frame of a pool binds a job slot, because the slot calls the object of
# its binder.  A job lives in its slot, so it does not move.
fixy_neg_compile_test(neg_job_slot_binds_a_class_of_its_caller
  "error: .void fixy::concurrent::JobSlot<Arg>::bind_\\(fixy::concurrent::JoinHalf<Body, Arg>&\\) \\[with Body = KeepsNumber; Arg = Member\\]. is private within this context"
  "fixy/concurrent/ErasedJob\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_job_slot_binds_a_lambda_of_its_caller
  "error: .void fixy::concurrent::JobSlot<Arg>::bind_\\(fixy::concurrent::JoinHalf<Body, Arg>&\\) \\[with Body = main\\(\\)::<lambda\\(Member&\\)>; Arg = Member\\]. is private within this context"
  "fixy/concurrent/ErasedJob\\.h:[0-9]+:[0-9]+: note: declared private here")
fixy_neg_compile_test(neg_erased_job_moves_out_of_its_slot
  "use of deleted function .fixy::concurrent::ErasedJob<Arg>::ErasedJob\\(fixy::concurrent::ErasedJob<Arg>&&\\)"
  "a job lives in its slot")
# A join of a pool takes each half by move, so one mutable half named two
# times does not compile.
fixy_neg_compile_test(neg_pool_join_one_half_two_times
  "neg_pool_join_one_half_two_times\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .void fixy::concurrent::PoolWorker<MaxWorkers, MaxCallers>::join"
  "join takes each half by move, so that two halves are two objects")
# The door checks of the pool: a half of a join runs beside the other half,
# and the workers call the one object of a body of a grain and of a map of a
# reduce at the same time.  A body that writes a plain int of its caller, and
# a grain that owns a cache with a mutable count, fail the check.
fixy_neg_compile_test(neg_pool_join_half_writes_a_plain_int
  "static assertion failed: join: the body captures .written."
  "a write through this reference that is not const races")
fixy_neg_compile_test(neg_pool_grain_writes_a_plain_int
  "static assertion failed: for_each_grain: the body captures .written."
  "a write through this reference that is not const races")
fixy_neg_compile_test(neg_pool_reduce_map_writes_a_plain_int
  "static assertion failed: reduce_grains: the body captures .written."
  "a write through this reference that is not const races")
# One member can run each grain of a loop in order.  So a body that can write an object on
# which another grain can wait is refused, and the message names the value of the body.
fixy_neg_compile_test(neg_pool_grain_waits_for_a_sibling
  "static assertion failed: for_each_grain: the body captures .started.*a body that waits there for a sibling never ends"
  "Give a count or a sum back as the value of the body")
fixy_neg_compile_test(neg_pool_grain_cancels_its_scope
  "static assertion failed: for_each_grain: the body captures .scope. .field __scope, type fixy::concurrent::TaskScope&"
  "The first part that refuses it: fixy::AtomicMonotonic")
fixy_neg_compile_test(neg_pool_map_grains_waits_for_a_sibling
  "static assertion failed: map_grains: the body captures .turns.*a body that waits there for a sibling never ends"
  "Give a count or a sum back as the value of the body")
# A joiner can sleep and can help with a job of another caller.  So no body under a lock
# reaches a worker or a host, and no kernel reaches one by a capture or by an argument.
fixy_neg_compile_test(neg_locked_body_joins_on_a_worker
  "no matching function for call to .foundation::Locked<int>::try_with\\("
  "ReachesNoParkingDoor")
fixy_neg_compile_test(neg_locked_body_runs_on_a_host
  "no matching function for call to .foundation::Locked<int>::try_with\\("
  "ReachesNoParkingDoor")
fixy_neg_compile_test(neg_kernel_joins_on_a_worker
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a kernel reaches no worker and no host of a pool")
fixy_neg_compile_test(neg_kernel_takes_a_worker
  "use of deleted function .void foundation::effects::run_kernel\\(KernelCtx<Brand, "
  "a kernel reaches no worker and no host of a pool")
# A call that loses a gate waits for the body of the winner, so that body reaches none too.
fixy_neg_compile_test(neg_lazy_build_joins_on_a_worker
  "use of deleted function .void fixy::handle::Lazy<T, End>::get_or_init\\("
  "the body of a gate that runs one time reaches no worker and no host of a pool")
fixy_neg_compile_test(neg_once_body_joins_on_a_worker
  "use of deleted function .void fixy::handle::Once::call\\("
  "the body of a gate that runs one time reaches no worker and no host of a pool")
# Only the runner of the loops of Spawn.h reaches the private spans of a worker, and no
# other file defines a class of its name.
fixy_neg_compile_test(neg_pool_worker_forged_loop_runner
  "neg_pool_worker_forged_loop_runner\\.cpp:[0-9]+:[0-9]+: error: this file declares .fixy::spawn::ParallelForRunner. in a namespace of the base, outside the base"
  "declare the entity in a namespace of this file")
# Only a test runs grains that wait for each other, and only a test states the shape of a
# call.
fixy_neg_compile_test(neg_pool_waiting_grain_without_the_test_atom
  "no matching function for call to .*for_each_waiting_grain"
  "CtxRunsRawProbes<TestCtx>")
fixy_neg_compile_test(neg_pool_waiting_span_without_the_test_atom
  "no matching function for call to .*for_each_waiting_span"
  "CtxRunsRawProbes<TestCtx>")
fixy_neg_compile_test(neg_pool_reduce_map_waits_for_a_sibling
  "static assertion failed: reduce_grains: the body captures .started.*a body that waits there for a sibling never ends"
  "Give a count or a sum back as the value of the body")
fixy_neg_compile_test(neg_pool_reduce_map_cancels_its_scope
  "static assertion failed: reduce_grains: the body captures .scope. .field __scope, type fixy::concurrent::TaskScope&"
  "The first part that refuses it: fixy::AtomicMonotonic")
# Rule 11 of foundation/Closure.h: a body of a door of the pool stores no borrow
# of its own frame in an object of its caller.  Each cell of these fixtures is
# atomic, so no race rule refuses it.
fixy_neg_compile_test(neg_pool_join_half_stores_a_ref
  "static assertion failed: join: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_join_far_half_stores_a_ref
  "static assertion failed: join: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_grain_stores_a_ref
  "static assertion failed: for_each_waiting_grain: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_named_grain_keeps_a_ref
  "static assertion failed: for_each_waiting_grain: the body captures .kept."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_span_stores_a_ref
  "static assertion failed: for_each_waiting_span: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
# A cell that a map can write is also one on which a sibling can wait.  So the map gets the
# reason of rule 13, which comes before rule 11.
fixy_neg_compile_test(neg_pool_reduce_map_stores_a_ref
  "static assertion failed: reduce_grains: the body captures .cell."
  "The body can write this object, and so can a sibling, so one can wait for the other")
fixy_neg_compile_test(neg_pool_reduce_map_keeps_a_ref
  "static assertion failed: reduce_grains: the body captures .kept."
  "The body can write this object, and so can a sibling, so one can wait for the other")
fixy_neg_compile_test(neg_pool_host_run_stores_a_ref
  "static assertion failed: PoolHost::run: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_host_run_keeps_a_view_between_runs
  "static assertion failed: PoolHost::run: the body captures .kept."
  "The body can store a borrow of its own frame in this object")
# A run moves no body, so std::move leaves the object with its caller.
fixy_neg_compile_test(neg_pool_host_run_of_a_moved_class_keeps_a_view
  "static assertion failed: PoolHost::run: the body captures .kept."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_pool_host_run_of_a_moved_lambda_keeps_a_view
  "static assertion failed: PoolHost::run: the body captures .kept."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_shared_job_body_keeps_a_ref
  "no matching function for call to .*bind"
  "SharedJobBody")
# A CallRef hides the captures of its callable (rule 12 of foundation/Closure.h).
fixy_neg_compile_test(neg_pool_host_run_of_a_call_ref
  "static assertion failed: PoolHost::run: the body is a CallRef, which hides the captures of its callable"
  "Give the door the callable itself")
fixy_neg_compile_test(neg_pool_run_captures_a_call_ref
  "static assertion failed: run_worker_pool: the body is a CallRef or holds one"
  "Give the door the callable itself")
fixy_neg_compile_test(neg_pool_grain_owns_a_mutable_cache
  "static assertion failed: for_each_grain: the body captures .cache."
  "Shareable")
fixy_neg_compile_test(neg_pool_join_half_owns_a_view
  "static assertion failed: join: the body captures .view."
  "The other half of the join runs at the same time")
# A join gives back the values of its halves, so such a value holds no borrow of the
# frame of a thief.  A half that gives one fails JoinBody.
fixy_neg_compile_test(neg_pool_join_half_gives_a_borrow
  "no matching function for call to .*join"
  "JoinBody")
# One member can run both halves of a join, the near one first.  So a half that reaches
# an object on which it can wait is refused in both directions, and the message names the
# value of the half as the cure (the independent halves of fixy/concurrent/WorkerPool.h).
fixy_neg_compile_test(neg_pool_join_half_waits_for_the_far_half
  "static assertion failed: join: the body captures .started.*a body that waits there for a sibling never ends"
  "Give the result back as the value of the half, because the join gives back the values of both halves")
fixy_neg_compile_test(neg_pool_join_far_half_waits_for_the_near_half
  "static assertion failed: join: the body captures .started.*a body that waits there for a sibling never ends"
  "Two bodies that must wait for each other take a thread each")
fixy_neg_compile_test(neg_pool_join_halves_wait_in_a_class_family
  "static assertion failed: join: the body captures .shape. .field __shape, type const class_family_rig::Shape<class_family_rig::Flagged>&"
  "a body that waits there for a sibling never ends.* The first part that refuses it: foundation::core::Atomic<int>")
# Two halves can share a const scope, and test_const_cells runs them.  A half that can
# cancel the scope is refused.
fixy_neg_compile_test(neg_pool_join_half_cancels_the_shared_scope
  "static assertion failed: join: the body captures .cancelled. .field __cancelled, type fixy::concurrent::TaskScope&"
  "a body that waits there for a sibling never ends.*The first part that refuses it: fixy::AtomicMonotonic")
# Only a test runs two halves that wait for each other.
fixy_neg_compile_test(neg_pool_join_waiting_halves_without_the_test_atom
  "no matching function for call to .*join_waiting_halves"
  "CtxRunsRawProbes<TestCtx>")
# for_each_grain gives no value, so a body of a grain that gives one fails GrainBody.  The
# error of a grain shares a word with the number of the grain.  The value of a map holds no
# borrow of the frame of another member.
fixy_neg_compile_test(neg_pool_grain_gives_a_value
  "no matching function for call to .*for_each_grain"
  "GrainBody")
fixy_neg_compile_test(neg_pool_grain_error_of_eight_bytes
  "no matching function for call to .*for_each_grain"
  "required for the satisfaction of .GrainErrorValue<")
fixy_neg_compile_test(neg_pool_map_grains_gives_a_borrow
  "no matching function for call to .*map_grains"
  "JoinedValue")
# An error and a value cross to the thread of the caller, so neither one belongs to a thread
# or names an object by a number.
fixy_neg_compile_test(neg_pool_grain_error_not_sendable
  "no matching function for call to .*for_each_grain"
  "required for the satisfaction of .JoinedValue<Error>. \\[with Error = thread_token_rig::SlotOfThread\\]")
fixy_neg_compile_test(neg_pool_grain_error_thread_bound
  "no matching function for call to .*map_grains"
  "required for the satisfaction of .JoinedValue<Error>. \\[with Error = thread_token_rig::BoundSlot\\]")
fixy_neg_compile_test(neg_pool_grain_error_refers_by_number
  "no matching function for call to .*for_each_grain"
  "required for the satisfaction of .JoinedValue<Error>. \\[with Error = thread_token_rig::RowNumber<thread_token_rig::Table>\\]")
fixy_neg_compile_test(neg_pool_reduce_map_gives_a_slot_of_its_thread
  "no matching function for call to .*reduce_grains"
  "JoinedValue")
# Each class makes a proof of its own, so the key of an Owner tells nothing of a
# body.  Only a frame of a pool publishes a job.
fixy_neg_compile_test(neg_job_frame_publishes_a_body_of_its_caller
  "static assertion failed: JobFrame::publish: only a WorkerPool binds the job of a frame, to a half of its join"
  "fixy/concurrent/WorkerPool\\.h:[0-9]+:[0-9]+: error: static assertion failed")
# Only the joiner of a frame waits for its latch and rearms it, so each door
# of the wait takes the key of the waiter.
fixy_neg_compile_test(neg_job_frame_rearm_needs_the_waiter_key
  "no matching function for call to .*rearm\\(\\)"
  "candidate expects 1 argument, 0 provided")
# The member that runs a worker and the cancel of a scope are values of the
# schedule, so each read takes the bare tag of Nondet.
fixy_neg_compile_test(neg_pool_worker_index_needs_nondet
  "no matching function for call to .fixy::concurrent::PoolWorker<2, 0>::index\\(\\)"
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_task_scope_is_cancelled_needs_nondet
  "no matching function for call to .fixy::concurrent::TaskScope::is_cancelled\\(\\)"
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_pool_join_far_half_throws
  "no matching function for call to .*join"
  "JoinBody")
fixy_neg_compile_test(neg_pool_join_far_half_writes_a_plain_int
  "static assertion failed: join: the body captures .written."
  "a write through this reference that is not const races")

# test_worker_pool runs the pool: joins over a fib tree, a loop that runs each
# grain one time, a reduce with the same bits for 1 to 64 workers, a pool on
# the plan of the planted host of two packages, a cancel, joins deeper than
# the deque, a reduce whose range a busy worker owns, loops in the grains of a
# loop, and a pool of the caller alone.
fixy_test(test_worker_pool)
set_tests_properties(test_worker_pool PROPERTIES PROCESSORS 8)
target_compile_definitions(test_worker_pool PRIVATE TWO_PACKAGE_SYSFS_ROOT="${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}")

# test_stored_borrow_twins runs the right twins of the fixtures of
# stored_borrow_rig.h: bodies of a grain, of a host and of a loop of shards that
# hold a borrow and keep none of their own frame.
fixy_test(test_stored_borrow_twins)
set_tests_properties(test_stored_borrow_twins PROPERTIES PROCESSORS 2)

# The three tests of shard_body_rig.h run bodies that keep a state from one call to the
# next.  The sum of each loop shows that no shard reads the state of another one.
fixy_test(test_shard_bodies_of_a_counted_loop)
set_tests_properties(test_shard_bodies_of_a_counted_loop PROPERTIES PROCESSORS 8)
fixy_test(test_shard_bodies_of_a_fixed_loop)
set_tests_properties(test_shard_bodies_of_a_fixed_loop PROPERTIES PROCESSORS 8)
fixy_test(test_shard_bodies_on_waiting_parts)
set_tests_properties(test_shard_bodies_on_waiting_parts PROPERTIES PROCESSORS 8)

# test_loop_element_twins runs one right twin for each parallel loop: the loop
# fills its elements with positions, and the caller makes the Refs after it.
fixy_test(test_loop_element_twins)
set_tests_properties(test_loop_element_twins PROPERTIES PROCESSORS 8)

# The three tests of loop_routes_rig.h run the right programs of the four parallel
# loops on each route: the parts of a host and waiting parts, a body that owns a
# Ref, and an input of each kind that the loop admits.
fixy_test(test_loop_routes_shards_on_a_host)
set_tests_properties(test_loop_routes_shards_on_a_host PROPERTIES PROCESSORS 8)
fixy_test(test_loop_routes_ranges_on_a_host)
set_tests_properties(test_loop_routes_ranges_on_a_host PROPERTIES PROCESSORS 8)
fixy_test(test_loop_routes_on_waiting_parts)
set_tests_properties(test_loop_routes_on_waiting_parts PROPERTIES PROCESSORS 8)

# test_range_call runs the ranges of a grain loop: the takes of one range on
# one thread and on four racing threads, and a mailbox of one ticket.
fixy_test(test_range_call)
set_tests_properties(test_range_call PROPERTIES PROCESSORS 4)

# test_pool_tickets runs calls whose tickets a member that the map does not name
# must take: four callers on eight seats, the ticket of a busy worker with the
# same bits, a ticket that a full mailbox refused, a ticket that a woken worker
# leaves, and a ticket that a waiting joiner and a waiting caller take.
fixy_test(test_pool_tickets)
set_tests_properties(test_pool_tickets PROPERTIES PROCESSORS 12)

# test_pool_spread runs calls that spread over the dies of a planted host of two
# dies: the units that the trust picks, the worker that a call names, and each
# grain of a call one time.
fixy_test(test_pool_spread)
set_tests_properties(test_pool_spread PROPERTIES PROCESSORS 9)

# test_pool_wakes counts on the futex wakes of a host of 64 seats with little
# work: two joins that relied on one searcher each get a thief, and a loop of
# two ranges and a join wake at most one helper and their caller.
fixy_test(test_pool_wakes)
set_tests_properties(test_pool_wakes PROPERTIES PROCESSORS 8)

# test_grain_results lets many grains fail on 1, 2, 7 and 64 workers, and reads the error
# of each loop and the values of the grains.
fixy_test(test_grain_results)
set_tests_properties(test_grain_results PROPERTIES PROCESSORS 16)
# test_pool_fp_mode reads the floating-point mode of the halves and the grains
# that other members of a pool run, for callers under a flush of subnormal
# values and another rounding.
fixy_test(test_pool_fp_mode)
set_tests_properties(test_pool_fp_mode PROPERTIES PROCESSORS 8)

# test_parallel_fp_mode compares the bits of the parallel forms with the forms
# of one thread for callers of the same modes.
fixy_test(test_parallel_fp_mode)
set_tests_properties(test_parallel_fp_mode PROPERTIES PROCESSORS 8)

# test_concurrent_loop_bits runs the parallel sum, scan, pointwise walk and
# reduce on a host of 224 seats for 1 to 224 ranges, and 100 drawn reduces
# under drawn spins: each result has the bits of its form of one thread.
fixy_test(test_concurrent_loop_bits)
set_tests_properties(test_concurrent_loop_bits PROPERTIES PROCESSORS 8)

# test_pool_host runs the long-lived pool: runs from the main thread, eight
# callers on four caller slots, joins on the worker of a grain, nested runs on
# hosts of four slots and of one slot, a reduce with the bits of the scoped
# pool, hosts that end right after a run, a host whose seats cannot start, the
# CPU of each seat, and a joiner that parks after a long job and takes the
# work of a later post.  The mint of a host starts threads and takes heap
# storage, so a context that does neither fails its gate.  A run parks, so a
# context with no Block fails the gate of a run.
fixy_test(test_pool_host)
set_tests_properties(test_pool_host PROPERTIES PROCESSORS 8)
fixy_neg_compile_test(neg_pool_host_mint_from_the_foreground
  "no matching function for call to .mint_pool_host"
  "CtxRunsWorkerPool")
fixy_neg_compile_test(neg_pool_host_mint_without_alloc
  "no matching function for call to .mint_pool_host"
  "CtxRunsWorkerPool")
fixy_neg_compile_test(neg_pool_host_run_from_the_foreground
  "no matching function for call to .*run"
  "CtxVisitsPool")
# The worker of a run is a local of the run, so a body that gives back a Ref
# of it fails the gate of a run and the gate of run_worker_pool.
fixy_neg_compile_test(neg_pool_host_run_gives_back_its_worker
  "no matching function for call to .*run"
  "PoolRunBody")
fixy_neg_compile_test(neg_pool_run_gives_back_its_worker
  "no matching function for call to .run_worker_pool"
  "PoolRunBody")
# The store gate of run_beside_each reads the captures of the body of the pool.
fixy_neg_compile_test(neg_pool_run_stores_a_ref_in_a_cell
  "use of deleted function .void fixy::thread::run_beside_each\\("
  "run_beside_each: a body or a continuation of a thread door can store a borrow of its own frame")

# test_sleep_roster runs the sleep and the wake of a roster of workers: no
# lost wake in races of posts against four workers, a planted poster that
# skips a post and that the race sees lose a wake, a wake of a sleeper of the
# group of the poster first, no futex wake for a post while a worker
# searches, no lost wake in races of wakes of one slot, and a wake of one slot
# while another worker searches.  A foreground context neither parks a worker
# nor posts, because each can make a system call.
fixy_test(test_sleep_roster)
set_tests_properties(test_sleep_roster PROPERTIES PROCESSORS 4)
fixy_neg_compile_test(neg_sleep_roster_find_work_from_the_foreground
  "no matching function for call to .*find_work"
  "CtxMayUseFutex")
# No capture of a search keeps a borrow of a local of the search.
fixy_neg_compile_test(neg_sleep_roster_search_stores_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::SleepRoster<MaxWorkers>::Seat::find_work\\(const Ctx&, Search&&\\)"
  "a body of a wait keeps no borrow of its own local past the call")
# find_work is a door of the seat of a worker only, and a seat binds its
# roster, so a temporary roster gives no seat.
fixy_neg_compile_test(neg_sleep_roster_find_work_with_no_seat
  "has no member named .find_work."
  "neg_sleep_roster_find_work_with_no_seat\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_sleep_roster_claim_seat_of_a_temporary
  "use of deleted function .*claim_seat"
  "a seat of a temporary roster dangles")
fixy_neg_compile_test(neg_sleep_roster_post_from_the_foreground
  "no matching function for call to .*post"
  "CtxMayUseFutex")
fixy_neg_compile_test(neg_event_count_park_from_the_foreground
  "no matching function for call to .wait_for"
  "required for the satisfaction of .CtxFitsWaitPolicy<")
fixy_neg_compile_test(neg_event_count_park_without_nondet
  "no matching function for call to .wait_for"
  "required for the satisfaction of .CtxFitsWaitPolicy<")
# A context with Block and Nondet and no Alloc cannot park through wait_for,
# because the park flushes the outbox of the heap first.
fixy_neg_compile_test(neg_event_count_park_without_alloc
  "no matching function for call to .wait_for"
  "required for the satisfaction of .CtxFitsWaitPolicy<")
# A wait policy states its time with a unit, and at most 10 milliseconds.
fixy_neg_compile_test(neg_spin_for_a_number_with_no_unit
  "could not convert .10. from .int. to .foundation::os::SpinTime."
  "neg_spin_for_a_number_with_no_unit\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spin_time_from_a_number_with_no_unit
  "SpinTime\\(uint32_t\\). is private within this context"
  "neg_spin_time_from_a_number_with_no_unit\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_spin_time_past_its_limit
  "a wait spins for at most 10 milliseconds and then sleeps, so read the unit again"
  "call to non-.constexpr. function .void foundation::core::fatal\\(")
# A condition of wait_for that holds a token by value: the linear twin of the
# wait refuses it at the call with its reason.
fixy_neg_compile_test(neg_event_count_wait_condition_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::wait_for\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_event_count_notify_from_the_foreground
  "no matching function for call to .*notify_one"
  "required for the satisfaction of .CtxMayUseFutex<Ctx>.")
# Each waiter of a group waits for the same event, so its count has no wake for one of them.
fixy_neg_compile_test(neg_group_event_count_wakes_one
  "use of deleted function .void fixy::concurrent::GroupEventCount::notify_one"
  "a wake of one of them can leave a different one asleep for ever.  Call notify_all")
# The sleep is a door of the entry, so no wait pairs the entry of one count
# with another count, and the entry of a temporary has no sleep door.
fixy_neg_compile_test(neg_event_count_commit_wait_on_another_count
  "neg_event_count_commit_wait_on_another_count\\.cpp:[0-9]+:[0-9]+: error: "
  "class fixy::concurrent::EventCount. has no member named .commit_wait.")
fixy_neg_compile_test(neg_event_count_commit_wait_of_a_temporary_entry
  "use of deleted function .void fixy::concurrent::EventWait::commit_wait\\("
  "the sleep of a temporary entry skips the test of the condition between the entry and the sleep")
# The entry of a waiter holds the address of its count, so a temporary count gives
# none.
fixy_neg_compile_test(neg_event_count_prepare_wait_of_a_temporary
  "use of deleted function .void fixy::concurrent::EventCount::prepare_wait\\(\\) &&"
  "the entry of a temporary event count dangles")
# The right of a slot to arrive ends only where it arrives.  A right that ends in its
# Option, in a discarded temporary or in an expression would leave the other side in a wait
# that never ends.
fixy_neg_compile_test(neg_count_latch_arrival_ends_in_its_option
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::LatchArrival<fixy::concurrent::CountLatch<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>"
  "neg_count_latch_arrival_ends_in_its_option\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_count_latch_arrival_discarded
  "the code discards a temporary linear sum, so its payload can drop: .*temporary .foundation::core::Option<fixy::concurrent::LatchArrival<fixy::concurrent::CountLatch<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>"
  "neg_count_latch_arrival_discarded\\.cpp:[0-9]+:[0-9]+: error")
# The four scope mints of fixy/concurrent/SlotScope.h: a body leaves no value of the scope, stores no
# borrow and takes each right by value, and the context of a latch can wait.
fixy_neg_compile_test(neg_mint_count_latch_body_stores_the_latch
  "use of deleted function .void fixy::concurrent::mint_count_latch\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_count_latch_body_looks_at_the_arrivals
  "use of deleted function .void fixy::concurrent::mint_count_latch\\("
  "It takes the object by reference and the list of the rights by value")
fixy_neg_compile_test(neg_mint_count_latch_result_holds_the_arrivals
  "use of deleted function .void fixy::concurrent::mint_count_latch\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_mint_count_latch_ctx_cannot_park
  "no matching function for call to .mint_count_latch<ParkAtOnce, 2>"
  "constraints not satisfied")
fixy_neg_compile_test(neg_mint_completion_result_holds_the_source
  "use of deleted function .void fixy::concurrent::mint_completion\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_mint_completion_body_looks_at_the_source
  "use of deleted function .void fixy::concurrent::mint_completion\\("
  "It takes the object by reference and the list of the rights by value")
# The value of an end crosses to a waiter that can outlive the thread of the filler.  It takes the
# loan of an object of the process, and no borrow of the payload that a replace in such an object ends.
fixy_neg_compile_test(neg_completion_of_a_ref_of_a_replaced_payload
  "no matching function for call to .mint_completion<ParkAtOnce, ReplacedLimit>\\("
  "required for the satisfaction of .SendableOwned<Value>.")
# A request owns its buffer until it ends, and its completion is the one way back to the buffer.
fixy_neg_compile_test(neg_completion_holds_a_view
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::hold\\(Held\\) &&"
  "the held object copies, so the caller keeps a second one while the request runs")
fixy_neg_compile_test(neg_completion_holds_a_loan
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::hold\\(Held\\) &&"
  "the held object holds a borrow, such as a View in a member, a region or the box of a heap scope")
fixy_neg_compile_test(neg_completion_holds_elements_inside
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::hold\\(Held\\) &&"
  "the held object keeps elements in its own bytes, as a SmallList and a FixedList do")
# The body holds the cell and the rights, and only a right makes the key of its door.
fixy_neg_compile_test(neg_completion_filled_through_the_cell
  "no matching function for call to .fixy::concurrent::CompletionCell<.*::fill\\("
  "grade_key<fixy::concurrent::CompletionFiller<")
fixy_neg_compile_test(neg_completion_opened_through_the_cell
  "no matching function for call to .fixy::concurrent::CompletionCell<.*::open_request\\("
  "grade_key<fixy::concurrent::CompletionSource<")
fixy_neg_compile_test(neg_completion_buffer_read_while_it_runs
  "neg_completion_buffer_read_while_it_runs\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of buffer in words"
  "after a call of fixy::concurrent::CompletionSource::hold")
fixy_neg_compile_test(neg_completion_dropped
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::RequestCompletion<"
  "neg_completion_dropped\\.cpp:[0-9]+:[0-9]+: error")
# No right takes the buffer out of a request that runs, and only the body that starts a request says
# that the outside refused it.
fixy_neg_compile_test(neg_completion_buffer_back_while_it_runs
  "class fixy::concurrent::RequestCompletion<.* has no member named .take_back."
  "neg_completion_buffer_back_while_it_runs\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_completion_started_request_dropped
  "no matching function for call to .foundation::core::Result<fixy::concurrent::RequestCompletion<.*::err\\("
  "required for the satisfaction of .DroppablePayload<T>. .with T = fixy::concurrent::RequestCompletion<")
fixy_neg_compile_test(neg_completion_start_holds_a_view
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "a request holds an owner that does not copy, that holds no borrow, and whose elements stand behind a pointer")
fixy_neg_compile_test(neg_completion_start_holds_elements_inside
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "a request holds an owner that does not copy, that holds no borrow, and whose elements stand behind a pointer")
fixy_neg_compile_test(neg_completion_start_keeps_the_view
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "no capture of it can keep a borrow of the held object after the call")
fixy_neg_compile_test(neg_completion_start_keeps_the_view_in_an_object
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "no capture of it can keep a borrow of the held object after the call")
fixy_neg_compile_test(neg_completion_start_gives_a_bool
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "it gives a StartAnswer: a Unit when the outside took the request, or the filler when the outside refused")
fixy_neg_compile_test(neg_completion_start_gives_no_answer
  "use of deleted function .void fixy::concurrent::CompletionSource<Cell>::try_start\\(Held, Submit&&\\) &&"
  "it gives a StartAnswer: a Unit when the outside took the request, or the filler when the outside refused")
fixy_neg_compile_test(neg_completion_wait_ctx_cannot_park
  "no matching function for call to .fixy::concurrent::RequestCompletion<.*::wait\\("
  "CtxFitsWaitPolicy")
# The requests of a ring of io_uring: one thread submits and collects, and no buffer ends or is read
# while the kernel uses it.
fixy_neg_compile_test(neg_mint_ring_requests_ring_without_its_flags
  "use of deleted function .void fixy::concurrent::mint_ring_requests\\("
  "Set the ring up with the ring flags SingleIssuer and DeferTaskrun")
fixy_neg_compile_test(neg_mint_ring_requests_result_holds_a_completion
  "use of deleted function .void fixy::concurrent::mint_ring_requests\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_ring_request_cell_of_the_caller
  "template constraint failure for .*class fixy::concurrent::CompletionSource"
  "the expression .is_completion_cell\\(.*with Cell = EagerCell.* evaluated to .false.")
fixy_neg_compile_test(neg_ring_request_forgotten
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::RingRequest<"
  "neg_ring_request_forgotten\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_ring_request_waits_at_another_ring
  "no matching function for call to .fixy::concurrent::RingRequests<.*::wait\\("
  "neg_ring_request_waits_at_another_ring\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_ring_request_buffer_read_while_it_runs
  "neg_ring_request_buffer_read_while_it_runs\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of buffer in bytes"
  "after a call of fixy::concurrent::RingRequests::read")
fixy_neg_compile_test(neg_ring_requests_on_another_thread
  "static assertion failed: run_beside: the body captures .requests. .field __requests, type fixy::concurrent::RingRequests<"
  "The caller runs at the same time as the body")
fixy_neg_compile_test(neg_ring_requests_write_a_read_only_file
  "no matching function for call to .fixy::concurrent::RingRequests<.*::write\\("
  "HoldsRights")
fixy_neg_compile_test(neg_ring_requests_wait_ctx_cannot_block
  "no matching function for call to .fixy::concurrent::RingRequests<.*::wait_for_each\\("
  "CtxFitsRingWait")
fixy_neg_compile_test(neg_mint_tree_barrier_body_stores_the_barrier
  "use of deleted function .void fixy::concurrent::mint_tree_barrier\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_tree_barrier_result_holds_the_seats
  "use of deleted function .void fixy::concurrent::mint_tree_barrier\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_mint_central_barrier_body_stores_the_barrier
  "use of deleted function .void fixy::concurrent::mint_central_barrier\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_central_barrier_result_holds_the_seats
  "use of deleted function .void fixy::concurrent::mint_central_barrier\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_mint_phaser_body_stores_the_phaser
  "use of deleted function .void fixy::concurrent::mint_phaser\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_phaser_result_holds_the_seats
  "use of deleted function .void fixy::concurrent::mint_phaser\\("
  "Its result holds no right and no borrow, because the object ends with the call")
# The ways to lose a seat: in its Option, in a discarded temporary, in an expression, at the end of
# its thread, and behind the proof of a child of the first or of a later generation.
fixy_neg_compile_test(neg_tree_barrier_seat_ends_in_its_option
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::BarrierSeat<fixy::concurrent::TreeBarrier<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>"
  "neg_tree_barrier_seat_ends_in_its_option\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_central_barrier_seat_ends_in_its_option
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::BarrierSeat<fixy::concurrent::CentralBarrier<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>"
  "neg_central_barrier_seat_ends_in_its_option\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_phaser_seat_ends_in_its_option
  "a linear sum can end with a payload that no consumer took: .*forgotten .foundation::core::Option<fixy::concurrent::Phaser<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>::PartySeat<.*>"
  "neg_phaser_seat_ends_in_its_option\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_phaser_seat_discarded
  "the code discards a temporary linear sum, so its payload can drop: .*temporary .foundation::core::Option<fixy::concurrent::Phaser<fixy::concurrent::SpinFor<foundation::os::SpinTime.0.>, 2, .*>::PartySeat<.*>"
  "neg_phaser_seat_discarded\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_tree_barrier_seat_with_no_name_arrives
  "use of deleted function .void fixy::concurrent::BarrierSeat<Barrier>::arrive_and_wait\\(.*Barrier = fixy::concurrent::TreeBarrier<"
  "this seat ends with the expression, so its slot arrives in one episode and in no other")
fixy_neg_compile_test(neg_central_barrier_seat_with_no_name_arrives
  "use of deleted function .void fixy::concurrent::BarrierSeat<Barrier>::arrive_and_wait\\(.*Barrier = fixy::concurrent::CentralBarrier<"
  "this seat ends with the expression, so its slot arrives in one episode and in no other")
fixy_neg_compile_test(neg_tree_barrier_thread_keeps_its_seat
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_phaser_seat_with_no_name_arrives
  "use of deleted function .void fixy::concurrent::Phaser<Policy, MaxParties, Brand>::PartySeat<How>::arrive_and_wait\\("
  "this seat ends with the expression, and the phaser still counts its party")
fixy_neg_compile_test(neg_phaser_seat_with_no_name_splits
  "use of deleted function .*fixy::concurrent::Phaser<Policy, MaxParties, Brand>::PartySeat<How>::split\\(\\) &&"
  "this seat ends with the expression, and the phaser still counts its party")
fixy_neg_compile_test(neg_phaser_thread_gives_the_proof_of_its_child
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_phaser_thread_gives_the_proof_of_a_grandchild
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
# The scope tests a body against the rights that its object states, so the object gives exactly those.
fixy_neg_compile_test(neg_scope_object_states_other_rights
  "static assertion failed: rights_of_each_slot gives other rights than the list Rights of the object states"
  "fixy/concurrent/SlotScope\\.h:[0-9]+:[0-9]+: error")
# The mint of a merge channel, on the same scope.  No door opens a producer after the end of
# the stream, no thread and no code loses a producer, and a receive has an arm for the end.
fixy_neg_compile_test(neg_mint_merge_body_stores_the_channel
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_merge_result_holds_the_producers
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "Its result holds no right and no borrow, because the object ends with the call")
# A wait borrows an end for one call, and its condition keeps none past the scope of the mint.
fixy_neg_compile_test(neg_merge_wait_keeps_its_end
  "static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint"
  "slot_of"
  "this use reads lent#0 after a call of .* with lent#0, which can move it")
fixy_neg_compile_test(neg_mint_merge_body_looks_at_the_consumer
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "It takes the object by reference and the list of the rights by value")
fixy_neg_compile_test(neg_mint_merge_body_looks_at_the_pool
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "It takes the object by reference and the list of the rights by value")
# The facts of a part (foundation/alloc/PlaceFacts.h).  A shape whose channel states no facts, or no
# bound of its contents, gets no scope.
fixy_neg_compile_test(neg_mint_merge_shape_with_no_facts
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "the channel of this shape states no bound of its contents")
fixy_neg_compile_test(neg_mint_merge_shape_with_no_bound
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "the channel of this shape states no bound of its contents")
fixy_neg_compile_test(neg_mint_chunk_loop_shape_with_no_facts
  "use of deleted function .void fixy::concurrent::mint_chunk_loop\\("
  "the channel of this shape states no bound of its contents")
fixy_neg_compile_test(neg_mint_broadcast_shape_with_no_facts
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "the channel of this shape states no bound of its contents")
fixy_neg_compile_test(neg_merge_late_producer
  "no matching function for call to .with_producer\\(fixy::concurrent::MergeChannel<int, "
  "neg_merge_late_producer\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_thread_loses_its_producer
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_merge_producer_discarded
  "the code discards a temporary linear sum, so its payload can drop: .*temporary .foundation::core::Option<fixy::concurrent::MergeProducer<fixy::concurrent::MergeChannel<int, .*>"
  "neg_merge_producer_discarded\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_receive_with_no_arm_for_the_end
  "no matching function for call to .foundation::core::OneOf<int, fixy::concurrent::RingEmpty, fixy::concurrent::StreamEnded>::match\\("
  "neg_merge_receive_with_no_arm_for_the_end\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_send_with_no_arm_for_a_gone_consumer
  "no matching function for call to .foundation::core::OneOf<fixy::concurrent::ItemTaken, fixy::concurrent::LaneFull, fixy::concurrent::ConsumerGone>::match\\("
  "neg_merge_send_with_no_arm_for_a_gone_consumer\\.cpp:[0-9]+:[0-9]+: error")

# The pool of a merge channel.  No thread and no code loses a pool, a pool with no name gives nothing,
# the proof of a late producer is no proof of its pool, and the proof of a withdrawal opens nobody and
# drains no other channel.
fixy_neg_compile_test(neg_merge_thread_loses_its_pool
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_merge_thread_gives_the_proof_of_a_late_producer
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_merge_pool_split_discarded
  "ignoring return value of .fixy::concurrent::ProducerPool<Channel, How>::Child fixy::concurrent::ProducerPool<Channel, How>::split\\(\\) &"
  "neg_merge_pool_split_discarded\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_pool_with_no_name_opens
  "use of deleted function .void fixy::concurrent::ProducerPool<Channel, How>::open\\(foundation::effects::cap::Nondet\\) &&"
  "this pool ends with the expression, and the channel still counts it")
fixy_neg_compile_test(neg_merge_pool_with_no_name_splits
  "use of deleted function .fixy::concurrent::ProducerPool<Channel, How>::Child fixy::concurrent::ProducerPool<Channel, How>::split\\(\\) &&"
  "this pool ends with the expression, and the channel still counts it")
fixy_neg_compile_test(neg_merge_withdrawal_with_no_arm_for_the_pool
  "no matching function for call to .foundation::core::OneOf<fixy::concurrent::ProducersAtRest<fixy::concurrent::ProducerPool<.*::match\\("
  "neg_merge_withdrawal_with_no_arm_for_the_pool\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_opens_from_a_withdrawn_pool
  "class fixy::concurrent::ProducersAtRest<.*has no member named .open."
  "neg_merge_opens_from_a_withdrawn_pool\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_proof_drains_a_different_channel
  "no matching function for call to .fixy::concurrent::ProducersAtRest<.*::receive\\("
  "neg_merge_proof_drains_a_different_channel\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_join_count_past_the_lanes
  "no matching function for call to .fixy::concurrent::JoinCount<\\(fixy::concurrent::LaneCount\\)4>::constant<3, 2>\\(\\)"
  "First <= Lanes")
fixy_neg_compile_test(neg_parked_merge_pool_close_without_a_context
  "no matching function for call to .fixy::concurrent::ProducerPool<fixy::concurrent::ParkedMergeChannel<.*::close\\(\\)"
  "neg_parked_merge_pool_close_without_a_context\\.cpp:[0-9]+:[0-9]+: error")

# The merge channel of Boxes.  The mint asks what happens to a Box that is left, and no door
# loses a Box, gives it two holders or takes an object with a borrow.
fixy_neg_compile_test(neg_mint_merge_box_with_no_taker_of_the_rest
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "so a channel of Boxes asks what happens to a Box that is left")
fixy_neg_compile_test(neg_mint_merge_box_taker_takes_a_reference
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "on_rest takes a Box by value or by &&, gives void, is noexcept and holds no linear value")
fixy_neg_compile_test(neg_mint_merge_box_taker_keeps_a_view_in_a_capture
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "no capture of it can store a borrow outside the call or for its next call")
fixy_neg_compile_test(neg_mint_merge_box_taker_keeps_its_box_in_an_object_outside
  "use of deleted function .void fixy::concurrent::mint_merge\\("
  "no capture of it can store a borrow outside the call or for its next call")
fixy_neg_compile_test(neg_merge_box_send_answer_discarded
  "the code discards a temporary linear sum, so its payload can drop: .*temporary .foundation::core::OneOf<fixy::concurrent::ItemTaken, fixy::concurrent::GivenBack<"
  "neg_merge_box_send_answer_discarded\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_box_batch_receive
  "no matching function for call to .fixy::concurrent::MergeConsumer<fixy::concurrent::MergeChannel<foundation::core::Box<int"
  "neg_merge_box_batch_receive\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_box_of_a_borrow
  "required for the satisfaction of .MergeItem<T>. .with T = foundation::core::Box<Letter"
  "neg_merge_box_of_a_borrow\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_merge_box_of_a_linear_object
  "required for the satisfaction of .MergeItem<T>. .with T = foundation::core::Box<foundation::core::Hole<8, 8"
  "neg_merge_box_of_a_linear_object\\.cpp:[0-9]+:[0-9]+: error")

# The mint of a broadcast channel.  No end fits another channel, no side opens a second time, and
# no thread and no code loses an end.
fixy_neg_compile_test(neg_broadcast_end_enters_a_second_mint
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "It reaches none by a reference that can consume it, and no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_scope_owned_slot_carries_a_view_out
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_broadcast_consumer_of_another_channel
  "no matching function for call to .fixy::concurrent::BroadcastConsumer<fixy::concurrent::BroadcastChannel<int, "
  "neg_broadcast_consumer_of_another_channel\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_broadcast_late_consumer
  "no matching function for call to .with_consumer\\(fixy::concurrent::BroadcastChannel<int, "
  "neg_broadcast_late_consumer\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_broadcast_second_producer
  "is private within this context"
  "neg_broadcast_second_producer\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_broadcast_consumer_discarded
  "the code discards a temporary linear sum, so its payload can drop: .*temporary .foundation::core::Option<fixy::concurrent::BroadcastConsumer<fixy::concurrent::BroadcastChannel<int, .*>"
  "neg_broadcast_consumer_discarded\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_broadcast_thread_loses_its_consumer
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_mint_broadcast_result_holds_the_producer
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_mint_broadcast_body_stores_the_channel
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_broadcast_body_looks_at_the_producer
  "use of deleted function .void fixy::concurrent::mint_broadcast\\("
  "It takes the object by reference and the list of the rights by value")
fixy_neg_compile_test(neg_broadcast_of_a_box
  "required for the satisfaction of .BroadcastValue<T>. .with T = foundation::core::Box<int"
  "neg_broadcast_of_a_box\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_farm_worker_loses_one_end
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "For a Record of rights, return a Record with the proof of each part")

# The loop of chunks.  No code outside of a body reaches a chunk, no side opens a second time, and no
# content and no side ends with no mark.
fixy_neg_compile_test(neg_mint_chunk_loop_body_stores_the_loop
  "use of deleted function .void fixy::concurrent::mint_chunk_loop\\("
  "no capture of it can store a borrow outside the call")
fixy_neg_compile_test(neg_mint_chunk_loop_result_holds_the_writer
  "use of deleted function .void fixy::concurrent::mint_chunk_loop\\("
  "Its result holds no right and no borrow, because the object ends with the call")
fixy_neg_compile_test(neg_chunk_read_keeps_the_view
  "no matching function for call to .fixy::concurrent::ChunkReader<fixy::concurrent::ChunkLoop<int, .*>::try_read\\("
  "neg_chunk_read_keeps_the_view\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_read_inside_a_read
  "no matching function for call to .fixy::concurrent::ChunkReader<fixy::concurrent::ChunkLoop<int, .*>::try_read\\("
  "neg_chunk_read_inside_a_read\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_content_inside_a_content
  "no matching function for call to .fixy::concurrent::ChunkWriter<fixy::concurrent::ChunkLoop<int, .*>::write_content\\("
  "neg_chunk_content_inside_a_content\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_writer_closes_inside_a_content
  "no matching function for call to .fixy::concurrent::ChunkWriter<fixy::concurrent::ChunkLoop<int, .*>::write_content\\("
  "neg_chunk_writer_closes_inside_a_content\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_put_inside_a_made_item
  "no matching function for call to .fixy::concurrent::ContentSink<fixy::concurrent::ChunkLoop<int, .*>::put_each\\("
  "neg_chunk_put_inside_a_made_item\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_sink_kept_past_its_content
  "no matching function for call to .fixy::concurrent::ChunkWriter<fixy::concurrent::ChunkLoop<int, .*>::write_content\\("
  "neg_chunk_sink_kept_past_its_content\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_loop_second_writer
  "a loop of chunks has one writer"
  "neg_chunk_loop_second_writer\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_loop_second_reader
  "is private within this context"
  "neg_chunk_loop_second_reader\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_read_forgets_the_cut
  "no matching function for call to .foundation::core::OneOf<fixy::concurrent::ContentWhole, fixy::concurrent::ContentCut, fixy::concurrent::StreamEnded>::match\\("
  "neg_chunk_read_forgets_the_cut\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_chunk_thread_loses_its_reader
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_chunk_loop_of_a_borrow
  "required for the satisfaction of .ChunkItem<T>. .with T = Letter"
  "neg_chunk_loop_of_a_borrow\\.cpp:[0-9]+:[0-9]+: error")

# ── The marked link and the wait door of one posted link ──────────────
#
# test_marked_link gives each state of the word its arm, moves a slot from a
# mark to a link and back, and posts a request to a reader thread that answers
# through the link, clears the slot and signals the end.  A refused compare
# calls no wait, and a wait that returns while the slot still names the
# request ends the process.  The door refuses a posted temporary and a wait
# body that stores a borrow outside its frame.  The link refuses a class that
# states no brand, and marks that do not fit below the alignment of the target.
fixy_test(test_marked_link)
set_tests_properties(test_marked_link PROPERTIES PROCESSORS 2)
fixy_neg_compile_test(neg_post_and_wait_temporary
  "use of deleted function .void foundation::core::post_and_wait\\("
  "a posted link of a temporary names an object that ends at the end of the full expression")
fixy_neg_compile_test(neg_post_and_wait_over_a_link
  "use of deleted function .void foundation::core::post_and_wait\\("
  "the expected word of a post can be the link of another poster, whose object the reader did not take")
fixy_neg_compile_test(neg_post_and_wait_storing_wait
  "no matching function for call to .post_and_wait"
  "required for the satisfaction of .PostWait<")
fixy_neg_compile_test(neg_marked_link_unbranded
  "template constraint failure for .template<class T, class Mark>  requires  MarkedLinkTarget<T, Mark> class foundation::core::MarkedLink."
  "required for the satisfaction of .IsBranded<T>. \\[with T = <unnamed>::Request\\]")
fixy_neg_compile_test(neg_marked_link_arena_brand
  "template constraint failure for .template<class T, class Mark>  requires  MarkedLinkTarget<T, Mark> class foundation::core::MarkedLink."
  "the expression .arena_brand_kind_\\(.*Request.*evaluated to .false.")
fixy_neg_compile_test(neg_marked_link_static_brand
  "template constraint failure for .template<class T, class Mark>  requires  MarkedLinkTarget<T, Mark> class foundation::core::MarkedLink."
  "the expression .\\(brand_statement_v<.*of_object \\[with T = <unnamed>::Request\\]. evaluated to .false.")
fixy_neg_compile_test(neg_marked_link_marks_above_alignment
  "template constraint failure for .template<class T, class Mark>  requires  MarkedLinkTarget<T, Mark> class foundation::core::MarkedLink."
  "the expression .\\(enum_count<Mark>\\) < alignof \\(T\\) \\[with Mark = <unnamed>::TwoMarks. T = <unnamed>::Request\\]. evaluated to .false.")
# Only post_and_wait makes a link of an object.  Each fixture carries the link of a
# local of a body out on a road of its own: the elements of a shard, an object of the
# caller of a frame, a cell of the caller of a grain, and a cell in an input of reads().
foreach(road of_a_shard_local of_a_frame_local of_a_grain_local in_an_input)
  fixy_neg_compile_test(neg_marked_link_${road}
    "error: .static foundation::core::MarkedLink<T, Mark> foundation::core::MarkedLink<T, Mark>::of_\\(const T&\\) \\[with T = stored_borrow_rig::SharedNumber; Mark = foundation::core::NoMark\\]. is private within this context"
    "foundation/core/MarkedLink\\.h:[0-9]+:[0-9]+: note: declared private here")
endforeach()
# A map gives no link back, whoever made it, because a link is no value of a grain.
fixy_neg_compile_test(neg_marked_link_from_a_map
  "no matching function for call to .fixy::concurrent::PoolWorker<2, 0>::reduce_grains<4>\\("
  "required for the satisfaction of .GrainValue<")
# The arms of match give a result that holds no borrow, so no Ref of the
# linked object leaves the match: the object can end after it.
fixy_neg_compile_test(neg_marked_link_match_gives_the_link_out
  "no matching function for call to .foundation::core::MarkedLink<\\{anonymous\\}::Request, foundation::core::NoMark>::match\\("
  "required for the satisfaction of .BorrowsOnlyFromCalls<foundation::linear::lent_result_t<[A-Za-z]+&&> >.")

# ── The snapshot and the single-writer many-reader channel ────────────
#
# A seqlock snapshot publishes one value to many readers, and the channel
# over it gives one linear writer and a pool of reader shares.  The session
# test starts up to 16 reader threads that read in a loop while the writer
# publishes, and PROCESSORS gives that count to CTest.
fixy_test(test_concurrent_snapshot)
fixy_test(test_concurrent_swmr_session)
set_tests_properties(test_concurrent_swmr_session PROPERTIES PROCESSORS 16)

# The writer door takes the writer permission of a session of the SWMR
# shape, and the reader door lends from a session that can change.
fixy_neg_compile_test(neg_swmr_session_writer_wrong_permission_tag
  "no matching function for call to .with_writer\\(swmr_writer_tag_fixture::Swmr&, foundation::permissions::Permission<swmr_writer_tag_fixture::ReaderTag, "
  "no known conversion for argument 2 from .foundation::permissions::Permission<swmr_writer_tag_fixture::ReaderTag, .* to .foundation::permissions::Permission<swmr_writer_tag_fixture::WriterTag, ")
# The session names the brand of its writer root, so a writer root minted
# at another site does not become a second writer.  The conversion names
# one tag on the two sides, so only the brand refuses it.
fixy_neg_compile_test(neg_swmr_session_writer_other_brand
  "no matching function for call to .with_writer\\(swmr_writer_brand_fixture::Swmr&, foundation::permissions::Permission<swmr_writer_brand_fixture::WriterTag, "
  "no known conversion for argument 2 from .foundation::permissions::Permission<swmr_writer_brand_fixture::WriterTag, foundation::permissions::<lambda\\(\\)> >. to .foundation::permissions::Permission<swmr_writer_brand_fixture::WriterTag, foundation::permissions::<lambda\\(\\)> >&&.")
fixy_neg_compile_test(neg_swmr_session_writer_non_surface
  "no matching function for call to .with_writer\\(swmr_writer_surface_fixture::NotAChannel&, "
  "satisfaction of .SwmrSessionSurface<Swmr>. .with Swmr = swmr_writer_surface_fixture::NotAChannel."
  "the required expression .session.writer\\(key, std::move\\(token\\)\\). is invalid")
fixy_neg_compile_test(neg_swmr_session_reader_non_surface
  "no matching function for call to .with_reader\\(const fixy::TestRunnerCtx&, int&, "
  "satisfaction of .SwmrSessionSurface<Swmr>. .with Swmr = int.")
fixy_neg_compile_test(neg_swmr_session_reader_const_channel
  "no matching function for call to .with_reader\\(const fixy::TestRunnerCtx&, std::add_const_t<fixy::channels::swmr_session::SwmrSession<int, swmr_reader_const_fixture::WriterTag"
  "satisfaction of .SwmrSessionSurface<Swmr>. .with Swmr = const fixy::channels::swmr_session::SwmrSession<int, swmr_reader_const_fixture::WriterTag"
  "the required expression .session.reader\\(key, ctx\\). is invalid")
# The lend of a reader share and the read with no wait take Nondet, so a
# context with no Nondet and a call with no tag fail.
fixy_neg_compile_test(neg_swmr_session_reader_ctx_without_nondet
  "no matching function for call to .with_reader\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >&, swmr_reader_nondet_fixture::Swmr&, "
  "required for the satisfaction of .PoolCtx<typename Swmr::reader_tag, Ctx>."
  "CtxOwnsCapability<CtxT, foundation::effects::Effect::Nondet>")
fixy_neg_compile_test(neg_swmr_session_try_load_without_nondet
  "no matching function for call to .fixy::channels::swmr_session::ReaderHandle<.*>::try_load\\(\\)."
  "candidate expects 1 argument, 0 provided")

# Each session mint takes the handle of its own role, by move.
fixy_neg_compile_test(neg_swmr_session_writer_session_reader_handle
  "no matching function for call to .mint_writer_runtime_session<swmr_writer_session_role_fixture::Swmr>"
  "satisfaction of .CtxFitsSwmrWriterSession<[A-Za-z]+, [A-Za-z]+, [A-Za-z]+>."
  "satisfaction of .SwmrWriterHandleOf<Swmr, Handle>. .with Swmr = .*Handle = fixy::channels::swmr_session::ReaderHandle<")
fixy_neg_compile_test(neg_swmr_session_writer_session_lvalue_handle
  "no matching function for call to .mint_writer_runtime_session<swmr_writer_session_lvalue_fixture::Swmr>"
  "satisfaction of .CtxFitsSwmrWriterSession<[A-Za-z]+, [A-Za-z]+, [A-Za-z]+>."
  "satisfaction of .SwmrWriterHandleOf<Swmr, Handle>. .with Swmr = .*Handle = fixy::channels::swmr_session::WriterHandle<.*>&.")
fixy_neg_compile_test(neg_swmr_session_reader_session_writer_handle
  "no matching function for call to .mint_reader_runtime_session<swmr_reader_session_role_fixture::Swmr>"
  "satisfaction of .CtxFitsSwmrReaderSession<[A-Za-z]+, [A-Za-z]+, [A-Za-z]+>."
  "satisfaction of .SwmrReaderHandleOf<Swmr, Handle>. .with Swmr = .*Handle = fixy::channels::swmr_session::WriterHandle<")
fixy_neg_compile_test(neg_swmr_session_reader_session_lvalue_handle
  "no matching function for call to .mint_reader_runtime_session<swmr_reader_session_lvalue_fixture::Swmr>"
  "satisfaction of .CtxFitsSwmrReaderSession<[A-Za-z]+, [A-Za-z]+, [A-Za-z]+>."
  "satisfaction of .SwmrReaderHandleOf<Swmr, Handle>. .with Swmr = .*Handle = fixy::channels::swmr_session::ReaderHandle<.*>&.")
# The read of a reader session takes the tag of Nondet from the context of
# the step, so the mint refuses a context with no Nondet.
fixy_neg_compile_test(neg_swmr_session_reader_session_without_nondet
  "no matching function for call to .mint_reader_runtime_session<swmr_reader_session_nondet_fixture::Swmr>"
  "CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>")
# The writer end is the one writer of the snapshot of its session, so a copy
# of the writer handle does not compile.
fixy_neg_compile_test(neg_swmr_session_second_writer_handle
  "use of deleted function .fixy::channels::swmr_session::WriterHandle<Swmr, Scope>::WriterHandle\\(const fixy::channels::swmr_session::WriterHandle<Swmr, Scope>&\\)"
  "a writer handle owns the linear writer permission")

# ── The handle poles and the stage shape ──────────────────────────────
#
# Which pole of a channel a handle is, and what shape a pipeline-stage
# body has.  fixy/concurrent/HandleTraits.h and StageShape.h are beside
# the channels whose handles they read.
fixy_test(test_handle_traits)
fixy_test(test_stage_shape)

# Each pole's value alias is constrained on its own predicate.  Both
# probes hold the member the predicate wants, with exactly the right
# signature, and are refused for holding the opposite pole's member as
# well — so nothing decides which pole they are.  The two families
# exclude on different member pairs, try_push against try_pop and publish
# against load, so a dropped check in one leaves the other's fixture
# green.
fixy_neg_compile_test(neg_handle_traits_consumer_value_on_non_handle
  "template constraint failure"
  "the expression .is_consumer_handle_v<T> \\[with T = <unnamed>::both_poles\\]. evaluated to .false.")
fixy_neg_compile_test(neg_handle_traits_swmr_writer_value_on_non_writer
  "template constraint failure"
  "the expression .is_swmr_writer_v<T> \\[with T = <unnamed>::both_swmr_poles\\]. evaluated to .false.")

# The three stage-shape extractors are each constrained on PipelineStage.
# The input fixture probes a function of plain ints; the output fixture
# probes a function whose parameters are the right handles as non-const
# rvalue references, with only the data-flow order reversed, which is the
# sharper case; the value-preserving fixture probes a nullary, where an
# unconstrained comparison would answer true because void equals void.
fixy_neg_compile_test(neg_stage_shape_input_value_on_non_stage
  "template constraint failure"
  "required for the satisfaction of .PipelineStage<FnPtr>. \\[with FnPtr = &not_a_stage\\(int, int\\)\\]")
fixy_neg_compile_test(neg_stage_shape_output_value_on_non_stage
  "template constraint failure"
  "the expression .fixy::concurrent::StageArity<FnPtr>::ordered \\[with FnPtr = &producer_first\\(<unnamed>::fake_producer<int>&&, <unnamed>::fake_consumer<int>&&\\)\\]. evaluated to .false.")
fixy_neg_compile_test(neg_stage_shape_value_preserving_on_non_stage
  "use of invalid variable template"
  "the expression .\\(arity_v<FnPtr>\\) >= 2 \\[with FnPtr = &nullary_body\\(\\)\\]. evaluated to .false.")

# ── The payload row is fail-closed ────────────────────────────────────
#
# The extractor is entirely compile-time.  This test compiles its
# static_assert wall and pins the three roster cardinalities, so a new
# payload family is an edit in two places that a reviewer sees.
fixy_test(test_payload_row)
#
# An empty row means "needs no capability".  A primary template that
# answered Row<> for a payload that nobody classified would let an
# unrecognised wrapper satisfy each context.  The primary is a
# static_assert, and these two fixtures stand on it.  The first probes a
# wrapper that holds an int, where Row<> is right for the wrong reason.
# The second probes the same wrapper around a computation engaged at
# Row<Bg>, where Row<> lets a foreground context admit a background
# effect.  A check that read the contents of the wrapper and not its
# family would pass the first and fail the second, so both are
# necessary.  The type arrives in the substitution note, which the
# fixture source does not contain.
fixy_neg_compile_test(neg_payload_row_unclassified_wrapper
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "with T = \\{anonymous\\}::UnclassifiedWrapper<int>")
fixy_neg_compile_test(neg_payload_row_unclassified_hides_effect
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "with T = \\{anonymous\\}::UnclassifiedWrapper<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int> >")
#
# A plain class is read for what it holds, so an unrostered wrapper in a
# member is refused as it is at the root.  The second regex is the
# refused type as the text of the assertion names it, which the
# instantiation note for payload_row<T> does not.
fixy_neg_compile_test(neg_payload_row_member_hides_unclassified
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "The refused type: \\{anonymous\\}::UnclassifiedWrapper<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int> >")
# An Option holds its payload by value, so the walk reads it.  A message that
# holds an Option of a Ref holds a borrow of an object that no part of the
# message owns, and the walk refuses the Ref where it reaches it.
fixy_neg_compile_test(neg_payload_row_option_of_a_ref
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "The refused type: foundation::core::Ref<int")
# A keyed holder hides its owner and adds no answer of its own.  A message
# whose holder holds an array of an unrostered wrapper is refused where the
# walk reaches the wrapper, as an array with no holder is.
fixy_neg_compile_test(neg_payload_row_holder_hides_unclassified
  "static assertion failed: payload_row<T>: T is, or holds, a type this extractor cannot classify"
  "The refused type: \\{anonymous\\}::UnclassifiedWrapper<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int> >")

# ── The machine topology ──────────────────────────────────────────────
#
# The sysfs probe Pipeline::run reads for its cache sizes and its
# affinity.  The machine under test is unknown, so every assertion is
# structural: it bounds a value or relates two, and never pins a number.
fixy_test(test_topology)
# The planted sysfs trees of the packages.  test/CMakeLists.txt plants the
# tree of two sockets.  The tree of one L3 group whose two CPUs name the
# packages 0 and 1 holds facts that the probe refuses.
set(_split_l3_root "${CMAKE_CURRENT_BINARY_DIR}/sysfs_split_l3_group")
crucible_planted_sysfs_cpu("${_split_l3_root}" 0 0 0 "0-1")
crucible_planted_sysfs_cpu("${_split_l3_root}" 1 1 0 "0-1")
target_compile_definitions(test_topology PRIVATE TWO_PACKAGE_SYSFS_ROOT="${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}"
                                                 SPLIT_L3_SYSFS_ROOT="${_split_l3_root}")
# The facts of the CPU map on planted trees of each shape of host: the caches
# of each level for each group, the dies, the clusters, the traits of each
# core, the present CPUs and the pages.
fixy_test(test_topology_shapes)
# The system calls of one load of the topology of the host, which a traced child
# makes: one file for each group of the host, and not each file of each CPU.
fixy_test(test_topology_load_calls)
# The calibrated profile of a host: the defaults of the facts, the round trip
# of a profile through its text, the refusal of a stale, old or cut text, the
# load of a kept file, the identity that moves with each fact, the trust of a
# profile, the L3 group level of a matrix, and the directory and the load of
# the profile of a user.
fixy_test(test_host_profile)
# A host that refuses each take of a listing, of the probe of a tree and of a
# profile in turn.  The wrappers stand before the take of the heap that can refuse
# and its second request.  Each name is the symbol of its door, so a door with
# another signature fails the test.
fixy_test(test_host_facts_refused)
foreach(_door
    _ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE)
  target_link_options(test_host_facts_refused PRIVATE "-Wl,--wrap=${_door}")
endforeach()
# The trust of the machine model in each level of the topology: one CPU of
# each core for a trusted SMT level, and each CPU for one that is not.
fixy_test(test_machine_model)
# The load of the host profile of the process: the trust of the host in the
# cell of the rule, and the wake cost of the process from the futex wake of
# the kept profile.  The test writes the profile into a temporary directory
# of its own and gives that directory to the load.  The load keeps one profile
# for each process, so the profile with a futex-wake line, the profile with
# none and the load with no directory are three parts.  The part count must
# be kParts of the test.
fixy_parted_test(test_host_profile_load 3)

# Topology::probe_tree reads a sysfs tree under another root, and only a
# context that owns the Test capability reaches it.
fixy_neg_compile_test(neg_topology_probe_tree_needs_test_ctx
  "no matching function for call to .fixy::topology::Topology::probe_tree\\("
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")

# ── The stage and the pipeline ────────────────────────────────────────
#
# Stage.h and Pipeline.h carry their type-level claims as static
# assertions, so the two tests below are the parts only a constructed
# run can show: which thread each stage body ran on, and that a
# branching graph runs every stage exactly once.
fixy_test(test_pipeline_dispatch)
fixy_test(test_pipeline_dag)

# The room that the proof of a loop counts for a channel: the longest period that
# the proof admits goes through on a real wire, on real lanes and on a real merge.
fixy_test(test_loop_room)

# The CPUs of the stages of a threaded run: the order of the candidates and
# the claims, on a planted tree of eight CPUs in two cache clusters of four,
# and two threaded runs at the same time on the host.
set(_stage_cpus_root "${CMAKE_CURRENT_BINARY_DIR}/sysfs_stage_cpus")
foreach(_cpu RANGE 0 3)
  crucible_planted_sysfs_cpu("${_stage_cpus_root}" ${_cpu} 0 ${_cpu} "0-3")
endforeach()
foreach(_cpu RANGE 4 7)
  crucible_planted_sysfs_cpu("${_stage_cpus_root}" ${_cpu} 0 ${_cpu} "4-7")
endforeach()
fixy_test(test_stage_cpus)
target_compile_definitions(test_stage_cpus PRIVATE STAGE_CPUS_SYSFS_ROOT="${_stage_cpus_root}")
# No stage of a threaded run claims the CPU of the producer that feeds the
# run, on the same planted tree, and a host with no CPU beside the producer
# leaves the stages unpinned.
fixy_test(test_stage_placement)
target_compile_definitions(test_stage_placement PRIVATE STAGE_CPUS_SYSFS_ROOT="${_stage_cpus_root}")
# The real threads of the stages of a run keep the node of the thread that feeds the
# run, on a planted host of sixteen CPUs that the process loads as its own.  A mask of
# fewer CPUs skips the test.
fixy_test(test_stage_threads)
set_property(TEST test_stage_threads PROPERTY SKIP_RETURN_CODE 77)
# The places of the threads that talk, on planted trees of two nodes with two L3 groups
# each.
fixy_test(test_thread_places)
# The mask of a starter during its starts, on a kernel of the test whose cpuset changes.
fixy_test(test_starter_mask)
# The real threads of run_joined whose bodies talk, on the planted host of sixteen CPUs.
fixy_test(test_talking_threads)
set_property(TEST test_talking_threads PROPERTY SKIP_RETURN_CODE 77)
# The masks of a stage take the group and then the node, each of its own type.
fixy_neg_compile_test(neg_stage_masks_in_the_wrong_order
  "cannot convert .const fixy::concurrent::NodeCpus. to .long unsigned int. in initialization"
  "cannot convert .const foundation::algebra::lattices::AffinityMask. to .long unsigned int. in initialization")
# A claim of the CPUs of a run is the one owner of its CPUs: it has no copy,
# and no code outside a claim gives a CPU back to the table.
fixy_neg_compile_test(neg_stage_cpu_claim_copy
  "use of deleted function"
  "a claim is the one owner of its CPUs, and a copy would give them back two times")
fixy_neg_compile_test(neg_stage_cpus_give_back_outside_a_claim
  "is private within this context"
  "give_back_\\(foundation::algebra::lattices::CpuIndex\\)")

# The nine refusals of mint_stage and of the stage it returns.  Every
# second regex is a string the compiler emits and the fixture source
# does not: a satisfaction note naming the conjunct, a substitution with
# the anonymous-namespace prefix the source never writes, or a
# constructor rendered with parentheses where the source spells braces.
#
# The first three separate the shape gate from the context gate: a body
# with no producer slot fails where the factory's own signature names
# that slot, so the refusal is an arity bound rather than a concept.
fixy_neg_compile_test(neg_stage_mint_body_not_a_stage
  "no matching function for call to .mint_stage<\\{anonymous\\}::consumer_only>"
  "I < foundation::reflect::signature_traits<FnPtr>::arity \\[with I = 1. FnPtr = &consumer_only")
fixy_neg_compile_test(neg_stage_mint_ctx_not_a_ctx
  "no matching function for call to .mint_stage<\\{anonymous\\}::pass_through>\\(int&"
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = int\\]"
  "is_ctx\\(.* \\[with T = int\\]. evaluated to .false.")

# The row gate, one fixture per direction and one for both at once.
# The gate is a conjunction and the compiler reports the first conjunct
# that fails, so the both-rows fixture floors on the input conjunct like
# the input fixture; what makes it a distinct cell is the payload pair,
# which its second regex names.  The capability fixture is the fourth
# case because a capability carries the row of the effect it grants
# rather than a row written into a computation.
fixy_neg_compile_test(neg_stage_mint_input_row_not_admitted
  "required for the satisfaction of .StageInputRowAdmitted<FnPtr, Ctx>."
  "FakeConsumer<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::IO>, int> >&&, <unnamed>::FakeProducer<int>&&\\)")
# A bare tag in a member of the payload carries the row of its effect.
fixy_neg_compile_test(neg_stage_payload_holds_a_tag
  "no matching function for call to .mint_stage<neg_stage_payload_holds_a_tag_types::body>"
  "required for the satisfaction of .StageInputRowAdmitted<FnPtr, Ctx>.")
# The same row held in a member of a plain struct payload.
fixy_neg_compile_test(neg_stage_mint_input_member_row_not_admitted
  "required for the satisfaction of .StageInputRowAdmitted<FnPtr, Ctx>."
  "FakeConsumer<<unnamed>::IoPayload>&&, <unnamed>::FakeProducer<int>&&\\)")
fixy_neg_compile_test(neg_stage_mint_output_row_not_admitted
  "required for the satisfaction of .StageOutputRowAdmitted<FnPtr, Ctx>."
  "Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init")
fixy_neg_compile_test(neg_stage_mint_both_rows_not_admitted
  "required for the satisfaction of .StageInputRowAdmitted<FnPtr, Ctx>."
  "FakeProducer<foundation::effects::Computation<foundation::effects::Row<foundation::effects::Effect::Bg>, int> >&&\\). Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg")
fixy_neg_compile_test(neg_stage_mint_capability_payload_not_admitted
  "required for the satisfaction of .StageInputRowAdmitted<FnPtr, Ctx>."
  "FakeConsumer<foundation::effects::Capability<foundation::effects::Effect::Alloc, foundation::effects::Bg> >&&")

# The parameter binding, which is a gate the concept does not make: both
# handles satisfy the shape predicates and only the element type is
# wrong, so the refusal is the argument failing to bind rather than a
# constraint answering false.
fixy_neg_compile_test(neg_stage_mint_handle_type_mismatch
  "no matching function for call to .mint_stage<\\{anonymous\\}::int_to_int>"
  "cannot convert .std::move<\\{anonymous\\}::FakeConsumer<float>&>"
  "to type .std::remove_reference_t<\\{anonymous\\}::FakeConsumer<int>&&>&&.")

# The two disciplines the stage carries after it is minted.
fixy_neg_compile_test(neg_stage_copied
  "use of deleted function"
  "fixy::concurrent::Stage<FnPtr, Ctx>::Stage\\(const fixy::concurrent::Stage<FnPtr, Ctx>&\\)"
  "Stage holds linear Permission tokens via the consumer/producer handles")
fixy_neg_compile_test(neg_stage_run_on_an_lvalue
  "as .this. argument discards qualifiers"
  "candidate 1: .void fixy::concurrent::Stage<FnPtr, Ctx>::run\\(\\) &&")

# The refusals of the pipeline, its graph and its two mints.
# The chain gate has three cells that fail through the same concept and
# are separated by what the fold answered false about: an element that
# is not a stage at all, two stages whose payloads do not meet, and an
# empty pack.
# `pipeline_chain` is reported as `pipeline_chain<Stages ...>` rather than in
# the `remove_cvref<_ArgTypes>` spelling, because mint_pipeline's clause now
# names CtxFitsPipeline and the unwrapping happens at that concept's call
# site.  The second regex of each pair is the discriminating one and did not
# move: IsStage for the non-stage, pipeline_chain_check for the broken chain.
fixy_neg_compile_test(neg_pipeline_mint_not_a_stage
  "required for the satisfaction of .pipeline_chain<Stages \\.\\.\\.>."
  "the expression .\\(IsStage<Stages> && \\.\\.\\.\\).*, int\\}\\].* evaluated to .false.")
# Two stages of one pipeline name two stage brands.
fixy_neg_compile_test(neg_pipeline_two_stages_name_one_brand
  "no matching function for call to .mint_pipeline\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .StagesNameDistinctThreads<Stages \\.\\.\\.>. \\[with Stages = \\{fixy::concurrent::Stage<&int_pass")
# The context of a stage gives its place.  A body under a context that sets no mask
# states one time, with a reason, that the thread keeps the CPUs of its starter, and
# no body under a context that sets a mask states it.
fixy_neg_compile_test(neg_pipeline_stage_states_no_place
  "no matching function for call to .mint_pipeline\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .StagesStateTheirPlace<Stages \\.\\.\\.>. \\[with Stages = \\{fixy::concurrent::Stage<&placed_by_its_context")
fixy_neg_compile_test(neg_pipeline_dag_stage_states_no_place
  "no matching function for call to .mint_pipeline_dag\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .GraphStagesStateTheirPlace<Graph>.")
fixy_neg_compile_test(neg_pipeline_stage_states_its_place_two_times
  "no matching function for call to .mint_pipeline\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .StagesStateTheirPlace<Stages \\.\\.\\.>. \\[with Stages = \\{fixy::concurrent::Stage<&with_two_statements")
fixy_neg_compile_test(neg_pipeline_background_stage_keeps_starter_cpus
  "no matching function for call to .mint_pipeline\\(const fixy::BgDrainCtx&"
  "required for the satisfaction of .StagesStateTheirPlace<Stages \\.\\.\\.>. \\[with Stages = \\{fixy::concurrent::Stage<&against_its_context")
fixy_neg_compile_test(neg_stage_place_with_blank_reason
  "call to non-.constexpr. function"
  "static void fixy::concurrent::detail::StatedReason::reason_is_blank_\\(\\)")
fixy_neg_compile_test(neg_pipeline_mint_chain_break
  "required for the satisfaction of .pipeline_chain<Stages \\.\\.\\.>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeAcrossChannels, 0, 0, 0\\}"
  "&float_to_double\\(<unnamed>::FakeConsumer<float>&&")
# A link of a chain whose input handle states no capacity.  The chain gate
# is the check of the stage graph of the chain, so its refusal names the
# fault, which names the handle, and the place of the link.
fixy_neg_compile_test(neg_pipeline_chain_input_capacity_unstated
  "required for the satisfaction of .pipeline_chain<Stages \\.\\.\\.>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeInputCapacityUnstated, 0, 0, 0\\}")
# One payload on two channels.  The payloads of the two stages agree, so
# only the channel that each end names can refuse the chain.  The two last
# regexes pin the producer on channel A and the consumer on channel B.
fixy_neg_compile_test(neg_pipeline_mint_chain_across_channels
  "required for the satisfaction of .pipeline_chain<Stages \\.\\.\\.>."
  "&writes_a\\(fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::InTag, <unnamed>::FixtureBrand>::ConsumerEnd&&, fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::ATag, <unnamed>::FixtureBrand>::ProducerEnd&&\\)"
  "&drains_b\\(fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::BTag, <unnamed>::FixtureBrand>::ConsumerEnd&&"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeAcrossChannels, 0, 0, 0\\}")
# One payload, one capacity and one tag on two channels.  The roots of the
# two channels come from two call sites, so only the brand of each channel
# can refuse the chain.  The two last regexes pin the tag of channel A on
# the producer and the same tag on the consumer, each with a brand of its
# own site.
fixy_neg_compile_test(neg_pipeline_mint_chain_across_root_sites
  "required for the satisfaction of .pipeline_chain<Stages \\.\\.\\.>."
  "PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::LinkTag, foundation::permissions::\\._anon_[0-9]+>::ProducerEnd&&\\)"
  "&drains_b\\(fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::LinkTag, foundation::permissions::\\._anon_[0-9]+>::ConsumerEnd&&"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeAcrossChannels, 0, 0, 0\\}")
fixy_neg_compile_test(neg_pipeline_mint_empty_pack
  "no matching function for call to .mint_pipeline\\(const fixy::BgDrainCtx&\\)."
  "sizeof \\.\\.\\. \\(Stages \\.\\.\\.\\) >= 1 \\[with Stages = \\{\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_pipeline_mint_ctx_not_a_ctx
  "no matching function for call to .mint_pipeline\\(int&"
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = int\\]"
  "is_ctx\\(.* \\[with T = int\\]. evaluated to .false.")

# The authority to start threads.  A pipeline starts one thread per stage
# unless the cache sizes probed at run time say it fits inline, so the
# context that mints it and the context that runs it must own Bg or Init.
# The foreground context owns neither.  The first fixture is the mint, the
# second is run on a pipeline that a background context minted, and the
# third is the graph mint.
fixy_neg_compile_test(neg_pipeline_mint_ctx_starts_no_threads
  "required for the satisfaction of .CtxStartsStageThreads<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "no matching function for call to .mint_pipeline\\(fixy::HotFgCtx&")
fixy_neg_compile_test(neg_pipeline_run_ctx_starts_no_threads
  "required for the satisfaction of .CtxStartsStageThreads<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "::run\\(fixy::HotFgCtx&\\).")
fixy_neg_compile_test(neg_pipeline_dag_mint_ctx_starts_no_threads
  "required for the satisfaction of .CtxStartsStageThreads<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
  "no matching function for call to .mint_pipeline_dag\\(fixy::HotFgCtx&")

# The coordinator's row admission: the payloads chain and every stage fits
# its own context, and what fails is the union against the context that
# starts them.  The refusal is a constraint.  The third regex keeps this
# fixture honest: it pins the atomic constraint that answered false, so
# deleting the row conjunct from CtxFitsPipeline changes the diagnostic and
# reds the fixture.  Matching only "constraints not satisfied" would pass for
# any of the four conjuncts.
fixy_neg_compile_test(neg_pipeline_mint_row_union_not_admitted
  "constraints not satisfied"
  "required for the satisfaction of .CtxFitsPipeline<"
  "is_subrow\\(.*\\(\\^\\^ typename fixy::concurrent::detail::pipeline_row_union_impl<.*>::type, \\^\\^ typename Ctx::row_type\\).*evaluated to")

# The two disciplines the pipeline carries, as for the stage above.
fixy_neg_compile_test(neg_pipeline_copied
  "use of deleted function"
  "fixy::concurrent::Pipeline<Stages>::Pipeline\\(const fixy::concurrent::Pipeline<Stages>&\\)"
  "Pipeline holds move-only Stages")
fixy_neg_compile_test(neg_pipeline_run_on_an_lvalue
  "as .this. argument discards qualifiers"
  "in call to .foundation::core::Result<foundation::core::Unit, foundation::os::Errno> fixy::concurrent::Pipeline<Stages>::run\\(const RunCtx&, const typename runner_type::thread_names_type&\\) &&")

# The inline opt-in, on three axes.  The first is the claim a stage
# makes about itself: opting in without a stated working set is refused
# where the pipeline forms, because the opt-in means the working set
# fits a private cache and a handle that states none cannot support it.
fixy_neg_compile_test(neg_pipeline_inline_opt_in_without_working_set
  "static assertion failed: Pipeline inline opt-in requires both stage handles to expose "
  "fixy::concurrent::stage_per_call_ws_known_v<fixy::concurrent::Stage<\\{anonymous\\}::body")

# The other two are the compile-time claim asked of a stated cache size,
# and they are two axes rather than two values on one: the oversized
# pipeline is opted in and fails on the size, the tiny one fits in any
# cache and fails on the missing opt-in.  Each floors on its own stage
# body as the compiler renders it, with the working set expanded to a
# literal the fixture source never writes.
fixy_neg_compile_test(neg_pipeline_inline_claim_oversized
  "no matching function for call to .claim_inline<\\{anonymous\\}::HugePipeline>\\(\\)."
  "P::will_run_inline_v<32 \\* <unnamed>::KiB, 1 \\* <unnamed>::MiB>"
  "&heavy\\(<unnamed>::HeavyConsumer<10485760>&&")
fixy_neg_compile_test(neg_pipeline_inline_claim_without_opt_in
  "no matching function for call to .claim_inline<\\{anonymous\\}::TinyPipeline>\\(\\)."
  "P::will_run_inline_v<32 \\* <unnamed>::KiB, 1 \\* <unnamed>::MiB>"
  "&tiny\\(<unnamed>::TinyConsumer<128>&&")

# The graph's well-formedness refusals.  The record of the check is the
# argument of a concept, so each refusal prints the fault, the position of
# the stage or the edge, the port and its count of edges, and the last
# regex of each fixture pins that record.  An edge running backwards is a
# cycle witness.  A graph of three stages with one edge leaves the output
# of the second stage with no edge, and the third stage with none.
fixy_neg_compile_test(neg_pipeline_dag_cyclic_graph
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "fixy::concurrent::EdgePack<fixy::concurrent::StageEdge<1, 0, 0, 0> >"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeRunsBackward, 0, 0, 0\\}")
fixy_neg_compile_test(neg_pipeline_dag_unreachable_stage
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "fixy::concurrent::EdgePack<fixy::concurrent::StageEdge<0, 1, 0, 0> >"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::OutputPortEdgeCount, 1, 0, 0\\}")
# The third refusal: the one edge agrees in payload and joins channel A
# to channel B.  The edge runs forward, so only the channel check can
# refuse it.
fixy_neg_compile_test(neg_pipeline_dag_edge_across_channels
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StagePack<fixy::concurrent::Stage<&writes_a\\(.*<unnamed>::ATag, <unnamed>::FixtureBrand>::ProducerEnd&&\\)"
  "&drains_b\\(fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, <unnamed>::BTag, <unnamed>::FixtureBrand>::ConsumerEnd&&"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeAcrossChannels, 0, 0, 0\\}")
# The fourth refusal: the one edge joins one channel, and its producer states
# a capacity of eight values and its consumer a capacity of four.
fixy_neg_compile_test(neg_pipeline_dag_edge_capacities_disagree
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StagePack<fixy::concurrent::Stage<&build_body\\(stage_loop_fakes::EdgeConsumer<2>&&, stage_loop_fakes::EdgeProducer<3>&&\\)"
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeCapacitiesDisagree, 0, 0, 0\\}")
# The fifth refusal: the one edge joins one channel, and none of its two
# handles states a capacity.
fixy_neg_compile_test(neg_pipeline_dag_edge_capacity_unstated
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeCapacityUnstated, 0, 0, 0\\}")
# The sixth and the seventh refusals: the one edge joins one channel, and
# one of its two handles states no capacity.  The fault names that handle.
fixy_neg_compile_test(neg_pipeline_dag_edge_output_capacity_unstated
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeOutputCapacityUnstated, 0, 0, 0\\}")
fixy_neg_compile_test(neg_pipeline_dag_edge_input_capacity_unstated
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::EdgeInputCapacityUnstated, 0, 0, 0\\}")
# The marked system of a graph (the marked system of fixy/concurrent/
# StageNet.h): the handle of an input end states no capacity.
fixy_neg_compile_test(neg_stage_graph_input_end_states_no_capacity
  "static assertion failed: stage graph: the handle of input 0 of stage 0, an input end of the graph, states no capacity\\."
  "neg_stage_graph_input_end_states_no_capacity\\.cpp:[0-9]+:[0-9]+: +required from here")

# The port check.  The first stage and the last stage are the ends of the
# graph, and each other port has exactly one edge.  The four fixtures are
# the four cells: an input or an output, with no edge or with two edges.
# A fan-out stage sends a value to two stages, and a fan-in stage reads
# two channels.
fixy_neg_compile_test(neg_pipeline_dag_input_port_without_edge
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::InputPortEdgeCount, 1, 1, 0\\}")
fixy_neg_compile_test(neg_pipeline_dag_input_port_with_two_edges
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::InputPortEdgeCount, 1, 0, 2\\}")
fixy_neg_compile_test(neg_pipeline_dag_output_port_without_edge
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::OutputPortEdgeCount, 0, 1, 0\\}")
fixy_neg_compile_test(neg_pipeline_dag_output_port_with_two_edges
  "required for the satisfaction of .StageGraphWellFormed<Graph>."
  "StageGraphCheck\\{fixy::concurrent::StageGraphFault::OutputPortEdgeCount, 0, 0, 2\\}")

# The dag mint's two clauses, in order: the graph is a graph at all, and
# the supplied pack is the graph's own stage pack.  The second fixture's
# graph is well formed, so only the pack clause can be what refuses.
fixy_neg_compile_test(neg_pipeline_dag_mint_not_a_graph
  "required for the satisfaction of .CtxFitsPipelineDagMint<Ctx, Graph, Stages \\.\\.\\.>."
  "required for the satisfaction of .StageGraphWellFormed<Graph>. \\[with Graph = int\\]")
fixy_neg_compile_test(neg_pipeline_dag_mint_stage_pack_mismatch
  "required for the satisfaction of .graph_stage_pack_is<Graph, Stages \\.\\.\\.>."
  "Graph = fixy::concurrent::StageGraph<fixy::concurrent::StagePack<fixy::concurrent::Stage<&pass_through")

# The door of a loop (the loop of fixy/concurrent/StageNet.h), each on a loop
# of test/fixy/stage_loop_fakes.h with one wrong end: an end wired to the
# wrong mailbox, a lock with a lost end, a foreground that waits before it
# records, a done mark that no process takes, a wait inside a bracket of the
# writer and inside a read, a write inside a read, a send that states no
# capacity, and two ends of one channel that state two capacities.
# test_pipeline_dag.cpp admits each loop with the right end.  The door over the
# arms (the arms) refuses two arms that state two capacities of one channel and
# two arms that name two writers of one lock.
fixy_neg_compile_test(neg_stage_loop_wrong_mailbox
  "static assertion failed"
  "loop: one period changes the count of the messages in 'channel 1': 1 sends and 0 receives\\."
  "neg_stage_loop_wrong_mailbox\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_token_left_behind
  "static assertion failed"
  "loop: one period changes the count of the messages in 'channel 6': 1 sends and 0 receives\\.  Each period gives back the marking that it starts from"
  "neg_stage_loop_token_left_behind\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_writer_waits_in_bracket
  "static assertion failed"
  "loop: 'foreground' waits on 'channel 1' before it leaves its bracket of 'lock 0'\\."
  "neg_stage_loop_writer_waits_in_bracket\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_reader_waits_in_bracket
  "static assertion failed"
  "loop: 'publish' waits on 'channel 4' before it leaves its bracket of 'lock 0'\\."
  "neg_stage_loop_reader_waits_in_bracket\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_lost_lock_end
  "static assertion failed"
  "loop: the processes that write the lock 'lock 0': 1, the processes that read it and do not write it: 0\\."
  "neg_stage_loop_lost_lock_end\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_waits_first
  "static assertion failed"
  "liveness: a cycle of waits holds no token: foreground receives 'channel 0' step 0 <- publish sends 'channel 0' step 0 <- publish receives 'channel 4' step 0"
  "neg_stage_loop_waits_first\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_writer_inside_read
  "static assertion failed"
  "loop: 'publish' writes 'lock 1' inside its read of 'lock 0'\\.  A read of a sequence lock can run again"
  "neg_stage_loop_writer_inside_read\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_send_states_no_capacity
  "static assertion failed"
  "loop: 'build' sends into 'channel 4' through an end that states no capacity\\.  Each end of a channel in a loop states its capacity"
  "neg_stage_loop_send_states_no_capacity\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_capacity_disagrees
  "static assertion failed"
  "loop: the ends of 'channel 4' state two capacities: 8 and 4\\."
  "neg_stage_loop_capacity_disagrees\\.cpp:[0-9]+:[0-9]+: +required from here")

# The sure room of a channel (the marked system): no place that the receiver still
# holds back, and no cell of the lane of another producer.
fixy_neg_compile_test(neg_stage_loop_counts_a_place_held_back
  "static assertion failed"
  "liveness: a cycle of waits holds no token: sender sends 'channel 0' step 8 <- receiver receives 'channel 0' step 1 <- receiver receives 'channel 1' step 0"
  "neg_stage_loop_counts_a_place_held_back\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_counts_another_lane
  "static assertion failed"
  "liveness: a cycle of waits holds no token: sender sends 'channel 0' step 5 <- receiver receives 'channel 0' step 1 <- receiver receives 'channel 1' step 0"
  "neg_stage_loop_counts_another_lane\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_states_no_room
  "static assertion failed"
  "loop: 'sender' sends into 'channel 0', which states a capacity and no sure room\\."
  "neg_stage_loop_states_no_room\\.cpp:[0-9]+:[0-9]+: +required from here")

# Loops that share the places of a memory part: a second content in one place, and a region
# that ends only after the next one started.  Then a stage whose loop does not hold its wait
# on a cell.
fixy_neg_compile_test(neg_stage_loop_second_content
  "static assertion failed"
  "liveness: a cycle of waits holds no token: foreground sends 'channel 0' step 1 <- foreground receives 'channel 0' step 0\\."
  "neg_stage_loop_second_content\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_lease_until_flush
  "static assertion failed"
  "liveness: a cycle of waits holds no token: foreground sends 'channel 0' step 1 <- publish receives 'channel 0' step 0"
  "neg_stage_loop_lease_until_flush\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_unseen_wait
  "static assertion failed"
  "loop: the stage of 'build' waits on a cell, and the process has no receive from it\\."
  "neg_stage_loop_unseen_wait\\.cpp:[0-9]+:[0-9]+: +required from here")

# A cell whose send waits for nothing: the order from each receive to the next send,
# and one sender for the cell.
fixy_neg_compile_test(neg_stage_loop_replaces_a_signal
  "static assertion failed"
  "order: sender sends 'channel 0' step 1 with no wait, and nothing makes sure that receiver took step 0 first\\."
  "neg_stage_loop_replaces_a_signal\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_two_senders_of_a_flag
  "static assertion failed"
  "liveness: the send side of channel 'channel 0' is held by 'sender' and by 'second sender'\\."
  "neg_stage_loop_two_senders_of_a_flag\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_arms_disagree_on_capacity
  "static assertion failed"
  "arms: in arm 0 an end of 'channel 4' states the capacity 8, and in arm 1 an end of it states 4\\."
  "neg_stage_loop_arms_disagree_on_capacity\\.cpp:[0-9]+:[0-9]+: +required from here")

fixy_neg_compile_test(neg_stage_loop_arms_disagree_on_writer
  "static assertion failed"
  "arms: in arm 0 'foreground' writes 'lock 0', and in arm 1 'publish' writes it\\."
  "neg_stage_loop_arms_disagree_on_writer\\.cpp:[0-9]+:[0-9]+: +required from here")

# The child door of fixy/os/Process.h: the exit code, the abort and the
# output of a child, an output larger than the report, a Child that no wait
# takes, and the empty Child.  Only a context that owns the Test capability
# starts a child or ends a process with no exit hook.
fixy_test(test_child_process)
# The start of a program: a fork, then the exec of a program with an argument
# list and an environment that the parent built.
fixy_test(test_os_program)
fixy_neg_compile_test(neg_spawn_child_without_test_context
  "no matching function for call to .spawn_child"
  "CtxFitsChildProcess")
fixy_neg_compile_test(neg_exit_now_without_test_context
  "no matching function for call to .exit_now"
  "CtxFitsChildProcess")
# A visit of trace_within that holds a token by value: the linear twin of the
# trace refuses it at the call with its reason.
fixy_neg_compile_test(neg_trace_within_visit_holds_a_linear_value
  "use of deleted function .void fixy::process::trace_within\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# A visit of trace_within stores no borrow of a stop outside its call, so no stop
# outlives the time that the child stays in it.
fixy_neg_compile_test(neg_trace_within_visit_keeps_a_stop
  "use of deleted function .void fixy::process::trace_within\\("
  "a body of a frame door stores no borrow outside the frame")
# A stop gives its entry and its exit only to their arms of its match, so a
# read of the number at an exit and a read of the result at an entry do not
# compile.
fixy_neg_compile_test(neg_syscall_stop_exit_number
  "neg_syscall_stop_exit_number\\.cpp:[0-9]+:[0-9]+: error: .const class fixy::process::SyscallExit. has no member named .number."
  "SyscallExit")
fixy_neg_compile_test(neg_syscall_stop_entry_result
  "neg_syscall_stop_entry_result\\.cpp:[0-9]+:[0-9]+: error: .const class fixy::process::SyscallEntry. has no member named .result."
  "SyscallEntry")
# The traced child door mints the key of ptrace from its context, so a
# context whose row does not admit the row of ptrace is refused.
fixy_neg_compile_test(neg_traced_child_context_not_admitted
  "no matching function for call to .spawn_traced_child\\("
  "required for the satisfaction of .ContextAdmitsCall<")
# Only the thread that started a traced child can wait for it.
fixy_neg_compile_test(neg_traced_child_on_another_thread
  "static assertion failed: run_joined: the body captures .traced. \\(field [_a-z]+, type fixy::process::TracedChild\\)"
  "its type is not Sendable")
# The parent keeps its copy of the body of a child, so the body holds no linear
# value.
fixy_neg_compile_test(neg_spawn_child_body_holds_a_linear_value
  "use of deleted function .void fixy::process::spawn_child\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# The child reset of fixy/os/Signal.h: a reset of a signal action from a
# context with no Test capability, and a proof of a child that the test
# builds itself.
fixy_neg_compile_test(neg_signal_reset_without_test_context
  "no matching function for call to .reset_to_default"
  "CtxFitsChildProcess")
fixy_neg_compile_test(neg_signal_reset_outside_child
  "is private within this context"
  "fixy::process::ForkedChild::ForkedChild")

# The Check family of fixy/check/Check.h: pass, CRUCIBLE_TEST_ASSERT and
# expect_dies, with the refusal of an exit, of a different text and of an end
# with an exit code.  Only a context that owns the Test capability calls an
# operation of the family.
fixy_test(test_check_family)
# The lend count of foundation/core/Grow.h: an append, a clear, a move, a
# freeze and the end of a growable owner from a callee of a frame door end
# the process, each in a child process of expect_dies.
fixy_test(test_core_grow_lend)
# The sealed object of foundation/core/Sealed.h: threads beside the owner read
# a sealed list while the owner reads it too.
fixy_test(test_core_sealed)
fixy_neg_compile_test(neg_check_expect_dies_without_test_context
  "no matching function for call to .expect_dies"
  "TestContext")
fixy_neg_compile_test(neg_check_assert_without_test_context
  "no matching function for call to .fail_assertion"
  "TestContext")
fixy_neg_compile_test(neg_check_pass_without_test_context
  "no matching function for call to .pass"
  "TestContext")
# The counting check: the door of a Tally from a context with no Test
# capability, and a copy of the lent Tally.  The witness fixture of the Tally
# refuses a Tally that a test builds itself.
fixy_neg_compile_test(neg_check_tally_without_test_context
  "no matching function for call to .run_counted_checks"
  "TestContext")
fixy_neg_compile_test(neg_check_tally_copy
  "use of deleted function .fixy::check::Tally::Tally\\(const fixy::check::Tally&\\)"
  "a copy would count a failure two times or lose it")

# The code of an element that reaches the owner of the element: a read finds live
# elements only.
fixy_test(test_core_element_code)

# The strided views of foundation/core/Strided.h: the door, the operations on
# the shape, the walk and the scope, each against a naive model of the offsets
# in row-major order, and the death of a cursor of the scope past its end.
fixy_test(test_strided_view)
crucible_property_test(test_strided_view)

# The pointwise walk of foundation/core/Pointwise.h against walk() with the op
# on scalars, bit for bit, for each loop of a view, the masked blocks, the
# in-place form, an input that overlaps the output, and each mix of the loops
# of three inputs.  Each element type and op costs much machine code, so the
# tests compile in eight units (pointwise_rig.h).
fixy_test(test_pointwise test_pointwise.cpp pointwise_unit_float.cpp pointwise_unit_float_multiply_add.cpp
          pointwise_unit_double.cpp pointwise_unit_double_multiply_add.cpp pointwise_unit_integer.cpp
          pointwise_unit_int64_negate.cpp pointwise_unit_uint64_multiply_add.cpp pointwise_unit_rows.cpp)
crucible_property_test(test_pointwise)

# The property tests of fixy/check/Property.h: a property that holds, the
# determinism and the ranges of the draws, the edge values of the float
# draws, the list, enumerator and one_of draws, the shrink of a failure to
# its least input, the replay of a run with more words than the record, the
# flags of the plan, and an oracle that agrees and one that finds a
# difference.  Only a context that owns the Test capability runs a property
# or an oracle, or mints a plan.
fixy_test(test_check_property)
crucible_property_test(test_check_property)
fixy_neg_compile_test(neg_check_property_without_test_context
  "no matching function for call to .property"
  "TestContext")
fixy_neg_compile_test(neg_check_property_body_without_bool
  "no matching function for call to .property"
  "PropertyBody")
fixy_neg_compile_test(neg_check_oracle_without_test_context
  "no matching function for call to .oracle"
  "TestContext")
# A body of property and a generate of oracle that hold a token by value: the
# linear twin of each door refuses them at the call with its reason.
fixy_neg_compile_test(neg_check_property_body_holds_a_linear_value
  "use of deleted function .void fixy::check::property\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_check_oracle_generate_holds_a_linear_value
  "use of deleted function .void fixy::check::oracle\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# Each run of a property has a Draw and an input of its own, so no body keeps a borrow of
# them: not in an object of the caller, and not in itself for its next run.
fixy_neg_compile_test(neg_check_property_body_keeps_its_draw
  "use of deleted function .void fixy::check::property\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_check_property_body_keeps_a_view_for_its_next_run
  "use of deleted function .void fixy::check::property\\("
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_neg_compile_test(neg_check_oracle_model_keeps_its_input
  "use of deleted function .void fixy::check::oracle\\("
  "a body of a frame door stores no borrow outside the frame")
# Only a test mints a plan, and a call that drops the plan does not compile.
# The witness fixture of PropertyPlan holds its private constructor.
fixy_neg_compile_test(neg_check_property_plan_without_test_context
  "no matching function for call to .mint_property_plan"
  "TestContext")
fixy_neg_compile_test(neg_check_property_plan_dropped
  "ignoring return value of .fixy::check::PropertyPlan fixy::check::mint_property_plan"
  "nodiscard")

# The argument door of fixy/os/Args.h and its reserved arguments, run with no
# argument, with three arguments, one of them empty, with an argument and two
# reserved arguments, and with a reserved form before an ordinary argument.
# The run with no argument also starts the test as a child with no reserved
# argument, and the child reads the defaults of the absent arguments.  A CMake
# function drops an empty argument, so the test with one uses add_test().
fixy_test(test_os_args)
add_test(NAME test_os_args_given COMMAND test_os_args one "" "three four")
crucible_part_test(test_os_args_reserved
  test_os_args one --crucible-heap-pad=64 --crucible-temporary-directory=/tmp/crucible-reserved)
crucible_part_test(test_os_args_inner test_os_args --crucible-heap-pad=64 two)
set_tests_properties(test_os_args_given test_os_args_reserved test_os_args_inner PROPERTIES LABELS "fixy")

# ── The publication handles ───────────────────────────────────────────
#
# The double-publish abort is deliberately not a contract clause — a
# hot-path TU sets the contract semantic to ignore, where a clause
# elides and the second publish quietly no-ops.  Observing an abort
# needs a process that can die, so a passing run prints one
# PublishOnceDoublePublish banner from the child.
fixy_test(test_handle_publish)

# A fork while a thread runs the body of a gate: the child runs its own body.
fixy_test(test_handle_once_fork)

# The commit counter: only the publishing stage bumps it, and a reader
# that sees a count sees the writes made before the bump.  Each write takes
# the proof of the one writer that the token of that stage makes, and the
# fixture is the witness that no other stage builds the proof.
fixy_test(test_handle_publish_commit)
fixy_neg_compile_test(neg_handle_publish_commit_bump_outside_auth
  "is private within this context"
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = Publisher. Role = CommitTag.")
# The relaxed read is the read of the writer of its own count.  A reader on
# another thread reads with acquire order.
fixy_neg_compile_test(neg_handle_publish_commit_peek_outside_auth
  "is private within this context"
  "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = Publisher. Role = CommitTag.")

# The cell of one owner thread: each door takes the proof of that thread,
# and the result of a body holds no borrow of the value.  The fixtures
# refuse a door with the proof of another stage, and a body that gives a
# reference to the value.
fixy_test(test_handle_proof_cell)
fixy_neg_compile_test(neg_handle_proof_cell_outside_proof
  "no matching function for call to .fixy::handle::ProofCell<int, OwnerProof>::with"
  "cannot convert .proof. \\(type .const OtherProof.\\) to type .const OwnerProof&.")
fixy_neg_compile_test(neg_handle_proof_cell_body_stores_part
  "no matching function for call to .fixy::handle::ProofCell<Tally, OwnerProof>::with"
  "required for the satisfaction of .StoresNoBorrowOfPart<")
fixy_neg_compile_test(neg_handle_proof_cell_union_body_stores_part
  "no matching function for call to .fixy::handle::ProofCell<Tally, OwnerProof>::with"
  "required for the satisfaction of .StoresNoBorrowOfPart<")
fixy_neg_compile_test(neg_handle_proof_cell_result_borrows
  "no matching function for call to .fixy::handle::ProofCell<int, OwnerProof>::with"
  "required for the satisfaction of .ProofCellResult<")
# A proof with a public constructor names no owner thread, so no program builds the cell.
fixy_neg_compile_test(neg_handle_proof_cell_open_proof
  "a token of the class that each thread can build"
  "failed: fixy::handle::ProofCell<int, OpenProof>"
  "ProofCell<T, Proof>::with\\(const Proof&, Body&&\\) & .with T = int"
  "failed: OpenProof")
# A body that reaches a writer of its own cell could open the cell a second time.
fixy_neg_compile_test(neg_handle_proof_cell_body_opens_the_cell_again
  "no matching function for call to .fixy::handle::ProofCell<foundation::core::FixedList<foundation::core::Box<int>, 4>, OwnerProof>::with"
  "required for the satisfaction of .ReachesNoWriterOf<")

# The one-shot signal: a raise that arrives while the body runs is kept,
# and several consumers never run two bodies for one raise.  A reset takes
# a proof of quiescence that only the OwnerThread of the owner gives.  The
# fixtures refuse a reset with no proof, one with an empty brace, and a
# proof that a caller builds.
fixy_test(test_handle_one_shot_flag)
# A body of check_and_run that holds a token by value: the linear twin of the
# check refuses it at the call with its reason.
fixy_neg_compile_test(neg_handle_one_shot_flag_body_holds_a_linear_value
  "use of deleted function .void fixy::handle::OneShotFlag::check_and_run\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_handle_one_shot_flag_reset_without_proof
  "no matching function for call to .fixy::handle::OneShotFlag::reset_in_quiescent_context\\(\\)."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_handle_one_shot_flag_reset_braced_proof
  "no matching function for call to .fixy::handle::OneShotFlag::reset_in_quiescent_context\\(<brace-enclosed initializer list>\\)."
  "couldn.t deduce template parameter .Owner.")
fixy_neg_compile_test(neg_handle_one_shot_flag_proof_outside_its_door
  "use of deleted function .fixy::thread::QuiescenceProof<Owner>::QuiescenceProof\\(const fixy::thread::QuiescenceProof<Owner>&\\) \\[with Owner = .anonymous.::Owner\\]."
  "a proof of quiescence names one owner, and a copy names it too")

# The lazily established channel gives one session over its resource, to
# the first observer after the publish.  The mint reads the gate of
# fixy::session::mint_session, so a value that is not a context and a
# context without the effect of the protocol are refused.  A Resource
# that can move has no stable address for the session to hold.
fixy_test(test_handle_lazy_channel)
fixy_neg_compile_test(neg_handle_lazy_channel_mint_without_context
  "no matching function for call to .fixy::channels::LazyEstablishedChannel<.*>::mint_established_session\\(int\\)."
  "IsCtx")
fixy_neg_compile_test(neg_published_mint_without_a_proof
  "required for the satisfaction of .CanPublish<Proof, typename std::remove_const<T>::type>. \\[with Proof = <unnamed>::NamesNothing. T = const <unnamed>::Plain\\]"
  "no matching function for call to .mint_published")
# A class that each caller can build is no proof of a stage, also with the marks of a
# token of one thread.
fixy_neg_compile_test(neg_published_mint_by_a_self_made_class
  "use of deleted function .void fixy::handle::mint_published\\(const Proof&, foundation::core::Ref<T, Brand>\\) .with Proof = .*::SelfMade"
  "each caller can build this class, or it is no token of one thread, so it proves no last write of the object")
fixy_neg_compile_test(neg_published_mint_by_a_marked_class
  "use of deleted function .void fixy::handle::mint_published\\(const Proof&, foundation::core::Ref<T, Brand>\\) .with Proof = .*::Marked"
  "each caller can build this class, or it is no token of one thread, so it proves no last write of the object")
fixy_neg_compile_test(neg_published_mint_by_a_token_with_a_public_constructor
  "use of deleted function .void fixy::handle::mint_published\\(const Proof&, foundation::core::Ref<T, Brand>\\) .with Proof = .*::Numbered"
  "each caller can build this class, or it is no token of one thread, so it proves no last write of the object")
fixy_neg_compile_test(neg_published_mint_of_a_shared_write
  "required for the satisfaction of .Shareable<const T>. \\[with T = <unnamed>::HoldsBorrow\\]"
  "no matching function for call to .mint_published")
fixy_neg_compile_test(neg_published_mint_of_an_erased_ref
  "no matching function for call to .mint_published"
  "required for the satisfaction of .IsFreshBrand<Brand>. \\[with Brand = foundation::brand::DefaultBrand\\]")
fixy_neg_compile_test(neg_published_mint_of_a_written_process_object
  "use of deleted function .void fixy::handle::mint_published\\(const Proof&, foundation::core::Ref<T, Brand>\\)"
  "a const Ref with the brand of static storage tells that no thread writes the object")
fixy_neg_compile_test(neg_handle_lazy_channel_mint_context_lacks_io
  "no matching function for call to .fixy::channels::LazyEstablishedChannel<.*>::mint_established_session"
  "CtxFitsSession")
fixy_neg_compile_test(neg_handle_lazy_channel_resource_not_pinned
  "static assertion failed"
  "LazyEstablishedChannel<Proto, Resource>: the Resource must derive from foundation::Pinned<Resource>")

# The standing witness for the guard that once admitted
# PublishOnce<int*> and enforced nothing.  A guard that went
# tautological again would make this fixture stop failing.
fixy_neg_compile_test(neg_handle_publish_once_pointer_pointee
  "static assertion failed"
  "PublishOnce<T> hands off a T\\*, so T is the pointee"
  "write PublishOnce<Foo>")

# The slot is a channel identity; a copy gives two slots where the
# publisher believes there is one.
fixy_neg_compile_test(neg_handle_publish_once_copied
  "use of deleted function"
  "fixy::handle::PublishOnce<T>::PublishOnce\\(const fixy::handle::PublishOnce<T>&\\)"
  "copies would duplicate channel state")

# PublishSlot makes its own pointee check, apart from PublishOnce's.
fixy_neg_compile_test(neg_handle_publish_slot_pointer_pointee
  "static assertion failed"
  "PublishSlot<T> hands off a T\\*, so T is the pointee")
# A PublishSlot of a value that names a scope brand is no loan of that scope, so
# the store gate of a frame door follows its pointer and refuses its store.
fixy_neg_compile_test(neg_publish_slot_reaches_a_view_of_the_caller
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_publish_slot_view_of_a_local_behind_the_slot
  "neg_publish_slot_view_of_a_local_behind_the_slot\\.cpp:34:[0-9]+: error: this function stores a borrow of the local local into the capture shared"
  "the borrowed object can end before the object that keeps the borrow")
fixy_neg_compile_test(neg_publish_slot_takes_a_local_of_a_frame_body
  "use of deleted function .void foundation::core::with_mut\\("
  "a body of a frame door stores no borrow outside the frame")

# A publish takes a Ref, which is never null.  A raw pointer and the null
# pointer do not reach it, so no publish stores the empty state of a slot.
fixy_neg_compile_test(neg_handle_publish_once_raw_pointer
  "no matching function for call to"
  "PublishOnce<\\{anonymous\\}::Payload>::publish\\(\\{anonymous\\}::Payload\\*\\)")
fixy_neg_compile_test(neg_handle_publish_slot_null
  "no matching function for call to"
  "PublishSlot<\\{anonymous\\}::Payload>::publish\\(std::nullptr_t\\)")

# A slot keeps the borrow of a publish, so an object of the frame of a function
# does not go into a slot of its caller.  A lazy channel keeps its resource so too.
fixy_neg_compile_test(neg_handle_publish_once_of_a_local
  "neg_handle_publish_once_of_a_local\\.cpp:[0-9]+:[0-9]+: error: this function stores a borrow of the local payload into the parameter slot"
  "the borrowed object can end before the object that keeps the borrow")
fixy_neg_compile_test(neg_handle_publish_slot_of_a_local
  "neg_handle_publish_slot_of_a_local\\.cpp:[0-9]+:[0-9]+: error: this function stores a borrow of the local payload into the parameter slot"
  "the borrowed object can end before the object that keeps the borrow")
fixy_neg_compile_test(neg_handle_lazy_channel_establishes_a_local
  "neg_handle_lazy_channel_establishes_a_local\\.cpp:[0-9]+:[0-9]+: error: this function stores a borrow of the local wire into the parameter channel"
  "the borrowed object can end before the object that keeps the borrow")

# A branded slot keeps its object for its whole life, so it takes only a Ref of
# its brand: a Ref of another brand and an erased Ref name another owner or none.
fixy_neg_compile_test(neg_handle_branded_publish_once_other_brand
  "cannot convert .Ref<\\[...\\],\\{anonymous\\}::OtherOwner>. to .Ref<\\[...\\],\\{anonymous\\}::SlotOwner>."
  "neg_handle_branded_publish_once_other_brand\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_handle_branded_publish_once_erased_ref
  "cannot convert .Ref<\\[...\\],foundation::brand::DefaultBrand>. to .Ref<\\[...\\],\\{anonymous\\}::SlotOwner>."
  "neg_handle_branded_publish_once_erased_ref\\.cpp:[0-9]+:[0-9]+: error")

# Once::call and Lazy::get_or_init each refuse, at the door, an argument
# their body cannot use as it must.
fixy_neg_compile_test(neg_handle_once_call_not_invocable
  "no matching function for call to .fixy::handle::Once::call\\(const fixy::TestRunnerCtx&, int\\)."
  "the expression .__is_invocable\\(Callee, Arguments \\.\\.\\.\\) \\[with Callee = int; Arguments = \\{\\}\\]. evaluated to .false.")
# An argument of Once::call and of Lazy::get_or_init that holds a token by
# value: the linear twin of each door refuses it at the call with its reason.
fixy_neg_compile_test(neg_handle_once_call_holds_a_linear_value
  "use of deleted function .void fixy::handle::Once::call\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_handle_lazy_init_holds_a_linear_value
  "use of deleted function .void fixy::handle::Lazy<T, End>::get_or_init\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# A gate or a slot that ends its value with no consume holds no linear value.
fixy_neg_compile_test(neg_handle_lazy_of_a_linear_value
  "static assertion failed: Lazy: the gate lends its value and never gives it out, so a linear value would be lost"
  "In instantiation of .*fixy::handle::Lazy<T, End>::get_or_init")
fixy_neg_compile_test(neg_core_handoff_slot_of_a_linear_value
  "static assertion failed: HandoffSlot: a full slot ends its value with no consume, so a linear value would be lost"
  "In instantiation of .*foundation::core::HandoffSlot<T, Owner, Role>::fill")
# A loser of Once::call and a load of AtomicSnapshot can wait with no bound in
# short sleeps, so each takes a context with the right to doze, which is Div and
# Alloc.  The first fixture of each pair names no context.  The second gives the
# foreground context of the hot path, which owns no atom.
fixy_neg_compile_test(neg_handle_once_call_no_context
  "no matching function for call to .fixy::handle::Once::call\\(main\\(\\)::<lambda\\(\\)>\\)."
  "neg_handle_once_call_no_context.cpp:17")
fixy_neg_compile_test(neg_handle_once_call_no_div
  "no matching function for call to .fixy::handle::Once::call\\(const fixy::HotFgCtx&, "
  "satisfaction of .CtxMayDoze<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
fixy_neg_compile_test(neg_atomic_snapshot_load_no_context
  "no matching function for call to .fixy::concurrent::AtomicSnapshot<long unsigned int, foundation::SoleWriterProof<SnapshotOwner, PublishRole> >::load\\(\\) const."
  "neg_atomic_snapshot_load_no_context.cpp:23")
fixy_neg_compile_test(neg_atomic_snapshot_load_no_div
  "no matching function for call to .fixy::concurrent::AtomicSnapshot<long unsigned int, foundation::SoleWriterProof<SnapshotOwner, PublishRole> >::load\\(const fixy::HotFgCtx&\\) const."
  "satisfaction of .CtxMayDoze<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
# A snapshot names its one writer in its type, so a publish takes the proof
# of that writer.
fixy_neg_compile_test(neg_atomic_snapshot_publish_without_proof
  "no matching function for call to .fixy::concurrent::AtomicSnapshot<long unsigned int, foundation::SoleWriterProof<SnapshotOwner, PublishRole> >::publish\\(uint64_t\\)."
  "candidate expects 2 arguments, 1 provided")
# An empty snapshot gives zero bytes, so its payload has zero bytes as its first value,
# and each of its enumerations names a zero.
fixy_neg_compile_test(neg_atomic_snapshot_empty_of_a_default_value
  "use of deleted function .fixy::concurrent::AtomicSnapshot<T, Writer>::AtomicSnapshot\\(\\) requires .* .with T = .*::Limits"
  "with no first value, the first reader gets zero bytes, and nothing shows here that they are a value of the payload")
fixy_neg_compile_test(neg_atomic_snapshot_empty_of_an_enumeration_with_no_zero
  "use of deleted function .fixy::concurrent::AtomicSnapshot<T, Writer>::AtomicSnapshot\\(\\) requires .* .with T = .*::Speed"
  "with no first value, the first reader gets zero bytes, and nothing shows here that they are a value of the payload")
fixy_neg_compile_test(neg_swmr_session_with_no_first_value
  "use of deleted function .fixy::channels::swmr_session::SwmrSession<.*>::SwmrSession\\("
  "with no first value, the first reader gets zero bytes, and nothing shows here that they are a value of the payload")
# A reader copies the payload with no tie to the object of an address in it, so
# a payload that holds a pointer has no snapshot.
fixy_neg_compile_test(neg_atomic_snapshot_of_a_pointer
  "satisfaction of .SnapshotValue<T>. \\[with T = const long unsigned int\\*\\]"
  "CopyKind::byte_copy \\[with Kind = foundation::core::CopyKind::borrow\\]. evaluated to .false.")
# A snapshot is Shareable: its const doors only read.  The one door that
# writes is no const member, so a reference to const gives no publish.
fixy_neg_compile_test(neg_atomic_snapshot_publish_through_const_reference
  "passing .const SnapshotOwner::Snapshot. .* as .this. argument discards qualifiers"
  "in call to .void fixy::concurrent::AtomicSnapshot<T, Writer>::publish\\(const Writer&, const T&\\)")
fixy_neg_compile_test(neg_handle_lazy_init_explicit_conversion
  "no matching function for call to .fixy::handle::Lazy<int>::get_or_init"
  "required for the satisfaction of .ConvertsToResult<Result, foundation::linear::lent_result_t<Callee, Arguments \\.\\.\\.> >. \\[with Result = int; Callee = main::._anon_[0-9]+; Arguments = \\{\\}\\]")
# A Lazy holds its value in its own bytes, and it states that it owns an object
# of its type argument.  So the store gate of an epoch reads the View in a Lazy
# of a View, and it refuses a body that can keep a View of the epoch there.
fixy_neg_compile_test(neg_epoch_body_keeps_a_view_in_a_lazy
  "use of deleted function .void foundation::alloc::EpochArena<Tag>::with_epoch\\(Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")

# ── The fixy/os smoke tests ──────────────────────────────────────────
#
# Each test exercises its header from outside.  The headers hold no
# runtime smoke test and do not name foundation::effects::testing, so a
# translation unit that includes one compiles no test.
fixy_test(test_os_time)
# Under qemu user mode, /proc/self/task/ID/syscall gives the number of the
# host call of the emulator.  The test skips the case that reads it only
# under the emulator.
crucible_test_reads_emulator(test_os_time)

# The gate and the clamp of the monotonic clock in fixy/os/Time.h.  A
# clock gives a value that changes from run to run.  So only a context
# whose row holds Nondet mints the reader, and its constructor is private
# with the mint as its only friend.  The first fixture is a foreground
# context that the mint refuses.  Its second regex names the gate, and its
# third names the atom that the gate demands, as the compiler spells it and
# the source does not.  The second fixture constructs the reader directly,
# and the compiler refuses it as private.  The regex matches the
# constructor with its parentheses, which a fixture spelled with braces
# never contains.  The third fixture is the drain context of the
# background thread: the atom of the thread is no evidence, so a
# background context with no Nondet reads no clock.
# The argument door takes no count and no array from a caller: args() reads
# the two words that the C library gave the process.  The witness row of
# Args holds its private constructor.
fixy_neg_compile_test(neg_os_args_of_a_count_and_an_array
  "too many arguments to function .fixy::os::Args fixy::os::args\\(\\)."
  "error: too many arguments")
# The one write of the FP register in the base is a private member of the
# frame of a scope: no free door writes it, and code outside the frame cannot
# call it.
fixy_neg_compile_test(neg_os_write_fp_control_outside_a_scope
  ".write_fp_control. is not a member of .foundation::os."
  "error: .write_fp_control. is not a member")
fixy_neg_compile_test(neg_os_fp_scope_write_from_outside
  "is private within this context"
  "error: .static void foundation::os::FpRegisterFrame::write_\\(foundation::os::FpControlWord\\)")
# A wait on a word takes an arm that the core offers, which only the record
# of the start-up hook makes.  The witness row of OfferedSpinArm holds its
# private constructor.
fixy_neg_compile_test(neg_os_wait_for_change_of_a_plain_arm
  "could not convert .foundation::os::SpinArm::umwait. from .foundation::os::SpinArm. to .foundation::os::OfferedSpinArm."
  "error: could not convert")
fixy_neg_compile_test(neg_os_clock_reader_foreground_ctx
  "no matching function for call to .mint_clock_reader<foundation::algebra::lattices::ClockSource::Monotonic>\\(const \\{anonymous\\}::ForegroundCtx&\\)"
  "required for the satisfaction of .CtxFitsMonotonicClock<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
fixy_neg_compile_test(neg_os_clock_reader_ctx_without_nondet
  "no matching function for call to .mint_clock_reader<foundation::algebra::lattices::ClockSource::Monotonic>\\(const fixy::BgDrainCtx&\\)"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
# The other doors of Nondet.  A pop of an MPSC channel is a merge, so it
# takes the bare tag of Nondet: a pop with no tag has no overload, and a
# context with no Nondet cannot mint the tag.  An endpoint of an MPSC
# consumer gives its pop the tag of its context, so the mint of the
# endpoint refuses a context with no Nondet.  A receive from a socket reads
# a peer, so a context with IO and Block and no Nondet cannot receive.
fixy_neg_compile_test(neg_merge_pop_without_nondet_tag
  "no matching function for call to .fixy::concurrent::MergeConsumer<fixy::concurrent::MergeChannel<int, .*::try_pop\\(\\)"
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_merge_pop_tag_from_ctx_without_nondet
  "no matching function for call to .mint_from_ctx<foundation::effects::Effect::Nondet>\\(const fixy::BgDrainCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<Ctx, E>.")
fixy_neg_compile_test(neg_endpoint_merge_consumer_ctx_without_nondet
  "no matching function for call to .mint_endpoint<"
  "required for the satisfaction of .CtxFitsEndpointMint<Substr, Dir, CtxT>.")
fixy_neg_compile_test(neg_os_socket_receive_ctx_without_nondet
  "no matching function for call to .receive_bytes\\(const \\{anonymous\\}::IoBlockCtx&"
  "required for the satisfaction of .CtxFitsSocketCallWith<Ctx, fixy::atom::syscall::SyscallId::recvfrom, Rights, fixy::os::RightSet::read>.")
# The read of a clock reader takes the bare tag of Nondet, so the gate holds
# at each read and not only at the mint.  A read with no tag has no
# overload.  A reader that a reference takes into a body under the drain
# context reads nothing there, because the drain context gives no tag.  The
# field nondet of the background source is out of reach of a narrow
# context, because cap() lends the source only to a context whose row holds
# each atom of the source.
fixy_neg_compile_test(neg_os_clock_reader_read_without_nondet_tag
  "no matching function for call to .fixy::time::ClockReader<foundation::algebra::lattices::ClockSource::Monotonic>::read\\(\\) const."
  "candidate expects 1 argument, 0 provided")
fixy_neg_compile_test(neg_os_clock_reader_read_in_body_without_nondet
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::Nondet>\\(const fixy::BgDrainCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>.")
# A clock reader stays on the thread that minted it.  Its read writes the
# floor with a plain store, so a body of another thread does not borrow it.
fixy_neg_compile_test(neg_os_clock_reader_shared_with_a_thread
  "static assertion failed: run_joined: the body captures .clock. \\(field [_a-z]+, type const fixy::time::ClockReader<"
  "its type is not Shareable")
# A snapshot of a ring takes the tag of Nondet, as the read of a clock does.
fixy_neg_compile_test(neg_ring_snapshot_without_nondet_tag
  "no matching function for call to .fixy::concurrent::SpscRing<int, 8, Owner>::empty_approx\\(\\)."
  "candidate expects 1 argument, 0 provided")
# Only the Owner of the cells mints a ticket, and a ticket writes its cell one
# time: a stranger cannot build one, and a ticket in a name does not write.
fixy_neg_compile_test(neg_sequence_cells_forged_write_ticket
  "SequenceCells<T, Capacity, Owner, Spacing>::WriteTicket::WriteTicket\\(fixy::concurrent::CellTicket\\)"
  "is private within this context")
fixy_neg_compile_test(neg_sequence_cells_ticket_written_twice
  "use of deleted function .fixy::concurrent::SequenceCells<T, Capacity, Owner, Spacing>::WriteTicket::"
  "a ticket writes its value one time, as the value that its mint gives")
# Only the owner of a ring of lanes mints the proof of a lane.  The open of a
# lane takes that proof, and a push takes the producer that the open gives.
# Neither takes the index of the lane.
fixy_neg_compile_test(neg_lane_ring_forged_lane_proof
  "LaneRing<T, LaneCapacity, Lanes, Owner>::LaneProof::LaneProof\\("
  "is private within this context")
fixy_neg_compile_test(neg_lane_ring_push_without_proof
  "cannot convert .fixy::concurrent::LaneRing<int, 8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::lane_index."
  "LaneProducer&")
fixy_neg_compile_test(neg_lane_ring_open_without_proof
  "cannot convert .fixy::concurrent::LaneRing<int, 8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::lane_index."
  "LaneProof&&")
# A push into a merge ring is a member of the lease of a lane, and the lease
# names its ring, so the ring has no push door.  A lease does not copy.
fixy_neg_compile_test(neg_merge_ring_push_on_the_ring
  "class fixy::concurrent::MergeRing<int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner"
  "has no member named .try_push.")
fixy_neg_compile_test(neg_merge_ring_lease_copied
  "use of deleted function .fixy::concurrent::MergeRing<T, Cells, Lanes, Owner, Quota>::LaneLease::LaneLease\\(const fixy::concurrent::MergeRing<T, Cells, Lanes, Owner, Quota>::LaneLease&\\)"
  "a lane has one producer, and a copy of its lease is a second")
# A lease names its ring, so the rule view-escape refuses a use of a lease
# after the end of its ring.
fixy_neg_compile_test(neg_merge_ring_lease_outlives_ring
  "neg_merge_ring_lease_outlives_ring\\.cpp:30:[0-9]+: error: this use reads a borrow of ring in lease"
  "after the end of the scope of ended")
# A batch receive of a merge ring is a merge, so it takes the tag of Nondet.
# The batch with a callable of the room refuses a callable that takes the index
# of a lane by reference and captures by reference an Option of a View, which
# the caller reads after the batch.
fixy_neg_compile_test(neg_merge_ring_batch_pop_without_nondet
  "no matching function for call to .fixy::concurrent::MergeRing<long unsigned int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::try_pop_batch\\("
  "candidate expects 3 arguments, 2 provided")
fixy_neg_compile_test(neg_merge_ring_batch_freed_keeps_a_lane
  "no matching function for call to .fixy::concurrent::MergeRing<long unsigned int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::try_pop_batch_freeing\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
fixy_neg_compile_test(neg_merge_ring_freed_keeps_a_view_for_its_next_call
  "no matching function for call to .fixy::concurrent::MergeRing<long unsigned int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::try_pop_freeing\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
# A batch push keeps its rest in the View of its caller, so it takes no
# temporary View.
fixy_neg_compile_test(neg_merge_ring_batch_push_of_a_temporary
  "cannot bind non-const lvalue reference of type .foundation::core::View<const long unsigned int>&. to an rvalue of type"
  "neg_merge_ring_batch_push_of_a_temporary\\.cpp")
# The body of a visit in place reads the cells of a lane, so it reaches no writer
# of the ring and no erased object, and the ring lends no value that holds an
# address.
fixy_neg_compile_test(neg_merge_ring_visit_body_reaches_the_ring
  "no matching function for call to .fixy::concurrent::MergeRing<long unsigned int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::try_visit\\("
  "required for the satisfaction of .ReachesNoWriterOf<")
fixy_neg_compile_test(neg_merge_ring_visit_body_holds_an_erased_address
  "no matching function for call to .fixy::concurrent::MergeRing<long unsigned int, .fixy::concurrent::LaneCells.8, .fixy::concurrent::LaneCount.2, .anonymous.::Owner>::try_visit\\("
  "required for the satisfaction of .ReachesNoErasedObject<Body>")
fixy_neg_compile_test(neg_merge_ring_visit_of_a_box_word
  "static assertion failed: fixy::concurrent::MergeRing::try_visit: a body can copy each cell that it reads"
  "Take such a value with a pop")
# A pop of the raw MPSC ring is a merge, so it takes the tag of Nondet.  A
# drain gives the items in the order of the merge, so its drop holds no state.
fixy_neg_compile_test(neg_mpsc_ring_pop_without_nondet_tag
  "no matching function for call to .fixy::concurrent::MpscRing<int, 8, .anonymous.::Owner>::try_pop\\("
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_pool_drain_with_state
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>::DrainClaim::drain\\("
  "required for the satisfaction of .ChannelDrainDrop<Drop, T, Form>. .with Drop = .*. T = int. Form = fixy::concurrent::ChannelForm::pool.")
# The claim of a drain of a pool channel is a door of the lease of the
# producer root, so the claim door of the channel, which a wire has, finds no
# pool.
fixy_neg_compile_test(neg_pool_drain_claim_without_root
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>::claim_drain\\(\\)."
  "claim_drain\\(\\) requires  Form == fixy::concurrent::ChannelForm::wire")
# The lease holds its channel, so the channel has no claim door that takes a
# lease, and no claim of one channel takes the lease of another channel of
# its type.
fixy_neg_compile_test(neg_channel_drain_with_the_lease_of_another_channel
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>::claim_drain\\(fixy::concurrent::PermissionedChannel<"
  "candidate expects 0 arguments, 1 provided")
# A lease holds its channel, so a named Option of a lease and a name of a
# binding of a Record that holds a lease are borrows of the channel.  No
# function gives either one back from the frame that owns the channel.
fixy_neg_compile_test(neg_channel_lease_named_option_returned
  "neg_channel_lease_named_option_returned\\.cpp:33:[0-9]+: error: this function gives back a borrow of the local channel"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_channel_lease_binding_of_a_record_returned
  "neg_channel_lease_binding_of_a_record_returned\\.cpp:36:[0-9]+: error: this function gives back a borrow of the local channel"
  "and that object ends with the frame of the function")
# A cell of the Box carrier is trivially copyable, so only a carrier channel
# opens a cell, with its key.  An open with no key gives the reason.
fixy_neg_compile_test(neg_box_word_carrier_open_outside_a_channel
  "use of deleted function .static void fixy::concurrent::BoxWordCarrier<T>::open\\(cell_type&&\\)"
  "only a carrier channel opens a cell, because a copy of a cell opened a second time ends its object two times")
# The drain of a ring of lanes and of a channel gives each item as a temporary
# of the door, and try_receive_freeing and is_next_ready give the index of a
# lane as a local of the ring.  Each door refuses a callable that takes that
# value by reference and captures by reference an Option of a View, which the
# caller reads after the call.  The doors have no deleted twin, so the failed
# constraint names the gate.
fixy_neg_compile_test(neg_lane_ring_drain_keeps_an_item
  "no matching function for call to .fixy::concurrent::LaneRing<long unsigned int, 4, \\(fixy::concurrent::LaneCount\\)2, .anonymous.::LanesOwner>::drain\\("
  "required for the satisfaction of .LentArmStoresNoBorrow<Drop, T>.")
fixy_neg_compile_test(neg_lane_ring_freed_keeps_a_lane
  "no matching function for call to .fixy::concurrent::LaneRing<long unsigned int, 4, \\(fixy::concurrent::LaneCount\\)2, .anonymous.::LanesOwner>::try_receive_freeing\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
fixy_neg_compile_test(neg_lane_ring_next_ready_keeps_a_lane
  "no matching function for call to .fixy::concurrent::LaneRing<long unsigned int, 4, \\(fixy::concurrent::LaneCount\\)2, .anonymous.::LanesOwner>::is_next_ready\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
fixy_neg_compile_test(neg_channel_drain_keeps_an_item
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>::DrainClaim::drain\\("
  "required for the satisfaction of .LentArmStoresNoBorrow<Drop, T>.")
fixy_neg_compile_test(neg_channel_freed_keeps_a_lane
  "use of deleted function .void fixy::concurrent::detail::consumer_lane_doors<fixy::concurrent::ChannelForm::lanes, T, Handle, Lane>::try_receive_freeing\\(Freed&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_channel_next_ready_keeps_a_lane
  "use of deleted function .void fixy::concurrent::detail::consumer_lane_doors<fixy::concurrent::ChannelForm::lanes, T, Handle, Lane>::is_next_ready\\(Freed&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# A freed that captures this reaches each member of its class.  The refusal names the cure
# for it first.
fixy_neg_compile_test(neg_channel_freed_captures_this
  "use of deleted function .void fixy::concurrent::detail::consumer_lane_doors<fixy::concurrent::ChannelForm::lanes, T, Handle, Lane>::try_receive_freeing\\(Freed&&\\)"
  "\\].: if the body captures this, capture only the member that it needs, as in \\[&count = count_\\]")
fixy_neg_compile_test(neg_merge_channel_freed_captures_this
  "use of deleted function .void fixy::concurrent::MergeConsumer<Channel, Scope>::try_receive_freeing\\("
  "\\].: if the body captures this, capture only the member that it needs, as in \\[&count = count_\\]")
# The gate of freed reads no parameter, so a freed that takes the index by value passes
# only when it can keep no View (LaneFreedCall of fixy/concurrent/LaneRing.h).
fixy_neg_compile_test(neg_lane_ring_freed_by_value_keeps_a_view
  "no matching function for call to .fixy::concurrent::LaneRing<long unsigned int, 4, \\(fixy::concurrent::LaneCount\\)2, .anonymous.::LanesOwner>::try_receive_freeing\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
# One receive can call freed for each lane, so a ring and an end refuse a freed that can
# keep a View for its next call (LaneFreedCall).
fixy_neg_compile_test(neg_lane_ring_freed_keeps_a_view_for_its_next_call
  "no matching function for call to .fixy::concurrent::LaneRing<long unsigned int, 4, \\(fixy::concurrent::LaneCount\\)2, .anonymous.::LanesOwner>::try_receive_freeing\\("
  "required for the satisfaction of .RepeatGates<Freed, Index>")
fixy_neg_compile_test(neg_channel_freed_keeps_a_view_for_its_next_call
  "use of deleted function .void fixy::concurrent::detail::consumer_lane_doors<fixy::concurrent::ChannelForm::lanes, T, Handle, Lane>::try_receive_freeing\\(Freed&&\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
# The token of a lane: the producer door takes it by move and no channel, a
# copy is deleted, the mint builds only a lanes channel of its own root, and
# the token of a parked lanes channel owes a consume.
fixy_neg_compile_test(neg_lanes_token_at_the_door_of_another_channel
  "no matching function for call to .with_producer\\(.anonymous.::Lanes&, foundation::effects::cap::Nondet&, "
  "candidate expects 3 arguments, 4 provided")
fixy_neg_compile_test(neg_lanes_token_copy
  "use of deleted function .fixy::concurrent::PermissionedChannel<Form, T, Capacity, UserTag, Brand, Lanes>::LaneToken::LaneToken\\(const "
  "a lane token is the authority of the one producer of its lane, and a copy would give a second producer")
fixy_neg_compile_test(neg_lanes_token_kept_at_the_door
  "no matching function for call to .with_producer\\(foundation::effects::cap::Nondet&, "
  "required for the satisfaction of .LaneTokenByMove<Token>. .with Token = fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::lanes, int, 8, <unnamed>::UserTag, <unnamed>::UserBrand, \\(fixy::concurrent::LaneCount\\)2>::LaneToken&.")
fixy_neg_compile_test(neg_lanes_mint_of_a_pool
  "no matching function for call to .mint_lanes_channel<Pool>\\("
  "required for the satisfaction of .LanesChannelOfParts<Channel>. .with Channel = fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, ")
fixy_neg_compile_test(neg_lanes_mint_with_another_root
  "invalid initialization of reference of type .foundation::permissions::Permission<fixy::concurrent::channel_tag::Producer<fixy::concurrent::ChannelForm::lanes, LanesTag>, "
  "in passing argument 1 of .fixy::concurrent::LanesChannelParts<Channel> fixy::concurrent::mint_lanes_channel\\(")
fixy_neg_compile_test(neg_lanes_token_past_its_channel
  "neg_lanes_token_past_its_channel.cpp:25:29: error: this function gives back a borrow of the local parts, and that object ends with the frame of the function"
  "a View, a Ref and an address own nothing, so a read of the result reads the dead stack frame of the call")
# A named local that holds the first set is a borrow of the parts too.
fixy_neg_compile_test(neg_lanes_token_set_named_local_returned
  "neg_lanes_token_set_named_local_returned\\.cpp:30:[0-9]+: error: this function gives back a borrow of the local parts"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_parked_lanes_token_dropped
  "use of deleted function .constexpr void foundation::linear::drop\\(T&&\\) .with T = fixy::concurrent::ParkedChannel<"
  "LaneToken.*the drop door ends no class that owes a consume at its end")
# The recombined access lends its body a ring in the frame of the access, and
# the claims of the roles end with it.  The access refuses a body that captures
# by reference an Option of a View, which the caller reads after the access.
fixy_neg_compile_test(neg_channel_recombined_access_keeps_a_view
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::wire, int, 8, .anonymous.::UserTag, .anonymous.::UserBrand>::with_recombined_access\\("
  "required for the satisfaction of .StoresNoBorrowOutside<Body>.")
# The access door of a pooled channel takes a closed proof that no code
# mints, so a whole of a pool channel, which names no pool, opens no access, and no
# code builds the proof.
fixy_neg_compile_test(neg_channel_recombined_access_of_a_pool_with_a_whole
  "no matching function for call to .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, .anonymous.::PoolTag, foundation::permissions::<lambda\\(\\)> ?>::with_recombined_access\\("
  "aka .fixy::concurrent::PermissionedChannel<fixy::concurrent::ChannelForm::pool, int, 8, .anonymous.::PoolTag, foundation::permissions::<lambda\\(\\)> ?>::UnmintedWhole&&.")
fixy_neg_compile_test(neg_channel_unminted_whole_built_outside
  "neg_channel_unminted_whole_built_outside\\.cpp:[0-9]+:[0-9]+: error: .constexpr fixy::concurrent::PermissionedChannel<Form, T, Capacity, UserTag, Brand, Lanes>::UnmintedWhole::UnmintedWhole\\(\\) "
  "is private within this context")
fixy_neg_compile_test(neg_nondet_tag_from_the_source_of_a_narrow_ctx
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >::cap\\(\\) const."
  "required for the satisfaction of .Subrow<foundation::effects::cap_permitted_row_t<Cap>, Row>.")
fixy_neg_compile_test(neg_os_clock_reader_direct_ctor
  "is private within this context"
  "ClockReader\\(fixy::time::ClockReadKey\\) \\[with foundation::algebra::lattices::ClockSource Source = foundation::algebra::lattices::ClockSource::Monotonic")

# The TSC has no clock id, so the clock-reader mint has no candidate for
# it, and a TSC read goes through the pin-gated mint.
fixy_neg_compile_test(neg_os_clock_reader_tsc_source
  "no matching function for call to .mint_clock_reader<foundation::algebra::lattices::ClockSource::TscRaw>\\(const fixy::TestRunnerCtx&\\)."
  "required for the satisfaction of .ClockBacked<Source>. \\[with Source = foundation::algebra::lattices::ClockSource::TscRaw\\]")

# The sleeper blocks, so its mint asks for Block, and its bound keeps the
# deadline in 64 bits.  One fixture for each.
fixy_neg_compile_test(neg_os_bounded_sleep_ctx_lacks_block
  "no matching function for call to .mint_bounded_sleep<1000>\\(const fixy::BgDrainCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Block>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
fixy_neg_compile_test(neg_os_bounded_sleep_bound_past_limit
  "no matching function for call to .mint_bounded_sleep<\\(4611686018427387904 \\+ 1\\)>\\(const fixy::TestRunnerCtx&\\)."
  "the expression .MaxNanos <= fixy::time::max_bounded_sleep_nanos \\[with MaxNanos = 4611686018427387905\\]. evaluated to .false.")

# The PTP clock reader.  Its gate folds the clock gate and the file
# system gate into one concept, because the mint opens /dev/ptpN.  The
# first fixture is a foreground context, and the clock half refuses it.
# The second is a background context with IO and without Block.  The
# clock half admits it, and the file system half refuses it.  In each,
# the first regex holds the anonymous-namespace prefix.  The second names
# the half that failed, the third names the folded gate, and the fourth
# names the effects that the half demanded.  The compiler spells all four,
# and the source spells none of them.
fixy_neg_compile_test(neg_os_ptp_clock_reader_foreground_ctx
  "no matching function for call to .mint_ptp_clock_reader\\(const \\{anonymous\\}::ForegroundCtx&, const foundation::os::RootSetRef&, fixy::time::PtpDeviceIndex&\\)"
  "required for the satisfaction of .CtxFitsMonotonicClock<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]"
  "required for the satisfaction of .CtxFitsPtpClockReaderMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
fixy_neg_compile_test(neg_os_ptp_clock_reader_ctx_lacks_block
  "no matching function for call to .mint_ptp_clock_reader\\(const \\{anonymous\\}::BackgroundIoCtx&, const foundation::os::RootSetRef&, fixy::time::PtpDeviceIndex&\\)"
  "required for the satisfaction of .CtxFitsFileCall<Ctx, fixy::atom::syscall::SyscallId::openat, fixy::atom::syscall::SyscallId::statx, fixy::atom::syscall::SyscallId::ioctl>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::IO, foundation::effects::Effect::Nondet> >\\]"
  "required for the satisfaction of .CtxFitsPtpClockReaderMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::IO, foundation::effects::Effect::Nondet> >\\]")
# The reader of no device.  Only a context that owns Test gets one, so an
# init context and a background context that opens files are refused at the
# mint.  The first regex names the call, and the second names the gate.
fixy_neg_compile_test(neg_os_empty_ptp_clock_reader_init_ctx
  "no matching function for call to .mint_empty_ptp_clock_reader\\(const fixy::ColdInitCtx&\\)"
  "required for the satisfaction of .CtxFitsEmptyPtpClockReaderMint<Ctx>.")
fixy_neg_compile_test(neg_os_empty_ptp_clock_reader_bg_ctx
  "no matching function for call to .mint_empty_ptp_clock_reader\\(const \\{anonymous\\}::BackgroundFsCtx&\\)"
  "required for the satisfaction of .CtxFitsEmptyPtpClockReaderMint<Ctx>.")
fixy_test(test_os_sched)
# The page faults of the process: the count of the kernel, and a read that a filter refuses.
fixy_test(test_os_process_usage)
fixy_test(test_os_grant_key_set)
# The memory headroom of the cgroup of the process: the parse of each file,
# and the read of the host.
fixy_test(test_os_cgroup)
fixy_test(test_os_pages)
# The test door of a refused decommit: a refused decommit keeps the bytes of
# its range, and the state lives in the one reservation and moves with it.
fixy_test(test_os_decommit_refusal)
# The purger of the host: one purger at a time, the start of the period at
# the first purge, the decay, a kept reading, and a trim that keeps the period.
fixy_test(test_os_chunk_purger)
# The memory helper: its start and its end, takes that meet its end, a refused
# start, a purger of the program, the setting, and its signals.
fixy_test(test_os_memory_helper test_os_memory_helper.cpp
          $<TARGET_OBJECTS:fixy_test_thread_limit>)
# The memory helper at the limits of two nested groups: a hit of each group, and
# stops and an end of the process in the middle of an answer to a hit.  The skip
# code tells of a host that gives the test no group.  The tsan preset needs none,
# because the helper watches nothing there.
fixy_test(test_os_memory_helper_limit test_os_memory_helper_limit.cpp limited_group.cpp)
set_property(TEST test_os_memory_helper_limit PROPERTY SKIP_RETURN_CODE 77)
# What the memory helper returns while a program works, while it pauses and after
# it stopped, over programs with a stated time.
fixy_test(test_return_budget)
# The life of the memory helper: forks beside its steps, the end of the first
# thread, and an exit beside a step.
fixy_test(test_memory_helper_life)
# The memory helper of a program that states no setting, in a process with one CPU,
# with two, and with a CPU limit of less than two.  The wrapper stands before the
# read of the limit.  Its name is the symbol of that read, so a read with another
# signature fails the test.
fixy_test(test_memory_helper_cores)
target_link_options(test_memory_helper_cores PRIVATE
  "-Wl,--wrap=_ZN4fixy6cgroup6detail23has_less_cpu_time_than_Ej")
# The memory helper in a program that links no library of the base and opens one
# with dlopen.  The first library starts the helper in a call, and the second one
# starts and ends it in its constructor.
add_library(test_memory_helper_of_a_library SHARED memory_helper_library.cpp)
add_library(test_memory_helper_of_a_constructor SHARED memory_helper_library.cpp)
target_compile_definitions(test_memory_helper_of_a_constructor PRIVATE MEMORY_HELPER_IN_CONSTRUCTOR)
add_executable(test_memory_helper_library test_memory_helper_library.cpp)
target_include_directories(test_memory_helper_library PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(test_memory_helper_library PRIVATE crucible_dialect ${CMAKE_DL_LIBS})
foreach(_name test_memory_helper_of_a_library test_memory_helper_of_a_constructor)
  target_link_libraries(${_name} PRIVATE fixy)
  add_dependencies(test_memory_helper_library ${_name})
endforeach()
target_compile_definitions(test_memory_helper_library PRIVATE
  MEMORY_HELPER_LIBRARY_PATH="$<TARGET_FILE:test_memory_helper_of_a_library>"
  MEMORY_HELPER_CONSTRUCTOR_PATH="$<TARGET_FILE:test_memory_helper_of_a_constructor>")
if(CRUCIBLE_SAN_COMPILE_FLAGS)
  foreach(_name test_memory_helper_library test_memory_helper_of_a_library test_memory_helper_of_a_constructor)
    target_compile_options(${_name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${_name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endforeach()
endif()
add_test(NAME test_memory_helper_library COMMAND test_memory_helper_library)
set_tests_properties(test_memory_helper_library PROPERTIES LABELS "fixy")
# The slot of a page range: a fill, a read and an empty, and readers that
# race one writer and see only the range and the label of one fill.
fixy_test(test_os_page_range_slot)
# qemu-user has no mlock2, and it refuses the THP options of prctl with
# einval.  The page test accepts those two refusals only under the emulator.
crucible_test_reads_emulator(test_os_pages)

# A SCHED_DEADLINE class carries its CBS budget in the type.  A budget
# that the kernel does not admit fails the class-body static_assert at the
# instantiation of the class.
fixy_neg_compile_test(neg_os_sched_class_deadline_runtime_exceeds_deadline
  "static assertion failed: SchedClass<Deadline, \\.\\.\\.>: SCHED_DEADLINE requires RuntimeNs < DeadlineNs <= PeriodNs"
  "In instantiation of .class fixy::SchedClass<foundation::algebra::lattices::SchedulerPolicy::Deadline, int, 100, 50, 200>.")

# ── The pin proof has one door ───────────────────────────────────────
#
# CpuPinned asserts the thread was pinned to its mask.  Three public
# constructors and one free mint used to hand one out with no evidence,
# and a forged single-core pin satisfies IsSingletonCpuPin, which is the
# whole gate on TscReader — so a forged pin reads a per-core counter
# across cores and the replay silently stops reproducing.
#
# fixy::sched::mint_affinity is the sole friend of the sole constructor
# now.  One fixture per closed route, because closing three and leaving
# the fourth open is the failure this discipline keeps finding.  Each
# second regex is a string the diagnostic carries and the fixture source
# does not, so the source echo cannot satisfy its own gate.
fixy_neg_compile_test(neg_os_cpu_pinned_value_ctor
  "is private within this context"
  "CpuPinned\\(Unit, uint64_t\\)")

fixy_neg_compile_test(neg_os_cpu_pinned_default_ctor
  "use of deleted function"
  "a default-constructed CpuPinned would claim a pin nobody performed")

fixy_neg_compile_test(neg_os_cpu_pinned_in_place_ctor
  "no matching function for call"
  "CpuPinned\\(<brace-enclosed initializer list>\\)")

fixy_neg_compile_test(neg_os_cpu_pinned_free_mint
  "is not a member of"
  "mint_cpu_pinned. is not a member of .fixy")

fixy_neg_compile_test(neg_os_cpu_pinned_copied
  "use of deleted function"
  "a pin proof cannot be duplicated")

# A deleted copy with a defaulted move left the pin trivially copyable,
# so std::bit_cast built one.  The move is user-provided now.
fixy_neg_compile_test(neg_os_cpu_pinned_bit_cast
  "no matching function for call to .bit_cast"
  "is_trivially_copyable_v<_To>")

fixy_neg_compile_test(neg_os_cpu_pinned_start_as_array
  "no matching function for call to .start_as_array<Pin>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::CpuPinned<")

# ── A clock reading comes only from a read of that clock ────────────
#
# The value constructor, the in_place constructor, the free mint and
# peek_mut each stamped a value that no clock returned.  The one stamp is
# private to the readers of fixy/os/Time.h now, and the reading is not
# trivially copyable, so no byte pattern becomes a reading.
fixy_neg_compile_test(neg_os_clock_source_value_ctor
  "is private within this context"
  "fixy::ClockSource<Source, T>::ClockSource\\(T\\)")

fixy_neg_compile_test(neg_os_clock_source_bit_cast
  "no matching function for call to .bit_cast"
  "is_trivially_copyable_v<_To>")

fixy_neg_compile_test(neg_os_clock_source_start_as_array
  "no matching function for call to .start_as_array<Reading>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::ClockSource<")

fixy_neg_compile_test(neg_os_clock_source_peek_mut
  "has no member named .peek_mut"
  "class fixy::ClockSource<foundation::algebra::lattices::ClockSource::Boot, long unsigned int>")

# elapsed_since gives a span only between two readings of one clock that
# never steps back, so a pair of the realtime clock and a pair of two clocks
# do not compile.
fixy_neg_compile_test(neg_os_clock_elapsed_since_realtime
  "no matching function for call to .fixy::ClockSource<foundation::algebra::lattices::ClockSource::Realtime, long unsigned int>::elapsed_since"
  "requires +is_non_decreasing")
fixy_neg_compile_test(neg_os_clock_elapsed_since_other_clock
  "neg_os_clock_elapsed_since_other_clock\\.cpp:[0-9]+:[0-9]+: error: cannot convert .const fixy::ClockSource<foundation::algebra::lattices::ClockSource::Boot, long unsigned int>."
  "to .const fixy::ClockSource<foundation::algebra::lattices::ClockSource::Monotonic, long unsigned int>&.")

# ── The places of a talking call end after its tasks ────────────────
#
# run_talking_thread_tasks writes the address of each place into its task, and the
# body stands in another unit.
fixy_neg_compile_test(neg_os_thread_places_end_before_the_tasks
  "neg_os_thread_places_end_before_the_tasks\\.cpp:18:[0-9]+: error: this use reads a borrow of places in tasks"
  "neg_os_thread_places_end_before_the_tasks\\.cpp:15:[0-9]+: note: this call keeps the borrow in the object")

# ── A thread-name witness comes only from mint_thread_name ──────────
#
# The witness was an aggregate.  Its one constructor is private now, the
# mint is the sole friend, and the witness is neither copyable nor movable,
# so it stays in the frame of the thread that it names.  GCC reports a
# class whose copy and move are deleted as trivially copyable, so the
# bit_cast route is refused by the deleted move, which the third fixture
# keeps.
fixy_neg_compile_test(neg_os_thread_named_forged
  "is private within this context"
  "fixy::ThreadNamed<Name>::ThreadNamed\\(\\)")

fixy_neg_compile_test(neg_os_thread_named_moved
  "use of deleted function"
  "a move could carry it to a thread that carries no such name")

fixy_neg_compile_test(neg_os_thread_named_bit_cast
  "no matching function for call to .bit_cast<fixy::ThreadNamed<"
  "the expression .is_trivially_copyable_v<_To> \\[with _To = fixy::ThreadNamed<fixy::thread::ThreadName\\{.forged[^}]*\\}>\\]. evaluated to .false.")

fixy_neg_compile_test(neg_os_thread_named_start_as_array
  "no matching function for call to .start_as_array<Witness>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::ThreadNamed<")

# The name mint asks for an init context.  One fixture for a background
# context, and one for a value that is not a context.
# The context of one thread gives no bare source to a body of a thread door.
fixy_neg_compile_test(neg_thread_ctx_unwrapped_to_a_thread
  "invalid .static_cast. from type .const foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, foundation::effects::main_thread>. to type .const foundation::effects::Bg&."
  "neg_thread_ctx_unwrapped_to_a_thread.cpp:21:[0-9]+: error")
# A context of calling_thread stays on the thread that holds it, and no route
# goes from it back to a named brand.
fixy_neg_compile_test(neg_calling_thread_ctx_crosses_to_a_thread
  "run_joined: the body captures .erased. \\(field __erased, type const foundation::effects::Ctx<foundation::effects::Bg,"
  "A context names the thread of its owner.  Take the context that the door gives to the body as its parameter, and capture no context")
fixy_neg_compile_test(neg_calling_thread_ctx_to_a_named_brand
  "no matching function for call to .foundation::effects::Ctx<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, \\{anonymous\\}::DriverThread>"
  "neg_calling_thread_ctx_to_a_named_brand.cpp:20:[0-9]+: error")
fixy_neg_compile_test(neg_os_thread_name_bg_ctx
  "no matching function for call to .mint_thread_name<\"crux-bg\">\\(const \\{anonymous\\}::BgDrainCtx&\\)."
  "required for the satisfaction of .CtxIsInitPhase<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_os_thread_name_not_a_ctx
  "no matching function for call to .mint_thread_name<\"crux-int\">\\(int\\)."
  "required for the satisfaction of .CtxIsInitPhase<Ctx>. \\[with Ctx = int\\]")

# ── The TSC reader recognises a pin by reflection ────────────────────
#
# IsSingletonCpuPin recognises a CpuPinned by the reflection query of
# foundation/reflect/Instance.h.  The first fixture is a class that
# copies the shape of a pin, refused at the mint.  The second tries to
# specialize the variable template the concept once read, which let a
# translation unit declare any class a pin.  That template is gone, so
# the specialization names nothing.
fixy_neg_compile_test(neg_os_tsc_reader_shape_of_a_pin
  "required for the satisfaction of .IsInstanceOf<T, \\^\\^fixy::CpuPinned>. .with T = forged_pin::CopiedShape"
  "required for the satisfaction of .IsSingletonCpuPin<PinT>.")
fixy_neg_compile_test(neg_os_tsc_reader_recogniser_specialized
  "expected initializer before .<. token"
  "neg_os_tsc_reader_recogniser_specialized\\.cpp:22:38: error:")

# The rest of the gate of the TSC mint: the pin is given up, not lent, it
# has the explicit posture, and the context is off the foreground path.
fixy_neg_compile_test(neg_os_tsc_reader_lvalue_pin
  "no matching function for call to .mint_tsc_reader<fixy::time::TscMode::Raw>\\(const \\{anonymous\\}::InitCtx&, \\{anonymous\\}::Pin&\\)."
  "the expression .!\\(is_reference_v<PinT>\\) \\[with PinT = fixy::CpuPinned<")
fixy_neg_compile_test(neg_os_tsc_reader_auto_posture
  "no matching function for call to .mint_tsc_reader<fixy::time::TscMode::Raw>\\(const \\{anonymous\\}::InitCtx&"
  "the expression .pin_meets_posture\\(.*\\(\\^\\^ PinT, fixy::PinningPosture::PinnedExplicit\\) \\[with PinT = fixy::CpuPinned<.*fixy::PinningPosture::PinnedAuto, int>\\]. evaluated to .false.")
# The posture of a pin is read from its template arguments by a function
# that is not a template, so a specialization that makes each pin explicit
# matches no template.
fixy_neg_compile_test(neg_os_pin_meets_posture_specialized
  "template-id .pin_meets_posture<>. for .consteval bool fixy::pin_meets_posture\\(std::meta::info, PinningPosture\\). does not match any template declaration"
  "neg_os_pin_meets_posture_specialized\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_os_tsc_reader_foreground_ctx
  "no matching function for call to .mint_tsc_reader<fixy::time::TscMode::Raw>\\(const fixy::HotFgCtx&"
  "required for the satisfaction of .CtxFitsMonotonicClock<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
# TscMode has no mode of std::chrono::steady_clock.  A TSC reader reads the
# counter in each mode, so such a mode is a copy of Raw under a false name.
fixy_neg_compile_test(neg_os_tsc_mode_steady_clock_fallback
  ".SteadyClockFallback. is not a member of .fixy::time::TscMode."
  "neg_os_tsc_mode_steady_clock_fallback\\.cpp:9:[0-9]+: error:")

# The grant keys of fixy/os/GrantKey.h.  mint_grant_key refuses a call that
# its grant set does not hold and a call that the primitive does not issue,
# and no key comes from a braced list, because the constructor of a key is
# private.
fixy_neg_compile_test(neg_os_grant_key_not_granted
  "no matching function for call to .mint_grant_key<"
  "required for the satisfaction of .GrantsCall<S, Grants>.")
fixy_neg_compile_test(neg_os_grant_key_not_primitive
  "no matching function for call to .mint_grant_key<"
  "required for the satisfaction of .PrimitiveCall<S>.")
fixy_neg_compile_test(neg_os_grant_key_without_mint
  "neg_os_grant_key_without_mint\\.cpp:[0-9]+:[0-9]+: error:"
  "fixy::GrantKey<S>::GrantKey\\(\\) .*. is private within this context")
# The mint from a Pack refuses a Pack that no module states as a grant set,
# also a new Pack of one call of a stated grant set (the grant sets).
fixy_neg_compile_test(neg_os_grant_key_unstated_pack
  "no matching function for call to .mint_grant_key<fixy::atom::syscall::SyscallId::mlock"
  "the expression .fixy::GrantSet<Grants>::is_stated .* evaluated to .false.")
fixy_neg_compile_test(neg_os_grant_key_second_set_for_one_call
  "no matching function for call to .mint_grant_key<fixy::atom::syscall::SyscallId::munlock"
  "the expression .fixy::GrantSet<Grants>::is_stated .* evaluated to .false.")
# The mint of a key from a context refuses a context whose row does not admit
# the row of the call, and a call that the primitive does not issue.
fixy_neg_compile_test(neg_os_grant_key_context_not_admitted
  "no matching function for call to .mint_grant_key<"
  "required for the satisfaction of .CtxAdmits<")
fixy_neg_compile_test(neg_os_grant_key_context_not_primitive
  "no matching function for call to .mint_grant_key<"
  "required for the satisfaction of .PrimitiveCall<S>.")
# The mint of a key set refuses a context whose row does not admit one of the
# calls, and a call that stands twice.  The subset of a set takes only calls of
# the set.
fixy_neg_compile_test(neg_os_grant_keys_context_not_admitted
  "no matching function for call to .mint_grant_keys<"
  "the expression .\\(ContextAdmitsCall<Calls, Ctx> && \\.\\.\\.\\) .* evaluated to .false.")
fixy_neg_compile_test(neg_os_grant_keys_call_twice
  "no matching function for call to .mint_grant_keys<"
  "required for the satisfaction of .GrantCallSet<")
fixy_neg_compile_test(neg_os_grant_keys_subset_outside
  "no matching function for call to .*subset<fixy::atom::syscall::SyscallId::write>"
  "holds_call_v<")
# A key names its call.  The primitive key of one call comes from no grant key
# of another call, and a door that takes the key of one call takes no key of
# another.  So a helper issues the call of the key that it takes, whatever its
# name.
fixy_neg_compile_test(neg_os_primitive_key_of_another_call
  "conversion from .SyscallKey<foundation::os::Syscall::munlock>. to non-scalar type .SyscallKey<foundation::os::Syscall::mlock>. requested"
  "neg_os_primitive_key_of_another_call\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_os_page_door_key_of_another_call
  "no matching function for call to .lock_pages\\("
  "cannot convert .unlock. \\(type .const fixy::GrantKey<fixy::atom::syscall::SyscallId::munlock>.\\) to type .fixy::GrantKey<fixy::atom::syscall::SyscallId::mlock>.")

# ── Every scheduling door reads one gate ─────────────────────────────
#
# mint_affinity, mint_scheduler_policy and mint_priority read the same
# gate as apply_affinity_to_mask: the context must own Bg or Init.  Two
# fixtures for each mint.  The first context is the foreground one,
# with the empty row.  The second is a test context, with a wide row
# that still holds neither effect.  The second regex names the gate as
# the compiler spells its context, which the fixture source does not.
fixy_neg_compile_test(neg_os_sched_mint_affinity_foreground_ctx
  "no matching function for call to .mint_affinity<"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_mint_affinity_test_ctx
  "no matching function for call to .mint_affinity<"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, "
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_mint_scheduler_policy_foreground_ctx
  "no matching function for call to .mint_scheduler_policy<"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_mint_scheduler_policy_test_ctx
  "no matching function for call to .mint_scheduler_policy<"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, "
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_mint_priority_foreground_ctx
  "no matching function for call to .mint_priority<5>"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_mint_priority_test_ctx
  "no matching function for call to .mint_priority<5>"
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, "
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")

# The prior mask of a pin ends through restore(), hold() or keep().  An assignment
# would lose the first mask of a thread that pins two times, and a dropped one keeps the
# pin with no word of the caller.
fixy_neg_compile_test(neg_os_sched_prior_mask_replaced
  "use of deleted function .fixy::sched::PriorAffinity& fixy::sched::PriorAffinity::operator=\\(fixy::sched::PriorAffinity&&\\)"
  "an assignment would lose the mask that this object holds: end it with restore\\(\\), hold\\(\\) or keep\\(\\) first")
fixy_neg_compile_test(neg_os_sched_prior_mask_forgotten
  "a linear sum can end with a payload that no consumer took: .*is_pinned: pinned"
  "neg_os_sched_prior_mask_forgotten\\.cpp:14:[0-9]+: error")
# A held pin ends on its own thread, and no second pin takes its name.
fixy_neg_compile_test(neg_os_sched_held_pin_crosses_to_a_thread
  "run_joined: the body captures .held."
  "HeldAffinity")
fixy_neg_compile_test(neg_os_sched_held_pin_replaced
  "use of deleted function .fixy::sched::HeldAffinity& fixy::sched::HeldAffinity::operator=\\(fixy::sched::HeldAffinity&&\\)"
  "an assignment would leave the thread on the mask between two pins: give each pin a holder of its own")
# A scheduling proof exists only inside the frame of its mint.  A body that
# gives the proof back by value needs the copy that the proof deletes, and a
# body that gives the borrow back binds to the deleted overload of a frame.
fixy_neg_compile_test(neg_os_sched_frame_moves_proof_out
  "use of deleted function .fixy::sched::SchedPriority<Nice>::SchedPriority\\(const fixy::sched::SchedPriority<Nice>&\\)"
  "a nice value belongs to the thread that set it, and a copy could reach another thread"
  "the result of a scheduling frame leaves the frame, so it holds no reference and no address")
fixy_neg_compile_test(neg_os_sched_frame_keeps_borrow
  "use of deleted function"
  "the result of a scheduling frame leaves the frame, so it holds no reference and no address")
fixy_neg_compile_test(neg_os_sched_frame_stores_borrow
  "use of deleted function .void fixy::sched::mint_priority\\(const Ctx&, fixy::GrantKey<fixy::atom::syscall::SyscallId::setpriority>, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# A body of a scheduling frame that keeps the borrow of the proof, and a body
# that holds a token by value, meet the store twin and the linear twin of
# each frame mint.
fixy_neg_compile_test(neg_os_sched_policy_frame_stores_borrow
  "use of deleted function .void fixy::sched::mint_scheduler_policy\\(const Ctx&, fixy::GrantKey<Call>, Body&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_os_sched_policy_frame_holds_linear
  "use of deleted function .void fixy::sched::mint_scheduler_policy\\(const Ctx&, fixy::GrantKey<Call>, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_os_sched_priority_frame_holds_linear
  "use of deleted function .void fixy::sched::mint_priority\\(const Ctx&, fixy::GrantKey<fixy::atom::syscall::SyscallId::setpriority>, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")

# The runtime mask door reads the same gate, and apply_affinity_to_cpu
# calls it.  The same two contexts.
fixy_neg_compile_test(neg_os_sched_apply_affinity_to_mask_foreground_ctx
  "no matching function for call to .apply_affinity_to_mask."
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_sched_apply_affinity_to_mask_test_ctx
  "no matching function for call to .apply_affinity_to_mask."
  "required for the satisfaction of .CtxFitsRuntimeAffinity<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, "
  "Es = \\{foundation::effects::Effect::Bg, foundation::effects::Effect::Init\\}\\]. evaluated to .false.")

# ── The positive tests of the mapping and io_uring surfaces ───────────
#
# The negative-compile fixtures say what the gates refuse.  These two
# tests say what the mints do: they make real mappings, set up a real
# ring and move real bytes, so a mint that compiles and returns garbage
# fails.
#
# Legs the kernel refuses are skipped rather than failed.  io_uring can
# be off entirely, and copy_file_range refuses some filesystem pairs.
fixy_test(test_os_mmap)
fixy_test(test_os_stdio)

# The lines of a file through the scoped read and the line reader: the order
# of the lines, a last line with no newline, the count of the long lines, a
# stop, and the open step of a missing file.
fixy_test(test_os_file_lines)

# The readers of the facts of a host: each parse on crafted text, and each
# live read on this host, whose facts agree with each other.
fixy_test(test_os_host_reads)

# A visitor of the lines of a file stores no borrow outside the call, so no
# line outlives the buffer of its reader.
fixy_neg_compile_test(neg_os_file_lines_keeps_a_line
  "use of deleted function .void fixy::os::for_each_file_line\\(foundation::core::IO, foundation::core::Block, foundation::os::AbsoluteCText, Visitor&&\\)"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_os_file_lines_keeps_a_line_for_its_next_call
  "use of deleted function .void fixy::os::for_each_file_line\\(foundation::core::IO, foundation::core::Block, foundation::os::AbsoluteCText, Visitor&&\\)"
  "refuses a View or a Ref that the body holds by value and that its call can change")
fixy_test(test_os_io)
fixy_test(test_os_write_pipe_signal)
# A step of a reader of lines that holds a token by value: the linear twin of
# with_next_line_from_ refuses it at the call with its reason.
fixy_neg_compile_test(neg_os_line_reader_step_holds_a_linear_value
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line_from_\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# A body of a line that gives the line, or a value that holds a part of it:
# the result twin of with_next_line refuses it at the call with its reason.
fixy_neg_compile_test(neg_os_line_reader_body_gives_the_line
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "the result of a frame door leaves the frame, so it holds no reference and no address")
fixy_neg_compile_test(neg_os_line_reader_body_gives_a_part_of_the_line
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "the result of a frame door leaves the frame, so it holds no reference and no address")
# A body of a line that writes the line into a place of the caller: the store
# twin of with_next_line refuses it at the call with its reason.
fixy_neg_compile_test(neg_os_line_reader_body_stores_the_line
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "a body of a frame door stores no borrow outside the frame")
# A body of a line that holds a token by value: the linear twin of
# with_next_line refuses it at the call with its reason.
fixy_neg_compile_test(neg_os_line_reader_body_holds_a_linear_value
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# A body or a step of a line that reaches its reader, by a capture, or through
# a member of a class that it holds: the reach twin of the door refuses it at
# the call with its reason.
fixy_neg_compile_test(neg_os_line_reader_body_reaches_its_reader
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "a body of a line reaches its reader")
fixy_neg_compile_test(neg_os_line_reader_body_reaches_its_reader_through_a_class
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line\\("
  "a body of a line reaches its reader")
fixy_neg_compile_test(neg_os_line_reader_step_reaches_its_reader
  "use of deleted function .void fixy::os::LineReader<Capacity>::with_next_line_from_\\("
  "a step or a body of a line reaches its reader")

# The ring mint: a context without Block, a submission count that is not
# a power of two, and one ring flag named two times.
fixy_neg_compile_test(neg_os_io_uring_ring_ctx_lacks_block
  "no matching function for call to .mint_io_uring_ring<\\{anonymous\\}::Engine, \\{anonymous\\}::Sq8>\\(const \\{anonymous\\}::IoOnlyCtx&\\)."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO>\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_io_uring_ring_sq_not_pow2
  "no matching function for call to .mint_io_uring_ring<\\{anonymous\\}::Engine, \\{anonymous\\}::Sq7>\\(const \\{anonymous\\}::IoBlockCtx&\\)."
  "the expression .sq_entries_is_pow2_v<Atoms ...> \\[with Atoms = \\{fixy::atom::io::engine<fixy::io::engine::IoUring>, fixy::atom::io::sq_entries<7>\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_io_uring_ring_read_through_its_borrow
  "no matching function for call to .read_full\\(\\{anonymous\\}::IoBlockCtx&, fixy::io::IoRingRef"
  "the expression .\\(.*\\) == .* \\[with Held = fixy::os::RightSet::ring_enter; Needed = fixy::os::RightSet::read\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_io_uring_ring_borrow_of_a_temporary
  "use of deleted function .void fixy::io::IoUringRing<Shape>::ref\\(\\) const &&"
  "the borrow of a temporary ring dangles at the end of the full expression")
fixy_neg_compile_test(neg_os_io_uring_ring_repeated_flag
  "no matching function for call to .mint_io_uring_ring<\\{anonymous\\}::Engine, \\{anonymous\\}::Sq8, \\{anonymous\\}::SqPoll, \\{anonymous\\}::SqPoll>\\(const \\{anonymous\\}::IoBlockCtx&\\)."
  "the expression .!\\(RepeatsAnAtomOf<.*, Atoms ...>\\) \\[with Atoms = \\{.*fixy::atom::io::ring_flag<fixy::io::ring_flag::SqPoll>, fixy::atom::io::ring_flag<fixy::io::ring_flag::SqPoll>\\}\\]. evaluated to .false.")

# ── A discard of pages runs under the pool of its own mapping ────────
#
# fixy/os/LockedMmap.h holds a mapping and its pool in one object, and its
# release-aware advice asks that pool.  test_os_locked_mmap runs it.  These
# fixtures show the routes that stay closed: a discard of a plain mapping
# with a token from outside, an object that no mint made, a View of the
# pages out of a read body, a mapping that a write body puts into the lock,
# an advice on the release-aware door that discards no page, a memory policy
# that a read body sets, a memory policy of a shared mapping, an end of the
# lock with no Nondet or of a const object, a write body that takes the mapping
# out of its lock, and a discard of the mapping that left its lock.
# test_os_locked_mmap_foreign maps the descriptor of shared memory, of a ring of
# io_uring, of a BPF array and of a perf ring, and shows which object the test
# of a foreign object refuses.
fixy_test(test_os_locked_mmap_foreign)
# The farm refuses the setup of the ring, and then it takes no pass of the test.
crucible_near_target(test_os_locked_mmap_foreign)
fixy_test(test_os_locked_mmap)
# A LockedMmap holds no page of hugetlb: the discard of such a page can lose
# it (the locked map of huge pages of fixy/os/LockedMmap.h).  The anonymous
# mint and the file mint refuse the share HugeTLB in the pack.
fixy_neg_compile_test(neg_os_locked_mmap_anon_of_huge_pages
  "no matching function for call to .mint_locked_mmap_anon<\\{anonymous\\}::WriteCopy, \\{anonymous\\}::Anonymous, \\{anonymous\\}::HugePages>\\("
  "required for the satisfaction of .LockHoldsNoHugePages<Atoms \\.\\.\\.>. .with Atoms = .*fixy::atom::mmap::with_share<fixy::mmap::share::HugeTLB>")
fixy_neg_compile_test(neg_os_locked_mmap_anon_locked_share
  "no matching function for call to .mint_locked_mmap_anon<\\{anonymous\\}::WriteCopy, \\{anonymous\\}::Anonymous, \\{anonymous\\}::KeptInMemory>\\("
  "required for the satisfaction of .LockHoldsNoLockedShare<Atoms \\.\\.\\.>. .with Atoms = .*fixy::atom::mmap::with_share<fixy::mmap::share::Locked>")
fixy_neg_compile_test(neg_os_locked_mmap_file_of_huge_pages
  "no matching function for call to .mint_locked_mmap<\\{anonymous\\}::ReadWrite, \\{anonymous\\}::Shared, \\{anonymous\\}::HugePages>\\("
  "required for the satisfaction of .LockHoldsNoHugePages<Atoms \\.\\.\\.>. .with Atoms = .*fixy::atom::mmap::with_share<fixy::mmap::share::HugeTLB>")
fixy_neg_compile_test(neg_os_locked_mmap_discard_of_a_plain_mapping
  "neg_os_locked_mmap_discard_of_a_plain_mapping\\.cpp:39:[0-9]+: error:"
  ".advise_release_aware. is not a member of .fixy::mmap.")
fixy_neg_compile_test(neg_os_locked_mmap_built_without_mint
  "neg_os_locked_mmap_built_without_mint\\.cpp:22:[0-9]+: error:"
  ".constexpr fixy::mmap::LockedMmapKey::LockedMmapKey\\(\\). is private within this context")
fixy_neg_compile_test(neg_os_locked_mmap_read_body_gives_a_view_out
  "use of deleted function .void fixy::SharedLocked<T, Tag, Brand>::with_read\\(const Ctx&, Body&&\\)"
  "the result of a body of a lock leaves the lock, so it holds no reference and no address")
fixy_neg_compile_test(neg_os_locked_mmap_write_body_assigns_the_region
  "neg_os_locked_mmap_write_body_assigns_the_region\\.cpp:38:[0-9]+: error: no match for .operator=."
  "operand types are .fixy::mmap::LockedRegion<")
fixy_neg_compile_test(neg_os_locked_mmap_safe_advice_on_release_door
  "advise_release_aware<fixy::mmap::advice::WillNeed>\\(const \\{anonymous\\}::MapCtx&\\)."
  "required for the satisfaction of .DiscardsPages<Advice>. .with Advice = fixy::mmap::advice::WillNeed.")
fixy_neg_compile_test(neg_os_locked_mmap_policy_in_a_read_body
  "neg_os_locked_mmap_policy_in_a_read_body\\.cpp:30:[0-9]+: error: passing .const fixy::mmap::LockedRegion<.*. as .this. argument discards qualifiers"
  "in call to .*fixy::mmap::LockedRegion<Tag, Prot, Share, Brand>::set_memory_policy\\(const Ctx&, const foundation::os::NumaNodeSet&\\) &")
fixy_neg_compile_test(neg_os_locked_mmap_policy_of_a_shared_mapping
  "neg_os_locked_mmap_policy_of_a_shared_mapping\\.cpp:31:[0-9]+: error: no matching function for call to .fixy::mmap::LockedRegion<.*::set_memory_policy<fixy::NumaPolicy::bind>"
  "required for the satisfaction of .CtxFitsRegionPolicy<Ctx, Share>.*Share = fixy::mmap::share::Shared")
fixy_neg_compile_test(neg_os_locked_mmap_end_ctx_lacks_nondet
  "neg_os_locked_mmap_end_ctx_lacks_nondet\\.cpp:28:[0-9]+: error: no matching function for call to .fixy::LockedMmap<.*::end_lock\\(const \\{anonymous\\}::MapCtx&\\)."
  "required for the satisfaction of .CtxOwnsCapability<CtxT, foundation::effects::Effect::Nondet>.")
fixy_neg_compile_test(neg_os_locked_mmap_end_of_a_const_object
  "neg_os_locked_mmap_end_of_a_const_object\\.cpp:30:[0-9]+: error: passing .const fixy::LockedMmap<.*. as .this. argument discards qualifiers"
  "in call to .*fixy::LockedMmap<Tag, Prot, Share, Brand>::end_lock\\(const Ctx&\\)")
fixy_neg_compile_test(neg_os_locked_mmap_write_body_takes_the_mapping
  "neg_os_locked_mmap_write_body_takes_the_mapping\\.cpp:33:[0-9]+: error: .constexpr fixy::SharedLockEndKey<T>::SharedLockEndKey\\(\\)"
  "T = fixy::mmap::LockedRegion<.* is private within this context")
fixy_neg_compile_test(neg_os_locked_mmap_discard_after_the_end
  "neg_os_locked_mmap_discard_after_the_end\\.cpp:35:[0-9]+: error: .class fixy::OwnedMmap<"
  "has no member named .advise_release_aware.")
# The three mints of a LockedMmap have the gates of the mints of a mapping.
# Two fixtures for each mint: a context without Block, and the licence of a
# shared file, the fresh brand of the exclusive, or the share of a foreign
# descriptor.  A third fixture of the last mint gives it a raw int.
fixy_neg_compile_test(neg_os_locked_mmap_ctx_lacks_block
  "no matching function for call to .mint_locked_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Faults>\\(\\{anonymous\\}::IoOnlyCtx&, "
  "required for the satisfaction of .CtxFitsLockedFileMint<Ctx, Marker, Kind, Rights, Atoms ...>."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO>.. evaluated to .false.")
fixy_neg_compile_test(neg_os_locked_mmap_shared_file_without_licence
  "no matching function for call to .mint_locked_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .SharedFileMapIsLicensed<Kind, ")
fixy_neg_compile_test(neg_os_locked_mmap_anon_ctx_lacks_block
  "no matching function for call to .mint_locked_mmap_anon<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(\\{anonymous\\}::IoOnlyCtx&, "
  "required for the satisfaction of .CtxFitsLockedAnonMint<Ctx, Marker, Atoms ...>."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO>.. evaluated to .false.")
fixy_neg_compile_test(neg_os_locked_mmap_anon_erased_exclusive
  "no matching function for call to .mint_locked_mmap_anon<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .IsFreshBrand<Brand>. .with Brand = foundation::brand::DefaultBrand.")
fixy_neg_compile_test(neg_os_locked_mmap_foreign_ctx_lacks_block
  "no matching function for call to .mint_locked_mmap_foreign<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared>\\(\\{anonymous\\}::IoOnlyCtx&, "
  "required for the satisfaction of .CtxFitsLockedForeignMint<Ctx, Marker, Atoms ...>."
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO>.. evaluated to .false.")
fixy_neg_compile_test(neg_os_locked_mmap_foreign_anonymous_pack
  "no matching function for call to .mint_locked_mmap_foreign<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .CtxFitsLockedForeignMint<Ctx, Marker, Atoms ...>."
  "the expression .!\\(pack_has_anonymous_v<Atoms ...>\\) .*evaluated to .false.")
fixy_neg_compile_test(neg_os_locked_mmap_foreign_private_without_licence
  "no matching function for call to .mint_locked_mmap_foreign<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Private>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .PrivateForeignMapIsLicensed<.* .with Atoms = .*fixy::atom::mmap::with_share<fixy::mmap::share::Private>")
fixy_neg_compile_test(neg_os_locked_mmap_foreign_raw_int
  "no matching function for call to .mint_locked_mmap_foreign<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared>\\(\\{anonymous\\}::IoBlockCtx&, "
  "cannot convert .3. \\(type .int.\\) to type .fixy::mmap::ForeignDescriptor.")

# The plain advise surface refuses each advice that lets the kernel
# discard the pages, Free as well as DontNeed.  The MADV_* value of a tag
# is a row of a closed table, so no class of a caller brings a value of
# its own, and a specialization of a variable template of advice values
# names nothing.
# storage_of of fixy/os/Pages.h refuses a temporary, because the storage of
# the temporary ends at the end of the full expression.
fixy_neg_compile_test(neg_os_pages_storage_of_temporary
  "use of deleted function .void fixy::pages::storage_of\\(const T&&\\) \\[with T = PaddedRecord\\]."
  "the storage of a temporary object ends at the end of the full expression")
# A page range of fixy/os/Pages.h gives out no View, and no range comes from
# an address word and a count.
fixy_neg_compile_test(neg_os_page_range_to_view
  "conversion from .const fixy::pages::PageRange. to non-scalar type .const foundation::core::View<const std::byte>. requested"
  "neg_os_page_range_to_view\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_os_page_range_from_address
  "no matching function for call to .fixy::pages::PageRange::PageRange\\(<brace-enclosed initializer list>\\)."
  "neg_os_page_range_from_address\\.cpp:[0-9]+:[0-9]+: error:")
fixy_neg_compile_test(neg_os_mmap_free_on_safe_surface
  "no matching function for call to .advise<fixy::mmap::advice::Free>\\("
  "the expression .!\\(DiscardsPages<Advice>\\) \\[with Advice = fixy::mmap::advice::Free\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_mmap_foreign_advice_row
  "expected initializer before .<. token"
  "neg_os_mmap_foreign_advice_row\\.cpp:22:48: error:")

# ── A mapping is minted with the exclusive permission of its region ──
#
# mint_mmap and mint_mmap_anon read the tag and the brand of the
# permission the caller presents, and the mapping takes both.  Three
# fixtures for each mint, one reason each: a share where the exclusive
# is asked for, a context whose row lacks IO, and a capability token in
# the place of a context.
fixy_neg_compile_test(neg_os_mmap_shared_permission
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Faults>\\(\\{anonymous\\}::IoBlockCtx&, foundation::permissions::SharedPermissionGuard<"
  ".foundation::permissions::SharedPermissionGuard<\\{anonymous\\}::FileRegion, foundation::permissions::<lambda\\(\\)> >. is not derived from .const foundation::permissions::Permission<Tag, Brand>.")

fixy_neg_compile_test(neg_os_mmap_ctx_lacks_io
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Faults>\\(\\{anonymous\\}::BlockOnlyCtx&"
  "required for the satisfaction of .CtxFitsMmapMint<Ctx, Atoms ...>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Block> >"
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Block>.. evaluated to .false.")

fixy_neg_compile_test(neg_os_mmap_file_lacks_map_right
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Faults>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .CtxFitsFileMmapMint<Ctx, Kind, Rights, Atoms ...>."
  "required for the satisfaction of .FileRegionMintAdmits<Ctx, ")

# The gate of mint_mmap reads the gate of the region door through a member
# of a class that is not a template, and the return type of the member is
# the answer.  A unit that states a different answer in an explicit
# specialization of the member does not keep that return type, so the
# language refuses it.
fixy_neg_compile_test(neg_os_mmap_forged_region_gate
  "error: template-id .region<\\{anonymous\\}::IoBlockCtx, fixy::mmap::prot::Exec, fixy::mmap::share::Anonymous>. for .constexpr std::true_type fixy::mmap::detail::region_gates_::region\\("
  "does not match any template declaration")
fixy_neg_compile_test(neg_os_mmap_forged_file_region_gate
  "error: template-id .file_region<\\{anonymous\\}::IoBlockCtx, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared, fixy::os::kind::File, fixy::os::RightSet::write>. for .constexpr std::true_type fixy::mmap::detail::region_gates_::file_region\\("
  "does not match any template declaration")
# The prot of a pack comes from a member of a class that is not a template,
# and the argument of its return type is the prot.  A unit that states a
# different prot in an explicit specialization of the member does not keep
# that return type, so the language refuses it.
fixy_neg_compile_test(neg_os_mmap_forged_pack_prot
  "error: template-id .prot<fixy::mmap::prot::Exec>. for .constexpr std::type_identity<fixy::mmap::prot::ReadOnly> fixy::mmap::detail::atom_parts_::prot\\("
  "does not match any template declaration")
# The primary share of a pack comes from a member of the same class, and the
# language refuses a different share in the same way.
fixy_neg_compile_test(neg_os_mmap_forged_pack_share
  "error: template-id .share<fixy::mmap::share::Private>. for .constexpr std::type_identity<fixy::mmap::share::Shared> fixy::mmap::detail::atom_parts_::share\\("
  "does not match any template declaration")
# The modifiers that one atom adds to the list of the region door come from a
# member of a class that is not a template, and its return type is the list.
# A unit that states a licence for an atom that adds none does not keep that
# return type, so the language refuses it.
fixy_neg_compile_test(neg_os_mmap_forged_pack_modifier
  "error: template-id .of<fixy::atom::mmap::with_prot<fixy::mmap::prot::Exec> >. for .constexpr fixy::mmap::detail::region_modifiers<fixy::atom::mmap::trusted_jit> fixy::mmap::detail::modifier_parts_::of\\("
  "does not match any template declaration")
# The modifier list of a pack comes from a function at namespace scope that
# is not a template, so an explicit specialization of the function matches
# no template.
fixy_neg_compile_test(neg_os_mmap_forged_pack_modifier_list
  "template-id .region_modifiers_of_<>. for .consteval std::meta::info fixy::mmap::detail::region_modifiers_of_\\(std::meta::info\\). does not match any template declaration"
  "neg_os_mmap_forged_pack_modifier_list\\.cpp:13:[0-9]+: error:")

# A shared map of a regular file can fault past an end that another process
# moved, so the pack names the atom faults_on_truncate (the end of a shared
# file of fixy/os/OwnedMmap.h).
fixy_neg_compile_test(neg_os_mmap_shared_file_without_licence
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .SharedFileMapIsLicensed<Kind, ")

# A private map of a regular file shows the writes of another process and
# faults past a new end, so the pack names the atom unchanged_file (the private
# map of a file of fixy/os/OwnedMmap.h).  Neither licence is the other one.  The
# copy of a file is the form with no atom: it needs the read right and a context
# with Block.
fixy_neg_compile_test(neg_os_mmap_private_file_with_shared_licence
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Private, \\{anonymous\\}::Faults>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .PrivateFileMapIsLicensed<Kind, ")
fixy_neg_compile_test(neg_os_mmap_shared_file_with_private_licence
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Unchanged>\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .SharedFileMapIsLicensed<Kind, ")
fixy_neg_compile_test(neg_os_file_copy_lacks_read_right
  "no matching function for call to .mint_file_copy\\(\\{anonymous\\}::IoBlockCtx&, "
  "required for the satisfaction of .HoldsRights<Held, \\(fixy::os::RightSet\\)5>. \\[with Held = fixy::os::RightSet::map\\]")
fixy_neg_compile_test(neg_os_file_copy_ctx_lacks_block
  "no matching function for call to .mint_file_copy\\(\\{anonymous\\}::IoOnlyCtx&, "
  "required for the satisfaction of .CtxAdmitsMapping<Ctx, Prot, Share, Modifiers \\.\\.\\.>.")

fixy_neg_compile_test(neg_os_mmap_non_ctx
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared, \\{anonymous\\}::Faults>\\(const foundation::effects::Test&"
  "required for the satisfaction of .IsCtx<Ctx>. .with Ctx = foundation::effects::Test.")

fixy_neg_compile_test(neg_os_mmap_anon_pool_share
  "no matching function for call to .mint_mmap_anon<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(\\{anonymous\\}::IoBlockCtx&, const foundation::permissions::SharedPermission<"
  ".const foundation::permissions::SharedPermission<\\{anonymous\\}::AnonRegion, foundation::permissions::<lambda\\(\\)> >. is not derived from .const foundation::permissions::Permission<Tag, Brand>.")

fixy_neg_compile_test(neg_os_mmap_anon_ctx_lacks_io
  "no matching function for call to .mint_mmap_anon<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(\\{anonymous\\}::BlockOnlyCtx&"
  "required for the satisfaction of .CtxFitsAnonMmapMint<Ctx, Atoms ...>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Block> >"
  "the expression .is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Block>.. evaluated to .false.")

fixy_neg_compile_test(neg_os_mmap_anon_non_ctx
  "no matching function for call to .mint_mmap_anon<\\{anonymous\\}::WriteAnon, \\{anonymous\\}::Anonymous>\\(const foundation::effects::Test&"
  "required for the satisfaction of .IsCtx<Ctx>. .with Ctx = foundation::effects::Test.")

# ── A NUMA placement comes only from a successful mbind ─────────────
#
# The proof owns an anonymous region, and fixy::numa::mint_numa_placement
# is the sole friend of its one value constructor.  The positive test
# binds a real region and reads the policy back from the kernel.  The
# fixtures close the other routes to a proof: the default constructor,
# a copy, bytes through std::bit_cast and through the checked lifetime
# start, a shared region, and two contexts that do not own IO and Block.
fixy_test(test_os_numa_placement)
# qemu user mode has no get_mempolicy, and the test accepts its enosys only
# under the emulator.
crucible_test_reads_emulator(test_os_numa_placement)

# The census of the node of each page of a range, and the allocation
# counters of a node, run against the kernel.  qemu user mode has no
# move_pages, and the test skips the census only on its enosys under the
# emulator.
fixy_test(test_os_numa_query)
crucible_test_reads_emulator(test_os_numa_query)

fixy_neg_compile_test(neg_os_numa_placement_default_ctor
  "use of deleted function"
  "would claim a binding that nobody made")

fixy_neg_compile_test(neg_os_numa_placement_copied
  "use of deleted function"
  "a copy would unmap it twice")

fixy_neg_compile_test(neg_os_numa_placement_bit_cast
  "no matching function for call to .bit_cast"
  "is_trivially_copyable_v<_To> \\[with _To = fixy::NumaPlacement<")

fixy_neg_compile_test(neg_os_numa_placement_start_as_array
  "no matching function for call to .start_as_array<"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = fixy::NumaPlacement<")

fixy_neg_compile_test(neg_os_numa_placement_shared_region
  "no matching function for call to .mint_numa_placement\\("
  "mismatched types .fixy::mmap::share::Anonymous. and .fixy::mmap::share::Shared.")

fixy_neg_compile_test(neg_os_numa_placement_io_only_ctx
  "no matching function for call to .mint_numa_placement\\("
  "required for the satisfaction of .CtxFitsNumaBind<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >\\]")

fixy_neg_compile_test(neg_os_numa_placement_foreground_ctx
  "no matching function for call to .mint_numa_placement\\("
  "required for the satisfaction of .CtxFitsNumaBind<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# A refusal of each mint gives the region back, so no caller loses its pages in
# silence.
fixy_neg_compile_test(neg_os_numa_refused_region_dropped
  "a linear sum can end with a payload that no consumer took: .*is_placed: placed "
  "RefusedPlacement<")
fixy_neg_compile_test(neg_os_numa_refused_policy_read_as_errno
  "no matching function for call to .foundation::core::Result<fixy::NumaPolicyPlacement<fixy::NumaPolicy::interleave, .*fixy::numa::RefusedPlacement<.*::match\\("
  "neg_os_numa_refused_policy_read_as_errno\\.cpp:[0-9]+:[0-9]+: error")

# The policy mint has the gate of the bind mint, and the same two contexts.
fixy_neg_compile_test(neg_os_numa_policy_io_only_ctx
  "no matching function for call to .mint_numa_policy<fixy::NumaPolicy::interleave>\\("
  "required for the satisfaction of .CtxFitsNumaBind<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >\\]")

fixy_neg_compile_test(neg_os_numa_policy_foreground_ctx
  "no matching function for call to .mint_numa_policy<fixy::NumaPolicy::preferred>\\("
  "required for the satisfaction of .CtxFitsNumaBind<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# ── OwnedMmap has one door, and it is the one that maps ──────────────
#
# The constructor over an address is private, and OwnedMmap::mint_region
# performs the ::mmap itself.  Two routes to a forged region, because the
# region is handed out inside Linear and the generic mint_linear forwarder
# sits between the mints and the object.  The direct route fails on
# access, and the forwarded route finds no reachable constructor.
fixy_neg_compile_test(neg_owned_mmap_forged_address
  "is private within this context"
  "OwnedMmap\\(void\\*, std::size_t\\)")

# ── The View of a mapping ────────────────────────────────────────────
#
# view<T>() gives the bytes of a mapping as a View of T.  It starts the
# lifetime of each element, so each element is an implicit-lifetime type
# at each depth.  A View that writes needs a mapping that writes and a
# mutable borrow of it, and no View of a temporary mapping exists.
fixy_test(test_core_region)
crucible_property_test(test_core_region)

# ── The static text ──────────────────────────────────────────────────
#
# A StaticText names a text of static storage in one word.  Only a literal
# and the site door of the base make one, so no pointer of the run time, no
# literal with a zero before its end, and no array with no terminating zero
# reaches it.  neg_core_c_text_no_terminating_zero of test/foundation pins the
# last case with the array of the CText case.
fixy_test(test_static_text)
fixy_neg_compile_test(neg_static_text_from_a_pointer
  "use of deleted function .consteval foundation::core::StaticText::StaticText\\(Pointer&&\\) \\[with Pointer = const char\\*\\]."
  "a pointer of the run time can name a text that ends before the program")
fixy_neg_compile_test(neg_static_text_with_a_zero_before_its_end
  "in .constexpr. expansion of .*foundation::core::StaticText::StaticText<5>"
  "call to non-.constexpr. function .void foundation::core::detail::text_literal_holds_a_zero_byte_before_its_end\\(\\).")
# ── The imports of fixy::copy ────────────────────────────────────────
#
# A fixed copy of at most 64 bytes compiles to loads and stores in each
# build, so a library that copies a record imports no memmove.  The two
# objects link fixy, so they take the flags of the libraries of the tree.
# check_copy_imports.cmake reads their undefined symbols:
# the fixed copies import no memmove and no memcpy, and the control, a copy
# of a count of run time, imports memmove.
add_library(copy_imports_fixed OBJECT copy_imports_fixed.cpp)
target_link_libraries(copy_imports_fixed PRIVATE fixy)
add_library(copy_imports_dynamic OBJECT copy_imports_dynamic.cpp)
target_link_libraries(copy_imports_dynamic PRIVATE fixy)
crucible_script_test(NAME copy_imports
  COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DFIXED=$<TARGET_OBJECTS:copy_imports_fixed>
          -DDYNAMIC=$<TARGET_OBJECTS:copy_imports_dynamic>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_copy_imports.cmake)
set_tests_properties(copy_imports PROPERTIES LABELS "fixy")

fixy_neg_compile_test(neg_owned_mmap_view_of_temporary
  "use of deleted function .void fixy::OwnedMmap<Tag, Prot, Share, Brand>::view\\(\\) && .with T = int"
  "a View of a temporary mapping dangles when the mapping unmaps")
# The bytes of a mapping come from outside the program, so the element of a
# view holds a value for each bit pattern: a closed enumeration does not fit.
fixy_neg_compile_test(neg_owned_mmap_view_closed_enumeration
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Anonymous, \\{anonymous\\}::RegionBrand>::view<foundation::core::ParseErrorKind>\\(\\)."
  "required for the satisfaction of .BitValid<")
fixy_neg_compile_test(neg_owned_mmap_view_proof_element
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Anonymous, \\{anonymous\\}::RegionBrand>::view<foundation::lifetime::detail::HoldsProof>\\(\\)."
  "required for the satisfaction of .ImplicitLifetimeThroughout<typename std::remove_const<[A-Za-z_][A-Za-z0-9_]*>::type>. .with T = foundation::lifetime::detail::HoldsProof.")
fixy_neg_compile_test(neg_owned_mmap_view_writes_a_read_only_mapping
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, \\{anonymous\\}::RegionBrand>::view<int>\\(\\)."
  "required for the satisfaction of .MappingViewElement<Prot, T>. \\[with Prot = fixy::mmap::prot::ReadOnly; T = int\\]")
fixy_neg_compile_test(neg_owned_mmap_view_at_of_temporary
  "use of deleted function .void fixy::OwnedMmap<Tag, Prot, Share, Brand>::view_at\\(std::size_t, std::size_t\\) &&"
  "a View of a temporary mapping dangles when the mapping unmaps")
fixy_neg_compile_test(neg_owned_mmap_view_at_writes_a_read_only_mapping
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, \\{anonymous\\}::RegionBrand>::view_at<int, 4>\\(int\\)."
  "MappingViewElement<Prot, T>")
# The shared view of a shared mapping: a writer thread and a reader thread
# of one slot, the writers and the readers of one ring of tickets, and the
# single-thread cases of each door.  The tsan preset runs the threads.
fixy_test(test_os_shared_view)

# The ring ticket: a ring has a fixed extent that is a power of two, a ticket
# is no number, and a run of const records takes no write.
fixy_neg_compile_test(neg_owned_mmap_ring_ticket_extent_not_a_power
  "no matching function for call to .fixy::mmap::SharedView<const \\{anonymous\\}::Event, 3>::read_ticket<"
  "required for the satisfaction of .RingExtent<Extent>. \\[with Extent = 3\\]")
fixy_neg_compile_test(neg_owned_mmap_ring_ticket_of_dynamic_run
  "no matching function for call to .fixy::mmap::SharedView<\\{anonymous\\}::Event>::write_ticket<"
  "required for the satisfaction of .RingExtent<Extent>. \\[with Extent = 18446744073709551615\\]")
fixy_neg_compile_test(neg_owned_mmap_ring_ticket_of_a_number
  "cannot convert .long unsigned int. to .fixy::mmap::RingTicket."
  "read_ticket\\(fixy::mmap::RingTicket\\) const")
fixy_neg_compile_test(neg_owned_mmap_ring_ticket_writes_const_run
  "no matching function for call to .fixy::mmap::SharedView<const \\{anonymous\\}::Event, 4>::write_ticket<"
  "the expression .!\\(is_const_v<T>\\) \\[with T = const [^ ]*::Event\\]. evaluated to .false.")

# A shared mapping gives a SharedView and no plain View, a private mapping
# gives a View and no SharedView, no door of a SharedView gives a plain
# reference, and no view of a temporary shared mapping exists.
fixy_neg_compile_test(neg_owned_mmap_plain_view_of_shared_mapping
  "conversion from .Option<fixy::mmap::SharedView<const long unsigned int, 18446744073709551615>>."
  "to non-scalar type .Option<foundation::core::View<const long unsigned int>>. requested")
fixy_neg_compile_test(neg_owned_mmap_shared_view_of_private_mapping
  "conversion from .Option<foundation::core::View<const long unsigned int, 18446744073709551615>>."
  "to non-scalar type .Option<fixy::mmap::SharedView<const long unsigned int>>. requested")
fixy_neg_compile_test(neg_owned_mmap_shared_view_by_reference
  "has no member named .at."
  "fixy::mmap::SharedView<const long unsigned int, 1>")
fixy_neg_compile_test(neg_owned_mmap_shared_view_of_temporary
  "use of deleted function .void fixy::OwnedMmap<Tag, Prot, Share, Brand>::view_at\\("
  "a View of a temporary mapping dangles when the mapping unmaps")
fixy_neg_compile_test(neg_owned_mmap_view_at_extent_zero
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Anonymous, \\{anonymous\\}::RegionBrand>::view_at<int, 0>\\(int\\)."
  "ViewExtent<T, Count>")
fixy_neg_compile_test(neg_owned_mmap_view_writes_through_a_const_mapping
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Anonymous, \\{anonymous\\}::RegionBrand>::view<int>\\(\\) const."
  "the expression .is_const_v<T> \\[with T = int\\]. evaluated to .false.")

fixy_neg_compile_test(neg_owned_mmap_forged_through_mint_linear
  "no matching function for call"
  "mint_linear<.*::Region>\\(void\\*, long unsigned int\\)")

# The door calculates the PROT_* and MAP_* words from the region type,
# so the type states what the kernel mapped.  One fixture for each class
# of refusal: a shared range typed as an anonymous one, an executable
# page with no licence, and a context without Block.
fixy_neg_compile_test(neg_owned_mmap_region_shared_as_modifier
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::WriteCopy, fixy::mmap::share::Anonymous, "
  "the expression .\\(RegionModifier<Modifiers> && \\.\\.\\.\\) \\[with Modifiers = \\{fixy::mmap::share::Shared\\}\\]. evaluated to .false.")

fixy_neg_compile_test(neg_owned_mmap_region_exec_without_jit
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::Exec, fixy::mmap::share::Private, "
  "required for the satisfaction of .ExecIsLicensed<Prot, Modifiers \\.\\.\\.>. .with Prot = fixy::mmap::prot::Exec")

fixy_neg_compile_test(neg_owned_mmap_region_ctx_lacks_block
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "required for the satisfaction of .CtxAdmitsMapping<Ctx, Prot, Share, Modifiers \\.\\.\\.>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >")

# The end of a shared file: a shared map of a regular file needs the licence
# faults_on_truncate, and sealed memory has only shared maps.
fixy_neg_compile_test(neg_owned_mmap_region_shared_file_without_licence
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared, "
  "required for the satisfaction of .SharedFileMapIsLicensed<Kind, Share, Modifiers \\.\\.\\.>.")

# The copy of a file is read-only memory with no file, so a region that writes
# and a region of the share Private take no copy.
fixy_neg_compile_test(neg_owned_mmap_file_copy_writable
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::WriteCopy, fixy::mmap::share::Anonymous, "
  "the expression .is_same_v<Prot, fixy::mmap::prot::ReadOnly> \\[with Prot = fixy::mmap::prot::WriteCopy\\]. evaluated to .false.")
fixy_neg_compile_test(neg_owned_mmap_file_copy_private
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "the expression .is_same_v<Share, fixy::mmap::share::Anonymous> \\[with Share = fixy::mmap::share::Private\\]. evaluated to .false.")

# A private map of a regular file needs the licence unchanged_file.
fixy_neg_compile_test(neg_owned_mmap_region_private_file_without_licence
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "required for the satisfaction of .PrivateFileMapIsLicensed<Kind, Share, Modifiers \\.\\.\\.>.")

# A private map of a descriptor of a C library needs the same licence.
fixy_neg_compile_test(neg_owned_mmap_foreign_private_without_licence
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "required for the satisfaction of .PrivateForeignMapIsLicensed<Share, Modifiers \\.\\.\\.>. .with Share = fixy::mmap::share::Private. Modifiers = \\{\\}.")

fixy_neg_compile_test(neg_owned_mmap_private_map_of_sealed_memory
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "required for the satisfaction of .SealedMapIsShared<Kind, Share>.")

# A BPF map has only shared maps, and its map in memory needs the right map.
fixy_neg_compile_test(neg_owned_mmap_private_map_of_a_bpf_map
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Private, "
  "required for the satisfaction of .BpfMapIsShared<Kind, Share>.")
fixy_neg_compile_test(neg_owned_mmap_bpf_map_without_the_right
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared, "
  "\\[with Held = fixy::os::RightSet::read; Needed = fixy::os::RightSet::map\\]. evaluated to .false.")
# A region of a BPF map takes no permission only when it reads alone, and no other
# kind of handle has such a region.
fixy_neg_compile_test(neg_owned_mmap_bpf_map_writes_without_a_permission
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadWrite, fixy::mmap::share::Shared"
  "required for the satisfaction of .CtxFitsBpfReadMint<")
fixy_neg_compile_test(neg_owned_mmap_sealed_memory_without_a_permission
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::Region, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Shared"
  "required for the satisfaction of .BpfMapKind<Kind>.")

# The PROT_* word of a tag is a row of a closed table, so no class of a
# caller brings bits of its own, and a specialization of a variable
# template of protection words names nothing.
fixy_neg_compile_test(neg_owned_mmap_foreign_prot_row
  "expected initializer before .<. token"
  "neg_owned_mmap_foreign_prot_row\\.cpp:22:45: error:")

# ── A descriptor comes only from a gated mint ────────────────────────
#
# A public static factory on the owner of a descriptor would open a
# descriptor with no context and no gate.  The calls are in door classes
# whose members are private, and only the gated mints are friends.
fixy_neg_compile_test(neg_os_fs_file_door_is_private
  "is private within this context"
  "fixy::fs::FileDoor::open_root_path_\\(foundation::os::AbsoluteCText\\)")

fixy_neg_compile_test(neg_os_root_open_door_key_is_private
  "static constexpr foundation::os::ProcessPathKey foundation::os::RootOpenDoor::key_\\(\\). is private within this context"
  "neg_os_root_open_door_key_is_private\\.cpp:9:")

fixy_neg_compile_test(neg_os_socket_door_is_private
  "is private within this context"
  "fixy::net::SocketDoor::open_\\(fixy::net::detail::SocketKey<fixy::atom::syscall::SyscallId::socket>\\) .with Kind = fixy::net::socket_kind::NetlinkRoute")

fixy_neg_compile_test(neg_os_ptp_device_door_is_private
  "is private within this context"
  "fixy::time::PtpDeviceDoor::open_\\(fixy::time::PtpDeviceIndex, fixy::time::ClockReadKey, .*GrantKeySet<")

# ── The temporary file door ──────────────────────────────────────────
#
# mint_temporary_file_at makes a file with no name under a directory, and
# the open can wait on the file system, so the mint asks for a context that
# owns IO and Block.  One fixture for each missing atom.
fixy_neg_compile_test(neg_temporary_file_without_block
  "no matching function for call to .mint_temporary_file_at\\(const .anonymous.::IoOnlyCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "required for the satisfaction of .CtxFitsFileCallWith<Ctx, Held, fixy::os::RightSet::create, fixy::atom::syscall::SyscallId::openat2>.")

fixy_neg_compile_test(neg_temporary_file_without_io
  "no matching function for call to .mint_temporary_file_at\\(const .anonymous.::ForegroundCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "required for the satisfaction of .CtxFitsFileCallWith<Ctx, Held, fixy::os::RightSet::create, fixy::atom::syscall::SyscallId::openat2>.")

# ── Sealed memory ────────────────────────────────────────────────────
#
# mint_sealed_memory makes a memory file and takes its pages, so the mint asks
# for a context that owns IO and Block.  One fixture for each missing atom.
# The test maps the memory, opens it again as a regular file, and shows the
# risk of a shared map of a regular file.
fixy_test(test_os_sealed_memory)
# One case opens a memory file through /proc with a mode that can make a file.
crucible_near_target(test_os_sealed_memory)
fixy_neg_compile_test(neg_sealed_memory_without_block
  "no matching function for call to .mint_sealed_memory\\(const .anonymous.::IoOnlyCtx&, fixy::fs::FileOffset\\)"
  "required for the satisfaction of .CtxFitsSealedMemoryMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >.")

fixy_neg_compile_test(neg_sealed_memory_without_io
  "no matching function for call to .mint_sealed_memory\\(const .anonymous.::BlockOnlyCtx&, fixy::fs::FileOffset\\)"
  "required for the satisfaction of .CtxFitsSealedMemoryMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Block> >.")

# ── Frozen kinds and the frozen map ──────────────────────────────────
#
# A file with fs-verity and immutable memory are the frozen kinds: no process
# changes their bytes or their size.  The mint of immutable memory writes its
# bytes and seals the memory, the adopt takes only a memory file with the four
# seals, and the open of a file with fs-verity reads the attribute of verity.
# A frozen map takes only a frozen kind, and only reads.  The test reports a
# skip of the open of a file with fs-verity when the file system of TMPDIR has
# no fs-verity.
fixy_test(test_os_frozen_memory)
fixy_neg_compile_test(neg_immutable_memory_without_block
  "no matching function for call to .mint_immutable_memory\\(const \\{anonymous\\}::IoOnlyCtx&, foundation::core::View<const std::byte>&\\)"
  "required for the satisfaction of .CtxFitsImmutableMemoryMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >.")
fixy_neg_compile_test(neg_immutable_memory_of_a_text
  "no matching function for call to .mint_immutable_memory\\(const fixy::TestRunnerCtx&, foundation::core::TextView\\)"
  "cannot convert .foundation::core::TextView\\(\"bytes\"\\). \\(type .foundation::core::TextView.\\) to type .foundation::core::View<const std::byte>.")
fixy_neg_compile_test(neg_os_fs_verity_file_at_lacks_lookup
  "no matching function for call to .mint_verity_file_at\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory, fixy::os::RightSet::sync>"
  "the expression .\\(.*\\) == .* \\[with Held = fixy::os::RightSet::sync. Needed = fixy::os::RightSet::lookup\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_fs_verity_file_at_ctx_lacks_block
  "no matching function for call to .mint_verity_file_at\\(\\{anonymous\\}::IoOnlyCtx&"
  "required for the satisfaction of .CtxFitsVerityOpenAt<Ctx, Rights>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >")
fixy_neg_compile_test(neg_os_fs_adopt_immutable_memory_of_an_int
  "no matching function for call to .adopt_immutable_memory\\(\\{anonymous\\}::IoBlockCtx&, int\\)"
  "cannot convert .3. \\(type .int.\\) to type .fixy::mmap::ForeignDescriptor.")
fixy_neg_compile_test(neg_os_fs_adopt_immutable_memory_without_block
  "no matching function for call to .adopt_immutable_memory\\(\\{anonymous\\}::IoOnlyCtx&, fixy::mmap::ForeignDescriptor\\)"
  "required for the satisfaction of .CtxFitsImmutableMemoryAdopt<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::IO> >.")
fixy_neg_compile_test(neg_os_frozen_map_of_a_regular_file
  "no matching function for call to .mint_frozen_map\\(\\{anonymous\\}::IoBlockCtx&, .*fixy::os::HandleRef<fixy::os::kind::File,"
  "required for the satisfaction of .FrozenFileKind<Kind>. .with Kind = fixy::os::kind::File.")
fixy_neg_compile_test(neg_os_frozen_map_of_sealed_memory
  "no matching function for call to .mint_frozen_map\\(\\{anonymous\\}::IoBlockCtx&, .*fixy::os::HandleRef<fixy::os::kind::SealedMemory,"
  "required for the satisfaction of .FrozenFileKind<Kind>. .with Kind = fixy::os::kind::SealedMemory.")
fixy_neg_compile_test(neg_os_frozen_map_writable_view
  "no matching function for call to .fixy::OwnedMmap<\\{anonymous\\}::ImmutableRegion, fixy::mmap::prot::ReadOnly, fixy::mmap::share::Frozen, .*::view<std::byte>\\(\\)."
  "required for the satisfaction of .MappingViewElement<Prot, T>. .with Prot = fixy::mmap::prot::ReadOnly. T = std::byte.")
fixy_neg_compile_test(neg_os_mmap_of_immutable_memory_shared
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Shared>\\("
  "required for the satisfaction of .FrozenMapIsProven<Kind, .*Kind = fixy::os::kind::ImmutableMemory")
fixy_neg_compile_test(neg_os_mmap_frozen_of_a_regular_file
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Frozen>\\("
  "required for the satisfaction of .FrozenMapIsProven<Kind, .*Kind = fixy::os::kind::File")

# ── The file surface ──────────────────────────────────────────────────
#
# The negative fixtures below say what the gates refuse.  This test says
# what the mints do: it runs the whole sequence in an mkdtemp directory.
fixy_test(test_fs)

# An open of a FIFO with no writer starts again after each timer signal whose
# handler has no SA_RESTART, until a writer opens the FIFO.  The door then
# refuses the FIFO, which is no regular file.
fixy_test(test_os_open_interrupted)

# ── The type of an opened file ───────────────────────────────────────
#
# A Handle of the kind File is a regular file, and a Handle of the kind
# CharacterDevice a character device.  The test opens a path of each type
# through each door.  A Handle takes only an opened number with the proof of
# its kind, and a kind with no proof is no kind.  The borrow of a device has a
# kind of its own, so no map and no door of a file takes it.
fixy_test(test_os_file_type)
fixy_neg_compile_test(neg_os_handle_file_of_unread_number
  "no matching function for call to .fixy::os::Handle<fixy::os::kind::File, fixy::os::RightSet::read>::Handle\\("
  "no known conversion for argument 1 from .*OpenedDescriptor<fixy::fs::OpenedType::of_call>.* to .fixy::fs::OpenedDescriptor<fixy::fs::OpenedType::regular_file>&&.")
# The number of an opened descriptor goes to one Handle.  No path drops it, and
# no read of it leaves it in the opened descriptor.
fixy_neg_compile_test(neg_os_opened_descriptor_dropped
  "a linear sum can end with a payload that no consumer took: .*has_opened: opened "
  "neg_os_opened_descriptor_dropped\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_os_opened_descriptor_number_read
  "class fixy::fs::OpenedDescriptor<fixy::fs::OpenedType::regular_file>.* has no member named .number."
  "neg_os_opened_descriptor_number_read\\.cpp:[0-9]+:[0-9]+: error")
# Each door that states a type with no read of the file has one caller, a friend.
fixy_neg_compile_test(neg_os_unread_number_as_regular_open
  "OpenedDescriptorDoor::admit_regular_by_open.* is private within this context"
  "neg_os_unread_number_as_regular_open\\.cpp:18:[0-9]+: error")
fixy_neg_compile_test(neg_os_unread_number_as_new_file
  "OpenedDescriptorDoor::admit_new_file.* is private within this context"
  "neg_os_unread_number_as_new_file\\.cpp:19:[0-9]+: error")
fixy_neg_compile_test(neg_os_unread_number_as_duplicate
  "OpenedDescriptorDoor::admit_duplicate.* is private within this context"
  "neg_os_unread_number_as_duplicate\\.cpp:18:[0-9]+: error")
fixy_neg_compile_test(neg_os_handle_number_end_outside_its_owner
  "struct fixy::os::Handle<fixy::os::kind::File, fixy::os::RightSet::read>::Close. is private within this context"
  "neg_os_handle_number_end_outside_its_owner.cpp:13:")
fixy_neg_compile_test(neg_os_handle_kind_without_a_proof
  "template constraint failure for .template<class Kind, fixy::os::RightSet Rights>  requires  HandleKind<Kind> class fixy::os::Handle."
  "the expression .kind_row_of_\\(.* < fixy::os::detail::kind_count \\[with Kind = .*BlockDevice\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_mmap_of_a_character_device
  "no matching function for call to .mint_mmap<\\{anonymous\\}::ReadOnly, \\{anonymous\\}::Private, \\{anonymous\\}::Unchanged>\\("
  "fixy::os::kind::CharacterDevice")
fixy_neg_compile_test(neg_os_fs_file_size_of_a_character_device
  "no matching function for call to .file_size\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::CharacterDevice"
  "mismatched types .fixy::os::kind::File. and .fixy::os::kind::CharacterDevice.")

# The mint of a character device opens a device node, and the open can wait
# for the device, so it asks for a context that owns IO and Block.  The path
# is a path beneath a directory with the lookup right.
fixy_neg_compile_test(neg_os_fs_character_device_at_ctx_lacks_block
  "no matching function for call to .mint_character_device_at<fixy::fs::DeviceAccess::read_only>\\(\\{anonymous\\}::IoOnlyCtx&"
  "required for the satisfaction of .ContextAdmitsCallSet<Ctx, Calls \\.\\.\\.>.")
fixy_neg_compile_test(neg_os_fs_character_device_at_lacks_lookup
  "no matching function for call to .mint_character_device_at<fixy::fs::DeviceAccess::read_only>\\(\\{anonymous\\}::IoBlockCtx&"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = fixy::os::RightSet::lookup\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_fs_write_through_read_only_device
  "no matching function for call to .write_full\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::CharacterDevice"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = fixy::os::RightSet::write\\]. evaluated to .false.")

# Each door under a directory refuses a path that escapes the directory: an
# absolute path, a ".." part, a symbolic link and a magic link.
fixy_test(test_fs_beneath)

# Each owner of a descriptor that a move emptied refuses each operation: the
# descriptor, the directory and the PTP reader.  The tests of the ring, the
# mapping and the stream hold the same check on an owner that they mint.
fixy_test(test_os_moved_from_owner)

# A borrow of a descriptor fails closed after its Handle closes the
# descriptor: a ref by value of a socket that a table keeps, a move
# assignment, the end of a Box and a number that a later open takes again.  A
# borrow from before a move stays open, and the door of an open refuses a
# number past the slots of the generations.
fixy_test(test_os_handle_generation)

# The borrow of a descriptor holds the number by value and states refers{},
# so the rule view-escape refuses a return and a store of the borrow of a
# local Handle.
fixy_neg_compile_test(neg_os_handle_ref_of_local
  "neg_os_handle_ref_of_local\\.cpp:13:[0-9]+: error: this function gives back a borrow of the local owner"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_os_handle_ref_stored_from_local
  "neg_os_handle_ref_stored_from_local\\.cpp:19:[0-9]+: error: this function stores a borrow of the local owner into the parameter kept"
  "and the borrowed object can end before the object that keeps the borrow")

# A borrow of a local leaves the function through a carrier: a name of a
# binding of a Record, a named holder that a constructor builds, a named Option
# of a holder with an end, and a Ref of a local that holds a View.  The rule
# view-escape refuses each return.
fixy_neg_compile_test(neg_view_escape_binding_of_a_local_record
  "neg_view_escape_binding_of_a_local_record\\.cpp:15:[0-9]+: error: this function gives back a borrow of the local items"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_view_escape_named_holder_with_a_constructor
  "neg_view_escape_named_holder_with_a_constructor\\.cpp:24:[0-9]+: error: this function gives back a borrow of the local items"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_view_escape_named_option_of_a_holder_with_an_end
  "neg_view_escape_named_option_of_a_holder_with_an_end\\.cpp:27:[0-9]+: error: this function gives back a borrow of the local items"
  "and that object ends with the frame of the function")
fixy_neg_compile_test(neg_view_escape_ref_of_a_local_that_holds_a_borrow
  "neg_view_escape_ref_of_a_local_that_holds_a_borrow\\.cpp:17:[0-9]+: error: this function gives back a borrow of the local local"
  "and that object ends with the frame of the function")

# A side of a channel holds a ChannelBinding, whose move runs code, so fill()
# of an Option builds it with a placement new.  The Option and a holder whose
# setter fills it keep the borrow of the channel, so the rule view-escape
# refuses a read after the end of the scope of the channel.
fixy_neg_compile_test(neg_view_escape_binding_kept_past_its_channel_by_fill
  "neg_view_escape_binding_kept_past_its_channel_by_fill\\.cpp:36:[0-9]+: error: this use reads a borrow of chan in kept"
  "after the end of the scope of chan")
fixy_neg_compile_test(neg_view_escape_binding_kept_past_its_channel_by_a_setter
  "neg_view_escape_binding_kept_past_its_channel_by_a_setter\\.cpp:46:[0-9]+: error: this use reads a borrow of chan in holder"
  "after the end of the scope of chan")

# The producer handle of a merge channel is not linear, and its close() &&
# empties its binding and moves no whole object.  The kind moved-use of the rule
# view-escape refuses a push through a Ref of to() that the body took before the
# close, and a push by the name after a callee by an lvalue reference closed
# the handle.
fixy_neg_compile_test(neg_view_escape_pool_producer_ref_after_its_close
  "neg_view_escape_pool_producer_ref_after_its_close\\.cpp:34:[0-9]+: error: this use reads alias after a call of fixy::concurrent::ProducerHandle::close with producer"
  "which can unbind it")
fixy_neg_compile_test(neg_view_escape_pool_producer_closed_through_a_callee
  "neg_view_escape_pool_producer_closed_through_a_callee\\.cpp:38:[0-9]+: error: this use reads producer after a call of .anonymous namespace.::close_through_a_reference with producer"
  "which can move it")
# A caller in a different unit reads a call of a function with no body in its
# unit as no move.  The kind hidden-move refuses the body of such a function
# that moves the object of a parameter by an lvalue reference, or its own object
# through a member with no && qualifier.
fixy_neg_compile_test(neg_view_escape_hidden_move_through_a_reference
  "neg_view_escape_hidden_move_through_a_reference\\.cpp:18:[0-9]+: error: this body moves or unbinds an object of the caller"
  "hidden_move::take_out\\(\\) moves parameter 1")
fixy_neg_compile_test(neg_view_escape_hidden_move_of_its_own_object
  "neg_view_escape_hidden_move_of_its_own_object\\.cpp:21:[0-9]+: error: this body moves or unbinds an object of the caller"
  "hidden_move::Keeper::hand_over\\(\\) moves this")
# A consuming call of a function with no body in the unit, by an rvalue
# reference and of no try_ door, counts as a move for a read through a second
# name.
fixy_neg_compile_test(neg_view_escape_consumed_by_a_callee_with_no_body
  "neg_view_escape_consumed_by_a_callee_with_no_body\\.cpp:22:[0-9]+: error: this use reads alias after a call of hidden_move::sink_elsewhere with items"
  "which reaches a function with no body in this unit")
# The object behind a member of a holder that names one object, as a Ref, is
# the object that the loans of the member name.  A move through the member, by
# a call that takes the object or by a callee that takes the holder, leaves that
# object moved from, and a later read by its name or through the member is the
# kind moved-use.
fixy_neg_compile_test(neg_view_escape_moved_object_behind_a_ref_member
  "neg_view_escape_moved_object_behind_a_ref_member\\.cpp:28:[0-9]+: error: this use reads items after a call of behind_a_member::take with items"
  "which can move it")
fixy_neg_compile_test(neg_view_escape_moved_object_behind_a_ref_member_by_a_callee
  "neg_view_escape_moved_object_behind_a_ref_member_by_a_callee\\.cpp:28:[0-9]+: error: this use reads items after a call of behind_a_member::drain with holder"
  "which can move the object behind holder.target")

# A closure captures a HeapArray by reference and gives a View of it: a call at
# once, and a helper that takes the closure by value.  The result of the call
# names the block of the array, so the rule view-escape refuses the read of the
# View after the assignment of the array.
fixy_neg_compile_test(neg_view_escape_closure_result_past_an_assignment
  "neg_view_escape_closure_result_past_an_assignment\\.cpp:16:[0-9]+: error: this use reads a borrow of items in view"
  "after an assignment of items")
fixy_neg_compile_test(neg_view_escape_closure_result_through_a_helper
  "neg_view_escape_closure_result_through_a_helper\\.cpp:26:[0-9]+: error: this use reads a borrow of items in view"
  "after an assignment of items")
# A helper that stores the borrow of a Handle in a table gives the table a loan
# of the Handle, so the rule refuses a read of the table after the end of the
# Handle.
fixy_neg_compile_test(neg_os_handle_ref_kept_by_a_helper_past_its_end
  "neg_os_handle_ref_kept_by_a_helper_past_its_end\\.cpp:28:[0-9]+: error: this use reads a borrow of file in kept"
  "after the end of the scope of file")
# The Handle owns its descriptor by its number (owns_by_number{}), and the
# borrow refers to it by the number (refers_by_number{}), so the rule refuses a
# read of the borrow after the Handle gives the number up: a move assignment
# over the Handle, release_to_abi(), and depart().  A plain move keeps the
# borrow (borrow_before_move_stays_open of the test above).
fixy_neg_compile_test(neg_os_handle_ref_after_an_assignment
  "neg_os_handle_ref_after_an_assignment\\.cpp:14:[0-9]+: error: this use reads a borrow of owner in borrow"
  "after an assignment of owner")
fixy_neg_compile_test(neg_os_handle_ref_after_a_release
  "neg_os_handle_ref_after_a_release\\.cpp:16:[0-9]+: error: this use reads a borrow of owner in borrow"
  "after a call of fixy::os::Handle::release_to_abi with owner, which ends the number of the resource that it owns")
fixy_neg_compile_test(neg_os_handle_ref_after_a_departure
  "neg_os_handle_ref_after_a_departure\\.cpp:19:[0-9]+: error: this use reads a borrow of socket in borrow"
  "after a call of fixy::os::Handle::depart with socket, which ends the number of the resource that it owns")

# The status of a file by its path and by its open file, and the owner, the group
# and the permission bits that one file takes from another.
fixy_test(test_os_file_rights)
# The lock of a directory: one owner among the opens of all processes, a child
# that shares the lock, a killed owner, and a file system that is not local.
fixy_test(test_os_directory_lock)
# A handle that no child of a fork keeps: its end beside a living child, with the end of a
# plain handle as the control, and the copy of the child.  The fixtures are a context with
# no close and a call that keeps the handle.
fixy_test(test_os_unshared_handle)
fixy_neg_compile_test(neg_os_unshared_handle_ctx_lacks_io
  "no matching function for call to .mint_unshared_handle\\("
  "required for the satisfaction of .CtxFitsUnsharedHandle<Ctx>.")
fixy_neg_compile_test(neg_os_unshared_handle_of_a_named_handle
  "use of deleted function"
  "a descriptor has one owner: a copy would close it two times")
# The copy of a file holds its range after the file changes, and refuses a range
# outside the file.  The control shows the two risks of a private map.
fixy_test(test_os_file_copy)

# The duplicate of a handle: the use of it after the first handle closed, the
# borrow that is not open, and a duplicate of a second thread.  The tsan preset
# runs the two threads.  The fixtures are a duplicate that moves the position of
# its file, one that adds a right, one of a perf event, and a context without
# Block.
fixy_test(test_os_duplicate)
fixy_neg_compile_test(neg_os_duplicate_moves_the_position
  "no matching function for call to .mint_duplicate<fixy::os::RightSet::read>\\("
  "required for the satisfaction of .DuplicatesWith<Kind, Fewer>. \\[with Kind = fixy::os::kind::File; Fewer = fixy::os::RightSet::read\\]")
fixy_neg_compile_test(neg_os_duplicate_adds_a_right
  "no matching function for call to .mint_duplicate<fixy::os::RightSet::write>\\("
  "required for the satisfaction of .HoldsRights<Held, Fewer>. \\[with Held = fixy::os::RightSet::read; Fewer = fixy::os::RightSet::write\\]")
fixy_neg_compile_test(neg_os_duplicate_of_a_perf_event
  "no matching function for call to .mint_duplicate<fixy::os::RightSet::read>\\("
  "required for the satisfaction of .DuplicatesWith<Kind, Fewer>. \\[with Kind = fixy::os::kind::PerfEvent; Fewer = fixy::os::RightSet::read\\]")
fixy_neg_compile_test(neg_os_duplicate_ctx_lacks_block
  "no matching function for call to .mint_duplicate<fixy::net::socket_rights>\\(const \\{anonymous\\}::IoOnlyCtx&"
  "required for the satisfaction of .CtxFitsFileCall<Ctx, fixy::atom::syscall::SyscallId::fcntl>.")
# A duplicate of a stream socket holds no direction: a duplicate with the read
# right, one with the write right, and a tag outside the base that states the
# message shape, which reads as a stream.
fixy_neg_compile_test(neg_os_stream_duplicate_reads
  "no matching function for call to .mint_duplicate<fixy::os::RightSet::read>\\("
  "required for the satisfaction of .DuplicatesWith<Kind, Fewer>. \\[with Kind = fixy::os::kind::Socket<fixy::net::socket_kind::TcpStream>; Fewer = fixy::os::RightSet::read\\]")
fixy_neg_compile_test(neg_os_stream_duplicate_writes
  "no matching function for call to .mint_duplicate<fixy::os::RightSet::write>\\("
  "required for the satisfaction of .DuplicatesWith<Kind, Fewer>. \\[with Kind = fixy::os::kind::Socket<fixy::net::socket_kind::TcpStream>; Fewer = fixy::os::RightSet::write\\]")
fixy_neg_compile_test(neg_os_stream_shape_outside_the_base
  "static assertion failed: a tag outside the base reads as a stream"
  "duplicates_with_.*\\[with Kind = fixy::os::kind::Socket<<unnamed>::OutsideTag>; Fewer = fixy::os::RightSet::read\\]")

# The transit of a handle to another thread: the borrows of the sender are
# stale after the departure, the handle arrives on a second thread, and a
# borrow that the sender kept fails closed while the second thread closes the
# handle and opens later sockets on its number.  The fixtures are a handle that
# a thread body takes by move while its sender keeps a borrow, a transit that
# the drop door ends, and a departure whose transit the code discards.  The
# body of the first fixture closes the Handle that it took, so the rule
# view-escape also refuses the read of the kept borrow after the thread.
fixy_test(test_os_handle_transit)
fixy_neg_compile_test(neg_os_handle_send_with_a_kept_borrow
  "the body captures .moved. \\(field __moved, type fixy::os::Handle<fixy::os::kind::Socket<fixy::net::socket_kind::TcpStream>"
  "The value moves to another thread, and its type is not Sendable"
  "neg_os_handle_send_with_a_kept_borrow\\.cpp:31:[0-9]+: error: this use reads a borrow of socket in borrow after a call of fixy::thread::run_joined with closer")
fixy_neg_compile_test(neg_os_handle_transit_dropped
  "use of deleted function"
  "the drop door ends no class that owes a consume at its end")
fixy_neg_compile_test(neg_os_handle_departure_discarded
  "ignoring return value of .fixy::os::HandleInTransit<"
  "declared with attribute .nodiscard.")

# The fixtures, each named for what it refuses.  Every second
# regex is a string the compiler emits and the fixture source does not:
# the anonymous-namespace prefix on the context type, the libstdc++
# inline namespace on the path type, or the deduced call with its `> >`
# spacing.  So the source echo cannot satisfy its own gate.

# The socket mint.  The first fixture is a context without Block, which
# the row of the socket syscall atom demands.  The second is a kind tag
# with no triple.  Each second regex holds the anonymous-namespace prefix
# that the compiler emits and the source does not.
fixy_test(test_os_socket)
# qemu user mode has no SO_MAX_PACING_RATE, no SO_TIMESTAMPING and no
# SIOCSHWTSTAMP, and it answers TCP_INFO with four bytes.  The socket test
# accepts those answers only under the emulator.
crucible_test_reads_emulator(test_os_socket)
fixy_neg_compile_test(neg_os_socket_ctx_lacks_block
  "no matching function for call"
  "mint_socket<fixy::net::socket_kind::NetlinkRoute>\\(\\{anonymous\\}::IoOnlyCtx&\\)")
fixy_neg_compile_test(neg_os_socket_unmapped_kind
  "no matching function for call"
  "mint_socket<\\{anonymous\\}::NotASocketKind>\\(\\{anonymous\\}::IoBlockCtx&\\)")
# The pair mint: a kind outside the local domain, and a context without Block.
fixy_neg_compile_test(neg_os_socket_pair_of_a_tcp_stream
  "no matching function for call to .mint_socket_pair<fixy::net::socket_kind::TcpStream>\\(\\{anonymous\\}::IoBlockCtx&\\)"
  "required for the satisfaction of .PairedSocketKind<Kind>.")
fixy_neg_compile_test(neg_os_socket_pair_ctx_lacks_block
  "no matching function for call"
  "mint_socket_pair<fixy::net::socket_kind::UnixStream>\\(\\{anonymous\\}::IoOnlyCtx&\\)")

# The frame of the two halves of a stream socket: the directions of the split,
# the stale borrows before the split and after the join, the end of the write
# half while the read half lives, the transit of a half, and the halves on two
# threads beside an echo of the peer.
fixy_test(test_os_stream_halves)
# The split and the end of a half end each borrow of the number: a borrow of
# the Handle after the split, and a borrow of the write half after
# shut_down_and_close().
fixy_neg_compile_test(neg_os_stream_halves_ref_after_the_split
  "neg_os_stream_halves_ref_after_the_split\\.cpp:32:[0-9]+: error: this use reads a borrow of socket in borrow"
  "after a call of fixy::net::with_stream_halves with socket, which ends the number of the resource that it owns")
fixy_neg_compile_test(neg_os_stream_half_ref_after_its_end
  "neg_os_stream_half_ref_after_its_end\\.cpp:32:[0-9]+: error: this use reads a borrow of write in borrow"
  "after a call of fixy::net::StreamWriteHalf::shut_down_and_close with write, which ends the number of the resource that it owns")
# The gate of the frame: a socket of the message shape, a context without
# Block, a spelled brand, and the shape of the Record that a body gives back.
fixy_neg_compile_test(neg_os_stream_halves_of_a_message_socket
  "no matching function for call to .with_stream_halves"
  "required for the satisfaction of .StreamSocketKind<Kind>.")
fixy_neg_compile_test(neg_os_stream_halves_ctx_lacks_block
  "no matching function for call to .with_stream_halves"
  "with_stream_halves\\(const \\{anonymous\\}::IoOnlyCtx&")
fixy_neg_compile_test(neg_os_stream_halves_spelled_brand
  "no matching function for call to .with_stream_halves<\\{anonymous\\}::SpelledBrand>"
  "required for the satisfaction of .NamesNoArgument<Refused ...>. \\[with Refused = \\{<unnamed>::SpelledBrand\\}\\]")
fixy_neg_compile_test(neg_os_stream_halves_of_two_frames
  "use of deleted function .void fixy::net::with_stream_halves"
  "A capture by a reference that is not const holds the value too")
fixy_neg_compile_test(neg_os_stream_halves_recursive_frame
  "use of deleted function .void fixy::net::with_stream_halves"
  "A capture by a reference that is not const holds the value too")
fixy_neg_compile_test(neg_os_stream_halves_value_names_the_brand
  "static assertion failed: with_stream_halves: the body gives back a Record of the read part, the write part"
  "the value names no brand of the frame and is no linear value")
fixy_neg_compile_test(neg_os_stream_halves_linear_value
  "static assertion failed: with_stream_halves: the body gives back a Record of the read part, the write part"
  "the value names no brand of the frame and is no linear value")
fixy_neg_compile_test(neg_os_stream_halves_body_holds_a_linear
  "use of deleted function .void fixy::net::with_stream_halves"
  "the body holds a linear value by value")
fixy_neg_compile_test(neg_os_stream_halves_body_keeps_a_text
  "use of deleted function .void fixy::net::with_stream_halves"
  "a body of a frame door stores no borrow outside the frame")
# A half: a write through the read half, a drop of a half, and a half that a
# thread body takes by move.
fixy_neg_compile_test(neg_os_stream_read_half_writes
  "no matching function for call to .write_full"
  "required for the satisfaction of .HoldsRights<Held, Needed>. \\[with Held = \\(fixy::os::RightSet\\)8589934593; Needed = fixy::os::RightSet::write\\]")
fixy_neg_compile_test(neg_os_stream_half_dropped
  "use of deleted function"
  "the drop door ends no class that owes a consume at its end")
fixy_neg_compile_test(neg_os_stream_half_to_a_thread
  "the body captures .moved. \\(field __moved, type fixy::net::StreamWriteHalf<"
  "The value moves to another thread, and its type is not Sendable")

# A ref of a socket stays on its thread, so no body of a second thread carries
# one.
fixy_neg_compile_test(neg_net_foreign_socket_on_a_second_thread
  "the body captures .shared. \\(field __shared, type const fixy::net::ForeignSocketRef<fixy::net::socket_kind::TcpStream"
  "The value moves to another thread, and its type is not Sendable")

# The BTF reader and its layout compare: the reads of each kind, the chains
# and the sizes of types, the refusal of each broken rule of the format, and
# the first difference of each broken mirror, on records that the test
# builds.
fixy_test(test_os_btf)

# The reader of .BTF.ext and the CO-RE resolver: the parts of built records
# and the refusal of each broken one, the offsets of moved members, elements
# and root objects, a flavor, an embedded member, an ambiguous match, each
# refused relocation, and the patch of each instruction of an offset.
fixy_test(test_os_btf_core)

# The bpf door: the words and the records of the door against <linux/bpf.h>,
# and the makes of type records, maps and programs, a freeze, a refusal of
# the verifier and a run.  The makes need CAP_BPF, and a process without it
# prints one skip line for them.  The label bpf runs the test through
# crucible-caps in loop nightly.
fixy_test(test_os_bpf)
set_property(TEST test_os_bpf APPEND PROPERTY LABELS bpf)
set_property(TEST test_os_bpf PROPERTY SKIP_RETURN_CODE 77)
# A signal during the load of a program.  The wrapper of the raw make plays the kernel,
# so the test needs no capability.  The name is the symbol of the make, so a make with
# another signature fails the test.
fixy_test(test_os_bpf_signal)
target_link_options(test_os_bpf_signal PRIVATE
  "-Wl,--wrap=_ZN4fixy3bpf6detail12make_object_ENS_8GrantKeyILNS_4atom7syscall9SyscallIdE41EEEjN10foundation4core4ViewIKSt4byteLm18446744073709551615EEE")
# Each mint of the bpf door needs a context that admits the row of the bpf
# syscall atom, IO and Block.  A load takes a log of at least kMinimumLogBytes
# characters, a typed map takes entries whose each bit pattern is a value and
# a type with one value for each key, an attach takes a borrow with the right
# attach, a lookup takes a key of the type of the map, and a typed update takes
# no map of bytes.
fixy_neg_compile_test(neg_os_bpf_type_info_ctx_lacks_block
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_type_info_log_too_small
  "no matching function for call"
  "the expression .Capacity >= fixy::bpf::kMinimumLogBytes .with Capacity = 64.. evaluated to .false.")
fixy_neg_compile_test(neg_os_bpf_map_ctx_lacks_io
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_map_value_of_a_bool
  "no matching function for call"
  "required for the satisfaction of .MapEntry<Value>. .with Value = bool.")
fixy_neg_compile_test(neg_os_bpf_typed_map_of_a_per_cpu_type
  "error: cannot convert"
  "cannot convert .fixy::bpf::UntypedMapType. to .fixy::bpf::MapType. in initialization")
fixy_neg_compile_test(neg_os_bpf_untyped_map_ctx_lacks_block
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_untyped_map_ctx_lacks_io
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_program_ctx_lacks_io
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_program_log_too_small
  "no matching function for call"
  "the expression .Capacity >= fixy::bpf::kMinimumLogBytes .with Capacity = 127.. evaluated to .false.")
fixy_neg_compile_test(neg_os_bpf_program_maps_without_the_proof
  "error: could not convert .maps. from"
  "to .fixy::bpf::ProgramMaps.")
fixy_neg_compile_test(neg_os_bpf_raw_tracepoint_link_ctx_lacks_block
  "no matching function for call"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_raw_tracepoint_link_without_attach
  "no matching function for call"
  "required for the satisfaction of .HoldsRights<Rights, fixy::os::RightSet::attach>.")
fixy_neg_compile_test(neg_os_bpf_functions_link_ctx_lacks_block
  "no matching function for call to .mint_bpf_functions_link"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_functions_link_without_attach
  "no matching function for call to .mint_bpf_functions_link"
  "required for the satisfaction of .HoldsRights<Rights, fixy::os::RightSet::attach>.")
fixy_neg_compile_test(neg_os_bpf_tracing_link_ctx_lacks_block
  "no matching function for call to .mint_bpf_tracing_link"
  "required for the satisfaction of .CtxFitsBpfCall<Ctx>.")
fixy_neg_compile_test(neg_os_bpf_tracing_link_without_attach
  "no matching function for call to .mint_bpf_tracing_link"
  "required for the satisfaction of .HoldsRights<Rights, fixy::os::RightSet::attach>.")
fixy_neg_compile_test(neg_os_bpf_attach_to_an_event_of_a_reader
  "no matching function for call to .attach_bpf_program"
  "required for the satisfaction of .HoldsRights<EventRights, fixy::os::RightSet::ioctl_perf>. .with EventRights = fixy::os::RightSet::read.")
fixy_neg_compile_test(neg_os_bpf_attach_to_an_event_ctx_lacks_block
  "no matching function for call to .attach_bpf_program"
  "required for the satisfaction of .CtxFitsBpfEventAttach<Ctx, ProgramRights, EventRights>.")
fixy_neg_compile_test(neg_os_bpf_lookup_with_a_key_of_another_type
  "no matching function for call"
  "deduced conflicting types for parameter .const Key.")
fixy_neg_compile_test(neg_os_bpf_update_of_a_map_of_bytes
  "no matching function for call"
  "deduced conflicting types for parameter .const Key. ..fixy::bpf::UntypedEntry. and .uint32_t.")
# The typed borrow of a map of bytes: the refusal of each part whose type
# records differ from the C++ types, and an update and a lookup through a
# borrow of a map of the kernel.  The refusals need no capability.
fixy_test(test_os_bpf_typed_map)
set_property(TEST test_os_bpf_typed_map APPEND PROPERTY LABELS bpf)
set_property(TEST test_os_bpf_typed_map PROPERTY SKIP_RETURN_CODE 77)
fixy_neg_compile_test(neg_os_bpf_typed_ref_of_a_bool
  "no matching function for call"
  "required for the satisfaction of .MapEntry<Value>. .with Value = bool.")
fixy_neg_compile_test(neg_os_bpf_typed_ref_of_a_temporary_map
  "use of deleted function"
  "the borrow of a temporary map dangles at the end of the full expression")

# The perf event mint and the identity reads.  The first fixture is a
# context without Block, and the second a context without IO: the row of
# the perf_event_open syscall atom demands the two.  Each second regex holds
# the anonymous-namespace prefix that the compiler emits and the source
# does not.
fixy_test(test_os_perf_event)
# The id of a process changes from run to run, so the identity door needs
# Nondet.  The compile context holds IO and no Nondet, and the door refuses
# it for that atom alone.
fixy_neg_compile_test(neg_process_identity_read_without_nondet
  "no matching function for call to .current_process\\(const fixy::BgCompileCtx&\\)."
  "R = foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Nondet>")
fixy_neg_compile_test(neg_os_perf_event_period_of_a_plain_number
  "no matching function for call"
  "neg_os_perf_event_period_of_a_plain_number.cpp:17:")
fixy_neg_compile_test(neg_os_socket_pacing_rate_of_a_plain_number
  "no matching function for call"
  "neg_os_socket_pacing_rate_of_a_plain_number.cpp:18:")
fixy_neg_compile_test(neg_os_perf_event_ctx_lacks_block
  "no matching function for call"
  "mint_perf_event\\(\\{anonymous\\}::IoNondetCtx&, const fixy::perf::Event&, fixy::perf::SamplePeriod, fixy::process::ProcessId\\)")
fixy_neg_compile_test(neg_os_perf_event_ctx_lacks_io
  "no matching function for call"
  "mint_perf_event\\(\\{anonymous\\}::BlockOnlyCtx&, const fixy::perf::Event&, fixy::perf::SamplePeriod, fixy::process::ProcessId\\)")
# The event of a tracepoint has the same gate, and it has no count to read.
fixy_neg_compile_test(neg_os_tracepoint_event_ctx_lacks_block
  "no matching function for call"
  "mint_tracepoint_event\\(\\{anonymous\\}::IoOnlyCtx&, fixy::perf::TracepointId\\)")
fixy_neg_compile_test(neg_os_tracepoint_event_ctx_lacks_io
  "no matching function for call"
  "mint_tracepoint_event\\(\\{anonymous\\}::BlockOnlyCtx&, fixy::perf::TracepointId\\)")
fixy_neg_compile_test(neg_os_tracepoint_event_has_no_count
  "no matching function for call to .read_timed_count"
  "required for the satisfaction of .HoldsRights<Rights, fixy::os::RightSet::read>. .with Rights = fixy::os::RightSet::ioctl_perf.")
# A count shows itself only through whole() or partial().
fixy_neg_compile_test(neg_os_perf_event_count_with_no_question
  "class fixy::perf::TimedCount. has no member named .count."
  "neg_os_perf_event_count_with_no_question\\.cpp:11:[0-9]+: error:")
# The read of a count needs a context that admits the row of a read.
fixy_neg_compile_test(neg_os_perf_event_read_timed_count_ctx_lacks_block
  "no matching function for call"
  "read_timed_count\\(\\{anonymous\\}::IoOnlyCtx&, fixy::os::HandleRef<fixy::os::kind::PerfEvent, ")

# The tree removal under a directory.  The setup test makes the fixture tree
# with two links in the directory of the test before each run.  The test opens
# the tree by its absolute path.
fixy_test(test_os_remove_tree)
target_compile_definitions(test_os_remove_tree PRIVATE
  CRUCIBLE_REMOVE_TREE_FIXTURE="${CMAKE_CURRENT_BINARY_DIR}/remove_tree_fixture")
crucible_script_test(NAME test_os_remove_tree_setup
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/remove_tree_fixture.cmake
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(test_os_remove_tree_setup PROPERTIES LABELS "fixy" FIXTURES_SETUP remove_tree_fixture)
set_tests_properties(test_os_remove_tree PROPERTIES FIXTURES_REQUIRED remove_tree_fixture)
crucible_near_target(test_os_remove_tree)

# The durable replace of a file, with a symbolic link to a directory that
# CMake makes in the directory of the test before each run.  The test names
# the fixture by its absolute path.
fixy_test(test_os_fs_replace)
target_compile_definitions(test_os_fs_replace PRIVATE
  CRUCIBLE_REPLACE_FIXTURE="${CMAKE_CURRENT_BINARY_DIR}/replace_fixture")
crucible_script_test(NAME test_os_fs_replace_setup
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/replace_fixture.cmake
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(test_os_fs_replace_setup PROPERTIES LABELS "fixy" FIXTURES_SETUP replace_fixture)
set_tests_properties(test_os_fs_replace PROPERTIES FIXTURES_REQUIRED replace_fixture)
# The durable file: each state in its type, the end after a failed sync, and
# two writers of one name in two processes.
fixy_test(test_os_durable_file)
# The fallback of the durable file on a file system with no O_TMPFILE and no
# RENAME_NOREPLACE: the link, the exclusive name of each writer, and the remove of a
# name that a stopped writer left.
fixy_test(test_os_durable_fallback)
# The durable log: appends, the cut of a torn record, the cut after a failed
# write, and the poison of a file after a failed sync.
fixy_test(test_os_durable_log)
# The framed log: frames with a length on each side and a checksum, and the
# recovery of each form of a torn tail.
fixy_test(test_os_framed_log)
fixy_test(test_os_log_aside)
# The mint of a durable file takes a context with IO and Block, and a
# directory with the rights of each step.  A commit takes only a synced file,
# a fault holds no file to sync again, and a synced file ends at a door.
fixy_neg_compile_test(neg_os_durable_file_mint_ctx_lacks_block
  "no matching function for call to .mint_durable_file_at<fixy::fs::atomicity::Rename>\\(\\{anonymous\\}::IoOnlyCtx&"
  "required for the satisfaction of .CtxFitsFileCallWith<Ctx, Held, fixy::os::RightSet::create, fixy::atom::syscall::SyscallId::openat2>.")
fixy_neg_compile_test(neg_os_durable_file_mint_lacks_create
  "no matching function for call to .mint_durable_file_at<fixy::fs::atomicity::Rename>\\(\\{anonymous\\}::IoBlockCtx&"
  "required for the satisfaction of .HoldsRights<Held, Needed>. \\[with Held = fixy::os::RightSet::sync; Needed = fixy::os::RightSet::create\\]")
fixy_neg_compile_test(neg_os_durable_file_commit_of_written
  "no matching function for call to .commit_at\\(\\{anonymous\\}::IoBlockCtx&, fixy::fs::ProcRootRef, std::remove_reference<fixy::fs::DurableFile<fixy::fs::durable_state::Written, fixy::fs::atomicity::Rename>&>::type"
  "fixy::fs::commit_at\\(const Ctx&, [a-z:]*ProcRootRef, DurableFile<durable_state::Synced, Commit>&&")
fixy_neg_compile_test(neg_os_durable_file_sync_of_a_fault
  "no matching function for call to .sync\\(\\{anonymous\\}::IoBlockCtx&, const fixy::fs::DurableFault&\\)."
  "fixy::fs::sync\\(const Ctx&, DurableFile<durable_state::Written, Commit>&&\\)")
fixy_neg_compile_test(neg_os_durable_file_synced_dropped
  "a linear sum can end with a payload that no consumer took"
  "synced \\(foundation::core::Result<fixy::fs::DurableFile<fixy::fs::durable_state::Synced, fixy::fs::atomicity::Rename>, fixy::fs::DurableFault>\\)")
fixy_neg_compile_test(neg_os_durable_file_name_of_written
  "no matching function for call to .name_at\\(const fixy::TestRunnerCtx&, fixy::fs::ProcRootRef, Written"
  "fixy::fs::name_at\\(const Ctx&, [a-z:]*ProcRootRef, DurableFile<durable_state::Synced, Commit>&&")
fixy_neg_compile_test(neg_os_durable_file_entry_of_synced
  "no matching function for call to .sync_entry\\(const fixy::TestRunnerCtx&, Synced\\)"
  "fixy::fs::sync_entry\\(const Ctx&, DurableFile<durable_state::Named, Commit>&&\\)")
# The batch of durable files in a ring of io_uring.  Two children run with a limit of the size of a file:
# the kernel then writes a part of the bytes, or it gives an error.  No fixture cancels a link, because a
# batch links no request.
fixy_test(test_os_durable_batch)
fixy_neg_compile_test(neg_durable_batch_name_before_the_sync
  "no matching function for call to .name_each_at\\(const fixy::TestRunnerCtx&, fixy::fs::ProcRootRef, fixy::fs::OpenFiles<"
  "name_each_at\\(const Ctx&, [a-z:]*ProcRootRef, foundation::core::FixedList<foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>, Most>")
fixy_neg_compile_test(neg_durable_batch_a_part_of_the_bytes
  "no matching function for call to .name_at\\(const fixy::TestRunnerCtx&, fixy::fs::ProcRootRef, foundation::core::Result<fixy::fs::DurableFile<fixy::fs::durable_state::Synced"
  "fixy::fs::name_at\\(const Ctx&, [a-z:]*ProcRootRef, DurableFile<durable_state::Synced, Commit>&&")
fixy_neg_compile_test(neg_durable_batch_entry_before_the_name
  "no matching function for call to .sync_each_entry\\(const fixy::TestRunnerCtx&, .*fixy::fs::SyncedFiles<"
  "Option<DurableFile<durable_state::Named, Commit> ?>")
fixy_neg_compile_test(neg_durable_batch_ring_without_its_flags
  "no matching function for call to .write_each_synced\\("
  "ring_setup_defer_taskrun\\) \\[with Shape = fixy::io::RingShape\\{8, 16, 0\\}\\]. evaluated to .false.")
fixy_neg_compile_test(neg_durable_batch_more_files_than_entries
  "no matching function for call to .write_each_synced\\("
  "the expression .Most <= \\(Shape\\)\\.sq_entries \\[with Most = 16; Shape = fixy::io::RingShape\\{8, 16, 12288\\}\\]. evaluated to .false.")

fixy_neg_compile_test(neg_os_fs_replace_at_ctx_lacks_block
  "no matching function for call"
  "replace_file_at<fixy::fs::atomicity::Rename>\\(\\{anonymous\\}::IoOnlyCtx&")

# The plan of a root set takes an AbsolutePath, so a sanitized path that can
# be relative is refused at its signature.
fixy_neg_compile_test(neg_os_fs_root_plan_relative_path
  "cannot convert .const fixy::Tagged<foundation::os::PathText<4096>, fixy::tags::source::Sanitized>. to .const fixy::AbsolutePath&."
  "initializing argument 1 of .foundation::core::Result<fixy::fs::RootKey<Rights>, foundation::os::Errno> fixy::fs::RootPlan::add\\(const fixy::AbsolutePath&\\)")

# The plan of a root set has no default rights, so a plan states the rights
# of each root.  A root holds only rights of a directory, and a root of a
# reader makes no file and no directory.
fixy_neg_compile_test(neg_os_fs_root_plan_without_rights
  "no matching function for call to .fixy::fs::RootPlan::add\\(fixy::AbsolutePath\\)."
  "couldn.t deduce template parameter .Rights.")
fixy_neg_compile_test(neg_os_fs_root_plan_right_outside_directory
  "no matching function for call to .fixy::fs::RootPlan::add<fixy::os::RightSet::read>\\("
  "required for the satisfaction of .RootRights<Rights>. \\[with Rights = fixy::os::RightSet::read\\]")
fixy_neg_compile_test(neg_os_fs_read_root_makes_a_file
  "no matching function for call to .mint_file_at<\\{anonymous\\}::WriteTruncate>\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory, \\(fixy::os::RightSet\\)2112>"
  "required for the satisfaction of .HoldsRights<Held, \\(\\(fixy::os::RightSet\\)open_at_needs<Atoms ...>\\(\\)\\)>. \\[with Held = \\(fixy::os::RightSet\\)2112")
fixy_neg_compile_test(neg_os_fs_read_root_makes_a_directory
  "no matching function for call to .make_directory_at\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory, \\(fixy::os::RightSet\\)2112>"
  "the expression .* \\[with Held = \\(fixy::os::RightSet\\)2112; Needed = fixy::os::RightSet::create\\]. evaluated to .false.")
# A directory that open_directory_at opens holds the rights of the root or of
# the directory that it opens beneath, and no other right: the child of a root
# of a reader makes no directory, in each form of the open.
fixy_neg_compile_test(neg_os_fs_child_of_read_root_makes_a_directory
  "no matching function for call to .make_directory_at\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory, \\(fixy::os::RightSet\\)2112>"
  "the expression .* \\[with Held = \\(fixy::os::RightSet\\)2112; Needed = fixy::os::RightSet::create\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_fs_child_of_read_rooted_path_makes_a_directory
  "no matching function for call to .make_directory_at\\(const \\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory, \\(fixy::os::RightSet\\)2112>"
  "the expression .* \\[with Held = \\(fixy::os::RightSet\\)2112; Needed = fixy::os::RightSet::create\\]. evaluated to .false.")

# The root set: a program mints its set from an Init context that admits the
# open of a root, and a test mints its own from a context of the Test effect.
# A borrow of a temporary set, a key of a host root with rights that the root
# lacks, a RootedPath of a reader that makes a file, and a copy of a plan are
# refused.
fixy_neg_compile_test(neg_os_root_set_mint_from_bg
  "no matching function for call to .mint_root_set\\(const fixy::BgLoadCtx&, const fixy::fs::RootPlan&\\)."
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>.")
fixy_neg_compile_test(neg_os_root_set_mint_without_block
  "no matching function for call to .mint_root_set\\(const \\{anonymous\\}::InitIoCtx&, const fixy::fs::RootPlan&\\)."
  "required for the satisfaction of .CtxFitsRootSetCalls<Ctx>.")
fixy_neg_compile_test(neg_os_test_root_set_mint_from_init
  "no matching function for call to .mint_test_root_set\\(const fixy::InitLoadCtx&, const fixy::fs::RootPlan&\\)."
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>.")
fixy_neg_compile_test(neg_os_test_root_set_mint_without_block
  "no matching function for call to .mint_test_root_set\\(const \\{anonymous\\}::TestIoCtx&, const fixy::fs::RootPlan&\\)."
  "required for the satisfaction of .CtxFitsRootSetCalls<Ctx>.")
fixy_neg_compile_test(neg_os_root_set_ref_of_a_temporary
  "use of deleted function .void foundation::os::RootSet::ref\\(this const foundation::os::RootSet&&\\)."
  "a borrow of a temporary set ends the set while the borrow lives")
fixy_neg_compile_test(neg_os_root_key_of_a_host_with_other_rights
  "no matching function for call to .fixy::fs::RootKey<\\(fixy::os::RightSet\\)2528>::of_host<foundation::os::HostRoot::proc>\\(\\)."
  "the expression .\\(host_root_rights<Root>\\) == Rights \\[with Root = foundation::os::HostRoot::proc; Rights = \\(fixy::os::RightSet\\)2528\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_rooted_path_lacks_rights
  "no matching function for call to .mint_file_at<\\{anonymous\\}::WriteTruncate>\\(const fixy::TestRunnerCtx&, const fixy::fs::RootedPath<\\(fixy::os::RightSet\\)2112>&\\)."
  "required for the satisfaction of .HoldsRights<Held, \\(\\(fixy::os::RightSet\\)open_at_needs<Atoms ...>\\(\\)\\)>. \\[with Held = \\(fixy::os::RightSet\\)2112")
fixy_neg_compile_test(neg_os_root_plan_copy
  "use of deleted function .fixy::fs::RootPlan::RootPlan\\(const fixy::fs::RootPlan&\\)."
  "two plans of one id would give each key two roots")

fixy_neg_compile_test(neg_os_fs_replace_commit_none
  "no matching function for call"
  "replace_file_at<fixy::fs::atomicity::None>")

# The write fault of a test: the writes of write_full on a thread fail after
# a budget of bytes, for a context of the test source only.
fixy_test(test_os_fs_write_fault)

fixy_neg_compile_test(neg_os_fs_write_fault_arm_background_ctx
  "no matching function for call"
  "fixy::fs::WriteFaultScope::arm\\(const .*BackgroundCtx&")

fixy_neg_compile_test(neg_os_fs_write_fault_arm_narrowed_ctx
  "no matching function for call"
  "fixy::fs::WriteFaultScope::arm\\(const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<")

fixy_neg_compile_test(neg_os_fs_write_fault_scope_copy
  "use of deleted function"
  "a scope is the one write fault of its thread")

# The rename fault of a test: the next commit of a durable file on a thread
# fails, for a context of the test source only.
fixy_neg_compile_test(neg_os_fs_rename_fault_arm_background_ctx
  "no matching function for call"
  "fixy::fs::RenameFaultScope::arm\\(const .*BackgroundCtx&")

fixy_neg_compile_test(neg_os_fs_rename_fault_arm_narrowed_ctx
  "no matching function for call"
  "fixy::fs::RenameFaultScope::arm\\(const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<")

fixy_neg_compile_test(neg_os_fs_rename_fault_scope_copy
  "use of deleted function"
  "a scope is the one rename fault of its thread")

# The plain file system of a test: the durable files of a thread take the
# fallback, for a context of the test source only.
fixy_neg_compile_test(neg_os_fs_plain_file_system_arm_narrowed_ctx
  "no matching function for call"
  "fixy::fs::PlainFileSystemScope::arm\\(const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<")

fixy_neg_compile_test(neg_os_fs_plain_file_system_scope_copy
  "use of deleted function"
  "a scope is the one plain file system of its thread")

# The listings over the handle of a directory: the byte order of the sorted
# list, two listings of one handle, the order of the kernel, the bound of the
# sorted list, and a handle that holds no descriptor.
fixy_test(test_os_directory_listing)

# The root set: its host roots, the locate of a path and its refusals, nested
# roots, a link out of a root, a RootedPath and a key that keep their set, a
# Handle of a root, the bounds of a plan, and the end of a lent set in a
# child.  With no TMPDIR, the tmp root is /tmp.
fixy_test(test_os_root_set)
set_tests_properties(test_os_root_set PROPERTIES ENVIRONMENT_MODIFICATION "TMPDIR=unset:")

# The named files of the process beneath the host roots of a set: the open of
# each named file, the root and the part of each, and the enoent of a PTP
# number with no node.
fixy_test(test_os_process_path)

# The temporary directory door, with no TMPDIR and with TMPDIR set to the
# directory of the test.
fixy_test(test_os_temporary_directory)
set_tests_properties(test_os_temporary_directory PROPERTIES ENVIRONMENT_MODIFICATION "TMPDIR=unset:")
crucible_script_test(NAME test_os_temporary_directory_tmpdir COMMAND $<TARGET_FILE:test_os_temporary_directory>
  KEEP_TMPDIR)
set_tests_properties(test_os_temporary_directory_tmpdir PROPERTIES LABELS "fixy"
  ENVIRONMENT_MODIFICATION "TMPDIR=set:${CMAKE_CURRENT_BINARY_DIR}")

# The sweep of the temporary trees.  The setup test makes the fixture
# directory before each run, and the test takes it as its TMPDIR.
fixy_test(test_os_temporary_sweep)
crucible_script_test(NAME test_os_temporary_sweep_setup
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/temporary_sweep_fixture.cmake
  WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(test_os_temporary_sweep_setup PROPERTIES LABELS "fixy" FIXTURES_SETUP temporary_sweep_fixture)
set_tests_properties(test_os_temporary_sweep PROPERTIES FIXTURES_REQUIRED temporary_sweep_fixture
  ENVIRONMENT_MODIFICATION "TMPDIR=set:${CMAKE_CURRENT_BINARY_DIR}/temporary_sweep_fixture")

# mint_temporary_directory makes a directory, which is IO, and it reads the id
# of the process, which is Nondet.  One fixture for each missing effect.
fixy_neg_compile_test(neg_temporary_directory_without_io
  "no matching function for call to .mint_temporary_directory\\(const .anonymous.::ForegroundCtx&, const foundation::os::RootSetRef&\\)"
  "required for the satisfaction of .CtxFitsPidNamespaceRead<Ctx>.")

fixy_neg_compile_test(neg_temporary_directory_without_nondet
  "no matching function for call to .mint_temporary_directory\\(const .anonymous.::IoBlockCtx&, const foundation::os::RootSetRef&\\)"
  "required for the satisfaction of .CtxFitsIdentityRead<Ctx>.")

# The loader door.  with_library opens and maps files, which is IO, and it
# waits for the disk, which is Block.  One fixture for each missing effect.
# A function of a library leaves no scope of the library: not in the result
# of the body, and not in a capture of a closure that the body gives.
fixy_test(test_os_loader)
fixy_neg_compile_test(neg_library_without_io
  "no matching function for call to .with_library\\(const .anonymous.::ForegroundCtx&, const char \\[10\\], "
  "required for the satisfaction of .CtxFitsLibraryLoad<Ctx>.")

fixy_neg_compile_test(neg_library_without_block
  "no matching function for call to .with_library\\(const .anonymous.::IoCtx&, const char \\[10\\], "
  "required for the satisfaction of .CtxFitsLibraryLoad<Ctx>.")

fixy_neg_compile_test(neg_library_function_returned_from_scope
  "the end of the scope of with_library closes the library"
  "neg_library_function_returned_from_scope\\.cpp:[0-9]+:[0-9]+: error:")

# A body of with_library that keeps a text in a capture binds to the store
# twin: the text can name memory that the last close of the library unmaps.
fixy_neg_compile_test(neg_library_body_keeps_a_text_of_the_library
  "use of deleted function .void fixy::os::with_library\\("
  "a body of a frame door stores no borrow outside the frame")

# A body of with_library that holds a token by value binds to the linear
# twin: the door calls the body with no consume, and a refused load calls none.
fixy_neg_compile_test(neg_library_body_holds_a_linear_value
  "use of deleted function .void fixy::os::with_library\\("
  "the body holds a linear value by value, and the door calls it with no consume")

fixy_neg_compile_test(neg_library_function_without_noexcept
  "no matching function for call to .find_function<int\\(\\)>\\("
  "required for the satisfaction of .NoexceptFunction<Signature>. .with Signature = int\\(\\).")
fixy_neg_compile_test(neg_library_function_called_after_close
  "use of deleted function .void fixy::os::with_library\\("
  "the end of the scope of with_library closes the library, so the result of the body holds no reference")

# A body cannot end its library before the end of the scope: the destructor
# of a Library is private to the loader door, also through a copy of the
# reference in a closure.
fixy_neg_compile_test(neg_library_destructor_in_body
  "is private within this context"
  "neg_library_destructor_in_body\\.cpp:[0-9]+:[0-9]+: error: .*~Library")

fixy_neg_compile_test(neg_library_destructor_through_capture
  "is private within this context"
  "neg_library_destructor_through_capture\\.cpp:[0-9]+:[0-9]+: error: .*~Library")

# A CallRef erases the type of its callable, so it refuses a callable that
# holds a scope brand: a function of a library, and a closure that captures
# one.  A static CallRef would otherwise keep the function past the scope.
# The static is a local of an instance of a template, and the static kinds
# read each instance: a CallRef is a borrow that names no object of static
# storage.
fixy_neg_compile_test(neg_library_function_erased_into_static
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand behind it"
  "neg_library_function_erased_into_static\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "holds a borrow that names no object of static storage")

fixy_neg_compile_test(neg_library_function_erased_through_closure
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand behind it"
  "neg_library_function_erased_through_closure\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "holds a borrow that names no object of static storage")

# The walk of a scope brand has no depth limit, and it reads the members of
# each class of a function, also of a class nested in a local class.
fixy_neg_compile_test(neg_library_function_erased_behind_nine_locals
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand behind it"
  "neg_library_function_erased_behind_nine_locals\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "holds a borrow that names no object of static storage")

fixy_neg_compile_test(neg_library_function_erased_behind_nested_local
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand behind it"
  "neg_library_function_erased_behind_nested_local\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "holds a borrow that names no object of static storage")

fixy_neg_compile_test(neg_os_fs_mint_file_at_duplicate_mode
  "no matching function for call"
  "mode<fixy::fs::open_mode::WriteTruncate> >\\(\\{anonymous\\}::IoBlockCtx&")
# The bits of a flag are a row of a closed table, so a specialization of
# a variable template of flag bits names nothing.
fixy_neg_compile_test(neg_os_fs_foreign_flag_row
  "expected initializer before .<. token"
  "neg_os_fs_foreign_flag_row\\.cpp:22:43: error:")

# The open under a directory takes the gate of its atom pack: a context without
# Block, and a pack with no mode atom, are refused.
fixy_neg_compile_test(neg_os_fs_mint_file_at_ctx_lacks_block
  "no matching function for call"
  "mint_file_at<.*>\\(\\{anonymous\\}::IoOnlyCtx&")
fixy_neg_compile_test(neg_os_fs_mint_file_at_empty_atoms
  "no matching function for call"
  "mint_file_at<>\\(\\{anonymous\\}::IoBlockCtx&")

# The plan of a root set takes a sanitized path, so a path of the tag
# External is refused at its signature.
fixy_neg_compile_test(neg_os_fs_root_plan_external_path
  "cannot convert .fixy::Tagged<foundation::os::AbsolutePathText<4096>, fixy::tags::source::External>. to .const fixy::AbsolutePath&."
  "initializing argument 1 of .foundation::core::Result<fixy::fs::RootKey<Rights>, foundation::os::Errno> fixy::fs::RootPlan::add\\(const fixy::AbsolutePath&\\)")

fixy_neg_compile_test(neg_os_fs_sync_none
  "no matching function for call"
  "sync<fixy::fs::sync_op::None>\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::File")

# FsyncParentDir flushes the entries of a directory, so it takes the borrow
# of a directory.  The sync of a file goes through the durable file, so no
# door of a sync takes the borrow of a file.
fixy_neg_compile_test(neg_os_fs_sync_parent_dir_of_a_file
  "no matching function for call to .sync<fixy::fs::sync_op::FsyncParentDir>\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::File"
  "mismatched types .fixy::os::kind::Directory. and .fixy::os::kind::File.")

# A directory holds no read right, and its borrow is no borrow of a file, so
# a door of a file takes no directory: the full read refuses it, and the sync
# of a directory takes only FsyncParentDir.  A file of a read-only open holds
# no write right.
fixy_neg_compile_test(neg_os_fs_directory_takes_no_read
  "no matching function for call to .read_full\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = fixy::os::RightSet::read\\]. evaluated to .false.")
# The listings over the handle of a directory: the order of the kernel asks
# for Nondet, the sorted list asks for Alloc, each listing asks for the right
# list, and a visitor stores no name of an entry outside the listing.
fixy_neg_compile_test(neg_os_fs_list_without_nondet
  "no matching function for call to .for_each_entry\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>.")
fixy_neg_compile_test(neg_os_fs_sorted_list_without_alloc
  "no matching function for call to .list_entries\\(\\{anonymous\\}::ReadCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Alloc>.")
fixy_neg_compile_test(neg_os_fs_list_without_list_right
  "no matching function for call to .for_each_entry\\(\\{anonymous\\}::ReadCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "the expression .* \\[with Held = .*Needed = fixy::os::RightSet::list\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_fs_list_keeps_a_name
  "use of deleted function .void fixy::fs::for_each_entry\\(const Ctx&, DirectoryRef<Rights>, Visitor&&\\)"
  "a body of a frame door stores no borrow outside the frame")
# The link of a file with no name takes an EntryName, so a plain text with a
# "/" or a ".." names no entry of the link.
fixy_neg_compile_test(neg_os_fs_link_takes_no_text
  "could not convert .foundation::core::CText\\(\"\\.\\./escape\"\\). from .foundation::core::CText. to .foundation::os::EntryName."
  "neg_os_fs_link_takes_no_text\\.cpp:30:")
fixy_neg_compile_test(neg_os_fs_directory_takes_no_file_fsync
  "no matching function for call to .sync<fixy::fs::sync_op::Fsync>\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::Directory"
  "the expression .is_same_v<SyncOp, fixy::fs::sync_op::FsyncParentDir> \\[with SyncOp = fixy::fs::sync_op::Fsync\\]. evaluated to .false.")
# A borrow gives no right that its handle lacks, names no temporary handle,
# and leaves no frame (the borrow of fixy/os/Handle.h).
fixy_neg_compile_test(neg_os_handle_restrict_adds_right
  "no matching function for call to .fixy::os::HandleRef<fixy::os::kind::File, fixy::os::RightSet::read>::restrict<fixy::os::RightSet::write>\\(\\)"
  "HoldsRights<Rights, Fewer>")
fixy_neg_compile_test(neg_os_handle_ref_of_temporary
  "use of deleted function"
  "the borrow of a temporary handle dangles at the end of the full expression")
fixy_neg_compile_test(neg_os_handle_ref_leaves_frame
  "use of deleted function .void foundation::core::Option<T>::with_mut\\(OnSome&&, OnNone&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
fixy_neg_compile_test(neg_os_fs_write_through_read_only_file
  "no matching function for call to .write_full\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::File"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = fixy::os::RightSet::write\\]. evaluated to .false.")
# A change of the size asks for the write right, and a read at an offset asks
# for the read and the seek rights, which a file of an append open lacks.
fixy_neg_compile_test(neg_os_fs_set_size_of_a_read_only_file
  "no matching function for call to .set_file_size\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::File"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = fixy::os::RightSet::write\\]. evaluated to .false.")
fixy_neg_compile_test(neg_os_fs_read_at_through_an_append_file
  "no matching function for call to .read_full_at\\(\\{anonymous\\}::IoBlockCtx&, fixy::os::HandleRef<fixy::os::kind::File"
  "the expression .\\(.*\\) == .* \\[with Held = .*Needed = \\(fixy::os::RightSet\\)5\\]. evaluated to .false.")

# The durable log under a directory: a context without Block, and the borrow
# of a directory with the sync right alone.
fixy_neg_compile_test(neg_os_durable_log_mint_ctx_lacks_block
  "no matching function for call"
  "mint_durable_log_at\\(\\{anonymous\\}::IoOnlyCtx&")

fixy_neg_compile_test(neg_os_durable_log_mint_lacks_create
  "no matching function for call to .mint_durable_log_at\\(\\{anonymous\\}::IoBlockCtx&"
  "the expression .\\(.*\\) == .* \\[with Held = fixy::os::RightSet::sync; Needed = .*\\]. evaluated to .false.")

fixy_neg_compile_test(neg_os_framed_log_mint_ctx_lacks_block
  "no matching function for call"
  "mint_framed_log_at\\(\\{anonymous\\}::IoOnlyCtx&")

fixy_neg_compile_test(neg_os_framed_log_mint_lacks_create
  "no matching function for call to .mint_framed_log_at\\(\\{anonymous\\}::IoBlockCtx&"
  "the expression .\\(.*\\) == .* \\[with Held = fixy::os::RightSet::sync; Needed = .*\\]. evaluated to .false.")
# A visit of the two reads of a framed log stores no payload outside its call and
# keeps none for its next one, so no payload outlives the buffer of the read.
fixy_neg_compile_test(neg_os_framed_log_read_keeps_a_payload
  "use of deleted function .void fixy::fs::read_frames_at\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_os_framed_log_read_past_damage_keeps_a_payload
  "use of deleted function .void fixy::fs::read_frames_past_damage_at\\("
  "refuses a View or a Ref that the body holds by value and that its call can change")

# The lock of a directory: a context without Block, and the borrow of a
# directory with the sync right alone.
fixy_neg_compile_test(neg_os_directory_lock_ctx_lacks_block
  "no matching function for call"
  "mint_directory_lock\\(\\{anonymous\\}::IoOnlyCtx&")

fixy_neg_compile_test(neg_os_directory_lock_lacks_lookup
  "no matching function for call to .mint_directory_lock\\(\\{anonymous\\}::IoBlockCtx&"
  "the expression .\\(.*\\) == .* \\[with Held = fixy::os::RightSet::sync; Needed = .*\\]. evaluated to .false.")

fixy_neg_compile_test(neg_os_program_child_dropped
  "a linear sum can end with a payload that no consumer took"
  "started \\(foundation::core::Result<fixy::process::ProgramChild, foundation::os::ProgramStartError>\\)")

fixy_neg_compile_test(neg_os_program_start_ctx_lacks_block
  "no matching function for call to .start_program\\(\\{anonymous\\}::NoBlockCtx&"
  "required for the satisfaction of .ContextAdmitsCall<fixy::atom::syscall::SyscallId::execve, Ctx>.")

fixy_neg_compile_test(neg_os_program_start_ctx_lacks_clock_wait
  "no matching function for call to .start_program\\(\\{anonymous\\}::NoClockCtx&"
  "required for the satisfaction of .CtxAdmitsClockWait<Ctx>.")

# ── The witness rows: one fixture for each row ─────────────────────────
#
# The witness rows of utils/rule-table.txt name each class of the base that
# attests to a fact that it cannot see.  `loop derive witness-fixtures
# --write` writes neg/neg_witness_<slug>_direct_construction.cpp for each
# row, and the manifest neg/witness-fixtures.json, which the block of
# witness_roster.h above reads.  The manifest holds one record for each
# fixture: the name of the test, the text of the refusal, and the refused
# constructor as the compiler writes it, with parentheses.  A fixture spells
# its construction with braces, so its source cannot match that pattern.
# This loop reads the manifest, so the slug and the patterns have one
# implementation, in the writer.  The rule derived-files (the test
# guard_derived_files) refuses a manifest that the rows do not give, and the
# test of the writer makes sure
# that ctest registers each fixture on disk and no other one.
string(JSON _witness_count ERROR_VARIABLE _witness_error LENGTH "${_witness_json}" fixtures)
if(_witness_error)
  message(FATAL_ERROR "${_witness_manifest}: ${_witness_error}.  "
    "Run python3 utils/bin/loop derive witness-fixtures --write.")
endif()
_crucible_witness_records(_witness_records fixtures)
foreach(_witness_record IN LISTS _witness_records)
  string(JSON _witness_name GET "${_witness_record}" name)
  string(JSON _witness_why GET "${_witness_record}" reason)
  string(JSON _witness_constructor GET "${_witness_record}" constructor)
  fixy_neg_compile_test(${_witness_name} "${_witness_why}" "${_witness_constructor}")
endforeach()

# ── The cross-wrapper harness and the cheat probe ─────────────────────
#
# test_wrapper_verification is the one translation unit where every
# fixy wrapper meets: the diagnostic surface, the layout per storage
# regime, composition at every depth, and one smoke call each.
fixy_test(test_wrapper_verification)

# test_cheat_probe is the adversarial half: fifty-five lookalikes and
# injections, fifty-three asserted refused and two admitted by design
# (cheat 4 and cheat 18).  Each injection is paired with the proof that
# it took on the variable it named, so the refusal is the concept's.
# Any translation unit can specialize a detection trait.  Here the
# detection is a concept over a reflection query and the opt-in is a
# member, so a specialization reaches no gate, and the concept refuses
# each of the twelve trait injections that has a target.  The instance
# query has no value spelling, so eight lookalikes have no injection.
fixy_test(test_cheat_probe)

# An injection that does not compile: the primary of graded_modality is
# constrained to Graded, so a specialization for a fake substrate is a
# constraint failure, not an inert declaration.
fixy_neg_compile_test(neg_cheat_graded_modality_injection
  "template constraint failure"
  "IsGraded<T>. \\[with T = FakeSubstrate\\]")

# ── The spin gate, the throws walk, fp, and spawn ─────────────────────
#
# fixy/Throws.h carries its whole claim as static assertions, so it has
# no runtime unit of its own.  The units below are the parts that only a
# constructed sequence of calls can show.
#
# test_fp_canonicalize runs the projection of fixy/fp/Canonicalize.h on
# the host at run time, and it compares each result with an oracle that
# reads the IEEE 754 fields.
fixy_test(test_fp_canonicalize)
#
# test_fp_polynomial re-checks at run time every value the header pins at
# compile time.  The two are different arithmetic engines, GCC's constant
# folding and the host FPU, and the claim is that they agree.
fixy_test(test_fp_polynomial)

# test_fp_polynomial_contracted is the same source compiled with
# -ffp-contract=on and fused multiply-add instructions, where a written
# a * b + c can fuse.  It must reach the same pinned digests, and it checks
# that it does contract.  The source options come after the
# -ffp-contract=off of the strict FP floor, and the compiler uses the last.
fixy_test(test_fp_polynomial_contracted)
set_property(SOURCE test_fp_polynomial_contracted.cpp APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=on)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set_property(SOURCE test_fp_polynomial_contracted.cpp APPEND PROPERTY COMPILE_OPTIONS -mfma)
endif()
set_property(SOURCE test_fp_polynomial_contracted.cpp APPEND PROPERTY
  COMPILE_DEFINITIONS CRUCIBLE_TEST_FP_CONTRACTED=1)

# test_fp_elementary checks the special values and the edges of exp, log and
# erf of fixy/fp, and the digests of their results on a fixed sample.  On
# x86_64 the units of the levels compute the digests with their own bodies:
# x86-64 and x86-64-v2 run the exact integer form of fp::fma, and x86-64-v3
# and x86-64-v4 run the instruction.  The build compiles the unit of a level
# only when the level of the build is a different level, as for
# test_mimic_cpu_kernels.  The units of the test come first on the link line.
set(_fp_units test_fp_elementary.cpp)
foreach(_fp_level v1 v2 v3 v4)
  set(_fp_has_${_fp_level}_unit 0)
endforeach()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foreach(_fp_level v1 v2 v3 v4)
    if(NOT "${CRUCIBLE_X86_LEVEL}" STREQUAL "${_fp_level}")
      set(_fp_has_${_fp_level}_unit 1)
      list(APPEND _fp_units fp_elementary_unit_${_fp_level}.cpp)
      if(_fp_level STREQUAL "v1")
        set_source_files_properties(fp_elementary_unit_v1.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
      else()
        set_source_files_properties(fp_elementary_unit_${_fp_level}.cpp PROPERTIES
          COMPILE_OPTIONS -march=x86-64-${_fp_level})
      endif()
    endif()
  endforeach()
endif()
fixy_test(test_fp_elementary ${_fp_units})
target_compile_definitions(test_fp_elementary PRIVATE CRUCIBLE_TEST_HAS_V1_UNIT=${_fp_has_v1_unit}
                                                      CRUCIBLE_TEST_HAS_V2_UNIT=${_fp_has_v2_unit}
                                                      CRUCIBLE_TEST_HAS_V3_UNIT=${_fp_has_v3_unit}
                                                      CRUCIBLE_TEST_HAS_V4_UNIT=${_fp_has_v4_unit})

# test_fp_double_word checks the operations of fixy/fp/DoubleWord.h: the exact
# sums and products against a second method, and the bound of each operation
# on pairs of doubles against the exact result in an expansion of doubles.
fixy_test(test_fp_double_word)

# test_fp_exp_double checks the correct round of exp(double): the hard inputs
# of fp_exp_hard_cases.h through exp and through the slow path on its own,
# and a sample of 2^16 inputs against the pinned digest of CORE-MATH, through
# exp and through the slow path again.
fixy_test(test_fp_exp_double)

# test_fp_log_double checks the correct round of log(double): the hard inputs
# of fp_log_hard_cases.h through log and through the slow path on its own,
# and a sample of 2^16 inputs against the pinned digest of CORE-MATH, through
# log and through the slow path again.
fixy_test(test_fp_log_double)

# test_fp_erf_double checks the correct round of erf(double): the hard inputs
# of fp_erf_hard_cases.h through erf and through the slow path on its own,
# and a sample of 2^16 inputs against the pinned digest of CORE-MATH, through
# erf and through the slow path again.
fixy_test(test_fp_erf_double)

# fp_tables_erf_scan checks the exact scan of utils/tools/fp_tables.py for the
# input of the tiny range of erf(double) that is closest to a midpoint of two
# doubles.  Its self-test compares min_linear_mod with a loop.  Its control
# finds the same inputs in [2^-61, 2^-60) as the list erf.wc of the pinned
# CORE-MATH.
#
# fp_tables_erf_margins proves the margin of each rounding test of erf(double)
# again in exact fractions, from the doubles of fixy/fp/ErfTables.h and Erf.h.
# So a margin of a row that differs by one bit from the proven one fails the
# test, and so does a changed coefficient whose row needs another margin.  It
# also computes the tables of the slow path and of the tiny path again, and one
# wrong bit in them fails the test.
#
# fp_tables_exp_bounded_v1 proves the bound of exp_bounded_v1 in exact fractions,
# and fixy/fp/ExpBounded.h must state it.  The recipe reads its table and its
# constants from fixy/fp/Exp.h, and the test compares each of them with those of
# version 1.  So a change of Exp.h cannot change the bits of version 1.
# fp_tables_log_bounded_v1 does the same for log_bounded_v1 and the tables of
# fixy/fp/Log.h.
#
# The tests need the pinned mpmath and core-math, and a build without them has
# no such test.
set(_fp_tables_has_pins ON)
foreach(_fp_tables_pin mpmath core-math)
  execute_process(
    COMMAND "${CRUCIBLE_PYTHON3}" -S "${CMAKE_SOURCE_DIR}/utils/bin/setup" install --print-bin ${_fp_tables_pin}
    RESULT_VARIABLE _fp_tables_pin_status
    OUTPUT_QUIET
    ERROR_QUIET)
  if(NOT _fp_tables_pin_status EQUAL 0)
    set(_fp_tables_has_pins OFF)
  endif()
endforeach()
if(_fp_tables_has_pins)
  foreach(_fp_tables_check erf-scan erf-margins exp-bounded-v1 log-bounded-v1)
    string(REPLACE "-" "_" _fp_tables_name "fp_tables_${_fp_tables_check}")
    crucible_script_test(NAME ${_fp_tables_name}
      COMMAND "${CRUCIBLE_PYTHON3}" -I "${CMAKE_SOURCE_DIR}/utils/tools/fp_tables.py" ${_fp_tables_check})
    set_tests_properties(${_fp_tables_name} PROPERTIES LABELS "fixy")
  endforeach()
else()
  message(STATUS "The tests fp_tables_* need the pinned mpmath and core-math.  Install them with: python3 "
                 " ${CMAKE_SOURCE_DIR}/utils/bin/setup install mpmath core-math")
endif()

# test_fp_erf_float_exhaustive runs erf of float of fixy/fp on each of the
# 2^32 floats, in 4 parts, against the pinned digests of CORE-MATH and the
# round of erf(double).  The float form has no run-time rounding test, so this
# test is its proof.  All parts take about 30 s at x86-64-v3 on one core, so
# only a Release build holds them: release-v3 of the gate for each change of a
# C++ file, and release.  An instrumented build and the full UBSan of
# ubsan-strict make them too slow.  The part count must be kParts of the test.
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CRUCIBLE_UBSAN_STRICT AND NOT CRUCIBLE_PGO STREQUAL "generate")
  fixy_parted_test(test_fp_erf_float_exhaustive 4)
endif()

# The probes of exp, log and erf at x86-64-v3 and x86-64-v4 hold no fma that
# no fp::fma gives.  The check compiles fp_elementary_unit_v3.cpp with the
# command of test_fp_elementary.cpp, with the flags of the build and again
# with -ffp-contract=off at the end, and the two counts of each function must
# be equal (test/fixy/check_fp_fma.py).  A host that is not x86_64 gives a skip.
# The count of aarch64 becomes a step of the gate when a gate preset of
# aarch64 runs code.  The docstring of the check gives that count.
crucible_script_test(NAME fp_elementary_no_contraction
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_fp_fma.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
set_tests_properties(fp_elementary_no_contraction PROPERTIES SKIP_RETURN_CODE 77 LABELS "fixy")

# A constant evaluation that reaches a domain precondition of the
# polynomials stops at its consteval trap.  Three fixtures refuse angles
# outside one turn, at sin_poly, cos_poly and reduce_quarter_pi, and three
# refuse arguments of log_poly that are not positive normal floats.
fixy_neg_compile_test(neg_fp_sin_poly_past_one_turn
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::sin_poly\\(6\\.28318596e\\+0f\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_fp_cos_poly_of_nan
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::cos_poly\\(std::numeric_limits<float>::quiet_NaN\\(\\)\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_fp_reduce_quarter_pi_past_int32
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::reduce_quarter_pi\\(-1\\.0e\\+10f\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_fp_log_poly_of_zero
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::log_poly\\(0\\.0f\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_fp_log_poly_of_negative
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::log_poly\\(-2\\.0e\\+0f\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
fixy_neg_compile_test(neg_fp_log_poly_of_subnormal
  "non-constant condition for static assertion"
  "in .constexpr. expansion of .fixy::fp::log_poly\\(std::numeric_limits<float>::denorm_min\\(\\)\\)."
  "fixy/fp/Polynomial\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# test_os_spinlock acquires and releases through every door of the spin
# gate and the blocking gate, and wakes a waiter that sleeps on the
# blocking gate.  The cells that prove a door is closed are the eight
# fixtures below: a refused door is a compile error, not a runtime result.
fixy_test(test_os_spinlock)

# test_os_locked lends the data of a lock that owns it through each door, and
# four threads add to one count under the lock.  The fixtures neg_locked_*
# below prove the closed doors.
fixy_test(test_os_locked)

# test_shared_locked lends the data of a shared lock to read bodies and write
# bodies, and shows that a write does not start while a read body runs.  It ends
# a lock, and shows that no door of it runs a body after that.
fixy_test(test_shared_locked)

# test_concurrent_spawn runs both mints for real: that every child body
# ran, that the parent Permission comes back, that the budget chooses the
# arm, and that a recombined region still describes the storage it started
# with.
fixy_test(test_concurrent_spawn)
# test_concurrent_parallel_for_n runs the loop over a region cut into a count
# of shards at run time, on waiting parts and on a host: each count cuts by
# shard_start, and each shard of an element gets one call.
fixy_test(test_concurrent_parallel_for_n)
set_tests_properties(test_concurrent_parallel_for_n PROPERTIES PROCESSORS 8)
# The same parallel_for and pipeline work gives the same bits on the fallback
# facts before the load of the host facts and on the facts of this host.
fixy_test(test_host_facts_bits)

# The example of a heap scope that foundation/heap/HeapScope.h names.
fixy_test(test_heap_scope_use)

# test_concurrent_parallel_reads gives a parallel loop an input of each family
# of reads(), and it shows that an input that shares a byte with the region of
# the shards ends the process before a shard starts.
fixy_test(test_concurrent_parallel_reads)
# test_concurrent_shard_results sums the windows of a run on independent shards,
# and each shard writes its sum into its own element of a region of the results.
fixy_test(test_concurrent_shard_results)
# test_sibling_waits_end runs a body that waits for a sibling in each of the four
# loops and in a reduce on waiting parts, and each wait ends.
fixy_test(test_sibling_waits_end)
# test_nested_independent_loops runs a loop inside each part of an outer loop on
# one host, and the parts of both loops add their progress to a tally.
fixy_test(test_nested_independent_loops)
set_tests_properties(test_nested_independent_loops PROPERTIES PROCESSORS 8)
# test_nested_joins runs joins inside each part of a loop, with more parts than the host
# has seats, and each join ends.
fixy_test(test_nested_joins)
set_tests_properties(test_nested_joins PROPERTIES PROCESSORS 8)
# test_const_cells runs halves and loops whose bodies read an Atomic and a scope only
# through const, on one seat and on eight.
fixy_test(test_const_cells)
set_tests_properties(test_const_cells PROPERTIES PROCESSORS 8)
# test_reduce_reads_cells runs the maps of a reduce over such cells, on the same two hosts.
fixy_test(test_reduce_reads_cells)
set_tests_properties(test_reduce_reads_cells PROPERTIES PROCESSORS 8)
# Each fixture gives reads() an input whose run the compare does not see, or a
# Reads that outlives its call.
fixy_neg_compile_test(neg_spawn_reads_class_of_two_owners
  "use of deleted function .void fixy::spawn::reads\\(const Inputs& \\.\\.\\.\\)"
  "Give the View of each run of a class of another kind")
fixy_neg_compile_test(neg_spawn_reads_run_of_views
  "use of deleted function .void fixy::spawn::reads\\(const Inputs& \\.\\.\\.\\)"
  "it names no object past its own bytes")
# An element of an input that keeps a Ref behind a const door takes a borrow of the
# frame of a body.
fixy_neg_compile_test(neg_spawn_reads_element_keeps_a_ref
  "use of deleted function .void fixy::spawn::reads\\(const Inputs& \\.\\.\\.\\)"
  "no const door of it keeps a borrow, because a body could store a borrow of its own frame there")
fixy_neg_compile_test(neg_spawn_windows_element_keeps_a_ref
  "use of deleted function .void fixy::spawn::windows\\(const Ins& \\.\\.\\.\\)"
  "no const door of it keeps a borrow, because a body could store a borrow of its own frame there")
# A temporary input, first or after a named one, ends before the loop reads it.
fixy_neg_compile_test(neg_spawn_reads_temporary_input
  "use of deleted function .void fixy::spawn::reads\\(First&&, Rest&& \\.\\.\\.\\)"
  "a temporary input ends before the loop reads it")
fixy_neg_compile_test(neg_spawn_reads_temporary_second_input
  "use of deleted function .void fixy::spawn::reads\\(First&&, Rest&& \\.\\.\\.\\)"
  "a temporary input ends before the loop reads it")
# The walk cannot read an element that is not empty and that shows no base and
# no member, so it cannot tell if the element names an object past its own
# bytes.  The walk engine stops the build and names the class.  The refused
# twin of reads() binds after the stop.
fixy_neg_compile_test(neg_spawn_reads_run_of_an_unread_class
  "static assertion failed: the walk of a gate reaches a class that it cannot read"
  "static assertion failed: unshown_element::Unshown"
  "use of deleted function .void fixy::spawn::reads\\(const Inputs& \\.\\.\\.\\)")
fixy_neg_compile_test(neg_spawn_reads_region_of_the_same_tag
  "no matching function for call to .mint_parallel_for<parallel_loop_rig::kShards>"
  "ReadInputBeside<Inputs, Whole>")
fixy_neg_compile_test(neg_spawn_reads_with_a_name
  "use of deleted function .fixy::spawn::Reads<Inputs>::Reads\\(const fixy::spawn::Reads<Inputs>&\\)"
  "the inputs of a loop go to one call")
fixy_neg_compile_test(neg_spawn_reads_beside_a_region_of_boxes
  "static assertion failed: mint_parallel_for: an input of reads\\(\\) takes a compare of bytes with the region"
  "an element of the region names an object past its own bytes")
# A body of a parallel loop captures no borrow of plain elements, because a
# second shard can write the element that the body reads.  Each fixture holds
# one form of the borrow, and the message names the capture and reads().  A
# fixture that gives the rig a borrow of the items also gives the error of the
# plugin that parallel_loop_rig.h names.
fixy_neg_compile_test(neg_spawn_parallel_for_captured_view
  "static assertion failed: mint_parallel_for: the body captures .view. \\(field __view, type const foundation::core::View<const long unsigned int>\\)"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_captured_view\\.cpp:14:[0-9]+: error: this use reads a borrow of items in borrow_of_items after a call of .*give_region_and_borrow with items, which moves an owner of the borrow")
fixy_neg_compile_test(neg_spawn_parallel_for_view_by_reference
  "static assertion failed: mint_parallel_for: the body captures .view. \\(field __view, type const foundation::core::View<const long unsigned int>&\\)"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_view_by_reference\\.cpp:12:[0-9]+: error: this use reads a borrow of items in borrow_of_items after a call of .*give_region_and_borrow with items, which moves an owner of the borrow")
fixy_neg_compile_test(neg_spawn_parallel_for_captured_borrow_of_region
  "static assertion failed: mint_parallel_for: the body captures .borrow. \\(field __borrow, type const foundation::core::View<const long unsigned int>\\)"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_captured_borrow_of_region\\.cpp:13:[0-9]+: error: this use reads a borrow of region in a closure of .*loop_over after a move of a temporary")
fixy_neg_compile_test(neg_spawn_parallel_for_borrow_of_region_by_reference
  "static assertion failed: mint_parallel_for: the body captures .borrow. \\(field __borrow, type const foundation::core::View<const long unsigned int>&\\)"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_borrow_of_region_by_reference\\.cpp:13:[0-9]+: error: this use reads a borrow of region in a closure of .*loop_over after a move of a temporary")
fixy_neg_compile_test(neg_spawn_parallel_for_captured_strided_view
  "static assertion failed: mint_parallel_for: the body captures .strided. \\(field __strided, type const foundation::core::StridedView<const long unsigned int, 1>\\)"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_captured_strided_view\\.cpp:18:[0-9]+: error: this use reads a borrow of items in strided_items after a call of .*give_region_and_borrow with items, which moves an owner of the borrow")
fixy_neg_compile_test(neg_spawn_parallel_for_captured_ref
  "static assertion failed: mint_parallel_for: the body captures .last. \\(field __last, type const foundation::core::Ref<const long unsigned int"
  "Give the run to the door in reads\\(\\)"
  "neg_spawn_parallel_for_captured_ref\\.cpp:15:[0-9]+: error: this use reads a borrow of items in last_element after a call of .*give_region_and_borrow with items, which moves an owner of the borrow")
fixy_neg_compile_test(neg_spawn_parallel_for_view_in_a_captured_closure
  "static assertion failed: mint_parallel_for: the body captures .first_of_run. \\(field __first_of_run, type const main\\(\\)::<lambda\\(\\)>\\)"
  "The first part that refuses it: foundation::core::View<const long unsigned int>"
  "neg_spawn_parallel_for_view_in_a_captured_closure\\.cpp:13:[0-9]+: error: this use reads a borrow of items in a closure argument after a call of .*give_region_and_borrow with items, which moves an owner of the borrow")
fixy_neg_compile_test(neg_spawn_parallel_for_input_not_in_reads
  "static assertion failed: mint_parallel_for: the body captures .unnamed. \\(field __unnamed, type const foundation::core::View<const long unsigned int>\\)"
  "Give the run to the door in reads\\(\\)")
fixy_neg_compile_test(neg_parallel_reduce_combine_holds_a_view
  "static assertion failed: for_each_grain_range: the body captures .combiner. \\(field __combiner, type const \\{anonymous\\}::AddsTheFirstPartial\\)"
  "Read the run of the door through the range of the body"
  "The first part that refuses it: foundation::core::View<const long unsigned int>"
  "neg_parallel_reduce_combine_holds_a_view\\.cpp:32:[0-9]+: error: this call gives one object to two parameters: argument 3 and a loan of argument 4 of .*reduce_by_tree_in_parallel name region")
# The element of a region of a parallel loop is SendableBeside, and a class of
# parts that holds a borrow states its proof.
fixy_neg_compile_test(neg_spawn_parallel_for_region_of_writing_views
  "static assertion failed: mint_parallel_for: the elements of a shard go to the thread of the shard"
  "so two shards could write one object")
fixy_neg_compile_test(neg_spawn_parallel_for_unstated_part
  "static assertion failed: mint_parallel_for: the elements of a shard go to the thread of the shard"
  "so two shards could write one object")
fixy_neg_compile_test(neg_spawn_parallel_for_unstated_rows
  "static assertion failed: mint_parallel_for: the elements of a shard go to the thread of the shard"
  "so two shards could write one object")

# The parallel tree tests run the parallel tree sum and segmented sum, the
# sum scans, and the reduce on 1, 2, 4, 8 and 16 threads, the segmented sum
# also on 64, and compare each result with the bits of the form of one
# thread.  A combine that records its threads proves the count of the
# threads.  A parallel form of many shards is a large instantiation, so each
# subject has its own unit.
fixy_test(test_concurrent_parallel_tree)
fixy_test(test_concurrent_parallel_tree_scan)
# The scan test prints one digest line for the shard counts of each list of
# counts (the label output_digest of `loop evidence levels`).
set_property(TEST test_concurrent_parallel_tree_scan APPEND PROPERTY LABELS output_digest)
fixy_test(test_concurrent_parallel_tree_segments)
fixy_test(test_concurrent_parallel_tree_reduce)
# An input of a parallel tree form that shares a byte with what the ranges or
# the shards write ends the process.
fixy_test(test_concurrent_parallel_tree_inputs)
# The grain loop of fixy/concurrent/Spawn.h gives each GrainError before a
# range starts and writes nothing, and lends each range the part of a cut
# output.  A parallel tree form with a region of another count of slots gives
# an error.
fixy_test(test_concurrent_grain_loop)

# A body keeps the lent run of its shard, or the lent range of its grains, in
# an Option of its caller through a capture by reference.  Rule 9 of
# foundation/Closure.h refuses the capture, so the caller holds no second
# writer after the loop.
fixy_neg_compile_test(neg_spawn_parallel_for_body_keeps_its_shard
  "static assertion failed: mint_parallel_for: the body captures .kept. \\(field __kept"
  "type foundation::core::Option<foundation::core::ViewMut<long unsigned int, parallel_loop_rig::Written> >&\\)")
fixy_neg_compile_test(neg_spawn_grain_loop_body_keeps_its_range
  "static assertion failed: for_each_grain_range: the body captures .kept. \\(field __kept"
  "type foundation::core::Option<foundation::core::GrainRange<foundation::core::GrainInputs::Run, 64")
# The loop over a region cut at run time: a body that keeps the run of its
# shard does not compile, and the place of a shard of one split is no place of
# a shard of another split.
fixy_neg_compile_test(neg_spawn_parallel_for_n_body_keeps_its_shard
  "static assertion failed: mint_parallel_for_n: the body captures .kept. \\(field __kept"
  "type foundation::core::Option<foundation::core::View<long unsigned int")
fixy_neg_compile_test(neg_spawn_parallel_for_n_spot_of_another_call
  "conversion from .ShardSpot<fixy::spawn::"
  "to non-scalar type .ShardSpot<.anonymous.::OtherSplit>. requested")
# A loop is the one writer of each cut output, so a named output binds to the
# deleted twin of cuts().
fixy_neg_compile_test(neg_spawn_grain_loop_named_cut_output
  "a loop is the one writer of each cut output: pass each output with std::move"
  "fixy::spawn::cuts")
# A body of a loop of cuts reads a run through a capture by a const reference,
# in place of windows().  Rule 9 of foundation/Closure.h refuses the capture,
# and the text names windows().
fixy_neg_compile_test(neg_spawn_cut_loop_body_reads_a_capture
  "static assertion failed: for_each_cut: the body captures .read. \\(field __read"
  "Give the run to the door in windows\\(\\)")
# On independent parts the text of a race also tells that the door takes no Atomic, which
# the text names as a cure for the other doors.
fixy_neg_compile_test(neg_spawn_independent_cut_loop_body_reads_a_capture
  "static assertion failed: for_each_cut: the body captures .read. \\(field __read"
  "This door runs independent bodies, so it takes no Atomic and no channel")
# A body of a parallel loop stores a Ref of its own local in an atomic cell of
# its caller (rule 11 of foundation/Closure.h).
fixy_neg_compile_test(neg_spawn_cut_loop_body_stores_a_ref
  "static assertion failed: for_each_cut: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_spawn_grain_loop_body_stores_a_ref
  "static assertion failed: for_each_grain_range: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_spawn_parallel_for_n_body_stores_a_ref
  "static assertion failed: mint_parallel_for_n: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
# A body of a parallel loop stores a Ref of its own local in the elements that
# the loop lends (design note 6 of fixy/concurrent/Spawn.h).
fixy_neg_compile_test(neg_spawn_parallel_for_element_keeps_a_ref
  "mint_parallel_for: the loop lends an element of type foundation::core::Option<foundation::core::Ref<const stored_borrow_rig::SharedNumber"
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
fixy_neg_compile_test(neg_spawn_parallel_for_n_element_keeps_a_ref
  "mint_parallel_for: the loop lends an element of type foundation::core::Option<foundation::core::Ref<const stored_borrow_rig::SharedNumber"
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
fixy_neg_compile_test(neg_spawn_cut_loop_element_keeps_a_ref
  "for_each_cut: the loop lends an element of type foundation::core::Option<foundation::core::Ref<const stored_borrow_rig::SharedNumber"
  "static assertion failed: for_each_cut: each range reads its windows while a second range writes its outputs"
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
fixy_neg_compile_test(neg_spawn_grain_loop_element_keeps_a_ref
  "for_each_grain_range: the loop lends an element of type foundation::core::Option<foundation::core::Ref<const stored_borrow_rig::SharedNumber"
  "static assertion failed: for_each_grain_range: each range reads the run while a second range writes its slots"
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression")
# One thread can run two independent parts of a loop one after another, so a body that
# waits there for a sibling never ends.  Each loop refuses a body that reaches an object
# on which it can wait, at each depth and behind a Ref, and it names the cures (design
# note 4 of fixy/concurrent/Spawn.h).
fixy_neg_compile_test(neg_spawn_parallel_for_body_waits_on_an_atomic
  "mint_parallel_for: the body captures `word` .field __word, type foundation::core::Atomic<int>&.*a body that waits there for a sibling never ends"
  "write it into the part that the loop lends the body.  Count progress in a ShardedTally .* give a loop waiting_parts")
fixy_neg_compile_test(neg_spawn_parallel_for_body_waits_in_a_class_family
  "mint_parallel_for: the body captures `shape` .field __shape, type const class_family_rig::Shape<class_family_rig::Flagged>&"
  "a body that waits there for a sibling never ends.* The first part that refuses it: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_parallel_for_body_owns_a_ref_of_an_atomic
  "mint_parallel_for: the body captures `signal` .field __signal, type const foundation::core::Ref<foundation::core::Atomic<int>"
  "a body that waits there for a sibling never ends")
fixy_neg_compile_test(neg_spawn_parallel_for_n_body_waits_on_an_atomic
  "mint_parallel_for_n: the body captures `word` .field __word, type foundation::core::Atomic<int>&"
  "a body that waits there for a sibling never ends")
fixy_neg_compile_test(neg_spawn_parallel_for_n_body_waits_on_a_holder
  "mint_parallel_for_n: the body captures `signals` .field __signals, type sibling_wait_rig::Signals&"
  "The first part that refuses it: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_grain_loop_body_waits_on_an_atomic
  "for_each_grain_range: the body captures `word` .field __word, type foundation::core::Atomic<int>&"
  "a body that waits there for a sibling never ends")
fixy_neg_compile_test(neg_spawn_grain_loop_body_waits_on_a_holder
  "for_each_grain_range: the body captures `signals` .field __signals, type sibling_wait_rig::Signals&"
  "The first part that refuses it: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_cut_loop_body_waits_on_an_atomic
  "for_each_cut: the body captures `word` .field __word, type foundation::core::Atomic<int>&"
  "a body that waits there for a sibling never ends")
fixy_neg_compile_test(neg_spawn_cut_loop_body_owns_a_ref_of_an_atomic
  "for_each_cut: the body captures `signal` .field __signal, type const foundation::core::Ref<foundation::core::Atomic<int>"
  "a body that waits there for a sibling never ends")
# The loop also refuses its own elements when two parts reach a cell through them (rule 14
# of foundation/Closure.h), and a body that reads a tally with the tag of Nondet.
fixy_neg_compile_test(neg_spawn_parallel_for_input_holds_a_cell
  "static assertion failed: mint_parallel_for: each body reads the elements const sibling_wait_rig::Flag"
  "The first class that two threads can write: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_parallel_for_n_element_names_a_cell
  "static assertion failed: mint_parallel_for_n: the elements sibling_wait_rig::Named hold a borrow"
  "Give the door elements that nobody writes")
fixy_neg_compile_test(neg_spawn_cut_loop_window_holds_a_cell
  "static assertion failed: for_each_cut: each body reads the elements const sibling_wait_rig::Flag"
  "a body that waits on such an object for a sibling never ends")
fixy_neg_compile_test(neg_spawn_grain_loop_run_holds_a_cell
  "static assertion failed: for_each_grain_range: each body reads the elements sibling_wait_rig::Flag"
  "a body that waits on such an object for a sibling never ends")
fixy_neg_compile_test(neg_spawn_parallel_for_n_input_holds_a_cell
  "static assertion failed: mint_parallel_for_n: each body reads the elements const sibling_wait_rig::Flag"
  "The first class that two threads can write: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_parallel_for_element_names_a_cell
  "static assertion failed: mint_parallel_for: the elements Status hold a borrow that leads to an object"
  "The first class that two threads can write: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_parallel_for_table_names_a_cell
  "static assertion failed: mint_parallel_for: the elements Table hold a borrow that leads to an object"
  "The first class that two threads can write: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_parallel_for_body_captures_a_box_of_a_host
  "mint_parallel_for: the body captures `host` .field __host, type const foundation::core::Box<fixy::concurrent::PoolHost"
  "Capture a reference to the object, as in .&seats = .host. for a Box of a PoolHost")
fixy_neg_compile_test(neg_spawn_cut_loop_segments_hold_a_cell
  "static assertion failed: for_each_cut: each body reads the elements sibling_wait_rig::Counted, which hold an object"
  "The first class that two threads can write: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_cut_loop_output_names_a_cell
  "static assertion failed: for_each_cut: the elements sibling_wait_rig::NamedOutput hold a borrow that leads to"
  "a body that waits on such an object for a sibling never ends")
fixy_neg_compile_test(neg_spawn_grain_loop_output_names_a_cell
  "static assertion failed: for_each_grain_range: the elements sibling_wait_rig::NamedOutput hold a borrow that leads to"
  "a body that waits on such an object for a sibling never ends")
# Each part writes the cell inside its own element.  A const name of a cell can lead to
# that element, so the loop takes no such name beside it, in a capture or in an element.
fixy_neg_compile_test(neg_spawn_parallel_for_capture_beside_written_cells
  "static assertion failed: mint_parallel_for: each body writes its own elements sibling_wait_rig::Signals"
  "a capture or an element also leads to such an object as const")
fixy_neg_compile_test(neg_spawn_parallel_for_element_beside_written_cells
  "static assertion failed: mint_parallel_for: each body writes its own elements sibling_wait_rig::OwnWordAndName"
  "Give the door elements that hold no such object, or keep each other one out of the loop")
# One tag of Nondet counts for the whole call, wherever it comes from.
fixy_neg_compile_test(neg_spawn_parallel_for_input_gives_the_tag
  "mint_parallel_for: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The tag comes from a capture, from the context of the body or from an element of the loop")
fixy_neg_compile_test(neg_spawn_parallel_for_n_input_gives_the_tag
  "mint_parallel_for_n: the body captures `seats` .field __seats, type const fixy::concurrent::PoolHost"
  "The tag comes from a capture, from the context of the body or from an element of the loop")
fixy_neg_compile_test(neg_spawn_parallel_for_element_gives_the_tag
  "mint_parallel_for: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_parallel_for_n_element_gives_the_tag
  "mint_parallel_for_n: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_cut_loop_output_gives_the_tag
  "for_each_cut: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_grain_loop_output_gives_the_tag
  "for_each_grain_range: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_parallel_for_two_inputs_make_a_wait
  "static assertion failed: mint_parallel_for: each body reads the elements const foundation::ShardedCell"
  "a body that waits on such an object for a sibling never ends")
fixy_neg_compile_test(neg_spawn_cut_loop_window_gives_the_tag
  "for_each_cut: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_grain_loop_run_gives_the_tag
  "for_each_grain_range: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
fixy_neg_compile_test(neg_spawn_parallel_for_body_reads_a_tally
  "mint_parallel_for: the body captures `tally` .field __tally, type const foundation::ShardedCell"
  "The body has the tag of Nondet, for which the doors of this class show what another thread did")
# A body on waiting ranges counts on each sibling.  So a loop of ranges takes only a stated
# count, and it does not compile when the types show more ranges than grains.
fixy_neg_compile_test(neg_spawn_grain_loop_waiting_parts_with_no_count
  "use of deleted function .void fixy::spawn::for_each_grain_range\\(const Ctx&, WaitingParts"
  "waiting_parts\\(\\) states no count of ranges, and a body that waits for a sibling counts on each of them")
fixy_neg_compile_test(neg_spawn_cut_loop_waiting_parts_with_no_count
  "use of deleted function .void fixy::spawn::for_each_cut\\(const Ctx&, WaitingParts"
  "State the count with waiting_parts\\(ranges\\) or waiting_parts<Count>\\(\\)")
fixy_neg_compile_test(neg_spawn_grain_loop_more_ranges_than_slots
  "static assertion failed: a loop of ranges: waiting_parts states more ranges than the slots or a cut output hold grains"
  "State at most one range for each grain")
fixy_neg_compile_test(neg_spawn_cut_loop_more_ranges_than_units
  "static assertion failed: a loop of ranges: waiting_parts states more ranges than the slots or a cut output hold grains"
  "A body that waits for a sibling would wait for a range that does not exist")

# The fourth part of the match of the reductions and their nets: the parallel
# forms follow the tree plan and the scan plan of runs of some grains.  The
# parallel forms need the threads of fixy, so this part is a fixy test.  Each
# coupling and count of shards prints the digest line of each parallel form
# under one name (the label output_digest of `loop evidence levels`).
fixy_test(test_net_reductions_match_parallel)
set_property(TEST test_net_reductions_match_parallel APPEND PROPERTY LABELS output_digest)

# The parallel form of the pointwise walk against write_pointwise on the
# calling thread, bit for bit, for 1, 2, 3, 4 and 8 shards.  Each element type
# and op costs much machine code, so the test compiles in five units
# (parallel_pointwise_rig.h).
fixy_test(test_concurrent_parallel_pointwise test_concurrent_parallel_pointwise.cpp
          parallel_pointwise_unit_double.cpp parallel_pointwise_unit_other_ranks.cpp
          parallel_pointwise_unit_multiply_add_float.cpp parallel_pointwise_unit_multiply_add_double.cpp)
# Two frames of one array would give a parallel walk two brands over one run.
fixy_neg_compile_test(neg_parallel_pointwise_of_two_frames_of_one_array
  "use of deleted function .void foundation::core::FixedRunDoors<Owner, T, N>::with_mut\\(this Owner&, Body&&\\) .with Body = .*. Owner = foundation::core::FixedArray<"
  "an array with no key opens no frame, because another name of the array could open a second frame")

# The old name of a moved ViewMut names no run, so no door that trusts two
# brands gets one run two times: the copy, write_each, the pointwise walk, and
# the parallel pointwise walk and scan.
fixy_test(test_unique_view_moves)

# test_os_thread_tasks starts threads through the door of
# fixy/os/ThreadTasks.h with each option, and reads each option back from
# the thread that it started.  test_concurrent_permission_fork runs the fork
# that starts one thread per child.  test_core_atomic runs the Atomic family
# of foundation alone and on four threads, which the fork starts.
fixy_test(test_os_thread_tasks)
# qemu user mode reports the calls of the emulator for a thread that sleeps, so
# the test that looks for a joiner asleep does not run under the emulator.
crucible_test_reads_emulator(test_os_thread_tasks)
# test_os_thread_rights starts a thread for each right of a list, and each body gives back the
# proof that its right ended.
fixy_test(test_os_thread_rights)
# test_main_thread_brand mints the brand of the main thread on the main thread,
# and on a thread of run_joined in a child, where the door ends the process.
fixy_test(test_main_thread_brand)
# test_thread_door_holders runs bodies of run_joined and run_beside that build
# their holders in place or own a Box of one, and bodies that borrow a holder
# of the caller while the caller waits.
fixy_test(test_thread_door_holders)
# test_dispatch_door runs the window of the dispatch door and a body that opens
# the holders of its owner, with the shape of the record kernel of the vessel.
fixy_test(test_dispatch_door)
fixy_test(test_os_owned_thread)
# test_os_parked_threads runs calls on the threads of an owner that stay between the calls,
# with bodies that change their thread or end it.
fixy_test(test_os_parked_threads)
# test_os_parked_threads_edges runs the same calls on new threads and on an owner, with the
# acts of foreign code in a body and a fork, and a mix of random calls beside threads that end.
fixy_test(test_os_parked_threads_edges)
# test_threads_at_rest holds the tool of the tests that show that a call leaves no thread behind.
fixy_test(test_threads_at_rest)
# test_os_start_report lets a thread tell its start, a refusal and nothing, and the
# starter waits for each one.  test_os_start_gate holds the thread door until a thread
# sleeps at its gate, which then opens or closes.  Both look for a thread that sleeps, as
# test_os_thread_tasks does.
fixy_test(test_os_start_report)
crucible_test_reads_emulator(test_os_start_report)
fixy_test(test_os_start_gate)
crucible_test_reads_emulator(test_os_start_gate)
# test_os_local_memory_policy gives threads the policy MPOL_LOCAL and takes it back, and it
# reads each policy from the kernel.
fixy_test(test_os_local_memory_policy)
# A stack overflow on a thread of each start form of the base, which the handlers of
# fixy/os/Signal.h report from the alternate stack of the thread.
fixy_test(test_os_stack_overflow)
# A fatal signal inside the install of the handlers of fixy/os/Signal.h.  The wrapper
# of the raw door of a signal action sends it.  The name is the symbol of the door, so
# a door with another signature fails the test.
fixy_test(test_os_signal_install)
target_link_options(test_os_signal_install PRIVATE
  "-Wl,--wrap=_ZN10foundation2os6detail23exchange_signal_action_ENS0_9SignalKeyENS0_12SignalNumberERKNS0_18KernelSignalActionERS4_")
# The block of a frame at the raw release door of foundation/core/Heap.h.  The name
# is the symbol of the door, so a door with another signature fails the test.
fixy_test(test_owned_thread_secret)
target_link_options(test_owned_thread_secret PRIVATE
  "-Wl,--wrap=_ZN10foundation4core6detail13heap_release_EPvNS1_12RawDoorWords5GivenE")
fixy_test(test_concurrent_permission_fork test_concurrent_permission_fork.cpp
          $<TARGET_OBJECTS:fixy_test_thread_limit>)
fixy_test(test_core_atomic)
crucible_property_test(test_core_atomic)
# The slot of a handoff: a fill gives a full slot its value back, and under
# contention each ticket of one filler reaches one of three takers.
fixy_test(test_core_handoff_slot)
set_tests_properties(test_core_handoff_slot PROPERTIES PROCESSORS 4)
# test_os_wide_atomic runs the two forms of the cell of 128 bits alone,
# against a plain model and on four threads.
fixy_test(test_os_wide_atomic)
crucible_property_test(test_os_wide_atomic)

# The door starts threads only for a context that owns Bg or Init, and Alloc
# for the post of the join, and a thread name is a literal of 1 to 15
# characters.
fixy_neg_compile_test(neg_thread_run_joined_from_the_foreground
  "no matching function for call to .run_joined"
  "required for the satisfaction of .CtxStartsThreads<Ctx>.")
fixy_neg_compile_test(neg_thread_run_joined_without_alloc
  "no matching function for call to .run_joined"
  "satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Alloc>.")
# A body takes no argument or the context of the call.
fixy_neg_compile_test(neg_thread_run_joined_body_of_another_parameter
  "no matching function for call to .run_joined"
  "required for the satisfaction of .JoinedBodyForms<Ctx, Site, Bodies \\.\\.\\.>. \\[with Ctx = [^;]*; Site = [^;]*; Bodies = \\{main::")
# Only a test calls the raw probe, and its reason is a string literal.
fixy_neg_compile_test(neg_thread_raw_probe_without_the_test_atom
  "no matching function for call to .run_joined_raw_probe"
  "required for the satisfaction of .CtxRunsRawProbes<TestCtx>.")
fixy_neg_compile_test(neg_thread_raw_probe_reason_of_no_literal
  "no matching function for call to .run_joined_raw_probe"
  "cannot convert .built. \\(type .const foundation::core::TextView.\\) to type .fixy::thread::RawProbeReason.")
# The value of a body is Sendable.
# Beside the caller, a borrow to const of a plain int is refused, and so is an
# owned View of const ints, because the continuation can write the ints while
# the body reads them.
fixy_neg_compile_test(neg_thread_run_beside_reads_through_a_const_borrow
  "static assertion failed: run_beside: the body captures .read_limit. \\(field [_a-z]+, type const int&\\)"
  "The caller runs at the same time as the body")
# A thread reads an object of the process through the Ref of ref_of_static when no thread writes
# the object.  A static local behind a function has no such Ref, and an int that the continuation
# writes has a Ref whose target is not const.  A joined body gives no Ref of a static local back.
fixy_neg_compile_test(neg_thread_run_beside_reads_a_ref_of_a_function_static
  "static assertion failed: run_beside: the body captures .limit. \\(field [_a-z]+, type foundation::core::Ref<const int, "
  "its type is not SendableBeside")
fixy_neg_compile_test(neg_thread_run_beside_reads_a_written_object_of_the_process
  "static assertion failed: run_beside: the body captures .limit. \\(field [_a-z]+, type foundation::core::Ref<int, foundation::core::StaticStorageBrand>\\)"
  "its type is not SendableBeside")
fixy_neg_compile_test(neg_thread_joined_body_gives_a_ref_of_a_function_static
  "no matching function for call to .run_joined\\("
  "required for the satisfaction of .JoinedBodies<Ctx, Site, Bodies \\.\\.\\.>.")
fixy_neg_compile_test(neg_thread_run_beside_reads_an_unsealed_list
  "static assertion failed: run_beside: the body captures .read_list. \\(field [_a-z]+, type const foundation::core::SegmentList<int>&\\)"
  "The caller runs at the same time as the body")
fixy_neg_compile_test(neg_thread_run_beside_borrows_a_reservation
  "static assertion failed: run_beside: the body captures .read_span. \\(field [_a-z]+, type const foundation::os::Reservation&\\)"
  "The caller runs at the same time as the body")
fixy_neg_compile_test(neg_thread_run_beside_holds_a_prefix
  "static assertion failed: run_beside: the body captures .held. \\(field [_a-z]+, type foundation::core::SegmentPrefix<const int>\\)"
  "its type is not SendableBeside")
fixy_neg_compile_test(neg_thread_two_bodies_append_to_a_live_list
  "static assertion failed: run_joined: the body captures .proof. \\(field [_a-z]+, type const foundation::SoleWriterProof<LogWriter, AppendRole>&\\)"
  "Two threads read it at the same time, and its type is not Shareable")
# A borrow of the base of a class family can name an object of each member class, so the
# base is Shareable and Synchronized only when each member class is.
fixy_neg_compile_test(neg_thread_joined_body_reads_a_class_family
  "static assertion failed: run_joined: the body captures .shape. \\(field [_a-z]+, type const class_family_rig::Shape<class_family_rig::Cached>&\\)"
  "its type is not Shareable.* The first part that refuses it: class_family_rig::Cached")
fixy_neg_compile_test(neg_thread_joined_body_writes_a_class_family
  "static assertion failed: run_joined: the body captures .shape. \\(field [_a-z]+, type class_family_rig::Shape<class_family_rig::Cached>&\\)"
  "a write through this reference that is not const races.* The first part that refuses it: int")
fixy_neg_compile_test(neg_thread_run_beside_each_writes_a_plain_int
  "static assertion failed: run_beside_each: the body captures .count. \\(field [_a-z]+, type int&\\)"
  "The caller runs at the same time as the body")
fixy_neg_compile_test(neg_thread_run_beside_owns_a_view_of_the_frame
  "static assertion failed: run_beside: the body captures .reads. \\(field [_a-z]+, type foundation::core::View<const int, 2>\\)"
  "its type is not SendableBeside")
# Two threads can write an object that holds a borrow of a plain object: a Ref in
# an atomic cell, a Ref in a const member, and a Ref of such a cell by value.
fixy_neg_compile_test(neg_thread_run_beside_reads_a_ref_in_a_cell
  "static assertion failed: run_beside: the body captures .cell. "
  "it holds a borrow of an object that they cannot")
fixy_neg_compile_test(neg_thread_run_beside_reads_a_ref_in_a_const_member
  "static assertion failed: run_beside: the body captures .holder. "
  "it holds a borrow of an object that they cannot")
fixy_neg_compile_test(neg_thread_run_beside_holds_a_ref_of_a_cell
  "static assertion failed: run_beside: the body captures .reader. "
  "its type is not SendableBeside")
# A door that runs more than one body at the same time refuses a body that owns a channel
# that another body of the call names.
fixy_neg_compile_test(neg_thread_run_beside_owns_a_channel_of_its_body
  "static assertion failed: run_beside: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_thread_run_joined_owns_a_channel_of_another_body
  "static assertion failed: run_joined: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_thread_run_beside_each_owns_a_channel_of_its_body
  "static assertion failed: run_beside_each: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_thread_run_beside_rights_owns_a_channel_of_its_body
  "static assertion failed: run_beside_rights: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_permission_fork_body_owns_a_channel_of_another_body
  "static assertion failed: mint_permission_fork: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_pool_join_half_owns_a_channel_of_the_other_half
  "static assertion failed: join: "
  "one body of this call can end a channel that another body of the call names")
# The other body can name the channel through an object that borrows it, or through the
# right of its thread.
fixy_neg_compile_test(neg_thread_run_beside_names_a_channel_through_an_object
  "static assertion failed: run_beside: "
  "one body of this call can end a channel that another body of the call names")
fixy_neg_compile_test(neg_thread_run_beside_rights_right_names_a_channel
  "static assertion failed: run_beside_rights: "
  "one body of this call can end a channel that another body of the call names")
# A body of run_beside takes no Box whose object a frame door of the Box lends:
# the arm gate call_arm of the frame refuses a body that reaches a writer of
# the Box.
fixy_neg_compile_test(neg_thread_run_beside_takes_a_lent_box
  "use of deleted function .constexpr void foundation::core::call_arm\\(const Receiver&"
  "an arm of a borrow match reaches a writer of an object of the type of the sum")
# A body of run_joined captures no context, no object of one owner thread,
# and no atomic cell of a reference to such an object.
fixy_neg_compile_test(neg_thread_run_joined_captures_a_kernel_context
  "static assertion failed: run_joined: the body captures .ctx. \\(field [_a-z]+, type const foundation::effects::Ctx<foundation::effects::ctx_cap::KernelSource<"
  "A context names the thread of its owner")
fixy_neg_compile_test(neg_thread_run_joined_captures_a_timing_sink
  "static assertion failed: run_joined: the body captures .sink. \\(field [_a-z]+, type fixy::observe::TimingSink<2>&\\)"
  "its type is not Sendable")
fixy_neg_compile_test(neg_thread_run_joined_captures_a_cell_of_a_timing_sink
  "static assertion failed: run_joined: the body captures .cell. \\(field [_a-z]+, type foundation::core::Atomic<foundation::core::Option<foundation::core::Ref<fixy::observe::TimingSink<2>, .*SinkBrand> > >&\\)"
  "its type is not Sendable")
# A binding refers to its channel, so it moves beside its sender only when two
# threads can write the channel.
fixy_neg_compile_test(neg_thread_run_beside_writes_through_a_binding_of_a_plain_channel
  "static assertion failed: run_beside: the body captures .binding. \\(field [_a-z]+, type foundation::ChannelBinding<PlainChannel>\\)"
  "its type is not SendableBeside")
# A handle borrows its channel, so a message that carries one is no value of a
# channel.
fixy_neg_compile_test(neg_box_channel_of_a_message_with_a_channel_handle
  "template constraint failure for .template<fixy::concurrent::ChannelForm Form, class T, long unsigned int Capacity, class UserTag, class Brand, fixy::concurrent::LaneCount ?\\.\\.\\. ?Lanes>"
  "required for the satisfaction of .SendableOwned<T>. \\[with T = .*Parcel\\]")
# A statement of shareable{} gives the read of two threads, and no write.  Two
# bodies that write a plain field of such a class race.
fixy_neg_compile_test(neg_thread_run_joined_writes_a_field_of_a_shareable_class
  "static assertion failed: run_joined: the body captures .shared. \\(field [_a-z]+, type ReadMostly&\\)"
  "a write through this reference that is not const races")
fixy_neg_compile_test(neg_thread_run_joined_body_gives_an_owner_thread_value
  "no matching function for call to .run_joined"
  "the expression .\\(?fits_joined_values_<Ctx, Site, Bodies \\.\\.\\.>\\)?\\(\\{\\}\\) \\[with Ctx = [^;]*; Site = [^;]*; Bodies = \\{main::")
# A body gives a loan of an outer call back.  When the body can store a borrow of
# its own frame in the object of the loan, the store check refuses it.
fixy_neg_compile_test(neg_thread_run_joined_body_gives_a_loan_of_a_view_it_stores
  "use of deleted function .void fixy::thread::run_joined\\("
  "run_joined: a body or a continuation of a thread door can store a borrow of its own frame")
# A loan through which one can write an object of an outer call is not Sendable.  So
# no body gives it back, also in a class and in a sum.  These bodies capture
# nothing, so only the rule of the value refuses them.
fixy_neg_compile_test(neg_thread_run_joined_body_gives_a_writable_loan
  "no matching function for call to .run_joined"
  "the expression .\\(?fits_joined_values_<Ctx, Site, Bodies \\.\\.\\.>\\)?\\(\\{\\}\\) \\[with Ctx = [^;]*; Site = [^;]*; Bodies = \\{main::")
fixy_neg_compile_test(neg_thread_run_joined_body_gives_a_writable_loan_in_a_class
  "no matching function for call to .run_joined"
  "the expression .\\(?fits_joined_values_<Ctx, Site, Bodies \\.\\.\\.>\\)?\\(\\{\\}\\) \\[with Ctx = [^;]*; Site = [^;]*; Bodies = \\{main::")
fixy_neg_compile_test(neg_thread_run_joined_body_gives_a_writable_loan_in_a_sum
  "no matching function for call to .run_joined"
  "the expression .\\(?fits_joined_values_<Ctx, Site, Bodies \\.\\.\\.>\\)?\\(\\{\\}\\) \\[with Ctx = [^;]*; Site = [^;]*; Bodies = \\{main::")
# No door mints a key.  A frame body of a holder that starts a joined thread,
# a dispatch or a pipeline whose body reaches the holder, by a reference, a
# pointer, a Ref or a member of a captured object, meets the gate of the
# frame.  A holder of static storage duration, which a body reaches with no
# capture, meets the plugin.  So no door opens a second frame of a holder whose
# frame is open (the holders of a body of fixy/os/ThreadTasks.h).  The holder
# holds the linear key of its frames, so the kind static-linear of the rule
# must-consume refuses the static holder too.
foreach(holder_frame_route joined_borrow joined_pointer dispatch_borrow dispatch_ref dispatch_member stage_member)
  fixy_neg_compile_test(neg_holder_frame_${holder_frame_route}
    "neg_holder_frame_${holder_frame_route}\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) & .with Refused"
    "a body of a door of a keyed holder reaches the holder or an object that holds it")
endforeach()
foreach(holder_frame_route joined_static dispatch_static)
  fixy_neg_compile_test(neg_holder_frame_${holder_frame_route}
    "neg_holder_frame_${holder_frame_route}\\.cpp:[0-9]+:[0-9]+: error: an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const"
    "so a body with no capture reaches it: .anonymous namespace.::kept_holder\\(\\)::kept"
    "neg_holder_frame_${holder_frame_route}\\.cpp:[0-9]+:[0-9]+: error: an object of static or thread storage duration holds a linear value, and the end of the process or of the thread ends it with no consume: .anonymous namespace.::kept_holder\\(\\)::kept")
endforeach()
# The handle of a stage that holds a reference to a holder of the caller that
# is not const does not move to another thread, so no stage writes a holder
# that a second stage can write at the same time.
fixy_neg_compile_test(neg_stage_handle_writes_a_holder
  "no matching function for call to .mint_stage<.anonymous.::writing_stage>"
  "are_stage_parameters_sendable<FnPtr>")
# A stage handle that holds a reference to const of a holder of the caller
# moves to the thread of the stage.  The pipeline parks its caller while each
# stage runs, and the closure checks of the thread doors refuse a writer of the
# holder beside a pipeline of such a stage.
fixy_neg_compile_test(neg_stage_reads_beside_a_writer
  "static assertion failed: run_beside: the body captures .pipeline. \\(field [_a-z]+, type fixy::concurrent::Pipeline<"
  "its type is not SendableBeside")
fixy_neg_compile_test(neg_stage_reads_while_a_body_writes
  "static assertion failed: run_joined: the body captures .holder. \\(field [_a-z]+, type foundation::core::Keyed<foundation::core::FixedArray<int, 4>, .anonymous.::HolderBrand>&\\)"
  "a write through this reference that is not const races")
# A frame slot of the thread doors holds its body one time: a copy of a slot
# meets its deleted copy, and a take of a named slot meets the deleted take
# of an lvalue, which would leave the moved body for a second read.
fixy_neg_compile_test(neg_frame_slot_copy
  "neg_frame_slot_copy\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "a frame slot holds its body one time")
fixy_neg_compile_test(neg_frame_slot_named_take
  "neg_frame_slot_named_take\\.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "take\\(\\) moves the body out: give the slot up with std::move\\(slot\\)\\.take\\(\\)")
# Only a context of a claim opens a dispatch, and the door takes its body by
# move.
fixy_neg_compile_test(neg_dispatch_from_a_bg_context
  "no matching function for call to .run_dispatch"
  "CtxOpensDispatch<Ctx>")
fixy_neg_compile_test(neg_dispatch_body_as_an_lvalue
  "use of deleted function .void fixy::dispatch::run_dispatch"
  "run_dispatch takes its body by move")
# A private member function of the dispatch window holds the flag of a
# thread, so no body writes it and closes the window of its door.
fixy_neg_compile_test(neg_dispatch_window_flag_private
  "static bool& fixy::dispatch::detail::DispatchWindow_::flag_of_thread_\\(\\). is private within this context"
  "neg_dispatch_window_flag_private\\.cpp:[0-9]+:[0-9]+: error")
# A thread door takes each body by move into its own frame, so one body object
# given two times as an lvalue does not compile.
fixy_neg_compile_test(neg_thread_run_joined_one_body_two_times
  "neg_thread_run_joined_one_body_two_times\\.cpp:[0-9]+:[0-9]+: error: use of deleted function .void fixy::thread::run_joined"
  "run_joined takes each body by move, so that two bodies are two objects")
# A body or a continuation of a thread door stores no borrow of its own frame in
# an object of the caller, which reads the object after that frame ended.  The
# closure check admits each of these, so only the store gate refuses them.
fixy_neg_compile_test(neg_thread_run_joined_stores_a_view_in_a_lent_run
  "use of deleted function .void fixy::thread::run_joined\\("
  "run_joined: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_joined_stores_a_ref_in_a_lent_cell
  "use of deleted function .void fixy::thread::run_joined\\("
  "run_joined: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_joined_stores_a_view_in_a_branded_class
  "use of deleted function .void fixy::thread::run_joined\\("
  "run_joined: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_beside_stores_a_ref_in_a_cell
  "use of deleted function .void fixy::thread::run_beside\\("
  "run_beside: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_beside_continuation_stores_a_view
  "use of deleted function .void fixy::thread::run_beside\\("
  "run_beside: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_beside_each_stores_a_ref_in_a_cell
  "static assertion failed: run_beside_each: the body captures .cell."
  "The body can store a borrow of its own frame in this object")
fixy_neg_compile_test(neg_thread_run_beside_each_continuation_stores_a_ref
  "use of deleted function .void fixy::thread::run_beside_each\\("
  "run_beside_each: a body or a continuation of a thread door can store a borrow of its own frame")
fixy_neg_compile_test(neg_thread_run_beside_each_body_keeps_a_ref
  "static assertion failed: run_beside_each: the body captures .kept."
  "The body can store a borrow of its own frame in this object")
# A body of run_beside_rights that can end with no consume of its right has no proof to give back:
# a body that gives nothing, an early return, and the proof of a right of a different object.
fixy_neg_compile_test(neg_thread_rights_body_gives_no_proof
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
fixy_neg_compile_test(neg_thread_rights_body_returns_early
  "return-statement with no value, in function returning .foundation::EndProof<fixy_test::thread_right::Ticket<Gate> >"
  "neg_thread_rights_body_returns_early\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_thread_rights_body_gives_another_proof
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "the body gives back no proof that its right ended at its consumer, so a thread can end with no arrival")
# A right moves to a thread that runs beside its sender, so it borrows no plain object.
fixy_neg_compile_test(neg_thread_rights_borrow_a_plain_object
  "use of deleted function .void fixy::thread::run_beside_rights\\("
  "a right of the list cannot move to a thread that runs beside its sender")
# A Box owns the object of its argument, so a Box of a class that the unit
# only declares holds no property, and no door moves it to another thread.
fixy_neg_compile_test(neg_thread_run_beside_moves_a_box_of_a_declared_class
  "static assertion failed: run_beside: the body captures .engine. \\(field [_a-z]+, type Engine\\)"
  "its type is not SendableBeside.*The first part that refuses it: EngineImpl")
fixy_neg_compile_test(neg_thread_run_joined_moves_a_box_of_a_declared_class
  "static assertion failed: run_joined: the body captures .device. \\(field [_a-z]+, type Device\\)"
  "its type is not Sendable.*The first part that refuses it: DeviceState")
# A token of exclusive authority moves to another thread, but two threads do
# not share it, so two bodies of run_joined do not read one token.
fixy_neg_compile_test(neg_thread_run_joined_shares_a_sole_writer
  "static assertion failed: run_joined: the body captures .proof. \\(field [_a-z]+, type const foundation::core::SoleWriter<"
  "its type is not Shareable.*The first part that refuses it: foundation::core::SoleWriter<")
fixy_neg_compile_test(neg_thread_run_joined_shares_a_permission
  "static assertion failed: run_joined: the body captures .proof. \\(field [_a-z]+, type const foundation::permissions::Permission<"
  "its type is not Shareable.*The first part that refuses it: foundation::permissions::Permission<")
# The thread of an owner joins before each other member of the owner ends:
# its member is the last member, the destructor of the owner is defaulted,
# and the owner stays in place.
# The thread writes its owner while the thread that starts it runs on, so the
# owner is one that two threads can write: a plain field or a reference to a
# plain int refuses.
fixy_neg_compile_test(neg_owner_thread_owner_with_a_plain_field
  "static assertion failed: mint_owner_thread: the thread writes its owner while the thread that starts it runs on"
  "static assertion failed: .anonymous.::Counted"
  "static assertion failed: .anonymous.::Counted::count")
fixy_neg_compile_test(neg_owner_thread_owner_refers_to_a_plain_int
  "static assertion failed: mint_owner_thread: the thread writes its owner while the thread that starts it runs on"
  "static assertion failed: .anonymous.::CountsInto"
  "static assertion failed: .anonymous.::CountsInto::count_")
fixy_neg_compile_test(neg_owner_thread_member_not_last
  "no matching function for call to .mint_owner_thread<"
  "the expression .\\(is_last_owner_thread_member_<Owner, Member>\\)\\(\\) \\[with Owner = <unnamed>::Owner; Member = <unnamed>::Owner::thread_\\]. evaluated to .false.")
fixy_neg_compile_test(neg_owner_thread_owner_with_destructor_body
  "no matching function for call to .mint_owner_thread<"
  "the expression .\\(ends_with_its_members_<Owner>\\)\\(\\) \\[with Owner = <unnamed>::Owner\\]. evaluated to .false.")
fixy_neg_compile_test(neg_owner_thread_movable_owner
  "no matching function for call to .mint_owner_thread<"
  "the expression .!__is_constructible\\(Owner, Owner&&\\) \\[with Owner = <unnamed>::Owner\\]. evaluated to .false.")
fixy_neg_compile_test(neg_owned_thread_from_the_foreground
  "no matching function for call to .mint_owned_thread"
  "required for the satisfaction of .CtxStartsThreads<Ctx>.")
fixy_neg_compile_test(neg_owned_thread_holds_an_index_of_a_call
  "static assertion failed: mint_owned_thread: the body captures .position. \\(field __position, type const foundation::core::BrandedIndex<"
  "The type names the brand of a call, and the door runs the body past the end of that call")
fixy_neg_compile_test(neg_owned_thread_holds_a_loan_of_a_written_object
  "static assertion failed: mint_owned_thread: the body captures .loan. \\(field __loan, type const foundation::core::Ref<int, foundation::core::StaticStorageBrand>\\)"
  "It passes when the object is const, or when two threads can write it \\(SendableOwned of foundation/Transfer.h\\)")
fixy_neg_compile_test(neg_owned_thread_holds_an_end_of_a_channel
  "static assertion failed: mint_owned_thread: the body captures .handle. \\(field __handle, type fixy::concurrent::ParkedProducerHandle<"
  "static assertion failed: mint_owned_thread: the body captures .wire. \\(field __wire, type fixy::concurrent::ParkedChannel<"
  "static assertion failed: mint_owned_thread: the body captures .token. \\(field __token, type fixy::concurrent::ParkedChannel<")
fixy_neg_compile_test(neg_owned_thread_copied
  "use of deleted function .fixy::thread::OwnedThread::OwnedThread.const fixy::thread::OwnedThread&."
  "one thread has one owner of its join.  A copy would join it two times")
# The owner of parked threads: the authority and the count of its mint, its one address and its
# one thread, a body that the owner cannot serve, and the two wrong ends of a claim.
fixy_neg_compile_test(neg_parked_threads_from_the_foreground
  "no matching function for call to .mint_parked_threads<2>"
  "required for the satisfaction of .CtxStartsThreads<Ctx>.")
fixy_neg_compile_test(neg_parked_threads_of_no_seat
  "no matching function for call to .mint_parked_threads<0>"
  "required for the satisfaction of .ParkedCount<Max>.")
fixy_neg_compile_test(neg_parked_threads_moved
  "use of deleted function .fixy::thread::ParkedThreads<Max>::ParkedThreads.const fixy::thread::ParkedThreads<Max>&. .with long unsigned int Max = 2"
  "each parked thread reads its seat at one address")
fixy_neg_compile_test(neg_parked_threads_in_a_body
  "static assertion failed: run_joined: the body captures .threads. \\(field [_a-z]+, type fixy::thread::ParkedThreads<2>&\\)"
  "a write through this reference that is not const races")
fixy_neg_compile_test(neg_parked_threads_more_bodies_than_seats
  "static assertion failed: this call has more bodies than its ParkedThreads has seats"
  "Give mint_parked_threads<Max> a Max of at least the count of the bodies")
fixy_neg_compile_test(neg_parked_threads_body_stores_a_borrow
  "no matching function for call to .run_joined"
  "StoringThreadBody")
fixy_neg_compile_test(neg_parked_seat_claim_copied
  "use of deleted function .fixy::thread::detail::ParkedSeat::Claim::Claim.const fixy::thread::detail::ParkedSeat::Claim&."
  "a seat has one holder.  A copy would give it back two times")
fixy_neg_compile_test(neg_parked_seat_not_given_back
  "a linear sum can end with a payload that no consumer took: .*claim .foundation::core::Option<fixy::thread::detail::ParkedSeat::Claim>"
  "neg_parked_seat_not_given_back\\.cpp:13:[0-9]+: error:")
fixy_neg_compile_test(neg_owned_thread_value_holds_a_borrow
  "no matching function for call to .mint_owned_thread"
  "required for the satisfaction of .BorrowsOnlyFromCalls<.*\\[with Given = foundation::core::View<const int")
fixy_neg_compile_test(neg_owned_thread_value_is_linear
  "no matching function for call to .mint_owned_thread"
  "required for the satisfaction of .DroppablePayload<.*\\[with Given = <unnamed>::Token\\]")
fixy_neg_compile_test(neg_value_thread_joined_two_times
  "passing .fixy::thread::ValueThread<int>. as .this. argument discards qualifiers"
  "in call to .Value fixy::thread::ValueThread<Value>::join\\(\\) && \\[with Value = int\\].")
fixy_neg_compile_test(neg_thread_name_too_long
  "conversion from .const char \\[17\\]. to non-scalar type .const fixy::thread::ThreadName. requested"
  "neg_thread_name_too_long\\.cpp:12:[0-9]+: error:")
fixy_neg_compile_test(neg_thread_name_holds_a_zero_byte
  "call to non-.constexpr. function .static void fixy::thread::ThreadName::name_holds_a_zero_byte_\\(\\)."
  "neg_thread_name_holds_a_zero_byte\\.cpp:13:[0-9]+:")

# test_os_futex waits and wakes through the futex door of fixy/os/Futex.h,
# with and with no deadline, and sends a signal to a thread that waits.  The
# door takes a context that owns Block for a wait and for a wake, and a
# deadline comes only from a reader of CLOCK_MONOTONIC.  Under qemu user
# mode, /proc/self/task/ID/syscall gives the number of the host call of the
# emulator, so the test skips the case that reads it only under the emulator.
fixy_test(test_os_futex)
crucible_test_reads_emulator(test_os_futex)

# test_os_fp_control puts each mode into a word of the FP control register
# and reads it back, and it runs one kernel with flush to zero and one
# without it on the same thread, with the bits of each mode.  It also reads
# the rounding field and the epochs of nested scopes.
fixy_test(test_os_fp_control)

# An FP scope comes only from the frame door with_fp_scope, and it has no copy
# and no move, so it writes the register back one time, on its own thread.  A
# body of the door gives back no borrow of the scope.
fixy_neg_compile_test(neg_fp_scope_direct_construction
  "is private within this context"
  "FpScope\\(\\) \\[with foundation::core::FpMode Mode = ")
fixy_neg_compile_test(neg_fp_scope_copy
  "use of deleted function"
  "a scope restores the register of one thread, one time")
fixy_neg_compile_test(neg_fp_scope_ref_returned
  "no matching function for call to .with_fp_scope<foundation::core::kFpModeIeee>"
  "required for the satisfaction of .BorrowsOnlyFromCalls<")
# The door run_in_fp_mode gives its body no scope, and it returns no borrow of
# a part of the body.
fixy_neg_compile_test(neg_fp_mode_body_takes_the_scope
  "no matching function for call to .run_in_fp_mode<foundation::core::kFpModeIeee>"
  "required for the satisfaction of .LentNothrowCall<")
fixy_neg_compile_test(neg_fp_mode_result_borrows_the_body
  "no matching function for call to .run_in_fp_mode<foundation::core::kFpModeIeee>"
  "required for the satisfaction of .BorrowsNoPart<"
  "error: this function gives back a borrow of the capture kept, and that object ends with the frame")
# No argument and no capture of a body of the door can keep a borrow of a local of the
# body, and the result borrows no part of an argument that moves in.
# test_moved_argument moves an object with a View into the door.
fixy_neg_compile_test(neg_fp_mode_argument_keeps_a_view
  "use of deleted function .void foundation::os::run_in_fp_mode\\(Body&&, Arguments&& \\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame.*same holds for an argument that the door forwards")
fixy_neg_compile_test(neg_fp_mode_body_stores_a_view
  "use of deleted function .void foundation::os::run_in_fp_mode\\(Body&&, Arguments&& \\.\\.\\.\\)"
  "a body of a frame door stores no borrow outside the frame: capture a View or a Ref by value")
fixy_neg_compile_test(neg_fp_mode_result_borrows_a_moved_argument
  "use of deleted function .void foundation::os::run_in_fp_mode\\(Body&&, Arguments&& \\.\\.\\.\\)"
  "the result of the body can borrow a part of an argument that the caller gives as an rvalue")
# The door run_in_fp_control runs the jobs of a pool, so it takes only a closure that the
# base wrote (FpJobBody).  Each unit with a pool shows that the closures of the pool pass.
fixy_neg_compile_test(neg_fp_control_body_of_a_caller
  "use of deleted function .void foundation::os::run_in_fp_control\\(FpControlWord, const Body&, Arguments& \\.\\.\\.\\)"
  "run_in_fp_control runs the job of a pool, and only a closure of the base is such a body")
fixy_neg_compile_test(neg_fp_control_body_in_a_call_ref
  "use of deleted function .void foundation::os::run_in_fp_control\\(FpControlWord, const Body&, Arguments& \\.\\.\\.\\)"
  "run_in_fp_control runs the job of a pool, and only a closure of the base is such a body")

# The Kernel context: the brand of its thread, the FP mode of its register,
# and the empty row.  A kernel reads no clock and allocates nothing.  The
# context comes only from a live FP scope, so a body of the scope gives no
# context back, and no code builds its source directly.  test_kernel_context
# runs a kernel over a View, a mutable View and a strided view under each
# mode, and it dies when a context reaches another thread or runs under an
# inner scope, and when a scope reads its register after a foreign write.
fixy_test(test_kernel_context)
fixy_neg_compile_test(neg_kernel_ctx_reads_a_clock
  "no matching function for call to .mint_clock_reader<foundation::algebra::lattices::ClockSource::Monotonic>\\(const \\{anonymous\\}::KernelCtx&\\)"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Nondet>.")
fixy_neg_compile_test(neg_kernel_ctx_allocates
  "no matching function for call to .mint_from_ctx<foundation::effects::Effect::Alloc>\\(const \\{anonymous\\}::KernelCtx&\\)"
  "required for the satisfaction of .CtxOwnsCapability<Ctx, E>.")
fixy_neg_compile_test(neg_kernel_ctx_from_moved_scope
  "use of deleted function"
  "a kernel context holds the address of its scope")
fixy_neg_compile_test(neg_kernel_ctx_returned_past_its_scope
  "no matching function for call to .with_fp_scope<foundation::core::kFpModeFlushToZero>"
  "required for the satisfaction of .BorrowsOnlyFromCalls<")
fixy_neg_compile_test(neg_kernel_ctx_direct_construction
  "is private within this context"
  "KernelSource\\(const foundation::os::FpScope<[^>]*>&, foundation::core::ThreadIdentity\\)")
fixy_neg_compile_test(neg_kernel_ctx_from_a_word
  "no matching function for call to .mint_kernel_context<\\{anonymous\\}::KernelBrand>\\(const foundation::os::FpControlWord&\\)."
  "is not derived from .const foundation::os::FpScope<")
# A kernel takes the token of one call, and only run_kernel makes a token,
# after the check of the context.  A direct call of a kernel with its
# context does not compile, and a token has no copy that could live past its
# call.
fixy_neg_compile_test(neg_kernel_direct_call_skips_run_kernel
  "invalid initialization of reference of type .const \\{anonymous\\}::KernelCall&."
  "from expression of type")
fixy_neg_compile_test(neg_kernel_call_copy
  "use of deleted function .foundation::effects::KernelCall<Brand, Mode>::KernelCall\\(const foundation::effects::KernelCall<Brand, Mode>&\\)"
  "a token names one call of run_kernel, and a copy can live past the call")

# The observation sink of fixy/os/TimingSink.h.  A body writes it with mark
# and span, with no context, and only a context whose row holds Nondet reads
# it.  test_observe_timing_sink runs a kernel that marks and spans a sink,
# reads the slots under the test context, and dies when another thread
# marks.  The fixtures refuse a read with no tag, a read in a kernel, a sink
# of no slot and a copy of a span.
fixy_test(test_observe_timing_sink)
fixy_neg_compile_test(neg_timing_sink_read_without_nondet_tag
  "no matching function for call to .fixy::observe::TimingSink<2>::read\\(foundation::core::StaticIndex<0>\\)."
  "candidate expects 2 arguments, 1 provided")
fixy_neg_compile_test(neg_timing_sink_read_in_a_kernel
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::Nondet>\\("
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>.")
fixy_neg_compile_test(neg_timing_sink_zero_slots
  "no matching function for call to .mint_timing_sink<0>\\(\\)."
  "required for the satisfaction of .IsTimingSlotCount<Slots>. \\[with Slots = 0\\]")
fixy_neg_compile_test(neg_timing_sink_span_copy
  "use of deleted function .fixy::observe::TimingSink<Slots>::Span::Span\\(const fixy::observe::TimingSink<Slots>::Span&\\)"
  "a span ends one time, in the scope of its start")

# test_os_cache_lines writes the lines of a run out of the caches, for each place of the ends of the
# run in a line, and no byte changes.
fixy_test(test_os_cache_lines)

# test_os_spin_hint reads the arms of a core from its feature words, and it
# waits on a word with each arm of the core of the run.  A store of a second
# thread ends each wait before its deadline, and a deadline ends a wait on a
# word that does not change.
fixy_test(test_os_spin_hint)

# test_os_spin_budget computes the rate of a counter from fixed counts, and it
# converts a budget to ticks with no overflow.  A budget of zero and the
# largest budget give the same values of one stream, bit for bit.  A deadline
# reads the counter, so it takes the bare tag of Nondet, and only a context
# whose row holds Nondet gives the tag.
fixy_test(test_os_spin_budget)
# test_os_wake_probe reads the wait facts of the process: the pause and the
# steal of the start-up hook, one probe of the wake cost, and the measured wake
# of a host profile, which replaces the probe.
fixy_test(test_os_wake_probe)
# test_start_order reads, in the constructor of a static object, the rate of
# the counter and the cache of released spans: each start step of
# foundation/StartOrder.h runs before a constructor with no priority.
fixy_test(test_start_order)
fixy_neg_compile_test(neg_spin_deadline_from_the_foreground
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::Nondet>\\("
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>.")
fixy_neg_compile_test(neg_spin_deadline_read_in_a_kernel
  "no matching function for call to .extract_bare_from_ctx<foundation::effects::Effect::Nondet>\\("
  "required for the satisfaction of .CtxOwnsCapability<CtxT, E>.")
# A predicate of spin_until that holds a token by value: the linear twin of
# the spin refuses it at the call with its reason.
fixy_neg_compile_test(neg_spin_until_predicate_holds_a_linear_value
  "use of deleted function .void fixy::time::spin_until\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# test_os_sanitizer_routes closes a descriptor through the door in one
# thread, and closes the next descriptor with the same number through the C
# library in a second thread.  It also unmaps a region through the door in
# one thread, and writes to a new map of the same range in a second thread.
# Under the tsan preset the routes of the primitive clear the state of the
# number and the shadow of the range, so the sanitizer reports no race.
fixy_test(test_os_sanitizer_routes)
# test_os_thread_name names two threads through prctl of the C library, and
# then two threads through the thread door of fixy/os/ThreadTasks.h, each in
# a child.  Under the tsan and the asan preset the sanitizer names the
# threads in its report or in its description of a block, and in each other
# build each thread reads its name back.
fixy_test(test_os_thread_name)
fixy_neg_compile_test(neg_futex_wait_from_the_foreground
  "no matching function for call to .wait"
  "required for the satisfaction of .CtxMayUseFutex<Ctx>.")
# Block is a wait in the kernel only.  A futex wait carries it, so a context
# that owns Nondet and no Block cannot wait.  A spin never carries Block: a
# spin that ends at a budget carries Nondet, and a spin with no exit
# carries Div.
fixy_neg_compile_test(neg_futex_wait_under_nondet_ctx
  "no matching function for call to .wait"
  "required for the satisfaction of .CtxMayUseFutex<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Nondet> >\\]")
fixy_neg_compile_test(neg_fn_bounded_spin_row_under_foreground_ctx
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::Nondet>. R2 = foundation::effects::Row<>")
fixy_neg_compile_test(neg_fn_spin_pause_row_under_nondet_ctx
  "required for the satisfaction of .CtxAdmits<Ctx, fixy::binding_row_t<F> >."
  "R1 = foundation::effects::Row<foundation::effects::Effect::Div>. R2 = foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Nondet>")
# A holder of a const word sees only what a write shows, so no wait that a wake can end
# takes one.
fixy_neg_compile_test(neg_futex_wait_on_a_const_word
  "no matching function for call to .wait.const fixy::TestRunnerCtx&, const fixy::futex::FutexWord&, int"
  "cannot convert .word. .type .const fixy::futex::FutexWord. .*to type .fixy::futex::FutexWord&.")
fixy_neg_compile_test(neg_futex_wake_from_the_foreground
  "no matching function for call to .wake_all"
  "required for the satisfaction of .CtxMayUseFutex<Ctx>.")
# A state word holds only the states of a scoped enum of 32 bits, so a raw
# number and a narrow enum do not compile.
fixy_neg_compile_test(neg_futex_state_word_takes_no_number
  "cannot convert .*uint32_t.* to .DoorState."
  "neg_futex_state_word_takes_no_number\\.cpp:[0-9]+:[0-9]+: error")
fixy_neg_compile_test(neg_futex_state_word_of_a_narrow_enum
  "template constraint failure for .template<class State> +requires +FutexState<State> class fixy::futex::StateWord."
  "required for the satisfaction of .FutexState<State>. \\[with State = NarrowState\\]")
fixy_neg_compile_test(neg_futex_deadline_of_another_clock
  "no matching function for call to .fixy::futex::Deadline::after"
  "required for the satisfaction of .MonotonicClockReader<Clock>.")

# The fork that starts one thread per child.  A child pack that is not a
# declared partition of the parent, and a context whose row has no Bg
# effect, are refused at the door.  The satisfaction notes name the fit of
# the fork and the conjunct that evaluated false.
fixy_neg_compile_test(neg_permission_fork_pack_does_not_partition
  "constraints not satisfied"
  "satisfaction of .CtxFitsPermissionFork<Ctx, Parent, Children \\.\\.\\.>."
  "satisfaction of .CtxFitsPermissionForkInline<Ctx, Parent, Children \\.\\.\\.>."
  "no operand of the disjunction is satisfied")
fixy_neg_compile_test(neg_permission_fork_without_bg
  "constraints not satisfied"
  "satisfaction of .CtxFitsPermissionFork<Ctx, Parent, Children \\.\\.\\.>."
  "satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Bg>.")
fixy_neg_compile_test(neg_permission_fork_without_alloc
  "constraints not satisfied"
  "satisfaction of .CtxFitsPermissionFork<Ctx, Parent, Children \\.\\.\\.>."
  "satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Alloc>.")
# A body of the fork on threads that keeps a View in a capture, and a body
# that holds a token by value: the storing twin and the linear twin of the
# fork refuse them with their reasons.
fixy_neg_compile_test(neg_permission_fork_threads_body_stores_a_borrow
  "use of deleted function .void fixy::concurrent::mint_permission_fork\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_permission_fork_threads_body_holds_a_linear_value
  "use of deleted function .void fixy::concurrent::mint_permission_fork\\("
  "the body holds a linear value by value, and the door calls it with no consume")
# The value of a body of the fork on threads is Sendable, so it is no loan through
# which one can write.
fixy_neg_compile_test(neg_permission_fork_body_gives_an_owner_thread_value
  "no matching function for call to .mint_permission_fork<"
  "required for the satisfaction of .ForkBodyValuesCross<Ctx, Site, Brand, ")
fixy_neg_compile_test(neg_permission_fork_body_gives_a_writable_loan
  "no matching function for call to .mint_permission_fork<"
  "required for the satisfaction of .ForkBodyValuesCross<Ctx, Site, Brand, ")

# The body of the fork is a private member of PermissionForkThreads, and
# the mint is its only friend: no other scope calls it, derives from the
# class to reach it, or takes its address.
fixy_neg_compile_test(neg_permission_fork_threads_body_is_private
  "is private within this context"
  "PermissionForkThreads::run_")
fixy_neg_compile_test(neg_permission_fork_threads_derived_look_alike
  "cannot derive from .final. base"
  "PermissionForkThreads")
fixy_neg_compile_test(neg_permission_fork_threads_body_address
  "is private within this context"
  "PermissionForkThreads::run_")

# test_parallelism_rule asks the cost model the questions whose answers
# hold on any host: the tier boundaries, the sequential answer inside L2,
# the factor ladder and the container cap.
fixy_test(test_parallelism_rule)
# A read of the facts of the host takes the bare tag of Nondet.
fixy_neg_compile_test(neg_parallelism_rule_host_facts_with_no_tag
  "no matching function for call to .*host_facts\\(\\)"
  "candidate expects 1 argument, 0 provided")

# Every second regex is text the compiler emits and the fixture source
# does not: the signature of a private member with its template
# arguments, a candidate-arity line, a constraint note naming the concept,
# or a sentence from the header's own static_assert.  So no fixture can
# satisfy its own gate by echoing itself.

# Design notes 1 and 3 of fixy/os/SpinLock.h: a gate has no lock, no try
# and no unlock of its own, and its doors are the way in and out.  A public
# door beside them would let a caller acquire with no context, or release a
# gate that it does not hold.
fixy_neg_compile_test(neg_spin_lock_door_is_private
  "has no member named .lock."
  "fixy::spin::Gate<\\{anonymous\\}::GateTag, foundation::algebra::lattices::WaitStrategy::BoundedSpin, \\(fixy::GateLevel\\)1>")

fixy_neg_compile_test(neg_spin_try_lock_door_is_private
  "has no member named .try_lock."
  "fixy::spin::Gate<\\{anonymous\\}::GateTag, foundation::algebra::lattices::WaitStrategy::BoundedSpin, \\(fixy::GateLevel\\)1>")

fixy_neg_compile_test(neg_spin_unlock_door_is_private
  "has no member named .unlock."
  "fixy::spin::Gate<\\{anonymous\\}::GateTag, foundation::algebra::lattices::WaitStrategy::BoundedSpin, \\(fixy::GateLevel\\)1>")

# Design note 2, the spin side: a holder must not make a system call or
# sleep inside the section.  The background context in the fixture owns
# Div, so only its IO and Block close the spin gate.  A cold init context
# owns IO and no Div, and the spin gate refuses it as well.
fixy_neg_compile_test(neg_spin_gate_under_init_ctx
  "no operand of the disjunction is satisfied"
  "required for the satisfaction of .CtxMayAcquire<CtxT, Strategy>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<")

fixy_neg_compile_test(neg_spin_gate_under_bg_ctx
  "no operand of the disjunction is satisfied"
  "required for the satisfaction of .CtxMayAcquire<CtxT, Strategy>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Div> >; Strategy = foundation::algebra::lattices::WaitStrategy::BoundedSpin\\]")

fixy_neg_compile_test(neg_spin_gate_without_permission
  "no matching function for call to .fixy::spin::Gate<\\{anonymous\\}::GateTag, foundation::algebra::lattices::WaitStrategy::BoundedSpin, \\(fixy::GateLevel\\)1>::with\\(\\{anonymous\\}::SpinnerCtx&, "
  "candidate expects 3 arguments, 2 provided")

# Design note 2, the blocking side: a wait on the blocking gate is a block,
# so a context that owns no Block is refused at the door.
fixy_neg_compile_test(neg_blocking_gate_without_block
  "no operand of the disjunction is satisfied"
  "required for the satisfaction of .CtxMayAcquire<CtxT, Strategy>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >; Strategy = foundation::algebra::lattices::WaitStrategy::AcquireWait\\]")

# Design note 8 of fixy/os/SpinLock.h: a body takes gates only in the order
# of their levels.  A body that holds level 2 and takes level 1, a body that
# takes the gate it holds, a body of one object that takes a second object of
# its type, and a body of a gate of fixy that takes a gate of the product
# each get the order refusal.  A body that captures the context of the
# caller gets the refusal of the context twin, a Locked of data that holds a
# context does not compile, and a gate states its level with no default.
fixy_neg_compile_test(neg_locked_takes_a_lower_level
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const & .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(fixy::GateLevel\\)2>, "
  "the context holds a gate whose level is not below the level of this gate")
fixy_neg_compile_test(neg_locked_takes_the_gate_it_holds
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const & .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(fixy::GateLevel\\)1>, "
  "the context holds a gate whose level is not below the level of this gate")
fixy_neg_compile_test(neg_locked_two_objects_of_one_gate_type
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const & .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(fixy::GateLevel\\)1>, "
  "the context holds a gate whose level is not below the level of this gate")
fixy_neg_compile_test(neg_locked_base_gate_takes_a_product_gate
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const & .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Bg, \\(fixy::GateLevel\\)0>, "
  "the context holds a gate whose level is not below the level of this gate")
fixy_neg_compile_test(neg_spin_gate_takes_a_lower_level
  "use of deleted function .void fixy::spin::Gate<Tag, Strategy, Level>::with\\(const CtxT&, foundation::permissions::Permission<Tag, Brand>&, Body&&\\) .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Held<foundation::effects::Test, \\(fixy::GateLevel\\)2>, "
  "the context holds a gate whose level is not below the level of this gate")
fixy_neg_compile_test(neg_locked_body_captures_the_outer_context
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) & .with CtxT = foundation::effects::Ctx<foundation::effects::Bg, "
  "a body of a gate reaches a context that can take a gate, so it could take the next gate with no level of this one")
fixy_neg_compile_test(neg_locked_data_holds_a_context
  "static assertion failed: fixy::spin::Locked<T, Tag, Strategy, Level>: the data reaches a context that can take a gate"
  "neg_locked_data_holds_a_context\\.cpp:23:[0-9]+:   required from here")
fixy_neg_compile_test(neg_locked_with_no_level
  "neg_locked_with_no_level\\.cpp:14:[0-9]+: error: wrong number of template arguments \\(2, should be 3\\)"
  "fixy::spin::BlockingLocked")
fixy_neg_compile_test(neg_locked_guard_form_is_gone
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::lock\\(const CtxT&\\) const"
  "a guard of a lock leaves the outer context in scope beside it, so the next gate in that scope would read no level")

# Design note 7 of fixy/os/SpinLock.h: a Locked owns its data.  No code reads
# the data with no door, no body gives the lent reference out, only the
# owner that the mark of the tag names calls the door with no context, and
# no code takes a bare lock by hand.
fixy_neg_compile_test(neg_locked_read_with_no_guard
  "is private within this context"
  "data_")
fixy_neg_compile_test(neg_locked_body_gives_the_data_out
  "use of deleted function"
  "the result of a body of a lock leaves the lock, so it holds no reference and no address")
fixy_neg_compile_test(neg_locked_try_body_gives_the_data_out
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::try_with\\(const CtxT&, Body&&\\) &"
  "the result of a body of a lock leaves the lock, so it holds no reference and no address")
# A lock holds no linear value: the constraint HoldsNoLinearValue on the
# template head of Locked, of its aliases and of SharedLocked refuses the name of
# a lock of a holder of a linear token.
fixy_neg_compile_test(neg_blocking_locked_of_a_linear_holder
  "neg_blocking_locked_of_a_linear_holder\\.cpp:27:[0-9]+: error: template constraint failure"
  "HoldsNoLinearValue")
fixy_neg_compile_test(neg_shared_locked_of_a_linear_holder
  "neg_shared_locked_of_a_linear_holder\\.cpp:28:[0-9]+: error: template constraint failure"
  "HoldsNoLinearValue")
# The read door of a const Locked gives each refused body the reason of its
# twin: a result that holds a borrow, a linear value by value, and a borrow
# that the body stores outside the lock.  The door of a Locked gives the
# reason of the linear twin too.
fixy_neg_compile_test(neg_locked_read_body_gives_the_data_out
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const &"
  "the result of a body of a lock leaves the lock, so it holds no reference and no address")
fixy_neg_compile_test(neg_locked_read_body_holds_a_linear_value
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_locked_read_body_keeps_a_ref_of_the_data
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) const &"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_locked_body_holds_a_linear_value
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
# A body that holds a linear value and gives a borrow, or that holds a linear
# value and reaches a held side, gets the reason of the linear twin alone: the
# twin of the result and the twin of the side state that the body holds no
# linear value, so no call meets two twins.
fixy_neg_compile_test(neg_locked_linear_body_gives_the_data_out
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_linear_body_gives_its_end_out
  "use of deleted function .void fixy::concurrent::with_producer\\(SpscSplit<Owner, Brand>&, ProducerToken<Owner, Brand>&, Body&&\\)"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spsc_ends_held_linear_body_reaches_a_side
  "use of deleted function .void fixy::concurrent::SpscHeldSide<Owner, Side, Proof>::with_end\\(const Proof&, Body&&\\) &"
  "the body holds a linear value by value, and the door calls it with no consume")
# A body of a Locked that keeps a Ref of the data in a capture binds to the
# store twin: the Ref would name the data after the unlock.
fixy_neg_compile_test(neg_locked_body_keeps_a_ref_of_the_data
  "use of deleted function .void fixy::spin::Locked<T, Tag, Strategy, Level>::with\\(const CtxT&, Body&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_locked_start_or_end_door_of_another_class
  "is private within this context"
  "with_at_owner_start_or_end")
fixy_neg_compile_test(neg_locked_bare_lock_door_is_private
  "is private within this context"
  "fixy::spin::UnwitnessedBlockingLock::try_lock\\(\\)")
fixy_neg_compile_test(neg_shared_locked_read_body_gives_the_data_out
  "use of deleted function"
  "the result of a body of a lock leaves the lock, so it holds no reference and no address")
fixy_neg_compile_test(neg_shared_locked_end_of_data_that_stays
  "neg_shared_locked_end_of_data_that_stays\\.cpp:27:[0-9]+: error: no matching function for call to .fixy::SharedLocked<int, .*::end_lock\\("
  "required for the satisfaction of .LeavesLock<T>. .with T = int.")
# The value that leave_lock gives holds no borrow, so the lock of data that
# gives a View of what it keeps has no end.
fixy_neg_compile_test(neg_shared_locked_end_gives_a_view
  "no matching function for call to .fixy::SharedLocked<.anonymous.::LeavesAView, .*::end_lock\\("
  "nested requirement .BorrowsOnlyFromCalls<decltype \\(data.leave_lock\\(key\\)\\)>. is not satisfied")

fixy_neg_compile_test(neg_blocking_gate_without_permission
  "no matching function for call to .fixy::spin::Gate<\\{anonymous\\}::GateTag, foundation::algebra::lattices::WaitStrategy::AcquireWait, \\(fixy::GateLevel\\)1>::with\\(\\{anonymous\\}::BgLoadCtx&, "
  "candidate expects 3 arguments, 2 provided")

# Deviation 1 of fixy/concurrent/Spawn.h, and the hole fixy/Throws.h closes: the
# callable here carries the atom at a named exception family.  A check
# that compares against the default specialization alone does not match
# it.
fixy_neg_compile_test(neg_spawn_callable_carries_throws
  "static assertion failed: mint_spawn: a callable.s type carries fixy::atom::ctrl::throws"
  "tears through the join")

# The same refusal when the atom sits in a member of a plain callable,
# where no template argument names it.
fixy_neg_compile_test(neg_spawn_callable_member_carries_throws
  "static assertion failed: mint_spawn: a callable.s type carries fixy::atom::ctrl::throws"
  "tears through the join")

# A spawn that no join ties to the frame has to say why.
fixy_neg_compile_test(neg_spawn_empty_rationale
  "static assertion failed: detach_with<\"\"> rejected"
  "enumerates every legitimate detach across the codebase")

# canonicalize_for gates on the two axes a content hash depends on.
fixy_neg_compile_test(neg_canonicalize_for_non_bitexact_spec
  "static assertion failed: fixy::fp::canonicalize_for<Spec> requires"
  "the content hash of the value is not portable")

# The tensor-core tier is not bit-exact for FP16 and BF16 fragments, so
# the gate refuses it as well.
fixy_neg_compile_test(neg_canonicalize_for_tensor_core_spec
  "static assertion failed: fixy::fp::canonicalize_for<Spec> requires ReductionDeterminism::BITEXACT_STRICT for the float"
  "the content hash of the value is not portable")

fixy_neg_compile_test(neg_canonicalize_for_wrong_rounding
  "static assertion failed: fixy::fp::canonicalize_for<Spec> requires RoundingMode::RN"
  "a rounding mode no default kernel")

# The HS14 floor for the two new mints: two fixtures each.  mint_spawn is
# floored by the throws gate above and by the context gate here;
# mint_parallel_for by its context gate and by its body signature.
fixy_neg_compile_test(neg_spawn_mint_spawn_ctx_lacks_bg
  "no matching function for call to .mint_spawn<fixy::spawn::BodyCoupling::Independent, \\{anonymous\\}::Left, \\{anonymous\\}::Right>\\("
  "required for the satisfaction of .CtxFitsSpawn<Ctx, Parent, Brand, foundation::reflect::Pack<[A-Za-z_]+ \\.\\.\\.>")

# The inline arm runs independent bodies one after another, so a body that waits there for
# a sibling never ends.  A spawn refuses each body that reaches an object that two threads
# can write, and it names the capture and the cures.  A body that owns the end of a channel
# is refused with each coupling.
fixy_neg_compile_test(neg_spawn_independent_body_captures_an_atomic
  "mint_spawn: the body captures `ping` .field __ping, type foundation::core::Atomic<int>&.*a body that waits there for a sibling never ends"
  "Give a count or a sum back as the value of the body\\. .* takes a thread of its own: state WaitOnEachOther at a spawn")
fixy_neg_compile_test(neg_spawn_independent_body_captures_a_holder_of_an_atomic
  "mint_spawn: the body captures `signals` .field __signals, type .*Signals&"
  "The first part that refuses it: foundation::core::Atomic<int>")
fixy_neg_compile_test(neg_spawn_bodies_own_the_ends_of_a_channel
  "use of deleted function .void fixy::spawn::mint_spawn\\("
  "a body of a spawn holds a linear value by value, such as the end of a channel, and a spawn calls its bodies with no consume")
# The arm of a spawn changes with the budget and with the caches of the host,
# so a spawn states whether its bodies wait on each other, with no default.
fixy_neg_compile_test(neg_spawn_mint_spawn_no_coupling
  "no matching function for call to .mint_spawn<\\{anonymous\\}::Left, \\{anonymous\\}::Right>\\("
  "BodyCoupling")

# The door of a test runs a spawn on the facts of a host that the test
# gives, so its second context must own Test and its first context must own
# Bg.
fixy_neg_compile_test(neg_spawn_mint_spawn_on_host_needs_test_ctx
  "no matching function for call to .mint_spawn_on_host<fixy::spawn::BodyCoupling::WaitOnEachOther, \\{anonymous\\}::Left, \\{anonymous\\}::Right>\\("
  "required for the satisfaction of .CtxOwnsCapability<TestCtx, foundation::effects::Effect::Test>.")
fixy_neg_compile_test(neg_spawn_mint_spawn_on_host_ctx_lacks_bg
  "no matching function for call to .mint_spawn_on_host<fixy::spawn::BodyCoupling::WaitOnEachOther, \\{anonymous\\}::Left, \\{anonymous\\}::Right>\\("
  "required for the satisfaction of .CtxFitsSpawn<Ctx, Parent, Brand, ChildrenPack, CallablesPack>.")

fixy_neg_compile_test(neg_spawn_mint_parallel_for_ctx_lacks_bg
  "no operand of the disjunction is satisfied"
  "required for the satisfaction of .CtxRunsParts<Parts, Ctx>. \\[with Parts = fixy::spawn::WaitingParts; Ctx = foundation::effects::Ctx<foundation::effects::Test,")

# The count of workers of a parallel loop changes with the budget and with
# the caches of the host, so a loop states whether its shards wait on each
# other through its parts, with no default.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_no_coupling
  "no matching function for call to .mint_parallel_for<2>\\("
  "candidate expects 6 arguments, 5 provided")

# Deviation 4: recombine needs every shard back, so a body that consumes
# its shard is refused.  A body gets the ViewMut of its shard, and no body
# names a region.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_body_consumes_shard
  "static assertion failed: a body that consumes its shard must be refused"
  "LentNothrowCall<Body&, typename fixy::spawn::detail::shard_run<T, foundation::permissions::Slice<Whole, 0, N, foundation::permissions::Unsplit>, is_const_v<T> >::type, fixy::spawn::ShardPlace<N>, fixy::spawn::read_run_t<Inputs>& \\.\\.\\.>. \\[with Body = <unnamed>::ConsumingBody")
# The body of the old form takes the region of its shard by reference, and
# the gate refuses it: a body that held the region could open a second door
# of its run.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_body_takes_region
  "no matching function for call to .mint_parallel_for<2>\\(.*RegionBody\\)"
  "LentNothrowCall<Body&, typename fixy::spawn::detail::shard_run<T, foundation::permissions::Slice<Whole, 0, N, foundation::permissions::Unsplit>, is_const_v<T> >::type, fixy::spawn::ShardPlace<N>, fixy::spawn::read_run_t<Inputs>& \\.\\.\\.>. \\[with Body = <unnamed>::RegionBody")

# The fan-out of mint_parallel_for is a private member of
# ParallelForRunner, and the mint is its only friend: no other scope calls
# it or derives from the runner to reach it.
fixy_neg_compile_test(neg_spawn_parallel_for_runner_is_private
  "is private within this context"
  "ParallelForRunner::run_workers_")
fixy_neg_compile_test(neg_spawn_parallel_for_runner_derived_look_alike
  "cannot derive from .final. base"
  "ParallelForRunner")

# The fan-out runner checks the background capability of waiting parts
# again, so a fixture with more than one shard is refused even without the
# check on the door.  With one shard the runner is never reached, and the
# door is the only check.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_one_shard_ctx_lacks_bg
  "no matching function for call to .mint_parallel_for<1>"
  "required for the satisfaction of .CtxRunsParts<Parts, Ctx>. \\[with Parts = fixy::spawn::WaitingParts; Ctx = foundation::effects::Ctx<foundation::effects::Test,")
# Without each check below, the call passes the door and fails later,
# inside the split or the fan-out.  Each fixture names the door and the
# conjunct that fails, so it tells the two apart.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_zero_shards
  "no matching function for call to .mint_parallel_for<0>"
  "the expression .N > 0 \\[with N = 0\\]. evaluated to .false.")
fixy_neg_compile_test(neg_spawn_mint_parallel_for_ctx_refuses_row
  "no matching function for call to .mint_parallel_for<2>"
  "required for the satisfaction of .CtxAdmitsPermission<Whole, Ctx>. \\[with Whole = <unnamed>::IoRegion")
fixy_neg_compile_test(neg_spawn_mint_parallel_for_body_not_copyable
  "use of deleted function .void fixy::spawn::mint_parallel_for\\(.*Body = .*MoveOnlyBody"
  "the loop calls copies of its body, so the body must copy")
# A body that holds a token by value: the linear twin of the door refuses it
# at the call with its reason, also with one shard, where no copy refuses it.
fixy_neg_compile_test(neg_spawn_mint_parallel_for_body_holds_a_linear_value
  "use of deleted function .void fixy::spawn::mint_parallel_for\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_spawn_parallel_for_n_body_does_not_copy
  "use of deleted function .void fixy::spawn::mint_parallel_for_n\\("
  "the loop calls copies of its body, so the body must copy")

# The door of a test gives the threads of waiting parts options, so its
# context must own Test.  Independent parts run on a host, and the caller
# parks on the latches of the pool, so their context must own Block.
fixy_neg_compile_test(neg_spawn_waiting_parts_with_options_needs_test_ctx
  "no matching function for call to .waiting_parts_with_options\\("
  "required for the satisfaction of .CtxOwnsCapability<TestCtx, foundation::effects::Effect::Test>. \\[with TestCtx = foundation::effects::Ctx<foundation::effects::Bg,")
fixy_neg_compile_test(neg_spawn_independent_parts_ctx_lacks_block
  "no matching function for call to .mint_parallel_for<2>\\("
  "required for the satisfaction of .CtxRunsParts<Parts, Ctx>. \\[with Parts = fixy::spawn::IndependentParts<fixy::concurrent::PoolHost<1, 1> >; Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")

# ── The two Qtt discipline recognisers, armed ─────────────────────────
#
# Both recognisers of fixy/Qtt.h are structural: one reflection query
# recognises each grade of Qtt, and the linear marker of
# foundation/Linear.h names each linear type.  A recogniser that answers
# false for each type lets Affine<Linear<int>> compile for a release, and
# an exactly-once obligation then becomes at-most-once.  These four
# fixtures hold both recognisers: each names one composition that the
# gates must refuse, and the second regex is the compiler's rendering of
# the instantiation, which the fixture source never spells.
fixy_neg_compile_test(neg_qtt_affine_over_linear
  "Affine<Token> over a consume-disciplined token is unsound"
  "QttGrade\\{0, 1\\}, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}")

fixy_neg_compile_test(neg_qtt_linear_over_linear
  "Linear<Token> over an already-linear token is redundant"
  "QttGrade\\{1, 1\\}, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}")

fixy_neg_compile_test(neg_qtt_linear_over_permission
  "Linear<Token> over an already-linear token is redundant"
  "QttGrade\\{1, 1\\}, foundation::permissions::Permission")

fixy_neg_compile_test(neg_qtt_affine_over_permission
  "Affine<Token> over a consume-disciplined token is unsound"
  "QttGrade\\{0, 1\\}, foundation::permissions::Permission")

# The clause of each mint of a wrapper refuses the payload at the call, so the
# error names the call and the concept, not the assertion of the class body.
# The third fixture gives mint_affine an lvalue of a payload that cannot copy.
fixy_neg_compile_test(neg_qtt_mint_affine_over_linear
  "no matching function for call to .mint_affine<fixy::Linear<int> >\\(fixy::Linear<int>\\)."
  "required for the satisfaction of .AffineMintable<T, Args ...>. \\[with T = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>")

fixy_neg_compile_test(neg_qtt_mint_linear_over_linear
  "no matching function for call to .mint_linear<fixy::Linear<int> >\\(fixy::Linear<int>\\)."
  "required for the satisfaction of .LinearMintable<T, Args ...>. \\[with T = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>")

fixy_neg_compile_test(neg_qtt_mint_affine_copies_a_move_only_value
  "no matching function for call to .mint_affine<.anonymous.::SoleHandle>\\(.anonymous.::SoleHandle&\\)."
  "required for the satisfaction of .AffineMintable<T, Args ...>. \\[with T = <unnamed>::SoleHandle. Args = .<unnamed>::SoleHandle&.\\]")

# The erased grade names a value that no run time reads, so no wrapper
# holds a value at it.  A value moved to grade 0 does not compile.
fixy_neg_compile_test(neg_qtt_value_at_erased_grade
  "template constraint failure for .template<auto Grade, class T> +requires +IsConsumeBound<Grade> class fixy::Qtt."
  "required for the satisfaction of .IsConsumeBound<Grade>. \\[with Grade = foundation::algebra::lattices::QttGrade\\{0, 0\\}\\]")

# The move assignment of the wrapper is user-provided, so the wrapper is
# not trivially copyable, and std::bit_cast builds no Linear from bytes.
fixy_neg_compile_test(neg_linear_forged_by_bit_cast
  "no matching function for call to .bit_cast<fixy::Linear<int> >\\(int\\)."
  "is_trivially_copyable_v<_To>")

# The Choice family reads the linear marker of foundation/Linear.h.  An
# Option or a Result of a linear payload takes the owning form, has no
# value_or() and no loop, and gives a linear error only through the rvalue
# err().
fixy_neg_compile_test(neg_core_option_reads_the_linear_marker
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::core::fatal")
# The rule must-consume knows that a move empties the source Option, so it
# refuses the expect() of the source at compile time.
fixy_neg_compile_test(neg_core_option_expect_after_move
  "a door that needs a full linear sum runs on a sum that each path shows empty"
  "read_twice: source \\(foundation::core::Option<.*HoldsLinear>\\) expect")
fixy_neg_compile_test(neg_core_option_linear_cursor_moves_out
  "neg_core_option_linear_cursor_moves_out\\.cpp:14:[0-9]+: error: use of deleted function .void foundation::core::Option<T>::begin\\(\\) const &"
  "a loop over an owning Option counts no lend of its payload")
fixy_neg_compile_test(neg_core_option_linear_value_or_drops_fallback
  "no matching function for call to .foundation::core::Option<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >::value_or"
  "required for the satisfaction of .DroppablePayload<T>.")
fixy_neg_compile_test(neg_core_result_linear_value_or_drops_fallback
  "no matching function for call to .foundation::core::Result<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, .anonymous.::Refusal>::value_or"
  "required for the satisfaction of .DroppablePayload<T>.")
fixy_neg_compile_test(neg_core_result_linear_error_copied
  "passing .const foundation::core::Result<int, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >. as .this. argument discards qualifiers"
  "in call to .constexpr foundation::core::Option<E> foundation::core::Result<T, E>::err\\(\\) && requires !\\(DroppablePayload<E>\\)")
fixy_neg_compile_test(neg_core_option_ok_or_linear_error
  "no matching function for call to .foundation::core::Option<int>::ok_or\\(fixy::Linear<int>\\)."
  "required for the satisfaction of .DroppablePayload<E>. \\[with E = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>\\]")
fixy_neg_compile_test(neg_core_result_ok_drops_linear_error
  "no matching function for call to .foundation::core::Result<int, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >::ok\\(\\)."
  "required for the satisfaction of .DroppablePayload<E>. \\[with E = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>\\]")
fixy_neg_compile_test(neg_core_result_err_drops_linear_value
  "no matching function for call to .foundation::core::Result<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, long int> >::err\\(\\)."
  "required for the satisfaction of .DroppablePayload<T>. \\[with T = fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>\\]")

# A Record with a linear part is linear: it does not copy, and a binding by
# value of an lvalue Record copies the Record, so it does not compile.
fixy_test(test_core_record_linear)

fixy_neg_compile_test(neg_core_record_linear_copied
  "use of deleted function .foundation::core::Record<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, int>::Record\\(const foundation::core::Record<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, int>&\\)."
  "use of deleted function .foundation::core::detail::RecordCells<std::integer_sequence<long unsigned int, 0, 1>, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, int>::RecordCells\\(const"
  "use of deleted function .foundation::core::detail::RecordCell<0, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, false, false>::RecordCell\\(const"
  "Linear<T> and Affine<T> are move-only. use std::move or drop\\(\\)")
fixy_neg_compile_test(neg_core_record_linear_binding_of_lvalue
  "use of deleted function .foundation::core::Record<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >::Record\\(const foundation::core::Record<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >&\\)."
  "use of deleted function .foundation::core::detail::RecordCells<std::integer_sequence<long unsigned int, 0>, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int> >::RecordCells\\(const"
  "use of deleted function .foundation::core::detail::RecordCell<0, fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, int>, false, false>::RecordCell\\(const"
  "Linear<T> and Affine<T> are move-only. use std::move or drop\\(\\)")

# ── Brands: identity per mint ────────────────────────────────────────
#
# A region carries the brand of the permission it was built from, and a
# view or a borrow carries its carrier's brand or a fresh one per mint
# site.  Each fixture names one thing the brand refuses, and its second
# regex is the compiler's own rendering of the refusal: the two closure
# types one Brand parameter was deduced to, the constraint on a
# constructor that answered false, or the deleted twin's signature.
# Every fixture was proven live by a mutant that removes its mechanism
# and lets it compile.

# Two regions of one tag from two roots are two brands.
fixy_neg_compile_test(neg_brand_owned_region_cross_brand
  "no matching function for call to .same_region\\("
  "deduced conflicting types for parameter .Brand. \\(.foundation::permissions::<lambda\\(\\)>. and .foundation::permissions::<lambda\\(\\)>.\\)")

# The region's tag is the permission's tag.
fixy_neg_compile_test(neg_brand_owned_region_tag_mismatch
  "no matching function for call to .mint_owned_region<int, test_owned_region::Arena, \\{anonymous\\}::Buffer>\\("
  "mismatched types .\\{anonymous\\}::Buffer. and .\\{anonymous\\}::OtherBuffer.")

# Two mints of a view are two brands: the refusal by identity.
fixy_neg_compile_test(neg_brand_scoped_view_cross_brand
  "no matching function for call to .same_minting\\("
  "deduced conflicting types for parameter .Brand. \\(.fixy::<lambda\\(\\)>. and .fixy::<lambda\\(\\)>.\\)")

# No conversion drops the brand of a view.  erase_brand(view) is the one
# door to the erased identity.
fixy_neg_compile_test(neg_scoped_view_erases_implicitly
  "conversion from .ScopedView<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],fixy::<lambda\\(\\)>>."
  "to non-scalar type .ScopedView<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested"
  "neg_scoped_view_erases_implicitly\\.cpp:22:[0-9]+: error")

# A view of a carrier with a named brand takes the brand of the carrier, and
# no conversion drops that brand either.
fixy_neg_compile_test(neg_scoped_view_of_a_named_brand_erases_implicitly
  "conversion from .ScopedView<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],.anonymous.::NamedBrand>."
  "to non-scalar type .ScopedView<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested"
  "neg_scoped_view_of_a_named_brand_erases_implicitly\\.cpp:27:[0-9]+: error")

# The erase door of a view refuses a brand that names a scope brand as a type
# argument, as the door of a Ref does.  A view of a carrier that states a scope
# brand has such a brand.  No view of a scope leaves it on the erased identity.
fixy_neg_compile_test(neg_scoped_view_erase_scope_brand
  "no matching function for call to .erase_brand\\(const fixy::ScopedView<.*ScopeCarrier<foundation::core::<lambda\\(\\)> >, .*Ready, foundation::core::ScopedObjectBrand<foundation::core::<lambda\\(\\)> > >&\\)."
  "required for the satisfaction of .ErasableBrand<Brand>."
  "neg_scoped_view_erase_scope_brand\\.cpp:42:[0-9]+: error")
fixy_neg_compile_test(neg_scoped_view_erase_wrapped_scope_brand
  "no matching function for call to .erase_brand\\(const fixy::ScopedView<.*ScopeCarrier<.*WrapsBrand<foundation::core::<lambda\\(\\)> > >, .*Ready, foundation::core::ScopedObjectBrand<.*WrapsBrand<foundation::core::<lambda\\(\\)> > > >&\\)."
  "required for the satisfaction of .ErasableBrand<Brand>."
  "neg_scoped_view_erase_wrapped_scope_brand\\.cpp:45:[0-9]+: error")

# A view of a temporary carrier: the refusal by value category, which
# is the deleted rvalue twin.
fixy_neg_compile_test(neg_brand_scoped_view_from_temporary_carrier
  "use of deleted function"
  "mint_view\\(const Carrier&&\\)"
  "a view over a temporary carrier outlives it")

# A mint answers with an Option, because it is the one test of the state.  The
# answer is no view, so a caller that tests nothing passes no proof on.
fixy_neg_compile_test(neg_scoped_view_answer_is_no_view
  "no matching function for call to .read_ready\\(foundation::core::Option<fixy::ScopedView<"
  "is not derived from .fixy::ScopedView<")
fixy_neg_compile_test(neg_linear_view_answer_is_no_view
  "no matching function for call to .consume_ready\\(foundation::core::Option<fixy::Qtt<"
  "is not derived from .fixy::LinearScopedView<")

# ── The view mints' state gate ───────────────────────────────────────
#
# A carrier declares one view_ok per state it witnesses, and the pair of
# carrier and tag either reaches one or does not.  That half of the gate
# is CarrierDeclaresViewState, and before it the pair reached only the
# contract predicate: both refusals below arrived from inside the header
# after the call site had chosen the factory, and
# `requires { mint_view<Tag>(c) }` answered true for either one.
#
# Each fixture's second regex names the concept and the pair it was
# checked for, which is text the fixture source never spells.  Removing
# the clause leaves the compile failing on view_ok instead, and the
# second regex then matches nothing.
fixy_neg_compile_test(neg_scoped_view_carrier_declares_no_state
  "no matching function for call to .mint_view<"
  "required for the satisfaction of .CarrierDeclaresViewState<Carrier, Tag>. .with Carrier = .*CarrierWithoutPredicate. Tag = .*Ready")
fixy_neg_compile_test(neg_scoped_view_tag_has_no_predicate
  "no matching function for call to .mint_view<"
  "required for the satisfaction of .CarrierDeclaresViewState<Carrier, Tag>. .with Carrier = .*CarrierOpenOnly. Tag = .*Closed")

# The linear form carries the view further than the scoped one, so it
# spells the same gate rather than inheriting it from the inner call.
fixy_neg_compile_test(neg_scoped_view_linear_carrier_declares_no_state
  "no matching function for call to .mint_linear_view<"
  "required for the satisfaction of .CarrierDeclaresViewState<Carrier, Tag>. .with Carrier = .*CarrierWithoutPredicate. Tag = .*Ready")
fixy_neg_compile_test(neg_scoped_view_linear_tag_has_no_predicate
  "no matching function for call to .mint_linear_view<"
  "required for the satisfaction of .CarrierDeclaresViewState<Carrier, Tag>. .with Carrier = .*CarrierOpenOnly. Tag = .*Closed")

# A caller cannot give a view the brand of a view that it holds: an
# explicit template argument after the tag lands in the pack Refused.
fixy_neg_compile_test(neg_scoped_view_names_held_brand
  "no matching function for call to .mint_view<fixy::detail::sv_test_tag, fixy::detail::sv_test_carrier, HeldBrand>"
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{fixy::detail::sv_test_carrier, ")
fixy_neg_compile_test(neg_linear_view_names_held_brand
  "no matching function for call to .mint_linear_view<fixy::detail::sv_test_tag, fixy::detail::sv_test_carrier, HeldBrand>"
  "the expression .sizeof \\.\\.\\. \\(Refused \\.\\.\\.\\) == 0 \\[with Refused = \\{fixy::detail::sv_test_carrier, ")

# ── Disjointness: one split, one rebuild ──────────────────────────────
#
# The frame door split_in is the one door of a split and of its rebuild.  A
# shard says which split cut it, so the rebuild takes only the shards of its
# own split.  Each fixture below names one thing that the door refuses.

# The headline: a body that gives back the shards of another split, also
# of a second split at the same site of two regions of one type.  The
# shard's own type carries the name of the split, so the Record is not the
# one the rebuild takes.  A value beside the shards holds no borrow of one.
fixy_neg_compile_test(neg_split_in_foreign_shards
  "no matching function for call to .split_in<2>"
  "template argument deduction/substitution failed")
fixy_neg_compile_test(neg_split_in_shards_of_a_second_split_of_one_site
  "no matching function for call to .split_in<2>"
  "template argument deduction/substitution failed")
fixy_neg_compile_test(neg_split_in_borrow_of_a_shard_leaves
  "no matching function for call to .split_in<2>"
  "template argument deduction/substitution failed")

# The name of a split cannot be spelled, so a caller cannot give the shards
# of one split to the rebuild of another split of the same name.
fixy_neg_compile_test(neg_split_in_refuses_spelled_name
  "no matching function for call to .split_in<2, \\{anonymous\\}::HeldName>"
  "sizeof \\.\\.\\. \\(Never \\.\\.\\.\\) == 0 \\[with Never = \\{<unnamed>::HeldName\\}\\]. evaluated to .false.")

# A shard names the count of its split.  One shard of a split of two does
# not combine into the parent, and a split does not give one shard of two.
fixy_neg_compile_test(neg_slice_combine_of_the_first_shard_alone
  "static assertion failed: a split of a permission: the shards are not the full set of one split of the parent"
  "Parent = .anonymous.::Whole. Args = .Permission<Slice<.anonymous.::Whole, 0, 2, .anonymous.::Name>, ")
fixy_neg_compile_test(neg_slice_split_into_a_part_of_the_shards
  "static assertion failed: a split of a permission: the shards are not the full set of one split of the parent"
  "refuse_split_\\(\\) .with Parent = .anonymous.::Whole. Children = \\{foundation::permissions::Slice<.anonymous.::Whole, 0, 2, .anonymous.::Name>\\}")

# ── The row hash reaches every wrapper ────────────────────────────────
#
# foundation/diag/RowHash.h folds the row hash over one shape rather
# than over fifty-two named wrappers, so the property it owes this tree
# is coverage: every wrapper still lands in a slot of its own.  Half the
# wrappers here are aliases for Graded and half are classes over
# graded_facade, and a fold that read the template rather than the shape
# would hand the class half a zero.  The cell lives here rather than in
# test/foundation because foundation must not depend on fixy.
#
# The census reads the classes that its translation unit can see, so it
# includes every public header of include/fixy and include/foundation.
# The list comes from the tree and not from a hand, because a hand-kept
# list did not reach 16 headers of the session layer, and the census never
# saw the decorators, doors and queries that they declare.  The build does
# the glob again, so a header that a later commit adds joins the census,
# and a carrier in it with no row fails the census.
fixy_test(test_row_hash_wrappers)
file(GLOB_RECURSE _census_public_headers CONFIGURE_DEPENDS RELATIVE "${CMAKE_SOURCE_DIR}/include"
  "${CMAKE_SOURCE_DIR}/include/fixy/*.h" "${CMAKE_SOURCE_DIR}/include/foundation/*.h")
list(SORT _census_public_headers)
list(LENGTH _census_public_headers _census_public_header_count)
if(_census_public_header_count EQUAL 0)
  message(FATAL_ERROR "test_row_hash_wrappers: the glob found no public header under include/fixy or "
                      "include/foundation, so the census would prove nothing")
endif()
set(_census_text "// Written by test/fixy/CMakeLists.txt: each public header of include/fixy and\n")
string(APPEND _census_text "// include/foundation, for the row-hash census of test_row_hash_wrappers.cpp.\n")
string(APPEND _census_text "#pragma once\n")
string(APPEND _census_text "#define CRUCIBLE_CENSUS_PUBLIC_HEADER_COUNT ${_census_public_header_count}\n")
foreach(_census_header IN LISTS _census_public_headers)
  string(APPEND _census_text "#include <${_census_header}>\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/census/census_public_headers.h" CONTENT "${_census_text}" @ONLY)
target_include_directories(test_row_hash_wrappers PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/census")
# A class in a censused namespace with no row fails the census.  The
# fixture declares one and then includes the census header,
# row_hash_census.h, which test_row_hash_wrappers also includes.
crucible_fixture_template(fixture_template_fixy_census fixy)
target_include_directories(fixture_template_fixy_census PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/census"
  "${CMAKE_CURRENT_SOURCE_DIR}")
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_fixy_census)
fixy_neg_compile_test(neg_row_hash_census_undisposed_carrier
  "static assertion failed: a carrier in a censused namespace is unproven"
  "the comparison reduces to .\\(([0-9]+) == ([0-9]+)\\).")
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_fixy)

# A row hash is a function of the type alone, so two translation units
# of one build compute one hash for one type.  The second unit declares
# generic closures before its includes, which moves the counter GCC
# prints in every closure name.  The positive control proves the shift
# is real, and every entry must still agree across the two units.
fixy_test(test_row_hash_translation_units
  test_row_hash_translation_units.cpp
  test_row_hash_translation_units_shifted.cpp)

# Every stable id refuses a type whose printed name is not an identity.
# A refinement over a closure predicate takes no row hash, and a value
# that points at a closure's static invoker takes no stable id.
fixy_neg_compile_test(neg_row_hash_of_a_closure_predicate
  "a stable id refuses the type"
  "has no declared name"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_stable_id_of_a_closure_invoker_value
  "a stable id refuses the type"
  "has no declared name"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_stable_id_of_an_internal_type
  "a stable id refuses the type"
  "has internal linkage"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
# The org id of a federation and the schema hash of a session event read
# the stable id, which is a function that is not a template.  A unit has
# no id template to specialize, so it cannot change either one through the
# id.
fixy_neg_compile_test(neg_federation_org_id_through_specialized_stable_id
  "expected initializer before .<. token"
  "neg_federation_org_id_through_specialized_stable_id\\.cpp:16:[0-9]+: error:")
fixy_neg_compile_test(neg_federation_org_without_number
  "Identity_Not_Numbered"
  "the type neg_federation_org_without_number_types::Unnumbered of the family a federation organization declares no number"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_federation_org_number_in_the_roster_block
  "Identity_Not_Numbered"
  "the type neg_federation_org_number_in_the_roster_block_types::InTheBlock of the family a federation organization declares a number in the block of the roster"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
fixy_neg_compile_test(neg_event_log_schema_through_specialized_stable_id
  "expected initializer before .<. token"
  "neg_event_log_schema_through_specialized_stable_id\\.cpp:17:[0-9]+: error:")

# A predicate class states its expression as a constraint, so a payload
# the expression cannot evaluate fails the invocability gate at the mint.
fixy_neg_compile_test(neg_refined_mint_predicate_not_comparable
  "constraints not satisfied"
  "required for the satisfaction of .PredicateInvocableOn<Pred, T>. \\[with Pred = .*; T = refined_not_comparable::Uncomparable\\]")

# ── The three axes as one surface ─────────────────────────────────────
#
# A brand names one instance, a share names a live fraction, and an
# effect row names what the caller may do at all.  The read of a region
# holds a share of the pool of that region and the View of its run, so
# no door pairs a share with a region.  Each fixture below names one
# refusal of the read.
fixy_test(test_shared_region)

# A branded region does not erase, so no region of one instance becomes a
# region of the erased identity.
fixy_neg_compile_test(neg_owned_region_assigned_over_live
  "use of deleted function .fixy::OwnedRegion<T, Tag, Brand>& fixy::OwnedRegion<T, Tag, Brand>::operator=\\(fixy::OwnedRegion<T, Tag, Brand>&&\\)"
  "OwnedRegion holds a linear Permission, and an assignment would drop the token of the target")
fixy_neg_compile_test(neg_owned_region_does_not_erase_its_brand
  "conversion from .OwnedRegion<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],foundation::permissions::<lambda\\(\\)>>."
  "to non-scalar type .OwnedRegion<\\[\\.\\.\\.\\],\\[\\.\\.\\.\\],foundation::brand::DefaultBrand>. requested")

# The arena door refuses a proof type, and an aggregate that holds one.
fixy_neg_compile_test(neg_owned_region_of_permissions
  "no matching function for call to .mint_owned_region<foundation::permissions::Permission<\\{anonymous\\}::Proofs"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = foundation::permissions::Permission<<unnamed>::Proofs, <unnamed>::ProofsBrand>\\]")
fixy_neg_compile_test(neg_owned_region_of_a_permission_holder
  "no matching function for call to .mint_owned_region<\\{anonymous\\}::HoldsProof>"
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. \\[with T = <unnamed>::HoldsProof\\]")
# The arena door takes only a BumpArena, which gives new elements at each request.  A
# class of the same form can give one run two times.
fixy_neg_compile_test(neg_owned_region_of_a_lookalike_arena
  "no matching function for call to .mint_owned_region<int>\\("
  "required for the satisfaction of .RegionArena<Arena, T>. \\[with Arena = <unnamed>::GivesOneRun. T = int\\]")

# The effect axis, inside the composition rather than beside it.
fixy_neg_compile_test(neg_shared_read_ctx_refuses_the_row
  "required for the satisfaction of .CtxAdmitsPermission<Tag, CtxT>."
  "required for the satisfaction of .CtxFitsSharedRead<T, Tag, Ctx>."
  "is_subrow\\(.*\\^\\^ typename CtxT::row_type\\) .with Tag = <unnamed>::Spilled. CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, .*evaluated to .false.")

# The region a read points into has to outlive it.
fixy_neg_compile_test(neg_shared_read_from_a_temporary_region
  "use of deleted function"
  "fixy::SharedRegion<T, Tag, Brand>::read\\(const Ctx&\\) &&"
  "the region is destroyed at the end of the full expression")
# The result of a read door holds no borrow, so no View of the elements
# outlives the call.
fixy_neg_compile_test(neg_shared_read_view_leaves_its_door
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_view\\(Body&&\\) const"
  "the result of a read door holds no borrow")
# A body that stores a borrow and gives one binds the result twin alone.
fixy_neg_compile_test(neg_shared_read_view_keeps_and_gives_a_view
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_view\\(Body&&\\) const"
  "the result of a read door holds no borrow")
# The two read doors of a SharedRead refuse a body that captures by reference an
# Option of a View, which the caller reads after the share of the guard.
fixy_neg_compile_test(neg_shared_read_view_keeps_a_view
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_view\\(Body&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_shared_read_element_keeps_a_view
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) const"
  "a body of a frame door stores no borrow outside the frame")
# The two read doors of a SharedRead refuse a body that holds a linear value
# by value, which the call would end with no consume.
fixy_neg_compile_test(neg_shared_read_view_holds_a_linear_value
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_view\\(Body&&\\) const"
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_shared_read_element_holds_a_linear_value
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) const"
  "the body holds a linear value by value, and the door calls it with no consume")
# The arms of the read door with_element of a SharedRead give one type that
# holds no borrow, and the result twin gives the reason.
fixy_neg_compile_test(neg_shared_read_element_gives_a_ref
  "use of deleted function .void fixy::SharedRead<T, Tag, Brand>::with_element\\(std::size_t, OnSome&&, OnNone&&\\) const"
  "the two arms of a read door give one type, and that type holds no borrow")

# mint_borrowed gives a View of the const elements of a region, so two
# borrows of one region write no element.
fixy_neg_compile_test(neg_owned_region_two_mutable_views
  "conversion from .View<const int,\\[\\.\\.\\.\\]>. to non-scalar type .View<int,\\[\\.\\.\\.\\]>. requested"
  "neg_owned_region_two_mutable_views\\.cpp:25:")
# The frame door takes a region by move, so a body that opens the door of
# the same named region gets the deleted twin of a named region.
fixy_neg_compile_test(neg_owned_region_nested_frame_door
  "use of deleted function .void fixy::with_mut\\(OwnedRegion<T, Tag, Brand>&&, Body&&\\)"
  "A capture by a reference that is not const holds the value too")
fixy_neg_compile_test(neg_owned_region_with_mut_of_named
  "use of deleted function .void fixy::with_mut\\(OwnedRegion<T, Tag, Brand>&, Body&&\\)"
  "with_mut takes the region into its frame and gives it back: pass std::move\\(region\\)")

# No door builds a region over a raw address apart from the foreign door, so
# no two regions cover one buffer.
fixy_neg_compile_test(neg_owned_region_two_regions_over_one_buffer
  "no matching function for call to .mint_owned_region\\(uint64_t \\[4\\], foundation::core::ElementCount"
  "candidate expects 4 arguments, 3 provided")
# A region owns no storage, so the store check reads its run as a borrow, and
# find_if refuses a body that captures by reference an Option of a region.
fixy_neg_compile_test(neg_owned_region_kept_by_a_body
  "use of deleted function .void foundation::core::find_if\\(View<T, Extent>, Predicate\\)"
  "A capture by a reference that is not const holds the value too")
# A region borrows the storage of its arena, so it does not leave the function that owns
# the arena.
fixy_neg_compile_test(neg_owned_region_leaves_the_owner_of_its_arena
  "neg_owned_region_leaves_the_owner_of_its_arena\\.cpp:1[4-6]:[0-9]+: error: this function gives back a borrow of the local arena, and that object ends with the frame of the function"
  "a read of the result reads the dead stack frame of the call")
# The foreign door takes a run of objects, and the token by move.
fixy_neg_compile_test(neg_foreign_owned_region_of_functions
  "no matching function for call to .mint_foreign_owned_region\\(void \\(\\*\\)\\(\\) noexcept"
  "the expression .is_object_v<T> \\[with T = void\\(\\)noexcept \\(true\\)\\]. evaluated to .false.")
fixy_neg_compile_test(neg_foreign_owned_region_named_permission
  "cannot bind rvalue reference of type"
  "Permission<\\{anonymous\\}::ForeignRun, foundation::permissions:"
  "initializing argument 3 of")

# A region scope door takes its storage by move, and its body gives the
# region back, alone or beside a value that names no brand of the frame.
fixy_neg_compile_test(neg_region_scope_storage_by_name
  "no matching function for call to .with_region<\\{anonymous\\}::Slots>\\(foundation::core::HeapArray<int, foundation::core::Alloc, 4>&,"
  "cannot bind rvalue reference of type .foundation::core::HeapArray<int, foundation::core::Alloc, 4>&&. to lvalue")
fixy_neg_compile_test(neg_region_scope_body_keeps_a_view
  "use of deleted function .void fixy::with_region\\("
  "a body of a frame door stores no borrow outside the frame")
fixy_neg_compile_test(neg_region_scope_body_holds_a_linear_value
  "use of deleted function .void fixy::with_region\\("
  "the body holds a linear value by value, and the door calls it with no consume")
fixy_neg_compile_test(neg_region_scope_body_drops_the_region
  "no matching function for call to .with_region<\\{anonymous\\}::Slots>"
  "required for the satisfaction of .RegionScopeBody<Body, T, Tag, Fresh>."
  "fixy::detail::region_scope_value<.*>::fits \\[with Body = ")
# GCC names no clause of the refusal of a value that names the scope brand.
# The same body with a plain value in place of the brand compiles, so the
# brand is the one cause.
fixy_neg_compile_test(neg_region_scope_brand_leaves_the_door
  "no matching function for call to .with_region<\\{anonymous\\}::Slots>"
  "neg_region_scope_brand_leaves_the_door\\.cpp:28:43:")

# ── The consume tracker ───────────────────────────────────────────────
#
# Each build with a sanitizer sets CRUCIBLE_QTT_TRACK_CONSUME on each target
# (the root CMakeLists.txt), and a Release build sets it on none: there
# test_qtt states sizeof(T), a trivial move and a trivial destructor.  This
# target sets the key in each build, so a Release build tests the tracker
# too.  fixy is an INTERFACE library, so there is no compiled artifact for
# this TU to disagree with, and [[gnu::abi_tag]] in the header turns any
# future disagreement into an undefined reference rather than a silent
# layout mismatch.
fixy_test(test_qtt_tracked)
target_compile_definitions(test_qtt_tracked PRIVATE CRUCIBLE_QTT_TRACK_CONSUME=1)

# ── The witnessed deref ───────────────────────────────────────────────
#
# A borrow carries an owner tag and a brand, and leaves when it may be
# read to lexical scope.  A witnessed borrow names an obligation instead
# and exposes no accessor, so every read goes through one gate.  Two
# obligations ship: a protocol position and an effect row.  The fixtures
# below are the four refusals plus the two the mints make, and each was
# proven live by a mutant that removes its mechanism.
fixy_test(test_witnessed)

# Temporal, the refusal the whole kind exists for: the session moved on,
# and the handle it handed back is not the handle the borrow names.
fixy_neg_compile_test(neg_witnessed_deref_at_a_later_protocol_position
  "no matching function for call to .deref\\("
  "required for the satisfaction of .Discharges<Witness, Presented>."
  "Presented = fixy::session::SessionHandle<fixy::session::End,")

# Temporal, presented the wrong kind of thing entirely.
fixy_neg_compile_test(neg_witnessed_deref_without_a_handle
  "no matching function for call to .deref\\("
  "Witness = fixy::session::witness::AtProtocol<fixy::session::SessionHandle<fixy::session::Send<"
  "Presented = foundation::effects::Ctx<")

# Effect: the region's tag says the read costs IO, and the context's row
# is empty.  The same Subrow test a lend already runs, on the borrow.
fixy_neg_compile_test(neg_witnessed_deref_ctx_refuses_the_row
  "no matching function for call to .deref\\("
  "Witness = fixy::session::witness::UnderRow<<unnamed>::Spilled>"
  "Presented = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg")

# Effect, presented the wrong kind of thing entirely.  With the one
# above, this pair is what shows the two kinds share a gate and not an
# obligation.
fixy_neg_compile_test(neg_witnessed_deref_with_a_handle_for_a_row
  "no matching function for call to .deref\\("
  "Witness = fixy::session::witness::UnderRow<<unnamed>::Cache"
  "Presented = fixy::session::SessionHandle<fixy::session::Send<")

# The one gate reads a function that is not a template, so a
# specialization that lets every value discharge every witness matches no
# template.
fixy_neg_compile_test(neg_witness_discharges_specialized
  "template-id .witness_discharges<>. for .consteval bool fixy::session::witness_discharges\\(std::meta::info, std::meta::info\\). does not match any template declaration"
  "neg_witness_discharges_specialized\\.cpp:12:[0-9]+: error:")

# The mint refuses a tag that states no obligation, rather than minting
# a witness every context discharges.
fixy_neg_compile_test(neg_witnessed_under_a_tag_with_no_row
  "no matching function for call to .mint_witnessed_under<.anonymous.::Unrowed>\\("
  "required for the satisfaction of .WitnessableUnder<UBorrow, Tag>.")

# The position a borrow names has to outlive the borrow.
fixy_neg_compile_test(neg_witnessed_at_from_a_temporary_handle
  "use of deleted function"
  "mint_witnessed_at\\(const SessionHandle<Proto, Resource, LoopCtx, Policy, PS>&&"
  "the protocol position the borrow would name is already gone")

# Temporal, a witness that a different state satisfies.  The witness names
# the full type of the handle of the mint, so a handle of another session
# type at the same position does not pass the gate.  The read of two
# handles of one type checks the time at run time, so the mint refuses a
# handle under check::Off, which keeps no record and no count of steps.
fixy_neg_compile_test(neg_witnessed_deref_with_a_session_of_another_resource
  "no matching function for call to .deref\\("
  "required for the satisfaction of .Discharges<Witness, Presented>."
  "Presented = fixy::session::SessionHandle<fixy::session::Send<.*Ping, fixy::session::End>, .*OtherWire")
fixy_neg_compile_test(neg_witnessed_at_an_unchecked_handle
  "no matching function for call to .mint_witnessed_at\\("
  "required for the satisfaction of .WitnessableAt<UBorrow, Policy>.")

# A class with an array and a View of it can give the array new storage in one
# member function and read the View in another one.  The store of the View is a
# finding of the borrow check, in a constructor and in a member function.
fixy_neg_compile_test(neg_sibling_view_of_a_replaced_array
  "neg_sibling_view_of_a_replaced_array\\.cpp:20:[0-9]+: error: this store keeps a borrow of this->rows_ in this->first_: an assignment of this->rows_ ends the borrow"
  "hold the two in a Paired of foundation/core/Paired.h")
fixy_neg_compile_test(neg_sibling_view_bound_by_a_member_function
  "neg_sibling_view_bound_by_a_member_function\\.cpp:20:[0-9]+: error: this store keeps a borrow of this->rows_ in this->first_: an assignment of this->rows_ ends the borrow"
  "hold the two in a Paired of foundation/core/Paired.h")

# A cursor ends its old value and gives the next one in one call.  A loop can assign each
# value to one name, but a read of the value of an earlier call stays refused.
fixy_neg_compile_test(neg_cursor_loop_reads_its_first_value
  "neg_cursor_loop_reads_its_first_value\\.cpp:30:[0-9]+: error: this use reads a borrow of rows in first after a call of [^ ]*( namespace[^ ]*)?Rows::next with rows"
  "the borrowed object can end here, so the use reads dead storage")

# An assignment operator that writes a number leaves the View of its object in
# place, so the object still borrows the array.
fixy_neg_compile_test(neg_holder_keeps_its_view_when_a_number_is_assigned
  "neg_holder_keeps_its_view_when_a_number_is_assigned\\.cpp:40:[0-9]+: error: this use reads a borrow of rows in window after the end of the scope of rows"
  "the borrowed object can end here, so the use reads dead storage")

# An assignment operator that keeps a View of its argument gives its object a
# borrow of that argument, and so does a compound operator.
fixy_neg_compile_test(neg_assignment_keeps_a_view_of_an_ended_array
  "neg_assignment_keeps_a_view_of_an_ended_array\\.cpp:32:[0-9]+: error: this use reads a borrow of rows in window after the end of the scope of rows"
  "this call keeps the borrow in the object that the use reads later")
fixy_neg_compile_test(neg_compound_assignment_keeps_a_view_of_an_ended_array
  "neg_compound_assignment_keeps_a_view_of_an_ended_array\\.cpp:33:[0-9]+: error: this use reads a borrow of rows in windows after the end of the scope of rows"
  "this call keeps the borrow in the object that the use reads later")

# The body of a closure can store a borrow in an object that it captures: an arm of
# match in a member of this, and a closure in a View of its caller.
fixy_neg_compile_test(neg_arm_keeps_a_view_in_a_member_past_its_array
  "neg_arm_keeps_a_view_in_a_member_past_its_array\\.cpp:33:[0-9]+: error: this use reads a borrow of rows in window after the end of the scope of rows"
  "this call keeps the borrow in the object that the use reads later")
fixy_neg_compile_test(neg_closure_keeps_a_view_of_a_capture_past_its_end
  "neg_closure_keeps_a_view_of_a_capture_past_its_end\\.cpp:21:[0-9]+: error: this use reads a borrow of rows in window after the end of the scope of rows"
  "this call keeps the borrow in the object that the use reads later")

# A body of the unit can keep a View of a local in an object of the caller, with no mark
# on its parameter: a member function that gets the local, the same one behind a Ref, and
# an arm of match.
fixy_neg_compile_test(neg_body_keeps_a_view_of_a_local_behind_a_ref
  "neg_body_keeps_a_view_of_a_local_behind_a_ref\\.cpp:29:[0-9]+: error: this function stores a borrow of the local rows into the parameter window"
  "a body that this call reaches keeps the borrow in that object")
fixy_neg_compile_test(neg_body_keeps_a_view_of_a_local_in_an_object_of_the_caller
  "neg_body_keeps_a_view_of_a_local_in_an_object_of_the_caller\\.cpp:27:[0-9]+: error: this function stores a borrow of the local rows into the parameter window"
  "a body that this call reaches keeps the borrow in that object")
fixy_neg_compile_test(neg_arm_keeps_a_view_of_a_local_in_an_object_of_the_caller
  "neg_arm_keeps_a_view_of_a_local_in_an_object_of_the_caller\\.cpp:20:[0-9]+: error: this function stores a borrow of the local rows into the object of the member function"
  "a body that this call reaches keeps the borrow in that object")

# One argument of a call can end the owner of a borrow in a different argument, also when
# the argument of the borrow can write.  The first three callees put a new Box beside a
# View of the old one, and the third one does it through a Ref of the Box.  A walk goes
# into its door by an rvalue reference, and the closure of the door clears the list of
# the walk.
fixy_neg_compile_test(neg_call_ends_the_box_beside_a_view_of_its_array
  "neg_call_ends_the_box_beside_a_view_of_its_array\\.cpp:28:[0-9]+: error: this use reads a borrow of owner\\.numbers in an argument of the call after a call of [^ ]*( namespace[^ ]*)?replace_then_read with owner"
  "the borrowed object can end here, so the use reads dead storage")
fixy_neg_compile_test(neg_call_ends_the_box_beside_a_view_of_its_columns
  "neg_call_ends_the_box_beside_a_view_of_its_columns\\.cpp:28:[0-9]+: error: this use reads a borrow of owner\\.columns in an argument of the call after a call of [^ ]*( namespace[^ ]*)?replace_then_read with owner"
  "the borrowed object can end here, so the use reads dead storage")
fixy_neg_compile_test(neg_call_ends_the_box_through_a_ref_beside_a_view
  "neg_call_ends_the_box_through_a_ref_beside_a_view\\.cpp:30:[0-9]+: error: this use reads a borrow of owner\\.numbers in an argument of the call after a call of [^ ]*( namespace[^ ]*)?replace_then_read with owner"
  "the borrowed object can end here, so the use reads dead storage")
# The frame door with_mut lends the run of its owner to its body, so a body that renews an
# element ends each older View of the element.
fixy_neg_compile_test(neg_frame_body_renews_an_element_beside_a_view_of_it
  "neg_frame_body_renews_an_element_beside_a_view_of_it\\.cpp:25:[0-9]+: error: this use reads a borrow of table in view after a call of foundation::core::with_mut with table"
  "the borrowed object can end here, so the use reads dead storage")
# A name of a structured binding by reference and the door at() of a Record name one part,
# so a change through the name ends a View of the part.
fixy_neg_compile_test(neg_binding_ends_a_part_beside_a_view_of_it
  "neg_binding_ends_a_part_beside_a_view_of_it\\.cpp:23:[0-9]+: error: this use reads a borrow of record in view after an assignment of record"
  "the borrowed object can end here, so the use reads dead storage")
fixy_neg_compile_test(neg_filter_step_clears_the_list_of_its_walk
  "neg_filter_step_clears_the_list_of_its_walk\\.cpp:19:[0-9]+: error: this use reads a borrow of boxes in an argument of the call after a call of a closure that captures boxes"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_fold_step_clears_the_list_of_its_walk
  "neg_fold_step_clears_the_list_of_its_walk\\.cpp:16:[0-9]+: error: this use reads a borrow of boxes in an argument of the call after a call of a closure that captures boxes"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_fold_step_clears_the_list_through_a_helper
  "neg_fold_step_clears_the_list_through_a_helper\\.cpp:18:[0-9]+: error: this use reads a borrow of boxes in an argument of the call after a call of a closure that captures boxes"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_fold_step_clears_the_member_of_its_walk
  "neg_fold_step_clears_the_member_of_its_walk\\.cpp:19:[0-9]+: error: this use reads a borrow of shelf\\.boxes in an argument of the call after a call of a closure that captures shelf"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_fold_step_takes_the_last_number_of_its_walk
  "neg_fold_step_takes_the_last_number_of_its_walk\\.cpp:17:[0-9]+: error: this use reads a borrow of numbers in an argument of the call after a call of a closure that captures numbers"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_map_step_clears_the_list_of_its_walk
  "neg_map_step_clears_the_list_of_its_walk\\.cpp:19:[0-9]+: error: this use reads a borrow of boxes in an argument of the call after a call of a closure that captures boxes"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_named_fold_step_clears_the_list_of_its_walk
  "neg_named_fold_step_clears_the_list_of_its_walk\\.cpp:20:[0-9]+: error: this use reads a borrow of boxes in an argument of the call after a call of a closure that captures boxes"
  "this call can end or move an element of the borrowed object")

# A door that ends an element of a list or a text ends each older View of it, also
# when an element has no end of its own and when a member function calls the door.
fixy_neg_compile_test(neg_view_of_a_list_counts_a_taken_element
  "neg_view_of_a_list_counts_a_taken_element\\.cpp:18:[0-9]+: error: this use reads a borrow of numbers in view after a call of foundation::core::FixedList::take_last with numbers"
  "this call can end or move an element of the borrowed object")
fixy_neg_compile_test(neg_view_of_a_text_that_a_member_clears
  "neg_view_of_a_text_that_a_member_clears\\.cpp:26:[0-9]+: error: this use reads a borrow of label in text after a call of .*Label::reset with label"
  "this call can end or move an element of the borrowed object")

# A body takes a borrow of the object of one parameter, ends an owner in the object
# of a second parameter, and then reads the borrow.  The call that gives one object to
# the two parameters is the finding: the object of a member function as its own
# argument, an object beside one of its members, and one object behind the Ref of
# each of two structs.
fixy_neg_compile_test(neg_owner_copied_from_itself
  "neg_owner_copied_from_itself\\.cpp:35:[0-9]+: error: this call gives one object to two parameters: argument 0 and argument 1 of .anonymous namespace.::Table::copy_from name table, an owner"
  "the callee reads a borrow here after it can end the borrowed object under the other name")
fixy_neg_compile_test(neg_owner_beside_its_member
  "neg_owner_beside_its_member\\.cpp:34:[0-9]+: error: this call gives one object to two parameters: argument 0 and argument 1 of .anonymous namespace.::Document::rename name document, an owner"
  "the callee reads a borrow here after it can end the borrowed object under the other name")
fixy_neg_compile_test(neg_owner_behind_two_refs
  "neg_owner_behind_two_refs\\.cpp:41:[0-9]+: error: this call gives one object to two parameters: argument 0 and argument 1 of .anonymous namespace.::replace_rows name table, an owner"
  "the callee reads a borrow here after it can end the borrowed object under the other name")

# ── The component walk, read by four gates ────────────────────────────
#
# A function type and a pointer to member are components of the walk in
# foundation/reflect/TypeComponents.h.  This TU pins what the ReadView
# result gate, the throws search, the delegation query and the payload
# row answer for them.
fixy_test(test_component_walk_gates)
