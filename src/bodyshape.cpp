// Kerosene - Body Shape (Wardrobe > Body Shape): body sliders, body size, face shape,
// clothes fit and bounce.
//
// Credits. How all of this is done comes from the Modmee Character Editor by Modmee
// (github.com/Modmee/modmee-character-editor, GPL-3.0-or-later), used with its author's permission; Kerosene's code here
// is its own, written from that method. Modmee is built on the research and data of KLVS and Z-ROX (GPL-3.0-or-later),
// whose notice asks every work made from it to credit "KLVS and Z-ROX": the body-control store chain, the setter and
// the bone look-up are theirs. The game's own names of its body controls come from SixNG by holdmysocks, the library
// behind OpenVI by TheoBIET (GPL-3.0).
//
// How (game build 1.0.2.1 only; every routine's first bytes below were checked against game_scarlett_master.exe 1.0.2.1,
// PE timestamp 1794606036, before any code was written):
//   Body controls. A ped's body is shaped by named controls (fat and muscle per body part, breasts, hips...), each a
//   float in a parameter store. The store: the ped's ECS id (+0x9C) -> entity (0x04D9FA40) -> component slots picked
//   by three type indices (globals 0x0ABC3B18, 0x099A9FE8, 0x0A95DF30) -> store. Its controls: +0x20 a list of
//   12-byte entries {id, type, .., slot u16 at +0xA}, +0x50 their count, +0x68 the values by slot; body controls have
//   type 0x2DEEFADD. The game's setter 0x04F95310 (store, id, value) writes one. Many controls have a "more" and a
//   "less" input; one slider here drives both. Values are written on top of the character's own (read once, kept in
//   bodyshape.ini), and written again whenever the game puts its own back; a control the game keeps setting (one its
//   animation drives) is left to the game.
//   Size. Rows 1 and 2 of the ped's entity matrix (+0x40) hold "size - 1" in their spare w slots (+0x1C, +0x2C), and so
//   do three more matrices the ped owns (+0x28 -> +0x160 and +0x1E0, +0x38 -> +0x50). The game puts them back, so they
//   are held every frame. Never below the character's own size (Lucia 0.942).
//   Pose hook. The game poses a skeleton from an animation frame in one routine (0x04DA5740, three register
//   arguments, no stack arguments). Its first 19 bytes (eight pushes and a sub rsp) are replaced by a jump to a small
//   stub that runs them, the rest of the routine, then calls Kerosene with the skeleton. The stub lives in its own page
//   that is never freed, so a game thread can never fall into freed memory; an Insert reload or Unload only clears the
//   callback (and waits until no thread is inside it). The code is written while every other thread is suspended and
//   none is inside those bytes. In the callback, bone offsets go on top of the game's own pose, and the skeleton's
//   object-space transforms are rebuilt (0x04DA4DB0):
//     face shape   head bones moved and scaled (bone index 0x000746E0, world position 0x04FB4F10 and rotation
//                  0x05129280 to steer by the head's own directions);
//     bounce       breast and butt bones on a damped spring that follows the body;
//     clothes fit  a garment's own bones (gm_*) moved outward or inward from the body bone they hang on; build: upper
//                  arms and forearms lengthened along their own line;
//     standing     a body taller than the character's own would stand on bent knees (the game holds the hips at the
//                  rig's height): the root is lifted and the legs straightened so the feet stay where they were. The
//                  frame the skeleton was posed from is read from the pose job's registers (rsi, rdi at the call at
//                  0x048AB43B), and two more hooks of the same kind (the copy job 0x048ADB00, the pose job 0x048AB3F0)
//                  carry the lift into the copies hair, lashes and cloth are worked out from.
// What keeps it safe:
//   - Jason, Lucia and human NPCs with supported body controls and skeletons. Size never goes below the character's
//     own, head and eye growth are capped, the game's head-scale control is never offered.
//   - game build 1.0.2.1 only (build stamp, image size, every routine's first bytes); a routine another mod already
//     changed is left alone, and only what needs it is switched off;
//   - every read and write of game memory and every game call is under SEH; a fault switches that part off for the
//     session and says so;
//   - nothing is written while every slider is at its start; Unload Kerosene puts the character's own body back.
#include "kerosene.h"

#include <atomic>
#include <cstring>
#include <map>
#include <set>

#if defined(_WIN32) && defined(_MSC_VER)
#include <intrin.h>
#include <tlhelp32.h>
#endif

namespace bodyshape {
namespace {

// ============================================================================================
//  What the sliders are
// ============================================================================================
enum Group { G_CHEST, G_BELLY, G_HIPS, G_LEGS, G_ARMS, G_BACK, G_COUNT };
const char* const kGroupName[G_COUNT] = {"Chest", "Belly & Waist", "Hips & Butt", "Legs", "Arms & Shoulders", "Back & Neck"};
const char* const kGroupDesc[G_COUNT] = {
    "Chest fat and muscle, breast size, height, spacing and roundness, cleavage, chest height.",
    "Belly fat, muscle and roundness, love handles.",
    "Hip fat, muscle, width and height; butt fat, muscle and size.",
    "Thigh and calf fat and muscle.",
    "Shoulder, upper arm and forearm fat and muscle, biceps, triceps.",
    "Back fat and muscle, neck fat and muscle."};

// kind 0: a shape control; 1: fat (Body Fat moves it with the rest); 2: muscle (Body Muscle moves it with the rest).
// more / less: the game's control ids for values above and below the character's own (less 0: one input only).
struct Control { const char* key; const char* label; int group; uint32_t more, less; int kind; };
const Control kControls[] = {
    {"chest_fat", "Chest Fat", G_CHEST, 0xFBC18785u, 0x47164EB7u, 1},
    {"chest_muscle", "Chest Muscle", G_CHEST, 0xF8CA1901u, 0, 2},
    {"breast_size", "Breast Size", G_CHEST, 0x377B0101u, 0x48F90678u, 0},
    {"breast_height", "Breast Height", G_CHEST, 0xF9BC636Eu, 0x12B6DD5Fu, 0},
    {"breast_spacing", "Breast Spacing", G_CHEST, 0xB3E7142Fu, 0x36C800C8u, 0},
    {"breast_round", "Breast Roundness", G_CHEST, 0x8A7D0C78u, 0xB2EFCB7Fu, 0},
    {"cleavage", "Cleavage", G_CHEST, 0xF9DC7B4Cu, 0xC7717EDFu, 0},
    {"chest_height", "Chest Height", G_CHEST, 0xA064C82Bu, 0x9B89A2B0u, 0},
    {"belly_fat", "Belly Fat", G_BELLY, 0xEFC858C0u, 0x74A5940Eu, 1},
    {"belly_muscle", "Belly Muscle", G_BELLY, 0x860A629Au, 0, 2},
    {"belly_round", "Belly Roundness", G_BELLY, 0xA1AEDE2Au, 0, 0},
    {"love_handles", "Love Handles", G_BELLY, 0xB0C81E7Fu, 0x9FFEC641u, 1},
    {"love_handles_muscle", "Love Handles Muscle", G_BELLY, 0x3F088CD7u, 0, 2},
    {"hip_fat", "Hip Fat", G_HIPS, 0x0978BF99u, 0x596B89F1u, 1},
    {"hip_muscle", "Hip Muscle", G_HIPS, 0xFC1AAED3u, 0, 2},
    {"hip_width", "Hip Width", G_HIPS, 0x6C83D62Bu, 0, 0},
    {"hip_height", "Hip Height", G_HIPS, 0xA64A2B22u, 0xEE16A69Cu, 0},
    {"butt_fat", "Butt Fat", G_HIPS, 0xB65F7951u, 0x1D70BFC2u, 1},
    {"butt_muscle", "Butt Muscle", G_HIPS, 0x2267FEEBu, 0, 2},
    {"butt_size", "Butt Size", G_HIPS, 0x5A502AE2u, 0, 0},
    {"thigh_fat", "Thigh Fat", G_LEGS, 0x525A6395u, 0x7636CA63u, 1},
    {"thigh_muscle", "Thigh Muscle", G_LEGS, 0x9E37DC2Eu, 0, 2},
    {"calf_fat", "Calf Fat", G_LEGS, 0x4C92B04Au, 0xB3925C52u, 1},
    {"calf_muscle", "Calf Muscle", G_LEGS, 0x798AA11Fu, 0, 2},
    {"shoulder_fat", "Shoulder Fat", G_ARMS, 0x6D8264CAu, 0xFB039566u, 1},
    {"shoulder_muscle", "Shoulder Muscle", G_ARMS, 0xAB82DA7Bu, 0, 2},
    {"upper_arm_fat", "Upper Arm Fat", G_ARMS, 0xC8A41369u, 0x5A7029E5u, 1},
    {"upper_arm_muscle", "Upper Arm Muscle", G_ARMS, 0x37657A6Bu, 0, 2},
    {"biceps", "Biceps", G_ARMS, 0xC0FD5915u, 0, 2},
    {"triceps", "Triceps", G_ARMS, 0xA981E727u, 0, 2},
    {"forearm_fat", "Forearm Fat", G_ARMS, 0x7E5F130Bu, 0x49C5AC98u, 1},
    {"forearm_muscle", "Forearm Muscle", G_ARMS, 0x33C4E1EAu, 0, 2},
    {"back_fat", "Back Fat", G_BACK, 0x722B3991u, 0xE79422CFu, 1},
    {"back_muscle", "Back Muscle", G_BACK, 0x083E8443u, 0, 2},
    {"neck_fat", "Neck Fat", G_BACK, 0x334633C1u, 0xEFC4DBFFu, 1},
    {"neck_muscle", "Neck Muscle", G_BACK, 0x97D111CFu, 0, 2},
};
constexpr int NC = int(sizeof kControls / sizeof kControls[0]);
constexpr float kCtlMin = -0.5f, kCtlMax = 3.5f;    // a control's value is kept inside this
constexpr float kMaxSize = 2.5f;                    // the largest body size (the floor is the character's own)

// Face shape: head bones moved or scaled. Kinds: scale along the head's side / up / forward / all axes, move sideways
// (mirrored on the right), up, forward, back. lo / hi in the bone's units (scale share or metres). Adults only: the
// head and the eyes can only grow a little (0.10 and 0.12), and with the size floor no child-like proportions can be
// made. Don't widen these.
enum FaceKind { F_SIDE, F_UP, F_FWD, F_ALL, F_MSIDE, F_MUP, F_MFWD, F_MBACK };
struct FaceCtl { const char* key; const char* label; int section; const char* bone[2]; int kind; float lo, hi; bool random; };
enum FaceSection { S_HEAD, S_JAW, S_CHEEKS, S_EYES, S_EARS, S_NECK, S_COUNT };
const char* const kFaceSection[S_COUNT] = {"Head", "Jaw & Chin", "Cheeks", "Eyes", "Ears", "Teeth & Neck"};
const FaceCtl kFace[] = {
    {"head_w", "Head Width", S_HEAD, {"bm_head", nullptr}, F_SIDE, -0.15f, 0.10f, true},
    {"head_h", "Head Height", S_HEAD, {"bm_head", nullptr}, F_UP, -0.15f, 0.10f, true},
    {"head_d", "Head Depth", S_HEAD, {"bm_head", nullptr}, F_FWD, -0.15f, 0.10f, true},
    {"occ", "Back of the Head", S_HEAD, {"bm_occipitalis", nullptr}, F_MBACK, -0.010f, 0.012f, true},
    {"jaw_s", "Jaw Size", S_JAW, {"fb_jaw", nullptr}, F_ALL, -0.12f, 0.12f, true},
    {"jaw_w", "Jaw Width", S_JAW, {"fb_jaw", nullptr}, F_SIDE, -0.25f, 0.25f, true},
    {"jaw_f", "Jaw Forward", S_JAW, {"fb_jaw", nullptr}, F_MFWD, -0.012f, 0.012f, true},
    {"jaw_u", "Jaw Height", S_JAW, {"fb_jaw", nullptr}, F_MUP, -0.012f, 0.012f, true},
    {"chin_s", "Chin Size", S_JAW, {"bm_chin", nullptr}, F_ALL, -0.30f, 0.30f, true},
    {"chin_w", "Chin Width", S_JAW, {"bm_chin", nullptr}, F_SIDE, -0.30f, 0.30f, true},
    {"chin_f", "Chin Forward", S_JAW, {"bm_chin", nullptr}, F_MFWD, -0.012f, 0.012f, true},
    {"chin_u", "Chin Height", S_JAW, {"bm_chin", nullptr}, F_MUP, -0.012f, 0.012f, true},
    {"cheek_s", "Cheek Fullness", S_CHEEKS, {"bm_l_cheek", "bm_r_cheek"}, F_ALL, -0.30f, 0.30f, true},
    {"cheek_o", "Cheeks Out", S_CHEEKS, {"bm_l_cheek", "bm_r_cheek"}, F_MSIDE, -0.010f, 0.010f, true},
    {"cheek_u", "Cheek Height", S_CHEEKS, {"bm_l_cheek", "bm_r_cheek"}, F_MUP, -0.010f, 0.010f, true},
    {"eye_s", "Eye Size", S_EYES, {"fb_l_eyeball", "fb_r_eyeball"}, F_ALL, -0.12f, 0.12f, true},
    {"eye_o", "Eye Spacing", S_EYES, {"fb_l_eyeball", "fb_r_eyeball"}, F_MSIDE, -0.004f, 0.004f, true},
    {"eye_u", "Eye Height", S_EYES, {"fb_l_eyeball", "fb_r_eyeball"}, F_MUP, -0.004f, 0.004f, true},
    {"eye_f", "Eye Depth", S_EYES, {"fb_l_eyeball", "fb_r_eyeball"}, F_MFWD, -0.004f, 0.004f, true},
    {"iris_s", "Iris Size", S_EYES, {"fb_l_iris", "fb_r_iris"}, F_ALL, -0.25f, 0.25f, false},
    {"pupil_s", "Pupil Size", S_EYES, {"fb_l_pupil", "fb_r_pupil"}, F_ALL, -0.50f, 0.80f, false},
    {"ear_s", "Ear Size", S_EARS, {"earrig_l_canal", "earrig_r_canal"}, F_ALL, -0.25f, 0.30f, true},
    {"ear_o", "Ears Out", S_EARS, {"earrig_l_canal", "earrig_r_canal"}, F_MSIDE, -0.008f, 0.008f, true},
    {"ear_u", "Ear Height", S_EARS, {"earrig_l_canal", "earrig_r_canal"}, F_MUP, -0.008f, 0.008f, true},
    {"ear_lobe", "Earlobe Size", S_EARS, {"earrig_l_lobe", "earrig_r_lobe"}, F_ALL, -0.40f, 0.60f, true},
    {"ear_top_u", "Ear Tips Height", S_EARS, {"earrig_l_top", "earrig_r_top"}, F_MUP, -0.006f, 0.008f, true},
    {"ear_top_o", "Ear Tips Out", S_EARS, {"earrig_l_top", "earrig_r_top"}, F_MSIDE, -0.006f, 0.008f, true},
    {"teeth_s", "Teeth Size", S_NECK, {"fb_teeth_root_top", "fb_teeth_root_bot"}, F_ALL, -0.12f, 0.15f, false},
    {"throat", "Throat", S_NECK, {"bm_throat2", nullptr}, F_MFWD, -0.008f, 0.010f, true},
    {"neck_w", "Neck Sides", S_NECK, {"bm_l_mastoid2", "bm_r_mastoid2"}, F_MSIDE, -0.008f, 0.010f, true},
};
constexpr int NF = int(sizeof kFace / sizeof kFace[0]);

// Clothes fit, in centimetres: a garment's own bones move outward (or inward) from the body. The last two move body
// bones along their own line (shoulder width, arm length), only longer.
struct FitCtl { const char* key; const char* label; const char* desc; float lo; };
const FitCtl kFit[] = {
    {"chest", "Clothes at the Chest", "Moves the clothes away from the body (or onto it) around the chest.", -6.f},
    {"waist", "Clothes at the Waist", "Around the waist and belly.", -6.f},
    {"hips", "Clothes at the Hips", "Around the hips and the butt.", -6.f},
    {"legs", "Clothes at the Legs", "Around the thighs and knees.", -6.f},
    {"shoulders", "Clothes at the Shoulders", "Around the shoulders and the neck.", -6.f},
    {"bust", "Bust of the Clothes", "The cups of a bra or a top's bust.", -6.f},
    {"shoulder_w", "Shoulder Width", "Each shoulder further out: the body and what's worn on it move together.", 0.f},
    {"arm_len", "Arm Length", "Longer arms: the body and what's worn on it move together.", 0.f},
};
constexpr int NFIT = int(sizeof kFit / sizeof kFit[0]);
constexpr int kFitAxial = 6;     // groups from here on move along the bone
constexpr float kFitHi = 25.f;   // centimetres
struct FitBone { const char* name; int grp; uint8_t layer; };  // layer: 0=inner upper, 1=outer upper, 2=lower
const FitBone kFitBones[] = {
    {"gm_bra_c_spine4_c", 5, 0}, {"gm_bra_l_breast01_c", 5, 0}, {"gm_bra_l_breast02_c", 5, 0}, {"gm_bra_l_breast02_i", 5, 0},
    {"gm_bra_l_breast02_o", 5, 0}, {"gm_bra_l_breast03_c", 5, 0}, {"gm_bra_l_breast03_i", 5, 0}, {"gm_bra_l_breast03_o", 5, 0},
    {"gm_bra_l_breast04_c", 5, 0}, {"gm_bra_l_breast04_i", 5, 0}, {"gm_bra_l_strap01_c", 5, 0}, {"gm_bra_r_breast01_c", 5, 0},
    {"gm_bra_r_breast02_c", 5, 0}, {"gm_bra_r_breast02_i", 5, 0}, {"gm_bra_r_breast02_o", 5, 0}, {"gm_bra_r_breast03_c", 5, 0},
    {"gm_bra_r_breast03_i", 5, 0}, {"gm_bra_r_breast03_o", 5, 0}, {"gm_bra_r_breast04_c", 5, 0}, {"gm_bra_r_breast04_i", 5, 0},
    {"gm_bra_r_strap01_c", 5, 0},
    {"gm_l01_c_pelvis_cb", 2, 2}, {"gm_l01_c_pelvis_cf", 2, 2}, {"gm_l01_c_pelvis_cm", 2, 2}, {"gm_l01_c_pelvis_l", 2, 2},
    {"gm_l01_c_pelvis_lb", 2, 2}, {"gm_l01_c_pelvis_lf", 2, 2}, {"gm_l01_c_pelvis_r", 2, 2}, {"gm_l01_c_pelvis_rb", 2, 2},
    {"gm_l01_c_pelvis_rf", 2, 2},
    {"gm_l01_c_spine0_cb", 1, 2}, {"gm_l01_c_spine0_cf", 1, 2}, {"gm_l01_c_spine0_l", 1, 2}, {"gm_l01_c_spine0_lb", 1, 2},
    {"gm_l01_c_spine0_lf", 1, 2}, {"gm_l01_c_spine0_r", 1, 2}, {"gm_l01_c_spine0_rb", 1, 2}, {"gm_l01_c_spine0_rf", 1, 2},
    {"gm_l01_c_spine1_cb", 1, 2}, {"gm_l01_c_spine1_cf", 1, 2}, {"gm_l01_c_spine1_l", 1, 2}, {"gm_l01_c_spine1_lb", 1, 2},
    {"gm_l01_c_spine1_lf", 1, 2}, {"gm_l01_c_spine1_r", 1, 2}, {"gm_l01_c_spine1_rb", 1, 2}, {"gm_l01_c_spine1_rf", 1, 2},
    {"gm_l01_l_knee_cb", 3, 2}, {"gm_l01_l_knee_cf", 3, 2}, {"gm_l01_l_knee_i", 3, 2}, {"gm_l01_l_knee_o", 3, 2},
    {"gm_l01_l_thigh01_cb", 3, 2}, {"gm_l01_l_thigh01_cf", 3, 2}, {"gm_l01_l_thigh01_i", 3, 2}, {"gm_l01_l_thigh01_o", 3, 2},
    {"gm_l01_l_thigh02_cb", 3, 2}, {"gm_l01_l_thigh02_cf", 3, 2}, {"gm_l01_l_thigh02_i", 3, 2}, {"gm_l01_l_thigh02_o", 3, 2},
    {"gm_l01_l_thighbutt_cb", 2, 2},
    {"gm_l01_r_knee_cb", 3, 2}, {"gm_l01_r_knee_cf", 3, 2}, {"gm_l01_r_knee_i", 3, 2}, {"gm_l01_r_knee_o", 3, 2},
    {"gm_l01_r_thigh01_cb", 3, 2}, {"gm_l01_r_thigh01_cf", 3, 2}, {"gm_l01_r_thigh01_i", 3, 2}, {"gm_l01_r_thigh01_o", 3, 2},
    {"gm_l01_r_thigh02_cb", 3, 2}, {"gm_l01_r_thigh02_cf", 3, 2}, {"gm_l01_r_thigh02_i", 3, 2}, {"gm_l01_r_thigh02_o", 3, 2},
    {"gm_l01_r_thighbutt_cb", 2, 2},
    {"gm_u01_c_neck1_cb", 0, 0}, {"gm_u01_c_neck1_cf", 0, 0}, {"gm_u01_c_neck1_lb", 0, 0}, {"gm_u01_c_neck1_lf", 0, 0},
    {"gm_u01_c_neck1_rb", 0, 0}, {"gm_u01_c_neck1_rf", 0, 0},
    {"gm_u01_c_pelvis_cb", 2, 0}, {"gm_u01_c_pelvis_cf", 2, 0}, {"gm_u01_c_pelvis_cm", 2, 0}, {"gm_u01_c_pelvis_l", 2, 0},
    {"gm_u01_c_pelvis_lb", 2, 0}, {"gm_u01_c_pelvis_lf", 2, 0}, {"gm_u01_c_pelvis_r", 2, 0}, {"gm_u01_c_pelvis_rb", 2, 0},
    {"gm_u01_c_pelvis_rf", 2, 0},
    {"gm_u01_c_spine0_cb", 1, 0}, {"gm_u01_c_spine0_cf", 1, 0}, {"gm_u01_c_spine0_l", 1, 0}, {"gm_u01_c_spine0_lb", 1, 0},
    {"gm_u01_c_spine0_lf", 1, 0}, {"gm_u01_c_spine0_r", 1, 0}, {"gm_u01_c_spine0_rb", 1, 0}, {"gm_u01_c_spine0_rf", 1, 0},
    {"gm_u01_c_spine1_cb", 1, 0}, {"gm_u01_c_spine1_cf", 1, 0}, {"gm_u01_c_spine1_l", 1, 0}, {"gm_u01_c_spine1_lb", 1, 0},
    {"gm_u01_c_spine1_lf", 1, 0}, {"gm_u01_c_spine1_r", 1, 0}, {"gm_u01_c_spine1_rb", 1, 0}, {"gm_u01_c_spine1_rf", 1, 0},
    {"gm_u01_c_spine2_cb", 1, 0}, {"gm_u01_c_spine2_cf", 1, 0}, {"gm_u01_c_spine2_l", 1, 0}, {"gm_u01_c_spine2_lb", 1, 0},
    {"gm_u01_c_spine2_lf", 1, 0}, {"gm_u01_c_spine2_r", 1, 0}, {"gm_u01_c_spine2_rb", 1, 0}, {"gm_u01_c_spine2_rf", 1, 0},
    {"gm_u01_c_spine3_cb", 0, 0}, {"gm_u01_c_spine3_cf", 0, 0}, {"gm_u01_c_spine3_l", 0, 0}, {"gm_u01_c_spine3_lb", 0, 0},
    {"gm_u01_c_spine3_lf", 0, 0}, {"gm_u01_c_spine3_r", 0, 0}, {"gm_u01_c_spine3_rb", 0, 0}, {"gm_u01_c_spine3_rf", 0, 0},
    {"gm_u01_c_spine4_cb", 0, 0}, {"gm_u01_c_spine4_cf", 0, 0}, {"gm_u01_c_spine4_l", 0, 0}, {"gm_u01_c_spine4_lb", 0, 0},
    {"gm_u01_c_spine4_lf", 0, 0}, {"gm_u01_c_spine4_r", 0, 0}, {"gm_u01_c_spine4_rb", 0, 0}, {"gm_u01_c_spine4_rf", 0, 0},
    {"gm_u01_c_spine5_cb", 0, 0}, {"gm_u01_c_spine5_cf", 0, 0}, {"gm_u01_c_spine5_l", 0, 0}, {"gm_u01_c_spine5_lb", 0, 0},
    {"gm_u01_c_spine5_lf", 0, 0}, {"gm_u01_c_spine5_r", 0, 0}, {"gm_u01_c_spine5_rb", 0, 0}, {"gm_u01_c_spine5_rf", 0, 0},
    {"gm_u01_c_spine6_cb", 0, 0}, {"gm_u01_c_spine6_cf", 0, 0}, {"gm_u01_c_spine6_l", 0, 0}, {"gm_u01_c_spine6_lb", 0, 0},
    {"gm_u01_c_spine6_lf", 0, 0}, {"gm_u01_c_spine6_r", 0, 0}, {"gm_u01_c_spine6_rb", 0, 0}, {"gm_u01_c_spine6_rf", 0, 0},
    {"gm_u01_c_thigh01_cb", 3, 0}, {"gm_u01_c_thigh01_cf", 3, 0}, {"gm_u01_c_trap", 4, 0},
    {"gm_u01_l_armpit", 0, 0}, {"gm_u01_l_delt_b", 4, 0}, {"gm_u01_l_delt_f", 4, 0}, {"gm_u01_l_delt_o", 4, 0},
    {"gm_u01_l_thigh01_cb", 3, 0}, {"gm_u01_l_thigh01_cf", 3, 0}, {"gm_u01_l_thigh01_o", 3, 0}, {"gm_u01_l_trap", 4, 0},
    {"gm_u01_r_armpit", 0, 0}, {"gm_u01_r_delt_b", 4, 0}, {"gm_u01_r_delt_f", 4, 0}, {"gm_u01_r_delt_o", 4, 0},
    {"gm_u01_r_thigh01_cb", 3, 0}, {"gm_u01_r_thigh01_cf", 3, 0}, {"gm_u01_r_thigh01_o", 3, 0}, {"gm_u01_r_trap", 4, 0},
    // Explicit outer upper garment bones (gm_u02_*, jackets/overshirts): stay outside inner layer
    {"gm_u02_c_neck1_cb", 0, 1}, {"gm_u02_c_neck1_cf", 0, 1}, {"gm_u02_c_neck1_lb", 0, 1}, {"gm_u02_c_neck1_lf", 0, 1},
    {"gm_u02_c_neck1_rb", 0, 1}, {"gm_u02_c_neck1_rf", 0, 1},
    {"gm_u02_c_pelvis_cb", 2, 1}, {"gm_u02_c_pelvis_cf", 2, 1}, {"gm_u02_c_pelvis_cm", 2, 1}, {"gm_u02_c_pelvis_l", 2, 1},
    {"gm_u02_c_pelvis_lb", 2, 1}, {"gm_u02_c_pelvis_lf", 2, 1}, {"gm_u02_c_pelvis_r", 2, 1}, {"gm_u02_c_pelvis_rb", 2, 1},
    {"gm_u02_c_pelvis_rf", 2, 1},
    {"gm_u02_c_spine0_cb", 1, 1}, {"gm_u02_c_spine0_cf", 1, 1}, {"gm_u02_c_spine0_l", 1, 1}, {"gm_u02_c_spine0_lb", 1, 1},
    {"gm_u02_c_spine0_lf", 1, 1}, {"gm_u02_c_spine0_r", 1, 1}, {"gm_u02_c_spine0_rb", 1, 1}, {"gm_u02_c_spine0_rf", 1, 1},
    {"gm_u02_c_spine1_cb", 1, 1}, {"gm_u02_c_spine1_cf", 1, 1}, {"gm_u02_c_spine1_l", 1, 1}, {"gm_u02_c_spine1_lb", 1, 1},
    {"gm_u02_c_spine1_lf", 1, 1}, {"gm_u02_c_spine1_r", 1, 1}, {"gm_u02_c_spine1_rb", 1, 1}, {"gm_u02_c_spine1_rf", 1, 1},
    {"gm_u02_c_spine2_cb", 1, 1}, {"gm_u02_c_spine2_cf", 1, 1}, {"gm_u02_c_spine2_l", 1, 1}, {"gm_u02_c_spine2_lb", 1, 1},
    {"gm_u02_c_spine2_lf", 1, 1}, {"gm_u02_c_spine2_r", 1, 1}, {"gm_u02_c_spine2_rb", 1, 1}, {"gm_u02_c_spine2_rf", 1, 1},
    {"gm_u02_c_spine3_cb", 0, 1}, {"gm_u02_c_spine3_cf", 0, 1}, {"gm_u02_c_spine3_l", 0, 1}, {"gm_u02_c_spine3_lb", 0, 1},
    {"gm_u02_c_spine3_lf", 0, 1}, {"gm_u02_c_spine3_r", 0, 1}, {"gm_u02_c_spine3_rb", 0, 1}, {"gm_u02_c_spine3_rf", 0, 1},
    {"gm_u02_c_spine4_cb", 0, 1}, {"gm_u02_c_spine4_cf", 0, 1}, {"gm_u02_c_spine4_l", 0, 1}, {"gm_u02_c_spine4_lb", 0, 1},
    {"gm_u02_c_spine4_lf", 0, 1}, {"gm_u02_c_spine4_r", 0, 1}, {"gm_u02_c_spine4_rb", 0, 1}, {"gm_u02_c_spine4_rf", 0, 1},
    {"gm_u02_c_spine5_cb", 0, 1}, {"gm_u02_c_spine5_cf", 0, 1}, {"gm_u02_c_spine5_l", 0, 1}, {"gm_u02_c_spine5_lb", 0, 1},
    {"gm_u02_c_spine5_lf", 0, 1}, {"gm_u02_c_spine5_r", 0, 1}, {"gm_u02_c_spine5_rb", 0, 1}, {"gm_u02_c_spine5_rf", 0, 1},
    {"gm_u02_c_spine6_cb", 0, 1}, {"gm_u02_c_spine6_cf", 0, 1}, {"gm_u02_c_spine6_l", 0, 1}, {"gm_u02_c_spine6_lb", 0, 1},
    {"gm_u02_c_spine6_lf", 0, 1}, {"gm_u02_c_spine6_r", 0, 1}, {"gm_u02_c_spine6_rb", 0, 1}, {"gm_u02_c_spine6_rf", 0, 1},
    {"gm_u02_l_clavicle_cb", 4, 1}, {"gm_u02_l_clavicle_cf", 4, 1}, {"gm_u02_l_clavicle_t", 4, 1}, {"gm_u02_l_clavicle_b", 4, 1},
    {"gm_u02_r_clavicle_cb", 4, 1}, {"gm_u02_r_clavicle_cf", 4, 1}, {"gm_u02_r_clavicle_t", 4, 1}, {"gm_u02_r_clavicle_b", 4, 1},
    {"gm_u02_l_shoulder_cb", 4, 1}, {"gm_u02_l_shoulder_cf", 4, 1}, {"gm_u02_l_shoulder_o", 4, 1}, {"gm_u02_l_shoulder_t", 4, 1},
    {"gm_u02_r_shoulder_cb", 4, 1}, {"gm_u02_r_shoulder_cf", 4, 1}, {"gm_u02_r_shoulder_o", 4, 1}, {"gm_u02_r_shoulder_t", 4, 1},
    {"gm_u02_l_upperarm_cb", 4, 1}, {"gm_u02_l_upperarm_cf", 4, 1}, {"gm_u02_l_upperarm_i", 4, 1}, {"gm_u02_l_upperarm_o", 4, 1},
    {"gm_u02_r_upperarm_cb", 4, 1}, {"gm_u02_r_upperarm_cf", 4, 1}, {"gm_u02_r_upperarm_i", 4, 1}, {"gm_u02_r_upperarm_o", 4, 1},
    {"gm_u02_l_upperarm01_cb", 4, 1}, {"gm_u02_l_upperarm01_cf", 4, 1}, {"gm_u02_l_upperarm01_i", 4, 1}, {"gm_u02_l_upperarm01_o", 4, 1},
    {"gm_u02_r_upperarm01_cb", 4, 1}, {"gm_u02_r_upperarm01_cf", 4, 1}, {"gm_u02_r_upperarm01_i", 4, 1}, {"gm_u02_r_upperarm01_o", 4, 1},
    {"gm_u02_l_upperarm02_cb", 4, 1}, {"gm_u02_l_upperarm02_cf", 4, 1}, {"gm_u02_l_upperarm02_i", 4, 1}, {"gm_u02_l_upperarm02_o", 4, 1},
    {"gm_u02_r_upperarm02_cb", 4, 1}, {"gm_u02_r_upperarm02_cf", 4, 1}, {"gm_u02_r_upperarm02_i", 4, 1}, {"gm_u02_r_upperarm02_o", 4, 1},
    {"gm_u02_l_delt_b", 4, 1}, {"gm_u02_l_delt_f", 4, 1}, {"gm_u02_l_delt_o", 4, 1}, {"gm_u02_l_trap", 4, 1},
    {"gm_u02_r_delt_b", 4, 1}, {"gm_u02_r_delt_f", 4, 1}, {"gm_u02_r_delt_o", 4, 1}, {"gm_u02_r_trap", 4, 1},
    {"gm_u02_l_bust_cf", 5, 1}, {"gm_u02_l_bust_i", 5, 1}, {"gm_u02_l_bust_o", 5, 1}, {"gm_u02_l_bust_b", 5, 1},
    {"gm_u02_r_bust_cf", 5, 1}, {"gm_u02_r_bust_i", 5, 1}, {"gm_u02_r_bust_o", 5, 1}, {"gm_u02_r_bust_b", 5, 1},
    {"skel_l_upperarm", 6, 0}, {"skel_r_upperarm", 6, 0},
    {"skel_l_forearm", 7, 0}, {"skel_r_forearm", 7, 0}, {"skel_l_hand", 7, 0}, {"skel_r_hand", 7, 0},
};

// Bounce: 0 is the game's own motion.
struct BounceCtl { const char* key; const char* label; const char* desc; float hi, def; };
const BounceCtl kBounce[] = {
    {"breast", "Breast Bounce", "Breasts bounce as the body moves (0: the game's own motion). Clothing moves with "
                                "them.", 200.f, 0.f},
    {"butt", "Butt Bounce", "The butt bounces as the body moves (0: the game's own motion). Clothing moves with it.", 200.f, 0.f},
    {"breast", "Breast Bounce", "Breasts swing on a spring that follows the body (0: the game's own motion). The bra and the top swing along.", 300.f, 0.f},
    {"butt", "Butt Bounce", "The butt swings on a spring that follows the body (0: the game's own motion). The clothes over it swing along.", 300.f, 0.f},
    {"soft", "Bounce Softness", "How slowly it swings: higher is softer and slower.", 100.f, 50.f},
    {"settle", "Bounce Settling", "How long it keeps swinging after a move: higher swings on for longer.", 100.f, 50.f},
};
const char* const kBounceBone[2][2] = {{"sec_l_full_breast", "sec_r_full_breast"}, {"bm_l_butt", "bm_r_butt"}};

// ============================================================================================
//  Each character's choices (Kerosene\bodyshape.ini)
// ============================================================================================
enum Who { JASON = 0, LUCIA = 1 };
constexpr uint32_t kJasonHash = 0x072B3FF4u, kLuciaHash = 0xD058819Fu;
struct Shape {
    bool trainingMuscle = false;  // let the game's refreshed muscle controls through until a slider moves
    float body[NC] = {};       // percent: + the "more" input, - the "less" input
    float size = 100.f;        // percent of the character's own size (never below 100)
    float face[NF] = {};       // percent of the control's range, -100 .. 100
    float fit[NFIT] = {};      // centimetres
    float bounce[4] = {0.f, 0.f, 50.f, 50.f};
    bool stand = true;         // a taller body stands on straight legs
    bool autoFit = true;       // auto garment anti-clip scaled per body zone
    float volWidth = 100.f;    // torso/body lateral width scale (100..300%)
    float volDepth = 100.f;    // torso/body front-to-back depth scale (100..300%)
    float volLower = 100.f;    // extra lower-body (hips/butt/thighs) thickness scale (100..300%)
    float armAngle = 0.f;      // extra outward arm angle at shoulders (0..40 deg, adds to auto)
    std::map<uint32_t, float> base;  // the character's own control values, read before anything was written
    float own = 0.f;           // the character's own size factor (0: not read yet)
};
struct Baseline {
    std::map<uint32_t, float> base;
    float own = 0.f;           // the live body's original size, 0 until read
};
struct Target {
    Ped ped;
    int story = -1;
    uint64_t model = 0;

