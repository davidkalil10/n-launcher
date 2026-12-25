// Part of nvnwatch.c: the game's 3D drawn at a size the player chooses (experimental: game.cfg resolution=, the overlay's menu).
//
// A game has its render targets made once and draws into them with viewports it works out from their size. Here a render target
// shaped like the screen is given a twin of another size, made in a pool of this loader's own: wherever the game names its texture
// to draw into it, to read it or to copy it, the twin is given in its place, and the viewports and the scissors of what is drawn
// there are scaled. The game's own texture isn't touched, and it goes on being told its own size.
// The textures the screen shows are left as they are: the game's last pass brings the picture to their size, as it did before.
//
// What can't be followed, so that a game's picture may be wrong with it: a program that works with pixels as whole numbers (the
// place of the pixel it draws divided by a size it was told; compute). A texture a compute program writes, or that the game reads
// back to its own memory, keeps its size, and so does whatever is drawn together with it.
#ifndef NVNFORCE_H
#define NVNFORCE_H
#include <stddef.h>
#include "spinlock.h"

int nx2_res_force;         // (the height wanted for the 3D: 0 the game's own)
u8 *nx2_res_storage;       // (the pool's memory, taken as the game is opened, game.c; none: all of this is left out)
u64 nx2_res_storage_size;

enum { FT_FREE, FT_CAND, FT_TWIN, FT_KEEP };  // (a texture that could have a twin, one that has, one that must keep its size)
typedef struct {
    u64 tex;
    s32 w, h, tw, th;
    u8 kind, window, made;  // (made: its twin is a texture now, to be ended before it is made again)
    u8 twin[512] __attribute__((aligned(16)));
} ForceTex;
#define FORCE_TEXS 512
#define FORCE_REGS 4096
#define FORCE_LISTS 256
static ForceTex force_tex[FORCE_TEXS];
static struct {
    u64 pool, tex;
    u32 id;
    u8 has_view;
    u8 view[64] __attribute__((aligned(8)));
} force_reg[FORCE_REGS];
static struct {  // (where the twins' memory is, by where the game's own is: two textures over the same memory share it here too)
    u64 pool, offset, at, size;
    s32 w, h;
} force_mem[FORCE_TEXS];
typedef struct {
    u64 cb;
    float r[2];        // (how much larger what is bound now is, across and down)
    float vp[4][4];    // (the game's own viewports and scissors, given again when that changes)
    s32 sc[4][4];
    u8 nvp, nsc;
} __attribute__((aligned(64))) ForceList;
static ForceList force_lists[FORCE_LISTS];
static struct {
    FnN targets, viewport, viewports, scissor, scissors, reg, reg_image, begin, buf_to_tex, tex_to_buf, clear, cleari, clearui, down, down_view, tiled_down;
    FnN tex_init, tex_final, save_z, restore_z, read_texels, write_texels;
    Fn8 copy;
    FnN get_w, get_h, get_format, get_flags, get_target, get_levels, get_samples, get_pool, get_offset, get_swizzle, get_dsmode;
    FnN t_final, get_size;
    FnN b_def, b_dev, b_target, b_w, b_h, b_format, b_flags, b_levels, b_samples, b_storage, b_swizzle, b_dsmode, b_size, b_align, t_init, finish, barrier;
    int state;        // 0 not yet, 1 ready, -1 can't be
    u32 lock;
    u64 used;         // (of the pool)
    u32 nmem;
    s32 native;       // (the height of the game's own 3D: what the size wanted is measured against)
    s32 seen, seen2;  // (the largest seen since the last look: a colour with a depth target, and a colour alone)
    s32 chosen;       // (the choice in force)
    s32 applied;      // (the height the twins are made for: 0 none wanted, or the game's own)
    int full, dirty, out;
    u64 reset_at;
    u8 pool[512] __attribute__((aligned(16)));
    u8 builder[512] __attribute__((aligned(16)));
    u32 twins, says;
} force;
#define FSAY(n, ...) \
    do { \
        if (force.says < (n)) force.says++, nx2_log(__VA_ARGS__); \
    } while (0)

static inline u32 force_hash(u64 a, u32 b) { return (u32)((a >> 4) * 0x9E3779B97F4A7C15ull >> 40) + b * 0x9E3779B1u; }
static inline void force_unlock(void) { __atomic_store_n(&force.lock, 0, __ATOMIC_RELEASE); }
static inline int force_on(void) { return force.state == 1 && force.applied > 0 && force.native > 0; }
static ForceTex *force_find(u64 tex, int make) {
    const u32 h = force_hash(tex, 0);
    ForceTex *room = NULL;
    for (u32 j = 0; j < 16; j++) {
        ForceTex *t = &force_tex[(h + j) % FORCE_TEXS];
        if (t->tex == tex) return t;
        if (!t->tex && !room) room = t;
    }
    if (!make || !room) return NULL;
    memset(room, 0, offsetof(ForceTex, twin));
    room->tex = tex;
    return room;
}
static int force_shaped(s32 w, s32 h) { return w >= 64 && h >= 36 && w <= 4096 && w * 100 >= h * 172 && w * 100 <= h * 184; }  // (16:9, or near it)

