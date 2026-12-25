// The inline software keyboard (nn::swkbd::InlineKeyboard) of a Switch game run with compat, answered by the port.
//
// A Switch game run with the Switch 2's code for Switch games (compat) ends as it asks for the keyboard's image memory: the SDK
// starts the keyboard through that code (nn::vi::sdk::swkbd::Initialize), whose request on a session of its own (TIPC type 1617,
// no arguments at all) the console refuses (0x2f3), and the code ends the program (logs, 2026-12-19). Here every call a game
// makes to InlineKeyboard is the port's, and the keyboard is the system's all the same, started as the port's own library applet,
// through the host library's applet session, which the console does let start one (the menu's renaming uses it):
//
// - "inline" (the default): the system's inline keyboard (libounce's swkbdInline), which draws itself over the game
//   (SwkbdInlineMode_AppletDisplay), told what the game asks (AppearArg, its text, its cursor);
// - "full": the system's keyboard over the whole screen (swkbdShow), at each Appear, with the game's limits and text;
// - "auto": no keyboard: the folder's text is given as typed and entered, some pictures after Appear (for a try, or to get on).
//
// The applet is never driven from the game's threads, which have no C library (see log.c), and libounce's applet code needs one:
// a thread of the port's does it, with requests from the game's calls and news for the game in two queues. The news is given to
// the game in its Calc, at each picture, through the callbacks it gave, as its SDK would. If the inline keyboard can't be
// started, the full one is tried, and then "auto".
//
// What was learnt on a console (2026-12-19), with no keyboard at all ("auto"):
// - Calc's answer is the keyboard's state (switchbrew.org's Software Keyboard: 0 None, 1 Disappear, 2 InAppear, 3 Appear,
//   4 InDisappear). Given 0 once the keyboard was shown, a game started it again (Initialize, Appear) at every picture.
// - The text is given twice, as typed (ChangedString: what a game shows in its own text field and checks) and as entered
//   (DecidedEnter). Given as entered only, a game took it for a name, showed an empty field, and refused it for the name's
//   pronunciation as not valid.
// - Both callbacks' arguments are laid out as the system keyboard's replies are: the UTF-16 string at 0, its length at 0x3ec;
//   ChangedString's two dictionary positions at 0x3f0 and 0x3f4 and the cursor at 0x3f8; MovedCursor's cursor at 0x3f0.
// - AppearArg's first 0x48 bytes are the system keyboard's own (libounce's SwkbdAppearArg): type, limits at 0x20 and 0x24.
// - InputText holds its text in UTF-16 at its start. GetRequiredWorkBufferSize is static (no object).
// And with the system's inline keyboard (2026-12-19): it showed over the game, its state went 0, 1, 2, 3 and was given to the game
// as Calc's answer, the game saw each letter typed and took the text; it trimmed a text too long itself, giving it back to the
// keyboard (SetInputText, SetCursorPos) at each change, and the keyboard took it.
//
// It is on for a game run with compat (nx2_compat), and for any other game with <folder>/swkbd. That file, optional, holds lines:
//   keyboard=inline | full | auto | off    (inline; "off": the SDK's own keyboard, as before)
//   wait=N      "auto": the pictures after Appear before the text is entered (30)
//   and one line of text of its own (UTF-8): what "auto" gives, and any keyboard when none could be started ("Mii" if none)
// What is typed is never written to the log: only how long it is (it may be a name).
//
// nx2_swkbd_override runs as the modules are bound, where the C library may be used.
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "nx2.h"

enum { TEXT_MAX = 0x1F6, SAID_MAX = 8, QUEUE = 32 };  // (0x3ec bytes of UTF-16: the most a reply holds)

enum { KB_INLINE, KB_FULL, KB_AUTO };
static const char *const kb_name[] = {"inline", "full", "auto"};
static int on = -1;                  // <folder>/swkbd is there
static int kb_mode = KB_INLINE;      // what the folder asks for; the thread may fall back to a later one
static int kb_used = -1;             // what the thread has started (-1: none yet)
static u16 file_text[TEXT_MAX + 1];  // the folder's text (UTF-16)
static u32 file_len;
static u32 auto_wait = 30;