    bool valid() const { return story >= 0 || model != 0; }
    bool operator==(const Target& other) const { return ped == other.ped && story == other.story && model == other.model; }
};
constexpr int kPresetSlots = 10;
Shape g_s[2];
Baseline g_storyBase[2];
std::map<uint64_t, Shape> g_npcShapes;
std::map<std::string, Shape> g_presets;  // file prefix for the character and slot
Target g_target;
bool g_inspecting = false;
Ped g_inspected, g_observer;
uint64_t g_inspectedModel = 0, g_observerModel = 0;
Shape& shapeOf(const Target& t) { return t.story >= 0 ? g_s[t.story] : g_npcShapes[t.model]; }
Shape& cur() { return shapeOf(g_target); }
const char* whoKey(int w) { return w == JASON ? "jason" : "lucia"; }
const char* whoName(int w) { return w == JASON ? "Jason" : "Lucia"; }
std::string targetName(const Target& t) {
    if (t.story >= 0) return whoName(t.story);
    return t.model ? models::prettyName(peds::nameOf(t.model)) : i18n::tr("No character selected");
}
bool g_loaded = false, g_dirtySave = false;
double g_saveAt = 0;
float g_macro[2] = {};         // the Body Fat and Body Muscle rows (an average, set from the controls when a page opens)
int g_presetMenu = -1;
int g_root = -1, g_groupMenu[G_COUNT] = {}, g_faceMenu = -1, g_faceSect[S_COUNT] = {}, g_fitMenu = -1, g_bounceMenu = -1;
int g_presetsMenu = -1;
bool g_faceDirty = true, g_fitDirty = true, g_bounceDirty = true, g_bodyDirty = true;
int g_root = -1, g_groupMenu[G_COUNT] = {}, g_faceMenu = -1, g_faceSect[S_COUNT] = {}, g_fitMenu = -1, g_bounceMenu = -1, g_stanceMenu = -1;
bool g_faceDirty = true, g_fitDirty = true, g_bounceDirty = true, g_bodyDirty = true, g_stanceDirty = true;

std::wstring iniPath() { return util::dataDir() + L"bodyshape.ini"; }

std::string npcPrefix(uint64_t model) { return util::fmt("npc.%016llX.", (unsigned long long)model); }
std::string profilePrefix(const Target& target) {
    return target.story >= 0 ? std::string(whoKey(target.story)) + "." : npcPrefix(target.model);
}
std::string presetPrefix(const std::string& profile, int slot) { return profile + util::fmt("preset.%d.", slot); }

void loadShape(const util::Ini& ini, const std::string& p, Shape& s) {
    for (int i = 0; i < NC; ++i) s.body[i] = std::min(150.f, std::max(-100.f, ini.getf(p + "body." + kControls[i].key, 0.f)));
    s.size = std::min(200.f, std::max(100.f, ini.getf(p + "size", 100.f)));
    for (int i = 0; i < NF; ++i) s.face[i] = std::min(100.f, std::max(-100.f, ini.getf(p + "face." + kFace[i].key, 0.f)));
    for (int i = 0; i < NFIT; ++i) s.fit[i] = std::min(kFitHi, std::max(kFit[i].lo, ini.getf(p + "fit." + kFit[i].key, 0.f)));
    for (int i = 0; i < 4; ++i) s.bounce[i] = std::min(kBounce[i].hi, std::max(0.f, ini.getf(p + "bounce." + kBounce[i].key, kBounce[i].def)));
    s.stand = ini.geti(p + "stand", 1) != 0;
}

void loadPresets(const util::Ini& ini, const std::string& profile) {
    for (int slot = 1; slot <= kPresetSlots; ++slot) {
        const std::string prefix = presetPrefix(profile, slot);
        if (ini.geti(prefix + "saved", 0) == 1) loadShape(ini, prefix, g_presets[prefix]);
    }
}

void load() {
    if (g_loaded) return;
    g_loaded = true;
    util::Ini ini;
    if (!ini.load(iniPath())) return;
    for (int w : {JASON, LUCIA}) {
        const std::string p = std::string(whoKey(w)) + ".";
        loadShape(ini, p, g_s[w]);
        loadPresets(ini, p);
        Baseline& base = g_storyBase[w];
        for (int i = 0; i < NC; ++i) s.body[i] = std::min(250.f, std::max(-100.f, ini.getf(p + "body." + kControls[i].key, 0.f)));
        s.size = std::min(300.f, std::max(100.f, ini.getf(p + "size", 100.f)));
        for (int i = 0; i < NF; ++i) s.face[i] = std::min(100.f, std::max(-100.f, ini.getf(p + "face." + kFace[i].key, 0.f)));
        for (int i = 0; i < NFIT; ++i) s.fit[i] = std::min(kFitHi, std::max(kFit[i].lo, ini.getf(p + "fit." + kFit[i].key, 0.f)));
        for (int i = 0; i < 4; ++i) s.bounce[i] = std::min(kBounce[i].hi, std::max(0.f, ini.getf(p + "bounce." + kBounce[i].key, kBounce[i].def)));
        s.stand = ini.geti(p + "stand", 1) != 0;
        s.autoFit = ini.geti(p + "stance.auto_fit", 1) != 0;
        s.volWidth = std::min(300.f, std::max(100.f, ini.getf(p + "vol.width", 100.f)));
        s.volDepth = std::min(300.f, std::max(100.f, ini.getf(p + "vol.depth", 100.f)));
        s.volLower = std::min(300.f, std::max(100.f, ini.getf(p + "vol.lower", 100.f)));
        s.armAngle = std::min(40.f, std::max(0.f, ini.getf(p + "vol.arm_angle", 0.f)));
        const float own = ini.getf(p + "own_size", 0.f);
        base.own = std::isfinite(own) && own > 0.8f && own < 1.25f ? own : 0.f;
        const std::string bp = p + "base.";
        for (const auto& kv : ini.kv) {
            if (kv.first.compare(0, bp.size(), bp) != 0) continue;
            const uint32_t id = uint32_t(strtoul(kv.first.c_str() + bp.size(), nullptr, 16));
            const float v = strtof(kv.second.c_str(), nullptr);
            if (id && std::isfinite(v) && base.base.size() < 4096) base.base[id] = std::min(kCtlMax, std::max(kCtlMin, v));
        }
    }
    for (const auto& kv : ini.kv) {
        const std::string& key = kv.first;
        if (key.size() <= 21 || key.compare(0, 4, "npc.") != 0 || key[20] != '.') continue;
        char* end = nullptr;
        const uint64_t model = strtoull(key.c_str() + 4, &end, 16);
        if (model && end == key.c_str() + 20 && !g_npcShapes.count(model)) {
            const std::string profile = npcPrefix(model);
            loadShape(ini, profile, g_npcShapes[model]);
            loadPresets(ini, profile);
        }
    }
}

std::string shapeNumber(float v) { return util::fmt("%g", double(v)); }

void saveShape(util::Ini& ini, const std::string& p, const Shape& s) {
    for (int i = 0; i < NC; ++i) if (s.body[i] != 0) ini.set(p + "body." + kControls[i].key, shapeNumber(s.body[i]));
    if (s.size != 100.f) ini.set(p + "size", shapeNumber(s.size));
    for (int i = 0; i < NF; ++i) if (s.face[i] != 0) ini.set(p + "face." + kFace[i].key, shapeNumber(s.face[i]));
    for (int i = 0; i < NFIT; ++i) if (s.fit[i] != 0) ini.set(p + "fit." + kFit[i].key, shapeNumber(s.fit[i]));
    for (int i = 0; i < 4; ++i) if (s.bounce[i] != kBounce[i].def) ini.set(p + "bounce." + kBounce[i].key, shapeNumber(s.bounce[i]));
    if (!s.stand) ini.seti(p + "stand", 0);
}

bool save() {
    util::Ini ini;
    for (int w : {JASON, LUCIA}) {
        const std::string p = std::string(whoKey(w)) + ".";
        saveShape(ini, p, g_s[w]);
        const Baseline& base = g_storyBase[w];
        if (base.own > 0) ini.set(p + "own_size", shapeNumber(base.own));
        for (const auto& b : base.base) ini.set(p + util::fmt("base.%08X", b.first), shapeNumber(b.second));
    }
    for (const auto& [model, shape] : g_npcShapes) saveShape(ini, npcPrefix(model), shape);
    for (const auto& [prefix, shape] : g_presets) {
        ini.seti(prefix + "saved", 1);  // a preset with all default values is still occupied
        saveShape(ini, prefix, shape);
    }
    if (!ini.save(iniPath(), "# Kerosene Body Shape: current settings and presets for Jason, Lucia, and NPC models.\n"
                             "# base.* and own_size are the story characters' original body values.\n")) {
        for (int i = 0; i < NC; ++i) if (s.body[i] != 0) ini.set(p + "body." + kControls[i].key, num(s.body[i]));
        if (s.size != 100.f) ini.set(p + "size", num(s.size));
        for (int i = 0; i < NF; ++i) if (s.face[i] != 0) ini.set(p + "face." + kFace[i].key, num(s.face[i]));
        for (int i = 0; i < NFIT; ++i) if (s.fit[i] != 0) ini.set(p + "fit." + kFit[i].key, num(s.fit[i]));
        for (int i = 0; i < 4; ++i) if (s.bounce[i] != kBounce[i].def) ini.set(p + "bounce." + kBounce[i].key, num(s.bounce[i]));
        if (!s.stand) ini.seti(p + "stand", 0);
        if (!s.autoFit) ini.seti(p + "stance.auto_fit", 0);
        if (s.volWidth != 100.f) ini.set(p + "vol.width", num(s.volWidth));
        if (s.volDepth != 100.f) ini.set(p + "vol.depth", num(s.volDepth));
        if (s.volLower != 100.f) ini.set(p + "vol.lower", num(s.volLower));
        if (s.armAngle != 0.f) ini.set(p + "vol.arm_angle", num(s.armAngle));
        if (s.own > 0) ini.set(p + "own_size", num(s.own));
        for (const auto& b : s.base) { char k[16]; snprintf(k, sizeof k, "%08X", b.first); ini.set(p + "base." + k, num(b.second)); }
    }
    if (!ini.save(iniPath(), "# Kerosene Body Shape (Wardrobe > Body Shape): what you set for Jason and Lucia.\n"
                             "# base.* are the character's own body values, read before anything was changed: delete this file to start over.\n"))
        util::log("bodyshape: could not write bodyshape.ini");
        return false;
    }
    return true;
}
void touch() {
    failsafe::beforeChange("Body Shape");  // 0.12.0: the lead's restore point, before their first change (a flag check after that)
    g_dirtySave = true;
    g_saveAt = util::now() + 1.0;
}

bool anyBody(const Shape& s) { for (float v : s.body) if (v != 0) return true; return false; }
bool anyFace(const Shape& s) { for (float v : s.face) if (v != 0) return true; return false; }
float avgFat(const Shape& s) {
    float sum = 0; int n = 0;
    for (int i = 0; i < NC; ++i) if (kControls[i].kind == 1) { sum += s.body[i]; ++n; }
    return n ? sum / float(n) : 0.f;
}
inline float smoothT(float t) { return t * (0.55f + 0.45f * t); }
float fatOverflow(const Shape& s) {
    const float f = std::max(0.f, avgFat(s));
    return f > 135.f ? std::min(1.f, (f - 135.f) / 115.f) : 0.f;  // 0 at 135% fat -> 1.0 at 250% fat
}
float volOverflow(const Shape& s) {
    const float v = std::max({0.f, s.volWidth - 100.f, s.volDepth - 100.f, s.volLower - 100.f});
    return std::min(1.f, v / 100.f);
}
float autoFitCm(const Shape& s, int grp, bool isLower) {
    if (!s.autoFit || grp < 0 || grp >= 6) return 0.f;
    const float effOv = std::max(fatOverflow(s), volOverflow(s));
    auto m = [&](int idx) {
        if (idx < 0 || idx >= NC) return 0.f;
        const float t = std::min(1.f, std::max(0.f, (s.body[idx] - 35.f) / 100.f));
        return smoothT(t);
    };
    if (isLower) {
        // Shorts legs get gentle world-space clearance; waist/hips use mild damp so shorts hug naturally
        if (grp == 3) return std::max({m(20), m(21) * 0.4f, effOv * 0.5f}) * (0.8f + 1.0f * effOv);
        return 0.f;
    }
    switch (grp) {
        case 0: return std::max({m(0), m(32) * 0.6f, effOv * 0.7f}) * (0.8f + 0.8f * effOv);     // chest: ~+1.6 cm world
        case 1: return std::max({m(8), m(11), m(10) * 0.6f, effOv * 0.8f}) * (1.0f + 1.4f * effOv); // waist: ~+2.4 cm world
        case 2: return std::max({m(13), m(17), m(15) * 0.6f, effOv * 0.7f}) * (0.8f + 1.0f * effOv); // hips: ~+1.8 cm world
        case 3: return std::max({m(20), effOv * 0.5f}) * (0.8f + 0.9f * effOv);                    // legs: ~+1.7 cm world
        case 4: return std::max({m(24), m(26) * 0.8f, m(34) * 0.4f, effOv * 0.7f}) * (1.0f + 1.4f * effOv); // shoulders/sleeves: ~+2.4 cm world
        case 5: return std::max({m(2), m(0) * 0.8f, effOv * 0.5f}) * (0.8f + 0.8f * effOv);        // bust: ~+1.6 cm world
        default: return 0.f;
    }
}
float autoFitDamp(const Shape& s, int grp, bool isLower) {
    if (!s.autoFit || grp < 0 || grp >= 6) return 0.f;
    const float effOv = std::max(fatOverflow(s), volOverflow(s));
    if (effOv <= 0.01f) return 0.f;
    if (isLower) return (grp == 1 || grp == 2) ? 0.25f * effOv : 0.f;
    return grp == 0 ? 0.08f * effOv : 0.f;
}
bool anyFit(const Shape& s) {
    for (float v : s.fit) if (v != 0) return true;
    for (int g = 0; g < 6; ++g)
        if (autoFitCm(s, g, false) > 0.05f || autoFitCm(s, g, true) > 0.05f ||
            autoFitDamp(s, g, false) > 0.01f || autoFitDamp(s, g, true) > 0.01f)
            return true;
    return false;
}
bool anyBounce(const Shape& s) { return s.bounce[0] > 0 || s.bounce[1] > 0; }
bool anyStance(const Shape& s) {
    return s.volWidth > 100.5f || s.volDepth > 100.5f || s.volLower > 100.5f || s.armAngle > 0.5f ||
           fatOverflow(s) > 0.01f || s.body[32] > 40.f || s.body[8] > 60.f;
}
bool anyActive(const Shape& s) { return anyBody(s) || s.size > 100.f || anyFace(s) || anyFit(s) || anyBounce(s) || anyStance(s); }
float faceValue(int i, float pct) { return pct >= 0 ? pct / 100.f * kFace[i].hi : -pct / 100.f * kFace[i].lo; }

// ============================================================================================
//  The game (build 1.0.2.1, MSVC builds only)
// ============================================================================================
bool g_simOn = false;          // the simulator: the menu acts as if the game were there (no game access)
int g_simWho = LUCIA;
uint64_t g_simModel = 0;
std::string g_why;             // why the body controls can't run ("" when they can)
std::string g_poseWhy;         // why face / fit / bounce / standing can't run
int g_state = 0;               // 0 not checked, 1 usable, -1 not usable

#if defined(_WIN32) && defined(_MSC_VER)
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint32_t kEntityFromId = 0x04D9FA40, kSetParam = 0x04F95310;
constexpr uint32_t kBoneIndex = 0x000746E0, kSkelUpdate = 0x04DA4DB0, kSkelPose = 0x04DA5740;
constexpr uint32_t kWorldPos = 0x04FB4F10, kWorldRot = 0x05129280;
constexpr uint32_t kCopyJob = 0x048ADB00, kPoseJob = 0x048AB3F0, kPoseJobRet = 0x048AB43B;
constexpr uint32_t kType3 = 0x0ABC3B18, kType1 = 0x099A9FE8, kType2 = 0x0A95DF30;
constexpr uint32_t kBodyDof = 0x2DEEFADD;
constexpr size_t kEcsOff = 0x9C;
struct Sig { uint32_t rva; uint8_t n; uint8_t b[24]; };
const Sig kCoreSigs[] = {
    {kEntityFromId, 16, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B}},
    {kSetParam, 16, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58}},
};
const Sig kPoseSigs[] = {
    {kBoneIndex, 16, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38}},
    {kSkelUpdate, 16, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0xD4, 0x01, 0x00, 0x00, 0x85, 0xC0, 0x7E, 0x4A}},
    {kWorldPos, 16, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x68, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x50, 0x41, 0x83, 0xF8, 0xFF}},
    {kWorldRot, 16, {0x56, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0xC5, 0x78, 0x29, 0x8C, 0x24, 0x80, 0x00}},
};
// The hooked routines' first whole instructions (what the stub runs before jumping on).
const Sig kPoseRoutine = {kSkelPose, 19, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00, 0x00}};
const Sig kCopyRoutine = {kCopyJob, 16, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38}};
const Sig kPoseJobRoutine = {kPoseJob, 15, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x41, 0x40}};

