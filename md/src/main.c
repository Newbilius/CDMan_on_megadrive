#include <genesis.h>
#include "game_data.h"
#include "graphics.h"

enum { WIDTH=21, CELLS=WIDTH*13, HOME_CELL=115, BRIDGE=75 };
enum { GATE_CELL=HOME_CELL+WIDTH, PORTAL_WAIT=22 };
enum { RIGHT, LEFT, DOWN, UP };
enum { TITLE, READY, PLAY, PAUSE, DYING, CLEAR, OVER, HELP };
// Rows of hero.png follow the direction enum, then death and victory.
enum { DEATH=4, VICTORY=5 };
// Each enemy state occupies four direction rows in enemies.png.
enum { NORMAL=0, SCARED=4, FLASHING=8 };
enum { FRUIT=0, POWER=8, DOT=24, KEY=25, EMPTY_ITEM=0xffff };
#define CONFIRM (BUTTON_A | BUTTON_C | BUTTON_START)

typedef struct {
    u16 cell, dir, phase, delay, transit;
} Actor;

typedef struct {
    u32 score;
    u16 lives, world, round, remaining;
    bool key;
    u8 dots[CELLS];
} Player;

typedef struct {
    const Image *background, *items, *gate;
    const SpriteDefinition *hero, *enemies;
} WorldArt;

static const WorldArt worlds[] = {
    {&cdBoard1,&cdItems1,&cdGate1,&cdHero1,&cdEnemies1},
    {&cdBoard2,&cdItems2,&cdGate2,&cdHero2,&cdEnemies2},
    {&cdBoard3,&cdItems3,&cdGate3,&cdHero3,&cdEnemies3}
};
static const s16 delta[] = {1,-1,WIDTH,-WIDTH,0};
static const s16 dx[] = {1,-1,0,0,0}, dy[] = {0,0,1,-1,0};
static Player players[2];
static Player *p;
static Actor hero, foes[4];
static Sprite *heroSprite, *enemySprites[4];
static u16 itemBase, bridgeBase, gateBase, gateFrame;
static u16 state, timer, tick, wanted, active, count=1, firstWorld, choice, hz;
static u16 power, bonus, bonusTime, kind, streak, bridge, keyCell, keyTime;
static bool demo;
static u16 demoPos, demoWait;
static u32 record;
static const u16 *effect;
static u16 duration;
static const u8 *maze;

// Use the speaker divisors supplied with the game. The PSG clock is divided
// by 32 on the console, the PC counter ran at 1193182 Hz.
static void sound(const u16 *values, u16 length) {
    effect=values;
    duration=length;
    if (!length) PSG_setEnvelope(0,15);
}

static void audioFrame(void) {
    u16 divisor=*effect++;
    if (divisor) PSG_setTone(0, min(1023, (divisor*3UL)>>5));
    PSG_setEnvelope(0,divisor?5:15);
    if (!--duration) effect=NULL;
}

static void textAt(const char *s, u16 x, u16 y) {
    VDP_drawText(s,x,y);
}

static void number(u32 value, u16 x, u16 y, u16 width) {
    char buf[12];
    uintToStr(value,buf,width);
    textAt(buf,x,y);
}

static void blank(void) {
    VDP_setEnable(FALSE);
    VDP_clearPlane(BG_A,TRUE);
    VDP_clearPlane(BG_B,TRUE);
    SPR_reset();
    SPR_clear();
    sound(NULL,0);
}

static void title(void) {
    state=TITLE;
    timer=12*hz;
    demo=FALSE;
    blank();
    VDP_drawImageEx(BG_B,&cdLogo,TILE_ATTR_FULL(PAL1,0,0,0,TILE_USER_INDEX),3,3,TRUE,TRUE);
    textAt("PLAYERS",13,13);
    textAt("WORLD",13,15);
    textAt("START GAME",13,17);
    textAt("BEST",13,21);
    number(record,20,21,6);
    textAt("D-PAD SELECT    B HELP    START PLAY",2,25);
    VDP_setEnable(TRUE);
}