// What the game gave, and where the keyboard is, as the game is told.
static void (*on_finished_initialize)(void), (*on_finished_keyboard)(void), (*on_decided_cancel)(void);
static void (*on_changed_string)(const void *), (*on_moved_cursor)(const void *), (*on_decided_enter)(const void *);
static void *keyboard;  // the game's object (its size isn't known: nothing is written to it)
enum { NONE, STARTING, READY, SHOWN, ENTERED, HIDDEN, ENDING, ENDED };
static const char *const state_name[] = {"none", "starting", "ready", "shown", "entered", "hidden", "ending", "ended"};
static int state;
static u32 calcs, shown_at;
static int auto_changed;
static volatile int applet_state = -1;  // the system keyboard's own state, as its replies say (the thread's), or -1

// ---------------------------------------------------------------- the log
static void dump(const char *what, const void *at, u32 bytes) {
    static const char hex[] = "0123456789abcdef";
    if (!at) {
        nx2_log("[swkbd] %s: null\n", what);
        return;
    }
    nx2_log("[swkbd] %s at %p, %u bytes in hex:\n", what, (u64)at, (u64)bytes);
    for (u32 o = 0; o < bytes; o += 32) {
        char line[80];
        u32 len = 0;
        for (u32 k = o; k < bytes && k < o + 32; k++) line[len++] = hex[((const u8 *)at)[k] >> 4], line[len++] = hex[((const u8 *)at)[k] & 15];
        line[len] = 0;
        nx2_log("[swkbd]   +%x %s\n", (u64)o, line);
    }
}

// (a text is said by its length only: what is typed may be a name)
static void say_text(const char *what, u32 n) { nx2_log("[swkbd] %s: %u characters\n", what, (u64)n); }

static void moved(int to) {
    if (state != to) nx2_log("[swkbd] the keyboard: %s -> %s\n", state_name[state], state_name[to]);
    state = to;
}

static void seen(void *self, const char *call) {
    static u32 said;
    if (said++ < 64) nx2_log("[swkbd] %s (keyboard %p)\n", call, (u64)self);
    static int second;
    if (self && keyboard && self != keyboard && !second++)
        nx2_log("[swkbd] a second keyboard object (%p, the first %p): one state is kept for both\n", (u64)self, (u64)keyboard);
}

// ---------------------------------------------------------------- text
static u32 utf8_to_16(const char *from, u16 *to, u32 most) {
    const u8 *c = (const u8 *)from;
    u32 n = 0;
    while (c && *c && n < most) {
        u32 cp = *c++;
        if (cp >= 0xF0 && c[0] && c[1] && c[2]) cp = '?', c += 3;  // (outside the BMP: not kept)
        else if (cp >= 0xE0 && c[0] && c[1]) cp = (cp & 15) << 12 | (c[0] & 63) << 6 | (c[1] & 63), c += 2;
        else if (cp >= 0xC0 && c[0]) cp = (cp & 31) << 6 | (c[0] & 63), c += 1;
        to[n++] = (u16)cp;
    }
    to[n] = 0;
    return n;
}

static void utf16_to_8(const u16 *from, u32 n, char *to, u32 room) {
    u32 at = 0;
    for (u32 k = 0; k < n && from[k]; k++) {
        const u32 cp = from[k];
        if (cp < 0x80 && at + 1 < room) to[at++] = (char)cp;
        else if (cp < 0x800 && at + 2 < room) to[at++] = (char)(0xC0 | cp >> 6), to[at++] = (char)(0x80 | (cp & 63));
        else if (cp >= 0x800 && at + 3 < room)
            to[at++] = (char)(0xE0 | cp >> 12), to[at++] = (char)(0x80 | (cp >> 6 & 63)), to[at++] = (char)(0x80 | (cp & 63));
        else break;
    }
    to[at] = 0;
}

