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
