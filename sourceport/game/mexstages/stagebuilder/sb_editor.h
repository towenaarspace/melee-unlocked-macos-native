#ifndef SB_EDITOR_H
#define SB_EDITOR_H

#include "gr_stagebuilder.h"

/*
 * Native multiplayer in-game Stage Builder editor for Melee Unlocked (Linux / macOS / Windows).
 *
 * Online / Rollback-Safe Multiplayer Architecture:
 *   - Up to SB_ED_MAX_PLAYERS (4) players have independent cursors, tools, selections,
 *     in-progress polygons, and private text menus (SbPlayerState players[4]).
 *   - All player inputs are stepped in deterministic port order (0..3) against the shared
 *     fixed-size POD document (SbEdDoc), making simultaneous 2-player online editing 100%
 *     deterministic and Slippi/YouGame rollback-safe.
 *   - Text menus are rendered strictly per-local-port via sb_editor_hud_text_for_player(ed, local_port, ...),
 *     so each online player sees ONLY their own text menu while both players see both cursors
 *     and all shared stage edits in real time.
 */

#define SB_ED_MAX_PLAYERS     4u
#define SB_ED_MAX_SHAPES      64u
#define SB_ED_MAX_POLY_PTS    16u
#define SB_ED_MAX_PROPS       32u
#define SB_ED_MAX_OBJECTS     32u
#define SB_ED_MAX_ITEM_SPAWNS 20u
#define SB_ED_MAX_ITEMS       35u
#define SB_ED_UNDO_DEPTH      16u

/* Controller button bits (matches GameCube / Melee HSD_BUTTON_* masks). */
#define SB_BTN_DLEFT  (1u << 0)
#define SB_BTN_DRIGHT (1u << 1)
#define SB_BTN_DDOWN  (1u << 2)
#define SB_BTN_DUP    (1u << 3)
#define SB_BTN_Z      (1u << 4)
#define SB_BTN_R      (1u << 5)
#define SB_BTN_L      (1u << 6)
#define SB_BTN_A      (1u << 8)
#define SB_BTN_B      (1u << 9)
#define SB_BTN_X      (1u << 10)
#define SB_BTN_Y      (1u << 11)
#define SB_BTN_START  (1u << 12)

typedef enum SbEditorTool {
    SB_TOOL_BOX = 0,
    SB_TOOL_WEDGE = 1,
    SB_TOOL_CIRCLE = 2,
    SB_TOOL_SLAB = 3,
    SB_TOOL_POLYGON = 4,
    SB_TOOL_PROP = 5,
    SB_TOOL_FLIPPER = 6,
    SB_TOOL_ITEM_SPAWNER = 7,
    SB_TOOL_ITEM_PT = 8,
    SB_TOOL_COUNT = 9,
} SbEditorTool;

/* The stage a Stage Builder stage is played on (its "host"): the host's own code, backdrop and music, with the
 * stage's shapes instead of the host's platforms. Battlefield and Final Destination's backdrops are the Stage
 * Builder's own skies; the others keep the host's backdrop (and its hazards that need no platform: Whispy's wind,
 * the Shy Guys). The names are
 * stage.json's "host" values. A release that does not know a host plays a stage on it as Battlefield. */
typedef enum SbHost {
    SB_HOST_BATTLEFIELD = 0,
    SB_HOST_FINAL_DESTINATION = 1,
    SB_HOST_DREAM_LAND = 2,
    SB_HOST_YOSHIS_STORY = 3,
    SB_HOST_FOUNTAIN = 4,
    SB_HOST_COUNT = 5,
} SbHost;

/* stage.json's name of host h ("battlefield"), and its label ("Battlefield"); h is taken modulo SB_HOST_COUNT. */
const char* sb_editor_host_key(unsigned h);
const char* sb_editor_host_label(unsigned h);
/* Host h's external stage id (the stage select's: 31 Battlefield, 32 Final Destination, 28 Dream Land, 8 Yoshi's
 * Story, 2 Fountain of Dreams), and the host whose stage id is `stage` (-1 for none). */
int sb_editor_host_stage(unsigned h);
int sb_editor_host_of_stage(int stage);