// ---------------------------------------------------------------- the two queues (a lock: no C library on the game's side)
static int lock_word;
static void lock(void) {
    while (__atomic_exchange_n(&lock_word, 1, __ATOMIC_ACQUIRE)) svcSleepThread(0);
}
static void unlock(void) { __atomic_store_n(&lock_word, 0, __ATOMIC_RELEASE); }

// requests: from the game's calls to the thread
enum { RQ_INIT, RQ_APPEAR, RQ_DISAPPEAR, RQ_TEXT, RQ_CURSOR, RQ_FINAL };
// news: from the keyboard to the game's Calc
enum { EV_READY, EV_CHANGED, EV_CURSOR, EV_ENTER, EV_CANCEL };
typedef struct {
    u8 kind;
    s32 n, a, b, cursor;      // (a cursor, a length, the dictionary's two positions)
    u8 appear[0x48];          // (RQ_APPEAR: the game's AppearArg, as far as it is the system's)
    u16 text[TEXT_MAX + 1];   // (UTF-16)
} Item;
static Item requests[QUEUE], news[QUEUE];
static u32 requests_in, requests_out, news_in, news_out;

static Item *put(Item *q, u32 *in, u32 out) {  // (under the lock; null when full)
    if (*in - out >= QUEUE) return NULL;
    Item *it = &q[(*in)++ % QUEUE];
    it->kind = 0, it->n = it->a = it->b = it->cursor = 0, it->text[0] = 0;
    return it;
}

static void request(int kind, const void *appear, const u16 *text, u32 n, s32 cursor) {
    lock();
    Item *it = put(requests, &requests_in, requests_out);
    if (it) {
        it->kind = (u8)kind, it->cursor = cursor, it->n = (s32)n;
        if (appear) for (u32 k = 0; k < sizeof it->appear; k++) it->appear[k] = ((const u8 *)appear)[k];
        for (u32 k = 0; text && k < n; k++) it->text[k] = text[k];
        it->text[n] = 0;
    }
    unlock();
    if (!it) nx2_log("[swkbd] the queue of requests is full: one is lost\n");
}

static void tell(int kind, const char *utf8, s32 a, s32 b, s32 cursor) {  // (the thread's)
    lock();
    Item *it = put(news, &news_in, news_out);
    if (it) {
        it->kind = (u8)kind, it->a = a, it->b = b, it->cursor = cursor;
        it->n = (s32)utf8_to_16(utf8, it->text, TEXT_MAX);
    }
    unlock();
    if (!it) nx2_log("[swkbd] the queue of news is full: one is lost\n");
}

// ---------------------------------------------------------------- the game's callbacks, given what a keyboard tells
// (UTF-16 at 0, its length at 0x3ec, as the system keyboard's replies have them; switchbrew)
static u64 arg_buf[0x400 / 8];
static u8 *arg_with(const u16 *s, u32 n) {
    for (u32 k = 0; k < sizeof arg_buf / sizeof *arg_buf; k++) arg_buf[k] = 0;
    u8 *const arg = (u8 *)arg_buf;
    for (u32 k = 0; k < n && k < TEXT_MAX; k++) ((u16 *)arg)[k] = s[k];
    *(u32 *)(arg + 0x3EC) = n;
    return arg;
}

static void give_changed(const u16 *s, u32 n, s32 dic_start, s32 dic_end, s32 cursor) {
    u8 *const arg = arg_with(s, n);
    *(s32 *)(arg + 0x3F0) = dic_start, *(s32 *)(arg + 0x3F4) = dic_end, *(s32 *)(arg + 0x3F8) = cursor;
    static u32 said;
    if (said++ < 8) say_text("ChangedString", n);
    if (on_changed_string) on_changed_string(arg);
}

static void give_cursor(const u16 *s, u32 n, s32 cursor) {
    u8 *const arg = arg_with(s, n);
    *(s32 *)(arg + 0x3F0) = cursor;
    if (on_moved_cursor) on_moved_cursor(arg);
}

static void give_enter(const u16 *s, u32 n) {
    say_text("DecidedEnter", n);
    moved(ENTERED);
    if (on_decided_enter) on_decided_enter(arg_with(s, n));
}

