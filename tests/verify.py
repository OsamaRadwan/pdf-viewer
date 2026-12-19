"""Confirm corpus hashes and compare display and print rasters with Poppler."""
from pathlib import Path
import hashlib
import json
import subprocess
import numpy as np
from PIL import Image, ImageFilter
from pypdf import PdfReader

out = Path(".build")
fixtures = out / "fixtures"
manifest = json.loads((fixtures/"manifest.json").read_text(encoding="utf-8"))
for entry in manifest:
    path = fixtures / entry["name"]
    with path.open("rb") as fp:
        assert hashlib.file_digest(fp,"sha256").hexdigest() == entry["sha256"], path
    assert path.stat().st_size == entry["bytes"]
print(f"Source hashes unchanged for {len(manifest)} files")
def poppler(path, number=1, label=None, size=None):
    base = out / ("ref-" + (label or path.stem) + "-" + str(number))
    args = ["pdftoppm", "-f", str(number), "-l", str(number), "-singlefile", "-png", "-r", "72"]
    if size:
        args.extend(["-scale-to-x",str(size[0]),"-scale-to-y",str(size[1])])
    subprocess.run([*args,str(path),str(base)],check=True,capture_output=True)
    return Image.open(base.with_suffix(".png")).convert("RGB")
def array(image):
    return np.asarray(image.convert("RGB"),dtype=np.float32)

def check_edits():
    # Read the release app's files with two separate PDF implementations.
    original = array(poppler(fixtures/"o01.pdf",label="original-guide"))
    for name, heading, extra in [
        ("edit-guide", "An edited field guide", "New searchable text"),
        ("edit-ui", "City trees in winter", "Field visit approved"),
    ]:
        path = out / (name + ".pdf")
        doc = PdfReader(path)
        assert len(doc.pages) == 1
        text = doc.pages[0].extract_text()
        assert heading in text and extra in text and "A walk among trees" not in text
        assert "Look for small differences" in text and "Observation 0001" in text
        image = array(poppler(path))
        assert image.shape == original.shape == (792,612,3)
        delta = np.max(np.abs(original-image),axis=2)
        assert (delta[89:143] > 40).sum() > 400
        red,green,blue = np.moveaxis(image[401:433,50:285],2,0)
        assert ((red > 215) & (green > 195) & (blue < 190)).sum() > 1500
        red,green,blue = np.moveaxis(image[597:690,354:483],2,0)
        assert ((blue-red > 85) & (blue-green > 45)).sum() > 45
        delta[89:143] = delta[395:447] = delta[596:705] = 0
        assert (delta > 40).sum() < 50, name
        print(f"PASS {name}: text removal and replacement, selectable addition, visible highlight and ink, unrelated pixels preserved")
    for filename,expected in [
        ("edit-unicode.pdf","مرحبا بالعالم"),
        ("edit-unicode-again.pdf","مرحبا بالعالم"),
        ("edit-unicode-change.pdf","أهلا وسهلا"),
    ]:
        page = PdfReader(out/filename).pages[0]
        text = page.extract_text()
        assert expected in text and "Café déjà vu" in text, (filename, text[-60:])
        rendered = array(poppler(out/filename))
        assert (rendered[617:690,322:509,0] < 100).sum() > 70
    pages = PdfReader(out/"edit-pages.pdf").pages
    assert [p.rotation for p in pages] == [0,90,180,270]
    assert [int(pages[1].cropbox.width), int(pages[1].cropbox.height)] == [480,819]
    for page,n in zip(pages,(1,3,4,5),strict=True):
        text = page.extract_text()
        assert f"Observation {n:04}" in text and "Marker" in text
    scan = array(poppler(fixtures/"m02-mixed-scan.pdf",label="before-image"))
    moved = array(poppler(out/"edit-image.pdf"))
    removed = array(poppler(out/"edit-remove.pdf"))
    assert np.all(moved[:29] == 255) and np.all(moved[:,:40] == 255)
    assert np.mean(np.abs(scan[:-32,:-43]-moved[32:,43:])) < 9
    assert np.all(removed == 255)
    assert PdfReader(out/"edit-m05-form.pdf").get_fields()["observer"]["/V"] == "Olive Grove"
    assert len(PdfReader(out/"edit-m06-annot.pdf").pages[0]["/Annots"]) == 1
    links = PdfReader(out/"edit-m04-links.pdf")
    assert len(links.pages[0]["/Annots"]) == 3 and links.outline[0].title == "Section 1"
    strokes = array(poppler(out/"edit-strokes.pdf"))
    for i in range(12):
        x = int((.125+i*.035)*612)
        region = strokes[621:679,x-2:x+16]
        assert (region[:,:,2]-region[:,:,0] > 80).sum() > 30, i
    before = array(poppler(out/"worker-print.pdf"))
    after = array(poppler(out/"worker-edited-print.pdf"))
    assert before.shape == after.shape
    assert (after[:,:,0]-after[:,:,1] > 110).sum() > (before[:,:,0]-before[:,:,1] > 110).sum()+70
    print("PASS edited Unicode, repeated saves, Arabic ligatures, rotated crops, page deletion, moved and removed images, forms, stamp, links and outline")