static int force_procs(void) {
    if (force.state) return force.state == 1;
    void *const dev = fps_device;
    if (!dev || !real_get || !nx2_res_storage) return 0;
    nx2_spin_lock(&force.lock);
    if (force.state) {
        force_unlock();
        return force.state == 1;
    }
    int lacks = 0, made = 0;
#define PROC(to, n) \
    if (!(force.to = (FnN)real_get(dev, n))) lacks++, nx2_log("[force] the game's driver has no %s\n", n)
    PROC(get_w, "nvnTextureGetWidth");
    PROC(get_h, "nvnTextureGetHeight");
    PROC(get_format, "nvnTextureGetFormat");
    PROC(get_flags, "nvnTextureGetFlags");
    PROC(get_target, "nvnTextureGetTarget");
    PROC(get_levels, "nvnTextureGetLevels");
    PROC(get_samples, "nvnTextureGetSamples");
    PROC(get_pool, "nvnTextureGetMemoryPool");
    PROC(get_offset, "nvnTextureGetMemoryOffset");
    PROC(get_swizzle, "nvnTextureGetSwizzle");
    PROC(get_dsmode, "nvnTextureGetDepthStencilMode");
    PROC(b_def, "nvnTextureBuilderSetDefaults");
    PROC(b_dev, "nvnTextureBuilderSetDevice");
    PROC(b_target, "nvnTextureBuilderSetTarget");
    PROC(b_w, "nvnTextureBuilderSetWidth");
    PROC(b_h, "nvnTextureBuilderSetHeight");
    PROC(b_format, "nvnTextureBuilderSetFormat");
    PROC(b_flags, "nvnTextureBuilderSetFlags");
    PROC(b_levels, "nvnTextureBuilderSetLevels");
    PROC(b_samples, "nvnTextureBuilderSetSamples");
    PROC(b_storage, "nvnTextureBuilderSetStorage");
    PROC(b_swizzle, "nvnTextureBuilderSetSwizzle");
    PROC(b_dsmode, "nvnTextureBuilderSetDepthStencilMode");
    PROC(b_size, "nvnTextureBuilderGetStorageSize");
    PROC(b_align, "nvnTextureBuilderGetStorageAlignment");
    PROC(t_init, "nvnTextureInitialize");
    PROC(t_final, "nvnTextureFinalize");
    PROC(get_size, "nvnTextureGetStorageSize");
    PROC(finish, "nvnQueueFinish");
    PROC(barrier, "nvnCommandBufferBarrier");
#undef PROC
#define PROC(n) ((FnN)real_get(dev, n))
    const FnN pd = PROC("nvnMemoryPoolBuilderSetDefaults"), pv = PROC("nvnMemoryPoolBuilderSetDevice"), ps = PROC("nvnMemoryPoolBuilderSetStorage"),
              pf = PROC("nvnMemoryPoolBuilderSetFlags"), pi = PROC("nvnMemoryPoolInitialize");
#undef PROC
    if (!lacks && pd && pv && ps && pf && pi) {
        pd((u64)force.builder, 0, 0, 0, 0, 0), pv((u64)force.builder, (u64)dev, 0, 0, 0, 0);
        ps((u64)force.builder, (u64)nx2_res_storage, nx2_res_storage_size, 0, 0, 0);
        pf((u64)force.builder, 0x2 | 0x20 | 0x80, 0, 0, 0, 0);  // (and compressible: a depth target with a stencil can't be made without)
        made = (pi((u64)force.pool, (u64)force.builder, 0, 0, 0, 0) & 0xFF) != 0;
    }
    if (made) nx2_log("[force] ready: %u MB for the 3D's targets\n", nx2_res_storage_size >> 20);
    else nx2_log("[force] its pool of memory couldn't be made: the 3D keeps its size\n");
    __atomic_store_n(&force.state, made ? 1 : -1, __ATOMIC_RELEASE);
    force_unlock();
    return made;
}