static void give_cancel(void) {
    nx2_log("[swkbd] DecidedCancel\n");
    moved(ENTERED);
    if (on_decided_cancel) on_decided_cancel();
}

static void give_ready(void) {
    if (state != STARTING) return;
    moved(READY);
    nx2_log("[swkbd] FinishedInitialize (Calc %u)\n", (u64)calcs);
    if (on_finished_initialize) on_finished_initialize();
}

// ---------------------------------------------------------------- the port's thread: the system's keyboard
static SwkbdInline kb;
static int kb_made;  // kb is made and its applet started
static char kb_text8[TEXT_MAX * 3 + 1];  // the game's text, for the keyboard (UTF-8)

static void cb_ready(void) { tell(EV_READY, "", 0, 0, 0); }
static void cb_cancel(void) { tell(EV_CANCEL, "", 0, 0, 0); }
static void cb_changed(const char *s, SwkbdChangedStringArg *a) { tell(EV_CHANGED, s, a->dicStartCursorPos, a->dicEndCursorPos, a->cursorPos); }
static void cb_cursor(const char *s, SwkbdMovedCursorArg *a) { tell(EV_CURSOR, s, 0, 0, a->cursorPos); }
static void cb_enter(const char *s, SwkbdDecidedEnterArg *a) { (void)a, tell(EV_ENTER, s, 0, 0, 0); }

static int inline_start(void) {
    Result rc = swkbdInlineCreate(&kb);
    if (R_FAILED(rc)) {
        nx2_log("[swkbd] the inline keyboard: swkbdInlineCreate %x\n", (u64)rc);
        return 0;
    }
    rc = swkbdInlineLaunchForLibraryApplet(&kb, SwkbdInlineMode_AppletDisplay, 1);
    if (R_FAILED(rc)) {
        nx2_log("[swkbd] the inline keyboard: its applet wasn't started, %x\n", (u64)rc);
        swkbdInlineClose(&kb);
        return 0;
    }
    swkbdInlineSetFinishedInitializeCallback(&kb, cb_ready);
    swkbdInlineSetDecidedCancelCallback(&kb, cb_cancel);
    swkbdInlineSetChangedStringCallback(&kb, cb_changed);
    swkbdInlineSetMovedCursorCallback(&kb, cb_cursor);
    swkbdInlineSetDecidedEnterCallback(&kb, cb_enter);
    nx2_log("[swkbd] the inline keyboard: the system's applet started (it draws itself over the game)\n");
    return 1;
}

static void inline_stop(void) {
    if (!kb_made) return;
    const Result rc = swkbdInlineClose(&kb);
    nx2_log("[swkbd] the inline keyboard closed: %x\n", (u64)rc);
    kb_made = 0;
    applet_state = -1;
}

// The whole-screen keyboard, for one Appear: its answer is given as the inline one's would be.
static int full_show(const Item *rq) {
    const SwkbdAppearArg *a = (const SwkbdAppearArg *)rq->appear;
    SwkbdConfig c;
    Result rc = swkbdCreate(&c, 0);
    if (R_FAILED(rc)) {
        nx2_log("[swkbd] the full keyboard: swkbdCreate %x\n", (u64)rc);
        return 0;
    }
    swkbdConfigMakePresetDefault(&c);
    if ((u32)a->type <= SwkbdType_All) swkbdConfigSetType(&c, a->type);
    if (a->stringLenMax > 0 && a->stringLenMax <= TEXT_MAX) swkbdConfigSetStringLenMax(&c, (u32)a->stringLenMax);
    if (a->stringLenMin > 0 && a->stringLenMin <= TEXT_MAX) swkbdConfigSetStringLenMin(&c, (u32)a->stringLenMin);
    swkbdConfigSetInitialText(&c, kb_text8);
    static char out[TEXT_MAX * 3 + 1];
    out[0] = 0;
    nx2_log("[swkbd] the full keyboard shown (type %u, %d to %d characters)\n", (u64)a->type, (s64)a->stringLenMin, (s64)a->stringLenMax);
    rc = swkbdShow(&c, out, sizeof out);
    swkbdClose(&c);
    nx2_log("[swkbd] the full keyboard closed: %x\n", (u64)rc);
    if (rc == MAKERESULT(Module_Libnx, LibnxError_LibAppletBadExit)) {  // (the user cancelled)
        tell(EV_CANCEL, "", 0, 0, 0);
        return 1;
    }
    if (R_FAILED(rc)) return 0;
    u16 tmp[TEXT_MAX + 1];
    const s32 n = (s32)utf8_to_16(out, tmp, TEXT_MAX);
    tell(EV_CHANGED, out, -1, -1, n);
    tell(EV_ENTER, out, 0, 0, 0);
    return 1;
}

