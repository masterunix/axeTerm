#!/bin/sh
# draw.sh <test program> <functions...>: runs them with OpenGL, without showing a window. GUARD is
# the library from guard.c, if it should watch. Qt needs an X server for this, visible or not.
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=rhi QSG_RHI_BACKEND=opengl QT_FORCE_STDERR_LOGGING=1
if [ -z "$DISPLAY" ]; then
    command -v xvfb-run >/dev/null || { echo "no display to draw on"; exit 77; }
    exec xvfb-run -a env ${GUARD:+LD_PRELOAD="$GUARD"} "$@"
fi
exec env ${GUARD:+LD_PRELOAD="$GUARD"} "$@"
