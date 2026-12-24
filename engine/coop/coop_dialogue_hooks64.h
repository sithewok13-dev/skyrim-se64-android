/* Co-op Phase C4b-Dialogue: Baldur's Gate 3-Style Shared Co-op Dialogue Hooks,
 * Fail-Closed SHA-256 PE Pins, Read-Only State Snapshot & Listener Voice/Subtitle Playback.
 *
 * Target binary: Skyrim Special Edition GOG 1.6.1179.0 (AMD64 PE32+, ImageBase 0x140000000).
 *
 * ZERO private PE bytes, raw disassembly dumps, or GPL code are embedded here.
 * All RVAs, struct field offsets, Win64 ABI signatures, and 40 SHA-256 code-range pins were
 * independently derived from the local read-only GOG SkyrimSE.exe (SHA-256 9b0fc788...) via
 * RTTI, Papyrus native binding xrefs, and machine-code analysis.
 *
 * Pure C11, zero external dependencies, zero dynamic allocations, never modifies runtime.h.
 */
#ifndef SE64_COOP_DIALOGUE_HOOKS64_H
#define SE64_COOP_DIALOGUE_HOOKS64_H

#include "../coop_worldhost_offsets64.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==============================================================================================
 * 1. Verified GOG 1.6.1179.0 Dialogue, Subtitle & UI Singletons (ImageBase 0x140000000)
 * ============================================================================================== */
#define SE64_DLG_RVA_MENU_TOPIC_MANAGER        UINT32_C(0x03138b78) /* MenuTopicManager* singleton */
#define SE64_DLG_RVA_SUBTITLE_MANAGER          UINT32_C(0x020f9d40) /* SubtitleManager* singleton */
#define SE64_DLG_RVA_UI                        UINT32_C(0x020f7e00) /* UI* singleton */
#define SE64_DLG_RVA_UI_MESSAGE_QUEUE          UINT32_C(0x020f9d50) /* UIMessageQueue* singleton */
#define SE64_DLG_RVA_INTERFACE_STRINGS         UINT32_C(0x020f9d58) /* InterfaceStrings* singleton */

/* Subtitle INI Setting::data (+0x08) globals checked by SubtitleManager::ShowSubtitle/Update */
#define SE64_DLG_RVA_INI_GENERAL_SUBTITLES     UINT32_C(0x020193d0) /* uint8_t  bGeneralSubtitles:Interface */
#define SE64_DLG_RVA_INI_DIALOGUE_SUBTITLES    UINT32_C(0x020193e8) /* uint8_t  bDialogueSubtitles:Interface */
#define SE64_DLG_RVA_INI_MAX_SUBTITLE_DIST     UINT32_C(0x02019400) /* float    fMaxSubtitleDistance:Interface */
#define SE64_DLG_RVA_INI_SHOW_SPEAKER_NAME     UINT32_C(0x02019418) /* uint8_t  bShowSubtitleSpeakerName:Interface */
#define SE64_DLG_RVA_INI_SPEAKER_NAME_COLOR    UINT32_C(0x02019430) /* uint32_t iSubtitleSpeakerNameColor:Interface */

#define SE64_DLG_VA(rva)                       (SE64_WH_IMAGE_BASE + (uint64_t)(rva))
#define SE64_DLG_VA_MENU_TOPIC_MANAGER         SE64_DLG_VA(SE64_DLG_RVA_MENU_TOPIC_MANAGER)
#define SE64_DLG_VA_SUBTITLE_MANAGER           SE64_DLG_VA(SE64_DLG_RVA_SUBTITLE_MANAGER)
#define SE64_DLG_VA_UI                         SE64_DLG_VA(SE64_DLG_RVA_UI)
#define SE64_DLG_VA_UI_MESSAGE_QUEUE           SE64_DLG_VA(SE64_DLG_RVA_UI_MESSAGE_QUEUE)
#define SE64_DLG_VA_INTERFACE_STRINGS          SE64_DLG_VA(SE64_DLG_RVA_INTERFACE_STRINGS)
#define SE64_DLG_VA_INI_GENERAL_SUBTITLES      SE64_DLG_VA(SE64_DLG_RVA_INI_GENERAL_SUBTITLES)
#define SE64_DLG_VA_INI_DIALOGUE_SUBTITLES     SE64_DLG_VA(SE64_DLG_RVA_INI_DIALOGUE_SUBTITLES)
#define SE64_DLG_VA_INI_MAX_SUBTITLE_DIST      SE64_DLG_VA(SE64_DLG_RVA_INI_MAX_SUBTITLE_DIST)
#define SE64_DLG_VA_INI_SHOW_SPEAKER_NAME      SE64_DLG_VA(SE64_DLG_RVA_INI_SHOW_SPEAKER_NAME)
#define SE64_DLG_VA_INI_SPEAKER_NAME_COLOR     SE64_DLG_VA(SE64_DLG_RVA_INI_SPEAKER_NAME_COLOR)

/* ==============================================================================================
 * 2. Verified Struct Offsets & FormTypes (GOG 1.6.1179.0)
 * ============================================================================================== */
enum {
    SE64_DLG_FORMTYPE_DIAL = 0x4bu, /* TESTopic (ConcreteFormFactory<TESTopic, 0x4b>) */
    SE64_DLG_FORMTYPE_INFO = 0x4cu  /* TESTopicInfo (ConcreteFormFactory<TESTopicInfo, 0x4c>) */
};

/* MenuTopicManager (size 0xd8, *g_menuTopicManager) */
#define SE64_DLG_OFF_MTM_SELECTED_NODE         0x18u /* BSSimpleList<Dialogue*>* cursor node */
#define SE64_DLG_OFF_MTM_DIALOGUE_LIST         0x20u /* BSSimpleList<Dialogue*>* head of choices */
#define SE64_DLG_OFF_MTM_ROOT_TOPIC_INFO       0x30u /* TESTopicInfo* active root info */
#define SE64_DLG_OFF_MTM_ROOT_DIALOGUE         0x38u /* Dialogue* currently speaking dialogue item */
#define SE64_DLG_OFF_MTM_LOCK_CS               0x40u /* CRITICAL_SECTION (40 bytes) */
#define SE64_DLG_OFF_MTM_SPEAKER_HANDLE        0x68u /* uint32_t ObjectRefHandle speaker */
#define SE64_DLG_OFF_MTM_LAST_SPEAKER_HANDLE   0x6cu /* uint32_t ObjectRefHandle lastSpeaker */
#define SE64_DLG_OFF_MTM_CURRENT_TOPIC_INFO    0x70u /* TESTopicInfo* currently spoken info */
#define SE64_DLG_OFF_MTM_IS_IN_DIALOGUE        0xb1u /* uint8_t  menuOpen / isInDialogue */
#define SE64_DLG_OFF_MTM_IS_GOODBYE            0xb2u /* uint8_t  goodbye flag */
#define SE64_DLG_OFF_MTM_CLOSE_MENU            0xb3u /* uint8_t  close pending flag */
#define SE64_DLG_OFF_MTM_SKIP_FIRST_NODE       0xb7u /* uint8_t  if !=0, skip head node in dialogueList */
#define SE64_DLG_OFF_MTM_IS_SPEAKING           0xb8u /* uint8_t  currently playing response */

/* MenuTopicManager::Dialogue (size 0x58, ctor 0x1405e1030) */
#define SE64_DLG_OFF_DLG_TOPIC_TEXT_PTR        0x00u /* BSString::data (const char*) */
#define SE64_DLG_OFF_DLG_TOPIC_TEXT_LEN        0x08u /* BSString::size (uint16_t; 0xffff = strlen) */
#define SE64_DLG_OFF_DLG_RESPONSES_HEAD        0x18u /* BSSimpleList<DialogueResponse*> inline head */
#define SE64_DLG_OFF_DLG_PARENT_QUEST          0x28u /* TESQuest* parentQuest */
#define SE64_DLG_OFF_DLG_PARENT_TOPIC_INFO     0x30u /* TESTopicInfo* parentTopicInfo */
#define SE64_DLG_OFF_DLG_PARENT_TOPIC_INIT     0x38u /* TESTopic* initial topic */
#define SE64_DLG_OFF_DLG_CUR_RESPONSE_NODE     0x40u /* BSSimpleList<DialogueResponse*>* active node */
#define SE64_DLG_OFF_DLG_NEVER_SAID            0x49u /* uint8_t 1 if unread/never said, 0 if said before */
#define SE64_DLG_OFF_DLG_HIDE_TOPIC            0x4au /* uint8_t if !=0, hidden by DialogueMenu */
#define SE64_DLG_OFF_DLG_PARENT_TOPIC          0x50u /* TESTopic* parentTopic */

/* DialogueResponse (size 0x40, ctor 0x1405e08e0) */
#define SE64_DLG_OFF_RESP_TEXT_PTR             0x00u /* BSString::data (const char*) */
#define SE64_DLG_OFF_RESP_TEXT_LEN             0x08u /* BSString::size (uint16_t) */
#define SE64_DLG_OFF_RESP_EMOTION_TYPE         0x10u /* uint32_t animFaceArchType / emotionType */
#define SE64_DLG_OFF_RESP_EMOTION_VALUE        0x14u /* uint32_t emotionValue */
#define SE64_DLG_OFF_RESP_VOICE_PTR            0x18u /* BSFixedString (const char* voice file) */
#define SE64_DLG_OFF_RESP_VOICE_SOUND          0x30u /* BGSSoundDescriptorForm* */
#define SE64_DLG_OFF_RESP_USE_EMOTION          0x38u /* uint8_t */
#define SE64_DLG_OFF_RESP_SOUND_LIP            0x39u /* uint8_t */