static void auto_text(void) {  // (no keyboard could be started: the folder's text, as typed and entered)
    char t8[TEXT_MAX * 3 + 1];
    utf16_to_8(file_text, file_len, t8, sizeof t8);
    tell(EV_CHANGED, t8, -1, -1, (s32)file_len);
    tell(EV_ENTER, t8, 0, 0, 0);
}

static void kb_main(void *unused) {
    (void)unused;
    for (;;) {
        Item rq;
        int got = 0;
        lock();
        if (requests_out != requests_in) rq = requests[requests_out++ % QUEUE], got = 1;
        unlock();
        if (got) {
            switch (rq.kind) {
            case RQ_INIT:
                inline_stop();
                kb_used = kb_mode;
                if (kb_used == KB_INLINE && !(kb_made = inline_start())) kb_used = KB_FULL;
                if (kb_used != KB_INLINE) tell(EV_READY, "", 0, 0, 0);  // (the whole-screen one is made at each Appear)
                nx2_log("[swkbd] the keyboard in use: %s\n", kb_name[kb_used]);
                break;
            case RQ_TEXT:
                utf16_to_8(rq.text, (u32)rq.n, kb_text8, sizeof kb_text8);
                if (kb_made) swkbdInlineSetInputText(&kb, kb_text8);
                break;
            case RQ_CURSOR:
                if (kb_made) swkbdInlineSetCursorPos(&kb, rq.cursor);
                break;
            case RQ_APPEAR:
                if (kb_made) {
                    SwkbdAppearArg a;
                    memcpy(&a, rq.appear, sizeof a);
                    swkbdInlineAppear(&kb, &a);
                } else if (kb_used == KB_FULL) {
                    if (!full_show(&rq)) kb_used = KB_AUTO, auto_text();
                } else {
                    auto_text();  // ("auto" itself is timed by the game's Calc; this is a fallback's)
                }
                kb_text8[0] = 0;  // (a text is the game's for one Appear)
                break;
            case RQ_DISAPPEAR:
                if (kb_made) swkbdInlineDisappear(&kb);
                break;
            case RQ_FINAL:
                inline_stop();
                break;
            }
            continue;  // (the next request at once)
        }
        if (kb_made) {
            SwkbdState st = SwkbdState_Inactive;
            const Result rc = swkbdInlineUpdate(&kb, &st);
            static Result said_rc;
            if (R_FAILED(rc) && rc != said_rc) nx2_log("[swkbd] swkbdInlineUpdate %x\n", (u64)rc), said_rc = rc;
            if ((int)st != applet_state) nx2_log("[swkbd] the system keyboard's state: %u\n", (u64)st);
            applet_state = (int)st;
        }
        svcSleepThread(8000000);  // (8 ms: about two looks a picture)
    }
}

static void thread_start(void) {
    static Thread t;
    const Result rc = threadCreate(&t, kb_main, NULL, NULL, 0x20000, 0x2C, -2);
    if (R_SUCCEEDED(rc)) threadStart(&t);
    nx2_log("[swkbd] the keyboard's thread: %x\n", (u64)rc);
    if (R_FAILED(rc)) kb_mode = KB_AUTO;
}