typedef enum SbStagePreset {
    SB_PRESET_STARTER = 0,
    SB_PRESET_BATTLEFIELD = 1,
    SB_PRESET_FINAL_DESTINATION = 2,
    SB_PRESET_YOSHIS_STORY = 3,
    SB_PRESET_POKEMON_STADIUM = 4,
    SB_PRESET_FOUNTAIN = 5,
    SB_PRESET_DREAM_LAND = 6,
    SB_PRESET_COUNT = 7,
} SbStagePreset;

typedef enum SbMenuPage {
    SB_MENU_NONE = 0,
    SB_MENU_SHAPE = 1,
    SB_MENU_STAGE = 2,
    SB_MENU_PRESET = 3,
    SB_MENU_IMPORT = 4,   /* "Load stage": the .sbstage files in SB_IMPORT_DIR and SB_EXPORT_DIR */
    SB_MENU_NAME = 5,     /* the stage's name, typed on an on-screen keyboard (Stage Settings, Name); menu_row = the
                           * text cursor, kb_row / kb_col = the key picked */
    SB_MENU_COUNT = 6,
} SbMenuPage;

/* A shape's solidity (stagedoc SOLIDITY order). Platform and the two "from" kinds are one-way: a platform and
 * "from above" collide on their floor-facing edges only (a platform can be dropped through, "from above" can't),
 * "from below" on its ceiling-facing edges only. "Top and bottom" collides on both, never on its walls. */
typedef enum SbSolidity {
    SB_SOLID_DECO = 0, SB_SOLID_FULL = 1, SB_SOLID_PLATFORM = 2, SB_SOLID_ABOVE = 3, SB_SOLID_BELOW = 4, SB_SOLID_TOPBOTTOM = 5,
    SB_SOLIDITY_COUNT
} SbSolidity;

#define SB_SHAPE_LEDGES 1u  /* solid shapes: ledges can be grabbed at the floor's ends (stagedoc FLAG_LEDGES) */
#define SB_SHAPE_MIRROR 2u  /* wedge: the ramp rises to the left */

typedef struct SbEdShape {
    uint8_t  kind;       /* 0 box, 1 wedge, 2 circle, 3 slab, 4 polygon */
    uint8_t  solidity;   /* SbSolidity */
    uint8_t  texture;    /* 0..15 */
    uint8_t  flags;      /* SB_SHAPE_LEDGES, SB_SHAPE_MIRROR */
    float    x, y, w, h;
    float    rot_deg;
    float    depth;      /* 0 -> default 20 */
    float    z;          /* depth offset */
    uint8_t  behav_kind; /* SbBehaviourKind */
    uint8_t  behav_cw;
    uint16_t behav_period;
    float    behav_a;    /* dx / power / speed */
    float    behav_b;    /* dy */
    uint8_t  poly_count; /* 3..SB_ED_MAX_POLY_PTS when kind == 4 */
    uint8_t  baked;      /* 1 + its index in the baked stage (SbEditor.baked), 0: placed in the game */
    uint8_t  pad[2];
    float    poly_pts[SB_ED_MAX_POLY_PTS][2]; /* local coords around (x, y) */
} SbEdShape;

typedef struct SbEdProp {
    uint8_t  kind;       /* 0..7 */
    uint8_t  solid;
    uint16_t pad;
    float    x, y, scale, rot_deg, z;
} SbEdProp;

typedef struct SbEdObject {
    uint8_t  kind;       /* 0 flipper, 1 item */
    uint8_t  item_kind;  /* 0..34 */
    uint16_t period;     /* frames */
    float    x, y;
} SbEdObject;

