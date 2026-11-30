// The family specialization home: each specialization of a template of the
// tree stands in the home of its template, unless the template carries the
// open mark.  C++ has no orphan rule, so each unit can specialize each
// template that it can name.  A specialization of a trait in a different file
// changes what each gate that reads the trait admits.  The rule
// specialization-home closes that route for each template of the tree, and
// one mark opens a template that the design extends from each file.
//
// Templates
//     Each class template, variable template and function template whose
//     home stands in a file of the source root or of the build directory.  A
//     template of a header outside the root, such as std::tuple_size, is no
//     template of the rule, and neither is a template of a host file or of a
//     kernel file.  A template that a home row of the rule table governs is a
//     template of the rule home (home.cpp, the rows), and the rule home gives
//     this rule each other template (home.cpp, the templates with no row).
//     An explicit specialization of a function template can give the function
//     a different body, such as one with no bounds check, and it is a friend
//     of each class that befriends the template.  So a function template
//     stays in its home as a class template does, also when a home row
//     governs it, and also with a marker or a brand that the file of the
//     specialization defines.
//
// Home
//     The home of a template is the file that defines it, or the file of its
//     first declaration when the unit does not define it.  The check file of a
//     header, test/layer/checks/LAYER/PATH.cpp, stands where
//     include/LAYER/PATH.h stands (home.cpp, the place).
//
// Sites
//     The family home reads the sites of a template (home.cpp, the sites):
//     each explicit and each partial specialization on its lists, each
//     explicit specialization of a member of an implicit instantiation, and
//     each explicit specialization of a function template.  The place of a
//     site is the expansion point of its location.
//
// Open mark
//     A class template or a variable template that the design opens to each
//     file carries the P3394 annotation foundation::open_extension of
//     include/foundation/OpenExtension.h on its primary declaration, with its
//     reason.  A coherent specialization of a marked template is no finding
//     (see the coherence below).  The mark does not open a function template: a
//     specialization for a marker of the file would still be a friend of each
//     class that befriends the template, and a type extends a function
//     through an overload beside its own definition.  GCC
//     merges the annotation of a redeclaration into the template, and an
//     annotation keeps no location, so a second declaration in a different
//     file can add the mark.  Thus each marked template gives the record
//     open-extension at its home, and the module of the rule refuses a record
//     that no ledger row admits.  The ledger is the roster of the open
//     templates, and a mark that a unit adds gives a record with no row.
//
// Coherence
//     The open mark opens a template to each file for the types of that file
//     only, as the orphan rule of Rust does.  A marked template gives each
//     argument type its protocol, such as the key of the niche of a type.  A
//     specialization for a type of a different file then gets that authority,
//     and a door of the type can build a value that no valid value holds.  So
//     a site of a marked template outside its home is coherent only when the
//     file of the site defines each top-level template argument.  The head of
//     an argument is the class at namespace scope that holds it: the class
//     itself, its outermost enclosing class, or the primary template of an
//     instance.  An argument is owned when the file that defines its head
//     is the file of the site, and an enumeration is owned in the same way.  A
//     template template argument is owned where its template is defined, and
//     a pack when each element is owned.  Each other argument is owned by no
//     file: a fundamental type, a pointer, a reference, an array, a function
//     type, a template parameter, a lambda, a class that the unit only
//     declares, and a value.  The paths compare with read_as(), so a check
//     file counts as its header.  The base has no exemption: a base file that
//     specializes a marked template for a type of a different file is an
//     orphan too.
//
// Forward declaration
//     A unit can declare a template before the header that declares it.  The
//     plugin gets no event for the declaration in the header.  GCC moves the
//     place of a class template to its definition, so a forward declaration
//     moves the home of a class template only when no unit defines it.  Then
//     each specialization in the header stands outside that home, so the unit
//     still gives the kind specialization.  Only a class template whose
//     header holds no specialization and no definition escapes, and a gate
//     cannot read such a template, because each use of it is incomplete.
//     GCC keeps the place of the first declaration of a variable template,
//     also after its definition, so a forward declaration moves its home.
//     Such a declaration needs extern, and GCC keeps that flag on the
//     pattern.  So a variable template with extern and an initializer gives
//     the kind forward-declaration at the place that GCC keeps.  A template
//     of the namespace foundation or fixy that a file outside the base
//     declares first is a finding of the rule base-namespace too
//     (namespace.cpp).
//
// Kinds
//     specialization     a site outside the home of a template with no open
//                        mark.  Its entity is the template
//     orphan             a site outside the home of a template with the open
//                        mark that is not coherent (see the coherence above).  Its
//                        entity is the template
//     forward-declaration
//                        a variable template that a unit declares with
//                        extern before its definition, at that declaration
//     open-extension     a record: a template with the open mark, at its home
//
// Errors
//     Each finding of the first three kinds is a compile error in each build
//     and each mode (is_each_mode_kind of plugin.h), so a forged
//     specialization does not compile.  The record open-extension is no
//     error, and the module of the rule judges it against the ledger.  The
//     message of an error does not start with "quarantine: ", as the error of
//     the contract rule does not.  The driver of the negative fixtures then
//     keeps it, and a regex of a fixture can read it.  A test of a forged
//     specialization puts it in an opt-out region of the reason class PROBE:,
//     and the rule quarantine counts the opted-out finding with the reason of
//     the region.
//
// Activation
//     The argument specialization-home=on turns on the rule (plugin.cpp), and
//     Quarantine.cmake gives it to each compile of the tree.  A compile of a
//     plant of a different rule has no such argument, so its report holds no
//     line of the rule, and the family home reads no template with no row.

