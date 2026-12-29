// axeTerm - the fonts that come with it, loaded when somebody wants them. GPL-3.0-or-later.
#pragma once
#include <QStringList>

// All of them together take more memory than everything else in here.
namespace Fonts {
void need(const QString &family); // nothing happens if it is not one of ours, or the system has it
void fallback();                  // the one with all the symbols
void all();
bool pack();                      // from then on they are below :/axeterm/fonts
// While a program starts there is enough else to do. From early() until settle() all of this happens in a thread of its own.
void early();
void settle();
}
