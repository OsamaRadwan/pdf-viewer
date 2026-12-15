PDF Viewer 1.0.0-preview.2
Third-party acknowledgments

The portable build includes the unmodified Windows x64 PDFium library,
version 161.0.8206.0 from the chromium/8206 PDFium binary release.
https://github.com/bblanchon/pdfium-binaries/releases/tag/chromium/8206

PDFium/LICENSE covers the binary package. PDFium/licenses/pdfium.txt
and the other files under PDFium/licenses contain the engine and
component notices supplied with that package. PDFium/VERSION and
PDFium/args.gn identify the build.

This software is based in part on the work of the FreeType Team.
This software is based in part on the work of the Independent JPEG Group.

The viewer was compiled with GCC 16.2.0 from w64devkit 2.12.0.
It includes statically linked C++ and MinGW-w64 runtime code.
See COPYING.MinGW-w64-runtime.txt, GCC-COPYING.RUNTIME.txt and
GCC-COPYING3.txt in this directory.
https://github.com/skeeto/w64devkit/releases/tag/v2.12.0
https://gcc.gnu.org/releases.html