#include "plugin.h"

namespace crucible_plugin {

namespace {

// The facts of the home of one template (see the home above): whether the rule reads the
// template, whether the open mark opens it, whether it is a function
// template, the path that a site compares, and the qualified name of the
// template.
struct TemplateHome {
    bool is_tree = false;
    bool is_open = false;
    bool is_function = false;
    std::string path;
    std::string entity;
};

// The facts of a template that the error of a site gives (see the errors above).
struct SiteHome {
    std::string path;
    bool is_function = false;
};

bool is_active = false;

// The facts of each most general template, cleared at each garbage collection
// (on_collection), because a tree keys the map.
std::unordered_map<tree, TemplateHome> homes_by_template;

// The home of the template of each site that gives a finding, for the error
// of the site (see the errors above).  The key is the place and the entity of
// the finding, as the key of a finding is, so two templates of one name in
// two files keep two homes.  No tree keys the map, so it stays for the unit.
std::unordered_map<std::string, SiteHome> site_homes;

// The key of site_homes for a site at FILE, LINE and COLUMN of ENTITY.
std::string site_key(const FileEntry* file, int line, int column, const std::string& entity) {
    return file->relative + ':' + std::to_string(line) + ':' + std::to_string(column) + ' ' + entity;
}

struct Names {
    tree open_extension = NULL_TREE;
};

Names names;

void make_names() {
    if (names.open_extension == NULL_TREE) {
        names.open_extension = get_identifier("open_extension");
    }
}

// True when the primary template general carries the open mark, an annotation
// of the class foundation::open_extension: on the pattern class of a class
// template, or on the pattern variable of a variable template.  Complexity:
// linear in the attributes.
bool carries_open_mark(tree general) {
    tree result = DECL_TEMPLATE_RESULT(general);
    if (result == NULL_TREE) {
        return false;
    }
    tree attributes = TREE_CODE(result) == TYPE_DECL ? TYPE_ATTRIBUTES(TREE_TYPE(result)) : DECL_ATTRIBUTES(result);
    return carries_base_annotation(attributes, names.open_extension, NULL_TREE);
}

// True when general is a variable template that a declaration with extern
// introduced before its definition (see the forward declaration above).
bool is_forward_declared_variable(tree general) {
    tree result = DECL_TEMPLATE_RESULT(general);
    return result != NULL_TREE && VAR_P(result) && DECL_LANG_SPECIFIC(result) != nullptr && DECL_THIS_EXTERN(result)
        && DECL_INITIAL(result) != NULL_TREE;
}

// The facts of the home of general, a most general template, made and kept on
// the first request.  The first request also gives the record open-extension
// of a marked template and the finding forward-declaration, at the home.
// Complexity: O(depth of the scopes and the attributes) on the first request.
const TemplateHome& home_of(tree general) {
    auto found = homes_by_template.find(general);
    if (found != homes_by_template.end()) {
        return found->second;
    }
    TemplateHome home;
    location_t defining = defining_location(general);
    const FileEntry* file = file_at(defining);
    if (file != nullptr && file->file_class != FileClass::exempt) {
        tree result = DECL_TEMPLATE_RESULT(general);
        home.is_tree = true;
        home.path = read_as(file->relative);
        home.entity = qualified_name(general);
        home.is_function = result != NULL_TREE && TREE_CODE(result) == FUNCTION_DECL;
        home.is_open = !home.is_function && carries_open_mark(general);
        Place place = site_place(defining);
        if (place.file != nullptr && home.is_open) {
            add_finding(Kind::specialization_open_extension, nullptr, place, home.entity);
        }
        if (place.file != nullptr && is_forward_declared_variable(general)) {
            add_finding(Kind::specialization_forward_declaration, nullptr, place, home.entity);
        }
    }
    return homes_by_template.emplace(general, std::move(home)).first->second;
}

tree general_of(tree template_decl) {
    tree general = most_general_template(template_decl);
    return general != NULL_TREE ? general : template_decl;
}

// The path that defines the head of the template argument argument, or an
// empty path for an argument that no file owns (see the coherence above).
std::string head_path(tree argument) {
    if (argument == NULL_TREE) {
        return {};
    }
    if (TREE_CODE(argument) == TEMPLATE_DECL) {
        const FileEntry* file = file_at(defining_location(general_of(argument)));
        return file != nullptr ? read_as(file->relative) : std::string{};
    }
    if (!TYPE_P(argument)) {
        return {};
    }
    tree type = TYPE_MAIN_VARIANT(argument);
    if (TREE_CODE(type) != ENUMERAL_TYPE && (!CLASS_TYPE_P(type) || LAMBDA_TYPE_P(type))) {
        return {};
    }
    // The outermost class that holds the type: a nested class of a class of
    // a different file belongs to that file.
    for (int depth = 0; depth < kTypeDepth; ++depth) {
        tree context = CP_TYPE_CONTEXT(type);
        if (context == NULL_TREE || !TYPE_P(context)) {
            break;
        }
        type = TYPE_MAIN_VARIANT(context);
    }
    tree decl = TYPE_MAIN_DECL(type);
    if (decl == NULL_TREE || DECL_FUNCTION_SCOPE_P(decl)) {
        return {};
    }
    location_t location = UNKNOWN_LOCATION;
    if (CLASS_TYPE_P(type) && CLASSTYPE_TEMPLATE_INFO(type) != NULL_TREE
        && TREE_CODE(CLASSTYPE_TI_TEMPLATE(type)) == TEMPLATE_DECL) {
        tree general = general_of(CLASSTYPE_TI_TEMPLATE(type));
        tree pattern = DECL_TEMPLATE_RESULT(general);
        if (pattern == NULL_TREE || !COMPLETE_TYPE_P(TREE_TYPE(pattern))) {
            return {};
        }
        location = defining_location(general);
    } else if (COMPLETE_TYPE_P(type) && !uses_template_parms(type)) {
        location = DECL_SOURCE_LOCATION(decl);
    }
    const FileEntry* file = file_at(location);
    return file != nullptr ? read_as(file->relative) : std::string{};
}

// True when the file path owns argument, or each element of a pack.
bool owns_argument(tree argument, const std::string& path) {
    if (argument != NULL_TREE && ARGUMENT_PACK_P(argument)) {
        tree elements = ARGUMENT_PACK_ARGS(argument);
        for (int index = 0; index < TREE_VEC_LENGTH(elements); ++index) {
            if (!owns_argument(TREE_VEC_ELT(elements, index), path)) {
                return false;
            }
        }
        return true;
    }
    return head_path(argument) == path;
}

// True when the file path owns each top-level argument of arguments (see
// the coherence above).  A site with no argument is no coherent site.  Complexity:
// linear in the arguments and the depth of their scopes.
bool owns_arguments(tree arguments, const std::string& path) {
    tree inner = arguments != NULL_TREE ? INNERMOST_TEMPLATE_ARGS(arguments) : NULL_TREE;
    if (inner == NULL_TREE || TREE_CODE(inner) != TREE_VEC || TREE_VEC_LENGTH(inner) == 0) {
        return false;
    }
    for (int index = 0; index < TREE_VEC_LENGTH(inner); ++index) {
        if (!owns_argument(TREE_VEC_ELT(inner, index), path)) {
            return false;
        }
    }
    return true;
}

void on_collection(void*, void*) { homes_by_template.clear(); }

}  // namespace

bool is_specialization_home_active() { return is_active; }

bool read_template_home(tree template_decl) {
    if (!is_active || template_decl == NULL_TREE || TREE_CODE(template_decl) != TEMPLATE_DECL) {
        return false;
    }
    const TemplateHome& home = home_of(general_of(template_decl));
    return home.is_tree && !home.is_open;
}

bool reads_template_sites(tree template_decl) {
    if (!is_active || template_decl == NULL_TREE || TREE_CODE(template_decl) != TEMPLATE_DECL) {
        return false;
    }
    return home_of(general_of(template_decl)).is_tree;
}

void note_template_site(tree template_decl, tree arguments, location_t location) {
    if (!is_active) {
        return;
    }
    const TemplateHome& home = home_of(general_of(template_decl));
    if (!home.is_tree) {
        return;
    }
    Place place = site_place(location);
    if (place.file == nullptr) {
        return;
    }
    std::string path = read_as(place.file->relative);
    if (path == home.path) {
        return;
    }
    Kind kind = Kind::specialization_outside_home;
    if (home.is_open) {
        if (owns_arguments(arguments, path)) {
            return;
        }
        kind = Kind::specialization_orphan;
    }
    site_homes.emplace(site_key(place.file, place.line, place.column, home.entity),
                       SiteHome{home.path, home.is_function});
    add_finding(kind, nullptr, place, home.entity);
}

void report_specialization(const Finding& finding) {
    const char* entity = finding.entity.c_str();
    auto found = finding.file != nullptr
                   ? site_homes.find(site_key(finding.file, finding.line, finding.column, finding.entity))
                   : site_homes.end();
    const char* home = found != site_homes.end() ? found->second.path.c_str() : "";
    bool is_function = found != site_homes.end() && found->second.is_function;
    switch (finding.kind) {
        case Kind::specialization_outside_home: {
            error_at(finding.spelling, "this file specializes the template %qs outside its home %qs", entity, home);
            if (is_function) {
                inform(finding.spelling,
                       "an explicit specialization gives the function a different body, and it is a friend of "
                       "each class that befriends the template, also for a marker or a brand of this file");
                inform(finding.spelling,
                       "move the specialization into %qs.  The open mark does not open a function template, so a "
                       "type of a different file extends the function through an overload beside its definition",
                       home);
                break;
            }
            inform(finding.spelling,
                   "C++ has no orphan rule, so a specialization in a different file changes what each gate that "
                   "reads the template admits");
            inform(finding.spelling,
                   "move the specialization into %qs, or give the template the annotation "
                   "%<foundation::open_extension%> with its reason and a row of the rule specialization-home",
                   home);
            break;
        }
        case Kind::specialization_orphan: {
            error_at(finding.spelling,
                     "this file specializes the extension point %qs for a type that a different file defines", entity);
            inform(finding.spelling,
                   "the open mark opens a template to each file for its own types only, so a specialization for a "
                   "type of a different file gets the authority that the template gives that type");
            inform(finding.spelling,
                   "specialize the template in the file that defines each of its arguments, or in its home %qs", home);
            break;
        }
        case Kind::specialization_forward_declaration:
            error_at(finding.spelling,
                     "this file declares the variable template %qs with %<extern%> before its definition, so the home "
                     "of the template moves here",
                     entity);
            inform(finding.spelling, "include the header that defines the template, and remove the declaration");
            break;
        default:
            return;
    }
    inform(finding.spelling,
           "a test of a forged specialization puts it in a %<CRUCIBLE_I_KNOW_WHAT_IM_DOING(\"PROBE: reason\")%> "
           "region of %<foundation/Quarantine.h%>");
}

void register_specialization_home(const char* plugin_name) {
    is_active = true;
    make_names();
    register_callback(plugin_name, PLUGIN_GGC_START, on_collection, nullptr);
}

}  // namespace crucible_plugin