// ---------------------------------------------------------------- the game's calls
static void construct(void *self) {
    seen(self, "InlineKeyboard()");
    keyboard = self;
}

// (a static function: no object. Seen called with 0x1000 where the object would be, 2026-12-19)
static u64 work_buffer_size(void) {
    nx2_log("[swkbd] GetRequiredWorkBufferSize: 0x1000\n");
    return 0x1000;  // (nothing of it is used here)
}

// (The image the system's keyboard would draw into, for the game to show. 1280x720 in RGBA is 0x384000 bytes: 4 MB, aligned to a
// page. The inline keyboard draws itself here, so the image stays the game's own.)
static void image_requirement(void *self, u64 *size, u64 *alignment) {
    seen(self, "GetImageMemoryRequirement: 4 MB, aligned to 0x1000");
    if (size) *size = 0x400000;
    if (alignment) *alignment = 0x1000;
}

static u64 initialize(void *self, void *work) {
    seen(self, "Initialize");
    nx2_log("[swkbd] Initialize: work buffer %p\n", (u64)work);
    moved(STARTING);
    if (kb_mode != KB_AUTO) request(RQ_INIT, NULL, NULL, 0, 0);
    return 0;
}

static void finalize(void *self) {
    seen(self, "Finalize");
    moved(ENDING);
    if (kb_mode != KB_AUTO) request(RQ_FINAL, NULL, NULL, 0, 0);
}

static void set_finished_initialize(void *self, void (*f)(void)) { seen(self, "SetFinishedInitializeCallback"), on_finished_initialize = f; }
static void set_finished_keyboard(void *self, void (*f)(void)) { seen(self, "SetFinishedKeyboardCallback"), on_finished_keyboard = f; }
static void set_decided_cancel(void *self, void (*f)(void)) { seen(self, "SetDecidedCancelCallback"), on_decided_cancel = f; }
static void set_changed_string(void *self, void (*f)(const void *)) { seen(self, "SetChangedStringCallback"), on_changed_string = f; }
static void set_moved_cursor(void *self, void (*f)(const void *)) { seen(self, "SetMovedCursorCallback"), on_moved_cursor = f; }
static void set_decided_enter(void *self, void (*f)(const void *)) { seen(self, "SetDecidedEnterCallback"), on_decided_enter = f; }

static void set_input_text(void *self, const void *input) {
    seen(self, "SetInputText");
    const u16 *s = (const u16 *)input;
    u32 n = 0;
    while (s && n < TEXT_MAX && s[n]) n++;
    static u32 said;
    if (said++ < 8) say_text("SetInputText", n);
    if (kb_mode != KB_AUTO) request(RQ_TEXT, NULL, s, n, 0);
}

static void set_cursor_pos(void *self, int at) {
    seen(self, "SetCursorPos");
    nx2_log("[swkbd] SetCursorPos %d\n", (s64)at);
    if (kb_mode != KB_AUTO) request(RQ_CURSOR, NULL, NULL, 0, at);
}

static void appear(void *self, const void *arg) {
    static u32 said;
    seen(self, "Appear");
    if (said++ < SAID_MAX) dump("Appear's AppearArg", arg, 0x48);
    moved(SHOWN);
    shown_at = calcs;
    auto_changed = 0;
    if (kb_mode != KB_AUTO && arg) request(RQ_APPEAR, arg, NULL, 0, 0);
}

static void disappear(void *self) {
    seen(self, "Disappear");
    if (state != ENDING && state != ENDED) moved(HIDDEN);
    if (kb_mode != KB_AUTO) request(RQ_DISAPPEAR, NULL, NULL, 0, 0);
}

