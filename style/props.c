#include "props.h"
#include <ctype.h>
#include <string.h>
static const char *const n_position[] = { "static", "relative", "absolute", "fixed", "sticky", 0 }, *const n_float[] = { "none", "left", "right", 0 },
    *const n_clear[] = { "none", "left", "right", "both", 0 }, *const n_vis[] = { "visible", "hidden", "collapse", 0 },
    *const n_over[] = { "visible", "hidden", "scroll", "auto", 0 }, *const n_ws[] = { "normal", "nowrap", "pre", "pre-wrap", "pre-line", 0 },
    *const n_wb[] = { "normal", "break-all", "keep-all", "break-word", 0 }, *const n_ow[] = { "normal", "break-word", "anywhere", 0 }, *const n_of[] = { "fill", "contain", "cover", "none", "scale-down", 0 },
    *const n_pe[] = { "auto", "none", 0 }, *const n_tds[] = { "solid", "double", "dotted", "dashed", "wavy", 0 }, *const n_ap[] = { "auto", "none", 0 },
    *const n_ta[] = { "left", "right", "center", "justify", "-webkit-center", 0 }, *const n_tt[] = { "none", "capitalize", "uppercase", "lowercase", 0 },
    *const n_fs[] = { "normal", "italic", "oblique", 0 }, *const n_fv[] = { "normal", "small-caps", 0 },
    *const n_lt[] = { "disc", "circle", "square", "decimal", "decimal-leading-zero", "lower-roman", "upper-roman", "lower-greek", "lower-latin", "upper-latin", "armenian", "georgian", "none", 0 },
    *const n_lp[] = { "outside", "inside", 0 }, *const n_bc[] = { "separate", "collapse", 0 }, *const n_cs[] = { "top", "bottom", 0 },
    *const n_ec[] = { "show", "hide", 0 }, *const n_tl[] = { "auto", "fixed", 0 }, *const n_dir[] = { "ltr", "rtl", 0 },
    *const n_bgr[] = { "repeat", "repeat-x", "repeat-y", "no-repeat", 0 }, *const n_bga[] = { "scroll", "fixed", 0 }, *const n_bgc[] = { "border-box", "padding-box", "content-box", "text", 0 }, *const n_boxs[] = { "content-box", "border-box", 0 },
    *const n_fdir[] = { "row", "row-reverse", "column", "column-reverse", 0 }, *const n_fwrap[] = { "nowrap", "wrap", "wrap-reverse", 0 },
    *const n_bs[] = { "none", "hidden", "dotted", "dashed", "solid", "double", "groove", "ridge", "inset", "outset", 0 };