static void help(void) {
    blank();
    state=HELP;
    textAt("HOW TO PLAY",14,3);
    textAt("Collect all dots to clear a round.",3,6);
    textAt("Each world has three rounds.",3,8);
    textAt("Large dots let you eat enemies.",3,10);
    textAt("Fruit adds points.",3,12);
    textAt("In world 1, find the key and wait",3,14);
    textAt("by the bridge for it to open.",3,15);
    textAt("D-PAD   Move or queue a turn",3,18);
    textAt("START   Pause or resume",3,20);
    textAt("B       Leave a paused game",3,22);
    textAt("PRESS START TO RETURN",9,25);
    VDP_setEnable(TRUE);
}

static void menu(u16 press) {
    if (press) timer=12*hz;
    if (press & BUTTON_UP) choice=(choice+2)%3;
    if (press & BUTTON_DOWN) choice=(choice+1)%3;
    if (press & (BUTTON_LEFT|BUTTON_RIGHT|BUTTON_A|BUTTON_C)) {
        if (choice==0) count=3-count;
        if (choice==1) firstWorld=(firstWorld+(press&BUTTON_LEFT?2:1))%3;
    }
    for (u16 i=0;i<3;i++) textAt(i==choice?">":" ",10,13+2*i);
    number(count,25,13,1);
    number(firstWorld+1,25,15,1);
}

static void hud(void) {
    textAt("P",1,1);
    number(active+1,2,1,1);
    number(p->score,5,1,6);
    textAt("LIVES",15,1);
    number(p->lives,21,1,1);
    textAt("WORLD",26,1);
    number(p->world+1,32,1,1);
    textAt("-",33,1);
    number(p->round,34,1,1);
    textAt("DOTS",1,26);
    number(p->remaining,6,26,3);
    textAt("BEST",25,26);
    number(record,30,26,6);
}

static void message(const char *s) {
    VDP_clearTileMapRect(BG_A,10,26,15,1);
    textAt(s,10+(15-strlen(s))/2,26);
}

static void object(u16 cell, u16 frame) {
    u16 x=1+(cell%WIDTH-1)*2, y=3+(cell/WIDTH-1)*2;
    if (frame==EMPTY_ITEM) {
        VDP_clearTileMapRect(BG_A,x,y,2,2);
        return;
    }
    const Image *items=worlds[p->world].items;
    VDP_setTileMapEx(BG_A,items->tilemap,itemBase,x,y,(frame%8)*2,(frame/8)*2,2,2,CPU);
}

static void drawCell(u16 c) {
    u16 frame=EMPTY_ITEM;
    if (c==keyCell) frame=KEY;
    else if (c==bonus) frame=FRUIT+kind;
    else if (p->dots[c]==2) frame=POWER+((tick>>2)&15);
    else if (p->dots[c]) frame=DOT;
    object(c,frame);
}

// Each end stores its cell, entry direction and exit direction.
static const u8 *portalExit(u16 cell, u16 dir) {
    const u8 *pair=portals+6*p->world;
    if (cell==pair[0] && dir==pair[1]) return pair+3;
    if (cell==pair[3] && dir==pair[4]) return pair;
    return NULL;
}

static void drawGate(void) {
    u16 frame=0;
    for (u16 i=0;i<4;i++) {
        const Actor *a=&foes[i];
        if (a->cell==HOME_CELL && a->delay<16)
            frame=max(frame,8-(a->delay>>1));
        if (a->cell==GATE_CELL)
            frame=max(frame,8-(a->phase>>1));
    }
    if (gateFrame==frame) return;
    gateFrame=frame;
    VDP_setTileMapEx(BG_B,worlds[p->world].gate->tilemap,gateBase,
        1+(GATE_CELL%WIDTH-1)*2,3+(GATE_CELL/WIDTH-1)*2,frame*2,0,2,2,CPU);
}

static void place(Sprite *sprite, const Actor *a, u16 animation, u16 frame) {
    if (a->delay || a->transit>=16 || (a->cell==HOME_CELL && !a->phase)) {
        SPR_setVisibility(sprite,HIDDEN);
        return;
    }
    SPR_setVisibility(sprite,VISIBLE);
    s16 offset=(s16)a->phase-a->transit;
    s16 x=8+(a->cell%WIDTH-1)*16+dx[a->dir]*offset;
    s16 y=24+(a->cell/WIDTH-1)*16+dy[a->dir]*offset;
    if (a->transit) frame=(16-a->transit)>>1;
    SPR_setPosition(sprite,x,y);
    SPR_setAnimAndFrame(sprite,animation,frame);
}

