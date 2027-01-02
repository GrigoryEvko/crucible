"""loop test: build, then run each test whose inputs changed since its last pass.

The inner loop of a developer is "edit, build, test".  A full ctest run of the
Debug build runs about 2,500 tests.  After one edit, most test executables are
the same as at their last pass, and a second run of such an executable proves
nothing new.  This subcommand builds the tree, and then it runs only these tests:

- Each negative-compile fixture.  The result store of `loop fixture` decides if
  the fixture compiles again.
- Each test of the master guard with changed inputs (the tests of the master
  guard).
- Each other script test with a change of its read set after its last pass
  (the script test).  A script test is a self-test of a module, or another
  test whose program is not an executable of the build tree.
- Each executable test whose fingerprint is not the fingerprint of its last
  pass.

Executable test
    The program of an executable test is an ELF file of the build tree, after
    the wrappers: the test launcher of the tree (`python3 -S utils/bin/loop
    test-step` and its options, which CMake puts in front of each executable
    target, and crucible_script_test() in front of each script test), the
    emulator of a cross build (assay.loop.teststep, the emulator), `cmake -E
    env` and `valgrind`.  Its fingerprint is a hash of these items:
    - The ctest record of the test: the command and each property.
    - The bytes of each file of the build tree that the command names.
    - The bytes of each file that an ELF file of the command names as an
      absolute path, in an allocated section that holds no code.  Such a name
      is a shared library, a data file, or a directory of the run path.  A
      named directory of the build tree adds each shared library in it.  A
      named file of the source tree with a C or C++ suffix is the text of a
      diagnostic, for example from __FILE__, and it is not an input.
    - For a test behind the test launcher: the bytes of the master loop, of
      each module of the import closure of assay.loop.teststep, and of the
      ledger utils/ledgers/RULE.txt of each rule of the launcher.  Also
      the text of the row of each rule of the launcher in
      utils/registry.txt.  The launcher reads these files and rows, and the
      result of a test changes with them.  A ledger that the tree does not
      hold is an input too.  A new ledger then makes the test run.
    - The environment of the test (the environment).
    - The key parts of the read set of the test (the read set), or a mark
      that the test has no read set.
    The scan of an ELF file reads its section headers, so it finds a name in
    .rodata, .data or .dynstr, and it does not read the code or the debug
    information.

Read set
    The test launcher can trace a run of each test with a build directory.
    It then writes the read set of the run (assay.loop.readset).  The
    read set holds each file that the test and its children opened for read,
    ran or listed.  It also holds a file that the test opened by a path that
    it made at run time.  The fingerprint holds these items of the key parts:
    - The bytes and the executable bit of each key part that is a file
    - The names in each directory that the test listed
    - The presence of each directory that the test only opened
    - The target of each key part that is a symbolic link
    - The mark "missing" of each key part with no file.
    A read set is usable when it is settled, and its command is the command
    of the test after the launcher.  Its run must also have the status 0,
    unless the property PASS_REGULAR_EXPRESSION or WILL_FAIL gives the
    verdict.  The launcher traces each run with a different status again.
    The read set of such a test then comes from its last run.  A test with a
    read set that is not usable always runs, and the launcher then traces it
    again.  A test with no read set has the fingerprint of the
    other items only.  After a run with the status 0, the script records the
    fingerprint with the read set of that run.  It records nothing when a key
    part has a different signature than at the end of the run.  The file then
    changed after the test read it.

Script test
    A script test has no program in the build tree, and it is no test of
    the master guard with known inputs.  With a usable read set, it has the
    kind KIND_TRACED.  Its fingerprint holds these items:
      - The ctest record and the files of the build tree that its command
        names
      - The inputs of the test launcher and the environment
      - The key parts of its read set.
    It then runs only when one of these items changes, as an executable
    test does.  With no usable
    read set, it has the kind KIND_SCRIPT and it runs on each call.  The
    launcher then traces it.  Its fingerprint with no read set is its static
    fingerprint.  After its first traced pass, the script then records the
    fingerprint with the new read set.  The test of one module of the
    package, `guard selftest MODULE`, is a script test too, because
    assay.loop.inputs gives it no inputs.  A script test with the launcher
    option `--trace never` gets no read set, and it runs on each call
    (assay.loop.teststep, the read set).

    A traced script test is free of the build when its read set is current
    and holds no key part in the build tree.  A path with no file in the
    build tree counts, because a file there in a different configuration
    can change the run.  Its command after the launcher and its property
    ENVIRONMENT must also name no path of the build tree.  The trace does
    not stop a stat or an access (assay.loop.tracer, the calls).  A test
    that knows the build directory can then probe a file of it with no open.
    Such a test reads no file of a build, and it gives the same result in
    each configuration.

Tests of the master guard
    A test can start the master guard of the source tree with a Python
    interpreter.  assay.loop.inputs gives the inputs of two kinds of such a
    test.  A rule test runs `guard check --rule ID`, `guard witness --rule
    ID` or `guard witness --engine plugin`.  A group test runs `guard
    selftest GROUP`.  The inputs are the modules of the import closure, the
    ledger, the plants, the files of the scope, the rule table and the row
    of the rule.  The files that the search of the module of the rule reads
    are inputs too.  Only a test that can read the history gets the HEAD
    commit.  Only a test that can list the files of the tree gets the list
    of the files, and each .gitignore and .gitattributes (assay.loop.inputs,
    the texts of git).

    The fingerprint is a hash of the ctest record of the test, of these
    inputs and of the inputs of the test launcher.  It also holds the bytes
    of each program and each file of the build tree that the command or the
    environment names.  A change of one plant then runs the tests of its
    rule.  It also runs the tests of the rules that read each plant:
    prose-bans and registry.  A rule test that reads a build, and a test
    of the master with other words, run on each call.

    ctest gets the option `--fixture-exclude-setup tsast_trees`.  A test
    with the fixture of the parse trees then reads the tree cache of the
    last fill.  The parts of the rule parse-clean run only when a C++ file
    changes.

Tests that read the build
    The gate of `loop land` runs the full suite in some configurations.  In
    each other configuration, it runs only the tests that the change can
    change there (assay.loop.gate, the selection).  A test that reads no
    build gives the same result in each configuration.  build_tests() gives
    each test of the master guard of a build directory that reads the build.
    It gives the inputs of the test in the source tree too (assay.loop.inputs,
    the build).  These tests read the build:
      * a test with a reason for the build from assay.loop.inputs
      * a group test that names a directory of the build tree
      * a test with an input file in the build tree, such as the compile
        database of the witness of the engine plugin.

    The model does not hold the inputs of a test with a different reason to
    run on each call.  Each change touches such a test (Inputs.is_touched()).
    An executable test reads the build too, and build_tests() does not give
    it (assay.loop.gate, the selection).

    meter_inputs() gives the inputs of the test launcher and of the fixture
    driver (assay.loop.inputs, the meters of a test).  These run in front of
    each test.  A change of one of their inputs can then change each test of
    each build.

    `--only FILE` selects only the tests that FILE names, one name on each
    line.  The script skips each other test with no change to its record.
    It also selects each fixture whose record the census check of the rule
    quarantine refuses, such as a census with the stamp of an earlier
    compile command (unsettled_fixtures() of
    assay.guard.engines.plugin.fixtures).  The build can configure again and
    give each fixture a new stamp, and a named test such as guard_plugin
    then reads the census.  When the census cannot be read, the script
    selects each fixture.  A call with no --only runs each fixture anyway.
    So a run of `loop test` leaves no census of an earlier stamp.

    `--build-only` skips each test of the kind KIND_GUARD: a test of the
    master guard with known inputs that reads no build.  It also skips each
    traced script test that is free of the build (the script test).  Such a
    test gives the same result in each configuration, and no file of a build
    is in its shared key.  The gate gives the option to each configuration other than
    default, and default runs each such test (assay.loop.gate, the
    selection).  The script skips such a test with no change to its record,
    also with --all.

    `--labels REGEX` selects only the tests with a label that REGEX matches
    in full (the property LABELS), and each check that reads the build
    (checks_the_build()).  The script skips each other test with no change
    to its record, also with --all.  The gate gives the option to
    bench-fuzz, the preset default with the benches and the fuzz harnesses
    on.  Each other test of that build runs with the flags of default, so
    bench-fuzz runs only the tests that the build of default does not hold
    (OWN_TEST_LABELS of assay.loop.gate).  A check that reads the build,
    such as guard_plugin, an elf rule or a build rule, reads the units of
    the benches and of the fuzz harnesses too, which no other build
    compiles.  Thus it runs in bench-fuzz.

The one run of a test
    Configuration default of the gate is the one run of each test whose
    result does not depend on the configuration, so `--build-only` skips it
    in each other configuration (runs_in_default()):
      * each negative fixture.  A compile refusal does not depend on the
        flags of a configuration.  On 2026-11-23, default compiled the 3550
        fixtures in 724 test-seconds, and release took 995.  The census of
        the rule quarantine and the rule instruction-total read the fixture
        records of default
      * each self-test of a tool, `guard selftest`.  Such a test checks a
        Python tool, not the build
      * each test with the label ONE_RUN_LABEL.  Its command names the
        compiler, the plugin or a CMake file, which are the same in each
        configuration, and no flag of a configuration.  On 2026-12-26, three
        configurations ran ccache_wrapper_self_test again, with 929 s of CPU
        time
      * the test guard_parse_builds, which judges the parse builds of the
        tree.  Default parses them one time (the parse builds).
    A call on the build of a preset other than DEFAULT_PRESET takes
    `--build-only` by itself (takes_build_only()).  With `--all`, with
    `--only` or with `--labels`, the caller names the tests, so such a call
    takes the option only when the caller gives it.
    With `--build-only`, the script also parses no parse build, and it
    removes the records of the fixtures of its build.  The build then has no
    fixture run, and the census of the rule quarantine counts its objects
    only (assay.guard.engines.plugin.fixtures, no fixture run).

Environment
    The test launcher gives each test a clean environment
    (assay.loop.teststep, the environment).  The fingerprint of a test
    behind the launcher holds the clean environment that the launcher makes
    from the environment of this script.  ctest gives the test the
    environment of this script, and the property ENVIRONMENT of the test is
    in its record.  A variable of the shell that the launcher drops then
    changes no fingerprint.  The fingerprint of a test with no launcher holds
    each variable of the environment of this script.

Tests that always run
    The script cannot see each input of these tests, so they always run:
    - A test with the property FIXTURES_REQUIRED, FIXTURES_SETUP,
      FIXTURES_CLEANUP or REQUIRED_FILES.
    - A test whose ELF file the script cannot read as an ELF64 file.
    - A test with a read set that is not usable (the read set).
    These tests always run too, unless they have a usable read set:
    - A test whose command, environment or working directory names a path of
      the source tree that is not in the build tree.
    - A test whose ELF file names a directory of the source tree, or a path of
      the source tree that is not a file.
    The read set holds each file of the source tree that such a test opened,
    and the key of the test then holds those files.

    A test also runs when a test of its property DEPENDS runs, also through a
    different test (run_dependents()).  The script makes its plan before the
    first test runs.  A test can write a file that its dependent reads, and
    the plan does not know the new bytes.

Parse builds
    After the build, the script runs `loop syntax` on each configured parse
    build of PARSE_PRESETS of assay.loop.syntax, unless `--build-only` gives
    the parse to configuration default (the one run of a test).  The parse
    builds run at the same time, each in a process of its own with one slot
    of the jobserver (run_shards()).  A change of a CMake file configures
    each parse build again, and a configure uses one processor for 30 to
    45 s.  The parse keeps the report of each unit that the tree did not
    change (the kept reports of assay.loop.syntax), so it parses only what
    changed.

    Only the test guard_parse_builds reads the result of the parse.  So a
    call parses nothing when `--only` or `--labels` leaves that test out
    (leaves_parse_builds()).  On 2026-12-26, the run of the base for one red
    test took 181 s, and the test took 0.5 s of them.  The rest was the
    configure and the parse of the 1923 units of a parse build.

    The tests run beside the parse, and its time goes into the test time of
    the loop history.  On 2026-12-25, a round of the gate with a header of
    the base waited 579 s for the parse before its first test.  parse_parts()
    gives the tests that wait for it:
      * The test guard_parse_builds, which only judges the reports.
      * The tests that no other test needs, when this call parses.  They
        include the longest tests, which would take each slot that the parse
        waits for.  When a different process holds the lock of each parse
        build, such as a parse configuration of the gate, this call only
        waits for it, and these tests start as with no parse.
      * A layer that stays alone.  When it is the first layer, the parse
        waits for it.
    A unit that does not parse stops the call and its tests.  The script then
    prints only that failure, and it records no pass.  A red test of the same
    defect then does not come before it.  The change of the tree selects only
    one line: for a change of an arm, the script prints the command that
    configures each parse build that is not configured (the change of an arm
    of assay.loop.syntax).

Layers
    ctest runs a test after each test that its property DEPENDS names.  In a
    run with such a property, ctest puts the tests in levels.  The deepest
    level holds each test that the DEPENDS of a different test names, and
    the last level holds each other test.  ctest starts the levels in that
    sequence, and it sorts the tests by their cost only in a level.

    The DEPENDS of each of the four census tests names each negative fixture
    (test/CMakeLists.txt).  A long test with no DEPENDS then started only
    after ctest started each fixture.  On
    2026-10-17, the test phase of the gate used about 100 cores for 20 s, and
    then about 7 cores for 40 s.

    A deeper level delays the tests of the last level only when it holds
    more tests than the jobs of ctest.  When it holds fewer, ctest starts
    each of them and the longest tests of the last level in the same pass.
    The dependencies of a test are the selected tests that its DEPENDS
    names.  The listing of ctest also gives the DEPENDS of a test the setup
    tests of each fixture in its FIXTURES_REQUIRED.  A test with as many
    dependencies as the jobs, or more, is wide.

    For this reason, the script gives ctest the selected tests in layers
    (test_layers()).  A test with no dependency is in layer 0.  Each other
    test is in the highest layer of its dependencies, and a wide test is one
    layer above that layer.  ctest runs each layer in runs of its own, with
    the same words (the parts, the shards).  In a run, ctest starts a test
    after its dependencies in the same run, and these are fewer than its
    jobs.  Then ctest sorts the other tests by cost, and the longest test
    starts first.

    A layer runs also when a test of an earlier layer gave a failure,
    because DEPENDS sets a sequence and skips no test.  merge_reports() of
    assay.readers.ctest puts the JUnit reports of the runs into one report,
    BUILD_DIR/affected-tests/junit.xml.

    The census tests guard_plugin and guard_instruction_total are wide, and
    they go into layer 1.  The tests with the fixture of the parse trees have
    8 setup tests as dependencies, and they stay in layer 0.  A run of a
    subsequent layer adds the setup tests of each fixture in the
    FIXTURES_REQUIRED of its tests, unless the option
    `--fixture-exclude-setup` names the fixture.  This occurs only when the
    jobs are as many as these setup tests or fewer.

    Each run of ctest writes the files of ctest in Testing/Temporary of its
    test directory again.  The run of the last layer has the build directory
    as its test directory, so LastTest.log there holds the log of the last
    layer.  A run with no failure keeps LastTestsFailed.log of an earlier
    run, and a run with a failure writes it again.  After a failure in the
    last layer, `ctest --rerun-failed` then does not see a failure of an
    earlier layer.  The merged junit.xml holds each failure.

Parts
    A census test needs only the fixtures.  On 2026-12-25, guard_plugin took
    22 s of the gate, and it started only after the longest test of layer 0,
    although the fixtures ended much earlier.  So layer_parts() divides a
    layer into the tests that a later layer needs, also through a different
    test, and the other tests.  The next layer waits only for the first
    ones, and the other tests go on beside it.  The first layer and the last
    layer of the RUN_SERIAL tests stay alone.

    The parts run at the same time, so two ctest runs must not have one test
    directory.  The numbers of the shard directories are different for each
    part.  Only the one run of the last part has the build directory.

    The end of the last layer is often the end of the call.  So a part that a
    later layer needs comes before the part beside it, and no needed run
    waits for a run that nobody needs (run_shards()):
      * The needed runs that are ready take their slots together, before the
        first of them starts.  A ctest run that goes on takes each free slot,
        so a later run seldom gets one.  On 2026-12-25, the long tests
        started first in a small lease, and the fixtures of three rounds of
        the gate then waited for 61 to 103 s.
      * A run that a later run waits for keeps its slot at its end, and the
        later run starts with that slot.
      * The part beside the later layers starts when a token stays idle, so
        no needed run has a test that waits.  A long test holds its token for
        up to 98 s, so an early start of this part takes each token that a
        short fixture gives back.  On 2026-12-25, it held 23 of 32 slots in
        the first minute, and the fixtures had the other 9.
      * In a round of the gate with a farm (assay.loop.farm), that part
        starts HEAD_S after the needed runs, also with no idle token.  A
        fixture there lends its slot while it waits for its place or runs on
        the second host, so the lease grows and the long tests take no slot
        away.  On 2026-12-26, no token stayed idle in a round on two hosts,
        so the long tests started after the last fixture.  Both hosts were
        then almost idle for the 62 s of these tests.
      * That part is one ctest run and not SHARDS runs, so its longest tests
        start first.  ctest counts the property PROCESSORS against the -j of
        its own run.  So this run gets the -j of SHARDS runs, else its 36
        tests of 32 processors run one after the other.  The tokens bound the
        tests that run.
      * In a round of the gate with a farm, a process compiles the fixtures
        beside the build (assay.loop.fixture.ahead).  When it still goes on,
        only the parts with a fixture wait for it, and each other part
        starts.
    A ctest run with no token runs one test at a time with the slot of the
    run.  So a needed run goes on also when the long tests hold each token.

Shards
    One ctest run starts its tests one after the other.  On 2026-10-17, one
    ctest run started approximately 250 tests in each second at the maximum.
    It ran the 2,151 negative fixtures of the Debug build in 8.4 s, with 10
    to 20 busy cores.  Four runs of a quarter each took 2.1 s, and eight
    runs took 1.4 s, with the same CPU time.  A fixture that the result
    store holds is a short test.  The start of each test then held the end
    of the run.

    For this reason, the script divides a part of two tests or more for
    each shard into SHARDS ctest runs at the same time (test_shards()).  The
    part beside the later layers has long tests, and it stays one run.
    Each group of tests that DEPENDS connects goes into one shard, by the
    CRC-32 of the first name of the group.  A test then stays in the same
    shard from one call to the next.  Each run has a test directory of its
    own in BUILD_DIR/affected-tests/shards/.  Its CTestTestfile.cmake reads
    the tests of the build directory with subdirs().  ctest writes its cost
    data and its log into the test directory.  For this reason, no two runs
    write the same file, and each shard keeps the cost data of its tests.

    A shard directory with no cost data gets a copy of the cost data of the
    build.  The runs use one jobserver (the jobserver).  Each ctest run uses
    one job of its own.  For this reason, the first run takes the implicit
    slot of the script, and each other run takes a token.  With no jobserver
    in MAKEFLAGS, the script makes one of the jobs of the call.  ctest keeps
    a test with the property RUN_SERIAL apart only from the tests of its own
    run.  Such a test then goes into a last layer of its own (serial_last()).

First layer
    ctest keeps the slot of a test that ended for its next test.  So a test
    that takes slots for its own processes gets almost none while ctest has
    tests that wait.  On 2026-12-25, the measure of the cells of the
    allocator got about 4 of 101 slots, and it took 47 s in place of 9 s.  A
    test with the label FIRST_LABEL goes into a first layer, with each test
    that requires its fixture (first_layer()).  Each other slot is free then.

Jobserver
    A parent make, or a different program that operates a GNU make jobserver,
    gives its children the variable MAKEFLAGS with a word
    `--jobserver-auth=AUTH`.  Then the children use the jobs of the parent
    together.  Ninja 1.13.2 obeys a FIFO jobserver only when its command
    line gives no -j.  For this reason, when MAKEFLAGS names a FIFO
    (client_path() of assay.core.jobserver), the build gets no -j
    (_build_command()).  A jobserver of two descriptors keeps the -j.  On
    2026-10-17, ninja 1.13.2 ignored that protocol with a warning, and then
    it used its own count of jobs.  The build also gets no variable
    CMAKE_BUILD_PARALLEL_LEVEL, because `cmake --build` gives ninja a -j from
    that variable.  ctest 4.4.2 obeys the jobserver also with -j, and each
    run of ctest keeps its -j.

    A run with no FIFO in MAKEFLAGS and no --plan takes a lease of the slot
    pool of the host, with a slice of -j and SLICE as the most (the pool of
    assay.loop.heavy).  The run then gets MAKEFLAGS of the jobserver of the
    lease, and its build and its tests obey it.

Warm start
    The inputs of the tests of the master guard come from the source tree
    only: the parse of each module of the package, the import closures and
    the scopes (assay.loop.inputs).  The build does not change these files.
    While the build runs, the main thread only waits.  For this reason, a
    thread calculates the inputs of each rule of the registry during the
    build (warm() of the Deriver).  It also joins them for each test whose
    inputs the plan memo holds.  The decision after the build reads them.
    On 2026-10-17, the decision of the 2,858 tests of the Debug build took
    6.4 s cold, and 1.9 s after the warm start.  A failure in the thread
    stops only the warm start, and the decision then reports the problem.
    The Planner keeps the parse of each module by its text when forget()
    drops the other facts of a tree.  The decision after the tests then
    parses only a module with a changed text.  A call whose source tree has
    each fact of the plan memo needs no warm start.

Plan memo
    The Planner keeps the decision of each test with each fact of the disk
    that it read (assay.loop.plan_memo).  The next call reads each fact one
    time, and it decides only the tests with a changed fact again.  A
    decision reads the disk only through the facts of the Planner (facts).
    Each new read of the disk in a decision must go through them too, else
    the memo gives an old decision.  The memo also keeps the digests, and the
    list of the tests stands beside it.

    A test of the master guard has its inputs as one fact: a digest of their
    names, and not of their bytes (inputs_state()).  The source tree gives
    these names, so the memo keeps each digest with the state of the tree
    (tree_state()).  In an unchanged tree, no call derives an input again.
    After a new file, the call derives the inputs of each test, and it
    decides only the tests again whose inputs are different.

    The memo also keeps the functions of git that each closure of modules can
    call (the calls of assay.loop.inputs).  They depend only on the files of
    TOOLS, so a new file in a different folder walks no closure again.

Reads ahead
    After a change of a base header, each program of the build has new bytes,
    and its fingerprint needs its hash and its scan.  On 2026-12-25, one
    thread took 8 s to hash the 815 ELF files of the Debug build and 22 s to
    scan them, and no test ran in that time.  So before the decision, forked
    children read the changed files of the build that the commands name, each
    child on a free slot (each_forked() of assay.core.jobserver).  A call that
    holds a lease of its own has a second thread, the pump of the lease.  It
    cannot fork, and it reads the files itself.

    The fingerprint of a test also holds the state of each file of its read
    set, about 700 files.  The decision before the tests and the record after
    them each need the fingerprint of about 1,500 tests.  On 2026-12-26, one
    thread needed 10 s for them on an idle host and 40 s in a round of the
    gate, and nothing else of its build ran in that time.  So the children
    also classify the tests that are no fixture (classify_ahead()).

Loop history
    After each call that builds or runs tests, the script appends one line to
    BUILD_DIR/loop-history/history.jsonl: the commit, the job count, the host
    load, the wall time, the CPU time and the critical path of the build, the
    compiles and the links that ran, and the wall time and the CPU time of
    the tests.  `loop history BUILD_DIR` prints the last lines as a table.
    utils/assay/loop/history.py gives the rules.

Record
    After a test of FINGERPRINTED passes, the script records its fingerprint
    in BUILD_DIR/affected-tests/state.json.  A test that ctest does not run
    gets no record, and a test whose inputs changed while it ran gets none.
    The two run on the next call.  A test that fails gets its fingerprint in
    the failures of the state.  A test that fails with the inputs of its last
    pass also gets it in the holes of the state.  It stays there until the
    test passes or fails with different inputs, so each run after the first
    red one knows it too (the plan).  The script never reports a test as
    passed that it did not run.  It prints the number of tests that it
    skipped and the reason, and it writes their names to
    BUILD_DIR/affected-tests/skipped.txt.  A lock on
    BUILD_DIR/affected-tests/lock keeps two calls on one build directory
    apart.

Digest memo
    A fingerprint holds the SHA-256 of each input file.  The planner reads
    each hash through a memo of the stat fields of the file
    (assay.core.digests).  The plan memo keeps the hashes of the files of the
    last call.  The next call then hashes only a file with different stat fields.
    After the tests, the record of the record compares the stat fields of
    each input again.  It then hashes only a file that a test changed.  On
    2026-10-17, the decision of 2861 tests took 2.47 s and the record took
    3.85 s with no memo.

Plan
    After its decision, each call writes its plan,
    BUILD_DIR/affected-tests/plan.json (write_plan()).  It holds one entry
    for each registered test.  An entry holds the name, the kind, the reason
    of the decision, the shared key, the skip and the mark `unchanged`.  A
    test with no shared key has an empty text there.  The mark tells that
    this build directory holds a pass or a hole of the test with the same
    fingerprint, also when --all runs the test (the record).  A test that is
    red with this mark read an input that its fingerprint does not hold, or
    its result changes with no input (assay.loop.suite, the holes).
    The plan is the list of the work that the call must do.  `loop audit`
    compares it with the tests that ran (assay.loop.audit).  read_plan() is
    the one reader of the file.

Shared store
    The result of each run with the status 0 also goes into one store: the
    cache STORE_NAME of assay.core.cache.  The warm trees of the gate of `loop land`, the copy of
    `loop gauge` and each build directory of a developer then share them.  A
    test of FINGERPRINTED with no such run in its own state is skipped when
    the store holds a result for its shared key.  These are the rules:
      * The shared key is the fingerprint with ROOT_MARK for the source root
        and BUILD_MARK for the build directory.  The marks replace the roots
        in each word of the record, each path and each text (relocated() of
        assay.core.cost_store).
      * An entry is the file KEY in the directory of the first two digits of
        KEY.  It holds the format, the verdict and the SHA-256 of the record of
        the run (assay.core.record).  The script writes an entry only after a
        run with the status 0 and with unchanged inputs.  It removes the entry
        of a test after a run with a different status.
      * A test runs again when its last run in this build directory had a
        status that is not 0 with the same fingerprint.  It runs also when the
        store holds a result for its key.  A failure of this build directory
        then stays in the output.
      * A skip through the store writes no record of the test into this build
        directory.  The judges of the budgets, such as the rule step-memory, read
        the records of their own build directory.  A test with no record keeps
        its row.
      * --all runs each test, and it writes the store after each run with the
        status 0.
      * With --own-passes, a result of the store skips no test.  Only a pass
        in this build directory does.  The landing gate gives the option,
        because an author runs the changed tests in a work tree before the
        landing.  The store then holds their passes, and the gate would skip
        exactly the tests that the change can make red.
      * hold_bound() of assay.core.cache keeps the store in its row of LIMITS
        after each call.  It also keeps the cache of the rows of the measured
        ledgers there (the memo of the rows of assay.core.meter).
    The judge of the launcher is lenient in a build of a kind with tsan.  A
    ledger row keeps a test only in its configuration.  The result of such a
    build then stands for each build directory with the same key.  The key of
    an executable test holds the bytes of its program.  The build writes the
    paths of the checkout into the program.  Two work trees then seldom share
    the result of an executable test.

    With no read set, the script assumes that an executable test reads no
    file of the source tree, unless its command, its environment or its ELF
    file names that file.  The tests of this tree write their scratch files
    in the build tree or in /tmp, and they read /proc and /sys.

The script is for the inner loop only.  CI and the checks before a landing
run the full suite.

Programs
    The script builds with the cmake and runs the tests with the ctest that
    the CMake cache of BUILD_DIR names (utils/assay/setup/pins.py).  It runs
    no cmake and no ctest of PATH, because PATH can hold a ctest of another
    version.

Hosts
    A call runs on the least busy build host, and its verdict is the one that it has here (assay.loop.away).  Its records
    come back into BUILD_DIR.  With `--on here`, the call runs on this host, and with `--on HOST` on a named one.

    Each call that is no part of a different step also keeps its measurements in a file of assay.loop.runs, which stays
    when the build directory goes.  A call on a second host gets --no-keep, because the near host keeps the file.

    A call configures BUILD_DIR when it has no CMake cache and when a preset of the tree names it.  So a new tree needs
    no configure by hand on either host.

Usage:
    loop test BUILD_DIR [-j N] [--on auto|here|HOST] [--no-build] [--all] [--own-passes] [--only FILE] [--build-only]
              [--labels REGEX] [--parse-apart] [--no-keep] [--plan] [-- CTEST_ARGUMENT...]
    guard selftest loop.affected [--ctest CTEST]

--on        Name the host of the call: auto for the least busy one, here, or the name of a build host.
--no-build  Do not build first.  Then a stale executable can look unchanged.
--all       Run each executable test, and record each pass.
--own-passes  Skip a test only for a pass in this build directory (the shared store).
--only      Select only the tests that FILE names (the tests that read the build).
--build-only  Skip each test of the master guard that reads no build (the tests that read the build), and each
              test that configuration default of the gate runs: a negative fixture, a self-test of a tool and the
              test of the parse builds.  Parse no parse build, and remove the records of the fixtures of the build.
              The build of a preset other than default takes the option by itself, unless the call has --all,
              --only or --labels.
--parse-apart  Parse no parse build, and skip the test of the parse builds.  The gate judges them beside the call.
--labels    Select only the tests with a label that REGEX matches in full.
--no-keep   Keep no file of the measurements of the call.  The caller keeps them.
--plan     Print what the script would run, and run nothing.
--ctest     The ctest of the fake build tree of the self-test.  The default
            is the ctest of PATH, when it gives the pinned version.

Exit 0 when each test that ran passed, 1 when the build or a test failed, 2 on
a usage error, a build directory that the script cannot read, or a failed
self-test.
"""

from __future__ import annotations

