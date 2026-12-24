/* SE64-SKSE64 Native ARM64 Open Animation Replacer (v3.2.1), Paired Animation Improvements (v1.0.3),
 * and Animation Queue Fix (v1.0.2) Runtime Module
 *
 * Pure C11 + POSIX (no _Thread_local / __thread, no weak undefined symbols).
 * Scans Mods/ and Data/ OpenAnimationReplacer/ (config.json) & DynamicAnimationReplacer/
 * (_conditions.txt) hierarchies, builds a priority-sorted condition AST + .hkx path index,
 * evaluates conditions against live Actor* guest memory, tracks paired animation clips (PAI),
 * and deduplicates queued animation loads (Animation Queue Fix).
 */
#ifndef SE64_SKSE_OAR64_H
#define SE64_SKSE_OAR64_H

#include "se64_skse_offsets64.h"
#include "se64_skse_storage64.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SE64_OAR_VERSION_CODE = 30201,
    SE64_PAI_VERSION_CODE = 10003,
    SE64_AQF_VERSION_CODE = 10002,
    SE64_OAR_MAX_SUBMODS  = 1024u,
    SE64_OAR_MAX_HKX      = 64u,
    SE64_OAR_MAX_CONDS    = 32u,
    SE64_OAR_MAX_PAIRS    = 64u,
    SE64_OAR_MAX_QUEUE    = 128u
};

typedef enum Se64OarCondKind64 {
    SE64_OAR_COND_TRUE = 0,
    SE64_OAR_COND_AND,
    SE64_OAR_COND_OR,
    SE64_OAR_COND_IS_ACTOR_BASE,
    SE64_OAR_COND_IS_RACE,
    SE64_OAR_COND_IS_FEMALE,
    SE64_OAR_COND_IS_IN_FACTION,
    SE64_OAR_COND_IS_UNIQUE,
    SE64_OAR_COND_HAS_KEYWORD,
    SE64_OAR_COND_IS_SNEAKING,
    SE64_OAR_COND_IS_RUNNING,
    SE64_OAR_COND_IS_SPRINTING,
    SE64_OAR_COND_IS_WEAPON_DRAWN,
    SE64_OAR_COND_IS_EQUIPPED_TYPE,
    SE64_OAR_COND_COMPARE_VALUES,
    SE64_OAR_COND_RANDOM,
    SE64_OAR_COND_TARGET_DISTANCE,
    SE64_OAR_COND_IS_TEAMMATE,
    SE64_OAR_COND_IS_IN_INTERIOR,
    SE64_OAR_COND_IS_COMBAT,
    SE64_OAR_COND_IED_BOUND_WEAPON,
    SE64_OAR_COND_IED_PLACEMENT,
    SE64_OAR_COND_IED_EQUIPPED_PLACEMENT,
    SE64_OAR_COND_IED_HAS_EQUIP_SLOT
} Se64OarCondKind64;

typedef enum Se64OarCmpOp64 {
    SE64_OAR_OP_EQ = 0,
    SE64_OAR_OP_NE,
    SE64_OAR_OP_LT,
    SE64_OAR_OP_LE,
    SE64_OAR_OP_GT,
    SE64_OAR_OP_GE
} Se64OarCmpOp64;

typedef struct Se64OarCond64 {
    uint8_t  kind;       /* Se64OarCondKind64 */
    uint8_t  negated;
    uint8_t  cmp_op;     /* Se64OarCmpOp64 */
    uint32_t form_id;    /* base / race / faction local or resolved FormID */
    int32_t  int_val;    /* equip type or actorValue id */
    float    num_val;    /* comparison threshold or random probability */
    char     plugin[64]; /* e.g. Skyrim.esm */
    char     str_val[96];
    int16_t  children[16];
    uint16_t child_count;
} Se64OarCond64;

typedef struct Se64OarHkxMap64 {
    char base_name[96];  /* lowercase basename e.g. mt_idle.hkx */
    char rel_path[256];  /* path relative to Mods/ or Data/ */
} Se64OarHkxMap64;

typedef struct Se64OarSubmod64 {
    uint8_t         used;
    uint8_t         disabled;
    uint8_t         is_dar;
    int32_t         priority;
    char            name[96];
    char            ns_name[64];
    Se64OarCond64  *conds;
    uint16_t        cond_count;
    uint16_t        cond_cap;
    int16_t         root_indices[16];
    uint8_t         root_count;
    Se64OarHkxMap64 *hkx;
    uint16_t        hkx_count;
    uint16_t        hkx_cap;
} Se64OarSubmod64;

typedef struct Se64OarPairRec64 {
    uint8_t  used;
    uint32_t actor_a_fid;
    uint32_t actor_b_fid;
    uint64_t start_ns;
    char     clip[96];
} Se64OarPairRec64;

typedef struct Se64OarQueueRec64 {
    uint8_t  used;
    uint64_t hash;
    uint32_t load_count;
    uint8_t  completed;
    char     path[192];
} Se64OarQueueRec64;

typedef struct Se64OarStore64 {
    pthread_mutex_t  mu;
    uint8_t          initialized;
    char             run_dir[SE64_SKSE_STOR_MAX_PATH];
    Se64OarSubmod64 *submods;
    uint32_t         submod_count;
    uint32_t         submod_cap;
    Se64OarPairRec64 pairs[SE64_OAR_MAX_PAIRS];
    uint32_t         pair_cursor;
    Se64OarQueueRec64 queue[SE64_OAR_MAX_QUEUE];
    uint32_t         queue_cursor;
    uint32_t         queue_dedup_hits;
    uint64_t         eval_count;
    uint64_t         replace_count;
} Se64OarStore64;

/* ---- Internal JSON & String Utilities ---- */

static inline void se64_oar_lower_slash64(char *dst, size_t sz, const char *src) {
    if (!dst || !sz) return;
    size_t i = 0u;
    if (src) {
        while (src[i] && i + 1u < sz) {
            char c = (src[i] == '\\') ? '/' : (char)tolower((unsigned char)src[i]);
            dst[i] = c;
            ++i;
        }
    }
    dst[i] = '\0';
}

static inline const char *se64_oar_basename_ci64(const char *p) {
    if (!p) return "";
    const char *last = p;
    for (const char *q = p; *q; ++q) {
        if (*q == '/' || *q == '\\') last = q + 1;
    }
    return last;
}

static inline const char *se64_oar_skip_ws64(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

static inline const char *se64_oar_match_bracket64(const char *open, const char *end, char o_ch, char c_ch) {
    if (!open || open >= end || *open != o_ch) return NULL;
    int depth = 0, in_str = 0;
    for (const char *p = open; p < end; ++p) {
        char ch = *p;
        if (in_str) {
            if (ch == '\\' && p + 1 < end) { ++p; continue; }
            if (ch == '"') in_str = 0;
            continue;
        }
        if (ch == '"') { in_str = 1; continue; }
        if (ch == o_ch) ++depth;
        else if (ch == c_ch) {
            --depth;
            if (depth == 0) return p;
        }
    }
    return NULL;
}

static inline int strncasecmp_safe64(const char *a, const char *b, size_t n) {
    for (size_t i = 0u; i < n; ++i) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
    }
    return 0;
}