// Called by the game at every picture: the keyboard's news, through the game's callbacks, and its state as the answer.
static u64 calc(void *self) {
    if (calcs++ < 3) seen(self, "Calc");
    if (kb_mode == KB_AUTO) {  // (timed: the folder's text, as typed, then as entered)
        if (state == STARTING) give_ready();
        if (state == SHOWN && !auto_changed && calcs - shown_at >= auto_wait / 2)
            auto_changed = 1, give_changed(file_text, file_len, -1, -1, (s32)file_len);
        if (state == SHOWN && calcs - shown_at >= auto_wait) give_enter(file_text, file_len);
    } else {
        for (;;) {
            Item ev;
            int got = 0;
            lock();
            if (news_out != news_in) ev = news[news_out++ % QUEUE], got = 1;
            unlock();
            if (!got) break;
            if (ev.kind == EV_READY) give_ready();
            else if (state == ENDING || state == ENDED) continue;  // (news of a keyboard the game has let go of)
            else if (ev.kind == EV_CHANGED) give_changed(ev.text, (u32)ev.n, ev.a, ev.b, ev.cursor);
            else if (ev.kind == EV_CURSOR) give_cursor(ev.text, (u32)ev.n, ev.cursor);
            else if (ev.kind == EV_ENTER) give_enter(ev.text, (u32)ev.n);
            else if (ev.kind == EV_CANCEL) give_cancel();
        }
    }
    if (state == ENDING) {
        moved(ENDED);
        if (on_finished_keyboard) on_finished_keyboard();
    }
    // (the system keyboard's own state while it is there and the game hasn't been told the text yet; else the port's)
    const int sys = applet_state;
    const u64 answer = kb_used == KB_INLINE && sys > 0 && state == SHOWN ? (u64)sys
                       : state == SHOWN ? 3 : state == READY || state == HIDDEN ? 1 : state == ENTERED ? 4 : 0;
    static int last = -1;
    if ((int)answer != last) nx2_log("[swkbd] Calc %u answers %u (the keyboard %s)\n", (u64)calcs, answer, state_name[state]);
    last = (int)answer;
    return answer;
}

static u64 get_image(void *self, void *buffer, u64 size) {
    static u32 said;
    if (said++ < 1) seen(self, "GetImage"), nx2_log("[swkbd] GetImage: %p, %x bytes: nothing new (the keyboard draws itself)\n", (u64)buffer, size);
    // (Answered 0, the game's image is left as it is and not shown: an image painted in bands of colour in its place never showed;
    // 2026-12-19.)
    return 0;
}

static u64 not_handled(void) {
    static u32 said;
    if (said++ < 16) nx2_log("[swkbd] a call to a function of the keyboard that isn't answered here (the names are at the log's start): 0\n");
    return 0;
}

// ---------------------------------------------------------------- the folder's file, read once as the modules are bound
static u64 number(const char *c) {
    u64 n = 0;
    while (*c >= '0' && *c <= '9') n = n * 10 + (u64)(*c++ - '0');
    return n;
}

#ifdef NX2_LOADER
extern int nx2_compat;  // (game.c: the game runs with the Switch 2's code for Switch games)
#endif

static void read_settings(void) {
    on = 0;
#ifdef NX2_LOADER
    on = nx2_compat;
#endif
    char raw[512] = {0};
    FILE *f = fopen(NX2_F("swkbd"), "rb");
    if (f) {
        on = 1;
        const size_t got = fread(raw, 1, sizeof raw - 1, f);
        fclose(f);
        raw[got] = 0;
    }
    for (char *line = raw; *line;) {
        char *end = line;
        while (*end && *end != '\n' && *end != '\r') end++;
        const char keep = *end;
        *end = 0;
        if (!strcmp(line, "keyboard=off")) on = 0;
        else if (!strncmp(line, "keyboard=", 9)) kb_mode = !strcmp(line + 9, "full") ? KB_FULL : !strcmp(line + 9, "auto") ? KB_AUTO : KB_INLINE;
        else if (!strncmp(line, "wait=", 5)) auto_wait = (u32)number(line + 5);
        else if (*line && !file_len && !strchr(line, '=')) file_len = utf8_to_16(line, file_text, 64);
        line = keep ? end + 1 : end;
    }
    if (!on) {
        nx2_log("[swkbd] the inline keyboard is the SDK's own (%s)\n", f ? "<folder>/swkbd says keyboard=off" : "not a game run with compat");
        return;
    }
    if (!file_len) file_len = utf8_to_16("Mii", file_text, 64);
    nx2_log("[swkbd] the inline keyboard is answered by the port (keyboard=%s, wait=%u; %s)\n", kb_name[kb_mode], (u64)auto_wait,
            f ? "<folder>/swkbd" : "a game run with compat");
    if (kb_mode != KB_AUTO) thread_start();
}