/* TESTopicInfo (: TESForm) */
#define SE64_DLG_OFF_INFO_DATA_FLAGS           0x3cu /* uint16_t flags (bit 0 = goodbye, bit 9 = forceSubtitle) */
#define SE64_DLG_INFO_FLAG_GOODBYE             UINT16_C(0x0001)
#define SE64_DLG_INFO_FLAG_FORCE_SUBTITLE      UINT16_C(0x0200)

/* Actor dialogue target handle (verified in Actor.GetDialogueTarget 0x1409ea09d & AIProcess::Say) */
#define SE64_DLG_OFF_ACTOR_DIALOGUE_TARGET     0x100u /* uint32_t ObjectRefHandle */

/* SubtitleManager (*g_subtitleManager) */
#define SE64_DLG_OFF_SUBMGR_ARRAY_DATA         0x08u /* SubtitleInfo* data */
#define SE64_DLG_OFF_SUBMGR_ARRAY_CAP          0x10u /* uint32_t capacity */
#define SE64_DLG_OFF_SUBMGR_ARRAY_SIZE         0x18u /* uint32_t size */
#define SE64_DLG_OFF_SUBMGR_LOCK               0x20u /* BSSpinLock (8 bytes) */
#define SE64_DLG_OFF_SUBMGR_CUR_SPEAKER        0x28u /* uint32_t ObjectRefHandle currentSpeaker */
#define SE64_DLG_SUBINFO_STRIDE                UINT64_C(0x20)
#define SE64_DLG_OFF_SUBINFO_SPEAKER           0x00u /* uint32_t ObjectRefHandle speaker */
#define SE64_DLG_OFF_SUBINFO_TEXT_PTR          0x08u /* BSString::data (const char*) */
#define SE64_DLG_OFF_SUBINFO_TEXT_LEN          0x10u /* BSString::size (uint16_t) */
#define SE64_DLG_OFF_SUBINFO_DISTANCE          0x18u /* float targetDistance */
#define SE64_DLG_OFF_SUBINFO_FORCE_DISPLAY     0x1cu /* uint8_t forceDisplay */

/* UI (*g_ui) & InterfaceStrings (*g_interfaceStrings) */
#define SE64_DLG_OFF_ISTR_DIALOGUE_MENU        0x98u /* BSFixedString "Dialogue Menu" */
#define SE64_DLG_OFF_ISTR_HUD_MENU             0xa0u /* BSFixedString "HUD Menu" */
#define SE64_DLG_OFF_UI_MENU_STACK_DATA        0x110u /* IMenu** data */
#define SE64_DLG_OFF_UI_MENU_STACK_SIZE        0x120u /* uint32_t size */
#define SE64_DLG_OFF_UI_MENUMAP_CAP            0x134u /* uint32_t BSTHashMap capacity */
#define SE64_DLG_OFF_UI_MENUMAP_SENTINEL       0x140u /* uint64_t sentinel pointer */
#define SE64_DLG_OFF_UI_MENUMAP_ENTRIES        0x150u /* uint64_t entries array (32B stride) */
#define SE64_DLG_UI_MENUMAP_STRIDE             UINT64_C(0x20)
#define SE64_DLG_OFF_UI_ENTRY_KEY              0x00u /* BSFixedString key */
#define SE64_DLG_OFF_UI_ENTRY_MENU             0x08u /* IMenu* (non-NULL iff menu open) */
#define SE64_DLG_OFF_UI_ENTRY_NEXT             0x18u /* next entry pointer (0 = empty bucket) */

/* ==============================================================================================
 * 3. Verified Callable Engine Entry Points (GOG 1.6.1179.0 RVAs)
 * ============================================================================================== */
#define SE64_DLG_RVA_FN_SUBMGR_SHOW_SUBTITLE   UINT32_C(0x0096e5d0) /* void(SubMgr*, REFR*, const char*, bool) */
#define SE64_DLG_RVA_FN_SUBMGR_HIDE_SUBTITLE   UINT32_C(0x0096e7d0) /* void(SubMgr*, REFR*) */
#define SE64_DLG_RVA_FN_SUBMGR_UPDATE          UINT32_C(0x0096eb00) /* void(SubMgr*) */
#define SE64_DLG_RVA_FN_SUBMGR_UPDATE_INNER    UINT32_C(0x0096ec80) /* bool(SubMgr*) */
#define SE64_DLG_RVA_FN_AIPROC_SAY             UINT32_C(0x006d9410) /* bool(AIProcess*, Actor*, TESTopic*, TESTopicInfo*, b,b,b,b) */
#define SE64_DLG_RVA_FN_AIPROC_SAY_HIGH        UINT32_C(0x006f9de0) /* bool(AIProcess*, Actor*, TESTopic*, TESTopicInfo*, b,b,b,b) */
#define SE64_DLG_RVA_FN_ACTOR_SAY              UINT32_C(0x0067d530) /* void(Actor*, BSSoundHandle*, TESTopic*, Actor*, Voice*, b,b,b) */
#define SE64_DLG_RVA_FN_ACTOR_SAY_RESPONSE     UINT32_C(0x0067c370) /* void(Actor*, DialogueResponse*, bool) [vt+0x260] */
#define SE64_DLG_RVA_FN_TOPIC_CONSTRUCT_RESP   UINT32_C(0x003e82a0) /* DialogueItem*(TESTopic*, REFR*, REFR*, TESTopicInfo*, 0, 0) */
#define SE64_DLG_RVA_FN_PAP_REFR_SAY           UINT32_C(0x00a31610) /* Papyrus ObjectReference.Say */
#define SE64_DLG_RVA_FN_ACTOR_IS_IN_DIALOGUE   UINT32_C(0x00662610) /* bool(Actor*) */
#define SE64_DLG_RVA_FN_MTM_SELECT_INDEX       UINT32_C(0x005e1ed0) /* bool(MenuTopicManager*, int32_t idx) */
#define SE64_DLG_RVA_FN_MTM_UPDATE_TOPICS      UINT32_C(0x005e3390) /* void(MenuTopicManager*, bool, bool) */
#define SE64_DLG_RVA_FN_MTM_SPEAK_SELECTED     UINT32_C(0x005e3690) /* void(MenuTopicManager*) */
#define SE64_DLG_RVA_FN_MTM_GET_SPEAKER        UINT32_C(0x005e4250) /* bool(MenuTopicManager*, Actor** out) */

/* ==============================================================================================
 * 4. Fail-Closed 40-Pin SHA-256 Code Verification Table (Zero PE Bytes Embedded)
 * ============================================================================================== */
