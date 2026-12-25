# PDF Viewer for Linux

**1.0.0-preview.3 · Linux x86-64 · English interface**

Read, search, print and edit local PDFs in a native Qt 6 window. The viewer uses the same PDFium revision and editing engine as the Windows build. It works offline. Each process opens one document.

## Install on Ubuntu or Debian

Open a terminal in the directory containing the package. APT installs the required desktop libraries and fonts.

```sh
sudo apt install ./PDFViewer-1.0.0-preview.3-linux-x86_64.deb
pdf-viewer
```

You can also launch **PDF Viewer** from the desktop application menu or choose it under **Open With**. The package installs its own files under `/usr` and leaves your PDF association preferences alone. To remove the installed program, use `sudo apt remove osamaradwan-pdf-viewer`.

## Run from the archive

Use a Linux x86-64 desktop with glibc 2.35 or later, Qt 6.2 or later, the Qt platform plugins for your desktop, Fontconfig, FreeType, FriBidi and DejaVu fonts. The archive includes its own PDFium library. On Ubuntu 22.04 and Debian 12 you can install the desktop dependencies with the following command.

```sh
sudo apt install libqt6widgets6 libqt6printsupport6 libqt6dbus6 qt6-qpa-plugins qt6-wayland \
  libfontconfig1 libfreetype6 libfribidi0 fonts-dejavu-core fonts-liberation2
```

Extract the whole directory. Keep `libpdfium.so` next to the program.

```sh
tar -xzf PDFViewer-1.0.0-preview.3-linux-x86_64.tar.gz
cd PDFViewer-1.0.0-preview.3-linux-x86_64
./pdf-viewer
./pdf-viewer "/home/me/Documents/City guide.pdf"
```

To check all three local archives together, run `sha256sum --check SHA256SUMS.txt` in their directory.

## Read a document

Drop a local PDF into the window or press **Ctrl+O**. Use **F4** for page thumbnails and bookmarks. **View → Appearance** follows the desktop color preference by default, using the desktop portal or Qt palette. Choose **Light** or **Dark** to override it. The paper, thumbnails and print output retain the PDF's colors.

| Action | Shortcut |
|---|---|
| Open, new window, close document | Ctrl+O, Ctrl+N, Ctrl+W |
| Reload, file information | F5, Alt+Enter |
| Enter a page, first or last page | Ctrl+G, Ctrl+Home, Ctrl+End |
| Previous or next page | Ctrl+Page Up, Ctrl+Page Down |
| Back or forward after a jump | Alt+Left, Alt+Right |
| Fit page, actual size, fit width | Ctrl+0, Ctrl+1, Ctrl+2 |
| Zoom, rotate view | Ctrl+wheel or Ctrl+Plus/Minus, Ctrl+R or Ctrl+Shift+R |
| Hand tool, full screen, help | H, F11, F1 |
| Search, next or previous match | Ctrl+F, F3, Shift+F3 |
| Select page text, copy | Ctrl+A, Ctrl+C with the page focused |
| Print, save a copy | Ctrl+P, Ctrl+S or Ctrl+Shift+S |

Search uses the PDF's text layer. Select **Edit → Read page text** for a selectable text window. Internal links jump to their destination. Web links open in your browser when clicked. Local file actions, scripts and XFA are disabled. Password, copying and printing restrictions are respected. Printing uses the current draft and physical page numbers. Choose the **Scaling** tab in the Qt print dialog to print at actual size. The default fits the printable area.

**File → Open recent** lets you turn on file history and resume on the last page. Both are off initially. Turning off history removes stored paths and positions. On a standard desktop, the app stores its settings in `~/.config/PDFViewer/PDF Viewer.conf`. File chooser and desktop history are managed separately by your desktop.

## Edit and save

Press **Ctrl+E**. Double-click a text object to change it, or choose **Add text** and click its starting position. Choose a font, point size and color, then press Enter. **Select** lets you drag existing text or images. Use F6 and Shift+F6 to cycle through objects, the arrow keys to move them and Delete to remove them. Hold Shift for a larger move.

**Highlight** marks a rectangle. **Draw** adds pen strokes. Use the color swatch and pen width controls to change their appearance. **Rotate page** changes the saved page. **Ctrl+R** rotates the view temporarily. **Delete page** keeps at least one page. **Ctrl+Z** and **Ctrl+Y** undo and redo edits. **Done** returns to reading with the draft still open.

Save to a separate filename. The viewer checks an edited copy before putting it into place. With no edits, it copies the open file byte for byte. An asterisk marks unsaved changes. Reopening the saved file starts a fresh history.

**Limits** include 2 GiB per PDF, 512 edits per draft and one line of up to 2,048 characters per text object. The viewer edits top-level text and image objects. It has no OCR, paragraph reflow, form filling or signature validation. Scans accept added text and marks. Complex scripts, missing glyphs and custom fonts may limit text changes. Signed and encrypted files stay read-only. Removing text, graphics or pages is unsuitable for secure redaction. Review links and bookmarks after deleting pages.

## Build from source

Start at the source root, one directory above `linux`. Use a Linux filesystem for the build directory. On Ubuntu 22.04 or Debian 12 install the following build tools.

```sh
sudo apt install build-essential cmake ninja-build pkg-config ca-certificates qt6-base-dev \
  qt6-qpa-plugins qt6-wayland libfontconfig1-dev libfreetype-dev libfribidi-dev fonts-dejavu-core
cmake -S linux -B .build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build .build/linux --parallel 3
.build/linux/pdf-viewer
```

CMake checks the SHA-256 of the [chromium/8206 Linux x64 archive](https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/8206/pdfium-linux-x64.tgz) before extraction. It verifies the library and build settings on each configuration. For an offline build, pass `-DPDFIUM_ROOT=/absolute/path/to/extracted/pdfium`. That directory must contain `include`, `lib/libpdfium.so`, `args.gn`, `VERSION`, `LICENSE` and `licenses`.

## Test and package

Use a separate test directory with space for the 249 MiB scan. These commands generate synthetic PDFs, exercise the reader and editor, drive the actual Qt window on a private X11 display at three scales and independently check the output with Poppler.

```sh
sudo apt install python3-venv poppler-utils xvfb xauth dbus-x11 openbox x11-utils desktop-file-utils
python3 -m venv .build/test-env
. .build/test-env/bin/activate
python3 -m pip install -r linux/tests/requirements.txt
bash linux/test.sh
bash linux/package.sh
```

For an additional Wayland desktop run on Ubuntu 22.04, install `weston` and `xdotool`, then run `TEST_WAYLAND=1 bash linux/test.sh`. This uses Weston inside the private X11 display. It sends no input to your own desktop.

The packaging script writes a Debian installer, portable archive, Linux source archive and checksums to `linux-dist/`. The first optional argument to either script changes the build directory. For packaging, the second argument changes the output directory. Nothing is uploaded. See [NOTICE.txt](NOTICE.txt) for third-party acknowledgments.
