# ── Two libraries with no exceptions ─────────────────────────────────
#
# crucible_vessel and the level probe crucible_level include no header of
# PyTorch, so their units take the -fno-exceptions and -fno-rtti of the root
# CMakeLists.txt.  A raise that passes a frame with no exceptions runs no
# cleanup of that frame, so neither library calls code that can raise.  Two
# checks hold the fact.  The link of each library takes -z defs and names no
# library of PyTorch or of Python, so a call into such a library does not
# link.  The rule artifact-symbols reads both libraries in the vessel build,
# and it refuses an import of libstdc++ that its ledger does not hold.
add_library(crucible_vessel SHARED vessel_api.cpp level_note.cpp layout_note.cpp)
target_link_libraries(crucible_vessel PRIVATE crucible)

# ── The layout table of the vessel libraries ─────────────────────────
#
# Each vessel library compiles layout_note.cpp, so it carries an ELF note with
# the layout digest of the types and the C entries that the two libraries
# share (the note of layout_note.h).  The host tool crucible_layout_digest
# compiles the same unit, and writes the layout table of the build beside the
# libraries: the digest, and the size and the member offsets of each struct of
# the C ABI that ctypes mirrors (the table of layout_table.cpp).  The loader
# of the vessel refuses a library whose note differs from the table, and a
# ctypes Structure whose layout differs from it.  The link of each vessel
# library takes the table as an input (LINK_DEPENDS), so a build of one library
# writes the table of its build, and no compile of a library waits for the
# link of the tool.  The command reads only the tool, so it takes
# DEPENDS_EXPLICIT_ONLY: it then waits for no archive that the tool links.  A
# cross build cannot run the tool on the build host, and it has no table: no
# loader of the build host loads its libraries.
#
# A build with a TORCH_DIR also writes the version of its PyTorch into the table,
# from torch/version.py.  The loader refuses the dispatch library in a process
# with a PyTorch of another version, before a kernel of the library registers.
set(_crucible_layout_table "${CMAKE_BINARY_DIR}/lib/crucible_layout_digest.txt")
if(NOT CMAKE_CROSSCOMPILING)
    add_executable(crucible_layout_digest layout_table.cpp layout_note.cpp)
    target_link_libraries(crucible_layout_digest PRIVATE crucible)
    set(_crucible_torch_version_file "${TORCH_DIR}/torch/version.py")
    if(TORCH_DIR AND EXISTS "${_crucible_torch_version_file}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_crucible_torch_version_file}")
        file(STRINGS "${_crucible_torch_version_file}" _crucible_torch_version REGEX "^__version__ = '[^']+'$")
        string(REGEX REPLACE "^__version__ = '([^']+)'$" "\\1" _crucible_torch_version "${_crucible_torch_version}")
        set_source_files_properties(layout_table.cpp PROPERTIES
            COMPILE_DEFINITIONS "CRUCIBLE_TORCH_VERSION=\"${_crucible_torch_version}\"")
    endif()
    add_custom_command(OUTPUT "${_crucible_layout_table}"
        COMMAND sh -c "$<TARGET_FILE:crucible_layout_digest> > ${_crucible_layout_table}.tmp"
        COMMAND ${CMAKE_COMMAND} -E rename "${_crucible_layout_table}.tmp" "${_crucible_layout_table}"
        DEPENDS "$<TARGET_FILE:crucible_layout_digest>"
        DEPENDS_EXPLICIT_ONLY
        COMMENT "Writing the layout table of the vessel libraries"
        VERBATIM)
    add_custom_target(crucible_layout_table DEPENDS "${_crucible_layout_table}")
    set_property(TARGET crucible_vessel APPEND PROPERTY LINK_DEPENDS "${_crucible_layout_table}")
endif()

