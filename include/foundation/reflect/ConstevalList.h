#pragma once

// A list that lives inside one constant evaluation, and the queries of
// reflection that give one.
//
//   ConstevalList<T>            an empty list
//   list.push(item)             puts item at the end
//   list.append(other)          puts each item of the list other at the end
//   list.pop()                  takes the last item off the list and gives it
//   list.size(), list.is_empty()
//   list[index]                 the item at index, below the count
//   list.contains(item)         true when an item equals item
//   for (T item : list)         walks the items in their order
//
//   read_template_arguments(specialization)
//   read_parameters(function)
//   read_members(scope, context)
//   read_bases(type, context)
//   read_static_data_members(type, context)
//   read_nonstatic_data_members(type, context)
//   read_enumerators(enumeration)
//   read_annotations(entity), read_annotations(entity, type)
//                               the result of the query of <meta> with the
//                               same name, as a list
//   count_template_arguments(specialization)
//   template_argument_at(specialization, index)
//                               one answer about the template arguments, with
//                               no list
//   carries_annotation_from(entity, family)
//                               true when the entity carries an annotation
//                               whose type derives from the class family.  The
//                               questions about one exact type are in
//                               foundation/reflect/Annotation.h
//
// The language gives the result of a query as a std::vector.  This header is
// the one place that names it, so a walk names no container of the standard
// library.  std::meta::substitute and each other function of <meta> that takes
// a range of reflections takes a ConstevalList as it is.
//
// ReflectionList of foundation/reflect/ReflectionList.h holds a result in
// static storage.  An expansion statement needs that list, because its range
// is a constant.  A plain loop in a consteval function takes this one: it
// writes no static storage, and it instantiates no std::define_static_array.
//
// Each member runs only in a constant evaluation, so a read at or past the
// count and a pop of an empty list stop the build.  The storage ends with the
// evaluation, and the language refuses a pointer into it that leaves the
// evaluation.  So begin() and end() give pointers, and no caller can keep one.
//
// Cost
//   The compiler counts a step for each call in a constant evaluation, and a
//   walk of a std::vector calls three functions of its iterator for each item.
//   A pointer needs none.  400 questions about sets of eight tags cost 10.4 G
//   instructions of the compiler with this list, 12.8 G with a std::vector, and
//   8% more than that with a class as the cursor.  One question in a unit costs
//   0.07 G against 0.09 G.

#include <concepts>
#include <cstddef>
#include <meta>

namespace foundation::reflect {

namespace detail {

// A read of a list at or past its count, and a pop of an empty list, call one
// of these functions.  They have no definition, so the call is no constant
// expression, and the error of the compiler names the rule.
void consteval_list_read_past_its_count() noexcept;
void consteval_list_pop_of_an_empty_list() noexcept;

// The items of the first storage of a list that grows from empty.
inline constexpr std::size_t kFirstListItems = 8;

}  // namespace detail

template <class T>
class ConstevalList final {
public:
    consteval ConstevalList() noexcept = default;

    // The reflections of a query result.
    consteval explicit ConstevalList(std::vector<std::meta::info> const& found)
        requires std::same_as<T, std::meta::info>
        : items_{new T[found.size()]}, size_{found.size()}, capacity_{found.size()} {
        copy_(items_, found.data(), size_);
    }

    ConstevalList(ConstevalList const&) = delete("a copy walks each item: append the list to an empty one");
    ConstevalList& operator=(ConstevalList const&) = delete("a copy walks each item: append the list to an empty one");

    consteval ConstevalList(ConstevalList&& other) noexcept
        : items_{other.items_}, size_{other.size_}, capacity_{other.capacity_} {
        other.items_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }
    ConstevalList& operator=(ConstevalList&&) = delete("a list keeps its items from its construction to its end");

    constexpr ~ConstevalList() { delete[] items_; }

    [[nodiscard]] consteval std::size_t size() const noexcept { return size_; }
    [[nodiscard]] consteval bool is_empty() const noexcept { return size_ == 0; }

    // The item at index.  An index at or past the count is no constant
    // expression.
    [[nodiscard]] consteval T const& operator[](std::size_t index) const noexcept {
        if (index >= size_) detail::consteval_list_read_past_its_count();
        return items_[index];
    }

