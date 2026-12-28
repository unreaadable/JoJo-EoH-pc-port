/* SPDX-License-Identifier: GPL-2.0-or-later */
/* 60 FPS for JoJo's Bizarre Adventure: Eyes of Heaven (CUSA04909, 01.00).
 *
 * This is the work of screambl00dyg0re, from Heaven's Requiem v0.1.0-beta.7, port/src/probe.c:
 *   https://github.com/screambl00dyg0re/eoh-pc-releases
 * which builds on SpartanPort by Felipe Prado (https://github.com/FelipePrado0/gow3_pc).
 * The functions and their comments are taken over nearly unchanged. Changed for this port, December
 * 2026: only the 60 FPS parts are here, the host functions come from eoh_60fps_host.h, the scene
 * hooks at the end are shortened, and switching while playing online is left out.
 * "Owner" and dates in the comments are the original author's. */
#include "eoh_60fps_host.h"

/* Eyes of Heaven frame pacing (experiment, SPARTAN_EOH_FRAME_INTERVAL=1). The engine's frame
 * object (pointer at eboot 0x22af8a0, made by FUN_00cb8180) holds at +0xd8 the vblanks per game
 * frame; the game sets 2 (30 FPS). The vblank thread (FUN_00ca77b0) wakes the game every that many
 * vblanks with "if (count < n && ++count == n)", so changing n from 2 to 1 between two vblanks
 * can leave count at 1 for good (the game hangs). Instead the four reads of the field use 1 from
 * the start: the vblank thread and the rate helpers FUN_00cb8630, FUN_00cb8660 (59.94 / n frames
 * per second) and FUN_00cb8690 (microseconds per frame).
 *
 * The game logic still steps once per frame, so at 60 FPS it runs at double speed. Like the PS3
 * version's community 60 FPS patch (RPCS3, SutandoTsukai181), the battle time scale is halved: the
 * float at eboot 0x2237ab8 (1.0 normally, lower in slow motion) multiplies character animation
 * speed (FUN_00890170, FUN_00890790, ...) and timed effects (FUN_00881280). Its eight resets to 1.0
 * store 0.5 instead; the slow-motion store in the duel timer update (0x337376, FUN_003372e0) goes
 * through a stub that halves the requested scale; the two "back at normal speed" checks
 * (FUN_00250430, FUN_0080eeb0) compare with 0.5. Frame-counted logic (integer timers) still runs
 * twice as fast. */
typedef struct { uint64_t at; unsigned char length, from[72], to[72]; } EohPatch;
static unsigned char *eoh_patch_to(EohPatch *p, size_t count, uint64_t at) {
    for (size_t i=0;i<count;++i) if (p[i].at==at) return p[i].to;
    fail("internal: 60 FPS patch list");
    return NULL;
}
static void eoh_put_rel32(unsigned char *p, uint64_t next, uint64_t target) {
    int32_t rel=(int32_t)(int64_t)(target-next);
    memcpy(p,&rel,4);
}
/* Frame-counted game tasks (their timers count frames, not the time scale) run on every second
 * call at 60 FPS, so they keep their 30 FPS timing: each listed task function starts with a jump to
 * a stub that flips a counter and returns on every other call, else runs the moved first
 * instructions and jumps back. Task names and functions come from their registrations
 * (FUN_0092e300(task, name, ...) then functor[2] = function). SPARTAN_EOH_HALF_RATE: a comma list
 * of names to use instead of the default ones, or "none". */
/* gated: instead of its own every-other-call counter, the task follows EOH_UI_GATE (see the gated
 * stub below): menus and cutscenes read button presses, so they run on the frames the pad code
 * (runtime_pad_set_frame_gate) lets button changes through, and on every frame during a fight. */
typedef struct { const char *name; uint64_t at; unsigned char length, code[12]; int fallback, gated; } EohTask;
static const EohTask eoh_tasks[]={
    /* Fight intro. Not by default any more: half rate made the stage flyover move 30 times a second.
     * It runs every frame now; its two per-call steps (the flyover camera, FUN_0031f7f0, and the
     * fade wait +0x160 in FUN_00877110) are halved in eoh_frame_interval, and its other states wait
     * for fades or for intro actions, which already keep 30 FPS time. */
    {"ccSceneBattleBegin::UpdateState",0x877a50,7,{0x48,0x8b,0x8f,0x38,1,0,0},0,0},
    {"ccSpeakingLineManager::Ctrl",0x8fdff0,9,{0x48,0x83,0xc7,0x18,0xe9,0x27,0x31,0x56,0},1,0}, /* jmp at +4 */
    /* Subtitle card of a speaking line (vtable 0x1f8fbb0 slot 4). Its "shown" state (0x8fd0c0)
     * takes 3000/30.0 off the display time at +0x18c on every call and closes the card at 0, so at
     * 60 FPS cards vanished halfway through the line. One card at a time: the speaking line
     * manager (singleton) deletes the old card before FUN_008fdf30 makes the next. */
    {"ccUiSubtitle::Ctrl",0x8fce60,5,{0x55,0x48,0x89,0xe5,0x53},1,0},
    {"ccGimmickManager::Ctrl",0x353ca0,6,{0x55,0x48,0x89,0xe5,0x41,0x57},1,0},           /* stage hazards */
    {"ccStageObjectManager::CtrlBattle",0x85b660,6,{0x55,0x48,0x89,0xe5,0x41,0x56},1,0},
    /* ccUiManager::Ctrl only updates the menu button reader ([0x2237a40]+0x1f8, FUN_00936bf0), which
     * copies the engine pad's pressed/repeat masks. Not by default since 2026-11-19: gated (PR #35), a
     * menu updating every frame saw each press on two frames (measured: 2 frames per press), so
     * Speedwagon's line was skipped as soon as it began and cursors moved twice. */
    {"ccUiManager::Ctrl",0x9870f0,7,{0x48,0x8b,0xbf,0xf8,1,0,0},0,2}, /* gated: menu gate */
    {"ccUiLoading::Ctrl",0x85d480,5,{0x55,0x48,0x89,0xe5,0x53},1,0},
    /* Story cutscenes (ccSceneDemo, vtable 0x1f65870 slot 5): its update FUN_005fd010 steps the
     * scene's state machine (+0x140, FUN_0108db10), which runs the cutscene object (scene +0x398,
     * FUN_0060cf50). That object counts the cutscene frame at +0x44 as a whole number, one per
     * call, and hands it to every animation, camera and effect, so at 60 FPS story cutscenes and
     * their voice lines ran twice as fast (measured 2026-11-17: x0.51). On every second frame
     * they keep the PS4's 30 updates per second; drawing still runs every frame. */
    {"ccSceneDemo::Update",0x5fd010,5,{0x55,0x48,0x89,0xe5,0x53},1,1}, /* gated: "X to advance" boxes */
    /* Screen fades: not by default since 2026-11-19, they run every frame with half steps
     * (eoh_ui_steps_60fps). Half rate kept their length but updated them 30 times a second. */
    {"FadeMng Ctrl",0x9690c0,5,{0x55,0x48,0x89,0xe5,0x53},0,0},
    /* Hit stop, the global freeze and slow motion: FUN_003372e0 counts each player's hit stop
     * (+0x38.., set by FUN_003378c0 from the hit's frames at +0x250), the freeze (+0x60) and the
     * slow-motion length (+0x78) down by one per call, so at 60 FPS they last half as long.
     * Not by default: tried 2026-11-12, at half rate hits registered twice on consecutive frames
     * (openers 100,100 / 400,400 17 ms apart) and rush hits came every frame, because a hit stop
     * request is then picked up a frame late. Doubling the frames in FUN_003378c0 instead changed
     * nothing (rush still 14-15 hits), so hit stop does not set the rush's length. */
    {"ccDuelTimerManager::Update",0x3372e0,6,{0x55,0x48,0x89,0xe5,0x41,0x57},0,0},
    {"ccDuelManager::Update",0x32aae0,5,{0x55,0x48,0x89,0xe5,0x53},0,0},
    {"ccDuelEndDemo::Ctrl",0x8c69a0,5,{0x55,0x48,0x89,0xe5,0x53},0,0},
    {"ccLiveTalkManager::Ctrl",0x38b1b0,6,{0x55,0x48,0x89,0xe5,0x41,0x57},0,0},
    {"ccBattleScreenManager::Ctrl",0x2dc040,6,{0x55,0x48,0x89,0xe5,0x41,0x57},0,0},
};
static int eoh_task_listed(const char *list, const char *name) {
    size_t n=strlen(name);
    for (const char *s=list; (s=strstr(s,name)); s+=n)
        if ((s==list || s[-1]==',') && (s[n]==',' || !s[n])) return 1;
    return 0;
}
/* Code cave (zero padding after the code, 0x1e1bac8-0x1e1c000) used by the 60 FPS patches. */
enum { EOH_MACHINE_STUB=0x1e1bad0 /* 30 bytes, see MACHINE_INC */,
       EOH_STUBS=0x1e1bb40, EOH_SLOT=56, EOH_STUBS_END=0x1e1bda8 /* 11 half-rate slots (stubs up to 50 bytes) */,
       EOH_GIMMICK_STUB=0x1e1bda8 /* 54 bytes, see GIMMICK_CALL */,
       EOH_CAMERA_STUB=0x1e1bde0 /* 23 bytes */, EOH_INTRO_WAIT_STUB=0x1e1be00 /* 34 bytes */,
       EOH_CLOCK_STUBS=0x1e1be40 /* 186 bytes, see eoh_half_clock */,
       EOH_PARITY=0x1e1bf00 /* byte: flips once per game frame */, EOH_COUNT_STUB=0x1e1bf08,
       EOH_STATE_STUB=0x1e1bf18, EOH_INT_STUB=0x1e1bf40, EOH_ANIM_STUB=0x1e1bf60 /* 67 bytes */,
       /* 0x1e1bfa6-0x1e1bfbb and 0x1e1bfe4-0x1e1bffb are free (the guide stubs moved out) */
       EOH_DEMO_NOW=0x1e1bfa4 /* byte: a story cutscene runs with SPARTAN_EOH_DEMO_SMOOTH (scene hooks) */,
       EOH_FX_NOW=0x1e1bfa5 /* byte: story exploration runs, no fight or cutscene in it (scene hooks, eoh_fx_flag) */,
       EOH_UI_COUNTS=0x1e1bfc0 /* 4 dwords: UI animation steps by clock (see eoh_frame_interval) */,
       EOH_UI_FACTORS=0x1e1bfd0, EOH_UI_LAST=0x1e1bfe0 /* last raw step */,
       EOH_UI_GATE=0x1e1bffc /* byte, set by the pad code each frame: 0 skip, 1 run (half rate), 2 every frame */,
       EOH_MENU_GATE=0x1e1bffd /* byte, the same for menus; 1 on every frame outside fights with Fast menus */,
       EOH_FAST_NOW=0x1e1bffe /* byte: the Fast menus setting, copied by the pad code each frame */,
       EOH_INSIDE=0x1e1bfff /* byte: how many half-rate tasks are running right now */ };
static volatile int eoh_battle_now; /* a fight is running (ccSceneBattleMain), set by the scene hooks */
static int eoh_fx_used;   /* an exploration effect read stub is installed (60 FPS): EOH_FX_NOW is written then */
static uint64_t eoh_explore_scene;  /* the running ccSceneAdvFreeWalk (story exploration), 0: none (scene hooks) */
static int eoh_60fps_active;        /* set by eoh_frame_interval when 60 FPS is on (eoh_fps_sites_install) */
static int eoh_ui_gate_on;          /* a gated task is installed: the scene hooks are needed */
static const volatile unsigned char *eoh_fast_menus; /* the Fast menus setting (live byte) */
/* The own every-other-call switches of the half-rate tasks below (image offsets), set from the fight frame in an
 * online fight (eoh_net_parity). */
static uint64_t eoh_half_counter[16]; static int eoh_half_counter_count;
static void eoh_half_rate_tasks(unsigned char *image) {
    const char *list=getenv("SPARTAN_EOH_HALF_RATE");
    if (list && !strcmp(list,"none")) return;
    unsigned char *page=(unsigned char *)((uintptr_t)(image+EOH_STUBS) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4); /* stays writable: the stubs keep their counters */
    int used=0, gate_on=0;
    for (size_t i=0;i<sizeof(eoh_tasks)/sizeof(*eoh_tasks);++i) {
        const EohTask *t=&eoh_tasks[i];
        if (list ? !eoh_task_listed(list,t->name) : !t->fallback) continue;
        if (memcmp(image+t->at,t->code,t->length) || EOH_STUBS+(used+1)*EOH_SLOT>EOH_STUBS_END) {
            printf("Runtime: half-rate task %s skipped (unexpected code)\n",t->name);
            continue;
        }
        uint64_t stub=EOH_STUBS+(uint64_t)used++*EOH_SLOT, counter=stub+EOH_SLOT-1;
        if (!t->gated && eoh_half_counter_count<16) eoh_half_counter[eoh_half_counter_count++]=counter;
        unsigned char *s=image+stub;
        int n=0;
        if (t->gated) {
            /* movzx eax,byte [rip+GATE]; cmp al,1; ja body (every frame, as before); jb ret (skip);
             * else run the body with EOH_INSIDE raised like the other half-rate tasks. eax is free at
             * a function's entry. */
            if (!gate_on) {
                static unsigned char fast_env;
                const char *fast=getenv("SPARTAN_EOH_FAST_MENUS");
                fast_env=fast && !strcmp(fast,"1");
                image[EOH_UI_GATE]=image[EOH_MENU_GATE]=2;
                eoh_fast_menus=gpu_enabled ? spartanportgpu_eoh_fast_menus_flag() : &fast_env;
                runtime_pad_set_frame_gate(image+EOH_UI_GATE,image+EOH_MENU_GATE,image+EOH_PARITY,&eoh_battle_now,
                                           eoh_fast_menus,image+EOH_FAST_NOW);
                gate_on=eoh_ui_gate_on=1;
            }
            s[n++]=0x0f; s[n++]=0xb6; s[n++]=0x05;
            eoh_put_rel32(s+n,stub+n+4,t->gated==2 ? EOH_MENU_GATE : EOH_UI_GATE); n+=4;
            s[n++]=0x3c; s[n++]=0x01;
            s[n++]=0x77; s[n++]=0x1c;                                            /* ja body (+39) */
            s[n++]=0x72; s[n++]=0x19;                                            /* jb ret (+38) */
        } else {
        s[n++]=0x80; s[n++]=0x35; eoh_put_rel32(s+n,stub+7,counter); n+=4; s[n++]=1; /* xor byte [rip+counter],1 */
        s[n++]=0x74; s[n++]=0x01;                                                /* jz run */
        s[n++]=0xc3;                                                             /* ret: skipped this call */
        }
        /* run: call the task (rather than jump into it) with EOH_INSIDE raised, so UI animations it
         * updates keep their full step (eoh_frame_interval halves the step everywhere else). The
         * stack is entered at 8 mod 16 like the task itself; rax (the result) is left alone. */
        s[n++]=0xfe; s[n++]=0x05; eoh_put_rel32(s+n,stub+n+4,EOH_INSIDE); n+=4;  /* inc byte [rip+INSIDE] */
        s[n++]=0x48; s[n++]=0x83; s[n++]=0xec; s[n++]=0x08;                      /* sub rsp,8 */
        s[n++]=0xe8; eoh_put_rel32(s+n,stub+n+4,stub+n+4+4+6+1); n+=4;           /* call body */
        s[n++]=0x48; s[n++]=0x83; s[n++]=0xc4; s[n++]=0x08;                      /* add rsp,8 */
        s[n++]=0xfe; s[n++]=0x0d; eoh_put_rel32(s+n,stub+n+4,EOH_INSIDE); n+=4;  /* dec byte [rip+INSIDE] */
        s[n++]=0xc3;                                                             /* ret */
        memcpy(s+n,t->code,t->length);                                           /* body: the moved instructions */
        if (t->length==9 && t->code[4]==0xe9) {                                  /* ...ending in a jmp rel32 */
            int32_t rel; memcpy(&rel,t->code+5,4);
            eoh_put_rel32(s+n+5,stub+n+9,t->at+9+(int64_t)rel);
            n+=t->length;
        } else {
            n+=t->length;
            s[n]=0xe9; eoh_put_rel32(s+n+1,stub+n+5,t->at+t->length); n+=5;      /* jmp back */
        }
        if (n>EOH_SLOT-1) fail("internal: half-rate stub too long");
        s[EOH_SLOT-1]=0;
        unsigned char *code_page=(unsigned char *)((uintptr_t)(image+t->at) & ~(uintptr_t)0xfff);
        protect(code_page,0x2000,1|2|4);
        image[t->at]=0xe9; eoh_put_rel32(image+t->at+1,t->at+5,stub);
        for (unsigned j=5;j<t->length;++j) image[t->at+j]=0x90;
        protect(code_page,0x2000,1|4);
        printf("Runtime: %s runs on every second frame (30 FPS timing)\n",t->name);
    }
}
/* 60 FPS menu task group. The game runs every task through one of two identical run methods,
 * 0x92e540 (task vtable 0x1f90da0) and 0x92e700 (0x1f90de0): rdi = task, functor at +0x28, called
 * through functor vtable +0x10; the task's priority is at +0x18. Priority 0x41 is the menu and UI
 * update group (127 registrations: tips and tutorial windows, dialogs, results, menus, title,
 * pause, network menus, battle HUD layouts...). Their own frame counters ran twice as fast at 60 FPS
 * (measured 2026-11-18: the tips page flip took 233-250 ms against 450-483 ms at 30 FPS, while the
 * ccUiManager-driven carousel already matched). Both run methods now jump to a stub that asks
 * eoh_task_gate(task): 2 run now (other groups, fights, tasks that keep their own half-rate counter),
 * 1 run with EOH_INSIDE raised (a gated frame), 0 skip. The pad frame gate makes sure no button
 * press falls on a skipped frame. SPARTAN_EOH_TASK_LOG=1 prints each distinct group task once. */
static int eoh_task_log;
/* Menu classes (object vtables) measured correct at 60 updates a second: in Original pace they keep
 * running on every frame (smooth), in Fast menus they run twice as fast like the rest.
 * SPARTAN_EOH_MENU_SMOOTH=<hex vtables, comma separated>|none|all replaces the list (tests; all:
 * every group task but those with their own half-rate counter).
 *   0x1f843e0 Mode Select (carousel 1083-1200 ms at 60 against 1100-1180 at 30, 2026-11-18)
 *   0x1f77c20 tips and tutorial window (ccUiModeTutorial): its page and close fades step a fixed
 *             amount per update (eoh_ui_steps_60fps); its scroll bar and pages follow animations
 * Tried and taken back: no per-update counter in their objects (SPARTAN_EOH_MENU_WATCH), but at
 * 60 updates the highlight bar raced and smeared between rows (owner run 2026-11-18, counters
 * outside the watched bytes, likely the shared list layout):
 *   0x1f6c750 Free Battle menu, 0x1f83b70 character select, 0x1f83ec0 stage select,
 *   0x1f6dc20 Customize, 0x1f76690 player cards, 0x1f709d0/0x1f70b90 Gallery,
 *   0x1f76ec0/0x1f77100 Shop, 0x1f6cc20 menu background, 0x1f7ddb0 dialog.
 * Kept gated (they count frames): title 0x1f857a0 (+0x78 attract countdown), loading tips
 * 0x1f7e660 (+0x60, +0x64), online dialog 0x1f8f840 (+0x27c), tips manager 0x1e24da0 and
 * 0x1e21ba0 (+0xa4), sound effects 0x1f8fb80. */
static uint64_t eoh_smooth_vt[32]={0x1f843e0,0x1f77c20};
static unsigned eoh_smooth_count=2;
/* Every menu class updates on every frame by default (2026-11-19): menus, the button reader and the
 * guide must update at the same rate, or one press is seen twice (traced: Speedwagon's selection
 * line cut after 433 ms against 1400-1633 ms at 30 FPS; all at every frame: 1567 ms). The counters
 * they keep are fixed one by one (eoh_ui_steps_60fps, the guide limits). The list above is then
 * only used with SPARTAN_EOH_MENU_SMOOTH=<list> or none. */
static int eoh_smooth_all=1;
/* SPARTAN_EOH_MENU_WATCH=1 (tests, with SPARTAN_EOH_MENU_SMOOTH=all): finds the per-update steps a
 * menu class keeps in its own object, to tell which menus can update on every frame. Each run of a
 * group task compares the first 0x300 bytes of its object with the last run; a dword that moves by
 * the same amount on 8 runs in a row (a whole number by 1 to 4, or a float) prints one
 * "MenuCounter:" line per class, offset and step. Counters already kept at the original pace (state
 * machines, UI animations) move on every second run only at 60 updates, so they are not listed. */
