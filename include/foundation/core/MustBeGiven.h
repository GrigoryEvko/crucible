#pragma once

// must_be_given: the initializer of a field that each builder of an object gives.
//
// It works only in a class template.  There the compiler reads the initializer of
// a field only for a builder that leaves the field out, and that builder gets the
// error of the deleted function.  An object with no initializer gets it too.  In a
// class that is no template, and in a local class, the compiler reads the
// initializer at once, so each use there is an error at its own line.
//
// The three forms of a field
//     A field that can keep a byte with no value is an error (the rule open-field of
//     utils/tools/quarantine/initializer.cpp).  This header is the one place that tells
//     what each form refuses, and each other text points here.  A field has one of three
//     forms, the strongest one first:
//       must_be_given   refuses each builder that forgets the field, also `X{}`.  A
//                       plain class takes a constructor that takes the value, which
//                       refuses the same builders
//       const           refuses `X x;`, and GCC refuses a builder that gives only a part
//                       of the fields.  `X{}`, and an element that an array
//                       initializer leaves out, compile and give zero.  It is for a
//                       record that no code assigns
//       a first value   refuses nothing.  It is right only when an object that does not
//                       state the field is right, such as an empty place of a table
//     A null pointer that only ends an error is none of the three: it hides a builder
//     that forgot the field.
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
consteval Field must_be_given() noexcept = delete("a caller gives this field.  In a class that is no template, write a "
                                                  "constructor that takes the value");

}  // namespace foundation::core
