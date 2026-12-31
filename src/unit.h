// axeTerm - getting out of a systemd service that would take everything with it. GPL-3.0-or-later.
#pragma once
#include <sys/types.h>

namespace Unit {
// systemd ends all that is left in a service when its first process has ended, as after "systemd-run --user axeterm". But axeTerm
// may be followed by another one, after a restart or a crash, while its shells go on. So it leaves such a service for a unit of its
// own, which lasts as long as there is something in it, together with all that is in the service already. true: it has moved.
bool leave(pid_t process);
}