import argparse
import contextlib
import fcntl
import functools
import hashlib
import io
import itertools
import json
import os
import re
import select
import shutil
import signal
import stat
import struct
import sys
import tempfile
import threading
import time
import zlib
from collections import Counter
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass, field, replace
from pathlib import Path
from typing import Protocol
from unittest import mock

from assay.core import cache, cost_store, git, jobserver, lending, proc, scratch, testing
from assay.core import cache_root as cache_rule
from assay.core import digests as digest_memo
from assay.core import meter as cost_meter
from assay.core import record as cost_record
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core.paths import LOOP
from assay.loop import away, farm, heavy, plan_memo, readset
from assay.loop import history as loop_history
from assay.loop import inputs as guard_inputs
from assay.loop import teststep as test_launcher
from assay.loop.away_far import AwayError
from assay.readers import cmake
from assay.readers import ctest as ctest_reader
from assay.readers import elf as elf_file
from assay.setup import pins as cmake_pin

# ── Constants ──────────────────────────────────────────────────────────────

STATE_VERSION = 3
STATE_DIRECTORY = "affected-tests"
# The name of the shared store in the root of the caches and in LIMITS of assay.core.cache.  Then the format of an
# entry and of a key, and the verdict of an entry (the shared store).
STORE_NAME = "test-results"
STORE_FORMAT = "crucible-test-result 1"
VERDICT_PASSED = "passed"
# The file name of the master loop, and its subcommands that ctest starts: the
# driver of a negative fixture and the test launcher.
LOOP_MASTER = "loop"
FIXTURE_SUBCOMMAND = "fixture"
LAUNCHER_SUBCOMMAND = "test-step"
# The master of the checks.  A test that runs it can get its inputs from assay.loop.inputs.
GUARD_MASTER = "guard"
# The subcommand of the master guard that runs the self-test of a tool, and the test that judges the parse builds.
# Configuration default of the gate runs each of them, and --build-only skips them (the one run of a test).
SELFTEST_SUBCOMMAND = "selftest"
PARSE_BUILDS_TEST = "guard_parse_builds"
# The module of the test launcher.  Then the module of the fixture driver, and the holding command of the rules that
# the driver judges with the rules of the launcher (assay.core.registry, the meters of a test of assay.loop.inputs).
LAUNCHER_MODULE = "assay.loop.teststep"
FIXTURE_MODULE = "assay.loop.fixture.store"
FIXTURE_HOLDER = "loop-fixture"
# The start of the text of the environment of a test in its fingerprint (environment_text()).
ENVIRONMENT_TEXT = "environment"
ALWAYS_RUN_PROPERTIES = ("FIXTURES_REQUIRED", "FIXTURES_SETUP", "FIXTURES_CLEANUP", "REQUIRED_FILES")
# The properties of a fixture.  A test of the master guard can hold the fixture of the parse trees.
FIXTURE_PROPERTIES = ("FIXTURES_REQUIRED", "FIXTURES_SETUP")
ENVIRONMENT_PROPERTIES = ("ENVIRONMENT", "ENVIRONMENT_MODIFICATION")
# The property that names the tests that a test runs after (the layers).
DEPENDS_PROPERTY = "DEPENDS"
# The property of the labels of a test, which --labels reads.
LABELS_PROPERTY = "LABELS"
# The option of a check that reads the objects or the records of each unit of a build, such as guard_plugin
# (checks_the_build()).
BUILD_DIR_OPTION = "--build-dir"
# The kinds of the facts that a decision reads, apart from the kinds of a read set (the plan memo): the digest of a file,
# the real path and the kind of a path, the shared libraries of a folder, the environment of a test, the inputs of a
# test of the master guard, the HEAD commit, and the files and the rows of a launcher.  FACT_TREE is the state of the
# source tree for assay.loop.inputs.  No decision notes it: it tells if the kept inputs still hold.
FACT_DIGEST, FACT_REAL, FACT_PLACE, FACT_LIBRARIES = "digest", "real", "place", "libraries"
FACT_ENVIRONMENT, FACT_TREE, FACT_HEAD, FACT_LAUNCHER = "environment", "tree", "head", "launcher"
FACT_INPUTS = "inputs"
# The values of FACT_PLACE, and the two environments of FACT_ENVIRONMENT.
FOLDER, FILE, OTHER, NOTHING = "folder", "file", "other", "nothing"
LAUNCHED, PLAIN = "launched", "plain"
# The folder of the tools in the source tree.  assay.loop.inputs reads the text of no other file.
TOOLS = "utils/"
# The plan of the last call in the state directory, and its format (the plan).
PLAN_FILE = "plan.json"
PLAN_FORMAT = 2
# The property of a test that runs alone (the shards).
SERIAL_PROPERTY = "RUN_SERIAL"
# The label of a test that takes slots for its own processes, and the properties of its fixture (the first layer).
FIRST_LABEL = "first"
# The label of a test whose command names nothing that a configuration changes (the one run of a test).
ONE_RUN_LABEL = "one_run"
SETUP_PROPERTY = "FIXTURES_SETUP"
REQUIRED_PROPERTY = "FIXTURES_REQUIRED"
# The ctest runs of one layer at the same time, and the directory of their test directories in the state directory
# (the shards).
SHARDS = 8
SHARD_DIRECTORY = "shards"
# The time of one poll of one ctest run, and of one wait for a slot.  While a run waits for a slot, the poll of each
# other run takes SHARD_LOOK_S, so the wait for the slot has most of the time (the shards).
SHARD_POLL_S = 0.05
SHARD_LOOK_S = 0.001
# The most time that the needed runs which are ready wait to start together (the parts).  A lease of the slot pool
# doubles its slots each 0.25 s, so 2 s are enough for SHARDS slots when the pool has free slots.
GATHER_S = 2.0
# The files that one child hashes and scans, and the tests that one child classifies (the reads ahead).
READ_BATCH = 16
CLASSIFY_BATCH = 24
# The time that a ctest run gets to read its tests before an idle token counts, and the looks that must find a token
# (the parts).
HEAD_S = 3.0
IDLE_LOOKS = 4
# The number of names of selected tests that ctest did not run, in the error line of a run (dropped_tests()).
DROPPED_SHOWN = 10
# The variable that gives `cmake --build` a job count when its command gives none (the jobserver).
BUILD_PARALLEL_VARIABLE = "CMAKE_BUILD_PARALLEL_LEVEL"
# The words in uppercase of a boolean property of ctest, such as WILL_FAIL, that give the value yes.
TRUE_WORDS = frozenset({"1", "ON", "YES", "TRUE", "Y"})
SHARED_LIBRARY = re.compile(r"\.so(\.[0-9]+)*$")
PATH_BYTES = rb"[A-Za-z0-9_./+@-]"

KIND_FIXTURE = "fixture"
KIND_SCRIPT = "script"
KIND_ALWAYS = "always"
KIND_GUARD = "guard"
KIND_EXECUTABLE = "executable"
KIND_TRACED = "traced"
# The kind of a test that --only does not name.  The script skips it, and it reads no input of it.
KIND_UNNAMED = "unnamed"
# The kind of a test with no label that --labels matches.  The script skips it, and it reads no input of it.
KIND_UNLABELED = "unlabeled"
# The kinds of a test that an option of the call leaves out.  The script reads no input of such a test, and the test
# keeps its record (record_results()).
LEFT_OUT_KINDS = (KIND_UNNAMED, KIND_UNLABELED)
# The sequence of the kinds in the plan that the script prints (print_plan()).  It names each kind of a decision.
PLAN_ORDER = (KIND_FIXTURE, KIND_SCRIPT, KIND_TRACED, KIND_ALWAYS, KIND_GUARD, KIND_EXECUTABLE, *LEFT_OUT_KINDS)
# The kinds of a test that a fingerprint judges.
FINGERPRINTED = (KIND_GUARD, KIND_EXECUTABLE, KIND_TRACED)

# The reason of each decision, as the summary prints it.
REASON_FIXTURE = "the result store of `loop fixture` decides"
REASON_SCRIPT = "a script test with no read set runs on each call, and the launcher traces it"
REASON_UNTRACED = "a script test with the launcher option --trace never runs on each call"
REASON_CHANGED = "an input changed since the last pass"
REASON_NO_RECORD = "no pass on record"
REASON_ALL = "--all"
REASON_SAME = "each input is the same as at the last pass"
REASON_STORE = "the shared store holds a pass with the same inputs"
# The reason of each skip in the summary after the tests: REASON_SAME or REASON_STORE.
REASON_SKIPPED = "the state of this build directory or the shared store holds a pass with the same inputs"
REASON_FAILED = "the test failed in this build directory with the same inputs"
REASON_DEPENDS = "a test of its DEPENDS runs, and it can write what the test reads"
REASON_UNNAMED = "--only does not name the test"
REASON_UNLABELED = "--labels matches no label of the test"
REASON_UNSETTLED = "the census check of the rule quarantine refuses the record of the fixture"
REASON_BUILD_FREE = "the test reads no build, and the configuration default of the gate runs it (--build-only)"
# The preset whose build runs each test that needs no other build (the one run of a test).
DEFAULT_PRESET = "default"
REASON_DEFAULT = (
    "the configuration default of the gate runs each negative fixture, each self-test of a tool, each test with the "
    f"label {ONE_RUN_LABEL} and the test of the parse builds (--build-only)"
)
REASON_PARSE_APART = "the caller judges the parse builds itself (--parse-apart)"
REASON_READS = "the read set of the last traced run is not usable, and the launcher traces the test again"


# ── Exceptions ─────────────────────────────────────────────────────────────


class RunnerError(Exception):
    """A condition that stops the script: a usage error or a build directory that it cannot read."""


# ── Helpers ────────────────────────────────────────────────────────────────


@dataclass(frozen=True)
class Trees:
    """The source tree and the build tree, as real absolute paths without a final slash."""

    source_root: str
    build_root: str

    def is_in_build(self, path: str) -> bool:
        """Return True when `path` is the build tree or a path in it."""
        return path == self.build_root or path.startswith(self.build_root + "/")

    def is_source_only(self, path: str) -> bool:
        """Return True when `path` is in the source tree and not in the build tree."""
        in_source = path == self.source_root or path.startswith(self.source_root + "/")
        return in_source and not self.is_in_build(path)


@dataclass
class Decision:
    """What the script does with one test, and why.

    `static` is the fingerprint with no read set (the read set).  An executable test, a script test and a test of the
    master guard have it.  A test that always runs for a reason that a read set can lift has it too.  `reads` is the
    usable read set of an executable test or a script test, or None.  `is_build_free` tells that a traced script test
    reads no file of a build (the script test).  `is_unchanged` tells that this build directory holds a pass or a hole
    with the same fingerprint (the plan).  A decision of a forked child has no read set, and `is_current` then tells
    if the read set was current in the child (the reads ahead).
    """

    test: ctest_reader.TestEntry
    kind: str
    reason: str
    fingerprint: str = ""
    shared: str = ""
    is_skipped: bool = False
    static: str = ""
    reads: readset.ReadSet | None = None
    is_build_free: bool = False
    is_unchanged: bool = False
    is_current: bool = True


@dataclass(frozen=True, slots=True)
class GuardFacts:
    """The facts of one test of the master guard (the tests of the master guard, the tests that read the build).

    `found` holds the inputs that assay.loop.inputs gives.  `always` tells why the test runs on each call, `unknown`
    tells why the inputs do not hold each file that the test reads, and `build` tells why it reads its build directory.
    `start` is the index after the test launcher prefix, `launcher` is the master of the launcher or "", `master` is the
    path of the master guard, and `named` holds each absolute path that the command or its environment names after the
    launcher.
    """

    found: guard_inputs.Inputs
    always: str
    unknown: str
    build: str
    start: int
    launcher: str
    master: str
    named: tuple[str, ...]


@dataclass
class Scan:
    """The names that one ELF file holds: input files, input directories, and the reasons to always run.

    `always_reason` holds a reason that no read set lifts, and `source_reason` holds a name of the source tree that
    is not a file, which a usable read set lifts (the tests that always run).
    """

    files: list[str] = field(default_factory=list)
    directories: list[str] = field(default_factory=list)
    always_reason: str = ""
    source_reason: str = ""

    def to_json(self) -> dict[str, object]:
        """Return the scan as a JSON object for the state file."""
        return {
            "files": self.files,
            "directories": self.directories,
            "always": self.always_reason,
            "source": self.source_reason,
        }

    @staticmethod
    def from_json(value: object) -> Scan | None:
        """Return the scan of a JSON object, or None when the object is not a scan."""
        if not isinstance(value, dict):
            return None
        files, directories = value.get("files"), value.get("directories")
        always, source = value.get("always"), value.get("source")
        if not (isinstance(files, list) and isinstance(directories, list)):
            return None
        if not (isinstance(always, str) and isinstance(source, str)):
            return None
        if not all(isinstance(item, str) for item in files + directories):
            return None
        return Scan(files=files, directories=directories, always_reason=always, source_reason=source)


def real(path: str) -> str:
    """Return the real absolute path of `path`, without a final slash."""
    return os.path.realpath(path).rstrip("/") or "/"


def place_of(path: str) -> str:
    """Return the kind of a path, with each link followed: FOLDER, FILE, OTHER, or NOTHING for a path with no file."""
    try:
        mode = os.stat(path).st_mode
    except OSError, ValueError:
        return NOTHING
    return FOLDER if stat.S_ISDIR(mode) else FILE if stat.S_ISREG(mode) else OTHER


def read_trees(build_dir: Path) -> Trees:
    """Return the trees of a configured build directory.

    The source tree comes from CMAKE_HOME_DIRECTORY of the CMake cache (assay.readers.cmake).
    """
    if not cmake.is_configured(build_dir):
        raise RunnerError(f"{build_dir} is not a configured build directory.  Configure it first, for example "
                          f"`cmake --preset default`, and give its path.")
    try:
        found = cmake.cache(build_dir).get("CMAKE_HOME_DIRECTORY")
    except cmake.CmakeError as problem:
        raise RunnerError(f"the CMake cache of {build_dir} cannot be read: {problem}") from None
    if found is None:
        raise RunnerError(f"the CMake cache of {build_dir} holds no CMAKE_HOME_DIRECTORY.  {cmake.AGAIN}")
    source = found.value.strip()
    if not Path(source).is_dir():
        raise RunnerError(f"the CMake cache of {build_dir} names the source tree {source}, which does not exist.  "
                          f"{cmake.AGAIN}")
    return Trees(source_root=real(source), build_root=real(str(build_dir)))


def build_program(build_dir: Path, name: str) -> str:
    """Return the cmake or the ctest that the CMake cache of the build directory names, or stop."""
    try:
        return cmake_pin.configured_program(build_dir, name)
    except cmake_pin.PinError as error:
        raise RunnerError(str(error)) from None


def list_tests(build_dir: Path) -> tuple[ctest_reader.TestEntry, ...]:
    """Return each test of the build directory (assay.readers.ctest)."""
    try:
        return ctest_reader.tests(build_dir)
    except ctest_reader.CtestError as problem:
        raise RunnerError(str(problem)) from None


def canonical(test: ctest_reader.TestEntry) -> str:
    """Return the record of a test as one JSON text: its name, its command and each property."""
    return json.dumps({"name": test.name, "command": test.command, "properties": dict(test.properties)},
                      sort_keys=True)


def starts_subcommand(command: tuple[str, ...], index: int, subcommand: str) -> bool:
    """Return True when the word at `index` is the master loop and the next word is `subcommand`."""
    return (index + 1 < len(command) and os.path.basename(command[index]) == LOOP_MASTER
            and command[index + 1] == subcommand)


def is_fixture(command: tuple[str, ...]) -> bool:
    """Return True when the command starts the driver of a negative fixture, `loop fixture`.  O(length of command)."""
    return any(starts_subcommand(command, index, FIXTURE_SUBCOMMAND) for index in range(len(command)))


def is_selftest(command: tuple[str, ...]) -> bool:
    """Return True when the command runs the self-test of a tool, `guard selftest`.  O(length of command)."""
    return any(
        os.path.basename(word) == GUARD_MASTER and command[index + 1 : index + 2] == (SELFTEST_SUBCOMMAND,)
        for index, word in enumerate(command)
    )


def runs_in_default(test: ctest_reader.TestEntry) -> bool:
    """Tell if configuration default of the gate is the one run of a test that reads the build (the one run of a test).

    Such a test is a negative fixture, the self-test of a tool, a test with the label ONE_RUN_LABEL, or the test of
    the parse builds.
    """
    is_marked = ONE_RUN_LABEL in test.words_of(LABELS_PROPERTY)
    return is_marked or is_fixture(test.command) or is_selftest(test.command) or test.name == PARSE_BUILDS_TEST


def has_label(test: ctest_reader.TestEntry, labels: re.Pattern[str]) -> bool:
    """Tell if `labels` matches one label of a test in full (the option --labels)."""
    return any(labels.fullmatch(label) for label in test.words_of(LABELS_PROPERTY))


def is_labeled(test: ctest_reader.TestEntry, labels: re.Pattern[str] | None) -> bool:
    """Tell if --labels keeps a test: one of its labels matches, it checks the build, or the call has no --labels."""
    return labels is None or has_label(test, labels) or checks_the_build(test)


def checks_the_build(test: ctest_reader.TestEntry) -> bool:
    """Tell if the command of a test gives BUILD_DIR_OPTION after the launcher prefix (the option --labels).

    Such a test checks the objects or the records of each unit of a build, such as guard_plugin, an elf rule or a build
    rule.  Its result depends on the units that the build compiles, so --labels keeps it.  Complexity: linear in the
    words of the command.
    """
    start, _ = launcher_prefix(test.command)
    return BUILD_DIR_OPTION in test.command[start:]


def launcher_options(command: tuple[str, ...]) -> tuple[int, str, test_launcher.Options]:
    """Return the index after the test launcher prefix, the path of the master and the options of the launcher.

    The prefix is a Python interpreter, its options, the master loop, the
    subcommand test-step and its options with their values
    (assay.loop.teststep.OPTIONS).  A command with no launcher gives (0, "")
    and options with no value.  Complexity: linear in the words of the prefix.
    """
    options = test_launcher.Options()
    if not command or not os.path.basename(command[0]).startswith("python"):
        return 0, "", options
    index = 1
    while index < len(command) and command[index].startswith("-"):
        index += 1
    if not starts_subcommand(command, index, LAUNCHER_SUBCOMMAND):
        return 0, "", options
    master = command[index]
    index += 2
    while index < len(command) and command[index] in test_launcher.OPTIONS:
        if index + 1 < len(command):
            setattr(options, test_launcher.option_field(command[index]), command[index + 1])
        index += 2
    return index, master, options


def launcher_prefix(command: tuple[str, ...]) -> tuple[int, str]:
    """Return the index after the test launcher prefix and the path of the master, or (0, "") with no launcher."""
    index, master, _ = launcher_options(command)
    return index, master


def program_index(command: tuple[str, ...]) -> int | None:
    """Return the index of the program after the test launcher, its emulator, `cmake -E env` and `valgrind`, or None.

    The option --emulator-words of the launcher gives the words of the emulator (assay.loop.teststep, the emulator).
    A value that is not a count gives no emulator, and the launcher then refuses the test.
    """
    if not command:
        return None
    index, _launcher, options = launcher_options(command)
    if index < len(command):
        index += test_launcher.program_index(options, command[index:]) or 0
    if index >= len(command):
        return None
    name = os.path.basename(command[index])
    if name == "cmake" and command[index + 1:index + 3] == ("-E", "env"):
        index += 3
        while index < len(command):
            item = command[index]
            if item == "--modify":
                index += 2
            elif item.startswith("--") or ("=" in item and not item.startswith("/")):
                index += 1
            else:
                break
    elif name == "valgrind":
        index += 1
        while index < len(command) and command[index].startswith("-"):
            index += 1
    return index if index < len(command) else None


def env_assignments(command: tuple[str, ...], start: int, index: int) -> list[str]:
    """Return each VAR=VALUE word of a `cmake -E env` prefix between the test launcher at `start` and the program.

    Complexity: O(index - start).
    """
    if index - start < 3 or os.path.basename(command[start]) != "cmake" or command[start + 1:start + 3] != ("-E", "env"):
        return []
    return [word for word in command[start + 3:index] if "=" in word and not word.startswith("-")]


def source_paths_in(text: str, trees: Trees) -> list[str]:
    """Return each absolute path in `text` that is in the source tree and not in the build tree."""
    found: list[str] = []
    for match in re.finditer(re.escape(trees.source_root) + r"(?:/[^\s:;=,\"']*)?", text):
        candidate = os.path.normpath(match.group(0))
        if trees.is_source_only(candidate):
            found.append(candidate)
    return found


def data_sections(member: elf_file.Member) -> list[tuple[int, int]]:
    """Return the byte span of each allocated section that holds no code.  O(number of sections).

    Raises:
        elf_file.ElfError: If the file has no section header table, or a data section is outside the file
    """
    if not member.sections():
        raise elf_file.ElfError(f"{member.where}: the file has no section header table")
    return [member.span(section) for section in member.sections() if section.is_data]


def name_pattern(trees: Trees) -> re.Pattern[bytes]:
    """Return the pattern of an absolute path of the source tree or of the build tree, as bytes."""
    roots = sorted({trees.source_root, trees.build_root}, key=len, reverse=True)
    alternatives = b"|".join(re.escape(root.encode()) for root in roots)
    return re.compile(b"(?<!" + PATH_BYTES + b")(?:" + alternatives + b")(?:/" + PATH_BYTES + b"*)?(?!"
                      + PATH_BYTES + b")")


def scan_elf(path: str, trees: Trees) -> Scan:
    """Return the input names of one ELF file.  O(size of its data sections)."""
    try:
        with elf_file.mapped(path) as member:
            spans = data_sections(member)
            pattern = name_pattern(trees)
            names = {match.group(0).decode("utf-8", "surrogateescape")
                     for start, end in spans for match in pattern.finditer(member.searchable(), start, end)}
    except elf_file.ElfError as error:
        return Scan(always_reason=f"{path} is not an ELF64 file with a section header table: {error}")
    except OSError as error:
        return Scan(always_reason=f"the script cannot read {path}: {error.strerror}")
    scan = Scan()
    for name in sorted(names):
        candidate = os.path.normpath(name)
        if trees.is_in_build(candidate):
            (scan.directories if os.path.isdir(candidate) else scan.files).append(candidate)
        elif guard_inputs.is_compiled_file(candidate):
            # A C or C++ file is the text of a diagnostic, such as __FILE__ or std::source_location, and no data file.
            continue
        elif os.path.isfile(candidate):
            scan.files.append(candidate)
        elif not scan.source_reason:
            scan.source_reason = f"{path} names {candidate}, which is not a file of the source tree"
    return scan


def environment_text(is_launched: bool) -> str:
    """Return the text of the environment that a test gets, for its fingerprint (the environment).

    The text holds no MAKEFLAGS: the jobserver of a run names a new FIFO each time, and it does not change the result
    of a test.  Complexity: O(n log n) for n variables.
    """
    environment = {name: value for name, value in proc.environment().items() if name != jobserver.VARIABLE}
    shown = test_launcher.canonical_environment(environment) if is_launched else tuple(sorted(environment.items()))
    return f"{ENVIRONMENT_TEXT} {json.dumps(shown)}"


def shared_libraries(directory: str) -> list[str]:
    """Return each shared library directly in `directory`, sorted."""
    try:
        names = os.listdir(directory)
    except OSError:
        return []
    return sorted(os.path.join(directory, name) for name in names if SHARED_LIBRARY.search(name))


# ── The shared store ───────────────────────────────────────────────────────


class ResultStore:
    """The results of the runs with the status 0 that each build directory and each work tree share (the shared store).

    With the caches off, the store holds nothing and writes nothing.
    """

    def __init__(self) -> None:
        """Find the directory of the store in the root of the caches, and make it."""
        self.directory = cache.cache_root(STORE_NAME)

    def entry(self, key: str) -> Path | None:
        """Return the file of the entry of a key, or None when the caches are off."""
        return None if self.directory is None else self.directory / key[:2] / key

    def holds_pass(self, key: str) -> bool:
        """Return True when the store holds the result of a run with the status 0 for a key, and touch the entry.

        Complexity: one open of one file.
        """
        path = self.entry(key)
        if path is None:
            return False
        try:
            used = path.stat().st_mtime
            found = json.loads(path.read_bytes())
        except (OSError, ValueError):
            return False
        is_pass = isinstance(found, dict) and found.get("format") == STORE_FORMAT and found.get("verdict") == (
            VERDICT_PASSED
        )
        if is_pass:
            cache.mark_used(path, used)
        return is_pass

    def put(self, key: str, record_digest: str) -> None:
        """Write the result of a run with the status 0 for a key, with the SHA-256 of the record of the run.

        A failure of the write changes nothing.
        """
        path = self.entry(key)
        if path is None:
            return
        text = json.dumps({"format": STORE_FORMAT, "verdict": VERDICT_PASSED, "record": record_digest})
        with contextlib.suppress(OSError):
            cache.write_atomic(path, text.encode("ascii"))

    def remove(self, key: str) -> None:
        """Remove the entry of a key, when the store holds one."""
        path = self.entry(key)
        if path is not None:
            path.unlink(missing_ok=True)

    def hold_bound(self) -> bool:
        """Keep the store in its row of LIMITS of assay.core.cache, at its turn.  Return True when this call evicted."""
        return self.directory is not None and cache.hold_bound(self.directory, cache.LIMITS[STORE_NAME])


def text_digest(text: str) -> str:
    """Return the SHA-256 of a text, with each byte of a surrogate escape kept."""
    return hashlib.sha256(text.encode("utf-8", "surrogateescape")).hexdigest()


def record_digest(build_root: str, name: str) -> str:
    """Return the SHA-256 of the record of the last run of a test (assay.core.record), or "" with no record."""
    try:
        with open(cost_record.test_record_file(build_root, name), "rb") as handle:
            return hashlib.file_digest(handle, "sha256").hexdigest()
    except OSError:
        return ""


# ── The state file ─────────────────────────────────────────────────────────


def empty_state(trees: Trees) -> dict[str, object]:
    """Return a state with no record."""
    return {"version": STATE_VERSION, "source": trees.source_root, "build": trees.build_root, "passed": {},
            "failed": {}, "holes": {}, "scans": {}}


def kept_digests(memo: Mapping[str, object]) -> dict[str, list[object]]:
    """Return the kept hashes of the files of the last call in its memo (the digest memo), or none."""
    kept = memo.get("digests")
    if not isinstance(kept, dict):
        return {}
    return {path: value for path, value in kept.items() if isinstance(path, str) and isinstance(value, list)}


def kept_launchers(memo: Mapping[str, object]) -> dict[str, tuple[list[str], tuple[str, ...]]]:
    """Return the files and the rows of each launcher of a memo (the plan memo), or none for a different shape."""
    kept = memo.get("launchers")
    with contextlib.suppress(TypeError, ValueError):
        if isinstance(kept, dict):
            return {path: ([str(file) for file in files], tuple(map(str, rows))) for path, (files, rows) in kept.items()}
    return {}


def tools_of(tree: str) -> str:
    """Return the part of a state of a tree that holds the files of TOOLS (tree_state()), or "" for no state."""
    return tree.partition(" ")[2]


def kept_calls(memo: Mapping[str, object]) -> guard_inputs.CallCache:
    """Return the kept calls of a memo (the plan memo), or none for a different shape."""
    kept = memo.get("calls")
    with contextlib.suppress(TypeError):
        if isinstance(kept, dict):
            return {key: [str(name) for name in names] for key, names in kept.items()}
    return {}


def kept_inputs(memo: Mapping[str, object]) -> dict[str, str]:
    """Return the digest of the inputs of each question of a memo (the plan memo), or none for a different shape."""
    kept = memo.get("inputs")
    if not isinstance(kept, dict):
        return {}
    return {question: value for question, value in kept.items() if isinstance(question, str) and isinstance(value, str)}


def kept_holes(state: Mapping[str, object]) -> dict[str, str]:
    """Return the fingerprint of each test of a state that was red with the inputs of its last pass (the record)."""
    kept = state.get("holes")
    if not isinstance(kept, dict):
        return {}
    return {name: value for name, value in kept.items() if isinstance(name, str) and isinstance(value, str)}


def load_state(path: Path, trees: Trees) -> tuple[dict[str, object], str]:
    """Return the state and a note.  A damaged state, or the state of other trees, gives an empty state."""
    if not path.exists():
        return empty_state(trees), "no state file: each executable test runs"
    try:
        state = json.loads(path.read_text())
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        return empty_state(trees), f"the state file {path} is damaged ({error}): each executable test runs"
    is_valid = (isinstance(state, dict) and state.get("version") == STATE_VERSION
                and isinstance(state.get("scans"), dict)
                and all(isinstance(state.get(part), dict)
                        and all(isinstance(key, str) and isinstance(value, str) for key, value in state[part].items())
                        for part in ("passed", "failed")))
    if not is_valid:
        return empty_state(trees), f"the state file {path} is not in format {STATE_VERSION}: each executable test runs"
    if state.get("source") != trees.source_root or state.get("build") != trees.build_root:
        return empty_state(trees), f"the state file {path} belongs to other trees: each executable test runs"
    return {part: state.get(part, empty) for part, empty in empty_state(trees).items()}, ""


def save_state(path: Path, state: dict[str, object]) -> None:
    """Write the state through a temporary file and a rename, so that a reader never sees half of it."""
    temporary = path.with_name(f".{path.name}.{os.getpid()}")
    temporary.write_text(json.dumps(state, sort_keys=True))
    os.replace(temporary, path)


# ── The decisions ──────────────────────────────────────────────────────────