// (with the lock) a texture's registrations given again, its own or its twin
static void force_register(ForceTex *t, int twin) {
    for (u32 k = 0; k < FORCE_REGS; k++)
        if (force_reg[k].tex == t->tex && force_reg[k].pool) {
            force.reg(force_reg[k].pool, force_reg[k].id, twin ? (u64)t->twin : t->tex, force_reg[k].has_view ? (u64)force_reg[k].view : 0, 0, 0);
            force.dirty = 1;
        }
}
static u32 force_bpp(u32 f) {  // (bytes a pixel of an NVN format: the larger where unsure)
    if (f >= 1 && f <= 4) return 1;
    if (f >= 5 && f <= 9) return 2;
    if (f >= 0xA && f <= 0xC) return 4;
    if (f >= 0xD && f <= 0x10) return 2;
    if (f >= 0x11 && f <= 0x15) return 4;
    if (f >= 0x16 && f <= 0x18) return 8;
    if (f >= 0x19 && f <= 0x1C) return 4;
    if (f >= 0x1D && f <= 0x21) return 8;
    if (f >= 0x25 && f <= 0x28) return 4;
    if (f >= 0x29 && f <= 0x2D) return 8;
    if (f == 0x31) return 1;
    if (f == 0x32) return 2;
    if (f >= 0x33 && f <= 0x35) return 4;
    if (f == 0x36) return 8;
    if (f >= 0x37 && f <= 0x38) return 4;
    if (f >= 0x39 && f <= 0x3C) return 2;
    if (f >= 0x3D && f <= 0x40) return 4;
    return 16;
}
// (a height the game's 3D is drawn at, or a whole part of it, as its effects use: 1/2, 1/3, 1/4... and 2/3. One between is a size of a
// game's dynamic resolution, which changes with its load: given a twin, one game ended at once. Those keep their own)
static int force_part(s32 h, s32 native) {
    if (h <= 0 || native <= 0) return 0;
    if (h == native || (h * 3 - native * 2 <= 3 && native * 2 - h * 3 <= 3)) return 1;
    const s32 k = (native + h / 2) / h;
    return k >= 2 && k * h - native <= 2 * k && native - k * h <= 2 * k;
}
static int force_twin(ForceTex *t) {  // (with the lock: the twin made)
    const u64 x = t->tex;
    const s32 tw = (s32)(((s64)t->w * force.applied + force.native / 2) / force.native), th = (s32)(((s64)t->h * force.applied + force.native / 2) / force.native);
    if (tw < 2 || th < 2 || tw > 8192 || th > 8192) return 0;
    const u32 format = (u32)force.get_format(x, 0, 0, 0, 0, 0), flags = (u32)force.get_flags(x, 0, 0, 0, 0, 0);
    if (!force_part(t->h, force.native)) {
        FSAY(40, "[force] %ux%u keeps its size: a size of the game's dynamic resolution\n", (u64)t->w, (u64)t->h);
        t->kind = FT_KEEP;
        return 0;
    }
    const s32 samples = (s32)force.get_samples(x, 0, 0, 0, 0, 0);
    s32 levels = (s32)force.get_levels(x, 0, 0, 0, 0, 0);
    while (levels > 1 && (tw > th ? tw : th) >> (levels - 1) == 0) levels--;
    const u64 b = (u64)force.builder;
    force.b_def(b, 0, 0, 0, 0, 0), force.b_dev(b, (u64)fps_device, 0, 0, 0, 0);
    force.b_target(b, (u32)force.get_target(x, 0, 0, 0, 0, 0), 0, 0, 0, 0);
    force.b_w(b, (u32)tw, 0, 0, 0, 0), force.b_h(b, (u32)th, 0, 0, 0, 0);
    force.b_format(b, format, 0, 0, 0, 0);
    force.b_flags(b, flags & ~(u32)1, 0, 0, 0, 0);  // (not the screen's; compressed and with a z-cull as the game's own)
    if (levels > 1) force.b_levels(b, (u32)levels, 0, 0, 0, 0);
    if (samples > 1) force.b_samples(b, (u32)samples, 0, 0, 0, 0);
    u32 sw[4] = {2, 3, 4, 5};
    force.get_swizzle(x, (u64)&sw[0], (u64)&sw[1], (u64)&sw[2], (u64)&sw[3], 0);
    force.b_swizzle(b, sw[0], sw[1], sw[2], sw[3], 0);
    force.b_dsmode(b, (u32)force.get_dsmode(x, 0, 0, 0, 0, 0), 0, 0, 0, 0);
    u64 size = force.b_size(b, 0, 0, 0, 0, 0), need = 0;
    {  // (the compat code tells 0 here, and the game's own sizes can't be trusted either: worked out, block by block, with room to spare)
        const u32 bpp = force_bpp(format);
        for (s32 k = 0; k < (levels > 1 ? levels : 1); k++) {
            const u64 lw = (u64)(tw >> k ? tw >> k : 1), lh = (u64)(th >> k ? th >> k : 1);
            need += ((lw * bpp + 63) & ~63ull) * ((lh + 127) & ~127ull);
        }
        need *= (u64)(samples > 1 ? samples : 1);
        need = (need + 0x10000 + 0xFFFF) & ~0xFFFFull;
    }
    if (size < need) size = need;
    u64 align = force.b_align(b, 0, 0, 0, 0, 0);
    if (align < 0x1000) align = 0x1000;
    const u64 pool = force.get_pool(x, 0, 0, 0, 0, 0), offset = force.get_offset(x, 0, 0, 0, 0, 0);
    u64 at = ~0ull;
    for (u32 k = 0; k < force.nmem && at == ~0ull; k++)
        if (force_mem[k].pool == pool && force_mem[k].offset == offset && force_mem[k].w == t->w && force_mem[k].h == t->h && force_mem[k].size >= size) at = force_mem[k].at;
    if (at == ~0ull) {
        at = (force.used + align - 1) & ~(align - 1);
        if (at + size > nx2_res_storage_size || force.nmem == FORCE_TEXS) {
            force.full = 1;
            return 0;
        }
        force.used = at + size;
        const u32 k = force.nmem++;
        force_mem[k].pool = pool, force_mem[k].offset = offset, force_mem[k].w = t->w, force_mem[k].h = t->h, force_mem[k].at = at, force_mem[k].size = size;
    }
    force.b_storage(b, (u64)force.pool, at, 0, 0, 0);
    if (t->made) force.t_final((u64)t->twin, 0, 0, 0, 0, 0), t->made = 0;
    static u32 told;
    if (told < 6) told++, nx2_log("[force] a twin's memory: %u KB at %x (aligned to %x)\n", size >> 10, at, align);
    int made = (force.t_init((u64)t->twin, b, 0, 0, 0, 0) & 0xFF) != 0;
    if (!made) {  // (once more, uncompressed and without a z-cull of its own)
        force.b_flags(b, flags & ~(u32)(1 | 4 | 8), 0, 0, 0, 0);
        made = (force.t_init((u64)t->twin, b, 0, 0, 0, 0) & 0xFF) != 0;
    }
    if (!made) {
        FSAY(200, "[force] a target of %ux%u, format %u, flags %x couldn't be made at %ux%u\n", (u64)t->w, (u64)t->h, (u64)format, (u64)flags, (u64)tw, (u64)th);
        t->kind = FT_KEEP;
        return 0;
    }
    t->tw = tw, t->th = th, t->made = 1;
    __atomic_store_n(&t->kind, FT_TWIN, __ATOMIC_RELEASE);
    force.twins++;
    if (size >= 1 << 20) FSAY(120, "[force] %ux%u (format %u, flags %x) at %ux%u: %u MB used\n", (u64)t->w, (u64)t->h, (u64)format, (u64)flags, (u64)tw, (u64)th, force.used >> 20);
    force_register(t, 1);
    return 1;
}
static void force_keep(ForceTex *t, const char *why) {  // (with the lock: it has no twin from now on)
    if (t->kind == FT_KEEP) return;
    FSAY(200, "[force] %ux%u keeps its size: %s\n", (u64)t->w, (u64)t->h, why);
    const int had = t->kind == FT_TWIN;
    __atomic_store_n(&t->kind, FT_KEEP, __ATOMIC_RELEASE);
    if (had) force_register(t, 0);
}
static void force_kept(u64 tex, const char *why);
// (the record of a texture that could have a twin, made the first time it is seen: none for any other)
static ForceTex *force_known(u64 tex) {
    if (!tex || !force_procs()) return NULL;
    ForceTex *t = force_find(tex, 0);
    if (t) return t;
    if ((u32)force.get_target(tex, 0, 0, 0, 0, 0) != 1 && (s32)force.get_samples(tex, 0, 0, 0, 0, 0) <= 1) return NULL;
    const s32 w = (s32)force.get_w(tex, 0, 0, 0, 0, 0), h = (s32)force.get_h(tex, 0, 0, 0, 0, 0);
    const u32 flags = (u32)force.get_flags(tex, 0, 0, 0, 0, 0);
    if (!force_shaped(w, h) || flags & 0x30) return NULL;  // (a linear one is the processor's too)
    nx2_spin_lock(&force.lock);
    t = force_find(tex, 1);
    if (t && t->kind == FT_FREE) {
        t->w = w, t->h = h;
        const int window = flags & 1 || res_window(tex);
        t->window = (u8)window, t->kind = window ? FT_KEEP : FT_CAND;
    }
    force_unlock();
    return t;
}
static inline ForceTex *force_twinned(u64 tex) {
    if (!tex || !force_on()) return NULL;
    ForceTex *t = force_find(tex, 0);
    return t && __atomic_load_n(&t->kind, __ATOMIC_ACQUIRE) == FT_TWIN ? t : NULL;
}
static inline u64 force_name(const ForceTex *t, u64 tex) { return t ? (u64)t->twin : tex; }
static void force_forget(u64 tex) {  // (the game ends this texture, or makes another in its place)
    if (!force_find(tex, 0)) return;
    nx2_spin_lock(&force.lock);
    ForceTex *t = force_find(tex, 0);
    if (t) {
        for (u32 k = 0; k < FORCE_REGS; k++)
            if (force_reg[k].tex == tex) force_reg[k].tex = force_reg[k].pool = 0;
        if (t->made) force.t_final((u64)t->twin, 0, 0, 0, 0, 0), t->made = 0;  // (the game is done with its own: with the twin too)
        t->kind = FT_FREE, t->tex = 0;
    }
    force_unlock();
}
static void force_kept(u64 tex, const char *why) {
    ForceTex *t = force_known(tex);
    if (!t || t->kind == FT_KEEP) return;
    nx2_spin_lock(&force.lock);
    force_keep(t, why);
    force_unlock();
}