uintptr_t g_base = 0;

bool peek(uintptr_t a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T> bool rd(uintptr_t a, T& v) { return a > 0x10000 && peek(a, &v, sizeof(T)); }
bool readable(uintptr_t a, size_t n) {
    if (a < 0x10000 || !n) return false;
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    return a + n <= reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
}
bool inImage(uintptr_t a) { return a >= g_base && a < g_base + kImageSize; }
bool sigOk(const Sig& s) {
    uint8_t now[24] = {};
    return g_base && peek(g_base + s.rva, now, s.n) && memcmp(now, s.b, s.n) == 0;
}
bool writeFloat(uintptr_t a, float v) {
    if (!readable(a, 4)) return false;
    __try {
        *reinterpret_cast<volatile float*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = reinterpret_cast<uintptr_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !rd(g_base + 0x3C, pe) || pe < 0x40 || pe > 0x1000 || !rd(g_base + pe + 8, stamp) || !rd(g_base + pe + 0x18 + 0x38, size)) {
        g_why = "the game image can't be read";
        return false;
    }
    if (stamp != KEROSENE_GAME_BUILD || size != kImageSize) {
        g_why = "needs game build 1.0.2.1";
        return false;
    }
    for (const Sig& s : kCoreSigs)
        if (!sigOk(s)) {
            g_why = "the game's body-shape routines aren't where 1.0.2.1 has them";
            util::log("bodyshape: locked: the bytes at RVA %08X don't match", s.rva);
            return false;
        }
    g_poseWhy.clear();
    for (const Sig& s : kPoseSigs)
        if (!sigOk(s)) {
            g_poseWhy = "the game's skeleton routines aren't where 1.0.2.1 has them";
            util::log("bodyshape: face, fit, bounce and standing locked: the bytes at RVA %08X don't match", s.rva);
            break;
        }
    g_state = 1;
    util::log("bodyshape: bound (image %llX)%s", (unsigned long long)g_base, g_poseWhy.empty() ? "" : "; pose features off");
    return true;
}

// ---- body controls ------------------------------------------------------------------------
std::atomic<bool> g_coreFault{false};
uintptr_t guardedEntity(uint32_t id) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + kEntityFromId)(id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_coreFault = true;
        return 0;
    }
}
bool guardedSet(uintptr_t store, uint32_t id, float v) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_base + kSetParam)(store, id, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_coreFault = true;
        return false;
    }
}
// A component of an object by its type: six candidate slots at +0x18 + type * 6, 0x1E meaning none; the slot's
// pointer is at +0xA0 + slot * 8.
uintptr_t component(uintptr_t obj, size_t type) {
    for (int k = 0; k < 6; ++k) {
        uint8_t s = 0;
        if (!rd(obj + 0x18 + type * 6 + k, s)) return 0;
        if (s != 0x1E) {
            uintptr_t v = 0;
            return rd(obj + 0xA0 + size_t(s) * 8, v) ? v : 0;
        }
    }
    return 0;
}
uintptr_t storeOf(uintptr_t ped) {
    uint32_t ecs = 0;
    if (!ped || !rd(ped + kEcsOff, ecs) || !ecs) return 0;
    const uintptr_t ent = guardedEntity(ecs);
    uint8_t t3 = 0, t1 = 0, t2 = 0;
    if (!ent || !rd(g_base + kType3, t3) || !rd(g_base + kType1, t1) || !rd(g_base + kType2, t2)) return 0;
    const uintptr_t x = component(ent, t3);
    uintptr_t obj = 0, c = 0, s = 0;
    if (!x || !rd(x + 8, obj) || !obj) return 0;
    const uintptr_t a = component(obj, t1);
    uint8_t i = 0xFF;
    if (!a || !rd(a + 0x18, c) || !c || !rd(c + 0xC0 + t2, i) || i == 0xFF || !rd(c + 0x10 + size_t(i) * 8, s)) return 0;
    return s;
}
struct Dof { uint32_t id; float value; bool has; };
void dofsOf(uintptr_t s, std::vector<Dof>& out) {
    out.clear();
    uintptr_t list = 0, frame = 0;
    uint32_t n = 0;
    if (!s || !rd(s + 0x20, list) || !rd(s + 0x50, n) || n == 0 || n > 50000) return;
    rd(s + 0x68, frame);
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t id = 0, ty = 0;
        uint16_t slot = 0;
        if (!rd(list + k * 12, id) || !rd(list + k * 12 + 4, ty) || !rd(list + k * 12 + 0xA, slot)) break;
        if (ty != kBodyDof) continue;
        Dof d{id, 0.f, false};
        if (frame) d.has = rd(frame + size_t(slot) * 4, d.value) && std::isfinite(d.value);
        out.push_back(d);
    }
}

// ---- size ---------------------------------------------------------------------------------
// The four matrices that hold the size; only the ones that look like the ped's (same place, a size pair) are written.
bool sizeSet(uintptr_t ped, float want, float* old = nullptr) {
    float pm[16];
    if (!ped || !peek(ped + 0x40, pm, sizeof pm)) return false;
    uintptr_t oa = 0, ob = 0;
    rd(ped + 0x28, oa);
    rd(ped + 0x38, ob);
    const uintptr_t mats[4] = {ped + 0x40, oa > 0x10000 ? oa + 0x160 : 0, oa > 0x10000 ? oa + 0x1E0 : 0, ob > 0x10000 ? ob + 0x50 : 0};
    bool wrote = false;
    for (int k = 0; k < 4; ++k) {
        float m[16];
        if (!mats[k] || !readable(mats[k], sizeof m) || !peek(mats[k], m, sizeof m)) continue;
        const float w1 = m[7], w2 = m[11];
        if (!std::isfinite(w1) || !std::isfinite(w2) || std::fabs(w1) > 2.0f || std::fabs(w2) > 2.0f || std::fabs(w1 - w2) > 1e-5f) continue;
        if (std::fabs(m[12] - pm[12]) > 1.f || std::fabs(m[13] - pm[13]) > 1.f || std::fabs(m[14] - pm[14]) > 1.f) continue;
        if (k == 0 && old) *old = w1;
        if (std::fabs(w1 - want) < 1e-5f) continue;
        if (writeFloat(mats[k] + 0x1C, want) && writeFloat(mats[k] + 0x2C, want)) wrote = true;
    }
    return wrote;
}
float sizeNow(uintptr_t ped) {
    float m[16];
    if (!ped || !peek(ped + 0x40, m, sizeof m) || !std::isfinite(m[7]) || std::fabs(m[7]) > 2.0f || std::fabs(m[7] - m[11]) > 1e-5f) return 0.f;
    return 1.f + m[7];
}

// ============================================================================================
//  The pose hook
// ============================================================================================
constexpr uint64_t kPoseMagic = 0x3145534F504F524Bull;     // "KROPOSE1"
constexpr uint64_t kCopyMagic = 0x3259504F434F524Bull;     // "KROCOPY2"
constexpr uint64_t kPoseJobMagic = 0x33424F4A504F524Bull;  // "KROPJOB3"
struct Hook {
    uint64_t magic;
    uint64_t target;
    void* volatile cb;          // void (*)(uintptr_t first argument), or null
    volatile LONG busy;         // threads inside the callback
    uint32_t installed;
    uint8_t saved[24];
    uint64_t tramp;             // address of tramp (for the stub's indirect call)
    RUNTIME_FUNCTION rf;
    uint8_t unwind[12];
    uint8_t stub[0x60];
    uint8_t trampCode[0x40];
};
struct HookSite { const char* what; const char* env; uint64_t magic; const Sig* sig; Hook* h; };
HookSite g_sites[3] = {
    {"pose", "KEROSENE_POSE_HOOK", kPoseMagic, &kPoseRoutine, nullptr},
    {"copy job", "KEROSENE_COPY_HOOK", kCopyMagic, &kCopyRoutine, nullptr},
    {"pose job", "KEROSENE_POSEJOB_HOOK", kPoseJobMagic, &kPoseJobRoutine, nullptr},
};
enum { H_POSE, H_COPY, H_POSEJOB };

void emit(uint8_t*& p, std::initializer_list<uint8_t> b) { for (uint8_t x : b) *p++ = x; }
void rel32(uint8_t*& p, const volatile void* target) {
    const int32_t r = int32_t(reinterpret_cast<intptr_t>(const_cast<void*>(target)) - reinterpret_cast<intptr_t>(p + 4));
    memcpy(p, &r, 4);
    p += 4;
}
// The stub: push rbx; push rsi; sub rsp,28h; mov rbx,rcx; call [tramp] (the routine's first bytes, then on into it);
// mov rsi,rax; lock inc [busy]; mov rax,[cb]; if rax: mov rcx,rbx; call rax; lock dec [busy]; mov rax,rsi; return.
// rdx, r8 and r9 reach the routine untouched (it takes no stack arguments: checked in the executable).
void buildHook(Hook* h, uintptr_t target, size_t patch, uint64_t magic) {
    memset(h, 0, sizeof *h);
    h->magic = magic;
    h->target = target;
    memcpy(h->saved, reinterpret_cast<const void*>(target), patch);
    uint8_t* t = h->trampCode;
    memcpy(t, h->saved, patch);
    t += patch;
    emit(t, {0xFF, 0x25, 0, 0, 0, 0});
    const uint64_t back = target + patch;
    memcpy(t, &back, 8);
    h->tramp = reinterpret_cast<uint64_t>(h->trampCode);
    uint8_t* p = h->stub;
    emit(p, {0x53, 0x56, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCB});
    emit(p, {0xFF, 0x15});
    rel32(p, &h->tramp);
    emit(p, {0x48, 0x89, 0xC6, 0xF0, 0xFF, 0x05});
    rel32(p, &h->busy);
    emit(p, {0x48, 0x8B, 0x05});
    rel32(p, &h->cb);
    emit(p, {0x48, 0x85, 0xC0, 0x74, 0x05, 0x48, 0x89, 0xD9, 0xFF, 0xD0});
    emit(p, {0xF0, 0xFF, 0x0D});
    rel32(p, &h->busy);
    emit(p, {0x48, 0x89, 0xF0, 0x48, 0x83, 0xC4, 0x28, 0x5E, 0x5B, 0xC3});
    // unwind data (push rbx, push rsi, sub rsp 28h), so the system and RtlVirtualUnwind can walk through the stub
    const uint8_t uw[12] = {0x01, 0x06, 0x03, 0x00, 0x06, 0x42, 0x02, 0x60, 0x01, 0x30, 0x00, 0x00};
    memcpy(h->unwind, uw, sizeof uw);
    const auto base = reinterpret_cast<uintptr_t>(h);
    h->rf.BeginAddress = DWORD(reinterpret_cast<uintptr_t>(h->stub) - base);
    h->rf.EndAddress = DWORD(reinterpret_cast<uintptr_t>(p) - base);
    h->rf.UnwindData = DWORD(reinterpret_cast<uintptr_t>(h->unwind) - base);
}
// Writes n bytes over code while every other thread is held, and only if none of them is inside the first `guard`
// bytes. Nothing in the held part allocates or takes a lock. Returns the threads held, or -1/-2/-3.
int patchCode(uintptr_t target, const uint8_t* bytes, size_t n, size_t guard) {
    HANDLE th[1024];
    char held[1024] = {};
    int count = 0;
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    THREADENTRY32 te{};
    te.dwSize = sizeof te;
    if (Thread32First(snap, &te))
        do {
            if (te.th32OwnerProcessID == pid && te.th32ThreadID != me && count < 1024)
                if (HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID)) th[count++] = h;
        } while (Thread32Next(snap, &te));
    CloseHandle(snap);
    int result = 0;
    for (int i = 0; i < count; ++i) held[i] = SuspendThread(th[i]) != DWORD(-1);
    for (int i = 0; i < count && result == 0; ++i) {
        if (!held[i]) continue;
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(th[i], &c) && c.Rip >= target && c.Rip < target + guard) result = -2;
    }
    if (result == 0) {
        DWORD old = 0;
        if (VirtualProtect(reinterpret_cast<void*>(target), n, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(reinterpret_cast<void*>(target), bytes, n);
            VirtualProtect(reinterpret_cast<void*>(target), n, old, &old);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(target), n);
            result = 1;
        } else
            result = -3;
    }
    for (int i = 0; i < count; ++i) {
        if (held[i]) ResumeThread(th[i]);
        CloseHandle(th[i]);
    }
    return result == 1 ? count : result;
}
// A stub put in place by an earlier Kerosene in this game (before an Insert reload): found by its address, kept in
// the process environment.
Hook* findHook(const HookSite& s) {
    char v[40] = {};
    if (!GetEnvironmentVariableA(s.env, v, sizeof v)) return nullptr;
    const auto a = uintptr_t(_strtoui64(v, nullptr, 16));
    Hook probe{};
    if (a < 0x10000 || !readable(a, sizeof(Hook)) || !peek(a, &probe, sizeof probe) || probe.magic != s.magic || probe.target != g_base + s.sig->rva)
        return nullptr;
    return reinterpret_cast<Hook*>(a);
}
// Our jump: jmp [rip+0] to the stub, the rest nops.
void jumpBytes(const Hook* h, uint8_t* out, size_t n) {
    memset(out, 0x90, n);
    out[0] = 0xFF, out[1] = 0x25;
    out[2] = out[3] = out[4] = out[5] = 0;
    const uint64_t to = reinterpret_cast<uint64_t>(h->stub);
    memcpy(out + 6, &to, 8);
}
// "" or why not.
std::string installHook(int which) {
    HookSite& s = g_sites[which];
    if (!s.h) s.h = findHook(s);
    const uintptr_t target = g_base + s.sig->rva;
    if (s.h && s.h->installed) {
        uint8_t want[24], now[24] = {};
        jumpBytes(s.h, want, s.sig->n);
        if (peek(target, now, s.sig->n) && memcmp(now, want, s.sig->n) == 0) return "";
        return std::string("the game's ") + s.what + " routine was changed by something else";
    }
    if (!sigOk(*s.sig)) return std::string("the game's ") + s.what + " routine isn't what 1.0.2.1 has (another mod may hook it)";
    if (!s.h) {
        auto* h = static_cast<Hook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!h) return "no memory for the stub";
        buildHook(h, target, s.sig->n, s.magic);
        FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
        if (!RtlAddFunctionTable(&h->rf, 1, reinterpret_cast<DWORD64>(h))) util::log("bodyshape: %s stub: unwind data not registered (continuing)", s.what);
        char v[40];
        snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
        SetEnvironmentVariableA(s.env, v);
        s.h = h;
    }
    uint8_t jmp[24];
    jumpBytes(s.h, jmp, s.sig->n);
    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries) r = patchCode(target, jmp, s.sig->n, s.sig->n);
    if (r < 0) return r == -1 ? "could not list the game's threads" : r == -2 ? "a game thread stayed inside the routine" : "the game's code can't be changed";
    s.h->installed = 1;
    util::log("bodyshape: %s hook in place at %p (stub %p, %d threads held for the write)", s.what, reinterpret_cast<void*>(target), static_cast<void*>(s.h->stub), r);
    return "";
}
void attach(int which, void (*cb)(uintptr_t)) {
    Hook* h = g_sites[which].h;
    if (h && h->installed) InterlockedExchangePointer(&h->cb, reinterpret_cast<void*>(cb));
}
void poseCallback(uintptr_t);
void copyJobCallback(uintptr_t);
void poseJobCallback(uintptr_t);
void detachAll(bool wait) {
    void* mine[3] = {reinterpret_cast<void*>(&poseCallback), reinterpret_cast<void*>(&copyJobCallback), reinterpret_cast<void*>(&poseJobCallback)};
    for (int i = 0; i < 3; ++i) {
        HookSite& s = g_sites[i];
        if (!s.h) s.h = findHook(s);
        // Only clear h->cb if it still points to THIS DLL's callback (never wipe a newly loaded instance's hook!)
        if (s.h) InterlockedCompareExchangePointer(&s.h->cb, nullptr, mine[i]);
    }
    if (!wait) return;
    for (HookSite& s : g_sites)
        if (s.h)
            for (int i = 0; i < 2000 && s.h->busy > 0; ++i) Sleep(1);
}

