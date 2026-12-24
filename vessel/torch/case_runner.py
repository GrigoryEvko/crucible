"""The run of the named cases of a test of the adapter.

A test with many cases takes the names of some cases as its arguments, so a
person can run one of them alone.  A name that is no case is an error: else a
wrong name runs nothing, and the test says that each of its 0 cases passed.
"""

from __future__ import annotations

import gc
from collections.abc import Callable, Mapping, Sequence


def run_cases(test: str, cases: Mapping[str, Callable[[], list[str]]], names: Sequence[str],
              errors: tuple[type[Exception], ...] = ()) -> int:
    """Run the named cases of a test, or each case for no name, and print each problem one time.

    The garbage collection after each case ends the models of the case, so no
    case meets the plans of the one before it.

    Args:
        test: The name of the test, for its last line
        cases: Each case, which gives one line for each problem
        names: The names of the cases to run, or none for each case
        errors: The classes of the errors that are a problem of a case.  An
            error of another class ends the test

    Returns:
        0 when no case has a problem and each name is a case, else 1
    """
    unknown = sorted(set(names) - cases.keys())
    if unknown:
        print(f"  FAIL: no case has the name {unknown}, and the cases are {list(cases)}", flush=True)
        return 1
    chosen = [name for name in cases if not names or name in names]
    has_problem = False
    for name in chosen:
        try:
            problems = cases[name]()
        except errors as error:
            problems = [f"raises {type(error).__name__}: {error}"]
        for problem in dict.fromkeys(problems):
            has_problem = True
            print(f"  FAIL: {name}: {problem}", flush=True)
        gc.collect()
    if not has_problem:
        print(f"{test}: each of the {len(chosen)} cases passed", flush=True)
    return int(has_problem)