static void force_list_new(ForceList *l) { l->r[0] = l->r[1] = 1, l->nvp = l->nsc = 0; }
static ForceList *force_list(u64 cb) {
    u32 k = (u32)(cb >> 3) * 0x9E3779B1u >> 24;
    for (u32 j = 0; j < 8; j++, k = (k + 1) & (FORCE_LISTS - 1)) {
        u64 at = __atomic_load_n(&force_lists[k].cb, __ATOMIC_RELAXED);
        if (at == cb) return &force_lists[k];
        if (!at && (__atomic_compare_exchange_n(&force_lists[k].cb, &at, cb, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED) || at == cb)) {
            force_list_new(&force_lists[k]);
            return &force_lists[k];
        }
    }
    force_list_new(&force_lists[k]);
    __atomic_store_n(&force_lists[k].cb, cb, __ATOMIC_RELAXED);
    return &force_lists[k];
}
static s32 force_px(s32 v, float r) { return r == 1 ? v : (s32)(v * r + (v < 0 ? -0.5f : 0.5f)); }
static void force_give_viewports(ForceList *l) {
    float v[16];
    for (u32 k = 0; k < l->nvp; k++)
        for (u32 j = 0; j < 4; j++) v[k * 4 + j] = l->vp[k][j] * l->r[j & 1];
    if (l->nvp && force.viewports) force.viewports(l->cb, 0, l->nvp, (u64)v, 0, 0);
    else if (l->nvp) force.viewport(l->cb, (u32)(s32)v[0], (u32)(s32)v[1], (u32)(s32)(v[2] + 0.5f), (u32)(s32)(v[3] < 0 ? v[3] - 0.5f : v[3] + 0.5f), 0);
}
static void force_give_scissors(ForceList *l) {
    s32 s[16];
    for (u32 k = 0; k < l->nsc; k++)
        for (u32 j = 0; j < 4; j++) s[k * 4 + j] = force_px(l->sc[k][j], l->r[j & 1]);
    if (l->nsc && force.scissors) force.scissors(l->cb, 0, l->nsc, (u64)s, 0, 0);
    else if (l->nsc) force.scissor(l->cb, (u32)s[0], (u32)s[1], (u32)s[2], (u32)s[3], 0);
}
static u64 force_targets(u64 cb, u64 n, u64 colours, u64 views, u64 depth, u64 view) {
    if (!force_procs()) return force.targets(cb, n, colours, views, depth, view);
    ForceTex *t[9] = {0};
    const u64 *const c = (const u64 *)colours;
    u32 count = 0, could = 0;
    const u32 nc = colours && (s32)n > 0 ? ((s32)n > 8 ? 8 : (u32)n) : 0;
    for (u32 k = 0; k <= nc; k++) {
        const u64 x = k < nc ? c[k] : depth;
        if (!x) continue;
        count++;
        t[k] = force_known(x);
        if (t[k] && t[k]->kind != FT_KEEP) could++;
    }
    if (nc && t[0] && !t[0]->window) {  // (a 3D's: a colour and a depth target)
        s32 *const seen = depth && t[nc] ? &force.seen : &force.seen2;
        if (t[0]->h > *seen) *seen = t[0]->h;
    }
    if (force_on() && could) {
        if (could == count) {
            int wants = 0;
            for (u32 k = 0; k <= nc; k++) wants |= t[k] && t[k]->kind == FT_CAND;
            if (wants && !force.out) {
                nx2_spin_lock(&force.lock);
                for (u32 k = 0; k <= nc; k++)
                    if (t[k] && t[k]->kind == FT_CAND && !force_twin(t[k])) could = 0;
                force_unlock();
            } else if (wants) could = 0;
        }
        if (could != count) {  // (one of them can't have a twin: none of them. All that is drawn together has one size)
            int had = 0;
            for (u32 k = 0; k <= nc; k++) had |= t[k] && t[k]->kind == FT_TWIN;
            if (had && (!force.full || force.out)) {
                nx2_spin_lock(&force.lock);
                for (u32 k = 0; k <= nc; k++)
                    if (t[k] && t[k]->kind == FT_TWIN) force_keep(t[k], "drawn together with one that does");
                force_unlock();
            }
        }
    }
    ForceList *l = force_list(cb);
    float r[2] = {1, 1};
    u64 given[8], d = depth;
    int twins = 0;
    if (force_on() && count && could == count)
        for (u32 k = 0; k <= nc; k++)
            if (t[k] && t[k]->kind == FT_TWIN) twins++, r[0] = (float)t[k]->tw / t[k]->w, r[1] = (float)t[k]->th / t[k]->h;
    if (twins == (int)count && twins) {
        for (u32 k = 0; k < nc; k++) given[k] = c[k] ? (u64)t[k]->twin : 0;
        if (depth) d = (u64)t[nc]->twin;
    } else twins = 0, r[0] = r[1] = 1;
    const u64 result = force.targets(cb, n, twins ? (u64)given : colours, views, d, view);
    if (r[0] != l->r[0] || r[1] != l->r[1]) l->r[0] = r[0], l->r[1] = r[1], force_give_viewports(l), force_give_scissors(l);
    return result;
}
static u64 force_viewport(u64 cb, u64 x, u64 y, u64 w, u64 h, u64 f) {
    ForceList *l = force_list(cb);
    l->vp[0][0] = (float)(s32)x, l->vp[0][1] = (float)(s32)y, l->vp[0][2] = (float)(s32)w, l->vp[0][3] = (float)(s32)h;
    l->nvp = 1;
    if (l->r[0] == 1 && l->r[1] == 1) return force.viewport(cb, x, y, w, h, f);
    force_give_viewports(l);
    return 0;
}
static u64 force_viewports(u64 cb, u64 first, u64 count, u64 v, u64 e, u64 f) {
    ForceList *l = force_list(cb);
    const s32 a = (s32)first, n = (s32)count;
    for (s32 k = 0; v && k < n && a + k < 4 && a >= 0; k++) {
        memcpy(l->vp[a + k], (const float *)v + k * 4, 16);
        if (l->nvp < a + k + 1) l->nvp = (u8)(a + k + 1);
    }
    if ((l->r[0] == 1 && l->r[1] == 1) || !v || n <= 0 || n > 16) return force.viewports(cb, first, count, v, e, f);
    float s[64];
    for (s32 k = 0; k < n * 4; k++) s[k] = ((const float *)v)[k] * l->r[k & 1];
    return force.viewports(cb, first, count, (u64)s, e, f);
}
static u64 force_scissor(u64 cb, u64 x, u64 y, u64 w, u64 h, u64 f) {
    ForceList *l = force_list(cb);
    l->sc[0][0] = (s32)x, l->sc[0][1] = (s32)y, l->sc[0][2] = (s32)w, l->sc[0][3] = (s32)h;
    l->nsc = 1;
    return force.scissor(cb, (u32)force_px((s32)x, l->r[0]), (u32)force_px((s32)y, l->r[1]), (u32)force_px((s32)w, l->r[0]), (u32)force_px((s32)h, l->r[1]), f);
}
static u64 force_scissors(u64 cb, u64 first, u64 count, u64 v, u64 e, u64 f) {
    ForceList *l = force_list(cb);
    const s32 a = (s32)first, n = (s32)count;
    for (s32 k = 0; v && k < n && a + k < 4 && a >= 0; k++) {
        memcpy(l->sc[a + k], (const s32 *)v + k * 4, 16);
        if (l->nsc < a + k + 1) l->nsc = (u8)(a + k + 1);
    }
    if ((l->r[0] == 1 && l->r[1] == 1) || !v || n <= 0 || n > 16) return force.scissors(cb, first, count, v, e, f);
    s32 s[64];
    for (s32 k = 0; k < n * 4; k++) s[k] = force_px(((const s32 *)v)[k], l->r[k & 1]);
    return force.scissors(cb, first, count, (u64)s, e, f);
}
static u64 force_begin(u64 cb, u64 b, u64 c, u64 d, u64 e, u64 f) {
    force_list_new(force_list(cb));
    return force.begin(cb, b, c, d, e, f);
}
// The pool of textures a program reads by number: what each place holds is kept, to be given again as a texture gains or loses its twin
static u64 force_reg_texture(u64 pool, u64 id, u64 tex, u64 view, u64 e, u64 f) {
    ForceTex *t = force_known(tex);
    const u32 h = force_hash(pool, (u32)id);
    nx2_spin_lock(&force.lock);
    u32 at = FORCE_REGS, room = FORCE_REGS;
    for (u32 j = 0; j < 32; j++) {
        const u32 k = (h + j) % FORCE_REGS;
        if (force_reg[k].pool == pool && force_reg[k].id == (u32)id) {
            at = k;
            break;
        }
        if (!force_reg[k].pool && room == FORCE_REGS) room = k;
    }
    if (!t || t->window) {
        if (at < FORCE_REGS) force_reg[at].pool = force_reg[at].tex = 0;
    } else {
        if (at == FORCE_REGS) at = room;
        if (at == FORCE_REGS) force_keep(t, "no room to note where it is read");
        else {
            force_reg[at].pool = pool, force_reg[at].id = (u32)id, force_reg[at].tex = tex, force_reg[at].has_view = view != 0;
            if (view) memcpy(force_reg[at].view, (const void *)view, sizeof force_reg[at].view);
        }
    }
    const int twin = t && t->kind == FT_TWIN && force_on();
    force_unlock();
    return force.reg(pool, id, twin ? (u64)t->twin : tex, view, e, f);
}
static u64 force_reg_image(u64 pool, u64 id, u64 tex, u64 view, u64 e, u64 f) {
    force_kept(tex, "a compute program writes it");
    return force.reg_image(pool, id, tex, view, e, f);
}
typedef struct {
    s32 x, y, z, w, h, d;
} ForceRegion;
static u64 force_region(const ForceTex *t, u64 region, ForceRegion *to) {
    if (!t || !region) return region;
    const ForceRegion *r = (const ForceRegion *)region;
    const float a = (float)t->tw / t->w, b = (float)t->th / t->h;
    const s32 x1 = force_px(r->x + r->w, a), y1 = force_px(r->y + r->h, b);
    to->x = force_px(r->x, a), to->y = force_px(r->y, b), to->z = r->z, to->d = r->d;
    to->w = x1 > to->x ? x1 - to->x : 1, to->h = y1 > to->y ? y1 - to->y : 1;
    return (u64)to;
}
static void force_like(u64 tex) {  // (a texture that could have a twin is given one, as what it is filled from has)
    ForceTex *k = force_known(tex);
    if (!k || k->kind != FT_CAND || force.out) return;
    nx2_spin_lock(&force.lock);
    if (k->kind == FT_CAND) force_twin(k);
    force_unlock();
}
static u64 force_copy(u64 cb, u64 src, u64 sv, u64 sr, u64 dst, u64 dv, u64 dr, u64 flags) {
    ForceTex *s = force_twinned(src), *d = force_twinned(dst);
    if (!s != !d) {  // (none from one size to the other: a game ended at the first, of a float format. The twin goes)
        force_kept(s ? src : dst, "copied with one of the other size");
        s = force_twinned(src), d = force_twinned(dst);
    }
    if (!s && !d) return force.copy(cb, src, sv, sr, dst, dv, dr, flags);
    ForceRegion a, b;
    const u64 ra = force_region(s, sr, &a), rb = force_region(d, dr, &b);
    const int sizes = !s != !d;
    static u32 said;
    if (sizes && said < 12) said++, nx2_log("[force] a copy from one size to the other (%s, format %u)\n", s ? "to one that keeps its own" : "from one that keeps its own", force.get_format(src, 0, 0, 0, 0, 0));
    return force.copy(cb, force_name(s, src), sv, ra, force_name(d, dst), dv, rb, sizes ? flags | 1 : flags);
}
static u64 force_buf_to_tex(u64 cb, u64 buffer, u64 dst, u64 view, u64 region, u64 flags) {
    force_kept(dst, "the game writes it from its memory");
    return force.buf_to_tex(cb, buffer, dst, view, region, flags);
}
static u64 force_tex_to_buf(u64 cb, u64 src, u64 view, u64 region, u64 buffer, u64 flags) {
    force_kept(src, "the game reads it back");
    return force.tex_to_buf(cb, src, view, region, buffer, flags);
}
#define FORCE_CLEAR(name, real) \
    static u64 name(u64 cb, u64 tex, u64 view, u64 region, u64 colour, u64 mask) { \
        ForceTex *t = force_twinned(tex); \
        ForceRegion r; \
        return real(cb, force_name(t, tex), view, force_region(t, region, &r), colour, mask); \
    }