// ---- the skeleton ---------------------------------------------------------------------------
// A skeleton object: +0 the pose buffer (48 bytes per slot: rotation, translation, scale; locals for n slots, then the
// root and the object-space transforms, then the bone -> slot table), +0x1D0 bones of the rig, +0x1D4 all bones,
// +0x1D8 posed slots.
struct Skel {
    uintptr_t obj = 0, buf = 0;
    int n = 0;
    uint32_t count = 0, n0 = 0;
    uintptr_t slotTab() const { return buf + size_t(2 * n + 1) * 48; }
};
uintptr_t guardedGetter(uintptr_t fn, uintptr_t ctx) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uintptr_t)>(fn)(ctx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool openSkel(uintptr_t ped, Skel& s) {
    s = {};
    uintptr_t vt = 0, fn = 0, parts = 0;
    if (!ped || !rd(ped, vt) || !inImage(vt) || !rd(vt + 0xA8, fn) || !inImage(fn)) return false;
    const uintptr_t obj = guardedGetter(fn, ped);
    int32_t n = 0;
    uint32_t p = 0;
    if (obj < 0x10000 || !rd(obj, s.buf) || !rd(obj + 0x14, p) || !rd(obj + 0x1D0, s.n0) || !rd(obj + 0x1D4, s.count) || !rd(obj + 0x1D8, n)) return false;
    (void)parts;
    if (n <= 0 || n > 2048 || s.count == 0 || s.count > 4096 || p == 0 || p > 48 || s.n0 > s.count) return false;
    s.n = n;
    if (!readable(s.buf, size_t(2 * n + 1) * 48 + size_t(s.count) * 4)) return false;
    s.obj = obj;
    return true;
}
int boneIndex(uintptr_t skel, const char* name) {
    int ix = -1;
    const uint32_t id = util::joaat(name);
    __try {
        if (!reinterpret_cast<bool (*)(uintptr_t, uint32_t, int*)>(g_base + kBoneIndex)(skel, id, &ix)) ix = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ix = -1;
    }
    return ix;
}
int slotOf(const Skel& s, int bone) {
    int16_t slot = -1;
    if (bone < 0 || bone >= int(s.count) || !rd(s.slotTab() + size_t(bone) * 2, slot) || slot < 0 || slot >= s.n) return -1;
    return slot;
}
int parentOf(const Skel& s, int bone) {
    int16_t parent = -1;
    if (bone < 0) return -1;
    if (bone < int(s.n0)) {
        uintptr_t sd = 0, par0 = 0;
        if (rd(s.obj + 0x18, sd) && sd > 0x10000 && rd(sd + 0x40, par0) && par0 > 0x10000) rd(par0 + size_t(bone) * 2, parent);
    } else {
        uintptr_t par1 = 0;
        if (rd(s.obj + 0x198, par1) && par1 > 0x10000) rd(par1 + size_t(bone - s.n0) * 2, parent);
    }
    return parent;
}
struct alignas(16) V4 { float x = 0, y = 0, z = 0, w = 0; };
bool worldPos(uintptr_t skel, int bone, float* o) {
    V4 v;
    if (bone < 0) return false;
    __try {
        reinterpret_cast<void (*)(uintptr_t, V4*, int)>(g_base + kWorldPos)(skel, &v, bone);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!std::isfinite(v.x + v.y + v.z)) return false;
    o[0] = v.x, o[1] = v.y, o[2] = v.z;
    return true;
}
bool worldRot(uintptr_t skel, int bone, float* q) {
    V4 v;
    if (bone < 0) return false;
    __try {
        reinterpret_cast<void (*)(uintptr_t, V4*, int)>(g_base + kWorldRot)(skel, &v, bone);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!std::isfinite(v.x + v.y + v.z + v.w)) return false;
    q[0] = v.x, q[1] = v.y, q[2] = v.z, q[3] = v.w;
    return true;
}
inline void qrot(const float* q, const float* v, float* o) {
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    const float x = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    const float y = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    const float z = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
    o[0] = x, o[1] = y, o[2] = z;
}
inline void qmul(const float* a, const float* b, float* o) {
    const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x, o[1] = y, o[2] = z, o[3] = w;
}
inline float vlen(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
inline void arc(const float* a, const float* b, float* q) {  // the shortest turn taking direction a to direction b
    const float la = vlen(a), lb = vlen(b);
    q[0] = q[1] = q[2] = 0, q[3] = 1;
    if (la < 1e-5f || lb < 1e-5f) return;
    const float ua[3] = {a[0] / la, a[1] / la, a[2] / la}, ub[3] = {b[0] / lb, b[1] / lb, b[2] / lb};
    const float d = ua[0] * ub[0] + ua[1] * ub[1] + ua[2] * ub[2];
    if (d < -0.999f) return;
    const float c[4] = {ua[1] * ub[2] - ua[2] * ub[1], ua[2] * ub[0] - ua[0] * ub[2], ua[0] * ub[1] - ua[1] * ub[0], 1 + d};
    const float n = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
    if (n < 1e-6f) return;
    for (int i = 0; i < 4; ++i) q[i] = c[i] / n;
}
using UpdateFn = void (*)(uintptr_t);

// Sets are bound on the UI fiber and read by whichever game thread poses the skeleton. Three of each rotate and a set
// is rebound at most every 100 ms, so a set a pose thread still reads is never the one being filled.
template <class T> struct Ring {
    T sets[3];
    std::atomic<T*> live{nullptr};
    int next = 0;
    double boundAt = -1;
    T* fresh() { T* s = &sets[next]; next = (next + 1) % 3; *s = T{}; return s; }
};

// ---- face shape -----------------------------------------------------------------------------
struct FaceEnt { int slot = -1, bone = -1; float t[3] = {0, 0, 0}, s[3] = {1, 1, 1}, lt[3] = {}, bt[3] = {}, ls[3] = {}, bs[3] = {1, 1, 1}; bool seen = false; };
struct FaceSet { uintptr_t skel = 0; int n = 0, slots = 0; FaceEnt e[40]; };
Ring<FaceSet> g_face;
void facePose(uintptr_t skel) {
    FaceSet* S = g_face.live.load(std::memory_order_acquire);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    for (int i = 0; i < S->n; ++i) {
        FaceEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];  // the game's own value
        if (!e.seen || d[8] != e.ls[0] || d[9] != e.ls[1] || d[10] != e.ls[2]) e.bs[0] = d[8], e.bs[1] = d[9], e.bs[2] = d[10];
        const float nt[3] = {e.bt[0] + e.t[0], e.bt[1] + e.t[1], e.bt[2] + e.t[2]};
        const float ns[3] = {e.bs[0] * e.s[0], e.bs[1] * e.s[1], e.bs[2] * e.s[2]};
        if (!std::isfinite(nt[0] + nt[1] + nt[2] + ns[0] + ns[1] + ns[2])) continue;
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        d[8] = ns[0], d[9] = ns[1], d[10] = ns[2];
        memcpy(e.lt, nt, 12), memcpy(e.ls, ns, 12);
        e.seen = true;
    }
    reinterpret_cast<UpdateFn>(g_base + kSkelUpdate)(skel);
}
// (Re)binds the face offsets to the target's skeleton; false when none could be bound.
bool faceBind(uintptr_t ped, const Shape& sh) {
    if (!anyFace(sh)) { g_face.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    auto idx = [&](const char* nm) { return boneIndex(s.obj, nm); };
    float el[3], er[3], hd[3], nk[3];
    if (!worldPos(s.obj, idx("fb_l_eyeball"), el) || !worldPos(s.obj, idx("fb_r_eyeball"), er) || !worldPos(s.obj, idx("skel_head"), hd) ||
        !worldPos(s.obj, idx("skel_neck1"), nk))
        return false;
    auto norm = [](float* v) {
        const float l = vlen(v);
        if (!(l > 1e-6f)) return false;
        v[0] /= l, v[1] /= l, v[2] /= l;
        return true;
    };
    // the head's own directions in the world right now: side (to the left), up, forward
    float side[3] = {el[0] - er[0], el[1] - er[1], el[2] - er[2]}, up[3] = {hd[0] - nk[0], hd[1] - nk[1], hd[2] - nk[2]};
    if (!norm(side)) return false;
    const float du = up[0] * side[0] + up[1] * side[1] + up[2] * side[2];
    for (int i = 0; i < 3; ++i) up[i] -= side[i] * du;
    if (!norm(up)) return false;
    float fwd[3] = {side[1] * up[2] - side[2] * up[1], side[2] * up[0] - side[0] * up[2], side[0] * up[1] - side[1] * up[0]};
    const float em[3] = {(el[0] + er[0]) / 2 - hd[0], (el[1] + er[1]) / 2 - hd[1], (el[2] + er[2]) / 2 - hd[2]};
    if (fwd[0] * em[0] + fwd[1] * em[1] + fwd[2] * em[2] < 0) fwd[0] = -fwd[0], fwd[1] = -fwd[1], fwd[2] = -fwd[2];
    const float* dir[3] = {side, up, fwd};
    FaceSet* live = g_face.live.load();
    FaceSet* S = g_face.fresh();
    S->skel = s.obj, S->slots = s.n;
    auto entry = [&](const char* bone) -> FaceEnt* {
        const int b = idx(bone), slot = slotOf(s, b);
        if (slot < 0) return nullptr;
        for (int i = 0; i < S->n; ++i)
            if (S->e[i].slot == slot) return &S->e[i];
        if (S->n >= 40) return nullptr;
        FaceEnt& e = S->e[S->n++];
        e.slot = slot, e.bone = b;
        if (live && live->skel == S->skel)  // what is known of the game's own values carries over
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot && live->e[i].seen) {
                    memcpy(e.lt, live->e[i].lt, 12), memcpy(e.bt, live->e[i].bt, 12), memcpy(e.ls, live->e[i].ls, 12), memcpy(e.bs, live->e[i].bs, 12);
                    e.seen = true;
                }
        return &e;
    };
    for (int c = 0; c < NF; ++c) {
        const float v = std::min(kFace[c].hi, std::max(kFace[c].lo, faceValue(c, sh.face[c])));
        for (int k = 0; k < 2; ++k) {
            if (!kFace[c].bone[k]) continue;
            FaceEnt* e = entry(kFace[c].bone[k]);
            if (!e || v == 0) continue;
            const int kind = kFace[c].kind;
            if (kind == F_ALL) {
                for (float& x : e->s) x *= 1.f + v;
            } else if (kind <= F_FWD) {  // scale along the bone axis closest to the head's side / up / forward
                float q[4];
                if (!worldRot(s.obj, e->bone, q)) continue;
                int best = 0;
                float bd = -1;
                for (int a = 0; a < 3; ++a) {
                    const float ax[3] = {a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f};
                    float w[3];
                    qrot(q, ax, w);
                    const float d = std::fabs(w[0] * dir[kind][0] + w[1] * dir[kind][1] + w[2] * dir[kind][2]);
                    if (d > bd) bd = d, best = a;
                }
                e->s[best] *= 1.f + v;
            } else {  // move: the head's direction, turned into the parent bone's space
                float q[4];
                if (!worldRot(s.obj, parentOf(s, e->bone), q)) continue;
                const float* want = dir[kind == F_MBACK ? 2 : kind - F_MSIDE];
                const float sg = (kind == F_MSIDE && k == 1) || kind == F_MBACK ? -1.f : 1.f;
                const float wv[3] = {want[0] * v * sg, want[1] * v * sg, want[2] * v * sg};
                const float qc[4] = {-q[0], -q[1], -q[2], q[3]};
                float lv[3];
                qrot(qc, wv, lv);
                if (!std::isfinite(lv[0] + lv[1] + lv[2])) continue;
                for (int i = 0; i < 3; ++i) e->t[i] += lv[i];
            }
        }
    }
    g_face.live.store(S, std::memory_order_release);
    return true;
}

// ---- bounce -----------------------------------------------------------------------------------
struct BounceEnt { int slot = -1, pslot = -1, grp = 0, side = 0; float bt[3] = {}, lt[3] = {}, x[3] = {}, v[3] = {}; bool seen = false, init = false; };
struct BounceSet { uintptr_t skel = 0; int n = 0, slots = 0; float amt[2] = {}, k = 0, c = 0; int64_t last = 0; BounceEnt e[4]; };
Ring<BounceSet> g_bounce;
constexpr float kBounceMax = 0.10f;  // metres a bone may leave its place
// This pass's swing per spring (left / right breast, left / right butt), in object space: the clothes over them get the
// same push. Written by the bounce and read by the fit in the same pass, on the thread posing the player's skeleton.
// (Plain globals, not thread_local: larp redirects the game's thread-local storage.)
float g_swing[4][3];
std::atomic<uintptr_t> g_swingSkel{0};
void bouncePose(uintptr_t skel) {
    BounceSet* S = g_bounce.live.load(std::memory_order_acquire);
    if (g_swingSkel.load(std::memory_order_relaxed) == skel) g_swingSkel.store(0, std::memory_order_relaxed);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    static double qpf = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (qpf == 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        qpf = double(f.QuadPart);
    }
    double dt = S->last ? double(now.QuadPart - S->last) / qpf : 0;
    const bool fresh = dt <= 0 || dt > 0.25;    // first pass, or the game stood still (pause, loading): from rest
    const bool again = !fresh && dt < 0.002;    // a second pass in the same frame: no time passes
    if (!again) S->last = now.QuadPart;
    dt = again ? 0 : std::min(dt, 1.0 / 30);
    const auto upd = reinterpret_cast<UpdateFn>(g_base + kSkelUpdate);
    upd(skel);  // this pose's object-space transforms (the parents' places are read from them)
    bool wrote = false;
    memset(g_swing, 0, sizeof g_swing);
    for (int i = 0; i < S->n; ++i) {
        BounceEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n || e.pslot < 0 || e.pslot >= n) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + e.pslot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];
        const float sv[3] = {e.bt[0] * P[8], e.bt[1] * P[9], e.bt[2] * P[10]};
        float r[3];
        qrot(P, sv, r);
        const float pt[3] = {P[4] + r[0], P[5] + r[1], P[6] + r[2]};  // where the animation puts it
        if (!std::isfinite(pt[0] + pt[1] + pt[2])) continue;
        const float dx = e.x[0] - pt[0], dy = e.x[1] - pt[1], dz = e.x[2] - pt[2];
        if (fresh || !e.init || dx * dx + dy * dy + dz * dz > 0.09f) {
            memcpy(e.x, pt, 12);
            e.v[0] = e.v[1] = e.v[2] = 0;
            e.init = true;
        }
        const int steps = again ? 0 : std::max(1, int(std::ceil(dt * 240.0)));
        const float h = steps ? float(dt / steps) : 0.f;
        for (int st = 0; st < steps; ++st)
            for (int a = 0; a < 3; ++a) {
                e.v[a] += (-S->k * (e.x[a] - pt[a]) - S->c * e.v[a]) * h;
                e.x[a] += e.v[a] * h;
            }
        float off[3] = {(e.x[0] - pt[0]) * S->amt[e.grp], (e.x[1] - pt[1]) * S->amt[e.grp], (e.x[2] - pt[2]) * S->amt[e.grp]};
        float len = vlen(off);
        if (!std::isfinite(len)) { e.init = false; continue; }
        if (len > kBounceMax) for (float& o : off) o *= kBounceMax / len;
        memcpy(g_swing[(e.grp * 2 + e.side) & 3], off, 12);
        const float qc[4] = {-P[0], -P[1], -P[2], P[3]};
        float lo[3];
        qrot(qc, off, lo);
        for (int a = 0; a < 3; ++a) lo[a] = std::fabs(P[8 + a]) > 1e-3f ? lo[a] / P[8 + a] : 0.f;
        const float nt[3] = {e.bt[0] + lo[0], e.bt[1] + lo[1], e.bt[2] + lo[2]};
        if (!std::isfinite(nt[0] + nt[1] + nt[2])) continue;
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        memcpy(e.lt, nt, 12);
        e.seen = true;
        wrote = true;
    }
    g_swingSkel.store(skel, std::memory_order_relaxed);
    if (wrote) upd(skel);
}
bool bounceBind(uintptr_t ped, const Shape& sh) {
    if (!anyBounce(sh)) { g_bounce.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    BounceSet* live = g_bounce.live.load();
    BounceSet* S = g_bounce.fresh();
    S->skel = s.obj, S->slots = s.n;
    S->amt[0] = std::min(2.f, std::max(0.f, sh.bounce[0] / 100.f)), S->amt[1] = std::min(2.f, std::max(0.f, sh.bounce[1] / 100.f));
    const float hz = 6.0f - 3.5f * std::min(1.f, std::max(0.f, sh.bounce[2] / 100.f));      // softer: slower
    const float zeta = 0.45f - 0.37f * std::min(1.f, std::max(0.f, sh.bounce[3] / 100.f));  // settling: swings on
    const float w = 6.2831853f * hz;
    S->k = w * w, S->c = 2.f * zeta * w;
    for (int g = 0; g < 2; ++g)
        for (int k = 0; k < 2 && S->amt[g] > 0; ++k) {
            const int b = boneIndex(s.obj, kBounceBone[g][k]);
            const int sl = slotOf(s, b), ps = b >= 0 ? slotOf(s, parentOf(s, b)) : -1;
            if (sl < 0 || ps < 0) continue;
            BounceEnt& e = S->e[S->n++];
            e.slot = sl, e.pslot = ps, e.grp = g, e.side = k;
            if (live && live->skel == S->skel)  // the swing carries over
                for (int i = 0; i < live->n; ++i)
                    if (live->e[i].slot == sl) e = live->e[i], e.grp = g, e.side = k, e.pslot = ps;
        }
    g_bounce.live.store(S, std::memory_order_release);
    return true;
}

// ---- clothes fit ------------------------------------------------------------------------------
constexpr int kMaxFitEnt = 512;
// layer: 0 = inner upper (gm_u01_* / bra), 1 = outer upper (gm_u02_* / overshirts), 2 = lower (gm_l*)
struct FitEnt { int slot = -1, grp = 0, pslot = -1, follow = -1; float fw = 0, bt[3] = {}, lt[3] = {}, layerOff = 0.f; uint8_t layer = 0; bool seen = false; };
struct FitSet { uintptr_t skel = 0; int n = 0, slots = 0; float off[2][NFIT] = {}, damp[2][NFIT] = {}; FitEnt e[kMaxFitEnt]; };
Ring<FitSet> g_fit;
// Which bounce spring a garment bone lies over (0/1 breasts, 2/3 butt; -1 none), and how much of its swing it takes.
int followOf(const char* name, float& w) {
    const std::string s = name;
    auto has = [&](const char* k) { return s.find(k) != std::string::npos; };
    w = 1.f;
    if (has("gm_bra_l_")) return 0;
    if (has("gm_bra_r_")) return 1;
    if (has("thighbutt")) return has("_l_thighbutt") ? 2 : 3;
    w = 0.6f;
    if (has("spine4_lf") || has("spine5_lf")) return 0;
    if (has("spine4_rf") || has("spine5_rf")) return 1;
    if (has("pelvis_lb") || has("gm_u01_l_thigh01_cb") || has("gm_l01_l_thigh01_cb")) return 2;
    if (has("pelvis_rb") || has("gm_u01_r_thigh01_cb") || has("gm_l01_r_thigh01_cb")) return 3;
    return -1;
}
void fitPose(uintptr_t skel) {
    FitSet* S = g_fit.live.load(std::memory_order_acquire);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    const bool swing = g_swingSkel.load(std::memory_order_relaxed) == skel;  // g_swing is of this pass
    bool wrote = false;
    for (int i = 0; i < S->n; ++i) {
        FitEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n) continue;
        float scY = 1.f, scZ = 1.f;
        float jl[3] = {0, 0, 0};  // the swing of the body under this bone, in its parent's space
        if (e.pslot >= 0 && e.pslot < n) {
            const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + e.pslot) * 48);
            if (std::isfinite(P[9]) && P[9] > 0.35f && P[9] < 4.f) scY = P[9];
            if (std::isfinite(P[10]) && P[10] > 0.35f && P[10] < 4.f) scZ = P[10];
            if (swing && e.follow >= 0) {
                const float qc[4] = {-P[0], -P[1], -P[2], P[3]};
                const float wo[3] = {g_swing[e.follow][0] * e.fw, g_swing[e.follow][1] * e.fw, g_swing[e.follow][2] * e.fw};
                qrot(qc, wo, jl);
                for (int a = 0; a < 3; ++a) jl[a] = std::fabs(P[8 + a]) > 1e-3f ? jl[a] / P[8 + a] : 0.f;
                if (!std::isfinite(jl[0] + jl[1] + jl[2])) jl[0] = jl[1] = jl[2] = 0;
            }
        }
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];
        if (e.grp >= kFitAxial) {  // longer along its own line; the arm length is shared by upper arm and forearm
            const float al = vlen(e.bt);
            const float ao = std::max(0.f, S->off[0][e.grp]) * (e.grp == 7 ? 0.5f : 1.f);
            if (!std::isfinite(al) || al < 0.01f) continue;
            const float k = 1.f + ao / al;
            const float at[3] = {e.bt[0] * k, e.bt[1] * k, e.bt[2] * k};
            d[4] = at[0], d[5] = at[1], d[6] = at[2];
            memcpy(e.lt, at, 12);
            e.seen = wrote = true;
            continue;
        }
        // Compensate world clearance for live parent scale (stancePose runs first) so cm means true world cm
        const float by = e.bt[1] * scY, bz = e.bt[2] * scZ;
        const float len = std::sqrt(by * by + bz * bz);
        if (!std::isfinite(len)) continue;
        const int li = (e.layer == 2) ? 1 : 0;
        const float ul = len < 0.01f ? 1.f : len;
        float o = len < 0.01f ? 0.f : S->off[li][e.grp];
        const float thr = (e.layer == 2) ? 0.24f : 0.26f;
        if (S->damp[li][e.grp] > 0.f && len > thr) o -= (len - thr) * S->damp[li][e.grp];
        // Pull back of inner upper layer gently onto back without ever pulling outer overshirts (layer == 1) inward
        if (e.layer == 0 && (e.grp == 1 || e.grp == 2) && len >= 0.01f && e.bt[1] < 0.f) {
            const float backT = std::min(1.f, -by / ul);
            o *= (1.f - 0.85f * backT);
            if (len > 0.22f) o -= (len - 0.22f) * 0.35f * backT;
        }
        // Apply layer separation AFTER clamping/damping so outer garments stay outside inner garments all around
        if (len >= 0.01f) o += e.layerOff;
        if (o < -len * 0.8f) o = -len * 0.8f;  // never through the bone
        const float nt[3] = {e.bt[0] + jl[0],
                             e.bt[1] + (by / ul) * o / scY + jl[1],
                             e.bt[2] + (bz / ul) * o / scZ + jl[2]};
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        memcpy(e.lt, nt, 12);
        e.seen = wrote = true;
    }
    if (wrote) reinterpret_cast<UpdateFn>(g_base + kSkelUpdate)(skel);
}
bool fitBind(uintptr_t ped, const Shape& sh) {
    if (!anyFit(sh) && !anyBounce(sh)) { g_fit.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    FitSet* live = g_fit.live.load();
    FitSet* S = g_fit.fresh();
    S->skel = s.obj, S->slots = s.n;
    for (int li = 0; li < 2; ++li) {
        for (int c = 0; c < NFIT; ++c) {
            const float extra = c < 6 ? autoFitCm(sh, c, li == 1) : 0.f;  // clavicles widen via spine scale; keep upper arms seated in sockets
            S->off[li][c] = std::min(kFitHi, std::max(kFit[c].lo, sh.fit[c] + extra)) * 0.01f;
            S->damp[li][c] = c < 6 ? autoFitDamp(sh, c, li == 1) : 0.f;
        }
    }
    const float effOv = std::max(fatOverflow(sh), volOverflow(sh));
    const float outerExtra = sh.autoFit ? (0.012f + 0.018f * effOv) : 0.f;  // +1.2..+3.0 cm true world clearance over inner layer
    std::vector<uint8_t> seenSlot(size_t(s.n), 0);
    for (const FitBone& b : kFitBones) {
        if (S->n >= kMaxFitEnt) break;
        const int bi = boneIndex(s.obj, b.name), slot = slotOf(s, bi);
        if (slot < 0) continue;
        // Mark ALL known bones (especially gm_l* lower garments) BEFORE skipping 0-offset entries so shorts never fall through to outer upper loop
        seenSlot[slot] = 1;
        const int li = (b.layer == 2) ? 1 : 0;
        float fw = 0;
        int follow = followOf(b.name, fw);
        if (follow >= 0 && sh.bounce[follow / 2] <= 0) follow = -1;
        const bool wantLayerSep = (b.layer == 1 && (b.grp == 0 || b.grp == 1 || b.grp == 2 || b.grp == 4) && outerExtra > 0.f);
        if (S->off[li][b.grp] == 0 && S->damp[li][b.grp] == 0 && follow < 0 && !wantLayerSep) continue;
        const int pslot = slotOf(s, parentOf(s, bi));
        if (follow >= 0 && pslot < 0) follow = -1;
        FitEnt& e = S->e[S->n++];
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot) e = live->e[i];
        const bool isNeckOrTrap = strstr(b.name, "neck1") != nullptr || strstr(b.name, "trap") != nullptr;
        e.slot = slot, e.grp = b.grp, e.pslot = pslot, e.follow = follow, e.fw = fw, e.layer = b.layer;
        if (isNeckOrTrap) e.layerOff = -S->off[li][b.grp] * 0.85f;
        else e.layerOff = (b.layer == 1 && (b.grp == 0 || b.grp == 1 || b.grp == 2 || b.grp == 4)) ? outerExtra : 0.f;
    }

    // Fallback for attached secondary-part garment bones not listed in kFitBones[]
    auto idx = [&](const char* nm) { return boneIndex(s.obj, nm); };
    const int bPel = idx("skel_pelvis"), bBmPel = idx("bm_pelvis"), bStomLo = idx("bm_stomach_low"),
              bLButt = idx("bm_l_butt"), bRButt = idx("bm_r_butt"),
              bSp0 = idx("skel_spine0"), bSp1 = idx("skel_spine1"), bSp2 = idx("skel_spine2"),
              bBmSp0 = idx("bm_spine0"), bBmSp1 = idx("bm_spine1"), bBmSp2 = idx("bm_spine2"),
              bBmRSp0 = idx("bm_rearspine0"), bBmRSp1 = idx("bm_rearspine1"), bBmRSp2 = idx("bm_rearspine2"),
              bBmLRSp0 = idx("bm_l_rearspine0"), bBmRRSp0 = idx("bm_r_rearspine0"), bStom = idx("bm_stomach"),
              bSp3 = idx("skel_spine3"), bSp4 = idx("skel_spine4"), bSp5 = idx("skel_spine5"), bSp6 = idx("skel_spine6"),
              bBmSp3 = idx("bm_spine3"), bBmSp4 = idx("bm_spine4"), bBmSp5 = idx("bm_spine5"),
              bBmRSp3 = idx("bm_rearspine3"), bBmRSp4 = idx("bm_rearspine4"), bBmRSp5 = idx("bm_rearspine5"),
              bRibLo = idx("mh_riblo"), bRibMid = idx("mh_ribmid"), bRibUp = idx("mh_ribupper"), bStern = idx("mh_sternum"),
              bLPec = idx("bm_l_pectoralis"), bRPec = idx("bm_r_pectoralis"),
              bLPecLo = idx("bm_l_pectoralislo"), bRPecLo = idx("bm_r_pectoralislo"),
              bLT = idx("skel_l_thigh"), bRT = idx("skel_r_thigh"),
              bLTh1 = idx("rb_l_thigh01"), bLTh2 = idx("rb_l_thigh02"), bLTh3 = idx("rb_l_thigh03"),
              bRTh1 = idx("rb_r_thigh01"), bRTh2 = idx("rb_r_thigh02"), bRTh3 = idx("rb_r_thigh03"),
              bLHip = idx("rb_l_hip"), bRHip = idx("rb_r_hip"),
              bLA = idx("skel_l_upperarm"), bRA = idx("skel_r_upperarm"),
              bLC = idx("skel_l_clavicle"), bRC = idx("skel_r_clavicle"),
              bLSc = idx("skel_l_scapula"), bRSc = idx("skel_r_scapula"),
              bLFa = idx("skel_l_forearm"), bRFa = idx("skel_r_forearm"),
              bLSh1 = idx("rb_l_shoulder01"), bLSh2 = idx("rb_l_shoulder02"), bLSh3 = idx("rb_l_shoulder03"),
              bRSh1 = idx("rb_r_shoulder01"), bRSh2 = idx("rb_r_shoulder02"), bRSh3 = idx("rb_r_shoulder03"),
              bLDel = idx("bm_l_deltoid"), bRDel = idx("bm_r_deltoid"),
              bLUA = idx("bm_l_upperarm"), bRUA = idx("bm_r_upperarm"),
              bLUALo = idx("bm_l_upperarmlo"), bRUALo = idx("bm_r_upperarmlo"),
              bLClv = idx("bm_l_clavicle"), bRClv = idx("bm_r_clavicle");
    auto isIn = [](int v, std::initializer_list<int> xs) {
        if (v < 0) return false;
        for (int x : xs) if (v == x) return true;
        return false;
    };
    int dynAdded = 0;
    for (int b = int(s.n0); b < int(s.count) && S->n < kMaxFitEnt; ++b) {
        const int slot = slotOf(s, b);
        if (slot < 0 || seenSlot[slot]) continue;
        // Walk up parent chain to locate base skeleton ancestor (and detect multi-hop garment chains)
        int cur = b, hop1 = -1, hops = 0;
        for (int step = 0; step < 12; ++step) {
            const int p = parentOf(s, cur);
            if (p < 0) break;
            if (step == 0) hop1 = p;
            ++hops;
            if (p < int(s.n0)) { cur = p; break; }
            cur = p;
        }
        if (cur >= int(s.n0) || hops == 0) continue;
        if (hops > 1) {
            // Avoid double-shifting multi-hop garment chains unless the intermediate pivot sits near origin
            const int h1sl = slotOf(s, hop1);
            if (h1sl < 0) continue;
            const float* hd = reinterpret_cast<const float*>(s.buf + size_t(h1sl) * 48);
            const float hlen = std::sqrt(hd[5] * hd[5] + hd[6] * hd[6]);
            if (hlen >= 0.01f) continue;
        }
        int grp = -1;
        uint8_t layer = 1;
        if (isIn(cur, {bPel, bBmPel, bStomLo, bLButt, bRButt})) { grp = 2; layer = 1; }
        else if (isIn(cur, {bSp0, bSp1, bSp2, bBmSp0, bBmSp1, bBmSp2, bBmRSp0, bBmRSp1, bBmRSp2, bBmLRSp0, bBmRRSp0, bStom})) { grp = 1; layer = 1; }
        else if (isIn(cur, {bSp3, bSp4, bSp5, bSp6, bBmSp3, bBmSp4, bBmSp5, bBmRSp3, bBmRSp4, bBmRSp5, bRibLo, bRibMid, bRibUp, bStern, bLPec, bRPec, bLPecLo, bRPecLo})) { grp = 0; layer = 1; }
        else if (isIn(cur, {bLT, bRT, bLTh1, bLTh2, bLTh3, bRTh1, bRTh2, bRTh3, bLHip, bRHip})) { grp = 3; layer = 2; }
        else if (isIn(cur, {bLA, bRA, bLC, bRC, bLSc, bRSc, bLFa, bRFa, bLSh1, bLSh2, bLSh3, bRSh1, bRSh2, bRSh3, bLDel, bRDel, bLUA, bRUA, bLUALo, bRUALo, bLClv, bRClv})) { grp = 4; layer = 1; }
        if (grp < 0) continue;
        const int li = (layer == 2) ? 1 : 0;
        const bool wantSep = (layer == 1 && (grp == 0 || grp == 1 || grp == 2 || grp == 4) && outerExtra > 0.f);
        if (S->off[li][grp] == 0 && S->damp[li][grp] == 0 && !wantSep) continue;
        seenSlot[slot] = 1;
        FitEnt& e = S->e[S->n++];
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot) e = live->e[i];
        e.slot = slot, e.grp = grp, e.pslot = slotOf(s, hop1), e.follow = -1, e.fw = 0, e.layer = layer;
        e.layerOff = (layer == 1 && (grp == 0 || grp == 1 || grp == 2 || grp == 4)) ? outerExtra : 0.f;
        ++dynAdded;
    }
    static int lastDyn = -1;
    if (dynAdded != lastDyn) {
        lastDyn = dynAdded;
        util::log("bodyshape: fit bound %d named + %d attached garment bones (n0=%u count=%u)", S->n - dynAdded, dynAdded, s.n0, s.count);
    }
    g_fit.live.store(S, std::memory_order_release);
    return true;
}

