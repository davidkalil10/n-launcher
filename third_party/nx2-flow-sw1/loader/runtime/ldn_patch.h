// ldn:u / ldn:s LocalCommunicationId rewrite (svc.c).
// Horizon checks local_communication_id against the donor's control.nacp and
// fails mismatches with 2203-0097 (0xC2CB); -1 tells Horizon to fill in the donor's ID.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define NX2_LDN_WILDCARD_ID 0xFFFFFFFFFFFFFFFFULL

enum {
    NX2_LDN_NETINFO_SIZE = 0x480u,
    NX2_LDN_CMIF_SFCI    = 0x49434653u, /* "SFCI" */
    NX2_LDN_CMIF_SFCO    = 0x4F434653u  /* "SFCO" */
};

typedef struct {
    int      active;
    uint32_t cmd;
    int      is_domain;
    uint64_t buf;
    uint64_t buf_size;
    int      connect_buf_rewrote;
    uint64_t connect_saved_lcid;
} Nx2LdnReq;

static uint64_t g_ldn_game_lcid;
static uint64_t g_ldn_host_lcid;
static uint64_t g_ldn_last_info_lcid = NX2_LDN_WILDCARD_ID;
static uint64_t g_ldn_last_scan_lcid = NX2_LDN_WILDCARD_ID;
static uint64_t g_ldn_last_scan_host = NX2_LDN_WILDCARD_ID;
static uint32_t g_ldn_scan_logs;
static uint32_t g_ldn_scan_found_logs;
static uint32_t g_ldn_misc_logs;
static uint32_t g_ldn_err_logs;

static inline uint32_t nx2_ldn_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t nx2_ldn_rd64(const uint8_t *p) {
    return (uint64_t)nx2_ldn_rd32(p) | ((uint64_t)nx2_ldn_rd32(p + 4) << 32);
}

static inline void nx2_ldn_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void nx2_ldn_wr64(uint8_t *p, uint64_t v) {
    nx2_ldn_wr32(p, (uint32_t)(v & 0xFFFFFFFFu));
    nx2_ldn_wr32(p + 4, (uint32_t)(v >> 32));
}

static inline int nx2_ldn_is_valid_id(uint64_t lcid) {
    return lcid != 0ULL && lcid != NX2_LDN_WILDCARD_ID;
}

static inline int nx2_ldn_is_target_session(const char *who) {
    if (!who) return 0;
    return who[0] == 'l' && who[1] == 'd' && who[2] == 'n' && who[3] == ':' &&
           (who[4] == 'u' || who[4] == 's');
}

static inline void nx2_ldn_read_static(const uint8_t *m, uint32_t off, uint64_t *addr, uint64_t *size) {
    const uint32_t w0 = nx2_ldn_rd32(m + off);
    const uint32_t w1 = nx2_ldn_rd32(m + off + 4u);
    *addr = (uint64_t)w1 | (((uint64_t)((w0 >> 12) & 0xFu)) << 32) | (((uint64_t)((w0 >> 6) & 0x3Fu)) << 36);
    *size = (uint64_t)(w0 >> 16);
}

static inline void nx2_ldn_read_map_alias(const uint8_t *m, uint32_t off, uint64_t *addr, uint64_t *size) {
    const uint32_t sz_lo = nx2_ldn_rd32(m + off);
    const uint32_t ad_lo = nx2_ldn_rd32(m + off + 4u);
    const uint32_t hi    = nx2_ldn_rd32(m + off + 8u);
    *addr = (uint64_t)ad_lo | (((uint64_t)((hi >> 28) & 0xFu)) << 32) | (((uint64_t)((hi >> 2) & 0x3FFFFFu)) << 36);
    *size = (uint64_t)sz_lo | (((uint64_t)((hi >> 24) & 0xFu)) << 32);
}

static inline void nx2_ldn_read_recv_list(const uint8_t *m, uint32_t off, uint64_t *addr, uint64_t *size) {
    const uint32_t w0 = nx2_ldn_rd32(m + off);
    const uint32_t w1 = nx2_ldn_rd32(m + off + 4u);
    *addr = (uint64_t)w0 | (((uint64_t)(w1 & 0xFFFFu)) << 32);
    *size = (uint64_t)(w1 >> 16);
}

