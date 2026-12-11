"""merge_driver — write the configuration of the merge driver of git into the shared configuration of the repository.

`setup install merge-driver` calls configure().  .gitattributes gives the
attribute merge=crucible-rows to the ledgers, the registry, the mint
inventory and the walk list.  This module writes the two keys of that
driver into the configuration of the main work tree, which each linked work
tree of the repository shares:

    merge.crucible-rows.name    the rows of a generated file by their keys
    merge.crucible-rows.driver  PYTHON MAIN/utils/bin/loop merge-file %O %A %B %P %S %X %Y

PYTHON is the interpreter of the setup, and MAIN is the main work tree.  So
a rebase in any work tree runs the driver of the main work tree, as the
gate runs the code of the main work tree (the driver of assay.loop.merge).
The module also removes the section merge.ledger of an earlier driver.  A
second call writes nothing, and it prints the same two keys.
"""

import shlex
import sys
from pathlib import Path

from assay.core import git

# The name of the driver in .gitattributes, its two keys, and the section of the earlier driver.
DRIVER = "crucible-rows"
NAME_KEY = f"merge.{DRIVER}.name"
DRIVER_KEY = f"merge.{DRIVER}.driver"
NAME = "the rows of a generated file by their keys"
OLD_SECTION = "merge.ledger"
# The master of the driver in a work tree, and the words that git gives it.
MASTER = Path("utils/bin/loop")
DRIVER_WORDS = "merge-file %O %A %B %P %S %X %Y"


def driver_command(main_tree: Path, python: str) -> str:
    """Return the command of the driver: the interpreter and the master of the main work tree, with its words."""
    return f"{shlex.quote(python)} {shlex.quote(str(main_tree / MASTER))} {DRIVER_WORDS}"


def main_tree_of(root: Path) -> Path:
    """Return the main work tree of the repository of a work tree: the folder of its common git directory.

    Raises:
        git.GitError: If root is not in a git work tree
    """
    return git.common_dir(root).parent


def configure(root: Path, python: str = sys.executable) -> list[str]:
    """Write the two keys of the driver into the shared configuration, remove the earlier driver, and give the lines.

    The function writes a key only when its value differs, so a second call writes nothing.  Each line names one key,
    its value, and whether the call wrote it.  Complexity: five git commands.

    Raises:
        git.GitError: If git cannot read or write the configuration
    """
    main_tree = main_tree_of(root)
    lines: list[str] = []
    if git.run_any_exit(main_tree, "config", "--get-regexp", rf"^{OLD_SECTION}\.").exit == 0:
        git.run(main_tree, "config", "--remove-section", OLD_SECTION)
        lines.append(f"removed the section {OLD_SECTION} of the earlier driver")
    for key, value in ((NAME_KEY, NAME), (DRIVER_KEY, driver_command(main_tree, python))):
        found = git.run_any_exit(main_tree, "config", "--get", key)
        if found.exit == 0 and found.out.rstrip("\n") == value:
            lines.append(f"{key} = {value} (already written)")
            continue
        git.run(main_tree, "config", key, value)
        lines.append(f"{key} = {value} (written)")
    return lines