// ResComp emits one uncompressed 2x2 sprite in column-major tile order.
// Clip its four tiles after SPR_update resolves the frame, so transparent
// parts of the scenery also conceal the actor. Restore the full frame once.
static void clipActor(Sprite *sprite, const Actor *a) {
    if (!sprite->visibility) return;
    u16 cut=0, side=a->dir;
    if (a->transit) {
        cut=a->transit;
        side^=1;
    } else if (a->cell==HOME_CELL) {
        cut=16-a->phase;
        side=UP;
    } else if (a->phase && portalExit(a->cell,a->dir)) cut=a->phase;

    u16 index=sprite->attribut & TILE_INDEX_MASK;
    const u32 *src=sprite->frame->tileset->tiles;
    if (!cut) {
        if (sprite->data) VDP_loadTileData(src,index,4,DMA_QUEUE);
        sprite->data=0;
        return;
    }
    sprite->data=1;
    u32 tiles[32];
    for (u16 col=0;col<2;col++) {
        u32 mask=0xffffffff;
        if (side==LEFT || side==RIGHT) {
            s16 n=(s16)cut-8*(side==LEFT?col:1-col);
            if (n>=8) mask=0;
            else if (n>0) mask=side==LEFT?mask>>(n*4):mask<<(n*4);
        }
        for (u16 y=0;y<16;y++) {
            u16 i=col*16+y;
            bool hidden=(side==UP && y<cut) || (side==DOWN && y>=16-cut);
            tiles[i]=hidden?0:src[i]&mask;
        }
    }
    VDP_loadTileData(tiles,index,4,DMA_QUEUE_COPY);
}

static void render(void) {
    drawGate();
    if (state==DYING) place(heroSprite,&hero,DEATH,(hz-timer)*16/hz);
    else if (state==CLEAR) place(heroSprite,&hero,VICTORY,min(15,(2*hz-timer)*16/hz));
    else place(heroSprite,&hero,hero.dir,hero.phase>>1);
    u16 mode=NORMAL;
    if (power) mode=power>hz?SCARED:FLASHING;
    for (u16 i=0;i<4;i++) {
        Sprite *sprite=enemySprites[i];
        if (state==DYING || state==CLEAR) {
            SPR_setVisibility(sprite,HIDDEN);
            continue;
        }
        const Actor *a=&foes[i];
        place(sprite,a,mode+a->dir,a->phase>>1);
    }
    SPR_update();
    clipActor(heroSprite,&hero);
    for (u16 i=0;i<4;i++) clipActor(enemySprites[i],&foes[i]);
}

static void ready(void) {
    tick=power=streak=0;
    wanted=starts[p->world*2+1];
    hero=(Actor){starts[p->world*2],wanted,0,0,0};
    for (u16 i=0;i<4;i++)
        foes[i]=(Actor){HOME_CELL,DOWN,0,(i+1)*hz*2,0};
    state=READY;
    timer=hz;
    message(demo?"DEMO":active?"PLAYER 2 READY":"PLAYER 1 READY");
    render();
}

static void board(void) {
    blank();
    maze=maps+p->world*CELLS;
    const WorldArt *art=&worlds[p->world];
    VDP_drawImageEx(BG_B,art->background,TILE_ATTR_FULL(PAL1,0,0,0,TILE_USER_INDEX),0,3,TRUE,TRUE);
    // ResComp removes duplicate tiles. Allocate each following set after
    // the actual number of unique tiles in the previous one.
    u16 items=TILE_USER_INDEX+art->background->tileset->numTile;
    VDP_loadTileSet(art->items->tileset,items,DMA);
    itemBase=TILE_ATTR_FULL(PAL2,0,0,0,items);
    u16 gate=items+art->items->tileset->numTile;
    VDP_loadTileSet(art->gate->tileset,gate,DMA);
    gateBase=TILE_ATTR_FULL(PAL1,0,0,0,gate);
    gateFrame=0xffff;
    if (!p->world) {
        u16 base=gate+art->gate->tileset->numTile;
        VDP_loadTileSet(cdBridge.tileset,base,DMA);
        bridgeBase=TILE_ATTR_FULL(PAL1,0,0,0,base);
    }
    PAL_setPalette(PAL2,art->hero->palette->data,CPU);
    PAL_setPalette(PAL3,art->enemies->palette->data,CPU);
    heroSprite=SPR_addSprite(art->hero,0,0,TILE_ATTR(PAL2,1,0,0));
    heroSprite->data=0;
    for (u16 i=0;i<4;i++) {
        enemySprites[i]=SPR_addSprite(art->enemies,0,0,TILE_ATTR(PAL3,1,0,0));
        enemySprites[i]->data=0;
    }
    bridge=bonus=keyCell=tick=0;
    bonusTime=6*hz;
    keyTime=hz*3;
    for (u16 i=0;i<CELLS;i++) if (p->dots[i]) drawCell(i);
    hud();
    ready();
    VDP_setEnable(TRUE);
}