static inline void nx2_ldn_save_game_id(uint64_t lcid) {
    if (nx2_ldn_is_valid_id(lcid)) {
        __atomic_store_n(&g_ldn_game_lcid, lcid, __ATOMIC_RELAXED);
    }
}

static inline uint64_t nx2_ldn_connect_target(void) {
    const uint64_t host = __atomic_load_n(&g_ldn_host_lcid, __ATOMIC_RELAXED);
    return nx2_ldn_is_valid_id(host) ? host : NX2_LDN_WILDCARD_ID;
}

static inline void nx2_ldn_set_netinfo_buf(Nx2LdnReq *req, uint64_t addr, uint64_t sz) {
    if (!req->buf && addr && sz >= NX2_LDN_NETINFO_SIZE) {
        req->buf = addr;
        req->buf_size = sz;
    }
}

/* Save the host's ID from LdnNetworkInfo and restore the game's ID for title checks. */
static inline int nx2_ldn_rewrite_netinfo(uint8_t *net, uint64_t *out_host, uint64_t *out_game) {
    const uint64_t host = nx2_ldn_rd64(net);
    if (nx2_ldn_is_valid_id(host)) {
        __atomic_store_n(&g_ldn_host_lcid, host, __ATOMIC_RELAXED);
    }
    const uint64_t game = __atomic_load_n(&g_ldn_game_lcid, __ATOMIC_RELAXED);
    const int rewrote = nx2_ldn_is_valid_id(game) && host != game;
    if (rewrote) {
        nx2_ldn_wr64(net, game);
    }
    *out_host = host;
    *out_game = game;
    return rewrote;
}

