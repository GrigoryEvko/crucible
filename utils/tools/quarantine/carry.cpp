// The carriers of a stored borrow (the stores of a borrow of live.cpp).  A first call stores a
// borrow in a holder.  A later call gets this holder, the lender, beside a second object.  The
// question is if the body of the later call can bring the borrow into the second object.
//
// Answer
//     The walk of live.cpp finds the stores that it can read.  This family answers the opposite
//     question: it proves that a body stores nothing.  So each form that it does not know is a
//     store (fail closed).  The reading is of the syntax alone, with no order and no path.
//     The family reads a body only at the first question about it, when the whole unit is parsed
//     (facts_of).  So it reads the body that GCC lowered (body_in_unit of keep.cpp), and a unit with no
//     such question pays nothing.
//
// Relations
//     Each local has the set of the parameters to which an assignment, an initializer or a call
//     relates it, also through other locals.  A local that one statement relates to two
//     parameters has both.  The result of a call and a temporary are locals with no name, so
//     the reading enters each expression one time.  A small number relates too, because an
//     address can travel in pieces, as the bytes of an array do.
//
// Stores
//     The body can bring the lender into the holder in these forms:
//       an assignment through the holder of a value that relates to the lender
//       an assignment through the holder of a static variable, or of a value that a call gives,
//       because the body of that call can read a static variable
//       an operation that the family does not classify, on the holder or on the lender: a
//       call through a pointer, an asm statement, a builtin that gets an address, as the exchange
//       of an atomic word does, and a cast between an address and a number or an unrelated type
//       an assignment of the holder or of the lender to a static variable, and a call that gets
//       a static variable beside one of them
//       one argument that relates to both
//       a call that gets the two in different arguments, when its body can bring one into the other
//
// Numbers
//     A number field of less than 64 bits takes no whole address, when no array and no union holds it
//     (is_plain_number).  But two of them can take the halves of one.  So a plain number of the holder is a store when
//     its value relates to the lender and a body reads a number out of the lender, also with a cast of its bits
//     (gives_number).  Only the count of a borrow class and of an owner of the base is no such number.  So a count of
//     the holder can grow with the size of a View of the lender.
//
// Calls
//     A function with no body in the unit and a function that the compiler wrote are stores, and so
//     is a body that calls itself again on the way to the answer.  An argument of a variadic callee
//     that has no parameter is a store too.
//     A callee that gets only the lender can put it into a static variable, and a callee that gets only
//     the holder can read it there, also when an earlier call put it there.  So the lender must not
//     reach an operation that the family does not classify (can_leave), and nothing out of static
//     storage may come into the holder (can_be_fed).  Each of them must not reach a function with no
//     body in the unit, whatever its marks are.
//
// Limits
//     This family only takes a refusal away, so each step with no proof keeps the refusal (fail
//     closed).  A 64-bit number is a value that can hold an address, so a body that adds a std::size_t
//     of the lender to a count of the holder is a store.  A body with more than kMostParameters
//     parameters is one too, and so is a later call that gives one of the two holders to a different
//     source file.
//     The units carried_stores, far_chains and chain_numbers of the plant plant-stale-borrows and
//     carried_stores of the control control-live-borrows of utils/plants/view-escape/ pin these forms.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// One bit for each parameter of a body, one for a static variable, and one for a value that a call gives.
using Mask = std::uint64_t;
constexpr int kMostParameters = 62;
constexpr Mask kStatic = Mask{1} << 63;
constexpr Mask kGiven = Mask{1} << 62;

// A pair of the index of the parameter that is the holder and of the one that is the lender.
using CarryPair = std::pair<int, int>;

// A call in a body that gets the two objects of a pair in different arguments.
struct CarryCall {
    unsigned callee = 0;  // the DECL_UID of the function
    CarryPair pair;

    bool operator<(const CarryCall& other) const { return std::tie(callee, pair) < std::tie(other.callee, other.pair); }
};

// What one body can do with the objects of its parameters.
struct CarryFacts {
    int count = 0;  // the number of the parameters
    Mask unclassified = 0;  // the parameters that reach an operation that the family does not classify
    std::set<CarryPair> stored;
    std::map<CarryPair, std::set<CarryCall>> calls;
    // For each parameter, the parameters of the callees that get it.
    std::map<int, std::set<std::pair<unsigned, int>>> passes;
    // The parameters whose object gets a value out of static storage, or out of a call that the family cannot follow.
    Mask fed = 0;
    // The parameters that are a number, and the ones out of whose object the body reads a number.  Such a number can be
    // a piece of an address (the numbers).
    Mask numbers = 0;
    // The pairs for which a plain number of the holder takes a value that relates to the lender.
    std::set<CarryPair> counted;
    // The calls whose result goes into a plain number of a parameter, by the parameter.
    std::map<int, std::set<unsigned>> counting;
    bool reads_static = false;  // the body names a static variable, or it has a call with no reading
    std::set<unsigned> callees;
};