static const Se64WhCodePin64 SE64_COOP_DLG_PINS64[] = {
    /* 1. MenuTopicManager & Dialogue / Response structs (15 pins) */
    { UINT64_C(0x1405e1b60), 128u, "b82b6815c37d3151bb8af73495bde8da64d4811ee40bb711d1d1f27c0094940f", "MenuTopicManager_ctor_prolog" },
    { UINT64_C(0x1405e5d20),  64u, "5beb76462080941564de4d79911e7ae3f2b67d1dad10e632f764c4c7b002a0e3", "MenuTopicManager_dtor_prolog" },
    { UINT64_C(0x1405e1e20), 112u, "17e17184bc2d740f2b52a95efb44ef066ee3b2bc0314e166d241e3eaf6f76d82", "MenuTopicManager_RewindDialogueList" },
    { UINT64_C(0x1405e1ea0),  34u, "6fbb5bc3c2d6c7d15e0d04056fcb94c0231d270eb5f1f1c0c5556465353fdb14", "MenuTopicManager_NextDialogue" },
    { UINT64_C(0x1405e1ed0), 128u, "92427a6d690cfbe3a3535f38e9bcc1f63dc65caba315e3401283e7f4419560cd", "MenuTopicManager_SelectTopicByIndex_prolog" },
    { UINT64_C(0x1405e2000),  14u, "b136628f6d175d866c0b3541b3d5e94ac4195b42ee5cb21cda4b992266c047d8", "MenuTopicManager_GetCurrentDialogue" },
    { UINT64_C(0x1405e2050), 134u, "7045fa0f095e32d9123b79216fddabadfabe26dde80d0e7393be8768b26e04cb", "MenuTopicManager_OnMenuOpenClose" },
    { UINT64_C(0x1405e3390), 128u, "83db37d8344af0879b6112495272ad7c040dbd8547396ea69b34280c695aba39", "MenuTopicManager_UpdateTopics_prolog" },
    { UINT64_C(0x1405e3690), 128u, "d732d16936ce2125404c1db1fc804b0307c2505e1d8bbcee46a2cec3efcbd746", "MenuTopicManager_SpeakSelectedTopic_prolog" },
    { UINT64_C(0x1405e4020), 128u, "de12bb1da75abf1fbeba41565b17cae5049ea2fa609fe5d2aeb7b4d70ae5d115", "MenuTopicManager_TickDialogue_prolog" },
    { UINT64_C(0x1405e4250), 122u, "e62197345e967a0be26b6d145f35c6cc27ea1819a57135b5849e2271b58b1841", "MenuTopicManager_GetSpeaker" },
    { UINT64_C(0x1405e1030), 128u, "43f8c945bc87a96a723e7b721dd8971c13ed212278301d5b1de193c38de5db67", "MenuTopicManager_Dialogue_ctor_prolog" },
    { UINT64_C(0x1405e1710),  14u, "5a0eddcf735b5b16ed52fd955049c50639e7f924532d11b3814be7b282ac29fc", "MenuTopicManager_Dialogue_GetCurrentResponse" },
    { UINT64_C(0x1405dfd50), 128u, "4b4c0ac8ba918e1a6cae30a335e008a31ca362cb02956baf57c3a8cfaed8838e", "DialogueItem_ctor_prolog" },
    { UINT64_C(0x1405e08e0), 128u, "daea854208b52762439afbd464e36690ac3699aaf7cbf565687ad4f0cc0491ac", "DialogueResponse_ctor_prolog" },

    /* 2. SubtitleManager & HUD Subtitle Display (6 pins) */
    { UINT64_C(0x14096e5d0), 192u, "ef8f277d9c97786ba7416f11fde6a0ad8be2e5c9427a3b81e969b573d1073a72", "SubtitleManager_ShowSubtitle_prolog" },
    { UINT64_C(0x14096e7d0), 128u, "286593d4ca8e58375613502e63335124b8382258fdb4d6eb71551fc645e92955", "SubtitleManager_HideSubtitle_prolog" },
    { UINT64_C(0x14096eb00), 144u, "26099211b0d393ef10e6ce074b709d88ac719d2e8193ba8849fbe0671d68c6e3", "SubtitleManager_Update_outer" },
    { UINT64_C(0x14096ec80), 192u, "eba0cb66316a22162687e74a14de1b6b8a4165794679c99ebf12e701457bdfa3", "SubtitleManager_Update_inner_prolog" },
    { UINT64_C(0x14096ef10),  64u, "b85c4f1845932198e4bba7f8b33a9ca1ad1452a110ca91ca09bf52141890207a", "SubtitleManager_UpdateDistances_prolog" },
    { UINT64_C(0x140978930),  96u, "d0e08a6db4c7f1df45896c0e1dc76bf54fb56708a679706c2396eb7fff400e96", "DialogueMenu_PushSubtitle_prolog" },

    /* 3. Original NPC Voice / Say / Response Playback (9 pins) */
    { UINT64_C(0x140a31610), 160u, "f5d1eb797281ec3b5db8602e1476bac512d348572283a9e81e5097a128ce0433", "Papyrus_ObjectReference_Say_prolog" },
    { UINT64_C(0x1406d9410), 192u, "e99a540890cf37b626c5ab1bbab4ddb4b556c34769b2f45b14680bb80e892c0a", "AIProcess_Say_prolog" },
    { UINT64_C(0x1406f9de0), 160u, "963c05db26ff6096c9d5b2ddeb3b1bd78ffb1538a1e356aad601752f82d72866", "AIProcess_SayHigh_prolog" },
    { UINT64_C(0x1406fa250), 128u, "8e91b4ead3e92e6f3db87bd9a2f9bb92f56b1d8e44801ad4c359912d0cdf5408", "AIProcess_StartDialogueItem_prolog" },
    { UINT64_C(0x14067d530), 160u, "fc2aa33dcd264727942c5415318ef23dbd1bf5e9ae8420de6ab1228311d79c6a", "Actor_Say_prolog" },
    { UINT64_C(0x14067d84c),  57u, "176a68e8afdf7bcdb6e184beecb31318542955bd35ec033c1ae36d5270a11410", "Actor_Say_ShowSubtitle_callsite" },
    { UINT64_C(0x14067c370), 128u, "e6f0a3ad6b9a2e6af2fe1b6dda21a7a62cbe3dcef9c724567a48638c69ad248f", "Actor_SayResponse_vt260_prolog" },
    { UINT64_C(0x1403e82a0), 160u, "b562670cb4d794ceeb41f924d90c7b67a5a13bf36a0a0de098e6653951823f89", "TESTopic_ConstructResponseData_prolog" },
    { UINT64_C(0x140a2f270),  51u, "ac380471f0e2ed3ad83dac28260ae1107c717405901248b8d18c142975701abf", "Papyrus_REFR_IsInDialogueWithPlayer" },

    /* 4. DialogueMenu, UI & InterfaceStrings (10 pins) */
    { UINT64_C(0x140662610),  39u, "d8143af2523f1bf25d5d4c1830e48d6a5506e0c413674b577cc49fd6b8c9359e", "Actor_IsInDialogueWithPlayer" },
    { UINT64_C(0x1409ea090), 104u, "f5b837ed21d7319aa65268f9e4e88eaa483f46f11f66369b8dc217bb7ee73cd5", "Papyrus_Actor_GetDialogueTarget" },
    { UINT64_C(0x1409161a0), 128u, "6168d10f2f79ca2ca0fda4b8a79b8eafa940355333dbfe55bc0db55511095f05", "DialogueMenu_ctor_prolog" },
    { UINT64_C(0x1409168c0), 124u, "870c5dc165852ff13e8a326df8b68ff7f86dfb376a9c2928c5fb0d662a20b134", "DialogueMenu_SelectTopicCallback" },
    { UINT64_C(0x140916e20), 128u, "df68783f5159da1d73f10ad7a5ef23ae3e57cb0af5b0e4f73fb2dec9bef8cf0c", "DialogueMenu_PopulateTopics_prolog" },
    { UINT64_C(0x140fb9960),  96u, "129819eaae4cbf60cf82e1277a6887e4b861eb3706a153b14a60f8a1e9dfd982", "InterfaceStrings_ctor_prolog" },
    { UINT64_C(0x140fb9ab8),  20u, "09b520f711bdbaa0000551dfa465cfdfd5ca5036ad9bd4b359cc2a5810cc440f", "InterfaceStrings_DialogueMenu_init" },
    { UINT64_C(0x140fa8b20), 128u, "70aa1abcf64a2f018c7082daa4ab15b0c962e72b4a6b3fb399c52802a6ca43ab", "UI_MenuMap_Find_prolog" },
    { UINT64_C(0x140fa52b0),  85u, "54b75bd64bdeb448e4dbf0c3846118f0a3b9518d646c45447604f156a993392a", "UI_IsMenuFlag40_prolog" },
    { UINT64_C(0x140fa7460), 141u, "2833ede0c2fcb4a2a05ced301e001c858722c86432b3e118fa8c3c230443c4d4", "UI_SetMenuFlag8000" },
};

#define SE64_COOP_DLG_PIN_COUNT \
    (sizeof(SE64_COOP_DLG_PINS64) / sizeof(SE64_COOP_DLG_PINS64[0]))

static inline int se64_coop_dlg_verify_pins(SeCpu *c, size_t *failed_index_out) {
    return se64_wh_verify_pin_table64(
        c, SE64_COOP_DLG_PINS64, SE64_COOP_DLG_PIN_COUNT, failed_index_out
    );
}

/* ==============================================================================================
 * 5. Typed Win64 Guest-Call Descriptor Registry
 * ============================================================================================== */
typedef enum Se64CoopDlgCategory64 {
    SE64_DLG_CAT_SUBTITLE = 1,
    SE64_DLG_CAT_VOICE    = 2,
    SE64_DLG_CAT_MENU     = 3
} Se64CoopDlgCategory64;

typedef struct Se64CoopDlgCallDesc64 {
    uint64_t              va;
    uint8_t               arg_count;
    uint8_t               returns_value;
    Se64CoopDlgCategory64 category;
    const char           *name;
    const char           *abi_notes;
} Se64CoopDlgCallDesc64;

static const Se64CoopDlgCallDesc64 SE64_COOP_DLG_CALL_DESCS64[] = {
    { SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_SHOW_SUBTITLE), 4u, 0u, SE64_DLG_CAT_SUBTITLE, "SubtitleManager::ShowSubtitle",      "void(RCX=SubMgr*, RDX=REFR* speaker, R8=const char* text, R9B=bool alwaysDisplay)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_HIDE_SUBTITLE), 2u, 0u, SE64_DLG_CAT_SUBTITLE, "SubtitleManager::HideSubtitle",      "void(RCX=SubMgr*, RDX=REFR* speaker)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_UPDATE),        1u, 0u, SE64_DLG_CAT_SUBTITLE, "SubtitleManager::Update",            "void(RCX=SubMgr*)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_UPDATE_INNER),  1u, 1u, SE64_DLG_CAT_SUBTITLE, "SubtitleManager::UpdateInner",       "bool AL(RCX=SubMgr*)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_AIPROC_SAY),           8u, 1u, SE64_DLG_CAT_VOICE,    "AIProcess::Say",                     "bool AL(RCX=AIProcess*, RDX=Actor*, R8=TESTopic*, R9=TESTopicInfo*, +20=b, +28=b, +30=b, +38=b)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_AIPROC_SAY_HIGH),      8u, 1u, SE64_DLG_CAT_VOICE,    "AIProcess::SayHigh",                 "bool AL(RCX=AIProcess*, RDX=Actor*, R8=TESTopic*, R9=TESTopicInfo*, +20=b, +28=b, +30=b, +38=b)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_ACTOR_SAY),            8u, 0u, SE64_DLG_CAT_VOICE,    "Actor::Say",                         "void(RCX=Actor*, RDX=BSSoundHandle*, R8=TESTopic*, R9=Actor* tgt, +20=Voice*, +28=skipSub, +30=b, +38=b)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_ACTOR_SAY_RESPONSE),   3u, 0u, SE64_DLG_CAT_VOICE,    "Actor::SayResponse",                 "void(RCX=Actor*, RDX=DialogueResponse*, R8B=bool) [vt+0x260]" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_TOPIC_CONSTRUCT_RESP), 6u, 1u, SE64_DLG_CAT_VOICE,    "TESTopic::ConstructResponseData",    "DialogueItem*(RCX=TESTopic*, RDX=REFR* spk, R8=REFR* tgt, R9=TESTopicInfo* forced, +20=0, +28=0)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_PAP_REFR_SAY),         6u, 0u, SE64_DLG_CAT_VOICE,    "Papyrus::ObjectReference.Say",       "void(RCX=IVM*, RDX=stackId, R8=REFR*, R9=TESTopic*, +20=Actor* as, +28=bool inHead)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_ACTOR_IS_IN_DIALOGUE), 1u, 1u, SE64_DLG_CAT_MENU,     "Actor::IsInDialogueWithPlayer",      "bool AL(RCX=Actor*)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_MTM_SELECT_INDEX),     2u, 1u, SE64_DLG_CAT_MENU,     "MenuTopicManager::SelectTopicIndex", "bool AL(RCX=MenuTopicManager*, EDX=int32_t idx)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_MTM_UPDATE_TOPICS),    3u, 0u, SE64_DLG_CAT_MENU,     "MenuTopicManager::UpdateTopics",     "void(RCX=MenuTopicManager*, DL=bool, R8B=bool)" },
    { SE64_DLG_VA(SE64_DLG_RVA_FN_MTM_SPEAK_SELECTED),   1u, 0u, SE64_DLG_CAT_MENU,     "MenuTopicManager::SpeakSelected",    "void(RCX=MenuTopicManager*)" },
};