enum { EOH_WATCH_WORDS=0xc0, EOH_WATCH_SLOTS=48, EOH_WATCH_SEEN=1024 };
typedef struct {
    uint64_t object, vt; unsigned used;
    uint32_t last[EOH_WATCH_WORDS]; int32_t step[EOH_WATCH_WORDS]; float fstep[EOH_WATCH_WORDS];
    unsigned char kind[EOH_WATCH_WORDS], run[EOH_WATCH_WORDS];
} EohWatch;
static EohWatch *eoh_watch;
static void eoh_watch_run(uint64_t object, uint64_t vt) {
    static unsigned clock;
    static uint64_t seen[EOH_WATCH_SEEN][2]; static unsigned seen_count;
    EohWatch *w=0, *oldest=eoh_watch;
    for (unsigned i=0;i<EOH_WATCH_SLOTS && !w;++i) {
        if (eoh_watch[i].object==object && eoh_watch[i].vt==vt) w=eoh_watch+i;
        else if (eoh_watch[i].used<oldest->used) oldest=eoh_watch+i;
    }
    const volatile uint32_t *now=(const volatile uint32_t *)(uintptr_t)object;
    if (!w) {
        w=oldest; memset(w,0,sizeof(*w)); w->object=object; w->vt=vt; w->used=++clock;
        for (unsigned i=0;i<EOH_WATCH_WORDS;++i) w->last[i]=now[i];
        return;
    }
    w->used=++clock;
    for (unsigned i=0;i<EOH_WATCH_WORDS;++i) {
        const uint32_t v=now[i], old=w->last[i];
        w->last[i]=v;
        const int32_t d=(int32_t)(v-old);
        float fv, fo; memcpy(&fv,&v,4); memcpy(&fo,&old,4);
        const float fd=fv-fo;
        unsigned char kind=0;
        if (d && d>=-4 && d<=4) kind=1;
        else if (v!=old && isnormal(fv) && isnormal(fo) && fabsf(fv)<1e6f && fabsf(fo)<1e6f) kind=2;
        const int same=kind && kind==w->kind[i] &&
                       (kind==1 ? d==w->step[i] : fabsf(fd-w->fstep[i])<=1e-3f*fabsf(w->fstep[i]));
        if (!same) { w->kind[i]=kind; w->step[i]=d; w->fstep[i]=fd; w->run[i]=kind ? 1 : 0; continue; }
        if (w->run[i]<255) ++w->run[i];
        if (w->run[i]!=8) continue;
        const uint64_t key=(vt<<16)^((uint64_t)i<<2)^kind,
                       key2=kind==1 ? (uint64_t)(int64_t)d : (uint64_t)llrintf(fd*10000.0f);
        unsigned j=0;
        while (j<seen_count && (seen[j][0]!=key || seen[j][1]!=key2)) ++j;
        if (j<seen_count) continue;
        if (seen_count<EOH_WATCH_SEEN) { seen[seen_count][0]=key; seen[seen_count][1]=key2; ++seen_count; }
        if (kind==1) printf("MenuCounter: vt=%llx off=0x%x int %+d (now %d)%c",(unsigned long long)vt,i*4,(int)d,(int)(int32_t)v,10);
        else printf("MenuCounter: vt=%llx off=0x%x float %+g (now %g)%c",(unsigned long long)vt,i*4,(double)fd,(double)fv,10);
        fflush(stdout);
    }
}
static ABI int eoh_task_gate(uint64_t task) {
    if (*(volatile int32_t *)(uintptr_t)(task+0x18)!=0x41) return 2;
    const unsigned mode=image[EOH_MENU_GATE];
    const uint64_t base=(uint64_t)(uintptr_t)image;
    const uint64_t functor=*(volatile uint64_t *)(uintptr_t)(task+0x28);
    const uint64_t fn=functor ? *(volatile uint64_t *)(uintptr_t)(functor+0x10)-base : 0;
    const uint64_t object=functor ? *(volatile uint64_t *)(uintptr_t)(functor+0x8) : 0;
    const uint64_t object_vt=object>base && object<base+0x40000000000ull ? *(volatile uint64_t *)(uintptr_t)object-base : 0;
    if (eoh_task_log) {
        static uint64_t seen[256][2]; static unsigned count;
        unsigned i=0;
        while (i<count && (seen[i][0]!=fn || seen[i][1]!=object_vt)) ++i;
        if (i==count && count<256) {
            seen[count][0]=fn; seen[count][1]=object_vt; ++count;
            printf("TaskGroup: fn=%llx object_vt=%llx gate=%u%c",(unsigned long long)fn,(unsigned long long)object_vt,mode,10);
            fflush(stdout);
        }
    }
    const int smooth=eoh_fast_menus && *eoh_fast_menus ? 1 : 2;
    int run=(int)mode;
    /* These keep their own every-other-call counter (eoh_tasks): gating them too would halve them twice. */
    if (mode==2 || fn==0x85d480 || fn==0x8fdff0 || object_vt==0x1f8fbb0) run=2;
    else if (eoh_smooth_all) run=smooth;
    else for (unsigned i=0;i<eoh_smooth_count;++i)
        if (object_vt==eoh_smooth_vt[i]) { run=smooth; break; }
    if (eoh_watch && run && object_vt) eoh_watch_run(object,object_vt);
    return run;
}
static void eoh_task_group_install(unsigned char *image) {
    if (!eoh_ui_gate_on) return;
    const char *log=getenv("SPARTAN_EOH_TASK_LOG");
    eoh_task_log=log && !strcmp(log,"1");
    const char *smooth=getenv("SPARTAN_EOH_MENU_SMOOTH");
    if (smooth && !strcmp(smooth,"all")) {
        eoh_smooth_all=1;
    } else if (smooth) {
        eoh_smooth_all=0;
        eoh_smooth_count=0;
        for (const char *p=smooth; *p && strcmp(smooth,"none") && eoh_smooth_count<32;) {
            char *end;
            const unsigned long long vt=strtoull(p,&end,16);
            if (end==p) break;
            eoh_smooth_vt[eoh_smooth_count++]=vt;
            p=*end==',' ? end+1 : end;
        }
        printf("Runtime: %u menu classes stay smooth (SPARTAN_EOH_MENU_SMOOTH)%c",eoh_smooth_count,10);
    }
    const char *watch=getenv("SPARTAN_EOH_MENU_WATCH");
    if (watch && !strcmp(watch,"1")) {
        eoh_watch=calloc(EOH_WATCH_SLOTS,sizeof(*eoh_watch));
        if (eoh_watch) puts("Runtime: TEST: menu objects watched for per-update counters (SPARTAN_EOH_MENU_WATCH)");
    }
    static const unsigned char run[10]={0x48,0x8b,0x7f,0x28,0x48,0x8b,0x07,0xff,0x60,0x10};
    static const uint64_t sites[2]={0x92e540,0x92e700};
    for (int i=0;i<2;++i) if (memcmp(image+sites[i],run,10)) {
        puts("Runtime: 60 FPS menu task group not gated (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    const uint64_t host=(uint64_t)(uintptr_t)eoh_task_gate, inside=(uint64_t)(uintptr_t)(image+EOH_INSIDE);
    unsigned n=0;
    s[n++]=0x57;                                                       /* push rdi (rsp 16-aligned) */
    s[n++]=0x48; s[n++]=0xb8; memcpy(s+n,&host,8); n+=8;               /* mov rax,eoh_task_gate */
    s[n++]=0xff; s[n++]=0xd0;                                          /* call rax */
    s[n++]=0x5f;                                                       /* pop rdi */
    s[n++]=0x3c; s[n++]=0x01;                                          /* cmp al,1 */
    const unsigned ja_at=n; s[n++]=0x77; s[n++]=0;                     /* ja go */
    const unsigned jb_at=n; s[n++]=0x72; s[n++]=0;                     /* jb ret */
    s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&inside,8); n+=8;             /* movabs r11,&EOH_INSIDE */
    s[n++]=0x41; s[n++]=0xfe; s[n++]=0x03;                             /* inc byte [r11] */
    s[n++]=0x48; s[n++]=0x83; s[n++]=0xec; s[n++]=0x08;                /* sub rsp,8 */
    const unsigned call_at=n; s[n++]=0xe8; n+=4;                       /* call go */
    s[n++]=0x48; s[n++]=0x83; s[n++]=0xc4; s[n++]=0x08;                /* add rsp,8 */
    s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&inside,8); n+=8;             /* movabs r11,&EOH_INSIDE */
    s[n++]=0x41; s[n++]=0xfe; s[n++]=0x0b;                             /* dec byte [r11] */
    const unsigned ret_at=n; s[n++]=0xc3;                              /* ret */
    const unsigned go=n; memcpy(s+n,run,10); n+=10;                    /* go: the original run method */
    s[ja_at+1]=(unsigned char)(go-(ja_at+2));
    s[jb_at+1]=(unsigned char)(ret_at-(jb_at+2));
    const int32_t rel=(int32_t)(go-(call_at+5)); memcpy(s+call_at+1,&rel,4);
    protect(s,page_size,1|4);
    for (int i=0;i<2;++i) {
        unsigned char *page=(unsigned char *)((uintptr_t)(image+sites[i]) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        const int ok=install_jump(sites[i],10,s);
        protect(page,0x2000,1|4);
        if (!ok) fail("menu task group stub out of jump range");
    }
    puts("Runtime: 60 FPS menu task group (priority 0x41) follows the pad frame gate");
}

/* 60 FPS: menu steps of a fixed amount per update. Menus now update either 30 times a second
 * (gated, with EOH_INSIDE raised) or 60 (smooth menus, Fast menus, fights), so a fixed step per
 * update has to be half as large outside a half-rate task.
 * Fades: every reader of a UI animation's alpha (FUN_009725c0, 12 callers) adds a constant to it and
 * writes it back (FUN_009725a0): the tips and tutorial window's page and close fades (0.15 per
 * update, a page flip took 7 + 7 updates), the online battle info (0.1), the loading screen tips
 * (0.15, 0.25, 0.05) and a common menu element's fade-out (0.2, 0x81b820). Each site's 8-byte AVX
 * instruction reads its constant rip-relative; the stub runs it with the constant (inside a
 * half-rate task) or with half of it (outside). r11 is free at every site (a call precedes it). The
 * twelfth reader, FUN_007d6670, takes its step as an argument and has no callers.
 * The menu guide character (GuideCharParam, cmn_guide_layout: Speedwagon on the main menu, the Free
 * Battle hosts, ...) counts its frames on its owner's update. FUN_0081ce90 slides the speech bubble
 * out when the voice ends or once +0x15c passes 89 frames (3 s at 30 updates); FUN_0081d7c0 waits
 * until +0x194 reaches the wait at +0x198. At 60 updates a second (outside a half-rate task, or with
 * Fast menus: EOH_FAST_NOW, so Fast menus never cut a voice line's bubble) both limits are doubled.
 * SPARTAN_EOH_UI_STEPS=0 leaves the fades alone (to compare). */
static unsigned char *eoh_ui_steps_page; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_ui_steps_60fps(unsigned char *image, uint64_t size) {
    static const struct { uint64_t at; unsigned char op[4]; float step; } fades[]={
        {0x76baf8,{0xc5,0xfa,0x58,0x0d},-0.15f}, /* tips window page fades out: vaddss xmm1,xmm0,[c] */
        {0x76bbb8,{0xc5,0xfa,0x58,0x0d},0.15f},  /* the next page fades in */
        {0x76bd18,{0xc5,0xfa,0x58,0x0d},-0.15f}, /* the window closes */
        {0x7a422a,{0xc5,0xfa,0x58,0x0d},0.1f},   /* online battle info (ccUiNetBattleInfo) */
        {0x7a42ea,{0xc5,0xfa,0x58,0x0d},-0.1f},
        {0x7d50f0,{0xc5,0xfa,0x10,0x15},-0.15f}, /* loading tips (ccUiCmnTips): vmovss xmm2,[c], also +0x184 */
        {0x7d67e2,{0xc5,0xfa,0x58,0x05},0.25f},  /* loading tips (ccUiWitticismTips): vaddss xmm0,xmm0,[c] */
        {0x7d68a5,{0xc5,0xfa,0x58,0x05},-0.25f},
        {0x7d69f2,{0xc5,0xfa,0x58,0x05},0.05f},
        {0x7d6ab2,{0xc5,0xfa,0x58,0x05},-0.05f},
        {0x81b887,{0xc5,0xfa,0x58,0x0d},-0.2f},  /* common menu element fade-out */
    };
    enum { FADES=sizeof(fades)/sizeof(*fades), SLOT=80,
           CLOSE=0x81cf68, CLOSE_KEEP=0x81cf83, WAIT=0x81d7db, WAIT_MORE=0x81d838 };
    static const unsigned char close_code[5]={0x83,0xfa,0x59,0x7c,0x16},          /* cmp edx,0x59; jl KEEP */
                               wait_code[8]={0x3b,0x83,0x98,1,0,0,0x7c,0x55};     /* cmp eax,[rbx+0x198]; jl MORE */
    const char *e=getenv("SPARTAN_EOH_UI_STEPS");
    const int fades_on=!(e && !strcmp(e,"0"));
    int ok=CLOSE+5<=size && WAIT+8<=size && !memcmp(image+CLOSE,close_code,5) && !memcmp(image+WAIT,wait_code,8);
    for (unsigned i=0;i<FADES && ok;++i) {
        const unsigned char *at=image+fades[i].at;
        int32_t rel; float c;
        if (fades[i].at+8>size || memcmp(at,fades[i].op,4)) { ok=0; break; }
        memcpy(&rel,at+4,4);
        const uint64_t constant=fades[i].at+8+(int64_t)rel;
        if (constant+4>size) { ok=0; break; }
        memcpy(&c,image+constant,4);
        ok=c==fades[i].step;
    }
    if (!ok) { puts("Runtime: 60 FPS menu steps not adjusted (unexpected code)"); return; }
    unsigned char *s=allocate(page_size);
    const uint64_t inside=(uint64_t)(uintptr_t)(image+EOH_INSIDE), fast=(uint64_t)(uintptr_t)(image+EOH_FAST_NOW);
#define EMIT_ABS_JMP(k,target) do { const uint64_t t_=(uint64_t)(uintptr_t)(target); \
        s[(k)++]=0xff; s[(k)++]=0x25; memset(s+(k),0,4); (k)+=4; memcpy(s+(k),&t_,8); (k)+=8; } while (0)
#define EMIT_TEST(k,addr) do { const uint64_t a_=(addr); s[(k)++]=0x49; s[(k)++]=0xbb; memcpy(s+(k),&a_,8); (k)+=8; \
        s[(k)++]=0x41; s[(k)++]=0x80; s[(k)++]=0x3b; s[(k)++]=0; } while (0)        /* movabs r11,addr; cmp byte [r11],0 */
    unsigned k=0;
    /* Guide bubble limit: cmp edx,0x59 / jl KEEP, or 179 at 60 updates. */
    const unsigned close_stub=k;
    EMIT_TEST(k,inside); const unsigned c_je=k; s[k++]=0x74; s[k++]=0;           /* je doubled */
    EMIT_TEST(k,fast); const unsigned c_jne=k; s[k++]=0x75; s[k++]=0;            /* jne doubled */
    s[k++]=0x83; s[k++]=0xfa; s[k++]=0x59;                                       /* cmp edx,0x59 */
    const unsigned c_jl1=k; s[k++]=0x7c; s[k++]=0;                               /* jl keep */
    EMIT_ABS_JMP(k,image+CLOSE+5);
    const unsigned c_doubled=k;
    s[k++]=0x81; s[k++]=0xfa; s[k++]=0xb3; s[k++]=0; s[k++]=0; s[k++]=0;         /* cmp edx,179 */
    const unsigned c_jl2=k; s[k++]=0x7c; s[k++]=0;                               /* jl keep */
    EMIT_ABS_JMP(k,image+CLOSE+5);
    const unsigned c_keep=k; EMIT_ABS_JMP(k,image+CLOSE_KEEP);
    s[c_je+1]=(unsigned char)(c_doubled-(c_je+2)); s[c_jne+1]=(unsigned char)(c_doubled-(c_jne+2));
    s[c_jl1+1]=(unsigned char)(c_keep-(c_jl1+2)); s[c_jl2+1]=(unsigned char)(c_keep-(c_jl2+2));
    /* Guide wait: cmp eax,[rbx+0x198] / jl MORE, or twice the wait at 60 updates. */
    k=(k+15)&~15u;
    const unsigned wait_stub=k;
    EMIT_TEST(k,inside); const unsigned w_je=k; s[k++]=0x74; s[k++]=0;
    EMIT_TEST(k,fast); const unsigned w_jne=k; s[k++]=0x75; s[k++]=0;
    memcpy(s+k,wait_code,6); k+=6;                                               /* cmp eax,[rbx+0x198] */
    const unsigned w_jl1=k; s[k++]=0x7c; s[k++]=0;                               /* jl more */
    EMIT_ABS_JMP(k,image+WAIT+8);
    const unsigned w_doubled=k;
    static const unsigned char twice[13]={0x44,0x8b,0x9b,0x98,1,0,0,             /* mov r11d,[rbx+0x198] */
                                          0x45,0x01,0xdb,                        /* add r11d,r11d */
                                          0x44,0x39,0xd8};                       /* cmp eax,r11d */
    memcpy(s+k,twice,13); k+=13;
    const unsigned w_jl2=k; s[k++]=0x7c; s[k++]=0;
    EMIT_ABS_JMP(k,image+WAIT+8);
    const unsigned w_more=k; EMIT_ABS_JMP(k,image+WAIT_MORE);
    s[w_je+1]=(unsigned char)(w_doubled-(w_je+2)); s[w_jne+1]=(unsigned char)(w_doubled-(w_jne+2));
    s[w_jl1+1]=(unsigned char)(w_more-(w_jl1+2)); s[w_jl2+1]=(unsigned char)(w_more-(w_jl2+2));
    /* Fades: the instruction with the full step inside a half-rate task, else with half of it. */
    k=(k+15)&~15u;
    const unsigned fade_stubs=k;
    if (fade_stubs+FADES*SLOT>0x480 || page_size<0x480) fail("internal: menu step stubs overflow");
    for (unsigned i=0;i<FADES && fades_on;++i) {
        unsigned char *f=s+fade_stubs+i*SLOT;
        const float full=fades[i].step, half=full*0.5f;
        unsigned n=0;
        const uint64_t a=inside;
        f[n++]=0x49; f[n++]=0xbb; memcpy(f+n,&a,8); n+=8;                       /* movabs r11,&EOH_INSIDE */
        f[n++]=0x41; f[n++]=0x80; f[n++]=0x3b; f[n++]=0;                         /* cmp byte [r11],0 */
        f[n++]=0x75; f[n++]=22;                                                  /* jne full (+22) */
        memcpy(f+n,fades[i].op,4); { const int32_t r=64-(n+8); memcpy(f+n+4,&r,4); } n+=8;   /* [half] */
        { const uint64_t b=(uint64_t)(uintptr_t)(image+fades[i].at+8);
          f[n++]=0xff; f[n++]=0x25; memset(f+n,0,4); n+=4; memcpy(f+n,&b,8); n+=8; }
        memcpy(f+n,fades[i].op,4); { const int32_t r=60-(n+8); memcpy(f+n+4,&r,4); } n+=8;   /* full: [full] */
        { const uint64_t b=(uint64_t)(uintptr_t)(image+fades[i].at+8);
          f[n++]=0xff; f[n++]=0x25; memset(f+n,0,4); n+=4; memcpy(f+n,&b,8); n+=8; }
        if (n!=60) fail("internal: menu fade stub size");
        memcpy(f+60,&full,4); memcpy(f+64,&half,4);
    }
    /* Screen fades (FadeMng, FUN_009690c0): the alpha +0x34 moves by the step +0x38 (1 / the fade's
     * length in 30 FPS frames, FUN_00969200...) on every call. It used to run on every second frame
     * (30 updates a second, owner 2026-11-19: "fade to black still looks 30 fps"); now it runs every
     * frame and these stubs halve the step outside a half-rate task. */
    enum { FADE_IN=0x9690f3, FADE_OUT=0x969104, FADE_BACK=0x96910e };
    static const unsigned char fade_in[10]={0xc5,0xfa,0x10,0x43,0x38, 0xc5,0xfa,0x58,0x4b,0x34},   /* vmovss xmm0,[rbx+0x38]; vaddss xmm1,xmm0,[rbx+0x34] */
                               fade_out[10]={0xc5,0xfa,0x10,0x43,0x34, 0xc5,0xfa,0x5c,0x4b,0x38};  /* vmovss xmm0,[rbx+0x34]; vsubss xmm1,xmm0,[rbx+0x38] */
    const int screen_fades=fades_on && FADE_BACK<size && !memcmp(image+FADE_IN,fade_in,10) && !memcmp(image+FADE_OUT,fade_out,10);
    /* Instant fades (step 1: one 30 FPS frame) keep the full step: halved, the cut back from black
     * showed one half-lit frame at 60 FPS that the 30 FPS game never shows (Diavolo's DHA,
     * 2026-11-24: brightness 17 then 36 at 60 FPS, straight to 36 at 30 FPS). */
    const unsigned fade_in_stub=0x480, fade_out_stub=0x4ba, half_cell=0x4f8, instant_cell=0x4fc;
    if (screen_fades) {
        const float half=0.5f, instant=0.999f; memcpy(s+half_cell,&half,4); memcpy(s+instant_cell,&instant,4);
        for (int out=0;out<2;++out) {
            unsigned j=out ? fade_out_stub : fade_in_stub;
            s[j++]=0xc5; s[j++]=0xfa; s[j++]=0x10; s[j++]=0x43; s[j++]=0x38;         /* vmovss xmm0,[rbx+0x38]: the step */
            s[j++]=0xc5; s[j++]=0xf8; s[j++]=0x2f; s[j++]=0x05;                      /* vcomiss xmm0,[rip+instant] */
            { const int32_t r=(int32_t)instant_cell-(int32_t)(j+4); memcpy(s+j,&r,4); j+=4; }
            s[j++]=0x73; s[j++]=24;                                                  /* jae: full step (instant fade) */
            EMIT_TEST(j,inside); s[j++]=0x75; s[j++]=8;                              /* jne: full step inside */
            s[j++]=0xc5; s[j++]=0xfa; s[j++]=0x59; s[j++]=0x05;                      /* vmulss xmm0,xmm0,[rip+half] */
            { const int32_t r=(int32_t)half_cell-(int32_t)(j+4); memcpy(s+j,&r,4); j+=4; }
            if (!out) { s[j++]=0xc5; s[j++]=0xfa; s[j++]=0x58; s[j++]=0x4b; s[j++]=0x34; }   /* vaddss xmm1,xmm0,[rbx+0x34] */
            else { s[j++]=0xc5; s[j++]=0xfa; s[j++]=0x10; s[j++]=0x4b; s[j++]=0x34;            /* vmovss xmm1,[rbx+0x34] */
                   s[j++]=0xc5; s[j++]=0xf2; s[j++]=0x5c; s[j++]=0xc8; }                       /* vsubss xmm1,xmm1,xmm0 */
            EMIT_ABS_JMP(j,image+FADE_BACK);
            if (j>(out ? half_cell : fade_out_stub)) fail("internal: screen fade stub size");
        }
    }