std::unordered_map<unsigned, CarryFacts> carry_facts;

// The functions that the compiler writes and that a body of the unit calls, by their DECL_UID.  Each of them only
// copies its source into the object that it gets first, so it brings no parameter into static storage.
std::unordered_set<unsigned> written_functions;

// True when TYPE stands in a namespace detail of the base, so only the code of the base writes its values.  Complexity:
// the depth of the names.
bool is_detail(tree type) {
    static tree const detail = get_identifier("detail");
    bool is_found = false;
    for (tree scope = is_of_base_namespace(type) ? CP_TYPE_CONTEXT(type) : NULL_TREE;
         !is_found && scope != NULL_TREE && scope != global_namespace;
         scope = TYPE_P(scope) ? CP_TYPE_CONTEXT(scope) : CP_DECL_CONTEXT(scope)) {
        is_found = TREE_CODE(scope) == NAMESPACE_DECL && DECL_NAME(scope) == detail;
    }
    return is_found;
}

// True when only the code of the base writes the numbers of the class TYPE: a borrow class, an owner, and a class of a
// namespace detail of the base with no type argument.  Complexity: the depth of the names.
bool holds_own_count(tree type) {
    if (!is_of_base_namespace(type)) {
        return false;
    }
    if (is_borrow_class(type) || is_storage_owner(type) || states_its_storage(type)) {
        return true;
    }
    bool has_argument = false;
    visit_type_arguments(type, [&has_argument](tree) { has_argument = true; });
    return is_detail(type) && !has_argument;
}

bool is_number(tree type) {
    return type != NULL_TREE && TYPE_P(type) && (INTEGRAL_OR_ENUMERATION_TYPE_P(type) || SCALAR_FLOAT_TYPE_P(type));
}

// True when a value of TYPE can hold an address: a pointer, a reference, a number of 64 bits or more, and an
// object of 8 bytes or more.  A type with no known size can.
bool can_hold_address(tree type) {
    if (type == NULL_TREE || !TYPE_P(type)) {
        return true;
    }
    if (VOID_TYPE_P(type) || SCALAR_FLOAT_TYPE_P(type)) {
        return false;
    }
    tree const size = COMPLETE_TYPE_P(type) ? TYPE_SIZE(type) : NULL_TREE;
    return size == NULL_TREE || !tree_fits_uhwi_p(size) || tree_to_uhwi(size) >= 64;
}

// True when TARGET is a number field of a class that can hold no address, and no array and no union on the way to it
// can give its bytes to a different object.  Complexity: the depth of the access.
bool is_plain_number(tree target) {
    while (target != NULL_TREE && (CONVERT_EXPR_P(target) || TREE_CODE(target) == NON_LVALUE_EXPR)) {
        target = TREE_OPERAND(target, 0);
    }
    if (target == NULL_TREE || TREE_CODE(target) != COMPONENT_REF || AGGREGATE_TYPE_P(TREE_TYPE(target))
        || can_hold_address(TREE_TYPE(target))) {
        return false;
    }
    for (tree part = target; TREE_CODE(part) == COMPONENT_REF; part = TREE_OPERAND(part, 0)) {
        if (TREE_CODE(DECL_CONTEXT(TREE_OPERAND(part, 1))) == UNION_TYPE) {
            return false;
        }
    }
    return true;
}

// The object of a pointer or of a reference type, with no array around it.
tree pointed_type(tree type) { return TYPE_MAIN_VARIANT(strip_array_types(TREE_TYPE(type))); }

// True when the cast from FROM to TO changes what an address names: to a number, from a number, to or from void,
// and to a class that no base relates to the first one.
bool is_unrelated_cast(tree from, tree to) {
    bool const is_from_address = INDIRECT_TYPE_P(from);
    bool const is_to_address = INDIRECT_TYPE_P(to);
    if (!is_from_address || !is_to_address) {
        bool const is_address = is_from_address || is_to_address;
        return is_address && !VOID_TYPE_P(to) && TREE_CODE(to) != BOOLEAN_TYPE && can_hold_address(to);
    }
    tree const source = pointed_type(from);
    tree const target = pointed_type(to);
    bool const is_related = CLASS_TYPE_P(source) && CLASS_TYPE_P(target) && COMPLETE_TYPE_P(source)
                         && COMPLETE_TYPE_P(target)
                         && (DERIVED_FROM_P(source, target) || DERIVED_FROM_P(target, source));
    return source != target && !is_related && !same_type_p(source, target);
}

