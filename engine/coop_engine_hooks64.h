/* Co-op Phase H1b/C1 Original-Engine Control Hooks, Fail-Closed SHA-256 Pins & Win64 Guest Callers
 * Target binary: Skyrim Special Edition GOG 1.6.1179.0 (AMD64 PE32+, ImageBase 0x140000000).
 *
 * ZERO private PE bytes, raw disassembly dumps, or GPL code are embedded here.
 * All RVAs, struct field offsets, Win64 ABI signatures, and 80 SHA-256 code-range pins were
 * independently derived from the local read-only GOG SkyrimSE.exe (SHA-256 9b0fc788...) via
 * Papyrus native binding xrefs and vtable analysis (COOP-PLAN.md §2.2, §6.4, §6.5, §6.11).
 *
 * Pure C11, zero external dependencies, zero dynamic allocations, never modifies runtime.h.
 */
#ifndef SE64_COOP_ENGINE_HOOKS64_H
#define SE64_COOP_ENGINE_HOOKS64_H

#include "coop_worldhost_offsets64.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==============================================================================================
 * 1. Additional Verified GOG 1.6.1179.0 Singletons & Globals (ImageBase 0x140000000)
 * ============================================================================================== */
#define SE64_COOP_RVA_ACTOR_EQUIP_MGR      UINT32_C(0x030fda78) /* ActorEquipManager* singleton */
#define SE64_COOP_RVA_GOD_MODE             UINT32_C(0x0319cdf6) /* uint8_t bGodMode (Debug.SetGodMode) */
#define SE64_COOP_RVA_IMMORTAL_MODE        UINT32_C(0x0319cdf7) /* uint8_t bImmortalMode (TIM) */
#define SE64_COOP_RVA_ESSENTIAL_GUARD      UINT32_C(0x02014e18) /* uint8_t bEssentialTakeNoDamage guard */
#define SE64_COOP_RVA_INVALID_REF_HANDLE   UINT32_C(0x020f7d9c) /* uint32_t g_invalidRefHandle */

#define SE64_COOP_VA_ACTOR_EQUIP_MGR       (SE64_WH_IMAGE_BASE + SE64_COOP_RVA_ACTOR_EQUIP_MGR)
#define SE64_COOP_VA_GOD_MODE              (SE64_WH_IMAGE_BASE + SE64_COOP_RVA_GOD_MODE)
#define SE64_COOP_VA_IMMORTAL_MODE         (SE64_WH_IMAGE_BASE + SE64_COOP_RVA_IMMORTAL_MODE)
#define SE64_COOP_VA_ESSENTIAL_GUARD       (SE64_WH_IMAGE_BASE + SE64_COOP_RVA_ESSENTIAL_GUARD)
#define SE64_COOP_VA_INVALID_REF_HANDLE    (SE64_WH_IMAGE_BASE + SE64_COOP_RVA_INVALID_REF_HANDLE)

/* ==============================================================================================
 * 2. Additional Verified Struct Offsets, VTable Slots & Bitmasks
 * ============================================================================================== */

/* TESForm::formFlags (+0x10) */
#define SE64_COOP_FORMFLAG_DELETED         UINT32_C(0x00000020) /* bit 5  */
#define SE64_COOP_FORMFLAG_PERSISTENT      UINT32_C(0x00000400) /* bit 10 */
#define SE64_COOP_FORMFLAG_DISABLED        UINT32_C(0x00000800) /* bit 11 */
#define SE64_COOP_FORMFLAG_IGNORED         UINT32_C(0x00004000) /* bit 14 */

/* ActorState1 (+0xc8) lifeState values ((s1 & 0x01e00000) >> 21) */
enum Se64CoopLifeState64 {
    SE64_COOP_LIFE_ALIVE          = 0u,
    SE64_COOP_LIFE_DYING          = 1u,
    SE64_COOP_LIFE_DEAD           = 2u,
    SE64_COOP_LIFE_RESTRAINED     = 6u, /* Actor::SetRestrained -> 0x00c00000 */
    SE64_COOP_LIFE_ESSENTIAL_DOWN = 7u, /* kEssentialDown       -> 0x00e00000 */
    SE64_COOP_LIFE_BLEEDOUT       = 8u, /* kBleedout            -> 0x01000000 */
    SE64_COOP_LIFE_DONT_MOVE      = 9u  /* Actor::SetDontMove   -> 0x01200000 */
};

/* ActorState2 (+0xcc) note: bit 3 (0x08) is HeadTracking (verified at 0x1409ebe50), NOT Ghost! */
#define SE64_COOP_AS2_HEAD_TRACKING        UINT32_C(0x00000008)

/* Actor::boolFlags2 (+0x204) */
#define SE64_COOP_BOOLFLAGS2_NO_STEALTH_METER UINT32_C(0x04000000) /* bit 26 (SetNotShowOnStealthMeter) */

/* AIProcess / MiddleHighProcessData / CachedValues */
#define SE64_COOP_OFF_MHPROC_ALPHA_MULT    0x2c8u /* float alphaMult (AIProcess::SetAlpha +2.0f if !fade) */
#define SE64_COOP_OFF_MHPROC_CUR_ALPHA     0x2ccu /* float currentAlpha */
#define SE64_COOP_OFF_CACHEDVALS_FLAGS     0x2cu  /* uint32_t cached flags */
#define SE64_COOP_CACHED_FLAG_GHOST        UINT32_C(0x00100000) /* bit 20 (Actor::SetGhost/IsGhost) */
#define SE64_COOP_EXTRA_TYPE_GHOST         0x1fu  /* ExtraGhost type byte */

/* PlayerCharacter specific */
#define SE64_COOP_OFF_PLAYER_AI_DRIVEN_B   0xbe2u /* uint8_t flags; bit 3 (0x08) = kAIDriven */
#define SE64_COOP_PLAYER_AI_DRIVEN_BIT     UINT8_C(0x08)

/* TESNPC (ActorBase, FormType 0x2b) -> TESActorBaseData (+0x30) */
#define SE64_COOP_OFF_ACTORBASE_DATA       0x30u  /* TESActorBaseData subobject */
#define SE64_COOP_OFF_ACTORBASE_FLAGS      0x08u  /* uint32_t flags (ActorBase + 0x38) */
#define SE64_COOP_ACTORBASE_FLAG_ESSENTIAL UINT32_C(0x00000002)
#define SE64_COOP_ACTORBASE_FLAG_PROTECTED UINT32_C(0x00000800)

/* Verified VTable Offsets on TESObjectREFR / Actor / PlayerCharacter */
#define SE64_COOP_VT_OFF_MARK_CHANGED      0x050u /* TESForm::MarkChanged(this, uint32_t flags) */
#define SE64_COOP_VT_OFF_SET_DELETE        0x118u /* TESObjectREFR/Actor::SetDelete(this, bool deleted) */
#define SE64_COOP_VT_OFF_REMOVE_ITEM       0x2b0u /* TESObjectREFR/Actor::RemoveItem(...) */
#define SE64_COOP_VT_OFF_ADD_TO_CONTAINER  0x2d0u /* TESObjectREFR/Actor::AddObjectToContainer(...) */
#define SE64_COOP_VT_OFF_DISABLE           0x448u /* TESObjectREFR/Actor::Disable(this) */
#define SE64_COOP_VT_OFF_UPDATE_ALPHA      0x700u /* Actor/PlayerCharacter::UpdateAlpha(this) */
#define SE64_COOP_VT_OFF_ANIM_NOTIFY       0x008u /* IAnimationGraphManagerHolder(+0x38)::NotifyAnimationGraph */

/* ==============================================================================================
 * 3. Verified Original-Engine Callable Entry Points (GOG 1.6.1179.0 RVAs & VAs)
 * ============================================================================================== */

/* 3.1 Anchor & Actor AI / Inert Control */
#define SE64_COOP_RVA_PAP_ACTOR_ENABLE_AI           UINT32_C(0x009f6d50)
#define SE64_COOP_RVA_FN_ACTOR_ENABLE_AI            UINT32_C(0x00678710) /* void (Actor*, bool) */
#define SE64_COOP_RVA_PAP_ACTOR_SET_GHOST           UINT32_C(0x009f7140)
#define SE64_COOP_RVA_FN_ACTOR_SET_GHOST            UINT32_C(0x00664f80) /* void (Actor*, bool) */
#define SE64_COOP_RVA_PAP_ACTOR_IS_GHOST            UINT32_C(0x009f6f40)
#define SE64_COOP_RVA_FN_ACTOR_IS_GHOST             UINT32_C(0x00664ec0) /* bool (Actor*) */
#define SE64_COOP_RVA_PAP_ACTOR_SET_ALPHA           UINT32_C(0x009ebaa0)
#define SE64_COOP_RVA_FN_AIPROC_SET_ALPHA           UINT32_C(0x007167c0) /* void (AIProcess*, float) */
#define SE64_COOP_RVA_FN_ACTOR_UPDATE_ALPHA         UINT32_C(0x006c3b50) /* void (Actor*) [vt+0x700] */
#define SE64_COOP_RVA_FN_PLAYER_UPDATE_ALPHA        UINT32_C(0x00736440) /* void (PlayerCharacter*) [vt+0x700] */
#define SE64_COOP_RVA_PAP_ACTOR_NO_STEALTH_METER    UINT32_C(0x009f7170)
#define SE64_COOP_RVA_FN_ACTOR_NO_STEALTH_METER     UINT32_C(0x0068fa80) /* void (Actor*, bool) */
#define SE64_COOP_RVA_PAP_ACTOR_SET_RESTRAINED      UINT32_C(0x009ec3c0)
#define SE64_COOP_RVA_FN_ACTOR_SET_RESTRAINED       UINT32_C(0x006772a0) /* void (Actor*, bool) */
#define SE64_COOP_RVA_PAP_ACTOR_SET_DONT_MOVE       UINT32_C(0x009ec400)
#define SE64_COOP_RVA_FN_ACTOR_SET_DONT_MOVE        UINT32_C(0x00677300) /* void (Actor*, bool) */
#define SE64_COOP_RVA_FN_ACTOR_SET_LIFE_STATE       UINT32_C(0x00682970) /* void (Actor*, uint32_t) */
#define SE64_COOP_RVA_FN_ACTOR_EVAL_PACKAGE         UINT32_C(0x006958b0) /* void (Actor*) */
#define SE64_COOP_RVA_PAP_GAME_SET_PLAYER_AI_DRIVEN UINT32_C(0x00a14220)
#define SE64_COOP_RVA_FN_PLAYER_SET_AI_DRIVEN       UINT32_C(0x00744fc0) /* void (PlayerCharacter*, bool) */
#define SE64_COOP_RVA_PAP_DEBUG_SET_GOD_MODE        UINT32_C(0x00a08f20)
#define SE64_COOP_RVA_FN_SET_GOD_MODE               UINT32_C(0x00739b30) /* void (bool) */
#define SE64_COOP_RVA_FN_GET_GOD_MODE               UINT32_C(0x00739b40) /* bool (void) */
#define SE64_COOP_RVA_FN_SET_IMMORTAL_MODE          UINT32_C(0x00739b50) /* void (bool) */
#define SE64_COOP_RVA_FN_GET_IMMORTAL_MODE          UINT32_C(0x00739b60) /* bool (void) */
#define SE64_COOP_RVA_FN_PLAYER_IS_INVULNERABLE     UINT32_C(0x00739b70) /* bool (MagicTarget* pl+0xa0) */
#define SE64_COOP_RVA_PAP_ACTORBASE_SET_ESSENTIAL   UINT32_C(0x00a27100)
#define SE64_COOP_RVA_PAP_ACTORBASE_SET_PROTECTED   UINT32_C(0x00a27170)
#define SE64_COOP_RVA_FN_ACTORBASE_SET_FLAG         UINT32_C(0x001d7a30) /* void (ActorBaseData*, u32, bool, bool) */
#define SE64_COOP_RVA_PAP_ACTOR_KILL                UINT32_C(0x009eab90)
#define SE64_COOP_RVA_PAP_ACTOR_KILL_SILENT         UINT32_C(0x009eab60)