#define E(nm, k, names) { nm, k, 0, 0, 0, names }
const prop_t prop_info[P__COUNT] = {
    [P_DISPLAY] = { "display", PK_DISPLAY, 0, 0, 0, 0 }, [P_POSITION] = { "position", PK_ENUM, 0, 0, 0, n_position }, [P_FLOAT] = { "float", PK_ENUM, 0, 0, 0, n_float },
    [P_CLEAR] = { "clear", PK_ENUM, 0, 0, 0, n_clear }, [P_VISIBILITY] = { "visibility", PK_ENUM, 0, 0, 1, n_vis }, [P_OVERFLOW] = { "overflow", PK_ENUM, 0, 0, 0, n_over },
    [P_WORD_BREAK] = { "word-break", PK_ENUM, 0, 0, 1, n_wb }, [P_OVERFLOW_WRAP] = { "overflow-wrap", PK_ENUM, 0, 0, 1, n_ow }, [P_OBJECT_FIT] = { "object-fit", PK_ENUM, 0, 0, 0, n_of },
    [P_ANIM_NAME] = { "animation-name", PK_SPECIAL }, [P_ANIM_FILL] = { "animation-fill-mode", PK_SPECIAL }, [P_ANIMATION] = { "animation", PK_SPECIAL },
    [P_ANIM_DUR] = { "animation-duration", PK_SPECIAL }, [P_ANIM_DELAY] = { "animation-delay", PK_SPECIAL }, [P_ANIM_ITER] = { "animation-iteration-count", PK_SPECIAL },
    [P_TRANS_DUR] = { "transition-duration", PK_SPECIAL }, [P_TRANS_DELAY] = { "transition-delay", PK_SPECIAL }, [P_TRANSITION] = { "transition", PK_SPECIAL },
    [P_POINTER_EVENTS] = { "pointer-events", PK_SPECIAL, 0, 0, 1 }, [P_APPEARANCE] = { "appearance", PK_ENUM, 0, 0, 0, n_ap },
    [P_WHITE_SPACE] = { "white-space", PK_ENUM, 0, 0, 1, n_ws }, [P_TEXT_ALIGN] = { "text-align", PK_ENUM, 0, 0, 1, n_ta }, [P_TEXT_TRANSFORM] = { "text-transform", PK_ENUM, 0, 0, 1, n_tt },
    [P_FONT_STYLE] = { "font-style", PK_ENUM, 0, 0, 1, n_fs }, [P_FONT_VARIANT] = { "font-variant", PK_ENUM, 0, 0, 1, n_fv }, [P_FONT_WEIGHT] = { "font-weight", PK_FONT_WEIGHT, 0, 0, 1, 0 },
    [P_FONT_SIZE] = { "font-size", PK_FONT_SIZE, 1, 1, 1, 0 }, [P_FONT_FAMILY] = { "font-family", PK_SPECIAL, 0, 0, 1, 0 }, [P_LINE_HEIGHT] = { "line-height", PK_LINE_HEIGHT, 1, 1, 1, 0 },
    [P_LIST_TYPE] = { "list-style-type", PK_ENUM, 0, 0, 1, n_lt }, [P_LIST_POS] = { "list-style-position", PK_ENUM, 0, 0, 1, n_lp }, [P_LIST_IMAGE] = { "list-style-image", PK_URL, 0, 0, 1, 0 },
    [P_BORDER_COLLAPSE] = { "border-collapse", PK_ENUM, 0, 0, 1, n_bc }, [P_CAPTION_SIDE] = { "caption-side", PK_ENUM, 0, 0, 1, n_cs }, [P_EMPTY_CELLS] = { "empty-cells", PK_ENUM, 0, 0, 1, n_ec },
    [P_TABLE_LAYOUT] = { "table-layout", PK_ENUM, 0, 0, 0, n_tl }, [P_DIRECTION] = { "direction", PK_ENUM, 0, 0, 1, n_dir }, [P_COLOR] = { "color", PK_COLOR, 0, 0, 1, 0 },
    [P_BG_COLOR] = { "background-color", PK_COLOR, 0, 0, 0, 0 }, [P_BG_IMAGE] = { "background-image", PK_URL, 0, 0, 0, 0 }, [P_BG_SIZE] = { "background-size", PK_SPECIAL }, [P_BG_SIZE_H] = { "-we-background-size-h", PK_SPECIAL }, [P_BG_REPEAT] = { "background-repeat", PK_ENUM, 0, 0, 0, n_bgr },
    [P_BG_CLIP] = { "background-clip", PK_ENUM, 0, 0, 0, n_bgc },
    [P_BG_ATTACH] = { "background-attachment", PK_ENUM, 0, 0, 0, n_bga }, [P_BG_POS_X] = { 0, PK_LEN, 1, 0, 0, 0 }, [P_BG_POS_Y] = { 0, PK_LEN, 1, 0, 0, 0 },
    [P_WIDTH] = { "width", PK_LEN_AUTO, 1, 1, 0, 0 }, [P_HEIGHT] = { "height", PK_LEN_AUTO, 1, 1, 0, 0 }, [P_MIN_WIDTH] = { "min-width", PK_LEN, 1, 1, 0, 0 },
    [P_MAX_WIDTH] = { "max-width", PK_LEN_NONE, 1, 1, 0, 0 }, [P_MIN_HEIGHT] = { "min-height", PK_LEN, 1, 1, 0, 0 }, [P_MAX_HEIGHT] = { "max-height", PK_LEN_NONE, 1, 1, 0, 0 },
    [P_MARGIN_TOP] = { "margin-top", PK_LEN_AUTO, 1, 0, 0, 0 }, [P_MARGIN_RIGHT] = { "margin-right", PK_LEN_AUTO, 1, 0, 0, 0 }, [P_MARGIN_BOTTOM] = { "margin-bottom", PK_LEN_AUTO, 1, 0, 0, 0 },
    [P_MARGIN_LEFT] = { "margin-left", PK_LEN_AUTO, 1, 0, 0, 0 },
    [P_PADDING_TOP] = { "padding-top", PK_LEN, 1, 1, 0, 0 }, [P_PADDING_RIGHT] = { "padding-right", PK_LEN, 1, 1, 0, 0 }, [P_PADDING_BOTTOM] = { "padding-bottom", PK_LEN, 1, 1, 0, 0 },
    [P_PADDING_LEFT] = { "padding-left", PK_LEN, 1, 1, 0, 0 },
    [P_TOP] = { "top", PK_LEN_POS, 1, 0, 0, 0 }, [P_RIGHT] = { "right", PK_LEN_POS, 1, 0, 0, 0 }, [P_BOTTOM] = { "bottom", PK_LEN_POS, 1, 0, 0, 0 }, [P_LEFT] = { "left", PK_LEN_POS, 1, 0, 0, 0 },
    [P_BORDER_TOP_WIDTH] = { "border-top-width", PK_BORDER_W, 0, 1, 0, 0 }, [P_BORDER_RIGHT_WIDTH] = { "border-right-width", PK_BORDER_W, 0, 1, 0, 0 },
    [P_BORDER_BOTTOM_WIDTH] = { "border-bottom-width", PK_BORDER_W, 0, 1, 0, 0 }, [P_BORDER_LEFT_WIDTH] = { "border-left-width", PK_BORDER_W, 0, 1, 0, 0 },
    [P_BORDER_TOP_STYLE] = { "border-top-style", PK_ENUM, 0, 0, 0, n_bs }, [P_BORDER_RIGHT_STYLE] = { "border-right-style", PK_ENUM, 0, 0, 0, n_bs },
    [P_BORDER_BOTTOM_STYLE] = { "border-bottom-style", PK_ENUM, 0, 0, 0, n_bs }, [P_BORDER_LEFT_STYLE] = { "border-left-style", PK_ENUM, 0, 0, 0, n_bs },
    [P_BORDER_TOP_COLOR] = { "border-top-color", PK_BORDER_COLOR, 0, 0, 0, 0 }, [P_BORDER_RIGHT_COLOR] = { "border-right-color", PK_BORDER_COLOR, 0, 0, 0, 0 },
    [P_BORDER_BOTTOM_COLOR] = { "border-bottom-color", PK_BORDER_COLOR, 0, 0, 0, 0 }, [P_BORDER_LEFT_COLOR] = { "border-left-color", PK_BORDER_COLOR, 0, 0, 0, 0 },
    [P_OUTLINE_COLOR] = { "outline-color", PK_BORDER_COLOR, 0, 0, 0, 0 }, [P_OUTLINE_STYLE] = { "outline-style", PK_ENUM, 0, 0, 0, n_bs }, [P_OUTLINE_WIDTH] = { "outline-width", PK_BORDER_W, 0, 1, 0, 0 },
    [P_BOX_SIZING] = { "box-sizing", PK_ENUM, 0, 0, 0, n_boxs },
    [P_JUSTIFY_CONTENT] = { "justify-content", PK_SPECIAL }, [P_ALIGN_ITEMS] = { "align-items", PK_SPECIAL }, [P_ALIGN_SELF] = { "align-self", PK_SPECIAL }, [P_ALIGN_CONTENT] = { "align-content", PK_SPECIAL }, [P_JUSTIFY_ITEMS] = { "justify-items", PK_SPECIAL }, [P_JUSTIFY_SELF] = { "justify-self", PK_SPECIAL }, [P_FLEX_GROW] = { "flex-grow", PK_SPECIAL }, [P_FLEX_SHRINK] = { "flex-shrink", PK_SPECIAL }, [P_ORDER] = { "order", PK_SPECIAL }, [P_GRID_COLS] = { "grid-template-columns", PK_SPECIAL }, [P_GRID_ROWS] = { "grid-template-rows", PK_SPECIAL }, [P_GRID_AREAS] = { "grid-template-areas", PK_SPECIAL }, [P_GRID_ACOLS] = { "grid-auto-columns", PK_SPECIAL }, [P_GRID_AROWS] = { "grid-auto-rows", PK_SPECIAL }, [P_GRID_FLOW] = { "grid-auto-flow", PK_SPECIAL }, [P_GRID_CS] = { "grid-column-start", PK_SPECIAL }, [P_GRID_CE] = { "grid-column-end", PK_SPECIAL }, [P_GRID_RS] = { "grid-row-start", PK_SPECIAL }, [P_GRID_RE] = { "grid-row-end", PK_SPECIAL }, [P_OPACITY] = { "opacity", PK_SPECIAL }, [P_FILL] = { "fill", PK_COLOR, 0, 0, 1, 0 }, [P_STROKE] = { "stroke", PK_COLOR, 0, 0, 1, 0 }, [P_ASPECT] = { "aspect-ratio", PK_SPECIAL }, [P_FLEX] = { "flex", PK_SPECIAL }, [P_FLEX_FLOW] = { "flex-flow", PK_SPECIAL }, [P_GAP] = { "gap", PK_SPECIAL }, [P_PLACE_CONTENT] = { "place-content", PK_SPECIAL }, [P_PLACE_ITEMS] = { "place-items", PK_SPECIAL }, [P_PLACE_SELF] = { "place-self", PK_SPECIAL }, [P_GRID_AREA] = { "grid-area", PK_SPECIAL }, [P_GRID_COLUMN] = { "grid-column", PK_SPECIAL }, [P_GRID_ROW] = { "grid-row", PK_SPECIAL }, [P_GRID_TEMPLATE] = { "grid-template", PK_SPECIAL }, [P_GRID] = { "grid", PK_SPECIAL }, [P_INSET] = { "inset", PK_SPECIAL }, [P_TRANSFORM] = { "transform", PK_SPECIAL }, [P_TRANSLATE] = { "translate", PK_SPECIAL }, [P_MARGIN_INLINE] = { "margin-inline", PK_SPECIAL }, [P_MARGIN_BLOCK] = { "margin-block", PK_SPECIAL }, [P_PADDING_INLINE] = { "padding-inline", PK_SPECIAL }, [P_PADDING_BLOCK] = { "padding-block", PK_SPECIAL }, [P_INSET_INLINE] = { "inset-inline", PK_SPECIAL }, [P_INSET_BLOCK] = { "inset-block", PK_SPECIAL }, 
    [P_FLEX_DIRECTION] = { "flex-direction", PK_ENUM, 0, 0, 0, n_fdir }, [P_FLEX_WRAP] = { "flex-wrap", PK_ENUM, 0, 0, 0, n_fwrap },
    [P_FLEX_BASIS] = { "flex-basis", PK_LEN_AUTO, 1, 1, 0, 0 }, [P_ROW_GAP] = { "row-gap", PK_LEN, 1, 1, 0, 0 }, [P_COL_GAP] = { "column-gap", PK_LEN, 1, 1, 0, 0 },
    [P_TX] = { 0, PK_LEN, 1, 0, 0, 0 }, [P_TY] = { 0, PK_LEN, 1, 0, 0, 0 },
    [P_OUTLINE_OFFSET] = { "outline-offset", PK_LEN, 0, 0, 0, 0 }, [P_TD_COLOR] = { "text-decoration-color", PK_COLOR, 0, 0, 0, 0 }, [P_TD_STYLE] = { "text-decoration-style", PK_ENUM, 0, 0, 0, n_tds },
    [P_TD_THICK] = { "text-decoration-thickness", PK_SPECIAL, 0, 0, 0, 0 }, [P_UL_OFFSET] = { "text-underline-offset", PK_SPECIAL, 0, 0, 1, 0 }, [P_OBJPOS_X] = { 0, PK_LEN, 1, 0, 0, 0 }, [P_OBJPOS_Y] = { 0, PK_LEN, 1, 0, 0, 0 },
    [P_OBJECT_POSITION] = { "object-position", PK_SPECIAL },
    [P_Z_INDEX] = { "z-index", PK_ZINDEX, 0, 0, 0, 0 }, [P_CLIP] = { "clip", PK_SPECIAL, 0, 0, 0, 0 }, [P_CURSOR] = { "cursor", PK_SPECIAL, 0, 0, 1, 0 }, [P_CONTENT] = { "content", PK_SPECIAL, 0, 0, 0, 0 },
    [P_QUOTES] = { "quotes", PK_SPECIAL, 0, 0, 1, 0 }, [P_COUNTER_RESET] = { "counter-reset", PK_SPECIAL, 0, 0, 0, 0 }, [P_COUNTER_INC] = { "counter-increment", PK_SPECIAL, 0, 0, 0, 0 },
    [P_TEXT_INDENT] = { "text-indent", PK_TEXT_INDENT, 1, 0, 1, 0 }, [P_LETTER_SPACING] = { "letter-spacing", PK_SPACING, 0, 0, 1, 0 }, [P_WORD_SPACING] = { "word-spacing", PK_SPACING, 0, 0, 1, 0 },
    [P_VALIGN] = { "vertical-align", PK_VALIGN, 1, 0, 0, 0 }, [P_TEXT_DECORATION] = { "text-decoration", PK_SPECIAL, 0, 0, 0, 0 },
    [P_SPACING_H] = { 0, PK_LEN, 0, 1, 1, 0 }, [P_SPACING_V] = { 0, PK_LEN, 0, 1, 1, 0 },
    [P_MARGIN] = { "margin", PK_SPECIAL }, [P_PADDING] = { "padding", PK_SPECIAL }, [P_BORDER_WIDTH] = { "border-width", PK_SPECIAL }, [P_BORDER_STYLE] = { "border-style", PK_SPECIAL },
    [P_BORDER_COLOR_SH] = { "border-color", PK_SPECIAL }, [P_BORDER] = { "border", PK_SPECIAL }, [P_BORDER_TOP_SH] = { "border-top", PK_SPECIAL }, [P_BORDER_RIGHT_SH] = { "border-right", PK_SPECIAL },
    [P_BORDER_BOTTOM_SH] = { "border-bottom", PK_SPECIAL }, [P_BORDER_LEFT_SH] = { "border-left", PK_SPECIAL }, [P_OUTLINE] = { "outline", PK_SPECIAL }, [P_BACKGROUND] = { "background", PK_SPECIAL },
    [P_BG_POS] = { "background-position", PK_SPECIAL }, [P_FONT] = { "font", PK_SPECIAL }, [P_LIST_STYLE] = { "list-style", PK_SPECIAL }, [P_BORDER_SPACING] = { "border-spacing", PK_SPECIAL },
    [P_RADIUS_TL] = { "border-top-left-radius", PK_SPECIAL }, [P_RADIUS_TR] = { "border-top-right-radius", PK_SPECIAL }, [P_RADIUS_BR] = { "border-bottom-right-radius", PK_SPECIAL }, [P_RADIUS_BL] = { "border-bottom-left-radius", PK_SPECIAL }, [P_BORDER_RADIUS] = { "border-radius", PK_SPECIAL }, [P_BOX_SHADOW] = { "box-shadow", PK_SPECIAL }, [P_MASK_IMAGE] = { "mask-image", PK_SPECIAL }, [P_MASK_SIZE] = { "mask-size", PK_SPECIAL }, [P_MASK] = { "mask", PK_SPECIAL }, [P_CLIP_PATH] = { "clip-path", PK_SPECIAL }, [P_TEXT_OVERFLOW] = { "text-overflow", PK_SPECIAL }, [P_LINE_CLAMP] = { "line-clamp", PK_SPECIAL }, [P_TEXT_SHADOW] = { "text-shadow", PK_SPECIAL, 0, 0, 1 },
    [P_IGNORED] = { "", PK_SPECIAL },
};
static const char *const ignored[] = { "unicode-bidi", "orphans", "widows", "page-break-before", "page-break-after", "page-break-inside", "page", "size", "marks", "azimuth", "elevation",
    "cue", "cue-before", "cue-after", "pause", "pause-before", "pause-after", "pitch", "pitch-range", "play-during", "richness", "speak", "speak-header", "speak-numeral", "speak-punctuation",
    "speech-rate", "stress", "voice-family", "volume", "scrollbar-base-color", "scrollbar-face-color", "scrollbar-track-color", "scrollbar-arrow-color", "scrollbar-3dlight-color",
    "scrollbar-highlight-color", "scrollbar-shadow-color", "scrollbar-darkshadow-color", "filter", "zoom", "-moz-binding", "behavior", 0 };