class Planner:
    """Decides for each test if it runs, and computes the fingerprint of each executable test."""

    def __init__(self, trees: Trees, state: dict[str, object], store: ResultStore,
                 kept: Mapping[str, object] | None = None) -> None:
        """Keep the trees, the state and the shared store, and start with the memo of the last call (the plan memo).

        `kept` is the document of memo_document(), or None for a planner with no memo.
        """
        self.trees = trees
        self.state = state
        self.store = store
        given_memo = {} if kept is None else kept
        self.digests = digest_memo.DigestMemo(kept_digests(given_memo))
        # Each decision reads the disk only through the facts.  The memo then knows what each one depends on.
        self.facts = plan_memo.Facts({
            FACT_DIGEST: lambda path: self.digests.digest(path),
            FACT_REAL: real,
            FACT_PLACE: place_of,
            FACT_LIBRARIES: lambda path: "\0".join(shared_libraries(path)),
            FACT_ENVIRONMENT: lambda word: text_digest(self.environment(word)),
            FACT_TREE: self.tree_state,
            FACT_HEAD: lambda root: self.deriver(root).head_text(),
            FACT_LAUNCHER: lambda launcher: text_digest(json.dumps(self.launcher_facts(launcher))),
            FACT_INPUTS: self.inputs_state,
            **{kind: functools.partial(readset.state_of, kind) for kind in readset.KINDS},
        })
        self.memo = plan_memo.PlanMemo(self.facts)
        # The state of the source tree of the memo, and in that state the files and the rows of each launcher and the
        # digest of the inputs of each question (inputs_state()).
        self.kept_tree, self.kept_launchers, self.kept_inputs = "", {}, {}
        # The calls of each closure of the source tree, and the part of its state that they hold for (tools_of()).
        self.calls: guard_inputs.CallCache = {}
        self.calls_tools = ""
        # The digest of each module that made one of the kept decisions (the plan memo).
        self.code: dict[str, str] = {}
        code = given_memo.get("code")
        if (given_memo.get("owner") == self.memo_owner() and isinstance(code, dict)
                and plan_memo.are_same(self.digests, code)):
            self.memo.load(given_memo)
            self.kept_tree, self.kept_launchers = str(given_memo.get("tree")), kept_launchers(given_memo)
            self.kept_inputs = kept_inputs(given_memo)
            self.calls, self.calls_tools = kept_calls(given_memo), str(given_memo.get("calls_tools"))
            self.code.update(code)
        self.note_code()
        # The path of the master guard of the source tree.
        self.master = os.path.join(trees.source_root, "utils", "bin", GUARD_MASTER)
        # The text of each environment of FACT_ENVIRONMENT.
        self.environments: dict[str, str] = {}
        self.used_scans: dict[str, object] = {}
        # The digest of each ELF file that the decision of now scans.
        self.scanned: set[str] = set()
        self.launcher_files: dict[str, tuple[list[str], tuple[str, ...]]] = {}
        # The inputs of each question that the Deriver of the source tree gave (question_inputs()).
        self.derived_inputs: dict[str, guard_inputs.Inputs | None] = {}
        # The list of the files of each tree, as tree_state() read it.
        self.tracked: dict[str, tuple[str, ...]] = {}
        # The Deriver of each tree, and the state of its tree from before its first read.
        self.derivers: dict[str, guard_inputs.Deriver] = {}
        self.derived_states: dict[str, str] = {}
        # The parse of each module, for each Deriver of the planner.  forget() keeps it (the warm start).
        self.parses: guard_inputs.ParseCache = {}
        # The roots of the shared key, the longest first.  A build directory in the source tree then gets its own mark.
        given = ((trees.build_root, cost_store.BUILD_MARK), (trees.source_root, cost_store.ROOT_MARK))
        self.marks = tuple(sorted(given, key=lambda item: -len(item[0])))
        # The answer of is_elf() for each digest of a file, which depends only on the bytes.
        self.elf_answers: dict[str, bool] = {}
        # The parsed lines of the read sets and the result of moved() for each path.  Each depends only on its text.
        self.read_lines: dict[str, readset.Entry | None] = {}
        self.moved_paths: dict[str, str] = {}
        # The decision of each test that a child classified, by its name (classify_ahead()).  forget() drops them.
        self.ahead: dict[str, Decision] = {}

    def forget(self) -> None:
        """Forget each digest of this call and each changed fact of a tree.  The next decision compares each input again.

        The next answer for a file compares its stat fields with the kept hash (the digest memo).  The next state of a
        key part comes from the disk.  A Deriver goes when its tree has a different state than before its first read,
        else a decision would hold the inputs of the earlier tree as good for the tree of now.  The inputs of the
        questions go with the Deriver of the source tree, and the inputs of the launchers always go.  The parse of a
        module stays, by its text.  A module with a new text gets a new parse (the warm start).
        """
        self.digests.forget()
        self.memo.forget()
        self.ahead.clear()
        self.launcher_files.clear()
        for root in [root for root, deriver in self.derivers.items() if not self.is_derived_now(root, deriver)]:
            del self.derivers[root]
        if self.trees.source_root not in self.derivers:
            self.derived_inputs.clear()

    def is_derived_now(self, root: str, deriver: guard_inputs.Deriver) -> bool:
        """Tell if the tree of a Deriver has the state from before the first read, and the same HEAD commit."""
        with contextlib.suppress(OSError, git.GitError):
            state = self.facts.known(FACT_TREE, root)
            return state == self.derived_states.get(root) and deriver.is_current(self.tracked.get(root))
        return False

    def deriver(self, root: str) -> guard_inputs.Deriver:
        """Return the reader of the inputs of the tests of the master guard of a tree, one for each tree.

        The Deriver of the source tree gets the kept calls while the files of TOOLS are the ones that gave them.
        """
        if root not in self.derivers:
            self.derived_states.pop(root, None)
            with contextlib.suppress(OSError, git.GitError):
                self.derived_states[root] = self.facts.known(FACT_TREE, root)
            calls = None
            if root == self.trees.source_root:
                tools = tools_of(self.derived_states.get(root, ""))
                if not tools or tools != self.calls_tools:
                    self.calls, self.calls_tools = {}, tools
                calls = self.calls
            self.derivers[root] = guard_inputs.Deriver(Path(root), self.parses, calls, self.tracked.get(root))
        return self.derivers[root]

    def environment(self, word: str) -> str:
        """Return the text of the environment LAUNCHED or PLAIN for a fingerprint, one time for each call.

        The memo holds only the digest of the text, because the environment of a shell can hold a secret.
        """
        if word not in self.environments:
            self.environments[word] = environment_text(is_launched=word == LAUNCHED)
        return self.environments[word]

    def note_code(self) -> dict[str, str]:
        """Add each module that this process loaded to the code of the memo, and return the code (the plan memo).

        The first digest of a module stays, because the process runs the text that it loaded.  Complexity: one digest
        of each new module.
        """
        for path in plan_memo.code_files():
            if path not in self.code:
                self.code[path] = self.digests.digest(path)
        return self.code

    def warm(self) -> None:
        """Calculate the inputs of each rule of the source tree and of each kept question, and keep them for the decision
        (the warm start).

        When the memo still holds for each fact outside the build, no decision needs them, and the function calculates
        nothing.
        """
        build = self.trees.build_root + "/"
        with contextlib.suppress(OSError, git.GitError):
            if self.memo.holds_outside(build):
                return
        self.deriver(self.trees.source_root).warm()
        for question in self.memo.paths(FACT_INPUTS):
            self.question_inputs(question)

    def tree_state(self, root: str) -> str:
        """Return the state of a tree for assay.loop.inputs: the list of its files and each file and folder of TOOLS.

        The inputs of the tests of the master guard depend on nothing else, apart from the HEAD commit.  The list comes
        from git, and the next Deriver of the tree gets it.  The state is two digests with a space between them: one of
        the list, and one of the files and the folders of TOOLS (tools_of()).

        Raises:
            git.GitError: If the root is not a git work tree
        """
        # A tree that git cannot read any more has no list, and not the list of an earlier look.
        self.tracked.pop(root, None)
        tracked = self.tracked[root] = git.tracked_files(Path(root), with_new=True)
        tools = [path for path in tracked if path.startswith(TOOLS)]
        folders = {os.path.dirname(path) for path in tools}
        state = hashlib.sha256("\n".join(tools).encode("utf-8", "surrogateescape"))
        for path in tools:
            state.update(self.digests.digest(f"{root}/{path}").encode("utf-8", "surrogateescape"))
        for folder in sorted(folders):
            state.update(f"{folder} {readset.state_of(readset.LIST, f'{root}/{folder}')}\n".encode())
        return f"{text_digest('\n'.join(tracked))} {state.hexdigest()}"

    def question_inputs(self, question: str) -> guard_inputs.Inputs | None:
        """Return the inputs of a test of the master guard, one time for each Deriver of the source tree.

        `question` is the JSON text of all that the inputs depend on beside the source tree: the words after the master,
        and the names of the variables of the test.  Complexity: the cost of assay.loop.inputs for the words.
        """
        if question not in self.derived_inputs:
            words, variables = json.loads(question)
            self.derived_inputs[question] = self.deriver(self.trees.source_root).test_inputs(words, set(variables))
        return self.derived_inputs[question]

    def inputs_state(self, question: str) -> str:
        """Return the digest of the inputs of a question, from the memo while the source tree is the one of the memo.

        It holds the names of the files, the texts and the reasons, and not the bytes of the files.  A decision reads no
        other part of the inputs.  The HEAD commit is a fact of its own, because tree_state() does not hold it.  So the
        digest tells only that the test reads it.
        Complexity: one look at the state of the tree, or the cost of question_inputs().
        """
        kept = self.kept_inputs.get(question)
        with contextlib.suppress(git.GitError):
            if kept is not None and self.facts.known(FACT_TREE, self.trees.source_root) == self.kept_tree:
                return kept
        found = self.question_inputs(question)
        if found is None:
            return NOTHING
        texts = [guard_inputs.HEAD_TEXT if text.startswith(guard_inputs.HEAD_TEXT) else text for text in found.texts]
        # No path and no text holds a null byte, and the count of the files tells where the texts start.
        return text_digest("\0".join([str(len(found.files)), *found.files, *texts, found.always, found.build]))

    def memo_owner(self) -> list[str]:
        """Return what the memo belongs to: the Python and the two trees."""
        return [sys.version, self.trees.source_root, self.trees.build_root]

    def memo_document(self) -> dict[str, object]:
        """Return the memo of this call for the next one: the decisions with their facts, the code and the digests."""
        root = self.trees.source_root
        has_tree = root in self.derivers
        with contextlib.suppress(OSError, git.GitError):
            if has_tree:
                tree = self.facts.known(FACT_TREE, root)
                launchers = {path: self.launcher_facts(path) for path in self.launcher_files}
                inputs = {path: self.facts.known(FACT_INPUTS, path) for path in self.memo.paths(FACT_INPUTS)}
                self.kept_tree, self.kept_launchers, self.kept_inputs = tree, launchers, inputs
        return {**self.memo.document(), "owner": self.memo_owner(), "code": self.note_code(), "tree": self.kept_tree,
                "launchers": self.kept_launchers, "inputs": self.kept_inputs, "calls": self.calls,
                "calls_tools": self.calls_tools, "digests": self.digests.entries()}

    def scan(self, path: str) -> Scan:
        """Return the scan of an ELF file, from the state when the state holds the scan of the same bytes."""
        digest = self.facts.value(FACT_DIGEST, path)
        scans = self.state["scans"]
        assert isinstance(scans, dict)
        stored = Scan.from_json(scans.get(digest))
        result = stored if stored is not None else scan_elf(path, self.trees)
        self.used_scans[digest] = result.to_json()
        self.scanned.add(digest)
        return result

    def read_ahead(self, tests: tuple[ctest_reader.TestEntry, ...]) -> None:
        """Hash and scan each changed file of the build that a command names, in forked children (the reads ahead).

        The decision then finds each hash in the memo and each scan in the state.  After a failure of a child, the
        decision reads each file itself, as with no reads ahead.  Complexity: one stat of each such file, and one read
        of each changed one.
        """
        named = {word for test in tests for word in test.command if os.path.isabs(word) and self.trees.is_in_build(word)}
        changed = [path for path in sorted({real(word) for word in named})
                   if os.path.isfile(path) and not self.digests.holds(path)]

        def read(batch: Sequence[str]) -> tuple[dict[str, digest_memo.Entry], dict[str, object]]:
            """Return the kept hashes and the scans of some files."""
            for path in batch:
                if elf_file.is_elf(path):
                    self.scan(path)
                else:
                    self.digests.digest(path)
            hashes = self.digests.entries()
            return {path: hashes[path] for path in batch if path in hashes}, self.used_scans

        scans = self.state["scans"]
        assert isinstance(scans, dict)
        try:
            results = jobserver.each_forked(read, list(itertools.batched(changed, READ_BATCH, strict=False)))
        except jobserver.ChildFailed as problem:
            check_report.write_line(f"loop test: the reads ahead stop: {problem}")
            return
        for hashes, found in results:
            self.digests.adopt(hashes)
            scans.update(found)

    def classify_ahead(self, tests: Sequence[ctest_reader.TestEntry]) -> None:
        """Take the kept decision of each test that is no fixture, and classify the others in forked children (the reads
        ahead).

        After a failure of a child, decision_of() classifies each test itself.  Complexity: one look at the memo for
        each test, and classify() for each test with no kept decision, with CLASSIFY_BATCH tests in each child.
        """
        chosen: list[ctest_reader.TestEntry] = []
        for test in tests:
            if is_fixture(test.command):
                continue
            kept = self.kept_decision(test)
            if kept is None:
                chosen.append(test)
            else:
                self.ahead[test.name] = kept
        if len(chosen) <= CLASSIFY_BATCH:
            return
        if any(self.master in test.command for test in chosen):
            # Each child then finds the inputs of the rules, and does not calculate them again.
            self.deriver(self.trees.source_root).warm()
        unnamed = ctest_reader.TestEntry("", ())

        def classify(batch: Sequence[ctest_reader.TestEntry]) -> tuple[
                list[Decision], dict[str, digest_memo.Entry], dict[str, object], plan_memo.Part, dict[str, str]]:
            """Return the decisions of some tests, their part of the memo and its code, and the hashes and the scans
            that only this child used."""
            before = self.digests.entries()
            decisions = [replace(self.classify(test), test=unnamed, reads=None) for test in batch]
            hashes = {path: entry for path, entry in self.digests.entries().items() if before.get(path) != entry}
            return decisions, hashes, self.used_scans, self.memo.part(test.name for test in batch), self.note_code()

        batches = list(itertools.batched(chosen, CLASSIFY_BATCH, strict=False))
        try:
            results = jobserver.each_forked(classify, batches)
        except jobserver.ChildFailed as problem:
            check_report.write_line(f"loop test: the decisions ahead stop: {problem}")
            return
        for batch, (decisions, hashes, scans, part, code) in zip(batches, results, strict=True):
            self.digests.adopt(hashes, is_used=True)
            self.used_scans.update(scans)
            self.memo.adopt(part)
            self.code = {**code, **self.code}
            self.ahead.update({test.name: replace(decision, test=test)
                               for test, decision in zip(batch, decisions, strict=True)})

    def kept_decision(self, test: ctest_reader.TestEntry) -> Decision | None:
        """Return the decision of the memo for a test when each fact of it is the same, else None (the plan memo)."""
        answer = self.memo.find(test.name, text_digest(canonical(test)))
        if answer is None:
            return None
        kind, reason, fingerprint, shared, static, is_build_free, is_current, scanned = answer
        scans = self.state["scans"]
        assert isinstance(scans, dict) and isinstance(scanned, list)
        self.used_scans.update({digest: scans[digest] for digest in scanned if digest in scans})
        return Decision(test, str(kind), str(reason), fingerprint=str(fingerprint), shared=str(shared),
                        static=str(static), is_build_free=bool(is_build_free), is_current=bool(is_current))

    def decision_of(self, test: ctest_reader.TestEntry) -> Decision:
        """Return the decision of a child for a test, one time, else the decision of classify() (the reads ahead)."""
        found = self.ahead.pop(test.name, None)
        return self.classify(test) if found is None else found

    def build_program(self, test: ctest_reader.TestEntry) -> str | None:
        """Return the program of a test when it is an ELF file of the build tree, else None (the executable test).

        A fixture, a test of the master guard and a script test have no such program.  A program of the build tree
        that is not there at this time counts as an ELF file, because the build makes it.
        """
        if is_fixture(test.command):
            return None
        index = program_index(test.command)
        if index is None:
            return None
        named = test.command[index]
        program = self.facts.value(FACT_REAL, named) if os.path.isabs(named) else named
        if not os.path.isabs(program) or not self.trees.is_in_build(program):
            return None
        return None if self.facts.value(FACT_PLACE, program) != NOTHING and not self.is_elf(program) else program

    def classify(self, test: ctest_reader.TestEntry) -> Decision:
        """Return the kind of a test and, for an executable test, its fingerprint, and keep the decision in the memo."""
        if is_fixture(test.command):
            return Decision(test, KIND_FIXTURE, REASON_FIXTURE)
        self.scanned = set()
        self.facts.begin()
        try:
            decision = self.decided(test)
        finally:
            noted = self.facts.end()
        self.memo.keep(test.name, text_digest(canonical(test)), noted, [
            decision.kind, decision.reason, decision.fingerprint, decision.shared, decision.static,
            decision.is_build_free, decision.is_current, sorted(self.scanned)])
        return decision

    def decided(self, test: ctest_reader.TestEntry) -> Decision:
        """Return the decision of classify() for a test that is no fixture.  It reads the disk only through the facts."""
        trees = self.trees
        index = program_index(test.command)
        if index is None:
            return Decision(test, KIND_SCRIPT, REASON_SCRIPT)
        guard = self.guard_decision(test, index)
        if guard is not None:
            return guard
        program = self.build_program(test)
        if program is None:
            return self.script_decision(test)
        start, launcher = launcher_prefix(test.command)
        always = self.property_reason(test)
        if always:
            return Decision(test, KIND_ALWAYS, always)
        named = {self.facts.value(FACT_REAL, item) for item in test.command[start:] if os.path.isabs(item)}
        inputs = {path for path in named if trees.is_in_build(path) and self.facts.value(FACT_PLACE, path) != FOLDER}
        inputs.add(program)
        launcher_files, texts = self.launcher_inputs(launcher)
        inputs.update(launcher_files)
        directories: set[str] = set()
        lifted = self.source_reason(test, start)
        for item in sorted(inputs):
            if not self.is_elf(item):
                continue
            scan = self.scan(item)
            if scan.always_reason:
                return Decision(test, KIND_ALWAYS, scan.always_reason)
            lifted = lifted or scan.source_reason
            inputs.update(scan.files)
            directories.update(scan.directories)
        static, _ = self.fingerprints(test, inputs, directories, texts)
        is_usable, reads = self.read_set(test, start)
        if not is_usable or (lifted and reads is None):
            return Decision(test, KIND_ALWAYS, lifted if is_usable else REASON_READS, static=static)
        fingerprint, shared = self.fingerprints(test, inputs, directories, texts, reads)
        return Decision(test, KIND_EXECUTABLE, "", fingerprint=fingerprint, shared=shared, static=static, reads=reads,
                        is_current=reads is None or self.is_current(reads))

    def script_decision(self, test: ctest_reader.TestEntry) -> Decision:
        """Return the decision for a script test: KIND_TRACED with a usable read set, else KIND_SCRIPT (the script test).

        Complexity: one read of the read set, and one signature of each key part.  The digest cache gives the digest of
        each input and key part, or the call reads the file one time.
        """
        always = self.property_reason(test)
        if always:
            return Decision(test, KIND_ALWAYS, always)
        start, launcher, options = launcher_options(test.command)
        build_root = self.trees.build_root
        named = [self.facts.value(FACT_REAL, item) for item in test.command[start:] if os.path.isabs(item)]
        inputs = {path for path in named
                  if self.trees.is_in_build(path) and self.facts.value(FACT_PLACE, path) != FOLDER}
        launcher_files, texts = self.launcher_inputs(launcher)
        inputs.update(launcher_files)
        static, _ = self.fingerprints(test, inputs, set(), texts)
        if options.trace == test_launcher.TRACE_NEVER:
            return Decision(test, KIND_SCRIPT, REASON_UNTRACED, static=static)
        is_usable, reads = self.read_set(test, start)
        if reads is None:
            return Decision(test, KIND_SCRIPT, REASON_SCRIPT if is_usable else REASON_READS, static=static)
        fingerprint, shared = self.fingerprints(test, inputs, set(), texts, reads)
        names_build = any(build_root in item for item in (*test.command[start:], *test.words_of("ENVIRONMENT")))
        reads_build = any(self.trees.is_in_build(entry.path) for entry in reads.key_parts())
        is_current = self.is_current(reads)
        is_build_free = not names_build and not reads_build and is_current
        return Decision(test, KIND_TRACED, "", fingerprint=fingerprint, shared=shared, static=static, reads=reads,
                        is_build_free=is_build_free, is_current=is_current)

    def is_current(self, reads: readset.ReadSet) -> bool:
        """Tell if each key part of a read set has the signature that it had at the end of the run.

        Complexity: one look at a fact for each key part.
        """
        return all(self.facts.value(readset.READ if entry.kind == readset.EXEC else entry.kind, entry.path) == entry.end
                   for entry in reads.key_parts())

    def read_set(self, test: ctest_reader.TestEntry, start: int) -> tuple[bool, readset.ReadSet | None]:
        """Return True when a test has no read set or a usable one, and its usable read set or None (the read set).

        `start` is the index of the command after the test launcher.  Complexity: one read of the read set.
        """
        path = readset.read_set_file(self.trees.build_root, test.name)
        if self.facts.value(FACT_DIGEST, path) == digest_memo.MISSING:
            return True, None
        found = readset.read(path, self.read_lines)
        if found is None:
            return False, None
        is_pass = found.status == 0 or not self.is_pass_at_zero(test)
        is_usable = is_pass and found.is_settled and found.command == tuple(test.command[start:])
        return is_usable, found if is_usable else None

    @staticmethod
    def is_pass_at_zero(test: ctest_reader.TestEntry) -> bool:
        """Return True when ctest accepts a run of a test only with the exit status 0 (the read set).

        The property PASS_REGULAR_EXPRESSION, or the value yes of WILL_FAIL, gives the verdict of a test.
        """
        if test.words_of("PASS_REGULAR_EXPRESSION"):
            return False
        return not any(word.upper() in TRUE_WORDS for word in test.words_of("WILL_FAIL"))

    def guard_facts(self, test: ctest_reader.TestEntry, index: int) -> GuardFacts | None:
        """Return the facts of a test of the master guard with inputs, or None for each other test.

        `index` is the index of the program of the command.  The tests of the master guard and the tests that read the
        build give the rules.  Complexity: the cost of assay.loop.inputs for the words of the test.
        """
        command = test.command
        if not os.path.basename(command[index]).startswith("python"):
            return None
        position = index + 1
        while position < len(command) and command[position].startswith("-"):
            position += 1
        if (position >= len(command) or not os.path.isabs(command[position])
                or self.facts.value(FACT_REAL, command[position]) != self.master):
            return None
        start, launcher = launcher_prefix(command)
        assignments = [*test.words_of("ENVIRONMENT"), *env_assignments(command, start, index)]
        variables = {item.split("=", 1)[0] for item in assignments if "=" in item}
        words = command[position + 1:]
        root = self.trees.source_root
        question = json.dumps([words, sorted(variables)])
        found = self.question_inputs(question)
        self.facts.value(FACT_INPUTS, question)
        try:
            # A tree with no state can have inputs that hold only for this call.
            self.facts.known(FACT_TREE, root)
            if found is not None and any(text.startswith(guard_inputs.HEAD_TEXT) for text in found.texts):
                self.facts.value(FACT_HEAD, root)
        except git.GitError:
            self.facts.refuse()
        if found is None:
            return None
        values = [*command[start:], *(item.split("=", 1)[1] for item in assignments if "=" in item)]
        named = tuple(self.facts.value(FACT_REAL, value) for value in values if os.path.isabs(value))
        build = found.build
        if not build and words[:1] == ("selftest",):
            directory = next((path for path in named if self.trees.is_in_build(path)
                              and self.facts.value(FACT_PLACE, path) == FOLDER), "")
            build = f"the group test reads the build directory {directory}" if directory else ""
        unknown = (found.always or self.property_reason(test, frozenset({guard_inputs.TREE_FIXTURE}))
                   or self.source_reason(test, start, position))
        always = found.always or build or unknown
        built = next((path for path in found.files if self.trees.is_in_build(path)), "")
        if not build and built:
            build = f"the test reads {built} of the build directory"
        return GuardFacts(found, always, unknown, build, start, launcher, self.master, named)

    def guard_decision(self, test: ctest_reader.TestEntry, index: int) -> Decision | None:
        """Return the decision of a test of the master guard with inputs, or None for each other test.

        `index` is the index of the program of the command.  The tests of the
        master guard gives the rules.  Complexity: the cost of
        assay.loop.inputs for the words of the test, and one digest of each
        input that the digest cache does not hold.
        """
        facts = self.guard_facts(test, index)
        if facts is None:
            return None
        if facts.always:
            return Decision(test, KIND_ALWAYS, facts.always)
        launcher_files, launcher_texts = self.launcher_inputs(facts.launcher)
        files = {*facts.found.files, *launcher_files}
        files.update(path for path in facts.named
                     if path != facts.master and self.facts.value(FACT_PLACE, path) == FILE)
        fingerprint, shared = self.fingerprints(test, files, set(), (*facts.found.texts, *launcher_texts))
        return Decision(test, KIND_GUARD, "", fingerprint=fingerprint, shared=shared, static=fingerprint)

    def launcher_inputs(self, launcher: str) -> tuple[list[str], tuple[str, ...]]:
        """Return the files and the texts that the test launcher reads.

        The files are the inputs of the launcher (assay.loop.inputs, the
        meters of a test).  The texts are the rows of the rules of the launcher in the registry, and
        the clean environment of the test (environment_text()).  A change of
        a different row then changes no input.  One time for each call of the
        script.  A test with no launcher, "", gets the whole environment of the script and reads no such file.
        """
        word = LAUNCHED if launcher else PLAIN
        self.facts.value(FACT_ENVIRONMENT, word)
        if not launcher:
            return [], (self.environment(word),)
        self.facts.value(FACT_LAUNCHER, launcher)
        files, rows = self.launcher_facts(launcher)
        return files, (*rows, self.environment(word))

    def launcher_facts(self, launcher: str) -> tuple[list[str], tuple[str, ...]]:
        """Return the files and the rows of a launcher, from the memo while the source tree is the one of the memo.

        One time for each call of the script.  Complexity: one parse of each module of the closure, or one look at the
        state of the tree.
        """
        if launcher not in self.launcher_files:
            root = os.path.dirname(os.path.dirname(os.path.dirname(real(launcher))))
            kept = self.kept_launchers.get(launcher) if root == self.trees.source_root else None
            with contextlib.suppress(git.GitError):
                if kept is not None and self.facts.known(FACT_TREE, root) == self.kept_tree:
                    self.launcher_files[launcher] = kept
                    return kept
            meter = self.deriver(root).meter_inputs(LAUNCHER_MODULE, test_launcher.ROWS)
            self.launcher_files[launcher] = (list(meter.files), meter.texts)
        return self.launcher_files[launcher]

    def property_reason(self, test: ctest_reader.TestEntry, fixtures: frozenset[str] = frozenset()) -> str:
        """Return the property that makes a test always run, or an empty string (the tests that always run).

        A property of a fixture with only the names of `fixtures` gives no reason.
        """
        for name in ALWAYS_RUN_PROPERTIES:
            if name not in test.properties:
                continue
            if name in FIXTURE_PROPERTIES and fixtures and set(test.words_of(name)) <= fixtures:
                continue
            return f"the test has the property {name}"
        return ""

    def source_reason(self, test: ctest_reader.TestEntry, start: int, master: int = -1) -> str:
        """Return the path of the source tree that makes a test always run, or an empty string.

        A usable read set lifts this reason for an executable test (the tests that always run).  `start` is the index
        after the test launcher prefix.  The launcher is a file of the source tree by design, and its files are
        inputs of the fingerprint.  The check of the command then starts after it.  The word at `master` is an input
        too: the master guard of a test of that master.
        """
        for position, item in enumerate(test.command[start:], start):
            found = source_paths_in(item, self.trees) if position != master else []
            if found:
                return f"the command names {found[0]} of the source tree"
        for name in ENVIRONMENT_PROPERTIES:
            for value in test.words_of(name):
                found = source_paths_in(value, self.trees)
                if found:
                    return f"the property {name} names {found[0]} of the source tree"
        for directory in test.words_of("WORKING_DIRECTORY"):
            if self.trees.is_source_only(self.facts.value(FACT_REAL, directory)):
                return f"the working directory {directory} is in the source tree"
        return ""

    def fingerprints(self, test: ctest_reader.TestEntry, inputs: set[str], directories: set[str],
                     texts: tuple[str, ...] = (), reads: readset.ReadSet | None = None) -> tuple[str, str]:
        """Return the fingerprint of a test in this build directory, and its key in the shared store.

        The fingerprint is the SHA-256 of the record of the test, of the bytes of each of its inputs and of its texts.
        It also holds the key parts of the read set of the test (the read set).  The shared store gives the rules of
        the key.  Complexity: O(n log n) for n input files and key parts, with one digest of each file that the
        digest cache does not hold.
        """
        files = set(inputs)
        value = self.facts.value
        for directory in directories:
            files.update(path for path in value(FACT_LIBRARIES, directory).split("\0") if path)
        digests = sorted((path, value(FACT_DIGEST, path)) for path in files)
        read_parts = None if reads is None else sorted(
            (entry.kind, entry.path, self.part_state(entry.kind, entry.path)) for entry in reads.key_parts()
        )
        local = json.dumps([canonical(test), digests, sorted(directories), sorted(texts), read_parts])
        shared_record = {
            "name": test.name,
            "command": [cost_store.relocated(word, self.marks) for word in test.command],
            "properties": {name: [cost_store.relocated(word, self.marks) for word in words]
                           for name, words in test.properties.items()},
        }
        shared = json.dumps([
            STORE_FORMAT,
            json.dumps(shared_record, sort_keys=True),
            sorted((self.moved(path), digest) for path, digest in digests),
            sorted(self.moved(directory) for directory in directories),
            sorted(cost_store.relocated(text, self.marks) for text in texts),
            None if read_parts is None else sorted(
                (kind, self.moved(path), cost_store.relocated(value, self.marks) if kind == readset.LINK else value)
                for kind, path, value in read_parts),
        ])
        return text_digest(local), text_digest(shared)

    def part_state(self, kind: str, path: str) -> str:
        """Return the state of a key part: the digest of a file, else the state of its kind (readset.state_of()).

        One time for each kind and path between two calls of forget().
        """
        return self.facts.value(FACT_DIGEST if kind in (readset.READ, readset.EXEC) else kind, path)

    def is_elf(self, path: str) -> bool:
        """Tell if a file starts with the ELF magic, one time for each digest of a file."""
        digest = self.facts.value(FACT_DIGEST, path)
        found = self.elf_answers.get(digest)
        if found is None:
            found = self.elf_answers[digest] = elf_file.is_elf(path)
        return found

    def moved(self, path: str) -> str:
        """Return a path with the mark of its root, the build directory or the source root, for the root."""
        found = self.moved_paths.get(path)
        if found is None:
            found = path
            for root, mark in self.marks:
                if path == root or path.startswith(root + "/"):
                    found = mark + path[len(root):]
                    break
            self.moved_paths[path] = found
        return found

    def decide(self, tests: tuple[ctest_reader.TestEntry, ...], run_all: bool,
               only: frozenset[str] | None = None, is_build_only: bool = False,
               unsettled: frozenset[str] = frozenset(), labels: re.Pattern[str] | None = None,
               is_own_only: bool = False) -> list[Decision]:
        """Return the decision for each test (the record, the shared store).

        With `is_own_only`, only a pass of this build directory skips a test, and no result of the shared store does.

        With `only`, each test that it does not name gets the kind KIND_UNNAMED, and the script skips it (the tests
        that read the build).  A fixture of `unsettled` runs also when `only` does not name it.  With `labels`, each
        test with no label that it matches gets the kind KIND_UNLABELED, and the script skips it.  Complexity: classify()
        for each test that `only` names.  For each test of FINGERPRINTED with no record of its own, one open of one
        entry of the store.
        """
        passed, failed = self.state["passed"], self.state["failed"]
        assert isinstance(passed, dict) and isinstance(failed, dict)
        holes = kept_holes(self.state)
        decisions: list[Decision] = []

        def left_out(test: ctest_reader.TestEntry) -> Decision | None:
            """Return the decision of a test that `only` or `labels` leaves out, or None for each other test."""
            is_unsettled = test.name in unsettled and is_fixture(test.command)
            if only is not None and test.name not in only and not is_unsettled:
                return Decision(test, KIND_UNNAMED, REASON_UNNAMED, is_skipped=True)
            if not is_labeled(test, labels):
                return Decision(test, KIND_UNLABELED, REASON_UNLABELED, is_skipped=True)
            return None

        outside = [left_out(test) for test in tests]
        self.classify_ahead([test for test, decision in zip(tests, outside, strict=True) if decision is None])
        for test, held in zip(tests, outside, strict=True):
            if held is not None:
                decisions.append(held)
                continue
            decision = self.decision_of(test)
            if only is not None and test.name not in only:
                decision.reason = REASON_UNSETTLED
            if is_build_only and (decision.kind == KIND_GUARD or decision.is_build_free):
                decision.reason = REASON_BUILD_FREE
                decision.is_skipped = True
            elif is_build_only and runs_in_default(test):
                decision.reason = REASON_DEFAULT
                decision.is_skipped = True
            elif decision.kind in FINGERPRINTED:
                recorded = passed.get(test.name)
                decision.is_unchanged = decision.fingerprint in (recorded, holes.get(test.name))
                if run_all:
                    decision.reason = REASON_ALL
                elif recorded == decision.fingerprint:
                    decision.reason = REASON_SAME
                    decision.is_skipped = True
                elif failed.get(test.name) == decision.fingerprint:
                    decision.reason = REASON_FAILED
                elif not is_own_only and self.store.holds_pass(decision.shared):
                    decision.reason = REASON_STORE
                    decision.is_skipped = True
                elif recorded is None:
                    decision.reason = REASON_NO_RECORD
                else:
                    decision.reason = REASON_CHANGED
            decisions.append(decision)
        run_dependents(decisions)
        return decisions


