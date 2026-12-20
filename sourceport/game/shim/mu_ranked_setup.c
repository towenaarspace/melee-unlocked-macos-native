/* GPL-3.0-or-later. Screen port of slippi-ssbm-c d7174ca,
 * Scenes/Ranked/GameSetup.c:17-171,630-842. A1 owns every packet, rule,
 * timeout, transport teardown, ready handshake and finalized match selection. */
#include <mu_native.h>
#include <mu_ranked_setup_online.h>
#include "mu_ranked_widgets.h"
#include <string.h>
#include <melee/gm/gm_1601.h>
#include <melee/gm/gm_1A36.h>
#include <melee/gm/gmscene.h>
#include <melee/lb/lbaudio_ax.h>
#include <sysdolphin/baselib/controller.h>

static MuRankedSetupView view;
static MuRankedWidgets* widgets;
static unsigned previous_status, panic_step;
static unsigned disconnect_frames, holding_disconnect, leave_frames, friends_gone_frames;
int mu_lobby_set_games(void);
static MuYgRanks cached_ranks;
static int cached_ranks_ok;
static unsigned cached_ranks_frames;

/* The vanilla widgets re-read the ranks once a second (header_ranks) and, after a forfeit, at 4 Hz
 * until the result arrives (forfeit_lines). The Redesigned screen skips those widgets, so it keeps the
 * same cadence here: a rank still being fetched when the screen loads shows up once it lands. A
 * failed read keeps the last good ranks. */
static void rui_refresh_ranks(const MuRankedSetupModel* model)
{
    MuYgRanks fresh;
    const unsigned period = model->status == MU_SETUP_DISCONNECTED ? 15u : 60u;
    if (++cached_ranks_frames < period) return;
    cached_ranks_frames = 0;
    if (mu_ranked_read_ranks(&fresh)) {
        cached_ranks = fresh;
        cached_ranks_ok = 1;
    }
}

static unsigned char rui_setup_rank_id(const MuYgRank* r)
{
    if (!r || !r->known || !r->placed) return 0;
    if (r->tier == 6) return 19;
    if (r->tier < 1 || r->tier > 5 || r->division < 1 || r->division > 4) return 0;
    return (unsigned char) (1 + 3 * (r->tier - 1) + (r->division == 1 ? 2 : r->division == 2 ? 1 : 0));
}

static void rui_publish_ranked_setup(const MuRankedSetupModel* model, const MuRankedSetupView* v)
{
    const MuMatchState* ms = mu_slippi_match_state();
    const char* names[2] = { NULL, NULL };
    const char* codes[2] = { NULL, NULL };
    unsigned char rank_tier[2] = { 0, 0 };
    unsigned char rank_div[2] = { 0, 0 };
    unsigned char rank_id[2] = { 0, 0 };
    float rating[2] = { __builtin_nanf(""), __builtin_nanf("") };
    const char* rank_labels[2] = { NULL, NULL };
    unsigned local = model ? (model->local_player & 1u) : 0u;
    if (ms != NULL) {
        names[0] = ms->names[0]; names[1] = ms->names[1];
        codes[0] = ms->codes[0]; codes[1] = ms->codes[1];
    }
    if (cached_ranks_ok) {
        const MuYgRank* rp[2];
        int p;
        rp[local] = &cached_ranks.self;
        rp[!local] = &cached_ranks.opponent;
        for (p = 0; p < 2; ++p) {
            if (rp[p]->known) {
                rank_tier[p] = rp[p]->tier;
                rank_div[p] = rp[p]->division;
                rank_id[p] = rui_setup_rank_id(rp[p]);
                rating[p] = rp[p]->placed ? ((float) rp[p]->rating / 10.0f) : __builtin_nanf("");
                rank_labels[p] = rp[p]->label;
            }
        }
    }
    mu_rui_note_ranked_setup(model, v, names, codes, rank_tier, rank_div, rank_id, rating, rank_labels);
}

static void disconnect_display(const MuRankedSetupModel* model, unsigned down)
{
    if (model->status != MU_SETUP_DISCONNECTED) return;
    if (mu_lobby_set_games() && leave_frames >= 90) return;   /* a Friends set this player left: straight back to the room */
    /* A1 has already sent the abnormal completion and closed the connection.
     * Defer only its queued UI-scene exit, so the error remains readable. This
     * is the scene-loop flag (gm_801A4B60), never match/simulation state. */
    if (!holding_disconnect) {
        if (mu_gm_engine_state()->unk_C != 1) return;
        mu_gm_engine_state()->unk_C=0;
        holding_disconnect=1;
    }
    if (mu_lobby_set_games() && ++friends_gone_frames > 45) down=MU_SETUP_A;   /* the room is still there: back after a moment */
    if (!mu_ranked_disconnect_wait(&disconnect_frames,down)) gm_801A4B60();
}

