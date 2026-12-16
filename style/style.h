#ifndef STYLE_H
#define STYLE_H
#include "../core/ds.h"
#include "../dom/dom.h"
#include <stdint.h>

typedef int32_t lu;
#define LEN_MAX (1 << 23)
static inline lu len_clamp64(int64_t v) { return v > LEN_MAX ? LEN_MAX : v < -LEN_MAX ? -LEN_MAX : (lu)v; }
#define LU_ONE 64
extern float cs_zoom;
#define PX(x) ((lu)((x) * 64 * cs_zoom))

enum { D_NONE, D_BLOCK, D_INLINE, D_LIST_ITEM, D_RUN_IN, D_INLINE_BLOCK, D_TABLE, D_INLINE_TABLE, D_TABLE_ROW_GROUP,
       D_TABLE_HEADER_GROUP, D_TABLE_FOOTER_GROUP, D_TABLE_ROW, D_TABLE_COLUMN_GROUP, D_TABLE_COLUMN, D_TABLE_CELL, D_TABLE_CAPTION, D_FLEX, D_INLINE_FLEX, D_GRID, D_INLINE_GRID, D_FLOW_ROOT, D_CONTENTS };
enum { AL_NORMAL, AL_START, AL_END, AL_CENTER, AL_STRETCH, AL_BASELINE, AL_BETWEEN, AL_AROUND, AL_EVENLY };
enum { POS_STATIC, POS_RELATIVE, POS_ABSOLUTE, POS_FIXED, POS_STICKY };
enum { FL_NONE, FL_LEFT, FL_RIGHT };
enum { CL_NONE, CL_LEFT, CL_RIGHT, CL_BOTH };
enum { VIS_VISIBLE, VIS_HIDDEN, VIS_COLLAPSE };
enum { OV_VISIBLE, OV_HIDDEN, OV_SCROLL, OV_AUTO };
enum { WS_NORMAL, WS_NOWRAP, WS_PRE, WS_PRE_WRAP, WS_PRE_LINE };
enum { OF_FILL, OF_CONTAIN, OF_COVER, OF_NONE, OF_SCALE_DOWN };
enum { TA_LEFT, TA_RIGHT, TA_CENTER, TA_JUSTIFY, TA_WCENTER };
enum { TDS_SOLID, TDS_DOUBLE, TDS_DOTTED, TDS_DASHED, TDS_WAVY };
enum { TD_UNDERLINE = 1, TD_OVERLINE = 2, TD_LINE_THROUGH = 4, TD_BLINK = 8 };
enum { TT_NONE, TT_CAPITALIZE, TT_UPPERCASE, TT_LOWERCASE };
enum { FS_NORMAL, FS_ITALIC, FS_OBLIQUE };
enum { FF_SANS, FF_SERIF, FF_MONO, FF_CURSIVE, FF_FANTASY };
enum { LS_DISC, LS_CIRCLE, LS_SQUARE, LS_DECIMAL, LS_DECIMAL_LEADING_ZERO, LS_LOWER_ROMAN, LS_UPPER_ROMAN, LS_LOWER_GREEK,
       LS_LOWER_LATIN, LS_UPPER_LATIN, LS_ARMENIAN, LS_GEORGIAN, LS_NONE };
enum { B_NONE, B_HIDDEN, B_DOTTED, B_DASHED, B_SOLID, B_DOUBLE, B_GROOVE, B_RIDGE, B_INSET, B_OUTSET };
enum { VA_BASELINE, VA_SUB, VA_SUPER, VA_TOP, VA_TEXT_TOP, VA_MIDDLE, VA_BOTTOM, VA_TEXT_BOTTOM, VA_LENGTH, VA_BMIDDLE };
enum { LT_AUTO, LT_PX, LT_PCT, LT_NONE };
enum { BGR_REPEAT, BGR_REPEAT_X, BGR_REPEAT_Y, BGR_NO_REPEAT };
enum { CUR_AUTO, CUR_DEFAULT, CUR_POINTER, CUR_TEXT, CUR_WAIT, CUR_CROSSHAIR, CUR_MOVE, CUR_HELP };
typedef struct { lu v; int32_t t; lu add; } clen;
typedef struct { void *slots; uint32_t cap, n; strbuf keys; } cs_map;
typedef struct { char *url; uint16_t weight; uint8_t family; } cs_face;