def run_dependents(decisions: list[Decision]) -> None:
    """Run each test with a test of its DEPENDS that runs, also through a different test (the tests that always run).

    Such a test gets no mark of unchanged inputs, because the plan cannot know what the other test writes.  A test that
    the options of the call leave out stays out.  Complexity: O(n + e) for n decisions and e names of DEPENDS.
    """
    dependents: dict[str, list[Decision]] = {}
    for decision in decisions:
        for name in decision.test.words_of(DEPENDS_PROPERTY):
            dependents.setdefault(name, []).append(decision)
    pending = [decision.test.name for decision in decisions if not decision.is_skipped]
    seen = set(pending)
    while pending:
        for decision in dependents.get(pending.pop(), ()):
            decision.is_unchanged = False
            if decision.is_skipped and decision.reason in (REASON_SAME, REASON_STORE):
                decision.is_skipped = False
                decision.reason = REASON_DEPENDS
            if not decision.is_skipped and decision.test.name not in seen:
                seen.add(decision.test.name)
                pending.append(decision.test.name)


# ── The tests that read the build ──────────────────────────────────────────


def build_tests(build_dir: Path) -> dict[str, guard_inputs.Inputs]:
    """Return the inputs in the source tree of each test of the master guard of a build that reads the build.

    The tests that read the build give the rules.  A test with a different reason to run on each call gets inputs with
    that reason.  Complexity: the cost of assay.loop.inputs for the words of each test of the master guard, with no
    digest of a file.

    Raises:
        RunnerError: If the build directory or its tests cannot be read
    """
    trees = read_trees(build_dir)
    planner = Planner(trees, empty_state(trees), ResultStore())
    found: dict[str, guard_inputs.Inputs] = {}
    for test in list_tests(build_dir):
        index = program_index(test.command)
        facts = planner.guard_facts(test, index) if index is not None else None
        if facts is None or not facts.build:
            continue
        sources = tuple(path for path in facts.found.files if not trees.is_in_build(path))
        found[test.name] = replace(facts.found, files=sources, always=facts.unknown)
    return found


def meter_inputs(root: Path) -> tuple[guard_inputs.Inputs, ...]:
    """Return the inputs of the test launcher and of the fixture driver of a tree (the tests that read the build).

    The driver judges the rules of the launcher and the rules that FIXTURE_HOLDER holds.  Complexity: one parse of each
    module of the two closures.
    """
    deriver = guard_inputs.Deriver(root)
    held = [rule.id for rule in deriver.registry.rules.values() if rule.held_by == FIXTURE_HOLDER]
    return (
        deriver.meter_inputs(LAUNCHER_MODULE, test_launcher.ROWS),
        deriver.meter_inputs(FIXTURE_MODULE, (*test_launcher.ROWS, *held)),
    )


# ── The run ────────────────────────────────────────────────────────────────


def print_plan(decisions: list[Decision], build_dir: Path) -> None:
    """Print one line for each kind and reason, with its count."""
    groups = Counter(("skip" if decision.is_skipped else "run", decision.kind, decision.reason)
                     for decision in decisions)
    print(f"loop test: {len(decisions)} tests in {build_dir}")
    order = {kind: index for index, kind in enumerate(PLAN_ORDER)}
    for (action, kind, reason), count in sorted(groups.items(), key=lambda item: (item[0][0], order[item[0][1]])):
        print(f"  {action:4} {count:5}  {kind}: {reason}")


def write_list(path: Path, names: list[str]) -> None:
    """Write one test name on each line of `path`."""
    path.write_text("".join(f"{name}\n" for name in names))


@dataclass(frozen=True, slots=True)
class PlannedTest:
    """One entry of the plan of a call (the plan): the name, the kind, the reason, the shared key, the skip and the mark
    of a test whose inputs are the inputs of its last pass."""

    name: str
    kind: str
    reason: str
    shared: str
    is_skipped: bool
    is_unchanged: bool = False


def write_plan(path: Path, decisions: list[Decision]) -> None:
    """Write the plan of a call: one entry for each decision, in the sequence of the decisions (the plan)."""
    entries = [
        {
            "name": decision.test.name,
            "kind": decision.kind,
            "reason": decision.reason,
            "shared": decision.shared,
            "skipped": decision.is_skipped,
            "unchanged": decision.is_unchanged,
        }
        for decision in decisions
    ]
    path.write_text(json.dumps({"format": PLAN_FORMAT, "tests": entries}, indent=1) + "\n", encoding="utf-8")


def read_plan(path: Path) -> tuple[PlannedTest, ...]:
    """Return the entries of the plan of a call (the plan).

    Raises:
        RunnerError: If the plan cannot be read, or it is not a plan of PLAN_FORMAT
    """
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except OSError as problem:
        raise RunnerError(f"the plan {path} cannot be read: {problem.strerror}.  Run `loop test` first") from None
    except json.JSONDecodeError as problem:
        raise RunnerError(f"the plan {path} is not JSON: {problem}") from None
    entries = document.get("tests") if isinstance(document, dict) else None
    if not isinstance(document, dict) or document.get("format") != PLAN_FORMAT or not isinstance(entries, list):
        raise RunnerError(f"the plan {path} is not a plan of the format {PLAN_FORMAT}.  Run `loop test` again")
    planned: list[PlannedTest] = []
    for entry in entries:
        fields = entry if isinstance(entry, dict) else {}
        name, kind, reason, shared, skipped, unchanged = (
            fields.get(key) for key in ("name", "kind", "reason", "shared", "skipped", "unchanged"))
        if not (isinstance(name, str) and isinstance(kind, str) and isinstance(reason, str)
                and isinstance(shared, str) and isinstance(skipped, bool) and isinstance(unchanged, bool)):
            raise RunnerError(f"the plan {path} holds an entry that is not a test: {entry!r}")
        planned.append(PlannedTest(name, kind, reason, shared, skipped, unchanged))
    return tuple(planned)


def _run_inherited(command: list[str], environment: dict[str, str] | None = None,
                   descriptors: tuple[int, ...] = ()) -> int:
    """Run a build or a test run with the standard streams of this process, and return its exit code.

    `environment` is the full environment of the command, or None for the environment of this process.  The command
    keeps `descriptors` open, such as the lock of a build directory.  A command that runs longer than the limit
    BUILD_S of assay.core.proc gives the exit code of its end on the signal of the limit.

    Raises:
        RunnerError: If the program cannot start
    """
    try:
        return proc.run(proc.Command(command, timeout_s=proc.BUILD_S, env=environment, stdout=proc.Output.INHERIT,
                                     stderr=proc.Output.INHERIT, descriptors=descriptors)).exit
    except proc.TimedOut as problem:
        check_report.write_line(f"loop test: {problem}", is_error=True)
        return problem.completed.exit if problem.completed is not None else 2
    except proc.CannotStart as problem:
        raise RunnerError(str(problem)) from None


def dropped_tests(selected: Sequence[str], statuses: Mapping[str, ctest_reader.TestStatus]) -> list[str]:
    """Return the selected tests that ctest did not run, in the order of `selected`.

    ctest 4.4.2 under a jobserver can end a run before it starts a test with DEPENDS, when the run also holds a
    disabled test.  It then exits with status 0.  The script counts each such test as a failure, so a dropped test
    cannot give a false pass.  A disabled test has the status DISABLED, and it is not in the result.  O(n) in the
    selected tests.
    """
    return [name for name in selected
            if statuses.get(name, ctest_reader.TestStatus.NOTRUN) == ctest_reader.TestStatus.NOTRUN]


def test_layers(tests: tuple[ctest_reader.TestEntry, ...], names: list[str], jobs: int) -> list[list[str]]:
    """Return the selected tests in layers of the property DEPENDS (the layers).

    The dependencies of a test are the tests of `names` that its DEPENDS names.  A test is wide when it has `jobs`
    dependencies or more.  A test with no dependency is in layer 0.  Each other test is in the highest layer of its
    dependencies, and a wide test is one layer above it.  The tests of a cycle of DEPENDS go into a last layer of their
    own, and ctest then reports the cycle.  Each layer keeps the sequence of `names`.  Complexity: O(P * (n + e)) for
    the longest chain P of DEPENDS, n tests of `names` and e names of DEPENDS between them.
    """
    chosen = set(names)
    depends = {test.name: [name for name in test.words_of(DEPENDS_PROPERTY) if name in chosen and name != test.name]
               for test in tests if test.name in chosen}
    layer_of: dict[str, int] = {}
    pending = list(names)
    while pending:
        ready = [name for name in pending if all(dependency in layer_of for dependency in depends.get(name, ()))]
        if not ready:
            cycle_layer = max(layer_of.values(), default=-1) + 1
            layer_of.update((name, cycle_layer) for name in pending)
            break
        for name in ready:
            dependencies = depends.get(name, [])
            step = 1 if len(dependencies) >= jobs else 0
            layer_of[name] = max((layer_of[dependency] + step for dependency in dependencies), default=0)
        pending = [name for name in pending if name not in layer_of]
    count = max(layer_of.values(), default=-1) + 1
    layers = [[name for name in names if layer_of[name] == index] for index in range(count)]
    return [layer for layer in layers if layer]


def serial_last(tests: tuple[ctest_reader.TestEntry, ...], layers: list[list[str]]) -> list[list[str]]:
    """Move each test with the property RUN_SERIAL to a last layer of its own (the shards).

    The shards of a layer are different ctest runs, and ctest keeps a RUN_SERIAL test apart only from the tests of its
    own run.  The last layer then runs in one ctest run, after each other layer.  Complexity: O(n) for n tests.
    """
    serial = serial_names(tests)
    kept = [[name for name in layer if name not in serial] for layer in layers]
    last = [name for layer in layers for name in layer if name in serial]
    return [layer for layer in [*kept, last] if layer]


def serial_names(tests: tuple[ctest_reader.TestEntry, ...]) -> frozenset[str]:
    """Return each test with the property RUN_SERIAL (the shards)."""
    return frozenset(
        test.name for test in tests if any(word.upper() in TRUE_WORDS for word in test.words_of(SERIAL_PROPERTY)))


def leading_names(tests: tuple[ctest_reader.TestEntry, ...]) -> frozenset[str]:
    """Return each test with the label FIRST_LABEL, and each test that requires its fixture (the first layer)."""
    leading = [test for test in tests if FIRST_LABEL in test.words_of(LABELS_PROPERTY)]
    fixtures = {word for test in leading for word in test.words_of(SETUP_PROPERTY)}
    judges = (test.name for test in tests if fixtures.intersection(test.words_of(REQUIRED_PROPERTY)))
    return frozenset((*(test.name for test in leading), *judges))


def first_layer(tests: tuple[ctest_reader.TestEntry, ...], layers: list[list[str]]) -> list[list[str]]:
    """Move each test with the label FIRST_LABEL, and each test that requires its fixture, to a first layer (the first
    layer).

    The tests of the first layer keep the sequence of the layers.  Complexity: O(n) for n tests.
    """
    first = leading_names(tests)
    lead = [name for layer in layers for name in layer if name in first]
    kept = [[name for name in layer if name not in first] for layer in layers]
    return [layer for layer in [lead, *kept] if layer]


@dataclass(frozen=True)
class Part:
    """Some tests of one layer that start together (the parts): the name of the part, the tests in the sequence of the
    layer, and the positions of the parts that must end before.  `is_beside` marks a part that no later layer needs,
    beside a part that one needs.  `is_alone` marks a layer that stays alone, and `is_after_parse` a part that waits for
    the parse runs (the parse builds)."""

    name: str
    tests: list[str]
    after: frozenset[int]
    is_beside: bool = False
    is_alone: bool = False
    is_after_parse: bool = False


@dataclass(frozen=True)
class ParseRuns:
    """The parse runs of one call (the parse builds): the command of each one.

    `is_elsewhere` tells that a different process parses each parse build now, so the runs only wait for it."""

    commands: list[list[str]]
    is_elsewhere: bool


class ParseFailed(Exception):
    """A unit of a parse build does not parse, so the call stopped its tests (the parse builds)."""


def parse_parts(tests: tuple[ctest_reader.TestEntry, ...], layers: list[list[str]], is_elsewhere: bool) -> list[Part]:
    """Return the parts of the layers in a call with parse runs (the parse builds).

    The test of the parse builds gets a last part of its own.  That part and each layer that stays alone wait for the
    parse runs, and such a layer also waits for that part.  A first layer that stays alone waits for neither, because
    the parse runs wait for it.  A part beside the later layers waits for the parse runs when they parse in this call.
    """
    others = [[name for name in layer if name != PARSE_BUILDS_TEST] for layer in layers]
    parts = layer_parts(tests, [layer for layer in others if layer])
    has_judge = others != layers
    judge = frozenset({len(parts)}) if has_judge else frozenset[int]()
    found = [
        replace(part, after=part.after | judge, is_after_parse=True) if part.is_alone and index > 0
        else replace(part, is_after_parse=part.is_beside and not is_elsewhere)
        for index, part in enumerate(parts)
    ]
    first = frozenset({0}) if parts and parts[0].is_alone else frozenset[int]()
    return [*found, Part("parse", [PARSE_BUILDS_TEST], first, is_after_parse=True)] if has_judge else found


def layer_parts(tests: tuple[ctest_reader.TestEntry, ...], layers: list[list[str]]) -> list[Part]:
    """Divide each layer into the tests that a later layer needs and the tests that go on beside the later layers (the
    parts).

    A part of a layer waits for the needed tests of the layer before it.  The first layer and the layer of the
    RUN_SERIAL tests stay alone: such a layer waits for each part before it, and each part after it waits for it.  The
    needed part comes first in its layer, so its runs get their slots first.  Complexity: O(n + e) for n tests and e
    names of DEPENDS between them.
    """
    chosen = {name for layer in layers for name in layer}
    depends = {test.name: [name for name in test.words_of(DEPENDS_PROPERTY) if name in chosen]
               for test in tests if test.name in chosen}
    alone = serial_names(tests) | leading_names(tests)
    needed: set[str] = set()
    needed_of: list[list[str]] = []
    for layer in reversed(layers):
        needed_of.insert(0, [name for name in layer if name in needed])
        pending = list(layer)
        while pending:
            for dependency in depends.get(pending.pop(), ()):
                if dependency not in needed:
                    needed.add(dependency)
                    pending.append(dependency)
    parts: list[Part] = []
    before: frozenset[int] = frozenset()
    for index, (layer, held) in enumerate(zip(layers, needed_of, strict=True)):
        if not alone.isdisjoint(layer):
            parts.append(Part(str(index), layer, frozenset(range(len(parts))), is_alone=True))
            before = frozenset({len(parts) - 1})
            continue
        is_held = frozenset(held)
        beside = [name for name in layer if name not in is_held]
        waits = before
        if held:
            parts.append(Part(str(index), held, waits))
            before = frozenset({len(parts) - 1})
        if beside:
            parts.append(Part(f"{index}-beside" if held else str(index), beside, waits, is_beside=bool(held)))
    return parts


def test_shards(tests: tuple[ctest_reader.TestEntry, ...], names: list[str], count: int) -> dict[int, list[str]]:
    """Return the tests of one layer in at most `count` shards, by the number of each shard (the shards).

    Each group of tests that DEPENDS connects goes into one shard.  ctest then runs a dependency and its test in the
    same run.  The CRC-32 of the first name of the group in the sequence of `names` gives the shard.  Each shard keeps
    the sequence of `names`, and an empty shard is not in the result.  Complexity: O(n + e) for n tests and e names of
    DEPENDS between them, with path compression.
    """
    chosen = set(names)
    parent = {name: name for name in names}

    def group_of(name: str) -> str:
        """Return the representative of the group of a test, and compress the path to it."""
        while parent[name] != name:
            parent[name] = parent[parent[name]]
            name = parent[name]
        return name

    for test in tests:
        if test.name not in chosen:
            continue
        for dependency in test.words_of(DEPENDS_PROPERTY):
            if dependency in chosen and dependency != test.name:
                parent[group_of(dependency)] = group_of(test.name)
    first: dict[str, str] = {}
    for name in names:
        first.setdefault(group_of(name), name)
    shards: dict[int, list[str]] = {}
    for name in names:
        shards.setdefault(zlib.crc32(first[group_of(name)].encode("utf-8")) % count, []).append(name)
    return dict(sorted(shards.items()))


def shard_directory(build_dir: Path, state_dir: Path, number: int) -> Path:
    """Return the test directory of one shard, in which ctest reads the tests of the build directory (the shards).

    Raises:
        RunnerError: If the test directory cannot be written
    """
    directory = state_dir / SHARD_DIRECTORY / str(number)
    try:
        ctest_reader.mirror_tests(build_dir, directory)
    except ctest_reader.CtestError as problem:
        raise RunnerError(str(problem)) from None
    return directory


def give_slots(client: jobserver.Client, slots: Mapping[int, jobserver.Slot]) -> None:
    """Give each slot that a shard still holds back to the jobserver (the shards)."""
    for slot in list(slots.values()):
        client.give(slot)


def take_slots(client: jobserver.Client, count: int, within_s: float) -> list[jobserver.Slot]:
    """Take at most `count` slots of the jobserver in at most `within_s` seconds (the parts).

    The wait is on the FIFO, so the function has the same chance on a free token as each ctest run that waits for one.

    Raises:
        JobserverError: If the FIFO gives an end of file
    """
    slots: list[jobserver.Slot] = []
    until = time.monotonic() + within_s
    while len(slots) < count:
        slot = client.try_take()
        if slot is not None:
            slots.append(slot)
            continue
        rest_s = until - time.monotonic()
        if rest_s <= 0 or not select.select([client.fileno()], [], [], rest_s)[0]:
            break
    return slots


def has_idle_token(client: jobserver.Client) -> bool:
    """Tell if the FIFO holds a token at each of IDLE_LOOKS looks, so no ctest run has a test that waits (the parts)."""
    for look in range(IDLE_LOOKS):
        if look:
            time.sleep(SHARD_POLL_S)
        if not select.select([client.fileno()], [], [], 0)[0]:
            return False
    return True


def shard_exit(item: proc.Running, within_s: float) -> int | None:
    """Poll one ctest run for `within_s` seconds, and return its exit code when it ended, else None (the shards).

    A run that ends on its time limit gives the exit code of that end.
    """
    try:
        completed = item.poll(within_s)
    except proc.TimedOut as problem:
        check_report.write_line(f"loop test: {problem}", is_error=True)
        return problem.completed.exit if problem.completed is not None else 2
    return None if completed is None else completed.exit


def run_shards(commands: list[list[str]], jobs: int, after: Sequence[frozenset[int]] = (),
               beside: frozenset[int] = frozenset(), parses: frozenset[int] = frozenset()) -> list[int]:
    """Run some ctest runs at the same time with one jobserver, and return the exit code of each (the shards).

    A run holds one slot of the jobserver that MAKEFLAGS names, and it gives the slot back at its end.  The first
    slot is the implicit slot of this process, and each other slot is a token.  With no such jobserver, the script
    makes one of `jobs` jobs for the runs.  An exception in a wait stops each other run.

    `after` gives the runs that must end before each run (the parts).  `parses` holds the parse runs (the parse
    builds).  When one of them fails, the function stops each other run, and it lets each parse run end.
    `beside` holds the runs that no other run needs, and each other run is a needed run.  The needed runs that are
    ready take their slots together for at most GATHER_S, and then each one with a slot starts.  A needed run with no
    slot waits on the FIFO as each ctest run does.  When a run ends that a later needed run waits for, the function
    keeps the slot for the later run.  A run of `beside` starts when no needed run goes on, or when a token stays idle
    (has_idle_token()) and HEAD_S passed since the last start of a needed run.  So a needed run never waits for a run
    of `beside`.  With a farm, it takes the first free token after HEAD_S, because the lease then grows.
    Complexity: each turn of the loop polls each run that goes on, and a part has at most SHARDS runs.

    Raises:
        RunnerError: If a program cannot start, or the jobserver cannot be used
        ParseFailed: If a parse run fails
    """
    waits = tuple(after) or (frozenset[int](),) * len(commands)
    has_farm = bool(os.environ.get(cost_meter.FARM_ENV))
    running: dict[int, proc.Running] = {}
    codes: dict[int, int] = {}
    try:
        with contextlib.ExitStack() as stack:
            environment = proc.environment()
            path = jobserver.client_path(environment)
            if path is None:
                server = stack.enter_context(jobserver.serving(jobs))
                path = server.path
                environment = {**environment, jobserver.VARIABLE: server.makeflags}
            client = stack.enter_context(jobserver.connected(path))
            slots: dict[int, jobserver.Slot] = {}
            stack.callback(give_slots, client, slots)
            kept: list[jobserver.Slot] = []
            stack.callback(lambda: give_slots(client, dict(enumerate(kept))))
            waiting = list(range(len(commands)))
            gathered: set[int] = set()
            needed_until = 0.0
            has_failed = False

            def start(given: Mapping[int, jobserver.Slot]) -> None:
                """Start each run that has a slot."""
                slots.update(given)
                for index in given:
                    waiting.remove(index)
                    running[index] = proc.start(proc.Command(
                        commands[index], timeout_s=proc.BUILD_S, env=environment, stdout=proc.Output.INHERIT,
                        stderr=proc.Output.INHERIT))

            while waiting or running:
                ready = [index for index in waiting if waits[index] <= codes.keys()]
                needed = [index for index in ready if index not in beside]
                handed, rest = needed[:len(kept)], needed[len(kept):]
                start({index: kept.pop() for index in handed})
                if rest:
                    within_s = SHARD_POLL_S if gathered.issuperset(rest) else GATHER_S
                    gathered.update(rest)
                    start(dict(zip(rest, take_slots(client, min(len(rest), jobs), within_s), strict=False)))
                if needed:
                    needed_until = time.monotonic() + HEAD_S
                elif ready and (running.keys() <= beside
                                or (time.monotonic() > needed_until and (has_farm or has_idle_token(client)))):
                    within_s = SHARD_POLL_S if has_farm else 0.0
                    start(dict(zip(ready, take_slots(client, min(len(ready), jobs), within_s), strict=False)))
                for index, item in list(running.items()):
                    code = shard_exit(item, SHARD_LOOK_S if rest else SHARD_POLL_S) if index in running else None
                    if code is None:
                        continue
                    codes[index] = code
                    del running[index]
                    slot = slots.pop(index)
                    if len(kept) < sum(index in waits[later] for later in waiting if later not in beside):
                        kept.append(slot)
                    else:
                        client.give(slot)
                    if code != 0 and index in parses:
                        has_failed = True
                        waiting = [later for later in waiting if later in parses]
                        for other in running.keys() - parses:
                            running.pop(other).stop()
                            client.give(slots.pop(other))
            if has_failed:
                raise ParseFailed
            return [codes[index] for index in range(len(commands))]
    except jobserver.JobserverError as problem:
        raise RunnerError(str(problem)) from None
    except proc.CannotStart as problem:
        raise RunnerError(str(problem)) from None
    finally:
        for item in running.values():
            item.stop()


def run_tests(build_dir: Path, layers: list[list[str]], state_dir: Path, jobs: int, ctest_arguments: list[str],
              tests: tuple[ctest_reader.TestEntry, ...] = (), shard_count: int = SHARDS,
              parse: ParseRuns | None = None,
              ahead: list[str] | None = None) -> tuple[int, dict[str, ctest_reader.TestStatus]]:
    """Run the parts of the layers of the selected tests (the parts), each in shards (the shards).

    The runs of `parse` go on beside the parts, and parse_parts() tells the parts that wait for them.  `ahead` is a
    command that ends when no other process compiles the fixtures, and each part with a fixture waits for it (the
    parts).

    A part of two tests or more for each shard runs as `shard_count` ctest runs at the same time, or fewer.  A smaller
    part and a part beside the later layers run in one ctest run.  The one run of the last part has the build directory
    as its test directory, and each other run has a directory of its own, because parts run beside each other.  `tests`
    gives the DEPENDS of the tests.  Return the first exit code of a run that is not 0, or 0, and the status of each
    test of the merged JUnit report.  A run that gives no report makes the exit code 2 when it was 0.  With no report at
    all, the statuses are empty.

    Raises:
        RunnerError: As run_shards()
        ParseFailed: If a run of `parse` fails
    """
    report = state_dir / "junit.xml"
    for stale in (*sorted(state_dir.glob("run*.txt")), *sorted(state_dir.glob("junit*.xml"))):
        stale.unlink()
    ctest = build_program(build_dir, "ctest")
    status = 0
    written: list[Path] = []
    commands: list[list[str]] = []
    run_reports: list[Path] = []
    runs_of: list[range] = []
    parts = layer_parts(tests, layers) if parse is None else parse_parts(tests, layers, parse.is_elsewhere)
    for position, part in enumerate(parts):
        is_sharded = len(part.tests) >= 2 * shard_count and not part.is_beside
        shards = test_shards(tests, part.tests, shard_count) if is_sharded else {0: part.tests}
        runs_of.append(range(len(commands), len(commands) + len(shards)))
        for number, shard_names in shards.items():
            suffix = part.name if len(shards) == 1 else f"{part.name}-{number}"
            selection, run_report = state_dir / f"run-{suffix}.txt", state_dir / f"junit-{suffix}.xml"
            write_list(selection, shard_names)
            is_last = position == len(parts) - 1 and len(shards) == 1
            test_dir = build_dir if is_last else shard_directory(build_dir, state_dir, position * shard_count + number)
            commands.append([ctest, "--test-dir", str(test_dir), "--tests-from-file", str(selection),
                             "--fixture-exclude-setup", guard_inputs.TREE_FIXTURE, "--output-junit", str(run_report),
                             f"-j{jobs * shard_count if part.is_beside else jobs}", *ctest_arguments])
            run_reports.append(run_report)
        if len(parts) > 1 or len(shards) > 1:
            waited = " and ".join([*(f"layer {parts[earlier].name}" for earlier in sorted(part.after)),
                                   *(["the parse runs"] if part.is_after_parse else [])])
            check_report.write_line(f"loop test: the {len(part.tests)} tests of layer {part.name} run in {len(shards)} "
                                    f"ctest runs{f', after {waited}' if waited else ''}.")
    count = len(commands)
    commands += parse.commands if parse is not None else []
    parses = frozenset(range(count, len(commands)))
    after = [frozenset(run for earlier in part.after for run in runs_of[earlier])
             | (parses if part.is_after_parse else frozenset())
             for part, runs in zip(parts, runs_of, strict=True) for _ in runs]
    after += [frozenset(runs_of[0]) if parts and parts[0].is_alone else frozenset()] * len(parses)
    beside = frozenset(run for part, runs in zip(parts, runs_of, strict=True) if part.is_beside for run in runs)
    if ahead is not None:
        fixtures = {test.name for test in tests if is_fixture(test.command)}
        waiting = {run for part, runs in zip(parts, runs_of, strict=True) if not fixtures.isdisjoint(part.tests)
                   for run in runs}
        after = [runs | {len(commands)} if run in waiting else runs for run, runs in enumerate(after)] + [frozenset()]
        commands.append(ahead)
        check_report.write_line("loop test: the tests of the fixtures wait for the process that compiles the fixtures "
                                "ahead, and the other tests do not")
    if len(commands) == 1 and not parses:
        codes = [_run_inherited(commands[0])]
    else:
        codes = run_shards(commands, jobs, after, beside, parses)
    for run_report, run_status in zip(run_reports, codes[:count], strict=True):
        status = status or run_status
        if run_report.is_file():
            written.append(run_report)
        else:
            check_report.write_line(f"loop test: the ctest run of {run_report.stem} gave no JUnit report (exit "
                                    f"code {run_status}).")
            status = status or 2
    if not written:
        return (status or 2), {}
    try:
        if len(written) == 1:
            os.replace(written[0], report)
        else:
            ctest_reader.merge_reports(written, report)
        return status, ctest_reader.results(report)
    except (OSError, ctest_reader.CtestError) as problem:
        check_report.write_line(f"loop test: {problem}")
        return (status or 2), {}
    finally:
        for run_report in written:
            run_report.unlink(missing_ok=True)