/* 3.2 Transform / Teleport / Load-Door Following */
#define SE64_COOP_RVA_PAP_REFR_SET_POSITION         UINT32_C(0x00a32490)
#define SE64_COOP_RVA_FN_REFR_SET_POSITION          UINT32_C(0x002ea790) /* void (REFR*, const NiPoint3*) */
#define SE64_COOP_RVA_PAP_REFR_SET_ANGLE            UINT32_C(0x00a31b00)
#define SE64_COOP_RVA_FN_REFR_SET_ANGLE             UINT32_C(0x002ea4d0) /* void (REFR*, const NiPoint3*) */
#define SE64_COOP_RVA_PAP_REFR_MOVE_TO              UINT32_C(0x00a2f450)
#define SE64_COOP_RVA_FN_REFR_MOVETO_IMPL           UINT32_C(0x00a462c0) /* void (REFR*, const u32*, CELL*, WS*, pos*, rot*) */
#define SE64_COOP_RVA_FN_PLAYER_MOVE_TO             UINT32_C(0x007334e0) /* void (Player*, TeleportData*) */
#define SE64_COOP_RVA_FN_ACTOR_MOVE_TO              UINT32_C(0x00666b80) /* void (Actor*, pos*, f32 rotZ, 0.f, CELL*, WS*, bool) */

/* 3.3 Puppet Lifecycle & Sync */
#define SE64_COOP_RVA_PAP_REFR_PLACE_AT_ME          UINT32_C(0x00a2fe00)
#define SE64_COOP_RVA_PAP_REFR_PLACE_ACTOR_AT_ME    UINT32_C(0x00a301a0)
#define SE64_COOP_RVA_FN_CREATE_REF_AT_LOC          UINT32_C(0x001b6a40) /* u32* (DataHandler*, u32* outH, Base*, pos*, rot*, CELL*, WS*, existing*, prim*, unk*, bool persist, bool allow3d) */
#define SE64_COOP_RVA_PAP_REFR_DISABLE              UINT32_C(0x00a2e540)
#define SE64_COOP_RVA_PAP_REFR_DISABLE_NOWAIT       UINT32_C(0x00a2e570)
#define SE64_COOP_RVA_PAP_REFR_ENABLE               UINT32_C(0x00a2e720)
#define SE64_COOP_RVA_PAP_REFR_ENABLE_NOWAIT        UINT32_C(0x00a2e7e0)
#define SE64_COOP_RVA_PAP_REFR_DELETE               UINT32_C(0x00a2e390)
#define SE64_COOP_RVA_FN_REFR_DISABLE               UINT32_C(0x002ec610) /* void (REFR*) [vt+0x448] */
#define SE64_COOP_RVA_FN_ACTOR_DISABLE              UINT32_C(0x00664cf0) /* void (Actor*) [vt+0x448] */
#define SE64_COOP_RVA_FN_REFR_ENABLE                UINT32_C(0x002ec0e0) /* void (REFR*) */
#define SE64_COOP_RVA_FN_REFR_SET_DELETE            UINT32_C(0x002dd690) /* void (REFR*, bool) [vt+0x118] */
#define SE64_COOP_RVA_FN_ACTOR_SET_DELETE           UINT32_C(0x006805c0) /* void (Actor*, bool) [vt+0x118] */
#define SE64_COOP_RVA_PAP_REFR_ADD_ITEM             UINT32_C(0x00a2dbe0)
#define SE64_COOP_RVA_PAP_REFR_REMOVE_ITEM          UINT32_C(0x00a31360)
#define SE64_COOP_RVA_FN_REFR_ADD_TO_CONTAINER      UINT32_C(0x002e2200) /* void (REFR*, Obj*, Extra*, i32 count, REFR* from) */
#define SE64_COOP_RVA_FN_ACTOR_ADD_TO_CONTAINER     UINT32_C(0x0067b1c0) /* void (Actor*, Obj*, Extra*, i32 count, REFR* from) */
#define SE64_COOP_RVA_FN_REFR_REMOVE_ITEM           UINT32_C(0x002e1580) /* u32* (REFR*, u32* outH, Obj*, i32 cnt, u32 rsn, Extra*, REFR* moveTo, pos*, rot*) */
#define SE64_COOP_RVA_FN_ACTOR_REMOVE_ITEM          UINT32_C(0x00694a30) /* u32* (Actor*, u32* outH, Obj*, i32 cnt, u32 rsn, Extra*, REFR* moveTo, pos*, rot*) */
#define SE64_COOP_RVA_PAP_ACTOR_EQUIP_ITEM          UINT32_C(0x009e98e0)
#define SE64_COOP_RVA_PAP_ACTOR_UNEQUIP_ITEM        UINT32_C(0x009ece00)
#define SE64_COOP_RVA_FN_EQUIP_OBJECT               UINT32_C(0x006cba50) /* void (EquipMgr*, Actor*, Obj*, Extra*, u32 cnt, Slot*, bool q, bool force, bool snd, bool apply) */
#define SE64_COOP_RVA_FN_UNEQUIP_OBJECT             UINT32_C(0x006cc240) /* bool (EquipMgr*, Actor*, Obj*, Extra*, u32 cnt, Slot*, bool q, bool force, bool snd, bool apply, Slot* repl) */
#define SE64_COOP_RVA_PAP_QUEST_SET_STAGE           UINT32_C(0x00a48aa0)
#define SE64_COOP_RVA_FN_QUEST_SET_STAGE            UINT32_C(0x003c9e40) /* bool (TESQuest*, uint16_t stage) */

/* 3.4 Bonus: Animation Graph & SaveLoadManager */
#define SE64_COOP_RVA_PAP_DEBUG_SEND_ANIM_EVENT     UINT32_C(0x00a08ec0)
#define SE64_COOP_RVA_FN_NOTIFY_ANIM_GRAPH          UINT32_C(0x0054c590) /* bool (IAnimGraphMgrHolder* +0x38, const BSFixedString*) */
#define SE64_COOP_RVA_FN_ACTOR_NOTIFY_ANIM_THUNK    UINT32_C(0x006a5820) /* tail-jumps to 0x14054c590 */
#define SE64_COOP_RVA_FN_SET_GRAPH_VAR_FLOAT        UINT32_C(0x0054b910) /* bool (IAnimGraphMgrHolder*, const BSFixedString*, float) */
#define SE64_COOP_RVA_FN_SET_GRAPH_VAR_INT          UINT32_C(0x0054b8f0) /* bool (IAnimGraphMgrHolder*, const BSFixedString*, int32_t) */
#define SE64_COOP_RVA_FN_SET_GRAPH_VAR_BOOL         UINT32_C(0x0054b8d0) /* bool (IAnimGraphMgrHolder*, const BSFixedString*, bool) */
#define SE64_COOP_RVA_FN_BSFIXEDSTRING_CTOR         UINT32_C(0x00cee0a0) /* BSFixedString* (BSFixedString*, const char*) */
#define SE64_COOP_RVA_FN_BSFIXEDSTRING_DTOR         UINT32_C(0x00cee160) /* void (BSFixedString*) */
#define SE64_COOP_RVA_FN_TESFORM_GET_NAME           UINT32_C(0x001e2bd0) /* const char* (TESForm*) */

/* Convenience VA macros */
#define SE64_COOP_VA(rva)                           (SE64_WH_IMAGE_BASE + (uint64_t)(rva))

/* ==============================================================================================
 * 4. Fail-Closed 80-Pin SHA-256 Code Verification Table (Zero PE Bytes Embedded)
 * ============================================================================================== */