typedef struct SbEdDoc {
    char       name[24];
    uint8_t    host;         /* SbHost: 0 battlefield, 1 finaldestination, 2 dreamland, ... (SB_HOST_COUNT) */
    uint8_t    music;        /* 0..11 */
    uint8_t    light;        /* 0..7 preset */
    uint8_t    bg_count;     /* 1..3 */
    uint8_t    backgrounds[3]; /* 0 sky, 1 space, 2 sunset, 3 night, 4 host */
    uint8_t    has_cam_dist;
    int32_t    cam_dist[2];  /* [min, max] */
    float      spawns[4][2];
    float      respawn[2];
    float      camera[4];    /* left, right, top, bottom */
    float      blast[4];
    uint16_t   shape_count;
    uint16_t   prop_count;
    uint16_t   obj_count;
    uint16_t   item_pt_count;
    uint16_t   title_card;
    uint16_t   pad;
    float      item_pts[SB_ED_MAX_ITEM_SPAWNS][2];
    int16_t    item_rates[SB_ED_MAX_ITEMS]; /* -1 = default, 0..32767 = override */
    SbEdShape  shapes[SB_ED_MAX_SHAPES];
    SbEdProp   props[SB_ED_MAX_PROPS];
    SbEdObject objects[SB_ED_MAX_OBJECTS];
} SbEdDoc;

typedef struct SbEditorInput {
    float    stick_x;   /* -1..1 */
    float    stick_y;   /* -1..1 */
    float    cstick_x;  /* -1..1 */
    float    cstick_y;  /* -1..1 */
    uint32_t held;      /* SB_BTN_* held */
    uint32_t pressed;   /* SB_BTN_* newly pressed this frame */
} SbEditorInput;

typedef enum SbSelKind {
    SB_SEL_NONE = 0,
    SB_SEL_SHAPE = 1,
    SB_SEL_PROP = 2,
    SB_SEL_OBJECT = 3,
    SB_SEL_SPAWN = 4,
    SB_SEL_RESPAWN = 5,
    SB_SEL_ITEM_PT = 6,
    SB_SEL_POLY_PT = 7,
} SbSelKind;

/* Independent per-player editor state (cursor, tool, selection, polygon draft, private menu). */
typedef struct SbPlayerState {
    bool     joined;       /* true once this port has interacted / is active in editor */
    bool     snap;         /* independent grid snap toggle */
    bool     grabbing;     /* dragging selected item */
    uint8_t  tool;         /* SbEditorTool */
    uint8_t  sel_kind;     /* SbSelKind */
    uint8_t  menu_page;    /* SbMenuPage (private to this player!) */
    uint8_t  menu_row;     /* private menu cursor row */
    uint8_t  poly_draft_n; /* vertices placed in current polygon draft */
    int32_t  sel_index;
    int32_t  sel_pt;       /* polygon vertex index when sel_kind == SB_SEL_POLY_PT */
    float    cursor_x;
    float    cursor_y;
    float    poly_draft[SB_ED_MAX_POLY_PTS][2];
    float    zoom;         /* editor camera framing scale: 1 = default, larger = further out (C-Stick) */
    uint32_t held;         /* SB_BTN_* this player held last step (the HUD shows the D-Pad Up layer while held) */
    uint8_t  kb_row;       /* name page: the keyboard key the stick points at (row 0..SB_KB_ROWS-1, */
    uint8_t  kb_col;       /*   column 0..SB_KB_COLS-1; on the bottom row the column picks Caps, Space or Done) */
    uint8_t  kb_caps;      /* name page: 1 types capitals */
    uint8_t  kb_repeat;    /* name page: frames the stick has been held over, for key repeat */
} SbPlayerState;

#define SB_ED_DEFAULT_DEPTH 20.0f  /* SbEdShape.depth 0 means this, as stagedoc */
#define SB_ED_DEPTH_MIN 5.0f
#define SB_ED_DEPTH_MAX 500.0f
/* In the SBB2 table the editor builds for a match, a behaviour's group and joint fields carry this key for its
 * shape: the host maps a fighter's floor in the live pool back to the shape, and hides or moves the shape's
 * pool slots when it crumbles or breaks (baked stages use real group and joint indices, all below 0x8000). */
#define SB_ED_SHAPE_KEY(i) ((uint16_t)(0x8000u | (uint16_t)(i)))
#define SB_ED_IS_SHAPE_KEY(k) (((k) & 0x8000u) != 0u && ((k) & 0x7FFFu) < SB_ED_MAX_SHAPES)

#define SB_ED_ZOOM_MIN 0.5f
#define SB_ED_ZOOM_MAX 4.0f

