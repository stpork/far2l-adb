# Preview regressions

Run `python3 -B plugins/preview/tests/controls.py` for function-key labels,
SDK viewer/editor routing, plugin key-bar rendering, file-operation
guards, selection, cancellation, hidden renames and deletion with mixed file types.
Cancellation is checked in both normal and compact frames, including preservation
of zoom, pan, rotation, reflection and the loaded image.
The harness compiles production code with ASan/UBSan and uses disposable fixtures.

Run `python3 -B plugins/preview/tests/viewer-fallback.py` for viewer interception,
manual Quick View across file changes and the edit guard for extracted files.

For GUI checks, use a separate far2l settings profile and disposable image files.
Copy only the rebuilt plugin into a test copy of an unmodified far2l app.
Open Preview through panel F3 and verify its Far-style key bar:
normal colors, resizing, modifier labels and mouse clicks. Check F2 rename,
F3 text/hex view, F4 text editing, F6/F7 mirrors, and return to Preview.
With `System.DeleteToRecycleBin=1`, test F8 and Delete (Fn+Backspace on macOS),
including cancellation, selection and advancing after deletion. Shift+F8 targets
only the current file. Shift+Delete bypasses Trash.

Run `python3 -B plugins/preview/tests/file-actions.py` for production rename and
delete code, no-overwrite checks, cancellation, symlinks, read-only files,
quoted paths, Trash errors and permanent deletion. On macOS the test verifies
the path received by the native Trash API after URL conversion. On other
systems it uses a fake helper. Both use disposable files in a temporary folder.

## macOS image clipboard

Run `python3 -B plugins/preview/tests/panel.py` for requested-file lookup,
panel selection propagation and select/deselect navigation checks.

Run `python3 -B plugins/preview/tests/image-safety.py` for ASan/UBSan regressions
covering allocation failures, image-size limits, decoder failure/recovery, RGB and
RGBA mirroring/rotation, scaling, and PNG decoding through the installed native
and cross-platform backends. Allocation failure leaves the previous image intact.

From the repository root, compile and run with the macOS SDK:

```sh
clang++ -std=c++17 -O1 -g -fsanitize=address,undefined \
  plugins/preview/tests/image-clipboard-mac.mm plugins/preview/src/Image.cpp \
  -framework AppKit -framework Accelerate -o /tmp/preview-image-clipboard-test
/tmp/preview-image-clipboard-test
```

This checks PNG and TIFF pixel round trips, rotation/mirroring, replacement,
clipboard ownership after releasing the source image, and preserving clipboard
contents on invalid input. It uses a private pasteboard, leaving the system
clipboard untouched.

For an end-to-end check, open an image in Preview, rotate or mirror it, press
Cmd+C (or Ctrl+C/Ctrl+Insert), then use Preview.app's File → New from Clipboard.
The whole rendered image, including zoom and transforms, should appear. Repeat
after navigating to another image. Terminal emulators must forward the shortcut
to far2l; a terminal's own Copy action cannot invoke the plugin.

## Optional codecs and macOS fallback

Install libheif development headers and FFmpeg on the test machine, then run:

```sh
bash plugins/preview/tests/run-optional-codecs.sh image.png image.heic video.mp4
```

The fixtures must be readable files; HEIC/AVIF needs an installed libheif decoder
and the video must contain enough frames for a 3×3 storyboard. On macOS use a
video also supported by AVFoundation. The runner uses ASan/UBSan and temporary
binaries. It checks missing libheif, a missing API symbol, retry after installation,
PNG decoding with no libheif, cancellation, absent FFmpeg, and real CLI decoding.
On macOS it additionally tests both backend priorities, native HEIC/video fallback
with the external components hidden, and FFmpeg discovery with a Finder-like PATH.
Library/process wrappers simulate missing dependencies without changing the host.
