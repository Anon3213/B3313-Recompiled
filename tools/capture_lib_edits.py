"""Write the edits in the lib trees beyond N64Recomp-browser's patches and runtime-patches/, as lib-patches/.

The build takes rt64, N64ModernRuntime and RecompFrontend (with plume, hlslpp and N64Recomp inside them) at the
commits this repository pins, with N64Recomp-browser's patches applied when it configures (apply.cmake), then
runtime-patches/, then lib-patches/ (CMakeLists.txt). lib-patches/ holds edits made by hand in the checkouts: after
editing one, run this. For each project it diffs the checkout as it is (untracked files included) against its pinned
commit with what apply.cmake put in (the copy it keeps in the checkout's git dir) and the runtime patches applied, and
writes what is left over as <project>.patch. Nothing in the checkouts changes: the work is done in index files of its
own, in a temporary folder.

Usage: capture_lib_edits.py [--lib <folder holding the projects>] [--runtime-patches <folder>] [--out <folder>]
"""

import argparse
import os
import subprocess
import tempfile
from pathlib import Path

# This repository: the folder above this script's.
REPO = Path(__file__).resolve().parent.parent

# Project name (as N64Recomp-browser's patches.txt names it), its folder under lib/.
PROJECTS = [
    ("rt64", "rt64"),
    ("plume", "rt64/src/contrib/plume"),
    ("hlslpp", "rt64/src/contrib/hlslpp"),
    ("N64ModernRuntime", "N64ModernRuntime"),
    ("N64Recomp", "N64ModernRuntime/N64Recomp"),
    ("RecompFrontend", "RecompFrontend"),
]


def git_bytes(tree: Path, *args: str, index: Path | None = None) -> bytes:
    """What git prints for `args` in `tree`, with `index` as its index file if one is given; stops if git fails."""
    env = dict(os.environ)
    if index is not None:
        env["GIT_INDEX_FILE"] = str(index)
    result = subprocess.run(["git", *args], cwd=tree, env=env, capture_output=True, check=False)
    if result.returncode != 0:
        message = f"git {' '.join(args)} in {tree} failed:\n{result.stderr.decode(errors='replace')}"
        raise SystemExit(message)
    return result.stdout


def git(tree: Path, *args: str, index: Path | None = None) -> str:
    """What git prints for `args` in `tree`, as text."""
    return git_bytes(tree, *args, index=index).decode("utf-8", errors="surrogateescape")


def tree_with(tree: Path, index: Path, patches: list[Path]) -> str:
    """The pinned commit with the patches applied, as a tree object."""
    git(tree, "read-tree", "HEAD", index=index)
    for patch in patches:
        # A patch checked out with CRLF line ends (core.autocrlf) applies to a CRLF checkout, as the build applies it,
        # but not to the index, which holds LF: it is applied with LF ends here.
        lf = index.with_name(patch.name)
        lf.write_bytes(patch.read_bytes().replace(b"\r\n", b"\n"))
        git(tree, "apply", "--cached", "--whitespace=nowarn", str(lf), index=index)
    return git(tree, "write-tree", index=index).strip()


def working_tree(tree: Path, index: Path) -> str:
    """The checkout's files as they are, untracked ones too, as a tree object."""
    git(tree, "read-tree", "HEAD", index=index)
    git(tree, "add", "-A", "--", ".", index=index)
    return git(tree, "write-tree", index=index).strip()


def changed(tree: Path, old: str, new: str) -> list[str]:
    """The files that differ between two tree objects, a `<status> <path>` line each."""
    return git(tree, "diff", "--name-status", "--ignore-submodules=all", old, new).splitlines()


def main() -> None:
    """Write each project's edits left over as lib-patches/<project>.patch, and say what each layer of patches holds."""
    parser = argparse.ArgumentParser(description=(__doc__ or "").splitlines()[0])
    parser.add_argument("--lib", type=Path, default=REPO / "lib")
    parser.add_argument("--runtime-patches", type=Path, default=REPO / "runtime-patches")
    parser.add_argument("--out", type=Path, default=REPO / "lib-patches")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory() as scratch:
        index = Path(scratch) / "index"
        for name, folder in PROJECTS:
            # Resolved: a checkout reached through a link (a junction) is not a git checkout to git.
            tree = (args.lib / folder).resolve()
            pinned = git(tree, "rev-parse", "HEAD").strip()
            stamp = Path(
                git(
                    tree, "rev-parse", "--path-format=absolute", "--git-path", f"n64recomp-browser-{name}.patch"
                ).strip()
            )
            browser = [stamp] if stamp.exists() else []
            runtime = sorted(args.runtime_patches.glob(f"{name}-*.patch"))
            web = tree_with(tree, index, browser)
            expected = tree_with(tree, index, browser + runtime)
            actual = working_tree(tree, index)

            # The patch as N64Recomp-browser ships it should give what apply.cmake put in; if it does not (a three-way
            # merge was needed), the copy in the git dir is the only record of it.
            shipped = args.lib / "N64Recomp-browser" / "patches" / f"{name}.patch"
            try:
                same = tree_with(tree, index, [shipped]) == web
            except SystemExit:
                same = False

            print(f"== {name} ({folder}) at {pinned[:7]}")
            print(
                f"   N64Recomp-browser's patch: {len(changed(tree, pinned, web))} files"
                f"{'' if browser else ' (none applied)'}, "
                f"{'the same as' if same else 'DIFFERENT from'} patches/{shipped.name} applied plainly"
            )
            for patch in runtime:
                print(f"   {patch.name}: {', '.join(line.split(chr(9))[-1] for line in changed(tree, web, expected))}")
            left = changed(tree, expected, actual)
            target = args.out / f"{name}.patch"
            if left:
                diff = git_bytes(tree, "diff", "--binary", "--ignore-submodules=all", expected, actual)
                target.write_bytes(diff)
                print(f"   left over, in {target.name}:")
                for line in left:
                    print(f"     {line}")
            else:
                target.unlink(missing_ok=True)
                print("   nothing left over")


if __name__ == "__main__":
    main()