#define SE64_COOP_DLG_CALL_DESC_COUNT \
    (sizeof(SE64_COOP_DLG_CALL_DESCS64) / sizeof(SE64_COOP_DLG_CALL_DESCS64[0]))

static inline size_t se64_coop_dlg_desc_count(void) {
    return SE64_COOP_DLG_CALL_DESC_COUNT;
}

static inline const Se64CoopDlgCallDesc64 *se64_coop_dlg_desc_get(size_t index) {
    if (index >= SE64_COOP_DLG_CALL_DESC_COUNT) return NULL;
    return &SE64_COOP_DLG_CALL_DESCS64[index];
}

/* ==============================================================================================
 * 6. Snapshot & BG3 Co-op Dialogue HUD Data Structures
 * ============================================================================================== */
enum {
    SE64_COOP_DLG_MAX_CHOICES       = 16u,
    SE64_COOP_DLG_PROMPT_CAP        = 128u,
    SE64_COOP_DLG_SUBTITLE_CAP      = 256u,
    SE64_COOP_DLG_VOICE_CAP         = 128u,
    SE64_COOP_DLG_MAX_LIST_SCAN     = 64u,
    SE64_COOP_DLG_MAX_SUBTITLE_SCAN = 32u,
    SE64_COOP_DLG_MAX_UI_SCAN       = 128u,
    SE64_COOP_BG3_MAX_HUD_CHOICES   = 12u,
    SE64_COOP_BG3_MAX_PLAYERS       = 4u,
    SE64_COOP_BG3_NO_PICK           = 0xffu
};

typedef struct Se64CoopDialogueChoice {
    uint32_t topic_form_id;
    uint32_t info_form_id;
    char     prompt_text[SE64_COOP_DLG_PROMPT_CAP];
    uint8_t  said_before;
    uint8_t  is_selected;
    uint8_t  hide_topic;
    uint8_t  is_goodbye;
} Se64CoopDialogueChoice;

typedef struct Se64CoopDialogueSnapshot {
    uint8_t                in_dialogue;
    uint8_t                menu_open;
    uint8_t                mtm_in_dialogue;
    uint8_t                is_goodbye;
    uint8_t                is_speaking;
    uint32_t               speaker_handle;
    uint32_t               last_speaker_handle;
    uint64_t               speaker_va;
    uint32_t               speaker_form_id;
    uint32_t               active_topic_form_id;
    uint32_t               active_info_form_id;
    uint32_t               active_emotion_type;
    uint32_t               active_emotion_value;
    uint32_t               subtitle_entry_count;
    char                   current_subtitle[SE64_COOP_DLG_SUBTITLE_CAP];
    char                   active_voice_file[SE64_COOP_DLG_VOICE_CAP];
    uint32_t               choice_count;
    Se64CoopDialogueChoice choices[SE64_COOP_DLG_MAX_CHOICES];
} Se64CoopDialogueSnapshot;

/* BG3-style Shared Co-op Dialogue HUD State (portable across Linux SDL & Android UI) */
typedef struct Se64CoopBg3HudChoice {
    uint32_t topic_form_id;
    uint32_t info_form_id;
    char     prompt_text[SE64_COOP_DLG_PROMPT_CAP];
    uint8_t  said_before;
    uint8_t  vote_mask;            /* bit i = player slot i voted (e.g. bit1=P2, bit2=P3, bit3=P4) */
    uint8_t  picked_by_controller; /* 1 when controller picked this choice */
} Se64CoopBg3HudChoice;

typedef struct Se64CoopBg3DialogueHud {
    uint8_t              active;
    uint8_t              is_listening;           /* toggle: local player eavesdropping in real time */
    uint8_t              can_vote;               /* 1 for listeners while choices open & unpicked */
    uint8_t              controller_player_slot; /* 0..3 (e.g. 0 = Player 1) */
    uint8_t              local_player_slot;      /* 0..3 (local client slot) */
    uint8_t              picked_choice_index;    /* 0..11 or SE64_COOP_BG3_NO_PICK */
    uint32_t             session_id;             /* monotonic conversation counter */
    uint32_t             speaker_form_id;
    uint32_t             active_topic_form_id;
    uint32_t             active_info_form_id;
    char                 controller_name[48];
    char                 npc_name[64];
    char                 current_subtitle[SE64_COOP_DLG_SUBTITLE_CAP];
    uint32_t             choice_count;
    Se64CoopBg3HudChoice choices[SE64_COOP_BG3_MAX_HUD_CHOICES];
} Se64CoopBg3DialogueHud;

/* ==============================================================================================
 * 7. Safe Guest-Memory Primitives & Read-Only Dialogue/Subtitle/UI Snapshot Readers
 * ============================================================================================== */
static inline int se64_coop_dlg_try_store_raw64(SeCpu *c, uint64_t va, unsigned n, uint64_t val) {
    if (!c || c->error != SE_OK || !va || !n || n > 8u) return 0;
    if (va > UINT64_MAX - (uint64_t)n) return 0;
    se_store(c, va, val, n);
    if (c->error != SE_OK) {
        c->error = SE_OK;
        return 0;
    }
    return 1;
}

static inline int se64_coop_dlg_try_store_u8(SeCpu *c, uint64_t va, uint8_t val) {
    return se64_coop_dlg_try_store_raw64(c, va, 1u, (uint64_t)val);
}

static inline int se64_coop_dlg_try_store_u32(SeCpu *c, uint64_t va, uint32_t val) {
    return se64_coop_dlg_try_store_raw64(c, va, 4u, (uint64_t)val);
}

static inline int se64_coop_dlg_try_store_u64(SeCpu *c, uint64_t va, uint64_t val) {
    return se64_coop_dlg_try_store_raw64(c, va, 8u, val);
}

static inline size_t se64_coop_dlg_try_read_cstr(
    SeCpu *c, uint64_t str_va, uint16_t hint_len, char *out, size_t cap
) {
    if (!out || cap == 0u) return 0u;
    out[0] = '\0';
    if (!c || c->error != SE_OK || !str_va) return 0u;
    size_t max_n = cap - 1u;
    if (hint_len != 0u && hint_len != 0xffffu && (size_t)hint_len < max_n) {
        max_n = (size_t)hint_len;
    }
    size_t n = 0u;
    for (; n < max_n; ++n) {
        uint8_t ch = 0u;
        if (!se64_wh_try_load_u8(c, str_va + (uint64_t)n, &ch)) {
            break;
        }
        if (ch == 0u) break;
        out[n] = (char)ch;
    }
    out[n] = '\0';
    return n;
}

static inline void se64_coop_dlg_copy_cstr(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0u) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0u;
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

/* Safe read-only check for whether "Dialogue Menu" is currently open in UI::menuMap. */
static inline int se64_coop_dlg_is_dialogue_menu_open(SeCpu *c, uint8_t *open_out) {
    if (!open_out) return SE64_WH_ERR_ARG;
    *open_out = 0u;
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;

    uint64_t ui_va = 0u, istr_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_UI, &ui_va) ||
        !se64_wh_try_load_u64(c, SE64_DLG_VA_INTERFACE_STRINGS, &istr_va)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!ui_va || !istr_va) return SE64_WH_ERR_NULL_SINGLETON;

    uint64_t dlg_name_ptr = 0u;
    if (!se64_wh_try_load_u64(c, istr_va + SE64_DLG_OFF_ISTR_DIALOGUE_MENU, &dlg_name_ptr)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!dlg_name_ptr) return SE64_WH_OK;

    uint32_t cap = 0u;
    uint64_t entries = 0u;
    if (!se64_wh_try_load_u32(c, ui_va + SE64_DLG_OFF_UI_MENUMAP_CAP, &cap) ||
        !se64_wh_try_load_u64(c, ui_va + SE64_DLG_OFF_UI_MENUMAP_ENTRIES, &entries)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!cap || !entries || cap > 4096u) return SE64_WH_OK;

    uint32_t limit = cap < SE64_COOP_DLG_MAX_UI_SCAN ? cap : (uint32_t)SE64_COOP_DLG_MAX_UI_SCAN;
    for (uint32_t i = 0u; i < limit; ++i) {
        uint64_t ent = entries + (uint64_t)i * SE64_DLG_UI_MENUMAP_STRIDE;
        uint64_t nxt = 0u, key = 0u, menu = 0u;
        if (!se64_wh_try_load_u64(c, ent + SE64_DLG_OFF_UI_ENTRY_NEXT, &nxt)) break;
        if (!nxt) continue;
        if (!se64_wh_try_load_u64(c, ent + SE64_DLG_OFF_UI_ENTRY_KEY, &key) ||
            !se64_wh_try_load_u64(c, ent + SE64_DLG_OFF_UI_ENTRY_MENU, &menu)) {
            continue;
        }
        if (key == dlg_name_ptr) {
            *open_out = (menu != 0u) ? 1u : 0u;
            return SE64_WH_OK;
        }
    }
    return SE64_WH_OK;
}