static void fillDots(Player *player) {
    player->key=FALSE;
    player->remaining=0;
    for (u16 c=0;c<CELLS;c++) {
        player->dots[c]=maps[player->world*CELLS+c];
        player->remaining+=player->dots[c];
    }
    for (u16 i=0;i<4;i++) player->dots[powerCells[player->world*4+i]]=2;
}

static void start(bool playback) {
    demo=playback;
    demoWait=demoPos=0;
    for (u16 i=0;i<(demo?1:count);i++) {
        players[i]=(Player){.lives=5,.world=demo?0:firstWorld,.round=1};
        fillDots(&players[i]);
    }
    active=0;
    p=players;
    board();
}

// Positions keep the bordered 21-byte pitch and direction ordering of
// gameplay.hpp. The two tunnel entrances and their directions come from
// the actor reset tables. Enemies can leave the enclosure only downwards.
static u16 nextCell(u16 c, u16 dir) {
    u16 next=c+delta[dir];
    if (maze[next]) return next;
    if (next==BRIDGE && !p->world && bridge==8) return next;
    if (c==HOME_CELL && dir==DOWN) return c+WIDTH;
    const u8 *exit=portalExit(c,dir);
    return exit?exit[0]:0;
}

static void move(Actor *a) {
    if (a->transit) {
        a->transit--;
        return;
    }
    if (++a->phase<16) return;
    const u8 *exit=portalExit(a->cell,a->dir);
    if (exit) {
        a->cell=exit[0];
        a->dir=exit[2];
        // The PC sequence has 8 steps in, 11 hidden and 8 out.
        // One PC step takes two pixels of console movement.
        a->transit=PORTAL_WAIT+16;
        if (a==&hero) wanted=a->dir;
    } else a->cell+=delta[a->dir];
    a->phase=0;
}

// At a junction each enemy either picks a random exit or targets the player.
// Avoid immediate reversals unless trapped. Spread the four targets apart.
static u16 steer(Actor *a, u16 index) {
    const s16 tx=hero.cell%WIDTH+dx[hero.dir]*index;
    const s16 ty=hero.cell/WIDTH+dy[hero.dir]*index;
    u16 best=a->dir^1, cost=0xffff;
    bool chase=(random()&255)>(200-20*(p->round-1));
    for (u16 i=0;i<4;i++) {
        u16 d=(a->dir+i)&3;
        u16 c=nextCell(a->cell,d);
        if (!c || d==(a->dir^1)) continue;
        u16 distance=abs((s16)(c%WIDTH)-tx)+abs((s16)(c/WIDTH)-ty);
        u16 weight=chase?distance:(random()&31);
        if (power) weight=48-distance;
        if (weight<cost) {
            cost=weight;
            best=d;
        }
    }
    return best;
}

static void score(u16 points) {
    p->score+=points;
    if (!demo && p->score>record) record=p->score;
    number(p->score,5,1,6);
    number(record,30,26,6);
}

static void collect(void) {
    u16 c=hero.cell;
    if (p->dots[c]) {
        if (p->dots[c]==2) {
            power=470+(random()&255);
            streak=0;
            sound(eatPower,9);
        } else if (!duration) sound(eatDot,8);
        p->dots[c]=0;
        p->remaining--;
        score(1);
        object(c,EMPTY_ITEM);
        number(p->remaining,6,26,3);
    }
    if (c==bonus) {
        score(bonusPoints[kind]);
        sound(eatBonus,9);
        object(c,EMPTY_ITEM);
        bonus=0;
        bonusTime=hz*6;
    }
    if (c==keyCell) {
        keyCell=0;
        p->key=TRUE;
        sound(eatBonus,9);
        object(c,EMPTY_ITEM);
        message("KEY FOUND");
    }
    if (!p->remaining) {
        state=CLEAR;
        timer=hz*2;
        message("ROUND CLEAR");
    }
}

