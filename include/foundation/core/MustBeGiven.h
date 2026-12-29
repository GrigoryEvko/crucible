#pragma once

// must_be_given: the initializer of a field that each builder of an object gives.
//
// It works only in a class template.  There the compiler reads the initializer of
// a field only for a builder that leaves the field out, and that builder gets the
// error of the deleted function.  An object with no initializer gets it too.  In a
// class that is no template, and in a local class, the compiler reads the
// initializer at once, so each use there is an error at its own line.
//
// A field has one of three forms, in this order:
//     a first value   an object that does not state the field is right, such as an
//                     empty place of a table
//     const           each builder gives the field, and no code assigns the object
//     must_be_given   each builder gives the field, and code assigns the object
// A null pointer that only ends an error is none of the three: it hides a builder
// that forgot the field.
//
//     template <class Ctx>
//     struct Frame {
//         Cell* own_cell = must_be_given<Ctx, Cell*>();
//     };
//
// Dependent is a template parameter of the class, and it makes the call depend on
// that parameter.  Do not leave it out: a call that depends on no parameter is an
// error in the template itself, which a compiler can report or not.  GCC 16 does
// not report it, and it still refuses a builder that leaves the field out.
//
// The class stays an aggregate, and the function makes no code.

#include <foundation/Platform.h>

namespace foundation::core {

template <class Dependent, class Field>
consteval Field
must_be_given() noexcept = delete("a caller gives this field.  In a class that is no template, make the "
                                  "field const, or give the class a constructor");

}  // namespace foundation::core