FORCE_CLEAR(force_clear, force.clear) FORCE_CLEAR(force_cleari, force.cleari) FORCE_CLEAR(force_clearui, force.clearui)
// (several samples a pixel made one: both of one size, or neither)
static void force_pair(u64 src, u64 dst) {
    if (!force_on() || !force_twinned(src) == !force_twinned(dst)) return;
    force_like(force_twinned(src) ? dst : src);
    const int s = force_twinned(src) != NULL, d = force_twinned(dst) != NULL;
    if (s != d) force_kept(s ? src : dst, "resolved with one that does");
}
static u64 force_down(u64 cb, u64 src, u64 dst, u64 d, u64 e, u64 f) {
    force_pair(src, dst);
    return force.down(cb, force_name(force_twinned(src), src), force_name(force_twinned(dst), dst), d, e, f);
}
static u64 force_down_view(u64 cb, u64 src, u64 sv, u64 dst, u64 dv, u64 f) {
    force_pair(src, dst);
    return force.down_view(cb, force_name(force_twinned(src), src), sv, force_name(force_twinned(dst), dst), dv, f);
}
static u64 force_tiled_down(u64 cb, u64 src, u64 sv, u64 dst, u64 dv, u64 f) {
    force_pair(src, dst);
    return force.tiled_down(cb, force_name(force_twinned(src), src), sv, force_name(force_twinned(dst), dst), dv, f);
}
static u64 force_tex_init(u64 tex, u64 b, u64 c, u64 d, u64 e, u64 f) {
    force_forget(tex);
    return force.tex_init(tex, b, c, d, e, f);
}
static u64 force_tex_final(u64 tex, u64 b, u64 c, u64 d, u64 e, u64 f) {
    force_forget(tex);
    return force.tex_final(tex, b, c, d, e, f);
}
// (the depth's quick refusals saved for later: the room the game keeps for them is for its own size)
static u64 force_save_z(u64 cb, u64 a, u64 b, u64 d, u64 e, u64 f) { return force_list(cb)->r[0] != 1 ? 0 : force.save_z(cb, a, b, d, e, f); }
static u64 force_restore_z(u64 cb, u64 a, u64 b, u64 d, u64 e, u64 f) { return force_list(cb)->r[0] != 1 ? 0 : force.restore_z(cb, a, b, d, e, f); }
static u64 force_read_texels(u64 tex, u64 view, u64 region, u64 p, u64 e, u64 f) {
    force_kept(tex, "the processor reads it");
    return force.read_texels(tex, view, region, p, e, f);
}
static u64 force_write_texels(u64 tex, u64 view, u64 region, u64 p, u64 e, u64 f) {
    force_kept(tex, "the processor writes it");
    return force.write_texels(tex, view, region, p, e, f);
}

