// The frame rate limit and the screen's refresh rate: the sums, apart from the rest so that a computer can try them (tests/pace_test.c).
//
// nx2_limit: 0 the game's own, 1 none (as fast as the screen shows), or 30, 40, 60 or 120 pictures a second at most.
// nx2_fps_force: 0, or 60, 90 or 120: the same as a limit of that many, and the vsyncs the game waits for come as often as that
// needs (pace_vsync_each). For a game that holds itself below by counting them, or by its present interval.
// nx2_refresh: 0 automatic (120 Hz asked for only with a limit that needs it: 40 and 120), 1 60 Hz, 2 120 Hz.
//
// A limit is a most: it lifts the game's present interval where that is lower, and nothing else of the game's. One that holds itself by
// its own clock stays where it is, and one that counts its time in pictures runs faster or slower than it should.
#ifndef NX2_PACE_H
#define NX2_PACE_H

static inline int pace_limit(const char *said) {  // (game.cfg framerate=)
    static const struct {
        const char *name;
        int limit;
    } all[5] = {{"unlocked", 1}, {"30", 30}, {"40", 40}, {"60", 60}, {"120", 120}};
    for (int k = 0; k < 5; k++)
        if (!strcmp(said, all[k].name)) return all[k].limit;
    return 0;
}
static inline const char *pace_limit_said(int limit) {
    return limit == 1 ? "unlocked" : limit == 30 ? "30" : limit == 40 ? "40" : limit == 60 ? "60" : limit == 120 ? "120" : "";
}
static inline int pace_limit_next(int limit, int back) {
    static const int order[6] = {0, 1, 30, 40, 60, 120};
    int k = 0;
    while (k < 5 && order[k] != limit) k++;
    return order[(k + (back ? 5 : 1)) % 6];
}
// What the display service is asked for: 120, 60, or 0 (left as the game and the system have it)
static inline int pace_hz_wanted(int limit, int refresh) {
    return refresh == 2 ? 120 : refresh == 1 ? 60 : limit == 40 || limit == 90 || limit == 120 ? 120 : 0;
}
// The present interval (sixtieths of a second): 60 and 30 are whole ones, which the system then paces; the others are 0, paced here.
static inline int pace_interval(int limit, int game) { return !limit ? game : limit == 60 ? 1 : limit == 30 ? 2 : 0; }
// The most pictures a second to expect, for the colour of the frame rate
static inline u32 pace_most(int limit, int game, u32 hz) {
    const u32 screen = hz == 120 ? 120 : 60;
    const u32 most = limit > 1 ? (u32)limit : limit ? screen : 60u / (game > 1 ? (u32)game : 1u);
    return most < screen ? most : screen;
}

// How long a picture waits before it is shown, in ticks. *at: kept between calls (0 at first, and when a choice changed).
// - 40 and 90: every 1/40 or 1/90 s, on a steady beat.
// - 30, 60, and the game's own while 120 Hz is asked for: the present interval holds them. Were it counted in the screen's refreshes
//   (twice as many at 120 Hz) instead of sixtieths of a second, the game would run at twice its rate: so no faster than that, a little
//   loose (1.5%) and with one picture early forgiven, or this would fight the system's own pace.
// - none, 120: no sooner than 1/120 s after the one before.
static inline u64 pace_wait(u64 *at, int limit, int game, int hz_wanted, u64 now, u64 freq) {
    if (limit == 1 || limit == 120) {
        const u64 least = freq / 120, since = now - *at, wait = *at && since < least ? least - since : 0;
        *at = now + wait;
        return wait;
    }
    if (limit == 40 || limit == 90) {
        const u64 beat = freq / (u64)limit, next = *at + beat;
        if (!*at || now >= next + beat / 2) {  // (the first, or too late for the beat: a new one from here)
            *at = now;
            return 0;
        }
        *at = next;
        return now < next ? next - now : 0;
    }
    const int interval = pace_interval(limit, game);
    if (interval <= 0 || (!limit && hz_wanted != 120)) {
        *at = 0;
        return 0;
    }
    const u64 each = freq * (u64)interval / 60 * 985 / 1000;
    const u64 wait = *at > now + each ? *at - each - now : 0, then = now + wait;
    *at = (*at > then ? *at : then) + each;
    return wait;
}

// The vsync event of a screen asked to run at 120 Hz, for a game that isn't to run any faster: it is told of sixty a second, on a
// steady beat. (Not merely "not too soon after the last": a game that draws for 12 ms would find every third refresh, 83 a second.)
static inline int pace_vsync_held(int limit, int hz_wanted) { return hz_wanted == 120 && limit != 1 && limit != 120; }
// How far apart a forced frame rate's vsyncs are, in ticks: as many for each picture as the game waits for (1 or 2, told by what it
// did of late: pictures shown and vsyncs waited for)
static inline u64 pace_vsync_each(int force, u32 pictures, u32 waits, u64 freq) {
    const u32 each = pictures && waits * 2 >= pictures * 3 ? 2 : 1;
    return freq / ((u64)force * each);
}
// 1: this one comes before the beat's next, 2 ms forgiven: another is waited for. last: the beat's last (0: none yet)
static inline int pace_vsync_early(u64 last, u64 now, u64 freq) { return last && now < last + freq / 60 - freq / 480; }
// The beat's place once the game is told of one: the screen's own where they meet, else the beat as it was (the game came late). One
// before its time moves the beat by 0.2 ms at most: a game that comes back each 16 ms would else pull it along, to 62 a second.
static inline u64 pace_vsync_told(u64 last, u64 now, u64 freq) {
    const u64 each = freq / 60;
    if (last && now < last + each - freq / 4800) return last + each - freq / 4800;
    if (!last || now < last + each + freq / 240) return now;
    return now - (now - last) % each;
}
#endif
