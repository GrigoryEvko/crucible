// The family abi boundary: the rule abi-boundary.  An opt-out region of the
// class ABI holds the boundary with a foreign library, such as PyTorch, the
// C API of CPython or a C caller.  Each statement of such a region takes or
// gives a foreign value.  A statement that computes on own data belongs in
// code of base types outside the region, where the rules of the base read it.
// The rule counts each statement of an ABI region that names no foreign
// entity.
//
// Foreign entity
//     A declaration of a library file (library_of of plugin.h): the standard
//     library, the C library, and each header outside the source root, such
//     as a header of PyTorch or of CPython.  A type is foreign when the
//     declaration of its class, union or enumeration is foreign, also behind
//     a pointer, a reference or an array, and when a type argument of its
//     class template is foreign.  An instance of a function template is
//     foreign when one of its type arguments is foreign, such as a call that
//     names an operator struct of PyTorch only as a template argument.  A
//     statement names a foreign entity when a declaration that it names, the
//     type of an expression in it, or a type that it spells is foreign.
//
// Statements
//     PLUGIN_PRE_GENERICIZE gives the body of each function that is not a
//     template, and of each instance of a template, that the rules of each
//     body read (is_body_read_here of plugin.h).  The rule walks the
//     statement tree of the body:
//       * A statement list, a block, a cleanup and a try block hold
//         statements, and the rule walks each of them.
//       * An if, a switch, a while, a do and a for statement is a branch or a
//         loop.  It is the kind own-control when its condition names no
//         foreign entity.  For a for statement the condition is its
//         condition, and for a range for it is the range.  The rule then
//         walks the statements of its arms and of its body.
//       * A declaration of a variable with no initializer, a break, a
//         continue, a goto, a label and a statement with no side effect give
//         no line: they compute nothing.
//       * A return gives no line, with or without a value.  A region exists
//         to hand a value across the boundary, so its return is the boundary
//         act.  The statements that compute the value before the return
//         count as each other statement.
//       * Each other statement is the kind own-statement when it names no
//         foreign entity.  A declaration of a variable with an initializer
//         counts with its type and its initializer.
//     A statement counts only inside a region of the class ABI.  A region of
//     the class C-HEADER is what a C compiler reads, so the rule reads none of
//     its statements.  A lambda body is a function of its own, so the rule
//     reads its statements in their own body.
//
// Instances
//     An instance of a template gives the types of its arguments to each
//     statement.  One statement of a template can name a foreign entity in
//     one instance and none in another, and it counts in each instance that
//     gives it none.  The report holds one line for each statement and kind.
//
// Lines
//     The place of a line is the place of its statement, and its entity is the
//     key CLASS[tag] of its region.  The ledger counts the lines of each
//     directory, kind and key, and a count can only fall
//     (assay.guard.engines.plugin.abi_boundary).  The lines are in report
//     mode, and no line is a compile error.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The class of a region whose statements the rule reads, with the bracket of
// its tag (the key CLASS[tag] of regions.cpp).
constexpr char kAbiKeyPrefix[] = "ABI[";

// True when TYPE is foreign (the foreign entity).  Complexity: linear in the
// types that TYPE reaches, at most kTypeDepth.
bool is_foreign_type(tree type, int depth);

// True when a type argument of the innermost level of ARGUMENTS is foreign.
bool has_foreign_type_argument(tree arguments, int depth) {
    if (arguments == NULL_TREE || TREE_CODE(arguments) != TREE_VEC) {
        return false;
    }
    tree innermost = INNERMOST_TEMPLATE_ARGS(arguments);
    for (int index = 0; innermost != NULL_TREE && index < TREE_VEC_LENGTH(innermost); ++index) {
        tree argument = TREE_VEC_ELT(innermost, index);
        if (argument != NULL_TREE && TYPE_P(argument) && is_foreign_type(argument, depth + 1)) {
            return true;
        }
    }
    return false;
}

// True when DECL is a declaration of a library file, has a foreign type, or
// is an instance of a function template with a foreign type argument, such as
// a call that names an operator struct of PyTorch only in its template
// arguments.
bool is_foreign_decl(tree decl, int depth) {
    if (decl == NULL_TREE || !DECL_P(decl)) {
        return false;
    }
    if (library_of(decl) != Library::none) {
        return true;
    }
    if (TREE_CODE(decl) == FUNCTION_DECL) {
        return DECL_LANG_SPECIFIC(decl) != nullptr && DECL_TEMPLATE_INFO(decl) != NULL_TREE
            && has_foreign_type_argument(DECL_TI_ARGS(decl), depth);
    }
    return is_foreign_type(TREE_TYPE(decl), depth + 1);
}

