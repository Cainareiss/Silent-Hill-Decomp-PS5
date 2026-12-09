#include "game.h"
#ifdef __PROSPERO__
#include <stdio.h>
#include "ps5_boot_trace.h"
static unsigned int s_ps5BootTraceFrame;
static void Ps5BootTraceFrame(const char* stage)
{
    char line[128];
    if (s_ps5BootTraceFrame == 0 || s_ps5BootTraceFrame > 3) return;
    snprintf(line, sizeof(line), "Game frame %u: %s", s_ps5BootTraceFrame, stage);
    ps5_boot_stage("a", line);
}
#define PS5_LOOP_TRACE(stage) Ps5BootTraceFrame(stage)
#else
#define PS5_BOOT_ONCE(stage) ((void)0)
#define PS5_LOOP_TRACE(stage) ((void)0)
#endif


#ifdef SH_PC_PORT
#include "sh_log.h"
#include "pc_config.h"
#include "xa_player.h"
#include "pc_msg_voice.h"
#include "pc_dark_harry.h"
#include "pc_pause_menu.h"
#include <SDL_timer.h>
#include <math.h>
extern void PsyX_EndScene(void);
extern void PsyX_UpdateInput(void);
extern float g_PsyX_FogColor[3];
extern int g_PcHorPlusEnabled;
extern int g_PsxSkipFramebufferStore;
extern int g_PcAllowDebugControls;
int g_PcMapScreenActive = 0; /* set while paper-map overlay is displayed */
extern int  g_PsyX_FrameInterp;
extern void PsyX_FrameInterp_CaptureWorld(const short* rot, const int* trans, int worldValid, int tickHz);
extern void PsyX_FrameInterp_SetActors(const int* xyz, const int* ids, int count);

/* 1 once this frame's Gfx_InGameDraw has submitted the world. The fog-colored
 * clear is only correct on a frame that actually drew the world behind it; on a
 * frame that drew nothing it IS the visible image, which is the grey flash. */
int g_PcWorldDrawnThisFrame = 0;
/* How often MainLoop is producing frames right now, for frame
 * interpolation: it has to know how long a tick lasts to space the frames
 * it adds. 0 = uncapped. */
static int s_PcFrameTickHz = 0;

/* The framing the WORLD was last actually drawn with. HUD elements that lay
 * themselves out earlier in the frame than the world is submitted (the minimap
 * does, in Pc_MinimapUpdate) must follow this rather than the live
 * g_PcHorPlusEnabled: that global is also driven to 0 for 2D screens, so a
 * menu frame made the minimap re-lay-out for 4:3 and visibly snap back on the
 * next world frame. Latched only where the world is submitted, so menus and
 * transitions cannot move it. */
int g_PcWorldHorPlus = 0;

/* What the per-frame gate decided, i.e. the framing the 2D UI pass (OT2) wants.
 * The world pass asserts Hor+ for itself at submission, which is right for the
 * world but must NOT leak into the UI: on the frame the inventory opens, both
 * passes run, and the UI -- authored for a 320-wide frame -- came out squished
 * toward the centre when drawn through the widened world ortho. OT0 and OT2 are
 * separate GsDrawOt calls, so each can use its own value. */
int g_PcHorPlusGate = 0;
/* Set by a freeze-frame state (pause, map messages) when it hands control back,
 * instead of dropping g_PsxPresentLastFrame on the spot. See the release below. */
int g_PcFreezeReleasePending = 0;
/* Set by open_main when a blocking FMV returns. The movie's whole runtime lands
 * in the next frame's dt; the game clock never ran during it on PSX either, so
 * it must not become cutscene catch-up debt. */
int g_PcFmvClockDiscard = 0;

/* [SLOWFRAME] phase clocks. A stall report needs to say WHICH part of the frame
 * took the time -- "worst=9470ms" in [PERF] separates a stall from slow
 * rendering and then stops being useful. Stamped at five fixed points in the
 * loop and read back only on a frame over the threshold, so this costs five
 * SDL_GetTicks calls a frame and prints nothing on a healthy run. */
static unsigned int s_sfTop, s_sfUpdStart, s_sfUpdEnd, s_sfFsqEnd, s_sfSwapEnd;
#include <stdio.h>
#include <SDL_scancode.h>
#include <SDL_mouse.h>
extern u8 g_WorldEnvWork[];
#define PC_WorldEnvWork (*(s_WorldEnvWork*)g_WorldEnvWork)
#include "bodyprog/view/vw_main.h"
#include "bodyprog/view/structs.h"
extern VC_WORK vcWork;
extern void vcGetNowCamPos(VECTOR3* cam_pos);
extern void vcGetNowWatchPos(VECTOR3* watch_pos);
extern const unsigned char* g_sdlKeyboardState;
#include "dbg_overlay.h"
#include "map_registry.h"
#include "texpack_lazy.h"
#endif
#include <psyq/libetc.h>

#include "bodyprog/bodyprog.h"
#include "bodyprog/demo.h"
#include "bodyprog/events/events_main.h"
#include "bodyprog/screen/background_draw.h"
#include "bodyprog/screen/screen_data.h"
#include "bodyprog/screen/screen_draw.h"
#include "bodyprog/screen/screen_fade.h"
#include "bodyprog/screen/vsync.h"
#include "bodyprog/sys/joy.h"
#include "bodyprog/text/text_draw.h"
#include "bodyprog/math/math.h"
#include "bodyprog/collision/ray.h"
#include "bodyprog/memcard.h"
#include "bodyprog/sound/sound_system.h"
#include "screens/b_konami/b_konami.h"
#include "control_style.h"

#include "bodyprog/memcard.h"
#include "bodyprog/sys/game_main.h"
#include "screens/stream/stream.h"
#include "screens/options.h"
#include "screens/credits/credits.h"
#include "screens/saveload.h"
#include "screens/b_konami/b_konami.h"
#include "bodyprog/game_boot/game_load.h"
#include "bodyprog/item_screens.h"
#include "screens/saveload.h"


// ========================================
// GLOBAL VARIABLES
// ========================================

s32 g_Demo_FrameCount = 0;
s32 g_WarmBootTimer = 0;

// ========================================
// STATIC VARIABLES
// ========================================

static s32 g_PrevVBlanks = 0;

#ifdef SH_PC_PORT
/* Packet buffer corruption detection canaries */
/* With preloading, up to ~25 chunks render (5x5 grid around player).
 * Each chunk uses ~40KB of primitives. 25 * 40 = 1MB. 2MB gives headroom.
 * Whole-town mode submits the whole in-view cone (~60+ chunks) at once, so the
 * arena is enlarged and the whole-map submit budget (bodyprog_80040B74.c) is
 * sized well under it â€” the old 1.2MB budget was throttling the draw set to ~19
 * chunks. 16MB fits ~400 chunks; normal play still uses <2MB. */
#define PC_PKTBUF_SIZE (16 * 1024 * 1024)
#define PC_CANARY_SIZE 64
#define PC_CANARY_VAL  0xDE
static PACKET* s_PcPacketBufs[2] = { NULL, NULL };
static PACKET* s_PcPacketBufEnds[2] = { NULL, NULL };

/* Bytes of primitives the frame's state update wrote: how much the frame
 * draws, which is what set the console's frame time (xa_seek_model.c). */
int g_PcFramePacketBytes = 0;

/* Exposes the active packet arena's end so the wide-LM drawer (pc_wide_lm_draw.c)
 * can bounds-check every emit â€” the GsOUT_PACKET_P arena has no emit-time guard,
 * and a dense modded model can emit far more prims than any stock walker. */
PACKET* Pc_PacketBuf_End(void)
{
    return s_PcPacketBufEnds[g_ActiveBufferIdx];
}
#endif

// Audio task for `SD_Call` meant to load base VAB audios.
static u16 g_baseVabAudiosTaskId[] = {
   160,
   162,
   0
};

static void (*g_GameStateUpdateFuncs[])(void) = {
    GameState_Boot_Update,
    GameState_KonamiLogo_Update,
    GameState_KcetLogo_Update,
    GameState_MovieIntroFadeIn_Update,
    GameState_AutoLoadSavegame_Update,
    GameState_MovieIntroAlternate_Update,
    GameState_MovieIntro_Update,
    GameState_MainMenu_Update,
    GameState_LoadSavegameScreen_Update,
    GameState_MovieOpening_Update,
    GameState_LoadMapScreen_Update,
    GameState_InGame_Update,
    GameState_MapEvent_Update,
    GameState_ExitMovie_Update,
    GameState_ItemScreens_Update,
    GameState_PaperMapScreen_Update, // idx 15 = GameState_PaperMapScreen; merge mis-set this to LoadMapScreen_Update -> black map + spawn-reset teleport to (0,0,0)
    GameState_LoadSavegameScreen_Update,
    GameState_DebugMoviePlayer_Update,
    GameState_Options_Update,
    GameState_LoadStatusScreen_Update,
    GameState_LoadMapScreen_Update,
    GameState_Unk15_Update
};

// ========================================
// DEBUG CAMERA (PC PORT)
// ========================================

#ifdef SH_PC_PORT
int g_DebugCamEnabled = 0;  /* 0 = normal camera, 1 = debug camera */
int g_DebugFogDisabled = 0; /* 0 = fog normal, 1 = fog forced off (debug cam only) */
int g_DebugNoWallCollision = 0;  /* 0 = wall collision on, 1 = walk through walls */
int g_PcGodMode = 0;             /* 1 = god mode: no combat damage + health held full. ONE shared flag toggled by the `god` console cmd AND debug key 7, so turning it off either way fully disables it. */
int g_PcInfiniteAmmo = 0;        /* 1 = firing does not spend ammo. Suppresses the two decrements and lets an empty clip fire; never writes to the inventory, so no round is ever added or removed. */
int g_DebugNoFloorCollision = 0; /* 0 = floor collision on, always on (toggle removed) */
int g_DebugThirdPersonCam = 0;   /* 0 = game camera, 1 = static third-person follow cam */
int g_DebugNoTarget = 0;         /* 0 = normal AI detection, 1 = enemies ignore Harry */
/* Quick options fast-forward TOGGLE. Separate from PsyCross's
 * g_skipSwapInterval, which the Ctrl+F5 hold owns and clears on key-up:
 * sharing one variable would let a key release cancel a menu toggle. The
 * game clock speeds up when EITHER is set. */
int g_PcFastForward = 0;
int g_DebugAnimKfView = 0;       /* 1 = freeze Harry's whole skeleton on g_DebugAnimKf for keyframe inspection */
int g_DebugAnimKf = 588;         /* absolute keyframe index posed while g_DebugAnimKfView is on (588 = gun-forward) */
int g_DebugAnimKfMax = 0;        /* keyframeCount of Harry's active anim header, published by Player_Update for the inspector panel */
int g_DebugAnimPlaying = 0;      /* 1 = loop the selected keyframe range (P) instead of freezing on one frame */
int g_DebugAnimKfStart = 0;      /* selected loop range start (absolute keyframe) */
int g_DebugAnimKfEnd   = 0;      /* selected loop range end (absolute keyframe) */
s32 g_DebugAnimRate    = Q12(15.0f); /* loop playback rate (q19_12 kf/sec @30fps); copied from the source anim when constant */
int g_DebugViewNpcSlot = -1;     /* keyframe viewer target: -1 = Harry, else g_SysWork.npcs[] slot */
int g_DebugAnimPlayGen = 0;      /* bumped on each play (re)start so the loop cursor re-seeds */
s32 g_TpsCamYaw = 0;             /* TPS orbit yaw (Q12), independent from Harry's body */
/* Pixels of mouse travel the look code has seen, accumulated for the life of
 * the process. Read by pc_dark_harry.c, which must NOT call
 * SDL_GetRelativeMouseState itself -- the call in Pc_TpsCamera_Apply is the
 * only place gameplay drains the accumulator, so a second reader would eat the
 * camera's own motion. A running total rather than a per-frame flag, because a
 * flag would sit latched at "moved" on every frame that code does not run (the
 * classic camera, where the mouse steers nothing at all). */
unsigned g_PcMouseLookTravel = 0;
s32 g_TpsCamPitch = 0;           /* TPS orbit pitch (Q12) */
/* Camera eye + forward (unit Q12) published each frame by Pc_TpsCamera_Apply for
 * free-aim: the aim ray is cast from g_TpsCamPos along g_TpsCamFwd (screen-center
 * reticle == camera forward). Read by Player_CombatUpdate. */
VECTOR3 g_TpsCamPos = { 0, 0, 0 };
VECTOR3 g_TpsCamFwd = { 0, 0, Q12(1.0f) };
/* First-person camera eye offset in Harry's local frame (vx=right, vy=up [Y-up
 * is negative], vz=forward), rotated by his BODY yaw each frame to place the eye
 * between his arms. Captured via the L cam-pos log key or the numpad tuner. */
extern int g_PcFpsCam;
VECTOR3 g_PcFpsOffset = { -29, -6836, 919 }; /* FPS eye BASELINE in Harry's BODY frame (all weapons); vx=right, vy=up(neg), vz=forward. Head-follow sway rides on top. */
VECTOR3 g_PcAltCamViewFwd = { 0, 0, 4096 }; /* TPS/OTS view-forward, WORLD space Q12, for the flashlight_follow_aim beam */
VECTOR3 g_PcFpsViewFwd = { 0, 0, 4096 };     /* FPS view-forward, WORLD space Q12; published each FPS frame for the head-mounted flashlight */
VECTOR3 g_PcFpsEyePos  = { 0, 0, 0 };        /* FPS eye WORLD pos (Q19.12); flashlight origin in FPS */
VECTOR3 g_PcFlashlightShadowWorld = { 0, 0, 0 }; /* physical flashlight WORLD pos (Q19.12), captured before the FPS eye-override; drives the shadow-map light so FPS shadows match third person */
/* FPS melee arm-clearance dolly (Pc_TpsCamera_Apply): smoothed pull distance, and
 * the "head visible" publish read by world_draw.c â€” once the dolly is genuinely
 * behind Harry's head, the head draws again so the pulled-back swing reads as a
 * brief third-person beat instead of a headless body. */
static s32 s_FpsSwingPull   = 0; /* Q12 */
int g_PcFpsSwingHeadShow = 0;
/* Published each FPS frame for the KP_5 tuner log: the running head-sway reference
 * (== idle-mean head-local once settled) and the instantaneous head-local. Logging
 * the settled ref at idle gives the constant needed to bake a FIXED sway reference. */
VECTOR3 g_PcFpsHeadRefDbg   = { 0, 0, 0 };
VECTOR3 g_PcFpsHeadLocalDbg = { 0, 0, 0 };
/* Which device last drove the aim/look: 0 = mouse, 1 = controller. Sticky (holds
 * the last device while look input is momentarily idle). Read by Pc_AimAssistFind
 * to pick a mouse-light vs controller-strong (auto-aim) assist window. */
int g_PcAimDevice = 0;
int g_SH_PostFireTrace = 0;      /* Frames remaining of verbose post-fire main-loop tracing */
int g_SH_AlwaysMlTrace = 0;      /* 1 = unconditional ML_TRACE every frame; flip to 0 once silent crashes are diagnosed */
int g_DebugUnlockFps = 0;        /* 0 = fps_cap from config, 1 = uncapped (debug toggle) */
static int g_DebugCamInited = 0;
static int g_DebugCamTogglePrev = 0; /* for edge detection on toggle key */
static int g_DebugFogTogglePrev = 0;
static VECTOR3 g_DebugCamPos;
static VECTOR3 g_DebugCamLookAt;
static q3_12 g_DebugCamAngleY = 0;
static q3_12 g_DebugCamAngleX = 0; /* pitch/tilt: positive = look down, negative = look up */


/* FPS eye position actually applied this frame; read by the L-key re-log so its
 * LOCAL OFFSET reflects the live first-person camera. */
static VECTOR3       g_PcCamAppliedPos    = {0, 0, 0};
static int           g_PcCamAppliedValid  = 0;

/* TPS orbit camera application. Promoted out of the debug-only path: runs
 * whenever the TPS control style is active (g_DebugThirdPersonCam, mirrored
 * from g_ControlStyle), with or without allow_debug_controls. Mouse delta
 * orbits the camera around Harry; body-yaw follow + movement live in
 * player_control.c's TPS branch. */
/* True while a scripted scene owns the screen. The alternate cameras (TPS/OTS/FPS)
 * must stand down for these â€” otherwise the follow/eye camera overrides the scripted
 * shot and the scene plays from the wrong place (Harry's sewer ladder descent being
 * the obvious one). Standing down does NOT freeze the view: vcMoveAndSetCamera has
 * already placed the game's own camera this frame, so skipping our override simply
 * lets that camera through.
 *
 * A letterboxed cinematic is unambiguous. Everything else is a scene only when the
 * script drives BOTH the camera and Harry â€” neither half is sufficient alone:
 *
 *  - The camera flags alone (VC_USER_CAM_F / VC_USER_WATCH_F, raised by
 *    vcUserCamTarget / vcUserWatchTarget) are also raised by the maps' own boss and
 *    region cameras during ORDINARY gameplay. map7_s03 re-raises them every single
 *    frame of the final boss fight, so keying on them alone would leave the alternate
 *    camera dead for that entire fight.
 *
 *  - g_Player_DisableControl alone (Player_ControlFreeze) is raised by every text box
 *    and every item pickup, which freeze Harry but never touch the camera. Keying on
 *    it alone would pop the view to the classic angle and back on every memo and
 *    every item taken â€” Event_ItemTake freezes at EventState_Initialize, several
 *    frames before Gfx_PickupItemAnimate pauses the world, so there is a live window.
 *
 * Both together hold exactly for the scripted scenes: the sewer descent, the DMS
 * cutscenes, the scripted camera moves.
 *
 * SysState_ReadMessage is excluded outright â€” examining a memo is never a scene, not
 * even in the few areas whose region camera happens to hold the camera flags up
 * during gameplay. control_style.c makes the same carve-out. */
extern u8 g_Player_DisableControl; /* bodyprog/player.h */

/* Non-static: the per-vertex flashlight override (bodyprog_80055028.c) gates
 * its FPS-eye aim on this too, so the flashlight follows the FPS eye only when
 * the FPS camera is actually the view (not during scripted scenes/cutscenes). */
