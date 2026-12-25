const fs = require('node:fs');
const {deflateSync} = require('node:zlib');

// PNG encoding for the original CDM graphics.
function chunk(name, bytes) {
    const result = Buffer.alloc(12+bytes.length);
    result.writeUInt32BE(bytes.length);
    result.write(name,4,'ascii');
    bytes.copy(result,8);
    let crc = -1;
    for (const byte of result.subarray(4,-4)) {
        crc ^= byte;
        for (let bit=0;bit<8;bit++) crc = (crc>>>1) ^ ((crc&1)?0xedb88320:0);
    }
    result.writeUInt32BE(~crc>>>0,8+bytes.length);
    return result;
}

// Indexed PNG, 4 bits per pixel, 16 palette entries. ResComp reserves
// index zero for transparency. Each VDP channel occupies bits 1..3.
function writePng(path, image, palette) {
    const {w,h,pixels} = image;
    const header = Buffer.alloc(13);
    header.writeUInt32BE(w);
    header.writeUInt32BE(h,4);
    header[8]=4;
    header[9]=3;
    const rgb = Buffer.from(palette.flatMap(c=>[c&14,(c>>4)&14,(c>>8)&14].map(v=>v*17)));
    const stride = 1+w/2;
    const rows = Buffer.alloc(stride*h);
    for (let y=0;y<h;y++) {
        for (let x=0;x<w;x+=2) {
            const i=y*w+x;
            rows[y*stride+1+x/2]=(pixels[i]<<4)|pixels[i+1];
        }
    }
    fs.writeFileSync('res/'+path+'.png',Buffer.concat([
        Buffer.from('89504e470d0a1a0a','hex'),
        chunk('IHDR',header), chunk('PLTE',rgb), chunk('tRNS',Buffer.of(0)),
        chunk('IDAT',deflateSync(rows)), chunk('IEND',Buffer.alloc(0))
    ]));
}

function decode(name) {
    const src = fs.readFileSync('../'+name+'.CDM');
    const pixels = Buffer.alloc(640*350);
    let pos = 0;
    for (let plane=3; plane>=0; plane--) {
        let left = 0, count, value;
        for (let x=0; x<80; x++) {
            for (let y=0; y<350; y++) {
                if (!left) {
                    count = src[pos++];
                    left = (count & 127) || 128;
                    value = src[pos++];
                } else if (!(count & 128)) value = src[pos++];
                for (let bit=0; bit<8; bit++)
                    pixels[y*640+x*8+bit] |= ((value >> (7-bit)) & 1) << plane;
                left--;
            }
        }
        if (left || pos>src.length) throw Error(name);
    }
    return pixels;
}

function palette(data, offset, key) {
    return Array.from({length:16},(_,i)=>{
        const c = data[offset+(i===0?key:i===key?0:i)];
        const channel = bit => ((c>>bit&1)*5+(c>>(bit+3)&1)*2)*2;
        return channel(2) | channel(1)<<4 | channel(0)<<8;
    });
}

function image(w,h) {
    return {w,h,pixels:Buffer.alloc(w*h)};
}

// The PC uses 32x24 cells at 640x350. The console uses 16x16 cells.
// Swap the source background index with zero, preserving the visible white.
function copy(src, sx, sy, dst, x, y, w, h, key, {scale=true, offsetX=0, offsetY=0}={}) {
    const dx=scale?2:1, dy=scale?1.5:1;
    if (sx<0 || sy<0 || sx+w*dx>640 || sy+h*dy>350 || x+w>dst.w || y+h>dst.h)
        throw Error('Image rectangle out of bounds');
    for (let row=0;row<h;row++) {
        // Keep shifted samples inside the cell, away from adjacent frames.
        const sourceY=Math.max(0,Math.min(h*dy-1,Math.floor(row*dy)+offsetY));
        const input=(sy+sourceY)*640+sx;
        const output=(y+row)*dst.w+x;
        for (let col=0;col<w;col++) {
            const sourceX=Math.max(0,Math.min(w*dx-1,col*dx+offsetX));
            const c=src[input+sourceX];
            dst.pixels[output+col]=c===key?0:c===0?key:c;
        }
    }
}

// GRAPHIC1: offsets of the spider's body relative to phase zero in the
// original 32x24 cells. Align before sampling so the legs keep moving.
const spiderUpX = [0,0,0,0,-1,0,-1,-1];
const vulnerableDownX = [0,0,-1,0,1,-1,1,1];
const vulnerableDownY = [0,0,0,0,0,-1,0,-1];

function spiderOffset(mode, direction, phase) {
    if (direction===3) return {offsetX:spiderUpX[phase]};
    if (direction===2 && mode!==0)
        return {offsetX:vulnerableDownX[phase],offsetY:vulnerableDownY[phase]};
}