// A builtin whose argument goes only into its result, which names the same object.
bool is_identity_builtin(tree callee) {
    return fndecl_built_in_p(callee, BUILT_IN_ASSUME_ALIGNED, BUILT_IN_EXPECT, BUILT_IN_CONSTANT_P);
}

// True for a handler of a sanitizer, which GCC adds to an operation such as a division.  It reports a fault and keeps
// no argument.
bool is_sanitizer_call(tree callee) {
    std::string_view const name = callee != NULL_TREE && fndecl_built_in_p(callee) && DECL_NAME(callee) != NULL_TREE
                                    ? IDENTIFIER_POINTER(DECL_NAME(callee))
                                    : "";
    return name.find("__ubsan_handle_") != std::string_view::npos;
}

// True for a check that a sanitizer adds to the access of an object.  It gives no value and keeps no address.
bool is_sanitizer_check(internal_fn function) {
    return function == IFN_UBSAN_NULL || function == IFN_UBSAN_BOUNDS || function == IFN_UBSAN_VPTR
        || function == IFN_UBSAN_PTR || function == IFN_UBSAN_OBJECT_SIZE;
}

// The names in one expression: its locals, its parameters and the calls that give a value, and the bits of its other
// origins.
struct Mention {
    std::vector<tree> names;
    Mask origins = 0;
};

// The reading of one body (the relations).
class CarryScan {
public:
    explicit CarryScan(tree function) {
        int index = 0;
        for (tree parameter = DECL_ARGUMENTS(function); parameter != NULL_TREE;
             parameter = DECL_CHAIN(parameter), ++index) {
            if (index < kMostParameters) {
                parameters_.emplace(parameter, index);
            }
        }
        count_ = index;
        static_cast<void>(cp_walk_tree_without_duplicates(&DECL_SAVED_TREE(function), &read_node, this));
    }

    // The facts of the body, when the relations of the whole body are known.  Complexity: the statements of the
    // body times the pairs of the parameters that one of them names.
    CarryFacts facts() {
        CarryFacts found;
        for (const Mention& mention : unclassified_) {
            found.unclassified |= mask_of(mention);
        }
        for (const Assignment& each : assignments_) {
            Mask const target = mask_of(each.target);
            Mask const value = mask_of(each.value);
            if ((target & kStatic) != 0) {
                found.unclassified |= value;
            }
            found.fed |= (value & (kStatic | kGiven)) != 0 ? target : 0;
            add_pairs(target, value, found.stored);
        }
        for (const Call& call : calls_) {
            add_call(call, found);
            found.callees.insert(call.callee);
        }
        for (const Mention& number : numbers_) {
            found.numbers |= mask_of(number);
        }
        for (const auto& [parameter, index] : parameters_) {
            found.numbers |= is_number(TREE_TYPE(parameter)) ? Mask{1} << index : 0;
        }
        for (const Assignment& each : counts_) {
            add_count(each, found);
        }
        found.reads_static = reads_static_;
        return found;
    }

private:
    struct Assignment {
        Mention target;
        Mention value;
    };
    struct Call {
        unsigned callee = 0;
        std::vector<Mention> arguments;
    };

    std::unordered_map<tree, int> parameters_;
    int count_ = 0;
    std::vector<Mention> unclassified_;
    std::vector<Assignment> assignments_;
    std::vector<Assignment> counts_;  // the assignments to a plain number
    std::vector<Mention> numbers_;  // the objects out of which the body reads a number
    bool reads_static_ = false;
    std::vector<Call> calls_;
    std::set<tree> classified_casts_;  // the casts of the addresses that a classified builtin gets
    // The locals in classes that a statement relates (union and find), and the parameters of each class.
    std::unordered_map<tree, tree> parents_;
    std::unordered_map<tree, Mask> related_;
    // The functions whose result a class of locals has, by their DECL_UID, with 0 for a call through a pointer.
    std::unordered_map<tree, std::set<unsigned>> givers_;

    tree root_of(tree name) {
        auto const known = parents_.emplace(name, name).first;
        if (known->second == name) {
            return name;
        }
        tree const root = root_of(known->second);
        parents_[name] = root;
        return root;
    }