int Pc_ScriptOwnsScene(void)
{
    if ((g_SysWork.sysFlags & SysFlag_CutsceneActive) ||
        g_SysWork.cutsceneBorderState != CutsceneBorderState_None)
        return 1;

    /* States the PLAYER opened, not a script: reading a message, examining an
     * item, the inventory / map / options / save screens, pause. They all freeze
     * control, and the room-entry camera leaves VC_USER_* raised for the whole
     * room, so the test below saw "a script owns the view" and stood the
     * alternate camera down -- a one-frame snap to the classic camera on the way
     * into and out of every examine and every menu. A real cutscene is caught by
     * the branch above, so nothing here can hide one. */
    switch (g_SysWork.sysState)
    {
        case SysState_ReadMessage:
        case SysState_StatusMenu:
        case SysState_MapScreen:
        case SysState_OptionsMenu:
        case SysState_SaveMenu0:
        case SysState_SaveMenu1:
        case SysState_GamePaused:
            return 0;

        default:
            break;
    }

    /* The inventory is a gameState change, not a lingering sysState: on its entry
     * tick SysState_StatusMenu_Update sets gameState = GameState_LoadStatusScreen
     * and immediately bounces sysState BACK to Gameplay. The switch above was
     * therefore live for almost no time, and that frame fell through to the test
     * below -- which is true, because opening the menu freezes control while the
     * room-entry camera still has VC_USER_* raised. That is the one classic-camera
     * frame on the way into the inventory. Pause and the map screen stay in their
     * own sysState, which is why neither of them shows it. */
    switch (g_GameWork.gameState)
    {
        case GameState_LoadStatusScreen:
        case GameState_InventoryScreen:
        case GameState_LoadMapScreen:
        case GameState_PaperMapScreen:
        case GameState_SaveScreen:
        case GameState_OptionScreen:
            return 0;

        default:
            break;
    }

    return (vcWork.flags & (VC_USER_CAM_F | VC_USER_WATCH_F)) && g_Player_DisableControl;
}

/* Pc_ScriptOwnsScene, minus the post-load fade-in of a room/area transition.
 *
 * The camera cares only about who is DRIVING the view, and during a transition
 * the script genuinely is (the third branch trips on every single door: the
 * room-entry camera raises the camera flags while control is still frozen).
 * Overrides that change the LOOK of the frame need the narrower question --
 * "is an authored shot on screen?" -- because the camera a transition hands
 * back is the ordinary room camera the player is about to play under. Dropping
 * the per-pixel flashlight's whole-scene dim across that boundary would flash
 * the room's brightness on the frame control returns, twice per door.
 *
 * Letterboxed cinematics stay scenes even while they fade, so the first branch
 * of Pc_ScriptOwnsScene is answered before the fade is consulted. Deliberately
 * derived from the one predicate instead of being spelled out again: a second
 * independent notion of "in a cutscene" is how the camera and the lighting end
 * up standing down on different frames. */
int Pc_ScriptOwnsShot(void)
{
    if ((g_SysWork.sysFlags & SysFlag_CutsceneActive) ||
        g_SysWork.cutsceneBorderState != CutsceneBorderState_None)
        return 1;

    if ((g_Screen_FadeStatus & 0x7) >= ScreenFadeState_FadeInStart)
        return 0;

    return Pc_ScriptOwnsScene();
}

/* Alternate-camera FOV (degrees of horizontal FOV on the 4:3 frame): override the
 * GTE projection distance ONLY during interactive alternate-camera gameplay. FPS
 * uses fps_fov, Thirdperson and Over-the-Shoulder use tps_fov. Menus, cutscenes,
 * scripted scenes and the Classic fixed cameras always keep the game's own
 * projection. H = 160 / tan(fov/2).
 *
 * The game's own projection distance in gameplay is g_GameWork.gsScreenHeight, and
 * gameplay runs PROGRESSIVE â€” Screen_Init(SCREEN_WIDTH, false) â€” so H is 224, not
 * 240. On the 320-wide frame that is a true horizontal FOV of 2*atan(160/224) =
 * 71.1 deg, which is why both fps_fov and tps_fov default to 71.1: they map back to
 * H = 224, the exact value vcExecCamera already set this frame, so the defaults are
 * a genuine no-op. Do NOT use 67.4 (H = 240) â€” that is the interlaced height and is
 * narrower than the game's real gameplay FOV.
 *
 * Called on BOTH exits of Pc_TpsCamera_Apply, including the stand-down path: the
 * restore has to run even when the camera body is skipped, or the FOV stays
 * clamped onto the scripted shot for the whole scene. */
static int Pc_AltCamStateOk(void);

#ifdef SH_PC_PORT
/* Screens that may run at the user's fps cap instead of the hard one-vblank wait
 * every non-gameplay state takes.
 *
 * Deliberately a short list rather than "anything that isn't gameplay". These
 * are the screens with nothing running underneath them: no animation stepping,
 * no DMS, no world simulation â€” just a cursor and some 2D. The INVENTORY is
 * excluded on purpose even though it looks like a menu: it spins live item
 * models and rides the same carousel timing gameplay does. Cutscenes are
 * excluded twice over â€” they never reach here, and Pc_ScriptOwnsShot clamps
 * them to 60 inside the pacing block anyway.
 *
 * menu_fps_unlock = 0 puts all of it back. */
static int Pc_ScreenFpsUnlocked(void)
{
    extern int Pc_MouseCursor_PuzzleActive(void);

    if (!g_PcConfig.menuFpsUnlock)
    {
        return 0;
    }

    switch (g_GameWork.gameState)
    {
        case GameState_MainMenu:
        case GameState_OptionScreen:
        case GameState_PaperMapScreen:
            return 1;

        case GameState_InGame:
            /* In-game options and the map screen only; the inventory
               (SysState_StatusMenu) is intentionally absent. */
            if (g_SysWork.sysState == SysState_OptionsMenu ||
                g_SysWork.sysState == SysState_MapScreen)
            {
                return 1;
            }
            break;

        default:
            break;
    }

    /* Cursor puzzles run over a frozen world and already scale their cursor by
     * dt, so they are safe to let loose. */
    return Pc_MouseCursor_PuzzleActive() ? 1 : 0;
}
#endif

static void Pc_CameraFov_Update(int standDown)
{
    static int s_fovApplied = 0;
    float      fov          = 0.0f;

    /* Apply the alt-cam FOV whenever the alt camera BODY is active this frame. The
     * caller passes the decision it made rather than re-testing Pc_ScriptOwnsScene:
     * the two must agree, and they did not during a room transition in first person,
     * where the camera keeps the FPS eye (fpsSnapThroughLoad) but the FOV dropped to
     * the game projection for the whole fade-in. Restricting to SysState_Gameplay
     * would be wrong for the same reason: examine (SysState_ReadMessage) and item
     * pickup keep the alt camera rendering, so pinning the FOV there pops it. */
    /* Item pickup stands the FOV down to the game's own projection. Unlike
     * examine (ReadMessage, world live -> removing FOV would pop the view),
     * Gfx_PickupItemAnimate PAUSES the world: OT0 holds only the item model over
     * a frozen backdrop, so the only thing reprojected is the item itself. With
     * the alt-cam FOV applied, the picked-up item was scaled/positioned by
     * fps_fov/tps_fov (reported). Standing down draws it at the exact projection
     * the pickup animation was authored for, and because the backdrop is frozen
     * the player's view does not change at all. */
    {
        extern int g_PcPickupItemActive;
        if (g_PcPickupItemActive)
            standDown = 1;
    }

    if (Pc_AltCamStateOk() && !standDown)
    {
        if (g_PcFpsCam)
            fov = g_PcConfig.fpsFov;
        else if (g_ControlStyle == ControlStyle_Ots)
            fov = g_PcConfig.otsFov;
        else if (g_ControlStyle == ControlStyle_Tps)
            fov = g_PcConfig.tpsFov;
    }

    if (fov > 0.0f)
    {
        /* Float tan + round-to-nearest so a default tps_fov (71.1) lands on EXACTLY
         * H = 224 = gsScreenHeight, i.e. the projection the game already had. */
        float t = tanf(fov * (3.14159265f / 360.0f));
        s32   h = (t > 0.001f) ? (s32)((160.0f / t) + 0.5f) : g_GameWork.gsScreenHeight;
        if (h < 16)  h = 16;
        if (h > 512) h = 512;
        SetGeomScreen(h);
        s_fovApplied = 1;
    }
    else if (s_fovApplied)
    {
        /* Restore the game's CURRENT projection, not the gameplay default: on
         * the first frame of a letterboxed cutscene the border zoom ramp
         * (cutscene_border.c vcChangeProjectionValue) may already own
         * geom_screen_dist, and vcExecCamera applied it earlier this frame --
         * writing gsScreenHeight here stomped that value for one frame. In
         * plain gameplay geom_screen_dist == gsScreenHeight, so this write is
         * value-identical there. */
        SetGeomScreen(vcWork.geom_screen_dist);
        s_fovApplied = 0;
    }
}

