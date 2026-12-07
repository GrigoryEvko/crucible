#pragma once

// The three statements of a borrow, and the one reader of their target.
//
// A borrow class states refers{}, refers_unique{} or refers_deep{} of the
// namespace foundation::transfer.  The statement can name the target of the
// borrow, as a Ref<T, Brand> names ^^T.  borrow_target_of reads that target,
// or else the first type argument of the class.
//
// The header is below foundation/Linear.h, so the body gate of Linear.h
// (HoldsNoLinearValue) reads the target of a borrow that a body holds by
// value with the same reader as rule 1 of foundation/Transfer.h and TypeParts
// of foundation/core/TypeParts.h.

#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>

namespace foundation::transfer {

// The three statements of a borrow.  target is the target of the borrow, such
// as ^^T of a Ref<T, Brand>, or a null reflection when the statement names no
// target (the annotations).  borrow_target_of below reads it.
struct refers final {
    std::meta::info target{};
};
struct refers_unique final {
    std::meta::info target{};
};
struct refers_deep final {
    std::meta::info target{};
};

namespace detail {

// Each function below has no constant definition.  A call to one stops the
// constant evaluation, and the diagnostic names the fault of a statement of
// refers_deep.
void a_class_has_two_statements_of_a_borrow() noexcept;
void a_statement_of_a_borrow_names_no_type() noexcept;

// The target of a borrow (rule 1): the node of the target, and whether the
// statement names it.  is_found is false for a class that states no borrow,
// and for a borrow that names no target and takes no type argument.
struct BorrowTarget {
    ::foundation::reflect::TypeNode node{};
    bool is_stated = false;
    bool is_found = false;
};

// The target that a statement of the mark names on the class, or a null
// reflection.  count counts the statements of each borrow mark.
template <class Mark>
[[nodiscard]] consteval std::meta::info named_borrow_target(std::meta::info type, std::size_t& count) {
    const ::foundation::reflect::TypedAnnotations statements =
        ::foundation::reflect::typed_annotations_of(type, ^^Mark);
    count += statements.count;
    if (statements.count == 0) return std::meta::info{};
    return std::meta::extract<Mark>(statements.first).target;
}

// The target of a borrow of the class that states refers{}, refers_unique{}
// or refers_deep{}: the type that the statement names, or else the first type
// argument.  It is the one reader of the target of a borrow: rule 1, the
// check of synchronized{}, TypeParts of foundation/core/TypeParts.h, the
// walks of an array of foundation/core/Array.h and the body gate of
// foundation/Linear.h read the target here.  Two statements of a borrow on
// one class, and a named target that is no type, stop the build.
// Complexity: linear in the annotations and the template arguments of the
// class.
[[nodiscard]] consteval BorrowTarget borrow_target_of(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::size_t count = 0;
    std::meta::info target = named_borrow_target<refers>(type, count);
    const std::meta::info unique = named_borrow_target<refers_unique>(type, count);
    const std::meta::info deep = named_borrow_target<refers_deep>(type, count);
    if (count == 0) return BorrowTarget{};
    if (count > 1) a_class_has_two_statements_of_a_borrow();
    if (target == std::meta::info{}) target = unique != std::meta::info{} ? unique : deep;
    if (target != std::meta::info{}) {
        if (!std::meta::is_type(target)) a_statement_of_a_borrow_names_no_type();
        return BorrowTarget{refl::node_reached_indirectly(target), true, true};
    }
    if (!std::meta::has_template_arguments(type)) return BorrowTarget{};
    const refl::TypeNodeList arguments = refl::argument_components_of(refl::TypeNode{type, true});
    if (arguments.empty() || arguments.begin()->is_value_argument) return BorrowTarget{};
    return BorrowTarget{*arguments.begin(), false, true};
}

}  // namespace detail

}  // namespace foundation::transfer