static const Se64WhCodePin64 SE64_COOP_HOOK_PINS64[] = {
    /* 1. Anchor & Actor AI / Inert Control (33 pins) */
    { UINT64_C(0x1409f6d50),  12u, "6ea7e5e4d3dc7e3cb7a28b1db8ac17c8bcacbe2c9c6d434beeeea69a34e5752d", "Papyrus_Actor_EnableAI" },
    { UINT64_C(0x140678710), 148u, "f1416ddd76f1d31d55665727120fb76b5dc842a43a2d5bbfbd2e65881058ad56", "Actor_EnableAI" },
    { UINT64_C(0x1409f7140),  12u, "785fc73ff1062ec80f698d739c52a66458d4db3704e269de3f13167b61566a2d", "Papyrus_Actor_SetGhost" },
    { UINT64_C(0x140664f80), 197u, "95a6af2b20bc7a175218faaab69faaf8a138e41bde4d4956501478c13a908706", "Actor_SetGhost" },
    { UINT64_C(0x1409f6f40),   8u, "9f7b147016b7410bd8a97758dec27976835f412bd4dc5c5c5b3dec118fdf7dda", "Papyrus_Actor_IsGhost" },
    { UINT64_C(0x140664ec0), 175u, "a8c095863b1a9a41e2e321d40950987cdb5119432b3194161522be00a59bbd67", "Actor_IsGhost" },
    { UINT64_C(0x1409ebaa0), 111u, "c324b52da69a0206f087d8e6c8931f0519022b9c46739a2967df645daed0829d", "Papyrus_Actor_SetAlpha" },
    { UINT64_C(0x1407167c0),  18u, "8a227fdfc56e98b9d53b5c451cc67399b92b5901b660a9e7ed21826bfa375a7d", "AIProcess_SetAlpha" },
    { UINT64_C(0x1406c3b50),  35u, "4a3daa64fce1765bea14c60b7176605653bddc0753f73505707706104074c99c", "Actor_UpdateAlpha_vt700" },
    { UINT64_C(0x140736440),  56u, "b80c24a770ac7c31c88c344d9ffa9f867ca5f9afa4a444099bc75a14fddec4c6", "Player_UpdateAlpha_vt700" },
    { UINT64_C(0x1409f7170),  12u, "f8a14fb4c06b4a78520c2a437321fe4af463850ce863c01157d6dd20156600d6", "Papyrus_Actor_SetNotShowOnStealthMeter" },
    { UINT64_C(0x14068fa80),  33u, "5e62366acebfb87e200f8e9e91cdd7e1753ff8490f48d2d9b11aebbc30674678", "Actor_SetNotShowOnStealthMeter" },
    { UINT64_C(0x1409ec3c0),  52u, "425071d11245cc343e3432e9c9e497ec99d81a7f658aedcdf9b7763baa316d2c", "Papyrus_Actor_SetRestrained" },
    { UINT64_C(0x1406772a0),  80u, "b0edcb3035f529e9a5ac81120c7564bbc6eb0bc4effa361b20aa96ebfe85c540", "Actor_SetRestrained" },
    { UINT64_C(0x1409ec400),  52u, "5c6bce3817e5529bdf19195176678385a9dc8dd4808cdab07c11a2134acbe863", "Papyrus_Actor_SetDontMove" },
    { UINT64_C(0x140677300),  80u, "0a19242804c786b5c1e641fca6df3d3f63644a4b1c16212139b64b92dce16c9c", "Actor_SetDontMove" },
    { UINT64_C(0x140682970), 128u, "59889805796729e9b3e26ff89d9a9b444ac6635f89c05ef91d2384e3f5c21233", "Actor_SetLifeState_prolog" },
    { UINT64_C(0x1406958b0),  87u, "5538fb30fa1696109410908f2b43c10d7750b2698d8a52e82406aae45f2f165f", "Actor_EvaluatePackage_StopMoving" },
    { UINT64_C(0x140a14220),  16u, "fc5e8ba38223317ab069fd9c412f3433d75adc9c5f0d6978c7bc82ed74123082", "Papyrus_Game_SetPlayerAIDriven" },
    { UINT64_C(0x140744fc0), 104u, "feae76d6d7ae096c40d584053b51ebedb2ec34906786754980fd0c96308499f4", "PlayerCharacter_SetAIDriven" },
    { UINT64_C(0x140a08f20),   9u, "651255c0bc477afc296437c84680d8f30f3fd781005b1966a8dea9ebc158f919", "Papyrus_Debug_SetGodMode" },
    { UINT64_C(0x140739b30),   7u, "27e145452d49cf3184bd08291bc8519056f331ff89be1c7c6ef69f64c13c5d2b", "Global_SetGodMode" },
    { UINT64_C(0x140739b40),   8u, "b958bc0088abc810a065c24b654e5574d0c0937c4e73422981382a4b22baaef2", "Global_GetGodMode" },
    { UINT64_C(0x140739b50),   7u, "340c04bea3d541af0654f46bf51be44dc4e7332a1f46e6b0902097a996643c0c", "Global_SetImmortalMode" },
    { UINT64_C(0x140739b60),   8u, "6476c9d76c60b9ff484c8b10006c2bc922f0736b94a6d459592f02df6f0fb5ab", "Global_GetImmortalMode" },
    { UINT64_C(0x140739b70),  41u, "30f3ed317c2dc58e860ea082007771ea5e9be92e361282b03fe90aade9298e69", "Player_IsInvulnerable" },
    { UINT64_C(0x140a27100),  72u, "a419b8f639ddbf9334fb4f6d9746d002d268c5df8bc27b3e9d341f10da763783", "Papyrus_ActorBase_SetEssential" },
    { UINT64_C(0x140a27170),  71u, "8939c4bd2fe40d6a862870e41678989b9642526872b1e0044a0dc6e9ca1598ce", "Papyrus_ActorBase_SetProtected" },
    { UINT64_C(0x1401d7a30),  64u, "712ccd9117c0c8c705f368f821c035c5e08c1879b924ec6202efe6ba5c820f88", "TESActorBaseData_SetFlag_prolog" },
    { UINT64_C(0x1409f6f10),  13u, "1e55579ecd198eb9dd5e9131f76c3e00736bb06d02e12c815887ba6e6e28fa8d", "Papyrus_Actor_IsEssential" },
    { UINT64_C(0x1409ea740),  41u, "9bd82168f9d638e7805b97230e7afcd050c5dc889042bc31b640d27d012e5869", "Papyrus_Actor_IsBleedingOut" },
    { UINT64_C(0x1409eab90),  36u, "1e4a2a20e0c00b023b884c99a805572f2d55d2725614f1a92bb4c7cabaa04e6a", "Papyrus_Actor_Kill" },
    { UINT64_C(0x1409eab60),  36u, "dc2639590a7440319499a58dba9d2e7477dd13e7090fc3bee5d9dc18cecdebf8", "Papyrus_Actor_KillSilent" },

    /* 2. Transform / Teleport / Load-Door Following (10 pins) */
    { UINT64_C(0x140a32490), 128u, "299cf65a1d46872c8d653cc02c9ef270ebaa4998cb4e0c248c3a0b437518976f", "Papyrus_REFR_SetPosition_prolog" },
    { UINT64_C(0x1402ea790), 270u, "70e7cf382493f931deaa9d5fb2ed19ec119657d2960f0edfd4316fc13ff857a2", "TESObjectREFR_SetPosition" },
    { UINT64_C(0x140a31b00), 128u, "a37d4afd08f4f56cadb0ff49f1e35528dda36aa4f04bfa31d575344035909544", "Papyrus_REFR_SetAngle_prolog" },
    { UINT64_C(0x1402ea4d0), 231u, "718fc8ef3ad86d9f102cf1d1348794ef0dfcaf598d70473259c7a559e0bb1c73", "TESObjectREFR_SetAngle" },
    { UINT64_C(0x140a2f450), 128u, "16633f24324b43112274f191710d32c14fc79eb68da6d3a7c78867c4ca06ee67", "Papyrus_REFR_MoveTo_prolog" },
    { UINT64_C(0x140a2bf90), 128u, "8d0d83a47e073f846d87eeb3ff682ac1d1d1068d1387ab851031dd3a37c26797", "SetPositionTask_Run_prolog" },
    { UINT64_C(0x140a2adb0), 128u, "7a08698b837fd29850d765967f3fc5ff3dd0a0fb2f3854de6af1f7ae8d4c6863", "MoveToTask_Run_prolog" },
    { UINT64_C(0x140a462c0), 256u, "27b70f0a560b51da02565ee0e2deae9b951bd141160b9a33353176e5416af22d", "TESObjectREFR_MoveTo_Impl_prolog" },
    { UINT64_C(0x1407334e0),  64u, "f0b71e886273e5f0a68c7e091feac747e9b538185aa1c3ed1b09f7f929a8e73a", "PlayerCharacter_MoveTo_prolog" },
    { UINT64_C(0x140666b80),  64u, "4bb417550ef52845ce7aa04cdc8e00095e43133cc0d18614a9fc7cf6fc5753be", "Actor_MoveTo_prolog" },

    /* 3. Puppet Lifecycle & Sync (25 pins) */
    { UINT64_C(0x140a2fe00), 128u, "3c9f8a15c829119ea230c577766553b6733dd93b5b79ce9fcd5f2b67debff3aa", "Papyrus_REFR_PlaceAtMe_prolog" },
    { UINT64_C(0x140a301a0), 128u, "c61681339610ba8486a8efbc5bc8eb6ab0a0f83e36e85f07d5f66b05f434c155", "Papyrus_REFR_PlaceActorAtMe_prolog" },
    { UINT64_C(0x1401b6a40), 256u, "c3f40a42c645bb8716b5da4b0ad2eee27b469148eedddf55f6a373596ea89507", "TESDataHandler_CreateRefAtLoc_prolog" },
    { UINT64_C(0x140a2e540),  37u, "32821851c7140eed2803d41a63a45a17c31111d7ed9fed690aa14879fc0c7a4e", "Papyrus_REFR_Disable" },
    { UINT64_C(0x140a2e570),  37u, "18e56cdbd849ea6355c50700d8517c9cd37eb63bd79ec952758bd9dea374ea90", "Papyrus_REFR_DisableNoWait" },
    { UINT64_C(0x140a2e720),  37u, "265ed50acb92baf41f60fa1737a9c33f8db88a899106390557bb53887fe6bafe", "Papyrus_REFR_Enable" },
    { UINT64_C(0x140a2e7e0),  37u, "af0780fbead552ade9e64c4fa3a023026da5168ba9d6cce37f98fe42a55ead33", "Papyrus_REFR_EnableNoWait" },
    { UINT64_C(0x140a2e390), 128u, "978bfb4cef0cfe3b65aa4145dc5484f7c8c2c24f13e7ae329598d2cba3f0111a", "Papyrus_REFR_Delete_prolog" },
    { UINT64_C(0x1402ec610),  64u, "7b73b90eb4a4326c954e82816e3ebe1d3f415f95d868007f160ea3266cd3542e", "TESObjectREFR_Disable_vt448_prolog" },
    { UINT64_C(0x140664cf0),  64u, "1dae9f2160f62f4dd94dfc808aa6bf663fe6ad2de57212e16c94610f545741c6", "Actor_Disable_vt448_prolog" },
    { UINT64_C(0x1402ec0e0),  96u, "fbfb4ed6579fe85a89beceece160f10064573abbe12e6227270e30428903af55", "TESObjectREFR_Enable_prolog" },
    { UINT64_C(0x1402dd690), 129u, "fed0a82e63c5e0813a2b997f49fbf0f921ae7e9930401038e7c207bec213f64f", "TESObjectREFR_SetDelete_vt118" },
    { UINT64_C(0x1406805c0),  51u, "257cf1af104c2d679e1ffaac0fd8464e630c3fabcad8c7acef43bb040141c9fe", "Actor_SetDelete_vt118" },
    { UINT64_C(0x140a2dbe0), 128u, "cc64a9c1bbf344027513a4cf1d5f4dddd8770ca1424dd71ca38ea2449f8c54a4", "Papyrus_REFR_AddItem_prolog" },
    { UINT64_C(0x140a31360), 128u, "354f616e28353c41da1ecb9573eba3ce856fa143930a97d26ab712d51b180e8b", "Papyrus_REFR_RemoveItem_prolog" },
    { UINT64_C(0x1402e2200),  64u, "ce2dfe54c736a12f56badf53313f4e4086f98214ddef6e61481784cfa12481fd", "REFR_AddObjectToContainer_vt2d0" },
    { UINT64_C(0x14067b1c0),  64u, "826d4aed79328c3de0c8b5be4385930e9adb6a4403b65a6133cde96ff90ea4b7", "Actor_AddObjectToContainer_vt2d0" },
    { UINT64_C(0x1402e1580),  64u, "3e8c13494c8864ff578b6ffd72e8ddffd21027674ed5c0d2f02558622d44acc8", "REFR_RemoveItem_vt2b0" },
    { UINT64_C(0x140694a30),  64u, "0c1073a93cf5181b1c2dd7b3d67215b62cce16e815f82bdd355c047aa92d7f93", "Actor_RemoveItem_vt2b0" },
    { UINT64_C(0x1409e98e0), 128u, "60b242102114d865f3b96f727c6e50447a651d3ca1fcf0cd03d86fed5d4838ae", "Papyrus_Actor_EquipItem_prolog" },
    { UINT64_C(0x1409ece00), 128u, "dd9c5d9635ab9f42e8bb6c75976bbedbaf46510941c06dde3493e41105d40063", "Papyrus_Actor_UnequipItem_prolog" },
    { UINT64_C(0x1406cba50), 128u, "e57bc66fdd19bdf65dbaf7676cdec6b5e3ed93a9c4436cf47f85b671a7dcb3ef", "ActorEquipManager_EquipObject_prolog" },
    { UINT64_C(0x1406cc240), 128u, "bd5195744916d5a675579704cb931d59e56947e9d2a6c662e2a5bbb4dc2632ea", "ActorEquipManager_UnequipObject_prolog" },
    { UINT64_C(0x140a48aa0), 128u, "bbc4a802eb3f9e2c6af666046eac46ef8c5f47f29738f86899f1247639713ac6", "Papyrus_Quest_SetCurrentStageID_prolog" },
    { UINT64_C(0x1403c9e40),  79u, "a97d18ceb2fd8d01bfd682d5b44b508278fcd3646c3bd938a99739fece6fd3ee", "TESQuest_SetStage" },

    /* 4. Bonus: Singletons, Animation Graph & SaveLoadManager (12 pins) */
    { UINT64_C(0x140a0e680),   8u, "827b20d7a13f1329472c0d09b0bec6c469d4a66ee751e4a5139eba1e1bb01454", "Papyrus_Game_GetPlayer" },
    { UINT64_C(0x140a08ec0),  70u, "ab3f5db2f69edd81d571841fd705e6d76cdbe7f358134664fd0b5cb87aaf3cbe", "Papyrus_Debug_SendAnimationEvent" },
    { UINT64_C(0x14054c590), 118u, "62989c9a9c632f0465dcb25406ee1458849be9bfb8a3dd1c8793d01ac1061513", "IAnimGraphMgrHolder_NotifyAnimGraph" },
    { UINT64_C(0x1406a5820),   5u, "b9c8c9aa41a2f4691702632b90ae12e93f3f93ed4b5a225f552d9252d62d27d8", "Actor_NotifyAnimGraph_thunk" },
    { UINT64_C(0x14054b910),  32u, "f5f93e9591bd7dde36951d00bec55de0d0d59fc72519178881d5cdf62cbc77c0", "IAnimGraphMgrHolder_SetVarFloat_prolog" },
    { UINT64_C(0x14054b8f0),  32u, "f4f16a1f35a440927c811ce060ca5e21efde5efd87eb955d9c3a65b51f9ba4b5", "IAnimGraphMgrHolder_SetVarInt_prolog" },
    { UINT64_C(0x14054b8d0),  32u, "d99ea571482eef9c02dbd344431b377fb178841d3f7418a59e626c9f293c6dd1", "IAnimGraphMgrHolder_SetVarBool_prolog" },
    { UINT64_C(0x140cee0a0),  32u, "1abe59d77924e5d27ac8559e1b347069017cc8dff8b7e06f7c2aeef0a212be1f", "BSFixedString_ctor_prolog" },
    { UINT64_C(0x140cee160),  32u, "5188c61c3ddc16a736ad2e93c42d731622a053f59b725300bb65ecc61ac477b6", "BSFixedString_dtor_prolog" },
    { UINT64_C(0x140611fa0), 128u, "8306f22c8163bc51a33de322fda191c0e43ec9fe95a44d847b47cc3e113152e6", "BGSSaveLoadManager_Save_Impl_prolog" },
    { UINT64_C(0x1406126e0), 128u, "0ed883096b8f4980c919c7033c5ad886728b9a88a6c77f60b0581f5d4f831c13", "BGSSaveLoadManager_Load_prolog" },
    { UINT64_C(0x140617560), 128u, "8ecacadec08f1a9a3792080751be1c5faffd67564e9d106b8617627ad0162843", "BGSSaveLoadManager_Load_Impl_prolog" },
};