#undef EMIT_ABS_JMP
#undef EMIT_TEST
    protect(s,page_size,1|4);
    int jumps=1;
    unsigned char *page=(unsigned char *)((uintptr_t)(image+CLOSE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    jumps&=install_jump(CLOSE,5,s+close_stub);
    jumps&=install_jump(WAIT,8,s+wait_stub);
    protect(page,0x2000,1|4);
    for (unsigned i=0;i<FADES && fades_on;++i) {
        page=(unsigned char *)((uintptr_t)(image+fades[i].at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        jumps&=install_jump(fades[i].at,8,s+fade_stubs+i*SLOT);
        protect(page,0x2000,1|4);
    }
    if (screen_fades) {
        page=(unsigned char *)((uintptr_t)(image+FADE_IN) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        jumps&=install_jump(FADE_IN,10,s+fade_in_stub);
        jumps&=install_jump(FADE_OUT,10,s+fade_out_stub);
        protect(page,0x2000,1|4);
        puts("Runtime: screen fades update every frame with half steps");
    } else {
        puts("Runtime: screen fades not adjusted (unexpected code or SPARTAN_EOH_UI_STEPS=0)");
    }
    if (!jumps) fail("menu step stubs out of jump range");
    eoh_ui_steps_page=s;
    printf("Runtime: menu guide bubble limits follow the menu's update rate%s\n",
           fades_on ? "; 11 menu fades step half as far at 60 updates a second" : " (menu fades left alone: SPARTAN_EOH_UI_STEPS=0)");
}

/* Key repeat (holding a direction in menus). The engine's pad layer (nucc, FUN_00cded50) is timed
 * in ms: a held button repeats after 200 ms, then every 10 ms (FUN_009e30e0(pad, 200, 10) at
 * 0x9dc921, stored at 0x22b8d40/44), and it sets the repeat bit at most once per update, so a held
 * direction repeats on every frame: 30 steps a second on the PS4, 60 at 60 FPS for a menu that
 * updates every frame. The interval is 33 ms at 60 FPS (SPARTAN_EOH_KEY_REPEAT_MS=<ms> overrides,
 * 10 is the original): every second frame at 60 FPS, the PS4's 30 steps a second. */
/* 60 FPS: a held direction in menus repeats 30 times a second, as on the PS4.
 * Measured 2026-11-25 (SPARTAN_EOH_MENU_PAD_LOG, character select): at 30 FPS a held direction moves
 * the cursor once per frame after the 200 ms delay (30 squares a second); at 60 FPS the menu button
 * reader's repeat mask (+0x2c, vtable 0x1f90f10, read by menus through slot +0x48) stayed set on
 * every frame, so the cursor moved 60 squares a second (owner: "pretty fast compared to native").
 * The reader's update (slot +0x28, FUN_00936bf0) is wrapped: after it runs, a repeat bit that was
 * passed on the frame before is held back for this frame, so a held direction repeats on every
 * second frame. A new press is always passed (its bit was not passed the frame before), and the
 * pressed mask (+0x24) is not touched. SPARTAN_EOH_MENU_REPEAT=0 leaves the reader alone. */
typedef ABI void (*EohReaderUpdate)(uint64_t);
static EohReaderUpdate eoh_reader_update;
static volatile long eoh_reader_calls, eoh_reader_held;
static ABI void eoh_reader_update_60fps(uint64_t reader) {
    /* One slot per reader (several may be updated every frame; one shared slot reset on every call
     * and held nothing back, 2026-11-25). */
    static struct { uint64_t reader; uint32_t passed; } seen[16];
    eoh_reader_update(reader);
    unsigned i=0;
    while (i<16 && seen[i].reader && seen[i].reader!=reader) ++i;
    if (i==16) i=(unsigned)((reader>>4)%16);                           /* full: reuse one */
    if (seen[i].reader!=reader) { seen[i].reader=reader; seen[i].passed=0; }
    uint32_t *repeat=(uint32_t *)(uintptr_t)(reader+0x2c);
    const uint32_t now=*repeat & ~seen[i].passed;
    if (now!=*repeat) __sync_fetch_and_add(&eoh_reader_held,1);
    __sync_fetch_and_add(&eoh_reader_calls,1);
    seen[i].passed=now;
    *repeat=now;
}
static void eoh_menu_repeat_60fps(unsigned char *image) {
    enum { SLOT=0x1f90f38, UPDATE=0x936bf0 };
    const char *e=getenv("SPARTAN_EOH_MENU_REPEAT");
    if (e && !strcmp(e,"0")) { puts("Runtime: 60 FPS menu repeat left alone (SPARTAN_EOH_MENU_REPEAT=0)"); return; }
    uint64_t cur=0; memcpy(&cur,image+SLOT,8);
    if (cur!=(uint64_t)(uintptr_t)(image+UPDATE)) { puts("Runtime: 60 FPS menu repeat not adjusted (unexpected table)"); return; }
    eoh_reader_update=(EohReaderUpdate)(uintptr_t)cur;
    const uint64_t to=(uint64_t)(uintptr_t)eoh_reader_update_60fps;
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SLOT) & ~(uintptr_t)0xfff);
    protect(page,0x1000,2|4);                                          /* read-only data segment */
    memcpy(image+SLOT,&to,8);
    protect(page,0x1000,4);
    puts("Runtime: 60 FPS held menu directions repeat 30 times a second");
}
static void eoh_key_repeat_60fps(unsigned char *image, uint64_t size) {
    const char *e=getenv("SPARTAN_EOH_KEY_REPEAT_MS");
    if (!e || !*e) e="33";   /* default at 60 FPS since 2026-11-19; 10 is the original */
    enum { SITE=0x9dc926 };                                            /* mov edx,10 */
    static const unsigned char code[5]={0xba,0x0a,0,0,0};
    const int ms=atoi(e);
    if (ms<1 || ms>1000 || SITE+5>size || memcmp(image+SITE,code,5)) {
        puts("Runtime: key repeat interval left alone (SPARTAN_EOH_KEY_REPEAT_MS out of range or unexpected code)");
        return;
    }
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SITE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int32_t v=ms; memcpy(image+SITE+1,&v,4);
    protect(page,0x2000,1|4);
    printf("Runtime: menu key repeat every %d ms after the 200 ms delay (SPARTAN_EOH_KEY_REPEAT_MS)\n",ms);
}

/* Duel timers (vtable 0x1eaf2b0) measure frames against the battle clock [[0x2094a60]+0x28]+0x23c,
 * plus +0x240 when a timer asks for it: start FUN_00336e90 (47 callers), now FUN_00336ec0, expired
 * FUN_00336f00 (106), elapsed FUN_00336f40 (123), and two "in seconds" helpers that divide by 30.0
 * (FUN_00336f70, FUN_00337000), so the clock counts 30 per second on the PS4. They time Dual Combo
 * windows (DualComboModeFrame, FUN_004db820) and many other things. These six functions are the only
 * readers of the clock besides one "== 2" check (0x32fa0f), so they read half of it instead: each
 * "mov reg,[base+0x23c]" and "add reg,[base+0x240]" jumps to a stub that halves the value. r11 is
 * scratch (the functions are leaves and never use it). SPARTAN_EOH_HALF_CLOCK=0 turns this off. */
static void eoh_half_clock(unsigned char *image) {
    const char *e=getenv("SPARTAN_EOH_HALF_CLOCK");
    if (e && !strcmp(e,"0")) { puts("Runtime: duel timers keep the full battle clock (SPARTAN_EOH_HALF_CLOCK=0)"); return; }
    static const uint64_t loads[6]={0x336e9e,0x336ece,0x336f23,0x336f5a,0x336f7e,0x337015};
    static const uint64_t adds[6]={0x336ea8,0x336ed8,0x336f2f,0x336f64,0x336f88,0x33701f};
    for (int i=0;i<6;++i) {
        const unsigned char *l=image+loads[i], *a=image+adds[i];
        if (l[0]!=0x8b || memcmp(l+2,"\x3c\x02\0\0",4) || (l[1]&0xc0)!=0x80 || (l[1]&7)==4 ||
            a[0]!=0x03 || a[1]!=l[1] || memcmp(a+2,"\x40\x02\0\0",4)) {
            printf("Runtime: duel timer clock left alone: unexpected code at 0x%" PRIx64 "\n",loads[i]);
            return;
        }
    }
    uint64_t stub=EOH_CLOCK_STUBS;
    for (int i=0;i<6;++i) {
        const unsigned char modrm=image[loads[i]+1], dst=(modrm>>3)&7, base=modrm&7;
        unsigned char *s=image+stub;
        memcpy(s,image+loads[i],6);                                   /* mov dst,[base+0x23c] */
        s[6]=0xd1; s[7]=(unsigned char)(0xe8|dst);                    /* shr dst,1 */
        s[8]=0xe9; eoh_put_rel32(s+9,stub+13,loads[i]+6);             /* jmp back */
        const uint64_t load_stub=stub; stub+=13;
        s=image+stub;
        s[0]=0x44; s[1]=0x8b; s[2]=(unsigned char)(0x98|base);        /* mov r11d,[base+0x240] */
        memcpy(s+3,"\x40\x02\0\0",4);
        s[7]=0x41; s[8]=0xd1; s[9]=0xeb;                              /* shr r11d,1 */
        s[10]=0x44; s[11]=0x01; s[12]=(unsigned char)(0xd8|dst);      /* add dst,r11d */
        s[13]=0xe9; eoh_put_rel32(s+14,stub+18,adds[i]+6);            /* jmp back */
        const uint64_t add_stub=stub; stub+=18;
        unsigned char *page=(unsigned char *)((uintptr_t)(image+loads[i]) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        image[loads[i]]=0xe9; eoh_put_rel32(image+loads[i]+1,loads[i]+5,load_stub); image[loads[i]+5]=0x90;
        image[adds[i]]=0xe9; eoh_put_rel32(image+adds[i]+1,adds[i]+5,add_stub); image[adds[i]+5]=0x90;
        protect(page,0x2000,1|4);
    }
    if (stub>EOH_CLOCK_STUBS+192) fail("internal: duel timer stubs overflow");
    puts("Runtime: duel timers count the battle clock at 30 per second (SPARTAN_EOH_HALF_CLOCK)");
}
/* On when SPARTAN_EOH_FRAME_INTERVAL is 1 (play-eoh-60fps.bat), off when it is set to anything
 * else, and otherwise as the in-game menu's Performance tab says (spartanport.ini eoh_60fps). The
 * menu shows what this launch runs at once the code below is confirmed to be Eyes of Heaven. */

/* 60 FPS: things in combat that the game does once per frame with a fixed amount.
 * Regeneration: the health object's update (FUN_00519d40, vtable 0x1f5ca28) adds +0x90 (2.0) through
 * FUN_0051a300 on every call while the health is under the recoverable limit (+0x8c). Measured with
 * SPARTAN_EOH_HEALTH_LOG: one tick per 33 ms at 30 FPS, per 17 ms at 60 FPS. The call at 0x519eb1
 * now happens only on frames where EOH_PARITY is 0. r11 is free at a call site. */
static unsigned char *eoh_loop_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_combat_60fps(unsigned char *image, uint64_t size) {
    enum { REGEN_CALL=0x519eb1, CHANGE=0x51a300 };
    static const unsigned char call[5]={0xe8,0x4a,0x04,0x00,0x00};        /* call FUN_0051a300 */
    if (REGEN_CALL+5>size || memcmp(image+REGEN_CALL,call,5)) {
        printf("Runtime: 60 FPS regeneration not adjusted (unexpected code)\n");
        return;
    }
    unsigned char *st=allocate(page_size);
    unsigned n=0;
    const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY), target=(uint64_t)(uintptr_t)(image+CHANGE);
    const uint64_t resume=(uint64_t)(uintptr_t)(image+REGEN_CALL+5);
    st[n++]=0x49; st[n++]=0xbb; memcpy(st+n,&parity,8); n+=8;          /* movabs r11,&EOH_PARITY */
    st[n++]=0x41; st[n++]=0x80; st[n++]=0x3b; st[n++]=0x00;            /* cmp byte [r11],0 */
    st[n++]=0x75; st[n++]=0x0d;                                        /* jne skip */
    st[n++]=0x49; st[n++]=0xbb; memcpy(st+n,&target,8); n+=8;          /* movabs r11,FUN_0051a300 */
    st[n++]=0x41; st[n++]=0xff; st[n++]=0xd3;                          /* call r11 */
    st[n++]=0xff; st[n++]=0x25; memset(st+n,0,4); n+=4; memcpy(st+n,&resume,8);   /* skip: jmp [rip+0] */
    protect(st,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+REGEN_CALL) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(REGEN_CALL,5,st);
    protect(page,0x2000,1|4);
    if (!ok) fail("regeneration stub out of jump range");
    puts("Runtime: 60 FPS regeneration ticks on every second frame");
    /* Continuous damage: while a character stays inside a damaging area or effect, the attack
     * delivers one small hit per frame (hit kind +0x1d8 == 2, routed by FUN_01127aa0 to
     * FUN_00514d90). Measured: 100 ticks in 3.3 s at 30 FPS, 200 ticks in 3.7 s at 60 FPS, twice the
     * damage. FUN_00513230 works out every hit's damage and applies it with the call at 0x513689
     * (xmm0: amount, r14: the hit). Kind-2 hits now do half the amount per tick, so the total per
     * second matches 30 FPS and no tick is dropped. Other hits are untouched. */
    {
        enum { DAMAGE_CALL=0x513689, APPLY=0x887930 };
        static const unsigned char dcall[5]={0xe8,0xa2,0x42,0x37,0x00};   /* call FUN_00887930 */
        if (DAMAGE_CALL+5>size || memcmp(image+DAMAGE_CALL,dcall,5)) {
            printf("Runtime: 60 FPS continuous damage not adjusted (unexpected code)\n");
            return;
        }
        unsigned char *s=allocate(page_size);
        unsigned k=0;
        static const float half=0.5f;
        memcpy(s+0x80,&half,4);
        const uint64_t half_at=(uint64_t)(uintptr_t)(s+0x80), apply=(uint64_t)(uintptr_t)(image+APPLY);
        const uint64_t back=(uint64_t)(uintptr_t)(image+DAMAGE_CALL+5);
        s[k++]=0x41; s[k++]=0x83; s[k++]=0xbe; s[k++]=0xd8; s[k++]=0x01; s[k++]=0; s[k++]=0; s[k++]=0x02; /* cmp dword [r14+0x1d8],2 */
        s[k++]=0x75; s[k++]=0x0f;                                          /* jne apply */
        s[k++]=0x49; s[k++]=0xbb; memcpy(s+k,&half_at,8); k+=8;            /* movabs r11,&half */
        s[k++]=0xc4; s[k++]=0xc1; s[k++]=0x7a; s[k++]=0x59; s[k++]=0x03;   /* vmulss xmm0,xmm0,[r11] */
        s[k++]=0x49; s[k++]=0xbb; memcpy(s+k,&apply,8); k+=8;              /* apply: movabs r11,FUN_00887930 */
        s[k++]=0x41; s[k++]=0xff; s[k++]=0xd3;                             /* call r11 */
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* jmp [rip+0] */
        protect(s,page_size,1|4);
        unsigned char *dpage=(unsigned char *)((uintptr_t)(image+DAMAGE_CALL) & ~(uintptr_t)0xfff);
        protect(dpage,0x2000,1|2|4);
        const int dok=install_jump(DAMAGE_CALL,5,s);
        protect(dpage,0x2000,1|4);
        if (!dok) fail("continuous damage stub out of jump range");
        puts("Runtime: 60 FPS continuous damage does half per tick");
    }
    /* Button-mash loops (action type "act_loop" in a character's ...act.xfbin, e.g. the rush that
     * ends Jotaro's square combo: loop_frame_min 20, loop_frame_max 30, add_frame 2 per press of
     * btn_s). The loop action's update FUN_004a5b70 adds 1 to its frame count (+0x1e0) on every call
     * and ends the loop once the count reaches the limit (+0x1dc: starts at the minimum, grows by
     * add_frame per btn_count presses, up to the maximum +0x1c8). Measured with SPARTAN_EOH_RUSH_LOG:
     * the loop lasted 31 game frames at 30 FPS (32 hits) and 25-29 game frames at 60 FPS (13-15
     * hits). A first fix counted on every second frame (EOH_PARITY): 60-61 game frames, 30-31 hits.
     * Two things were still short: the loop ran 60 or 61 game frames by the parity it started on
     * (31 frames at 30 FPS are 62), and where the 20-frame animation wraps, the half step lands in
     * the gap between ME_ATKHIT_OFF and the next ME_ATKHIT_ON for one game frame (hits 50 ms apart
     * there instead of 33), which a whole step at 30 FPS jumps over. So the count still goes up on
     * every call, and the loop ends when it reaches 2 * limit + 2 instead of limit: 63 game frames
     * for the full 30, whatever the parity. The stub compares (count - 2) >> 1 with the limit; ecx
     * is not used after the compare. The press check runs every frame as before.
     * SPARTAN_EOH_LOOP_FRAMES=0 leaves the code alone for one launch. */
    {
        enum { LOOP_COUNT=0x4a5ba7 };
        static const unsigned char count[15]={0x8b,0x8b,0xe0,0x01,0,0,        /* mov ecx,[rbx+0x1e0] */
                                              0x8d,0x51,0x01,                 /* lea edx,[rcx+1] */
                                              0x89,0x93,0xe0,0x01,0,0};       /* mov [rbx+0x1e0],edx */
        const char *loop=getenv("SPARTAN_EOH_LOOP_FRAMES");
        if (loop && !strcmp(loop,"0")) {
            puts("Runtime: 60 FPS button-mash loops left alone (SPARTAN_EOH_LOOP_FRAMES=0)");
            return;
        }
        if (LOOP_COUNT+15>size || memcmp(image+LOOP_COUNT,count,15)) {
            printf("Runtime: 60 FPS button-mash loops not adjusted (unexpected code)\n");
            return;
        }
        unsigned char *s=allocate(page_size);
        unsigned k=0;
        const uint64_t back=(uint64_t)(uintptr_t)(image+LOOP_COUNT+15);
        memcpy(s+k,count,15); k+=15;                                       /* the three instructions, unchanged */
        s[k++]=0x83; s[k++]=0xe9; s[k++]=0x02;                             /* sub ecx,2 */
        s[k++]=0xd1; s[k++]=0xf9;                                          /* sar ecx,1 */
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* back: jmp [rip+0] */
        protect(s,page_size,1|4);
        unsigned char *lpage=(unsigned char *)((uintptr_t)(image+LOOP_COUNT) & ~(uintptr_t)0xfff);
        protect(lpage,0x2000,1|2|4);
        const int lok=install_jump(LOOP_COUNT,15,s);
        protect(lpage,0x2000,1|4);
        if (!lok) fail("button-mash loop stub out of jump range");
        eoh_loop_stub=s;
        puts("Runtime: 60 FPS button-mash loops last twice the game frames (+2)");
    }
}

/* 60 FPS: repeating scripted damage keeps its 30 FPS pace.
 * FUN_01136570(entry, target, now) runs once per game frame for every entry in a player's list
 * (FUN_01135940, from the per-frame FUN_004fbb00). An entry gives the same damage record again
 * and again: when (now - start) is a multiple of its interval (+0x94, in game frames) it hands
 * the target a raw hit, and it is done once (now - start) / interval + 1 reaches its count
 * (+0x90). "now" is the battle frame counter (FUN_00336fb0), which the halved time scale does
 * not slow. The Dual Heat Attack uses it (interval 2: 15 hits in the toss, 49 in the main part):
 * 67 ms apart at 30 FPS, 33 ms at 60 FPS, so the damage ran out half way through the animation.
 * Found with the "Sub:" log (SPARTAN_EOH_RUSH_LOG): return addresses 0x8bfc8e, 0x11369f5,
 * 0x1135990, 0x4fbba2. The stub doubles the interval the routine works with (after its "at
 * least 1" clamp), which doubles both the gap and the total time and keeps the count.
 * SPARTAN_EOH_REPEAT_DAMAGE=0 leaves the code alone for one launch. */
static unsigned char *eoh_repeat_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_repeat_damage_60fps(unsigned char *image, uint64_t size) {
    enum { INTERVAL=0x11365a1 };
    static const unsigned char load[19]={0x44,0x8b,0xab,0x94,0,0,0,      /* mov r13d,[rbx+0x94] */
                                         0x45,0x85,0xed,                  /* test r13d,r13d */
                                         0xb8,0x01,0,0,0,                 /* mov eax,1 */
                                         0x44,0x0f,0x4e,0xe8};            /* cmovle r13d,eax */
    const char *e=getenv("SPARTAN_EOH_REPEAT_DAMAGE");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS repeating scripted damage left alone (SPARTAN_EOH_REPEAT_DAMAGE=0)");
        return;
    }
    if (INTERVAL+19>size || memcmp(image+INTERVAL,load,19)) {
        puts("Runtime: 60 FPS repeating scripted damage not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t back=(uint64_t)(uintptr_t)(image+INTERVAL+19);
    memcpy(s+k,load,19); k+=19;                                        /* the four instructions, unchanged */
    s[k++]=0x45; s[k++]=0x01; s[k++]=0xed;                             /* add r13d,r13d */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* back: jmp [rip+0] */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+INTERVAL) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(INTERVAL,19,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("repeating damage stub out of jump range");
    eoh_repeat_stub=s;
    puts("Runtime: 60 FPS repeating scripted damage keeps its 30 FPS pace");
}

/* 60 FPS: a knocked-down character lies on the floor as long as at 30 FPS.
 * Found with the 60 FPS audit (SPARTAN_EOH_AUDIT=1, tools/eoh-drive/audit_compare.py): action
 * 0x18, the knockdown that follows the fall (0x17), lasted 1400 ms at 30 FPS and 867 ms at 60 FPS
 * for every character. Its action object (vtable 0x1f45e60) sets a lying time at +0x190 when it
 * starts (0x4b0e51, a float parameter turned into game frames, 30 in the measured matches) and
 * its per-frame state (0x4b0ebc) takes 1 off it; the getting up waits for 0. The traced countdown
 * went 30 -> 0 in 30 game frames at 60 FPS (half a second). At 60 FPS the starting value is now
 * 2 * value + 1, so the countdown lasts as long as at 30 FPS; nothing else in that action reads
 * +0x190. With 2 * value alone the knockdown measured 1367 ms at 60 FPS (82 game frames) against
 * 1400 ms at 30 FPS (42): the getting up after it (a half-rate state counter) ends on a frame
 * parity, so the countdown gets the one game frame more.
 * SPARTAN_EOH_DOWN_TIME=0 leaves the code alone for one launch. */
static unsigned char *eoh_down_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_down_time_60fps(unsigned char *image, uint64_t size) {
    enum { SET_TIME=0x4b0e4d };
    static const unsigned char set[10]={0xc5,0xfa,0x2c,0xc0,              /* vcvttss2si eax,xmm0 */
                                        0x89,0x83,0x90,0x01,0,0};         /* mov [rbx+0x190],eax */
    const char *e=getenv("SPARTAN_EOH_DOWN_TIME");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS knockdown time left alone (SPARTAN_EOH_DOWN_TIME=0)");
        return;
    }
    if (SET_TIME+10>size || memcmp(image+SET_TIME,set,10)) {
        puts("Runtime: 60 FPS knockdown time not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t back=(uint64_t)(uintptr_t)(image+SET_TIME+10);
    memcpy(s+k,set,4); k+=4;                                           /* vcvttss2si eax,xmm0 */
    s[k++]=0x8d; s[k++]=0x44; s[k++]=0x00; s[k++]=0x01;                /* lea eax,[rax+rax+1] */
    memcpy(s+k,set+4,6); k+=6;                                         /* mov [rbx+0x190],eax */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* back: jmp [rip+0] */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SET_TIME) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(SET_TIME,10,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("knockdown time stub out of jump range");
    eoh_down_stub=s;
    puts("Runtime: 60 FPS knockdown lying time doubled (same length as 30 FPS)");
}

/* 60 FPS: a guarded hit stuns the guard (blockstun) as long as at 30 FPS.
 * Found with the 60 FPS audit (2026-11-25, re-measured 2026-12-01 in runs 20261201-164810-30fps /
 * -165455-60fps, COM vs COM): action 0xf6 (guard hit; base class vtable 0x1f4be80, player 0x1f59e60,
 * Stand 0x1ebfdb0) lasted 465-1366 ms at 30 FPS and 216-367 ms at 60 FPS. Its start (FUN_004c8260)
 * reads StiffFrameGuard_L/M/H/Ex for the hit strength, turns it into whole frames (0x4c8472) and
 * puts it in the character state's stiff timer 2 ([character +0x6140] vtable +0x28); its update
 * (FUN_004c8820) asks for the time left (vtable +0x30) and goes back to guarding (0xf5) below 1.
 * The timer counts once per update, so at 60 FPS it ran out in half the time. At 60 FPS the frames
 * given to the timer are doubled here (only this call: the animation speed is worked out from the
 * float before it). SPARTAN_EOH_GUARD_STIFF=0 leaves the code alone for one launch. */
static void eoh_guard_stiff_60fps(unsigned char *image, uint64_t size) {
    enum { SET_STIFF=0x4c8472 };
    static const unsigned char set[10]={0xc5,0xfa,0x2c,0x55,0xcc,         /* vcvttss2si edx,[rbp-0x34] */
                                        0xbe,0x02,0,0,0};                 /* mov esi,2 */
    const char *e=getenv("SPARTAN_EOH_GUARD_STIFF");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS guard stun left alone (SPARTAN_EOH_GUARD_STIFF=0)");
        return;
    }
    if (SET_STIFF+10>size || memcmp(image+SET_STIFF,set,10)) {
        puts("Runtime: 60 FPS guard stun not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t back=(uint64_t)(uintptr_t)(image+SET_STIFF+10);
    memcpy(s+k,set,5); k+=5;                                           /* vcvttss2si edx,[rbp-0x34] */
    s[k++]=0x01; s[k++]=0xd2;                                          /* add edx,edx */
    memcpy(s+k,set+5,5); k+=5;                                         /* mov esi,2 */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* back: jmp [rip+0] */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SET_STIFF) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(SET_STIFF,10,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("guard stun stub out of jump range");
    puts("Runtime: 60 FPS guard stun doubled (same length as 30 FPS)");
}

/* 60 FPS: the Dual Combo's split-screen panels run their 30 FPS steps, and slide smoothly.
 * Found 2026-11-25 (owner asked to check Dual Combos; audit: action 0x104 0.5-0.7 s short at 60 FPS,
 * 3200 vs 2683 ms for one team). Traced (SPARTAN_EOH_AUDIT_TRACE=104, dcatrace30/60.txt): the Dual
 * Combo's first state (FUN_004dd780) waits until the panel object ([duel +0x248] +0x1e0, update
 * FUN_0008bad0, vtable 0x1e25ac0 +0x28, the only user) reaches state 3. The update counts calls at
 * +0x28: state 0 places the panels (one call), state 1 slides them by count^2 * 25 (0x14ecaa8) until
 * half the screen width (7 calls), state 2 shakes them with new random offsets while the count is at
 * most 5 (FUN_0008be90, 7 calls), state 3 is done: 16 calls, 533 ms at 30 FPS.
 * First fixes (2026-11-25/26): slide constant 25/4 and the shake on every second frame; still 467-483
 * against 533 ms (handoff60_full.txt), because state 0, the slide's last step and the Dual Combo's
 * check each took one 17 ms frame. Now FUN_0008bad0 itself runs on frames where EOH_PARITY is
 * SPARTAN_EOH_DUAL_COMBO_PARITY (default 1, the same frames as the Dual Combo states, so their order
 * is the 30 FPS one) with the original constant. On the other frames eoh_panels_between puts a
 * sliding pair half way to its next step (smooth 60 FPS slide) and leaves the other states alone
 * (the shake keeps its offsets for 33 ms, as at 30 FPS). SPARTAN_EOH_DUAL_COMBO_PANELS=0 leaves the
 * panels alone. */
static unsigned char *eoh_host_thunk(unsigned char *s, const void *fn);
typedef ABI void (*EohPanelUpdate)(uint64_t);
typedef ABI void (*EohPanelPlace)(float x, float y, uint64_t self, int panel);
static EohPanelUpdate eoh_panels_original;
static const unsigned char *eoh_panels_image;
static int eoh_panels_run_on=1;
static ABI void eoh_panels_update(uint64_t self) {
    if ((*(const volatile unsigned char *)(eoh_panels_image+EOH_PARITY)!=0)==eoh_panels_run_on) { eoh_panels_original(self); return; }
    if (*(const int *)(uintptr_t)(self+0x2c)!=1) return;              /* only the slide moves between steps */
    const uint64_t rate_obj=*(const uint64_t *)(eoh_panels_image+0x22391d8);
    if (!rate_obj) return;
    const float width=(float)*(const uint16_t *)(uintptr_t)(rate_obj+0x430);
    float k, half_k, left_k;
    memcpy(&k,eoh_panels_image+0x14ecaa8,4); memcpy(&half_k,eoh_panels_image+0x14ecaa4,4); memcpy(&left_k,eoh_panels_image+0x14ecaac,4);
    const float n=(float)*(const uint32_t *)(uintptr_t)(self+0x28), end=width*half_k;
    float now=n*n*k, next=(n+1.0f)*(n+1.0f)*k;
    if (now>end) now=end;
    if (next>end) next=end;                                          /* the step after the last shows the end */
    const float x=0.5f*(now+next);
    const EohPanelPlace place=(EohPanelPlace)(uintptr_t)(*(const uint64_t *)(uintptr_t)(*(const uint64_t *)(uintptr_t)self+0x50));
    place(width*left_k+x,0.0f,self,*(const int *)(uintptr_t)(self+0x20));
    place(width-x,0.0f,self,*(const int *)(uintptr_t)(self+0x24));
}
static void eoh_dual_combo_panels_60fps(unsigned char *image, uint64_t size) {
    enum { UPDATE=0x8bad0, SLIDE_K=0x14ecaa8 };
    static const unsigned char head[6]={0x55,0x48,0x89,0xe5,0x41,0x57};   /* push rbp; mov rbp,rsp; push r15 */
    unsigned char *page;
    const char *e=getenv("SPARTAN_EOH_DUAL_COMBO_PANELS");
    if (e && !strcmp(e,"0")) { puts("Runtime: 60 FPS Dual Combo panels left alone (SPARTAN_EOH_DUAL_COMBO_PANELS=0)"); return; }
    float k1; memcpy(&k1,image+SLIDE_K,4);
    if (SLIDE_K+4>size || k1!=25.0f || memcmp(image+UPDATE,head,6)) {
        puts("Runtime: 60 FPS Dual Combo panels not adjusted (unexpected code)");
        return;
    }
    const char *pe=getenv("SPARTAN_EOH_DUAL_COMBO_PARITY");
    eoh_panels_run_on=pe && !strcmp(pe,"0") ? 0 : 1;
    eoh_panels_image=image;
    {
        unsigned char *s=allocate(page_size);
        unsigned k=0;
        const uint64_t back=(uint64_t)(uintptr_t)(image+UPDATE+6);
        eoh_panels_original=(EohPanelUpdate)(uintptr_t)s;
        memcpy(s+k,head,6); k+=6;                                       /* trampoline: the moved prologue */
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;   /* jmp [rip+0] */
        unsigned char *entry=s+64;
        eoh_host_thunk(entry,(const void *)eoh_panels_update);          /* entry: jump to the host */
        protect(s,page_size,1|4);
        page=(unsigned char *)((uintptr_t)(image+UPDATE) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        const int ok=install_jump(UPDATE,6,entry);
        protect(page,0x2000,1|4);
        if (!ok) fail("Dual Combo panel stub out of jump range");
    }
    printf("Runtime: 60 FPS Dual Combo panels step 30 times a second and slide smoothly (parity %d frames)\n",eoh_panels_run_on);
    /* A later Dual Combo state (FUN_004dc6b0) counts updates at +0x180 once an event (FUN_004dbc70)
     * has set its flag and a wait in frames at +0x184 (from the event's +0x24, stored at 0x4dbced),
     * and moves on when the count reaches the wait: 7 counts at 30 FPS against 4 at 60 in the trace.
     * The wait is doubled at 60 FPS. Since 2026-11-26 eoh_dual_combo_states_60fps runs that state
     * once per 33 ms, so the doubling is only used when that is switched off. With it on, the wait
     * gets one more count instead: at 30 FPS the partner's event reaches the state one frame (33 ms)
     * after it is sent and the switch shows a frame later; at 60 FPS both take 17 ms, so every
     * hand-over was 34 ms early (cuttrace60: Josuke's line 51 ms after the attack motion starts
     * against 69 at 30 FPS, Fugo's 682 against 735; owner: impact sound and hit slightly apart). */
    const char *gate=getenv("SPARTAN_EOH_DUAL_COMBO_STATES");
    const int states_gated=!(gate && !strcmp(gate,"0"));
    enum { WAIT_STORE=0x4dbced };
    static const unsigned char store[10]={0x8b,0x43,0x24,                    /* mov eax,[rbx+0x24] */
                                          0x41,0x89,0x86,0x84,0x01,0,0};     /* mov [r14+0x184],eax */
    if (WAIT_STORE+10>size || memcmp(image+WAIT_STORE,store,10)) {
        puts("Runtime: 60 FPS Dual Combo event wait not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t back=(uint64_t)(uintptr_t)(image+WAIT_STORE+10);
    memcpy(s+k,store,3); k+=3;                                          /* mov eax,[rbx+0x24] */
    if (states_gated) { s[k++]=0xff; s[k++]=0xc0; }                     /* inc eax */
    else { s[k++]=0x01; s[k++]=0xc0; }                                  /* add eax,eax */
    memcpy(s+k,store+3,7); k+=7;                                        /* mov [r14+0x184],eax */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* jmp [rip+0] */
    protect(s,page_size,1|4);
    page=(unsigned char *)((uintptr_t)(image+WAIT_STORE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(WAIT_STORE,10,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("Dual Combo wait stub out of jump range");
    puts(states_gated ? "Runtime: 60 FPS Dual Combo event waits get one more 33 ms count (30 FPS event delay)"
                      : "Runtime: 60 FPS Dual Combo event waits keep their 30 FPS length");
}

/* 60 FPS: the Dual Combo's turn-taking steps take one 30 FPS frame each.
 * Found 2026-11-26 (owner: in the finish cutscene "the stand kinda locks up unnaturally compared to
 * the impact frame"; the big-hit motion 0x255 was 1467 ms at 30 FPS against 1283 at 60). Traced with
 * SPARTAN_EOH_AUDIT_TRACE=104: the character and its Stand take turns (talk / animation, ccPlAct_
 * Provoke base, vtable 0x1f4fce0; Dual Combo 0x1f4fea0 and 0x1e93c80 share the states). Each state
 * update checks its condition once per call and switches at once: FUN_004dd780 (panels done),
 * FUN_004dc2b0 (animation end, DUAL_COMBO_EFF), FUN_004dc510 (talk count +0x150 past +0x17c),
 * FUN_004dc6b0 (partner's event flag +0x174/+0x178 and wait count +0x180 against +0x184),
 * FUN_004dc7c0 (animation end, finish). A hand-over takes about three calls: 100 ms at 30 FPS, 50
 * at 60; the talks also ended one 60 FPS frame early. Five hand-overs and two talks: -185 ms. The five
 * updates now run only on frames where EOH_PARITY is SPARTAN_EOH_DUAL_COMBO_PARITY (default 1, the
 * frames the trace sees the talk count move on); on the others they return 1 and do nothing.
 * SPARTAN_EOH_DUAL_COMBO_STATES=0 leaves them alone (and brings back the doubled event wait). */
static void eoh_dual_combo_states_60fps(unsigned char *image, uint64_t size) {
    static const struct { uint32_t at; unsigned len; unsigned char head[10]; } fn[5]={
        {0x4dd780,5,{0x55,0x48,0x89,0xe5,0x53}},                               /* push rbp; mov rbp,rsp; push rbx */
        {0x4dc2b0,6,{0x55,0x48,0x89,0xe5,0x41,0x57}},                          /* ... push r15 */
        {0x4dc510,10,{0x55,0x48,0x89,0xe5,0x8b,0x87,0x50,0x01,0x00,0x00}},     /* ... mov eax,[rdi+0x150] */
        {0x4dc6b0,5,{0x55,0x48,0x89,0xe5,0x53}},
        {0x4dc7c0,5,{0x55,0x48,0x89,0xe5,0x53}},
    };
    const char *e=getenv("SPARTAN_EOH_DUAL_COMBO_STATES");
    if (e && !strcmp(e,"0")) { puts("Runtime: 60 FPS Dual Combo states left alone (SPARTAN_EOH_DUAL_COMBO_STATES=0)"); return; }
    const char *pe=getenv("SPARTAN_EOH_DUAL_COMBO_PARITY");
    const int run_on=pe && !strcmp(pe,"0") ? 0 : 1;
    for (int j=0;j<5;j++)
        if (fn[j].at+fn[j].len>size || memcmp(image+fn[j].at,fn[j].head,fn[j].len)) {
            printf("Runtime: 60 FPS Dual Combo states not adjusted (unexpected code at 0x%x)\n",fn[j].at);
            return;
        }
    unsigned char *s=allocate(page_size);
    unsigned n=0;
    const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY);
    unsigned char *stub[5];
    for (int j=0;j<5;j++) {
        stub[j]=s+n;
        const uint64_t back=(uint64_t)(uintptr_t)(image+fn[j].at+fn[j].len);
        s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&parity,8); n+=8;          /* movabs r11,&EOH_PARITY */
        s[n++]=0x41; s[n++]=0x80; s[n++]=0x3b; s[n++]=0x00;             /* cmp byte [r11],0 */
        s[n++]=run_on ? 0x74 : 0x75; s[n++]=(unsigned char)(fn[j].len+14); /* je/jne skip */
        memcpy(s+n,fn[j].head,fn[j].len); n+=fn[j].len;                /* the moved prologue */
        s[n++]=0xff; s[n++]=0x25; memset(s+n,0,4); n+=4; memcpy(s+n,&back,8); n+=8;   /* jmp [rip+0] */
        s[n++]=0xb8; s[n++]=1; s[n++]=0; s[n++]=0; s[n++]=0;            /* skip: mov eax,1 */
        s[n++]=0xc3;                                                    /* ret */
    }
    protect(s,page_size,1|4);
    for (int j=0;j<5;j++) {
        unsigned char *page=(unsigned char *)((uintptr_t)(image+fn[j].at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        const int ok=install_jump(fn[j].at,fn[j].len,stub[j]);
        protect(page,0x2000,1|4);
        if (!ok) fail("Dual Combo state stub out of jump range");
    }
    printf("Runtime: 60 FPS Dual Combo states step 30 times a second (on parity %d frames)\n",run_on);
}

/* 60 FPS: camera quakes (screen shake on big hits) move and fade at their 30 FPS pace.
 * Found 2026-11-26 (owner: in the Dual Combo finish cutscene the big hit "looks as if the game
 * hitches" at 60 FPS instead of the normal impact shake). Every camera quake starts through
 * FUN_00968570 (strength x/y/z at +0xfc, fade rate at +0x108, length in time units at +0xe8; three
 * more slots of 0x24 bytes from +0x10c) and is applied by FUN_009686d0 (and its copy FUN_005c1280
 * for another camera class) on every update: each axis gets a new random offset in
 * [-strength, +strength] (FUN_00930e30), then the strength is multiplied by the fade rate
 * (FUN_009d1c30) and the elapsed time (+0xec) grows by 3000 / frame rate. The length is in time,
 * but at 60 FPS the camera jumped to a new spot every 17 ms instead of 33 ms and the strength
 * faded twice as fast, so the hit gave a short buzz over the hit stop. The first fix (held offsets
 * and fade on every second frame) was closer but still off (owner, 2026-11-26): the log showed the
 * elapsed time grows by the 30 FPS step (100) on every 60 FPS update, so quakes also ended in half
 * their time. Now, on frames where EOH_PARITY is 1, each quake repeats the offsets it picked on the
 * frame before, does not fade and does not advance its clock: one position, one fade step and one
 * time step per 33 ms, as on PS4. The 12 random calls and 4 fade calls in
 * both functions go through stubs. SPARTAN_EOH_QUAKE=0 leaves quakes alone;
 * SPARTAN_EOH_QUAKE_LOG=1 prints one Quake: line per quake update. */
typedef ABI float (*EohRandRange)(float);
static EohRandRange eoh_quake_random;
static const volatile unsigned char *eoh_quake_parity;
static int eoh_quake_log;
static struct { uint64_t at; uint32_t elapsed; float off[3]; } eoh_quake_hold[16];
static unsigned eoh_quake_next;
static const unsigned char *eoh_quake_image;
static long long eoh_audit_now_us(void);
static ABI float eoh_quake_rand(int axis, uint64_t amp_at, float amp) {
    /* amp_at: the quake slot's strength (x,y,z); elapsed time 0x10 before it, fade rate 0xc after. */
    uint32_t *const elapsed_at=(uint32_t *)(uintptr_t)(amp_at-0x10);
    const uint32_t elapsed=*elapsed_at;
    const int odd=*eoh_quake_parity!=0;
    /* The update adds 3000 / frame-rate byte ([0x22391d8]+0x902) to the elapsed time. */
    const uint64_t rate_obj=*(const uint64_t *)(eoh_quake_image+0x22391d8);
    const unsigned fps=rate_obj ? *(const unsigned char *)(uintptr_t)(rate_obj+0x902) : 0;
    const uint32_t step=fps ? 3000u/fps : 0;
    unsigned i=0;
    while (i<16 && eoh_quake_hold[i].at!=amp_at) i++;
    if (i==16) { i=eoh_quake_next++%16; eoh_quake_hold[i].at=amp_at; eoh_quake_hold[i].elapsed=UINT32_MAX; }
    const uint32_t was=eoh_quake_hold[i].elapsed;
    const int held=odd && was!=UINT32_MAX && elapsed>was && elapsed-was<=200;
    if (eoh_quake_log && axis==0)
        printf("Quake: %lld at=%llx elapsed=%u length=%u strength=%.4f rate=%.4f fps=%u parity=%d held=%d\n",
               eoh_audit_now_us()/1000,(unsigned long long)amp_at,elapsed,*(const uint32_t *)(uintptr_t)(amp_at-0x14),amp,
               *(const float *)(uintptr_t)(amp_at+0xc),fps,odd,held);
    if (held) {
        /* Measured 2026-11-26: the elapsed time grows by 100 (the 30 FPS step) on every update at
         * 60 FPS, so a quake ended in half its time. A held frame takes its step back: the update
         * adds it again after this call, so the quake's clock moves once per 33 ms. */
        if (axis==0 && step>3000u/60 && elapsed>=step) *elapsed_at=elapsed-step;
        return eoh_quake_hold[i].off[axis];
    }
    const float r=eoh_quake_random(amp);
    eoh_quake_hold[i].off[axis]=r;
    eoh_quake_hold[i].elapsed=elapsed;
    return r;
}
static void eoh_quake_60fps(unsigned char *image, uint64_t size) {
    enum { RANDOM=0x930e30, SCALE=0x9d1c30 };
    /* random calls: main slot (strength at rbx+0xfc) and extra slots (rax+r12+0x18c) */
    static const uint32_t main_sites[6]={0x96873a,0x96874c,0x96875e, 0x5c12ea,0x5c12fc,0x5c130e};
    static const uint32_t loop_sites[6]={0x968959,0x968977,0x968995, 0x5c14f9,0x5c1517,0x5c1535};
    static const uint32_t fade_sites[4]={0x968855,0x968abf, 0x5c1402,0x5c1630};
    const char *e=getenv("SPARTAN_EOH_QUAKE");
    if (e && !strcmp(e,"0")) { puts("Runtime: 60 FPS camera quakes left alone (SPARTAN_EOH_QUAKE=0)"); return; }
    const char *lg=getenv("SPARTAN_EOH_QUAKE_LOG");
    eoh_quake_log=lg && !strcmp(lg,"1");
    for (int j=0;j<16;j++) {
        const uint32_t at=j<6 ? main_sites[j] : j<12 ? loop_sites[j-6] : fade_sites[j-12];
        const uint64_t want=j<12 ? RANDOM : SCALE;
        int32_t rel; memcpy(&rel,image+at+1,4);
        if (at+5>size || image[at]!=0xe8 || (uint64_t)((int64_t)at+5+rel)!=want) {
            printf("Runtime: 60 FPS camera quakes not adjusted (unexpected code at 0x%x)\n",at);
            return;
        }
    }
    eoh_quake_random=(EohRandRange)(uintptr_t)(image+RANDOM);
    eoh_quake_parity=image+EOH_PARITY;
    eoh_quake_image=image;
    unsigned char *s=allocate(page_size);
    unsigned n=0;
    unsigned char *stub[16];
    const uint64_t host=(uint64_t)(uintptr_t)eoh_quake_rand;
    for (int j=0;j<12;j++) {
        stub[j]=s+n;
        if (j<6) { static const unsigned char lea[7]={0x48,0x8d,0xb3,0xfc,0,0,0}; memcpy(s+n,lea,7); n+=7; }   /* lea rsi,[rbx+0xfc] */
        else { static const unsigned char lea[8]={0x4a,0x8d,0xb4,0x20,0x8c,0x01,0,0}; memcpy(s+n,lea,8); n+=8; } /* lea rsi,[rax+r12+0x18c] */
        const uint32_t axis=(uint32_t)(j%3);
        s[n++]=0xbf; memcpy(s+n,&axis,4); n+=4;                         /* mov edi,axis */
        s[n++]=0x48; s[n++]=0xb8; memcpy(s+n,&host,8); n+=8;            /* movabs rax,eoh_quake_rand */
        s[n++]=0xff; s[n++]=0xe0;                                       /* jmp rax */
    }
    {   /* fade: on odd frames multiply by 1.0 instead of the fade rate */
        const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY), scale=(uint64_t)(uintptr_t)(image+SCALE);
        stub[12]=stub[13]=stub[14]=stub[15]=s+n;
        s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&parity,8); n+=8;          /* movabs r11,&EOH_PARITY */
        s[n++]=0x41; s[n++]=0x80; s[n++]=0x3b; s[n++]=0x00;             /* cmp byte [r11],0 */
        s[n++]=0x74; s[n++]=0x09;                                       /* je go */
        s[n++]=0xb8; s[n++]=0; s[n++]=0; s[n++]=0x80; s[n++]=0x3f;      /* mov eax,1.0f */
        s[n++]=0xc5; s[n++]=0xf9; s[n++]=0x6e; s[n++]=0xc0;             /* vmovd xmm0,eax */
        s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&scale,8); n+=8;           /* go: movabs r11,FUN_009d1c30 */
        s[n++]=0x41; s[n++]=0xff; s[n++]=0xe3;                          /* jmp r11 */
    }
    protect(s,page_size,1|4);
    for (int j=0;j<16;j++) {
        const uint32_t at=j<6 ? main_sites[j] : j<12 ? loop_sites[j-6] : fade_sites[j-12];
        const int64_t rel=(int64_t)(uintptr_t)stub[j]-(int64_t)(uintptr_t)(image+at+5);
        if (rel<INT32_MIN || rel>INT32_MAX) fail("camera quake stub out of call range");
        unsigned char *page=(unsigned char *)((uintptr_t)(image+at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        const int32_t r=(int32_t)rel; memcpy(image+at+1,&r,4);
        protect(page,0x2000,1|4);
    }
    puts("Runtime: 60 FPS camera quakes move and fade 30 times a second");
}

/* 60 FPS: a character's fight intro holds its last pose (name card fully shown) as long as at 30 FPS.
 * Found 2026-11-25 (owner: Narancia's title card cut off, Funny Valentine's "Part" line gone
 * quickly): every intro action 0x106 (vtable 0x1f4db10) ended a constant ~533 ms early at 60 FPS;
 * frame recordings at 30 and 60 FPS matched up to the final hold, which was half a second shorter.
 * Its update (FUN_004d1b30) sets a hold of 30 updates at +0x164 when the second motion starts
 * (0x4d1c41) and counts it down once per update until it goes below 0 (31 updates, 1033 ms at 30
 * FPS). At 60 FPS the hold is 61 (62 updates, 1033 ms). SPARTAN_EOH_INTRO_HOLD=0 leaves it alone. */
static void eoh_intro_hold_60fps(unsigned char *image, uint64_t size) {
    enum { SET_HOLD=0x4d1c41 };
    static const unsigned char set[10]={0xc7,0x83,0x64,0x01,0,0,0x1e,0,0,0};   /* mov dword [rbx+0x164],30 */
    const char *e=getenv("SPARTAN_EOH_INTRO_HOLD");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS intro end hold left alone (SPARTAN_EOH_INTRO_HOLD=0)");
        return;
    }
    if (SET_HOLD+10>size || memcmp(image+SET_HOLD,set,10)) {
        puts("Runtime: 60 FPS intro end hold not adjusted (unexpected code)");
        return;
    }
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SET_HOLD) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    image[SET_HOLD+6]=61;
    protect(page,0x2000,1|4);
    puts("Runtime: 60 FPS intro end hold keeps its 30 FPS length");
}

/* 60 FPS: a dash slows down and turns at its 30 FPS rate.
 * Found with the 60 FPS audit (2026-11-25, COM vs COM, Kakyoin and Narancia vs Hol Horse and Funny
 * Valentine, Morioh Town, 30 and 60 FPS): action 0x9 (ccPlAct_Dash, vtable 0x1f4ce50) lasted
 * 2500 / 1867 / 1733 ms at 30 FPS and 3300 / 2333 / 2233 ms at 60 FPS (every class, a dozen
 * dashes each; also in the 2026-11-17 audit), and the character's action clock (it follows the
 * dash speed) advanced half as much per second: the dash ran at about half speed. Its length in
 * frames is time-based (character clock +0x5790 / 100), but its speed +0x178 loses DecelertionLp
 * (+0x16c) on every update in the loop (FUN_004cedc0) and DecelertionEd (+0x170) at the end, and
 * its turn towards the target is capped per update by RecepDegree (+0x174, FUN_004cee20). At 60 FPS
 * these ran twice as often. Both slowdowns are halved where the dash start (FUN_004ce280) stores
 * them (parameter / character speed, 0x4ce3ab and 0x4ce429) and the turn cap where the turn reads
 * it (0x4ceee0).
 * The measured slowness itself turned out to be the half-speed whole-frame counter (see
 * EOH_INT_STUB); with this patch alone the dash lengths measured the same (2026-11-25, 3300 ms).
 * Measured 2026-12-02 (COM vs COM, SPARTAN_EOH_AUDIT_TRACE=9, runs 20261202-000331-30fps and
 * -001156-60fps): without halving, +0x178 lost 6 per update at 60 FPS as at 30 FPS (100 to 50 in
 * 150 ms instead of 300 ms); with it, the speed curve matched 30 FPS within one 60 FPS frame
 * (100 at 333 ms, 50 at 617 / 633 ms, 0 at 1266 / 1300 ms, dash 1817 / 1833 ms).
 * Two dash classes set the slowdowns again in their own start: vtable 0x1e6ddd0 (FUN_001acf10,
 * same code as the shared start, 0x1ad03b and 0x1ad0b9; its dash still lost 6 per update in that
 * run) and vtable 0x1e67420 (FUN_00197040 calls the shared start, then stores its own values at
 * 0x1970f8 and 0x197120 after a vdivss by [rbp-0x1c]). Every other dash class (vtables whose slot
 * +0x178 is the turn FUN_004cee20) uses the shared start FUN_004ce280, directly or by a jump.
 * All of them share the loop and the turn.
 * 2026-12-02 phase 1 sign-off: every reader of a P_Dash_* parameter name in the game (string
 * xrefs) was checked. Two more classes have their own code: ccPlAct_3_PSP_Dash (Pet Shop, start
 * FUN_001494d0 stores DecelertionEd at 0x1495fb, own turn reading +0x174 at 0x149e0f; it never
 * sets DecelertionLp) and ccPlAct_DashDHA_3GEB (Geb's dash inside a DHA, start FUN_0014de30 keeps
 * raw Lp/Ed/RecepDegree at +0x188/+0x18c/+0x190, read per update at 0x14e367/0x14e555/0x14e9d2).
 * Also P_Dash_DecelertionGauge (+0x180): past the dash length every update drains gauge 6 by it
 * (vtable slot +0x138, FUN_004cf540, shared by the Pet Shop class), so it is halved where read.
 * SPARTAN_EOH_DASH=0 leaves the code alone. */
static void eoh_dash_60fps(unsigned char *image, uint64_t size) {
    static const unsigned char decel[9]={0xc5,0xfa,0x10,0x03,             /* vmovss xmm0,[rbx] */
                                         0xc5,0xfa,0x5e,0x45,0xd8};       /* vdivss xmm0,xmm0,[rbp-0x28] */
    static const unsigned char decel_own[5]={0xc5,0xfa,0x5e,0x45,0xe4};   /* vdivss xmm0,xmm0,[rbp-0x1c] */
    static const unsigned char turn[9]={0xc4,0xc1,0x7a,0x10,0x86,0x74,0x01,0,0};  /* vmovss xmm0,[r14+0x174] */
    static const unsigned char gauge[8]={0xc5,0xfa,0x10,0x83,0x80,0x01,0,0};       /* vmovss xmm0,[rbx+0x180] */
    static const unsigned char geb_lp[8]={0xc5,0xfa,0x10,0x83,0x88,0x01,0,0};      /* vmovss xmm0,[rbx+0x188] */
    static const unsigned char geb_ed[8]={0xc5,0xfa,0x10,0x83,0x8c,0x01,0,0};      /* vmovss xmm0,[rbx+0x18c] */
    static const unsigned char geb_turn[9]={0xc4,0xc1,0x7a,0x10,0x86,0x90,0x01,0,0}; /* vmovss xmm0,[r14+0x190] */
    /* Each site: the instructions moved to the stub, then xmm0 is halved before it is used. */
    static const struct { uint32_t at; unsigned char length; const unsigned char *code; } sites[]={
        {0x4ce3ab,9,decel},     {0x4ce429,9,decel},       /* shared start: DecelertionLp, DecelertionEd */
        {0x1ad03b,9,decel},     {0x1ad0b9,9,decel},       /* Aerosmith (5_ARS_Dash_Stand)'s own start */
        {0x1970f3,5,decel_own}, {0x19711b,5,decel_own},   /* Harvest (4_SGC_HomingDash)'s own values */
        {0x1495fb,9,decel},                               /* Pet Shop (3_PSP_Dash)'s own start: Ed */
        {0x4ceee0,9,turn},                                /* shared turn cap RecepDegree */
        {0x149e0f,9,turn},                                /* Pet Shop's own turn */
        {0x14e367,8,geb_lp},    {0x14e555,8,geb_ed},      /* Geb's DHA dash (DashDHA_3GEB): raw Lp, Ed */
        {0x14e9d2,9,geb_turn},                            /* and its turn */
        {0x4cf597,8,gauge},     /* gauge drain per update past the dash length (DecelertionGauge) */
    };
    enum { SITES=sizeof sites/sizeof sites[0] };
    const char *e=getenv("SPARTAN_EOH_DASH");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS dash left alone (SPARTAN_EOH_DASH=0)");
        return;
    }
    for (int i=0;i<SITES;++i)
        if (sites[i].at+sites[i].length>size || memcmp(image+sites[i].at,sites[i].code,sites[i].length)) {
            puts("Runtime: 60 FPS dash not adjusted (unexpected code)");
            return;
        }
    unsigned char *s=allocate(page_size);
    const float half=0.5f;
    memcpy(s,&half,4);
    unsigned starts[SITES], k=16;
    for (int i=0;i<SITES;++i) {
        starts[i]=k;
        memcpy(s+k,sites[i].code,sites[i].length); k+=sites[i].length;  /* the instructions, unchanged */
        const int32_t rel=(int32_t)(0-(int)(k+8));                       /* to the 0.5 at the page start */
        s[k++]=0xc5; s[k++]=0xfa; s[k++]=0x59; s[k++]=0x05; memcpy(s+k,&rel,4); k+=4;  /* vmulss xmm0,xmm0,[rip+half] */
        const uint64_t back=(uint64_t)(uintptr_t)(image+sites[i].at+sites[i].length);
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;  /* back: jmp [rip+0] */
    }
    protect(s,page_size,1|4);
    int ok=1;
    for (int i=0;i<SITES && ok;++i) {
        unsigned char *page=(unsigned char *)((uintptr_t)(image+sites[i].at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        ok=install_jump(sites[i].at,sites[i].length,s+starts[i]);
        protect(page,0x2000,1|4);
    }
    if (!ok) fail("dash stub out of jump range");
    puts("Runtime: 60 FPS dashes slow down and turn at their 30 FPS rate");
}

/* 60 FPS: computer opponents think at their 30 FPS pace.
 * The COM controller's per-frame update (ccPlayerControllerCom, vtable 0x1f52940 slot 9,
 * FUN_004ff470) clears the character's command block (+0x18 of the command object), then calls
 * its agent (+0x1e8, one ccComPlayerAgent subclass per character, vtables 0x1e25ed0...): think
 * (vtable +0x20, FUN_002e1210: clears the agent's own command list at +0x1200 and builds it again
 * from its policy, behaviours and sensors) and write (+0x28, FUN_002e11d0: copies that list,
 * 0x1c4 bytes, into the command block the character reads). Thinking once per game frame made the
 * COM decide, react and count its own timers twice as fast at 60 FPS: the 60 FPS audit measured
 * about 1.6x the damage per second and more combo hits in the same COM vs COM match-up.
 *
 * At 60 FPS the agent now thinks only on frames where EOH_PARITY is 0. On the other frames its
 * last commands are written again, as for the two 60 FPS frames that make one 30 FPS frame, except
 * button taps: a first version repeated the whole block, so a one-frame press (switch the lock-on
 * target, face the target) acted twice; Joseph's action 0x131 then flickered on and off every
 * frame and the lock-on camera shook. The block's fields line up with the controller's questions
 * (vtable 0x1f52940), and the human controller (vtable 0x1f81e80, same slots) answers each one
 * from the pad as held (FUN_008ad270's first mask), pressed or released. Between two thinks,
 * eoh_com_repeat clears every field that holds 1 and held 0 at the think before (a press that just
 * started), unless the human controller reads that slot as held. Other values (directions,
 * positions, targets, ids) and presses that go on are repeated.
 * SPARTAN_EOH_COM_THINK=0 leaves the code alone for one launch. */
enum { EOH_COM_BLOCK=0x1c4, EOH_COM_AGENTS=8 };
static struct { uint64_t agent; uint32_t cur[EOH_COM_BLOCK/4], prev[EOH_COM_BLOCK/4]; } eoh_com_seen[EOH_COM_AGENTS];
static int eoh_com_next;
/* Command object offsets (block offset + 0x18) the human controller reads as held buttons. */
static const uint16_t eoh_com_held[]={0x18,0x2c,0x34,0x78,0x84,0x8c,0x108,0x118,0x124,0x148,0x15c,0x160,0x164,
                                      0x170,0x18c,0x1d0};
static int eoh_com_slot(uint64_t agent) {
    int free_slot=-1;
    for (int i=0;i<EOH_COM_AGENTS;++i) {
        if (eoh_com_seen[i].agent==agent) return i;
        if (free_slot<0 && !eoh_com_seen[i].agent) free_slot=i;
    }
    const int i=free_slot>=0 ? free_slot : (eoh_com_next++ % EOH_COM_AGENTS);
    memset(&eoh_com_seen[i],0,sizeof(eoh_com_seen[i]));
    eoh_com_seen[i].agent=agent;
    return i;
}
static ABI void eoh_com_thought(uint64_t agent, uint64_t block) {   /* after a think and its write */
    const int i=eoh_com_slot(agent);
    memcpy(eoh_com_seen[i].prev,eoh_com_seen[i].cur,EOH_COM_BLOCK);
    memcpy(eoh_com_seen[i].cur,(const void *)(uintptr_t)block,EOH_COM_BLOCK);
}
static ABI void eoh_com_repeat(uint64_t agent, uint64_t block) {    /* after the write between thinks */
    const int i=eoh_com_slot(agent);
    uint32_t *b=(uint32_t *)(uintptr_t)block;
    for (unsigned w=0;w<EOH_COM_BLOCK/4;++w) {
        if (b[w]!=1 || eoh_com_seen[i].prev[w]!=0) continue;
        int held=0;
        for (size_t h=0;h<sizeof(eoh_com_held)/sizeof(*eoh_com_held);++h) held|=eoh_com_held[h]==w*4+0x18;
        if (!held) b[w]=0;
    }
}
static unsigned char *eoh_com_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_com_think_60fps(unsigned char *image, uint64_t size) {
    enum { THINK=0x4ff4be };
    static const unsigned char think[9]={0x49,0x8b,0x07,                  /* mov rax,[r15] */
                                         0x4c,0x89,0xff,                  /* mov rdi,r15 */
                                         0xff,0x50,0x20};                 /* call [rax+0x20]: think */
    static const unsigned char write[12]={0x49,0x8b,0x07,                 /* mov rax,[r15] */
                                          0x4c,0x89,0xff,                 /* mov rdi,r15 */
                                          0x4c,0x89,0xf6,                 /* mov rsi,r14 */
                                          0xff,0x50,0x28};                /* call [rax+0x28]: write */
    const char *e=getenv("SPARTAN_EOH_COM_THINK");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS computer opponents left alone (SPARTAN_EOH_COM_THINK=0)");
        return;
    }
    if (THINK+21>size || memcmp(image+THINK,think,9) || memcmp(image+THINK+9,write,12)) {
        puts("Runtime: 60 FPS computer opponents not adjusted (unexpected code)");
        return;
    }
    /* rsp is as at the original calls; r14 (the block) and r15 (the agent) are callee-saved. */
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY), back=(uint64_t)(uintptr_t)(image+THINK+21);
    const uint64_t thought=(uint64_t)(uintptr_t)eoh_com_thought, repeat=(uint64_t)(uintptr_t)eoh_com_repeat;
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&parity,8); k+=8;             /* mov rax,&EOH_PARITY */
    s[k++]=0x80; s[k++]=0x38; s[k++]=0x00;                             /* cmp byte [rax],0 */
    s[k++]=0x75; s[k++]=0x00;                                          /* jne odd (set below) */
    const unsigned jodd=k;
    memcpy(s+k,think,9); k+=9;                                         /* think */
    memcpy(s+k,write,12); k+=12;                                       /* write */
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xff;                             /* mov rdi,r15 */
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xf6;                             /* mov rsi,r14 */
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&thought,8); k+=8;            /* mov rax,eoh_com_thought */
    s[k++]=0xff; s[k++]=0xd0;                                          /* call rax */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;   /* jmp [rip+0] */
    s[jodd-1]=(unsigned char)(k-jodd);                                 /* odd: */
    memcpy(s+k,write,12); k+=12;                                       /* write the last commands again */
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xff;                             /* mov rdi,r15 */
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xf6;                             /* mov rsi,r14 */
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&repeat,8); k+=8;             /* mov rax,eoh_com_repeat */
    s[k++]=0xff; s[k++]=0xd0;                                          /* call rax */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;   /* jmp [rip+0] */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+THINK) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(THINK,21,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("computer opponent stub out of jump range");
    eoh_com_stub=s;
    puts("Runtime: 60 FPS computer opponents think on every second frame (taps not repeated)");
}

/* 60 FPS: an action that reserves a stage object waits a frame for the reservation.
 * Joseph's action 0x131 (vtable 0x1ecc450: turn to a stage object, then use it with motion
 * 0x2df) reserves the object at its start (FUN_002da2b0: a request with 20 frames on the
 * object's reservation at +0x530), and its check FUN_004a4850 ends the action at once when the
 * object's reservation count (+0x53c) is still 0. The object grants requests in its own update,
 * which the stage hazard fix runs only on every second game frame at 60 FPS, so the check often
 * came first: the 60 FPS audit saw the action end on its first frame about 100 times a minute
 * (Joseph flickering between it and standing for 15-40 s), against twice in a whole 30 FPS match,
 * where the action ran its full 2 s. At 60 FPS the check now takes the game's own "not yet"
 * path (return 1, state unchanged, as when FUN_004a4990 says not ready) once when the count is
 * 0, and ends the action only if it is still 0 a frame later.
 * SPARTAN_EOH_RESERVE_WAIT=0 leaves the code alone for one launch. */
static struct { uint64_t action; long long at; } eoh_reserve_waited[16];
/* Online: main-loop frames, counted at the loop's top (eoh_frame_top) and put back by a rewind. A clock gave each
 * PC, and each replay, its own answer: a 26 ms frame on one PC made the wait one frame longer there only. */
static uint32_t eoh_main_frames;
static int eoh_main_frames_on;
/* In an online fight the fight frame is the clock (eoh_net_fight_frame, set by eoh_net_install): main-loop frames also
 * count the frames in which one PC waits for the other's buttons or stands still to stay level, so a wait between two
 * checks made "the frame before" two main-loop frames back on that PC only (one PC gave up, the other waited again). */
static long long (*eoh_reserve_fight_frame)(void);
static ABI int eoh_reserve_wait(uint64_t action) {
    long long now, gap;
    const long long fight=eoh_reserve_fight_frame ? eoh_reserve_fight_frame() : -1;
    if (fight>=0) { now=fight; gap=2; }                                     /* this fight frame or the one before */
    else if (eoh_main_frames_on) { now=eoh_main_frames; gap=2; }           /* this frame or the one before */
    else {
        struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
        now=(long long)t.tv_sec*1000000+t.tv_nsec/1000; gap=25000;
    }
    int slot=0;
    for (int i=0;i<16;++i) {
        if (eoh_reserve_waited[i].action==action) { slot=i; break; }
        if (eoh_reserve_waited[i].at<eoh_reserve_waited[slot].at) slot=i;
    }
    if (eoh_reserve_waited[slot].action==action && now-eoh_reserve_waited[slot].at<gap) return 0;   /* waited last frame: give up */
    eoh_reserve_waited[slot].action=action;
    eoh_reserve_waited[slot].at=now;
    return 1;
}
static unsigned char *eoh_reserve_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_reserve_wait_60fps(unsigned char *image, uint64_t size) {
    enum { CHECK=0x4a4916, GRANTED=0x4a4921, NOT_YET=0x4a497b, GIVE_UP=0x4a4951 };
    static const unsigned char check[11]={0x41,0x83,0xbc,0x24,0x3c,0x05,0,0,0,   /* cmp dword [r12+0x53c],0 */
                                          0x74,0x30};                          /* je GIVE_UP */
    const char *e=getenv("SPARTAN_EOH_RESERVE_WAIT");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS stage object reservations left alone (SPARTAN_EOH_RESERVE_WAIT=0)");
        return;
    }
    if (CHECK+11>size || memcmp(image+CHECK,check,11)) {
        puts("Runtime: 60 FPS stage object reservations not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t granted=(uint64_t)(uintptr_t)(image+GRANTED), not_yet=(uint64_t)(uintptr_t)(image+NOT_YET),
                   give_up=(uint64_t)(uintptr_t)(image+GIVE_UP), host=(uint64_t)(uintptr_t)eoh_reserve_wait;
    memcpy(s+k,check,9); k+=9;                                         /* cmp dword [r12+0x53c],0 */
    s[k++]=0x74; s[k++]=0x0e;                                          /* je zero (past the 14-byte jmp) */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&granted,8); k+=8;   /* jmp GRANTED */
    /* zero: (k == 25) rbx, r12 and r14 are callee-saved; rsp is 16-byte aligned here. */
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xf7;                             /* mov rdi,r14: the action */
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&host,8); k+=8;               /* mov rax,eoh_reserve_wait */
    s[k++]=0xff; s[k++]=0xd0;                                          /* call rax */
    s[k++]=0x85; s[k++]=0xc0;                                          /* test eax,eax */
    s[k++]=0x74; s[k++]=0x13;                                          /* je give_up */
    s[k++]=0xbb; s[k++]=0x01; s[k++]=0; s[k++]=0; s[k++]=0;            /* mov ebx,1: not yet */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&not_yet,8); k+=8;  /* jmp NOT_YET */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&give_up,8); k+=8;  /* give_up: jmp GIVE_UP */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+CHECK) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(CHECK,11,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("stage object reservation stub out of jump range");
    eoh_reserve_stub=s;
    puts("Runtime: 60 FPS stage object reservations get one frame to be granted");
}

/* 60 FPS: the team-attack sequencer keeps its 30 FPS pace.
 * FUN_00522ea0 is the per-frame update shared by four sequencer classes (vtable thunks at
 * 0x5248a0, 0x526510, 0x527940, 0x528140), one of which runs the Dual Heat Attack. On every call
 * it adds 3000 / 30.0 = 100 to the state timer (object at +0x18: +0x3c the count, +0x40 the
 * state's length) and then runs the state's update, which moves on once the count reaches the
 * length. Nothing there is time-scaled, so at 60 FPS each timed state lasted half as long: the
 * Dual Heat Attack's opening cut-in (state FUN_005237f0, actions 0xe4 and 0xe5) went on to the
 * dash (0xe6) after 89 game frames in both modes, with the 90-frame cut-in animation only at
 * frame 44 at 60 FPS. The same state also plays a sound when the count reaches frame 12, so the
 * step is not halved (the test would then pass on two calls); instead the whole update runs on
 * every second game frame (EOH_PARITY == 0). States that wait for something else are checked one
 * game frame late at most. SPARTAN_EOH_TEAM_SEQUENCE=0 leaves the code alone for one launch. */
static unsigned char *eoh_sequence_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_team_sequence_60fps(unsigned char *image, uint64_t size) {
    enum { UPDATE=0x522ea0 };
    static const unsigned char entry[6]={0x55,0x48,0x89,0xe5,0x53,0x50};   /* push rbp; mov rbp,rsp; push rbx; push rax */
    const char *e=getenv("SPARTAN_EOH_TEAM_SEQUENCE");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS team-attack sequencer left alone (SPARTAN_EOH_TEAM_SEQUENCE=0)");
        return;
    }
    if (UPDATE+6>size || memcmp(image+UPDATE,entry,6)) {
        puts("Runtime: 60 FPS team-attack sequencer not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY), back=(uint64_t)(uintptr_t)(image+UPDATE+6);
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&parity,8); k+=8;             /* mov rax,&EOH_PARITY */
    s[k++]=0x80; s[k++]=0x38; s[k++]=0x00;                             /* cmp byte [rax],0 */
    s[k++]=0x74; s[k++]=0x01;                                          /* je run */
    s[k++]=0xc3;                                                       /* ret: skipped this frame */
    memcpy(s+k,entry,6); k+=6;                                         /* run: the moved instructions */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8);   /* back: jmp [rip+0] */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+UPDATE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(UPDATE,6,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("team-attack sequencer stub out of jump range");
    eoh_sequence_stub=s;
    puts("Runtime: 60 FPS team-attack sequencer updates on every second frame");
}

/* 60 FPS: motion blur keeps its 30 FPS length.
 * The game's motion blur (layer nuccLayerMotionBlur, on in cinematics such as Dual Heat Attacks
 * through the TLS flag +0x278) smears each pixel along how far it moved since the camera's previous
 * matrices: the velocity pass FUN_00ae6c30 (shader 0x1100000d) reprojects depth with
 * invViewProjMatrix and viewProjMatrixPrev, and the blur pass (pixel shader 0xb77ad2a7) takes 16
 * steps of 1/120 of that motion. FUN_00a5fcb0, called once per frame from the game loop
 * (FUN_00970320, game.cpp), copies the camera's view (+0x140) and projection (+0x100) into those
 * previous slots (+0x00, +0x40). At 60 FPS they were one 60 FPS frame old, so every smear was half
 * as long as on the PS4 (2026-11-23, Diavolo's DHA: in the time erase the enemy came in as a clear
 * model where the original shows a smeared ghost), and in scenes still updated on every second frame
 * the blur went on and off from one frame to the next. The previous slots now get the matrices from
 * two frames back (1/30 s, as on the PS4), kept per camera; a second call within a frame gives the
 * same answer, and a camera unseen for 100 ms starts again from its current matrices.
 * SPARTAN_EOH_BLUR_HISTORY=0 leaves the code alone for one launch. */
static unsigned char *eoh_blur_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
/* Camera cuts: the blur must not measure motion across a cut. The game never resets it there, so
 * the PS4 smears the first frame of every new shot (33 ms); with the history above the first two
 * 60 FPS frames were smeared full-screen and then snapped sharp (owner, 2026-11-24: stage crawl and
 * intro cuts look like the picture loses focus and re-hooks). A cut is a one-frame jump of the view:
 * the camera turns more than 10 degrees, the zoom changes more than 15 %, or the camera moves 4 times
 * further than in the frame before (and over 1 unit). Then the blur gets the new shot's own matrices
 * (no smear) and the history starts again from there (owner's pick: no smear at cuts). */
static volatile long eoh_blur_cuts;
static int eoh_view_cut(const float *was, const float *now, float last_move, float *move) {
    float dot=0.0f;
    for (int r=0;r<3;++r) for (int c=0;c<3;++c) dot+=was[r*4+c]*now[r*4+c];   /* trace(R1 R2^T) */
    float cosine=(dot-1.0f)*0.5f;
    if (cosine>1.0f) cosine=1.0f;
    if (cosine<-1.0f) cosine=-1.0f;
    /* camera position: translation in row 3 (row vectors) or column 3 */
    const int rows=fabsf(now[3])+fabsf(now[7])+fabsf(now[11])<1e-4f;
    float pw[3], pn[3];
    for (int j=0;j<3;++j) {
        pw[j]=0.0f; pn[j]=0.0f;
        for (int k=0;k<3;++k) {
            pw[j]-=rows ? was[12+k]*was[j*4+k] : was[k*4+j]*was[k*4+3];
            pn[j]-=rows ? now[12+k]*now[j*4+k] : now[k*4+j]*now[k*4+3];
        }
    }
    *move=sqrtf((pw[0]-pn[0])*(pw[0]-pn[0])+(pw[1]-pn[1])*(pw[1]-pn[1])+(pw[2]-pn[2])*(pw[2]-pn[2]));
    const float zoom_was=was[16+5], zoom_now=now[16+5];   /* projection [1][1] */
    const float zoom=zoom_was!=0.0f ? fabsf(zoom_now/zoom_was-1.0f) : 0.0f;
    const int cut=cosine<0.98481f /* 10 degrees */ || zoom>0.15f || (*move>1.0f && *move>4.0f*last_move);
    if (cut && __sync_fetch_and_add(&eoh_blur_cuts,1)<20) {
        printf("Motion blur: camera cut (turn %.1f deg, zoom %.0f %%, move %.1f vs %.1f) - no smear\n",
               (double)(acosf(cosine)*57.29578f),(double)(zoom*100.0f),(double)*move,(double)last_move);
        fflush(stdout);
    }
    return cut;
}
/* SPARTAN_EOH_CAMERA_TRACE=1: one line per call with the time (ms, the Scene log's clock), the
 * camera, its zoom (projection [1][1] = 1 / tan(half the vertical field of view)), the camera's
 * position and whether the blur took it as a cut; to find frames drawn through another camera. */
static long long eoh_scene_us(void);
static int eoh_demo_log;   /* SPARTAN_EOH_DEMO_LOG=1, see eoh_demo_log_install */
static void eoh_demo_cam_note(uint64_t camera, int cut, float move);
static int eoh_camera_trace=-1;
static void eoh_view_position(const float *m, float *p) {
    const int rows=fabsf(m[3])+fabsf(m[7])+fabsf(m[11])<1e-4f;
    for (int j=0;j<3;++j) {
        p[j]=0.0f;
        for (int k=0;k<3;++k) p[j]-=rows ? m[12+k]*m[j*4+k] : m[k*4+j]*m[k*4+3];
    }
}
static ABI void eoh_camera_prev(uint64_t camera) {
    static struct { uint64_t camera; long long us; float move; unsigned char saved[128], given[128]; } slots[8];
    if (eoh_camera_trace<0) { const char *t=getenv("SPARTAN_EOH_CAMERA_TRACE"); eoh_camera_trace=t && *t && strcmp(t,"0"); }
    struct timespec now; clock_gettime(CLOCK_MONOTONIC,&now);
    const long long us=(long long)now.tv_sec*1000000+now.tv_nsec/1000;
    unsigned char *c=(unsigned char *)(uintptr_t)camera, current[128];
    memcpy(current,c+0x140,64);      /* view, for +0x00 */
    memcpy(current+64,c+0x100,64);   /* projection, for +0x40 */
    int slot=-1, oldest=0;
    for (int i=0;i<8;++i) {
        if (slots[i].camera==camera) { slot=i; break; }
        if (slots[i].us<slots[oldest].us) oldest=i;
    }
    if (eoh_camera_trace>0 && (slot<0 || us-slots[slot].us>100000)) {
        float p[3], now[32]; memcpy(now,current,128); eoh_view_position(now,p);
        printf("Camera trace: %lld cam=%llx zoom %.4f aspect %.4f pos %.1f %.1f %.1f NEW\n",eoh_scene_us()/1000,
               (unsigned long long)camera,(double)now[16+5],(double)now[16+0],(double)p[0],(double)p[1],(double)p[2]);
    }
    if (slot<0 || us-slots[slot].us>100000) {        /* new or not seen lately: as the original */
        if (slot<0) slot=oldest;
        slots[slot].camera=camera;
        memcpy(slots[slot].given,current,128);
        memcpy(slots[slot].saved,current,128);
        slots[slot].move=0.0f;
        slots[slot].us=us;
    } else if (us-slots[slot].us>=4000) {            /* the next frame: last frame's matrices */
        float was[32], now[32], move=0.0f;
        memcpy(was,slots[slot].saved,128); memcpy(now,current,128);
        const int cut=eoh_view_cut(was,now,slots[slot].move,&move);
        if (cut)                                          /* a cut: the new shot's own matrices */
            memcpy(slots[slot].given,current,128);
        else
            memcpy(slots[slot].given,slots[slot].saved,128);
        if (eoh_demo_log) eoh_demo_cam_note(camera,cut,move);
        if (eoh_camera_trace>0) {
            float p[3]; eoh_view_position(now,p);
            printf("Camera trace: %lld cam=%llx zoom %.4f aspect %.4f pos %.1f %.1f %.1f move %.1f%s\n",eoh_scene_us()/1000,
                   (unsigned long long)camera,(double)now[16+5],(double)now[16+0],(double)p[0],(double)p[1],(double)p[2],
                   (double)move,cut ? " CUT" : "");
        }
        memcpy(slots[slot].saved,current,128);
        slots[slot].move=move;
        slots[slot].us=us;
    }                                                 /* else called again within this frame */
    memcpy(c,slots[slot].given,128);
}
static void eoh_motion_blur_60fps(unsigned char *image, uint64_t size) {
    enum { SAVE=0xa5fcb0 };
    static const unsigned char entry[16]={0x55,0x48,0x89,0xe5,0x53,0x50,            /* push rbp; mov rbp,rsp; push rbx; push rax */
                                          0x48,0x89,0xfb,0x48,0x8d,0xb3,0x40,0x01,0,0}; /* mov rbx,rdi; lea rsi,[rbx+0x140] */
    const char *e=getenv("SPARTAN_EOH_BLUR_HISTORY");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS motion blur left alone (SPARTAN_EOH_BLUR_HISTORY=0)");
        return;
    }
    /* Options > Graphics > Motion blur: only Full keeps the 30 FPS length; Reduced is the game's own
     * 60 FPS blur and Off zeroes the motion in the shaders (vk_eoh_motion.h), so the camera's
     * matrices are left alone for both. */
    if (gpu_enabled && spartanportgpu_eoh_motion_blur()!=0) {
        printf("Runtime: motion blur %s (Options > Graphics)\n",spartanportgpu_eoh_motion_blur()==2 ? "off" : "reduced");
        return;
    }
    if (SAVE+16>size || memcmp(image+SAVE,entry,16)) {
        puts("Runtime: 60 FPS motion blur not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    const uint64_t host=(uint64_t)(uintptr_t)eoh_camera_prev;
    /* Entered by a tail jump with rsp at 8 mod 16, like a call; rdi is the camera. */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;                /* sub rsp,8 */
    s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&host,8); k+=8;               /* mov rax,eoh_camera_prev */
    s[k++]=0xff; s[k++]=0xd0;                                          /* call rax */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;                /* add rsp,8 */
    s[k++]=0xc3;                                                       /* ret: the copies are done */
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SAVE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    const int ok=install_jump(SAVE,6,s);
    protect(page,0x2000,1|4);
    if (!ok) fail("motion blur stub out of jump range");
    eoh_blur_stub=s;
    puts("Runtime: 60 FPS motion blur measures motion over two frames (30 FPS length)");
}

/* 60 FPS: camera and object animations do not blend across cuts.
 * Animation tracks hold values at whole frames (100 time units per frame) and the readers blend the
 * two values around the current time with ratio = (time - first) / (second - first): keyed 3D
 * vectors FUN_009edce0 (format 6, 16-byte keys: frame, x, y, z), keyed rotations FUN_009eda40
 * (format 10, 20-byte keys: frame and a quaternion), keyed numbers FUN_011faec0 (format 12, 8-byte
 * keys: frame, value; e.g. a camera's zoom), baked vectors FUN_00ad65e0 (format 0x15, a header with
 * the step, then x, y, z per step; scales) and baked rotations FUN_00ad5710 (format 0x11, the step,
 * then four shorts per step; camera angles and most bones). Keyed readers: +0x8 the first key,
 * +0x10 the current. Track formats from the game's own files (data/spc/5dvl01gha1.xfbin, read with
 * C:\eoh-pc\work\dha-re\xfbtool\anm.py): a camera is keyed position + baked rotation + keyed zoom.
 * At 30 FPS the time lands on whole frames, so a cut made with two values one frame apart is never
 * shown blended; at 60 FPS the time also lands half way and that frame shows the camera half way
 * across the cut. Owner, 2026-11-24, Diavolo's Dual Heat Attack ("What you just saw and touched..."):
 * after the fade to black one dim frame showed Kars from a wrong, closer angle before the torso shot,
 * in all 10 recorded 60 FPS DHAs and never at 30 FPS. That cut (frame 99 -> 100) moves the camera
 * 834 units, turns it 138.6 degrees and zooms 65.5 -> 22.6; with position and zoom snapped but not
 * the baked rotation the frame looked at Kars' waist (test 2026-11-24 04:16).
 * Stubs at each reader's "ratio is ready" point send the ratio through eoh_key_ratio*: a segment one
 * frame long that changes at least 4 times as fast as the segments next to it, and is not part of a
 * steady ease (eoh_cut_ease), is a cut, and then shows the new value (as the 30 FPS frame at its end
 * does). Anything else blends as before; a false cut only makes one frame step like 30 FPS.
 * SPARTAN_EOH_CAMERA_CUTS=0 leaves the code alone. */
enum { EOH_FRAME_UNITS=100, EOH_CUT_KINDS=6,   /* animation time per frame */
       EOH_KEY_GAP_MAX=0x100000 };   /* keys further apart than ~10000 frames are not keys (past the end) */
static volatile long long eoh_cut_counts[EOH_CUT_KINDS];
static volatile long eoh_cut_logged[EOH_CUT_KINDS];
static const char *const eoh_cut_kinds[EOH_CUT_KINDS]={"position","rotation","number","baked vector","baked rotation","baked number"};
static float eoh_cut_distance(const float *a, const float *b, int kind) {
    if (kind==2) return fabsf(a[0]-b[0]);
    if (kind!=1) {
        const float x=a[0]-b[0], y=a[1]-b[1], z=a[2]-b[2];
        return sqrtf(x*x+y*y+z*z);
    }
    float dot=fabsf(a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3]);
    if (dot>1.0f) dot=1.0f;
    return 2.0f*acosf(dot);   /* the angle between the two rotations */
}
/* A steady ease: the change keeps shrinking (or growing) by about the same factor, 2 to 20 per
 * frame, from the segment to its neighbour and on to the next one. Fast eases look like cuts to
 * the 4x test (Bucciarati's intro zipper scales 30 -> 7 -> 1.7 per frame, the fight's "Round 1"
 * banner 60 -> 15 -> ...) and snapping them made a visible hitch (owner, 2026-11-24: "bounce").
 * Checked on the game's own animations (dha-re\xfbtool\rulec.py): of about 7000 snaps in the
 * team's DHAs, intros and endings this drops 370 smooth ones and keeps every camera cut. */
