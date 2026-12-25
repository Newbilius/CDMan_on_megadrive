// Static recovery of near procedures from the supplied MZ image.
const fs = require('fs')
const iced = require('iced-x86')
const binary = fs.readFileSync('CD-MAN.EXE')
const digest = require('crypto').createHash('sha256').update(binary).digest('hex')
if(digest!=='b350fd2b3f973d30b16a2cb64374d4eb4d1e7a192ccc74c3d27f9dda776c2779') throw Error('This translator requires the supplied build of CD-MAN.EXE')
// The MZ header occupies 32 paragraphs. Only the data segment goes into data.inc.
const image = binary.subarray(512)
const data = image.subarray(0x200, 0x3ec7)
const code = image.subarray(0x3ec0)
// Update the quit label without moving any of the original strings.
data.write('quit game  ', data.indexOf('quit to DOS'), 'ascii')
const decoder = new iced.Decoder(16,code.subarray(7),0)
decoder.ip = 7n
const lines = new Map()
const hex = n => '0x'+n.toString(16)
const names = new Map(Object.entries({
    7:'run',0x236:'initCoordinates',0x259:'newGame',0x53a:'loadWorld',
    0x741:'savePlayer',0x75b:'restorePlayer',0x779:'pauseMenu',0x9bf:'menu',
    0x2342:'play',0x39c5:'titleScreen',0x3738:'clearScreen',0x4301:'seedRandom',
    0x38ce:'waitFrame',0x3945:'waitAnimation',0x38b2:'delay',0x207a:'speaker',0x41e7:'setPalette',0x4046:'loadResource',
    0x40bb:'unpackImage',0x4220:'pollKey',0x4212:'peekKey',0x12e:'setSpeed',
    0x1e03:'readTime',0x1df2:'readDate'
}).map(([k,v])=>[Number(k),v]))
const replacements = {
    0x13f4:'readAxis',0x11d7:'demoInput',0x1225:'readDemo',
    
    7:'run',0x7d:'mainLoop',0x259:'newGame',0x53a:'loadWorld',0x1ef2:'drawDots',
    0x1faf:'buildMaze',0x20a2:'handleInput',0x6c7:'moveActors',0x2055:'frameDelay',
    0x1e97:'saveScores',0x1e08:'loadScores',0x224e:'copyTile',0x2342:'play',
    0x236:'initCoordinates',0x741:'savePlayer',0x75b:'restorePlayer',0x42e3:'waitKey'
}
const recovered = {
    0x2356:'firstWorldEvents',0x236f:'secondWorldEvents',0x2379:'thirdWorldEvents',
    0x316:'twoPlayers',0x58f:'startRound',0x6ae:'resetActors',0x8fa:'menuFont',
    0x1a33:'toggleTimer',0x1ca7:'finishSession',0x39bc:'showTitle',
    0x2b8d:'movePlayer',0x2ad8:'animatePlayer',0x3113:'moveEnemy',0x2104:'updateEnemy',
    0x25ff:'updateBonus',0x2571:'updatePower',0x2725:'updateTimers',0x2a59:'checkCollision',
    0x200c:'advanceSound',
    0x128d:'confirm',0x1388:'chooseInput',0x1029:'helpPage',
    0x1626:'scoreTable',0x1530:'statistics',0x10f4:'beginDemo',
    0xf89:'readOptions',0x8d1:'clearText',0xecc:'menuSelection',
    0x1db9:'printString',0x427a:'joystick',0x2de8:'erasePlayer',
    0x2907:'drawHUD',0x20e8:'findPlayerCell',0x11b9:'stopDemo',
    0x11d7:'demoInput',
    0x1e6b:'formatDate',0x1e71:'formatTime',0x43ad:'randomWord'
}
for(const [ip,n] of Object.entries({...recovered,...replacements})) names.set(+ip,n)
const nameOf = ip => names.get(ip) || 'sub_'+ip.toString(16)
const imported = new Set([0x38ce,0x3945,0x38b2,0x207a,0x41e7,0x4046,0x40bb,0x4220,0x4212,0x12e,0x1e03,0x1df2])
function table(offset,count) {
    return Array.from({length:count},(_,i)=>data.readUInt16LE(offset+i*2))
}
// Direction handlers, world effects and title animation callbacks.
const callbacks = [...new Set([...table(0x5e,2),...table(0x50f,5),...table(0x4c8,32)])]
const entries = new Set([7,...callbacks])
for (const ip of Object.keys(replacements)) { entries.add(+ip); imported.add(+ip) }
while(decoder.canDecode) {
    const inst = decoder.decode()
    const ip = Number(inst.ip)
    const line = inst.toString().toLowerCase().replace(/([0-9][0-9a-f]*)h\b/g,(_,s)=>hex(parseInt(s,16)))
    const [op,...rest] = line.split(' ')
    const args = rest.join(' ').replace(/^(near ptr |short )/,'').split(',')
    if(op==='call' && args[0].startsWith('0x')) entries.add(Number(args[0]))
    lines.set(ip,{ip,next:Number(decoder.ip),line,op,args})
    inst.free()
}
const conditions = {
    je:'zero',jne:'!zero',ja:'!carry && !zero',jae:'!carry',jb:'carry',jbe:'carry || zero',
    jl:'sign != overflow',jge:'sign == overflow',jle:'zero || sign != overflow',
    jg:'!zero && sign == overflow',jns:'!sign',loop:'--cx',loopne:'--cx && !zero'
}
function address(s) {
    return (s.includes('es:')?'es':'ds')+', u16('+s.split('[')[1].split(']')[0]+')'
}
function translate({ip,next,line,op,args:[a,b]}) {
    const byte = /byte ptr|\b[abcd][lh]\b/.test(a) || (a.includes("[") && /^[abcd][lh]$/.test(b))
    const size = byte?'8':'16'
    const read = s=>s.includes('[')?'read'+size+'('+address(s)+')':s
    const store = v=>a.includes('[')?'write'+size+'('+address(a)+', '+v+');':a+' = '+v+';'
    const x = read(a), y = b && read(b)
    const binary = fn=>fn+size+'('+x+', '+y+')'
    // The restart and quit branches reset the stack and leave the pause menu.
    if(ip===0xf45 || ip===0xf85) return 'throw MenuExit{};'
    if (op in conditions) return 'if ('+conditions[op]+') goto L'+a.slice(2)+';'
    switch(op) {
        case 'call': return a.startsWith('0x')?nameOf(Number(a))+'();':'dispatch('+x+');'
        case 'jmp': return a.startsWith('0x')?'goto L'+a.slice(2)+';':'return dispatch('+x+');'
        case 'ret':case 'retf': return 'return;'
        case 'mov':return a==='sp'?'resetStack();':store(y)
        case 'lea':return store(address(b).slice(4))
        case 'push':return 'push('+x+');'
        case 'pop':return store('pop()')
        case 'cmp':return binary('sub')+';'
        case 'test':return 'flags'+size+'('+x+' & '+y+');'
        case 'inc':case 'dec':case 'neg':return store(op+size+'('+x+')')
        case 'sub':case 'add':case 'shl':case 'shr':case 'rol':case 'ror':case 'rcl':return store(binary(op))
        case 'and':case 'or':case 'xor':return store('flags'+size+'('+x+' '+({and:'&',or:'|',xor:'^'}[op])+' '+y+')')
        case 'rep':return 'copyString('+{movsb:1,movsw:2,stosb:0,stosw:3}[a]+');'
        case 'mul':return 'multiply('+x+');'
        case 'div':return 'divide('+x+');'
        case 'int':return 'service('+a+');'
        case 'in':return store('inputPort('+b+')')
        case 'out':return 'outputPort('+a+', '+b+');'
        case 'nop':return '';
        case 'std':return 'backwards = true;'
        case 'cld':return 'backwards = false;'
        case 'cli':case 'sti':return ''
        default:throw Error(line)
    }
}
const header = '// Generated by translate.cjs from CD-MAN.EXE. Addresses are relative to CS.\n'
let output = header
entries.delete(0x127f) // Unreachable recording helper
for (const entry of entries) output+='void '+nameOf(entry)+'();\n'
output+='void dispatch(u16 target) {\n    switch (target) {\n'
for (const t of callbacks) output+='    case '+hex(t)+': return '+nameOf(t)+'();\n'
output+='    default: throw std::runtime_error("Invalid callback");\n    }\n}\n'
for(const entry of entries) {
    if(imported.has(entry))continue
    const seen=new Set(),labels=new Set(),work=[entry]
    while(work.length) {
        const ip=work.pop()
        if(seen.has(ip))continue
        seen.add(ip)
        const inst=lines.get(ip)
        if(!inst)throw Error(hex(ip))
        const {op,args,next}=inst
        if(ip===0xf45 || ip===0xf85) continue
        if(op in conditions || op==='jmp') {
            if(args[0].startsWith('0x')) {
                const t=Number(args[0])
                labels.add(t)
                work.push(t)
            }
        }
        if(!['jmp','ret','retf'].includes(op))work.push(next)
    }
    output+='\nvoid '+nameOf(entry)+'() { // '+hex(entry)+'\n'
    const sorted=[...seen].sort((a,b)=>a-b)
    if(sorted[0]!==entry){labels.add(entry);output+='    goto L'+entry.toString(16)+';\n'}
    for(const ip of sorted) {
        if(labels.has(ip))output+='L'+ip.toString(16)+':\n'
        const statement=translate(lines.get(ip)).replace(/(flags|shl|shr|sub|add|dec|inc|rcl|rol|ror|neg)(8|16)\(/g, (_,fn,bits)=>fn+'<u'+bits+'>(')
        if(statement)output+='    '+statement+'\n'
    }
    output+='}\n'
}
fs.writeFileSync('logic.inc',output)
fs.writeFileSync('data.inc',header+Array.from({length:Math.ceil(data.length/16)},(_,i)=>Array.from(data.slice(i*16,i*16+16),hex).join(', ')+',').join('\n')+'\n')
console.log(entries.size,'procedures,',lines.size,'instructions')