#define SE64_COOP_HOOK_PIN_COUNT \
    (sizeof(SE64_COOP_HOOK_PINS64) / sizeof(SE64_COOP_HOOK_PINS64[0]))

static inline int se64_coop_hooks_verify_pins(SeCpu *c, size_t *failed_index_out) {
    return se64_wh_verify_pin_table64(
        c, SE64_COOP_HOOK_PINS64, SE64_COOP_HOOK_PIN_COUNT, failed_index_out
    );
}

/* ==============================================================================================
 * 5. Typed Win64 Guest-Call Descriptor Registry
 * ============================================================================================== */
typedef enum Se64CoopHookCategory64 {
    SE64_COOP_CAT_ACTOR_CONTROL = 1,
    SE64_COOP_CAT_TRANSFORM     = 2,
    SE64_COOP_CAT_PUPPET_SYNC   = 3,
    SE64_COOP_CAT_ANIM_SAVELOAD = 4
} Se64CoopHookCategory64;

typedef struct Se64CoopCallDesc64 {
    uint64_t               va;
    uint8_t                arg_count;
    uint8_t                float_arg_mask; /* bit i = arg i passed in XMMi (i in 0..3) */
    uint8_t                returns_value;  /* 1 if RAX/AL return value is meaningful */
    Se64CoopHookCategory64 category;
    const char            *name;
    const char            *abi_notes;
} Se64CoopCallDesc64;