static inline void nx2_ldn_before(uint8_t *m, const char *who, Nx2LdnReq *req) {
    req->active = 0;
    req->cmd = ~0u;
    req->is_domain = 0;
    req->buf = 0;
    req->buf_size = 0;
    req->connect_buf_rewrote = 0;
    req->connect_saved_lcid = 0;

    if (!nx2_ldn_is_target_session(who)) return;

    const uint32_t w0 = nx2_ldn_rd32(m);
    const uint32_t w1 = nx2_ldn_rd32(m + 4u);
    const uint32_t type = w0 & 0xFFFFu;
    if (type != 4u && type != 6u) return;

    const uint32_t num_x = (w0 >> 16) & 15u;
    const uint32_t num_a = (w0 >> 20) & 15u;
    const uint32_t num_b = (w0 >> 24) & 15u;
    const uint32_t num_w = (w0 >> 28) & 15u;
    const uint32_t num_data_words   = w1 & 0x3FFu;
    const uint32_t recv_static_mode = (w1 >> 10) & 15u;
    const uint32_t has_special      = (w1 >> 31) & 1u;

    uint32_t o = 8u;
    if (has_special) {
        if (o + 4u > 0x100u) return;
        const uint32_t sp = nx2_ldn_rd32(m + o);
        o += 4u;
        if (sp & 1u) o += 8u;
        o += (((sp >> 1) & 15u) + ((sp >> 5) & 15u)) * 4u;
    }

    const uint32_t x_off = o;
    o += num_x * 8u;
    const uint32_t a_off = o;
    o += num_a * 12u;
    const uint32_t b_off = o;
    o += num_b * 12u;
    o += num_w * 12u;
    const uint32_t data_off = o;
    const uint32_t c_off = data_off + num_data_words * 4u;
    if (data_off > 0x100u || c_off > 0x100u) return;

    const uint32_t aligned = (data_off + 15u) & ~15u;
    if (aligned + 16u > c_off) return;

    uint32_t cmd = ~0u;
    int is_domain = 0;
    uint32_t in_raw_off = 0;
    if (nx2_ldn_rd32(m + aligned) == NX2_LDN_CMIF_SFCI) {
        is_domain = 0;
        cmd = nx2_ldn_rd32(m + aligned + 8u);
        in_raw_off = aligned + 16u;
    } else if (m[aligned] == 1u && aligned + 32u <= c_off && nx2_ldn_rd32(m + aligned + 16u) == NX2_LDN_CMIF_SFCI) {
        is_domain = 1;
        cmd = nx2_ldn_rd32(m + aligned + 24u);
        in_raw_off = aligned + 32u;
    } else {
        return;
    }

    req->active = 1;
    req->cmd = cmd;
    req->is_domain = is_domain;

    /* output LdnNetworkInfo (C[0] or B[0]) for GetNetworkInfo / Scan */
    if (cmd == 1u || cmd == 101u || cmd == 102u || cmd == 103u) {
        uint64_t addr = 0, sz = 0;
        if (recv_static_mode >= 3u && c_off + 8u <= 0x100u) {
            nx2_ldn_read_recv_list(m, c_off, &addr, &sz);
            nx2_ldn_set_netinfo_buf(req, addr, sz);
        }
        if (!req->buf && num_b > 0u && b_off + 12u <= 0x100u) {
            nx2_ldn_read_map_alias(m, b_off, &addr, &sz);
            nx2_ldn_set_netinfo_buf(req, addr, sz);
        }
        if (!req->buf && recv_static_mode == 2u && c_off + 8u <= 0x100u) {
            nx2_ldn_read_recv_list(m, c_off, &addr, &sz);
            nx2_ldn_set_netinfo_buf(req, addr, sz);
        }
    }

    /* input LdnNetworkInfo (X[0] or A[0]) for Connect */
    if (cmd == 302u) {
        uint64_t addr = 0, sz = 0;
        if (num_x > 0u && x_off + 8u <= a_off) {
            nx2_ldn_read_static(m, x_off, &addr, &sz);
            nx2_ldn_set_netinfo_buf(req, addr, sz);
        }
        if (!req->buf && num_a > 0u && a_off + 12u <= b_off) {
            nx2_ldn_read_map_alias(m, a_off, &addr, &sz);
            nx2_ldn_set_netinfo_buf(req, addr, sz);
        }
    }

    if (cmd == 102u || cmd == 103u) {
        /* Scan / ScanPrivate: { s16 channel; u8 pad[6]; LdnScanFilter filter; } = 0x68 bytes */
        if (in_raw_off + 0x68u <= c_off) {
            const uint32_t lcid_off  = in_raw_off + 0x08u;
            const uint32_t flags_off = in_raw_off + 0x64u;
            const uint64_t orig  = nx2_ldn_rd64(m + lcid_off);
            const uint32_t flags = nx2_ldn_rd32(m + flags_off);
            nx2_ldn_save_game_id(orig);
            nx2_ldn_wr64(m + lcid_off, NX2_LDN_WILDCARD_ID);
            const uint64_t prev = __atomic_exchange_n(&g_ldn_last_scan_lcid, orig, __ATOMIC_RELAXED);
            if (orig != prev && __atomic_fetch_add(&g_ldn_scan_logs, 1u, __ATOMIC_RELAXED) < 16u) {
                nx2_log("[ldn] %s Scan(cmd %u) filter localCommunicationId %16x -> %16x flags=%x (lcid_flag=%u)\n",
                        who, (uint64_t)cmd, orig, (uint64_t)NX2_LDN_WILDCARD_ID, (uint64_t)flags, (uint64_t)(flags & 1u));
            }
        } else {
            nx2_log("[ldn] %s Scan(cmd %u) unexpected raw size=%u (need >= 0x68)\n",
                    who, (uint64_t)cmd, (uint64_t)(c_off - in_raw_off));
        }
    } else if (cmd == 202u || cmd == 203u) {
        /* CreateNetwork (202): lcid at raw + 0x78 (0x98); CreateNetworkPrivate (203): +0x98 (0xB8). */
        const uint32_t need = (cmd == 202u) ? 0x98u : 0xB8u;
        const uint32_t rel  = (cmd == 202u) ? 0x78u : 0x98u;
        if (in_raw_off + need <= c_off) {
            const uint32_t lcid_off = in_raw_off + rel;
            const uint64_t orig = nx2_ldn_rd64(m + lcid_off);
            nx2_ldn_save_game_id(orig);
            nx2_ldn_wr64(m + lcid_off, NX2_LDN_WILDCARD_ID);
            nx2_log("[ldn] %s CreateNetwork(cmd %u) localCommunicationId %16x -> %16x\n",
                    who, (uint64_t)cmd, orig, (uint64_t)NX2_LDN_WILDCARD_ID);
        } else {
            nx2_log("[ldn] %s CreateNetwork(cmd %u) unexpected raw size=%u (need >= %u)\n",
                    who, (uint64_t)cmd, (uint64_t)(c_off - in_raw_off), (uint64_t)need);
        }
    } else if (cmd == 302u) {
        /* Connect (302): pass host ID (or -1) in LdnNetworkInfo for the NACP check; restored in after(). */
        if (req->buf && req->buf_size >= NX2_LDN_NETINFO_SIZE) {
            uint8_t *net = (uint8_t *)(uintptr_t)req->buf;
            const uint64_t cur = nx2_ldn_rd64(net);
            nx2_ldn_save_game_id(cur);
            const uint64_t target = nx2_ldn_connect_target();
            if (cur != target) {
                req->connect_buf_rewrote = 1;
                req->connect_saved_lcid = cur;
                nx2_ldn_wr64(net, target);
                nx2_log("[ldn] %s Connect(302) localCommunicationId %16x -> %16x\n", who, cur, target);
            }
        } else {
            nx2_log("[ldn] %s Connect(302) missing LdnNetworkInfo input buffer\n", who);
        }
    } else if (cmd == 303u) {
        /* ConnectPrivate (303): LdnNetworkConfig::intent_id.local_communication_id at raw + 0xA0 (total 0xC0). */
        if (in_raw_off + 0xC0u <= c_off) {
            const uint32_t lcid_off = in_raw_off + 0xA0u;
            const uint64_t cur = nx2_ldn_rd64(m + lcid_off);
            nx2_ldn_save_game_id(cur);
            const uint64_t target = nx2_ldn_connect_target();
            if (cur != target) {
                nx2_ldn_wr64(m + lcid_off, target);
                nx2_log("[ldn] %s ConnectPrivate(303) localCommunicationId %16x -> %16x\n", who, cur, target);
            }
        } else {
            nx2_log("[ldn] %s ConnectPrivate(303) unexpected raw size=%u (need >= 0xC0)\n",
                    who, (uint64_t)(c_off - in_raw_off));
        }
    }
}