static u16 freeCell(void) {
    u16 c;
    do c=random()%CELLS; while (!maze[c] || c==hero.cell || c==bonus || c==keyCell || p->dots[c]==2);
    return c;
}

static void updateBonus(void) {
    if (!(tick&3))
        for (u16 i=0;i<4;i++) {
            u16 c=powerCells[4*p->world+i];
            if (p->dots[c]==2) drawCell(c);
        }
    if (!--bonusTime) {
        u16 old=bonus;
        bonus=old?0:freeCell();
        kind=random()&7;
        bonusTime=hz*(bonus?7:6);
        drawCell(old?old:bonus);
    }
    if (p->world) return;
    if (!p->key && !--keyTime) {
        u16 old=keyCell;
        keyCell=old?0:freeCell();
        keyTime=hz*(keyCell?7:2);
        drawCell(old?old:keyCell);
    }
    if (!p->key || (tick&3)) return;
    bool open=hero.cell==BRIDGE || hero.cell==BRIDGE-WIDTH || hero.cell==BRIDGE+WIDTH;
    for (u16 i=0;i<4;i++)
        if (foes[i].cell+delta[foes[i].dir]==BRIDGE || foes[i].cell==BRIDGE) open=TRUE;
    if ((open && bridge<8) || (!open && bridge)) {
        bridge+=open?1:-1;
        VDP_setTileMapEx(BG_B,cdBridge.tilemap,bridgeBase,22,7,bridge*3,0,3,2,CPU);
    }
}

static bool touch(const Actor *a) {
    if (a->transit || hero.transit || a->cell==HOME_CELL) return FALSE;
    s16 x=((s16)(a->cell%WIDTH)-(s16)(hero.cell%WIDTH))*16;
    s16 y=((s16)(a->cell/WIDTH)-(s16)(hero.cell/WIDTH))*16;
    x+=dx[a->dir]*a->phase-dx[hero.dir]*hero.phase;
    y+=dy[a->dir]*a->phase-dy[hero.dir]*hero.phase;
    return abs(x)<11 && abs(y)<11;
}

static void moveHero(void) {
    if (hero.transit) {
        move(&hero);
        if (!hero.transit && wanted==(hero.dir^1)) wanted=hero.dir;
        return;
    }
    if (hero.phase && wanted==(hero.dir^1) && maze[hero.cell+delta[hero.dir]]) {
        hero.cell=nextCell(hero.cell,hero.dir);
        hero.phase=16-hero.phase;
        hero.dir=wanted;
    }
    bool waiting=FALSE;
    if (!hero.phase) {
        collect();
        if (state==CLEAR) return;
        if (nextCell(hero.cell,wanted)) hero.dir=wanted;
        // Keep a queued turn while the bridge finishes lowering.
        else if (!p->world && p->key && hero.cell+delta[wanted]==BRIDGE)
            waiting=TRUE;
    }
    if (!waiting && (hero.phase || nextCell(hero.cell,hero.dir))) move(&hero);
}

static void step(void) {
    if (power) power--;
    updateBonus();
    moveHero();
    if (state==CLEAR) return;
    for (u16 i=0;i<4;i++) {
        Actor *a=&foes[i];
        if (a->delay) {
            a->delay--;
            continue;
        }
        if (tick%(power?3:6)) {
            if (!a->phase && !a->transit) a->dir=steer(a,i);
            move(a);
        }
        if (!touch(a)) continue;
        if (power) {
            score(enemyPoints[streak++ & 3]);
            sound(eatEnemy,30);
            *a=(Actor){HOME_CELL,DOWN,0,7*hz,0};
        } else {
            state=DYING;
            timer=hz;
            sound(loseLife,21);
            break;
        }
    }
    tick++;
}

static void saveRecord(void) {
    SRAM_enable();
    SRAM_writeLong(4,record);
    SRAM_writeLong(0,0x43444d31);
    SRAM_disable();
}