def _build_command(cmake_program: str, build_dir: Path, jobs: int,
                   environment: Mapping[str, str]) -> tuple[list[str], dict[str, str]]:
    """Return the words and the environment of the build of a build directory (the jobserver).

    With no FIFO jobserver, the build gets -j with `jobs`, and the environment unchanged.  With a FIFO jobserver, the
    build gets no -j, and an environment with no BUILD_PARALLEL_VARIABLE.  Ninja then takes its jobs from the jobserver.
    """
    if jobserver.client_path(environment) is None:
        return [cmake_program, "--build", str(build_dir), f"-j{jobs}"], dict(environment)
    kept = {name: value for name, value in environment.items() if name != BUILD_PARALLEL_VARIABLE}
    return [cmake_program, "--build", str(build_dir)], kept


def build(build_dir: Path, jobs: int) -> int:
    """Build the tree with the cmake of the build directory, and return the exit code of the build (the jobserver).

    The build holds the lock of the build directory (the lock of a build directory of assay.loop.heavy), so a
    different build of it waits.

    Raises:
        RunnerError: If the program cannot start, or the lock file cannot be written
    """
    words, environment = _build_command(build_program(build_dir, "cmake"), build_dir, jobs, proc.environment())
    try:
        with heavy.build_lock([build_dir]) as lock:
            if lock is None:
                return 2
            return _run_inherited(words, {**environment, **lock.variables}, lock.descriptors)
    except OSError as error:
        raise RunnerError(f"the lock of the build directory {build_dir} fails: {error}") from None


def preset_of(build_dir: Path) -> str:
    """Return the name of the preset of the tree of a build directory that names it, or "" when none does.

    Raises:
        cmake.CmakeError: If the presets of the tree do not read
    """
    root = heavy.presets_root(build_dir)
    if root is None:
        return ""
    configure = [preset for found in cmake.presets(root) for preset in found.configure]
    names = (preset.name for preset in configure
             if cmake.build_directory(root, preset.name, configure).resolve() == build_dir)
    return next(names, "")


def takes_build_only(build_dir: Path, options: argparse.Namespace) -> bool:
    """Tell if a call runs only the tests that need its build (the one run of a test).

    It is true with --build-only, and for the build of a preset other than DEFAULT_PRESET when the call names no tests
    with --all, --only or --labels.  Presets that do not read give False, and the configure then reports them.
    """
    if options.build_only:
        return True
    if options.all or options.only is not None or options.labels is not None:
        return False
    try:
        return preset_of(build_dir) not in ("", DEFAULT_PRESET)
    except cmake.CmakeError:
        return False


def configure_preset(build_dir: Path) -> None:
    """Configure a build directory with no CMake cache by the preset of its tree that names it (the hosts).

    A directory that no preset names stays as it is, and the caller then reports it.

    Raises:
        RunnerError: If the configure fails
    """
    root = heavy.presets_root(build_dir)
    if (build_dir / heavy.CACHE_FILE).is_file() or root is None:
        return
    try:
        name = preset_of(build_dir)
        if not name:
            return
        program = cmake_pin.pinned_program("cmake")
    except (cmake.CmakeError, cmake_pin.PinError) as problem:
        raise RunnerError(f"{build_dir} has no configure: {problem}") from None
    check_report.write_line(f"loop test: {build_dir} has no configure, so the call configures the preset {name}")
    try:
        status = proc.run(proc.Command([program, "--preset", name], timeout_s=proc.BUILD_S, cwd=root,
                                       stdout=proc.Output.INHERIT, stderr=proc.Output.INHERIT)).exit
    except proc.ToolFailed as problem:
        raise RunnerError(str(problem)) from None
    if status != 0:
        raise RunnerError(f"the configure of the preset {name} gives exit code {status}")


def needs_parse_builds(source_root: Path) -> bool:
    """Tell if the change of the tree makes the parse builds necessary (the change of an arm of assay.loop.syntax).

    A change that the script cannot read makes no parse build necessary for this choice, because the choice selects
    only one line of advice (the parse builds).
    """
    from assay.loop import syntax

    try:
        return syntax.needs_parse_builds(source_root)
    except syntax.ParseError as problem:
        check_report.write_line(f"loop test: {problem}")
        return False


def parse_runs(source_root: Path, jobs: int) -> ParseRuns | None:
    """Return a run of `loop syntax` for each configured parse build of the tree, or None with none (the parse builds).

    Complexity: one look at the lock of each configured parse build, and one read of the change when a parse build is
    not configured.
    """
    from assay.core import configuration as build_config
    from assay.loop import syntax

    commands: list[list[str]] = []
    is_elsewhere = True
    advised: bool | None = None
    for preset in syntax.PARSE_PRESETS:
        try:
            parse_build = syntax.build_directory(source_root, preset)
        except syntax.ParseError as problem:
            check_report.write_line(f"loop test: {problem}")
            continue
        if not build_config.is_parse_build(parse_build):
            advised = needs_parse_builds(source_root) if advised is None else advised
            if advised:
                check_report.write_line(
                    f"loop test: the change holds an arm or a part, and the parse build {parse_build} is not "
                    f"configured.  Configure it with `cmake --preset {preset}`"
                )
            continue
        check_report.write_line(f"loop test: the script parses the parse build {parse_build}")
        is_elsewhere = is_elsewhere and syntax.is_locked(parse_build)
        commands.append([sys.executable, str(LOOP), "syntax", str(parse_build), "-j", str(jobs), "--root",
                         str(source_root)])
    return ParseRuns(commands, is_elsewhere) if commands else None


def leaves_parse_builds(decisions: list[Decision]) -> bool:
    """Tell if --only or --labels leaves out the test that judges the parse builds (the parse builds)."""
    return any(decision.test.name == PARSE_BUILDS_TEST and decision.kind in LEFT_OUT_KINDS for decision in decisions)


def leave_parse_builds(decisions: list[Decision]) -> None:
    """Skip the test that judges the parse builds, because the caller judges them (the parse builds)."""
    for decision in decisions:
        if decision.test.name == PARSE_BUILDS_TEST:
            decision.reason = REASON_PARSE_APART
            decision.is_skipped = True


def update_state(state: dict[str, object], planner: Planner, decisions: list[Decision],
                 statuses: dict[str, ctest_reader.TestStatus], tests: tuple[ctest_reader.TestEntry, ...]) -> None:
    """Record the result of each run of a test of FINGERPRINTED, in the state and in the shared store.

    A run with the status 0 and with unchanged inputs gives the fingerprint to the state and the entry to the store.
    A failure gives the fingerprint to the failures of the state, and it removes the entry of the store (the record,
    the shared store).  A test of a kind of LEFT_OUT_KINDS keeps its record, and the state keeps the scans that this
    call did not read.
    """
    passed, failed = state["passed"], state["failed"]
    assert isinstance(passed, dict) and isinstance(failed, dict)
    holes = kept_holes(state)
    state["holes"] = holes
    names = {test.name for test in tests}
    for part in (passed, failed, holes):
        for name in [name for name in part if name not in names]:
            del part[name]
    planner.forget()
    is_partial = any(decision.kind in LEFT_OUT_KINDS for decision in decisions)
    planner.classify_ahead([decision.test for decision in decisions
                            if decision.kind not in LEFT_OUT_KINDS and not decision.is_skipped
                            and (decision.kind in FINGERPRINTED or decision.static)])
    for decision in decisions:
        name = decision.test.name
        if decision.kind in LEFT_OUT_KINDS:
            continue
        if decision.kind not in FINGERPRINTED and not decision.static:
            passed.pop(name, None)
            failed.pop(name, None)
            continue
        if decision.is_skipped:
            continue
        after = planner.decision_of(decision.test)
        # The run can give a new read set.  The script then compares the inputs with no read set.  It compares the
        # read set with the signatures at the end of the run (the read set).
        is_same = (
            after.kind in FINGERPRINTED
            and after.static == decision.static
            and after.is_current
        )
        status = statuses.get(name)
        if status == ctest_reader.TestStatus.RUN and is_same:
            passed[name] = after.fingerprint
            failed.pop(name, None)
            holes.pop(name, None)
            planner.store.put(after.shared, record_digest(planner.trees.build_root, name))
        elif status == ctest_reader.TestStatus.FAIL and decision.kind in FINGERPRINTED:
            passed.pop(name, None)
            failed[name] = decision.fingerprint
            if decision.is_unchanged:
                holes[name] = decision.fingerprint
            else:
                holes.pop(name, None)
            planner.store.remove(decision.shared)
        else:
            passed.pop(name, None)
    earlier = state["scans"] if is_partial and isinstance(state["scans"], dict) else {}
    state["scans"] = {**earlier, **planner.used_scans}


def save_history(recorder: loop_history.Recorder, build_dir: Path) -> None:
    """Append the line of this call to the loop history, and print the times of the call in one line."""
    problem = recorder.save()
    if problem:
        print(f"loop test: the loop history has a problem: {problem}")
    parts = []
    for name, part in (("build", recorder.line.get("build")), ("tests", recorder.line.get("tests"))):
        if isinstance(part, dict) and "wall_s" in part:
            path = f", critical path {part['critical_path_s']} s" if "critical_path_s" in part else ""
            parts.append(f"{name} {part['wall_s']:.1f} s with {part['cpu_s']:.0f} s CPU{path}")
    if parts:
        print(f"loop test: {'; '.join(parts)}.  `loop history {build_dir}` prints the history.")


def keep_run(build_dir: Path, started_ns: int, status: int) -> None:
    """Keep the measurements of this call in a file of assay.loop.runs.  A failure changes nothing for the caller.

    A call with a private slot pool is a planted one of a self-test, so it keeps none (the pool of assay.loop.heavy).
    """
    from assay.loop import runs

    if heavy.POOL_VARIABLE in os.environ:
        return
    lines = loop_history.read_lines(build_dir)
    try:
        rows = runs.rows_since(build_dir, started_ns)
        path = runs.write_run(Path(read_trees(build_dir).source_root), build_dir, status, lines[-1] if lines else {}, rows)
    except (OSError, RunnerError) as problem:
        check_report.write_line(f"loop test: the measurements of the call are not kept: {problem}")
        return
    if path is not None:
        check_report.write_line(f"loop test: {path} keeps the {len(rows)} measurements of this call")


def unsettled_fixtures(build_dir: Path, source_root: Path,
                       tests: tuple[ctest_reader.TestEntry, ...]) -> frozenset[str]:
    """Return each fixture that --only must run, because the census check refuses its record (the tests that read the
    build).

    A census that cannot be read gives each fixture of the build.  Complexity: the cost of unsettled_fixtures() of
    assay.guard.engines.plugin.fixtures.
    """
    from assay.guard.engines.plugin import fixtures as plugin_fixtures
    from assay.guard.engines.plugin import runner as plugin_runner

    try:
        return plugin_fixtures.unsettled_fixtures(build_dir, source_root)
    except plugin_runner.BuildError as problem:
        check_report.write_line(f"loop test: the census of the fixtures cannot be read: {problem}.  Each fixture runs.")
        return frozenset(test.name for test in tests if is_fixture(test.command))


