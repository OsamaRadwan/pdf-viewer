#!/usr/bin/env bash
# Run with bash on Linux. No root access or system installation needed.
set -euo pipefail
export LC_ALL=C.UTF-8
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
root=$(dirname -- "$here")
build=$(realpath -m -- "${1:-$root/.build/linux}")
out=$(realpath -m -- "${2:-$root/linux-dist}")
version=1.0.0-preview.3
name="PDFViewer-$version-linux-x86_64"
source="PDFViewer-$version-linux-source"
package=osamaradwan-pdf-viewer
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-1798156800}"
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
mkdir -p "$out"
if ! grep -q '^CMAKE_BUILD_TYPE:STRING=Release$' "$build/CMakeCache.txt"; then
    echo "Configure a Release build first." >&2
    exit 1
fi
cmake --build "$build" --parallel "${JOBS:-3}" --target pdf-viewer
DESTDIR="$stage/deb" cmake --install "$build" --strip --prefix /usr
usr="$stage/deb/usr"
desktop-file-validate "$usr/share/applications/pdf-viewer.desktop"
test -x "$usr/bin/pdf-viewer"
test "$(sha256sum "$usr/lib/pdf-viewer/libpdfium.so" | cut -d' ' -f1)" = 155894819b97509b65f52d3577e6bd765dd3126b40540243e8ae2c3c5555f08d

# Minimized Ubuntu systems can skip documentation except for this file.
# Keep all bundled notices available even with that dpkg configuration.
doc="$usr/share/doc/$package"
(
    cd "$doc"
    cat NOTICE.txt
    for notice in PDFium/LICENSE PDFium/licenses/*; do
        printf '\n\n---- %s ----\n\n' "$notice"
        cat "$notice"
    done
) > "$doc/copyright"

mkdir "$stage/deb/DEBIAN"
cat > "$stage/deb/DEBIAN/control" <<CONTROL
Package: $package
Version: 1.0.0~preview.3-1
Section: graphics
Priority: optional
Architecture: amd64
Maintainer: OsamaRadwan <17114365+OsamaRadwan@users.noreply.github.com>
Installed-Size: $(du -sk --apparent-size "$usr" | cut -f1)
Depends: libc6 (>= 2.35), libgcc-s1, libstdc++6 (>= 11), libqt6core6 (>= 6.2), libqt6dbus6 (>= 6.2), libqt6gui6 (>= 6.2), libqt6widgets6 (>= 6.2), libqt6printsupport6 (>= 6.2), qt6-qpa-plugins, libfontconfig1, libfreetype6, libfribidi0, fonts-dejavu-core
Recommends: qt6-wayland, fonts-liberation2
Homepage: https://github.com/OsamaRadwan/pdf-viewer
Description: Lightweight PDF viewer and editor
 Read, search and annotate local PDFs. Edit text, move objects, arrange
 pages and save changes in a separate file.
CONTROL
# Install only files supplied by the application. No maintainer scripts change
# the user's default PDF association or desktop preferences.
find "$stage/deb" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
dpkg-deb -Zxz --root-owner-group --build "$stage/deb" "$out/$name.deb"

archive() {
    tar --sort=name --mtime="@$SOURCE_DATE_EPOCH" --owner=0 --group=0 --numeric-owner \
        --mode='u+rwX,go+rX,go-w' -C "$stage" -cf - "$1" | gzip -n -9 > "$out/$1.tar.gz"
}
mkdir "$stage/$name"
cp -a "$usr/lib/pdf-viewer/." "$doc"/{NOTICE.txt,README.md,PDFium} "$stage/$name/"
archive "$name"

# An explicit source list excludes user documents, test data and build caches.
mkdir -p "$stage/$source"/{linux/tests,src,tests}
cd "$root"
cp src/{core,engine,edit_engine}.{cpp,h} src/{edits,storage}.h "$stage/$source/src/"
cp tests/{fixtures.py,tests.cpp,editor_tests.cpp} "$stage/$source/tests/"
cp linux/*.{cpp,h,qrc,png,desktop,sh,txt,md} "$stage/$source/linux/"
cp linux/tests/*.{cpp,py,txt} "$stage/$source/linux/tests/"
chmod 0644 "$stage/$source"/{linux,src,tests,linux/tests}/*.*
chmod 0755 "$stage/$source"/linux/*.sh
archive "$source"
cd "$out"
sha256sum "$name.deb" "$name.tar.gz" "$source.tar.gz" > SHA256SUMS.txt
sha256sum --check SHA256SUMS.txt