/* Structured HUD: a title line, then up to SB_HUD_ROWS rows of SB_HUD_COLS entries. Each entry is up to three
 * button glyphs (drawn as the controller's own coloured shapes in-game) and a short label. An entry with no
 * glyphs is plain text (menus use it for the list of settings). */
typedef enum SbGlyph {
    SB_GLYPH_NONE = 0,
    SB_GLYPH_A, SB_GLYPH_B, SB_GLYPH_X, SB_GLYPH_Y, SB_GLYPH_Z, SB_GLYPH_L, SB_GLYPH_R, SB_GLYPH_START,
    SB_GLYPH_STICK, SB_GLYPH_CSTICK,
    SB_GLYPH_DUP, SB_GLYPH_DDOWN, SB_GLYPH_DLEFT, SB_GLYPH_DRIGHT, SB_GLYPH_DUPDOWN, SB_GLYPH_DLEFTRIGHT,
    SB_GLYPH_COUNT
} SbGlyph;

#define SB_HUD_ROWS 5
#define SB_HUD_COLS 2
#define SB_HUD_COL_CHARS 26   /* each column is 26 characters wide, so a row fits the game's 52-character box */
#define SB_HUD_LABEL_MAX 24

typedef struct SbHudEntry {
    uint8_t glyphs[3];   /* SbGlyph, SB_GLYPH_NONE terminated */
    uint8_t combo;       /* 1 = hold the glyphs together, 0 = any one of them */
    char    label[SB_HUD_LABEL_MAX];
} SbHudEntry;

/* The name page's on-screen keyboard, shown under the HUD box: four rows of SB_KB_COLS keys (digits, letters and
 * the few signs a name may hold), then Caps, Space and Done. Positions are in key cells. */
#define SB_KB_ROWS 5u
#define SB_KB_COLS 11u
#define SB_KB_MAX  48u  /* room for the 45 keys: 11 + 11 + 11 + 9, then Caps, Space, Done */
typedef struct SbHudKey {
    char    label[6];
    uint8_t row, col;    /* the key's cell */
    uint8_t width;       /* in cells */
    uint8_t pad;
} SbHudKey;

typedef struct SbHud {
    char       title[56];
    SbHudEntry entries[SB_HUD_ROWS][SB_HUD_COLS];
    uint8_t    kb_count;  /* keys in kb, 0: no keyboard */
    uint8_t    kb_sel;    /* the key picked */
    uint8_t    kb_pad[2];
    SbHudKey   kb[SB_KB_MAX];
} SbHud;

/* "Load stage" page: the host lists the .sbstage files it finds (sb_list_sbstage) into import_names when a player
 * opens the page (import_refresh), and loads the one picked (import_request, sb_editor_import_sbstage). */
#define SB_IMPORT_MAX  32
#define SB_IMPORT_NAME 40

typedef struct SbEditor {
    bool          active;        /* true = in-game edit mode, false = live match/playtest */
    uint8_t       export_request; /* 1 + the port that picked Export in the stage menu; the host exports and clears it */
    uint8_t       import_refresh; /* 1 + the port that opened the Load stage page: the host fills import_names */
    uint8_t       import_request; /* 1 + the index in import_names picked; the host loads it and clears this */
    SbPlayerState players[SB_ED_MAX_PLAYERS];
    SbEdDoc       doc;
    uint32_t      undo_count;
    uint32_t      redo_count;
    SbEdDoc       undo_stack[SB_ED_UNDO_DEPTH];
    SbEdDoc       redo_stack[SB_ED_UNDO_DEPTH];
    /* The baked stage's shapes, so the editor can edit them too (sb_editor_load_baked, from the base_stage.json that
     * mu_export.py --install writes). A shape tagged with `baked` that still matches its entry
     * here is drawn by the baked stage; once changed or deleted the host hides the baked one (its DObj or mover
     * joint, and its collision group) and the live pool draws the changed one. */
    uint16_t      baked_count;                 /* 0: the baked stage is not editable */
    uint16_t      baked_pad;
    char          bake_id[32];                 /* the launch these belong to; the layer file carries it */
    char          layer_bake_id[32];           /* the bake_id the loaded layer file was written for ("" none) */
    SbEdShape     baked[SB_ED_MAX_SHAPES];     /* each shape as baked */
    bool          baked_ok[SB_ED_MAX_SHAPES];  /* false: the editor cannot hold it (it stays as baked) */
    int16_t       baked_ref[SB_ED_MAX_SHAPES][3]; /* collision group, DObj on map gobj 0's layout joint, mover on
                                                   * map gobj 6 (joints 1 + 2m, 2 + 2m); -1 for none */
    uint16_t      baked_static;                /* static shapes (DObjs) and movers the bake had: checked by the host */
    uint16_t      baked_movers;
    uint16_t      baked_obj_count;             /* the launched stage's flippers and item spawners */
    uint16_t      baked_title_card;            /* the launched stage's title card setting and name */
    char          baked_name[24];
    SbEdObject    baked_objects[SB_ED_MAX_OBJECTS];
    /* Load stage page (at the end, so the fields above keep their offsets) */
    uint8_t       import_count;
    uint8_t       import_pad[3];
    char          import_names[SB_IMPORT_MAX][SB_IMPORT_NAME];
} SbEditor;