def run(build_dir: Path, jobs: int, should_build: bool, run_all: bool, plan_only: bool,
        ctest_arguments: list[str], only: frozenset[str] | None = None, is_build_only: bool = False,
        labels: re.Pattern[str] | None = None, is_own_only: bool = False, is_parse_apart: bool = False) -> int:
    """Build, decide, run and record.  Return the exit code of the script.

    With `is_parse_apart`, the caller judges the parse builds, and the call leaves them out (the parse builds).
    With `is_own_only`, only a pass of this build directory skips a test (the shared store).
    With `only`, the script selects only the tests that it names.  With `labels`, it selects only the tests with a
    label that the pattern matches in full.  With `is_build_only`, it skips each test of the
    kind KIND_GUARD (the tests that read the build) and each test that configuration default runs (the one run of a
    test).  It then parses no parse build, and it removes the records of the fixtures of the build, so the build has no
    fixture run (assay.guard.engines.plugin.fixtures).
    """
    if should_build and not plan_only:
        configure_preset(build_dir)
    if not build_dir.is_dir():
        raise RunnerError(f"{build_dir} is not a directory.  Give the path of a configured build directory.")
    trees = read_trees(build_dir)
    state_dir = build_dir / STATE_DIRECTORY
    state_dir.mkdir(exist_ok=True)
    with open(state_dir / "lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        recorder = loop_history.Recorder(build_dir, Path(trees.source_root), jobs)
        state_path = state_dir / "state.json"
        state, note = load_state(state_path, trees)
        memo_path = state_dir / plan_memo.MEMO_FILE
        planner = Planner(trees, state, ResultStore(), plan_memo.read_file(memo_path))
        parse: ParseRuns | None = None
        if should_build and not plan_only:
            warmer = threading.Thread(target=planner.warm, name="loop-test-warm", daemon=True)
            warmer.start()
            with recorder.start_build():
                status = build(build_dir, jobs)
            recorder.finish_build(status)
            if status != 0:
                print(f"loop test: the build failed with exit code {status}.  No test ran.")
                save_history(recorder, build_dir)
                return 1
            warmer.join()
            # The warm start read the facts beside the build, and the build and a person can change them.
            planner.forget()
        elif not should_build:
            print("loop test: --no-build: the script does not make sure that each executable is current.")
        if note:
            print(f"loop test: {note}")
        if not plan_only:
            farm.announce_build(str(build_dir))
        tests = plan_memo.kept_tests(build_dir, state_dir / plan_memo.TESTS_FILE, build_program(build_dir, "ctest"),
                                     planner.digests, lambda: list_tests(build_dir))
        planner.memo.retain({test.name for test in tests})
        if is_build_only:
            shutil.rmtree(build_dir / cost_record.FIXTURE_DIRECTORY, ignore_errors=True)
        unsettled = unsettled_fixtures(build_dir, Path(trees.source_root), tests) if only is not None else frozenset()
        planner.read_ahead(tuple(test for test in tests
                                 if (only is None or test.name in only) and is_labeled(test, labels)))
        decisions = planner.decide(tests, run_all, only, is_build_only, unsettled, labels, is_own_only)
        # A call that stops in its tests leaves the memo too.
        plan_memo.write_file(memo_path, planner.memo_document())
        if is_parse_apart:
            leave_parse_builds(decisions)
        elif should_build and not plan_only and not is_build_only and not leaves_parse_builds(decisions):
            parse = parse_runs(Path(trees.source_root), jobs)
        unnamed = sum(decision.kind == KIND_UNNAMED for decision in decisions)
        unlabeled = sum(decision.kind == KIND_UNLABELED for decision in decisions)
        build_free = sum(decision.reason == REASON_BUILD_FREE for decision in decisions)
        skipped = [decision.test.name for decision in decisions if decision.is_skipped]
        selected = [decision.test.name for decision in decisions if not decision.is_skipped]
        write_list(state_dir / "skipped.txt", skipped)
        write_plan(state_dir / PLAN_FILE, decisions)
        print_plan(decisions, build_dir)
        layers = first_layer(tests, serial_last(tests, test_layers(tests, selected, jobs)))
        if len(layers) > 1:
            check_report.write_line(f"loop test: {len(layers)} layers, with "
                                    f"{', '.join(str(len(layer)) for layer in layers)} tests.  A layer waits for the "
                                    f"tests that it needs in the layer before it.")
        if plan_only:
            return 0
        status, statuses = 0, {}
        try:
            if selected:
                from assay.loop.fixture import ahead

                waits = ahead.wait_command(build_dir) if ahead.is_running(build_dir) else None
                with recorder.test_timer:
                    status, statuses = run_tests(build_dir, layers, state_dir, jobs, ctest_arguments, tests,
                                                 parse=parse, ahead=waits)
            elif parse is not None:
                run_shards(parse.commands, jobs, parses=frozenset(range(len(parse.commands))))
        except ParseFailed:
            check_report.write_line("loop test: a unit of a parse build does not parse (the lines of `loop syntax` "
                                    "above).  The script stopped the tests, and it records no pass.")
            recorder.finish_tests(1, {"selected": len(selected), "skipped": len(skipped)})
            save_history(recorder, build_dir)
            return 1
        if selected and not statuses:
            print(f"loop test: ctest gave no JUnit report (exit code {status}).  The script records no pass.")
            recorder.finish_tests(status or 2, {"selected": len(selected), "skipped": len(skipped)})
            save_history(recorder, build_dir)
            return 2
        update_state(state, planner, decisions, statuses, tests)
        save_state(state_path, state)
        plan_memo.write_file(memo_path, planner.memo_document())
        planner.store.hold_bound()
        rows_cache = cache.cache_root(cost_meter.ROWS_CACHE)
        if rows_cache is not None:
            cache.hold_bound(rows_cache, cache.LIMITS[cost_meter.ROWS_CACHE])
        counts = Counter(statuses.get(name, ctest_reader.TestStatus.NOTRUN) for name in selected)
        passed, failed = counts[ctest_reader.TestStatus.RUN], counts[ctest_reader.TestStatus.FAIL]
        skip_code = counts[ctest_reader.TestStatus.SKIPPED]
        not_run = counts[ctest_reader.TestStatus.NOTRUN] + counts[ctest_reader.TestStatus.DISABLED]
        recorder.finish_tests(status, {"selected": len(selected), "passed": passed, "failed": failed,
                                       "skip_code": skip_code, "not_run": not_run, "skipped": len(skipped)})
        print(f"loop test: {len(selected)} tests selected: {passed} passed, {failed} failed, {skip_code} gave their "
              f"skip code, {not_run} did not run.")
        if unnamed:
            check_report.write_line(f"loop test: {unnamed} tests skipped, because --only does not name them.")
        if unlabeled:
            check_report.write_line(f"loop test: {unlabeled} tests skipped, because {REASON_UNLABELED}.")
        if build_free:
            check_report.write_line(f"loop test: {build_free} tests skipped, because {REASON_BUILD_FREE}.")
        print(f"loop test: {len(skipped) - unnamed - unlabeled - build_free} tests skipped, because {REASON_SKIPPED} "
              f"({state_dir / 'skipped.txt'}).  The script reports no skipped test as passed.")
        if status != 0 and failed == 0 and counts[ctest_reader.TestStatus.NOTRUN] == 0:
            print(f"loop test: ctest exited with status {status} after its tests, and no test failed: read its "
                  f"lines above.")
        dropped = dropped_tests(selected, statuses)
        if dropped and status == 0 and failed == 0:
            check_report.write_line(f"loop test: ctest exited with status 0, but it did not run {len(dropped)} "
                                    f"selected tests: {' '.join(dropped[:DROPPED_SHOWN])}.  The script counts "
                                    f"this run as a failure.", is_error=True)
        save_history(recorder, build_dir)
        return 0 if status == 0 and failed == 0 and not dropped else 1


# ── Self-test ──────────────────────────────────────────────────────────────


def synthetic_elf(allocated: bytes, other: bytes = b"", executable: bytes = b"") -> bytes:
    """Return an ELF64 file with one allocated data section, one code section and one section that is not allocated.

    The file is not a program.  The scan reads only its section headers.
    """
    return elf_file.make_file([elf_file.Planted(".data", allocated, flags=elf_file.SHF_ALLOC),
                               elf_file.Planted(".text", executable,
                                                flags=elf_file.SHF_ALLOC | elf_file.SHF_EXECINSTR),
                               elf_file.Planted(".comment", other)])


class SelfTest:
    """A fake source tree and build tree, with a CTestTestfile.cmake written by hand."""

    def __init__(self, root: Path, ctest: str) -> None:
        """Make the trees under `root`.  The cache of the fake build tree names `ctest`."""
        self.source_dir = root / "src"
        self.build_dir = self.source_dir / "build"
        (self.build_dir / "bin").mkdir(parents=True)
        (self.build_dir / "data").mkdir()
        (self.build_dir / "lib").mkdir()
        (self.source_dir / "data").mkdir()
        (self.source_dir / "test").mkdir()
        # A stand-in for cmake.  It writes its words and its value of BUILD_PARALLEL_VARIABLE, and builds nothing.
        self.cmake = root / "tools" / "cmake"
        self.cmake.parent.mkdir()
        self.cmake.write_text(f'#!/bin/sh\nprintf "%s\\n" "$@" > "${{0%/*}}/argv.txt"\n'
                              f'printf "%s\\n" "${{{BUILD_PARALLEL_VARIABLE}-unset}}" > "${{0%/*}}/level.txt"\n')
        self.cmake.chmod(0o755)
        cmake.cache_file(self.build_dir).write_text("")
        cmake.plant(self.build_dir, cache={"CMAKE_HOME_DIRECTORY": str(self.source_dir), "CMAKE_CTEST_COMMAND": ctest,
                                           "CMAKE_COMMAND": str(self.cmake)})
        self.golden = self.source_dir / "data" / "golden.csv"
        self.golden.write_text("1,2\n")
        self.library = self.build_dir / "lib" / "libnamed.so"
        self.library.write_bytes(b"library one")
        true_program, false_program = shutil.which("true"), shutil.which("false")
        if (true_program is None or false_program is None or not elf_file.is_elf(true_program)
                or not elf_file.is_elf(false_program)):
            raise RunnerError("the self-test needs `true` and `false` as ELF programs in PATH")
        for name in ("ok", "ok_named", "ok_source_dir", "ok_fixtures", "ok_environment", "ok_diagnostic",
                     "ok_launched"):
            shutil.copyfile(true_program, self.build_dir / "bin" / name)
            (self.build_dir / "bin" / name).chmod(0o755)
        # The registry in utils/ is one of the files that the launched test reads.
        self.launcher = plant_launcher(self.source_dir)
        (self.source_dir / "utils" / "ledgers").mkdir()
        self.registry = self.source_dir / "utils" / "registry.txt"
        self.plant_registry(10)
        shutil.copyfile(false_program, self.build_dir / "bin" / "bad")
        (self.build_dir / "bin" / "bad").chmod(0o755)
        build_text, source_text = str(self.build_dir).encode(), str(self.source_dir).encode()
        (self.build_dir / "data" / "named.elf").write_bytes(synthetic_elf(
            allocated=b"\0" + source_text + b"/data/golden.csv\0" + build_text + b"/lib\0",
            other=b"\0" + source_text + b"/data/not_read_from_debug_info.csv\0",
            executable=b"\0" + source_text + b"/data/not_read_from_code.csv\0"))
        (self.build_dir / "data" / "source_dir.elf").write_bytes(synthetic_elf(
            allocated=b"\0" + source_text + b"/data\0"))
        (self.build_dir / "data" / "diagnostic.elf").write_bytes(synthetic_elf(
            allocated=b"\0" + source_text + b"/test/test_example.cpp\0"))
        self.extra_argument = ""
        self.write_tests()

    def plant_registry(self, limit: float) -> None:
        """Write the registry of the fake source tree, with the measured rule step-memory and a limit of the kind test."""
        limits = {"compile": 4, "link": 1, "test": limit}
        self.registry.write_text(rule_registry.planted([rule_registry.measured_rule("step-memory", limits, "GB")]))

    def write_tests(self) -> None:
        """Write the CTestTestfile.cmake of the fake build tree.

        The disabled test has DEPENDS on census_reader.  ctest 4.4.2 with a jobserver can end a run before it starts
        a test whose dependencies ended, when the run also holds a disabled test.  On 2026-11-13 it ended 15 of 1600
        runs of this tree in that way, and none of 1600 runs with this DEPENDS.  A layer then holds the disabled test
        with census_reader.
        """
        bin_dir, data = self.build_dir / "bin", self.build_dir / "data"
        lines = [
            f'add_test([=[exe_ok]=] "{bin_dir}/ok"{self.extra_argument})',
            f'add_test([=[exe_named]=] "{bin_dir}/ok_named" "{data}/named.elf")',
            f'add_test([=[exe_source_dir]=] "{bin_dir}/ok_source_dir" "{data}/source_dir.elf")',
            f'add_test([=[exe_diagnostic]=] "{bin_dir}/ok_diagnostic" "{data}/diagnostic.elf")',
            f'add_test([=[exe_bad]=] "{bin_dir}/bad")',
            f'add_test([=[exe_fixtures]=] "{bin_dir}/ok_fixtures")',
            f'set_tests_properties([=[exe_fixtures]=] PROPERTIES FIXTURES_REQUIRED "trees")',
            f'add_test([=[setup_trees]=] "{shutil.which("true")}")',
            f'set_tests_properties([=[setup_trees]=] PROPERTIES FIXTURES_SETUP "trees")',
            f'add_test([=[exe_environment]=] "{bin_dir}/ok_environment")',
            f'set_tests_properties([=[exe_environment]=] PROPERTIES ENVIRONMENT "GOLDEN={self.golden}")',
            f'add_test([=[script_guard]=] "{shutil.which("true")}" "{self.source_dir}/test/check.py")',
            (f'add_test([=[neg_fixture]=] "{shutil.which("true")}" "{self.source_dir}/utils/bin/{LOOP_MASTER}" '
             f'"{FIXTURE_SUBCOMMAND}")'),
            f'add_test([=[census_reader]=] "{shutil.which("true")}" "{self.source_dir}/test/census.py")',
            f'set_tests_properties([=[census_reader]=] PROPERTIES {DEPENDS_PROPERTY} "neg_fixture;script_guard")',
            f'add_test([=[disabled_test]=] "{bin_dir}/ok")',
            f'set_tests_properties([=[disabled_test]=] PROPERTIES DISABLED TRUE {DEPENDS_PROPERTY} "census_reader")',
            f'add_test([=[skip_code_test]=] "{sys.executable}" "-S" "-c" "raise SystemExit(77)")',
            "set_tests_properties([=[skip_code_test]=] PROPERTIES SKIP_RETURN_CODE 77)",
            (f'add_test([=[exe_launched]=] "{sys.executable}" "-S" "{self.launcher}" "{LAUNCHER_SUBCOMMAND}" '
             f'"--build-dir" "{self.build_dir}" "{bin_dir}/ok_launched")'),
            (f'add_test([=[script_launched]=] "{sys.executable}" "-S" "{self.launcher}" "{LAUNCHER_SUBCOMMAND}" '
             f'"--build-dir" "{self.build_dir}" "--name" "script_launched" "{shutil.which("true")}" '
             f'"{self.source_dir}/test/check.py")'),
        ]
        (self.build_dir / "CTestTestfile.cmake").write_text("\n".join(lines) + "\n")

    def call(self, *extra: str, path: str | None = None, variables: tuple[tuple[str, str], ...] = (),
             should_build: bool = False) -> tuple[int, str]:
        """Run the script on the fake build tree, and return its exit code and output (call_script())."""
        return call_script(self.build_dir, *extra, path=path, variables=variables, should_build=should_build)

    def build_words(self) -> tuple[list[str], str]:
        """Return the words that the stand-in cmake got at its last call, and its value of BUILD_PARALLEL_VARIABLE."""
        return (self.cmake.with_name("argv.txt").read_text().splitlines(),
                self.cmake.with_name("level.txt").read_text().strip())

    def skipped(self) -> list[str]:
        """Return the names in skipped.txt."""
        return skipped_tests(self.build_dir)


def plant_launcher(source_dir: Path) -> Path:
    """Write a stand-in for the master loop of a fake tree, and return its path.

    Its subcommand test-step drops its own arguments and runs the test.
    """
    launcher = source_dir / "utils" / "bin" / LOOP_MASTER
    launcher.parent.mkdir(parents=True, exist_ok=True)
    launcher.write_text("import os, sys\narguments = sys.argv[2:]\n"
                        f"while arguments[:1] and arguments[0] in {test_launcher.OPTIONS!r}:\n"
                        "    arguments = arguments[2:]\n"
                        "os.execv(arguments[0], arguments)\n")
    return launcher


def call_script(build_dir: Path, *extra: str, path: str | None = None,
                variables: tuple[tuple[str, str], ...] = (), should_build: bool = False) -> tuple[int, str]:
    """Run the script on a fake build tree, and return its exit code and output.

    With `path`, the script runs with that PATH.  `variables` adds each pair to its environment.  With no
    `should_build`, the script gets --no-build.
    """
    overrides = dict(variables) | ({"PATH": path} if path is not None else {})
    environment = proc.environment(overrides) if overrides else None
    build_words = () if should_build else ("--no-build",)
    result = proc.run(proc.Command([sys.executable, str(LOOP), "test", str(build_dir), *build_words,
                                    f"-j{proc.DEFAULT_JOBS}", *extra], timeout_s=proc.TOOL_S, env=environment))
    return result.exit, result.out + result.err


def skipped_tests(build_dir: Path) -> list[str]:
    """Return the names in skipped.txt of a fake build tree."""
    return (build_dir / STATE_DIRECTORY / "skipped.txt").read_text().split()


# The rows of the planted rules of the guard tests: three rules with a scope of their own, and a rule of the build.
GUARD_RULES = (
    "rule alpha engine=meta scope=data/alpha/ ledger=none doc=XV | a planted rule | change nothing",
    "rule beta engine=meta scope=data/beta/ ledger=none doc=XV | a planted rule | change nothing",
    "rule gamma engine=meta scope=builddir ledger=none doc=XV | a planted rule of the build | change nothing",
    "rule delta engine=meta scope=data/delta/ ledger=none doc=XV | a planted rule of the history | change nothing",
)
# The file of a build directory that gives a test with that build directory the status 1 from the stand-in master
# guard.  The command names only the directory.  The file then changes no fingerprint.
PLANTED_FAILURE = "planted-failure"
# The files of the fake tree of the guard tests.  The module of the rule alpha imports a shared module.  The module of
# beta lists the files of the tree, and the module of delta reads the history.  The test module of the group imports a
# helper.  A fourth module is in no closure.
GUARD_FILES = {
    ".gitignore": "build/\nbuild-second/\n",
    f"utils/bin/{GUARD_MASTER}": (
        "import os, sys\n"
        "words = sys.argv[1:]\n"
        "build = words[words.index('--build-dir') + 1] if '--build-dir' in words else ''\n"
        f"sys.exit(1 if build and os.path.exists(os.path.join(build, {PLANTED_FAILURE!r})) else 0)\n"
    ),
    "utils/registry.txt": rule_registry.planted(GUARD_RULES),
    "utils/assay/guard/engines/meta/alpha.py": "from assay.fake import shared\n",
    "utils/assay/guard/engines/meta/beta.py": (
        "from assay.core import git\ndef listed(root):\n    return git.tracked_files(root)\n"
    ),
    "utils/assay/guard/engines/meta/gamma.py": "VALUE = 1\n",
    "utils/assay/guard/engines/meta/delta.py": (
        "from assay.core import git\ndef changed(root):\n    return git.head(root)\n"
    ),
    "utils/assay/fake/shared.py": "VALUE = 1\n",
    "utils/assay/fake/helper.py": "VALUE = 1\n",
    "utils/assay/fake/other.py": "VALUE = 1\n",
    "utils/assay/tests/fakegroup/test_one.py": "from assay.fake import helper\n",
    "utils/plants/alpha/plant-one/input.txt": "one\n",
    "utils/plants/beta/plant-one/input.txt": "one\n",
    "data/alpha/item.txt": "alpha\n",
    "data/beta/item.txt": "beta\n",
    "data/delta/item.txt": "delta\n",
}
# The tests of the fake tree: the words of the master guard after the launcher.
GUARD_TESTS = (
    ("guard_alpha", ("check", "--rule", "alpha", "--build-dir", "{build}")),
    ("guard_alpha_witness", ("witness", "--rule", "alpha")),
    ("guard_beta", ("check", "--rule", "beta", "--build-dir", "{build}")),
    ("guard_gamma", ("check", "--rule", "gamma", "--build-dir", "{build}")),
    ("guard_delta", ("check", "--rule", "delta", "--build-dir", "{build}")),
    ("selftest_fakegroup", ("selftest", "fakegroup")),
)


class GuardFake:
    """A fake git work tree with a stand-in master guard, three planted rules and a test group, and its build tree."""

    def __init__(self, root: Path, ctest: str) -> None:
        """Make the trees in `root`, commit the source tree, and write the tests.  The cache names `ctest`."""
        self.source_dir = root / "src"
        self.ctest = ctest
        self.launcher = plant_launcher(self.source_dir)
        for name, text in GUARD_FILES.items():
            self.write(name, text)
        git.init(self.source_dir)
        git.commit_all(self.source_dir, "a planted tree")
        self.build_dir = self.add_build("build")

    def add_build(self, name: str) -> Path:
        """Make a build tree of the source tree with the tests of GUARD_TESTS, and return it."""
        build_dir = self.source_dir / name
        build_dir.mkdir(parents=True)
        cmake.cache_file(build_dir).write_text("")
        cmake.plant(build_dir, cache={"CMAKE_HOME_DIRECTORY": str(self.source_dir), "CMAKE_CTEST_COMMAND": self.ctest})
        master = self.source_dir / "utils" / "bin" / GUARD_MASTER
        lines = []
        for test_name, words in GUARD_TESTS:
            spelled = " ".join(f'"{word.format(build=build_dir)}"' for word in words)
            lines.append(f'add_test([=[{test_name}]=] "{sys.executable}" "-S" "{self.launcher}" '
                         f'"{LAUNCHER_SUBCOMMAND}" "--build-dir" "{build_dir}" "--name" "{test_name}" '
                         f'"{sys.executable}" "{master}" {spelled})')
        (build_dir / "CTestTestfile.cmake").write_text("\n".join(lines) + "\n")
        return build_dir

    def write(self, name: str, text: str) -> None:
        """Write one file of the source tree."""
        path = self.source_dir / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def ran(self, *extra: str, build_dir: Path | None = None) -> tuple[set[str], str]:
        """Run the script, and return the names of the guard tests that it did not skip, and its output."""
        chosen = self.build_dir if build_dir is None else build_dir
        _status, output = call_script(chosen, *extra)
        return {name for name, _words in GUARD_TESTS} - set(skipped_tests(chosen)), output


def guard_cases(ctest: str, expect: Callable[[str, bool, str], None]) -> None:
    """Check the tests of the master guard (the tests of the master guard) on a fake git work tree."""
    with tempfile.TemporaryDirectory(prefix="affected-guard-") as directory:
        fake = GuardFake(Path(directory), ctest)
        ran, output = fake.ran()
        expect("the first call runs each guard test", len(ran) == len(GUARD_TESTS), output)
        ran, output = fake.ran()
        expect("an unchanged tree runs only the check of the rule that reads the build directory",
               ran == {"guard_gamma"} and "always: the rule gamma reads the build directory" in output, output)
        for change, names, label in (
            ("utils/plants/alpha/plant-one/input.txt", {"guard_alpha", "guard_alpha_witness"}, "a plant of alpha"),
            ("utils/assay/fake/shared.py", {"guard_alpha", "guard_alpha_witness"},
             "a module that the module of alpha imports"),
            ("data/beta/item.txt", {"guard_beta"}, "a file of the scope of beta"),
            ("utils/assay/fake/helper.py", {"selftest_fakegroup"}, "a module that the test module of the group imports"),
            ("utils/assay/fake/other.py", set(), "a module of no closure"),
        ):
            fake.write(change, "VALUE = 2\n")
            ran, output = fake.ran()
            expect(f"a change of {label} runs only the tests that read it", ran == names | {"guard_gamma"}, output)
        fake.write("utils/registry.txt", rule_registry.planted(
            [*GUARD_RULES[:1], GUARD_RULES[1].replace("change nothing", "change one thing"), *GUARD_RULES[2:]]))
        ran, output = fake.ran()
        expect("a change of the row of beta runs only the test of beta", ran == {"guard_beta", "guard_gamma"}, output)
        fake.write("notes.txt", "a new file\n")
        ran, output = fake.ran()
        expect("a new file of the tree runs only the tests whose modules list the files",
               ran == {"guard_beta", "guard_gamma"}, output)
        git.commit_all(fake.source_dir, "a second commit")
        ran, output = fake.ran()
        expect("a commit runs only the tests whose modules read the history", ran == {"guard_delta", "guard_gamma"},
               output)
        fake.write("utils/ledgers/alpha.txt", "# a planted ledger\n")
        ran, output = fake.ran()
        expect("a new ledger of alpha runs the tests of alpha and the tests that list the files",
               ran == {"guard_alpha", "guard_alpha_witness", "guard_beta", "guard_gamma"}, output)
        fake.write("utils/ledgers/alpha.txt", "# a planted ledger with a second line\n")
        ran, output = fake.ran()
        expect("a change of the ledger of alpha runs only the tests of alpha",
               ran == {"guard_alpha", "guard_alpha_witness", "guard_gamma"}, output)
        store_cases(fake, expect)
        only_cases(fake, expect)
        labels_cases(fake, expect)


def labels_cases(fake: GuardFake, expect: Callable[[str, bool, str], None]) -> None:
    """Check --labels on the fake tree: the plan, the checks that read the build, and the record of a skipped test."""
    fake.ran()
    ran, output = fake.ran("--labels", "no_such_label", "--all")
    checks = {"guard_alpha", "guard_beta", "guard_gamma", "guard_delta"}
    expect("--labels with no matching label prints the plan, runs each check that reads the build also with --all, "
           "and skips the witness and the self-test as unlabeled",
           ran == checks and f"{KIND_UNLABELED}:" in output, output)
    words = [str(fake.build_dir), "--no-build", "--plan", "--labels", "no_such_label"]
    with mock.patch.object(Planner, "read_ahead") as read_ahead:
        status, output = testing.captured(lambda: main(words))
    first_read = [{test.name for test in call.args[0]} for call in read_ahead.call_args_list]
    expect("a call reads the files of no test that --labels leaves out", status == 0 and first_read == [checks],
           f"{status} {first_read} {output}")
    ran, output = fake.ran()
    expect("a test that --labels skipped keeps its record, so a call with no option and no change does not run it",
           not ran & {"guard_alpha_witness", "selftest_fakegroup"}, output)


def only_cases(fake: GuardFake, expect: Callable[[str, bool, str], None]) -> None:
    """Check build_tests() and --only (the tests that read the build) on the fake tree."""
    found = build_tests(fake.build_dir)
    gamma = found.get("guard_gamma")
    module = str(fake.source_dir / "utils/assay/guard/engines/meta/gamma.py")
    change = guard_inputs.Change(frozenset({module}), frozenset(), frozenset())
    expect("build_tests gives only the test of the rule that reads the build, with its module and with no file of the "
           "build", set(found) == {"guard_gamma"} and gamma is not None and module in gamma.files
           and gamma.is_touched(change) and not any(path.startswith(str(fake.build_dir)) for path in gamma.files),
           str(found))
    fake.write("utils/plants/alpha/plant-one/input.txt", "four\n")
    only = fake.build_dir / "only.txt"
    only.write_text("guard_alpha\nguard_absent\n")
    ran, output = fake.ran("--only", str(only))
    expect("--only runs only the named test with a changed input, and skips each other test",
           ran == {"guard_alpha"} and "because --only does not name them" in output, output)
    ran, output = fake.ran()
    expect("a test that --only skipped keeps its record, and a call with no --only runs it when its input changed",
           ran == {"guard_alpha_witness", "guard_gamma"}, output)
    fake.write("utils/plants/alpha/plant-one/input.txt", "five\n")
    ran, output = fake.ran("--build-only", "--all")
    expect("--build-only skips each test of the master guard that reads no build, also with --all, and it runs the "
           "test that reads the build", "guard_gamma" in ran and not ran & {"guard_alpha", "guard_alpha_witness"}
           and REASON_BUILD_FREE in output, output)
    ran, output = fake.ran()
    expect("a test that --build-only skipped keeps its record, and a call with no option runs it",
           {"guard_alpha", "guard_alpha_witness"} <= ran, output)


def store_cases(fake: GuardFake, expect: Callable[[str, bool, str], None]) -> None:
    """Check the shared store with a second build tree of the fake tree, after a run of each guard test in the first."""
    second = fake.add_build("build-second")
    ran, output = fake.ran(build_dir=second)
    expect("a second build directory with the same inputs runs only the test that reads its build directory",
           ran == {"guard_gamma"} and REASON_STORE in output, output)
    fake.write("utils/plants/alpha/plant-one/input.txt", "three\n")
    (second / PLANTED_FAILURE).write_text("")
    ran, output = fake.ran(build_dir=second)
    expect("a test of alpha fails in the second build directory", "guard_alpha" in ran, output)
    ran, output = fake.ran()
    expect("the first build directory passes the test of alpha with the same inputs", "guard_alpha" in ran, output)
    ran, output = fake.ran(build_dir=second)
    expect("a test that failed in this build directory runs again, also when the shared store holds its pass",
           "guard_alpha" in ran and REASON_FAILED in output, output)
    (second / PLANTED_FAILURE).unlink()
    ran, output = fake.ran(build_dir=second)
    expect("the test passes after the failure goes", "guard_alpha" in ran, output)
    ran, output = fake.ran(build_dir=second)
    expect("the pass in this build directory skips the test again", "guard_alpha" not in ran, output)


def traced_cases(ctest: str, expect: Callable[[str, bool, str], None]) -> None:
    """Check the keys of the read set (the read set) with the test launcher of the tree, on a fake build tree.

    The program of each exe_ test is a copy of sh.  exe_traced reads a file by a path that its script makes at run time.
    exe_named names a file of the source tree, and it always runs with no read set.  exe_verdict exits with the status
    1, and its property PASS_REGULAR_EXPRESSION makes ctest accept that status.  The program of each script_ test is sh
    of the host (the script test).  script_source reads a file of the source tree, and script_build reads a file of
    the build tree.  The trees are in the work root of assay.core.cache.  A path in /tmp is a fact of a read set and not a key part.  On a host that refuses the filter
    of the trace, the launcher writes no read set.  The function then writes a note and checks nothing.  A traced test
    cannot hold a listener of its own (assay.loop.teststep, the read set).  The cases then fail when a launcher
    traces this self-test.
    """
    if os.environ.get(test_launcher.TRACED_ENV):
        expect("the launcher of this self-test does not trace it, because the trace of the self-test refuses the "
               "listener of each case.  Give the test the launcher option --trace never", False, "")
        return
    names = {"exe_traced", "exe_named", "exe_verdict", "script_source", "script_build"}
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="affected-traced-", dir=work) as directory:
        source_dir = Path(directory) / "src"
        build_dir = source_dir / "build"
        (build_dir / "bin").mkdir(parents=True)
        (build_dir / "data").mkdir()
        (source_dir / "data").mkdir()
        cmake.cache_file(build_dir).write_text("")
        cmake.plant(build_dir, cache={"CMAKE_HOME_DIRECTORY": str(source_dir), "CMAKE_CTEST_COMMAND": ctest})
        (build_dir / cost_meter.KIND_FILE).write_text("x86_64-debug-asan\n")
        target, golden = build_dir / "data" / "target.txt", source_dir / "data" / "golden.csv"
        target.write_text("one\n")
        golden.write_text("1,2\n")
        launched = f'"{sys.executable}" "-S" "{LOOP}" "{LAUNCHER_SUBCOMMAND}" "--build-dir" "{build_dir}"'
        lines = []
        for name, script, extra in (
            ("exe_traced", 'read -r line < "${0%/*}/../data/target.txt"', ""),
            ("exe_named", 'read -r line < "$1"', f' "x" "{golden}"'),
            ("exe_verdict", "echo verdict-marker; exit 1", ""),
        ):
            program = build_dir / "bin" / name
            shutil.copyfile(shutil.which("sh") or "/bin/sh", program)
            program.chmod(0o755)
            # The program is an ELF file beneath the build directory, so the launcher puts the reserved arguments at
            # the end of its command.  A test with no arguments of its own gives its path as the $0 of its script, so
            # each reserved argument is a positional parameter that the script does not read.
            arguments = extra or f' "{program}"'
            lines.append(f'add_test([=[{name}]=] {launched} "{program}" "-c" [=[{script}]=]{arguments})')
        lines.append("set_tests_properties([=[exe_verdict]=] PROPERTIES PASS_REGULAR_EXPRESSION [=[verdict-marker]=])")
        shell = shutil.which("sh") or "/bin/sh"
        for name, read in (("script_source", golden), ("script_build", target)):
            script = f'read -r line < "$(dirname "$0")/{read.name}"'
            lines.append(f'add_test([=[{name}]=] {launched} "--name" "{name}" "{shell}" "-c" [=[{script}]=] '
                         f'"{read.parent}/x")')
        untraced = f'read -r line < "$(dirname "$0")/{golden.name}"'
        lines.append(f'add_test([=[script_untraced]=] {launched} "--name" "script_untraced" "--trace" "never" '
                     f'"{shell}" "-c" [=[{untraced}]=] "{golden.parent}/x")')
        (build_dir / "CTestTestfile.cmake").write_text("\n".join(lines) + "\n")
        _status, output = call_script(build_dir)
        if not (build_dir / "test-records" / f"exe_traced{readset.SUFFIX}").is_file():
            check_report.write_line("loop test --self-test: note: the host refused the filter of the trace, so the "
                                    "cases of the read set check nothing")
            return
        _status, output = call_script(build_dir)
        expect("a test with a usable read set is skipped when each key part is the same, also a test that ctest "
               "accepts with a status other than 0", set(skipped_tests(build_dir)) == names, output)
        expect("a script test with the launcher option --trace never runs on each call, and it has no read set",
               "script_untraced" not in skipped_tests(build_dir)
               and not (build_dir / "test-records" / f"script_untraced{readset.SUFFIX}").exists(), output)
        target.write_text("two\n")
        golden.write_text("1,3\n")
        _status, output = call_script(build_dir)
        skipped = skipped_tests(build_dir)
        expect("a change of a file that a test opens by a path that it makes at run time makes the test run, and so "
               "does a change of a file of the source tree that a test names", skipped == ["exe_verdict"], output)
        _status, output = call_script(build_dir)
        expect("the tests are skipped again after their passes with the new key parts",
               set(skipped_tests(build_dir)) == names, output)
        _status, output = call_script(build_dir, "--all", "--build-only")
        expect("--build-only skips a traced script test that reads no file of a build, also with --all, and it runs a "
               "script test that reads a file of the build tree", skipped_tests(build_dir) == ["script_source"], output)


# The programs of two planted tests that open a directory with O_PATH, and then a file of it.  The first one uses openat.
# The second one uses openat2, as the file doors of the base do, with the flags of the open in memory.
PATH_OPENAT = "import os, sys; way = os.open(sys.argv[1], os.O_PATH); "
PATH_OPENAT2 = ("import ctypes, os, struct, sys; how = struct.pack('QQQ', os.O_PATH, 0, 0); "
                "way = ctypes.CDLL(None).syscall(437, -100, os.fsencode(sys.argv[1]), how, 24); ")
PATH_READ = "sys.exit(os.read(os.open('name.txt', os.O_RDONLY, dir_fd=way), 3) != b'one')"


def sight_cases(ctest: str, expect: Callable[[str, bool, str], None]) -> None:
    """Check which changes a skip sees (the sight of assay.loop.suite), with one traced script test for each kind of
    input.

    Each test passes at first.  Then the input of each one changes so that the test would be red.  A test whose input is
    a key part runs again.  A test whose input is no key part is skipped, and a run with --all finds it: the test is
    red, and the plan marks it as unchanged.  On a host that refuses the filter of the trace, the function writes a
    note and checks nothing (traced_cases()).
    """
    if os.environ.get(test_launcher.TRACED_ENV):
        expect("the launcher of this self-test does not trace it, because the trace refuses the listener of each case",
               False, "")
        return
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with (tempfile.TemporaryDirectory(prefix="affected-sight-", dir=work) as directory,
          tempfile.TemporaryDirectory(prefix="affected-sight-", dir="/tmp") as runtime):
        source_dir = Path(directory) / "src"
        build_dir, data = source_dir / "build", source_dir / "data"
        targets, links = data / "targets", data / "links"
        for made in (build_dir, data / "listed", data / "probed", data / "tools", targets / "one", targets / "two", links):
            made.mkdir(parents=True)
        for word in ("one", "two"):
            (targets / f"{word}.txt").write_text(f"{word}\n")
            (targets / word / "name.txt").write_text(f"{word}\n")
        (data / "source.txt").write_text("one\n")
        linked = {links / "file": ".txt", **{links / name: "" for name in ("folder", "entered", "path", "path2")}}
        for link, end in linked.items():
            link.symlink_to(f"../targets/one{end}")
        cmake.cache_file(build_dir).write_text("")
        cmake.plant(build_dir, cache={"CMAKE_HOME_DIRECTORY": str(source_dir), "CMAKE_CTEST_COMMAND": ctest})
        (build_dir / cost_meter.KIND_FILE).write_text("x86_64-debug-asan\n")
        tool, plain, volatile = data / "tools" / "tool", data / "tools" / "plain", Path(runtime) / "volatile.txt"
        for program in (tool, plain):
            program.write_text("#!/bin/sh\nexit 0\n")
            program.chmod(0o755)
        volatile.write_text("0\n")
        # Each script is red after the change of its input.  $0 is a name in the directory of the data.
        scripts = {
            "open_of_absent_file": '! cat "${0%/*}/absent.txt" 2>/dev/null',
            "listing": 'test -z "$(ls "${0%/*}/listed")"',
            "tool": '"${0%/*}/tools/tool"',
            "mode": '"${0%/*}/tools/plain"',
            "link_of_file": 'read -r line < "${0%/*}/links/file"; test "$line" = one',
            "link_of_folder": 'read -r line < "${0%/*}/links/folder/name.txt"; test "$line" = one',
            "link_entered": 'cd "${0%/*}/links/entered" && read -r line < name.txt && test "$line" = one',
            "link_openat": f'"{sys.executable}" -S -c "{PATH_OPENAT}{PATH_READ}" ' + '"${0%/*}/links/path"',
            "link_openat2": f'"{sys.executable}" -S -c "{PATH_OPENAT2}{PATH_READ}" ' + '"${0%/*}/links/path2"',
            "writer": 'cat "${0%/*}/source.txt" > "${0%/*}/written.txt"',
            "reader": 'read -r line < "${0%/*}/written.txt"; test "$line" = one',
            "probe": '! test -e "${0%/*}/probed/file.txt"',
            "runtime_file": f'read -r line < "{volatile}"; test "$line" = 0',
            "clock": "test $(date +%s) -gt 0",
            "variable": 'test -z "$PLANTED_VARIABLE"',
        }
        shell = shutil.which("sh") or "/bin/sh"
        launched = f'"{sys.executable}" "-S" "{LOOP}" "{LAUNCHER_SUBCOMMAND}" "--build-dir" "{build_dir}"'
        (build_dir / "CTestTestfile.cmake").write_text("".join(
            f'add_test([=[{name}]=] {launched} "--name" "{name}" "{shell}" "-c" [=[{script}]=] "{data}/x")\n'
            for name, script in scripts.items())
            + f'set_tests_properties([=[reader]=] PROPERTIES {DEPENDS_PROPERTY} "writer")\n')
        # Each test that a skip sees and that is red after the change of its input.
        seen = {"open_of_absent_file", "listing", "tool", "mode", "link_of_file", "link_of_folder", "link_entered",
                "link_openat", "link_openat2", "reader"}
        status, output = call_script(build_dir)
        if not (build_dir / "test-records" / f"probe{readset.SUFFIX}").is_file():
            check_report.write_line("loop test --self-test: note: the host refused the filter of the trace, so the "
                                    "cases of the sight check nothing")
            return
        expect("each planted test passes before the change of its input", status == 0, output)
        status, output = call_script(build_dir)
        expect("with no change, each planted test is skipped", set(skipped_tests(build_dir)) == set(scripts), output)
        (data / "absent.txt").write_text("a\n")
        (data / "listed" / "new.txt").write_text("a\n")
        (data / "probed" / "file.txt").write_text("a\n")
        tool.write_text("#!/bin/sh\nexit 1\n")
        plain.chmod(0o644)
        for link, end in linked.items():
            link.unlink()
            link.symlink_to(f"../targets/two{end}")
        (data / "source.txt").write_text("two\n")
        volatile.write_text("1\n")
        planted = (("PLANTED_VARIABLE", "set"),)
        status, output = call_script(build_dir, variables=planted)
        skipped = set(skipped_tests(build_dir))
        for name in sorted(seen):
            expect(f"a skip sees the changed input of the planted test {name}", status == 1 and name not in skipped, output)
        expect("a skip does not see a file that the test only probes, a file of a runtime root and the clock, and the "
               "launcher keeps a variable of the shell from the test",
               skipped == {"probe", "runtime_file", "clock", "variable"}, output)
        status, output = call_script(build_dir, "--all", variables=planted)
        results = ctest_reader.results(build_dir / STATE_DIRECTORY / "junit.xml")
        red = {name for name, result in results.items() if result is ctest_reader.TestStatus.FAIL}
        unchanged = {item.name for item in read_plan(build_dir / STATE_DIRECTORY / PLAN_FILE) if item.is_unchanged}
        expect("a run with --all finds each test that a skip left out and that is red, and the plan marks it as "
               "unchanged", red & unchanged == {"probe", "runtime_file"}, f"{sorted(red)} {sorted(unchanged)}\n{output}")
        expect("a red test whose input a skip sees is not marked as unchanged, also when a test of its DEPENDS wrote the "
               "input", red - unchanged == seen, f"{sorted(red)} {sorted(unchanged)}")
        for words in ((), ("--all",)):
            _status, output = call_script(build_dir, *words)
            unchanged = {item.name for item in read_plan(build_dir / STATE_DIRECTORY / PLAN_FILE) if item.is_unchanged}
            expect(f"a test that stays red with the inputs of its last pass runs and keeps its mark in each later run, "
                   f"with the words {words}", not {"probe", "runtime_file"} & set(skipped_tests(build_dir))
                   and red & unchanged == {"probe", "runtime_file"}, f"{sorted(unchanged)}\n{output}")
        (data / "probed" / "file.txt").unlink()
        call_script(build_dir)
        state = json.loads((build_dir / STATE_DIRECTORY / "state.json").read_text())
        expect("a pass removes the mark of a hole", set(state["holes"]) == {"runtime_file"}, str(state["holes"]))
        del state["passed"]["clock"]
        (build_dir / STATE_DIRECTORY / "state.json").write_text(json.dumps(state))
        call_script(build_dir, "--own-passes")
        is_run_again = "clock" not in skipped_tests(build_dir)
        state = json.loads((build_dir / STATE_DIRECTORY / "state.json").read_text())
        del state["passed"]["clock"]
        (build_dir / STATE_DIRECTORY / "state.json").write_text(json.dumps(state))
        call_script(build_dir)
        expect("with --own-passes, a pass of the shared store skips no test, and with no such option it does",
               is_run_again and "clock" in skipped_tests(build_dir), str(skipped_tests(build_dir)))


# The presets of the fake tree of the parse cases: one binaryDir for each parse build, and no build is configured.
PARSE_PRESETS_TEXT = (
    '{"version": 6, "configurePresets": ['
    '{"name": "syntax-x86-64", "binaryDir": "${sourceDir}/build-syntax-x86-64"}, '
    '{"name": "syntax-aarch64", "binaryDir": "${sourceDir}/build-syntax-aarch64"}]}\n'
)
PLAIN_UNIT = "int lanes() { return 1; }\n"
ARM_UNIT = "int lanes() {\n#if defined(__AVX2__)\n    return 16;\n#else\n    return 1;\n#endif\n}\n"


# The planted cmake of one of two parse builds, which waits for the start of the cmake of the other one.
MEETING_CMAKE = """import pathlib, sys, time
own, other = pathlib.Path({own!r}), pathlib.Path({other!r})
own.write_text("alone")
until = time.monotonic() + 120
while not other.exists() and time.monotonic() < until:
    time.sleep(0.005)
if other.exists():
    own.write_text("met")
sys.exit(1)
"""


def parsed(source_root: Path) -> tuple[int, ParseRuns | None]:
    """Run the parse runs of a tree with no test, and return 1 when a run fails, else 0, and the runs."""
    runs = parse_runs(source_root, 4)
    try:
        if runs is not None:
            run_shards(runs.commands, 4, parses=frozenset(range(len(runs.commands))))
    except ParseFailed:
        return 1, runs
    return 0, runs