// ---- body volume scale & sculptural posterior/stomach offsets -----------------------------------
struct VolEnt { int slot = -1; float s[3] = {1.f, 1.f, 1.f}, ls[3] = {}, bs[3] = {1.f, 1.f, 1.f}; bool seen = false; };
struct SculptEnt { int slot = -1; float t[3] = {}, bt[3] = {}, lt[3] = {}; bool seen = false; };
struct StanceSet {
    uintptr_t skel = 0;
    int n = 0, nsc = 0, slots = 0;
    VolEnt e[20];
    SculptEnt sc[14];
    int arm[2] = {-1, -1}, fore[2] = {-1, -1};
    float armRad = 0.f;
    float armBq[2][4] = {}, armLq[2][4] = {};
    bool armQSeen[2] = {};
};
Ring<StanceSet> g_stance;
void stancePose(uintptr_t skel) {
    StanceSet* S = g_stance.live.load(std::memory_order_acquire);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    const auto L = [&](int sl) { return reinterpret_cast<float*>(buf + size_t(sl) * 48); };
    const auto G = [&](int sl) { return reinterpret_cast<const float*>(buf + size_t(n + 1 + sl) * 48); };
    const auto upd = reinterpret_cast<UpdateFn>(g_base + kSkelUpdate);
    bool wrote = false;
    for (int i = 0; i < S->n; ++i) {
        VolEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n) continue;
        float* d = L(e.slot);
        if (!e.seen || d[8] != e.ls[0] || d[9] != e.ls[1] || d[10] != e.ls[2]) e.bs[0] = d[8], e.bs[1] = d[9], e.bs[2] = d[10];
        const float ns[3] = {e.bs[0] * e.s[0], e.bs[1] * e.s[1], e.bs[2] * e.s[2]};
        if (!std::isfinite(ns[0] + ns[1] + ns[2])) continue;
        d[8] = ns[0], d[9] = ns[1], d[10] = ns[2];
        memcpy(e.ls, ns, 12);
        e.seen = wrote = true;
    }
    for (int i = 0; i < S->nsc; ++i) {
        SculptEnt& c = S->sc[i];
        if (c.slot < 0 || c.slot >= n) continue;
        float* d = L(c.slot);
        if (!c.seen || d[4] != c.lt[0] || d[5] != c.lt[1] || d[6] != c.lt[2]) c.bt[0] = d[4], c.bt[1] = d[5], c.bt[2] = d[6];
        const float nt[3] = {c.bt[0] + c.t[0], c.bt[1] + c.t[1], c.bt[2] + c.t[2]};
        if (!std::isfinite(nt[0] + nt[1] + nt[2])) continue;
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        memcpy(c.lt, nt, 12);
        c.seen = wrote = true;
    }
    if (S->armRad <= 1e-4f) {
        if (wrote) upd(skel);
        return;
    }
    for (int k = 0; k < 2; ++k) {
        if (S->arm[k] < 0 || S->arm[k] >= n) continue;
        float* la = L(S->arm[k]);
        if (S->armQSeen[k] && la[0] == S->armLq[k][0] && la[1] == S->armLq[k][1] && la[2] == S->armLq[k][2] && la[3] == S->armLq[k][3])
            memcpy(la, S->armBq[k], 16);
    }
    upd(skel);  // fresh object-space transforms with current volume scales + base arm rotations
    for (int k = 0; k < 2; ++k)
        if (S->arm[k] < 0 || S->arm[k] >= n || S->fore[k] < 0 || S->fore[k] >= n) return;
    const float* Pl = G(S->arm[0]) + 4;
    const float* Pr = G(S->arm[1]) + 4;
    float lat[3] = {Pl[0] - Pr[0], Pl[1] - Pr[1], 0.f};
    const float ll = vlen(lat);
    if (!std::isfinite(ll) || ll < 0.05f) return;
    lat[0] /= ll, lat[1] /= ll;
    bool wroteQ = false;
    for (int k = 0; k < 2; ++k) {
        float* la = L(S->arm[k]);
        memcpy(S->armBq[k], la, 16);
        const float* P = G(S->arm[k]) + 4;
        const float* F = G(S->fore[k]) + 4;
        const float a[3] = {F[0] - P[0], F[1] - P[1], F[2] - P[2]};
        const float al = vlen(a);
        if (!std::isfinite(al) || al < 0.05f) continue;
        const float au[3] = {a[0] / al, a[1] / al, a[2] / al};
        // Full outward angle when arms hang down; smoothly fades to 0 when raising arms to aim/drive
        const float down = std::min(1.f, std::max(0.f, -au[2]));
        const float ang = S->armRad * down;
        if (ang <= 1e-4f) continue;
        const float sgn = k == 0 ? 1.f : -1.f;
        const float sd = std::sin(ang) * sgn;
        const float tgt[3] = {au[0] + lat[0] * sd, au[1] + lat[1] * sd, au[2]};
        float r[4], Qw[4], lqc[4], qp[4], inv[4], nQw[4], nQl[4];
        arc(au, tgt, r);
        memcpy(Qw, G(S->arm[k]), 16);
        lqc[0] = -la[0], lqc[1] = -la[1], lqc[2] = -la[2], lqc[3] = la[3];
        qmul(Qw, lqc, qp);
        inv[0] = -qp[0], inv[1] = -qp[1], inv[2] = -qp[2], inv[3] = qp[3];
        qmul(r, Qw, nQw);
        qmul(inv, nQw, nQl);
        if (!std::isfinite(nQl[0] + nQl[1] + nQl[2] + nQl[3])) continue;
        memcpy(la, nQl, 16);
        memcpy(S->armLq[k], nQl, 16);
        S->armQSeen[k] = wroteQ = true;
    }
    if (wroteQ) upd(skel);
}
bool stanceBind(uintptr_t ped, const Shape& sh) {
    if (!anyStance(sh)) { g_stance.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    auto idx = [&](const char* nm) { return boneIndex(s.obj, nm); };
    float al[3], ar[3], hd[3], pv[3];
    if (!worldPos(s.obj, idx("skel_l_upperarm"), al) || !worldPos(s.obj, idx("skel_r_upperarm"), ar) ||
        !worldPos(s.obj, idx("skel_head"), hd) || !worldPos(s.obj, idx("skel_pelvis"), pv))
        return false;
    auto norm = [](float* v) {
        const float l = vlen(v);
        if (!(l > 1e-6f)) return false;
        v[0] /= l, v[1] /= l, v[2] /= l;
        return true;
    };
    float side[3] = {al[0] - ar[0], al[1] - ar[1], al[2] - ar[2]};
    float up[3] = {hd[0] - pv[0], hd[1] - pv[1], hd[2] - pv[2]};
    if (!norm(side)) return false;
    const float du = up[0] * side[0] + up[1] * side[1] + up[2] * side[2];
    for (int i = 0; i < 3; ++i) up[i] -= side[i] * du;
    if (!norm(up)) return false;
    float fwd[3] = {side[1] * up[2] - side[2] * up[1], side[2] * up[0] - side[0] * up[2], side[0] * up[1] - side[1] * up[0]};
    if (!norm(fwd)) return false;
    const float* dir[3] = {side, up, fwd};

    StanceSet* live = g_stance.live.load();
    StanceSet* S = g_stance.fresh();
    S->skel = s.obj, S->slots = s.n;
    auto addBone = [&](const char* name, float sSide, float sFwd) {
        if (S->n >= 20) return;
        const int b = idx(name), slot = slotOf(s, b);
        if (slot < 0) return;
        float q[4];
        if (!worldRot(s.obj, b, q)) return;
        int axSide = 0, axFwd = 1;
        float bdS = -1.f, bdF = -1.f;
        for (int a = 0; a < 3; ++a) {
            const float ax[3] = {a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f};
            float w[3];
            qrot(q, ax, w);
            const float dS = std::fabs(w[0] * dir[0][0] + w[1] * dir[0][1] + w[2] * dir[0][2]);
            const float dF = std::fabs(w[0] * dir[2][0] + w[1] * dir[2][1] + w[2] * dir[2][2]);
            if (dS > bdS) bdS = dS, axSide = a;
            if (dF > bdF) bdF = dF, axFwd = a;
        }
        if (axFwd == axSide) axFwd = (axSide + 1) % 3;
        VolEnt& e = S->e[S->n++];
        e.slot = slot;
        e.s[axSide] = sSide;
        e.s[axFwd] = sFwd;
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot && live->e[i].seen) {
                    memcpy(e.ls, live->e[i].ls, 12), memcpy(e.bs, live->e[i].bs, 12);
                    e.seen = true;
                }
    };
    auto addSculpt = [&](const char* name, float dSide, float dUp, float dFwd) {
        if (S->nsc >= 14) return;
        if (std::fabs(dSide) + std::fabs(dUp) + std::fabs(dFwd) < 1e-4f) return;
        const int b = idx(name), slot = slotOf(s, b), pb = parentOf(s, b);
        if (slot < 0 || pb < 0) return;
        float qPar[4];
        if (!worldRot(s.obj, pb, qPar)) return;
        const float qInv[4] = {-qPar[0], -qPar[1], -qPar[2], qPar[3]};
        const float wDelta[3] = {
            side[0] * dSide + up[0] * dUp + fwd[0] * dFwd,
            side[1] * dSide + up[1] * dUp + fwd[1] * dFwd,
            side[2] * dSide + up[2] * dUp + fwd[2] * dFwd,
        };
        SculptEnt& c = S->sc[S->nsc++];
        c.slot = slot;
        qrot(qInv, wDelta, c.t);
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->nsc; ++i)
                if (live->sc[i].slot == slot && live->sc[i].seen) {
                    memcpy(c.lt, live->sc[i].lt, 12), memcpy(c.bt, live->sc[i].bt, 12);
                    c.seen = true;
                }
    };

    const float ov = fatOverflow(sh);
    // Overflow bone scaling: +62% lateral width, +56% front-to-back depth across pelvis & full spine chain
    const float w = (sh.volWidth / 100.f) * (1.f + ov * 0.62f);
    const float d = (sh.volDepth / 100.f) * (1.f + ov * 0.56f);
    const float lo = sh.volLower / 100.f;
    const float pw = w * lo, pd = d * lo;
    const int bPelvis = idx("skel_pelvis"), bSpine0 = idx("skel_spine0");
    const bool spineUnderPelvis = (bPelvis >= 0 && bSpine0 >= 0 && parentOf(s, bSpine0) == bPelvis);
    const float sp0D = 1.f + (d - 1.f) * 1.10f;
    addBone("skel_pelvis", pw, pd);
    addBone("skel_spine0", spineUnderPelvis ? (w / pw) : w, spineUnderPelvis ? (sp0D / pd) : sp0D);
    float curW = w, curD = sp0D;
    if (idx("skel_spine1") >= 0) {
        const float s1W = 1.f + (w - 1.f) * 0.96f, s1D = 1.f + (d - 1.f) * 1.16f;
        addBone("skel_spine1", s1W / curW, s1D / curD);
        curW = s1W, curD = s1D;
    }
    if (idx("skel_spine2") >= 0) {
        const float midW = 1.f + (w - 1.f) * 0.94f, midD = 1.f + (d - 1.f) * 1.15f;
        addBone("skel_spine2", midW / curW, midD / curD);
        curW = midW, curD = midD;
    }
    if (idx("skel_spine3") >= 0) {
        const float s3W = 1.f + (w - 1.f) * 0.92f, s3D = 1.f + (d - 1.f) * 1.08f;
        addBone("skel_spine3", s3W / curW, s3D / curD);
        curW = s3W, curD = s3D;
    }
    if (idx("skel_spine4") >= 0) {
        const float topS = 1.f + ((w + d) * 0.5f - 1.f) * 0.90f;
        addBone("skel_spine4", topS / curW, topS / curD);
        curW = topS, curD = topS;
    }
    // Keep skel_neck0..2 un-countered so upper torso tapers naturally; counter-scale head, hands, and feet back to 1.0x
    addBone("skel_head", 1.f / curW, 1.f / curD);
    const float chestR = std::sqrt(curW * curD);
    const float armTarget = 1.f + (chestR - 1.f) * 0.86f;
    const float armKeep = armTarget / chestR;
    const float handKeep = 1.f / armTarget;
    addBone("skel_l_upperarm", armKeep, armKeep);
    addBone("skel_r_upperarm", armKeep, armKeep);
    addBone("skel_l_hand", handKeep, handKeep);
    addBone("skel_r_hand", handKeep, handKeep);
    const float lowerR = std::sqrt(pw * pd);
    const float footKeep = 1.f / lowerR;
    addBone("skel_l_foot", footKeep, footKeep);
    addBone("skel_r_foot", footKeep, footKeep);

    // Sculptural posterior mid-back fill (pure -fwd on BM_RearSpine*) + gravity stomach hang (pure -up on BM_Stomach*)
    const float backFill = std::max(ov, std::min(1.f, std::max(0.f, (sh.body[32] - 40.f) / 110.f)));
    if (backFill > 0.01f) {
        addSculpt("bm_pelvisrear", 0.f, 0.f, -0.028f * backFill);
        addSculpt("bm_rearspine0", 0.f, 0.f, -0.032f * backFill);
        addSculpt("bm_l_rearspine0", 0.f, 0.f, -0.030f * backFill);
        addSculpt("bm_r_rearspine0", 0.f, 0.f, -0.030f * backFill);
        addSculpt("bm_rearspine1", 0.f, 0.f, -0.045f * backFill);
        addSculpt("bm_rearspine2", 0.f, 0.f, -0.055f * backFill);
        addSculpt("bm_rearspine3", 0.f, 0.f, -0.045f * backFill);
        addSculpt("bm_rearspine4", 0.f, 0.f, -0.026f * backFill);
    }
    const float bellyHang = std::max(ov, std::min(1.f, std::max(0.f, (sh.body[8] - 60.f) / 140.f)));
    if (bellyHang > 0.01f) {
        addSculpt("bm_stomach_low", 0.f, -0.040f * bellyHang, 0.f);
        addSculpt("bm_stomach", 0.f, -0.022f * bellyHang, 0.f);
    }

    // Outward shoulder abduction scaled to torso width so arms/wrists clear torso cleanly
    const float autoDeg = std::max(0.f, (w - 1.f) * 70.f);
    const float totalDeg = std::min(55.f, autoDeg + sh.armAngle);
    S->armRad = totalDeg * (3.14159265f / 180.f);
    const char* aN[2] = {"skel_l_upperarm", "skel_r_upperarm"};
    const char* fN[2] = {"skel_l_forearm", "skel_r_forearm"};
    for (int k = 0; k < 2; ++k) {
        S->arm[k] = slotOf(s, idx(aN[k]));
        S->fore[k] = slotOf(s, idx(fN[k]));
        if (live && live->skel == S->skel && live->slots == S->slots && live->arm[k] == S->arm[k]) {
            memcpy(S->armBq[k], live->armBq[k], 16);
            memcpy(S->armLq[k], live->armLq[k], 16);
            S->armQSeen[k] = live->armQSeen[k];
        }
    }

    g_stance.live.store(S, std::memory_order_release);
    return true;
}