/* Safe read-only SubtitleManager inspection (entry count, active speaker, individual entries). */
static inline int se64_coop_dlg_read_subtitle_count(
    SeCpu *c, uint32_t *count_out, uint32_t *cur_speaker_handle_out
) {
    if (!c || c->error != SE_OK || !count_out) return SE64_WH_ERR_ARG;
    *count_out = 0u;
    if (cur_speaker_handle_out) *cur_speaker_handle_out = 0u;
    uint64_t sm_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_SUBTITLE_MANAGER, &sm_va)) return SE64_WH_ERR_MEMORY;
    if (!sm_va) return SE64_WH_ERR_NULL_SINGLETON;
    uint32_t sz = 0u, cur_spk = 0u;
    if (!se64_wh_try_load_u32(c, sm_va + SE64_DLG_OFF_SUBMGR_ARRAY_SIZE, &sz) ||
        !se64_wh_try_load_u32(c, sm_va + SE64_DLG_OFF_SUBMGR_CUR_SPEAKER, &cur_spk)) {
        return SE64_WH_ERR_MEMORY;
    }
    *count_out = sz;
    if (cur_speaker_handle_out) *cur_speaker_handle_out = cur_spk;
    return SE64_WH_OK;
}

static inline int se64_coop_dlg_read_subtitle_entry(
    SeCpu *c,
    uint32_t index,
    uint32_t *speaker_handle_out,
    char *text_out,
    size_t text_cap,
    uint8_t *force_display_out
) {
    if (text_out && text_cap) text_out[0] = '\0';
    if (speaker_handle_out) *speaker_handle_out = 0u;
    if (force_display_out) *force_display_out = 0u;
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;

    uint64_t sm_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_SUBTITLE_MANAGER, &sm_va)) return SE64_WH_ERR_MEMORY;
    if (!sm_va) return SE64_WH_ERR_NULL_SINGLETON;

    uint64_t arr_va = 0u;
    uint32_t sz = 0u;
    if (!se64_wh_try_load_u64(c, sm_va + SE64_DLG_OFF_SUBMGR_ARRAY_DATA, &arr_va) ||
        !se64_wh_try_load_u32(c, sm_va + SE64_DLG_OFF_SUBMGR_ARRAY_SIZE, &sz)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!arr_va || index >= sz || index >= SE64_COOP_DLG_MAX_SUBTITLE_SCAN) {
        return SE64_WH_ERR_NOT_FOUND;
    }
    uint64_t ent = arr_va + (uint64_t)index * SE64_DLG_SUBINFO_STRIDE;
    uint32_t spk = 0u;
    uint64_t str_va = 0u;
    uint16_t str_len = 0xffffu;
    uint8_t  forced = 0u;
    if (!se64_wh_try_load_u32(c, ent + SE64_DLG_OFF_SUBINFO_SPEAKER, &spk) ||
        !se64_wh_try_load_u64(c, ent + SE64_DLG_OFF_SUBINFO_TEXT_PTR, &str_va) ||
        !se64_wh_try_load_u16(c, ent + SE64_DLG_OFF_SUBINFO_TEXT_LEN, &str_len) ||
        !se64_wh_try_load_u8(c, ent + SE64_DLG_OFF_SUBINFO_FORCE_DISPLAY, &forced)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (speaker_handle_out) *speaker_handle_out = spk;
    if (force_display_out) *force_display_out = forced ? 1u : 0u;
    if (text_out && text_cap && str_va) {
        se64_coop_dlg_try_read_cstr(c, str_va, str_len, text_out, text_cap);
    }
    return SE64_WH_OK;
}

/* Helper: read TESForm::formID only if readable and matching expected FormType (0 = any). */
static inline uint32_t se64_coop_dlg_try_form_id(SeCpu *c, uint64_t form_va, uint8_t want_type) {
    if (!c || !form_va) return 0u;
    if (want_type != 0u) {
        uint8_t ft = 0u;
        if (!se64_wh_try_load_u8(c, form_va + SE64_WH_OFF_FORM_TYPE, &ft) || ft != want_type)
            return 0u;
    }
    uint32_t fid = 0u;
    if (!se64_wh_try_load_u32(c, form_va + SE64_WH_OFF_FORM_ID, &fid)) return 0u;
    return fid;
}