    // Relates each name of the mentions with each other one.
    void relate(const std::vector<const Mention*>& mentions) {
        Mask parameters = 0;
        std::vector<tree> locals;
        for (const Mention* mention : mentions) {
            parameters |= mention->origins;
            for (tree const name : mention->names) {
                auto const parameter = parameters_.find(name);
                if (parameter != parameters_.end()) {
                    parameters |= Mask{1} << parameter->second;
                } else {
                    locals.push_back(name);
                }
            }
        }
        for (tree const local : locals) {
            tree const root = root_of(locals.front());
            tree const other = root_of(local);
            Mask const merged = related_[root] | related_[other] | parameters;
            parents_[other] = root;
            related_[root] = merged;
            auto const givers = givers_.find(other);
            if (root != other && givers != givers_.end()) {
                std::set<unsigned> const moved = std::move(givers->second);
                givers_.erase(givers);
                givers_[root].insert(moved.begin(), moved.end());
            }
        }
    }

    Mask mask_of(const Mention& mention) {
        Mask found = mention.origins;
        for (tree const name : mention.names) {
            auto const parameter = parameters_.find(name);
            found |= parameter != parameters_.end() ? Mask{1} << parameter->second : related_[root_of(name)];
        }
        return found;
    }

    // Adds each pair of a holder of HOLDERS and a lender of LENDERS.  A static variable and a value that a call
    // gives can come from each lender.
    void add_pairs(Mask holders, Mask lenders, std::set<CarryPair>& found) const {
        for (int holder = 0; holder < std::min(count_, kMostParameters); ++holder) {
            for (int lender = 0; lender < std::min(count_, kMostParameters); ++lender) {
                bool const is_lender = (lenders & (kStatic | kGiven | (Mask{1} << lender))) != 0;
                if (holder != lender && (holders & (Mask{1} << holder)) != 0 && is_lender) {
                    found.emplace(holder, lender);
                }
            }
        }
    }

    void add_call(const Call& call, CarryFacts& found) {
        Mask given = 0;
        for (const Mention& argument : call.arguments) {
            given |= mask_of(argument);
        }
        found.unclassified |= (given & kStatic) != 0 ? given : 0;
        for (std::size_t holder = 0; holder < call.arguments.size(); ++holder) {
            Mask const target = mask_of(call.arguments[holder]);
            add_pairs(target, target & ~(kStatic | kGiven), found.stored);
            for (int parameter = 0; parameter < std::min(count_, kMostParameters); ++parameter) {
                if ((target & (Mask{1} << parameter)) != 0) {
                    found.passes[parameter].emplace(call.callee, static_cast<int>(holder));
                }
            }
            for (std::size_t lender = 0; lender < call.arguments.size(); ++lender) {
                if (lender == holder) {
                    continue;
                }
                std::set<CarryPair> pairs;
                add_pairs(target, mask_of(call.arguments[lender]), pairs);
                for (const CarryPair& pair : pairs) {
                    found.calls[pair].insert(
                        CarryCall{call.callee, CarryPair{static_cast<int>(holder), static_cast<int>(lender)}});
                }
            }
        }
    }

    // The callback of cp_walk_tree that collects the names of an expression.  It enters no call and no temporary,
    // because the reading of that node relates its value with its operands.
    static tree read_name(tree* slot, int* walk_subtrees, void* data) {
        Mention& mention = *static_cast<Mention*>(data);
        tree const node = *slot;
        if (TYPE_P(node)) {
            *walk_subtrees = 0;
            return NULL_TREE;
        }
        if (TREE_CODE(node) == PARM_DECL || TREE_CODE(node) == RESULT_DECL) {
            // A local that the body returns can stand in the result itself.
            mention.names.push_back(node);
        } else if (VAR_P(node) && DECL_HAS_VALUE_EXPR_P(node)) {
            // A name of a structured binding and a capture stand for a part of a different object.
            Mention const behind = mention_of(DECL_VALUE_EXPR(node));
            mention.names.insert(mention.names.end(), behind.names.begin(), behind.names.end());
            mention.origins |= behind.origins;
        } else if (VAR_P(node)) {
            mention.names.push_back(node);
            // A const variable that holds an address can name an object that changes.
            bool const is_lasting = TREE_STATIC(node) || DECL_EXTERNAL(node);
            // A constant expression casts no address to a number.
            tree const type = strip_array_types(TREE_TYPE(node));
            bool const is_constant_number = is_number(type) && DECL_INITIALIZED_BY_CONSTANT_EXPRESSION_P(node);
            // No code of the program writes a variable that the compiler makes, such as the record of a sanitizer.
            bool const is_of_compiler = DECL_ARTIFICIAL(node) && !DECL_DECOMPOSITION_P(node);
            bool const can_change =
                !is_of_compiler && (!TREE_READONLY(node) || (can_hold_address(type) && !is_constant_number));
            mention.origins |= is_lasting && can_change ? kStatic : 0;
        } else if (TREE_CODE(node) == CALL_EXPR || TREE_CODE(node) == AGGR_INIT_EXPR) {
            *walk_subtrees = 0;
            mention.names.push_back(node);
            mention.origins |= TREE_CODE(node) == CALL_EXPR ? kGiven : 0;
        } else if (TREE_CODE(node) == TARGET_EXPR) {
            *walk_subtrees = 0;
            mention.names.push_back(TARGET_EXPR_SLOT(node));
        }
        return NULL_TREE;
    }