// ---- standing height ----------------------------------------------------------------------------
// The game holds the hips at the rig's own height whatever size the body has, so a bigger body stands on bent knees.
// The root is lifted by the share its legs are longer by, the legs are straightened so the feet stay where they were,
// and the lift goes into the frame the skeleton was posed from and its copies (hair, lashes and cloth are worked out
// from those).
std::atomic<uintptr_t> g_hlSkel{0};
std::atomic<int> g_hlSlot{-1};
std::atomic<float> g_hlOff{0};       // share of the hip height to lift by; 0 = off
int g_hlLeg[2][3] = {{-1, -1, -1}, {-1, -1, -1}};  // thigh, calf, foot slots (written before g_hlSkel)
float g_hlLast[3] = {};
bool g_hlSeen = false;
std::atomic<uintptr_t> g_hlOwner{0}, g_hlMap{0};
std::atomic<float> g_hlNow{0};       // the lift of the last pass (metres)
uintptr_t g_hlWork[32] = {};         // working frames: the ones the skeleton was posed from
std::atomic<int> g_hlWorkN{0};
std::atomic<uintptr_t> g_hlState{0};
constexpr float kHlRate = 0.003f;    // metres the lift may change per pass
struct HlFr { uintptr_t f; float z, lift; };
HlFr g_hlFr[16] = {};
int g_hlFrNext = 0;
std::atomic_flag g_hlLock = ATOMIC_FLAG_INIT;
struct HlLock {
    HlLock() { while (g_hlLock.test_and_set(std::memory_order_acquire)) _mm_pause(); }
    ~HlLock() { g_hlLock.clear(std::memory_order_release); }
};
inline bool hlIsWork(uintptr_t f) {
    const int n = std::min(g_hlWorkN.load(std::memory_order_acquire), 32);
    for (int i = 0; i < n; ++i)
        if (g_hlWork[i] == f) return true;
    return false;
}
inline void hlNoteWork(uintptr_t f) {
    if (hlIsWork(f)) return;
    const int n = g_hlWorkN.load(std::memory_order_relaxed);
    if (n < 32) {
        g_hlWork[n] = f;
        g_hlWorkN.store(n + 1, std::memory_order_release);
    }
}
inline float hlFrGet(uintptr_t f, float z) {  // lock held: the lift a frame holds (0: none, or its height isn't ours)
    for (const HlFr& e : g_hlFr)
        if (e.f == f) return memcmp(&e.z, &z, 4) == 0 ? e.lift : 0.f;
    return 0;
}
inline void hlFrSet(uintptr_t f, float z, float lift) {
    for (HlFr& e : g_hlFr)
        if (e.f == f) { e.z = z, e.lift = lift; return; }
    g_hlFr[g_hlFrNext] = {f, z, lift};
    g_hlFrNext = (g_hlFrNext + 1) % 16;
}
inline float* hlFrameZ(uintptr_t frame, uintptr_t map, size_t lim) {  // the root's height in a frame, or null
    if (frame < 0x10000 || map < 0x10000 || (frame & 3)) return nullptr;
    const uint16_t ix = *reinterpret_cast<const uint16_t*>(map);
    if (ix == 0xFFFF || (lim && size_t(ix & 0x7FFF) * 4 + 12 > lim)) return nullptr;
    return reinterpret_cast<float*>(frame + size_t(ix & 0x7FFF) * 4) + 2;
}
// The frame this skeleton was posed from: the pose job holds it in rsi and the bone -> frame map in rdi across the call
// at 0x048AB43B; they're read back by unwinding out of the stub. Nothing unless the caller is exactly that call.
bool hlJobFrame(uintptr_t skel, uintptr_t& frame, uintptr_t& map) {
    const Hook* h = g_sites[H_POSE].h;
    if (!h) return false;
    const uintptr_t ret = g_base + kPoseJobRet;
    const uintptr_t s0 = reinterpret_cast<uintptr_t>(h->stub), s1 = s0 + sizeof h->stub;
    CONTEXT c;
    RtlCaptureContext(&c);
    for (int i = 0; i < 10; ++i) {
        const bool inStub = c.Rip >= s0 && c.Rip < s1;
        DWORD64 base = 0;
        PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!rf) return false;
        void* hd = nullptr;
        DWORD64 ef = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, rf, &c, &hd, &ef, nullptr);
        if (inStub) {
            if (c.Rip != ret || c.Rbx != skel) return false;
            frame = uintptr_t(c.Rsi);
            map = uintptr_t(c.Rdi);
            return frame > 0x10000 && map > 0x10000 && (frame & 15) == 0;
        }
    }
    return false;
}
// After the game's pose job: which character's jobs are the player's.
void hlPoseJob(uintptr_t job) {
    if (g_hlOff.load(std::memory_order_relaxed) == 0) return;
    const uintptr_t skel = *reinterpret_cast<const uintptr_t*>(job + 0x30);
    if (!skel || skel != g_hlSkel.load(std::memory_order_acquire)) return;
    g_hlMap.store(*reinterpret_cast<const uintptr_t*>(job + 0x38), std::memory_order_relaxed);
    g_hlOwner.store(*reinterpret_cast<const uintptr_t*>(job + 0x40), std::memory_order_relaxed);
}
// After one of the game's frame copies: a copy of the player's frame carries the lift (the input the movement works
// from never does: lifting that sank the body into the ground).
void hlCopyJob(uintptr_t job) {
    if (g_hlOff.load(std::memory_order_relaxed) == 0) return;
    const uintptr_t owner = *reinterpret_cast<const uintptr_t*>(job + 0x58);
    if (owner < 0x10000 || owner != g_hlOwner.load(std::memory_order_relaxed)) return;
    if (!*reinterpret_cast<const uint8_t*>(job + 0x40)) return;  // another layout: not a plain copy
    const uintptr_t to = *reinterpret_cast<const uintptr_t*>(job + 0x28), from = *reinterpret_cast<const uintptr_t*>(job + 0x30);
    const uintptr_t map = g_hlMap.load(std::memory_order_relaxed);
    const size_t lim = *reinterpret_cast<const uint32_t*>(job + 0x50);
    float* zt = hlFrameZ(to, map, lim);
    const float* zf = hlFrameZ(from, map, lim);
    if (!zt || !zf || lim < 16) return;
    const float lift = g_hlNow.load(std::memory_order_relaxed);
    const float vt = *zt, vf = *zf;
    int role = 1;  // 1 output, 2 stored state, 3 input
    if (hlIsWork(to)) {
        role = 3;
        g_hlState.store(from, std::memory_order_relaxed);
    } else if (to == g_hlState.load(std::memory_order_relaxed))
        role = 2;
    if (role == 3) {  // the input never carries a lift: when the stored state still holds ours, it comes out
        float had = 0;
        if (memcmp(&vt, &vf, 4) == 0) {
            HlLock lk;
            had = hlFrGet(from, vf);
        }
        if (had > 0) *zt = vt - had;
        return;
    }
    if (!hlIsWork(from)) return;
    HlLock lk;
    const float had = memcmp(&vt, &vf, 4) == 0 ? hlFrGet(from, vf) : 0.f;
    if (had > 0)
        hlFrSet(to, vt, had);  // a copy of a frame that is lifted already
    else if (lift >= 0.002f && lift <= 0.5f && std::isfinite(vt)) {
        *zt = vt + lift;
        hlFrSet(to, vt + lift, lift);
    } else
        hlFrSet(to, vt, 0);
}
void hipPose(uintptr_t skel) {
    const float off = g_hlOff.load(std::memory_order_relaxed);
    const int slot = g_hlSlot.load(std::memory_order_relaxed);
    if (off == 0 || slot < 0 || skel != g_hlSkel.load(std::memory_order_acquire)) return;
    float liftOut = 0;
    struct Out { float& v; ~Out() { g_hlNow.store(v, std::memory_order_relaxed); } } out{liftOut};  // the copies of the next pass get this pass's lift
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || slot >= n) return;
    for (auto& lg : g_hlLeg)
        for (int sl : lg)
            if (sl < 0 || sl >= n) return;
    const auto L = [&](int sl) { return reinterpret_cast<float*>(buf + size_t(sl) * 48); };
    const auto G = [&](int sl) { return reinterpret_cast<float*>(buf + size_t(n + 1 + sl) * 48); };
    const auto upd = reinterpret_cast<UpdateFn>(g_base + kSkelUpdate);
    float* d = L(slot);
    uintptr_t frame = 0, fmap = 0;
    float* fz = nullptr;
    float pre = 0;
    if (hlJobFrame(skel, frame, fmap)) fz = hlFrameZ(frame, fmap, 0);
    if (fz) {
        hlNoteWork(frame);
        const float v = *fz;
        {
            HlLock lk;
            pre = hlFrGet(frame, v);
        }
        if (!(pre > 0 && std::fabs(d[6] - v) < 1e-4f)) pre = 0;
    } else if (g_hlSeen && d[4] == g_hlLast[0] && d[5] == g_hlLast[1] && d[6] == g_hlLast[2]) {
        liftOut = g_hlNow.load(std::memory_order_relaxed);
        return;  // still our own pose: the game hasn't written a new one
    }
    if (pre > 0) {  // posed from a frame we lifted already: out first
        d[6] -= pre;
        upd(skel);
    }
    const float base[3] = {d[4], d[5], d[6]};
    // before: where the feet are (they stay there), and how high the hips stand over the lower foot
    float F[2][3], Qf[2][4], T0[2][3];
    for (int k = 0; k < 2; ++k) {
        memcpy(F[k], G(g_hlLeg[k][2]) + 4, 12);
        memcpy(Qf[k], G(g_hlLeg[k][2]), 16);
        memcpy(T0[k], G(g_hlLeg[k][0]) + 4, 12);
    }
    const float hip = std::min(T0[0][2], T0[1][2]) - std::min(F[0][2], F[1][2]);
    // only a body standing on its legs is lifted (seated, in a car, lying or swimming the hips are where they belong),
    // and never further than both legs reach
    float cap = 1e9f, legs = 0;
    for (int k = 0; k < 2; ++k) {
        const float* K = G(g_hlLeg[k][1]) + 4;
        const float a[3] = {K[0] - T0[k][0], K[1] - T0[k][1], K[2] - T0[k][2]}, b[3] = {F[k][0] - K[0], F[k][1] - K[1], F[k][2] - K[2]};
        const float reach = (vlen(a) + vlen(b)) * 0.995f;
        const float dx = F[k][0] - T0[k][0], dy = F[k][1] - T0[k][1], dz = T0[k][2] - F[k][2];
        const float room = reach * reach - dx * dx - dy * dy;
        cap = std::min(cap, room > 0 ? std::sqrt(room) - dz : 0.f);
        legs = std::max(legs, reach);
    }
    if (!(legs > 0.05f)) return;
    const float up = std::min(1.f, std::max(0.f, (hip * (1.f + off) / legs - 0.62f) / 0.14f));  // 0 seated .. 1 standing
    float lift = std::min(off * hip * up * up * (3 - 2 * up), cap);
    const float prev = g_hlNow.load(std::memory_order_relaxed);
    if (std::isfinite(lift)) lift = prev + std::min(kHlRate, std::max(-kHlRate, lift - prev));  // no judder within a stride
    if (!std::isfinite(lift) || lift < 0.002f || lift > 0.5f) {
        g_hlSeen = false;
        return;
    }
    d[6] = base[2] + lift;
    if (fz && std::fabs(*fz - (base[2] + pre)) < 1e-4f) {
        *fz = d[6];
        HlLock lk;
        hlFrSet(frame, d[6], lift);
    }
    liftOut = lift;
    g_hlLast[0] = d[4], g_hlLast[1] = d[5], g_hlLast[2] = d[6];
    g_hlSeen = true;
    upd(skel);
    // the legs: two-bone reach back to where each foot was
    for (int k = 0; k < 2; ++k) {
        const int st = g_hlLeg[k][0], sc = g_hlLeg[k][1], sf = g_hlLeg[k][2];
        float T[3], K[3], E[3], Qt[4], Qc[4];
        memcpy(T, G(st) + 4, 12), memcpy(K, G(sc) + 4, 12), memcpy(E, G(sf) + 4, 12);
        memcpy(Qt, G(st), 16), memcpy(Qc, G(sc), 16);
        const float a[3] = {K[0] - T[0], K[1] - T[1], K[2] - T[2]}, b[3] = {E[0] - K[0], E[1] - K[1], E[2] - K[2]};
        const float tf[3] = {F[k][0] - T[0], F[k][1] - T[1], F[k][2] - T[2]};
        const float l1 = vlen(a), l2 = vlen(b);
        float dist = vlen(tf);
        if (l1 < 1e-3f || l2 < 1e-3f || dist < 1e-3f) continue;
        const float reach = (l1 + l2) * 0.998f;
        const float dir[3] = {tf[0] / dist, tf[1] / dist, tf[2] / dist};
        if (dist > reach) dist = reach;
        const float ad = a[0] * dir[0] + a[1] * dir[1] + a[2] * dir[2];
        float pole[3] = {a[0] - dir[0] * ad, a[1] - dir[1] * ad, a[2] - dir[2] * ad};  // the knee stays on its side
        float pl = vlen(pole);
        if (pl < 1e-4f) {
            const float bd = b[0] * dir[0] + b[1] * dir[1] + b[2] * dir[2];
            pole[0] = -(b[0] - dir[0] * bd), pole[1] = -(b[1] - dir[1] * bd), pole[2] = -(b[2] - dir[2] * bd);
            pl = vlen(pole);
            if (pl < 1e-5f) continue;
        }
        const float x = (l1 * l1 - l2 * l2 + dist * dist) / (2 * dist);
        const float y = std::sqrt(std::max(0.f, l1 * l1 - x * x));
        const float nk[3] = {dir[0] * x + pole[0] / pl * y, dir[1] * x + pole[1] / pl * y, dir[2] * x + pole[2] / pl * y};
        const float nf[3] = {dir[0] * dist - nk[0], dir[1] * dist - nk[1], dir[2] * dist - nk[2]};
        float r1[4], r2[4], b1[3], nQt[4], nQc[4], t[4];
        arc(a, nk, r1);
        qrot(r1, b, b1);
        arc(b1, nf, r2);
        qmul(r1, Qt, nQt);
        qmul(r1, Qc, t);
        qmul(r2, t, nQc);
        float* lt = L(st);
        float* lc = L(sc);
        float* lf = L(sf);
        float qp[4], inv[4], o[4];
        const float ltc[4] = {-lt[0], -lt[1], -lt[2], lt[3]};
        qmul(Qt, ltc, qp);  // the thigh's parent, in object space
        inv[0] = -qp[0], inv[1] = -qp[1], inv[2] = -qp[2], inv[3] = qp[3];
        qmul(inv, nQt, o);
        if (!std::isfinite(o[0] + o[1] + o[2] + o[3])) continue;
        float oc[4], of[4];
        inv[0] = -nQt[0], inv[1] = -nQt[1], inv[2] = -nQt[2], inv[3] = nQt[3];
        qmul(inv, nQc, oc);
        inv[0] = -nQc[0], inv[1] = -nQc[1], inv[2] = -nQc[2], inv[3] = nQc[3];
        qmul(inv, Qf[k], of);
        if (!std::isfinite(oc[0] + oc[1] + oc[2] + oc[3] + of[0] + of[1] + of[2] + of[3])) continue;
        memcpy(lt, o, 16), memcpy(lc, oc, 16), memcpy(lf, of, 16);
    }
    upd(skel);
}
// "" or why not.
std::string hipBind(uintptr_t ped, float off) {
    if (off == 0) {
        g_hlOff.store(0);
        return "";
    }
    Skel s;
    if (!openSkel(ped, s)) return "no skeleton";
    const int slot = slotOf(s, boneIndex(s.obj, "skel_root"));
    const char* names[2][3] = {{"skel_l_thigh", "skel_l_calf", "skel_l_foot"}, {"skel_r_thigh", "skel_r_calf", "skel_r_foot"}};
    int leg[2][3];
    for (int k = 0; k < 2; ++k)
        for (int j = 0; j < 3; ++j)
            if ((leg[k][j] = slotOf(s, boneIndex(s.obj, names[k][j]))) < 0) return std::string("no bone ") + names[k][j];
    if (slot < 0) return "no root bone";
    if (g_hlSkel.load() != s.obj || g_hlSlot.load() != slot) {
        g_hlOff.store(0);
        g_hlSkel.store(0);
        g_hlOwner.store(0);
        g_hlState.store(0);
        g_hlWorkN.store(0);
        g_hlSeen = false;
        memcpy(g_hlLeg, leg, sizeof leg);
        g_hlSlot.store(slot);
        g_hlSkel.store(s.obj, std::memory_order_release);
    }
    g_hlOff.store(std::min(0.90f, std::max(0.f, off)));
    return "";
}