// The PC walking frames include the dot that BG_A draws separately.
// Dots can share the eye colors. Restrict cleanup to the mouth in each
// 16x16 frame and preserve the outline (7) and body (8).
function clearMouthDots(hero, direction) {
    const horizontal=direction<2;
    const [left,top,width,height]=horizontal ? [0,6,16,4] : [7,0,3,16];
    for (let phase=0;phase<8;phase++) {
        for (let y=top;y<top+height;y++) {
            const row=(direction*16+y)*hero.w+phase*16;
            for (let x=left;x<left+width;x++) {
                const color=hero.pixels[row+x];
                if (color!==7 && color!==8) hero.pixels[row+x]=0;
            }
        }
    }
}

module.exports = function exportPng(data, maps, replace) {
    fs.mkdirSync('res',{recursive:true});
    const needed = name => replace || !fs.existsSync('res/'+name+'.png');
    function save(name, pixels, pal) {
        if (!needed(name)) return;
        writePng(name,pixels,pal);
        console.log('Exported res/'+name+'.png');
    }
    const word = offset => data.readUInt16LE(offset);
    if (needed('logo')) {
        const logo=image(272,56);
        copy(decode('TITLE'),160,247,logo,0,0,272,51,15,{scale:false});
        save('logo',logo,palette(data,0x10b5,15));
    }

    for (let world=0;world<3;world++) {
        const dir='world'+(world+1)+'/';
        const sheets=['gate','background','hero','enemies','items'];
        if (!sheets.some(name=>needed(dir+name)) && (world || !needed('bridge'))) continue;
        fs.mkdirSync('res/'+dir,{recursive:true});
        const sheet=decode('GRAPHIC'+(world+1));
        const pal=word(0x3f7+world*2);
        const key=world===1?1:15;
        const actorPal=palette(data,pal,key);
        const bgPal=palette(data,pal,15);

        // The shutter strip starts at EGA address 0xa1e0. The final
        // position replaces the entire shutter with the corridor floor.
        const gate=image(144,16);
        for (let i=0;i<8;i++) copy(sheet,i*32,168,gate,i*16,0,16,16,15);
        copy(sheet,512,0,gate,128,0,16,16,15);
        save(dir+'gate',gate,bgPal);

        // SCREEN contains guides that the PC game covers with floor tiles.
        const bg=image(320,176);
        if (needed(dir+'background')) copy(decode('SCREEN'+(world+1)),0,58,bg,0,0,320,176,15);
        for (let row=0;row<11;row++) for (let col=0;col<19;col++) {
            if (maps[world*273+(row+1)*21+col+1])
                copy(sheet,512,0,bg,8+16*col,16*row,16,16,15);
        }
        save(dir+'background',bg,bgPal);

        // EGA addresses count 8-pixel bytes with an 80-byte scanline.
        function frame(dst,row,col,address,inset=0,sampling) {
            const offset=address-0x6d60;
            copy(sheet,offset%80*8+inset,Math.floor(offset/80),dst,col*16,row*16,16,16,key,sampling);
        }
        const hero=image(256,96);
        // logic.inc, sub_2e0d and sub_2f5b: odd steps use four-byte frames.
        // Shifted horizontal steps occupy five bytes in another strip.
        for (let d=0;d<4;d++) {
            frame(hero,d,0,word(0x1065+2*d));
            for (let phase=1;phase<8;phase++) {
                const f=phase>>1;
                if (phase&1) frame(hero,d,phase,0x6d60+d*16+4*f);
                else if (d<2) frame(hero,d,phase,0xc760+d*20+5*f,4);
                else frame(hero,d,phase,0x74c0+d*16+4*f);
            }
            clearMouthDots(hero,d);
        }
        for (let f=0;f<16;f++) {
            frame(hero,4,f,0xb0e0+4*f);
            frame(hero,5,f,0xb860+4*f);
        }
        save(dir+'hero',hero,actorPal);
        // sub_1ebc assigns the same three strip pointers to all four enemies.
        // Each set describes a state (normal, vulnerable, flashing).
        const foes=image(128,192);
        for (let mode=0;mode<3;mode++) {
            const base=0x1053+mode*6;
            for (let d=0;d<4;d++) {
                for (let phase=0;phase<8;phase++) {
                    const row=4*mode+d, f=phase>>1;
                    if (d<2 && !(phase&1)) {
                        frame(foes,row,phase,word(base+4)+d*20+5*f,4);
                        continue;
                    }
                    const strip=(phase&1) ? word(base)+d*16 : word(base+2)+(d-2)*16;
                    const sampling=world===0 ? spiderOffset(mode,d,phase) : undefined;
                    frame(foes,row,phase,strip+4*f,0,sampling);
                }
            }
        }
        save(dir+'enemies',foes,actorPal);

        const items=image(128,64);
        for (let i=0;i<8;i++) frame(items,0,i,word(0x53d+2*i));
        for (let i=0;i<16;i++) frame(items,1+(i>>3),i&7,word(0x57d)+4*i);
        frame(items,3,0,0x6da4);
        if (!world) {
            frame(items,3,1,0xa996);
            const bridge=image(216,16);
            for (let i=0;i<=8;i++) copy(sheet,48*i,192,bridge,24*i,0,24,16,15);
            save('bridge',bridge,bgPal);
        }
        save(dir+'items',items,actorPal);
    }
};