static void changePlayer(void) {
    saveRecord();
    p->lives--;
    if (count==2 && players[active^1].lives) active^=1;
    p=&players[active];
    if (!p->lives) {
        state=OVER;
        hud();
        message("GAME OVER");
        timer=3*hz;
    } else board();
}

static void nextRound(void) {
    saveRecord();
    if (++p->round>3) {
        p->round=1;
        p->world=(p->world+1)%3;
    }
    fillDots(p);
    board();
}

static void input(u16 held, u16 press) {
    // Both openings in world 3 face right. Require a fresh press to go
    // back through the tunnel instead of looping while holding Right.
    static const u16 buttons[]={BUTTON_RIGHT,BUTTON_LEFT,BUTTON_DOWN,BUTTON_UP};
    static u16 blocked;
    if (state==READY) blocked=0;
    if (hero.transit) blocked=buttons[hero.dir^1];
    blocked&=held & ~press;
    held&=~blocked;
    if (held&BUTTON_RIGHT) wanted=RIGHT;
    else if (held&BUTTON_LEFT) wanted=LEFT;
    else if (held&BUTTON_DOWN) wanted=DOWN;
    else if (held&BUTTON_UP) wanted=UP;
}

static void demoInput(void) {
    if (tick&1) return;
    if (demoWait) {
        demoWait--;
        return;
    }
    switch (demoKeys[demoPos++]) {
    case 0xffff: demoWait=demoKeys[demoPos++]-1; break;
    case 0x4800: wanted=UP; break;
    case 0x5000: wanted=DOWN; break;
    case 0x4b00: wanted=LEFT; break;
    case 0x4d00: wanted=RIGHT; break;
    default: title(); break;
    }
}

static void frame(u16 held, u16 press) {
    if (demo && (press || state==CLEAR || state==DYING)) {
        title();
        return;
    }
    switch (state) {
    case TITLE:
        if ((press&BUTTON_START) || (choice==2 && (press&CONFIRM))) start(FALSE);
        else if (press&BUTTON_B) help();
        else if (!--timer) start(TRUE);
        else menu(press);
        break;
    case HELP:
        if (press&(CONFIRM|BUTTON_B)) title();
        break;
    case READY:
        input(held,press);
        if (!--timer || (press&CONFIRM)) {
            state=PLAY;
            message(demo?"DEMO":"");
        }
        break;
    case PLAY:
        if (press&BUTTON_START) {
            state=PAUSE;
            saveRecord();
            sound(NULL,0);
            message("PAUSE  B: MENU");
            break;
        }
        if (!demo) input(held,press);
        // A 50 Hz display needs one extra simulation step every fifth frame.
        // Keeping movement and the replay on the same clock preserves turns.
        u16 steps=hz==50 && tick%6==4?2:1;
        while (steps-- && state==PLAY) {
            if (demo) {
                demoInput();
                if (state==TITLE) return;
            }
            step();
        }
        render();
        break;
    case PAUSE:
        if (press&BUTTON_B) {
            title();
        } else if (press&CONFIRM) {
            state=PLAY;
            message("");
        }
        break;
    case CLEAR:
        if (!--timer) nextRound();
        else render();
        break;
    case DYING:
        if (!--timer) changePlayer();
        else render();
        break;
    case OVER:
        if (!--timer || (press&CONFIRM)) title();
        break;
    }
}

int main(bool hardReset) {
    JOY_init();
    VDP_setScreenWidth320();
    SPR_initEx(32); // Five 16x16 sprites (4 tiles each) plus headroom.
    hz=IS_PAL_SYSTEM?50:60;
    SRAM_enableRO();
    if (SRAM_readLong(0)==0x43444d31) record=SRAM_readLong(4);
    SRAM_disable();
    VDP_setTextPalette(PAL0);
    PAL_setColor(15,0xeee);
    title();
    u16 previous=0;
    for (;;) {
        SYS_doVBlankProcess();
        u16 held=JOY_readJoypad(JOY_1);
        if (state!=TITLE && active) held|=JOY_readJoypad(JOY_2);
        frame(held,held&~previous);
        previous=held;
        if (duration) audioFrame();
        else PSG_setEnvelope(0,15);
    }
}