static int eoh_cut_ease(float speed, float close, float further) {
    if (!(close>1e-9f) || !(further>1e-9f)) return 0;
    const float r1=speed/close, r2=close/further;
    return r2>2.0f && r2<20.0f && r1>0.5f*r2 && r1<2.0f*r2;
}
/* speed: the segment's change; before/after: its neighbours' and before2/after2 the next ones out
 * (negative when there is none), all per frame. */
/* SPARTAN_EOH_CUT_TRACE=1: every one-frame segment that changes at least twice as fast as its
 * faster neighbour, whatever the decision, with the time (ms, as in the Scene log), the track's
 * data address (one address = one track of one object) and all neighbours. No cap. */
static long long eoh_scene_us(void);
static int eoh_cut_trace=-1;
static void eoh_cut_trace_line(const void *track, int kind, unsigned from, float ratio, float speed, float before,
                               float after, float before2, float after2, const char *what) {
    printf("Cut trace: %lld a=%lld %s track=%llx at %u ratio %.3f change %g before %g after %g before2 %g after2 %g -> %s\n",
           eoh_scene_us()/1000,eoh_audit_now_us()/1000,eoh_cut_kinds[kind],(unsigned long long)(uintptr_t)track,from,(double)ratio,(double)speed,
           (double)before,(double)after,(double)before2,(double)after2,what);
}
static float eoh_cut_decide(float ratio, float speed, float before, float after, float before2, float after2,
                            int kind, unsigned from, const void *track) {
    if (eoh_cut_trace<0) { const char *e=getenv("SPARTAN_EOH_CUT_TRACE"); eoh_cut_trace=e && *e && strcmp(e,"0"); }
    const float around=before>after ? before : after;
    const int traced=eoh_cut_trace && around>=0.0f && speed>1e-4f && speed>2.0f*around+1e-6f;
    if (around<0.0f || !(speed>1e-4f) || !(speed>4.0f*around+1e-6f)) {
        if (traced) eoh_cut_trace_line(track,kind,from,ratio,speed,before,after,before2,after2,"blend (under 4x)");
        return ratio;
    }
    if (eoh_cut_ease(speed,after,after2) || eoh_cut_ease(speed,before,before2)) {
        if (traced) eoh_cut_trace_line(track,kind,from,ratio,speed,before,after,before2,after2,"blend (ease)");
        return ratio;
    }
    __sync_fetch_and_add(&eoh_cut_counts[kind],1);
    if (traced) eoh_cut_trace_line(track,kind,from,ratio,speed,before,after,before2,after2,"hold");
    else if (__sync_fetch_and_add(&eoh_cut_logged[kind],1)<40) {
        printf("Camera cut: %s at %u ratio %.2f -> 0 (held), change %g vs %g around\n",eoh_cut_kinds[kind],from,
               (double)ratio,(double)speed,(double)around);
        fflush(stdout);
    }
    return 0.0f;   /* hold the old value up to the cut, as the 30 FPS frame at the segment's start does */
}
/* Keyed tracks: keys of `words` 32-bit words, the frame first (100 per frame). */
static float eoh_key_ratio(const uint32_t *key, uint64_t reader, float ratio, int kind, unsigned words) {
    if (!(ratio>0.0f && ratio<1.0f)) return ratio;
    const uint32_t *next=key+words, *after=next+words;
    if (next[0]-key[0]!=EOH_FRAME_UNITS) return ratio;     /* only keys one frame apart */
    const float speed=eoh_cut_distance((const float *)(key+1),(const float *)(next+1),kind);
    float before=-1.0f, before2=-1.0f, later=-1.0f, later2=-1.0f;
    uint64_t first=0;
    memcpy(&first,(const void *)(uintptr_t)(reader+8),8);
    if ((uint64_t)(uintptr_t)key>first) {
        const uint32_t *prev=key-words;
        const uint32_t gap=key[0]-prev[0];
        if (gap && gap<EOH_KEY_GAP_MAX) {
            before=eoh_cut_distance((const float *)(prev+1),(const float *)(key+1),kind)*EOH_FRAME_UNITS/(float)gap;
            if ((uint64_t)(uintptr_t)prev>first) {
                const uint32_t *prev2=prev-words;
                const uint32_t gap2=prev[0]-prev2[0];
                if (gap2 && gap2<EOH_KEY_GAP_MAX)
                    before2=eoh_cut_distance((const float *)(prev2+1),(const float *)(prev+1),kind)*EOH_FRAME_UNITS/(float)gap2;
            }
        }
    }
    if (after[0]>next[0] && after[0]-next[0]<EOH_KEY_GAP_MAX) {  /* the segments after, when there are */
        later=eoh_cut_distance((const float *)(next+1),(const float *)(after+1),kind)*EOH_FRAME_UNITS/(float)(after[0]-next[0]);
        const uint32_t *after2=after+words;
        if (after2[0]>after[0] && after2[0]-after[0]<EOH_KEY_GAP_MAX)
            later2=eoh_cut_distance((const float *)(after+1),(const float *)(after2+1),kind)*EOH_FRAME_UNITS/(float)(after2[0]-after[0]);
    }
    return eoh_cut_decide(ratio,speed,before,later,before2,later2,kind,key[0],(const void *)(uintptr_t)first);
}
static ABI float eoh_key_ratio_vec(const uint32_t *key, uint64_t reader, float ratio) { return eoh_key_ratio(key,reader,ratio,0,4); }
static ABI float eoh_key_ratio_rot(const uint32_t *key, uint64_t reader, float ratio) { return eoh_key_ratio(key,reader,ratio,1,5); }
static ABI float eoh_key_ratio_num(const uint32_t *key, uint64_t reader, float ratio) { return eoh_key_ratio(key,reader,ratio,2,2); }
/* Baked vectors (FUN_00ad65e0): a header with the step between values (+0), then x, y, z per step. */
static ABI float eoh_key_ratio_baked(const float *value, const uint32_t *header, float ratio) {
    if (!(ratio>0.0f && ratio<1.0f) || header[0]!=EOH_FRAME_UNITS) return ratio;
    const float *values=(const float *)(header+1);
    const float speed=eoh_cut_distance(value,value+3,0);
    const float before=value>values ? eoh_cut_distance(value-3,value,0) : -1.0f;
    const float before2=value-3>values ? eoh_cut_distance(value-6,value-3,0) : -1.0f;
    /* Past the last value these read the data that follows (inside the loaded file): a value
     * there that is not a number only drops the ease test. */
    float later=eoh_cut_distance(value+3,value+6,0), later2=eoh_cut_distance(value+6,value+9,0);
    if (!(later>=0.0f && later<1e30f)) later=-1.0f;
    if (!(later2>=0.0f && later2<1e30f)) later2=-1.0f;
    return eoh_cut_decide(ratio,speed,before,later,before2,later2,3,(unsigned)((value-values)/3)*EOH_FRAME_UNITS,header);
}
/* Baked rotations (FUN_00ad5710, format 0x11): a header with the step (+0), then a quaternion of
 * four shorts (x / 32767) per step. Cameras keep their angles here (Diavolo's DHA: 138.6 degrees
 * in one frame at its frame 99 -> 100 cut; with only positions and zoom snapped the in-between
 * frame looked at Kars' waist), and most bones and the DHA's black board do too. */