// Once a picture, on the thread that shows it: a choice made in the menu, and a 3D found to be of another size.
static void force_tick(u64 queue) {
    if (!nx2_res_storage || !force_procs()) return;
    static u32 frames, smaller, alone;
    const u64 now = armGetSystemTick(), freq = armGetSystemTickFreq();
    int again = 0;
    if (++frames % 30 == 0) {  // (the largest 3D since: docked or taken out, or the first scene after the titles)
        s32 seen = force.seen;
        if (seen) alone = 0;
        else if (++alone >= 8) seen = force.seen2;  // (a game with no depth at all: its largest picture)
        if (seen > force.native) again = 1;
        else if (seen && seen < force.native) again = ++smaller >= 6;
        else smaller = 0;
        if (again) {
            smaller = 0;
            nx2_log("[force] the game's own 3D: %u lines\n", (u64)seen);
            force.native = seen;
        }
        force.seen = force.seen2 = 0;
    }
    if (force.chosen != nx2_res_force) again = 1;
    if (force.full && !again && !force.out) {
        if (now - force.reset_at > 10 * freq) again = 1;  // (full of what the game no longer uses)
        else force.out = 1, nx2_log("[force] no memory left for all of the targets at this size: some keep theirs\n");
    }
    if (again) {
        force.finish(queue, 0, 0, 0, 0, 0);
        nx2_spin_lock(&force.lock);
        for (u32 k = 0; k < FORCE_TEXS; k++)
            if (force_tex[k].tex && force_tex[k].kind == FT_TWIN) force_tex[k].kind = FT_CAND, force_register(&force_tex[k], 0);
        for (u32 k = 0; k < FORCE_TEXS; k++)  // (all done with them: the queue finished)
            if (force_tex[k].made) force.t_final((u64)force_tex[k].twin, 0, 0, 0, 0, 0), force_tex[k].made = 0;
        nx2_log("[force] the 3D's height: %u wanted, the game's own %u (%u targets were at another size, in %u MB)\n", (u64)nx2_res_force, (u64)force.native, (u64)force.twins,
                force.used >> 20);
        force.chosen = nx2_res_force, force.applied = nx2_res_force == force.native ? 0 : nx2_res_force;
        force.used = 0, force.nmem = 0, force.twins = 0, force.full = 0, force.reset_at = now, force.out = 0;
        force_unlock();
    }
    if (force.dirty && fps.state == 1) {  // (the graphics processor keeps what it read of the pool of textures: told to read it again)
        force.dirty = 0;
        ov_begin();
        force.barrier((u64)fps.cmd, 0x2 | 0x10 | 0x40, 0, 0, 0, 0);
        const u64 h = fps.end((u64)fps.cmd, 0, 0, 0, 0, 0);
        if (h) ov_submit(queue, h);
    }
}