bool is_foreign_type(tree type, int depth) {
    for (; type != NULL_TREE && type != error_mark_node && depth < kTypeDepth; ++depth) {
        switch (TREE_CODE(type)) {
            case POINTER_TYPE:
            case REFERENCE_TYPE:
            case ARRAY_TYPE:
                type = TREE_TYPE(type);
                continue;
            case RECORD_TYPE:
            case UNION_TYPE:
            case ENUMERAL_TYPE:
                break;
            default:
                return false;
        }
        tree name = TYPE_NAME(TYPE_MAIN_VARIANT(type));
        if (name != NULL_TREE && DECL_P(name) && library_of(name) != Library::none) {
            return true;
        }
        return CLASS_TYPE_P(type) && CLASSTYPE_TEMPLATE_INFO(type) != NULL_TREE
            && has_foreign_type_argument(CLASSTYPE_TI_ARGS(type), depth);
    }
    return false;
}

// The callback of cp_walk_tree: it stops the walk at the first node that
// names a foreign entity.  A type is judged whole, so the walk does not go
// into it.
tree find_foreign(tree* node_pointer, int* walk_subtrees, void*) {
    tree node = *node_pointer;
    if (node == NULL_TREE) {
        return NULL_TREE;
    }
    if (TYPE_P(node)) {
        *walk_subtrees = 0;
        return is_foreign_type(node, 0) ? node : NULL_TREE;
    }
    if (DECL_P(node)) {
        *walk_subtrees = 0;
        return is_foreign_decl(node, 0) ? node : NULL_TREE;
    }
    if (EXPR_P(node) && is_foreign_type(TREE_TYPE(node), 0)) {
        return node;
    }
    return NULL_TREE;
}

// True when the tree at ROOT names a foreign entity.  Complexity: linear in
// the nodes of the tree.
bool names_foreign_entity(tree root) {
    if (root == NULL_TREE) {
        return false;
    }
    tree copy = root;
    return cp_walk_tree_without_duplicates(&copy, find_foreign, nullptr) != NULL_TREE;
}

// The key of the region of the class ABI that holds PLACE, or null when no
// such region holds it.  Regions do not nest, so the first region that holds
// the line is the one.  Complexity: O(regions).
const std::string* abi_key_at(const Place& place) {
    for (const Region& region : state.regions) {
        if (region.file == place.file && region.begin_line <= place.line
            && (region.end_line == 0 || place.line <= region.end_line)) {
            return region.tag_key.rfind(kAbiKeyPrefix, 0) == 0 ? &region.tag_key : nullptr;
        }
    }
    return nullptr;
}