static float eoh_short4_angle(const int16_t *a, const int16_t *b) {
    float dot=0.0f, na=0.0f, nb=0.0f;
    for (int i=0;i<4;++i) {
        dot+=(float)a[i]*(float)b[i]; na+=(float)a[i]*(float)a[i]; nb+=(float)b[i]*(float)b[i];
    }
    if (!(na>0.0f) || !(nb>0.0f)) return 0.0f;
    float c=fabsf(dot)/sqrtf(na*nb);
    if (c>1.0f) c=1.0f;
    return 2.0f*acosf(c);
}
static ABI float eoh_key_ratio_short4(const int16_t *value, const uint32_t *header, uint32_t index, float ratio) {
    if (!(ratio>0.0f && ratio<1.0f) || header[0]!=EOH_FRAME_UNITS) return ratio;
    const float speed=eoh_short4_angle(value,value+4);
    const float before=index>=1 ? eoh_short4_angle(value-4,value) : -1.0f;
    const float before2=index>=2 ? eoh_short4_angle(value-8,value-4) : -1.0f;
    const float later=eoh_short4_angle(value+4,value+8);    /* past the end: the data that follows */
    const float later2=eoh_short4_angle(value+8,value+12);
    return eoh_cut_decide(ratio,speed,before,later,before2,later2,4,index*EOH_FRAME_UNITS,header);
}
/* 60 FPS: every animation on one beat. The animation clock step FUN_009e9690 (player, step) adds
 * (int)(step * speed +0x48) to the time at +0x3c (old time to +0x170); every nuccAnm player goes
 * through it (vtables 0x1f85c98 and 0x1f92e58, direct call from FUN_007ba920). At 30 FPS a player
 * moves 100 per frame and always sits on a whole frame; at 60 FPS a normal-speed player moves 50, so
 * one started on an in-between frame stays half a frame out of step with the rest for its whole
 * life and its cuts land one 60 FPS frame before or after theirs. Found with SPARTAN_EOH_CUT_TRACE
 * (2026-11-24): in Diavolo's DHA a second animation (likely Kars' damage animation) made its 953-unit
 * cut one frame before the camera's; two animations of one character intro started a frame apart.
 * Rule: on frames where EOH_PARITY is 0 a normal-speed player (step 50) sits on a whole frame; one
 * that would not holds for that one frame (step 0: its current pose stays up 17 ms longer, like the
 * 30 FPS game showing a frame for 33 ms) and is in step from then on. Other speeds (slow motion,
 * half-rate tasks stepping 100) are left alone. SPARTAN_EOH_ANIM_BEAT=0 leaves the clock alone. */
static unsigned char *eoh_beat_parity;
static volatile long eoh_beat_holds, eoh_beat_logged;
/* Only players stepped once on every frame are put on the beat. A player stepped every second frame
 * (an effect in a half-rate task, at the halved time scale) sees the same parity on every call, so
 * it would be held on every call and freeze (owner, 2026-11-25: Hol Horse's gun flashes, Kakyoin's
 * barrier and Emerald Splash hung in the air; log: one player held at time 100 every 33 ms). So the
 * table below keeps, per player, the "beat" it was last stepped in (a beat ends when EOH_PARITY
 * changes): one stepped in the beat just before this one alternated; any other is left alone.
 * It was a direct-mapped table by address (a collision cost one decision). Online that split the
 * fight: players in the shared heap sit at different addresses on the two PCs (rb-run43 logs: the
 * same first hold at 0x10062b2b20 on one, 0x10062acd40 on the other), so a collision, and with it a
 * hold, happened on one PC only; the animation then ran one 60 FPS frame apart and its events with it
 * (rb-run42, rb-run43: an action start taking 8 random numbers 1-2 frames apart; one became a split).
 * Now each player's answer depends only on its own steps: open addressing (all colliding players
 * kept, a lookup only stops at a never-used slot), entries older than the last beat reused, the
 * table rebuilt from the live entries every EOH_BEAT_REBUILD beats or when half full. It goes back
 * with the fight on a rewind (eoh_rewind_keeps). In an online fight the beat is the fight frame: a
 * PC that waits for the other's buttons runs main-loop frames in which the game's own task flips
 * EOH_PARITY without the fight moving, so counting flips would run ahead on that PC only. */
enum { EOH_BEAT_SLOTS=8192 /* a power of two */, EOH_BEAT_REBUILD=64, EOH_BEAT_BACK=30 /* more than a rewind */ };
typedef struct { uint64_t player; uint32_t beat, unused; } EohBeatSeen;
static struct { uint32_t beat, parity, used, online; EohBeatSeen e[EOH_BEAT_SLOTS]; } eoh_beat_seen;
static EohBeatSeen eoh_beat_spare[EOH_BEAT_SLOTS];  /* for the rebuild only */
static volatile int eoh_beat_lock;
static unsigned eoh_beat_home(uint64_t player) { return (unsigned)((player*0x9e3779b97f4a7c15ull)>>51)&(EOH_BEAT_SLOTS-1); }
static void eoh_beat_rebuild(void) {
    const uint32_t now=eoh_beat_seen.beat;
    unsigned kept=0;
    memcpy(eoh_beat_spare,eoh_beat_seen.e,sizeof(eoh_beat_spare));
    memset(eoh_beat_seen.e,0,sizeof(eoh_beat_seen.e));
    for (unsigned k=0;k<EOH_BEAT_SLOTS;++k) {
        const EohBeatSeen s=eoh_beat_spare[k];
        if (!s.player || s.beat+1<now) continue;                 /* empty, or not stepped in the last beat */
        unsigned i=eoh_beat_home(s.player);
        while (eoh_beat_seen.e[i].player) i=(i+1)&(EOH_BEAT_SLOTS-1);
        eoh_beat_seen.e[i]=s; ++kept;
    }
    eoh_beat_seen.used=kept;
}
/* The beat now: in an online fight the fight frame +1 (eoh_reserve_fight_frame, the same on both PCs whatever
 * either waited); elsewhere one more each time EOH_PARITY changed since the last call. Into or out of an online
 * fight, or when a new one starts (the frame goes far back; a rewind puts the table back with it), the table starts
 * empty. */
static void eoh_beat_advance(int parity) {
    const long long fight=eoh_reserve_fight_frame ? eoh_reserve_fight_frame() : -1;
    const uint32_t online=fight>=0, was=eoh_beat_seen.beat;
    uint32_t beat=was;
    if (online) beat=(uint32_t)fight+1;
    else if (!beat || (uint32_t)parity!=eoh_beat_seen.parity) ++beat;
    eoh_beat_seen.parity=(uint32_t)parity;
    eoh_beat_seen.beat=beat;
    if (online!=eoh_beat_seen.online || (online && beat+EOH_BEAT_BACK<was)) {
        memset(eoh_beat_seen.e,0,sizeof(eoh_beat_seen.e));
        eoh_beat_seen.used=0; eoh_beat_seen.online=online;
    } else if (beat!=was && (beat%EOH_BEAT_REBUILD==0 || eoh_beat_seen.used>EOH_BEAT_SLOTS/2)) eoh_beat_rebuild();
}
/* Marks the player stepped in this beat; returns the beat it was stepped in before (0: never). */
static uint32_t eoh_beat_mark(uint64_t player, int parity) {
    eoh_beat_advance(parity);
    const uint32_t now=eoh_beat_seen.beat;
    unsigned i=eoh_beat_home(player), reuse=EOH_BEAT_SLOTS;
    for (unsigned n=0;n<EOH_BEAT_SLOTS;++n,i=(i+1)&(EOH_BEAT_SLOTS-1)) {
        EohBeatSeen *s=eoh_beat_seen.e+i;
        if (s->player==player) { const uint32_t was=s->beat; s->beat=now; return was; }
        if (!s->player) break;                                    /* never used: the player is not in the table */
        if (reuse==EOH_BEAT_SLOTS && s->beat+1<now) reuse=i;      /* not stepped in the last beat: free again */
    }
    if (reuse==EOH_BEAT_SLOTS) {
        if (eoh_beat_seen.e[i].player) return 0;                  /* full (the rebuild keeps it at most half full) */
        reuse=i; ++eoh_beat_seen.used;
    }
    eoh_beat_seen.e[reuse].player=player; eoh_beat_seen.e[reuse].beat=now;
    return 0;
}
/* The Situation Finish's camera animation player ([manager +0x80], made by FUN_000ced00) is stepped
 * by a full 30 FPS frame (100) on every 60 FPS frame, and the finish's timeline reads its time
 * (FUN_000ce620): the whole finish ran at double speed (2026-11-28, sflog30/sflog60: hit sound
 * 6,734 ms after the start at 30 FPS, 3,367 at 60). That player gets half the step. */
static uint64_t eoh_sitfin_manager;
static ABI int eoh_anim_beat(uint64_t player, int time, int step) {
    if (eoh_sitfin_manager && step==EOH_FRAME_UNITS && eoh_beat_parity &&
        player==*(const uint64_t *)(uintptr_t)(eoh_sitfin_manager+0x80)) return EOH_FRAME_UNITS/2;
    if (step!=EOH_FRAME_UNITS/2 || !eoh_beat_parity) return step;
    const int next=time+step, phase=((next%EOH_FRAME_UNITS)+EOH_FRAME_UNITS)%EOH_FRAME_UNITS;
    if (phase!=0 && phase!=EOH_FRAME_UNITS/2) return step;         /* not on a half-frame grid at all */
    const int parity=*eoh_beat_parity!=0;
    while (__sync_lock_test_and_set(&eoh_beat_lock,1)) {}
    const uint32_t was=eoh_beat_mark(player,parity), now=eoh_beat_seen.beat;
    __sync_lock_release(&eoh_beat_lock);
    if (!was || was+1!=now) return step;                           /* new, or not stepped on every frame */
    if ((phase==0)==(parity==0)) return step;                      /* in step */
    __sync_fetch_and_add(&eoh_beat_holds,1);
    if (eoh_cut_trace>0 || __sync_fetch_and_add(&eoh_beat_logged,1)<40) {
        printf("Animation beat: %lld a=%lld player=%llx time %d held one frame (parity %d)\n",eoh_scene_us()/1000,
               eoh_audit_now_us()/1000,(unsigned long long)player,time,parity);
        fflush(stdout);
    }
    return 0;
}
/* Baked numbers (FUN_01224090, format 0x16, e.g. material values): a header with the step (+0), then
 * one float per step. The DHA comic cut-in's background ring (data/demo/dual_cmn.xfbin, dual_cmn_cut_
 * main_ui / sub_ui, de_ring01) jumps by 2.954 between its frames 65 and 66; at 60 FPS the frame in
 * between drew the comic background and splatters wrong for 17 ms (owner, 2026-11-24: "kanji
 * stutter"; camera trace and frame timing put it at that frame). Format 0x18 (FUN_01224050) does
 * not blend at all. */