static inline int nx2_ldn_parse_sfco(const uint8_t *m, int is_domain, uint32_t *sfco_off_out, uint32_t *result_out) {
    const uint32_t w0 = nx2_ldn_rd32(m);
    const uint32_t w1 = nx2_ldn_rd32(m + 4u);
    const uint32_t num_statics = (w0 >> 16) & 15u;
    const uint32_t has_special = (w1 >> 31) & 1u;

    uint32_t o = 8u;
    if (has_special) {
        if (o + 4u > 0x100u) return 0;
        const uint32_t sp = nx2_ldn_rd32(m + o);
        o += 4u;
        if (sp & 1u) o += 8u;
        o += (((sp >> 1) & 15u) + ((sp >> 5) & 15u)) * 4u;
    }
    o += num_statics * 8u;
    const uint32_t aligned = (o + 15u) & ~15u;
    const uint32_t sfco_off = is_domain ? (aligned + 16u) : aligned;
    if (sfco_off + 16u > 0x100u || nx2_ldn_rd32(m + sfco_off) != NX2_LDN_CMIF_SFCO) return 0;

    *sfco_off_out = sfco_off;
    *result_out = nx2_ldn_rd32(m + sfco_off + 8u);
    return 1;
}

static inline void nx2_ldn_after(uint8_t *m, const char *who, const Nx2LdnReq *req, uint32_t rc) {
    if (!req->active) return;

    /* restore Connect(302) input buffer */
    if (req->cmd == 302u && req->connect_buf_rewrote && req->buf) {
        nx2_ldn_wr64((uint8_t *)(uintptr_t)req->buf, req->connect_saved_lcid);
    }

    uint32_t sfco_off = 0, result = 0;
    const int has_sfco = !rc && nx2_ldn_parse_sfco(m, req->is_domain, &sfco_off, &result);

    if (req->cmd == 1u || req->cmd == 101u) {
        if (!rc && has_sfco && !result && req->buf && req->buf_size >= NX2_LDN_NETINFO_SIZE) {
            uint64_t host = 0, game = 0;
            const int rewrote = nx2_ldn_rewrite_netinfo((uint8_t *)(uintptr_t)req->buf, &host, &game);
            const uint64_t prev = __atomic_exchange_n(&g_ldn_last_info_lcid, host, __ATOMIC_RELAXED);
            if (host != prev) {
                if (rewrote) {
                    nx2_log("[ldn] GetNetworkInfo host localCommunicationId=%16x -> %16x (cmd=%u)\n",
                            host, game, (uint64_t)req->cmd);
                } else {
                    nx2_log("[ldn] GetNetworkInfo host localCommunicationId=%16x (cmd=%u)\n",
                            host, (uint64_t)req->cmd);
                }
            }
        }
        return;
    }

    if (req->cmd == 102u || req->cmd == 103u) {
        if (rc || !has_sfco || result) {
            if (__atomic_fetch_add(&g_ldn_err_logs, 1u, __ATOMIC_RELAXED) < 32u) {
                nx2_log("[ldn] %s Scan(cmd %u) failed rc=%x result=%x\n",
                        who, (uint64_t)req->cmd, (uint64_t)rc, (uint64_t)result);
            }
            return;
        }
        if (!req->buf || req->buf_size < NX2_LDN_NETINFO_SIZE) return;
        uint32_t cnt = 0;
        if (sfco_off + 20u <= 0x100u) {
            const int16_t raw_cnt = (int16_t)(nx2_ldn_rd32(m + sfco_off + 16u) & 0xFFFFu);
            if (raw_cnt > 0) cnt = (uint32_t)raw_cnt;
        }
        const uint32_t max_cnt = (uint32_t)(req->buf_size / NX2_LDN_NETINFO_SIZE);
        if (cnt > max_cnt) cnt = max_cnt;
        for (uint32_t i = 0; i < cnt; i++) {
            uint8_t *net = (uint8_t *)(uintptr_t)req->buf + (size_t)i * NX2_LDN_NETINFO_SIZE;
            uint64_t host = 0, game = 0;
            const int rewrote = nx2_ldn_rewrite_netinfo(net, &host, &game);
            const uint64_t prev = __atomic_exchange_n(&g_ldn_last_scan_host, host, __ATOMIC_RELAXED);
            if (host != prev && __atomic_fetch_add(&g_ldn_scan_found_logs, 1u, __ATOMIC_RELAXED) < 16u) {
                if (rewrote) {
                    nx2_log("[ldn] Scan found[%u] host localCommunicationId=%16x -> %16x\n",
                            (uint64_t)i, host, game);
                } else {
                    nx2_log("[ldn] Scan found[%u] host localCommunicationId=%16x\n",
                            (uint64_t)i, host);
                }
            }
        }
        return;
    }

    if (req->cmd == 202u || req->cmd == 203u) {
        nx2_log("[ldn] %s CreateNetwork(cmd %u) rc=%x result=%x\n",
                who, (uint64_t)req->cmd, (uint64_t)rc, (uint64_t)result);
        return;
    }

    if (req->cmd == 302u || req->cmd == 303u) {
        nx2_log("[ldn] %s Connect(cmd %u) rc=%x result=%x\n",
                who, (uint64_t)req->cmd, (uint64_t)rc, (uint64_t)result);
        return;
    }

    if ((!req->is_domain && req->cmd == 0u && who[5] == '\0') || req->cmd == 106u || req->cmd == 200u ||
        req->cmd == 204u || req->cmd == 300u || req->cmd == 304u || req->cmd == 400u || req->cmd == 401u ||
        req->cmd == 402u || req->cmd == 403u || req->cmd == 404u || req->cmd == 500u) {
        if (__atomic_fetch_add(&g_ldn_misc_logs, 1u, __ATOMIC_RELAXED) < 64u) {
            nx2_log("[ldn] %s cmd %u rc=%x result=%x\n",
                    who, (uint64_t)req->cmd, (uint64_t)rc, (uint64_t)result);
        }
    } else if ((rc || (has_sfco && result)) && __atomic_fetch_add(&g_ldn_err_logs, 1u, __ATOMIC_RELAXED) < 32u) {
        nx2_log("[ldn] %s cmd %u failed rc=%x result=%x\n",
                who, (uint64_t)req->cmd, (uint64_t)rc, (uint64_t)result);
    }
}
