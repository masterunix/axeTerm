// axeTerm - what lies behind a see-through window, out of focus. GPL-3.0-or-later.
#pragma once
class QQuickWindow;

// Where the desktop can do it: Wayland with ext-background-effect-v1 (KWin; Hyprland if it blurs at all), and macOS. Elsewhere nothing
// happens.
void blurBehind(QQuickWindow *window, bool on);