static const Se64CoopCallDesc64 SE64_COOP_CALL_DESCS64[] = {
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_ENABLE_AI),        2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::EnableAI",                  "void(RCX=Actor*, DL=bool enable)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_GHOST),        2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::SetGhost",                  "void(RCX=Actor*, DL=bool ghost)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_IS_GHOST),         1u, 0x0u, 1u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::IsGhost",                   "bool AL(RCX=Actor*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_AIPROC_SET_ALPHA),       2u, 0x2u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "AIProcess::SetAlpha",              "void(RCX=AIProcess*, XMM1=float alpha+(fade?0:2))" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_UPDATE_ALPHA),     1u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::UpdateAlpha",               "void(RCX=Actor*) [vtable+0x700]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_PLAYER_UPDATE_ALPHA),    1u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "PlayerCharacter::UpdateAlpha",     "void(RCX=PlayerCharacter*) [vtable+0x700]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_NO_STEALTH_METER), 2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::SetNotShowOnStealthMeter",  "void(RCX=Actor*, DL=bool hide)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_RESTRAINED),   2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::SetRestrained",             "void(RCX=Actor*, DL=bool restrained)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_DONT_MOVE),    2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::SetDontMove",               "void(RCX=Actor*, DL=bool dontMove)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_LIFE_STATE),   2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Actor::SetLifeState",              "void(RCX=Actor*, EDX=lifeState)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_PLAYER_SET_AI_DRIVEN),   2u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "PlayerCharacter::SetAIDriven",     "void(RCX=Player*, DL=bool aiDriven)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_SET_GOD_MODE),           1u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Debug::SetGodMode_Impl",           "void(CL=bool godMode)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_SET_IMMORTAL_MODE),      1u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "Debug::SetImmortalMode_Impl",      "void(CL=bool immortal)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTORBASE_SET_FLAG),     4u, 0x0u, 0u, SE64_COOP_CAT_ACTOR_CONTROL, "TESActorBaseData::SetFlag",        "void(RCX=Base+0x30, EDX=mask, R8B=set, R9B=mark)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_SET_POSITION),      2u, 0x0u, 0u, SE64_COOP_CAT_TRANSFORM,     "TESObjectREFR::SetPosition",       "void(RCX=REFR*, RDX=const NiPoint3*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_SET_ANGLE),         2u, 0x0u, 0u, SE64_COOP_CAT_TRANSFORM,     "TESObjectREFR::SetAngle",          "void(RCX=REFR*, RDX=const NiPoint3*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_MOVETO_IMPL),       6u, 0x0u, 0u, SE64_COOP_CAT_TRANSFORM,     "TESObjectREFR::MoveTo_Impl",       "void(RCX=REFR*, RDX=const u32* tgtH, R8=CELL*, R9=WS*, [rsp+20]=pos*, [rsp+28]=rot*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_PLAYER_MOVE_TO),         2u, 0x0u, 0u, SE64_COOP_CAT_TRANSFORM,     "PlayerCharacter::MoveTo",          "void(RCX=Player*, RDX=TeleportData*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_MOVE_TO),          7u, 0xCu, 0u, SE64_COOP_CAT_TRANSFORM,     "Actor::MoveTo",                    "void(RCX=Actor*, RDX=pos*, XMM2=rotZ, XMM3=0, [rsp+20]=CELL*, [rsp+28]=WS*, [rsp+30]=bool)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_CREATE_REF_AT_LOC),     12u, 0x0u, 1u, SE64_COOP_CAT_PUPPET_SYNC,   "TESDataHandler::CreateRefAtLoc",   "u32*(RCX=DH*, RDX=u32* outH, R8=Base*, R9=pos*, +20=rot*, +28=CELL*, +30=WS*, +38=ref*, +40=0, +48=0, +50=persist, +58=allow3d)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_DISABLE),           1u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "TESObjectREFR::Disable",           "void(RCX=REFR*) [vtable+0x448]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_DISABLE),          1u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "Actor::Disable",                   "void(RCX=Actor*) [vtable+0x448]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_ENABLE),            1u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "TESObjectREFR::Enable",            "void(RCX=REFR*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_SET_DELETE),        2u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "TESObjectREFR::SetDelete",         "void(RCX=REFR*, DL=bool del) [vtable+0x118]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_DELETE),       2u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "Actor::SetDelete",                 "void(RCX=Actor*, DL=bool del) [vtable+0x118]" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_ADD_TO_CONTAINER),  5u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "TESObjectREFR::AddObjectToCont",   "void(RCX=REFR*, RDX=Obj*, R8=Extra*, R9D=cnt, [rsp+20]=fromREFR*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_ADD_TO_CONTAINER), 5u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "Actor::AddObjectToContainer",      "void(RCX=Actor*, RDX=Obj*, R8=Extra*, R9D=cnt, [rsp+20]=fromREFR*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_REMOVE_ITEM),       9u, 0x0u, 1u, SE64_COOP_CAT_PUPPET_SYNC,   "TESObjectREFR::RemoveItem",        "u32*(RCX=REFR*, RDX=outH*, R8=Obj*, R9D=cnt, +20=rsn, +28=Extra*, +30=toREFR*, +38=loc*, +40=rot*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_REMOVE_ITEM),      9u, 0x0u, 1u, SE64_COOP_CAT_PUPPET_SYNC,   "Actor::RemoveItem",                "u32*(RCX=Actor*, RDX=outH*, R8=Obj*, R9D=cnt, +20=rsn, +28=Extra*, +30=toREFR*, +38=loc*, +40=rot*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_EQUIP_OBJECT),          10u, 0x0u, 0u, SE64_COOP_CAT_PUPPET_SYNC,   "ActorEquipManager::EquipObject",   "void(RCX=Mgr*, RDX=Actor*, R8=Obj*, R9=Extra*, +20=cnt, +28=Slot*, +30=q, +38=force, +40=snd, +48=now)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_UNEQUIP_OBJECT),        11u, 0x0u, 1u, SE64_COOP_CAT_PUPPET_SYNC,   "ActorEquipManager::UnequipObject", "bool(RCX=Mgr*, RDX=Actor*, R8=Obj*, R9=Extra*, +20=cnt, +28=Slot*, +30=q, +38=force, +40=snd, +48=now, +50=repl)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_QUEST_SET_STAGE),        2u, 0x0u, 1u, SE64_COOP_CAT_PUPPET_SYNC,   "TESQuest::SetStage",               "bool AL(RCX=TESQuest*, DX=uint16_t stage)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_NOTIFY_ANIM_GRAPH),      2u, 0x0u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "IAnimGraphMgrHolder::NotifyGraph", "bool AL(RCX=REFR+0x38, RDX=const BSFixedString*)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_SET_GRAPH_VAR_FLOAT),    3u, 0x4u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "IAnimGraphMgrHolder::SetVarFloat", "bool AL(RCX=REFR+0x38, RDX=const BSFixedString*, XMM2=float)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_SET_GRAPH_VAR_INT),      3u, 0x0u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "IAnimGraphMgrHolder::SetVarInt",   "bool AL(RCX=REFR+0x38, RDX=const BSFixedString*, R8D=int32_t)" },
    { SE64_COOP_VA(SE64_COOP_RVA_FN_SET_GRAPH_VAR_BOOL),     3u, 0x0u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "IAnimGraphMgrHolder::SetVarBool",  "bool AL(RCX=REFR+0x38, RDX=const BSFixedString*, R8B=bool)" },
    { SE64_COOP_VA(SE64_WH_RVA_FN_SLM_SAVE_IMPL),            4u, 0x0u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "BGSSaveLoadManager::Save_Impl",    "bool AL(RCX=SLM*, EDX=dev, R8D=stats, R9=const char* name)" },
    { SE64_COOP_VA(SE64_WH_RVA_FN_SLM_LOAD),                 5u, 0x0u, 1u, SE64_COOP_CAT_ANIM_SAVELOAD, "BGSSaveLoadManager::Load",         "bool AL(RCX=SLM*, RDX=name, R8D=dev, R9D=stats, [rsp+20]=bool check)" },
};

#define SE64_COOP_CALL_DESC_COUNT \
    (sizeof(SE64_COOP_CALL_DESCS64) / sizeof(SE64_COOP_CALL_DESCS64[0]))

static inline size_t se64_coop_hook_desc_count(void) {
    return SE64_COOP_CALL_DESC_COUNT;
}

static inline const Se64CoopCallDesc64 *se64_coop_hook_desc_get(size_t index) {
    if (index >= SE64_COOP_CALL_DESC_COUNT) return NULL;
    return &SE64_COOP_CALL_DESCS64[index];
}

/* ==============================================================================================
 * 6. Safe Guest-Memory Write Primitives & Verified In-Memory Actor Flag Helpers
 * ============================================================================================== */
static inline int se64_coop_try_store_raw64(SeCpu *c, uint64_t va, unsigned n, uint64_t val) {
    if (!c || c->error != SE_OK || !va || !n || n > 8u) return 0;
    if (va > UINT64_MAX - (uint64_t)n) return 0;
    se_store(c, va, val, n);
    if (c->error != SE_OK) {
        c->error = SE_OK;
        return 0;
    }
    return 1;
}

static inline int se64_coop_try_store_u8(SeCpu *c, uint64_t va, uint8_t val) {
    return se64_coop_try_store_raw64(c, va, 1u, (uint64_t)val);
}

static inline int se64_coop_try_store_u32(SeCpu *c, uint64_t va, uint32_t val) {
    return se64_coop_try_store_raw64(c, va, 4u, (uint64_t)val);
}

static inline int se64_coop_try_store_u64(SeCpu *c, uint64_t va, uint64_t val) {
    return se64_coop_try_store_raw64(c, va, 8u, val);
}

static inline int se64_coop_try_store_f32(SeCpu *c, uint64_t va, float val) {
    uint32_t bits = 0u;
    memcpy(&bits, &val, 4u);
    return se64_coop_try_store_u32(c, va, bits);
}

/* Verify that actor_va points to a readable ACHR (FormType == 0x3e). */
static inline int se64_coop_validate_actor64(SeCpu *c, uint64_t actor_va) {
    if (!c || c->error != SE_OK || !actor_va) return SE64_WH_ERR_ARG;
    uint8_t ftype = 0u;
    if (!se64_wh_try_load_u8(c, actor_va + SE64_WH_OFF_FORM_TYPE, &ftype))
        return SE64_WH_ERR_MEMORY;
    if (ftype != SE64_WH_FORMTYPE_ACHR) return SE64_WH_ERR_BAD_TYPE;
    return SE64_WH_OK;
}

typedef struct Se64CoopActorFlags64 {
    uint32_t form_id;
    uint32_t form_flags;
    uint32_t actor_state1;
    uint32_t actor_state2;
    uint32_t bool_bits;
    uint32_t bool_flags2;
    uint32_t cached_flags;
    uint8_t  has_cached_flags;
    uint8_t  has_alpha;
    float    alpha_mult;
    float    current_alpha;
    uint8_t  life_state;
    uint8_t  ai_enabled;
    uint8_t  essential;
    uint8_t  no_stealth_meter;
    uint8_t  ghost_cached;
    uint8_t  disabled;
    uint8_t  deleted;
} Se64CoopActorFlags64;