/* sizeof(SbEditor), for tests that reach the fields at its end. */
SB_API uint32_t sb_editor_size(void);

SB_API void sb_editor_init(SbEditor* ed, const char* name);
SB_API void sb_editor_load_preset(SbEditor* ed, uint8_t preset);

/* Single-player convenience wrapper (steps port 0). */
SB_API void sb_editor_step(SbEditor* ed, const SbEditorInput* in);

/* Online / multiplayer deterministic step for up to `player_count` (1..4) simultaneous players. */
SB_API void sb_editor_step_multi(SbEditor* ed, const SbEditorInput* inputs, uint32_t player_count);

SB_API bool sb_editor_undo(SbEditor* ed);
SB_API bool sb_editor_redo(SbEditor* ed);
SB_API bool sb_editor_mirror_selected(SbEditor* ed, uint8_t port);
SB_API bool sb_poly_crosses(const float pts[][2], uint8_t n);

SB_API int  sb_editor_save_json(const SbEditor* ed, const char* path);
/* Reads the launched stage (SB_BASE_STAGE) into ed->baked: returns how many shapes, or -1. Call after
 * sb_editor_load_json. Then sb_editor_adopt_baked puts the baked shapes into the document (unless the layer file
 * was written for this launch, when it already holds them, edited), or turns baked editing off when they do not
 * fit (returns false). */
SB_API int  sb_editor_load_baked(SbEditor* ed, const char* path);
SB_API bool sb_editor_adopt_baked(SbEditor* ed);
/* Whether doc shape i is a baked shape left as baked (the baked stage draws it). */
SB_API bool sb_editor_shape_pristine(const SbEditor* ed, uint16_t i);
/* Whether baked shape b is still shown by the baked stage (present and unchanged). */
SB_API bool sb_editor_baked_shown(const SbEditor* ed, uint16_t b);
SB_API int  sb_editor_load_json(SbEditor* ed, const char* path);
/* Whole small text file into buf (NUL terminated, at most cap - 1 bytes): bytes read, or -1. */
SB_API int  sb_read_text_file(const char* path, char* buf, uint32_t cap);
SB_API int  sb_remove_file(const char* path);

/* Files of the in-game editor, relative to the game folder. SB_EXPORT_REQUEST / SB_EXPORT_STATUS are the old bridge
 * to the retired browser editor's server: the game no longer writes them. */
#define SB_INGAME_STAGE   "Mods/StageBuilder/ingame_stage.json"
#define SB_BASE_STAGE     "Mods/StageBuilder/base_stage.json"
#define SB_EXPORT_REQUEST "Mods/StageBuilder/export_request.json"
#define SB_EXPORT_STATUS  "Mods/StageBuilder/export_status.txt"

/* Export straight from the game, with no editor server: writes <dir>/<slug>.sbstage, the Stage Builder's shareable
 * stage file (docs/stage_builder.md, "Shareable stages"): a zip, stored, with stage.json (what
 * sb_editor_save_json writes, a StageDoc) and meta.json. It holds no game data: whoever gets it bakes it from their
 * own disc. Writes the file's path to out_path (cap bytes). 0 on success, -1 when it cannot be written. */
