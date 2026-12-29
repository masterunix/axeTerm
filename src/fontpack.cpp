// axeTerm - takes the fonts into the program as they are. GPL-3.0-or-later.
// Qt's way makes program text of them, 188 MB, and compilers before GCC 15 need a minute and up to 6 GB for that. CMakeLists.txt packs them, the assembler copies the pack.
#include "fonts.h"
#include <QResource>

#ifdef __APPLE__
#define PACK_BEGINS ".const_data\n.p2align 4\n.globl _axeterm_fonts\n_axeterm_fonts:\n"
#else
#define PACK_BEGINS ".section .rodata\n.p2align 4\n.globl axeterm_fonts\n.type axeterm_fonts, @object\naxeterm_fonts:\n"
#endif
asm(PACK_BEGINS ".incbin \"" FONT_PACK "\"\n.text\n");
extern "C" const unsigned char axeterm_fonts[];

bool Fonts::pack()
{
    static const bool there = QResource::registerResource(axeterm_fonts);
    return there;
}