def parse_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check parse_runs() (the parse builds) on a fake git work tree, first with no configured parse build.

    The last case configures one parse build with no cmake in its cache.  The script then parses that build with no
    change of the tree, and the parse fails.
    """
    from assay.core import configuration as build_config
    from assay.loop import syntax
    from assay.readers import cmake as cmake_reader

    with tempfile.TemporaryDirectory(prefix="affected-parse-") as directory:
        source_root = Path(directory)
        (source_root / "CMakePresets.json").write_text(PARSE_PRESETS_TEXT)
        unit = source_root / "src" / "lanes.cpp"
        unit.parent.mkdir()
        unit.write_text(PLAIN_UNIT)
        git.init(source_root)
        git.commit_all(source_root, "a planted tree")
        for text, label, should_name in (
            (PLAIN_UNIT, "a tree with no change", False),
            (ARM_UNIT, "a change of an arm", True),
        ):
            unit.write_text(text)
            captured = io.StringIO()
            with contextlib.redirect_stdout(captured):
                _, runs = parsed(source_root)
            output = captured.getvalue()
            names = all(f"cmake --preset {preset}" in output for preset in syntax.PARSE_PRESETS)
            expect(
                f"parse_runs parses nothing for {label}, and names each parse build only for an arm",
                runs is None and names == should_name,
                output,
            )
        unit.write_text(PLAIN_UNIT)
        parse_build = source_root / "build-syntax-x86-64"
        parse_build.mkdir()
        cmake_reader.plant(parse_build, cache={build_config.SYNTAX_OPTION: ("BOOL", "ON")})
        captured = io.StringIO()
        with contextlib.redirect_stdout(captured), contextlib.redirect_stderr(captured):
            status, runs = parsed(source_root)
        output = captured.getvalue()
        expect(
            "parse_runs parses a configured parse build also for a tree with no change, and a parse that fails is an "
            "error",
            status == 1
            and f"the script parses the parse build {parse_build}" in output
            and "cmake --preset syntax-aarch64" not in output,
            output,
        )
        with contextlib.redirect_stdout(io.StringIO()), syntax.locked(parse_build):
            held = parse_runs(source_root, 4)
        expect("the parse is elsewhere only while a different process holds the lock of the parse build",
               runs is not None and not runs.is_elsewhere and held is not None and held.is_elsewhere, f"{runs} {held}")
        # The cmake of each parse build writes its mark, waits for the mark of the other build for at most 120 s, and
        # fails.  So the two marks tell if each build saw the other one.
        other_build = source_root / "build-syntax-aarch64"
        for own, other in ((parse_build, other_build), (other_build, parse_build)):
            own.mkdir(exist_ok=True)
            program = testing.planted_program(source_root, f"cmake-{own.name}", MEETING_CMAKE.format(
                own=str(own / "met"), other=str(other / "met")))
            cmake_reader.plant(own, cache={build_config.SYNTAX_OPTION: ("BOOL", "ON"), "CMAKE_COMMAND": program})
        with contextlib.redirect_stdout(io.StringIO()):
            status, _ = parsed(source_root)
        marks = [(build / "met").read_text() for build in (parse_build, other_build)]
        expect("the parse runs go on at the same time, and each one that fails is an error",
               status == 1 and marks == ["met", "met"], str(marks))


def parse_part_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check parse_parts() (the parse builds) on planted tests: who waits for the parse runs, and for whom they wait."""
    judge = PARSE_BUILDS_TEST
    serial = ctest_reader.TestEntry("serial", ("/s/b/t",), {SERIAL_PROPERTY: ("TRUE",)})
    planted = (planted_entry("alpha"), planted_entry("beta", "alpha"), planted_entry("long"), planted_entry(judge),
               serial)
    layers = [["alpha", "long", judge], ["beta"], ["serial"]]

    def shown(parts: list[Part]) -> list[tuple[list[str], list[int], bool]]:
        """Return the tests of each part, the parts before it, and whether it waits for the parse runs."""
        return [(part.tests, sorted(part.after), part.is_after_parse) for part in parts]

    parts = shown(parse_parts(planted, layers, is_elsewhere=False))
    expect("the test of the parse builds, the tests that no test needs and the serial tests wait for the parse, and the "
           "serial tests also wait for that test",
           parts == [(["alpha"], [], False), (["long"], [], True), (["beta"], [0], False),
                     (["serial"], [0, 1, 2, 4], True), ([judge], [], True)], str(parts))
    parts = shown(parse_parts(planted, layers, is_elsewhere=True))
    expect("the tests that no test needs do not wait for a parse of a different process",
           parts[1] == (["long"], [], False) and parts[3][2] and parts[4][2], str(parts))
    lead = ctest_reader.TestEntry("measure", ("/s/b/t",), {LABELS_PROPERTY: (FIRST_LABEL,)})
    parts = shown(parse_parts((lead, *planted), [["measure"], ["alpha", judge]], is_elsewhere=False))
    expect("a first layer that stays alone waits for no parse, and the test of the parse builds waits for that layer",
           parts == [(["measure"], [], False), (["alpha"], [0], False), ([judge], [0], True)], str(parts))
    parts = shown(parse_parts(planted, [["alpha"]], is_elsewhere=False))
    expect("a call without the test of the parse builds gets no part for it", parts == [(["alpha"], [], False)],
           str(parts))


# A planted test run that writes its process number, and then waits for at most 120 s.  Nobody ends its wait.
STUCK_RUN = """import os, pathlib, sys, time
own = pathlib.Path(sys.argv[1])
own.with_name("written").write_text(str(os.getpid()))
own.with_name("written").rename(own)
time.sleep(120)
"""
# A planted parse run that fails when the test run goes on.
FAILED_PARSE = """import pathlib, sys, time
until = time.monotonic() + 120
while not pathlib.Path(sys.argv[1]).exists() and time.monotonic() < until:
    time.sleep(0.005)
sys.exit(1)
"""
# A planted parse run that writes its file after the end of the test run, or ends with no file after 60 s.
LATE_PARSE = """import os, pathlib, sys, time
test, own = map(pathlib.Path, sys.argv[1:])
until = time.monotonic() + 60
while not test.exists() and time.monotonic() < until:
    time.sleep(0.005)
while time.monotonic() < until:
    if not os.path.exists(f"/proc/{test.read_text()}"):
        own.touch()
        break
    time.sleep(0.005)
"""


def failed_parse_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check that a parse run that fails stops each test run, and lets each other parse run end (the parse builds)."""
    with (tempfile.TemporaryDirectory(prefix="affected-parses-") as directory, jobserver.serving(3) as server,
          testing.environment_variable(jobserver.VARIABLE, server.makeflags)):
        test, late = str(Path(directory) / "test"), Path(directory) / "late"
        commands = [[sys.executable, "-c", STUCK_RUN, test], [sys.executable, "-c", "pass"],
                    [sys.executable, "-c", FAILED_PARSE, test], [sys.executable, "-c", LATE_PARSE, test, str(late)]]
        none = frozenset[int]()
        try:
            run_shards(commands, 3, (none, frozenset({2, 3}), none, none), parses=frozenset({2, 3}))
            has_failed = False
        except ParseFailed:
            has_failed = True
        expect("a parse run that fails stops the test run that goes on, and the other parse run then ends its work",
               has_failed and late.exists(), f"{has_failed} {late.exists()}")


def planted_entry(name: str, *depends: str) -> ctest_reader.TestEntry:
    """Return a planted test with the property DEPENDS, when `depends` names a test."""
    return ctest_reader.TestEntry(name, ("/s/b/t",), {DEPENDS_PROPERTY: depends} if depends else {})


def layer_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check test_layers() (the layers) on planted tests: a chain, a dependency that is not selected, and a cycle."""
    planted = (planted_entry("alpha"), planted_entry("beta", "alpha"), planted_entry("gamma", "beta", "alpha"),
               planted_entry("epsilon", "gamma"), planted_entry("delta", "outside"),
               planted_entry("cycle_one", "cycle_two"), planted_entry("cycle_two", "cycle_one"))
    names = [test.name for test in planted]
    layers = test_layers(planted, names, 1)
    expect("with one job, each test with a dependency is wide, and goes one layer above its dependencies, and a cycle "
           "goes into a last layer", layers == [["alpha", "delta"], ["beta"], ["gamma"], ["epsilon"],
                                                ["cycle_one", "cycle_two"]], str(layers))
    layers = test_layers(planted, names, 2)
    expect("a test with fewer dependencies than the jobs stays in the highest layer of its dependencies",
           layers == [["alpha", "beta", "delta"], ["gamma", "epsilon"], ["cycle_one", "cycle_two"]], str(layers))
    layers = test_layers(planted, names, proc.DEFAULT_JOBS)
    expect("with no wide test, each test that is not in a cycle is in layer 0",
           layers == [["alpha", "beta", "gamma", "epsilon", "delta"], ["cycle_one", "cycle_two"]], str(layers))
    layers = test_layers(planted, ["gamma", "alpha"], 1)
    expect("test_layers puts a test in layer 0 when the selection holds none of its dependencies",
           test_layers(planted, ["gamma"], 1) == [["gamma"]] and layers == [["alpha"], ["gamma"]], str(layers))
    layers = test_layers(planted, [], 1)
    expect("test_layers gives no layer for no selected test", layers == [], str(layers))


def forget_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check that one decision reads the state of a path one time, and that forget() makes the next decision read it again.

    update_state() calls forget() after the tests ran.  An answer that stays then gives a pass to a test whose input
    changed while it ran.
    """
    with tempfile.TemporaryDirectory(prefix="loop-test-forget-") as scratch:
        root = Path(scratch).resolve()
        (root / "build").mkdir()
        trees = Trees(str(root), str(root / "build"))
        planner = Planner(trees, empty_state(trees), ResultStore())
        listed, linked, program = root / "listed", root / "linked", root / "build" / "program"
        listed.mkdir()
        linked.symlink_to("first")
        program.write_bytes(b"text")

        def answers() -> tuple[str, str, bool]:
            """Return the state of the directory, the state of the link and the answer for the program."""
            return (planner.part_state(readset.LIST, str(listed)), planner.part_state(readset.LINK, str(linked)),
                    planner.is_elf(str(program)))

        first = answers()
        (listed / "new.txt").touch()
        linked.unlink()
        linked.symlink_to("second")
        program.write_bytes(elf_file.MAGIC)
        expect("one decision keeps the state of a directory, of a link and of a program", answers() == first, str(first))
        planner.forget()
        after = answers()
        expect("after forget(), a new file of a directory, a new target of a link and new bytes of a program each give a "
               "new answer", all(old != new for old, new in zip(first, after, strict=True)), str((first, after)))


def part_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check layer_parts() (the parts) on planted tests: a census of some fixtures beside long tests, and the layers that
    stay alone."""
    census = (planted_entry("long"), planted_entry("fixture_one"), planted_entry("setup"),
              planted_entry("fixture_two", "setup"), planted_entry("census", "fixture_one", "fixture_two"),
              planted_entry("short"), planted_entry("judge", "census"))
    names = [test.name for test in census]

    def shown(planted: tuple[ctest_reader.TestEntry, ...], layers: list[list[str]]) -> list[tuple[str, str, list[int]]]:
        """Return the name, the tests and the earlier parts of each part."""
        return [(part.name, " ".join(part.tests), sorted(part.after)) for part in layer_parts(planted, layers)]

    parts = shown(census, test_layers(census, names, 2))
    expect("a census waits for its fixtures and their dependencies, and each other test of layer 0 goes on beside it",
           parts == [("0", "fixture_one setup fixture_two", []), ("0-beside", "long short", []),
                     ("1", "census judge", [0])], str(parts))
    expect("only the part that no later layer needs has the mark",
           [part.is_beside for part in layer_parts(census, test_layers(census, names, 2))] == [False, True, False], "")
    parts = shown(census, test_layers(census, names, 1))
    expect("with one job, each layer waits only for the needed tests of the layer before it",
           [(name, after) for name, _, after in parts] == [("0", []), ("0-beside", []), ("1", [0]), ("2", [2]),
                                                           ("3", [3])], str(parts))
    expect("one layer is one part with the number of the layer", shown(census, [names]) == [("0", " ".join(names), [])],
           "")
    marked = (*census, ctest_reader.TestEntry("measure", ("/s/b/t",), {LABELS_PROPERTY: (FIRST_LABEL,)}),
              ctest_reader.TestEntry("serial", ("/s/b/t",), {SERIAL_PROPERTY: ("TRUE",)}))
    layers = first_layer(marked, serial_last(marked, test_layers(marked, [test.name for test in marked], 2)))
    parts = shown(marked, layers)
    expect("each part waits for the first layer, and the layer of the RUN_SERIAL tests waits for each part",
           parts == [("0", "measure", []), ("1", "fixture_one setup fixture_two", [0]), ("1-beside", "long short", [0]),
                     ("2", "census judge", [1]), ("3", "serial", [0, 1, 2, 3])], str(parts))


def shard_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check test_shards() and serial_last() (the shards) on planted tests."""
    planted = (planted_entry("alpha"), planted_entry("beta", "alpha"), planted_entry("gamma", "beta"),
               *(planted_entry(f"single_{index}") for index in range(40)))
    names = [test.name for test in planted]
    shards = test_shards(planted, names, 4)
    holders = {number for number, members in shards.items() if {"alpha", "beta", "gamma"} & set(members)}
    expect("each group that DEPENDS connects goes into one shard", len(holders) == 1, str(holders))
    expect("the shards hold each test one time, in the sequence of the selection",
           sorted(name for members in shards.values() for name in members) == sorted(names)
           and all(members == [name for name in names if name in members] for members in shards.values()),
           str(shards))
    expect("the 43 tests fill each of the four shards, and a shard number is below the count",
           sorted(shards) == [0, 1, 2, 3], str(sorted(shards)))
    full = {name: number for number, members in shards.items() for name in members}
    fewer = {name: number for number, members in test_shards(planted, names[5:], 4).items() for name in members}
    expect("a test with no DEPENDS keeps its shard when the selection holds fewer tests",
           all(fewer[name] == full[name] for name in fewer), str(fewer))
    serial = (*planted[:2], ctest_reader.TestEntry("alone", ("/s/b/t",), {SERIAL_PROPERTY: ("TRUE",)}))
    layers = serial_last(serial, [["alpha", "alone"], ["beta"]])
    expect("serial_last puts a RUN_SERIAL test into a last layer of its own",
           layers == [["alpha"], ["beta"], ["alone"]], str(layers))
    expect("serial_last keeps the layers of no RUN_SERIAL test",
           serial_last(planted, [["alpha"], ["beta"]]) == [["alpha"], ["beta"]], "")
    measure = {LABELS_PROPERTY: ("build", FIRST_LABEL), SETUP_PROPERTY: ("record",)}
    fixture = (*planted[:2], ctest_reader.TestEntry("measure", ("/s/b/t",), measure),
               ctest_reader.TestEntry("judge", ("/s/b/t",), {REQUIRED_PROPERTY: ("record", "other")}))
    layers = first_layer(fixture, [["alpha", "judge", "measure"], ["beta"]])
    expect("first_layer puts a test with the label first and each test that requires its fixture into a first layer",
           layers == [["judge", "measure"], ["alpha"], ["beta"]], str(layers))
    layers = first_layer(fixture, [["alpha", "judge"], ["beta"]])
    expect("first_layer also moves a judge whose measure ctest adds", layers == [["judge"], ["alpha"], ["beta"]],
           str(layers))
    expect("first_layer keeps the layers of tests with no such label",
           first_layer(planted, [["alpha"], ["beta"]]) == [["alpha"], ["beta"]], "")


def run_shard_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check run_shards() (the shards) with a jobserver of two slots and three runs.

    The first run waits for a mark file that only the third run writes.  The third run can start only with the slot
    of the second run.  Thus the case holds only if a run gives its slot back at its end, while the first run goes on.
    A thread runs the case, so a run that never starts makes the case false after a time limit, and the test goes on.
    """
    wait_for_mark = ("import pathlib, sys, time\nmark = pathlib.Path(sys.argv[1])\nfor _ in range(2400):\n"
                     "    if mark.exists():\n        sys.exit(0)\n    time.sleep(0.05)\nsys.exit(1)\n")
    write_mark = "import pathlib, sys\npathlib.Path(sys.argv[1]).touch()\n"
    found: list[list[int]] = []
    with (tempfile.TemporaryDirectory(prefix="affected-shards-") as directory, jobserver.serving(2) as server,
          testing.environment_variable(jobserver.VARIABLE, server.makeflags)):
        mark = str(Path(directory) / "mark")
        commands = [[sys.executable, "-c", wait_for_mark, mark], [sys.executable, "-c", "pass"],
                    [sys.executable, "-c", write_mark, mark]]
        worker = threading.Thread(target=lambda: found.append(run_shards(commands, 2)), daemon=True)
        worker.start()
        worker.join(180)
    expect("a run that waits for a slot starts with the slot of a run that ended, while a long run goes on",
           found == [[0, 0, 0]], str(found))
    # The first run waits for the mark of the third one.  The third one waits for the second one, which ends with 3 when
    # the mark is there.  Each run has a free slot, so only `after` gives the sequence.
    find_mark = "import pathlib, sys, time\ntime.sleep(0.3)\nsys.exit(0 if pathlib.Path(sys.argv[1]).exists() else 3)\n"
    ends: list[list[int]] = []
    with (tempfile.TemporaryDirectory(prefix="affected-shards-") as directory, jobserver.serving(4) as server,
          testing.environment_variable(jobserver.VARIABLE, server.makeflags)):
        mark = str(Path(directory) / "mark")
        commands = [[sys.executable, "-c", wait_for_mark, mark], [sys.executable, "-c", find_mark, mark],
                    [sys.executable, "-c", write_mark, mark]]
        after = (frozenset[int](), frozenset[int](), frozenset({1}))
        worker = threading.Thread(target=lambda: ends.append(run_shards(commands, 4, after)), daemon=True)
        worker.start()
        worker.join(180)
    expect("a run starts after the end of each run that it waits for, also of a run that fails, and a long run goes on "
           "beside it", ends == [[0, 3, 0]], str(ends))


# A planted run that takes each free token of the jobserver, as a ctest run with waiting tests does.  It writes its first
# file, and it ends with 0 when each other file is there, or with 1 after 120 s.
GREEDY_RUN = """import os, pathlib, sys, time
descriptor = os.open(os.environ["MAKEFLAGS"].split("fifo:", 1)[1].split()[0], os.O_RDWR | os.O_NONBLOCK)
own, *others = map(pathlib.Path, sys.argv[1:])
held, until, is_met = b"", time.monotonic() + 120, False
while not is_met and time.monotonic() < until:
    try:
        held += os.read(descriptor, 64)
    except BlockingIOError:
        time.sleep(0.005)
    own.touch()
    is_met = all(path.exists() for path in others)
os.write(descriptor, held)
sys.exit(0 if is_met else 1)
"""
# A planted run that waits for its first file for at most 120 s, and then writes its second file.
STEP_RUN = """import pathlib, sys, time
first, second = map(pathlib.Path, sys.argv[1:])
until = time.monotonic() + 120
while not first.exists() and time.monotonic() < until:
    time.sleep(0.005)
second.touch()
sys.exit(0 if first.exists() else 1)
"""