typedef struct cstyle {
    uint8_t display, position, floatp, clear, visibility, overflow, white_space, text_align, text_decoration, text_transform;
    uint8_t font_style, font_small_caps, font_family, list_type, list_pos, border_collapse, caption_side, empty_cells, table_layout;
    uint8_t direction, valign, bg_repeat, bg_attach, cursor, z_auto, clip_auto, border_style[4], outline_style, line_height_num, box_sizing, _pad[1], bg_clip, sticky;
    uint16_t font_weight;
    clen width, height, min_w, max_w, min_h, max_h, margin[4], padding[4], off[4], text_indent, line_height, valign_len;
    clen bg_x, bg_y;
    lu letter_spacing, word_spacing, border_w[4], outline_w, font_size, spacing_h, spacing_v;
    int32_t z_index, clip[4];
    uint32_t color, bg_color, border_c[4], outline_c;
    uint32_t bg_image, list_image;
    uint8_t flex_dir, flex_wrap, justify_content, align_items, align_self, align_content, justify_items, justify_self;
    uint8_t grid_flow, transparent;
    int16_t order; uint16_t flex_grow, flex_shrink;
    clen flex_basis, row_gap, col_gap, tx, ty;
    uint32_t aspect;
    uint32_t grid_cols, grid_rows, grid_areas, grid_acols, grid_arows, grid_cs, grid_ce, grid_rs, grid_re;
    uint32_t vars;
    uint32_t content, quotes, counter_reset, counter_inc;
    clen bg_w, bg_h; uint32_t bg_size;
    clen radius[4];
    uint32_t box_shadow, text_shadow, mask_image, mask_size, clip_path;
    uint8_t fade, ellipsis, overflow_wrap, object_fit;
    uint8_t word_break;
    uint32_t deco_color;
    lu deco_thick, ul_offset, outline_offset;
    clen obj_x, obj_y;
    uint8_t deco_style, web_face, _pad2[2];
    uint8_t pointer_none, appearance_none;
    uint32_t anim_name;
    uint16_t anim_dur, anim_delay, anim_iter, trans_dur, trans_delay;
    uint32_t fill, stroke, svg_set;
} cstyle;

typedef struct { uint16_t prop; uint8_t important, kind; int32_t a, b; } cdecl_t;
typedef struct { uint32_t sel, decl, ndecl, order, spec; uint8_t origin, pseudo, media_ok, ncomp, layer, hostkind; uint32_t scope; uint8_t need[4]; } crule;
typedef struct { uint32_t tag, tag_atom, id, cls, attr, nattr, ncls, lang; uint16_t pseudo_cls; uint8_t comb; uint32_t ps, nps; } scomp;
int cs_property_support(const char *name);
enum { SP_TAG = 1, SP_ID, SP_CLASS, SP_ATTR, SP_PSEUDO, SP_NTH, SP_ONLY, SP_ROOT, SP_EMPTY, SP_CHECKED, SP_DISABLED, SP_ENABLED, SP_NEVER, SP_IS, SP_HAS, SP_SCOPE, SP_FOCUS_WITHIN, SP_PLACEHOLDER_SHOWN, SP_VALID, SP_INVALID, SP_INRANGE, SP_OUTRANGE, SP_REQUIRED, SP_OPTIONAL, SP_READONLY, SP_READWRITE, SP_DEFINED, SP_POPOVER, SP_OPEN, SP_ANYLINK, SP_HOST, SP_SLOTTED, SP_HEADING };
typedef struct { uint8_t kind, neg, op, flags; uint32_t name, val; int32_t a, b; } spseudo;
typedef struct { uint32_t name, val, op, atom, flag; } sattr;
enum { ORIGIN_UA = 0, ORIGIN_HINT = 1, ORIGIN_AUTHOR = 2 };
enum { PE_NONE, PE_BEFORE, PE_AFTER, PE_FIRST_LINE, PE_FIRST_LETTER };
enum { PC_FIRST_CHILD = 1, PC_LINK = 2, PC_VISITED = 4, PC_HOVER = 8, PC_ACTIVE = 16, PC_FOCUS = 32, PC_LANG = 64 };