/* gameStates the alternate camera must keep being applied on. InGame is the
 * obvious one; the inventorçyêÚ$z{-®éÜj×ÑÑ•É‰½à‰…ÉÌ¸}AÍá]½É±‘YM¡¥™Ğ€¡AÍåÉ½ÍÌ°½¹Í½±”(€€€€€€€€€¨ÙÍ¡¥™Ñ€¤ÍÑ…åÌÑ¡”±¥Ù”µÑÕ¹…‰±”…µ½Õ¹Ğ¥¸AM`Õ¹¥ÑÌ¸€¨¼(€€€€€€€ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ€€}AÍá¥á•‘…µÑ¥Ù”ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ€€}AÍáÕÑÍ•¹•Ñ¥Ù”ì(€€€€€€€€€€€•áÑ•É¸™±½…Ğ}AÍá]½É±‘YM¡¥™Ğì(€€€€€€€€€€€•áÑ•É¸™±½…Ğ}AÍáÕÑÍ•¹•YM¡¥™Ğì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ€€}AA¥­ÕÁ%Ñ•µÑ¥Ù”ì(€€€€€€€€€€€€¼¨½¹Í½±”Ù•ÉÑ¥…°…¹¡½È¸Q¡”€‰É•…°Í%¹¥ĞÍ•¹ÑÉ•Ì½¸Ñ¡”(€€€€€€€€€€€€€¨€ÈĞÀµ±¥¹”MI8€¡=d€ÄÈÀ¤ˆÑ¡¥Ì½µµ•¹ĞÕÍ•Ñ¼±…¥´¥Ì9=Pİ¡…Ğ(€€€€€€€€€€€€€¨É•Ñ…¥°‘½•Ì€´´‘¥Í…ÍÍ•µ‰±•€ÈÀÈØ´Àà´Èä°Í%¹¥ĞÍ€ ÁààÀÀäÔĞÍ¤(€€€€€€€€€€€€€¨½µÁÕÑ•ÌA=M%Q%=8€ô€¡!]À¼È°Y]À¼È¤€ô€ ÄØÀ°€ÄÄÈ¤™É½´Ñ¡”(€€€€€€€€€€€€€¨Í%¹¥ÑÉ…Á …ÉÌ°…¹ÍM•ÑÉ…İ	Õ™™=™™Í•Ğ€ ÁààÀÀäÑĞ¤Ñ¡•¸…±±Ì(€€€€€€€€€€€€€¨M•Ñ•½µ=™™Í•Ğ¡A=M%Q%=8¹à€¬AM=Mam¥‘át°A=M%Q%=8¹ä€¬AM=Mem¥‘át¤°(€€€€€€€€€€€€€¨İ¡•É”AM=L¥ÌÑ¡”I\	UHÌYI4½É¥¥¸¸M¼½¹Í½±”Ì=d¥Ì(€€€€€€€€€€€€€¨€ÄÄÈÁ±ÕÌİ¡•É•Ù•ÈÑ¡”‰…¬‰Õ™™•ÈÍ¥ÑÌ°…¹Ñ¡¥Ì€¬à¥Ì„(€€€€€€€€€€€€€¨½µÁ•¹Í…Ñ¥½¸™½È¡½ÜAÍåÉ½ÍÌ…ÉÉ¥•ÌÑ¡…Ğ½É¥¥¸¥¹ÍÑ•…°¹½Ğ„(€€€€€€€€€€€€€¨½¹Í½±”½¹ÍÑ…¹Ğ¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨%Ğ¥Ì±•™Ğ…Ğ€à‰•…ÕÍ”Ñ¡…Ğ¥Ìİ¡…Ğİ…ÌÙ…±¥‘…Ñ•½¸ÍÉ••¸°‰ÕĞ(€€€€€€€€€€€€€¨¥Ğİ…ÌÙ…±¥‘…Ñ•İ¡¥±”Í%5QI%`ÈÍÑ¥±°ÍÅÕ…Í¡•Ñ¡”İ½É±Ñ¼€ÜÔ”(€€€€€€€€€€€€€¨Ù•ÉÑ¥…±±ä€¡™¥á•€ÈÀÈØ´Àà´Èä¤°Í¼¥Ğ¥ÌÑ¡”™¥ÉÍĞÑ¡¥¹œÑ¼É”µ¡•¬(€€€€€€€€€€€€€¨……¥¹ÍĞ„½¹Í½±”…ÁÑÕÉ”¹½ÜÑ¡…ĞÑ¡”Á¥ÑÕÉ”¥Ì„Ñ¡¥ÉÑ…±±•È¸(€€€€€€€€€€€€€¨Q¡¥Ì‰±½¬ÉÕ¹Ì•Ù•Éä™É…µ”¥¸•Ù•ÉäÍÑ…Ñ”°Í¼Ñ¡”‰…Í”±¥Ù•Ì¡•É”(€€€€€€€€€€€€€¨€¡Ñ¡”Í%¹¥ĞÍ‰½½ĞÙ…±Õ”¥ÌÍÑ½µÁ•‰äÑ¡¥Ì…ÍÍ•ÉĞ¤¸Q¡”­¹½‰Ì(€€€€€€€€€€€€€¨€¡ÙÍ¡¥™Ğ½ÕÑÍ¡¥™Ğ¤…É”‘•±Ñ…Ì=8Q=@½˜Ñ¡”…¹¡½È¸€¨¼(€€€€€€€€€€€€¼¨Q¡”…¹¡½ÈY1U±¥Ù•Ì¥¸A}]½É±‘¹¡½É=™ä ¤…‰½Ù”5…¥¹1½½À€´´(€€€€€€€€€€€€€¨½¹”¥µÁ±•µ•¹Ñ…Ñ¥½¸°Í¡…É•İ¥Ñ Ñ¡”İ½É±µÍÕ‰µ¥ÍÍ¥½¸…ÍÍ•ÉĞ¥¸(€€€€€€€€€€€€€¨™á}%¹…µ•É…Ü¸]¡…ĞÑ¡¥Ì•¹µ½˜µ™É…µ”…ÍÍ•ÉĞÍÑ¥±°½İ¹Ì¥ÌÑ¡”(€€€€€€€€€€€€€¨%Q4µAMLa5AQ%=8è‘ÕÉ¥¹œ„Á¥­ÕÀ°Ñ¡”Ù…±Õ”Í•Ğ¡•É”¥Ìİ¡…Ğ(€€€€€€€€€€€€€¨Ñ¡”¥Ñ•´Á…ÍÌÁÉ½©•ÑÌİ¥Ñ ½¸Ñ¡”9aP™É…µ”€¡Ñ¡”ÍÑ…Ñ”ÕÁ‘…Ñ”(€€€€€€€€€€€€€¨ÉÕ¹Ì‰•™½É”Ñ¡¥Ì…ÍÍ•ÉĞ°Í¼•Ù•ÉåÑ¡¥¹œ¥ĞÁÉ½©•ÑÌÕÍ•ÌÑ¡”(€€€€€€€€€€€€€¨ÁÉ•Ù¥½ÕÌ™É…µ”ÌÙ…±Õ”¤¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡”Á¥­ÕÀ½Ñ…­”ÍÉ••¸•ÑÌÑ¡”iI<‰…Í•±¥¹”€´´‘¼¹½Ğ(€€€€€€€€€€€€€¨É”µ±¥Ñ¥…Ñ”Ñ¡¥Ì€¡¥Ğ¡…Ì™±¥Àµ™±½ÁÁ•Ñİ¥”¤è(€€€€€€€€€€€€€¨€äÅÜÙ•ˆÀÜÍ•Ğ¥ĞÑ¼Í}¡•±‘]½É±‘=™ä€‰Ñ¼…±¥¸İ¥Ñ Ñ¡”(€€€€€€€€€€€€€¨™É½é•¸‰…­‘É½Àˆ°…¹ÕÍ•ÉÌÉ•Á½ÉÑ••Ù•Éä™¥á•µ…¹±”(€€€€€€€€€€€€€¨É½½´ÌÁ¥­ÕÀ¥Ñ•´øÈÀÕ¹¥ÑÌÑ½¼±½Ü¸Q¡”€¬ÈÀÙÍ¡¥™Ğ¥Ì„(€€€€€€€€€€€€€¨%a}9]=I1µ…µ•É„‰…¹µ…¥€¡˜àÔÔÀÔÔÄĞè±¥ÁÁ•€‰‰äÑ¡”(€€€€€€€€€€€€€¨ÁÉ½©•Ñ¥½¸°¹½ĞÑ¡”‘¥ÍÁ±…äì½Ñ¡•È…µ•É„µ½‘•Ì…É”(€€€€€€€€€€€€€¨Õ¹…™™•Ñ•ˆ¤ìÑ¡”Ñ…­”ÍÉ••¸ÍÑ…•Ì¥ÑÌ½İ¸…µ•É„…¹(€€€€€€€€€€€€€¨ÁÉ½©•Ñ¥½¸€¡ÍM•ÑAÉ½©•Ñ¥½¸ ÄÀÀÀ¤¤°İ¡¥ ¹•Ù•È¡…Ñ¡”(€€€€€€€€€€€€€¨ÅÕ¥É¬€´´½¸AM`‰½Ñ İ½É±…¹¥Ñ•´É…¸…Ğ½™™Í•Ğ€À¸Q¡”(€€€€€€€€€€€€€¨‰…­‘É½ÀÌ€¬ÈÀİ½É±É•¹‘•È…±É•…‘äÉ•ÁÉ½‘Õ•ÌÑ¡”AM`(€€€€€€€€€€€€€¨İ½É±¥µ…”°Í¼¥Ñ•´µ…Ğ´ÀÉ•ÁÉ½‘Õ•ÌÑ¡”AM`½µÁ½Í¥Ñ”¸(€€€€€€€€€€€€€¨9!=Ha5AQ%=8€ ÈÀÈØ´Àà´ÈÔ¤èÑ¡”Ñ…­”ÍÉ••¸­••ÁÌ(€€€€€€€€€€€€€¨±¥Ñ•É…°€ÀÉ…Ñ¡•ÈÑ¡…¸A}Q}	M}=d€´´¥ÑÌ¥Ñ•´½‰…­‘É½À(€€€€€€€€€€€€€¨±…å½ÕĞİ…ÌÙ…±¥‘…Ñ•É•Á•…Ñ•‘±äÕ¹‘•ÈÑ¡¥ÌÙ…±Õ”…¹Ñ¡”(€€€€€€€€€€€€€¨‰…­‘É½À¥Ì„ÍÉ••¸µÍÁ…”…ÁÑÕÉ”Ñ¡…Ğ‘½•Ì¹½Ğµ½Ù”(€€€€€€€€€€€€€¨İ¥Ñ Ñ¡”Q…¹¡½È¸¼¹½ĞÉ”µ±¥Ñ¥…Ñ”¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡”•á•µÁÑ¥½¸¥Ì…Ñ•½¸Ñ¡”İ½É±9=P‰•¥¹œ±¥Ù”µ‘É…İ¸è½¸Ñ¡”(€€€€€€€€€€€€€¨‰½Õ¹‘…Éä™É…µ•Ì½˜„½µµ½¸Á¥­ÕÀÑ¡”İ½É±ÍÑ¥±°É•¹‘•ÉÌİ¡¥±”(€€€€€€€€€€€€€¨Ñ¡”™±…œ¥ÌÕÀ°…¹„€À¡•É”ÕÍ•Ñ¼É•… Ñ¡”¹•áĞ™É…µ”Ì(€€€€€€€€€€€€€¨İ½É±ÁÉ½©•Ñ¥½¸€´´Ñ¡”€àµÉ½ÜÕÁİ…É™±¥¬½¸Á¥­ÕÀ½¹™¥É´¸(€€€€€€€€€€€€€¨Q¡”İ½É±ÁÉ½©•Ñ¥½¸¹¼±½¹•ÈÉ•…‘ÌÑ¡¥Ì…ÍÍ•ÉĞ…Ğ…±°€¡¥Ğ(€€€€€€€€€€€€€¨É”µ…ÍÍ•ÉÑÌ¥ÑÌ½İ¸…¹¡½È¥¸™á}%¹…µ•É…Ü¤°Í¼Ñ¡¥Ì…Ñ”½¹±ä(€€€€€€€€€€€€€¨‘•¥‘•Ìİ¡…ĞÑ¡”¥Ñ•´Á…ÍÌ¥¹¡•É¥ÑÌ¸€¨¼(€€€€€€€€€€€ÌÌÈ½™ä€ôA}]½É±‘¹¡½É=™ä ¤ì((€€€€€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹…µ”€˜˜(€€€€€€€€€€€€€€€}AA¥­ÕÁ%Ñ•µÑ¥Ù”€˜˜(€€€€€€€€€€€€€€€€…}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”€˜˜(€€€€€€€€€€€€€€€€…}AÍáÕÑÍ•¹•Ñ¥Ù”€˜˜(€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÕÑÍ•¹•	½É‘•ÉMÑ…Ñ”€ôôÕÑÍ•¹•	½É‘•ÉMÑ…Ñ•}9½¹”¤(€€€€€€€€€€€ì(€€€€€€€€€€€€€€€½™ä€ô€Àì(€€€€€€€€€€€ô((€€€€€€€€€€€M•Ñ•½µ=™™Í•Ğ À°½™ä¤ì((€€€€€€€ô((€€€€€€€€¼¨MÕÁÁÉ•ÍÌ‘¥Ñ¡•È½¸€Éµ½¹±äÍÑ…Ñ•Ì€¡±½½Ì°µ•¹ÕÌ°µ…ÀÍÉ••¸°(€€€€€€€€€¨¥¹Ù•¹Ñ½Éä°½ÁÑ¥½¹Ì°Í…Ù”½±½…¤¸¥Ñ¡•Èµ…­•Ì™±…ĞµÍ¡…‘•U$(€€€€€€€€€¨…ÉĞ±½½¬¡•İ•µÕÀ…Ğ¡¥ É•Í½±ÕÑ¥½¸¸-••À¥Ğ™½È€Í…µ•Á±…ä(€€€€€€€€€¨€¬ÕÑÍ•¹•Ì€¡%¹…µ”ÍÑ…Ñ”½Ù•ÉÌ‰½Ñ ¤°…¹™½ÈÑ¡”±½…‘¥¹œ(€€€€€€€€€¨ÍÉ••¹Ì€¡!…ÉÉäÉÕ¹¹¥¹œ°Ñ¡”…É•„Á¥ÑÕÉ•Ì¤°İ¡¥ Ñ¡”½¹Í½±”(€€€€€€€€€¨‘¥Ñ¡•ÉÌ±¥­”…µ•Á±…ä¸I•…‰äAÍåÉ½ÍÌÙ¥„(€€€€€€€€€¨•áÑ•É¸¥¹Ğ}AÍá¥Ñ¡•ÉMÕÁÁÉ•ÍÍ•¥¸AÍåa}É•¹‘•È¹ÁÀ¸€¨¼(€€€€€€€•áÑ•É¸¥¹Ğ}AÍá¥Ñ¡•ÉMÕÁÁÉ•ÍÍ•ì(€€€€€€€}AÍá¥Ñ¡•ÉMÕÁÁÉ•ÍÍ•€ô€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹…µ”ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}5…¥¹1½…‘MÉ••¸ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}1½…‘5…ÁMÉ••¸¤€ü€À€è€Äì((€€€€€€€€¼¨M•Ğ‰äÑ¡”…µ”€¡…µ•}ÍåÍ}ÍÑ…Ñ•Ì¹Œ¤İ¡¥±”„ÍÑ…Ñ”™É••é•ÌÑ¡”İ½É±…¹ÁÉ•Í•¹ÑÌ(€€€€€€€€€¨Ñ¡”…ÁÑÕÉ•=d…µ•Á±…ä™É…µ”‰•¡¥¹„µ•ÍÍ…”èÑ¡”±¥Ñ•É…°AUMÍÉ••¸(€€€€€€€€€¨…¹Ñ¡”µ…ÀµÍÉ••¸µ•ÍÍ…•Ì€ ‰$‘½¸Ğ¡…Ù”„µ…Àˆ€¼€‰Ñ½¼‘…É¬™½Èµ…Àˆ¤¸Q¡½Í”(€€€€€€€€€¨İ…¹ĞÑ¡”™½ä™É½é•¸Í•¹”‰•¡¥¹Ñ¡”Ñ•áĞ°9=P„‰±…¬€Éµµ•¹Ô±•…È¸€¨¼(€€€€€€€•áÑ•É¸¥¹Ğ}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”ì((€€€€€€€€¼¨=Ù•ÉÉ¥‘”‰…­É½Õ¹½±½Èİ¥Ñ ™½œ½±½È‘ÕÉ¥¹œ%¹…µ”¸(€€€€€€€€€¨™½œÁ…É…µÌ…É”Í•Ğ‰ä™á}±…Í¡±¥¡ÑUÁ‘…Ñ”™É½´Ñ¡”ÁÉ•Ù¥½ÕÌ™É…µ”Ì(€€€€€€€€€¨ÕÁ‘…Ñ”°Í¼Ñ¡•äÉ”Ù…±¥‰ä™É…µ”€È¬¸UÍ”Ñ¡”¹½Éµ…°ÍM½ÉÑ±•…ÈÁ…Ñ (€€€€€€€€€¨İ¡¥ AÍåÉ½ÍÌ¡…¹‘±•ÌÙ¥„…Ñ¥Ù•É…İ¹Ø¹¥Í‰œ¥¸AÍåa}	•¥¹M•¹”¸€¨¼(€€€€€€€¥˜€¡}A5…ÁMÉ••¹Ñ¥Ù”€˜˜€…}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”¤ì(€€€€€€€€€€€€¼¨A…Á•Èµµ…À€¼µ…ÀµÁ¥­ÕÀÍÉ••¹Ì€¡MÉ••¹}	…­É½Õ¹‘%µÉ…Ü¤ÉÕ¸Õ¹‘•È(€€€€€€€€€€€€€¨…µ•MÑ…Ñ•}5…ÁÙ•¹Ğ€ ÄÈ¤™½ÈÑ¡”Á¥­ÕÀ°Í¼Ñ¡”…µ•MÑ…Ñ”ôôÄÄ™½É¥¹œ‰•±½Ü(€€€€€€€€€€€€€¨¥ÌÍ­¥ÁÁ•…¹Ñ¡”Á¥±±…É‰½à‰…ÉÌ­•ÁĞÑ¡”ÍÑ…±”…µ•Á±…ä™½œ½±½È€¡É•…(€€€€€€€€€€€€€¨…Ì…É‰…”½½±Í•¹•Éä¤¸½É”‰±…¬Í¼Ñ¡”µ…ÀÍ¥ÑÌ½¸‰±…¬‰…ÉÌ±¥­”Ñ¡”(€€€€€€€€€€€€€¨¥¹Ù•¹Ñ½Éä¸€¡µ…ÀµÍÉ••¸5MMÍÑ…Ñ”™É••é•Ì€¬ÁÉ•Í•¹ÑÌÑ¡”™½ä™É…µ”(€€€€€€€€€€€€€¨¥¹ÍÑ•…ƒŠP•á±Õ‘•Ù¥„€…}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”Í¼¥Ğ­••ÁÌÑ¡”™½äÍ­ä¸¤€¨¼(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ô€Àì(€€€€€€€ô(€€€€€€€•±Í”¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹Ù•¹Ñ½ÉåMÉ••¸¤ì(€€€€€€€€€€€€¼¨=¹”µ™É…µ”]!%Q1M ½¸½Á•¹¥¹œÑ¡”¥¹Ù•¹Ñ½Éä¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Ù•Éä‰É…¹ ¡•É”¥Ì…Ñ•½¸…µ•MÑ…Ñ”°…¹Ñ¡”¥¹Ù•¹Ñ½ÉäÌ¥Ì(€€€€€€€€€€€€€¨¹½Ğ€ÄÄ°Í¼½¸¥ÑÌ™¥ÉÍĞ™É…µ”¹½¹”½˜Ñ¡•´É…¸…¹(€€€€€€€€€€€€€¨‰…­É½Õ¹É‘½±½ÈÍÑ¥±°¡•±Ñ¡”Ù…±Õ”…µ•Á±…ä±•™ĞÑ¡•É”ƒŠPÑ¡”(€€€€€€€€€€€€€¨=½±½ÕÈ¸ÍM½ÉÑ±•…ÈÑ¡•¸™¥±±•Ñ¡”İ¡½±”ÍÉ••¸İ¥Ñ ¥Ğ°…¹(€€€€€€€€€€€€€¨M¥±•¹Ğ!¥±°Ì™½œ¥Ì¹•…É±äİ¡¥Ñ”°Í¼¥ĞÉ•……Ì„İ¡¥Ñ”™±…Í (€€€€€€€€€€€€€¨Õ¹Ñ¥°Ñ¡”¥¹Ù•¹Ñ½Éä½Ğ™…È•¹½Õ Ñ¼Í•Ğ¥ÑÌ½İ¸‰±…¬¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨M…µ”‰ÕœÑ¡”Á…Á•Èµ…À¡…€ ‰Ñ¡”Á¥±±…É‰½à‰…ÉÌ­•ÁĞÑ¡”ÍÑ…±”(€€€€€€€€€€€€€¨…µ•Á±…ä™½œ½±½Èˆ¤…¹Ñ¡”Í…µ”™¥àèÍÑ…Ñ”Ñ¡”½±½ÕÈÉ…Ñ¡•È(€€€€€€€€€€€€€¨Ñ¡…¸¥¹¡•É¥Ğ¥Ğ¸AM`±•…É•µ•¹ÕÌÑ¼‰±…¬¸€¨¼(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ô€Àì(€€€€€€€ô(€€€€€€€•±Í”¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô€ÄÄ€˜˜(€€€€€€€€€€€€€€€€€¡}MåÍ]½É¬¹ÍåÍ±…Ì€˜MåÍ±…}ÕÑÍ•¹•Ñ¥Ù”¤€˜˜(€€€€€€€€€€€€€€€€}M…Ù•…µ•AÑÈ€„ô9U10€˜˜}M…Ù•…µ•AÑÈ´ùµ…Á%‘à€ôô5…Á%‘á}5@Í}LÀÈ¤ì(€€€€€€€€€€€€¼¨µ…ÀÍ}ÌÀÈÌ±•ÍÍ„Í•¹”°…¹=91d¥Ğ¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡”±•…È½±½ÕÈ¥Ìİ¡…Ñ•Ù•ÈÍ¡½İÌİ¡•É”¹¼•½µ•ÑÉä¥Ì‘É…İ¸¸(€€€€€€€€€€€€€¨Q¡”™½œµ½±½ÕÉ•±•…È¥Ì„A…‘‘¥Ñ¥½¸ÍÑ…¹‘¥¹œ¥¸™½È„Í­ä°(€€€€€€€€€€€€€¨İ¡¥ ¥ÌÉ¥¡Ğ±½½­¥¹œ½ÕÑİ…É…¹İÉ½¹œ±½½­¥¹œ%9Q<Í½µ•İ¡•É”è(€€€€€€€€€€€€€¨Ñ¡¥ÌÍ¡½Ğ™É…µ•ÌÑ¡”…¹Ñ¥ÅÕ”Í¡½ÀÌ½Á•¸‘½½È°…¹Ñ¡”Ù½¥(€€€€€€€€€€€€€¨‰•¡¥¹¥Ğ…µ”½ÕĞ™½œµÉ•äİ¡•É”Ñ¡”¡…É‘İ…É”ÁÕÑÌ‰±…¬¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨€Å•á•”ÁŒ…ÁÁ±¥•Ñ¡…ĞÉ•…Í½¹¥¹œÑ¼•Ù•ÉäÕÑÍ•¹”…¹¡…Ñ¼‰”(€€€€€€€€€€€€€¨É•Ù•ÉÑ•ƒŠP¥Ğ‰±…­•Ñ¡”M-d¥¸Ñ¡”½Á•¹¥¹œÍÑÉ••ĞÍ•¹”°İ¡¥ (€€€€€€€€€€€€€¨¥ÌÑ¡”Í…µ”€‰¹¼•½µ•ÑÉäˆ…Í”Á½¥¹Ñ¥¹œÑ¡”½Ñ¡•Èİ…ä¸9½Ñ¡¥¹œ…Ğ(€€€€€€€€€€€€€¨Ñ¡¥ÌÁ½¥¹Ğ¥¸Ñ¡”™É…µ”Í•Á…É…Ñ•Ì„‘½½Éİ…ä™É½´„Í­ä°Í¼Ñ¡”(€€€€€€€€€€€€€¨¡½¥”…¹¹½Ğ‰”µ…‘”‰äÉÕ±”ì¥Ğ¥Ìµ…‘”‰äÍ•¹”°™½ÈÑ¡”½¹”(€€€€€€€€€€€€€¨Í•¹”…¹å½¹”¡…ÌÉ•Á½ÉÑ•¸¹ä½Ñ¡•ÈÍ¡½ĞÑ¡…Ğ¹••‘Ì¥Ğ•ÑÌ(€€€€€€€€€€€€€¨…‘‘•¡•É”‘•±¥‰•É…Ñ•±ä°¡…Ù¥¹œ‰••¸±½½­•…Ğ¸€¨¼(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ô€Àì(€€€€€€€€€€€}AÍåa}½½±½ÉlÁt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹È€¼€ÈÔÔ¸Á˜ì(€€€€€€€€€€€}AÍåa}½½±½ÉlÅt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹œ€¼€ÈÔÔ¸Á˜ì(€€€€€€€€€€€}AÍåa}½½±½ÉlÉt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹ˆ€¼€ÈÔÔ¸Á˜ì(€€€€€€€ô(€€€€€€€•±Í”¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô€ÄÄ€˜˜}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}…µ•=Ù•È€˜˜(€€€€€€€€€€€€€€€€€…}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”¤ì(€€€€€€€€€€€€¼¨5=YHÉ•¹‘•ÉÌ¥ÑÌ½İ¸‘•…Ñ Í•¹”ìÑ¡”Í­ä¥Ìµ•…¹ĞÑ¼‰”‰±…¬Ñ¡•É”€´´(€€€€€€€€€€€€€¨‰ÕĞ½¹±ä½¹”Ñ¡”İ½É±¡…ÌÍÑ½ÁÁ•‰•¥¹œ‘É…İ¸¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡”€…}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”Ñ•ÍĞ¥ÌÑ¡”±…ÍĞ¥¹ÍÑ…¹”½˜Ñ¡”‰±…¬µÍ­ä(€€€€€€€€€€€€€¨™±…Í ‘•ÍÉ¥‰•™ÕÉÑ¡•È‘½İ¸°…¹Ñ¡”É•Á½ÉÑ•½¹”è‘å¥¹œÍ¹…ÁÁ•Ñ¡”Í­ä	1,™½È…‰½ÕĞ„(€€€€€€€€€€€€€¨Í•½¹İ¡¥±”Ñ¡”‘•…Ñ Á±…å•½ÕĞ¸MåÍMÑ…Ñ•}…µ•=Ù•É}UÁ‘…Ñ”‘½•Ì¹½ĞÍ•Ğ(€€€€€€€€€€€€€¨	µMÑ…ÑÕÍ±…}A…ÕÍ”Õ¹Ñ¥°¥ÑÌÍÑ•À€È°Í¼ÍÑ•ÁÌ€À…¹€Ä€´´Ñ¡”Í•ÑÕÀ™É…µ”(€€€€€€€€€€€€€¨…¹Ñ¡”¡…±˜µÍ•½¹™…‘”µ½ÕĞ½Ù•ÈÑ¡”‰½‘ä€´´ÍÑ¥±°ÉÕ¸Ñ¡”…µ•Á±…äİ½É±(€€€€€€€€€€€€€¨ÕÁ‘…Ñ”…¹‘É…Ü€¡Ñ¡”…Ñ”¥Ì½¸Ñ¡”Á…ÕÍ”™±…œ°¹½Ğ½¸ÍåÍMÑ…Ñ”¤¸½É¥¹œ(€€€€€€€€€€€€€¨Ñ¡”±•…È‰±…¬Ñ¡•É”Á…¥¹Ñ•Ñ¡”Õ¹½Ù•É•™½œ½Í­äÉ•¥½¸‰±…¬Õ¹‘•È„(€€€€€€€€€€€€€¨±¥Ğİ½É±°•á…Ñ±ä…Ì5•¹ÕÑ¥Ù”ÕÍ•Ñ¼¸É½´ÍÑ•À€ÈÑ¡”İ½É±¥Ì½¹”°(€€€€€€€€€€€€€¨Ñ¡”™±…œ¥Ì±•…È°…¹Ñ¡¥Ì‰É…¹ ‰±…­ÌÑ¡”5=YHÑ•áĞ…¹‘•…Ñ µÑ¥À(€€€€€€€€€€€€€¨ÍÉ••¹Ì…Ì¥Ğ…±İ…åÌ‘¥¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡¥Ì‰É…¹ ÕÍ•Ñ¼1M<™½É”‰±…¬½¸…¹ä…µ•MÑ…Ñ”ôôÄÄ™É…µ”İ¥Ñ (€€€€€€€€€€€€€¨MåÍ±…}5•¹ÕÑ¥Ù”ƒŠPÑ¡…Ğİ…ÌÑ¡”½¹”µ™É…µ”	1,µM-d1M ½¸½Á•¹¥¹œÑ¡”(€€€€€€€€€€€€€¨ÍÑ…ÑÕÌµ•¹Ô€¼µ…À¸5•¹ÕÑ¥Ù”¥ÌÍ•Ğ½¸Ñ¡”M5™É…µ”Ñ¡”‰ÕÑÑ½¸¥ÌÁÉ•ÍÍ•(€€€€€€€€€€€€€¨€¡MåÍMÑ…Ñ•}…µ•Á±…å}UÁ‘…Ñ”°ÍåÍMÑ…Ñ”Í•Ğ¥µµ•‘¥…Ñ•±ä¤İ¡¥±”…µ•MÑ…Ñ”¥ÌÍÑ¥±°(€€€€€€€€€€€€€¨%¹…µ” ÄÄ¤…¹™á}%¹…µ•É…ÜÍÑ¥±°É•¹‘•ÉÌÑ¡”™Õ±°İ½É±°Í¼™½É¥¹œÑ¡”(€€€€€€€€€€€€€¨±•…È‰±…¬Á…¥¹Ñ•Ñ¡”Õ¹½Ù•É•™½œ½Í­äÉ•¥½¸‰±…¬Õ¹‘•È„±¥Ğİ½É±™½È(€€€€€€€€€€€€€¨½¹”™É…µ”€¡µ…Àè™½ÈÑ¡”İ¡½±”MÉ••¹…‘”¤¸Q¡”•¹Õ¥¹”€Éµ•¹ÕÌÉ”µ‰±…¬(€€€€€€€€€€€€€¨‰…­É½Õ¹É‘½±½ÈÑ¡•µÍ•±Ù•Ì½¹”Ñ¡•ä…É”…ÑÕ…±±äÕÀ€¡¥¹Ù•¹Ñ½Éä½½ÁÑ¥½¹Ì…Ğ(€€€€€€€€€€€€€¨Ñ¡•¥È½İ¸…µ•MÑ…Ñ”ìÁ…Á•Èµ…ÀÙ¥„}A5…ÁMÉ••¹Ñ¥Ù”…‰½Ù”¤°Í¼Ñ¡”(€€€€€€€€€€€€€¨ÑÉ…¹Í¥Ñ¥½¸™É…µ”µÕÍĞ­••ÀÑ¡”=±•…ÈÑ¼µ…Ñ Ñ¡”İ½É±ÍÑ¥±°‰•¥¹œ‘É…İ¸¸(€€€€€€€€€€€€€¨¥á•ÌÑ¡”™±…Í ½¸‰½Ñ ÍÑ…ÑÕÌ…¹µ…À]%Q!=UPÉ”µ…Éµ¥¹œ}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”(€€€€€€€€€€€€€¨€¡Ñ¡”É•Ù•ÉÑ•¡½±°ŒÈÜÔÅ˜ÄÔ¼É„ÈÈØÁ„ÔÜ°İ¡¥ Á½¥Í½¹•Ñ¡”YI4™É…µ•‰Õ™™•È(€€€€€€€€€€€€€¨™••‘‰…¬€´øÁ½ÍĞµ±½Í”Í­ä½Á¥±±…É‰½à¡½ÍĞ¤¸€¨¼(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ô€Àì(€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ô€Àì(€€€€€€€ô(€€€€€€€•±Í”¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô€ÄÄ€˜˜A}]½É±‘¹Ù]½É¬¹¥Í½¹…‰±•¤ì(€€€€€€€€€€€€¼¨Õ±±ÍÉ••¸€É‰…­É½Õ¹ÍÉ••¹Ì€¡•±¥ÁÍ”½Á±…Ñ•Ì‘½½ÉÌ°¥Ñ•´(€€€€€€€€€€€€€¨¥¹ÍÁ•Ñ¥½¸¤µÕÍĞ±•…ÈÑ¼Ñ¡”…µ”Ì½İ¸½±½È€¡‰±…¬¤ƒŠP½¸AM`(€€€€€€€€€€€€€¨Ñ¡”™½œÙ½¥¥Í¸ĞÑ¡”±•…È½±½È°Í¼Ñ¡•Í”ÍÉ••¹Ìİ•É”¹•Ù•È(€€€€€€€€€€€€€¨™½œµÑ¥¹Ñ•¸‰œÉ‘!•±€¡µ…¥¹Ñ…¥¹•Õ¹½¹‘¥Ñ¥½¹…±±ä…‰½Ù”¤¥ÌÑ¡”(€€€€€€€€€€€€€¨Ñ¥µ”µ‰…Í•€ˆÉ‰…­É½Õ¹‘É…İ¸İ¥Ñ¡¥¸Ñ¡”±…ÍĞ€ÌÀÁµÌˆÍ¥¹…°Ñ¡…Ğ(€€€€€€€€€€€€€¨‰É¥‘•ÌÑ¡”™•Üµ™É…µ”Q%4µÍİ…À…ÁÌ‘ÕÉ¥¹œÁÕéé±”¥¹Ñ•É…Ñ¥½¹Ì¸€¨¼(€€€€€€€€€€€€¼¨Q¡”™½œ±•…È½¹±äµ…­•ÌÍ•¹Í”…ÌÑ¡”Í­ä	!%9„‘É…İ¸İ½É±ì½¸„(€€€€€€€€€€€€€¨İ½É±µ±•ÍÌ™É…µ”¥Ğ%LÑ¡”İ¡½±”¥µ…”€¡Ñ¡”É•ä™±…Í €ÑˆÌÈÄÌäØÈ(€€€€€€€€€€€€€¨™¥á•¤¸Q¡…ĞÑ•ÍĞ¡…ÌÑ¼…Ñ”Ñ¡”™½œ…ÍÍ¥¹µ•¹Ğ°9=PÑ¡¥Ìİ¡½±”(€€€€€€€€€€€€€¨‰É…¹ €´´Ñ¡”•±¥ÁÍ”½Á±…Ñ•Ì‘½½ÈÍÉ••¹Ì‘É…Ü„€É‰…­É½Õ¹…¹(€€€€€€€€€€€€€¨¹¼İ½É±°Í¼…Ñ¥¹œÑ¡”‰É…¹ Í­¥ÁÁ•Ñ¡”‰œÉ‘!•±‰±…¬‰•±½Ü…¹(€€€€€€€€€€€€€¨±•™ĞÑ¡•´½¸Ñ¡”ÍÑ…±”™½œÉ•ä¸€¨¼(€€€€€€€€€€€¥˜€ …‰œÉ‘!•±€˜˜€¡}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”ñğ}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”¤¤ì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹Èì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹œì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹ˆì(€€€€€€€€€€€ô•±Í”ì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È€ô€Àì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ€ô€Àì(€€€€€€€€€€€€€€€}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ€ô€Àì(€€€€€€€€€€€ô(€€€€€€€€€€€}AÍåa}½½±½ÉlÁt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹È€¼€ÈÔÔ¸Á˜ì(€€€€€€€€€€€}AÍåa}½½±½ÉlÅt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹œ€¼€ÈÔÔ¸Á˜ì(€€€€€€€€€€€}AÍåa}½½±½ÉlÉt€ôA}]½É±‘¹Ù]½É¬¹™½œ¹½±½È¹ˆ€¼€ÈÔÔ¸Á˜ì(€€€€€€€ô(•¹‘¥˜(€€€€€€€51}QI ‰ÍM½ÉÑ±•…Èˆ¤ì(€€€€€€€ALÕ}1==A}QI ‰‰•™½É”™¥ÉÍĞ±•…È½‘É…ÜÁ…ÍÌˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨MÑ…¬…¹…ÉäƒŠP‘•Ñ•Ğ¥˜…¹åÑ¡¥¹œ½ÉÉÕÁÑ•½ÕÈÍÑ…¬™É…µ”€¨¼(€€€€€€€ì(€€€€€€€€€€€Ù½±…Ñ¥±”ÔÌÈ}ÍÑ…­…¹…Éä€ô€Áá	ì(•¹‘¥˜(€€€€€€€ÍM½ÉÑ±•…È¡}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹È°}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹œ°}…µ•]½É¬¹‰…­É½Õ¹É‘½±½È¹ˆ°€™}=É‘•É¥¹Q…‰±”Ám}Ñ¥Ù•	Õ™™•É%‘át¤ì(€€€€€€€51}QI ‰Á½ÍĞµÍM½ÉÑ±•…Èˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô€ÄÄ¤ì(€€€€€€€€€€€€¼¨M…¹¥Ñ¥é”%¹…µ”=PÀƒŠP½¹±ä…±±½Ü­¹½İ¸µÍ…™”É•¹‘•É¥¹œÁÉ¥µ¥Ñ¥Ù•Ì¸(€€€€€€€€€€€€€¨MÑÉ¥ÀI}5=€ ÁáÀ¤İ¡¥ É…Í¡•ÌAÍåÉ½ÍÌAÉ½•ÍÍÉ…İ¹Ø°(€€€€€€€€€€€€€¨±¥¹•Ì€ ÁàĞÀ¼ÁàÔÀ¤°…¹…¹äÕ¹­¹½İ¸ÑåÁ•Ì¸Q•áÑÕÉ”Á…”¥¹™¼¥Ì(€€€€€€€€€€€€€¨•µ‰•‘‘•¥¸A=1e}P½PÁÉ¥µÌÍ¼I}5=¥Í¸Ğ¹••‘•™½ÈÑ•áÑÕÉ•Ì¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨•™•¹Í¥Ù”èÙ…±¥‘…Ñ”ÕÈÁ½¥¹Ñ•È	=I‘•É•™•É•¹¥¹œ½¸•… (€€€€€€€€€€€€€¨¥Ñ•É…Ñ¥½¸¸A…ÉÑ¥±”ÍÁ…İ¹¥¹œ€¡¡…¹‘Õ¸µÕéé±”™±…Í °Í…µ”±…ÍÌ(€€€€€€€€€€€€€¨…ÌÑ¡”­¹¥™”=P½ÉÉÕÁÑ¥½¸™…µ¥±ä¤…¸İÉ¥Ñ”…É‰…”¹•áÑAÑÉÌ(€€€€€€€€€€€€€¨¥¹Ñ¼=P•¹ÑÉ¥•Ì°…¹Ñ¡”Á½ÍĞµÍM½ÉÑ±•…Èİ…±­•È¡¥ÑÌ½¹”°(€€€€€€€€€€€€€¨‘•É•™•É•¹•ÌÕÈ´ù½‘”½ÈÕÈ´ùÑ…œ°%9Y1%}A=%9QI}I¥¸(€€€€€€€€€€€€€¨5…¥¹1½½À‘¥É•Ñ±ä¸Q¡”•…É±¥•È¹•áĞµÁ½¥¹Ñ•È‰½Õ¹‘Ì¡•¬(€€€€€€€€€€€€€¨…Õ¡ĞÍ½µ”…Í•Ì‰ÕĞ¹½Ğ”¹œ¸…‘‘É•ÍÍ•ÌÑ¡…Ğ…É”¥¸Ù…±¥(€€€€€€€€€€€€€¨ÕÍ•ÈµÍÁ…”É…¹”‰ÕĞ¹½Ğ…ÑÕ…±±äÁÉ¥´µ•µ½Éä¸Y…±¥‘…Ñ”ÕÈ(€€€€€€€€€€€€€¨¥Ì¥¸½ÕÈÁ…­•Ğ‰Õ™™•È=HÑ¡”=P…ÉÉ…ä‰•™½É”É•…‘¥¹œ¥Ğ¸€¨¼(€€€€€€€€€€€Í=P¨½ĞÀ€ô€™}=É‘•É¥¹Q…‰±”Ám}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€ì(€€€€€€€€€€€€€€€=Q}Q¨ÕÈ€ô€¡=Q}Q¨¥½ĞÀ´ùÑ…œì(€€€€€€€€€€€€€€€¥¹ĞÜÈ€ô€Àì(€€€€€€€€€€€€€€€€¼¨½µÁÕÑ”Ù…±¥Á½¥¹Ñ•ÈÉ…¹•Ì½¹”½ÕÑÍ¥‘”Ñ¡”±½½À¸(€€€€€€€€€€€€€€€€€¨Í=P¹±•¹Ñ ¥Ì1=È½˜Ñ¡”•¹ÑÉä½Õ¹Ğ€¡AÍåÉ½ÍÌ(€€€€€€€€€€€€€€€€€¨Í±•…É=Ğ‘½•Ì¸€ô€Ä€ğğ½Ğ´ù±•¹Ñ¡€¤°Í¼™½ÈÑ¡”(€€€€€€€€€€€€€€€€€¨€ÈÀĞàµ•¹ÑÉä=P°±•¹Ñ €ôô€ÄÄ…¹Ñ¡”…ÉÉ…äÍÁ…¹Ì(€€€€€€€€€€€€€€€€€¨€ÈÀĞà€¨Í¥é•½˜¡Í=Q}Q¤€ô€ÈĞ-¸…É±¥•È$½µÁÕÑ•(€€€€€€€€€€€€€€€€€¨±•¹Ñ €¨Í¥é•½˜İ¡¥ …Ù”½¹±ä€ÄÌÈ‰åÑ•Ì…¹µ…‘”(€€€€€€€€€€€€€€€€€¨Ñ¡”Í…¹¥Ñ¥é•ÈÉ•©•Ğ•Ù•Éä±•¥Ñ¥µ…Ñ”•¹ÑÉäÁ…ÍĞÑ¡”(€€€€€€€€€€€€€€€€€¨™¥ÉÍĞ™•ÜƒŠPµ…¹¥™•ÍÑ¥¹œ…Ì½¹ÍÑ…¹Ğm=PµM9%QtÍÁ…´(€€€€€€€€€€€€€€€€€¨‘ÕÉ¥¹œÁ¥ÍÑ½°™¥É”€ ÔÀÀÀ¬…‰½ÉÑÌ¥¸„Í¥¹±”Ñ•ÍĞ(€€€€€€€€€€€€€€€€€¨Í•ÍÍ¥½¸¤İ¥Ñ¡½ÕĞ…ÑÕ…±±ä…Ñ¡¥¹œÑ¡”½ÉÉÕÁÑ¥½¸¸€¨¼(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÁ­Ñ1¼€€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥Í}AA…­•Ñ	Õ™Ím}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÁ­Ñ!¤€€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥Í}AA…­•Ñ	Õ™¹‘Ím}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}Ğ½Ñ1¼€€€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥½ĞÀ´ù½Éœì(€€€€€€€€€€€€€€€€¼¨±…µÀ±•¹Ñ Ñ¼„Í…¹”É…¹”¸I•…°=P±•¹Ñ ¥Ì€ÄÄ(€€€€€€€€€€€€€€€€€¨€ ÈÀĞà•¹ÑÉ¥•Ì¤ì…•ÁĞÕÀÑ¼€ÄØ€ ØÔÔÌØ•¹ÑÉ¥•Ì¤¸%˜(€€€€€€€€€€€€€€€€€¨Í=P¥ÑÍ•±˜İ…Ì±½‰‰•É•Ñ¼„¡Õ”±•¹Ñ Ñ¡”Í¡¥™Ğ(€€€€€€€€€€€€€€€€€¨İ½Õ±½Ù•É™±½ÜÍ¥é•}Ğ…¹Ñ¡”‰½Õ¹‘Ìİ¥¹‘½Ü‰•½µ•Ì(€€€€€€€€€€€€€€€€€¨€‰…¹åÑ¡¥¹œˆ°±•ÑÑ¥¹œİ¥±Á½¥¹Ñ•ÉÌÍ±¥ÀÑ¡É½Õ ¸€¨¼(€€€€€€€€€€€€€€€¥¹Ğ€€€€€€½Ñ1•¸€€ô€¡½ĞÀ´ù±•¹Ñ €ø€À€˜˜½ĞÀ´ù±•¹Ñ €ğô€ÄØ¤€ü€¡¥¹Ğ¥½ĞÀ´ù±•¹Ñ €è€Àì(€€€€€€€€€€€€€€€Í¥é•}Ğ€€€½Ñ¹Ğ€€ô€¡Í¥é•}Ğ¤Ä€ğğ½Ñ1•¸ì(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}Ğ½Ñ!¤€€€ô€¡½Ñ1¼€˜˜½Ñ1•¸¤€ü€¡½Ñ1¼€¬½Ñ¹Ğ€¨Í¥é•½˜¡Í=Q}Q¤¤€è½Ñ1¼ì(€€€€€€€€€€€€€€€€¼¨MÕ‰É½½Ğ=P‰½Õ¹‘Ì€¡Í•Ğ‰äÍM½ÉÑ=Ğ¥¸±¥‰Í}ÍÑÕˆ¹Œ¤¸(€€€€€€€€€€€€€€€€€¨A¥­ÕÀÍÉ••¸É•¥ÍÑ•ÉÌ}=É‘•É¥¹Q…‰±”Ä…Ì„ÍÕ‰É½½Ğ(€€€€€€€€€€€€€€€€€¨½˜=PÀì=PÄÌ‰Õ­•Ğ¹½‘•Ì¹••Ñ¼‰”…•ÁÑ•…Ì(€€€€€€€€€€€€€€€€€¨Ù…±¥¡…¥¸Á½¥¹Ñ•ÉÌ°½Ñ¡•Éİ¥Í”Ñ¡”ÑÉÕ¹…Ñ”µ½¸µ‰…´(€€€€€€€€€€€€€€€€€¨ÕÈÁ…Ñ ¡•É”•É…Í•ÌÑ¡”Á¥­•µÕÀ¥Ñ•´¸€¨¼(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÍÕ‰1¼€ô€À°ÍÕ‰!¤€ô€Àì(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}Ğ™…É1¼€ô€À°™…É!¤€ô€Àì(€€€€€€€€€€€€€€€•áÑ•É¸Ù½¥A}…É=Ñ}•Ñ	½Õ¹‘Ì¡Õ¥¹ÑÁÑÉ}Ğ¨±¼°Õ¥¹ÑÁÑÉ}Ğ¨¡¤¤ì(€€€€€€€€€€€€€€€ÍM½ÉÑ=Ñ}•ÑMÕ‰É½½Ñ	½Õ¹‘Ì ™ÍÕ‰1¼°€™ÍÕ‰!¤¤ì(€€€€€€€€€€€€€€€€¼¨]¡½±”µµ…À™…È±¥ÍĞ¹½‘•Ì°ÍÁ±¥•¥¹Ñ¼Ñ¡”±…ÍĞ‰Õ­•Ğ¸€¨¼(€€€€€€€€€€€€€€€A}…É=Ñ}•Ñ	½Õ¹‘Ì ™™…É1¼°€™™…É!¤¤ì(€€€€€€€€€€€€€€€€¼¨I%Q%0èÙ…±¥‘…Ñ”ÕÉ€	=I…¹ä™¥•±…•ÍÌƒŠP¥¹±Õ‘¥¹œ(€€€€€€€€€€€€€€€€€¨Ñ¡”±½½À½¹‘¥Ñ¥½¸Ì¥Í•¹‘ÁÉ¥´¡ÕÈ¤°İ¡¥ É•…‘ÌÕÈ´ù…‘‘È(€€€€€€€€€€€€€€€€€¨€¡„€ØĞµ‰¥ĞÁ½¥¹Ñ•È±½…¤¸%˜½ĞÀ´ùÑ…œ¥ÑÍ•±˜İ…Ì½ÉÉÕÁÑ•(€€€€€€€€€€€€€€€€€¨Ñ¼„İ¥±µ‰ÕĞµ¹½¸µ9U10Á½¥¹Ñ•È°Ñ¡”Ù•Éä™¥ÉÍĞ(€€€€€€€€€€€€€€€€€¨€…¥Í•¹‘ÁÉ¥´¡ÕÈ¥€™…Õ±ÑÌİ¥Ñ %9Y1%}A=%9QI}I(€€€€€€€€€€€€€€€€€¨€¡µ½ØÉ‘à±mÉ…áu€¤‰•™½É”½ÕÈ¥¸µ±½½ÀÕÉ=¬¡•¬•Ù•È(€€€€€€€€€€€€€€€€€¨ÉÕ¹Ì¸AÉ”µÙ…±¥‘…Ñ”°…¹É”µ¡•¬…ĞÑ½À½˜•Ù•Éä(€€€€€€€€€€€€€€€€€¨¥Ñ•É…Ñ¥½¸¸€¨¼(€€€€€€€€€€€€€€€€¼¨QÉ…¬ÁÉ•ØÍ¼İ”…¸QIU9QÑ¡”¡…¥¸İ¡•¸½ÉÉÕÁÑ¥½¸¥Ì(€€€€€€€€€€€€€€€€€¨™½Õ¹¸•Ñ•Ñ¥½¸…±½¹”¥Í¸Ğ•¹½Õ ƒŠPÉ…İ=Q…œİ…±­ÌÑ¡”(€€€€€€€€€€€€€€€€€¨Í…µ”¡…¥¸…™Ñ•ÈÑ¡”Í…¹¥Ñ¥é•ÈÉ•ÑÕÉ¹Ì…¹™…Õ±ÑÌ½¸Ñ¡”(€€€€€€€€€€€€€€€€€¨Í…µ”İ¥±Á½¥¹Ñ•È¸]”¹••Ñ¼ÍÁ±¥”Ñ¡”¡…¥¸Ñ¼•¹…Ğ(€€€€€€€€€€€€€€€€€¨Ñ¡”±…ÍĞ­¹½İ¸µ½½•¹ÑÉä¸€¨¼(€€€€€€€€€€€€€€€=Q}Q¨ÁÉ•Ø€ô9U10ì(€€€€€€€€€€€€€€€€¼¨%Ñ•´µÁ¥­ÕÀQ5‘¥…¹½ÍÑ¥Œèİ¡•¸„Á¥­ÕÀ¥Ì¥¸™±¥¡Ğ(€€€€€€€€€€€€€€€€€¨€¡}AÍáM­¥ÁÉ…µ•‰Õ™™•ÉMÑ½É”¥ÌÍ•Ğ‘ÕÉ¥¹œÁ¥­ÕÀÍÑ…Ñ•Ì¤°(€€€€€€€€€€€€€€€€€¨‘ÕµÀ•Ù•ÉäÁÉ¥´Ñ¡”=PÀİ…±­•ÈÙ¥Í¥ÑÌİ¥Ñ ½‘”½±•¸½‰Õ­•Ğ¸(€€€€€€€€€€€€€€€€€¨A…¥Èİ¥Ñ mQ5AI%5t±½Ì¥¸±¥‰Í}ÍÑÕˆ¹ŒƒŠP¥˜„Q5ÁÉ¥´¥Ì(€€€€€€€€€€€€€€€€€¨•µ¥ÑÑ•¥¹Ñ¼„‰Õ­•Ğ‰ÕĞÑ¡”İ…±­•È¹•Ù•ÈÙ¥Í¥ÑÌ¥Ğ°İ”(€€€€€€€€€€€€€€€€€¨­¹½ÜÍM½ÉÑ=Ğ¥Í¸Ğ…¹¡½É¥¹œÑ¡”=PÄÍÕ‰É½½Ğ‰…¬¥¹Ñ¼(€€€€€€€€€€€€€€€€€¨Ñ¡”=PÀ¡…¥¸¸…ÁÁ•Ñ¼„Í¥¹±”Á¥­ÕÀµÁ…ÍÌÑ¼­••À±½œ(€€€€€€€€€€€€€€€€€¨É•…‘…‰±”¸€¨¼(€€€€€€€€€€€€€€€¥¹ĞÁµ…ÁQÉ…”€ô€Àì(€€€€€€€€€€€€€€€ÍÑ…Ñ¥Œ¥¹ĞÍ}Áµ…ÁQÉ…•UÍ•€ô€Àì(€€€€€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AÍáM­¥ÁÉ…µ•‰Õ™™•ÉMÑ½É”ì(€€€€€€€€€€€€€€€¥˜€¡}AÍáM­¥ÁÉ…µ•‰Õ™™•ÉMÑ½É”€˜˜€…Í}Áµ…ÁQÉ…•UÍ•¤ì(€€€€€€€€€€€€€€€€€€€Áµ…ÁQÉ…”€ô€Äì(€€€€€€€€€€€€€€€€€€€Í}Áµ…ÁQÉ…•UÍ•€ô€Äì(€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€¼¨M•¹”ÍÉ…Ñ µÉ•‘¥É•ĞÑÉ…­¥¹œ™½ÈÑ¡¥Ìİ…±¬ìÍ•”Ñ¡”I}I(€€€€€€€€€€€€€€€€€¨¡…¹‘±¥¹œ‰•±½Ü¸€¨¼(€€€€€€€€€€€€€€€•áÑ•É¸Ù½¥I}M•ÑM•¹•‰I•‘¥É•Ğ¡¥¹Ğà°¥¹Ğä°¥¹ĞÜ°¥¹Ğ ¤ì(€€€€€€€€€€€€€€€ÌÌÈÍÉ…Ñ¡`€ô€À°ÍÉ…Ñ¡d€ô€À°ÍÉ…Ñ¡\€ô€À°ÍÉ…Ñ¡ €ô€Àì(€€€€€€€€€€€€€€€İ¡¥±”€¡ÕÈ€˜˜ÜÈ€ğ€àÄäÈ¤ì(€€€€€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÕÉ‘‘È€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥ÕÈì(€€€€€€€€€€€€€€€€€€€¥¹ĞÕÉ=¬€ô€ ¡ÕÉ‘‘È€øôÁ­Ñ1¼€˜˜ÕÉ‘‘È€ğÁ­Ñ!¤¤ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¡ÕÉ‘‘È€øô½Ñ1¼€€˜˜ÕÉ‘‘È€ğ½Ñ!¤¤€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¡ÍÕ‰1¼€˜˜ÕÉ‘‘È€øôÍÕ‰1¼€˜˜ÕÉ‘‘È€ğÍÕ‰!¤¤ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¡ÕÉ‘‘È€øô™…É1¼€˜˜ÕÉ‘‘È€ğ™…É!¤¤¤ì(€€€€€€€€€€€€€€€€€€€¥˜€¡Áµ…ÁQÉ…”€˜˜ÜÈ€ğ€ÈÀÀ¤ì(€€€€€€€€€€€€€€€€€€€€€€€Ôà‘‰½‘”€ôÕÉ=¬€ü€ ¡A}Q¨¥ÕÈ¤´ù½‘”€è€Ááì(€€€€€€€€€€€€€€€€€€€€€€€¥¹Ğ‘‰1•¸€ôÕÉ=¬€ü•Ñ±•¸¡ÕÈ¤€è€´Äì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€¥˜€ …ÕÉ=¬¤ì(€€€€€€€€€€€€€€€€€€€€€€€ÍÑ…Ñ¥Œ¥¹ĞÍ}‘ÕµÁ•‘=¹”€ô€Àì(€€€€€€€€€€€€€€€€€€€€€€€¥˜€ …Í}‘ÕµÁ•‘=¹”¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€Í}‘ÕµÁ•‘=¹”€ô€Äì(€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€€€€€€¼¨M­¥ÀÁ…ÍĞÑ¡”½ÉÉÕÁĞÁÉ¥´‰äÉ”µ±¥¹­¥¹œÁÉ•ØÑ¼(€€€€€€€€€€€€€€€€€€€€€€€€€¨½ĞÀ´ù½ÉlÁtƒŠPÑ¡”±½Í•ÍĞµÑ¼µ…µ•É„‰Õ­•Ğ°±…ÍĞ¥¸(€€€€€€€€€€€€€€€€€€€€€€€€€¨‘É…Ü½É‘•È¸Q¡”=P¡…¥¸İ…±­Ì™É½´™…ËŠI¹•…È(€€€€€€€€€€€€€€€€€€€€€€€€€¨€¡½Ém8´ÅtƒŠH€¸¸¸ƒŠH½ÉlÁtƒŠHÑ•Éµ¥¹…Ñ½È¤¸]¡•¸İ”(€€€€€€€€€€€€€€€€€€€€€€€€€¨‘•Ñ•Ğ½ÉÉÕÁÑ¥½¸µ¥µ¡…¥¸°©ÕµÁ¥¹œÑ¼½ÉlÁt(€€€€€€€€€€€€€€€€€€€€€€€€€¨ÁÉ•Í•ÉÙ•ÌÑ¡”¹•…É•ÍĞµ…µ•É„•½µ•ÑÉä€¡İ¡¥ ¥Ì(€€€€€€€€€€€€€€€€€€€€€€€€€¨İ¡…ĞÑ¡”ÕÍ•È¹½Ñ¥•Ìµ¥ÍÍ¥¹œƒŠP¥Ñ•µÌ¹•…È!…ÉÉä(€€€€€€€€€€€€€€€€€€€€€€€€€¨‘ÕÉ¥¹œµÕéé±”™±…Í ¤¸Q¡”µ¥‘‘±”‰Õ­•ÑÌ…É”ÍÑ¥±°(€€€€€€€€€€€€€€€€€€€€€€€€€¨±½ÍĞ°‰ÕĞ„Íµ…±°™É…Ñ¥½¸ÙÌ¸ÑÉÕ¹…Ñ¥¹œµ…ĞµÁÉ•Ø¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€¥˜€¡ÁÉ•Ø€„ô9U10¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€Í•Ñ…‘‘È¡ÁÉ•Ø°€™½ĞÀ´ù½ÉlÁt¤ì(€€€€€€€€€€€€€€€€€€€€€€€ô•±Í”ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€½ĞÀ´ùÑ…œ€ô€¡Õ}±½¹œ¨¤™½ĞÀ´ù½ÉlÁtì(€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€€€€€‰É•…¬ì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€¥˜€¡¥Í•¹‘ÁÉ¥´¡ÕÈ¤¤‰É•…¬ì(€€€€€€€€€€€€€€€€€€€¥¹Ğ±•¸€ô•Ñ±•¸¡ÕÈ¤ì(€€€€€€€€€€€€€€€€€€€¥˜€¡±•¸€ø€À¤ì(€€€€€€€€€€€€€€€€€€€€€€€Ôà¡¤€ô€ ¡A}Q¨¥ÕÈ¤´ù½‘”€˜€ÁáÀì(€€€€€€€€€€€€€€€€€€€€€€€Ôà½‘•Õ±°€ô€ ¡A}Q¨¥ÕÈ¤´ù½‘”ì(€€€€€€€€€€€€€€€€€€€€€€€€¼¨I}QA€ ÁáÄ¤¥Ì¹••‘•¥¸=PÀ™½ÈÑ¡”Á…Á•Èµµ…À(€€€€€€€€€€€€€€€€€€€€€€€€€¨Á¥­ÕÀÍÉ••¸…¹Í¥µ¥±…È‰…­É½Õ¹µ¥µ…”‘É…İÌƒŠP(€€€€€€€€€€€€€€€€€€€€€€€€€¨MÉ••¹}	…­É½Õ¹‘%µÉ…Ü…±¥…Í•ÌÑ¡”=PÀ™…È‰Õ­•Ğ(€€€€€€€€€€€€€€€€€€€€€€€€€¨…¹ÁÉ•Á•¹‘ÌMAIP€¬I}QAÁ…¥ÉÌ¸]¥Ñ¡½ÕĞI}QA(€€€€€€€€€€€€€€€€€€€€€€€€€¨Á…ÍÍ¥¹œÑ¡É½Õ °Ñ¡”MAIQÌÍ…µÁ±”İ¡…Ñ•Ù•ÈÑÁ…”İ…Ì(€€€€€€€€€€€€€€€€€€€€€€€€€¨±…ÍĞÍ•Ğ€¡ÑåÁ¥…±±äÑ¡”…µ•Á±…ä™É…µ•‰Õ™™•ÈÉ•¥½¸¤(€€€€€€€€€€€€€€€€€€€€€€€€€¨…¹Ñ¡”Á¥­ÕÀÍÉ••¸É•¹‘•ÉÌ…ÌÑ¥±•…µ•Á±…äµÍ•¹”(€€€€€€€€€€€€€€€€€€€€€€€€€¨…É‰…”¸=Ñ¡•È€Áá|½‘•Ì€¡I}5=µÕ±Ñ¤µ‰åÑ”™…µ¥±ä¤(€€€€€€€€€€€€€€€€€€€€€€€€€¨É•µ…¥¸ÍÑÉ¥ÁÁ•¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€¼¨I}I€ ÁáÌ¼ÁáĞÁ…¥È¤¸‰Í½±ÕÑ”YI4…É•…Ì…¹¹½ĞÁ…ÍÌ(€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñ¡É½Õ ¥¸•¹•É…°èÑ¡”A‘¥ÍÁ±…ä‰Õ™™•ÉÌ…É”½±±…ÁÍ•(€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñ¼€ À°À¤°Í¼…¸…É•„…ĞÑ¡”É•…°‰Õ™™•È½É¥¥¸€ À°ÌÈ¤€¼(€€€€€€€€€€€€€€€€€€€€€€€€€¨€ À°ÈÔØ¤İ½Õ±Í¡¥™ĞÑ¡”Á¥ÑÕÉ”¸	ÕĞ„Í•¹”Ñ¡…ĞÁ½¥¹ÑÌ(€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñ¡”…É•„…Ğ=MI8YI4€¡à€øô€ÌÈÀèµ…ÀÑ}ÌÀĞÌ1¥Í„(€€€€€€€€€€€€€€€€€€€€€€€€€¨Í•¹”°µ…ÀÍ}ÌÀÈ°µ…Àİ}ÌÀÈ¤¥Ì‘É…İ¥¹œÑ¡”™É…µ”Ñ¡•É”Ñ¼(€€€€€€€€€€€€€€€€€€€€€€€€€¨½µÁ½Í¥Ñ”¥Ğ‰…¬Ñ¡É½Õ MAIQÌ°…¹AÍåÉ½ÍÌ¹••‘ÌÑİ¼(€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñ¡¥¹Ì™É½´Ñ¡…ĞèÑ¡”É•Ğ€¡Í¼¥Ğ¥ÌÉ•™É•Í¡•°¹•Ù•È(€€€€€€€€€€€€€€€€€€€€€€€€€¨±•™Ğ¡½±‘¥¹œİ¡…Ñ•Ù•ÈÑ•áÑÕÉ”Ñ¡”µ…À±½…‘•Ñ¡•É”¤…¹(€€€€€€€€€€€€€€€€€€€€€€€€€¨]!I¥¸‘É…Ü½É‘•ÈÑ¡”Í•¹”Íİ¥Ñ¡•Ì‰…¬°‰•…ÕÍ”Ñ¡…Ğ(€€€€€€€€€€€€€€€€€€€€€€€€€¨¥ÌÑ¡”µ½µ•¹ĞÑ¡”™É…µ”‘É…İ¸Í¼™…ÈµÕÍĞ‰”…ÁÑÕÉ•(€€€€€€€€€€€€€€€€€€€€€€€€€¨¥¹Ñ¼Ñ¡”É•Ğ™½ÈÑ¡”ÍÑÉ¥ÁÌÑ¡…Ğ™½±±½Ü¸Q¡”½ÕÑ½¥¹œ(€€€€€€€€€€€€€€€€€€€€€€€€€¨…É•„¥ÌÉ•Á½ÉÑ•…¹‘É½ÁÁ•ìÑ¡”¥¹½µ¥¹œ½¹”¥Ì(€€€€€€€€€€€€€€€€€€€€€€€€€¨É•İÉ¥ÑÑ•¸¥¸Á±…”¥¹Ñ¼I}AMea}	AQUI€ ÁáĞ°Í…µ”(€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñİ¼µ±½¹œÍ¥é”¤¸MÑÉ¥ÁÁ¥¹œ‰½Ñ °…Ì‰•™½É”°±•™ĞÑ¡”É•Ğ(€€€€€€€€€€€€€€€€€€€€€€€€€¨¡½±‘¥¹œ„€ØÑàÈÔØµ…ÀÑ•áÑÕÉ”…Ğ€ ÌÈÀ°ÈÔØ¤¥¸Ñ¡”¡½ÍÁ¥Ñ…°°(€€€€€€€€€€€€€€€€€€€€€€€€€¨…¹Ñ¡”ÍÑÉ¥ÁÌ½µÁ½Í¥Ñ•Q!PèÑ¡”É…¥¹‰½Ü‰…¹½¸Ñ¡”(€€€€€€€€€€€€€€€€€€€€€€€€€¨±•™Ğ½˜Ñ¡”€‰]¡•É”…´$üˆÕÑÍ•¹”¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€¥˜€¡½‘•Õ±°€ôô€ÁáÌ€˜˜±•¸€ôô€È¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€¼¨Q¡É½Õ Ñ¡”ÍÑÉÕĞ°¹•Ù•È‰äİ½É¥¹‘•àèÑ¡”AÑ…œ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨¥ÌA}18±½¹Ì€¡„€ØĞµ‰¥Ğ±¥¹¬Á±ÕÌÑ¡”Aa@İ½É¤¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€€€€I}I¨‘„€€ô€¡I}I¨¥ÕÈì(€€€€€€€€€€€€€€€€€€€€€€€€€€€ÌÌÈ€€€€€…àÀ€ô€¡ÌÌÈ¤¡‘„´ù½‘•lÁt€˜€ÄÀÈÌ¤°…äÀ€ô€¡ÌÌÈ¤ ¡‘„´ù½‘•lÁt€øø€ÄÀ¤€˜€ÄÀÈÌ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€ÌÌÈ€€€€€…àÄ€ô€¡ÌÌÈ¤¡‘„´ù½‘•lÅt€˜€ÄÀÈÌ¤°…äÄ€ô€¡ÌÌÈ¤ ¡‘„´ù½‘•lÅt€øø€ÄÀ¤€˜€ÄÀÈÌ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€¥˜€¡…àÀ€øô€ÌÈÀ€˜˜…àÄ€ø…àÀ€˜˜…äÄ€ø…äÀ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€ÍÉ…Ñ¡`€ô…àÀì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€ÍÉ…Ñ¡d€ô…äÀì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¼¨AÍåÉ½ÍÌÌM•ÑÉ…İÉ•„•¹½‘•Ìà­Ü€¼ä­ €¡¹½ĞÑ¡”(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨AM`à­Ü´Ä¤°Í¼Ñ¡”•áÑ•¹Ğ¥ÌÑ¡”Á±…¥¸‘¥™™•É•¹”¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€ÍÉ…Ñ¡\€ô…àÄ€´…àÀì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€ÍÉ…Ñ¡ €ô…äÄ€´…äÀì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€I}M•ÑM•¹•‰I•‘¥É•Ğ¡ÍÉ…Ñ¡`°ÍÉ…Ñ¡d°ÍÉ…Ñ¡\°ÍÉ…Ñ¡ ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€ô•±Í”¥˜€¡ÍÉ…Ñ¡\€ø€À¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€‘„´ù½‘•lÁt€ô€ÁáĞÀÀÀÀÀÁÔğ€ ¡ÔÌÈ¥ÍÉ…Ñ¡`€˜€ÁàÍÔ¤ğ€  ¡ÔÌÈ¥ÍÉ…Ñ¡d€˜€ÁàÅÔ¤€ğğ€ÄÀ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€‘„´ù½‘•lÅt€ô€ ¡ÔÌÈ¥ÍÉ…Ñ¡\€˜€ÁáÔ¤ğ€  ¡ÔÌÈ¥ÍÉ…Ñ¡ €˜€ÁáÔ¤€ğğ€ÄØ¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€€€€€€€ô€ÁáÀì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€½‘•Õ±°€ô€ÁáĞì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€ÍÉ…Ñ¡\€ô€Àì(€€€€€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€€€€€¥˜€¡±•¸€ø€ÌÈñğ€¡¡¤€„ô€ÁàÀÀ€˜˜¡¤€„ô€ÁàÈÀ€˜˜¡¤€„ô€ÁàÌÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€€¼¨1%9}È€ ÁàĞÈ¤…¹1%9}È€ ÁàÔÈ¤ÕÍ•‰ä¥¹Ù•¹Ñ½Éä(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨Í•±•Ñ¥½¸µ‰½à‰½É‘•ÉÌ¥¸¥Ñ•µ}ÍÉ••¹Í|Ì¹Œ€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€„ô€ÁàĞÀ€˜˜¡¤€„ô€ÁàÔÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€„ô€ÁàØÀ€˜˜¡¤€„ô€ÁàÜÀ€˜˜¡¤€„ô€ÁáÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€€¼¨€Áá	|¥ÌAÍåÉ½ÍÌÌÕÍÑ½´µÁ…­•Ğ™…µ¥±ä°¹½Ğ„AM`AT(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨½Á½‘”è€ÁáÌ¥ÌI}AMea}5=I9}5M °İ¡¥ …ÉÉ¥•Ì„(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨É•Á±…•µ•¹Ğ±Q¥Ñ•´µ•Í ¸MÑÉ¥ÁÁ¥¹œ¥Ğµ…‘”Ñ¡”Ñ…­”(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨ÍÉ••¸ƒŠPÑ¡”=9ÍÕÉ™…”Ñ¡…Ğ•µ¥ÑÌÑ¡É½Õ =PÄ…¹•ÑÌ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨ÍÁ±¥•¥¹Ñ¼=PÀ‰äÍM½ÉÑ=Ğ°Í¼Ñ¡”=9Ñ¡…ĞÉ•…¡•ÌÑ¡¥Ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨İ…±¬ƒŠP‘É…Ü¹½Ñ¡¥¹œ°İ¡¥±”Ñ¡”¥¹Ù•¹Ñ½Éä…É½ÕÍ•°€¡=PÀ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¨‘¥É•Ğ°¹¼Í…¹¥Ñ¥é”Á…ÍÌ¤É•¹‘•É•Ñ¡”Í…µ”µ•Í ™¥¹”¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€„ô€ÁáÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€½‘•Õ±°€„ô€ÁáÄ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€€¼¨Ñ•áÑÕÉ•½ÅÕ…Á½±äÑåÁ•Ì•µ¥ÑÑ•‰ä9QÌ½9QĞ½QÌ½QĞ€¨¼(€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€„ô€ÁàÈĞ€˜˜¡¤€„ô€ÁàÈà€˜˜¡¤€„ô€ÁàÉ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€¡¤€„ô€ÁàÌĞ€˜˜¡¤€„ô€ÁàÌà€˜˜¡¤€„ô€ÁàÍ¤¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€Í•Ñ±•¸¡ÕÈ°€À¤ì(€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€=Q}Q¨¹•áĞ€ô€¡=Q}Q¨¥¹•áÑAÉ¥´¡ÕÈ¤ì(€€€€€€€€€€€€€€€€€€€€¼¨Õ…É……¥¹ÍĞİ¥±¹•áĞÁ½¥¹Ñ•ÉÌ¸QÉÕ¹…Ñ”…ĞÕÈƒŠPµ…­”(€€€€€€€€€€€€€€€€€€€€€¨¥ĞÑ¡”¹•Ü¡…¥¸Ñ•Éµ¥¹…Ñ½È¥¹ÍÑ•…½˜©ÕÍĞé•É½¥¹œ¥ÑÌ(€€€€€€€€€€€€€€€€€€€€€¨±•¹Ñ €¡Ñ¡”½±‰•¡…Ù¥½ÕÈ±•™ĞÕÈ´ù…‘‘ÈÁ½¥¹Ñ¥¹œ…ĞÑ¡”(€€€€€€€€€€€€€€€€€€€€€¨İ¥±Ñ…É•Ğ°Í¼É…İ=Q…œİ½Õ±ÍÑ¥±°¡…Í”¥Ğ¤¸€¨¼(€€€€€€€€€€€€€€€€€€€¥˜€¡¹•áĞ€˜˜€ ¡Õ¥¹ÑÁÑÉ}Ğ¥¹•áĞ€ğ€ÁàÄÀÀÀñğ€¡Õ¥¹ÑÁÑÉ}Ğ¥¹•áĞ€ø€¡Õ¥¹ÑÁÑÉ}Ğ¤Áàİ¤¤ì(€€€€€€€€€€€€€€€€€€€€€€€ÍÑ…Ñ¥Œ¥¹ĞÍ}‰…‘9•áÑÕµÁ•€ô€Àì(€€€€€€€€€€€€€€€€€€€€€€€¥˜€ …Í}‰…‘9•áÑÕµÁ•¤ì(€€€€€€€€€€€€€€€€€€€€€€€€€€€Í}‰…‘9•áÑÕµÁ•€ô€Äì(€€€€€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€€€€€€¼¨I”µ±¥¹¬ÕÈÁ…ÍĞÑ¡”½ÉÉÕÁĞ¹•áĞÑ¼½ĞÀ´ù½ÉlÁt(€€€€€€€€€€€€€€€€€€€€€€€€€¨€¡±½Í•ÍĞµ…µ•É„‰Õ­•Ğ¤Í¼É…İ=Q…œİ…±­ÌÑ¡É½Õ (€€€€€€€€€€€€€€€€€€€€€€€€€¨Ñ¡”¹•…É•ÍĞ•½µ•ÑÉä¥¹ÍÑ•…½˜Ñ¡”İ¥±Á½¥¹Ñ•È¸€¨¼(€€€€€€€€€€€€€€€€€€€€€€€Í•Ñ…‘‘È¡ÕÈ°€™½ĞÀ´ù½ÉlÁt¤ì(€€€€€€€€€€€€€€€€€€€€€€€‰É•…¬ì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€ÁÉ•Ø€ôÕÈì(€€€€€€€€€€€€€€€€€€€ÕÈ€€ô¹•áĞì(€€€€€€€€€€€€€€€€€€€ÜÈ¬¬ì(€€€€€€€€€€€€€€€ô(€€€€€€€€€€€ô(€€€€€€€ô((•¹‘¥˜(€€€€€€€51}QI ‰=PÀµ‘É…Üˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨AÉ”µ‘É…Ü…¹…Éä¡•¬è‘•Ñ•Ğ¥˜½ÉÉÕÁÑ¥½¸¡…ÁÁ•¹•‘ÕÉ¥¹œ=P‰Õ¥±€¨¼(€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹…µ”¤ì(€€€€€€€€€€€¥¹Ğ}¤ì¥¹Ğ}…¹…Éå=¬€ô€Äì(€€€€€€€€€€€™½È€¡}¤€ô€Àì}¤€ğA}9Ie}M%iì}¤¬¬¤ì(€€€€€€€€€€€€€€€¥˜€¡Í}AA…­•Ñ	Õ™¹‘Ím}Ñ¥Ù•	Õ™™•É%‘áum}¥t€„ôA}9Ie}Y0¤ì}…¹…Éå=¬€ô€Àì‰É•…¬ìô(€€€€€€€€€€€ô(€€€€€€€€€€€¥˜€ …}…¹…Éå=¬¤ì(€€€€€€€€€€€ô(€€€€€€€ô(•¹‘¥˜(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨%¹Ù•¹Ñ½Éä¥Ñ•´Í•”µÑ¡É½Õ ™¥àè™½É”É•…°Á•ÈµÁ¥á•°‘•ÁÑ €¡Ñ•ÍĞ­İÉ¥Ñ”°(€€€€€€€€€¨İ¥Ñ „™É•Í ‘•ÁÑ ±•…È¤…É½Õ¹Ñ¡”¥Ñ•´=PÀ‘É…Ü¸M½Á•Ñ¼(€€€€€€€€€¨…µ•MÑ…Ñ•}%¹Ù•¹Ñ½ÉåMÉ••¸½¹±ä°İ¡•É”=PÀ¡½±‘ÌÑ¡”É½Ñ…Ñ¥¹œ¥Ñ•´1=9(€€€€€€€€€¨€¡Ñ¡”İ½É±¥Ì¹½ĞÍ½ÉÑ•¤°Í¼Ñ¡”µ½‘•°Ì½İ¸™É½¹Ğ™…•Ì½±Õ‘”¥ÑÌ(€€€€€€€€€¨‰…¬™…•Ì€¡É…‘¥¼…¹Ñ•¹¹„Ñ¡É½Õ Ñ¡”‰½‘ä¤İ¥Ñ¡½ÕĞÑ½Õ¡¥¹œ…µ•Á±…ä½È(€€€€€€€€€¨¥¸µİ½É±Á¥­ÕÁÌ¸A…¥ÉÌİ¥Ñ }A%Ñ•µAÉ•¥Í••ÁÑ ™••‘¥¹œÑÉÕ”Á•ÈµÁÉ¥´(€€€€€€€€€¨Mh‘ÕÉ¥¹œÑ¡”Í½ÉĞ€¡¥Ñ•µ}ÍÉ••¹Í}…´¹Œ¤¸€¨¼(€€€€€€€€¼¨±Í¼Ñ¡”İ½É±¥Ñ•´µÁ¥­ÕÀè™á}A¥­ÕÁ%Ñ•µ¹¥µ…Ñ”Á…ÕÍ•ÌÑ¡”İ½É±Í¼(€€€€€€€€€¨=PÀ……¥¸¡½±‘Ì½¹±äÑ¡”¥Ñ•´µ½‘•°€¡}AA¥­ÕÁ%Ñ•µÑ¥Ù”¤°Í¼Ñ¡”Í…µ”(€€€€€€€€€¨Á•ÈµÁ¥á•°‘•ÁÑ Á…ÍÌ™¥á•Ì¥ÑÌÍ•”µÑ¡É½Õ İ¥Ñ¡½ÕĞÑ½Õ¡¥¹œÑ¡”İ½É±¸€¨¼(€€€€€€€ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AA¥­ÕÁ%Ñ•µÑ¥Ù”ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AAÕéé±•%Ñ•µ•ÁÑ ì(€€€€€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹Ù•¹Ñ½ÉåMÉ••¸ñğ}AA¥­ÕÁ%Ñ•µÑ¥Ù”ñğ(€€€€€€€€€€€€€€€}AAÕéé±•%Ñ•µ•ÁÑ ¤ì(€€€€€€€€€€€€€€€•áÑ•É¸Ù½¥AÍåa}½É•%Ñ•µ•ÁÑ¡	•¥¸¡Ù½¥¤ì(€€€€€€€€€€€€€€€AÍåa}½É•%Ñ•µ•ÁÑ¡	•¥¸ ¤ì(€€€€€€€€€€€ô(€€€€€€€ô(•¹‘¥˜(¥™‘•˜M!}A}A=IP(€€€€€€€ì(€€€€€€€€€€€€¼¨!½ÍÁ¥Ñ…°­¥Ñ¡•¹Ì°‘¥É•Ñ½ÈÌ½™™¥”™ÕÉ¹¥ÑÕÉ”°Ñ¡”=Ñ¡•Éİ½É±(€€€€€€€€€€€€€¨Á±…Ñ”‘½½È…¹‰±½½‘ÍÕ­•ÈÉ½½´İ¥¹‘½Üµ…ä½Ù•É±…À¥¸Ñ¡”AM`(€€€€€€€€€€€€€¨½É‘•É¥¹œÑ…‰±”¸Q•ÍĞ½Á…ÅÕ”İ½É±‘•ÁÑ ½¹±ä¥¸Ñ¡•Í”É½½µÌì(€€€€€€€€€€€€€¨É•ÍÑ½É”Ñ¡”‘¥…¹½ÍÑ¥ŒÍ•ÑÑ¥¹œ‰•™½É”…¹ä½Ñ¡•È=P‘É…Ü¸€¨¼(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AÍá]½É±‘•ÁÑ¡±İ…åÌì(€€€€€€€€€€€¥¹ĞÁÉ•Ù]½É±‘•ÁÑ¡±İ…åÌ€ô}AÍá]½É±‘•ÁÑ¡±İ…åÌì(€€€€€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹…µ”€˜˜}M…Ù•…µ•AÑÈ€„ô9U10€˜˜(€€€€€€€€€€€€€€€€ ¡}M…Ù•…µ•AÑÈ´ùµ…Á%‘à€ôô5…Á%‘á}5@Í}LÀÄ€˜˜(€€€€€€€€€€€€€€€€€€¡}M…Ù•…µ•AÑÈ´ùµ…ÁI½½µ%‘à€ôô€ÄÀñğ}M…Ù•…µ•AÑÈ´ùµ…ÁI½½µ%‘à€ôô€ÄÄ¤¤ñğ(€€€€€€€€€€€€€€€€€¡}M…Ù•…µ•AÑÈ´ùµ…Á%‘à€ôô5…Á%‘á}5@Í}LÀĞ€˜˜}M…Ù•…µ•AÑÈ´ùµ…ÁI½½µ%‘à€ôô€ÄÀ¤ñğ(€€€€€€€€€€€€€€€€€¡}M…Ù•…µ•AÑÈ´ùµ…Á%‘à€ôô5…Á%‘á}5@Í}LÀÌ€˜˜(€€€€€€€€€€€€€€€€€€¡}M…Ù•…µ•AÑÈ´ùµ…ÁI½½µ%‘à€ôô€Èäñğ}M…Ù•…µ•AÑÈ´ùµ…ÁI½½µ%‘à€ôô€ÌÔ¤¤¤¤(€€€€€€€€€€€€€€€}AÍá]½É±‘•ÁÑ¡±İ…åÌ€ô€Àì(€€€€€€€€€€€ÍÉ…İ=Ğ ™}=É‘•É¥¹Q…‰±”Ám}Ñ¥Ù•	Õ™™•É%‘át¤ì(€€€€€€€€€€€}AÍá]½É±‘•ÁÑ¡±İ…åÌ€ôÁÉ•Ù]½É±‘•ÁÑ¡±İ…åÌì((€€€€€€€€€€€€¼¨Q¡”Ñ…É•Ğ¡½±‘ÌÑ¡”€Íİ½É±…±½¹”…ĞÑ¡¥ÌÁ½¥¹Ğ¸Q¡”¥Ñ•´(€€€€€€€€€€€€€¨…¹µ…ÀÍÉ••¹ÌÉÕ¸Ñ¡•¥È½İ¸…µ•É„Ñ¡É½Õ Ñ¡”Í…µ”(€€€€€€€€€€€€€¨±½‰…±Ì°Í¼Í]M5QI%`‘½•Ì¹½Ğ‘•ÍÉ¥‰”Ñ¡½Í”™É…µ•Ì¸€¨¼(€€€€€€€€€€€¥˜€¡}AÍåa}É…µ•%¹Ñ•ÉÀ¤(€€€€€€€€€€€ì(€€€€€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AA¥­ÕÁ%Ñ•µÑ¥Ù”ì(€€€€€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”ì(€€€€€€€€€€€€€€€Í¡½ÉĞ€€€€€É½Ñlåtì(€€€€€€€€€€€€€€€¥¹Ğ€€€€€€€ÑÉ…¹ÍlÍtì(€€€€€€€€€€€€€€€¥¹Ğ€€€€€€€¤ì((€€€€€€€€€€€€€€€™½È€¡¤€ô€Àì¤€ğ€äì¤¬¬¤(€€€€€€€€€€€€€€€€€€€É½Ñm¥t€ôÍ]M5QI%`¹µm¤€¼€Íum¤€”€Ítì(€€€€€€€€€€€€€€€™½È€¡¤€ô€Àì¤€ğ€Ìì¤¬¬¤(€€€€€€€€€€€€€€€€€€€ÑÉ…¹Ím¥t€ô€¡¥¹Ğ¥Í]M5QI%`¹Ñm¥tì((€€€€€€€€€€€€€€€€¼¨¡…É…Ñ•ÉÌ…ÉÉäÑ¡•¥È½İ¸µ½Ñ¥½¸ìÁ½Í¥Ñ¥½¹Ì…É”DÄÈ(€€€€€€€€€€€€€€€€€¨µ•ÑÉ•Ì°Ñ¡”Ù¥•Üµ…ÑÉ¥àİ½É­Ì¥¸Dà¸€¨¼(€€€€€€€€€€€€€€€ì(€€€€€€€€€€€€€€€€€€€¥¹Ğ…Ñaåélà€¨€Ítì(€€€€€€€€€€€€€€€€€€€¥¹Ğ…Ñ%‘Ílátì(€€€€€€€€€€€€€€€€€€€¥¹Ğ¸€ô€Àì((€€€€€€€€€€€€€€€€€€€…Ñ%‘Ím¹t€€€€€€€€€ô€Äì(€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Át€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹Á±…å•É]½É¬¹Á±…å•È¹Á½Í¥Ñ¥½¸¹Ùà¤ì(€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Åt€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹Á±…å•É]½É¬¹Á±…å•È¹Á½Í¥Ñ¥½¸¹Ùä¤ì(€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Ét€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹Á±…å•É]½É¬¹Á±…å•È¹Á½Í¥Ñ¥½¸¹Ùè¤ì(€€€€€€€€€€€€€€€€€€€¸¬¬ì(€€€€€€€€€€€€€€€€€€€™½È€¡¤€ô€Àì¤€ğ9A}=U9Q}5`€˜˜¸€ğ€àì¤¬¬¤(€€€€€€€€€€€€€€€€€€€ì(€€€€€€€€€€€€€€€€€€€€€€€¥˜€¡}MåÍ]½É¬¹¹ÁÍm¥t¹µ½‘•°¹¡…É…%€ôô¡…É…}9½¹”¤(€€€€€€€€€€€€€€€€€€€€€€€€€€€½¹Ñ¥¹Õ”ì(€€€€€€€€€€€€€€€€€€€€€€€…Ñ%‘Ím¹t€€€€€€€€€ô€È€¬¤ì(€€€€€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Át€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹¹ÁÍm¥t¹Á½Í¥Ñ¥½¸¹Ùà¤ì(€€€€€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Åt€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹¹ÁÍm¥t¹Á½Í¥Ñ¥½¸¹Ùä¤ì(€€€€€€€€€€€€€€€€€€€€€€€…Ñaåém¸€¨€Ì€¬€Ét€ôDÄÉ}Q=}Dà¡}MåÍ]½É¬¹¹ÁÍm¥t¹Á½Í¥Ñ¥½¸¹Ùè¤ì(€€€€€€€€€€€€€€€€€€€€€€€¸¬¬ì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€AÍåa}É…µ•%¹Ñ•ÉÁ}M•ÑÑ½ÉÌ¡…Ñaåè°…Ñ%‘Ì°¸¤ì(€€€€€€€€€€€€€€€ô((€€€€€€€€€€€€€€€AÍåa}É…µ•%¹Ñ•ÉÁ}…ÁÑÕÉ•]½É±¡É½Ğ°ÑÉ…¹Ì°(€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹…µ”€˜˜}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”€˜˜(€€€€€€€€€€€€€€€€€€€€…}AA¥­ÕÁ%Ñ•µÑ¥Ù”€˜˜€…}A5…ÁMÉ••¹Ñ¥Ù”€˜˜€…}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”°(€€€€€€€€€€€€€€€€€€€Í}AÉ…µ•Q¥­!è¤ì(€€€€€€€€€€€ô(€€€€€€€ô(•±Í”(€€€€€€€ÍÉ…İ=Ğ ™}=É‘•É¥¹Q…‰±”Ám}Ñ¥Ù•	Õ™™•É%‘át¤ì(•¹‘¥˜(¥™‘•˜M!}A}A=IP(€€€€€€€ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AA¥­ÕÁ%Ñ•µÑ¥Ù”ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AAÕéé±•%Ñ•µ•ÁÑ ì(€€€€€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹Ù•¹Ñ½ÉåMÉ••¸ñğ}AA¥­ÕÁ%Ñ•µÑ¥Ù”ñğ(€€€€€€€€€€€€€€€}AAÕéé±•%Ñ•µ•ÁÑ ¤ì(€€€€€€€€€€€€€€€•áÑ•É¸Ù½¥AÍåa}½É•%Ñ•µ•ÁÑ¡¹¡Ù½¥¤ì(€€€€€€€€€€€€€€€AÍåa}½É•%Ñ•µ•ÁÑ¡¹ ¤ì(€€€€€€€€€€€ô(€€€€€€€ô(€€€€€€€€¼¨m%Q5AQ!t‘¥…¹½ÍÑ¥Œè™±ÕÍ …¸…Éµ•½¹”µÍ¡½Ğ¥Ñ•´µ‘•ÁÑ …ÁÑÕÉ”¹½Ü(€€€€€€€€€¨Ñ¡…ĞÑ¡”¥Ñ•´Ì=PÀ‘É…Ü¥Ì½µÁ±•Ñ”€¡…¹‰•™½É”Ñ¡”=PÈÍÉ…İ=ĞÍİ…ÁÌ(€€€€€€€€€¨Ñ¡”Mhµµ…àÉ•™•É•¹”¤¸U¹½¹‘¥Ñ¥½¹…°ƒŠP¥Ğ¥Ì…±Í¼Ñ¡”€‰ÍÉ••¸İ…Ì±•™Ğˆ(€€€€€€€€€¨•‘”Ñ¡…ĞÉ”µ…ÉµÌÑ¡”ÁÉ½‰”™½ÈÑ¡”¹•áĞ•¹ÑÉä¸9¼µ½ÀÕ¹±•ÍÌÑ¡”(€€€€€€€€€¨¥Ñ•µ}‘•ÁÑ¡}ÁÉ½‰”½¹™¥œ™±…œ¥ÌÍ•Ğ¸€¨¼(€€€€€€€ì(€€€€€€€€€€€•áÑ•É¸Ù½¥AÍåa}%Ñ•µAÉ½‰•¹‘É…µ”¡Ù½¥¤ì(€€€€€€€€€€€AÍåa}%Ñ•µAÉ½‰•¹‘É…µ” ¤ì(€€€€€€€ô(•¹‘¥˜(€€€€€€€51}QI ‰=PÀµ‘½¹”ˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨M…¹¥Ñ¥é”%¹…µ”=PÈƒŠP•áÑ•¹‘•İ¡¥Ñ•±¥ÍĞ™½È€É½Ù•É±…åÌ¸(€€€€€€€€€¨=PÈ¡½±‘ÌÑ•áĞ°ÍÉ••¸™…‘”°ÕÑÍ•¹”‰½É‘•ÉÌÙ¥„}=ÑQ…ÌÀ±…å•ÉÌ¸(€€€€€€€€€¨Q•áĞÕÍ•ÌMAIP€ ÁàØĞ¤€¬I}QA€ ÁáÄ¤Á•È±åÁ °Í¼…±±½Ü€ÁáÀ(€€€€€€€€€¨É…¹”¡•É”€¡I}QA¥ÌÍ…™”ìÑ¡”I}5=É…Í¡•Ì…É”¥¸=PÀ¤¸(€€€€€€€€€¨(€€€€€€€€€¨•™•¹Í”¥¸‘•ÁÑ èÍ…µ”ÕÉ€‰½Õ¹‘ÌµÙ…±¥‘…Ñ¥½¸…ÌÑ¡”=PÀ(€€€€€€€€€¨Í…¹¥Ñ¥é•È…‰½Ù”¸Q¡”=PÈİ…±¬ÕÍ•ÌÑ¡”M5¥Í•¹‘ÁÉ¥´½¹•áÑAÉ¥´(€€€€€€€€€¨‘•É•™•É•¹”Á…ÑÑ•É¸°Í¼„İ¥±Á½¥¹Ñ•È¥¸½ĞÈ´ùÑ…œ½È¡…¥¹•(€€€€€€€€€¨Ù¥„¹•áÑAÉ¥´™…Õ±ÑÌ¥‘•¹Ñ¥…±±ä€¡µ½ØÉ‘à±mÉ…áu€¤½¸Ñ¡”(€€€€€€€€€¨±½½Àµ½¹‘¥Ñ¥½¸É•…¸AÉ”µ¡•¬‰•™½É”…¹ä™¥•±…•ÍÌ°…¹(€€€€€€€€€¨É”µ¡•¬…™Ñ•È•… ¹•áÑAÉ¥´¡½À¸€¨¼(€€€€€€€¥˜€¡}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô€ÄÄ¤ì(€€€€€€€€€€€Í=P¨½ĞÈ€ô€™}=É‘•É¥¹Q…‰±”Ém}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€=Q}Q¨ÕÈÈ€ô€¡=Q}Q¨¥½ĞÈ´ùÑ…œì(€€€€€€€€€€€¥¹ĞÜÌ€ô€Àì(€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÁ­Ñ1¼È€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥Í}AA…­•Ñ	Õ™Ím}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÁ­Ñ!¤È€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥Í}AA…­•Ñ	Õ™¹‘Ím}Ñ¥Ù•	Õ™™•É%‘átì(€€€€€€€€€€€Õ¥¹ÑÁÑÉ}Ğ½Ñ1¼È€€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥½ĞÈ´ù½Éœì(€€€€€€€€€€€¥¹Ğ€€€€€€½Ñ1•¸È€ô€¡½ĞÈ´ù±•¹Ñ €ø€À€˜˜½ĞÈ´ù±•¹Ñ €ğô€ÄØ¤€ü€¡¥¹Ğ¥½ĞÈ´ù±•¹Ñ €è€Àì(€€€€€€€€€€€Í¥é•}Ğ€€€½Ñ¹ĞÈ€ô€¡Í¥é•}Ğ¤Ä€ğğ½Ñ1•¸Èì(€€€€€€€€€€€Õ¥¹ÑÁÑÉ}Ğ½Ñ!¤È€€ô€¡½Ñ1¼È€˜˜½Ñ1•¸È¤€ü€¡½Ñ1¼È€¬½Ñ¹ĞÈ€¨Í¥é•½˜¡Í=Q}Q¤¤€è½Ñ1¼Èì(€€€€€€€€€€€=Q}Q¨ÁÉ•ØÈ€ô9U10ì(€€€€€€€€€€€İ¡¥±”€¡ÕÈÈ€˜˜ÜÌ€ğ€ĞÀäØ¤ì(€€€€€€€€€€€€€€€Õ¥¹ÑÁÑÉ}ĞÕÉ‘‘ÈÈ€ô€¡Õ¥¹ÑÁÑÉ}Ğ¥ÕÈÈì(€€€€€€€€€€€€€€€€¼¨•ÁĞ¡•…ÀÁ…­•Ğ‰Õ™™•È°=P…ÉÉ…ä°=H…¹äÍÑ…Ñ¥Œ½	MLÁÉ¥µ¥Ñ¥Ù”(€€€€€€€€€€€€€€€€€¨€¡”¹œ¸ÍÉ••¸™…‘”I}5=½Q%1¥¸|àÀÁáÕ½|àÀÁáÜĞ¤¸(€€€€€€€€€€€€€€€€€¨=¹±äÉ•©•Ğ¹Õ±°°Ù•Éäµ±½Ü°½È­•É¹•°µÍÁ…”…‘‘É•ÍÍ•Ì¸€¨¼(€€€€€€€€€€€€€€€¥¹ĞÕÉ=¬È€ô€¡ÕÉ‘‘ÈÈ€øô€ÁàÄÀÀÀ€˜˜ÕÉ‘‘ÈÈ€ğô€¡Õ¥¹ÑÁÑÉ}Ğ¤Áàİ¤ì(€€€€€€€€€€€€€€€¥˜€ …ÕÉ=¬È¤ì(€€€€€€€€€€€€€€€€€€€ÍÑ…Ñ¥Œ¥¹ĞÍ}½ĞÉÕµÁ•‘=¹”€ô€Àì(€€€€€€€€€€€€€€€€€€€¥˜€ …Í}½ĞÉÕµÁ•‘=¹”¤ì(€€€€€€€€€€€€€€€€€€€€€€€Í}½ĞÉÕµÁ•‘=¹”€ô€Äì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€¥˜€¡ÁÉ•ØÈ€„ô9U10¤ì(€€€€€€€€€€€€€€€€€€€€€€€Í•Ñ…‘‘È¡ÁÉ•ØÈ°€™½ĞÈ´ù½ÉlÁt¤ì(€€€€€€€€€€€€€€€€€€€ô•±Í”ì(€€€€€€€€€€€€€€€€€€€€€€€½ĞÈ´ùÑ…œ€ô€¡Õ}±½¹œ¨¤™½ĞÈ´ù½ÉlÁtì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€‰É•…¬ì(€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€¥˜€¡¥Í•¹‘ÁÉ¥´¡ÕÈÈ¤¤‰É•…¬ì(€€€€€€€€€€€€€€€¥¹Ğ±•¸È€ô•Ñ±•¸¡ÕÈÈ¤ì(€€€€€€€€€€€€€€€¥˜€¡±•¸È€ø€À¤ì(€€€€€€€€€€€€€€€€€€€Ôà¡¤È€ô€ ¡A}Q¨¥ÕÈÈ¤´ù½‘”€˜€ÁáÀì(€€€€€€€€€€€€€€€€€€€¥˜€¡±•¸È€ø€ÌÈñğ€¡¡¤È€„ô€ÁàÀÀ€˜˜¡¤È€„ô€ÁàÈÀ€˜˜¡¤È€„ô€ÁàÌÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€¡¤È€„ô€ÁàĞÀ€˜˜¡¤È€„ô€ÁàÔÀ€˜˜(€€€€€€€€€€€€€€€€€€€€€€€¡¤È€„ô€ÁàØÀ€˜˜¡¤È€„ô€ÁàÜÀ€˜˜¡¤È€„ô€ÁáÀ€˜˜¡¤È€„ô€ÁáÀ¤¤ì(€€€€€€€€€€€€€€€€€€€€€€€Í•Ñ±•¸¡ÕÈÈ°€À¤ì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€=Q}Q¨¹•áĞÈ€ô€¡=Q}Q¨¥¹•áÑAÉ¥´¡ÕÈÈ¤ì(€€€€€€€€€€€€€€€¥˜€¡¹•áĞÈ€˜˜€ ¡Õ¥¹ÑÁÑÉ}Ğ¥¹•áĞÈ€ğ€ÁàÄÀÀÀñğ€¡Õ¥¹ÑÁÑÉ}Ğ¥¹•áĞÈ€ø€¡Õ¥¹ÑÁÑÉ}Ğ¤Áàİ¤¤ì(€€€€€€€€€€€€€€€€€€€ÍÑ…Ñ¥Œ¥¹ĞÍ}½ĞÉ	…‘9•áÑÕµÁ•€ô€Àì(€€€€€€€€€€€€€€€€€€€¥˜€ …Í}½ĞÉ	…‘9•áÑÕµÁ•¤ì(€€€€€€€€€€€€€€€€€€€€€€€Í}½ĞÉ	…‘9•áÑÕµÁ•€ô€Äì(€€€€€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€€€€€Í•Ñ…‘‘È¡ÕÈÈ°€™½ĞÈ´ù½ÉlÁt¤ì(€€€€€€€€€€€€€€€€€€€‰É•…¬ì(€€€€€€€€€€€€€€€ô(€€€€€€€€€€€€€€€ÁÉ•ØÈ€ôÕÈÈì(€€€€€€€€€€€€€€€ÕÈÈ€€ô¹•áĞÈì(€€€€€€€€€€€€€€€ÜÌ¬¬ì(€€€€€€€€€€€ô(€€€€€€€ô(•¹‘¥˜(€€€€€€€51}QI ‰=PÈµ‘É…Üˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨=PÈ€ô€ÉU$€¡Ñ•áĞ½ÍÕ‰Ñ¥Ñ±•Ì°ÍÉ••¸™…‘”°ÕÑÍ•¹”±•ÑÑ•É‰½à‰…ÉÌ¤¸(€€€€€€€€€¨±…œ¥ÑÌÍÁ±¥ÑÌÍ¼Ñ¡”É•¹‘•É•È‘É…İÌÑ¡•´İ¥Ñ Ñ¡”™Õ±°Ù•ÉÑ¥…°(€€€€€€€€€¨½ÉÑ¡¼¥¹ÍÑ•…½˜Ñ¡”!½È¬İ½É±É½À€¡}AÍá]½É±‘YM…±”¤°İ¡¥ İ½Õ±(€€€€€€€€€¨½Ñ¡•Éİ¥Í”±¥À‰½ÑÑ½´µ…¹¡½É•ÍÕ‰Ñ¥Ñ±•Ì…¹Ñ¡”‰½ÑÑ½´±•ÑÑ•É‰½à(€€€€€€€€€¨‰…È½™˜µÍÉ••¸¸Q¡”İ½É±€¡=PÀ°‘É…İ¸…‰½Ù”¤­••ÁÌÑ¡”É½À¸€¨¼(€€€€€€€ì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}AÍáU%=ÉÑ¡½A…ÍÌì(€€€€€€€€€€€•áÑ•É¸¥¹Ğ}A!½ÉA±ÕÍ…Ñ”ì(€€€€€€€€€€€€¼¨É…ÜÑ¡”U$İ¥Ñ Ñ¡”™É…µ¥¹œÑ¡”Q¡½Í”¸Q¡”İ½É±€¡=PÀ°(€€€€€€€€€€€€€¨…‰½Ù”¤…ÍÍ•ÉÑÌ!½È¬™½È¥ÑÍ•±˜…ĞÍÕ‰µ¥ÍÍ¥½¸Í¼¥Ğ…¸¹•Ù•È‰”(€€€€€€€€€€€€€¨‘É…İ¸€ĞèÌµ¥µÑÉ…¹Í¥Ñ¥½¸ìİ¥Ñ¡½ÕĞÍİ…ÁÁ¥¹œ‰…¬¡•É”Ñ¡…Ğ…ÍÍ•ÉĞ(€€€€€€€€€€€€€¨…±Í¼İ¥‘•¹•Ñ¡”U$½ÉÑ¡¼°…¹Ñ¡”¥¹Ù•¹Ñ½Éä€´´…ÕÑ¡½É•™½È„(€€€€€€€€€€€€€¨€ÌÈÀµİ¥‘”™É…µ”€´´É•¹‘•É•ÍÅÕ¥Í¡•Ñ½İ…ÉÑ¡”•¹ÑÉ”™½ÈÑ¡”(€€€€€€€€€€€€€¨™É…µ”¥Ğ½Á•¹•¸I•ÍÑ½É•…™Ñ•Éİ…É‘ÌÍ¼¹½Ñ¡¥¹œ•±Í”Í••Ì¥Ğ¸€¨¼(€€€€€€€€€€€½¹ÍĞ¥¹ĞÍ…Ù•‘!½ÉA±ÕÌ€ô}A!½ÉA±ÕÍ¹…‰±•ì(€€€€€€€€€€€€¼¨Õ±°µÍÉ••¸€É59UL…É”…ÕÑ¡½É•™½ÈÑ¡”€ÌÈÀµİ¥‘”™É…µ”…¹µÕÍĞ(€€€€€€€€€€€€€¨‘É…Ü€ĞèÌ¸Q¡”…Ñ”…±½¹”‘½•Ì¹½Ğ­¹½ÜÑ¡…Ğ€´´¥Ğ½¹±äİ…Ñ¡•Ì(€€€€€€€€€€€€€¨…µ•MÑ…Ñ”°Ñ¡”€Éµ‰…­É½Õ¹Á¥¹œ…¹Ñ¡”™É…µ•‰Õ™™•ÈµÁÉ½Ñ•Ğ(€€€€€€€€€€€€€¨™±…œ°Í¼İ¡¥±”Ñ¡”¥¹Ù•¹Ñ½Éä½Á•¹Ì¥ĞÍÑ¥±°Í…åÌ!½È¬…¹Ñ¡”µ•¹Ô(€€€€€€€€€€€€€¨É•¹‘•É•ÍÅÕ¥Í¡•Ñ½İ…ÉÑ¡”•¹ÑÉ”™½ÈÑ¡”İ¡½±”ÑÉ…¹Í¥Ñ¥½¸(€€€€€€€€€€€€€¨€¡øÄÔ™É…µ•Ì¤°¹½Ğ©ÕÍĞ„™É…µ”¸9…µ”Ñ¡”µ•¹ÔÍÑ…Ñ•Ì•áÁ±¥¥Ñ±ä(€€€€€€€€€€€€€¨É…Ñ¡•ÈÑ¡…¸Ñ•ÍÑ¥¹œ€‰¹½Ğ…µ•Á±…äˆèÕÑÍ•¹•Ì…É”¹½Ğ…µ•Á±…ä(€€€€€€€€€€€€€¨•¥Ñ¡•È°…¹Ñ¡•¥È±•ÑÑ•É‰½à‰…ÉÌ<¹••Ñ¡”İ¥‘•¹•½ÉÑ¡¼Ñ¼(€€€€€€€€€€€€€¨É•… Ñ¡”ÍÉ••¸•‘•Ì¸€¨¼(€€€€€€€€€€€€¼¨ÍåÍMÑ…Ñ”…±½¹”İ…Ì¹½Ğ•¹½Õ èÑ¡”¥¹Ù•¹Ñ½Éä¥Ì„5ÍÑ…Ñ”(€€€€€€€€€€€€€¨€¡%¹Ù•¹Ñ½ÉåMÉ••¸½1½…‘MÑ…ÑÕÍMÉ••¸¤°…¹™½ÈÑ¡”İ¡½±”½Á•¹¥¹œ(€€€€€€€€€€€€€¨ÑÉ…¹Í¥Ñ¥½¸…µ•MÑ…Ñ”¥ÌMQ%10%¹…µ”İ¡¥±”Ñ¡”µ•¹Ô‘É…İÌ½Ù•È(€€€€€€€€€€€€€¨Ñ¡”İ½É±€´´Í¼Ñ¡”!½È¬…Ñ”Í…¥€‰İ¥‘•¸ˆ…¹Ñ¡”µ•¹ÔÉ•¹‘•É•(€€€€€€€€€€€€€¨ÍÅÕ¥Í¡•™½ÈøÄÈ™É…µ•Ì¸MåÍ±…}5•¹ÕÑ¥Ù”¥ÌÑ¡”½¹”Í¥¹…°(€€€€€€€€€€€€€¨Ñ¡…Ğ¥ÌÑÉÕ”™É½´Ñ¡”Ù•Éä™¥ÉÍĞ™É…µ”€¡Í•ĞÑ¡”Í…µ”™É…µ”Ñ¡”(€€€€€€€€€€€€€¨‰ÕÑÑ½¸¥ÌÁÉ•ÍÍ•¤…¹ÍÑ…åÌÍ•Ğ…É½ÍÌÑ¡”¡…¹‘½™˜°Í¼¥Ğ¥Ì(€€€€€€€€€€€€€¨İ¡…Ğ‘•¥‘•Ì¡•É”¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡¥Ì½¹±äÁ¥­ÌÑ¡”U$Á…ÍÌÌ½ÉÑ¡¼…ÍÁ•Ğ¸½É¥¹œÑ¡”1H(€€€€€€€€€€€€€¨=1=UH½¸5•¹ÕÑ¥Ù”¥Ì„‘¥™™•É•¹ĞÑ¡¥¹œ•¹Ñ¥É•±ä…¹¥Ìİ¡…Ğ(€€€€€€€€€€€€€¨…ÕÍ•Ñ¡”½¹”µ™É…µ”‰±…¬µÍ­ä™±…Í ‘½Õµ•¹Ñ•¥¸Ñ¡”±•…È(€€€€€€€€€€€€€¨½±½ÕÈ‰±½¬‰•±½Ü€´´¹½ĞÉ”µ…Éµ•¡•É”¸€¨¼(€€€€€€€€€€€€¼¨€¸¸¹‰ÕĞ=91d½¹”Ñ¡”İ½É±¡…ÌÍÑ½ÁÁ•‰•¥¹œ‘É…İ¸¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨Q¡”ÍÉ••¸™…‘”¥Ì„™Õ±°µ™É…µ”ÁÉ¥´¥¸Ñ¡¥ÌÍ…µ”=P°Í¼¥Ğ¥Ì(€€€€€€€€€€€€€¨™É…µ•‰äİ¡…Ñ•Ù•È…ÍÁ•ĞÑ¡¥ÌÁ…ÍÌÕÍ•Ì¸]¡¥±”Ñ¡”İ½É±¥Ì(€€€€€€€€€€€€€¨ÍÑ¥±°½¸ÍÉ••¸Ñ¡”İ½É±¥Ì]%°Í¼„€ĞèÌ™…‘”‘…É­•¹Ì½¹±äÑ¡”(€€€€€€€€€€€€€¨µ¥‘‘±”…¹±•…Ù•Ì™Õ±°µ‰É¥¡Ñ¹•ÍÌ…µ•Á±…ä¥¸Ñ¡”Í¥‘”‰…ÉÌ€´´(€€€€€€€€€€€€€¨Ù¥Í¥‰±”½¸Ñ¡”İ…ä¥¸°…¹½¸Ñ¡”İ…ä½ÕĞ…ÌÑ¡”‰…ÉÌ€‰ÍÕ‘‘•¹±ä(€€€€€€€€€€€€€¨‘¥Í…ÁÁ•…Èˆİ¡¥±”…µ•Á±…äÉ•ÑÕÉ¹Ì¥¸„€ĞèÌİ¥¹‘½Ü¸MÑ…å¥¹œİ¥‘”(€€€€€€€€€€€€€¨™½ÈÑ¡½Í”™É…µ•Ìµ…­•ÌÑ¡”™…‘”½Ù•ÈÑ¡”İ¡½±”İ¥¹‘½Ü…Ğ…¹ä(€€€€€€€€€€€€€¨…ÍÁ•Ğ°€ÄØèä½Èİ¥‘•È¸(€€€€€€€€€€€€€¨(€€€€€€€€€€€€€¨=¹”Ñ¡”İ½É±¥Ì½¹”Ñ¡”µ•¹Ô½İ¹ÌÑ¡”ÍÉ••¸…¹€ĞèÌ¥ÌÉ¥¡Ğ°(€€€€€€€€€€€€€¨İ¡¥ ¥Ì…±Í¼İ¡…ĞÍÑ½ÁÌÑ¡”¥Ñ•µÌ…¹Ñ¡”Á½ÉÑÉ…¥Ğ™É½´‰•¥¹œ(€€€€€€€€€€€€€¨‘É…İ¸ÍÅÕ¥Í¡•Ñ½İ…ÉÑ¡”•¹ÑÉ”½Ù•ÈÑ¡”‰±…¬¸€¨¼(€€€€€€€€€€€½¹ÍĞ¥¹ĞÕ¥]½É±‘=¹MÉ••¸€ô}A]½É±‘É…İ¹Q¡¥ÍÉ…µ”ñğ}AÍáAÉ•Í•¹Ñ1…ÍÑÉ…µ”ì(€€€€€€€€€€€½¹ÍĞ¥¹ĞÕ¥5•¹ÕMÑ…Ñ”€ô€¡}MåÍ]½É¬¹ÍåÍ±…Ì€˜MåÍ±…}5•¹ÕÑ¥Ù”¤€€€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}%¹Ù•¹Ñ½ÉåMÉ••¸€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}1½…‘MÑ…ÑÕÍMÉ••¸€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}A…Á•É5…ÁMÉ••¸€€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}M…Ù•MÉ••¸€€€€€€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}=ÁÑ¥½¹MÉ••¸€€€€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}…µ•]½É¬¹…µ•MÑ…Ñ”€ôô…µ•MÑ…Ñ•}1½…‘5…ÁMÉ••¸€€€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}MÑ…ÑÕÍ5•¹Ô€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}=ÁÑ¥½¹Í5•¹Ôñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}5…ÁMÉ••¸€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}M…Ù•5•¹ÔÀ€€ñğ(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€}MåÍ]½É¬¹ÍåÍMÑ…Ñ”€ôôMåÍMÑ…Ñ•}M…Ù•5•¹ÔÄì(€€€€€€€€€€€€¼¨]¡¥±”Ñ¡”™…‘”¥Ì½Á…ÅÕ”¥Ğ%LÑ¡”¥µ…”…¹Ñ¡”…Ñ”¡½±‘ÌÑ¡”(€€€€€€€€€€€€€¨™É…µ¥¹œÑ¡”™…‘”ÍÑ…ÉÑ•Õ¹‘•È€¡Í•”¥ÑÌ™…‘”‰É…¹ ¤ìÑ¡”™É…µ”(€€€€€€€€€€€€€¨İ…Ì±•…É•İ¥Ñ Ñ¡…Ğ™É…µ¥¹œÑ½¼¸9…ÉÉ½İ¥¹œ¡•É”…¹åİ…ä½¸Ñ¡”(€€€€€€€€€€€€€¨Ñ¥¬„µ•¹ÔÍÉ••¸Ñ½½¬½Ù•È±•™ĞÑ¡”½Á…ÅÕ”™…‘”¥¸Ñ¡”€ĞèÌ(€€€€€€€€€€€€€¨µ¥‘‘±”…¹Ñ¡”‰…ÉÌÍ¡½İ¥¹œÑ¡…Ğ±•…È°Ñ¡”ÍÑ…±”™½œ½±½ÕÈ°™½È(€€€€€€€€€€€€€¨„™É…µ”€¡•¹Ñ•É¥¹œ=AQ%=8™É½´Á…ÕÍ”½È™É½´…µ•Á±…ä¤¸€¨¼(€€€€€€€€€€€½¹ÍĞ¥¹ĞÕ¥…‘•=Á…ÅÕ”€ô€¡}MÉ••¹}…‘•MÑ…ÑÕÌ€˜€ÁàÜ¤€øôMÉ••¹…‘•MÑ…Ñ•}I•Í•ÑQ¥µ•ÍÑ•À€˜˜(€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€€¡}MÉ••¹}…‘•MÑ…ÑÕÌ€˜€ÁàÜ¤€ğôMÉ••¹…‘•MÑ…Ñ•}…‘•%¹MÑ…ÉĞì(€€€€€€€€€€€½¹ÍĞ¥¹ĞÕ¥%Í5•¹Ô€ôÕ¥5•¹ÕMÑ…Ñ”€˜˜€…Õ¥]½É±‘=¹MÉ••¸€˜˜€…Õ¥…‘•=Á…ÅÕ”ì((€€€€€€€€€€€€¼¨¡…É…Ñ•ÈM•±•Ğ½Ù•È…µ•Á±…ä±…åÌ½ÕĞ±¥­”¥Ğ‘½•Ì½¸Ñ¡”(€€€€€€€€€€€€€¨Ñ¥Ñ±”ÍÉ••¸€¡İ¥‘•¹•¹…Ñ¥Ù”µ•¹Ô°}AÍá]¥‘•5•¹Ô¤°‰ÕĞÑ¡”İ½É±(€€€€€€€€€€€€€¨‰•¡¥¹¥Ğ­••ÁÌÑ¡”…µ•Á±…ä…Ñ”½¸°…¹Ñ¡¥ÌÁ…ÍÌÑ¡•¸™É…µ•(€€€€€€€€€€€€€¨Ñ¡”µ•¹Ô…Ì…µ•Á±…äèé½½µ•¥¸…Ğ€ÄØèä¸€¨¼(€€€€€€€€€€€•áÑ•É¸¥¹ĞA}¡…É…M•±•Ñ}%Í=Á•¸¡Ù½¥¤ì(€€€€€€€€€€€½¹ÍĞ¥¹ĞÕ¥¡…É…M•±•Ğ€ôA}¡…É…M•±•Ñ}%Í=Á•¸ ¤ì((€€€€€€€€€€€}A!½ÉA±ÕÍ¹…‰±•€ô€¡Õ¥%Í5•¹ÔñğÕ¥¡…É…M•±•Ğ¤€ü€À€è}A!½ÉA±ÕÍ…Ñ”ì(€€€€€€€€€€€}AÍáU%=ÉÑ¡½A…ÍÌ€€€ô€Äì(€€€€€€€€€€€ÍÉ…İ=Ğ ™}=É‘•É¥¹Q…‰±”Ém}Ñ¥Ù•	Õ™™•É%‘át¤ì(€€€€€€€€€€€}AÍáU%=ÉÑ¡½A…ÍÌ€€€ô€Àì(€€€€€€€€€€€}A!½ÉA±ÕÍ¹…‰±•€ôÍ…Ù•‘!½ÉA±ÕÌì(€€€€€€€ô(•±Í”(€€€€€€€ÍÉ…İ=Ğ ™}=É‘•É¥¹Q…‰±”Ém}Ñ¥Ù•	Õ™™•É%‘át¤ì(•¹‘¥˜(€€€€€€€51}QI ‰=PÈµ‘½¹”ˆ¤ì(€€€€€€€ALÕ}1==A}QI ‰=PÈ‘É…ÜÉ•ÑÕÉ¹•ˆ¤ì(¥™‘•˜M!}A}A=IP(€€€€€€€€¼¨Q¡”‘•Ø½¹Í½±”¥Ì¹½Ü‘É…İ¸Ù¥„}AÍåa}A½ÍÑ…ÁÑÕÉ•!½½¬€¡É•¥ÍÑ•É•¥¸µ…¥¹}ÁŒ¹Œ¤(€€€€€€€€€¨%9M%AÍåa}¹‘M•¹”°QHÑ¡”™É••é”µ™É…µ”…ÁÑÕÉ”ƒŠPÍ¼¥ĞÌ¹•Ù•È‰…­•¥¹Ñ¼„(€€€€€€€€€¨™É½é•¸Á…ÕÍ”€¼€‰¹¼µ…Àˆ¥µ…”€¡İ¡¥ ÕÍ•Ñ¼¡½ÍĞÑ¡”±¥Ù”½¹Í½±”……¥¹ÍĞÑ¡”(€€€€€€€€€¨™É½é•¸½Áäİ¡•¸Ñ¡”½¹Í½±”İ…Ì…±É•…‘ä½Á•¸‰•™½É”Á…ÕÍ¥¹œ¤¸9½Ğ‘É…İ¸¡•É”¸€¨¼(€€€€€€€51}QI ‰AÍåa}¹‘M•¹”ˆ¤ì(€€€€€€€ALÕ}	==Q}=9 ‰…µ”èÁÉ•Í•¹Ñ¥¹œ™¥ÉÍĞ…µ”™É…µ”ˆ¤ì(€€€€€€€AÍåa}¹‘M•¹” ¤ì(€€€€€€€ALÕ}	==Q}=9 ‰…µ”è™¥ÉÍĞ…µ”ÁÉ•Í•¹ĞÉ•ÑÕÉ¹•ˆ¤ì(€€€€€€€ALÕ}1==A}QI ‰…µ”™É…µ”ÁÉ•Í•¹ĞÉ•ÑÕÉ¹•ˆ¤ì(€€€€€€€€¼¨•µ…¹µ‘É¥Ù•¸Ñ•áÑÕÉ”µÁ…¬½µÁ½Í•Ì€¡Á}Á½ÉĞ½ÍÉŒ½Ñ•áÁ…­}±…éä¹Œ¤¸IÕ¹Ì(€€€€€€€€€¨!I°…™Ñ•ÈÑ¡”=PÍÕ‰µ¥Ğ…¹…™Ñ•ÈÑ¡”Íİ…À¥¹Í¥‘”AÍåa}¹‘M•¹”°(€€€€€€€€€¨‰•…ÕÍ”¥ĞÉ•…Ñ•Ì…¹IA1L0Ñ•áÑÕÉ”½‰©•ÑÌèÁÁ±å!¥É•Í=Ù•ÉÉ¥‘”(€€€€€€€€€¨¡…Ì…±É•…‘ä‰…­•0¹…µ•Ì¥¹Ñ¼Ñ¡¥Ì™É…µ”ÌÁÉ¥µÌ°Í¼Ñ¡”Í…µ”İ½É¬(€€€€€€€€€¨¥¹Í¥‘”Ñ¡”µ¥µ™É…µ”LµÅÕ•Õ”‘É…¥¸¥¸™á}%¹…µ•É…Üİ½Õ±‘•±•Ñ”„(€€€€€€€€€¨¹…µ”„ÍÕ‰µ¥ÑÑ•ÁÉ¥´ÍÑ¥±°Á½¥¹ÑÌ…Ğ¸A½ÍĞµÍİ…À…±Í¼ÁÕÑÌÑ¡”½ÍĞ¥¸(€€€€€€€€€¨Ñ¡”İ¥¹‘½ÜÑ¡”ATİ½Õ±½Ñ¡•Éİ¥Í”ÍÁ•¹‰±½­•½¸Ñ¡”9aP™É…µ”Ì(€€€€€€€€€¨Íİ…À°…¹±•…Ù•ÌÑ¡”É•¹‘•É•ÈÌ‰½Õ¹µÑ•áÑÕÉ”…¡”¡½¹•ÍĞ™½È™É•”è(€€€€€€€€€¨‰½Ñ ÕÁ±½…‘•ÉÌ•¹½¸±	¥¹‘Q•áÑÕÉ” À¤…¹I}	•¥¹M•¹”é•É½•ÌÑ¡”(€€€€€€€€€¨…¡”…ĞÑ¡”Ñ½À½˜Ñ¡”¹•áĞ™É…µ”¸€¨¼(€€€€€€€Q•áA…­1…éå}AÕµÀ ¤ì(€€€€€€€ALÕ}1==A}QI ‰Ñ•áÑÕÉ”µÁ…¬ÁÕµÀÉ•ÑÕÉ¹•ˆ¤ì(€€€€€€€51}QI ‰™É…µ”µ‘½¹”ˆ¤ì(€€€€€€€¥˜€¡}M!}A½ÍÑ¥É•QÉ…”€ø€À¤ì(€€€€€€€€€€€}M!}A½ÍÑ¥É•QÉ…”´´ì(€€€€€€€ô(€€€€€€€€¼¨¹ÍÑ…¬…¹…Éä¡•¬€¨¼(€€€€€€€¥˜€¡}ÍÑ…­…¹…Éä€„ô€Áá	¤ì(€€€€€€€ô(€€€€€€€ô€¼¨±½Í”}ÍÑ…­…¹…ÉäÍ½Á”€¨¼(•¹‘¥˜(€€€ô((€€€€Õ¹‘•˜Q%-M}AI}M=9}5%8(€€€€Õ¹‘•˜!}	19-M}AI}M=9(€€€€Õ¹‘•˜!}	19-M}AI}Q%,(€€€€Õ¹‘•˜!}	19-M}Q=}M}=9YIM%=9}Q=H(€€€€Õ¹‘•˜!}	19-M}AI}I5}5%8(€€€€Õ¹‘•˜!}	19-M}DÄÉ}Q=}M}M1(€€€€Õ¹‘•˜!}	19-M}IY%Qe}M1(€€€€Õ¹‘•˜Y}	19-M}5`)ô