def needed_run_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check that a needed run of run_shards() never waits for a run that nobody needs (the parts), with planted runs.

    The run beside the others takes each free token (GREEDY_RUN), and it ends with 0 only when the needed runs did
    their work.  So a needed run that waits for it makes the case false.
    """
    def codes_of(runs: list[tuple[str, tuple[str, ...]]], jobs: int, after: Sequence[frozenset[int]],
                 beside: frozenset[int], late_tokens: int = 0, farm: str | None = None) -> list[int]:
        """Run the planted runs, each a program with the names of its files, and return the exit code of each.

        The jobserver starts with `jobs` slots less `late_tokens`, and a thread adds these tokens one by one.  `farm`
        is the socket of a farm, or None for no farm.
        """
        with (tempfile.TemporaryDirectory(prefix="affected-needed-") as directory,
              jobserver.serving(jobs, jobs - 1 - late_tokens) as server, jobserver.valve(server.path) as opened,
              testing.environment_variable(jobserver.VARIABLE, server.makeflags),
              testing.environment_variable(cost_meter.FARM_ENV, farm)):
            def grow() -> None:
                """Add the late tokens, as the pump of a lease does.  A run that starts at once takes them all."""
                for _ in range(late_tokens):
                    time.sleep(0.5)
                    opened.put(1)

            commands = [[sys.executable, "-c", program, *(str(Path(directory) / name) for name in names)]
                        for program, names in runs]
            grower = threading.Thread(target=grow, daemon=True)
            grower.start()
            codes = run_shards(commands, jobs, after, beside)
            grower.join()
            return codes

    none = frozenset[int]()
    codes = codes_of([(GREEDY_RUN, ("greedy", "needed")), (STEP_RUN, (".", "needed"))], 1, (none, none), frozenset({0}))
    expect("with one slot, the needed run starts before a run that nobody needs, also when that run is the first one",
           codes == [0, 0], str(codes))
    with mock.patch(f"{__name__}.HEAD_S", 0.0):
        codes = codes_of([(STEP_RUN, ("last", "long")), (STEP_RUN, ("greedy", "first")),
                          (GREEDY_RUN, ("greedy", "last")), (STEP_RUN, ("first", "last"))], 3,
                         (none, none, none, frozenset({1})), frozenset({2}))
    expect("a run starts with the slot of the run that it waited for, while a run that nobody needs takes each free token",
           codes == [0, 0, 0, 0], str(codes))
    with mock.patch(f"{__name__}.HEAD_S", 0.0), mock.patch(f"{__name__}.has_idle_token", lambda _client: False):
        codes = codes_of([(STEP_RUN, ("long", "last")), (STEP_RUN, (".", "long"))], 2, (none, none), frozenset({1}),
                         farm="/planted/farm.socket")
    expect("with a farm, a run that nobody needs starts beside a needed run also when no token stays idle",
           codes == [0, 0], str(codes))
    names = ("one", "two", "three")
    with mock.patch(f"{__name__}.GATHER_S", 60.0):
        codes = codes_of([(GREEDY_RUN, (name, *names)) for name in names], 3, (none,) * 3, none, late_tokens=2)
    expect("the runs that are ready start together when the slots come one by one, so the first one does not take them",
           codes == [0, 0, 0], str(codes))
    with (jobserver.serving(2) as server, jobserver.connected(server.path) as client,
          jobserver.valve(server.path) as opened):
        is_left = has_idle_token(client)
        with mock.patch.object(time, "sleep", lambda _seconds: opened.pull(1)):
            is_taken_left = has_idle_token(client)
    expect("a token is left for the long tests when it stays idle, and not when a run takes it between two looks",
           is_left and not is_taken_left, f"{is_left} {is_taken_left}")


def jobserver_cases(expect: Callable[[str, bool, str], None]) -> None:
    """Check _build_command() (the jobserver): the words and the environment of the build, with and with no jobserver."""
    fifo = f"{lending.AUTH_PREFIX}{lending.FIFO_PREFIX}/s/jobserver"
    plain = {BUILD_PARALLEL_VARIABLE: "3", jobserver.VARIABLE: f"-j{proc.DEFAULT_JOBS}"}
    served = plain | {jobserver.VARIABLE: f"-j{proc.DEFAULT_JOBS} {fifo}"}
    words, environment = _build_command("/x/cmake", Path("/s/b"), proc.DEFAULT_JOBS, plain)
    expect("with no jobserver, the build gets -j, and keeps CMAKE_BUILD_PARALLEL_LEVEL",
           words == ["/x/cmake", "--build", "/s/b", f"-j{proc.DEFAULT_JOBS}"] and environment == plain, str(words))
    words, environment = _build_command("/x/cmake", Path("/s/b"), proc.DEFAULT_JOBS, served)
    expect("with a FIFO jobserver, the build gets no -j and no CMAKE_BUILD_PARALLEL_LEVEL, and keeps MAKEFLAGS",
           words == ["/x/cmake", "--build", "/s/b"] and environment == {jobserver.VARIABLE: served[jobserver.VARIABLE]},
           str(words))
    descriptors = plain | {jobserver.VARIABLE: f"-j{proc.DEFAULT_JOBS} {lending.AUTH_PREFIX}3,4"}
    words, environment = _build_command("/x/cmake", Path("/s/b"), proc.DEFAULT_JOBS, descriptors)
    expect("a jobserver of two descriptors keeps the -j of the build",
           words[-1] == f"-j{proc.DEFAULT_JOBS}" and environment == descriptors, str(words))


class DetailedExpect(Protocol):
    """The case function of a group of the self-test: a name, a result, and the output of a case that does not hold."""

    def __call__(self, label: str, condition: bool, output: str = "") -> None:
        """Give one case."""


def detailed(expect: testing.Expect) -> DetailedExpect:
    """Return a case function of three arguments, which puts the output of a case that does not hold into its line."""

    def expect_with_output(label: str, condition: bool, output: str = "") -> None:
        """Give one case to `expect`, with its output after its name when it does not hold."""
        expect(label if condition or not output else f"{label}\n{output}", condition)

    return expect_with_output


def read_ahead_cases(expect: DetailedExpect) -> None:
    """Check Planner.read_ahead() (the reads ahead) on planted files: the hashes, the scans and a child that fails."""
    with tempfile.TemporaryDirectory(prefix="affected-ahead-") as directory:
        build = Path(directory).resolve() / "build"
        build.mkdir()
        trees = Trees(source_root=str(build.parent), build_root=str(build))
        named = build / "named.csv"
        named.write_text("1\n")
        paths = [build / f"program_{index}" for index in range(2 * READ_BATCH)]
        for index, path in enumerate(paths):
            path.write_bytes(synthetic_elf(allocated=b"\0" + str(named).encode() + b"\0", other=str(index).encode()))
        tests = tuple(ctest_reader.TestEntry(path.name, (str(path), str(named), "/usr/bin/true")) for path in paths)

        def planner_of() -> Planner:
            """Return a planner with an empty state whose memo also keeps the hash of a file of now."""
            planner = Planner(trees, empty_state(trees), ResultStore())
            planner.digests = digest_memo.DigestMemo(settle_ns=0)
            return planner

        planner = planner_of()
        planner.read_ahead(tests)
        files = [str(path) for path in (*paths, named)]
        with (mock.patch(f"{__name__}.scan_elf", side_effect=AssertionError),
              mock.patch.object(hashlib, "file_digest", side_effect=AssertionError)):
            scans = [planner.scan(str(path)) for path in paths]
            hashes = [planner.digests.digest(path) for path in files]
        plain = digest_memo.DigestMemo(settle_ns=0)
        expect("after the reads ahead, the decision hashes and scans no file of the build again",
               hashes == [plain.digest(path) for path in files]
               and all(scan == scan_elf(str(path), trees) for scan, path in zip(scans, paths, strict=True))
               and scans[0].files == [str(named)], str(scans[:1]))
        planner = planner_of()
        captured = io.StringIO()
        with (contextlib.redirect_stdout(captured),
              mock.patch(f"{__name__}.scan_elf", side_effect=AssertionError("a planted defect"))):
            planner.read_ahead(tests)
        expect("after a child that fails, the decision reads each file itself",
               "the reads ahead stop" in captured.getvalue() and not planner.digests.holds(files[0])
               and planner.scan(files[0]).files == [str(named)], captured.getvalue())
        # The children classify more tests than one batch, and one test more than the batches.  Two tests have the first
        # program.
        programs = paths[:min(len(paths), CLASSIFY_BATCH)]
        many = tuple(ctest_reader.TestEntry(f"test_{index}", (str(programs[index % len(programs)]), str(index)))
                     for index in range(CLASSIFY_BATCH + 1))
        fixture = ctest_reader.TestEntry("neg", (LOOP_MASTER, FIXTURE_SUBCOMMAND))
        planner, plain_planner = planner_of(), planner_of()
        planner.classify_ahead((*many, fixture))
        wanted = [plain_planner.classify(test) for test in many]
        with mock.patch.object(planner, "classify", side_effect=AssertionError):
            found = [planner.decision_of(test) for test in many]
        expect("the decisions of the children are the decisions of the process, and their hashes and scans stay",
               found == wanted and wanted[0].kind == KIND_EXECUTABLE and fixture.name not in planner.ahead
               and planner.digests.entries() == plain_planner.digests.entries()
               and planner.used_scans == plain_planner.used_scans, f"{found[:1]} {wanted[:1]}")
        expect("a decision of a child counts one time", planner.ahead == {}, str(list(planner.ahead)[:3]))
        planner.classify_ahead(many)
        planner.forget()
        expect("a later change forgets each decision of a child", planner.ahead == {}, "")
        paths[0].write_bytes(synthetic_elf(allocated=b"\0", other=b"a new program"))
        touched = {test.name for test in many if test.command[0] == str(paths[0])}
        with mock.patch.object(planner, "classify", side_effect=AssertionError):
            planner.classify_ahead(many)
        expect("the memo of the children gives back each decision but those of the changed program",
               set(planner.ahead) == {test.name for test in many} - touched and len(touched) == 2
               and all(planner.ahead[test.name] == decision for test, decision in zip(many, wanted, strict=True)
                       if test.name not in touched), str(sorted(planner.ahead)[:3]))
        planner = planner_of()
        planner.classify_ahead(many[:CLASSIFY_BATCH])
        expect("one batch stays in the process", planner.ahead == {}, "")
        wanted[0] = planner.classify(many[0])
        planner = planner_of()
        captured = io.StringIO()
        with (contextlib.redirect_stdout(captured),
              mock.patch.object(planner, "classify", side_effect=AssertionError("a planted defect"))):
            planner.classify_ahead(many)
        expect("after a child that fails, the process classifies each test itself",
               "the decisions ahead stop" in captured.getvalue() and planner.decision_of(many[0]) == wanted[0],
               captured.getvalue())


def unit_cases(expect: DetailedExpect) -> None:
    """Check the scan of an ELF file, the program of a test command, the layers, the shards and the jobserver."""
    # The scan of an ELF file: each kind of section, and a file that is not an ELF64 file.
    trees = Trees(source_root="/s", build_root="/s/b")
    def is_refused(data: bytes) -> bool:
        try:
            data_sections(elf_file.Member(data, "planted"))
        except elf_file.ElfError:
            return True
        return False

    spans = data_sections(elf_file.Member(synthetic_elf(allocated=b"A", other=b"B", executable=b"C"), "planted"))
    expect("data_sections finds one allocated data section",
           spans == [(elf_file.HEADER_SIZE, elf_file.HEADER_SIZE + 1)])
    expect("data_sections refuses a file that is not ELF", is_refused(b"#!/bin/sh\n" + b"\0" * 80))
    damaged = bytearray(synthetic_elf(allocated=b"A"))
    struct.pack_into("<Q", damaged, elf_file.SECTION_TABLE_AT, len(damaged) + 100)
    expect("data_sections refuses a section table outside the file", is_refused(bytes(damaged)))
    no_table = bytearray(synthetic_elf(allocated=b"A"))
    struct.pack_into("<Q", no_table, elf_file.SECTION_TABLE_AT, 0)
    expect("data_sections refuses a file with no section header table", is_refused(bytes(no_table)))
    # A selected test with no status is a test that ctest dropped.  A disabled test and a skip code are not drops.
    status_of = ctest_reader.TestStatus
    statuses = {"ran": status_of.RUN, "failed": status_of.FAIL, "skip": status_of.SKIPPED, "off": status_of.DISABLED,
                "marked": status_of.NOTRUN}
    expect("dropped_tests names each selected test that ctest did not run, and no other test",
           dropped_tests(["ran", "lost", "failed", "skip", "off", "marked"], statuses) == ["lost", "marked"])
    expect("dropped_tests gives no test when each selected test has a status that is not NOTRUN",
           dropped_tests(["ran", "skip", "off"], statuses) == [])
    expect("program_index skips cmake -E env", program_index(("/x/cmake", "-E", "env", "A=1", "/b/t")) == 4)
    expect("program_index skips valgrind options", program_index(("/v/valgrind", "-q", "/b/t", "x")) == 2)
    launched = ("/usr/bin/python3", "-S", f"/s/utils/bin/{LOOP_MASTER}", LAUNCHER_SUBCOMMAND, "--build-dir",
                "/s/b", "/s/b/t")
    expect("program_index skips the test launcher", program_index(launched) == 6)
    expect("program_index skips the test launcher and then cmake -E env",
           program_index(launched[:6] + ("/x/cmake", "-E", "env", "A=1", "/s/b/t")) == 10)
    expect("program_index skips each option of the test launcher",
           program_index(launched[:6] + ("--build-dir", "/s/b", "--name", "a_test", "/usr/bin/python3",
                                         "/s/check.py")) == 10)
    emulated = launched[:6] + ("--emulator-words", "3", "/usr/bin/qemu-aarch64-static", "-L", "/sysroot", "/s/b/t")
    expect("program_index skips the test launcher and the words of the emulator of a cross build",
           program_index(emulated) == 11)
    expect("a value of --emulator-words that is not a count gives no emulator",
           program_index(emulated[:7] + ("x",) + emulated[8:]) == 8)
    expect("a Python script is not a test launcher", program_index(("/usr/bin/python3", "/s/check.py")) == 0)
    expect("another subcommand of the master is not a test launcher",
           program_index(("/usr/bin/python3", f"/s/utils/bin/{LOOP_MASTER}", FIXTURE_SUBCOMMAND, "/s/b/t")) == 0)
    expect("the fixture driver is the master loop with the subcommand fixture",
           is_fixture(("/usr/bin/python3", "-S", f"/s/utils/bin/{LOOP_MASTER}", FIXTURE_SUBCOMMAND, "/s/b"))
           and not is_fixture(launched))
    expect("source_paths_in ignores the build tree", source_paths_in("/s/b/x /s/y", trees) == ["/s/y"])
    driver = ("/usr/bin/python3", f"/s/utils/bin/{LOOP_MASTER}", FIXTURE_SUBCOMMAND, "/s/b")
    stale = ctest_reader.TestEntry("neg_stale", (*driver, "/s/neg_stale.cpp", "neg_stale"))
    settled = ctest_reader.TestEntry("neg_settled", (*driver, "/s/neg_settled.cpp", "neg_settled"))
    planner = Planner(trees, empty_state(trees), ResultStore())
    decided = planner.decide((stale, settled), False, frozenset({"guard_named"}), False, frozenset({"neg_stale"}))
    expect("--only also runs each fixture whose record the census check refuses, and skips each other fixture",
           [(item.test.name, item.is_skipped, item.reason) for item in decided]
           == [("neg_stale", False, REASON_UNSETTLED), ("neg_settled", True, REASON_UNNAMED)])
    selftest = ctest_reader.TestEntry("assay_tool", ("/usr/bin/python3", f"/s/utils/bin/{GUARD_MASTER}",
                                                     SELFTEST_SUBCOMMAND, "tests.tool"))
    parse_builds = ctest_reader.TestEntry(PARSE_BUILDS_TEST, ("/usr/bin/python3", f"/s/utils/bin/{GUARD_MASTER}",
                                                              "check", "--rule", "parse-builds"))
    expect("a self-test of a tool runs `guard selftest`, and a check of a rule is no self-test",
           is_selftest(selftest.command) and not is_selftest(parse_builds.command))
    marked = ctest_reader.TestEntry("cache_test", ("/usr/bin/cmake", "-DCXX=/s/g++", "-P", "/s/cmake/Cache.cmake"),
                                    {LABELS_PROPERTY: ("ci_guard", ONE_RUN_LABEL)})
    default_only = (settled, selftest, marked, parse_builds)
    skipped = planner.decide(default_only, True, None, True, frozenset())
    kept = planner.decide(default_only, True, None, False, frozenset())
    expect("--build-only skips each negative fixture, each self-test of a tool, each marked test and the test of the "
           "parse builds, and configuration default runs each of them",
           all(item.is_skipped and item.reason == REASON_DEFAULT for item in skipped)
           and not any(item.reason == REASON_DEFAULT for item in kept))
    apart = planner.decide(default_only, True, None, False, frozenset())
    leave_parse_builds(apart)
    expect("--parse-apart skips the test of the parse builds and no other test",
           [item.test.name for item in apart if item.is_skipped] == [PARSE_BUILDS_TEST])
    bench = ctest_reader.TestEntry("bench_row", ("/s/b/bench_row",), {LABELS_PROPERTY: ("bench", "latency")})
    smoke = ctest_reader.TestEntry("fuzz_row", ("/s/b/fuzz_row",), {LABELS_PROPERTY: ("fuzz_boundary", "fuzz_smoke")})
    plain = ctest_reader.TestEntry("test_row", ("/s/b/test_row",), {LABELS_PROPERTY: ("benchmark",)})
    unlabeled = ctest_reader.TestEntry("test_bare", ("/s/b/test_bare",))
    plugin_check = ctest_reader.TestEntry(
        "guard_plugin", ("/usr/bin/python3", "/s/utils/bin/guard", "check", "--engine", "plugin", "--build-dir", "/s/b"),
        {LABELS_PROPERTY: ("ci_guard",)})
    witness = ctest_reader.TestEntry(
        "guard_step_cost_witness", ("/usr/bin/python3", "/s/utils/bin/guard", "witness", "--rule", "step-cost"),
        {LABELS_PROPERTY: ("ci_guard", "build")})
    picked = planner.decide((bench, smoke, plain, unlabeled, plugin_check, witness), True, None, False, frozenset(),
                            re.compile("bench|fuzz_boundary"))
    expect("--labels keeps each test with a label that the pattern matches in full and each check that reads the "
           "build, and skips a test whose label it matches only in part, a test with no label and a witness, also "
           "with --all",
           [(item.test.name, item.is_skipped, item.kind == KIND_UNLABELED) for item in picked]
           == [("bench_row", False, False), ("fuzz_row", False, False), ("test_row", True, True),
               ("test_bare", True, True), ("guard_plugin", False, False), ("guard_step_cost_witness", True, True)])
    launched_check = ctest_reader.TestEntry(
        "guard_object_size", ("/usr/bin/python3", "-S", f"/s/utils/bin/{LOOP_MASTER}", LAUNCHER_SUBCOMMAND,
                              "--build-dir", "/s/b", "--name", "guard_object_size", "/usr/bin/python3",
                              "/s/utils/bin/guard", "check", "--rule", "object-size", "--build-dir", "/s/b"))
    launched_test = ctest_reader.TestEntry(
        "test_launched", ("/usr/bin/python3", "-S", f"/s/utils/bin/{LOOP_MASTER}", LAUNCHER_SUBCOMMAND,
                          "--build-dir", "/s/b", "--name", "test_launched", "/s/b/test_launched"))
    expect("a check reads the build when its command gives --build-dir after the launcher prefix, and the option "
           "--build-dir of the launcher alone does not make a check",
           checks_the_build(launched_check) and checks_the_build(plugin_check)
           and not checks_the_build(launched_test) and not checks_the_build(witness))
    forget_cases(expect)
    layer_cases(expect)
    part_cases(expect)
    shard_cases(expect)
    parse_part_cases(expect)
    read_ahead_cases(expect)
    run_shard_cases(expect)
    needed_run_cases(expect)
    failed_parse_cases(expect)
    jobserver_cases(expect)


def call_cases(ctest: str, expect: DetailedExpect) -> None:
    """Check the calls of the script on one fake build tree, each call on the state of the calls before it."""
    with tempfile.TemporaryDirectory(prefix="affected-tests-") as directory:
        fake = SelfTest(Path(directory), ctest)
        # A ctest of PATH that fails on each call.  The script runs the ctest of the cache.
        wrong = Path(directory) / "wrong-path"
        wrong.mkdir()
        (wrong / "ctest").write_text("#!/bin/sh\necho 'the ctest of PATH ran'\nexit 3\n")
        (wrong / "ctest").chmod(0o755)
        status, output = fake.call(path=f"{wrong}:{os.environ.get('PATH', '')}")
        expect("the first call runs each test with the ctest of the cache, and exe_bad fails",
               status == 1 and fake.skipped() == [] and "the ctest of PATH ran" not in output, output)
        expect("the first call says that no state file exists", "no state file" in output, output)
        history = loop_history.read_lines(fake.build_dir)
        tests_line = history[0].get("tests") if history else None
        counts = tests_line if isinstance(tests_line, dict) else {}
        expect("a call appends one line to the loop history, with the tests and with no build after --no-build",
               len(history) == 1 and history[0]["build"] is None and counts["failed"] == 1
               and counts["selected"] == counts["passed"] + 1 + counts["skip_code"] + counts["not_run"]
               and history[0]["jobs"] == proc.DEFAULT_JOBS, output)
        expect("a test that gave its skip code counts apart from the disabled test, which did not run",
               counts.get("skip_code") == 1 and counts.get("not_run") == 1
               and "1 failed, 1 gave their skip code, 1 did not run." in output, output)
        state_dir = fake.build_dir / STATE_DIRECTORY
        expect("a test with fewer dependencies than the jobs runs in the ctest run of its dependencies",
               " layers, with " not in output and not (state_dir / "run-1.txt").exists(), output)
        # The PATH of the first call.  The next call then sees a different environment again.
        status, output = fake.call("-j", "2", path=f"{wrong}:{os.environ.get('PATH', '')}")
        merged = ctest_reader.results(state_dir / "junit.xml")
        expect("a wide test runs in a second ctest run, and junit.xml holds the tests of the two runs",
               "2 layers, with " in output
               and (state_dir / "run-1.txt").read_text() == "census_reader\ndisabled_test\n"
               and merged.get("census_reader") is ctest_reader.TestStatus.RUN
               and merged.get("neg_fixture") is ctest_reader.TestStatus.RUN
               and merged.get("exe_bad") is ctest_reader.TestStatus.FAIL
               and not sorted(state_dir.glob("junit-*.xml")), output)

        # The first call had a different PATH, which the environment of each executable test holds.
        status, output = fake.call()
        expect("a different PATH makes each executable test run", fake.skipped() == [], output)
        status, output = fake.call()
        expect("an unchanged tree skips exactly the passed executable tests",
               status == 1 and sorted(fake.skipped()) == ["exe_diagnostic", "exe_launched", "exe_named", "exe_ok"],
               output)
        expect("the summary gives the count of skipped tests and the reason",
               f"4 tests skipped, because {REASON_SKIPPED}" in output, output)

        fake.plant_registry(20)
        status, output = fake.call()
        expect("a changed registry of the test launcher makes a launched test run", "exe_launched" not in
               fake.skipped() and "exe_ok" in fake.skipped(), output)
        status, output = fake.call()
        expect("the launched test is skipped again after its pass", "exe_launched" in fake.skipped(), output)
        (fake.source_dir / "utils" / "ledgers" / "step-memory.txt").write_text(
            "# a planted ledger\nformat 1\nrule step-memory\n- | test | 9 | exe_other | a planted reason\n")
        status, output = fake.call()
        expect("a new ledger of the test launcher makes a launched test run", "exe_launched" not in
               fake.skipped() and "exe_ok" in fake.skipped(), output)
        status, output = fake.call()
        (fake.source_dir / "utils" / "ledgers" / "python-lint.txt").write_text("# a ledger of a different rule\n")
        status, output = fake.call()
        expect("a ledger of a rule that the test launcher does not read leaves a launched test skipped",
               "exe_launched" in fake.skipped(), output)

        dropped = (("PLANTED_HOST_VARIABLE", "1"),)
        status, output = fake.call(variables=dropped)
        expect("a variable that the launcher drops leaves a launched test skipped, and runs a test with no launcher",
               "exe_launched" in fake.skipped() and "exe_named" not in fake.skipped(), output)
        status, output = fake.call(variables=(*dropped, ("CRUCIBLE_PLANTED_VARIABLE", "1")))
        expect("a variable that the launcher keeps makes a launched test run", "exe_launched" not in fake.skipped(),
               output)
        status, output = fake.call()
        status, output = fake.call()
        expect("the environment of the shell again skips each passed test",
               "exe_launched" in fake.skipped() and "exe_named" in fake.skipped(), output)

        with open(fake.build_dir / "bin" / "ok", "ab") as handle:
            handle.write(b"\0")
        status, output = fake.call()
        expect("a changed executable runs again", "exe_ok" not in fake.skipped(), output)
        expect("another test stays skipped", "exe_named" in fake.skipped(), output)

        shutil.copyfile(fake.build_dir / "bin" / "ok", fake.build_dir / "bin" / "ok.copy")
        os.replace(fake.build_dir / "bin" / "ok.copy", fake.build_dir / "bin" / "ok")
        (fake.build_dir / "bin" / "ok").chmod(0o755)
        status, output = fake.call()
        expect("an executable with the same bytes and a new time stays skipped", "exe_ok" in fake.skipped(), output)

        fake.golden.write_text("1,3\n")
        status, output = fake.call()
        expect("a changed data file that the ELF file names makes its test run", "exe_named" not in fake.skipped(),
               output)

        status, output = fake.call()
        expect("the test is skipped again after its pass", "exe_named" in fake.skipped(), output)
        fake.library.write_bytes(b"library two")
        status, output = fake.call()
        expect("a changed shared library in a named build directory makes the test run",
               "exe_named" not in fake.skipped(), output)

        fake.extra_argument = ' "--flag"'
        fake.write_tests()
        status, output = fake.call()
        expect("a changed test record makes the test run", "exe_ok" not in fake.skipped(), output)

        for name in ("exe_source_dir", "exe_fixtures", "exe_environment", "script_guard", "neg_fixture", "exe_bad",
                     "script_launched", "census_reader"):
            expect(f"{name} runs on each call", name not in fake.skipped(), output)
        expect("a source directory in an ELF file makes the test always run",
               "always: " in output and "which is not a file of the source tree" in output, output)

        # The caches are off for this call.  The shared store then skips no test.
        state_path = fake.build_dir / STATE_DIRECTORY / "state.json"
        state_path.write_text("{damaged")
        status, output = fake.call(variables=((cache_rule.ROOT_VARIABLE, cache_rule.OFF),))
        expect("a damaged state file makes each executable test run", fake.skipped() == [], output)
        expect("the script names the damaged state file", "is damaged" in output, output)

        status, output = fake.call()
        (fake.build_dir / "bin" / "ok").unlink()
        status, output = fake.call()
        expect("a missing executable runs and fails", "exe_ok" not in fake.skipped() and status == 1, output)
        state = json.loads(state_path.read_text())
        expect("a failed test gets no record", "exe_ok" not in state["passed"], output)
        expect("a disabled test gets no record", "disabled_test" not in state["passed"], output)

        lines_before = len(loop_history.read_lines(fake.build_dir))
        status, output = fake.call("--plan")
        expect("--plan runs no test", status == 0 and "tests selected" not in output, output)
        expect("--plan appends no line to the loop history",
               len(loop_history.read_lines(fake.build_dir)) == lines_before, output)

        # --only with an empty file selects no test.  These calls then run the build and no ctest.
        selects_none = Path(directory) / "selects-none.txt"
        selects_none.write_text("")
        level = (BUILD_PARALLEL_VARIABLE, "3")
        served = (jobserver.VARIABLE,
                  f"-j{proc.DEFAULT_JOBS} {lending.AUTH_PREFIX}{lending.FIFO_PREFIX}{directory}/jobserver")
        status, output = fake.call("--only", str(selects_none), variables=(level, served), should_build=True)
        expect("with a jobserver in MAKEFLAGS, the build gets no -j and no CMAKE_BUILD_PARALLEL_LEVEL",
               status == 0 and fake.build_words() == (["--build", str(fake.build_dir)], "unset"), output)
        status, output = fake.call("--only", str(selects_none), variables=(level,), should_build=True)
        private = heavy.host_pool().directory
        expect("with no jobserver, the run takes a lease of the slot pool, and the build obeys its jobserver: no -j and "
               "no CMAKE_BUILD_PARALLEL_LEVEL",
               status == 0 and fake.build_words() == (["--build", str(fake.build_dir)], "unset")
               and "memory: " in output, output)
        expect("the lease of the run is in the private pool of the self-test, not in the pool of the host",
               scratch.owner_of(private.name, heavy.PRIVATE_LABEL) is not None
               and any(private.glob("[0-9]" * heavy.SLOT_WIDTH)),
               str(private))
        # A parse build with no cmake in its cache.  Its parse then fails.  The fake tree also holds the red test
        # exe_bad.
        (fake.source_dir / "CMakePresets.json").write_text(PARSE_PRESETS_TEXT)
        parse_build = fake.source_dir / "build-syntax-x86-64"
        parse_build.mkdir()
        cmake.plant(parse_build, cache={"CRUCIBLE_SYNTAX_ONLY": ("BOOL", "ON")})
        kept = (fake.build_dir / STATE_DIRECTORY / "state.json").read_bytes()
        for words in ((), ("--only", str(selects_none))):
            status, output = fake.call(*words, should_build=True)
            expect("a unit that does not parse is the one failure of the call, with no red test and no pass on record",
                   status == 1 and "a unit of a parse build does not parse" in output
                   and "tests selected:" not in output
                   and (fake.build_dir / STATE_DIRECTORY / "state.json").read_bytes() == kept, output)
        # The same trees with the test that judges the parse builds.  A call then parses only when it selects that test.
        tests_file = fake.build_dir / "CTestTestfile.cmake"
        tests_file.write_text(f'{tests_file.read_text()}add_test([=[{PARSE_BUILDS_TEST}]=] "{shutil.which("true")}")\n')
        names_other, names_judge = Path(directory) / "names-other.txt", Path(directory) / "names-judge.txt"
        names_other.write_text("exe_named\n")
        names_judge.write_text(f"exe_named\n{PARSE_BUILDS_TEST}\n")
        for words, should_parse in ((("--only", str(names_other)), False), (("--labels", "no_such_label"), False),
                                    (("--only", str(names_judge)), True)):
            status, output = fake.call(*words, "--all", should_build=True)
            expect(f"a call parses only when it selects the test of the parse builds: {words[0]}, {should_parse}",
                   status == int(should_parse)
                   and ("the script parses the parse build" in output) == should_parse, output)
        shutil.rmtree(parse_build)

        cmake.plant(fake.build_dir, cache={"CMAKE_HOME_DIRECTORY": str(fake.source_dir)})
        status, output = fake.call()
        expect("a cache that names no ctest gives exit code 2 and the reason",
               status == 2 and "has no entry CMAKE_CTEST_COMMAND" in output, output)


def missing_build_cases(expect: DetailedExpect) -> None:
    """Check the exit code of a call on a build directory that is not there."""
    status, output = proc.run(proc.Command([sys.executable, str(LOOP), "test", "/nonexistent/build"],
                                           timeout_s=proc.TOOL_S)).exit, ""
    expect("a missing build directory gives exit code 2", status == 2, output)


def configure_cases(expect: DetailedExpect) -> None:
    """Check the configure of a build directory with no CMake cache: only one that a preset of its tree names."""
    with tempfile.TemporaryDirectory(prefix="affected-configure-") as folder:
        root = Path(folder).resolve()
        presets = [{"name": "planted", "binaryDir": "${sourceDir}/build-planted"},
                   {"name": DEFAULT_PRESET, "binaryDir": "${sourceDir}/build"}]
        (root / heavy.PRESETS_FILE).write_text(json.dumps({"version": 6, "configurePresets": presets}), encoding="utf-8")
        program = testing.planted_program(
            root, "cmake", "import os, sys; open('calls', 'a').write(' '.join(sys.argv[1:]) + '\\n'); "
                           "sys.exit(os.path.exists('fail'))\n")
        calls = root / "calls"

        def configured(name: str) -> str:
            """Configure a build directory with the planted cmake, and return the text of its error, or ""."""
            try:
                configure_preset(root / name)
            except RunnerError as problem:
                return str(problem)
            return ""

        with mock.patch.object(cmake_pin, "pinned_program", lambda _name: program):
            is_quiet = configured("build-other") == "" and not calls.exists()
            expect("a build directory that no preset names gets no configure", is_quiet, "")
            words = {(): ("build", False), ("a",): ("build-planted", True), ("b", "--all"): ("build-planted", False),
                     ("c", "--labels", "bench"): ("build-planted", False), ("d", "--build-only"): ("build", True),
                     ("e",): ("build-other", False)}
            taken = {given: takes_build_only(root / name, option_parser().parse_args(list(given[1:])))
                     for given, (name, _is_only) in words.items()}
            expect("the build of a preset other than default runs only the tests that need it, unless the call names "
                   "tests", taken == {given: is_only for given, (_name, is_only) in words.items()}, str(taken))
            text = configured("build-planted")
            found = calls.read_text(encoding="utf-8") if calls.exists() else ""
            expect("one that a preset names gets the configure of that preset", (text, found) == ("", "--preset planted\n"),
                   f"{text} {found}")
            (root / "build-planted").mkdir()
            (root / "build-planted" / heavy.CACHE_FILE).write_text("", encoding="utf-8")
            configured("build-planted")
            expect("one with a cache gets none", calls.read_text(encoding="utf-8") == found, "")
            (root / "build-planted" / heavy.CACHE_FILE).unlink()
            (root / "fail").write_text("", encoding="utf-8")
            text = configured("build-planted")
            expect("a configure that fails stops the call", "exit code 1" in text, text)


def keep_cases(expect: DetailedExpect) -> None:
    """Check the calls that keep a file of their measurements: a call of a person, and no planted one."""
    from assay.loop import runs

    with tempfile.TemporaryDirectory(prefix="affected-keep-") as folder:
        build = Path(folder, "tree", "build")
        record = cost_record.TestRecord("test_a", "passed", "test_a", 0, cost_record.Cost(1.0, 1.0, 0.0, 1.0, 1, 0.0, 1.0))
        cost_record.write(cost_record.test_record_file(build, "test_a"), record)
        kept = mock.Mock(return_value=None)
        trees = mock.patch.dict(globals(), {"read_trees": lambda _build: Trees(str(build.parent), str(build))})
        with mock.patch.object(runs, "write_run", kept), trees:
            keep_run(build, 0, 0)
            is_planted = kept.call_count == 0
            with testing.environment_variable(heavy.POOL_VARIABLE, None):
                keep_run(build, 0, 5)
        expect("a planted call keeps no measurement", is_planted, "")
        words = kept.call_args.args if kept.call_count == 1 else ()
        is_whole = bool(words) and words[2] == 5 and [row.name for row in words[4]] == ["test_a"]
        expect("a call of a person keeps its exit and its rows", is_whole, str(words))


def self_test(ctest: str) -> int:
    """Run each group of plants with `ctest` as the ctest of the fake build tree, and return 0 when each case holds.

    The groups run at the same time on the jobs of the test run (the groups at the same time of assay.core.testing).
    The longest groups come first.  They then start first.
    """

    def calls(expect: testing.Expect) -> None:
        """The calls on one fake build tree."""
        call_cases(ctest, detailed(expect))

    def guards(expect: testing.Expect) -> None:
        """The tests of the master guard."""
        guard_cases(ctest, detailed(expect))

    def traces(expect: testing.Expect) -> None:
        """The traced tests."""
        traced_cases(ctest, detailed(expect))
        sight_cases(ctest, detailed(expect))

    def units(expect: testing.Expect) -> None:
        """The functions of the module."""
        unit_cases(detailed(expect))

    def missing(expect: testing.Expect) -> None:
        """A build directory that is not there."""
        missing_build_cases(detailed(expect))
        keep_cases(detailed(expect))
        configure_cases(detailed(expect))

    def parses(expect: testing.Expect) -> None:
        """The parse builds."""
        parse_cases(detailed(expect))

    return testing.run("loop.affected", [], (calls, guards, traces, units, missing, parses))


# ── Main ───────────────────────────────────────────────────────────────────


def away_call(options: argparse.Namespace, ctest_arguments: Sequence[str]) -> away.Call:
    """Return the call for a second host: the words of this call with the paths of that host (the hosts).

    Raises:
        OSError: If the file of --only does not read
    """
    build_dir = options.build_dir.resolve()
    # A build directory that is not there yet has no git, so its tree is that of the directory above it.
    try:
        tree = git.toplevel(build_dir if build_dir.is_dir() else build_dir.parent)
        repo = git.common_dir(tree).parent
    except git.GitError:
        tree = repo = build_dir.parent
    build = os.path.relpath(build_dir, tree)

    def command(far_tree: str, given: str) -> list[str]:
        """Return the words of the call on the far host."""
        words = [sys.executable, os.path.join(far_tree, "utils", "bin", LOOP_MASTER), "test"]
        words += [os.path.join(far_tree, build), "--on", away.HERE, "--no-keep", "--jobs", str(options.jobs)]
        switches = {"--no-build": options.no_build, "--all": options.all, "--own-passes": options.own_passes,
                    "--build-only": options.build_only, "--parse-apart": options.parse_apart}
        words += [name for name, is_on in switches.items() if is_on]
        words += ["--only", given] if options.only is not None else []
        words += ["--labels", options.labels] if options.labels is not None else []
        return [*words, "--", *ctest_arguments]

    given = options.only.read_bytes() if options.only is not None else b""
    is_partial = options.only is not None or options.labels is not None
    return away.Call(str(repo), str(tree), build, options.jobs, command, given, not options.no_build,
                     is_partial=is_partial)


def option_parser() -> argparse.ArgumentParser:
    """Return the parser of the words before "--"."""
    parser = argparse.ArgumentParser(prog="loop test", description="Build, then run each test whose inputs changed.")
    parser.add_argument("build_dir", type=Path, nargs="?")
    parser.add_argument("-j", "--jobs", type=int, default=proc.DEFAULT_JOBS)
    parser.add_argument("--on", metavar="HOST", default=away.AUTO, help="the host of the call: auto for the least busy "
                                                                         "one, here, or the name of a build host")
    parser.add_argument("--no-build", action="store_true")
    parser.add_argument("--all", action="store_true")
    parser.add_argument("--own-passes", action="store_true", help="skip a test only for a pass in this build "
                                                                  "directory, and for no result of the shared store")
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--only", type=Path, default=None, help="a file with one test name on each line: the script "
                                                                "selects only those tests")
    parser.add_argument("--build-only", action="store_true", help="skip each test of the master guard that reads no "
                                                                  "build (THE TESTS THAT READ THE BUILD)")
    parser.add_argument("--parse-apart", action="store_true", help="parse no parse build, and skip the test that "
                                                                   "judges them: the caller judges them itself")
    parser.add_argument("--no-keep", action="store_true", help="keep no file of the measurements of the call")
    parser.add_argument("--labels", default=None, help="select only the tests with a label that REGEX matches in full")
    parser.add_argument("--ctest", help="the ctest of the fake build tree of --self-test; the default is the ctest "
                                        "of PATH, when it gives the pinned version")
    parser.add_argument("--self-test", action="store_true")
    return parser


def main(argv: list[str]) -> int:
    """Parse the arguments and run the subcommand or the self-test.

    Args:
        argv: The words after `loop test`, or --self-test and its words

    Returns:
        The exit status of the run or of the self-test
    """
    arguments = argv
    # Each argument after "--" goes to ctest unchanged.
    separator = arguments.index("--") if "--" in arguments else len(arguments)
    ctest_arguments = arguments[separator + 1:]
    parser = option_parser()
    options = parser.parse_args(arguments[:separator])
    if options.self_test:
        try:
            ctest = options.ctest or cmake_pin.pinned_program("ctest")
            # The self-test starts with an empty shared store, and it writes nothing into the store of the user.  Its
            # runs take their slots from a private pool, not from the pool of the host (the pool of assay.loop.heavy).
            with cache.scratch_root(), heavy.private_pool():
                return self_test(ctest)
        except (RunnerError, cmake_pin.PinError) as error:
            print(f"loop test --self-test: {error}")
            return 2
    if options.ctest:
        print("loop test: --ctest is only for --self-test.  The script runs the ctest of the build "
              "directory.")
        return 2
    if options.build_dir is None or options.jobs < 1:
        print("loop test: give a build directory, and give -j a positive number.")
        return 2
    try:
        only = frozenset(options.only.read_text(encoding="utf-8").split()) if options.only is not None else None
    except OSError as error:
        check_report.write_line(f"loop test: the file of --only cannot be read: {error}")
        return 2
    try:
        labels = re.compile(options.labels) if options.labels is not None else None
    except re.error as error:
        check_report.write_line(f"loop test: --labels takes a regular expression, not {options.labels!r}: {error}")
        return 2
    build_dir = options.build_dir.resolve()
    if not options.build_only and takes_build_only(build_dir, options):
        options.build_only = True
        check_report.write_line(f"loop test: {build_dir.name} is not the build of the preset {DEFAULT_PRESET}, so the "
                                "call leaves out each test that needs no build of its own.  --all runs each test")
    with contextlib.ExitStack() as stack:
        # A signal such as the SIGTERM of timeout(1) then stops the build and the tests as an interrupt of the
        # terminal does (the stop of a command of assay.loop.heavy).
        stack.enter_context(heavy.stop_signals_handled(signal.default_int_handler))
        if not options.plan:
            try:
                call = away_call(options, ctest_arguments)
                far_exit = stack.enter_context(away.called(call, options.on, ctest_arguments))
            except (AwayError, OSError) as error:
                print(f"loop test: {error}")
                return 2
            if far_exit is not None:
                return far_exit
        is_own = jobserver.client_path(os.environ) is None
        if not options.plan and is_own:
            try:
                share = stack.enter_context(heavy.step_leased(build_dir, min(options.jobs, heavy.SLICE)))
            except (jobserver.JobserverError, OSError) as error:
                print(f"loop test: the lease of the slot pool of the host fails: {error}")
                return 2
            if share is not None:
                os.environ[jobserver.VARIABLE] = share.server.makeflags
                stack.callback(os.environ.pop, jobserver.VARIABLE, None)
        started_ns = time.time_ns()
        try:
            status = run(build_dir, options.jobs, not options.no_build, options.all, options.plan, ctest_arguments,
                         only, options.build_only, labels, options.own_passes, options.parse_apart)
            if is_own and not options.no_keep and not options.plan:
                keep_run(build_dir, started_ns, status)
            return status
        except RunnerError as error:
            print(f"loop test: {error}")
            return 2