    [[nodiscard]] consteval T const* begin() const noexcept { return items_; }
    [[nodiscard]] consteval T const* end() const noexcept { return items_ + size_; }

    // Complexity: linear in the count.
    [[nodiscard]] consteval bool contains(T const& wanted) const {
        for (std::size_t index = 0; index < size_; ++index) {
            if (items_[index] == wanted) return true;
        }
        return false;
    }

    // Complexity: O(1) over a run of pushes, because the storage doubles.
    consteval void push(T item) {
        if (size_ == capacity_) grow_(size_ + 1);
        items_[size_] = item;
        ++size_;
    }

    // Complexity: linear in the count of other.
    consteval void append(ConstevalList const& other) {
        if (size_ + other.size_ > capacity_) grow_(size_ + other.size_);
        copy_(items_ + size_, other.items_, other.size_);
        size_ += other.size_;
    }

    // The last item, which leaves the list.
    [[nodiscard]] consteval T pop() {
        if (size_ == 0) detail::consteval_list_pop_of_an_empty_list();
        --size_;
        return items_[size_];
    }

private:
    static consteval void copy_(T* to, T const* from, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index)
            to[index] = from[index];
    }

    // Moves the items into storage for at least wanted items.
    consteval void grow_(std::size_t wanted) {
        std::size_t capacity = capacity_ == 0 ? detail::kFirstListItems : 2 * capacity_;
        if (capacity < wanted) capacity = wanted;
        T* const items = new T[capacity];
        copy_(items, items_, size_);
        delete[] items_;
        items_ = items;
        capacity_ = capacity;
    }

    T* items_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

// The queries.  Complexity of each: linear in the count of the result.

[[nodiscard]] consteval ConstevalList<std::meta::info> read_template_arguments(std::meta::info specialization) {
    return ConstevalList<std::meta::info>{std::meta::template_arguments_of(specialization)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_parameters(std::meta::info function) {
    return ConstevalList<std::meta::info>{std::meta::parameters_of(function)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_members(std::meta::info scope,
                                                                    std::meta::access_context context) {
    return ConstevalList<std::meta::info>{std::meta::members_of(scope, context)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_bases(std::meta::info type,
                                                                  std::meta::access_context context) {
    return ConstevalList<std::meta::info>{std::meta::bases_of(type, context)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_static_data_members(std::meta::info type,
                                                                                std::meta::access_context context) {
    return ConstevalList<std::meta::info>{std::meta::static_data_members_of(type, context)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_nonstatic_data_members(std::meta::info type,
                                                                                   std::meta::access_context context) {
    return ConstevalList<std::meta::info>{std::meta::nonstatic_data_members_of(type, context)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_enumerators(std::meta::info enumeration) {
    return ConstevalList<std::meta::info>{std::meta::enumerators_of(enumeration)};
}

[[nodiscard]] consteval ConstevalList<std::meta::info> read_annotations(std::meta::info entity) {
    return ConstevalList<std::meta::info>{std::meta::annotations_of(entity)};
}

// The annotations of entity whose type is type.
[[nodiscard]] consteval ConstevalList<std::meta::info> read_annotations(std::meta::info entity, std::meta::info type) {
    return ConstevalList<std::meta::info>{std::meta::annotations_of_with_type(entity, type)};
}

// True when the entity carries an annotation whose type derives from the class, so
// the class stands for a family of marks.  The entity is complete.  Complexity:
// linear in the number of annotations of the entity.
[[nodiscard]] consteval bool carries_annotation_from(std::meta::info entity, std::meta::info family) {
    for (std::meta::info const annotation : read_annotations(entity)) {
        std::meta::info const type = std::meta::dealias(std::meta::remove_cv(std::meta::type_of(annotation)));
        if (std::meta::is_class_type(type) && std::meta::is_base_of_type(family, type)) return true;
    }
    return false;
}

[[nodiscard]] consteval std::size_t count_template_arguments(std::meta::info specialization) {
    return std::meta::template_arguments_of(specialization).size();
}

// The template argument at index.  An index at or past the count is no
// constant expression.
[[nodiscard]] consteval std::meta::info template_argument_at(std::meta::info specialization, std::size_t index) {
    auto const arguments = std::meta::template_arguments_of(specialization);
    if (index >= arguments.size()) detail::consteval_list_read_past_its_count();
    return arguments.data()[index];
}

}  // namespace foundation::reflect