    static Mention mention_of(tree expression) {
        Mention found;
        if (expression != NULL_TREE) {
            static_cast<void>(cp_walk_tree_without_duplicates(&expression, &read_name, &found));
        }
        return found;
    }

    static tree read_node(tree* slot, int* walk_subtrees, void* data) {
        if (TYPE_P(*slot)) {
            *walk_subtrees = 0;
            return NULL_TREE;
        }
        static_cast<CarryScan*>(data)->read(*slot);
        return NULL_TREE;
    }

    void read(tree node) {
        switch (TREE_CODE(node)) {
            case DECL_EXPR:
                read_declaration(DECL_EXPR_DECL(node));
                return;
            case TARGET_EXPR:
                read_value(TARGET_EXPR_SLOT(node), TARGET_EXPR_INITIAL(node));
                return;
            case INIT_EXPR:
            case MODIFY_EXPR:
                read_value(TREE_OPERAND(node, 0), TREE_OPERAND(node, 1));
                return;
            case CALL_EXPR:
            case AGGR_INIT_EXPR:
                read_call(node);
                return;
            case ASM_EXPR:
                unclassified_.push_back(mention_of(ASM_OUTPUTS(node)));
                unclassified_.push_back(mention_of(ASM_INPUTS(node)));
                return;
            case NOP_EXPR:
            case CONVERT_EXPR:
                read_cast(node);
                return;
            case VIEW_CONVERT_EXPR:
            case BIT_CAST_EXPR:
                read_cast(node);
                read_number(node);
                return;
            case VAR_DECL:
                reads_static_ = reads_static_ || (mention_of(node).origins & kStatic) != 0;
                return;
            case COMPONENT_REF:
            case ARRAY_REF:
            case INDIRECT_REF:
            case MEM_REF:
            case BIT_FIELD_REF:
            case REALPART_EXPR:
            case IMAGPART_EXPR:
                read_number(node);
                return;
            default:
                return;
        }
    }

    // Notes the object out of which the body reads the number NODE.  The count of a borrow class and of an owner of the
    // base holds no piece of an address, because only their own code writes it.  A count can be a field of such a class,
    // and it can have a type of its own, as the one of a View has.
    void read_number(tree node) {
        tree const type = TREE_TYPE(node);
        tree const owner = TREE_CODE(node) == COMPONENT_REF ? DECL_CONTEXT(TREE_OPERAND(node, 1)) : NULL_TREE;
        if (!is_number(type)) {
            return;
        }
        bool const is_own_count =
            (owner != NULL_TREE && holds_own_count(owner)) || (TREE_CODE(type) == ENUMERAL_TYPE && is_detail(type));
        if (!is_own_count) {
            numbers_.push_back(mention_of(node));
        }
    }

    // The plain number of EACH takes its value.  The value of a call counts with the function that gives it, also
    // behind a local.
    void add_count(const Assignment& each, CarryFacts& found) {
        Mask const target = mask_of(each.target);
        Mask const value = mask_of(each.value);
        found.unclassified |= (target & kStatic) != 0 ? value : 0;
        found.fed |= (value & kStatic) != 0 ? target : 0;
        add_pairs(target, value & ~(kStatic | kGiven), found.counted);
        std::set<unsigned> callees;
        for (tree const name : each.value.names) {
            auto const givers = parameters_.count(name) == 0 ? givers_.find(root_of(name)) : givers_.end();
            if (givers != givers_.end()) {
                callees.insert(givers->second.begin(), givers->second.end());
            }
        }
        for (int holder = 0; holder < std::min(count_, kMostParameters); ++holder) {
            if ((target & (Mask{1} << holder)) != 0) {
                found.counting[holder].insert(callees.begin(), callees.end());
            }
        }
    }

