#include <genesis.h>

__attribute__((externally_visible))
const ROMHeader rom_header = {
    "SEGA MEGA DRIVE ", "                ",
    "CD-MAN                                          ",
    "CD-MAN                                          ",
    "GM 00000000-00", 0, "J               ",
    0, 0x000FFFFF, 0xE0FF0000, 0xE0FFFFFF,
    "RA", 0xF820, 0x00200000, 0x0020FFFF,
    "            ", "                                        ", "JUE             "
};