/* Non-blocking, crash-proof Present-tick snapshot of Skyrim SE's dialogue engine. */
static inline int se64_coop_dlg_read_state(SeCpu *c, Se64CoopDialogueSnapshot *out) {
    if (!out) return SE64_WH_ERR_ARG;
    memset(out, 0, sizeof(*out));
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;

    uint64_t mtm_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_MENU_TOPIC_MANAGER, &mtm_va)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (!mtm_va) return SE64_WH_ERR_NULL_SINGLETON;

    Se64CoopDialogueSnapshot snap;
    memset(&snap, 0, sizeof(snap));

    uint64_t selected_node = 0u, list_head = 0u, root_info_va = 0u;
    uint64_t root_dlg_va = 0u, cur_info_va = 0u;
    uint8_t  skip_first = 0u;

    if (!se64_wh_try_load_u64(c, mtm_va + SE64_DLG_OFF_MTM_SELECTED_NODE, &selected_node) ||
        !se64_wh_try_load_u64(c, mtm_va + SE64_DLG_OFF_MTM_DIALOGUE_LIST, &list_head) ||
        !se64_wh_try_load_u64(c, mtm_va + SE64_DLG_OFF_MTM_ROOT_TOPIC_INFO, &root_info_va) ||
        !se64_wh_try_load_u64(c, mtm_va + SE64_DLG_OFF_MTM_ROOT_DIALOGUE, &root_dlg_va) ||
        !se64_wh_try_load_u32(c, mtm_va + SE64_DLG_OFF_MTM_SPEAKER_HANDLE, &snap.speaker_handle) ||
        !se64_wh_try_load_u32(c, mtm_va + SE64_DLG_OFF_MTM_LAST_SPEAKER_HANDLE, &snap.last_speaker_handle) ||
        !se64_wh_try_load_u64(c, mtm_va + SE64_DLG_OFF_MTM_CURRENT_TOPIC_INFO, &cur_info_va) ||
        !se64_wh_try_load_u8(c, mtm_va + SE64_DLG_OFF_MTM_IS_IN_DIALOGUE, &snap.mtm_in_dialogue) ||
        !se64_wh_try_load_u8(c, mtm_va + SE64_DLG_OFF_MTM_IS_GOODBYE, &snap.is_goodbye) ||
        !se64_wh_try_load_u8(c, mtm_va + SE64_DLG_OFF_MTM_SKIP_FIRST_NODE, &skip_first) ||
        !se64_wh_try_load_u8(c, mtm_va + SE64_DLG_OFF_MTM_IS_SPEAKING, &snap.is_speaking)) {
        return SE64_WH_ERR_MEMORY;
    }

    snap.mtm_in_dialogue = snap.mtm_in_dialogue ? 1u : 0u;
    snap.is_goodbye      = snap.is_goodbye ? 1u : 0u;
    snap.is_speaking     = snap.is_speaking ? 1u : 0u;

    /* Check UI::menuMap for "Dialogue Menu" (best-effort; never fails snapshot if UI uninit). */
    uint8_t ui_open = 0u;
    if (se64_coop_dlg_is_dialogue_menu_open(c, &ui_open) == SE64_WH_OK) {
        snap.menu_open = ui_open;
    }
    snap.in_dialogue = (snap.mtm_in_dialogue || snap.menu_open) ? 1u : 0u;

    /* SubtitleManager count (best-effort). */
    uint32_t sub_cnt = 0u, sub_spk = 0u;
    if (se64_coop_dlg_read_subtitle_count(c, &sub_cnt, &sub_spk) == SE64_WH_OK) {
        snap.subtitle_entry_count = sub_cnt;
    }

    /* Resolve speaker ObjectRefHandle -> TESObjectREFR* & FormID. */
    if (snap.speaker_handle != 0u) {
        uint64_t spk_va = 0u;
        if (se64_wh_resolve_handle64(c, snap.speaker_handle, &spk_va) == SE64_WH_OK && spk_va != 0u) {
            snap.speaker_va = spk_va;
            snap.speaker_form_id = se64_coop_dlg_try_form_id(c, spk_va, 0u);
        }
    }

    /* Active TESTopicInfo / TESTopic / live DialogueResponse from rootDialogue (+0x38). */
    if (cur_info_va != 0u) {
        snap.active_info_form_id = se64_coop_dlg_try_form_id(c, cur_info_va, SE64_DLG_FORMTYPE_INFO);
    } else if (root_info_va != 0u) {
        snap.active_info_form_id = se64_coop_dlg_try_form_id(c, root_info_va, SE64_DLG_FORMTYPE_INFO);
    }

    if (root_dlg_va != 0u) {
        uint64_t rtopic_va = 0u, rinfo_va = 0u, resp_node_va = 0u, resp_va = 0u;
        if (se64_wh_try_load_u64(c, root_dlg_va + SE64_DLG_OFF_DLG_PARENT_TOPIC, &rtopic_va) && rtopic_va) {
            snap.active_topic_form_id = se64_coop_dlg_try_form_id(c, rtopic_va, SE64_DLG_FORMTYPE_DIAL);
        }
        if (snap.active_info_form_id == 0u &&
            se64_wh_try_load_u64(c, root_dlg_va + SE64_DLG_OFF_DLG_PARENT_TOPIC_INFO, &rinfo_va) && rinfo_va) {
            snap.active_info_form_id = se64_coop_dlg_try_form_id(c, rinfo_va, SE64_DLG_FORMTYPE_INFO);
        }
        if (se64_wh_try_load_u64(c, root_dlg_va + SE64_DLG_OFF_DLG_CUR_RESPONSE_NODE, &resp_node_va) &&
            resp_node_va != 0u &&
            se64_wh_try_load_u64(c, resp_node_va, &resp_va) && resp_va != 0u) {
            uint64_t txt_va = 0u, voice_va = 0u;
            uint16_t txt_len = 0xffffu;
            if (se64_wh_try_load_u64(c, resp_va + SE64_DLG_OFF_RESP_TEXT_PTR, &txt_va) &&
                se64_wh_try_load_u16(c, resp_va + SE64_DLG_OFF_RESP_TEXT_LEN, &txt_len) &&
                txt_va != 0u) {
                se64_coop_dlg_try_read_cstr(
                    c, txt_va, txt_len, snap.current_subtitle, sizeof(snap.current_subtitle)
                );
            }
            if (se64_wh_try_load_u64(c, resp_va + SE64_DLG_OFF_RESP_VOICE_PTR, &voice_va) && voice_va != 0u) {
                se64_coop_dlg_try_read_cstr(
                    c, voice_va, 0xffffu, snap.active_voice_file, sizeof(snap.active_voice_file)
                );
            }
            se64_wh_try_load_u32(c, resp_va + SE64_DLG_OFF_RESP_EMOTION_TYPE, &snap.active_emotion_type);
            se64_wh_try_load_u32(c, resp_va + SE64_DLG_OFF_RESP_EMOTION_VALUE, &snap.active_emotion_value);
        }
    }

    /* Fallback subtitle: if DialogueResponse text is empty, check SubtitleManager entries. */
    if (snap.current_subtitle[0] == '\0' && sub_cnt > 0u) {
        uint32_t lim = sub_cnt < SE64_COOP_DLG_MAX_SUBTITLE_SCAN ? sub_cnt : (uint32_t)SE64_COOP_DLG_MAX_SUBTITLE_SCAN;
        for (uint32_t i = 0u; i < lim; ++i) {
            uint32_t h = 0u;
            char tmp_sub[SE64_COOP_DLG_SUBTITLE_CAP];
            if (se64_coop_dlg_read_subtitle_entry(c, i, &h, tmp_sub, sizeof(tmp_sub), NULL) != SE64_WH_OK)
                break;
            if (tmp_sub[0] == '\0') continue;
            if (snap.speaker_handle == 0u || h == snap.speaker_handle || i == 0u) {
                se64_coop_dlg_copy_cstr(snap.current_subtitle, sizeof(snap.current_subtitle), tmp_sub);
                if (snap.speaker_handle != 0u && h == snap.speaker_handle) break;
            }
        }
    }

    /* Traverse MenuTopicManager::dialogueList (+0x20), honoring skipFirstNode (+0xb7) & hideTopic (+0x4a). */
    uint64_t node = list_head;
    if (skip_first && node != 0u) {
        uint64_t next_after_first = 0u;
        if (se64_wh_try_load_u64(c, node + 8u, &next_after_first)) {
            node = next_after_first;
        } else {
            node = 0u;
        }
    }

    uint64_t seen_nodes[SE64_COOP_DLG_MAX_LIST_SCAN];
    uint32_t seen_count = 0u;
    for (uint32_t step = 0u; step < SE64_COOP_DLG_MAX_LIST_SCAN && node != 0u; ++step) {
        /* Cycle guard against corrupted linked lists. */
        int dup = 0;
        for (uint32_t k = 0u; k < seen_count; ++k) {
            if (seen_nodes[k] == node) { dup = 1; break; }
        }
        if (dup) break;
        seen_nodes[seen_count++] = node;

        uint64_t dlg_va = 0u, next_node = 0u;
        if (!se64_wh_try_load_u64(c, node + 0u, &dlg_va) ||
            !se64_wh_try_load_u64(c, node + 8u, &next_node)) {
            break;
        }
        if (!dlg_va) break;

        uint8_t hide_topic = 0u, never_said = 0u;
        uint64_t txt_va = 0u, topic_va = 0u, info_va = 0u;
        uint16_t txt_len = 0xffffu;
        if (se64_wh_try_load_u8(c, dlg_va + SE64_DLG_OFF_DLG_HIDE_TOPIC, &hide_topic) &&
            !hide_topic &&
            snap.choice_count < SE64_COOP_DLG_MAX_CHOICES) {
            Se64CoopDialogueChoice *ch = &snap.choices[snap.choice_count];
            memset(ch, 0, sizeof(*ch));
            if (se64_wh_try_load_u64(c, dlg_va + SE64_DLG_OFF_DLG_TOPIC_TEXT_PTR, &txt_va) &&
                se64_wh_try_load_u16(c, dlg_va + SE64_DLG_OFF_DLG_TOPIC_TEXT_LEN, &txt_len) &&
                txt_va != 0u) {
                se64_coop_dlg_try_read_cstr(c, txt_va, txt_len, ch->prompt_text, sizeof(ch->prompt_text));
            }
            if (se64_wh_try_load_u64(c, dlg_va + SE64_DLG_OFF_DLG_PARENT_TOPIC, &topic_va) && topic_va) {
                ch->topic_form_id = se64_coop_dlg_try_form_id(c, topic_va, SE64_DLG_FORMTYPE_DIAL);
            }
            if (se64_wh_try_load_u64(c, dlg_va + SE64_DLG_OFF_DLG_PARENT_TOPIC_INFO, &info_va) && info_va) {
                ch->info_form_id = se64_coop_dlg_try_form_id(c, info_va, SE64_DLG_FORMTYPE_INFO);
                uint16_t iflags = 0u;
                if (se64_wh_try_load_u16(c, info_va + SE64_DLG_OFF_INFO_DATA_FLAGS, &iflags)) {
                    ch->is_goodbye = (iflags & SE64_DLG_INFO_FLAG_GOODBYE) ? 1u : 0u;
                }
            }
            if (se64_wh_try_load_u8(c, dlg_va + SE64_DLG_OFF_DLG_NEVER_SAID, &never_said)) {
                /* Verified in Dialogue::ctor 0x1405e10a7: +0x49 = (info+0x3a == 0) = neverSaid. */
                ch->said_before = (never_said == 0u) ? 1u : 0u;
            }
            ch->is_selected = (node == selected_node) ? 1u : 0u;
            ch->hide_topic  = 0u;
            snap.choice_count++;
        }
        node = next_node;
    }

    *out = snap;
    return SE64_WH_OK;
}

/* ==============================================================================================
 * 8. Self-Contained Win64 Guest-Call Trampoline & BG3 Listener Voice/Subtitle Playback Helpers
 * ============================================================================================== */
#define SE64_COOP_DLG_SENTINEL_RIP     UINT64_C(0x000000700f00d101)
#define SE64_COOP_DLG_MAX_WIN64_ARGS   8u
#define SE64_COOP_DLG_STR_SCRATCH_SZ   384u

typedef struct Se64CoopDlgWin64Call64 {
    uint64_t va;
    uint8_t  arg_count;
    uint64_t iargs[SE64_COOP_DLG_MAX_WIN64_ARGS];
} Se64CoopDlgWin64Call64;

