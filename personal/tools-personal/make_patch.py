"""Writes personal.patch: a unified diff of the personal changes against the untouched release.

Usage: python -I tools-personal\\make_patch.py <release zip> <working source dir> <out patch>
Example:
  python -I tools-personal\\make_patch.py upstream-v0.4.0\\src.zip upstream-v0.4.0\\sims2-0.4.0 personal-v0.4.0.patch

Only text sources are compared (mod/core, docs/manual, build files); mod/out is skipped.
"""
import difflib
import sys
import zipfile
from pathlib import Path

EXTS = {".cpp", ".h", ".md", ".bat", ".cmd", ".py", ".def"}


def main() -> int:
    zip_path, work_dir, out_path = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    with zipfile.ZipFile(zip_path) as z:
        names = [n for n in z.namelist() if not n.endswith("/")]
        prefix = names[0].split("/", 1)[0] + "/"  # the archive's top folder, e.g. sims2-0.4.0/
        original = {}
        for n in names:
            rel = n[len(prefix):]
            if Path(rel).suffix.lower() in EXTS and not rel.startswith("mod/out/"):
                original[rel] = z.read(n).decode("utf-8", errors="replace").replace("\r\n", "\n")
    current = {}
    for p in work_dir.rglob("*"):
        rel = p.relative_to(work_dir).as_posix()
        if p.is_file() and p.suffix.lower() in EXTS and not rel.startswith("mod/out/"):
            current[rel] = p.read_bytes().decode("utf-8", errors="replace").replace("\r\n", "\n")
    out = []
    for rel in sorted(set(original) | set(current)):
        a, b = original.get(rel, ""), current.get(rel, "")
        if a == b:
            continue
        out.extend(difflib.unified_diff(a.splitlines(keepends=True), b.splitlines(keepends=True),
                                        fromfile="a/" + rel, tofile="b/" + rel))
    out_path.write_text("".join(out), encoding="utf-8")
    print(f"{out_path}: {sum(1 for l in out if l.startswith('+++'))} files changed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