void mu_ranked_setup_load(void* data)
{
    const MuRankedSetupModel* model;
    (void)data;
    memset(&view, 0, sizeof view);
    previous_status = MU_SETUP_ACTIVE; panic_step = 255;
    disconnect_frames=holding_disconnect=leave_frames=friends_gone_frames=0;
    mu_ranked_setup_begin();
    model = mu_ranked_setup_model();
    /* minor_load:22-33: a tiebreak goes straight through A1's handshake. */
    widgets = model->set && model->set->tiebreak_num && model->status != MU_SETUP_DISCONNECTED ?
        NULL : mu_ranked_widgets_create(model);
    mu_ranked_view_sync(&view, model);
    cached_ranks_ok = mu_ranked_read_ranks(&cached_ranks);
    cached_ranks_frames = 0;
    rui_publish_ranked_setup(model, &view);
    mu_ranked_widgets_keys(widgets, gm_801677F0());
    if (!mu_rui_ranked_setup_active()) mu_ranked_widgets_draw(widgets, model, &view);
    disconnect_display(model,0);
    if (model->status == MU_SETUP_ACTIVE) lbAudioAx_80023F28(93);
}

void mu_ranked_setup_think(void)
{
    const MuRankedSetupModel* model = mu_ranked_setup_model();
    const MuRankedSetupStep* step;
    unsigned down, repeat;
    int port = gm_801677F0();
    mu_ranked_view_sync(&view, model);
    /* A Friends set can be left from here as a match can: B held for a second and a half (its tap still goes back). */
    if (model->status == MU_SETUP_ACTIVE)
        leave_frames = mu_lobby_set_games() && (gm_GetButtonsPressed((u8)port) & HSD_PAD_B) ? leave_frames + 1 : 0;
    if (leave_frames == 90) { lbAudioAx_80024030(2); mu_ranked_setup_leave(); }
    down = mu_ranked_pad_buttons(gm_GetButtonsTriggered(port));
    repeat = mu_ranked_pad_buttons(gm_801A36C0(port));
    if (mu_ranked_view_input(&view, model, down, repeat)) {
        if (mu_ranked_setup_submit(&view.draft, 0)) lbAudioAx_80024030(1);
    } else if (down || repeat) {
        step = mu_ranked_setup_current(model);
        if (step && step->player == model->local_player) lbAudioAx_80024030(2);
    }
    {
        /* Tests only (MELEE_TEST_SET_AUTO=<tens of frames, 1-99>): this player's turns are taken after that long, as a timeout
         * takes them. */
        extern const char* mu_test_getenv(const char* name);
        const char* after = mu_test_getenv("MELEE_TEST_SET_AUTO");
        step = mu_ranked_setup_current(model);
        if (after != NULL && step && step->player == model->local_player) {
            unsigned n = 0;
            for (; *after >= '0' && *after <= '9' && n < 100; ++after) n = n * 10 + (unsigned) (*after - '0');
            if (n && model->frames == n * 10) mu_ranked_setup_submit(NULL, 1);
        }
    }
    /* Publish half-filled strikes and dialog costumes BEFORE a timeout tick. */
    if (view.step == model->step && model->status == MU_SETUP_ACTIVE)
        mu_ranked_setup_set_draft(&view.draft);
    {
        /* The step that was the opponent's before this frame (a strike, a stage or a character pick). */
        const MuRankedSetupStep* before = mu_ranked_setup_current(model);
        const unsigned step_before = model->step;
        const int theirs = before && before->player != model->local_player && model->status == MU_SETUP_ACTIVE;
        mu_ranked_setup_frame();
        /* The opponent finished their step: the confirm sound, as for the player's own, so a player
         * looking away hears that it is their turn (player request, 1.0.20). */
        if (theirs && model->step != step_before && model->status == MU_SETUP_ACTIVE) {
            lbAudioAx_80024030(1);
            OSReport("ranked setup: the opponent finished step %u (sound)\n", step_before);
        }
    }
    mu_ranked_view_sync(&view, model);
    step = mu_ranked_setup_current(model);
    if (step && step->player == model->local_player && panic_step != model->step &&
        model->frames >= (unsigned)(step->seconds > 3 ? step->seconds-3 : 0)*60) {
        lbAudioAx_80024030(4); panic_step = model->step;
    }
    if (model->status == MU_SETUP_DISCONNECTED && previous_status != MU_SETUP_DISCONNECTED)
        lbAudioAx_80024030(3);
    previous_status = model->status;
    /* Tiebreaks ordinarily have no screen; a failed handshake still needs one. */
    if (!widgets && model->status == MU_SETUP_DISCONNECTED) widgets=mu_ranked_widgets_create(model);
    disconnect_display(model,down);
    if (mu_rui_ranked_setup_active()) rui_refresh_ranks(model);
    rui_publish_ranked_setup(model, &view);
    mu_ranked_widgets_keys(widgets, port);   /* rebinding keys mid-screen shows at once */
    if (!mu_rui_ranked_setup_active()) mu_ranked_widgets_draw(widgets, model, &view);
}

void mu_ranked_setup_exit(void* data)
{
    (void)data;
    mu_rui_clear_ranked_setup();
    mu_ranked_setup_set_draft(NULL);
    mu_ranked_widgets_free(widgets); widgets = NULL;
    mu_ranked_setup_end();
}