static inline int se64_coop_actor_read_flags(
    SeCpu *c, uint64_t actor_va, Se64CoopActorFlags64 *out
) {
    if (!out) return SE64_WH_ERR_ARG;
    memset(out, 0, sizeof(*out));
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;

    Se64CoopActorFlags64 tmp;
    memset(&tmp, 0, sizeof(tmp));
    uint64_t proc_va = 0u;
    if (!se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_FORM_ID, &tmp.form_id) ||
        !se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_FORM_FLAGS, &tmp.form_flags) ||
        !se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_STATE1, &tmp.actor_state1) ||
        !se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_STATE2, &tmp.actor_state2) ||
        !se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_BITS, &tmp.bool_bits) ||
        !se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, &tmp.bool_flags2) ||
        !se64_wh_try_load_u64(c, actor_va + SE64_WH_OFF_ACTOR_CURRENT_PROC, &proc_va)) {
        return SE64_WH_ERR_MEMORY;
    }

    tmp.life_state       = (uint8_t)((tmp.actor_state1 & SE64_WH_AS1_LIFESTATE_MASK) >> 21);
    tmp.ai_enabled       = (tmp.bool_bits & SE64_WH_BOOLBITS_AI_ENABLED) ? 1u : 0u;
    tmp.essential        = (tmp.bool_flags2 & SE64_WH_BOOLFLAGS2_ESSENTIAL) ? 1u : 0u;
    tmp.no_stealth_meter = (tmp.bool_flags2 & SE64_COOP_BOOLFLAGS2_NO_STEALTH_METER) ? 1u : 0u;
    tmp.disabled         = (tmp.form_flags & SE64_COOP_FORMFLAG_DISABLED) ? 1u : 0u;
    tmp.deleted          = (tmp.form_flags & SE64_COOP_FORMFLAG_DELETED) ? 1u : 0u;

    if (proc_va) {
        uint64_t cached_va = 0u, mh_va = 0u;
        if (se64_wh_try_load_u64(c, proc_va + SE64_WH_OFF_AIPROC_CACHED_AVS, &cached_va) &&
            cached_va != 0u &&
            se64_wh_try_load_u32(c, cached_va + SE64_COOP_OFF_CACHEDVALS_FLAGS, &tmp.cached_flags)) {
            tmp.has_cached_flags = 1u;
            tmp.ghost_cached = (tmp.cached_flags & SE64_COOP_CACHED_FLAG_GHOST) ? 1u : 0u;
        }
        if (se64_wh_try_load_u64(c, proc_va + SE64_WH_OFF_AIPROC_MIDDLE_HIGH, &mh_va) &&
            mh_va != 0u &&
            se64_wh_try_load_f32(c, mh_va + SE64_COOP_OFF_MHPROC_ALPHA_MULT, &tmp.alpha_mult) &&
            se64_wh_try_load_f32(c, mh_va + SE64_COOP_OFF_MHPROC_CUR_ALPHA, &tmp.current_alpha)) {
            tmp.has_alpha = 1u;
        }
    }

    *out = tmp;
    return SE64_WH_OK;
}

static inline int se64_coop_actor_set_ai_bit(SeCpu *c, uint64_t actor_va, int enable) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    uint32_t bits = 0u;
    if (!se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_BITS, &bits))
        return SE64_WH_ERR_MEMORY;
    if (enable) bits |= SE64_WH_BOOLBITS_AI_ENABLED;
    else        bits &= ~SE64_WH_BOOLBITS_AI_ENABLED;
    if (!se64_coop_try_store_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_BITS, bits))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

static inline int se64_coop_actor_set_essential_bit(SeCpu *c, uint64_t actor_va, int enable) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    uint32_t flags2 = 0u;
    if (!se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, &flags2))
        return SE64_WH_ERR_MEMORY;
    if (enable) flags2 |= SE64_WH_BOOLFLAGS2_ESSENTIAL;
    else        flags2 &= ~SE64_WH_BOOLFLAGS2_ESSENTIAL;
    if (!se64_coop_try_store_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, flags2))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

static inline int se64_coop_actor_set_not_show_stealth_bit(SeCpu *c, uint64_t actor_va, int hide) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    uint32_t flags2 = 0u;
    if (!se64_wh_try_load_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, &flags2))
        return SE64_WH_ERR_MEMORY;
    if (hide) flags2 |= SE64_COOP_BOOLFLAGS2_NO_STEALTH_METER;
    else      flags2 &= ~SE64_COOP_BOOLFLAGS2_NO_STEALTH_METER;
    if (!se64_coop_try_store_u32(c, actor_va + SE64_WH_OFF_ACTOR_BOOL_FLAGS2, flags2))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

/* Sets/clears the cached Ghost flag in AIProcess->cachedValues (+0x2c bit 20).
 * For full ExtraGhost + change-flag persistence, invoke se64_coop_call_set_ghost(). */
static inline int se64_coop_actor_set_ghost_bit(SeCpu *c, uint64_t actor_va, int ghost) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    uint64_t proc_va = 0u, cached_va = 0u;
    if (!se64_wh_try_load_u64(c, actor_va + SE64_WH_OFF_ACTOR_CURRENT_PROC, &proc_va))
        return SE64_WH_ERR_MEMORY;
    if (!proc_va) return SE64_WH_ERR_NULL_SINGLETON;
    if (!se64_wh_try_load_u64(c, proc_va + SE64_WH_OFF_AIPROC_CACHED_AVS, &cached_va))
        return SE64_WH_ERR_MEMORY;
    if (!cached_va) return SE64_WH_ERR_NULL_SINGLETON;
    uint32_t cflags = 0u;
    if (!se64_wh_try_load_u32(c, cached_va + SE64_COOP_OFF_CACHEDVALS_FLAGS, &cflags))
        return SE64_WH_ERR_MEMORY;
    if (ghost) cflags |= SE64_COOP_CACHED_FLAG_GHOST;
    else       cflags &= ~SE64_COOP_CACHED_FLAG_GHOST;
    if (!se64_coop_try_store_u32(c, cached_va + SE64_COOP_OFF_CACHEDVALS_FLAGS, cflags))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

static inline int se64_coop_global_get_god_mode(SeCpu *c, uint8_t *out) {
    if (!c || c->error != SE_OK || !out) return SE64_WH_ERR_ARG;
    uint8_t v = 0u;
    if (!se64_wh_try_load_u8(c, SE64_COOP_VA_GOD_MODE, &v)) return SE64_WH_ERR_MEMORY;
    *out = v ? 1u : 0u;
    return SE64_WH_OK;
}

static inline int se64_coop_global_set_god_mode(SeCpu *c, int enable) {
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;
    if (!se64_coop_try_store_u8(c, SE64_COOP_VA_GOD_MODE, enable ? 1u : 0u))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

static inline int se64_coop_global_set_immortal_mode(SeCpu *c, int enable) {
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;
    if (!se64_coop_try_store_u8(c, SE64_COOP_VA_IMMORTAL_MODE, enable ? 1u : 0u))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

/* ==============================================================================================
 * 7. Win64 Guest-Call Trampoline & Typed Engine-Function Callers (Main-Thread Guest Turn Only)
 * ============================================================================================== */
#define SE64_COOP_CALL_SENTINEL_RIP  UINT64_C(0x000000700f00c001)
#define SE64_COOP_MAX_WIN64_ARGS     12u
#define SE64_COOP_SCRATCH_BYTES      64u

typedef struct Se64CoopWin64Call64 {
    uint64_t va;
    uint8_t  arg_count;
    uint8_t  float_arg_mask; /* bit i (0..3) => put fargs[i] in XMMi instead of integer reg */
    uint64_t iargs[SE64_COOP_MAX_WIN64_ARGS];
    float    fargs[4];
} Se64CoopWin64Call64;

/* Invoke an original Win64 guest function on the active SeCpu guest turn, preserving and
 * restoring ALL guest registers, flags, XMMs, MXCSR, RIP, RSP, and return-prediction stack.
 * Stack layout (16-byte aligned before CALL, so callee entry RSP is 8 mod 16):
 *   [rsp_call + 0x00 .. +0x1f] = 32-byte Win64 home/shadow space
 *   [rsp_call + 0x20 + 8*(i-4)] = stack argument i (i = 4..arg_count-1)
 *   [old_rsp - 64 .. old_rsp - 1] = reserved caller scratch (unused if scratch_bytes==0)
 */
static inline int se64_coop_guest_call_with_scratch64(
    SeCpu *c, const Se64CoopWin64Call64 *call, uint64_t scratch_reserve, uint64_t *rax_out
) {
    if (!c || !call || !call->va || call->arg_count > SE64_COOP_MAX_WIN64_ARGS)
        return SE64_WH_ERR_ARG;
    if (c->error != SE_OK || !c->dispatch) return SE64_WH_ERR_ARG;
    if (c->r[4] < (uint64_t)0x1000u + scratch_reserve) return SE64_WH_ERR_MEMORY;

    /* Save full architectural state (zero heap allocation). */
    uint64_t saved_r[16];
    uint8_t  saved_xmm[16][16];
    memcpy(saved_r, c->r, sizeof(saved_r));
    memcpy(saved_xmm, c->xmm, sizeof(saved_xmm));
    uint64_t saved_rip           = c->rip;
    uint64_t saved_flags         = c->flags;
    uint64_t saved_defined_flags = c->defined_flags;
    uint32_t saved_mxcsr         = c->mxcsr;
    uint32_t saved_last_error    = c->last_error;
    unsigned saved_rp_depth      = c->return_prediction_depth;
    unsigned saved_rp_overflow   = c->return_prediction_overflow;
    SeReturnPrediction64 saved_rp[SE_RETURN_PREDICTION_CAP64];
    if (saved_rp_depth > 0u && saved_rp_depth <= SE_RETURN_PREDICTION_CAP64) {
        memcpy(saved_rp, c->return_predictions, saved_rp_depth * sizeof(saved_rp[0]));
    }

    uint64_t stack_args = call->arg_count > 4u ? (uint64_t)(call->arg_count - 4u) : 0u;
    uint64_t frame_bytes = ((UINT64_C(32) + stack_args * 8u) + 15u) & ~UINT64_C(15);
    uint64_t base_rsp = (saved_r[4] - scratch_reserve) & ~UINT64_C(15);
    uint64_t call_rsp = (base_rsp - frame_bytes) & ~UINT64_C(15);

    /* Stage stack arguments 4..arg_count-1 at [call_rsp + 0x20 + 8*(i-4)]. */
    for (uint64_t i = 4u; i < (uint64_t)call->arg_count; ++i) {
        uint64_t slot = call_rsp + UINT64_C(0x20) + (i - 4u) * 8u;
        if (!se64_coop_try_store_u64(c, slot, call->iargs[i])) {
            return SE64_WH_ERR_MEMORY;
        }
    }

    /* Set up Win64 register arguments (RCX=r[1], RDX=r[2], R8=r[8], R9=r[9], XMM0..3). */
    c->r[4] = call_rsp;
    c->r[1] = call->arg_count > 0u ? call->iargs[0] : 0u;
    c->r[2] = call->arg_count > 1u ? call->iargs[1] : 0u;
    c->r[8] = call->arg_count > 2u ? call->iargs[2] : 0u;
    c->r[9] = call->arg_count > 3u ? call->iargs[3] : 0u;
    for (unsigned i = 0u; i < 4u; ++i) {
        if ((call->float_arg_mask & (1u << i)) != 0u) {
            memset(c->xmm[i], 0, 16u);
            memcpy(c->xmm[i], &call->fargs[i], 4u);
        }
    }

    /* Isolate return prediction stack so nested guest RET cleanly returns on sentinel RIP. */
    se_return_prediction_clear64(c);
    _Static_assert(SE_HOST_RETURN_MARKER_EXACT64(SE64_COOP_CALL_SENTINEL_RIP), "a host call sentinel must be listed in runtime.h");
    int rc = se_host_call64(c, call->va, SE64_COOP_CALL_SENTINEL_RIP);
    uint64_t ret_rax = c->r[0];

    /* Restore all caller architectural state unconditionally. */
    memcpy(c->r, saved_r, sizeof(saved_r));
    memcpy(c->xmm, saved_xmm, sizeof(saved_xmm));
    c->rip                        = saved_rip;
    c->flags                      = saved_flags;
    c->defined_flags              = saved_defined_flags;
    c->mxcsr                      = saved_mxcsr;
    c->last_error                 = saved_last_error;
    c->return_prediction_depth    = saved_rp_depth;
    c->return_prediction_overflow = saved_rp_overflow;
    if (saved_rp_depth > 0u && saved_rp_depth <= SE_RETURN_PREDICTION_CAP64) {
        memcpy(c->return_predictions, saved_rp, saved_rp_depth * sizeof(saved_rp[0]));
    }

    if (rc != SE_OK) {
        c->error = SE_OK;
        return SE64_WH_ERR_CORRUPT;
    }
    if (rax_out) *rax_out = ret_rax;
    return SE64_WH_OK;
}

static inline int se64_coop_guest_call64(
    SeCpu *c, const Se64CoopWin64Call64 *call, uint64_t *rax_out
) {
    return se64_coop_guest_call_with_scratch64(c, call, 0u, rax_out);
}

/* --- Typed Original-Engine Call Wrappers --- */

static inline int se64_coop_call_enable_ai(SeCpu *c, uint64_t actor_va, int enable) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_ENABLE_AI);
    call.arg_count = 2u;
    call.iargs[0]  = actor_va;
    call.iargs[1]  = enable ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_ghost(SeCpu *c, uint64_t actor_va, int ghost) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_GHOST);
    call.arg_count = 2u;
    call.iargs[0]  = actor_va;
    call.iargs[1]  = ghost ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_is_ghost(SeCpu *c, uint64_t actor_va, uint8_t *ghost_out) {
    if (!ghost_out) return SE64_WH_ERR_ARG;
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_IS_GHOST);
    call.arg_count = 1u;
    call.iargs[0]  = actor_va;
    uint64_t rax = 0u;
    int rc = se64_coop_guest_call64(c, &call, &rax);
    if (rc != SE64_WH_OK) return rc;
    *ghost_out = (rax & 0xffu) ? 1u : 0u;
    return SE64_WH_OK;
}