// True when FILE holds a region of the class ABI.  Complexity: O(regions).
bool holds_abi_region(const FileEntry* file) {
    for (const Region& region : state.regions) {
        if (region.file == file && region.tag_key.rfind(kAbiKeyPrefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

// The location of a statement, or FALLBACK when it has none.
location_t location_of(tree node, location_t fallback) {
    return EXPR_P(node) && EXPR_HAS_LOCATION(node) ? EXPR_LOCATION(node) : fallback;
}

// Gives the line of KIND for the statement NODE when an ABI region holds it
// and IS_FOREIGN gives false.  The test of the region comes first, so a
// statement outside each region costs no walk of its tree.
void judge_own(Kind kind, tree node, location_t fallback, const std::function<bool()>& is_foreign) {
    Place place = place_of(location_of(node, fallback), Scope::quarantine);
    if (place.file == nullptr) {
        return;
    }
    const std::string* key = abi_key_at(place);
    if (key != nullptr && !is_foreign()) {
        add_finding(kind, nullptr, place, *key);
    }
}

// A branch or a loop: the line of own-control when CONDITION names no foreign
// entity.
void judge_control(tree node, tree condition, location_t fallback) {
    judge_own(Kind::abi_own_control, node, fallback, [condition] { return names_foreign_entity(condition); });
}

// True when NODE is a statement that computes nothing (the statements).
bool computes_nothing(tree node) {
    switch (TREE_CODE(node)) {
        case BREAK_STMT:
        case CONTINUE_STMT:
        case GOTO_EXPR:
        case LABEL_EXPR:
        case USING_STMT:
            return true;
        case RETURN_EXPR:
            return true;
        case CLEANUP_POINT_EXPR:
            // The front end wraps a return whose value has a side effect,
            // such as `return f(x);`, in a CLEANUP_POINT_EXPR.
            if (TREE_CODE(TREE_OPERAND(node, 0)) == RETURN_EXPR) {
                return true;
            }
            return !TREE_SIDE_EFFECTS(node);
        case DECL_EXPR: {
            tree decl = DECL_EXPR_DECL(node);
            return !VAR_P(decl) || DECL_INITIAL(decl) == NULL_TREE;
        }
        default:
            // An expression statement with no side effect, such as a cast
            // to void of a pure call that the front end folded, runs no code.
            return !TREE_SIDE_EFFECTS(node);
    }
}

// Walks the statements of the tree at NODE (the statements).  Complexity:
// linear in the nodes of the statement tree.
void walk_statements(tree node, location_t fallback) {
    if (node == NULL_TREE || node == error_mark_node) {
        return;
    }
    switch (TREE_CODE(node)) {
        case STATEMENT_LIST:
            for (tree_stmt_iterator item = tsi_start(node); !tsi_end_p(item); tsi_next(&item)) {
                walk_statements(tsi_stmt(item), fallback);
            }
            return;
        case BIND_EXPR:
            walk_statements(BIND_EXPR_BODY(node), fallback);
            return;
        case CLEANUP_STMT:
            walk_statements(CLEANUP_BODY(node), fallback);
            return;
        case TRY_BLOCK:
            walk_statements(TRY_STMTS(node), fallback);
            walk_statements(TRY_HANDLERS(node), fallback);
            return;
        case HANDLER:
            walk_statements(HANDLER_BODY(node), fallback);
            return;
        // The front end wraps the body of a noexcept function in a
        // MUST_NOT_THROW_EXPR, and the body of a function with a dynamic
        // exception specification in an EH_SPEC_BLOCK, when the unit has
        // exceptions on.  The statements of the body are the lines.
        case MUST_NOT_THROW_EXPR:
            walk_statements(TREE_OPERAND(node, 0), fallback);
            return;
        case EH_SPEC_BLOCK:
            walk_statements(EH_SPEC_STMTS(node), fallback);
            return;
        case IF_STMT:
            judge_control(node, IF_COND(node), fallback);
            walk_statements(THEN_CLAUSE(node), fallback);
            walk_statements(ELSE_CLAUSE(node), fallback);
            return;
        case SWITCH_STMT:
            judge_control(node, SWITCH_STMT_COND(node), fallback);
            walk_statements(SWITCH_STMT_BODY(node), fallback);
            return;
        case WHILE_STMT:
            judge_control(node, WHILE_COND(node), fallback);
            walk_statements(WHILE_BODY(node), fallback);
            return;
        case DO_STMT:
            judge_control(node, DO_COND(node), fallback);
            walk_statements(DO_BODY(node), fallback);
            return;
        case FOR_STMT:
            walk_statements(FOR_INIT_STMT(node), fallback);
            judge_control(node, FOR_COND(node), fallback);
            walk_statements(FOR_BODY(node), fallback);
            return;
        case RANGE_FOR_STMT:
            judge_control(node, RANGE_FOR_EXPR(node), fallback);
            walk_statements(RANGE_FOR_BODY(node), fallback);
            return;
        default:
            break;
    }
    if (computes_nothing(node)) {
        return;
    }
    // The walk of a declaration reaches its variable and not the initializer
    // of the variable, so the rule reads the two.
    judge_own(Kind::abi_own_statement, node, fallback, [node] {
        return TREE_CODE(node) == DECL_EXPR
                 ? is_foreign_decl(DECL_EXPR_DECL(node), 0) || names_foreign_entity(DECL_INITIAL(DECL_EXPR_DECL(node)))
                 : names_foreign_entity(node);
    });
}

void on_pre_genericize(void* gcc_data, void*) {
    tree function = static_cast<tree>(gcc_data);
    // A clone of a constructor or a destructor gets a second event on a copy
    // of a body that cp_genericize lowered (linear.cpp, on_pre_genericize_linear).
    if (function == NULL_TREE || TREE_CODE(function) != FUNCTION_DECL || DECL_SAVED_TREE(function) == NULL_TREE
        || DECL_CLONED_FUNCTION_P(function) || !is_body_read_here(function, UNKNOWN_LOCATION)) {
        return;
    }
    // The statements of a body stand in the file of the function, so a body
    // of a file with no ABI region costs no walk.
    Place place = place_of(DECL_SOURCE_LOCATION(function), Scope::quarantine);
    if (place.file == nullptr || !holds_abi_region(place.file)) {
        return;
    }
    walk_statements(DECL_SAVED_TREE(function), DECL_SOURCE_LOCATION(function));
}

}  // namespace

void register_abi_boundary(const char* plugin_name) {
    register_callback(plugin_name, PLUGIN_PRE_GENERICIZE, on_pre_genericize, nullptr);
}

}  // namespace crucible_plugin