static inline int se64_coop_dlg_guest_call_with_scratch64(
    SeCpu *c, const Se64CoopDlgWin64Call64 *call, uint64_t scratch_reserve, uint64_t *rax_out
) {
    if (!c || !call || !call->va || call->arg_count > SE64_COOP_DLG_MAX_WIN64_ARGS)
        return SE64_WH_ERR_ARG;
    if (c->error != SE_OK || !c->dispatch) return SE64_WH_ERR_ARG;
    if (c->r[4] < (uint64_t)0x1000u + scratch_reserve) return SE64_WH_ERR_MEMORY;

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

    for (uint64_t i = 4u; i < (uint64_t)call->arg_count; ++i) {
        uint64_t slot = call_rsp + UINT64_C(0x20) + (i - 4u) * 8u;
        if (!se64_coop_dlg_try_store_u64(c, slot, call->iargs[i])) {
            return SE64_WH_ERR_MEMORY;
        }
    }

    c->r[4] = call_rsp;
    c->r[1] = call->arg_count > 0u ? call->iargs[0] : 0u;
    c->r[2] = call->arg_count > 1u ? call->iargs[1] : 0u;
    c->r[8] = call->arg_count > 2u ? call->iargs[2] : 0u;
    c->r[9] = call->arg_count > 3u ? call->iargs[3] : 0u;

    se_return_prediction_clear64(c);
    _Static_assert(SE_HOST_RETURN_MARKER_EXACT64(SE64_COOP_DLG_SENTINEL_RIP), "a host call sentinel must be listed in runtime.h");
    int rc = se_host_call64(c, call->va, SE64_COOP_DLG_SENTINEL_RIP);
    uint64_t ret_rax = c->r[0];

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

static inline int se64_coop_dlg_guest_call64(
    SeCpu *c, const Se64CoopDlgWin64Call64 *call, uint64_t *rax_out
) {
    return se64_coop_dlg_guest_call_with_scratch64(c, call, 0u, rax_out);
}

/* Read/set Skyrim's subtitle INI flags (ShowSubtitle returns early if both general & dialogue are 0). */
static inline int se64_coop_dlg_set_subtitle_ini_flags(
    SeCpu *c, int general_on, int dialogue_on, uint8_t *prev_general, uint8_t *prev_dialogue
) {
    if (!c || c->error != SE_OK) return SE64_WH_ERR_ARG;
    uint8_t pg = 0u, pd = 0u;
    if (!se64_wh_try_load_u8(c, SE64_DLG_VA_INI_GENERAL_SUBTITLES, &pg) ||
        !se64_wh_try_load_u8(c, SE64_DLG_VA_INI_DIALOGUE_SUBTITLES, &pd)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (prev_general)  *prev_general  = pg ? 1u : 0u;
    if (prev_dialogue) *prev_dialogue = pd ? 1u : 0u;
    if (general_on >= 0 && !se64_coop_dlg_try_store_u8(c, SE64_DLG_VA_INI_GENERAL_SUBTITLES, general_on ? 1u : 0u))
        return SE64_WH_ERR_MEMORY;
    if (dialogue_on >= 0 && !se64_coop_dlg_try_store_u8(c, SE64_DLG_VA_INI_DIALOGUE_SUBTITLES, dialogue_on ? 1u : 0u))
        return SE64_WH_ERR_MEMORY;
    return SE64_WH_OK;
}

/* BG3 Listener Helper 1: Display original Skyrim HUD subtitle via SubtitleManager::ShowSubtitle (0x14096e5d0).
 * Rejects NULL/empty text, non-REFR/ACHR speakers, and g_thePlayer (which ShowSubtitle itself ignores). */
static inline int se64_coop_dlg_play_subtitle(
    SeCpu *c, uint64_t speaker_va, const char *subtitle_text, int always_display
) {
    if (!c || c->error != SE_OK || !speaker_va || !subtitle_text || !subtitle_text[0])
        return SE64_WH_ERR_ARG;
    if (c->r[4] < (uint64_t)0x1000u + SE64_COOP_DLG_STR_SCRATCH_SZ)
        return SE64_WH_ERR_MEMORY;

    uint8_t ftype = 0u;
    if (!se64_wh_try_load_u8(c, speaker_va + SE64_WH_OFF_FORM_TYPE, &ftype))
        return SE64_WH_ERR_MEMORY;
    if (ftype != SE64_WH_FORMTYPE_ACHR && ftype != SE64_WH_FORMTYPE_REFR)
        return SE64_WH_ERR_BAD_TYPE;

    uint64_t player_va = 0u;
    if (se64_wh_try_load_u64(c, SE64_WH_VA_THE_PLAYER, &player_va) && player_va != 0u && speaker_va == player_va) {
        return SE64_WH_ERR_ARG;
    }

    uint64_t sm_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_SUBTITLE_MANAGER, &sm_va))
        return SE64_WH_ERR_MEMORY;
    if (!sm_va) return SE64_WH_ERR_NULL_SINGLETON;

    /* Stage bounded NUL-terminated string in caller scratch space below current RSP. */
    uint64_t str_va = (c->r[4] - SE64_COOP_DLG_STR_SCRATCH_SZ) & ~UINT64_C(15);
    size_t len = 0u;
    while (len + 1u < SE64_COOP_DLG_SUBTITLE_CAP && subtitle_text[len] != '\0') {
        if (!se64_coop_dlg_try_store_u8(c, str_va + (uint64_t)len, (uint8_t)subtitle_text[len]))
            return SE64_WH_ERR_MEMORY;
        ++len;
    }
    if (!se64_coop_dlg_try_store_u8(c, str_va + (uint64_t)len, 0u))
        return SE64_WH_ERR_MEMORY;

    Se64CoopDlgWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_SHOW_SUBTITLE);
    call.arg_count = 4u;
    call.iargs[0]  = sm_va;
    call.iargs[1]  = speaker_va;
    call.iargs[2]  = str_va;
    call.iargs[3]  = always_display ? 1u : 0u;
    return se64_coop_dlg_guest_call_with_scratch64(c, &call, SE64_COOP_DLG_STR_SCRATCH_SZ, NULL);
}

static inline int se64_coop_dlg_hide_subtitle(SeCpu *c, uint64_t speaker_va) {
    if (!c || c->error != SE_OK || !speaker_va) return SE64_WH_ERR_ARG;
    uint8_t ftype = 0u;
    if (!se64_wh_try_load_u8(c, speaker_va + SE64_WH_OFF_FORM_TYPE, &ftype))
        return SE64_WH_ERR_MEMORY;
    if (ftype != SE64_WH_FORMTYPE_ACHR && ftype != SE64_WH_FORMTYPE_REFR)
        return SE64_WH_ERR_BAD_TYPE;
    uint64_t sm_va = 0u;
    if (!se64_wh_try_load_u64(c, SE64_DLG_VA_SUBTITLE_MANAGER, &sm_va))
        return SE64_WH_ERR_MEMORY;
    if (!sm_va) return SE64_WH_ERR_NULL_SINGLETON;

    Se64CoopDlgWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_DLG_VA(SE64_DLG_RVA_FN_SUBMGR_HIDE_SUBTITLE);
    call.arg_count = 2u;
    call.iargs[0]  = sm_va;
    call.iargs[1]  = speaker_va;
    return se64_coop_dlg_guest_call64(c, &call, NULL);
}

/* BG3 Listener Helper 2: Play real original Skyrim NPC voice line + lip-sync + head-turn!
 *   - speak_in_head == 0: invokes AIProcess::Say (0x1406d9410) with optional exact TESTopicInfo*
 *     in R9 (bypassing condition re-evaluation so Player 2 hears the EXACT line Player 1 heard!).
 *   - speak_in_head != 0: invokes Actor::Say (0x14067d530) with a staged 12-byte BSSoundHandle.
 *   - target_actor_va (optional): if non-NULL, validated as ACHR (0x3e) and passed as targetActor
 *     (for Actor::Say) or head-turn dialogueTarget handle. */
static inline int se64_coop_dlg_say_topic(
    SeCpu *c,
    uint64_t speaker_actor_va,
    uint64_t topic_va,
    uint64_t topic_info_va,
    uint64_t target_actor_va,
    int speak_in_head,
    uint8_t *ok_out
) {
    if (ok_out) *ok_out = 0u;
    if (!c || c->error != SE_OK || !speaker_actor_va || !topic_va) return SE64_WH_ERR_ARG;

    uint8_t spk_type = 0u, topic_type = 0u;
    if (!se64_wh_try_load_u8(c, speaker_actor_va + SE64_WH_OFF_FORM_TYPE, &spk_type) ||
        !se64_wh_try_load_u8(c, topic_va + SE64_WH_OFF_FORM_TYPE, &topic_type)) {
        return SE64_WH_ERR_MEMORY;
    }
    if (spk_type != SE64_WH_FORMTYPE_ACHR || topic_type != SE64_DLG_FORMTYPE_DIAL) {
        return SE64_WH_ERR_BAD_TYPE;
    }
    if (topic_info_va != 0u) {
        uint8_t info_type = 0u;
        if (!se64_wh_try_load_u8(c, topic_info_va + SE64_WH_OFF_FORM_TYPE, &info_type))
            return SE64_WH_ERR_MEMORY;
        if (info_type != SE64_DLG_FORMTYPE_INFO) return SE64_WH_ERR_BAD_TYPE;
    }
    if (target_actor_va != 0u) {
        uint8_t tgt_type = 0u;
        if (!se64_wh_try_load_u8(c, target_actor_va + SE64_WH_OFF_FORM_TYPE, &tgt_type))
            return SE64_WH_ERR_MEMORY;
        if (tgt_type != SE64_WH_FORMTYPE_ACHR) return SE64_WH_ERR_BAD_TYPE;
    }

    if (speak_in_head) {
        /* Exact match to Papyrus ObjectReference.Say 0x140a317f0..0x140a31823 -> Actor::Say (0x14067d530). */
        if (c->r[4] < (uint64_t)0x1000u + 64u) return SE64_WH_ERR_MEMORY;
        uint64_t sh_va = (c->r[4] - 64u) & ~UINT64_C(15);
        if (!se64_coop_dlg_try_store_u32(c, sh_va + 0u, UINT32_C(0xffffffff)) ||
            !se64_coop_dlg_try_store_u8(c,  sh_va + 4u, 0u) ||
            !se64_coop_dlg_try_store_u32(c, sh_va + 8u, 0u)) {
            return SE64_WH_ERR_MEMORY;
        }
        Se64CoopDlgWin64Call64 call;
        memset(&call, 0, sizeof(call));
        call.va        = SE64_DLG_VA(SE64_DLG_RVA_FN_ACTOR_SAY);
        call.arg_count = 8u;
        call.iargs[0]  = speaker_actor_va;
        call.iargs[1]  = sh_va;
        call.iargs[2]  = topic_va;
        call.iargs[3]  = target_actor_va ? target_actor_va : speaker_actor_va;
        call.iargs[4]  = 0u; /* BGSVoiceType* override (NULL = NPC's own voice) */
        call.iargs[5]  = 0u; /* skipSubtitle = false */
        call.iargs[6]  = 0u;
        call.iargs[7]  = 1u;
        int rc = se64_coop_dlg_guest_call_with_scratch64(c, &call, 64u, NULL);
        if (rc == SE64_WH_OK && ok_out) *ok_out = 1u;
        return rc;
    }

    /* Standard world NPC voice + lip-sync path: AIProcess::Say (0x1406d9410). */
    uint64_t proc_va = 0u;
    if (!se64_wh_try_load_u64(c, speaker_actor_va + SE64_WH_OFF_ACTOR_CURRENT_PROC, &proc_va))
        return SE64_WH_ERR_MEMORY;
    if (!proc_va) return SE64_WH_ERR_NULL_SINGLETON;

    Se64CoopDlgWin64Call64 call;
    memset(&call, 0, sizeof(call));
    call.va        = SE64_DLG_VA(SE64_DLG_RVA_FN_AIPROC_SAY);
    call.arg_count = 8u;
    call.iargs[0]  = proc_va;
    call.iargs[1]  = speaker_actor_va;
    call.iargs[2]  = topic_va;
    call.iargs[3]  = topic_info_va; /* NULL = evaluate conditions; non-NULL = exact TESTopicInfo* */
    call.iargs[4]  = 0u;
    call.iargs[5]  = 0u;
    call.iargs[6]  = 1u;
    call.iargs[7]  = 1u;
    uint64_t rax = 0u;
    int rc = se64_coop_dlg_guest_call64(c, &call, &rax);
    if (rc != SE64_WH_OK) return rc;
    if (ok_out) *ok_out = (rax & 0xffu) ? 1u : 0u;
    return SE64_WH_OK;
}

