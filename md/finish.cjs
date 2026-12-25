const fs = require('node:fs');
const binary = fs.readFileSync('out/rom.bin');
// Cartridge size is a power of two. Use the standard 16-bit Mega Drive
// checksum over big-endian words after the header.
const rom = Buffer.alloc(2 ** Math.ceil(Math.log2(binary.length)), 0xff);
binary.copy(rom);
rom.writeUInt32BE(rom.length-1, 0x1a4);
let checksum=0;
for (let i=0x200;i<rom.length;i+=2) checksum+=rom.readUInt16BE(i);
rom.writeUInt16BE(checksum & 0xffff,0x18e);
fs.writeFileSync('../CDMan.bin',rom);
console.log('CDMan.bin ('+rom.length+' bytes)');