static const char *const alias[][2] = { { "inline-size", "width" }, { "block-size", "height" }, { "min-inline-size", "min-width" }, { "min-block-size", "min-height" }, { "max-inline-size", "max-width" }, { "max-block-size", "max-height" },
    { "margin-inline-start", "margin-left" }, { "margin-inline-end", "margin-right" }, { "margin-block-start", "margin-top" }, { "margin-block-end", "margin-bottom" }, { "-webkit-margin-start", "margin-left" }, { "-webkit-margin-end", "margin-right" },
    { "padding-inline-start", "padding-left" }, { "padding-inline-end", "padding-right" }, { "padding-block-start", "padding-top" }, { "padding-block-end", "padding-bottom" }, { "-webkit-padding-start", "padding-left" }, { "-webkit-padding-end", "padding-right" },
    { "inset-inline-start", "left" }, { "inset-inline-end", "right" }, { "inset-block-start", "top" }, { "inset-block-end", "bottom" },
    { "border-inline-start", "border-left" }, { "border-inline-end", "border-right" }, { "border-block-start", "border-top" }, { "border-block-end", "border-bottom" },
    { "word-wrap", "overflow-wrap" }, { "-webkit-background-clip", "background-clip" }, { "text-decoration-line", "text-decoration" }, { "-webkit-text-decoration", "text-decoration" }, { "-webkit-text-decoration-color", "text-decoration-color" }, { "-o-object-fit", "object-fit" }, { "-moz-appearance", "appearance" }, { "-moz-animation", "animation" }, { "grid-gap", "gap" }, { "grid-row-gap", "row-gap" }, { "grid-column-gap", "column-gap" }, { "overflow-x", "overflow" }, { "overflow-y", "overflow" }, { 0, 0 } };