static void force_shown(s32 *w, s32 *h) {  // (the size the overlay says the 3D is drawn at)
    if (!force_on() || !force.twins) return;
    *w = (*w * force.applied + force.native / 2) / force.native, *h = (*h * force.applied + force.native / 2) / force.native;
}
static void *force_watched(const char *name, void *p) {
    if (!p || !nx2_res_storage) return p;
    static const struct {
        const char *name;
        FnN mine, *to;
    } all[] = {
        {"nvnCommandBufferSetRenderTargets", force_targets, &force.targets},
        {"nvnCommandBufferSetViewport", force_viewport, &force.viewport},
        {"nvnCommandBufferSetViewports", force_viewports, &force.viewports},
        {"nvnCommandBufferSetScissor", force_scissor, &force.scissor},
        {"nvnCommandBufferSetScissors", force_scissors, &force.scissors},
        {"nvnCommandBufferBeginRecording", force_begin, &force.begin},
        {"nvnTexturePoolRegisterTexture", force_reg_texture, &force.reg},
        {"nvnTexturePoolRegisterImage", force_reg_image, &force.reg_image},
        {"nvnCommandBufferCopyTextureToTexture", (FnN)force_copy, (FnN *)&force.copy},
        {"nvnCommandBufferCopyBufferToTexture", force_buf_to_tex, &force.buf_to_tex},
        {"nvnCommandBufferCopyTextureToBuffer", force_tex_to_buf, &force.tex_to_buf},
        {"nvnCommandBufferClearTexture", force_clear, &force.clear},
        {"nvnCommandBufferClearTexturei", force_cleari, &force.cleari},
        {"nvnCommandBufferClearTextureui", force_clearui, &force.clearui},
        {"nvnCommandBufferDownsample", force_down, &force.down},
        {"nvnCommandBufferDownsampleTextureView", force_down_view, &force.down_view},
        {"nvnCommandBufferTiledDownsampleTextureView", force_tiled_down, &force.tiled_down},
        {"nvnCommandBufferSaveZCullData", force_save_z, &force.save_z},
        {"nvnCommandBufferRestoreZCullData", force_restore_z, &force.restore_z},
        {"nvnTextureReadTexels", force_read_texels, &force.read_texels},
        {"nvnTextureWriteTexels", force_write_texels, &force.write_texels},
        {"nvnTextureInitialize", force_tex_init, &force.tex_init},
        {"nvnTextureFinalize", force_tex_final, &force.tex_final},
    };
    for (u32 k = 0; k < sizeof all / sizeof all[0]; k++)
        if (!strcmp(name, all[k].name)) {
            if (*all[k].to && (void *)*all[k].to != p) return p;
            *all[k].to = (FnN)p;
            return (void *)all[k].mine;
        }
    return p;
}
#endif