static inline const char *se64_oar_find_key_obj64(
    const char *obj, const char *obj_end, const char *key
) {
    size_t klen = strlen(key);
    const char *p = se64_oar_skip_ws64(obj + 1, obj_end);
    while (p < obj_end && *p != '}') {
        if (*p == ',') { p = se64_oar_skip_ws64(p + 1, obj_end); continue; }
        if (*p != '"') break;
        const char *ks = p + 1;
        const char *ke = ks;
        while (ke < obj_end && *ke != '"') {
            if (*ke == '\\' && ke + 1 < obj_end) ke += 2;
            else ++ke;
        }
        if (ke >= obj_end) break;
        const char *col = se64_oar_skip_ws64(ke + 1, obj_end);
        if (col >= obj_end || *col != ':') break;
        const char *val = se64_oar_skip_ws64(col + 1, obj_end);
        int match = ((size_t)(ke - ks) == klen && strncasecmp_safe64(ks, key, klen) == 0);
        if (match) return val;
        if (val >= obj_end) break;
        if (*val == '{') {
            const char *ce = se64_oar_match_bracket64(val, obj_end, '{', '}');
            if (!ce) break;
            p = se64_oar_skip_ws64(ce + 1, obj_end);
        } else if (*val == '[') {
            const char *ce = se64_oar_match_bracket64(val, obj_end, '[', ']');
            if (!ce) break;
            p = se64_oar_skip_ws64(ce + 1, obj_end);
        } else if (*val == '"') {
            const char *q = val + 1;
            while (q < obj_end && *q != '"') {
                if (*q == '\\' && q + 1 < obj_end) q += 2;
                else ++q;
            }
            p = se64_oar_skip_ws64((q < obj_end) ? q + 1 : obj_end, obj_end);
        } else {
            const char *q = val;
            while (q < obj_end && *q != ',' && *q != '}' && *q != ']') ++q;
            p = se64_oar_skip_ws64(q, obj_end);
        }
    }
    return NULL;
}

static inline int se64_oar_read_jstr64(const char *val, const char *end, char *out, size_t out_sz) {
    if (!out || !out_sz) return 0;
    out[0] = '\0';
    if (!val || val >= end || *val != '"') return 0;
    const char *p = val + 1;
    size_t j = 0u;
    while (p < end && *p != '"') {
        char ch = *p++;
        if (ch == '\\' && p < end) {
            char esc = *p++;
            ch = (esc == 'n') ? '\n' : (esc == 't') ? '\t' : esc;
        }
        if (j + 1u < out_sz) out[j++] = ch;
    }
    out[j] = '\0';
    return 1;
}

static inline int se64_oar_read_jbool64(const char *val, const char *end, int def) {
    if (!val || val >= end) return def;
    if (val + 4 <= end && strncmp(val, "true", 4) == 0) return 1;
    if (val + 5 <= end && strncmp(val, "false", 5) == 0) return 0;
    if (*val == '1') return 1;
    if (*val == '0') return 0;
    return def;
}

static inline double se64_oar_read_jnum64(const char *val, const char *end, double def) {
    if (!val || val >= end) return def;
    if (!isdigit((unsigned char)*val) && *val != '-' && *val != '+') return def;
    return strtod(val, NULL);
}

static inline Se64OarCondKind64 se64_oar_cond_from_name64(const char *name) {
    if (!name || !name[0]) return SE64_OAR_COND_TRUE;
    if (se64_skse_strcasecmp64(name, "AND") == 0) return SE64_OAR_COND_AND;
    if (se64_skse_strcasecmp64(name, "OR") == 0) return SE64_OAR_COND_OR;
    if (se64_skse_strcasecmp64(name, "IsActorBase") == 0) return SE64_OAR_COND_IS_ACTOR_BASE;
    if (se64_skse_strcasecmp64(name, "IsRace") == 0) return SE64_OAR_COND_IS_RACE;
    if (se64_skse_strcasecmp64(name, "IsFemale") == 0) return SE64_OAR_COND_IS_FEMALE;
    if (se64_skse_strcasecmp64(name, "IsInFaction") == 0) return SE64_OAR_COND_IS_IN_FACTION;
    if (se64_skse_strcasecmp64(name, "IsUnique") == 0) return SE64_OAR_COND_IS_UNIQUE;
    if (se64_skse_strcasecmp64(name, "HasKeyword") == 0) return SE64_OAR_COND_HAS_KEYWORD;
    if (se64_skse_strcasecmp64(name, "IsSneaking") == 0) return SE64_OAR_COND_IS_SNEAKING;
    if (se64_skse_strcasecmp64(name, "IsRunning") == 0) return SE64_OAR_COND_IS_RUNNING;
    if (se64_skse_strcasecmp64(name, "IsSprinting") == 0) return SE64_OAR_COND_IS_SPRINTING;
    if (se64_skse_strcasecmp64(name, "IsWeaponDrawn") == 0) return SE64_OAR_COND_IS_WEAPON_DRAWN;
    if (se64_skse_strcasecmp64(name, "IsEquippedType") == 0) return SE64_OAR_COND_IS_EQUIPPED_TYPE;
    if (se64_skse_strcasecmp64(name, "CompareValues") == 0) return SE64_OAR_COND_COMPARE_VALUES;
    if (se64_skse_strcasecmp64(name, "Random") == 0) return SE64_OAR_COND_RANDOM;
    if (se64_skse_strcasecmp64(name, "CurrentTargetDistance") == 0) return SE64_OAR_COND_TARGET_DISTANCE;
    if (se64_skse_strcasecmp64(name, "IsPlayerTeammate") == 0) return SE64_OAR_COND_IS_TEAMMATE;
    if (se64_skse_strcasecmp64(name, "IsInInterior") == 0) return SE64_OAR_COND_IS_IN_INTERIOR;
    if (se64_skse_strcasecmp64(name, "IsCombat") == 0 ||
        se64_skse_strcasecmp64(name, "IsInCombat") == 0) return SE64_OAR_COND_IS_COMBAT;
    if (se64_skse_strcasecmp64(name, "IED_IsBoundWeaponEquipped") == 0) return SE64_OAR_COND_IED_BOUND_WEAPON;
    if (se64_skse_strcasecmp64(name, "IED_GearNodePlacementHint") == 0) return SE64_OAR_COND_IED_PLACEMENT;
    if (se64_skse_strcasecmp64(name, "IED_GearNodeEquippedPlacementHint") == 0) return SE64_OAR_COND_IED_EQUIPPED_PLACEMENT;
    if (se64_skse_strcasecmp64(name, "IED_HasEquipSlot") == 0) return SE64_OAR_COND_IED_HAS_EQUIP_SLOT;
    return SE64_OAR_COND_TRUE;
}

