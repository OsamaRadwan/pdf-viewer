"""Build an offline, disposable corpus. No test files or fonts go into the application."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sys
from PIL import Image, ImageDraw, ImageFont
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib import colors
from reportlab.lib.utils import ImageReader
from pypdf import PdfReader, PdfWriter
from pypdf.generic import (ArrayObject, BooleanObject, DictionaryObject, NameObject as N,
                           NumberObject, RectangleObject, DecodedStreamObject)

parser = argparse.ArgumentParser()
parser.add_argument("--out", type=Path, default=Path(".build/fixtures"))
parser.add_argument("--quick", action="store_true", help="Skip the 249 MiB scan")
args = parser.parse_args()
root = args.out.resolve()
root.mkdir(exist_ok=True, parents=True)
files = []
test_font = (Path(os.environ["WINDIR"]) / "Fonts" / "arial.ttf" if sys.platform == "win32"
             else Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"))
pdfmetrics.registerFont(TTFont("Embedded", str(test_font)))
ink, teal, pale = "#172E42", "#007567", "#E8F5F0"
def col(c, value):
    c.setFillColor(colors.HexColor(value))

def new(name, size=(612,792)):
    c = canvas.Canvas(str(root / name), pagesize=size, invariant=1, pageCompression=1)
    c.setTitle("Field guide to city trees")
    c.setAuthor("Viewer Test Lab")
    return c

def record(name, group, pages, expected):
    path = root / name
    with path.open("rb") as fp:
        sha = hashlib.sha256()
        for block in iter(lambda: fp.read(1024 * 1024), b""):
            sha.update(block)
        digest = sha.hexdigest()
    files.append(dict(name=name, group=group, pages=pages, bytes=path.stat().st_size, sha256=digest, expected=expected))
    print(name, path.stat().st_size, flush=True)

def guide(c, i, w=612, h=792, heading="A walk among trees"):
    c.saveState()
    c.scale(w/612,h/792)
    col(c,teal); c.setFont("Helvetica-Bold",10)
    c.drawString(54,735,"FIELD NOTES    /    URBAN ECOLOGY")
    c.drawRightString(556,735, f"CHAPTER   {i:02}")
    c.setStrokeColor(colors.HexColor("#C2D5D7")); c.line(54,720,556,720)
    col(c,ink); c.setFont("Times-Bold",36); c.drawString(53,660,heading)
    c.setFont("Helvetica",13)
    c.drawString(55,627,"A field guide to reading the canopy, one block at a time.")
    col(c,pale); c.roundRect(54,416,502,178,8,stroke=0,fill=1)
    for k in range(9):
        x = 90+53*k
        y = 461 + (k*11+i*3)%28
        radius = 21+(k*4+i)%15
        col(c,["#A2D0B5","#508D77","#2A6964","#78B99E"][k%4])
        c.ellipse(x-radius,y-6,x+radius,y+2*radius+14,stroke=0,fill=1)
        c.setLineWidth(2.4); c.setStrokeColor(colors.HexColor("#234D46"))
        c.line(x,433,x,y+radius+12); c.line(x,y+4,x+10,y+13); c.line(x,y+9,x-8,y+19)
    col(c,ink); c.setFont("Helvetica-Bold",17)
    c.drawString(54,369,"Look for small differences")
    c.setFont("Times-Roman",14)
    for y,line in enumerate([
        "Walk slowly beneath the branches and notice where the shade falls. A single",
        "street can hold a surprising range of leaf shapes, colors and textures.",
        "At the next corner, choose one tree. Look at the bark, the pattern of veins",
        "and the distance between the buds. Sketch what you see before moving on."
    ]):
        c.drawString(54,335-y*22,line)
    col(c,teal); c.setFont("Helvetica-Bold",11)
    c.drawString(54,202, f"Observation {i:04}"); c.drawRightString(556,202,"Canopy survey")
    c.setStrokeColor(colors.HexColor("#C2D5D7")); c.line(54,63,556,63)
    col(c,ink); c.setFont("Helvetica",10)
    c.drawString(54,43,"City trees"); c.drawRightString(556,43,str(i))
    c.restoreState()

def logbook(c, number, columns, rows, font):
    col(c,ink); c.setFont("Helvetica-Bold",20)
    c.drawString(45,727,"Street inventory")
    c.setFont("Helvetica",11); c.drawRightString(566,729,f"Observation {number:04}")
    species = ("Elm", "Pine", "Olive", "Fig", "Lime", "Oak", "Ash", "Cedar", "Maple")
    for colno in range(columns):
        x = 45 + (534//columns)*colno
        for row in range(rows):
            seq = (number-1)*columns*rows + colno*rows+row
            y = 686-row*(584//rows)
            c.setFont(font,8 if columns>2 else 10)
            col(c,ink if row%2==0 else teal)
            c.drawString(x,y,f"{seq+1:06}    {species[(seq*13)%len(species)]}")
            c.drawRightString(x+(502//columns)-8,y,f"{(seq*19)%37+3} ft")
    c.line(45,82,565,82)
    c.setFont("Helvetica",9); c.drawRightString(565,55,str(number))

def text_pdf(name,n):
    c = new(name)
    for i in range(1,n+1):
        if n in (5,30,100):
            cols,rows,font={5:(2,24,"Helvetica"),30:(2,38,"Courier"),100:(3,58,"Embedded")}[n]
            logbook(c,i,cols,rows,font)
        else:
            title={2:"The city in spring",3:"Where shade begins",8:"Autumn on foot",
                   12:"Winter branches",64:"Seeds in the street"}.get(n,"A walk among trees")
            guide(c,i,heading=title)
        if i == n: c.setFont("Helvetica",9); c.drawString(54,45 if n in (5,30,100) else 115,"End of trail")
        c.showPage()
    c.save()

for index,count in enumerate([1,2,3,5,8,12,20,30,64,100],1):
    name = "o02 دليل المدينة.pdf" if index == 2 else f"o{index:02}.pdf"
    text_pdf(name,count)
    record(name,"ordinary",count,"Physical page number and matching Observation NNNN. End of trail on last page.")

# Arabic presentation forms supply the visual shaping. Remap each glyph in the
# ToUnicode table to its original letter, leaving the PDF text order to PDFium.
c = new("m01-arabic.pdf")
guide(c,1)
c.setFont("Embedded",24)
c.drawRightString(555,128,"City guide   \ufe8e\ufe92\ufea3\ufeae\ufee3")
c.showPage(); c.save()
def rewrite(name, update):
    writer = PdfWriter(clone_from=str(root/name))
    update(writer)
    with (root/name).open("wb") as fp: writer.write(fp)
def remap(w):
    for font in w.pages[0]["/Resources"]["/Font"].get_object().values():
        font = font.get_object()
        if "/ToUnicode" not in font: continue
        stream = font["/ToUnicode"]
        data = stream.get_data()
        for source, target in zip("ﺎﺒﺣﺮﻣ","ابحرم"):
            data = data.replace(f"<{ord(source):04X}>".encode(),f"<{ord(target):04X}>".encode())
        obj = DecodedStreamObject(); obj.set_data(data)
        font[N("/ToUnicode")] = w._add_object(obj)
rewrite("m01-arabic.pdf",remap)
record("m01-arabic.pdf","mixed",1,f"Embedded {test_font.stem if sys.platform != 'win32' else 'Arial'}, City guide and Arabic مرحبا. Compare copy with engine order.")

def scan(width,height,page):
    img = Image.new("L",(width,height),248)
    pen = ImageDraw.Draw(img)
    font = ImageFont.truetype(str(test_font),width//22)
    pen.text((width//10,height//9),f"Scanned sheet   {page:02}",fill=29,font=font)
    pen.line((width//10,height//5,width*9//10,height//5),fill=60,width=3)
    for j in range(18):
        y = int(height*(.25 + j*.035))
        pen.rectangle((width//10,y,int(width*(.73+(j%5)*.032)),y+height//160),fill=97+j*4)
    return img
c = new("m02-mixed-scan.pdf")
c.drawImage(ImageReader(scan(700,930,1)),0,0,612,792)
c.showPage(); guide(c,2); c.showPage(); c.save()
record("m02-mixed-scan.pdf","mixed",2,"No text on page 1. Search continues to Observation 0002.")
c = new("m03-sizes.pdf")
for i,(w,h) in enumerate([(612,792),(842,595),(550,900),(300,300),(400,600)],1):
    c.setPageSize((w,h)); guide(c,i,w,h); c.showPage()
c.save()
def crop(w):
    w.pages[1].rotate(90); w.pages[2].cropbox = RectangleObject([30,42,510,861])
    w.pages[3].rotate(180); w.pages[4].rotate(270)
rewrite("m03-sizes.pdf",crop)
record("m03-sizes.pdf","mixed",5,"Alternating sizes, intrinsic 90/180/270, third page crop 480 x 819.")
c = new("m04-links.pdf")
for i in range(1,5):
    c.bookmarkPage(f"p{i}"); c.addOutlineEntry(f"Section {i}",f"p{i}",level=1 if i in (2,3) else 0)
    guide(c,i)
    if i == 1:
        c.setFont("Helvetica",13); col(c,teal)
        c.drawString(54,145,"Go to section four")
        c.linkRect("Internal","p4",(50,139,202,164),relative=0,thickness=0)
        c.drawString(230,145,"Web link")
        c.linkURL("https://example.org/guide?q=leaf",(225,139,304,164),thickness=0)
        c.drawString(355,145,"Blocked file link")
        c.linkURL("file:///C:/example.txt",(350,139,478,164),thickness=0)
    c.showPage()
c.save()
record("m04-links.pdf","mixed",4,"Two root bookmarks, two children. Internal to 4, https hover, disabled file action.")

c = new("m05-form.pdf")
guide(c,1,heading="Survey record")
c.setFont("Helvetica",11); c.drawString(54,159,"Recorded by")
c.acroForm.textfield(name="observer",value="Olive Grove",x=54,y=104,width=240,height=42,
                     fontName="Helvetica", fontSize=18, borderWidth=1, fillColor=colors.white,
                     textColor=colors.black, borderColor=colors.HexColor(teal), annotationFlags="print")
c.acroForm.checkbox(name="reviewed",checked=True,x=350,y=110,size=24, buttonStyle="check",
                     fillColor=colors.white, borderColor=colors.HexColor(teal),annotationFlags="print")
c.drawString(388,117,"Reviewed")
c.showPage(); c.save()
r = PdfReader(root/"m05-form.pdf")
assert r.get_fields()["observer"]["/V"] == "Olive Grove"
assert all("/N" in a.get_object()["/AP"] for a in r.pages[0]["/Annots"])
record("m05-form.pdf","mixed",1,"Olive Grove and a checked widget must appear when viewed and printed.")

c = new("m06-annot.pdf")
guide(c,1)
c.saveState()
for x,color in [(145,"#f68930"),(211,"#009ca3")]:
    col(c,color); c.setFillAlpha(.56); c.circle(x,135,48,fill=1,stroke=0)
c.restoreState()
c.showPage(); c.save()
def annot(w):
    stream = DecodedStreamObject()
    stream.set_data(b"q 0 0.4 0.35 rg 0 0 124 38 re f 1 1 1 rg 21 15 83 8 re f Q")
    stream.update({N("/Type"):N("/XObject"),N("/Subtype"):N("/Form"),N("/BBox"):RectangleObject([0,0,124,38])})
    a = DictionaryObject({N("/Type"):N("/Annot"),N("/Subtype"):N("/Stamp"),N("/F"):NumberObject(4),
        N("/Rect"):RectangleObject([360,115,484,153]),N("/AP"):DictionaryObject({N("/N"):w._add_object(stream)})})
    w.pages[0][N("/Annots")] = ArrayObject([w._add_object(a)])
rewrite("m06-annot.pdf",annot)
record("m06-annot.pdf","mixed",1,"Two overlapping translucent discs. Printable green stamp with a white bar.")

def protect(name,mask):
    writer = PdfWriter(clone_from=str(root/"o03.pdf"))
    writer.encrypt("leaf","owner-key",algorithm="RC4-128",permissions_flag=mask)
    with (root/name).open("wb") as f: writer.write(f)
protect("m07-protected.pdf",0xfffff0c0)
record("m07-protected.pdf","mixed",3,"Test password leaf. Copy and print blocked. Wrong passwords fail.")
protect("m08-lowres.pdf",0xfffff0d4)
record("m08-lowres.pdf","mixed",3,"Test password leaf. Copy allowed. Print resolution restricted.")

text_pdf("s01-long.pdf",2000)
record("s01-long.pdf","stress",2000,"End of trail only on final page. No persistent thumbnail growth.")
def large_scan(name):
    path = root / name
    # Stream uncompressed independent 300 dpi grayscale sheet images to disk.
    width,height,n = 2550,3300,31
    offsets = [0]
    with path.open("wb") as fp:
        def emit(s): fp.write(s.encode("ascii"))
        def begin(): offsets.append(fp.tell()); emit(f"{len(offsets)-1} 0 obj\n")
        def end(): emit("\nendobj\n")
        emit("%PDF-1.5\n")
        begin(); emit("<< /Type /Catalog /Pages 2 0 R >>"); end()
        kids = " ".join(f"{3+3*i} 0 R" for i in range(n))
        begin(); emit(f"<< /Type /Pages /Kids [{kids}] /Count {n} >>"); end()
        for i in range(n):
            k = 3+3*i
            begin()
            emit(f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /XObject << /Scan {k+1} 0 R >> >> /Contents {k+2} 0 R >>")
            end(); begin()
            emit(f"<< /Type /XObject /Subtype /Image /Width {width} /Height {height} /BitsPerComponent 8 /ColorSpace /DeviceGray /Length {width*height} >>\nstream\n")
            fp.write(scan(width,height,i+1).tobytes())
            emit("\nendstream"); end(); begin()
            command = "q 612 0 0 792 0 0 cm /Scan Do Q"
            emit(f"<< /Length {len(command)} >>\nstream\n{command}\nendstream"); end()
        pos = fp.tell()
        emit(f"xref\n0 {len(offsets)}\n0000000000 65535 f \n")
        for offset in offsets[1:]: emit(f"{offset:010} 00000 n \n")
        emit(f"trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{pos}\n%%EOF\n")
if not args.quick:
    large_scan("s02-scan.pdf")
    record("s02-scan.pdf","stress",31,"31 image-only 300 dpi sheets. No extractable page text.")
c = new("s03-poster.pdf",(14400,14400)); guide(c,1,14400,14400); c.showPage(); c.save()
record("s03-poster.pdf","stress",1,"200-inch square sheet. Pan at 800% without a full-page surface.")
c = new("s04-mixed.pdf")
for i in range(1,301):
    w,h = (835,595) if i%2 else (595,835)
    c.setPageSize((w,h)); guide(c,i,w,h); c.showPage()
c.save()
record("s04-mixed.pdf","stress",300,"Alternating portrait and landscape at each page.")
c = new("s05-vector.pdf")
for i in range(4):
    guide(c,i+1)
    c.setLineWidth(.15)
    for j in range(11000):
        c.setStrokeColorRGB(0,(j%71)/80,.52)
        c.line(54+(j%495),95,54+((j*17)%495),172)
    c.showPage()
c.save()
record("s05-vector.pdf","stress",4,"Dense vector bands below field notes. Exercise cooperative rendering.")
c = new("s06-mapping.pdf")
c.setFont("Symbol",26); c.drawString(60,730,"ABCDEF")
guide(c,1)
c.showPage(); c.save()
def mapping(w):
    for ref in w.pages[0]["/Resources"]["/Font"].get_object().values():
        f = ref.get_object()
        if f.get("/BaseFont") == "/Symbol":
            f.pop("/ToUnicode",None)
rewrite("s06-mapping.pdf",mapping)
record("s06-mapping.pdf","stress",1,"Unusual Symbol mapping with no ToUnicode. Reader must not infer missing text.")

for name, data in [("empty.pdf",b""),("truncated.pdf",(root/"o01.pdf").read_bytes()[:137]),
                   ("invalid.pdf",b"This is not a PDF.\n")]:
    (root/name).write_bytes(data)
    record(name,"negative",0,"Reject. Keep current view.")
writer = PdfWriter()
with (root/"zero-pages.pdf").open("wb") as f: writer.write(f)
record("zero-pages.pdf","negative",0,"No pages. Keep current view.")
def xfa(w):
    stream = DecodedStreamObject(); stream.set_data(b"<xdp:xdp xmlns:xdp='http://ns.adobe.com/xdp/'/>")
    w.root_object[N("/AcroForm")] = w._add_object(DictionaryObject({N("/XFA"):w._add_object(stream),N("/Fields"):ArrayObject()}))
    w.root_object[N("/NeedsRendering")] = BooleanObject(True)
(root/"unsupported-xfa.pdf").write_bytes((root/"o01.pdf").read_bytes())
rewrite("unsupported-xfa.pdf",xfa)
record("unsupported-xfa.pdf","negative",1,"Identify unsupported XFA, never execute it.")
security = (root/"m07-protected.pdf").read_bytes()
assert security.count(b"/Filter /Standard")==1
(root/"unsupported-security.pdf").write_bytes(security.replace(b"/Filter /Standard",b"/Filter /Obsolete"))
record("unsupported-security.pdf","negative",3,"Unsupported handler, distinct from a password challenge.")

# A malformed outline cannot trigger unbounded sibling or child traversal.
def outline_cycle(w):
    first=w.root_object["/Outlines"]["/First"]
    first[N("/Next")]=first.indirect_reference
    first[N("/First")]=first.indirect_reference
(root/"cyclic-outline.pdf").write_bytes((root/"m04-links.pdf").read_bytes())
rewrite("cyclic-outline.pdf",outline_cycle)
record("cyclic-outline.pdf","negative",4,"Page remains readable. Stop after encountering a repeated outline node.")

# Deliberately beyond the application's conservative 16 MiB geometry allowance.
c=new("text-limit.pdf",(5200,5200))
c.setFont("Courier",7)
for j in range(500):
    c.drawString(25,5160-j*10,"0123456789"*100)
c.showPage(); c.save()
record("text-limit.pdf","limit",1,"500,000 characters. Selection reports its allocation limit. A small preview can still render.")
(root/"manifest.json").write_text(json.dumps(files,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