void *nx2_swkbd_override(const char *name) {
    // (The inline keyboard's only. The rest of nn::swkbd is the SDK's own: the whole-screen keyboard, ShowKeyboard and what prepares
    // it, MakePreset and the like, would do nothing and say it went well; and g_ExitReason is data, not a function.)
    static const char prefix[] = "_ZN2nn5swkbd14InlineKeyboard";
    if (strncmp(name, prefix, sizeof prefix - 1)) return NULL;
    if (on < 0) read_settings();
    if (!on) return NULL;
    static const struct {
        const char *name;
        void *with;
    } calls[] = {
        {"_ZN2nn5swkbd14InlineKeyboardC1Ev", construct},
        {"_ZN2nn5swkbd14InlineKeyboardC2Ev", construct},
        {"_ZN2nn5swkbd14InlineKeyboard25GetRequiredWorkBufferSizeEv", work_buffer_size},
        {"_ZN2nn5swkbd14InlineKeyboard25GetImageMemoryRequirementEPmS2_", image_requirement},
        {"_ZN2nn5swkbd14InlineKeyboard10InitializeEPv", initialize},
        {"_ZN2nn5swkbd14InlineKeyboard8FinalizeEv", finalize},
        {"_ZN2nn5swkbd14InlineKeyboard29SetFinishedInitializeCallbackEPFvvE", set_finished_initialize},
        {"_ZN2nn5swkbd14InlineKeyboard27SetFinishedKeyboardCallbackEPFvvE", set_finished_keyboard},
        {"_ZN2nn5swkbd14InlineKeyboard24SetDecidedCancelCallbackEPFvvE", set_decided_cancel},
        {"_ZN2nn5swkbd14InlineKeyboard24SetChangedStringCallbackEPFvPKNS0_16ChangedStringArgEE", set_changed_string},
        {"_ZN2nn5swkbd14InlineKeyboard24SetChangedStringCallbackEPFvPKNS0_16ChangedStringArgEbE", set_changed_string},
        {"_ZN2nn5swkbd14InlineKeyboard22SetMovedCursorCallbackEPFvPKNS0_14MovedCursorArgEE", set_moved_cursor},
        {"_ZN2nn5swkbd14InlineKeyboard22SetMovedCursorCallbackEPFvPKNS0_14MovedCursorArgEbE", set_moved_cursor},
        {"_ZN2nn5swkbd14InlineKeyboard23SetDecidedEnterCallbackEPFvPKNS0_15DecidedEnterArgEE", set_decided_enter},
        {"_ZN2nn5swkbd14InlineKeyboard12SetInputTextERKNS0_9InputTextE", set_input_text},
        {"_ZN2nn5swkbd14InlineKeyboard12SetCursorPosEi", set_cursor_pos},
        {"_ZN2nn5swkbd14InlineKeyboard6AppearERKNS0_9AppearArgE", appear},
        {"_ZN2nn5swkbd14InlineKeyboard9DisappearEv", disappear},
        {"_ZN2nn5swkbd14InlineKeyboard4CalcEv", calc},
        {"_ZN2nn5swkbd14InlineKeyboard8GetImageEPvm", get_image},
    };
    for (u32 k = 0; k < sizeof calls / sizeof *calls; k++)
        if (!strcmp(name, calls[k].name)) return calls[k].with;
    // (InputText::Set, which only fills the game's object, its text in UTF-16 at its start, isn't one of these: the SDK's own.)
    // (One of the keyboard's this doesn't know: never the SDK's, which would start the system's keyboard through compat after all.)
    nx2_log("[swkbd] %s: not known here, answered 0\n", name);
    return not_handled;
}