/* ==============================================================================================
 * 9. BG3 Shared Co-op Dialogue HUD State Machine (Mirroring, Listening Toggle & Voting)
 * ============================================================================================== */
static inline void se64_coop_bg3_hud_reset(
    Se64CoopBg3DialogueHud *hud, uint8_t local_player_slot
) {
    if (!hud) return;
    memset(hud, 0, sizeof(*hud));
    hud->local_player_slot   = local_player_slot < SE64_COOP_BG3_MAX_PLAYERS ? local_player_slot : 0u;
    hud->picked_choice_index = (uint8_t)SE64_COOP_BG3_NO_PICK;
}

static inline void se64_coop_bg3_hud_update_can_vote(Se64CoopBg3DialogueHud *hud) {
    if (!hud) return;
    hud->can_vote = (hud->active &&
                     hud->is_listening &&
                     hud->local_player_slot != hud->controller_player_slot &&
                     hud->choice_count > 0u &&
                     hud->picked_choice_index == (uint8_t)SE64_COOP_BG3_NO_PICK) ? 1u : 0u;
}

static inline int se64_coop_bg3_hud_apply_snapshot(
    Se64CoopBg3DialogueHud *hud,
    const Se64CoopDialogueSnapshot *snap,
    uint8_t controller_slot,
    const char *controller_name,
    const char *npc_name
) {
    if (!hud || !snap || controller_slot >= SE64_COOP_BG3_MAX_PLAYERS) return SE64_WH_ERR_ARG;

    if (!snap->in_dialogue) {
        hud->active = 0u;
        hud->choice_count = 0u;
        hud->picked_choice_index = (uint8_t)SE64_COOP_BG3_NO_PICK;
        hud->current_subtitle[0] = '\0';
        se64_coop_bg3_hud_update_can_vote(hud);
        return SE64_WH_OK;
    }

    int new_session = (!hud->active || hud->speaker_form_id != snap->speaker_form_id);
    if (new_session) {
        hud->session_id++;
        hud->picked_choice_index = (uint8_t)SE64_COOP_BG3_NO_PICK;
    }

    /* Detect whether choice list changed (if so, reset stale choice votes & picked marker). */
    uint32_t new_cnt = snap->choice_count < SE64_COOP_BG3_MAX_HUD_CHOICES
        ? snap->choice_count : (uint32_t)SE64_COOP_BG3_MAX_HUD_CHOICES;
    int choices_changed = (new_session || new_cnt != hud->choice_count);
    for (uint32_t i = 0u; !choices_changed && i < new_cnt; ++i) {
        if (hud->choices[i].topic_form_id != snap->choices[i].topic_form_id ||
            hud->choices[i].info_form_id != snap->choices[i].info_form_id) {
            choices_changed = 1;
        }
    }

    hud->active                 = 1u;
    hud->controller_player_slot = controller_slot;
    hud->speaker_form_id        = snap->speaker_form_id;
    hud->active_topic_form_id   = snap->active_topic_form_id;
    hud->active_info_form_id    = snap->active_info_form_id;
    se64_coop_dlg_copy_cstr(hud->controller_name, sizeof(hud->controller_name), controller_name);
    se64_coop_dlg_copy_cstr(hud->npc_name, sizeof(hud->npc_name), npc_name);
    se64_coop_dlg_copy_cstr(hud->current_subtitle, sizeof(hud->current_subtitle), snap->current_subtitle);

    if (choices_changed) {
        hud->picked_choice_index = (uint8_t)SE64_COOP_BG3_NO_PICK;
    }
    hud->choice_count = new_cnt;
    for (uint32_t i = 0u; i < new_cnt; ++i) {
        uint8_t prev_votes = choices_changed ? 0u : hud->choices[i].vote_mask;
        uint8_t prev_pick  = choices_changed ? 0u : hud->choices[i].picked_by_controller;
        hud->choices[i].topic_form_id        = snap->choices[i].topic_form_id;
        hud->choices[i].info_form_id         = snap->choices[i].info_form_id;
        hud->choices[i].said_before          = snap->choices[i].said_before ? 1u : 0u;
        hud->choices[i].vote_mask            = prev_votes;
        hud->choices[i].picked_by_controller = prev_pick;
        se64_coop_dlg_copy_cstr(
            hud->choices[i].prompt_text,
            sizeof(hud->choices[i].prompt_text),
            snap->choices[i].prompt_text
        );
    }

    se64_coop_bg3_hud_update_can_vote(hud);
    return SE64_WH_OK;
}

static inline int se64_coop_bg3_hud_set_listening(Se64CoopBg3DialogueHud *hud, int listening) {
    if (!hud) return SE64_WH_ERR_ARG;
    hud->is_listening = listening ? 1u : 0u;
    se64_coop_bg3_hud_update_can_vote(hud);
    return SE64_WH_OK;
}

/* Non-binding listener vote: each player slot (P2..P4) holds at most ONE active vote at a time. */
static inline int se64_coop_bg3_hud_set_vote(
    Se64CoopBg3DialogueHud *hud, uint8_t voter_slot, uint32_t choice_index
) {
    if (!hud || voter_slot >= SE64_COOP_BG3_MAX_PLAYERS) return SE64_WH_ERR_ARG;
    if (!hud->active || voter_slot == hud->controller_player_slot) return SE64_WH_ERR_ARG;
    if (choice_index >= hud->choice_count) return SE64_WH_ERR_ARG;

    uint8_t bit = (uint8_t)(1u << voter_slot);
    for (uint32_t i = 0u; i < hud->choice_count; ++i) {
        hud->choices[i].vote_mask = (uint8_t)(hud->choices[i].vote_mask & (uint8_t)(~bit));
    }
    hud->choices[choice_index].vote_mask = (uint8_t)(hud->choices[choice_index].vote_mask | bit);
    return SE64_WH_OK;
}

static inline int se64_coop_bg3_hud_clear_vote(Se64CoopBg3DialogueHud *hud, uint8_t voter_slot) {
    if (!hud || voter_slot >= SE64_COOP_BG3_MAX_PLAYERS) return SE64_WH_ERR_ARG;
    uint8_t bit = (uint8_t)(1u << voter_slot);
    for (uint32_t i = 0u; i < hud->choice_count; ++i) {
        hud->choices[i].vote_mask = (uint8_t)(hud->choices[i].vote_mask & (uint8_t)(~bit));
    }
    return SE64_WH_OK;
}

static inline uint32_t se64_coop_bg3_hud_vote_count(
    const Se64CoopBg3DialogueHud *hud, uint32_t choice_index
) {
    if (!hud || choice_index >= hud->choice_count) return 0u;
    uint8_t m = hud->choices[choice_index].vote_mask;
    uint32_t cnt = 0u;
    for (unsigned b = 0u; b < SE64_COOP_BG3_MAX_PLAYERS; ++b) {
        if ((m & (1u << b)) != 0u) ++cnt;
    }
    return cnt;
}

/* Mark which choice the controlling player (Player 1) actually picked (shown to all listeners). */
static inline int se64_coop_bg3_hud_set_picked(
    Se64CoopBg3DialogueHud *hud, uint32_t choice_index
) {
    if (!hud || !hud->active || choice_index >= hud->choice_count) return SE64_WH_ERR_ARG;
    for (uint32_t i = 0u; i < hud->choice_count; ++i) {
        hud->choices[i].picked_by_controller = (i == choice_index) ? 1u : 0u;
    }
    hud->picked_choice_index = (uint8_t)choice_index;
    se64_coop_bg3_hud_update_can_vote(hud);
    return SE64_WH_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* SE64_COOP_DIALOGUE_HOOKS64_H */