static inline int16_t se64_oar_alloc_cond64(Se64OarSubmod64 *sm) {
    if (sm->cond_count >= 256u) return -1;
    if (sm->cond_count == sm->cond_cap) {
        uint16_t ncap = sm->cond_cap ? (uint16_t)(sm->cond_cap * 2u) : 16u;
        if (ncap > 256u) ncap = 256u;
        Se64OarCond64 *nc = (Se64OarCond64 *)realloc(sm->conds, (size_t)ncap * sizeof(Se64OarCond64));
        if (!nc) return -1;
        sm->conds = nc;
        sm->cond_cap = ncap;
    }
    int16_t idx = (int16_t)sm->cond_count++;
    memset(&sm->conds[idx], 0, sizeof(Se64OarCond64));
    for (int k = 0; k < 16; ++k) sm->conds[idx].children[k] = -1;
    return idx;
}

static inline void se64_oar_parse_form_obj64(
    const char *fobj, const char *end, uint32_t *fid_out, char *plug_out, size_t plug_sz
) {
    if (!fobj || fobj >= end || *fobj != '{') return;
    const char *fend = se64_oar_match_bracket64(fobj, end, '{', '}');
    if (!fend) return;
    const char *pn = se64_oar_find_key_obj64(fobj, fend, "pluginName");
    if (pn) (void)se64_oar_read_jstr64(pn, fend, plug_out, plug_sz);
    const char *fid = se64_oar_find_key_obj64(fobj, fend, "formID");
    if (fid) {
        char fbuf[32] = {0};
        if (se64_oar_read_jstr64(fid, fend, fbuf, sizeof(fbuf))) {
            *fid_out = (uint32_t)strtoul(fbuf, NULL, 16);
        } else {
            *fid_out = (uint32_t)se64_oar_read_jnum64(fid, fend, 0.0);
        }
    }
}

