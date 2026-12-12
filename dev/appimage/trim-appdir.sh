#!/bin/bash
# Remove files the app never uses from the AppDir, then check that every
# library a remaining program or library needs (DT_NEEDED) is still there.
#
# Usage: trim-appdir.sh APPDIR
#
# The AppDir starts as a copy of the build image's whole /usr/lib, so it also
# holds compilers, Mesa's driver stack, Qt's build tools and other programs'
# data. The list below names only things the app cannot use:
#   - Mesa (libgallium, LLVM, GBM backends): graphics drivers come from the
#     host (the Dockerfile already removes libEGL, libGL and the DRI drivers,
#     the only users of these).
#   - Qt's build and developer tools: moc, qmake, qmlls, mkspecs, CMake and
#     metatype files, the WebEngine driver for automated tests, and the QML
#     debugger/language-server plugins. Kept in lib/qt6: QtWebEngineProcess,
#     plugins and qml.
#   - Qt's own translations (share/qt6/translations/*.qm): the app loads none
#     (no QTranslator). Chromium's locale files in qtwebengine_locales stay.
#   - WebEngine's DevTools front end. Remote debugging
#     (--remote-debugging-port) still works without it: a browser's DevTools
#     brings its own front end.
#   - Other programs' files: Guile (used by make), Python, protoc's library,
#     Fortran, gprofng, git, texinfo, udev's hardware database (libudev reads
#     the host's, by absolute path).
#
# Before and after the removal it lists the DT_NEEDED names no file in
# usr/lib provides (the GL libraries removed on purpose are among them,
# found on the host at run time). If the removal adds a name to that list,
# something still needs a removed library, and the script fails.
set -euo pipefail

appdir="${1:?usage: trim-appdir.sh APPDIR}"
lib="$appdir/usr/lib"
[ -d "$lib" ] || { echo "trim-appdir: $lib not found" >&2; exit 1; }

# Prints, one per line, each DT_NEEDED name of an ELF file under usr that no
# file or link in usr/lib provides.
missing_needed() {
    find "$appdir/usr" -type f -print0 |
        xargs -0 -r -n64 sh -c 'readelf -d "$@" 2>/dev/null; true' sh |
        sed -n 's/^.*(NEEDED) *Shared library: \[\(.*\)\]$/\1/p' | sort -u |
        while read -r name; do
            [ -e "$lib/$name" ] || echo "$name"
        done
}

before_size=$(du -sb "$appdir" | cut -f1)
missing_before=$(missing_needed)

# Mesa: the drivers come from the host.
rm -rf "$lib/gbm"
rm -f "$lib"/libLLVM*.so* "$lib"/LLVMgold.so "$lib"/libLTO.so* \
      "$lib"/libgallium*.so "$lib"/dri_gbm.so

# Qt build and developer tools. Keep only what runs.
find "$lib/qt6" -mindepth 1 -maxdepth 1 \
    ! -name QtWebEngineProcess ! -name QtWebEngineProcess.real \
    ! -name plugins ! -name qml -exec rm -rf {} +
rm -rf "$lib/qt6/plugins/qmlls" "$lib/qt6/plugins/qmllint" \
       "$lib/qt6/plugins/qmltooling" "$lib/qt6/plugins/designer"
find "$appdir/usr/share/qt6/translations" -maxdepth 1 -type f -name '*.qm' -delete
rm -f "$appdir/usr/share/qt6/resources/qtwebengine_devtools_resources.pak"

# Other programs' files.
rm -rf "$lib/guile" "$lib/gprofng" "$lib/git-core" "$lib/texi2any" "$lib/udev"
rm -f "$lib"/libguile*.so* "$lib"/guile-readline.so \
      "$lib"/libpython3*.so* "$lib"/libprotoc.so* \
      "$lib"/libgfortran.so* "$lib"/libgprofng.so*

missing_after=$(missing_needed)
added=$(comm -13 <(echo "$missing_before") <(echo "$missing_after") | sed '/^$/d')
if [ -n "$added" ]; then
    echo "trim-appdir: removed libraries that are still needed:" >&2
    echo "$added" | sed 's/^/  /' >&2
    for name in $added; do
        echo "  used by:" >&2
        find "$appdir/usr" -type f -print0 |
            xargs -0 -r -n64 sh -c 'readelf -d "$@" 2>/dev/null; true' sh |
            awk -v n="[$name]" '/^File:/ {f=$2} index($0, n) && /NEEDED/ {print "    " f}' >&2
    done
    exit 1
fi

after_size=$(du -sb "$appdir" | cut -f1)
echo "trim-appdir: $(( (before_size - after_size) / 1048576 )) MiB removed," \
     "$(( after_size / 1048576 )) MiB left"
echo "trim-appdir: needed libraries not in the AppDir (from the host):" \
     $(echo "$missing_after" | tr '\n' ' ')