static ABI float eoh_key_ratio_float1(const float *value, const uint32_t *header, uint32_t index, float ratio) {
    if (!(ratio>0.0f && ratio<1.0f) || header[0]!=EOH_FRAME_UNITS) return ratio;
    const float speed=fabsf(value[1]-value[0]);
    const float before=index>=1 ? fabsf(value[0]-value[-1]) : -1.0f;
    const float before2=index>=2 ? fabsf(value[-1]-value[-2]) : -1.0f;
    float later=fabsf(value[2]-value[1]), later2=fabsf(value[3]-value[2]);   /* past the end: data that follows */
    if (!(later<1e30f)) later=-1.0f;
    if (!(later2<1e30f)) later2=-1.0f;
    return eoh_cut_decide(ratio,speed,before,later,before2,later2,5,index*EOH_FRAME_UNITS,header);
}
enum { EOH_CUT_STUB=448 };   /* bytes of camera cut and animation beat stubs */
static unsigned char *eoh_cut_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static void eoh_camera_cuts_60fps(unsigned char *image, uint64_t size) {
    enum { VEC_STORE=0x9edd54, VEC_BACK=0x9edd59, ROT_STORE=0x9edaa4, ROT_BACK=0x9edaa9,
           BAKED_STORE=0xad662e, BAKED_BACK=0xad6633, NUM_LOAD=0x11faf04, NUM_BACK=0x11faf0c, ONE=0x161972c,
           SHORT4_STORE=0xad5762, SHORT4_BACK=0xad576a, BEAT_ADD=0x9e96ba, BEAT_BACK=0x9e96c1,
           FLOAT1_ONE=0x12240b2, FLOAT1_BACK=0x12240ba, ONE_F1=0x1625758 };
    static const unsigned char vec_store[10]={0xc5,0xfa,0x11,0x45,0xa4, 0xc5,0xfa,0x10,0x40,0x04},  /* vmovss [rbp-0x5c],xmm0; vmovss xmm0,[rax+4] */
                               rot_store[10]={0xc5,0xfa,0x11,0x45,0x8c, 0xc5,0xfa,0x10,0x43,0x04},  /* vmovss [rbp-0x74],xmm0; vmovss xmm0,[rbx+4] */
                               baked_store[9]={0xc5,0xfa,0x11,0x45,0x8c, 0x4c,0x8d,0x75,0xb0},      /* vmovss [rbp-0x74],xmm0; lea r14,[rbp-0x50] */
                               num_load[10]={0xc5,0xfa,0x10,0x0d,0x20,0xe8,0x41,0x00, 0xc5,0xf2},  /* vmovss xmm1,[rip+0x41e820] (1.0) */
                               short4_store[8]={0xc5,0xfa,0x11,0x85,0x6c,0xff,0xff,0xff},           /* vmovss [rbp-0x94],xmm0 */
                               beat_add[7]={0x44,0x01,0xf8, 0x41,0x89,0x46,0x3c},                 /* add eax,r15d; mov [r14+0x3c],eax */
                               float1_one[8]={0xc5,0xfa,0x10,0x0d,0x9e,0x16,0x40,0x00};           /* vmovss xmm1,[rip+...] (1.0) */
    const char *e=getenv("SPARTAN_EOH_CAMERA_CUTS");
    if (e && !strcmp(e,"0")) {
        puts("Runtime: 60 FPS camera cuts left alone (SPARTAN_EOH_CAMERA_CUTS=0)");
        return;
    }
    if (VEC_STORE+10>size || ROT_STORE+10>size || BAKED_STORE+9>size || NUM_LOAD+10>size || ONE+4>size ||
        SHORT4_STORE+8>size || memcmp(image+VEC_STORE,vec_store,10) || memcmp(image+ROT_STORE,rot_store,10) ||
        memcmp(image+BAKED_STORE,baked_store,9) || memcmp(image+NUM_LOAD,num_load,10) ||
        memcmp(image+SHORT4_STORE,short4_store,8) || BEAT_ADD+7>size || FLOAT1_ONE+8>size || ONE_F1+4>size ||
        memcmp(image+FLOAT1_ONE,float1_one,8)) {
        puts("Runtime: 60 FPS camera cuts not adjusted (unexpected code)");
        return;
    }
    unsigned char *s=allocate(page_size);
    unsigned k=0;
#define EMIT_CALL(fn) do { const uint64_t h_=(uint64_t)(uintptr_t)(fn); \
        s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&h_,8); k+=8; s[k++]=0xff; s[k++]=0xd0; } while (0)   /* mov rax,fn; call rax */
#define EMIT_BACK(at) do { const uint64_t b_=(uint64_t)(uintptr_t)(image+(at)); \
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&b_,8); k+=8; } while (0)     /* jmp [rip+0] */
    /* Keyed vectors (FUN_009edce0): rax the key (needed after), rbx the reader, rsp at 0 mod 16. */
    const unsigned vec=k;
    s[k++]=0x50;                                                       /* push rax */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;                /* sub rsp,8 */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xc7;                             /* mov rdi,rax */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xde;                             /* mov rsi,rbx */
    EMIT_CALL(eoh_key_ratio_vec);                                      /* xmm0: the ratio, in and out */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;                /* add rsp,8 */
    s[k++]=0x58;                                                       /* pop rax */
    memcpy(s+k,vec_store,5); k+=5;                                     /* vmovss [rbp-0x5c],xmm0 */
    EMIT_BACK(VEC_BACK);
    /* Keyed rotations (FUN_009eda40): rbx the key (kept by the call), rdi the reader (free after),
     * rsp at 0 mod 16. */
    const unsigned rot=k=(k+15)&~15u;
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xfe;                             /* mov rsi,rdi */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xdf;                             /* mov rdi,rbx */
    EMIT_CALL(eoh_key_ratio_rot);
    memcpy(s+k,rot_store,5); k+=5;                                     /* vmovss [rbp-0x74],xmm0 */
    EMIT_BACK(ROT_BACK);
    /* Baked vectors (FUN_00ad65e0): rsi this step's value (needed after), rbx the header, rsp at
     * 0 mod 16. */
    const unsigned baked=k=(k+15)&~15u;
    s[k++]=0x56;                                                       /* push rsi */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;                /* sub rsp,8 */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xf7;                             /* mov rdi,rsi */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xde;                             /* mov rsi,rbx */
    EMIT_CALL(eoh_key_ratio_baked);
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;                /* add rsp,8 */
    s[k++]=0x5e;                                                       /* pop rsi */
    memcpy(s+k,baked_store,5); k+=5;                                   /* vmovss [rbp-0x74],xmm0 */
    EMIT_BACK(BAKED_BACK);
    /* Keyed numbers (FUN_011faec0, a leaf: rsp at 8 mod 16): rax the key and rsi the output (needed
     * after), rdi the reader; then the moved load of 1.0 into xmm1. */
    const unsigned num=k=(k+15)&~15u;
    s[k++]=0x50;                                                       /* push rax */
    s[k++]=0x56;                                                       /* push rsi */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;                /* sub rsp,8 */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xfe;                             /* mov rsi,rdi */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xc7;                             /* mov rdi,rax */
    EMIT_CALL(eoh_key_ratio_num);
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;                /* add rsp,8 */
    s[k++]=0x5e;                                                       /* pop rsi */
    s[k++]=0x58;                                                       /* pop rax */
    { const uint64_t one=(uint64_t)(uintptr_t)(image+ONE);
      s[k++]=0x48; s[k++]=0xb9; memcpy(s+k,&one,8); k+=8; }            /* mov rcx,&1.0 */
    s[k++]=0xc5; s[k++]=0xfa; s[k++]=0x10; s[k++]=0x09;                /* vmovss xmm1,[rcx] */
    EMIT_BACK(NUM_BACK);
    /* Baked rotations (FUN_00ad5710): rbx the header, r13 the step's index, eax its first short
     * (needed after), rsp at 0 mod 16. */
    const unsigned short4=k=(k+15)&~15u;
    s[k++]=0x50;                                                       /* push rax */
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;                /* sub rsp,8 */
    s[k++]=0x4a; s[k++]=0x8d; s[k++]=0x7c; s[k++]=0xeb; s[k++]=0x04;   /* lea rdi,[rbx+r13*8+4]: this step's value */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xde;                             /* mov rsi,rbx */
    s[k++]=0x44; s[k++]=0x89; s[k++]=0xea;                             /* mov edx,r13d */
    EMIT_CALL(eoh_key_ratio_short4);
    s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;                /* add rsp,8 */
    s[k++]=0x58;                                                       /* pop rax */
    memcpy(s+k,short4_store,8); k+=8;                                  /* vmovss [rbp-0x94],xmm0 */
    EMIT_BACK(SHORT4_BACK);
    /* Animation clock step (FUN_009e9690, see eoh_anim_beat): r14 the player, eax its old time
     * (also still at [r14+0x3c]), r15d the step (needed after), rsp at 0 mod 16. */
    const unsigned beat=k=(k+15)&~15u;
    s[k++]=0x4c; s[k++]=0x89; s[k++]=0xf7;                             /* mov rdi,r14 */
    s[k++]=0x89; s[k++]=0xc6;                                          /* mov esi,eax */
    s[k++]=0x44; s[k++]=0x89; s[k++]=0xfa;                             /* mov edx,r15d */
    EMIT_CALL(eoh_anim_beat);
    s[k++]=0x41; s[k++]=0x89; s[k++]=0xc7;                             /* mov r15d,eax */
    s[k++]=0x41; s[k++]=0x8b; s[k++]=0x46; s[k++]=0x3c;                /* mov eax,[r14+0x3c] */
    memcpy(s+k,beat_add,7); k+=7;                                      /* add eax,r15d; mov [r14+0x3c],eax */
    EMIT_BACK(BEAT_BACK);
    /* Baked numbers (FUN_01224090, a leaf: rsp at 8 mod 16): rcx the header, eax the index, rsi the
     * output (all needed after), xmm0 the ratio; then the moved load of 1.0 into xmm1. */
    const unsigned float1=k=(k+15)&~15u;
    s[k++]=0x50; s[k++]=0x51; s[k++]=0x56;                             /* push rax; push rcx; push rsi */
    s[k++]=0x48; s[k++]=0x8d; s[k++]=0x7c; s[k++]=0x81; s[k++]=0x04;   /* lea rdi,[rcx+rax*4+4]: this step's value */
    s[k++]=0x48; s[k++]=0x89; s[k++]=0xce;                             /* mov rsi,rcx */
    s[k++]=0x89; s[k++]=0xc2;                                          /* mov edx,eax */
    EMIT_CALL(eoh_key_ratio_float1);
    s[k++]=0x5e; s[k++]=0x59; s[k++]=0x58;                             /* pop rsi; pop rcx; pop rax */
    { const uint64_t one=(uint64_t)(uintptr_t)(image+ONE_F1);
      s[k++]=0x49; s[k++]=0xbb; memcpy(s+k,&one,8); k+=8; }            /* mov r11,&1.0 */
    s[k++]=0xc4; s[k++]=0xc1; s[k++]=0x7a; s[k++]=0x10; s[k++]=0x0b;   /* vmovss xmm1,[r11] */
    EMIT_BACK(FLOAT1_BACK);
#undef EMIT_CALL
#undef EMIT_BACK
    if (k>EOH_CUT_STUB) fail("internal: camera cut stub size");
    protect(s,page_size,1|4);
    int ok=1;
    const char *b=getenv("SPARTAN_EOH_ANIM_BEAT");
    const int beat_on=!(b && !strcmp(b,"0")) && !memcmp(image+BEAT_ADD,beat_add,7);
    if (beat_on) eoh_beat_parity=image+EOH_PARITY;
    { const char *t=getenv("SPARTAN_EOH_CUT_TRACE"); eoh_cut_trace=t && *t && strcmp(t,"0"); }
    const uint64_t sites[7]={VEC_STORE,ROT_STORE,BAKED_STORE,NUM_LOAD,SHORT4_STORE,FLOAT1_ONE,BEAT_ADD};
    const unsigned lengths[7]={5,5,5,8,8,8,7}, offsets[7]={vec,rot,baked,num,short4,float1,beat};
    for (int i=0;i<6+beat_on && ok;++i) {
        unsigned char *page=(unsigned char *)((uintptr_t)(image+sites[i]) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        ok=install_jump(sites[i],lengths[i],s+offsets[i]);
        protect(page,0x2000,1|4);
    }
    if (!ok) fail("camera cut stub out of jump range");
    eoh_cut_stub=s;
    puts("Runtime: 60 FPS animations hold across one-frame cuts (keyed positions, rotations, numbers; baked vectors, rotations, numbers)");
    puts(beat_on ? "Runtime: 60 FPS animations all step on one beat (normal-speed ones started between frames wait one frame)"
                 : "Runtime: 60 FPS animation beat left alone (SPARTAN_EOH_ANIM_BEAT=0)");
}

/* 60 FPS: hit stop, the global freeze and slow motion keep their 30 FPS length.
 * ccDuelTimerManager::Update (FUN_003372e0) counts down, by one per call: each player's hit stop
 * (+0x38.., in FUN_00337530), the freeze (+0x60) and the slow-motion length (+0x78). Measured with
 * SPARTAN_EOH_RUSH_LOG (frames in which a character's animation does not move): the same number of
 * game frames in both modes (Jotaro's finisher: 9), so half the time at 60 FPS. Running the whole
 * task at half rate picked requests up a frame late and hits registered twice (see eoh_tasks), so
 * the task still runs every frame and takes new requests at once; only the three countdowns wait
 * for frames where EOH_PARITY is 0:
 *   0x337302  freeze: "no new request" path decrements +0x60 only on those frames;
 *   0x337324  call FUN_00337530: on other frames eoh_hitstop_odd does its request part only;
 *   0x33739f  slow motion: on other frames the countdown and its end check are skipped.
 * r11 is free at all three places. SPARTAN_EOH_HIT_STOP=0 leaves the code alone for one launch. */
static unsigned char *eoh_hitstop_stub; /* for SPARTAN_EOH_DUMP_PATCHES */
static ABI void eoh_hitstop_odd(uint64_t timer) {
    for (int i=0;i<4;++i) {
        int32_t *flag=(int32_t *)(uintptr_t)(timer+0x18+4*i), *request=(int32_t *)(uintptr_t)(timer+0x28+4*i);
        int32_t *left=(int32_t *)(uintptr_t)(timer+0x38+4*i);
        if (*flag) { *flag=0; *left=*request; *request=-1; }
    }
}
static void eoh_hitstop_60fps(unsigned char *image, uint64_t size) {
    enum { FREEZE=0x337302, FREEZE_LOAD=0x337308, FREEZE_DONE=0x337321, STOP_CALL=0x337324, STOPS=0x337530,
           SLOW=0x33739f, SLOW_STORE_LEFT=0x3373a5, SLOW_SKIP=0x3373c5 };
    static const unsigned char freeze[6]={0x83,0x7b,0x58,0x00,0x74,0x16};    /* cmp dword [rbx+0x58],0; je 0x33731e */
    static const unsigned char call[5]={0xe8,0x07,0x02,0x00,0x00};           /* call FUN_00337530 */
    static const unsigned char slow[6]={0x8b,0x43,0x78,0x8d,0x48,0xff};      /* mov eax,[rbx+0x78]; lea ecx,[rax-1] */
    const char *e=getenv("SPARTAN_EOH_HIT_STOP");
    if (e && !strcmp(e,"0")) { puts("Runtime: 60 FPS hit stop, freeze and slow motion left alone (SPARTAN_EOH_HIT_STOP=0)"); return; }
    if (SLOW+6>size || memcmp(image+FREEZE,freeze,6) || memcmp(image+STOP_CALL,call,5) || memcmp(image+SLOW,slow,6)) {
        printf("Runtime: 60 FPS hit stop, freeze and slow motion not adjusted (unexpected code)\n");
        return;
    }
    unsigned char *s=allocate(page_size);
    const uint64_t parity=(uint64_t)(uintptr_t)(image+EOH_PARITY), host=(uint64_t)(uintptr_t)eoh_hitstop_odd;
    uint64_t to;
    unsigned n=0;
#define ABS_JUMP(target) do { to=(uint64_t)(uintptr_t)(image+(target)); s[n++]=0xff; s[n++]=0x25; memset(s+n,0,4); n+=4; memcpy(s+n,&to,8); n+=8; } while (0)
#define PARITY_TEST() do { s[n++]=0x49; s[n++]=0xbb; memcpy(s+n,&parity,8); n+=8; s[n++]=0x41; s[n++]=0x80; s[n++]=0x3b; s[n++]=0x00; } while (0)
    /* freeze, at +0 */
    unsigned char *freeze_stub=s+n;
    memcpy(s+n,freeze,4); n+=4;                                        /* cmp dword [rbx+0x58],0 */
    s[n++]=0x74; s[n++]=0x0e;                                          /* je count */
    ABS_JUMP(FREEZE_LOAD);                                             /* a new request: as before */
    PARITY_TEST();                                                     /* count: movabs r11,&EOH_PARITY; cmp byte [r11],0 */
    s[n++]=0x75; s[n++]=0x03;                                          /* jne done */
    s[n++]=0xff; s[n++]=0x4b; s[n++]=0x60;                             /* dec dword [rbx+0x60] */
    ABS_JUMP(FREEZE_DONE);                                             /* done */
    /* hit stop: called in place of FUN_00337530 */
    n=64;
    unsigned char *stop_stub=s+n;
    PARITY_TEST();
    s[n++]=0x75; s[n++]=0x0e;                                          /* jne odd */
    ABS_JUMP(STOPS);                                                   /* the original, as a tail call */
    s[n++]=0x48; s[n++]=0xb8; memcpy(s+n,&host,8); n+=8;               /* odd: mov rax,eoh_hitstop_odd */
    s[n++]=0xff; s[n++]=0xe0;                                          /* jmp rax */
    /* slow motion */
    n=128;
    unsigned char *slow_stub=s+n;
    memcpy(s+n,slow,3); n+=3;                                          /* mov eax,[rbx+0x78] */
    PARITY_TEST();
    s[n++]=0x74; s[n++]=0x0e;                                          /* je count */
    ABS_JUMP(SLOW_SKIP);                                               /* not this frame */
    memcpy(s+n,slow+3,3); n+=3;                                        /* count: lea ecx,[rax-1] */
    ABS_JUMP(SLOW_STORE_LEFT);
#undef ABS_JUMP
#undef PARITY_TEST
    protect(s,page_size,1|4);
    const int64_t rel=(int64_t)(uintptr_t)stop_stub-(int64_t)(uintptr_t)(image+STOP_CALL+5);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+FREEZE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    int ok=rel>=INT32_MIN && rel<=INT32_MAX;
    if (ok) ok=install_jump(FREEZE,6,freeze_stub) && install_jump(SLOW,6,slow_stub);
    if (ok) { const int32_t r=(int32_t)rel; memcpy(image+STOP_CALL+1,&r,4); }
    protect(page,0x2000,1|4);
    if (!ok) fail("hit stop stub out of jump range");
    eoh_hitstop_stub=s;
    puts("Runtime: 60 FPS hit stop, freeze and slow motion count down on every second frame");
}

/* A jump from guest code to a host function (sysv_abi): movabs rax,fn; jmp rax. The stub sits in
 * low memory so a rel32 jump or call from the eboot reaches it. */
static unsigned char *eoh_host_thunk(unsigned char *s, const void *fn) {
    const uint64_t to=(uint64_t)(uintptr_t)fn;
    s[0]=0x48; s[1]=0xb8; memcpy(s+2,&to,8);                           /* movabs rax,fn */
    s[10]=0xff; s[11]=0xe0;                                            /* jmp rax */
    return s;
}