/* VM-free Actor::SetAlpha: exact equivalent of Papyrus 0x1409ebaa0:
 * clamps alpha to [0.0f, 1.0f], adds 2.0f when !fade, calls AIProcess::SetAlpha(0x1407167c0),
 * then invokes Actor/Player::vtable[+0x700] (UpdateAlpha). */
static inline int se64_coop_call_set_alpha(SeCpu *c, uint64_t actor_va, float alpha, int fade) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    uint64_t proc_va = 0u, vt_va = 0u, upd_va = 0u;
    if (!se64_wh_try_load_u64(c, actor_va + SE64_WH_OFF_ACTOR_CURRENT_PROC, &proc_va) ||
        !se64_wh_try_load_u64(c, actor_va, &vt_va)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!proc_va || !vt_va) return SE64_WH_ERR_NULL_SINGLETON;
    if (!se64_wh_try_load_u64(c, vt_va + SE64_COOP_VT_OFF_UPDATE_ALPHA, &upd_va) || !upd_va) {
        return SE64_WH_ERR_MEMORY;
    }

    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    if (!fade) alpha += 2.0f;

    Se64CoopWin64Call64 c1;
    memset(&c1, 0, sizeof(c1));
    c1.va             = SE64_COOP_VA(SE64_COOP_RVA_FN_AIPROC_SET_ALPHA);
    c1.arg_count      = 2u;
    c1.float_arg_mask = 0x2u; /* XMM1 */
    c1.iargs[0]       = proc_va;
    c1.fargs[1]       = alpha;
    int rc = se64_coop_guest_call64(c, &c1, NULL);
    if (rc != SE64_WH_OK) return rc;

    Se64CoopWin64Call64 c2;
    memset(&c2, 0, sizeof(c2));
    c2.va        = upd_va;
    c2.arg_count = 1u;
    c2.iargs[0]  = actor_va;
    return se64_coop_guest_call64(c, &c2, NULL);
}

static inline int se64_coop_call_set_not_show_stealth(SeCpu *c, uint64_t actor_va, int hide) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_NO_STEALTH_METER);
    call.arg_count = 2u;
    call.iargs[0]  = actor_va;
    call.iargs[1]  = hide ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_restrained(SeCpu *c, uint64_t actor_va, int restrained) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_RESTRAINED);
    call.arg_count = 2u;
    call.iargs[0]  = actor_va;
    call.iargs[1]  = restrained ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_dont_move(SeCpu *c, uint64_t actor_va, int dont_move) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_ACTOR_SET_DONT_MOVE);
    call.arg_count = 2u;
    call.iargs[0]  = actor_va;
    call.iargs[1]  = dont_move ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_god_mode(SeCpu *c, int enable) {
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_SET_GOD_MODE);
    call.arg_count = 1u;
    call.iargs[0]  = enable ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_position(SeCpu *c, uint64_t refr_va, const float pos[3]) {
    if (!c || !refr_va || !pos || c->r[4] < 0x1000u + SE64_COOP_SCRATCH_BYTES)
        return SE64_WH_ERR_ARG;
    uint64_t scratch = (c->r[4] - SE64_COOP_SCRATCH_BYTES) & ~UINT64_C(15);
    if (!se64_coop_try_store_f32(c, scratch + 0u, pos[0]) ||
        !se64_coop_try_store_f32(c, scratch + 4u, pos[1]) ||
        !se64_coop_try_store_f32(c, scratch + 8u, pos[2])) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_SET_POSITION);
    call.arg_count = 2u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = scratch;
    return se64_coop_guest_call_with_scratch64(c, &call, SE64_COOP_SCRATCH_BYTES, NULL);
}

static inline int se64_coop_call_set_angle(SeCpu *c, uint64_t refr_va, const float angle[3]) {
    if (!c || !refr_va || !angle || c->r[4] < 0x1000u + SE64_COOP_SCRATCH_BYTES)
        return SE64_WH_ERR_ARG;
    uint64_t scratch = (c->r[4] - SE64_COOP_SCRATCH_BYTES) & ~UINT64_C(15);
    if (!se64_coop_try_store_f32(c, scratch + 0u, angle[0]) ||
        !se64_coop_try_store_f32(c, scratch + 4u, angle[1]) ||
        !se64_coop_try_store_f32(c, scratch + 8u, angle[2])) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_SET_ANGLE);
    call.arg_count = 2u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = scratch;
    return se64_coop_guest_call_with_scratch64(c, &call, SE64_COOP_SCRATCH_BYTES, NULL);
}

static inline int se64_coop_call_move_to_impl(
    SeCpu *c, uint64_t refr_va, uint32_t target_handle,
    uint64_t cell_va, uint64_t ws_va, const float pos[3], const float rot[3]
) {
    if (!c || !refr_va || !pos || !rot || c->r[4] < 0x1000u + SE64_COOP_SCRATCH_BYTES)
        return SE64_WH_ERR_ARG;
    uint64_t scratch = (c->r[4] - SE64_COOP_SCRATCH_BYTES) & ~UINT64_C(15);
    uint64_t h_va   = scratch + 0u;
    uint64_t pos_va = scratch + 16u;
    uint64_t rot_va = scratch + 32u;
    if (!se64_coop_try_store_u32(c, h_va, target_handle) ||
        !se64_coop_try_store_f32(c, pos_va + 0u, pos[0]) ||
        !se64_coop_try_store_f32(c, pos_va + 4u, pos[1]) ||
        !se64_coop_try_store_f32(c, pos_va + 8u, pos[2]) ||
        !se64_coop_try_store_f32(c, rot_va + 0u, rot[0]) ||
        !se64_coop_try_store_f32(c, rot_va + 4u, rot[1]) ||
        !se64_coop_try_store_f32(c, rot_va + 8u, rot[2])) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_MOVETO_IMPL);
    call.arg_count = 6u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = h_va;
    call.iargs[2]  = cell_va;
    call.iargs[3]  = ws_va;
    call.iargs[4]  = pos_va;
    call.iargs[5]  = rot_va;
    return se64_coop_guest_call_with_scratch64(c, &call, SE64_COOP_SCRATCH_BYTES, NULL);
}