// ---- the callbacks the stubs call --------------------------------------------------------------
std::atomic<int> g_poseFault{0};  // 1: a fault inside the pose callback switched the pose features off
void poseCallback(uintptr_t skel) {
    __try {
        hipPose(skel);
        facePose(skel);
        stancePose(skel);
        bouncePose(skel);
        fitPose(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_face.live.store(nullptr);
        g_bounce.live.store(nullptr);
        g_fit.live.store(nullptr);
        g_stance.live.store(nullptr);
        g_hlOff.store(0);
        g_poseFault.store(1);
    }
}
void copyJobCallback(uintptr_t job) {
    __try {
        hlCopyJob(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_hlOff.store(0);
        g_poseFault.store(1);
    }
}
void poseJobCallback(uintptr_t job) {
    __try {
        hlPoseJob(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_hlOff.store(0);
        g_poseFault.store(1);
    }
}
#endif  // _WIN32 && _MSC_VER

// ============================================================================================
//  Applying: UI fiber, every frame
// ============================================================================================
uintptr_t g_ped = 0;            // the ped the values were last written to
Target g_applied;
Baseline g_npcBase;            // original values belong to this live NPC, even when settings are shared by model
uintptr_t g_bodyStore = 0;
Baseline& baselineOf(const Target& t) { return t.story >= 0 ? g_storyBase[t.story] : g_npcBase; }
std::map<uint32_t, float> g_written;  // body controls we wrote, and what
std::map<uint32_t, std::pair<int, double>> g_fights;
std::set<uint32_t> g_letGo;
bool g_sizeWritten = false;
bool g_poseOk = false;          // the pose hook is in place and the callbacks attached
int g_poseTries = 0;
double g_poseRetryAt = 0;
bool g_hipJobs = false;         // the two job hooks for standing height
double g_nextBind = 0;
uintptr_t g_boundSkel = 0;
int g_boundSlots = 0;
bool g_said = false;
bool g_baseRead = false;        // this character's own body was read on this ped

// The values each control should have for this character: base + the slider (more / less), clamped.
void wanted(const Shape& sh, const Baseline& base, const std::vector<std::pair<uint32_t, bool>>& present, std::map<uint32_t, float>& out) {
    out.clear();
    auto has = [&](uint32_t id) {
        for (const auto& p : present) if (p.first == id && p.second) return base.base.count(id) != 0;
        return false;
    };
    auto baseOf = [&](uint32_t id) { return base.base.at(id); };
    for (int i = 0; i < NC; ++i) {
        const Control& c = kControls[i];
        if ((sh.trainingMuscle && c.kind == 2) || !has(c.more) || sh.body[i] == 0) continue;
        const float s = sh.body[i] / 100.f;
        float pct = sh.body[i];
        if (!has(c.more) || pct == 0) continue;
        if (c.kind == 1 && pct > 65.f) {
            if (i == 32) pct = std::min(120.f, pct);                          // back_fat: full back contour alongside BM_RearSpine*
            else if (i == 24) pct = std::min(75.f, pct);                       // shoulder_fat: closes armpit pocket
            else if (i == 0) pct = std::min(90.f, pct);                        // chest_fat: full & round
            else if (i == 34) pct = std::min(100.f, pct);                      // neck_fat
            else if (i == 22) pct = std::min(115.f, pct);                      // calf_fat: smooth thick calves
            else if (i == 26 || i == 30) pct = std::min(125.f, pct);           // upper_arm/forearm: thick & proportional
            else if (i == 11) pct = std::min(145.f, pct);                      // love_handles: fills lower back cleanly
            else if (i == 8) pct = std::min(210.f, pct);                       // belly_fat: maximum volume paired with BM_Stomach_low hang
            else pct = std::min(190.f, pct);                                   // hips, glutes, thighs: full volume before fold threshold
        }
        const float s = pct / 100.f;
        const bool pair = c.less && has(c.less);
        out[c.more] = std::min(kCtlMax, std::max(kCtlMin, baseOf(c.more) + (pair ? std::max(s, 0.f) : s)));
        if (pair) out[c.less] = std::min(kCtlMax, std::max(kCtlMin, baseOf(c.less) + std::max(-s, 0.f)));
    }
}

#if defined(_WIN32) && defined(_MSC_VER)
std::vector<Dof> g_dofs;

// The character played now (JASON, LUCIA), or -1 for anyone else (a model from Peds, no ped).
// Which story character a ped is. VI_GET_PERSCHAR_CHARACTER_HASH answers 0 for the live ped in most of the game (it
// wants the persistent record), so, as game.cpp does, Jason's and Lucia's records are also asked which ped is theirs.
int whoOf(const Ped& p) {
    const uint32_t ch = uint32_t(PERSCHAR::VI_GET_PERSCHAR_CHARACTER_HASH(p));
    if (ch == kJasonHash) return JASON;
    if (ch == kLuciaHash) return LUCIA;
    for (int w : {JASON, LUCIA}) {
        const Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(w == JASON ? kJasonHash : kLuciaHash);
        if (pc.valid() && PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc) == p) return w;
    }
    return -1;
}
// The answer is kept for the same ped (a switch between Jason and Lucia is another ped) and asked again every 2 s.
Ped g_whoPed;
int g_whoCached = -1;
uint64_t g_whoAt = 0;
int playedWho() {
    if (game::transformed()) return -1;
    const Ped me = game::me();
    if (!game::exists(me)) return -1;
    const uint64_t t = GetTickCount64();
    if (me == g_whoPed && t - g_whoAt < 2000) return g_whoCached;
    const int who = whoOf(me);
    if (who != g_whoCached || me != g_whoPed)
        util::log("bodyshape: the ped played is %s", who == JASON ? "Jason" : who == LUCIA ? "Lucia" : "not Jason or Lucia");
    g_whoPed = me, g_whoCached = who, g_whoAt = t;
    return who;
}

bool shapeMenu() {
    const int menu = ui::currentMenu();
    if (g_root < 0) return false;
    if (menu == g_root || menu == g_faceMenu || menu == g_fitMenu || menu == g_bounceMenu || menu == g_presetsMenu) return true;
    for (int id : g_groupMenu) if (menu == id) return true;
    for (int id : g_faceSect) if (menu == id) return true;
    return false;
}

Target npcTarget(const Ped& p) {
    if (!game::exists(p) || PED::IS_PED_DEAD_OR_DYING(p, TRUE) || !PED::IS_PED_HUMAN(p)) return {};
    return {p, -1, game::modelOf(p)};
}

Target selectedTarget(bool inEditor) {
    const Ped me = game::me();
    if (g_inspecting) {
        const Target npc = npcTarget(g_inspected);
        if (me == g_observer && game::modelOf(me) == g_observerModel && npc.model && npc.model == g_inspectedModel)
            return npc;
        if (inEditor) return {};
        g_inspecting = false;
    }
    const int who = playedWho();
    if (who >= 0) return {me, who, game::modelOf(me)};
    return npcTarget(me);
}

bool ours(uint32_t id) {
    for (const Control& c : kControls)
        if (c.more == id || (c.less && c.less == id)) return true;
    return false;
}
void readBase(uintptr_t store, Baseline& base, const Target& target) {
    dofsOf(store, g_dofs);
    int added = 0;
    for (const Dof& d : g_dofs)
        if (d.has && ours(d.id) && !base.base.count(d.id)) {
            base.base[d.id] = std::min(kCtlMax, std::max(kCtlMin, d.value));
            ++added;
        }
    if (added) {
        util::log("bodyshape: %s's own body read: %d control values kept as the base", targetName(target).c_str(), added);
        if (target.story >= 0) touch();
    }
}

// Every frame while there's something to hold: the body controls, put back when the game resets them.
void applyBody(uintptr_t store, const Shape& sh, const Baseline& base, double now) {
    dofsOf(store, g_dofs);
    std::vector<std::pair<uint32_t, bool>> present;
    present.reserve(g_dofs.size());
    for (const Dof& d : g_dofs) present.emplace_back(d.id, d.has);
    std::map<uint32_t, float> want;
    wanted(sh, base, present, want);
    // a control we wrote that is back at its start: the character's own value goes back once, then it's the game's
    for (auto it = g_written.begin(); it != g_written.end();) {
        if (want.count(it->first)) { ++it; continue; }
        auto b = base.base.find(it->first);
        if (b != base.base.end()) guardedSet(store, it->first, b->second);
        it = g_written.erase(it);
    }
    for (const auto& w : want) {
        if (g_letGo.count(w.first)) continue;
        const Dof* d = nullptr;
        for (const Dof& x : g_dofs) if (x.id == w.first) { d = &x; break; }
        if (!d) continue;
        if (d->has && std::fabs(d->value - w.second) <= 1e-4f) continue;
        // a control the game sets back again and again is one its animation drives: holding it makes the body twitch
        auto& f = g_fights[w.first];
        if (now - f.second > 3.0) f = {0, now};
        if (++f.first > 45) {
            g_letGo.insert(w.first);
            util::log("bodyshape: the game keeps setting control %08X back (%d times in %.1f s): left to the game", w.first, f.first, now - f.second);
            continue;
        }
        if (guardedSet(store, w.first, w.second)) g_written[w.first] = w.second;
    }
}

// The pose features (face, bounce, fit, standing): bound again when a value changed, and once a second if the
// skeleton changed (a load, a model change, other clothes).
void applyPose(uintptr_t ped, const Shape& sh, float own, double now, bool changed) {
    const float onPed = sizeNow(ped);
    const float hipShare = sh.stand && own > 0 && onPed > 0 ? std::max(0.f, onPed / own - 1.f) : 0.f;
    const bool need = anyFace(sh) || anyBounce(sh) || anyFit(sh) || hipShare >= 0.01f;
    const float hipShare = sh.stand && onPed > 0 ? std::max(0.f, onPed / own - 1.f) : 0.f;
    const bool need = anyFace(sh) || anyBounce(sh) || anyFit(sh) || anyStance(sh) || hipShare >= 0.01f;
    if (!need) {
        if (g_face.live.load() || g_bounce.live.load() || g_fit.live.load() || g_stance.live.load() || g_hlOff.load() != 0) {
            g_face.live.store(nullptr);
            g_bounce.live.store(nullptr);
            g_fit.live.store(nullptr);
            g_stance.live.store(nullptr);
            g_hlOff.store(0);
        }
        return;
    }
    if (!g_poseWhy.empty() || g_poseFault.load()) {
        static bool loggedFault = false;
        if (g_poseFault.load() && !loggedFault) {
            loggedFault = true;
            util::log("bodyshape: pose callback faulted and was disabled");
        }
        return;
    }
    if (!g_poseOk) {
        // a game thread can be inside the routine's first bytes at that moment: tried again a few times, 5 s apart
        if (now < g_poseRetryAt) return;
        const std::string why = installHook(H_POSE);
        if (!why.empty()) {
            if (++g_poseTries < 4 && why.find("stayed inside") != std::string::npos) {
                g_poseRetryAt = now + 5.0;
                util::log("bodyshape: pose hook not in place yet (%s): trying again in 5 s", why.c_str());
                return;
            }
            g_poseWhy = why;
            util::log("bodyshape: face, fit, bounce and standing can't run: %s", why.c_str());
            util::toast("Body Shape: face, fit and bounce aren't available: %s", i18n::tr(why).c_str());
            return;
        }
        attach(H_POSE, &poseCallback);
        g_poseOk = true;
    }
    if (g_poseOk && g_sites[H_POSE].h && g_sites[H_POSE].h->installed && g_sites[H_POSE].h->cb != reinterpret_cast<void*>(&poseCallback))
        attach(H_POSE, &poseCallback);  // self-heal if a departing instance cleared h->cb during hot-reload
    if (hipShare >= 0.01f && !g_hipJobs) {
        g_hipJobs = true;  // tried once
        std::string why = installHook(H_COPY);
        if (why.empty()) why = installHook(H_POSEJOB);
        if (why.empty()) {
            attach(H_COPY, &copyJobCallback);
            attach(H_POSEJOB, &poseJobCallback);
        } else
            util::log("bodyshape: standing height: hair and lashes may not follow a taller body: %s", why.c_str());
    }
    bool again = changed;
    if (now >= g_nextBind) {
        g_nextBind = now + 1.0;
        Skel s;
        if (openSkel(ped, s) && (s.obj != g_boundSkel || s.n != g_boundSlots)) {
            g_boundSkel = s.obj, g_boundSlots = s.n;
            again = true;
        }
        if (std::fabs(g_hlOff.load() - std::min(0.90f, hipShare)) > 0.002f) again = true;
    }
    if (!again) return;
    // a drag moves a slider every frame: bind at most every 100 ms (the ring's set a pose thread still reads is safe)
    static double lastBind = -1;
    if (now - lastBind < 0.1) { g_bodyDirty = true; return; }
    lastBind = now;
    const bool face = faceBind(ped, sh), bounce = bounceBind(ped, sh), fit = fitBind(ped, sh);  // all three, whatever one says
    if (!face) g_face.live.store(nullptr);
    if (!bounce) g_bounce.live.store(nullptr);
    if (!fit) g_fit.live.store(nullptr);
    const bool ok = face && bounce && fit;
    if (!hipBind(ped, hipShare >= 0.01f ? hipShare : 0.f).empty()) g_hlOff.store(0);
    const bool face = faceBind(ped, sh), bounce = bounceBind(ped, sh), fit = fitBind(ped, sh), stance = stanceBind(ped, sh);
    const bool ok = face && bounce && fit && stance;
    hipBind(ped, hipShare >= 0.01f ? hipShare : 0.f);
    if (!ok && !g_said) {
        g_said = true;
        util::log("bodyshape: this body has no compatible skeleton to shape yet");
    }
}

void releaseTarget(const Target& next = {}) {
    // Never write through a stale handle when a ped has been removed or replaced.
    const bool sameStoryPed = next.story >= 0 && g_applied.story >= 0 && next.ped == g_applied.ped;
    if (g_ped && g_applied.valid() && metaped::pedObject(g_applied.ped) == g_ped &&
        (sameStoryPed || game::modelOf(g_applied.ped) == g_applied.model)) {
        const Baseline& base = baselineOf(g_applied);
        if (!g_written.empty()) {
            const uintptr_t store = storeOf(g_ped);
            if (store && (g_applied.story >= 0 || store == g_bodyStore))
                for (const auto& w : g_written) {
                    const auto b = base.base.find(w.first);
                    if (b != base.base.end()) guardedSet(store, w.first, b->second);
                }
        }
        if (g_sizeWritten && base.own > 0) sizeSet(g_ped, base.own - 1.f);
    }
    g_written.clear();
    g_fights.clear();
    g_letGo.clear();
    g_face.live.store(nullptr);
    g_bounce.live.store(nullptr);
    g_fit.live.store(nullptr);
    g_hlOff.store(0);
    g_ped = 0;
    g_applied = {};
    g_npcBase = {};
    g_bodyStore = 0;
    g_boundSkel = 0;
    g_boundSlots = 0;
    g_nextBind = 0;
    g_said = g_sizeWritten = g_baseRead = false;
    g_bodyDirty = true;
}
#endif

}  // namespace

// ============================================================================================
//  Public
// ============================================================================================
bool* trainingMuscle(uint32_t character) {
    if (character == kJasonHash) return &g_s[JASON].trainingMuscle;
    if (character == kLuciaHash) return &g_s[LUCIA].trainingMuscle;
    return nullptr;
}

bool supported(std::string* why) {
#if defined(_WIN32) && defined(_MSC_VER)
    const bool ok = check();
    if (!ok && why) *why = g_why;
    return ok;
#else
    if (g_simOn) return true;
    if (why) *why = "needs game build 1.0.2.1";
    return false;
#endif
}
void editPlayer() { g_inspecting = false; }
void editNpc(const Ped& p) {
    g_inspecting = true;
    g_inspected = p;
    g_observer = game::me();
    g_inspectedModel = game::modelOf(p);
    g_observerModel = game::modelOf(g_observer);
}

void simSet(bool on, int who) {
    g_simOn = on;
    g_simWho = who == JASON ? JASON : LUCIA;
    g_simModel = 0;
}
void simNpc(uint64_t model) {
    g_simOn = model != 0;
    g_simModel = model;
}

void tick(double now) {
    load();
    if (g_dirtySave && now >= g_saveAt) {
        g_dirtySave = false;
        save();
    }
#if defined(_WIN32) && defined(_MSC_VER)
    if (!check()) return;
    if (g_coreFault.load()) {
        static bool told = false;
        if (!told) {
            told = true;
            util::log("bodyshape: a game call faulted: Body Shape is off until you restart");
            util::toast("Body Shape: a game call failed; it's off until you restart (ViceHook.log)");
        }
        return;
    }
    if (g_poseFault.load() == 1) {
        g_poseFault.store(2);
        util::log("bodyshape: a fault inside the game's pose: face, fit, bounce and standing are off until you restart");
        util::toast("Body Shape: face, fit and bounce switched off after a fault (ViceHook.log)");
    }
    const bool inEditor = ui::isOpen() && shapeMenu();
    if (!inEditor && !g_inspecting && !g_ped && g_npcShapes.empty() && !anyActive(g_s[JASON]) && !anyActive(g_s[LUCIA]))
    // Nothing set for either character and nothing of ours on the game: nothing to do (not even asking who is played).
    if (!anyActive(g_s[0]) && !anyActive(g_s[1]) && g_written.empty() && !g_sizeWritten && !g_face.live.load() && !g_bounce.live.load() &&
        !g_fit.live.load() && !g_stance.live.load() && g_hlOff.load() == 0)
        return;
    const Target target = selectedTarget(inEditor);
    if (!(g_target == target)) {
        g_target = target;
        if (inEditor) ui::refresh();
    }
    const auto npc = g_npcShapes.find(target.model);
    const Shape* settings = target.story >= 0 ? &g_s[target.story] : npc != g_npcShapes.end() ? &npc->second : nullptr;
    if (!settings || !anyActive(*settings)) {
        if (g_ped) releaseTarget(target);
    const int who = playedWho();
    const int was = g_who;
    g_who = who;
    if (who != was && g_root >= 0) {
        const int m = ui::currentMenu();
        bool ours = m == g_root || m == g_faceMenu || m == g_fitMenu || m == g_bounceMenu || m == g_stanceMenu;
        for (int g : g_groupMenu) ours = ours || m == g;
        for (int g : g_faceSect) ours = ours || m == g;
        if (ours) ui::refresh();
    }
    if (who < 0) {  // another model: its skeleton isn't shaped
        if (g_face.live.load() || g_bounce.live.load() || g_fit.live.load() || g_stance.live.load()) {
            g_face.live.store(nullptr);
            g_bounce.live.store(nullptr);
            g_fit.live.store(nullptr);
            g_stance.live.store(nullptr);
        }
        g_hlOff.store(0);
        return;
    }
    const uintptr_t ped = uintptr_t(metaped::pedObject(target.ped));
    if (!ped) {
        if (g_ped) releaseTarget();
        return;
    }
    if (!(g_applied == target) || ped != g_ped) {
        releaseTarget(target);
        g_ped = ped;
        g_applied = target;
    }
    const Shape& sh = *settings;
    Baseline& base = baselineOf(target);
    if (base.own <= 0) {
        const float own = sizeNow(ped);
        if (own > 0.8f && own <= kMaxSize) {
            base.own = own;
            util::log("bodyshape: %s's own size is %.3f", targetName(target).c_str(), own);
            if (target.story >= 0) touch();
        }
    }
    if (anyBody(sh) || !g_written.empty()) {
        const uintptr_t store = storeOf(ped);
        if (target.story < 0 && store && store != g_bodyStore) {
            // An NPC can receive a fresh control store when its look changes.
            base.base.clear();
            g_written.clear();
            g_fights.clear();
            g_letGo.clear();
            g_baseRead = false;
        }
        if (store) g_bodyStore = store;
        if (store && !g_baseRead && anyBody(sh)) {
            readBase(store, base, target);
            g_baseRead = true;
        }
        if (g_bodyDirty) {
            g_letGo.clear();
            g_fights.clear();
        }
        if (store && g_baseRead) applyBody(store, sh, base, now);
    }
    const float own = base.own;
    const float want = std::min(kMaxSize, std::max(own, own * sh.size / 100.f));
    if (own > 0 && want > own + 1e-4f) {
        g_sizeWritten |= sizeSet(ped, want - 1.f);
    } else if (g_sizeWritten) {
        sizeSet(ped, own - 1.f);
        g_sizeWritten = false;
    }
    const bool changed = g_bodyDirty || g_faceDirty || g_fitDirty || g_bounceDirty;
    g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = false;
    applyPose(ped, sh, own, now, changed);
    const bool changed = g_bodyDirty || g_faceDirty || g_fitDirty || g_bounceDirty || g_stanceDirty;
    g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = g_stanceDirty = false;
    applyPose(ped, sh, now, changed);
#else
    (void)now;
#endif
}

void off() {
#if defined(_WIN32) && defined(_MSC_VER)
    if (g_state > 0) releaseTarget();
    if (g_state > 0 && g_ped && g_pedWho >= 0) {
        if (const uintptr_t store = storeOf(g_ped))
            for (const auto& w : g_written) {
                auto b = g_s[g_pedWho].base.find(w.first);
                if (b != g_s[g_pedWho].base.end()) guardedSet(store, w.first, b->second);
            }
        if (g_sizeWritten && g_s[g_pedWho].own > 0) sizeSet(g_ped, g_s[g_pedWho].own - 1.f);
        util::log("bodyshape: the character's own body put back");
    }
    g_written.clear();
    g_sizeWritten = false;
    g_face.live.store(nullptr);
    g_bounce.live.store(nullptr);
    g_fit.live.store(nullptr);
    g_stance.live.store(nullptr);
    g_hlOff.store(0);
    g_ped = 0;
    g_pedWho = -1;
#endif
    g_inspecting = false;
    if (g_dirtySave) {
        g_dirtySave = false;
        save();
    }
}

void shutdown(bool processExit) {
#if defined(_WIN32) && defined(_MSC_VER)
    // DllMain: no game calls. The stubs stay (they're never freed); only our callbacks go, once no thread is inside
    // them. When the whole game is exiting its other threads are gone already: nothing to wait for.
    g_face.live.store(nullptr);
    g_bounce.live.store(nullptr);
    g_fit.live.store(nullptr);
    g_stance.live.store(nullptr);
    g_hlOff.store(0);
    if (g_state > 0) detachAll(!processExit);
#else
    (void)processExit;
#endif
}

// ============================================================================================
//  The menu: Wardrobe > Body Shape
// ============================================================================================
namespace {
void refreshTarget() {
#if defined(_WIN32) && defined(_MSC_VER)
    g_target = check() ? selectedTarget(true) : Target{};
#else
    g_target = g_simOn ? Target{Ped{}, g_simModel ? -1 : g_simWho, g_simModel} : Target{};
#endif
}
// A page that can't shape anything says why, and nothing else.
bool header(ui::Menu& m) {
    std::string why;
    if (supported(&why)) {
        refreshTarget();
        if (g_target.valid()) return true;
        why = "Select a living human NPC or return to your story character.";
    }
    m.info("Not Available", why, [why] { return i18n::tr(why); });
    return false;
}

void usePreset(const Target& target, int slot, bool saving) {
    refreshTarget();
    if (!(g_target == target)) {
        util::notify("%s", i18n::tr("The Body Shape target changed.").c_str());
        ui::refresh();
        return;
    }
    const std::string key = presetPrefix(profilePrefix(target), slot);
    if (saving) {
        auto [it, inserted] = g_presets.try_emplace(key);
        const Shape previous = it->second;
        it->second = cur();
        if (!save()) {
            if (inserted) g_presets.erase(it);
            else it->second = previous;
            return util::notify("%s", i18n::tr("Could not save the Body Shape preset.").c_str());
        }
        g_dirtySave = false;
        util::notify(i18n::tr("Saved Body Shape preset %d.").c_str(), slot);
    } else {
        const auto it = g_presets.find(key);
        if (it == g_presets.end()) return util::notify("%s", i18n::tr("This slot is empty. Press Right to save here.").c_str());
        cur() = it->second;
        g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = true;
        touch();
        util::notify(i18n::tr("Loaded Body Shape preset %d.").c_str(), slot);
    }
    ui::refresh();
}

float originalSizeForMenu() {
    if (g_target.story >= 0) return g_storyBase[g_target.story].own;
#if defined(_WIN32) && defined(_MSC_VER)
    if (g_applied == g_target && g_npcBase.own > 0) return g_npcBase.own;
    return sizeNow(metaped::pedObject(g_target.ped));
#else
    return 1.f;
#endif
}
float avgOf(const Shape& s, int kind) {
    float sum = 0;
    int n = 0;
    for (int i = 0; i < NC; ++i)
        if (kControls[i].kind == kind) sum += s.body[i], ++n;
    return n ? sum / n : 0.f;
}
void setAll(Shape& s, int kind, float v) {
    for (int i = 0; i < NC; ++i)
        if (kControls[i].kind == kind) s.body[i] = v;
}
// The body controls the character's body has (a man's body has no breast controls, say).
std::set<uint32_t> presentControls() {
    std::set<uint32_t> out;
#if defined(_WIN32) && defined(_MSC_VER)
    if (!check() || g_coreFault.load()) return out;
    if (const uintptr_t store = storeOf(uintptr_t(metaped::pedObject(g_target.ped)))) {
        dofsOf(store, g_dofs);
        for (const Dof& d : g_dofs) if (d.has && ours(d.id)) out.insert(d.id);
    }
#else
    if (g_simOn && g_simModel) for (const Control& c : kControls) out.insert(c.more);
#endif
    return out;
}
float rnd(float lo, float hi) { return lo + (hi - lo) * float(rand() % 10001) / 10000.f; }
float snap(float v, float step) { return std::round(v / step) * step; }

void randomBody(Shape& s) {
    s.trainingMuscle = false;
    const float fat = rnd(-45.f, 70.f), mus = rnd(-10.f, 60.f);
    for (int i = 0; i < NC; ++i) {
        const Control& c = kControls[i];
        if (c.kind == 1) s.body[i] = snap(fat + rnd(-15.f, 15.f), 5.f);
        else if (c.kind == 2) s.body[i] = snap(mus + rnd(-12.f, 12.f), 5.f);
        else s.body[i] = snap(c.less ? rnd(-40.f, 45.f) : rnd(-15.f, 50.f), 5.f);
    }
}
// Body Presets: ready-made body types. Each sets every fat control to `fat`, every muscle control to `muscle`, the
// shape controls to 0, then the listed controls to their own value, and the size. Face, clothes fit and bounce stay.
// A control the character doesn't have (breasts on Jason) is ignored by the game.
// Scale: 100% adds 1.0 to a control, and a body the game made itself sits at 0.2-0.6 on its controls (Modmee's
// measured shape: hip width 0.6, breast size and thigh fat 0.4, fat and muscle 0.2 elsewhere; Lucia's own hip, butt and
// thigh fat 0.25-0.30). So the everyday types stay within about +-60%, and only the extremes (Bodybuilder, Heavyset,
// Strongman) go near 100%. The proportions follow the usual definitions: hourglass bust ~ hips with a waist-hip ratio
// near 0.70; pear hips wider than the bust and full thighs; a V-taper for a bodybuilder; dad bod and heavyset carry the
// fat at the waist. The curvy types widen the hips rather than pile on fat (five controls all grow the hips and butt,
// and Lucia is curvy already: double these values came out far too wide in game), a bigger bust sits lower, and
// roundness and cleavage stay small (high values look implanted). Tried on Lucia in game, 2026-12-11.
struct PresetVal { const char* key; float v; };
struct BodyPreset { const char* label; const char* desc; float fat, muscle, size; std::vector<PresetVal> vals; };
const BodyPreset kBodyPresets[] = {
    {"Slim", "Lean and narrow: little fat, a flat belly.", -40.f, -10.f, 100.f,
     {{"belly_fat", -50.f}, {"love_handles", -40.f}, {"hip_width", -20.f}, {"neck_fat", -30.f}, {"breast_size", -20.f}, {"breast_round", -10.f}}},
    {"Athletic", "Fit and toned: low fat, visible muscle, a flat stomach.", -30.f, 35.f, 100.f,
     {{"belly_fat", -45.f}, {"belly_muscle", 40.f}, {"shoulder_muscle", 45.f}, {"chest_muscle", 40.f}, {"thigh_muscle", 40.f}, {"breast_size", -10.f}, {"breast_round", 10.f}}},
    {"Bodybuilder", "Big, defined muscle everywhere, very low fat, a little bigger.", -60.f, 90.f, 103.f,
     {{"chest_muscle", 110.f}, {"shoulder_muscle", 120.f}, {"back_muscle", 110.f}, {"biceps", 100.f}, {"triceps", 100.f},
      {"thigh_muscle", 100.f}, {"calf_muscle", 80.f}, {"neck_muscle", 70.f}, {"belly_fat", -80.f}, {"love_handles", -80.f},
      {"belly_muscle", 70.f}, {"breast_size", -40.f}, {"breast_round", -20.f}}},
    {"Latina Curves", "Full hips, a big round butt, thick thighs and a small waist.", 0.f, 10.f, 100.f,
     {{"hip_width", 35.f}, {"hip_fat", 15.f}, {"butt_size", 20.f}, {"butt_fat", 15.f}, {"butt_muscle", 20.f}, {"thigh_fat", 10.f}, {"belly_fat", -25.f}, {"love_handles", -15.f}, {"breast_size", 35.f}, {"breast_height", -25.f}, {"breast_round", 10.f}, {"cleavage", 10.f}, {"chest_fat", 10.f}}},
    {"Hourglass", "Bust and hips in balance, a narrow waist.", 5.f, 0.f, 100.f,
     {{"hip_width", 30.f}, {"butt_size", 10.f}, {"belly_fat", -35.f}, {"love_handles", -35.f}, {"belly_muscle", 10.f}, {"breast_size", 40.f}, {"breast_height", -25.f}, {"breast_round", 10.f}, {"cleavage", 10.f}}},
    {"Full Bust", "A large, full, round bust with a defined waist; hips in proportion.", 5.f, 0.f, 100.f,
     {{"breast_size", 60.f}, {"breast_height", -45.f}, {"breast_round", 15.f}, {"cleavage", 15.f}, {"chest_fat", 20.f}, {"hip_width", 10.f}, {"belly_fat", -20.f}, {"love_handles", -15.f}}},
    {"Pear", "Narrow shoulders and chest, wide hips and full thighs.", 5.f, 0.f, 100.f,
     {{"hip_width", 40.f}, {"hip_fat", 15.f}, {"butt_size", 15.f}, {"butt_fat", 10.f}, {"thigh_fat", 25.f}, {"calf_fat", 15.f}, {"shoulder_fat", -20.f}, {"chest_fat", -15.f}, {"breast_size", -15.f}, {"upper_arm_fat", -10.f}}},
    {"Fitness Model", "Gym-toned: a lifted round butt, strong legs, flat abs.", -20.f, 25.f, 100.f,
     {{"butt_muscle", 30.f}, {"butt_size", 15.f}, {"thigh_muscle", 40.f}, {"calf_muscle", 25.f}, {"belly_fat", -45.f}, {"belly_muscle", 35.f}, {"hip_width", 15.f}, {"shoulder_muscle", 25.f}, {"breast_size", 5.f}, {"breast_round", 10.f}}},
    {"Runway Model", "Very slim and long-limbed.", -55.f, -20.f, 101.f,
     {{"belly_fat", -65.f}, {"love_handles", -60.f}, {"hip_width", -15.f}, {"neck_fat", -50.f},
      {"thigh_fat", -50.f}, {"breast_size", -30.f}, {"breast_round", -10.f}}},
    {"Dad Bod", "Soft around the middle, some muscle underneath.", 30.f, 15.f, 100.f,
     {{"belly_fat", 65.f}, {"belly_round", 50.f}, {"love_handles", 50.f}, {"chest_fat", 30.f}, {"neck_fat", 25.f}, {"thigh_fat", 10.f}, {"breast_size", 15.f}}},
    {"Heavyset", "Big and heavy all over.", 80.f, 15.f, 102.f,
     {{"belly_fat", 100.f}, {"belly_round", 85.f}, {"love_handles", 90.f}, {"chest_fat", 80.f}, {"neck_fat", 70.f}, {"thigh_fat", 75.f}, {"upper_arm_fat", 70.f}, {"breast_size", 45.f}, {"breast_height", -40.f}}},
    {"Strongman", "Huge and powerful: lots of muscle under some fat, a bigger frame.", 45.f, 85.f, 106.f,
     {{"belly_fat", 65.f}, {"belly_round", 45.f}, {"chest_muscle", 95.f}, {"shoulder_muscle", 100.f}, {"back_muscle", 100.f},
      {"neck_muscle", 100.f}, {"upper_arm_muscle", 95.f}, {"biceps", 90.f}, {"thigh_muscle", 95.f}, {"calf_muscle", 70.f}, {"breast_size", -20.f}}},
};

void applyBodyPreset(Shape& s, const BodyPreset& p) {
    for (int i = 0; i < NC; ++i) {
        const Control& c = kControls[i];
        float v = c.kind == 1 ? p.fat : c.kind == 2 ? p.muscle : 0.f;
        for (const PresetVal& pv : p.vals)
            if (std::strcmp(pv.key, c.key) == 0) v = pv.v;
        s.body[i] = std::min(150.f, std::max(c.less ? -100.f : -50.f, v));
    }
    const float original = originalSizeForMenu();
    const float own = original > 0.8f && original <= kMaxSize ? original : 1.f;
    s.size = std::min(std::floor(kMaxSize / own * 100.f), std::max(100.f, p.size));
}

void randomFace(Shape& s) {
    for (int i = 0; i < NF; ++i) s.face[i] = kFace[i].random ? snap(rnd(-60.f, 60.f), 5.f) : 0.f;
}

void groupPage(ui::Menu& m, int g) {
    if (!header(m)) return;
    Shape& s = cur();
    const std::set<uint32_t> have = presentControls();
    const bool showUnknown = g_target.story >= 0 && have.empty();
    bool any = false;
    for (int i = 0; i < NC; ++i) {
        const Control& c = kControls[i];
        if (c.group != g || (!showUnknown && !have.count(c.more))) continue;
        any = true;
        const bool pair = c.less != 0;
        std::string desc = c.kind == 1 ? "More (right) or less (left) fat here than the character has. Body Fat "
                                         "moves this with the rest."
                         : c.kind == 2 ? "Muscle here: right is more. Body Muscle moves it with the rest."
                         : pair ? "Right is more, left is less than the character's own."
                                : "Right is more than the character's own.";
        m.real(c.label, &s.body[i], pair ? -100.f : -50.f, 150.f, 5.f, "%+.0f%%", desc, [i] {
            if (kControls[i].kind == 2) cur().trainingMuscle = false;
            g_bodyDirty = true;
            touch();
        }).exp();
        m.real(c.label, &s.body[i], pair ? -100.f : -50.f, 250.f, 5.f, "%+.0f%%", desc, [] { g_bodyDirty = true; touch(); }).exp();
    }
    if (!any) m.info("No Supported Sliders", "This NPC has no available body controls on this page.");
    m.action("Reset This Page", "Every slider on this page back to the character's own.", [g] {
        Shape& s = cur();
        for (int i = 0; i < NC; ++i)
            if (kControls[i].group == g) s.body[i] = 0;
        g_bodyDirty = true;
        touch();
        ui::refresh();
    });
}

void facePage(ui::Menu& m, int sect) {
    if (!header(m)) return;
    Shape& s = cur();
    for (int i = 0; i < NF; ++i) {
        if (kFace[i].section != sect) continue;
        m.real(kFace[i].label, &s.face[i], -100.f, 100.f, 5.f, "%+.0f%%", "Right is more, left is less. 0 is the character's own.",
               [] { g_faceDirty = true; touch(); }).exp();
    }
}
}  // namespace

int buildMenu() {
    load();
    const int firstPage = ui::menuCount();  // every page made here keeps its values in bodyshape.ini, not Remember Options
    g_root = ui::create("Body Shape", "body_shape");
    g_presetsMenu = ui::create("Body Shape Presets", "body_shape_presets");
    ui::get(g_presetsMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        const Target target = g_target;
        const std::string profile = profilePrefix(target);
        for (int slot = 1; slot <= kPresetSlots; ++slot) {
            const bool saved = g_presets.count(presetPrefix(profile, slot)) != 0;
            m.action(util::fmt(i18n::tr("Preset %d").c_str(), slot),
                     i18n::tr(saved ? "Select to load this shape. Press Right to overwrite it with the current shape."
                                    : "Press Right to save the current shape here."),
                     [target, slot] { usePreset(target, slot, false); })
                .val([saved] { return i18n::tr(saved ? "Saved" : "Empty"); })
                .right([target, slot] { usePreset(target, slot, true); }, saved ? "Overwrite" : "Save Here");
        }
    };
    for (int g = 0; g < G_COUNT; ++g) {
        g_groupMenu[g] = ui::create(kGroupName[g]);
        ui::get(g_groupMenu[g]).rebuild = [g](ui::Menu& m) { groupPage(m, g); };
    }
    g_faceMenu = ui::create("Face Shape");
    for (int f = 0; f < S_COUNT; ++f) {
        g_faceSect[f] = ui::create(kFaceSection[f]);
        ui::get(g_faceSect[f]).rebuild = [f](ui::Menu& m) { facePage(m, f); };
    }
    ui::get(g_faceMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        static const char* const desc[S_COUNT] = {"Head width, height and depth, the back of the head.", "Jaw and chin: size, width, forward, height.",
                                                  "Cheek fullness, out, height.", "Eye size, spacing, height and depth; iris and pupil size.",
                                                  "Ear size, out, height; earlobes, ear tips.", "Teeth size, throat, neck sides."};
        for (int f = 0; f < S_COUNT; ++f) m.link(kFaceSection[f], g_faceSect[f], desc[f]);
        m.action("Random Face", "A random face shape (again for another one).", [] { randomFace(cur()); g_faceDirty = true; touch(); ui::refresh(); }).exp();
        m.action("Reset Face", "Every face slider back to the character's own.", [] {
            for (float& v : cur().face) v = 0;
            g_faceDirty = true;
            touch();
            ui::refresh();
        });
    };
    g_fitMenu = ui::create("Clothes Fit");
    ui::get(g_fitMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        Shape& s = cur();
        m.toggle("Auto Anti-Clip for Clothes", &s.autoFit,
                 "Automatically pushes garment bones outward per body zone (chest, waist, hips, legs, shoulders, bust) when body sliders exceed 35%.",
                 [] { g_fitDirty = true; touch(); }).exp();
        for (int i = 0; i < NFIT; ++i)
            m.real(kFit[i].label, &s.fit[i], kFit[i].lo, kFitHi, 0.5f, "%+.1f cm", kFit[i].desc, [] { g_fitDirty = true; touch(); }).exp();
        m.action("Reset Clothes Fit", "Everything back to the game's own fit.", [] {
            for (float& v : cur().fit) v = 0;
            g_fitDirty = true;
            touch();
            ui::refresh();
        });
    };
    g_bounceMenu = ui::create("Bounce");
    ui::get(g_bounceMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        Shape& s = cur();
        for (int i = 0; i < 4; ++i)
            m.real(kBounce[i].label, &s.bounce[i], 0.f, kBounce[i].hi, i < 2 ? 10.f : 5.f, "%.0f%%", kBounce[i].desc, [] { g_bounceDirty = true; touch(); }).exp();
        m.action("Bounce Off", "Back to the game's own motion.", [] {
            Shape& s = cur();
            for (int i = 0; i < 4; ++i) s.bounce[i] = kBounce[i].def;
            g_bounceDirty = true;
            touch();
            ui::refresh();
        });
    };
    g_presetMenu = ui::create("Body Presets");
    ui::get(g_presetMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        for (const BodyPreset& p : kBodyPresets) {
            const BodyPreset* pp = &p;
            m.action(p.label, std::string(i18n::tr(p.desc)) + " " + i18n::tr("Sets the body sliders and size; face, clothes fit and bounce stay. Fine-tune it on the pages after."),
                     [pp] {
                         applyBodyPreset(cur(), *pp);
                         g_bodyDirty = true;
                         touch();
                         ui::refresh();
                         util::log("bodyshape: preset %s on %s", pp->label, targetName(g_target).c_str());
                         util::notify("Body Shape: %s", i18n::tr(pp->label).c_str());
                     }).exp();
        }
    };
    g_stanceMenu = ui::create("Body Volume");
    ui::get(g_stanceMenu).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        Shape& s = cur();
        m.real("Body Width", &s.volWidth, 100.f, 300.f, 5.f, "%.0f%%",
               "Smooth sideways bone-volume width on torso, hips and thighs (head, hands and feet stay normal — no morph folding).",
               [] { g_stanceDirty = true; touch(); }).exp();
        m.real("Body Depth", &s.volDepth, 100.f, 300.f, 5.f, "%.0f%%",
               "Smooth front-to-back bone-volume thickness on belly, chest, butt and thighs (no morph folding).",
               [] { g_stanceDirty = true; touch(); }).exp();
        m.real("Lower Body Thickness", &s.volLower, 100.f, 300.f, 5.f, "%.0f%%",
               "Extra width and depth on hips, butt and thighs while keeping upper torso and calves proportional.",
               [] { g_stanceDirty = true; touch(); }).exp();
        m.real("Arm Outward Angle", &s.armAngle, 0.f, 40.f, 1.f, "+%.0f deg",
               "Extra outward angle at the shoulders so arms clear the belly/sides cleanly.",
               [] { g_stanceDirty = true; touch(); }).exp();
        m.toggle("Auto Anti-Clip for Clothes", &s.autoFit,
                 "Automatically pushes garment bones outward per body zone (chest, waist, hips, legs, shoulders, bust) when body sliders exceed 35%.",
                 [] { g_fitDirty = true; touch(); }).exp();
        m.action("Reset Body Volume", "Reset Body Width, Depth, Lower Body Thickness and Arm Angle back to defaults.", [] {
            Shape& s = cur();
            s.volWidth = 100.f;
            s.volDepth = 100.f;
            s.volLower = 100.f;
            s.armAngle = 0.f;
            g_stanceDirty = true;
            touch();
            ui::refresh();
        });
    };
    ui::get(g_root).rebuild = [](ui::Menu& m) {
        if (!header(m)) return;
        const std::string name = targetName(g_target);
        if (g_target.story >= 0)
            m.info("Character", "This story character's shape settings.", [name] { return name; });
        else
            m.info(name, "Shape settings are saved for this NPC model.");
        Shape& s = cur();
        g_macro[0] = avgOf(s, 1);
        g_macro[1] = avgOf(s, 2);
        const std::set<uint32_t> controls = g_target.story < 0 ? presentControls() : std::set<uint32_t>{};
        auto hasKind = [&](int kind) {
            return g_target.story >= 0 || std::any_of(std::begin(kControls), std::end(kControls), [&](const Control& c) {
                return c.kind == kind && controls.count(c.more);
            });
        };
        if (hasKind(1))
            m.real("Body Fat", &g_macro[0], -100.f, 120.f, 5.f, "%+.0f%%", "Fat on every supported body part at once.",
                   [] { setAll(cur(), 1, g_macro[0]); g_bodyDirty = true; touch(); }).exp();
        else
            m.info("Body Fat", "This NPC has no available body fat controls.").na();
        if (hasKind(2))
            m.real("Body Muscle", &g_macro[1], -40.f, 120.f, 5.f, "%+.0f%%", "Muscle on every supported body part at once.",
                   [] { cur().trainingMuscle = false; setAll(cur(), 2, g_macro[1]); g_bodyDirty = true; touch(); }).exp();
        else
            m.info("Body Muscle", "This NPC has no available body muscle controls.").na();
        const float original = originalSizeForMenu();
        const float own = original > 0.8f && original <= kMaxSize ? original : 1.f;
        m.real("Body Fat", &g_macro[0], -100.f, 250.f, 5.f, "%+.0f%%", "Fat on every body part at once (right is more, left is less). The pages below fine-tune each part.",
               [] { setAll(cur(), 1, g_macro[0]); g_bodyDirty = true; touch(); }).exp();
        m.real("Body Muscle", &g_macro[1], -40.f, 250.f, 5.f, "%+.0f%%", "Muscle on every body part at once. The pages below fine-tune each part.",
               [] { setAll(cur(), 2, g_macro[1]); g_bodyDirty = true; touch(); }).exp();
        const float own = s.own > 0 ? s.own : 1.f;
        const float maxPct = std::floor(kMaxSize / own * 100.f);
        m.real("Body Size", &s.size, 100.f, maxPct, 1.f, "%.0f%%", "The whole body bigger, as a share of the "
                                                                   "character's own size (100%). It never goes "
                                                                   "smaller.",
               [] { g_bodyDirty = true; touch(); }).exp();
        m.toggle("Stand Straight When Taller", &s.stand, "A body bigger than the character's own would stand and walk on bent knees (the game keeps the hips at "
                 "their usual height): this lifts the hips and straightens the legs, so the feet stay on the ground.", [] { g_bodyDirty = true; touch(); }).exp();
        m.link("Body Presets", g_presetMenu, "Ready-made body types: Slim, Athletic, Bodybuilder, Latina Curves, Hourglass, Full Bust, Pear and more.");
        for (int g = 0; g < G_COUNT; ++g) m.link(kGroupName[g], g_groupMenu[g], kGroupDesc[g]);
        m.link("Face Shape", g_faceMenu, "Head, jaw, chin, cheeks, eyes, ears, teeth and neck.");
        m.link("Clothes Fit", g_fitMenu, "Clothes further from the body or closer, in centimetres; shoulder width and arm length.");
        m.link("Body Volume", g_stanceMenu, "Smooth bone-volume width, depth and lower-body thickness without morph folding.");
        m.link("Bounce", g_bounceMenu, "Breast and butt bounce, softness and settling.");
        m.link("Presets", g_presetsMenu, "Save or load a complete Body Shape in one of ten slots for this character or NPC model.");
        m.action("Random Body", "A random body: fat, muscle and shape (again for another one).", [] {
            randomBody(cur());
            g_bodyDirty = true;
            touch();
            ui::refresh();
        }).exp();
        m.action("Reset Body", "Every body slider and the size back to the character's own (face, fit and bounce stay).", [] {
            Shape& s = cur();
            for (float& v : s.body) v = 0;
            s.size = 100.f;
            g_bodyDirty = true;
            touch();
            ui::refresh();
        });
        m.action("Reset Everything", "Body, size, face, clothes fit and bounce all back to the character's own.", [] {
            const std::string name = targetName(g_target);
            cur() = Shape{};
            g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = true;
            Shape& s = cur();
            const auto base = s.base;
            const float own = s.own;
            s = Shape{};
            s.base = base, s.own = own;
            g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = g_stanceDirty = true;
            touch();
            ui::refresh();
            util::notify("Body Shape: reset %s's settings", name.c_str());
        });
    };
    for (int id = firstPage; id < ui::menuCount(); ++id) ui::get(id).remember = false;
    return g_root;
}

// Reset Kerosene (0.12.0, #101): both characters' body, size, face, fit, volume and bounce back to their own, saved at once.
void resetAll() {
    for (Shape& s : g_s) s = Shape{};  // the originals live in g_storyBase, kept
    g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = true;
    for (Shape& s : g_s) {
        const auto base = s.base;
        const float own = s.own;
        s = Shape{};
        s.base = base, s.own = own;
    }
    g_bodyDirty = g_faceDirty = g_fitDirty = g_bounceDirty = g_stanceDirty = true;
    g_dirtySave = true;
    g_saveAt = util::now();
}

}  // namespace bodyshape