    void read_declaration(tree decl) {
        if (decl == NULL_TREE || !VAR_P(decl)) {
            return;
        }
        read_value(decl, DECL_INITIAL(decl));
    }

    // TARGET gets VALUE.  A plain number field takes no address, and it relates nothing, because each read of a whole
    // object names the object.
    void read_value(tree target, tree value) {
        if (target == NULL_TREE || value == NULL_TREE) {
            return;
        }
        if (is_plain_number(target)) {
            counts_.push_back(Assignment{mention_of(target), mention_of(value)});
            return;
        }
        Assignment made{mention_of(target), mention_of(value)};
        relate({&made.target, &made.value});
        assignments_.push_back(std::move(made));
    }

    void read_cast(tree node) {
        tree const value = TREE_OPERAND(node, 0);
        tree const from = value != NULL_TREE ? TREE_TYPE(value) : NULL_TREE;
        tree const to = TREE_TYPE(node);
        if (from == NULL_TREE || TREE_CONSTANT(value) || classified_casts_.count(node) != 0) {
            return;
        }
        bool const copies_bits = TREE_CODE(node) == VIEW_CONVERT_EXPR || TREE_CODE(node) == BIT_CAST_EXPR;
        bool const is_new_type = can_hold_address(to) && !same_type_p(TYPE_MAIN_VARIANT(from), TYPE_MAIN_VARIANT(to));
        if (copies_bits ? is_new_type : is_unrelated_cast(from, to)) {
            unclassified_.push_back(mention_of(value));
        }
    }

    void read_call(tree node) {
        tree const callee = cp_get_callee_fndecl_nofold(node);
        Call call;
        int const count = argument_count(node);
        for (int index = 0; index < count; ++index) {
            call.arguments.push_back(mention_of(argument_at(node, index)));
        }
        // The object that an initializer of a class builds stands in the slot, and the constructor gets it first.
        // A different function that gives a class back gets each argument at its own place.
        if (TREE_CODE(node) == AGGR_INIT_EXPR && AGGR_INIT_VIA_CTOR_P(node) && AGGR_INIT_EXPR_SLOT(node) != NULL_TREE
            && count > 0) {
            call.arguments[0] = mention_of(AGGR_INIT_EXPR_SLOT(node));
        }
        // GCC keeps some builtins as internal functions, which have no declaration: launder, the attribute assume, and
        // the checks of a sanitizer.
        bool const is_internal = TREE_CODE(node) == CALL_EXPR && CALL_EXPR_FN(node) == NULL_TREE;
        if (is_sanitizer_call(callee) || (is_internal && is_sanitizer_check(CALL_EXPR_IFN(node)))) {
            return;
        }
        if (callee == NULL_TREE || !fndecl_built_in_p(callee) || !is_classified_builtin(callee, node)) {
            bool const is_clone = callee != NULL_TREE && DECL_CLONED_FUNCTION_P(callee);
            tree const giver = is_clone ? DECL_CLONED_FUNCTION(callee) : callee;
            givers_[root_of(node)].insert(giver != NULL_TREE ? DECL_UID(giver) : 0);
        }
        Mention const result{{node}, 0};
        std::vector<const Mention*> related{&result};
        for (const Mention& argument : call.arguments) {
            related.push_back(&argument);
        }
        relate(related);
        if (is_internal && (CALL_EXPR_IFN(node) == IFN_LAUNDER || !gets_address(node))) {
            return;
        }
        if (callee == NULL_TREE || (fndecl_built_in_p(callee) && !is_classified_builtin(callee, node))) {
            unclassified_.insert(unclassified_.end(), call.arguments.begin(), call.arguments.end());
            if (callee == NULL_TREE && TREE_CODE(node) == CALL_EXPR) {
                unclassified_.push_back(mention_of(CALL_EXPR_FN(node)));
            }
            reads_static_ = true;
            return;
        }
        if (fndecl_built_in_p(callee)) {
            for (int index = 0; index < count; ++index) {
                for (tree value = argument_at(node, index); value != NULL_TREE && CONVERT_EXPR_P(value);
                     value = TREE_OPERAND(value, 0)) {
                    classified_casts_.insert(value);
                }
            }
            // An atomic builtin on a plain number puts its other arguments into this number.
            for (std::size_t given = 1; given < call.arguments.size(); ++given) {
                counts_.push_back(Assignment{call.arguments[0], call.arguments[given]});
            }
        } else {
            tree const function = DECL_CLONED_FUNCTION_P(callee) ? DECL_CLONED_FUNCTION(callee) : callee;
            call.callee = DECL_UID(function);
            if (DECL_ARTIFICIAL(function) && !LAMBDA_FUNCTION_P(function)) {
                written_functions.insert(call.callee);
            }
            calls_.push_back(std::move(call));
        }
    }