static void eoh_frame_interval(unsigned char *image, uint64_t size) {
    const char *e=getenv("SPARTAN_EOH_FRAME_INTERVAL");
    const int forced=e && *e;
    const int on=forced ? atoi(e)==1 : spartanportgpu_eoh_60fps()!=0;
    enum { CAVE=0x1e1bb00, SLOW_STORE=0x337376, SLOW_DONE=0x3373c5, HALF=0x1e1bb20, ACTION_STUB=0x1e1bb28,
           ACTION_ADD=0x4f1e4c, ANIM_STEP=0x9716a8, COUNT_UP=0x8de7c0, STATE_INC=0xe611d0,
           INT_ADD=0x4f1e21, MACHINE_INC=0x881a4e,
           CAMERA_STEP=0x31f872, INTRO_WAIT=0x877142, GIMMICK_CALL=0xfe2740 };
    EohPatch p[]={
        {0xca780e,6,{0x8b,0x88,0xd8,0,0,0},{0xb9,1,0,0,0,0x90}}, /* mov ecx,[rax+0xd8] -> mov ecx,1 */
        /* The vsync thread's counter (FUN_00ca77b0, ebx): "if (n >= interval) skip; if (++n == interval) { wake the main
         * loop; n = 0; }". At 30 FPS it can hold 1 when an online room switches the mode back to 60 (eoh_mode_apply):
         * then 1 >= 1 skipped for ever, the main loop never woke and the game froze (rb-run56, 2026-12-08). jae to the
         * wake instead: a counter left at or past the interval wakes the loop once and restarts. A 60 FPS launch never
         * gets there (n is 0 at every check). */
        {0xca7816,2,{0x73,0x1c},{0x73,0x06}},
        /* Title screen idle countdown to the attract video (ccUiTitle +0x78, set by FUN_0084ffe0 to the
         * FPS byte times 20, counted down by one per update at 0x850014): the title updates on every
         * frame at 60 FPS, so the video started after 10 s instead of 20. imul $20 -> imul $40. */
        {0x84fff1,3,{0x6b,0xc0,0x14},{0x6b,0xc0,0x28}},
        {0xcb863a,6,{0x8b,0x80,0xd8,0,0,0},{0xb8,1,0,0,0,0x90}}, /* mov eax,[rax+0xd8] -> mov eax,1 */
        {0xcb866a,6,{0x8b,0x80,0xd8,0,0,0},{0xb8,1,0,0,0,0x90}},
        {0xcb869a,6,{0x8b,0x80,0xd8,0,0,0},{0xb8,1,0,0,0,0x90}},
        /* mov dword [reg+0x128], 1.0 -> 0.5 (the time scale) */
        {0x3372ca,10,{0xc7,0x80,0x28,1,0,0,0,0,0x80,0x3f},{0xc7,0x80,0x28,1,0,0,0,0,0,0x3f}},
        {0x337336,10,{0xc7,0x80,0x28,1,0,0,0,0,0x80,0x3f},{0xc7,0x80,0x28,1,0,0,0,0,0,0x3f}},
        {0x3373b4,10,{0xc7,0x80,0x28,1,0,0,0,0,0x80,0x3f},{0xc7,0x80,0x28,1,0,0,0,0,0,0x3f}},
        {0x8c62ef,10,{0xc7,0x80,0x28,1,0,0,0,0,0x80,0x3f},{0xc7,0x80,0x28,1,0,0,0,0,0,0x3f}},
        {0x925cdd,10,{0xc7,0x83,0x28,1,0,0,0,0,0x80,0x3f},{0xc7,0x83,0x28,1,0,0,0,0,0,0x3f}},
        {0x874d55,11,{0x41,0xc7,0x87,0x28,1,0,0,0,0,0x80,0x3f},{0x41,0xc7,0x87,0x28,1,0,0,0,0,0,0x3f}},
        {0x2d8ffe,11,{0x41,0xc7,0x86,0x28,1,0,0,0,0,0x80,0x3f},{0x41,0xc7,0x86,0x28,1,0,0,0,0,0,0x3f}},
        {0x249f45,11,{0x41,0xc7,0x87,0x28,1,0,0,0,0,0x80,0x3f},{0x41,0xc7,0x87,0x28,1,0,0,0,0,0,0x3f}},
        /* the 1.0 constants of the two "time scale back to normal" checks (vucomiss) */
        {0x15389e8,4,{0,0,0x80,0x3f},{0,0,0,0x3f}},
        {0x15e5cac,4,{0,0,0x80,0x3f},{0,0,0,0x3f}},
        /* The Dramatic Finish signal over the stage spot (ccUiBattleSituationFinish, update FUN_002541d0)
         * steps its pop-in, pulse and fade-in by a fixed amount per update, and it updates on every
         * frame: at 60 FPS the pulse took 516 ms each way instead of 1033 (log 2026-11-29, owner: it
         * "blinks"). Its four step constants (each read only there) are halved: pulse -/+0.005,
         * pop-in -0.3, alpha +0.1. */
        {0x1539544,4,{0x0a,0xd7,0xa3,0xbb},{0x0a,0xd7,0x23,0xbb}},
        {0x1539548,4,{0x0a,0xd7,0xa3,0x3b},{0x0a,0xd7,0x23,0x3b}},
        {0x1539550,4,{0x9a,0x99,0x99,0xbe},{0x9a,0x99,0x19,0xbe}},
        {0x1539564,4,{0xcd,0xcc,0xcc,0x3d},{0xcd,0xcc,0x4c,0x3d}},
        /* stub in the zero padding after the code: halve a positive normal float in eax, store it */
        {CAVE,27,{0},{0x85,0xc0,                    /* test eax,eax */
                      0x74,0x0c,                    /* jz store */
                      0x3d,0,0,0x80,0,              /* cmp eax,0x800000 */
                      0x72,0x05,                    /* jb store (tiny or negative) */
                      0x2d,0,0,0x80,0,              /* sub eax,0x800000: exponent - 1 */
                      0x89,0x81,0x28,1,0,0,         /* store: mov [rcx+0x128],eax */
                      0xe9,0,0,0,0}},               /* jmp SLOW_DONE */
        /* mov [rcx+0x128],eax; jmp SLOW_DONE -> jmp CAVE */
        {SLOW_STORE,8,{0x89,0x81,0x28,1,0,0,0xeb,0x47},{0xe9,0,0,0,0,0x90,0x90,0x90}},
        /* Action frames (intros, Dual Heat Attacks, Dual Combos): the action controller update
         * FUN_004f1df0 adds the character's own speed (vtable +0xb0, not the battle time scale) to
         * the action frame accumulator at +0x4d54 every frame; it adds half of it now. */
        {HALF,4,{0},{0,0,0,0x3f}},
        {ACTION_STUB,21,{0},{0xc5,0xfa,0x59,0x05,0,0,0,0,          /* vmulss xmm0,xmm0,[rip+HALF] */
                             0xc5,0xfa,0x58,0x83,0x54,0x4d,0,0,    /* vaddss xmm0,xmm0,[rbx+0x4d54] */
                             0xe9,0,0,0,0}},                       /* jmp ACTION_ADD+8 */
        {ACTION_ADD,8,{0xc5,0xfa,0x58,0x83,0x54,0x4d,0,0},{0xe9,0,0,0,0,0x90,0x90,0x90}},
        /* UI animations (ccUiAnm update FUN_00971550) advance by a step per call: 3000 / the game's
         * FPS byte (config +0x902, 30) on the fixed clock (+0xd4 != 0), or that times the battle time
         * scale (FUN_00925990) on the time-scaled clock (+0xd4 == 0). At 60 FPS the fixed clock ran
         * twice as fast; the time-scaled one is already right outside half-rate tasks, because the
         * time scale is halved. The step is multiplied by a factor/256 picked by clock and by
         * EOH_INSIDE (a half-rate task, called every second frame, needs twice the step):
         *   fixed: ui_speed/2, inside ui_speed;  time-scaled: ui_speed, inside 2*ui_speed.
         * EOH_UI_COUNTS counts the steps in that order (fixed, fixed inside, time-scaled,
         * time-scaled inside) and EOH_UI_LAST keeps the last raw step, for SPARTAN_WATCH.
         * Measured at boot and title (2026-11-09): only fixed-clock steps of 100, two animations.
         * SPARTAN_EOH_UI_SPEED (default 1: the original pace) speeds these animations up. */
        {EOH_ANIM_STUB,67,{0},{0x89,0x05,0,0,0,0,                  /* mov [rip+LAST],eax */
                               0x31,0xc9,                          /* xor ecx,ecx */
                               0x83,0xbb,0xd4,0,0,0,0,             /* cmp dword [rbx+0xd4],0 */
                               0x75,0x03,                          /* jne fixed */
                               0x83,0xc9,0x02,                     /* or ecx,2: time-scaled clock */
                               0x80,0x3d,0,0,0,0,0,                /* fixed: cmp byte [rip+INSIDE],0 */
                               0x74,0x03,                          /* je outside */
                               0x83,0xc9,0x01,                     /* or ecx,1: inside a half-rate task */
                               0x4c,0x8d,0x1d,0,0,0,0,             /* outside: lea r11,[rip+COUNTS] */
                               0x41,0xff,0x04,0x8b,                /* inc dword [r11+rcx*4] */
                               0x41,0x0f,0xaf,0x44,0x8b,0x10,      /* imul eax,[r11+rcx*4+16] (factor) */
                               0xc1,0xe8,0x08,                     /* shr eax,8 */
                               0x41,0x89,0xc7,                     /* mov r15d,eax */
                               0x48,0x8b,0xbb,0xf0,0,0,0,          /* mov rdi,[rbx+0xf0] */
                               0xe9,0,0,0,0}},                     /* jmp ANIM_STEP+10 */
        {EOH_UI_FACTORS,16,{0},{0}},
        {ANIM_STEP,10,{0x41,0x89,0xc7,0x48,0x8b,0xbb,0xf0,0,0,0},{0xe9,0,0,0,0,0x90,0x90,0x90,0x90,0x90}},
        /* Counters that advance once per frame, now on every second frame (EOH_PARITY == 0), or on
         * every call inside a half-rate task (EOH_INSIDE != 0), which already runs every second
         * frame. The once-per-frame task "LocalCountUp" (0x8de7c0) flips EOH_PARITY. */
        {EOH_COUNT_STUB,14,{0},{0xff,0x87,0xa4,0x26,0,0,           /* inc dword [rdi+0x26a4] */
                                0x80,0x35,0,0,0,0,1,              /* xor byte [rip+PARITY],1 */
                                0xc3}},
        {COUNT_UP,7,{0xff,0x87,0xa4,0x26,0,0,0xc3},{0xe9,0,0,0,0,0x90,0x90}},
        /* State machines (FUN_00e61120, 253 users: demo scenes such as fight intros and Dual Heat
         * Attacks, menus, ...) count the frames spent in a state at +0x5c. */
        {EOH_STATE_STUB,30,{0},{0x80,0x3d,0,0,0,0,0,               /* cmp byte [rip+INSIDE],0 */
                                0x75,0x09,                        /* jne count */
                                0x80,0x3d,0,0,0,0,0,              /* cmp byte [rip+PARITY],0 */
                                0x75,0x03,                        /* jne skip */
                                0xff,0x43,0x5c,                   /* count: inc dword [rbx+0x5c] */
                                0x4c,0x8d,0x73,0x50,              /* skip: lea r14,[rbx+0x50] */
                                0xe9,0,0,0,0}},                   /* jmp STATE_INC+7 */
        {STATE_INC,7,{0xff,0x43,0x5c,0x4c,0x8d,0x73,0x50},{0xe9,0,0,0,0,0x90,0x90}},
        /* The action controller's whole-frame counter (+0x4ce8 += step +0x4cf0, FUN_004f1df0): a
         * fight intro lasts until the intro action 0x11c ends (FUN_00876ff0). */
        {EOH_INT_STUB,29,{0},{0x80,0x3d,0,0,0,0,0,                 /* cmp byte [rip+INSIDE],0 */
                              0x75,0x09,                          /* jne add */
                              0x80,0x3d,0,0,0,0,0,                /* cmp byte [rip+PARITY],0 */
                              0x75,0x06,                          /* jne back */
                              0x03,0x83,0xf0,0x4c,0,0,            /* add: add eax,[rbx+0x4cf0] */
                              0xe9,0,0,0,0}},                     /* back: jmp INT_ADD+6 */
        {INT_ADD,6,{0x03,0x83,0xf0,0x4c,0,0},{0xe9,0,0,0,0,0x90}},
        /* The other state machine (FUN_00881xxx, 98 users, all battle code: characters, team moves,
         * stage objects): its update FUN_00881a40 counts the frames spent in a state at +0x68 when no
         * state change is pending. The Dual Combo cut-in (FUN_004db2c0) lasts its voice line's length
         * in 30 FPS frames (ms * 30 / 1000, at least 10, kept at +0x17c), checked against that count
         * (FUN_004dc510); its exit FUN_004db670 stops the line (FUN_008feb80), so at 60 FPS the line
         * was cut half way. */
        {EOH_MACHINE_STUB,30,{0},{0x85,0xc0,                     /* test eax,eax (state changed?) */
                                  0x75,0x15,                     /* jne back */
                                  0x80,0x3d,0,0,0,0,0,           /* cmp byte [rip+INSIDE],0 */
                                  0x75,0x09,                     /* jne count */
                                  0x80,0x3d,0,0,0,0,0,           /* cmp byte [rip+PARITY],0 */
                                  0x75,0x03,                     /* jne back */
                                  0xff,0x43,0x68,                /* count: inc dword [rbx+0x68] */
                                  0xe9,0,0,0,0}},                /* back: jmp MACHINE_INC+7 */
        /* test eax,eax / jne +3 / inc dword [rbx+0x68] -> jmp EOH_MACHINE_STUB */
        {MACHINE_INC,7,{0x85,0xc0,0x75,0x03,0xff,0x43,0x68},{0xe9,0,0,0,0,0x90,0x90}},
        /* The menu guide character's frame limits: see eoh_ui_steps_60fps. */
        /* Stage flyover camera (ccBattleBeginDemo, FUN_0031f7f0, called by the fight intro and the
         * mass battle intro): advances its clip by 3000/30.0 = 100 per call. Half that per call now,
         * unless it runs inside a half-rate task. */
        {EOH_CAMERA_STUB,23,{0},{0xc5,0xfa,0x2c,0xf0,              /* vcvttss2si esi,xmm0 */
                                 0x80,0x3d,0,0,0,0,0,              /* cmp byte [rip+INSIDE],0 */
                                 0x75,0x02,                        /* jne step */
                                 0xd1,0xee,                        /* shr esi,1 */
                                 0xff,0x50,0x38,                   /* step: call [rax+0x38] */
                                 0xe9,0,0,0,0}},                   /* jmp CAMERA_STEP+7 */
        {CAMERA_STEP,7,{0xc5,0xfa,0x2c,0xf0,0xff,0x50,0x38},{0xe9,0,0,0,0,0x90,0x90}},
        /* The fight intro's fade wait (FUN_00877110: +0x160 frames, counted down per call). */
        {EOH_INTRO_WAIT_STUB,34,{0},{0x8d,0x48,0xff,               /* lea ecx,[rax-1] */
                                     0x80,0x3d,0,0,0,0,0,          /* cmp byte [rip+INSIDE],0 */
                                     0x75,0x0b,                    /* jne store */
                                     0x80,0x3d,0,0,0,0,0,          /* cmp byte [rip+PARITY],0 */
                                     0x74,0x02,                    /* je store */
                                     0x89,0xc1,                    /* mov ecx,eax: not this frame */
                                     0x89,0x8b,0x60,1,0,0,         /* store: mov [rbx+0x160],ecx */
                                     0xe9,0,0,0,0}},               /* jmp INTRO_WAIT+9 */
        {INTRO_WAIT,9,{0x8d,0x48,0xff,0x89,0x8b,0x60,1,0,0},{0xe9,0,0,0,0,0x90,0x90,0x90,0x90}},
        /* Stage hazards (gimmicks): FUN_003459e0 gives every hazard a task "ccGimmick::ccBase::Ctrl"
         * that calls its virtual Ctrl (vtable +0x48, kept as 0x49) through the caller at 0xfe2740,
         * which only the four gimmick tasks use. Ctrl counts frames everywhere (spawn intervals
         * +0x640 FUN_0037a370, the dinosaur's action timer +0x1900 FUN_00371240, animation step
         * 3000/30.0 FUN_003444d0, the healing point's lifetime +0x684 FUN_0037ff90), so it runs on
         * every second game frame (EOH_PARITY == 0) with EOH_INSIDE raised. By parity, not by a
         * per-call counter: the caller runs once per hazard. The collision tasks and Draw (other
         * functions at +0x10) run every frame. */
        {EOH_GIMMICK_STUB,54,{0},{0x48,0x83,0x7f,0x10,0x49,        /* cmp qword [rdi+0x10],0x49 */
                                  0x75,0x24,                       /* jne body (not Ctrl) */
                                  0x80,0x3d,0,0,0,0,0,             /* cmp byte [rip+PARITY],0 */
                                  0x74,0x01,                       /* je run */
                                  0xc3,                            /* ret: skipped this frame */
                                  0xfe,0x05,0,0,0,0,               /* run: inc byte [rip+INSIDE] */
                                  0x48,0x83,0xec,0x08,             /* sub rsp,8 */
                                  0xe8,0x0b,0,0,0,                 /* call body */
                                  0x48,0x83,0xc4,0x08,             /* add rsp,8 */
                                  0xfe,0x0d,0,0,0,0,               /* dec byte [rip+INSIDE] */
                                  0xc3,                            /* ret */
                                  0x55,0x48,0x89,0xe5,0x53,0x50,   /* body: push rbp; mov rbp,rsp; push rbx; push rax */
                                  0xe9,0,0,0,0}},                  /* jmp GIMMICK_CALL+6 */
        /* push rbp; mov rbp,rsp; push rbx; push rax -> jmp EOH_GIMMICK_STUB */
        {GIMMICK_CALL,6,{0x55,0x48,0x89,0xe5,0x53,0x50},{0xe9,0,0,0,0,0x90}},
    };
    const size_t count=sizeof(p)/sizeof(*p);
#define TO(at) eoh_patch_to(p,count,(at))
    eoh_put_rel32(TO(CAVE)+23,CAVE+27,SLOW_DONE);
    eoh_put_rel32(TO(SLOW_STORE)+1,SLOW_STORE+5,CAVE);
    eoh_put_rel32(TO(ACTION_STUB)+4,ACTION_STUB+8,HALF);
    eoh_put_rel32(TO(ACTION_STUB)+17,ACTION_STUB+21,ACTION_ADD+8);
    eoh_put_rel32(TO(ACTION_ADD)+1,ACTION_ADD+5,ACTION_STUB);
    const char *ui=getenv("SPARTAN_EOH_UI_SPEED");
    double ui_speed=ui && *ui ? atof(ui) : 1.0;
    if (!(ui_speed>=0.25 && ui_speed<=4.0)) {
        printf("Runtime: SPARTAN_EOH_UI_SPEED=%s ignored (use 0.25 to 4)\n",ui);
        ui_speed=1.0;
    }
    const int32_t ui_factor[4]={(int32_t)(ui_speed*128+0.5),(int32_t)(ui_speed*256+0.5),
                                (int32_t)(ui_speed*256+0.5),(int32_t)(ui_speed*512+0.5)};
    memcpy(TO(EOH_UI_FACTORS),ui_factor,sizeof(ui_factor));
    eoh_put_rel32(TO(EOH_ANIM_STUB)+2,EOH_ANIM_STUB+6,EOH_UI_LAST);
    eoh_put_rel32(TO(EOH_ANIM_STUB)+22,EOH_ANIM_STUB+27,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_ANIM_STUB)+35,EOH_ANIM_STUB+39,EOH_UI_COUNTS);
    eoh_put_rel32(TO(EOH_ANIM_STUB)+63,EOH_ANIM_STUB+67,ANIM_STEP+10);
    eoh_put_rel32(TO(ANIM_STEP)+1,ANIM_STEP+5,EOH_ANIM_STUB);
    eoh_put_rel32(TO(EOH_COUNT_STUB)+8,EOH_COUNT_STUB+13,EOH_PARITY);
    eoh_put_rel32(TO(COUNT_UP)+1,COUNT_UP+5,EOH_COUNT_STUB);
    eoh_put_rel32(TO(EOH_STATE_STUB)+2,EOH_STATE_STUB+7,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_STATE_STUB)+11,EOH_STATE_STUB+16,EOH_PARITY);
    eoh_put_rel32(TO(EOH_STATE_STUB)+26,EOH_STATE_STUB+30,STATE_INC+7);
    eoh_put_rel32(TO(STATE_INC)+1,STATE_INC+5,EOH_STATE_STUB);
    eoh_put_rel32(TO(EOH_INT_STUB)+2,EOH_INT_STUB+7,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_INT_STUB)+11,EOH_INT_STUB+16,EOH_PARITY);
    eoh_put_rel32(TO(EOH_INT_STUB)+25,EOH_INT_STUB+29,INT_ADD+6);
    eoh_put_rel32(TO(INT_ADD)+1,INT_ADD+5,EOH_INT_STUB);
    /* The step +0x4cf0 is 3000 / 30 * the battle time scale (set every frame at 0x887293), so at
     * 60 FPS it is already 50 and adding it on every frame keeps the 30 FPS pace. Adding it only on
     * every second frame (as this stub did from 2026-11-09, never checked in game) ran every
     * action's whole-frame counter at half speed: the 2026-11-25 audit measured about 1490 per
     * second at 60 FPS against 2980 at 30 for ~80 actions, which made dashes 30% longer (they
     * end on this counter) and cut fight intros short (Narancia's title card). The jne to "back"
     * becomes two nops: the step is added on every call. SPARTAN_EOH_ACTION_COUNT_HALF=1 brings
     * the old every-second-frame add back for comparisons. */
    {
        const char *h=getenv("SPARTAN_EOH_ACTION_COUNT_HALF");
        if (!(h && !strcmp(h,"1"))) { TO(EOH_INT_STUB)[16]=0x90; TO(EOH_INT_STUB)[17]=0x90; }
        else puts("Runtime: TEST: action frame counters advance on every second frame (SPARTAN_EOH_ACTION_COUNT_HALF=1)");
    }
    eoh_put_rel32(TO(EOH_MACHINE_STUB)+6,EOH_MACHINE_STUB+11,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_MACHINE_STUB)+15,EOH_MACHINE_STUB+20,EOH_PARITY);
    eoh_put_rel32(TO(EOH_MACHINE_STUB)+26,EOH_MACHINE_STUB+30,MACHINE_INC+7);
    eoh_put_rel32(TO(MACHINE_INC)+1,MACHINE_INC+5,EOH_MACHINE_STUB);
    eoh_put_rel32(TO(EOH_CAMERA_STUB)+6,EOH_CAMERA_STUB+11,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_CAMERA_STUB)+19,EOH_CAMERA_STUB+23,CAMERA_STEP+7);
    eoh_put_rel32(TO(CAMERA_STEP)+1,CAMERA_STEP+5,EOH_CAMERA_STUB);
    eoh_put_rel32(TO(EOH_INTRO_WAIT_STUB)+5,EOH_INTRO_WAIT_STUB+10,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_INTRO_WAIT_STUB)+14,EOH_INTRO_WAIT_STUB+19,EOH_PARITY);
    eoh_put_rel32(TO(EOH_INTRO_WAIT_STUB)+30,EOH_INTRO_WAIT_STUB+34,INTRO_WAIT+9);
    eoh_put_rel32(TO(INTRO_WAIT)+1,INTRO_WAIT+5,EOH_INTRO_WAIT_STUB);
    eoh_put_rel32(TO(EOH_GIMMICK_STUB)+9,EOH_GIMMICK_STUB+14,EOH_PARITY);
    eoh_put_rel32(TO(EOH_GIMMICK_STUB)+19,EOH_GIMMICK_STUB+23,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_GIMMICK_STUB)+38,EOH_GIMMICK_STUB+42,EOH_INSIDE);
    eoh_put_rel32(TO(EOH_GIMMICK_STUB)+50,EOH_GIMMICK_STUB+54,GIMMICK_CALL+6);
    eoh_put_rel32(TO(GIMMICK_CALL)+1,GIMMICK_CALL+5,EOH_GIMMICK_STUB);