#define SB_EXPORT_DIR "Mods/StageBuilder/exports"
#define SB_SBSTAGE_FORMAT_VERSION 1
SB_API int  sb_editor_export_sbstage(const SbEditor* ed, const char* dir, char* out_path, uint32_t cap);
/* Whether the stage has a name of the player's own (Stage Settings, Name): its export is then <slug>.sbstage. */
SB_API bool sb_editor_export_named(const SbEditor* ed);

/* Import, the other way: the .sbstage files (anyone's, shared) a player drops into SB_IMPORT_DIR, and the game's own
 * exports, are listed on the stage menu's Load stage page; picking one replaces the stage in the editor, which draws
 * it with the live pool (no bake). The file is checked as stagebuilder/sbstage.py does: a stored (uncompressed) zip
 * of stage.json and meta.json (and an optional preview.png), nothing else, a format_version the game knows, and a
 * stage.json of at most SB_IMPORT_MAX_JSON bytes. */
#define SB_IMPORT_DIR "Mods/StageBuilder/imports"
/* Stages the player downloaded from the launcher, and the base stages some of them need (sb_base.c). */
#define SB_LIBRARY_DIR "Mods/StageBuilder/library"
#define SB_IMPORT_MAX_JSON 32000
/* The .sbstage files in dir, sorted by name, up to max: their file names into names (SB_IMPORT_NAME each, the
 * extension dropped when it would not fit). Returns how many, 0 when the folder is missing. */
SB_API uint32_t sb_list_sbstage(const char* dir, char (*names)[SB_IMPORT_NAME], uint32_t max);
/* Load path into the editor, keeping the players' cursors and edit mode. 0 on success; otherwise -1 with a short
 * reason for the HUD in err (cap bytes). */
SB_API int  sb_editor_import_sbstage(SbEditor* ed, const char* path, char* err, uint32_t cap);

SB_API int  sb_editor_save_slot(const SbEditor* ed, const char* dir, uint32_t slot);
SB_API int  sb_editor_load_slot(SbEditor* ed, const char* dir, uint32_t slot);

/* Format private text menu/HUD strictly for `local_port` (invisible to all other players online). */
SB_API int  sb_editor_hud_text_for_player(const SbEditor* ed, uint8_t local_port, char* buf, uint32_t cap);
/* The same HUD as structured rows (returns false when the editor is closed). sb_editor_hud_text_for_player is
 * this layout written out as text, with the glyphs spelled out. */
SB_API bool sb_editor_hud_layout(const SbEditor* ed, uint8_t local_port, SbHud* out);
/* A glyph's spelled-out name ("A", "C-Stick", "D-Pad Up", ...) and the letter drawn inside its shape ("" for
 * sticks and the D-Pad, which are drawn as shapes alone). */
SB_API const char* sb_glyph_name(uint8_t glyph);
SB_API const char* sb_glyph_letter(uint8_t glyph);
/* Text for the game's SisLib text (HSD_SisLib_803A67EC), which knows only letters, digits, space and " ' , - . :
 * and reads any other byte as the first half of a two-byte Shift-JIS character: a lone "&", "!" or "_" (keys on the
 * name keyboard, and any stage name) took the string's end with it and went on encoding stack garbage, which filled
 * the match's small SisLib heap (0x4800) and stopped the game. The symbols the font has become their full-width
 * pairs, anything else a space. Off Melee Unlocked (MU_NATIVE) the result also stays within what the retail
 * encoder's 128-byte buffer holds, its kerning bytes counted. Writes at most cap - 1 bytes and a NUL, never half a pair; returns the length. */
SB_API uint32_t sb_sis_text(char* out, uint32_t cap, const char* in);
/* Single-player convenience wrapper (formats port 0). */
SB_API int  sb_editor_hud_text(const SbEditor* ed, char* buf, uint32_t cap);

SB_API int  sb_editor_build_sbb2(const SbEditor* ed, uint8_t* out, uint32_t cap);

#endif /* SB_EDITOR_H */