# ── The x86-64 level of the vessel libraries ─────────────────────────
#
# Each vessel library compiles level_note.cpp, so it carries an ELF note
# with the x86-64 level of its flags (the note of level_note.h).  A build at
# a level gives that file CRUCIBLE_X86_LEVEL_EXACT, and the note then says
# exact.  The loader of the vessel reads the note before it loads a library.
#
# The level probe libcrucible_level.so tells the loader the level of the
# host.  It compiles at -march=x86-64 in each build, after the flags of the
# build, so it runs on each x86_64 host.  It compiles the handler sources of
# foundation itself, because libfoundation.a has the level of the build.  It
# carries no sanitizer, so a Python process with no sanitizer runtime loads
# it in each build: the loader of the vessel, and the test launcher, which
# reads the level of the host before a test starts (the level of
# utils/assay/loop/teststep.py).
#
# The level root
#   The install of a build at a level puts the two vessel libraries into
#   lib/crucible/x86-64-LEVEL, and the install of each build puts the probe
#   into lib/crucible.  Four builds at the four levels with one prefix give a
#   level root, prefix/lib/crucible, from which the loader picks the level of
#   the host (CRUCIBLE_LEVEL_ROOT of crucible_native.py):
#     cmake --install BUILD --component vessel --prefix PREFIX
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    if(CRUCIBLE_X86_LEVEL)
        string(SUBSTRING "${CRUCIBLE_X86_LEVEL}" 1 1 _crucible_level_number)
        set_source_files_properties(level_note.cpp PROPERTIES
            COMPILE_DEFINITIONS CRUCIBLE_X86_LEVEL_EXACT=${_crucible_level_number})
        install(TARGETS crucible_vessel LIBRARY
            DESTINATION lib/crucible/x86-64-${CRUCIBLE_X86_LEVEL} COMPONENT vessel)
        if(TARGET crucible_layout_table)
            install(FILES "${_crucible_layout_table}"
                DESTINATION lib/crucible/x86-64-${CRUCIBLE_X86_LEVEL} COMPONENT vessel)
        endif()
    endif()
    # The probe links no archive of the base, so it compiles the memory symbols
    # of foundation too, with the flags of foundation_memory.  Without them it
    # takes memcpy and memset from glibc.  The symbols are hidden, and the
    # start hook of the copy reads CPUID when the probe loads.
    set(_crucible_level_memory ${CMAKE_SOURCE_DIR}/src/foundation/os/Memory.cpp)
    add_library(crucible_level SHARED level_probe.cpp ${CRUCIBLE_HANDLER_SOURCES} ${_crucible_level_memory})
    target_include_directories(crucible_level PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_link_libraries(crucible_level PRIVATE crucible_dialect)
    target_compile_options(crucible_level PRIVATE -march=x86-64 -mtune=generic)
    # The options of a source come after the options that crucible_dialect
    # gives, so -fno-sanitize=all ends each sanitizer of the build.  No other
    # target of this directory compiles these sources.  The link options of
    # crucible_dialect also name the sanitizer, and GCC then links its
    # runtime with --no-as-needed.  An item of the link libraries comes after
    # each link option, so -fno-sanitize=all there ends the sanitizer of the
    # link too.
    set_source_files_properties(level_probe.cpp ${CRUCIBLE_HANDLER_SOURCES} PROPERTIES
        COMPILE_OPTIONS -fno-sanitize=all)
    set_source_files_properties(${_crucible_level_memory} PROPERTIES
        COMPILE_OPTIONS "-fno-sanitize=all;-ffreestanding;-fno-tree-loop-distribute-patterns;-falign-functions=64")
    target_link_libraries(crucible_level PRIVATE -fno-sanitize=all)
    set_target_properties(crucible_level PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
    install(TARGETS crucible_level LIBRARY DESTINATION lib/crucible COMPONENT vessel)
    # The loader opens the probe before each vessel library, so a build of a
    # vessel library builds the probe too, such as the vessel step of the
    # gate, which builds only the two vessel libraries.
    add_dependencies(crucible_vessel crucible_level)
endif()

# ── Stdlib ABI ───────────────────────────────────────────────────────
#
# This file used to select libstdc++ over libc++ per target, because
# crucible_vessel and crucible_dispatch both compile the header-only
# Vigil into their own .so and a layout mismatch between them segfaults
# on the first cross-.so access.  The selection is gone: Crucible builds
# with GCC 16 only (see the Code Guide, "Toolchain"), which has one
# standard library and rejects -stdlib= outright.  Both .so files get
# libstdc++ 16 from the toolchain file, so they agree by construction.

set_target_properties(crucible_vessel PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
)

# ── Native dispatcher fallback (requires PyTorch fork) ───────────────
#
# Builds libcrucible_dispatch.so: registers TORCH_LIBRARY_IMPL fallback
# for DispatchKey::Crucible.  Loaded via torch.ops.load_library().
#
# The build has this library only when TORCH_DIR names a directory with
# torch/include and torch/lib of the patched PyTorch, which has
# DispatchKey::Crucible, the CrucibleState TLS and the generation of a
# storage (the patches of patches/).  The preset vessel gives TORCH_DIR the
# site-packages directory of the virtual environment .venv-torch-216:
#   cmake --preset vessel && cmake --build --preset vessel
#
set(TORCH_DIR "" CACHE PATH "The directory with torch/include and torch/lib of the patched PyTorch (DispatchKey::Crucible)")

# A find_library result and the interpreter of the vessel tests stay in the
# cache, so a later configure with a different TORCH_DIR would keep the
# libraries and the Python of the earlier one.  CRUCIBLE_TORCH_DIR_OF_CACHE
# holds the TORCH_DIR of the last lookup.  When TORCH_DIR differs, the five
# entries go, and the lookups below and in test/CMakeLists.txt find them in
# the new TORCH_DIR.
if(NOT "${TORCH_DIR}" STREQUAL "${CRUCIBLE_TORCH_DIR_OF_CACHE}")
    foreach(_torch_cached IN ITEMS TORCH_LIB C10_LIB TORCH_CPU_LIB TORCH_PYTHON_LIB CRUCIBLE_VESSEL_PYTHON)
        unset(${_torch_cached} CACHE)
    endforeach()
    set(CRUCIBLE_TORCH_DIR_OF_CACHE "${TORCH_DIR}" CACHE INTERNAL
        "The TORCH_DIR of the cached libraries of PyTorch and of the interpreter of the vessel tests")
endif()

if(TORCH_DIR AND EXISTS "${TORCH_DIR}/torch/include")
    # register.cpp holds one unboxed recording kernel per ATen operator and the
    # boxed fallback keeps catching everything no kernel claims, so the two
    # belong in one library: they share the Vigil handle in PyTorch's TLS, the
    # backward-window thread_local, and the metadata bridge in record_kernel.h.
    # Splitting them would give each .so its own copy of the header-only
    # Crucible and its own backward-window counter.
    add_library(crucible_dispatch SHARED
        crucible_fallback.cpp tensor_memory.cpp level_note.cpp layout_note.cpp)

    # PyTorch headers from the built fork.
    #
    # SYSTEM is load-bearing, not tidiness.  crucible propagates the full
    # PUBLIC warning set (-Werror -Wconversion -Wold-style-cast and ~190
    # more) onto every target that links it.  PyTorch's own headers do not
    # compile under it: with plain -I this target produces ~1300 errors
    # from inside c10 and ATen before reaching a line of Crucible code.
    # SYSTEM suppresses warnings from those headers while leaving every
    # warning armed for the vessel sources.
    add_library(crucible_torch_headers INTERFACE)
    target_include_directories(crucible_torch_headers SYSTEM INTERFACE
        "${TORCH_DIR}/torch/include"
        "${TORCH_DIR}/torch/include/torch/csrc/api/include"
    )
    # A unit that includes the headers of PyTorch keeps exceptions and RTTI,
    # because PyTorch raises c10::Error through its API.  The options of an
    # interface come after the -fno-exceptions -fno-rtti of the root
    # CMakeLists.txt, and the later flag wins.
    target_compile_options(crucible_torch_headers INTERFACE -fexceptions -frtti)

    # crucible is INTERFACE (header-only) — compiles into this target's ABI.
    # foundation is the sibling substrate's runtime: record_kernel.h binds the
    # recording step through a ::fixy role, and fixy is an INTERFACE target
    # over foundation, whose contract handler the binding's own checks reach.
    target_link_libraries(crucible_dispatch PRIVATE crucible fixy crucible_torch_headers)
    # crucible_dispatch_mode_op gives each op of CrucibleMode to
    # crucible_dispatch_op_ex of the vessel library, the one body of the
    # dispatch of records.  So the dispatch library needs the vessel library,
    # which stays beside it (the run path $ORIGIN below).
    target_link_libraries(crucible_dispatch PRIVATE crucible_vessel)

    # register.cpp holds a kernel for each operator of the table.  One compile
    # of all of them used more than the hard limit of 600 s CPU of a compile
    # job.  So each shard of register.cpp is an object library of its own, with
    # the index of its shard, and the dispatch library links the objects of each
    # shard.  register.cpp divides the operators equally between the shards.
    # A shard of one operator ran 62.9 G instructions on 2026-11-12, most of
    # them in the PyTorch headers of record_kernel.h.  Each shard used about
    # 1.6 GB, so the available memory lets approximately 80 shards compile at one
    # time.  On 2026-11-12, 144 shards built in 220.7 s at -j 48 and 96 shards
    # in 144.5 s, so more shards give a longer wall time.  Each object stays
    # below the limit of the rule object-size.
    #
    # No shard has a row of the rule step-cost, so each one stays below the limit
    # of a compile, which is 140 G instructions.  The room is small: on 2026-12-24
    # the largest shard, shard 2, ran 138.5 G with PyTorch 2.16.0.  The parse of record_kernel.h alone
    # is about 55 G of that in each shard, and 29 G of it are PyTorch.  The kernels
    # take the rest.  So a larger header of the base, or more code in each kernel,
    # can take the shards over the limit.  Then let record_kernel.h include less, or
    # move a body to record_families.cpp or to crucible_fallback.cpp.  A row for a
    # shard hides a cost that the build pays 96 times.
    #
    # Each shard compiles with -g1: the debug information of the lines and of
    # the functions, and none of the types and the variables.  With -g, each
    # shard held the debug types of the PyTorch headers again, and the link of
    # the dispatch library read them 96 times.  On 2026-11-15 that link took
    # 3.02 GB of peak memory and wrote a library of 760 MB.  With -g1 it took
    # 0.92 GB and wrote 236 MB.  The shards ran 11.2 T instructions in place
    # of about 13.8 T, and the largest compile took 1.54 GB in place of 1.66.
    set(_crucible_register_shards 96)
    math(EXPR _crucible_register_last "${_crucible_register_shards} - 1")
    foreach(_crucible_shard RANGE 0 ${_crucible_register_last})
        set(_crucible_shard_target crucible_dispatch_register_${_crucible_shard})
        add_library(${_crucible_shard_target} OBJECT register.cpp)
        target_compile_definitions(${_crucible_shard_target} PRIVATE
            CRUCIBLE_VESSEL_REGISTER_SHARD=${_crucible_shard}
            CRUCIBLE_VESSEL_REGISTER_SHARDS=${_crucible_register_shards})
        target_compile_options(${_crucible_shard_target} PRIVATE -g1)
        target_link_libraries(${_crucible_shard_target} PRIVATE crucible fixy crucible_torch_headers)
        target_link_libraries(crucible_dispatch PRIVATE ${_crucible_shard_target})
    endforeach()

    # record_families.cpp holds the dispatch to the Vigil for each family of the
    # kernels, so no shard compiles it.  Each part of it is an object library of its
    # own, as each shard is, and it compiles with -g1 too.
    #
    # Each part has a row of the rule step-cost.  Two parts do not go below the limit
    # of a compile, and more parts do not make a wide build shorter: the headers alone
    # run about 100 G instructions in each part, a family about 2 G, and
    # crucible_fallback.cpp runs as long as one of two parts.
    set(_crucible_family_parts 2)
    math(EXPR _crucible_family_last "${_crucible_family_parts} - 1")
    foreach(_crucible_part RANGE 0 ${_crucible_family_last})
        set(_crucible_part_target crucible_dispatch_families_${_crucible_part})
        add_library(${_crucible_part_target} OBJECT record_families.cpp)
        target_compile_definitions(${_crucible_part_target} PRIVATE
            CRUCIBLE_VESSEL_FAMILY_PART=${_crucible_part}
            CRUCIBLE_VESSEL_FAMILY_PARTS=${_crucible_family_parts})
        target_compile_options(${_crucible_part_target} PRIVATE -g1)
        target_link_libraries(${_crucible_part_target} PRIVATE crucible fixy crucible_torch_headers)
        target_link_libraries(crucible_dispatch PRIVATE ${_crucible_part_target})
    endforeach()

    # ── Stdlib ABI ───────────────────────────────────────────────────
    #
    # crucible_dispatch links libtorch/libc10 and calls APIs carrying
    # std::string, std::vector and std::optional in their signatures, so
    # the mangled names must match PyTorch's standard library.  This used
    # to need -stdlib=libstdc++ to override a libc++ Clang preset.  GCC 16
    # is now the only supported compiler, it has no -stdlib= flag and
    # rejects it as an unrecognized option, and it links libstdc++ 16
    # unconditionally — which is what PyTorch is built against.  Passing
    # the flag broke the target outright; there is nothing to select.

    # Link against libtorch and libc10 from the fork build.
    find_library(TORCH_LIB torch HINTS "${TORCH_DIR}/torch/lib")
    find_library(C10_LIB c10 HINTS "${TORCH_DIR}/torch/lib")
    find_library(TORCH_CPU_LIB torch_cpu HINTS "${TORCH_DIR}/torch/lib")
    if(TORCH_LIB AND C10_LIB AND TORCH_CPU_LIB)
        target_link_libraries(crucible_dispatch PRIVATE
            ${TORCH_LIB} ${C10_LIB} ${TORCH_CPU_LIB})
    else()
        message(WARNING "Could not find libtorch/libc10 in ${TORCH_DIR}/torch/lib — "
                        "crucible_dispatch will not link correctly")
    endif()

    # The vessel library is in each process that holds this one, and its start
    # step prepares the memory helper of the process.  So this library needs no
    # step of its own, and it holds no code that starts a thread.
    set_target_properties(crucible_dispatch PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
        CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE
    )

    # Rpath to find libtorch.so and libc10.so at runtime.  CMake adds the
    # directory of the vessel library to the run path of the build, because
    # the target links it.  The installed library finds the vessel library
    # beside it through $ORIGIN.
    set_target_properties(crucible_dispatch PROPERTIES
        BUILD_RPATH "${TORCH_DIR}/torch/lib"
        INSTALL_RPATH "\$ORIGIN"
    )

    # The dispatch library of a level goes beside the vessel library of the
    # same level (see the level root above).  The loader imports torch._C before it
    # loads the library, so libtorch and libc10 are in the process.  The
    # installed library needs only the run path $ORIGIN, for the vessel library
    # beside it.
    if(CRUCIBLE_X86_LEVEL)
        install(TARGETS crucible_dispatch LIBRARY
            DESTINATION lib/crucible/x86-64-${CRUCIBLE_X86_LEVEL} COMPONENT vessel)
    endif()
    if(TARGET crucible_level)
        add_dependencies(crucible_dispatch crucible_level)
    endif()
    if(TARGET crucible_layout_table)
        set_property(TARGET crucible_dispatch APPEND PROPERTY LINK_DEPENDS "${_crucible_layout_table}")
    endif()

    # The C++ test executables of the vessel.  The vessel step of the gate
    # builds this target beside crucible_vessel and crucible_dispatch
    # (VESSEL_TARGETS of utils/assay/loop/gate.py), so each vessel C++ test
    # joins this target with add_dependencies, and no product library waits
    # for a test.
    add_custom_target(crucible_vessel_tests)

    # The CPython extension modules of the vessel.  The vessel step of the
    # gate builds this target too (VESSEL_TARGETS), so each extension module
    # of the vessel joins this target with add_dependencies.  A module links
    # the two libraries, and no library waits for a module.
    add_custom_target(crucible_vessel_modules)

    # The replay module _crucible_replay: the hot entries of the replay of a
    # region, called from Python with no ctypes, and the dict watchers of the
    # pins of a plan (replay_module.cpp).  The interpreter of the PyTorch of
    # TORCH_DIR gives the include directory of Python and the suffix of an
    # extension module.  The module links libtorch_python for the wrap of a
    # tensor, and the dispatch library for the replay itself.
    get_filename_component(_crucible_module_python "${TORCH_DIR}/../../../bin/python" ABSOLUTE)
    execute_process(
        COMMAND "${_crucible_module_python}" -c
                "import sysconfig; print(sysconfig.get_paths()['include']); print(sysconfig.get_config_var('EXT_SUFFIX'))"
        OUTPUT_VARIABLE _crucible_module_facts
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _crucible_module_facts_status)
    find_library(TORCH_PYTHON_LIB torch_python HINTS "${TORCH_DIR}/torch/lib")
    if(_crucible_module_facts_status EQUAL 0 AND TORCH_PYTHON_LIB)
        string(REPLACE "\n" ";" _crucible_module_facts "${_crucible_module_facts}")
        list(GET _crucible_module_facts 0 _crucible_python_include)
        list(GET _crucible_module_facts 1 _crucible_module_suffix)
        # The headers of the Python of TORCH_DIR, for each extension module of
        # the build: this module, and the check module of the copies of
        # thp_variable.h in test/CMakeLists.txt.
        add_library(crucible_python_headers INTERFACE)
        target_include_directories(crucible_python_headers SYSTEM INTERFACE "${_crucible_python_include}")
        # The module reads the Python object of a tensor through the copies of
        # thp_variable.h, so it includes no header of pybind11.
        add_library(crucible_replay MODULE replay_module.cpp)
        target_link_libraries(crucible_replay PRIVATE crucible fixy crucible_torch_headers crucible_python_headers
                                                      crucible_dispatch crucible_vessel ${TORCH_PYTHON_LIB} ${C10_LIB}
                                                      ${TORCH_CPU_LIB})
        # An extension module takes the symbols of CPython from the
        # interpreter that imports it, so its link leaves them undefined: the
        # dialect gives a MODULE_LIBRARY no -z defs.
        # The module links the dispatch library, which holds the allocator and
        # the start hook of the base, so the module holds no part of the two
        # (cmake/HeapDoor.cmake).
        set_target_properties(crucible_replay PROPERTIES
            CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY TRUE
            PREFIX ""
            OUTPUT_NAME "_crucible_replay"
            SUFFIX "${_crucible_module_suffix}"
            LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
            BUILD_RPATH "${TORCH_DIR}/torch/lib;${CMAKE_BINARY_DIR}/lib"
            INSTALL_RPATH "\$ORIGIN")
        add_dependencies(crucible_vessel_modules crucible_replay)
    else()
        message(WARNING "The interpreter ${_crucible_module_python} or libtorch_python is not there, "
                        "so the build has no replay module")
    endif()

    message(STATUS "Crucible: building native dispatch library (TORCH_DIR=${TORCH_DIR})")
elseif(TORCH_DIR)
    message(WARNING "TORCH_DIR set but ${TORCH_DIR}/torch/include not found — "
                    "skipping crucible_dispatch build")
endif()