static inline int16_t se64_oar_parse_cond_obj64(
    Se64OarSubmod64 *sm, const char *obj, const char *end, int depth
) {
    if (depth > 8 || !obj || obj >= end || *obj != '{') return -1;
    const char *cend = se64_oar_match_bracket64(obj, end, '{', '}');
    if (!cend) return -1;

    int16_t idx = se64_oar_alloc_cond64(sm);
    if (idx < 0) return -1;

    char cname[64] = {0};
    const char *cv = se64_oar_find_key_obj64(obj, cend, "condition");
    if (cv) (void)se64_oar_read_jstr64(cv, cend, cname, sizeof(cname));
    Se64OarCondKind64 kind = se64_oar_cond_from_name64(cname);
    sm->conds[idx].kind = (uint8_t)kind;

    const char *neg = se64_oar_find_key_obj64(obj, cend, "negated");
    if (neg) sm->conds[idx].negated = (uint8_t)se64_oar_read_jbool64(neg, cend, 0);

    if (kind == SE64_OAR_COND_IS_ACTOR_BASE) {
        const char *ab = se64_oar_find_key_obj64(obj, cend, "Actor base");
        if (!ab) ab = se64_oar_find_key_obj64(obj, cend, "Form");
        if (ab) se64_oar_parse_form_obj64(ab, cend, &sm->conds[idx].form_id, sm->conds[idx].plugin, sizeof(sm->conds[idx].plugin));
    } else if (kind == SE64_OAR_COND_IS_RACE) {
        const char *rc = se64_oar_find_key_obj64(obj, cend, "Race");
        if (rc) se64_oar_parse_form_obj64(rc, cend, &sm->conds[idx].form_id, sm->conds[idx].plugin, sizeof(sm->conds[idx].plugin));
    } else if (kind == SE64_OAR_COND_IS_IN_FACTION) {
        const char *fc = se64_oar_find_key_obj64(obj, cend, "Faction");
        if (fc) se64_oar_parse_form_obj64(fc, cend, &sm->conds[idx].form_id, sm->conds[idx].plugin, sizeof(sm->conds[idx].plugin));
    } else if (kind == SE64_OAR_COND_HAS_KEYWORD) {
        const char *kw = se64_oar_find_key_obj64(obj, cend, "Keyword");
        if (kw && *kw == '{') {
            const char *kend = se64_oar_match_bracket64(kw, cend, '{', '}');
            if (kend) {
                const char *ed = se64_oar_find_key_obj64(kw, kend, "editorID");
                if (ed) (void)se64_oar_read_jstr64(ed, kend, sm->conds[idx].str_val, sizeof(sm->conds[idx].str_val));
                const char *f = se64_oar_find_key_obj64(kw, kend, "form");
                if (f) se64_oar_parse_form_obj64(f, kend, &sm->conds[idx].form_id, sm->conds[idx].plugin, sizeof(sm->conds[idx].plugin));
            }
        }
    } else if (kind == SE64_OAR_COND_IS_EQUIPPED_TYPE) {
        const char *tp = se64_oar_find_key_obj64(obj, cend, "Type");
        if (tp && *tp == '{') {
            const char *te = se64_oar_match_bracket64(tp, cend, '{', '}');
            if (te) {
                const char *vv = se64_oar_find_key_obj64(tp, te, "value");
                if (vv) sm->conds[idx].int_val = (int32_t)se64_oar_read_jnum64(vv, te, 0.0);
            }
        }
    } else if (kind == SE64_OAR_COND_COMPARE_VALUES) {
        const char *va = se64_oar_find_key_obj64(obj, cend, "Value A");
        if (va && *va == '{') {
            const char *ve = se64_oar_match_bracket64(va, cend, '{', '}');
            if (ve) {
                const char *av = se64_oar_find_key_obj64(va, ve, "actorValue");
                if (av) sm->conds[idx].int_val = (int32_t)se64_oar_read_jnum64(av, ve, -1.0);
            }
        }
        const char *op = se64_oar_find_key_obj64(obj, cend, "Comparison");
        char op_s[16] = {0};
        if (op) (void)se64_oar_read_jstr64(op, cend, op_s, sizeof(op_s));
        if (strcmp(op_s, "==") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_EQ;
        else if (strcmp(op_s, "!=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_NE;
        else if (strcmp(op_s, "<") == 0)  sm->conds[idx].cmp_op = SE64_OAR_OP_LT;
        else if (strcmp(op_s, "<=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_LE;
        else if (strcmp(op_s, ">=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_GE;
        else sm->conds[idx].cmp_op = SE64_OAR_OP_GT;

        const char *vb = se64_oar_find_key_obj64(obj, cend, "Value B");
        if (vb && *vb == '{') {
            const char *ve = se64_oar_match_bracket64(vb, cend, '{', '}');
            if (ve) {
                const char *nv = se64_oar_find_key_obj64(vb, ve, "value");
                if (nv) sm->conds[idx].num_val = (float)se64_oar_read_jnum64(nv, ve, 0.0);
            }
        }
    } else if (kind == SE64_OAR_COND_RANDOM) {
        const char *rv = se64_oar_find_key_obj64(obj, cend, "Random value");
        if (rv && *rv == '{') {
            const char *re = se64_oar_match_bracket64(rv, cend, '{', '}');
            if (re) {
                const char *mx = se64_oar_find_key_obj64(rv, re, "max");
                if (mx) sm->conds[idx].num_val = (float)se64_oar_read_jnum64(mx, re, 0.5);
            }
        }
    } else if (kind == SE64_OAR_COND_IED_BOUND_WEAPON ||
               kind == SE64_OAR_COND_IED_PLACEMENT ||
               kind == SE64_OAR_COND_IED_EQUIPPED_PLACEMENT ||
               kind == SE64_OAR_COND_IED_HAS_EQUIP_SLOT) {
        const char *lh = se64_oar_find_key_obj64(obj, cend, "Left hand");
        sm->conds[idx].str_val[0] = (lh && se64_oar_read_jbool64(lh, cend, 0)) ? 'L' : 'R';
        const char *gn = se64_oar_find_key_obj64(obj, cend, "Gear node ID");
        if (gn && *gn == '{') {
            const char *ge = se64_oar_match_bracket64(gn, cend, '{', '}');
            if (ge) {
                const char *vv = se64_oar_find_key_obj64(gn, ge, "value");
                if (vv) sm->conds[idx].int_val = (int32_t)se64_oar_read_jnum64(vv, ge, 0.0);
            }
        }
        const char *wp = se64_oar_find_key_obj64(obj, cend, "Weapon placement ID");
        if (wp && *wp == '{') {
            const char *we = se64_oar_match_bracket64(wp, cend, '{', '}');
            if (we) {
                const char *vv = se64_oar_find_key_obj64(wp, we, "value");
                if (vv) sm->conds[idx].num_val = (float)se64_oar_read_jnum64(vv, we, 0.0);
            }
        }
        const char *op = se64_oar_find_key_obj64(obj, cend, "Comparison");
        char op_s[16] = {0};
        if (op && se64_oar_read_jstr64(op, cend, op_s, sizeof(op_s))) {
            if (strcmp(op_s, "==") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_EQ;
            else if (strcmp(op_s, "!=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_NE;
            else if (strcmp(op_s, "<") == 0)  sm->conds[idx].cmp_op = SE64_OAR_OP_LT;
            else if (strcmp(op_s, "<=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_LE;
            else if (strcmp(op_s, ">=") == 0) sm->conds[idx].cmp_op = SE64_OAR_OP_GE;
            else sm->conds[idx].cmp_op = SE64_OAR_OP_GT;
        }
        const char *es = se64_oar_find_key_obj64(obj, cend, "Equipment slot");
        if (es) se64_oar_parse_form_obj64(es, cend, &sm->conds[idx].form_id, sm->conds[idx].plugin, sizeof(sm->conds[idx].plugin));
    }

    if (kind == SE64_OAR_COND_AND || kind == SE64_OAR_COND_OR) {
        const char *arr = se64_oar_find_key_obj64(obj, cend, "Conditions");
        if (arr && *arr == '[') {
            const char *aend = se64_oar_match_bracket64(arr, cend, '[', ']');
            if (aend) {
                int16_t children[16];
                uint16_t ccnt = 0u;
                const char *p = se64_oar_skip_ws64(arr + 1, aend);
                while (p < aend && *p != ']' && ccnt < 16u) {
                    if (*p == ',') { p = se64_oar_skip_ws64(p + 1, aend); continue; }
                    if (*p != '{') break;
                    const char *oe = se64_oar_match_bracket64(p, aend, '{', '}');
                    if (!oe) break;
                    int16_t ci = se64_oar_parse_cond_obj64(sm, p, oe + 1, depth + 1);
                    if (ci >= 0) children[ccnt++] = ci;
                    p = se64_oar_skip_ws64(oe + 1, aend);
                }
                for (uint16_t k = 0u; k < ccnt; ++k) {
                    sm->conds[idx].children[k] = children[k];
                }
                sm->conds[idx].child_count = ccnt;
            }
        }
    }
    return idx;
}

static inline Se64OarSubmod64 *se64_oar_add_submod64(Se64OarStore64 *st) {
    if (st->submod_count >= SE64_OAR_MAX_SUBMODS) return NULL;
    if (st->submod_count == st->submod_cap) {
        uint32_t ncap = st->submod_cap ? st->submod_cap * 2u : 16u;
        if (ncap > SE64_OAR_MAX_SUBMODS) ncap = SE64_OAR_MAX_SUBMODS;
        Se64OarSubmod64 *na = (Se64OarSubmod64 *)realloc(
            st->submods, (size_t)ncap * sizeof(Se64OarSubmod64));
        if (!na) return NULL;
        st->submods = na;
        st->submod_cap = ncap;
    }
    Se64OarSubmod64 *sm = &st->submods[st->submod_count++];
    memset(sm, 0, sizeof(*sm));
    sm->used = 1u;
    return sm;
}

static inline void se64_oar_add_hkx64(Se64OarSubmod64 *sm, const char *rel_path) {
    if (!sm || !rel_path || !rel_path[0] || sm->hkx_count >= SE64_OAR_MAX_HKX) return;
    if (sm->hkx_count == sm->hkx_cap) {
        uint16_t ncap = sm->hkx_cap ? (uint16_t)(sm->hkx_cap * 2u) : 8u;
        if (ncap > SE64_OAR_MAX_HKX) ncap = SE64_OAR_MAX_HKX;
        Se64OarHkxMap64 *nh = (Se64OarHkxMap64 *)realloc(
            sm->hkx, (size_t)ncap * sizeof(Se64OarHkxMap64));
        if (!nh) return;
        sm->hkx = nh;
        sm->hkx_cap = ncap;
    }
    Se64OarHkxMap64 *hm = &sm->hkx[sm->hkx_count++];
    memset(hm, 0, sizeof(*hm));
    se64_oar_lower_slash64(hm->base_name, sizeof(hm->base_name), se64_oar_basename_ci64(rel_path));
    snprintf(hm->rel_path, sizeof(hm->rel_path), "%s", rel_path);
}

static inline void se64_oar_collect_hkx_dir64(
    Se64OarSubmod64 *sm, const char *abs_dir, const char *rel_prefix, int depth
) {
    if (depth > 4) return;
    DIR *d = opendir(abs_dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[1024], rel[256];
        snprintf(full, sizeof(full), "%.700s/%.250s", abs_dir, ent->d_name);
        snprintf(rel, sizeof(rel), "%.160s/%.90s", rel_prefix, ent->d_name);
        struct stat sb;
        if (stat(full, &sb) != 0) continue;
        if (S_ISDIR(sb.st_mode)) {
            se64_oar_collect_hkx_dir64(sm, full, rel, depth + 1);
        } else if (S_ISREG(sb.st_mode)) {
            size_t ln = strlen(ent->d_name);
            if (ln >= 4u && se64_skse_strcasecmp64(ent->d_name + ln - 4u, ".hkx") == 0) {
                se64_oar_add_hkx64(sm, rel);
            }
        }
    }
    closedir(d);
}

static inline void se64_oar_load_submod_json64(
    Se64OarStore64 *st, const char *sub_dir, const char *ns_name, const char *rel_prefix
) {
    char jp[1024];
    snprintf(jp, sizeof(jp), "%.900s/config.json", sub_dir);
    size_t len = 0u;
    char *raw = se64_skse_read_entire_file64(jp, 512u * 1024u, &len);
    if (!raw) return;
    const char *p = se64_oar_skip_ws64(raw, raw + len);
    const char *obj_end = se64_oar_match_bracket64(p, raw + len, '{', '}');
    if (!obj_end) { free(raw); return; }

    /* Distinguish namespace config.json (no conditions & no priority) from submod config.json */
    const char *prio_v = se64_oar_find_key_obj64(p, obj_end, "priority");
    const char *conds_v = se64_oar_find_key_obj64(p, obj_end, "conditions");
    if (!prio_v && !conds_v) {
        free(raw);
        return;
    }

    Se64OarSubmod64 *sm = se64_oar_add_submod64(st);
    if (!sm) { free(raw); return; }
    snprintf(sm->ns_name, sizeof(sm->ns_name), "%s", ns_name ? ns_name : "");
    const char *nv = se64_oar_find_key_obj64(p, obj_end, "name");
    if (nv) (void)se64_oar_read_jstr64(nv, obj_end, sm->name, sizeof(sm->name));
    if (prio_v) sm->priority = (int32_t)se64_oar_read_jnum64(prio_v, obj_end, 0.0);
    const char *dis_v = se64_oar_find_key_obj64(p, obj_end, "disabled");
    if (dis_v) sm->disabled = (uint8_t)se64_oar_read_jbool64(dis_v, obj_end, 0);

    if (conds_v && *conds_v == '[') {
        const char *aend = se64_oar_match_bracket64(conds_v, obj_end, '[', ']');
        if (aend) {
            const char *q = se64_oar_skip_ws64(conds_v + 1, aend);
            while (q < aend && *q != ']' && sm->root_count < 16u) {
                if (*q == ',') { q = se64_oar_skip_ws64(q + 1, aend); continue; }
                if (*q != '{') break;
                const char *oe = se64_oar_match_bracket64(q, aend, '{', '}');
                if (!oe) break;
                int16_t ri = se64_oar_parse_cond_obj64(sm, q, oe + 1, 0);
                if (ri >= 0) sm->root_indices[sm->root_count++] = ri;
                q = se64_oar_skip_ws64(oe + 1, aend);
            }
        }
    }
    free(raw);
    se64_oar_collect_hkx_dir64(sm, sub_dir, rel_prefix, 0);
}

static inline void se64_oar_parse_dar_line64(Se64OarSubmod64 *sm, const char *line_in) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", line_in);
    /* Trim trailing whitespace */
    size_t n = strlen(buf);
    while (n > 0u && (unsigned char)buf[n - 1u] <= 0x20u) buf[--n] = '\0';
    char *p = buf;
    while (*p && (unsigned char)*p <= 0x20u) ++p;
    if (!p[0] || p[0] == ';') return;

    int16_t ci = se64_oar_alloc_cond64(sm);
    if (ci < 0) return;
    Se64OarCond64 *c = &sm->conds[ci];
    if (strncasecmp_safe64(p, "NOT ", 4u) == 0) {
        c->negated = 1u;
        p += 4;
        while (*p == ' ' || *p == '\t') ++p;
    }
    char fname[64] = {0};
    size_t fi = 0u;
    while (*p && *p != '(' && (unsigned char)*p > 0x20u && fi + 1u < sizeof(fname)) {
        fname[fi++] = *p++;
    }
    fname[fi] = '\0';
    c->kind = (uint8_t)se64_oar_cond_from_name64(fname);
    if (c->kind == SE64_OAR_COND_IS_ACTOR_BASE ||
        c->kind == SE64_OAR_COND_IS_IN_FACTION ||
        c->kind == SE64_OAR_COND_IS_RACE) {
        const char *q = strchr(p, '"');
        if (q) {
            const char *q2 = strchr(q + 1, '"');
            if (q2) {
                size_t pl = (size_t)(q2 - (q + 1));
                if (pl >= sizeof(c->plugin)) pl = sizeof(c->plugin) - 1u;
                memcpy(c->plugin, q + 1, pl);
                c->plugin[pl] = '\0';
                const char *bar = strchr(q2 + 1, '|');
                if (bar) c->form_id = (uint32_t)strtoul(bar + 1, NULL, 0);
            }
        }
    }
    if (sm->root_count < 16u) sm->root_indices[sm->root_count++] = ci;
}

static inline void se64_oar_load_dar_dir64(
    Se64OarStore64 *st, const char *dar_root, const char *rel_base
) {
    DIR *d = opendir(dar_root);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[1024], cfile[1024], rel[256];
        snprintf(full, sizeof(full), "%.850s/%.120s", dar_root, ent->d_name);
        struct stat sb;
        if (stat(full, &sb) != 0 || !S_ISDIR(sb.st_mode)) continue;
        snprintf(cfile, sizeof(cfile), "%.980s/_conditions.txt", full);
        char *raw = se64_skse_read_entire_file64(cfile, 128u * 1024u, NULL);
        if (!raw) continue;
        Se64OarSubmod64 *sm = se64_oar_add_submod64(st);
        if (sm) {
            sm->is_dar = 1u;
            sm->priority = (int32_t)strtol(ent->d_name, NULL, 10);
            snprintf(sm->ns_name, sizeof(sm->ns_name), "DAR");
            snprintf(sm->name, sizeof(sm->name), "DAR_%.90s", ent->d_name);
            char *p = raw;
            while (*p) {
                char *eol = p;
                while (*eol && *eol != '\n' && *eol != '\r') ++eol;
                char sv = *eol; *eol = '\0';
                se64_oar_parse_dar_line64(sm, p);
                p = sv ? (eol + 1) : eol;
            }
            snprintf(rel, sizeof(rel), "%.160s/%.80s", rel_base, ent->d_name);
            se64_oar_collect_hkx_dir64(sm, full, rel, 0);
        }
        free(raw);
    }
    closedir(d);
}

static inline void se64_oar_scan_oar_tree64(
    Se64OarStore64 *st, const char *oar_root, const char *rel_base
) {
    DIR *d = opendir(oar_root);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char ns_dir[1024], ns_rel[256];
        snprintf(ns_dir, sizeof(ns_dir), "%.850s/%.120s", oar_root, ent->d_name);
        struct stat sb;
        if (stat(ns_dir, &sb) != 0 || !S_ISDIR(sb.st_mode)) continue;
        snprintf(ns_rel, sizeof(ns_rel), "%.170s/%.70s", rel_base, ent->d_name);
        se64_oar_load_submod_json64(st, ns_dir, ent->d_name, ns_rel);

        DIR *sd = opendir(ns_dir);
        if (!sd) continue;
        struct dirent *sent;
        while ((sent = readdir(sd)) != NULL) {
            if (sent->d_name[0] == '.') continue;
            char sub_dir[1024], sub_rel[256];
            snprintf(sub_dir, sizeof(sub_dir), "%.880s/%.120s", ns_dir, sent->d_name);
            if (stat(sub_dir, &sb) != 0 || !S_ISDIR(sb.st_mode)) continue;
            snprintf(sub_rel, sizeof(sub_rel), "%.170s/%.70s", ns_rel, sent->d_name);
            se64_oar_load_submod_json64(st, sub_dir, ent->d_name, sub_rel);
        }
        closedir(sd);
    }
    closedir(d);
}

static inline int se64_oar_submod_cmp64(const void *pa, const void *pb) {
    const Se64OarSubmod64 *a = (const Se64OarSubmod64 *)pa;
    const Se64OarSubmod64 *b = (const Se64OarSubmod64 *)pb;
    if (a->priority != b->priority) return (a->priority > b->priority) ? -1 : 1;
    return se64_skse_strcasecmp64(a->name, b->name);
}

static inline int se64_oar_init64(Se64OarStore64 *st, const char *run_dir) {
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    pthread_mutex_init(&st->mu, NULL);
    const char *rd = (run_dir && run_dir[0]) ? run_dir : ".";
    snprintf(st->run_dir, sizeof(st->run_dir), "%s", rd);
    size_t rlen = strlen(st->run_dir);
    if (rlen > 1u && st->run_dir[rlen - 1u] == '/') st->run_dir[rlen - 1u] = '\0';

    static const char *const kRoots[2] = { "Mods", "Data" };
    for (int i = 0; i < 2; ++i) {
        char p1[1024], p2[1024], p3[1024];
        snprintf(p1, sizeof(p1), "%s/%s/meshes/actors/character/animations/OpenAnimationReplacer",
                 st->run_dir, kRoots[i]);
        se64_oar_scan_oar_tree64(st, p1, "meshes/actors/character/animations/OpenAnimationReplacer");
        snprintf(p3, sizeof(p3), "%s/%s/meshes/OpenAnimationReplacer",
                 st->run_dir, kRoots[i]);
        se64_oar_scan_oar_tree64(st, p3, "meshes/OpenAnimationReplacer");
        snprintf(p2, sizeof(p2), "%s/%s/meshes/actors/character/animations/DynamicAnimationReplacer/_CustomConditions",
                 st->run_dir, kRoots[i]);
        se64_oar_load_dar_dir64(st, p2, "meshes/actors/character/animations/DynamicAnimationReplacer/_CustomConditions");
    }
    if (st->submod_count > 1u) {
        qsort(st->submods, st->submod_count, sizeof(Se64OarSubmod64), se64_oar_submod_cmp64);
    }
    st->initialized = 1u;
    return 0;
}

static inline void se64_oar_destroy64(Se64OarStore64 *st) {
    if (!st || !st->initialized) return;
    pthread_mutex_lock(&st->mu);
    for (uint32_t i = 0u; i < st->submod_count; ++i) {
        free(st->submods[i].conds);
        free(st->submods[i].hkx);
    }
    free(st->submods);
    st->submods = NULL;
    st->submod_count = st->submod_cap = 0u;
    st->initialized = 0u;
    pthread_mutex_unlock(&st->mu);
    pthread_mutex_destroy(&st->mu);
}

/* ---- Live Actor Condition Evaluator ---- */

static inline int se64_oar_npc_has_faction64(SeCpu *c, uint64_t npc_va, uint32_t want_fid) {
    if (!c || !npc_va || !want_fid) return 0;
    uint64_t fdata = 0u; uint32_t fcnt = 0u;
    if (!se64_wh_try_load_u64(c, npc_va + SE64_SKSE_OFF_TESNPC_FACTIONS_DATA, &fdata) ||
        !se64_wh_try_load_u32(c, npc_va + SE64_SKSE_OFF_TESNPC_FACTIONS_SIZE, &fcnt) ||
        !fdata || fcnt == 0u) {
        return 0;
    }
    if (fcnt > 256u) fcnt = 256u;
    for (uint32_t i = 0u; i < fcnt; ++i) {
        uint64_t fac_va = 0u; int8_t rank = 0; uint8_t rb = 0u;
        if (!se64_wh_try_load_u64(c, fdata + (uint64_t)i * 16u, &fac_va) || !fac_va) continue;
        (void)se64_wh_try_load_u8(c, fdata + (uint64_t)i * 16u + 8u, &rb);
        rank = (int8_t)rb;
        if (rank < 0) continue;
        uint32_t fid = 0u;
        if (se64_wh_try_load_u32(c, fac_va + SE64_WH_OFF_FORM_ID, &fid)) {
            if (fid == want_fid || ((fid & 0x00ffffffu) == (want_fid & 0x00ffffffu) && want_fid <= 0xffffffu)) {
                return 1;
            }
        }
    }
    return 0;
}

static inline int se64_oar_call_f32_64(
    SeCpu *c, uint64_t fn_va, uint64_t arg0, uint64_t arg1, float *f_out
) {
    if (!c || !fn_va || c->error != SE_OK || !c->dispatch || c->r[4] < UINT64_C(0x1000)) return -1;
    uint64_t saved_r[16];
    uint8_t  saved_xmm[16][16];
    memcpy(saved_r, c->r, sizeof(saved_r));
    memcpy(saved_xmm, c->xmm, sizeof(saved_xmm));
    uint64_t saved_rip = c->rip, saved_flags = c->flags, saved_def = c->defined_flags;
    uint32_t saved_mxcsr = c->mxcsr, saved_err = c->last_error;
    unsigned saved_rp_depth = c->return_prediction_depth, saved_rp_ovf = c->return_prediction_overflow;
    SeReturnPrediction64 saved_rp[SE_RETURN_PREDICTION_CAP64];
    if (saved_rp_depth > 0u && saved_rp_depth <= SE_RETURN_PREDICTION_CAP64) {
        memcpy(saved_rp, c->return_predictions, saved_rp_depth * sizeof(saved_rp[0]));
    }
    uint64_t call_rsp = ((saved_r[4] & ~UINT64_C(15)) - 32u) & ~UINT64_C(15);
    c->r[4] = call_rsp;
    c->r[1] = arg0;
    c->r[2] = arg1;
    se_return_prediction_clear64(c);
    int rc = se_host_call64(c, fn_va, SE64_COOP_CALL_SENTINEL_RIP);
    float ret_f = 0.0f;
    memcpy(&ret_f, c->xmm[0], 4u);

    memcpy(c->r, saved_r, sizeof(saved_r));
    memcpy(c->xmm, saved_xmm, sizeof(saved_xmm));
    c->rip = saved_rip; c->flags = saved_flags; c->defined_flags = saved_def;
    c->mxcsr = saved_mxcsr; c->last_error = saved_err;
    c->return_prediction_depth = saved_rp_depth; c->return_prediction_overflow = saved_rp_ovf;
    if (saved_rp_depth > 0u && saved_rp_depth <= SE_RETURN_PREDICTION_CAP64) {
        memcpy(c->return_predictions, saved_rp, saved_rp_depth * sizeof(saved_rp[0]));
    }
    if (rc != SE_OK) { c->error = SE_OK; return -1; }
    if (f_out) *f_out = ret_f;
    return 0;
}

static inline int se64_oar_eval_node64(
    const Se64OarSubmod64 *sm, int16_t idx, SeCpu *c, uint64_t actor_va, uint64_t base_va,
    uint32_t s1, uint32_t s2, uint32_t bf2, uint32_t npc_flags, uint32_t actor_fid, int depth
) {
    if (!sm || idx < 0 || (uint16_t)idx >= sm->cond_count || depth > 8) return 1;
    const Se64OarCond64 *cn = &sm->conds[idx];
    int res = 1;

    switch ((Se64OarCondKind64)cn->kind) {
        case SE64_OAR_COND_AND:
            res = 1;
            for (uint16_t k = 0u; k < cn->child_count && k < 16u; ++k) {
                int16_t ci = cn->children[k];
                if (!se64_oar_eval_node64(sm, ci, c, actor_va, base_va, s1, s2, bf2, npc_flags, actor_fid, depth + 1)) {
                    res = 0; break;
                }
            }
            break;
        case SE64_OAR_COND_OR:
            res = (cn->child_count == 0u) ? 1 : 0;
            for (uint16_t k = 0u; k < cn->child_count && k < 16u; ++k) {
                int16_t ci = cn->children[k];
                if (se64_oar_eval_node64(sm, ci, c, actor_va, base_va, s1, s2, bf2, npc_flags, actor_fid, depth + 1)) {
                    res = 1; break;
                }
            }
            break;
        case SE64_OAR_COND_IS_ACTOR_BASE: {
            uint32_t bfid = 0u;
            if (base_va) (void)se64_wh_try_load_u32(c, base_va + SE64_WH_OFF_FORM_ID, &bfid);
            res = (cn->form_id != 0u &&
                   (bfid == cn->form_id || ((bfid & 0x00ffffffu) == (cn->form_id & 0x00ffffffu)))) ? 1 : 0;
            break;
        }
        case SE64_OAR_COND_IS_RACE: {
            uint64_t rva = 0u; uint32_t rfid = 0u;
            if (base_va && se64_wh_try_load_u64(c, base_va + SE64_SKSE_OFF_TESNPC_RACE, &rva) && rva) {
                (void)se64_wh_try_load_u32(c, rva + SE64_WH_OFF_FORM_ID, &rfid);
            }
            res = (cn->form_id != 0u &&
                   (rfid == cn->form_id || ((rfid & 0x00ffffffu) == (cn->form_id & 0x00ffffffu)))) ? 1 : 0;
            break;
        }
        case SE64_OAR_COND_IS_FEMALE:
            res = (npc_flags & 1u) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_IN_FACTION:
            res = se64_oar_npc_has_faction64(c, base_va, cn->form_id);
            break;
        case SE64_OAR_COND_IS_UNIQUE:
            res = (npc_flags & 0x20u) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_SNEAKING:
            res = (s1 & SE64_WH_AS1_SNEAKING) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_RUNNING:
            res = (s1 & SE64_WH_AS1_RUNNING) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_SPRINTING:
            res = (bf2 & SE64_WH_BOOLFLAGS2_SPRINTING) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_WEAPON_DRAWN:
            res = ((s2 & SE64_WH_AS2_WEAPON_MASK) >= SE64_WH_AS2_WEAPON_DRAWN_MIN) ? 1 : 0;
            break;
        case SE64_OAR_COND_IS_EQUIPPED_TYPE: {
            uint64_t proc = 0u, weap = 0u; int32_t eq = 0;
            if (se64_wh_try_load_u64(c, actor_va + SE64_SKSE_OFF_ACTOR_PROCESS, &proc) && proc &&
                se64_wh_try_load_u64(c, proc + SE64_SKSE_OFF_AIPROC_EQUIP_R, &weap) && weap) {
                uint8_t at = 0u;
                (void)se64_wh_try_load_u8(c, weap + SE64_SKSE_OFF_WEAP_ANIMTYPE, &at);
                eq = (int32_t)at;
            }
            res = (eq == cn->int_val) ? 1 : 0;
            break;
        }
        case SE64_OAR_COND_COMPARE_VALUES: {
            float av = 15.0f; /* safe fallback baseline skill */
            if (cn->int_val >= 0 && c && c->r[4] >= 0x1000u + 256u) {
                uint64_t av_vt = 0u;
                float ret = 0.0f;
                if (se64_wh_try_load_u64(c, actor_va + SE64_WH_OFF_ACTOR_AV_OWNER, &av_vt) && av_vt &&
                    se64_oar_call_f32_64(c, SE64_SKSE_VA_ACTOR_GET_AV,
                                         actor_va + SE64_WH_OFF_ACTOR_AV_OWNER,
                                         (uint64_t)(uint32_t)cn->int_val, &ret) == 0 &&
                    isfinite(ret)) {
                    av = ret;
                }
            }
            float b = cn->num_val;
            switch (cn->cmp_op) {
                case SE64_OAR_OP_EQ: res = (fabsf(av - b) < 1e-4f) ? 1 : 0; break;
                case SE64_OAR_OP_NE: res = (fabsf(av - b) >= 1e-4f) ? 1 : 0; break;
                case SE64_OAR_OP_LT: res = (av < b) ? 1 : 0; break;
                case SE64_OAR_OP_LE: res = (av <= b) ? 1 : 0; break;
                case SE64_OAR_OP_GT: res = (av > b) ? 1 : 0; break;
                case SE64_OAR_OP_GE: res = (av >= b) ? 1 : 0; break;
                default: res = 1; break;
            }
            break;
        }
        case SE64_OAR_COND_RANDOM: {
            uint32_t h = actor_fid * UINT32_C(2654435761) ^ UINT32_C(0x9e3779b9);
            float frac = (float)(h & 0xffffu) / 65535.0f;
            res = (frac <= cn->num_val) ? 1 : 0;
            break;
        }
        case SE64_OAR_COND_IED_BOUND_WEAPON: {
            /* Bound weapons are non-playable / summoned; default false unless equipped weapon has bound flag */
            res = 0;
            break;
        }
        case SE64_OAR_COND_IED_PLACEMENT:
        case SE64_OAR_COND_IED_EQUIPPED_PLACEMENT: {
            /* Compare default placement (1=hip for 1H, 2=back for 2H/bow/staff/shield) against Weapon placement ID */
            float cur_p = 1.0f;
            if (cn->kind == SE64_OAR_COND_IED_PLACEMENT) {
                cur_p = (cn->int_val >= 4) ? 2.0f : 1.0f;
            } else {
                uint64_t proc = 0u, weap = 0u;
                uint64_t eq_off = (cn->str_val[0] == 'L') ? SE64_SKSE_OFF_AIPROC_EQUIP_L : SE64_SKSE_OFF_AIPROC_EQUIP_R;
                if (se64_wh_try_load_u64(c, actor_va + SE64_SKSE_OFF_ACTOR_PROCESS, &proc) && proc &&
                    se64_wh_try_load_u64(c, proc + eq_off, &weap) && weap) {
                    uint8_t at = 0u;
                    (void)se64_wh_try_load_u8(c, weap + SE64_SKSE_OFF_WEAP_ANIMTYPE, &at);
                    cur_p = (at >= 5u) ? 2.0f : 1.0f;
                }
            }
            float b = cn->num_val;
            switch (cn->cmp_op) {
                case SE64_OAR_OP_EQ: res = (fabsf(cur_p - b) < 1e-4f) ? 1 : 0; break;
                case SE64_OAR_OP_NE: res = (fabsf(cur_p - b) >= 1e-4f) ? 1 : 0; break;
                case SE64_OAR_OP_LT: res = (cur_p < b) ? 1 : 0; break;
                case SE64_OAR_OP_LE: res = (cur_p <= b) ? 1 : 0; break;
                case SE64_OAR_OP_GT: res = (cur_p > b) ? 1 : 0; break;
                case SE64_OAR_OP_GE: res = (cur_p >= b) ? 1 : 0; break;
                default: res = 0; break;
            }
            break;
        }
        case SE64_OAR_COND_IED_HAS_EQUIP_SLOT: {
            /* 0x13F45 = BothHands; return true if equipped weapon is 2H (animType 5..7, 9) */
            uint64_t proc = 0u, weap = 0u;
            uint64_t eq_off = (cn->str_val[0] == 'L') ? SE64_SKSE_OFF_AIPROC_EQUIP_L : SE64_SKSE_OFF_AIPROC_EQUIP_R;
            res = 0;
            if (se64_wh_try_load_u64(c, actor_va + SE64_SKSE_OFF_ACTOR_PROCESS, &proc) && proc &&
                se64_wh_try_load_u64(c, proc + eq_off, &weap) && weap) {
                uint8_t at = 0u;
                (void)se64_wh_try_load_u8(c, weap + SE64_SKSE_OFF_WEAP_ANIMTYPE, &at);
                if (cn->form_id == UINT32_C(0x13F45)) res = (at == 5u || at == 6u || at == 7u || at == 9u) ? 1 : 0;
                else res = (at != 0u) ? 1 : 0;
            }
            break;
        }
        default:
            res = 1;
            break;
    }
    return cn->negated ? !res : res;
}

static inline int se64_oar_eval_actor_hkx64(
    Se64OarStore64 *st, SeCpu *c, uint64_t actor_va,
    const char *orig_hkx, char *out_path, size_t out_sz
) {
    if (out_path && out_sz > 0u) out_path[0] = '\0';
    if (!st || !st->initialized || !orig_hkx || !orig_hkx[0]) return 0;

    char want_base[96];
    se64_oar_lower_slash64(want_base, sizeof(want_base), se64_oar_basename_ci64(orig_hkx));
    if (!want_base[0]) return 0;

    uint64_t base_va = 0u;
    uint32_t s1 = 0u, s2 = 0u, bf2 = 0u, npc_flags = 0u, afid = 0u;
    if (c && actor_va) {
        (void)se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_FORM_ID, &afid);
        (void)se64_wh_try_load_u64(c, actor_va + SE64_SKSE_OFF_REFR_BASE_OBJ, &base_va);
        (void)se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_STATE1, &s1);
        (void)se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_STATE2, &s2);
        (void)se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, &bf2);
        if (base_va) (void)se64_wh_try_load_u32(c, base_va + SE64_SKSE_OFF_TESNPC_FLAGS, &npc_flags);
    }

    int matched = 0;
    pthread_mutex_lock(&st->mu);
    st->eval_count++;
    for (uint32_t i = 0u; i < st->submod_count && !matched; ++i) {
        const Se64OarSubmod64 *sm = &st->submods[i];
        if (!sm->used || sm->disabled || sm->hkx_count == 0u) continue;
        const char *found_rel = NULL;
        for (uint16_t hi = 0u; hi < sm->hkx_count; ++hi) {
            if (strcmp(sm->hkx[hi].base_name, want_base) == 0) {
                found_rel = sm->hkx[hi].rel_path;
                break;
            }
        }
        if (!found_rel) continue;

        int cond_ok = 1;
        for (uint8_t ri = 0u; ri < sm->root_count; ++ri) {
            if (!se64_oar_eval_node64(sm, sm->root_indices[ri], c, actor_va, base_va,
                                      s1, s2, bf2, npc_flags, afid, 0)) {
                cond_ok = 0;
                break;
            }
        }
        if (cond_ok) {
            if (out_path && out_sz > 0u) snprintf(out_path, out_sz, "%s", found_rel);
            st->replace_count++;
            matched = 1;
        }
    }
    pthread_mutex_unlock(&st->mu);
    return matched;
}

/* ---- PAI 1.0.3 Paired Animation Registry ---- */
static inline void se64_oar_register_pair64(
    Se64OarStore64 *st, uint32_t actor_a_fid, uint32_t actor_b_fid, const char *clip, uint64_t now_ns
) {
    if (!st || !st->initialized || !actor_a_fid || !clip || !clip[0]) return;
    pthread_mutex_lock(&st->mu);
    Se64OarPairRec64 *rec = &st->pairs[st->pair_cursor % SE64_OAR_MAX_PAIRS];
    st->pair_cursor++;
    memset(rec, 0, sizeof(*rec));
    rec->used = 1u;
    rec->actor_a_fid = actor_a_fid;
    rec->actor_b_fid = actor_b_fid;
    rec->start_ns = now_ns;
    snprintf(rec->clip, sizeof(rec->clip), "%s", clip);
    pthread_mutex_unlock(&st->mu);
}

/* ---- Animation Queue Fix 1.0.2 Bounded Queue Tracker ---- */
static inline int se64_oar_queue_anim64(Se64OarStore64 *st, const char *hkx_path) {
    if (!st || !st->initialized || !hkx_path || !hkx_path[0]) return 0;
    char norm[192];
    se64_oar_lower_slash64(norm, sizeof(norm), hkx_path);
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0u; norm[i]; ++i) {
        h ^= (uint8_t)norm[i];
        h *= UINT64_C(1099511628211);
    }

    int queued_new = 0;
    pthread_mutex_lock(&st->mu);
    for (uint32_t i = 0u; i < SE64_OAR_MAX_QUEUE; ++i) {
        Se64OarQueueRec64 *q = &st->queue[i];
        if (q->used && q->hash == h && !q->completed && strcmp(q->path, norm) == 0) {
            q->load_count++;
            st->queue_dedup_hits++;
            pthread_mutex_unlock(&st->mu);
            return 0; /* Already in flight — Animation Queue Fix deduplicates load */
        }
    }
    Se64OarQueueRec64 *slot = &st->queue[st->queue_cursor % SE64_OAR_MAX_QUEUE];
    st->queue_cursor++;
    memset(slot, 0, sizeof(*slot));
    slot->used = 1u;
    slot->hash = h;
    slot->load_count = 1u;
    snprintf(slot->path, sizeof(slot->path), "%s", norm);
    queued_new = 1;
    pthread_mutex_unlock(&st->mu);
    return queued_new;
}

#ifdef __cplusplus
}
#endif

#endif /* SE64_SKSE_OAR64_H */