#undef TO
    for (size_t i=0;i<count;++i)
        if (p[i].at+p[i].length>size || memcmp(image+p[i].at,p[i].from,p[i].length)) {
            if (on) printf("Runtime: 60 FPS mode ignored: unexpected code at 0x%" PRIx64 " (not the EU 1.00 eboot?)\n",p[i].at);
            return;
        }
    spartanportgpu_eoh_60fps_status(on,forced);
    if (!on) {
        printf("Runtime: Eyes of Heaven at 30 FPS (%s)\n",forced ? "SPARTAN_EOH_FRAME_INTERVAL" : "menu setting off");
        return;
    }
    /* SPARTAN_EOH_HAZARDS_EVERY_FRAME=1 leaves the gimmick task caller alone for this launch (stage
     * hazards and AI navigation objects then update every frame, twice the original rate), to compare. */
    const char *hazards=getenv("SPARTAN_EOH_HAZARDS_EVERY_FRAME");
    const int hazards_every_frame=hazards && atoi(hazards)==1;
    eoh_mode_watch(size,1,NULL);   /* everything below is the 60 FPS mode: recorded for switching (eoh_mode_apply) */
    for (size_t i=0;i<count;++i) {
        if (hazards_every_frame && p[i].at==GIMMICK_CALL) continue;
        unsigned char *page=(unsigned char *)((uintptr_t)(image+p[i].at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        memcpy(image+p[i].at,p[i].to,p[i].length);
        protect(page,0x2000,1|4);
    }
    /* The cave page holds EOH_PARITY (written every frame) and the half-rate counters. */
    protect((unsigned char *)((uintptr_t)(image+CAVE) & ~(uintptr_t)0xfff),0x1000,1|2|4);
    eoh_60fps_active=1;
    runtime_r2_vblanks=1;   /* the reads above use 1: rollback fights count one refresh per frame too (runtime_r2.c, frame_wait) */
    printf("Runtime: Eyes of Heaven at 60 FPS with the battle time scale halved (%s)\n",forced ? "SPARTAN_EOH_FRAME_INTERVAL=1" : "menu setting");
    printf("Runtime: UI animations at %.2fx the original pace (SPARTAN_EOH_UI_SPEED)\n",ui_speed);
    printf("Runtime: stage hazards update %s\n",hazards_every_frame ? "every frame (SPARTAN_EOH_HAZARDS_EVERY_FRAME)" : "every second frame");
    eoh_half_clock(image);
    eoh_half_rate_tasks(image);
    eoh_task_group_install(image);
    eoh_ui_steps_60fps(image,size);
    eoh_key_repeat_60fps(image,size);
    eoh_combat_60fps(image,size);
    eoh_hitstop_60fps(image,size);
    eoh_repeat_damage_60fps(image,size);
    eoh_team_sequence_60fps(image,size);
    eoh_motion_blur_60fps(image,size);
    eoh_camera_cuts_60fps(image,size);
    eoh_down_time_60fps(image,size);
    eoh_dash_60fps(image,size);
    eoh_intro_hold_60fps(image,size);
    eoh_guard_stiff_60fps(image,size);
    eoh_dual_combo_panels_60fps(image,size);
    eoh_quake_60fps(image,size);
    eoh_dual_combo_states_60fps(image,size);
    eoh_com_think_60fps(image,size);
    eoh_reserve_wait_60fps(image,size);
    eoh_mode_watch(size,0,"launch");
}

/* Writes a jump from image+at to `stub`; the rest of the replaced bytes become nops (the stub
 * replays them). 0 when the stub is out of relative-jump range. */
static int install_jump(uint64_t at, unsigned length, unsigned char *stub) {
    const int64_t delta = (int64_t)(uintptr_t)stub - (int64_t)(uintptr_t)(image + at + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) return 0;
    const int32_t relative = (int32_t)delta;
    image[at] = 0xe9;
    memcpy(image + at + 1, &relative, 4);
    memset(image + at + 5, 0x90, length - 5);
    return 1;
}


/* The engine's frames-per-second byte ([0x22391d8]+0x902, 30, set at boot by FUN_009e1f10 from
 * the boot config; ASBR's 30/60 option calls the same setter with 60) is read by 726 instructions
 * that turn seconds into game frames (eoh_fps_sites.h). Where such a count runs once per frame at
 * 60 FPS it lasts half as long, so those reads are where to look for 60 FPS timing bugs.
 *  - SPARTAN_EOH_FPS_SITES=1 (test): every read marks a byte; once per game frame (pad read) the
 *    marks are counted, and at each scene start and end one "FpsSites:" line lists, for the time
 *    since the last scene event, the game frames and how many of them each read ran on
 *    (tools/eoh-drive/fps_sites_report.py).
 *  - At 60 FPS the reads in eoh_fps60_sites (counts of an update that runs on every frame) see 60:
 *    their stub doubles the loaded byte (lea, flags untouched). SPARTAN_EOH_FPS60_SITES=0 turns
 *    this off for one launch. */
#include "eoh_fps_sites.h"
enum { EOH_FPS_SITES=sizeof(eoh_fps_site_list)/sizeof(*eoh_fps_site_list), EOH_FPS_SLOT=64 };
static const struct { uint32_t at; const char *what; } eoh_fps60_sites[]={
    /* ccSceneAutoSaveCaution (FUN_00863d20): holds the warning until its counter +0x138 (one per
     * scene update, every frame) reaches fps*5: 5567 ms at 30 FPS, 3033 ms at 60 FPS. */
    {0x863d57,"auto-save warning"},
    /* The network sign-in notice (FUN_008658c0, "netsys_first_signin", in ccSceneOnlineDataCheck):
     * the same fps*5 hold with its counter +0x14c; measured 151 updates at 60 FPS (2.5 s). */
    {0x8658eb,"network sign-in notice"},
    /* The 40 s time limit of online character and stage select (+0xe0 bit 1): a ccUiNet timer
     * (FUN_007a0a60 adds one per update, FUN_007a0d30 "time up" compares with the limit) gets
     * fps*40 from FUN_0082d3xx / FUN_00839xxx; its digits show (limit-count)/fps. The select
     * screens update on every frame at 60 FPS, so the limit ran out after 20 s. */
    {0x82d62d,"online select time limit"},{0x839887,"online select time limit"},{0x7a0ab0,"online select time limit"},
    /* Character draw effects (ccPlayerDrawDirector, updated from the per-character update
     * 0x4fc1c8 on every frame): 30 kinds of colour flash / pulse last 10/(60/fps) counts (5 at 30
     * FPS, 167 ms) and three more fps counts (1 s); +1 per update (FUN_01122c10, FUN_01122d30). */
    {0x7ec741,"character flash and pulse effects"},{0x7ec831,"character flash and pulse effects"},
    {0x7ec921,"character flash and pulse effects"},{0x7eca11,"character flash and pulse effects"},
    {0x7ecb01,"character flash and pulse effects"},{0x7ecc01,"character flash and pulse effects"},
    {0x7eccf1,"character flash and pulse effects"},{0x7ecde1,"character flash and pulse effects"},
    {0x7eced1,"character flash and pulse effects"},{0x7ecfcc,"character flash and pulse effects"},
    {0x7ed0c1,"character flash and pulse effects"},{0x7ed1b1,"character flash and pulse effects"},
    {0x7ed2a1,"character flash and pulse effects"},{0x7ed391,"character flash and pulse effects"},
    {0x7ed481,"character flash and pulse effects"},{0x7ed571,"character flash and pulse effects"},
    {0x7ed661,"character flash and pulse effects"},{0x7ed761,"character flash and pulse effects"},
    {0x7ed851,"character flash and pulse effects"},{0x7ed951,"character flash and pulse effects"},
    {0x7eda4c,"character flash and pulse effects"},{0x7edb59,"character flash and pulse effects"},
    {0x7edc69,"character flash and pulse effects"},{0x7edd79,"character flash and pulse effects"},
    {0x7ede89,"character flash and pulse effects"},{0x7edf99,"character flash and pulse effects"},
    {0x7ee0a9,"character flash and pulse effects"},{0x7ee1b9,"character flash and pulse effects"},
    {0x7ee2c9,"character flash and pulse effects"},{0x7ee3e7,"character flash and pulse effects"},
    {0x11230b8,"character flash and pulse effects"},{0x1123187,"character flash and pulse effects"},
    {0x1123254,"character flash and pulse effects"},
    /* A fight HUD element next to ccUiBattleOtherPlayerInfo (FUN_005aa990, every frame while it has
     * entries) steps to its next of 49 states when +0x370 (minus 1/fps per update) runs out: once
     * a second at 30 FPS, twice a second at 60. */
    {0x5aaa97,"fight HUD state cycle"},
};
/* SPARTAN_EOH_DEMO_SMOOTH=1 (test, see eoh_demo_smooth_install): reads that see 60 only while a
 * story cutscene runs (EOH_DEMO_NOW). An effect's speed +0x1a8 is +0x1a4 / fps when it is made
 * (FUN_00ae04xx); its update FUN_00ae2290 runs on every frame and moves its time +0x60 and its
 * animation by +0x1a8 * +0x1ac (+0x1ac = the scene's effect speed, [FUN_00a3f190()]+0xf0, 30.0 in
 * cutscenes from 0x5cda8b). In fights that product is 0.5 at 60 FPS; in cutscenes it stayed 1, so
 * effects played at double speed (measured 2026-12-02, same 104 s cutscene: 4014 effect updates at
 * 60 FPS against 3787 at 30, each effect living the same number of updates). */
static const struct { uint32_t at; const char *what; } eoh_fps60_demo_sites[]={
    {0xae0574,"cutscene effect speed"},
};
/* Reads that see 60 only while story exploration runs (EOH_FX_NOW: ccSceneAdvFreeWalk, no fight and
 * no cutscene in it). Measured 2026-12-16 (owner runs 20261216-050743-60fps / -054756-30fps): in
 * exploration the effect code runs on EVERY frame (0xae0574 and 0xae2541 on 94 of 94 frames at 60
 * FPS, 3827 of 3827 at 30), while in fights it runs on about every second frame (1276 and 979 of
 * 2402 frames), which is why fight effects already have the right speed. The scene effect speed
 * [FUN_00a3f190()]+0xf0 (0x2279a40) is 1.0 in both (explore-test base60, stage-test fxfight). So in
 * exploration the purple circles, sparkles and light pillars ran twice as fast. 0xae0574: an effect's
 * speed +0x1a8 = +0x1a4 / fps when it is made; the update moves the effect's time by +0x1a8 * +0x1ac
 * and sets it as the rate (+0x48) of a model effect's animation player, whose Advance (FUN_009e9690)
 * moves by steps * rate. So this one read halves both: checked in explore-test fix60b (exploration,
 * caller=ae2551 steps=100 rate=0.5, as in cutscenes; it was rate=1 before). The animation step itself
 * (3000 / fps at 0xae2541) must stay at 30: doubling it too gave steps=50 rate=0.5, half speed. */
static const struct { uint32_t at; const char *what; } eoh_fps60_explore_sites[]={
    {0xae0574,"exploration effect speed"},
    /* Particle emitters (FUN_00a39d20) emit rate / fps particles per update (fps read 0xa3a09f) and run on
     * every frame in exploration: owner runs 20261216-054756-30fps 3908 updates in 131 s (30/s), -062902-60fps
     * 3829 in 64 s (60/s). With the effect speed above fixed, each particle lives its full time, so twice
     * as many glowed on top of each other: purple circles and light rifts too bright (owner screenshots
     * 063006 / 063046). The same cause as the cutscene Stand aura (eoh_smooth_emit). Cutscenes keep that
     * fix; this read is for exploration only. */
    {0xa3a09f,"exploration particle emission"},
};
/* Smooth story cutscenes: on at 60 FPS. SPARTAN_EOH_DEMO_SMOOTH=0 turns them off, "pose" keeps only
 * the in-between poses, "effects" only the effect speed. Returns a mask: 1 poses, 2 effects. */
static int eoh_demo_smooth_wanted(void) { return eoh_60fps_active && eoh_ui_gate_on ? 2 : 0; }
static int eoh_fps_profile;                  /* SPARTAN_EOH_FPS_SITES=1 */
static volatile unsigned char *eoh_fps_hit;  /* one byte per site, set by its stub */
/* With the profiler, these sites also count every call ("FpsCalls:" next to each FpsSites line): FpsSites only
 * says on how many frames a read ran, not how often, so it cannot show particles made twice as often per
 * frame. All four are in functions that call others (no red zone), so the counter's pushfq is safe there. */
static const uint32_t eoh_fps_count_sites[]={0xae0574 /* particle made */,0xa3a09f /* nud emitter update */,
                                             0xa1abd5 /* effect manager */,0xae2541 /* model effect animation */};
#define EOH_FPS_COUNTS (sizeof(eoh_fps_count_sites)/sizeof(*eoh_fps_count_sites))
static volatile uint32_t *eoh_fps_calls;
static uint32_t eoh_fps_frames[EOH_FPS_SITES];
static uint32_t eoh_fps_interval_frames;
static long long eoh_fps_interval_us;
static char eoh_fps_label[72]="start";
static long long eoh_scene_us(void);
static void eoh_pad_frame(uint32_t buttons);
/* Reads still under suspicion (C:\eoh-pc\work\dha-re\fps_candidates.txt): with the profiler on,
 * each stretch of frames in which one of them runs gets a "FpsRun:" line when it ends (no read for
 * 8 frames): its real length, its length in frames and how many of those frames had a read. A
 * read on every frame means its update runs at 60 Hz; on every second frame, at 30 Hz. factor=
 * is the fight value the Kakyoin and Bites the Dust timers multiply by
 * (*(*(*(0x2094a60)+0x28)+0x20)+0x810), 0 outside fights. */
static const struct { uint32_t at; const char *what; } eoh_fps_runs[]={
    {0x143c5d,"Kakyoin special (Tear Off)"},{0x17ba1d,"Bites the Dust"},
    {0x23595b,"Mariah magnet"},{0x236bc1,"Mariah magnet"},
    {0x8a90b,"pit fall camera"},{0x8aa7b,"pit fall camera"},
    {0x20046b,"snipe"},{0x2015d2,"snipe"},{0x376c1d,"fight timer 376c1d"},
    {0xa3a09f,"particle emission"},{0xae0574,"particle update"},{0xae2541,"particle animation"},
};
#define EOH_FPS_RUNS (sizeof(eoh_fps_runs)/sizeof(*eoh_fps_runs))
static struct { int site; uint32_t first, last, hits; long long us; } eoh_fps_run[EOH_FPS_RUNS];
static uint32_t eoh_fps_frame_no;
static long long eoh_scene_us(void);
static float eoh_fps_run_factor(void) {
    const uint64_t *a=(const uint64_t *)(image+0x2094a60);
    if (!*a) return 0;
    const uint64_t b=*(const uint64_t *)(uintptr_t)(*a+0x28);
    if (!b) return 0;
    const uint64_t c=*(const uint64_t *)(uintptr_t)(b+0x20);
    if (!c) return 0;
    float f;
    memcpy(&f,(const void *)(uintptr_t)(c+0x810),4);
    return f;
}
static void eoh_fps_run_end(unsigned r) {
    printf("FpsRun: %x %s at=%lld ms=%.0f frames=%u hits=%u factor=%.3f\n",eoh_fps_runs[r].at,eoh_fps_runs[r].what,
           eoh_fps_run[r].us/1000,(eoh_scene_us()-eoh_fps_run[r].us)/1000.0,eoh_fps_run[r].last-eoh_fps_run[r].first+1,
           eoh_fps_run[r].hits,(double)eoh_fps_run_factor());
    fflush(stdout);
    eoh_fps_run[r].hits=0;
}
static void eoh_fps_sites_frame(void) {
    if (!eoh_fps_profile) return;
    ++eoh_fps_interval_frames;
    ++eoh_fps_frame_no;
    for (unsigned r=0;r<EOH_FPS_RUNS;++r) {
        const int i=eoh_fps_run[r].site;
        if (i<0) continue;
        if (eoh_fps_hit[i]) {
            if (eoh_fps_run[r].hits && eoh_fps_frame_no-eoh_fps_run[r].last>8) eoh_fps_run_end(r);
            if (!eoh_fps_run[r].hits) { eoh_fps_run[r].first=eoh_fps_frame_no; eoh_fps_run[r].us=eoh_scene_us(); }
            eoh_fps_run[r].last=eoh_fps_frame_no;
            ++eoh_fps_run[r].hits;
        } else if (eoh_fps_run[r].hits && eoh_fps_frame_no-eoh_fps_run[r].last>8) eoh_fps_run_end(r);
    }
    for (unsigned i=0;i<EOH_FPS_SITES;++i)
        if (eoh_fps_hit[i]) { eoh_fps_hit[i]=0; ++eoh_fps_frames[i]; }
}
static void eoh_fps_sites_dump(char sign, const char *next) {
    if (!eoh_fps_profile) return;
    const long long us=eoh_scene_us();
    printf("FpsSites: %lld ms=%.0f frames=%u in=%s",us/1000,(us-eoh_fps_interval_us)/1000.0,eoh_fps_interval_frames,eoh_fps_label);
    for (unsigned i=0;i<EOH_FPS_SITES;++i)
        if (eoh_fps_frames[i]) { printf(" %x=%u",eoh_fps_site_list[i],eoh_fps_frames[i]); eoh_fps_frames[i]=0; }
    putchar('\n');
    if (eoh_fps_calls) {
        printf("FpsCalls: %lld ms=%.0f in=%s",us/1000,(us-eoh_fps_interval_us)/1000.0,eoh_fps_label);
        for (unsigned c=0;c<EOH_FPS_COUNTS;++c) { printf(" %x=%u",eoh_fps_count_sites[c],eoh_fps_calls[c]); eoh_fps_calls[c]=0; }
        putchar('\n');
    }
    fflush(stdout);
    eoh_fps_interval_frames=0;
    eoh_fps_interval_us=us;
    snprintf(eoh_fps_label,sizeof(eoh_fps_label),"%c%s",sign,next && *next ? next : "?");
}
/* Story exploration at 60 FPS: one caller moves the clocks of 7 animated objects (FUN_002a0110 -> FUN_007ba920 at
 * 0x2a01c0; FUN_009e9690: frame += steps * rate) by a fixed 3000 / 30.0 = 100, one 30 FPS frame, on every frame, without
 * reading the frame rate. The particle emitters of the purple circles use such a clock as their timeline, so at 60 FPS
 * they made their bursts twice as often and the glow was too bright (measured 2026-12-16, explore-test n30 / n60: 187
 * against 376 bursts, 42.8 against 57.7 particles alive; D:/EoH recomp/exploration-60fps-2026-12-16-fix.md). During
 * exploration (as EOH_FX_NOW: no fight, no cutscene) these clocks take half a step at 60 FPS (test h2a: 192 bursts, 42.3
 * particles alive). The other fixed-step callers are left alone: 0x344548 already runs on every second frame, and
 * halving all of them removed effects (test h60). */
static int eoh_explore_now(void) { return eoh_explore_scene && !eoh_battle_now && !image[EOH_DEMO_NOW]; }
static ABI uint64_t eoh_explore_step(uint64_t object, int32_t step) {
    if (step==100 && eoh_explore_now()) step=50;
    return ((ABI uint64_t (*)(uint64_t,int32_t))(uintptr_t)(image+0x7ba920))(object,step);
}
static void eoh_explore_step_install(uint64_t size) {
    static const unsigned char call[5]={0xe8,0x5b,0xa7,0x51,0x00};   /* call FUN_007ba920 */
    enum { SITE=0x2a01c0 };
    if (SITE+5>size || memcmp(image+SITE,call,5)) {
        puts("Runtime: 60 FPS exploration animation steps unavailable (unexpected code at 0x2a01c0)");
        return;
    }
    unsigned char *s=allocate(page_size);
    eoh_host_thunk(s,(const void *)eoh_explore_step);
    protect(s,page_size,1|4);
    const int64_t delta=(int64_t)(uintptr_t)s-(int64_t)(uintptr_t)(image+SITE+5);
    if (delta<INT32_MIN || delta>INT32_MAX) fail("exploration animation step out of call range");
    const int32_t relative=(int32_t)delta;
    unsigned char *page=(unsigned char *)((uintptr_t)(image+SITE) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    memcpy(image+SITE+1,&relative,4);
    protect(page,0x2000,1|4);
    puts("Runtime: 60 FPS effects: animation clocks at 2a01c0 take half steps during story exploration");
}
/* Story exploration camera at 60 FPS (Ghidra 2026-12-16, D:/EoH recomp/exploration-60fps-2026-12-16-fix.md): the free
 * camera's stick handler (ccCameraOperatorDuelFree, vtable 0x1ea7400 slot 0x80, FUN_007e0910) turns the camera by
 * stick * 3.0 degrees up and down (float 0x15e2498, read at 0x7e099c and 0x7e0a6d; +0x208, kept in -17..60) and stick *
 * 5.0 sideways (float 0x15e249c, read at 0x7e09f1 and 0x7e0ae0; +0x20c, wraps at 180) on every update, without reading the frame rate, so at 60 FPS it turned twice as fast
 * (measured: explore-test c30 / c60). Those four multiplies read two floats of ours instead, set on every call of the
 * handler: the game's 3.0 and 5.0, or half of them during exploration at 60 FPS (as eoh_explore_now: no fight, no
 * cutscene). Only this handler reads those floats (Ghidra xrefs).
 * At any frame rate the hook also tells the mouse camera (runtime_pad.c) that this player's own free camera is running
 * and how far it turns; +0x274 is the player the camera belongs to. That changes nothing in the fight. Test:
 * SPARTAN_EOH_CAM_LOG=1 prints every update of the angles. */
typedef ABI void (*EohCamStick)(uint64_t self, uint64_t pad);
static EohCamStick eoh_cam_stick_original;
static volatile float *eoh_cam_turn;   /* [0] up and down, [1] sideways */
static int eoh_cam_half;               /* 60 FPS: half the turn per update during exploration */
/* The player this PC controls: the network object's own number (+0x40) in an online fight (+0x68), else the first. */
static int eoh_own_player(void) {
    const uint64_t sync=*(const uint64_t *)(image+0x20b0c88);   /* NET_SYNC */
    if (!sync || !*(const int32_t *)(uintptr_t)(sync+0x68)) return 0;
    return *(const int8_t *)(uintptr_t)(sync+0x40);
}
static ABI void eoh_cam_stick(uint64_t self, uint64_t pad) {
    static int log=-1;
    const float k=eoh_cam_half && eoh_explore_now() ? 0.5f : 1.0f;
    eoh_cam_turn[0]=3.0f*k; eoh_cam_turn[1]=5.0f*k;
    const int player=*(const int32_t *)(uintptr_t)(self+0x274), own=eoh_own_player();
    /* Not in a replayed frame: the fight may have been in the free camera then and be locked on now. */
    if (player==own && !runtime_r2_hidden()) runtime_pad_camera(5.0f*k,3.0f*k);
    eoh_cam_stick_original(self,pad);
    if (log<0) { const char *e=getenv("SPARTAN_EOH_CAM_LOG"); log=e && !strcmp(e,"1"); }
    if (log) printf("CamStick: player %d own %d side %.3f up %.3f\n",player,own,
                    *(const float *)(uintptr_t)(self+0x20c),*(const float *)(uintptr_t)(self+0x208));
}
static void eoh_explore_camera_install(uint64_t size) {
    enum { HANDLER=0x7e0910, PITCH_K=0x15e2498, YAW_K=0x15e249c };
    static const unsigned char head[6]={0x55,0x48,0x89,0xe5,0x41,0x57};   /* push rbp; mov rbp,rsp; push r15 */
    static const unsigned char mul[4]={0xc5,0xfa,0x59,0x05};              /* vmulss xmm0,xmm0,[rip+disp32] */
    static const struct { uint32_t at, k; } sites[4]={{0x7e099c,PITCH_K},{0x7e09f1,YAW_K},{0x7e0a6d,PITCH_K},{0x7e0ae0,YAW_K}};
    float yaw, pitch;
    if (YAW_K+4>size || memcmp(image+HANDLER,head,6)) { puts("Runtime: 60 FPS exploration camera turn unavailable (unexpected code)"); return; }
    memcpy(&yaw,image+YAW_K,4); memcpy(&pitch,image+PITCH_K,4);
    if (pitch!=3.0f || yaw!=5.0f) { puts("Runtime: 60 FPS exploration camera turn unavailable (unexpected turn speeds)"); return; }
    for (unsigned i=0;i<4;++i) {
        int32_t disp; memcpy(&disp,image+sites[i].at+4,4);
        if (memcmp(image+sites[i].at,mul,4) || (int64_t)sites[i].at+8+disp!=(int64_t)sites[i].k) {
            printf("Runtime: 60 FPS exploration camera turn unavailable (unexpected code at %x)\n",sites[i].at);
            return;
        }
    }
    eoh_cam_turn=(volatile float *)allocate(page_size);   /* low memory, read and write: the multiplies reach it */
    eoh_cam_turn[0]=3.0f; eoh_cam_turn[1]=5.0f;
    unsigned char *s=allocate(page_size);
    const uint64_t back=(uint64_t)(uintptr_t)(image+HANDLER+6);
    unsigned k=0;
    memcpy(s+k,head,6); k+=6;                                                     /* trampoline: the moved prologue */
    s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;  /* jmp [rip+0] */
    eoh_cam_stick_original=(EohCamStick)(uintptr_t)s;
    unsigned char *entry=s+64;
    eoh_host_thunk(entry,(const void *)eoh_cam_stick);
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+0x7e0000) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    for (unsigned i=0;i<4;++i) {
        const int64_t d=(int64_t)(uintptr_t)(eoh_cam_turn+(sites[i].k==YAW_K))-(int64_t)(uintptr_t)(image+sites[i].at+8);
        if (d<INT32_MIN || d>INT32_MAX) fail("exploration camera turn out of reach");
        const int32_t disp=(int32_t)d;
        memcpy(image+sites[i].at+4,&disp,4);
    }
    const int ok=install_jump(HANDLER,6,entry);
    protect(page,0x2000,1|4);
    if (!ok) fail("exploration camera stub out of jump range");
    if (eoh_cam_half) puts("Runtime: 60 FPS exploration camera: right-stick turn at half speed per frame during story exploration");
}
static void eoh_fps_sites_install(uint64_t size) {
    const char *e=getenv("SPARTAN_EOH_FPS_SITES");
    eoh_fps_profile=e && !strcmp(e,"1");
    const char *d=getenv("SPARTAN_EOH_FPS60_SITES");
    const int doubles=eoh_60fps_active && !(d && !strcmp(d,"0"));
    eoh_cam_half=doubles;
    eoh_explore_camera_install(size);   /* at 30 FPS too: the mouse camera needs it */
    if (!eoh_fps_profile && !doubles) {
        if (eoh_60fps_active) puts("Runtime: 60 FPS seconds-to-frames reads left at 30 (SPARTAN_EOH_FPS60_SITES=0)");
        return;
    }
    if (doubles) eoh_explore_step_install(size);
    const size_t code=round_page((size_t)EOH_FPS_SITES*EOH_FPS_SLOT);
    unsigned char *s=allocate(code+page_size);
    eoh_fps_hit=s+code;
    eoh_fps_calls=(volatile uint32_t *)(s+code+2048);   /* after the hit bytes, same page */
    unsigned watched=0, doubled=0, skipped=0;
    for (unsigned i=0;i<EOH_FPS_SITES;++i) {
        const uint64_t at=eoh_fps_site_list[i];
        /* 1: always doubled, 2: doubled while a story cutscene runs (EOH_DEMO_NOW), 3: while exploration
         * runs (EOH_FX_NOW), 4: while either runs */
        int twice=0;
        for (size_t j=0;doubles && j<sizeof(eoh_fps60_sites)/sizeof(*eoh_fps60_sites);++j)
            if (eoh_fps60_sites[j].at==at) twice=1;
        for (size_t j=0;doubles && (eoh_demo_smooth_wanted()&2) && j<sizeof(eoh_fps60_demo_sites)/sizeof(*eoh_fps60_demo_sites);++j)
            if (eoh_fps60_demo_sites[j].at==at) twice=2;
        for (size_t j=0;doubles && twice!=1 && j<sizeof(eoh_fps60_explore_sites)/sizeof(*eoh_fps60_explore_sites);++j)
            if (eoh_fps60_explore_sites[j].at==at) twice=twice==2 ? 4 : 3;
        if (!eoh_fps_profile && !twice) continue;
        /* movzx r32,byte [reg+0x902]: 0f b6 modrm 02 09 00 00, or with a REX prefix (r8-r15) */
        const unsigned char *b=image+at;
        const unsigned rex=(at+8<=size && b[0]>=0x40 && b[0]<=0x4f) ? b[0] : 0, len=rex ? 8 : 7;
        const unsigned char *op=b+(rex ? 1 : 0);
        if (at+len>size || op[0]!=0x0f || op[1]!=0xb6 || (op[2]>>6)!=2 || (op[2]&7)==4 ||
            op[3]!=0x02 || op[4]!=0x09 || op[5] || op[6]) { ++skipped; continue; }
        const unsigned reg=((op[2]>>3)&7) | ((rex&4) ? 8 : 0);
        unsigned char *t=s+(size_t)i*EOH_FPS_SLOT;
        unsigned k=0;
        if (eoh_fps_profile) {
            const int64_t rel=(int64_t)(uintptr_t)(eoh_fps_hit+i)-(int64_t)(uintptr_t)(t+7);
            if (rel<INT32_MIN || rel>INT32_MAX) fail("frame-rate read marks out of range");
            const int32_t r32=(int32_t)rel;
            t[k++]=0xc6; t[k++]=0x05; memcpy(t+k,&r32,4); k+=4; t[k++]=1;  /* mov byte [rip+mark],1 */
            for (unsigned c=0;c<EOH_FPS_COUNTS;++c) if (eoh_fps_count_sites[c]==at) {
                t[k++]=0x9c;                                                   /* pushfq */
                const int64_t crel=(int64_t)(uintptr_t)(eoh_fps_calls+c)-(int64_t)(uintptr_t)(t+k+6);
                if (crel<INT32_MIN || crel>INT32_MAX) fail("frame-rate call counter out of range");
                const int32_t c32=(int32_t)crel;
                t[k++]=0xff; t[k++]=0x05; memcpy(t+k,&c32,4); k+=4;            /* inc dword [rip+count] */
                t[k++]=0x9d;                                                   /* popfq */
            }
        }
        memcpy(t+k,b,len); k+=len;                                         /* the read, unchanged */
        unsigned skip_at=0;
        if (twice>=2 && reg!=4) {
            /* pushfq; cmp byte [rip+EOH_DEMO_NOW],0; (4: jne to the lea; cmp byte [rip+EOH_FX_NOW],0;)
             * je over the lea; lea; popfq. 3 tests EOH_FX_NOW only. */
            unsigned either_at=0;
            t[k++]=0x9c;
            for (int flag=0;flag<2;++flag) {
                if (flag==0 ? twice==3 : twice==2) continue;
                const int64_t rel=(int64_t)(uintptr_t)(image+(flag ? EOH_FX_NOW : EOH_DEMO_NOW))-(int64_t)(uintptr_t)(t+k+7);
                if (rel<INT32_MIN || rel>INT32_MAX) fail("cutscene frame-rate read out of range");
                const int32_t r32=(int32_t)rel;
                t[k++]=0x80; t[k++]=0x3d; memcpy(t+k,&r32,4); k+=4; t[k++]=0;
                if (flag==0 && twice==4) { t[k++]=0x75; either_at=k++; }
            }
            t[k++]=0x74; skip_at=k++;
            if (either_at) t[either_at]=(unsigned char)(k-either_at-1);   /* jne lands on the lea */
            if (twice>=3 && !eoh_fx_used) {   /* the scene hooks write EOH_FX_NOW: keep its code cave page writable */
                protect((unsigned char *)((uintptr_t)(image+EOH_FX_NOW) & ~(uintptr_t)0xfff),0x1000,1|2|4);
                eoh_fx_used=1;
            }
        }
        if (twice && reg!=4) {                                             /* lea reg32,[reg+reg] */
            if (reg>=8) t[k++]=0x47;
            t[k++]=0x8d; t[k++]=(unsigned char)(0x44|((reg&7)<<3)); t[k++]=(unsigned char)(((reg&7)<<3)|(reg&7)); t[k++]=0;
            if (twice==1) ++doubled;
        }
        if (skip_at) {
            t[skip_at]=(unsigned char)(k-skip_at-1);                       /* je lands on the popfq */
            t[k++]=0x9d;
            printf("Runtime: 60 FPS %s: %x counts 60 frames a second during %s\n",twice==2 ? "cutscenes" : "effects",(unsigned)at,
                   twice==2 ? "story cutscenes" : twice==3 ? "story exploration" : "story cutscenes and exploration");
        }
        if (k+14>EOH_FPS_SLOT) fail("frame-rate read stub too long");    /* + the jmp back (6 + 8 bytes) */
        const uint64_t back=(uint64_t)(uintptr_t)(image+at+len);
        t[k++]=0xff; t[k++]=0x25; memset(t+k,0,4); k+=4; memcpy(t+k,&back,8);   /* jmp [rip+0] */
        unsigned char *page=(unsigned char *)((uintptr_t)(image+at) & ~(uintptr_t)0xfff);
        protect(page,0x2000,1|2|4);
        const int ok=install_jump(at,len,t);
        protect(page,0x2000,1|4);
        if (!ok) fail("frame-rate read stub out of jump range");
        ++watched;
    }
    protect(s,code,1|4);
    if (eoh_fps_profile) {
        runtime_pad_trace_hook=eoh_pad_frame;
        eoh_fps_interval_us=eoh_scene_us();
        for (unsigned r=0;r<EOH_FPS_RUNS;++r) {
            eoh_fps_run[r].site=-1;
            for (unsigned i=0;i<EOH_FPS_SITES;++i) if (eoh_fps_site_list[i]==eoh_fps_runs[r].at) eoh_fps_run[r].site=(int)i;
        }
        printf("Runtime: TEST: %u of %u frame-rate reads watched, %u skipped (SPARTAN_EOH_FPS_SITES)\n",watched,(unsigned)EOH_FPS_SITES,skipped);
    }
    for (size_t j=0;doubles && j<sizeof(eoh_fps60_sites)/sizeof(*eoh_fps60_sites);++j)
        if (!j || strcmp(eoh_fps60_sites[j].what,eoh_fps60_sites[j-1].what))
            printf("Runtime: 60 FPS: %s counts 60 frames a second\n",eoh_fps60_sites[j].what);
    if (doubles && doubled!=sizeof(eoh_fps60_sites)/sizeof(*eoh_fps60_sites))
        printf("Runtime: 60 FPS: only %u of %u seconds-to-frames reads adjusted (unexpected code)\n",doubled,(unsigned)(sizeof(eoh_fps60_sites)/sizeof(*eoh_fps60_sites)));
}


static void eoh_demo_cam_note(uint64_t camera, int cut, float move) { (void)camera; (void)cut; (void)move; }
/* Scenes: shortened from the original eoh_scene_begin / eoh_scene_end. */
static struct { uint64_t scene; long long us; unsigned long long frames; char name[64]; } eoh_scenes[64];
static int eoh_scene_print;          /* SPARTAN_EOH_SCENE_LOG=1 */
static uint64_t eoh_battle_scene[2]; /* the running ccSceneBattleBegin / ccSceneBattleMain */
static uint64_t eoh_demo_scene;      /* the running story cutscene */
static void eoh_scene_flags(void) {
    if (!eoh_60fps_active) return;
    image[EOH_DEMO_NOW]=eoh_demo_scene!=0;
    if (eoh_fx_used) image[EOH_FX_NOW]=eoh_explore_scene && !eoh_battle_now && !eoh_demo_scene;
}
static ABI void eoh_scene_begin(uint64_t scene, uint64_t name) {
    const long long us=eoh_scene_us();
    int slot=0;
    for (int i=0;i<64;++i) {
        if (!eoh_scenes[i].scene || eoh_scenes[i].scene==scene) { slot=i; break; }
        if (eoh_scenes[i].us<eoh_scenes[slot].us) slot=i;
    }
    eoh_scenes[slot].scene=scene;
    eoh_scenes[slot].us=us;
    eoh_scenes[slot].frames=jojo60_frames();
    eoh_scenes[slot].name[0]=0;
    if (name) snprintf(eoh_scenes[slot].name,sizeof(eoh_scenes[slot].name),"%s",(const char *)(uintptr_t)name);
    for (char *c=eoh_scenes[slot].name;*c;++c) if (*c<' ' || *c>'~') { *c=0; break; }
    const char *n=eoh_scenes[slot].name;
    if (!strcmp(n,"ccSceneBattleMain") || !strcmp(n,"ccSceneBattleBegin")) {
        eoh_battle_scene[!eoh_battle_scene[0] ? 0 : 1]=scene; eoh_battle_now=1;
    }
    if (!strcmp(n,"ccSceneAdvFreeWalk")) eoh_explore_scene=scene;
    if (!strcmp(n,"ccSceneDemo")) eoh_demo_scene=scene;
    eoh_scene_flags();
    if (eoh_scene_print) printf("Scene+: %lld %s\n",us/1000,n[0] ? n : "?");
}
static ABI void eoh_scene_end(uint64_t scene) {
    const long long us=eoh_scene_us();
    for (int i=0;i<64;++i) {
        if (eoh_scenes[i].scene!=scene) continue;
        for (int b=0;b<2;++b) if (scene==eoh_battle_scene[b]) eoh_battle_scene[b]=0;
        eoh_battle_now=eoh_battle_scene[0] || eoh_battle_scene[1];
        if (scene==eoh_explore_scene) eoh_explore_scene=0;
        if (scene==eoh_demo_scene) eoh_demo_scene=0;
        eoh_scene_flags();
        if (eoh_scene_print) printf("Scene-: %lld %s ms=%.0f frames=%llu\n",us/1000,eoh_scenes[i].name[0] ? eoh_scenes[i].name : "?",
                                    (us-eoh_scenes[i].us)/1000.0,jojo60_frames()-eoh_scenes[i].frames);
        eoh_scenes[i].scene=0;
        return;
    }
}
static void eoh_scene_log_install(uint64_t size) {
    const char *e=getenv("SPARTAN_EOH_SCENE_LOG");
    eoh_scene_print=e && !strcmp(e,"1");
    if (!eoh_scene_print && !eoh_ui_gate_on) return;
    enum { BEGIN=0x96b6b0, END=0x96b580 };
    static const unsigned char begin_entry[7]={0x55,0x48,0x89,0xe5,0x41,0x56,0x53};   /* push rbp; mov rbp,rsp; push r14; push rbx */
    static const unsigned char end_entry[6]={0x55,0x48,0x89,0xe5,0x41,0x57};          /* push rbp; mov rbp,rsp; push r15 */
    if (BEGIN+7>size || END+6>size || memcmp(image+BEGIN,begin_entry,7) || memcmp(image+END,end_entry,6)) {
        puts("Runtime: scene log unavailable (unexpected code)");
        eoh_battle_now=1; /* no fight detection: the pad gate keeps everything on every frame */
        return;
    }
    eoh_scene_us();
    unsigned char *s=allocate(page_size);
    unsigned k=0;
    /* begin: rdi the scene, rsi the name; rsp is 16-byte aligned after two pushes and sub 8. */
    {
        const uint64_t host=(uint64_t)(uintptr_t)eoh_scene_begin, back=(uint64_t)(uintptr_t)(image+BEGIN+7);
        s[k++]=0x57; s[k++]=0x56;                                      /* push rdi; push rsi */
        s[k++]=0x48; s[k++]=0x83; s[k++]=0xec; s[k++]=0x08;            /* sub rsp,8 */
        s[k++]=0x48; s[k++]=0xb8; memcpy(s+k,&host,8); k+=8;           /* mov rax,host */
        s[k++]=0xff; s[k++]=0xd0;                                      /* call rax */
        s[k++]=0x48; s[k++]=0x83; s[k++]=0xc4; s[k++]=0x08;            /* add rsp,8 */
        s[k++]=0x5e; s[k++]=0x5f;                                      /* pop rsi; pop rdi */
        memcpy(s+k,begin_entry,7); k+=7;
        s[k++]=0xff; s[k++]=0x25; memset(s+k,0,4); k+=4; memcpy(s+k,&back,8); k+=8;   /* jmp [rip+0] */
    }
    unsigned char *e2=s+128;
    k=0;
    {
        const uint64_t host=(uint64_t)(uintptr_t)eoh_scene_end, back=(uint64_t)(uintptr_t)(image+END+6);
        e2[k++]=0x57;                                                  /* push rdi (16-byte aligned) */
        e2[k++]=0x48; e2[k++]=0xb8; memcpy(e2+k,&host,8); k+=8;        /* mov rax,host */
        e2[k++]=0xff; e2[k++]=0xd0;                                    /* call rax */
        e2[k++]=0x5f;                                                  /* pop rdi */
        memcpy(e2+k,end_entry,6); k+=6;
        e2[k++]=0xff; e2[k++]=0x25; memset(e2+k,0,4); k+=4; memcpy(e2+k,&back,8); k+=8;   /* jmp [rip+0] */
    }
    protect(s,page_size,1|4);
    unsigned char *page=(unsigned char *)((uintptr_t)(image+BEGIN) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    int ok=install_jump(BEGIN,7,s);
    protect(page,0x2000,1|4);
    page=(unsigned char *)((uintptr_t)(image+END) & ~(uintptr_t)0xfff);
    protect(page,0x2000,1|2|4);
    ok=ok && install_jump(END,6,e2);
    protect(page,0x2000,1|4);
    if (!ok) fail("scene log stub out of jump range");
    if (eoh_scene_print) puts("Runtime: scene log on (SPARTAN_EOH_SCENE_LOG=1)");
    if (eoh_ui_gate_on) puts("Runtime: menus and cutscenes follow the pad frame gate (every frame in fights)");
}


int eoh_60fps_install(unsigned char *base, uint64_t size, int wanted) {
    image=base;
    if (wanted) {
        eoh_frame_interval(image,size);
        if (eoh_60fps_active) eoh_fps_sites_install(size);
    }
    eoh_scene_log_install(size);
    return eoh_60fps_active;
}
/* Once the loader has filled in the addresses in the game's tables. */
void eoh_60fps_relocated(void) {
    if (eoh_60fps_active) eoh_menu_repeat_60fps(image);
}
