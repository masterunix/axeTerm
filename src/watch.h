// axeTerm - notices when the interface stands still, and writes down where it did. GPL-3.0-or-later.
#pragma once
#include <QString>

namespace Watch {
// From now on: whenever one step of the main thread takes longer than that, or it has had no rest for five times as long, a file in this
// folder says which functions it was in. No text of any terminal is in it.
void begin(const QString &folder, int longerThan = 2000);
void end(); // for the tests
}
