// libclient.so v31 - client-side mod for Minecraft PE 0.15.10 (armeabi-v7a).
// Created by LegendPro.
// All switches live in the game's Options screen (extra "LP" tab). Each feature can
// also get its own small button in the game ("BTN"), which can be moved and resized.
// Hooks are installed with Substrate (libsubstrate.so loaded at runtime).
#include <jni.h>
#include <dlfcn.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include <ctype.h>
#include <stdarg.h>
#include <dirent.h>
#include <sys/stat.h>
#include <strings.h>
#include <android/log.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "MCClient", __VA_ARGS__)

// ============================ types ============================
struct Color { float r, g, b, a; };
struct Vec3 { float x, y, z; };

// MCPE 0.15.10 uses the old libstdc++ COW std::string: the object is one
// pointer to the chars, with {length, capacity, refcount} right before them.
// The game keeps (a COW copy of) the string and draws it later, so every
// string must stay valid and UNCHANGED while the game may use it.
// Each on-screen text has its own slot; a slot gets a brand-new permanent
// string whenever its text changes (old ones are never modified or freed).
static const void* makeStr(const char* s) {
    size_t n = strlen(s);
    size_t dataLen = (n + 1 + 3) & ~(size_t)3;
    char* m = (char*)malloc(12 + dataLen + sizeof(char*));
    if (!m) return nullptr;
    ((size_t*)m)[0] = n;                 // length
    ((size_t*)m)[1] = n;                 // capacity
    ((int*)m)[2] = 0x3fffffff;           // refcount: never reaches zero
    char* data = m + 12;
    memcpy(data, s, n);
    data[n] = 0;
    char** holder = (char**)(m + 12 + dataLen);
    *holder = data;
    return holder;                       // acts as `const std::string&`
}

enum { SL_FPS = 0, SL_POS = 1, SL_CAM = 2, SL_ARMOR = 3 /* 4 */, SL_BANNER = 7 /* 6 */,
       SL_MAPN = 13, SL_MAPS = 14, SL_GBTN = 15 /* 31 */, SL_EDIT = 168 /* 16 */, SL_MAPC = 49 /* 3 */,
       SL_OPTTAB = 62, SL_OPTHDR = 63, SL_OPTHDR2 = 64,
       SL_OPTLBL = 65 /* 40 */, SL_OPTST = 105 /* 40 */, SL_CTRL = 146 /* 22 */, SL_SET = 184 /* 200 */, SL_LOBBY = 384 /* 40 */, SL_COUNT = 424 };
struct TextSlot { char text[64]; const void* ref; long long changedMs; };
static TextSlot g_slots[SL_COUNT];

// ---- resolved game functions (required ones abort loading, optional ones don't)
static void* (*client_getOptions)(void*);
static void* (*client_getLocalPlayer)(void*);
static void* (*client_getFont)(void*);
static void  (*client_toggleThirdPerson)(void*);
static void  (*opt_setGamma)(void*, float);
static float (*opt_getGamma)(void*);
static void  (*opt_setFov)(void*, float);
static float (*opt_getFov)(void*);
static void  (*opt_setBob)(void*, bool);
static bool  (*opt_getBob)(void*);
static void  (*opt_setSmooth)(void*, bool);
static void  (*opt_setHideGui)(void*, bool);
static bool  (*opt_getHideGui)(void*);
static void  (*opt_setParticles)(void*, float);
static float (*opt_getParticles)(void*);
static void  (*opt_setPersp)(void*, int);
static int   (*opt_getPersp)(void*);
static int   (*opt_getViewDist)(void*);                           // Options::getViewDistanceChunks
static void  (*player_setSprinting)(void*, bool);
static void  (*mob_dropHeldItem)(void*);
static void  (*client_handleDrop)(void*);                          // MinecraftClient::handleDropButtonPress (the game's own Drop button, network-aware)
static void* (*mob_getArmor)(void*, int);
static bool  (*item_isNull)(void*);
static int   (*item_getMaxDamage)(void*);
static int   (*item_getDamageValue)(void*);
static const float* (*entity_getPos)(void*);      // returns a pointer to x,y,z
static void* (*entity_getRegion)(void*);           // BlockSource of the entity
static int   (*region_getHeightmap)(void*, int, int);
static void  (*region_getBlockID)(void*, void*, int, int, int);   // (result*, region, x, y, z): BlockID comes back via a hidden pointer
static bool  (*mob_isSneaking)(void*);
static bool  (*region_hasChunksAt)(void*, const int*, int);   // (center x,y,z), radius in blocks
static void* (*sr_singleton)();
static void  (*sr_fill)(void*, int, int, int, int, const Color*);
static void  (*sr_fillGradient)(void*, int, int, int, int, const Color*, const Color*);   // keeps the colour alpha (the game uses it for dimming)
static void  (*sr_drawString)(void*, void*, const void*, int, int, const Color*);
static float* invGuiScale;
static void* (*client_getGuiData)(void*);
static void* (*client_getServer)(void*);                          // the networking "Minecraft" object
static bool  (*mc_isOnlineClient)(void*);                         // true when connected to a remote server
static void* (*mc_getCommandParser)(void*);                       // Minecraft::getCommandParser()
static void* (*mc_getGameMode)(void*);
static void* (*client_getLevelArchiver)(void*);
static void* (*client_getTextures)(void*);
static void  (*parser_clear)(void*);                              // ServerCommandParser::clear()
static void  (*cmds_setupServer)(void*, void*);                   // ServerCommands::setupStandardServer(parser, Level&)
static void  (*cmds_setupDebug)(void*, void*);                    // ClientCommands::setupDebug(parser, Options&)
static void  (*cmds_setupProfiling)(void*, void*);                // ClientCommands::setupProfiling(parser, Options&)
static void  (*cmds_setupStandard)(void*, void*, void*, void*, void*);   // (parser, LocalPlayer&, TextureGroup&, LevelArchiver&, GameMode&)
static const void* (*client_getConnectedServer)(void*);          // std::string const& (empty in a local world)
static void  (*client_sendLocalMessage)(void*, const void*, const void*);
static void  (*entity_setPos)(void*, const float*);
static void* (*entity_getLevel)(void*);
static void  (*level_setTime)(void*, int);
static void  (*player_setGameType)(void*, int);
static void  (*mob_heal)(void*, int);
static int   (*mob_getHealth)(void*);
static int   (*level_getTime)(void*);
static void  (*level_setSpawn)(void*, const int*);               // BlockPos const& (x, y, z)
static void  (*player_addXp)(void*, int);
static void  (*player_addLevels)(void*, int);
static void  (*inv_clearSlot)(void*, int);                       // Inventory::clearSlot(int)
static void* (*player_getSelectedItem)(void*);                    // ItemInstance* in the selected slot
static int   (*item_getId)(void*);
static int   (*item_getAux)(void*);
static void  (*item_remove)(void*, int);                          // ItemInstance::remove(int count)
static const void* (*opt_getUsername)(void*);                     // NOTE: really returns std::string BY VALUE (sret: r0 = result slot, r1 = Options); use getOwnName()
static const void* getOwnName(void* options);                     // permanent std::string object (one pointer) holding the real player name
static void  (*entity_setNameTag)(void*, const void*);
static void  (*entity_setNameTagVisible)(void*, bool);
static void* (*disp_getRenderer)(void*, int);                      // EntityRenderDispatcher::getRenderer(EntityRendererId)
static void  (*er_renderText)(void*, void*, const void*, float, float);   // EntityRenderer::renderText(Entity&, string const&, float, float)
static void  (*entity_getRotation)(float*, void*);                // Vec2 comes back through a hidden pointer
static void  (*entity_setRot)(void*, const float*);               // Entity::setRot(Vec2 const&)
static void* (*disp_getInstance)();                               // EntityRenderDispatcher::getInstance()
static void  (*entity_getViewVector)(float*, void*, float);      // result (x,y,z) comes back through a hidden pointer
static void  (*item_ctor)(void*, int, int, int);
static void  (*player_drop)(void*, const void*, bool);
static float (*gui_getScreenW)(void*);
static float (*gui_getScreenH)(void*);
static int   (*fc_getContainerSize)(void*);                       // FillingContainer::getContainerSize()
static int   (*fc_getLinkedSlot)(void*, int);                     // hotbar slot -> raw item index
static int   (*fc_getLinkedCount)(void*);
static void  (*fc_swapSlots)(void*, int, int);                    // swaps the two raw item pointers
static int   (*inv_getSelectedSlot)(void*);
static void* (*mc_getInput)(void*);                               // MinecraftClient::getInput() const -> MinecraftInputHandler*
static void* (*mih_getMoveTurnInput)(void*);                      // MinecraftInputHandler::getMoveTurnInput() -> MoveInput* (the one LocalPlayer::updateAi reads)
static void  (*mc_attackPress2)(void*);                           // fallback: handleDestoryOrAttackButtonPress()
static void  (*mc_attackPress)(void*);                            // MinecraftClient::handleDestoryOrAttackButtonPress()
static void  (*mc_attackRelease)(void*);                          // MinecraftClient::handleAttackActionButtonRelease()
static void  (*mc_placePress)(void*);                             // MinecraftClient::handleBuildOrInteractButtonPress()
static void  (*mc_placeRelease)(void*);                           // MinecraftClient::handleBuildActionButtonRelease()
static void  (*lp_setSneaking)(void*, bool);
static void* (*level_getHitResult)(void*);                        // Level::getHitResult(): HitResult at level+0x160, type at +0 (1 = entity), entity* at +0x20
static void  (*gm_attack)(void*, void*, void*);                   // GameMode::attack(Player&, Entity&)
static bool  (*mc_buildAction)(void*, void*);                     // MinecraftClient::handleBuildAction(BuildActionIntention&) - the game's own path, works online too
static void  (*lp_swing)(void*);
static void  (*opt_setFancyGfx)(void*, bool);
static bool  (*opt_getFancyGfx)(const void*);
static void  (*opt_setFancySky)(void*, bool);
static bool  (*opt_getFancySky)(const void*);
static void  (*opt_setViewDist)(void*, int);
static float (*opt_getSound)(const void*);                        // Options::getSound / setSound / getMusic / setMusic (0..1)
static void  (*opt_setSound)(void*, float);
static float (*opt_getMusic)(const void*);
static void  (*opt_setMusic)(void*, float);
static int   (*opt_getDiff)(const void*);                         // Options::getDifficulty / setDifficulty (0..3)
static void  (*opt_setDiff)(void*, int);
static bool  (*opt_getMulti)(const void*);                        // multiplayer game / LAN / Xbox Live / cellular data
static void  (*opt_setMulti)(void*, bool);
static bool  (*opt_getLan)(const void*);
static void  (*opt_setLan)(void*, bool);
static bool  (*opt_getXbox)(const void*);
static void  (*opt_setXbox)(void*, bool);
static bool  (*opt_getCell)(const void*);
static void  (*opt_setCell)(void*, bool);
static float (*opt_getSens)(const void*);                         // Options::getSensitivity / setSensitivity (0..1)
static void  (*opt_setSens)(void*, float);
static bool  (*opt_getInvY)(const void*);
static void  (*opt_setInvY)(void*, bool);
static bool  (*opt_getLefty)(const void*);                        // Options::isLeftHanded / setIsLeftHanded
static void  (*opt_setLefty)(void*, bool);
static bool  (*opt_getSplit)(const void*);
static void  (*opt_setSplit)(void*, bool);
static bool  (*opt_getSwap)(const void*);
static void  (*opt_setSwap)(void*, bool);
static bool  (*opt_getAJump)(const void*);
static void  (*opt_setAJump)(void*, bool);
static void  (*opt_save)(void*);                                  // Options::save()
static void  (*opt_setUsername)(void*, const void*);              // Options::setUsername(std::string const&)
static float (*opt_progMin)(void*, const void*);                  // Options::getProgressMin / Max / Value(Option const*)
static float (*opt_progMax)(void*, const void*);
static float (*opt_progVal)(void*, const void*);
static void  (*opt_setF)(void*, const void*, float);              // Options::set(Option const*, float)
static void  (*opt_setI)(void*, const void*, int);                // Options::set(Option const*, int): runs the game's observers (live GUI scale)
static void* g_vecPocket = nullptr;                               // Options::GUI_SCALE_OFFSET_POCKET_VALUES (std::vector<int>)
static void* g_vecNormal = nullptr;                               // Options::GUI_SCALE_OFFSET_VALUES
static jmethodID* g_mPick = nullptr;                              // MainActivity.pickImage(long) method id kept by the game
static int   (*plat_getW)(void*) = nullptr;                      // AppPlatform_android::getScreenWidth / getScreenHeight (pixels)
static int   (*plat_getH)(void*) = nullptr;
static void** g_platSingleton = nullptr;                          // AppPlatform::mSingleton
static int   (*opt_getGuiScale)(const void*);                     // Options::getGuiScale / setGuiScale
static void  (*opt_setGuiScale)(void*, int);
static void* (*client_getSoundEngine)(void*);                     // MinecraftClient::getSoundEngine()
static void  (*sound_playUI)(void*, const void*, float, float);  // SoundEngine::playUI(std::string const&, float volume, float pitch)
static void* g_objGui = nullptr;                                  // Options::Option::GUI_SCALE (object address)
static void* g_objDpad = nullptr;                                 // Options::Option::DPAD_SCALE
static const char* g_nameHolder = nullptr;                        // one-pointer COW string object (kept forever)
static void  (*ext_addServer)(void*, const void*, const void*, int);              // ExternalServerFile::addServer(name, host, port): adds and saves
static void  (*ext_editServer)(void*, int, const void*, const void*, int);        // ExternalServerFile::editServer(id, name, host, port): does NOT save
static void  (*ext_save)(void*);                                                  // ExternalServerFile::save()
static void  (*lp_requestRadius)(void*, int);                     // LocalPlayer::requestChunkRadius(int): the player's chunk radius (read by the renderer)
static void  (*lr_onViewRadius)(void*, bool);                     // LevelRenderer::onViewRadiusChanged(bool): rebuilds the render grid for the new radius (true = full rebuild)
static bool  (*abil_isFlying)(const void*);                       // Abilities::isFlying() (player + 0xd2c = Abilities)
static float (*abil_getFlySpeed)(const void*);
static float* (*entity_getVelocity)(void*);                       // Entity::getVelocity(): xd, yd, zd
static int   (*item_getMaxUseDuration)(void*);                    // > 0 for food / potions / bows
static bool  (*item_isThrowable)(void*);
static bool  (*item_isLiquidClip)(void*);                         // buckets, bottles                                  // LocalPlayer::swing()                      // LocalPlayer::setSneaking(bool)
static void* (*item_getHoverName)(const char**, void*);           // really returns std::string BY VALUE (sret)

static bool loadSymbols(void* h) {
    #define REQ(var, name) var = (decltype(var))dlsym(h, name); \
        if (!(var)) { LOG("missing REQUIRED symbol: %s", name); return false; }
    #define OPT(var, name) var = (decltype(var))dlsym(h, name); \
        if (!(var)) LOG("missing optional symbol: %s", name);
    REQ(client_getOptions,        "_ZN15MinecraftClient10getOptionsEv")
    REQ(client_getFont,           "_ZNK15MinecraftClient7getFontEv")
    REQ(sr_singleton,             "_ZN14ScreenRenderer9singletonEv")
    REQ(sr_fill,                  "_ZNK14ScreenRenderer4fillEiiiiRK5Color")
    OPT(sr_fillGradient,          "_ZN14ScreenRenderer12fillGradientEiiiiRK5ColorS2_")
    REQ(sr_drawString,            "_ZN14ScreenRenderer10drawStringEP4FontRKSsiiRK5Color")
    OPT(client_getLocalPlayer,    "_ZN15MinecraftClient14getLocalPlayerEv")
    OPT(client_toggleThirdPerson, "_ZN15MinecraftClient22_toggleThirdPersonViewEv")
    OPT(opt_setGamma,             "_ZN7Options8setGammaEf")
    OPT(opt_getGamma,             "_ZNK7Options8getGammaEv")
    OPT(opt_setFov,               "_ZN7Options14setFieldOfViewEf")
    OPT(opt_getFov,               "_ZNK7Options14getFieldOfViewEv")
    OPT(opt_setBob,               "_ZN7Options10setBobViewEb")
    OPT(opt_getBob,               "_ZNK7Options10getBobViewEv")
    OPT(opt_setSmooth,            "_ZN7Options15setSmoothCameraEb")
    OPT(opt_setHideGui,           "_ZN7Options10setHideGuiEb")
    OPT(opt_getHideGui,           "_ZNK7Options10getHideGuiEv")
    OPT(opt_setParticles,         "_ZN7Options23setParticleViewDistanceEf")
    OPT(opt_getParticles,         "_ZNK7Options23getParticleViewDistanceEv")
    OPT(opt_setPersp,             "_ZN7Options24setPlayerViewPerspectiveEi")
    OPT(opt_getPersp,             "_ZNK7Options24getPlayerViewPerspectiveEv")
    OPT(opt_getViewDist,          "_ZNK7Options21getViewDistanceChunksEv")
    OPT(player_setSprinting,      "_ZN11LocalPlayer12setSprintingEb")
    OPT(mob_dropHeldItem,         "_ZN3Mob12dropHeldItemEv")
    OPT(client_handleDrop,        "_ZN15MinecraftClient21handleDropButtonPressEv")
    OPT(mob_getArmor,             "_ZNK3Mob8getArmorE9ArmorSlot")
    OPT(item_isNull,              "_ZNK12ItemInstance6isNullEv")
    OPT(item_getMaxDamage,        "_ZNK12ItemInstance12getMaxDamageEv")
    OPT(item_getDamageValue,      "_ZNK12ItemInstance14getDamageValueEv")
    OPT(entity_getPos,            "_ZNK6Entity6getPosEv")
    OPT(entity_getRegion,         "_ZNK6Entity9getRegionEv")
    OPT(region_getHeightmap,      "_ZN11BlockSource12getHeightmapEii")
    OPT(region_getBlockID,        "_ZN11BlockSource10getBlockIDEiii")
    OPT(mob_isSneaking,           "_ZNK3Mob10isSneakingEv")
    OPT(region_hasChunksAt,       "_ZN11BlockSource11hasChunksAtERK8BlockPosi")
    OPT(client_getGuiData,        "_ZN15MinecraftClient10getGuiDataEv")
    OPT(client_getServer,         "_ZN15MinecraftClient9getServerEv")
    OPT(mc_isOnlineClient,        "_ZN9Minecraft14isOnlineClientEv")
    OPT(mc_getCommandParser,      "_ZN9Minecraft16getCommandParserEv")
    OPT(mc_getGameMode,           "_ZN9Minecraft11getGameModeEv")
    OPT(client_getLevelArchiver,  "_ZN15MinecraftClient16getLevelArchiverEv")
    OPT(client_getTextures,       "_ZNK15MinecraftClient11getTexturesEv")
    OPT(parser_clear,             "_ZN19ServerCommandParser5clearEv")
    OPT(cmds_setupServer,         "_ZN14ServerCommands19setupStandardServerER19ServerCommandParserR5Level")
    OPT(cmds_setupDebug,          "_ZN14ClientCommands10setupDebugER19ServerCommandParserR7Options")
    OPT(cmds_setupProfiling,      "_ZN14ClientCommands14setupProfilingER19ServerCommandParserR7Options")
    OPT(cmds_setupStandard,       "_ZN14ClientCommands13setupStandardER19ServerCommandParserR11LocalPlayerRN3mce12TextureGroupER13LevelArchiverR8GameMode")
    OPT(client_getConnectedServer,"_ZNK15MinecraftClient18getConnectedServerEv")
    OPT(client_sendLocalMessage,  "_ZN15MinecraftClient16sendLocalMessageERKSsS1_")
    OPT(entity_setPos,            "_ZN6Entity6setPosERK4Vec3")
    OPT(entity_getLevel,          "_ZN6Entity8getLevelEv")
    OPT(level_setTime,            "_ZN5Level7setTimeEi")
    OPT(player_setGameType,       "_ZN6Player17setPlayerGameTypeE8GameType")
    OPT(mob_heal,                 "_ZN3Mob4healEi")
    OPT(mob_getHealth,            "_ZNK3Mob9getHealthEv")
    OPT(level_getTime,            "_ZNK5Level7getTimeEv")
    OPT(level_setSpawn,           "_ZN5Level15setDefaultSpawnERK8BlockPos")
    OPT(player_addXp,             "_ZN6Player13addExperienceEi")
    OPT(player_addLevels,         "_ZN6Player9addLevelsEi")
    OPT(inv_clearSlot,            "_ZN9Inventory9clearSlotEi")
    OPT(player_getSelectedItem,   "_ZNK6Player15getSelectedItemEv")
    OPT(item_getId,               "_ZNK12ItemInstance5getIdEv")
    OPT(item_getAux,              "_ZNK12ItemInstance11getAuxValueEv")
    OPT(item_remove,              "_ZN12ItemInstance6removeEi")
    OPT(opt_getUsername,          "_ZNK7Options11getUsernameEv")
    OPT(entity_setNameTag,        "_ZN6Entity10setNameTagERKSs")
    OPT(entity_setNameTagVisible, "_ZN6Entity17setNameTagVisibleEb")
    OPT(disp_getRenderer,         "_ZN22EntityRenderDispatcher11getRendererE16EntityRendererId")
    OPT(er_renderText,            "_ZN14EntityRenderer10renderTextER6EntityRKSsff")
    OPT(entity_getRotation,       "_ZNK6Entity11getRotationEv")
    OPT(entity_setRot,            "_ZN6Entity6setRotERK4Vec2")
    OPT(disp_getInstance,         "_ZN22EntityRenderDispatcher11getInstanceEv")
    OPT(entity_getViewVector,     "_ZNK6Entity13getViewVectorEf")
    OPT(item_ctor,                "_ZN12ItemInstanceC1Eiii")
    OPT(player_drop,              "_ZN6Player4dropEPK12ItemInstanceb")
    OPT(gui_getScreenW,           "_ZNK7GuiData14getScreenWidthEv")
    OPT(gui_getScreenH,           "_ZNK7GuiData15getScreenHeightEv")
    OPT(fc_getContainerSize,      "_ZNK16FillingContainer16getContainerSizeEv")
    OPT(fc_getLinkedSlot,         "_ZNK16FillingContainer13getLinkedSlotEi")
    OPT(fc_getLinkedCount,        "_ZNK16FillingContainer19getLinkedSlotsCountEv")
    OPT(fc_swapSlots,             "_ZN16FillingContainer9swapSlotsEii")
    OPT(inv_getSelectedSlot,      "_ZNK9Inventory15getSelectedSlotEv")
    OPT(item_getHoverName,        "_ZNK12ItemInstance12getHoverNameEv")
    OPT(mc_getInput,              "_ZNK15MinecraftClient8getInputEv")
    OPT(mih_getMoveTurnInput,     "_ZN21MinecraftInputHandler16getMoveTurnInputEv")
    OPT(mc_attackPress,           "_ZN15MinecraftClient34handleDestroyOrInteractButtonPressEv")
    OPT(mc_attackPress2,          "_ZN15MinecraftClient32handleDestoryOrAttackButtonPressEv")
    OPT(mc_attackRelease,         "_ZN15MinecraftClient31handleAttackActionButtonReleaseEv")
    OPT(mc_placePress,            "_ZN15MinecraftClient32handleBuildOrInteractButtonPressEv")
    OPT(mc_placeRelease,          "_ZN15MinecraftClient30handleBuildActionButtonReleaseEv")
    if (!mc_attackPress) mc_attackPress = mc_attackPress2;
    OPT(level_getHitResult,       "_ZN5Level12getHitResultEv")
    OPT(gm_attack,                "_ZN8GameMode6attackER6PlayerR6Entity")
    OPT(mc_buildAction,           "_ZN15MinecraftClient17handleBuildActionER20BuildActionIntention")
    OPT(abil_isFlying,            "_ZNK9Abilities8isFlyingEv")
    OPT(abil_getFlySpeed,         "_ZNK9Abilities14getFlyingSpeedEv")
    OPT(entity_getVelocity,       "_ZNK6Entity11getVelocityEv")
    OPT(item_getMaxUseDuration,   "_ZNK12ItemInstance17getMaxUseDurationEv")
    OPT(item_isThrowable,         "_ZNK12ItemInstance11isThrowableEv")
    OPT(item_isLiquidClip,        "_ZN12ItemInstance16isLiquidClipItemEv")
    OPT(opt_setFancyGfx,          "_ZN7Options16setFancyGraphicsEb")
    OPT(opt_getFancyGfx,          "_ZNK7Options16getFancyGraphicsEv")
    OPT(opt_setFancySky,          "_ZN7Options13setFancySkiesEb")
    OPT(opt_getFancySky,          "_ZNK7Options13getFancySkiesEv")
    OPT(opt_setViewDist,          "_ZN7Options21setViewDistanceChunksEi")
    OPT(opt_getSound,             "_ZNK7Options8getSoundEv")
    OPT(opt_setSound,             "_ZN7Options8setSoundEf")
    OPT(opt_getMusic,             "_ZNK7Options8getMusicEv")
    OPT(opt_setMusic,             "_ZN7Options8setMusicEf")
    OPT(opt_getDiff,              "_ZNK7Options13getDifficultyEv")
    OPT(opt_setDiff,              "_ZN7Options13setDifficultyEi")
    OPT(opt_getMulti,             "_ZNK7Options18getMultiPlayerGameEv")
    OPT(opt_setMulti,             "_ZN7Options18setMultiPlayerGameEb")
    OPT(opt_getLan,               "_ZNK7Options16getServerVisibleEv")
    OPT(opt_setLan,               "_ZN7Options16setServerVisibleEb")
    OPT(opt_getXbox,              "_ZNK7Options18getXboxLiveVisibleEv")
    OPT(opt_setXbox,              "_ZN7Options18setXboxLiveVisibleEb")
    OPT(opt_getCell,              "_ZNK7Options21getCanUseCellularDataEv")
    OPT(opt_setCell,              "_ZN7Options21setCanUseCellularDataEb")
    OPT(opt_getSens,              "_ZNK7Options14getSensitivityEv")
    OPT(opt_setSens,              "_ZN7Options14setSensitivityEf")
    OPT(opt_getInvY,              "_ZNK7Options15getInvertYMouseEv")
    OPT(opt_setInvY,              "_ZN7Options15setInvertYMouseEb")
    OPT(opt_getLefty,             "_ZNK7Options12isLeftHandedEv")
    OPT(opt_setLefty,             "_ZN7Options15setIsLeftHandedEb")
    OPT(opt_getSplit,             "_ZNK7Options16getSplitControlsEv")
    OPT(opt_setSplit,             "_ZN7Options16setSplitControlsEb")
    OPT(opt_getSwap,              "_ZNK7Options19getSwapJumpAndSneakEv")
    OPT(opt_setSwap,              "_ZN7Options19setSwapJumpAndSneakEb")
    OPT(opt_getAJump,             "_ZNK7Options11getAutoJumpEv")
    OPT(opt_setAJump,             "_ZN7Options11setAutoJumpEb")
    OPT(opt_save,                 "_ZN7Options4saveEv")
    OPT(opt_setUsername,          "_ZN7Options11setUsernameERKSs")
    OPT(opt_progMin,              "_ZN7Options14getProgressMinEPKNS_6OptionE")
    OPT(opt_progMax,              "_ZN7Options14getProgressMaxEPKNS_6OptionE")
    OPT(opt_progVal,              "_ZN7Options16getProgressValueEPKNS_6OptionE")
    OPT(opt_setF,                 "_ZN7Options3setEPKNS_6OptionEf")
    OPT(opt_setI,                 "_ZN7Options3setEPKNS_6OptionEi")
    OPT(g_vecPocket,              "_ZN7Options30GUI_SCALE_OFFSET_POCKET_VALUESE")
    OPT(g_vecNormal,              "_ZN7Options23GUI_SCALE_OFFSET_VALUESE")
    OPT(g_mPick,                  "mMethodPickImage")
    OPT(plat_getW,                "_ZN19AppPlatform_android14getScreenWidthEv")
    OPT(plat_getH,                "_ZN19AppPlatform_android15getScreenHeightEv")
    OPT(g_platSingleton,          "_ZN11AppPlatform10mSingletonE")
    OPT(opt_getGuiScale,          "_ZNK7Options11getGuiScaleEv")
    OPT(opt_setGuiScale,          "_ZN7Options11setGuiScaleEi")
    OPT(client_getSoundEngine,    "_ZNK15MinecraftClient14getSoundEngineEv")
    OPT(sound_playUI,             "_ZN11SoundEngine6playUIERKSsff")
    OPT(g_objGui,                 "_ZN7Options6Option9GUI_SCALEE")
    OPT(g_objDpad,                "_ZN7Options6Option10DPAD_SCALEE")
    OPT(lp_requestRadius,         "_ZN11LocalPlayer18requestChunkRadiusEi")
    OPT(ext_addServer,            "_ZN18ExternalServerFile9addServerERKSsS1_i")
    OPT(ext_editServer,           "_ZN18ExternalServerFile10editServerEiRKSsS1_i")
    OPT(ext_save,                 "_ZN18ExternalServerFile4saveEv")
    OPT(lr_onViewRadius,          "_ZN13LevelRenderer19onViewRadiusChangedEb")
    OPT(lp_swing,                 "_ZN11LocalPlayer5swingEv")
    OPT(lp_setSneaking,           "_ZN11LocalPlayer11setSneakingEb")
    OPT(invGuiScale,              "_ZN7GuiData11InvGuiScaleE")
    #undef REQ
    #undef OPT
    return true;
}

// ============================ state ============================
static void* g_client = nullptr;
static void* g_player = nullptr;
static void* g_levelRenderer = nullptr;         // LevelRenderer*, caught in the renderClouds hook (called every frame while a world is shown)
static volatile int g_lrFrame = -100;           // g_frame of the last renderClouds call (the pointer is only trusted when this is fresh)
static int  g_vdPending = -1;                   // view distance (chunks) waiting to be pushed into the renderer, -1 = none
static char g_srvGuardPath[300], g_srvCachePath[300];   // crash guard of the server-list feature / last address read from the web
static char g_vdGuardPath[300];                 // exists while the live render-distance refresh runs (crash guard, kept if the game dies)
static void* g_localPlayer = nullptr;           // the local player, refreshed every frame
static int g_timeLock = -1;                     // >= 0: /timelock keeps the world time at this value
static char g_msgQueue[8][200];                 // extra answer lines, printed from the update hook
static int g_msgQueued = 0;
static void* g_nativeTriedFor = nullptr;        // the player for whom we already enabled the game's own commands
static bool g_nativeCmdDisabled = false;        // set when a previous start died while enabling them
static bool isLocalWorld();
static void registerNativeCommands(void* client);
static void localMsg(const char* msg);
static void setFreecam(bool on, void* client, void* opts);
static void installLookHook();                // installs the freecam look hook the first time freecam is switched on

static void* g_gameLib = nullptr;               // handle of libminecraftpe.so
static bool g_fcLook = false;                   // look-decoupling hook installed (turn + camera rotation)
static int g_yawIdx = 1;                        // which number of the rotation pair is the yaw (auto-detected)
static volatile int g_frame = 0;
static volatile int g_lastHudFrame = -100;
static volatile int g_lastOptFrame = -100;      // last frame the game's Options screen was drawn
static volatile bool g_optPage = false;         // the "LP" tab of our settings screen is selected
static volatile int  g_setTab = 0;              // our settings screen: 0 Game, 1 Video, 2 Controls, 3 LP
static volatile int  g_peek = 1;                // 1 = peek at the game's Name row, 2 = at its Texture Packs row
static volatile bool g_setNative = false;       // the person opened the game's own settings (until the screen is left)
static unsigned g_setPend = 0, g_setTogPend = 0;  // slider values / switch taps waiting for the game thread (bit = SI_* id)
static float g_setReq[32];
static volatile int g_vdOnRelease = 0;          // a render distance slider was released: push it into the renderer
static bool g_setDirty = false;                 // Options changed here: save them when the screen is left
static float g_optW = 515.f;                    // screen size in GUI units (read from the game)
static float g_guiW = 515.f, g_guiH = 240.f;

enum { B_VIEW, B_FPS, B_ARMOR, B_LIGHT, B_JOY, B_OFFHAND,
       B_NOCLOUD, B_NOSTAR, B_CLEAR, B_OUTLINE, B_AUTOSPR, B_NOBOB, B_SMOOTH,
       B_Q, B_FREECAM, B_NOPART, B_POS, B_MAP, B_EDIT,
       B_KEEPINV, B_NOSOUL, B_CMDS, B_CLOCK, B_NOHURT, B_ZOOM, B_NAMES,
       B_ATTACK, B_PLACE, B_JUMP, B_SNEAK, B_BREAK, B_COUNT };
static const int R_RESET = B_COUNT;                              // "reset layout" action

// short names of the in-game buttons
static const char* SHORTL[B_COUNT] = {
    "F5", "FPS", "ARMOR", "LIGHT", "JOY", "OFFHAND",
    "CLOUD", "STAR", "CLEAR", "OUTLINE", "SPRINT", "BOB", "SMOOTH",
    "DROP", "CAM", "PART", "XYZ", "MAP", "EDIT",
    "KEEP", "SOUL", "CMD", "12:00 DAY 1", "HURT", "ZOOM 3", "NAMES",
    "ATTACK", "PLACE", "JUMP", "SNEAK", "BREAK"};
// features that can have a button on the screen (Options: BUTTONS section)
static bool isButtonFeature(int i) {
    return !(i == B_FPS || i == B_ARMOR || i == B_POS || i == B_MAP || i == B_KEEPINV || i == B_CMDS || i == B_NAMES);
}
static volatile bool g_on[B_COUNT] = {
    false, true, false, false, false, false,
    false, false, false, true, false, false, false,
    false, false, false, true, true, false,
    false, false, false, false, false, false, false,
    false, false, false, false, false};
static unsigned g_pending = 0;                  // feature actions waiting for the game thread
static unsigned g_pending2 = 0;                 // "BTN" switches waiting for the game thread

// layout, GUI units: minimap top-left, info text to its right
static const int MAP_CELLS = 64, MAP_DEF_X = 2, MAP_DEF_Y = 2;   // the map position/size can be edited (Edit Button)

// ---- in-game buttons (enabled with the BTN switch on the Options page)
static bool g_btnOn[B_COUNT];
static int g_btnX[B_COUNT], g_btnY[B_COUNT];    // -1 = default position (stacked on the right)
static int g_btnW[B_COUNT], g_btnH[B_COUNT];    // 0 = default size
static bool g_editMode = false;                 // drag / resize the in-game buttons
static int g_editSel = -1;
static bool g_cfgDirty = false;

static void resetButtons() {
    for (int i = 0; i < B_COUNT; i++) { g_btnX[i] = -1; g_btnY[i] = -1; g_btnW[i] = 0; g_btnH[i] = 0; }
}

// ---- touch controls: our own Attack / Place / Jump / Sneak / D-pad buttons (graphic, editable like all buttons)
static bool isHoldBtn(int i) { return i == B_JOY || i == B_ATTACK || i == B_PLACE || i == B_JUMP || i == B_SNEAK || i == B_BREAK; }
static bool isGfxBtn(int i)  { return isHoldBtn(i) || i == B_AUTOSPR; }
static volatile unsigned g_holdMask = 0;        // bit i = hold button i is held down (touch thread -> game thread)
static volatile unsigned g_dpadMask = 0;        // bit c = D-pad cell c is held (cells 0..8, row by row; 4 = centre = sneak)
static int g_holdBtn[16], g_dpadCell[16];       // per touch pointer
static int g_ctrlMode = 0;                      // preset in use: 0 off (game's own), 1 joystick+tap, 2 d-pad+tap, 3 joystick+crosshair
static int g_ctrlSel = 1;                       // radio selection in the Touch Controls page (not applied until SELECT)
static volatile int g_ctrlApply = 0;            // SELECT pressed: preset number + 1 (touch thread -> game thread)
static bool g_dpFlipX = false, g_dpFlipY = false;   // fix for mirrored D-pad directions (axis signs are unverified)
static volatile bool g_ctrlPage = false;        // the Touch Controls sub page is open inside Options
static volatile int g_dbgTick = 0, g_dbgSame = 0, g_dbgAtk = 0, g_dbgPlace = 0, g_dbgJump = 0, g_dbgDpad = 0;   // shown on the Touch Controls page
static bool g_hideNative = true;
static char g_fpsGuardPath[300];                 // exists while the Max FPS hook is being proven (crash guard)
static char g_glGuardPath[300];                 // exists while the GL layer is being proven (crash guard)
static int  g_cfgVer = 0;                        // 2 = default button layout like the Horizon client (older files get it once)
static bool g_glOn = true;                       // draw the control buttons with one OpenGL pass at the end of the frame (fast)
static const int AV_N = 64;                      // profile photo, mosaic fallback: 64 x 64 cells
static const int AV_T = 256;                     // profile photo texture: 256 x 256
static Color g_avCol[AV_N * AV_N];
static unsigned char g_avRGB[AV_T * AV_T * 3];   // the photo (centre square, 256 x 256)
static unsigned char g_avRGBA[AV_T * AV_T * 4];  // baked for the GPU: round photo + gold ring, soft edge
static volatile bool g_avHas = false, g_avTexDirty = false, g_avDraw = false;
static volatile bool g_bnDraw = false;                                          // banner picture (Play screen): one more textured quad
static bool g_bnDirty = false;
static unsigned g_bnTex = 0;
static unsigned char* g_bnPix = nullptr;
static int g_bnW = 0, g_bnH = 0;
static float g_bnQ[24];
static unsigned g_avTex = 0;
static float g_avQ[24];                          // the one quad for the photo (GUI units)
static bool g_glassOn = true;                    // joystick base drawn as translucent glass (fillGradient keeps the alpha)
static bool g_lightBtn = false;                  // simple buttons: 5 fills + icon mask instead of the full sprite (faster)
static int  g_boost = 0;                         // FPS boost: 0 off, 1 boost (no fancy graphics / skies, view distance 8), 2 max (view distance 5)
static volatile bool g_boostApply = false;
static int  g_fpsMode = 0;                       // Max FPS: 0 = game default, 1 = 60, 2 = 90, 3 = 120 (frame-rate hint to Android)                 // hide (and disable) the game's own touch buttons while a preset is on
static volatile float g_cmdYa = 0.f, g_cmdXa = 0.f;   // last values we wrote into the game's move input (0 = idle)
static int g_yaFwd = 0, g_xaRight = 0;           // learned: +1 = ya>0 is forward / xa>0 is right, -1 = opposite, 0 = not learned yet
static float g_calF = 0.f, g_calS = 0.f;
static float g_natDx = 0.f, g_natDy = 0.f;       // finger movement of ordinary look touches (GUI units), used to learn the look speed and signs
static float g_holdDx = 0.f, g_holdDy = 0.f;     // finger movement on the Attack / Place buttons: turns the camera
static float g_lastTx[16], g_lastTy[16];
static float g_kYaw = 0.f, g_kPitch = 0.f;       // degrees of camera turn per GUI unit of finger movement (with sign), learned
static bool g_kYawOk = false, g_kPitchOk = false;
static volatile float g_joyX = 0.f, g_joyY = 0.f;   // joystick: x right +, y down + (-1..1), 0 when released
static volatile int g_dbgTouch = 0, g_dbgHit = 0, g_dbgJoy = 0;
static int joySize() { return g_btnW[B_JOY] > 0 ? g_btnW[B_JOY] : (int)(g_guiH * 0.34f); }
static int gfxSize() { int s = (int)(g_guiH * 0.14f); return s < 24 ? 24 : (s > 48 ? 48 : s); }

static int defBtnW(int i) {
    if (i == B_OFFHAND) return 74;                     // shows the offhand item name + count
    int w = (int)strlen(SHORTL[i]) * 6 + 8;
    return w < 22 ? 22 : w;
}

static int mapCell() { return g_btnW[B_MAP] > 0 ? g_btnW[B_MAP] : 2; }   // gui units per map cell (1..3), default 2

static bool inGameRect(int i, int* x, int* y, int* w, int* h) {
    if (i == B_MAP) {                                  // the minimap is editable like a button
        if (!g_on[B_MAP]) return false;
        *w = *h = MAP_CELLS * mapCell();
        *x = g_btnX[B_MAP] >= 0 ? g_btnX[B_MAP] : MAP_DEF_X;
        *y = g_btnY[B_MAP] >= 0 ? g_btnY[B_MAP] : MAP_DEF_Y;
        return true;
    }
    if (i < 0 || i >= B_COUNT || !g_btnOn[i] || i == B_BREAK) return false;
    if (i == B_JOY) {                                  // square joystick base, g_btnW = size
        int sz = joySize();
        *w = *h = sz;
        *x = g_btnX[i] >= 0 ? g_btnX[i] : (int)(g_guiW * 0.15f) - sz / 2;
        *y = g_btnY[i] >= 0 ? g_btnY[i] : (int)(g_guiH * 0.64f) - sz / 2;
        return true;
    }
    if (isGfxBtn(i)) {                                 // square graphic buttons, default place on the right edge
        int sz = g_btnW[i] > 0 ? g_btnW[i] : gfxSize();
        *w = *h = sz;
        if (g_btnX[i] >= 0) { *x = g_btnX[i]; *y = g_btnY[i]; return true; }
        float fx = 0.858f, fy = 0.535f;                                // fractions of the screen (centres), same as Horizon's defaults
        switch (i) {
        case B_PLACE:   fx = 0.935f; fy = 0.22f; break;
        case B_JUMP:    fx = 0.935f; fy = 0.43f; break;
        case B_SNEAK:   fx = 0.935f; fy = 0.64f; break;
        case B_ATTACK:  fx = 0.858f; fy = 0.30f; break;
        case B_BREAK:   fx = 0.858f; fy = 0.77f; break;
        default:        fx = 0.858f; fy = 0.535f; break;               // sprint
        }
        *x = (int)(g_guiW * fx) - *w / 2;
        *y = (int)(g_guiH * fy) - *h / 2;
        return true;
    }
    *w = g_btnW[i] > 0 ? g_btnW[i] : defBtnW(i);
    *h = g_btnH[i] > 0 ? g_btnH[i] : 11;
    if (g_btnX[i] >= 0) { *x = g_btnX[i]; *y = g_btnY[i]; }
    else {
        int slot = 0;
        for (int j = 0; j < i; j++) if (g_btnOn[j] && g_btnX[j] < 0 && !isGfxBtn(j)) slot++;
        int right = g_ctrlMode != 0 ? (int)(g_guiW * 0.78f) : (int)g_guiW - 8;     // leave the right side to the control buttons
        *x = right - *w - (slot / 8) * 62;
        *y = 24 + (slot % 8) * 16;
    }
    return true;
}

// Edit panel (shown while editing the buttons). Row 1: move < > ^ v, STEP (1/2/4/8 units), RESET (this button), DONE.
// Row 2: width -/+, height -/+, whole size -/+.
static const int EP_N = 13;
static const char* EP_LABEL[EP_N] = {"<", ">", "^", "v", "STEP", "RESET", "DONE", "W-", "W+", "H-", "H+", "S-", "S+"};
static const int EP_STEPS[4] = {1, 2, 4, 8};
static int g_editStep = 1;
static bool tbRect(int k, int* x, int* y, int* w, int* h) {
    if (k < 0 || k >= EP_N) return false;
    int row = k < 7 ? 0 : 1, col = k < 7 ? k : k - 7, cnt = row == 0 ? 7 : 6;
    *x = (int)g_guiW / 2 - cnt * 17 + col * 34; *y = 36 + row * 15; *w = 32; *h = 13;
    return true;
}

static float g_origGamma = -1.f, g_origFov = -1.f, g_origPart = -1.f, g_zoomOrigFov = -1.f;
static int g_zoomLevel = 0;                    // 0 = normal, 1..3 = zoomed in
static const float ZOOM_FOV[3] = {50.f, 35.f, 20.f};
static int g_origBob = -1;
static int g_fovStep = 0;
static const float FOVS[3] = {70.f, 90.f, 110.f};
static int g_fps = 0;

// ---- freecam state
static volatile bool g_freecam = false;
static bool g_freecamReady = false;          // both freecam hooks installed
static Vec3 g_camOff = {0.f, 0.f, 0.f};      // camera offset from the player
static int g_origPersp = -1;
static const float FC_MOVE_MUL = 3.0f;       // horizontal speed multiplier
static const float FC_VERT_SPEED = 8.0f;     // blocks per second while sneaking (= down)
static uintptr_t g_rngMove = 0, g_rngComp = 0, g_rngFrom = 0;
static uintptr_t g_rngPrep = 0, g_rngLevel = 0;   // EntityRenderDispatcher::prepare (name tag billboard), LevelRenderer::renderLevel
static float g_fcRot[2] = {0.f, 0.f};         // freecam: the camera's own rotation (the body keeps its rotation)
static const float FC_MAX_H = 48.f;           // max horizontal distance of the camera from the player (chunks only load around the player)
static const float FC_MAX_UP = 48.f, FC_MAX_DOWN = 24.f;
static void fcClamp() {                       // keep the camera inside the area the game keeps loaded
    float h = __builtin_sqrtf(g_camOff.x * g_camOff.x + g_camOff.z * g_camOff.z);
    if (h > FC_MAX_H) { float k = FC_MAX_H / h; g_camOff.x *= k; g_camOff.z *= k; }
    if (g_camOff.y > FC_MAX_UP) g_camOff.y = FC_MAX_UP;
    if (g_camOff.y < -FC_MAX_DOWN) g_camOff.y = -FC_MAX_DOWN;
}

static const Color C_ON   = {0.2f, 0.9f, 0.3f, 1.f};
static const Color C_OFF  = {1.f, 1.f, 1.f, 1.f};
static const Color C_BG   = {0.f, 0.f, 0.f, 0.85f};     // black buttons
static const Color C_CYAN = {0.3f, 0.9f, 1.0f, 1.f};
static const Color C_YELLOW = {1.0f, 0.9f, 0.2f, 1.f};
static const Color C_RED  = {1.0f, 0.3f, 0.3f, 1.f};
static const Color C_BTN_BG = {0.f, 0.f, 0.f, 0.60f};         // in-game buttons: off
static const Color C_BTN_ON = {0.10f, 0.55f, 0.20f, 0.85f};   // in-game buttons: feature on

static long long nowMs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static float invScale() {
    float s = invGuiScale ? *invGuiScale : 0.f;
    return s > 0.f ? s : 1.f;
}

// ============================ drawing ============================
// minIntervalMs > 0: a changed text is only swapped in at that rate (keeps the
// number of permanent strings small for fast-changing live data).
static void text(int slot, void* sr, void* font, const char* s, int x, int y,
                 const Color* c, int minIntervalMs = 0) {
    TextSlot& t = g_slots[slot];
    long long now = nowMs();
    bool changed = !t.ref || strcmp(t.text, s) != 0;
    if (changed && (!t.ref || minIntervalMs <= 0 || now - t.changedMs >= minIntervalMs)) {
        const void* r = makeStr(s);
        if (!r) return;
        t.ref = r;
        strncpy(t.text, s, sizeof t.text - 1);
        t.text[sizeof t.text - 1] = 0;
        t.changedMs = now;
    }
    sr_drawString(sr, font, t.ref, x, y, c);
}

// ---------------- minimap ----------------
// Top-down view of the surface around the player, north (-Z) up, east (+X) right.
// Colours come from the legacy block id. The game draws fills a little later
// than we call it and keeps the colour pointer, so every colour lives in a
// permanent palette. To stay smooth the grid is built a few cells per frame
// (time budget), published only when complete, merged into big rectangles
// (few draw calls) and shifted every frame so it scrolls with the player.
static const int ZOOMS[3] = {1, 2, 4};              // blocks per map cell (default: 1 -> 64 blocks wide)
static int g_zoomStep = 0;                         // 0 = 1 block per cell (sharpest)
struct Rect { unsigned char i0, i1, j0, j1; unsigned short key; };
static Rect g_rects[MAP_CELLS * MAP_CELLS];
static int g_rectCount = 0;
static unsigned short g_pubKey[MAP_CELLS * MAP_CELLS];     // grid being drawn
static unsigned short g_buildKey[MAP_CELLS * MAP_CELLS];   // grid under construction
static int g_buildHeights[MAP_CELLS * MAP_CELLS];
static int g_buildPos = 0;
static bool g_building = false;
static bool g_mapDirty = true;
static bool g_reanchor = true;                       // next build centres on the player
static bool g_bShade = true;                         // relief shading
static int g_bStride = 1;                            // map detail: 1 = every block, 2 / 4 = coarser (much faster, far fewer fills)
static int g_bCx = 0, g_bCz = 0, g_bPy = 0, g_bZoom = 2, g_bKnown = 0;
static int g_pubCx = 0, g_pubCz = 0, g_pubZoom = 2;
static bool g_pubValid = false;
static long long g_mapMs = 0;
static void* g_mapPlayer = nullptr;
static int g_mapStatus = 0;     // 0 ok, 1 chunks not loaded, 2 no data, 3 missing symbol, 4 no region
static Color g_pal[256 * 3];                         // [id*3+shade]
static bool g_blockTransparent[256];
static bool g_blockInit = false;
static const Color MAP_FRAME = {0.f, 0.f, 0.f, 0.9f};
static const Color MAP_ME    = {1.f, 0.15f, 0.15f, 1.f};

static long long nowUs() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static void initBlockColors() {
    static Color base[256];
    for (int i = 0; i < 256; i++) base[i] = {0.45f, 0.45f, 0.45f, 1.f};
    struct E { int id; float r, g, b; };
    static const E T[] = {
        {1, .50f, .50f, .50f}, {2, .45f, .76f, .28f}, {3, .50f, .35f, .20f}, {4, .45f, .45f, .45f},
        {5, .65f, .52f, .30f}, {7, .18f, .18f, .18f}, {8, .20f, .35f, .85f}, {9, .20f, .35f, .85f},
        {10, .95f, .45f, .10f}, {11, .95f, .45f, .10f}, {12, .87f, .82f, .55f}, {13, .55f, .50f, .48f},
        {14, .70f, .65f, .40f}, {15, .60f, .52f, .45f}, {16, .35f, .35f, .35f}, {17, .30f, .20f, .09f},
        {18, .05f, .30f, .06f}, {24, .80f, .75f, .50f}, {45, .60f, .30f, .25f}, {48, .30f, .45f, .30f},
        {49, .10f, .05f, .15f}, {60, .45f, .30f, .15f}, {78, .95f, .95f, 1.f}, {79, .60f, .80f, .95f},
        {80, .95f, .95f, 1.f}, {81, .10f, .50f, .15f}, {82, .60f, .62f, .70f}, {86, .85f, .50f, .10f},
        {87, .45f, .15f, .15f}, {88, .35f, .25f, .20f}, {89, .95f, .85f, .40f}, {98, .48f, .48f, .48f},
        {110, .45f, .38f, .45f}, {121, .85f, .85f, .60f}, {161, .07f, .34f, .09f}, {162, .28f, .19f, .09f},
        {172, .60f, .35f, .25f}, {174, .70f, .85f, .95f}, {155, .90f, .90f, .88f}, {43, .55f, .55f, .55f},
        {21, .25f, .35f, .70f}, {56, .45f, .80f, .85f}, {73, .60f, .25f, .25f}, {74, .60f, .25f, .25f}, {129, .30f, .75f, .40f},
        {9, .20f, .35f, .85f}, {44, .55f, .55f, .55f}, {53, .60f, .48f, .28f}, {67, .45f, .45f, .45f}, {85, .60f, .48f, .28f},
    };
    for (const E& e : T) base[e.id] = {e.r, e.g, e.b, 1.f};
    for (int id = 0; id < 256; id++) {
        static const float M[3] = {0.72f, 1.0f, 1.22f};   // darker / normal / lighter
        for (int sh = 0; sh < 3; sh++) {
            Color c = base[id];
            c.r = c.r * M[sh] > 1.f ? 1.f : c.r * M[sh];
            c.g = c.g * M[sh] > 1.f ? 1.f : c.g * M[sh];
            c.b = c.b * M[sh] > 1.f ? 1.f : c.b * M[sh];
            g_pal[id * 3 + sh] = c;
        }
    }
    // plants, torches, rails, doors ...: skipped so the ground below shows instead
    static const int P[] = {6, 27, 28, 30, 31, 32, 37, 38, 39, 40, 50, 51, 55, 59, 63, 64, 65, 66, 68, 69,
                            70, 71, 72, 75, 76, 77, 83, 106, 111, 141, 142, 157, 175, 176, 177};
    for (int id : P) g_blockTransparent[id] = true;
    g_blockInit = true;
}

// Greedy merge of equal cells into rectangles: far fewer fills per frame.
static void buildRects() {
    static bool used[MAP_CELLS * MAP_CELLS];
    memset(used, 0, sizeof used);
    g_rectCount = 0;
    for (int j = 0; j < MAP_CELLS; j++) {
        for (int i = 0; i < MAP_CELLS; i++) {
            if (used[j * MAP_CELLS + i]) continue;
            unsigned short key = g_pubKey[j * MAP_CELLS + i];
            if (key == 0xFFFF) { used[j * MAP_CELLS + i] = true; continue; }   // unknown: not drawn
            int i1 = i + 1;
            while (i1 < MAP_CELLS && !used[j * MAP_CELLS + i1] && g_pubKey[j * MAP_CELLS + i1] == key) i1++;
            int j1 = j + 1;
            while (j1 < MAP_CELLS) {
                bool ok = true;
                for (int x = i; x < i1; x++)
                    if (used[j1 * MAP_CELLS + x] || g_pubKey[j1 * MAP_CELLS + x] != key) { ok = false; break; }
                if (!ok) break;
                j1++;
            }
            for (int y = j; y < j1; y++)
                for (int x = i; x < i1; x++) used[y * MAP_CELLS + x] = true;
            Rect& r = g_rects[g_rectCount++];
            r.i0 = (unsigned char)i; r.i1 = (unsigned char)i1;
            r.j0 = (unsigned char)j; r.j1 = (unsigned char)j1; r.key = key;
        }
    }
}

static void clearMap() {
    memset(g_pubKey, 0xFF, sizeof g_pubKey);
    g_rectCount = 0;
    g_pubValid = false;
    g_building = false;
    g_mapDirty = true;
    g_reanchor = true;
}

static int blockIdAt(void* region, int x, int y, int z) {
    alignas(8) unsigned char buf[16];
    memset(buf, 0, sizeof buf);
    region_getBlockID(buf, region, x, y, z);          // BlockID comes back through a hidden pointer
    return buf[0];
}

static bool startBuild(void* player) {
    if (!entity_getPos || !entity_getRegion || !region_getHeightmap || !region_getBlockID ||
        !region_hasChunksAt) { g_mapStatus = 3; return false; }
    const float* pos = entity_getPos(player);
    void* region = entity_getRegion(player);
    if (!pos || !region) { g_mapStatus = 4; return false; }
    if (!g_blockInit) initBlockColors();

    g_bZoom = ZOOMS[g_zoomStep];
    if (g_pubValid && !g_reanchor && g_pubZoom == g_bZoom) {          // refresh: keep the map where it is
        g_bCx = g_pubCx;
        g_bCz = g_pubCz;
    } else {                                                          // (re)centre on the player
        g_bCx = (int)__builtin_floorf(pos[0]);
        g_bCz = (int)__builtin_floorf(pos[2]);
    }
    g_reanchor = false;
    g_bShade = true;
    {                                                                 // choose the detail: coarser on servers / slow phones / busy maps
        bool local = isLocalWorld();
        int st = local ? 1 : 2;
        if (g_fps > 0 && g_fps < 12) st = local ? 2 : 4;
        if (g_rectCount > 1800) st *= 2;
        g_bStride = st > 4 ? 4 : st;
    }
    g_bPy = (int)__builtin_floorf(pos[1]);

    // never touch blocks of chunks that are not loaded yet (e.g. while joining a server)
    int centre[3] = {g_bCx, 64, g_bCz};
    if (!region_hasChunksAt(region, centre, (MAP_CELLS / 2) * g_bZoom + 2)) { g_mapStatus = 1; return false; }

    g_buildPos = 0;
    g_bKnown = 0;
    g_building = true;
    g_mapDirty = false;
    return true;
}

// Continue building for at most budgetUs microseconds; publish when complete.
static void stepBuild(void* player, long long budgetUs) {
    void* region = entity_getRegion ? entity_getRegion(player) : nullptr;
    if (!region) { g_building = false; return; }
    const int half = MAP_CELLS / 2;
    const int st = g_bStride;
    const int sg = MAP_CELLS / st;                      // size of the sampled grid
    const int total = sg * sg;
    long long t0 = nowUs();
    while (g_buildPos < total) {
        int sidx = g_buildPos++;
        int sj = sidx / sg, si = sidx % sg;
        int i = si * st, j = sj * st;                   // top-left cell of this sample (covers st x st cells)
        int idx = j * MAP_CELLS + i;
        int wx = g_bCx + (i - half) * g_bZoom + (st * g_bZoom) / 2;
        int wz = g_bCz + (j - half) * g_bZoom + (st * g_bZoom) / 2;
        int h = region_getHeightmap(region, wx, wz);
        int top, steps;
        if (h >= 1 && h <= 128) { top = h > 127 ? 127 : h; steps = 8; }          // heightmap looks valid
        else {                                                                   // otherwise start near the neighbour's height
            int hint = i >= st ? g_buildHeights[idx - st] : (j >= st ? g_buildHeights[idx - st * MAP_CELLS] : 0);
            top = (hint > 0 ? hint + 6 : g_bPy + 6);
            if (top > 127) top = 127;
            steps = 36;
        }
        int y = top, id = 0;
        for (int k = 0; k < steps && y > 0; k++, y--) {
            id = blockIdAt(region, wx, y, wz);
            if (id != 0 && !g_blockTransparent[id]) break;
            id = 0;
        }
        unsigned short key = 0xFFFF;
        int ycell = 0;
        if (id != 0) {
            int shade = 1;                                    // 0 darker, 1 normal, 2 lighter
            if (id == 8 || id == 9) {                         // water: depth decides the shade (deep = dark)
                int d = 0;
                for (int yy = y - 1; yy > 0 && d < 8; yy--) {
                    int bb = blockIdAt(region, wx, yy, wz);
                    if (bb == 8 || bb == 9) d++; else break;
                }
                shade = d >= 5 ? 0 : (d >= 2 ? 1 : 2);
            } else if (g_bShade && i >= st && j >= st) {
                int hn = g_buildHeights[(j - st) * MAP_CELLS + (i - st)];
                if (hn > 0) shade = y > hn ? 2 : (y < hn ? 0 : 1);
            }
            key = (unsigned short)(id * 3 + shade);
            ycell = y;
            g_bKnown++;
        }
        for (int dj = 0; dj < st; dj++)
            for (int di = 0; di < st; di++) {
                g_buildKey[(j + dj) * MAP_CELLS + i + di] = key;
                g_buildHeights[(j + dj) * MAP_CELLS + i + di] = ycell;
            }
        if ((g_buildPos & 7) == 0 && nowUs() - t0 > budgetUs) return;       // finish next frame
    }
    memcpy(g_pubKey, g_buildKey, sizeof g_pubKey);
    g_pubCx = g_bCx; g_pubCz = g_bCz; g_pubZoom = g_bZoom; g_pubValid = true;
    buildRects();
    g_mapStatus = g_bKnown ? 0 : 2;
    g_building = false;
    g_mapMs = nowMs();
}

static void drawMap(void* sr, void* font, void* client, int mx, int my, int cell) {
    long long now = nowMs();
    void* player = client_getLocalPlayer ? client_getLocalPlayer(client) : nullptr;
    if (player != g_mapPlayer) {                       // new world / joined a server: wait a bit
        g_mapPlayer = player;
        clearMap();
        g_mapMs = now + 2500;
    }

    // The map is rebuilt rarely (terrain refresh) and in small time slices, so it does not lag -
    // especially on servers, where the refresh is even gentler and slow phones get smaller slices.
    static long long localCheckMs = 0;
    static bool local = true;
    if (now - localCheckMs > 1000) { localCheckMs = now; local = isLocalWorld(); }
    const long long refreshMs = local ? 250 : 1500;    // servers: gentler
    const long long budgetUs = local ? 2500 : 1200;
    if (player && now >= g_mapMs) {
        if (!g_building && (g_mapDirty || now - g_mapMs >= refreshMs)) {
            if (!startBuild(player)) g_mapMs = now;    // try again shortly
        }
        if (g_building) stepBuild(player, budgetUs);
    }

    // the red dot moves over the map; near the edge the map is re-centred on the player
    const float half = MAP_CELLS / 2.f;
    float dotX = half, dotZ = half;
    if (g_pubValid && player && entity_getPos) {
        const float* pos = entity_getPos(player);
        if (pos) {
            dotX = half + (pos[0] - g_pubCx) / (float)g_pubZoom;
            dotZ = half + (pos[2] - g_pubCz) / (float)g_pubZoom;
            float offX = dotX - half, offZ = dotZ - half;
            if (!g_building && (__builtin_fabsf(offX) > half - 8.f || __builtin_fabsf(offZ) > half - 8.f)) {
                g_reanchor = true;
                g_mapDirty = true;
            }
        }
    }
    if (dotX < 0.f) dotX = 0.f;
    if (dotX > MAP_CELLS - 1.f) dotX = MAP_CELLS - 1.f;
    if (dotZ < 0.f) dotZ = 0.f;
    if (dotZ > MAP_CELLS - 1.f) dotZ = MAP_CELLS - 1.f;

    const int S = MAP_CELLS * cell;                    // map size on the screen (GUI units)
    sr_fill(sr, mx - 2, my - 2, mx + S + 2, my + S + 2, &MAP_FRAME);
    if (g_blockInit) {
        for (int n = 0; n < g_rectCount; n++) {
            const Rect& r = g_rects[n];
            sr_fill(sr, mx + r.i0 * cell, my + r.j0 * cell, mx + r.i1 * cell, my + r.j1 * cell, &g_pal[r.key]);
        }
    }
    int cx = mx + (int)(dotX * cell);                  // player marker (moves over the map)
    int cy = my + (int)(dotZ * cell);
    sr_fill(sr, cx - 1, cy - 1, cx + cell + 1, cy + cell + 1, &MAP_ME);
    if (player && entity_getViewVector) {              // little white dot in the direction you look
        float v[3] = {0.f, 0.f, 0.f};
        entity_getViewVector(v, player, 1.0f);
        float len = __builtin_sqrtf(v[0] * v[0] + v[2] * v[2]);
        if (len > 0.2f) {
            int fx = cx + (int)(v[0] / len * (3.5f * cell)), fz = cy + (int)(v[2] / len * (3.5f * cell));
            sr_fill(sr, fx, fz, fx + 2, fz + 2, &C_OFF);
        }
    }

    // compass letters on the edges
    text(SL_MAPN,     sr, font, "N", mx + S / 2 - 2, my + 1,          &C_YELLOW);
    text(SL_MAPC + 0, sr, font, "E", mx + S - 8,     my + S / 2 - 4,  &C_YELLOW);
    text(SL_MAPC + 1, sr, font, "S", mx + S / 2 - 2, my + S - 9,      &C_YELLOW);
    text(SL_MAPC + 2, sr, font, "W", mx + 2,         my + S / 2 - 4,  &C_YELLOW);
    if (g_mapStatus != 0 && !g_pubValid) {             // tell why the map is empty
        static const char* ST[5] = {"", "LOADING", "NO DATA", "NO SYM", "NO REGION"};
        text(SL_MAPS, sr, font, ST[g_mapStatus], mx + 14, my + S / 2 + 8, &C_RED);
    }
}

// ---------------- saved settings ----------------
// Button layout and the simple on/off flags are saved in the app's data folder.
static char g_cfgPath[300];
static char g_avPath[300] = "";                      // saved profile photo (256x256 RGB)
static int g_profColor = 0;                         // profile picture colour (0..7)
static volatile bool g_profSave = false;            // colour changed: write the config on the game thread
static char g_nameGuardPath[300];                   // exists while the first item-name lookup runs (crash guard)
static char g_guardPath[300];                       // exists while the game's commands are being enabled (crash guard)

static bool persistFlag(int i) {
    return i == B_FPS || i == B_ARMOR || i == B_NOCLOUD || i == B_NOSTAR ||
           i == B_CLEAR || i == B_OUTLINE || i == B_AUTOSPR || i == B_POS || i == B_MAP ||
           i == B_KEEPINV || i == B_NOSOUL || i == B_CMDS || i == B_NOHURT || i == B_NAMES;
}

static void cfgInitPath() {
    char name[200] = {0};
    FILE* f = fopen("/proc/self/cmdline", "r");
    if (f) { size_t n = fread(name, 1, sizeof name - 1, f); name[n] = 0; fclose(f); }
    char* colon = strchr(name, ':');
    if (colon) *colon = 0;
    if (!name[0]) return;
    snprintf(g_cfgPath, sizeof g_cfgPath, "/data/data/%s/lp_buttons2.cfg", name);
    snprintf(g_avPath, sizeof g_avPath, "/data/data/%s/lp_avatar.raw", name);
    snprintf(g_guardPath, sizeof g_guardPath, "/data/data/%s/lp_cmd.guard", name);
    snprintf(g_nameGuardPath, sizeof g_nameGuardPath, "/data/data/%s/lp_name.guard", name);
    snprintf(g_fpsGuardPath, sizeof g_fpsGuardPath, "/data/data/%s/lp_fps.guard", name);
    snprintf(g_vdGuardPath, sizeof g_vdGuardPath, "/data/data/%s/lp_vd.guard", name);
    snprintf(g_srvGuardPath, sizeof g_srvGuardPath, "/data/data/%s/lp_srv.guard", name);
    snprintf(g_srvCachePath, sizeof g_srvCachePath, "/data/data/%s/lp_server.txt", name);
    snprintf(g_glGuardPath, sizeof g_glGuardPath, "/data/data/%s/lp_gl2.guard", name);
}

static void cfgSave() {
    if (!g_cfgPath[0]) return;
    FILE* f = fopen(g_cfgPath, "w");
    if (!f) return;
    for (int i = 0; i < B_COUNT; i++)
        fprintf(f, "b %d %d %d %d %d %d\n", i, g_btnOn[i] ? 1 : 0, g_btnX[i], g_btnY[i], g_btnW[i], g_btnH[i]);
    for (int i = 0; i < B_COUNT; i++)
        if (persistFlag(i)) fprintf(f, "f %d %d\n", i, g_on[i] ? 1 : 0);
    fprintf(f, "v 3\n");
    fprintf(f, "p %d\n", g_profColor);
    fprintf(f, "m %d %d %d %d %d %d %d %d %d %d %d\n", g_ctrlMode, g_dpFlipX ? 1 : 0, g_dpFlipY ? 1 : 0, g_yaFwd, g_xaRight, g_hideNative ? 1 : 0, g_glassOn ? 1 : 0, g_lightBtn ? 1 : 0, g_fpsMode, g_glOn ? 1 : 0, g_boost);
    fclose(f);
}

static void cfgLoad() {
    if (!g_cfgPath[0]) return;
    FILE* f = fopen(g_cfgPath, "r");
    if (!f) return;
    char kind;
    while (fscanf(f, " %c", &kind) == 1) {
        if (kind == 'z') {
            int z;
            if (fscanf(f, "%d", &z) != 1) break;                 // old files: ignored
        } else if (kind == 'b') {
            int i, on, x, y, w, h;
            if (fscanf(f, "%d %d %d %d %d %d", &i, &on, &x, &y, &w, &h) == 6 && i >= 0 && i < B_COUNT) {
                g_btnOn[i] = isButtonFeature(i) && on != 0; g_btnX[i] = x; g_btnY[i] = y; g_btnW[i] = w; g_btnH[i] = h;
            }
        } else if (kind == 'm') {
            int m = 0, fx = 0, fy = 0, yf = 0, xr = 0, hn = 1, gl = 1, lb = 0, fp = 0, go = 1, bo = 0;
            int got = fscanf(f, "%d %d %d %d %d %d %d %d %d %d %d", &m, &fx, &fy, &yf, &xr, &hn, &gl, &lb, &fp, &go, &bo);
            if (got >= 1) g_ctrlMode = m == 3 ? 3 : (m == 0 ? 0 : 1);          // the old D-pad mode (2) became the joystick mode
            if (got >= 11) g_boost = bo < 0 || bo > 2 ? 0 : bo;
            if (got >= 10) g_glOn = true;                                 // always on: the fill() fallback is far slower (old saves may hold OFF)
            if (got >= 9) { g_glassOn = gl != 0; g_lightBtn = lb != 0; g_fpsMode = fp < 0 || fp > 3 ? 0 : fp; }
            if (got >= 6) { g_dpFlipX = fx != 0; g_dpFlipY = fy != 0; g_yaFwd = yf < -1 || yf > 1 ? 0 : yf; g_xaRight = xr < -1 || xr > 1 ? 0 : xr; g_hideNative = hn != 0; }
        } else if (kind == 'p') {
            int pc;
            if (fscanf(f, "%d", &pc) == 1) g_profColor = pc < 0 || pc > 7 ? 0 : pc;
        } else if (kind == 'v') {
            int v;
            if (fscanf(f, "%d", &v) != 1) break;
            g_cfgVer = v;
        } else if (kind == 'f') {
            int i, v;
            if (fscanf(f, "%d %d", &i, &v) == 2 && i >= 0 && i < B_COUNT && persistFlag(i)) g_on[i] = v != 0;
        } else break;
    }
    fclose(f);
}

static bool hookSym(void* game, const char* name, void* repl, void** orig, bool required);


// ================= fast GL layer for the control buttons =================
// The sprite buttons cost 300+ fill() calls per frame, that is what makes weak phones slow (FPS 15). The Horizon client
// draws its buttons with its own OpenGL pass. Same here: during the HUD pass the buttons only add quads to a list, at
// end of our HUD hook one glDrawArrays draws all of them from a small texture atlas. All GL state that is
// touched is saved and restored. If anything fails the old fill() drawing is used (guard file lp_gl.guard).
static const unsigned char GL_PAL[13][4] = {{0,0,0,0}, {0,0,0,255}, {104,104,104,255}, {168,168,168,255}, {128,128,128,255}, {230,230,230,255}, {80,80,81,255}, {18,18,19,255}, {57,57,60,255}, {177,178,181,191}, {177,178,181,128}, {177,178,181,64}, {208,209,212,64}};
static const unsigned char GL_RLE[3608] = {2,0,20,1,28,0,20,1,28,0,20,1,28,0,20,1,28,0,20,1,44,0,20,1,28,0,20,1,28,0,20,1,28,0,20,1,28,0,20,1,42,0,3,1,18,2,3,1,2,0,20,1,2,0,3,1,18,2,3,1,2,0,20,1,2,0,3,1,18,2,3,1,2,0,20,1,2,0,3,1,18,2,3,1,2,0,20,1,2,0,3,1,18,2,3,1,2,0,20,1,18,0,2,1,20,2,5,1,18,3,5,1,20,2,5,1,18,3,5,1,20,2,5,1,18,3,5,1,20,2,5,1,18,3,5,1,20,2,5,1,18,3,3,1,16,0,2,1,3,2,14,4,3,2,4,1,20,3,4,1,3,2,14,4,3,2,4,1,20,3,4,1,3,2,14,4,3,2,4,1,20,3,4,1,3,2,11,4,3,1,3,2,4,1,20,3,4,1,3,2,14,4,3,2,4,1,20,3,2,1,16,0,2,1,2,2,16,4,2,2,4,1,3,3,14,4,3,3,4,1,2,2,16,4,2,2,4,1,3,3,14,4,3,3,4,1,2,2,16,4,2,2,4,1,3,3,14,4,3,3,4,1,2,2,11,4,4,1,1,4,2,2,4,1,3,3,11,4,3,5,3,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,3,3,14,4,3,3,2,1,16,0,2,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,10,4,5,1,1,4,2,2,4,1,2,3,11,4,4,5,1,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,4,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,3,4,3,1,2,4,3,1,5,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,9,4,5,1,2,4,2,2,4,1,2,3,10,4,5,5,1,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,5,4,6,1,5,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,3,4,4,1,1,4,4,1,4,4,2,2,4,1,2,3,3,4,3,5,2,4,3,5,5,4,2,3,4,1,2,2,8,4,5,1,3,4,2,2,4,1,2,3,9,4,5,5,2,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,4,4,8,1,4,4,2,2,4,1,2,3,5,4,6,5,5,4,2,3,4,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,4,4,4,1,1,4,4,1,3,4,2,2,4,1,2,3,3,4,4,5,1,4,4,5,4,4,2,3,4,1,2,2,2,4,2,1,3,4,5,1,4,4,2,2,4,1,2,3,8,4,5,5,3,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,4,4,8,5,4,4,2,3,4,1,2,2,4,4,8,1,4,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,5,4,4,1,1,4,4,1,2,4,2,2,4,1,2,3,4,4,4,5,1,4,4,5,3,4,2,3,4,1,2,2,2,4,3,1,1,4,5,1,5,4,2,2,4,1,2,3,2,4,2,5,3,4,5,5,4,4,2,3,4,1,2,2,2,4,4,1,4,4,4,1,2,4,2,2,4,1,2,3,16,4,2,3,2,1,16,0,2,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,5,4,6,1,5,4,2,2,4,1,2,3,4,4,8,5,4,4,2,3,4,1,2,2,5,4,4,1,1,4,4,1,2,4,2,2,4,1,2,3,5,4,4,5,1,4,4,5,2,4,2,3,4,1,2,2,3,4,7,1,6,4,2,2,4,1,2,3,2,4,3,5,1,4,5,5,5,4,2,3,4,1,2,2,2,4,4,1,4,4,4,1,2,4,2,2,4,1,2,3,2,4,4,5,4,4,4,5,2,4,2,3,2,1,16,0,2,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,6,4,4,1,6,4,2,2,4,1,2,3,5,4,6,5,5,4,2,3,4,1,2,2,4,4,4,1,1,4,4,1,3,4,2,2,4,1,2,3,5,4,4,5,1,4,4,5,2,4,2,3,4,1,2,2,3,4,6,1,7,4,2,2,4,1,2,3,3,4,7,5,6,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,2,4,4,5,4,4,4,5,2,4,2,3,2,1,16,0,2,1,2,2,16,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,6,4,4,5,6,4,2,3,4,1,2,2,3,4,4,1,1,4,4,1,4,4,2,2,4,1,2,3,4,4,4,5,1,4,4,5,3,4,2,3,4,1,2,2,4,4,4,1,8,4,2,2,4,1,2,3,3,4,6,5,7,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,16,4,2,3,2,1,16,0,2,1,2,2,16,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,4,4,8,1,4,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,4,1,2,2,3,4,3,1,2,4,3,1,5,4,2,2,4,1,2,3,3,4,4,5,1,4,4,5,4,4,2,3,4,1,2,2,3,4,6,1,7,4,2,2,4,1,2,3,4,4,4,5,8,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,4,4,8,1,4,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,4,4,8,5,4,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,3,4,3,5,2,4,3,5,5,4,2,3,4,1,2,2,1,4,4,1,1,4,4,1,6,4,2,2,4,1,2,3,3,4,6,5,7,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,2,2,16,4,2,2,4,1,2,3,4,4,8,5,4,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,16,4,2,2,4,1,2,3,16,4,2,3,4,1,2,2,1,4,3,1,4,4,2,1,6,4,2,2,4,1,2,3,1,4,4,5,1,4,4,5,6,4,2,3,4,1,2,2,7,4,2,1,7,4,2,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,3,2,14,4,3,2,4,1,2,3,16,4,2,3,4,1,3,2,14,4,3,2,4,1,2,3,16,4,2,3,4,1,3,2,14,4,3,2,4,1,2,3,16,4,2,3,4,1,3,2,3,1,11,4,3,2,4,1,2,3,1,4,3,5,4,4,2,5,6,4,2,3,4,1,3,2,14,4,3,2,4,1,2,3,7,4,2,5,7,4,2,3,2,1,16,0,2,1,20,2,4,1,3,3,14,4,3,3,4,1,20,2,4,1,3,3,14,4,3,3,4,1,20,2,4,1,3,3,14,4,3,3,4,1,20,2,4,1,3,3,3,5,11,4,3,3,4,1,20,2,4,1,3,3,14,4,3,3,2,1,16,0,2,1,1,6,18,2,1,7,4,1,20,3,4,1,1,6,18,2,1,7,4,1,20,3,4,1,1,6,18,2,1,7,4,1,20,3,4,1,1,6,18,2,1,7,4,1,20,3,4,1,1,6,18,2,1,7,4,1,20,3,2,1,16,0,2,1,1,6,18,8,1,7,4,1,1,6,18,3,1,7,4,1,1,6,18,8,1,7,4,1,1,6,18,3,1,7,4,1,1,6,18,8,1,7,4,1,1,6,18,3,1,7,4,1,1,6,18,8,1,7,4,1,1,6,18,3,1,7,4,1,1,6,18,8,1,7,4,1,1,6,18,3,3,1,16,0,3,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,6,1,18,8,3,1,18,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,20,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,4,0,20,1,21,0,60,1,9,0,30,1,157,0,60,1,9,0,30,1,157,0,1,1,58,9,1,1,7,0,3,1,28,2,3,1,152,0,4,1,58,9,4,1,4,0,2,1,30,2,2,1,152,0,2,1,4,9,54,10,4,9,2,1,4,0,2,1,3,2,24,4,3,2,2,1,152,0,2,1,4,9,54,10,4,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,58,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,2,2,26,4,2,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,3,2,24,4,3,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,30,2,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,1,6,28,2,1,7,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,2,1,1,6,28,8,1,7,2,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,4,0,3,1,28,8,3,1,152,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,6,0,30,1,154,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,6,0,30,1,154,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,6,11,40,12,6,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,10,11,32,12,10,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,190,0,2,1,2,9,3,10,52,11,3,10,2,9,2,1,190,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,190,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,190,0,2,1,2,9,6,10,46,11,6,10,2,9,2,1,190,0,2,1,2,9,58,10,2,9,2,1,190,0,2,1,4,9,54,10,4,9,2,1,190,0,2,1,4,9,54,10,4,9,2,1,190,0,4,1,58,9,4,1,193,0,1,1,58,9,1,1,196,0,60,1,196,0,60,1,255,0,255,0,255,0,255,0,255,0,255,0,199,0};

static bool g_glReady = false, g_glDisabled = false, g_glWantInit = false;
static volatile bool g_glResetReq = false;                           // the game's window / EGL context was recreated (app left and re-entered): our GL objects are dead
static void* g_glCtx = nullptr;                                      // EGL context our program and texture belong to
static void* (*p_eglGetCurrentContext)() = nullptr;
static int g_glFrames = 0;
static unsigned g_glProg = 0, g_glTex = 0;
static int g_uScale = -1, g_uTex = -1;
static float g_qv[96 * 24];
static int g_qn = 0;
static void* (*p_eglGetProc)(const char*) = nullptr;
static void (*p_glGetIntegerv)(unsigned, int*);
static unsigned char (*p_glIsEnabled)(unsigned);
static void (*p_glEnable)(unsigned);
static void (*p_glDisable)(unsigned);
static void (*p_glBlendFuncSeparate)(unsigned, unsigned, unsigned, unsigned);
static void (*p_glActiveTexture)(unsigned);
static void (*p_glBindTexture)(unsigned, unsigned);
static void (*p_glGenTextures)(int, unsigned*);
static void (*p_glTexImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
static void (*p_glTexParameteri)(unsigned, unsigned, int);
static unsigned (*p_glCreateShader)(unsigned);
static void (*p_glShaderSource)(unsigned, int, const char* const*, const int*);
static void (*p_glCompileShader)(unsigned);
static void (*p_glGetShaderiv)(unsigned, unsigned, int*);
static unsigned (*p_glCreateProgram)();
static void (*p_glAttachShader)(unsigned, unsigned);
static void (*p_glBindAttribLocation)(unsigned, unsigned, const char*);
static void (*p_glLinkProgram)(unsigned);
static void (*p_glGetProgramiv)(unsigned, unsigned, int*);
static void (*p_glUseProgram)(unsigned);
static int  (*p_glGetUniformLocation)(unsigned, const char*);
static void (*p_glUniform1i)(int, int);
static void (*p_glUniform2f)(int, float, float);
static void (*p_glEnableVertexAttribArray)(unsigned);
static void (*p_glDisableVertexAttribArray)(unsigned);
static void (*p_glVertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void*);
static void (*p_glGetVertexAttribiv)(unsigned, unsigned, int*);
static void (*p_glGetVertexAttribPointerv)(unsigned, unsigned, void**);
static void (*p_glDrawArrays)(unsigned, int, int);
static void (*p_glBindBuffer)(unsigned, unsigned);
static void (*p_glViewport)(int, int, int, int);
static void (*p_glDeleteShader)(unsigned);
static unsigned (*p_glGetError)();
static bool glFnsOk() {
    return p_glGetIntegerv && p_glIsEnabled && p_glEnable && p_glDisable && p_glBlendFuncSeparate && p_glActiveTexture &&
           p_glBindTexture && p_glGenTextures && p_glTexImage2D && p_glTexParameteri && p_glCreateShader && p_glShaderSource &&
           p_glCompileShader && p_glGetShaderiv && p_glCreateProgram && p_glAttachShader && p_glBindAttribLocation &&
           p_glLinkProgram && p_glGetProgramiv && p_glUseProgram && p_glGetUniformLocation && p_glUniform1i && p_glUniform2f &&
           p_glEnableVertexAttribArray && p_glDisableVertexAttribArray && p_glVertexAttribPointer && p_glGetVertexAttribiv &&
           p_glGetVertexAttribPointerv && p_glDrawArrays && p_glBindBuffer && p_glViewport && p_glDeleteShader;
}
static bool glActive() { return g_glOn && g_glReady && !g_glDisabled; }
// one sprite from the atlas (256 x 96): destination in GUI units
static void qSprite(float x, float y, float w, float h, int sx, int sy, int sw, int sh) {
    if (g_qn >= 96) return;
    float u0 = sx / 256.f, v0 = sy / 96.f, u1 = (sx + sw) / 256.f, v1 = (sy + sh) / 96.f;
    float* q = g_qv + g_qn * 24;
    const float v[24] = {x, y, u0, v0,  x + w, y, u1, v0,  x, y + h, u0, v1,   x + w, y, u1, v0,  x + w, y + h, u1, v1,  x, y + h, u0, v1};
    for (int i = 0; i < 24; i++) q[i] = v[i];
    g_qn++;
}
static unsigned glMakeShader(unsigned type, const char* srcText) {
    unsigned s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &srcText, nullptr);
    p_glCompileShader(s);
    int ok = 0;
    p_glGetShaderiv(s, 0x8B81, &ok);                                  // GL_COMPILE_STATUS
    if (!ok) { p_glDeleteShader(s); return 0; }
    return s;
}
static bool glInitLayer() {                                          // runs inside drawGL after the game's state was saved
    unsigned vs = glMakeShader(0x8B31, "attribute vec2 aPos; attribute vec2 aUV; uniform vec2 uScale; varying vec2 vUV;\n"
                                       "void main(){ gl_Position = vec4(aPos.x * uScale.x - 1.0, 1.0 - aPos.y * uScale.y, 0.0, 1.0); vUV = aUV; }\n");
    unsigned fs = glMakeShader(0x8B30, "precision mediump float; uniform sampler2D uTex; varying vec2 vUV;\n"
                                       "void main(){ gl_FragColor = texture2D(uTex, vUV); }\n");
    if (!vs || !fs) return false;
    g_glProg = p_glCreateProgram();
    p_glAttachShader(g_glProg, vs);
    p_glAttachShader(g_glProg, fs);
    p_glBindAttribLocation(g_glProg, 0, "aPos");
    p_glBindAttribLocation(g_glProg, 1, "aUV");
    p_glLinkProgram(g_glProg);
    int ok = 0;
    p_glGetProgramiv(g_glProg, 0x8B82, &ok);                          // GL_LINK_STATUS
    p_glDeleteShader(vs); p_glDeleteShader(fs);
    if (!ok) return false;
    g_uScale = p_glGetUniformLocation(g_glProg, "uScale");
    g_uTex = p_glGetUniformLocation(g_glProg, "uTex");
    unsigned char* img = (unsigned char*)malloc(256 * 96 * 4);
    if (!img) return false;
    memset(img, 0, 256 * 96 * 4);
    int pos = 0;
    for (unsigned i = 0; i + 1 < sizeof GL_RLE && pos < 256 * 96; i += 2) {
        int cnt = GL_RLE[i], idx = GL_RLE[i + 1];
        for (int k = 0; k < cnt && pos < 256 * 96; k++, pos++) {
            img[pos * 4 + 0] = GL_PAL[idx][0]; img[pos * 4 + 1] = GL_PAL[idx][1];
            img[pos * 4 + 2] = GL_PAL[idx][2]; img[pos * 4 + 3] = GL_PAL[idx][3];
        }
    }
    p_glGenTextures(1, &g_glTex);
    p_glActiveTexture(0x84C0);
    p_glBindTexture(0x0DE1, g_glTex);
    p_glTexParameteri(0x0DE1, 0x2801, 0x2600);                        // min / mag filter NEAREST: crisp pixels
    p_glTexParameteri(0x0DE1, 0x2800, 0x2600);
    p_glTexParameteri(0x0DE1, 0x2802, 0x812F);                        // clamp to edge
    p_glTexParameteri(0x0DE1, 0x2803, 0x812F);
    p_glTexImage2D(0x0DE1, 0, 0x1908, 256, 96, 0, 0x1908, 0x1401, img);
    free(img);
    return true;
}
static void drawGL() {
    if (g_glGuardPath[0] && !g_glReady) { FILE* gf = fopen(g_glGuardPath, "w"); if (gf) fclose(gf); }
    // ---- save the game's state
    int prog = 0, arr = 0, act = 0, tex0 = 0, view[4] = {0, 0, 0, 0}, bsr = 0, bdr = 0, bsa = 0, bda = 0;
    int at_en[2], at_sz[2], at_ty[2], at_nm[2], at_st[2], at_bf[2];
    void* at_pt[2] = {nullptr, nullptr};
    p_glGetIntegerv(0x8B8D, &prog);                                   // CURRENT_PROGRAM
    p_glGetIntegerv(0x8894, &arr);                                    // ARRAY_BUFFER_BINDING
    p_glGetIntegerv(0x84E0, &act);                                    // ACTIVE_TEXTURE
    p_glGetIntegerv(0x0BA2, view);                                    // VIEWPORT
    if (view[2] < 64 || view[3] < 64) return;                         // nothing sensible to draw into
    p_glGetIntegerv(0x80C9, &bsr); p_glGetIntegerv(0x80C8, &bdr); p_glGetIntegerv(0x80CB, &bsa); p_glGetIntegerv(0x80CA, &bda);
    p_glActiveTexture(0x84C0);
    p_glGetIntegerv(0x8069, &tex0);                                   // TEXTURE_BINDING_2D (unit 0)
    unsigned char f_blend = p_glIsEnabled(0x0BE2), f_depth = p_glIsEnabled(0x0B71), f_cull = p_glIsEnabled(0x0B44),
                  f_scis = p_glIsEnabled(0x0C11), f_sten = p_glIsEnabled(0x0B90);
    for (int a = 0; a < 2; a++) {
        p_glGetVertexAttribiv(a, 0x8622, &at_en[a]); p_glGetVertexAttribiv(a, 0x8623, &at_sz[a]);
        p_glGetVertexAttribiv(a, 0x8625, &at_ty[a]); p_glGetVertexAttribiv(a, 0x886A, &at_nm[a]);
        p_glGetVertexAttribiv(a, 0x8624, &at_st[a]); p_glGetVertexAttribiv(a, 0x889F, &at_bf[a]);
        p_glGetVertexAttribPointerv(a, 0x8645, &at_pt[a]);
    }
    if (p_glGetError) while (p_glGetError()) {}                       // clear old errors
    // ---- the game's GL context dies when the app is left and re-entered; our program / texture ids then belong to nothing
    // (black squares, buttons gone). Detect a new context or a new window and build everything again.
    {
        void* ctx = p_eglGetCurrentContext ? p_eglGetCurrentContext() : nullptr;
        bool lost = g_glResetReq;
        g_glResetReq = false;
        if (ctx != g_glCtx) { if (g_glCtx) lost = true; g_glCtx = ctx; }
        if (lost && g_glProg) {
            LOG("GL context changed: rebuilding the button layer");
            g_avTex = 0; g_avTexDirty = true; g_bnTex = 0; g_bnDirty = true;
            g_glProg = 0; g_glTex = 0; g_uScale = -1; g_uTex = -1;   // the old objects died with the old context: never delete them
        }
    }
    // ---- set ours up
    bool ok = true;
    if (!g_glProg) {
        ok = glInitLayer();
        if (!ok) { g_glDisabled = true; if (g_glGuardPath[0]) remove(g_glGuardPath); LOG("GL layer init failed, fill() drawing stays"); }
        else LOG("GL layer ready");
    }
    if (ok && (g_qn > 0 || g_avDraw || g_bnDraw) && g_guiW > 100.f && g_guiH > 60.f) {
        p_glDisable(0x0B71); p_glDisable(0x0B44); p_glDisable(0x0C11); p_glDisable(0x0B90);
        p_glEnable(0x0BE2);
        p_glBlendFuncSeparate(0x0302, 0x0303, 1, 0x0303);
        p_glUseProgram(g_glProg);
        p_glActiveTexture(0x84C0);
        p_glBindTexture(0x0DE1, g_glTex);
        p_glUniform1i(g_uTex, 0);
        p_glUniform2f(g_uScale, 2.f / g_guiW, 2.f / g_guiH);
        p_glBindBuffer(0x8892, 0);
        p_glEnableVertexAttribArray(0); p_glVertexAttribPointer(0, 2, 0x1406, 0, 16, g_qv);
        p_glEnableVertexAttribArray(1); p_glVertexAttribPointer(1, 2, 0x1406, 0, 16, g_qv + 2);
        if (g_qn > 0) p_glDrawArrays(4, 0, g_qn * 6);
        if (g_avDraw && g_avHas) {                                      // profile photo: one textured quad
            if (!g_avTex) { p_glGenTextures(1, &g_avTex); g_avTexDirty = true; }
            p_glActiveTexture(0x84C0);
            p_glBindTexture(0x0DE1, g_avTex);
            if (g_avTexDirty) {
                p_glTexParameteri(0x0DE1, 0x2801, 0x2601);              // linear: smooth picture
                p_glTexParameteri(0x0DE1, 0x2800, 0x2601);
                p_glTexParameteri(0x0DE1, 0x2802, 0x812F);
                p_glTexParameteri(0x0DE1, 0x2803, 0x812F);
                p_glTexImage2D(0x0DE1, 0, 0x1908, AV_T, AV_T, 0, 0x1908, 0x1401, g_avRGBA);
                g_avTexDirty = false;
            }
            p_glVertexAttribPointer(0, 2, 0x1406, 0, 16, g_avQ);
            p_glVertexAttribPointer(1, 2, 0x1406, 0, 16, g_avQ + 2);
            p_glDrawArrays(4, 0, 6);
        }
        if (g_bnDraw && g_bnPix && g_bnW > 0 && g_bnH > 0) {            // banner picture
            if (!g_bnTex) { p_glGenTextures(1, &g_bnTex); g_bnDirty = true; }
            p_glActiveTexture(0x84C0);
            p_glBindTexture(0x0DE1, g_bnTex);
            if (g_bnDirty) {
                p_glTexParameteri(0x0DE1, 0x2801, 0x2601);
                p_glTexParameteri(0x0DE1, 0x2800, 0x2601);
                p_glTexParameteri(0x0DE1, 0x2802, 0x812F);
                p_glTexParameteri(0x0DE1, 0x2803, 0x812F);
                p_glTexImage2D(0x0DE1, 0, 0x1908, g_bnW, g_bnH, 0, 0x1908, 0x1401, g_bnPix);
                g_bnDirty = false;
            }
            p_glVertexAttribPointer(0, 2, 0x1406, 0, 16, g_bnQ);
            p_glVertexAttribPointer(1, 2, 0x1406, 0, 16, g_bnQ + 2);
            p_glDrawArrays(4, 0, 6);
        }
        g_glFrames++;
        if (g_glFrames == 240 && g_glGuardPath[0]) remove(g_glGuardPath);   // 240 frames drawn without a crash: guard lifted
    }
    if (ok) g_glReady = true;
    // ---- give the game its state back
    for (int a = 0; a < 2; a++) {
        p_glBindBuffer(0x8892, (unsigned)at_bf[a]);
        p_glVertexAttribPointer(a, at_sz[a], (unsigned)at_ty[a], (unsigned char)at_nm[a], at_st[a], at_pt[a]);
        if (at_en[a]) p_glEnableVertexAttribArray(a); else p_glDisableVertexAttribArray(a);
    }
    p_glBindBuffer(0x8892, (unsigned)arr);
    p_glUseProgram((unsigned)prog);
    p_glActiveTexture(0x84C0);
    p_glBindTexture(0x0DE1, (unsigned)tex0);
    p_glActiveTexture((unsigned)act);
    p_glBlendFuncSeparate((unsigned)bsr, (unsigned)bdr, (unsigned)bsa, (unsigned)bda);
    if (f_blend) p_glEnable(0x0BE2); else p_glDisable(0x0BE2);
    if (f_depth) p_glEnable(0x0B71); else p_glDisable(0x0B71);
    if (f_cull) p_glEnable(0x0B44); else p_glDisable(0x0B44);
    if (f_scis) p_glEnable(0x0C11); else p_glDisable(0x0C11);
    if (f_sten) p_glEnable(0x0B90); else p_glDisable(0x0B90);
    p_glViewport(view[0], view[1], view[2], view[3]);
}
// draws the queued sprites right now, inside the game's own UI pass (same viewport, GUI units map to it)
static void glFlushQuads() {
    if (g_glOn && !g_glDisabled && glFnsOk() && (g_qn > 0 || g_glWantInit || g_avDraw || g_bnDraw)) {
        drawGL();
        g_glWantInit = false;
    }
    g_qn = 0;
    g_avDraw = false;
    g_bnDraw = false;
}

// ---- Max FPS (same idea as the Horizon client): ask Android for a higher display frame rate for the game's window.
// The window is caught from ANativeWindow_setBuffersGeometry, ANativeWindow_setFrameRate does the rest (Android 11+).
static volatile bool g_fpsApply = false;
static void* g_nativeWindow = nullptr;
static int  (*f_setFrameRate)(void*, float, signed char) = nullptr;
static int  (*f_setFrameRateCS)(void*, float, signed char, signed char) = nullptr;
static int  (*orig_setBufGeom)(void*, int, int, int) = nullptr;
static void applyFrameRate() {
    if (!g_nativeWindow) return;
    float rate = g_fpsMode == 1 ? 60.f : (g_fpsMode == 2 ? 90.f : (g_fpsMode == 3 ? 120.f : 0.f));   // 0 = no preference
    if (f_setFrameRateCS) f_setFrameRateCS(g_nativeWindow, rate, 0, rate > 0.f ? 1 : 0);              // compatibility default, change always
    else if (f_setFrameRate) f_setFrameRate(g_nativeWindow, rate, 0);
}
static int my_setBufGeom(void* w, int a, int b, int c) {
    g_nativeWindow = w;
    g_glResetReq = true;                                                    // new window = new surface / context: rebuild the GL button layer
    if (g_fpsGuardPath[0]) remove(g_fpsGuardPath);                          // the hook works: lift the crash guard
    int r = orig_setBufGeom(w, a, b, c);
    if (g_fpsMode) applyFrameRate();
    return r;
}

// Clock button: in-game time + day (tap = switch to the real clock and date of the phone)
static void clockText(char* buf, size_t n) {
    if (g_on[B_CLOCK]) {
        time_t t = time(nullptr);
        struct tm tmv;
        localtime_r(&t, &tmv);
        snprintf(buf, n, "%02d:%02d %02d/%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_mon + 1, tmv.tm_mday);
        return;
    }
    void* level = (g_localPlayer && entity_getLevel) ? entity_getLevel(g_localPlayer) : nullptr;
    if (!level || !level_getTime) { snprintf(buf, n, "--:-- DAY -"); return; }
    int t = level_getTime(level);
    if (t < 0) t = 0;
    snprintf(buf, n, "%02d:%02d DAY %d", (t / 1000 + 6) % 24, (t % 1000) * 60 / 1000, t / 24000 + 1);
}

static void updateGuiSize(void* client) {
    if (!client_getGuiData) return;
    void* gd = client_getGuiData(client);
    if (!gd) return;
    if (gui_getScreenW) { float w = gui_getScreenW(gd); if (w > 100.f && w < 3000.f) g_guiW = w; }
    if (gui_getScreenH) { float h = gui_getScreenH(gd); if (h > 60.f && h < 3000.f) g_guiH = h; }
}

// ---------------- Offhand ----------------
// The game has no offhand. We reserve ONE inventory slot (the last raw slot that is not a hotbar slot) as the
// offhand slot. The Offhand button swaps the item you hold with the item in that slot (like F in Java Edition).
// Own world only: on a server the inventory belongs to the server.
// Inventory layout (decoded): Player+0xdfc = Inventory*, items = vector<ItemInstance*> at +0x2c (begin) / +0x30 (end),
// ItemInstance: count at +0xc. An empty slot is a null pointer or count 0.
static void* getInventory(void* player) {
    if (!player) return nullptr;
    void* inv = *(void**)((char*)player + 0xdfc);
    return (uintptr_t)inv > 0x10000 ? inv : nullptr;
}
static int offhandIndex(void* inv) {
    if (!fc_getContainerSize || !fc_getLinkedCount || !fc_getLinkedSlot) return -1;
    int n = fc_getContainerSize(inv), lc = fc_getLinkedCount(inv);
    if (n <= 0 || n > 200 || lc < 0 || lc > 64) return -1;
    for (int idx = n - 1; idx >= 0; idx--) {
        bool linked = false;
        for (int k = 0; k < lc; k++) if (fc_getLinkedSlot(inv, k) == idx) { linked = true; break; }
        if (!linked) return idx;
    }
    return -1;
}
static void* offhandItem(void* inv, int idx) {                   // null when the slot is empty
    void** items = *(void***)((char*)inv + 0x2c);
    if (!items || idx < 0) return nullptr;
    void* it = items[idx];
    if (!it || *(int*)((char*)it + 0xc) <= 0) return nullptr;
    return it;
}
static void offhandSwap(void* client) {
    if (!client_getLocalPlayer || !fc_swapSlots || !inv_getSelectedSlot || !fc_getLinkedSlot || !fc_getContainerSize) {
        localMsg("LegendPro: offhand is not available in this build");
        return;
    }
    if (!isLocalWorld()) { localMsg("LegendPro: offhand works in your own world only"); return; }
    void* inv = getInventory(client_getLocalPlayer(client));
    if (!inv) return;
    int off = offhandIndex(inv);
    int main = fc_getLinkedSlot(inv, inv_getSelectedSlot(inv));
    int n = fc_getContainerSize(inv);
    if (off < 0 || main < 0 || main >= n || main == off) return;
    fc_swapSlots(inv, main, off);
}
static bool g_nameDisabled = false;                               // set when an earlier start died inside the name lookup
static char g_offLabel[24] = "OFFHAND";
static int g_offKeyId = -2, g_offKeyAux = -2, g_offKeyCount = -2;
static char g_offName[20];
// text on the Offhand button: the item name (looked up once per item) and its count
static const char* offhandLabel(int maxChars) {
    void* inv = getInventory(g_localPlayer);
    void* it = inv ? offhandItem(inv, offhandIndex(inv)) : nullptr;
    if (!it || !item_getId || !item_getAux) return "OFFHAND";
    int id = item_getId(it), aux = item_getAux(it), cnt = *(int*)((char*)it + 0xc);
    if (id != g_offKeyId || aux != g_offKeyAux) {
        g_offKeyId = id; g_offKeyAux = aux; g_offKeyCount = -2;
        g_offName[0] = 0;
        if (item_getHoverName && !g_nameDisabled) {
            if (g_nameGuardPath[0]) { FILE* gf = fopen(g_nameGuardPath, "w"); if (gf) fclose(gf); }
            const char* tmp = nullptr;
            item_getHoverName(&tmp, it);                          // the returned string is kept on purpose (never freed)
            if (g_nameGuardPath[0]) remove(g_nameGuardPath);
            int len = ((uintptr_t)tmp > 0x10000) ? *(const int*)(tmp - 12) : 0;
            if (len > 0 && len < 100) {
                int o = 0;
                for (int i = 0; i < len && o < (int)sizeof g_offName - 1; i++) {
                    unsigned char c = (unsigned char)tmp[i];
                    if (c == 0xC2 && i + 2 < len && (unsigned char)tmp[i + 1] == 0xA7) { i += 2; continue; }   // colour code
                    if (c >= 32 && c < 127) g_offName[o++] = (char)c;
                }
                g_offName[o] = 0;
            }
        }
        if (!g_offName[0]) snprintf(g_offName, sizeof g_offName, "#%d:%d", id, aux);
    }
    char cs[8] = "";
    if (cnt > 1) snprintf(cs, sizeof cs, " x%d", cnt);
    int room = maxChars - (int)strlen(cs);
    if (room < 3) room = 3;
    int nl = (int)strlen(g_offName);
    if (nl > room) nl = room;
    snprintf(g_offLabel, sizeof g_offLabel, "%.*s%s", nl, g_offName, cs);
    return g_offLabel;
}

// ---------------- Edit panel actions ----------------
static void editPanelTap(int k) {
    int st = EP_STEPS[g_editStep & 3];
    if (k == 4) { g_editStep = (g_editStep + 1) & 3; return; }
    if (k == 6) { g_editMode = false; g_editSel = -1; g_on[B_EDIT] = false; g_cfgDirty = true; return; }
    int i = g_editSel, bx, by, bw, bh;
    if (i < 0 || i >= B_COUNT || !inGameRect(i, &bx, &by, &bw, &bh)) return;
    if (k == 5) { g_btnX[i] = -1; g_btnY[i] = -1; g_btnW[i] = 0; g_btnH[i] = 0; g_cfgDirty = true; return; }
    if (g_btnX[i] < 0) { g_btnX[i] = bx; g_btnY[i] = by; if (i != B_MAP && i != B_JOY) { g_btnW[i] = bw; g_btnH[i] = bh; } }
    if (k < 4) {                                                    // move
        int nx = g_btnX[i] + (k == 0 ? -st : (k == 1 ? st : 0));
        int ny = g_btnY[i] + (k == 2 ? -st : (k == 3 ? st : 0));
        int maxX = (int)g_guiW - bw, maxY = (int)g_guiH - bh;
        g_btnX[i] = nx < 0 ? 0 : (nx > maxX ? maxX : nx);
        g_btnY[i] = ny < 0 ? 0 : (ny > maxY ? maxY : ny);
    } else if (i == B_JOY) {                                        // joystick: size 50..170
        int c = joySize() + ((k == 8 || k == 10 || k == 12) ? 2 * st : -2 * st);
        g_btnW[B_JOY] = c < 50 ? 50 : (c > 170 ? 170 : c);
    } else if (i == B_MAP) {                                        // map: cell size 1..3
        int c = mapCell() + ((k == 8 || k == 10 || k == 12) ? 1 : -1);
        g_btnW[B_MAP] = c < 1 ? 1 : (c > 3 ? 3 : c);
    } else if (isGfxBtn(i)) {                                       // graphic buttons stay square
        int s2 = bw + ((k == 8 || k == 10 || k == 12) ? 2 * st : -2 * st);
        s2 = s2 < 20 ? 20 : (s2 > 70 ? 70 : s2);
        g_btnW[i] = g_btnH[i] = s2;
    } else {                                                        // button size
        int w = bw, h = bh;
        if (k == 7) w -= st; else if (k == 8) w += st;
        else if (k == 9) h -= st; else if (k == 10) h += st;
        else if (k == 11) { w -= st * 2; h -= st; } else if (k == 12) { w += st * 2; h += st; }
        g_btnW[i] = w < 16 ? 16 : (w > 120 ? 120 : w);
        g_btnH[i] = h < 9 ? 9 : (h > 40 ? 40 : h);
    }
    g_cfgDirty = true;
}

// ---------------- graphic buttons (pixel icons drawn with fills) ----------------
static const Color G_BLACK  = {0.f, 0.f, 0.f, 1.f};
static const Color G_RING_N = {0.408f, 0.408f, 0.408f, 1.f};      // sampled from Horizon's own button sprites
static const Color G_RING_P = {0.659f, 0.659f, 0.659f, 1.f};
static const Color G_SHADOW = {0.224f, 0.224f, 0.235f, 1.f};
static const Color G_FACE_N = {0.502f, 0.502f, 0.502f, 1.f};
static const Color G_FACE_G = {0.45f, 0.62f, 0.45f, 1.f};          // sprint switched on
static const Color G_ICON_N = {0.f, 0.f, 0.f, 1.f};
static const Color G_ICON_P = {0.90f, 0.90f, 0.90f, 1.f};
static const Color G_GL_D   = {0.694f, 0.698f, 0.710f, 0.75f};     // glass joystick base: four nested layers + black frame
static const Color G_GL_C   = {0.694f, 0.698f, 0.710f, 0.50f};
static const Color G_GL_B   = {0.694f, 0.698f, 0.710f, 0.25f};
static const Color G_GL_A   = {0.816f, 0.820f, 0.831f, 0.25f};
static const unsigned short IC_SWORD[16] = {0x000e, 0x001e, 0x003e, 0x007c, 0x00f8, 0x31f0, 0x3be0, 0x1fc0, 0x1f80, 0x0f00, 0x1f80, 0x7bc0, 0x70c0, 0x7000, 0x0000, 0x0000};
static const unsigned short IC_CROSS[16] = {0x0000, 0x0180, 0x0180, 0x0180, 0x0180, 0x0000, 0x3c3c, 0x3c3c, 0x0000, 0x0180, 0x0180, 0x0180, 0x0180, 0x0000, 0x0000, 0x0000};
static const unsigned short IC_JUMP[16] = {0x0000, 0x0000, 0x0180, 0x03c0, 0x07e0, 0x0ff0, 0x03c0, 0x03c0, 0x03c0, 0x0000, 0x0000, 0x0ff0, 0x0000, 0x0000, 0x0000, 0x0000};
static const unsigned short IC_SNEAK[16] = {0x0000, 0x0000, 0x0000, 0x03c0, 0x03c0, 0x03c0, 0x0ff0, 0x07e0, 0x03c0, 0x0180, 0x0ff0, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000};
static const unsigned short IC_SPRINT[16] = {0x0000, 0x0000, 0x0000, 0x1ce0, 0x1ef0, 0x0f78, 0x07bc, 0x07bc, 0x0f78, 0x1ef0, 0x1ce0, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000};
static const unsigned short IC_PICK[16] = {0x0000, 0x0ff0, 0x3ffc, 0x781e, 0x700e, 0x63c6, 0x03c0, 0x0780, 0x0f00, 0x1e00, 0x3c00, 0x7800, 0x7000, 0x0000, 0x0000, 0x0000};

// 16 x 16 icon mask (bit 15 = left column), merged into as few rectangles as possible
static void drawIcon(void* sr, const unsigned short* rows, int x0, int y0, int size, const Color* col) {
    int y = 0;
    while (y < 16) {
        unsigned short m = rows[y];
        int y2 = y + 1;
        while (y2 < 16 && rows[y2] == m) y2++;
        if (m) {
            int x = 0;
            while (x < 16) {
                if (!((m >> (15 - x)) & 1u)) { x++; continue; }
                int e = x;
                while (e < 16 && ((m >> (15 - e)) & 1u)) e++;
                sr_fill(sr, x0 + x * size / 16, y0 + y * size / 16, x0 + e * size / 16, y0 + y2 * size / 16, col);
                x = e;
            }
        }
        y = y2;
    }
}
// ---- sprites cut from the Horizon client's own atlas (rectangles of one colour, in sprite pixels) ----
static const Color SP_TILE_N_PAL[6] = {
    {0.000f, 0.000f, 0.000f, 1.000f},
    {0.408f, 0.408f, 0.408f, 1.000f},
    {0.502f, 0.502f, 0.502f, 1.000f},
    {0.314f, 0.314f, 0.318f, 1.000f},
    {0.071f, 0.071f, 0.075f, 1.000f},
    {0.224f, 0.224f, 0.235f, 1.000f},
};
static const unsigned char SP_TILE_N_R[24][5] = {
    {2, 0, 22, 2, 0},
    {0, 2, 3, 3, 0},
    {3, 2, 21, 3, 1},
    {21, 2, 24, 3, 0},
    {0, 3, 2, 21, 0},
    {2, 3, 22, 4, 1},
    {22, 3, 24, 21, 0},
    {2, 4, 5, 5, 1},
    {5, 4, 19, 5, 2},
    {19, 4, 22, 5, 1},
    {2, 5, 4, 17, 1},
    {4, 5, 20, 17, 2},
    {20, 5, 22, 17, 1},
    {2, 17, 5, 18, 1},
    {5, 17, 19, 18, 2},
    {19, 17, 22, 18, 1},
    {2, 18, 22, 19, 1},
    {2, 19, 3, 21, 3},
    {3, 19, 21, 20, 1},
    {21, 19, 22, 21, 4},
    {3, 20, 21, 22, 5},
    {0, 21, 3, 22, 0},
    {21, 21, 24, 22, 0},
    {2, 22, 22, 24, 0},
};
static const Color SP_TILE_P_PAL[7] = {
    {0.000f, 0.000f, 0.000f, 1.000f},
    {0.659f, 0.659f, 0.659f, 1.000f},
    {0.502f, 0.502f, 0.502f, 1.000f},
    {0.902f, 0.902f, 0.902f, 1.000f},
    {0.314f, 0.314f, 0.318f, 1.000f},
    {0.071f, 0.071f, 0.075f, 1.000f},
    {0.224f, 0.224f, 0.235f, 1.000f},
};
static const unsigned char SP_TILE_P_R[44][5] = {
    {2, 2, 22, 3, 0},
    {0, 3, 3, 4, 0},
    {3, 3, 21, 4, 1},
    {21, 3, 24, 4, 0},
    {0, 4, 2, 21, 0},
    {2, 4, 22, 5, 1},
    {22, 4, 24, 21, 0},
    {2, 5, 5, 6, 1},
    {5, 5, 19, 6, 2},
    {19, 5, 22, 6, 1},
    {2, 6, 4, 18, 1},
    {4, 6, 20, 7, 2},
    {20, 6, 22, 18, 1},
    {4, 7, 11, 8, 2},
    {11, 7, 13, 8, 3},
    {13, 7, 20, 8, 2},
    {4, 8, 10, 9, 2},
    {10, 8, 14, 9, 3},
    {14, 8, 20, 9, 2},
    {4, 9, 9, 10, 2},
    {9, 9, 15, 10, 3},
    {15, 9, 20, 10, 2},
    {4, 10, 8, 11, 2},
    {8, 10, 16, 11, 3},
    {16, 10, 20, 11, 2},
    {4, 11, 10, 14, 2},
    {10, 11, 14, 14, 3},
    {14, 11, 20, 14, 2},
    {4, 14, 20, 16, 2},
    {4, 16, 8, 17, 2},
    {8, 16, 16, 17, 3},
    {16, 16, 20, 17, 2},
    {4, 17, 20, 18, 2},
    {2, 18, 5, 19, 1},
    {5, 18, 19, 19, 2},
    {19, 18, 22, 19, 1},
    {2, 19, 22, 20, 1},
    {2, 20, 3, 21, 4},
    {3, 20, 21, 21, 1},
    {21, 20, 22, 21, 5},
    {0, 21, 3, 22, 0},
    {3, 21, 21, 22, 6},
    {21, 21, 24, 22, 0},
    {2, 22, 22, 24, 0},
};
static const Color SP_KNOB_PAL[6] = {
    {0.000f, 0.000f, 0.000f, 1.000f},
    {0.408f, 0.408f, 0.408f, 1.000f},
    {0.502f, 0.502f, 0.502f, 1.000f},
    {0.314f, 0.314f, 0.318f, 1.000f},
    {0.071f, 0.071f, 0.075f, 1.000f},
    {0.224f, 0.224f, 0.235f, 1.000f},
};
static const unsigned char SP_KNOB_R[24][5] = {
    {2, 0, 32, 2, 0},
    {0, 2, 3, 3, 0},
    {3, 2, 31, 3, 1},
    {31, 2, 34, 3, 0},
    {0, 3, 2, 31, 0},
    {2, 3, 32, 4, 1},
    {32, 3, 34, 31, 0},
    {2, 4, 5, 5, 1},
    {5, 4, 29, 5, 2},
    {29, 4, 32, 5, 1},
    {2, 5, 4, 27, 1},
    {4, 5, 30, 27, 2},
    {30, 5, 32, 27, 1},
    {2, 27, 5, 28, 1},
    {5, 27, 29, 28, 2},
    {29, 27, 32, 28, 1},
    {2, 28, 32, 29, 1},
    {2, 29, 3, 31, 3},
    {3, 29, 31, 30, 1},
    {31, 29, 32, 31, 4},
    {3, 30, 31, 32, 5},
    {0, 31, 3, 32, 0},
    {31, 31, 34, 32, 0},
    {2, 32, 32, 34, 0},
};
static const Color SP_GLASS_PAL[5] = {
    {0.000f, 0.000f, 0.000f, 1.000f},
    {0.694f, 0.698f, 0.710f, 0.749f},
    {0.694f, 0.698f, 0.710f, 0.502f},
    {0.694f, 0.698f, 0.710f, 0.251f},
    {0.816f, 0.820f, 0.831f, 0.251f},
};
static const unsigned char SP_GLASS_R[41][5] = {
    {3, 0, 63, 2, 0},
    {3, 2, 4, 3, 0},
    {4, 2, 62, 4, 1},
    {62, 2, 63, 3, 0},
    {0, 3, 4, 4, 0},
    {62, 3, 64, 4, 0},
    {0, 4, 2, 62, 0},
    {2, 4, 6, 6, 1},
    {6, 4, 60, 6, 2},
    {60, 4, 64, 6, 1},
    {2, 6, 4, 60, 1},
    {4, 6, 62, 7, 2},
    {62, 6, 64, 60, 1},
    {4, 7, 10, 10, 2},
    {10, 7, 56, 10, 3},
    {56, 7, 62, 10, 2},
    {4, 10, 7, 56, 2},
    {7, 10, 59, 13, 3},
    {59, 10, 62, 56, 2},
    {7, 13, 17, 17, 3},
    {17, 13, 49, 17, 4},
    {49, 13, 59, 17, 3},
    {7, 17, 13, 49, 3},
    {13, 17, 53, 49, 4},
    {53, 17, 59, 49, 3},
    {7, 49, 17, 53, 3},
    {17, 49, 49, 53, 4},
    {49, 49, 59, 53, 3},
    {7, 53, 59, 56, 3},
    {4, 56, 10, 59, 2},
    {10, 56, 56, 59, 3},
    {56, 56, 62, 59, 2},
    {4, 59, 62, 60, 2},
    {2, 60, 6, 62, 1},
    {6, 60, 60, 62, 2},
    {60, 60, 64, 62, 1},
    {0, 62, 4, 63, 0},
    {4, 62, 62, 64, 1},
    {62, 62, 64, 63, 0},
    {3, 63, 4, 64, 0},
    {62, 63, 63, 64, 0},
};

static void drawSprite(void* sr, int x, int y, int w, int h, const Color* pal, const unsigned char (*r)[5], int n, int sw, int sh) {
    for (int k = 0; k < n; k++)
        sr_fill(sr, x + r[k][0] * w / sw, y + r[k][1] * h / sh, x + r[k][2] * w / sw, y + r[k][3] * h / sh, &pal[r[k][4]]);
}
// button tile (24 x 24 sprite scaled to w x h)
static void drawTile(void* sr, int x, int y, int w, int h, bool pressed, const Color* /*face*/) {
    if (pressed) drawSprite(sr, x, y, w, h, SP_TILE_P_PAL, SP_TILE_P_R, (int)(sizeof SP_TILE_P_R / 5), 24, 24);
    else         drawSprite(sr, x, y, w, h, SP_TILE_N_PAL, SP_TILE_N_R, (int)(sizeof SP_TILE_N_R / 5), 24, 24);
}
static void drawBevel(void* sr, int x, int y, int w, int h, const Color* face) {
    drawTile(sr, x, y, w, h, false, face);
}

static const Color SP_GFRAME_PAL[3] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.800f, 0.800f, 0.820f, 1.f}, {0.659f, 0.659f, 0.690f, 1.f}};
static const unsigned char SP_GFRAME_R[30][5] = {{3,0,63,2,0}, {3,2,4,3,0}, {4,2,62,4,1}, {62,2,63,3,0}, {0,3,4,4,0}, {62,3,66,4,0}, {0,4,2,62,0}, {2,4,6,6,1}, {6,4,60,6,2}, {60,4,64,6,1}, {64,4,66,62,0}, {2,6,4,60,1}, {4,6,62,7,2}, {62,6,64,60,1}, {4,7,10,10,2}, {56,7,62,10,2}, {4,10,7,56,2}, {59,10,62,56,2}, {4,56,10,59,2}, {56,56,62,59,2}, {4,59,62,60,2}, {2,60,6,62,1}, {6,60,60,62,2}, {60,60,64,62,1}, {0,62,4,63,0}, {4,62,62,64,1}, {62,62,66,63,0}, {3,63,4,64,0}, {62,63,63,64,0}, {3,64,63,66,0}};

static const Color SP_GLASS2_PAL[5] = {{0.000f, 0.000f, 0.000f, 1.000f}, {0.694f, 0.698f, 0.710f, 0.749f}, {0.694f, 0.698f, 0.710f, 0.502f}, {0.694f, 0.698f, 0.710f, 0.251f}, {0.816f, 0.820f, 0.831f, 0.251f}};
static const unsigned char SP_GLASS2_R[43][5] = {{3,0,63,2,0}, {3,2,4,3,0}, {4,2,62,4,1}, {62,2,63,3,0}, {0,3,4,4,0}, {62,3,66,4,0}, {0,4,2,62,0}, {2,4,6,6,1}, {6,4,60,6,2}, {60,4,64,6,1}, {64,4,66,62,0}, {2,6,4,60,1}, {4,6,62,7,2}, {62,6,64,60,1}, {4,7,10,10,2}, {10,7,56,10,3}, {56,7,62,10,2}, {4,10,7,56,2}, {7,10,59,13,3}, {59,10,62,56,2}, {7,13,17,17,3}, {17,13,49,17,4}, {49,13,59,17,3}, {7,17,13,49,3}, {13,17,53,49,4}, {53,17,59,49,3}, {7,49,17,53,3}, {17,49,49,53,4}, {49,49,59,53,3}, {7,53,59,56,3}, {4,56,10,59,2}, {10,56,56,59,3}, {56,56,62,59,2}, {4,59,62,60,2}, {2,60,6,62,1}, {6,60,60,62,2}, {60,60,64,62,1}, {0,62,4,63,0}, {4,62,62,64,1}, {62,62,66,63,0}, {3,63,4,64,0}, {62,63,63,64,0}, {3,64,63,66,0}};

static void drawJoy(void* sr, int x, int y, int w) {
    if (g_glOn && !g_glDisabled) {
        if (glActive()) {
            float k = w * 34.f / 66.f, jx = g_joyX, jy = g_joyY;
            qSprite((float)x, (float)y, (float)w, (float)w, 0, 24, 66, 66);                                  // glass base
            qSprite(x + (w - k) / 2 + jx * (w - k) / 2, y + (w - k) / 2 + jy * (w - k) / 2, k, k, 70, 24, 34, 34);   // knob
            return;
        }
        g_glWantInit = true;                                           // not ready yet: draw with fill() this frame
    }
    if (g_glDisabled) {                                                   // GL layer unusable: a cheap joystick (6 fills) instead of ~150 fills per frame
        int k = w * 34 / 66;
        float jx = g_joyX, jy = g_joyY;
        int kx = x + (w - k) / 2 + (int)(jx * (w - k) / 2), ky = y + (w - k) / 2 + (int)(jy * (w - k) / 2);
        sr_fill(sr, x, y, x + w, y + w, &G_BLACK);
        sr_fill(sr, x + 2, y + 2, x + w - 2, y + w - 2, &G_RING_N);
        sr_fill(sr, kx, ky, kx + k, ky + k, &G_BLACK);
        sr_fill(sr, kx + 2, ky + 2, kx + k - 2, ky + k - 2, &G_FACE_N);
        return;
    }
    if (g_glassOn && sr_fillGradient) {                                   // the real translucent glass of the sprite (alpha kept)
        for (int k = 0; k < (int)(sizeof SP_GLASS2_R / 5); k++) {
            const Color* c = &SP_GLASS2_PAL[SP_GLASS2_R[k][4]];
            int x0 = x + SP_GLASS2_R[k][0] * w / 66, y0 = y + SP_GLASS2_R[k][1] * w / 66;
            int x1 = x + SP_GLASS2_R[k][2] * w / 66, y1 = y + SP_GLASS2_R[k][3] * w / 66;
            if (c->a > 0.99f) sr_fill(sr, x0, y0, x1, y1, c);
            else sr_fillGradient(sr, x0, y0, x1, y1, c, c);
        }
    } else {                                                              // opaque frame only
        drawSprite(sr, x, y, w, w, SP_GFRAME_PAL, SP_GFRAME_R, (int)(sizeof SP_GFRAME_R / 5), 66, 66);
    }
    int k = w * 34 / 66;                                                  // knob sprite is 34 x 34
    float jx = g_joyX, jy = g_joyY;
    int kx = x + (w - k) / 2 + (int)(jx * (w - k) / 2), ky = y + (w - k) / 2 + (int)(jy * (w - k) / 2);
    drawSprite(sr, kx, ky, k, k, SP_KNOB_PAL, SP_KNOB_R, (int)(sizeof SP_KNOB_R / 5), 34, 34);
}
// light version of a button: frame, bevel, face = 5 fills, icon from its mask
static void drawTileLight(void* sr, int x, int y, int w, int h, bool pressed) {
    int b = (w * 2 + 12) / 24; if (b < 1) b = 1;
    sr_fill(sr, x, y, x + w, y + h, &G_BLACK);
    sr_fill(sr, x + b, y + b, x + w - b, y + h - b, pressed ? &G_RING_P : &G_RING_N);
    sr_fill(sr, x + b, y + h - 2 * b, x + w - b, y + h - b, &G_SHADOW);
    sr_fill(sr, x + 2 * b, y + 2 * b, x + w - 2 * b, y + h - 3 * b, &G_FACE_N);
}
// Full 24 x 24 sprites (frame, bevel and icon with its own shading), normal and pressed, taken from the Horizon atlas
static const Color SP_JUMP_N_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.408f, 0.408f, 0.408f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_JUMP_N_R[44][5] = {{2,0,22,2,0}, {0,2,3,3,0}, {3,2,21,3,1}, {21,2,24,3,0}, {0,3,2,21,0}, {2,3,22,4,1}, {22,3,24,21,0}, {2,4,5,5,1}, {5,4,19,5,2}, {19,4,22,5,1}, {2,5,4,17,1}, {4,5,20,6,2}, {20,5,22,17,1}, {4,6,11,7,2}, {11,6,13,7,0}, {13,6,20,7,2}, {4,7,10,8,2}, {10,7,14,8,0}, {14,7,20,8,2}, {4,8,9,9,2}, {9,8,15,9,0}, {15,8,20,9,2}, {4,9,8,10,2}, {8,9,16,10,0}, {16,9,20,10,2}, {4,10,10,13,2}, {10,10,14,13,0}, {14,10,20,13,2}, {4,13,20,15,2}, {4,15,8,16,2}, {8,15,16,16,0}, {16,15,20,16,2}, {4,16,20,17,2}, {2,17,5,18,1}, {5,17,19,18,2}, {19,17,22,18,1}, {2,18,22,19,1}, {2,19,3,21,3}, {3,19,21,20,1}, {21,19,22,21,4}, {3,20,21,22,5}, {0,21,3,22,0}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_JUMP_P_PAL[7] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.659f, 0.659f, 0.659f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.902f, 0.902f, 0.902f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_JUMP_P_R[44][5] = {{2,2,22,3,0}, {0,3,3,4,0}, {3,3,21,4,1}, {21,3,24,4,0}, {0,4,2,21,0}, {2,4,22,5,1}, {22,4,24,21,0}, {2,5,5,6,1}, {5,5,19,6,2}, {19,5,22,6,1}, {2,6,4,18,1}, {4,6,20,7,2}, {20,6,22,18,1}, {4,7,11,8,2}, {11,7,13,8,3}, {13,7,20,8,2}, {4,8,10,9,2}, {10,8,14,9,3}, {14,8,20,9,2}, {4,9,9,10,2}, {9,9,15,10,3}, {15,9,20,10,2}, {4,10,8,11,2}, {8,10,16,11,3}, {16,10,20,11,2}, {4,11,10,14,2}, {10,11,14,14,3}, {14,11,20,14,2}, {4,14,20,16,2}, {4,16,8,17,2}, {8,16,16,17,3}, {16,16,20,17,2}, {4,17,20,18,2}, {2,18,5,19,1}, {5,18,19,19,2}, {19,18,22,19,1}, {2,19,22,20,1}, {2,20,3,21,4}, {3,20,21,21,1}, {21,20,22,21,5}, {0,21,3,22,0}, {3,21,21,22,6}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SNEAK_N_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.408f, 0.408f, 0.408f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SNEAK_N_R[43][5] = {{2,0,22,2,0}, {0,2,3,3,0}, {3,2,21,3,1}, {21,2,24,3,0}, {0,3,2,21,0}, {2,3,22,4,1}, {22,3,24,21,0}, {2,4,5,5,1}, {5,4,19,5,2}, {19,4,22,5,1}, {2,5,4,17,1}, {4,5,20,7,2}, {20,5,22,17,1}, {4,7,10,10,2}, {10,7,14,10,0}, {14,7,20,10,2}, {4,10,8,11,2}, {8,10,16,11,0}, {16,10,20,11,2}, {4,11,9,12,2}, {9,11,15,12,0}, {15,11,20,12,2}, {4,12,10,13,2}, {10,12,14,13,0}, {14,12,20,13,2}, {4,13,11,14,2}, {11,13,13,14,0}, {13,13,20,14,2}, {4,14,8,15,2}, {8,14,16,15,0}, {16,14,20,15,2}, {4,15,20,17,2}, {2,17,5,18,1}, {5,17,19,18,2}, {19,17,22,18,1}, {2,18,22,19,1}, {2,19,3,21,3}, {3,19,21,20,1}, {21,19,22,21,4}, {3,20,21,22,5}, {0,21,3,22,0}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SNEAK_P_PAL[7] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.659f, 0.659f, 0.659f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.902f, 0.902f, 0.902f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SNEAK_P_R[43][5] = {{2,2,22,3,0}, {0,3,3,4,0}, {3,3,21,4,1}, {21,3,24,4,0}, {0,4,2,21,0}, {2,4,22,5,1}, {22,4,24,21,0}, {2,5,5,6,1}, {5,5,19,6,2}, {19,5,22,6,1}, {2,6,4,18,1}, {4,6,20,8,2}, {20,6,22,18,1}, {4,8,10,11,2}, {10,8,14,11,3}, {14,8,20,11,2}, {4,11,8,12,2}, {8,11,16,12,3}, {16,11,20,12,2}, {4,12,9,13,2}, {9,12,15,13,3}, {15,12,20,13,2}, {4,13,10,14,2}, {10,13,14,14,3}, {14,13,20,14,2}, {4,14,11,15,2}, {11,14,13,15,3}, {13,14,20,15,2}, {4,15,8,16,2}, {8,15,16,16,3}, {16,15,20,16,2}, {4,16,20,18,2}, {2,18,5,19,1}, {5,18,19,19,2}, {19,18,22,19,1}, {2,19,22,20,1}, {2,20,3,21,4}, {3,20,21,21,1}, {21,20,22,21,5}, {0,21,3,22,0}, {3,21,21,22,6}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SPRINT_N_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.408f, 0.408f, 0.408f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SPRINT_N_R[58][5] = {{2,0,22,2,0}, {0,2,3,3,0}, {3,2,21,3,1}, {21,2,24,3,0}, {0,3,2,21,0}, {2,3,22,4,1}, {22,3,24,21,0}, {2,4,5,5,1}, {5,4,19,5,2}, {19,4,22,5,1}, {2,5,4,17,1}, {4,5,20,7,2}, {20,5,22,17,1}, {4,7,7,9,2}, {7,7,10,8,0}, {10,7,12,8,2}, {12,7,15,8,0}, {15,7,20,8,2}, {7,8,11,9,0}, {11,8,12,9,2}, {12,8,16,9,0}, {16,8,20,9,2}, {4,9,8,10,2}, {8,9,12,10,0}, {12,9,13,10,2}, {13,9,17,10,0}, {17,9,20,10,2}, {4,10,9,12,2}, {9,10,13,12,0}, {13,10,14,12,2}, {14,10,18,12,0}, {18,10,20,12,2}, {4,12,8,13,2}, {8,12,12,13,0}, {12,12,13,13,2}, {13,12,17,13,0}, {17,12,20,13,2}, {4,13,7,15,2}, {7,13,11,14,0}, {11,13,12,14,2}, {12,13,16,14,0}, {16,13,20,14,2}, {7,14,10,15,0}, {10,14,12,15,2}, {12,14,15,15,0}, {15,14,20,15,2}, {4,15,20,17,2}, {2,17,5,18,1}, {5,17,19,18,2}, {19,17,22,18,1}, {2,18,22,19,1}, {2,19,3,21,3}, {3,19,21,20,1}, {21,19,22,21,4}, {3,20,21,22,5}, {0,21,3,22,0}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SPRINT_P_PAL[7] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.659f, 0.659f, 0.659f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.902f, 0.902f, 0.902f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SPRINT_P_R[58][5] = {{2,2,22,3,0}, {0,3,3,4,0}, {3,3,21,4,1}, {21,3,24,4,0}, {0,4,2,21,0}, {2,4,22,5,1}, {22,4,24,21,0}, {2,5,5,6,1}, {5,5,19,6,2}, {19,5,22,6,1}, {2,6,4,18,1}, {4,6,20,8,2}, {20,6,22,18,1}, {4,8,7,10,2}, {7,8,10,9,3}, {10,8,12,9,2}, {12,8,15,9,3}, {15,8,20,9,2}, {7,9,11,10,3}, {11,9,12,10,2}, {12,9,16,10,3}, {16,9,20,10,2}, {4,10,8,11,2}, {8,10,12,11,3}, {12,10,13,11,2}, {13,10,17,11,3}, {17,10,20,11,2}, {4,11,9,13,2}, {9,11,13,13,3}, {13,11,14,13,2}, {14,11,18,13,3}, {18,11,20,13,2}, {4,13,8,14,2}, {8,13,12,14,3}, {12,13,13,14,2}, {13,13,17,14,3}, {17,13,20,14,2}, {4,14,7,16,2}, {7,14,11,15,3}, {11,14,12,15,2}, {12,14,16,15,3}, {16,14,20,15,2}, {7,15,10,16,3}, {10,15,12,16,2}, {12,15,15,16,3}, {15,15,20,16,2}, {4,16,20,18,2}, {2,18,5,19,1}, {5,18,19,19,2}, {19,18,22,19,1}, {2,19,22,20,1}, {2,20,3,21,4}, {3,20,21,21,1}, {21,20,22,21,5}, {0,21,3,22,0}, {3,21,21,22,6}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SWORD_N_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.408f, 0.408f, 0.408f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SWORD_N_R[63][5] = {{2,0,22,2,0}, {0,2,3,3,0}, {3,2,21,3,1}, {21,2,24,3,0}, {0,3,2,21,0}, {2,3,22,4,1}, {22,3,24,21,0}, {2,4,5,5,1}, {5,4,16,5,2}, {16,4,19,5,0}, {19,4,22,5,1}, {2,5,4,17,1}, {4,5,15,6,2}, {15,5,19,6,0}, {19,5,20,7,2}, {20,5,22,17,1}, {4,6,14,7,2}, {14,6,19,7,0}, {4,7,13,8,2}, {13,7,18,8,0}, {18,7,20,8,2}, {4,8,12,9,2}, {12,8,17,9,0}, {17,8,20,9,2}, {4,9,6,11,2}, {6,9,8,10,0}, {8,9,11,10,2}, {11,9,16,10,0}, {16,9,20,10,2}, {6,10,9,11,0}, {9,10,10,11,2}, {10,10,15,11,0}, {15,10,20,11,2}, {4,11,7,13,2}, {7,11,14,12,0}, {14,11,20,12,2}, {7,12,13,13,0}, {13,12,20,13,2}, {4,13,8,14,2}, {8,13,12,14,0}, {12,13,20,14,2}, {4,14,7,15,2}, {7,14,13,15,0}, {13,14,20,15,2}, {4,15,5,17,2}, {5,15,9,16,0}, {9,15,10,16,2}, {10,15,14,16,0}, {14,15,20,17,2}, {5,16,8,18,0}, {8,16,12,17,2}, {12,16,14,17,0}, {2,17,5,18,1}, {8,17,19,18,2}, {19,17,22,18,1}, {2,18,22,19,1}, {2,19,3,21,3}, {3,19,21,20,1}, {21,19,22,21,4}, {3,20,21,22,5}, {0,21,3,22,0}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_SWORD_P_PAL[7] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.659f, 0.659f, 0.659f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.902f, 0.902f, 0.902f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_SWORD_P_R[63][5] = {{2,2,22,3,0}, {0,3,3,4,0}, {3,3,21,4,1}, {21,3,24,4,0}, {0,4,2,21,0}, {2,4,22,5,1}, {22,4,24,21,0}, {2,5,5,6,1}, {5,5,16,6,2}, {16,5,19,6,3}, {19,5,22,6,1}, {2,6,4,18,1}, {4,6,15,7,2}, {15,6,19,7,3}, {19,6,20,8,2}, {20,6,22,18,1}, {4,7,14,8,2}, {14,7,19,8,3}, {4,8,13,9,2}, {13,8,18,9,3}, {18,8,20,9,2}, {4,9,12,10,2}, {12,9,17,10,3}, {17,9,20,10,2}, {4,10,6,12,2}, {6,10,8,11,3}, {8,10,11,11,2}, {11,10,16,11,3}, {16,10,20,11,2}, {6,11,9,12,3}, {9,11,10,12,2}, {10,11,15,12,3}, {15,11,20,12,2}, {4,12,7,14,2}, {7,12,14,13,3}, {14,12,20,13,2}, {7,13,13,14,3}, {13,13,20,14,2}, {4,14,8,15,2}, {8,14,12,15,3}, {12,14,20,15,2}, {4,15,7,16,2}, {7,15,13,16,3}, {13,15,20,16,2}, {4,16,5,18,2}, {5,16,9,17,3}, {9,16,10,17,2}, {10,16,14,17,3}, {14,16,20,18,2}, {5,17,8,19,3}, {8,17,12,18,2}, {12,17,14,18,3}, {2,18,5,19,1}, {8,18,19,19,2}, {19,18,22,19,1}, {2,19,22,20,1}, {2,20,3,21,4}, {3,20,21,21,1}, {21,20,22,21,5}, {0,21,3,22,0}, {3,21,21,22,6}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_CROSS_N_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.408f, 0.408f, 0.408f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.071f, 0.071f, 0.075f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_CROSS_N_R[36][5] = {{2,0,22,2,0}, {0,2,3,3,0}, {3,2,21,3,1}, {21,2,24,3,0}, {0,3,2,21,0}, {2,3,22,4,1}, {22,3,24,21,0}, {2,4,5,5,1}, {5,4,19,5,2}, {19,4,22,5,1}, {2,5,4,17,1}, {4,5,11,9,2}, {11,5,13,9,0}, {13,5,20,9,2}, {20,5,22,17,1}, {4,9,20,10,2}, {4,10,6,12,2}, {6,10,10,12,0}, {10,10,14,12,2}, {14,10,18,12,0}, {18,10,20,12,2}, {4,12,20,13,2}, {4,13,11,17,2}, {11,13,13,17,0}, {13,13,20,17,2}, {2,17,5,18,1}, {5,17,19,18,2}, {19,17,22,18,1}, {2,18,22,19,1}, {2,19,3,21,3}, {3,19,21,20,1}, {21,19,22,21,4}, {3,20,21,22,5}, {0,21,3,22,0}, {21,21,24,22,0}, {2,22,22,24,0}};
static const Color SP_CROSS_P_PAL[6] = {{0.000f, 0.000f, 0.000f, 1.f}, {0.659f, 0.659f, 0.659f, 1.f}, {0.502f, 0.502f, 0.502f, 1.f}, {0.902f, 0.902f, 0.902f, 1.f}, {0.314f, 0.314f, 0.318f, 1.f}, {0.224f, 0.224f, 0.235f, 1.f}};
static const unsigned char SP_CROSS_P_R[35][5] = {{2,2,22,3,0}, {0,3,3,4,0}, {3,3,21,4,1}, {21,3,24,4,0}, {0,4,2,21,0}, {2,4,22,5,1}, {22,4,24,20,0}, {2,5,5,6,1}, {5,5,19,6,2}, {19,5,22,6,1}, {2,6,4,18,1}, {4,6,11,10,2}, {11,6,13,10,3}, {13,6,20,10,2}, {20,6,22,18,1}, {4,10,20,11,2}, {4,11,6,13,2}, {6,11,10,13,3}, {10,11,14,13,2}, {14,11,18,13,3}, {18,11,20,13,2}, {4,13,20,14,2}, {4,14,11,18,2}, {11,14,13,18,3}, {13,14,20,18,2}, {2,18,5,19,1}, {5,18,19,19,2}, {19,18,22,19,1}, {2,19,22,20,1}, {2,20,3,21,4}, {3,20,21,21,1}, {21,20,24,22,0}, {0,21,3,22,0}, {3,21,21,22,5}, {2,22,22,24,0}};
#define SPRITE_OF(NAME) SP_##NAME##_PAL, SP_##NAME##_R, (int)(sizeof SP_##NAME##_R / 5)

static void drawGfxBtn(void* sr, int i, int x, int y, int w, int h) {
    bool held = (g_holdMask >> i) & 1u;
    bool on = i == B_AUTOSPR && g_on[B_AUTOSPR];
    bool p = held || on;
    if (g_glOn && !g_glDisabled) {
        if (glActive()) {
            int t = i == B_ATTACK ? 3 : (i == B_PLACE ? 4 : (i == B_SNEAK ? 1 : (i == B_AUTOSPR ? 2 : 0)));
            qSprite((float)x, (float)y, (float)w, (float)h, t * 48 + (p ? 24 : 0), 0, 24, 24);
            return;
        }
        g_glWantInit = true;
    }
    if (g_lightBtn || g_glDisabled) {                                      // GL layer unusable: the light 5-fill version, not the 100-fill sprite
        const unsigned short* ic = IC_JUMP;
        switch (i) {
        case B_ATTACK: ic = IC_SWORD; break;
        case B_PLACE: ic = IC_CROSS; break;
        case B_SNEAK: ic = IC_SNEAK; break;
        case B_AUTOSPR: ic = IC_SPRINT; break;
        default: break;
        }
        drawTileLight(sr, x, y, w, h, p);
        int is = (w < h ? w : h) * 16 / 24;
        drawIcon(sr, ic, x + w * 4 / 24, y + h * 4 / 24, is, p ? &G_ICON_P : &G_ICON_N);
        return;
    }
    switch (i) {
    case B_ATTACK:  if (p) drawSprite(sr, x, y, w, h, SPRITE_OF(SWORD_P), 24, 24);  else drawSprite(sr, x, y, w, h, SPRITE_OF(SWORD_N), 24, 24);  break;
    case B_PLACE:   if (p) drawSprite(sr, x, y, w, h, SPRITE_OF(CROSS_P), 24, 24);  else drawSprite(sr, x, y, w, h, SPRITE_OF(CROSS_N), 24, 24);  break;
    case B_SNEAK:   if (p) drawSprite(sr, x, y, w, h, SPRITE_OF(SNEAK_P), 24, 24);  else drawSprite(sr, x, y, w, h, SPRITE_OF(SNEAK_N), 24, 24);  break;
    case B_AUTOSPR: if (p) drawSprite(sr, x, y, w, h, SPRITE_OF(SPRINT_P), 24, 24); else drawSprite(sr, x, y, w, h, SPRITE_OF(SPRINT_N), 24, 24); break;
    default:        if (p) drawSprite(sr, x, y, w, h, SPRITE_OF(JUMP_P), 24, 24);   else drawSprite(sr, x, y, w, h, SPRITE_OF(JUMP_N), 24, 24);   break;
    }
}

// Attack button: the game's own action handler with an ATTACK-only intention.
// Intention bits (decoded from the game's press functions): 0x04 destroy, 0x10 interact, 0x20 build, 0x40 attack.
// DestoryOrAttack = 0x44, BuildOrAttack = 0x60, BuildOrInteract = 0x30, DestroyOrInteract = 0x14.
// 0x40 alone attacks the entity under the crosshair and never touches a block. It is the same path a normal tap uses,
// so it also works on servers (the handler sends the packets).
static int g_atkIntent = 0x40;
static volatile bool g_ownCall = false;                              // true while WE call the game's press functions
static int hitType() {                                                // type of the crosshair target: 0 block, 1 entity, 3 nothing (-1 unknown)
    if (!entity_getLevel || !level_getHitResult || !g_localPlayer) return -1;
    void* lv = entity_getLevel(g_localPlayer);
    if ((uintptr_t)lv < 0x10000) return -1;
    const char* hr = (const char*)level_getHitResult(lv);
    return hr ? *(const int*)hr : -1;
}
static void pressAttack(void* client) {                               // intention 0x44 = destroy + attack (the game's own tap/hold)
    void (*fn)(void*) = mc_attackPress2 ? mc_attackPress2 : mc_attackPress;
    if (!fn) return;
    g_ownCall = true; fn(client); g_ownCall = false;
}
static void pressPlace(void* client) {                                // intention 0x30 = build + interact
    if (!mc_placePress) return;
    g_ownCall = true; mc_placePress(client); g_ownCall = false;
}

static void drawOverlay(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;

    updateGuiSize(client);
    // minimap (movable / resizable in edit mode)
    int mx = MAP_DEF_X, my = MAP_DEF_Y, mw = 0, mh = 0;
    if (g_on[B_MAP]) {
        inGameRect(B_MAP, &mx, &my, &mw, &mh);
        if (g_editMode)
            sr_fill(sr, mx - 4, my - 4, mx + mw + 4, my + mh + 4, g_editSel == B_MAP ? &C_YELLOW : &C_OFF);
        drawMap(sr, font, client, mx, my, mapCell());
    }

    // info text: right of the map
    int tx = g_on[B_MAP] ? mx + mw + 6 : 4;
    int ty = g_on[B_MAP] ? my + 2 : 18;                  // 18: below the Android status bar (clock / icons drew over the FPS text at y = 4)


    // welcome banner for the first 12 seconds after the HUD first appears
    static long long hudStart = 0;
    long long now = nowMs();
    if (!hudStart) hudStart = now;
    if (now - hudStart < 12000) {
        text(SL_BANNER + 0, sr, font, "LegendPro Client",           tx, ty, &C_CYAN);   ty += 10;
        text(SL_BANNER + 1, sr, font, "Welcome to LegendPro3.4",   tx, ty, &C_CYAN);   ty += 10;
        text(SL_BANNER + 2, sr, font, "Made by LegendPro",         tx, ty, &C_YELLOW); ty += 10;
        text(SL_BANNER + 3, sr, font, "YouTuber : LegendPro9956",  tx, ty, &C_RED);    ty += 12;
    }

    // live data, read fresh every frame
    char buf[64];
    if (g_on[B_FPS]) {
        snprintf(buf, sizeof buf, "FPS: %d", g_fps);
        text(SL_FPS, sr, font, buf, tx, ty, &C_OFF, 500);
        ty += 10;
    }
    if (g_on[B_POS] && entity_getPos && client_getLocalPlayer) {
        void* p = client_getLocalPlayer(client);
        const float* pos = p ? entity_getPos(p) : nullptr;
        if (pos) {
            snprintf(buf, sizeof buf, "XYZ: %d %d %d", (int)__builtin_floorf(pos[0]),
                     (int)__builtin_floorf(pos[1]), (int)__builtin_floorf(pos[2]));
            text(SL_POS, sr, font, buf, tx, ty, &C_YELLOW, 200);
            ty += 10;
            if (g_freecam) {
                snprintf(buf, sizeof buf, "CAM: %d %d %d",
                         (int)__builtin_floorf(pos[0] + g_camOff.x),
                         (int)__builtin_floorf(pos[1] + g_camOff.y),
                         (int)__builtin_floorf(pos[2] + g_camOff.z));
                text(SL_CAM, sr, font, buf, tx, ty, &C_CYAN, 200);
                ty += 10;
            }
        }
    }
    if (g_on[B_ARMOR] && client_getLocalPlayer && mob_getArmor && item_isNull &&
        item_getMaxDamage && item_getDamageValue) {
        void* player = client_getLocalPlayer(client);
        static const char* N[4] = {"H", "C", "L", "B"};   // head, chest, legs, boots
        for (int slot = 0; player && slot < 4; slot++) {
            void* it = mob_getArmor(player, slot);
            if (!it || item_isNull(it)) {
                snprintf(buf, sizeof buf, "%s: -", N[slot]);
            } else {
                int mx = item_getMaxDamage(it);
                int left = mx - item_getDamageValue(it);
                snprintf(buf, sizeof buf, "%s: %d/%d", N[slot], left, mx);
            }
            text(SL_ARMOR + slot, sr, font, buf, tx, ty, &C_OFF, 500);
            ty += 10;
        }
    }

    // in-game buttons
    for (int i = 0; i < B_COUNT; i++) {
        if (i == B_MAP) continue;                       // drawn above
        int x, y, w, h;
        if (!inGameRect(i, &x, &y, &w, &h)) continue;
        if (g_editMode)
            sr_fill(sr, x - 1, y - 1, x + w + 1, y + h + 1, i == g_editSel ? &C_YELLOW : &C_OFF);
        if (i == B_JOY) { drawJoy(sr, x, y, w); continue; }
        if (isGfxBtn(i)) { drawGfxBtn(sr, i, x, y, w, h); continue; }
        bool action = (i == B_VIEW || i == B_Q || i == B_CLOCK);
        sr_fill(sr, x, y, x + w, y + h, (!action && g_on[i]) ? &C_BTN_ON : &C_BTN_BG);
        const char* label = SHORTL[i];
        char clk[32];
        if (i == B_CLOCK) { clockText(clk, sizeof clk); label = clk; }
        else if (i == B_OFFHAND) label = offhandLabel(w / 6 - 1);
        else if (i == B_ZOOM) { snprintf(clk, sizeof clk, g_zoomLevel ? "ZOOM %d" : "ZOOM", g_zoomLevel); label = clk; }
        int tw = (int)strlen(label) * 6;
        text(SL_GBTN + i, sr, font, label, x + (w - tw) / 2, y + (h - 8) / 2 + 1, &C_OFF, i == B_CLOCK ? 500 : 0);
    }

    // edit panel
    if (g_editMode) {
        int ex, ey, ew, eh;
        tbRect(0, &ex, &ey, &ew, &eh);
        char info[64];
        int bx, by, bw, bh;
        if (g_editSel >= 0 && g_editSel < B_COUNT && inGameRect(g_editSel, &bx, &by, &bw, &bh))
            snprintf(info, sizeof info, "EDIT %s  x%d y%d  %dx%d  step %d", g_editSel == B_MAP ? "MAP" : SHORTL[g_editSel], bx, by, bw, bh, EP_STEPS[g_editStep & 3]);
        else
            snprintf(info, sizeof info, "EDIT: tap a button, drag it, or use the arrows");
        text(SL_EDIT + 14, sr, font, info, (int)g_guiW / 2 - (int)strlen(info) * 3, ey - 12, &C_YELLOW, 120);
        for (int k = 0; k < EP_N; k++) {
            int x, y, w, h;
            tbRect(k, &x, &y, &w, &h);
            sr_fill(sr, x, y, x + w, y + h, &C_BG);
            char lb[12];
            if (k == 4) snprintf(lb, sizeof lb, "ST %d", EP_STEPS[g_editStep & 3]); else snprintf(lb, sizeof lb, "%s", EP_LABEL[k]);
            text(SL_EDIT + k, sr, font, lb, x + (w - (int)strlen(lb) * 6) / 2, y + 3, k == 6 ? &C_ON : (k == 5 ? &C_RED : &C_OFF));
        }
    }
}

// ---------------- LegendPro page inside the game's Options screen ----------------
// The Options screen shows a column of category tabs on the left. We add a
// 4th tab ("LP") under them; when it is selected a grid of switch tiles covers
// the content area (3 or 4 tiles per row, green = on, tap a tile to switch it).
//  - BUTTONS rows: switch on = a button for it appears on the screen
//  - HUD rows: switch on = shown;  ALWAYS ON rows cannot be switched off
static const int OPT_TAB_X = 5, OPT_TAB_Y = 176, OPT_TAB_W = 28, OPT_TAB_H = 27;
static volatile int g_optBot = 225;                  // bottom of the Options content (GUI units, follows the GUI scale)
#define OPT_CY1 ((int)g_optBot)
static const int OPT_CX0 = 70, OPT_CY0 = 27, OPT_CTRL_X0 = 4;      // content area (GUI units)
static const int OPT_ROW0 = 44;                                  // first tile / header row (GUI units)
static const Color OPT_BG   = {0.07f, 0.07f, 0.08f, 1.f};
static const Color OPT_ROW  = {0.17f, 0.17f, 0.18f, 1.f};
static const Color OPT_SWON = {0.15f, 0.60f, 0.20f, 1.f};
static const Color OPT_SWOF = {0.38f, 0.38f, 0.38f, 1.f};
static const Color OPT_WHITE_FRAME = {1.f, 1.f, 1.f, 1.f};
static const Color OPT_GREY_FRAME  = {0.45f, 0.45f, 0.45f, 1.f};
static const Color OPT_TILE_ON  = {0.145f, 0.32f, 0.12f, 1.f};   // tile colours (design 3)
static const Color OPT_TILE_ONB = {0.36f, 0.82f, 0.29f, 1.f};
static const Color OPT_TILE_B   = {0.06f, 0.06f, 0.06f, 1.f};
static const Color OPT_TILE_OFFB = {0.09f, 0.09f, 0.10f, 1.f};   // visible frame of a tile that is off
static const Color OPT_TILE_OFF  = {0.165f, 0.165f, 0.17f, 1.f};   // body of a tile that is off

struct OptRow { int kind; int idx; const char* label; const char* tile; };   // tile = short sentence-case text shown on the tile   // kind: 0 header, 1 button switch, 2 display switch, 3 reset, 4 always on
static const OptRow OPT_TABLE[] = {
    {0, -1, "BUTTONS"},
    {1, B_VIEW, "F5 Button", "F5 view"},
    {1, B_FREECAM, "Cam Button", "Free cam"},
    {1, B_Q, "Drop Button", "Drop item"},
    {1, B_EDIT, "Edit Button", "Edit buttons"},
    {1, B_CLOCK, "Clock (time/day)", "Clock"},
    {1, B_ZOOM, "Zoom Button", "Zoom"},
    {1, B_OFFHAND, "Offhand Button", "Offhand"},
    {1, B_LIGHT, "Full Bright", "Full bright"},
    {1, B_NOCLOUD, "No Clouds", "No clouds"},
    {1, B_NOSTAR, "No Stars", "No stars"},
    {1, B_CLEAR, "Clear Weather", "Clear weather"},
    {1, B_OUTLINE, "Outline Selection", "Outline"},
    {1, B_AUTOSPR, "Sprint Button", "Sprint"},
    {1, B_NOBOB, "No View Bobbing", "No bobbing"},
    {1, B_SMOOTH, "Smooth Camera", "Smooth cam"},
    {1, B_NOPART, "No Particles", "No particles"},
    {1, B_NOHURT, "No Hurt Cam", "No hurt cam"},
    {3, -1, "Reset Button Layout", "Reset layout"},
    {0, -1, ""},
    {0, -1, "TOUCH"},
    {5, -1, "Touch Controls  >", "Touch controls"},
    {6, -1, "Max FPS", "Max FPS"},
    {7, -1, "FPS Boost", "FPS boost"},
    {0, -1, "HUD"},
    {2, B_MAP, "Minimap", "Minimap"},
    {2, B_FPS, "FPS Counter", "FPS counter"},
    {2, B_POS, "XYZ Position", "XYZ position"},
    {2, B_ARMOR, "Armor Durability", "Armor"},
    {2, B_NAMES, "Player Names", "Player names"},
    {0, -1, "COMMANDS"},
    {4, B_CMDS, "Commands", "Commands"},
};
static const int OPT_ROW_COUNT = (int)(sizeof(OPT_TABLE) / sizeof(OPT_TABLE[0]));

// Tile layout (design 3, exactly like the mock-up): wide tiles, TWO per row, icon above a short label.
// A header starts a new tile row. The grid is taller than the page, so it scrolls: drag a finger up / down
// on the page. Tiles that are partly outside the page are clipped (fills) and their text is hidden.
static const int OPT_COLS = 2;                                   // tiles per row (design 3 = two)
static const int OPT_TH = 50, OPT_GAP = 5, OPT_HH = 11;          // tile height, gap, header height
static const int OPT_VIS0 = 42;
#define OPT_VIS1 ((int)g_optBot)              // visible window of the grid
// fill clipped to the visible window (tiles that scroll in / out are cut at the page edge)
static void optFill(void* sr, int x0, int y0, int x1, int y1, const Color* c) {
    if (y0 < OPT_VIS0) y0 = OPT_VIS0;
    if (y1 > OPT_VIS1) y1 = OPT_VIS1;
    if (y1 <= y0 || x1 <= x0) return;
    sr_fill(sr, x0, y0, x1, y1, c);
}
static int g_oRect[OPT_ROW_COUNT][4];
static float g_oLayW = -1.f;
static int g_optScroll = 0, g_optScrollMax = 0, g_oContentEnd = 0;
static void optSetScroll(int v) {
    if (v > g_optScrollMax) v = g_optScrollMax;
    if (v < 0) v = 0;
    g_optScroll = v;
}
static void optLayout() {
    float totalW = g_optW - OPT_CX0 - 14.f;
    const int cols = OPT_COLS;
    float colW = totalW / (float)cols;
    int y = OPT_ROW0, col = 0;
    for (int r = 0; r < OPT_ROW_COUNT; r++) {
        int* q = g_oRect[r];
        if (OPT_TABLE[r].kind == 0) {
            if (col > 0) { y += OPT_TH + OPT_GAP; col = 0; }
            q[0] = OPT_CX0 + 6; q[1] = y; q[2] = q[0] + (int)totalW; q[3] = y + OPT_HH;
            if (OPT_TABLE[r].label[0]) y += OPT_HH;
        } else {
            q[0] = OPT_CX0 + 6 + (int)(col * colW);
            q[2] = q[0] + (int)colW - OPT_GAP;
            q[1] = y; q[3] = y + OPT_TH;
            if (++col == cols) { y += OPT_TH + OPT_GAP; col = 0; }
        }
    }
    if (col > 0) y += OPT_TH + OPT_GAP;
    g_oContentEnd = y;
    g_optScrollMax = y - OPT_VIS1 > 0 ? y - OPT_VIS1 : 0;
    g_oLayW = g_optW;
    optSetScroll(g_optScroll);
}
// false when the row is completely outside the visible window (partly visible rows are kept and clipped)
static bool optRowRect(int r, int* x0, int* y0, int* x1, int* y1) {
    if (r < 0 || r >= OPT_ROW_COUNT) return false;
    if (g_oLayW != g_optW) optLayout();
    *x0 = g_oRect[r][0]; *x1 = g_oRect[r][2];
    *y0 = g_oRect[r][1] - g_optScroll; *y1 = g_oRect[r][3] - g_optScroll;
    return *y1 > OPT_VIS0 && *y0 < OPT_VIS1;
}

// hit codes: -2 = our tab, >= 0 = a switch row (index into OPT_TABLE), -3 = covered area, -1 = none
static int optHit(float gx, float gy) {
    if (!g_optPage) return -1;
    for (int r = 0; r < OPT_ROW_COUNT; r++) {
        int x0, y0, x1, y1;
        if (OPT_TABLE[r].kind == 0 || OPT_TABLE[r].kind == 4 || !optRowRect(r, &x0, &y0, &x1, &y1)) continue;
        if (gx >= x0 && gx < x1 && gy >= y0 && gy < y1 && gy >= OPT_VIS0 && gy < OPT_VIS1) return r;   // the whole tile is the switch
    }
    if (gx >= OPT_CX0 && gy >= OPT_CY0 && gy < OPT_CY1) return -3;
    return -1;
}

static void optStateText(const OptRow& R, char* buf, size_t n, bool* on) {
    switch (R.kind) {
    case 1:  *on = g_btnOn[R.idx]; snprintf(buf, n, *on ? "ON" : "OFF"); break;
    case 3:  *on = false; snprintf(buf, n, "TAP"); break;
    case 5:  *on = false; snprintf(buf, n, "OPEN"); break;
    case 7:  *on = g_boost != 0; snprintf(buf, n, g_boost == 0 ? "OFF" : (g_boost == 1 ? "ON" : "MAX")); break;
    case 6:  *on = g_fpsMode != 0; if (g_fpsMode == 0) snprintf(buf, n, "AUTO"); else snprintf(buf, n, "%d", g_fpsMode == 1 ? 60 : (g_fpsMode == 2 ? 90 : 120)); break;
    case 4:  *on = true;  snprintf(buf, n, "ON"); break;
    default:
        *on = g_on[R.idx];
        snprintf(buf, n, *on ? "ON" : "OFF");
        break;
    }
}

// ---------------- Touch Controls page (inside the LP tab of Options) ----------------
static const int CTRL_PRESET[3] = {1, 3, 0};
static const char* CTRL_NAME[3] = {"Joystick and tap to interact", "Joystick and crosshair aiming", "Off (the game's own controls)"};
static const char* CTRL_DESC[3][2] = {
    {"Own joystick moves you, tap to interact.", "Own Jump, Sneak and Sprint buttons."},
    {"Sword attacks and breaks, crosshair", "places blocks. Screen turns the camera."},
    {"No own buttons. Nothing is changed.", ""}};
static const Color CP_SKY = {0.47f, 0.64f, 0.95f, 1.f};
static const Color CP_GND = {0.38f, 0.62f, 0.25f, 1.f};
static const Color CP_LEAF = {0.17f, 0.40f, 0.13f, 1.f};
static const Color CP_TRUNK = {0.38f, 0.26f, 0.12f, 1.f};
static const Color CP_SLOT = {0.13f, 0.13f, 0.14f, 0.85f};
static const Color CP_WHITE = {0.95f, 0.95f, 0.95f, 1.f};
static const Color CP_DIAM_SEL = {0.93f, 0.97f, 0.93f, 1.f};
// round (diamond) marker, like the radio buttons of the Horizon client: rows of growing width
static void drawDiamond(void* sr, int cx, int cy, int r, const Color* c) {
    for (int dy = -r; dy <= r; dy++) {
        int half = r - (dy < 0 ? -dy : dy);
        sr_fill(sr, cx - half, cy + dy, cx + half + 1, cy + dy + 1, c);
    }
}

static bool ctrlRect(int kind, int idx, int* x, int* y, int* w, int* h) {
    int lx = (int)g_optW - 182;
    switch (kind) {
    case 0: *x = OPT_CTRL_X0 + 4; *y = OPT_CY0 + 3; *w = 46; *h = 13; return true;                       // back
    case 1: *x = lx; *y = 44 + idx * 25; *w = 176; *h = 23; return idx >= 0 && idx < 3;               // radio
    case 2: *x = lx; *y = 122 + idx * 14; *w = 176; *h = 12; return idx >= 0 && idx < 5;              // switches
    case 3: *x = lx; *y = 198; *w = 176; *h = 18; return true;                                        // SELECT
    }
    return false;
}
static void ctrlTap(float gx, float gy) {
    int x, y, w, h;
    ctrlRect(0, 0, &x, &y, &w, &h);
    if (gx >= x && gx < x + w && gy >= y && gy < y + h) { g_ctrlPage = false; return; }
    for (int i = 0; i < 3; i++) {
        ctrlRect(1, i, &x, &y, &w, &h);
        if (gx >= x && gx < x + w && gy >= y && gy < y + h) { g_ctrlSel = CTRL_PRESET[i]; return; }
    }
    for (int i = 0; i < 5; i++) {
        ctrlRect(2, i, &x, &y, &w, &h);
        if (gx >= x && gx < x + w && gy >= y && gy < y + h) {
            if (i == 0) g_hideNative = !g_hideNative; else if (i == 1) g_dpFlipX = !g_dpFlipX; else if (i == 2) g_dpFlipY = !g_dpFlipY;
            else if (i == 3) g_glassOn = !g_glassOn; else { g_glOn = true; g_glWantInit = true; }                  // Fast GL buttons stay ON (off = big FPS drop)
            g_cfgDirty = true; return;
        }
    }
    ctrlRect(3, 0, &x, &y, &w, &h);
    if (gx >= x && gx < x + w && gy >= y && gy < y + h) g_ctrlApply = g_ctrlSel + 1;
}
static void drawCtrlPage(void* sr, void* font) {
    int x, y, w, h;
    ctrlRect(0, 0, &x, &y, &w, &h);
    sr_fill(sr, x, y, x + w, y + h, &OPT_ROW);
    text(SL_CTRL + 1, sr, font, "< BACK", x + 5, y + 3, &C_OFF);
    text(SL_CTRL + 0, sr, font, "TOUCH CONTROLS - pick a control mode", x + w + 8, y + 3, &C_CYAN);
    for (int i = 0; i < 3; i++) {
        ctrlRect(1, i, &x, &y, &w, &h);
        bool sel = g_ctrlSel == CTRL_PRESET[i];
        sr_fill(sr, x, y, x + w, y + h, &OPT_ROW);
        drawDiamond(sr, x + 10, y + 11, 5, sel ? &OPT_SWON : &OPT_SWOF);
        if (sel) drawDiamond(sr, x + 10, y + 11, 2, &CP_DIAM_SEL);
        text(SL_CTRL + 2 + i, sr, font, CTRL_NAME[i], x + 19, y + 3, &C_OFF);
        if (g_ctrlMode == CTRL_PRESET[i]) text(SL_CTRL + 6, sr, font, "in use", x + 19, y + 13, &C_ON);
    }
    static const char* FL[5] = {"Hide game's own buttons", "Extra flip left / right", "Extra flip forward / back", "Glass joystick base", "Fast GL buttons"};
    static const int FLS[5] = {7, 8, 20, 16, 17}, FSS[5] = {9, 10, 21, 18, 19};
    for (int i = 0; i < 5; i++) {
        ctrlRect(2, i, &x, &y, &w, &h);
        bool on = i == 0 ? g_hideNative : (i == 1 ? g_dpFlipX : (i == 2 ? g_dpFlipY : (i == 3 ? g_glassOn : g_glOn)));
        sr_fill(sr, x, y, x + w, y + h, &OPT_ROW);
        text(SL_CTRL + FLS[i], sr, font, FL[i], x + 4, y + 2, &C_OFF);
        sr_fill(sr, x + w - 34, y + 1, x + w - 3, y + h - 1, on ? &OPT_SWON : &OPT_SWOF);
        text(SL_CTRL + FSS[i], sr, font, on ? "ON" : "OFF", x + w - 28, y + 2, &C_OFF);
    }
    ctrlRect(3, 0, &x, &y, &w, &h);
    sr_fill(sr, x, y, x + w, y + h, &OPT_SWON);
    text(SL_CTRL + 11, sr, font, "SELECT", x + (w - 36) / 2, y + 5, &C_OFF);

    // preview of the selected mode
    int lx = (int)g_optW - 182;
    int px = OPT_CTRL_X0 + 8, py = 44, pw = lx - 8 - px, ph = 100;
    sr_fill(sr, px, py, px + pw, py + ph, &CP_SKY);
    sr_fill(sr, px, py + ph * 6 / 10, px + pw, py + ph, &CP_GND);
    {   // the hotbar of the preview
        int hx = px + (pw - 9 * 11) / 2, hy = py + ph - 13;
        for (int sl = 0; sl < 9; sl++) {
            sr_fill(sr, hx + sl * 11, hy, hx + sl * 11 + 10, hy + 10, sl == 0 ? &CP_WHITE : &CP_SLOT);
            sr_fill(sr, hx + sl * 11 + 1, hy + 1, hx + sl * 11 + 9, hy + 9, &CP_SLOT);
        }
    }
    int m = g_ctrlSel;
    if (m == 3) {                                            // crosshair in the middle (aiming mode)
        int cx = px + pw / 2, cy = py + ph * 4 / 10;
        sr_fill(sr, cx - 4, cy, cx + 5, cy + 1, &CP_WHITE);
        sr_fill(sr, cx, cy - 4, cx + 1, cy + 5, &CP_WHITE);
    }
    if (m == 1 || m == 3) {                                  // game joystick
        drawJoy(sr, px + 10, py + ph - 62, 56);
    }
    int rx = px + pw - 28;
    if (m == 3) {
        drawGfxBtn(sr, B_PLACE,  rx, py + 6, 22, 22);
        drawGfxBtn(sr, B_JUMP,   rx, py + 32, 22, 22);
        drawGfxBtn(sr, B_SNEAK,  rx, py + 58, 22, 22);
        drawGfxBtn(sr, B_ATTACK, rx - 26, py + 20, 22, 22);
        drawGfxBtn(sr, B_AUTOSPR, rx - 26, py + 46, 22, 22);
    } else if (m == 1) {
        drawGfxBtn(sr, B_JUMP,   rx, py + 32, 22, 22);
        drawGfxBtn(sr, B_SNEAK,  rx, py + 58, 22, 22);
        drawGfxBtn(sr, B_AUTOSPR, rx - 26, py + 40, 22, 22);
    } else {
        text(SL_CTRL + 15, sr, font, "(game controls)", px + pw / 2 - 45, py + 40, &C_OFF);
    }
    int di = 2;
    for (int i = 0; i < 3; i++) if (CTRL_PRESET[i] == m) di = i;
    text(SL_CTRL + 12, sr, font, CTRL_DESC[di][0], px, py + ph + 6, &C_OFF);
    text(SL_CTRL + 13, sr, font, CTRL_DESC[di][1], px, py + ph + 17, &C_OFF);
    text(SL_CTRL + 14, sr, font, "Buttons can be moved / resized with the Edit button.", px, py + ph + 30, &C_YELLOW);
}

// ---- 24x24 line icons for the tiles (1 GUI unit per pixel, 2-unit strokes, same look as the design mock-up) ----
// Each icon is split once into a few filled rectangles (runs merged vertically), so a tile costs few fill calls.
enum { IC_EYE, IC_CAM, IC_DROP, IC_EDIT, IC_CLOCK, IC_ZOOM, IC_SHIELD, IC_BULB, IC_CLOUD, IC_STAR, IC_FRAME, IC_RUN, IC_WAVE, IC_FILM, IC_DOTS, IC_HEART, IC_RESET, IC_PAD, IC_BOLT, IC_MAP, IC_BARS, IC_PIN, IC_ARMOR, IC_PERSON, IC_TERM, IC_N };
static const char* const OPT_ICO[IC_N][24] = {
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        ".........######.........",
        "......############......",
        ".....####......####.....",
        "...####...####...####...",
        "..###....######....###..",
        ".###.....######.....###.",
        ".###.....######.....###.",
        "..###....######....###..",
        "...####...####...####...",
        ".....####......####.....",
        "......############......",
        ".........######.........",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // eye
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "........########........",
        ".......##########.......",
        ".......##......##.......",
        "..#######.......######..",
        "..######........######..",
        "..##................##..",
        "..##......####......##..",
        "..##.....######.....##..",
        "..##....###..###....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....###..###....##..",
        "..##.....######.....##..",
        "..##......####......##..",
        "..##................##..",
        "..####################..",
        "..####################..",
        "........................",
        "........................",
        "........................",
    },   // cam
    {
        "........................",
        "........................",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "......#....##....#......",
        "......##...##...##......",
        ".......##..##..###......",
        "........##.##.###.......",
        ".........#######........",
        "..........#####.........",
        "...........###..........",
        "........................",
        "........................",
        "........................",
        "........................",
        "...##################...",
        "....################....",
        "........................",
        "........................",
    },   // drop
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "..............##........",
        ".............####.......",
        "............######......",
        "...........###..###.....",
        "..........####...###....",
        ".........######..###....",
        "........###..######.....",
        ".......###....####......",
        "......###.....###.......",
        ".....###.....###........",
        "....###.....###.........",
        "...###.....###..........",
        "...##.....###...........",
        "...##....###............",
        "...##...###.............",
        "...#######..............",
        "...######...............",
        "........................",
        "........................",
        "........................",
    },   // pencil
    {
        "........................",
        "........................",
        ".........######.........",
        ".......##########.......",
        ".....####......####.....",
        "....###..........###....",
        "....##.....##.....##....",
        "...##......##......##...",
        "...##......##......##...",
        "..##.......##.......##..",
        "..##.......##.......##..",
        "..##.......##.......##..",
        "..##.......####.....##..",
        "..##.........###....##..",
        "..##..........##....##..",
        "...##..............###..",
        "...##..............##...",
        "....##............###...",
        "....###..........###....",
        ".....####......####.....",
        ".......###########......",
        ".........#######........",
        "........................",
        "........................",
    },   // clock
    {
        "........................",
        "........................",
        "..........#.............",
        "......########..........",
        ".....##########.........",
        "....###......###........",
        "...###...##...###.......",
        "...##....##....##.......",
        "...##....##....##.......",
        "...##.########..##......",
        "..###.########..##......",
        "...##....##....##.......",
        "...##....##....##.......",
        "...###...##...###.......",
        "....###......###........",
        ".....####..######.......",
        "......########.###......",
        ".........##.....###.....",
        ".................###....",
        "..................###...",
        "...................###..",
        "....................##..",
        "........................",
        "........................",
    },   // zoom
    {
        "........................",
        "........................",
        "...........##...........",
        "........########........",
        ".....######..######.....",
        "...#####........#####...",
        "...###.............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "....##............##....",
        "....###..........###....",
        ".....###........###.....",
        "......###......###......",
        ".......####..####.......",
        ".........######.........",
        "...........##...........",
        "........................",
        "........................",
    },   // shield
    {
        "........................",
        "........................",
        ".........######.........",
        ".......##########.......",
        "......####....####......",
        ".....###........###.....",
        ".....##..........##.....",
        "....###..........###....",
        "....##............##....",
        "....##............##....",
        "....##............##....",
        "....##............##....",
        "....###..........###....",
        ".....##..........##.....",
        ".....###........###.....",
        "......####....####......",
        ".......###....###.......",
        "........##....##........",
        "........########........",
        ".........######.........",
        "........................",
        ".........######.........",
        "..........####..........",
        "........................",
    },   // bulb
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        ".........######.........",
        "........#########.......",
        ".......##......##.......",
        "......###.......##......",
        "......##........##......",
        "......##........#####...",
        ".....###..........####..",
        "....###.............##..",
        "...###..............###.",
        "...##................##.",
        "...##...............###.",
        "...##...............##..",
        "....###...........####..",
        ".....################...",
        ".......############.....",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // cloud
    {
        "........................",
        "........................",
        "........................",
        "...........##...........",
        "...........##...........",
        "...........##...........",
        "..........####..........",
        "..........####..........",
        "..........####..........",
        "...########..########...",
        "....#######..#######....",
        ".....###........###.....",
        "......###......###......",
        ".......###....###.......",
        "........##....##........",
        ".......##..##..##.......",
        ".......##########.......",
        ".......####..####.......",
        "......####....####......",
        "......##........##......",
        "......#..........#......",
        "........................",
        "........................",
        "........................",
    },   // star
    {
        "........................",
        "........................",
        "..####################..",
        "..####################..",
        "..##................##..",
        "..##................##..",
        "..##................##..",
        "..##................##..",
        "..##....#########...##..",
        "..##...##########...##..",
        "..##...###.....##...##..",
        "..##...###.....##...##..",
        "..##...###.....##...##..",
        "..##...###.....##...##..",
        "..##...##########...##..",
        "..##....#########...##..",
        "..##....########....##..",
        "..##................##..",
        "..##................##..",
        "..##................##..",
        "..####################..",
        "..####################..",
        "........................",
        "........................",
    },   // frame
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "....##......##..........",
        "....###.....###.........",
        ".....###.....###........",
        "......###.....###.......",
        ".......###.....###......",
        "........###.....###.....",
        ".........###.....###....",
        "..........###.....###...",
        "..........###.....###...",
        ".........###.....###....",
        "........###.....###.....",
        ".......###.....###......",
        "......###.....###.......",
        ".....###.....###........",
        "....###.....###.........",
        "....##......##..........",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // run
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "....#####...............",
        "...########.............",
        "..###...####............",
        ".###......###........##.",
        ".##........###......###.",
        "............####...###..",
        ".............########...",
        "...............#####....",
        "........................",
        "....#####...............",
        "...########.............",
        "..###...####............",
        ".###......###........##.",
        ".##........###......###.",
        "............####...###..",
        ".............########...",
        "...............#####....",
        "........................",
        "........................",
        "........................",
    },   // wave
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "..##############....##..",
        "..##############...###..",
        "..##..........##.#####..",
        "..##..........#####.##..",
        "..##..........####..##..",
        "..##..........##....##..",
        "..##..........##....##..",
        "..##..........####..##..",
        "..##..........#####.##..",
        "..##..........##.#####..",
        "..##############...###..",
        "..##############....##..",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // film
    {
        "........................",
        "........................",
        "........................",
        "..............##........",
        ".....##......####.......",
        "....####.....####.......",
        "....####......##........",
        ".....##.................",
        "........................",
        "..................##....",
        "........##.......####...",
        ".......####......####...",
        ".......####.......##....",
        "........##..............",
        "........................",
        "........................",
        "....##.......##.........",
        "...####.....####........",
        "...####.....####...##...",
        "....##.......##....##...",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // dots
    {
        "........................",
        "........................",
        "........................",
        ".......#........#.......",
        ".....######..######.....",
        "....################....",
        "...###....####....###...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "....###..........###....",
        ".....###.........##.....",
        "......##........##......",
        ".......##......##.......",
        ".......###....###.......",
        "........###..###........",
        ".........######.........",
        "..........####..........",
        "...........##...........",
        "............#...........",
        "........................",
        "........................",
        "........................",
    },   // heart
    {
        "...............##.......",
        "...............##.......",
        "................##......",
        "........##########......",
        "......#############.....",
        ".....###....#######.....",
        "....###.....#######.....",
        "....##..................",
        "...##...................",
        "...##...................",
        "...##...................",
        "..###...............#...",
        "..###..............###..",
        "...##..............##...",
        "...##..............##...",
        "...##..............##...",
        "....##............##....",
        "....###..........###....",
        ".....###........###.....",
        "......############......",
        "........########........",
        "........................",
        "........................",
        "........................",
    },   // reset
    {
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "........................",
        "......############......",
        "....################....",
        "..#######........#####..",
        ".###...##...........###.",
        ".##....##.....###....##.",
        ".##..######...###....###",
        "###....##........###..##",
        ".##....##........###..##",
        ".##....##............##.",
        ".###................###.",
        "..####################..",
        "...##################...",
        "........................",
        "........................",
        "........................",
        "........................",
    },   // pad
    {
        "........................",
        "........................",
        "............##..........",
        "...........###..........",
        "...........###..........",
        "..........####..........",
        ".........#####..........",
        ".........####...........",
        "........##.##...........",
        ".......###.#########....",
        "......###..#########....",
        "......##.........##.....",
        ".....##.........###.....",
        "....#########..###......",
        "....#########..##.......",
        "...........##.##........",
        "...........#####........",
        "...........####.........",
        "..........####..........",
        "..........###...........",
        "..........###...........",
        "..........##............",
        "........................",
        "........................",
    },   // bolt
    {
        "........................",
        "........................",
        "........................",
        "........##..........##..",
        "......######......####..",
        "....##########..######..",
        "..####..##..######..##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##....##....##....##..",
        "..##..######..##..####..",
        "..######..##########....",
        "..####......######......",
        "..##..........##........",
        "........................",
        "........................",
        "........................",
    },   // map
    {
        "........................",
        "........................",
        "........................",
        ".................####...",
        ".................####...",
        ".................####...",
        ".................####...",
        ".................####...",
        "..........####...####...",
        "..........####...####...",
        "..........####...####...",
        "..........####...####...",
        "..........####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "...####...####...####...",
        "........................",
        "........................",
        "........................",
    },   // bars
    {
        "........................",
        "........................",
        ".........######.........",
        "........#########.......",
        "......####....####......",
        "......##........##......",
        ".....##...####...##.....",
        ".....##..######..##.....",
        ".....##..##..##...##....",
        "....###..##..##...##....",
        ".....##..##..##...##....",
        ".....##..######..##.....",
        ".....##...####...##.....",
        "......##........###.....",
        "......###......###......",
        ".......###....###.......",
        "........###..###........",
        ".........##..##.........",
        "..........####..........",
        "..........####..........",
        "...........##...........",
        "............#...........",
        "........................",
        "........................",
    },   // pin
    {
        "........................",
        "........................",
        "........................",
        "........................",
        ".......###....###.......",
        "......#####..#####......",
        ".....###..#####.###.....",
        "....###...####...###....",
        "...###............###...",
        "....#####......#####....",
        ".....#####....#####.....",
        "......#.##....##.##.....",
        "........##....##........",
        "........##....##........",
        "........##....##........",
        "........##....##........",
        "........##....##........",
        "........##....##........",
        "........##....##........",
        "........########........",
        "........########........",
        "........................",
        "........................",
        "........................",
    },   // armor
    {
        "........................",
        "........................",
        "........................",
        "..........####..........",
        ".........######.........",
        "........###...##........",
        "........##....##........",
        ".......###.....##.......",
        "........##....###.......",
        "........##....##........",
        ".........#######........",
        "..........####..........",
        "........................",
        "........................",
        "......############......",
        ".....##############.....",
        "....###..........###....",
        "....##............##....",
        "....##............##....",
        "....##............##....",
        "....##............##....",
        "....##............##....",
        "........................",
        "........................",
    },   // person
    {
        "........................",
        "........................",
        "........................",
        "..####################..",
        "..####################..",
        "..##................##..",
        "..##................##..",
        "..##................##..",
        "..##..##............##..",
        "..##..###...........##..",
        "..##...###..........##..",
        "..##....###.........##..",
        "..##....###.........##..",
        "..##...###..........##..",
        "..##..###...........##..",
        "..##..##....######..##..",
        "..##........######..##..",
        "..##................##..",
        "..##................##..",
        "..####################..",
        "..####################..",
        "........................",
        "........................",
        "........................",
    },   // term
};
static const Color OPT_SLASH = {0.95f, 0.35f, 0.35f, 1.f};
static int optIconFor(const OptRow& R, bool* slash) {
    *slash = false;
    switch (R.kind) {
    case 3: return IC_RESET;
    case 5: return IC_PAD;
    case 6: case 7: return IC_BOLT;
    }
    switch (R.idx) {
    case B_VIEW:    return IC_EYE;
    case B_FREECAM: return IC_CAM;
    case B_Q:       return IC_DROP;
    case B_EDIT:    return IC_EDIT;
    case B_CLOCK:   return IC_CLOCK;
    case B_ZOOM:    return IC_ZOOM;
    case B_OFFHAND: return IC_SHIELD;
    case B_LIGHT:   return IC_BULB;
    case B_NOCLOUD: *slash = true; return IC_CLOUD;
    case B_NOSTAR:  *slash = true; return IC_STAR;
    case B_CLEAR:   return IC_CLOUD;
    case B_OUTLINE: return IC_FRAME;
    case B_AUTOSPR: return IC_RUN;
    case B_NOBOB:   *slash = true; return IC_WAVE;
    case B_SMOOTH:  return IC_FILM;
    case B_NOPART:  *slash = true; return IC_DOTS;
    case B_NOHURT:  *slash = true; return IC_HEART;
    case B_MAP:     return IC_MAP;
    case B_FPS:     return IC_BARS;
    case B_POS:     return IC_PIN;
    case B_ARMOR:   return IC_ARMOR;
    case B_NAMES:   return IC_PERSON;
    case B_CMDS:    return IC_TERM;
    }
    return IC_TERM;
}
struct IcoRect { unsigned char x, y, w, h; };
static IcoRect g_icoRects[IC_N][110];
static unsigned char g_icoCount[IC_N];
static bool g_icoBuilt[IC_N];
static void icoBuild(int id) {
    IcoRect* R = g_icoRects[id];
    int n = 0;
    for (int j = 0; j < 24; j++) {
        const char* row = OPT_ICO[id][j];
        int i = 0;
        while (i < 24) {
            if (row[i] != '#') { i++; continue; }
            int k = i;
            while (k < 24 && row[k] == '#') k++;
            bool merged = false;
            for (int q = 0; q < n; q++)                          // same run in the row above: grow that rectangle
                if (R[q].x == i && R[q].w == k - i && R[q].y + R[q].h == j) { R[q].h++; merged = true; break; }
            if (!merged && n < 110) { R[n].x = (unsigned char)i; R[n].y = (unsigned char)j; R[n].w = (unsigned char)(k - i); R[n].h = 1; n++; }
            i = k;
        }
    }
    g_icoCount[id] = (unsigned char)n;
    g_icoBuilt[id] = true;
}
static void optDrawIcon(void* sr, int id, bool slash, int x, int y, const Color* c) {
    if (id < 0 || id >= IC_N) return;
    if (!g_icoBuilt[id]) icoBuild(id);
    const IcoRect* R = g_icoRects[id];
    for (int q = 0; q < g_icoCount[id]; q++)
        optFill(sr, x + R[q].x, y + R[q].y, x + R[q].x + R[q].w, y + R[q].y + R[q].h, c);
    if (slash)                                               // "off" slash, top-left to bottom-right
        for (int d = 2; d <= 20; d++) optFill(sr, x + d - 1, y + d - 1, x + d + 1, y + d + 1, &OPT_SLASH);
}

// ---------------- LegendPro settings screen (design 2): top tabs + two-per-row tiles ----------------
// Covers the game's own Options page completely. Tabs: Game / Video / Controls / LP (the old LegendPro tiles).
// Sliders are drawn as thin bars (drag the bar), switches are small pills (tap the tile).
static const Color S_BG    = {0.078f, 0.067f, 0.035f, 1.f};
static const Color S_CARD  = {0.133f, 0.114f, 0.063f, 1.f};
static const Color S_CARDB = {0.200f, 0.170f, 0.090f, 1.f};
static const Color S_ACC   = {0.949f, 0.722f, 0.294f, 1.f};
static const Color S_TRK   = {0.250f, 0.210f, 0.110f, 1.f};
static const Color S_OFFP  = {0.270f, 0.230f, 0.140f, 1.f};
static const Color S_TXT   = {0.960f, 0.940f, 0.880f, 1.f};
static const Color S_DIM   = {0.660f, 0.600f, 0.450f, 1.f};
static const Color S_KNOB  = {0.970f, 0.960f, 0.930f, 1.f};
static const Color S_TABOFF = {0.110f, 0.095f, 0.050f, 1.f};
static const Color S_TABSEL = {0.190f, 0.150f, 0.060f, 1.f};
static const Color S_KNOFF  = {0.680f, 0.670f, 0.640f, 1.f};
static const Color S_TABTXT = {0.100f, 0.070f, 0.020f, 1.f};

enum { SI_SOUND, SI_MUSIC, SI_DIFF, SI_PERSP, SI_MULTI, SI_LAN, SI_XBOX, SI_CELL, SI_ORIG,
       SI_BRIGHT, SI_RDIST, SI_FOV, SI_FANCY, SI_SKY, SI_BOB, SI_HIDE,
       SI_SENS, SI_INVY, SI_LEFTY, SI_SPLIT, SI_SWAP, SI_AJUMP, SI_TOUCH, SI_NAME, SI_TEX,
       SI_GUI, SI_BTN, SI_SIGNIN, SI_KEYB, SI_N };
static const int SI_HDR = 100;                                   // ids >= 100 are section headers
enum { SK_TOG, SK_SLD, SK_STP, SK_ACT, SK_HDR };
// fmt: 0 = percent, 1 = whole number, 2 = name list, 3 = percent of the game's own range, 4 = step number
struct SItem { int tab, kind, id; const char* label; float mn, mx; int steps; int fmt; int dyn; };
static const SItem S_ITEMS[] = {
    {0, SK_HDR, SI_HDR + 0, "ACCOUNT",          0.f, 0.f,   0, 0, 0},
    {0, SK_ACT, SI_SIGNIN, "Xbox Live",         0.f, 0.f,   0, 0, 0},
    {0, SK_HDR, SI_HDR + 1, "GAME",             0.f, 0.f,   0, 0, 0},
    {0, SK_SLD, SI_SOUND,  "Sound volume",      0.f, 1.f,   0, 0, 0},
    {0, SK_STP, SI_DIFF,   "Difficulty",        0.f, 3.f,   4, 2, 0},
    {0, SK_STP, SI_PERSP,  "Third person view", 0.f, 2.f,   3, 2, 0},
    {0, SK_ACT, SI_TEX,    "Texture packs",     0.f, 0.f,   0, 0, 0},
    {0, SK_HDR, SI_HDR + 2, "MULTIPLAYER",      0.f, 0.f,   0, 0, 0},
    {0, SK_TOG, SI_MULTI,  "Multiplayer game",  0.f, 1.f,   0, 0, 0},
    {0, SK_TOG, SI_LAN,    "Broadcast to LAN",  0.f, 1.f,   0, 0, 0},
    {0, SK_TOG, SI_XBOX,   "Broadcast to Xbox Live", 0.f, 1.f, 0, 0, 0},
    {0, SK_TOG, SI_CELL,   "Use cellular data", 0.f, 1.f,   0, 0, 0},
    {1, SK_HDR, SI_HDR + 3, "GRAPHICS",         0.f, 0.f,   0, 0, 0},
    {1, SK_SLD, SI_BRIGHT, "Brightness",        0.f, 1.f,   0, 0, 0},
    {1, SK_STP, SI_RDIST,  "Render distance",   2.f, 16.f, 15, 1, 0},
    {1, SK_STP, SI_GUI,    "GUI scale",         0.f, 2.f,   3, 4, 0},
    {1, SK_SLD, SI_FOV,    "Field of view",     30.f, 110.f, 0, 1, 0},
    {1, SK_TOG, SI_FANCY,  "Fancy graphics",    0.f, 1.f,   0, 0, 0},
    {1, SK_TOG, SI_SKY,    "Beautiful skies",   0.f, 1.f,   0, 0, 0},
    {1, SK_TOG, SI_BOB,    "View bobbing",      0.f, 1.f,   0, 0, 0},
    {1, SK_HDR, SI_HDR + 4, "EXPERIMENTAL",     0.f, 0.f,   0, 0, 0},
    {1, SK_TOG, SI_HIDE,   "Hide GUI",          0.f, 1.f,   0, 0, 0},
    {2, SK_HDR, SI_HDR + 5, "CONTROLS",         0.f, 0.f,   0, 0, 0},
    {2, SK_SLD, SI_SENS,   "Sensitivity",       0.f, 1.f,   0, 0, 0},
    {2, SK_SLD, SI_BTN,    "Button size",       0.f, 1.f,   0, 3, 1},
    {2, SK_TOG, SI_INVY,   "Invert Y-axis",     0.f, 1.f,   0, 0, 0},
    {2, SK_TOG, SI_LEFTY,  "Lefty",             0.f, 1.f,   0, 0, 0},
    {2, SK_TOG, SI_SPLIT,  "Split controls",    0.f, 1.f,   0, 0, 0},
    {2, SK_TOG, SI_SWAP,   "Swap jump and sneak", 0.f, 1.f, 0, 0, 0},
    {2, SK_TOG, SI_AJUMP,  "Auto jump",         0.f, 1.f,   0, 0, 0},
    {2, SK_ACT, SI_KEYB,   "Keyboard layout",   0.f, 0.f,   0, 0, 0},
    {2, SK_ACT, SI_TOUCH,  "Touch controls",    0.f, 0.f,   0, 0, 0},
};
static const int S_ITEM_N = (int)(sizeof(S_ITEMS) / sizeof(S_ITEMS[0]));
static const char* S_DIFF_NAME[4] = {"Peaceful", "Easy", "Normal", "Hard"};
static const char* S_PERSP_NAME[3] = {"First", "Back", "Front"};
static const char* S_TABNAME[5] = {"Game", "Video", "Controls", "LP", "Profile"};
static const int S_SBORDER[5] = {4, 0, 1, 2, 3};                 // sidebar order (tab ids)
static const int S_SBX0 = 6, S_SBX1 = 64, S_SBY0 = 33, S_SBH = 22, S_SBGAP = 4;   // sidebar tabs
static const int ST_CX0 = 74;                                    // left edge of the cards (right of the sidebar)
static const int ST_VIS0 = 43;
#define ST_VIS1 ((int)g_optBot)                // visible window of the cards
static const int ST_GAP = 5, ST_TOP = 45;                        // gap between cards, first card row
static const int ST_H_SLD = 34, ST_H_TOG = 26, ST_H_HDR = 12;    // card heights
static const int ST_BX_OFF = 66;                                 // slider bar starts this far from the card's left edge
static const Color S_BTN = {0.400f, 0.280f, 0.060f, 1.f};         // button body (white text stays readable on it)
static const Color S_KEYF = {0.340f, 0.290f, 0.150f, 1.f};        // keyboard key frame
static const Color S_KEYB = {0.190f, 0.160f, 0.090f, 1.f};        // keyboard key body
static const Color S_DELF = {0.850f, 0.280f, 0.220f, 1.f};        // Delete key frame (red)
static const Color S_DELB = {0.450f, 0.100f, 0.080f, 1.f};        // Delete key body
static int g_setScroll = 0;
static float g_rngMn[32], g_rngMx[32];                           // last known range of the game-defined sliders

// own on-screen keyboard (player name) and tap helper for the game's own screens
static volatile bool g_kbOpen = false, g_kbSave = false;
static volatile int g_pickReq = 0;                               // gallery picker requested (touch thread -> game thread)
static char g_kbBuf[24] = "";
static int g_kbLen = 0;
static bool g_kbShift = false;
static volatile int g_synKind = 0;                               // 1 texture packs, 2 Xbox sign in, 3 keyboard layout
static int g_synStage = 0, g_synTimer = 0;
static volatile int g_scrRealW = 0;                              // width of the game's own Options screen in GUI units (Screen+0xC)
static void synthRun();
static void avPick();
static int g_guiVals[8];
static int g_guiN = 0;
static int vecInts(void* vec, int* out) {                          // old libstdc++ vector<int>: begin, end, capacity
    if (!vec) return 0;
    int** v = (int**)vec;
    int* b = v[0]; int* e = v[1];
    if (!b || !e || e <= b) return 0;
    long n = e - b;
    if (n < 2 || n > 8) return 0;
    for (long i = 0; i < n; i++) out[i] = b[i];
    return (int)n;
}
static void guiRefresh(void* o) {                                  // which value list the game uses for the GUI scale step slider
    int a[8], b[8];
    int na = vecInts(g_vecPocket, a), nb = vecInts(g_vecNormal, b);
    int cur = opt_getGuiScale ? opt_getGuiScale(o) : 0;
    bool inA = false, inB = false;
    for (int i = 0; i < na; i++) if (a[i] == cur) inA = true;
    for (int i = 0; i < nb; i++) if (b[i] == cur) inB = true;
    const int* src = a; int n = na;
    if (nb > na || (!inA && inB)) { src = b; n = nb; }               // the longer list (or the one that holds the current value)
    if (inA && inB) { src = na >= nb ? a : b; n = na >= nb ? na : nb; }
    int v[8];
    for (int i = 0; i < n; i++) v[i] = src[i];
    if (n == 2) { v[2] = v[1] + (v[1] - v[0]); n = 3; }               // the game lists two steps: add the third one
    g_guiN = n >= 2 ? n : 0;
    for (int i = 0; i < g_guiN; i++) g_guiVals[i] = v[i];
}
static int g_clickPend = 0;                                      // button clicks waiting for the game thread
static inline void clickSnd() { __atomic_fetch_add(&g_clickPend, 1, __ATOMIC_ACQ_REL); }

static bool setAvail(int id) {
    if (id >= SI_HDR) return true;
    switch (id) {
    case SI_SOUND:  return opt_getSound && opt_setSound;
    case SI_MUSIC:  return opt_getMusic && opt_setMusic;
    case SI_DIFF:   return opt_getDiff && opt_setDiff;
    case SI_PERSP:  return opt_getPersp && opt_setPersp;
    case SI_MULTI:  return opt_getMulti && opt_setMulti;
    case SI_LAN:    return opt_getLan && opt_setLan;
    case SI_XBOX:   return opt_getXbox && opt_setXbox;
    case SI_CELL:   return opt_getCell && opt_setCell;
    case SI_BRIGHT: return opt_getGamma && opt_setGamma;
    case SI_RDIST:  return opt_getViewDist && opt_setViewDist;
    case SI_FOV:    return opt_getFov && opt_setFov;
    case SI_FANCY:  return opt_getFancyGfx && opt_setFancyGfx;
    case SI_SKY:    return opt_getFancySky && opt_setFancySky;
    case SI_BOB:    return opt_getBob && opt_setBob;
    case SI_HIDE:   return opt_getHideGui && opt_setHideGui;
    case SI_SENS:   return opt_getSens && opt_setSens;
    case SI_INVY:   return opt_getInvY && opt_setInvY;
    case SI_LEFTY:  return opt_getLefty && opt_setLefty;
    case SI_SPLIT:  return opt_getSplit && opt_setSplit;
    case SI_SWAP:   return opt_getSwap && opt_setSwap;
    case SI_AJUMP:  return opt_getAJump && opt_setAJump;
    case SI_GUI:    return opt_getGuiScale && (opt_setGuiScale || (opt_setI && g_objGui));
    case SI_BTN:    return g_objDpad && opt_progMin && opt_progMax && opt_progVal && opt_setF;
    case SI_NAME:   return opt_getUsername != nullptr;
    case SI_TEX:
    case SI_SIGNIN:
    case SI_KEYB:
    case SI_ORIG:
    case SI_TOUCH:  return true;
    }
    return false;
}
// range of a slider: fixed, or asked from the game (cached for the touch thread)
static void setRange(const SItem& it, void* o, float* mn, float* mx) {
    if (it.id == SI_GUI) {
        if (o) guiRefresh(o);
        *mn = 0.f; *mx = (float)((g_guiN >= 2 ? g_guiN : 3) - 1);
        return;
    }
    if (!it.dyn) { *mn = it.mn; *mx = it.mx; return; }
    if (o) {
        void* ob = g_objDpad;
        float a = opt_progMin(o, ob), b = opt_progMax(o, ob);
        if (b > a && b - a < 100000.f) { g_rngMn[it.id] = a; g_rngMx[it.id] = b; }
    }
    *mn = g_rngMn[it.id]; *mx = g_rngMx[it.id];
    if (!(*mx > *mn)) { *mn = 0.f; *mx = 1.f; }
}
static int setSteps(const SItem& it, float mn, float mx) {
    if (it.kind != SK_STP) return 0;
    if (it.id == SI_GUI) return g_guiN >= 2 ? g_guiN : 3;
    if (!it.dyn) return it.steps;
    float d = mx - mn;
    return (d >= 1.f && d <= 6.01f) ? (int)(d + 1.5f) : 0;
}
// read a game option (game thread). switches give 0 / 1
static float setGet(int id, void* o) {
    switch (id) {
    case SI_SOUND:  return opt_getSound(o);
    case SI_MUSIC:  return opt_getMusic(o);
    case SI_DIFF:   return (float)opt_getDiff(o);
    case SI_PERSP:  return (float)opt_getPersp(o);
    case SI_MULTI:  return opt_getMulti(o) ? 1.f : 0.f;
    case SI_LAN:    return opt_getLan(o) ? 1.f : 0.f;
    case SI_XBOX:   return opt_getXbox(o) ? 1.f : 0.f;
    case SI_CELL:   return opt_getCell(o) ? 1.f : 0.f;
    case SI_BRIGHT: return opt_getGamma(o);
    case SI_RDIST:  return (float)opt_getViewDist(o);
    case SI_FOV:    return opt_getFov(o);
    case SI_FANCY:  return opt_getFancyGfx(o) ? 1.f : 0.f;
    case SI_SKY:    return opt_getFancySky(o) ? 1.f : 0.f;
    case SI_BOB:    return opt_getBob(o) ? 1.f : 0.f;
    case SI_HIDE:   return opt_getHideGui(o) ? 1.f : 0.f;
    case SI_SENS:   return opt_getSens(o);
    case SI_INVY:   return opt_getInvY(o) ? 1.f : 0.f;
    case SI_LEFTY:  return opt_getLefty(o) ? 1.f : 0.f;
    case SI_SPLIT:  return opt_getSplit(o) ? 1.f : 0.f;
    case SI_SWAP:   return opt_getSwap(o) ? 1.f : 0.f;
    case SI_AJUMP:  return opt_getAJump(o) ? 1.f : 0.f;
    case SI_GUI: {
        int cur = opt_getGuiScale(o);
        for (int i = 0; i < g_guiN; i++) if (g_guiVals[i] == cur) return (float)i;
        return -1.f;
    }
    case SI_BTN:    return opt_progVal(o, g_objDpad);
    }
    return 0.f;
}
// write a game option (game thread)
static void setPut(int id, void* o, float v) {
    bool b = v > 0.5f;
    switch (id) {
    case SI_SOUND:  opt_setSound(o, v); break;
    case SI_MUSIC:  opt_setMusic(o, v); break;
    case SI_DIFF:   opt_setDiff(o, (int)(v + 0.5f)); break;
    case SI_PERSP:  opt_setPersp(o, (int)(v + 0.5f)); break;
    case SI_MULTI:  opt_setMulti(o, b); break;
    case SI_LAN:    opt_setLan(o, b); break;
    case SI_XBOX:   opt_setXbox(o, b); break;
    case SI_CELL:   opt_setCell(o, b); break;
    case SI_BRIGHT: opt_setGamma(o, v); g_origGamma = -1.f; g_on[B_LIGHT] = false; break;   // own brightness replaces Full Bright
    case SI_RDIST:  opt_setViewDist(o, (int)(v + 0.5f)); break;
    case SI_FOV:    opt_setFov(o, v); break;
    case SI_FANCY:  opt_setFancyGfx(o, b); break;
    case SI_SKY:    opt_setFancySky(o, b); break;
    case SI_BOB:    opt_setBob(o, b); break;
    case SI_HIDE:   opt_setHideGui(o, b); break;
    case SI_SENS:   opt_setSens(o, v); break;
    case SI_INVY:   opt_setInvY(o, b); break;
    case SI_LEFTY:  opt_setLefty(o, b); break;
    case SI_SPLIT:  opt_setSplit(o, b); break;
    case SI_SWAP:   opt_setSwap(o, b); break;
    case SI_AJUMP:  opt_setAJump(o, b); break;
    case SI_GUI: {
        guiRefresh(o);
        int idx = (int)(v + 0.5f);
        if (idx < 0) idx = 0;
        if (g_guiN >= 2 && opt_setI && g_objGui) { if (idx >= g_guiN) idx = g_guiN - 1; opt_setI(o, g_objGui, g_guiVals[idx]); }
        else if (opt_setGuiScale) opt_setGuiScale(o, idx);
        break;
    }
    case SI_BTN:    opt_setF(o, g_objDpad, v); break;
    }
}
// game thread: the game's own button click sound
static void clickRun(void* client) {
    int n = __atomic_exchange_n(&g_clickPend, 0, __ATOMIC_ACQ_REL);
    if (!n || !client_getSoundEngine || !sound_playUI) return;
    void* se = client_getSoundEngine(client);
    if (!se) return;
    static const void* nm = nullptr;
    if (!nm) nm = makeStr("random.click");
    if (nm) sound_playUI(se, nm, 1.0f, 1.0f);
}
// game thread: apply what the touch thread asked for
static void setApply(void* client) {
    clickRun(client);
    if (g_pickReq) { g_pickReq = 0; avPick(); }
    if (g_profSave) { g_profSave = false; cfgSave(); }
    if (g_kbSave) {                                           // new player name from our keyboard
        g_kbSave = false;
        void* ko = client_getOptions(client);
        if (ko && opt_setUsername && g_kbLen > 0) {
            char tmp[24];
            memcpy(tmp, g_kbBuf, (size_t)g_kbLen);
            tmp[g_kbLen] = 0;
            const void* str = makeStr(tmp);                   // permanent, never freed
            if (str) {
                opt_setUsername(ko, str);
                g_nameHolder = *(const char* const*)str;
                g_setDirty = true;
            }
        }
    }
    unsigned t = __atomic_exchange_n(&g_setTogPend, 0u, __ATOMIC_ACQ_REL);
    unsigned p = __atomic_exchange_n(&g_setPend, 0u, __ATOMIC_ACQ_REL);
    void* o = (t || p || g_vdOnRelease) ? client_getOptions(client) : nullptr;
    if (!o) return;
    for (int id = 0; id < SI_N; id++) {
        if (!setAvail(id)) continue;
        if (t & (1u << id)) setPut(id, o, setGet(id, o) > 0.5f ? 0.f : 1.f);
        if (p & (1u << id)) setPut(id, o, g_setReq[id]);
    }
    if (t || p) g_setDirty = true;
    if (g_vdOnRelease) { g_vdOnRelease = 0; if (opt_getViewDist) g_vdPending = opt_getViewDist(o); }
}

struct STile { int item, x0, y0, x1, y1; };                      // y without scroll
// cards of one tab, one per row. Pure function of the screen width, so both threads can call it.
static int setBuild(int tab, STile* out, int* scrollMax) {
    int n = 0, y = ST_TOP;
    for (int i = 0; i < S_ITEM_N && n < 24; i++) {
        if (S_ITEMS[i].tab != tab || !setAvail(S_ITEMS[i].id)) continue;
        STile& t = out[n++];
        int h = ST_H_TOG;
        if (S_ITEMS[i].kind == SK_HDR) h = ST_H_HDR;
        else if (S_ITEMS[i].kind == SK_SLD || S_ITEMS[i].kind == SK_STP || S_ITEMS[i].id == SI_NAME) h = ST_H_SLD;
        t.item = i; t.x0 = ST_CX0; t.x1 = (int)g_optW - 10; t.y0 = y; t.y1 = y + h;
        y += h + ST_GAP;
    }
    int m = y - ST_VIS1;
    *scrollMax = m > 0 ? m : 0;
    return n;
}
static void sFill(void* sr, int x0, int y0, int x1, int y1, const Color* c) {
    if (y0 < ST_VIS0) y0 = ST_VIS0;
    if (y1 > ST_VIS1) y1 = ST_VIS1;
    if (y1 <= y0 || x1 <= x0) return;
    sr_fill(sr, x0, y0, x1, y1, c);
}
static void fx(void* sr, int x0, int y0, int x1, int y1, const Color* c, bool clip) {
    if (clip) sFill(sr, x0, y0, x1, y1, c);
    else if (x1 > x0 && y1 > y0) sr_fill(sr, x0, y0, x1, y1, c);
}
// rounded card (corner radius 3)
static void rFill(void* sr, int x0, int y0, int x1, int y1, const Color* c, bool clip) {
    fx(sr, x0, y0 + 3, x1, y1 - 3, c, clip);
    fx(sr, x0 + 1, y0 + 1, x1 - 1, y0 + 3, c, clip);
    fx(sr, x0 + 1, y1 - 3, x1 - 1, y1 - 1, c, clip);
    fx(sr, x0 + 3, y0, x1 - 3, y0 + 1, c, clip);
    fx(sr, x0 + 3, y1 - 1, x1 - 3, y1, c, clip);
}
// button: gold frame, dark body. The text on it is white, because the game's font draws a dark shadow under dark letters
static void btnFill(void* sr, int x0, int y0, int x1, int y1, bool clip) {
    rFill(sr, x0, y0, x1, y1, &S_ACC, clip);
    rFill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, &S_BTN, clip);
}
// pill (height 16) and round knob (radius r) built from a few rectangles
static void pillFill(void* sr, int x0, int y0, int x1, const Color* c) {
    int y1 = y0 + 16;
    sFill(sr, x0 + 4, y0, x1 - 4, y0 + 1, c);
    sFill(sr, x0 + 2, y0 + 1, x1 - 2, y0 + 2, c);
    sFill(sr, x0 + 1, y0 + 2, x1 - 1, y0 + 4, c);
    sFill(sr, x0, y0 + 4, x1, y1 - 4, c);
    sFill(sr, x0 + 1, y1 - 4, x1 - 1, y1 - 2, c);
    sFill(sr, x0 + 2, y1 - 2, x1 - 2, y1 - 1, c);
    sFill(sr, x0 + 4, y1 - 1, x1 - 4, y1, c);
}
static void knobFill(void* sr, int cx, int cy, int r, const Color* c) {
    sFill(sr, cx - (r - 3), cy - r, cx + (r - 3), cy + r, c);
    sFill(sr, cx - (r - 1), cy - (r - 1), cx + (r - 1), cy + (r - 1), c);
    sFill(sr, cx - r, cy - (r - 3), cx + r, cy + (r - 3), c);
}
static void setValueText(const SItem& it, float v, float mn, float mx, char* buf, size_t n) {
    if (it.fmt == 0) snprintf(buf, n, "%d%%", (int)(v * 100.f + 0.5f));
    else if (it.fmt == 1) snprintf(buf, n, "%d", (int)(v + 0.5f));
    else if (it.fmt == 3) snprintf(buf, n, "%d%%", (int)((v - mn) / (mx - mn) * 100.f + 0.5f));
    else if (it.fmt == 4) { if (v < -0.5f) snprintf(buf, n, "Auto"); else snprintf(buf, n, "%d", (int)(v - mn + 1.5f)); }
    else {
        int k = (int)(v + 0.5f);
        if (it.id == SI_DIFF) snprintf(buf, n, "%s", S_DIFF_NAME[k < 0 ? 0 : (k > 3 ? 3 : k)]);
        else snprintf(buf, n, "%s", S_PERSP_NAME[k < 0 ? 0 : (k > 2 ? 2 : k)]);
    }
}
static char g_nameBuf[40] = "";
static int g_nameFrame = -1000;
static void refreshNameBuf(void* o) {                           // the saved player name, re-read twice a second
    if (g_frame - g_nameFrame < 30 || !o || !opt_getUsername) return;
    g_nameFrame = g_frame;
    const char* tmp = nullptr;
    ((void* (*)(const char**, void*))opt_getUsername)(&tmp, o);   // sret call, same as getOwnName()
    g_nameBuf[0] = 0;
    if (tmp && (uintptr_t)tmp > 0x10000) {
        int len = *(const int*)(tmp - 12);
        if (len > 0 && len < 36) { memcpy(g_nameBuf, tmp, (size_t)len); g_nameBuf[len] = 0; }
    }
}
static const char* setHint(int) { return nullptr; }   // no small grey notes on the cards
static void drawSettings(void* sr, void* font, void* o) {
    refreshNameBuf(o);
    STile tl[24];
    int smax = 0;
    int n = setBuild(g_setTab, tl, &smax);
    if (g_setScroll > smax) g_setScroll = smax;
    if (g_setScroll < 0) g_setScroll = 0;
    for (int k = 0; k < n; k++) {
        const SItem& it = S_ITEMS[tl[k].item];
        int x0 = tl[k].x0, x1 = tl[k].x1, y0 = tl[k].y0 - g_setScroll, y1 = tl[k].y1 - g_setScroll;
        if (y1 <= ST_VIS0 || y0 >= ST_VIS1) continue;
        int sl = SL_SET + k * 2;
        if (it.kind == SK_HDR) {                                  // section title: accent bar + text
            sFill(sr, x0 + 2, y0 + 1, x0 + 5, y0 + 11, &S_ACC);
            if (y0 + 1 >= ST_VIS0 && y0 + 10 <= ST_VIS1) text(sl, sr, font, it.label, x0 + 10, y0 + 1, &S_ACC);
            continue;
        }
        rFill(sr, x0, y0, x1, y1, &S_CARD, true);
        float mn = 0.f, mx = 1.f;
        float v = 0.f;
        if (it.kind == SK_SLD || it.kind == SK_STP) { setRange(it, o, &mn, &mx); v = setGet(it.id, o); }
        else if (it.kind == SK_TOG) v = setGet(it.id, o);
        if (it.kind == SK_TOG || it.kind == SK_ACT) {
            bool nm = it.id == SI_NAME;
            int ty = nm ? y0 + 5 : y0 + 9;
            if (ty >= ST_VIS0 && ty + 9 <= ST_VIS1) text(sl, sr, font, it.label, x0 + 9, ty, &S_TXT);
            if (it.kind == SK_ACT) {                          // clear button: gold frame, white text
                const char* bt = nm ? "EDIT" : it.id == SI_TEX ? "MANAGE" : it.id == SI_SIGNIN ? "SIGN IN" : it.id == SI_KEYB ? "CUSTOMIZE" : "OPEN";
                int bw = (int)strlen(bt) * 51 / 10 + 26;
                int bx1 = x1 - 8, bx0 = bx1 - bw, by = nm ? y0 + 8 : y0 + 4;
                btnFill(sr, bx0, by, bx1, by + 18, true);
                if (by + 5 >= ST_VIS0 && by + 14 <= ST_VIS1) text(SL_SET + 60 + k, sr, font, bt, bx0 + 13, by + 5, &S_TXT);
                if (nm && y0 + 19 >= ST_VIS0 && y0 + 28 <= ST_VIS1) text(sl + 1, sr, font, g_nameBuf, x0 + 9, y0 + 19, &S_ACC);
            } else {
                bool on = v > 0.5f;
                int px1 = x1 - 10, px0 = px1 - 32, py0 = y0 + 5;
                pillFill(sr, px0, py0, px1, on ? &S_ACC : &S_OFFP);
                knobFill(sr, on ? px1 - 8 : px0 + 8, py0 + 8, 6, on ? &S_KNOB : &S_KNOFF);
            }
        } else {
            char vb[24];
            setValueText(it, v, mn, mx, vb, sizeof vb);
            int ty = y0 + 5, vy = y0 + 19;
            if (ty >= ST_VIS0 && ty + 9 <= ST_VIS1) text(sl, sr, font, it.label, x0 + 9, ty, &S_TXT);
            if (vy >= ST_VIS0 && vy + 9 <= ST_VIS1) text(sl + 1, sr, font, vb, x0 + 9, vy, &S_ACC);
            const char* hint = setHint(it.id);
            if (hint && ty >= ST_VIS0 && ty + 9 <= ST_VIS1) text(SL_SET + 170 + k, sr, font, hint, x1 - 10 - (int)strlen(hint) * 51 / 10, ty, &S_DIM);
            int bx0 = x0 + ST_BX_OFF, bx1 = x1 - 10;
            float fr = mx > mn ? (v - mn) / (mx - mn) : 0.f;
            if (fr < 0.f) fr = 0.f;
            if (fr > 1.f) fr = 1.f;
            int fxp = bx0 + (int)(fr * (float)(bx1 - bx0));
            int by = y0 + 21;
            sFill(sr, bx0, by, bx1, by + 4, &S_TRK);
            sFill(sr, bx0, by, fxp, by + 4, &S_ACC);
            int st = setSteps(it, mn, mx);
            if (st > 1 && st <= 6)
                for (int q = 0; q < st; q++) {
                    int qx = bx0 + (bx1 - bx0) * q / (st - 1);
                    sFill(sr, qx, by - 3, qx + 1, by + 7, &S_DIM);
                }
            if (it.id == SI_FOV) {                                // mark the normal value (70)
                int qx = bx0 + (bx1 - bx0) * 40 / 80;
                sFill(sr, qx, by - 3, qx + 1, by + 7, &S_DIM);
            }
            knobFill(sr, fxp, by + 2, 5, &S_KNOB);
        }
    }
    if (smax > 0) {                                           // scroll bar on the right edge
        int tr = ST_VIS1 - ST_VIS0;
        int th = tr * tr / (tr + smax);
        if (th < 12) th = 12;
        int ty = ST_VIS0 + (tr - th) * g_setScroll / smax;
        int bx = (int)g_optW - 4;
        sr_fill(sr, bx, ST_VIS0, bx + 2, ST_VIS1, &S_CARD);
        sr_fill(sr, bx, ty, bx + 2, ty + th, &S_ACC);
    }
}
// slider drag: value from the finger position (touch thread; only records the wish)
static void setSliderTo(int item, float gx) {
    STile tl[24];
    int smax = 0, n = setBuild(S_ITEMS[item].tab, tl, &smax);
    const SItem& it = S_ITEMS[item];
    for (int k = 0; k < n; k++) {
        if (tl[k].item != item) continue;
        float mn, mx;
        setRange(it, nullptr, &mn, &mx);
        float bx0 = (float)(tl[k].x0 + ST_BX_OFF), bx1 = (float)(tl[k].x1 - 10);
        float fr = (gx - bx0) / (bx1 - bx0);
        if (fr < 0.f) fr = 0.f;
        if (fr > 1.f) fr = 1.f;
        float v = mn + fr * (mx - mn);
        int st = setSteps(it, mn, mx);
        if (st > 1) {
            int q = (int)(fr * (float)(st - 1) + 0.5f);
            v = mn + (float)q * (mx - mn) / (float)(st - 1);
        }
        g_setReq[it.id] = v;
        __atomic_fetch_or(&g_setPend, 1u << it.id, __ATOMIC_ACQ_REL);
        return;
    }
}
// tap on a switch / action tile (touch thread, on release)
static void setTap(int item) {
    const SItem& it = S_ITEMS[item];
    clickSnd();
    if (it.kind == SK_TOG) __atomic_fetch_or(&g_setTogPend, 1u << it.id, __ATOMIC_ACQ_REL);
    else if (it.id == SI_NAME) {                                 // our own keyboard
        int l = (int)strlen(g_nameBuf);
        if (l > 16) l = 16;
        memcpy(g_kbBuf, g_nameBuf, (size_t)l); g_kbBuf[l] = 0; g_kbLen = l; g_kbShift = false;
        g_kbOpen = true;
    }
    else if (it.id == SI_TEX) { g_synKind = 1; g_synStage = 0; g_synTimer = 0; }
    else if (it.id == SI_SIGNIN) { g_synKind = 2; g_synStage = 0; g_synTimer = 0; }
    else if (it.id == SI_KEYB) { g_synKind = 3; g_synStage = 0; g_synTimer = 0; }
    else if (it.id == SI_TOUCH) { g_ctrlSel = g_ctrlMode; g_ctrlPage = true; }
}
// ---- on-screen keyboard for the player name ----
static const char* KB_ROWS[4] = {"1234567890", "qwertyuiop", "asdfghjkl<", "zxcvbnm_#$"};   // < delete, # BIG letters, $ small letters
static const int KB_MAXLEN = 16;
static int kbRowH() {
    int h = (OPT_CY1 - 68 - 4 * 3) / 5;
    return h > 22 ? 22 : (h < 14 ? 14 : h);
}
static void kbKeyRect(int r, int c, int* x0, int* y0, int* x1, int* y1) {
    int gap = 3, kw = ((int)g_optW - 24 - 9 * gap) / 10;
    *x0 = 12 + c * (kw + gap); *x1 = *x0 + kw; *y0 = 68 + r * (kbRowH() + 3); *y1 = *y0 + kbRowH();
}
static void kbBottomRect(int i, int* x0, int* y0, int* x1, int* y1) {   // 0 cancel, 1 space, 2 save
    int W = (int)g_optW;
    if (i == 0) { *x0 = 12; *x1 = 12 + 90; }
    else if (i == 2) { *x0 = W - 12 - 90; *x1 = W - 12; }
    else { *x0 = 12 + 93; *x1 = W - 12 - 93; }
    *y0 = 68 + 4 * (kbRowH() + 3); *y1 = *y0 + kbRowH();
}
static void kbAdd(char c) {
    if (g_kbLen >= KB_MAXLEN) return;
    g_kbBuf[g_kbLen++] = c; g_kbBuf[g_kbLen] = 0;
}
static void kbPress(float gx, float gy) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) {
            int x0, y0, x1, y1;
            kbKeyRect(r, c, &x0, &y0, &x1, &y1);
            if (gx < x0 || gx >= x1 || gy < y0 || gy >= y1) continue;
            char ch = KB_ROWS[r][c];
            clickSnd();
            if (ch == '<') { if (g_kbLen > 0) g_kbBuf[--g_kbLen] = 0; }
            else if (ch == '#') g_kbShift = true;
            else if (ch == '$') g_kbShift = false;
            else {
                if (g_kbShift && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
                kbAdd(ch);
            }
            return;
        }
    for (int i = 0; i < 3; i++) {
        int x0, y0, x1, y1;
        kbBottomRect(i, &x0, &y0, &x1, &y1);
        if (gx < x0 || gx >= x1 || gy < y0 || gy >= y1) continue;
        clickSnd();
        if (i == 0) g_kbOpen = false;
        else if (i == 1) { if (g_kbLen > 0) kbAdd(' '); }
        else { if (g_kbLen > 0) g_kbSave = true; g_kbOpen = false; }
        return;
    }
}
static void kbDraw(void* sr, void* font) {
    int W = (int)g_optW;
    text(SL_SET + 150, sr, font, "Player name", 12, OPT_CY0 + 6, &S_ACC);
    rFill(sr, 12, 42, W - 12, 62, &S_CARD, false);
    char fb[40];
    snprintf(fb, sizeof fb, "%s%s", g_kbBuf, ((g_frame / 20) & 1) ? "_" : " ");
    text(SL_SET + 151, sr, font, fb, 20, 47, &S_TXT);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 10; c++) {
            int x0, y0, x1, y1;
            kbKeyRect(r, c, &x0, &y0, &x1, &y1);
            char ch = KB_ROWS[r][c];
            bool del = ch == '<';
            bool mode = ch == '#' || ch == '$';
            bool lit = (ch == '#' && g_kbShift) || (ch == '$' && !g_kbShift);   // the mode that is on now
            rFill(sr, x0, y0, x1, y1, del ? &S_DELF : (lit ? &S_ACC : &S_KEYF), false);
            rFill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, del ? &S_DELB : (lit ? &S_BTN : &S_KEYB), false);
            (void)mode;
            char lb[8];
            if (del) snprintf(lb, sizeof lb, "Delete");
            else if (ch == '#') snprintf(lb, sizeof lb, "ABC");
            else if (ch == '$') snprintf(lb, sizeof lb, "abc");
            else { char cc = ch; if (g_kbShift && cc >= 'a' && cc <= 'z') cc = (char)(cc - 32); snprintf(lb, sizeof lb, "%c", cc); }
            int tw = (int)strlen(lb) * 51 / 10;
            text(SL_SET + 100 + r * 10 + c, sr, font, lb, x0 + (x1 - x0 - tw) / 2, y0 + (y1 - y0 - 9) / 2, &S_TXT);
        }
    static const char* BL[3] = {"Cancel", "Space", "Save"};
    for (int i = 0; i < 3; i++) {
        int x0, y0, x1, y1;
        kbBottomRect(i, &x0, &y0, &x1, &y1);
        if (i == 2) btnFill(sr, x0, y0, x1, y1, false);
        else { rFill(sr, x0, y0, x1, y1, &S_KEYF, false); rFill(sr, x0 + 1, y0 + 1, x1 - 1, y1 - 1, &S_KEYB, false); }
        int tw = (int)strlen(BL[i]) * 51 / 10;
        text(SL_SET + 140 + i, sr, font, BL[i], x0 + (x1 - x0 - tw) / 2, y0 + (y1 - y0 - 9) / 2, &S_TXT);
    }
}
// small button to come back from the game's own settings
static const int S_BACKX0 = 4, S_BACKY0 = 5, S_BACKW = 78, S_BACKH = 16;
static bool setBackRect(int* x0, int* y0, int* x1, int* y1) {
    *x0 = (int)g_optW - S_BACKX0 - S_BACKW; *x1 = *x0 + S_BACKW; *y0 = S_BACKY0; *y1 = S_BACKY0 + S_BACKH;
    return true;
}


static const unsigned char PF_FONT[37][7] = {
 {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},{0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},
 {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},{0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
 {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},{0x07,0x02,0x02,0x02,0x02,0x12,0x0C},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
 {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},{0x11,0x19,0x15,0x13,0x11,0x11,0x11},{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
 {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
 {0x11,0x11,0x11,0x11,0x11,0x11,0x0E},{0x11,0x11,0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x11,0x15,0x15,0x15,0x0A},{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
 {0x11,0x11,0x11,0x0A,0x04,0x04,0x04},{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
 {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
 {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
 {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},{0x0E,0x11,0x01,0x02,0x04,0x00,0x04}};

// ---------------- Profile tab: round picture (first letter of the name) in a colour of your choice ----------------
static const Color PF_COL[8] = {
    {0.949f, 0.722f, 0.294f, 1.f}, {0.710f, 0.550f, 1.000f, 1.f}, {0.900f, 0.300f, 0.280f, 1.f}, {0.300f, 0.750f, 0.400f, 1.f},
    {0.300f, 0.600f, 0.950f, 1.f}, {0.250f, 0.780f, 0.760f, 1.f}, {0.950f, 0.450f, 0.700f, 1.f}, {0.650f, 0.650f, 0.680f, 1.f}};
static const Color PF_WHITE = {1.f, 1.f, 1.f, 1.f};
static const Color PF_LET = {0.08f, 0.06f, 0.10f, 1.f};
static void discFill(void* sr, int cx, int cy, int r, const Color* c, int step) {
    for (int dy = -r; dy < r; dy += step) {
        int ay = dy < 0 ? -dy : dy + step - 1;                    // widest edge of this slice
        float w2 = (float)(r * r - ay * ay);
        int w = w2 > 0.f ? (int)__builtin_sqrtf(w2) : 0;
        if (w < 1) continue;
        int h = (dy + step > r) ? r - dy : step;
        sr_fill(sr, cx - w, cy + dy, cx + w, cy + dy + h, c);
    }
}
static void bigChar(void* sr, int ch, int x, int y, int sc, const Color* c) {
    int idx = 36;
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch >= 'A' && ch <= 'Z') idx = ch - 'A';
    else if (ch >= '0' && ch <= '9') idx = 26 + (ch - '0');
    for (int r = 0; r < 7; r++) {
        unsigned bits = PF_FONT[idx][r];
        int c0 = -1;
        for (int k = 0; k <= 5; k++) {
            bool on = k < 5 && (bits & (1u << (4 - k)));
            if (on && c0 < 0) c0 = k;
            if (!on && c0 >= 0) { sr_fill(sr, x + c0 * sc, y + r * sc, x + k * sc, y + (r + 1) * sc, c); c0 = -1; }
        }
    }
}

// photo mosaic: 32 x 32 cells, loaded from the file or decoded from a gallery picture
static const char* g_avMsg = "";
static int g_avMsgFrame = -1000;
static void avApply() {
    const int B = AV_T / AV_N;                                        // mosaic fallback: average of a B x B block per cell
    for (int gy = 0; gy < AV_N; gy++)
        for (int gx = 0; gx < AV_N; gx++) {
            int sr_ = 0, sg_ = 0, sb_ = 0;
            for (int yy = 0; yy < B; yy++)
                for (int xx = 0; xx < B; xx++) {
                    const unsigned char* p = g_avRGB + ((gy * B + yy) * AV_T + (gx * B + xx)) * 3;
                    sr_ += p[0]; sg_ += p[1]; sb_ += p[2];
                }
            Color& c = g_avCol[gy * AV_N + gx];
            c.r = (float)sr_ / (255.f * B * B); c.g = (float)sg_ / (255.f * B * B); c.b = (float)sb_ / (255.f * B * B); c.a = 1.f;
        }
    // texture: round photo inside a gold ring, 1 texel soft edge, bilinear sampling of the photo
    const float R = AV_T * 0.5f, RI = R * 0.90f;
    for (int ty = 0; ty < AV_T; ty++)
        for (int tx = 0; tx < AV_T; tx++) {
            float dx = tx + 0.5f - R, dy = ty + 0.5f - R;
            float d = __builtin_sqrtf(dx * dx + dy * dy);
            float a = R - d + 0.5f;
            a = a < 0.f ? 0.f : (a > 1.f ? 1.f : a);
            unsigned char* o = g_avRGBA + (ty * AV_T + tx) * 4;
            if (d >= RI) { o[0] = 242; o[1] = 184; o[2] = 75; }
            else {
                float fx = (dx / RI * 0.5f + 0.5f) * (float)(AV_T - 1), fy = (dy / RI * 0.5f + 0.5f) * (float)(AV_T - 1);
                fx = fx < 0.f ? 0.f : (fx > (float)(AV_T - 1) ? (float)(AV_T - 1) : fx);
                fy = fy < 0.f ? 0.f : (fy > (float)(AV_T - 1) ? (float)(AV_T - 1) : fy);
                int ix = (int)fx, iy = (int)fy;
                float ux = fx - (float)ix, uy = fy - (float)iy;
                int ix2 = ix + 1 > AV_T - 1 ? AV_T - 1 : ix + 1, iy2 = iy + 1 > AV_T - 1 ? AV_T - 1 : iy + 1;
                const unsigned char* p00 = g_avRGB + (iy * AV_T + ix) * 3;
                const unsigned char* p10 = g_avRGB + (iy * AV_T + ix2) * 3;
                const unsigned char* p01 = g_avRGB + (iy2 * AV_T + ix) * 3;
                const unsigned char* p11 = g_avRGB + (iy2 * AV_T + ix2) * 3;
                for (int k = 0; k < 3; k++) {
                    float v = (p00[k] * (1.f - ux) + p10[k] * ux) * (1.f - uy) + (p01[k] * (1.f - ux) + p11[k] * ux) * uy;
                    o[k] = (unsigned char)(v + 0.5f);
                }
            }
            o[3] = (unsigned char)(a * 255.f);
        }
    g_avTexDirty = true;
}
static void avLoad() {
    if (!g_avPath[0]) return;
    FILE* f = fopen(g_avPath, "rb");
    if (!f) return;
    size_t n = fread(g_avRGB, 1, sizeof g_avRGB, f);
    fclose(f);
    if (n == sizeof g_avRGB) { avApply(); g_avHas = true; }   // (old 32 x 32 files have another size and are ignored)
}
static void avSave() {
    if (!g_avPath[0]) return;
    FILE* f = fopen(g_avPath, "wb");
    if (!f) return;
    fwrite(g_avRGB, 1, sizeof g_avRGB, f);
    fclose(f);
}
static void avClear() {
    g_avHas = false;
    if (g_avPath[0]) remove(g_avPath);
}
static bool avFar(const Color& a, const Color& b) {
    float d = (a.r > b.r ? a.r - b.r : b.r - a.r) + (a.g > b.g ? a.g - b.g : b.g - a.g) + (a.b > b.b ? a.b - b.b : b.b - a.b);
    return d > 0.06f;
}
// the picture inside a round frame: rows of equal cells are merged into one fill
static void drawPhotoDisc(void* sr, int cx, int cy, int r) {
    for (int gy = 0; gy < AV_N; gy++) {
        int y0 = cy - r + (gy * 2 * r) / AV_N, y1 = cy - r + ((gy + 1) * 2 * r) / AV_N;
        float dy = (float)(y0 + y1) * 0.5f - (float)cy;
        float w2 = (float)(r * r) - dy * dy;
        if (w2 <= 0.f || y1 <= y0) continue;
        float hw = __builtin_sqrtf(w2);
        int gx0 = (int)(((float)r - hw) * (float)AV_N / (float)(2 * r));
        int gx1 = AV_N - gx0;
        int run = gx0;
        for (int gx = gx0 + 1; gx <= gx1; gx++) {
            if (gx < gx1 && !avFar(g_avCol[gy * AV_N + gx], g_avCol[gy * AV_N + run])) continue;
            int xa = cx - r + (run * 2 * r) / AV_N, xb = cx - r + (gx * 2 * r) / AV_N;
            if (xb > xa) sr_fill(sr, xa, y0, xb, y1, &g_avCol[gy * AV_N + run]);
            run = gx;
        }
    }
}
struct PfGeo { int avx, avy, avr, nameY, nbx0, nby0, nbx1, nby1, rx, bw, addY, remY, swx, swy, swd, swr; };
static void profGeom(PfGeo* g) {
    int W = (int)g_optW;
    bool comp = g_optBot < 200;                                     // small screen (big GUI scale): tighter layout
    int cw = W - 10 - ST_CX0;
    g->avx = ST_CX0 + cw * 30 / 100;
    g->avr = comp ? 24 : 32;
    g->avy = comp ? 88 : 96;
    g->nameY = g->avy + g->avr + 8;
    g->nbx0 = g->avx - 56; g->nbx1 = g->avx + 56;
    g->nby0 = g->nameY + 13; g->nby1 = g->nby0 + 20;
    g->rx = ST_CX0 + cw * 58 / 100;
    g->bw = W - 10 - g->rx - 6;
    if (g->bw > 96) g->bw = 96;
    g->addY = comp ? 62 : 64;
    g->remY = g->addY + 24;
    g->swd = comp ? 22 : 34;
    g->swr = comp ? 8 : 11;
    g->swx = g->rx + g->swr + 3;
    g->swy = comp ? 116 : 132;
}
static void profBtn(void* sr, void* font, int slot, int x0, int y0, int x1, int y1, const char* label) {
    btnFill(sr, x0, y0, x1, y1, false);
    int tw = (int)strlen(label) * 51 / 10;
    text(slot, sr, font, label, x0 + (x1 - x0 - tw) / 2, y0 + (y1 - y0 - 9) / 2, &S_TXT);
}
static void drawProfile(void* sr, void* font, void* o) {
    refreshNameBuf(o);
    PfGeo g;
    profGeom(&g);
    sr_fill(sr, ST_CX0 + 2, 49, ST_CX0 + 5, 59, &S_ACC);
    text(SL_SET + 160, sr, font, "PROFILE", ST_CX0 + 10, 49, &S_ACC);
    sr_fill(sr, g.rx, 49, g.rx + 3, 59, &S_ACC);
    text(SL_SET + 161, sr, font, "PICTURE", g.rx + 8, 49, &S_ACC);
    bool gpu = g_avHas && glActive();
    if (!gpu) discFill(sr, g.avx, g.avy, g.avr + 3, &S_ACC, 2);      // ring (the GPU picture has its own)
    if (g_avHas) {
        if (gpu) {
            float D = (float)(2 * (g.avr + 3)), x = (float)g.avx - D * 0.5f, y = (float)g.avy - D * 0.5f;
            const float v[24] = {x, y, 0, 0,  x + D, y, 1, 0,  x, y + D, 0, 1,   x + D, y, 1, 0,  x + D, y + D, 1, 1,  x, y + D, 0, 1};
            for (int i = 0; i < 24; i++) g_avQ[i] = v[i];
            g_avDraw = true;
        } else { drawPhotoDisc(sr, g.avx, g.avy, g.avr); g_glWantInit = true; }
    } else {
        discFill(sr, g.avx, g.avy, g.avr, &PF_COL[g_profColor & 7], 2);
        int first = g_nameBuf[0] ? (unsigned char)g_nameBuf[0] : '?';
        int sc = g.avr >= 30 ? 3 : 2;
        bigChar(sr, first, g.avx - (5 * sc) / 2, g.avy - (7 * sc) / 2, sc, &PF_LET);
    }
    int nl = (int)strlen(g_nameBuf);
    text(SL_SET + 162, sr, font, nl ? g_nameBuf : "No name", g.avx - nl * 51 / 20, g.nameY, &S_TXT);
    profBtn(sr, font, SL_SET + 163, g.nbx0, g.nby0, g.nbx1, g.nby1, "CHANGE NAME");
    profBtn(sr, font, SL_SET + 166, g.rx, g.addY, g.rx + g.bw, g.addY + 20, g_avHas ? "CHANGE PHOTO" : "ADD PHOTO");
    if (g_avHas) profBtn(sr, font, SL_SET + 167, g.rx, g.remY, g.rx + g.bw, g.remY + 20, "REMOVE");
    for (int i = 0; i < 8; i++) {
        int cx = g.swx + (i % 4) * g.swd, cy = g.swy + (i / 4) * g.swd;
        if (i == g_profColor && !g_avHas) discFill(sr, cx, cy, g.swr + 3, &PF_WHITE, 2);
        discFill(sr, cx, cy, g.swr, &PF_COL[i], 2);
    }
    if (g_frame - g_avMsgFrame < 240 && g_avMsg[0]) text(SL_SET + 168, sr, font, g_avMsg, g.rx, g.swy + g.swd + g.swr + 8, &S_ACC);
}
static void profilePress(float gx, float gy) {
    PfGeo g;
    profGeom(&g);
    if (gx >= g.nbx0 && gx < g.nbx1 && gy >= g.nby0 && gy < g.nby1) {
        clickSnd();
        int l = (int)strlen(g_nameBuf);
        if (l > 16) l = 16;
        memcpy(g_kbBuf, g_nameBuf, (size_t)l); g_kbBuf[l] = 0; g_kbLen = l; g_kbShift = false;
        g_kbOpen = true;
        return;
    }
    if (gx >= g.rx && gx < g.rx + g.bw && gy >= g.addY && gy < g.addY + 20) { clickSnd(); g_pickReq = 1; return; }
    if (g_avHas && gx >= g.rx && gx < g.rx + g.bw && gy >= g.remY && gy < g.remY + 20) { clickSnd(); avClear(); return; }
    for (int i = 0; i < 8; i++) {
        float cx = (float)(g.swx + (i % 4) * g.swd), cy = (float)(g.swy + (i / 4) * g.swd);
        float dx = gx - cx, dy = gy - cy, rr = (float)g.swr + 4.f;
        if (dx * dx + dy * dy <= rr * rr) {
            g_profColor = i; g_profSave = true; clickSnd();
            return;
        }
    }
}

static void drawOptionsPage(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;

    if (client_getGuiData && gui_getScreenW) {
        void* gd = client_getGuiData(client);
        float gw = gd ? gui_getScreenW(gd) : 0.f;
        float gh = (gd && gui_getScreenH) ? gui_getScreenH(gd) : 0.f;
        float w = gw, h = gh;
        // The platform width can differ from the real game surface (cut-out / insets), which made our page ~6% too narrow
        // and let the game's own options show on the right. So the game's GuiData is the reference for the WIDTH.
        // Only when the GUI scale was just changed (GuiData lags behind) the current pixel HEIGHT x inverse scale is used,
        // and the width follows with the same aspect ratio.
        if (g_platSingleton && *g_platSingleton && plat_getH) {
            int ph = plat_getH(*g_platSingleton);
            float inv = invScale();
            float ch = (float)ph * inv;
            if (ph > 100 && ph < 9000 && inv > 0.0001f && inv < 2.f && ch > 60.f && ch < 3000.f) {
                if (gw > 100.f && gh > 60.f) {
                    float d = ch > gh ? ch - gh : gh - ch;
                    if (d > 1.5f) { h = ch; w = gw * ch / gh; }
                } else if (plat_getW) {                                 // no GuiData: old method
                    int pw = plat_getW(*g_platSingleton);
                    if (pw > 200 && pw < 9000) { w = (float)pw * inv; h = ch; }
                }
            }
        }
        // The game maps GUI units onto the GL viewport with square pixels, so the width in units is height x viewport aspect.
        // This is exact whatever GuiData / the platform report (they were ~6% too narrow here).
        if (p_glGetIntegerv && h > 60.f) {
            int vp[4] = {0, 0, 0, 0};
            p_glGetIntegerv(0x0BA2, vp);                              // GL_VIEWPORT
            if (vp[2] > 200 && vp[3] > 100) {
                float wv = h * (float)vp[2] / (float)vp[3];
                if (wv > 100.f && wv < 3000.f) w = wv;
            }
        }
        if (w > 100.f && w < 3000.f) g_optW = w;
        if (h > 60.f && h < 3000.f) { g_optBot = (int)h - 6; g_guiH = h; }   // our page now reaches the bottom of the screen
        if (w > 100.f && w < 3000.f) g_guiW = w;                       // the GL pass maps GUI units with these
    }

    g_optPage = !g_setNative && g_setTab == 3;
    // our screen covers the game's own settings completely
    sr_fill(sr, 0, OPT_CY0, (int)g_optW + 48, (int)g_guiH + 16, &S_BG);   // past the right / bottom edge (clipped by the screen): hides the game's own page
    {   // own header: replaces the game's "Back" bar and "Options" title (a tap on our Back still reaches the game's real button underneath)
        static const Color S_HDR = {0.105f, 0.090f, 0.045f, 1.f};
        sr_fill(sr, 0, 0, (int)g_optW + 48, OPT_CY0, &S_HDR);
        sr_fill(sr, 0, OPT_CY0 - 1, (int)g_optW + 48, OPT_CY0, &S_CARDB);
        btnFill(sr, 3, 4, 37, 23, false);
        text(SL_SET + 190, sr, font, "Back", 3 + (34 - 4 * 51 / 10) / 2, 4 + (19 - 9) / 2, &S_TXT);
        text(SL_SET + 191, sr, font, "OPTIONS", (int)g_optW / 2 - 7 * 51 / 20, 9, &S_ACC);
    }
    if (g_kbOpen) { kbDraw(sr, font); return; }                 // name keyboard
    if (g_ctrlPage) { drawCtrlPage(sr, font); return; }         // the page has its own title row

    sr_fill(sr, 66, OPT_CY0 + 3, 67, OPT_CY1 - 3, &S_CARDB);   // divider between sidebar and cards
    for (int p = 0; p < 5; p++) {                             // sidebar tabs
        int i = S_SBORDER[p];
        bool a = g_setTab == i;
        int ty = S_SBY0 + p * (S_SBH + S_SBGAP);
        if (a) rFill(sr, S_SBX0, ty, S_SBX1, ty + S_SBH, &S_TABSEL, false);
        text(SL_SET + 54 + p, sr, font, S_TABNAME[i], S_SBX0 + 8, ty + 7, a ? &S_ACC : &S_DIM);
    }
    {
        static const char* VER = "LegendPro3.4";
        int vx = (int)g_optW - 12 - (int)strlen(VER) * 51 / 10;
        text(SL_SET + 51, sr, font, VER, vx, OPT_CY0 + 6, &S_DIM);
    }

    if (g_setTab == 4) { drawProfile(sr, font, client_getOptions(client)); return; }
    if (g_setTab != 3) {
        void* o = client_getOptions(client);
        if (o) drawSettings(sr, font, o);
        return;
    }

    text(SL_OPTHDR,  sr, font, "LegendPro Client", OPT_CX0 + 8, OPT_CY0 + 6, &C_CYAN);
    text(SL_OPTHDR2, sr, font, "Created by LegendPro", OPT_CX0 + 8 + 110, OPT_CY0 + 6, &C_ON);
    if (g_oLayW != g_optW) optLayout();
    for (int r = 0; r < OPT_ROW_COUNT; r++) {
        int x0, y0, x1, y1;
        if (!optRowRect(r, &x0, &y0, &x1, &y1)) continue;
        const OptRow& R = OPT_TABLE[r];
        if (R.kind == 0) {                                   // section header
            if (R.label[0] && y0 + 1 >= OPT_VIS0 && y0 + 10 <= OPT_VIS1) text(SL_OPTLBL + r, sr, font, R.label, x0 + 2, y0 + 1, &C_YELLOW);
            continue;
        }
        char buf[16];
        bool on;
        optStateText(R, buf, sizeof buf, &on);
        // tile: thin frame (light green when on), body (green when on), icon, label
        const Color* bc = on ? &OPT_TILE_ONB : &OPT_TILE_OFFB;       // every tile has its own thin coloured box
        optFill(sr, x0 + 1, y0 + 1, x1 - 1, y1 - 1, on ? &OPT_TILE_ON : &OPT_TILE_OFF);
        optFill(sr, x0 + 1, y0, x1 - 1, y0 + 1, bc);                // top and bottom edges
        optFill(sr, x0 + 1, y1 - 1, x1 - 1, y1, bc);
        optFill(sr, x0, y0 + 1, x0 + 1, y1 - 1, bc);                // left and right edges (corners stay empty = soft corners)
        optFill(sr, x1 - 1, y0 + 1, x1, y1 - 1, bc);
        const Color* fg = &CP_WHITE;
        bool slash = false;
        int ic = optIconFor(R, &slash);
        optDrawIcon(sr, ic, slash, x0 + (x1 - x0 - 24) / 2, y0 + 6, fg);
        char lab[40];
        const char* base = R.tile ? R.tile : R.label;
        if (R.kind == 6 || R.kind == 7) snprintf(lab, sizeof lab, "%s %s", base, buf);
        else snprintf(lab, sizeof lab, "%s", base);
        int tw = (int)strlen(lab) * 51 / 10;
        int tx = x0 + (x1 - x0 - tw) / 2;
        if (tx < x0 + 2) tx = x0 + 2;
        if (y0 + 34 >= OPT_VIS0 && y0 + 43 <= OPT_VIS1) text(SL_OPTLBL + r, sr, font, lab, tx, y0 + 34, fg);   // text cannot be clipped: hide it while cut
    }
    if (g_optScrollMax > 0) {                                // scroll bar on the right edge
        int tr = OPT_VIS1 - OPT_VIS0;
        int th = tr * tr / (tr + g_optScrollMax);
        if (th < 12) th = 12;
        int ty = OPT_VIS0 + (tr - th) * g_optScroll / g_optScrollMax;
        int bx = (int)g_optW - 4;
        sr_fill(sr, bx, OPT_VIS0, bx + 2, OPT_VIS1, &OPT_TILE_B);
        sr_fill(sr, bx, ty, bx + 2, ty + th, &OPT_TILE_ONB);
    }
}

// what a tap on a tile does (called from the touch thread on release, like the old row taps)
static void optTap(int hit) {
    const OptRow& R = OPT_TABLE[hit];
    if (R.kind == 1)      __atomic_fetch_or(&g_pending2, 1u << R.idx, __ATOMIC_ACQ_REL);   // show / hide the button
    else if (R.kind == 2) __atomic_fetch_or(&g_pending, 1u << R.idx, __ATOMIC_ACQ_REL);   // feature on / off
    else if (R.kind == 3) __atomic_fetch_or(&g_pending, 1u << R_RESET, __ATOMIC_ACQ_REL); // reset layout
    else if (R.kind == 5) { g_ctrlSel = g_ctrlMode; g_ctrlPage = true; }                  // open Touch Controls
    else if (R.kind == 7) { g_boost = (g_boost + 1) % 3; g_boostApply = true; g_cfgDirty = true; }          // FPS boost: off / on / max
    else if (R.kind == 6) { g_fpsMode = (g_fpsMode + 1) & 3; g_fpsApply = true; g_cfgDirty = true; }   // Max FPS: auto / 60 / 90 / 120
}

// ============================ actions (game thread) ============================
static void setFreecam(bool on, void* client, void* opts) {
    if (on) {
        if (!g_freecamReady || !client_getLocalPlayer) return;
        g_player = client_getLocalPlayer(client);
        if (!g_player) return;
        g_camOff = {0.f, 0.f, 0.f};
        installLookHook();
        g_fcRot[0] = g_fcRot[1] = 0.f;
        if (entity_getRotation) entity_getRotation(g_fcRot, g_player);   // start looking where the player looks
        if (opt_getPersp && opt_setPersp) {              // third person so the player body is visible
            g_origPersp = opt_getPersp(opts);
            opt_setPersp(opts, 1);
        }
        g_freecam = true;
    } else {
        g_freecam = false;
        g_camOff = {0.f, 0.f, 0.f};
        if (g_origPersp >= 0 && opt_setPersp) opt_setPersp(opts, g_origPersp);
        g_origPersp = -1;
    }
    g_on[B_FREECAM] = g_freecam;
}

static void runAction(int i, void* client) {
    void* opts = client_getOptions(client);
    switch (i) {
    case B_VIEW:
        if (client_toggleThirdPerson && client_getLocalPlayer && client_getLocalPlayer(client))
            client_toggleThirdPerson(client);
        break;
    case B_LIGHT:
        if (!opt_setGamma || !opt_getGamma) break;
        if (g_origGamma < 0) g_origGamma = opt_getGamma(opts);
        g_on[i] = !g_on[i];
        opt_setGamma(opts, g_on[i] ? 15.f : g_origGamma);
        break;
    case B_ZOOM:                                          // camera zoom: 3 steps, then back to normal
        if (!opt_setFov || !opt_getFov) break;
        if (g_zoomLevel == 0) g_zoomOrigFov = opt_getFov(opts);
        g_zoomLevel = (g_zoomLevel + 1) % 4;
        g_on[i] = g_zoomLevel != 0;
        opt_setFov(opts, g_zoomLevel ? ZOOM_FOV[g_zoomLevel - 1] : (g_zoomOrigFov > 0.f ? g_zoomOrigFov : 70.f));
        break;
    case B_OFFHAND:                                       // swap the held item with the offhand slot
        offhandSwap(client);
        break;
    case B_NOBOB:
        if (!opt_setBob || !opt_getBob) break;
        if (g_origBob < 0) g_origBob = opt_getBob(opts) ? 1 : 0;
        g_on[i] = !g_on[i];
        opt_setBob(opts, g_on[i] ? false : g_origBob != 0);
        break;
    case B_SMOOTH:
        if (!opt_setSmooth) break;
        g_on[i] = !g_on[i];
        opt_setSmooth(opts, g_on[i]);
        break;
    case B_Q: {                                           // drop ONE item of the held stack
        void* p = client_getLocalPlayer ? client_getLocalPlayer(client) : nullptr;
        if (!p) break;
        // Best: the game's own Drop button. It goes through FillingContainer::dropSlot -> LocalPlayer::drop, which
        // tells the server, so the item can be picked up by everybody. (Player::drop alone only made a local ghost item.)
        if (client_handleDrop) { client_handleDrop(client); break; }
        void* sel = player_getSelectedItem ? player_getSelectedItem(p) : nullptr;
        if (sel && item_getId && item_getAux && item_ctor && player_drop && item_remove) {
            if (item_isNull && item_isNull(sel)) break;                      // empty hand
            int id = item_getId(sel), aux = item_getAux(sel);
            if (id > 0) {
                alignas(8) unsigned char one[128];
                memset(one, 0, sizeof one);
                item_ctor(one, id, 1, aux);
                player_drop(p, one, false);                                   // the single item falls in front of you
                item_remove(sel, 1);                                          // and leaves the stack
            }
        } else if (mob_dropHeldItem) {
            mob_dropHeldItem(p);                                              // fallback: the old behaviour
        }
        break;
    }
    case B_FREECAM:
        setFreecam(!g_freecam, client, opts);
        break;
    case B_EDIT:                                          // edit mode: drag / resize the in-game buttons
        g_editMode = !g_editMode;
        g_editSel = -1;
        g_on[B_EDIT] = g_editMode;
        break;
    case R_RESET:
        resetButtons();
        g_editSel = -1;
        break;
    case B_NOPART:
        if (!opt_setParticles || !opt_getParticles) break;
        if (g_origPart < 0) g_origPart = opt_getParticles(opts);
        g_on[i] = !g_on[i];
        opt_setParticles(opts, g_on[i] ? 0.f : g_origPart);
        break;
    default:                                              // plain flags read by hooks / overlay
        if (i >= 0 && i < B_COUNT) g_on[i] = !g_on[i];
        break;
    }
    g_cfgDirty = true;
}

// ============================ hooks ============================

// ================= own server in the game's server list, controlled from a web page =================
// The game keeps its server list in ExternalServerFile (file external_servers.txt, lines "id:name:host:port").
// We catch that object in its constructor / load hooks and make sure ONE entry of ours exists, shows the current
// name and address, and cannot be deleted. Name, IP and port come from a small web page (Google Apps Script web
// app or any plain-text web address in LP_SRV_URL below) that the owner edits; the game reads it when it starts and whenever the
// server list opens. Answer of the web page (plain text):   line 1:  host:port     line 2:  server name
// The last good values (and the entry id) are kept in lp_server.txt, so it also works offline. Crash guard: lp_srv.guard.
#define LP_SRV_NAME  "FeatherCubeLand"
#define LP_SRV_HOST  "FCL.minecraft.pe"
#define LP_SRV_PORT  19132
#define LP_SRV_URL   "https://inspiring-gumption-763d24.netlify.app/api/data"
static JavaVM* g_vm = nullptr;

// ================= profile photo from the phone gallery =================
// The game's MainActivity already has pickImage(long) and calls nativeOnPickImageSuccess(long, String) with a file path.
// We call pickImage with our own id and catch that call; the picture is decoded with BitmapFactory (center square, 256 x 256).
static jobject g_act = nullptr;                      // MainActivity (global ref), taken from nativeRegisterThis
static const jlong PICK_MAGIC = 0x4C50484F544FLL;
static void (*orig_regThis)(JNIEnv*, jobject) = nullptr;
static void (*orig_pickOk)(JNIEnv*, jobject, jlong, jstring) = nullptr;
static void (*orig_pickCancel)(JNIEnv*, jobject, jlong) = nullptr;
static bool jErr(JNIEnv* e) {
    if (e->ExceptionCheck()) { e->ExceptionClear(); return true; }
    return false;
}
static bool avDecode(JNIEnv* env, jstring path) {
    jclass cBF = env->FindClass("android/graphics/BitmapFactory");
    jclass cOpt = env->FindClass("android/graphics/BitmapFactory$Options");
    jclass cBmp = env->FindClass("android/graphics/Bitmap");
    if (jErr(env) || !cBF || !cOpt || !cBmp) return false;
    jmethodID oCtor = env->GetMethodID(cOpt, "<init>", "()V");
    jfieldID fS = env->GetFieldID(cOpt, "inSampleSize", "I");
    jfieldID fJB = env->GetFieldID(cOpt, "inJustDecodeBounds", "Z");
    jfieldID fOW = env->GetFieldID(cOpt, "outWidth", "I");
    jfieldID fOH = env->GetFieldID(cOpt, "outHeight", "I");
    jmethodID mDec = env->GetStaticMethodID(cBF, "decodeFile", "(Ljava/lang/String;Landroid/graphics/BitmapFactory$Options;)Landroid/graphics/Bitmap;");
    if (jErr(env) || !oCtor || !fS || !fJB || !fOW || !fOH || !mDec) return false;
    jobject opt = env->NewObject(cOpt, oCtor);
    if (jErr(env) || !opt) return false;
    // 1. read the size only, then pick the biggest power-of-two reduction that keeps the short side >= 512 px
    env->SetBooleanField(opt, fJB, (jboolean)1);
    env->CallStaticObjectMethod(cBF, mDec, path, opt);
    if (jErr(env)) return false;
    jint ow = env->GetIntField(opt, fOW), oh = env->GetIntField(opt, fOH);
    if (ow < 2 || oh < 2) return false;
    int shortSide = ow < oh ? ow : oh;
    int sample = 1;
    while (sample < 16 && shortSide / (sample * 2) >= 512) sample *= 2;
    env->SetBooleanField(opt, fJB, (jboolean)0);
    env->SetIntField(opt, fS, sample);
    jobject bmp = env->CallStaticObjectMethod(cBF, mDec, path, opt);
    if (jErr(env) || !bmp) return false;
    jmethodID mW = env->GetMethodID(cBmp, "getWidth", "()I");
    jmethodID mH = env->GetMethodID(cBmp, "getHeight", "()I");
    jint w = env->CallIntMethod(bmp, mW), h = env->CallIntMethod(bmp, mH);
    if (jErr(env) || w < 2 || h < 2) return false;
    jint sq = w < h ? w : h;
    jmethodID mCrop = env->GetStaticMethodID(cBmp, "createBitmap", "(Landroid/graphics/Bitmap;IIII)Landroid/graphics/Bitmap;");
    jmethodID mScale = env->GetStaticMethodID(cBmp, "createScaledBitmap", "(Landroid/graphics/Bitmap;IIZ)Landroid/graphics/Bitmap;");
    jmethodID mGP = env->GetMethodID(cBmp, "getPixels", "([IIIIIII)V");
    if (jErr(env) || !mCrop || !mScale || !mGP) return false;
    jobject sqb = env->CallStaticObjectMethod(cBmp, mCrop, bmp, (w - sq) / 2, (h - sq) / 2, sq, sq);
    if (jErr(env) || !sqb) return false;
    env->DeleteLocalRef(bmp);
    // 2. big photo: scale to 2 x AV_T and average 2 x 2 blocks (clean, no aliasing); small photo: scale straight to AV_T
    const int M = sq >= 2 * AV_T ? 2 * AV_T : AV_T;
    jobject small = env->CallStaticObjectMethod(cBmp, mScale, sqb, (jint)M, (jint)M, (jboolean)1);
    if (jErr(env) || !small) return false;
    env->DeleteLocalRef(sqb);
    jintArray arr = env->NewIntArray(M * M);
    if (jErr(env) || !arr) return false;
    env->CallVoidMethod(small, mGP, arr, (jint)0, (jint)M, (jint)0, (jint)0, (jint)M, (jint)M);
    if (jErr(env)) return false;
    static jint px[4 * AV_T * AV_T];
    env->GetIntArrayRegion(arr, 0, M * M, px);
    if (jErr(env)) return false;
    env->DeleteLocalRef(arr);
    env->DeleteLocalRef(small);
    const int bgR = 20, bgG = 18, bgB = 10;                              // transparent pixels fade into the dark page colour
    for (int y = 0; y < AV_T; y++)
        for (int x = 0; x < AV_T; x++) {
            int n = M / AV_T;                                            // 1 or 2
            int r = 0, g = 0, b = 0;
            for (int yy = 0; yy < n; yy++)
                for (int xx = 0; xx < n; xx++) {
                    unsigned c = (unsigned)px[(y * n + yy) * M + (x * n + xx)];
                    int al = (int)((c >> 24) & 255);
                    int cr = (int)((c >> 16) & 255), cg = (int)((c >> 8) & 255), cb = (int)(c & 255);
                    r += (cr * al + bgR * (255 - al)) / 255; g += (cg * al + bgG * (255 - al)) / 255; b += (cb * al + bgB * (255 - al)) / 255;
                }
            unsigned char* o = g_avRGB + (y * AV_T + x) * 3;
            o[0] = (unsigned char)(r / (n * n)); o[1] = (unsigned char)(g / (n * n)); o[2] = (unsigned char)(b / (n * n));
        }
    avApply();
    avSave();
    g_avHas = true;
    return true;
}
static void my_regThis(JNIEnv* env, jobject thiz) {
    if (!g_act && env && thiz) g_act = env->NewGlobalRef(thiz);
    if (orig_regThis) orig_regThis(env, thiz);
}
static void my_pickOk(JNIEnv* env, jobject thiz, jlong cb, jstring path) {
    if (cb == PICK_MAGIC) {                                             // our own request: never goes to the game
        bool ok = path && avDecode(env, path);
        g_avMsg = ok ? "Photo saved" : "Could not read that photo";
        g_avMsgFrame = g_frame;
        return;
    }
    if (orig_pickOk) orig_pickOk(env, thiz, cb, path);
}
static void my_pickCancel(JNIEnv* env, jobject thiz, jlong cb) {
    if (cb == PICK_MAGIC) return;
    if (orig_pickCancel) orig_pickCancel(env, thiz, cb);
}
// game thread: open the gallery
static void avPick() {
    if (!g_vm || !g_act) { g_avMsg = "Picker not ready, restart the game"; g_avMsgFrame = g_frame; return; }
    JNIEnv* env = nullptr;
    bool att = false;
    if (g_vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;
        att = true;
    }
    jmethodID mid = (g_mPick && *g_mPick) ? *g_mPick : nullptr;
    if (!mid) {
        jclass c = env->GetObjectClass(g_act);
        if (c) mid = env->GetMethodID(c, "pickImage", "(J)V");
        jErr(env);
    }
    if (mid) { env->CallVoidMethod(g_act, mid, PICK_MAGIC); jErr(env); }
    else { g_avMsg = "Gallery is not available"; g_avMsgFrame = g_frame; }
    if (att) g_vm->DetachCurrentThread();
}

static void* g_extFile = nullptr;                    // ExternalServerFile*
static char  g_extDir[400];                          // directory the game gave to its constructor
static volatile bool g_extLoaded = false;            // load() has run: the list is in memory
static char  g_srvName[64], g_srvHost[128];          // wanted entry (game thread only)
static int   g_srvPort = LP_SRV_PORT;
static volatile int g_srvDirty = 1;
static int   g_srvState = 0;                         // 0 not checked, 1 allowed, 2 disabled by the guard
static char  g_pName[64], g_pHost[128];              // values from the web (fetch thread writes, game thread copies)
static int   g_pPort = 0;
static bool  g_pHasName = false;
static volatile int g_srvId = -1;                    // id of our entry in the list: the game may not remove it
static volatile int g_pReady = 0;
static volatile int g_fetchBusy = 0;
static long  g_fetchLast = 0;

static bool srvHostOk(const char* h) {
    size_t n = strlen(h);
    if (n < 1 || n > 120) return false;
    for (size_t i = 0; i < n; i++) { char c = h[i]; if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_')) return false; }
    return true;
}
static void srvTrim(char* t) {
    size_t n = strlen(t);
    while (n && (t[n - 1] == ' ' || t[n - 1] == '\r' || t[n - 1] == '\t')) t[--n] = 0;
    size_t k = 0; while (t[k] == ' ' || t[k] == '\t') k++;
    if (k) memmove(t, t + k, strlen(t + k) + 1);
}
static bool srvNameClean(char* n) {                  // printable ASCII only, no ':' (it separates the fields of the file), at most 32 characters
    size_t k = 0;
    for (size_t i = 0; n[i] && k < 32; i++) {
        unsigned char c = (unsigned char)n[i];
        if (c == ':') c = ' ';
        if (c < 32 || c > 126) continue;
        n[k++] = (char)c;
    }
    n[k] = 0; srvTrim(n);
    return n[0] != 0;
}
// buf = text from the web page. The first line that is not empty / a comment (#) is  host  or  host:port  (port defaults
// to 19132), the second one is the server name (optional). Returns true when a valid address was found.
static bool srvParse(char* buf) {
    char* l = buf;
    if ((unsigned char)l[0] == 0xEF && (unsigned char)l[1] == 0xBB && (unsigned char)l[2] == 0xBF) l += 3;   // BOM
    char first[256], second[128]; first[0] = 0; second[0] = 0;
    int got = 0;
    while (*l && got < 2) {
        size_t n = 0; while (l[n] && l[n] != '\n') n++;
        char line[256]; size_t c = n < sizeof line - 1 ? n : sizeof line - 1;
        memcpy(line, l, c); line[c] = 0; srvTrim(line);
        l += n; if (*l == '\n') l++;
        if (!line[0] || line[0] == '#') continue;
        if (got == 0) snprintf(first, sizeof first, "%s", line); else snprintf(second, sizeof second, "%s", line);
        got++;
    }
    if (!first[0]) return false;
    int port = LP_SRV_PORT;
    char* colon = strchr(first, ':');
    if (colon) { *colon = 0; int v = atoi(colon + 1); if (v > 0 && v < 65536) port = v; }
    srvTrim(first);
    if (!srvHostOk(first)) return false;
    snprintf(g_pHost, sizeof g_pHost, "%s", first);
    g_pPort = port;
    g_pHasName = false;
    if (second[0] && srvNameClean(second)) { snprintf(g_pName, sizeof g_pName, "%s", second); g_pHasName = true; }
    return true;
}
static void srvWriteCache(const char* name, const char* host, int port, int id) {
    if (!g_srvCachePath[0]) return;
    FILE* f = fopen(g_srvCachePath, "w");
    if (f) { fprintf(f, "%s:%d\n%s\n%d\n", host, port, name, id); fclose(f); }
}
// Status messages of the server feature go to logcat only (no file is written into the game's folder).
static void srvLog(const char* fmt, ...) {
    char b[300];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    LOG("server: %s", b);
}
// Finds our entry in external_servers.txt: by its id when known, otherwise by name.
static bool srvFindOurs(const char* path, int* id, char* name, size_t ns, char* host, size_t hs, int* port) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    bool byId = false, byName = false;
    int iid = -1, nid = -1, ip = 0, np = 0;
    char in_[64] = "", ih[160] = "", nn[64] = "", nh[160] = "";
    char ln[512];
    while (fgets(ln, sizeof ln, f)) {                                   // id:name:host:port
        char* c1 = strchr(ln, ':'); if (!c1) continue;
        char* c2 = strchr(c1 + 1, ':'); if (!c2) continue;
        char* c3 = strchr(c2 + 1, ':'); if (!c3) continue;
        *c1 = 0; *c2 = 0; *c3 = 0;
        int lid = atoi(ln);
        if (g_srvId >= 0 && lid == g_srvId && !byId) { byId = true; iid = lid; snprintf(in_, sizeof in_, "%s", c1 + 1); snprintf(ih, sizeof ih, "%s", c2 + 1); ip = atoi(c3 + 1); }
        else if (!byName && strcmp(c1 + 1, g_srvName) == 0) { byName = true; nid = lid; snprintf(nn, sizeof nn, "%s", c1 + 1); snprintf(nh, sizeof nh, "%s", c2 + 1); np = atoi(c3 + 1); }
    }
    fclose(f);
    if (byId) { *id = iid; snprintf(name, ns, "%s", in_); snprintf(host, hs, "%s", ih); *port = ip; return true; }
    if (byName) { *id = nid; snprintf(name, ns, "%s", nn); snprintf(host, hs, "%s", nh); *port = np; return true; }
    return false;
}
// Before the game reads its list: make sure external_servers.txt holds "id:name:host:port" for our entry.
// This needs no game function at all (the game itself loads the line afterwards), the API path below only does live updates.
static void srvPatchFile() {
    if (!g_extDir[0]) return;
    char path[460];
    snprintf(path, sizeof path, "%s/external_servers.txt", g_extDir);
    static char in[32768], out[33800];
    size_t n = 0;
    FILE* f = fopen(path, "r");
    if (f) { n = fread(in, 1, sizeof in - 1, f); fclose(f); }
    in[n] = 0;
    int tid = -1, fport = 0; char fname[64], fhost[160];
    bool found = srvFindOurs(path, &tid, fname, sizeof fname, fhost, sizeof fhost, &fport);
    size_t o = 0; int maxId = 0; bool changed = false;
    char* l = in;
    while (*l) {
        char* e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        char ln[512]; size_t c = len < sizeof ln - 1 ? len : sizeof ln - 1;
        memcpy(ln, l, c); ln[c] = 0;
        while (c && (ln[c - 1] == '\r')) ln[--c] = 0;
        l += len; if (*l == '\n') l++;
        if (!ln[0]) continue;
        char tmp[512]; snprintf(tmp, sizeof tmp, "%s", ln);
        char* c1 = strchr(tmp, ':'); char* c2 = c1 ? strchr(c1 + 1, ':') : nullptr; char* c3 = c2 ? strchr(c2 + 1, ':') : nullptr;
        if (c1 && c2 && c3) {
            *c1 = 0; *c2 = 0; *c3 = 0;
            int id = atoi(tmp); if (id > maxId) maxId = id;
            if (found && id == tid) {                                        // our entry: keep its id, refresh name / host / port
                if (strcmp(c1 + 1, g_srvName) != 0 || strcmp(c2 + 1, g_srvHost) != 0 || atoi(c3 + 1) != g_srvPort) {
                    o += (size_t)snprintf(out + o, sizeof out - o, "%d:%s:%s:%d\n", id, g_srvName, g_srvHost, g_srvPort);
                    changed = true;
                } else o += (size_t)snprintf(out + o, sizeof out - o, "%s\n", ln);
                continue;
            }
        }
        if (o + c + 2 < sizeof out) o += (size_t)snprintf(out + o, sizeof out - o, "%s\n", ln);
    }
    if (found) g_srvId = tid;
    else { o += (size_t)snprintf(out + o, sizeof out - o, "%d:%s:%s:%d\n", maxId + 1, g_srvName, g_srvHost, g_srvPort); changed = true; g_srvId = maxId + 1; }
    if (changed) {
        FILE* w = fopen(path, "w");
        if (w) { fwrite(out, 1, o, w); fclose(w); srvLog("file written: %s %s:%d (id %d)", g_srvName, g_srvHost, g_srvPort, (int)g_srvId); }
        else srvLog("file cannot be written: %s", path);
    }
    srvWriteCache(g_srvName, g_srvHost, g_srvPort, g_srvId);
}
static void srvInit() {                                              // defaults, then the last values that were read from the web
    snprintf(g_srvName, sizeof g_srvName, "%s", LP_SRV_NAME);
    snprintf(g_srvHost, sizeof g_srvHost, "%s", LP_SRV_HOST);
    g_srvPort = LP_SRV_PORT;
    if (g_srvCachePath[0]) {
        FILE* f = fopen(g_srvCachePath, "r");
        if (f) {
            char b[400]; size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0;
            if (srvParse(b)) {
                snprintf(g_srvHost, sizeof g_srvHost, "%s", g_pHost);
                g_srvPort = g_pPort;
                if (g_pHasName) snprintf(g_srvName, sizeof g_srvName, "%s", g_pName);
                char* p = strchr(b, '\n'); if (p) p = strchr(p + 1, '\n');          // third line: the entry id
                if (p) { int v = atoi(p + 1); if (v > 0) g_srvId = v; }
            }
        }
    }
}
// reads the web page with Java's own HTTPS stack (no TLS code of our own), on a thread of its own
static void* srvFetchThread(void*) {
    JNIEnv* env = nullptr;
    static char buf[4096];
    int n = 0;
    if (g_vm && g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
        do {
            jclass cU = env->FindClass("java/net/URL");
            jclass cC = env->FindClass("java/net/URLConnection");
            jclass cI = env->FindClass("java/io/InputStream");
            if (!cU || !cC || !cI) break;
            jmethodID mInit = env->GetMethodID(cU, "<init>", "(Ljava/lang/String;)V");
            jmethodID mOpen = env->GetMethodID(cU, "openConnection", "()Ljava/net/URLConnection;");
            jmethodID mCT = env->GetMethodID(cC, "setConnectTimeout", "(I)V");
            jmethodID mRT = env->GetMethodID(cC, "setReadTimeout", "(I)V");
            jmethodID mGIS = env->GetMethodID(cC, "getInputStream", "()Ljava/io/InputStream;");
            jmethodID mRead = env->GetMethodID(cI, "read", "([B)I");
            jmethodID mClose = env->GetMethodID(cI, "close", "()V");
            if (!mInit || !mOpen || !mCT || !mRT || !mGIS || !mRead || !mClose) break;
            jstring js = env->NewStringUTF(LP_SRV_URL);
            jobject u = env->NewObject(cU, mInit, js);
            if (env->ExceptionCheck() || !u) break;
            jobject conn = env->CallObjectMethod(u, mOpen);
            if (env->ExceptionCheck() || !conn) break;
            env->CallVoidMethod(conn, mCT, (jint)8000);
            env->CallVoidMethod(conn, mRT, (jint)10000);
            jobject is = env->CallObjectMethod(conn, mGIS);
            if (env->ExceptionCheck() || !is) break;
            jbyteArray arr = env->NewByteArray(512);
            if (!arr) break;
            while (n < (int)sizeof buf - 1) {
                jint r = env->CallIntMethod(is, mRead, arr);
                if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
                if (r <= 0) break;
                if (n + r > (int)sizeof buf - 1) r = (int)sizeof buf - 1 - n;
                env->GetByteArrayRegion(arr, 0, r, (jbyte*)(buf + n));
                n += r;
            }
            env->CallVoidMethod(is, mClose);
        } while (0);
        if (env->ExceptionCheck()) env->ExceptionClear();
        g_vm->DetachCurrentThread();
    }
    buf[n > 0 ? n : 0] = 0;
    if (n > 0 && srvParse(buf)) {
        srvWriteCache(g_pHasName ? g_pName : g_srvName, g_pHost, g_pPort, g_srvId);
        g_pReady = 1;
        srvLog("web: %s:%d %s", g_pHost, g_pPort, g_pHasName ? g_pName : "(no name)");
    } else srvLog("web: not read (%d bytes, no valid address)", n);
    g_fetchBusy = 0;
    return nullptr;
}
static void srvStartFetch() {
    if (g_fetchBusy || !g_vm) return;
    if (strstr(LP_SRV_URL, "PASTE_")) return;                         // web page address not filled in yet: nothing to read
    long now = (long)time(nullptr);
    if (g_fetchLast && now - g_fetchLast < 90) return;                // at most once per 90 seconds
    g_fetchLast = now;
    g_fetchBusy = 1;
    pthread_t th; pthread_attr_t at;
    pthread_attr_init(&at); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, srvFetchThread, nullptr) != 0) g_fetchBusy = 0;
    pthread_attr_destroy(&at);
}
// game thread: make the list hold our entry with the wanted name / address
static void srvEnsure() {
    if (g_pReady) {                                                    // newer values arrived from the web
        snprintf(g_srvHost, sizeof g_srvHost, "%s", g_pHost);
        g_srvPort = g_pPort;
        if (g_pHasName) snprintf(g_srvName, sizeof g_srvName, "%s", g_pName);
        g_pReady = 0; g_srvDirty = 1;
    }
    if (!g_srvDirty || !g_extFile || !g_extLoaded || !ext_addServer || !ext_save || !g_extDir[0]) return;
    if (g_srvState == 0) {
        g_srvState = 1;
        if (g_srvGuardPath[0]) { FILE* fg = fopen(g_srvGuardPath, "r"); if (fg) { fclose(fg); g_srvState = 2; LOG("server entry disabled (crash guard)"); } }
    }
    if (g_srvState != 1) return;
    g_srvDirty = 0;
    if (g_srvGuardPath[0]) { FILE* fg = fopen(g_srvGuardPath, "w"); if (fg) fclose(fg); }
    char path[460];
    snprintf(path, sizeof path, "%s/external_servers.txt", g_extDir);
    int id = -1, port = 0; char name[64], host[160]; name[0] = 0; host[0] = 0;
    bool found = srvFindOurs(path, &id, name, sizeof name, host, sizeof host, &port);
    if (found) g_srvId = id;
    if (!found) {
        g_srvId = -1;
        ext_addServer(g_extFile, makeStr(g_srvName), makeStr(g_srvHost), g_srvPort);   // also saves the file
        if (srvFindOurs(path, &id, name, sizeof name, host, sizeof host, &port)) g_srvId = id;
        srvLog("entry added: %s %s:%d (id %d)", g_srvName, g_srvHost, g_srvPort, (int)g_srvId);
    } else if ((strcmp(name, g_srvName) != 0 || strcmp(host, g_srvHost) != 0 || port != g_srvPort) && ext_editServer) {
        ext_editServer(g_extFile, id, makeStr(g_srvName), makeStr(g_srvHost), g_srvPort);
        ext_save(g_extFile);
        srvLog("entry updated: %s %s:%d", g_srvName, g_srvHost, g_srvPort);
    }
    srvWriteCache(g_srvName, g_srvHost, g_srvPort, g_srvId);
    if (g_srvGuardPath[0]) remove(g_srvGuardPath);
}
static void (*orig_extCtor)(void*, const void*) = nullptr;
static void my_extCtor(void* self, const void* dirStr) {              // ExternalServerFile::ExternalServerFile(std::string const& dir)
    const char* d = dirStr ? *(const char* const*)dirStr : nullptr;
    if (d && strlen(d) < sizeof g_extDir) snprintf(g_extDir, sizeof g_extDir, "%s", d);
    if (g_extDir[0]) {
        srvLog("ctor hook ran, dir=%s wanted: %s %s:%d", g_extDir, g_srvName, g_srvHost, g_srvPort);
        srvPatchFile();
    }
    orig_extCtor(self, dirStr);
    g_extFile = self; g_extLoaded = false;
}
static void (*orig_extRemove)(void*, int) = nullptr;
static void my_extRemove(void* self, int id) {                         // ExternalServerFile::removeServer(int id): our entry cannot be deleted
    if (g_srvId >= 0 && id == g_srvId) { srvLog("remove blocked (id %d)", id); return; }
    orig_extRemove(self, id);
    if (g_extLoaded) { g_srvDirty = 1; srvEnsure(); }                  // safety net: if our entry went anyway (the id was an index), put it back
}
static void (*orig_extLoad)(void*) = nullptr;
static void my_extLoad(void* self) {                                   // ExternalServerFile::load(): the list is in memory afterwards
    orig_extLoad(self);
    g_extFile = self; g_extLoaded = true; g_srvDirty = 1;
    srvLog("load hook ran");
    srvStartFetch();
    srvEnsure();
}

static void (*orig_update)(void*) = nullptr;
static void lobbyRun(void* client);
static void my_update(void* client) {
    g_client = client;
    g_frame++;
    g_localPlayer = client_getLocalPlayer ? client_getLocalPlayer(client) : nullptr;
    lobbyRun(client);

    static long long t0 = 0, tPrev = 0;
    static int n = 0;
    long long now = nowMs();
    n++;
    if (t0 == 0) t0 = now;
    if (now - t0 >= 500) { g_fps = (int)(n * 1000LL / (now - t0)); n = 0; t0 = now; }
    float dt = tPrev ? (now - tPrev) / 1000.f : 0.f;
    tPrev = now;
    if (dt > 0.2f) dt = 0.2f;

    if (g_frame - g_lastOptFrame > 10) {
        g_optPage = false; g_ctrlPage = false; g_setNative = false; g_kbOpen = false; g_synKind = 0;
        if (g_setDirty) { g_setDirty = false; void* so = client_getOptions(client); if (so && opt_save) opt_save(so); }   // keep the changes after a restart
    }
    setApply(client);
    synthRun();

    if (g_fpsApply) { g_fpsApply = false; applyFrameRate(); }
    if (g_ctrlMode == 3 && g_localPlayer && entity_getRotation && entity_setRot) {
        static float pr[2] = {0.f, 0.f}, sumDx = 0.f, sumDy = 0.f, sumYaw = 0.f, sumPit = 0.f;
        static bool havePr = false;
        static int calFrames = 0;
        int yi = g_yawIdx & 1, pi = 1 - yi;
        float cr[2] = {0.f, 0.f};
        entity_getRotation(cr, g_localPlayer);
        bool manual = false;
        if (havePr) {
            float dyaw = cr[yi] - pr[yi];
            while (dyaw > 180.f) dyaw -= 360.f;
            while (dyaw < -180.f) dyaw += 360.f;
            sumDx += g_natDx; sumDy += g_natDy; sumYaw += dyaw; sumPit += cr[pi] - pr[pi];
            if (++calFrames >= 90) {                                  // every 1.5 s: is there a clear swipe to learn from?
                if (fabsf(sumDx) > 120.f) { float k = sumYaw / sumDx; if (fabsf(k) > 0.02f && fabsf(k) < 3.f) { g_kYaw = k; g_kYawOk = true; } }
                if (fabsf(sumDy) > 120.f) { float k = sumPit / sumDy; if (fabsf(k) > 0.02f && fabsf(k) < 3.f) { g_kPitch = k; g_kPitchOk = true; } }
                sumDx = sumDy = sumYaw = sumPit = 0.f; calFrames = 0;
            }
        }
        g_natDx = g_natDy = 0.f;
        if ((fabsf(g_holdDx) > 0.01f || fabsf(g_holdDy) > 0.01f) && g_kYawOk && g_kPitchOk) {
            cr[yi] += g_kYaw * g_holdDx;
            cr[pi] += g_kPitch * g_holdDy;
            if (cr[pi] > 90.f) cr[pi] = 90.f;
            if (cr[pi] < -90.f) cr[pi] = -90.f;
            entity_setRot(g_localPlayer, cr);
            manual = true;
        }
        g_holdDx = g_holdDy = 0.f;
        if (manual) { sumDx = sumDy = sumYaw = sumPit = 0.f; calFrames = 0; }   // do not learn from our own turning
        pr[0] = cr[0]; pr[1] = cr[1]; havePr = true;
    }
    if (g_boostApply) {                                              // FPS boost option changed
        g_boostApply = false;
        void* o = client_getOptions(client);
        static bool saved = false;
        static bool origGfx = true, origSky = true;
        static int origVd = 10;
        if (o && opt_setFancyGfx && opt_getFancyGfx && opt_setFancySky && opt_getFancySky && opt_setViewDist && opt_getViewDist) {
            if (!saved) { origGfx = opt_getFancyGfx(o); origSky = opt_getFancySky(o); origVd = opt_getViewDist(o); saved = true; }
            int newVd = origVd;
            if (g_boost == 0) { opt_setFancyGfx(o, origGfx); opt_setFancySky(o, origSky); opt_setViewDist(o, origVd); }
            else {
                opt_setFancyGfx(o, false); opt_setFancySky(o, false);
                int vd = g_boost == 1 ? 8 : 5;
                newVd = origVd < vd ? origVd : vd;
                opt_setViewDist(o, newVd);
            }
            g_vdPending = newVd;                                     // applied below as soon as the world is drawn again (the Options screen hides it)
            // no chat message here: the Options row already shows OFF / ON / MAX
        }
    }
    if (g_vdPending >= 0 && g_frame - g_lrFrame <= 3 && g_localPlayer && g_levelRenderer && lp_requestRadius && lr_onViewRadius) {
        // Setting the option alone only changes the saved number. The renderer reads the player's chunk radius and
        // rebuilds its render grid in LevelRenderer::onViewRadiusChanged, so call the same two steps the game uses.
        // Crash guard: if the game dies inside this call, lp_vd.guard stays and the live refresh stays off next time.
        static int vdState = 0;                                      // 0 = not checked, 1 = allowed, 2 = disabled by the guard
        if (vdState == 0) {
            vdState = 1;
            if (g_vdGuardPath[0]) { FILE* fg = fopen(g_vdGuardPath, "r"); if (fg) { fclose(fg); vdState = 2; LOG("live view distance disabled (crash guard)"); } }
        }
        int vd = g_vdPending; g_vdPending = -1;
        if (vdState == 1) {
            if (g_vdGuardPath[0]) { FILE* fg = fopen(g_vdGuardPath, "w"); if (fg) fclose(fg); }
            lp_requestRadius(g_localPlayer, vd);
            lr_onViewRadius(g_levelRenderer, true);
            if (g_vdGuardPath[0]) remove(g_vdGuardPath);
        }
    }
    // Touch Controls: apply a preset chosen on the page, safety release, press / release edges
    int ap = __atomic_exchange_n(&g_ctrlApply, 0, __ATOMIC_ACQ_REL);
    if (ap > 0) {
        int m = ap - 1;
        static const int GFX[6] = {B_ATTACK, B_PLACE, B_JUMP, B_SNEAK, B_BREAK, B_AUTOSPR};
        for (int k = 0; k < 6; k++) {
            int i = GFX[k];
            bool want = false;
            if (m == 1) want = (i == B_JUMP || i == B_SNEAK || i == B_AUTOSPR);
            else if (m == 3) want = (i != B_BREAK);
            g_btnOn[i] = want;
        }
        g_btnOn[B_JOY] = (m == 1 || m == 3);
        g_ctrlMode = m;
        g_holdMask = 0; g_dpadMask = 0; g_joyX = 0.f; g_joyY = 0.f;
        g_yaFwd = 0; g_xaRight = 0; g_calF = 0.f; g_calS = 0.f;      // learn the directions again
        g_cfgDirty = true;
    }
    {   // learn which way the move input really moves the player (compares real movement with the look direction)
        static float lastX = 0.f, lastZ = 0.f;
        static bool haveLast = false;
        float cy = g_cmdYa, cx = g_cmdXa;
        bool driving = (fabsf(cy) > 0.5f || fabsf(cx) > 0.5f) && (g_yaFwd == 0 || g_xaRight == 0);
        if (driving && g_localPlayer && entity_getPos && entity_getRotation) {
            const float* p = entity_getPos(g_localPlayer);
            float rot[2] = {0.f, 0.f};
            entity_getRotation(rot, g_localPlayer);
            if (p) {
                if (haveLast) {
                    float dx = p[0] - lastX, dz = p[2] - lastZ;
                    if (dx * dx + dz * dz < 4.f) {
                        float yaw = rot[g_yawIdx & 1] * 0.0174532925f;
                        float fwx = -sinf(yaw), fwz = cosf(yaw);       // forward on the ground
                        float rtx = -cosf(yaw), rtz = -sinf(yaw);      // right
                        if (fabsf(cy) > 0.5f) g_calF += (dx * fwx + dz * fwz) * (cy > 0.f ? 1.f : -1.f);
                        if (fabsf(cx) > 0.5f) g_calS += (dx * rtx + dz * rtz) * (cx > 0.f ? 1.f : -1.f);
                    }
                }
                lastX = p[0]; lastZ = p[2]; haveLast = true;
            }
        } else haveLast = false;
        if (g_yaFwd == 0 && fabsf(g_calF) > 1.2f) { g_yaFwd = g_calF > 0.f ? 1 : -1; g_cfgDirty = true; }
        if (g_xaRight == 0 && fabsf(g_calS) > 1.2f) { g_xaRight = g_calS > 0.f ? 1 : -1; g_cfgDirty = true; }
    }
    {
        static unsigned prevHold = 0;
        static bool sneakWas = false;
        if (g_frame - g_lastHudFrame > 5 || g_editMode || !g_localPlayer) {   // no HUD (menu, edit, no world): nothing may stay pressed
            g_holdMask = 0; g_dpadMask = 0; g_joyX = 0.f; g_joyY = 0.f;
            for (int s = 0; s < 16; s++) { g_holdBtn[s] = -1; g_dpadCell[s] = -1; }
        }
        unsigned hm = g_holdMask, ch = hm ^ prevHold;
        static long long atkNext = 0, plcNext = 0;
        long long tnow = nowMs();
        if ((ch >> B_ATTACK) & 1u) {                                  // sword: tap = attack, hold = keep breaking / keep hitting
            if ((hm >> B_ATTACK) & 1u) { pressAttack(client); atkNext = tnow + 60; }
            else if (mc_attackRelease) mc_attackRelease(client);
        }
        // Holding the sword never repeats hits on a mob / player (that would be an auto-clicker = cheat): one tap = one hit.
        // Holding on a block keeps breaking it, that is the game's own hold-to-destroy.
        if ((ch >> B_PLACE) & 1u) {                                   // crosshair: one tap = one block, quick taps = quick blocks
            if ((hm >> B_PLACE) & 1u) { pressPlace(client); plcNext = tnow + 70; }
            else if (mc_placeRelease) mc_placeRelease(client);
        } else if (((hm >> B_PLACE) & 1u) && tnow >= plcNext) {
            if (hitType() == 0) { if (mc_placeRelease) mc_placeRelease(client); pressPlace(client); }      // a block: place the next one while you turn
            plcNext = tnow + 70;
        }
        prevHold = hm;
        bool sn = ((hm >> B_SNEAK) & 1u) || ((g_dpadMask >> 4) & 1u);
        if (sn != sneakWas && g_localPlayer && lp_setSneaking) lp_setSneaking(g_localPlayer, sn);
        sneakWas = sn;
    }

    unsigned m2 = __atomic_exchange_n(&g_pending2, 0u, __ATOMIC_ACQ_REL);
    for (int i = 0; i < B_COUNT; i++)
        if ((m2 & (1u << i)) && isButtonFeature(i)) { g_btnOn[i] = !g_btnOn[i]; g_cfgDirty = true; }

    unsigned m = __atomic_exchange_n(&g_pending, 0u, __ATOMIC_ACQ_REL);
    for (int i = 0; m; i++, m >>= 1)
        if (m & 1) runAction(i, client);

    static long long cfgMs = 0;
    if (g_cfgDirty && now - cfgMs > 1000) { cfgMs = now; g_cfgDirty = false; cfgSave(); }

    g_on[B_EDIT] = g_editMode;
    g_on[B_KEEPINV] = true;                      // always on
    g_on[B_CMDS] = true;

    static int queueShown = 0;
    if (g_msgQueued > 0) {                                          // print queued answer lines (outside addMessage)
        if (queueShown < g_msgQueued) localMsg(g_msgQueue[queueShown++]);
        if (queueShown >= g_msgQueued) { g_msgQueued = 0; queueShown = 0; }
    } else queueShown = 0;

    static long long nameMs = 0;
    static bool namesWereOn = false;
    if (g_localPlayer && now - nameMs > 2000) {                      // Player Names: your own real name as name tag
        nameMs = now;
        if (g_on[B_NAMES]) {
            void* o = client_getOptions(client);
            const void* un = o ? getOwnName(o) : nullptr;
            if (un && entity_setNameTag) {
                entity_setNameTag(g_localPlayer, un);
                if (entity_setNameTagVisible) entity_setNameTagVisible(g_localPlayer, true);
            }
            namesWereOn = true;
        } else if (namesWereOn) {
            namesWereOn = false;
            if (entity_setNameTagVisible) entity_setNameTagVisible(g_localPlayer, false);
            if (entity_setNameTag) { const void* e = makeStr(""); if (e) entity_setNameTag(g_localPlayer, e); }
        }
    }

    static void* lastPlayer = nullptr;
    static int lastPlayerFrame = 0;
    if (g_localPlayer != lastPlayer) {                              // new world
        lastPlayer = g_localPlayer; g_timeLock = -1; lastPlayerFrame = g_frame;
    }
    if (g_localPlayer && g_nativeTriedFor != g_localPlayer && !g_nativeCmdDisabled &&
        g_frame - lastPlayerFrame > 180 && isLocalWorld()) {       // 3 s after the world appeared
        g_nativeTriedFor = g_localPlayer;
        registerNativeCommands(client);
    }
    if (g_timeLock >= 0 && g_localPlayer && entity_getLevel && level_setTime) {
        void* lv = entity_getLevel(g_localPlayer);
        if (lv) level_setTime(lv, g_timeLock);
    }

    if (g_freecam) {
        void* p = client_getLocalPlayer ? client_getLocalPlayer(client) : nullptr;
        if (!p) setFreecam(false, client, client_getOptions(client));   // left the world
        else {
            g_player = p;
            if (mob_isSneaking && mob_isSneaking(p)) g_camOff.y -= FC_VERT_SPEED * dt;   // sneak = down
            fcClamp();
        }
    }

    if (g_on[B_AUTOSPR] && client_getLocalPlayer && player_setSprinting) {
        void* p = client_getLocalPlayer(client);
        if (p) player_setSprinting(p, true);
    }

    srvEnsure();                                                   // a new address from the web is written into the server list
    orig_update(client);
}

// The hotbar is drawn by the HUD pass every frame, so drawing from here
// uses the right 2D state (the same one hearts/armor use).
static void (*orig_hotbar)(void*, void*, void*, int, void*) = nullptr;
static void my_hotbar(void* self, void* client, void* ctrl, int a, void* area) {
    orig_hotbar(self, client, ctrl, a, area);
    if (!client) return;
    g_client = client;
    g_lastHudFrame = g_frame;
    drawOverlay(client);
    glFlushQuads();
}

static void (*orig_feed)(char, char, short, short, int) = nullptr;
static bool g_cap[16];            // pointer ids whose events we swallow (they started on one of our buttons)
static int g_capFrame[16];
static int g_drag[16];            // in-game button being dragged by this pointer (edit mode), -1 = none
static float g_grabX[16], g_grabY[16];
static bool g_tapOn[16], g_tapMoved[16];       // Options tile press being tracked (tap or scroll drag)
static int g_tapRow[16], g_tapScroll[16];
static float g_tapY[16];
static unsigned char g_sMode[16];              // new settings screen: 1 = tap / scroll, 2 = dragging a slider
static int g_sRow[16];                         // S_ITEMS index the pointer started on (-1 = none)

static void releaseHold(int s) {
    int i = g_holdBtn[s];
    if (i == B_JOY) {
        g_joyX = 0.f; g_joyY = 0.f;
    } else if (i >= 0) {
        __atomic_and_fetch(&g_holdMask, ~(1u << i), __ATOMIC_ACQ_REL);
    }
    g_holdBtn[s] = -1;
}
static void joyUpdate(float gx, float gy) {
    int bx, by, bw, bh;
    if (!inGameRect(B_JOY, &bx, &by, &bw, &bh)) return;
    float r = bw * 0.5f;
    float dx = (gx - (bx + r)) / (r * 0.8f), dy = (gy - (by + r)) / (r * 0.8f);
    float len = __builtin_sqrtf(dx * dx + dy * dy);
    if (len > 1.f) { dx /= len; dy /= len; len = 1.f; }
    if (len < 0.14f) { dx = 0.f; dy = 0.f; }                       // dead zone
    g_joyX = dx; g_joyY = dy;
}
// Opens the game's own Texture Packs / Xbox sign in / Keyboard layout screens: taps the real (hidden) button for us.
static void synthTap(float gx, float gy, bool down) {
    float inv = invScale();
    if (inv <= 0.f || !orig_feed) return;
    orig_feed(1, down ? 1 : 0, (short)(gx / inv), (short)(gy / inv), 9);
}
static void synthRun() {
    if (!g_synKind) return;
    if (g_frame - g_lastOptFrame > 3) { g_synKind = 0; return; }   // not on the Options screen any more
    if (g_synTimer > 0) { g_synTimer--; return; }
    float W = g_scrRealW > 0 ? (float)g_scrRealW : g_optW;          // the game's own buttons sit at the REAL screen width
    float tabY = g_synKind == 3 ? 133.f : 104.f;                   // native tab icon: Controls or Game
    float tx = g_synKind == 1 ? W - 33.f : g_synKind == 2 ? W - 32.f : W - 40.f;
    float ty = g_synKind == 1 ? 158.5f : g_synKind == 2 ? 68.5f : 208.5f;
    switch (g_synStage) {
    case 0: synthTap(18.f, tabY, true);  g_synTimer = 3; g_synStage = 1; break;
    case 1: synthTap(18.f, tabY, false); g_synTimer = 8; g_synStage = 2; break;
    case 2: synthTap(tx, ty, true);      g_synTimer = 3; g_synStage = 3; break;
    default: synthTap(tx, ty, false);    g_synKind = 0; g_synStage = 0; break;
    }
}
// first touch on the settings screen: returns true when it was ours (the pointer is then captured)
static bool setPress(int s, float gx, float gy) {
    auto grab = [&](int mode, int row) {
        g_cap[s] = true; g_capFrame[s] = g_frame; g_drag[s] = -1;
        g_sMode[s] = (unsigned char)mode; g_sRow[s] = row;
        g_tapY[s] = gy; g_tapScroll[s] = g_setScroll; g_tapMoved[s] = false; g_tapOn[s] = false;
    };
    g_setNative = false;
    if (gy < OPT_CY0) return false;                            // the game's own header (Back button)
    if (g_kbOpen) { kbPress(gx, gy); grab(1, -1); return true; }   // name keyboard
    if (g_ctrlPage) return false;                              // Touch Controls page: old handler
    if (gx < ST_CX0 - 4) {                                     // sidebar
        for (int p = 0; p < 5; p++) {
            int i = S_SBORDER[p];
            int ty = S_SBY0 + p * (S_SBH + S_SBGAP);
            if (gx >= S_SBX0 && gx < S_SBX1 && gy >= ty && gy < ty + S_SBH) {
                g_setTab = i; g_setScroll = 0; g_optScroll = 0; g_optPage = (i == 3);
                clickSnd();
                break;
            }
        }
        grab(1, -1);
        return true;
    }
    if (g_setTab == 3) return false;                           // LegendPro tiles: old handler
    if (g_setTab == 4) { profilePress(gx, gy); grab(1, -1); return true; }
    STile tl[24];
    int smax = 0, n = setBuild(g_setTab, tl, &smax);
    for (int k = 0; k < n; k++) {
        int y0 = tl[k].y0 - g_setScroll, y1 = tl[k].y1 - g_setScroll;
        if (gx < tl[k].x0 || gx >= tl[k].x1 || gy < y0 || gy >= y1 || gy < ST_VIS0 || gy >= ST_VIS1) continue;
        int item = tl[k].item;
        if (S_ITEMS[item].kind == SK_HDR) continue;
        if (S_ITEMS[item].kind == SK_SLD || S_ITEMS[item].kind == SK_STP) {
            if (gy >= y0 + 13 && gx >= tl[k].x0 + ST_BX_OFF - 8) { grab(2, item); clickSnd(); setSliderTo(item, gx); return true; }
            grab(1, -1);
            return true;
        }
        grab(1, item);
        return true;
    }
    grab(1, -1);                                               // empty area: swallow, drag scrolls
    return true;
}
static bool hookSym(void* game, const char* name, void* repl, void** orig, bool required);
// ============================ custom lobby (main menu) ============================
// The game's start screen (JSON "start_screen") is covered by our own lobby: night sky, blocky hills, LegendPro logo,
// profile pill and a bar with Play / Options / Skin / Language. Drawn after ScreenView::render while the top screen is
// "start_screen"; touches on it are swallowed and the four buttons call the same ScreenChooser functions the game's own
// menu buttons call (MinecraftScreenModel::navigateTo*Screen -> ScreenChooser::push*Screen).
// Safety: a crash guard file (lp_lobby.guard) turns the lobby off for the next start when the game dies while it draws
// for the first time; then the game's normal start screen is shown.
static void* (*lb_getChooser)(void*) = nullptr;                   // MinecraftClient::getScreenChooser() const
static void  (*lb_pushPlay)(void*, bool) = nullptr;               // ScreenChooser::pushLocalPlayScreen(bool)   (what navigateToPlayScreen calls with false)
static void  (*lb_pushOptions)(void*, bool, int) = nullptr;       // ScreenChooser::pushOptionsScreen(bool, int)
static void  (*lb_pushSkin)(void*) = nullptr;                     // ScreenChooser::pushSkinPickerScreen()
static void  (*lb_pushLang)(void*) = nullptr;                     // ScreenChooser::pushLanguageScreen()
static void  (*lb_svName)(void*, void*) = nullptr;                // std::string ScreenView::getScreenName() (sret): name of the screen a ScreenView shows
static void  (*lb_strDtor)(void*) = nullptr;                      // std::string::~string (releases the COW string again)
static void  (*orig_svSetup)(void*, void*) = nullptr;             // ScreenView::setupAndRender(UIScreenContext&): runs between BaseScreen::setupForRendering and cleanupForRendering

static char g_lbGuardPath[300] = "";
static bool g_lbDisabled = false;
static bool g_lbReady = false;
static volatile bool g_lbIsStart = false;                         // the top screen is the start screen
static volatile long long g_lbDrawMs = 0;                         // last time the lobby was drawn
static volatile int g_lbPend = 0;                                 // 1..4 = button tapped (handled in my_update)
static volatile int g_lbPressIdx = -1;
static volatile long long g_lbPressMs = 0;
static int g_lbFrames = 0;
static bool g_lbGuardCleared = false;

// Lobby look = the "Lobby 2" mockup: dark night sky with many stars, moon, pine trees, a skin figure in the middle,
// gold LEGENDPRO logo, dark bottom bar with four equal buttons (Play gold, Options / Skin / Language navy with blue border).
static const Color LB_SKY_T = {0.020f, 0.020f, 0.100f, 1.f};
static const Color LB_SKY_B = {0.120f, 0.160f, 0.350f, 1.f};
static const Color LB_HILL_F = {0.050f, 0.070f, 0.160f, 1.f};
static const Color LB_HILL_N = {0.025f, 0.035f, 0.085f, 1.f};
static const Color LB_STAR[3] = {{1.f, 1.f, 1.f, 1.f}, {0.75f, 0.82f, 1.f, 1.f}, {0.50f, 0.56f, 0.80f, 1.f}};
static const Color LB_MOON  = {0.93f, 0.93f, 0.82f, 1.f};
static const Color LB_MOON2 = {0.76f, 0.76f, 0.66f, 1.f};
static const Color LB_TRAIL[4] = {{1.f, 1.f, 1.f, 0.95f}, {0.80f, 0.90f, 1.f, 0.70f}, {0.60f, 0.75f, 1.f, 0.45f}, {0.50f, 0.60f, 1.f, 0.20f}};
static const Color LB_LG[3] = {{1.00f, 0.84f, 0.12f, 1.f}, {1.00f, 0.93f, 0.50f, 1.f}, {1.00f, 1.00f, 0.90f, 1.f}};   // logo gold, shimmer levels
static const Color LB_LSH   = {0.42f, 0.18f, 0.00f, 1.f};                                                           // logo shadow (dark orange-brown)
static const Color LB_WHITE = {1.f, 1.f, 1.f, 1.f};
static const Color LB_TSH   = {0.f, 0.f, 0.f, 0.85f};
static const Color LB_BAR   = {0.02f, 0.03f, 0.08f, 0.92f};
static const Color LB_BARLN = {0.28f, 0.34f, 0.62f, 1.f};
static const Color LB_PILL  = {0.03f, 0.04f, 0.10f, 0.88f};
static const Color LB_DARK  = {0.00f, 0.00f, 0.00f, 0.80f};
static const Color LB_RINGG = {1.00f, 0.84f, 0.20f, 1.f};
static const Color LB_BDP[3] = {{0.38f, 0.50f, 0.85f, 1.f}, {0.45f, 0.58f, 0.92f, 1.f}, {0.62f, 0.74f, 1.00f, 1.f}};
static const Color LB_FLASH[3] = {{1.f, 1.f, 1.f, 0.32f}, {1.f, 1.f, 1.f, 0.20f}, {1.f, 1.f, 1.f, 0.10f}};
static const Color LB_PINE3 = {0.06f, 0.23f, 0.17f, 1.f};
static const Color LB_MNT   = {0.070f, 0.090f, 0.200f, 1.f};
static const Color LB_HALO[3] = {{0.90f, 0.90f, 0.80f, 0.05f}, {0.90f, 0.90f, 0.80f, 0.09f}, {0.90f, 0.90f, 0.80f, 0.14f}};
static const Color LB_AUR0[2] = {{0.20f, 1.00f, 0.70f, 0.f}, {0.70f, 0.40f, 1.00f, 0.f}};
static const Color LB_AUR[2][3] = {{{0.20f, 1.00f, 0.70f, 0.04f}, {0.20f, 1.00f, 0.70f, 0.08f}, {0.20f, 1.00f, 0.70f, 0.12f}},
                                   {{0.70f, 0.40f, 1.00f, 0.04f}, {0.70f, 0.40f, 1.00f, 0.08f}, {0.70f, 0.40f, 1.00f, 0.12f}}};
static const Color LB_SPK[2] = {{0.70f, 0.80f, 1.00f, 0.55f}, {1.00f, 1.00f, 1.00f, 0.90f}};
static const Color LB_FLY[2] = {{0.85f, 1.00f, 0.35f, 0.85f}, {1.00f, 1.00f, 0.75f, 1.00f}};
static const Color LB_LEAF  = {0.20f, 0.60f, 0.30f, 0.9f};
// buttons: gradient faces (top / bottom, pressed top / bottom), border pulse of Play, edges, shine
static const Color LB_BT[4]  = {{0.88f, 0.64f, 0.12f, 1.f}, {0.17f, 0.20f, 0.35f, 1.f}, {0.17f, 0.20f, 0.35f, 1.f}, {0.17f, 0.20f, 0.35f, 1.f}};
static const Color LB_BB[4]  = {{0.66f, 0.45f, 0.04f, 1.f}, {0.09f, 0.11f, 0.21f, 1.f}, {0.09f, 0.11f, 0.21f, 1.f}, {0.09f, 0.11f, 0.21f, 1.f}};
static const Color LB_BPT[4] = {{0.97f, 0.76f, 0.24f, 1.f}, {0.27f, 0.32f, 0.56f, 1.f}, {0.27f, 0.32f, 0.56f, 1.f}, {0.27f, 0.32f, 0.56f, 1.f}};
static const Color LB_BPB[4] = {{0.80f, 0.58f, 0.10f, 1.f}, {0.16f, 0.19f, 0.40f, 1.f}, {0.16f, 0.19f, 0.40f, 1.f}, {0.16f, 0.19f, 0.40f, 1.f}};
static const Color LB_PB3[3] = {{0.90f, 0.78f, 0.38f, 1.f}, {1.00f, 0.90f, 0.47f, 1.f}, {1.00f, 0.98f, 0.72f, 1.f}};
static const Color LB_HL2   = {1.f, 1.f, 1.f, 0.16f};
static const Color LB_SH2   = {0.f, 0.f, 0.f, 0.28f};
static const Color LB_SHINE = {1.f, 1.f, 1.f, 0.14f};
static const Color LB_TRUNK = {0.09f, 0.07f, 0.05f, 1.f};
static const Color LB_PINE  = {0.03f, 0.12f, 0.10f, 1.f};
static const Color LB_PINE2 = {0.04f, 0.16f, 0.13f, 1.f};
// buttons (index 0 = Play)
static const Color LB_BD[4] = {{1.00f, 0.90f, 0.47f, 1.f}, {0.43f, 0.55f, 0.90f, 1.f}, {0.43f, 0.55f, 0.90f, 1.f}, {0.43f, 0.55f, 0.90f, 1.f}};

static volatile int g_lbW = 515, g_lbH = 240;                      // real screen size in GUI units (set while drawing)
static int g_lbR[4][4];                                            // button rectangles x0,y0,x1,y1 (GUI units)
static int g_lbBarY = 0;

// Same method as the Options page (GuiData / platform height, then the GL viewport aspect gives the exact width).
// Uses its own glGetIntegerv pointer so it does not depend on the optional GL layer. The values are kept for the debug line.
static void (*lb_glGet)(unsigned, int*) = nullptr;
static int g_lbDbg[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};          // gd w,h  vp x,y,w,h  platform w,h
static void lbSize(void* client) {
    if (!client_getGuiData || !gui_getScreenW) return;
    void* gd = client_getGuiData(client);
    float gw = gd ? gui_getScreenW(gd) : 0.f;
    float gh = (gd && gui_getScreenH) ? gui_getScreenH(gd) : 0.f;
    float w = gw, h = gh;
    g_lbDbg[0] = (int)gw; g_lbDbg[1] = (int)gh;
    if (g_platSingleton && *g_platSingleton && plat_getH) {
        int ph = plat_getH(*g_platSingleton);
        int pw = plat_getW ? plat_getW(*g_platSingleton) : 0;
        g_lbDbg[8] = pw; g_lbDbg[9] = ph;
        float inv = invScale();
        float ch = (float)ph * inv;
        if (ph > 100 && ph < 9000 && inv > 0.0001f && inv < 2.f && ch > 60.f && ch < 3000.f) {
            if (gw > 100.f && gh > 60.f) {
                float d = ch > gh ? ch - gh : gh - ch;
                if (d > 1.5f) { h = ch; w = gw * ch / gh; }
            } else if (plat_getW) {
                if (pw > 200 && pw < 9000) { w = (float)pw * inv; h = ch; }
            }
        }
    }
    void (*getv)(unsigned, int*) = lb_glGet ? lb_glGet : p_glGetIntegerv;
    if (getv && h > 60.f) {
        int vp[4] = {0, 0, 0, 0};
        getv(0x0BA2, vp);                                           // GL_VIEWPORT
        g_lbDbg[2] = vp[0]; g_lbDbg[3] = vp[1]; g_lbDbg[4] = vp[2]; g_lbDbg[5] = vp[3];
        if (vp[2] > 200 && vp[3] > 100) {
            float wv = h * (float)vp[2] / (float)vp[3];
            if (wv > 100.f && wv < 3000.f) w = wv;
        }
    }
    if (w > 100.f && w < 3000.f) g_lbW = (int)w;
    if (h > 60.f && h < 3000.f) g_lbH = (int)h;
}

static void lbGeom() {
    int W = g_lbW, H = g_lbH;
    int barH = H * 24 / 100; if (barH < 50) barH = 50;
    g_lbBarY = H - barH;
    int bh = H * 15 / 100; if (bh < 34) bh = 34; if (bh > barH - 8) bh = barH - 8;
    int mg = W * 47 / 1000, gap = W * 23 / 1000;
    int bw = (W - 2 * mg - 3 * gap) / 4;
    int y0 = g_lbBarY + (barH - bh) / 2;
    for (int i = 0; i < 4; i++) {
        int x = mg + i * (bw + gap);
        g_lbR[i][0] = x; g_lbR[i][1] = y0; g_lbR[i][2] = x + bw; g_lbR[i][3] = y0 + bh;
    }
}
static int lbHit(float gx, float gy) {
    lbGeom();
    for (int i = 0; i < 4; i++)
        if (gx >= g_lbR[i][0] && gx < g_lbR[i][2] && gy >= g_lbR[i][1] && gy < g_lbR[i][3]) return i;
    return -1;
}
static inline bool lobbyShown() {
    return g_lbReady && g_lbIsStart && !g_localPlayer && nowMs() - g_lbDrawMs < 250;
}

// small flat white pixel icons (11 x 11 units), like the mockup. They move: the play triangle nudges forward, the options
// ring turns (cross ticks / diagonal ticks), the skin head nods, the globe's meridians sweep across.
static const char* const LB_ICO[3][11] = {
    {"##.........", "####.......", "######.....", "########...", "##########.", "###########", "##########.", "########...", "######.....", "####.......", "##........."},
    {".....#.....", ".....#.....", "...#####...", "..#.....#..", "..#.....#..", "###..#..###", "..#.....#..", "..#.....#..", "...#####...", ".....#.....", ".....#....."},
    {"#.........#", ".#.......#.", "...#####...", "..#.....#..", "..#.....#..", ".....#.....", "..#.....#..", "..#.....#..", "...#####...", ".#.......#.", "#.........#"},
};
static const char* const LB_GLOBE[11] = {"...#####...", ".##.....##.", ".#.......#.", "#.........#", "#.........#", "###########", "#.........#", "#.........#", ".#.......#.", ".##.....##.", "...#####..."};
static void lbRows(void* sr, const char* const* rows, int n, int x0, int y0, int yOff0, int yOffN) {
    for (int r = 0; r < n; r++) {
        const char* row = rows[r];
        int yo = r < yOffN ? yOff0 : 0;
        int c = 0;
        while (c < 11) {
            if (row[c] != '#') { c++; continue; }
            int e = c;
            while (e < 11 && row[e] == '#') e++;
            sr_fill(sr, x0 + c, y0 + r + yo, x0 + e, y0 + r + yo + 1, &LB_WHITE);
            c = e;
        }
    }
}
static void lbIcon(void* sr, int kind, int cx, int cy, long long t) {
    int x0 = cx - 5, y0 = cy - 5;
    if (kind == 0) {                                                // play: nudges forward and back
        static const int NUD[6] = {0, 1, 2, 2, 1, 0};
        lbRows(sr, LB_ICO[0], 11, x0 + NUD[(t / 220) % 6], y0, 0, 0);
    } else if (kind == 1) {                                         // options: ring "turns"
        lbRows(sr, LB_ICO[((t / 320) & 1) ? 2 : 1], 11, x0, y0, 0, 0);
    } else if (kind == 2) {                                         // skin: head nods (rows 0-3 move 1 unit down and up)
        static const char* const SK[11] = {"...#####...", "...#####...", "...#####...", "...#####...", "...........", ".#########.", ".#########.", ".#########.", ".#########.", ".#########.", ".#########."};
        lbRows(sr, SK, 11, x0, y0, ((t / 450) & 1) ? 1 : 0, 4);
    } else {                                                        // language: globe, two meridians sweep across
        lbRows(sr, LB_GLOBE, 11, x0, y0, 0, 0);
        int sw = (int)(__builtin_sinf((float)t * 0.004f) * 4.4f);
        for (int m = 0; m < 2; m++) {
            int dx = m == 0 ? sw : -sw;
            if (m == 1 && sw == 0) break;
            int a = dx < 0 ? -dx : dx;
            int hh = (int)__builtin_sqrtf((float)(30 - a * a));
            sr_fill(sr, x0 + 5 + dx, y0 + 5 - hh, x0 + 6 + dx, y0 + 5 + hh + 1, &LB_WHITE);
        }
    }
}

// the profile picture without the GL layer: every cell is the average of its block of the photo (clean, no aliasing),
// equal neighbours merged into one fill; a gold ring around it
static Color g_lbAvCell[48 * 48];
static int g_lbAvR = 0;
static unsigned g_lbAvSig = 0;
static bool lbAvFar(const Color& a, const Color& b) {
    float d = (a.r > b.r ? a.r - b.r : b.r - a.r) + (a.g > b.g ? a.g - b.g : b.g - a.g) + (a.b > b.b ? a.b - b.b : b.b - a.b);
    return d > 0.10f;
}
static void lbPhotoDisc(void* sr, int cx, int cy, int r) {
    if (r > 24) r = 24;
    if (r < 6) r = 6;
    int N = 2 * r;
    unsigned sig = 0;
    for (int i = 0; i < 96; i++) sig = sig * 31u + g_avRGB[(i * 7919) % (AV_T * AV_T * 3)];
    if (g_lbAvR != r || g_lbAvSig != sig) {
        for (int gy = 0; gy < N; gy++)
            for (int gx = 0; gx < N; gx++) {
                int xa = gx * AV_T / N, xb = (gx + 1) * AV_T / N, ya = gy * AV_T / N, yb = (gy + 1) * AV_T / N;
                int sr2 = 0, sg = 0, sb = 0, cnt = 0;
                for (int yy = ya; yy < yb; yy++)
                    for (int xx = xa; xx < xb; xx++) {
                        const unsigned char* p = g_avRGB + (yy * AV_T + xx) * 3;
                        sr2 += p[0]; sg += p[1]; sb += p[2]; cnt++;
                    }
                if (!cnt) cnt = 1;
                Color& c = g_lbAvCell[gy * N + gx];
                c.r = (float)sr2 / (255.f * (float)cnt); c.g = (float)sg / (255.f * (float)cnt); c.b = (float)sb / (255.f * (float)cnt); c.a = 1.f;
            }
        g_lbAvR = r; g_lbAvSig = sig;
    }
    discFill(sr, cx, cy, r + 2, &LB_RINGG, 2);
    for (int gy = 0; gy < N; gy++) {
        float dy = (float)gy + 0.5f - (float)r;
        float w2 = (float)(r * r) - dy * dy;
        if (w2 <= 0.f) continue;
        float hw = __builtin_sqrtf(w2);
        int gx0 = (int)((float)r - hw + 0.5f), gx1 = N - gx0;
        int run = gx0;
        for (int gx = gx0 + 1; gx <= gx1; gx++) {
            if (gx < gx1 && !lbAvFar(g_lbAvCell[gy * N + gx], g_lbAvCell[gy * N + run])) continue;
            sr_fill(sr, cx - r + run, cy - r + gy, cx - r + gx, cy - r + gy + 1, &g_lbAvCell[gy * N + run]);
            run = gx;
        }
    }
}

// a shooting star: starts at (sx,sy), flies to (ex,ey) in dur ms, repeats every period ms (off shifts the start)
static void lbShoot(void* sr, long long t, int period, int off, int dur, int sx, int sy, int ex, int ey) {
    int local = (int)((t + off) % period);
    if (local >= dur) return;
    float p = (float)local / (float)dur;
    int hx = sx + (int)((float)(ex - sx) * p), hy = sy + (int)((float)(ey - sy) * p);
    int stx = ex > sx ? -5 : 5;
    for (int k = 0; k < 4; k++) sr_fill(sr, hx + k * stx, hy - k * 3, hx + k * stx + 4, hy - k * 3 + 2, &LB_TRAIL[k]);
}

static void lbDraw(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;
    lbSize(client);
    lbGeom();
    int W = g_lbW, H = g_lbH;
    int WX = W + 60, HX = H + 20;                                   // past the right / bottom edge (clipped by the screen)
    long long t = nowMs();

    // sky
    if (sr_fillGradient) sr_fillGradient(sr, 0, 0, WX, HX, &LB_SKY_T, &LB_SKY_B);
    else sr_fill(sr, 0, 0, WX, HX, &LB_SKY_B);

    // aurora: two soft glowing bands that drift up and down and slowly pulse (full width, fading at top and bottom)
    if (sr_fillGradient) {
        for (int b = 0; b < 2; b++) {
            float ph = (float)t * 0.00035f + (float)b * 2.3f;
            int yc = H * (b ? 21 : 30) / 100 + (int)(__builtin_sinf(ph) * (float)H * 0.045f);
            int hh = H * 9 / 100;
            int lvl = (int)((__builtin_sinf((float)t * 0.0007f + (float)b * 1.7f) + 1.f) * 1.49f);
            sr_fillGradient(sr, 0, yc - hh, WX, yc, &LB_AUR0[b], &LB_AUR[b][lvl]);
            sr_fillGradient(sr, 0, yc, WX, yc + hh, &LB_AUR[b][lvl], &LB_AUR0[b]);
        }
    }

    // soft dark edges (vignette): five strips on each side, darker towards the edge
    {
        static const Color VG[5] = {{0.f, 0.f, 0.f, 0.34f}, {0.f, 0.f, 0.f, 0.24f}, {0.f, 0.f, 0.f, 0.15f}, {0.f, 0.f, 0.f, 0.08f}, {0.f, 0.f, 0.f, 0.04f}};
        int sw = W * 25 / 1000 + 1;
        for (int k = 0; k < 5; k++) {
            sr_fill(sr, k * sw, 0, (k + 1) * sw, HX, &VG[k]);
            sr_fill(sr, W - (k + 1) * sw, 0, W - k * sw, HX, &VG[k]);
        }
    }

    // many twinkling stars; every 30th one is a bright star with a pulsing sparkle cross
    unsigned int seed = 12345u;
    for (int i = 0; i < 220; i++) {
        seed = seed * 1103515245u + 12345u;
        int sx = (int)((seed >> 8) % 1000u) * W / 1000;
        seed = seed * 1103515245u + 12345u;
        int sy = (int)((seed >> 8) % 1000u) * (H * 62 / 100) / 1000;
        if (i % 30 == 0) {
            int arm = (int)((t / 260 + i) % 7);                     // 0..6
            arm = arm > 3 ? 6 - arm : arm;                          // 0,1,2,3,2,1,0
            sr_fill(sr, sx, sy, sx + 2, sy + 2, &LB_WHITE);
            if (arm > 0) {
                const Color* ac = arm >= 3 ? &LB_SPK[1] : &LB_SPK[0];
                sr_fill(sr, sx - arm, sy, sx, sy + 2, ac); sr_fill(sr, sx + 2, sy, sx + 2 + arm, sy + 2, ac);
                sr_fill(sr, sx, sy - arm, sx + 2, sy, ac); sr_fill(sr, sx, sy + 2, sx + 2, sy + 2 + arm, ac);
            }
            continue;
        }
        int ph = (int)((t / 330 + i * 3) % 9);
        if (ph == 0) continue;
        const Color* sc = ph <= 2 ? &LB_STAR[2] : &LB_STAR[i % 2];
        int sz = (i % 21 == 0) ? 2 : 1;
        sr_fill(sr, sx, sy, sx + sz, sy + sz, sc);
    }

    // two shooting stars (different directions and timing)
    lbShoot(sr, t, 5200, 0, 900, W * 18 / 100, H * 5 / 100, W * 62 / 100, H * 40 / 100);
    lbShoot(sr, t, 8300, 3100, 1000, W * 88 / 100, H * 8 / 100, W * 45 / 100, H * 38 / 100);

    // moon with a round pulsing halo
    int mx = W * 81 / 100, my = H * 17 / 100;
    {
        int hl = (int)((t / 500) % 4);
        hl = hl == 3 ? 1 : hl;                                      // 0,1,2,1
        discFill(sr, mx, my, 20, &LB_HALO[hl], 2);
        discFill(sr, mx, my, 12, &LB_MOON, 2);
        sr_fill(sr, mx + 3, my - 6, mx + 8, my - 1, &LB_MOON2);
        sr_fill(sr, mx - 6, my + 2, mx - 3, my + 5, &LB_MOON2);
    }

    // mountains (far), hills (middle), hills (near): equal heights merged into runs
    for (int layer = 0; layer < 3; layer++) {
        const int cw = layer == 0 ? 12 : 8;
        const int q = layer == 0 ? 4 : 2;
        static const int BASEP[3] = {24, 9, 4};
        static const float AMP[3] = {13.f, 6.f, 3.f};
        const Color* col = layer == 0 ? &LB_MNT : (layer == 1 ? &LB_HILL_F : &LB_HILL_N);
        int prevH = -1, runX = 0;
        for (int x = 0; x <= WX + cw; x += cw) {
            int i = x / cw;
            float f = layer == 0 ? (float)i * 0.21f + 4.f : (layer == 1 ? (float)i * 0.28f : (float)i * 0.40f + 2.f);
            int h = g_lbBarY - H * BASEP[layer] / 100 + (int)(__builtin_sinf(f) * AMP[layer] + __builtin_sinf(f * 2.3f + 1.f) * AMP[layer] * 0.5f);
            h = (h / q) * q;
            if (x > WX + cw - 1 || (prevH >= 0 && h != prevH)) {
                if (prevH >= 0) sr_fill(sr, runX, prevH, x, HX, col);
                runX = x;
            }
            prevH = h;
        }
    }

    // slim pine trees: the tiers sway in the wind and the needles rustle (a lighter shade runs through the tiers)
    {
        unsigned int ts = 777u;
        for (int i = 0; i < 15; i++) {
            ts = ts * 1103515245u + 12345u;
            int tx = 8 + (int)((ts >> 8) % 1000u) * (W - 16) / 1000;
            ts = ts * 1103515245u + 12345u;
            int th = 26 + (int)((ts >> 8) % 16u);                   // canopy height
            int gy = g_lbBarY;
            float sw = __builtin_sinf((float)t * 0.0016f + (float)i * 0.9f);
            int o1 = (int)(sw * 1.6f), o2 = (int)(sw * 2.6f);
            int rs = (int)((t / 420 + i * 5) % 6);
            sr_fill(sr, tx - 1, gy - 10, tx + 2, gy, &LB_TRUNK);
            sr_fill(sr, tx - 6, gy - 10 - th / 3, tx + 7, gy - 10, rs == 0 ? &LB_PINE3 : &LB_PINE);
            sr_fill(sr, tx - 4 + o1, gy - 10 - 2 * th / 3, tx + 5 + o1, gy - 10 - th / 3, rs == 2 ? &LB_PINE3 : &LB_PINE2);
            sr_fill(sr, tx - 2 + o2, gy - 10 - th, tx + 3 + o2, gy - 10 - 2 * th / 3, rs == 4 ? &LB_PINE3 : &LB_PINE);
        }
    }

    // falling leaves and fireflies between the trees
    {
        unsigned int fs = 4242u;
        int lh = g_lbBarY - H * 32 / 100 - 6;
        for (int i = 0; i < 7; i++) {
            fs = fs * 1103515245u + 12345u;
            int bx = (int)((fs >> 8) % 1000u) * W / 1000;
            int spd = 7 + (i % 3) * 4;
            int ly2 = H * 32 / 100 + (int)((t * spd / 1000 + i * 41) % (long long)lh);
            int lx2 = bx + (int)(__builtin_sinf((float)t * 0.0017f + (float)i * 1.3f) * 6.f);
            sr_fill(sr, lx2, ly2, lx2 + 2, ly2 + 1, &LB_LEAF);
        }
        for (int i = 0; i < 9; i++) {
            fs = fs * 1103515245u + 12345u;
            int bx = (int)((fs >> 8) % 1000u) * W / 1000;
            fs = fs * 1103515245u + 12345u;
            int by = g_lbBarY - 8 - (int)((fs >> 8) % 36u);
            int fx = bx + (int)(__builtin_sinf((float)t * 0.0011f + (float)i * 1.7f) * 7.f);
            int fy = by + (int)(__builtin_sinf((float)t * 0.0015f + (float)i * 2.3f) * 4.f);
            int bl = (int)((t / 230 + i * 7) % 8);
            if (bl >= 6) continue;                                  // blinks off
            sr_fill(sr, fx, fy, fx + 2, fy + 2, &LB_FLY[bl < 2 ? 1 : 0]);
        }
    }

    // gold LEGENDPRO logo with a dark orange shadow, a shimmer runs over the letters; white "- CLIENT -" under it
    int ly = H * 8 / 100;
    {
        const char* name = "LEGENDPRO";
        int sc = (W >= 380 && H >= 200) ? 4 : 3;
        int adv = 6 * sc, so = sc >= 4 ? 2 : 1;
        int total = 9 * adv - sc;
        int lx = (W - total) / 2;
        for (int k = 0; name[k]; k++) bigChar(sr, name[k], lx + k * adv + so, ly + so, sc, &LB_LSH);
        int phase = (int)((t / 110) % 16);
        for (int k = 0; name[k]; k++) {
            int d = phase - k;
            int lvl = d == 0 ? 2 : ((d == 1 || d == -1) ? 1 : 0);
            bigChar(sr, name[k], lx + k * adv, ly, sc, &LB_LG[lvl]);
        }
        int cy = ly + 7 * sc + 8;
        const char* cl = "CLIENT";
        int cs = 2, cadv = 6 * cs, ctot = 6 * cadv - cs;
        int cx0 = (W - ctot) / 2;
        for (int k = 0; cl[k]; k++) bigChar(sr, cl[k], cx0 + k * cadv, cy, cs, &LB_WHITE);
        sr_fill(sr, cx0 - 40, cy + 6, cx0 - 8, cy + 8, &LB_WHITE);
        sr_fill(sr, cx0 + ctot + 8, cy + 6, cx0 + ctot + 40, cy + 8, &LB_WHITE);
    }

    // bottom bar with the four buttons. Animations: they slide up one after another when the lobby appears, the navy ones
    // breathe (border glow), Play pulses and has a shine sweep, a tap flashes and presses the button in, icons move.
    sr_fill(sr, 0, g_lbBarY, WX, HX, &LB_BAR);
    static const char* const LBL[4] = {"PLAY", "Options", "Skin", "Language"};
    static long long s_lbFirst = 0;
    if (t - g_lbDrawMs > 500) s_lbFirst = t;                        // the lobby just (re)appeared: restart the entrance
    for (int i = 0; i < 4; i++) {
        float pe = (float)(t - s_lbFirst - i * 110) / 480.f;
        pe = pe < 0.f ? 0.f : (pe > 1.f ? 1.f : pe);
        float inv1 = 1.f - pe;
        int off = (int)(inv1 * inv1 * inv1 * 40.f);                  // ease-out: slides up from below
        int x0 = g_lbR[i][0], y0 = g_lbR[i][1] + off, x1 = g_lbR[i][2], y1 = g_lbR[i][3] + off;
        long long pa = t - g_lbPressMs;
        bool pr = g_lbPressIdx == i && pa < 160;
        int fl = (g_lbPressIdx == i && pa < 360) ? (int)(pa / 120) : -1;   // flash level 0..2
        const Color* bd = &LB_BD[i];
        if (i == 0) { int pl = (int)((t / 200) % 8); pl = pl > 4 ? 8 - pl : pl; bd = &LB_PB3[pl >= 3 ? 2 : (pl >= 1 ? 1 : 0)]; }
        else { int pl = (int)((__builtin_sinf((float)t * 0.003f + (float)i * 1.4f) + 1.f) * 1.49f); bd = &LB_BDP[pl > 2 ? 2 : pl]; }
        const Color* ft = pr ? &LB_BPT[i] : &LB_BT[i];
        const Color* fb = pr ? &LB_BPB[i] : &LB_BB[i];
        sr_fill(sr, x0, y0, x1, y1, bd);
        if (sr_fillGradient) sr_fillGradient(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft, fb);
        else sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft);
        sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y0 + 3, &LB_HL2);          // light top edge
        sr_fill(sr, x0 + 2, y1 - 3, x1 - 2, y1 - 2, &LB_SH2);          // dark bottom edge
        if (i == 0) {                                                  // shine sweep over Play every 3.2 s
            int bwid = x1 - x0 + 14;
            int sx = x0 - 6 + (int)((t % 3200) * bwid / 3200);
            int xa = sx > x0 + 2 ? sx : x0 + 2, xb = sx + 7 < x1 - 2 ? sx + 7 : x1 - 2;
            if (xa < xb) sr_fill(sr, xa, y0 + 3, xb, y1 - 3, &LB_SHINE);
        }
        if (fl >= 0 && fl < 3) sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, &LB_FLASH[fl]);   // tap flash
        int cyy = (y0 + y1) / 2 + (pr ? 1 : 0);                        // pressed in by one unit
        lbIcon(sr, i, x0 + 9 + (x1 - x0) * 11 / 100, cyy, t);
        int tw = (int)strlen(LBL[i]) * 53 / 10;
        int tx = x0 + (x1 - x0) * 60 / 100 - tw / 2;
        text(SL_LOBBY + 4 + i, sr, font, LBL[i], tx, cyy - 4, &LB_WHITE);
    }
    g_guiW = (float)g_lbW; g_guiH = (float)g_lbH;                     // the GL layer maps GUI units with these
    glFlushQuads();
}

// ============================ custom skin screen (carousel of the game's REAL skins) ============================
// Replaces the game's "Choose Skin" screen (ScreenView "skin_picker_screen") on the main menu. The list comes from the game's own
// skin packs (MinecraftScreenModel: types, packs, skins), every skin is drawn from its real texture (front view), swipe or tap
// the arrows, "Confirm Skin" selects it exactly like the game's own screen (setSelectedSkin), "From file" opens the game's own
// picture picker for a custom skin (showPickCustomSkinDialog). Own crash guard: lp_skin.guard.
static void*       (*sk_getRepo)(void*) = nullptr;                  // MinecraftClient::getSkinRepository() const
static const void* (*sk_packsByType)(void*, int) = nullptr;         // SkinRepository::getSkinPacksByType(type) const -> &std::vector<SkinPack*> (all packs, unfiltered)
static void        (*sk_setSkin)(void*, const void*, bool) = nullptr;               // SkinRepository::setSkin(Skin const&, bool addToRecent)
static void*       (*sk_getSelected)(void*) = nullptr;              // SkinRepository::getSelectedSkin() -> Skin&
static void*       (*sk_getDefault)(void*, int) = nullptr;          // SkinRepository::getDefaultSkin(DefaultSkin) const (0 = Standard_Custom)
static void        (*sk_setLastCustom)(void*, const void*) = nullptr;               // SkinRepository::setLastCustomSkin(Skin const&)
static void        (*sk_pickCustom)(void*, void*) = nullptr;        // SkinRepository::pickCustomSkin(std::function<void(PickCustomSkinResult)>) (function passed by address)
static bool        (*sk_premLocked)(const void*) = nullptr;         // Skin::premiumLocked() const
static const char* const* (*sk_skinName)(const void*) = nullptr;    // Skin::getName() const -> std::string const&
static const char* const* (*sk_packName)(const void*) = nullptr;    // SkinPack::getName() const -> std::string const&
static void        (*i18n_get)(void*, const void*) = nullptr;       // I18n::get(std::string const&) -> std::string (sret)
static void*       (*sk_skinsOf)(void*) = nullptr;                  // SkinPack::getSkins() const -> &std::vector<Skin> (Skin = 44 bytes)
static void*       (*sk_skinLoc)(void*) = nullptr;                  // Skin::getSkinLocation() const -> ResourceLocation const&
static void        (*res_loadTex)(void*, void*) = nullptr;          // Resource::loadTexture(ResourceLocation const&) -> TextureData (sret)
static void        (*td_dtor)(void*) = nullptr;                     // TextureData::~TextureData()
static void        (*mc_popScreen)(void*, int) = nullptr;           // MinecraftClient::popScreen(int)

static bool g_skReady = false, g_skDisabled = false;
static char g_skGuardPath[300] = "";
static int g_skFrames = 0;
static bool g_skGuardCleared = false;
static volatile long long g_skDrawMs = 0;
static volatile int g_skSel = 0, g_skAnimDir = 0;
static volatile long long g_skAnimMs = 0;
static volatile int g_skPend = 0;                                  // 1 = back, 2 = confirm, 3 = from file (handled in my_update)
static volatile int g_skPick = 0;                                  // result of the file picker + 1 (0 = nothing yet)
static volatile long long g_skToastMs = 0;
static volatile int g_skToast = 0;                                 // 0 none, 1 ok, 2 locked, 3 failed, 4 nothing picked
static volatile int g_skPressBtn = -1;
static volatile long long g_skPressMs = 0;
static bool g_skDown = false;
static float g_skDownX = 0.f, g_skDownY = 0.f, g_skLastX = 0.f;
static int g_skBtn[5][4];
#define SK_MAX 256
static const void* g_skPtr[SK_MAX];                                // the game's Skin objects (all skin packs, unfiltered)
static bool g_skLocked[SK_MAX];
static char g_skName[SK_MAX][26];
static char g_skPackNm[SK_MAX][26];
static int g_skN = 0;
static unsigned char g_skState[SK_MAX];                            // 0 not loaded, 1 loaded, 2 failed
static unsigned char g_skPix[SK_MAX][16 * 32 * 4];                 // front view of every loaded skin, RGBA, 16 x 32 voxels
static Color g_skDrawCol[5][16 * 32];                              // colours of the (up to 5) figures drawn this frame
static const Color SKC_GREY  = {0.30f, 0.32f, 0.38f, 1.f};
static const Color SKC_RING  = {1.00f, 0.84f, 0.16f, 1.f};
static const Color SKC_RING2 = {0.60f, 0.46f, 0.06f, 1.f};

// localised text of a game string (I18n::get) cleaned for our fonts; upper = capital letters for the big pixel font
static void skText(const char* const* key, char* out, int cap, bool upper) {
    out[0] = 0;
    if (!key || !*key || (uintptr_t)*key < 0x10000) return;
    const char* res = nullptr;
    if (i18n_get) i18n_get(&res, key);
    const char* src = (res && (uintptr_t)res > 0x10000 && *(const int*)(res - 12) > 0) ? res : *key;
    int len = *(const int*)(src - 12);
    if (src == *key && !(len > 0 && len < 200)) { if (i18n_get && lb_strDtor && res) lb_strDtor(&res); return; }
    if (len <= 0 || len > 200) { if (lb_strDtor && res) lb_strDtor(&res); return; }
    int start = 0;
    if (src == *key) for (int i = 0; i < len; i++) if (src[i] == '.') start = i + 1;       // no translation: "skins.custom" -> "custom"
    int k = 0;
    for (int i = start; i < len && k < cap - 1; i++) {
        char ch = src[i];
        if (upper && ch >= 'a' && ch <= 'z') ch -= 32;
        bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' || (!upper && ((ch >= 'a' && ch <= 'z') || ch == '-' || ch == '\''));
        if (ok) out[k++] = ch;
    }
    out[k] = 0;
    if (lb_strDtor && res) lb_strDtor(&res);
}
static void skBuildList(void* client) {
    g_skN = 0;
    memset(g_skState, 0, sizeof g_skState);
    void* repo = sk_getRepo ? sk_getRepo(client) : nullptr;
    if (!repo) return;
    for (int type = 0; type < 24 && g_skN < SK_MAX; type++) {
        const unsigned char* vec = (const unsigned char*)sk_packsByType(repo, type);
        if (!vec || (uintptr_t)vec < 0x10000) continue;
        void** pb = *(void** const*)vec;
        void** pe = *(void** const*)(vec + 4);
        if (!pb || pe < pb || (pe - pb) > 64) continue;
        for (void** pp = pb; pp < pe && g_skN < SK_MAX; pp++) {
            void* pack = *pp;
            if (!pack || (uintptr_t)pack < 0x10000) continue;
            const unsigned char* sv = (const unsigned char*)sk_skinsOf(pack);
            if (!sv) continue;
            unsigned char* b = *(unsigned char* const*)sv;
            unsigned char* e = *(unsigned char* const*)(sv + 4);
            if (!b || e < b || (e - b) > 44 * 400) continue;
            int n = (int)((e - b) / 44);
            char pn[26];
            skText(sk_packName(pack), pn, 26, false);
            for (int s = 0; s < n && g_skN < SK_MAX; s++) {
                const void* skin = b + s * 44;
                g_skPtr[g_skN] = skin;
                g_skLocked[g_skN] = sk_premLocked(skin);
                skText(sk_skinName(skin), g_skName[g_skN], 26, true);
                if (!g_skName[g_skN][0]) snprintf(g_skName[g_skN], 26, "SKIN %d", g_skN + 1);
                memcpy(g_skPackNm[g_skN], pn, 26);
                g_skN++;
            }
        }
    }
    g_skSel = 0;
    const void* cur = sk_getSelected(repo);
    for (int i = 0; i < g_skN; i++) if (g_skPtr[i] == cur) { g_skSel = i; break; }
}

// real texture -> 16 x 32 front view (head + hat, body + jacket, arms + sleeves, legs + trousers)
static void skLoadPix(int idx) {
    g_skState[idx] = 2;
    const void* skin = g_skPtr[idx];
    if (!skin) return;
    void* loc = sk_skinLoc((void*)skin);
    if (!loc) return;
    static unsigned char td[128] __attribute__((aligned(8)));
    memset(td, 0, sizeof td);
    res_loadTex(td, loc);
    const unsigned char* data = *(const unsigned char* const*)(td + 0);
    int w = *(const int*)(td + 0x0C), h = *(const int*)(td + 0x10);
    if (data && w >= 64 && h >= 32 && w <= 2048 && h <= 2048 && (w % 64) == 0) {
        int sf = w / 64;
        bool modern = h >= w;                                       // 64 x 64 layout (separate left arm / leg and overlays)
        unsigned char* out = g_skPix[idx];
        memset(out, 0, 16 * 32 * 4);
        auto P = [&](int x, int y, unsigned char* rgba) {           // texel (64-wide coordinates) -> rgba
            int px = x * sf + sf / 2, py = y * sf + sf / 2;
            const unsigned char* q = data + ((size_t)py * (size_t)w + (size_t)px) * 4;
            rgba[0] = q[0]; rgba[1] = q[1]; rgba[2] = q[2]; rgba[3] = q[3];
        };
        auto put = [&](int gx, int gy, int bx, int by, int ox, int oy, bool mirror, int regionW, bool hasOverlay) {
            unsigned char c[4], o[4];
            int sx = mirror ? bx + regionW - 1 - (gx - 0) : bx + gx;
            (void)sx;
            P(mirror ? bx + (regionW - 1 - ox) : bx + ox, by + oy, c);
            (void)o; (void)hasOverlay; (void)gy;
            unsigned char* d = out + (gy * 16 + gx) * 4;
            d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = c[3];
        };
        // region: grid x0,y0 (cell), size, texture base, mirror, overlay base
        struct Reg { int gx, gy, rw, rh, bx, by, mir, obx, oby; };
        Reg regs[8];
        int nr = 0;
        regs[nr++] = {4, 0, 8, 8, 8, 8, 0, 40, 8};                                  // head, hat
        regs[nr++] = {4, 8, 8, 12, 20, 20, 0, 20, modern ? 36 : -1};                // body, jacket
        regs[nr++] = {0, 8, 4, 12, 44, 20, 0, 44, modern ? 36 : -1};                // right arm (viewer's left), sleeve
        regs[nr++] = {12, 8, 4, 12, modern ? 36 : 44, modern ? 52 : 20, modern ? 0 : 1, modern ? 52 : -1, modern ? 52 : -1};   // left arm
        regs[nr++] = {4, 20, 4, 12, 4, 20, 0, 4, modern ? 36 : -1};                 // right leg, trousers
        regs[nr++] = {8, 20, 4, 12, modern ? 20 : 4, modern ? 52 : 20, modern ? 0 : 1, modern ? 4 : -1, modern ? 52 : -1};     // left leg
        for (int r = 0; r < nr; r++) {
            const Reg& g = regs[r];
            for (int oy = 0; oy < g.rh; oy++)
                for (int ox = 0; ox < g.rw; ox++) {
                    unsigned char c[4];
                    int tx = g.mir ? g.bx + (g.rw - 1 - ox) : g.bx + ox;
                    P(tx, g.by + oy, c);
                    if (g.oby >= 0) {                                // overlay layer (hat / jacket / sleeve / trousers)
                        unsigned char o[4];
                        int tox = g.mir ? g.obx + (g.rw - 1 - ox) : g.obx + ox;
                        P(tox, g.oby + oy, o);
                        if (o[3] >= 128) { c[0] = o[0]; c[1] = o[1]; c[2] = o[2]; c[3] = 255; }
                    }
                    unsigned char* d = out + ((g.gy + oy) * 16 + (g.gx + ox)) * 4;
                    if (c[3] >= 128) { d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = 255; } else d[3] = 0;
                }
        }
        (void)put;
        g_skState[idx] = 1;
    }
    if (td_dtor) td_dtor(td);
}

static bool skFar(const Color& a, const Color& b, float thr) {
    float d = (a.r > b.r ? a.r - b.r : b.r - a.r) + (a.g > b.g ? a.g - b.g : b.g - a.g) + (a.b > b.b ? a.b - b.b : b.b - a.b);
    return d > thr;
}
static void skRr(void* sr, int x, int y, float u, float a, float b, float c, float e, const Color* col) {
    int x0 = x + (int)(a * u + 0.5f), y0 = y + (int)(b * u + 0.5f), x1 = x + (int)(c * u + 0.5f), y1 = y + (int)(e * u + 0.5f);
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    sr_fill(sr, x0, y0, x1, y1, col);
}
// front view of skin idx; (x,y) = top-left of the 16 x 32 voxel figure, u = GUI units per voxel; slot = colour buffer 0..4
static void skFigure(void* sr, int x, int y, float u, int idx, int slot, float thr) {
    if (g_skState[idx] == 0) skLoadPix(idx);                         // lazy: first time it is visible
    if (g_skState[idx] != 1) {                                       // no texture: grey silhouette
        skRr(sr, x, y, u, 4, 0, 12, 8, &SKC_GREY); skRr(sr, x, y, u, 4, 8, 12, 20, &SKC_GREY); skRr(sr, x, y, u, 0, 8, 4, 20, &SKC_GREY);
        skRr(sr, x, y, u, 12, 8, 16, 20, &SKC_GREY); skRr(sr, x, y, u, 4, 20, 12, 32, &SKC_GREY);
        return;
    }
    Color* col = g_skDrawCol[slot];
    const unsigned char* pix = g_skPix[idx];
    for (int i = 0; i < 16 * 32; i++) { col[i].r = pix[i * 4] / 255.f; col[i].g = pix[i * 4 + 1] / 255.f; col[i].b = pix[i * 4 + 2] / 255.f; col[i].a = 1.f; }
    for (int gy = 0; gy < 32; gy++) {
        int gx = 0;
        while (gx < 16) {
            if (pix[(gy * 16 + gx) * 4 + 3] == 0) { gx++; continue; }
            int s = gx;
            gx++;
            while (gx < 16 && pix[(gy * 16 + gx) * 4 + 3] != 0 && !skFar(col[gy * 16 + gx], col[gy * 16 + s], thr)) gx++;
            skRr(sr, x, y, u, (float)s, (float)gy, (float)gx, (float)(gy + 1), &col[gy * 16 + s]);
        }
    }
}

// handmade std::function<void(PickCustomSkinResult)> (old gnustl, 32-bit: 8 byte _Any_data, manager, invoker; the game's own code reads the manager at +0x74 and the invoker at +0x78 of its object that starts at +0x6c) for the file picker
struct SkFn { unsigned char functor[8]; bool (*mgr)(void*, const void*, int); void (*inv)(const void*, int); };   // 16 bytes: functor 8, manager at +8, invoker at +12
static bool skFnMgr(void* dst, const void* src, int op) {
    if (op == 0) *(const void**)dst = nullptr;                       // type info: none
    else if (op == 1) *(const void**)dst = src;                      // functor pointer
    else if (op == 2) memcpy(dst, src, 8);                           // clone
    return false;                                                    // destroy: nothing to do
}
static void skFnInv(const void*, int result) { g_skPick = result + 1; }
static SkFn g_skFn;

static void skGeom() {
    int W = g_lbW, H = g_lbH;
    g_skBtn[0][0] = 8; g_skBtn[0][1] = 8; g_skBtn[0][2] = 54; g_skBtn[0][3] = 28;                                 // back
    int ay = H / 2 - 22;
    g_skBtn[1][0] = 10; g_skBtn[1][1] = ay; g_skBtn[1][2] = 40; g_skBtn[1][3] = ay + 40;                         // left arrow
    g_skBtn[2][0] = W - 40; g_skBtn[2][1] = ay; g_skBtn[2][2] = W - 10; g_skBtn[2][3] = ay + 40;                 // right arrow
    g_skBtn[3][0] = W - 128; g_skBtn[3][1] = H - 40; g_skBtn[3][2] = W - 10; g_skBtn[3][3] = H - 12;             // confirm
    g_skBtn[4][0] = 10; g_skBtn[4][1] = H - 40; g_skBtn[4][2] = 118; g_skBtn[4][3] = H - 12;                     // from file
}
static int skHit(float gx, float gy) {
    skGeom();
    for (int i = 0; i < 5; i++)
        if (gx >= g_skBtn[i][0] && gx < g_skBtn[i][2] && gy >= g_skBtn[i][1] && gy < g_skBtn[i][3]) return i;
    return -1;
}
static inline bool skinShown() { return g_skReady && !g_skDisabled && nowMs() - g_skDrawMs < 250; }
static void skStep(int dir) {
    if (g_skN <= 0) return;
    g_skSel = (g_skSel + dir + g_skN) % g_skN; g_skAnimDir = dir; g_skAnimMs = nowMs();
}

static void skDraw(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;
    lbSize(client);
    skGeom();
    int W = g_lbW, H = g_lbH, WX = W + 60, HX = H + 20;
    long long t = nowMs();
    if (t - g_skDrawMs > 500 || g_skN == 0) { skBuildList(client); g_skAnimMs = 0; }       // the screen just (re)appeared: read the game's skin list
    int loaded = 0;
    (void)loaded;
    if (sr_fillGradient) sr_fillGradient(sr, 0, 0, WX, HX, &LB_SKY_T, &LB_SKY_B); else sr_fill(sr, 0, 0, WX, HX, &LB_SKY_B);
    unsigned int seed = 777u;
    for (int i = 0; i < 110; i++) {
        seed = seed * 1103515245u + 12345u; int sx = (int)((seed >> 8) % 1000u) * W / 1000;
        seed = seed * 1103515245u + 12345u; int sy = (int)((seed >> 8) % 1000u) * H / 1000;
        int ph = (int)((t / 330 + i * 3) % 9);
        if (ph == 0) continue;
        sr_fill(sr, sx, sy, sx + 1, sy + 1, ph <= 2 ? &LB_STAR[2] : &LB_STAR[i % 2]);
    }
    lbShoot(sr, t, 6100, 700, 900, W * 15 / 100, H * 6 / 100, W * 55 / 100, H * 40 / 100);

    int gy = H - 66;
    int cx = W / 2;
    if (g_skN <= 0) {
        const char* m = "No skins found";
        text(SL_LOBBY + 10, sr, font, m, (W - (int)strlen(m) * 53 / 10) / 2, H / 2 - 4, &LB_WHITE);
    } else {
        float off = 0.f;
        long long ap = t - g_skAnimMs;
        if (ap >= 0 && ap < 320 && g_skAnimDir) { float p = (float)ap / 320.f; float q = 1.f - p; off = (float)g_skAnimDir * q * q * q; }
        int sel = g_skSel;
        int slot = 0, lazy = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int k = -2; k <= 2; k++) {
                float pos = (float)k + off, ad = pos < 0 ? -pos : pos;
                bool center = ad < 0.5f;
                if ((pass == 0) == center) continue;                 // side figures first, the centre one on top
                float u = ad <= 1.f ? 4.0f - 1.4f * ad : 2.6f - 0.7f * (ad - 1.f);
                if (u < 1.2f) continue;
                float xoff = ad <= 1.f ? ad * 160.f : 160.f + (ad - 1.f) * 52.f;
                int fx = cx + (int)(pos < 0 ? -xoff : xoff) - (int)(8.f * u);
                int idx = ((sel + k) % g_skN + g_skN) % g_skN;
                if (k != 0 && g_skN < 5 && (k > g_skN / 2 || -k > g_skN / 2)) continue;   // few skins: do not repeat them on both sides
                if (g_skState[idx] == 0) { if (++lazy > 2) { skRr(sr, fx, gy - (int)(32.f * u), u, 4, 0, 12, 32, &SKC_GREY); continue; } }   // load at most 2 textures per frame
                int by = gy - (int)(32.f * u);
                if (center) by += ((t / 700) & 1) ? 0 : 1;           // breathing
                int pw = (int)(10.f * u);
                sr_fill(sr, fx + (int)(8.f * u) - pw, gy, fx + (int)(8.f * u) + pw, gy + 2, &SKC_RING);
                sr_fill(sr, fx + (int)(8.f * u) - pw + 4, gy + 2, fx + (int)(8.f * u) + pw - 4, gy + 4, &SKC_RING2);
                skFigure(sr, fx, by, u, idx, slot < 5 ? slot : 4, center ? 0.05f : 0.14f);
                slot++;
            }
        }
        const char* nm = g_skName[sel];
        int sc = 3, adv = 6 * sc, n = (int)strlen(nm);
        if (n > 13) { sc = 2; adv = 12; }
        int total = n * adv - sc, lx = (W - total) / 2, ly = H - 62;
        for (int k = 0; nm[k]; k++) if (nm[k] != ' ') bigChar(sr, nm[k], lx + k * adv + 2, ly + 2, sc, &LB_LSH);
        for (int k = 0; nm[k]; k++) if (nm[k] != ' ') bigChar(sr, nm[k], lx + k * adv, ly, sc, &LB_LG[0]);
        static char tag[40];
        if (g_skPackNm[sel][0]) snprintf(tag, sizeof tag, g_skLocked[sel] ? "%s  -  locked  %d / %d" : "%s  -  %d / %d", g_skPackNm[sel], sel + 1, g_skN);
        else snprintf(tag, sizeof tag, g_skLocked[sel] ? "Locked  -  %d / %d" : "Skin  %d / %d", sel + 1, g_skN);
        text(SL_LOBBY + 10, sr, font, tag, (W - (int)strlen(tag) * 53 / 10) / 2, ly + 7 * sc + 4, g_skLocked[sel] ? &LB_PB3[2] : &LB_STAR[1]);
    }
    // back, arrows, confirm, from file
    for (int i = 0; i < 5; i++) {
        int x0 = g_skBtn[i][0], y0 = g_skBtn[i][1], x1 = g_skBtn[i][2], y1 = g_skBtn[i][3];
        bool pr = g_skPressBtn == i && t - g_skPressMs < 160;
        bool gold = i == 3;
        const Color* bd = gold ? &LB_PB3[(int)((t / 250) % 3)] : &LB_BDP[1];
        const Color* ft = gold ? (pr ? &LB_BPT[0] : &LB_BT[0]) : (pr ? &LB_BPT[1] : &LB_BT[1]);
        const Color* fb = gold ? (pr ? &LB_BPB[0] : &LB_BB[0]) : (pr ? &LB_BPB[1] : &LB_BB[1]);
        sr_fill(sr, x0, y0, x1, y1, bd);
        if (sr_fillGradient) sr_fillGradient(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft, fb); else sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft);
        sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y0 + 3, &LB_HL2);
        int cxx = (x0 + x1) / 2, cyy = (y0 + y1) / 2;
        if (i == 1 || i == 2) {                                     // arrow triangle
            for (int k = 0; k < 9; k++) {
                int wd = (k < 5 ? k + 1 : 9 - k);
                if (i == 1) sr_fill(sr, cxx + 4 - wd, cyy - 4 + k, cxx + 4, cyy - 3 + k, &LB_WHITE);
                else sr_fill(sr, cxx - 4, cyy - 4 + k, cxx - 4 + wd, cyy - 3 + k, &LB_WHITE);
            }
        } else {
            const char* lb = i == 0 ? "Back" : (i == 3 ? "Confirm Skin" : "From file");
            int tw = (int)strlen(lb) * 53 / 10;
            text(SL_LOBBY + 11 + (i == 3 ? 1 : (i == 4 ? 2 : 0)), sr, font, lb, cxx - tw / 2, cyy - 4, &LB_WHITE);
        }
    }
    if (t - g_skToastMs < 2400 && g_skToast) {
        static const char* const MSG[5] = {"", "Skin applied!", "This skin is locked", "Could not do that", "No skin picked"};
        const char* m = MSG[g_skToast & 3 ? (g_skToast < 5 ? g_skToast : 3) : 0];
        if (g_skToast == 4) m = MSG[4];
        text(SL_LOBBY + 14, sr, font, m, W - 128 + (118 - (int)strlen(m) * 53 / 10) / 2, H - 54, g_skToast == 1 ? &LB_PB3[1] : &LB_PB3[2]);
    }
}

// ============================ custom language screen (flag carousel) ============================
// Replaces the game's language screen (ScreenView "language_choice_screen") on the main menu: a carousel of the game's own
// languages (I18n::mLanguages) with a flag per language, swipe or tap the arrows, "Done" applies the chosen language exactly like
// the game does (I18n::chooseLanguage + Options::setLanguage + Options::save + UserManager::setLocale). Own crash guard: lp_lang.guard.
static const void* (*lg_supported)() = nullptr;                    // I18n::getSupportedLocales() -> &std::vector<std::unique_ptr<Localization>>
static const void* (*lg_current)() = nullptr;                      // I18n::getCurrentLanguage() -> Localization*
static void        (*lg_choose)(const void*) = nullptr;            // I18n::chooseLanguage(Localization const&)
static void        (*lg_fullCode)(void*, const void*) = nullptr;   // std::string Localization::getFullLanguageCode() const (sret), e.g. "en_GB"
static bool        (*lg_get)(const void*, const void*, void*, const void*) = nullptr;   // Localization::get(key, out&, params) const
static void*       (*lg_getOptions)(void*) = nullptr;              // MinecraftClient::getOptions()
static void        (*lg_setLanguage)(void*, const void*) = nullptr;                    // Options::setLanguage(std::string const&)
static void        (*lg_save)(void*) = nullptr;                    // Options::save()
static void*       (*lg_getUserMgr)(void*) = nullptr;              // MinecraftClient::getUserManager() const
static void        (*lg_setLocale)(void*) = nullptr;               // Social::UserManager::setLocale()
static void        (*lg_strCtor)(void*, const char*, const void*) = nullptr;           // std::string::string(char const*, allocator const&)

static bool g_lgReady = false, g_lgDisabled = false;
static char g_lgGuardPath[300] = "";
static int g_lgFrames = 0;
static bool g_lgGuardCleared = false;
static volatile long long g_lgDrawMs = 0;
static volatile int g_lgSel = 0, g_lgAnimDir = 0;
static volatile long long g_lgAnimMs = 0;
static volatile int g_lgPend = 0;                                  // 1 = back, 2 = done
static volatile int g_lgPressBtn = -1;
static volatile long long g_lgPressMs = 0;
static bool g_lgDown = false;
static float g_lgDownX = 0.f, g_lgLastX = 0.f;
static int g_lgBtn[4][4];                                          // back, left arrow, right arrow, done

#define LG_MAX 64
static const void* g_lgLoc[LG_MAX];
static char g_lgCode[LG_MAX][8];                                   // "en_GB"
static char g_lgName[LG_MAX][44];                                  // native name ("Deutsch"), UTF-8
static int g_lgN = 0;
static int g_lgCur = 0;

// flag palette
static const Color LGC[12] = {
    {1.00f, 1.00f, 1.00f, 1.f}, {0.80f, 0.12f, 0.18f, 1.f}, {0.14f, 0.28f, 0.70f, 1.f}, {0.00f, 0.50f, 0.25f, 1.f},
    {0.98f, 0.80f, 0.10f, 1.f}, {0.08f, 0.08f, 0.08f, 1.f}, {0.96f, 0.55f, 0.10f, 1.f}, {0.05f, 0.10f, 0.40f, 1.f},
    {0.30f, 0.60f, 0.90f, 1.f}, {0.45f, 0.35f, 0.15f, 1.f}, {0.62f, 0.62f, 0.68f, 1.f}, {0.20f, 0.22f, 0.30f, 1.f}};
struct LgFlag { char reg[3]; unsigned char kind, a, b, c; };         // kind: 0 horizontal thirds, 1 vertical thirds, 4 horizontal halves, 5 solid
static const LgFlag LGF[] = {
    {"DE",0,5,1,4},{"FR",1,2,0,1},{"IT",1,3,0,1},{"MX",1,3,0,1},{"NL",0,1,0,2},{"RU",0,0,2,1},{"PL",4,0,1,0},{"UA",4,2,4,0},{"ID",4,1,0,0},
    {"HU",0,1,0,3},{"BG",0,0,3,1},{"SK",0,0,2,1},{"RO",1,2,4,1},{"CA",1,1,0,1},{"AT",0,1,0,1},{"BE",1,5,4,1},{"IE",1,3,0,6},{"LT",0,4,3,1},
    {"EE",0,2,5,0},{"HR",0,1,0,2},{"LU",0,1,0,8},{"GR",4,2,0,0},{"TH",0,1,0,1},{"AR",0,8,0,8},{"CO",0,4,2,1},{"SA",5,3,0,0},{"PK",5,3,0,0},
    {"IN",0,6,0,3},{"VN",5,1,0,0},{"IL",0,0,2,0},{"CL",4,0,1,0},{"PE",1,1,0,1},{"LV",0,9,0,9},{"AE",0,3,0,5},{"EG",0,1,0,5},
};
static void lgJack(void* sr, int x, int y, int w, int h) {         // Union Jack: blue, white + red diagonals (stepped), white + red cross
    sr_fill(sr, x, y, x + w, y + h, &LGC[2]);
    int S = h >= 36 ? 24 : 10;
    int hw = (w + h) / 22 + 1, hr = hw / 3 + (hw > 2 ? 0 : 0);
    for (int i = 0; i < S; i++) {
        int y0 = y + i * h / S, y1 = y + (i + 1) * h / S;
        if (y1 <= y0) y1 = y0 + 1;
        int xc1 = x + (2 * i + 1) * w / (2 * S), xc2 = x + w - (xc1 - x);
        for (int d = 0; d < 2; d++) {
            int xc = d ? xc2 : xc1;
            int xa = xc - hw < x ? x : xc - hw, xb = xc + hw > x + w ? x + w : xc + hw;
            if (xb > xa) sr_fill(sr, xa, y0, xb, y1, &LGC[0]);
            xa = xc - hr < x ? x : xc - hr; xb = xc + hr > x + w ? x + w : xc + hr;
            if (xb > xa) sr_fill(sr, xa, y0, xb, y1, &LGC[1]);
        }
    }
    int cy0 = y + (int)(h * 0.38f + 0.5f), cy1 = y + (int)(h * 0.62f + 0.5f), cx0 = x + (int)(w * 0.42f + 0.5f), cx1 = x + (int)(w * 0.58f + 0.5f);
    sr_fill(sr, x, cy0, x + w, cy1, &LGC[0]);
    sr_fill(sr, cx0, y, cx1, y + h, &LGC[0]);
    int ry0 = y + (int)(h * 0.44f + 0.5f), ry1 = y + (int)(h * 0.56f + 0.5f), rx0 = x + (int)(w * 0.46f + 0.5f), rx1 = x + (int)(w * 0.54f + 0.5f);
    if (ry1 <= ry0) ry1 = ry0 + 1;
    if (rx1 <= rx0) rx1 = rx0 + 1;
    sr_fill(sr, x, ry0, x + w, ry1, &LGC[1]);
    sr_fill(sr, rx0, y, rx1, y + h, &LGC[1]);
}
static void lgFlag(void* sr, int x, int y, int w, int h, const char* code) {
    const char* us = strchr(code, '_');
    char reg[3] = {0, 0, 0};
    if (us && us[1] && us[2]) { reg[0] = us[1]; reg[1] = us[2]; }
    else if (code[0] && code[1]) { reg[0] = code[0] - 32 * (code[0] >= 'a' && code[0] <= 'z'); reg[1] = code[1] - 32 * (code[1] >= 'a' && code[1] <= 'z'); }
    auto R = [&](float a, float b, float c, float e, int col) {
        int x0 = x + (int)(a * w + 0.5f), y0 = y + (int)(b * h + 0.5f), x1 = x + (int)(c * w + 0.5f), y1 = y + (int)(e * h + 0.5f);
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        sr_fill(sr, x0, y0, x1, y1, &LGC[col]);
    };
    if (!strcmp(reg, "US")) {
        for (int i = 0; i < 7; i++) R(0, i / 7.f, 1, (i + 1) / 7.f, i % 2 ? 0 : 1);
        R(0, 0, 0.45f, 4 / 7.f, 2);
    } else if (!strcmp(reg, "GB")) {
        lgJack(sr, x, y, w, h);
    } else if (!strcmp(reg, "AU") || !strcmp(reg, "NZ")) {
        R(0, 0, 1, 1, 2); lgJack(sr, x, y, w / 2, h / 2); R(0.62f, 0.55f, 0.7f, 0.63f, 0); R(0.78f, 0.25f, 0.84f, 0.33f, 0); R(0.88f, 0.55f, 0.94f, 0.61f, 0);
    } else if (!strcmp(reg, "ES")) { R(0, 0, 1, 1, 1); R(0, 0.25f, 1, 0.75f, 4); }
    else if (!strcmp(reg, "PT")) { R(0, 0, 1, 1, 1); R(0, 0, 0.4f, 1, 3); R(0.3f, 0.35f, 0.5f, 0.65f, 4); }
    else if (!strcmp(reg, "BR")) { R(0, 0, 1, 1, 3); R(0.18f, 0.2f, 0.82f, 0.8f, 4); R(0.34f, 0.32f, 0.66f, 0.68f, 2); }
    else if (!strcmp(reg, "TR")) { R(0, 0, 1, 1, 1); R(0.3f, 0.28f, 0.66f, 0.72f, 0); R(0.38f, 0.33f, 0.7f, 0.67f, 1); }
    else if (!strcmp(reg, "JP")) { R(0, 0, 1, 1, 0); R(0.36f, 0.3f, 0.64f, 0.7f, 1); }
    else if (!strcmp(reg, "KR")) { R(0, 0, 1, 1, 0); R(0.36f, 0.28f, 0.64f, 0.5f, 1); R(0.36f, 0.5f, 0.64f, 0.72f, 2); }
    else if (!strcmp(reg, "CN")) { R(0, 0, 1, 1, 1); R(0.1f, 0.12f, 0.3f, 0.4f, 4); }
    else if (!strcmp(reg, "TW")) { R(0, 0, 1, 1, 1); R(0, 0, 0.5f, 0.5f, 2); R(0.18f, 0.18f, 0.32f, 0.32f, 0); }
    else if (!strcmp(reg, "SE")) { R(0, 0, 1, 1, 2); R(0, 0.4f, 1, 0.6f, 4); R(0.28f, 0, 0.43f, 1, 4); }
    else if (!strcmp(reg, "FI")) { R(0, 0, 1, 1, 0); R(0, 0.4f, 1, 0.6f, 2); R(0.27f, 0, 0.42f, 1, 2); }
    else if (!strcmp(reg, "DK")) { R(0, 0, 1, 1, 1); R(0, 0.42f, 1, 0.58f, 0); R(0.27f, 0, 0.4f, 1, 0); }
    else if (!strcmp(reg, "NO")) { R(0, 0, 1, 1, 1); R(0, 0.38f, 1, 0.62f, 0); R(0.25f, 0, 0.45f, 1, 0); R(0, 0.44f, 1, 0.56f, 2); R(0.3f, 0, 0.4f, 1, 2); }
    else if (!strcmp(reg, "CZ")) { R(0, 0, 1, 0.5f, 0); R(0, 0.5f, 1, 1, 1); R(0, 0, 0.4f, 1, 2); }
    else {
        bool found = false;
        for (unsigned i = 0; i < sizeof LGF / sizeof LGF[0]; i++) {
            if (strcmp(LGF[i].reg, reg)) continue;
            found = true;
            if (LGF[i].kind == 0) { R(0, 0, 1, 1 / 3.f, LGF[i].a); R(0, 1 / 3.f, 1, 2 / 3.f, LGF[i].b); R(0, 2 / 3.f, 1, 1, LGF[i].c); }
            else if (LGF[i].kind == 1) { R(0, 0, 1 / 3.f, 1, LGF[i].a); R(1 / 3.f, 0, 2 / 3.f, 1, LGF[i].b); R(2 / 3.f, 0, 1, 1, LGF[i].c); }
            else if (LGF[i].kind == 4) { R(0, 0, 1, 0.5f, LGF[i].a); R(0, 0.5f, 1, 1, LGF[i].b); }
            else R(0, 0, 1, 1, LGF[i].a);
            if (!strcmp(reg, "MX")) R(0.43f, 0.35f, 0.57f, 0.65f, 9);
            break;
        }
        if (!found) { R(0, 0, 1, 1, 11); R(0.1f, 0.1f, 0.9f, 0.9f, 10); R(0.45f, 0.1f, 0.55f, 0.9f, 11); R(0.1f, 0.45f, 0.9f, 0.55f, 11); }   // unknown: grey globe
    }
}

static void lgBuild() {
    g_lgN = 0;
    if (!lg_supported || !lg_strCtor || !lb_strDtor) return;
    const unsigned char* vec = (const unsigned char*)lg_supported();
    if (!vec || (uintptr_t)vec < 0x10000) return;
    const void* const* b = *(const void* const* const*)vec;
    const void* const* e = *(const void* const* const*)(vec + 4);
    if (!b || e < b || (e - b) > LG_MAX) return;
    char alloc = 0;
    for (const void* const* p = b; p < e && g_lgN < LG_MAX; p++) {
        const void* loc = *p;
        if (!loc || (uintptr_t)loc < 0x10000) continue;
        const char* code = nullptr;
        lg_fullCode(&code, loc);
        char cd[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        if (code && (uintptr_t)code > 0x10000) { int len = *(const int*)(code - 12); if (len > 0 && len < 8) memcpy(cd, code, (size_t)len); }
        if (code) lb_strDtor(&code);
        if (!cd[0]) continue;
        const char* key = nullptr; const char* out = nullptr;
        lg_strCtor(&key, "language.name", &alloc);
        lg_strCtor(&out, "", &alloc);
        unsigned char params[12] = {0};
        lg_get(loc, &key, &out, params);
        char* nm = g_lgName[g_lgN];
        nm[0] = 0;
        if (out && (uintptr_t)out > 0x10000) { int len = *(const int*)(out - 12); if (len > 0 && len < 43 && strcmp(out, "language.name") != 0) { memcpy(nm, out, (size_t)len); nm[len] = 0; } }
        if (!nm[0]) snprintf(nm, 44, "%s", cd);
        lb_strDtor(&out); lb_strDtor(&key);
        g_lgLoc[g_lgN] = loc;
        memcpy(g_lgCode[g_lgN], cd, 8);
        g_lgN++;
    }
    g_lgCur = 0;
    const void* cur = lg_current ? lg_current() : nullptr;
    for (int i = 0; i < g_lgN; i++) if (g_lgLoc[i] == cur) { g_lgCur = i; break; }
    g_lgSel = g_lgCur;
}
static void lgApply(void* client, int idx) {                       // what the game does after a language was clicked
    if (idx < 0 || idx >= g_lgN) return;
    const void* loc = g_lgLoc[idx];
    lg_choose(loc);
    void* opts = lg_getOptions(client);
    const char* code = nullptr;
    lg_fullCode(&code, loc);
    if (opts && code) { lg_setLanguage(opts, &code); if (lg_save) lg_save(opts); }
    void* um = lg_getUserMgr ? lg_getUserMgr(client) : nullptr;
    if (um && lg_setLocale) lg_setLocale(um);
    if (code) lb_strDtor(&code);
    g_lgCur = idx;
}
static void lgGeom() {
    int W = g_lbW, H = g_lbH;
    g_lgBtn[0][0] = 8; g_lgBtn[0][1] = 8; g_lgBtn[0][2] = 54; g_lgBtn[0][3] = 28;
    int ay = H * 40 / 100 - 20;
    g_lgBtn[1][0] = 10; g_lgBtn[1][1] = ay; g_lgBtn[1][2] = 40; g_lgBtn[1][3] = ay + 40;
    g_lgBtn[2][0] = W - 40; g_lgBtn[2][1] = ay; g_lgBtn[2][2] = W - 10; g_lgBtn[2][3] = ay + 40;
    g_lgBtn[3][0] = W / 2 - 62; g_lgBtn[3][1] = H - 38; g_lgBtn[3][2] = W / 2 + 62; g_lgBtn[3][3] = H - 10;
}
static int lgHit(float gx, float gy) {
    lgGeom();
    for (int i = 0; i < 4; i++)
        if (gx >= g_lgBtn[i][0] && gx < g_lgBtn[i][2] && gy >= g_lgBtn[i][1] && gy < g_lgBtn[i][3]) return i;
    return -1;
}
static inline bool langShown() { return g_lgReady && !g_lgDisabled && nowMs() - g_lgDrawMs < 250; }
static void lgStep(int dir) {
    if (g_lgN <= 0) return;
    g_lgSel = (g_lgSel + dir + g_lgN) % g_lgN; g_lgAnimDir = dir; g_lgAnimMs = nowMs();
}

static void lgDraw(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;
    lbSize(client);
    lgGeom();
    int W = g_lbW, H = g_lbH, WX = W + 60, HX = H + 20;
    long long t = nowMs();
    if (t - g_lgDrawMs > 500 || g_lgN == 0) { lgBuild(); g_lgAnimMs = 0; }
    if (sr_fillGradient) sr_fillGradient(sr, 0, 0, WX, HX, &LB_SKY_T, &LB_SKY_B); else sr_fill(sr, 0, 0, WX, HX, &LB_SKY_B);
    unsigned int seed = 4242u;
    for (int i = 0; i < 110; i++) {
        seed = seed * 1103515245u + 12345u; int sx = (int)((seed >> 8) % 1000u) * W / 1000;
        seed = seed * 1103515245u + 12345u; int sy = (int)((seed >> 8) % 1000u) * H / 1000;
        int ph = (int)((t / 330 + i * 3) % 9);
        if (ph == 0) continue;
        sr_fill(sr, sx, sy, sx + 1, sy + 1, ph <= 2 ? &LB_STAR[2] : &LB_STAR[i % 2]);
    }
    lbShoot(sr, t, 6700, 1500, 900, W * 80 / 100, H * 6 / 100, W * 40 / 100, H * 38 / 100);
    // title
    {
        const char* ti = "LANGUAGE";
        int sc = 3, adv = 6 * sc, total = 8 * adv - sc, lx = (W - total) / 2, ly = 9;
        for (int k = 0; ti[k]; k++) bigChar(sr, ti[k], lx + k * adv + 2, ly + 2, sc, &LB_LSH);
        int phase = (int)((t / 110) % 20);
        for (int k = 0; ti[k]; k++) { int dd = phase - k; int lvl = dd == 0 ? 2 : ((dd == 1 || dd == -1) ? 1 : 0); bigChar(sr, ti[k], lx + k * adv, ly, sc, &LB_LG[lvl]); }
    }
    int cx = W / 2, cy = H * 40 / 100;
    if (g_lgN <= 0) {
        const char* m = "No languages found";
        text(SL_LOBBY + 10, sr, font, m, (W - (int)strlen(m) * 53 / 10) / 2, H / 2 - 4, &LB_WHITE);
    } else {
        float off = 0.f;
        long long ap = t - g_lgAnimMs;
        if (ap >= 0 && ap < 320 && g_lgAnimDir) { float p = (float)ap / 320.f; float q = 1.f - p; off = (float)g_lgAnimDir * q * q * q; }
        int sel = g_lgSel;
        for (int pass = 0; pass < 2; pass++) {
            for (int k = -2; k <= 2; k++) {
                float pos = (float)k + off, ad = pos < 0 ? -pos : pos;
                bool center = ad < 0.5f;
                if ((pass == 0) == center) continue;
                if (g_lgN < 5 && k != 0 && (k > g_lgN / 2 || -k > g_lgN / 2)) continue;
                float sz = ad <= 1.f ? 1.0f - 0.55f * ad : 0.45f - 0.2f * (ad - 1.f);
                if (sz < 0.15f) continue;
                int fw = (int)(104.f * sz), fh = (int)(70.f * sz);
                float xoff = ad <= 1.f ? ad * 150.f : 150.f + (ad - 1.f) * 45.f;
                int fx = cx + (int)(pos < 0 ? -xoff : xoff) - fw / 2, fy = cy - fh / 2;
                int idx = ((sel + k) % g_lgN + g_lgN) % g_lgN;
                if (center) {
                    sr_fill(sr, fx - 7, fy - 7, fx + fw + 7, fy + fh + 7, &LB_PB3[(int)((t / 250) % 3)]);
                    sr_fill(sr, fx - 5, fy - 5, fx + fw + 5, fy + fh + 5, &LB_DARK);
                }
                lgFlag(sr, fx, fy, fw, fh, g_lgCode[idx]);
                sr_fill(sr, fx, fy, fx + fw, fy + 1, &LB_HL2); sr_fill(sr, fx, fy + fh - 1, fx + fw, fy + fh, &LB_SH2);
            }
        }
        // language code (big), native name, counter
        char cd[8];
        snprintf(cd, sizeof cd, "%s", g_lgCode[sel]);
        for (int i = 0; cd[i]; i++) { if (cd[i] == '_') cd[i] = '-'; else if (cd[i] >= 'a' && cd[i] <= 'z') cd[i] -= 32; }
        int sc = 3, adv = 6 * sc, n = (int)strlen(cd), total = n * adv - sc, lx = (W - total) / 2, ly = cy + 50;
        for (int k = 0; cd[k]; k++) {
            if (cd[k] == '-') { sr_fill(sr, lx + k * adv + 2, ly + 10, lx + k * adv + 13, ly + 13, &LB_LSH); sr_fill(sr, lx + k * adv, ly + 8, lx + k * adv + 11, ly + 11, &LB_LG[0]); continue; }
            bigChar(sr, cd[k], lx + k * adv + 2, ly + 2, sc, &LB_LSH);
        }
        for (int k = 0; cd[k]; k++) if (cd[k] != '-') bigChar(sr, cd[k], lx + k * adv, ly, sc, &LB_LG[0]);
        const char* nm = g_lgName[sel];
        text(SL_LOBBY + 10, sr, font, nm, (W - (int)strlen(nm) * 50 / 10) / 2, ly + 7 * sc + 5, &LB_WHITE);
        static char cnt[24];
        snprintf(cnt, sizeof cnt, sel == g_lgCur ? "%d / %d  (current)" : "%d / %d", sel + 1, g_lgN);
        text(SL_LOBBY + 11, sr, font, cnt, (W - (int)strlen(cnt) * 53 / 10) / 2, ly + 7 * sc + 17, &LB_STAR[1]);
    }
    // back, arrows, done
    for (int i = 0; i < 4; i++) {
        int x0 = g_lgBtn[i][0], y0 = g_lgBtn[i][1], x1 = g_lgBtn[i][2], y1 = g_lgBtn[i][3];
        bool pr = g_lgPressBtn == i && t - g_lgPressMs < 160;
        bool gold = i == 3;
        const Color* bd = gold ? &LB_PB3[(int)((t / 250) % 3)] : &LB_BDP[1];
        const Color* ft = gold ? (pr ? &LB_BPT[0] : &LB_BT[0]) : (pr ? &LB_BPT[1] : &LB_BT[1]);
        const Color* fb = gold ? (pr ? &LB_BPB[0] : &LB_BB[0]) : (pr ? &LB_BPB[1] : &LB_BB[1]);
        sr_fill(sr, x0, y0, x1, y1, bd);
        if (sr_fillGradient) sr_fillGradient(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft, fb); else sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft);
        sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y0 + 3, &LB_HL2);
        int cxx = (x0 + x1) / 2, cyy = (y0 + y1) / 2;
        if (i == 1 || i == 2) {
            for (int k = 0; k < 9; k++) {
                int wd = (k < 5 ? k + 1 : 9 - k);
                if (i == 1) sr_fill(sr, cxx + 4 - wd, cyy - 4 + k, cxx + 4, cyy - 3 + k, &LB_WHITE);
                else sr_fill(sr, cxx - 4, cyy - 4 + k, cxx - 4 + wd, cyy - 3 + k, &LB_WHITE);
            }
        } else {
            const char* lb = i == 0 ? "Back" : "Done";
            int tw = (int)strlen(lb) * 53 / 10;
            text(SL_LOBBY + 12 + (i == 3 ? 1 : 0), sr, font, lb, cxx - tw / 2, cyy - 4, &LB_WHITE);
        }
    }
}

static const Color LB_PLAYRED = {0.72f, 0.10f, 0.12f, 1.f};
static const Color LB_GREEN = {0.20f, 0.85f, 0.30f, 1.f};
static const Color LB_GREYDOT = {0.45f, 0.48f, 0.58f, 1.f};
// ============================ custom Play screen (Worlds | Servers tabs) ============================
// Replaces the game's world / server screen (ScreenView "play_screen") on the main menu. The data and the actions are the game's
// own PlayScreenModel (we build one): local worlds (vector at +0x1c, 64 bytes each), external servers (vector at +0x40, 192 bytes
// each; WorldType 1 = network, NetworkWorldType 2 = external), startWorld / removeWorld / navigateTo*. The pinned server
// (LP_SRV_NAME = FeatherCubeLand) is always the first card on the Servers tab, with a banner picture that is read from the
// APK asset assets/images/gui/Meteor/fcl_banner.png (drawn by the GL layer as one textured quad). Own crash guard: lp_play.guard.
static void*       (*pp_ctor)(void*, void*) = nullptr;                // PlayScreenModel::PlayScreenModel(MinecraftClient&)
static void        (*pp_refresh)(void*, int) = nullptr;               // refresh(WorldType)
static void        (*pp_startWorld)(void*, int, int, int) = nullptr;  // startWorld(int index, WorldType, NetworkWorldType)
static void        (*pp_removeWorld)(void*, int, int, int) = nullptr; // removeWorld(int index, WorldType, NetworkWorldType)
static void        (*pp_createWorld)(void*, int) = nullptr;           // navigateToCreateWorldScreen(WorldType)
static void        (*pp_editWorld)(void*, int) = nullptr;             // navigateToEditWorldScreen(int)
static void        (*pp_addExternal)(void*) = nullptr;                // navigateToAddExternalScreen()
static const char* const* (*pp_lName)(const void*) = nullptr;         // LocalWorldInfo::getWorldName() const -> std::string const&
static const char* const* (*pp_lSize)(const void*) = nullptr;         // getFilesize() const (text such as "3.0 MB")
static const char* const* (*pp_lMode)(const void*) = nullptr;         // getGameType() const (text such as "Creative")
static const char* const* (*pp_lDate)(const void*) = nullptr;         // getDate() const
static void*       (*pp_nExt)(void*) = nullptr;                       // NetworkWorldInfo::getExternalServer()
static const char* const* (*pp_nOwner)(const void*) = nullptr;        // NetworkWorldInfo::getOwnerName() const (status / description line)
static const char* const* (*pp_nPlayers)(const void*) = nullptr;      // NetworkWorldInfo::getPlayerCount() const (text such as "3/20" or "???")
static const char* const* (*pp_eName)(const void*) = nullptr;         // ExternalServer::getName() const
static const char* const* (*pp_eAddr)(const void*) = nullptr;         // ExternalServer::getAddress() const
static int         (*pp_ePort)(const void*) = nullptr;                // ExternalServer::getPort() const
static void        (*pp_resLoc)(void*, const void*) = nullptr;        // ResourceLocation::ResourceLocation(std::string const&)
static void        (*pp_strCtor)(void*, const char*, const void*) = nullptr;

static bool g_ppReady = false, g_ppDisabled = false;
static char g_ppGuardPath[300] = "";
static int g_ppFrames = 0;
static bool g_ppGuardCleared = false;
static volatile long long g_ppDrawMs = 0;
static unsigned char g_ppModel[512] __attribute__((aligned(8)));
static bool g_ppModelOk = false;
static volatile int g_ppTab = 0;                                   // 0 worlds, 1 servers
static volatile int g_ppScroll = 0, g_ppMaxScroll = 0;
static volatile int g_ppAct = 0, g_ppArg = 0;                      // 1 back, 2 play world, 3 edit world, 4 create world, 5 join server, 6 delete server, 7 add server
static volatile int g_ppDelIdx = -1;
static volatile long long g_ppDelMs = 0, g_ppToastMs = 0;
static volatile int g_ppToast = 0;
struct PpHit { int x0, y0, x1, y1, act, arg; };
static PpHit g_ppHits[40];
static volatile int g_ppHitN = 0;
static bool g_ppDown = false, g_ppDragged = false;
static float g_ppDownY = 0.f, g_ppLastY = 0.f, g_ppDownX = 0.f;
static int g_ppTapHit = -1;
static bool g_bnTried = false;

static const char* ppStr(const char* const* ps) {
    if (!ps) return "";
    const char* c = *ps;
    if (!c || (uintptr_t)c < 0x10000) return "";
    int len = *(const int*)(c - 12);
    if (len < 0 || len > 400) return "";
    return c;
}
static const unsigned char* ppVec(int off, int stride, int* n) {
    *n = 0;
    if (!g_ppModelOk) return nullptr;
    const unsigned char* b = *(const unsigned char* const*)(g_ppModel + off);
    const unsigned char* e = *(const unsigned char* const*)(g_ppModel + off + 4);
    if (!b || (uintptr_t)b < 0x10000 || e < b || ((e - b) % stride) != 0 || (e - b) / stride > 300) return nullptr;
    *n = (int)((e - b) / stride);
    return b;
}
static const char FCL_BANNER_B64[] =
    "QAJAAP////7///79/////v/+/v7+/v3+/v39/fz9/f38/f39/Pz7/P776/7x6f7o3f7k2f7g1f7jxv7cxP7bw/7mbf7fL/7awv7Wwf7QoP7UF/7LA/7GBP7FA/v7/Pr6+/n4+fj1+PX1+Pfy9/b09vfy9vX06Pfx"
    "9vbx9vbw9fXw9vTw9vXv9fXv9PPv9Pbs9Pjdt+/x8+7r8erq6+fqv+Tj5eLd5d7c3efUrNbe4tTdpNHQ183Lx7LrrLLNmILXwS7M9vq1o/y8Df28BP6+A/u1A/7BAf68Av23AfWtAcS/xcOxwq6zvqqnweSxSOOj"
    "Ga6vea+ie+SXnNeUoNaXENaYAaGZrJ+VicaUELWRB9SFkcOFBdtzdMJ1R6R+e6R9AaV7AJ9nKJxoAGm034Oa1HWzZnOdcImSy36QyoyPlG2PiSuy5Qa1+gG5/AGs+gaZ/QCX/BGX7CCXr4aGl3OBpIB9amx7U3Zs"
    "emZqeIdmJ2VlUzl/uDZoqAh9uwpmp0h5TUZkUhR2chJjZ59WF4ZVEmxWZXFQF1FVZDhSe09QTDtQNWZCLkFCSlI4KUwrGDU+WDQ8MTIyNzMkHyBRhSFPRSI/bSE+OSI1WB8sSiUwMCMpLxsjNh8iKichIx4gIyAc"
    "IBkaIRoXHBwREwxRiwxNUQw9bAw7OgsyXAsqVQ0xNQspNAokQwofPAwhKQwcKgwYKQUXKRIWHAkWHggSIAQRHwYQGhARFgYOFxAPEg8NDwwNEAsMDwsKDwsJCgYJDwcHCQcFBwUFBwQEBgFReAFBZAE1YwEyRQEo"
    "SwEhRQEkMwEeMgEaNwEZKwEWMAEWKAETKgEWIQETIgESIAERHwAPJgAPHwEPHQAOHQEPHAAOGwIPGgEOGQANGQIOGAENFwANGAINFQEMFwAMGAAMFwIMFgAMFgEMFAALGQALFgALFQEKEwAKEwAJGAAJEwAGFgEI"
    "DwAFDQADDAMDBAECCAICAwICAgAADAAACAABBgAABgIBAwEBAgAAAwEBAQABAQAAAQAAAImJj4+Pj4mJiX6JiYlYFDM5XXSEdF1dUlJQUUAUAQoKAREaGhxGREhISERFSFpUQ0ZDRkNDQ0VDG0ihg2FhYWGDg4OD"
    "jbuhoKChWxcXFxcXFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWExYTExYXEw9AURcWERBWaXFiOCIxMS4hF1FRUVmen5mNhYZohYONg1NNVy9VcnJyaGhyclVVVlZdXXR2dnZyVVVWaFVVTVhYWImJiX6Tk5OTfoGB"
    "o6OjgYHCgMJnMTo6Z2dMS1VlZGRNZH5+k35kWBlYZJOlZGR1fpOlyMuYiXV4fn6JlcmsiXWJj5qEhMuvsdeQiMus03Vkk1FRmYSL1KzP0KyVmGmG7rGdmJWoqK2z2dm0tNfX2dvZtLS0s9Kyrq6tra2ampqorMvJ"
    "y8vLyZeXjouLlnJzpKSkxMbEpKfMp8TGh11dWWimlpaWlMenp6aUlKSjxaempKfEpsfHxMKBo6PFxKbEw6bDfXx8fKJ7epKmp8fFw8bFgYGAgHt7fcLEwsKion19e3t7fX1qfaJ8ampiYz1kgICigBUVTcOBwpKH"
    "on19fWI4Pjg+aXp9fX1iODpnemd9fXx8YjAwMDg4ODg4IQ0XF0BKSkpSXV12dnZ2hLeLi4uLiIiEDR4yXVZWVl2EnPH0/Pr6+vr6+vn5+vr58/r6+vrz+fn68/r58/P8v5yLhHaEdoS8/fP6+Z6////+/f//////"
    "///y7+/v7/ePPj4+fH1xcT48OTlkZGR+gIGjo4mJj5iYj4mJiYmJfn51VxUVFU10dF1SSkBRQEAYAQoFBQwVGhtFRERISEhHVFpURUZFRkNDQ0VDGl+hYWFhYWFhg4NhjbehoZ61jUAXFxcXFxYWFhYWFhYWFhMT"
    "ExYWExYWFhYWFhYTExMTExYXFhhAUUARFhMRN1IQDi4iLg9AUVFRQIS/jYWDjYSFhYWNX05XTTZzcnNzc2l3clVoaHR0dHZ3dnR0cnJQVlZQZH6JfpWViX6TlZWjo6Ojo4GjgYHCwsJzOT1MSzMUZGQVFRUVZHlP"
    "TVhYZGRkfpOTZImVk5OJra6FiYqMrpqZipCYmJiQmpldhM2trdCQjNPLlXVkdWRkiYuQm6yxspiVrM+xsbGdlZWVlaissLGy4Nvb2NjVs7Oz19Wyrq6umpqampiVy8vJyMjTyZeqlo6EdlVzxKSkxMbGxMbMxsTK"
    "h3NzZkySlqeWh5SUp5SHh4eUlJanppSHlKfKx8PDw8bHx8bDw8PDon2ioqSSe3ukx8fDx8rHwsKBgICAwsLDpsSicYDCont7e6LCwqJ8cHBiYzlkwsKkfhkVTYHDwodpwqKion19fWNMaXuioqJzS0tzh3J7fX19"
    "ejA4ODg4ODAwISQXF0BRUllVdoSEhISEhKGLiIiIhISINgAAVV2EkLz///r6+vr6+vr6+/P6+vr6+vr68/nz+fPz8/P5/PH/nnZ2hIR2hHag//n5/4uEkLj////8/v/////78O/v7u7BaT4+cXFxcWk+OT1kZGSA"
    "o6Ojo4+Pj4+PiYmJiYmJfn5XTRVYeE1NTRQRN0BAQBgvAAoBCgAUGhocRkRISEhIWlpIRUZFRUVFQ0VCGoWNYWFhYWFhg4NhjbuhoaGgv2AYFxcXFxYWFhYWFhYTExMSEhISExITEhMTExMTExMSEhMWF0BAUUAR"
    "FxcXFxdAQEBAQFFRUVFRSpGFg4ONkYWDg4WNV1dXGEl3c3d3d3R2dml0d4R1dYaGd3V5hIR1dFZkWHh+dX6ViX6Vl46jo6OBgYGjo8PCwsOAZGWHORUVZE8VFD1QW4iLi5N4fmR+k6Wlk8V5dX6Jrq6cnIyMm5uZ"
    "eI/R166QmoRbedSslYl4dU1kZBVkkJWJiauXmqyttLGxsayslYmJmKioqKisrLPb4uLb2NezsrKz2teyrq6urq6alZWoq8rKqqeryqeWp46EdnNzpKfEp8fGp8arp8TGe2JiOEl8oqKikoeHlJSSe4eUlJTHx6aH"
    "h6eqlsfHxsanqsfExMTEwn2ioqKion19xMbGx8ampKSSkpKBw6PDpqbDgIDConp7e6LCw6J9fXppaBRkdIbEfnVPT8KHlJSAwqKiosLCwnpzd5KiosJ7ZnNpcnJ3e3p8YjA4ODg4MAgAAwoXQEBSUlZSXYSEhISE"
    "dpyQhISEhISISTJVi7j///7z8/rz8/T6+/r58/T6+vr6+vr68/nz8/T6+vr+/Pz/uISEhISEhHaQ/8DA/5B2do6asPP///78///98O/v7+78fj4+cXFxcXppPDw8PT1ko8Wjo5iPj4+PiYmJiYmJiX5NWFhYeXl4"
    "TRUULzdAQBgTAAoBCgEvGhoaRUdISEhUWlpIRkVFRUVFHEVBSKGDYWFhYWFhg4NhjbuhoaGhtaFbFhcXFxYWFhYWFhYTEhIWD11WDhcSEhMTExMTExISEhMSF0BAURcWFxcXFxgYQEBAQEBAQFEXdo2Dg4WNg4OF"
    "g42DU1dXD1Vzc3d3d3R3d4aGhoiIiIuIiIuLhoR5d3d1eHiJiYmTlZWal46XqsWAgIGBw8PDgcNpOU9PFE9PT2VlUoeGXYuXl4mJpYmVy8vJqHl5iYmbrq6YmIyQra6Pia2x18+Vfk1NiaxkWBlYZE14mXmai5er"
    "q8rJya+vsq7S0rPZlYmJlZWVqc3Q1NXb59zZ2Obt6+vt7dWysrOz5qyVk5XHx8rKp6aqyquXl452dpJ7h8fGytPKyszTxsTHonBqOmOiosLEfX2UpMLCkoeWlJbHxcamxMSmlKfGx8rHqsrGxMTGpH2ionuioqKk"
    "xsXFyqeUlKSHh4eUo6PDpsTDwsLEw8KiepLDw31zaWlPT01cXIekpMN/d3ddh6SkwqKiosLCxJJph5KSosKic3uBd1Z7fXt9YiEwISEhAh4xMR5AUVFSUlZVVoSEhISEdpCchISEdoSLkJ3///7x8fPz8/r6+vr6"
    "+vrz8/P6+vr08fn58/P58fP////////8/4R2hIR2dnaL/76//552hIaXlpqfuf////z57+/v7+77kz5icXE+Pj08PD09PWRkgcWjo5yYj4+PiX6JiY+PiX51dXV1eXl1TWBNGA0QDi8RAAoCCgAMGRoaHEZESEha"
    "WlRISEVFRUVFRUIaXqFhYWFhYWFhYYNhjbehoaGhnveNQBMXFxcXFxcXFhMSEhISETt5MxEXEhMTExMTEhISEhMTF0BAFxMWFhcXFxcYQEBAQEBAQEA7jYOFhYWDhYWFg41aU1dNMXdpd3d3d4aGhoaLiIiLi5CQ"
    "j4uLi4iIiIiJiY+VlZWLiIiYl5eXl2VpwsLCw6PDdU1kT2ROdXRQT36mdpaEXYuXl8qoicmsz6yPj5iQmJifsrKdtZyesJ+JlcvNiXVkZGR+qJV+WFh+T12EmNaZdKuvrsyLmsvQ1Nbr3uidiYmJmJCZsrLQ0dKz"
    "1/D/waCQi4uQoL3179jW1aiVlZXHxsrHlqfK1tOrp452cqSSlMfHl4Z3d3d2d8THonx8enqifaTKfXB8ooCAfX17e3unxcbGxMLDpsfIx8rKysfGxsfKxsKkont9fXuSysrKyqfEw6SUlJSUo4GBxsakxMTDw4GB"
    "gKLDpJJlZXVld4aGXXeHlIekh3Z3h6TExMSkpMLCpJJze5KSpMPEh3eHf3Z3on19YgAdBgMEAzhjYzgXUVFSUlZWVYSEhISEhIihhISIkbj////A8fPz9Pr68/r6+vr6+vTz+vrz8cH6//r58/HBv7/////////0"
    "/4t2hISEhISEvvz8/ryEhISXl5eWjpauwP//8u7v7+/4mWpxcT4zPj05PD09ZGVlgaOjxZycmJiPiYl+fomPiX5+dXV1eXVNFXVgLwILAC8RAAoFAgoBFBoaGkVHRFRUWlRISERFRUVDQ0IahY1hYWFhYWFhYWFh"
    "oaGhobe3oL//ikATFxcXFxYXFhYTEhISEg47XTMRFxMSEhISEhISEhITFhcSFhYWFhcXFxcXGEBAQEBAQBd0jYOFhYODg4ODhYVTV1c3SYZ3d4aGhn+Gi4uIiJCQkJmYkJCQkI+JiY+PmJiViX6LjpCLl5eal36A"
    "osLCfqPFk35+iaV1fnlkfpOnjpeEeZCaq8rIqMmorJWPmdGcmZidn5uYkIugnZ2JqMutlXh4YI+lrJh1T3V0N12Im4t0i5eXqpqLra+aj5mPj4qJfn6Jj5CtrZ2sr6/m75B2VWJiYmJiYmd3mfbWqaiVk5PHxsqn"
    "lKfHzsrHzKd7e5KHlMfMd2I/Pz8/epSkon18fGJwfHykfXxwfMLCwn19e3uSp8fGpsPExMrKyszHx8fKl6qaq6ampH2iwqKSp6amxqbEwsKklIeHw4GBw8Omp6bDw8PDw8PDwoGBf39+f46Gd4eHlJSkpJSUlKam"
    "pqSAwqTCwsKSkpSkpqanlIeWlHd3on18YgEIAAAhOEtjY0wNQEBRUllWVXaEhISEhIShnKH///rBwfH09Pnz+vn6+vr6+vr6+vTz8fH+//+/nL/Bv7+/v778///////0/5x2hISEVkkXnP+/v/l2cnaXl5eWlIeH"
    "lJey8//37+/yvXFxcT48Pjw8PGRlgIGjo8XFxZycnJyYiYmJiYmJiX5+dXV1ZGQVFRVNDwIJABEYAQoBBQoKDBUaGhpFSFRUVFRISEhFRUNGQ0IaYY1fYWFhYWFhYWGFu6G3u6Ghu6GN9IIXFhcXFhYWFhYWFhMS"
    "EhIPM1Y3ERITEhISEhISEhMSEhITFhYWFhcXFxcXFxhAQEBAQDaMg4ODg4ODg4ODjV9TV1cOcnd3d4eHhn+Li5CPkJmbnZ2dm5ubnZ2et7e1nZiVfn5/l5eQl5qafoDCgH5+ZJOjxcXFxcfGxcWTfqOqlYl5iJWu"
    "qJWolZWVlZWVrLKYoHk1NjQyB0mbnZ2Vy9GZeYiKYJnYiHV0dIRdUl2sm4SEq5eryqut1IuLiIp5eYR1f39/iI6OkKyssfWLVT4/a21tbW1tbWs/Ynutr8XFxabExMyqlMbKyszK06d7pJSHp8rTdz9tbW1sfaum"
    "xKJ9fXp9on18faJ8wsLCfX19kpKSp8zHx6SSksbHysrKyc2XOjQ1NjY4TKKioqKixKSkpsanpMPDxJKSw8PCwoHDw6SSppTEw6PDpsXFpId/joaGgYGUpKanp5aGhqbExMKAwsTCwsPDpKaWSzQ6ODg4d4d3on19"
    "eiEAODAyPmNjY0whQFFRWVZWVnaEdoSInLz+///08fHz+fP09PP5+fnz8/T6/v758/P+//++kYRZUqDBvr6+vr7x///////8/7d2aEkyDQwQiPm/v/+EVVWGl5aWlIeHlJSUjpq9//u982k+Pjw8PD4+aYDCw8Om"
    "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"
    "Y2NjY56RiYmJiY+JhYWFhXiFWBkZFRoZFS8MAAABCgQEBQMCAQAACgwRLxQUFBUVFRkZGhoaRFpaWlpNFEFESEhISEhISFRaWo2EW11bWVlZUVFRUVFRUVFRUlJSWVlZWVlZWVlZiIVhg4WNhWFhYWFhYWFfXl5e"
    "Xl5eXl5YXlhYWF5YXo1aVFdUV1dPAHaUh4eUlJaqra6ysrHyiAUfAwIHC0ub37W23+O249/6izQ2NjYySZCbnbC1ub2239/f2ft2CzY0NjFVne7w8v92CzQyMSOG6fd3ACMfIwRy77S02ftVAB8EHwBy8N/o3PuE"
    "AB8FHwBo/0sFLSAjAHb/59jq8v+gVXf7seObMh8eHgA6ueXd3t7e2NTtcW1vb29vbm0/YmhycmZiP29vbm5rwvF8bm9vb29who+PdmJvb29vb26i9rVxb29vb29vfIugtZx2Ym5ubm5ubsr2xW1vb29vbpK/+/Dw"
    "9v+RZ5Ly0NTQ9YYyOjY2NjKQ9+/3+Pb19fX19f+LKiMhIwFJ7dDNzdiOMiEqLQB2/mgAHwUdAGj1tNfnrWggBQcLADvrSQAeAB8Adu2v0dDnjksqBAUeADqtysfGpsSkwqKigHF6YnxwanBwampqPlX/v/+/tZw2"
    "DxAQEA8QEBAPDw8PDxAQDw8PDw8PDw8PDw8PDg4ODg4ODUvxuLy7u7u6ube3t7e3t7e3t7m8v/P/9P//kEkAIDEtLS0tLS0qKSopKSoqKh8yZ2dnZ2dnZ2dnZ2ZnZmZmY2NjY5yRiYmJj4+JhXheXniFeF5YThQR"
    "BAEAAAoEBAoFAAEKDi8UFBUVFRUVFRUVFRUVGRoaGhtUWl9hU05ISEhISEhISEhUWlqRhFtdWVlRUVFRUVFRUVFRUVJSUlJZWVlZWVlSiINhg4ODhYWFYV9fX15eXl5YWFhYWFhYWFhYXlhYjV9UWldXTVcRNIeH"
    "lIeUlpaqra6ytLT+dwAjBQcAH1Wf37S26ePf7On3mTY2NjY2Mov/6e7u5eX47+7ftPJLMTY2NjqL8Nyzsf9VKjU0MjSL6fdyADAjMQB2//L77/dJAB8EHgV379zltPh2AB8FHgB2/4QAMSMjIB1ombCwmHY2ADCQ"
    "9u6QHyAJHwBJwbbb3Nre29jtyG1ub25ubWtrbD8/P2ttb25vb29tcOyibm9vb29vamJiam9vb29vbm7C/rBqb29vb29vbmpiZ2I/b25ub29uovzp83xvb29vb256jpCQi2licG/D/+ez9XcjNjY2NjZJS0tVVWho"
    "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"
    "Y2NjY56enpyRkZGPjIl4eHhkWE0KCgAEBAAKAgEBERUVFRUVFRUVFRkZGRkZGRkZGhoaGhoaGxwcHEUbQlpaYY2Ng1RISEhISFRUVFRh8aGEW1lRUVFRUVFRUVFRUVJSUlJSUlJZWV1dXV2Envn896CFYYOFhYVe"
    "WFhYWFhYWFiNX0hUVFdXTlNTGABye3eHlpeampqt0LO0s9ufMgALBwsFNXfv3OXp6Onj6ezu6fuILDQ2NjY2NjY2Njo6OjY0cvOLLTo6NjY2NjU2Mjo7NDY6NlW17t+6SR42NjU0NDQAiJAKMCMgADqb6dravbU0"
    "AAAAAAuQ8u7u/5hVLQAAAAAAAAA0aJv7vfp2Njo6Ozp3+7bh3uDi4ODi4eHY2/jco3Fqa2xsbXB8wsjv79TY4eHb7u7CfHBwcHyk4P+Ye6J7e3uq75V6e3t7epf/mnpwbm1tcHqU5u3X4uDg5+ja95p7am5ubm9v"
    "bm5ufMb37Onu70sfMjIyNDQ0NDQ0NDQ1NTU2MVX/kEkyNjY2NjY2NihLOjI0NTGQnzojMC0hIIvr0NHsi0keIyAjBXb1hnI6AB4HBwULCgYeAAAdCR4jAGjyrMjIpaXIysrGpsOBwqJ9fHBqamJianA4iKGeoJ21"
    "SQMNO1aLtfPBt7W1t7XzkVkXDxAQDg0PO1Z2hISEhISEhHSM97i4t7e3t7z///zxvLi38ZxyTExMTEw1HyoqKiorKysrKysrKyspKSkoKSkpIExmZmZmZmZmZmZmZmZjY2NjY56ekY+Pj4yMjIyKhXhgTg4CBQQA"
    "AAoAERUUEQ4VGRUVFRUZGRkaGhoaGhoaGhoaGhoaGxxFHEVFHEVaX1phjY1hVEhISEhIVFRUYfT8iltZWVFRUVFRUVFRUVJSUlJSUlJSWVldXV1dXYj/8ZqhhYODg4WNhV5YWFhXXo1fVFpXV1dOV04vAEqHe3uH"
    "lpeaq62usrGxtO6QIAcdBx4fOoby3+zp5+CysrLc3LT2hjIyNjo6OjY2NjY0MkmG6b76diw0NjY2NjYyOpBLADAwC0u3973znkstIyMgHyMdhogjNjY6Nkuw493g7qBVVWhoaGid79/q3/D4kHZVS0tVcoif++/X"
    "2ui1tbm26enj4uLi5Ofi5OHi4eLn59vo9vjoy8jIydTw+/Dn4ujo5+fr2+v279fQ1/L47OLv+/v49fXr1u318vf79+/o8PWvxqanrezy4dvk5OLg4d7h1+72rZR9fHx8fcPI7+zU4eju6XJVVVVVS0tLS0lJOzs7"
    "Ojo2LWj+vZBLMCMtMC0jMnaQMSIqLQCGnSoAAAAAI5vs4NnsizsACgAfAHf1sXdoNgALHgsLHR4AH0wxCx0jCXbSqKjIpaWoyMjFxcXEon18cWpqampqanA+dKGcnp28dlaLt///uLW3uLm5ubfAoV07DAwPSV2E"
    "ioqKhISEhISEipG4u7W3tbW3t7r//PG8uLi1/3ZKTExMTEw1IConKiwrKykrKykoKSspKSspKikqCUtmZmZmZmZmZmZmZmZjY2NjY5GRiYmJiniKiop4eHlgGAYKBwUFCgAMFRUVGRQRTRkZGRkZGhoaGhobHBsb"
    "GhsaGhoaGxwcHBwcRRwbVGFaWmGNjV9ISEhIVFRUVGHx/5FbUVtZUVFRUVFRUVFSUlJSUlJSUllZWV1dWYT//5+uvIWDg4ODhY2FXlhhjVpUWldXV1dXTQ0jVXd7h5SUlpeqqqitrrKytPuIAAAAAAAASYvy3+nq"
    "s66urq602dm0+5BVNjI0NDQyMjRJdpns7O7u94ZJNjIyNjtom/9yVWhycne17uzp7+6IaFVVaHeQvbCZnZ+wtbXp7u7u7u74+Pv7/vvu7Ozs7OXf8Pv79vb4+/jv5eXq6ujs7Oro6urs6Ojo5+Ti3uLi4ufn6Ofj"
    "2dfg7O7u7ODZ193o6ejo4+fg4NvY2+zu7ODd6Onn29vY2tri6Ojb29vh4ufo29vs8PDw7N7b6Oji4tvb2Nvg6N3b7vj28O/3+/vv29ji3uHn6PL4+PXw7uzs6b25tbWwsJuZkJvs3OyyiHJVVVV2mP+bdnZ2dmiQ"
    "n2hVVVVLVbXv1a7Thkk2NjQ0MIj77rmGVTYAAAAAAAA2iGgAAAAAAHfJqKmoqKXIpaXFgcPEcXFqcXxxcXx8fHxiVbicnLfA/P//wLy+u7e5ubm7uru8/IRSSl2EioqEhISEhISEipG4////vLW3t7e3t7f8wby4"
    "uLm3/4RKTExMTEw1HyknKSorKSkoKCgoKCkoKSknJycqCTpmZmZmZmZmZmZmZmZmY2NjY4+PiX6JeGR1eHh4eGBNBgoFBwUHCgwUFRUVFRkVGE4ZGRoaGkVFRUVDQ0VFHBwcGxsbGxwcRUUcHBxFGlRfX1paYY2N"
    "X0hIVFRUVFSD+f+8hFFZW1lRUVFRUVFRUlJSUlJSUlJZWVldWYj/9Lma/7iDg4ODg4ONjY2NWlRUVFNTU1MYA0l3e3uHh5aWlpeXl5Wpra6zsvt3NDY2OjtJTJjy6ePgsq2urq+zs9nl3/f7mXdoVVVodouf7+zj"
    "6OXl3PjAmYuIkLD27+X2+Pj4+/bp5+jo3eT2+/v4+/v27u7w7uzs7O7s7Ozs7Org3Nzc4+Ps7Orq6urs5bbc39zZ2bTZ3d/f39/c3Nzcttzc3NnZ2dnZ19nZ2t3g4uLh4d7i4ujo6Ozs7Ozs7O7s7Ozs7Ozs7Ozr"
    "6Ojo7Ojn4dvb29ra2tzc3NzZ2dnZ2dm0tNnZ2dzc3Nna2dfZ2drc6Ojn4NrY29vb29vn6Oro4+jo6N3c3Nzc3d3e5+js7O7u7u/v8O/o6uXs9vv7+P7/9t/s+Pj4+/vw7Pb29fj7+O7Yr6vKmpqun5+bmbHn1+Hs"
    "mIZ2VUtJS3e1m2hVS0tLSYjKrKyoqKXIx8fFw8LCcXFxcXE+PmlxcXxxO3l0kPO/wL6+wMDAvrm4ubm6u7q6/ZGe///xvKGRioSEjJG8///xv7/8vLW3t7e3t7e/vLe3t7i1/4ZKTExMTEw1HykjJykoKysoKCgo"
    "JycnJyQkIyInHjRmZmZmZmZmZmZmZmZmZmNjY5Gej4mJdWRkZHhgXE4MCwMEBAUKAxQVFRUVFRUZFRRIGhocRUNGRkZGRkNDRUUcHBsbGxwcRUVFRUVFRRpUWlpfWl+FjY1fVFRUVFRh//H//5FdQFFZW1tRUVFR"
    "UVFSUlJSUlJSWVlZXaH8+b6X8fuFYYODg4NhjYVUVFRUV1dXTQ40aHd7e3uHh5SWlpaTl6iprK6ysdyxn5+wsLC2sLTs6tvXr6utra6ystno5d/f8Pv49fD4+/jv6eXq6unl6d/s8vj49u7f3ejf39/f3+Xq6erq"
    "7Orf3OPj3Nzj6OPd4N/p7Ozs6eXo49/j4+Pf3+Pf3Nzc3d/o6Ors7uzu7+/v8PD19vb2+Pj4+/v7+/v4+Pv7+Pj28PDv7u7p6ba2trS1tbW1sLCwsLCwsLC1sLW1tra2tr29tunu7u7v8PD4+Pv7+/v7+Pj4+Pj4"
    "+Pj49vb19fDw7+7s7Oro5+Le2dnZ2bTZ2dnc3N/g4OPg4N3g4uLi5Ojo6Ojn4OPj4+Pj4+Xq6url39/j49zc4Ojj2dzc2dzn6tzc2dnc4OfRra2trtDY5uvm5tTT083V7e7v9fLu8u/Ur9LW1tbTzquqyKilpZPH"
    "x8bFw8PCfX19fHFxcT5pcWJLS4Scu77AwcDBwMDAv7m6urq6urq68f//9PT////0oaG4///6wcHBwcH5vrW3t7e3t7e8t7e3t7e18YtKTExMTEw2CyknKSspKysoKScnJCQkJCQjIiIiICpmZmZmZmZmZmZmZmZm"
    "ZmNjY5GckZGMZGR1dXh0Uy8GCgUFBAoAFBUVFRUVFRUZGhlOSBpFQ0dHR0dGQkJDQ0UcHBsbGxwcQ0McRUVFRUUaSFpaWl9fYYWRhVpIVFRf//T8wf//jFlAUVlbUVFRUVFSUlJZWVlSWV1Ziv/0//GWvv+RYYOD"
    "g4ONg1RaWldXWlcYMlVzc2dzc3t7h5SWlpaWqqmpqa2vsbG06Orq7u7s7OLb5tLQraurq63Q0NXg4N/f49zc39/j4+Pp6ero6Onp5enp5d/f3+Xp6urq6urp6erq7Orq6urq6uzq6ejj3dzc3Nzf49/l7Ozu7/D2"
    "+Pj4+Pj4+/v7+/j38u66tbCfnZuZmJCLi4iIhoR3dnZ2cmhoaFVVVUtLS0tJSUk7Ozs6OjY2NjY2NjY2NTQ0NDY2NjY2Njo6Ojs7OztJSUlJS0tLS1VVVVVoaGhydnZ3d4SGhoiLi5CQmJmbn7Cwtbbp8PL4+Pj4"
    "+Pj4+Pj28O/u7Ofi3drZ2dzZ3Nzc3d3d6Ojo6Oro6Ojq6urs7Ono6Ofn5+fo6Ojo5+fk5+jn59vTr62trrPV0tLNzMzOztPb19nZ2dfX0a/S1tTS0a+rqpeXqaiVlaXHyMjFxcTDgHx9fHFxcXE+OlWIvPq8t7/B"
    "wMDAwMHBwLq5urm6urq5wfz8///+/PPx+v/zwcHx8fHx8fP6vrW3t7W3t7e7t7e3tbW3/5BKTExMTEw0ICkpKSsoKCYmJCQkJCQiIyQiIiMiKQlMZmZmZmZmZmZmZmZmZmNjY5GPiYmMZE91eHRgFAEKAQUFCgER"
    "FRUVFRUVFRkZGhoaU0dFRkdHR0dHRkJDQ0McGxsbGxwcHBwcHBwcHBxFG0haWlpfX1+NjaGFWlRh//T58/Hx/7+KWUBRWVFRUVFSUl1ZWVJSUlGE9MH59/GOuf2/hYODjZFhVFhXVFpUTS9LcmdnZ3Nzc3qHh5SU"
    "lpeXl5eoqa2vrrGxtLS0tt/d2bTa2K+vrcyrr6/N0NTY2t3g5+zs7Ozs6urn4OLn6Orq6urq6unq6erq6urq6url5eXo49/c2dza3ejs7/Dw9fj7+/v7+/vyvbmfmZiQi4iGd3Z2cmhVVUtJSTs6OjY0MjAjHx0A"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAHISMyNDY2Ojo7SUtVVWhocnZ3eYiLkJibn7W97/b4+Pv7+Pj17+zs"
    "4tzZ2dnc3ePo6erq6uro5+fn5+fn4OLh3eHh4tvb2tXTztPU1NTS1NTOzMzMzNPY2Njd19jX0tDR1NLSr6uqmpqoqKWlyMjFpaOjgYGAcXFxcXFxPjpWiKG4oLW3t77BwMHBwcHBwby5urm5ubq5vv////zxwcHB"
    "wb/B8fHx8/n58by4vLW1tbW1t7W3tbe///Gdi4tMTExMOisgJycoKCcoKCYiJCQiIiIiIiIiJCIiKQRJZ2ZmZmZmZmZmZmZmZmZmY4+PdXWKdVB0dVxNDAsFBQQEBAwVFRUVFRUVGRkaGhwaSFQcR0dHR0dHQkJD"
    "Q0McHBwbGxsbHBwcHBwcHBxFRRtIWlpaWlqNXV2ZhVRhn7/8+fnzwfr/vIxdUVFRUVJSWVlSUlJRWYz/wcHy8PeXtfT+hWGNjVpUWFdXV049VXJnTGNnZ3Nze3uHh4eUlpaWlpaVqK2vra6z2dm02drZ2dnX0q/Q"
    "0M3L0NDLy8uvsrPZ4ujs7Ozo5+fb2tvg6Orq6Orq6ujl6Ojd3Nzc3Nzk6uzv8Pb2+/v49vW9sKyalYiGd3ZoaEtJOjY0MSMdAAAAAAAAAAAAAAAAAAAAAAAAAAAAAwADBAQDAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIDAyNDY7SUtVaHZ2hoiQmZ+17/L4+/j29fDu7Ojg3Nzc3Nzg4ODh4dvb"
    "29va2NjX19TTztTU1NTQ09TTzsrKyszX0tXV1djXz8+v0NHPz62srKysqKWlycjIxaPDw4GBgICAcYA4Vo2RkZygtbe3t7zBwcHBwcHB8b65urm5ubm3vP////zBwcHxwcHB8fP687+4taCwvLW1tbW1sLX6/7eQ"
    "dks1MIhMSkw2CSQoJiYmJygoJyYkJCQiIiIiIiIiIiIiJwk4Z2ZmZmZmZmZmZmZmZmZjZomJiHmKinl5eVMRCAoHBwUKABQVFRUVFRUZGhobRUVDG1RIQ0dHR0dHQkJDQ0McHBwcHBwcGxwcHBscHBwcHEUaSFpa"
    "Wlp5NS5MhVRhmZD/wfHx8cC/wf//oYp0WVFRUVFRWV2KvP/AwfHy8v6OsP/+kY2FWlpfWFdYXnl1XWhMTExjc3Nzc3uHh4eHlpaUlpaXqK2tr8/R0dXX2NKxs9LV0tHSr63Pz82rrcuvr7Kz2ufn6OLm4dvVs7PZ"
    "4Ojj3drZ3Nzg6O7w9vj4/vvvvbWbmIuGd2loZ2I+Pjg4IQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAABBh0fHyMwMjQ0NDY2Ojo6Ojs7SUlJSUlLS0tLS1VVVVVVVVVVaGhoaGhoaGhoaGhoaGho"
    "aGhoaGhVVVVVS0tLS0lJSUk7Ozs6Ojo2NjQ0MjIwIx8eCwUAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAfMDQ2O0tVcnaGi5iftu72+/j49vDs69vXs7Ozs9fX19XV1dTO09TU087O09POyqqqyszN"
    "r9DU0c/Pr62trKzP1dTPrKiorKilycjFxcXDwsOBgMLCgIA+dKGMkaC1t7e3t7vBwcHB8fHB8b+5ubq6ubq4u/////rBwcHBwcHx8b+6t7CgsLCwvLWgoLe/8aCLaDstBAIrIIhVTDoJKiQoJyYoKSgnJiQiJCIk"
    "IiIiIiQiIiIiIh8xZmZmZmZmZmZmZmZmZmZjZoyJeXV1XHh5YBQBCgEFAQoBLxUVFRUVFRkaGhscRUVDRURaRkJHR0dHQkJCQxwcHBwbGxscHBwcHBwcHBwcHBxFG0haWlp4STpKhVSDvpCg/MHBwfHx8b/B////"
    "vJGMjIyMof7/+8Hz8/Px9P+Qufz+oWFaX19aWIONjYNTDjZWTEljZ3Nzc3N7c3uHlJSUlpeXqqutqa+vra/Pz8/Pz9HRz9HRz8/P0a/MzdDQ0NLV2Nvh4dvY1dWvr6+z2Ovt7/X29vjytrGYk393aWk+Pj4+Pjg4"
    "ODg+PjgwIQAAAAAAAAAAAAAABR4hMDEyNDg6O0lLS1VVaGhydnZ3d4SGiIiLi5CQkJmZnZ+fsLCxtLS0tuPp6enu7uzu7+/w8PX29vb29fX19fX19fb29fX19fX29vb29vb29vX29vb29fLw8O/u7u7p6enftrax"
    "sLCwn52bmZCQi4uLiIaGhHd2dnZyaFVVS0tJOzo2NDIwIx8HAAAAAAAAAAAAAAAAAAAAAAYIITA0OklLaHaGiJCdsOn29vb17+zY0tDQ0NDOztPT087OztPMzMrGyK+srLHPrKyxrqyamqzPz8+srKioqKilycjF"
    "xaOjw6ajgMKAfaJiSZGRnqC1tbW3t7jAwcHAwcDB8cC7urq6urm5uPH///rB8cHx8fG8tbWwsLCwsKCfvLzBv56IVTYfAiAtMTExBIZySjEgJyMmJyciJygmJiYmIiImJCQiJCIiIiIjIiIfZmZmZmZmZmdnZmZm"
    "ZmZmZo+KZE1NT3V4TQwIAwQACgMMFRUVFRUVGRobHEVFQ0VFQxxUVENHR0dHR0JCQxwcHBwbGxwcHBwcHBwcHBwbGxwcRRxUWlqFSjo6ilqF/552oLjB/vnB8fPx8b+/+f//////+8G/wfPx8fH68cGGsPT+hVpf"
    "WlqDjY2DYVNTUy8NUFVjZ3Nzc3NzaYeHh5SUlpaXqqilqMmpqKyvrKzP0NHPsdHP0tTR0s3N0NDQ0dTV0tLS1djm6+3t7e317rSslY6GaXNiYj4+Pj4+Pj4+Pj4+Pjg4ODg4ODg4ODpJS1Vocml2d4aIi4uQmJmb"
    "rLGxtu7u7u/19vb2+Pj29vb29fDw7+/u7u7s7Ojn6Ofh2tra2NnY2tnZ19fX2dfX2dnZ2dnZ2dnX2bS02bTX2bO0tLO0tLS017Ozs7Oz19nZ2dnZ2tra2t7b3uHi5+fn6Ozo7Ozu7u7v8PDw9fb2+Pj4+Pj4+/v3"
    "9/Lw7rq1sJ2ZmJCLiIR3dnJoaFVLSTo2NDEjIR4IBgYAAAAAAAAABiEyOElVaHeGi5ius+vt9fXr09POzMzMy8zKzMfHrKyxz6ysrM/S0ayoqJisz6ysrM+sqJOTpcXFo4CBpsOjgIGAcXFxNo2RnrW1tbW1tbfA"
    "wcHBwcDB8/q8urq6ubq6uL7///nBwcHxwbewsLCwsKCfsLq/vJB3SzQCACAuMTEtLS0xAHd2NR8pIyciJyQkJCYiJiImIiImJiIkIiQiIiIiIioJS2dmZmZnZ2dnZ2ZmZmZmZox5dXV1dXRXLwYKAAQCCgAUFRUV"
    "FRUZGhscRUNGRkZGQ0ZCWkRGR0dHRkZDRRxFHBwbHBscHBwbGxsbGxsbGxxFRUUcVFqDSjo1eVqD+/yLi7yeocH/+vHxwfHx8cG/v7+/wcHx8fPx8/rxv/OOtf/+kVpahbyRg4ODYVpXV1MYADdWZ2dnZ3Nzc4eH"
    "h5SUlJSWl6PFqqqqq8nJrKyvzc2vz7Gx0NLQ0MvLy83N0Nbr7fX19e/drJeOd2lzPj4+ODg4ODg+Pj4+Pj4+Pj4+YmlpaXd/jouQmZ2xtOrv8vj4+Pj29vX18PDv7uXf37a0tLSzs7Ozs7S0tLS0tLS02bS0tNnZ"
    "2dnZ2tzc3Nra2dra2dna2trc2t7a3d3b3eLk4ufn4uLi5+Td4uDd3eLi5OTk5ODi4t7e4N3e4OLk4N3g597d3d7d4+Pd3eDd3eDd3N3c3NzZ3NnZ2dm0tLS02dnZ2dnZ3ODn6uzs7u/w8PX19vj4+/v4+Pjw772w"
    "nZmQi4uGd3ZyaFVLSTo4MjAIAAAAAQYICB40OklodoiLl63T6+vr687Hx8bFrKysz6ysrNDQz6ysqJis0c+srM+oqKilxcfGxaOjpsSBgMLCgIBxMoiRnKG1tbW1t7e+v8Dx8/r///+/ubu6urq6ubv+//TAwcDA"
    "taCwsKCgoLe+t4tySTEEBCAtMSwsLC0tLS0xAHd2BCwjIyQmJCQkJCQiIiIiIiIiJCYkIiQnIiQiIioJOmdmZmZnZ2dnZ2dmZmZmZoiIeXl1dFcUAQoFBQAKAS8VFRUVFRkZGkVFQ0ZGRkZGRkdDVFRDR0dHRkND"
    "RUVFHEUcHBscHBwbGxsbGxsbGxwcHEVFRVSDTDY1dl+F/8H/VYT/nJyevPr/+fHB8cHx8fHx8fHBwfP7+sDA88GWu///8WGDm3eQhYWDX19aV1dTFAANSnNjPmdnc3tph4eUlIeUjqOnxqqqx6moqazNza/N0M+v"
    "zdDQ1tTW7e3t1K2XlIdpZz4+ODgwMDAwOD4+YmJzaWmGf3+VmJufse7v+Pv7+/v7+Pby8O/u7Ojj3dzc2bS0tLS03NzZ3Nzc3Nzd3d3c2dnc3OTk3t3g3eTd3dzd3d7d3d3d3d3d3dze3d3e2tve3t7e3t7d3t7e"
    "3uTn4ufk4uLi5OTk4uDi5OLk5+Tn4uDn5+Le3uLh3uLn4uLi4uHn4OLn5+fk5OTi4uTe5OLn4uTk5N7i4OLk5OTk4t3n5+Po6Ojq6uzs6ezp6enj3NnZ2dnc3Nna3uTo7O7v8PX2+Pj7+/bw7rafm5iLiIZ3aWhV"
    "Szo4IQEAAAAAATA6S2l3jpeqyszSwd/PrM+srM3Qz6ysrKys0tjPz7Gsz6ilpZOlxcXDw8PDw8LCwoCAOHKhkaC1t7e3tbW+8fP8///////xurq5uru6urjx//TAwMG8oKCgoLvBtYtyOyMECywxMSwoLCwsLCws"
    "LCwxAHJ2AC0jIyQmJyYkIiImJCIiIiIkIiIkIiQnJicmIiceNGdmZmdnZ2dnZ2dnZmZmZnl5eXVNTU0MBwQGBwUKDBUVFRUVFRkaHEVGQkdHR0dHR0dHRFpERkdHRkZDRUVDRUVFHBwcHBsbHBsbGxsbGxsbHEVF"
    "RUNhTDo1cmGF/7//mEqQvKCckZyhvPH///75wcHx8fHz+vPBvb3x/r6Ovfy//4NhkHOGjYNfX1paV1dNTk0KADtoZ2dzc3Nzh4eHh4eUlKanp8WlqKWpyMnLy8vN1Obt8O2zqZaBe3piYmI+Pj4+Pj5naWl3ho6W"
    "mq2x6fD2+Pj2+Pj18O7u6N3d3NnZtLTc3N/f3+Xl6eXo6Ojo5d3c3Nzj5ejf5d3j3d3d4t223Nzc3OTi4OTh4OTg3eLj5ODd3eDg3uTd3d7e3t7e3d3d3t7b3uHd3uDe4t7h5Ojk5+Ld3uTk4uTk4uLn4+Dn5Ofn"
    "4t3h4uTi4OLi4uLk5ODj5OTi4Ofi4ODd5OTe5ODg4uLi4uLi4ufk4uTd493e3uLo6Ofo5+jq7Ojs7Ozs6Ofo6Ofo6ujo6OPg4NrZ2dnZ2bTZ2dna2+Ht7e3w9fX19fXt1rKumpiLi4Z2clVLPj4+Pj4+YmJ6h5OY"
    "rM/Y6+vVy6yoqKy0sbGsrM/Sz5WTfpOjpcOBgYGBgICAgHGAS0qekZ61tbW3u7/6/v/////////8u7q6urq6urm+//O/v763t7m+vJByOyMACy4xMSwoKCgmKCgoLCsrKystBEyGBCsjJCQkJiYkIiIiIiImJiIi"
    "IiYiJyYnJiIiIiIiIWZnZmdnZ2dnZ2dnZmZmZnl5eXV0VxgGCgQEAgoAFBUVFRUVGRkaRUNGQkdHR0dHR0dEQ1RUQ0RHRkJCRRxDQ0VFHBwcHBsbGxsbGxsbGxsbHEUcQxpYVS42aGGF/7ic/4Q7oZyenqCekZGc"
    "obi88fPz8/HBvru5u8DA/5h2+768+I1ajGZzjWFfX1pYWldXTU1NDQAlS3Nzc3N6enuHh4eUpKSWo5OTqKjIzM3T0K+ppaOAe3pxampicXF7gJSWqqvKztPU6+3t6+vr29vY2dm0s7PX2dna2tzd3eLk6Ojl5d/f"
    "6urq6urp6urq5ejo49zc3N3g5+jo6OXo6OXk3d3c3Nzg3OLk3d3j5Ojk3eLk3d3d5OLi4t3e3uLh3t3i3t7e3t7e3uHh4N7e4d7e4uPn6Ojg4uLi4t7i5+fi4uTk5OLi5+fk3ePg4+Lg4OTi4OPg5+Tn5ODd4OLk"
    "4uTi5OPd4uTk5OLk5OLi5+jk5OTZ3OLk5+fk5+fn5+fq6Ojo6Ofk5+fo6Ojo5+Li4uDi3d7h4uLi4uHi4uDb2dnXs7Ky0NDQzdDT09PT1NTW7e3t7ebLyJaBgYB6aWdjPmdzaYaOlaysse7vsayxrM/Qz8ilk8XF"
    "xcXDo4GBgICAgHGAZzWRkZygt7zx///z8/P6/vz/////vri5uLi5urq7/PG8wf//uot2diAAHi0xMS4sLCwoKCYpKScoLCsrLCstC0uIIyAjIiYiIiQiIiQiIiIiIiQkJicnJycnIiciJycqCUxnZmdnZ2dnZ2dm"
    "Z2dmZnl5eXRgTQoKBQICCgMRFRUVFRUZGRocQ0ZCQkZHR0dHR0JCQkRaREdHR0ZCRRxCRkVFHBwcHBsbGxsbGxsbGxscHBwcRRpYVQAuVWFf/6GQoPRWiLecnJ61u7ignpycoLe5u729u7u9vr67wJ2O8r2+9rxf"
    "jXNmjF9fX1haWFhXV01NTQ4BCkpzZ2dzc3p7h5KSkoGBk5Olx6qnppaUkoCAgICBo5apr9PM09PT08zMzMrHysrHysrKzdDQ0NLXtNzk3Nzg597g5N3g3efn4ufk39/f6Orq6Orq6ujn6Ojk3bbc493k5+fo3+Xo"
    "4+Pk3t3c3Nzc3d3a3d/o6Ojn5OLk5OTe3eTi4uDd4uLe4uLi3t7h3uHe3uDi4d7e3t7n6Ojn3dnZ2tnZ3ODn5+fi4uPd4uLn5+Lk5OLn3dno6Nrg4OTk4uTo3d3s6Nnd6OTk5OTk4uTn5+Li5OLi5OTn6ODw7OLn"
    "4uLn4uLm4OLi5+To6Ofn5+jo5+fo5+Ti4uLi4uLi4uDi4eDr4eLm4dvb19fX19TU1NHQ0MvKysfHysrKzM7M09PKytPOze3RqZeWhoZ3d3d3ho6VlaisrM/Ny8ilk6XFxcXFo4GBgICAgIDCeyOLkaG//P////3x"
    "8fHz+vr6+v7/wLe4t7i4ubu5wf//uItoOyICLCIxLS0tLCwsLCsoKCgoKCcoLCkpLCopHkmGNAsjIiYkJCImJyQkJiYnJycmJiYmJiQkJykpKScqCTpnZmdnZ2ZmZ2ZmZ2dnZnl5dHRODAcFBQUDCgoUFRUVFRUZ"
    "GhocQ0JCQkZGR0dHQkJCQhtaVEVHR0dGRRpEREVFRRwcGxsbGxsbGxsbGxsbHBwcHBpYaAQDSWFa/6GRkb64NouhnJycnLfB8cC7u7u7u72+vb29u7m5v5uX973AwP9hg3dMhmFeWFhaWlhXV1dNTU0ODg5VTD5z"
    "enpzh5KSkoGBo8WmpJSUlJSjp6qryszOzs7MzKump6enqqrHysfHx8fKysrO1NTQ0NfX2t3d3Nzi4N3d3t3c3eLi5uHd3Nzf3OXo6Ojl6Ojo6N3ftLbf6OXp3+Pj493d3d3h29zc3eTn4+/47t3l6OTo5OTk5OPg"
    "4uTe4t7i3d3e5OLi5OLe4d7e3uDi4t7i3eTo37W27vb4+Pj47Nvi5+fo5OLi5OLg5Ofk4OTd6PWwtfXa2+Hi6Orp+Pi1ufvw3ufn5Ofi5OTg4uLi4uLk5+fo5e+Yn+7g4uHi4dvY2Nve4eHi4ufn5+jo6Ofo5+Tk"
    "4uLh3uHi4eLi5uLi4eHh29vb2NjY2NXW1tXU1tTQzczHx8fHyszMy8enp6anq8nLy8/Z39/l3NmsmJWTk5OTpcjLy8ilo6Ojo4GjgYCBgMKAe3NLO0p5vP3////////xwfHx8/Pz8/r+8be4uLi3t7i6v5BoOh4A"
    "Hy4xMScsLC0tLCwsLCkoKCwoKCYoKSkpJyMkHjqGSQIsIiIiIiImJyYmJyYmJycoKSgnJycnKScnJykqHjhnZmZmZmZmZmZmZ2dnZ3R0dFcUCAoBAQAKAC8VFRUVFRkZGhxDQkJGQkJGRkZCQkJCQkJIX0NER0dH"
    "QxxISEVFRRwcGxsbGxsbGxsbGxsbGxsaHBpYaAAKSWFh/6GRnJz/djahmZycnJyeuL++vr27u7u7u7u7vbu7/JCX/77Av/+NX4Y6c4VYWFhYWFhXV1dXTU1NNxE1VUtnZ3p7h5KHh5KUpKaklJSmpqPFp6enqqqq"
    "qquryaunp6enp6qnx8anxqqqx8fMztPT0djV19fa2uHi3tve3trX19vb19XY3NnZ3Nzj6Ojn5OLdtLS02dzctvJVVe+0tNzg2dzi3N3Z3Ojf94hLkO/Z3t/j3dm02d3k593ZtNnc2d3k3dnZ3N3e2dnd2bTa3t7c"
    "2bLwizSLmUtLS0tone/c2ufc4Ojc2dnc5+jo6OPftmgxNHfv2efq7u77kEswMlWY6dzZ2dna5Ojg3NvZ2dvd3Nzc95wASfKz2drX4djY19jY29vb4eHh4ufo5+Lk5OLe4eHe29vh4eHh2+bh4dvb29vb2NjY2NjY"
    "2NbW1tTU0tDOysfKx8fGxqamlqbGy8vPrKysrKysrKysqKyspaiopcnNzcjIpaOjo6OjgYCAgVU6Mh8JDpH0vL/8/P////+/v7/BwcHx8fP08bi4ubm6vL7xuEkxCzExLSkuMScsLCwsLCwsLCgoKCgoKScnJyQn"
    "JCIsBWifSwQsIiIiIiYkJiYnJyknJyYmJycoKyknJycpKSoqKjBmZ2dnZmZmZmZmZ2dnZ3R0XBUKCgMBAAMKDBUVFRUVGRkaGxxDQkJCQkJCQkZCQkZGRkRFYVRHRERERhxEVERFRRwcHBsbGxsbGxsbGxsbGxoa"
    "GxpXaAAKOnhX/6GcnJGc/112oJycnJycnKC5vr67u7u7u7u7vru7/YaY/8DAv/uhX4xmTIpaWlhYWFhYV1dXV01NTUAATGZLS3N7e4d7e5KSpKSkh4GBgaOkpqeqp6qqq6urq6vGqquqp6enp6enp6eqx6rKzM7M"
    "ztLS0tfY2Nvh29ja27Oz0dTUzc3S29vb4uDd6N3c2tm0srOz2drXtvpJSf/7+OrV8O3d6OPw8NWx93YAiPu03ujd7Pj+9t3i3d71++7s9d7a7Pj++Oja7PDi+Pvv3NjR7e//hgCIkAA0OzoANp/48Ob17dfw/v/1"
    "2uLh27P1dgB2VQCY+u7s6fKcMiNoaAhJ8bbt9fbv2uT1+O/7+Ozq+//y6bVohu717+/229XY2NjX19rY29ve3uLh4uHh4uHh4eHh29vh4eHh29vb29vb29vb2NjY2NjY2NTU1NDQ0M3QzKfGxqamp6aUlMSmy82s"
    "rKysy8/PrJWVlaWopaWoyMjLz8ilpcXFo6OjgYCAewQEDlKKkbi8v/H8/P////+8u7u7vLu7uru///++wPP8+cDxt0oxLS0tLCkuMScsLCwsLCwsKCgoKCgmJCQmJyQkJCQtAHSeaAAsIiQiJiYkJycnJycnJykn"
    "JykpKSknKSkrKy0tAgRMZmNjY2ZnZ2ZmZ2dnZ3R0ThECCgUFBgoAFBUVFRUZGRoaHENCRkZCQkdGQkJCQkZGRkccWl9DSERER0NCVEhDRUUcHBsbGxsbGxsbGxsbGxoaGhlUaAAfOnhU/7eRnJyQobw2iKGcnJyc"
    "nJycoLu+vbu+vru7vru7wXKZ/77AvsD5X4VzOndfWlhYWFhYWFdXV1dNTVwfNFVMZ3N7e3tzc3t7kpKSh4GBlJSkpKamlsXIx8bGqquqq6vHx6rKqqampqenxsbHyszKzbPS0tXV1djZ1dHV0q6uzc3Jq8zQ2Njb"
    "3dzc3dmxsbGxsrOzs93kvf5LTLmEhp/ti5Dr3O6Li92x73cLi/+25NrvvYh2i+7c3rSGdpCQiLTytYZ2i/DukIiwd3aY8rbwi3KLiweIkAt3//2GAHaYiLGGkPuYdnaQ8NfY3rb7aDH/iwCQ7rTbtPh3AIb//5mY"
    "8vKbd3aL6+yQiLB3d7Dvd3aQ7rSLkOCImZt3tNjV1NTY19jY2Nra2tvb29ra2tvb29rb2tra2tvb29vb2dnY2NjX19XW1dLS1dLS0c3Ly8vMxMTGpKanppSUpMTEy6ysrKysrKiolaWllaWopZOlpZPLy8ilpcWj"
    "gaOjo4GBSwEfCyA6aJDxvvP8//////67u7u7ubi5v/u+kHae//T89PHzt0knLS0sLCwsLikrLCwsLCwsKCwmJiQkJCQmJyQmIiQtAHaZdwQsIiQmJCQmKCgpKCcpKSkpKSkpKSkpKyotMQsASYifkI53c2dmY2Nj"
    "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"
    "wMDAwAIGBQMBCgAOFRUVFRUZGRocRUNCQkJHQkZHR0dHR0dGRkdHR0dHR1SFg0hISEhIWl9USEZHQ0VFHBwcGxsbGxsbGxsbGxpYVQAjNIwahfWRnJycnJycnJ78Smi3nJ2dnZ2dnZubm5ubm7Wfhr69u7u9vb68"
    "96FaiDg4eVpXWlpaWlpaWlpaV1dYTU03Nz09PTk9h4ekdWR+o6PFxcWjemeSpKaUp6uqqqaBo6anxsbGpJJ7e5KikpKkpsTHq6vMy8vJyMiszdDQ0MvJyMnJq8nJzc/R0q6trc/Pz8/Rz62tsdjevfFLOjo6MUmb"
    "tL1yKnfws9ex8nYAAAAAAGi1OgA2ADqwvnIeAElJNPCQNAA2ADa9dgCb97cxS/9oADEyOgCGkAB3/Lbpuv9VH7C98oYgITALdvfp6e+fSSo6MUlVMYv3ve+INgAeHQBy+WgAOjoyAJ9oAJv4hgCI/58dVfgIVfUG"
    "S/u00MrKysrNy83Q0tfX1dHQ0NDQ0NDQ0tXS0MvLy8vLzc3Nzc3Nzc3Nzc3Ly8nJycnJyKqqx8mmfX19fX19enx9fXxwosTEpqeViYms0MWHlMWXjsmrmpqblHp7eqKAgICAaSAIHy4mJiYuLCwrLh86TExMSoY6"
    "NUxKSkk2NTU1MTq48fH6wby4mDIuLSwsKSkpKCgpKCknKSckJiQmJCYmJCQkJCIkJCQpBExzd4gCKyckJigoKCsrKysrKi0xAh9onbufnqCgoKCgoKCftcG+wL6+wMDAwMDAwAoFBQQBCgQUFRUVFRkZGhocQ0ND"
    "QkJCQkZGRkdHR0ZGRkZHRkdHSFRhjVRISEhIX2FURkRIR0VFRRwcHBwcHBwbGxscHBpYSwAfOIxGhfWcnJycnJycnpy8nDuQsJudnZ2dnZ2dnZ2dm7WEcv+7vb29vb6+wPFYhUkqcl9UWlRaWlpaWlpaVFRYU05N"
    "Nzc5Mzk5h5R/ZGR+o5PFxcXFemeUlKTEp8aWp6SBo6Smxsaqont9e5KikpKkxKTEx8fKzMnIyMjJzc2vr8jIyMmrysnKza+urZqarM/S19fXr62trtjY3+yLkJl3hrHwvf92Opvms7Ov0JCGhoaIhpDwtYZ2hrHZ"
    "3LC3nf9JNL33sIZ2iLbukIau4baLkO73i3eLtYabsIiY2M/S2u+QiL3q2fCZd3aQ7dHX2Nfutoh2hrnyiIvs1dLvsot2d5D47r2IcoiZhrKQhrTum4ab6raIkOyIi+yIkO7Z0KurqqrKyczL0NLV1NDQ0NDQ0NDQ"
    "0dHQzcnJy8vLy8vLy8vLy8vNy8vLycnIyMjIx8bGxsekfX19fX16enp8fHxwosOkpKSTiYGmpJJ3e8PEkpqrmpCZlHpqeoBlaYCASwAfICYmJi4uLCwrLCAyTExMTIg6AjpKSko6NTU1MTu88b64oJ61kC0rLS0t"
    "LCkpJycsKSksJyQkJCQkJCQmJCQkJCQkJCQnBExzcpAyICckJigoKCsrLCsqMScAO4u8oJ2goKCgoKCgoKCfsMG+wMC+vsC+vsDAwBEMCgEKAS8ZFRUVFRkaGhxFQ0NGRkJGRkdHR0ZHRkZGR0dHRkdHVFRajVpI"
    "SEhIYWFURkhISEVFRUVFHBwcHBwcHBwcHBpeSQAKOoxIg/acnp6enpycnJycwZBVmZ+bnZ2dnZ+dn5+fnbl2hv65vb29vb6+vPthYVU4Z4NUVFRUVFpaWlpUVFRaV05NXDZPPWhoh4dkZGR+xcXFxcWje3OHpKR7"
    "gZSHpKSkw6amxqaqon19e5KSopKiwqKkx8fHysfIyMjJzKvMycjIycqrqqqqyampqazLz8vR2NjXraytrdHS19ft5+H2+Ozvm3I1cviys7Oxsdrv9vj4+O/Z3vX48NHshh1Vd0kAdve07vv+++ze7PXb2Nfv7Nja"
    "8Pv27Pju7Pbn0dfX2Njv9efi59zv+Pbt0NLS0tjX6Pj7+Ozo+PDY2NjS2PX4+/Dg5+f1++/m9dju9efb6PXr1tv17dj17+L179jWzaqqqqvKyqvMzc3Q0NDQ0NDQ0NDNzc3Ny8nJysrMy8vJycvJycvLzMnJyMjI"
    "yMXFx8bGxMakfHx8fHx6enBwanBqfcOkpIeHoqKiopJ2d6Kie4SZmYqblnp6cX5+gIB3LQYLJiYuLi4sLCwrKCsgSUxMTIs2AiBJSkpJOjo2MUm5oKCgoJ+1kCcsLSwsKiksKCcoKCgnJycnJiQmJiQkJCQkJCQk"
    "IiIqBEtzVZBJBCwnKCcoKysqKS0xAjF2tbednp+goKCgoKCgoKCfoMDAv8C+vr6+v7++vkAvDgwKChUVFRUVGRkaGhxFRkZDQkZGQkdHR0dGRkZHR0dHR0dHVFpajYNISEhIYWFISEhISEZFRUVFRRxFRRwcRUUc"
    "QhphOgkJSYtOYfacnp6enp6enJycnv92crubnZ2dn5+fn5+foKBVn/G7u7u9vb6+vPuNX4ZjZopUV1RUVFRUVFRUVFRaWk5OWjc7ZWhpd4dkZGR+xsXFo8WBaXNpaXdpkoeHlIeUlKSklKKmfXx9en17on2ioqKk"
    "x8fKx6fFxcXKqqvJzKurq6unp6eqqpeXqMvN0NDQ0dLQmpqamq/S0tWysrOz2dnvizton+7c2bOxsbGxsbGxsbHZ2bOz2dngm3I6NEl36d/d2dez19na2dnd3tjS1djb17PZ2dnZ3Nna4eLh4dvX19vh4uLa17PV"
    "19fX0tLY19Wzs9rb19nb4d7e2tmztNng3tqzs7PXs9jSs9bW1NDV29bQr9Sz1diz1dXSzarHx6vLycnLy8nL0NDQ0M3N0M3LycnLycfHx8fKycnJycnIyMjJq6urysrHx8bGxsTExMSicHp6fHxianBwampqfcOk"
    "kpKHoqKiont7c5Kic1uQq4+Yl3pxZGSBgGlLAB4fLiYuLi4uKC4rKysiNExMTIg2Hh8xSkxKOjUyAkm1nqCgoJ63iyAtLS0sKikoJCQpKSwnJicmJicmJiYnJCQiJCQiJiIpBEtzVZBWAC0oKCkrKykpMSACS5C7"
    "np2fn6CgoKCgoKCgoKCfnr3Avr6+vr6/wMC+vnRQGC8NERQUFRUZGRoaGkVDQ0NDQ0NGRkZGRkZGQ0ZGR0dHRERIWlpahYVUSEhIg1pESEhISEZFRUVFRUVFRUVFRUVFQht4OiYCVYtNXvacnp6enp6dnpycnLq5"
    "cou6nZ+fn5+fn5+dsJByvrC7vru9vb2+u/KhWoxjY4ZaVFRUVFRUVFRUVFRaWlNOWk0faGlpaYc9ZH6To6ano8OAZYeAgICiwpKUh3N7e3t7e32ifHx9en17fX16fXuSxsbGppSklKbHqqvLq6anp8anpqeqjo6V"
    "qMvNzc3Ly83Lq5qaq6/R0tKurs/S2t7Y2+zw7N3ctLKurq6usbGsrbLe3N3c3d7Z6Pjv6fX12dfX19fX2NfX2tre3tva2NjX2NjY29vb29ve2+Hb29vb29fS19fY2NjV0tHS0dHS1dfV1dfY2NfY297e4t7a2NfY"
    "29jY2NLS1dTQr9HU0NDU0K+vr87QzdDR1NTU0KurqqrJzMzLy83LzdDQ0M3Ly83Ny8nJy6qnxqenyMjJycnIyKqrqqqVk5WJlZWVpaPDw8R9ampqcHBiYmpqamJiesKiwpKSon19fXp6c2l+ZXWJfliJlX9+fmV+"
    "fnUyAAsmLi4uLi4uLi4uLisuIDpMSog2MTEmOjoxIiAnAEu4nqCgoJ65iAsxLSwsKSgoLCgoKCYnJycnJiYmJiQoJyYkJCInIiIqBExzVYZ2AC0pKysrKCwsADZ5uKCdoJ+goKCgoKCgoKCgoKCgnrnBvr6+vsDA"
    "wMC+wIl4XE0YFBQYFBQVGRoaGhwcRRwaGhpFRkZGRkZFHEVHR0dEREdIWlpaYY1aSEhIg1pIVFRISEZFRUVFRUVFRUVFRUVFQhx4NS4CaIRcXvienp6enp6enp6dnJz8kFWYt5+fn5+fn5+bt4Z3+pufub29vb29"
    "u7r0X4VzTHNhVFRUVFRUVFRUVFRaWlNTV1cNSmVPPWRkfn5+gIGBxYF+fnuiosKiosKSZWl7e3t7e3uienB8enx8fHx6enp6pMTExJSHh6bHqsfJpqSkpqaUlKuqjpOlyMnLycjLy8mrl5erq8vLza+src3Q19jZ"
    "17Oys7Ozsq6srKysrLKxrbHe3uTe3dze3bPZ2tez2tfY2NfX19fX2djZ19fXz8/P0tjY29jY1dLR0dLS19XX0c/P0tXS0dDQz8/Pz8/P1dLR1NXV1dLX2Njb2NjX19XX2NjY2NXQz9DNr6+vr6/NzMnMq8zLy8vL"
    "zc3Qzauqp6fGp6rKyMnNzc3Tzc3Nzc3Ly8vJzcenp6amx8fHx8fIyMfFpZN+iYmlqKilpaWlw8J6YmJicGpiYmJiamJieqJ7c3t7oqJ7fXpMOU9NZJN+ZImoqKiopX5lZE8ECgsuLi4uLi4uLi4uLi4rJjE6NYY1"
    "MSgkHwsgIyctAEu4nqCgoJ67hgQxLCwpKCgoKCYoJiYnJyQnJigmJicmJycmJiInIiIqBEtzVXeLCS0pKyknLCAfaJ27nZ6foJ+goKCgoKCgoKCgn6CgnrXBwMDAwMDAwMC+vomJiXhcTRQULxgVGRoaGhocGxoa"
    "GhocRkZGRkUcGkVHRERERERUWlpaX41hVEhUhVpUVFRUSEZDRUVFRUVFRUVFRUVFQ0V4MS4CdIRcWPienp6enp6enp6dnpyg/2hMtbCwoKCgoJ+dtXKLuZudn7e9vb29u7n7hWGGTGeFVFRUVFRUVFRUVFRYX1RT"
    "V1cYNE89ZD1kf5OTo6OAxYB+fnF9gKKiooF+fn57entnZ3p7YmJqanB6enx6enp9osTEpJSUh5TGxsbHppKkw6SUlKeUjqWlyMnJxcXLzcqWjpfIqcmpqanJr8vP0tLSsq6yrtCtmpmYmJiYra2srKzXs9ra293e"
    "4uHa2trY29ja2NnY2NfX2NLS0s/Py8/P0dXY2NfX0tDNz8+vzc/Pzc3P0NDQz8/Nz9HPzcvLz9HQ0tTS1NXV1dbY1tXV1dTV2NjY1dfS0M2vrq2rq8mrq6vJyavJycvJy8nJycenp6bGp6eqyMXLycvTzMvNy8vJ"
    "ycnJzcqnpqanxsbHxsbGxcfFxaV+iaWJqcjFqMjFoqJ6YmJiamI4YmJiYjo4YoB7c3uSopJ7aWVPPWSAfmR+WImTk5WTfn5kZDYACiAuLi4uLi4uLi4uLi4rKyA1SYYxHyAgIiIgIyMtAFW3nqCgoJ++hAAxKCgp"
    "LCgoKCYnJiYmJickJiYnJCcmKCcoJicpJyYrBEtzVXKQMiIpKyksIjaIvJ+dn6CgoKCgoKCgoKCgoKCgoKCfn7DBwMDAwMDAwMDAvg==";

static int b64v(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' : (c >= 'a' && c <= 'z' ? c - 'a' + 26 : (c >= '0' && c <= '9' ? c - '0' + 52 : (c == '+' ? 62 : (c == '/' ? 63 : -1)))); }
static void ppLoadBanner() {                                       // FeatherCubeLand banner -> RGBA copy for the GL layer
    if (g_bnTried) return;
    g_bnTried = true;
    // 1) optional better picture: /sdcard/games/com.mojang/fcl_banner.raw  = "FCLB", width u16, height u16, then RGB bytes
    FILE* f = fopen("/sdcard/games/com.mojang/fcl_banner.raw", "rb");
    if (f) {
        unsigned char hd[8];
        if (fread(hd, 1, 8, f) == 8 && !memcmp(hd, "FCLB", 4)) {
            int w = hd[4] | (hd[5] << 8), h = hd[6] | (hd[7] << 8);
            if (w >= 64 && w <= 2048 && h >= 8 && h <= 512) {
                unsigned char* rgb = (unsigned char*)malloc((size_t)w * (size_t)h * 3);
                unsigned char* pix = (unsigned char*)malloc((size_t)w * (size_t)h * 4);
                if (rgb && pix && fread(rgb, 1, (size_t)w * (size_t)h * 3, f) == (size_t)w * (size_t)h * 3) {
                    for (int i = 0; i < w * h; i++) { pix[i * 4] = rgb[i * 3]; pix[i * 4 + 1] = rgb[i * 3 + 1]; pix[i * 4 + 2] = rgb[i * 3 + 2]; pix[i * 4 + 3] = 255; }
                    g_bnPix = pix; g_bnW = w; g_bnH = h; g_bnDirty = true; pix = nullptr;
                }
                free(rgb); free(pix);
            }
        }
        fclose(f);
        if (g_bnPix) return;
    }
    // 2) the picture built into this file: width u16, height u16, 256 colour palette, one palette index per pixel (base64)
    size_t n = sizeof FCL_BANNER_B64 - 1;
    unsigned char* raw = (unsigned char*)malloc(n * 3 / 4 + 4);
    if (!raw) return;
    size_t o = 0; unsigned acc = 0; int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int v = b64v(FCL_BANNER_B64[i]);
        if (v < 0) continue;
        acc = (acc << 6) | (unsigned)v; bits += 6;
        if (bits >= 8) { bits -= 8; raw[o++] = (unsigned char)((acc >> bits) & 255); }
    }
    int w = raw[0] | (raw[1] << 8), h = raw[2] | (raw[3] << 8);
    if (w >= 16 && w <= 1024 && h >= 8 && h <= 256 && o >= (size_t)(4 + 768 + w * h)) {
        unsigned char* pix = (unsigned char*)malloc((size_t)w * (size_t)h * 4);
        if (pix) {
            const unsigned char* pal = raw + 4; const unsigned char* idx = raw + 4 + 768;
            for (int i = 0; i < w * h; i++) { const unsigned char* c = pal + idx[i] * 3; pix[i * 4] = c[0]; pix[i * 4 + 1] = c[1]; pix[i * 4 + 2] = c[2]; pix[i * 4 + 3] = 255; }
            g_bnPix = pix; g_bnW = w; g_bnH = h; g_bnDirty = true;
        }
    }
    free(raw);
}
static unsigned ppHash(const char* s) { unsigned h = 2166136261u; while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; } return h; }

// a small landscape picture for a world (sky, sun, hills, trees), palette chosen by the world name
static void ppThumb(void* sr, int x, int y, int w, int h, unsigned hv) {
    static const Color SKY[4][2] = {{{0.40f,0.65f,1.f,1.f},{0.78f,0.90f,1.f,1.f}}, {{0.03f,0.03f,0.12f,1.f},{0.12f,0.16f,0.35f,1.f}}, {{0.95f,0.70f,0.42f,1.f},{1.f,0.90f,0.66f,1.f}}, {{0.58f,0.72f,0.90f,1.f},{0.90f,0.94f,1.f,1.f}}};
    static const Color HILL[4] = {{0.30f,0.62f,0.25f,1.f}, {0.08f,0.16f,0.14f,1.f}, {0.80f,0.62f,0.30f,1.f}, {0.92f,0.95f,1.f,1.f}};
    static const Color HILL2[4] = {{0.20f,0.48f,0.18f,1.f}, {0.05f,0.10f,0.09f,1.f}, {0.68f,0.50f,0.22f,1.f}, {0.78f,0.84f,0.94f,1.f}};
    static const Color SUN = {1.f, 0.96f, 0.62f, 1.f}, MOON = {0.92f, 0.92f, 0.82f, 1.f}, TRUNK = {0.28f, 0.20f, 0.12f, 1.f}, LEAF = {0.15f, 0.42f, 0.18f, 1.f}, FRAME = {0.f, 0.f, 0.f, 0.9f};
    int k = (int)(hv & 3u);
    sr_fill(sr, x - 1, y - 1, x + w + 1, y + h + 1, &FRAME);
    if (sr_fillGradient) sr_fillGradient(sr, x, y, x + w, y + h, &SKY[k][0], &SKY[k][1]); else sr_fill(sr, x, y, x + w, y + h, &SKY[k][1]);
    sr_fill(sr, x + w * 68 / 100, y + h * 12 / 100, x + w * 68 / 100 + h / 5, y + h * 12 / 100 + h / 5, k == 1 ? &MOON : &SUN);
    sr_fill(sr, x, y + h * 62 / 100, x + w * 45 / 100, y + h, &HILL2[k]);
    sr_fill(sr, x + w * 30 / 100, y + h * 55 / 100, x + w, y + h, &HILL[k]);
    sr_fill(sr, x, y + h * 82 / 100, x + w, y + h, &HILL2[k]);
    int tx = x + w * 22 / 100 + (int)((hv >> 4) % 20u) * w / 100;
    sr_fill(sr, tx, y + h * 55 / 100, tx + 2, y + h * 80 / 100, &TRUNK);
    sr_fill(sr, tx - 3, y + h * 38 / 100, tx + 5, y + h * 58 / 100, &LEAF);
}
static Color g_bnCells[160 * 18];
static bool g_bnCellsOk = false;
static void ppBannerFills(void* sr, int x0, int y0, int x1, int y1) {   // fallback: the banner as 160 x 18 coloured blocks (equal neighbours merged)
    if (!g_bnPix || g_bnW < 16 || g_bnH < 8) return;
    if (!g_bnCellsOk) {
        for (int gy = 0; gy < 18; gy++)
            for (int gx = 0; gx < 160; gx++) {
                int xa = gx * g_bnW / 160, xb = (gx + 1) * g_bnW / 160, ya = gy * g_bnH / 18, yb = (gy + 1) * g_bnH / 18;
                if (xb <= xa) xb = xa + 1;
                if (yb <= ya) yb = ya + 1;
                int sr2 = 0, sg = 0, sb = 0, cnt = 0;
                for (int yy = ya; yy < yb; yy++) for (int xx = xa; xx < xb; xx++) { const unsigned char* q = g_bnPix + ((size_t)yy * (size_t)g_bnW + (size_t)xx) * 4; sr2 += q[0]; sg += q[1]; sb += q[2]; cnt++; }
                Color& c = g_bnCells[gy * 160 + gx];
                c.r = (float)sr2 / (255.f * (float)cnt); c.g = (float)sg / (255.f * (float)cnt); c.b = (float)sb / (255.f * (float)cnt); c.a = 1.f;
            }
        g_bnCellsOk = true;
    }
    int w = x1 - x0, h = y1 - y0;
    for (int gy = 0; gy < 18; gy++) {
        int ya = y0 + gy * h / 18, yb = y0 + (gy + 1) * h / 18;
        if (yb <= ya) yb = ya + 1;
        int run = 0;
        for (int gx = 1; gx <= 160; gx++) {
            if (gx < 160 && !lbAvFar(g_bnCells[gy * 160 + gx], g_bnCells[gy * 160 + run])) continue;
            sr_fill(sr, x0 + run * w / 160, ya, x0 + gx * w / 160, yb, &g_bnCells[gy * 160 + run]);
            run = gx;
        }
    }
}
static void ppGear(void* sr, int cx, int cy, bool hot) {
    const Color* c = hot ? &LB_PB3[2] : &LB_WHITE;
    sr_fill(sr, cx - 1, cy - 8, cx + 1, cy - 5, c); sr_fill(sr, cx - 1, cy + 5, cx + 1, cy + 8, c);
    sr_fill(sr, cx - 8, cy - 1, cx - 5, cy + 1, c); sr_fill(sr, cx + 5, cy - 1, cx + 8, cy + 1, c);
    discFill(sr, cx, cy, 5, c, 1);
    discFill(sr, cx, cy, 2, &LB_BB[1], 1);
}
static void ppBtn(void* sr, int x0, int y0, int x1, int y1, bool gold, bool pr, const Color* border) {
    const Color* bd = border ? border : (gold ? &LB_PB3[1] : &LB_BDP[1]);
    const Color* ft = gold ? (pr ? &LB_BPT[0] : &LB_BT[0]) : (pr ? &LB_BPT[1] : &LB_BT[1]);
    const Color* fb = gold ? (pr ? &LB_BPB[0] : &LB_BB[0]) : (pr ? &LB_BPB[1] : &LB_BB[1]);
    sr_fill(sr, x0, y0, x1, y1, bd);
    if (sr_fillGradient) sr_fillGradient(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft, fb); else sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y1 - 2, ft);
    sr_fill(sr, x0 + 2, y0 + 2, x1 - 2, y0 + 3, &LB_HL2);
}

static void ppDraw(void* client) {
    void* sr = sr_singleton();
    void* font = client_getFont(client);
    if (!sr || !font) return;
    lbSize(client);
    int W = g_lbW, H = g_lbH, WX = W + 60, HX = H + 20;
    long long t = nowMs();
    if (!g_ppModelOk && pp_ctor) { memset(g_ppModel, 0, sizeof g_ppModel); pp_ctor(g_ppModel, client); g_ppModelOk = true; }
    ppLoadBanner();
    if (t - g_ppDrawMs > 500) { g_ppScroll = 0; g_ppDelIdx = -1; }   // the screen just (re)appeared
    int nL = 0, nE = 0;
    const unsigned char* L = ppVec(0x1c, 64, &nL);
    const unsigned char* E = ppVec(0x40, 192, &nE);
    // server display order: the pinned server first
    static int srvMap[96];
    int nS = 0, feat = -1;
    for (int i = 0; i < nE && nS < 95; i++) {
        void* ext = pp_nExt((void*)(E + (size_t)i * 192));
        const char* nm = ext ? ppStr(pp_eName(ext)) : "";
        if (feat < 0 && !strcmp(nm, LP_SRV_NAME)) { feat = i; }
    }
    if (feat >= 0) srvMap[nS++] = feat;
    for (int i = 0; i < nE && nS < 95; i++) if (i != feat) srvMap[nS++] = i;

    if (sr_fillGradient) sr_fillGradient(sr, 0, 0, WX, HX, &LB_SKY_T, &LB_SKY_B); else sr_fill(sr, 0, 0, WX, HX, &LB_SKY_B);
    unsigned int seed = 9091u;
    for (int i = 0; i < 90; i++) {
        seed = seed * 1103515245u + 12345u; int sx = (int)((seed >> 8) % 1000u) * W / 1000;
        seed = seed * 1103515245u + 12345u; int sy = (int)((seed >> 8) % 1000u) * H / 1000;
        int ph = (int)((t / 330 + i * 3) % 9);
        if (ph == 0) continue;
        sr_fill(sr, sx, sy, sx + 1, sy + 1, ph <= 2 ? &LB_STAR[2] : &LB_STAR[i % 2]);
    }

    PpHit hits[40];
    int hn = 0;
    int ct = 38, cb = H - 40, x0 = 12, x1 = W - 12;
    int tab = g_ppTab;
    int rowSlot = 0;
    // ---- list content (drawn first; the header and bottom bars are drawn over its overflow)
    int contentH = 0;
    int scroll = g_ppScroll;
    if (tab == 0) {
        for (int i = 0; i < nL; i++) {
            int y = ct + 4 + i * 46 - scroll;
            contentH = 4 + (i + 1) * 46;
            if (y < ct || y + 42 > cb || rowSlot >= 4) continue;
            const unsigned char* e = L + (size_t)i * 64;
            const char* nm = ppStr(pp_lName(e));
            const char* dt = ppStr(pp_lDate(e));
            sr_fill(sr, x0, y, x1, y + 42, i == 0 ? &LB_PB3[1] : &LB_BDP[1]);
            sr_fill(sr, x0 + 2, y + 2, x1 - 2, y + 40, (i & 1) ? &LB_BB[1] : &LB_BT[1]);
            ppThumb(sr, x0 + 6, y + 6, 54, 30, ppHash(nm));
            static char info[3][64];
            skText(pp_lMode(e), info[rowSlot & 1], 64, false);                // "selectWorld.gameMode.creative" -> "Creative"
            int sb = SL_LOBBY + 20 + rowSlot * 3;
            text(sb, sr, font, nm, x0 + 68, y + 8, &LB_WHITE);
            text(sb + 1, sr, font, info[rowSlot & 1], x0 + 68, y + 24, &LB_PB3[1]);
            text(sb + 2, sr, font, dt, x1 - 36 - (int)strlen(dt) * 53 / 10, y + 8, &LB_STAR[1]);
            ppGear(sr, x1 - 20, y + 28, false);
            if (hn < 36) { hits[hn++] = {x0, y, x1 - 36, y + 42, 2, i}; hits[hn++] = {x1 - 34, y + 14, x1 - 6, y + 40, 3, i}; }
            rowSlot++;
        }
        if (nL == 0) text(SL_LOBBY + 37, sr, font, "No worlds yet - tap Create World", (W - 31 * 53 / 10) / 2, H / 2 - 4, &LB_STAR[1]);
    } else {
        int bh = (W - 28) / 9;                                          // banner height (picture is 9 : 1)
        int featH = bh + 24;
        int y = ct + 4 - scroll;
        int k0 = 0;
        if (feat >= 0) {
            contentH = 4 + featH + 6;
            if (y >= ct && y + featH <= cb) {
                const unsigned char* e = E + (size_t)feat * 192;
                void* ext = pp_nExt((void*)e);
                const char* pc = ppStr(pp_nPlayers(e));
                sr_fill(sr, x0, y, x1, y + featH, &LB_PB3[(int)((t / 250) % 3)]);
                sr_fill(sr, x0 + 2, y + 2, x1 - 2, y + featH - 2, &LB_DARK);
                int bx0 = x0 + 3, by0 = y + 3, bx1 = x1 - 3, by1 = y + 3 + bh;
                if (g_bnPix && (g_glOn && !g_glDisabled && glFnsOk())) {
                    sr_fill(sr, bx0, by0, bx1, by1, &LB_DARK);
                    float qx = (float)bx0, qy = (float)by0, qw = (float)(bx1 - bx0), qh = (float)(by1 - by0);
                    const float v[24] = {qx, qy, 0, 0,  qx + qw, qy, 1, 0,  qx, qy + qh, 0, 1,   qx + qw, qy, 1, 0,  qx + qw, qy + qh, 1, 1,  qx, qy + qh, 0, 1};
                    for (int q = 0; q < 24; q++) g_bnQ[q] = v[q];
                    g_bnDraw = true; g_glWantInit = true;
                } else {
                    sr_fill(sr, bx0, by0, bx1, by1, &LB_BT[1]);
                    if (g_bnPix) ppBannerFills(sr, bx0, by0, bx1, by1);
                    else text(SL_LOBBY + 36, sr, font, "FeatherCubeLand", (W - 15 * 53 / 10) / 2, by0 + bh / 2 - 4, &LB_PB3[1]);
                }
                bool fon = strchr(pc, '/') != nullptr;
                text(SL_LOBBY + 35, sr, font, "Official server", x0 + 8, y + bh + 11, &LB_PB3[1]);
                text(SL_LOBBY + 33, sr, font, pc, x0 + 8 + 15 * 53 / 10 + 14, y + bh + 11, fon ? &LB_WHITE : &LB_STAR[1]);
                discFill(sr, x0 + 8 + 15 * 53 / 10 + 8, y + bh + 15, 3, fon ? &LB_GREEN : &LB_GREYDOT, 1);
                ppBtn(sr, x1 - 78, y + bh + 6, x1 - 8, y + featH - 4, true, false, nullptr);
                text(SL_LOBBY + 34, sr, font, "JOIN", x1 - 43 - 11, y + bh + 11, &LB_WHITE);
                if (hn < 36) hits[hn++] = {x1 - 78, y + bh + 6, x1 - 8, y + featH - 4, 5, feat};
            }
            k0 = 1;
        }
        for (int k = k0; k < nS; k++) {
            int ry = ct + 4 + (feat >= 0 ? featH + 6 : 0) + (k - k0) * 38 - scroll;
            contentH = (ry + scroll - ct) + 38;
            if (ry < ct || ry + 34 > cb || rowSlot >= 4) continue;
            int idx = srvMap[k];
            const unsigned char* e = E + (size_t)idx * 192;
            void* ext = pp_nExt((void*)e);
            const char* nm = ext ? ppStr(pp_eName(ext)) : "";
            const char* pc = ppStr(pp_nPlayers(e));
            const char* ow = pp_nOwner ? ppStr(pp_nOwner(e)) : "";
            { const char* ad = ext ? ppStr(pp_eAddr(ext)) : ""; if (ow[0] && (!strcmp(ow, ad) || !strcmp(ow, nm))) ow = ""; }   // never show the IP
            bool online = strchr(pc, '/') != nullptr;
            sr_fill(sr, x0, ry, x1, ry + 34, &LB_BDP[1]);
            sr_fill(sr, x0 + 2, ry + 2, x1 - 2, ry + 32, (k & 1) ? &LB_BB[1] : &LB_BT[1]);
            int sb = SL_LOBBY + 20 + rowSlot * 3;
            text(sb, sr, font, nm, x0 + 10, ry + 6, &LB_WHITE);
            text(sb + 1, sr, font, ow, x0 + 10, ry + 20, &LB_STAR[1]);
            int pw = (int)strlen(pc) * 53 / 10;
            text(sb + 2, sr, font, pc, x1 - 38 - 14 - pw, ry + 13, online ? &LB_PB3[1] : &LB_STAR[1]);
            discFill(sr, x1 - 38 - 5, ry + 17, 3, online ? &LB_GREEN : &LB_GREYDOT, 1);
            bool armed = g_ppDelIdx == idx && t - g_ppDelMs < 2500;
            sr_fill(sr, x1 - 26, ry + 7, x1 - 6, ry + 27, armed ? &LB_PB3[2] : &LB_BDP[1]);
            sr_fill(sr, x1 - 24, ry + 9, x1 - 8, ry + 25, armed ? &LB_PLAYRED : &LB_BB[1]);
            for (int d = 0; d < 9; d++) { sr_fill(sr, x1 - 20 + d, ry + 12 + d, x1 - 18 + d, ry + 13 + d, &LB_WHITE); sr_fill(sr, x1 - 12 - d, ry + 12 + d, x1 - 10 - d, ry + 13 + d, &LB_WHITE); }
            if (hn < 36) { hits[hn++] = {x0, ry, x1 - 30, ry + 34, 5, idx}; hits[hn++] = {x1 - 28, ry + 5, x1 - 4, ry + 29, 6, idx}; }
            rowSlot++;
        }
        if (nE == 0) text(SL_LOBBY + 37, sr, font, "No servers - tap Add Server", (W - 26 * 53 / 10) / 2, H / 2 - 4, &LB_STAR[1]);
    }
    g_ppMaxScroll = contentH > (cb - ct) ? contentH - (cb - ct) + 4 : 0;
    if (g_ppScroll > g_ppMaxScroll) g_ppScroll = g_ppMaxScroll;
    if (g_ppScroll < 0) g_ppScroll = 0;

    // ---- header (Back, tabs) and bottom bar (over the list overflow)
    sr_fill(sr, 0, 0, WX, ct - 2, &LB_BAR);
    sr_fill(sr, 0, cb + 2, WX, HX, &LB_BAR);
    sr_fill(sr, 0, ct - 2, WX, ct - 1, &LB_BARLN);
    sr_fill(sr, 0, cb + 1, WX, cb + 2, &LB_BARLN);
    ppBtn(sr, 8, 7, 54, 29, false, false, nullptr);
    text(SL_LOBBY + 19, sr, font, "Back", 31 - 4 * 53 / 20, 14, &LB_WHITE);
    if (hn < 36) hits[hn++] = {8, 7, 54, 29, 1, 0};
    int tx0 = W / 2 - 102;
    for (int i = 0; i < 2; i++) {
        int a = tx0 + i * 106;
        ppBtn(sr, a, 6, a + 98, 30, tab == i, false, tab == i ? &LB_PB3[(int)((t / 250) % 3)] : nullptr);
        const char* lb = i == 0 ? "Worlds" : "Servers";
        text(SL_LOBBY + 16 + i, sr, font, lb, a + 49 - (int)strlen(lb) * 53 / 20, 14, &LB_WHITE);
        if (hn < 36) hits[hn++] = {a, 6, a + 98, 30, 8, i};
    }
    // bottom button
    {
        const char* lb = tab == 0 ? "+  Create World" : "+  Add Server";
        int bx0 = W / 2 - 90, bx1 = W / 2 + 90;
        ppBtn(sr, bx0, H - 34, bx1, H - 8, tab == 0, false, nullptr);
        text(SL_LOBBY + 18, sr, font, lb, W / 2 - (int)strlen(lb) * 53 / 20, H - 25, &LB_WHITE);
        if (hn < 36) hits[hn++] = {bx0, H - 34, bx1, H - 8, tab == 0 ? 4 : 7, 0};
    }
    if (g_ppToast && t - g_ppToastMs < 2000) {
        const char* m = g_ppToast == 1 ? "Tap X again to delete this server" : "Done";
        text(SL_LOBBY + 38, sr, font, m, (W - (int)strlen(m) * 53 / 10) / 2, ct + 2, &LB_PB3[2]);
    }
    for (int i = 0; i < hn; i++) g_ppHits[i] = hits[i];
    g_ppHitN = hn;
    g_guiW = (float)g_lbW; g_guiH = (float)g_lbH;
    glFlushQuads();
}

static inline bool playShown() { return g_ppReady && !g_ppDisabled && nowMs() - g_ppDrawMs < 250; }

// the game's own start screen is NOT drawn: while a ScreenView shows "start_screen" this hook draws our lobby inside the
// game's own setup/cleanup (right GL state, full surface width) and skips the original drawing.
static int lbViewKind(void* view) {                                // 1 = start screen, 2 = skin picker, 3 = language screen, 0 = other
    if (!lb_svName) return 0;
    const char* s = nullptr;
    lb_svName(&s, view);                                            // sret: one pointer to a COW string
    int kind = 0;
    if (s && (uintptr_t)s > 0x10000) {
        int len = *(const int*)(s - 12);
        if (len > 0 && len < 96) {
            if (strstr(s, "start_screen")) kind = 1;
            else if (strstr(s, "skin_picker_screen")) kind = 2;
            else if (strstr(s, "language_choice_screen")) kind = 3;
            else if (strstr(s, "play_screen") && !strstr(s, "in_game")) kind = 4;
        }
    }
    if (lb_strDtor && s) lb_strDtor(&s);                            // release the string
    return kind;
}

static void my_svSetup(void* self, void* uictx) {
    if (g_client && !g_localPlayer && ((g_lbReady && !g_lbDisabled) || (g_skReady && !g_skDisabled) || (g_lgReady && !g_lgDisabled) || (g_ppReady && !g_ppDisabled))) {
        int kind = lbViewKind(self);
        if (kind == 1 && g_lbReady && !g_lbDisabled) {
            if (g_lbFrames == 0 && g_lbGuardPath[0]) { FILE* f = fopen(g_lbGuardPath, "w"); if (f) fclose(f); }
            lbDraw(g_client);
            g_lbDrawMs = nowMs();
            g_lbIsStart = true;
            if (++g_lbFrames >= 120 && !g_lbGuardCleared) { g_lbGuardCleared = true; if (g_lbGuardPath[0]) remove(g_lbGuardPath); }   // survived two seconds of drawing: fine
            return;
        }
        if (kind == 4 && g_ppReady && !g_ppDisabled) {
            if (g_ppFrames == 0 && g_ppGuardPath[0]) { FILE* f = fopen(g_ppGuardPath, "w"); if (f) fclose(f); }
            ppDraw(g_client);
            g_ppDrawMs = nowMs();
            if (++g_ppFrames >= 120 && !g_ppGuardCleared) { g_ppGuardCleared = true; if (g_ppGuardPath[0]) remove(g_ppGuardPath); }
            return;
        }
        if (kind == 3 && g_lgReady && !g_lgDisabled) {
            if (g_lgFrames == 0 && g_lgGuardPath[0]) { FILE* f = fopen(g_lgGuardPath, "w"); if (f) fclose(f); }
            lgDraw(g_client);
            g_lgDrawMs = nowMs();
            if (++g_lgFrames >= 120 && !g_lgGuardCleared) { g_lgGuardCleared = true; if (g_lgGuardPath[0]) remove(g_lgGuardPath); }
            return;
        }
        if (kind == 2 && g_skReady && !g_skDisabled) {
            if (g_skFrames == 0 && g_skGuardPath[0]) { FILE* f = fopen(g_skGuardPath, "w"); if (f) fclose(f); }
            skDraw(g_client);
            g_skDrawMs = nowMs();
            if (++g_skFrames >= 120 && !g_skGuardCleared) { g_skGuardCleared = true; if (g_skGuardPath[0]) remove(g_skGuardPath); }
            return;
        }
    }
    orig_svSetup(self, uictx);
}

// skin screen, game thread: back / confirm / file-picker requests and the guard file
static void skinRun(void* client) {
    if (!g_skReady || g_skDisabled) return;
    long long now = nowMs();
    if (!g_skGuardCleared && g_skFrames >= 20 && now - g_skDrawMs > 400) { g_skGuardCleared = true; if (g_skGuardPath[0]) remove(g_skGuardPath); }
    int p = __atomic_exchange_n(&g_skPend, 0, __ATOMIC_ACQ_REL);
    void* repo = p ? sk_getRepo(client) : nullptr;
    if (p == 1 && mc_popScreen) mc_popScreen(client, 1);
    else if (p == 2 && g_skN > 0 && repo) {
        int i = g_skSel;
        if (i < 0 || i >= g_skN || !g_skPtr[i]) g_skToast = 3;
        else if (g_skLocked[i]) g_skToast = 2;
        else { sk_setSkin(repo, g_skPtr[i], true); g_skToast = 1; }
        g_skToastMs = now;
    } else if (p == 3 && repo && sk_pickCustom) {                    // "From file": the phone's own file / picture picker
        memset(&g_skFn, 0, sizeof g_skFn);
        g_skFn.mgr = skFnMgr; g_skFn.inv = skFnInv;
        g_skPick = 0;
        sk_pickCustom(repo, &g_skFn);                                // the game's own custom-skin flow; our callback gets the result
    }
    int pk = __atomic_exchange_n(&g_skPick, 0, __ATOMIC_ACQ_REL);
    if (pk) {
        void* r2 = sk_getRepo(client);
        if (pk - 1 == 0 && r2) {                                     // result 0 = success: select the custom skin that was just stored
            void* cs = sk_getDefault(r2, 0);
            if (cs) { sk_setLastCustom(r2, cs); sk_setSkin(r2, cs, true); g_skToast = 1; }
            else g_skToast = 3;
            g_skDrawMs = 0;                                          // read the list again on the next frame
        } else g_skToast = 4;                                        // 1 = failed, 2 = cancelled
        g_skToastMs = now;
    }
}

// language screen, game thread: back / done requests and the guard file
static void langRun(void* client) {
    if (!g_lgReady || g_lgDisabled) return;
    long long now = nowMs();
    if (!g_lgGuardCleared && g_lgFrames >= 20 && now - g_lgDrawMs > 400) { g_lgGuardCleared = true; if (g_lgGuardPath[0]) remove(g_lgGuardPath); }
    int p = __atomic_exchange_n(&g_lgPend, 0, __ATOMIC_ACQ_REL);
    if (p == 2) { if (g_lgSel != g_lgCur) lgApply(client, g_lgSel); if (mc_popScreen) mc_popScreen(client, 1); }
    else if (p == 1 && mc_popScreen) mc_popScreen(client, 1);
}

// Play screen, game thread: keep the lists fresh, run the requested action, guard file
static void playRun(void* client) {
    if (!g_ppReady || g_ppDisabled) return;
    long long now = nowMs();
    if (!g_ppGuardCleared && g_ppFrames >= 20 && now - g_ppDrawMs > 400) { g_ppGuardCleared = true; if (g_ppGuardPath[0]) remove(g_ppGuardPath); }
    if (!g_ppModelOk) return;
    if (now - g_ppDrawMs < 600 && pp_refresh) { pp_refresh(g_ppModel, 0); pp_refresh(g_ppModel, 1); }     // the game throttles this itself
    int act = __atomic_exchange_n(&g_ppAct, 0, __ATOMIC_ACQ_REL);
    int arg = g_ppArg;
    if (!act) return;
    switch (act) {
    case 1: if (mc_popScreen) mc_popScreen(client, 1); break;
    case 2: pp_startWorld(g_ppModel, arg, 0, 0); break;              // local world
    case 3: pp_editWorld(g_ppModel, arg); break;
    case 4: pp_createWorld(g_ppModel, 0); break;
    case 5: pp_startWorld(g_ppModel, arg, 1, 2); break;              // network world, external server
    case 6: pp_removeWorld(g_ppModel, arg, 1, 2); if (ext_save && g_extFile) ext_save(g_extFile); g_ppToast = 2; g_ppToastMs = now; break;
    case 7: pp_addExternal(g_ppModel); break;
    }
}

// runs on the game thread (my_update): the button actions
static void lobbyRun(void* client) {
    skinRun(client);
    langRun(client);
    playRun(client);
    if (!g_lbReady || g_lbDisabled) return;
    long long now = nowMs();
    g_lbIsStart = !g_localPlayer && now - g_lbDrawMs < 250;
    if (!g_lbGuardCleared && g_lbFrames >= 20 && !g_lbIsStart) { g_lbGuardCleared = true; if (g_lbGuardPath[0]) remove(g_lbGuardPath); }   // left the menu without a crash
    int p = __atomic_exchange_n(&g_lbPend, 0, __ATOMIC_ACQ_REL);
    if (p && g_lbIsStart && lb_getChooser) {
        void* ch = lb_getChooser(client);
        if (ch) {
            if (p == 1 && lb_pushPlay) lb_pushPlay(ch, false);
            else if (p == 2 && lb_pushOptions) lb_pushOptions(ch, false, 0);
            else if (p == 3 && lb_pushSkin) lb_pushSkin(ch);
            else if (p == 4 && lb_pushLang) lb_pushLang(ch);
        }
    }
}

// The lobby wants the GL layer (smooth round profile picture). If the layer was switched off only because its guard file was
// left behind (the game was closed during the first 240 frames, not a real crash), clear that stale guard and load the GL
// functions now. A real crash is caught by the lobby's own guard: then the lobby (and so this) stays off on the next start.
static void lobbyAfterGl() {
    if (!g_lbReady || g_lbDisabled) return;
    if (g_glDisabled && g_glGuardPath[0] && !glFnsOk()) {
        FILE* gg = fopen(g_glGuardPath, "r");
        if (gg) { fclose(gg); remove(g_glGuardPath); g_glDisabled = false; LOG("lobby: stale GL guard removed"); }
    }
    if (!g_glDisabled && !glFnsOk()) {
        void* gles = dlopen("libGLESv2.so", RTLD_NOW);
        if (gles) {
#define GLSYM(n) p_##n = (decltype(p_##n))dlsym(gles, #n)
            GLSYM(glGetIntegerv); GLSYM(glIsEnabled); GLSYM(glEnable); GLSYM(glDisable); GLSYM(glBlendFuncSeparate);
            GLSYM(glActiveTexture); GLSYM(glBindTexture); GLSYM(glGenTextures); GLSYM(glTexImage2D); GLSYM(glTexParameteri);
            GLSYM(glCreateShader); GLSYM(glShaderSource); GLSYM(glCompileShader); GLSYM(glGetShaderiv); GLSYM(glCreateProgram);
            GLSYM(glAttachShader); GLSYM(glBindAttribLocation); GLSYM(glLinkProgram); GLSYM(glGetProgramiv); GLSYM(glUseProgram);
            GLSYM(glGetUniformLocation); GLSYM(glUniform1i); GLSYM(glUniform2f); GLSYM(glEnableVertexAttribArray);
            GLSYM(glDisableVertexAttribArray); GLSYM(glVertexAttribPointer); GLSYM(glGetVertexAttribiv);
            GLSYM(glGetVertexAttribPointerv); GLSYM(glDrawArrays); GLSYM(glBindBuffer); GLSYM(glViewport); GLSYM(glDeleteShader);
            GLSYM(glGetError);
#undef GLSYM
        }
        void* eglLib = dlopen("libEGL.so", RTLD_NOW);
        if (eglLib && !p_eglGetCurrentContext) p_eglGetCurrentContext = (void* (*)())dlsym(eglLib, "eglGetCurrentContext");
        if (!glFnsOk()) { g_glDisabled = true; LOG("lobby: GL functions missing"); }
    }
}

static void lobbyInit(void* game) {
    char name[200] = {0};
    FILE* f = fopen("/proc/self/cmdline", "r");
    if (f) { size_t n = fread(name, 1, sizeof name - 1, f); name[n] = 0; fclose(f); }
    char* colon = strchr(name, ':');
    if (colon) *colon = 0;
    if (name[0]) snprintf(g_lbGuardPath, sizeof g_lbGuardPath, "/data/data/%s/lp_lobby.guard", name);
    if (g_lbGuardPath[0]) {
        FILE* g = fopen(g_lbGuardPath, "r");
        if (g) { fclose(g); g_lbDisabled = true; LOG("lobby disabled (crash guard)"); return; }
    }
    {
        void* gl = dlopen("libGLESv2.so", RTLD_NOW);
        if (gl) lb_glGet = (void (*)(unsigned, int*))dlsym(gl, "glGetIntegerv");
    }
    lb_getChooser    = (void* (*)(void*))dlsym(game, "_ZNK15MinecraftClient16getScreenChooserEv");
    lb_pushPlay      = (void (*)(void*, bool))dlsym(game, "_ZN13ScreenChooser19pushLocalPlayScreenEb");
    lb_pushOptions   = (void (*)(void*, bool, int))dlsym(game, "_ZN13ScreenChooser17pushOptionsScreenEbi");
    lb_pushSkin      = (void (*)(void*))dlsym(game, "_ZN13ScreenChooser20pushSkinPickerScreenEv");
    lb_pushLang      = (void (*)(void*))dlsym(game, "_ZN13ScreenChooser18pushLanguageScreenEv");
    lb_svName        = (void (*)(void*, void*))dlsym(game, "_ZN10ScreenView13getScreenNameEv");
    lb_strDtor       = (void (*)(void*))dlsym(game, "_ZNSsD1Ev");
    if (!lb_strDtor) lb_strDtor = (void (*)(void*))dlsym(RTLD_DEFAULT, "_ZNSsD1Ev");
    bool ok = lb_getChooser && lb_pushPlay && lb_pushOptions && lb_pushSkin && lb_pushLang && lb_svName && lb_strDtor && sr_fill && client_getFont;
    if (!ok) { LOG("lobby: symbol missing, lobby off"); return; }
    if (!hookSym(game, "_ZN10ScreenView14setupAndRenderER15UIScreenContext", (void*)my_svSetup, (void**)&orig_svSetup, false) || !orig_svSetup) {
        LOG("lobby: ScreenView::setupAndRender hook missing, lobby off");
        return;
    }
    // skin screen (needs the same hook): own guard file and symbols; if anything is missing only the skin screen stays off
    if (name[0]) snprintf(g_skGuardPath, sizeof g_skGuardPath, "/data/data/%s/lp_skin.guard", name);
    if (g_skGuardPath[0]) { FILE* g2 = fopen(g_skGuardPath, "r"); if (g2) { fclose(g2); g_skDisabled = true; LOG("skin screen disabled (crash guard)"); } }
    if (!g_skDisabled) {
        sk_getRepo     = (void* (*)(void*))dlsym(game, "_ZNK15MinecraftClient17getSkinRepositoryEv");
        sk_packsByType = (const void* (*)(void*, int))dlsym(game, "_ZNK14SkinRepository18getSkinPacksByTypeEN8SkinPack12SkinPackTypeE");
        sk_setSkin     = (void (*)(void*, const void*, bool))dlsym(game, "_ZN14SkinRepository7setSkinERK4Skinb");
        sk_getSelected = (void* (*)(void*))dlsym(game, "_ZN14SkinRepository15getSelectedSkinEv");
        sk_getDefault  = (void* (*)(void*, int))dlsym(game, "_ZNK14SkinRepository14getDefaultSkinENS_11DefaultSkinE");
        sk_setLastCustom = (void (*)(void*, const void*))dlsym(game, "_ZN14SkinRepository17setLastCustomSkinERK4Skin");
        sk_pickCustom  = (void (*)(void*, void*))dlsym(game, "_ZN14SkinRepository14pickCustomSkinESt8functionIFvNS_20PickCustomSkinResultEEE");
        sk_premLocked  = (bool (*)(const void*))dlsym(game, "_ZNK4Skin13premiumLockedEv");
        sk_skinName    = (const char* const* (*)(const void*))dlsym(game, "_ZNK4Skin7getNameEv");
        sk_packName    = (const char* const* (*)(const void*))dlsym(game, "_ZNK8SkinPack7getNameEv");
        i18n_get       = (void (*)(void*, const void*))dlsym(game, "_ZN4I18n3getERKSs");
        sk_skinsOf     = (void* (*)(void*))dlsym(game, "_ZNK8SkinPack8getSkinsEv");
        sk_skinLoc     = (void* (*)(void*))dlsym(game, "_ZNK4Skin15getSkinLocationEv");
        res_loadTex    = (void (*)(void*, void*))dlsym(game, "_ZN8Resource11loadTextureERK16ResourceLocation");
        td_dtor        = (void (*)(void*))dlsym(game, "_ZN11TextureDataD1Ev");
        mc_popScreen   = (void (*)(void*, int))dlsym(game, "_ZN15MinecraftClient9popScreenEi");
        g_skReady = sk_getRepo && sk_packsByType && sk_setSkin && sk_getSelected && sk_getDefault && sk_setLastCustom && sk_pickCustom &&
                    sk_premLocked && sk_skinName && sk_packName && sk_skinsOf && sk_skinLoc && res_loadTex && td_dtor && mc_popScreen;
        if (!g_skReady) LOG("skin screen: symbol missing, off");
    }
    // language screen: own guard file and symbols
    if (name[0]) snprintf(g_lgGuardPath, sizeof g_lgGuardPath, "/data/data/%s/lp_lang.guard", name);
    if (g_lgGuardPath[0]) { FILE* g3 = fopen(g_lgGuardPath, "r"); if (g3) { fclose(g3); g_lgDisabled = true; LOG("language screen disabled (crash guard)"); } }
    if (!g_lgDisabled) {
        lg_supported = (const void* (*)())dlsym(game, "_ZN4I18n19getSupportedLocalesEv");
        lg_current   = (const void* (*)())dlsym(game, "_ZN4I18n18getCurrentLanguageEv");
        lg_choose    = (void (*)(const void*))dlsym(game, "_ZN4I18n14chooseLanguageERK12Localization");
        lg_fullCode  = (void (*)(void*, const void*))dlsym(game, "_ZNK12Localization19getFullLanguageCodeEv");
        lg_get       = (bool (*)(const void*, const void*, void*, const void*))dlsym(game, "_ZNK12Localization3getERKSsRSsRKSt6vectorISsSaISsEE");
        lg_getOptions = (void* (*)(void*))dlsym(game, "_ZN15MinecraftClient10getOptionsEv");
        lg_setLanguage = (void (*)(void*, const void*))dlsym(game, "_ZN7Options11setLanguageERKSs");
        lg_save      = (void (*)(void*))dlsym(game, "_ZN7Options4saveEv");
        lg_getUserMgr = (void* (*)(void*))dlsym(game, "_ZNK15MinecraftClient14getUserManagerEv");
        lg_setLocale = (void (*)(void*))dlsym(game, "_ZN6Social11UserManager9setLocaleEv");
        lg_strCtor   = (void (*)(void*, const char*, const void*))dlsym(game, "_ZNSsC1EPKcRKSaIcE");
        if (!lg_strCtor) lg_strCtor = (void (*)(void*, const char*, const void*))dlsym(RTLD_DEFAULT, "_ZNSsC1EPKcRKSaIcE");
        if (!mc_popScreen) mc_popScreen = (void (*)(void*, int))dlsym(game, "_ZN15MinecraftClient9popScreenEi");
        g_lgReady = lg_supported && lg_current && lg_choose && lg_fullCode && lg_get && lg_getOptions && lg_setLanguage && lg_save && lg_strCtor && mc_popScreen;
        if (!g_lgReady) LOG("language screen: symbol missing, off");
    }
    // Play screen: own guard file and symbols
    if (name[0]) snprintf(g_ppGuardPath, sizeof g_ppGuardPath, "/data/data/%s/lp_play.guard", name);
    if (g_ppGuardPath[0]) { FILE* g4 = fopen(g_ppGuardPath, "r"); if (g4) { fclose(g4); g_ppDisabled = true; LOG("play screen disabled (crash guard)"); } }
    if (!g_ppDisabled) {
        pp_ctor        = (void* (*)(void*, void*))dlsym(game, "_ZN15PlayScreenModelC1ER15MinecraftClient");
        pp_refresh     = (void (*)(void*, int))dlsym(game, "_ZN15PlayScreenModel7refreshE9WorldType");
        pp_startWorld  = (void (*)(void*, int, int, int))dlsym(game, "_ZN15PlayScreenModel10startWorldEi9WorldType16NetworkWorldType");
        pp_removeWorld = (void (*)(void*, int, int, int))dlsym(game, "_ZN15PlayScreenModel11removeWorldEi9WorldType16NetworkWorldType");
        pp_createWorld = (void (*)(void*, int))dlsym(game, "_ZN15PlayScreenModel27navigateToCreateWorldScreenE9WorldType");
        pp_editWorld   = (void (*)(void*, int))dlsym(game, "_ZN15PlayScreenModel25navigateToEditWorldScreenEi");
        pp_addExternal = (void (*)(void*))dlsym(game, "_ZN15PlayScreenModel27navigateToAddExternalScreenEv");
        pp_lName       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14LocalWorldInfo12getWorldNameEv");
        pp_lSize       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14LocalWorldInfo11getFilesizeEv");
        pp_lMode       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14LocalWorldInfo11getGameTypeEv");
        pp_lDate       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14LocalWorldInfo7getDateEv");
        pp_nExt        = (void* (*)(void*))dlsym(game, "_ZN16NetworkWorldInfo17getExternalServerEv");
        pp_nPlayers    = (const char* const* (*)(const void*))dlsym(game, "_ZNK16NetworkWorldInfo14getPlayerCountEv");
        pp_nOwner      = (const char* const* (*)(const void*))dlsym(game, "_ZNK16NetworkWorldInfo12getOwnerNameEv");
        if (!i18n_get) i18n_get = (void (*)(void*, const void*))dlsym(game, "_ZN4I18n3getERKSs");
        if (!lb_strDtor) lb_strDtor = (void (*)(void*))dlsym(RTLD_DEFAULT, "_ZNSsD1Ev");
        pp_eName       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14ExternalServer7getNameEv");
        pp_eAddr       = (const char* const* (*)(const void*))dlsym(game, "_ZNK14ExternalServer10getAddressEv");
        pp_resLoc      = (void (*)(void*, const void*))dlsym(game, "_ZN16ResourceLocationC2ERKSs");
        pp_strCtor     = (void (*)(void*, const char*, const void*))dlsym(game, "_ZNSsC1EPKcRKSaIcE");
        if (!pp_strCtor) pp_strCtor = (void (*)(void*, const char*, const void*))dlsym(RTLD_DEFAULT, "_ZNSsC1EPKcRKSaIcE");
        if (!res_loadTex) res_loadTex = (void (*)(void*, void*))dlsym(game, "_ZN8Resource11loadTextureERK16ResourceLocation");
        if (!td_dtor) td_dtor = (void (*)(void*))dlsym(game, "_ZN11TextureDataD1Ev");
        if (!mc_popScreen) mc_popScreen = (void (*)(void*, int))dlsym(game, "_ZN15MinecraftClient9popScreenEi");
        g_ppReady = pp_ctor && pp_refresh && pp_startWorld && pp_removeWorld && pp_createWorld && pp_editWorld && pp_addExternal && pp_lName && pp_lSize &&
                    pp_lMode && pp_lDate && pp_nExt && pp_nPlayers && pp_eName && pp_eAddr && mc_popScreen;
        if (!g_ppReady) LOG("play screen: symbol missing, off");
    }
    g_lbReady = true;
    LOG("lobby ready");
}

static void my_feed(char b, char down, short x, short y, int id) {
    int s = id & 15;
    bool press = (b != 0 && down == 1);
    bool release = (b != 0 && down == 0);
    float inv = invScale();
    float gx = x * inv, gy = y * inv;

    if (lobbyShown()) {                                             // custom lobby: our buttons, everything else is swallowed
        if (press) {
            int h = lbHit(gx, gy);
            if (h >= 0) { clickSnd(); g_lbPressIdx = h; g_lbPressMs = nowMs(); __atomic_store_n(&g_lbPend, h + 1, __ATOMIC_RELEASE); }
        }
        return;
    }

    if (playShown()) {                                              // custom Play screen: tabs, lists (drag to scroll), buttons
        if (press) {
            g_ppDown = true; g_ppDragged = false; g_ppDownY = gy; g_ppLastY = gy; g_ppDownX = gx; g_ppTapHit = -1;
            int n = g_ppHitN;
            for (int i = 0; i < n && i < 40; i++)
                if (gx >= g_ppHits[i].x0 && gx < g_ppHits[i].x1 && gy >= g_ppHits[i].y0 && gy < g_ppHits[i].y1) g_ppTapHit = i;
        } else if (b == 0 && g_ppDown) {
            float ady = gy - g_ppDownY; if (ady < 0) ady = -ady;
            if (!g_ppDragged && ady > 8.f) g_ppDragged = true;
            if (g_ppDragged) {
                int sc = g_ppScroll - (int)(gy - g_ppLastY);
                if (sc > g_ppMaxScroll) sc = g_ppMaxScroll;
                if (sc < 0) sc = 0;
                g_ppScroll = sc;
            }
            g_ppLastY = gy;
        }
        if (release && g_ppDown) {
            g_ppDown = false;
            if (!g_ppDragged && g_ppTapHit >= 0 && g_ppTapHit < 40) {
                PpHit h = g_ppHits[g_ppTapHit];
                clickSnd();
                long long now2 = nowMs();
                if (h.act == 8) { g_ppTab = h.arg; g_ppScroll = 0; g_ppDelIdx = -1; }
                else if (h.act == 6) {
                    if (g_ppDelIdx == h.arg && now2 - g_ppDelMs < 2500) { g_ppDelIdx = -1; g_ppArg = h.arg; __atomic_store_n(&g_ppAct, 6, __ATOMIC_RELEASE); }
                    else { g_ppDelIdx = h.arg; g_ppDelMs = now2; g_ppToast = 1; g_ppToastMs = now2; }
                } else { g_ppArg = h.arg; __atomic_store_n(&g_ppAct, h.act, __ATOMIC_RELEASE); }
            }
        }
        return;
    }

    if (langShown()) {                                              // custom language screen: swipe, arrows, Back, Done
        if (b == 0) g_lgLastX = gx;
        if (press) {
            g_lgDown = true; g_lgDownX = gx; g_lgLastX = gx;
            int h = lgHit(gx, gy);
            if (h >= 0) {
                clickSnd(); g_lgPressBtn = h; g_lgPressMs = nowMs(); g_lgDown = false;
                if (h == 0) __atomic_store_n(&g_lgPend, 1, __ATOMIC_RELEASE);
                else if (h == 1) lgStep(-1);
                else if (h == 2) lgStep(1);
                else __atomic_store_n(&g_lgPend, 2, __ATOMIC_RELEASE);
            }
        }
        if (release && g_lgDown) {
            g_lgDown = false;
            float dx = g_lgLastX - g_lgDownX, adx = dx < 0 ? -dx : dx;
            if (dx < -28.f) lgStep(1);
            else if (dx > 28.f) lgStep(-1);
            else if (adx < 10.f) {
                if (g_lgDownX < (float)(g_lbW / 2 - 70)) lgStep(-1);
                else if (g_lgDownX > (float)(g_lbW / 2 + 70)) lgStep(1);
            }
        }
        return;
    }

    if (skinShown()) {                                              // custom skin screen: swipe, arrows, Back, Confirm
        if (b == 0) g_skLastX = gx;
        if (press) {
            g_skDown = true; g_skDownX = gx; g_skDownY = gy; g_skLastX = gx;
            int h = skHit(gx, gy);
            if (h >= 0) {
                clickSnd(); g_skPressBtn = h; g_skPressMs = nowMs(); g_skDown = false;
                if (h == 0) __atomic_store_n(&g_skPend, 1, __ATOMIC_RELEASE);
                else if (h == 1) skStep(-1);
                else if (h == 2) skStep(1);
                else if (h == 3) __atomic_store_n(&g_skPend, 2, __ATOMIC_RELEASE);
                else __atomic_store_n(&g_skPend, 3, __ATOMIC_RELEASE);
            }
        }
        if (release && g_skDown) {
            g_skDown = false;
            float dx = g_skLastX - g_skDownX, adx = dx < 0 ? -dx : dx;
            if (dx < -28.f) skStep(1);
            else if (dx > 28.f) skStep(-1);
            else if (adx < 10.f) {
                if (g_skDownX < (float)(g_lbW / 2 - 70)) skStep(-1);
                else if (g_skDownX > (float)(g_lbW / 2 + 70)) skStep(1);
            }
        }
        return;
    }

    if (g_cap[s]) {
        if (press) { releaseHold(s); g_cap[s] = false; g_drag[s] = -1; g_tapOn[s] = false; g_sMode[s] = 0; }   // a new touch with the same id
        else {
            if (g_sMode[s]) {                                         // new settings screen
                if (b == 0) {
                    g_capFrame[s] = g_frame;
                    if (g_sMode[s] == 2) setSliderTo(g_sRow[s], gx);
                    else {
                        float dy = gy - g_tapY[s];
                        if (dy > 3.f || dy < -3.f) g_tapMoved[s] = true;
                        if (g_tapMoved[s]) {
                            int v = g_tapScroll[s] - (int)dy;
                            STile tl[24];
                            int smax = 0;
                            setBuild(g_setTab, tl, &smax);
                            if (v > smax) v = smax;
                            if (v < 0) v = 0;
                            g_setScroll = v;
                        }
                    }
                }
                if (release) {
                    if (g_sMode[s] == 1 && !g_tapMoved[s] && g_sRow[s] >= 0) setTap(g_sRow[s]);
                    if (g_sMode[s] == 2 && S_ITEMS[g_sRow[s]].id == SI_RDIST) g_vdOnRelease = 1;
                    g_sMode[s] = 0; g_cap[s] = false;
                } else if (g_frame - g_capFrame[s] > 120) { g_sMode[s] = 0; g_cap[s] = false; }
                return;
            }
            if (g_tapOn[s]) {                                         // Options page: drag scrolls, a still tap switches on release
                if (b == 0) {
                    float dy = gy - g_tapY[s];
                    if (dy > 3.f || dy < -3.f) g_tapMoved[s] = true;
                    if (g_tapMoved[s]) optSetScroll(g_tapScroll[s] - (int)dy);
                    g_capFrame[s] = g_frame;
                }
                if (release) {
                    if (!g_tapMoved[s] && g_tapRow[s] >= 0) optTap(g_tapRow[s]);
                    g_tapOn[s] = false; g_cap[s] = false; g_drag[s] = -1;
                } else if (g_frame - g_capFrame[s] > 120) {
                    g_tapOn[s] = false; g_cap[s] = false; g_drag[s] = -1;
                }
                return;
            }
            if (g_holdBtn[s] >= 0) {                                  // a held game button (attack / place / jump / sneak / d-pad)
                if (b == 0 && g_holdBtn[s] == B_JOY) joyUpdate(gx, gy);
                if (b == 0 && (g_holdBtn[s] == B_ATTACK || g_holdBtn[s] == B_PLACE)) {   // sliding the thumb turns the camera
                    g_holdDx += gx - g_lastTx[s]; g_holdDy += gy - g_lastTy[s];
                    g_lastTx[s] = gx; g_lastTy[s] = gy;
                }
                if (release) { releaseHold(s); g_cap[s] = false; g_drag[s] = -1; }
                return;
            }
            if (g_drag[s] >= 0 && g_editMode) {                       // dragging an in-game button
                int i = g_drag[s], bx, by, bw, bh;
                if (inGameRect(i, &bx, &by, &bw, &bh)) {
                    int nx = (int)(gx - g_grabX[s]), ny = (int)(gy - g_grabY[s]);
                    int maxX = (int)g_guiW - bw, maxY = (int)g_guiH - bh;
                    g_btnX[i] = nx < 0 ? 0 : (nx > maxX ? maxX : nx);
                    g_btnY[i] = ny < 0 ? 0 : (ny > maxY ? maxY : ny);
                }
                g_capFrame[s] = g_frame;
            }
            if (release || g_frame - g_capFrame[s] > 120) {
                if (g_drag[s] >= 0) g_cfgDirty = true;
                g_cap[s] = false;
                g_drag[s] = -1;
            }
            return;
        }
    }

    bool optVisible = g_frame - g_lastOptFrame <= 2;
    if (optVisible && press && setPress(s, gx, gy)) return;
    if (optVisible && press) {
        int hit = optHit(gx, gy);
        if (g_ctrlPage && !g_setNative && gx >= OPT_CTRL_X0 && gy >= OPT_CY0 && gy < OPT_CY1) {   // Touch Controls page
            ctrlTap(gx, gy);
            g_cap[s] = true; g_capFrame[s] = g_frame; g_drag[s] = -1;
            return;
        }
        if (g_optPage) {
            if (hit >= 0 || hit == -3) {                   // tile or empty page area: tap = switch (on release), drag = scroll
                g_cap[s] = true; g_capFrame[s] = g_frame; g_drag[s] = -1;
                g_tapOn[s] = true; g_tapRow[s] = hit; g_tapY[s] = gy; g_tapScroll[s] = g_optScroll; g_tapMoved[s] = false;
                return;
            }
            g_optPage = false; g_ctrlPage = false;         // another tab / Back: close our page, game handles the tap
        }
    }
    if (optVisible) { orig_feed(b, down, x, y, id); return; }   // no HUD buttons on the Options screen

    bool hudShown = g_frame - g_lastHudFrame <= 2;
    if (press) g_dbgTouch++;
    if (hudShown && press) {
        if (g_editMode) {
            for (int k = 0; k < EP_N; k++) {                        // edit panel
                int tx, ty, tw, th;
                if (!tbRect(k, &tx, &ty, &tw, &th) || gx < tx || gx >= tx + tw || gy < ty || gy >= ty + th) continue;
                editPanelTap(k);
                g_cap[s] = true; g_capFrame[s] = g_frame; g_drag[s] = -1;
                return;
            }
        }
        for (int i = 0; i < B_COUNT; i++) {                         // in-game buttons (and the map in edit mode)
            int bx, by, bw, bh;
            if (i == B_MAP && !g_editMode) continue;                 // a normal tap on the map does nothing
            if (!inGameRect(i, &bx, &by, &bw, &bh)) continue;
            if (gx < bx || gx >= bx + bw || gy < by || gy >= by + bh) continue;
            g_cap[s] = true; g_capFrame[s] = g_frame;
            if (g_editMode) {                                       // select and start dragging
                g_editSel = i;
                if (g_btnX[i] < 0) { g_btnX[i] = bx; g_btnY[i] = by; if (i != B_MAP && i != B_JOY) { g_btnW[i] = bw; g_btnH[i] = bh; } }
                g_drag[s] = i;
                g_grabX[s] = gx - bx;
                g_grabY[s] = gy - by;
            } else if (isHoldBtn(i)) {                              // hold buttons: down now, up on release
                g_drag[s] = -1;
                g_holdBtn[s] = i;
                g_lastTx[s] = gx; g_lastTy[s] = gy;
                g_dbgHit++;
                if (i == B_JOY) joyUpdate(gx, gy);
                else __atomic_or_fetch(&g_holdMask, 1u << i, __ATOMIC_ACQ_REL);
            } else {
                g_drag[s] = -1;
                __atomic_fetch_or(&g_pending, 1u << i, __ATOMIC_ACQ_REL);
            }
            return;
        }
    }
    if (hudShown && g_ctrlMode == 3) {                                   // learn how far the game turns for a finger movement
        if (press) { g_lastTx[s] = gx; g_lastTy[s] = gy; }
        else if (b == 0) { g_natDx += gx - g_lastTx[s]; g_natDy += gy - g_lastTy[s]; g_lastTx[s] = gx; g_lastTy[s] = gy; }
    }
    orig_feed(b, down, x, y, id);
}

// ---- Keep Inventory / No Soulsand Slow ----
static void (*orig_dropGear)(void*, int) = nullptr;
static void my_dropGear(void* self, int a) {
    if (g_on[B_KEEPINV] && self == g_localPlayer) return;          // keep the items when you die
    orig_dropGear(self, a);
}

static void (*orig_invDropAll)(void*, bool) = nullptr;
static void my_invDropAll(void* self, bool b) {
    if (g_on[B_KEEPINV]) return;
    orig_invDropAll(self, b);
}

static void (*orig_soul)(void*, void*, const void*, void*) = nullptr;
static void my_soul(void* self, void* region, const void* pos, void* ent) {
    if (g_on[B_NOSOUL]) return;                                    // soulsand does not slow you down
    orig_soul(self, region, pos, ent);
}

// ---- chat commands: only in a local (single-player) world, never on a server ----
// The game itself runs lines that start with '/' through its own command parser, but only in a
// local world (GuiData::addMessage checks that). The game already contains the whole list of
// commands (/timeset, /give, /gamemode, /summon ...) - they are just never switched on in this
// build. We switch them on once per world, and add a few of our own as a fallback.
static char g_say[8][200];
static int g_nsay = 0;
static void say(const char* msg) {                                  // collect the answer lines of one command
    if (g_nsay < 8) { strncpy(g_say[g_nsay], msg, 199); g_say[g_nsay][199] = 0; g_nsay++; }
}

static void localMsg(const char* msg) {                             // print one extra line in the chat
    static const void* empty = nullptr;
    if (!empty) empty = makeStr("");
    const void* m = makeStr(msg);
    if (client_sendLocalMessage && g_client && empty && m) client_sendLocalMessage(g_client, empty, m);
}

// A world counts as local only when every available signal says so (the game uses the same test).
static bool isLocalWorld() {
    if (!client_getServer || !g_client) return false;
    void* mc = client_getServer(g_client);
    if (!mc) return false;
    if (!mc_isOnlineClient && !client_getConnectedServer) return false;     // cannot tell: treat as server
    if (mc_isOnlineClient && mc_isOnlineClient(mc)) return false;
    if (client_getConnectedServer) {
        const void* ref = client_getConnectedServer(g_client);
        const char* name = ref ? *(const char* const*)ref : nullptr;
        if (name && name[0]) return false;
    }
    return true;
}

// Switch on the game's own commands. A guard file is written first; if the game ever dies in here
// the next start sees it and skips this step (our own fallback commands keep working).
static void registerNativeCommands(void* client) {
    if (!client_getServer || !mc_getCommandParser || !g_localPlayer) return;
    void* mc = client_getServer(client);
    if (!mc) return;
    void* parser = mc_getCommandParser(mc);
    void* level = entity_getLevel ? entity_getLevel(g_localPlayer) : nullptr;
    void* opts = client_getOptions(client);
    if (!parser || !level || !opts) return;

    if (g_guardPath[0]) { FILE* f = fopen(g_guardPath, "w"); if (f) { fputs("enabling commands\n", f); fclose(f); } }
    if (parser_clear) parser_clear(parser);                         // forget commands that point at an old world
    if (cmds_setupServer) cmds_setupServer(parser, level);
    if (cmds_setupDebug) cmds_setupDebug(parser, opts);
    if (cmds_setupProfiling) cmds_setupProfiling(parser, opts);
    void* gm = mc_getGameMode ? mc_getGameMode(mc) : nullptr;
    void* arch = client_getLevelArchiver ? client_getLevelArchiver(client) : nullptr;
    void* tex = client_getTextures ? client_getTextures(client) : nullptr;
    if (cmds_setupStandard && gm && arch && tex) cmds_setupStandard(parser, g_localPlayer, tex, arch, gm);
    if (g_guardPath[0]) remove(g_guardPath);
    LOG("game commands enabled");
}

// returns true when the line was one of our own commands
static bool runCommand(void* self, const char* line) {
    char buf[160];
    strncpy(buf, line, sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    char* argv[8];
    int argc = 0;
    for (char* p = strtok(buf, " "); p && argc < 8; p = strtok(nullptr, " ")) argv[argc++] = p;
    if (argc == 0) return false;
    const char* cmd = argv[0][0] == '/' ? argv[0] + 1 : argv[0];    // the leading '/' may or may not be there
    char out[120];

    if (!strcmp(cmd, "help")) {
        say("LegendPro: /timeset /timeadd /timelock /timestop /tickset /setworldspawn /spawning /give /clearInventory");
        say("LegendPro: /player /health /hunger /gethealth /getpos /gamemode /effect /enchant /disenchant /xp");
        say("LegendPro: /rain /lightning /summon /wipeout /longpick /screenshot /export /import /setskin");
        say("LegendPro: /aigoals /bounds /paths /villages /profile    mine: /tp x y z  /jmp n  /heal  /lvl N  /timestart");
        return true;
    }
    if (!strcmp(cmd, "getpos")) {
        const float* p = entity_getPos ? entity_getPos(self) : nullptr;
        if (!p) return false;
        snprintf(out, sizeof out, "LegendPro: x=%.1f y=%.1f z=%.1f", p[0], p[1], p[2]);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "tp")) {
        if (!entity_setPos) return false;
        if (argc < 4) { say("LegendPro: usage /tp x y z"); return true; }
        float v[3] = {(float)atof(argv[1]), (float)atof(argv[2]), (float)atof(argv[3])};
        entity_setPos(self, v);
        snprintf(out, sizeof out, "LegendPro: teleported to %.1f %.1f %.1f", v[0], v[1], v[2]);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "gamemode") || !strcmp(cmd, "gm")) {
        if (!player_setGameType) return false;
        int mode = -1;
        if (argc >= 2) {
            const char* a = argv[1];
            if (!strcmp(a, "0") || !strcmp(a, "s") || !strcmp(a, "survival")) mode = 0;
            else if (!strcmp(a, "1") || !strcmp(a, "c") || !strcmp(a, "creative")) mode = 1;
        }
        if (mode < 0) { say("LegendPro: usage /gamemode 0|1"); return true; }
        player_setGameType(self, mode);
        say(mode ? "LegendPro: creative mode" : "LegendPro: survival mode");
        return true;
    }
    if (!strcmp(cmd, "time")) {
        void* level = entity_getLevel ? entity_getLevel(self) : nullptr;
        if (!level_setTime || !level) return false;
        if (argc < 3 || strcmp(argv[1], "set") != 0) { say("LegendPro: usage /time set day|night|noon|midnight|N"); return true; }
        int t = -1;
        const char* a = argv[2];
        if (!strcmp(a, "day")) t = 1000;
        else if (!strcmp(a, "noon")) t = 6000;
        else if (!strcmp(a, "night")) t = 14000;
        else if (!strcmp(a, "midnight")) t = 18000;
        else if (a[0] >= '0' && a[0] <= '9') t = atoi(a);
        if (t < 0) { say("LegendPro: usage /time set day|night|noon|midnight|N"); return true; }
        level_setTime(level, t);
        snprintf(out, sizeof out, "LegendPro: time set to %d", t);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "timeset") || !strcmp(cmd, "timeadd")) {
        void* level = entity_getLevel ? entity_getLevel(self) : nullptr;
        if (!level_setTime || !level) return false;
        bool add = cmd[4] == 'a';
        if (argc < 2) { say("LegendPro: usage /timeset day|night|noon|midnight|N   /timeadd N"); return true; }
        int t = -1;
        const char* a = argv[1];
        if (!add && !strcmp(a, "day")) t = 1000;
        else if (!add && !strcmp(a, "noon")) t = 6000;
        else if (!add && !strcmp(a, "night")) t = 14000;
        else if (!add && !strcmp(a, "midnight")) t = 18000;
        else if ((a[0] >= '0' && a[0] <= '9') || (a[0] == '-' && a[1])) t = atoi(a);
        else { say("LegendPro: usage /timeset day|night|noon|midnight|N   /timeadd N"); return true; }
        if (add) { if (!level_getTime) return false; t = level_getTime(level) + t; }
        if (t < 0) t = 0;
        level_setTime(level, t);
        snprintf(out, sizeof out, "LegendPro: time set to %d", t);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "gethealth")) {
        if (!mob_getHealth) return false;
        snprintf(out, sizeof out, "LegendPro: health %d", mob_getHealth(self));
        say(out);
        return true;
    }
    if (!strcmp(cmd, "health")) {
        if (!mob_heal || !mob_getHealth) return false;
        int want = argc >= 2 ? atoi(argv[1]) : 20;
        int cur = mob_getHealth(self);
        if (want > cur) mob_heal(self, want - cur);
        snprintf(out, sizeof out, "LegendPro: health %d", mob_getHealth(self));
        say(out);
        return true;
    }
    if (!strcmp(cmd, "xp") || !strcmp(cmd, "lvl")) {
        bool lvl = cmd[0] == 'l';
        if (lvl ? !player_addLevels : !player_addXp) return false;
        if (argc < 2) { say(lvl ? "LegendPro: usage /lvl N" : "LegendPro: usage /xp N"); return true; }
        int n = atoi(argv[1]);
        if (n < 0) n = 0;
        if (n > 1000) n = 1000;
        if (lvl) player_addLevels(self, n); else player_addXp(self, n);
        snprintf(out, sizeof out, lvl ? "LegendPro: +%d levels" : "LegendPro: +%d xp", n);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "setworldspawn")) {
        void* level = entity_getLevel ? entity_getLevel(self) : nullptr;
        const float* p = entity_getPos ? entity_getPos(self) : nullptr;
        if (!level_setSpawn || !level || !p) return false;
        int pos[3] = {(int)__builtin_floorf(p[0]), (int)__builtin_floorf(p[1]), (int)__builtin_floorf(p[2])};
        level_setSpawn(level, pos);
        snprintf(out, sizeof out, "LegendPro: world spawn set to %d %d %d", pos[0], pos[1], pos[2]);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "timelock") || !strcmp(cmd, "timestop") || !strcmp(cmd, "timestart")) {
        void* level = entity_getLevel ? entity_getLevel(self) : nullptr;
        if (!level_setTime || !level || !level_getTime) return false;
        if (!strcmp(cmd, "timestart")) {
            g_timeLock = -1;
            say("LegendPro: time runs again");
        } else {
            int t = argc >= 2 ? atoi(argv[1]) : level_getTime(level);
            if (t < 0) t = 0;
            g_timeLock = t;
            snprintf(out, sizeof out, "LegendPro: time locked at %d  (/timestart to unlock)", t);
            say(out);
        }
        return true;
    }
    if (!strcmp(cmd, "clearinventory")) {
        if (!inv_clearSlot) return false;
        void* inv = *(void**)((char*)self + 0xDFC);                 // Player::mInventory (read from Player::getSelectedItem)
        if (!inv) return false;
        for (int i = 0; i < 45; i++) inv_clearSlot(inv, i);
        say("LegendPro: inventory cleared");
        return true;
    }
    if (!strcmp(cmd, "jmp")) {
        const float* p = entity_getPos ? entity_getPos(self) : nullptr;
        if (!entity_setPos || !entity_getViewVector || !p) return false;
        float n = argc >= 2 ? (float)atof(argv[1]) : 5.f;
        if (n > 200.f) n = 200.f;
        if (n < -200.f) n = -200.f;
        float v[3] = {0.f, 0.f, 0.f};
        entity_getViewVector(v, self, 1.0f);
        float np[3] = {p[0] + v[0] * n, p[1] + v[1] * n, p[2] + v[2] * n};
        entity_setPos(self, np);
        snprintf(out, sizeof out, "LegendPro: moved %.0f blocks along your view", n);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "heal")) {
        if (!mob_heal) return false;
        int n = argc >= 2 ? atoi(argv[1]) : 20;
        if (n < 1) n = 1;
        if (n > 40) n = 40;
        mob_heal(self, n);
        snprintf(out, sizeof out, "LegendPro: healed %d", n);
        say(out);
        return true;
    }
    if (!strcmp(cmd, "give")) {
        if (!item_ctor || !player_drop) return false;
        int id = argc >= 2 ? atoi(argv[1]) : 0;
        int count = argc >= 3 ? atoi(argv[2]) : 1;
        int data = argc >= 4 ? atoi(argv[3]) : 0;
        if (id < 1 || id > 511) { say("LegendPro: usage /give id [count] [data]  (id 1-511)"); return true; }
        if (count < 1) count = 1;
        if (count > 64) count = 64;
        alignas(8) unsigned char item[128];
        memset(item, 0, sizeof item);
        item_ctor(item, id, count, data);
        player_drop(self, item, false);                             // drops the stack at your feet
        snprintf(out, sizeof out, "LegendPro: gave %d x item %d", count, id);
        say(out);
        return true;
    }
    return false;                                                   // not ours: normal chat / server command
}

// The game's command parser: let it run first. If it does not know the command ("... not found"),
// try our own list; its answer replaces the error line.
// ServerCommandParser::executeCommand is a static function: r0 = the result (std::string, returned through
// a hidden pointer), r1 = the command line (std::string const&), r2 = the user name (std::string by value).
// All four registers are forwarded untouched; only r1 is read.
// IMPORTANT: the function also returns that result pointer in r0 and the game uses it right after the
// call, so this hook must return `ret` on every path.
static void* (*orig_exec)(void*, const void*, void*, void*) = nullptr;
static void* my_exec(void* ret, const void* cmd, void* user, void* extra) {
    orig_exec(ret, cmd, user, extra);
    if (!ret || !cmd || !g_on[B_CMDS] || !g_localPlayer) return ret;
    const char* res = *(const char* const*)ret;                     // the std::string the parser returned
    if (!res || !strstr(res, "not found")) return ret;                  // the game ran it (or gave another error)
    const char* line = *(const char* const*)cmd;
    if (!line || (uintptr_t)line < 0x10000) return ret;
    g_nsay = 0;
    if (!runCommand(g_localPlayer, line)) return ret;               // not ours either: the game's error stays
    g_msgQueued = 0;                                                // lines 2.. wait until the game is done with this message
    for (int i = 1; i < g_nsay && g_msgQueued < 8; i++) {
        strncpy(g_msgQueue[g_msgQueued], g_say[i], 199);
        g_msgQueue[g_msgQueued][199] = 0;
        g_msgQueued++;
    }
    const void* holder = makeStr(g_nsay ? g_say[0] : "");
    if (holder) *(const void**)ret = *(const void* const*)holder;
    return ret;
}

// Player Names: the game asks every entity whether its name tag may be shown; say yes
// (names of players are drawn by LevelRenderer::renderNameTags, which only handles players).
static bool (*orig_canTag)(void*) = nullptr;
static bool my_canTag(void* self) {
    if (g_on[B_NAMES]) return true;
    return orig_canTag(self);
}

// Player Names, own tag. The game's renderNameTags loop may not draw the local player's tag (or the player
// is not in its list). We watch EntityRenderer::renderText: if the game did not draw our own tag during
// renderNameTags, we draw it ourselves right after (third person only; in first person the camera sits
// inside the head so nothing could be seen anyway).
static const void* getOwnName(void* o) {
    // 1) The name the game itself uses for the local player (Player::mName, written by Player::setName at +0xD28).
    //    On servers this is the real login name; Options::getUsername can be a different, saved value.
    if (g_localPlayer) {
        const void* obj = (const char*)g_localPlayer + 0xD28;
        const char* c = *(const char* const*)obj;
        if ((uintptr_t)c > 0x10000) {
            int len = *(const int*)(c - 12);
            if (len > 0 && len <= 32 && (unsigned char)c[0] >= 32) return obj;
        }
    }
    // 2) Fallback: Options::getUsername (kept forever, see below)
    if (g_nameHolder && *(const int*)(g_nameHolder - 12) > 0) return &g_nameHolder;
    if (!o || !opt_getUsername) return nullptr;
    const char* tmp = nullptr;
    ((void* (*)(const char**, void*))opt_getUsername)(&tmp, o);      // sret call; we keep the returned reference on purpose
    if (tmp && *(const int*)(tmp - 12) > 0) { g_nameHolder = tmp; return &g_nameHolder; }
    return nullptr;
}
static void (*orig_renderNameTags)(void*, float) = nullptr;
static void my_renderNameTags(void* self, float a) {
    orig_renderNameTags(self, a);
    // The game never draws the local player's own tag (EntityRenderer::renderText returns when the entity is the
    // dispatcher's camera entity), so after the normal loop we draw it ourselves. Third person only.
    if (!g_on[B_NAMES] || !g_localPlayer || !g_client) return;
    if (!disp_getInstance || !disp_getRenderer || !er_renderText || !client_getOptions || !opt_getPersp) return;
    void* o = client_getOptions(g_client);
    if (!o || opt_getPersp(o) == 0) return;                         // first person: own tag cannot be seen
    const void* un = getOwnName(o);
    if (!un) return;
    void* disp = disp_getInstance();
    if (!disp) return;
    int rid = *(int*)((char*)g_localPlayer + 0x108);               // entity's renderer id (as renderNameTags reads it)
    void* rend = disp_getRenderer(disp, rid);
    if (!rend) return;
    // The camera-entity check reads dispatcher+0x1c (getter is only 4 bytes, cannot be hooked). For this one call
    // that field points to a small fake "entity" whose position (+8,+0xc,+0x10, the only fields
    // Entity::distanceToSqr(Entity const&) reads) equals the player's: distance 0, so the tag is drawn. Then restore.
    void** camSlot = (void**)((char*)disp + 0x1c);
    void* savedCam = *camSlot;
    if (savedCam != g_localPlayer) return;                          // camera is not the local player (freecam): do nothing
    static float fake[16];
    memset(fake, 0, sizeof fake);
    memcpy((char*)fake + 8, (char*)g_localPlayer + 8, 12);
    *camSlot = (void*)fake;
    er_renderText(rend, g_localPlayer, un, a, 0.f);
    *camSlot = savedCam;
}

// No Hurt Cam: skip the camera shake / tilt when you take damage.
static void (*orig_bobHurt)(void*, void*, float) = nullptr;
static void my_bobHurt(void* self, void* matrix, float t) {
    if (g_on[B_NOHURT]) return;
    orig_bobHurt(self, matrix, t);
}

// The game's Options screen: draw our tab/page on top of it every frame.
static void (*orig_optRender)(void*, int, int, float) = nullptr;
static void my_optRender(void* self, int mx, int my, float a) {
    orig_optRender(self, mx, my, a);
    if (!g_client) return;
    if (self) {   // Screen::setSize stores width at +0xC and height at +0x10 (GUI units): the layout the game's own buttons really use
        int sw = *(int*)((char*)self + 0xC), sh = *(int*)((char*)self + 0x10);
        if (sw > 200 && sw < 3000 && sh > 60 && sh < 3000) g_scrRealW = sw;
    }
    g_lastOptFrame = g_frame;
    drawOptionsPage(g_client);
    glFlushQuads();
}

// ---- freecam: shift only the CAMERA's view of the player position ----
// Entity::getInterpolatedPosition is used both to place the camera and to draw
// entities. We only add the offset when the caller is one of the camera
// functions, so the player's body stays where it really is (it shows up like
// an NPC) while the camera flies around, also through blocks.
static bool inRange(uintptr_t a, uintptr_t start, uintptr_t size) {
    return start && a >= start && a < start + size;
}

static Vec3* (*orig_interp)(Vec3*, void*, float) = nullptr;
__attribute__((noinline)) static Vec3* my_interp(Vec3* ret, void* self, float a) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0) & ~(uintptr_t)1;
    orig_interp(ret, self, a);
    if (g_freecam && self && self == g_player) {
        if (inRange(lr, g_rngMove, 2720) || inRange(lr, g_rngComp, 480) || inRange(lr, g_rngFrom, 164)) {
            ret->x += g_camOff.x;
            ret->y += g_camOff.y;
            ret->z += g_camOff.z;
        }
    }
    return ret;
}

// Freecam camera rotation: only the CAMERA's rotation is replaced (the body keeps its own).
static float* (*orig_irot)(float*, void*, float) = nullptr;
__attribute__((noinline)) static float* my_irot(float* ret, void* self, float a) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0) & ~(uintptr_t)1;
    orig_irot(ret, self, a);
    if (g_freecam && g_fcLook && self && self == g_player &&
        (inRange(lr, g_rngMove, 2720) || inRange(lr, g_rngPrep, 456))) {
        // moveCameraToPlayer = the picture; EntityRenderDispatcher::prepare = the direction text/name tags face (billboard).
        ret[0] = g_fcRot[0];
        ret[1] = g_fcRot[1];
        return ret;
    }
    return ret;
}

// While freecam is on the player does not walk: the movement the player would
// have made is applied to the camera instead. Joystick/D-pad = horizontal,
// jump button = up (only upward motion is used, so gravity never pulls the
// camera down), sneak button = down (handled in my_update).
static void (*orig_lpmove)(void*, const float*) = nullptr;
static void my_lpmove(void* self, const float* d) {
    if (g_freecam && self && self == g_player) {
        float dx = d[0], dz = d[2];
        if (g_fcLook && entity_getRotation) {                // walking direction follows the camera, not the body
            float br[2] = {0.f, 0.f};
            entity_getRotation(br, self);
            float dy = (g_fcRot[g_yawIdx] - br[g_yawIdx]) * 0.017453292f;
            float cs = __builtin_cosf(dy), sn = __builtin_sinf(dy);
            float nx = dx * cs - dz * sn, nz = dz * cs + dx * sn;
            dx = nx; dz = nz;
        }
        g_camOff.x += dx * FC_MOVE_MUL;
        g_camOff.z += dz * FC_MOVE_MUL;
        if (d[1] > 0.f) g_camOff.y += d[1];           // jump held = rise
        fcClamp();
        return;
    }
    orig_lpmove(self, d);
}

// Freecam look: touch-look normally turns the BODY (and the camera follows it). While freecam is on we let the game
// turn the body as usual, measure how much it turned, give that turn to the camera rotation instead and put the body
// rotation back. So the body does not spin and you can look at its face.
static void (*orig_lpturn)(void*, const float*, bool) = nullptr;
static void my_lpturn(void* self, const float* v, bool b) {
    bool fc = g_freecam && self && self == g_player;
    if (fc && g_fcLook && entity_getRotation && entity_setRot) {
        float* rot = g_fcRot;
        float before[2] = {0.f, 0.f}, after[2] = {0.f, 0.f};
        entity_getRotation(before, self);
        orig_lpturn(self, v, b);
        entity_getRotation(after, self);
        {
            rot[0] += after[0] - before[0];
            rot[1] += after[1] - before[1];
            float pi = rot[1 - g_yawIdx];                           // pitch stays between -90 and 90
            if (pi > 90.f) pi = 90.f;
            if (pi < -90.f) pi = -90.f;
            rot[1 - g_yawIdx] = pi;
        }
        entity_setRot(self, before);                                // the body keeps its rotation
        return;
    }
    orig_lpturn(self, v, b);
}

// Installed lazily (first time freecam is switched on, on the game thread, which is the only thread that runs
// LocalPlayer::localPlayerTurn), so merely loading a world can never be affected by this hook.
static void installLookHook() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    if (!g_gameLib || !orig_irot || !entity_getRotation || !entity_setRot) return;
    bool t = hookSym(g_gameLib, "_ZN11LocalPlayer15localPlayerTurnERK4Vec2b", (void*)my_lpturn, (void**)&orig_lpturn, false);
    g_fcLook = t && orig_lpturn;
}

// ---- own jump / sneak / D-pad: written into the game's move input after MoveInputHandler::tick ----
// LocalPlayer::updateAi reads (decoded): input+4 = strafe, input+8 = forward, input+0x43 = jumping; +0x4e = sneak flag.
// The signs of the two axes are NOT verified: the "Flip" switches in Touch Controls fix a mirrored D-pad.
static void (*orig_miTick)(void*, void*) = nullptr;
static void my_miTick(void* self, void* player) {
    unsigned hm = g_holdMask, dp = g_dpadMask;
    bool sneak = ((hm >> B_SNEAK) & 1u) || ((dp >> 4) & 1u);
    static bool sneakWas = false;
    g_dbgTick++;
    static bool jumpWas = false;
    bool jumpHeld = (hm >> B_JUMP) & 1u;
    // Feed the game's own button states BEFORE its tick, so everything it derives from them (flying up / down,
    // double-tap to fly, sneaking, step sound ...) works exactly like the real buttons: +0x4d jump, +0x46 sneak, +0x4e sneak toggle.
    if (jumpHeld || jumpWas) *((char*)self + 0x4d) = jumpHeld ? 1 : 0;
    if (sneak || sneakWas) { *((char*)self + 0x46) = sneak ? 1 : 0; *((char*)self + 0x4e) = sneak ? 1 : 0; }
    jumpWas = jumpHeld;
    orig_miTick(self, player);
    char* mi = (char*)self;
    if (g_client && mc_getInput && mih_getMoveTurnInput) {              // the object the game's player code really reads
        void* ih = mc_getInput(g_client);
        void* m = ih ? mih_getMoveTurnInput(ih) : nullptr;
        if ((uintptr_t)m > 0x10000) mi = (char*)m;
    }
    if (mi == (char*)self) g_dbgSame++;
    if (sneak || sneakWas) { mi[0x4e] = sneak ? 1 : 0; mi[0x46] = sneak ? 1 : 0; mi[0x3c] = sneak ? 1 : 0; }
    sneakWas = sneak;
    float jx = g_joyX, jy = g_joyY;
    if ((dp & 0x1EFu) || jx != 0.f || jy != 0.f) {                      // D-pad (the centre cell only sneaks) or joystick
        float fx = 0.f, fy = 0.f;
        for (int k = 0; k < 9; k++) {
            if (!((dp >> k) & 1u) || k == 4) continue;
            int col = k % 3, row = k / 3;
            fx += col == 0 ? -1.f : (col == 2 ? 1.f : 0.f);
            fy += row == 0 ? 1.f : (row == 2 ? -1.f : 0.f);
        }
        if (fx > 1.f) { fx = 1.f; }
        if (fx < -1.f) { fx = -1.f; }
        if (fy > 1.f) { fy = 1.f; }
        if (fy < -1.f) { fy = -1.f; }
        if (fx != 0.f && fy != 0.f) { fx *= 0.70710678f; fy *= 0.70710678f; }
        if (jx != 0.f || jy != 0.f) { fx = jx; fy = -jy; g_dbgJoy++; }   // joystick wins, analog
        // learned signs (until learned: xa>0 = left, ya>0 = forward, like Java Edition)
        const void* ab2 = player ? (const char*)player + 0xd2c : nullptr;
        bool flying = ab2 && abil_isFlying && abil_isFlying(ab2);
        float gainNow = (sneak && !flying) ? 0.3f : 1.f;               // sneaking = slow walking, the same 0.3 the game uses
        float xa = fx * gainNow * (g_xaRight == 1 ? 1.f : -1.f) * (g_dpFlipX ? -1.f : 1.f);
        float ya = fy * gainNow * (g_yaFwd == -1 ? -1.f : 1.f) * (g_dpFlipY ? -1.f : 1.f);
        *(float*)(mi + 4) = xa;
        *(float*)(mi + 8) = ya;
        g_cmdXa = xa; g_cmdYa = ya;
    } else { g_cmdXa = 0.f; g_cmdYa = 0.f; }
    if ((hm >> B_JUMP) & 1u) {
        mi[0x43] = 1; g_dbgJump++;
    }
    if (dp & 0x1EFu) g_dbgDpad++;
}

// In crosshair mode a tap or hold on the empty screen must not place, break or hit. Using an item is still allowed
// (apple, potion, bow, snowball, bucket ...): usable item in the hand and the crosshair is not on a mob / player.
static bool nativeUseAllowed() {
    if (!g_localPlayer || !player_getSelectedItem) return false;
    void* it = player_getSelectedItem(g_localPlayer);
    if ((uintptr_t)it < 0x10000) return false;
    if (item_isNull && item_isNull(it)) return false;
    bool usable = (item_getMaxUseDuration && item_getMaxUseDuration(it) > 0) ||
                  (item_isThrowable && item_isThrowable(it)) ||
                  (item_isLiquidClip && item_isLiquidClip(it));
    return usable && hitType() != 1;
}
// In crosshair mode a tap or hold on the empty screen only turns the camera (the game's own handlers are skipped).
static void (*orig_buildAtk)(void*) = nullptr;
static void my_buildAtk(void* self) { if (g_ctrlMode == 3 && !g_ownCall && !nativeUseAllowed()) return; orig_buildAtk(self); }
static void (*orig_destroyAtk)(void*) = nullptr;
static void my_destroyAtk(void* self) { if (g_ctrlMode == 3 && !g_ownCall && !(nativeUseAllowed() && hitType() != 0)) return; orig_destroyAtk(self); }

static bool (*orig_buildAction)(void*, void*) = nullptr;
static bool my_buildAction(void* self, void* intent) {
    // crosshair mode: only our own Break / Place buttons may build, break or interact
    if (g_ctrlMode == 3 && !g_ownCall && !(g_holdMask & ((1u << B_ATTACK) | (1u << B_PLACE)))) {
        int bits = intent ? *(const int*)intent : 0;
        bool breaks = (bits & 0x04) && hitType() == 0;               // 0x04 = destroy bit: never break a block from a screen tap
        if (!(nativeUseAllowed() && !breaks)) return true;
    }
    return orig_buildAction(self, intent);
}

// ---- hide the game's own touch buttons (D-pad, jump, sneak ...) while one of our presets is on ----
static float g_glyphMaxBottom = 0.f;
// Is this native touch button one of the movement buttons? (D-pad, jump, sneak ... sit lower on the screen; chat / pause sit at the top.)
// TouchControl keeps its area as std::function<RectangleArea()> at +4 (invoker at +0x10); RectangleArea = {x0, x1, y0, y1}.
static bool glyphIsMovement(void* self) {
    char* c = (char*)self;
    void* mgr = *(void**)(c + 0xc);
    void* inv = *(void**)(c + 0x10);
    if (!mgr || !inv) return true;
    float ra[8] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    ((void (*)(void*, void*))inv)(ra, c + 4);
    float y0 = ra[2], y1 = ra[3];
    if (y1 > g_glyphMaxBottom) g_glyphMaxBottom = y1;
    if (g_glyphMaxBottom <= 1.f) return false;
    return (y0 + y1) * 0.5f > 0.28f * g_glyphMaxBottom;
}
static void (*orig_glyphRender)(void*, void*) = nullptr;
static void my_glyphRender(void* self, void* ctx) {
    if (g_ctrlMode != 0 && g_hideNative && glyphIsMovement(self)) return;
    orig_glyphRender(self, ctx);
}
static void (*orig_glyphTick)(void*, void*, void*, int) = nullptr;
static void my_glyphTick(void* self, void* q, void* res, int a) {
    if (g_ctrlMode != 0 && g_hideNative && glyphIsMovement(self)) return;   // hidden buttons must not react to touches either
    orig_glyphTick(self, q, res, a);
}

// ---- feature hooks: skip the original function when the toggle is on ----
static void (*orig_clouds)(void*, float) = nullptr;
static void my_clouds(void* self, float t) {
    g_levelRenderer = self; g_lrFrame = g_frame;                      // remember the LevelRenderer (FPS boost refreshes its render grid)
    if (g_on[B_NOCLOUD]) return;
    orig_clouds(self, t);
}

static void (*orig_stars)(void*, float) = nullptr;
static void my_stars(void* self, float t) {
    if (g_on[B_NOSTAR]) return;
    orig_stars(self, t);
}

// Clear Weather: no rain level, not raining, no rain ticks.
// (Weather::setRainLevel is only 4 bytes long - too small to hook safely.)
static float (*orig_getRain)(void*, float) = nullptr;
static float my_getRain(void* self, float a) {
    if (g_on[B_CLEAR]) return 0.f;
    return orig_getRain(self, a);
}

static bool (*orig_isRaining)(void*) = nullptr;
static bool my_isRaining(void* self) {
    if (g_on[B_CLEAR]) return false;
    return orig_isRaining(self);
}

static void (*orig_tickRain)(void*) = nullptr;
static void my_tickRain(void* self) {
    if (g_on[B_CLEAR]) return;
    orig_tickRain(self);
}

static void (*orig_outline)(void*, void*, const void*, float, bool) = nullptr;
static void my_outline(void* self, void* bs, const void* pos, float t, bool b) {
    if (!g_on[B_OUTLINE]) return;
    orig_outline(self, bs, pos, t, b);
}

// ============================ entry ============================
typedef void (*MSHookFunction_t)(void* symbol, void* replace, void** result);
static MSHookFunction_t g_hook = nullptr;

static bool hookSym(void* game, const char* name, void* repl, void** orig, bool required) {
    void* target = dlsym(game, name);
    if (!target) { LOG("%s symbol not found: %s", required ? "REQUIRED" : "optional", name); return !required; }
    g_hook(target, repl, orig);
    return true;
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    void* game = dlopen("libminecraftpe.so", RTLD_NOW);
    g_gameLib = game;
    if (!game) { LOG("libminecraftpe.so not loaded"); return JNI_VERSION_1_6; }
    if (!loadSymbols(game)) { LOG("symbol resolve failed"); return JNI_VERSION_1_6; }

    void* sub = dlopen("libsubstrate.so", RTLD_NOW);
    g_hook = sub ? (MSHookFunction_t)dlsym(sub, "MSHookFunction") : nullptr;
    if (!g_hook) { LOG("libsubstrate.so / MSHookFunction not found"); return JNI_VERSION_1_6; }

    for (int s = 0; s < 16; s++) { g_holdBtn[s] = -1; g_dpadCell[s] = -1; }
    resetButtons();
    cfgInitPath();
    srvInit();                                                    // own server entry: defaults / last address from the web
    cfgLoad();
    avLoad();
    if (g_cfgVer < 3) g_glassOn = true;                            // the glass base had been switched off by an older build
    if (g_cfgVer < 2) {                                            // once: the control buttons go to the Horizon default places and sizes
        static const int GFXB[6] = {B_ATTACK, B_PLACE, B_JUMP, B_SNEAK, B_AUTOSPR, B_JOY};
        for (int k = 0; k < 6; k++) { g_btnX[GFXB[k]] = -1; g_btnY[GFXB[k]] = -1; g_btnW[GFXB[k]] = 0; g_btnH[GFXB[k]] = 0; }
        g_cfgDirty = true;
    }
    if (g_guardPath[0]) {                                  // an earlier start died while enabling the game's commands
        FILE* gf = fopen(g_guardPath, "r");
        if (gf) { fclose(gf); g_nativeCmdDisabled = true; LOG("game commands disabled (crash guard)"); }
    }

    if (g_nameGuardPath[0]) {                              // an earlier start died while looking up an item name
        FILE* ng = fopen(g_nameGuardPath, "r");
        if (ng) { fclose(ng); g_nameDisabled = true; LOG("item names disabled (crash guard)"); }
    }

    {   // fast GL layer: only libGLESv2 (no hook at all, it is drawn from our own HUD hook)
        void* gles = dlopen("libGLESv2.so", RTLD_NOW);
        void* eglLib = dlopen("libEGL.so", RTLD_NOW);
        if (eglLib) p_eglGetCurrentContext = (void* (*)())dlsym(eglLib, "eglGetCurrentContext");
        if (g_glGuardPath[0]) { FILE* gg = fopen(g_glGuardPath, "r"); if (gg) { fclose(gg); g_glDisabled = true; LOG("GL layer disabled (crash guard)"); } }
        if (gles && !g_glDisabled) {
#define GLSYM(n) p_##n = (decltype(p_##n))dlsym(gles, #n)
            GLSYM(glGetIntegerv); GLSYM(glIsEnabled); GLSYM(glEnable); GLSYM(glDisable); GLSYM(glBlendFuncSeparate);
            GLSYM(glActiveTexture); GLSYM(glBindTexture); GLSYM(glGenTextures); GLSYM(glTexImage2D); GLSYM(glTexParameteri);
            GLSYM(glCreateShader); GLSYM(glShaderSource); GLSYM(glCompileShader); GLSYM(glGetShaderiv); GLSYM(glCreateProgram);
            GLSYM(glAttachShader); GLSYM(glBindAttribLocation); GLSYM(glLinkProgram); GLSYM(glGetProgramiv); GLSYM(glUseProgram);
            GLSYM(glGetUniformLocation); GLSYM(glUniform1i); GLSYM(glUniform2f); GLSYM(glEnableVertexAttribArray);
            GLSYM(glDisableVertexAttribArray); GLSYM(glVertexAttribPointer); GLSYM(glGetVertexAttribiv);
            GLSYM(glGetVertexAttribPointerv); GLSYM(glDrawArrays); GLSYM(glBindBuffer); GLSYM(glViewport); GLSYM(glDeleteShader);
            GLSYM(glGetError);
#undef GLSYM
            if (!glFnsOk()) { g_glDisabled = true; LOG("GL layer: functions missing"); }
        }
    }

    lobbyAfterGl();                                                   // the lobby needs the GL layer for the smooth profile picture

    void* andLib = dlopen("libandroid.so", RTLD_NOW);                  // Max FPS
    if (andLib) {
        f_setFrameRate = (int (*)(void*, float, signed char))dlsym(andLib, "ANativeWindow_setFrameRate");
        f_setFrameRateCS = (int (*)(void*, float, signed char, signed char))dlsym(andLib, "ANativeWindow_setFrameRateWithChangeStrategy");
        bool skip = false;
        if (g_fpsGuardPath[0]) { FILE* fg = fopen(g_fpsGuardPath, "r"); if (fg) { fclose(fg); skip = true; LOG("max fps disabled (crash guard)"); } }
        if (!skip && (f_setFrameRate || f_setFrameRateCS)) {
            if (g_fpsGuardPath[0]) { FILE* fg = fopen(g_fpsGuardPath, "w"); if (fg) fclose(fg); }
            hookSym(andLib, "ANativeWindow_setBuffersGeometry", (void*)my_setBufGeom, (void**)&orig_setBufGeom, false);
        }
    }

    bool ok = true;
    ok &= hookSym(game, "_ZN15MinecraftClient6updateEv", (void*)my_update, (void**)&orig_update, true);
    ok &= hookSym(game, "_ZN14HotBarRenderer6renderER15MinecraftClientRSt10shared_ptrI9UIControlEiR13RectangleArea",
                  (void*)my_hotbar, (void**)&orig_hotbar, true);
    ok &= hookSym(game, "_ZN10Multitouch4feedEccssi", (void*)my_feed, (void**)&orig_feed, true);
    hookSym(game, "Java_com_mojang_minecraftpe_MainActivity_nativeRegisterThis", (void*)my_regThis, (void**)&orig_regThis, false);
    hookSym(game, "Java_com_mojang_minecraftpe_MainActivity_nativeOnPickImageSuccess", (void*)my_pickOk, (void**)&orig_pickOk, false);
    hookSym(game, "Java_com_mojang_minecraftpe_MainActivity_nativeOnPickImageCanceled", (void*)my_pickCancel, (void**)&orig_pickCancel, false);
    hookSym(game, "_ZN13OptionsScreen6renderEiif", (void*)my_optRender, (void**)&orig_optRender, false);
    lobbyInit(game);                                              // custom main-menu lobby (own crash guard)
    hookSym(game, "_ZN6Player11dropAllGearEi",      (void*)my_dropGear,   (void**)&orig_dropGear,   false);
    hookSym(game, "_ZN9Inventory7dropAllEb",        (void*)my_invDropAll, (void**)&orig_invDropAll, false);
    hookSym(game, "_ZN13SoulSandBlock12entityInsideER11BlockSourceRK8BlockPosR6Entity", (void*)my_soul, (void**)&orig_soul, false);
    hookSym(game, "_ZN15MinecraftClient17handleBuildActionER20BuildActionIntention", (void*)my_buildAction, (void**)&orig_buildAction, false);
    hookSym(game, "_ZN15MinecraftClient30handleBuildOrAttackButtonPressEv", (void*)my_buildAtk, (void**)&orig_buildAtk, false);
    hookSym(game, "_ZN15MinecraftClient32handleDestoryOrAttackButtonPressEv", (void*)my_destroyAtk, (void**)&orig_destroyAtk, false);
    hookSym(game, "_ZN16MoveInputHandler4tickER11LocalPlayer", (void*)my_miTick, (void**)&orig_miTick, false);
    hookSym(game, "_ZNK23TouchGlyphButtonControl6renderER18InputRenderContext", (void*)my_glyphRender, (void**)&orig_glyphRender, false);
    hookSym(game, "_ZN23TouchGlyphButtonControl4tickER15InputEventQueueR17TouchPointResultsi", (void*)my_glyphTick, (void**)&orig_glyphTick, false);
    hookSym(game, "_ZN13LevelRenderer12renderCloudsEf", (void*)my_clouds, (void**)&orig_clouds, false);
    hookSym(game, "_ZN13LevelRenderer12_renderStarsEf", (void*)my_stars,  (void**)&orig_stars,  false);
    hookSym(game, "_ZNK7Weather12getRainLevelEf",       (void*)my_getRain,   (void**)&orig_getRain,   false);
    hookSym(game, "_ZNK7Weather9isRainingEv",           (void*)my_isRaining, (void**)&orig_isRaining, false);
    hookSym(game, "_ZN19ServerCommandParser14executeCommandERKSsSs", (void*)my_exec, (void**)&orig_exec, false);
    hookSym(game, "_ZNK6Entity23getInterpolatedRotationEf", (void*)my_irot, (void**)&orig_irot, false);
    hookSym(game, "_ZN6Entity14canShowNameTagEv", (void*)my_canTag, (void**)&orig_canTag, false);
    if (er_renderText && disp_getRenderer) {
        hookSym(game, "_ZN13LevelRenderer14renderNameTagsEf", (void*)my_renderNameTags, (void**)&orig_renderNameTags, false);
    }
    hookSym(game, "_ZN13LevelRenderer7bobHurtER6Matrixf", (void*)my_bobHurt, (void**)&orig_bobHurt, false);
    hookSym(game, "_ZN18ExternalServerFileC2ERKSs", (void*)my_extCtor, (void**)&orig_extCtor, false);      // server list: where the file is
    hookSym(game, "_ZN18ExternalServerFile4loadEv",  (void*)my_extLoad, (void**)&orig_extLoad, false);      // server list: add / update our entry
    hookSym(game, "_ZN18ExternalServerFile12removeServerEi", (void*)my_extRemove, (void**)&orig_extRemove, false);   // server list: our entry cannot be deleted
    hookSym(game, "_ZN13LevelRenderer8tickRainEv",      (void*)my_tickRain,  (void**)&orig_tickRain,  false);
    hookSym(game, "_ZN13LevelRenderer15renderHitSelectER11BlockSourceRK8BlockPosfb",
            (void*)my_outline, (void**)&orig_outline, false);

    // freecam: needs the camera function ranges plus both hooks
    g_rngMove = (uintptr_t)dlsym(game, "_ZN13LevelRenderer18moveCameraToPlayerER6Matrixf") & ~(uintptr_t)1;
    g_rngComp = (uintptr_t)dlsym(game, "_ZN13LevelRenderer16computeCameraPosEf") & ~(uintptr_t)1;
    g_rngFrom = (uintptr_t)dlsym(game, "_ZNK13LevelRenderer22getCameraPosFromEntityEfRK6Entity") & ~(uintptr_t)1;
    g_rngPrep = (uintptr_t)dlsym(game, "_ZN22EntityRenderDispatcher7prepareEP5LevelP4FontP6EntityS5_P7Optionsf") & ~(uintptr_t)1;
    g_rngLevel = (uintptr_t)dlsym(game, "_ZN13LevelRenderer11renderLevelER6EntityR13FrustumCullerS3_ff") & ~(uintptr_t)1;
    bool fc = g_rngMove && g_rngComp && g_rngFrom;
    fc &= hookSym(game, "_ZNK6Entity23getInterpolatedPositionEf", (void*)my_interp, (void**)&orig_interp, true);
    fc &= hookSym(game, "_ZN11LocalPlayer4moveERK4Vec3", (void*)my_lpmove, (void**)&orig_lpmove, true);
    g_freecamReady = fc && orig_interp && orig_lpmove;
    LOG("hooks %s, freecam %s", ok ? "installed" : "FAILED (required hook missing)",
        g_freecamReady ? "ready" : "unavailable");
    return JNI_VERSION_1_6;
}
