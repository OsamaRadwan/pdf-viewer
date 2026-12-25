"""Independently inspect saved PDFs with Poppler and recheck all original bytes."""
import hashlib
import json
import re
import subprocess
from pathlib import Path


root = Path(".build")
source = root / "fixtures"


def run(*command):
    return subprocess.check_output(command, encoding="utf-8")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def text(name):
    return run("pdftotext", root / name, "-")


def pages(name):
    info = run("pdfinfo", root / name)
    return int(re.search(r"^Pages:\s*(\d+)", info, re.MULTILINE)[1])


cases = json.loads((source / "manifest.json").read_text("utf-8"))
for item in cases:
    digest = hashlib.sha256()
    with (source / item["name"]).open("rb") as document:
        for chunk in iter(lambda: document.read(1024 * 1024), b""):
            digest.update(chunk)
    check(digest.hexdigest() == item["sha256"], f"Original changed: {item['name']}")
print(f"PASS original SHA-256 for all {len(cases)} test files")

for name, count in {"edit-pages.pdf": 4, "edit-image.pdf": 2, "edit-remove.pdf": 2,
                    "mixed.pdf": 5, "current.pdf": 1, "ranges.pdf": 3, "low.pdf": 1,
                    "form.pdf": 1, "annotations.pdf": 1}.items():
    check(pages(name) == count, f"Wrong page count for {name}")
edited = text("gui-edited.pdf")
check("An edited field guide" in edited and "A walk among trees" not in edited, "Title edit")
check("Café déjà vu" in edited, "Accented text after UI editing")
check("مرحبا بالعالم" in text("edit-unicode.pdf"), "Embedded Arabic font")
check("أهلا وسهلا" in text("edit-unicode-change.pdf"), "Replacing Arabic text")
check(re.findall(r"Observation (\d+)", text("edit-pages.pdf")) == ["0001", "0003", "0004", "0005"],
      "Unexpected page order after deletion")
print("PASS Poppler read edited text, Unicode, page order and print page counts")

def render_first(name):
    return subprocess.check_output(["pdftoppm", "-singlefile", "-r", "72", root / name])


before = render_first("print-before.pdf")
marked = render_first("print-draft.pdf")
check(len(before) == len(marked) and sum(a != b for a, b in zip(before, marked)) > 10000,
      "Printing did not include the unsaved highlight")
print("PASS unsaved changes are visible in printed output")

for name, maximum in [("low.pdf", 150), ("form.pdf", 300), ("ranges.pdf", 300)]:
    rows = run("pdfimages", "-list", root / name).splitlines()[2:]
    resolution = [int(s) for row in rows for s in row.split()[12:14]]
    check(resolution and 0 < min(resolution) <= max(resolution) <= maximum, f"Resolution limit for {name}")
    print(f"PASS {name} up to {max(resolution)} dpi")