typedef struct {
    vec rules, decls, comps, attrs, pseudos;
    vec subs;
    vec layers;
    uint8_t cur_layer;
    vec frames;
    uint32_t scope_el;
    uint32_t cur_scope, match_scope;
    int vw, vh;
    vec vlayers, vents, exps, xdecls; strbuf varpool; cs_map layermap, expmap;
    lu root_font;
    strbuf extra;
    uint32_t *intern, interncap, ninterned;
    uint32_t order, extra_mark;
    int quirks;
    vec pe_rules, pecand;
    vec b_tag, b_id, b_cls, b_all;
    int bound;
    uint64_t anc[4]; int anc_on;
    vec styles; uint32_t nstyles; uint32_t *stab; uint32_t stab_cap;
    vec node_style;
    vec scr;
    uint32_t body_el;
    int quirks_ua;
    uint8_t has_first_pe;
    uint32_t sib_n; int sib_has;
    cs_face *faces; int nfaces;
    cs_map alias_h, alias_r;
} cs_set;

typedef int (*cs_import_fn)(void *ctx, const char *url, uint32_t media_mask);
enum { MEDIA_SCREEN = 1, MEDIA_PRINT = 2, MEDIA_ALL = 255 };

void cs_init(cs_set *s);
void cs_free(cs_set *s);
void cs_mark_parsed(cs_set *s);
uint32_t cs_scope_share(cs_set *s, uint32_t root, uint64_t content_hash);
uint32_t cs_canon_scope(const cs_set *s, uint32_t root);
void cs_reset_computed(cs_set *s);
int cs_parse(cs_set *s, const char *src, uint32_t len, int origin, uint32_t media_mask, cs_import_fn import, void *ctx, int depth);
int cs_parse_declarations(cs_set *s, const char *src, uint32_t len, vec *out);
const char *cs_extra(const cs_set *s, uint32_t off);
uint32_t cs_extra_add(cs_set *s, const char *str, uint32_t len);

int cs_closest(dom_document *d, const char *sel, uint32_t len, uint32_t el, int walk, uint32_t *found);
int cs_query(dom_document *d, const char *sel, uint32_t len, uint32_t root, int first, vec *out);
void cs_bind(cs_set *s, dom_document *d);
uint32_t cs_compute(cs_set *s, dom_document *d, uint32_t element, uint32_t parent_style, int pseudo, int js_enabled);
uint32_t cs_first_line_merge(cs_set *s, uint32_t child, uint32_t block, uint32_t first_line);
uint32_t cs_compute_text_style(cs_set *s, uint32_t parent_style);
const cstyle *cs_style(const cs_set *s, uint32_t id);
void cs_styles_free(cs_set *s);
uint32_t cs_root_style(cs_set *s);
int cs_style_document(cs_set *s, dom_document *d, int js_enabled);
int cs_style_subtree(cs_set *s, dom_document *d, uint32_t root, int js_enabled);
int cs_has_sibling_rules(cs_set *s);
int cs_restyle_element(cs_set *s, dom_document *d, uint32_t node, int js_enabled);
uint32_t cs_node_style(const cs_set *s, uint32_t node);
void cs_set_node_style(cs_set *s, uint32_t node, uint32_t style);
int cs_ua_sheet(cs_set *s, int quirks);
int cs_state_matters(cs_set *s, dom_document *d, uint32_t el, uint16_t pc_flags);
uint32_t cs_parse_color(const char *str, uint32_t *argb);
int cs_legacy_color(const char *str, uint32_t *argb);
#endif