    // True when an argument of the call NODE is an address.
    static bool gets_address(tree node) {
        bool is_address = false;
        for (int index = 0; index < argument_count(node); ++index) {
            tree const argument = argument_at(node, index);
            is_address = is_address || (argument != NULL_TREE && INDIRECT_TYPE_P(TREE_TYPE(argument)));
        }
        return is_address;
    }

    // True when the builtin CALLEE of the call NODE can bring no address into an object: it gives an argument back,
    // no argument is an address, or it is an atomic builtin and each address names a plain number.  A builtin that
    // copies a run can go past the word that its address names.
    static bool is_classified_builtin(tree callee, tree node) {
        if (is_identity_builtin(callee)) {
            return true;
        }
        std::string_view const name = DECL_NAME(callee) != NULL_TREE ? IDENTIFIER_POINTER(DECL_NAME(callee)) : "";
        bool const is_atomic = name.rfind("__atomic_", 0) == 0 || name.rfind("__sync_", 0) == 0;
        bool is_classified = true;
        for (int index = 0; index < argument_count(node); ++index) {
            tree value = argument_at(node, index);
            // A builtin takes its address as a pointer to void, so the cast shows the type of the word.
            while (value != NULL_TREE && (CONVERT_EXPR_P(value) || TREE_CODE(value) == NON_LVALUE_EXPR)) {
                value = TREE_OPERAND(value, 0);
            }
            bool const is_address = value != NULL_TREE && INDIRECT_TYPE_P(TREE_TYPE(value));
            bool const is_number =
                is_address && is_atomic && TREE_CODE(value) == ADDR_EXPR && is_plain_number(TREE_OPERAND(value, 0));
            is_classified = is_classified && (!is_address || is_number);
        }
        return is_classified;
    }
};

// The state of the search for one pair of one function: in work, or the answer.
enum class CarryAnswer : std::uint8_t {
    in_work,
    stores,
    stores_nothing,
};

// The answer for each pair that the unit asked.  A pair on a cycle of calls stores from each start, so the answers do
// not depend on the order of the questions.
std::map<CarryCall, CarryAnswer> carry_answers;

// A parameter of a function, by the DECL_UID of the function and its index.
using Parameter = std::pair<unsigned, int>;

// The answers for each parameter that the unit asked (can_leave, can_be_fed and gives_number), and for each function
// (can_read_static).
std::map<Parameter, bool> leave_answers;
std::map<Parameter, bool> feed_answers;
std::map<Parameter, bool> number_answers;
std::map<unsigned, bool> static_answers;

// The facts of the body of CALLEE, or null when the unit has no body of it.  The first question reads the body.  A
// reference to const can be a holder too, because the body can write a mutable member or cast the const away.  A body
// with no parameter can read a static variable.  Complexity: linear in the body.
const CarryFacts* facts_of(unsigned callee) {
    auto const known = carry_facts.find(callee);
    if (known != carry_facts.end()) {
        return &known->second;
    }
    tree const function = body_in_unit(callee);
    if (function == NULL_TREE) {
        return nullptr;
    }
    CarryFacts facts = CarryScan{function}.facts();
    facts.count = list_length(DECL_ARGUMENTS(function));
    return &carry_facts.emplace(callee, std::move(facts)).first->second;
}

// True when HAS_FORM is true for the facts of the parameter START, or for a parameter of a callee that gets it, at each
// depth.  A callee with no body in the unit has each form, apart from a function that the compiler writes.  ANSWERS
// keeps the answer.  Complexity: linear in the calls that the parameter reaches, one time for each parameter that the
// unit asks.
template <typename HasForm>
bool reaches_form(Parameter start, std::map<Parameter, bool>& answers, HasForm has_form) {
    auto const known = answers.find(start);
    if (known != answers.end()) {
        return known->second;
    }
    std::set<Parameter> seen{start};
    std::vector<Parameter> open{start};
    bool is_found = false;
    while (!open.empty() && !is_found) {
        auto const [function, index] = open.back();
        open.pop_back();
        const CarryFacts* const facts = facts_of(function);
        if (facts == nullptr) {
            is_found = written_functions.count(function) == 0;
            continue;
        }
        is_found = index >= std::min(facts->count, kMostParameters) || has_form(*facts, Mask{1} << index);
        auto const passes = facts->passes.find(index);
        if (passes == facts->passes.end()) {
            continue;
        }
        for (Parameter const& next : passes->second) {
            if (seen.insert(next).second) {
                open.push_back(next);
            }
        }
    }
    answers.emplace(start, is_found);
    return is_found;
}

