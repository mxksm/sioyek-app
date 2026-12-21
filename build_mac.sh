#!/usr/bin/env bash
set -e
# prerequisite: brew install qt@5 freeglut mesa harfbuzz

#sys_glut_clfags=`pkg-config --cflags glut gl`
#sys_glut_libs=`pkg-config --libs glut gl`
#sys_harfbuzz_clfags=`pkg-config --cflags harfbuzz`
#sys_harfbuzz_libs=`pkg-config --libs harfbuzz`

export MAKE_PARALLEL="${MAKE_PARALLEL:-1}"
echo "Building with $MAKE_PARALLEL parallel jobs"

cd mupdf
#make USE_SYSTEM_HARFBUZZ=yes USE_SYSTEM_GLUT=yes SYS_GLUT_CFLAGS="${sys_glut_clfags}" SYS_GLUT_LIBS="${sys_glut_libs}" SYS_HARFBUZZ_CFLAGS="${sys_harfbuzz_clfags}" SYS_HARFBUZZ_LIBS="${sys_harfbuzz_libs}" -j 4
# Sioyek needs the libraries, not MuPDF's separate command-line applications.
MACOSX_DEPLOYMENT_TARGET=14 make HAVE_GLUT=no libs libmupdf-threads -j"$MAKE_PARALLEL"
cd ..

# Deployment target is fixed in pdf_viewer_build_config.pro, not the host OS.
if [[ $1 == portable ]]; then
	qmake pdf_viewer_build_config.pro
else
	qmake "CONFIG+=non_portable" pdf_viewer_build_config.pro
fi

make -j$MAKE_PARALLEL

# Keep qmake's target in place so incremental local builds can skip linking.
# Deploy Qt into a separate copy because macdeployqt rewrites the executable.
if [[ $1 == --local ]]; then
    app="${SIOYEK_STAGE_DIR:?missing local staging directory}/sioyek.app"
    ditto sioyek.app "$app"
else
    rm -rf build
    mkdir build
    app=build/sioyek.app
    mv sioyek.app "$app"
fi
cp -r pdf_viewer/shaders "$app"/Contents/Resources/shaders

cp pdf_viewer/prefs.config "$app"/Contents/Resources/prefs.config
cp pdf_viewer/prefs_user.config "$app"/Contents/Resources/prefs_user.config
cp pdf_viewer/keys.config "$app"/Contents/Resources/keys.config
cp pdf_viewer/keys_user.config "$app"/Contents/Resources/keys_user.config
cp tutorial.pdf "$app"/Contents/Resources/tutorial.pdf

# Capture the current PATH
CURRENT_PATH=$(echo $PATH)

# Define the path to the Info.plist file inside the app bundle
INFO_PLIST="$app/Contents/Info.plist"

# Add LSEnvironment key with PATH to Info.plist
/usr/libexec/PlistBuddy -c "Add :LSEnvironment dict" "$INFO_PLIST" || echo "LSEnvironment already exists"
/usr/libexec/PlistBuddy -c "Add :LSEnvironment:PATH string $CURRENT_PATH" "$INFO_PLIST" || /usr/libexec/PlistBuddy -c "Set :LSEnvironment:PATH $CURRENT_PATH" "$INFO_PLIST"

if [[ $1 == --local ]]; then
    # For the pinned Qt SDK, macdeployqt copies the runtime and removes
    # the SDK rpath. Reuse it only if no other link edits were required.
    cache=build/local-qt
    exe=Contents/MacOS/sioyek
    sdk_path="$Qt6_DIR/lib"
    mkdir -p "$cache"
    {
        echo "$Qt6_DIR"
        stat -f '%N %i %m %z' "$Qt6_DIR/bin/macdeployqt" "$sdk_path"/Qt*.framework/Versions/A/Qt* "$Qt6_DIR"/plugins/*/*.dylib
        otool -L "sioyek.app/$exe"
        otool -l "sioyek.app/$exe" | grep -A2 LC_RPATH
    } > "$SIOYEK_STAGE_DIR/runtime"
    if cmp -s "$SIOYEK_STAGE_DIR/runtime" "$cache/runtime" &&
       codesign --verify --deep --strict "$cache/sioyek.app"; then
        echo "Reusing deployed Qt runtime"
        for item in Frameworks PlugIns Resources/qt.conf; do
            ditto "$cache/sioyek.app/Contents/$item" "$app/Contents/$item"
        done
        install_name_tool -delete_rpath "$sdk_path" "$app/$exe"
        codesign --force --sign - "$app"
    else
        macdeployqt "$app"
        codesign --force --deep --sign - "$app"
        if cmp -s <(otool -L "sioyek.app/$exe" | tail -n +2) <(otool -L "$app/$exe" | tail -n +2) &&
           otool -l "sioyek.app/$exe" | grep -Fq "path $sdk_path (offset" &&
           [ -f "$app/Contents/Resources/qt.conf" ]; then
            codesign --verify --deep --strict "$app"
            rm -rf "$cache/sioyek.app"
            ditto "$app" "$cache/sioyek.app"
            cp "$SIOYEK_STAGE_DIR/runtime" "$cache/runtime"
        fi
    fi
    exit 0
fi

# Hack is required to avoid race condition in macos in CI
# See https://github.com/actions/runner-images/issues/7522
if [[ -n "$GITHUB_ACTIONS" ]]; then
  echo killing...; sudo pkill -9 XProtect >/dev/null || true;
  echo waiting...; while pgrep XProtect; do sleep 3; done;
fi

sleep 5

# mac deploys with qml currently don't work due to a qt bug
# macdeployqt build/sioyek.app -qmldir=./pdf_viewer/touchui -dmg
# A previous deployment may have left this generated file in the bundle.
# Let macdeployqt regenerate it for this build's plugin layout.
rm -f "$app"/Contents/Resources/qt.conf
macdeployqt build/sioyek.app -dmg

codesign --force --deep --sign - build/sioyek.app

zip -r sioyek-release-mac.zip build/sioyek.dmg