check_edits()

def comparison(expected, actual):
    # Compare ink by region in addition to the whole image mean. Minor differences
    # at glyph edges are expected from different rasterizers.
    assert expected.size == actual.size, (expected.size,actual.size)
    e = array(expected.filter(ImageFilter.GaussianBlur(.8)))
    a = array(actual.filter(ImageFilter.GaussianBlur(.8)))
    mean = float(np.abs(e-a).mean())
    assert mean<6, mean
    return round(mean,3)
def dark(image, rect):
    return int((array(image.crop(rect)).mean(axis=2)<130).sum())
def appearances(image, i):
    if i==14:
        assert dark(image,(65,654,211,676))>140, "form text missing"
        assert dark(image,(353,661,372,680))>20, "checkbox missing"
    if i==15:
        assert dark(image,(365,642,479,651))>550, "stamp missing"
        a = array(image)
        assert a[654,181,1]<200 and a[654,181,2]<200, "transparency missing"
    if i==10:
        assert dark(image,(505,635,558,673))>65, "Arabic glyphs missing"
summary=[]
for i in [0,10,11,12,13,14,15]:
    actual = Image.open(out/f"render-{i}.bmp").convert("RGB")
    path = fixtures / manifest[i]["name"]
    expected = poppler(path,label=f"screen-{i}",size=actual.size)
    mae = comparison(expected,actual)
    appearances(actual,i)
    summary.append(dict(test=path.name,kind="display",mean_absolute_rgb=mae))
    print(path.name,mae)
for name,pages in [("print-copies",2),("print-ranges",3),("print-all",5),("print-current",1),
                   ("print-stamp",1),("print-low-res",1),("worker-print",1),("feedback-print",4)]:
    path = out/(name+".pdf")
    reader = PdfReader(path)
    assert len(reader.pages)==pages
    for k,page in enumerate(reader.pages,1):
        raster = poppler(path,k)
        assert dark(raster,(0,0,raster.width,raster.height))>500
        if name in ("print-ranges","print-current"):
            same_sheet = 4 if name=="print-current" else k
            all_pages = poppler(out/"print-all.pdf",same_sheet)
            assert comparison(all_pages,raster)<.2, "selected print page differs from all-pages job"
        if name=="print-low-res":
            widths=[obj.get_object().get("/Width",0) for obj in page["/Resources"]["/XObject"].values()]
            assert widths and max(widths)<=1275
        if name in ("print-copies","print-stamp","worker-print"):
            idx=15 if name=="print-stamp" else 14
            appearances(raster,idx)
            reference=poppler(fixtures/manifest[idx]["name"],label="print-source-"+str(idx))
            mae=comparison(reference,raster)
            summary.append(dict(test=path.name,page=k,kind="print",mean_absolute_rgb=mae))
            print(path.name,k,mae)
    print(name,pages,"sheet(s)")
assert not (out/"print-cancel.pdf").exists() or (out/"print-cancel.pdf").stat().st_size==0
(out/"comparison.json").write_text(json.dumps(summary,indent=2)+"\n",encoding="utf-8")
print("PASS reference comparisons, printed copies, range page count, form values, stamp, low resolution and canceled output")