// True when the body of CALLEE, or a callee of it, can put its parameter PARAMETER into a place that the family does
// not classify, as a static variable.
bool can_leave(unsigned callee, int parameter) {
    return reaches_form(Parameter{callee, parameter}, leave_answers,
                        [](const CarryFacts& facts, Mask bit) { return (facts.unclassified & bit) != 0; });
}

// True when the object of the parameter PARAMETER can get a value out of static storage in CALLEE, or in a callee of
// it.  An earlier call can have put the borrow there.
bool can_be_fed(unsigned callee, int parameter) {
    return reaches_form(Parameter{callee, parameter}, feed_answers, [](const CarryFacts& facts, Mask bit) {
        return ((facts.fed | facts.unclassified) & bit) != 0;
    });
}

// True when CALLEE, or a callee of it, reads a number out of its parameter PARAMETER that can be a piece of an address.
bool gives_number(unsigned callee, int parameter) {
    return reaches_form(Parameter{callee, parameter}, number_answers,
                        [](const CarryFacts& facts, Mask bit) { return (facts.numbers & bit) != 0; });
}

// True when FUNCTION, or a callee of it at some depth, can read a static variable.  Complexity: linear in the calls
// that the function reaches, one time for each function that the unit asks.
bool can_read_static(unsigned function) {
    auto const known = static_answers.find(function);
    if (known != static_answers.end()) {
        return known->second;
    }
    std::set<unsigned> seen{function};
    std::vector<unsigned> open{function};
    bool is_found = false;
    while (!open.empty() && !is_found) {
        unsigned const next = open.back();
        open.pop_back();
        const CarryFacts* const facts = facts_of(next);
        is_found = facts == nullptr ? written_functions.count(next) == 0 : facts->reads_static;
        if (facts == nullptr) {
            continue;
        }
        for (unsigned const callee : facts->callees) {
            if (seen.insert(callee).second) {
                open.push_back(callee);
            }
        }
    }
    static_answers.emplace(function, is_found);
    return is_found;
}

// True when a plain number of the holder can take a piece of an address in the callee of ASKED: a number out of the
// lender, or a number that a call can read out of static storage.
bool can_take_piece(const CarryFacts& facts, const CarryCall& asked) {
    if (facts.counted.count(asked.pair) != 0 && gives_number(asked.callee, asked.pair.second)) {
        return true;
    }
    auto const counting = facts.counting.find(asked.pair.first);
    return counting != facts.counting.end()
        && std::any_of(counting->second.begin(), counting->second.end(), can_read_static);
}

// Complexity: linear in the calls that the pair reaches, one time for each pair of the unit.
bool can_carry_pair(const CarryCall& asked) {
    auto const [answer, is_new] = carry_answers.emplace(asked, CarryAnswer::in_work);
    if (!is_new) {
        return answer->second != CarryAnswer::stores_nothing;
    }
    const CarryFacts* const facts = facts_of(asked.callee);
    auto const [holder, lender] = asked.pair;
    int const count = facts != nullptr ? std::min(facts->count, kMostParameters) : 0;
    bool can_store = holder < 0 || lender < 0 || holder >= count || lender >= count || holder == lender;
    if (!can_store) {
        Mask const both = (Mask{1} << holder) | (Mask{1} << lender);
        can_store = (facts->unclassified & both) != 0 || facts->stored.count(asked.pair) != 0
                 || can_leave(asked.callee, lender) || can_be_fed(asked.callee, holder)
                 || can_take_piece(*facts, asked);
        auto const calls = facts->calls.find(asked.pair);
        if (!can_store && calls != facts->calls.end()) {
            can_store = std::any_of(calls->second.begin(), calls->second.end(), can_carry_pair);
        }
    }
    answer->second = can_store ? CarryAnswer::stores : CarryAnswer::stores_nothing;
    return can_store;
}

}  // namespace

bool can_carry(unsigned callee, int holder, int lender) {
    return can_carry_pair(CarryCall{callee, CarryPair{holder, lender}});
}

void finish_carries() {
    carry_facts.clear();
    carry_answers.clear();
    leave_answers.clear();
    feed_answers.clear();
    number_answers.clear();
    static_answers.clear();
    written_functions.clear();
}

}  // namespace crucible_plugin