static inline int se64_coop_call_place_at_location(
    SeCpu *c, uint64_t base_form_va, const float pos[3], const float rot[3],
    uint64_t cell_va, uint64_t ws_va, int force_persist, uint32_t *out_handle
) {
    if (!c || !base_form_va || !pos || !rot || !out_handle ||
        c->r[4] < 0x1000u + SE64_COOP_SCRATCH_BYTES) {
        return SE64_WH_ERR_ARG;
    }
    uint64_t dh_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_WH_VA_TES_DATA_HANDLER, &dh_va))
        return SE64_WH_ERR_MEMORY;
    if (!dh_va) return SE64_WH_ERR_NULL_SINGLETON;

    uint64_t scratch = (c->r[4] - SE64_COOP_SCRATCH_BYTES) & ~UINT64_C(15);
    uint64_t out_h_va = scratch + 0u;
    uint64_t pos_va   = scratch + 16u;
    uint64_t rot_va   = scratch + 32u;
    if (!se64_coop_try_store_u32(c, out_h_va, 0u) ||
        !se64_coop_try_store_f32(c, pos_va + 0u, pos[0]) ||
        !se64_coop_try_store_f32(c, pos_va + 4u, pos[1]) ||
        !se64_coop_try_store_f32(c, pos_va + 8u, pos[2]) ||
        !se64_coop_try_store_f32(c, rot_va + 0u, rot[0]) ||
        !se64_coop_try_store_f32(c, rot_va + 4u, rot[1]) ||
        !se64_coop_try_store_f32(c, rot_va + 8u, rot[2])) {
        return SE64_WH_ERR_MEMORY;
    }

    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va         = SE64_COOP_VA(SE64_COOP_RVA_FN_CREATE_REF_AT_LOC);
    call.arg_count  = 12u;
    call.iargs[0]   = dh_va;
    call.iargs[1]   = out_h_va;
    call.iargs[2]   = base_form_va;
    call.iargs[3]   = pos_va;
    call.iargs[4]   = rot_va;
    call.iargs[5]   = cell_va;
    call.iargs[6]   = ws_va;
    call.iargs[7]   = 0u; /* existingRef */
    call.iargs[8]   = 0u; /* primitive */
    call.iargs[9]   = 0u; /* unk */
    call.iargs[10]  = force_persist ? 1u : 0u;
    call.iargs[11]  = 1u; /* allow3d / initial enable */
    int rc = se64_coop_guest_call_with_scratch64(c, &call, SE64_COOP_SCRATCH_BYTES, NULL);
    if (rc != SE64_WH_OK) return rc;
    uint32_t h = 0u;
    if (!se64_wh_try_load_u32(c, out_h_va, &h)) return SE64_WH_ERR_MEMORY;
    *out_handle = h;
    return SE64_WH_OK;
}

static inline int se64_coop_call_disable(SeCpu *c, uint64_t refr_va) {
    if (!c || !refr_va) return SE64_WH_ERR_ARG;
    uint64_t vt_va = 0u, fn_va = 0u;
    if (!se64_wh_try_load_u64(c, refr_va, &vt_va) || !vt_va ||
        !se64_wh_try_load_u64(c, vt_va + SE64_COOP_VT_OFF_DISABLE, &fn_va) || !fn_va) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = fn_va;
    call.arg_count = 1u;
    call.iargs[0]  = refr_va;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_enable(SeCpu *c, uint64_t refr_va) {
    if (!c || !refr_va) return SE64_WH_ERR_ARG;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_REFR_ENABLE);
    call.arg_count = 1u;
    call.iargs[0]  = refr_va;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_delete(SeCpu *c, uint64_t refr_va, int deleted) {
    if (!c || !refr_va) return SE64_WH_ERR_ARG;
    uint64_t vt_va = 0u, fn_va = 0u;
    if (!se64_wh_try_load_u64(c, refr_va, &vt_va) || !vt_va ||
        !se64_wh_try_load_u64(c, vt_va + SE64_COOP_VT_OFF_SET_DELETE, &fn_va) || !fn_va) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = fn_va;
    call.arg_count = 2u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = deleted ? 1u : 0u;
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_set_stage(
    SeCpu *c, uint64_t quest_va, uint16_t stage, uint8_t *ok_out
) {
    if (!c || !quest_va) return SE64_WH_ERR_ARG;
    uint8_t ftype = 0u;
    if (!se64_wh_try_load_u8(c, quest_va + SE64_WH_OFF_FORM_TYPE, &ftype))
        return SE64_WH_ERR_MEMORY;
    if (ftype != SE64_WH_FORMTYPE_QUST) return SE64_WH_ERR_BAD_TYPE;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_QUEST_SET_STAGE);
    call.arg_count = 2u;
    call.iargs[0]  = quest_va;
    call.iargs[1]  = (uint64_t)stage;
    uint64_t rax = 0u;
    int rc = se64_coop_guest_call64(c, &call, &rax);
    if (rc != SE64_WH_OK) return rc;
    if (ok_out) *ok_out = (rax & 0xffu) ? 1u : 0u;
    return SE64_WH_OK;
}

static inline int se64_coop_call_add_item(
    SeCpu *c, uint64_t refr_va, uint64_t item_va, int32_t count
) {
    if (!c || !refr_va || !item_va || count <= 0) return SE64_WH_ERR_ARG;
    uint64_t vt_va = 0u, fn_va = 0u;
    if (!se64_wh_try_load_u64(c, refr_va, &vt_va) || !vt_va ||
        !se64_wh_try_load_u64(c, vt_va + SE64_COOP_VT_OFF_ADD_TO_CONTAINER, &fn_va) || !fn_va) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = fn_va;
    call.arg_count = 5u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = item_va;
    call.iargs[2]  = 0u; /* ExtraDataList* */
    call.iargs[3]  = (uint64_t)(uint32_t)count;
    call.iargs[4]  = 0u; /* fromContainer */
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_remove_item(
    SeCpu *c, uint64_t refr_va, uint64_t item_va, int32_t count
) {
    if (!c || !refr_va || !item_va || count <= 0 ||
        c->r[4] < 0x1000u + SE64_COOP_SCRATCH_BYTES) {
        return SE64_WH_ERR_ARG;
    }
    uint64_t vt_va = 0u, fn_va = 0u;
    if (!se64_wh_try_load_u64(c, refr_va, &vt_va) || !vt_va ||
        !se64_wh_try_load_u64(c, vt_va + SE64_COOP_VT_OFF_REMOVE_ITEM, &fn_va) || !fn_va) {
        return SE64_WH_ERR_MEMORY;
    }
    uint64_t scratch  = (c->r[4] - SE64_COOP_SCRATCH_BYTES) & ~UINT64_C(15);
    uint64_t out_h_va = scratch + 0u;
    if (!se64_coop_try_store_u32(c, out_h_va, 0u)) {
        return SE64_WH_ERR_MEMORY;
    }
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = fn_va;
    call.arg_count = 9u;
    call.iargs[0]  = refr_va;
    call.iargs[1]  = out_h_va;
    call.iargs[2]  = item_va;
    call.iargs[3]  = (uint64_t)(uint32_t)count;
    call.iargs[4]  = 0u; /* ITEM_REMOVE_REASON::kRemove = 0 */
    call.iargs[5]  = 0u; /* ExtraDataList* = NULL */
    call.iargs[6]  = 0u; /* moveToRef = NULL */
    call.iargs[7]  = 0u; /* dropLoc = NULL */
    call.iargs[8]  = 0u; /* rotate = NULL */
    return se64_coop_guest_call_with_scratch64(c, &call, SE64_COOP_SCRATCH_BYTES, NULL);
}

static inline size_t se64_coop_call_form_get_name(
    SeCpu *c, uint64_t form_va, char *out, size_t out_cap
) {
    if (!out || out_cap == 0u) return 0u;
    out[0] = '\0';
    if (!c || !c->dispatch || !form_va) return 0u;
    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_TESFORM_GET_NAME);
    call.arg_count = 1u;
    call.iargs[0]  = form_va;
    uint64_t nptr = 0u;
    if (se64_coop_guest_call64(c, &call, &nptr) != SE64_WH_OK || !nptr) return 0u;
    size_t n = 0u;
    while (n + 1u < out_cap) {
        uint8_t b = 0u;
        if (!se64_wh_try_load_u8(c, nptr + (uint64_t)n, &b) || b == 0u) break;
        out[n++] = (char)b;
    }
    out[n] = '\0';
    return n;
}

static inline int se64_coop_call_equip_object(
    SeCpu *c, uint64_t actor_va, uint64_t item_va, uint32_t count, int force_equip, int play_sounds
) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    if (!item_va || !count) return SE64_WH_ERR_ARG;
    uint64_t mgr_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_COOP_VA_ACTOR_EQUIP_MGR, &mgr_va))
        return SE64_WH_ERR_MEMORY;
    if (!mgr_va) return SE64_WH_ERR_NULL_SINGLETON;

    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_EQUIP_OBJECT);
    call.arg_count = 10u;
    call.iargs[0]  = mgr_va;
    call.iargs[1]  = actor_va;
    call.iargs[2]  = item_va;
    call.iargs[3]  = 0u; /* ExtraDataList* */
    call.iargs[4]  = (uint64_t)count;
    call.iargs[5]  = 0u; /* BGSEquipSlot* (default) */
    call.iargs[6]  = 1u; /* queueEquip */
    call.iargs[7]  = force_equip ? 1u : 0u;
    call.iargs[8]  = play_sounds ? 1u : 0u;
    call.iargs[9]  = 0u; /* applyNow */
    return se64_coop_guest_call64(c, &call, NULL);
}

static inline int se64_coop_call_unequip_object(
    SeCpu *c, uint64_t actor_va, uint64_t item_va, uint32_t count, int force_unequip, int play_sounds
) {
    int vrc = se64_coop_validate_actor64(c, actor_va);
    if (vrc != SE64_WH_OK) return vrc;
    if (!item_va || !count) return SE64_WH_ERR_ARG;
    uint64_t mgr_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_COOP_VA_ACTOR_EQUIP_MGR, &mgr_va))
        return SE64_WH_ERR_MEMORY;
    if (!mgr_va) return SE64_WH_ERR_NULL_SINGLETON;

    Se64CoopWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_COOP_VA(SE64_COOP_RVA_FN_UNEQUIP_OBJECT);
    call.arg_count = 11u;
    call.iargs[0]  = mgr_va;
    call.iargs[1]  = actor_va;
    call.iargs[2]  = item_va;
    call.iargs[3]  = 0u; /* ExtraDataList* */
    call.iargs[4]  = (uint64_t)count;
    call.iargs[5]  = 0u; /* BGSEquipSlot* (auto) */
    call.iargs[6]  = 1u; /* queueEquip */
    call.iargs[7]  = force_unequip ? 1u : 0u;
    call.iargs[8]  = play_sounds ? 1u : 0u;
    call.iargs[9]  = 0u; /* applyNow */
    call.iargs[10] = 0u; /* slotToReplace */
    return se64_coop_guest_call64(c, &call, NULL);
}

#ifdef __cplusplus
}
#endif

#endif /* SE64_COOP_ENGINE_HOOKS64_H */