#define PH_CAP 1024
static struct { const char *name; int16_t id; } ph[PH_CAP];
static int ph_ready;
static uint32_t ph_hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h ^ h >> 16; }
static void ph_add(const char *name, int id) {
    uint32_t k = ph_hash(name) & (PH_CAP - 1);
    while (ph[k].name) { if (!strcmp(ph[k].name, name)) return; k = (k + 1) & (PH_CAP - 1); }
    ph[k].name = name; ph[k].id = (int16_t)id;
}
static int ph_linear(const char *b) {
    for (int i = 0; i < P__COUNT; i++) if (prop_info[i].name && prop_info[i].name[0] && !strcmp(prop_info[i].name, b)) return i;
    for (int i = 0; ignored[i]; i++) if (!strcmp(ignored[i], b)) return P_IGNORED;
    return -1;
}
static void ph_init(void) {
    for (int i = 0; alias[i][0]; i++) ph_add(alias[i][0], ph_linear(alias[i][1]));
    for (int i = 0; i < P__COUNT; i++) if (prop_info[i].name && prop_info[i].name[0]) ph_add(prop_info[i].name, i);
    for (int i = 0; ignored[i]; i++) ph_add(ignored[i], P_IGNORED);
    ph_ready = 1;
}
int prop_lookup(const char *name) {
    char b[48]; size_t n = strlen(name); if (n >= sizeof b) return -1;
    for (size_t i = 0; i <= n; i++) b[i] = (char)tolower((unsigned char)name[i]);
    if (!strncmp(b, "-webkit-", 8) && (!strncmp(b + 8, "flex", 4) || !strncmp(b + 8, "box-sizing", 10) || !strncmp(b + 8, "transform", 9) || !strncmp(b + 8, "justify", 7) || !strncmp(b + 8, "align", 5) || !strncmp(b + 8, "order", 5) || !strncmp(b + 8, "mask", 4) || !strncmp(b + 8, "line-clamp", 10) || !strncmp(b + 8, "box-shadow", 10) || !strncmp(b + 8, "border-radius", 13) || !strncmp(b + 8, "clip-path", 9) || !strncmp(b + 8, "animation", 9) || !strcmp(b + 8, "appearance"))) memmove(b, b + 8, strlen(b + 8) + 1);
    if (!ph_ready) ph_init();
    for (uint32_t k = ph_hash(b) & (PH_CAP - 1); ph[k].name; k = (k + 1) & (PH_CAP - 1)) if (!strcmp(ph[k].name, b)) return ph[k].id;
    return -1;
}
