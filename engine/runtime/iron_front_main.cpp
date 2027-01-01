#include <SDL.h>
#include <SDL_version.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "engine/configuration/config.hpp"
#include "engine/core/engine_context.hpp"
#include "engine/core/error.hpp"
#include "engine/core/lifecycle.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/geo/geo_binary.hpp"
#include "engine/geo/geo_economy_bridge.hpp"
#include "engine/geo/geo_projector.hpp"
#include "engine/geo/geo_scale.hpp"
#include "engine/geo/geo_types.hpp"
#include "engine/geo/scenario_save.hpp"
#include "engine/graphics/camera2d.hpp"
#include "engine/graphics/pixel_renderer.hpp"
#include "engine/graphics/test_sprites.hpp"
#include "engine/graphics/types.hpp"
#include "engine/localization/localization.hpp"
#include "engine/logging/logger.hpp"
#include "engine/military/generals_data.hpp"
#include "engine/military/military_renderer.hpp"
#include "engine/military/military_system.hpp"
#include "engine/ai/ai_manager.hpp"
#include "engine/politics/historical_politics_system.hpp"
#include "engine/politics/scenario_1920.hpp"
#include "engine/politics/scenario_setup_1908.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/newspaper/newspaper_system.hpp"
#include "engine/platform/bitmap_font.hpp"
#include "engine/platform/platform.hpp"
#include "engine/platform/platform_info.hpp"
#include "engine/province/iso_city_renderer.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/runtime/app_loop.hpp"
#include "engine/runtime/army_ui.hpp"
#include "engine/runtime/coalitions_ui.hpp"
#include "engine/runtime/combat_ui.hpp"
#include "engine/runtime/diplomacy_ui.hpp"
#include "engine/runtime/economy_ui.hpp"
#include "engine/runtime/flags_1908.hpp"
#include "engine/runtime/flags_1920.hpp"
#include "engine/runtime/generals_ui.hpp"
#include "engine/runtime/help_ui.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/runtime/lasso_selection.hpp"
#include "engine/runtime/lod_renderer.hpp"
#include "engine/runtime/micro_badge_atlas.hpp"
#include "engine/runtime/feedback_system.hpp"
#include "engine/runtime/intel_ui.hpp"
#include "engine/runtime/quick_build_ui.hpp"
#include "engine/runtime/tooltip_system.hpp"
#include "engine/runtime/market_ui.hpp"
#include "engine/runtime/newspaper_ui.hpp"
#include "engine/runtime/province_ui.hpp"
#include "engine/simulation/simulation_manager.hpp"
#include "engine/world/rng_noise.hpp"
#include "engine/world/world_generator.hpp"
#include "engine/world/world_types.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace {

// Resolución lógica 960x540 (0.5x exacto de 1920x1080): mantiene el estilo pixel art minimalista
// con HUD compacto (90.7% de altura para el mapa) y texto 5x7 nítido en pantalla completa.
constexpr int kLogicalWidth = 960;
constexpr int kLogicalHeight = 540;
constexpr int kTopBarHeight = 34;
constexpr int kBottomBarHeight = 16;
constexpr int kMapViewHeight = kLogicalHeight - kTopBarHeight - kBottomBarHeight; // 490 px
constexpr int kModalYShift = 12; // Alinea modales heredados (y=22..512) bajo la barra superior de 34 px (y=34..524).
constexpr int kCtxBarH = 54;
constexpr int kCtxBarY = kLogicalHeight - kCtxBarH; // 486..540

constexpr int kMapWidth = 960;
constexpr int kMapHeight = 490;
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 540;
constexpr float kPanSpeedPxPerSec = 260.0f;

constexpr std::uint64_t kCuratedSeeds[] = {8443ULL, 1001ULL, 5507ULL, 9103ULL, 7789ULL};
constexpr int kCuratedSeedCount = static_cast<int>(sizeof(kCuratedSeeds) / sizeof(kCuratedSeeds[0]));

// Conserva todo el código de generación procedural y escenarios previos para reactivación futura,
// pero los oculta de la interfaz y del flujo normal de partida (escenario único 1914 iniciado en 1908).
constexpr bool kEnableLegacyModesAndScenarios = false;
constexpr const char* kQuickSavePath = "iron_front_save.ifsav";

struct HudButton {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    const char* label = "";
};

// La barra superior heredada (22 px) fue sustituida por la barra permanente de 34 px (kTopBtn*, kTopResStartX).

// Panel selector de Escenarios / Modos (modal centrado dentro de 1280x720).
constexpr int kScenW = 460;
constexpr int kScenH = 276;
constexpr int kScenX = (kLogicalWidth - kScenW) / 2;
constexpr int kScenY = (kLogicalHeight - kScenH) / 2;

constexpr HudButton kScenBtnClose     {kScenX + kScenW - 44, kScenY + 4, 38, 12, "CERR"};
constexpr HudButton kScenBtnModeProc  {kScenX + 10,  kScenY + 24, 214, 18, "MODO PROCEDURAL (FICTICIO)"};
constexpr HudButton kScenBtnModeReal  {kScenX + 236, kScenY + 24, 214, 18, "MODO MUNDO REAL (DATOS)"};

// Controles dentro de Modal -> Modo Mundo Real
constexpr HudButton kScenBtnSearchBox {kScenX + 86,  kScenY + 50, 170, 14, ""};
constexpr HudButton kScenBtnSearchClr {kScenX + 260, kScenY + 50, 56,  14, "LIMPIAR"};
constexpr HudButton kScenBtnCountryDE {kScenX + 10,  kScenY + 69, 440, 22, ""};

constexpr HudButton kScenBtnYear2026  {kScenX + 10,  kScenY + 114, 104, 16, "2026 ACTUAL"};
constexpr HudButton kScenBtnYear1989  {kScenX + 122, kScenY + 114, 104, 16, "1989 RFA/RDA"};
constexpr HudButton kScenBtnYear1936  {kScenX + 234, kScenY + 114, 104, 16, "1936 REICH"};
constexpr HudButton kScenBtnYear1914  {kScenX + 346, kScenY + 114, 104, 16, "1914 IMPERIO"};

constexpr HudButton kScenBtnLvl0      {kScenX + 10,  kScenY + 168, 92,  16, "PAÍS"};
constexpr HudButton kScenBtnLvl1      {kScenX + 108, kScenY + 168, 114, 16, "16 ESTADOS"};
constexpr HudButton kScenBtnLvl2      {kScenX + 228, kScenY + 168, 114, 16, "401 DISTRITOS"};
constexpr HudButton kScenBtnLvl3      {kScenX + 348, kScenY + 168, 102, 16, "APROX. *"};

constexpr HudButton kScenBtnGeomToggle{kScenX + 10,  kScenY + 214, 214, 16, "GEOM: SIMPLIFICADA"};
constexpr HudButton kScenBtnOpenSrc   {kScenX + 236, kScenY + 214, 214, 16, "VER FUENTES Y LICENCIAS"};
constexpr HudButton kScenBtnApply     {kScenX + 140, kScenY + 244, 180, 20, "APLICAR ESCENARIO"};

// Controles dentro de Modal -> Modo Procedural
constexpr HudButton kScenBtnSeedPrev  {kScenX + 10,  kScenY + 84,  88,  18, "< SEMILLA"};
constexpr HudButton kScenBtnSeedNext  {kScenX + 104, kScenY + 84,  88,  18, "SEMILLA >"};
constexpr HudButton kScenBtnSeedRand  {kScenX + 198, kScenY + 84,  112, 18, "SEMILLA AL AZAR"};

// Panel técnico de Simulación (lado izquierdo, alternable con SIM / tecla T).
constexpr int kSimPanelX = 8;
constexpr int kSimPanelY = 28;
constexpr int kSimPanelW = 224;
constexpr int kSimPanelH = 128;

constexpr HudButton kSimBtnPlay   {kSimPanelX +   6, kSimPanelY + 34, 38, 14, "INIC"};
constexpr HudButton kSimBtnPause  {kSimPanelX +   6, kSimPanelY + 34, 38, 14, "PAUS"};
constexpr HudButton kSimBtnSpeed  {kSimPanelX +  47, kSimPanelY + 34, 40, 14, "1H/S"};
constexpr HudButton kSimBtnStepH  {kSimPanelX +  90, kSimPanelY + 34, 28, 14, "+1H"};
constexpr HudButton kSimBtnStepD  {kSimPanelX + 121, kSimPanelY + 34, 28, 14, "+1D"};
constexpr HudButton kSimBtnAddEv  {kSimPanelX + 152, kSimPanelY + 34, 28, 14, "+EV"};
constexpr HudButton kSimBtnReset  {kSimPanelX + 183, kSimPanelY + 34, 35, 14, "RST"};

// Panel Inspector Regional / Recursos / Fuentes (lado izquierdo, ampliado para mostrar recursos dobles).
constexpr int kInfoPanelX = 8;
constexpr int kInfoPanelY = 28;
constexpr int kInfoPanelW = 290;
constexpr int kInfoPanelH = 294;

constexpr HudButton kInfoBtnTabReg {kInfoPanelX +   6, kInfoPanelY + 18, 60, 14, "REGIÓN"};
constexpr HudButton kInfoBtnTabRes {kInfoPanelX +  70, kInfoPanelY + 18, 68, 14, "RECURSOS"};
constexpr HudButton kInfoBtnTabSrc {kInfoPanelX + 142, kInfoPanelY + 18, 64, 14, "FUENTES"};
constexpr HudButton kInfoBtnPrevPg {kInfoPanelX + 214, kInfoPanelY + 18, 22, 14, "<"};
constexpr HudButton kInfoBtnNextPg {kInfoPanelX + 240, kInfoPanelY + 18, 22, 14, ">"};

// Panel Militar temporal (lado izquierdo, alternable con MIL / tecla B).
constexpr int kMilPanelX = 8;
constexpr int kMilPanelY = 28;
constexpr int kMilPanelW = 276;
constexpr int kMilPanelH = 308;

constexpr HudButton kMilBtnTabArmy {kMilPanelX +   6, kMilPanelY + 18, 34, 14, "EJÉR"};
constexpr HudButton kMilBtnTabRec  {kMilPanelX +  42, kMilPanelY + 18, 34, 14, "RECL"};
constexpr HudButton kMilBtnTabAnf  {kMilPanelX +  78, kMilPanelY + 18, 30, 14, "ANF"};
constexpr HudButton kMilBtnTabBat  {kMilPanelX + 110, kMilPanelY + 18, 30, 14, "BAT"};
constexpr HudButton kMilBtnTabTerr {kMilPanelX + 142, kMilPanelY + 18, 34, 14, "TERR"};
constexpr HudButton kMilBtnStep1H  {kMilPanelX + 182, kMilPanelY + 18, 26, 14, "+1H"};
constexpr HudButton kMilBtnStep1D  {kMilPanelX + 210, kMilPanelY + 18, 26, 14, "+1D"};
constexpr HudButton kMilBtnStep5D  {kMilPanelX + 238, kMilPanelY + 18, 32, 14, "+5D"};

// Controles tab EJÉR
constexpr HudButton kMilBtnPrevArmy {kMilPanelX +   6, kMilPanelY + 37, 16, 14, "<"};
constexpr HudButton kMilBtnNextArmy {kMilPanelX + 254, kMilPanelY + 37, 16, 14, ">"};
constexpr HudButton kMilBtnMoveMode {kMilPanelX +   6, kMilPanelY + 190, 62, 15, "ORD.MOV"};
constexpr HudButton kMilBtnAtkMode  {kMilPanelX +  72, kMilPanelY + 190, 62, 15, "ATQ.DIS"};
constexpr HudButton kMilBtnCancel   {kMilPanelX + 138, kMilPanelY + 190, 64, 15, "CANC.MOV"};
constexpr HudButton kMilBtnRetreat  {kMilPanelX + 206, kMilPanelY + 190, 64, 15, "RETIRADA"};
constexpr HudButton kMilBtnSplit      {kMilPanelX +   6, kMilPanelY + 210, 62, 15, "DIVID.1"};
constexpr HudButton kMilBtnMerge      {kMilPanelX +  72, kMilPanelY + 210, 64, 15, "FUSION."};
constexpr HudButton kMilBtnForceMarch {kMilPanelX + 140, kMilPanelY + 210, 62, 15, "M.FORZ"};
constexpr HudButton kMilBtnDestroy    {kMilPanelX + 206, kMilPanelY + 210, 64, 15, "DISOLV."};
constexpr HudButton kMilBtnPosture    {kMilPanelX +   6, kMilPanelY + 230, 62, 15, "POSTURA"};
constexpr HudButton kMilBtnGarrison   {kMilPanelX +  72, kMilPanelY + 230, 64, 15, "GUARN."};
constexpr HudButton kMilBtnAtkMove    {kMilPanelX + 140, kMilPanelY + 230, 62, 15, "MOV+ATQ"};
constexpr HudButton kMilBtnWaypoint   {kMilPanelX + 206, kMilPanelY + 230, 64, 15, "WAYPT"};
constexpr HudButton kMilBtnAirPatrol  {kMilPanelX +   6, kMilPanelY + 249, 62, 15, "PATR."};
constexpr HudButton kMilBtnAirInterc  {kMilPanelX +  72, kMilPanelY + 249, 64, 15, "INTERC."};
constexpr HudButton kMilBtnCancelAll  {kMilPanelX + 140, kMilPanelY + 249, 62, 15, "CANC.TD"};
constexpr HudButton kMilBtnClrWp      {kMilPanelX + 206, kMilPanelY + 249, 64, 15, "LIMP.WP"};

// Controles tab RECL
constexpr HudButton kMilBtnUnitPrev {kMilPanelX +   6, kMilPanelY + 38, 18, 14, "<"};
constexpr HudButton kMilBtnUnitNext {kMilPanelX + 252, kMilPanelY + 38, 18, 14, ">"};
constexpr HudButton kMilBtnQty1     {kMilPanelX +   6, kMilPanelY + 192, 46, 16, "CANT:1"};
constexpr HudButton kMilBtnQty5     {kMilPanelX +  56, kMilPanelY + 192, 46, 16, "CANT:5"};
constexpr HudButton kMilBtnRecruit  {kMilPanelX + 110, kMilPanelY + 192, 160, 16, "RECLUTAR EN PROV. SEL"};

// Controles tab ANF (transporte y desembarco anfibio)
constexpr HudButton kMilBtnEmbAll   {kMilPanelX +   6, kMilPanelY + 190, 62, 15, "EMB.TOD"};
constexpr HudButton kMilBtnEmbOne   {kMilPanelX +  72, kMilPanelY + 190, 58, 15, "EMB.1"};
constexpr HudButton kMilBtnDisAll   {kMilPanelX + 134, kMilPanelY + 190, 64, 15, "DES.TOD"};
constexpr HudButton kMilBtnDisOne   {kMilPanelX + 202, kMilPanelY + 190, 68, 15, "DES.1"};
constexpr HudButton kMilBtnAnfMove  {kMilPanelX +   6, kMilPanelY + 210, 62, 15, "ORD.NAV"};
constexpr HudButton kMilBtnAnfCanc  {kMilPanelX +  72, kMilPanelY + 210, 64, 15, "CANC.ANF"};
constexpr HudButton kMilBtnAnfFleet {kMilPanelX + 140, kMilPanelY + 210, 64, 15, "SIG.FLOT"};
constexpr HudButton kMilBtnNavGraph {kMilPanelX + 208, kMilPanelY + 210, 62, 15, "G.MAR"};

// Controles tab BAT / TERR paginación e infraestructura anti pay-to-win
constexpr HudButton kMilBtnLogPrev     {kMilPanelX + 220, kMilPanelY + 37, 22, 14, "<"};
constexpr HudButton kMilBtnLogNext     {kMilPanelX + 246, kMilPanelY + 37, 22, 14, ">"};
constexpr HudButton kMilBtnBuildRail   {kMilPanelX +   6, kMilPanelY + 212, 128, 15, "CONST.FERRO"};
constexpr HudButton kMilBtnBuildHarbor {kMilPanelX + 142, kMilPanelY + 212, 128, 15, "CONST.PUERTO"};

// Panel económico y de recursos (anclado al borde derecho en 960x540, alternable con ECO / tecla C).
constexpr int kEconPanelW = 296;
constexpr int kEconPanelH = 258;
constexpr int kEconPanelX = kLogicalWidth - kEconPanelW - 8;
constexpr int kEconPanelY = 28;

constexpr HudButton kEconBtnPrevNat  {kEconPanelX +   6, kEconPanelY + 19, 16, 14, "<"};
constexpr HudButton kEconBtnNextNat  {kEconPanelX + 116, kEconPanelY + 19, 16, 14, ">"};
constexpr HudButton kEconBtnTabRes   {kEconPanelX + 138, kEconPanelY + 19, 28, 14, "REC"};
constexpr HudButton kEconBtnTabPol   {kEconPanelX + 168, kEconPanelY + 19, 28, 14, "POL"};
constexpr HudButton kEconBtnTabHist  {kEconPanelX + 198, kEconPanelY + 19, 28, 14, "HIS"};
constexpr HudButton kEconBtnTabDiag  {kEconPanelX + 228, kEconPanelY + 19, 28, 14, "DIA"};
constexpr HudButton kEconBtnTabScale {kEconPanelX + 258, kEconPanelY + 19, 30, 14, "ESC"};

constexpr HudButton kEconBtnPlay     {kEconPanelX +   6, kEconPanelY + 37, 46, 14, "INIC"};
constexpr HudButton kEconBtnPause    {kEconPanelX +   6, kEconPanelY + 37, 46, 14, "PAUS"};
constexpr HudButton kEconBtnSpeed    {kEconPanelX +  55, kEconPanelY + 37, 48, 14, "1D/S"};
constexpr HudButton kEconBtnStep1D   {kEconPanelX + 106, kEconPanelY + 37, 40, 14, "+1D"};
constexpr HudButton kEconBtnStep5D   {kEconPanelX + 149, kEconPanelY + 37, 40, 14, "+5D"};
constexpr HudButton kEconBtnStep30D  {kEconPanelX + 192, kEconPanelY + 37, 46, 14, "+30D"};
constexpr HudButton kEconBtnReset    {kEconPanelX + 242, kEconPanelY + 37, 46, 14, "REIN"};

// Sliders reales de política económica dentro de Tab POL
constexpr HudButton kPolFoodMinus    {kEconPanelX + 236, kEconPanelY +  69, 22, 13, "-"};
constexpr HudButton kPolFoodPlus     {kEconPanelX + 264, kEconPanelY +  69, 22, 13, "+"};
constexpr HudButton kPolCoalMinus    {kEconPanelX + 236, kEconPanelY +  84, 22, 13, "-"};
constexpr HudButton kPolCoalPlus     {kEconPanelX + 264, kEconPanelY +  84, 22, 13, "+"};
constexpr HudButton kPolOilMinus     {kEconPanelX + 236, kEconPanelY +  99, 22, 13, "-"};
constexpr HudButton kPolOilPlus      {kEconPanelX + 264, kEconPanelY +  99, 22, 13, "+"};
constexpr HudButton kPolTaxMinus     {kEconPanelX + 236, kEconPanelY + 114, 22, 13, "-"};
constexpr HudButton kPolTaxPlus      {kEconPanelX + 264, kEconPanelY + 114, 22, 13, "+"};
constexpr HudButton kPolRatMinus     {kEconPanelX + 236, kEconPanelY + 129, 22, 13, "-"};
constexpr HudButton kPolRatPlus      {kEconPanelX + 264, kEconPanelY + 129, 22, 13, "+"};

// Botones de ajuste de escala económica dentro de Tab ESC
constexpr HudButton kScaleOutMinus  {kEconPanelX + 204, kEconPanelY +  72, 22, 13, "-"};
constexpr HudButton kScaleOutPlus   {kEconPanelX + 260, kEconPanelY +  72, 22, 13, "+"};
constexpr HudButton kScalePopMinus  {kEconPanelX + 204, kEconPanelY +  90, 22, 13, "-"};
constexpr HudButton kScalePopPlus   {kEconPanelX + 260, kEconPanelY +  90, 22, 13, "+"};
constexpr HudButton kScaleGdpMinus  {kEconPanelX + 204, kEconPanelY + 108, 22, 13, "-"};
constexpr HudButton kScaleGdpPlus   {kEconPanelX + 260, kEconPanelY + 108, 22, 13, "+"};
constexpr HudButton kScaleMineMinus {kEconPanelX + 204, kEconPanelY + 126, 22, 13, "-"};
constexpr HudButton kScaleMinePlus  {kEconPanelX + 260, kEconPanelY + 126, 22, 13, "+"};
constexpr HudButton kScaleApplyBtn  {kEconPanelX +  14, kEconPanelY + 150, 268, 16, "REAPLICAR CONVERSIÓN ECONÓMICA"};

struct SpeedPreset {
    double world_seconds_per_real_second;
    const char* label;
};

constexpr SpeedPreset kSpeedPresets[] = {
    {60.0,    "1M/S"},
    {600.0,   "10M/S"},
    {3600.0,  "1H/S"},
    {21600.0, "6H/S"},
    {86400.0, "1D/S"},
};
constexpr int kSpeedPresetCount = static_cast<int>(sizeof(kSpeedPresets) / sizeof(kSpeedPresets[0]));

enum class EconTab : int {
    Resources = 0,
    Policy = 1,
    History = 2,
    Diagnostics = 3,
    ConversionScale = 4
};

enum class InfoTab : int {
    Region = 0,
    Resources = 1,
    Sources = 2
};

enum class MilTab : int {
    Armies = 0,
    Recruit = 1,
    Amphibious = 2,
    Battles = 3,
    Terrain = 4
};

enum class MilTargetMode : int {
    None = 0,
    Move = 1,
    RangedAttack = 2,
    AttackMove = 3,
    AddWaypoint = 4,
    AirPatrol = 5,
    AirIntercept = 6,
    Disembark = 7,
    DeployGeneral = 8
};

enum class AITab : int {
    Summary = 0,
    Decisions = 1,
    Diplomacy = 2,
    Intel = 3,
    Doctrine = 4
};

// Panel de IA, Diplomacia, Inteligencia y Doctrina (lado izquierdo en 960x540, alternable con IA / tecla Y).
constexpr int kAIPanelX = 8;
constexpr int kAIPanelY = 28;
constexpr int kAIPanelW = 336;
constexpr int kAIPanelH = 300;

constexpr HudButton kAIBtnTabRes  {kAIPanelX +   6, kAIPanelY + 18, 30, 14, "RES"};
constexpr HudButton kAIBtnTabDec  {kAIPanelX +  38, kAIPanelY + 18, 30, 14, "DEC"};
constexpr HudButton kAIBtnTabDip  {kAIPanelX +  70, kAIPanelY + 18, 30, 14, "DIP"};
constexpr HudButton kAIBtnTabInt  {kAIPanelX + 102, kAIPanelY + 18, 30, 14, "INT"};
constexpr HudButton kAIBtnTabDoc  {kAIPanelX + 134, kAIPanelY + 18, 30, 14, "DOC"};
constexpr HudButton kAIBtnNatPrev {kAIPanelX + 186, kAIPanelY + 18, 16, 14, "<"};
constexpr HudButton kAIBtnNatNext {kAIPanelX + 204, kAIPanelY + 18, 16, 14, ">"};
constexpr HudButton kAIBtnStepD   {kAIPanelX + 224, kAIPanelY + 18, 28, 14, "+1D"};
constexpr HudButton kAIBtnAutoAll {kAIPanelX + 256, kAIPanelY + 18, 36, 14, "AUTO"};
constexpr HudButton kAIBtnClose   {kAIPanelX + 296, kAIPanelY + 18, 32, 14, "CER"};

// Subpestañas y controles de Diplomacia (sin aceptación automática de propuestas desconocidas)
constexpr HudButton kAIBtnDipSubRel  {kAIPanelX +   6, kAIPanelY + 36, 40, 13, "REL."};
constexpr HudButton kAIBtnDipSubProp {kAIPanelX +  49, kAIPanelY + 36, 46, 13, "PROP."};
constexpr HudButton kAIBtnDipSubOff  {kAIPanelX +  98, kAIPanelY + 36, 50, 13, "OFERTA"};
constexpr HudButton kAIBtnDipSubHist {kAIPanelX + 151, kAIPanelY + 36, 44, 13, "HIST."};
constexpr HudButton kAIBtnDipTgtPrev {kAIPanelX + 286, kAIPanelY + 36, 18, 13, "<"};
constexpr HudButton kAIBtnDipTgtNext {kAIPanelX + 308, kAIPanelY + 36, 18, 13, ">"};

constexpr HudButton kAIBtnDipRop   {kAIPanelX +   6, kAIPanelY + 240, 56, 14, "+PASO"};
constexpr HudButton kAIBtnDipVis   {kAIPanelX +  66, kAIPanelY + 240, 54, 14, "+VIS."};
constexpr HudButton kAIBtnDipInt   {kAIPanelX + 124, kAIPanelY + 240, 54, 14, "+INT."};
constexpr HudButton kAIBtnDipEmb   {kAIPanelX + 182, kAIPanelY + 240, 62, 14, "EMBARG"};
constexpr HudButton kAIBtnDipBreak {kAIPanelX + 248, kAIPanelY + 240, 78, 14, "ROMPER"};

constexpr HudButton kAIBtnDipWar  {kAIPanelX +   6, kAIPanelY + 258, 58, 14, "GUERRA"};
constexpr HudButton kAIBtnDipPact {kAIPanelX +  68, kAIPanelY + 258, 64, 14, "PACTO"};
constexpr HudButton kAIBtnDipAcc  {kAIPanelX +   6, kAIPanelY + 258, 76, 14, "ACEPT."};
constexpr HudButton kAIBtnDipRej  {kAIPanelX +  86, kAIPanelY + 258, 76, 14, "RECH."};

constexpr HudButton kAIBtnOffMonM {kAIPanelX +   6, kAIPanelY + 240, 48, 14, "DIN-"};
constexpr HudButton kAIBtnOffMonP {kAIPanelX +  57, kAIPanelY + 240, 48, 14, "DIN+"};
constexpr HudButton kAIBtnOffFodM {kAIPanelX + 108, kAIPanelY + 240, 48, 14, "ALI-"};
constexpr HudButton kAIBtnOffFodP {kAIPanelX + 159, kAIPanelY + 240, 48, 14, "ALI+"};
constexpr HudButton kAIBtnOffProv {kAIPanelX + 210, kAIPanelY + 240, 56, 14, "PROV."};
constexpr HudButton kAIBtnOffDur  {kAIPanelX + 269, kAIPanelY + 240, 57, 14, "PLAZO"};
constexpr HudButton kAIBtnOffRop  {kAIPanelX +   6, kAIPanelY + 258, 54, 14, "C.PASO"};
constexpr HudButton kAIBtnOffVis  {kAIPanelX +  63, kAIPanelY + 258, 50, 14, "C.VIS"};
constexpr HudButton kAIBtnOffInt  {kAIPanelX + 116, kAIPanelY + 258, 50, 14, "C.INT"};
constexpr HudButton kAIBtnOffSend {kAIPanelX + 172, kAIPanelY + 258, 154, 14, "ENVIAR OFERTA"};

constexpr HudButton kAIBtnIntRec  {kAIPanelX +   6, kAIPanelY + 258, 62, 14, "RECON."};
constexpr HudButton kAIBtnIntEco  {kAIPanelX +  72, kAIPanelY + 258, 62, 14, "I.ECON"};
constexpr HudButton kAIBtnIntCnt  {kAIPanelX + 138, kAIPanelY + 258, 70, 14, "CONTRA."};
constexpr HudButton kAIBtnIntSab  {kAIPanelX + 212, kAIPanelY + 258, 62, 14, "SABOT."};
constexpr HudButton kAIBtnPgPrev  {kAIPanelX + 278, kAIPanelY + 258, 22, 14, "<"};
constexpr HudButton kAIBtnPgNext  {kAIPanelX + 304, kAIPanelY + 258, 22, 14, ">"};

// Subpestañas y controles de Red Persistente de Espionaje (Prompt 16)
constexpr HudButton kAIBtnIntSubOps {kAIPanelX +   6, kAIPanelY + 36, 48, 13, "NIEBLA"};
constexpr HudButton kAIBtnIntSubRed {kAIPanelX +  57, kAIPanelY + 36, 56, 13, "AGENTES"};
constexpr HudButton kAIBtnIntSubSab {kAIPanelX + 116, kAIPanelY + 36, 56, 13, "SAB/INF"};
constexpr HudButton kAIBtnIntSubDbg {kAIPanelX + 175, kAIPanelY + 36, 52, 13, "DEP.ES"};
constexpr HudButton kAIBtnAgRecl    {kAIPanelX +   6, kAIPanelY + 240, 56, 14, "RECLUT."};
constexpr HudButton kAIBtnAgAsig    {kAIPanelX +  65, kAIPanelY + 240, 58, 14, "ASIGN."};
constexpr HudButton kAIBtnAgRet     {kAIPanelX + 126, kAIPanelY + 240, 56, 14, "RETIR."};
constexpr HudButton kAIBtnAgTras    {kAIPanelX + 185, kAIPanelY + 240, 62, 14, "TRASL."};
constexpr HudButton kAIBtnAgRec     {kAIPanelX + 250, kAIPanelY + 240, 76, 14, "RECUP."};
constexpr HudButton kAIBtnAgMis     {kAIPanelX +   6, kAIPanelY + 258, 96, 14, "MISIÓN >"};
constexpr HudButton kAIBtnAgKind    {kAIPanelX + 106, kAIPanelY + 258, 86, 14, "OBJETIVO >"};
constexpr HudButton kAIBtnAgSelPrev {kAIPanelX + 196, kAIPanelY + 258, 34, 14, "A<"};
constexpr HudButton kAIBtnAgSelNext {kAIPanelX + 234, kAIPanelY + 258, 34, 14, "A>"};

// Panel interactivo de Política Histórica y Eventos 1908–1914 (tecla O o botón HIS).
constexpr int kHisPanelX = 8;
constexpr int kHisPanelY = 28;
constexpr int kHisPanelW = 376;
constexpr int kHisPanelH = 312;

constexpr HudButton kHisBtnSubEvt   {kHisPanelX +   6, kHisPanelY + 18, 50, 14, "EVENT."};
constexpr HudButton kHisBtnSubStat  {kHisPanelX +  59, kHisPanelY + 18, 50, 14, "ESTAT."};
constexpr HudButton kHisBtnSubLog   {kHisPanelX + 112, kHisPanelY + 18, 46, 14, "CRÓN."};
constexpr HudButton kHisBtnNatPrev  {kHisPanelX + 266, kHisPanelY + 18, 18, 14, "<"};
constexpr HudButton kHisBtnNatNext  {kHisPanelX + 286, kHisPanelY + 18, 18, 14, ">"};
constexpr HudButton kHisBtnClose    {kHisPanelX + 332, kHisPanelY + 18, 38, 14, "CER"};

constexpr HudButton kHisBtnChoice0  {kHisPanelX +   6, kHisPanelY + 236, 118, 16, "OPCIÓN 1"};
constexpr HudButton kHisBtnChoice1  {kHisPanelX + 129, kHisPanelY + 236, 118, 16, "OPCIÓN 2"};
constexpr HudButton kHisBtnChoice2  {kHisPanelX + 252, kHisPanelY + 236, 118, 16, "OPCIÓN 3"};

constexpr HudButton kHisBtnAutonP   {kHisPanelX +   6, kHisPanelY + 256, 66, 15, "+AUTON"};
constexpr HudButton kHisBtnTribM    {kHisPanelX +  76, kHisPanelY + 256, 56, 15, "TRIB-"};
constexpr HudButton kHisBtnTribP    {kHisPanelX + 136, kHisPanelY + 256, 56, 15, "TRIB+"};
constexpr HudButton kHisBtnSuppress {kHisPanelX + 196, kHisPanelY + 256, 68, 15, "REPRIM"};
constexpr HudButton kHisBtnIndep    {kHisPanelX + 268, kHisPanelY + 256, 102, 15, "LIBERAR"};

constexpr HudButton kHisBtnPgPrev   {kHisPanelX + 318, kHisPanelY + 276, 24, 14, "<"};
constexpr HudButton kHisBtnPgNext   {kHisPanelX + 346, kHisPanelY + 276, 24, 14, ">"};

// Panel de Coaliciones, Índice de Poder, Clasificaciones y Victoria (tecla Q o botón VIC).
constexpr int kVicPanelX = 8;
constexpr int kVicPanelY = 28;
constexpr int kVicPanelW = 410;
constexpr int kVicPanelH = 316;

constexpr HudButton kVicBtnSubNat    {kVicPanelX +   6, kVicPanelY + 18, 62, 14, "CLASIF."};
constexpr HudButton kVicBtnSubCol    {kVicPanelX +  71, kVicPanelY + 18, 62, 14, "COALIC."};
constexpr HudButton kVicBtnSubHist   {kVicPanelX + 136, kVicPanelY + 18, 66, 14, "RESUMEN"};
constexpr HudButton kVicBtnTgtPrev   {kVicPanelX + 290, kVicPanelY + 18, 18, 14, "<"};
constexpr HudButton kVicBtnTgtNext   {kVicPanelX + 310, kVicPanelY + 18, 18, 14, ">"};
constexpr HudButton kVicBtnClose     {kVicPanelX + 364, kVicPanelY + 18, 40, 14, "CER"};

constexpr HudButton kVicBtnColCreate {kVicPanelX +   6, kVicPanelY + 244, 64, 14, "CREAR"};
constexpr HudButton kVicBtnColInvite {kVicPanelX +  73, kVicPanelY + 244, 64, 14, "INVIT."};
constexpr HudButton kVicBtnColAccept {kVicPanelX + 140, kVicPanelY + 244, 64, 14, "ACEPT."};
constexpr HudButton kVicBtnColReject {kVicPanelX + 207, kVicPanelY + 244, 58, 14, "RECH."};
constexpr HudButton kVicBtnColLeave  {kVicPanelX + 268, kVicPanelY + 244, 62, 14, "SALIR"};
constexpr HudButton kVicBtnColExpel  {kVicPanelX + 333, kVicPanelY + 244, 71, 14, "EXPUL."};

constexpr HudButton kVicBtnColTarget {kVicPanelX +   6, kVicPanelY + 262, 118, 14, "OBJ.COORD"};
constexpr HudButton kVicBtnColDiss   {kVicPanelX + 128, kVicPanelY + 262, 84, 14, "DISOLVER"};
constexpr HudButton kVicBtnPgPrev    {kVicPanelX + 350, kVicPanelY + 262, 24, 14, "<"};
constexpr HudButton kVicBtnPgNext    {kVicPanelX + 378, kVicPanelY + 262, 24, 14, ">"};

// Pantalla modal de Victoria o Derrota al concluir la campaña.
constexpr int kEndW = 460;
constexpr int kEndH = 276;
constexpr int kEndX = (kLogicalWidth - kEndW) / 2;
constexpr int kEndY = (kLogicalHeight - kEndH) / 2;

constexpr HudButton kEndBtnNewGame  {kEndX +  20, kEndY + 242, 134, 20, "NUEVA CAMPAÑA"};
constexpr HudButton kEndBtnHistory  {kEndX + 166, kEndY + 242, 134, 20, "VER RESUMEN"};
constexpr HudButton kEndBtnContinue {kEndX + 312, kEndY + 242, 128, 20, "CERRAR AVISO"};

// Modal de Victoria en Conflicto y selección de botín naval/aéreo + post-conquista
constexpr int kDefeatModalW = 640;
constexpr int kDefeatModalH = 396;
constexpr int kDefeatModalX = (kLogicalWidth - kDefeatModalW) / 2;
constexpr int kDefeatModalY = (kLogicalHeight - kDefeatModalH) / 2;
constexpr int kDefeatMaxRows = 6;
constexpr int kDefeatRowH = 26;

bool point_in_button(int px, int py, const HudButton& btn) noexcept {
    return px >= btn.x && px < (btn.x + btn.w) && py >= btn.y && py < (btn.y + btn.h);
}

void set_color(SDL_Renderer* renderer, engine::graphics::Color c) noexcept {
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
}

/// Dibuja texto UTF-8 con glifos 5x7 incluyendo acentos, diéresis alemanas y Ñ del español.
void draw_glyph_5x7(
    SDL_Renderer* renderer,
    int cx,
    int cy,
    std::uint32_t cp,
    int scale) noexcept {
    std::uint32_t base_cp = cp;
    int diacritic = 0; // 1=agudo, 2=virgulilla, 3=diéresis
    switch (cp) {
        case 0x00C1U: case 0x00E1U: base_cp = 'A'; diacritic = 1; break;
        case 0x00C9U: case 0x00E9U: base_cp = 'E'; diacritic = 1; break;
        case 0x00CDU: case 0x00EDU: base_cp = 'I'; diacritic = 1; break;
        case 0x00D3U: case 0x00F3U: base_cp = 'O'; diacritic = 1; break;
        case 0x00DAU: case 0x00FAU: base_cp = 'U'; diacritic = 1; break;
        case 0x00D1U: case 0x00F1U: base_cp = 'N'; diacritic = 2; break;
        case 0x00DCU: case 0x00FCU: base_cp = 'U'; diacritic = 3; break;
        case 0x00C4U: case 0x00E4U: base_cp = 'A'; diacritic = 3; break;
        case 0x00D6U: case 0x00F6U: base_cp = 'O'; diacritic = 3; break;
        default: break;
    }
    const std::uint8_t* glyph = engine::platform::get_glyph_5x7_cp(base_cp);
    for (int row = 0; row < engine::platform::kBitmapFontHeight; ++row) {
        const std::uint8_t bits = glyph[row];
        for (int col = 0; col < engine::platform::kBitmapFontWidth; ++col) {
            if ((bits & (1U << (4 - col))) != 0U) {
                const SDL_Rect px{cx + col * scale, cy + row * scale, scale, scale};
                SDL_RenderFillRect(renderer, &px);
            }
        }
    }
    if (diacritic == 1) {
        const SDL_Rect p1{cx + 2 * scale, cy - 2 * scale, scale, scale};
        const SDL_Rect p2{cx + 3 * scale, cy - 3 * scale, scale, scale};
        SDL_RenderFillRect(renderer, &p1);
        SDL_RenderFillRect(renderer, &p2);
    } else if (diacritic == 2) {
        const SDL_Rect p1{cx + 1 * scale, cy - 2 * scale, scale, scale};
        const SDL_Rect p2{cx + 2 * scale, cy - 3 * scale, scale, scale};
        const SDL_Rect p3{cx + 3 * scale, cy - 2 * scale, scale, scale};
        SDL_RenderFillRect(renderer, &p1);
        SDL_RenderFillRect(renderer, &p2);
        SDL_RenderFillRect(renderer, &p3);
    } else if (diacritic == 3) {
        const SDL_Rect p1{cx + 1 * scale, cy - 2 * scale, scale, scale};
        const SDL_Rect p2{cx + 3 * scale, cy - 2 * scale, scale, scale};
        SDL_RenderFillRect(renderer, &p1);
        SDL_RenderFillRect(renderer, &p2);
    }
}

const engine::runtime::MicroBadgeAtlas* g_micro_badge_atlas = nullptr;

void draw_bitmap_text(
    SDL_Renderer* renderer,
    int x,
    int y,
    const char* text,
    engine::graphics::Color color,
    int scale = 1,
    int max_width_px = 0) noexcept {
    if (renderer == nullptr || text == nullptr || scale <= 0) {
        return;
    }
    const bool use_atlas = (g_micro_badge_atlas != nullptr && g_micro_badge_atlas->ready());
    if (use_atlas) {
        g_micro_badge_atlas->prepare_glyph_batch(color);
    }
    set_color(renderer, color);
    int cx = x;
    int cy = y;
    const int glyph_adv = (engine::platform::kBitmapFontWidth + 1) * scale;
    const char* ptr = text;
    while (*ptr != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(ptr);
        if (cp == '\n') {
            cx = x;
            cy += (engine::platform::kBitmapFontHeight + 2) * scale;
            continue;
        }
        if (max_width_px > 0 && (cx - x + engine::platform::kBitmapFontWidth * scale) > max_width_px) {
            break;
        }
        if (!use_atlas || !g_micro_badge_atlas->draw_glyph_prepared(renderer, cx, cy, cp, scale)) {
            draw_glyph_5x7(renderer, cx, cy, cp, scale);
        }
        cx += glyph_adv;
    }
}

void draw_button(
    SDL_Renderer* renderer,
    const HudButton& btn,
    bool active,
    engine::graphics::Color bg_idle,
    engine::graphics::Color bg_active,
    engine::graphics::Color border,
    engine::graphics::Color text_color,
    bool disabled = false) noexcept {
    const SDL_Rect r{btn.x, btn.y, btn.w, btn.h};
    const engine::graphics::Color fg = disabled ? engine::graphics::Color{96, 102, 98, 255} : text_color;
    set_color(renderer, disabled ? engine::graphics::Color{24, 28, 30, 255} : (active ? bg_active : bg_idle));
    SDL_RenderFillRect(renderer, &r);
    set_color(renderer, active ? fg : border);
    SDL_RenderDrawRect(renderer, &r);
    const int text_w = engine::platform::utf8_glyph_count(btn.label) * 6 - 1;
    draw_bitmap_text(
        renderer,
        btn.x + std::max(2, (btn.w - text_w) / 2),
        btn.y + std::max(2, (btn.h - 7) / 2),
        btn.label,
        fg,
        1,
        btn.w - 4);
}

void format_compact_number(double val, char* buf, std::size_t buf_sz) noexcept {
    const double av = std::fabs(val);
    if (av >= 1000000.0) {
        std::snprintf(buf, buf_sz, "%.2fM", val / 1000000.0);
    } else if (av >= 10000.0) {
        std::snprintf(buf, buf_sz, "%.0f", val);
    } else if (av >= 100.0) {
        std::snprintf(buf, buf_sz, "%.0f", val);
    } else {
        std::snprintf(buf, buf_sz, "%.1f", val);
    }
}

void format_stat_line(const char* prefix, const engine::geo::StatField& st, char* out, std::size_t sz) noexcept {
    if (!st.known) {
        std::snprintf(out, sz, "%s: Desconocido", prefix);
        return;
    }
    char num[24];
    format_compact_number(st.value, num, sizeof(num));
    std::snprintf(out, sz, "%s: %s %s (%s)", prefix, num, st.unit.c_str(), st.ref_year.c_str());
}

std::string ascii_lower(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        const auto u = static_cast<unsigned char>(ch);
        ch = static_cast<char>(std::tolower(u));
    }
    return out;
}

struct BombardVisualFx {
    float sx = 0.0f;
    float sy = 0.0f;
    float tx = 0.0f;
    float ty = 0.0f;
    std::uint32_t start_ms = 0U;
    std::uint32_t duration_ms = 900U;
    bool is_naval = false;
    bool is_air = false;
};

struct IronFrontApp {
    engine::core::EngineContext context;
    engine::runtime::ApplicationLoop loop;

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* map_texture = nullptr;
    SDL_Texture* fog_texture = nullptr;
    const char* renderer_name = "ninguno";
    bool software_renderer = false;

    // Modo dual independiente: Procedural vs Mundo Real
    engine::geo::WorldGenerationMode mode = engine::geo::WorldGenerationMode::Procedural;
    bool real_pack_loaded = false;
    engine::geo::RealCountryPack real_pack;
    std::int32_t real_year = 2026;
    engine::geo::AdminDetailLevel real_detail = engine::geo::AdminDetailLevel::Admin1;
    engine::politics::ScenarioId selected_scenario = engine::politics::ScenarioId::Europe1908;
    engine::geo::RealMapLayerOptions real_layers;
    engine::geo::RealMapContext real_ctx;
    engine::geo::RealToGameEconomyScale econ_scale;

    // Borrador en el selector de escenario antes de aplicar
    engine::geo::WorldGenerationMode draft_mode = engine::geo::WorldGenerationMode::RealWorld;
    std::int32_t draft_year = 2026;
    engine::geo::AdminDetailLevel draft_detail = engine::geo::AdminDetailLevel::Admin1;
    bool draft_use_orig_geom = false;
    std::string country_search;
    bool country_search_focused = false;

    engine::world::WorldMap world;
    engine::world::MapRenderOptions render_opts;
    std::vector<std::uint32_t> baked_pixels;
    std::vector<std::uint16_t> vp_scratch_pid;
    std::vector<std::uint32_t> vp_scratch_country;
    std::vector<std::uint8_t> vp_scratch_neighbor;
    float last_vp_cam_x = -9999.0f;
    float last_vp_cam_y = -9999.0f;
    int last_vp_zoom = 0;
    std::uint16_t last_vp_sel = engine::world::kNoProvince;
    std::uint16_t last_vp_hov = engine::world::kNoProvince;
    bool map_vp_active = false;
    bool map_dirty = true;
    bool show_labels = true;

    engine::graphics::Camera2D camera;
    float lod_zoom_smooth = 1.0f;
    engine::runtime::UnitSpriteTextureCache unit_sprite_cache;
    // Renderizado por lotes de unidades (ver MANUAL_04 §Rendimiento): atlas único
    // de sprites por nación + batcher de quads. `unit_batch_geometry` se resuelve
    // con una sonda en on_init (false en renderer software salvo IF_FORCE_GEOMETRY).
    engine::runtime::UnitSpriteAtlas unit_sprite_atlas;
    engine::runtime::UnitRenderBatch unit_batch;
    bool unit_batch_geometry = false;
    // Pasada única de visibles por fotograma: la reserva de etiquetas y el dibujo
    // comparten esta lista (con slots equivalentes a los dos pases históricos).
    struct ArmyPlacement {
        const engine::military::Army* army = nullptr;
        float wx = 0.0f, wy = 0.0f;
        int sx = 0, sy = 0;
        int px = 0, py = 0;   // esquina para dibujar (slot del pase de dibujo)
        int rpx = 0, rpy = 0; // esquina para reservar etiquetas (slot histórico de reserva)
        bool identified = true;
        bool moving = false;
        bool road_pin = false;
        bool draw_valid = false;
    };
    std::vector<ArmyPlacement> scratch_placements;
    std::uint64_t placements_frame = 0;
    std::uint64_t frame_index = 0;
    std::uint64_t input_event_stamp = 0;
    // Estado del último fotograma realmente presentado (gate de frame sucio en pausa)
    float last_render_cam_x = 1.0e9f;
    float last_render_cam_y = 1.0e9f;
    int last_render_cam_zoom = -1;
    int last_render_mouse_x = -1000000;
    int last_render_mouse_y = -1000000;
    int last_render_window_w = 0;
    int last_render_window_h = 0;
    std::uint64_t last_render_input_stamp = 0;
    std::int64_t last_render_sim_time = -1;
    engine::runtime::ResourceIconTextureCache res_icon_cache;
    engine::runtime::BuildingSpriteTextureCache building_sprite_cache;
    engine::runtime::CartographicFontAtlas font_atlas;
    engine::runtime::MicroBadgeAtlas micro_badge_atlas;
    std::vector<engine::runtime::Hoi4CountryLabelLayout> hoi4_labels;
    std::uint64_t hoi4_labels_hash = 0ULL;
    bool hoi4_labels_ready = false;
    bool last_baked_lod4 = false;
    // Niebla de guerra (máscara provincial + textura half-res con bordes suaves tipo HOI4 / Supremacy 1914)
    static constexpr int kFogWidth = kMapWidth / 2;
    static constexpr int kFogHeight = kMapHeight / 2;
    std::vector<std::uint8_t> fog_prov_visible; // 0=Oculta, 1=Observada/Intel, 2=Visión directa
    std::vector<std::uint8_t> fog_mask_a;
    std::vector<std::uint8_t> fog_mask_b;
    std::vector<std::uint32_t> fog_pixels;
    bool fog_dirty = true;
    std::uint8_t last_fog_nation = 0xFFU;
    std::size_t last_fog_prov_count = 0U;
    engine::simulation::WorldTime last_fog_sim_time = -1;
    std::uint32_t last_fog_real_ms = 0U;
    std::uint64_t last_fog_state_hash = 0ULL;
    // Búferes temporales reutilizables para evitar asignaciones de heap por fotograma
    std::vector<int> scratch_prov_slot;
    std::vector<int> scratch_naval_slot;
    std::vector<std::pair<float, float>> scratch_route_pts;
    std::vector<engine::runtime::LodArmyInput> scratch_lod4_inputs;
    std::vector<engine::runtime::ContinentalArmyCluster> lod4_clusters;
    // Harness de captura/rendimiento por entorno (IF_CAPTURE_DIR, IF_CAPTURE_DAYS,
    // IF_CAPTURE_FRAMES): avanza la sim en modo espectador, captura un BMP por nivel
    // de zoom (1..12) y mide ms/fotograma reales. Solo afecta si IF_CAPTURE_DIR está
    // definida; ver docs/MANUAL_04_INTERFAZ_RENDER_Y_PROTOCOLOS.md §Rendimiento.
    int capture_stage = 0; // 0=sin inicializar, 2=capturando zooms, 3=terminado
    int capture_zoom = 1;
    int capture_frames_at_zoom = 0;
    int capture_frames_per_zoom = 6;
    double capture_ms_accum = 0.0;
    std::uint64_t capture_frame_start = 0;
    std::string capture_dir;
    std::string capture_report;
    int display_scale_pref = 0;
    int curated_index = 0;
    std::uint64_t current_seed = kCuratedSeeds[0];
    engine::world::DeterministicRng seed_rng{0xC0FFEE12345ULL};

    bool quit = false;
    bool pan_left = false;
    bool pan_right = false;
    bool pan_up = false;
    bool pan_down = false;
    bool dragging = false;
    int drag_last_x = 0;
    int drag_last_y = 0;
    int mouse_lx = kLogicalWidth / 2;
    int mouse_ly = kLogicalHeight / 2;
    int window_w = kWindowWidth;
    int window_h = kWindowHeight;

    double fps_accum = 0.0;
    std::uint32_t fps_frames = 0;
    std::uint32_t fps = 0;

    // Núcleo de simulación (independiente de SDL2), economía y sistema militar.
    engine::simulation::SimulationManager sim;
    engine::economy::EconomySystem econ;
    engine::economy::WorldMarket market;
    engine::military::MilitarySystem mil;
    engine::ai::AIManager ai;
    engine::politics::HistoricalPoliticsSystem politics;
    engine::victory::CoalitionVictorySystem victory;
    engine::newspaper::NewspaperSystem newspaper;
    engine::province::ProvinceManager pm;
    engine::province::IsoCityRenderer iso_renderer;
    engine::runtime::ProvinceUiState prov_ui;
    engine::runtime::MarketUiState market_ui;
    engine::runtime::NewspaperUiState news_ui;
    engine::runtime::EconomyUiState econ_ui;
    engine::runtime::HelpUiState help_ui;
    engine::runtime::DiplomacyUiState diplo_ui;
    engine::runtime::CoalitionsUiState col_ui;
    engine::runtime::IntelUiState intel_ui;
    engine::runtime::ArmyUiState army_ui;
    engine::runtime::CombatUiState combat_ui;
    engine::runtime::QuickBuildUiState quick_build_ui;
    engine::runtime::GeneralsUiState generals_ui;
    engine::runtime::TooltipManager tooltip_mgr;
    engine::runtime::FeedbackManager feedback;
    engine::newspaper::NotificationPreferences saved_notif_prefs;
    bool notif_prefs_loaded = false;
    bool notif_prefs_dirty = false;
    std::uint32_t last_seen_news_id = 0U;
    engine::simulation::WorldTime last_news_collect_time = -1;
    std::vector<engine::simulation::SimulationEvent> upcoming_cache;
    int speed_preset_index = 0; // 1M/S (1x = 1 min/s) por defecto
    bool show_sim_panel = false;
    bool show_econ_panel = false;
    bool show_info_panel = false;
    bool show_mil_panel = false;
    bool show_ai_panel = false;
    bool show_his_panel = false;
    bool show_vic_panel = false;
    bool vic_end_modal_dismissed = false;
    int vic_subview = 0; // 0=Clasificación, 1=Coaliciones, 2=Resumen e Historial
    int vic_page = 0;
    std::string vic_status;
    int his_subview = 0; // 0=Eventos, 1=Estatus/Metrópoli, 2=Crónica
    int his_page = 0;
    std::string his_status;
    bool show_naval_graph = false;
    struct CachedSeaTradeRoute {
        std::vector<std::pair<float, float>> pts;
        std::uint16_t actor_a = 0U;
        std::uint16_t actor_b = 0U;
        std::uint16_t port_a = engine::world::kNoProvince;
        std::uint16_t port_b = engine::world::kNoProvince;
        bool blockaded = false;
        bool is_outmap = false;
        std::uint16_t agreement_count = 1U;
    };
    std::vector<CachedSeaTradeRoute> sea_trade_routes;
    std::size_t last_sea_route_ag_count = 0U;
    std::size_t last_sea_route_blk_count = 0U;
    engine::simulation::WorldTime last_sea_route_rebuild_t = -1;
    engine::simulation::WorldTime last_blockade_sync_t = -1;
    std::uint32_t sea_route_anim_tick = 0U;
    bool show_scenario_panel = false;
    bool show_filters_drawer = false;
    bool show_alerts_popover = false;
    int alerts_filter_cat = -1; // -1=Todas, 0..4=AlertCategory
    int alerts_scroll = 0;
    bool show_options_modal = false;
    bool filter_moral = false;
    bool filter_armies = true;
    bool filter_routes = true;
    bool filter_buildings = true;
    bool filter_fog = true;
    bool ctx_focus_army = false; // true = mostrar barra contextual de ejército, false = provincia
    bool ctrl_held = false;
    bool shift_held = false;
    bool lclick_lasso_armed = false;
    bool box_selecting = false; // true cuando el arrastre izquierdo forma un lazo de relleno
    int box_x0 = 0;
    int box_y0 = 0;
    int box_x1 = 0;
    int box_y1 = 0;
    std::vector<engine::runtime::LassoPoint> lasso_points;
    bool rclick_active = false;
    bool rclick_moved = false;
    int rclick_start_x = 0;
    int rclick_start_y = 0;
    std::vector<std::uint16_t> multi_sel_provs;
    std::vector<std::uint32_t> multi_sel_armies;
    // Menú principal / asistente de campaña al iniciar (4 pasos: 0=Campaña, 1=Facción, 2=Escenario, 3=Confirmación)
    bool show_main_menu = true;
    bool spectator_mode = false;
    bool spectator_panel_open = true;
    bool show_spectator_setup_modal = false;
    bool show_benchmark_modal = false;
    std::string benchmark_results;
    engine::geo::AdminDetailLevel spectator_detail = engine::geo::AdminDetailLevel::Admin1;
    int wizard_step = 0;
    std::uint8_t wizard_nation_id = 0;
    std::uint8_t wizard_setup_edit_nation = 0;
    int wizard_page = 0;
    int wizard_setup_page = 0;
    engine::geo::AdminDetailLevel wizard_detail = engine::geo::AdminDetailLevel::Admin1;
    engine::politics::ScenarioSetupConfig wizard_setup = {};
    std::string wizard_msg;
    EconTab econ_tab = EconTab::Resources;
    InfoTab info_tab = InfoTab::Region;
    MilTab mil_tab = MilTab::Armies;
    AITab ai_tab = AITab::Summary;
    int ai_page = 0;
    int ai_int_subview = 0; // 0=Niebla/Ops, 1=Red de Agentes, 2=Sabotajes/Vigilancia, 3=Depuración ES
    int ai_int_mission = 0;
    int ai_int_target_kind = 0;
    int ai_int_agent_index = 0;
    std::string ai_int_status;
    int ai_dip_subview = 0; // 0=Relaciones, 1=Propuestas, 2=Oferta bilateral, 3=Historial
    std::uint8_t ai_target_nation = 1;
    std::uint32_t ai_selected_proposal_id = 0;
    std::int64_t ai_offer_money = 0; // >0 entrega seleccionada, <0 pide a objetivo
    std::int64_t ai_offer_food = 0;
    int ai_offer_prov_mode = 0; // 0=sin provincia, 1=ceder prov. selecc., 2=comprar prov. objetivo
    bool ai_offer_rop = false;
    bool ai_offer_vis = false;
    bool ai_offer_intel = false;
    int ai_offer_days = 0; // 0=indefinido, 7, 30
    std::string ai_dip_status;
    bool ai_all_auto = false;
    bool sync_target_pending = false;
    MilTargetMode mil_target_mode = MilTargetMode::None;
    std::uint16_t pending_deploy_general_id = engine::military::kInvalidGeneralId;
    std::uint32_t selected_army_id = engine::military::kInvalidMilitaryId;
    std::vector<BombardVisualFx> bombard_fx;
    std::uint32_t last_seen_battle_id = 0U;
    int recruit_unit_index = 0;
    int recruit_qty = 1;
    int mil_log_page = 0;
    int info_page = 0;
    std::uint8_t player_nation_id = 0;
    std::uint8_t selected_nation = 0;
    int test_event_counter = 0;
    std::string save_status_msg;
    double save_status_timer = 0.0;
    std::uint32_t pending_defeat_modal_id = engine::military::kInvalidMilitaryId;
    std::vector<bool> defeat_modal_keep_flags;
    int defeat_modal_scroll = 0;
    std::string defeat_modal_status;
};

inline bool is_devtools_enabled() noexcept {
#if defined(IRON_FRONT_DEVTOOLS)
    return true;
#else
    return false;
#endif
}

inline std::uint8_t active_player_nation(const IronFrontApp& app) noexcept {
    if (is_devtools_enabled() || app.spectator_mode) return app.selected_nation;
    return app.player_nation_id;
}

inline void close_all_overlays(IronFrontApp& app) noexcept {
    app.show_sim_panel = false;
    app.show_econ_panel = false;
    app.show_info_panel = false;
    app.show_mil_panel = false;
    app.show_ai_panel = false;
    app.show_his_panel = false;
    app.show_vic_panel = false;
    app.show_scenario_panel = false;
    app.show_filters_drawer = false;
    app.show_alerts_popover = false;
    app.show_options_modal = false;
    app.show_spectator_setup_modal = false;
    app.show_benchmark_modal = false;
    app.lclick_lasso_armed = false;
    app.box_selecting = false;
    app.lasso_points.clear();
    engine::runtime::close_quick_build_ui(app.quick_build_ui);
}

const engine::geo::RealScenarioPeriod* active_real_period(const IronFrontApp& app) noexcept {
    if (!app.real_pack_loaded) return nullptr;
    const auto* p = app.real_pack.find_period(app.real_year);
    if (p != nullptr) return p;
    return app.real_pack.periods.empty() ? nullptr : &app.real_pack.periods[0];
}

const engine::geo::RealScenarioPeriod* draft_real_period(const IronFrontApp& app) noexcept {
    if (!app.real_pack_loaded) return nullptr;
    const auto* p = app.real_pack.find_period(app.draft_year);
    if (p != nullptr) return p;
    return app.real_pack.periods.empty() ? nullptr : &app.real_pack.periods[0];
}

const engine::geo::GeoRegion* find_real_region_for_province(
    const engine::geo::RealScenarioPeriod& period,
    const engine::geo::RealMapContext& ctx,
    std::uint16_t pid) noexcept {
    const engine::geo::RealProvinceBinding* b = ctx.find_binding(pid);
    if (b == nullptr) return nullptr;
    for (const auto& r : period.regions) {
        if (r.id == b->source_region_id) {
            return &r;
        }
    }
    return nullptr;
}

bool point_in_sim_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_sim_panel) return false;
    return lx >= kSimPanelX && lx < (kSimPanelX + kSimPanelW) &&
           ly >= kSimPanelY && ly < (kSimPanelY + kSimPanelH);
}

bool point_in_info_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_info_panel) return false;
    return lx >= kInfoPanelX && lx < (kInfoPanelX + kInfoPanelW) &&
           ly >= kInfoPanelY && ly < (kInfoPanelY + kInfoPanelH);
}

bool point_in_econ_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_econ_panel) return false;
    return lx >= kEconPanelX && lx < (kEconPanelX + kEconPanelW) &&
           ly >= kEconPanelY && ly < (kEconPanelY + kEconPanelH);
}

bool point_in_mil_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_mil_panel) return false;
    return lx >= kMilPanelX && lx < (kMilPanelX + kMilPanelW) &&
           ly >= kMilPanelY && ly < (kMilPanelY + kMilPanelH);
}

bool point_in_ai_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_ai_panel) return false;
    return lx >= kAIPanelX && lx < (kAIPanelX + kAIPanelW) &&
           ly >= kAIPanelY && ly < (kAIPanelY + kAIPanelH);
}

bool point_in_his_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_his_panel) return false;
    return lx >= kHisPanelX && lx < (kHisPanelX + kHisPanelW) &&
           ly >= kHisPanelY && ly < (kHisPanelY + kHisPanelH);
}

bool point_in_vic_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_vic_panel) return false;
    return lx >= kVicPanelX && lx < (kVicPanelX + kVicPanelW) &&
           ly >= kVicPanelY && ly < (kVicPanelY + kVicPanelH);
}

bool point_in_scenario_panel(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_scenario_panel) return false;
    return lx >= kScenX && lx < (kScenX + kScenW) &&
           ly >= kScenY && ly < (kScenY + kScenH);
}

engine::runtime::ProvinceUiContext make_province_ui_ctx(IronFrontApp& app) noexcept {
    engine::runtime::ProvinceUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.econ = &app.econ;
    ctx.mil = &app.mil;
    ctx.pm = &app.pm;
    ctx.iso = &app.iso_renderer;
    ctx.player_nation_id = active_player_nation(app);
    ctx.dev_mode = is_devtools_enabled();
    ctx.selected_nation = &app.selected_nation;
    ctx.selected_province = &app.render_opts.selected_province;
    ctx.map_dirty = &app.map_dirty;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

bool market_ai_trader_predicate(void* ctx, std::uint8_t nation_id) noexcept {
    const auto* ai = static_cast<const engine::ai::AIManager*>(ctx);
    return ai != nullptr && ai->is_nation_ai_controlled(nation_id);
}

engine::runtime::MarketUiContext make_market_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    bool* open_econ_req = nullptr) noexcept {
    engine::runtime::MarketUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.econ = &app.econ;
    ctx.market = &app.market;
    ctx.diplo = &app.ai.diplomacy();
    ctx.selected_nation = is_devtools_enabled() ? &app.selected_nation : &app.player_nation_id;
    ctx.devtools_enabled = is_devtools_enabled();
    ctx.close_requested = close_req;
    ctx.open_economy_requested = open_econ_req;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::EconomyUiContext make_economy_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    bool* open_market_req = nullptr) noexcept {
    engine::runtime::EconomyUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.econ = &app.econ;
    ctx.market = &app.market;
    ctx.ai = &app.ai;
    ctx.player_nation_id = active_player_nation(app);
    ctx.devtools_enabled = is_devtools_enabled();
    ctx.close_requested = close_req;
    ctx.open_market_requested = open_market_req;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::HelpUiContext make_help_ui_ctx(
    bool* close_req = nullptr,
    int* jump_to_screen = nullptr) noexcept {
    engine::runtime::HelpUiContext ctx;
    ctx.close_requested = close_req;
    ctx.jump_to_screen = jump_to_screen;
    return ctx;
}

engine::runtime::CombatUiContext make_combat_ui_ctx(IronFrontApp& app) noexcept {
    engine::runtime::CombatUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.pm = &app.pm;
    ctx.mil = &app.mil;
    ctx.camera = &app.camera;
    ctx.player_nation_id = active_player_nation(app);
    ctx.dev_mode = is_devtools_enabled();
    ctx.filter_fog = app.filter_fog;
    ctx.top_bar_h = kTopBarHeight;
    ctx.map_view_h = kMapViewHeight;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::QuickBuildUiContext make_quick_build_ui_ctx(IronFrontApp& app) noexcept {
    engine::runtime::QuickBuildUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.econ = &app.econ;
    ctx.pm = &app.pm;
    ctx.mil = &app.mil;
    ctx.selected_province = &app.render_opts.selected_province;
    ctx.map_dirty = &app.map_dirty;
    ctx.player_nation_id = active_player_nation(app);
    ctx.dev_mode = is_devtools_enabled();
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

void format_stock_compact(std::int64_t val, char* buf, std::size_t sz) noexcept {
    const std::int64_t av = (val < 0) ? -val : val;
    if (av >= 1000000) {
        std::snprintf(buf, sz, "%.1fM", static_cast<double>(val) / 1000000.0);
    } else if (av >= 10000) {
        std::snprintf(buf, sz, "%lldK", static_cast<long long>(val / 1000));
    } else if (av >= 1000) {
        std::snprintf(buf, sz, "%.1fK", static_cast<double>(val) / 1000.0);
    } else {
        std::snprintf(buf, sz, "%lld", static_cast<long long>(val));
    }
}

void open_province_city_view(IronFrontApp& app, std::uint16_t pid) noexcept;

void open_screen_exclusive(IronFrontApp& app, engine::runtime::ScreenMode target) noexcept {
    close_all_overlays(app);
    app.tooltip_mgr.clear_all();
    app.selected_nation = active_player_nation(app);
    app.prov_ui.screen = target;
    if (target == engine::runtime::ScreenMode::WorldMarket) {
        const auto mctx = make_market_ui_ctx(app);
        engine::runtime::sync_market_ui_defaults(app.market_ui, mctx);
    } else if (target == engine::runtime::ScreenMode::Newspaper) {
        app.newspaper.collect_events_now(app.sim.current_time());
        app.last_news_collect_time = app.sim.current_time();
    } else if (target == engine::runtime::ScreenMode::Diplomacy) {
        const std::uint8_t pnat = active_player_nation(app);
        if (app.diplo_ui.selected_nation == pnat || app.diplo_ui.selected_nation >= app.world.nations.size()) {
            for (const auto& n : app.world.nations) {
                if (n.id != pnat && !n.provinces.empty()) {
                    app.diplo_ui.selected_nation = n.id;
                    break;
                }
            }
        }
        app.diplo_ui.confirm_war = false;
    } else if (target == engine::runtime::ScreenMode::Coalitions) {
        const std::uint8_t pnat = active_player_nation(app);
        if (app.col_ui.invite_target_nation == pnat || app.col_ui.invite_target_nation >= app.world.nations.size()) {
            for (const auto& n : app.world.nations) {
                if (n.id != pnat && !n.provinces.empty()) {
                    app.col_ui.invite_target_nation = n.id;
                    app.col_ui.coord_target_nation = n.id;
                    break;
                }
            }
        }
    } else if (target == engine::runtime::ScreenMode::Intelligence) {
        const std::uint8_t pnat = active_player_nation(app);
        if (app.intel_ui.target_nation == pnat || app.intel_ui.target_nation >= app.world.nations.size()) {
            for (const auto& n : app.world.nations) {
                if (n.id != pnat && !n.provinces.empty()) {
                    app.intel_ui.target_nation = n.id;
                    app.intel_ui.target_prov_idx = 0;
                    break;
                }
            }
        }
        const auto mine = app.ai.intelligence().agents_of(pnat);
        if (!mine.empty() && app.ai.intelligence().find_agent(app.intel_ui.selected_agent_id) == nullptr) {
            app.intel_ui.selected_agent_id = mine[0].agent_id;
        }
    } else if (target == engine::runtime::ScreenMode::ArmyDetails) {
        if (app.army_ui.last_army_id != app.selected_army_id) {
            engine::runtime::reset_army_split_selection(app.army_ui, app.selected_army_id);
        }
    } else if (target == engine::runtime::ScreenMode::ProvinceList) {
        app.prov_ui.list_page = 0;
        if (!is_devtools_enabled()) app.prov_ui.list_all_world = false;
    } else if (target == engine::runtime::ScreenMode::ProvinceCity) {
        std::uint16_t pid = app.render_opts.selected_province;
        const std::uint8_t pnat = active_player_nation(app);
        if (pid >= app.world.provinces.size() && pnat < app.world.nations.size() && !app.world.nations[pnat].provinces.empty()) {
            pid = app.world.nations[pnat].provinces[0];
        }
        open_province_city_view(app, pid);
    }
}

void save_notification_preferences_file(const IronFrontApp& app) noexcept {
    const std::string path = engine::platform::get_persistent_save_path("notif_prefs.cfg");
    if (path.empty()) return;
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return;
    const auto& p = app.saved_notif_prefs;
    std::uint32_t mask = 0U;
    for (std::size_t i = 0U; i < engine::newspaper::kNewsTopicCount; ++i) {
        if (p.enabled_topics[i]) {
            mask |= (1U << static_cast<unsigned int>(i));
        }
    }
    std::fprintf(f,
                 "min_tier=%u\nworld_headlines=%u\nplay_sound=%u\nprovince_pulse=%u\nfilter_center=%u\ntopic_count=%u\ntopic_mask=%u\n",
                 static_cast<unsigned int>(p.min_tier),
                 p.notify_world_headlines ? 1U : 0U,
                 p.play_sound ? 1U : 0U,
                 p.show_province_pulse ? 1U : 0U,
                 p.apply_filter_to_center ? 1U : 0U,
                 static_cast<unsigned int>(engine::newspaper::kNewsTopicCount),
                 static_cast<unsigned int>(mask));
    std::fclose(f);
    engine::platform::sync_persistent_storage_async();
}

void ensure_notification_preferences_loaded(IronFrontApp& app) noexcept {
    if (app.notif_prefs_loaded || app.notif_prefs_dirty) return;
    if (!engine::platform::is_persistent_storage_ready()) return;
    app.notif_prefs_loaded = true;
    const std::string path = engine::platform::get_persistent_save_path("notif_prefs.cfg");
    if (path.empty()) return;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return;
    char line[128] = {};
    engine::newspaper::NotificationPreferences loaded;
    unsigned int saved_topic_count = 16U;
    while (std::fgets(line, static_cast<int>(sizeof(line)), f) != nullptr) {
        unsigned int val = 0U;
        if (std::sscanf(line, "min_tier=%u", &val) == 1) {
            if (val <= static_cast<unsigned int>(engine::newspaper::AlertTier::Critical)) {
                loaded.min_tier = static_cast<engine::newspaper::AlertTier>(val);
            }
        } else if (std::sscanf(line, "world_headlines=%u", &val) == 1) {
            loaded.notify_world_headlines = (val != 0U);
        } else if (std::sscanf(line, "play_sound=%u", &val) == 1) {
            loaded.play_sound = (val != 0U);
        } else if (std::sscanf(line, "province_pulse=%u", &val) == 1) {
            loaded.show_province_pulse = (val != 0U);
        } else if (std::sscanf(line, "filter_center=%u", &val) == 1) {
            loaded.apply_filter_to_center = (val != 0U);
        } else if (std::sscanf(line, "topic_count=%u", &val) == 1) {
            saved_topic_count = std::min<unsigned int>(val, static_cast<unsigned int>(engine::newspaper::kNewsTopicCount));
        } else if (std::sscanf(line, "topic_mask=%u", &val) == 1) {
            const std::size_t n_apply = std::min<std::size_t>(saved_topic_count, engine::newspaper::kNewsTopicCount);
            for (std::size_t i = 0U; i < n_apply; ++i) {
                loaded.enabled_topics[i] = ((val & (1U << static_cast<unsigned int>(i))) != 0U);
            }
            for (std::size_t i = n_apply; i < engine::newspaper::kNewsTopicCount; ++i) {
                loaded.enabled_topics[i] = true;
            }
        }
    }
    std::fclose(f);
    app.saved_notif_prefs = loaded;
    if (app.newspaper.is_initialized()) {
        app.newspaper.set_notification_preferences(loaded);
    }
}

void sync_player_nation_to_military(IronFrontApp& app) noexcept {
    app.mil.set_player_nation_id(active_player_nation(app));
}

const engine::military::ConflictDefeatRecord* find_active_conflict_defeat(const IronFrontApp& app) noexcept {
    if (app.pending_defeat_modal_id == engine::military::kInvalidMilitaryId) {
        return nullptr;
    }
    return app.mil.find_conflict_defeat(app.pending_defeat_modal_id);
}

void open_conflict_defeat_modal_if_pending(IronFrontApp& app) noexcept {
    if (app.spectator_mode) return;
    const std::uint8_t pnat = active_player_nation(app);
    if (const auto* pending = app.mil.pending_conflict_defeat_for(pnat)) {
        app.pending_defeat_modal_id = pending->defeat_id;
        app.defeat_modal_keep_flags.assign(pending->spoils.size(), true);
        app.defeat_modal_scroll = 0;
        app.defeat_modal_status.clear();
    }
}

void confirm_and_close_defeat_modal(IronFrontApp& app) noexcept {
    const auto* rec = find_active_conflict_defeat(app);
    if (rec != nullptr && !rec->spoils_resolved) {
        int kept = 0;
        int discarded = 0;
        for (std::size_t i = 0U; i < rec->spoils.size(); ++i) {
            const bool k = (i < app.defeat_modal_keep_flags.size()) ? app.defeat_modal_keep_flags[i] : rec->spoils[i].keep;
            if (k) ++kept;
            else ++discarded;
        }
        const auto err = app.mil.resolve_conflict_spoils(rec->defeat_id, app.defeat_modal_keep_flags);
        if (err.is_ok()) {
            char detail[128];
            std::snprintf(detail, sizeof(detail),
                          "Botín aplicado: %d unidad(es) incorporada(s), %d descartada(s).",
                          kept, discarded);
            app.feedback.push(
                engine::runtime::FeedbackLifecycle::Completed,
                engine::runtime::FeedbackTone::Success,
                engine::runtime::FeedbackCategory::Military,
                "Botín de conflicto resuelto",
                detail,
                engine::runtime::AudioEventKind::Confirm,
                "", "", rec->last_province_id, false);
        }
    }
    app.pending_defeat_modal_id = engine::military::kInvalidMilitaryId;
    app.defeat_modal_keep_flags.clear();
    app.defeat_modal_scroll = 0;
    app.defeat_modal_status.clear();
    app.map_dirty = true;
}

bool handle_defeat_modal_click(IronFrontApp& app, int lx, int ly) noexcept {
    const auto* rec = find_active_conflict_defeat(app);
    if (rec == nullptr || app.show_main_menu || app.show_scenario_panel) return false;
    if (app.defeat_modal_keep_flags.size() != rec->spoils.size()) {
        app.defeat_modal_keep_flags.resize(rec->spoils.size(), true);
    }

    const int mx = kDefeatModalX;
    const int my = kDefeatModalY;
    const int mw = kDefeatModalW;
    const int mh = kDefeatModalH;
    auto hit_m = [&](int x, int y, int w, int h) noexcept -> bool {
        return lx >= x && lx < (x + w) && ly >= y && ly < (y + h);
    };

    if (!hit_m(mx, my, mw, mh)) {
        return true; // Modal bloquea clics exteriores
    }
    if (hit_m(mx + mw - 28, my + 8, 20, 18)) {
        confirm_and_close_defeat_modal(app);
        return true;
    }

    const int max_s = std::max(0, static_cast<int>(rec->spoils.size()) - kDefeatMaxRows);
    app.defeat_modal_scroll = std::clamp(app.defeat_modal_scroll, 0, max_s);

    // Scroll flechas
    if (hit_m(mx + mw - 68, my + 120, 22, 18)) {
        app.defeat_modal_scroll = std::max(0, app.defeat_modal_scroll - 2);
        return true;
    }
    if (hit_m(mx + mw - 42, my + 120, 22, 18)) {
        app.defeat_modal_scroll = std::min(max_s, app.defeat_modal_scroll + 2);
        return true;
    }

    // Filas seleccionables de botín naval/aéreo
    for (int ri = 0; ri < kDefeatMaxRows; ++ri) {
        const std::size_t idx = static_cast<std::size_t>(app.defeat_modal_scroll + ri);
        if (idx >= rec->spoils.size()) break;
        if (hit_m(mx + 18, my + 144 + ri * kDefeatRowH, mw - 36, kDefeatRowH - 2)) {
            app.defeat_modal_keep_flags[idx] = !app.defeat_modal_keep_flags[idx];
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            return true;
        }
    }

    // Conservar / Descartar todos
    if (hit_m(mx + 18, my + 308, 148, 22)) {
        std::fill(app.defeat_modal_keep_flags.begin(), app.defeat_modal_keep_flags.end(), true);
        app.defeat_modal_status = "Todas las unidades navales y aéreas marcadas para conservar.";
        return true;
    }
    if (hit_m(mx + 174, my + 308, 148, 22)) {
        std::fill(app.defeat_modal_keep_flags.begin(), app.defeat_modal_keep_flags.end(), false);
        app.defeat_modal_status = "Todas las unidades del botín marcadas para descartar.";
        return true;
    }

    // Helper para operar sobre provincias recién ocupadas del vencedor
    const std::uint8_t victor = rec->victor_nation;
    auto occupied_provinces_of = [&](std::uint8_t nid) -> std::vector<std::uint16_t> {
        std::vector<std::uint16_t> out;
        for (const auto& wp : app.world.provinces) {
            if (wp.nation_id != nid) continue;
            const auto* ps = app.pm.province_state(wp.id);
            if (ps != nullptr && (ps->recent_occupation_days > 0 || ps->morale < 55 ||
                                  app.pm.damaged_or_destroyed_count(wp.id) > 0 ||
                                  (ps->core_nation_id != engine::world::kNoNation && ps->core_nation_id != nid))) {
                out.push_back(wp.id);
            }
        }
        return out;
    };

    // Acciones rápidas post-conquista
    if (hit_m(mx + 18, my + 340, 132, 24)) {
        const auto occ = occupied_provinces_of(victor);
        int actions = 0;
        std::string last_err;
        for (std::uint16_t pid : occ) {
            const auto* ps = app.pm.province_state(pid);
            if (ps == nullptr) continue;
            for (std::uint8_t p_idx = 0U; p_idx < engine::province::kMaxProvinceParcels; ++p_idx) {
                const auto& sl = ps->slots[p_idx];
                if (sl.state == engine::province::BuildingState::Destroyed) {
                    if (app.pm.rebuild_destroyed_building(victor, pid, p_idx, &last_err).is_ok()) ++actions;
                } else if (sl.occupied && sl.level > 0U && sl.integrity_pct < 100) {
                    if (app.pm.repair_building(victor, pid, p_idx, &last_err).is_ok()) ++actions;
                }
            }
        }
        if (actions > 0) {
            app.defeat_modal_status = "Reparación iniciada en " + std::to_string(actions) + " edificio(s) de conquista.";
            app.map_dirty = true;
        } else {
            app.defeat_modal_status = last_err.empty() ? "Sin daños pendientes de reparar en ocupadas." : last_err;
        }
        return true;
    }

    if (hit_m(mx + 158, my + 340, 138, 24)) {
        const auto occ = occupied_provinces_of(victor);
        int started = 0;
        std::string last_err;
        static constexpr std::array<std::uint8_t, 5> kFortOrder = {4U, 1U, 2U, 3U, 7U};
        for (std::uint16_t pid : occ) {
            if (app.pm.installed_building_level(pid, engine::province::BuildingType::Fortress) > 0U) continue;
            const auto* ps = app.pm.province_state(pid);
            if (ps == nullptr) continue;
            for (std::uint8_t p_idx : kFortOrder) {
                if (!ps->slots[p_idx].occupied && ps->slots[p_idx].state == engine::province::BuildingState::Empty) {
                    if (app.pm.start_building(victor, pid, p_idx, engine::province::BuildingType::Fortress, &last_err).is_ok()) {
                        ++started;
                    }
                    break;
                }
            }
        }
        if (started > 0) {
            app.defeat_modal_status = "Fortaleza iniciada en " + std::to_string(started) + " provincia(s) ocupada(s).";
            app.map_dirty = true;
        } else {
            app.defeat_modal_status = last_err.empty() ? "Sin provincias ocupadas aptas para Fortaleza." : last_err;
        }
        return true;
    }

    if (hit_m(mx + 304, my + 340, 134, 24)) {
        confirm_and_close_defeat_modal(app);
        app.prov_ui.filter_occupied_only = true;
        app.prov_ui.filter_res = 0xFFU;
        app.prov_ui.list_all_world = false;
        app.prov_ui.list_page = 0;
        open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceList);
        return true;
    }

    if (hit_m(mx + mw - 186, my + 340, 168, 24)) {
        confirm_and_close_defeat_modal(app);
        return true;
    }

    return true;
}

void render_defeat_victory_modal(IronFrontApp& app, int ox, int oy) noexcept {
    if (app.spectator_mode) return;
    const auto* rec = find_active_conflict_defeat(app);
    if (rec == nullptr || app.show_main_menu || app.show_scenario_panel) return;
    if (app.defeat_modal_keep_flags.size() != rec->spoils.size()) {
        app.defeat_modal_keep_flags.resize(rec->spoils.size(), true);
    }

    namespace hud = engine::runtime::hud;
    const int mx = ox + kDefeatModalX;
    const int my = oy + kDefeatModalY;
    const int mw = kDefeatModalW;
    const int mh = kDefeatModalH;
    auto hit_local = [&](int rx, int ry, int rw, int rh) noexcept -> bool {
        return app.mouse_lx >= (kDefeatModalX + rx) && app.mouse_lx < (kDefeatModalX + rx + rw) &&
               app.mouse_ly >= (kDefeatModalY + ry) && app.mouse_ly < (kDefeatModalY + ry + rh);
    };

    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND);
    hud::fill_rc(app.renderer, ox, oy, kLogicalWidth, kLogicalHeight, engine::graphics::Color{6, 10, 14, 175});
    hud::draw_panel(app.renderer, mx, my, mw, mh, true);
    hud::fill_rc(app.renderer, mx + 1, my + 1, mw - 2, 32, hud::kBgDeep);
    hud::fill_rc(app.renderer, mx + 1, my + 33, mw - 2, 1, hud::kBrassDim);

    hud::draw_text(app.renderer, mx + 16, my + 12, "¡VICTORIA EN EL CONFLICTO — NACIÓN ANEXIONADA!", hud::kBrass, 480);
    hud::draw_button_box(app.renderer, mx + mw - 28, my + 8, 20, 18, "X", false,
                         hit_local(mw - 28, 8, 20, 18), hud::kCream);

    const std::string def_name = (rec->defeated_nation < app.world.nations.size())
        ? app.world.nations[rec->defeated_nation].name : std::string("Enemigo");
    const std::string last_prov = (rec->last_province_id < app.world.provinces.size())
        ? app.world.provinces[rec->last_province_id].name : std::string("Último bastión");

    // Tarjeta resumen del derrotado
    hud::fill_rc(app.renderer, mx + 18, my + 44, mw - 36, 62, hud::kBgSub);
    hud::draw_rc(app.renderer, mx + 18, my + 44, mw - 36, 62, hud::kBorder);
    engine::runtime::draw_flag_for_scenario(
        app.renderer, mx + 28, my + 54, 48, 32, app.world, rec->defeated_nation,
        app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    hud::draw_rc(app.renderer, mx + 28, my + 54, 48, 32, hud::kBrassDim);

    char headline[128];
    std::snprintf(headline, sizeof(headline), "%s ha quedado inhabilitada tras caer %s",
                  def_name.c_str(), last_prov.c_str());
    hud::draw_text(app.renderer, mx + 88, my + 52, headline, hud::kCream, mw - 120);

    char stats[160];
    std::snprintf(stats, sizeof(stats),
                  "Tropas terrestres disueltas: %d (%d ejérc.) | Órdenes canceladas: %d | Diplomacia/IA anulada",
                  rec->disbanded_land_units, rec->disbanded_land_armies, rec->cancelled_production_orders);
    hud::draw_text(app.renderer, mx + 88, my + 69, stats, hud::kMuted, mw - 120);
    hud::draw_text(app.renderer, mx + 88, my + 85,
                   "Selecciona individualmente qué barcos y aviones supervivientes deseas conservar:",
                   hud::kCyan, mw - 120);

    // Cabecera lista de botín
    int keep_cnt = 0;
    for (std::size_t i = 0U; i < rec->spoils.size(); ++i) {
        if ((i < app.defeat_modal_keep_flags.size()) ? app.defeat_modal_keep_flags[i] : rec->spoils[i].keep) {
            ++keep_cnt;
        }
    }
    char hdr[96];
    std::snprintf(hdr, sizeof(hdr), "BOTÍN NAVAL Y AÉREO CAPTURABLE (%d / %zu CONSERVADOS):",
                  keep_cnt, rec->spoils.size());
    hud::draw_text(app.renderer, mx + 18, my + 123, hdr, hud::kBrass, 460);
    hud::draw_button_box(app.renderer, mx + mw - 68, my + 120, 22, 18, "^", false,
                         hit_local(mw - 68, 120, 22, 18), hud::kCream);
    hud::draw_button_box(app.renderer, mx + mw - 42, my + 120, 22, 18, "v", false,
                         hit_local(mw - 42, 120, 22, 18), hud::kCream);

    hud::fill_rc(app.renderer, mx + 18, my + 142, mw - 36, kDefeatMaxRows * kDefeatRowH + 2, hud::kBgDeep);
    hud::draw_rc(app.renderer, mx + 18, my + 142, mw - 36, kDefeatMaxRows * kDefeatRowH + 2, hud::kBorder);

    if (rec->spoils.empty()) {
        hud::draw_text(app.renderer, mx + 34, my + 206,
                       "El país derrotado no contaba con buques ni escuadrones aéreos supervivientes.",
                       hud::kMuted, mw - 68);
    } else {
        const int max_s = std::max(0, static_cast<int>(rec->spoils.size()) - kDefeatMaxRows);
        const int sr = std::clamp(app.defeat_modal_scroll, 0, max_s);
        for (int ri = 0; ri < kDefeatMaxRows; ++ri) {
            const std::size_t idx = static_cast<std::size_t>(sr + ri);
            if (idx >= rec->spoils.size()) break;
            const auto& sp = rec->spoils[idx];
            const bool keep = (idx < app.defeat_modal_keep_flags.size()) ? app.defeat_modal_keep_flags[idx] : sp.keep;
            const int ry = my + 144 + ri * kDefeatRowH;
            const bool hov = hit_local(18, 144 + ri * kDefeatRowH, mw - 36, kDefeatRowH - 2);
            hud::fill_rc(app.renderer, mx + 20, ry, mw - 40, kDefeatRowH - 3,
                         keep ? (hov ? engine::graphics::Color{44, 72, 54, 255} : engine::graphics::Color{32, 56, 42, 255})
                              : (hov ? hud::kBgBtnHover : hud::kBgSub));
            hud::draw_rc(app.renderer, mx + 20, ry, mw - 40, kDefeatRowH - 3,
                         keep ? hud::kGood : hud::kBorder);

            const bool is_naval = (sp.domain == engine::military::UnitDomain::Naval);
            hud::draw_text(app.renderer, mx + 28, ry + 8, is_naval ? "[MAR]" : "[AIRE]",
                           is_naval ? hud::kCyan : hud::kBrass, 46);
            hud::draw_text(app.renderer, mx + 78, ry + 8, sp.unit_label, hud::kCream, 180);

            const char* loc_s = (sp.location_province < app.world.provinces.size())
                ? app.world.provinces[sp.location_province].name.c_str()
                : (is_naval ? "En alta mar" : "Base aérea");
            char meta[64];
            std::snprintf(meta, sizeof(meta), "HP:%d Exp:%d | %s", sp.hp, sp.experience, loc_s);
            hud::draw_text(app.renderer, mx + 266, ry + 8, meta, hud::kMuted, 210);

            hud::draw_text(app.renderer, mx + mw - 140, ry + 8,
                           keep ? "[X] CONSERVAR" : "[ ] DESCARTAR",
                           keep ? hud::kGood : hud::kBad, 114);
        }
    }

    hud::draw_button_box(app.renderer, mx + 18, my + 308, 148, 22, "CONSERVAR TODOS", false,
                         hit_local(18, 308, 148, 22), hud::kGood);
    hud::draw_button_box(app.renderer, mx + 174, my + 308, 148, 22, "DESCARTAR TODOS", false,
                         hit_local(174, 308, 148, 22), hud::kBad);
    if (!app.defeat_modal_status.empty()) {
        hud::draw_text(app.renderer, mx + 332, my + 315, app.defeat_modal_status.c_str(), hud::kBrass, mw - 348);
    } else {
        hud::draw_text(app.renderer, mx + 332, my + 315,
                       "Herramientas post-conquista sobre tus provincias ocupadas:", hud::kMuted, mw - 348);
    }

    hud::draw_button_box(app.renderer, mx + 18, my + 340, 132, 24, "REPARAR CONQ.", false,
                         hit_local(18, 340, 132, 24), hud::kBrass);
    hud::draw_button_box(app.renderer, mx + 158, my + 340, 138, 24, "FORTIFICAR CONQ.", false,
                         hit_local(158, 340, 138, 24), hud::kCream);
    hud::draw_button_box(app.renderer, mx + 304, my + 340, 134, 24, "VER OCUPADAS", false,
                         hit_local(304, 340, 134, 24), hud::kCyan);
    hud::draw_button_box(app.renderer, mx + mw - 186, my + 340, 168, 24,
                         rec->spoils.empty() ? "CONTINUAR" : "CONFIRMAR BOTÍN", true,
                         hit_local(mw - 186, 340, 168, 24), hud::kGood);

    hud::draw_text(app.renderer, mx + 18, my + mh - 20,
                   "Los barcos conservados mantienen su posición marítima; los aviones se reubican en tus bases.",
                   hud::kMuted, mw - 36);
}

engine::runtime::NewspaperUiContext make_newspaper_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    std::uint16_t* focus_prov = nullptr,
    bool* prefs_changed = nullptr) noexcept {
    engine::runtime::NewspaperUiContext ctx;
    ctx.world = &app.world;
    ctx.newspaper = &app.newspaper;
    ctx.victory = &app.victory;
    ctx.sim = &app.sim;
    ctx.close_requested = close_req;
    ctx.focus_province_out = focus_prov;
    ctx.prefs_changed_out = prefs_changed;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::DiplomacyUiContext make_diplomacy_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    bool* open_col_req = nullptr,
    bool* open_intel_req = nullptr) noexcept {
    engine::runtime::DiplomacyUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.diplo = &app.ai.diplomacy();
    ctx.ai = &app.ai;
    ctx.victory = &app.victory;
    ctx.player_nation_id = active_player_nation(app);
    ctx.reveal_all_personalities = app.spectator_mode;
    ctx.close_requested = close_req;
    ctx.open_coalitions_requested = open_col_req;
    ctx.open_intel_requested = open_intel_req;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::CoalitionsUiContext make_coalitions_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    bool* open_diplo_req = nullptr) noexcept {
    engine::runtime::CoalitionsUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.victory = &app.victory;
    ctx.player_nation_id = active_player_nation(app);
    ctx.close_requested = close_req;
    ctx.open_diplomacy_requested = open_diplo_req;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::IntelUiContext make_intel_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    std::uint16_t* focus_prov = nullptr) noexcept {
    engine::runtime::IntelUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.econ = &app.econ;
    ctx.diplo = &app.ai.diplomacy();
    ctx.intel = &app.ai.intelligence();
    ctx.player_nation_id = active_player_nation(app);
    ctx.close_requested = close_req;
    ctx.focus_province_out = focus_prov;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::ArmyUiContext make_army_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    engine::runtime::ArmyUiAction* action_out = nullptr) noexcept {
    engine::runtime::ArmyUiContext ctx;
    ctx.world = &app.world;
    ctx.sim = &app.sim;
    ctx.mil = &app.mil;
    ctx.player_nation_id = active_player_nation(app);
    ctx.selected_army_id = &app.selected_army_id;
    ctx.multi_sel_armies = &app.multi_sel_armies;
    ctx.dev_mode = is_devtools_enabled();
    ctx.close_requested = close_req;
    ctx.action_out = action_out;
    ctx.tooltips = &app.tooltip_mgr;
    return ctx;
}

engine::runtime::GeneralsUiContext make_generals_ui_ctx(
    IronFrontApp& app,
    bool* close_req = nullptr,
    bool* start_deploy_req = nullptr,
    std::uint16_t* deploy_gid_out = nullptr,
    std::uint32_t* focus_aid_out = nullptr,
    float* center_x_out = nullptr,
    float* center_y_out = nullptr,
    bool* center_req_out = nullptr) noexcept {
    engine::runtime::GeneralsUiContext ctx;
    ctx.world = &app.world;
    ctx.mil = &app.mil;
    ctx.pm = &app.pm;
    ctx.sim = &app.sim;
    ctx.player_nation_id = active_player_nation(app);
    ctx.tooltips = &app.tooltip_mgr;
    ctx.close_requested = close_req;
    ctx.start_deploy_target_requested = start_deploy_req;
    ctx.deploy_general_id_out = deploy_gid_out;
    ctx.focus_army_id_out = focus_aid_out;
    ctx.center_x_out = center_x_out;
    ctx.center_y_out = center_y_out;
    ctx.center_requested_out = center_req_out;
    return ctx;
}

void format_eta_es(std::int64_t secs, char* buf, std::size_t n) noexcept {
    if (buf == nullptr || n == 0U) return;
    if (secs <= 0) {
        std::snprintf(buf, n, "0m");
        return;
    }
    const long long total_m = static_cast<long long>((secs + 59) / 60);
    const long long total_h = total_m / 60;
    const long long rem_m = total_m % 60;
    if (total_h >= 48) {
        const long long d = total_h / 24;
        const long long h = total_h % 24;
        std::snprintf(buf, n, "%lldd %lldh", d, h);
    } else if (total_h >= 1) {
        std::snprintf(buf, n, "%lldh %02lldm", total_h, rem_m);
    } else {
        std::snprintf(buf, n, "%lldm", total_m);
    }
}

constexpr int kAlertPopX = 562;
constexpr int kAlertPopY = kTopBarHeight + 2;
constexpr int kAlertPopW = 392;
constexpr int kAlertPopH = 292;

bool handle_alerts_popover_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.show_alerts_popover) return false;
    if (lx < kAlertPopX || lx >= kAlertPopX + kAlertPopW ||
        ly < kAlertPopY || ly >= kAlertPopY + kAlertPopH) {
        // Clic fuera cierra el desplegable de alertas sin tragarse clics sobre el mapa
        app.show_alerts_popover = false;
        return false;
    }
    // Botón X cerrar
    if (lx >= kAlertPopX + kAlertPopW - 26 && lx < kAlertPopX + kAlertPopW - 6 &&
        ly >= kAlertPopY + 6 && ly < kAlertPopY + 24) {
        app.show_alerts_popover = false;
        return true;
    }
    // Botón LEER TODAS
    if (lx >= kAlertPopX + kAlertPopW - 108 && lx < kAlertPopX + kAlertPopW - 30 &&
        ly >= kAlertPopY + 6 && ly < kAlertPopY + 24) {
        app.newspaper.mark_filtered_read(false, engine::newspaper::AlertCategory::Politics);
        return true;
    }
    // Chips de filtro de categoría (TODAS, ECON, POL, DIP, EJÉR, INTEL)
    const int chip_y = kAlertPopY + 30;
    if (ly >= chip_y && ly < chip_y + 18) {
        int cx = kAlertPopX + 8;
        const int widths[6] = {54, 52, 48, 48, 52, 56};
        for (int i = 0; i < 6; ++i) {
            if (lx >= cx && lx < cx + widths[i]) {
                app.alerts_filter_cat = i - 1;
                app.alerts_scroll = 0;
                return true;
            }
            cx += widths[i] + 4;
        }
        return true;
    }
    // Filas de alertas (7 filas visibles)
    const bool filt = (app.alerts_filter_cat >= 0 && app.alerts_filter_cat < 5);
    const auto cat = filt
        ? static_cast<engine::newspaper::AlertCategory>(app.alerts_filter_cat)
        : engine::newspaper::AlertCategory::Politics;
    const auto items = app.newspaper.query_alerts_filtered(filt, cat, false, true);
    const int list_y = kAlertPopY + 54;
    const int row_h = 28;
    const int max_vis = 7;
    if (ly >= list_y && ly < list_y + max_vis * row_h) {
        const int r = (ly - list_y) / row_h;
        const int idx = app.alerts_scroll + r;
        if (idx >= 0 && static_cast<std::size_t>(idx) < items.size()) {
            const auto* art = items[static_cast<std::size_t>(idx)];
            app.newspaper.mark_article_read(art->article_id);
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            if (art->province_id != engine::world::kNoProvince &&
                art->province_id < app.world.provinces.size()) {
                app.render_opts.selected_province = art->province_id;
                app.ctx_focus_army = false;
                const auto& pr = app.world.provinces[art->province_id];
                app.camera.set_position(pr.center_x, pr.center_y);
                app.feedback.trigger_province_pulse(
                    art->province_id,
                    art->tier == engine::newspaper::AlertTier::Critical
                        ? engine::runtime::FeedbackTone::Critical
                        : engine::runtime::FeedbackTone::Warning,
                    2.2);
                app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                app.show_alerts_popover = false;
                app.map_dirty = true;
            }
        }
        return true;
    }
    // Botones inferiores: FILTROS (personalización) + EL DIARIO EUROPEO
    if (ly >= kAlertPopY + kAlertPopH - 28 && ly < kAlertPopY + kAlertPopH - 6) {
        if (lx >= kAlertPopX + 8 && lx < kAlertPopX + 148) {
            app.show_alerts_popover = false;
            app.news_ui.tab = engine::runtime::NewspaperTab::Alerts;
            app.news_ui.show_notif_filter_panel = true;
            open_screen_exclusive(app, engine::runtime::ScreenMode::Newspaper);
            return true;
        }
        if (lx >= kAlertPopX + 152 && lx < kAlertPopX + kAlertPopW - 8) {
            app.show_alerts_popover = false;
            app.news_ui.show_notif_filter_panel = false;
            app.news_ui.tab = engine::runtime::NewspaperTab::Broadsheet;
            open_screen_exclusive(app, engine::runtime::ScreenMode::Newspaper);
            return true;
        }
    }
    return true;
}

void render_alerts_popover(IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.show_alerts_popover || app.spectator_mode) return;
    namespace hud = engine::runtime::hud;
    const int px = ox + kAlertPopX;
    const int py = oy + kAlertPopY;
    hud::fill_rc(app.renderer, px - 3, py - 3, kAlertPopW + 6, kAlertPopH + 6, hud::Color{6, 10, 14, 175});
    hud::draw_panel(app.renderer, px, py, kAlertPopW, kAlertPopH, true);
    hud::fill_rc(app.renderer, px + 1, py + 1, kAlertPopW - 2, 26, hud::kBgDeep);
    hud::fill_rc(app.renderer, px + 1, py + 27, kAlertPopW - 2, 1, hud::kBrassDim);

    const int unread = static_cast<int>(app.newspaper.filtered_unread_alert_count());
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "CENTRO DE ALERTAS (%d SIN LEER)", unread);
    hud::draw_text(app.renderer, px + 10, py + 10, hdr, hud::kBrass, 270);

    const bool rt_hov = (app.mouse_lx >= kAlertPopX + kAlertPopW - 108 &&
                         app.mouse_lx < kAlertPopX + kAlertPopW - 30 &&
                         app.mouse_ly >= kAlertPopY + 6 && app.mouse_ly < kAlertPopY + 24);
    hud::draw_button_box(app.renderer, px + kAlertPopW - 108, py + 6, 78, 18, "LEER TODAS", false, rt_hov, hud::kCream);
    const bool cl_hov = (app.mouse_lx >= kAlertPopX + kAlertPopW - 26 &&
                         app.mouse_lx < kAlertPopX + kAlertPopW - 6 &&
                         app.mouse_ly >= kAlertPopY + 6 && app.mouse_ly < kAlertPopY + 24);
    hud::draw_button_box(app.renderer, px + kAlertPopW - 26, py + 6, 20, 18, "X", false, cl_hov, hud::kMuted);

    static constexpr const char* kChipLabels[6] = {"TODAS", "ECON", "POL", "DIP", "EJÉR", "INTEL"};
    static constexpr int kChipW[6] = {54, 52, 48, 48, 52, 56};
    int cx = px + 8;
    const int cy = py + 30;
    for (int i = 0; i < 6; ++i) {
        const bool act = (app.alerts_filter_cat == i - 1);
        const bool hov = (app.mouse_ly >= kAlertPopY + 30 && app.mouse_ly < kAlertPopY + 48 &&
                          app.mouse_lx >= cx - ox && app.mouse_lx < cx - ox + kChipW[i]);
        hud::draw_button_box(app.renderer, cx, cy, kChipW[i], 18, kChipLabels[i], act, hov,
                             act ? hud::kBrass : hud::kCream);
        cx += kChipW[i] + 4;
    }

    const bool filt = (app.alerts_filter_cat >= 0 && app.alerts_filter_cat < 5);
    const auto cat = filt
        ? static_cast<engine::newspaper::AlertCategory>(app.alerts_filter_cat)
        : engine::newspaper::AlertCategory::Politics;
    const auto items = app.newspaper.query_alerts_filtered(filt, cat, false, true);
    const auto& nprefs = app.newspaper.notification_preferences();

    const int list_y = py + 54;
    const int row_h = 28;
    const int max_vis = 7;
    if (items.empty()) {
        if (!nprefs.is_default_all()) {
            char empty_msg[96];
            std::snprintf(empty_msg, sizeof(empty_msg),
                          "Sin alertas para el filtro activo (%zu/16 informes).",
                          nprefs.enabled_topic_count());
            hud::draw_text(app.renderer, px + 14, list_y + 18, empty_msg, hud::kMuted, kAlertPopW - 28);
        } else {
            hud::draw_text(app.renderer, px + 14, list_y + 18,
                           "Sin alertas registradas en esta categoría.", hud::kMuted, kAlertPopW - 28);
        }
    } else {
        for (int r = 0; r < max_vis; ++r) {
            const int idx = app.alerts_scroll + r;
            if (idx < 0 || static_cast<std::size_t>(idx) >= items.size()) break;
            const auto* art = items[static_cast<std::size_t>(idx)];
            const int ry = list_y + r * row_h;
            const bool hov = (app.mouse_lx >= kAlertPopX + 6 && app.mouse_lx < kAlertPopX + kAlertPopW - 6 &&
                              app.mouse_ly >= kAlertPopY + 54 + r * row_h &&
                              app.mouse_ly < kAlertPopY + 54 + (r + 1) * row_h);
            hud::fill_rc(app.renderer, px + 6, ry, kAlertPopW - 12, row_h - 2,
                         hov ? hud::kBgBtnHover : (art->read ? hud::kBgDeep : hud::kBgSub));
            hud::Color sev_c = hud::kCyan;
            if (art->tier == engine::newspaper::AlertTier::Critical) sev_c = hud::kBad;
            else if (art->tier == engine::newspaper::AlertTier::Important) sev_c = hud::kWarn;
            hud::fill_rc(app.renderer, px + 6, ry, 3, row_h - 2, sev_c);

            char meta[80];
            if (art->group_count > 1U) {
                std::snprintf(meta, sizeof(meta), "%s | %s | %02u/%02u x%u%s",
                              engine::newspaper::alert_tier_short_es(art->tier),
                              engine::newspaper::alert_category_short_es(art->category),
                              art->date.day, art->date.month,
                              static_cast<unsigned int>(art->group_count),
                              art->read ? "" : " *");
            } else {
                std::snprintf(meta, sizeof(meta), "%s | %s | %02u/%02u/%u%s",
                              engine::newspaper::alert_tier_short_es(art->tier),
                              engine::newspaper::alert_category_short_es(art->category),
                              art->date.day, art->date.month, art->date.year,
                              art->read ? "" : " *NUEVA*");
            }
            hud::draw_text(app.renderer, px + 14, ry + 3, meta, art->read ? hud::kMuted : sev_c, kAlertPopW - 28);
            hud::draw_text(app.renderer, px + 14, ry + 14, art->display_alert_headline(),
                           art->read ? hud::kMuted : hud::kCream, kAlertPopW - 28);
        }
        if (items.size() > static_cast<std::size_t>(max_vis)) {
            char pg[48];
            std::snprintf(pg, sizeof(pg), "Mostrando %d-%d de %zu (rueda para bajar)",
                          app.alerts_scroll + 1,
                          std::min(static_cast<int>(items.size()), app.alerts_scroll + max_vis),
                          items.size());
            hud::draw_text(app.renderer, px + 10, py + kAlertPopH - 41, pg, hud::kMuted, kAlertPopW - 20);
        }
    }

    const bool filt_hov = (app.mouse_ly >= kAlertPopY + kAlertPopH - 28 &&
                           app.mouse_ly < kAlertPopY + kAlertPopH - 6 &&
                           app.mouse_lx >= kAlertPopX + 8 && app.mouse_lx < kAlertPopX + 148);
    char filt_lbl[32];
    std::snprintf(filt_lbl, sizeof(filt_lbl), "FILTROS (%zu/16)", nprefs.enabled_topic_count());
    hud::draw_button_box(app.renderer, px + 8, py + kAlertPopH - 28, 140, 22,
                         filt_lbl, !nprefs.is_default_all(), filt_hov,
                         nprefs.is_default_all() ? hud::kCyan : hud::kWarn);

    const bool open_hov = (app.mouse_ly >= kAlertPopY + kAlertPopH - 28 &&
                           app.mouse_ly < kAlertPopY + kAlertPopH - 6 &&
                           app.mouse_lx >= kAlertPopX + 152 && app.mouse_lx < kAlertPopX + kAlertPopW - 8);
    hud::draw_button_box(app.renderer, px + 152, py + kAlertPopH - 28, kAlertPopW - 160, 22,
                         "ABRIR EL DIARIO EUROPEO", false, open_hov, hud::kBrass);
}

void compute_army_screen_pos(
    const IronFrontApp& app,
    const engine::military::Army& a,
    std::vector<int>& prov_slot,
    std::vector<int>& naval_slot,
    engine::simulation::WorldTime sim_now,
    int& out_sx_local,
    int& out_sy_local) noexcept {
    float wx = 0.0f, wy = 0.0f;
    app.mil.army_world_position(a, sim_now, wx, wy);
    int slot = 0;
    const bool is_moving = (a.state == engine::military::OperationalState::InTransit ||
                            a.state == engine::military::OperationalState::Retreating) &&
                           (a.move_eta_time > a.move_start_time);
    if (a.domain == engine::military::UnitDomain::Naval) {
        if (!is_moving && !a.has_naval_hold_pos && a.naval_node_id < naval_slot.size()) {
            slot = naval_slot[a.naval_node_id]++;
        }
    } else if (a.location_province < app.world.provinces.size() && !is_moving && !a.has_road_hold_pos) {
        slot = prov_slot[a.location_province]++;
    }
    int sx = 0, sy = 0;
    app.camera.world_to_screen(wx, wy, sx, sy);
    const bool is_nav_icon = (a.domain == engine::military::UnitDomain::Naval);
    const bool road_pin = (!is_nav_icon && (a.has_road_hold_pos || is_moving));
    out_sx_local = sx - 12 + (slot % 3) * 26 - (slot > 0 ? 12 : 0);
    out_sy_local = kTopBarHeight + sy - (road_pin ? 27 : (is_nav_icon ? 12 : 18)) - (slot / 3) * 26;
}

// --- Niebla de Guerra (visión directa + aliados + frontera + reconocimiento/espionaje + radio de ejércitos) ---

inline bool fog_prov_is_visible(
    const IronFrontApp& app,
    std::uint16_t pid,
    std::uint8_t min_level = 1U) noexcept {
    if (!app.filter_fog) return true;
    if (pid >= app.fog_prov_visible.size()) return false;
    return app.fog_prov_visible[pid] >= min_level;
}

inline bool is_army_visible_to_player(
    const IronFrontApp& app,
    const engine::military::Army& a,
    bool* out_identified = nullptr) noexcept {
    if (out_identified != nullptr) *out_identified = true;
    if (!app.filter_fog) return true;
    const std::uint8_t pnat = active_player_nation(app);
    const auto& dip = app.ai.diplomacy();
    if (a.owner_nation == pnat || dip.shares_vision(pnat, a.owner_nation)) {
        return true;
    }

    bool identified = false;
    bool detected = app.mil.is_army_detected_by_nation(a.id, pnat, &identified);
    if (!detected || !identified) {
        const std::size_t nc = app.world.nations.size();
        for (std::size_t ni = 0U; ni < nc; ++ni) {
            const auto ally = static_cast<std::uint8_t>(ni);
            if (ally == pnat || !dip.shares_vision(pnat, ally)) continue;
            bool ally_id = false;
            if (app.mil.is_army_detected_by_nation(a.id, ally, &ally_id)) {
                detected = true;
                if (ally_id) identified = true;
                if (identified) break;
            }
        }
    }

    // Submarinos solos conservan sigilo estricto salvo detección ASW/patrulla/combate.
    bool sub_only = (a.domain == engine::military::UnitDomain::Naval) && !a.units.empty();
    if (sub_only) {
        for (const auto& ug : a.units) {
            if (ug.quantity > 0 && ug.type != engine::military::UnitType::Submarine) {
                sub_only = false;
                break;
            }
        }
    }
    if (!sub_only && !detected && a.domain != engine::military::UnitDomain::Naval &&
        a.location_province < app.fog_prov_visible.size()) {
        const std::uint8_t fv = app.fog_prov_visible[a.location_province];
        if (fv >= 2U) {
            detected = true;
            identified = true;
        } else if (fv == 1U) {
            detected = true;
            identified = false;
        }
    }
    if (out_identified != nullptr) *out_identified = identified;
    return detected;
}

inline void update_fog_of_war(
    IronFrontApp& app,
    engine::simulation::WorldTime sim_now) noexcept {
    const std::size_t p_count = app.world.provinces.size();
    const int w = app.world.width;
    const int h = app.world.height;
    if (p_count == 0U || w <= 0 || h <= 0 || app.world.province_map.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
        app.fog_prov_visible.clear();
        return;
    }

    const std::uint8_t pnat = active_player_nation(app);
    const auto& dip = app.ai.diplomacy();
    std::uint64_t sig = 1469598103934665603ULL;
    auto mix_u64 = [&](std::uint64_t v) noexcept {
        sig ^= v;
        sig *= 1099511628211ULL;
    };
    mix_u64(static_cast<std::uint64_t>(pnat));
    mix_u64(static_cast<std::uint64_t>(app.filter_fog ? 1U : 0U));
    for (std::size_t pid = 0U; pid < p_count; ++pid) {
        mix_u64(static_cast<std::uint64_t>(app.world.provinces[pid].nation_id));
    }
    for (std::size_t ni = 0U; ni < app.world.nations.size(); ++ni) {
        if (dip.shares_vision(pnat, static_cast<std::uint8_t>(ni))) {
            mix_u64(static_cast<std::uint64_t>(0xA1100U + ni));
        }
    }
    const std::uint32_t now_real_ms = SDL_GetTicks();
    const bool first_build = (app.last_fog_sim_time < 0);
    const bool forced_rebuild = first_build || app.fog_dirty ||
                                (app.last_fog_nation != pnat) ||
                                (app.last_fog_prov_count != p_count);
    // Limitar reconstrucciones de niebla en tiempo real (evita subir 480x245 cada fotograma a 2x/3x+).
    if (!forced_rebuild && static_cast<std::uint32_t>(now_real_ms - app.last_fog_real_ms) < 180U) {
        return;
    }

    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        if (a.owner_nation == pnat || dip.shares_vision(pnat, a.owner_nation)) {
            float ax = 0.0f, ay = 0.0f;
            app.mil.army_world_position(a, sim_now, ax, ay);
            mix_u64(static_cast<std::uint64_t>(a.id));
            // Agrupación espacial gruesa (celda de 16 px) para no invalidar caché ante micro-movimientos.
            mix_u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(ax) >> 4));
            mix_u64(static_cast<std::uint64_t>(static_cast<std::int64_t>(ay) >> 4));
        }
    }

    if (!forced_rebuild && app.last_fog_state_hash == sig) {
        app.last_fog_real_ms = now_real_ms;
        return;
    }

    app.fog_prov_visible.assign(p_count, 0U);
    if (!app.filter_fog) {
        std::fill(app.fog_prov_visible.begin(), app.fog_prov_visible.end(), 2U);
        app.fog_dirty = false;
        app.last_fog_nation = pnat;
        app.last_fog_prov_count = p_count;
        app.last_fog_state_hash = sig;
        app.last_fog_sim_time = sim_now;
        return;
    }

    // 1. Provincias propias y con visión compartida (aliados/vasallos/tratados).
    for (std::size_t pid = 0U; pid < p_count; ++pid) {
        const std::uint8_t owner = app.world.provinces[pid].nation_id;
        if (owner == pnat || dip.shares_vision(pnat, owner)) {
            app.fog_prov_visible[pid] = 2U;
        }
    }

    // 2. Provincias ocupadas por ejércitos propios o aliados.
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        if (a.owner_nation != pnat && !dip.shares_vision(pnat, a.owner_nation)) continue;
        if (a.domain != engine::military::UnitDomain::Naval && a.location_province < p_count) {
            app.fog_prov_visible[a.location_province] = 2U;
        }
    }

    // 3. Reconocimiento fronterizo (1 salto adyacente) e inteligencia/agentes/globos activos.
    const auto& intel = app.ai.intelligence();
    for (std::size_t pid = 0U; pid < p_count; ++pid) {
        if (app.fog_prov_visible[pid] >= 2U) {
            for (const auto& nb : app.world.provinces[pid].neighbors) {
                if (nb.province_id < p_count && app.fog_prov_visible[nb.province_id] < 1U) {
                    app.fog_prov_visible[nb.province_id] = 1U;
                }
            }
        }
        if (app.fog_prov_visible[pid] < 1U) {
            if (const auto* pi = intel.province_intel(pnat, static_cast<std::uint16_t>(pid))) {
                if (pi->confidence_pct >= 70) {
                    app.fog_prov_visible[pid] = 1U;
                }
            }
        }
    }

    // 4. Construir máscara de niebla en resolución mitad (480x245) con suavizado lineal.
    constexpr int fw = IronFrontApp::kFogWidth;
    constexpr int fh = IronFrontApp::kFogHeight;
    const std::size_t ftotal = static_cast<std::size_t>(fw) * static_cast<std::size_t>(fh);
    if (app.fog_mask_a.size() != ftotal) app.fog_mask_a.assign(ftotal, 255U);
    if (app.fog_mask_b.size() != ftotal) app.fog_mask_b.assign(ftotal, 255U);
    if (app.fog_pixels.size() != ftotal) app.fog_pixels.assign(ftotal, 0U);

    for (int fy = 0; fy < fh; ++fy) {
        const int wy = std::min(h - 1, fy * 2);
        const std::size_t wrow = static_cast<std::size_t>(wy) * static_cast<std::size_t>(w);
        const std::size_t frow = static_cast<std::size_t>(fy) * static_cast<std::size_t>(fw);
        for (int fx = 0; fx < fw; ++fx) {
            const int wx = std::min(w - 1, fx * 2);
            const std::uint16_t pid = app.world.province_map[wrow + static_cast<std::size_t>(wx)];
            std::uint8_t fog_v = 255U;
            if (pid != engine::world::kNoProvince && pid < p_count) {
                const std::uint8_t vis = app.fog_prov_visible[pid];
                fog_v = (vis >= 2U) ? 0U : ((vis == 1U) ? 76U : 255U);
            }
            app.fog_mask_a[frow + static_cast<std::size_t>(fx)] = fog_v;
        }
    }

    auto carve_circle = [&](float wx_c, float wy_c, float radius_world, std::uint8_t center_fog) noexcept {
        const float hcx = wx_c * 0.5f;
        const float hcy = wy_c * 0.5f;
        const float hr = std::max(4.0f, radius_world * 0.5f);
        const float hr2 = hr * hr;
        const float inner_r = hr * 0.62f;
        const float inner_r2 = inner_r * inner_r;
        const float span_inv = 1.0f / (hr * 0.38f);
        const float fog_span = 255.0f - static_cast<float>(center_fog);
        const int x0 = std::max(0, static_cast<int>(std::floor(hcx - hr)));
        const int x1 = std::min(fw - 1, static_cast<int>(std::ceil(hcx + hr)));
        const int y0 = std::max(0, static_cast<int>(std::floor(hcy - hr)));
        const int y1 = std::min(fh - 1, static_cast<int>(std::ceil(hcy + hr)));
        for (int fy = y0; fy <= y1; ++fy) {
            const float dy = static_cast<float>(fy) - hcy;
            const float dy2 = dy * dy;
            const std::size_t frow = static_cast<std::size_t>(fy) * static_cast<std::size_t>(fw);
            for (int fx = x0; fx <= x1; ++fx) {
                const float dx = static_cast<float>(fx) - hcx;
                const float d2 = dx * dx + dy2;
                if (d2 >= hr2) continue;
                std::uint8_t& dst = app.fog_mask_a[frow + static_cast<std::size_t>(fx)];
                if (dst <= center_fog) continue;
                if (d2 <= inner_r2) {
                    dst = center_fog;
                } else {
                    const float v_f = static_cast<float>(center_fog) + fog_span * ((std::sqrt(d2) - inner_r) * span_inv);
                    const std::uint8_t v = static_cast<std::uint8_t>(std::clamp(static_cast<int>(v_f + 0.5f), 0, 255));
                    if (v < dst) dst = v;
                }
            }
        }
    };

    // Iluminar aguas costeras próximas a puertos y costas propias/aliadas.
    for (std::size_t pid = 0U; pid < p_count; ++pid) {
        if (app.fog_prov_visible[pid] < 2U) continue;
        const auto& wp = app.world.provinces[pid];
        const auto* inf = app.mil.province_infrastructure(wp.id);
        const bool has_harbor = (inf != nullptr && inf->has_harbor) ||
                                (app.pm.building_level(wp.id, engine::province::BuildingType::Harbor) > 0U);
        if (wp.is_coastal || has_harbor) {
            carve_circle(wp.center_x, wp.center_y, has_harbor ? 34.0f : 22.0f, 38U);
        }
    }

    // Recortar halos circulares suaves alrededor de ejércitos, flotas y globos/aviones aliados.
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        if (a.owner_nation != pnat && !dip.shares_vision(pnat, a.owner_nation)) continue;
        float ax = 0.0f, ay = 0.0f;
        app.mil.army_world_position(a, sim_now, ax, ay);
        float r_px = 28.0f;
        const float r_km = app.mil.army_view_range_km(a.id);
        if (app.mil.geo_scale().is_bound_to_projection() && r_km > 0.0f) {
            r_px = std::clamp(app.mil.geo_scale().km_to_map_px(r_km), 20.0f, 68.0f);
        } else if (a.domain == engine::military::UnitDomain::Air) {
            r_px = 46.0f;
        } else if (a.domain == engine::military::UnitDomain::Naval) {
            r_px = 36.0f;
        }
        carve_circle(ax, ay, r_px, 0U);
    }

    // Difuminado separable rápido (radio 2 en half-res) para transiciones cartográficas suaves.
    constexpr int kR = 2;
    for (int fy = 0; fy < fh; ++fy) {
        const std::size_t frow = static_cast<std::size_t>(fy) * static_cast<std::size_t>(fw);
        for (int fx = 0; fx < fw; ++fx) {
            int sum = 0;
            int cnt = 0;
            const int x0 = std::max(0, fx - kR);
            const int x1 = std::min(fw - 1, fx + kR);
            for (int x = x0; x <= x1; ++x) {
                sum += static_cast<int>(app.fog_mask_a[frow + static_cast<std::size_t>(x)]);
                ++cnt;
            }
            app.fog_mask_b[frow + static_cast<std::size_t>(fx)] = static_cast<std::uint8_t>(sum / cnt);
        }
    }
    for (int fy = 0; fy < fh; ++fy) {
        const int y0 = std::max(0, fy - kR);
        const int y1 = std::min(fh - 1, fy + kR);
        const std::size_t frow = static_cast<std::size_t>(fy) * static_cast<std::size_t>(fw);
        for (int fx = 0; fx < fw; ++fx) {
            int sum = 0;
            int cnt = 0;
            for (int y = y0; y <= y1; ++y) {
                sum += static_cast<int>(app.fog_mask_b[static_cast<std::size_t>(y) * static_cast<std::size_t>(fw) + static_cast<std::size_t>(fx)]);
                ++cnt;
            }
            const std::uint8_t m = static_cast<std::uint8_t>(sum / cnt);
            const std::uint8_t alpha = static_cast<std::uint8_t>((static_cast<int>(m) * 144) / 255);
            app.fog_pixels[frow + static_cast<std::size_t>(fx)] =
                engine::graphics::pack_rgba32(engine::graphics::Color{12U, 18U, 28U, alpha});
        }
    }

    if (app.fog_texture != nullptr) {
        SDL_UpdateTexture(app.fog_texture, nullptr, app.fog_pixels.data(), fw * 4);
    }
    app.fog_dirty = false;
    app.last_fog_nation = pnat;
    app.last_fog_prov_count = p_count;
    app.last_fog_state_hash = sig;
    app.last_fog_sim_time = sim_now;
    app.last_fog_real_ms = now_real_ms;
}

void rebuild_lod4_clusters(
    IronFrontApp& app,
    engine::simulation::WorldTime sim_now) noexcept {
    app.scratch_prov_slot.assign(app.world.provinces.size(), 0);
    app.scratch_naval_slot.assign(app.mil.naval_graph().nodes().size(), 0);
    auto& prov_slot = app.scratch_prov_slot;
    auto& naval_slot = app.scratch_naval_slot;
    app.scratch_lod4_inputs.clear();
    if (app.scratch_lod4_inputs.capacity() < app.mil.armies().size()) {
        app.scratch_lod4_inputs.reserve(app.mil.armies().size());
    }
    auto& inputs = app.scratch_lod4_inputs;
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        bool identified = false;
        if (!is_army_visible_to_player(app, a, &identified)) continue;
        if (a.domain != engine::military::UnitDomain::Naval &&
            a.location_province >= app.world.provinces.size()) {
            continue;
        }
        int px = 0;
        int py = 0;
        compute_army_screen_pos(app, a, prov_slot, naval_slot, sim_now, px, py);
        engine::runtime::LodArmyInput in;
        in.army_id = a.id;
        in.owner_nation = a.owner_nation;
        in.domain = a.domain;
        in.strongest_type = engine::runtime::strongest_unit_type(a);
        in.screen_x = px + 12;
        in.screen_y = py + 12;
        in.unit_count = a.total_quantity();
        in.embarked_count = a.is_carrying_troops() ? a.embarked_unit_count() : 0;
        in.selected = (a.id == app.selected_army_id) ||
                      (std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), a.id) !=
                       app.multi_sel_armies.end());
        in.in_combat = (a.state == engine::military::OperationalState::InCombat) || a.bombard_active;
        in.moving = (a.state == engine::military::OperationalState::InTransit) ||
                    (a.state == engine::military::OperationalState::Retreating);
        in.forced_march = a.forced_march;
        inputs.push_back(in);
    }
    engine::runtime::build_continental_army_clusters(inputs, 20, app.lod4_clusters);
}

// ============================================================================
// Harness de captura de rendimiento (IF_CAPTURE_DIR): herramienta de desarrollo
// para medir el renderizado con cientos/miles de unidades en campañas largas
// y capturar los 12 niveles de zoom. No se ejecuta sin la variable de entorno.
// ============================================================================

bool write_bmp_from_argb32(const char* path, const void* pixels, int pitch, int w, int h) noexcept {
    std::FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return false;
    const std::int64_t img_bytes = static_cast<std::int64_t>(w) * h * 4;
    const std::int64_t file_bytes = 54 + img_bytes;
    auto w16 = [&](std::uint16_t v) { std::fwrite(&v, 2, 1, f); };
    auto w32 = [&](std::uint32_t v) { std::fwrite(&v, 4, 1, f); };
    std::fwrite("BM", 1, 2, f);
    w32(static_cast<std::uint32_t>(file_bytes));
    w16(0);
    w16(0);
    w32(54);
    w32(40);
    w32(static_cast<std::uint32_t>(w));
    w32(static_cast<std::uint32_t>(h)); // positivo = bottom-up
    w16(1);
    w16(32);
    w32(0);
    w32(static_cast<std::uint32_t>(img_bytes));
    w32(2835);
    w32(2835);
    w32(0);
    w32(0);
    const auto* rows = static_cast<const std::uint8_t*>(pixels);
    for (int y = h - 1; y >= 0; --y) {
        std::fwrite(rows + static_cast<std::size_t>(y) * static_cast<std::size_t>(pitch), static_cast<std::size_t>(w) * 4, 1, f);
    }
    const bool ok = std::fclose(f) == 0;
    return ok;
}

void capture_setup_once(IronFrontApp& app) noexcept {
    const char* dir_env = std::getenv("IF_CAPTURE_DIR");
    if (dir_env == nullptr || dir_env[0] == '\0') {
        app.capture_stage = 3; // desactivado (nunca vuelve a intentar)
        return;
    }
    app.capture_dir = dir_env;
    const char* frames_env = std::getenv("IF_CAPTURE_FRAMES");
    app.capture_frames_per_zoom = (frames_env != nullptr) ? std::max(1, std::atoi(frames_env)) : 6;
    int days = 120;
    if (const char* days_env = std::getenv("IF_CAPTURE_DAYS")) {
        days = std::max(1, std::atoi(days_env));
    }

    app.show_main_menu = false;
    app.show_scenario_panel = false;
    app.spectator_mode = true;
    app.filter_fog = false; // ver todas las unidades (objetivo: máximo de sprites en pantalla)
    close_all_overlays(app);
    for (std::size_t i = 0; i < app.world.nations.size(); ++i) {
        app.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(i), true);
    }

    const auto t0 = SDL_GetTicks();
    for (int step = 0; step < days * 4; ++step) { // pasos de 6 h (misma cadencia que telemetry_match)
        app.sim.advance_by_seconds(engine::simulation::kSecondsPerHour * 6);
    }
    const std::uint32_t advance_ms = SDL_GetTicks() - t0;

    std::size_t alive = 0;
    std::int64_t units = 0;
    std::vector<std::size_t> per_prov(app.world.provinces.size(), 0);
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        ++alive;
        units += a.total_quantity();
        if (a.domain != engine::military::UnitDomain::Naval && a.location_province < per_prov.size()) {
            ++per_prov[a.location_province];
        }
    }
    std::uint16_t focus_pid = engine::world::kNoProvince;
    std::size_t focus_count = 0;
    for (std::size_t pid = 0; pid < per_prov.size(); ++pid) {
        if (per_prov[pid] > focus_count) {
            focus_count = per_prov[pid];
            focus_pid = static_cast<std::uint16_t>(pid);
        }
    }
    float fx = static_cast<float>(app.world.width) * 0.5f;
    float fy = static_cast<float>(app.world.height) * 0.5f;
    if (focus_pid != engine::world::kNoProvince) {
        fx = app.world.provinces[focus_pid].center_x;
        fy = app.world.provinces[focus_pid].center_y;
    }
    app.camera.set_position(fx, fy);
    app.camera.set_zoom(1);
    app.map_dirty = true;
    rebuild_lod4_clusters(app, app.sim.current_time());

    char header[512];
    std::snprintf(header, sizeof(header),
                  "IronFront render capture harness\n"
                  "days_advanced=%d advance_ms=%u\n"
                  "armies_alive=%zu armies_in_vector=%zu units_alive=%lld provinces=%zu nations=%zu\n"
                  "focus_province=%u armies_there=%zu focus=(%.0f,%.0f) filter_fog=off spectator=on lod4_clusters=%zu\n"
                  "zoom lod avg_ms_per_frame frames samples\n",
                  days, advance_ms, alive, app.mil.armies().size(),
                  static_cast<long long>(units), app.world.provinces.size(),
                  app.world.nations.size(), static_cast<unsigned>(focus_pid), focus_count, fx, fy,
                  app.lod4_clusters.size());
    app.capture_report = header;
    if (!app.lod4_clusters.empty()) {
        char cline[256];
        const auto& c0 = app.lod4_clusters.front();
        std::snprintf(cline, sizeof(cline), "cluster0 center=(%d,%d) armies=%zu cam=(%.0f,%.0f,z%d) vp=(%d,%d)\n",
                      c0.center_x, c0.center_y, c0.army_ids.size(),
                      app.camera.x(), app.camera.y(), app.camera.zoom(),
                      app.camera.viewport_width(), app.camera.viewport_height());
        app.capture_report += cline;
        std::fprintf(stderr, "[capture] %s", cline);
    }
    std::fprintf(stderr, "[capture] %s", header);
    app.capture_stage = 2;
    app.capture_zoom = 1;
    app.capture_frames_at_zoom = 0;
    app.capture_ms_accum = 0.0;
}

// Tras SDL_RenderPresent: acumula tiempos, captura BMP al completar las muestras
// de cada zoom y avanza al siguiente. Devuelve true cuando debe terminar el bucle.
bool capture_after_present(IronFrontApp& app) noexcept {
    if (app.capture_stage != 2) return false;
    const double ms = static_cast<double>(SDL_GetPerformanceCounter() - app.capture_frame_start) * 1000.0 /
                      static_cast<double>(std::max<std::uint64_t>(1, SDL_GetPerformanceFrequency()));
    app.capture_ms_accum += ms;
    ++app.capture_frames_at_zoom;
    if (app.capture_frames_at_zoom < app.capture_frames_per_zoom) return false;

    const double avg = app.capture_ms_accum / std::max(1, app.capture_frames_at_zoom);
    char line[256];
    std::snprintf(line, sizeof(line), "%d lod%d %.3f %d %.1f clusters=%zu\n", app.capture_zoom,
                  static_cast<int>(engine::runtime::lod_for_zoom(app.capture_zoom)), avg,
                  app.capture_frames_at_zoom, (avg > 0.0) ? (1000.0 / avg) : 0.0,
                  app.lod4_clusters.size());
    app.capture_report += line;
    std::fprintf(stderr, "[capture] zoom=%d lod=%d avg_ms=%.3f frames=%d\n", app.capture_zoom,
                 static_cast<int>(engine::runtime::lod_for_zoom(app.capture_zoom)), avg,
                 app.capture_frames_at_zoom);

    int rw = 0, rh = 0;
    SDL_GetRendererOutputSize(app.renderer, &rw, &rh);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(std::max(0, rw)) * static_cast<std::size_t>(std::max(0, rh)) * 4, 0);
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/zoom_%02d.bmp", app.capture_dir.c_str(), app.capture_zoom);
    if (rw > 0 && rh > 0 && SDL_RenderReadPixels(app.renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), rw * 4) == 0) {
        if (!write_bmp_from_argb32(path, pixels.data(), rw * 4, rw, rh)) {
            std::fprintf(stderr, "[capture] ERROR escribiendo %s\n", path);
        }
    } else {
        std::fprintf(stderr, "[capture] ERROR ReadPixels en zoom %d\n", app.capture_zoom);
    }

    ++app.capture_zoom;
    app.capture_frames_at_zoom = 0;
    app.capture_ms_accum = 0.0;
    if (app.capture_zoom > 12) {
        char bline[256];
        std::snprintf(bline, sizeof(bline),
                      "batch_geometry=%d batch_ops_last_frame=%zu batch_calls_last_frame=%d renderer_software=%d\n",
                      app.unit_batch.geometry_active() ? 1 : 0, app.unit_batch.last_flush_ops(),
                      app.unit_batch.last_flush_calls(), app.software_renderer ? 1 : 0);
        app.capture_report += bline;
        std::snprintf(path, sizeof(path), "%s/perf_report.txt", app.capture_dir.c_str());
        if (std::FILE* f = std::fopen(path, "wb")) {
            std::fwrite(app.capture_report.data(), 1, app.capture_report.size(), f);
            std::fclose(f);
        }
        std::fprintf(stderr, "[capture] terminado; informe en %s\n", path);
        app.capture_stage = 3;
        app.quit = true;
        return true;
    }
    app.camera.set_zoom(app.capture_zoom);
    app.map_dirty = true;
    if (app.capture_zoom == 1) {
        rebuild_lod4_clusters(app, app.sim.current_time());
    }
    return false;
}

void open_province_city_view(IronFrontApp& app, std::uint16_t pid) noexcept {
    if (pid >= app.world.provinces.size()) {
        if (app.selected_nation < app.world.nations.size() &&
            !app.world.nations[app.selected_nation].provinces.empty()) {
            pid = app.world.nations[app.selected_nation].provinces[0];
        } else if (!app.world.provinces.empty()) {
            pid = 0;
        } else {
            return;
        }
    }
    app.render_opts.selected_province = pid;
    if (is_devtools_enabled()) {
        app.selected_nation = app.world.provinces[pid].nation_id;
    } else {
        app.selected_nation = app.player_nation_id;
    }
    app.prov_ui.screen = engine::runtime::ScreenMode::ProvinceCity;
    app.prov_ui.selected_parcel = 0;
    app.prov_ui.hovered_parcel = 0xFFU;
    app.prov_ui.iso_cam.zoom = 1;
    app.prov_ui.iso_cam.pan_x = 0.0f;
    app.prov_ui.iso_cam.pan_y = 0.0f;
    app.prov_ui.build_list_page = 0;
    close_all_overlays(app);
    app.map_dirty = true;
}

bool diplomatic_province_transfer_cb(
    void* ctx,
    std::uint16_t province_id,
    std::uint8_t from_nation,
    std::uint8_t to_nation,
    engine::simulation::WorldTime now) noexcept {
    if (ctx == nullptr) return false;
    auto* app = static_cast<IronFrontApp*>(ctx);
    if (province_id >= app->world.provinces.size()) return false;
    if (from_nation >= app->world.nations.size() || to_nation >= app->world.nations.size()) return false;
    auto& wp = app->world.provinces[province_id];
    if (wp.nation_id != from_nation) return false;
    auto& old_list = app->world.nations[from_nation].provinces;
    old_list.erase(std::remove(old_list.begin(), old_list.end(), province_id), old_list.end());
    wp.nation_id = to_nation;
    app->world.nations[to_nation].provinces.push_back(province_id);
    app->econ.transfer_province_owner(province_id, to_nation, now);
    app->map_dirty = true;
    return true;
}

void market_embargo_sync_cb(
    void* ctx,
    std::uint8_t source,
    std::uint8_t target,
    bool active) noexcept {
    if (ctx == nullptr) return;
    auto* app = static_cast<IronFrontApp*>(ctx);
    app->ai.diplomacy().set_trade_embargo(source, target, active, 0, "actualizado desde comercio internacional");
}

void init_simulation_and_economy(
    IronFrontApp& app,
    bool balanced_virgin_start = false) noexcept {
    engine::simulation::SimulationConfig sim_cfg = {};
    const bool is_1920 = (app.mode == engine::geo::WorldGenerationMode::RealWorld) &&
                         (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    if (is_1920) {
        sim_cfg.start_date = engine::simulation::WorldDate{1920, 1, 1, 0, 0, 0};
        sim_cfg.rng_seed = 19200101ULL;
    } else if (app.mode == engine::geo::WorldGenerationMode::RealWorld) {
        const engine::geo::RealScenarioPeriod* p = active_real_period(app);
        if (p != nullptr) {
            sim_cfg.start_date = engine::simulation::WorldDate{
                p->effective_start_year(), p->start_month, p->start_day, 0, 0, 0};
        } else {
            sim_cfg.start_date = engine::simulation::WorldDate{1908, 1, 1, 0, 0, 0};
        }
        sim_cfg.rng_seed = 19081914ULL;
    } else {
        sim_cfg.start_date = engine::simulation::WorldDate{1900, 1, 1, 0, 0, 0};
        sim_cfg.rng_seed = 19081914ULL;
    }
    sim_cfg.time_scale = kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second;
    sim_cfg.start_paused = true;
    sim_cfg.enable_calendar_markers = true;
    sim_cfg.initial_event_capacity = 256U;
    // Presupuesto por fotograma para CPU mononúcleo (1.6 GHz): mantiene FPS fluidos a 2x/3x+.
    sim_cfg.max_events_per_update = 128U;
    sim_cfg.max_update_budget_ms = 7U;
    app.sim.initialize(sim_cfg);
    app.sim.scheduler().clear();
    app.test_event_counter = 0;

    engine::core::Error econ_err = engine::core::Error::ok();
    if (app.mode == engine::geo::WorldGenerationMode::RealWorld) {
        const engine::geo::RealScenarioPeriod* p = active_real_period(app);
        if (p != nullptr) {
            econ_err = engine::geo::initialize_real_world_economy(
                *p, app.real_ctx, app.world, app.econ_scale, app.sim, app.econ);
        }
    } else {
        engine::economy::EconomyConfig econ_cfg = {};
        econ_err = app.econ.initialize(app.world, app.sim, econ_cfg);
    }
    if (econ_err) {
        ENGINE_LOG_ERROR("econ", "Error al inicializar economía: %s", econ_err.message);
    }

    const engine::geo::RealScenarioPeriod* mp =
        (app.mode == engine::geo::WorldGenerationMode::RealWorld) ? active_real_period(app) : nullptr;
    const engine::geo::RealMapContext* mc =
        (app.mode == engine::geo::WorldGenerationMode::RealWorld) ? &app.real_ctx : nullptr;
    const engine::core::Error mil_err = app.mil.initialize(
        app.world,
        app.sim,
        app.econ,
        engine::military::make_default_military_config(),
        mp,
        mc,
        !balanced_virgin_start);
    if (mil_err) {
        ENGINE_LOG_ERROR("mil", "Error al inicializar sistema militar: %s", mil_err.message);
    } else if (balanced_virgin_start) {
        // Modo equilibrado (provincias vírgenes): todas las naciones vivas salen con idéntica
        // guarnición básica de infantería, sin tanques/artillería/aviones/flotas preasignados.
        for (std::size_t bal_ni = 0U; bal_ni < app.world.nations.size(); ++bal_ni) {
            const auto& bal_n = app.world.nations[bal_ni];
            if (bal_n.provinces.empty()) continue;
            std::uint16_t spawn_pid = bal_n.provinces.front();
            if (bal_n.anchor_province_id < app.world.provinces.size() &&
                app.world.provinces[bal_n.anchor_province_id].nation_id == static_cast<std::uint8_t>(bal_ni)) {
                spawn_pid = bal_n.anchor_province_id;
            }
            std::uint32_t bal_aid = engine::military::kInvalidMilitaryId;
            app.mil.spawn_units_direct(
                static_cast<std::uint8_t>(bal_ni),
                spawn_pid,
                engine::military::UnitType::Infantry,
                6,
                &bal_aid,
                "Guarnición Base");
        }
        app.mil.sync_all_nation_upkeep();
    }

    engine::ai::AIConfig ai_cfg = {};
    const engine::core::Error ai_err = app.ai.initialize(
        app.world, app.sim, app.econ, app.mil, ai_cfg, app.ai_all_auto ? 0xFFU : 0U);
    if (ai_err) {
        ENGINE_LOG_ERROR("ai", "Error al inicializar IA: %s", ai_err.message);
    } else {
        app.ai.doctrine().load_from_file("data/doctrina_iron_front.json");
        app.ai.diplomacy().attach_province_transfer_callback(&diplomatic_province_transfer_cb, &app);
        if (!balanced_virgin_start && app.mode == engine::geo::WorldGenerationMode::RealWorld) {
            if (is_1920) {
                engine::politics::apply_1920_initial_diplomacy(app.ai.diplomacy(), app.world);
            } else {
                app.ai.diplomacy().apply_historical_1908_diplomacy();
            }
        }
    }
    app.ai_page = 0;
    app.ai_dip_subview = 0;
    app.ai_selected_proposal_id = 0;
    app.ai_dip_status.clear();
    app.ai_target_nation = (app.world.nations.size() > 1U) ? 1U : 0U;

    const engine::province::ProvinceConfig pcfg = {};
    const engine::core::Error pm_err = app.pm.initialize(
        app.world, app.sim, app.econ, app.mil,
        &app.ai.diplomacy(), &app.ai.intelligence(), mc, pcfg, mp);
    if (pm_err) {
        ENGINE_LOG_ERROR("prov", "Error al inicializar gestión provincial: %s", pm_err.message);
    } else {
        app.ai.attach_province_manager(&app.pm);
    }
    app.mil.set_province_morale_query(
        [](void* ctx, std::uint16_t province_id) noexcept -> std::int32_t {
            const auto* self = static_cast<const IronFrontApp*>(ctx);
            if (self == nullptr) return 80;
            const auto* ps = self->pm.province_state(province_id);
            return (ps != nullptr) ? ps->morale : 80;
        },
        &app);

    // Unificación explícita de escala geográfica real para milicia y provincias.
    {
        engine::geo::GeoScaleEngine unified_scale;
        if (app.mode == engine::geo::WorldGenerationMode::RealWorld &&
            app.real_ctx.projection.pixels_per_deg > 1e-4f) {
            unified_scale.bind_projection(
                app.real_ctx.projection,
                engine::geo::MapScaleProfile::Europe10P);
        } else {
            unified_scale.bind_reference_scale(
                engine::geo::GeoScaleEngine::kDefaultReferenceKmPerPx,
                engine::geo::MapScaleProfile::Europe10P);
        }
        app.mil.set_geo_scale(unified_scale);
        app.pm.set_geo_scale(unified_scale);
    }

    app.mil.set_recon_callback(
        [](void* ctx, std::uint8_t observer_nation, std::uint16_t province_id,
           std::uint8_t /*owner_nation*/, std::int32_t /*unit_count*/,
           std::int32_t /*estimated_strength*/, engine::simulation::WorldTime /*now*/) noexcept {
            auto* self = static_cast<IronFrontApp*>(ctx);
            if (self == nullptr) return;
            self->ai.intelligence().inject_recon_report(observer_nation, province_id, 88);
        },
        &app);
    app.mil.set_airbase_predicate(
        [](void* ctx, std::uint16_t province_id) noexcept -> bool {
            const auto* self = static_cast<const IronFrontApp*>(ctx);
            if (self == nullptr) return false;
            return self->pm.building_level(province_id, engine::province::BuildingType::Aerodrome) > 0U;
        },
        &app);
    app.mil.set_nation_eliminated_callback(
        [](void* ctx, std::uint8_t defeated_nation, std::uint8_t victor_nation,
           std::uint16_t last_province_id, engine::simulation::WorldTime now) noexcept {
            auto* self = static_cast<IronFrontApp*>(ctx);
            if (self == nullptr) return;
            self->ai.on_nation_eliminated(defeated_nation, victor_nation, now);
            self->market.on_nation_eliminated(defeated_nation, now);
            self->map_dirty = true;
            self->newspaper.collect_events_now(now);
            self->last_news_collect_time = now;

            const std::string def_name = (defeated_nation < self->world.nations.size())
                ? self->world.nations[defeated_nation].name : std::string("Nación");
            const std::string vic_name = (victor_nation < self->world.nations.size())
                ? self->world.nations[victor_nation].name : std::string("Vencedor");
            const std::uint8_t pnat = active_player_nation(*self);

            if (!self->spectator_mode) {
                if (victor_nation == pnat) {
                    if (const auto* pending = self->mil.pending_conflict_defeat_for(victor_nation)) {
                        self->pending_defeat_modal_id = pending->defeat_id;
                        self->defeat_modal_keep_flags.assign(pending->spoils.size(), true);
                        self->defeat_modal_scroll = 0;
                        self->defeat_modal_status.clear();
                    } else if (!self->mil.conflict_defeats().empty()) {
                        const auto& latest = self->mil.conflict_defeats().back();
                        if (latest.defeated_nation == defeated_nation && latest.victor_nation == victor_nation) {
                            self->pending_defeat_modal_id = latest.defeat_id;
                            self->defeat_modal_keep_flags.clear();
                            self->defeat_modal_scroll = 0;
                            self->defeat_modal_status.clear();
                        }
                    }
                    self->feedback.push(
                        engine::runtime::FeedbackLifecycle::Completed,
                        engine::runtime::FeedbackTone::Success,
                        engine::runtime::FeedbackCategory::Military,
                        "¡Victoria total en el conflicto!",
                        def_name + " ha sido derrotada y anexionada por completo.",
                        engine::runtime::AudioEventKind::TerritoryConquered,
                        "Revisa el botín naval/aéreo y la gestión de provincias ocupadas.",
                        "", last_province_id, true);
                } else if (defeated_nation == pnat) {
                    self->feedback.push(
                        engine::runtime::FeedbackLifecycle::Completed,
                        engine::runtime::FeedbackTone::Critical,
                        engine::runtime::FeedbackCategory::Alert,
                        "Nación eliminada",
                        "Has perdido tu última provincia ante " + vic_name + ".",
                        engine::runtime::AudioEventKind::TerritoryLost,
                        "", "", last_province_id, true);
                } else {
                    self->feedback.push(
                        engine::runtime::FeedbackLifecycle::Completed,
                        engine::runtime::FeedbackTone::Info,
                        engine::runtime::FeedbackCategory::Newspaper,
                        "Nación eliminada",
                        def_name + " ha caído ante " + vic_name + ".",
                        engine::runtime::AudioEventKind::NewspaperEvent,
                        "", "", last_province_id, false);
                }
            }
        },
        &app);
    sync_player_nation_to_military(app);
    app.pending_defeat_modal_id = engine::military::kInvalidMilitaryId;
    app.defeat_modal_keep_flags.clear();
    app.defeat_modal_scroll = 0;
    app.defeat_modal_status.clear();

    const bool is_1908_rw = !balanced_virgin_start && !is_1920 &&
                            (app.mode == engine::geo::WorldGenerationMode::RealWorld);
    const engine::core::Error pol_err = app.politics.initialize(
        app.world, app.sim, app.econ, app.mil, app.ai.diplomacy(),
        &app.pm, app.selected_nation, is_1908_rw);
    if (pol_err) {
        ENGINE_LOG_ERROR("politics", "Error al inicializar política histórica: %s", pol_err.message);
    } else if (is_1920) {
        engine::politics::apply_1920_initial_politics(app.politics, app.world);
        engine::politics::apply_1920_spanish_flu_and_collapse(
            app.world, app.econ, app.pm, balanced_virgin_start);
    }
    app.his_page = 0;
    app.his_status.clear();

    const engine::core::Error vic_err = app.victory.initialize(
        app.world, app.sim, app.econ, app.mil, app.ai.diplomacy(),
        &app.ai.intelligence(), &app.pm, &app.politics, app.selected_nation);
    if (vic_err) {
        ENGINE_LOG_ERROR("victory", "Error al inicializar coaliciones y victoria: %s", vic_err.message);
    }
    app.vic_end_modal_dismissed = false;
    app.vic_page = 0;
    app.vic_status.clear();
    app.ai.attach_victory_system(&app.victory);

    const engine::core::Error news_err = app.newspaper.initialize(
        app.world, app.sim, &app.econ, &app.mil, &app.ai.diplomacy(),
        &app.ai.intelligence(), &app.pm, &app.politics, &app.victory, app.selected_nation);
    if (news_err) {
        ENGINE_LOG_ERROR("newspaper", "Error al inicializar periódico diario: %s", news_err.message);
    }
    ensure_notification_preferences_loaded(app);
    app.newspaper.set_notification_preferences(app.saved_notif_prefs);
    app.news_ui = engine::runtime::NewspaperUiState{};
    app.last_news_collect_time = -1;
    app.sea_trade_routes.clear();
    app.last_sea_route_ag_count = 0U;
    app.last_sea_route_blk_count = 0U;
    app.last_sea_route_rebuild_t = -1;
    app.last_blockade_sync_t = -1;

    app.ai_int_status.clear();
    app.ai_int_agent_index = 0;

    std::vector<std::string> market_names;
    market_names.reserve(app.world.nations.size());
    for (const auto& wn : app.world.nations) {
        market_names.push_back(wn.name);
    }
    engine::economy::MarketConfig mcfg = {};
    mcfg.all_outmap_independent = is_1920;
    const engine::core::Error mkt_err = app.market.initialize(
        app.econ, app.sim, mcfg, &app.ai.diplomacy(), &market_names);
    if (mkt_err) {
        ENGINE_LOG_ERROR("market", "Error al inicializar comercio internacional: %s", mkt_err.message);
    } else {
        app.ai.attach_world_market(&app.market);
        app.market.set_diplomacy_mut(&app.ai.diplomacy());
        app.market.set_geography(&app.world, &app.pm);
        app.market.set_ai_trader_predicate(&market_ai_trader_predicate, &app.ai);
        app.market.set_embargo_sync_callback(&market_embargo_sync_cb, &app);
        app.market.set_physical_blockade_tracking(true);
        app.newspaper.set_world_market(&app.market);
        app.last_seen_news_id = app.newspaper.all_articles().empty()
            ? 0U
            : app.newspaper.all_articles().back().article_id;
        const auto mctx = make_market_ui_ctx(app);
        engine::runtime::sync_market_ui_defaults(app.market_ui, mctx);
    }

    app.prov_ui.selected_parcel = 0;
    app.prov_ui.hovered_parcel = 0xFFU;
    app.prov_ui.list_page = 0;

    app.mil_target_mode = MilTargetMode::None;
    app.selected_army_id = engine::military::kInvalidMilitaryId;
    app.mil_log_page = 0;
    app.bombard_fx.clear();
    app.last_seen_battle_id = (app.mil.battle_report_count() > 0 && app.mil.recent_battle(0) != nullptr)
                                  ? app.mil.recent_battle(0)->battle_id
                                  : 0U;
    for (const auto& a : app.mil.armies()) {
        if (a.is_alive()) {
            app.selected_army_id = a.id;
            app.render_opts.selected_province = a.location_province;
            app.selected_nation = a.owner_nation;
            break;
        }
    }

    bool has_active_sel = false;
    if (app.selected_nation < app.world.nations.size() && !app.world.nations[app.selected_nation].provinces.empty()) {
        has_active_sel = true;
    }
    if (!has_active_sel) {
        for (std::size_t i = 0; i < app.world.nations.size(); ++i) {
            if (!app.world.nations[i].provinces.empty()) {
                app.selected_nation = static_cast<std::uint8_t>(i);
                break;
            }
        }
    }
}

void schedule_dev_probe_event(IronFrontApp& app) noexcept {
    ++app.test_event_counter;
    const std::int64_t delay_hours = 1 + static_cast<std::int64_t>(app.sim.rng().next_bounded(18U));
    const std::int64_t delay_mins = static_cast<std::int64_t>(app.sim.rng().next_bounded(4U) * 15U);
    char label[24];
    std::snprintf(label, sizeof(label), "SONDA #%d", app.test_event_counter);
    app.sim.schedule_in(
        delay_hours * engine::simulation::kSecondsPerHour + delay_mins * engine::simulation::kSecondsPerMinute,
        engine::simulation::EventType::DiagnosticProbe,
        engine::simulation::kSystemSubsystemId,
        static_cast<std::int32_t>(app.sim.rng().next_bounded(50U)),
        static_cast<std::uint64_t>(app.test_event_counter),
        delay_hours,
        label);
}

// Definida más abajo junto al batcher de unidades; se usa al (re)cargar escenario.
void rebuild_unit_sprite_atlas(IronFrontApp& app) noexcept;

void cycle_sim_speed(IronFrontApp& app) noexcept {
    app.speed_preset_index = (app.speed_preset_index + 1) % kSpeedPresetCount;
    app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
}

void set_map_zoom(IronFrontApp& app, int new_zoom) noexcept {
    const int clamped = std::clamp(new_zoom, engine::runtime::kMinMapZoom, engine::runtime::kMaxMapZoom);
    const int prev_zoom = app.camera.zoom();
    if (clamped == prev_zoom) return;
    app.camera.set_zoom(clamped);
    const bool prev_lod4 = (engine::runtime::lod_for_zoom(prev_zoom) == engine::runtime::LodLevel::Lod4_Continental);
    const bool next_lod4 = (engine::runtime::lod_for_zoom(clamped) == engine::runtime::LodLevel::Lod4_Continental);
    if (prev_lod4 != next_lod4) {
        app.map_dirty = true;
        if (next_lod4) {
            // Los clústeres continentales se calculan en píxeles de pantalla: al
            // entrar en LOD4 hay que reconstruirlos con la cámara actual.
            rebuild_lod4_clusters(app, app.sim.current_time());
        }
    }
    const float half_vw = (static_cast<float>(kLogicalWidth) * 0.5f) / static_cast<float>(clamped);
    const float half_vh = (static_cast<float>(kMapViewHeight) * 0.5f) / static_cast<float>(clamped);
    app.camera.clamp_to_bounds(
        half_vw,
        half_vh,
        static_cast<float>(kMapWidth) - half_vw,
        static_cast<float>(kMapHeight) - half_vh);
}

void reset_camera(IronFrontApp& app) noexcept {
    app.camera.set_viewport(kLogicalWidth, kMapViewHeight);
    app.camera.set_zoom(engine::runtime::kMinMapZoom);
    app.lod_zoom_smooth = static_cast<float>(engine::runtime::kMinMapZoom);
    app.camera.set_position(static_cast<float>(kMapWidth) * 0.5f, static_cast<float>(kMapHeight) * 0.5f);
    app.map_dirty = true;
}

std::uint64_t compute_world_ownership_hash(const engine::world::WorldMap& world) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    h ^= static_cast<std::uint64_t>(world.width) * 1099511628211ULL;
    h ^= static_cast<std::uint64_t>(world.height) * 0x9E3779B97F4A7C15ULL;
    h ^= static_cast<std::uint64_t>(world.nations.size()) << 17U;
    h ^= static_cast<std::uint64_t>(world.provinces.size()) << 33U;
    for (const auto& p : world.provinces) {
        h ^= static_cast<std::uint64_t>(p.nation_id) + 0x9E3779B9U;
        h *= 1099511628211ULL;
    }
    return h;
}

void ensure_hoi4_labels_ready(IronFrontApp& app) noexcept {
    const std::uint64_t cur_hash = compute_world_ownership_hash(app.world);
    if (!app.hoi4_labels_ready || cur_hash != app.hoi4_labels_hash ||
        app.hoi4_labels.size() != app.world.nations.size()) {
        engine::runtime::compute_hoi4_country_labels(app.world, app.hoi4_labels);
        app.hoi4_labels_hash = cur_hash;
        app.hoi4_labels_ready = true;
    }
}

bool upload_baked_map(IronFrontApp& app) noexcept {
    if (app.renderer == nullptr || app.map_texture == nullptr) {
        return false;
    }
    const bool is_lod4 = (engine::runtime::lod_for_zoom(app.camera.zoom()) == engine::runtime::LodLevel::Lod4_Continental);
    engine::core::Error err = engine::core::Error::ok();
    app.map_vp_active = false;
    if (app.mode == engine::geo::WorldGenerationMode::RealWorld) {
        engine::geo::RealMapLayerOptions eff_layers = app.real_layers;
        if (is_lod4) {
            eff_layers.lod4_clean_political = true;
            eff_layers.show_regional_borders = false;
            eff_layers.show_rivers = false;
            eff_layers.show_cities = false;
            eff_layers.show_resources = false;
        }
        err = engine::geo::bake_real_world_map_buffer(
            app.world,
            app.real_ctx,
            eff_layers,
            app.render_opts.hovered_province,
            app.render_opts.selected_province,
            app.baked_pixels);
    } else {
        engine::world::MapRenderOptions eff_opts = app.render_opts;
        if (is_lod4) {
            eff_opts.show_provincial_borders = false;
        }
        err = engine::world::stage_bake_map_buffer(app.world, eff_opts, app.baked_pixels);
    }
    if (err) {
        ENGINE_LOG_ERROR("mundo", "Error al hornear el mapa: %s", err.message);
        return false;
    }
    const int pitch = kMapWidth * 4;
    if (SDL_UpdateTexture(app.map_texture, nullptr, app.baked_pixels.data(), pitch) != 0) {
        ENGINE_LOG_ERROR("gfx", "Error en SDL_UpdateTexture: %s", SDL_GetError());
        return false;
    }
    app.last_baked_lod4 = is_lod4;
    app.map_dirty = false;
    return true;
}

bool load_real_scenario(
    IronFrontApp& app,
    std::int32_t year,
    engine::geo::AdminDetailLevel level,
    bool balanced_virgin_start = false) noexcept {
    if (!app.real_pack_loaded) {
        ENGINE_LOG_ERROR("geo", "No hay paquete geográfico real cargado");
        return false;
    }
    const engine::geo::RealScenarioPeriod* p = app.real_pack.find_period(year);
    if (p == nullptr) {
        p = &app.real_pack.periods[0];
    }
    if (!p->supports_level(level)) {
        level = p->default_level;
    }

    app.mode = engine::geo::WorldGenerationMode::RealWorld;
    app.real_year = p->year;
    app.real_detail = level;
    app.draft_mode = engine::geo::WorldGenerationMode::RealWorld;
    app.draft_year = p->year;
    app.draft_detail = level;

    const engine::core::Error err = engine::geo::build_real_world_map(
        *p,
        level,
        app.real_layers.use_original_geometry,
        kMapWidth,
        kMapHeight,
        app.world,
        app.real_ctx);
    if (err) {
        ENGINE_LOG_ERROR("geo", "Error al proyectar escenario real: %s", err.message);
        return false;
    }

    const bool is_1920 = (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    if (is_1920) {
        engine::politics::apply_1920_remap_to_world(app.world, app.real_ctx);
    }
    engine::runtime::sync_global_flag_override(&app.world, is_1920);
    if (app.renderer != nullptr && app.micro_badge_atlas.ready()) {
        if (is_1920) {
            std::vector<std::uint8_t> def_ids;
            def_ids.reserve(app.world.nations.size());
            for (std::size_t ni = 0U; ni < app.world.nations.size(); ++ni) {
                const auto* def = engine::politics::find_1920_def_by_name(app.world.nations[ni].name);
                def_ids.push_back((def != nullptr) ? def->id : static_cast<std::uint8_t>(ni));
            }
            app.micro_badge_atlas.rebuild_mini_flags_1920(app.renderer, def_ids);
        } else {
            app.micro_badge_atlas.rebuild_mini_flags_1908(app.renderer);
        }
    }

    app.render_opts.hovered_province = engine::world::kNoProvince;
    app.render_opts.selected_province = engine::world::kNoProvince;
    app.player_nation_id = 0;
    app.selected_nation = 0;
    app.info_page = 0;
    app.map_dirty = true;
    app.unit_sprite_cache.clear();
    rebuild_unit_sprite_atlas(app);
    app.lod4_clusters.clear();
    reset_camera(app);
    init_simulation_and_economy(app, balanced_virgin_start);

    ENGINE_LOG_INFO(
        "geo",
        "Modo mundo real activo | escenario=%s | nivel=%s | regiones=%zu | ciudades=%zu | ríos=%zu | recursos=%zu",
        p->title_es.c_str(),
        engine::geo::detail_level_name_es(level),
        app.world.provinces.size(),
        app.real_ctx.cities.size(),
        app.real_ctx.rivers.size(),
        app.real_ctx.resources.size());
    return upload_baked_map(app);
}

bool regenerate_world(IronFrontApp& app, std::uint64_t seed) noexcept {
    app.mode = engine::geo::WorldGenerationMode::Procedural;
    app.draft_mode = engine::geo::WorldGenerationMode::Procedural;
    app.current_seed = seed;
    engine::world::GenerationParams params = {};
    params.seed = seed;
    params.width = kMapWidth;
    params.height = kMapHeight;
    params.target_provinces = 40;

    const engine::core::Error err = engine::world::generate_world(params, app.world);
    if (err) {
        ENGINE_LOG_ERROR("mundo", "Falló la generación para semilla %llu: %s",
                         static_cast<unsigned long long>(seed), err.message);
        return false;
    }

    app.render_opts.hovered_province = engine::world::kNoProvince;
    app.render_opts.selected_province = engine::world::kNoProvince;
    app.player_nation_id = 0;
    app.selected_nation = 0;
    app.info_page = 0;
    app.map_dirty = true;
    app.unit_sprite_cache.clear();
    rebuild_unit_sprite_atlas(app);
    app.lod4_clusters.clear();
    reset_camera(app);
    init_simulation_and_economy(app);
    return upload_baked_map(app);
}

void logical_to_map_coords(const IronFrontApp& app, int lx, int ly, int& out_mx, int& out_my) noexcept {
    float wx = 0.0f;
    float wy = 0.0f;
    app.camera.screen_to_world(lx, ly - kTopBarHeight, wx, wy);
    out_mx = static_cast<int>(std::floor(wx));
    out_my = static_cast<int>(std::floor(wy));
}

void apply_strategic_left_single_click(
    IronFrontApp& app,
    int lx,
    int ly,
    std::uint8_t clicks) noexcept {
    int mx = 0;
    int my = 0;
    logical_to_map_coords(app, lx, ly, mx, my);
    const std::uint16_t pid = app.world.province_at(mx, my);

    // Seleccionar CUALQUIER ejército o agrupación continental visible (LOD 0..4)
    // preservando la selección exacta incluso en vista continental agrupada.
    std::uint32_t clicked_army = engine::military::kInvalidMilitaryId;
    const bool multi_mod = app.ctrl_held || app.shift_held;
    if (app.filter_armies) {
        const auto sim_now = app.sim.current_time();
        const engine::runtime::LodLevel cur_lod = engine::runtime::lod_for_zoom(app.camera.zoom());
        if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
            rebuild_lod4_clusters(app, sim_now);
            const engine::runtime::ContinentalArmyCluster* best_cl = nullptr;
            int best_d2 = 20 * 20;
            for (const auto& cl : app.lod4_clusters) {
                if (lx >= cl.center_x - 11 && lx <= cl.center_x + 28 &&
                    ly >= cl.center_y - 11 && ly <= cl.center_y + 13) {
                    const int dx = lx - cl.center_x;
                    const int dy = ly - cl.center_y;
                    const int d2 = dx * dx + dy * dy;
                    if (d2 <= best_d2 || best_cl == nullptr) {
                        best_d2 = d2;
                        best_cl = &cl;
                    }
                }
            }
            if (best_cl != nullptr && !best_cl->army_ids.empty()) {
                if (best_cl->army_ids.size() == 1U) {
                    clicked_army = best_cl->army_ids[0];
                } else if (best_cl->owner_nation == active_player_nation(app) || is_devtools_enabled() || app.spectator_mode) {
                    app.multi_sel_provs.clear();
                    if (!multi_mod) {
                        app.multi_sel_armies.clear();
                    } else if (app.ctx_focus_army && app.multi_sel_armies.empty() &&
                               app.selected_army_id != engine::military::kInvalidMilitaryId) {
                        if (const auto* prev = app.mil.find_army(app.selected_army_id)) {
                            if (prev->is_alive() &&
                                (prev->owner_nation == active_player_nation(app) || is_devtools_enabled() || app.spectator_mode)) {
                                app.multi_sel_armies.push_back(prev->id);
                            }
                        }
                    }
                    for (std::uint32_t aid : best_cl->army_ids) {
                        if (std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), aid) ==
                            app.multi_sel_armies.end()) {
                            app.multi_sel_armies.push_back(aid);
                        }
                    }
                    app.selected_army_id = best_cl->army_ids[0];
                    app.ctx_focus_army = !app.multi_sel_armies.empty();
                    app.selected_nation = (is_devtools_enabled() || app.spectator_mode) ? best_cl->owner_nation : app.player_nation_id;
                    if (app.spectator_mode) app.spectator_panel_open = true;
                    if (app.render_opts.selected_province != engine::world::kNoProvince) {
                        app.render_opts.selected_province = engine::world::kNoProvince;
                        app.map_dirty = true;
                    }
                    app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                    return;
                } else {
                    clicked_army = best_cl->army_ids[0];
                }
            }
        } else {
            std::vector<int> prov_slot(app.world.provinces.size(), 0);
            std::vector<int> naval_slot(app.mil.naval_graph().nodes().size(), 0);
            int best_d2 = 18 * 18;
            for (const auto& a : app.mil.armies()) {
                if (!a.is_alive()) continue;
                if (!is_army_visible_to_player(app, a)) continue;
                if (a.domain != engine::military::UnitDomain::Naval &&
                    a.location_province >= app.world.provinces.size()) {
                    continue;
                }
                int px = 0;
                int py = 0;
                compute_army_screen_pos(app, a, prov_slot, naval_slot, sim_now, px, py);
                // Caja generosa sobre ficha 24x24 y etiqueta de cantidad
                if (lx >= px - 2 && lx <= px + 36 && ly >= py - 2 && ly <= py + 26) {
                    const int cx_a = px + 12;
                    const int cy_a = py + 12;
                    const int d2 = (lx - cx_a) * (lx - cx_a) + (ly - cy_a) * (ly - cy_a);
                    if (d2 <= best_d2 || clicked_army == engine::military::kInvalidMilitaryId) {
                        best_d2 = d2;
                        clicked_army = a.id;
                    }
                }
            }
        }
    }

    if (clicked_army != engine::military::kInvalidMilitaryId) {
        if (multi_mod) {
            if (const auto* cs = app.mil.find_army(clicked_army)) {
                if (cs->owner_nation == active_player_nation(app) || is_devtools_enabled() || app.spectator_mode) {
                    app.multi_sel_provs.clear();
                    // Si ya había un ejército enfocado único, incluirlo primero
                    if (app.ctx_focus_army && app.multi_sel_armies.empty() &&
                        app.selected_army_id != engine::military::kInvalidMilitaryId &&
                        app.selected_army_id != clicked_army) {
                        if (const auto* prev = app.mil.find_army(app.selected_army_id)) {
                            if (prev->is_alive() && (prev->owner_nation == active_player_nation(app) || is_devtools_enabled() || app.spectator_mode)) {
                                app.multi_sel_armies.push_back(prev->id);
                            }
                        }
                    }
                    auto it = std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), clicked_army);
                    if (it != app.multi_sel_armies.end()) app.multi_sel_armies.erase(it);
                    else app.multi_sel_armies.push_back(clicked_army);
                    app.selected_army_id = app.multi_sel_armies.empty()
                        ? clicked_army : app.multi_sel_armies.back();
                    app.ctx_focus_army = !app.multi_sel_armies.empty();
                    return;
                }
            }
        } else {
            app.multi_sel_armies.clear();
            app.multi_sel_provs.clear();
        }
        app.selected_army_id = clicked_army;
        app.ctx_focus_army = true;
        if (const auto* cs = app.mil.find_army(clicked_army)) {
            if (is_devtools_enabled() || app.spectator_mode) app.selected_nation = cs->owner_nation;
            else app.selected_nation = app.player_nation_id;
            if (app.spectator_mode) app.spectator_panel_open = true;
            if (app.render_opts.selected_province != engine::world::kNoProvince) {
                app.render_opts.selected_province = engine::world::kNoProvince;
                app.map_dirty = true;
            }
        }
        if (clicks >= 2U && app.mil_target_mode == MilTargetMode::None) {
            open_screen_exclusive(app, engine::runtime::ScreenMode::ArmyDetails);
        }
        return;
    }

    if (pid != engine::world::kNoProvince && app.ctrl_held) {
        if (app.world.provinces[pid].nation_id == active_player_nation(app)) {
            app.multi_sel_armies.clear();
            auto it = std::find(app.multi_sel_provs.begin(), app.multi_sel_provs.end(), pid);
            if (it != app.multi_sel_provs.end()) app.multi_sel_provs.erase(it);
            else app.multi_sel_provs.push_back(pid);
            app.render_opts.selected_province = pid;
            app.ctx_focus_army = false;
            app.map_dirty = true;
            return;
        }
    } else {
        app.multi_sel_armies.clear();
        app.multi_sel_provs.clear();
    }

    if (pid != app.render_opts.selected_province) {
        app.render_opts.selected_province = pid;
        app.info_page = 0;
        app.map_dirty = true;
    }
    if (pid != engine::world::kNoProvince && pid < app.world.provinces.size()) {
        if (is_devtools_enabled() || app.spectator_mode) {
            app.selected_nation = app.world.provinces[pid].nation_id;
            if (app.spectator_mode) app.spectator_panel_open = true;
        } else {
            app.selected_nation = app.player_nation_id;
        }
        app.ctx_focus_army = false;
        app.selected_army_id = engine::military::kInvalidMilitaryId;
        if (clicks >= 2U && app.mil_target_mode == MilTargetMode::None) {
            open_province_city_view(app, pid);
        }
    }
}

void apply_display_scale(IronFrontApp& app) noexcept {
    if (app.renderer == nullptr) return;
    if (app.display_scale_pref == 1) {
        SDL_RenderSetLogicalSize(app.renderer, 0, 0);
        SDL_RenderSetIntegerScale(app.renderer, SDL_FALSE);
    } else {
        SDL_RenderSetLogicalSize(app.renderer, kLogicalWidth, kLogicalHeight);
        SDL_RenderSetIntegerScale(app.renderer, SDL_FALSE);
    }
}

[[maybe_unused]] void cycle_real_year(IronFrontApp& app) noexcept {
    if (!kEnableLegacyModesAndScenarios) return;
    if (!app.real_pack_loaded || app.real_pack.periods.empty()) return;
    std::size_t idx = 0;
    for (std::size_t i = 0; i < app.real_pack.periods.size(); ++i) {
        if (app.real_pack.periods[i].year == app.real_year) {
            idx = (i + 1U) % app.real_pack.periods.size();
            break;
        }
    }
    const auto& next_p = app.real_pack.periods[idx];
    load_real_scenario(app, next_p.year, next_p.default_level);
}

std::uint64_t fnv1a_bytes(const std::vector<std::uint8_t>& buf) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (const std::uint8_t b : buf) {
        h ^= static_cast<std::uint64_t>(b);
        h *= 1099511628211ULL;
    }
    return h;
}

bool quick_save_scenario(IronFrontApp& app) noexcept {
    if (app.mode != engine::geo::WorldGenerationMode::RealWorld) return false;
    const auto* period = active_real_period(app);
    if (period == nullptr) return false;

    engine::geo::ScenarioSaveData sd;
    sd.version = engine::geo::kScenarioSaveCurrentVersion;
    const bool is_1920_save = (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    sd.scenario_code = is_1920_save ? "WORLD_IN_FLAMES_1920" : period->code;
    sd.scenario_year = is_1920_save ? 1920 : period->year;
    sd.detail_level = app.real_detail;
    sd.start_date = is_1920_save
        ? engine::simulation::WorldDate{1920, 1, 1, 0, 0, 0}
        : engine::simulation::WorldDate{
            period->effective_start_year(), period->start_month, period->start_day, 0, 0, 0};
    sd.current_world_time = app.sim.current_time();
    sd.selected_nation = app.selected_nation;
    sd.selected_province = app.render_opts.selected_province;
    sd.geopack_crc32 = app.real_pack.payload_crc32;
    sd.sim_events_processed = app.sim.events_processed();
    sd.sim_tick_count = app.sim.tick_count();
    sd.sim_state_checksum = app.sim.state_checksum();
    sd.sim_rng_state = app.sim.rng().get_state().state;
    sd.provinces.reserve(app.world.provinces.size());
    for (const auto& prov : app.world.provinces) {
        engine::geo::SavedProvinceRecord rec;
        rec.world_province_id = prov.id;
        rec.nation_id = prov.nation_id;
        if (const auto* bind = app.real_ctx.find_binding(prov.id)) {
            rec.source_region_id = bind->source_region_id;
            rec.quality_category = bind->quality_category;
            rec.political_status = bind->political_status;
            rec.is_auxiliary = bind->is_auxiliary;
        }
        sd.provinces.push_back(rec);
    }
    // Bloque v2 de compatibilidad + bloques binarios completos v3.
    app.pm.export_save_state(sd);
    const bool exported_all =
        app.sim.export_binary(sd.sim_blob) &&
        app.econ.export_binary(sd.econ_blob) &&
        app.mil.export_binary(sd.mil_blob) &&
        app.pm.export_binary(sd.prov_blob) &&
        app.ai.diplomacy().export_binary(sd.diplomacy_blob) &&
        app.ai.intelligence().export_binary(sd.intel_blob) &&
        app.ai.export_binary(sd.ai_blob) &&
        app.market.export_binary(sd.market_blob) &&
        app.politics.export_binary(sd.history_blob) &&
        app.victory.export_binary(sd.victory_blob) &&
        app.newspaper.export_binary(sd.news_blob);
    if (!exported_all) {
        app.save_status_msg = "ERROR SERIALIZANDO ESTADO";
        app.save_status_timer = 3.5;
        return false;
    }

    sd.has_meta = true;
    const std::time_t now_utc = std::time(nullptr);
    sd.meta.save_timestamp_utc = (now_utc > 0) ? static_cast<std::uint64_t>(now_utc) : 0ULL;
    sd.meta.sim_checksum = app.sim.state_checksum();
    sd.meta.econ_checksum = app.econ.compute_checksum();
    sd.meta.mil_checksum = app.mil.compute_checksum();
    sd.meta.prov_checksum = fnv1a_bytes(sd.prov_blob);
    sd.meta.ai_checksum = app.ai.compute_checksum();
    sd.meta.province_count = static_cast<std::uint32_t>(app.world.provinces.size());
    sd.meta.nation_count = static_cast<std::uint32_t>(app.world.nations.size());

    const std::string save_path = engine::platform::get_persistent_save_path(kQuickSavePath);
    const auto err = engine::geo::save_scenario_to_file(save_path.c_str(), sd);
    if (err) {
        app.save_status_msg = "ERROR AL GUARDAR PARTIDA";
        app.save_status_timer = 3.5;
        ENGINE_LOG_ERROR("save", "Error al guardar en '%s': %s", save_path.c_str(),
                         (err.message != nullptr) ? err.message : "desconocido");
        return false;
    }
    ENGINE_LOG_INFO(
        "save",
        "Guardado IFSAV001 v3 en '%s' (%s) | sim=%llu econ=%llu mil=%llu ai=%llu",
        save_path.c_str(),
        engine::platform::get_persistent_storage_backend_name(),
        static_cast<unsigned long long>(sd.meta.sim_checksum),
        static_cast<unsigned long long>(sd.meta.econ_checksum),
        static_cast<unsigned long long>(sd.meta.mil_checksum),
        static_cast<unsigned long long>(sd.meta.ai_checksum));
#if defined(__EMSCRIPTEN__)
    app.save_status_msg = "PARTIDA GUARDADA (F5 · IDBFS)";
#else
    app.save_status_msg = "PARTIDA GUARDADA (F5)";
#endif
    app.save_status_timer = 3.0;
    app.feedback.push(
        engine::runtime::FeedbackLifecycle::Completed,
        engine::runtime::FeedbackTone::Success,
        engine::runtime::FeedbackCategory::System,
        "Partida guardada",
        app.save_status_msg,
        engine::runtime::AudioEventKind::Success);
    return true;
}

bool quick_load_scenario(IronFrontApp& app) noexcept {
#if defined(__EMSCRIPTEN__)
    if (!engine::platform::is_persistent_storage_ready()) {
        app.save_status_msg = "SINCRONIZANDO INDEXEDDB...";
        app.save_status_timer = 2.5;
        return false;
    }
#endif
    const std::string save_path = engine::platform::get_persistent_save_path(kQuickSavePath);
    engine::geo::ScenarioSaveData sd;
    engine::geo::SaveLoadInfo info;
    const auto err = engine::geo::load_scenario_from_file_with_recovery(save_path.c_str(), sd, info);
    if (err) {
        app.save_status_msg = "NO HAY PARTIDA GUARDADA (F9)";
        app.save_status_timer = 3.5;
        ENGINE_LOG_WARN("save", "No se pudo cargar '%s': %s", save_path.c_str(),
                        (err.message != nullptr) ? err.message : "no encontrada");
        return false;
    }

    app.selected_scenario =
        (sd.scenario_year == 1920 || sd.scenario_code == "WORLD_IN_FLAMES_1920")
            ? engine::politics::ScenarioId::WorldInFlames1920
            : engine::politics::ScenarioId::Europe1908;
    if (!load_real_scenario(app, sd.scenario_year, sd.detail_level)) {
        app.save_status_msg = "ERROR AL CARGAR ESCENARIO";
        app.save_status_timer = 3.5;
        return false;
    }

    std::string reason;
    if (!engine::geo::validate_scenario_save(
            sd, app.real_pack.payload_crc32, app.world.provinces.size(), reason)) {
        app.save_status_msg = "GUARDADO INCOMPATIBLE";
        app.save_status_timer = 3.5;
        ENGINE_LOG_ERROR("save", "Validación fallida al cargar '%s': %s", save_path.c_str(), reason.c_str());
        return false;
    }

    // 1. Restaurar pertenencia provincial y listas nacionales.
    for (const auto& rec : sd.provinces) {
        if (rec.world_province_id < app.world.provinces.size() &&
            rec.nation_id < app.world.nations.size()) {
            app.world.provinces[rec.world_province_id].nation_id = rec.nation_id;
        }
    }
    for (auto& nat : app.world.nations) {
        nat.provinces.clear();
    }
    for (const auto& prov : app.world.provinces) {
        if (prov.nation_id < app.world.nations.size()) {
            app.world.nations[prov.nation_id].provinces.push_back(prov.id);
        }
    }

    if (sd.has_full_v3_chunks()) {
        // 2. Restaurar subsistemas en orden exacto (sim al final para preservar EventIds exactos).
        const bool ok_all =
            app.econ.import_binary(sd.econ_blob.data(), sd.econ_blob.size()) &&
            app.mil.import_binary(sd.mil_blob.data(), sd.mil_blob.size()) &&
            app.pm.import_binary(sd.prov_blob.data(), sd.prov_blob.size()) &&
            app.ai.diplomacy().import_binary(sd.diplomacy_blob.data(), sd.diplomacy_blob.size()) &&
            app.ai.intelligence().import_binary(sd.intel_blob.data(), sd.intel_blob.size()) &&
            app.ai.import_binary(sd.ai_blob.data(), sd.ai_blob.size()) &&
            (sd.market_blob.empty() || app.market.import_binary(sd.market_blob.data(), sd.market_blob.size())) &&
            (sd.history_blob.empty() || app.politics.import_binary(sd.history_blob.data(), sd.history_blob.size())) &&
            (sd.victory_blob.empty() || app.victory.import_binary(sd.victory_blob.data(), sd.victory_blob.size())) &&
            (sd.news_blob.empty() || app.newspaper.import_binary(sd.news_blob.data(), sd.news_blob.size())) &&
            app.sim.import_binary(sd.sim_blob.data(), sd.sim_blob.size());
        app.last_news_collect_time = app.sim.current_time();
        app.bombard_fx.clear();
        app.last_seen_battle_id = (app.mil.battle_report_count() > 0 && app.mil.recent_battle(0) != nullptr)
                                      ? app.mil.recent_battle(0)->battle_id
                                      : 0U;
        app.ai.diplomacy().attach_economy(&app.econ);
        app.ai.diplomacy().attach_world_mut(&app.world);
        app.ai.diplomacy().attach_province_transfer_callback(&diplomatic_province_transfer_cb, &app);
        app.ai.attach_province_manager(&app.pm);
        app.ai.attach_world_market(&app.market);
        app.ai.attach_victory_system(&app.victory);
        app.market.set_diplomacy_mut(&app.ai.diplomacy());
        app.market.set_geography(&app.world, &app.pm);
        app.market.set_embargo_sync_callback(&market_embargo_sync_cb, &app);
        app.market.set_ai_trader_predicate(&market_ai_trader_predicate, &app.ai);
        app.newspaper.set_world_market(&app.market);
        app.last_seen_news_id = app.newspaper.all_articles().empty()
            ? 0U
            : app.newspaper.all_articles().back().article_id;
        app.ai_selected_proposal_id = 0;
        {
            engine::geo::GeoScaleEngine unified_scale;
            if (app.mode == engine::geo::WorldGenerationMode::RealWorld &&
                app.real_ctx.projection.pixels_per_deg > 1e-4f) {
                unified_scale.bind_projection(
                    app.real_ctx.projection,
                    engine::geo::MapScaleProfile::Europe10P);
            } else {
                unified_scale.bind_reference_scale(
                    engine::geo::GeoScaleEngine::kDefaultReferenceKmPerPx,
                    engine::geo::MapScaleProfile::Europe10P);
            }
            app.mil.set_geo_scale(unified_scale);
            app.pm.set_geo_scale(unified_scale);
        }
        if (!ok_all) {
            app.save_status_msg = "ERROR RESTAURANDO ESTADO";
            app.save_status_timer = 3.5;
            ENGINE_LOG_ERROR("save", "Falló import_binary en uno o más subsistemas al cargar '%s'", save_path.c_str());
            return false;
        }

        if (sd.has_meta) {
            const bool checksum_ok =
                (app.sim.state_checksum() == sd.meta.sim_checksum) &&
                (app.econ.compute_checksum() == sd.meta.econ_checksum) &&
                (app.mil.compute_checksum() == sd.meta.mil_checksum) &&
                (app.ai.compute_checksum() == sd.meta.ai_checksum);
            if (!checksum_ok) {
                ENGINE_LOG_WARN(
                    "save",
                    "Aviso de checksum tras cargar '%s': sim=%llu/%llu econ=%llu/%llu mil=%llu/%llu ai=%llu/%llu",
                    save_path.c_str(),
                    static_cast<unsigned long long>(app.sim.state_checksum()),
                    static_cast<unsigned long long>(sd.meta.sim_checksum),
                    static_cast<unsigned long long>(app.econ.compute_checksum()),
                    static_cast<unsigned long long>(sd.meta.econ_checksum),
                    static_cast<unsigned long long>(app.mil.compute_checksum()),
                    static_cast<unsigned long long>(sd.meta.mil_checksum),
                    static_cast<unsigned long long>(app.ai.compute_checksum()),
                    static_cast<unsigned long long>(sd.meta.ai_checksum));
            }
        }
    } else {
        // Migración compatible para partidas heredadas v1/v2.
        if (sd.current_world_time > app.sim.current_time()) {
            app.sim.advance_to(sd.current_world_time);
        }
        for (const auto& rec : sd.provinces) {
            if (rec.world_province_id < app.world.provinces.size() &&
                rec.nation_id < app.world.nations.size()) {
                app.econ.transfer_province_owner(rec.world_province_id, rec.nation_id, app.sim.current_time());
            }
        }
        app.pm.import_save_state(sd);
    }

    app.player_nation_id = (sd.selected_nation < app.world.nations.size()) ? sd.selected_nation : 0U;
    app.selected_nation = app.player_nation_id;
    sync_player_nation_to_military(app);
    app.politics.set_player_nation(app.player_nation_id);
    open_conflict_defeat_modal_if_pending(app);
    app.multi_sel_provs.clear();
    app.multi_sel_armies.clear();
    app.render_opts.selected_province =
        (sd.selected_province < app.world.provinces.size()) ? sd.selected_province : engine::world::kNoProvince;
    app.map_dirty = true;
    (void)upload_baked_map(app);

    if (info.used_backup) {
        app.save_status_msg = "RECUPERADA DESDE .BAK (F9)";
        ENGINE_LOG_WARN("save", "Recuperación automática desde '%s.bak' (error primario: %s)",
                        save_path.c_str(), info.primary_error.c_str());
    } else if (info.migrated_from_version != 0U) {
        app.save_status_msg = "MIGRADA DESDE v" + std::to_string(info.migrated_from_version) + " (F9)";
        ENGINE_LOG_INFO("save", "Partida migrada desde v%u -> v%u",
                        info.migrated_from_version, engine::geo::kScenarioSaveCurrentVersion);
    } else {
        app.save_status_msg = "PARTIDA CARGADA (F9)";
    }
    app.save_status_timer = 3.5;
    app.feedback.push(
        engine::runtime::FeedbackLifecycle::Completed,
        engine::runtime::FeedbackTone::Success,
        engine::runtime::FeedbackCategory::System,
        "Partida cargada",
        app.save_status_msg,
        engine::runtime::AudioEventKind::Success);
    return true;
}

[[maybe_unused]] void cycle_real_level(IronFrontApp& app) noexcept {
    const auto* p = active_real_period(app);
    if (p == nullptr) return;
    for (int step = 1; step <= 4; ++step) {
        const auto cand = static_cast<engine::geo::AdminDetailLevel>(
            (static_cast<int>(app.real_detail) + step) % 4);
        if (p->supports_level(cand)) {
            load_real_scenario(app, app.real_year, cand);
            return;
        }
    }
}

[[maybe_unused]] bool country_matches_search(const IronFrontApp& app) noexcept {
    if (!app.real_pack_loaded) return false;
    if (app.country_search.empty()) return true;
    const std::string q = ascii_lower(app.country_search);
    return ascii_lower(app.real_pack.country.name_es).find(q) != std::string::npos ||
           ascii_lower(app.real_pack.country.native_name).find(q) != std::string::npos ||
           ascii_lower(app.real_pack.country.iso3).find(q) != std::string::npos;
}

void draw_wrapped_bitmap_text(
    SDL_Renderer* renderer,
    int x,
    int y,
    int max_width_px,
    int line_height,
    const char* text,
    engine::graphics::Color color,
    int scale = 1) noexcept {
    if (renderer == nullptr || text == nullptr || max_width_px <= 12) return;
    const int adv = 6 * scale;
    const int max_chars = std::max(8, max_width_px / adv);
    std::string s(text);
    std::size_t pos = 0;
    int cy = y;
    while (pos < s.size()) {
        // Saltar espacios iniciales
        while (pos < s.size() && s[pos] == ' ') ++pos;
        if (pos >= s.size()) break;
        std::size_t end = pos;
        std::size_t last_space = std::string::npos;
        int glyphs = 0;
        while (end < s.size() && glyphs < max_chars) {
            const char* p = s.c_str() + end;
            const char* prev = p;
            (void)engine::platform::next_utf8_codepoint(p);
            if (*prev == ' ') last_space = end;
            if (*prev == '\n') { last_space = end; break; }
            end = static_cast<std::size_t>(p - s.c_str());
            ++glyphs;
        }
        std::size_t line_end = end;
        if (end < s.size() && s[end] != ' ' && last_space != std::string::npos && last_space > pos) {
            line_end = last_space;
        }
        const std::string line = s.substr(pos, line_end - pos);
        draw_bitmap_text(renderer, x, cy, line.c_str(), color, scale, max_width_px);
        pos = (line_end < s.size() && (s[line_end] == ' ' || s[line_end] == '\n')) ? (line_end + 1U) : line_end;
        cy += line_height;
    }
}

void center_camera_on_nation(IronFrontApp& app, std::uint8_t nation_id) noexcept {
    if (nation_id >= app.world.nations.size()) return;
    const auto& nat = app.world.nations[nation_id];
    float wx = nat.center_x;
    float wy = nat.center_y;
    if (nat.anchor_province_id < app.world.provinces.size()) {
        wx = app.world.provinces[nat.anchor_province_id].center_x;
        wy = app.world.provinces[nat.anchor_province_id].center_y;
        app.render_opts.selected_province = nat.anchor_province_id;
    }
    if (is_devtools_enabled() || app.spectator_mode) {
        app.selected_nation = nation_id;
    } else {
        app.selected_nation = app.player_nation_id;
    }
    if (app.camera.zoom() < 3) {
        app.camera.set_zoom(3);
        app.lod_zoom_smooth = 3.0f;
    }
    app.camera.set_position(wx, wy);
    const float zf = static_cast<float>(std::max(1, app.camera.zoom()));
    const float half_vw = (static_cast<float>(kLogicalWidth) * 0.5f) / zf;
    const float half_vh = (static_cast<float>(kMapViewHeight) * 0.5f) / zf;
    app.camera.clamp_to_bounds(
        half_vw,
        half_vh,
        static_cast<float>(kMapWidth) - half_vw,
        static_cast<float>(kMapHeight) - half_vh);
    app.map_dirty = true;
}

// Geometría del menú principal / asistente de campaña (centrado dentro de 960x540)
constexpr int kMenuW = 860;
constexpr int kMenuH = 504;
constexpr int kMenuX = (kLogicalWidth - kMenuW) / 2;   // 50
constexpr int kMenuY = (kLogicalHeight - kMenuH) / 2;  // 18
constexpr int kWizPerPage = 9;

// Botones Paso 0 (Menú Principal limpio de gran estrategia + selector de escenario 1908/1920)
constexpr HudButton kWiz0BtnScen1908 {kMenuX + 250, kMenuY + 258, 175, 24, "1908: VÍSPERAS"};
constexpr HudButton kWiz0BtnScen1920 {kMenuX + 435, kMenuY + 258, 175, 24, "1920: MUNDO EN LLAMAS"};
constexpr HudButton kWiz0BtnContinue {kMenuX + 250, kMenuY + 288, 360, 28, "CONTINUAR PARTIDA"};
constexpr HudButton kWiz0BtnStart    {kMenuX + 250, kMenuY + 322, 360, 32, "NUEVA CAMPAÑA"};
constexpr HudButton kWiz0BtnSpectate {kMenuX + 250, kMenuY + 360, 360, 28, "MODO ESPECTADOR (IA vs IA)"};
constexpr HudButton kWiz0BtnLoad     {kMenuX + 250, kMenuY + 394, 175, 24, "CARGAR PARTIDA"};
constexpr HudButton kWiz0BtnTutorial {kMenuX + 435, kMenuY + 394, 175, 24, "TUTORIAL Y AYUDA"};
constexpr HudButton kWiz0BtnOptions  {kMenuX + 250, kMenuY + 422, 175, 22, "OPCIONES"};
constexpr HudButton kWiz0BtnBenchmark {kMenuX + 250, kMenuY + 448, 360, 22, "BENCHMARK DEL MOTOR"};
constexpr HudButton kWiz0BtnQuit     {kMenuX + 435, kMenuY + 422, 175, 22, "SALIR"};

// Geometría de la barra y cuadro resumen de Modo Espectador
constexpr HudButton kSpecBtnBadge  {46,  40, 108, 20, "ESPECTADOR · IA"};
constexpr HudButton kSpecBtnToggle {158, 40,  62, 20, "RESUMEN"};
constexpr HudButton kSpecBtnTurbo  {224, 40,  42, 20, "1D/S"};
constexpr HudButton kSpecBtnFog    {270, 40,  74, 20, "NIEBLA:OFF"};
constexpr HudButton kSpecBtnExit   {348, 40,  92, 20, "SALIR ESPECT."};

constexpr int kSpecCardX = 674;
constexpr int kSpecCardY = 66;
constexpr int kSpecCardW = 280;
constexpr int kSpecCardH = 414;
constexpr HudButton kSpecCardPrevNat {kSpecCardX + 202, kSpecCardY + 4, 22, 18, "<"};
constexpr HudButton kSpecCardNextNat {kSpecCardX + 226, kSpecCardY + 4, 22, 18, ">"};
constexpr HudButton kSpecCardClose   {kSpecCardX + 252, kSpecCardY + 4, 22, 18, "X"};
constexpr HudButton kSpecCardCenter  {kSpecCardX + 8,   kSpecCardY + 384, 128, 22, "CENTRAR CAPITAL"};
constexpr HudButton kSpecCardGens    {kSpecCardX + 144, kSpecCardY + 384, 128, 22, "VER GENERALES"};

inline bool point_in_spectator_ui(const IronFrontApp& app, int lx, int ly) noexcept {
    if (!app.spectator_mode || app.show_main_menu || app.show_scenario_panel ||
        app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) {
        return false;
    }
    if (lx >= 46 && lx < 440 && ly >= 40 && ly < 60) {
        return true;
    }
    if (app.spectator_panel_open &&
        lx >= kSpecCardX && lx < (kSpecCardX + kSpecCardW) &&
        ly >= kSpecCardY && ly < (kSpecCardY + kSpecCardH)) {
        return true;
    }
    return false;
}

inline void enter_spectator_mode(IronFrontApp& app) noexcept {
    app.spectator_mode = true;
    app.spectator_panel_open = true;
    app.filter_fog = false;
    app.fog_dirty = true;
    const std::size_t nc = app.world.nations.size();
    for (std::size_t i = 0U; i < nc; ++i) {
        app.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(i), true);
        app.market.set_trade_auto_initiate(static_cast<std::uint8_t>(i), true);
    }
    app.ai_all_auto = true;

    std::uint8_t pick = (app.player_nation_id < nc) ? app.player_nation_id : 0U;
    if (nc > 0U) {
        const auto cur_ev = app.ai.evaluate_nation_metrics(pick);
        if (!cur_ev.alive) {
            for (std::size_t i = 0U; i < nc; ++i) {
                if (app.ai.evaluate_nation_metrics(static_cast<std::uint8_t>(i)).alive) {
                    pick = static_cast<std::uint8_t>(i);
                    break;
                }
            }
        }
    }
    app.selected_nation = pick;
    app.ctx_focus_army = false;
    app.selected_army_id = engine::military::kInvalidMilitaryId;
    app.multi_sel_armies.clear();
    app.multi_sel_provs.clear();
    close_all_overlays(app);
    app.show_main_menu = false;
    app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
    app.wizard_msg.clear();

    if (app.speed_preset_index < 2) {
        app.speed_preset_index = 2; // 1H/S por defecto en espectador
    }
    app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
    app.sim.resume();
    app.show_alerts_popover = false;
    app.pending_defeat_modal_id = engine::military::kInvalidMilitaryId;
    app.vic_end_modal_dismissed = true;
    app.feedback.clear_toasts();
    center_camera_on_nation(app, pick);
    app.map_dirty = true;
}

inline void exit_spectator_mode(IronFrontApp& app, bool open_menu) noexcept {
    app.spectator_mode = false;
    app.ai_all_auto = false;
    if (app.player_nation_id < app.world.nations.size()) {
        app.ai.set_nation_ai_controlled(app.player_nation_id, false);
        app.selected_nation = app.player_nation_id;
    }
    app.filter_fog = true;
    app.fog_dirty = true;
    app.map_dirty = true;
    if (open_menu) {
        close_all_overlays(app);
        app.show_main_menu = true;
        app.wizard_step = 0;
        app.wizard_msg.clear();
    }
    app.feedback.push(
        engine::runtime::FeedbackLifecycle::Executed,
        engine::runtime::FeedbackTone::Info,
        engine::runtime::FeedbackCategory::UI,
        "Modo Espectador finalizado",
        "Control devuelto a tu nación.",
        engine::runtime::AudioEventKind::Select);
}

inline void cycle_spectator_nation(IronFrontApp& app, int dir) noexcept {
    const std::size_t nc = app.world.nations.size();
    if (nc == 0U) return;
    const int step = (dir >= 0) ? 1 : -1;
    std::size_t cur = (app.selected_nation < nc) ? static_cast<std::size_t>(app.selected_nation) : 0U;
    for (std::size_t k = 0U; k < nc; ++k) {
        cur = static_cast<std::size_t>((static_cast<int>(cur) + step + static_cast<int>(nc)) % static_cast<int>(nc));
        const auto nid = static_cast<std::uint8_t>(cur);
        if (app.ai.evaluate_nation_metrics(nid).alive) {
            app.selected_nation = nid;
            app.spectator_panel_open = true;
            app.ctx_focus_army = false;
            app.selected_army_id = engine::military::kInvalidMilitaryId;
            const std::uint16_t cap = app.pm.nation_capital(nid);
            if (cap != engine::world::kNoProvince && cap < app.world.provinces.size()) {
                app.render_opts.selected_province = cap;
                app.map_dirty = true;
            }
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            return;
        }
    }
}

inline bool handle_spectator_hud_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (!point_in_spectator_ui(app, lx, ly)) return false;

    if (point_in_button(lx, ly, kSpecBtnToggle)) {
        app.spectator_panel_open = !app.spectator_panel_open;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kSpecBtnTurbo)) {
        app.speed_preset_index = (app.speed_preset_index == 4) ? 2 : 4;
        app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
        app.sim.resume();
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kSpecBtnFog)) {
        app.filter_fog = !app.filter_fog;
        app.fog_dirty = true;
        app.map_dirty = true;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kSpecBtnExit)) {
        exit_spectator_mode(app, true);
        return true;
    }
    if (point_in_button(lx, ly, kSpecBtnBadge)) {
        app.spectator_panel_open = true;
        return true;
    }
    if (app.spectator_panel_open) {
        if (point_in_button(lx, ly, kSpecCardPrevNat)) {
            cycle_spectator_nation(app, -1);
            return true;
        }
        if (point_in_button(lx, ly, kSpecCardNextNat)) {
            cycle_spectator_nation(app, 1);
            return true;
        }
        if (point_in_button(lx, ly, kSpecCardClose)) {
            app.spectator_panel_open = false;
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            return true;
        }
        if (point_in_button(lx, ly, kSpecCardCenter)) {
            center_camera_on_nation(app, app.selected_nation);
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            return true;
        }
        if (point_in_button(lx, ly, kSpecCardGens)) {
            open_screen_exclusive(app, engine::runtime::ScreenMode::Generals);
            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
            return true;
        }
    }
    return true;
}

void render_spectator_hud_and_summary(const IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.spectator_mode || app.show_main_menu || app.show_scenario_panel ||
        app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) {
        return;
    }
    namespace hud = engine::runtime::hud;
    using engine::graphics::Color;
    SDL_Renderer* r = app.renderer;

    // 1. Tira superior izquierda de control de espectador (x = 46..440, y = 40..60)
    auto draw_sbtn = [&](const HudButton& b, const char* label_override, bool active, bool warn_style, Color fg) {
        const int bx = ox + b.x;
        const int by = oy + b.y;
        const bool hov = (app.mouse_lx >= b.x && app.mouse_lx < b.x + b.w &&
                          app.mouse_ly >= b.y && app.mouse_ly < b.y + b.h);
        hud::draw_button_box(r, bx, by, b.w, b.h,
                             label_override ? label_override : b.label,
                             active, hov, fg, warn_style);
    };

    hud::fill_rc(r, ox + kSpecBtnBadge.x, oy + kSpecBtnBadge.y, kSpecBtnBadge.w, kSpecBtnBadge.h, Color{24, 48, 36, 245});
    hud::draw_rc(r, ox + kSpecBtnBadge.x, oy + kSpecBtnBadge.y, kSpecBtnBadge.w, kSpecBtnBadge.h, hud::kBrass);
    hud::draw_text(r, ox + kSpecBtnBadge.x + 8, oy + kSpecBtnBadge.y + 6, "ESPECTADOR · IA", hud::kBrass, kSpecBtnBadge.w - 12);

    draw_sbtn(kSpecBtnToggle, app.spectator_panel_open ? "OCULTAR" : "RESUMEN", app.spectator_panel_open, false, hud::kCream);
    const bool turbo = (app.speed_preset_index == 4);
    draw_sbtn(kSpecBtnTurbo, turbo ? "1D/S*" : "1D/S", turbo, false, turbo ? hud::kBrass : hud::kCream);
    draw_sbtn(kSpecBtnFog, app.filter_fog ? "NIEBLA:ON" : "NIEBLA:OFF", !app.filter_fog, false,
              app.filter_fog ? hud::kMuted : hud::kCyan);
    draw_sbtn(kSpecBtnExit, "SALIR ESPECT.", false, true, hud::kCream);

    if (!app.spectator_panel_open || app.world.nations.empty()) return;

    // 2. Cuadro resumen del país seleccionado (x = 674..954, y = 66..480)
    const std::size_t nc = app.world.nations.size();
    const std::uint8_t nid = (app.selected_nation < nc) ? app.selected_nation : 0U;
    const auto* na = app.ai.nation_ai(nid);
    const auto ev = app.ai.evaluate_nation_metrics(nid);
    const auto* ne = app.econ.nation_economy(nid);

    const int cx = ox + kSpecCardX;
    const int cy = oy + kSpecCardY;
    hud::draw_panel(r, cx, cy, kSpecCardW, kSpecCardH, true);

    // Cabecera: bandera + nombre + < > X
    hud::fill_rc(r, cx + 1, cy + 1, kSpecCardW - 2, 26, Color{16, 24, 30, 255});
    engine::runtime::draw_flag_for_scenario(
        r, cx + 6, cy + 6, 24, 15, app.world, nid,
        app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    hud::draw_text(r, cx + 34, cy + 9, app.world.nations[nid].name.c_str(), hud::kBrass, 164);
    draw_sbtn(kSpecCardPrevNat, "<", false, false, hud::kBrass);
    draw_sbtn(kSpecCardNextNat, ">", false, false, hud::kBrass);
    draw_sbtn(kSpecCardClose, "X", false, false, hud::kBad);
    hud::fill_rc(r, cx + 1, cy + 27, kSpecCardW - 2, 1, hud::kBorder);

    // Calcular ranking compuesto entre todas las naciones
    int rank = 1;
    int alive_cnt = 0;
    for (std::size_t i = 0U; i < nc; ++i) {
        const auto oev = app.ai.evaluate_nation_metrics(static_cast<std::uint8_t>(i));
        if (oev.alive) ++alive_cnt;
        if (static_cast<std::uint8_t>(i) != nid && oev.composite_score > ev.composite_score) {
            ++rank;
        }
    }

    char ln[128];
    const int tx = cx + 8;
    const int mw = kSpecCardW - 16;
    int py = cy + 33;

    // Bloque 1: Perfil IA, Ranking y Estado Fiscal
    const char* pers = (na != nullptr) ? engine::ai::personality_name_es(na->personality.profile()) : "—";
    std::snprintf(ln, sizeof(ln), "IA: %s | #%d/%d (%d pts)",
                  pers, rank, std::max(1, alive_cnt), ev.composite_score);
    hud::draw_text(r, tx, py, ln, hud::kCream, mw);
    py += 12;
    std::snprintf(ln, sizeof(ln), "Fiscal: %s | %s | POP %d%%",
                  engine::ai::fiscal_state_es(ev.fiscal_state),
                  ev.alive ? "VIVA" : "ELIMINADA",
                  ev.global_popularity);
    hud::draw_text(r, tx, py, ln, ev.alive ? hud::kGood : hud::kBad, mw);
    py += 13;
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 2: Territorio y Moral media
    int prov_cnt = 0;
    int morale_sum = 0;
    for (std::size_t pid = 0U; pid < app.world.provinces.size(); ++pid) {
        if (app.world.provinces[pid].nation_id != nid) continue;
        ++prov_cnt;
        if (const auto* ps = app.pm.province_state(static_cast<std::uint16_t>(pid))) {
            morale_sum += ps->morale;
        }
    }
    const int avg_morale = (prov_cnt > 0) ? (morale_sum / prov_cnt) : 0;
    const std::uint16_t cap_pid = app.pm.nation_capital(nid);
    const char* cap_name = (cap_pid != engine::world::kNoProvince && cap_pid < app.world.provinces.size())
                               ? app.world.provinces[cap_pid].name.c_str()
                               : "—";
    std::snprintf(ln, sizeof(ln), "Provs: %d (+%d/-%d) | Cap: %s",
                  prov_cnt, ev.territories_gained, ev.territories_lost, cap_name);
    hud::draw_text(r, tx, py, ln, hud::kBrass, mw);
    py += 12;
    std::snprintf(ln, sizeof(ln), "Moral media: %d%%", avg_morale);
    hud::draw_text(r, tx, py, ln, hud::kMuted, 118);
    const Color mcol = (avg_morale >= 65) ? hud::kGood : (avg_morale >= 40 ? hud::kWarn : hud::kBad);
    hud::draw_bar(r, tx + 116, py + 1, kSpecCardW - 132, 6, avg_morale, mcol);
    py += 13;
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 3: Economía y Recursos clave
    char m_buf[20];
    format_stock_compact(ev.money_stock, m_buf, sizeof(m_buf));
    std::snprintf(ln, sizeof(ln), "Tesoro: %s (%+lld/d) | Obras %d/%d",
                  m_buf, static_cast<long long>(ev.econ_balance),
                  ev.buildings_built, ev.buildings_upgraded);
    hud::draw_text(r, tx, py, ln, (ev.econ_balance >= 0) ? hud::kGood : hud::kWarn, mw);
    py += 12;
    if (ne != nullptr) {
        const engine::economy::ResourceId rids[6] = {
            engine::economy::ResourceId::Grain, engine::economy::ResourceId::Iron, engine::economy::ResourceId::Wood,
            engine::economy::ResourceId::Oil,   engine::economy::ResourceId::Coal, engine::economy::ResourceId::Gas
        };
        const char* rnames[6] = {"GRN", "HIE", "MAD", "PET", "CRB", "GAS"};
        for (int i = 0; i < 6; ++i) {
            const auto& ld = ne->resources[static_cast<std::size_t>(rids[i])];
            char sb[16];
            format_stock_compact(ld.stock, sb, sizeof(sb));
            const bool def = (ld.last_deficit > 0 || ld.consecutive_shortages > 0);
            const int col = i % 3;
            const int row = i / 3;
            std::snprintf(ln, sizeof(ln), "%s:%s", rnames[i], sb);
            hud::draw_text(r, tx + col * 89, py + row * 11, ln, def ? hud::kBad : hud::kCream, 86);
        }
        py += 24;
    } else {
        py += 4;
    }
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 4: Militar y Combates activos
    int land_cnt = 0;
    int nav_cnt = 0;
    int air_cnt = 0;
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive() || a.owner_nation != nid) continue;
        if (a.domain == engine::military::UnitDomain::Naval) ++nav_cnt;
        else if (a.domain == engine::military::UnitDomain::Air) ++air_cnt;
        else ++land_cnt;
    }
    int active_b = 0;
    for (const auto& b : app.mil.active_battles()) {
        if (b.attacker_nation == nid || b.defender_nation == nid) ++active_b;
    }
    const int camp_cnt = (na != nullptr) ? static_cast<int>(na->planner.campaigns().size()) : 0;
    std::snprintf(ln, sizeof(ln), "Uds: %d | Fza: %d | Ej:%d Fl:%d Ai:%d",
                  ev.total_units, ev.total_strength, land_cnt, nav_cnt, air_cnt);
    hud::draw_text(r, tx, py, ln, hud::kCream, mw);
    py += 12;
    std::snprintf(ln, sizeof(ln), "Recl:%d Ret:%d Bat:%d Camp:%d",
                  ev.units_recruited, ev.retreats_ordered, active_b, camp_cnt);
    hud::draw_text(r, tx, py, ln, active_b > 0 ? hud::kWarn : hud::kMuted, mw);
    py += 13;
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 5: Diplomacia e Inteligencia
    int wars = 0;
    int allies = 0;
    int naps = 0;
    const auto& dip = app.ai.diplomacy();
    for (std::size_t i = 0U; i < nc; ++i) {
        const auto other = static_cast<std::uint8_t>(i);
        if (other == nid) continue;
        if (dip.is_at_war(nid, other)) ++wars;
        else if (dip.are_allied(nid, other)) ++allies;
        else if (dip.has_non_aggression(nid, other)) ++naps;
    }
    std::snprintf(ln, sizeof(ln), "Guerras:%d Aliados:%d PNA:%d Esp:%d",
                  wars, allies, naps, ev.espionage_ops_run);
    hud::draw_text(r, tx, py, ln, wars > 0 ? hud::kBad : hud::kCream, mw);
    py += 13;
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 6: Generales / Alto Mando
    int g_dep = 0;
    int g_mob = 0;
    int g_rdy = 0;
    int g_rec = 0;
    std::vector<const engine::military::GeneralState*> notable_gens;
    for (const auto& gs : app.mil.all_generals()) {
        if (gs.owner_nation != nid) continue;
        if (gs.status == engine::military::GeneralStatus::Deployed) {
            ++g_dep;
            notable_gens.push_back(&gs);
        } else if (gs.status == engine::military::GeneralStatus::Mobilizing) {
            ++g_mob;
            notable_gens.push_back(&gs);
        } else if (gs.status == engine::military::GeneralStatus::Ready) {
            ++g_rdy;
        } else if (gs.status == engine::military::GeneralStatus::Recovering) {
            ++g_rec;
        }
    }
    std::snprintf(ln, sizeof(ln), "GENERALES: D %d/%d · M %d · L %d · R %d",
                  g_dep, engine::military::kMaxActiveGeneralsPerNation, g_mob, g_rdy, g_rec);
    hud::draw_text(r, tx, py, ln, hud::kBrass, mw);
    py += 12;
    if (notable_gens.empty()) {
        hud::draw_text(r, tx, py,
                       g_rdy > 0 ? "(Listos en reserva; IA los asignará)" : "(Sin generales desplegados)",
                       hud::kMuted, mw);
        py += 12;
    } else {
        const std::size_t show_g = std::min<std::size_t>(3U, notable_gens.size());
        for (std::size_t gi = 0U; gi < show_g; ++gi) {
            const auto* gs = notable_gens[gi];
            const auto* spec = engine::military::find_general_spec(gs->general_id);
            const char* gname = (spec != nullptr) ? spec->name : "General";
            const char* gspec = (spec != nullptr) ? engine::military::general_specialty_es(spec->specialty) : "Mando";
            char sp3[5] = {};
            std::snprintf(sp3, sizeof(sp3), "%.3s", gspec);
            if (gs->status == engine::military::GeneralStatus::Deployed) {
                int su = 0;
                if (const auto* ga = app.mil.find_army(gs->attached_army_id)) {
                    su = ga->total_quantity();
                }
                std::snprintf(ln, sizeof(ln), "• %s [%s] Nv%d (%du)", gname, sp3, gs->level, su);
                hud::draw_text(r, tx, py, ln, hud::kCyan, mw);
            } else {
                std::snprintf(ln, sizeof(ln), "• %s [%s] Nv%d (Mov.)", gname, sp3, gs->level);
                hud::draw_text(r, tx, py, ln, hud::kWarn, mw);
            }
            py += 11;
        }
    }
    py += 2;
    hud::fill_rc(r, cx + 4, py, kSpecCardW - 8, 1, hud::kBorder);
    py += 5;

    // Bloque 7: Últimas decisiones de la IA
    hud::draw_text(r, tx, py, "DECISIONES RECIENTES DE LA IA:", hud::kBrass, mw);
    py += 12;
    const std::size_t d_total = (na != nullptr) ? na->decisions.count() : 0U;
    if (d_total == 0U) {
        hud::draw_text(r, tx, py, "Esperando primer ciclo IA...", hud::kMuted, mw);
    } else {
        const std::size_t d_show = std::min<std::size_t>(4U, d_total);
        for (std::size_t di = 0U; di < d_show && py + 20 < cy + 378; ++di) {
            const auto* rec = na->decisions.recent(di);
            if (rec == nullptr) continue;
            const bool is_gen = (std::strcmp(rec->category, "Generales") == 0);
            std::snprintf(ln, sizeof(ln), "[%s] %s", rec->category, rec->action_summary);
            hud::draw_text(r, tx, py, ln, is_gen ? hud::kCyan : hud::kCream, mw);
            py += 11;
            if (std::strlen(rec->action_summary) > 36 && py + 14 < cy + 378) {
                hud::draw_text(r, tx + 6, py, rec->action_summary + 36, hud::kMuted, mw - 6);
                py += 11;
            }
        }
    }

    // Botones inferiores
    hud::fill_rc(r, cx + 1, cy + 378, kSpecCardW - 2, 1, hud::kBorder);
    draw_sbtn(kSpecCardCenter, "CENTRAR CAPITAL", false, false, hud::kBrass);
    draw_sbtn(kSpecCardGens, "VER GENERALES", false, false, hud::kCyan);
}

// Botones Paso 1 (Selector de Facción)
constexpr HudButton kWiz1BtnPrevPg   {kMenuX + 22,  kMenuY + 388, 90,  24, "< ANTERIOR"};
constexpr HudButton kWiz1BtnNextPg   {kMenuX + 252, kMenuY + 388, 90,  24, "SIGUIENTE >"};
constexpr HudButton kWiz1BtnBack     {kMenuX + 22,  kMenuY + 428, 140, 32, "< VOLVER"};
constexpr HudButton kWiz1BtnNext     {kMenuX + kMenuW - 222, kMenuY + 428, 200, 32, "CONFIRMAR FACCIÓN >"};

// Botones Paso 2 (Configuración de Escenario y Ventajas)
constexpr HudButton kWizSetupPresetDef  {kMenuX + 22,  kMenuY + 56, 260, 26, "DEFAULT 1908 (HISTÓRICO)"};
constexpr HudButton kWizSetupPresetBal  {kMenuX + 292, kMenuY + 56, 260, 26, "INICIO EQUILIBRADO"};
constexpr HudButton kWizSetupPresetCus  {kMenuX + 562, kMenuY + 56, 276, 26, "PERSONALIZADO"};
constexpr HudButton kWizSetupPrevPg     {kMenuX + 22,  kMenuY + 388, 90,  24, "< ANTERIOR"};
constexpr HudButton kWizSetupNextPg     {kMenuX + 252, kMenuY + 388, 90,  24, "SIGUIENTE >"};
constexpr HudButton kWizSetupResetOne   {kMenuX + 362 + 366, kMenuY + 90 + 12, 96, 24, "RESTAURAR"};
constexpr HudButton kWizSetupBack       {kMenuX + 22,  kMenuY + 428, 140, 32, "< VOLVER"};
constexpr HudButton kWizSetupResetAll   {kMenuX + 350, kMenuY + 428, 160, 32, "RESTAURAR TODO"};
constexpr HudButton kWizSetupNext       {kMenuX + kMenuW - 222, kMenuY + 428, 200, 32, "CONFIRMAR >"};

// Botones Paso 3 (Confirmación)
constexpr HudButton kWiz2BtnLvlN2    {kMenuX + 240, kMenuY + 330, 180, 30, "PROVINCIAS (N2)"};
constexpr HudButton kWiz2BtnLvlN1    {kMenuX + 440, kMenuY + 330, 180, 30, "PAÍSES (N1)"};
constexpr HudButton kWiz2BtnBack     {kMenuX + 22,  kMenuY + 428, 140, 32, "< VOLVER"};
constexpr HudButton kWiz2BtnPlay     {kMenuX + 280, kMenuY + 382, 300, 42, "¡COMENZAR PARTIDA!"};

void run_benchmark(IronFrontApp& app);          // definido mas abajo (benchmark del motor)
void render_benchmark_modal(IronFrontApp& app, int ox, int oy) noexcept;

void handle_main_menu_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (app.wizard_step == 0) {
        if (point_in_button(lx, ly, kWiz0BtnScen1908)) {
            if (app.selected_scenario != engine::politics::ScenarioId::Europe1908) {
                app.selected_scenario = engine::politics::ScenarioId::Europe1908;
                load_real_scenario(app, app.real_year, app.real_detail, false);
                app.wizard_nation_id = 0U;
                app.wizard_setup_edit_nation = 0U;
                app.wizard_page = 0;
                app.wizard_setup_page = 0;
                app.wizard_msg.clear();
            }
        } else if (point_in_button(lx, ly, kWiz0BtnScen1920)) {
            if (app.selected_scenario != engine::politics::ScenarioId::WorldInFlames1920) {
                app.selected_scenario = engine::politics::ScenarioId::WorldInFlames1920;
                load_real_scenario(app, app.real_year, app.real_detail, false);
                app.wizard_nation_id = 0U;
                app.wizard_setup_edit_nation = 0U;
                app.wizard_page = 0;
                app.wizard_setup_page = 0;
                app.wizard_msg.clear();
            }
        } else if (point_in_button(lx, ly, kWiz0BtnContinue)) {
            if (app.sim.current_time() > 0 || quick_load_scenario(app)) {
                app.show_main_menu = false;
                app.show_options_modal = false;
                app.wizard_msg.clear();
            } else {
                app.show_main_menu = false;
                app.wizard_msg.clear();
            }
        } else if (point_in_button(lx, ly, kWiz0BtnStart)) {
            app.wizard_step = 1;
            app.show_options_modal = false;
            app.wizard_msg.clear();
            app.wizard_detail = app.real_detail;
            app.wizard_nation_id = app.player_nation_id;
            app.wizard_setup_edit_nation = app.player_nation_id;
            app.wizard_setup_page = static_cast<int>(app.player_nation_id) / kWizPerPage;
        } else if (point_in_button(lx, ly, kWiz0BtnSpectate)) {
            app.show_options_modal = false;
            app.spectator_detail = app.real_detail;
            app.show_spectator_setup_modal = true;
        } else if (point_in_button(lx, ly, kWiz0BtnLoad)) {
            if (quick_load_scenario(app)) {
                app.spectator_mode = false;
                app.filter_fog = true;
                app.fog_dirty = true;
                app.show_main_menu = false;
                app.show_options_modal = false;
                app.wizard_msg.clear();
            } else {
                app.wizard_msg = "No hay partida guardada todavía. Inicia una nueva campaña.";
            }
        } else if (point_in_button(lx, ly, kWiz0BtnTutorial)) {
            app.show_main_menu = false;
            app.show_options_modal = false;
            app.help_ui.tab = engine::runtime::HelpTab::Tutorial;
            app.help_ui.tutorial_step = 0;
            open_screen_exclusive(app, engine::runtime::ScreenMode::Help);
            app.wizard_msg.clear();
        } else if (point_in_button(lx, ly, kWiz0BtnOptions)) {
            app.show_options_modal = !app.show_options_modal;
        } else if (point_in_button(lx, ly, kWiz0BtnBenchmark)) {
            // Benchmark del motor (simulacion + IA + render) sobre un world fresco,
            // sin tocar la partida en curso. Los resultados se muestran en un modal.
            app.show_main_menu = false;
            app.show_options_modal = false;
            app.show_spectator_setup_modal = false;
            app.wizard_msg.clear();
            run_benchmark(app);
            app.show_benchmark_modal = true;
        } else if (point_in_button(lx, ly, kWiz0BtnQuit)) {
#if !defined(__EMSCRIPTEN__)
            app.quit = true;
#else
            app.wizard_msg = "En navegador, cierra la pestaña o guarda antes de salir (F5).";
#endif
        }
        return;
    }

    if (app.wizard_step == 1) {
        const std::size_t n_count = app.world.nations.size();
        const int max_pages = std::max(1, static_cast<int>((n_count + kWizPerPage - 1U) / kWizPerPage));
        if (point_in_button(lx, ly, kWiz1BtnPrevPg)) {
            app.wizard_page = (app.wizard_page + max_pages - 1) % max_pages;
        } else if (point_in_button(lx, ly, kWiz1BtnNextPg)) {
            app.wizard_page = (app.wizard_page + 1) % max_pages;
        } else if (point_in_button(lx, ly, kWiz1BtnBack)) {
            app.wizard_step = 0;
        } else if (point_in_button(lx, ly, kWiz1BtnNext)) {
            app.wizard_setup_edit_nation = app.wizard_nation_id;
            app.wizard_setup_page = static_cast<int>(app.wizard_nation_id) / kWizPerPage;
            app.wizard_step = 2;
        } else {
            // Clic sobre alguna fila de la lista de facciones
            const int list_x = kMenuX + 22;
            const int list_y = kMenuY + 90;
            const int row_w = 320;
            const int row_h = 30;
            const int start = app.wizard_page * kWizPerPage;
            for (int i = 0; i < kWizPerPage; ++i) {
                const std::size_t nidx = static_cast<std::size_t>(start + i);
                if (nidx >= n_count) break;
                const int ry = list_y + i * (row_h + 2);
                if (lx >= list_x && lx < list_x + row_w && ly >= ry && ly < ry + row_h) {
                    app.wizard_nation_id = static_cast<std::uint8_t>(nidx);
                    break;
                }
            }
        }
        return;
    }

    if (app.wizard_step == 2) {
        const std::size_t n_count = app.world.nations.size();
        const int max_pages = std::max(1, static_cast<int>((n_count + kWizPerPage - 1U) / kWizPerPage));
        const std::uint8_t eid = (app.wizard_setup_edit_nation < n_count) ? app.wizard_setup_edit_nation : 0U;

        if (point_in_button(lx, ly, kWizSetupPresetDef)) {
            app.wizard_setup.mode = engine::politics::ScenarioPresetMode::HistoricalDefault1908;
        } else if (point_in_button(lx, ly, kWizSetupPresetBal)) {
            app.wizard_setup.mode = engine::politics::ScenarioPresetMode::BalancedStart;
        } else if (point_in_button(lx, ly, kWizSetupPresetCus)) {
            app.wizard_setup.mode = engine::politics::ScenarioPresetMode::Custom;
        } else if (point_in_button(lx, ly, kWizSetupPrevPg)) {
            app.wizard_setup_page = (app.wizard_setup_page + max_pages - 1) % max_pages;
        } else if (point_in_button(lx, ly, kWizSetupNextPg)) {
            app.wizard_setup_page = (app.wizard_setup_page + 1) % max_pages;
        } else if (point_in_button(lx, ly, kWizSetupResetOne)) {
            app.wizard_setup.reset_nation(eid);
        } else if (point_in_button(lx, ly, kWizSetupResetAll)) {
            app.wizard_setup.reset_all();
        } else if (point_in_button(lx, ly, kWizSetupBack)) {
            app.wizard_step = 1;
        } else if (point_in_button(lx, ly, kWizSetupNext)) {
            app.wizard_step = 3;
        } else {
            // Clic en lista de naciones a la izquierda
            const int list_x = kMenuX + 22;
            const int list_y = kMenuY + 90;
            const int row_w = 320;
            const int row_h = 30;
            const int start = app.wizard_setup_page * kWizPerPage;
            bool picked = false;
            for (int i = 0; i < kWizPerPage; ++i) {
                const std::size_t nidx = static_cast<std::size_t>(start + i);
                if (nidx >= n_count) break;
                const int ry = list_y + i * (row_h + 2);
                if (lx >= list_x && lx < list_x + row_w && ly >= ry && ly < ry + row_h) {
                    app.wizard_setup_edit_nation = static_cast<std::uint8_t>(nidx);
                    picked = true;
                    break;
                }
            }
            if (!picked && eid < app.wizard_setup.overrides.size()) {
                // Clic en controles +/- de la tarjeta de edición
                const int cx = kMenuX + 362;
                const int cy = kMenuY + 90;
                auto& ov = app.wizard_setup.overrides[eid];
                for (int row = 0; row < 6; ++row) {
                    const int ry = cy + 64 + row * 28;
                    const bool in_minus = (lx >= cx + 216 && lx < cx + 244 && ly >= ry && ly < ry + 22);
                    const bool in_plus  = (lx >= cx + 432 && lx < cx + 460 && ly >= ry && ly < ry + 22);
                    if (!in_minus && !in_plus) continue;
                    const int dir = in_plus ? 1 : -1;
                    app.wizard_setup.mode = engine::politics::ScenarioPresetMode::Custom;
                    if (row == 0) {
                        // Ciclar entre DEFAULT (0) y los 8 estatus políticos (1..8)
                        int cur_slot = 0;
                        if (ov.status_overridden) {
                            for (std::size_t k = 0; k < engine::politics::kSelectableStatuses1908.size(); ++k) {
                                if (engine::politics::kSelectableStatuses1908[k] == ov.custom_status) {
                                    cur_slot = static_cast<int>(k) + 1;
                                    break;
                                }
                            }
                        }
                        cur_slot = (cur_slot + dir + 9) % 9;
                        if (cur_slot == 0) {
                            ov.status_overridden = false;
                        } else {
                            ov.status_overridden = true;
                            ov.custom_status = engine::politics::kSelectableStatuses1908[static_cast<std::size_t>(cur_slot - 1)];
                        }
                    } else if (row == 1) {
                        ov.industry_delta = static_cast<std::int8_t>(std::clamp(static_cast<int>(ov.industry_delta) + dir, -3, 4));
                    } else if (row == 2) {
                        ov.infra_delta = static_cast<std::int8_t>(std::clamp(static_cast<int>(ov.infra_delta) + dir, -3, 4));
                    } else if (row == 3) {
                        ov.military_delta = static_cast<std::int8_t>(std::clamp(static_cast<int>(ov.military_delta) + dir, -3, 4));
                    } else if (row == 4) {
                        ov.resource_delta_pct = static_cast<std::int16_t>(std::clamp(static_cast<int>(ov.resource_delta_pct) + dir * 10, -50, 100));
                    } else if (row == 5) {
                        ov.morale_delta = static_cast<std::int8_t>(std::clamp(static_cast<int>(ov.morale_delta) + dir * 2, -15, 15));
                    }
                    break;
                }
            }
        }
        return;
    }

    if (app.wizard_step == 3) {
        if (point_in_button(lx, ly, kWiz2BtnLvlN2)) {
            app.wizard_detail = engine::geo::AdminDetailLevel::Admin1;
        } else if (point_in_button(lx, ly, kWiz2BtnLvlN1)) {
            app.wizard_detail = engine::geo::AdminDetailLevel::Country;
        } else if (point_in_button(lx, ly, kWiz2BtnBack)) {
            app.wizard_step = 2;
        } else if (point_in_button(lx, ly, kWiz2BtnPlay)) {
            const bool is_1920_play = (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
            const bool bal_virgin = (app.wizard_setup.mode == engine::politics::ScenarioPresetMode::BalancedStart);
            load_real_scenario(app, app.real_year, app.wizard_detail, bal_virgin);
            const std::uint8_t nid = (app.wizard_nation_id < app.world.nations.size())
                ? app.wizard_nation_id : 0U;
            if (!is_1920_play || app.wizard_setup.mode != engine::politics::ScenarioPresetMode::HistoricalDefault1908) {
                engine::politics::apply_scenario_setup_1908(
                    app.world, app.sim, app.econ, app.mil, app.pm, app.politics, app.wizard_setup);
            }
            for (std::size_t i = 0; i < app.world.nations.size(); ++i) {
                app.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(i) != nid);
                app.market.set_trade_auto_initiate(static_cast<std::uint8_t>(i), true);
            }
            app.spectator_mode = false;
            app.filter_fog = true;
            app.fog_dirty = true;
            app.ai_all_auto = false;
            app.player_nation_id = nid;
            app.selected_nation = nid;
            sync_player_nation_to_military(app);
            app.politics.set_player_nation(nid);
            app.multi_sel_provs.clear();
            app.multi_sel_armies.clear();
            const std::uint16_t cap = app.pm.nation_capital(nid);
            if (cap != engine::world::kNoProvince) {
                app.render_opts.selected_province = cap;
            }
            app.selected_army_id = engine::military::kInvalidMilitaryId;
            for (const auto& a : app.mil.armies()) {
                if (a.is_alive() && a.owner_nation == nid) {
                    app.selected_army_id = a.id;
                    break;
                }
            }
            center_camera_on_nation(app, nid);
            app.show_main_menu = false;
            app.wizard_msg.clear();
        }
    }
}

void render_main_menu_wizard(const IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.show_main_menu) return;
    using engine::graphics::Color;
    constexpr Color kDimBg{10, 14, 18, 208};
    constexpr Color kCardBg{20, 26, 30, 255};
    constexpr Color kSubBg{26, 33, 38, 255};
    constexpr Color kBorder{74, 86, 78, 255};
    constexpr Color kBtnIdle{34, 42, 48, 255};
    constexpr Color kBtnActive{66, 92, 66, 255};
    constexpr Color kBrass{224, 188, 98, 255};
    constexpr Color kCream{232, 224, 204, 255};
    constexpr Color kMuted{156, 168, 160, 255};
    constexpr Color kGood{136, 206, 134, 255};
    constexpr Color kWarn{232, 118, 96, 255};

    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND);
    const SDL_Rect veil{ox, oy, kLogicalWidth, kLogicalHeight};
    set_color(app.renderer, kDimBg);
    SDL_RenderFillRect(app.renderer, &veil);
    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_NONE);

    const int mx = ox + kMenuX;
    const int my = oy + kMenuY;
    const SDL_Rect panel{mx, my, kMenuW, kMenuH};
    set_color(app.renderer, kCardBg);
    SDL_RenderFillRect(app.renderer, &panel);
    set_color(app.renderer, kBrass);
    SDL_RenderDrawRect(app.renderer, &panel);
    const SDL_Rect inner_border{mx + 3, my + 3, kMenuW - 6, kMenuH - 6};
    set_color(app.renderer, kBorder);
    SDL_RenderDrawRect(app.renderer, &inner_border);

    // Cabecera de pasos del asistente
    const SDL_Rect hdr_bar{mx + 4, my + 4, kMenuW - 8, 42};
    set_color(app.renderer, Color{15, 20, 24, 255});
    SDL_RenderFillRect(app.renderer, &hdr_bar);
    set_color(app.renderer, kBorder);
    SDL_RenderDrawLine(app.renderer, mx + 4, my + 46, mx + kMenuW - 4, my + 46);

    const char* step_labels[4] = {"1. CAMPAÑA", "2. FACCIÓN", "3. ESCENARIO", "4. CONFIRMAR"};
    for (int s = 0; s < 4; ++s) {
        const int sx = mx + 22 + s * 158;
        const bool cur = (app.wizard_step == s);
        const bool done = (app.wizard_step > s);
        const SDL_Rect pill{sx, my + 12, 148, 26};
        set_color(app.renderer, cur ? kBtnActive : (done ? Color{36, 48, 40, 255} : Color{24, 30, 34, 255}));
        SDL_RenderFillRect(app.renderer, &pill);
        set_color(app.renderer, cur ? kBrass : (done ? kGood : kBorder));
        SDL_RenderDrawRect(app.renderer, &pill);
        draw_bitmap_text(app.renderer, sx + 10, my + 21, step_labels[s],
                         cur ? kBrass : (done ? kGood : kMuted), 1, 132);
    }
    const bool is_1920 = (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
    draw_bitmap_text(app.renderer, mx + kMenuW - 180, my + 21,
                     engine::politics::scenario_date_badge_es(app.selected_scenario), kBrass, 1, 168);

    auto draw_wbtn = [&](const HudButton& b, bool active, Color fg, int scale = 1) {
        const SDL_Rect r{b.x + ox, b.y + oy, b.w, b.h};
        set_color(app.renderer, active ? kBtnActive : kBtnIdle);
        SDL_RenderFillRect(app.renderer, &r);
        set_color(app.renderer, active ? kBrass : kBorder);
        SDL_RenderDrawRect(app.renderer, &r);
        const int tw = engine::platform::utf8_glyph_count(b.label) * 6 * scale - scale;
        draw_bitmap_text(app.renderer, r.x + std::max(4, (r.w - tw) / 2),
                         r.y + std::max(2, (r.h - 7 * scale) / 2), b.label, fg, scale, r.w - 8);
    };

    if (app.wizard_step == 0) {
        // Título principal
        const char* title = "IRON FRONT";
        const int title_w = engine::platform::utf8_glyph_count(title) * 6 * 4 - 4;
        draw_bitmap_text(app.renderer, mx + (kMenuW - title_w) / 2, my + 64, title, kBrass, 4);
        const char* sub = is_1920
            ? "MUNDO EN LLAMAS · POSGUERRA Y GRIPE ESPAÑOLA · 1920"
            : "EUROPA · NORTE DE ÁFRICA · ANATOLIA · 1908";
        const int sub_w = engine::platform::utf8_glyph_count(sub) * 6 * 2 - 2;
        draw_bitmap_text(app.renderer, mx + (kMenuW - sub_w) / 2, my + 102, sub, kCream, 2);

        // Tarjeta resumen de campaña (compacta para alojar el selector 1908 / 1920)
        const SDL_Rect card{mx + 80, my + 136, kMenuW - 160, 114};
        set_color(app.renderer, kSubBg);
        SDL_RenderFillRect(app.renderer, &card);
        set_color(app.renderer, kBorder);
        SDL_RenderDrawRect(app.renderer, &card);

        draw_bitmap_text(
            app.renderer, card.x + 20, card.y + 12,
            is_1920
                ? "ESCENARIO 1920: MUNDO EN LLAMAS (INICIO: 1 DE ENERO DE 1920)"
                : "CAMPAÑA HISTÓRICA DE 1914 (INICIO: 1 DE ENERO DE 1908)",
            kBrass, 1, card.w - 40);
        draw_wrapped_bitmap_text(
            app.renderer, card.x + 20, card.y + 30, card.w - 40, 13,
            is_1920
                ? "Un mundo fracturado por la gripe española y el fin de los imperios. "
                  "Antiguas colonias, protectorados y territorios exteriores son soberanos independientes."
                : "Dirige una de las 30 potencias, reinos, protectorados y territorios históricos de enero de 1908. "
                  "Construye tu industria, ferrocarriles y ejército antes del estallido de 1914.",
            kCream, 1);

        // Estadísticas rápidas de la campaña
        char s1[128], s2[160];
        int dbl_count = 0;
        for (std::size_t pid = 0; pid < app.world.provinces.size(); ++pid) {
            if (const auto* pe = app.econ.province_economy(static_cast<std::uint16_t>(pid))) {
                if (pe->has_secondary_resource) ++dbl_count;
            }
        }
        std::snprintf(s1, sizeof(s1), "ENTIDADES: %zu   |   PROVINCIAS: %zu   |   PROVS. DOBLE RECURSO: %d",
                      app.world.nations.size(), app.world.provinces.size(), dbl_count);
        std::snprintf(s2, sizeof(s2), "%s",
                      is_1920
                          ? "55 ESTADOS (1919-1921) · OUTMAP INDEPENDIENTES · SIN TUTELA COLONIAL"
                          : "PRIORIDAD: GRANO Y PETRÓLEO (CRÍTICO) · HIERRO, MADERA Y CARBÓN (ALTO) · PESCA (MEDIO)");
        draw_bitmap_text(app.renderer, card.x + 20, card.y + 72, s1, kGood, 1, card.w - 40);
        draw_bitmap_text(app.renderer, card.x + 20, card.y + 92, s2, kMuted, 1, card.w - 40);

        draw_wbtn(kWiz0BtnScen1908, !is_1920, !is_1920 ? kBrass : kMuted, 1);
        draw_wbtn(kWiz0BtnScen1920, is_1920, is_1920 ? Color{240, 146, 92, 255} : kMuted, 1);
        draw_wbtn(kWiz0BtnContinue, true, kBrass, 1);
        draw_wbtn(kWiz0BtnStart, true, kCream, 2);
        draw_wbtn(kWiz0BtnSpectate, true, Color{128, 224, 240, 255}, 1);
        draw_wbtn(kWiz0BtnLoad, false, kCream, 1);
        draw_wbtn(kWiz0BtnTutorial, false, kBrass, 1);
        draw_wbtn(kWiz0BtnOptions, app.show_options_modal, kMuted, 1);
        draw_wbtn(kWiz0BtnQuit, false, kWarn, 1);
        draw_wbtn(kWiz0BtnBenchmark, false, Color{150, 210, 150, 255}, 1);

        if (!app.wizard_msg.empty()) {
            const int mw = engine::platform::utf8_glyph_count(app.wizard_msg.c_str()) * 6;
            draw_bitmap_text(app.renderer, mx + (kMenuW - mw) / 2, my + 478, app.wizard_msg.c_str(), kWarn, 1);
        } else {
            const char* hint = is_1920
                ? "IRON FRONT · 1920 MUNDO EN LLAMAS · F5 guardar · F1 ayuda · F10 Modo Espectador IA."
                : "IRON FRONT · 1908-1914 · F5 guardar · F1 ayuda · F10 alternar Modo Espectador IA.";
            const int hw = engine::platform::utf8_glyph_count(hint) * 6;
            draw_bitmap_text(app.renderer, mx + (kMenuW - hw) / 2, my + 478, hint, kMuted, 1);
        }
        return;
    }

    if (app.wizard_step == 1) {
        draw_bitmap_text(
            app.renderer, mx + 22, my + 56,
            is_1920 ? "ELIGE TU FACCIÓN (1 DE ENERO DE 1920)" : "ELIGE TU FACCIÓN (1 DE ENERO DE 1908)",
            kBrass, 2);
        draw_bitmap_text(app.renderer, mx + 22, my + 74, "LISTA DE ENTIDADES (POTENCIAS PRIMERO):", kMuted, 1);

        const int list_x = mx + 22;
        const int list_y = my + 90;
        const int row_w = 320;
        const int row_h = 30;
        const int start = app.wizard_page * kWizPerPage;
        const std::size_t n_count = app.world.nations.size();
        const int max_pages = std::max(1, static_cast<int>((n_count + kWizPerPage - 1U) / kWizPerPage));

        for (int i = 0; i < kWizPerPage; ++i) {
            const std::size_t nidx = static_cast<std::size_t>(start + i);
            if (nidx >= n_count) break;
            const auto& nat = app.world.nations[nidx];
            const auto finfo = engine::runtime::get_faction_info_for_scenario(
                app.world, static_cast<std::uint32_t>(nidx), is_1920);
            const int ry = list_y + i * (row_h + 2);
            const bool is_sel = (static_cast<std::uint8_t>(nidx) == app.wizard_nation_id);
            const SDL_Rect row{list_x, ry, row_w, row_h};
            set_color(app.renderer, is_sel ? kBtnActive : kSubBg);
            SDL_RenderFillRect(app.renderer, &row);
            set_color(app.renderer, is_sel ? kBrass : kBorder);
            SDL_RenderDrawRect(app.renderer, &row);

            engine::runtime::draw_flag_for_scenario(
                app.renderer, list_x + 6, ry + 5, 28, 19, app.world, static_cast<std::uint32_t>(nidx), is_1920);
            draw_bitmap_text(app.renderer, list_x + 40, ry + 5, nat.name.c_str(), is_sel ? kBrass : kCream, 1, 272);
            char meta[64];
            std::snprintf(meta, sizeof(meta), "%zu PROV. | %s",
                          nat.provinces.size(), finfo.is_major ? "POTENCIA" : finfo.difficulty_es);
            draw_bitmap_text(app.renderer, list_x + 40, ry + 17, meta, finfo.is_major ? kGood : kMuted, 1, 272);
        }

        draw_wbtn(kWiz1BtnPrevPg, false, kCream, 1);
        draw_wbtn(kWiz1BtnNextPg, false, kCream, 1);
        char pg_buf[32];
        std::snprintf(pg_buf, sizeof(pg_buf), "PÁG. %d / %d", app.wizard_page + 1, max_pages);
        draw_bitmap_text(app.renderer, mx + 150, my + 396, pg_buf, kBrass, 1);

        // Columna derecha: Ficha resumen de la facción seleccionada
        const std::uint8_t sel_id = (app.wizard_nation_id < n_count) ? app.wizard_nation_id : 0U;
        const auto& snat = app.world.nations[sel_id];
        const auto finfo = engine::runtime::get_faction_info_for_scenario(app.world, sel_id, is_1920);

        const int cx = mx + 362;
        const int cy = my + 90;
        const int cw = kMenuW - 384;
        const int ch = 322;
        const SDL_Rect card{cx, cy, cw, ch};
        set_color(app.renderer, kSubBg);
        SDL_RenderFillRect(app.renderer, &card);
        set_color(app.renderer, kBrass);
        SDL_RenderDrawRect(app.renderer, &card);

        // Bandera grande + título
        engine::runtime::draw_flag_for_scenario(app.renderer, cx + 16, cy + 16, 84, 56, app.world, sel_id, is_1920);
        draw_bitmap_text(app.renderer, cx + 114, cy + 18, snat.name.c_str(), kBrass, 2, cw - 128);
        char st_line[96], cap_line[96];
        std::snprintf(st_line, sizeof(st_line), "ESTATUS: %s | DIFICULTAD: %s", finfo.status_es, finfo.difficulty_es);
        std::snprintf(cap_line, sizeof(cap_line), "CAPITAL: %s | PROVINCIAS: %zu", finfo.capital, snat.provinces.size());
        draw_bitmap_text(app.renderer, cx + 114, cy + 40, st_line, kCream, 1, cw - 128);
        draw_bitmap_text(app.renderer, cx + 114, cy + 56, cap_line, kGood, 1, cw - 128);

        // Recuento de recursos, doble recurso, población y PIB real del escenario
        int dbl_cnt = 0;
        std::int64_t prod_grain = 0, prod_fish = 0, prod_wood = 0, prod_iron = 0, prod_coal = 0, prod_oil = 0, prod_gas = 0, prod_money = 0;
        double total_pop = 0.0, total_gdp = 0.0;
        const auto* period = active_real_period(app);
        for (std::uint16_t pid : snat.provinces) {
            if (const auto* pe = app.econ.province_economy(pid)) {
                if (pe->has_secondary_resource) ++dbl_cnt;
                auto add_res = [&](engine::economy::ResourceId r, engine::economy::ResourceSubtype sub, std::int64_t amt) {
                    (void)sub;
                    if (r == engine::economy::ResourceId::Grain) prod_grain += amt;
                    else if (r == engine::economy::ResourceId::Fish) prod_fish += amt;
                    else if (r == engine::economy::ResourceId::Wood) prod_wood += amt;
                    else if (r == engine::economy::ResourceId::Iron) prod_iron += amt;
                    else if (r == engine::economy::ResourceId::Coal) prod_coal += amt;
                    else if (r == engine::economy::ResourceId::Oil) prod_oil += amt;
                    else if (r == engine::economy::ResourceId::Gas) prod_gas += amt;
                    else if (r == engine::economy::ResourceId::Money) prod_money += amt;
                };
                add_res(pe->primary_resource, pe->primary_subtype, pe->effective_production);
                if (pe->has_secondary_resource) {
                    add_res(pe->secondary_resource, pe->secondary_subtype, pe->secondary_production);
                }
                prod_money += pe->tax_income;
            }
            if (period != nullptr) {
                if (const auto* reg = find_real_region_for_province(*period, app.real_ctx, pid)) {
                    if (reg->stat(engine::geo::RegionalStatIndex::Population).known) {
                        total_pop += reg->stat(engine::geo::RegionalStatIndex::Population).value;
                    }
                    if (reg->stat(engine::geo::RegionalStatIndex::GdpMioEur).known) {
                        total_gdp += reg->stat(engine::geo::RegionalStatIndex::GdpMioEur).value;
                    }
                }
            }
        }
        int army_cnt = 0, unit_cnt = 0;
        for (const auto& a : app.mil.armies()) {
            if (a.is_alive() && a.owner_nation == sel_id) {
                ++army_cnt;
                unit_cnt += a.total_quantity();
            }
        }

        SDL_RenderDrawLine(app.renderer, cx + 16, cy + 84, cx + cw - 16, cy + 84);
        char pop_b[24], gdp_b[24];
        format_compact_number(total_pop, pop_b, sizeof(pop_b));
        format_compact_number(total_gdp, gdp_b, sizeof(gdp_b));
        char eco_hdr[128];
        std::snprintf(eco_hdr, sizeof(eco_hdr), "POB. EST.: %s | PIB EQ.: %s M€ | FUERZAS: %d EJÉR. (%d UDS.)",
                      pop_b, gdp_b, army_cnt, unit_cnt);
        draw_bitmap_text(app.renderer, cx + 16, cy + 94, eco_hdr, kCream, 1, cw - 32);

        // Desglose de recursos diarios
        draw_bitmap_text(app.renderer, cx + 16, cy + 116, "PRODUCCIÓN INICIAL POR DÍA Y PROVINCIAS DOBLE RECURSO:", kBrass, 1, cw - 32);
        char r1[128], r2[128], r3[128];
        std::snprintf(r1, sizeof(r1), "CRÍTICO -> GRANO: +%lld t   |   PETRÓLEO: +%lld bar.",
                      static_cast<long long>(prod_grain), static_cast<long long>(prod_oil));
        std::snprintf(r2, sizeof(r2), "ALTO    -> HIERRO: +%lld t | MADERA: +%lld t | CARBÓN: +%lld t",
                      static_cast<long long>(prod_iron), static_cast<long long>(prod_wood), static_cast<long long>(prod_coal));
        std::snprintf(r3, sizeof(r3), "MEDIO   -> PESCA: +%lld t  | TESORO: +%lld $ | DOBLE REC.: %d",
                      static_cast<long long>(prod_fish), static_cast<long long>(prod_money), dbl_cnt);
        draw_bitmap_text(app.renderer, cx + 16, cy + 134, r1, (prod_grain > 0 && prod_oil > 0) ? kGood : kWarn, 1, cw - 32);
        draw_bitmap_text(app.renderer, cx + 16, cy + 150, r2, kCream, 1, cw - 32);
        draw_bitmap_text(app.renderer, cx + 16, cy + 166, r3, kBrass, 1, cw - 32);

        SDL_RenderDrawLine(app.renderer, cx + 16, cy + 188, cx + cw - 16, cy + 188);
        draw_bitmap_text(app.renderer, cx + 16, cy + 198,
                         is_1920 ? "RESUMEN HISTÓRICO (1920):" : "RESUMEN HISTÓRICO (1908):", kBrass, 1);
        draw_wrapped_bitmap_text(app.renderer, cx + 16, cy + 214, cw - 32, 14, finfo.summary_es, kCream, 1);

        draw_wbtn(kWiz1BtnBack, false, kCream, 1);
        draw_wbtn(kWiz1BtnNext, true, kBrass, 1);
        return;
    }

    if (app.wizard_step == 2) {
        // Paso 2: Configuración de escenario (Default histórico / Equilibrado / Personalizado por país)
        const HudButton preset_def_btn{
            kWizSetupPresetDef.x, kWizSetupPresetDef.y, kWizSetupPresetDef.w, kWizSetupPresetDef.h,
            is_1920 ? "DEFAULT 1920 (POSGUERRA)" : "DEFAULT 1908 (HISTÓRICO)"};
        draw_wbtn(preset_def_btn, app.wizard_setup.mode == engine::politics::ScenarioPresetMode::HistoricalDefault1908, kCream, 1);
        draw_wbtn(kWizSetupPresetBal, app.wizard_setup.mode == engine::politics::ScenarioPresetMode::BalancedStart, kCream, 1);
        draw_wbtn(kWizSetupPresetCus, app.wizard_setup.mode == engine::politics::ScenarioPresetMode::Custom, kBrass, 1);

        const int list_x = mx + 22;
        const int list_y = my + 90;
        const int row_w = 320;
        const int row_h = 30;
        const int start = app.wizard_setup_page * kWizPerPage;
        const std::size_t n_count = app.world.nations.size();
        const int max_pages = std::max(1, static_cast<int>((n_count + kWizPerPage - 1U) / kWizPerPage));

        for (int i = 0; i < kWizPerPage; ++i) {
            const std::size_t nidx = static_cast<std::size_t>(start + i);
            if (nidx >= n_count) break;
            const auto nid_i = static_cast<std::uint8_t>(nidx);
            const auto& nat = app.world.nations[nidx];
            const auto prof = engine::politics::effective_setup_profile(app.wizard_setup, nid_i, nat.name);
            const bool is_mod = (nid_i < app.wizard_setup.overrides.size() &&
                                 app.wizard_setup.overrides[nid_i].is_modified());
            const int ry = list_y + i * (row_h + 2);
            const bool is_sel = (nid_i == app.wizard_setup_edit_nation);
            const SDL_Rect row{list_x, ry, row_w, row_h};
            set_color(app.renderer, is_sel ? kBtnActive : kSubBg);
            SDL_RenderFillRect(app.renderer, &row);
            set_color(app.renderer, is_sel ? kBrass : (is_mod ? kGood : kBorder));
            SDL_RenderDrawRect(app.renderer, &row);

            engine::runtime::draw_flag_for_scenario(
                app.renderer, list_x + 6, ry + 5, 28, 19, app.world, static_cast<std::uint32_t>(nidx), is_1920);
            draw_bitmap_text(app.renderer, list_x + 40, ry + 5, nat.name.c_str(), is_sel ? kBrass : kCream, 1, 200);
            if (is_mod) {
                draw_bitmap_text(app.renderer, list_x + 252, ry + 5, "*EDIT.*", kGood, 1, 62);
            }
            char meta[72];
            std::snprintf(meta, sizeof(meta), "%s | IND:%d INF:%d MIL:%d",
                          prof.tier_label_es, prof.industry_tier, prof.infra_tier, prof.military_tier);
            draw_bitmap_text(app.renderer, list_x + 40, ry + 17, meta,
                             (prof.industry_tier >= 2) ? kGood : kMuted, 1, 272);
        }

        draw_wbtn(kWizSetupPrevPg, false, kCream, 1);
        draw_wbtn(kWizSetupNextPg, false, kCream, 1);
        char pg_buf[32];
        std::snprintf(pg_buf, sizeof(pg_buf), "PÁG. %d / %d", app.wizard_setup_page + 1, max_pages);
        draw_bitmap_text(app.renderer, mx + 150, my + 396, pg_buf, kBrass, 1);

        // Tarjeta derecha: editor del país seleccionado
        const std::uint8_t eid = (app.wizard_setup_edit_nation < n_count) ? app.wizard_setup_edit_nation : 0U;
        const auto& enat = app.world.nations[eid];
        const auto eprof = engine::politics::effective_setup_profile(app.wizard_setup, eid, enat.name);
        const auto cur_pol = app.politics.nation_politics(eid);

        const int cx = mx + 362;
        const int cy = my + 90;
        const int cw = kMenuW - 384; // 476
        const int ch = 322;
        const SDL_Rect card{cx, cy, cw, ch};
        set_color(app.renderer, kSubBg);
        SDL_RenderFillRect(app.renderer, &card);
        set_color(app.renderer, kBrass);
        SDL_RenderDrawRect(app.renderer, &card);

        engine::runtime::draw_flag_for_scenario(app.renderer, cx + 14, cy + 10, 56, 38, app.world, eid, is_1920);
        draw_bitmap_text(app.renderer, cx + 78, cy + 12, enat.name.c_str(), kBrass, 1, 278);
        char tline[96];
        std::snprintf(tline, sizeof(tline), "PERFIL: %s | MODIFICADOS: %zu",
                      eprof.tier_label_es, app.wizard_setup.modified_count());
        draw_bitmap_text(app.renderer, cx + 78, cy + 28, tline, kGood, 1, 278);
        draw_wbtn(kWizSetupResetOne, false, kCream, 1);
        SDL_RenderDrawLine(app.renderer, cx + 12, cy + 56, cx + cw - 12, cy + 56);

        const char* status_val = eprof.status_overridden
            ? engine::ai::political_status_es(eprof.status_override)
            : engine::ai::political_status_es(cur_pol.status);
        char status_buf[64], ind_buf[48], inf_buf[48], mil_buf[48], res_buf[48], mor_buf[48];
        std::snprintf(status_buf, sizeof(status_buf), "%s%s",
                      eprof.status_overridden ? "* " : "", status_val);
        std::snprintf(ind_buf, sizeof(ind_buf), "NV. %d  (%s)",
                      eprof.industry_tier, (eprof.industry_tier >= 3) ? "AVANZADA" : (eprof.industry_tier >= 1 ? "MEDIA" : "VIRGEN (0 EDIF.)"));
        std::snprintf(inf_buf, sizeof(inf_buf), "NV. %d  (%s)",
                      eprof.infra_tier, (eprof.infra_tier >= 3) ? "DENSA" : (eprof.infra_tier >= 1 ? "PARCIAL" : "SIN INFRA"));
        std::snprintf(mil_buf, sizeof(mil_buf), "NV. %d  (%s)",
                      eprof.military_tier, (eprof.military_tier >= 3) ? "POTENCIA" : (eprof.military_tier >= 1 ? "ESTÁNDAR" : "BASE NEUTRAL"));
        std::snprintf(res_buf, sizeof(res_buf), "%+d%%  TESORO/STOCK", eprof.resource_bonus_pct);
        std::snprintf(mor_buf, sizeof(mor_buf), "%+d  MORAL INICIAL", eprof.morale_bonus);

        const char* rlabels[6] = {
            "ESTATUS POLÍTICO:",
            "INDUSTRIA (FÁBRICAS):",
            "INFRA (FERROC./PUERTO):",
            "EJÉRCITO / ARMADA:",
            "RESERVAS / TESORO:",
            "MORAL PROVINCIAL:"
        };
        const char* rvals[6] = {status_buf, ind_buf, inf_buf, mil_buf, res_buf, mor_buf};
        for (int row = 0; row < 6; ++row) {
            const int ry = cy + 64 + row * 28;
            draw_bitmap_text(app.renderer, cx + 16, ry + 7, rlabels[row], kCream, 1, 194);
            const SDL_Rect bminus{cx + 216, ry, 28, 22};
            const SDL_Rect vrect{cx + 248, ry, 180, 22};
            const SDL_Rect bplus{cx + 432, ry, 28, 22};
            set_color(app.renderer, kBtnIdle);
            SDL_RenderFillRect(app.renderer, &bminus);
            SDL_RenderFillRect(app.renderer, &bplus);
            set_color(app.renderer, Color{18, 24, 28, 255});
            SDL_RenderFillRect(app.renderer, &vrect);
            set_color(app.renderer, kBorder);
            SDL_RenderDrawRect(app.renderer, &bminus);
            SDL_RenderDrawRect(app.renderer, &bplus);
            SDL_RenderDrawRect(app.renderer, &vrect);
            draw_bitmap_text(app.renderer, bminus.x + 11, bminus.y + 7, (row == 0) ? "<" : "-", kBrass, 1);
            draw_bitmap_text(app.renderer, bplus.x + 11, bplus.y + 7, (row == 0) ? ">" : "+", kBrass, 1);
            draw_bitmap_text(app.renderer, vrect.x + 8, vrect.y + 7, rvals[row],
                             (row == 0 && eprof.status_overridden) ? kGood : kBrass, 1, vrect.w - 14);
        }

        SDL_RenderDrawLine(app.renderer, cx + 12, cy + 238, cx + cw - 12, cy + 238);
        draw_bitmap_text(app.renderer, cx + 16, cy + 246, "VENTAJAS INICIALES PREVISTAS:", kBrass, 1, cw - 32);
        const char* eff_bonus_tag = (is_1920 && app.wizard_setup.mode == engine::politics::ScenarioPresetMode::HistoricalDefault1908)
            ? "Posguerra 1920: soberanía plena, gripe española (-14 moral, -30% tesoro) y outmap independientes."
            : eprof.bonus_tag_es;
        const char* eff_preset_name = (is_1920 && app.wizard_setup.mode == engine::politics::ScenarioPresetMode::HistoricalDefault1908)
            ? "DEFAULT 1920 (POSGUERRA)"
            : engine::politics::scenario_preset_name_es(app.wizard_setup.mode);
        draw_wrapped_bitmap_text(app.renderer, cx + 16, cy + 262, cw - 32, 13, eff_bonus_tag, kCream, 1);
        char note_buf[128];
        std::snprintf(note_buf, sizeof(note_buf), "MODO: %s | APLICABLE A JUGADOR E IA.", eff_preset_name);
        draw_bitmap_text(app.renderer, cx + 16, cy + 298, note_buf, kMuted, 1, cw - 32);

        draw_wbtn(kWizSetupBack, false, kCream, 1);
        draw_wbtn(kWizSetupResetAll, false, kWarn, 1);
        draw_wbtn(kWizSetupNext, true, kBrass, 1);
        return;
    }

    // Paso 3: Confirmación
    const std::size_t n_count = app.world.nations.size();
    const std::uint8_t sel_id = (app.wizard_nation_id < n_count) ? app.wizard_nation_id : 0U;
    const auto& snat = app.world.nations[sel_id];
    const auto finfo = engine::runtime::get_faction_info_for_scenario(app.world, sel_id, is_1920);
    const auto sprof = engine::politics::effective_setup_profile(app.wizard_setup, sel_id, snat.name);

    const char* hdr = is_1920 ? "CONFIRMAR CAMPAÑA DE 1920" : "CONFIRMAR CAMPAÑA DE 1908";
    const int hw = engine::platform::utf8_glyph_count(hdr) * 6 * 2 - 2;
    draw_bitmap_text(app.renderer, mx + (kMenuW - hw) / 2, my + 62, hdr, kBrass, 2);

    const SDL_Rect card{mx + 90, my + 98, kMenuW - 180, 202};
    set_color(app.renderer, kSubBg);
    SDL_RenderFillRect(app.renderer, &card);
    set_color(app.renderer, kBrass);
    SDL_RenderDrawRect(app.renderer, &card);

    engine::runtime::draw_flag_for_scenario(app.renderer, card.x + 24, card.y + 22, 108, 72, app.world, sel_id, is_1920);
    draw_bitmap_text(app.renderer, card.x + 150, card.y + 22, snat.name.c_str(), kBrass, 2, card.w - 170);
    char cl1[96], cl2[96], cl3[128], cl4[128];
    const char* eff_status = sprof.status_overridden
        ? engine::ai::political_status_es(sprof.status_override)
        : finfo.status_es;
    std::snprintf(cl1, sizeof(cl1), "%s",
                  is_1920 ? "FECHA DE INICIO: 1 DE ENERO DE 1920" : "FECHA DE INICIO: 1 DE ENERO DE 1908");
    std::snprintf(cl2, sizeof(cl2), "CAPITAL: %s   |   PROVINCIAS: %zu", finfo.capital, snat.provinces.size());
    std::snprintf(cl3, sizeof(cl3), "ESTATUS: %s   |   DIFICULTAD: %s", eff_status, finfo.difficulty_es);
    const char* eff_setup_label = (is_1920 && app.wizard_setup.mode == engine::politics::ScenarioPresetMode::HistoricalDefault1908)
        ? "DEFAULT 1920 (POSGUERRA)"
        : engine::politics::scenario_preset_name_es(app.wizard_setup.mode);
    std::snprintf(cl4, sizeof(cl4), "SETUP: %s  |  IND:%d INF:%d MIL:%d  REC:%+d%%  PAÍSES EDIT.: %zu",
                  eff_setup_label,
                  sprof.industry_tier, sprof.infra_tier, sprof.military_tier,
                  sprof.resource_bonus_pct, app.wizard_setup.modified_count());
    draw_bitmap_text(app.renderer, card.x + 150, card.y + 50, cl1, kGood, 1, card.w - 170);
    draw_bitmap_text(app.renderer, card.x + 150, card.y + 68, cl2, kCream, 1, card.w - 170);
    draw_bitmap_text(app.renderer, card.x + 150, card.y + 86, cl3, kMuted, 1, card.w - 170);
    draw_wrapped_bitmap_text(app.renderer, card.x + 24, card.y + 114, card.w - 48, 14, finfo.summary_es, kCream, 1);
    draw_bitmap_text(app.renderer, card.x + 24, card.y + 174, cl4, kBrass, 1, card.w - 48);

    const char* lvl_hdr = "NIVEL DE DETALLE DEL MAPA:";
    const int lw = engine::platform::utf8_glyph_count(lvl_hdr) * 6;
    draw_bitmap_text(app.renderer, mx + (kMenuW - lw) / 2, my + 312, lvl_hdr, kBrass, 1);
    draw_wbtn(kWiz2BtnLvlN2, app.wizard_detail == engine::geo::AdminDetailLevel::Admin1, kCream, 1);
    draw_wbtn(kWiz2BtnLvlN1, app.wizard_detail == engine::geo::AdminDetailLevel::Country, kCream, 1);

    draw_wbtn(kWiz2BtnBack, false, kCream, 1);
    draw_wbtn(kWiz2BtnPlay, true, kCream, 2);
}

// --- Constantes geométricas del HUD de Gran Estrategia (960x540) ---
constexpr int kTopResStartX = 188;
constexpr int kTopResSlotW  = 61;
constexpr HudButton kTopBtnPause {768, 6, 24, 22, "||"};
constexpr HudButton kTopBtn1x    {794, 6, 22, 22, "1x"};
constexpr HudButton kTopBtn2x    {818, 6, 22, 22, "2x"};
constexpr HudButton kTopBtn3x    {842, 6, 22, 22, "3x"};
constexpr HudButton kTopBtnBell  {870, 5, 26, 24, ""};
constexpr HudButton kTopBtnMenu  {900, 5, 54, 24, "MENÚ"};

constexpr int kRailCX = 20;
constexpr int kRailRadius = 13;
constexpr int kRailStartY = 58;
constexpr int kRailStepY = 32;

constexpr HudButton kMapBtnLod     {600, 40, 96, 20, ""};
constexpr HudButton kMapBtnAudio   {700, 40, 50, 20, "AUDIO"};
constexpr HudButton kMapBtnHist    {752, 40, 48, 20, "HIST"};
constexpr HudButton kMapBtnZoomOut {804, 40, 24, 20, "-"};
constexpr HudButton kMapBtnZoomIn  {830, 40, 24, 20, "+"};
constexpr HudButton kMapBtnCenter  {856, 40, 38, 20, "CEN"};
constexpr HudButton kMapBtnLayers  {896, 40, 58, 20, "CAPAS"};
constexpr int kFilterDrawerX = 800;
constexpr int kFilterDrawerY = 64;
constexpr int kFilterDrawerW = 154;
constexpr int kFilterDrawerH = 200;

constexpr int kCtxCloseX = 924;
constexpr int kCtxCloseY = kCtxBarY + 6;

bool is_any_army_multi_selected(const IronFrontApp& app, std::uint32_t id) noexcept {
    return std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), id) != app.multi_sel_armies.end();
}

bool is_any_prov_multi_selected(const IronFrontApp& app, std::uint16_t pid) noexcept {
    return std::find(app.multi_sel_provs.begin(), app.multi_sel_provs.end(), pid) != app.multi_sel_provs.end();
}

void sync_selected_linked_armies(IronFrontApp& app) noexcept {
    const std::uint8_t pnat = active_player_nation(app);
    auto resolve_linked = [&](std::uint32_t& id) noexcept {
        if (id == engine::military::kInvalidMilitaryId) return;
        const auto* sa = app.mil.find_army(id);
        if (sa != nullptr && !sa->is_alive() && sa->linked_transport_id != engine::military::kInvalidMilitaryId) {
            const auto* lnk = app.mil.find_army(sa->linked_transport_id);
            if (lnk != nullptr && lnk->is_alive() &&
                (lnk->owner_nation == pnat || is_devtools_enabled())) {
                id = lnk->id;
            }
        }
    };
    const std::uint32_t prev_sel = app.selected_army_id;
    resolve_linked(app.selected_army_id);
    if (app.selected_army_id != prev_sel) {
        app.ctx_focus_army = true;
    }
    for (std::uint32_t& mid : app.multi_sel_armies) {
        resolve_linked(mid);
    }
}

bool is_ctx_bar_visible(const IronFrontApp& app) noexcept {
    if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) return false;
    if (app.show_main_menu || app.show_scenario_panel) return false;
    if (!app.multi_sel_armies.empty() || !app.multi_sel_provs.empty()) return true;
    if (app.ctx_focus_army) {
        const auto* sa = app.mil.find_army(app.selected_army_id);
        if (sa != nullptr && sa->is_alive()) return true;
    }
    return app.render_opts.selected_province != engine::world::kNoProvince &&
           app.render_opts.selected_province < app.world.provinces.size();
}

bool handle_top_bar_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (ly >= kTopBarHeight) return false;
    // Clic en alguno de los 8 recursos superiores -> abre ventana Economía enfocada
    for (int ri = 0; ri < 8; ++ri) {
        const int rx = kTopResStartX + ri * kTopResSlotW;
        if (lx >= rx && lx < rx + kTopResSlotW - 2 && ly >= 2 && ly < 32) {
            app.econ_ui.tab = engine::runtime::EconomyUiTab::Resources;
            app.econ_ui.focused_resource = static_cast<engine::economy::ResourceId>(ri);
            open_screen_exclusive(app, engine::runtime::ScreenMode::Economy);
            return true;
        }
    }
    if (point_in_button(lx, ly, kTopBtnPause)) {
        app.sim.toggle_pause();
        app.feedback.push(
            engine::runtime::FeedbackLifecycle::Executed,
            engine::runtime::FeedbackTone::Info,
            engine::runtime::FeedbackCategory::UI,
            app.sim.is_paused() ? "Simulación pausada" : "Simulación reanudada",
            "",
            engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kTopBtn1x)) {
        app.speed_preset_index = 0; // 1M/S (1x = 1 min/s)
        app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
        app.sim.resume();
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kTopBtn2x)) {
        app.speed_preset_index = 2; // 1H/S (2x = 1 h/s)
        app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
        app.sim.resume();
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kTopBtn3x)) {
        app.speed_preset_index = 3; // 6H/S (3x = 6 h/s)
        app.sim.set_time_scale(kSpeedPresets[app.speed_preset_index].world_seconds_per_real_second);
        app.sim.resume();
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kTopBtnBell)) {
        if (app.spectator_mode) {
            app.show_alerts_popover = false;
            return true;
        }
        app.show_filters_drawer = false;
        app.feedback.show_audio_panel = false;
        app.feedback.show_history_panel = false;
        app.show_alerts_popover = !app.show_alerts_popover;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        if (app.show_alerts_popover) {
            app.newspaper.collect_events_now(app.sim.current_time());
            app.last_news_collect_time = app.sim.current_time();
            app.alerts_scroll = 0;
        }
        return true;
    }
    if (point_in_button(lx, ly, kTopBtnMenu)) {
        close_all_overlays(app);
        app.show_main_menu = true;
        app.wizard_step = 0;
        app.wizard_nation_id = active_player_nation(app);
        app.wizard_detail = app.real_detail;
        app.wizard_msg.clear();
        return true;
    }
    return true;
}

bool handle_left_rail_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) return false;
    for (int i = 0; i < 9; ++i) {
        const int cy = kRailStartY + i * kRailStepY;
        const int dx = lx - kRailCX;
        const int dy = ly - cy;
        if (dx * dx + dy * dy <= (kRailRadius + 2) * (kRailRadius + 2)) {
            app.selected_nation = active_player_nation(app);
            switch (i) {
                case 0: // Periódico (El Diario Europeo)
                    app.news_ui.tab = engine::runtime::NewspaperTab::Broadsheet;
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Newspaper);
                    break;
                case 1: // Diplomacia
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Diplomacy);
                    break;
                case 2: // Economía
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Economy);
                    break;
                case 3: // Mercado
                    open_screen_exclusive(app, engine::runtime::ScreenMode::WorldMarket);
                    break;
                case 4: // Coaliciones
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Coalitions);
                    break;
                case 5: // Inteligencia y Espionaje
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Intelligence);
                    break;
                case 6: // Provincias
                    open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceList);
                    break;
                case 7: // Generales / Alto Mando
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Generals);
                    break;
                case 8: // Ayuda / Tutorial
                    open_screen_exclusive(app, engine::runtime::ScreenMode::Help);
                    break;
                default: break;
            }
            return true;
        }
    }
    return false;
}

bool handle_filters_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) return false;
    if (point_in_button(lx, ly, kMapBtnAudio)) {
        app.show_filters_drawer = false;
        app.show_alerts_popover = false;
        app.feedback.show_history_panel = false;
        app.feedback.show_audio_panel = !app.feedback.show_audio_panel;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnHist)) {
        app.show_filters_drawer = false;
        app.show_alerts_popover = false;
        app.feedback.show_audio_panel = false;
        app.feedback.show_history_panel = !app.feedback.show_history_panel;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnLod)) {
        const int next_z = (app.camera.zoom() >= engine::runtime::kMaxMapZoom)
                               ? engine::runtime::kMinMapZoom
                               : (app.camera.zoom() + 1);
        set_map_zoom(app, next_z);
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnZoomOut)) {
        set_map_zoom(app, app.camera.zoom() - 1);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnZoomIn)) {
        set_map_zoom(app, app.camera.zoom() + 1);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnCenter)) {
        center_camera_on_nation(app, active_player_nation(app));
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (point_in_button(lx, ly, kMapBtnLayers)) {
        app.show_filters_drawer = !app.show_filters_drawer;
        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
        return true;
    }
    if (app.show_filters_drawer &&
        lx >= kFilterDrawerX && lx < kFilterDrawerX + kFilterDrawerW &&
        ly >= kFilterDrawerY && ly < kFilterDrawerY + kFilterDrawerH) {
        const int row = (ly - (kFilterDrawerY + 12)) / 18;
        switch (row) {
            case 0:
                app.real_layers.show_country_borders = !app.real_layers.show_country_borders;
                app.real_layers.show_regional_borders = app.real_layers.show_country_borders;
                app.render_opts.show_national_borders = app.real_layers.show_country_borders;
                app.render_opts.show_provincial_borders = app.real_layers.show_country_borders;
                app.map_dirty = true;
                break;
            case 1: app.real_layers.show_cities = !app.real_layers.show_cities; break;
            case 2:
                app.real_layers.show_rivers = !app.real_layers.show_rivers;
                app.map_dirty = true;
                break;
            case 3: app.real_layers.show_resources = !app.real_layers.show_resources; break;
            case 4: app.show_labels = !app.show_labels; break;
            case 5: app.filter_moral = !app.filter_moral; break;
            case 6: app.filter_armies = !app.filter_armies; break;
            case 7: app.filter_routes = !app.filter_routes; break;
            case 8: app.filter_buildings = !app.filter_buildings; break;
            case 9:
                app.filter_fog = !app.filter_fog;
                app.fog_dirty = true;
                break;
            default: break;
        }
        return true;
    }
    return false;
}

bool handle_ctx_bar_click(IronFrontApp& app, int lx, int ly) noexcept {
    if (!is_ctx_bar_visible(app) || ly < kCtxBarY) return false;
    const std::uint8_t pnat = active_player_nation(app);

    if (lx >= kCtxCloseX && lx < kCtxCloseX + 26 && ly >= kCtxCloseY && ly < kCtxCloseY + 18) {
        app.multi_sel_armies.clear();
        app.multi_sel_provs.clear();
        app.ctx_focus_army = false;
        app.render_opts.selected_province = engine::world::kNoProvince;
        app.map_dirty = true;
        return true;
    }

    // Selección múltiple
    if (!app.multi_sel_armies.empty() || !app.multi_sel_provs.empty()) {
        if (!app.multi_sel_armies.empty() && ly >= 514 && ly < 534) {
            if (lx >= 382 && lx < 448) {
                app.sync_target_pending = false;
                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Move) ? MilTargetMode::None : MilTargetMode::Move;
            } else if (lx >= 452 && lx < 514) {
                app.sync_target_pending = false;
                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::AttackMove) ? MilTargetMode::None : MilTargetMode::AttackMove;
            } else if (lx >= 518 && lx < 580) {
                if (app.multi_sel_armies.size() >= 2U) {
                    std::uint16_t common_dst = engine::world::kNoProvince;
                    bool same_dst = true;
                    bool any_atk = false;
                    for (std::uint32_t aid : app.multi_sel_armies) {
                        const auto* a = app.mil.find_army(aid);
                        if (a == nullptr || !a->is_alive()) continue;
                        const std::uint16_t dst = (a->delayed_destination_province < app.world.provinces.size())
                                                      ? a->delayed_destination_province
                                                      : a->destination_province;
                        if (dst >= app.world.provinces.size()) {
                            same_dst = false;
                            break;
                        }
                        if (common_dst == engine::world::kNoProvince) common_dst = dst;
                        else if (common_dst != dst) {
                            same_dst = false;
                            break;
                        }
                        if (a->attack_move || a->delayed_attack_move) any_atk = true;
                    }
                    if (same_dst && common_dst != engine::world::kNoProvince) {
                        app.mil.synchronize_armies_arrival(app.multi_sel_armies, common_dst, any_atk);
                        app.sync_target_pending = false;
                        app.mil_target_mode = MilTargetMode::None;
                    } else {
                        app.sync_target_pending = !app.sync_target_pending;
                        app.mil_target_mode = app.sync_target_pending ? MilTargetMode::Move : MilTargetMode::None;
                    }
                }
            } else if (lx >= 584 && lx < 638) {
                bool any_on = false;
                for (std::uint32_t aid : app.multi_sel_armies) {
                    if (const auto* a = app.mil.find_army(aid)) {
                        if (a->forced_march) { any_on = true; break; }
                    }
                }
                for (std::uint32_t aid : app.multi_sel_armies) {
                    app.mil.set_forced_march(aid, !any_on);
                }
            } else if (lx >= 642 && lx < 706) {
                app.selected_army_id = app.multi_sel_armies[0];
                app.army_ui.tab = engine::runtime::ArmyUiTab::Merge;
                app.army_ui.merge_checked = app.multi_sel_armies;
                app.army_ui.last_army_id = app.selected_army_id;
                open_screen_exclusive(app, engine::runtime::ScreenMode::ArmyDetails);
            } else if (lx >= 710 && lx < 762) {
                for (std::uint32_t aid : app.multi_sel_armies) {
                    app.mil.cancel_all_orders(aid);
                }
                app.sync_target_pending = false;
                app.mil_target_mode = MilTargetMode::None;
            } else if (lx >= 766 && lx < 828) {
                app.multi_sel_armies.clear();
                app.multi_sel_provs.clear();
                app.sync_target_pending = false;
                app.mil_target_mode = MilTargetMode::None;
            } else if (lx >= 832 && lx < 908) {
                if (const auto* a = app.mil.find_army(app.multi_sel_armies[0])) {
                    float wx = 0.0f, wy = 0.0f;
                    app.mil.army_world_position(*a, app.sim.current_time(), wx, wy);
                    app.camera.set_position(wx, wy);
                }
            }
            return true;
        }
        if (lx >= 760 && lx < 836 && ly >= 514 && ly < 534) {
            app.multi_sel_armies.clear();
            app.multi_sel_provs.clear();
            return true;
        }
        if (lx >= 840 && lx < 916 && ly >= 514 && ly < 534) {
            if (!app.multi_sel_provs.empty() && app.multi_sel_provs[0] < app.world.provinces.size()) {
                const auto& p = app.world.provinces[app.multi_sel_provs[0]];
                app.camera.set_position(p.center_x, p.center_y);
            }
            return true;
        }
        return true;
    }

    // Ejército seleccionado
    if (app.ctx_focus_army) {
        const auto* sa = app.mil.find_army(app.selected_army_id);
        if (sa == nullptr || !sa->is_alive()) return true;
        const bool is_own = (sa->owner_nation == pnat) || is_devtools_enabled();
        if (is_own && ly >= 514 && ly < 534) {
            if (lx >= 382 && lx < 424) {
                const std::int64_t cur_rem = (sa->delay_event_id != engine::simulation::kInvalidEventId &&
                                              sa->delay_until_time > app.sim.current_time())
                                                 ? (sa->delay_until_time - app.sim.current_time())
                                                 : 0;
                app.mil.set_move_delay(sa->id, cur_rem + 3600);
            } else if (lx >= 428 && lx < 490) {
                app.sync_target_pending = false;
                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Move) ? MilTargetMode::None : MilTargetMode::Move;
            } else if (lx >= 494 && lx < 556) {
                if (sa->bombard_active) {
                    app.mil.stop_bombardment(sa->id);
                    app.mil_target_mode = MilTargetMode::None;
                } else {
                    app.sync_target_pending = false;
                    app.mil_target_mode = (app.mil_target_mode == MilTargetMode::RangedAttack) ? MilTargetMode::None : MilTargetMode::RangedAttack;
                }
            } else if (lx >= 560 && lx < 622) {
                if (sa->domain == engine::military::UnitDomain::Naval && sa->is_carrying_troops()) {
                    const auto* nnode = app.mil.naval_graph().node(sa->naval_node_id);
                    const bool docked_here =
                        sa->location_province < app.world.provinces.size() &&
                        nnode != nullptr &&
                        nnode->province_id == sa->location_province;
                    if (docked_here &&
                        sa->amphibious_state != engine::military::AmphibiousState::Landing &&
                        sa->amphibious_state != engine::military::AmphibiousState::PreparingLanding) {
                        const std::uint16_t dp = sa->location_province;
                        const auto err = app.mil.order_naval_disembark_at_province(sa->id, dp);
                        app.mil_target_mode = MilTargetMode::None;
                        if (err.is_ok()) {
                            app.feedback.push(
                                engine::runtime::FeedbackLifecycle::Accepted,
                                engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Military,
                                "Desembarco iniciado",
                                "Tropas desembarcando en " + app.world.provinces[dp].name + ".",
                                engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                "", "", dp, true);
                        } else {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Military,
                                "Desembarco rechazado",
                                (err.message != nullptr) ? err.message : "No se pudo desembarcar.",
                                "Verifique el puerto o seleccione otra costa con DESEMB.",
                                true, dp);
                        }
                    } else {
                        app.sync_target_pending = false;
                        app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Disembark)
                                                  ? MilTargetMode::None
                                                  : MilTargetMode::Disembark;
                    }
                } else {
                    app.mil.set_forced_march(sa->id, !sa->forced_march);
                }
            } else if (lx >= 626 && lx < 692) {
                engine::runtime::reset_army_split_selection(app.army_ui, sa->id);
                app.army_ui.tab = engine::runtime::ArmyUiTab::Split;
                open_screen_exclusive(app, engine::runtime::ScreenMode::ArmyDetails);
            } else if (lx >= 696 && lx < 768) {
                app.army_ui.last_army_id = sa->id;
                app.army_ui.merge_checked.clear();
                app.army_ui.tab = engine::runtime::ArmyUiTab::Merge;
                open_screen_exclusive(app, engine::runtime::ScreenMode::ArmyDetails);
            } else if (lx >= 772 && lx < 840) {
                app.army_ui.last_army_id = sa->id;
                app.army_ui.tab = engine::runtime::ArmyUiTab::Details;
                open_screen_exclusive(app, engine::runtime::ScreenMode::ArmyDetails);
            } else if (lx >= 844 && lx < 916) {
                app.mil.cancel_all_orders(sa->id);
                app.sync_target_pending = false;
                app.mil_target_mode = MilTargetMode::None;
            }
        } else if (!is_own && lx >= 840 && lx < 916 && ly >= 514 && ly < 534) {
            float wx = 0.0f, wy = 0.0f;
            app.mil.army_world_position(*sa, app.sim.current_time(), wx, wy);
            app.camera.set_position(wx, wy);
        }
        return true;
    }

    // Provincia seleccionada (barra inferior estilo Supremacy 1914)
    const std::uint16_t pid = app.render_opts.selected_province;
    if (pid >= app.world.provinces.size()) return true;
    const auto& wp = app.world.provinces[pid];
    const bool is_own = (wp.nation_id == pnat) || is_devtools_enabled();

    // Clic en el banner superior de provincia (nombre) abre detalles / ciudad isométrica
    if (lx >= 180 && lx < 916 && ly >= kCtxBarY + 2 && ly < kCtxBarY + 20) {
        engine::runtime::close_quick_build_ui(app.quick_build_ui);
        open_province_city_view(app, pid);
        return true;
    }
    if (ly >= kCtxBarY + 24 && ly < kCtxBarY + 48) {
        if (is_own) {
            if (lx >= 374 && lx < 444) {
                // OBRAS -> menú flotante rápido en pestaña EDIFICIOS
                engine::runtime::close_combat_viewer(app.combat_ui);
                if (app.quick_build_ui.open &&
                    app.quick_build_ui.province_id == pid &&
                    app.quick_build_ui.tab == engine::runtime::QuickBuildTab::Buildings) {
                    engine::runtime::close_quick_build_ui(app.quick_build_ui);
                } else {
                    engine::runtime::open_quick_build_ui(
                        app.quick_build_ui, pid, engine::runtime::QuickBuildTab::Buildings);
                }
                return true;
            }
            if (lx >= 448 && lx < 528) {
                // PRODUCIR -> menú flotante rápido en pestaña TIERRA (con MAR/AIRE integradas)
                engine::runtime::close_combat_viewer(app.combat_ui);
                const bool same_unit_tab =
                    app.quick_build_ui.open &&
                    app.quick_build_ui.province_id == pid &&
                    app.quick_build_ui.tab != engine::runtime::QuickBuildTab::Buildings;
                if (same_unit_tab) {
                    engine::runtime::close_quick_build_ui(app.quick_build_ui);
                } else {
                    engine::runtime::open_quick_build_ui(
                        app.quick_build_ui, pid, engine::runtime::QuickBuildTab::Land);
                }
                return true;
            }
            if (lx >= 532 && lx < 596) {
                engine::runtime::close_quick_build_ui(app.quick_build_ui);
                open_province_city_view(app, pid);
                return true;
            }
            if (lx >= 600 && lx < 658) {
                engine::runtime::close_quick_build_ui(app.quick_build_ui);
                open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceList);
                return true;
            }
            const auto here = app.mil.armies_in_province(pid);
            std::uint32_t first_own = engine::military::kInvalidMilitaryId;
            for (std::uint32_t aid : here) {
                if (const auto* a = app.mil.find_army(aid)) {
                    if (a->is_alive() && (a->owner_nation == pnat || is_devtools_enabled())) {
                        first_own = aid;
                        break;
                    }
                }
            }
            if (first_own != engine::military::kInvalidMilitaryId && lx >= 662 && lx < 734) {
                engine::runtime::close_quick_build_ui(app.quick_build_ui);
                app.selected_army_id = first_own;
                app.ctx_focus_army = true;
                return true;
            }
            if (lx >= 740 && lx < 916) {
                // Tarjeta de obra / producción activa -> abre menú rápido en la pestaña adecuada
                engine::runtime::close_combat_viewer(app.combat_ui);
                engine::runtime::QuickBuildTab target_tab = engine::runtime::QuickBuildTab::Buildings;
                if (!app.pm.has_active_construction(pid)) {
                    for (const auto& po : app.mil.production_orders()) {
                        if (po.province_id != pid) continue;
                        const auto dom = engine::military::unit_def(app.mil.config(), po.unit_type).domain;
                        if (dom == engine::military::UnitDomain::Naval) {
                            target_tab = engine::runtime::QuickBuildTab::Naval;
                        } else if (dom == engine::military::UnitDomain::Air) {
                            target_tab = engine::runtime::QuickBuildTab::Air;
                        } else {
                            target_tab = engine::runtime::QuickBuildTab::Land;
                        }
                        break;
                    }
                }
                engine::runtime::open_quick_build_ui(app.quick_build_ui, pid, target_tab);
                return true;
            }
        } else if (lx >= 840 && lx < 916) {
            app.camera.set_position(wp.center_x, wp.center_y);
            return true;
        }
    }
    return true;
}

void poll_events(IronFrontApp& app) noexcept {
    SDL_Event event = {};
    while (SDL_PollEvent(&event) != 0) {
        ++app.input_event_stamp; // el gate de frame sucio redibuja tras cualquier entrada
        switch (event.type) {
            case SDL_QUIT:
                app.quit = true;
                break;

            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                    event.window.event == SDL_WINDOWEVENT_RESIZED) {
                    app.window_w = event.window.data1;
                    app.window_h = event.window.data2;
                }
                break;

            case SDL_TEXTINPUT:
                if (app.show_scenario_panel && app.country_search_focused &&
                    app.draft_mode == engine::geo::WorldGenerationMode::RealWorld) {
                    for (const char* p = event.text.text; *p != '\0'; ++p) {
                        const auto uc = static_cast<unsigned char>(*p);
                        if (uc >= 32U && uc < 127U && app.country_search.size() < 20U) {
                            app.country_search.push_back(*p);
                        }
                    }
                }
                break;

            case SDL_KEYDOWN: {
                const SDL_Keycode key = event.key.keysym.sym;
                if (app.show_scenario_panel && app.country_search_focused) {
                    if (key == SDLK_BACKSPACE && !app.country_search.empty()) {
                        app.country_search.pop_back();
                        break;
                    }
                    if (key == SDLK_RETURN || key == SDLK_ESCAPE) {
                        app.country_search_focused = false;
                        if (key == SDLK_ESCAPE) {
                            app.show_scenario_panel = false;
                        }
                        break;
                    }
                    // Permitir teclear letras en buscador de país aunque no dispare SDL_TEXTINPUT en headless
                    if (key >= SDLK_a && key <= SDLK_z && app.country_search.size() < 20U) {
                        app.country_search.push_back(static_cast<char>('A' + (key - SDLK_a)));
                        break;
                    }
                    if (key == SDLK_SPACE && !app.country_search.empty() && app.country_search.size() < 20U) {
                        app.country_search.push_back(' ');
                        break;
                    }
                }

                if (key == SDLK_LCTRL || key == SDLK_RCTRL) {
                    app.ctrl_held = true;
                    app.prov_ui.ctrl_held = true;
                    break;
                }
                if (key == SDLK_LSHIFT || key == SDLK_RSHIFT) {
                    app.shift_held = true;
                    break;
                }

                if (key == SDLK_LEFT || key == SDLK_a) {
                    app.pan_left = true;
                } else if (key == SDLK_RIGHT || key == SDLK_d) {
                    app.pan_right = true;
                } else if (key == SDLK_UP || key == SDLK_w) {
                    app.pan_up = true;
                } else if (key == SDLK_DOWN || key == SDLK_s) {
                    app.pan_down = true;
                } else if (key == SDLK_F1) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Help) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Help);
                        }
                    }
                } else if (is_devtools_enabled() && key == SDLK_i) {
                    app.show_info_panel = !app.show_info_panel;
                    if (app.show_info_panel) { app.show_sim_panel = false; app.show_mil_panel = false; app.show_ai_panel = false; }
                } else if (is_devtools_enabled() && key == SDLK_b) {
                    app.show_mil_panel = !app.show_mil_panel;
                    if (app.show_mil_panel) { app.show_info_panel = false; app.show_sim_panel = false; app.show_ai_panel = false; }
                } else if (key == SDLK_y) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Diplomacy) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Diplomacy);
                        }
                    }
                } else if (key == SDLK_o) {
                    if (app.show_his_panel) app.show_his_panel = false;
                    else { close_all_overlays(app); app.show_his_panel = true; }
                } else if (key == SDLK_q) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Coalitions) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Coalitions);
                        }
                    }
                } else if (key == SDLK_x) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Newspaper) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Newspaper);
                        }
                    }
                } else if (key == SDLK_F5) {
                    quick_save_scenario(app);
                } else if (key == SDLK_F9) {
                    quick_load_scenario(app);
                } else if (key == SDLK_F10) {
                    if (!app.show_main_menu) {
                        if (app.spectator_mode) exit_spectator_mode(app, false);
                        else enter_spectator_mode(app);
                    }
                } else if (key == SDLK_p) {
                    app.render_opts.show_provincial_borders = !app.render_opts.show_provincial_borders;
                    app.real_layers.show_regional_borders = !app.real_layers.show_regional_borders;
                    app.map_dirty = true;
                } else if (key == SDLK_n) {
                    app.render_opts.show_national_borders = !app.render_opts.show_national_borders;
                    app.real_layers.show_country_borders = !app.real_layers.show_country_borders;
                    app.map_dirty = true;
                } else if (key == SDLK_l) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceList) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceList);
                        }
                    }
                } else if (key == SDLK_m) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::WorldMarket) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::WorldMarket);
                        }
                    }
                } else if (key == SDLK_z) {
                    const int next_z = (app.camera.zoom() >= engine::runtime::kMaxMapZoom)
                                           ? engine::runtime::kMinMapZoom
                                           : (app.camera.zoom() + 1);
                    set_map_zoom(app, next_z);
                } else if (key == SDLK_EQUALS || key == SDLK_PLUS || key == SDLK_KP_PLUS) {
                    set_map_zoom(app, app.camera.zoom() + 1);
                } else if (key == SDLK_MINUS || key == SDLK_KP_MINUS) {
                    set_map_zoom(app, app.camera.zoom() - 1);
                } else if (key == SDLK_1) {
                    app.display_scale_pref = 1;
                    apply_display_scale(app);
                } else if (key == SDLK_2) {
                    app.display_scale_pref = 2;
                    apply_display_scale(app);
                } else if (key == SDLK_r) {
                    if (app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceCity) {
                        app.prov_ui.iso_cam.zoom = 1;
                        app.prov_ui.iso_cam.pan_x = 0.0f;
                        app.prov_ui.iso_cam.pan_y = 0.0f;
                    } else {
                        reset_camera(app);
                    }
                } else if (key == SDLK_c) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Economy) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Economy);
                        }
                    }
                } else if (is_devtools_enabled() && key == SDLK_t) {
                    app.show_sim_panel = !app.show_sim_panel;
                    if (app.show_sim_panel) { app.show_info_panel = false; app.show_mil_panel = false; app.show_ai_panel = false; }
                } else if (key == SDLK_k || key == SDLK_SPACE) {
                    if (!app.show_main_menu) app.sim.toggle_pause();
                } else if (key == SDLK_f) {
                    cycle_sim_speed(app);
                } else if (key == SDLK_g) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::Generals) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_screen_exclusive(app, engine::runtime::ScreenMode::Generals);
                        }
                    }
                } else if (is_devtools_enabled() && key == SDLK_F8) {
                    app.show_naval_graph = !app.show_naval_graph;
                } else if (is_devtools_enabled() && key == SDLK_h) {
                    app.sim.step_one_hour();
                } else if (is_devtools_enabled() && key == SDLK_j) {
                    app.sim.step_one_day();
                } else if (is_devtools_enabled() && key == SDLK_u) {
                    app.sim.advance_by_seconds(engine::simulation::kSecondsPerDay * 5);
                } else if (is_devtools_enabled() && key == SDLK_e) {
                    schedule_dev_probe_event(app);
                } else if (key == SDLK_F2) {
                    app.tooltip_mgr.lock_current();
                } else if (!is_devtools_enabled() && key == SDLK_TAB) {
                    app.tooltip_mgr.lock_current();
                } else if (is_devtools_enabled() && key == SDLK_TAB) {
                    if (!app.world.nations.empty()) {
                        app.selected_nation = static_cast<std::uint8_t>(
                            (static_cast<std::size_t>(app.selected_nation) + 1U) % app.world.nations.size());
                    }
                } else if (key == SDLK_v) {
                    if (!app.show_main_menu) {
                        if (app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceCity) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else {
                            open_province_city_view(app, app.render_opts.selected_province);
                        }
                    }
                } else if (key == SDLK_ESCAPE) {
                    if (app.box_selecting || app.lclick_lasso_armed) {
                        app.lclick_lasso_armed = false;
                        app.box_selecting = false;
                        app.lasso_points.clear();
                    } else if (app.tooltip_mgr.pop_or_clear()) {
                        // Cierra solo el tooltip anidado superior sin cerrar paneles.
                    } else if (app.show_spectator_setup_modal) {
                        app.show_spectator_setup_modal = false;
                    } else if (app.show_options_modal) {
                        app.show_options_modal = false;
                    } else if (app.show_benchmark_modal) {
                        app.show_benchmark_modal = false;
                        app.show_main_menu = true;
                    } else if (app.show_alerts_popover) {
                        app.show_alerts_popover = false;
                    } else if (app.mil_target_mode != MilTargetMode::None) {
                        app.mil_target_mode = MilTargetMode::None;
                        app.pending_deploy_general_id = engine::military::kInvalidGeneralId;
                    } else if (app.show_filters_drawer) {
                        app.show_filters_drawer = false;
                    } else if (find_active_conflict_defeat(app) != nullptr) {
                        confirm_and_close_defeat_modal(app);
                    } else if (app.victory.has_ended() && !app.vic_end_modal_dismissed) {
                        app.vic_end_modal_dismissed = true;
                    } else if (app.show_ai_panel) {
                        app.show_ai_panel = false;
                    } else if (app.show_vic_panel) {
                        app.show_vic_panel = false;
                    } else if (app.show_his_panel) {
                        app.show_his_panel = false;
                    } else if (app.show_scenario_panel) {
                        app.show_scenario_panel = false;
                        app.country_search_focused = false;
                    } else if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (app.quick_build_ui.open) {
                        engine::runtime::close_quick_build_ui(app.quick_build_ui);
                    } else if (app.combat_ui.open) {
                        engine::runtime::close_combat_viewer(app.combat_ui);
                    } else if (!app.multi_sel_armies.empty() || !app.multi_sel_provs.empty()) {
                        app.multi_sel_armies.clear();
                        app.multi_sel_provs.clear();
                    } else {
                        app.render_opts.selected_province = engine::world::kNoProvince;
                        app.ctx_focus_army = false;
                        app.map_dirty = true;
                    }
                }
                break;
            }

            case SDL_KEYUP: {
                const SDL_Keycode key = event.key.keysym.sym;
                if (key == SDLK_LCTRL || key == SDLK_RCTRL) {
                    app.ctrl_held = false;
                    app.prov_ui.ctrl_held = false;
                }
                if (key == SDLK_LSHIFT || key == SDLK_RSHIFT) {
                    app.shift_held = false;
                }
                if (key == SDLK_LEFT || key == SDLK_a) app.pan_left = false;
                else if (key == SDLK_RIGHT || key == SDLK_d) app.pan_right = false;
                else if (key == SDLK_UP || key == SDLK_w) app.pan_up = false;
                else if (key == SDLK_DOWN || key == SDLK_s) app.pan_down = false;
                break;
            }

            case SDL_MOUSEWHEEL:
                if (!app.show_main_menu && !app.show_scenario_panel) {
                    if (const auto* def_m = find_active_conflict_defeat(app)) {
                        const int max_s = std::max(0, static_cast<int>(def_m->spoils.size()) - kDefeatMaxRows);
                        app.defeat_modal_scroll = std::clamp(app.defeat_modal_scroll - event.wheel.y, 0, max_s);
                    } else if (app.show_alerts_popover) {
                        app.alerts_scroll = std::max(0, app.alerts_scroll - event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::WorldMarket) {
                        engine::runtime::handle_market_ui_wheel(app.market_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Newspaper) {
                        engine::runtime::handle_newspaper_ui_wheel(app.news_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Economy) {
                        engine::runtime::handle_economy_ui_wheel(app.econ_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Diplomacy) {
                        engine::runtime::handle_diplomacy_ui_wheel(app.diplo_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Coalitions) {
                        engine::runtime::handle_coalitions_ui_wheel(app.col_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Intelligence) {
                        engine::runtime::handle_intel_ui_wheel(app.intel_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::ArmyDetails) {
                        engine::runtime::handle_army_ui_wheel(app.army_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Generals) {
                        engine::runtime::handle_generals_ui_wheel(app.generals_ui, event.wheel.y);
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::Help) {
                        // Sin scroll por rueda en el manual
                    } else if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap) {
                        engine::runtime::handle_province_ui_wheel(app.prov_ui, event.wheel.y);
                    } else if (app.quick_build_ui.open) {
                        const auto qb_ctx = make_quick_build_ui_ctx(app);
                        engine::runtime::handle_quick_build_ui_wheel(app.quick_build_ui, qb_ctx, event.wheel.y);
                    } else if (app.combat_ui.open) {
                        engine::runtime::handle_combat_ui_wheel(app.combat_ui, app.mouse_lx, app.mouse_ly, event.wheel.y);
                    } else {
                        if (event.wheel.y > 0) set_map_zoom(app, app.camera.zoom() + 1);
                        else if (event.wheel.y < 0) set_map_zoom(app, app.camera.zoom() - 1);
                    }
                }
                break;

            case SDL_MOUSEMOTION: {
                int lx = event.motion.x;
                int ly = event.motion.y;
                if (app.display_scale_pref == 1) {
                    lx -= (app.window_w - kLogicalWidth) / 2;
                    ly -= (app.window_h - kLogicalHeight) / 2;
                }
                app.mouse_lx = lx;
                app.mouse_ly = ly;

                if ((app.lclick_lasso_armed || app.box_selecting) && !app.show_main_menu &&
                    app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
                    const int clx = std::max(0, std::min(kLogicalWidth - 1, lx));
                    const int cly = std::max(kTopBarHeight, std::min(kTopBarHeight + kMapViewHeight - 1, ly));
                    if (!app.box_selecting) {
                        const int dx0 = clx - app.box_x0;
                        const int dy0 = cly - app.box_y0;
                        if (dx0 * dx0 + dy0 * dy0 > 36) {
                            app.box_selecting = true;
                        }
                    }
                    app.box_x1 = clx;
                    app.box_y1 = cly;
                    if (app.box_selecting) {
                        if (app.lasso_points.empty()) {
                            app.lasso_points.push_back(engine::runtime::LassoPoint{app.box_x0, app.box_y0});
                        }
                        const auto& last_pt = app.lasso_points.back();
                        const int dlx = clx - last_pt.x;
                        const int dly = cly - last_pt.y;
                        if (dlx * dlx + dly * dly >= 16 && app.lasso_points.size() < 512U) {
                            app.lasso_points.push_back(engine::runtime::LassoPoint{clx, cly});
                        }
                    }
                } else if (app.rclick_active && !app.rclick_moved) {
                    const int dx0 = lx - app.rclick_start_x;
                    const int dy0 = ly - app.rclick_start_y;
                    if (dx0 * dx0 + dy0 * dy0 > 36) {
                        app.rclick_moved = true;
                        app.dragging = true;
                        app.drag_last_x = lx;
                        app.drag_last_y = ly;
                    }
                } else if (app.dragging && !app.show_main_menu) {
                    if (app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceCity) {
                        const float dx = static_cast<float>(lx - app.drag_last_x);
                        const float dy = static_cast<float>(ly - app.drag_last_y);
                        app.prov_ui.iso_cam.pan_x = std::max(-120.0f, std::min(120.0f, app.prov_ui.iso_cam.pan_x + dx));
                        app.prov_ui.iso_cam.pan_y = std::max(-90.0f, std::min(90.0f, app.prov_ui.iso_cam.pan_y + dy));
                        app.drag_last_x = lx;
                        app.drag_last_y = ly;
                    } else if (app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
                        const float z = static_cast<float>(app.camera.zoom());
                        const float dx = static_cast<float>(lx - app.drag_last_x) / z;
                        const float dy = static_cast<float>(ly - app.drag_last_y) / z;
                        app.camera.move(-dx, -dy);
                        app.drag_last_x = lx;
                        app.drag_last_y = ly;
                    }
                } else if (!app.show_main_menu && !app.show_scenario_panel &&
                           (app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceCity ||
                            app.prov_ui.screen == engine::runtime::ScreenMode::ProvinceList)) {
                    const auto pctx = make_province_ui_ctx(app);
                    engine::runtime::update_province_ui_hover(app.prov_ui, pctx, lx, ly - kModalYShift);
                }
                break;
            }

            case SDL_MOUSEBUTTONDOWN: {
                int lx = event.button.x;
                int ly = event.button.y;
                if (app.display_scale_pref == 1) {
                    lx -= (app.window_w - kLogicalWidth) / 2;
                    ly -= (app.window_h - kLogicalHeight) / 2;
                }
                app.mouse_lx = lx;
                app.mouse_ly = ly;

                if (app.show_main_menu) {
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        if (app.show_spectator_setup_modal) {
                            const int sx_m = 250, sy_m = 104, sw_m = 460;
                            if (lx >= sx_m + sw_m - 28 && lx < sx_m + sw_m - 8 && ly >= sy_m + 8 && ly < sy_m + 26) {
                                app.show_spectator_setup_modal = false;
                            } else if (lx >= sx_m + 24 && lx < sx_m + 224 && ly >= sy_m + 56 && ly < sy_m + 82) {
                                app.selected_scenario = engine::politics::ScenarioId::Europe1908;
                            } else if (lx >= sx_m + 236 && lx < sx_m + 436 && ly >= sy_m + 56 && ly < sy_m + 82) {
                                app.selected_scenario = engine::politics::ScenarioId::WorldInFlames1920;
                            } else if (lx >= sx_m + 24 && lx < sx_m + 224 && ly >= sy_m + 108 && ly < sy_m + 134) {
                                app.spectator_detail = engine::geo::AdminDetailLevel::Admin1;
                            } else if (lx >= sx_m + 236 && lx < sx_m + 436 && ly >= sy_m + 108 && ly < sy_m + 134) {
                                app.spectator_detail = engine::geo::AdminDetailLevel::Country;
                            } else if (lx >= sx_m + 24 && lx < sx_m + 436 && ly >= sy_m + 166 && ly < sy_m + 196) {
                                const bool is_1920_spec = (app.selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
                                app.show_spectator_setup_modal = false;
                                load_real_scenario(app, app.real_year, app.spectator_detail, false);
                                if (!is_1920_spec) {
                                    engine::politics::ScenarioSetupConfig spec_cfg;
                                    spec_cfg.mode = engine::politics::ScenarioPresetMode::HistoricalDefault1908;
                                    engine::politics::apply_scenario_setup_1908(
                                        app.world, app.sim, app.econ, app.mil, app.pm, app.politics, spec_cfg);
                                }
                                enter_spectator_mode(app);
                            } else if (lx >= sx_m + 24 && lx < sx_m + 436 && ly >= sy_m + 220 && ly < sy_m + 250) {
                                app.show_spectator_setup_modal = false;
                                load_real_scenario(app, app.real_year, app.spectator_detail, true);
                                engine::politics::ScenarioSetupConfig spec_cfg;
                                spec_cfg.mode = engine::politics::ScenarioPresetMode::BalancedStart;
                                engine::politics::apply_scenario_setup_1908(
                                    app.world, app.sim, app.econ, app.mil, app.pm, app.politics, spec_cfg);
                                enter_spectator_mode(app);
                            } else if (lx >= sx_m + 160 && lx < sx_m + 300 && ly >= sy_m + 282 && ly < sy_m + 308) {
                                app.show_spectator_setup_modal = false;
                            }
                        } else if (app.show_options_modal) {
                            const int ox_m = 300, oy_m = 160, ow_m = 360;
                            if (lx >= ox_m + ow_m - 28 && lx < ox_m + ow_m - 8 && ly >= oy_m + 8 && ly < oy_m + 26) {
                                app.show_options_modal = false;
                            } else if (lx >= ox_m + 24 && lx < ox_m + 174 && ly >= oy_m + 62 && ly < oy_m + 88) {
                                app.display_scale_pref = 2;
                                apply_display_scale(app);
                            } else if (lx >= ox_m + 186 && lx < ox_m + 336 && ly >= oy_m + 62 && ly < oy_m + 88) {
                                app.display_scale_pref = 1;
                                apply_display_scale(app);
                            } else if (lx >= ox_m + 24 && lx < ox_m + 336 && ly >= oy_m + 104 && ly < oy_m + 130) {
                                app.show_labels = !app.show_labels;
                            } else if (lx >= ox_m + 110 && lx < ox_m + 250 && ly >= oy_m + 168 && ly < oy_m + 194) {
                                app.show_options_modal = false;
                            }
                        } else if (app.show_benchmark_modal) {
                            const int bx_m = 230, by_m = 140, bw_m = 500, bh_m = 360;
                            // X de cerrar (arriba a la derecha)
                            if (lx >= bx_m + bw_m - 28 && lx < bx_m + bw_m - 8 && ly >= by_m + 8 && ly < by_m + 26) {
                                app.show_benchmark_modal = false;
                                app.show_main_menu = true;
                            } else if (lx >= bx_m + bw_m / 2 - 70 && lx < bx_m + bw_m / 2 + 70 &&
                                       ly >= by_m + bh_m - 40 && ly < by_m + bh_m - 14) {
                                app.show_benchmark_modal = false;
                                app.show_main_menu = true;
                            }
                        } else {
                            handle_main_menu_click(app, lx, ly);
                        }
                    }
                    break;
                }

                if (!app.spectator_mode && find_active_conflict_defeat(app) != nullptr && !app.show_scenario_panel &&
                    event.button.button == SDL_BUTTON_LEFT) {
                    if (handle_defeat_modal_click(app, lx, ly)) {
                        break;
                    }
                }

                if (app.quick_build_ui.open &&
                    app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
                    !app.show_scenario_panel &&
                    event.button.button == SDL_BUTTON_LEFT &&
                    ly >= kTopBarHeight && ly < kCtxBarY) {
                    auto qb_ctx = make_quick_build_ui_ctx(app);
                    if (engine::runtime::handle_quick_build_ui_click(app.quick_build_ui, qb_ctx, lx, ly)) {
                        if (qb_ctx.action_out == engine::runtime::QuickBuildAction::OpenCityView) {
                            open_province_city_view(app, app.quick_build_ui.province_id);
                        } else if (qb_ctx.action_out == engine::runtime::QuickBuildAction::FeedbackSuccess) {
                            app.feedback.push(
                                engine::runtime::FeedbackLifecycle::Accepted,
                                engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Construction,
                                "Orden procesada",
                                qb_ctx.action_msg.c_str(),
                                engine::runtime::AudioEventKind::ConstructionStarted);
                        } else if (qb_ctx.action_out == engine::runtime::QuickBuildAction::FeedbackError) {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Construction,
                                "Orden rechazada",
                                qb_ctx.action_msg.c_str());
                        }
                        break;
                    }
                }

                if (app.combat_ui.open &&
                    app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
                    !app.show_scenario_panel &&
                    event.button.button == SDL_BUTTON_LEFT) {
                    auto cb_ctx = make_combat_ui_ctx(app);
                    if (engine::runtime::handle_combat_ui_click(app.combat_ui, cb_ctx, lx, ly)) {
                        if (cb_ctx.action_out == engine::runtime::CombatUiAction::CenterOnCoords) {
                            app.camera.set_position(cb_ctx.focus_wx, cb_ctx.focus_wy);
                            app.map_dirty = true;
                        } else if (cb_ctx.action_out == engine::runtime::CombatUiAction::SelectArmy &&
                                   cb_ctx.target_army_id != engine::military::kInvalidMilitaryId) {
                            app.selected_army_id = cb_ctx.target_army_id;
                            app.multi_sel_armies.clear();
                            app.ctx_focus_army = true;
                            engine::runtime::close_combat_viewer(app.combat_ui);
                        } else if (cb_ctx.action_out == engine::runtime::CombatUiAction::RetreatArmy &&
                                   cb_ctx.target_army_id != engine::military::kInvalidMilitaryId) {
                            const auto err = app.mil.order_retreat(cb_ctx.target_army_id);
                            if (err.is_ok()) {
                                app.feedback.push(
                                    engine::runtime::FeedbackLifecycle::Accepted,
                                    engine::runtime::FeedbackTone::Warning,
                                    engine::runtime::FeedbackCategory::Military,
                                    "Retirada ordenada",
                                    "La fuerza se retira del combate.",
                                    engine::runtime::AudioEventKind::MilitaryOrderAccepted);
                                engine::runtime::close_combat_viewer(app.combat_ui);
                            } else {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Retirada rechazada",
                                    (err.message != nullptr) ? err.message : "No hay ruta de retirada segura.");
                            }
                        }
                        break;
                    }
                }

                if (!app.spectator_mode && app.victory.has_ended() && !app.vic_end_modal_dismissed && !app.show_scenario_panel &&
                    event.button.button == SDL_BUTTON_LEFT &&
                    lx >= kEndX && lx < (kEndX + kEndW) && ly >= kEndY && ly < (kEndY + kEndH)) {
                    if (point_in_button(lx, ly, kEndBtnNewGame)) {
                        app.vic_end_modal_dismissed = true;
                        app.show_main_menu = true;
                        app.wizard_step = 0;
                    } else if (point_in_button(lx, ly, kEndBtnHistory)) {
                        app.vic_end_modal_dismissed = true;
                        app.show_vic_panel = true;
                        app.vic_subview = 2;
                        app.vic_page = 0;
                    } else if (point_in_button(lx, ly, kEndBtnContinue)) {
                        app.vic_end_modal_dismissed = true;
                    }
                    break;
                }

                if (event.button.button == SDL_BUTTON_RIGHT) {
                    app.rclick_active = true;
                    app.rclick_moved = false;
                    app.rclick_start_x = lx;
                    app.rclick_start_y = ly;
                    app.drag_last_x = lx;
                    app.drag_last_y = ly;
                    break;
                }
                if (event.button.button == SDL_BUTTON_MIDDLE) {
                    app.dragging = true;
                    app.drag_last_x = lx;
                    app.drag_last_y = ly;
                    break;
                }
                if (event.button.button != SDL_BUTTON_LEFT) {
                    break;
                }

                // Desbloqueo diferido de audio WebAudio/SDL2 en el primer gesto del usuario.
                app.feedback.unlock_audio();

                // 0. Tooltips anidados bloqueados (CK3): solo consumen clic si cae dentro de la tarjeta.
                if (app.tooltip_mgr.try_click(lx, ly)) {
                    break;
                }
                // 0b. Toasts y paneles de audio/historial de feedback.
                {
                    std::uint16_t fb_prov = engine::world::kNoProvince;
                    if ((!app.spectator_mode && app.feedback.handle_toast_click(lx, ly, 0, 0, &fb_prov)) ||
                        app.feedback.handle_panel_click(lx, ly, 0, 0, &fb_prov)) {
                        if (fb_prov != engine::world::kNoProvince && fb_prov < app.world.provinces.size()) {
                            app.render_opts.selected_province = fb_prov;
                            app.ctx_focus_army = false;
                            app.camera.set_position(app.world.provinces[fb_prov].center_x, app.world.provinces[fb_prov].center_y);
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                            app.map_dirty = true;
                        }
                        break;
                    }
                }

                // 1. Barra superior permanente de identidad, recursos y reloj
                if (handle_top_bar_click(app, lx, ly)) {
                    break;
                }
                // 1b. Desplegable del Centro de Alertas bajo la campana
                if (handle_alerts_popover_click(app, lx, ly)) {
                    break;
                }
                // 1c. Tira y cuadro resumen de Modo Espectador (IA vs IA)
                if (handle_spectator_hud_click(app, lx, ly)) {
                    break;
                }

                // 2. Modal de selector de escenarios
                if (point_in_scenario_panel(app, lx, ly)) {
                    app.country_search_focused = false;
                    if (point_in_button(lx, ly, kScenBtnClose)) {
                        app.show_scenario_panel = false;
                    } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnModeProc)) {
                        app.draft_mode = engine::geo::WorldGenerationMode::Procedural;
                    } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnModeReal)) {
                        app.draft_mode = engine::geo::WorldGenerationMode::RealWorld;
                    } else if (app.draft_mode == engine::geo::WorldGenerationMode::RealWorld) {
                        const auto* dp = draft_real_period(app);
                        if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnSearchBox)) {
                            app.country_search_focused = true;
                        } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnSearchClr)) {
                            app.country_search.clear();
                        } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnYear2026)) {
                            app.draft_year = 2026;
                            if (const auto* np = draft_real_period(app)) {
                                if (!np->supports_level(app.draft_detail)) app.draft_detail = np->default_level;
                            }
                        } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnYear1989)) {
                            app.draft_year = 1989;
                            if (const auto* np = draft_real_period(app)) {
                                if (!np->supports_level(app.draft_detail)) app.draft_detail = np->default_level;
                            }
                        } else if (kEnableLegacyModesAndScenarios && point_in_button(lx, ly, kScenBtnYear1936)) {
                            app.draft_year = 1936;
                            if (const auto* np = draft_real_period(app)) {
                                if (!np->supports_level(app.draft_detail)) app.draft_detail = np->default_level;
                            }
                        } else if (point_in_button(lx, ly, kEnableLegacyModesAndScenarios
                                       ? kScenBtnYear1914
                                       : HudButton{kScenX + 10, kScenBtnYear1914.y, 176, kScenBtnYear1914.h, ""})) {
                            app.draft_year = 1914;
                            if (const auto* np = draft_real_period(app)) {
                                if (!np->supports_level(app.draft_detail)) app.draft_detail = np->default_level;
                            }
                        } else if (dp != nullptr && point_in_button(lx, ly, kScenBtnLvl0) &&
                                   dp->supports_level(engine::geo::AdminDetailLevel::Country)) {
                            app.draft_detail = engine::geo::AdminDetailLevel::Country;
                        } else if (dp != nullptr && point_in_button(lx, ly, kScenBtnLvl1) &&
                                   dp->supports_level(engine::geo::AdminDetailLevel::Admin1)) {
                            app.draft_detail = engine::geo::AdminDetailLevel::Admin1;
                        } else if (kEnableLegacyModesAndScenarios && dp != nullptr && point_in_button(lx, ly, kScenBtnLvl2) &&
                                   dp->supports_level(engine::geo::AdminDetailLevel::Admin2)) {
                            app.draft_detail = engine::geo::AdminDetailLevel::Admin2;
                        } else if (kEnableLegacyModesAndScenarios && dp != nullptr && point_in_button(lx, ly, kScenBtnLvl3) &&
                                   dp->supports_level(engine::geo::AdminDetailLevel::SubdividedApprox)) {
                            app.draft_detail = engine::geo::AdminDetailLevel::SubdividedApprox;
                        } else if (point_in_button(lx, ly, kScenBtnGeomToggle)) {
                            app.draft_use_orig_geom = !app.draft_use_orig_geom;
                        } else if (point_in_button(lx, ly, kScenBtnOpenSrc)) {
                            app.show_scenario_panel = false;
                            app.show_info_panel = true;
                            app.show_sim_panel = false;
                            app.info_tab = InfoTab::Sources;
                            app.info_page = 0;
                        } else if (point_in_button(lx, ly, kScenBtnApply)) {
                            app.real_layers.use_original_geometry = app.draft_use_orig_geom;
                            if (load_real_scenario(app, app.draft_year, app.draft_detail)) {
                                app.show_scenario_panel = false;
                            }
                        }
                    } else if (kEnableLegacyModesAndScenarios) {
                        if (point_in_button(lx, ly, kScenBtnSeedPrev)) {
                            app.curated_index = (app.curated_index + kCuratedSeedCount - 1) % kCuratedSeedCount;
                            app.current_seed = kCuratedSeeds[app.curated_index];
                        } else if (point_in_button(lx, ly, kScenBtnSeedNext)) {
                            app.curated_index = (app.curated_index + 1) % kCuratedSeedCount;
                            app.current_seed = kCuratedSeeds[app.curated_index];
                        } else if (point_in_button(lx, ly, kScenBtnSeedRand)) {
                            app.current_seed = 1000ULL + app.seed_rng.next_bounded(9000U);
                        } else if (point_in_button(lx, ly, kScenBtnApply)) {
                            regenerate_world(app, app.current_seed);
                            app.show_scenario_panel = false;
                        }
                    }
                    break;
                }

                // 2b. Vistas a pantalla completa / modales dedicados
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Economy && ly >= kTopBarHeight) {
                    bool close_req = false;
                    bool market_req = false;
                    const std::uint8_t pnat = active_player_nation(app);
                    const auto* ne_before = app.econ.nation_economy(pnat);
                    const engine::economy::NationalEconomy econ_before =
                        (ne_before != nullptr) ? *ne_before : engine::economy::NationalEconomy{};
                    const bool had_before = (ne_before != nullptr);
                    const engine::runtime::EconomyUiTab tab_before = app.econ_ui.tab;
                    auto ectx = make_economy_ui_ctx(app, &close_req, &market_req);
                    engine::runtime::handle_economy_ui_click(app.econ_ui, ectx, lx, ly);
                    if (had_before) {
                        const auto* ne_after = app.econ.nation_economy(pnat);
                        if (ne_after != nullptr) {
                            auto push_pct_delta = [&](const char* lbl, std::int32_t ov, std::int32_t nv, bool immediate) {
                                if (ov != nv) {
                                    app.feedback.push_value_change(
                                        engine::runtime::FeedbackCategory::Economy,
                                        lbl,
                                        std::to_string(ov) + "%",
                                        std::to_string(nv) + "%",
                                        immediate,
                                        engine::runtime::AudioEventKind::Confirm);
                                }
                            };
                            push_pct_delta("Impuestos", econ_before.sliders.tax_rate_pct, ne_after->sliders.tax_rate_pct, false);
                            push_pct_delta("Racionamiento", econ_before.sliders.rationing_pct, ne_after->sliders.rationing_pct, false);
                            push_pct_delta("Consumo de grano", econ_before.sliders.grain_share_pct, ne_after->sliders.grain_share_pct, false);
                            push_pct_delta("Consumo de carbón", econ_before.sliders.coal_share_pct, ne_after->sliders.coal_share_pct, false);
                            push_pct_delta("Consumo de petróleo", econ_before.sliders.oil_share_pct, ne_after->sliders.oil_share_pct, false);
                            if (econ_before.ic_sliders.auto_manage != ne_after->ic_sliders.auto_manage) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Gestión automática CI",
                                    econ_before.ic_sliders.auto_manage ? "Activa" : "Manual",
                                    ne_after->ic_sliders.auto_manage ? "Activa" : "Manual",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            if (econ_before.ic_sliders.prioritize_consumer_goods != ne_after->ic_sliders.prioritize_consumer_goods) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Prioridad bienes de consumo",
                                    econ_before.ic_sliders.prioritize_consumer_goods ? "Sí" : "No",
                                    ne_after->ic_sliders.prioritize_consumer_goods ? "Sí" : "No",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            if (econ_before.ic_sliders.prioritize_reinforcements != ne_after->ic_sliders.prioritize_reinforcements) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Prioridad refuerzos",
                                    econ_before.ic_sliders.prioritize_reinforcements ? "Sí" : "No",
                                    ne_after->ic_sliders.prioritize_reinforcements ? "Sí" : "No",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            if (econ_before.reserve_policy.critical_days != ne_after->reserve_policy.critical_days) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Reserva crítica",
                                    std::to_string(econ_before.reserve_policy.critical_days) + " d",
                                    std::to_string(ne_after->reserve_policy.critical_days) + " d",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            if (econ_before.reserve_policy.desired_days != ne_after->reserve_policy.desired_days) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Reserva deseada",
                                    std::to_string(econ_before.reserve_policy.desired_days) + " d",
                                    std::to_string(ne_after->reserve_policy.desired_days) + " d",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            if (econ_before.reserve_policy.max_days != ne_after->reserve_policy.max_days) {
                                app.feedback.push_value_change(
                                    engine::runtime::FeedbackCategory::Economy,
                                    "Reserva máxima",
                                    std::to_string(econ_before.reserve_policy.max_days) + " d",
                                    std::to_string(ne_after->reserve_policy.max_days) + " d",
                                    true,
                                    engine::runtime::AudioEventKind::Confirm);
                            }
                            for (std::size_t k = 0U; k < engine::economy::kIcCategoryCount; ++k) {
                                if (econ_before.ic_sliders.share_pct[k] != ne_after->ic_sliders.share_pct[k]) {
                                    app.feedback.play_sound(engine::runtime::AudioEventKind::Confirm);
                                    break;
                                }
                            }
                        }
                    }
                    if (tab_before != app.econ_ui.tab) {
                        app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                    }
                    if (market_req) {
                        open_screen_exclusive(app, engine::runtime::ScreenMode::WorldMarket);
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Help && ly >= kTopBarHeight) {
                    bool close_req = false;
                    int jump_target = -1;
                    auto hctx = make_help_ui_ctx(&close_req, &jump_target);
                    engine::runtime::handle_help_ui_click(app.help_ui, hctx, lx, ly);
                    if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (jump_target >= 0) {
                        switch (jump_target) {
                            case 0: app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap; break;
                            case 1: open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceList); break;
                            case 2: open_screen_exclusive(app, engine::runtime::ScreenMode::Economy); break;
                            case 3: open_screen_exclusive(app, engine::runtime::ScreenMode::ProvinceCity); break;
                            case 4: open_screen_exclusive(app, engine::runtime::ScreenMode::Diplomacy); break;
                            case 5: open_screen_exclusive(app, engine::runtime::ScreenMode::WorldMarket); break;
                            case 6: open_screen_exclusive(app, engine::runtime::ScreenMode::Newspaper); break;
                            default: break;
                        }
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::WorldMarket &&
                    ly >= kTopBarHeight && ly < (kTopBarHeight + kMapViewHeight)) {
                    bool close_req = false;
                    bool econ_req = false;
                    const std::string prev_msg = app.market_ui.feedback_msg;
                    auto mctx = make_market_ui_ctx(app, &close_req, &econ_req);
                    engine::runtime::handle_market_ui_click(app.market_ui, mctx, lx, ly);
                    if (!app.market_ui.feedback_msg.empty() && app.market_ui.feedback_msg != prev_msg) {
                        if (app.market_ui.feedback_is_error) {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Trade,
                                "Operación comercial rechazada",
                                app.market_ui.feedback_msg,
                                "Verifique existencias, fondos o estado diplomático.");
                        } else {
                            app.feedback.push(
                                engine::runtime::FeedbackLifecycle::Executed,
                                engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Trade,
                                "Comercio actualizado",
                                app.market_ui.feedback_msg,
                                engine::runtime::AudioEventKind::TradeAccepted);
                        }
                    }
                    if (econ_req) {
                        open_screen_exclusive(app, engine::runtime::ScreenMode::Economy);
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Newspaper &&
                    ly >= kTopBarHeight && ly < (kTopBarHeight + kMapViewHeight)) {
                    bool close_req = false;
                    bool prefs_changed = false;
                    std::uint16_t focus_prov = engine::world::kNoProvince;
                    auto nctx = make_newspaper_ui_ctx(app, &close_req, &focus_prov, &prefs_changed);
                    engine::runtime::handle_newspaper_ui_click(app.news_ui, nctx, lx, ly - kModalYShift);
                    if (prefs_changed) {
                        app.notif_prefs_dirty = true;
                        app.saved_notif_prefs = app.newspaper.notification_preferences();
                        save_notification_preferences_file(app);
                    }
                    app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                    if (focus_prov != engine::world::kNoProvince && focus_prov < app.world.provinces.size()) {
                        app.render_opts.selected_province = focus_prov;
                        const auto& pr = app.world.provinces[focus_prov];
                        app.camera.set_position(pr.center_x, pr.center_y);
                        app.feedback.trigger_province_pulse(focus_prov, engine::runtime::FeedbackTone::Info, 2.0);
                        app.map_dirty = true;
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Diplomacy && ly >= kTopBarHeight) {
                    bool close_req = false;
                    bool open_col_req = false;
                    bool open_intel_req = false;
                    const std::string prev_msg(app.diplo_ui.status_msg);
                    auto dctx = make_diplomacy_ui_ctx(app, &close_req, &open_col_req, &open_intel_req);
                    engine::runtime::handle_diplomacy_ui_click(app.diplo_ui, dctx, lx, ly);
                    if (app.diplo_ui.status_msg[0] != '\0' && prev_msg != app.diplo_ui.status_msg) {
                        const std::string cur(app.diplo_ui.status_msg);
                        const bool is_err = (cur.find("ERROR") != std::string::npos || cur.find("No ") != std::string::npos || cur.find("Rechaz") != std::string::npos);
                        if (is_err) {
                            app.feedback.push_rejection(engine::runtime::FeedbackCategory::Diplomacy, "Acción diplomática rechazada", cur);
                        } else {
                            app.feedback.push(engine::runtime::FeedbackLifecycle::Executed, engine::runtime::FeedbackTone::Success,
                                              engine::runtime::FeedbackCategory::Diplomacy, "Diplomacia", cur, engine::runtime::AudioEventKind::Confirm);
                        }
                    }
                    if (open_col_req) open_screen_exclusive(app, engine::runtime::ScreenMode::Coalitions);
                    else if (open_intel_req) open_screen_exclusive(app, engine::runtime::ScreenMode::Intelligence);
                    else if (close_req) app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Coalitions && ly >= kTopBarHeight) {
                    bool close_req = false;
                    bool open_diplo_req = false;
                    auto cctx = make_coalitions_ui_ctx(app, &close_req, &open_diplo_req);
                    engine::runtime::handle_coalitions_ui_click(app.col_ui, cctx, lx, ly);
                    if (open_diplo_req) open_screen_exclusive(app, engine::runtime::ScreenMode::Diplomacy);
                    else if (close_req) app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Intelligence && ly >= kTopBarHeight) {
                    bool close_req = false;
                    std::uint16_t focus_prov = engine::world::kNoProvince;
                    auto ictx = make_intel_ui_ctx(app, &close_req, &focus_prov);
                    engine::runtime::handle_intel_ui_click(app.intel_ui, ictx, lx, ly);
                    if (focus_prov != engine::world::kNoProvince && focus_prov < app.world.provinces.size()) {
                        app.render_opts.selected_province = focus_prov;
                        const auto& pr = app.world.provinces[focus_prov];
                        app.camera.set_position(pr.center_x, pr.center_y);
                        app.map_dirty = true;
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::ArmyDetails && ly >= kTopBarHeight) {
                    bool close_req = false;
                    engine::runtime::ArmyUiAction act = engine::runtime::ArmyUiAction::None;
                    const std::string prev_msg(app.army_ui.status_msg);
                    auto actx = make_army_ui_ctx(app, &close_req, &act);
                    engine::runtime::handle_army_ui_click(app.army_ui, actx, lx, ly);
                    if (app.army_ui.status_msg[0] != '\0' && prev_msg != app.army_ui.status_msg) {
                        const std::string cur(app.army_ui.status_msg);
                        const bool is_err = (cur.find("ERROR") != std::string::npos || cur.find("No ") != std::string::npos || cur.find("no ") != std::string::npos || cur.find("falta") != std::string::npos);
                        if (is_err) {
                            app.feedback.push_rejection(engine::runtime::FeedbackCategory::Military, "Orden militar rechazada", cur, "", true);
                        } else {
                            app.feedback.push(engine::runtime::FeedbackLifecycle::Accepted, engine::runtime::FeedbackTone::Success,
                                              engine::runtime::FeedbackCategory::Military, "Orden militar aceptada", cur, engine::runtime::AudioEventKind::MilitaryOrderAccepted);
                        }
                    }
                    if (act == engine::runtime::ArmyUiAction::StartMove) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::Move;
                    } else if (act == engine::runtime::ArmyUiAction::StartAttack) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::RangedAttack;
                    } else if (act == engine::runtime::ArmyUiAction::StartAttackMove) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::AttackMove;
                    } else if (act == engine::runtime::ArmyUiAction::StartWaypoint) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::AddWaypoint;
                    } else if (act == engine::runtime::ArmyUiAction::StartAirPatrol) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::AirPatrol;
                    } else if (act == engine::runtime::ArmyUiAction::StartAirIntercept) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::AirIntercept;
                    } else if (act == engine::runtime::ArmyUiAction::StartDisembark) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        app.ctx_focus_army = true;
                        app.mil_target_mode = MilTargetMode::Disembark;
                    } else if (act == engine::runtime::ArmyUiAction::OpenProvinceCity) {
                        bool opened_city = false;
                        if (const auto* sa = app.mil.find_army(app.selected_army_id)) {
                            if (sa->location_province < app.world.provinces.size()) {
                                open_province_city_view(app, sa->location_province);
                                opened_city = true;
                            }
                        }
                        if (!opened_city && close_req) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        }
                    } else if (act == engine::runtime::ArmyUiAction::CenterOnArmy) {
                        if (const auto* sa = app.mil.find_army(app.selected_army_id)) {
                            float wx = 0.0f, wy = 0.0f;
                            app.mil.army_world_position(*sa, app.sim.current_time(), wx, wy);
                            app.camera.set_position(wx, wy);
                            app.ctx_focus_army = true;
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        } else if (close_req) {
                            app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                        }
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen == engine::runtime::ScreenMode::Generals && ly >= kTopBarHeight) {
                    bool close_req = false;
                    bool start_deploy_req = false;
                    std::uint16_t deploy_gid = engine::military::kInvalidGeneralId;
                    std::uint32_t focus_aid = engine::military::kInvalidMilitaryId;
                    float cx_out = 0.0f;
                    float cy_out = 0.0f;
                    bool center_req = false;
                    auto gctx = make_generals_ui_ctx(
                        app, &close_req, &start_deploy_req, &deploy_gid,
                        &focus_aid, &cx_out, &cy_out, &center_req);
                    engine::runtime::handle_generals_ui_click(app.generals_ui, gctx, lx, ly);
                    if (start_deploy_req && deploy_gid != engine::military::kInvalidGeneralId) {
                        app.pending_deploy_general_id = deploy_gid;
                        app.mil_target_mode = MilTargetMode::DeployGeneral;
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (center_req) {
                        app.camera.set_position(cx_out, cy_out);
                        if (focus_aid != engine::military::kInvalidMilitaryId) {
                            app.selected_army_id = focus_aid;
                            app.ctx_focus_army = true;
                        }
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    } else if (close_req) {
                        app.prov_ui.screen = engine::runtime::ScreenMode::StrategicMap;
                    }
                    break;
                }
                if (app.prov_ui.screen != engine::runtime::ScreenMode::StrategicMap &&
                    ly >= kTopBarHeight && ly < (kTopBarHeight + kMapViewHeight)) {
                    const std::string prev_msg = app.prov_ui.feedback_msg;
                    auto pctx = make_province_ui_ctx(app);
                    engine::runtime::handle_province_ui_click(app.prov_ui, pctx, lx, ly - kModalYShift);
                    if (!app.prov_ui.feedback_msg.empty() && app.prov_ui.feedback_msg != prev_msg) {
                        const std::string& cur = app.prov_ui.feedback_msg;
                        const bool is_err = app.prov_ui.feedback_is_error;
                        const std::uint16_t spid = app.render_opts.selected_province;
                        if (is_err) {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Construction,
                                "Acción provincial rechazada",
                                cur,
                                "Revise recursos disponibles, nivel o requisitos de parcela.",
                                false,
                                spid);
                            app.feedback.trigger_province_pulse(spid, engine::runtime::FeedbackTone::Error, 1.4);
                        } else {
                            const bool is_cancel = (cur.find("cancel") != std::string::npos || cur.find("Cancel") != std::string::npos);
                            app.feedback.push(
                                is_cancel ? engine::runtime::FeedbackLifecycle::Suspended : engine::runtime::FeedbackLifecycle::Accepted,
                                is_cancel ? engine::runtime::FeedbackTone::Warning : engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Construction,
                                is_cancel ? "Obra cancelada" : "Obra / acción provincial",
                                cur,
                                is_cancel ? engine::runtime::AudioEventKind::Warning : engine::runtime::AudioEventKind::ConstructionStarted,
                                "", "", spid, false);
                            app.feedback.trigger_province_pulse(spid, engine::runtime::FeedbackTone::Success, 1.6);
                        }
                    }
                    break;
                }

                // 2c. Menú lateral circular, controles de capas/zoom y barra inferior contextual
                if (handle_left_rail_click(app, lx, ly)) {
                    break;
                }
                if (handle_filters_click(app, lx, ly)) {
                    break;
                }
                if (handle_ctx_bar_click(app, lx, ly)) {
                    break;
                }

                // 3. Panel económico
                if (point_in_econ_panel(app, lx, ly)) {
                    if (is_devtools_enabled() && point_in_button(lx, ly, kEconBtnPrevNat) && !app.world.nations.empty()) {
                        const std::size_t n = app.world.nations.size();
                        app.selected_nation = static_cast<std::uint8_t>((app.selected_nation + n - 1U) % n);
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kEconBtnNextNat) && !app.world.nations.empty()) {
                        app.selected_nation = static_cast<std::uint8_t>(
                            (static_cast<std::size_t>(app.selected_nation) + 1U) % app.world.nations.size());
                    } else if (point_in_button(lx, ly, kEconBtnTabRes)) {
                        app.econ_tab = EconTab::Resources;
                    } else if (point_in_button(lx, ly, kEconBtnTabPol)) {
                        app.econ_tab = EconTab::Policy;
                    } else if (point_in_button(lx, ly, kEconBtnTabHist)) {
                        app.econ_tab = EconTab::History;
                    } else if (point_in_button(lx, ly, kEconBtnTabDiag)) {
                        app.econ_tab = EconTab::Diagnostics;
                    } else if (app.mode == engine::geo::WorldGenerationMode::RealWorld &&
                               point_in_button(lx, ly, kEconBtnTabScale)) {
                        app.econ_tab = EconTab::ConversionScale;
                    } else if (point_in_button(lx, ly, kEconBtnPlay)) {
                        app.sim.toggle_pause();
                    } else if (point_in_button(lx, ly, kEconBtnSpeed)) {
                        cycle_sim_speed(app);
                    } else if (point_in_button(lx, ly, kEconBtnStep1D)) {
                        app.sim.step_one_day();
                    } else if (point_in_button(lx, ly, kEconBtnStep5D)) {
                        app.sim.advance_by_seconds(engine::simulation::kSecondsPerDay * 5);
                    } else if (point_in_button(lx, ly, kEconBtnStep30D)) {
                        app.sim.advance_by_seconds(engine::simulation::kSecondsPerDay * 30);
                    } else if (point_in_button(lx, ly, kEconBtnReset)) {
                        init_simulation_and_economy(app);
                    } else if (app.econ_tab == EconTab::Policy) {
                        if (const auto* ne = app.econ.nation_economy(app.selected_nation)) {
                            const auto sl = ne->sliders;
                            if (point_in_button(lx, ly, kPolFoodMinus)) {
                                app.econ.set_food_consumption_slider(app.selected_nation, sl.grain_share_pct - 10);
                            } else if (point_in_button(lx, ly, kPolFoodPlus)) {
                                app.econ.set_food_consumption_slider(app.selected_nation, sl.grain_share_pct + 10);
                            } else if (point_in_button(lx, ly, kPolCoalMinus)) {
                                app.econ.set_energy_consumption_sliders(app.selected_nation, sl.coal_share_pct - 10, sl.oil_share_pct);
                            } else if (point_in_button(lx, ly, kPolCoalPlus)) {
                                app.econ.set_energy_consumption_sliders(app.selected_nation, sl.coal_share_pct + 10, sl.oil_share_pct);
                            } else if (point_in_button(lx, ly, kPolOilMinus)) {
                                app.econ.set_energy_consumption_sliders(app.selected_nation, sl.coal_share_pct, sl.oil_share_pct - 5);
                            } else if (point_in_button(lx, ly, kPolOilPlus)) {
                                app.econ.set_energy_consumption_sliders(app.selected_nation, sl.coal_share_pct, sl.oil_share_pct + 5);
                            } else if (point_in_button(lx, ly, kPolTaxMinus)) {
                                app.econ.set_tax_rate_pct(app.selected_nation, sl.tax_rate_pct - 10);
                            } else if (point_in_button(lx, ly, kPolTaxPlus)) {
                                app.econ.set_tax_rate_pct(app.selected_nation, sl.tax_rate_pct + 10);
                            } else if (point_in_button(lx, ly, kPolRatMinus)) {
                                app.econ.set_rationing_pct(app.selected_nation, sl.rationing_pct - 5);
                            } else if (point_in_button(lx, ly, kPolRatPlus)) {
                                app.econ.set_rationing_pct(app.selected_nation, sl.rationing_pct + 5);
                            }
                        }
                    } else if (app.econ_tab == EconTab::ConversionScale &&
                               app.mode == engine::geo::WorldGenerationMode::RealWorld) {
                        if (point_in_button(lx, ly, kScaleOutMinus)) {
                            app.econ_scale.global_output_scale_pct = std::max<std::int32_t>(25, app.econ_scale.global_output_scale_pct - 25);
                        } else if (point_in_button(lx, ly, kScaleOutPlus)) {
                            app.econ_scale.global_output_scale_pct = std::min<std::int32_t>(300, app.econ_scale.global_output_scale_pct + 25);
                        } else if (point_in_button(lx, ly, kScalePopMinus)) {
                            app.econ_scale.pop_per_food_consumption = std::max<std::int64_t>(300000, app.econ_scale.pop_per_food_consumption - 200000);
                        } else if (point_in_button(lx, ly, kScalePopPlus)) {
                            app.econ_scale.pop_per_food_consumption = std::min<std::int64_t>(4000000, app.econ_scale.pop_per_food_consumption + 200000);
                        } else if (point_in_button(lx, ly, kScaleGdpMinus)) {
                            app.econ_scale.gdp_mio_per_tax_unit = std::max<std::int64_t>(2000, app.econ_scale.gdp_mio_per_tax_unit - 1000);
                        } else if (point_in_button(lx, ly, kScaleGdpPlus)) {
                            app.econ_scale.gdp_mio_per_tax_unit = std::min<std::int64_t>(30000, app.econ_scale.gdp_mio_per_tax_unit + 1000);
                        } else if (point_in_button(lx, ly, kScaleMineMinus)) {
                            app.econ_scale.active_deposit_bonus_pct = std::max<std::int32_t>(0, app.econ_scale.active_deposit_bonus_pct - 10);
                        } else if (point_in_button(lx, ly, kScaleMinePlus)) {
                            app.econ_scale.active_deposit_bonus_pct = std::min<std::int32_t>(150, app.econ_scale.active_deposit_bonus_pct + 10);
                        } else if (point_in_button(lx, ly, kScaleApplyBtn)) {
                            init_simulation_and_economy(app);
                        }
                    }
                    break;
                }

                // 4. Panel Inspector / Fuentes
                if (point_in_info_panel(app, lx, ly)) {
                    if (point_in_button(lx, ly, kInfoBtnTabReg)) {
                        app.info_tab = InfoTab::Region;
                        app.info_page = 0;
                    } else if (point_in_button(lx, ly, kInfoBtnTabRes)) {
                        app.info_tab = InfoTab::Resources;
                        app.info_page = 0;
                    } else if (point_in_button(lx, ly, kInfoBtnTabSrc)) {
                        app.info_tab = InfoTab::Sources;
                        app.info_page = 0;
                    } else if (point_in_button(lx, ly, kInfoBtnPrevPg)) {
                        app.info_page = std::max(0, app.info_page - 1);
                    } else if (point_in_button(lx, ly, kInfoBtnNextPg)) {
                        ++app.info_page;
                    }
                    break;
                }

                // 5. Panel militar
                if (point_in_mil_panel(app, lx, ly)) {
                    auto cycle_alive_army = [&](int dir) {
                        std::vector<std::uint32_t> alive;
                        for (const auto& a : app.mil.armies()) {
                            if (a.is_alive()) alive.push_back(a.id);
                        }
                        if (alive.empty()) {
                            app.selected_army_id = engine::military::kInvalidMilitaryId;
                            return;
                        }
                        std::size_t idx = 0;
                        for (std::size_t i = 0; i < alive.size(); ++i) {
                            if (alive[i] == app.selected_army_id) { idx = i; break; }
                        }
                        idx = (idx + alive.size() + static_cast<std::size_t>(dir > 0 ? 1 : -1)) % alive.size();
                        app.selected_army_id = alive[idx];
                        if (const auto* sa = app.mil.find_army(app.selected_army_id)) {
                            app.render_opts.selected_province = sa->location_province;
                            if (is_devtools_enabled()) app.selected_nation = sa->owner_nation;
                            app.map_dirty = true;
                        }
                    };

                    if (point_in_button(lx, ly, kMilBtnTabArmy)) {
                        app.mil_tab = MilTab::Armies;
                    } else if (point_in_button(lx, ly, kMilBtnTabRec)) {
                        app.mil_tab = MilTab::Recruit;
                        app.mil_target_mode = MilTargetMode::None;
                    } else if (point_in_button(lx, ly, kMilBtnTabAnf)) {
                        app.mil_tab = MilTab::Amphibious;
                        app.mil_target_mode = MilTargetMode::None;
                    } else if (point_in_button(lx, ly, kMilBtnTabBat)) {
                        app.mil_tab = MilTab::Battles;
                        app.mil_log_page = 0;
                        app.mil_target_mode = MilTargetMode::None;
                    } else if (point_in_button(lx, ly, kMilBtnTabTerr)) {
                        app.mil_tab = MilTab::Terrain;
                        app.mil_log_page = 0;
                        app.mil_target_mode = MilTargetMode::None;
                    } else if (point_in_button(lx, ly, kMilBtnStep1H)) {
                        app.sim.step_one_hour();
                    } else if (point_in_button(lx, ly, kMilBtnStep1D)) {
                        app.sim.step_one_day();
                    } else if (point_in_button(lx, ly, kMilBtnStep5D)) {
                        app.sim.advance_by_seconds(engine::simulation::kSecondsPerDay * 5);
                    } else if (app.mil_tab == MilTab::Armies) {
                        const auto* sa_btn = app.mil.find_army(app.selected_army_id);
                        const bool btn_alive = (sa_btn != nullptr && sa_btn->is_alive());
                        const bool btn_land = btn_alive && (sa_btn->domain == engine::military::UnitDomain::Land);
                        const bool btn_naval = btn_alive && (sa_btn->domain == engine::military::UnitDomain::Naval);
                        const bool btn_air = btn_alive && (sa_btn->domain == engine::military::UnitDomain::Air);
                        const bool btn_balloon = btn_air && app.mil.is_observation_balloon_only(*sa_btn);
                        const bool btn_carrying = btn_naval && sa_btn->is_carrying_troops();
                        const bool btn_has_ranged = btn_alive && !btn_balloon && (app.mil.army_bombard_range_px(sa_btn->id) > 1.0f);
                        bool btn_has_fighter = false;
                        if (btn_air && !btn_balloon) {
                            for (const auto& ug : sa_btn->units) {
                                if (ug.quantity > 0 && ug.type == engine::military::UnitType::Fighter) {
                                    btn_has_fighter = true;
                                    break;
                                }
                            }
                        }

                        if (point_in_button(lx, ly, kMilBtnPrevArmy)) {
                            cycle_alive_army(-1);
                        } else if (point_in_button(lx, ly, kMilBtnNextArmy)) {
                            cycle_alive_army(1);
                        } else if (point_in_button(lx, ly, kMilBtnMoveMode)) {
                            app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Move)
                                                      ? MilTargetMode::None
                                                      : MilTargetMode::Move;
                        } else if (point_in_button(lx, ly, kMilBtnAtkMode)) {
                            if (btn_has_ranged || (btn_air && !btn_balloon)) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::RangedAttack)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::RangedAttack;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnCancel)) {
                            app.mil.cancel_move_order(app.selected_army_id);
                            app.mil_target_mode = MilTargetMode::None;
                        } else if (point_in_button(lx, ly, kMilBtnRetreat)) {
                            if (!btn_balloon) {
                                app.mil.order_retreat(app.selected_army_id);
                                app.mil_target_mode = MilTargetMode::None;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnSplit)) {
                            if (btn_alive && !sa_btn->units.empty()) {
                                std::uint32_t new_id = engine::military::kInvalidMilitaryId;
                                if (app.mil.split_army(sa_btn->id, sa_btn->units[0].type, 1, new_id).is_ok()) {
                                    app.selected_army_id = new_id;
                                }
                            }
                        } else if (point_in_button(lx, ly, kMilBtnMerge)) {
                            if (btn_alive) {
                                const auto same = app.mil.armies_in_province(sa_btn->location_province);
                                bool merged_any = false;
                                const char* reject_msg = nullptr;
                                for (std::uint32_t oid : same) {
                                    if (oid == sa_btn->id) continue;
                                    const auto merr = app.mil.merge_armies(sa_btn->id, oid);
                                    if (merr.is_ok()) {
                                        merged_any = true;
                                        break;
                                    }
                                    if (reject_msg == nullptr && merr.message != nullptr) {
                                        reject_msg = merr.message;
                                    }
                                }
                                if (!merged_any && reject_msg != nullptr) {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Fusión rechazada",
                                        reject_msg,
                                        "Acerca ambas fuerzas al mismo punto en el mapa antes de fusionar.",
                                        true, sa_btn->location_province);
                                }
                            }
                        } else if (point_in_button(lx, ly, kMilBtnForceMarch)) {
                            if (btn_land) {
                                app.mil.set_forced_march(sa_btn->id, !sa_btn->forced_march);
                            }
                        } else if (point_in_button(lx, ly, kMilBtnDestroy)) {
                            app.mil.destroy_army(app.selected_army_id);
                            cycle_alive_army(1);
                        } else if (point_in_button(lx, ly, kMilBtnPosture)) {
                            if (btn_land || btn_naval) {
                                const auto next_p = static_cast<engine::military::CombatPosture>(
                                    (static_cast<int>(sa_btn->posture) + 1) % 3);
                                app.mil.set_combat_posture(sa_btn->id, next_p);
                            }
                        } else if (point_in_button(lx, ly, kMilBtnGarrison)) {
                            if (btn_carrying) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Disembark)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::Disembark;
                            } else if (btn_land) {
                                app.mil.set_garrison_mode(sa_btn->id, !sa_btn->garrison_mode, sa_btn->location_province);
                            }
                        } else if (point_in_button(lx, ly, kMilBtnAtkMove)) {
                            if (btn_land) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::AttackMove)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::AttackMove;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnWaypoint)) {
                            if (btn_land || btn_naval) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::AddWaypoint)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::AddWaypoint;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnAirPatrol)) {
                            if (btn_air) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::AirPatrol)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::AirPatrol;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnAirInterc)) {
                            if (btn_has_fighter) {
                                app.mil_target_mode = (app.mil_target_mode == MilTargetMode::AirIntercept)
                                                          ? MilTargetMode::None
                                                          : MilTargetMode::AirIntercept;
                            }
                        } else if (point_in_button(lx, ly, kMilBtnCancelAll)) {
                            app.mil.cancel_all_orders(app.selected_army_id);
                            app.mil_target_mode = MilTargetMode::None;
                        } else if (point_in_button(lx, ly, kMilBtnClrWp)) {
                            if (btn_land || btn_naval) {
                                app.mil.clear_waypoints(app.selected_army_id);
                            }
                        }
                    } else if (app.mil_tab == MilTab::Recruit) {
                        if (point_in_button(lx, ly, kMilBtnUnitPrev)) {
                            app.recruit_unit_index = (app.recruit_unit_index + static_cast<int>(engine::military::kUnitTypeCount) - 1) %
                                                     static_cast<int>(engine::military::kUnitTypeCount);
                        } else if (point_in_button(lx, ly, kMilBtnUnitNext)) {
                            app.recruit_unit_index = (app.recruit_unit_index + 1) %
                                                     static_cast<int>(engine::military::kUnitTypeCount);
                        } else if (point_in_button(lx, ly, kMilBtnQty1)) {
                            app.recruit_qty = 1;
                        } else if (point_in_button(lx, ly, kMilBtnQty5)) {
                            app.recruit_qty = 5;
                        } else if (point_in_button(lx, ly, kMilBtnRecruit)) {
                            const std::uint16_t pid = app.render_opts.selected_province;
                            if (pid < app.world.provinces.size()) {
                                const std::uint8_t owner = app.world.provinces[pid].nation_id;
                                app.mil.order_unit_production(
                                    owner, pid,
                                    static_cast<engine::military::UnitType>(app.recruit_unit_index),
                                    app.recruit_qty);
                            }
                        }
                    } else if (app.mil_tab == MilTab::Amphibious) {
                        auto cycle_transport_fleet = [&]() {
                            std::vector<std::uint32_t> fleets;
                            for (const auto& a : app.mil.armies()) {
                                if (a.is_alive() && a.domain == engine::military::UnitDomain::Naval &&
                                    a.transport_capacity_total(app.mil.config()) > 0) {
                                    fleets.push_back(a.id);
                                }
                            }
                            if (fleets.empty()) return;
                            std::size_t idx = 0;
                            for (std::size_t i = 0; i < fleets.size(); ++i) {
                                if (fleets[i] == app.selected_army_id) { idx = i; break; }
                            }
                            idx = (idx + 1U) % fleets.size();
                            app.selected_army_id = fleets[idx];
                            if (const auto* fa = app.mil.find_army(app.selected_army_id)) {
                                app.render_opts.selected_province = fa->location_province;
                                if (is_devtools_enabled()) app.selected_nation = fa->owner_nation;
                                app.map_dirty = true;
                            }
                        };
                        auto find_land_partner = [&](std::uint32_t fleet_id, std::uint32_t& out_land_id, std::uint32_t& out_fleet_id) {
                            out_land_id = engine::military::kInvalidMilitaryId;
                            out_fleet_id = engine::military::kInvalidMilitaryId;
                            const auto* sa = app.mil.find_army(fleet_id);
                            if (sa == nullptr || !sa->is_alive()) return;
                            if (sa->domain == engine::military::UnitDomain::Land) {
                                out_land_id = sa->id;
                                out_fleet_id = app.mil.find_available_transport_in_province(sa->owner_nation, sa->location_province);
                            } else if (sa->domain == engine::military::UnitDomain::Naval) {
                                out_fleet_id = sa->id;
                                for (const auto& cand : app.mil.armies()) {
                                    if (cand.is_alive() && cand.domain == engine::military::UnitDomain::Land &&
                                        cand.owner_nation == sa->owner_nation &&
                                        cand.location_province == sa->location_province) {
                                        out_land_id = cand.id;
                                        break;
                                    }
                                }
                            }
                        };

                        if (point_in_button(lx, ly, kMilBtnPrevArmy)) {
                            cycle_alive_army(-1);
                        } else if (point_in_button(lx, ly, kMilBtnNextArmy)) {
                            cycle_alive_army(1);
                        } else if (point_in_button(lx, ly, kMilBtnAnfFleet)) {
                            cycle_transport_fleet();
                        } else if (point_in_button(lx, ly, kMilBtnNavGraph)) {
                            app.show_naval_graph = !app.show_naval_graph;
                        } else if (point_in_button(lx, ly, kMilBtnAnfMove)) {
                            app.mil_target_mode = (app.mil_target_mode == MilTargetMode::Move)
                                                      ? MilTargetMode::None
                                                      : MilTargetMode::Move;
                        } else if (point_in_button(lx, ly, kMilBtnAnfCanc)) {
                            app.mil.cancel_amphibious_operation(app.selected_army_id);
                        } else if (point_in_button(lx, ly, kMilBtnEmbAll) || point_in_button(lx, ly, kMilBtnEmbOne)) {
                            std::uint32_t lid = 0, fid = 0;
                            find_land_partner(app.selected_army_id, lid, fid);
                            if (lid != 0 && fid != 0) {
                                const auto* la = app.mil.find_army(lid);
                                const auto ut = (la && !la->units.empty()) ? la->units[0].type : engine::military::UnitType::Infantry;
                                const int qty = point_in_button(lx, ly, kMilBtnEmbOne) ? 1 : 0;
                                if (app.mil.order_embark(lid, fid, ut, qty).is_ok()) {
                                    app.selected_army_id = fid;
                                }
                            }
                        } else if (point_in_button(lx, ly, kMilBtnDisAll) || point_in_button(lx, ly, kMilBtnDisOne)) {
                            const auto* fa = app.mil.find_army(app.selected_army_id);
                            if (fa && fa->domain == engine::military::UnitDomain::Naval && !fa->embarked_forces.empty()) {
                                const auto& ef = fa->embarked_forces[0];
                                const auto ut = !ef.units.empty() ? ef.units[0].type : engine::military::UnitType::Infantry;
                                const int qty = point_in_button(lx, ly, kMilBtnDisOne) ? 1 : 0;
                                const std::uint16_t tgt_p = fa->location_province;
                                if (tgt_p >= app.world.provinces.size()) {
                                    app.mil_target_mode = MilTargetMode::Disembark;
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Info,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Seleccione costa de desembarco",
                                        "Flota en alta mar: haga clic en una provincia costera o interior.",
                                        engine::runtime::AudioEventKind::Select,
                                        "", "", engine::world::kNoProvince, false);
                                } else {
                                    const auto err = app.mil.order_disembark(fa->id, tgt_p, ef.army_id, ut, qty);
                                    if (err.is_ok()) {
                                        app.feedback.push(
                                            engine::runtime::FeedbackLifecycle::Accepted,
                                            engine::runtime::FeedbackTone::Success,
                                            engine::runtime::FeedbackCategory::Military,
                                            "Desembarco iniciado",
                                            "Tropas desembarcando en " + app.world.provinces[tgt_p].name + ".",
                                            engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                            "", "", tgt_p, true);
                                    } else {
                                        app.feedback.push_rejection(
                                            engine::runtime::FeedbackCategory::Military,
                                            "Desembarco rechazado",
                                            (err.message != nullptr) ? err.message : "No se pudo iniciar el desembarco.",
                                            "Acerque la flota a la costa o seleccione provincia destino.",
                                            true, tgt_p);
                                    }
                                }
                            }
                        }
                    } else if (app.mil_tab == MilTab::Battles || app.mil_tab == MilTab::Terrain) {
                        if (point_in_button(lx, ly, kMilBtnLogPrev)) {
                            app.mil_log_page = std::max(0, app.mil_log_page - 1);
                        } else if (point_in_button(lx, ly, kMilBtnLogNext)) {
                            ++app.mil_log_page;
                        } else if (app.mil_tab == MilTab::Battles) {
                            int ry = kMilPanelY + 56;
                            bool opened = false;
                            for (std::size_t i = 0; i < app.mil.active_battles().size() && i < 2U; ++i) {
                                if (lx >= kMilPanelX + 4 && lx <= kMilPanelX + 270 && ly >= ry && ly < ry + 12) {
                                    engine::runtime::open_combat_viewer(app.combat_ui, app.mil.active_battles()[i].battle_id, false);
                                    app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                                    opened = true;
                                    break;
                                }
                                ry += 12;
                            }
                            if (!opened) {
                                const std::size_t cnt = app.mil.battle_report_count();
                                const std::size_t start = static_cast<std::size_t>(app.mil_log_page) * 4U;
                                for (std::size_t k = 0; k < 4U && (start + k) < cnt; ++k) {
                                    if (lx >= kMilPanelX + 4 && lx <= kMilPanelX + 270 && ly >= ry && ly < ry + 24) {
                                        if (const auto* rep = app.mil.recent_battle(start + k)) {
                                            engine::runtime::open_combat_viewer(app.combat_ui, rep->battle_id, true);
                                            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                                            break;
                                        }
                                    }
                                    ry += 25;
                                }
                            }
                        } else if (app.mil_tab == MilTab::Terrain) {
                            const std::uint16_t pid = app.render_opts.selected_province;
                            if (pid < app.world.provinces.size()) {
                                const std::uint8_t owner = app.world.provinces[pid].nation_id;
                                if (point_in_button(lx, ly, kMilBtnBuildRail)) {
                                    app.mil.order_railroad_construction(owner, pid);
                                    app.pm.sync_infrastructure_from_military(pid);
                                } else if (point_in_button(lx, ly, kMilBtnBuildHarbor)) {
                                    app.mil.order_harbor_construction(owner, pid);
                                    app.pm.sync_infrastructure_from_military(pid);
                                }
                            }
                        }
                    }
                    break;
                }

                // 6. Panel simulación
                if (point_in_sim_panel(app, lx, ly)) {
                    if (point_in_button(lx, ly, kSimBtnPlay)) app.sim.toggle_pause();
                    else if (point_in_button(lx, ly, kSimBtnSpeed)) cycle_sim_speed(app);
                    else if (point_in_button(lx, ly, kSimBtnStepH)) app.sim.step_one_hour();
                    else if (point_in_button(lx, ly, kSimBtnStepD)) app.sim.step_one_day();
                    else if (point_in_button(lx, ly, kSimBtnAddEv)) schedule_dev_probe_event(app);
                    else if (point_in_button(lx, ly, kSimBtnReset)) init_simulation_and_economy(app);
                    break;
                }

                // 6b. Panel de IA, Diplomacia, Inteligencia y Doctrina
                if (point_in_ai_panel(app, lx, ly)) {
                    const std::size_t nc = app.world.nations.size();
                    if (point_in_button(lx, ly, kAIBtnTabRes)) { app.ai_tab = AITab::Summary; app.ai_page = 0; }
                    else if (point_in_button(lx, ly, kAIBtnTabDec)) { app.ai_tab = AITab::Decisions; app.ai_page = 0; }
                    else if (point_in_button(lx, ly, kAIBtnTabDip)) { app.ai_tab = AITab::Diplomacy; app.ai_page = 0; }
                    else if (point_in_button(lx, ly, kAIBtnTabInt)) { app.ai_tab = AITab::Intel; app.ai_page = 0; }
                    else if (point_in_button(lx, ly, kAIBtnTabDoc)) { app.ai_tab = AITab::Doctrine; app.ai_page = 0; }
                    else if (is_devtools_enabled() && point_in_button(lx, ly, kAIBtnNatPrev) && nc > 0U) {
                        app.selected_nation = static_cast<std::uint8_t>((app.selected_nation + nc - 1U) % nc);
                        app.ai_target_nation = static_cast<std::uint8_t>((app.selected_nation + 1U) % nc);
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kAIBtnNatNext) && nc > 0U) {
                        app.selected_nation = static_cast<std::uint8_t>((app.selected_nation + 1U) % nc);
                        app.ai_target_nation = static_cast<std::uint8_t>((app.selected_nation + 1U) % nc);
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kAIBtnStepD)) {
                        app.sim.step_one_day();
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kAIBtnAutoAll)) {
                        app.ai_all_auto = !app.ai_all_auto;
                        for (std::size_t i = 0; i < nc; ++i) {
                            app.ai.set_nation_ai_controlled(static_cast<std::uint8_t>(i),
                                                            app.ai_all_auto ? true : (i != 0U));
                        }
                    } else if (point_in_button(lx, ly, kAIBtnClose)) {
                        app.show_ai_panel = false;
                    } else if (app.ai_tab == AITab::Diplomacy && nc > 1U) {
                        const std::uint8_t me = app.selected_nation;
                        std::uint8_t other = (app.ai_target_nation != me && app.ai_target_nation < nc)
                                           ? app.ai_target_nation
                                           : static_cast<std::uint8_t>((me + 1U) % nc);
                        if (point_in_button(lx, ly, kAIBtnDipSubRel)) { app.ai_dip_subview = 0; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnDipSubProp)) { app.ai_dip_subview = 1; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnDipSubOff)) { app.ai_dip_subview = 2; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnDipSubHist)) { app.ai_dip_subview = 3; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnDipTgtPrev)) {
                            other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                            if (other == me) other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                            app.ai_target_nation = other;
                        } else if (point_in_button(lx, ly, kAIBtnDipTgtNext)) {
                            other = static_cast<std::uint8_t>((other + 1U) % nc);
                            if (other == me) other = static_cast<std::uint8_t>((other + 1U) % nc);
                            app.ai_target_nation = other;
                        } else if (app.ai_dip_subview == 0) {
                            auto& dip = app.ai.diplomacy();
                            if (point_in_button(lx, ly, kAIBtnDipRop)) {
                                const bool cur = dip.has_unilateral_rop(me, other);
                                dip.set_right_of_passage(me, other, !cur, 0, cur ? "revocación" : "concesión");
                                app.ai_dip_status = !cur ? "Paso unilateral concedido" : "Paso unilateral revocado";
                            } else if (point_in_button(lx, ly, kAIBtnDipVis)) {
                                const bool cur = dip.has_unilateral_vision(me, other);
                                dip.set_shared_vision(me, other, !cur, 0, cur ? "revocación" : "concesión");
                                app.ai_dip_status = !cur ? "Visión compartida activa" : "Visión compartida cerrada";
                            } else if (point_in_button(lx, ly, kAIBtnDipInt)) {
                                const bool cur = dip.has_unilateral_intel(me, other);
                                dip.set_shared_intel(me, other, !cur, 0, cur ? "revocación" : "concesión");
                                app.ai_dip_status = !cur ? "Inteligencia compartida activa" : "Inteligencia cerrada";
                            } else if (point_in_button(lx, ly, kAIBtnDipEmb)) {
                                const bool cur = dip.is_embargoed_by(me, other);
                                dip.set_trade_embargo(me, other, !cur, 0, cur ? "levantamiento" : "sanción comercial");
                                app.ai_dip_status = !cur ? "Embargo comercial impuesto" : "Embargo levantado";
                            } else if (point_in_button(lx, ly, kAIBtnDipBreak)) {
                                if (dip.break_treaty(me, other, "ruptura manual")) {
                                    app.ai_dip_status = "Tratado roto (penalizaciones aplicadas)";
                                } else {
                                    app.ai_dip_status = "Sin tratado vigente con objetivo";
                                }
                            } else if (point_in_button(lx, ly, kAIBtnDipWar)) {
                                dip.declare_war(me, other, true, "orden directa");
                                app.ai_dip_status = "Guerra formal declarada";
                            } else if (point_in_button(lx, ly, kAIBtnDipPact)) {
                                std::uint32_t pid = 0;
                                dip.propose_agreement(me, other, engine::ai::DiplomaticProposalKind::NonAggression, "estabilidad", &pid);
                                app.ai_dip_status = "Propuesta de no agresión enviada";
                            }
                        } else if (app.ai_dip_subview == 1) {
                            const auto pend = app.ai.diplomacy().pending_proposals_for(me);
                            if (point_in_button(lx, ly, kAIBtnPgPrev)) {
                                app.ai_page = std::max(0, app.ai_page - 1);
                            } else if (point_in_button(lx, ly, kAIBtnPgNext) && !pend.empty()) {
                                app.ai_page = std::min(static_cast<int>(pend.size()) - 1, app.ai_page + 1);
                            } else if (point_in_button(lx, ly, kAIBtnDipAcc)) {
                                // NUNCA acepta automáticamente una propuesta desconocida: solo acepta la visible y seleccionada.
                                if (app.ai_selected_proposal_id != 0U && !pend.empty()) {
                                    const std::size_t idx = std::min<std::size_t>(
                                        static_cast<std::size_t>(std::max(0, app.ai_page)), pend.size() - 1U);
                                    if (pend[idx].proposal_id == app.ai_selected_proposal_id) {
                                        const bool ok = app.ai.diplomacy().accept_proposal(
                                            app.ai_selected_proposal_id, "aprobado tras revisión");
                                        app.ai_dip_status = ok ? "Propuesta aceptada y ejecutada" : "No se pudo ejecutar (condiciones inválidas)";
                                        app.ai_selected_proposal_id = 0;
                                        app.ai_page = 0;
                                    } else {
                                        app.ai_dip_status = "Revise la propuesta visible antes de aceptar";
                                    }
                                } else {
                                    app.ai_dip_status = "Ninguna propuesta revisada seleccionada";
                                }
                            } else if (point_in_button(lx, ly, kAIBtnDipRej)) {
                                if (app.ai_selected_proposal_id != 0U && !pend.empty()) {
                                    const std::size_t idx = std::min<std::size_t>(
                                        static_cast<std::size_t>(std::max(0, app.ai_page)), pend.size() - 1U);
                                    if (pend[idx].proposal_id == app.ai_selected_proposal_id) {
                                        app.ai.diplomacy().reject_proposal(app.ai_selected_proposal_id, "rechazada por jugador");
                                        app.ai_dip_status = "Propuesta rechazada y registrada";
                                        app.ai_selected_proposal_id = 0;
                                        app.ai_page = 0;
                                    }
                                }
                            }
                        } else if (app.ai_dip_subview == 2) {
                            if (point_in_button(lx, ly, kAIBtnOffMonM)) app.ai_offer_money = std::max<std::int64_t>(-10000, app.ai_offer_money - 250);
                            else if (point_in_button(lx, ly, kAIBtnOffMonP)) app.ai_offer_money = std::min<std::int64_t>(10000, app.ai_offer_money + 250);
                            else if (point_in_button(lx, ly, kAIBtnOffFodM)) app.ai_offer_food = std::max<std::int64_t>(-1000, app.ai_offer_food - 100);
                            else if (point_in_button(lx, ly, kAIBtnOffFodP)) app.ai_offer_food = std::min<std::int64_t>(1000, app.ai_offer_food + 100);
                            else if (point_in_button(lx, ly, kAIBtnOffProv)) app.ai_offer_prov_mode = (app.ai_offer_prov_mode + 1) % 3;
                            else if (point_in_button(lx, ly, kAIBtnOffDur)) {
                                app.ai_offer_days = (app.ai_offer_days == 0) ? 7 : ((app.ai_offer_days == 7) ? 30 : 0);
                            } else if (point_in_button(lx, ly, kAIBtnOffRop)) app.ai_offer_rop = !app.ai_offer_rop;
                            else if (point_in_button(lx, ly, kAIBtnOffVis)) app.ai_offer_vis = !app.ai_offer_vis;
                            else if (point_in_button(lx, ly, kAIBtnOffInt)) app.ai_offer_intel = !app.ai_offer_intel;
                            else if (point_in_button(lx, ly, kAIBtnOffSend)) {
                                engine::ai::TradeOfferTerms terms;
                                const auto m_idx = static_cast<std::size_t>(engine::economy::ResourceId::Money);
                                const auto f_idx = static_cast<std::size_t>(engine::economy::ResourceId::Food);
                                if (app.ai_offer_money > 0) terms.give_resources[m_idx] = app.ai_offer_money;
                                else if (app.ai_offer_money < 0) terms.receive_resources[m_idx] = -app.ai_offer_money;
                                if (app.ai_offer_food > 0) terms.give_resources[f_idx] = app.ai_offer_food;
                                else if (app.ai_offer_food < 0) terms.receive_resources[f_idx] = -app.ai_offer_food;
                                if (app.ai_offer_prov_mode == 1) {
                                    const std::uint16_t sp = app.render_opts.selected_province;
                                    if (sp < app.world.provinces.size() && app.world.provinces[sp].nation_id == me) {
                                        terms.give_provinces.push_back(sp);
                                    }
                                } else if (app.ai_offer_prov_mode == 2) {
                                    for (const auto& wp : app.world.provinces) {
                                        if (wp.nation_id == other) {
                                            terms.receive_provinces.push_back(wp.id);
                                            break;
                                        }
                                    }
                                }
                                terms.grant_rop_from_to = app.ai_offer_rop;
                                terms.grant_vision_from_to = app.ai_offer_vis;
                                terms.grant_intel_from_to = app.ai_offer_intel;
                                terms.duration_seconds = static_cast<std::int64_t>(app.ai_offer_days) * engine::simulation::kSecondsPerDay;
                                std::uint32_t out_id = 0;
                                std::string err;
                                if (app.ai.diplomacy().propose_bilateral_offer(
                                        me, other, terms, "oferta diplomática",
                                        3 * engine::simulation::kSecondsPerDay, &out_id, &err)) {
                                    app.ai_dip_status = "Oferta enviada (#" + std::to_string(out_id) + ")";
                                } else {
                                    app.ai_dip_status = err.empty() ? "Oferta inválida" : err;
                                }
                            }
                        } else if (app.ai_dip_subview == 3) {
                            if (point_in_button(lx, ly, kAIBtnPgPrev)) app.ai_page = std::max(0, app.ai_page - 1);
                            else if (point_in_button(lx, ly, kAIBtnPgNext)) ++app.ai_page;
                        }
                    } else if (app.ai_tab == AITab::Intel && nc > 1U) {
                        std::uint8_t other = (app.ai_target_nation != app.selected_nation && app.ai_target_nation < nc)
                                                 ? app.ai_target_nation
                                                 : static_cast<std::uint8_t>((app.selected_nation + 1U) % nc);
                        if (point_in_button(lx, ly, kAIBtnIntSubOps)) { app.ai_int_subview = 0; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnIntSubRed)) { app.ai_int_subview = 1; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnIntSubSab)) { app.ai_int_subview = 2; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnIntSubDbg)) { app.ai_int_subview = 3; app.ai_page = 0; }
                        else if (point_in_button(lx, ly, kAIBtnDipTgtPrev)) {
                            other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                            if (other == app.selected_nation) other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                            app.ai_target_nation = other;
                        } else if (point_in_button(lx, ly, kAIBtnDipTgtNext)) {
                            other = static_cast<std::uint8_t>((other + 1U) % nc);
                            if (other == app.selected_nation) other = static_cast<std::uint8_t>((other + 1U) % nc);
                            app.ai_target_nation = other;
                        } else if (app.ai_int_subview == 0) {
                            std::uint16_t tpid = engine::world::kNoProvince;
                            for (const auto& p : app.world.provinces) {
                                if (p.nation_id == other) { tpid = p.id; break; }
                            }
                            if (point_in_button(lx, ly, kAIBtnIntRec)) {
                                app.ai.intelligence().launch_espionage_op(app.selected_nation, other, tpid, engine::ai::EspionageOpType::MilitaryRecon);
                            } else if (point_in_button(lx, ly, kAIBtnIntEco)) {
                                app.ai.intelligence().launch_espionage_op(app.selected_nation, other, tpid, engine::ai::EspionageOpType::EconomicIntel);
                            } else if (point_in_button(lx, ly, kAIBtnIntCnt)) {
                                app.ai.intelligence().launch_espionage_op(app.selected_nation, app.selected_nation, engine::world::kNoProvince, engine::ai::EspionageOpType::CounterIntel);
                            } else if (point_in_button(lx, ly, kAIBtnIntSab)) {
                                app.ai.intelligence().launch_espionage_op(app.selected_nation, other, tpid, engine::ai::EspionageOpType::Sabotage);
                            }
                        } else if (app.ai_int_subview == 1) {
                            const auto my_agents = app.ai.intelligence().agents_of(app.selected_nation);
                            if (point_in_button(lx, ly, kAIBtnAgMis)) {
                                app.ai_int_mission = (app.ai_int_mission + 1) % static_cast<int>(engine::ai::kAgentMissionCount);
                            } else if (point_in_button(lx, ly, kAIBtnAgKind)) {
                                app.ai_int_target_kind = (app.ai_int_target_kind + 1) % 3;
                            } else if (point_in_button(lx, ly, kAIBtnAgSelPrev) && !my_agents.empty()) {
                                app.ai_int_agent_index = (app.ai_int_agent_index + static_cast<int>(my_agents.size()) - 1) % static_cast<int>(my_agents.size());
                            } else if (point_in_button(lx, ly, kAIBtnAgSelNext) && !my_agents.empty()) {
                                app.ai_int_agent_index = (app.ai_int_agent_index + 1) % static_cast<int>(my_agents.size());
                            } else if (point_in_button(lx, ly, kAIBtnPgPrev)) {
                                app.ai_page = std::max(0, app.ai_page - 1);
                            } else if (point_in_button(lx, ly, kAIBtnPgNext)) {
                                ++app.ai_page;
                            } else if (point_in_button(lx, ly, kAIBtnAgRecl)) {
                                std::uint32_t aid = 0U;
                                const auto err = app.ai.intelligence().recruit_agent(app.selected_nation, &aid);
                                app.ai_int_status = err ? ((err.message != nullptr) ? err.message : "Error reclutamiento")
                                                        : ("Agente #" + std::to_string(aid) + " reclutado.");
                            } else if (!my_agents.empty()) {
                                const std::size_t idx = static_cast<std::size_t>(app.ai_int_agent_index) % my_agents.size();
                                const std::uint32_t aid = my_agents[idx].agent_id;
                                const auto mission = static_cast<engine::ai::AgentMissionType>(app.ai_int_mission);
                                const auto tkind = static_cast<engine::ai::AgentTargetKind>(app.ai_int_target_kind);
                                std::uint16_t tpid = app.render_opts.selected_province;
                                std::uint8_t tnat = other;
                                if (tkind == engine::ai::AgentTargetKind::Capital) {
                                    tpid = app.pm.nation_capital((mission == engine::ai::AgentMissionType::CounterEspionage) ? app.selected_nation : other);
                                }
                                if (tpid == engine::world::kNoProvince || tpid >= app.world.provinces.size()) {
                                    const std::uint8_t fallback_nat = (mission == engine::ai::AgentMissionType::CounterEspionage) ? app.selected_nation : other;
                                    for (const auto& p : app.world.provinces) {
                                        if (p.nation_id == fallback_nat) { tpid = p.id; break; }
                                    }
                                }
                                if (tpid < app.world.provinces.size()) {
                                    tnat = app.world.provinces[tpid].nation_id;
                                }
                                if (point_in_button(lx, ly, kAIBtnAgAsig)) {
                                    const auto err = app.ai.intelligence().assign_agent(aid, tnat, tpid, tkind, mission);
                                    app.ai_int_status = err ? ((err.message != nullptr) ? err.message : "No asignado")
                                                            : ("Agente #" + std::to_string(aid) + " asignado.");
                                } else if (point_in_button(lx, ly, kAIBtnAgRet)) {
                                    const auto err = app.ai.intelligence().withdraw_agent(aid);
                                    app.ai_int_status = err ? ((err.message != nullptr) ? err.message : "No retirado")
                                                            : ("Agente #" + std::to_string(aid) + " retirado a reserva.");
                                } else if (point_in_button(lx, ly, kAIBtnAgTras)) {
                                    const auto err = app.ai.intelligence().transfer_agent(aid, tnat, tpid, tkind, mission);
                                    app.ai_int_status = err ? ((err.message != nullptr) ? err.message : "No trasladado")
                                                            : ("Agente #" + std::to_string(aid) + " en traslado.");
                                } else if (point_in_button(lx, ly, kAIBtnAgRec)) {
                                    const auto err = app.ai.intelligence().recover_agent(aid);
                                    app.ai_int_status = err ? ((err.message != nullptr) ? err.message : "No recuperable")
                                                            : ("Extracción iniciada para #" + std::to_string(aid));
                                }
                            }
                        } else {
                            if (point_in_button(lx, ly, kAIBtnPgPrev)) app.ai_page = std::max(0, app.ai_page - 1);
                            else if (point_in_button(lx, ly, kAIBtnPgNext)) ++app.ai_page;
                        }
                    } else if (app.ai_tab == AITab::Decisions || app.ai_tab == AITab::Doctrine) {
                        if (point_in_button(lx, ly, kAIBtnPgPrev)) app.ai_page = std::max(0, app.ai_page - 1);
                        else if (point_in_button(lx, ly, kAIBtnPgNext)) ++app.ai_page;
                    }
                    break;
                }

                // 6b. Clic dentro del panel de Política Histórica y Eventos 1908–1914
                if (point_in_his_panel(app, lx, ly)) {
                    if (point_in_button(lx, ly, kHisBtnClose)) {
                        app.show_his_panel = false;
                    } else if (point_in_button(lx, ly, kHisBtnSubEvt)) {
                        app.his_subview = 0; app.his_page = 0;
                    } else if (point_in_button(lx, ly, kHisBtnSubStat)) {
                        app.his_subview = 1; app.his_page = 0;
                    } else if (point_in_button(lx, ly, kHisBtnSubLog)) {
                        app.his_subview = 2; app.his_page = 0;
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kHisBtnNatPrev) && !app.world.nations.empty()) {
                        app.selected_nation = static_cast<std::uint8_t>(
                            (app.selected_nation + app.world.nations.size() - 1U) % app.world.nations.size());
                    } else if (is_devtools_enabled() && point_in_button(lx, ly, kHisBtnNatNext) && !app.world.nations.empty()) {
                        app.selected_nation = static_cast<std::uint8_t>(
                            (static_cast<std::size_t>(app.selected_nation) + 1U) % app.world.nations.size());
                    } else if (app.his_subview == 0) {
                        const auto* pend = app.politics.active_pending_event();
                        if (pend != nullptr) {
                            const auto* def = engine::politics::HistoricalPoliticsSystem::find_event_def(pend->event_id);
                            std::uint8_t chosen = 0xFFU;
                            if (point_in_button(lx, ly, kHisBtnChoice0)) chosen = 0U;
                            else if (point_in_button(lx, ly, kHisBtnChoice1)) chosen = 1U;
                            else if (point_in_button(lx, ly, kHisBtnChoice2)) chosen = 2U;
                            if (def != nullptr && chosen < def->choice_count) {
                                const bool ok = app.politics.resolve_pending_event(pend->event_id, chosen, true);
                                app.his_status = ok ? "Decisión aplicada al curso histórico." : "No se pudo aplicar.";
                            }
                        } else {
                            if (point_in_button(lx, ly, kHisBtnPgPrev)) app.his_page = std::max(0, app.his_page - 1);
                            else if (point_in_button(lx, ly, kHisBtnPgNext)) ++app.his_page;
                        }
                    } else if (app.his_subview == 1 && app.selected_nation < app.world.nations.size()) {
                        const std::uint8_t dep = app.selected_nation;
                        const auto& ns = app.politics.nation_politics(dep);
                        const std::uint8_t suz = ns.suzerain_nation;
                        if (suz != engine::world::kNoNation) {
                            if (point_in_button(lx, ly, kHisBtnAutonP)) {
                                app.his_status = app.politics.adjust_autonomy(suz, dep, +10) ? "Autonomía +10%." : "Acción no válida.";
                            } else if (point_in_button(lx, ly, kHisBtnTribM)) {
                                app.his_status = app.politics.adjust_tribute(suz, dep, -4) ? "Tributo -4%." : "Acción no válida.";
                            } else if (point_in_button(lx, ly, kHisBtnTribP)) {
                                app.his_status = app.politics.adjust_tribute(suz, dep, +4) ? "Tributo +4%." : "Acción no válida.";
                            } else if (point_in_button(lx, ly, kHisBtnSuppress)) {
                                app.his_status = app.politics.suppress_unrest(suz, dep) ? "Agitación reprimida." : "Acción no válida.";
                            } else if (point_in_button(lx, ly, kHisBtnIndep)) {
                                app.his_status = app.politics.grant_independence(suz, dep, "decreto de emancipación")
                                    ? "Independencia concedida." : "Acción no válida.";
                            }
                        } else {
                            app.his_status = "Entidad soberana sin metrópoli.";
                        }
                    } else if (app.his_subview == 2) {
                        if (point_in_button(lx, ly, kHisBtnPgPrev)) app.his_page = std::max(0, app.his_page - 1);
                        else if (point_in_button(lx, ly, kHisBtnPgNext)) ++app.his_page;
                    }
                    break;
                }

                // 6c. Clic dentro del panel de Coaliciones y Condiciones de Victoria
                if (point_in_vic_panel(app, lx, ly)) {
                    const std::size_t nc = app.world.nations.size();
                    std::uint8_t other = (app.ai_target_nation != app.selected_nation && app.ai_target_nation < nc)
                                             ? app.ai_target_nation
                                             : static_cast<std::uint8_t>((nc > 1U) ? ((app.selected_nation + 1U) % nc) : 0U);
                    if (point_in_button(lx, ly, kVicBtnClose)) {
                        app.show_vic_panel = false;
                    } else if (point_in_button(lx, ly, kVicBtnSubNat)) {
                        app.vic_subview = 0; app.vic_page = 0;
                    } else if (point_in_button(lx, ly, kVicBtnSubCol)) {
                        app.vic_subview = 1; app.vic_page = 0;
                    } else if (point_in_button(lx, ly, kVicBtnSubHist)) {
                        app.vic_subview = 2; app.vic_page = 0;
                    } else if (point_in_button(lx, ly, kVicBtnTgtPrev) && nc > 1U) {
                        other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                        if (other == app.selected_nation) other = static_cast<std::uint8_t>((other + nc - 1U) % nc);
                        app.ai_target_nation = other;
                    } else if (point_in_button(lx, ly, kVicBtnTgtNext) && nc > 1U) {
                        other = static_cast<std::uint8_t>((other + 1U) % nc);
                        if (other == app.selected_nation) other = static_cast<std::uint8_t>((other + 1U) % nc);
                        app.ai_target_nation = other;
                    } else if (point_in_button(lx, ly, kVicBtnPgPrev)) {
                        app.vic_page = std::max(0, app.vic_page - 1);
                    } else if (point_in_button(lx, ly, kVicBtnPgNext)) {
                        ++app.vic_page;
                    } else if (app.vic_subview == 1) {
                        const auto* my_col = app.victory.nation_coalition(app.selected_nation);
                        if (point_in_button(lx, ly, kVicBtnColCreate)) {
                            std::uint32_t cid = 0U;
                            const auto err = app.victory.create_coalition(app.selected_nation, nullptr, &cid);
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "Error al crear")
                                                 : ("Coalición #" + std::to_string(cid) + " fundada.");
                        } else if (point_in_button(lx, ly, kVicBtnColInvite) && my_col != nullptr) {
                            const auto err = app.victory.invite_to_coalition(my_col->coalition_id, app.selected_nation, other);
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "No invitado")
                                                 : "Invitación enviada.";
                        } else if (point_in_button(lx, ly, kVicBtnColAccept)) {
                            const auto pend = app.victory.pending_invitations_for(app.selected_nation);
                            if (pend.empty()) {
                                app.vic_status = "Sin invitaciones pendientes.";
                            } else {
                                const auto err = app.victory.accept_invitation(pend.front().invitation_id, app.selected_nation);
                                app.vic_status = err ? ((err.message != nullptr) ? err.message : "No aceptada")
                                                     : "Coalición aceptada.";
                            }
                        } else if (point_in_button(lx, ly, kVicBtnColReject)) {
                            const auto pend = app.victory.pending_invitations_for(app.selected_nation);
                            if (pend.empty()) {
                                app.vic_status = "Sin invitaciones pendientes.";
                            } else {
                                const auto err = app.victory.reject_invitation(pend.front().invitation_id, app.selected_nation);
                                app.vic_status = err ? ((err.message != nullptr) ? err.message : "Error")
                                                     : "Invitación rechazada.";
                            }
                        } else if (point_in_button(lx, ly, kVicBtnColLeave)) {
                            const auto err = app.victory.leave_coalition(app.selected_nation, "Abandono voluntario");
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "Error")
                                                 : "Has abandonado la coalición.";
                        } else if (point_in_button(lx, ly, kVicBtnColExpel)) {
                            const auto err = app.victory.expel_member(app.selected_nation, other, "Expulsión del liderazgo");
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "No expulsado")
                                                 : "Miembro expulsado.";
                        } else if (point_in_button(lx, ly, kVicBtnColTarget) && my_col != nullptr) {
                            const auto err = app.victory.set_coordinated_target(
                                my_col->coalition_id, app.selected_nation, other,
                                app.render_opts.selected_province, true, true);
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "Error objetivo")
                                                 : "Objetivo coordinado actualizado.";
                        } else if (point_in_button(lx, ly, kVicBtnColDiss) && my_col != nullptr) {
                            const auto err = app.victory.dissolve_coalition(my_col->coalition_id, app.selected_nation, "Disolución voluntaria");
                            app.vic_status = err ? ((err.message != nullptr) ? err.message : "No disuelta")
                                                 : "Coalición disuelta.";
                        }
                    }
                    break;
                }

                // 7. Clic sobre el mapa (órdenes militares o selección de provincia/ejército)
                if (ly >= kTopBarHeight && ly < kTopBarHeight + kMapViewHeight) {
                    int mx = 0, my = 0;
                    logical_to_map_coords(app, lx, ly, mx, my);
                    const std::uint16_t pid = app.world.province_at(mx, my);
                    auto target_armies = [&]() -> std::vector<std::uint32_t> {
                        if (app.multi_sel_armies.size() >= 2U) return app.multi_sel_armies;
                        std::vector<std::uint32_t> one;
                        if (app.selected_army_id != engine::military::kInvalidMilitaryId) {
                            one.push_back(app.selected_army_id);
                        }
                        return one;
                    };
                    if (app.mil_target_mode == MilTargetMode::Move) {
                        const auto ids = target_armies();
                        if (!ids.empty()) {
                            if (app.sync_target_pending && ids.size() >= 2U && pid != engine::world::kNoProvince) {
                                const auto err = app.mil.synchronize_armies_arrival(ids, pid, false);
                                if (err.is_ok()) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Llegada sincronizada",
                                        std::to_string(ids.size()) + " ejércitos marchan hacia " + app.world.provinces[pid].name + ".",
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.8);
                                } else {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Sincronización rechazada",
                                        (err.message != nullptr) ? err.message : "No fue posible sincronizar las rutas.",
                                        "Verifique acceso diplomático y dominio de las unidades.",
                                        true, pid);
                                }
                                app.sync_target_pending = false;
                                app.mil_target_mode = MilTargetMode::None;
                                break;
                            }
                            std::size_t ok_count = 0U;
                            std::size_t fail_count = 0U;
                            const char* last_err = nullptr;
                            bool any_road_pt = false;
                            bool any_naval_disembark = false;
                            const float road_snap_px = std::clamp(28.0f / std::max(1.0f, app.lod_zoom_smooth), 8.0f, 28.0f);
                            const float naval_snap_px = std::clamp(40.0f / std::max(1.0f, app.lod_zoom_smooth), 18.0f, 44.0f);
                            for (std::uint32_t aid : ids) {
                                const auto* sa = app.mil.find_army(aid);
                                if (sa == nullptr || !sa->is_alive()) continue;
                                if (sa->domain == engine::military::UnitDomain::Naval && pid == engine::world::kNoProvince) {
                                    const auto err = app.mil.issue_naval_move_to_point(
                                        aid, static_cast<float>(mx), static_cast<float>(my), naval_snap_px);
                                    if (err.is_ok()) ++ok_count;
                                    else { ++fail_count; last_err = err.message; }
                                } else if (sa->domain == engine::military::UnitDomain::Land) {
                                    const auto err = app.mil.issue_move_order_to_point(
                                        aid, static_cast<float>(mx), static_cast<float>(my), road_snap_px);
                                    if (err.is_ok()) {
                                        ++ok_count;
                                        if (const auto* upd = app.mil.find_army(aid)) {
                                            if (upd->has_road_goal_pos) any_road_pt = true;
                                            if (upd->auto_embark_pending || upd->amphibious_state != engine::military::AmphibiousState::None) {
                                                any_naval_disembark = true;
                                            }
                                        }
                                    } else {
                                        ++fail_count;
                                        last_err = err.message;
                                    }
                                } else if (pid != engine::world::kNoProvince) {
                                    const auto err = app.mil.issue_move_order(aid, pid);
                                    if (err.is_ok()) {
                                        ++ok_count;
                                        if (const auto* upd = app.mil.find_army(aid)) {
                                            if (upd->auto_disembark_pending ||
                                                upd->amphibious_state == engine::military::AmphibiousState::Landing ||
                                                upd->amphibious_state == engine::military::AmphibiousState::PreparingLanding) {
                                                any_naval_disembark = true;
                                            }
                                        }
                                    } else {
                                        ++fail_count;
                                        last_err = err.message;
                                    }
                                }
                            }
                            if (ok_count > 0U || fail_count > 0U) {
                                if (ok_count > 0U && fail_count == 0U) {
                                    const char* mil_msg = app.mil.last_status_message();
                                    const std::string detail = (ok_count == 1U && (any_road_pt || any_naval_disembark) && mil_msg != nullptr && mil_msg[0] != '\0')
                                        ? std::string(mil_msg)
                                        : (std::to_string(ok_count) + " fuerza(s) en ruta hacia " +
                                           ((pid == engine::world::kNoProvince)
                                                ? std::string("aguas abiertas")
                                                : (any_road_pt
                                                       ? ("tramo de carretera en " + app.world.provinces[pid].name)
                                                       : app.world.provinces[pid].name)) + ".");
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        any_naval_disembark ? "Desembarco / travesía ordenada" : "Orden de marcha aceptada",
                                        detail,
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    if (pid != engine::world::kNoProvince && !any_road_pt) {
                                        app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.5);
                                    }
                                } else if (ok_count > 0U) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Warning,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Orden parcial",
                                        std::to_string(ok_count) + " aceptada(s), " + std::to_string(fail_count) + " rechazada(s).",
                                        engine::runtime::AudioEventKind::Warning,
                                        "", (last_err != nullptr) ? last_err : "", pid, true);
                                } else {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Orden de marcha rechazada",
                                        (last_err != nullptr) ? last_err : "Destino inválido o inaccesible.",
                                        "Compruebe frontera, acceso diplomático o tipo de terreno.",
                                        true, pid);
                                }
                                app.sync_target_pending = false;
                                app.mil_target_mode = MilTargetMode::None;
                                break;
                            }
                        }
                    }
                    if (app.mil_target_mode == MilTargetMode::Disembark) {
                        const auto ids = target_armies();
                        if (!ids.empty()) {
                            if (pid == engine::world::kNoProvince || pid >= app.world.provinces.size()) {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Desembarco cancelado",
                                    "Seleccione una provincia costera o interior, no alta mar.",
                                    "Use DESEMB. y haga clic sobre tierra firme.",
                                    false, engine::world::kNoProvince);
                                app.mil_target_mode = MilTargetMode::None;
                                break;
                            }
                            std::size_t ok_d = 0U;
                            std::size_t fail_d = 0U;
                            const char* last_err = nullptr;
                            for (std::uint32_t aid : ids) {
                                const auto* sa = app.mil.find_army(aid);
                                if (sa == nullptr || !sa->is_alive()) continue;
                                const auto err = (sa->domain == engine::military::UnitDomain::Naval)
                                    ? app.mil.order_naval_disembark_at_province(aid, pid)
                                    : app.mil.issue_move_order(aid, pid);
                                if (err.is_ok()) ++ok_d;
                                else { ++fail_d; last_err = err.message; }
                            }
                            if (ok_d > 0U && fail_d == 0U) {
                                const char* mil_msg = app.mil.last_status_message();
                                const std::string detail = (ok_d == 1U && mil_msg != nullptr && mil_msg[0] != '\0')
                                    ? std::string(mil_msg)
                                    : (std::to_string(ok_d) + " fuerza(s) en desembarco hacia " + app.world.provinces[pid].name + ".");
                                app.feedback.push(
                                    engine::runtime::FeedbackLifecycle::Accepted,
                                    engine::runtime::FeedbackTone::Success,
                                    engine::runtime::FeedbackCategory::Military,
                                    "Desembarco ordenado",
                                    detail,
                                    engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                    "", "", pid, true);
                                app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.5);
                            } else {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Desembarco rechazado",
                                    (last_err != nullptr) ? last_err : "No hay ruta marítima ni costa alcanzable.",
                                    "Verifique paso marítimo o acceso portuario.",
                                    true, pid);
                            }
                            app.mil_target_mode = MilTargetMode::None;
                            break;
                        }
                    }
                    if (app.mil_target_mode == MilTargetMode::RangedAttack) {
                        const auto ids = target_armies();
                        if (!ids.empty()) {
                            std::uint8_t atk_nat = active_player_nation(app);
                            for (std::uint32_t aid : ids) {
                                if (const auto* sa0 = app.mil.find_army(aid)) {
                                    if (sa0->is_alive()) { atk_nat = sa0->owner_nation; break; }
                                }
                            }
                            std::uint32_t clicked_enemy = engine::military::kInvalidMilitaryId;
                            if (app.filter_armies) {
                                std::vector<int> p_slot(app.world.provinces.size(), 0);
                                std::vector<int> n_slot(app.mil.naval_graph().nodes().size(), 0);
                                const auto sim_now_hit = app.sim.current_time();
                                int best_d2 = 20 * 20;
                                for (const auto& a : app.mil.armies()) {
                                    if (!a.is_alive()) continue;
                                    if (a.domain != engine::military::UnitDomain::Naval &&
                                        a.location_province >= app.world.provinces.size()) {
                                        continue;
                                    }
                                    int px = 0, py = 0;
                                    compute_army_screen_pos(app, a, p_slot, n_slot, sim_now_hit, px, py);
                                    if (!app.mil.are_nations_hostile(atk_nat, a.owner_nation)) continue;
                                    if (lx >= px - 3 && lx <= px + 36 && ly >= py - 3 && ly <= py + 26) {
                                        const int cx_a = px + 12;
                                        const int cy_a = py + 12;
                                        const int d2 = (lx - cx_a) * (lx - cx_a) + (ly - cy_a) * (ly - cy_a);
                                        if (d2 <= best_d2 || clicked_enemy == engine::military::kInvalidMilitaryId) {
                                            best_d2 = d2;
                                            clicked_enemy = a.id;
                                        }
                                    }
                                }
                            }
                            if (clicked_enemy != engine::military::kInvalidMilitaryId) {
                                std::size_t ok_c = 0U;
                                const char* last_err = nullptr;
                                for (std::uint32_t aid : ids) {
                                    const auto err = app.mil.issue_ranged_attack_army(aid, clicked_enemy);
                                    if (err.is_ok()) ++ok_c;
                                    else last_err = err.message;
                                }
                                if (ok_c > 0U) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Bombardeo fijado",
                                        std::to_string(ok_c) + " unidad(es) apuntan a fuerza enemiga.",
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    if (pid != engine::world::kNoProvince) {
                                        app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Warning, 1.8);
                                    }
                                } else {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Bombardeo rechazado",
                                        (last_err != nullptr) ? last_err : "Objetivo fuera de alcance o sin capacidad de fuego.",
                                        "Acerque artillería o buques con alcance suficiente.",
                                        true, pid);
                                }
                                app.mil_target_mode = MilTargetMode::None;
                                break;
                            }
                            if (pid != engine::world::kNoProvince) {
                                std::size_t ok_c = 0U;
                                const char* last_err = nullptr;
                                for (std::uint32_t aid : ids) {
                                    const auto err = app.mil.issue_ranged_attack(aid, pid);
                                    if (err.is_ok()) ++ok_c;
                                    else last_err = err.message;
                                }
                                if (ok_c > 0U) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Fuego a distancia aceptado",
                                        "Objetivo: " + app.world.provinces[pid].name + ".",
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Warning, 1.8);
                                } else {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Fuego a distancia rechazado",
                                        (last_err != nullptr) ? last_err : "La provincia no está al alcance.",
                                        "Seleccione un objetivo hostil dentro del rango.",
                                        true, pid);
                                }
                                app.mil_target_mode = MilTargetMode::None;
                                break;
                            }
                        }
                    }
                    if (app.mil_target_mode == MilTargetMode::AttackMove && pid != engine::world::kNoProvince) {
                        const auto ids = target_armies();
                        if (!ids.empty()) {
                            std::size_t ok_c = 0U;
                            const char* last_err = nullptr;
                            for (std::uint32_t aid : ids) {
                                const auto err = app.mil.issue_attack_move_order(aid, pid);
                                if (err.is_ok()) ++ok_c;
                                else last_err = err.message;
                            }
                            if (ok_c > 0U) {
                                app.feedback.push(
                                    engine::runtime::FeedbackLifecycle::Accepted,
                                    engine::runtime::FeedbackTone::Success,
                                    engine::runtime::FeedbackCategory::Military,
                                    "Orden de ataque aceptada",
                                    std::to_string(ok_c) + " fuerza(s) avanzan sobre " + app.world.provinces[pid].name + ".",
                                    engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                    "", "", pid, true);
                                app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Warning, 1.8);
                            } else {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Ataque rechazado",
                                    (last_err != nullptr) ? last_err : "No se puede atacar esta provincia.",
                                    "Confirme el estado de guerra o ruta de avance.",
                                    true, pid);
                            }
                            app.mil_target_mode = MilTargetMode::None;
                            break;
                        }
                    }
                    if (app.mil_target_mode == MilTargetMode::AddWaypoint && pid != engine::world::kNoProvince) {
                        const auto ids = target_armies();
                        if (!ids.empty()) {
                            std::size_t ok_c = 0U;
                            const char* last_err = nullptr;
                            for (std::uint32_t aid : ids) {
                                const auto err = app.mil.append_waypoint(aid, pid);
                                if (err.is_ok()) ++ok_c;
                                else last_err = err.message;
                            }
                            if (ok_c > 0U) {
                                app.feedback.push(
                                    engine::runtime::FeedbackLifecycle::Accepted,
                                    engine::runtime::FeedbackTone::Info,
                                    engine::runtime::FeedbackCategory::Military,
                                    "Escala añadida",
                                    "Ruta ampliada por " + app.world.provinces[pid].name + ".",
                                    engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                    "", "", pid, true);
                                app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Info, 1.4);
                            } else {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Escala rechazada",
                                    (last_err != nullptr) ? last_err : "No se pudo añadir la escala.",
                                    "Verifique conectividad desde el destino actual.",
                                    true, pid);
                            }
                            app.mil_target_mode = MilTargetMode::None;
                            break;
                        }
                    }
                    if (app.mil_target_mode == MilTargetMode::AirPatrol &&
                        pid != engine::world::kNoProvince &&
                        app.selected_army_id != engine::military::kInvalidMilitaryId) {
                        const auto err = app.mil.issue_air_patrol_order(app.selected_army_id, pid);
                        if (err.is_ok()) {
                            app.feedback.push(
                                engine::runtime::FeedbackLifecycle::Accepted,
                                engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Military,
                                "Patrulla aérea asignada",
                                "Sector: " + app.world.provinces[pid].name + ".",
                                engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                "", "", pid, true);
                            app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Info, 1.5);
                        } else {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Military,
                                "Patrulla aérea rechazada",
                                (err.message != nullptr) ? err.message : "Sector fuera del radio aéreo.",
                                "Verifique aeródromo y autonomía de la escuadrilla.",
                                true, pid);
                        }
                        app.mil_target_mode = MilTargetMode::None;
                        break;
                    }
                    if (app.mil_target_mode == MilTargetMode::AirIntercept &&
                        pid != engine::world::kNoProvince &&
                        app.selected_army_id != engine::military::kInvalidMilitaryId) {
                        const auto err = app.mil.issue_air_intercept_order(app.selected_army_id, pid);
                        if (err.is_ok()) {
                            app.feedback.push(
                                engine::runtime::FeedbackLifecycle::Accepted,
                                engine::runtime::FeedbackTone::Success,
                                engine::runtime::FeedbackCategory::Military,
                                "Intercepción aérea asignada",
                                "Sector: " + app.world.provinces[pid].name + ".",
                                engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                "", "", pid, true);
                            app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Warning, 1.5);
                        } else {
                            app.feedback.push_rejection(
                                engine::runtime::FeedbackCategory::Military,
                                "Intercepción rechazada",
                                (err.message != nullptr) ? err.message : "No fue posible interceptar.",
                                "Compruebe radio operativo y disponibilidad aérea.",
                                true, pid);
                        }
                        app.mil_target_mode = MilTargetMode::None;
                        break;
                    }
                    if (app.mil_target_mode == MilTargetMode::DeployGeneral) {
                        const std::uint8_t pnat_d = active_player_nation(app);
                        if (pid != engine::world::kNoProvince && pid < app.world.provinces.size() &&
                            app.pending_deploy_general_id != engine::military::kInvalidGeneralId) {
                            std::uint32_t out_aid = engine::military::kInvalidMilitaryId;
                            const auto err = app.mil.deploy_general(
                                pnat_d, app.pending_deploy_general_id, pid, &out_aid);
                            if (err.is_ok()) {
                                const auto* gspec = engine::military::find_general_spec(app.pending_deploy_general_id);
                                const std::string gname = (gspec != nullptr) ? gspec->name : "General";
                                app.feedback.push(
                                    engine::runtime::FeedbackLifecycle::Accepted,
                                    engine::runtime::FeedbackTone::Success,
                                    engine::runtime::FeedbackCategory::Military,
                                    "Despliegue de general iniciado",
                                    gname + " se moviliza hacia " + app.world.provinces[pid].name + " (2 h).",
                                    engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                    "", "", pid, true);
                                app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.8);
                                app.mil_target_mode = MilTargetMode::None;
                                app.pending_deploy_general_id = engine::military::kInvalidGeneralId;
                            } else {
                                app.feedback.push_rejection(
                                    engine::runtime::FeedbackCategory::Military,
                                    "Despliegue no disponible",
                                    (err.message != nullptr) ? err.message : "Provincia no válida para despliegue.",
                                    "Requiere provincia propia con moral >= 65% (o costa con flota libre para almirantes).",
                                    true, pid);
                            }
                        } else {
                            app.mil_target_mode = MilTargetMode::None;
                            app.pending_deploy_general_id = engine::military::kInvalidGeneralId;
                        }
                        break;
                    }

                    // Si se hace clic sobre una burbuja de combate activa (tierra o mar), abrir visor HOI4.
                    {
                        const auto cb_ctx = make_combat_ui_ctx(app);
                        if (engine::runtime::handle_map_combat_bubble_click(app.combat_ui, cb_ctx, lx, ly)) {
                            engine::runtime::close_quick_build_ui(app.quick_build_ui);
                            app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                            break;
                        }
                    }

                    // Sin modo de orden activo: doble clic abre vista inmediata;
                    // un clic sostenido y arrastrado traza el lazo de relleno para selección múltiple,
                    // o si se suelta sin arrastrar ejecuta el clic simple de tropa/provincia.
                    if (event.button.clicks >= 2) {
                        app.lclick_lasso_armed = false;
                        app.box_selecting = false;
                        app.lasso_points.clear();
                        apply_strategic_left_single_click(app, lx, ly, event.button.clicks);
                    } else {
                        app.lclick_lasso_armed = true;
                        app.box_selecting = false;
                        app.box_x0 = lx;
                        app.box_y0 = ly;
                        app.box_x1 = lx;
                        app.box_y1 = ly;
                        app.lasso_points.clear();
                        app.lasso_points.push_back(engine::runtime::LassoPoint{lx, ly});
                    }
                }
                break;
            }

            case SDL_MOUSEBUTTONUP: {
                int lx = event.button.x;
                int ly = event.button.y;
                if (app.display_scale_pref == 1) {
                    lx -= (app.window_w - kLogicalWidth) / 2;
                    ly -= (app.window_h - kLogicalHeight) / 2;
                }
                if (event.button.button == SDL_BUTTON_LEFT && (app.box_selecting || app.lclick_lasso_armed)) {
                    const bool was_lasso = app.box_selecting;
                    const int start_x = app.box_x0;
                    const int start_y = app.box_y0;
                    const int clx = std::max(0, std::min(kLogicalWidth - 1, lx));
                    const int cly = std::max(kTopBarHeight, std::min(kTopBarHeight + kMapViewHeight - 1, ly));
                    std::vector<engine::runtime::LassoPoint> poly = std::move(app.lasso_points);
                    app.lclick_lasso_armed = false;
                    app.box_selecting = false;
                    app.lasso_points.clear();

                    if (was_lasso && !app.show_main_menu &&
                        app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
                        if (poly.empty()) {
                            poly.push_back(engine::runtime::LassoPoint{start_x, start_y});
                        }
                        if (poly.back().x != clx || poly.back().y != cly) {
                            poly.push_back(engine::runtime::LassoPoint{clx, cly});
                        }
                        const bool additive = app.shift_held || app.ctrl_held;
                        const std::uint8_t pnat = active_player_nation(app);
                        app.multi_sel_provs.clear();
                        if (!additive) {
                            app.multi_sel_armies.clear();
                        } else if (app.multi_sel_armies.empty() && app.ctx_focus_army &&
                                   app.selected_army_id != engine::military::kInvalidMilitaryId) {
                            if (const auto* cur = app.mil.find_army(app.selected_army_id)) {
                                if (cur->is_alive() && (cur->owner_nation == pnat || is_devtools_enabled())) {
                                    app.multi_sel_armies.push_back(cur->id);
                                }
                            }
                        }

                        std::size_t newly_added = 0U;
                        if (app.filter_armies) {
                            const auto sim_now = app.sim.current_time();
                            const engine::runtime::LodLevel cur_lod = engine::runtime::lod_for_zoom(app.camera.zoom());
                            if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
                                rebuild_lod4_clusters(app, sim_now);
                                for (const auto& cl : app.lod4_clusters) {
                                    if (cl.owner_nation != pnat && !is_devtools_enabled()) continue;
                                    if (engine::runtime::marker_captured_by_lasso(cl.center_x, cl.center_y, poly, 9)) {
                                        for (std::uint32_t aid : cl.army_ids) {
                                            if (std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), aid) ==
                                                app.multi_sel_armies.end()) {
                                                app.multi_sel_armies.push_back(aid);
                                                ++newly_added;
                                            }
                                        }
                                    }
                                }
                            } else {
                                std::vector<int> prov_slot(app.world.provinces.size(), 0);
                                std::vector<int> naval_slot(app.mil.naval_graph().nodes().size(), 0);
                                for (const auto& a : app.mil.armies()) {
                                    if (!a.is_alive()) continue;
                                    if (a.owner_nation != pnat && !is_devtools_enabled()) continue;
                                    if (a.domain != engine::military::UnitDomain::Naval &&
                                        a.location_province >= app.world.provinces.size()) {
                                        continue;
                                    }
                                    int px = 0;
                                    int py = 0;
                                    compute_army_screen_pos(app, a, prov_slot, naval_slot, sim_now, px, py);
                                    if (engine::runtime::marker_captured_by_lasso(px + 12, py + 12, poly, 7)) {
                                        if (std::find(app.multi_sel_armies.begin(), app.multi_sel_armies.end(), a.id) ==
                                            app.multi_sel_armies.end()) {
                                            app.multi_sel_armies.push_back(a.id);
                                            ++newly_added;
                                        }
                                    }
                                }
                            }
                        }

                        if (app.multi_sel_armies.size() == 1U) {
                            const std::uint32_t only_id = app.multi_sel_armies[0];
                            app.multi_sel_armies.clear();
                            app.selected_army_id = only_id;
                            app.ctx_focus_army = true;
                            if (const auto* sa = app.mil.find_army(only_id)) {
                                if (is_devtools_enabled()) app.selected_nation = sa->owner_nation;
                                else app.selected_nation = app.player_nation_id;
                                if (app.render_opts.selected_province != engine::world::kNoProvince) {
                                    app.render_opts.selected_province = engine::world::kNoProvince;
                                    app.map_dirty = true;
                                }
                            }
                            if (newly_added > 0U) {
                                app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                            }
                        } else if (!app.multi_sel_armies.empty()) {
                            app.selected_army_id = app.multi_sel_armies[0];
                            app.ctx_focus_army = true;
                            if (newly_added > 0U) {
                                app.feedback.play_sound(engine::runtime::AudioEventKind::Select);
                            }
                        } else if (!additive) {
                            app.ctx_focus_army = false;
                        }
                    } else if (!was_lasso && !app.show_main_menu &&
                               app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
                               start_y >= kTopBarHeight && start_y < kTopBarHeight + kMapViewHeight) {
                        apply_strategic_left_single_click(app, start_x, start_y, 1U);
                    }
                }
                if (event.button.button == SDL_BUTTON_RIGHT) {
                    const bool quick_click = app.rclick_active && !app.rclick_moved;
                    app.rclick_active = false;
                    app.dragging = false;
                    if (quick_click && !app.show_main_menu &&
                        app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
                        ly >= kTopBarHeight && ly < kTopBarHeight + kMapViewHeight) {
                        std::vector<std::uint32_t> ord_ids;
                        const std::uint8_t pnat = active_player_nation(app);
                        if (app.multi_sel_armies.size() >= 2U) {
                            ord_ids = app.multi_sel_armies;
                        } else if (app.ctx_focus_army && app.selected_army_id != engine::military::kInvalidMilitaryId) {
                            if (const auto* sa = app.mil.find_army(app.selected_army_id)) {
                                if (sa->is_alive() && (sa->owner_nation == pnat || is_devtools_enabled())) {
                                    ord_ids.push_back(sa->id);
                                }
                            }
                        }
                        if (!ord_ids.empty()) {
                            int mx = 0, my = 0;
                            logical_to_map_coords(app, lx, ly, mx, my);
                            const std::uint16_t pid = app.world.province_at(mx, my);
                            if (app.sync_target_pending && ord_ids.size() >= 2U && pid != engine::world::kNoProvince) {
                                const auto err = app.mil.synchronize_armies_arrival(ord_ids, pid, false);
                                if (err.is_ok()) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Llegada sincronizada",
                                        std::to_string(ord_ids.size()) + " ejércitos marchan hacia " + app.world.provinces[pid].name + ".",
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.8);
                                } else {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Sincronización rechazada",
                                        (err.message != nullptr) ? err.message : "No fue posible sincronizar las rutas.",
                                        "Verifique acceso diplomático y dominio de las unidades.",
                                        true, pid);
                                }
                            } else {
                                std::size_t ok_c = 0U;
                                std::size_t fail_c = 0U;
                                const char* last_err = nullptr;
                                bool any_road_pt = false;
                                bool any_naval_disembark = false;
                                const float road_snap_px = std::clamp(28.0f / std::max(1.0f, app.lod_zoom_smooth), 8.0f, 28.0f);
                                const float naval_snap_px = std::clamp(40.0f / std::max(1.0f, app.lod_zoom_smooth), 18.0f, 44.0f);
                                for (std::uint32_t aid : ord_ids) {
                                    const auto* sa = app.mil.find_army(aid);
                                    if (sa == nullptr || !sa->is_alive()) continue;
                                    if (sa->owner_nation != pnat && !is_devtools_enabled()) continue;
                                    if (sa->domain == engine::military::UnitDomain::Naval && pid == engine::world::kNoProvince) {
                                        const auto err = app.mil.issue_naval_move_to_point(
                                            aid, static_cast<float>(mx), static_cast<float>(my), naval_snap_px);
                                        if (err.is_ok()) ++ok_c;
                                        else { ++fail_c; last_err = err.message; }
                                    } else if (sa->domain == engine::military::UnitDomain::Land) {
                                        const auto err = app.mil.issue_move_order_to_point(
                                            aid, static_cast<float>(mx), static_cast<float>(my), road_snap_px);
                                        if (err.is_ok()) {
                                            ++ok_c;
                                            if (const auto* upd = app.mil.find_army(aid)) {
                                                if (upd->has_road_goal_pos) any_road_pt = true;
                                                if (upd->auto_embark_pending || upd->amphibious_state != engine::military::AmphibiousState::None) {
                                                    any_naval_disembark = true;
                                                }
                                            }
                                        } else {
                                            ++fail_c;
                                            last_err = err.message;
                                        }
                                    } else if (pid != engine::world::kNoProvince) {
                                        const auto err = app.mil.issue_move_order(aid, pid);
                                        if (err.is_ok()) {
                                            ++ok_c;
                                            if (const auto* upd = app.mil.find_army(aid)) {
                                                if (upd->auto_disembark_pending ||
                                                    upd->amphibious_state == engine::military::AmphibiousState::Landing ||
                                                    upd->amphibious_state == engine::military::AmphibiousState::PreparingLanding) {
                                                    any_naval_disembark = true;
                                                }
                                            }
                                        } else {
                                            ++fail_c;
                                            last_err = err.message;
                                        }
                                    }
                                }
                                if (ok_c > 0U && fail_c == 0U) {
                                    const char* mil_msg = app.mil.last_status_message();
                                    const std::string detail = (ok_c == 1U && (any_road_pt || any_naval_disembark) && mil_msg != nullptr && mil_msg[0] != '\0')
                                        ? std::string(mil_msg)
                                        : (std::to_string(ok_c) + " fuerza(s) en ruta hacia " +
                                           ((pid == engine::world::kNoProvince)
                                                ? std::string("aguas abiertas")
                                                : (any_road_pt
                                                       ? ("tramo de carretera en " + app.world.provinces[pid].name)
                                                       : app.world.provinces[pid].name)) + ".");
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Success,
                                        engine::runtime::FeedbackCategory::Military,
                                        any_naval_disembark ? "Desembarco / travesía ordenada" : "Orden de marcha aceptada",
                                        detail,
                                        engine::runtime::AudioEventKind::MilitaryOrderAccepted,
                                        "", "", pid, true);
                                    if (pid != engine::world::kNoProvince && !any_road_pt) {
                                        app.feedback.trigger_province_pulse(pid, engine::runtime::FeedbackTone::Success, 1.5);
                                    }
                                } else if (ok_c > 0U) {
                                    app.feedback.push(
                                        engine::runtime::FeedbackLifecycle::Accepted,
                                        engine::runtime::FeedbackTone::Warning,
                                        engine::runtime::FeedbackCategory::Military,
                                        "Orden parcial",
                                        std::to_string(ok_c) + " aceptada(s), " + std::to_string(fail_c) + " rechazada(s).",
                                        engine::runtime::AudioEventKind::Warning,
                                        "", (last_err != nullptr) ? last_err : "", pid, true);
                                } else if (fail_c > 0U) {
                                    app.feedback.push_rejection(
                                        engine::runtime::FeedbackCategory::Military,
                                        "Orden de marcha rechazada",
                                        (last_err != nullptr) ? last_err : "Destino inválido o inaccesible.",
                                        "Compruebe frontera, acceso diplomático o tipo de terreno.",
                                        true, pid);
                                }
                            }
                            app.sync_target_pending = false;
                            app.mil_target_mode = MilTargetMode::None;
                        }
                    }
                }
                if (event.button.button == SDL_BUTTON_MIDDLE) {
                    app.dragging = false;
                }
                break;
            }

            default:
                break;
        }
    }

    // Actualizar provincia bajo el cursor solo cuando está sobre el mapa visible.
    std::uint16_t new_hover = engine::world::kNoProvince;
    if (!app.show_main_menu && !app.show_scenario_panel &&
        app.prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
        app.mouse_ly >= kTopBarHeight && app.mouse_ly < (kTopBarHeight + kMapViewHeight) &&
        app.mouse_lx >= 0 && app.mouse_lx < kLogicalWidth &&
        !point_in_sim_panel(app, app.mouse_lx, app.mouse_ly) &&
        !point_in_info_panel(app, app.mouse_lx, app.mouse_ly) &&
        !point_in_mil_panel(app, app.mouse_lx, app.mouse_ly) &&
        !point_in_ai_panel(app, app.mouse_lx, app.mouse_ly) &&
        !point_in_econ_panel(app, app.mouse_lx, app.mouse_ly) &&
        !point_in_spectator_ui(app, app.mouse_lx, app.mouse_ly)) {
        int mx = 0, my = 0;
        logical_to_map_coords(app, app.mouse_lx, app.mouse_ly, mx, my);
        new_hover = app.world.province_at(mx, my);
    }
    if (new_hover != app.render_opts.hovered_province) {
        app.render_opts.hovered_province = new_hover;
        app.map_dirty = true;
    }
}

engine::core::Error on_init(void* user_data) noexcept {
    auto* app = static_cast<IronFrontApp*>(user_data);
    if (app == nullptr) {
        return engine::core::Error::make(engine::core::ErrorCode::InvalidArgument, "Estado nulo");
    }

    engine::platform::init_persistent_storage_async();

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error en SDL_Init");
    }

    Uint32 win_flags = SDL_WINDOW_SHOWN;
#if !defined(__EMSCRIPTEN__)
    win_flags |= SDL_WINDOW_RESIZABLE;
#endif
    app->window = SDL_CreateWindow(
        engine::localization::tr(engine::localization::StringId::AppTitle),
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        kWindowWidth,
        kWindowHeight,
        win_flags);
    if (app->window == nullptr) {
        SDL_Quit();
        return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error al crear ventana SDL");
    }

    app->renderer = SDL_CreateRenderer(
        app->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    app->software_renderer = false;
    if (app->renderer == nullptr) {
        app->renderer = SDL_CreateRenderer(app->window, -1, SDL_RENDERER_SOFTWARE);
        app->software_renderer = (app->renderer != nullptr);
    }
    if (app->renderer == nullptr) {
        SDL_DestroyWindow(app->window);
        app->window = nullptr;
        SDL_Quit();
        return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error al crear renderizador SDL");
    }

    SDL_RendererInfo info = {};
    if (SDL_GetRendererInfo(app->renderer, &info) == 0 && info.name != nullptr) {
        app->renderer_name = info.name;
    } else {
        app->renderer_name = app->software_renderer ? "software" : "desconocido";
    }

    SDL_RenderSetLogicalSize(app->renderer, kLogicalWidth, kLogicalHeight);
    SDL_RenderSetIntegerScale(app->renderer, SDL_FALSE);

    app->map_texture = SDL_CreateTexture(
        app->renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING,
        kMapWidth,
        kMapHeight);
    if (app->map_texture == nullptr) {
        ENGINE_LOG_ERROR("gfx", "Error al crear textura del mapa: %s", SDL_GetError());
        return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error en SDL_CreateTexture");
    }
#if SDL_VERSION_ATLEAST(2, 0, 12)
    SDL_SetTextureScaleMode(app->map_texture, SDL_ScaleModeNearest);
#endif
    SDL_SetTextureBlendMode(app->map_texture, SDL_BLENDMODE_NONE);

    app->fog_texture = SDL_CreateTexture(
        app->renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STREAMING,
        IronFrontApp::kFogWidth,
        IronFrontApp::kFogHeight);
    if (app->fog_texture != nullptr) {
#if SDL_VERSION_ATLEAST(2, 0, 12)
        SDL_SetTextureScaleMode(app->fog_texture, SDL_ScaleModeLinear);
#endif
        SDL_SetTextureBlendMode(app->fog_texture, SDL_BLENDMODE_BLEND);
    }

    app->micro_badge_atlas.initialize(app->renderer);
    g_micro_badge_atlas = &app->micro_badge_atlas;
    // Sonda de geometría por lotes: en renderer software el rasterizador de
    // SDL_RenderGeometry puede ser más lento que las primitivas, así que solo
    // se activa con aceleración (o forzado con IF_FORCE_GEOMETRY=1 para medir).
    {
        const bool allow_geo = !app->software_renderer || std::getenv("IF_FORCE_GEOMETRY") != nullptr;
        app->unit_batch_geometry = app->unit_batch.probe_geometry(app->renderer, allow_geo);
    }

    if (!app->iso_renderer.initialize(app->renderer)) {
        ENGINE_LOG_ERROR("gfx", "Error al crear atlas pixel art isométrico: %s", SDL_GetError());
        return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error en IsoCityRenderer::initialize");
    }

    // Cargar paquete histórico offline de 1908 (Europa, Norte de África, Anatolia y Levante).
    const char* kGeoPaths[] = {
        "data/europa_1908.ifgeo", "../data/europa_1908.ifgeo", "/data/europa_1908.ifgeo",
        "data/germany.ifgeo", "../data/germany.ifgeo", "/data/germany.ifgeo"
    };
    for (const char* gp : kGeoPaths) {
        if (engine::geo::load_geopack_from_file(gp, app->real_pack).is_ok()) {
            app->real_pack_loaded = true;
            ENGINE_LOG_INFO(
                "geo",
                "Paquete geográfico cargado desde '%s' (v%u, %zu bytes, %.1f ms, %zu épocas, %zu fuentes)",
                gp,
                app->real_pack.version,
                app->real_pack.file_size_bytes,
                static_cast<double>(app->real_pack.load_time_us) / 1000.0,
                app->real_pack.periods.size(),
                app->real_pack.sources.size());
            break;
        }
    }

    bool ok = false;
    if (app->real_pack_loaded) {
        ok = load_real_scenario(*app, 1914, engine::geo::AdminDetailLevel::Admin1);
    }
    if (!ok) {
        if (kEnableLegacyModesAndScenarios) {
            ENGINE_LOG_WARN("geo", "Paquete real no disponible; iniciando en modo procedural");
            if (!regenerate_world(*app, kCuratedSeeds[0])) {
                return engine::core::Error::make(engine::core::ErrorCode::PlatformFailure, "Error al generar mundo inicial");
            }
        } else {
            return engine::core::Error::make(engine::core::ErrorCode::FileNotFound,
                "No se encontró el paquete histórico data/europa_1908.ifgeo");
        }
    }

    return engine::core::Error::ok();
}

void draw_halo_text(
    SDL_Renderer* renderer,
    int x,
    int y,
    const char* text,
    engine::graphics::Color fg,
    engine::graphics::Color bg,
    int tracked_step = 6) noexcept {
    if (renderer == nullptr || text == nullptr) return;
    const char* ptr = text;
    int cx = x;
    while (*ptr != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(ptr);
        set_color(renderer, bg);
        draw_glyph_5x7(renderer, cx - 1, y, cp, 1);
        draw_glyph_5x7(renderer, cx + 1, y, cp, 1);
        draw_glyph_5x7(renderer, cx, y - 1, cp, 1);
        draw_glyph_5x7(renderer, cx, y + 1, cp, 1);
        set_color(renderer, fg);
        draw_glyph_5x7(renderer, cx, y, cp, 1);
        cx += tracked_step;
    }
}

void clean_map_label(const std::string& raw, char* out, std::size_t out_sz) noexcept {
    if (out_sz == 0U) return;
    std::string s = raw;
    static const char* kSuffixes[] = {
        " (AUXILIAR)", " (Auxiliar)", " (auxiliar)",
        " (APROX.)", " (Aprox.)", " (aprox.)",
        " (AUTÓNOMO)", " (autónomo)",
        " (OCUP. AH)", " (ADM. BRITÁNICA)", " (OCUP. BRITÁNICA)"
    };
    for (const char* suf : kSuffixes) {
        const std::size_t pos = s.find(suf);
        if (pos != std::string::npos) {
            s.erase(pos);
        }
    }
    while (!s.empty() && s.back() == ' ') {
        s.pop_back();
    }
    std::snprintf(out, out_sz, "%s", s.c_str());
}

inline engine::graphics::Color scale_lod_alpha(
    engine::graphics::Color c,
    std::uint8_t alpha) noexcept {
    c.a = static_cast<std::uint8_t>((static_cast<int>(c.a) * static_cast<int>(alpha)) / 255);
    return c;
}

// ============================================================================
// Renderizado por lotes de la capa de unidades (ver MANUAL_04 §Rendimiento):
// las fichas de ejército se acumulan en UnitRenderBatch y se vuelcan en bloque
// antes de los efectos (3b). Si falta una textura se degrada a la primitiva
// inmediata equivalente, conservando píxeles idénticos.
// ============================================================================

/// (Re)construye el atlas único de sprites con los colores de las naciones del
/// mundo actual. Se llama al cargar/regenerar escenario junto a la limpieza de
/// la caché por texturas; si falla, el batch degrada a esa caché.
void rebuild_unit_sprite_atlas(IronFrontApp& app) noexcept {
    static std::vector<engine::graphics::Color> colors;
    colors.clear();
    colors.reserve(app.world.nations.size());
    for (const auto& n : app.world.nations) colors.push_back(n.color);
    if (!colors.empty()) {
        app.unit_sprite_atlas.build(app.renderer, colors.data(), colors.size());
    }
}

void batch_push_flag(IronFrontApp& app, std::uint8_t nation, int x, int y, bool dimmed) noexcept {
    SDL_Rect src{};
    if (app.micro_badge_atlas.mini_flag_src_rect(nation, src)) {
        const engine::graphics::Color tint = dimmed ? engine::graphics::Color{195, 195, 195, 255}
                                                    : engine::graphics::Color{255, 255, 255, 255};
        app.unit_batch.push_textured(engine::runtime::UnitRenderBatch::Group::Flag, src,
                                     static_cast<float>(x), static_cast<float>(y), 10.0f, 7.0f, tint);
    } else {
        app.micro_badge_atlas.draw_mini_flag(app.renderer, nation, x, y, dimmed);
    }
}

void batch_push_icon(IronFrontApp& app, engine::military::UnitType type, int x, int y,
                     engine::graphics::Color col, int scale) noexcept {
    SDL_Rect src{};
    if (app.micro_badge_atlas.unit_icon_src_rect(type, src)) {
        app.unit_batch.push_textured(engine::runtime::UnitRenderBatch::Group::Icon, src,
                                     static_cast<float>(x), static_cast<float>(y),
                                     static_cast<float>(8 * scale), static_cast<float>(8 * scale), col);
    } else {
        engine::military::draw_unit_icon(app.renderer, type, x, y, col, scale);
    }
}

void batch_push_text(IronFrontApp& app, int x, int y, const char* text,
                     engine::graphics::Color col, int scale = 1) noexcept {
    if (text == nullptr || scale <= 0) return;
    if (!app.micro_badge_atlas.ready()) {
        draw_bitmap_text(app.renderer, x, y, text, col, scale);
        return;
    }
    int cx = x;
    int cy = y;
    const char* ptr = text;
    while (*ptr != '\0') {
        const std::uint32_t cp = engine::platform::next_utf8_codepoint(ptr);
        if (cp == '\n') {
            cx = x;
            cy += (engine::platform::kBitmapFontHeight + 2) * scale;
            continue;
        }
        SDL_Rect src{};
        if (app.micro_badge_atlas.glyph_src_rect(cp, src)) {
            app.unit_batch.push_textured(engine::runtime::UnitRenderBatch::Group::Glyph, src,
                                         static_cast<float>(cx),
                                         static_cast<float>(cy - 3 * scale),
                                         static_cast<float>(5 * scale),
                                         static_cast<float>(10 * scale), col);
        }
        cx += (engine::platform::kBitmapFontWidth + 1) * scale;
    }
}

void batch_push_sprite(IronFrontApp& app, engine::military::UnitType type, std::uint8_t nation,
                       const engine::graphics::Color& nat_col, int x, int y, int w, int h) noexcept {
    if (app.unit_sprite_atlas.ready()) {
        app.unit_batch.push_sprite(app.unit_sprite_atlas, type, nation,
                                   static_cast<float>(x), static_cast<float>(y),
                                   static_cast<float>(w), static_cast<float>(h));
        return;
    }
    SDL_Texture* tex = app.unit_sprite_cache.get_or_create(app.renderer, type, nation, nat_col);
    if (tex != nullptr) {
        const SDL_Rect dst{x, y, w, h};
        SDL_RenderCopy(app.renderer, tex, nullptr, &dst);
    } else {
        const int sc = std::max(1, w / engine::military::kUnitSprite16Size);
        engine::military::draw_unit_sprite_16bit(app.renderer, type, x, y, nat_col, sc, false);
    }
}

/// Equivalente por lotes de draw_cached_army_counter (anillo + fondo + sprite).
void batch_draw_counter(IronFrontApp& app, engine::military::UnitType type, std::uint8_t nation,
                        const engine::graphics::Color& nat_col, int x, int y, int box_sz,
                        bool is_sel, bool is_forced) noexcept {
    using engine::graphics::Color;
    if (is_sel || is_forced) {
        const Color ring = is_sel ? Color{248, 224, 128, 255} : Color{246, 172, 64, 255};
        app.unit_batch.push_outline(static_cast<float>(x - 1), static_cast<float>(y - 1),
                                    static_cast<float>(box_sz + 2), static_cast<float>(box_sz + 2), ring);
    }
    const int bd_h = std::max(4, box_sz / 4);
    app.unit_batch.push_rect(static_cast<float>(x), static_cast<float>(y + box_sz - bd_h),
                             static_cast<float>(box_sz), static_cast<float>(bd_h),
                             Color{16, 20, 26, 120});
    batch_push_sprite(app, type, nation, nat_col, x, y, box_sz, box_sz);
}

/// Equivalente por lotes de draw_strategic_unit_badge (LOD3/LOD4).
void batch_strategic_badge(IronFrontApp& app, engine::military::UnitType type,
                           const engine::graphics::Color& nat_col, int x, int y, int box_sz,
                           bool is_sel, bool is_forced, bool is_cluster) noexcept {
    using engine::graphics::Color;
    if (box_sz < 12) return;
    if (is_sel || is_forced || is_cluster) {
        const Color bd = is_sel ? Color{248, 224, 128, 255}
                                : (is_forced ? Color{246, 172, 64, 255} : Color{20, 24, 30, 235});
        app.unit_batch.push_outline(static_cast<float>(x - 1), static_cast<float>(y - 1),
                                    static_cast<float>(box_sz + 2), static_cast<float>(box_sz + 2), bd);
    }
    Color fill = engine::military::shade_color(nat_col, 82, 6);
    fill.a = 235;
    app.unit_batch.push_rect(static_cast<float>(x), static_cast<float>(y),
                             static_cast<float>(box_sz), static_cast<float>(box_sz), fill);
    Color edge = engine::military::shade_color(nat_col, 132, 20);
    edge.a = 255;
    app.unit_batch.push_outline(static_cast<float>(x), static_cast<float>(y),
                                static_cast<float>(box_sz), static_cast<float>(box_sz), edge);
    const int icon_scale = (box_sz >= 18) ? 2 : 1;
    const int icon_px = 8 * icon_scale;
    const int ix = x + (box_sz - icon_px) / 2;
    const int iy = y + (box_sz - icon_px) / 2;
    batch_push_icon(app, type, ix + 1, iy + 1, Color{12, 16, 20, 220}, icon_scale);
    batch_push_icon(app, type, ix, iy, Color{244, 236, 214, 255}, icon_scale);
}

/// Pasada única de visibles por fotograma. La reserva de etiquetas necesita el
/// slot histórico (sin filtrar niebla) y el dibujo el suyo (filtrado): se
/// calculan ambos contadores en el mismo recorrido y se comparten los resultados.
void build_army_placements(IronFrontApp& app) noexcept {
    app.scratch_placements.clear();
    app.placements_frame = app.frame_index;
    if (engine::runtime::lod_for_zoom(app.camera.zoom()) == engine::runtime::LodLevel::Lod4_Continental) {
        return; // en continental se dibujan clústeres, no ejércitos individuales
    }
    const auto sim_now = app.sim.current_time();
    const engine::graphics::RectF vis_world = app.camera.visible_world_rect();
    const auto& ngraph = app.mil.naval_graph();
    static std::vector<int> reserve_prov;
    static std::vector<int> reserve_naval;
    static std::vector<int> draw_prov;
    static std::vector<int> draw_naval;
    reserve_prov.assign(app.world.provinces.size(), 0);
    reserve_naval.assign(ngraph.nodes().size(), 0);
    draw_prov.assign(app.world.provinces.size(), 0);
    draw_naval.assign(ngraph.nodes().size(), 0);
    app.scratch_placements.reserve(1024);
    for (const auto& a : app.mil.armies()) {
        if (!a.is_alive()) continue;
        const bool is_moving = (a.state == engine::military::OperationalState::InTransit ||
                                a.state == engine::military::OperationalState::Retreating) &&
                               (a.move_eta_time > a.move_start_time);
        float wx = 0.0f, wy = 0.0f;
        app.mil.army_world_position(a, sim_now, wx, wy);
        // Slot de reserva de etiquetas (histórico: sin filtro de niebla).
        int rslot = 0;
        if (a.domain == engine::military::UnitDomain::Naval) {
            if (!is_moving && !a.has_naval_hold_pos && a.naval_node_id < reserve_naval.size()) {
                rslot = reserve_naval[a.naval_node_id]++;
            }
        } else if (a.location_province < reserve_prov.size() && !is_moving && !a.has_road_hold_pos) {
            rslot = reserve_prov[a.location_province]++;
        }
        if (!engine::runtime::world_bbox_visible(wx - 28.0f, wy - 28.0f, wx + 28.0f, wy + 28.0f, vis_world, 14.0f)) {
            continue;
        }
        int sx = 0, sy = 0;
        app.camera.world_to_screen(wx, wy, sx, sy);
        const bool is_nav = (a.domain == engine::military::UnitDomain::Naval);
        const bool road_pin = (!is_nav && (a.has_road_hold_pos || is_moving));
        const int rpx = sx - 12 + (rslot % 3) * 26 - (rslot > 0 ? 12 : 0);
        const int rpy = sy - (road_pin ? 27 : (is_nav ? 12 : 18)) - (rslot / 3) * 26;

        // Slot de dibujo (histórico: solo ejércitos visibles para el jugador).
        bool identified = true;
        const bool visible = is_army_visible_to_player(app, a, &identified);
        int dslot = 0;
        bool draw_valid = visible;
        if (visible) {
            if (a.domain == engine::military::UnitDomain::Naval) {
                if (!is_moving && !a.has_naval_hold_pos && a.naval_node_id < draw_naval.size()) {
                    dslot = draw_naval[a.naval_node_id]++;
                }
            } else if (a.location_province >= app.world.provinces.size()) {
                draw_valid = false;
            } else if (!is_moving && !a.has_road_hold_pos) {
                dslot = draw_prov[a.location_province]++;
            }
        }
        const int px = sx - 12 + (dslot % 3) * 26 - (dslot > 0 ? 12 : 0);
        const int py = sy - (road_pin ? 27 : (is_nav ? 12 : 18)) - (dslot / 3) * 26;

        IronFrontApp::ArmyPlacement pl{};
        pl.army = &a;
        pl.wx = wx;
        pl.wy = wy;
        pl.sx = sx;
        pl.sy = sy;
        pl.px = px;
        pl.py = py;
        pl.rpx = rpx;
        pl.rpy = rpy;
        pl.identified = identified;
        pl.moving = is_moving;
        pl.road_pin = road_pin;
        pl.draw_valid = draw_valid;
        app.scratch_placements.push_back(pl);
    }
}

/// Gate de frame sucio: con la simulación pausada, sin entrada nueva, sin mover
/// cámara/ratón y sin animaciones activas, el último frame ya presentado sigue
/// siendo correcto y se evita el redibujo completo a 60 fps (el coste que más
/// dolía en campañas largas con miles de unidades).
bool frame_is_clean(IronFrontApp& app) noexcept {
    if (app.capture_stage == 2) return false;
    if (app.frame_index == 0) return false;
    if (!app.sim.is_paused()) return false;
    if (app.input_event_stamp != app.last_render_input_stamp) return false;
    if (app.camera.x() != app.last_render_cam_x || app.camera.y() != app.last_render_cam_y ||
        app.camera.zoom() != app.last_render_cam_zoom) return false;
    if (app.mouse_lx != app.last_render_mouse_x || app.mouse_ly != app.last_render_mouse_y) return false;
    if (app.window_w != app.last_render_window_w || app.window_h != app.last_render_window_h) return false;
    if (app.sim.current_time() != app.last_render_sim_time) return false;
    if (!app.feedback.active_toasts().empty() || !app.feedback.province_pulses().empty()) return false;
    if (!app.bombard_fx.empty() || app.box_selecting || app.dragging) return false;
    if (app.pan_left || app.pan_right || app.pan_up || app.pan_down) return false;
    if (app.save_status_timer > 0.0 || app.prov_ui.feedback_timer > 0.0 ||
        app.market_ui.feedback_timer > 0.0) return false;
    return true;
}

void remember_render_state(IronFrontApp& app) noexcept {
    app.last_render_cam_x = app.camera.x();
    app.last_render_cam_y = app.camera.y();
    app.last_render_cam_zoom = app.camera.zoom();
    app.last_render_mouse_x = app.mouse_lx;
    app.last_render_mouse_y = app.mouse_ly;
    app.last_render_window_w = app.window_w;
    app.last_render_window_h = app.window_h;
    app.last_render_input_stamp = app.input_event_stamp;
    app.last_render_sim_time = app.sim.current_time();
}

void render_real_map_overlays(IronFrontApp& app, int ox, int oy) noexcept {
    using engine::graphics::Color;
    constexpr Color kInkShadow{10, 14, 16, 225};
    constexpr Color kTextCream{238, 228, 206, 255};
    constexpr Color kCapGold{244, 210, 96, 255};

    const auto* period = active_real_period(app);
    if (period == nullptr) return;
    const int zoom = app.camera.zoom();
    const float smooth_zoom = app.lod_zoom_smooth;
    const engine::runtime::LodLevel cur_lod = engine::runtime::lod_for_zoom(zoom);
    const engine::graphics::RectF vis_world = app.camera.visible_world_rect();

    // En LOD4 (Continental): SOLO fronteras nacionales y nombres de países interiorizados al estilo HOI4.
    if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
        ensure_hoi4_labels_ready(app);
        for (const auto& lay : app.hoi4_labels) {
            if (!lay.valid || lay.nation_id >= app.world.nations.size()) continue;
            const auto& nation = app.world.nations[lay.nation_id];
            if (nation.provinces.empty()) continue;
            const bool is_sel = (nation.id == app.selected_nation);
            engine::runtime::render_hoi4_country_label(
                app.renderer,
                app.font_atlas,
                lay,
                app.camera,
                ox,
                oy + kTopBarHeight,
                nation.color,
                is_sel,
                255U);
        }
        return;
    }

    // Guardia estricta de colisiones (incluye diacríticos españoles y halo de 1 px: y-3 .. y+9 => h=13).
    static std::vector<SDL_Rect> placed_labels;
    placed_labels.clear();
    if (placed_labels.capacity() < 160U) placed_labels.reserve(160U);
    auto can_place = [&](int x, int y, int w, int pad_x, int pad_y) noexcept -> bool {
        const int bx = x - 1;
        const int by = y - 3;
        const int bw = w + 2;
        const int bh = 13;
        if (bx < ox + 4 || (bx + bw) > (ox + kLogicalWidth - 4) ||
            by < oy + kTopBarHeight + 4 || (by + bh) > (oy + kLogicalHeight - kBottomBarHeight - 4)) {
            return false;
        }
        const SDL_Rect cand{bx - pad_x, by - pad_y, bw + pad_x * 2, bh + pad_y * 2};
        for (const auto& ex : placed_labels) {
            if (SDL_HasIntersection(&cand, &ex)) return false;
        }
        return true;
    };
    auto place_label = [&](int x, int y, int w, const char* txt, Color fg, std::uint8_t alpha = 255U) noexcept {
        placed_labels.push_back(SDL_Rect{x - 1, y - 3, w + 2, 13});
        draw_halo_text(app.renderer, x, y, txt,
                       scale_lod_alpha(fg, alpha),
                       scale_lod_alpha(kInkShadow, alpha),
                       6);
    };

    // 1. PRIORIDAD MÁXIMA: Reservar fichas de ejércitos, globos y escudos de generales ANTES que recursos/etiquetas
    if (app.filter_armies) {
        if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
            for (const auto& cl : app.lod4_clusters) {
                placed_labels.push_back(SDL_Rect{ox + cl.center_x - 12, oy + cl.center_y - 12, 38, 24});
            }
        } else {
            // Pasada única compartida con el dibujo de ejércitos (build_army_placements):
            // aquí solo se reservan los rectángulos con el slot histórico de reserva.
            build_army_placements(app);
            const int res_w = (cur_lod == engine::runtime::LodLevel::Lod0_VeryClose) ? 62 : 48;
            for (const auto& pl : app.scratch_placements) {
                placed_labels.push_back(SDL_Rect{ox + pl.rpx - 6,
                                                 oy + kTopBarHeight + pl.rpy - 24, res_w + 8, 52});
            }
        }
    }

    // 2. Prioridad 1: Capitales históricas (puntos visibles y reservados con frustum culling)
    if (app.real_layers.show_cities) {
        for (const auto& cm : app.real_ctx.cities) {
            if (cm.city_idx >= period->cities.size()) continue;
            const auto& city = period->cities[cm.city_idx];
            if (!city.is_national_capital) continue;
            if (!engine::runtime::world_bbox_visible(
                    static_cast<float>(cm.mx) - 4.0f, static_cast<float>(cm.my) - 4.0f,
                    static_cast<float>(cm.mx) + 4.0f, static_cast<float>(cm.my) + 4.0f, vis_world, 8.0f)) {
                continue;
            }
            int sx = 0, sy = 0;
            app.camera.world_to_screen(static_cast<float>(cm.mx), static_cast<float>(cm.my), sx, sy);
            const int px = ox + sx;
            const int py = oy + kTopBarHeight + sy;
            if (px < ox - 10 || px > ox + kLogicalWidth + 10 ||
                py < oy + kTopBarHeight || py > oy + kLogicalHeight - kBottomBarHeight) {
                continue;
            }
            const SDL_Rect r0{px - 2, py - 2, 5, 5};
            const SDL_Rect r1{px - 1, py - 1, 3, 3};
            set_color(app.renderer, kInkShadow);
            SDL_RenderFillRect(app.renderer, &r0);
            set_color(app.renderer, kCapGold);
            SDL_RenderFillRect(app.renderer, &r1);
            placed_labels.push_back(SDL_Rect{px - 4, py - 4, 9, 9});
        }
    }

    // 2b. Iconos reales de recursos provinciales (filtrados a baja escala y sin pisar tropas ni escudos)
    if (app.real_layers.show_resources) {
        const int icon_sz = (zoom >= 5) ? 10 : 9;
        for (const auto& prov : app.world.provinces) {
            const auto* pe = app.econ.province_economy(prov.id);
            if (pe == nullptr) continue;
            const bool is_sel_p = (prov.id == app.render_opts.selected_province);
            if (zoom <= 2 && !pe->has_secondary_resource && prov.area_pixels < 1400U && !is_sel_p) {
                continue;
            }
            if (!engine::runtime::world_bbox_visible(
                    prov.center_x - 14.0f, prov.center_y - 14.0f,
                    prov.center_x + 14.0f, prov.center_y + 14.0f, vis_world, 8.0f)) {
                continue;
            }
            int sx = 0, sy = 0;
            app.camera.world_to_screen(prov.center_x, prov.center_y, sx, sy);
            const int px = ox + sx;
            const int py = oy + kTopBarHeight + sy + 12;
            if (px < ox - 16 || px > ox + kLogicalWidth + 16 ||
                py < oy + kTopBarHeight || py > oy + kLogicalHeight - kBottomBarHeight) {
                continue;
            }
            const auto r1 = engine::runtime::effective_map_resource(pe->primary_resource, pe->primary_subtype);
            const int fw = pe->has_secondary_resource ? (icon_sz * 2 + 3) : (icon_sz + 2);
            const int fh = icon_sz + 2;
            const int fx = px - fw / 2;
            const int fy = py - fh / 2;
            const SDL_Rect res_guard{fx - 1, fy - 1, fw + 2, fh + 2};
            if (!is_sel_p) {
                bool blocked = false;
                for (const auto& ex : placed_labels) {
                    if (SDL_HasIntersection(&res_guard, &ex)) {
                        blocked = true;
                        break;
                    }
                }
                if (blocked) continue;
            }
            const SDL_Rect frame{fx, fy, fw, fh};
            set_color(app.renderer, Color{14, 20, 24, static_cast<std::uint8_t>(pe->has_secondary_resource ? 232 : 224)});
            SDL_RenderFillRect(app.renderer, &frame);
            set_color(app.renderer, pe->has_secondary_resource ? kCapGold : Color{78, 92, 96, 235});
            SDL_RenderDrawRect(app.renderer, &frame);
            app.res_icon_cache.draw_icon(app.renderer, r1, fx + 1, fy + 1, icon_sz);
            if (pe->has_secondary_resource) {
                const auto r2 = engine::runtime::effective_map_resource(pe->secondary_resource, pe->secondary_subtype);
                app.res_icon_cache.draw_icon(app.renderer, r2, fx + 2 + icon_sz, fy + 1, icon_sz);
            }
            placed_labels.push_back(res_guard);
        }
    }

    // 3. Prioridad 2: Etiquetas de Estados / Imperios (misma tipografía serif HOI4 en LOD3 con atenuación suave)
    const std::uint8_t nat_alpha = engine::runtime::country_label_alpha(smooth_zoom);
    if (app.show_labels && nat_alpha >= 48U) {
        ensure_hoi4_labels_ready(app);
        const std::uint8_t lod3_alpha =
            static_cast<std::uint8_t>((static_cast<int>(nat_alpha) * 118) / 255);
        for (const auto& lay : app.hoi4_labels) {
            if (!lay.valid || lay.nation_id >= app.world.nations.size()) continue;
            const auto& nation = app.world.nations[lay.nation_id];
            if (nation.provinces.empty()) continue;
            engine::runtime::render_hoi4_country_label(
                app.renderer,
                app.font_atlas,
                lay,
                app.camera,
                ox,
                oy + kTopBarHeight,
                nation.color,
                nation.id == app.selected_nation,
                lod3_alpha);
        }
    }

    // 4. Prioridad 3: Etiquetas de capitales (mayores en todo LOD; restantes aparecen progresivamente)
    const std::uint8_t prov_alpha = engine::runtime::province_label_alpha(smooth_zoom);
    if (app.real_layers.show_cities && app.show_labels) {
        for (const auto& cm : app.real_ctx.cities) {
            if (cm.city_idx >= period->cities.size()) continue;
            const auto& city = period->cities[cm.city_idx];
            if (!city.is_national_capital) continue;
            const bool is_major = (city.name == "Berlín" || city.name == "Viena" ||
                                   city.name == "París" || city.name == "Londres" || city.name == "Roma" ||
                                   city.name == "Madrid" || city.name == "Constantinopla" ||
                                   city.name == "San Petersburgo" || city.name == "El Cairo");
            const std::uint8_t cap_alpha = is_major ? 255U : prov_alpha;
            if (cap_alpha < 20U) continue;
            if (!engine::runtime::world_bbox_visible(
                    static_cast<float>(cm.mx) - 20.0f, static_cast<float>(cm.my) - 12.0f,
                    static_cast<float>(cm.mx) + 20.0f, static_cast<float>(cm.my) + 12.0f, vis_world, 10.0f)) {
                continue;
            }
            int sx = 0, sy = 0;
            app.camera.world_to_screen(static_cast<float>(cm.mx), static_cast<float>(cm.my), sx, sy);
            const int px = ox + sx;
            const int py = oy + kTopBarHeight + sy;
            const int tw = std::max(0, engine::platform::utf8_glyph_count(city.name.c_str()) * 6);
            if (can_place(px + 6, py - 4, tw, 8, 5)) {
                place_label(px + 6, py - 4, tw, city.name.c_str(), kCapGold, cap_alpha);
            } else if (can_place(px - tw / 2, py - 15, tw, 8, 5)) {
                place_label(px - tw / 2, py - 15, tw, city.name.c_str(), kCapGold, cap_alpha);
            }
        }
    }

    // 5. Prioridad 4: Etiquetas provinciales limpias con aparición progresiva (LOD 3..0)
    if (app.show_labels && period->is_multi_country &&
        app.real_detail == engine::geo::AdminDetailLevel::Admin1 && prov_alpha >= 20U) {
        static std::vector<std::size_t> pord;
        pord.clear();
        if (pord.capacity() < app.world.provinces.size()) pord.reserve(app.world.provinces.size());
        for (std::size_t i = 0; i < app.world.provinces.size(); ++i) {
            pord.push_back(i);
        }
        std::sort(pord.begin(), pord.end(), [&](std::size_t a, std::size_t b) {
            const bool sa = (app.world.provinces[a].id == app.render_opts.selected_province);
            const bool sb = (app.world.provinces[b].id == app.render_opts.selected_province);
            if (sa != sb) return sa;
            return app.world.provinces[a].area_pixels > app.world.provinces[b].area_pixels;
        });
        const std::uint32_t min_area = (zoom <= 2) ? 2800U : ((zoom == 3) ? 1000U : 350U);
        char clean_prov[96];
        for (std::size_t i : pord) {
            const auto& prov = app.world.provinces[i];
            const bool is_sel = (prov.id == app.render_opts.selected_province);
            if (prov.area_pixels < min_area && !is_sel) continue;
            if (!engine::runtime::world_bbox_visible(
                    static_cast<float>(prov.min_x), static_cast<float>(prov.min_y),
                    static_cast<float>(prov.max_x), static_cast<float>(prov.max_y), vis_world, 14.0f)) {
                continue;
            }
            clean_map_label(prov.name, clean_prov, sizeof(clean_prov));
            const int tw = std::max(0, engine::platform::utf8_glyph_count(clean_prov) * 6);
            const int prov_screen_w = std::max(1, (prov.max_x - prov.min_x) * zoom);
            if (!is_sel && tw > prov_screen_w + 28) continue;
            int lx = 0, ly = 0;
            app.camera.world_to_screen(prov.center_x, prov.center_y, lx, ly);
            const int tx = ox + lx - tw / 2;
            const int ty = oy + kTopBarHeight + ly - 5;
            if (can_place(tx, ty, tw, 9, 6)) {
                place_label(tx, ty, tw, clean_prov, is_sel ? kCapGold : kTextCream, prov_alpha);
            } else if (can_place(tx, ty - 17, tw, 8, 5)) {
                place_label(tx, ty - 17, tw, clean_prov, is_sel ? kCapGold : kTextCream, prov_alpha);
            } else if (can_place(tx, ty + 18, tw, 8, 5)) {
                place_label(tx, ty + 18, tw, clean_prov, is_sel ? kCapGold : kTextCream, prov_alpha);
            }
        }
    }

    // 6. Prioridad 5: Ciudades secundarias (LOD 2..0 con transición suave)
    const std::uint8_t sec_alpha = engine::runtime::secondary_city_alpha(smooth_zoom);
    if (app.real_layers.show_cities && sec_alpha >= 20U) {
        for (const auto& cm : app.real_ctx.cities) {
            if (cm.city_idx >= period->cities.size()) continue;
            const auto& city = period->cities[cm.city_idx];
            if (city.is_national_capital) continue;
            if (!engine::runtime::world_bbox_visible(
                    static_cast<float>(cm.mx) - 16.0f, static_cast<float>(cm.my) - 10.0f,
                    static_cast<float>(cm.mx) + 16.0f, static_cast<float>(cm.my) + 10.0f, vis_world, 8.0f)) {
                continue;
            }
            int sx = 0, sy = 0;
            app.camera.world_to_screen(static_cast<float>(cm.mx), static_cast<float>(cm.my), sx, sy);
            const int px = ox + sx;
            const int py = oy + kTopBarHeight + sy;
            if (px < ox - 10 || px > ox + kLogicalWidth + 10 ||
                py < oy + kTopBarHeight || py > oy + kLogicalHeight - kBottomBarHeight) {
                continue;
            }
            const SDL_Rect r0{px - 1, py - 1, 3, 3};
            set_color(app.renderer, scale_lod_alpha(kInkShadow, sec_alpha));
            SDL_RenderFillRect(app.renderer, &r0);
            set_color(app.renderer, scale_lod_alpha(kTextCream, sec_alpha));
            SDL_RenderDrawPoint(app.renderer, px, py);
            if (app.show_labels) {
                const int tw = std::max(0, engine::platform::utf8_glyph_count(city.name.c_str()) * 6);
                if (can_place(px + 5, py - 4, tw, 7, 5)) {
                    place_label(px + 5, py - 4, tw, city.name.c_str(), kTextCream, sec_alpha);
                }
            }
        }
    }

    // 7. Sprites pixel art de edificios: solo provincia seleccionada/hover por debajo de zoom 7, o todas en zoom táctico >= 7
    const std::uint8_t bld_alpha = engine::runtime::building_detail_alpha(smooth_zoom);
    if (app.filter_buildings && zoom >= 2) {
        struct BldSpriteItem {
            engine::province::BuildingType type;
            std::uint8_t lvl;
            bool under_construction;
        };
        for (const auto& prov : app.world.provinces) {
            const bool focus_prov = (prov.id == app.render_opts.selected_province ||
                                     prov.id == app.render_opts.hovered_province);
            if (zoom < 7 && !focus_prov) continue;
            if (zoom >= 7 && bld_alpha < 24U && !focus_prov) continue;
            if (!fog_prov_is_visible(app, prov.id, 1U)) continue;
            if (!engine::runtime::world_bbox_visible(
                    static_cast<float>(prov.min_x), static_cast<float>(prov.min_y),
                    static_cast<float>(prov.max_x), static_cast<float>(prov.max_y), vis_world, 12.0f)) {
                continue;
            }
            std::array<BldSpriteItem, 7> sprites{};
            std::size_t n_b = 0U;
            auto push_b = [&](engine::province::BuildingType type, std::uint8_t lvl, bool constructing) {
                if (n_b < sprites.size()) {
                    sprites[n_b++] = BldSpriteItem{type, lvl, constructing};
                }
            };
            const auto* inf = app.mil.province_infrastructure(prov.id);
            const std::uint8_t l_fort = app.pm.building_level(prov.id, engine::province::BuildingType::Fortress);
            const std::uint8_t l_fac  = app.pm.building_level(prov.id, engine::province::BuildingType::Factory);
            const std::uint8_t l_bar  = app.pm.building_level(prov.id, engine::province::BuildingType::Barracks);
            const std::uint8_t l_rec  = app.pm.building_level(prov.id, engine::province::BuildingType::RecruitingOffice);
            const std::uint8_t l_air  = app.pm.building_level(prov.id, engine::province::BuildingType::Aerodrome);
            const std::uint8_t l_har  = std::max<std::uint8_t>(
                app.pm.building_level(prov.id, engine::province::BuildingType::Harbor),
                (inf != nullptr && inf->has_harbor) ? 1U : 0U);
            const std::uint8_t l_rail = std::max<std::uint8_t>(
                app.pm.building_level(prov.id, engine::province::BuildingType::Railroad),
                (inf != nullptr && inf->has_railroad) ? 1U : 0U);

            if (l_fort > 0U) push_b(engine::province::BuildingType::Fortress, l_fort, false);
            if (l_fac > 0U)  push_b(engine::province::BuildingType::Factory, l_fac, false);
            if (l_bar > 0U)  push_b(engine::province::BuildingType::Barracks, l_bar, false);
            if (l_rec > 0U)  push_b(engine::province::BuildingType::RecruitingOffice, l_rec, false);
            if (l_rail > 0U) push_b(engine::province::BuildingType::Railroad, l_rail, false);
            else if (inf != nullptr && inf->railroad_building) push_b(engine::province::BuildingType::Railroad, 1U, true);
            if (l_har > 0U)  push_b(engine::province::BuildingType::Harbor, l_har, false);
            else if (inf != nullptr && inf->harbor_building) push_b(engine::province::BuildingType::Harbor, 1U, true);
            if (l_air > 0U)  push_b(engine::province::BuildingType::Aerodrome, l_air, false);

            if (n_b == 0U) continue;
            int sx = 0, sy = 0;
            app.camera.world_to_screen(prov.center_x, prov.center_y, sx, sy);
            const int spr_sz = (zoom >= 7) ? 18 : 14;
            const int step = spr_sz + 2;
            const int total_w = static_cast<int>(n_b) * step - 2;
            const int bx0 = ox + sx - total_w / 2;
            const int by0 = oy + kTopBarHeight + sy + 22;
            if (bx0 + total_w < ox + 2 || bx0 > ox + kLogicalWidth - 2 ||
                by0 + spr_sz < oy + kTopBarHeight + 2 || by0 > oy + kLogicalHeight - kBottomBarHeight - 2) {
                continue;
            }
            const std::uint8_t eff_alpha = focus_prov ? static_cast<std::uint8_t>(std::max<int>(bld_alpha, 210)) : bld_alpha;
            for (std::size_t bi = 0U; bi < n_b; ++bi) {
                const int rx = bx0 + static_cast<int>(bi) * step;
                app.building_sprite_cache.draw_building(
                    app.renderer,
                    sprites[bi].type,
                    sprites[bi].lvl,
                    sprites[bi].under_construction,
                    rx,
                    by0,
                    spr_sz,
                    eff_alpha);
            }
        }
    }
}

void render_scenario_modal(const IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.show_scenario_panel) return;
    using engine::graphics::Color;
    constexpr Color kModalBg{18, 22, 24, 255};
    constexpr Color kPanelBorder{98, 108, 96, 255};
    constexpr Color kBtnIdle{32, 38, 42, 255};
    constexpr Color kBtnActive{74, 92, 68, 255};
    constexpr Color kTextCream{224, 214, 190, 255};
    constexpr Color kTextMuted{152, 162, 154, 255};
    constexpr Color kTextBrass{218, 184, 98, 255};
    constexpr Color kTextWarn{228, 114, 94, 255};
    constexpr Color kTextGood{136, 198, 132, 255};

    const SDL_Rect box{ox + kScenX, oy + kScenY, kScenW, kScenH};
    set_color(app.renderer, kModalBg);
    SDL_RenderFillRect(app.renderer, &box);
    set_color(app.renderer, kTextBrass);
    SDL_RenderDrawRect(app.renderer, &box);
    SDL_RenderDrawLine(app.renderer, ox + kScenX, oy + kScenY + 18, ox + kScenX + kScenW, oy + kScenY + 18);

    draw_bitmap_text(app.renderer, ox + kScenX + 8, oy + kScenY + 6,
                     kEnableLegacyModesAndScenarios
                         ? "SELECTOR DE MODO Y ESCENARIO (100% SIN CONEXIÓN)"
                         : "ESCENARIO HISTÓRICO DE 1914 (INICIO: 1 DE ENERO DE 1908)",
                     kTextBrass, 1);

    auto draw_mbtn = [&](const HudButton& b, bool active, Color txt, bool disabled = false) {
        const HudButton s{b.x + ox, b.y + oy, b.w, b.h, b.label};
        draw_button(app.renderer, s, active, kBtnIdle, kBtnActive, kPanelBorder, txt, disabled);
    };

    draw_mbtn(kScenBtnClose, false, kTextCream);
    if (kEnableLegacyModesAndScenarios) {
        draw_mbtn(kScenBtnModeProc, app.draft_mode == engine::geo::WorldGenerationMode::Procedural, kTextCream);
        draw_mbtn(kScenBtnModeReal, app.draft_mode == engine::geo::WorldGenerationMode::RealWorld, kTextBrass);
    }

    if (app.draft_mode == engine::geo::WorldGenerationMode::RealWorld) {
        if (kEnableLegacyModesAndScenarios) {
            draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 53, "BUSCAR PAÍS:", kTextCream, 1);
            const SDL_Rect sb{ox + kScenBtnSearchBox.x, oy + kScenBtnSearchBox.y, kScenBtnSearchBox.w, kScenBtnSearchBox.h};
            set_color(app.renderer, app.country_search_focused ? Color{44, 52, 56, 255} : Color{26, 32, 34, 255});
            SDL_RenderFillRect(app.renderer, &sb);
            set_color(app.renderer, app.country_search_focused ? kTextBrass : kPanelBorder);
            SDL_RenderDrawRect(app.renderer, &sb);
            const char* search_disp = app.country_search.empty()
                ? (app.country_search_focused ? "_" : "ALEMANIA (ESCRIBE...)")
                : app.country_search.c_str();
            draw_bitmap_text(app.renderer, sb.x + 5, sb.y + 4, search_disp,
                             app.country_search.empty() ? kTextMuted : kTextCream, 1, sb.w - 8);
            draw_mbtn(kScenBtnSearchClr, false, kTextMuted);
        }

        const SDL_Rect cr{ox + kScenBtnCountryDE.x, oy + kScenBtnCountryDE.y, kScenBtnCountryDE.w, kScenBtnCountryDE.h};
        if (app.real_pack_loaded) {
            set_color(app.renderer, kBtnActive);
            SDL_RenderFillRect(app.renderer, &cr);
            set_color(app.renderer, kTextBrass);
            SDL_RenderDrawRect(app.renderer, &cr);
            draw_bitmap_text(app.renderer, cr.x + 6, cr.y + 4,
                             "EUROPA, NORTE DE ÁFRICA, ANATOLIA Y LEVANTE (1908-01-01)", kTextCream, 1, cr.w - 12);
            std::size_t l1_n = 0, l2_n = 0, hist_n = 0, aux_n = 0;
            if (const auto* per = app.real_pack.find_period(1914)) {
                for (const auto& reg : per->regions) {
                    if (reg.detail_level == engine::geo::AdminDetailLevel::Country) ++l1_n;
                    else if (reg.detail_level == engine::geo::AdminDetailLevel::Admin1) {
                        ++l2_n;
                        if (reg.is_auxiliary) ++aux_n;
                        else ++hist_n;
                    }
                }
            }
            char summary_line[128];
            std::snprintf(summary_line, sizeof(summary_line),
                          "NIVEL 1: %zu ENTIDADES | NIVEL 2: %zu DIVISIONES (%zu HIST., %zu AUX.)",
                          l1_n, l2_n, hist_n, aux_n);
            draw_bitmap_text(app.renderer, cr.x + 6, cr.y + 13,
                             summary_line, kTextBrass, 1, cr.w - 12);
        } else {
            set_color(app.renderer, Color{34, 24, 24, 255});
            SDL_RenderFillRect(app.renderer, &cr);
            set_color(app.renderer, kTextWarn);
            SDL_RenderDrawRect(app.renderer, &cr);
            draw_bitmap_text(app.renderer, cr.x + 6, cr.y + 7,
                             "PAQUETE GEOGRÁFICO NO DISPONIBLE.", kTextWarn, 1, cr.w - 12);
        }

        draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 100, "ESCENARIO ACTIVO (FECHA INICIAL: 1 ENE 1908):", kTextBrass, 1);
        if (kEnableLegacyModesAndScenarios) {
            draw_mbtn(kScenBtnYear2026, app.draft_year == 2026, kTextCream);
            draw_mbtn(kScenBtnYear1989, app.draft_year == 1989, kTextCream);
            draw_mbtn(kScenBtnYear1936, app.draft_year == 1936, kTextCream);
        }
        const HudButton b1914{kScenX + 10, kScenBtnYear1914.y, 176, kScenBtnYear1914.h, "1914 (INICIO: 1908)"};
        draw_mbtn(kEnableLegacyModesAndScenarios ? kScenBtnYear1914 : b1914, app.draft_year == 1914, kTextCream);

        const auto* dp = draft_real_period(app);
        if (dp != nullptr) {
            char val_line[128];
            std::snprintf(val_line, sizeof(val_line), "INICIO SIM.: %04d-%02u-%02u | %s",
                          dp->effective_start_year(), static_cast<unsigned>(dp->start_month),
                          static_cast<unsigned>(dp->start_day), dp->title_es.c_str());
            draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 134, val_line, kTextGood, 1, kScenW - 20);
            draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 144, dp->historical_note_es.c_str(), kTextMuted, 1, kScenW - 20);

            draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 157, "NIVEL GEOGRÁFICO:", kTextBrass, 1);
            const HudButton b_lvl0{kScenBtnLvl0.x, kScenBtnLvl0.y, kScenBtnLvl0.w, kScenBtnLvl0.h, "PAÍSES (N1)"};
            const HudButton b_lvl1{kScenBtnLvl1.x, kScenBtnLvl1.y, kScenBtnLvl1.w, kScenBtnLvl1.h, "PROVINCIAS (N2)"};
            draw_mbtn(b_lvl0, app.draft_detail == engine::geo::AdminDetailLevel::Country, kTextCream,
                      !dp->supports_level(engine::geo::AdminDetailLevel::Country));
            draw_mbtn(b_lvl1, app.draft_detail == engine::geo::AdminDetailLevel::Admin1, kTextCream,
                      !dp->supports_level(engine::geo::AdminDetailLevel::Admin1));
            if (kEnableLegacyModesAndScenarios) {
                draw_mbtn(kScenBtnLvl2, app.draft_detail == engine::geo::AdminDetailLevel::Admin2, kTextCream,
                          !dp->supports_level(engine::geo::AdminDetailLevel::Admin2));
                draw_mbtn(kScenBtnLvl3, app.draft_detail == engine::geo::AdminDetailLevel::SubdividedApprox, kTextBrass,
                          !dp->supports_level(engine::geo::AdminDetailLevel::SubdividedApprox));
            }

            draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 190,
                             "CALIDAD DE CADA FRONTERA VISIBLE EN PANEL 'INF' (F5 GUARDAR / F9 CARGAR).",
                             kTextMuted, 1, kScenW - 20);
        }

        const HudButton gbtn{
            kScenBtnGeomToggle.x, kScenBtnGeomToggle.y, kScenBtnGeomToggle.w, kScenBtnGeomToggle.h,
            app.draft_use_orig_geom ? "GEOM: ORIGINAL (PRECISA)" : "GEOM: SIMPLIFICADA (RÁPIDA)"
        };
        draw_mbtn(gbtn, app.draft_use_orig_geom, kTextCream);
        draw_mbtn(kScenBtnOpenSrc, false, kTextBrass);
        draw_mbtn(kScenBtnApply, true, kTextCream, !app.real_pack_loaded);
    } else if (kEnableLegacyModesAndScenarios) {
        draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 54,
                         "GENERADOR PROCEDURAL INDEPENDIENTE (CONTINENTES Y NACIONES FICTICIAS)", kTextBrass, 1);
        char sbuf[64];
        std::snprintf(sbuf, sizeof(sbuf), "SEMILLA ACTUAL: %llu (40 PROVINCIAS, 6 NACIONES)",
                      static_cast<unsigned long long>(app.current_seed));
        draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 68, sbuf, kTextCream, 1);
        draw_mbtn(kScenBtnSeedPrev, false, kTextCream);
        draw_mbtn(kScenBtnSeedNext, false, kTextCream);
        draw_mbtn(kScenBtnSeedRand, false, kTextBrass);
        draw_bitmap_text(app.renderer, ox + kScenX + 10, oy + kScenY + 114,
                         "EL MODO PROCEDURAL SE MANTIENE AISLADO DE LOS DATOS REALES.", kTextMuted, 1);
        draw_mbtn(kScenBtnApply, true, kTextCream);
    }
}

void render_info_panel(const IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.show_info_panel) return;
    using engine::graphics::Color;
    constexpr Color kBarBg{20, 24, 26, 255};
    constexpr Color kBarBorder{64, 72, 68, 255};
    constexpr Color kBtnIdle{32, 38, 42, 255};
    constexpr Color kBtnActive{74, 92, 68, 255};
    constexpr Color kTextCream{222, 212, 188, 255};
    constexpr Color kTextMuted{152, 162, 154, 255};
    constexpr Color kTextBrass{214, 180, 96, 255};
    constexpr Color kTextWarn{228, 108, 92, 255};
    constexpr Color kTextGood{136, 198, 132, 255};

    const SDL_Rect panel{ox + kInfoPanelX, oy + kInfoPanelY, kInfoPanelW, kInfoPanelH};
    set_color(app.renderer, kBarBg);
    SDL_RenderFillRect(app.renderer, &panel);
    set_color(app.renderer, kBarBorder);
    SDL_RenderDrawRect(app.renderer, &panel);
    SDL_RenderDrawLine(app.renderer, ox + kInfoPanelX, oy + kInfoPanelY + 15, ox + kInfoPanelX + kInfoPanelW, oy + kInfoPanelY + 15);

    draw_bitmap_text(app.renderer, ox + kInfoPanelX + 6, oy + kInfoPanelY + 5,
                     "INSPECTOR Y FUENTES REALES", kTextBrass, 1);

    auto draw_ibtn = [&](const HudButton& b, bool active, Color tc) {
        const HudButton s{b.x + ox, b.y + oy, b.w, b.h, b.label};
        draw_button(app.renderer, s, active, kBtnIdle, kBtnActive, kBarBorder, tc);
    };
    draw_ibtn(kInfoBtnTabReg, app.info_tab == InfoTab::Region, kTextCream);
    draw_ibtn(kInfoBtnTabRes, app.info_tab == InfoTab::Resources, kTextCream);
    draw_ibtn(kInfoBtnTabSrc, app.info_tab == InfoTab::Sources, kTextBrass);
    draw_ibtn(kInfoBtnPrevPg, false, kTextCream);
    draw_ibtn(kInfoBtnNextPg, false, kTextCream);

    SDL_RenderDrawLine(app.renderer, ox + kInfoPanelX + 4, oy + kInfoPanelY + 35, ox + kInfoPanelX + kInfoPanelW - 4, oy + kInfoPanelY + 35);

    const int tx = ox + kInfoPanelX + 6;
    const int maxw = kInfoPanelW - 12;

    if (app.info_tab == InfoTab::Sources) {
        if (!app.real_pack_loaded || app.real_pack.sources.empty()) {
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 44, "SIN FUENTES CARGADAS.", kTextMuted, 1);
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(app.info_page) % app.real_pack.sources.size();
        const auto& src = app.real_pack.sources[idx];
        char hdr[48];
        std::snprintf(hdr, sizeof(hdr), "FUENTE %zu/%zu: %s", idx + 1U, app.real_pack.sources.size(), src.id.c_str());
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 40, hdr, kTextBrass, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 54, src.name.c_str(), kTextCream, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 68, src.institution.c_str(), kTextMuted, 1, maxw);

        char l1[96], l2[96], l3[96];
        std::snprintf(l1, sizeof(l1), "LICENCIA: %s", src.license.c_str());
        std::snprintf(l2, sizeof(l2), "PUB: %s | CONS: %s", src.publication_date.c_str(), src.access_date.c_str());
        std::snprintf(l3, sizeof(l3), "CONFIANZA: %s", src.confidence_grade.empty() ? "Ver ficha" : src.confidence_grade.c_str());
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 84, l1, kTextGood, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 97, l2, kTextCream, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 110, l3, kTextBrass, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 124, "MÉTODO / ADAPTACIÓN:", kTextBrass, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 135,
                         src.reconstruction_method.empty() ? src.coverage.c_str() : src.reconstruction_method.c_str(),
                         kTextCream, 1, maxw);
        if (!src.modern_data_used.empty()) {
            char mline[128];
            std::snprintf(mline, sizeof(mline), "MODERNO: %s", src.modern_data_used.c_str());
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 148, mline, kTextMuted, 1, maxw);
        }
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 163, "LIMITACIONES DOCUMENTADAS:", kTextWarn, 1, maxw);
        const std::string& lim = src.limitations;
        for (int row = 0; row < 5; ++row) {
            const std::size_t off = static_cast<std::size_t>(row) * 42U;
            if (off >= lim.size()) break;
            const std::string slice = lim.substr(off, 42U);
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 176 + row * 12, slice.c_str(), kTextMuted, 1, maxw);
        }
        return;
    }

    if (app.mode != engine::geo::WorldGenerationMode::RealWorld) {
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 44,
                         "MODO PROCEDURAL ACTIVO (MUNDO FICTICIO).", kTextCream, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 60,
                         "PULSA ESCEN PARA CAMBIAR A ALEMANIA REAL.", kTextBrass, 1, maxw);
        return;
    }

    const auto* period = active_real_period(app);
    if (period == nullptr) return;

    const std::uint16_t pid = (app.render_opts.selected_province != engine::world::kNoProvince)
        ? app.render_opts.selected_province
        : (app.render_opts.hovered_province != engine::world::kNoProvince
            ? app.render_opts.hovered_province
            : std::uint16_t{0});

    const auto* reg = find_real_region_for_province(*period, app.real_ctx, pid);
    const auto* bind = app.real_ctx.find_binding(pid);
    if (reg == nullptr) {
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 44, "HAZ CLIC EN UNA REGIÓN DEL MAPA.", kTextMuted, 1, maxw);
        return;
    }

    if (app.info_tab == InfoTab::Region) {
        char head[96], sub[112];
        const auto* ti = app.mil.province_terrain(pid);
        const char* terr_lbl = (ti != nullptr)
            ? (((ti->flags & engine::military::kTerrainMountains) != 0U &&
                ti->primary_terrain != engine::military::TerrainType::Mountains)
                   ? "Montaña"
                   : engine::military::terrain_name_es(ti->primary_terrain))
            : "Llanura";
        std::snprintf(head, sizeof(head), "%s (%s)", reg->name.c_str(), reg->official_code.c_str());
        std::snprintf(sub, sizeof(sub), "%s | VEC:%zu | %s",
                      terr_lbl,
                      (pid < app.world.provinces.size()) ? app.world.provinces[pid].neighbors.size() : 0U,
                      reg->is_coastal ? "COSTA" : "INTERIOR");
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 40, head, kTextBrass, 1, maxw);
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 52, sub,
                         (ti != nullptr && (ti->flags & engine::military::kTerrainMountains) != 0U) ? kTextBrass : kTextMuted,
                         1, maxw);

        int ycur = oy + kInfoPanelY + 66;
        char qline[112];
        std::snprintf(qline, sizeof(qline), "CALIDAD: %s [%s]",
                      engine::geo::boundary_quality_name_es(reg->quality_category),
                      reg->is_auxiliary ? "AUXILIAR" : "HISTÓRICA");
        const Color qc = (reg->quality_category == engine::geo::BoundaryQuality::VerifiedHistorical) ? kTextGood
            : ((reg->quality_category == engine::geo::BoundaryQuality::ReconstructedHistorical) ? kTextBrass : kTextWarn);
        draw_bitmap_text(app.renderer, tx, ycur, qline, qc, 1, maxw);
        ycur += 11;
        char pline[112];
        if (!reg->suzerain_name.empty()) {
            std::snprintf(pline, sizeof(pline), "ESTATUS: %s (%s)",
                          engine::geo::political_status_name_es(reg->political_status),
                          reg->suzerain_name.c_str());
        } else {
            std::snprintf(pline, sizeof(pline), "ESTATUS: %s",
                          engine::geo::political_status_name_es(reg->political_status));
        }
        draw_bitmap_text(app.renderer, tx, ycur, pline, kTextCream, 1, maxw);
        ycur += 12;
        if (bind != nullptr && bind->is_approximation && !reg->is_auxiliary) {
            draw_bitmap_text(app.renderer, tx, ycur, "AVISO: SUBDIVISIÓN APROXIMADA (NO OFICIAL)", kTextWarn, 1, maxw);
            ycur += 11;
        }

        const struct {
            const char* label;
            engine::geo::RegionalStatIndex idx;
        } kRows[] = {
            {"POBLACIÓN", engine::geo::RegionalStatIndex::Population},
            {"ÁREA", engine::geo::RegionalStatIndex::AreaKm2},
            {"DENSIDAD", engine::geo::RegionalStatIndex::PopDensityKm2},
            {"PIB", engine::geo::RegionalStatIndex::GdpMioEur},
            {"VAB IND/MIN", engine::geo::RegionalStatIndex::IndustryGvaMioEur},
            {"VAB AGRIC.", engine::geo::RegionalStatIndex::AgriGvaMioEur},
            {"BOSQUES", engine::geo::RegionalStatIndex::ForestKm2},
            {"CULTIVOS", engine::geo::RegionalStatIndex::CroplandKm2},
            {"URBANO", engine::geo::RegionalStatIndex::UrbanKm2},
        };
        for (const auto& item : kRows) {
            char line[96];
            const auto& st = reg->stat(item.idx);
            format_stat_line(item.label, st, line, sizeof(line));
            draw_bitmap_text(app.renderer, tx, ycur, line, st.known ? kTextCream : kTextMuted, 1, maxw);
            ycur += 12;
        }

        const auto* pe = app.econ.province_economy(pid);
        if (pe != nullptr) {
            char eline[112];
            std::snprintf(eline, sizeof(eline), "REC: %s +%lld (%s) | +%lld$",
                          engine::economy::resource_subtype_name_es(pe->primary_subtype, pe->primary_resource),
                          static_cast<long long>(pe->effective_production),
                          engine::economy::resource_importance_es(pe->strategic_importance),
                          static_cast<long long>(pe->tax_income));
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 246, eline, kTextGood, 1, maxw);
            if (pe->has_secondary_resource) {
                char eline2[112];
                const long long total_prod = static_cast<long long>(pe->effective_production + pe->secondary_production);
                std::snprintf(eline2, sizeof(eline2), "DOBLE FUENTE: 2x %s (+%lld c/u = +%lld/DÍA)",
                              engine::economy::resource_subtype_name_es(pe->primary_subtype, pe->primary_resource),
                              static_cast<long long>(pe->effective_production),
                              total_prod);
                draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 260, eline2, kTextBrass, 1, maxw);
            } else {
                draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 260, "FUENTE SIMPLE DE RECURSO", kTextMuted, 1, maxw);
            }
        }
    } else if (app.info_tab == InfoTab::Resources) {
        std::vector<const engine::geo::GeoResourceFeature*> hits;
        for (const auto& rf : period->resources) {
            if (rf.region_id_l1 == reg->id || rf.region_id_l2 == reg->id ||
                reg->detail_level == engine::geo::AdminDetailLevel::Country) {
                hits.push_back(&rf);
            }
        }
        char hdr[96];
        std::snprintf(hdr, sizeof(hdr), "RECURSOS EN %s (%zu REG.)", reg->name.c_str(), hits.size());
        draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 40, hdr, kTextBrass, 1, maxw);

        if (hits.empty()) {
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 58,
                             "SIN REGISTROS PUNTUALES EN BGR PARA ESTE DISTRITO.", kTextMuted, 1, maxw);
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 72,
                             "SELECCIONA EL LAND O PULSA 'PAÍS' PARA VER TOTALES.", kTextMuted, 1, maxw);
        } else {
            const std::size_t per_pg = 7U;
            const std::size_t max_pg = (hits.size() + per_pg - 1U) / per_pg;
            const std::size_t pg = static_cast<std::size_t>(app.info_page) % max_pg;
            const std::size_t start = pg * per_pg;
            for (std::size_t k = 0; k < per_pg && (start + k) < hits.size(); ++k) {
                const auto* rf = hits[start + k];
                const int ry = oy + kInfoPanelY + 56 + static_cast<int>(k) * 26;
                draw_bitmap_text(app.renderer, tx, ry, rf->name.c_str(), kTextCream, 1, maxw);
                char meta[96];
                if (rf->has_numeric_value) {
                    char nv[24];
                    format_compact_number(rf->numeric_value, nv, sizeof(nv));
                    std::snprintf(meta, sizeof(meta), "%s | %s %s (%s)",
                                  engine::geo::resource_nature_name_es(rf->nature),
                                  nv, rf->unit.c_str(), rf->ref_year.c_str());
                } else {
                    std::snprintf(meta, sizeof(meta), "%s | %s (%s)",
                                  engine::geo::resource_nature_name_es(rf->nature),
                                  rf->qualitative_grade.c_str(), rf->ref_year.c_str());
                }
                const Color nc = (rf->nature == engine::geo::ResourceDataNature::ActiveMine ||
                                  rf->nature == engine::geo::ResourceDataNature::AnnualProduction)
                    ? kTextGood
                    : (rf->nature == engine::geo::ResourceDataNature::InactiveHistorical ? kTextWarn : kTextMuted);
                draw_bitmap_text(app.renderer, tx, ry + 10, meta, nc, 1, maxw);
            }
            char pgl[48];
            std::snprintf(pgl, sizeof(pgl), "PÁGINA %zu/%zu (< >)", pg + 1U, max_pg);
            draw_bitmap_text(app.renderer, tx, oy + kInfoPanelY + 246, pgl, kTextBrass, 1);
        }
    }
}

// ---- Benchmark del motor (opción del menú principal) ----
// Ejecuta simulación + IA + render sobre un world fresco, sin tocar la partida
// en curso. Los resultados se guardan en app.benchmark_results para mostrarlos
// en un modal (render_benchmark_modal). Reutiliza el mismo wiring que
// tests/engine_bench.cpp. Usa el real_pack ya cargado por el juego.
void run_benchmark(IronFrontApp& app) {
    using namespace engine;
    app.benchmark_results.clear();
    std::string out;

    // El juego ya cargó el geopack real en app.real_pack. Si no está,
    // caemos al lector de disco (uso nativo sin precarga).
    geo::RealCountryPack pack;
    if (app.real_pack_loaded && !app.real_pack.periods.empty()) {
        pack = app.real_pack;
    } else {
        std::vector<std::uint8_t> raw;
        {
            const char* kPaths[] = {
                "data/europa_1908.ifgeo", "../data/europa_1908.ifgeo", "/data/europa_1908.ifgeo"
            };
            for (const char* p : kPaths) {
                std::FILE* f = std::fopen(p, "rb");
                if (!f) continue;
                std::fseek(f, 0, SEEK_END);
                const long sz = std::ftell(f);
                if (sz > 0) {
                    std::rewind(f);
                    raw.resize(static_cast<std::size_t>(sz));
                    const std::size_t rd = std::fread(raw.data(), 1U, raw.size(), f);
                    if (rd != raw.size()) raw.clear();
                }
                std::fclose(f);
                if (!raw.empty()) break;
            }
        }
        if (raw.empty() || !geo::load_geopack_from_memory(raw.data(), raw.size(), pack).is_ok() ||
            pack.periods.empty()) {
            out = "BENCHMARK: no se pudo leer data/europa_1908.ifgeo.\n"
                  "Ejecuta el juego desde la raíz del repo (o con datos precargados).";
            app.benchmark_results = out;
            return;
        }
    }

    // World fresco (mismo wiring que engine_bench.cpp / telemetry_match).
    struct BenchWorld {
        world::WorldMap world;
        geo::RealMapContext rctx;
        simulation::SimulationManager sim;
        economy::EconomySystem econ;
        military::MilitarySystem mil;
        ai::AIManager ai;
        province::ProvinceManager pm;
        economy::WorldMarket market;
        bool init(const geo::RealCountryPack& pk) {
            const auto* p1908 = &pk.periods[0];
            if (!geo::build_real_world_map(*p1908, geo::AdminDetailLevel::Admin1, false,
                                          960, 490, world, rctx).is_ok()) return false;
            simulation::SimulationConfig sc = {};
            sc.start_date = {p1908->effective_start_year(), p1908->start_month, p1908->start_day, 0, 0, 0};
            sc.rng_seed = 19081914ULL;
            sim.initialize(sc);
            geo::RealToGameEconomyScale esc = {};
            if (!geo::initialize_real_world_economy(*p1908, rctx, world, esc, sim, econ).is_ok()) return false;
            if (!mil.initialize(world, sim, econ, military::make_default_military_config(),
                                p1908, &rctx, true).is_ok()) return false;
            ai::AIConfig ac = {};
            if (!ai.initialize(world, sim, econ, mil, ac, 0xFFU).is_ok()) return false;
            ai.doctrine().load_from_file("data/doctrina_iron_front.json");
            ai.diplomacy().apply_historical_1908_diplomacy();
            province::ProvinceConfig pc = {};
            if (!pm.initialize(world, sim, econ, mil, &ai.diplomacy(), &ai.intelligence(),
                               &rctx, pc, p1908).is_ok()) return false;
            ai.attach_province_manager(&pm);
            std::vector<std::string> names;
            for (const auto& wn : world.nations) names.push_back(wn.name);
            economy::MarketConfig mc = {};
            if (!market.initialize(econ, sim, mc, &ai.diplomacy(), &names).is_ok()) return false;
            ai.attach_world_market(&market);
            return true;
        }
        // Conteo de fuerzas codificado en 64 bits: (armies << 32) | unit_qty.
        std::uint64_t count_forces() const {
            std::uint64_t a = 0, q = 0;
            for (const auto& ar : mil.armies()) {
                if (!ar.is_alive()) continue;
                ++a;
                for (const auto& g : ar.units) {
                    if (g.quantity > 0) q += static_cast<std::uint64_t>(g.quantity);
                }
            }
            return (a << 32) | q;
        }
    };

    // NOTA: BenchWorld mide ~334 KB. En WASM la pila es 512 KB por defecto,
    // así que se allocationa en heap para no desbordar la pila (memory access
    // out of bounds al declararlo como variable local).
    BenchWorld* bw = new BenchWorld();
    if (!bw->init(pack)) {
        out = "BENCHMARK: inicialización del world fallida.";
        app.benchmark_results = out;
        delete bw;
        return;
    }

    const int total_days = 60;
    char line[256];
    out += "=== BENCHMARK DEL MOTOR IRON FRONT ===\n";
    std::snprintf(line, sizeof(line), "World: %zu naciones, %zu provincias\n",
                  bw->world.nations.size(), bw->world.provinces.size());
    out += line;

    // ---- A) Simulación + IA: avance día a día ----
    out += "\n[A] SIMULACIÓN + IA — avance día a día\n";
    double sum_ms = 0.0, max_ms = 0.0;
    std::uint64_t total_events = 0;
    std::uint64_t last_armies = 0, last_qty = 0;
    for (int d = 1; d <= total_days; ++d) {
        const std::uint64_t t0 = platform::get_monotonic_time_ns();
        const std::uint64_t ev = bw->sim.step_one_day();
        const std::uint64_t t1 = platform::get_monotonic_time_ns();
        const double ms = static_cast<double>(t1 - t0) / 1000000.0;
        sum_ms += ms;
        if (ms > max_ms) max_ms = ms;
        total_events += ev;
        const std::uint64_t fc = bw->count_forces();
        last_armies = static_cast<std::uint64_t>(fc >> 32);
        last_qty = fc & 0xFFFFFFFFULL;
        if (d % 10 == 0 || d == total_days) {
            std::snprintf(line, sizeof(line), "  día %3d: %7.2f ms | ejércitos=%llu unidades=%llu",
                          d, ms, (unsigned long long)last_armies, (unsigned long long)last_qty);
            out += line; out += "\n";
        }
    }
    const double avg_ms = sum_ms / static_cast<double>(total_days);
    std::snprintf(line, sizeof(line), "  PROMEDIO: %.2f ms/día | MÁX: %.2f ms/día | EVENTOS: %llu",
                  avg_ms, max_ms, (unsigned long long)total_events);
    out += line; out += "\n";
    std::snprintf(line, sizeof(line), "  Ejércitos finales: %llu | Unidades finales: %llu",
                  (unsigned long long)last_armies, (unsigned long long)last_qty);
    out += line; out += "\n";

    // ---- B) IA aislada ----
    out += "\n[B] IA AISLADA — evaluaciones forzadas por nación\n";
    struct EvalSet { const char* name; void (ai::AIManager::*fn)(std::uint8_t); };
    const EvalSet evals[] = {
        {"Estratégica",   &ai::AIManager::run_strategic_eval_now},
        {"Económica",     &ai::AIManager::run_economic_eval_now},
        {"Militar",       &ai::AIManager::run_military_eval_now},
        {"Táctica",       &ai::AIManager::run_tactical_eval_now},
        {"Diplomática",   &ai::AIManager::run_diplomatic_eval_now},
        {"Inteligencia",  &ai::AIManager::run_intel_eval_now},
    };
    const std::size_t nations = bw->world.nations.size();
    for (const auto& e : evals) {
        const std::uint64_t t0 = platform::get_monotonic_time_ns();
        for (std::size_t i = 0; i < nations; ++i) {
            (bw->ai.*(e.fn))(static_cast<std::uint8_t>(i));
        }
        const std::uint64_t t1 = platform::get_monotonic_time_ns();
        const double ms = static_cast<double>(t1 - t0) / 1000000.0;
        std::snprintf(line, sizeof(line), "  %-12s %8.2f ms total (%.3f ms/nación)",
                      e.name, ms, ms / static_cast<double>(nations));
        out += line; out += "\n";
    }

    // ---- C) Renderizado (throughput de sprites) ----
    // En WASM: NO crear un segundo PixelRenderer (crea una segunda ventana SDL
    // y corrupto el contexto gráfico del juego -> memory access out of bounds).
    // Se mide el throughput de copia de sprites con el renderer del juego ya
    // existente (SDL_RenderCopy, la operación que realiza draw_world_sprite).
    // En nativo: PixelRenderer fresco, como el benchmark standalone.
    out += "\n[C] RENDERIZADO — throughput de sprites\n";
    const std::vector<int> counts = {1000, 2000, 5000};
    std::snprintf(line, sizeof(line), "  %10s  %14s  %8s  %10s  %6s  %6s",
                  "sprites", "ms/frame", "FPS", "draw_calls", "drawn", "culled");
    out += line; out += "\n";
#if defined(__EMSCRIPTEN__)
    if (app.renderer != nullptr) {
        // Textura de 64x64 ARGB32 sobre el renderer del juego.
        SDL_Texture* tex = SDL_CreateTexture(app.renderer, SDL_PIXELFORMAT_ARGB8888,
                                             SDL_TEXTUREACCESS_STATIC, 64, 64);
        if (tex != nullptr) {
            std::vector<std::uint8_t> pixels(64 * 64 * 4, 0);
            for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
                pixels[i] = 200; pixels[i + 1] = 160; pixels[i + 2] = 80; pixels[i + 3] = 255;
            }
            if (SDL_UpdateTexture(tex, nullptr, pixels.data(), 64 * 4) == 0) {
                const SDL_Rect dst{0, 0, 64, 64};
                for (int n : counts) {
                    const int iters = std::max(10, n / 500);
                    double total_ms = 0.0;
                    std::uint32_t calls = 0;
                    for (int it = 0; it < iters; ++it) {
                        const std::uint64_t t0 = platform::get_monotonic_time_ns();
                        SDL_RenderClear(app.renderer);
                        for (int i = 0; i < n; ++i) {
                            SDL_RenderCopy(app.renderer, tex, nullptr, &dst);
                        }
                        SDL_RenderPresent(app.renderer);
                        const std::uint64_t t1 = platform::get_monotonic_time_ns();
                        total_ms += static_cast<double>(t1 - t0) / 1000000.0;
                        calls = static_cast<std::uint32_t>(n);
                    }
                    const double avg = total_ms / static_cast<double>(iters);
                    const double fps = avg > 0.0 ? 1000.0 / avg : 0.0;
                    std::snprintf(line, sizeof(line), "  %10d  %14.3f  %8.1f  %10u  %6u  %6u",
                                  n, avg, fps, calls, 0, 0);
                    out += line; out += "\n";
                }
                // Objetivo: 1000 copias/frame a 60 FPS (16.67 ms/frame).
                {
                    const int n = 1000;
                    double total_ms = 0.0;
                    const int iters = 30;
                    for (int it = 0; it < iters; ++it) {
                        const std::uint64_t t0 = platform::get_monotonic_time_ns();
                        SDL_RenderClear(app.renderer);
                        for (int i = 0; i < n; ++i) {
                            SDL_RenderCopy(app.renderer, tex, nullptr, &dst);
                        }
                        SDL_RenderPresent(app.renderer);
                        const std::uint64_t t1 = platform::get_monotonic_time_ns();
                        total_ms += static_cast<double>(t1 - t0) / 1000000.0;
                    }
                    const double avg = total_ms / static_cast<double>(iters);
                    const double fps = avg > 0.0 ? 1000.0 / avg : 0.0;
                    const bool ok = avg <= 16.67;
                    std::snprintf(line, sizeof(line), "  OBJETIVO 1000 sprites: %.3f ms/frame, %.1f FPS -> %s",
                                  avg, fps, ok ? "OK (60 FPS)" : "Por encima del presupuesto");
                    out += line; out += "\n";
                }
            } else {
                out += "  RENDER_SKIPPED: no se pudo update la textura de prueba.\n";
            }
            SDL_DestroyTexture(tex);
        } else {
            out += "  RENDER_SKIPPED: no se pudo crear la textura de prueba.\n";
        }
    } else {
        out += "  RENDER_SKIPPED: renderer del juego no disponible.\n";
    }
#else
    graphics::RendererConfig cfg = {};
    cfg.internal_width = 640;
    cfg.internal_height = 360;
    cfg.window_width = 640;
    cfg.window_height = 360;
    cfg.scale_mode = graphics::DisplayScaleMode::AutoInteger;
    cfg.vsync = false;
    cfg.title = "IronFront Bench";
    graphics::PixelRenderer renderer;
    if (renderer.initialize(cfg).is_ok()) {
        graphics::TestSpriteSet sprites = {};
        if (graphics::build_test_sprite_set(renderer.resources(), sprites).is_ok()) {
            const graphics::SpriteRegion& sprite = sprites.vehicle;
            graphics::Camera2D cam;
            cam.set_viewport(renderer.internal_width(), renderer.internal_height());
            cam.set_zoom(6);
            cam.set_position(0.0f, 0.0f);
            constexpr int kWorldSpan = 4096;
            std::vector<std::pair<float, float>> pos;
            for (int n : counts) {
                pos.clear();
                pos.reserve(static_cast<std::size_t>(n));
                for (int i = 0; i < n; ++i) {
                    const float x = static_cast<float>((i * 53) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
                    const float y = static_cast<float>((i * 31) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
                    pos.emplace_back(x, y);
                }
                const int iters = std::max(10, n / 500);
                double total_ms = 0.0;
                std::uint32_t drawn = 0, culled = 0, calls = 0;
                for (int it = 0; it < iters; ++it) {
                    const std::uint64_t t0 = platform::get_monotonic_time_ns();
                    renderer.begin_frame(graphics::Color{10, 10, 20, 255});
                    for (const auto& p : pos) {
                        renderer.draw_world_sprite(sprite, cam, p.first, p.second, false);
                    }
                    renderer.end_frame(graphics::Color{0, 0, 0, 255});
                    const std::uint64_t t1 = platform::get_monotonic_time_ns();
                    total_ms += static_cast<double>(t1 - t0) / 1000000.0;
                    const auto& st = renderer.last_stats();
                    drawn = st.sprites_drawn; culled = st.sprites_culled; calls = st.draw_calls;
                }
                const double avg = total_ms / static_cast<double>(iters);
                const double fps = avg > 0.0 ? 1000.0 / avg : 0.0;
                std::snprintf(line, sizeof(line), "  %10d  %14.3f  %8.1f  %10u  %6u  %6u",
                              n, avg, fps, calls, drawn, culled);
                out += line; out += "\n";
            }
            // Objetivo mínimo: 1000 sprites a 60 FPS (16.67 ms/frame).
            pos.clear();
            pos.reserve(1000);
            for (int i = 0; i < 1000; ++i) {
                const float x = static_cast<float>((i * 53) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
                const float y = static_cast<float>((i * 31) % kWorldSpan) - static_cast<float>(kWorldSpan) / 2.0f;
                pos.emplace_back(x, y);
            }
            double total_ms = 0.0;
            const int iters = 30;
            for (int it = 0; it < iters; ++it) {
                const std::uint64_t t0 = platform::get_monotonic_time_ns();
                renderer.begin_frame(graphics::Color{10, 10, 20, 255});
                for (const auto& p : pos) {
                    renderer.draw_world_sprite(sprite, cam, p.first, p.second, false);
                }
                renderer.end_frame(graphics::Color{0, 0, 0, 255});
                const std::uint64_t t1 = platform::get_monotonic_time_ns();
                total_ms += static_cast<double>(t1 - t0) / 1000000.0;
            }
            const double avg = total_ms / static_cast<double>(iters);
            const double fps = avg > 0.0 ? 1000.0 / avg : 0.0;
            const bool ok = avg <= 16.67;
            std::snprintf(line, sizeof(line), "  OBJETIVO 1000 sprites: %.3f ms/frame, %.1f FPS -> %s",
                          avg, fps, ok ? "OK (60 FPS)" : "Por encima del presupuesto");
            out += line; out += "\n";
        } else {
            out += "  RENDER_SKIPPED: no se pudieron construir sprites de prueba.\n";
        }
        renderer.shutdown();
    } else {
        out += "  RENDER_SKIPPED: no se pudo init el PixelRenderer de benchmark.\n";
    }
#endif

    out += "\nPresiona ESCAPE o CERRAR para volver al menú.";
    app.benchmark_results = out;

    // Descargar el .txt con los resultados (solo WASM). Se escribe en MEMFS
    // con stdio (fopen/fwrite) y luego se dispara un download via JS.
#if defined(__EMSCRIPTEN__)
    {
        const char* kOutPath = "/benchmark_iron_front.txt";
        std::FILE* f = std::fopen(kOutPath, "wb");
        if (f != nullptr) {
            const std::size_t wr = std::fwrite(out.data(), 1U, out.size(), f);
            std::fclose(f);
            if (wr == out.size()) {
                out += "\nResultados descargados: ironfront_benchmark.txt\n";
                app.benchmark_results = out;
                emscripten_run_script(
                    "var __d=FS.readFile('/benchmark_iron_front.txt',{encoding:'utf8'});"
                    "var __b=new Blob([__d],{type:'text/plain'});"
                    "var __a=document.createElement('a');"
                    "__a.href=URL.createObjectURL(__b);"
                    "__a.download='ironfront_benchmark.txt';"
                    "document.body.appendChild(__a);__a.click();"
                    "setTimeout(function(){URL.revokeObjectURL(__a.href);__a.remove();},200);");
            }
        }
    }
#endif
    delete bw;
}

// Modal que muestra los resultados del benchmark (scroll automático si cabe).
void render_benchmark_modal(IronFrontApp& app, int ox, int oy) noexcept {
    if (!app.show_benchmark_modal) return;
    namespace hud = engine::runtime::hud;
    using engine::graphics::Color;
    const int bx = ox + 230, by = oy + 140, bw = 500, bh = 360;

    hud::fill_rc(app.renderer, bx - 6, by - 6, bw + 12, bh + 12, Color{8, 12, 16, 200});
    hud::draw_panel(app.renderer, bx, by, bw, bh, true);
    hud::draw_text(app.renderer, bx + 18, by + 12, "BENCHMARK DEL MOTOR", hud::kBrass, 300);
    hud::draw_button_box(app.renderer, bx + bw - 28, by + 8, 20, 18, "X", false,
                         point_in_button(app.mouse_lx, app.mouse_ly, HudButton{230 + bw - 28, 148, 20, 18, "X"}),
                         hud::kCream);

    const int maxw = bw - 36;
    int ty = by + 34;
    const std::string& txt = app.benchmark_results;
    std::size_t pos = 0;
    while (pos < txt.size() && ty < by + bh - 32) {
        const std::size_t nl = txt.find('\n', pos);
        const std::string l = (nl == std::string::npos) ? txt.substr(pos) : txt.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? txt.size() : nl + 1;
        if (l.empty()) { ty += 6; continue; }
        Color c = hud::kCream;
        if (l.size() >= 2 && l[0] == '=' && l[1] == '=') c = hud::kBrass;
        else if (!l.empty() && l[0] == '[') c = hud::kGood;
        else if (l.find("OBJETIVO") != std::string::npos) c = hud::kWarn;
        else if (l.find("SKIPPED") != std::string::npos || l.find("ERROR") != std::string::npos ||
                 l.find("fallida") != std::string::npos) c = hud::kWarn;
        draw_bitmap_text(app.renderer, bx + 18, ty, l.c_str(), c, 1, maxw);
        ty += 13;
    }

    hud::draw_button_box(app.renderer, bx + bw / 2 - 70, by + bh - 38, 140, 26, "CERRAR", true,
                         point_in_button(app.mouse_lx, app.mouse_ly, HudButton{230 + bw / 2 - 70, 140 + bh - 38, 140, 26, ""}),
                         hud::kCream);
}

bool on_update(double delta_seconds, void* user_data) noexcept {
    auto* app = static_cast<IronFrontApp*>(user_data);
    if (app == nullptr) return false;

    poll_events(*app);
    if (app->quit) return false;
    if (app->capture_stage == 0) capture_setup_once(*app);
    if (app->capture_stage == 2) app->capture_frame_start = SDL_GetPerformanceCounter();
    ++app->frame_index;
    if (app->save_status_timer > 0.0) {
        app->save_status_timer -= delta_seconds;
        if (app->save_status_timer <= 0.0) {
            app->save_status_timer = 0.0;
            app->save_status_msg.clear();
        }
    }
    ++app->prov_ui.anim_tick;
    if (app->prov_ui.feedback_timer > 0.0) {
        app->prov_ui.feedback_timer -= delta_seconds;
        if (app->prov_ui.feedback_timer <= 0.0) {
            app->prov_ui.feedback_timer = 0.0;
            app->prov_ui.feedback_msg.clear();
        }
    }
    if (app->market_ui.feedback_timer > 0.0) {
        app->market_ui.feedback_timer -= delta_seconds;
        if (app->market_ui.feedback_timer <= 0.0) {
            app->market_ui.feedback_timer = 0.0;
            app->market_ui.feedback_msg.clear();
        }
    }

    const float speed = kPanSpeedPxPerSec / static_cast<float>(app->camera.zoom());
    const float dt = static_cast<float>(delta_seconds);
    {
        const float target_z = static_cast<float>(app->camera.zoom());
        const float blend = std::min(1.0f, dt * 10.0f);
        app->lod_zoom_smooth += (target_z - app->lod_zoom_smooth) * blend;
        if (std::fabs(target_z - app->lod_zoom_smooth) < 0.01f) {
            app->lod_zoom_smooth = target_z;
        }
    }
    app->tooltip_mgr.update(dt, app->mouse_lx, app->mouse_ly);
    if (app->prov_ui.screen == engine::runtime::ScreenMode::ProvinceCity) {
        const float iso_spd = 140.0f;
        if (app->pan_left)  app->prov_ui.iso_cam.pan_x = std::max(-120.0f, app->prov_ui.iso_cam.pan_x + iso_spd * dt);
        if (app->pan_right) app->prov_ui.iso_cam.pan_x = std::min(120.0f, app->prov_ui.iso_cam.pan_x - iso_spd * dt);
        if (app->pan_up)    app->prov_ui.iso_cam.pan_y = std::max(-90.0f, app->prov_ui.iso_cam.pan_y + iso_spd * dt);
        if (app->pan_down)  app->prov_ui.iso_cam.pan_y = std::min(90.0f, app->prov_ui.iso_cam.pan_y - iso_spd * dt);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
        if (app->pan_left)  app->camera.move(-speed * dt, 0.0f);
        if (app->pan_right) app->camera.move(speed * dt, 0.0f);
        if (app->pan_up)    app->camera.move(0.0f, -speed * dt);
        if (app->pan_down)  app->camera.move(0.0f, speed * dt);
    }

    const float half_vw = (static_cast<float>(kLogicalWidth) * 0.5f) / static_cast<float>(app->camera.zoom());
    const float half_vh = (static_cast<float>(kMapViewHeight) * 0.5f) / static_cast<float>(app->camera.zoom());
    app->camera.clamp_to_bounds(
        half_vw,
        half_vh,
        static_cast<float>(kMapWidth) - half_vw,
        static_cast<float>(kMapHeight) - half_vh);

    if (app->mil.consume_map_dirty_flag()) {
        app->map_dirty = true;
        app->pm.recompute_capital_distances();
    }
    if (app->map_dirty) {
        upload_baked_map(*app);
    }

    if (!app->show_main_menu) {
        app->sim.update(delta_seconds);
    }
    sync_selected_linked_armies(*app);
    if (app->mil.consume_map_dirty_flag()) {
        app->map_dirty = true;
        app->pm.recompute_capital_distances();
    }
    app->feedback.update(delta_seconds);
    ensure_notification_preferences_loaded(*app);
    const engine::simulation::WorldTime cur_sim_t = app->sim.current_time();
    if (app->last_blockade_sync_t < 0 ||
        (cur_sim_t - app->last_blockade_sync_t) >= 900 ||
        cur_sim_t < app->last_blockade_sync_t) {
        app->last_blockade_sync_t = cur_sim_t;
        const auto& ngraph = app->mil.naval_graph();
        std::array<std::uint16_t, engine::economy::kMaxMarketOnMapNations> total_ports = {};
        std::vector<engine::economy::WorldMarket::PhysicalPortBlockade> blk_ports;
        if (ngraph.is_built()) {
            struct WarshipPos {
                std::uint8_t owner = 0xFFU;
                std::uint32_t node_id = engine::military::kInvalidNavalNode;
                float x = 0.0f;
                float y = 0.0f;
            };
            std::vector<WarshipPos> warships;
            for (const auto& a : app->mil.armies()) {
                if (!a.is_alive() || a.domain != engine::military::UnitDomain::Naval) continue;
                bool is_combat_ship = false;
                for (const auto& ug : a.units) {
                    if (ug.quantity <= 0) continue;
                    if (ug.type == engine::military::UnitType::Submarine ||
                        ug.type == engine::military::UnitType::Cruiser ||
                        ug.type == engine::military::UnitType::Battleship) {
                        is_combat_ship = true;
                        break;
                    }
                }
                if (!is_combat_ship) continue;
                float wx = 0.0f, wy = 0.0f;
                app->mil.army_world_position(a, cur_sim_t, wx, wy);
                warships.push_back({a.owner_nation, a.naval_node_id, wx, wy});
            }
            constexpr float kBlockadeRadiusSq = 34.0f * 34.0f;
            for (const auto& p : app->world.provinces) {
                if (!p.is_coastal || p.nation_id >= engine::economy::kMaxMarketOnMapNations) continue;
                const auto& pnodes = ngraph.ports_for_province(p.id);
                if (pnodes.empty()) continue;
                ++total_ports[p.nation_id];
                std::uint8_t blockader = 0xFFU;
                for (const auto& ws : warships) {
                    if (ws.owner == p.nation_id) continue;
                    if (!app->ai.diplomacy().is_at_war(ws.owner, p.nation_id)) continue;
                    bool near_port = false;
                    for (std::uint32_t pn : pnodes) {
                        if (ws.node_id == pn) { near_port = true; break; }
                        const auto* nd = ngraph.node(pn);
                        if (nd == nullptr) continue;
                        const float dx = ws.x - nd->x;
                        const float dy = ws.y - nd->y;
                        if (dx * dx + dy * dy <= kBlockadeRadiusSq) { near_port = true; break; }
                        for (const auto& ed : nd->edges) {
                            if (ed.to == ws.node_id) { near_port = true; break; }
                        }
                        if (near_port) break;
                    }
                    if (near_port) {
                        blockader = ws.owner;
                        break;
                    }
                }
                if (blockader != 0xFFU) {
                    blk_ports.push_back({p.id, p.nation_id, blockader});
                }
            }
        }
        app->market.sync_physical_port_blockades(blk_ports, total_ports, cur_sim_t);
    }
    if (cur_sim_t != app->last_news_collect_time) {
        app->newspaper.collect_events_now(cur_sim_t);
        app->last_news_collect_time = cur_sim_t;
        // Notificaciones visuales/auditivas de nuevos sucesos importantes o alertas filtradas por el jugador.
        const auto& arts = app->newspaper.all_articles();
        const auto& nprefs = app->newspaper.notification_preferences();
        std::uint32_t max_aid = app->last_seen_news_id;
        for (const auto& a : arts) {
            if (a.article_id <= app->last_seen_news_id) continue;
            if (a.article_id > max_aid) max_aid = a.article_id;
            if (app->spectator_mode) continue;
            if (!app->newspaper.should_notify_toast(a)) continue;
            if (a.is_player_alert) {
                engine::runtime::FeedbackTone tone = engine::runtime::FeedbackTone::Info;
                engine::runtime::AudioEventKind snd = engine::runtime::AudioEventKind::Warning;
                if (a.topic == engine::newspaper::NewsTopic::TerritorialLoss) {
                    tone = engine::runtime::FeedbackTone::Critical;
                    snd = engine::runtime::AudioEventKind::TerritoryLost;
                } else if (a.topic == engine::newspaper::NewsTopic::Conquest) {
                    tone = engine::runtime::FeedbackTone::Success;
                    snd = engine::runtime::AudioEventKind::TerritoryConquered;
                } else if (a.topic == engine::newspaper::NewsTopic::TradeDisruption) {
                    tone = engine::runtime::FeedbackTone::Warning;
                    snd = engine::runtime::AudioEventKind::TradeSuspended;
                } else if (a.topic == engine::newspaper::NewsTopic::MajorConstruction) {
                    tone = engine::runtime::FeedbackTone::Success;
                    snd = engine::runtime::AudioEventKind::ConstructionCompleted;
                } else if (a.tier == engine::newspaper::AlertTier::Critical) {
                    tone = engine::runtime::FeedbackTone::Critical;
                    snd = engine::runtime::AudioEventKind::CriticalAlert;
                } else if (a.tier == engine::newspaper::AlertTier::Important) {
                    tone = engine::runtime::FeedbackTone::Warning;
                    snd = engine::runtime::AudioEventKind::Warning;
                } else {
                    tone = engine::runtime::FeedbackTone::Info;
                    snd = engine::runtime::AudioEventKind::NewspaperEvent;
                }
                app->feedback.push(
                    engine::runtime::FeedbackLifecycle::Completed,
                    tone,
                    engine::runtime::FeedbackCategory::Alert,
                    a.display_alert_headline(),
                    a.alert_action_hint[0] != '\0' ? a.alert_action_hint : "",
                    nprefs.play_sound ? snd : engine::runtime::AudioEventKind::None,
                    "", "", a.province_id, true);
                if (nprefs.show_province_pulse && a.province_id != engine::world::kNoProvince) {
                    app->feedback.trigger_province_pulse(a.province_id, tone, 2.4);
                }
            } else if (a.publish_newspaper && a.strategic_score >= 80U) {
                app->feedback.push(
                    engine::runtime::FeedbackLifecycle::Completed,
                    engine::runtime::FeedbackTone::Info,
                    engine::runtime::FeedbackCategory::Newspaper,
                    "El Diario Europeo",
                    a.headline,
                    nprefs.play_sound ? engine::runtime::AudioEventKind::NewspaperEvent : engine::runtime::AudioEventKind::None,
                    "", "", a.province_id, true);
            }
        }
        app->last_seen_news_id = max_aid;
        if (app->spectator_mode) {
            app->feedback.clear_toasts();
        }
    }
    {
        const std::uint32_t now_ms = SDL_GetTicks();
        const std::size_t rcnt = app->mil.battle_report_count();
        std::uint32_t max_seen_bid = app->last_seen_battle_id;
        for (std::size_t bi = 0; bi < rcnt && bi < 16U; ++bi) {
            const auto* rep = app->mil.recent_battle(bi);
            if (rep == nullptr || rep->battle_id <= app->last_seen_battle_id) break;
            if (rep->battle_id > max_seen_bid) max_seen_bid = rep->battle_id;
            if (rep->is_ranged_strike) {
                const auto* atk = app->mil.find_army(rep->attacker_army_id);
                float sx_w = rep->impact_x;
                float sy_w = rep->impact_y;
                if (atk != nullptr) {
                    app->mil.army_world_position(*atk, app->sim.current_time(), sx_w, sy_w);
                }
                if ((sx_w != 0.0f || sy_w != 0.0f) && app->bombard_fx.size() < 48U) {
                    BombardVisualFx fx;
                    fx.sx = sx_w;
                    fx.sy = sy_w;
                    fx.tx = rep->impact_x;
                    fx.ty = rep->impact_y;
                    fx.start_ms = now_ms;
                    fx.duration_ms = (rep->domain == engine::military::UnitDomain::Air) ? 650U : 950U;
                    fx.is_naval = (rep->domain == engine::military::UnitDomain::Naval);
                    fx.is_air = (rep->domain == engine::military::UnitDomain::Air);
                    app->bombard_fx.push_back(fx);
                }
            }
        }
        app->last_seen_battle_id = max_seen_bid;
        app->bombard_fx.erase(
            std::remove_if(app->bombard_fx.begin(), app->bombard_fx.end(),
                           [now_ms](const BombardVisualFx& f) {
                               return static_cast<std::uint32_t>(now_ms - f.start_ms) >= f.duration_ms;
                           }),
            app->bombard_fx.end());
    }
    app->multi_sel_armies.erase(
        std::remove_if(app->multi_sel_armies.begin(), app->multi_sel_armies.end(),
                       [&](std::uint32_t aid) {
                           const auto* a = app->mil.find_army(aid);
                           return a == nullptr || !a->is_alive();
                       }),
        app->multi_sel_armies.end());
    if (app->ctx_focus_army) {
        const auto* sa = app->mil.find_army(app->selected_army_id);
        if (sa == nullptr || !sa->is_alive()) {
            app->ctx_focus_army = false;
        }
    }

    app->fps_accum += delta_seconds;
    ++app->fps_frames;
    if (app->fps_accum >= 0.25) {
        app->fps = static_cast<std::uint32_t>(
            (static_cast<double>(app->fps_frames) / app->fps_accum) + 0.5);
        app->fps_accum = 0.0;
        app->fps_frames = 0;
    }

    using engine::graphics::Color;
    constexpr Color kOuterDark{18, 25, 31, 255};
    constexpr Color kOceanFill{24, 42, 58, 255};
    constexpr Color kBarBg{22, 26, 28, 255};
    constexpr Color kBarBorder{58, 66, 62, 255};
    constexpr Color kBtnIdle{32, 38, 42, 255};
    constexpr Color kBtnActive{74, 92, 68, 255};
    constexpr Color kTextCream{222, 212, 188, 255};
    constexpr Color kTextMuted{152, 162, 154, 255};
    constexpr Color kTextBrass{214, 180, 96, 255};
    constexpr Color kTextGood{136, 198, 132, 255};
    constexpr Color kTextWarn{228, 108, 92, 255};
    constexpr Color kInkShadow{18, 20, 18, 255};

    // Gate de frame sucio: pausado y sin cambios, el frame presentado sigue siendo
    // válido; saltar el redibujo completo (miles de quads) hasta la siguiente entrada.
    if (frame_is_clean(*app)) return true;
    remember_render_state(*app);

    set_color(app->renderer, kOuterDark);
    SDL_RenderClear(app->renderer);

    const int ox = (app->display_scale_pref == 1) ? ((app->window_w - kLogicalWidth) / 2) : 0;
    const int oy = (app->display_scale_pref == 1) ? ((app->window_h - kLogicalHeight) / 2) : 0;

    {
        engine::runtime::TooltipDataContext tctx;
        tctx.economy = &app->econ;
        tctx.market = &app->market;
        tctx.province = &app->pm;
        tctx.military = &app->mil;
        tctx.diplomacy = &app->ai.diplomacy();
        tctx.intel = &app->ai.intelligence();
        tctx.victory = &app->victory;
        tctx.world_map = &app->world;
        tctx.player_nation = active_player_nation(*app);
        tctx.world_time = app->sim.current_time();
        tctx.current_year = app->sim.current_date().year;
        app->tooltip_mgr.set_context(tctx);
        app->tooltip_mgr.begin_frame(ox, oy);
    }

    // 1. Mapa cacheado o vista de ciudad isométrica / lista de provincias
    const SDL_Rect map_clip{ox, oy + kTopBarHeight, kLogicalWidth, kMapViewHeight};
    set_color(app->renderer, kOceanFill);
    SDL_RenderFillRect(app->renderer, &map_clip);
    SDL_RenderSetClipRect(app->renderer, &map_clip);

    // Tooltip diferido de vista previa de ruta durante selección de destino
    bool has_route_tip = false;
    int route_tip_ax = 0;
    int route_tip_ay = 0;
    char route_tip_title[64] = {};
    char route_tip_l1[96] = {};
    char route_tip_l2[96] = {};
    char route_tip_l3[96] = {};

    const int zoom = app->camera.zoom();
    if (app->prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
        if (app->map_vp_active) {
            const SDL_Rect dst{ox, oy + kTopBarHeight, kMapWidth, kMapHeight};
            SDL_RenderCopy(app->renderer, app->map_texture, nullptr, &dst);
        } else {
            int map_sx = 0, map_sy = 0;
            app->camera.world_to_screen(0.0f, 0.0f, map_sx, map_sy);
            const SDL_Rect dst{ox + map_sx, oy + kTopBarHeight + map_sy, kMapWidth * zoom, kMapHeight * zoom};
            SDL_RenderCopy(app->renderer, app->map_texture, nullptr, &dst);
        }

        // Actualizar y dibujar la Niebla de Guerra con bordes difuminados antes de etiquetas y unidades.
        const engine::simulation::WorldTime fog_now = app->sim.current_time();
        update_fog_of_war(*app, fog_now);
        if (app->filter_fog && app->fog_texture != nullptr) {
            int map_sx = 0, map_sy = 0;
            app->camera.world_to_screen(0.0f, 0.0f, map_sx, map_sy);
            const SDL_Rect fog_dst = app->map_vp_active
                ? SDL_Rect{ox, oy + kTopBarHeight, kMapWidth, kMapHeight}
                : SDL_Rect{ox + map_sx, oy + kTopBarHeight + map_sy, kMapWidth * zoom, kMapHeight * zoom};
            SDL_RenderCopy(app->renderer, app->fog_texture, nullptr, &fog_dst);
        }

        SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);

        const float smooth_zoom = app->lod_zoom_smooth;
        const engine::runtime::LodLevel cur_lod = engine::runtime::lod_for_zoom(zoom);
        const engine::graphics::RectF vis_world = app->camera.visible_world_rect();
        const engine::simulation::WorldTime sim_now = app->sim.current_time();
        const bool is_lod4_clean = (cur_lod == engine::runtime::LodLevel::Lod4_Continental);
        if (app->last_baked_lod4 != is_lod4_clean) {
            app->map_dirty = true;
            upload_baked_map(*app);
        }

        // 0. Capa de depuración del grafo marítimo y red de carreteras/ferrocarriles (oculta en LOD4 limpio)
    if (!is_lod4_clean) {
        const auto& ngraph = app->mil.naval_graph();

        if (is_devtools_enabled() && app->show_naval_graph && ngraph.is_built()) {
            const auto& nodes = ngraph.nodes();
            for (const auto& n : nodes) {
                int x0 = 0, y0 = 0;
                app->camera.world_to_screen(n.x, n.y, x0, y0);
                for (const auto& e : n.edges) {
                    if (e.to <= n.id || e.to >= nodes.size()) continue;
                    const auto& m = nodes[e.to];
                    if (!engine::runtime::world_bbox_visible(
                            std::min(n.x, m.x), std::min(n.y, m.y),
                            std::max(n.x, m.x), std::max(n.y, m.y), vis_world, 8.0f)) {
                        continue;
                    }
                    int x1 = 0, y1 = 0;
                    app->camera.world_to_screen(m.x, m.y, x1, y1);
                    if (e.is_strait) {
                        set_color(app->renderer, Color{92, 232, 212, 215});
                    } else if (n.is_closed_sea) {
                        set_color(app->renderer, Color{196, 152, 76, 165});
                    } else {
                        set_color(app->renderer, Color{62, 146, 172, 145});
                    }
                    SDL_RenderDrawLine(app->renderer,
                                       ox + x0, oy + kTopBarHeight + y0,
                                       ox + x1, oy + kTopBarHeight + y1);
                }
            }
            for (const auto& n : nodes) {
                if (!engine::runtime::world_bbox_visible(n.x, n.y, n.x, n.y, vis_world, 12.0f)) {
                    continue;
                }
                int sx = 0, sy = 0;
                app->camera.world_to_screen(n.x, n.y, sx, sy);
                const int dx = ox + sx;
                const int dy = oy + kTopBarHeight + sy;
                if (n.kind == engine::military::NavalNodeKind::Port) {
                    int lx = 0, ly = 0;
                    app->camera.world_to_screen(n.land_x, n.land_y, lx, ly);
                    set_color(app->renderer, Color{240, 200, 86, 195});
                    SDL_RenderDrawLine(app->renderer, dx, dy, ox + lx, oy + kTopBarHeight + ly);
                    const SDL_Rect pr{dx - 1, dy - 1, 3, 3};
                    SDL_RenderFillRect(app->renderer, &pr);
                } else {
                    if (n.is_closed_sea) {
                        set_color(app->renderer, Color{226, 168, 72, 220});
                    } else if (n.is_strait) {
                        set_color(app->renderer, Color{112, 244, 224, 235});
                    } else {
                        set_color(app->renderer, Color{102, 196, 222, 185});
                    }
                    const SDL_Rect dr{dx, dy, 2, 2};
                    SDL_RenderFillRect(app->renderer, &dr);
                }
            }
        }

        // Rutas comerciales marítimas reales sobre el mar (activas y bloqueadas por flotas).
        if (app->filter_routes && ngraph.is_built()) {
            const auto& ags = app->market.agreements();
            const std::size_t blk_cnt = app->market.physical_blockaded_ports().size();
            const bool need_rebuild =
                (app->last_sea_route_rebuild_t < 0) ||
                (app->last_sea_route_ag_count != ags.size()) ||
                (app->last_sea_route_blk_count != blk_cnt) ||
                ((sim_now - app->last_sea_route_rebuild_t) >= engine::simulation::kSecondsPerHour * 6) ||
                (sim_now < app->last_sea_route_rebuild_t);

            if (need_rebuild) {
                app->last_sea_route_rebuild_t = sim_now;
                app->last_sea_route_ag_count = ags.size();
                app->last_sea_route_blk_count = blk_cnt;
                app->sea_trade_routes.clear();

                const std::size_t n_count = app->world.nations.size();
                std::vector<std::vector<std::uint16_t>> nat_ports(n_count);
                for (const auto& p : app->world.provinces) {
                    if (!p.is_coastal || p.nation_id >= n_count) continue;
                    if (ngraph.primary_port_for_province(p.id) == engine::military::kInvalidNavalNode) continue;
                    nat_ports[p.nation_id].push_back(p.id);
                }
                for (std::size_t ni = 0; ni < n_count; ++ni) {
                    auto& plist = nat_ports[ni];
                    std::sort(plist.begin(), plist.end(), [&](std::uint16_t a, std::uint16_t b) {
                        const bool ba = app->market.is_port_blockaded(a);
                        const bool bb = app->market.is_port_blockaded(b);
                        if (ba != bb) return ba;
                        const int ha = static_cast<int>(app->pm.building_level(a, engine::province::BuildingType::Harbor));
                        const int hb = static_cast<int>(app->pm.building_level(b, engine::province::BuildingType::Harbor));
                        if (ha != hb) return ha > hb;
                        return a < b;
                    });
                    if (plist.size() > 3U) plist.resize(3U);
                }

                struct PairAgg {
                    std::uint16_t a = 0U;
                    std::uint16_t b = 0U;
                    std::uint16_t count = 0U;
                    bool blockaded = false;
                };
                std::vector<PairAgg> pairs;
                pairs.reserve(64U);
                for (const auto& ag : ags) {
                    if (!ag.is_open_contract()) continue;
                    const bool is_sea = (ag.route_kind == engine::economy::TradeRouteKind::Maritime ||
                                         ag.route_kind == engine::economy::TradeRouteKind::Colonial ||
                                         ag.state == engine::economy::ContractState::SuspendedBlockade);
                    if (!is_sea) continue;
                    const std::uint16_t a = std::min(ag.actor_a, ag.actor_b);
                    const std::uint16_t b = std::max(ag.actor_a, ag.actor_b);
                    const bool blk = app->market.is_blockaded(a, b);
                    bool found = false;
                    for (auto& pa : pairs) {
                        if (pa.a == a && pa.b == b) {
                            ++pa.count;
                            pa.blockaded = pa.blockaded || blk;
                            found = true;
                            break;
                        }
                    }
                    if (!found) pairs.push_back({a, b, 1U, blk});
                }

                const std::uint8_t pnat = active_player_nation(*app);
                std::sort(pairs.begin(), pairs.end(), [&](const PairAgg& x, const PairAgg& y) {
                    if (x.blockaded != y.blockaded) return x.blockaded;
                    const bool xp = (x.a == pnat || x.b == pnat);
                    const bool yp = (y.a == pnat || y.b == pnat);
                    if (xp != yp) return xp;
                    return x.count > y.count;
                });

                const std::size_t max_routes = 44U;
                std::vector<std::uint32_t> npath;
                for (const auto& pa : pairs) {
                    if (app->sea_trade_routes.size() >= max_routes && !pa.blockaded &&
                        pa.a != pnat && pa.b != pnat) {
                        continue;
                    }
                    const bool b_out = engine::economy::is_outmap_actor(pa.b);
                    if (!b_out) {
                        if (pa.a >= n_count || pa.b >= n_count) continue;
                        if (nat_ports[pa.a].empty() || nat_ports[pa.b].empty()) continue;
                        std::uint16_t best_pa = engine::world::kNoProvince;
                        std::uint16_t best_pb = engine::world::kNoProvince;
                        float best_dist = 1e9f;
                        std::vector<std::uint32_t> best_path;
                        for (std::uint16_t p1 : nat_ports[pa.a]) {
                            for (std::uint16_t p2 : nat_ports[pa.b]) {
                                npath.clear();
                                float d = 0.0f;
                                if (ngraph.find_path_between_provinces(p1, p2, npath, d) &&
                                    npath.size() >= 2U && d < best_dist) {
                                    best_dist = d;
                                    best_pa = p1;
                                    best_pb = p2;
                                    best_path = npath;
                                }
                            }
                        }
                        if (best_path.size() < 2U) continue;
                        IronFrontApp::CachedSeaTradeRoute route;
                        route.actor_a = pa.a;
                        route.actor_b = pa.b;
                        route.port_a = best_pa;
                        route.port_b = best_pb;
                        route.agreement_count = pa.count;
                        route.blockaded = app->market.is_port_blockaded(best_pa) ||
                                          app->market.is_port_blockaded(best_pb) || pa.blockaded;
                        route.is_outmap = false;
                        if (const auto* n0 = ngraph.node(best_path.front())) {
                            route.pts.emplace_back(n0->land_x, n0->land_y);
                        }
                        for (std::uint32_t nid : best_path) {
                            if (const auto* nd = ngraph.node(nid)) {
                                route.pts.emplace_back(nd->x, nd->y);
                            }
                        }
                        if (const auto* nl = ngraph.node(best_path.back())) {
                            route.pts.emplace_back(nl->land_x, nl->land_y);
                        }
                        app->sea_trade_routes.push_back(std::move(route));
                    } else if (pa.a < n_count && !nat_ports[pa.a].empty()) {
                        const std::uint16_t p1 = nat_ports[pa.a].front();
                        std::uint32_t cur = ngraph.primary_port_for_province(p1);
                        const auto* start_nd = ngraph.node(cur);
                        if (start_nd == nullptr) continue;
                        IronFrontApp::CachedSeaTradeRoute route;
                        route.actor_a = pa.a;
                        route.actor_b = pa.b;
                        route.port_a = p1;
                        route.agreement_count = pa.count;
                        route.blockaded = app->market.is_port_blockaded(p1) || pa.blockaded;
                        route.is_outmap = true;
                        route.pts.emplace_back(start_nd->land_x, start_nd->land_y);
                        route.pts.emplace_back(start_nd->x, start_nd->y);
                        // Avanzar hacia mar abierto (priorizando bordes occidentales/meridionales).
                        std::uint32_t prev = cur;
                        for (int step = 0; step < 3; ++step) {
                            const auto* cnd = ngraph.node(cur);
                            if (cnd == nullptr) break;
                            std::uint32_t next_nd = engine::military::kInvalidNavalNode;
                            float best_sc = -1e9f;
                            for (const auto& ed : cnd->edges) {
                                if (ed.to == prev) continue;
                                const auto* nb = ngraph.node(ed.to);
                                if (nb == nullptr || nb->kind != engine::military::NavalNodeKind::SeaZone) continue;
                                const float sc = (start_nd->x - nb->x) * 0.65f + (nb->y - start_nd->y) * 0.35f +
                                                 static_cast<float>(nb->edges.size()) * 2.0f;
                                if (sc > best_sc) {
                                    best_sc = sc;
                                    next_nd = ed.to;
                                }
                            }
                            if (next_nd == engine::military::kInvalidNavalNode) break;
                            prev = cur;
                            cur = next_nd;
                            if (const auto* n_sel = ngraph.node(cur)) {
                                route.pts.emplace_back(n_sel->x, n_sel->y);
                            }
                        }
                        if (route.pts.size() >= 3U) {
                            app->sea_trade_routes.push_back(std::move(route));
                        }
                    }
                }
            }

            // Renderizado de rutas marítimas comerciales (línea punteada animada + alerta roja en bloqueos).
            ++app->sea_route_anim_tick;
            const float dash_phase = std::fmod(static_cast<float>(app->sea_route_anim_tick) * 0.14f, 10.0f);
            const std::uint8_t pnat_r = active_player_nation(*app);
            auto draw_sea_dash = [&](int x0, int y0, int x1, int y1, Color col, bool thick) {
                const float sdx = static_cast<float>(x1 - x0);
                const float sdy = static_cast<float>(y1 - y0);
                const float len = std::hypot(sdx, sdy);
                if (len < 1.0f) return;
                const float tx = sdx / len;
                const float ty = sdy / len;
                const float nx = -ty;
                const float ny = tx;
                if (thick) {
                    set_color(app->renderer, Color{18, 28, 36, static_cast<std::uint8_t>(col.a / 2)});
                    SDL_RenderDrawLine(app->renderer,
                                       x0 + static_cast<int>(std::lround(nx)),
                                       y0 + static_cast<int>(std::lround(ny)),
                                       x1 + static_cast<int>(std::lround(nx)),
                                       y1 + static_cast<int>(std::lround(ny)));
                }
                set_color(app->renderer, col);
                for (float d = -dash_phase; d < len; d += 10.0f) {
                    const float a = std::max(0.0f, d);
                    const float b = std::min(len, d + 5.5f);
                    if (b <= a) continue;
                    const int px0 = static_cast<int>(std::lround(static_cast<float>(x0) + tx * a));
                    const int py0 = static_cast<int>(std::lround(static_cast<float>(y0) + ty * a));
                    const int px1 = static_cast<int>(std::lround(static_cast<float>(x0) + tx * b));
                    const int py1 = static_cast<int>(std::lround(static_cast<float>(y0) + ty * b));
                    SDL_RenderDrawLine(app->renderer, px0, py0, px1, py1);
                    if (thick) {
                        SDL_RenderDrawLine(app->renderer, px0, py0 + 1, px1, py1 + 1);
                    }
                }
            };

            for (const auto& r : app->sea_trade_routes) {
                if (r.pts.size() < 2U) continue;
                const bool is_player = (r.actor_a == pnat_r || r.actor_b == pnat_r);
                const Color col = r.blockaded
                    ? Color{242, 86, 64, 235}
                    : (is_player ? Color{96, 218, 206, 185} : Color{176, 208, 198, 108});
                const bool thick = r.blockaded || is_player;
                for (std::size_t i = 0; i + 1U < r.pts.size(); ++i) {
                    if (!engine::runtime::world_bbox_visible(
                            std::min(r.pts[i].first, r.pts[i + 1U].first),
                            std::min(r.pts[i].second, r.pts[i + 1U].second),
                            std::max(r.pts[i].first, r.pts[i + 1U].first),
                            std::max(r.pts[i].second, r.pts[i + 1U].second),
                            vis_world, 20.0f)) {
                        continue;
                    }
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(r.pts[i].first, r.pts[i].second, x0, y0);
                    app->camera.world_to_screen(r.pts[i + 1U].first, r.pts[i + 1U].second, x1, y1);
                    draw_sea_dash(ox + x0, oy + kTopBarHeight + y0,
                                  ox + x1, oy + kTopBarHeight + y1, col, thick);
                }
            }

            // Marcador rojo en puertos físicamente bloqueados por flotas enemigas.
            for (const auto& bp : app->market.physical_blockaded_ports()) {
                const std::uint32_t pn = ngraph.primary_port_for_province(bp.province_id);
                const auto* nd = ngraph.node(pn);
                if (nd == nullptr) continue;
                if (!engine::runtime::world_bbox_visible(nd->x, nd->y, nd->x, nd->y, vis_world, 16.0f)) continue;
                int sx = 0, sy = 0;
                app->camera.world_to_screen(nd->x, nd->y, sx, sy);
                const int cx = ox + sx;
                const int cy = oy + kTopBarHeight + sy;
                set_color(app->renderer, Color{28, 12, 12, 230});
                const SDL_Rect bg{cx - 6, cy - 6, 12, 12};
                SDL_RenderFillRect(app->renderer, &bg);
                set_color(app->renderer, Color{246, 86, 62, 255});
                SDL_RenderDrawRect(app->renderer, &bg);
                SDL_RenderDrawLine(app->renderer, cx - 4, cy - 4, cx + 4, cy + 4);
                SDL_RenderDrawLine(app->renderer, cx + 4, cy - 4, cx - 4, cy + 4);
            }
        }

        // Red de carreteras, ferrocarriles y enlaces entre nodos claramente diferenciados y nítidos
        if (app->filter_routes || app->filter_buildings) {
            const std::uint16_t sel_pid = app->render_opts.selected_province;
            const std::uint8_t base_road_alpha = engine::runtime::road_network_alpha(smooth_zoom);

            auto draw_conn_seg = [&](int x0, int y0, int x1, int y1,
                                     bool is_rail, bool coal_ok, bool is_build,
                                     bool touches_sel, std::uint8_t road_a_u8) {
                const float seg_dx = static_cast<float>(x1 - x0);
                const float seg_dy = static_cast<float>(y1 - y0);
                const float seg_len = std::hypot(seg_dx, seg_dy);
                if (seg_len < 1.0f) return;
                const float tx = seg_dx / seg_len;
                const float ty = seg_dy / seg_len;
                const float nx = -ty;
                const float ny = tx;
                const int ox_n = static_cast<int>(std::lround(nx));
                const int oy_n = static_cast<int>(std::lround(ny));

                if (is_rail) {
                    const std::uint8_t ballast_a = (zoom <= 2) ? 165U : 220U;
                    const std::uint8_t rail_a = (zoom <= 2) ? 215U : 245U;
                    const Color ballast_c{26, 28, 34, ballast_a};
                    const Color tie_c = coal_ok ? Color{96, 70, 44, 235} : Color{128, 72, 54, 235};
                    const Color rail_c = coal_ok ? Color{208, 218, 230, rail_a} : Color{216, 118, 78, rail_a};

                    if (zoom >= 3) {
                        set_color(app->renderer, ballast_c);
                        SDL_RenderDrawLine(app->renderer, x0 + ox_n, y0 + oy_n, x1 + ox_n, y1 + oy_n);
                        SDL_RenderDrawLine(app->renderer, x0 - ox_n, y0 - oy_n, x1 - ox_n, y1 - oy_n);
                        SDL_RenderDrawLine(app->renderer, x0, y0, x1, y1);

                        const float step = (zoom >= 5) ? 6.0f : 7.5f;
                        const float half_w = (zoom >= 5) ? 3.0f : 2.2f;
                        set_color(app->renderer, tie_c);
                        for (float d = step * 0.5f; d < seg_len - 1.5f; d += step) {
                            const float mx_f = static_cast<float>(x0) + tx * d;
                            const float my_f = static_cast<float>(y0) + ty * d;
                            SDL_RenderDrawLine(
                                app->renderer,
                                static_cast<int>(std::lround(mx_f - nx * half_w)),
                                static_cast<int>(std::lround(my_f - ny * half_w)),
                                static_cast<int>(std::lround(mx_f + nx * half_w)),
                                static_cast<int>(std::lround(my_f + ny * half_w)));
                        }
                    } else {
                        set_color(app->renderer, ballast_c);
                        SDL_RenderDrawLine(app->renderer, x0 + ox_n, y0 + oy_n, x1 + ox_n, y1 + oy_n);
                    }
                    set_color(app->renderer, rail_c);
                    SDL_RenderDrawLine(app->renderer, x0, y0, x1, y1);
                    if (zoom >= 5) {
                        const Color shine_c = coal_ok ? Color{236, 242, 248, 175} : Color{238, 146, 102, 175};
                        set_color(app->renderer, shine_c);
                        for (float d = 0.0f; d < seg_len; d += 8.0f) {
                            const float mx_f = static_cast<float>(x0) + tx * d;
                            const float my_f = static_cast<float>(y0) + ty * d;
                            const float ex_f = static_cast<float>(x0) + tx * std::min(seg_len, d + 4.0f);
                            const float ey_f = static_cast<float>(y0) + ty * std::min(seg_len, d + 4.0f);
                            SDL_RenderDrawLine(
                                app->renderer,
                                static_cast<int>(std::lround(mx_f)),
                                static_cast<int>(std::lround(my_f)),
                                static_cast<int>(std::lround(ex_f)),
                                static_cast<int>(std::lround(ey_f)));
                        }
                    }
                    return;
                }

                if (is_build) {
                    if (zoom >= 3) {
                        set_color(app->renderer, Color{42, 34, 24, 200});
                        SDL_RenderDrawLine(app->renderer, x0 + ox_n, y0 + oy_n, x1 + ox_n, y1 + oy_n);
                        SDL_RenderDrawLine(app->renderer, x0 - ox_n, y0 - oy_n, x1 - ox_n, y1 - oy_n);
                    }
                    set_color(app->renderer, Color{196, 162, 92, 210});
                    SDL_RenderDrawLine(app->renderer, x0, y0, x1, y1);
                    set_color(app->renderer, Color{246, 202, 88, 235});
                    for (float d = 4.0f; d < seg_len - 2.0f; d += 9.0f) {
                        const float mx_f = static_cast<float>(x0) + tx * d;
                        const float my_f = static_cast<float>(y0) + ty * d;
                        SDL_RenderDrawLine(
                            app->renderer,
                            static_cast<int>(std::lround(mx_f - nx * 2.2f)),
                            static_cast<int>(std::lround(my_f - ny * 2.2f)),
                            static_cast<int>(std::lround(mx_f + nx * 2.2f)),
                            static_cast<int>(std::lround(my_f + ny * 2.2f)));
                    }
                    return;
                }

                // Carretera convencional: fina a baja escala y con bordes marcados solo en zoom >= 5 o provincia seleccionada
                const std::uint8_t core_a = touches_sel
                    ? 235U
                    : ((zoom <= 4)
                           ? static_cast<std::uint8_t>(std::clamp(static_cast<int>(road_a_u8), 58, 138))
                           : static_cast<std::uint8_t>(std::clamp(static_cast<int>(road_a_u8), 115, 225)));
                const std::uint8_t rim_a = touches_sel
                    ? 220U
                    : static_cast<std::uint8_t>(std::clamp(static_cast<int>(core_a) + 15, 130, 235));
                if (zoom >= 5 || touches_sel) {
                    set_color(app->renderer, Color{38, 30, 22, rim_a});
                    SDL_RenderDrawLine(app->renderer, x0 + ox_n, y0 + oy_n, x1 + ox_n, y1 + oy_n);
                    SDL_RenderDrawLine(app->renderer, x0 - ox_n, y0 - oy_n, x1 - ox_n, y1 - oy_n);
                }
                set_color(app->renderer, touches_sel ? Color{246, 220, 128, core_a} : Color{214, 190, 142, core_a});
                SDL_RenderDrawLine(app->renderer, x0, y0, x1, y1);
                if (zoom >= 6) {
                    set_color(app->renderer, touches_sel ? Color{252, 238, 178, 220} : Color{234, 214, 172, 170});
                    for (float d = 1.0f; d < seg_len; d += 9.0f) {
                        const float mx_f = static_cast<float>(x0) + tx * d;
                        const float my_f = static_cast<float>(y0) + ty * d;
                        const float ex_f = static_cast<float>(x0) + tx * std::min(seg_len, d + 4.5f);
                        const float ey_f = static_cast<float>(y0) + ty * std::min(seg_len, d + 4.5f);
                        SDL_RenderDrawLine(
                            app->renderer,
                            static_cast<int>(std::lround(mx_f)),
                            static_cast<int>(std::lround(my_f)),
                            static_cast<int>(std::lround(ex_f)),
                            static_cast<int>(std::lround(ey_f)));
                    }
                }
            };

            // Dos pasadas: primero carreteras convencionales y obras; encima, ferrocarriles operativos.
            for (int pass = 0; pass < 2; ++pass) {
                for (const auto& pa : app->world.provinces) {
                    const auto* ia = app->mil.province_infrastructure(pa.id);
                    if (!app->filter_routes) continue;
                    for (const auto& nb : pa.neighbors) {
                        if (nb.province_id <= pa.id || nb.province_id >= app->world.provinces.size()) continue;
                        const auto& pb = app->world.provinces[nb.province_id];
                        if (!engine::runtime::world_bbox_visible(
                                std::min(pa.center_x, pb.center_x), std::min(pa.center_y, pb.center_y),
                                std::max(pa.center_x, pb.center_x), std::max(pa.center_y, pb.center_y),
                                vis_world, 24.0f)) {
                            continue;
                        }
                        const auto* ib = app->mil.province_infrastructure(pb.id);
                        const bool rail_a = (ia != nullptr && ia->has_railroad);
                        const bool rail_b = (ib != nullptr && ib->has_railroad);
                        const bool both_rail = (rail_a && rail_b);
                        if ((pass == 0 && both_rail) || (pass == 1 && !both_rail)) continue;

                        const bool fog_vis_edge = fog_prov_is_visible(*app, pa.id, 1U) || fog_prov_is_visible(*app, pb.id, 1U);
                        const bool rail_build = fog_vis_edge && ((ia != nullptr && ia->railroad_building) || (ib != nullptr && ib->railroad_building));
                        const bool touches_sel = (pa.id == sel_pid || pb.id == sel_pid);
                        if (!both_rail && !rail_build && !touches_sel && base_road_alpha == 0U) {
                            continue;
                        }
                        int ax = 0, ay = 0, sx1 = 0, sy1 = 0;
                        app->camera.world_to_screen(pa.center_x, pa.center_y, ax, ay);
                        app->camera.world_to_screen(pb.center_x, pb.center_y, sx1, sy1);
                        float bx = 0.0f, by = 0.0f;
                        const bool has_bp = app->mil.land_hop_crossing_point(pa.id, pb.id, bx, by);
                        const bool coal_ok = app->mil.nation_has_coal_for_rail(pa.nation_id) ||
                                             app->mil.nation_has_coal_for_rail(pb.nation_id);
                        const std::uint8_t road_a = (base_road_alpha > 0U) ? base_road_alpha : 145U;
                        if (has_bp) {
                            int cx = 0, cy = 0;
                            app->camera.world_to_screen(bx, by, cx, cy);
                            draw_conn_seg(ox + ax, oy + kTopBarHeight + ay, ox + cx, oy + kTopBarHeight + cy,
                                          both_rail, coal_ok, rail_build, touches_sel, road_a);
                            draw_conn_seg(ox + cx, oy + kTopBarHeight + cy, ox + sx1, oy + kTopBarHeight + sy1,
                                          both_rail, coal_ok, rail_build, touches_sel, road_a);
                        } else {
                            draw_conn_seg(ox + ax, oy + kTopBarHeight + ay, ox + sx1, oy + kTopBarHeight + sy1,
                                          both_rail, coal_ok, rail_build, touches_sel, road_a);
                        }
                    }
                }
            }
        }
    }

    if (app->mode == engine::geo::WorldGenerationMode::RealWorld) {
        render_real_map_overlays(*app, ox, oy);
    } else if (is_lod4_clean) {
        ensure_hoi4_labels_ready(*app);
        for (const auto& lay : app->hoi4_labels) {
            if (!lay.valid || lay.nation_id >= app->world.nations.size()) continue;
            const auto& nation = app->world.nations[lay.nation_id];
            if (nation.provinces.empty()) continue;
            engine::runtime::render_hoi4_country_label(
                app->renderer,
                app->font_atlas,
                lay,
                app->camera,
                ox,
                oy + kTopBarHeight,
                nation.color,
                nation.id == app->selected_nation,
                255U);
        }
    } else if (app->show_labels) {
        const std::uint8_t nat_a = engine::runtime::country_label_alpha(smooth_zoom);
        if (nat_a > 12U) {
            for (const engine::world::Nation& nation : app->world.nations) {
                if (nation.provinces.empty()) continue;
                if (!engine::runtime::world_bbox_visible(
                        nation.center_x - 36.0f, nation.center_y - 12.0f,
                        nation.center_x + 36.0f, nation.center_y + 12.0f, vis_world, 32.0f)) {
                    continue;
                }
                int lx = 0, ly = 0;
                app->camera.world_to_screen(nation.center_x, nation.center_y, lx, ly);
                const char* name = nation.name.c_str();
                const int glyphs = engine::platform::utf8_glyph_count(name);
                const int text_w = std::max(0, glyphs * 7 - 2);
                const bool is_sel = (nation.id == app->selected_nation);
                draw_halo_text(
                    app->renderer,
                    ox + lx - text_w / 2,
                    oy + kTopBarHeight + ly - 4,
                    name,
                    scale_lod_alpha(is_sel ? kTextBrass : kTextCream, nat_a),
                    scale_lod_alpha(kInkShadow, nat_a),
                    7);
            }
        }
    }

    // LOD4 limpio: clústeres continentales. Bug preexistente corregido aquí: la
    // sección 3 (con su branch LOD4) vive dentro del bloque `if (!is_lod4_clean)`
    // siguiente, así que nunca se ejecutaba y a zoom mínimo no se veía ninguna
    // unidad. Se dibujan antes del bloque conservando el resto del LOD4 limpio
    // (solo etiquetas de países + clústeres), con el mismo batcher que el resto.
    if (is_lod4_clean && app->filter_armies) {
        if (!app->unit_sprite_atlas.ready() && app->renderer != nullptr && !app->world.nations.empty()) {
            rebuild_unit_sprite_atlas(*app);
        }
        app->unit_batch.bind_textures(app->unit_sprite_atlas.texture(),
                                      app->micro_badge_atlas.mini_flag_texture(),
                                      app->micro_badge_atlas.unit_icon_texture(),
                                      app->micro_badge_atlas.glyph_texture());
        for (const auto& cl : app->lod4_clusters) {
            if (cl.center_x < -40 || cl.center_x > kLogicalWidth + 40 ||
                cl.center_y < kTopBarHeight - 40 || cl.center_y > kTopBarHeight + kMapViewHeight + 40) {
                continue;
            }
            Color nat_col{96, 128, 160, 255};
            if (cl.owner_nation < app->world.nations.size()) {
                nat_col = app->world.nations[cl.owner_nation].color;
            }
            const bool is_cluster = (cl.army_ids.size() > 1U);
            const int box_sz = is_cluster ? 18 : 16;
            const int bx = ox + cl.center_x - box_sz / 2;
            const int by = oy + cl.center_y - box_sz / 2;
            if (is_cluster) {
                app->unit_batch.push_rect(static_cast<float>(bx + 2), static_cast<float>(by + 2),
                                          static_cast<float>(box_sz), static_cast<float>(box_sz),
                                          Color{14, 18, 22, 220});
            }
            batch_strategic_badge(*app, cl.strongest_type, nat_col, bx, by, box_sz,
                                  cl.any_selected, cl.any_forced_march, is_cluster);
            if (cl.any_combat) {
                app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                          3.0f, 3.0f, Color{240, 74, 62, 255});
            } else if (cl.any_forced_march) {
                app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                          3.0f, 3.0f, Color{248, 194, 68, 255});
            } else if (cl.any_moving) {
                app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                          3.0f, 3.0f, Color{108, 212, 240, 255});
            }
            char qbuf[24];
            if (cl.total_embarked > 0) {
                std::snprintf(qbuf, sizeof(qbuf), "%d+%d", cl.total_units, cl.total_embarked);
            } else {
                std::snprintf(qbuf, sizeof(qbuf), "%d", cl.total_units);
            }
            const int qw = static_cast<int>(std::strlen(qbuf)) * 6 + 3;
            app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 1),
                                      static_cast<float>(by + box_sz - 9),
                                      static_cast<float>(qw), 9.0f,
                                      cl.any_selected ? Color{44, 38, 20, 225} : Color{16, 20, 26, 205});
            batch_push_text(*app, bx + box_sz + 1, by + box_sz - 8, qbuf,
                            cl.any_selected ? kTextBrass : kTextCream, 1);
        }
        app->unit_batch.flush(app->renderer);
    }

    // Renderizado minimalista pixel art de rutas activas, vista previa y ejércitos (oculto en LOD4 limpio).
    if (!is_lod4_clean) {
        const auto& ngraph = app->mil.naval_graph();

        // 1. Rutas activas (terrestres por centro->frontera->centro; aéreas directas; navales por mar)
        auto draw_land_or_air_polyline = [&](const engine::military::Army& army,
                                             float start_wx,
                                             float start_wy,
                                             std::uint16_t cur_pid,
                                             const std::vector<std::uint16_t>& hops,
                                             std::size_t start_idx,
                                             Color line_col,
                                             int dash,
                                             int gap) {
            float px_w = start_wx;
            float py_w = start_wy;
            std::uint16_t prev_pid = cur_pid;
            for (std::size_t ri = start_idx; ri < hops.size(); ++ri) {
                const std::uint16_t nxt = hops[ri];
                if (prev_pid >= app->world.provinces.size() || nxt >= app->world.provinces.size()) break;
                const float nx_w = app->world.provinces[nxt].center_x;
                const float ny_w = app->world.provinces[nxt].center_y;
                if (!engine::runtime::world_bbox_visible(
                        std::min(px_w, nx_w), std::min(py_w, ny_w),
                        std::max(px_w, nx_w), std::max(py_w, ny_w), vis_world, 24.0f)) {
                    prev_pid = nxt;
                    px_w = nx_w;
                    py_w = ny_w;
                    continue;
                }
                float bx = 0.0f, by = 0.0f;
                bool use_border = (army.domain == engine::military::UnitDomain::Land) &&
                                  app->mil.land_hop_crossing_point(prev_pid, nxt, bx, by);
                if (use_border && ri == start_idx &&
                    army.state == engine::military::OperationalState::InTransit &&
                    army.move_eta_time > army.move_start_time) {
                    const float vx2 = nx_w - bx;
                    const float vy2 = ny_w - by;
                    const float len2 = std::sqrt(vx2 * vx2 + vy2 * vy2);
                    const float vx1 = bx - app->world.provinces[prev_pid].center_x;
                    const float vy1 = by - app->world.provinces[prev_pid].center_y;
                    const float len1 = std::sqrt(vx1 * vx1 + vy1 * vy1);
                    if (len2 > 1e-3f) {
                        const float dot2 = (px_w - bx) * vx2 + (py_w - by) * vy2;
                        const float err2 = std::abs((px_w - bx) * vy2 - (py_w - by) * vx2) / len2;
                        const float err1 = (len1 > 1e-3f)
                                               ? std::abs((px_w - bx) * vy1 - (py_w - by) * vx1) / len1
                                               : 999.0f;
                        if (dot2 >= 0.0f && err2 <= err1 + 0.05f && err2 < 1.0f) {
                            use_border = false; // Ya cruzó la frontera hacia el centro destino.
                        }
                    }
                }
                if (use_border) {
                    int x0 = 0, y0 = 0, xb = 0, yb = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(px_w, py_w, x0, y0);
                    app->camera.world_to_screen(bx, by, xb, yb);
                    app->camera.world_to_screen(nx_w, ny_w, x1, y1);
                    engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                       ox + xb, oy + kTopBarHeight + yb, line_col, dash, gap);
                    engine::military::draw_dashed_line(app->renderer, ox + xb, oy + kTopBarHeight + yb,
                                                       ox + x1, oy + kTopBarHeight + y1, line_col, dash, gap);
                } else {
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(px_w, py_w, x0, y0);
                    app->camera.world_to_screen(nx_w, ny_w, x1, y1);
                    engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                       ox + x1, oy + kTopBarHeight + y1, line_col, dash, gap);
                }
                prev_pid = nxt;
                px_w = nx_w;
                py_w = ny_w;
            }
        };

        if (app->filter_routes) {
        const std::uint8_t pnat_rt = active_player_nation(*app);
        app->scratch_route_pts.clear();
        auto& route_pts = app->scratch_route_pts;
        for (const auto& a : app->mil.armies()) {
            if (!a.is_alive()) continue;
            const bool is_sel_rt = (a.id == app->selected_army_id) || is_any_army_multi_selected(*app, a.id);
            if (cur_lod == engine::runtime::LodLevel::Lod4_Continental &&
                !is_sel_rt && a.owner_nation != pnat_rt &&
                a.state != engine::military::OperationalState::InCombat && !a.bombard_active) {
                continue;
            }
            Color rc{226, 192, 102, 255};
            if (a.owner_nation < app->world.nations.size()) {
                rc = app->world.nations[a.owner_nation].accent_color;
            }
            if (a.domain == engine::military::UnitDomain::Naval) {
                rc = Color{98, 228, 248, 255};
            }
            if (a.forced_march) {
                rc = Color{246, 184, 72, 255};
            }
            if (a.state == engine::military::OperationalState::Retreating) {
                rc = Color{228, 108, 92, 255};
            }
            if (a.delay_event_id != engine::simulation::kInvalidEventId) {
                rc = Color{238, 178, 66, 255};
            }

            if (a.bombard_active) {
                float tx_w = a.bombard_target_x;
                float ty_w = a.bombard_target_y;
                if (tx_w == 0.0f && ty_w == 0.0f && a.bombard_target_province < app->world.provinces.size()) {
                    tx_w = app->world.provinces[a.bombard_target_province].center_x;
                    ty_w = app->world.provinces[a.bombard_target_province].center_y;
                }
                if (tx_w != 0.0f || ty_w != 0.0f) {
                    float sx_w = 0.0f, sy_w = 0.0f;
                    app->mil.army_world_position(a, sim_now, sx_w, sy_w);
                    if (engine::runtime::world_bbox_visible(
                            std::min(sx_w, tx_w), std::min(sy_w, ty_w),
                            std::max(sx_w, tx_w), std::max(sy_w, ty_w), vis_world, 20.0f)) {
                        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                        app->camera.world_to_screen(sx_w, sy_w, x0, y0);
                        app->camera.world_to_screen(tx_w, ty_w, x1, y1);
                        engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                           ox + x1, oy + kTopBarHeight + y1, Color{242, 108, 56, 255}, 3, 2);
                        const SDL_Rect ret_rc{ox + x1 - 5, oy + kTopBarHeight + y1 - 5, 10, 10};
                        set_color(app->renderer, Color{242, 108, 56, 255});
                        SDL_RenderDrawRect(app->renderer, &ret_rc);
                    }
                }
            }

            // Rutas terrestres, aéreas y navales activas: polilínea unificada (respeta metas libres en alta mar).

            app->mil.army_route_polyline(a.id, sim_now, route_pts);
            if (route_pts.size() >= 2U) {
                for (std::size_t pi = 0; pi + 1U < route_pts.size(); ++pi) {
                    if (!engine::runtime::world_bbox_visible(
                            std::min(route_pts[pi].first, route_pts[pi + 1U].first),
                            std::min(route_pts[pi].second, route_pts[pi + 1U].second),
                            std::max(route_pts[pi].first, route_pts[pi + 1U].first),
                            std::max(route_pts[pi].second, route_pts[pi + 1U].second),
                            vis_world, 24.0f)) {
                        continue;
                    }
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(route_pts[pi].first, route_pts[pi].second, x0, y0);
                    app->camera.world_to_screen(route_pts[pi + 1U].first, route_pts[pi + 1U].second, x1, y1);
                    engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                       ox + x1, oy + kTopBarHeight + y1, rc, 3, 2);
                }
                if (a.domain == engine::military::UnitDomain::Land && a.has_border_cross &&
                    engine::runtime::world_bbox_visible(
                        a.border_cross_x - 4.0f, a.border_cross_y - 4.0f,
                        a.border_cross_x + 4.0f, a.border_cross_y + 4.0f, vis_world, 8.0f)) {
                    int bx = 0, by = 0;
                    app->camera.world_to_screen(a.border_cross_x, a.border_cross_y, bx, by);
                    const SDL_Rect bmark{ox + bx - 1, oy + kTopBarHeight + by - 1, 3, 3};
                    set_color(app->renderer, rc);
                    SDL_RenderFillRect(app->renderer, &bmark);
                }
            } else if (!a.route.empty() && a.route_index < a.route.size()) {
                float cur_wx = 0.0f, cur_wy = 0.0f;
                app->mil.army_world_position(a, sim_now, cur_wx, cur_wy);
                draw_land_or_air_polyline(a, cur_wx, cur_wy, a.location_province, a.route, a.route_index, rc, 3, 2);
            }
        }
        }

        // 1b. Anillo de alcance balístico discontinuo para el ejército con artillería seleccionado
        if (app->selected_army_id != engine::military::kInvalidMilitaryId) {
            const auto* sa_rng = app->mil.find_army(app->selected_army_id);
            if (sa_rng != nullptr && sa_rng->is_alive() &&
                (sa_rng->owner_nation == active_player_nation(*app) || is_devtools_enabled())) {
                const float range_px = app->mil.army_bombard_range_px(sa_rng->id);
                if (range_px > 1.0f) {
                    float cx_w = 0.0f, cy_w = 0.0f;
                    app->mil.army_world_position(*sa_rng, sim_now, cx_w, cy_w);
                    int center_px = 0, center_py = 0;
                    app->camera.world_to_screen(cx_w, cy_w, center_px, center_py);
                    int edge_px_test = 0, edge_py_test = 0;
                    app->camera.world_to_screen(cx_w + range_px, cy_w, edge_px_test, edge_py_test);
                    int screen_rad_px = std::abs(edge_px_test - center_px);

                    const bool atk_targeting = (app->mil_target_mode == MilTargetMode::RangedAttack);
                    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
                    // Relleno semitransparente del radio de alcance balístico
                    if (screen_rad_px > 1) {
                        const int min_y = oy + kTopBarHeight;
                        const int max_y = oy + kTopBarHeight + kMapViewHeight - 1;
                        const int dy_min = std::max(-screen_rad_px, min_y - (oy + kTopBarHeight + center_py));
                        const int dy_max = std::min(screen_rad_px, max_y - (oy + kTopBarHeight + center_py));
                        const double rad_sq = static_cast<double>(screen_rad_px) * static_cast<double>(screen_rad_px);
                        set_color(app->renderer, atk_targeting ? Color{246, 118, 62, 16} : Color{214, 180, 96, 12});
                        for (int dy = dy_min; dy <= dy_max; dy += 2) {
                            const double d_sq = rad_sq - static_cast<double>(dy) * static_cast<double>(dy);
                            if (d_sq < 0.0) continue;
                            const int dx = static_cast<int>(std::sqrt(d_sq));
                            const int y_pos = oy + kTopBarHeight + center_py + dy;
                            const int x_left = std::max(ox, ox + center_px - dx);
                            const int x_right = std::min(ox + kLogicalWidth - 1, ox + center_px + dx);
                            if (x_left <= x_right) {
                                SDL_RenderDrawLine(app->renderer, x_left, y_pos, x_right, y_pos);
                            }
                        }
                    }

                    const Color ring_c = atk_targeting ? Color{246, 118, 62, 225} : Color{214, 180, 96, 130};
                    set_color(app->renderer, ring_c);
                    constexpr int kSegs = 48;
                    constexpr float kTwoPi = 6.28318530718f;
                    for (int si = 0; si < kSegs; si += 2) {
                        const float a0 = (static_cast<float>(si) / static_cast<float>(kSegs)) * kTwoPi;
                        const float a1 = (static_cast<float>(si + 1) / static_cast<float>(kSegs)) * kTwoPi;
                        int px0 = 0, py0 = 0, px1 = 0, py1 = 0;
                        app->camera.world_to_screen(cx_w + std::cos(a0) * range_px,
                                                    cy_w + std::sin(a0) * range_px, px0, py0);
                        app->camera.world_to_screen(cx_w + std::cos(a1) * range_px,
                                                    cy_w + std::sin(a1) * range_px, px1, py1);
                        SDL_RenderDrawLine(app->renderer, ox + px0, oy + kTopBarHeight + py0,
                                           ox + px1, oy + kTopBarHeight + py1);
                    }
                    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
                }
            }
        }

        // 1c. Pulsos visuales sobre provincias afectadas por órdenes, obras o alertas.
        if (!app->spectator_mode && !app->feedback.province_pulses().empty()) {
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
            for (const auto& pulse : app->feedback.province_pulses()) {
                if (pulse.province_id >= app->world.provinces.size()) continue;
                const auto& pr = app->world.provinces[pulse.province_id];
                int sx = 0, sy = 0;
                app->camera.world_to_screen(pr.center_x, pr.center_y, sx, sy);
                const float u = static_cast<float>(pulse.elapsed_s / pulse.duration_s);
                const int rad = 10 + static_cast<int>(u * 26.0f);
                const std::uint8_t al = static_cast<std::uint8_t>(std::clamp((1.0f - u) * 230.0f, 0.0f, 230.0f));
                engine::runtime::hud::Color pc = engine::runtime::hud::kGood;
                if (pulse.tone == engine::runtime::FeedbackTone::Critical ||
                    pulse.tone == engine::runtime::FeedbackTone::Error) pc = engine::runtime::hud::kBad;
                else if (pulse.tone == engine::runtime::FeedbackTone::Warning) pc = engine::runtime::hud::kWarn;
                else if (pulse.tone == engine::runtime::FeedbackTone::Info) pc = engine::runtime::hud::kCyan;
                SDL_SetRenderDrawColor(app->renderer, pc.r, pc.g, pc.b, al);
                const SDL_Rect r1{ox + sx - rad, oy + kTopBarHeight + sy - rad, rad * 2, rad * 2};
                SDL_RenderDrawRect(app->renderer, &r1);
                if (rad > 14) {
                    const SDL_Rect r2{ox + sx - (rad - 3), oy + kTopBarHeight + sy - (rad - 3), (rad - 3) * 2, (rad - 3) * 2};
                    SDL_RenderDrawRect(app->renderer, &r2);
                }
            }
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
        }

        // 2. Vista previa de ruta / alcance al elegir destino (incluye clic sobre agua para flotas)
        if (app->mil_target_mode != MilTargetMode::None &&
            app->selected_army_id != engine::military::kInvalidMilitaryId &&
            app->mouse_ly >= kTopBarHeight && app->mouse_ly < kTopBarHeight + kMapViewHeight) {
            const auto* sa = app->mil.find_army(app->selected_army_id);
            const std::uint16_t dst_pid = app->render_opts.hovered_province;
            int hmx = 0, hmy = 0;
            logical_to_map_coords(*app, app->mouse_lx, app->mouse_ly, hmx, hmy);

            if (sa != nullptr && sa->is_alive()) {
                float sx0_w = 0.0f, sy0_w = 0.0f;
                app->mil.army_world_position(*sa, sim_now, sx0_w, sy0_w);
                const float km_per_px = std::max(0.01f, app->mil.config().map_km_per_px);
                const bool sa_is_balloon =
                    (sa->domain == engine::military::UnitDomain::Air && app->mil.is_observation_balloon_only(*sa));

                auto draw_cursor_range_preview = [&](float wx, float wy, float range_px, int style_mode,
                                                     int& out_r_km, bool& out_enemy_in_range) {
                    out_r_km = 0;
                    out_enemy_in_range = false;
                    if (range_px <= 1.0f) return;

                    if (style_mode == 0 || style_mode == 2) {
                        const float lim_sq = (range_px + 0.5f) * (range_px + 0.5f);
                        for (const auto& ea : app->mil.armies()) {
                            if (!ea.is_alive()) continue;
                            if (!app->mil.are_nations_hostile(sa->owner_nation, ea.owner_nation)) continue;
                            float ex_w = 0.0f, ey_w = 0.0f;
                            app->mil.army_world_position(ea, sim_now, ex_w, ey_w);
                            const float edx = ex_w - wx;
                            const float edy = ey_w - wy;
                            if (edx * edx + edy * edy <= lim_sq) {
                                out_enemy_in_range = true;
                                break;
                            }
                        }
                    }

                    int center_px = 0, center_py = 0;
                    app->camera.world_to_screen(wx, wy, center_px, center_py);
                    int edge_px_test = 0, edge_py_test = 0;
                    app->camera.world_to_screen(wx + range_px, wy, edge_px_test, edge_py_test);
                    const int screen_rad_px = std::abs(edge_px_test - center_px);

                    Color fill_c{246, 186, 86, 16};
                    Color ring_c{246, 186, 86, 195};
                    if (style_mode == 1) {
                        fill_c = Color{96, 212, 236, 15};
                        ring_c = Color{96, 212, 236, 195};
                    } else if (style_mode == 2) {
                        fill_c = out_enemy_in_range ? Color{246, 118, 62, 20} : Color{118, 224, 192, 16};
                        ring_c = out_enemy_in_range ? Color{246, 118, 62, 215} : Color{118, 224, 192, 205};
                    } else if (out_enemy_in_range) {
                        fill_c = Color{246, 118, 62, 22};
                        ring_c = Color{246, 118, 62, 225};
                    }

                    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
                    if (screen_rad_px > 1) {
                        const int min_y = oy + kTopBarHeight;
                        const int max_y = oy + kTopBarHeight + kMapViewHeight - 1;
                        const int dy_min = std::max(-screen_rad_px, min_y - (oy + kTopBarHeight + center_py));
                        const int dy_max = std::min(screen_rad_px, max_y - (oy + kTopBarHeight + center_py));
                        const double rad_sq = static_cast<double>(screen_rad_px) * static_cast<double>(screen_rad_px);
                        set_color(app->renderer, fill_c);
                        for (int dy = dy_min; dy <= dy_max; dy += 2) {
                            const double d_sq = rad_sq - static_cast<double>(dy) * static_cast<double>(dy);
                            if (d_sq < 0.0) continue;
                            const int dx = static_cast<int>(std::sqrt(d_sq));
                            const int y_pos = oy + kTopBarHeight + center_py + dy;
                            const int x_left = std::max(ox, ox + center_px - dx);
                            const int x_right = std::min(ox + kLogicalWidth - 1, ox + center_px + dx);
                            if (x_left <= x_right) {
                                SDL_RenderDrawLine(app->renderer, x_left, y_pos, x_right, y_pos);
                            }
                        }
                    }

                    set_color(app->renderer, ring_c);
                    constexpr int kSegs = 48;
                    constexpr float kTwoPi = 6.28318530718f;
                    for (int si = 0; si < kSegs; si += 2) {
                        const float a0 = (static_cast<float>(si) / static_cast<float>(kSegs)) * kTwoPi;
                        const float a1 = (static_cast<float>(si + 1) / static_cast<float>(kSegs)) * kTwoPi;
                        int px0 = 0, py0 = 0, px1 = 0, py1 = 0;
                        app->camera.world_to_screen(wx + std::cos(a0) * range_px,
                                                    wy + std::sin(a0) * range_px, px0, py0);
                        app->camera.world_to_screen(wx + std::cos(a1) * range_px,
                                                    wy + std::sin(a1) * range_px, px1, py1);
                        SDL_RenderDrawLine(app->renderer, ox + px0, oy + kTopBarHeight + py0,
                                           ox + px1, oy + kTopBarHeight + py1);
                    }
                    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);

                    out_r_km = static_cast<int>(std::lround(
                        static_cast<double>(range_px) * static_cast<double>(app->mil.config().map_km_per_px)));
                };

                auto append_tip_range = [&](char* buf, std::size_t cap, int r_km, bool is_recon, bool enemy_in_range) {
                    if (r_km <= 0 || cap == 0U) return;
                    const std::size_t len = std::strlen(buf);
                    if (len + 20U < cap) {
                        if (is_recon) {
                            std::snprintf(buf + len, cap - len, " | Recon.: ~%d km", r_km);
                        } else if (enemy_in_range) {
                            std::snprintf(buf + len, cap - len, " | Alc.: ~%d km (!)", r_km);
                        } else {
                            std::snprintf(buf + len, cap - len, " | Alc.: ~%d km", r_km);
                        }
                    }
                };

                if ((app->mil_target_mode == MilTargetMode::Move ||
                     app->mil_target_mode == MilTargetMode::Disembark) &&
                    sa->domain == engine::military::UnitDomain::Naval) {
                    const auto* nnode_cur = ngraph.node(sa->naval_node_id);
                    const bool docked_at_dst =
                        dst_pid != engine::world::kNoProvince &&
                        dst_pid < app->world.provinces.size() &&
                        dst_pid == sa->location_province &&
                        nnode_cur != nullptr &&
                        nnode_cur->province_id == dst_pid;
                    const bool preview_disembark =
                        sa->is_carrying_troops() &&
                        dst_pid != engine::world::kNoProvince &&
                        dst_pid < app->world.provinces.size() &&
                        (app->mil_target_mode == MilTargetMode::Disembark ||
                         sa->is_auto_transport ||
                         docked_at_dst);

                    std::vector<std::uint32_t> npreview;
                    std::vector<std::pair<float, float>> naval_poly;
                    engine::military::NavalEdgePointPick naval_pick;
                    const bool is_water_point_preview =
                        !preview_disembark &&
                        (dst_pid == engine::world::kNoProvince || dst_pid >= app->world.provinces.size());
                    const float naval_snap_px = std::clamp(40.0f / std::max(1.0f, smooth_zoom), 18.0f, 44.0f);
                    float dist_px = 0.0f;
                    std::int64_t travel_sec = 0;
                    std::uint16_t disembark_pid = engine::world::kNoProvince;
                    std::uint16_t final_land_pid = engine::world::kNoProvince;
                    bool ok = false;
                    if (preview_disembark) {
                        ok = app->mil.preview_naval_disembark(
                                 sa->id, dst_pid, npreview, disembark_pid, final_land_pid, travel_sec, dist_px)
                                 .is_ok();
                    } else if (dst_pid != engine::world::kNoProvince && dst_pid < app->world.provinces.size()) {
                        ok = app->mil.find_naval_route_to_province(sa->id, dst_pid, npreview, dist_px, travel_sec).is_ok();
                    } else {
                        ok = app->mil.preview_naval_move_to_point(
                                 sa->id, static_cast<float>(hmx), static_cast<float>(hmy), naval_snap_px,
                                 naval_pick, naval_poly, travel_sec, dist_px)
                                 .is_ok();
                    }
                    const Color pc = ok ? Color{118, 240, 152, 255} : Color{236, 98, 86, 255};
                    if (ok) {
                        if (is_water_point_preview && naval_poly.size() >= 2U) {
                            for (std::size_t pi = 0; pi + 1U < naval_poly.size(); ++pi) {
                                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                                app->camera.world_to_screen(naval_poly[pi].first, naval_poly[pi].second, x0, y0);
                                app->camera.world_to_screen(naval_poly[pi + 1U].first, naval_poly[pi + 1U].second, x1, y1);
                                engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                                   ox + x1, oy + kTopBarHeight + y1, pc, 3, 2);
                            }
                        } else if (npreview.size() >= 2U) {
                            float prev_x = sx0_w;
                            float prev_y = sy0_w;
                            const bool keep_cur_start =
                                sa->has_naval_hold_pos ||
                                (sa->move_event_id != engine::simulation::kInvalidEventId);
                            for (std::size_t i = 0; i + 1U < npreview.size(); ++i) {
                                const auto* n0 = ngraph.node(npreview[i]);
                                const auto* n1 = ngraph.node(npreview[i + 1U]);
                                if (n0 == nullptr || n1 == nullptr) continue;
                                const float px0 = (i == 0U && keep_cur_start) ? prev_x : n0->x;
                                const float py0 = (i == 0U && keep_cur_start) ? prev_y : n0->y;
                                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                                app->camera.world_to_screen(px0, py0, x0, y0);
                                app->camera.world_to_screen(n1->x, n1->y, x1, y1);
                                engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                                   ox + x1, oy + kTopBarHeight + y1, pc, 2, 2);
                            }
                        }
                        if (preview_disembark && disembark_pid < app->world.provinces.size()) {
                            float bx0 = sx0_w, by0 = sy0_w;
                            if (!npreview.empty()) {
                                if (const auto* ln = ngraph.node(npreview.back())) {
                                    bx0 = ln->x;
                                    by0 = ln->y;
                                }
                            }
                            const auto& dp = app->world.provinces[disembark_pid];
                            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                            app->camera.world_to_screen(bx0, by0, x0, y0);
                            app->camera.world_to_screen(dp.center_x, dp.center_y, x1, y1);
                            engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                               ox + x1, oy + kTopBarHeight + y1,
                                                               Color{248, 214, 96, 255}, 3, 2);
                            if (final_land_pid < app->world.provinces.size() && final_land_pid != disembark_pid) {
                                const auto& fp = app->world.provinces[final_land_pid];
                                int x2 = 0, y2 = 0;
                                app->camera.world_to_screen(fp.center_x, fp.center_y, x2, y2);
                                engine::military::draw_dashed_line(app->renderer, ox + x1, oy + kTopBarHeight + y1,
                                                                   ox + x2, oy + kTopBarHeight + y2, pc, 3, 2);
                            }
                        }
                    } else if (dst_pid != engine::world::kNoProvince && dst_pid < app->world.provinces.size()) {
                        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                        app->camera.world_to_screen(sx0_w, sy0_w, x0, y0);
                        app->camera.world_to_screen(app->world.provinces[dst_pid].center_x,
                                                    app->world.provinces[dst_pid].center_y, x1, y1);
                        engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                           ox + x1, oy + kTopBarHeight + y1, pc, 2, 3);
                    }
                    int naval_rng_km = 0;
                    bool naval_enemy_in_rng = false;
                    const float naval_rng_px = app->mil.army_bombard_range_px(sa->id);
                    if (naval_rng_px > 1.0f && app->mil_target_mode == MilTargetMode::Move) {
                        float rx_w = static_cast<float>(hmx);
                        float ry_w = static_cast<float>(hmy);
                        bool has_rx = false;
                        if (is_water_point_preview && naval_pick.valid) {
                            rx_w = naval_pick.world_x;
                            ry_w = naval_pick.world_y;
                            has_rx = true;
                        } else if (!npreview.empty()) {
                            if (const auto* ln = ngraph.node(npreview.back())) {
                                rx_w = ln->x;
                                ry_w = ln->y;
                                has_rx = true;
                            }
                        } else if (dst_pid < app->world.provinces.size()) {
                            rx_w = app->world.provinces[dst_pid].center_x;
                            ry_w = app->world.provinces[dst_pid].center_y;
                            has_rx = true;
                        }
                        if (has_rx) {
                            draw_cursor_range_preview(rx_w, ry_w, naval_rng_px, 0, naval_rng_km, naval_enemy_in_rng);
                        }
                    }
                    if (is_water_point_preview && naval_pick.valid) {
                        int tx_s = 0, ty_s = 0;
                        app->camera.world_to_screen(naval_pick.world_x, naval_pick.world_y, tx_s, ty_s);
                        const int cx_s = ox + tx_s;
                        const int cy_s = oy + kTopBarHeight + ty_s;
                        const Color ret_c = ok ? Color{118, 240, 152, 245}
                                               : Color{236, 98, 86, 245};
                        set_color(app->renderer, Color{18, 20, 24, 220});
                        const SDL_Rect bg_r{cx_s - 5, cy_s - 5, 11, 11};
                        SDL_RenderDrawRect(app->renderer, &bg_r);
                        set_color(app->renderer, ret_c);
                        const SDL_Rect out_r{cx_s - 4, cy_s - 4, 9, 9};
                        SDL_RenderDrawRect(app->renderer, &out_r);
                        const SDL_Rect dot_r{cx_s - 1, cy_s - 1, 3, 3};
                        SDL_RenderFillRect(app->renderer, &dot_r);
                    }
                    if (!app->show_main_menu && !app->show_scenario_panel && app->mouse_ly < kCtxBarY) {
                        has_route_tip = true;
                        route_tip_ax = ox + app->mouse_lx;
                        route_tip_ay = oy + app->mouse_ly;
                        const char* dst_name = (dst_pid < app->world.provinces.size())
                                                   ? app->world.provinces[dst_pid].name.c_str()
                                                   : "ALTA MAR";
                        if (preview_disembark) {
                            std::snprintf(route_tip_title, sizeof(route_tip_title), "DESEMBARCO -> %.24s", dst_name);
                        } else if (is_water_point_preview && naval_pick.valid) {
                            std::snprintf(route_tip_title, sizeof(route_tip_title),
                                          "RUMBO LIBRE (ALTA MAR)");
                        } else {
                            std::snprintf(route_tip_title, sizeof(route_tip_title), "RUTA NAVAL -> %.26s", dst_name);
                        }
                        if (ok) {
                            char eta_b[24];
                            format_eta_es(travel_sec, eta_b, sizeof(eta_b));
                            const int dist_km = static_cast<int>(std::lround(
                                static_cast<double>(dist_px) * static_cast<double>(app->mil.config().map_km_per_px)));
                            const int spd_kmh = app->mil.effective_army_speed_kmh(sa->id, sa->location_province);
                            std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                          "ETA: %s | Dist.: %d km (~%d km/h)", eta_b, dist_km, spd_kmh);
                            if (preview_disembark && disembark_pid < app->world.provinces.size()) {
                                const bool port_ok = app->mil.is_harbor_operational_for(
                                    disembark_pid, app->world.provinces[disembark_pid].nation_id);
                                if (final_land_pid < app->world.provinces.size() && final_land_pid != disembark_pid) {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                                  "Playa: %.14s %s -> marcha interior",
                                                  app->world.provinces[disembark_pid].name.c_str(),
                                                  port_ok ? "(Puerto)" : "(Sin puerto)");
                                } else {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2), "%s",
                                                  port_ok ? "Puerto operativo en costa (-50% tiempo anfibio)"
                                                          : "Desembarco directo en playa");
                                }
                                std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                              docked_at_dst ? "Clic izq. para desembarcar ahora"
                                                            : "Clic izq. para zarpar y desembarcar");
                            } else if (dst_pid < app->world.provinces.size() && app->world.provinces[dst_pid].is_coastal) {
                                const bool port_ok = app->mil.is_harbor_operational_for(
                                    dst_pid, app->world.provinces[dst_pid].nation_id);
                                std::snprintf(route_tip_l2, sizeof(route_tip_l2), "%s",
                                              port_ok ? "Puerto operativo en destino (+20% / -50% anfibio)"
                                                      : "Costa sin puerto (desembarco lento en playa)");
                                std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                              naval_enemy_in_rng ? "ENEMIGO EN ALCANCE desde destino | Clic izq."
                                                                 : "Clic izq. para zarpar");
                            } else if (is_water_point_preview && naval_pick.valid) {
                                std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                              "Rumbo directo por aguas abiertas");
                                std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                              naval_enemy_in_rng ? "ENEMIGO EN ALCANCE desde punto | Clic izq."
                                                                 : "Clic izq. para navegar hasta este punto");
                            } else {
                                std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                              "Navegación libre en alta mar");
                                std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                              naval_enemy_in_rng ? "ENEMIGO EN ALCANCE desde destino | Clic izq."
                                                                 : "Clic izq. para zarpar");
                            }
                            if (naval_rng_km > 0) {
                                append_tip_range(route_tip_l1, sizeof(route_tip_l1), naval_rng_km, false, naval_enemy_in_rng);
                            }
                        } else {
                            std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                          preview_disembark ? "Sin costa ni ruta marítima para desembarcar"
                                                            : "Ruta naval no navegable hasta destino");
                            std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                          "Comprueba aguas abiertas, puerto o paso terrestre");
                        }
                    }
                } else if ((app->mil_target_mode == MilTargetMode::Move && sa->domain == engine::military::UnitDomain::Land) ||
                           (app->mil_target_mode != MilTargetMode::AirPatrol &&
                            app->mil_target_mode != MilTargetMode::AirIntercept &&
                            dst_pid != engine::world::kNoProvince && dst_pid < app->world.provinces.size())) {
                    if (app->mil_target_mode == MilTargetMode::Move) {
                        const float road_snap_px = std::clamp(28.0f / std::max(1.0f, smooth_zoom), 8.0f, 28.0f);
                        engine::military::RoadPointPick pick;
                        std::vector<std::pair<float, float>> preview_poly;
                        std::int64_t travel_sec = 0;
                        float dist_px = 0.0f;
                        const bool ok = app->mil.preview_move_to_point(
                            sa->id, static_cast<float>(hmx), static_cast<float>(hmy), road_snap_px,
                            pick, preview_poly, travel_sec, dist_px).is_ok();
                        const std::uint16_t check_pid =
                            (pick.valid && pick.province_id < app->world.provinces.size()) ? pick.province_id : dst_pid;
                        const std::uint8_t dst_nat = (check_pid < app->world.provinces.size())
                            ? app->world.provinces[check_pid].nation_id
                            : engine::world::kNoNation;
                        const bool neutral_trespass = ok && sa->domain == engine::military::UnitDomain::Land &&
                                                      check_pid < app->world.provinces.size() &&
                                                      !app->mil.are_nations_hostile(sa->owner_nation, dst_nat) &&
                                                      !app->mil.can_nation_transit(sa->owner_nation, dst_nat);
                        const Color pc = !ok ? Color{236, 98, 86, 255}
                                             : (neutral_trespass ? Color{242, 146, 68, 255} : Color{136, 224, 132, 255});

                        // Resaltar el tramo exacto entre nodos y el punto imantado sobre la carretera
                        if (pick.valid && pick.on_road &&
                            pick.edge_u < app->world.provinces.size() && pick.edge_v < app->world.provinces.size()) {
                            const auto& eu = app->world.provinces[pick.edge_u];
                            const auto& ev = app->world.provinces[pick.edge_v];
                            int ex0 = 0, ey0 = 0, ex1 = 0, ey1 = 0;
                            app->camera.world_to_screen(eu.center_x, eu.center_y, ex0, ey0);
                            app->camera.world_to_screen(ev.center_x, ev.center_y, ex1, ey1);
                            float ebx = 0.0f, eby = 0.0f;
                            set_color(app->renderer, Color{248, 214, 96, 175});
                            if (app->mil.land_hop_crossing_point(pick.edge_u, pick.edge_v, ebx, eby)) {
                                int ecbx = 0, ecby = 0;
                                app->camera.world_to_screen(ebx, eby, ecbx, ecby);
                                SDL_RenderDrawLine(app->renderer, ox + ex0, oy + kTopBarHeight + ey0,
                                                   ox + ecbx, oy + kTopBarHeight + ecby);
                                SDL_RenderDrawLine(app->renderer, ox + ecbx, oy + kTopBarHeight + ecby,
                                                   ox + ex1, oy + kTopBarHeight + ey1);
                            } else {
                                SDL_RenderDrawLine(app->renderer, ox + ex0, oy + kTopBarHeight + ey0,
                                                   ox + ex1, oy + kTopBarHeight + ey1);
                            }
                        }

                        if (ok && preview_poly.size() >= 2U) {
                            for (std::size_t pi = 0; pi + 1U < preview_poly.size(); ++pi) {
                                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                                app->camera.world_to_screen(preview_poly[pi].first, preview_poly[pi].second, x0, y0);
                                app->camera.world_to_screen(preview_poly[pi + 1U].first, preview_poly[pi + 1U].second, x1, y1);
                                engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                                   ox + x1, oy + kTopBarHeight + y1, pc, 3, 2);
                            }
                        } else {
                            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                            app->camera.world_to_screen(sx0_w, sy0_w, x0, y0);
                            const float fallback_wx = pick.valid ? pick.world_x
                                : (dst_pid < app->world.provinces.size() ? app->world.provinces[dst_pid].center_x : static_cast<float>(hmx));
                            const float fallback_wy = pick.valid ? pick.world_y
                                : (dst_pid < app->world.provinces.size() ? app->world.provinces[dst_pid].center_y : static_cast<float>(hmy));
                            app->camera.world_to_screen(fallback_wx, fallback_wy, x1, y1);
                            engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                               ox + x1, oy + kTopBarHeight + y1, pc, 2, 3);
                        }

                        int move_rng_km = 0;
                        bool move_enemy_in_rng = false;
                        const float move_rng_px = sa_is_balloon
                            ? (app->mil.unit_view_range_km(engine::military::UnitType::ObservationBalloon) / km_per_px)
                            : app->mil.army_bombard_range_px(sa->id);
                        if (move_rng_px > 1.0f) {
                            const float rx_w = pick.valid ? pick.world_x
                                : (dst_pid < app->world.provinces.size() ? app->world.provinces[dst_pid].center_x : static_cast<float>(hmx));
                            const float ry_w = pick.valid ? pick.world_y
                                : (dst_pid < app->world.provinces.size() ? app->world.provinces[dst_pid].center_y : static_cast<float>(hmy));
                            draw_cursor_range_preview(rx_w, ry_w, move_rng_px, sa_is_balloon ? 1 : 0, move_rng_km, move_enemy_in_rng);
                        }

                        if (pick.valid) {
                            int tx_s = 0, ty_s = 0;
                            app->camera.world_to_screen(pick.world_x, pick.world_y, tx_s, ty_s);
                            const int cx_s = ox + tx_s;
                            const int cy_s = oy + kTopBarHeight + ty_s;
                            const Color ret_c = ok ? (pick.on_road ? Color{250, 224, 108, 250} : Color{136, 232, 152, 245})
                                                   : Color{236, 98, 86, 245};
                            set_color(app->renderer, Color{18, 20, 24, 220});
                            const SDL_Rect bg_r{cx_s - 5, cy_s - 5, 11, 11};
                            SDL_RenderDrawRect(app->renderer, &bg_r);
                            set_color(app->renderer, ret_c);
                            const SDL_Rect out_r{cx_s - 4, cy_s - 4, 9, 9};
                            SDL_RenderDrawRect(app->renderer, &out_r);
                            const SDL_Rect dot_r{cx_s - 1, cy_s - 1, 3, 3};
                            SDL_RenderFillRect(app->renderer, &dot_r);
                        }

                        if (!app->show_main_menu && !app->show_scenario_panel && app->mouse_ly < kCtxBarY) {
                            has_route_tip = true;
                            route_tip_ax = ox + app->mouse_lx;
                            route_tip_ay = oy + app->mouse_ly;
                            if (pick.valid && pick.on_road &&
                                pick.edge_u < app->world.provinces.size() && pick.edge_v < app->world.provinces.size()) {
                                std::snprintf(route_tip_title, sizeof(route_tip_title),
                                              "TRAMO: %.12s <-> %.12s (%d%%)",
                                              app->world.provinces[pick.edge_u].name.c_str(),
                                              app->world.provinces[pick.edge_v].name.c_str(),
                                              pick.edge_progress_pct);
                            } else if (check_pid < app->world.provinces.size()) {
                                std::snprintf(route_tip_title, sizeof(route_tip_title), "RUTA -> %.28s",
                                              app->world.provinces[check_pid].name.c_str());
                            } else {
                                std::snprintf(route_tip_title, sizeof(route_tip_title), "EMBARQUE -> ALTA MAR");
                            }
                            if (ok) {
                                char eta_b[24];
                                format_eta_es(travel_sec, eta_b, sizeof(eta_b));
                                const int dist_km = static_cast<int>(std::lround(
                                    static_cast<double>(dist_px) * static_cast<double>(app->mil.config().map_km_per_px)));
                                std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                              "ETA: %s | Dist.: %d km", eta_b, dist_km);
                                if (move_rng_km > 0) {
                                    append_tip_range(route_tip_l1, sizeof(route_tip_l1), move_rng_km, sa_is_balloon, move_enemy_in_rng);
                                }
                                if (sa->domain == engine::military::UnitDomain::Air) {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                                  sa_is_balloon ? "Globo: recon. 300 km + AA (+40%%) (~%d km/h)"
                                                                : "Vuelo directo (~%d km/h)",
                                                  app->mil.effective_army_speed_kmh(sa->id, sa->location_province));
                                } else if (check_pid >= app->world.provinces.size()) {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                                  "Embarque automático hacia convoy naval");
                                } else if (pick.valid && pick.on_road) {
                                    const bool r_u = app->mil.is_railroad_operational_for(pick.edge_u, sa->owner_nation);
                                    const bool r_v = app->mil.is_railroad_operational_for(pick.edge_v, sa->owner_nation);
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2), "%s",
                                                  (r_u && r_v)
                                                      ? "Tramo ferroviario operativo (detención exacta)"
                                                      : "Posición exacta sobre carretera entre nodos");
                                } else if (preview_poly.size() >= 3U) {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                                  "Travesía anfibia (embarque + cruce + desembarco)");
                                } else {
                                    std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                                  "Destino en ciudad nodal (pase cerca de una línea para elegir tramo)");
                                }
                                if (neutral_trespass) {
                                    std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                                  "AVISO: Territorio neutral (activará guerra)");
                                } else if (!sa_is_balloon && move_enemy_in_rng) {
                                    std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                                  "ENEMIGO EN ALCANCE desde destino | Clic izq.");
                                } else if (sa->forced_march) {
                                    std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                                  "Marcha forzada (+50%% vel., -5%% moral/h)");
                                } else {
                                    std::snprintf(route_tip_l3, sizeof(route_tip_l3),
                                                  pick.on_road ? "Clic izq. para detenerse en este tramo exacto"
                                                               : "Clic izq. para ordenar movimiento");
                                }
                            } else {
                                std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                              "Sin ruta terrestre o el ejército ya está en ese punto");
                                std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                              "Elija otro tramo, ciudad o cruce marítimo");
                            }
                        }
                    } else {
                        const auto& dpr = app->world.provinces[dst_pid];
                        if (app->mil_target_mode == MilTargetMode::AttackMove ||
                            app->mil_target_mode == MilTargetMode::AddWaypoint) {
                            const float preview_r_px = sa_is_balloon
                                ? (app->mil.unit_view_range_km(engine::military::UnitType::ObservationBalloon) / km_per_px)
                                : app->mil.army_bombard_range_px(sa->id);
                            int pr_km = 0;
                            bool pr_enemy = false;
                            if (preview_r_px > 1.0f) {
                                draw_cursor_range_preview(dpr.center_x, dpr.center_y, preview_r_px,
                                                          sa_is_balloon ? 1 : 0, pr_km, pr_enemy);
                            }
                            if (pr_km > 0 && !app->show_main_menu && !app->show_scenario_panel && app->mouse_ly < kCtxBarY) {
                                has_route_tip = true;
                                route_tip_ax = ox + app->mouse_lx;
                                route_tip_ay = oy + app->mouse_ly;
                                std::snprintf(route_tip_title, sizeof(route_tip_title),
                                              app->mil_target_mode == MilTargetMode::AttackMove ? "MOV+ATQ -> %.24s" : "ESCALA -> %.24s",
                                              dpr.name.c_str());
                                std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                              "Alcance futuro: ~%d km%s", pr_km, pr_enemy ? " (ENEMIGO EN ALCANCE)" : "");
                                std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                              "Clic izq. para confirmar destino");
                            }
                        }
                        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                        app->camera.world_to_screen(sx0_w, sy0_w, x0, y0);
                        app->camera.world_to_screen(dpr.center_x, dpr.center_y, x1, y1);
                        engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                           ox + x1, oy + kTopBarHeight + y1, Color{240, 140, 72, 255}, 3, 2);
                    }
                }
                if (app->mil_target_mode == MilTargetMode::AirPatrol ||
                    app->mil_target_mode == MilTargetMode::AirIntercept) {
                    const bool is_interc = (app->mil_target_mode == MilTargetMode::AirIntercept);
                    const float px_w = (dst_pid < app->world.provinces.size())
                                           ? app->world.provinces[dst_pid].center_x
                                           : static_cast<float>(hmx);
                    const float py_w = (dst_pid < app->world.provinces.size())
                                           ? app->world.provinces[dst_pid].center_y
                                           : static_cast<float>(hmy);
                    const float p_rad_px = sa_is_balloon
                        ? (app->mil.unit_view_range_km(engine::military::UnitType::ObservationBalloon) / km_per_px)
                        : static_cast<float>(std::max(24, sa->patrol_radius_px));
                    int p_km = 0;
                    bool p_enemy = false;
                    draw_cursor_range_preview(px_w, py_w, p_rad_px, sa_is_balloon ? 1 : 2, p_km, p_enemy);
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(sx0_w, sy0_w, x0, y0);
                    app->camera.world_to_screen(px_w, py_w, x1, y1);
                    const Color pc = sa_is_balloon ? Color{96, 212, 236, 255}
                                   : (is_interc ? Color{246, 204, 96, 255} : Color{118, 224, 192, 255});
                    engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                       ox + x1, oy + kTopBarHeight + y1, pc, 3, 2);
                    if (!app->show_main_menu && !app->show_scenario_panel && app->mouse_ly < kCtxBarY) {
                        has_route_tip = true;
                        route_tip_ax = ox + app->mouse_lx;
                        route_tip_ay = oy + app->mouse_ly;
                        const char* zname = (dst_pid < app->world.provinces.size())
                                                ? app->world.provinces[dst_pid].name.c_str()
                                                : "ZONA AÉREA";
                        std::snprintf(route_tip_title, sizeof(route_tip_title), "%s -> %.22s",
                                      sa_is_balloon ? "RECON. GLOBO" : (is_interc ? "INTERCEPTAR" : "PATRULLA AÉREA"),
                                      zname);
                        std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                      "Radio de cobertura: ~%d km%s", p_km, p_enemy ? " (HOSTIL EN ZONA)" : "");
                        std::snprintf(route_tip_l2, sizeof(route_tip_l2),
                                      sa_is_balloon ? "Vigilancia continua 300 km + defensa AA"
                                                    : (is_interc ? "Interceptación automática de escuadrones"
                                                                 : "Barridos autónomos y bombardeo en radio"));
                        std::snprintf(route_tip_l3, sizeof(route_tip_l3), "Clic izq. para fijar zona");
                    }
                }
                if (app->mil_target_mode == MilTargetMode::RangedAttack) {
                    const float range_px = app->mil.army_bombard_range_px(sa->id);
                    float tx_w = static_cast<float>(hmx);
                    float ty_w = static_cast<float>(hmy);
                    const char* tgt_lbl = (dst_pid < app->world.provinces.size())
                                              ? app->world.provinces[dst_pid].name.c_str()
                                              : "OBJETIVO";
                    if (app->filter_armies) {
                        std::vector<int> p_slot(app->world.provinces.size(), 0);
                        std::vector<int> n_slot(ngraph.nodes().size(), 0);
                        int best_d2 = 20 * 20;
                        for (const auto& ea : app->mil.armies()) {
                            if (!ea.is_alive()) continue;
                            if (ea.domain != engine::military::UnitDomain::Naval &&
                                ea.location_province >= app->world.provinces.size()) {
                                continue;
                            }
                            int epx = 0, epy = 0;
                            compute_army_screen_pos(*app, ea, p_slot, n_slot, sim_now, epx, epy);
                            if (!app->mil.are_nations_hostile(sa->owner_nation, ea.owner_nation)) continue;
                            if (app->mouse_lx >= epx - 3 && app->mouse_lx <= epx + 36 &&
                                app->mouse_ly >= epy - 3 && app->mouse_ly <= epy + 26) {
                                const int cx_e = epx + 12;
                                const int cy_e = epy + 12;
                                const int d2 = (app->mouse_lx - cx_e) * (app->mouse_lx - cx_e) +
                                               (app->mouse_ly - cy_e) * (app->mouse_ly - cy_e);
                                if (d2 <= best_d2) {
                                    best_d2 = d2;
                                    app->mil.army_world_position(ea, sim_now, tx_w, ty_w);
                                    tgt_lbl = ea.name.c_str();
                                }
                            }
                        }
                    }
                    const float dx = tx_w - sx0_w;
                    const float dy = ty_w - sy0_w;
                    const float dist_px = std::sqrt(dx * dx + dy * dy);
                    const bool in_range = (range_px > 0.0f && dist_px <= range_px + 0.5f);
                    const Color aim_c = in_range ? Color{246, 118, 62, 255} : Color{228, 76, 68, 255};
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    app->camera.world_to_screen(sx0_w, sy0_w, x0, y0);
                    app->camera.world_to_screen(tx_w, ty_w, x1, y1);
                    engine::military::draw_dashed_line(app->renderer, ox + x0, oy + kTopBarHeight + y0,
                                                       ox + x1, oy + kTopBarHeight + y1, aim_c, 3, 2);
                    const SDL_Rect ret_rc{ox + x1 - 5, oy + kTopBarHeight + y1 - 5, 10, 10};
                    set_color(app->renderer, aim_c);
                    SDL_RenderDrawRect(app->renderer, &ret_rc);
                    if (!app->show_main_menu && !app->show_scenario_panel && app->mouse_ly < kCtxBarY) {
                        has_route_tip = true;
                        route_tip_ax = ox + app->mouse_lx;
                        route_tip_ay = oy + app->mouse_ly;
                        const int d_km = static_cast<int>(std::lround(
                            static_cast<double>(dist_px) * static_cast<double>(app->mil.config().map_km_per_px)));
                        const int r_km = static_cast<int>(std::lround(
                            static_cast<double>(range_px) * static_cast<double>(app->mil.config().map_km_per_px)));
                        std::snprintf(route_tip_title, sizeof(route_tip_title), "BOMBARDEO -> %.24s", tgt_lbl);
                        std::snprintf(route_tip_l1, sizeof(route_tip_l1), "Distancia: %d km | Alcance: %d km", d_km, r_km);
                        if (range_px <= 0.0f) {
                            std::snprintf(route_tip_l2, sizeof(route_tip_l2), "Sin unidades de fuego a distancia");
                        } else if (in_range) {
                            std::snprintf(route_tip_l2, sizeof(route_tip_l2), "EN ALCANCE: fuego continuo cada 1h");
                            std::snprintf(route_tip_l3, sizeof(route_tip_l3), "Clic izq. para iniciar bombardeo");
                        } else {
                            std::snprintf(route_tip_l2, sizeof(route_tip_l2), "FUERA DE ALCANCE: acércate al objetivo");
                        }
                    }
                }
            }
        }
        // 2b. Indicador visual de provincias elegibles al desplegar un general
        if (app->mil_target_mode == MilTargetMode::DeployGeneral &&
            app->pending_deploy_general_id != engine::military::kInvalidGeneralId) {
            const std::uint8_t pnat_g = active_player_nation(*app);
            const auto* gspec = engine::military::find_general_spec(app->pending_deploy_general_id);
            if (pnat_g < app->world.nations.size() && gspec != nullptr) {
                SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
                for (std::uint16_t ppid : app->world.nations[pnat_g].provinces) {
                    if (ppid >= app->world.provinces.size()) continue;
                    const auto& pr = app->world.provinces[ppid];
                    if (!engine::runtime::world_bbox_visible(
                            pr.center_x - 20.0f, pr.center_y - 20.0f,
                            pr.center_x + 20.0f, pr.center_y + 20.0f, vis_world, 8.0f)) {
                        continue;
                    }
                    const bool can_dep = app->mil.can_deploy_general(
                        pnat_g, app->pending_deploy_general_id, ppid, nullptr);
                    int sx = 0, sy = 0;
                    app->camera.world_to_screen(pr.center_x, pr.center_y, sx, sy);
                    const Color rc = can_dep ? Color{112, 228, 136, 225} : Color{216, 98, 86, 135};
                    set_color(app->renderer, rc);
                    const SDL_Rect r1{ox + sx - 9, oy + kTopBarHeight + sy - 9, 18, 18};
                    SDL_RenderDrawRect(app->renderer, &r1);
                    if (can_dep) {
                        const SDL_Rect r2{ox + sx - 7, oy + kTopBarHeight + sy - 7, 14, 14};
                        SDL_RenderDrawRect(app->renderer, &r2);
                    }
                }
                SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);

                if (!app->show_main_menu && !app->show_scenario_panel &&
                    app->mouse_ly >= kTopBarHeight && app->mouse_ly < kCtxBarY) {
                    const std::uint16_t hpid = app->render_opts.hovered_province;
                    has_route_tip = true;
                    route_tip_ax = ox + app->mouse_lx;
                    route_tip_ay = oy + app->mouse_ly;
                    std::snprintf(route_tip_title, sizeof(route_tip_title), "DESPLEGAR: %.28s", gspec->name);
                    if (hpid < app->world.provinces.size()) {
                        const char* reason = nullptr;
                        const bool ok = app->mil.can_deploy_general(
                            pnat_g, app->pending_deploy_general_id, hpid, &reason);
                        const auto* ps = app->pm.province_state(hpid);
                        const int mor = (ps != nullptr) ? ps->morale : 80;
                        std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                      "%s (Moral %d%%)", app->world.provinces[hpid].name.c_str(), mor);
                        std::snprintf(route_tip_l2, sizeof(route_tip_l2), "%s",
                                      ok ? "APTO: movilización de 2 horas hasta el frente"
                                         : (reason != nullptr ? reason : "No cumple requisitos de despliegue"));
                        std::snprintf(route_tip_l3, sizeof(route_tip_l3), "%s",
                                      ok ? "Clic izq. para iniciar despliegue | ESC cancelar"
                                         : "Elige una provincia resaltada en verde | ESC cancelar");
                    } else {
                        std::snprintf(route_tip_l1, sizeof(route_tip_l1),
                                      "Selecciona una provincia resaltada en verde");
                        std::snprintf(route_tip_l2, sizeof(route_tip_l2), "%s",
                                      gspec->specialty == engine::military::GeneralSpecialty::Naval
                                          ? "Almirantes: requieren provincia costera propia con flota libre"
                                          : "Generales: requieren provincia propia con moral >= 65%");
                        std::snprintf(route_tip_l3, sizeof(route_tip_l3), "ESC o clic derecho para cancelar");
                    }
                }
            }
        }

        // 2b. Capa opcional de moral provincial y selección múltiple (con frustum culling)
        if (app->filter_moral || !app->multi_sel_provs.empty()) {
            const std::uint8_t pnat = active_player_nation(*app);
            for (const auto& wp : app->world.provinces) {
                if (!engine::runtime::world_bbox_visible(
                        wp.center_x - 16.0f, wp.center_y - 16.0f,
                        wp.center_x + 16.0f, wp.center_y + 16.0f, vis_world, 8.0f)) {
                    continue;
                }
                int mx = 0, my = 0;
                app->camera.world_to_screen(wp.center_x, wp.center_y, mx, my);
                const int sx = ox + mx;
                const int sy = oy + kTopBarHeight + my;
                if (sx < ox - 16 || sx > ox + kLogicalWidth + 16 ||
                    sy < oy + kTopBarHeight - 16 || sy > oy + kTopBarHeight + kMapViewHeight + 16) continue;
                if (is_any_prov_multi_selected(*app, wp.id)) {
                    const SDL_Rect ring{sx - 9, sy - 9, 18, 18};
                    set_color(app->renderer, engine::runtime::hud::kBrass);
                    SDL_RenderDrawRect(app->renderer, &ring);
                }
                if (app->filter_moral) {
                    const auto* ps = app->pm.province_state(wp.id);
                    const bool is_own = (wp.nation_id == pnat) || is_devtools_enabled();
                    if (ps != nullptr && (is_own || (fog_prov_is_visible(*app, wp.id, 2U) && zoom >= 2))) {
                        const int mor = std::clamp(ps->morale, 0, 100);
                        const Color mc = (mor >= 70) ? engine::runtime::hud::kGood
                                       : (mor >= 40) ? engine::runtime::hud::kWarn
                                                     : engine::runtime::hud::kBad;
                        if (zoom >= 2 || is_own) {
                            char mb[12];
                            std::snprintf(mb, sizeof(mb), "%d%%", mor);
                            engine::runtime::hud::fill_rc(app->renderer, sx - 11, sy + 7, 22, 9, Color{12, 18, 22, 220});
                            engine::runtime::hud::draw_rc(app->renderer, sx - 11, sy + 7, 22, 9, mc);
                            engine::runtime::hud::draw_text(app->renderer, sx - 9, sy + 8, mb, mc, 20);
                        } else {
                            engine::runtime::hud::fill_rc(app->renderer, sx - 2, sy + 6, 5, 5, mc);
                        }
                    }
                }
            }
        }

        // 3. Renderizado jerárquico de ejércitos según LOD (0..4) por lotes (batching):
        // misma imagen que el dibujo inmediato histórico, pero cada ficha aporta
        // operaciones a UnitRenderBatch y todo se vuelca en unas pocas llamadas.
        if (app->filter_armies) {
        if (!app->unit_sprite_atlas.ready() && app->renderer != nullptr && !app->world.nations.empty()) {
            rebuild_unit_sprite_atlas(*app);
        }
        app->unit_batch.bind_textures(app->unit_sprite_atlas.texture(),
                                      app->micro_badge_atlas.mini_flag_texture(),
                                      app->micro_badge_atlas.unit_icon_texture(),
                                      app->micro_badge_atlas.glyph_texture());
        if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
            for (const auto& cl : app->lod4_clusters) {
                if (cl.center_x < -40 || cl.center_x > kLogicalWidth + 40 ||
                    cl.center_y < kTopBarHeight - 40 || cl.center_y > kTopBarHeight + kMapViewHeight + 40) {
                    continue;
                }
                Color nat_col{96, 128, 160, 255};
                if (cl.owner_nation < app->world.nations.size()) {
                    nat_col = app->world.nations[cl.owner_nation].color;
                }
                const bool is_cluster = (cl.army_ids.size() > 1U);
                const int box_sz = is_cluster ? 18 : 16;
                const int bx = ox + cl.center_x - box_sz / 2;
                const int by = oy + cl.center_y - box_sz / 2;
                if (is_cluster) {
                    app->unit_batch.push_rect(static_cast<float>(bx + 2), static_cast<float>(by + 2),
                                              static_cast<float>(box_sz), static_cast<float>(box_sz),
                                              Color{14, 18, 22, 220});
                }
                batch_strategic_badge(*app, cl.strongest_type, nat_col, bx, by, box_sz,
                                      cl.any_selected, cl.any_forced_march, is_cluster);
                if (cl.any_combat) {
                    app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                              3.0f, 3.0f, Color{240, 74, 62, 255});
                } else if (cl.any_forced_march) {
                    app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                              3.0f, 3.0f, Color{248, 194, 68, 255});
                } else if (cl.any_moving) {
                    app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 4), static_cast<float>(by + 1),
                                              3.0f, 3.0f, Color{108, 212, 240, 255});
                }
                char qbuf[24];
                if (cl.total_embarked > 0) {
                    std::snprintf(qbuf, sizeof(qbuf), "%d+%d", cl.total_units, cl.total_embarked);
                } else {
                    std::snprintf(qbuf, sizeof(qbuf), "%d", cl.total_units);
                }
                const int qw = static_cast<int>(std::strlen(qbuf)) * 6 + 3;
                app->unit_batch.push_rect(static_cast<float>(bx + box_sz - 1),
                                          static_cast<float>(by + box_sz - 9),
                                          static_cast<float>(qw), 9.0f,
                                          cl.any_selected ? Color{44, 38, 20, 225} : Color{16, 20, 26, 205});
                batch_push_text(*app, bx + box_sz + 1, by + box_sz - 8, qbuf,
                                cl.any_selected ? kTextBrass : kTextCream, 1);
            }
        } else {
        // Pasada única de visibles (compartida con la reserva de etiquetas);
        // las coordenadas guardadas son relativas al viewport del mapa.
        if (app->placements_frame != app->frame_index) build_army_placements(*app);
        const std::uint8_t pnat_badge = active_player_nation(*app);
        const auto& dip_badge = app->ai.diplomacy();
        const auto* player_col_badge = app->victory.nation_coalition(pnat_badge);
        for (const auto& pl : app->scratch_placements) {
            const auto& a = *pl.army;
            if (!pl.draw_valid) continue;
            bool army_identified = pl.identified;
            const bool is_moving = pl.moving;
            if (!engine::runtime::world_bbox_visible(pl.wx - 28.0f, pl.wy - 28.0f, pl.wx + 28.0f, pl.wy + 28.0f, vis_world, 12.0f)) {
                continue;
            }
            const int sx = pl.sx;
            const int sy = pl.sy;
            const bool road_pin = pl.road_pin;
            const int px = ox + pl.px;
            const int py = oy + kTopBarHeight + pl.py;
            if (road_pin) {
                const int pin_x = ox + sx;
                const int pin_y = oy + kTopBarHeight + sy;
                app->unit_batch.push_rect(static_cast<float>(pin_x), static_cast<float>(pin_y - 4),
                                          1.0f, 5.0f, Color{20, 22, 26, 220});
                app->unit_batch.push_rect(static_cast<float>(pin_x - 2), static_cast<float>(pin_y - 2),
                                          5.0f, 5.0f, Color{20, 22, 26, 220});
                app->unit_batch.push_rect(static_cast<float>(pin_x - 1), static_cast<float>(pin_y - 1),
                                          3.0f, 3.0f,
                                          is_moving ? Color{136, 224, 132, 245} : Color{246, 214, 108, 245});
            }

            Color nat_col{96, 128, 160, 255};
            if (a.owner_nation < app->world.nations.size()) {
                nat_col = app->world.nations[a.owner_nation].color;
            }
            const bool is_sel = (a.id == app->selected_army_id) || is_any_army_multi_selected(*app, a.id);
            const engine::military::UnitType lead = engine::runtime::strongest_unit_type(a);
            const bool carrying = a.is_carrying_troops();
            const bool is_landing = (a.amphibious_state == engine::military::AmphibiousState::Landing ||
                                     a.amphibious_state == engine::military::AmphibiousState::PreparingLanding);

            int box_x = px;
            int box_y = py;
            int box_sz = 24;
            if (cur_lod == engine::runtime::LodLevel::Lod3_Far) {
                box_x = px + 3;
                box_y = py + 3;
                box_sz = 18;
                batch_strategic_badge(*app, lead, nat_col, box_x, box_y, box_sz, is_sel, a.forced_march, false);
            } else if (cur_lod == engine::runtime::LodLevel::Lod2_Medium) {
                box_x = px + 3;
                box_y = py + 3;
                box_sz = 18;
                batch_draw_counter(*app, lead, a.owner_nation, nat_col, box_x, box_y, box_sz, is_sel, a.forced_march);
            } else {
                // LOD 1 (Cercano) y LOD 0 (Muy cercano / Táctico): sprite 24x24 completo cacheado
                if (army_identified && cur_lod == engine::runtime::LodLevel::Lod0_VeryClose && a.units.size() > 1U) {
                    // Flancos tácticos con sub-sprites 14x14 para composiciones heterogéneas
                    struct SubRank { engine::military::UnitType type; int rank; int qty; };
                    std::array<SubRank, 4> subs{};
                    std::size_t n_sub = 0U;
                    for (const auto& ug : a.units) {
                        if (ug.quantity <= 0 || ug.type == lead) continue;
                        bool dup = false;
                        for (std::size_t k = 0U; k < n_sub; ++k) {
                            if (subs[k].type == ug.type) { dup = true; break; }
                        }
                        if (!dup && n_sub < subs.size()) {
                            subs[n_sub++] = SubRank{ug.type, engine::runtime::unit_power_rank(ug.type), ug.quantity};
                        }
                    }
                    std::sort(subs.begin(), subs.begin() + static_cast<std::ptrdiff_t>(n_sub),
                              [](const SubRank& l, const SubRank& r) {
                                  if (l.rank != r.rank) return l.rank > r.rank;
                                  return l.qty > r.qty;
                              });
                    for (std::size_t si = 0U; si < n_sub && si < 2U; ++si) {
                        const int fx = (si == 0U) ? (px - 14) : (px + 24);
                        const int fy = (si == 0U) ? (py + 9) : (py + 1);
                        batch_draw_counter(*app, subs[si].type, a.owner_nation, nat_col,
                                           fx, fy, 14, false, false);
                    }
                }
                batch_draw_counter(*app, lead, a.owner_nation, nat_col,
                                   px, py, 24, is_sel, a.forced_march);
            }

            if (army_identified && carrying) {
                app->unit_batch.push_rect(static_cast<float>(box_x + 2),
                                          static_cast<float>(box_y + box_sz - 2),
                                          static_cast<float>(std::max(6, box_sz - 4)), 2.0f,
                                          is_landing ? Color{244, 178, 66, 255} : Color{118, 224, 128, 255});
            }

            // Micro-barras de moral y salud solo cuando el ejército está identificado (niebla de guerra).
            if (army_identified &&
                (cur_lod == engine::runtime::LodLevel::Lod1_Close ||
                 cur_lod == engine::runtime::LodLevel::Lod0_VeryClose)) {
                const int m_w = std::clamp((a.morale * box_sz) / 100, 1, box_sz);
                const Color m_col = (a.morale >= 65) ? Color{116, 212, 130, 235}
                                  : (a.morale >= 35) ? Color{242, 192, 86, 235}
                                                     : Color{236, 98, 84, 235};
                app->unit_batch.push_rect(static_cast<float>(box_x), static_cast<float>(box_y + box_sz + 1),
                                          static_cast<float>(box_sz), 2.0f, Color{12, 16, 20, 220});
                app->unit_batch.push_rect(static_cast<float>(box_x), static_cast<float>(box_y + box_sz + 1),
                                          static_cast<float>(m_w), 2.0f, m_col);

                if (cur_lod == engine::runtime::LodLevel::Lod0_VeryClose) {
                    std::int64_t hp_cur = 0;
                    std::int64_t hp_max = 0;
                    for (const auto& ug : a.units) {
                        if (ug.quantity <= 0) continue;
                        hp_cur += ug.hp_total;
                        hp_max += static_cast<std::int64_t>(ug.quantity) *
                                  static_cast<std::int64_t>(app->mil.config().units[static_cast<std::size_t>(ug.type)].max_hp);
                    }
                    const int hp_pct = (hp_max > 0)
                                           ? static_cast<int>(std::clamp((hp_cur * 100LL) / hp_max, 0LL, 100LL))
                                           : 100;
                    const int h_w = std::clamp((hp_pct * box_sz) / 100, 1, box_sz);
                    app->unit_batch.push_rect(static_cast<float>(box_x), static_cast<float>(box_y + box_sz + 4),
                                              static_cast<float>(box_sz), 2.0f, Color{12, 16, 20, 220});
                    app->unit_batch.push_rect(static_cast<float>(box_x), static_cast<float>(box_y + box_sz + 4),
                                              static_cast<float>(h_w), 2.0f, Color{108, 206, 228, 235});
                }
            }

            // Indicador de estado (combate / bombardeo / Delay / marcha forzada / movimiento / bajo suministro)
            const int dot_x = box_x + box_sz - 4;
            const int dot_y = box_y + 1;
            if (a.state == engine::military::OperationalState::InCombat) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{240, 74, 62, 255});
            } else if (a.bombard_active) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{242, 108, 56, 255});
            } else if (army_identified && a.delay_event_id != engine::simulation::kInvalidEventId && a.delay_until_time > sim_now) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{236, 176, 64, 255});
            } else if (army_identified && a.forced_march) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{248, 194, 68, 255});
            } else if (a.state == engine::military::OperationalState::InTransit) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{108, 212, 240, 255});
            } else if (army_identified && (a.state == engine::military::OperationalState::Retreating ||
                       a.state == engine::military::OperationalState::LowSupply ||
                       is_landing)) {
                app->unit_batch.push_rect(static_cast<float>(dot_x), static_cast<float>(dot_y),
                                          3.0f, 3.0f, Color{242, 168, 64, 255});
            }

            // Etiqueta de composición y salud estilo Supremacy 1914 con color diplomático y bandera 10x7 integrada
            const bool is_own_army = (a.owner_nation == pnat_badge);
            const auto* army_col_badge = (!is_own_army) ? app->victory.nation_coalition(a.owner_nation) : nullptr;
            const bool is_ally_army = !is_own_army && (
                dip_badge.are_allied(pnat_badge, a.owner_nation) ||
                dip_badge.shares_vision(pnat_badge, a.owner_nation) ||
                (player_col_badge != nullptr && player_col_badge == army_col_badge));
            const bool is_enemy_army = !is_own_army && !is_ally_army &&
                                       dip_badge.is_at_war(pnat_badge, a.owner_nation);
            constexpr int kFlagSlotW = 12; // 10 px bandera + 1 px separador + 1 px margen interno
            if (!army_identified) {
                const int bw = 24 + kFlagSlotW;
                const int bh = 13;
                const int bx_sh = box_x + (box_sz - bw) / 2;
                const int by_sh = std::max(oy + kTopBarHeight + 2, box_y - bh - 3);
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 1), static_cast<float>(by_sh + 1),
                                          static_cast<float>(bw), static_cast<float>(bh), Color{0, 0, 0, 125});
                const Color unk_bg = is_enemy_army ? Color{96, 24, 24, 242}
                                   : (is_ally_army ? Color{20, 62, 36, 242}
                                                   : Color{42, 48, 54, 242});
                const Color unk_bd = is_sel ? Color{218, 184, 98, 255}
                                   : (is_enemy_army ? Color{186, 86, 78, 255}
                                   : (is_ally_army ? Color{70, 152, 96, 255}
                                                   : Color{92, 104, 114, 255}));
                const Color unk_ink = Color{240, 236, 224, 245};
                app->unit_batch.push_rect(static_cast<float>(bx_sh), static_cast<float>(by_sh),
                                          static_cast<float>(bw), static_cast<float>(bh), unk_bg);
                app->unit_batch.push_outline(static_cast<float>(bx_sh), static_cast<float>(by_sh),
                                             static_cast<float>(bw), static_cast<float>(bh), unk_bd);
                // Bandera nacional miniatura 10x7 en el borde izquierdo interior
                batch_push_flag(*app, a.owner_nation, bx_sh + 2, by_sh + 3, true);
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 12), static_cast<float>(by_sh + 1),
                                          1.0f, static_cast<float>(bh - 2), Color{18, 22, 24, 230});
                batch_push_icon(*app, lead, bx_sh + kFlagSlotW + 2, by_sh + 3, unk_ink, 1);
                batch_push_text(*app, bx_sh + kFlagSlotW + 13, by_sh + 3, "?", unk_ink, 1);
            } else {
                struct BadgePart {
                    engine::military::UnitType type;
                    int rank;
                    int qty;
                };
                std::array<BadgePart, 3> parts{};
                std::size_t n_parts = 0U;
                if (cur_lod == engine::runtime::LodLevel::Lod0_VeryClose ||
                    cur_lod == engine::runtime::LodLevel::Lod1_Close) {
                    std::array<BadgePart, 13> all_p{};
                    std::size_t n_all = 0U;
                    for (const auto& ug : a.units) {
                        if (ug.quantity <= 0) continue;
                        bool merged = false;
                        for (std::size_t k = 0U; k < n_all; ++k) {
                            if (all_p[k].type == ug.type) {
                                all_p[k].qty += ug.quantity;
                                merged = true;
                                break;
                            }
                        }
                        if (!merged && n_all < all_p.size()) {
                            all_p[n_all++] = BadgePart{ug.type, engine::runtime::unit_power_rank(ug.type), ug.quantity};
                        }
                    }
                    std::sort(all_p.begin(), all_p.begin() + static_cast<std::ptrdiff_t>(n_all),
                              [](const BadgePart& l, const BadgePart& r) {
                                  if (l.rank != r.rank) return l.rank > r.rank;
                                  return l.qty > r.qty;
                              });
                    const std::size_t max_show = (cur_lod == engine::runtime::LodLevel::Lod0_VeryClose) ? 3U : 2U;
                    n_parts = std::min(n_all, max_show);
                    for (std::size_t k = 0U; k < n_parts; ++k) parts[k] = all_p[k];
                }
                if (n_parts == 0U) {
                    parts[0] = BadgePart{lead, 0, a.total_quantity()};
                    n_parts = 1U;
                }

                // Calcular ancho total del globito de composición incluyendo la bandera 10x7 izquierda
                int content_w = 0;
                std::array<char, 16> qtxts[3]{};
                std::array<int, 3> qw_arr{};
                for (std::size_t k = 0U; k < n_parts; ++k) {
                    if (k == 0U && n_parts == 1U && carrying) {
                        std::snprintf(qtxts[k].data(), qtxts[k].size(), "%d+", parts[k].qty);
                    } else {
                        std::snprintf(qtxts[k].data(), qtxts[k].size(), "%d", parts[k].qty);
                    }
                    qw_arr[k] = 9 + static_cast<int>(std::strlen(qtxts[k].data())) * 6;
                    content_w += qw_arr[k] + (k > 0U ? 3 : 0);
                }
                const int bw = std::max(26 + kFlagSlotW, content_w + 6 + kFlagSlotW);
                const int bh = 16; // 3px barra moral/HP + 1px separador + 12px bandera/iconos/conteo
                const int bx_sh = box_x + (box_sz - bw) / 2;
                const int by_sh = std::max(oy + kTopBarHeight + 2, box_y - bh - 3);

                // Sombra proyectada y piquito inferior hacia la unidad
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 1), static_cast<float>(by_sh + 1),
                                          static_cast<float>(bw), static_cast<float>(bh), Color{0, 0, 0, 125});
                app->unit_batch.push_rect(static_cast<float>(box_x + box_sz / 2 - 2),
                                          static_cast<float>(by_sh + bh), 4.0f, 2.0f,
                                          is_sel ? kTextBrass : Color{28, 32, 34, 240});

                // Paleta diplomática de alto contraste (>7:1): propio crema, aliado verde, enemigo rojo, neutral pizarra
                const Color card_bg = is_own_army   ? Color{235, 231, 216, 248}
                                    : is_ally_army  ? Color{30, 92, 54, 248}
                                    : is_enemy_army ? Color{140, 35, 35, 248}
                                                    : Color{59, 68, 75, 246};
                const Color card_bd = is_sel        ? Color{218, 184, 98, 255}
                                    : is_own_army   ? Color{36, 42, 42, 255}
                                    : is_ally_army  ? Color{92, 214, 130, 255}
                                    : is_enemy_army ? Color{242, 118, 107, 255}
                                                    : Color{124, 138, 148, 255};
                const Color ink_col = is_own_army   ? Color{24, 28, 30, 255}
                                    : is_ally_army  ? Color{244, 247, 242, 255}
                                    : is_enemy_army ? Color{253, 244, 242, 255}
                                                    : Color{236, 232, 220, 255};
                app->unit_batch.push_rect(static_cast<float>(bx_sh), static_cast<float>(by_sh),
                                          static_cast<float>(bw), static_cast<float>(bh), card_bg);
                app->unit_batch.push_outline(static_cast<float>(bx_sh), static_cast<float>(by_sh),
                                             static_cast<float>(bw), static_cast<float>(bh), card_bd);

                // Barra de moral/salud integrada en la parte superior del globito
                const int bar_full = std::max(1, bw - 4);
                const int bar_w = std::clamp((a.morale * bar_full) / 100, 1, bar_full);
                const Color m_col = (a.morale >= 65) ? Color{86, 176, 92, 255}
                                  : (a.morale >= 35) ? Color{226, 168, 52, 255}
                                                     : Color{214, 72, 62, 255};
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 2), static_cast<float>(by_sh + 2),
                                          static_cast<float>(bar_full), 2.0f, Color{24, 28, 28, 220});
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 2), static_cast<float>(by_sh + 2),
                                          static_cast<float>(bar_w), 2.0f, m_col);

                // Bandera nacional miniatura 10x7 en el borde izquierdo interior + separador vertical
                batch_push_flag(*app, a.owner_nation, bx_sh + 2, by_sh + 6, false);
                app->unit_batch.push_rect(static_cast<float>(bx_sh + 12), static_cast<float>(by_sh + 5),
                                          1.0f, static_cast<float>(bh - 6), Color{18, 22, 24, 220});

                // Iconos (desde micro-atlas VRAM) + conteo exacto por tipo
                int cx = bx_sh + kFlagSlotW + 2;
                for (std::size_t k = 0U; k < n_parts; ++k) {
                    batch_push_icon(*app, parts[k].type, cx, by_sh + 6, ink_col, 1);
                    batch_push_text(*app, cx + 9, by_sh + 6, qtxts[k].data(), ink_col, 1);
                    cx += qw_arr[k] + 3;
                }

                // Escudo de comandante sobre la ficha (estilo Supremacy 1914) respetando niebla de guerra
                if (a.general_id != engine::military::kInvalidGeneralId) {
                    if (const auto* gspec = engine::military::find_general_spec(a.general_id)) {
                        // El retrato es inmediato: volcamos el lote para que quede sobre la ficha.
                        app->unit_batch.flush(app->renderer);
                        if (cur_lod == engine::runtime::LodLevel::Lod0_VeryClose ||
                            cur_lod == engine::runtime::LodLevel::Lod1_Close ||
                            cur_lod == engine::runtime::LodLevel::Lod2_Medium) {
                            const int gsz = 16;
                            const int gx = bx_sh + (bw - gsz) / 2;
                            const int gy = std::max(oy + kTopBarHeight + 2, by_sh - gsz - 1);
                            engine::runtime::draw_general_portrait_pixel(
                                app->renderer, gx, gy, gsz, *gspec, 218U, 184U, 98U);
                            const auto* gs_map = app->mil.find_general_state(a.owner_nation, a.general_id);
                            if (gs_map != nullptr && gs_map->level > 1) {
                                char lv_s[8];
                                std::snprintf(lv_s, sizeof(lv_s), "%d", gs_map->level);
                                const SDL_Rect lbg{gx + gsz - 6, gy + gsz - 7, 7, 7};
                                set_color(app->renderer, Color{20, 24, 28, 235});
                                SDL_RenderFillRect(app->renderer, &lbg);
                                draw_bitmap_text(app->renderer, gx + gsz - 5, gy + gsz - 7, lv_s, kTextBrass, 1);
                            }
                        } else {
                            // En LOD 3 lejano, solo una insignia dorada discreta para mantener mapa limpio
                            const int gx = bx_sh + bw / 2 - 3;
                            const int gy = std::max(oy + kTopBarHeight + 2, by_sh - 7);
                            const SDL_Rect gpip{gx, gy, 6, 6};
                            set_color(app->renderer, Color{218, 184, 98, 240});
                            SDL_RenderFillRect(app->renderer, &gpip);
                            set_color(app->renderer, Color{28, 24, 16, 255});
                            SDL_RenderDrawRect(app->renderer, &gpip);
                        }
                    }
                }
            }
        }
        }
        }
        // Volcado del lote de unidades antes de los efectos inmediatos (3b).
        app->unit_batch.flush(app->renderer);
        // 3b. Trazadores parabólicos y ráfagas de impacto de artillería/combate a distancia
        if (!app->bombard_fx.empty()) {
            const std::uint32_t now_ms_fx = SDL_GetTicks();
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
            for (const auto& fx : app->bombard_fx) {
                const float t = std::clamp(
                    static_cast<float>(static_cast<std::uint32_t>(now_ms_fx - fx.start_ms)) /
                        static_cast<float>(std::max<std::uint32_t>(1U, fx.duration_ms)),
                    0.0f, 1.0f);
                int sx0 = 0, sy0 = 0, tx0 = 0, ty0 = 0;
                app->camera.world_to_screen(fx.sx, fx.sy, sx0, sy0);
                app->camera.world_to_screen(fx.tx, fx.ty, tx0, ty0);
                const int vx0 = ox + sx0;
                const int vy0 = oy + kTopBarHeight + sy0;
                const int vx1 = ox + tx0;
                const int vy1 = oy + kTopBarHeight + ty0;

                if (t < 0.25f) {
                    const std::uint8_t ma = static_cast<std::uint8_t>(255.0f * (1.0f - t / 0.25f));
                    set_color(app->renderer, Color{255, 224, 128, ma});
                    const SDL_Rect mflash{vx0 - 3, vy0 - 3, 6, 6};
                    SDL_RenderFillRect(app->renderer, &mflash);
                }
                if (!fx.is_air && t < 0.72f) {
                    const float u = t / 0.72f;
                    const float ddx = static_cast<float>(vx1 - vx0);
                    const float ddy = static_cast<float>(vy1 - vy0);
                    const float scr_dist = std::sqrt(ddx * ddx + ddy * ddy);
                    const float arc_h = std::min(46.0f, scr_dist * 0.28f);
                    const int px_f = vx0 + static_cast<int>(ddx * u);
                    const int py_f = vy0 + static_cast<int>(ddy * u - 4.0f * u * (1.0f - u) * arc_h);
                    const float u_prev = std::max(0.0f, u - 0.08f);
                    const int px_p = vx0 + static_cast<int>(ddx * u_prev);
                    const int py_p = vy0 + static_cast<int>(ddy * u_prev - 4.0f * u_prev * (1.0f - u_prev) * arc_h);
                    set_color(app->renderer, fx.is_naval ? Color{142, 226, 255, 190} : Color{255, 176, 86, 190});
                    SDL_RenderDrawLine(app->renderer, px_p, py_p, px_f, py_f);
                    set_color(app->renderer, Color{255, 242, 186, 255});
                    const SDL_Rect shell_rc{px_f - 1, py_f - 1, 3, 3};
                    SDL_RenderFillRect(app->renderer, &shell_rc);
                }
                if (t >= 0.68f) {
                    const float e = (t - 0.68f) / 0.32f;
                    const int rad = 2 + static_cast<int>(e * 9.0f);
                    const std::uint8_t ia = static_cast<std::uint8_t>(255.0f * (1.0f - e));
                    set_color(app->renderer, fx.is_air ? Color{255, 112, 74, ia} : Color{248, 138, 62, ia});
                    const SDL_Rect ring{vx1 - rad, vy1 - rad, rad * 2 + 1, rad * 2 + 1};
                    SDL_RenderDrawRect(app->renderer, &ring);
                    if (e < 0.45f) {
                        set_color(app->renderer, Color{255, 236, 168, ia});
                        const SDL_Rect core{vx1 - 2, vy1 - 2, 5, 5};
                        SDL_RenderFillRect(app->renderer, &core);
                    }
                }
            }
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
        }
        if (app->box_selecting) {
            std::vector<engine::runtime::LassoPoint> poly = app->lasso_points;
            if (poly.empty()) {
                poly.push_back(engine::runtime::LassoPoint{app->box_x0, app->box_y0});
            }
            if (poly.back().x != app->box_x1 || poly.back().y != app->box_y1) {
                poly.push_back(engine::runtime::LassoPoint{app->box_x1, app->box_y1});
            }
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_BLEND);
            if (poly.size() >= 3U) {
                std::vector<engine::runtime::LassoSpan> spans;
                engine::runtime::build_lasso_fill_spans(
                    poly,
                    kTopBarHeight,
                    kTopBarHeight + kMapViewHeight - 1,
                    0,
                    kLogicalWidth - 1,
                    spans);
                set_color(app->renderer, Color{218, 184, 98, 56});
                for (const auto& sp : spans) {
                    SDL_RenderDrawLine(app->renderer, ox + sp.x0, oy + sp.y, ox + sp.x1, oy + sp.y);
                }
            }
            for (std::size_t i = 0U; i + 1U < poly.size(); ++i) {
                const int ax = ox + poly[i].x;
                const int ay = oy + poly[i].y;
                const int bx = ox + poly[i + 1U].x;
                const int by = oy + poly[i + 1U].y;
                set_color(app->renderer, Color{10, 14, 18, 165});
                SDL_RenderDrawLine(app->renderer, ax + 1, ay + 1, bx + 1, by + 1);
                set_color(app->renderer, Color{244, 214, 126, 240});
                SDL_RenderDrawLine(app->renderer, ax, ay, bx, by);
            }
            if (poly.size() >= 2U) {
                set_color(app->renderer, Color{230, 194, 104, 155});
                SDL_RenderDrawLine(app->renderer,
                                   ox + poly.back().x, oy + poly.back().y,
                                   ox + poly.front().x, oy + poly.front().y);
            }
            set_color(app->renderer, Color{244, 214, 126, 235});
            const SDL_Rect origin_rc{ox + poly.front().x - 2, oy + poly.front().y - 2, 5, 5};
            SDL_RenderFillRect(app->renderer, &origin_rc);

            int captured_armies = 0;
            int captured_units = 0;
            if (app->filter_armies) {
                const std::uint8_t pnat = active_player_nation(*app);
                if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
                    for (const auto& cl : app->lod4_clusters) {
                        if (cl.owner_nation != pnat && !is_devtools_enabled()) continue;
                        if (engine::runtime::marker_captured_by_lasso(cl.center_x, cl.center_y, poly, 9)) {
                            captured_armies += static_cast<int>(cl.army_ids.size());
                            captured_units += cl.total_units;
                            set_color(app->renderer, Color{248, 224, 134, 235});
                            const SDL_Rect hi_rc{ox + cl.center_x - 10, oy + cl.center_y - 10, 20, 20};
                            SDL_RenderDrawRect(app->renderer, &hi_rc);
                        }
                    }
                } else {
                    std::vector<int> prov_slot(app->world.provinces.size(), 0);
                    std::vector<int> naval_slot(app->mil.naval_graph().nodes().size(), 0);
                    for (const auto& a : app->mil.armies()) {
                        if (!a.is_alive()) continue;
                        if (a.owner_nation != pnat && !is_devtools_enabled()) continue;
                        if (a.domain != engine::military::UnitDomain::Naval &&
                            a.location_province >= app->world.provinces.size()) {
                            continue;
                        }
                        int px = 0;
                        int py = 0;
                        compute_army_screen_pos(*app, a, prov_slot, naval_slot, sim_now, px, py);
                        if (engine::runtime::marker_captured_by_lasso(px + 12, py + 12, poly, 7)) {
                            ++captured_armies;
                            captured_units += a.total_quantity();
                            set_color(app->renderer, Color{248, 224, 134, 235});
                            const SDL_Rect hi_rc{ox + px - 2, oy + py - 2, 28, 28};
                            SDL_RenderDrawRect(app->renderer, &hi_rc);
                        }
                    }
                }
            }
            SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);

            char ltag[48];
            if (captured_armies > 0) {
                std::snprintf(ltag, sizeof(ltag), "LAZO: %d EJÉRC. (%d U)", captured_armies, captured_units);
            } else {
                std::snprintf(ltag, sizeof(ltag), "LAZO DE RELLENO");
            }
            const int tag_w = static_cast<int>(std::strlen(ltag)) * 6 + 10;
            const int tag_x = std::max(4, std::min(kLogicalWidth - tag_w - 4, app->box_x1 + 12));
            const int tag_y = std::max(kTopBarHeight + 4, std::min(kTopBarHeight + kMapViewHeight - 18, app->box_y1 + 10));
            engine::runtime::hud::fill_rc(app->renderer, ox + tag_x, oy + tag_y, tag_w, 13, Color{14, 21, 26, 235});
            engine::runtime::hud::draw_rc(app->renderer, ox + tag_x, oy + tag_y, tag_w, 13, engine::runtime::hud::kBrass);
            engine::runtime::hud::draw_text(app->renderer, ox + tag_x + 5, oy + tag_y + 3, ltag, engine::runtime::hud::kCream, tag_w - 8);
        }
        // Burbujas de combate en el mapa (tierra y mar) + visor táctico flotante estilo HOI4
        {
            const auto cb_ctx = make_combat_ui_ctx(*app);
            engine::runtime::render_map_combat_bubbles(
                app->renderer, app->combat_ui, cb_ctx, ox, oy, app->mouse_lx, app->mouse_ly);
            if (app->combat_ui.open) {
                engine::runtime::render_combat_ui(
                    app->renderer, app->combat_ui, cb_ctx, ox, oy, app->mouse_lx, app->mouse_ly);
            }
        }
        // Menú flotante de construcción / producción rápida (Supremacy 1914)
        if (app->quick_build_ui.open) {
            const auto qb_ctx = make_quick_build_ui_ctx(*app);
            engine::runtime::render_quick_build_ui(
                app->renderer, app->quick_build_ui, qb_ctx, ox, oy, app->mouse_lx, app->mouse_ly);
        }
    }
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::WorldMarket) {
        const auto mctx = make_market_ui_ctx(*app);
        engine::runtime::render_market_ui(app->renderer, app->market_ui, mctx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Newspaper) {
        const auto nctx = make_newspaper_ui_ctx(*app);
        engine::runtime::render_newspaper_ui(app->renderer, app->news_ui, nctx, ox, oy + kModalYShift, app->mouse_lx, app->mouse_ly - kModalYShift);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Economy) {
        const auto ectx = make_economy_ui_ctx(*app);
        engine::runtime::render_economy_ui(app->renderer, app->econ_ui, ectx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Help) {
        const auto hctx = make_help_ui_ctx();
        engine::runtime::render_help_ui(app->renderer, app->help_ui, hctx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Diplomacy) {
        const auto dctx = make_diplomacy_ui_ctx(*app);
        engine::runtime::render_diplomacy_ui(app->renderer, app->diplo_ui, dctx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Coalitions) {
        const auto cctx = make_coalitions_ui_ctx(*app);
        engine::runtime::render_coalitions_ui(app->renderer, app->col_ui, cctx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Intelligence) {
        const auto ictx = make_intel_ui_ctx(*app);
        engine::runtime::render_intel_ui(app->renderer, app->intel_ui, ictx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::ArmyDetails) {
        const auto actx = make_army_ui_ctx(*app);
        engine::runtime::render_army_ui(app->renderer, app->army_ui, actx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else if (app->prov_ui.screen == engine::runtime::ScreenMode::Generals) {
        auto gctx = make_generals_ui_ctx(*app);
        engine::runtime::render_generals_ui(app->renderer, app->generals_ui, gctx, ox, oy, app->mouse_lx, app->mouse_ly);
    } else {
        auto pctx = make_province_ui_ctx(*app);
        engine::runtime::render_province_ui(app->renderer, app->prov_ui, pctx, ox, oy + kModalYShift, app->mouse_lx, app->mouse_ly - kModalYShift);
    }

    SDL_SetRenderDrawBlendMode(app->renderer, SDL_BLENDMODE_NONE);
    SDL_RenderSetClipRect(app->renderer, nullptr);

    auto draw_btn_offset = [&](const HudButton& b, bool active, Color text_c) {
        const HudButton shifted{b.x + ox, b.y + oy, b.w, b.h, b.label};
        draw_button(app->renderer, shifted, active, kBtnIdle, kBtnActive, kBarBorder, text_c);
    };

    // Tooltip diferido para dibujarlo siempre encima de paneles y barras
    bool has_tip = false;
    int tip_ax = 0, tip_ay = 0;
    char tip_title[64] = {};
    char tip_l1[96] = {};
    char tip_l2[96] = {};
    char tip_l3[96] = {};
    char tip_l4[96] = {};

    // 2. Barra superior permanente de Identidad Nacional, 8 Recursos, Fecha, Reloj y Alertas (34 px)
    {
        namespace hud = engine::runtime::hud;
        hud::fill_rc(app->renderer, ox, oy, kLogicalWidth, kTopBarHeight, hud::kBgDeep);
        hud::fill_rc(app->renderer, ox, oy + kTopBarHeight - 1, kLogicalWidth, 1, hud::kBrassDim);

        const std::uint8_t pnat = active_player_nation(*app);
        const engine::economy::NationalEconomy* pne = app->econ.nation_economy(pnat);

        // Identidad nacional (x=0..186)
        if (pnat < app->world.nations.size()) {
            const auto& wn = app->world.nations[pnat];
            engine::runtime::draw_flag_1908(app->renderer, ox + 6, oy + 6, 30, 20, pnat);
            hud::draw_rc(app->renderer, ox + 6, oy + 6, 30, 20, hud::kBrassDim);

            std::string cap_name = "-";
            std::uint16_t cap_pid = wn.anchor_province_id;
            for (std::uint16_t pid : wn.provinces) {
                const auto* ps = app->pm.province_state(pid);
                if (ps != nullptr && ps->is_capital) {
                    cap_pid = pid;
                    break;
                }
            }
            if (cap_pid < app->world.provinces.size()) {
                cap_name = app->world.provinces[cap_pid].name;
            }

            hud::draw_text(app->renderer, ox + 42, oy + 5, wn.name.c_str(), hud::kCream, 138);
            const int stab_pct = (pne != nullptr) ? std::clamp(pne->economic_health_pct, 0, 100) : 100;
            const Color stab_c = (stab_pct >= 70) ? hud::kGood : (stab_pct >= 45 ? hud::kWarn : hud::kBad);
            hud::fill_rc(app->renderer, ox + 42, oy + 20, 6, 6, stab_c);
            char sub_id[64];
            std::snprintf(sub_id, sizeof(sub_id), "%.13s %d%%", cap_name.c_str(), stab_pct);
            hud::draw_text(app->renderer, ox + 51, oy + 19, sub_id, hud::kMuted, 130);

            if (!app->show_main_menu && !app->show_scenario_panel &&
                app->mouse_lx >= 2 && app->mouse_lx < 183 &&
                app->mouse_ly >= 2 && app->mouse_ly < 32) {
                engine::runtime::TooltipCard tc;
                tc.reset(engine::runtime::TooltipCardKind::Breakdown, wn.name.c_str(), "Resumen nacional");
                char tb[40];
                std::snprintf(tb, sizeof(tb), "%s", cap_name.c_str());
                tc.add_pair("Capital", tb, engine::runtime::TooltipTone::Brass);
                std::snprintf(tb, sizeof(tb), "%d%%", stab_pct);
                tc.add_pair("Salud económica", tb, stab_pct >= 70 ? engine::runtime::TooltipTone::Good : (stab_pct >= 45 ? engine::runtime::TooltipTone::Warn : engine::runtime::TooltipTone::Bad));
                if (pne != nullptr) {
                    std::snprintf(tb, sizeof(tb), "%d / %d", pne->ic.effective_ic, pne->ic.base_ic);
                    tc.add_pair("CI efectiva/base", tb, engine::runtime::TooltipTone::Cyan);
                    tc.add_signed_pair("Balance fiscal/d", pne->budget.daily_balance);
                    std::snprintf(tb, sizeof(tb), "%d%%", pne->ic.dissent_pct);
                    tc.add_pair("Disenso civil", tb, pne->ic.dissent_pct > 0 ? engine::runtime::TooltipTone::Warn : engine::runtime::TooltipTone::Good);
                }
                tc.add_drill_link("Ver CI", engine::runtime::TooltipDrillKind::IndustrialCapacity, pnat, 0U);
                tc.add_drill_link("Presupuesto", engine::runtime::TooltipDrillKind::FiscalBudget, pnat, 0U);
                tc.add_drill_link("Índice IP", engine::runtime::TooltipDrillKind::PowerIndex, pnat, 0U);
                app->tooltip_mgr.set_hover(ox + 90, oy + kTopBarHeight + 2, tc);
            }
        }
        hud::fill_rc(app->renderer, ox + 184, oy + 4, 1, kTopBarHeight - 8, hud::kBorder);

        // 8 Recursos reales (Grain, Fish, Wood, Iron, Coal, Oil, Gas, Money)
        for (int ri = 0; ri < 8; ++ri) {
            const auto rid = static_cast<engine::economy::ResourceId>(ri);
            const int rx = ox + kTopResStartX + ri * kTopResSlotW;
            const bool hovered = (!app->show_main_menu && !app->show_scenario_panel &&
                                  app->mouse_lx >= kTopResStartX + ri * kTopResSlotW &&
                                  app->mouse_lx < kTopResStartX + (ri + 1) * kTopResSlotW - 2 &&
                                  app->mouse_ly >= 2 && app->mouse_ly < 32);
            const bool focused = (app->prov_ui.screen == engine::runtime::ScreenMode::Economy &&
                                  app->econ_ui.focused_resource == rid);
            if (hovered || focused) {
                hud::fill_rc(app->renderer, rx - 1, oy + 2, kTopResSlotW - 2, kTopBarHeight - 5,
                             focused ? hud::kBgBtnActive : hud::kBgBtnHover);
                hud::draw_rc(app->renderer, rx - 1, oy + 2, kTopResSlotW - 2, kTopBarHeight - 5,
                             focused ? hud::kBrass : hud::kBorderLight);
            }
            hud::draw_resource_icon(app->renderer, rx + 2, oy + 11, rid);

            std::int64_t stock = 0;
            std::int64_t net = 0;
            bool deficit = false;
            if (pne != nullptr) {
                const auto ridx = static_cast<std::size_t>(ri);
                const auto& ld = pne->resources[ridx];
                stock = ld.stock;
                net = ld.net_variation;
                deficit = (ld.last_deficit > 0 || ld.consecutive_shortages > 0);
            }
            char sbuf[16];
            format_stock_compact(stock, sbuf, sizeof(sbuf));
            char nbuf[16];
            std::int64_t anet = (net < 0) ? -net : net;
            if (anet >= 1000) {
                std::snprintf(nbuf, sizeof(nbuf), "%+.1fK/d", static_cast<double>(net) / 1000.0);
            } else {
                std::snprintf(nbuf, sizeof(nbuf), "%+lld/d", static_cast<long long>(net));
            }
            hud::draw_text(app->renderer, rx + 14, oy + 6, sbuf, deficit ? hud::kBad : hud::kCream, kTopResSlotW - 18);
            const Color nc = (net > 0) ? hud::kGood : (net < 0 ? hud::kBad : hud::kMuted);
            hud::draw_text(app->renderer, rx + 14, oy + 19, nbuf, nc, kTopResSlotW - 18);
            if (deficit) {
                hud::fill_rc(app->renderer, rx + kTopResSlotW - 8, oy + 4, 4, 4, hud::kBad);
            }
            hud::fill_rc(app->renderer, rx + kTopResSlotW - 2, oy + 6, 1, kTopBarHeight - 12, Color{36, 48, 54, 255});

            if (hovered) {
                auto tc = engine::runtime::build_resource_card(app->tooltip_mgr.context(), pnat, rid);
                app->tooltip_mgr.set_hover(rx + kTopResSlotW / 2, oy + kTopBarHeight + 2, tc);
            }
        }

        // Fecha, Hora (HH:MM) y Día (x=677..765)
        hud::fill_rc(app->renderer, ox + 677, oy + 4, 1, kTopBarHeight - 8, hud::kBorder);
        const auto cur_date = app->sim.current_date();
        char date_s[20];
        std::snprintf(date_s, sizeof(date_s), "%02u/%02u/%04d",
                      static_cast<unsigned>(cur_date.day),
                      static_cast<unsigned>(cur_date.month),
                      cur_date.year);
        const int elapsed_d = std::max(1, app->victory.campaign_summary().elapsed_days + 1);
        char day_s[28];
        if (elapsed_d >= 1000) {
            std::snprintf(day_s, sizeof(day_s), "%02u:%02u D%d",
                          static_cast<unsigned>(cur_date.hour),
                          static_cast<unsigned>(cur_date.minute),
                          elapsed_d);
        } else {
            std::snprintf(day_s, sizeof(day_s), "%02u:%02u DÍA %d",
                          static_cast<unsigned>(cur_date.hour),
                          static_cast<unsigned>(cur_date.minute),
                          elapsed_d);
        }
        hud::draw_text(app->renderer, ox + 681, oy + 6, date_s, hud::kCream, 84);
        hud::draw_text(app->renderer, ox + 681, oy + 19, day_s, app->sim.is_paused() ? hud::kWarn : hud::kBrass, 84);

        const bool clock_hov = (!app->show_main_menu && !app->show_scenario_panel &&
                                app->mouse_lx >= 678 && app->mouse_lx < 766 &&
                                app->mouse_ly >= 2 && app->mouse_ly < 32);
        if (clock_hov) {
            engine::runtime::TooltipCard tc;
            tc.reset(engine::runtime::TooltipCardKind::Info, "Reloj de campaña");
            char tb[48];
            std::snprintf(tb, sizeof(tb), "%02u/%02u/%04d %02u:%02u",
                          static_cast<unsigned>(cur_date.day), static_cast<unsigned>(cur_date.month),
                          cur_date.year, static_cast<unsigned>(cur_date.hour), static_cast<unsigned>(cur_date.minute));
            tc.add_pair("Fecha actual", tb, engine::runtime::TooltipTone::Text);
            std::snprintf(tb, sizeof(tb), "Día %d", elapsed_d);
            tc.add_pair("Jornada", tb, engine::runtime::TooltipTone::Brass);
            tc.add_pair("Ritmo", app->sim.is_paused() ? "PAUSADO" : kSpeedPresets[app->speed_preset_index].label,
                        app->sim.is_paused() ? engine::runtime::TooltipTone::Warn : engine::runtime::TooltipTone::Good);
            tc.add_wrap("Espacio/K: Pausar | F: Velocidad | F2/TAB: Fijar tooltip con enlaces.", engine::runtime::TooltipTone::Muted);
            app->tooltip_mgr.set_hover(ox + 680, oy + kTopBarHeight + 2, tc);
        }

        const bool paused = app->sim.is_paused();
        auto draw_tbtn = [&](const HudButton& b, bool active, Color fg) {
            const bool hov = (!app->show_main_menu && !app->show_scenario_panel &&
                              point_in_button(app->mouse_lx, app->mouse_ly, b));
            hud::draw_button_box(app->renderer, ox + b.x, oy + b.y, b.w, b.h, b.label, active, hov, fg);
        };
        draw_tbtn(kTopBtnPause, paused, paused ? hud::kWarn : hud::kCream);
        draw_tbtn(kTopBtn1x, !paused && app->speed_preset_index <= 1, hud::kCream);
        draw_tbtn(kTopBtn2x, !paused && app->speed_preset_index == 2, hud::kCream);
        draw_tbtn(kTopBtn3x, !paused && app->speed_preset_index >= 3, hud::kCream);

        // Campana de alertas (oculta avisos sin leer en modo espectador)
        const int unread = app->spectator_mode ? 0 : static_cast<int>(app->newspaper.filtered_unread_alert_count());
        const bool bell_hov = (!app->spectator_mode && !app->show_main_menu && !app->show_scenario_panel &&
                               point_in_button(app->mouse_lx, app->mouse_ly, kTopBtnBell));
        hud::draw_button_box(app->renderer, ox + kTopBtnBell.x, oy + kTopBtnBell.y, kTopBtnBell.w, kTopBtnBell.h,
                             "", !app->spectator_mode && app->show_alerts_popover, bell_hov, hud::kCream);
        hud::draw_action_icon(app->renderer, ox + kTopBtnBell.x + 8, oy + kTopBtnBell.y + 7,
                              hud::ActionIcon::Bell, unread > 0 ? hud::kWarn : (app->spectator_mode ? hud::kMuted : hud::kCream));
        if (unread > 0) {
            hud::draw_badge(app->renderer, ox + kTopBtnBell.x + 13, oy + kTopBtnBell.y - 2, unread, hud::kBad);
        }
        if (bell_hov) {
            char ub[24];
            std::snprintf(ub, sizeof(ub), "%d sin leer", unread);
            app->tooltip_mgr.set_hover_simple(ox + kTopBtnBell.x, oy + kTopBarHeight + 2,
                                              "Centro de alertas", ub, "Clic para desplegar avisos urgentes.");
        }

        // Botón MENÚ
        const bool menu_hov = (!app->show_main_menu && !app->show_scenario_panel &&
                               point_in_button(app->mouse_lx, app->mouse_ly, kTopBtnMenu));
        hud::draw_button_box(app->renderer, ox + kTopBtnMenu.x, oy + kTopBtnMenu.y, kTopBtnMenu.w, kTopBtnMenu.h,
                             kTopBtnMenu.label, app->show_main_menu, menu_hov, hud::kBrass);
        if (menu_hov) {
            app->tooltip_mgr.set_hover_simple(ox + kTopBtnMenu.x, oy + kTopBarHeight + 2,
                                              "Menú principal", "Opciones, guardar/cargar o cambiar campaña.");
        }
    }

    if (app->prov_ui.screen == engine::runtime::ScreenMode::StrategicMap) {
    // 2a. Panel flotante de ECONOMÍA Y RECURSOS (solo dev tools)
    if (is_devtools_enabled() && app->show_econ_panel && app->selected_nation < app->world.nations.size()) {
        const SDL_Rect panel{ox + kEconPanelX, oy + kEconPanelY, kEconPanelW, kEconPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &panel);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &panel);
        SDL_RenderDrawLine(app->renderer, ox + kEconPanelX, oy + kEconPanelY + 15, ox + kEconPanelX + kEconPanelW, oy + kEconPanelY + 15);

        char date_buf[24];
        engine::simulation::format_world_date(app->sim.current_date(), date_buf, sizeof(date_buf), false);
        draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 5, "ECONOMÍA NACIONAL", kTextBrass, 1);
        draw_bitmap_text(app->renderer, ox + kEconPanelX + kEconPanelW - 102, oy + kEconPanelY + 5, date_buf, kTextCream, 1);

        const engine::world::Nation& wn = app->world.nations[app->selected_nation];
        const engine::economy::NationalEconomy* ne = app->econ.nation_economy(app->selected_nation);

        draw_btn_offset(kEconBtnPrevNat, false, kTextCream);
        draw_btn_offset(kEconBtnNextNat, false, kTextCream);
        char nat_label[32];
        std::snprintf(nat_label, sizeof(nat_label), "%.12s(%u)", wn.name.c_str(), static_cast<unsigned int>(wn.provinces.size()));
        draw_bitmap_text(app->renderer, ox + kEconPanelX + 24, oy + kEconPanelY + 23, nat_label, kTextCream, 1, 88);

        draw_btn_offset(kEconBtnTabRes, app->econ_tab == EconTab::Resources, kTextCream);
        draw_btn_offset(kEconBtnTabPol, app->econ_tab == EconTab::Policy, kTextBrass);
        draw_btn_offset(kEconBtnTabHist, app->econ_tab == EconTab::History, kTextCream);
        draw_btn_offset(kEconBtnTabDiag, app->econ_tab == EconTab::Diagnostics, kTextCream);
        if (app->mode == engine::geo::WorldGenerationMode::RealWorld) {
            draw_btn_offset(kEconBtnTabScale, app->econ_tab == EconTab::ConversionScale, kTextBrass);
        }

        const bool paused = app->sim.is_paused();
        draw_btn_offset(paused ? kEconBtnPlay : kEconBtnPause, !paused, paused ? kTextBrass : kTextCream);
        const HudButton speed_btn{
            kEconBtnSpeed.x, kEconBtnSpeed.y, kEconBtnSpeed.w, kEconBtnSpeed.h,
            kSpeedPresets[app->speed_preset_index].label
        };
        draw_btn_offset(speed_btn, false, kTextCream);
        draw_btn_offset(kEconBtnStep1D, false, kTextCream);
        draw_btn_offset(kEconBtnStep5D, false, kTextCream);
        draw_btn_offset(kEconBtnStep30D, false, kTextBrass);
        draw_btn_offset(kEconBtnReset, false, kTextMuted);

        SDL_RenderDrawLine(app->renderer, ox + kEconPanelX + 4, oy + kEconPanelY + 55, ox + kEconPanelX + kEconPanelW - 4, oy + kEconPanelY + 55);

        if (ne != nullptr && app->econ_tab == EconTab::Resources) {
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 60,
                             "REC    RESERVA  PROD CONS  NETO  EST", kTextBrass, 1);
            for (std::size_t r = 0; r < engine::economy::kResourceCount; ++r) {
                const auto rid = static_cast<engine::economy::ResourceId>(r);
                const auto& lg = ne->resources[r];
                const int ry = oy + kEconPanelY + 73 + static_cast<int>(r) * 13;
                char stock_buf[16], prod_buf[16], cons_buf[16], net_buf[16], st_buf[16];
                std::snprintf(stock_buf, sizeof(stock_buf), "%7lld", static_cast<long long>(lg.stock));
                std::snprintf(prod_buf, sizeof(prod_buf), "%4lld", static_cast<long long>(lg.production));
                std::snprintf(cons_buf, sizeof(cons_buf), "%4lld", static_cast<long long>(lg.consumption));
                std::snprintf(net_buf, sizeof(net_buf), "%+5lld", static_cast<long long>(lg.net_variation));
                const std::int32_t ddep = ne->forecast.days_until_depletion[r];
                if (lg.last_deficit > 0) {
                    std::snprintf(st_buf, sizeof(st_buf), "ESC!");
                } else if (ddep >= 0) {
                    std::snprintf(st_buf, sizeof(st_buf), "%dd", static_cast<int>(ddep));
                } else if (ne->forecast.below_minimum_reserve[r]) {
                    std::snprintf(st_buf, sizeof(st_buf), "MIN");
                } else {
                    std::snprintf(st_buf, sizeof(st_buf), "OK");
                }
                const Color row_color = (lg.last_deficit > 0) ? kTextWarn
                    : (ne->forecast.below_minimum_reserve[r] ? kTextBrass
                    : (lg.net_variation > 0 ? kTextGood : (lg.net_variation < 0 ? kTextBrass : kTextCream)));
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, ry, engine::economy::get_resource_metadata(rid).short_code, kTextCream, 1);
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 36, ry, stock_buf, row_color, 1);
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 94, ry, prod_buf, row_color, 1);
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 128, ry, cons_buf, row_color, 1);
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 162, ry, net_buf, row_color, 1);
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 206, ry, st_buf, row_color, 1);
            }
            SDL_RenderDrawLine(app->renderer, ox + kEconPanelX + 4, oy + kEconPanelY + 180, ox + kEconPanelX + kEconPanelW - 4, oy + kEconPanelY + 180);
            char fiscal_line[72], forecast_line[72], health_line[72], extra_line[72];
            std::snprintf(fiscal_line, sizeof(fiscal_line), "BRU:+%lld COR:-%lld(%d%%) BAL:%+lld$",
                          static_cast<long long>(ne->budget.gross_income),
                          static_cast<long long>(ne->budget.corruption_loss),
                          static_cast<int>(ne->budget.corruption_pct),
                          static_cast<long long>(ne->balance));
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 186, fiscal_line, (ne->balance >= 0) ? kTextGood : kTextWarn, 1);

            std::snprintf(forecast_line, sizeof(forecast_line), "PREV 7D:%+lld$  30D:%+lld$",
                          static_cast<long long>(ne->forecast.forecast_7d_balance),
                          static_cast<long long>(ne->forecast.forecast_30d_balance));
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 200, forecast_line,
                             (ne->forecast.forecast_30d_balance >= 0) ? kTextCream : kTextWarn, 1);

            std::snprintf(health_line, sizeof(health_line), "RIESGO:%s(%d%%) SALUD:%d%%",
                          engine::economy::insolvency_risk_es(ne->forecast.insolvency_risk),
                          static_cast<int>(ne->forecast.insolvency_risk_score),
                          static_cast<int>(ne->economic_health_pct));
            const Color risk_color = (ne->forecast.insolvency_risk == engine::economy::InsolvencyRisk::Healthy) ? kTextGood
                : ((ne->forecast.insolvency_risk == engine::economy::InsolvencyRisk::Warning) ? kTextBrass : kTextWarn);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 214, health_line, risk_color, 1);

            int dbl_owned = 0;
            for (std::uint16_t pid : wn.provinces) {
                if (const auto* pe = app->econ.province_economy(pid)) {
                    if (pe->has_secondary_resource) ++dbl_owned;
                }
            }
            std::snprintf(extra_line, sizeof(extra_line), "EFIC:%d%% | ESC:%s | DOB:%d",
                          static_cast<int>(ne->total_prod_efficiency_pct),
                          ne->any_shortage ? "SI!" : "NO",
                          dbl_owned);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 228, extra_line,
                             ne->any_shortage ? kTextWarn : kTextMuted, 1);
        } else if (ne != nullptr && app->econ_tab == EconTab::Policy) {
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 59,
                             "POLÍTICA Y SLIDERS DE CONSUMO", kTextBrass, 1);

            const auto& sl = ne->sliders;
            const auto& bd = ne->budget;
            const auto& fc = ne->forecast;
            char s1[48], s2[48], s3[48], s4[48], s5[48];
            std::snprintf(s1, sizeof(s1), "GRANO %3d%% / PESCA %3d%%", static_cast<int>(sl.grain_share_pct), static_cast<int>(sl.fish_share_pct()));
            std::snprintf(s2, sizeof(s2), "CARBÓN ENERGÍA: %3d%%", static_cast<int>(sl.coal_share_pct));
            std::snprintf(s3, sizeof(s3), "PETR %3d%% / GAS %3d%%", static_cast<int>(sl.oil_share_pct), static_cast<int>(sl.gas_share_pct()));
            std::snprintf(s4, sizeof(s4), "IMPUESTOS: %3d%% (M%+d)", static_cast<int>(sl.tax_rate_pct), static_cast<int>(ne->tax_morale_delta_day));
            std::snprintf(s5, sizeof(s5), "RACIONAM.: %3d%% (M%+d)", static_cast<int>(sl.rationing_pct), static_cast<int>(ne->rationing_morale_delta_day));

            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY +  72, s1, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY +  87, s2, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 102, s3, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 117, s4, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 132, s5, kTextCream, 1);

            draw_btn_offset(kPolFoodMinus, false, kTextCream);
            draw_btn_offset(kPolFoodPlus, false, kTextCream);
            draw_btn_offset(kPolCoalMinus, false, kTextCream);
            draw_btn_offset(kPolCoalPlus, false, kTextCream);
            draw_btn_offset(kPolOilMinus, false, kTextCream);
            draw_btn_offset(kPolOilPlus, false, kTextCream);
            draw_btn_offset(kPolTaxMinus, false, kTextCream);
            draw_btn_offset(kPolTaxPlus, false, kTextCream);
            draw_btn_offset(kPolRatMinus, false, kTextCream);
            draw_btn_offset(kPolRatPlus, false, kTextCream);

            SDL_RenderDrawLine(app->renderer, ox + kEconPanelX + 4, oy + kEconPanelY + 147, ox + kEconPanelX + kEconPanelW - 4, oy + kEconPanelY + 147);
            char b1[64], b2[64], b3[64], b4[64], b5[64], b6[64];
            std::snprintf(b1, sizeof(b1), "FIS:%+lld COM:%+lld COR:-%lld(%d%%)",
                          static_cast<long long>(bd.tax_revenue),
                          static_cast<long long>(bd.commerce_revenue),
                          static_cast<long long>(bd.corruption_loss),
                          static_cast<int>(bd.corruption_pct));
            std::snprintf(b2, sizeof(b2), "ADM:-%lld MIL:-%lld EDI:-%lld",
                          static_cast<long long>(bd.admin_expense),
                          static_cast<long long>(bd.military_expense),
                          static_cast<long long>(bd.building_expense));
            std::snprintf(b3, sizeof(b3), "OBR:-%lld PRO:-%lld BAL:%+lld$",
                          static_cast<long long>(bd.construction_spent_cycle),
                          static_cast<long long>(bd.production_spent_cycle),
                          static_cast<long long>(ne->balance));
            std::snprintf(b4, sizeof(b4), "7D:%+lld$ 30D:%+lld$ DEF:%dC",
                          static_cast<long long>(fc.forecast_7d_balance),
                          static_cast<long long>(fc.forecast_30d_balance),
                          static_cast<int>(ne->money_deficit_streak));
            std::snprintf(b5, sizeof(b5), "EFIC:%d%% ESC:-%d%% COR:-%d%% RAC:-%d%%",
                          static_cast<int>(ne->total_prod_efficiency_pct),
                          static_cast<int>(ne->shortage_prod_penalty_pct),
                          static_cast<int>(ne->corruption_prod_penalty_pct),
                          static_cast<int>(ne->rationing_prod_penalty_pct));
            std::snprintf(b6, sizeof(b6), "SALUD:%d%% COM:-%d%% MOR:%d REC:%llu",
                          static_cast<int>(ne->economic_health_pct),
                          static_cast<int>(ne->shortage_combat_penalty_pct),
                          static_cast<int>(ne->shortage_morale_penalty_day),
                          static_cast<unsigned long long>(ne->recovery_cycles));
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 153, b1, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 167, b2, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 181, b3, (ne->balance >= 0) ? kTextGood : kTextWarn, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 195, b4, (fc.forecast_30d_balance >= 0) ? kTextCream : kTextWarn, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 209, b5, (ne->total_prod_efficiency_pct >= 95) ? kTextGood : kTextWarn, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 223, b6, (ne->economic_health_pct >= 80) ? kTextGood : kTextBrass, 1);
        } else if (ne != nullptr && app->econ_tab == EconTab::History) {
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 60, "HISTORIAL DE CICLOS:", kTextBrass, 1);
            if (ne->history_count == 0U) {
                draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 78, "AVANZA +1D O +5D PARA REGISTRAR.", kTextMuted, 1);
            } else {
                const std::size_t rows = std::min<std::size_t>(ne->history_count, 11U);
                for (std::size_t i = 0; i < rows; ++i) {
                    const auto* h = ne->history_at(i);
                    if (h == nullptr) continue;
                    char line[72];
                    std::snprintf(line, sizeof(line), "C#%03llu BAL:%+4lld GRA:%+3lld PES:%+3lld %s",
                                  static_cast<unsigned long long>(h->cycle_number),
                                  static_cast<long long>(h->balance),
                                  static_cast<long long>(h->net[0]),
                                  static_cast<long long>(h->net[1]),
                                  h->had_shortage ? "ESC!" : "OK");
                    draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 74 + static_cast<int>(i) * 14,
                                     line, h->had_shortage ? kTextWarn : kTextCream, 1);
                }
            }
        } else if (app->econ_tab == EconTab::Diagnostics) {
            const auto& d = app->econ.diagnostics();
            char d1[64], d2[64], d3[64], d4[64];
            std::snprintf(d1, sizeof(d1), "CICLOS:%llu  TX:%llu", static_cast<unsigned long long>(d.cycles_processed), static_cast<unsigned long long>(d.transactions_recorded));
            std::snprintf(d2, sizeof(d2), "DUP:%llu DESB:%llu ERR:%llu", static_cast<unsigned long long>(d.duplicates_blocked), static_cast<unsigned long long>(d.overflows_blocked), static_cast<unsigned long long>(d.validation_errors));
            std::snprintf(d3, sizeof(d3), "ESCASECES:%llu  VERIF:%08X", static_cast<unsigned long long>(d.shortage_events), static_cast<unsigned int>(d.economy_checksum & 0xFFFFFFFFULL));
            std::snprintf(d4, sizeof(d4), "RECURSOS:8 (GRA/PES/GAS INDEP.)");
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 62, "DIAGNÓSTICO ECONÓMICO:", kTextBrass, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 78, d1, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 94, d2, kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 110, d3, (d.shortage_events > 0) ? kTextWarn : kTextGood, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 126, d4, kTextGood, 1);
        } else if (app->econ_tab == EconTab::ConversionScale && app->mode == engine::geo::WorldGenerationMode::RealWorld) {
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 60,
                             "REGLAS DE ESCALA REAL -> JUEGO:", kTextBrass, 1);

            char v1[16], v2[16], v3[16], v4[16];
            std::snprintf(v1, sizeof(v1), "%d%%", static_cast<int>(app->econ_scale.global_output_scale_pct));
            std::snprintf(v2, sizeof(v2), "%.1fM", static_cast<double>(app->econ_scale.pop_per_food_consumption) / 1000000.0);
            std::snprintf(v3, sizeof(v3), "%lldK", static_cast<long long>(app->econ_scale.gdp_mio_per_tax_unit / 1000LL));
            std::snprintf(v4, sizeof(v4), "+%d%%", static_cast<int>(app->econ_scale.active_deposit_bonus_pct));

            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 75,  "ESCALA GLOBAL", kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 229, oy + kEconPanelY + 75, v1, kTextBrass, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 93,  "HAB / CONSUMO ALI.", kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 229, oy + kEconPanelY + 93, v2, kTextBrass, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 111, "M€ PIB / IMPUESTO", kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 229, oy + kEconPanelY + 111, v3, kTextBrass, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 129, "BONO MINA ACTIVA", kTextCream, 1);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 229, oy + kEconPanelY + 129, v4, kTextBrass, 1);

            draw_btn_offset(kScaleOutMinus, false, kTextCream);
            draw_btn_offset(kScaleOutPlus, false, kTextCream);
            draw_btn_offset(kScalePopMinus, false, kTextCream);
            draw_btn_offset(kScalePopPlus, false, kTextCream);
            draw_btn_offset(kScaleGdpMinus, false, kTextCream);
            draw_btn_offset(kScaleGdpPlus, false, kTextCream);
            draw_btn_offset(kScaleMineMinus, false, kTextCream);
            draw_btn_offset(kScaleMinePlus, false, kTextCream);
            draw_btn_offset(kScaleApplyBtn, true, kTextCream);
            draw_bitmap_text(app->renderer, ox + kEconPanelX + 6, oy + kEconPanelY + 174,
                             "NO ALTERA LOS DATOS HISTÓRICOS.", kTextMuted, 1);
        }
    }

    // 2b. Panel técnico flotante de SIMULACIÓN (solo dev tools)
    if (is_devtools_enabled() && app->show_sim_panel) {
        const SDL_Rect panel{ox + kSimPanelX, oy + kSimPanelY, kSimPanelW, kSimPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &panel);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &panel);
        SDL_RenderDrawLine(app->renderer, ox + kSimPanelX, oy + kSimPanelY + 15, ox + kSimPanelX + kSimPanelW, oy + kSimPanelY + 15);
        draw_bitmap_text(app->renderer, ox + kSimPanelX + 6, oy + kSimPanelY + 5, "SIMULACIÓN", kTextBrass, 1);
        const bool paused = app->sim.is_paused();
        draw_bitmap_text(app->renderer, ox + kSimPanelX + kSimPanelW - 44, oy + kSimPanelY + 5,
                         paused ? " PAUSA" : "ACTIVO", paused ? kTextMuted : kTextBrass, 1);
        char date_buf[32], date_line[48];
        engine::simulation::format_world_date(app->sim.current_date(), date_buf, sizeof(date_buf), false);
        std::snprintf(date_line, sizeof(date_line), "FECHA: %s", date_buf);
        draw_bitmap_text(app->renderer, ox + kSimPanelX + 6, oy + kSimPanelY + 21, date_line, kTextCream, 1);
        draw_btn_offset(paused ? kSimBtnPlay : kSimBtnPause, !paused, paused ? kTextBrass : kTextCream);
        const HudButton speed_btn{kSimBtnSpeed.x, kSimBtnSpeed.y, kSimBtnSpeed.w, kSimBtnSpeed.h, kSpeedPresets[app->speed_preset_index].label};
        draw_btn_offset(speed_btn, false, kTextCream);
        draw_btn_offset(kSimBtnStepH, false, kTextCream);
        draw_btn_offset(kSimBtnStepD, false, kTextCream);
        draw_btn_offset(kSimBtnAddEv, false, kTextBrass);
        draw_btn_offset(kSimBtnReset, false, kTextMuted);
        char stats_line[48];
        std::snprintf(stats_line, sizeof(stats_line), "PROC:%llu PEND:%zu",
                      static_cast<unsigned long long>(app->sim.events_processed()), app->sim.pending_event_count());
        draw_bitmap_text(app->renderer, ox + kSimPanelX + 6, oy + kSimPanelY + 54, stats_line, kTextMuted, 1);
    }

    // 2c. Panel Inspector Regional / Recursos / Fuentes (solo dev tools)
    if (is_devtools_enabled()) {
        render_info_panel(*app, ox, oy);
    }

    // 2c2. Panel Militar temporal (EJÉR / RECL / BAT / TERR) (solo dev tools)
    if (is_devtools_enabled() && app->show_mil_panel) {
        const SDL_Rect mp{ox + kMilPanelX, oy + kMilPanelY, kMilPanelW, kMilPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &mp);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &mp);
        SDL_RenderDrawLine(app->renderer, ox + kMilPanelX, oy + kMilPanelY + 15, ox + kMilPanelX + kMilPanelW, oy + kMilPanelY + 15);

        const char* mode_lbl = "ACTIVO";
        Color mode_col = kTextGood;
        if (app->mil_target_mode == MilTargetMode::Move) { mode_lbl = "ELIGE DEST."; mode_col = kTextBrass; }
        else if (app->mil_target_mode == MilTargetMode::RangedAttack) { mode_lbl = "ELIGE BLANC."; mode_col = kTextWarn; }
        else if (app->mil_target_mode == MilTargetMode::AttackMove) { mode_lbl = "MOV+ATAQUE"; mode_col = kTextWarn; }
        else if (app->mil_target_mode == MilTargetMode::AddWaypoint) { mode_lbl = "AÑADE WAYPT"; mode_col = Color{108, 212, 240, 255}; }
        else if (app->mil_target_mode == MilTargetMode::AirPatrol) { mode_lbl = "ZONA PATR."; mode_col = Color{118, 224, 192, 255}; }
        else if (app->mil_target_mode == MilTargetMode::AirIntercept) { mode_lbl = "ZONA INTERC."; mode_col = kTextBrass; }
        draw_bitmap_text(app->renderer, ox + kMilPanelX + 6, oy + kMilPanelY + 5, "SISTEMA MILITAR", kTextBrass, 1);
        draw_bitmap_text(app->renderer, ox + kMilPanelX + kMilPanelW - 82, oy + kMilPanelY + 5, mode_lbl, mode_col, 1, 78);

        draw_btn_offset(kMilBtnTabArmy, app->mil_tab == MilTab::Armies, kTextCream);
        draw_btn_offset(kMilBtnTabRec, app->mil_tab == MilTab::Recruit, kTextCream);
        draw_btn_offset(kMilBtnTabAnf, app->mil_tab == MilTab::Amphibious, kTextCream);
        draw_btn_offset(kMilBtnTabBat, app->mil_tab == MilTab::Battles, kTextCream);
        draw_btn_offset(kMilBtnTabTerr, app->mil_tab == MilTab::Terrain, kTextCream);
        draw_btn_offset(kMilBtnStep1H, false, kTextCream);
        draw_btn_offset(kMilBtnStep1D, false, kTextCream);
        draw_btn_offset(kMilBtnStep5D, false, kTextBrass);

        SDL_RenderDrawLine(app->renderer, ox + kMilPanelX + 4, oy + kMilPanelY + 34, ox + kMilPanelX + kMilPanelW - 4, oy + kMilPanelY + 34);
        const int tx = ox + kMilPanelX + 6;
        const int maxw = kMilPanelW - 12;

        if (app->mil_tab == MilTab::Armies) {
            draw_btn_offset(kMilBtnPrevArmy, false, kTextCream);
            draw_btn_offset(kMilBtnNextArmy, false, kTextCream);
            const auto* sa = app->mil.find_army(app->selected_army_id);
            if (sa == nullptr || !sa->is_alive()) {
                draw_bitmap_text(app->renderer, tx + 22, oy + kMilPanelY + 40, "SIN EJÉRCITO SELECCIONADO", kTextMuted, 1, 224);
            } else {
                const char* nat_name = (sa->owner_nation < app->world.nations.size())
                                           ? app->world.nations[sa->owner_nation].name.c_str()
                                           : "?";
                const char* prov_name = (sa->location_province < app->world.provinces.size())
                                            ? app->world.provinces[sa->location_province].name.c_str()
                                            : ((sa->domain == engine::military::UnitDomain::Naval) ? "ALTA MAR" : "?");
                char hdr[96];
                std::snprintf(hdr, sizeof(hdr), "#%u %s", sa->id, sa->name.c_str());
                draw_bitmap_text(app->renderer, tx + 22, oy + kMilPanelY + 40, hdr, kTextBrass, 1, 224);

                char l1[96], l2[96], l3[96], l4[96];
                std::snprintf(l1, sizeof(l1), "NAC: %.16s | DOM: %s", nat_name, engine::military::domain_name_es(sa->domain));
                std::snprintf(l2, sizeof(l2), "UBIC: %.18s | EST: %s", prov_name, engine::military::operational_state_es(sa->state));
                const int mhp = std::max<int>(1, sa->max_hp_total(app->mil.config()));
                std::snprintf(l3, sizeof(l3), "SALUD:%d/%d MOR:%d ORG:%d SUM:%d%%",
                              sa->total_hp(), mhp, sa->morale, sa->organization, sa->supply_pct);
                const auto sb = app->mil.evaluate_army_strength(sa->id, true);
                const float eff_spd = app->mil.effective_army_speed_px_h(sa->id);
                std::snprintf(l4, sizeof(l4), "ATQ:%d DEF:%d VEL:%.1f(%.1f) ALC:%d",
                              sb.effective_attack, sb.effective_defense,
                              static_cast<double>(eff_spd),
                              static_cast<double>(sb.slowest_speed_px_h), sb.max_range_hops);

                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 56, l1, kTextCream, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 68, l2, kTextCream, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 80, l3,
                                 (sa->morale < 35 || sa->supply_pct < 60) ? kTextWarn : kTextGood, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 92, l4,
                                 sa->forced_march ? Color{246, 184, 72, 255} : kTextBrass, 1, maxw);

                if (sa->isolated) {
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, "AVISO: FUERZA AISLADA (-18% EFIC.)", kTextWarn, 1, maxw);
                } else if (sa->forced_march) {
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, "MARCHA FORZADA: +50% VEL / -5%HP HORA", Color{246, 184, 72, 255}, 1, maxw);
                } else if (sa->domain == engine::military::UnitDomain::Naval &&
                           sa->transport_capacity_total(app->mil.config()) > 0) {
                    char cv[96];
                    std::snprintf(cv, sizeof(cv), "CAP.TRANSP: %d/%d | %s",
                                  sa->cargo_used(app->mil.config()),
                                  sa->transport_capacity_total(app->mil.config()),
                                  engine::military::amphibious_state_es(sa->amphibious_state));
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, cv,
                                     sa->is_carrying_troops() ? Color{118, 224, 128, 255} : kTextMuted, 1, maxw);
                } else if (sa->domain == engine::military::UnitDomain::Naval && sa->naval_route.size() >= 2U) {
                    const char* dst_lbl = (sa->destination_province < app->world.provinces.size())
                                              ? app->world.provinces[sa->destination_province].name.c_str()
                                              : "ALTA MAR";
                    char mv[96];
                    if (sa->has_naval_goal_pos && sa->destination_province >= app->world.provinces.size()) {
                        std::snprintf(mv, sizeof(mv), "RUMBO LIBRE -> ALTA MAR");
                    } else {
                        std::snprintf(mv, sizeof(mv), "MAR -> %.24s", dst_lbl);
                    }
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, mv, Color{108, 212, 240, 255}, 1, maxw);
                } else if (sa->destination_province < app->world.provinces.size()) {
                    char mv[96];
                    std::snprintf(mv, sizeof(mv), "RUTA -> %.20s (%zu SALT.)",
                                  app->world.provinces[sa->destination_province].name.c_str(),
                                  sa->route.size() - sa->route_index);
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, mv, Color{108, 212, 240, 255}, 1, maxw);
                } else if (sa->domain == engine::military::UnitDomain::Air) {
                    char av[96];
                    std::snprintf(av, sizeof(av), "MIS:%s | AUT:%d%% | SUP:%s",
                                  engine::military::air_mission_es(sa->air_mission),
                                  sa->air_autonomy_pct,
                                  sa->in_supply_range ? "OK" : "FUERA");
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, av,
                                     (sa->air_autonomy_pct <= 25) ? kTextWarn : Color{118, 224, 192, 255}, 1, maxw);
                } else if (sa->garrison_mode) {
                    char gv[96];
                    std::snprintf(gv, sizeof(gv), "GUARN. (%s) ATRINCH:%dh | WP:%zu",
                                  engine::military::combat_posture_es(sa->posture),
                                  sa->garrison_entrench_hours,
                                  sa->waypoints.size());
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, gv, Color{118, 224, 128, 255}, 1, maxw);
                } else {
                    char cv[96];
                    std::snprintf(cv, sizeof(cv), "POST:%s | SUP:%s | WP:%zu",
                                  engine::military::combat_posture_es(sa->posture),
                                  sa->in_supply_range ? "OK" : "BAJO",
                                  sa->waypoints.size());
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, cv,
                                     sa->in_supply_range ? kTextMuted : kTextWarn, 1, maxw);
                }

                for (std::size_t ui = 0; ui < sa->units.size() && ui < 5U; ++ui) {
                    const auto& g = sa->units[ui];
                    const auto& ud = engine::military::unit_def(app->mil.config(), g.type);
                    const int uy = oy + kMilPanelY + 118 + static_cast<int>(ui) * 13;
                    engine::military::draw_unit_icon(app->renderer, g.type, tx, uy - 1, kTextBrass, 1);
                    char uline[96];
                    std::snprintf(uline, sizeof(uline), "%s x%d (HP:%d A:%d D:%d)",
                                  ud.name_es, g.quantity, g.hp_total, ud.attack * g.quantity, ud.defense * g.quantity);
                    draw_bitmap_text(app->renderer, tx + 11, uy, uline, kTextCream, 1, maxw - 12);
                }

                auto draw_btn_lbl = [&](const HudButton& b, const char* lbl, bool active, Color text_c) {
                    const HudButton shifted{b.x + ox, b.y + oy, b.w, b.h, lbl};
                    draw_button(app->renderer, shifted, active, kBtnIdle, kBtnActive, kBarBorder, text_c);
                };
                const bool is_land = (sa->domain == engine::military::UnitDomain::Land);
                const bool is_naval = (sa->domain == engine::military::UnitDomain::Naval);
                const bool is_air = (sa->domain == engine::military::UnitDomain::Air);
                const bool is_balloon = is_air && app->mil.is_observation_balloon_only(*sa);
                const bool is_carrying = is_naval && sa->is_carrying_troops();
                const bool has_ranged = !is_balloon && (app->mil.army_bombard_range_px(sa->id) > 1.0f);
                bool has_fighter = false;
                if (is_air && !is_balloon) {
                    for (const auto& ug : sa->units) {
                        if (ug.quantity > 0 && ug.type == engine::military::UnitType::Fighter) {
                            has_fighter = true;
                            break;
                        }
                    }
                }

                // Fila 1: movimiento / ataque / detener / retirada
                draw_btn_lbl(kMilBtnMoveMode,
                             is_naval ? "ZARPAR" : (is_air ? (is_balloon ? "MOV./EMB" : "REUBIC.") : "ORD.MOV"),
                             app->mil_target_mode == MilTargetMode::Move,
                             is_naval ? Color{108, 212, 240, 255} : (is_air ? Color{118, 224, 192, 255} : kTextBrass));
                if (!is_balloon) {
                    const char* atk_lbl = is_naval ? (has_ranged ? "BOMB." : "SIN CAÑ")
                                        : is_air   ? "ATQ.DIR"
                                                   : (has_ranged ? "ATQ.DIS" : "SIN ART");
                    draw_btn_lbl(kMilBtnAtkMode, atk_lbl,
                                 app->mil_target_mode == MilTargetMode::RangedAttack,
                                 (has_ranged || (is_air && !is_balloon)) ? kTextWarn : kTextMuted);
                }
                draw_btn_offset(kMilBtnCancel, false, kTextCream);
                if (!is_balloon) {
                    draw_btn_offset(kMilBtnRetreat, false, kTextWarn);
                }

                // Fila 2: dividir / fusionar / marcha forzada (solo tierra) / disolver
                draw_btn_offset(kMilBtnSplit, false, kTextCream);
                draw_btn_offset(kMilBtnMerge, false, kTextCream);
                if (is_land) {
                    draw_btn_offset(kMilBtnForceMarch, sa->forced_march, sa->forced_march ? Color{246, 184, 72, 255} : kTextCream);
                }
                draw_btn_offset(kMilBtnDestroy, false, kTextWarn);

                // Fila 3: postura (tierra/naval) / guarnición (tierra) o desembarco (naval con carga) / mov+atq (tierra) / escala (tierra/naval)
                if (is_land || is_naval) {
                    draw_btn_offset(kMilBtnPosture, sa->posture != engine::military::CombatPosture::Defensive,
                                    sa->posture == engine::military::CombatPosture::Offensive ? kTextWarn :
                                    sa->posture == engine::military::CombatPosture::Passive ? Color{108, 212, 240, 255} : kTextGood);
                }
                if (is_carrying) {
                    draw_btn_lbl(kMilBtnGarrison, "DESEMB.",
                                 app->mil_target_mode == MilTargetMode::Disembark,
                                 Color{118, 240, 152, 255});
                } else if (is_land) {
                    draw_btn_offset(kMilBtnGarrison, sa->garrison_mode, sa->garrison_mode ? Color{118, 224, 128, 255} : kTextCream);
                }
                if (is_land) {
                    draw_btn_offset(kMilBtnAtkMove, app->mil_target_mode == MilTargetMode::AttackMove, kTextWarn);
                }
                if (is_land || is_naval) {
                    draw_btn_lbl(kMilBtnWaypoint, is_naval ? "ESCALA" : "WAYPT",
                                 app->mil_target_mode == MilTargetMode::AddWaypoint,
                                 Color{108, 212, 240, 255});
                }

                // Fila 4: patrulla/interceptación (solo aire/globo) / cancelar todo / limpiar escalas (tierra/naval)
                if (is_air) {
                    draw_btn_lbl(kMilBtnAirPatrol, is_balloon ? "RECON." : "PATR.",
                                 app->mil_target_mode == MilTargetMode::AirPatrol,
                                 is_balloon ? Color{96, 212, 236, 255} : Color{118, 224, 192, 255});
                    if (!is_balloon) {
                        draw_btn_lbl(kMilBtnAirInterc, has_fighter ? "INTERC." : "NO CAZA",
                                     app->mil_target_mode == MilTargetMode::AirIntercept,
                                     has_fighter ? kTextBrass : kTextMuted);
                    }
                }
                draw_btn_offset(kMilBtnCancelAll, false, kTextWarn);
                if (is_land || is_naval) {
                    draw_btn_offset(kMilBtnClrWp, false, kTextCream);
                }
            }
        } else if (app->mil_tab == MilTab::Recruit) {
            draw_btn_offset(kMilBtnUnitPrev, false, kTextCream);
            draw_btn_offset(kMilBtnUnitNext, false, kTextCream);
            const auto ut = static_cast<engine::military::UnitType>(app->recruit_unit_index);
            const auto& ud = engine::military::unit_def(app->mil.config(), ut);
            char uh[64];
            std::snprintf(uh, sizeof(uh), "%s (%s)", ud.name_es, engine::military::domain_name_es(ud.domain));
            draw_bitmap_text(app->renderer, tx + 24, oy + kMilPanelY + 41, uh, kTextBrass, 1, 222);

            Color nat_col{96, 128, 160, 255};
            if (app->selected_nation < app->world.nations.size()) {
                nat_col = app->world.nations[app->selected_nation].color;
            }
            const SDL_Rect spr_bg{tx, oy + kMilPanelY + 54, 48, 48};
            set_color(app->renderer, Color{26, 32, 38, 255});
            SDL_RenderFillRect(app->renderer, &spr_bg);
            set_color(app->renderer, Color{74, 86, 78, 255});
            SDL_RenderDrawRect(app->renderer, &spr_bg);
            engine::military::draw_unit_sprite_16bit(app->renderer, ut, tx, oy + kMilPanelY + 54, nat_col, 2);

            char st1[96], st2[96];
            const int u_kmh = static_cast<int>(std::lround(
                static_cast<double>(ud.speed_px_per_hour) * static_cast<double>(app->mil.config().map_km_per_px)));
            std::snprintf(st1, sizeof(st1), "HP:%d ATQ:%d DEF:%d VEL:%.1f(%dkm/h)",
                          ud.max_hp, ud.attack, ud.defense,
                          static_cast<double>(ud.speed_px_per_hour), u_kmh);
            std::snprintf(st2, sizeof(st2), "ALC:%u PROD:%dh %s",
                          static_cast<unsigned>(ud.range_hops),
                          ud.production_time_seconds / 3600,
                          ud.requires_coast ? "[COSTA]" : "");
            const int info_x = tx + 54;
            const int info_w = maxw - 54;
            draw_bitmap_text(app->renderer, info_x, oy + kMilPanelY + 56, st1, kTextCream, 1, info_w);
            draw_bitmap_text(app->renderer, info_x, oy + kMilPanelY + 68, st2, ud.requires_coast ? Color{108, 212, 240, 255} : kTextMuted, 1, info_w);

            {
                const std::string desc_str(ud.description_es);
                const std::size_t max_chars = 33U;
                if (desc_str.size() <= max_chars) {
                    draw_bitmap_text(app->renderer, info_x, oy + kMilPanelY + 80, ud.description_es, kTextMuted, 1, info_w);
                } else {
                    std::size_t cut = desc_str.rfind(' ', max_chars);
                    if (cut == std::string::npos || cut < 14U) cut = max_chars;
                    const std::string l_a = desc_str.substr(0, cut);
                    const std::string l_b = desc_str.substr(cut + (desc_str[cut] == ' ' ? 1U : 0U));
                    draw_bitmap_text(app->renderer, info_x, oy + kMilPanelY + 80, l_a.c_str(), kTextMuted, 1, info_w);
                    draw_bitmap_text(app->renderer, info_x, oy + kMilPanelY + 90, l_b.c_str(), kTextMuted, 1, info_w);
                }
            }

            const auto cost = app->mil.calculate_unit_cost(ut, app->recruit_qty);
            char c1[96], c2[96], m1[96];
            std::snprintf(c1, sizeof(c1), "COSTE x%d: GRA:%lld PES:%lld MAD:%lld HIE:%lld",
                          app->recruit_qty,
                          static_cast<long long>(cost[0]),
                          static_cast<long long>(cost[1]),
                          static_cast<long long>(cost[2]),
                          static_cast<long long>(cost[3]));
            std::snprintf(c2, sizeof(c2), "CAR:%lld PET:%lld GAS:%lld DIN:%lld$",
                          static_cast<long long>(cost[4]),
                          static_cast<long long>(cost[5]),
                          static_cast<long long>(cost[6]),
                          static_cast<long long>(cost[7]));
            std::snprintf(m1, sizeof(m1), "MANT/D: G:%lld P:%lld C:%lld O:%lld Ga:%lld $:%lld",
                          static_cast<long long>(ud.upkeep_per_cycle[0]),
                          static_cast<long long>(ud.upkeep_per_cycle[1]),
                          static_cast<long long>(ud.upkeep_per_cycle[4]),
                          static_cast<long long>(ud.upkeep_per_cycle[5]),
                          static_cast<long long>(ud.upkeep_per_cycle[6]),
                          static_cast<long long>(ud.upkeep_per_cycle[7]));
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 106, c1, kTextCream, 1, maxw);
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 118, c2, kTextCream, 1, maxw);
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 132, m1, kTextBrass, 1, maxw);

            const std::uint16_t pid = app->render_opts.selected_province;
            if (pid < app->world.provinces.size()) {
                const auto& pr = app->world.provinces[pid];
                const bool afford = app->mil.can_afford_units(pr.nation_id, ut, app->recruit_qty);
                char pl[96];
                std::snprintf(pl, sizeof(pl), "DEST: %.22s (%s)", pr.name.c_str(), pr.is_coastal ? "COSTA" : "INT.");
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 148, pl, kTextCream, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 162,
                                 afford ? "FONDOS SUFICIENTES" : "FONDOS INSUFICIENTES",
                                 afford ? kTextGood : kTextWarn, 1, maxw);
            } else {
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 150, "SELECCIONA UNA PROVINCIA EN EL MAPA", kTextWarn, 1, maxw);
            }

            char ord_info[64];
            std::snprintf(ord_info, sizeof(ord_info), "ÓRDENES EN CURSO: %zu", app->mil.production_orders().size());
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 176, ord_info, kTextMuted, 1, maxw);

            draw_btn_offset(kMilBtnQty1, app->recruit_qty == 1, kTextCream);
            draw_btn_offset(kMilBtnQty5, app->recruit_qty == 5, kTextCream);
            draw_btn_offset(kMilBtnRecruit, true, kTextCream);
        } else if (app->mil_tab == MilTab::Amphibious) {
            draw_btn_offset(kMilBtnPrevArmy, false, kTextCream);
            draw_btn_offset(kMilBtnNextArmy, false, kTextCream);
            const auto* sa = app->mil.find_army(app->selected_army_id);
            if (sa == nullptr || !sa->is_alive()) {
                draw_bitmap_text(app->renderer, tx + 22, oy + kMilPanelY + 40, "SELECCIONA UNA FLOTA O EJÉRCITO", kTextMuted, 1, 224);
            } else {
                const bool is_nav = (sa->domain == engine::military::UnitDomain::Naval);
                const char* prov_name = (sa->location_province < app->world.provinces.size())
                                            ? app->world.provinces[sa->location_province].name.c_str()
                                            : (is_nav ? "ALTA MAR" : "?");
                const bool coastal = (sa->location_province < app->world.provinces.size()) &&
                                     app->world.provinces[sa->location_province].is_coastal;
                const char* zone_tag = coastal ? "PUERTO" : (is_nav ? "MAR" : "INT.");
                char hdr[96];
                std::snprintf(hdr, sizeof(hdr), "#%u %s", sa->id, sa->name.c_str());
                draw_bitmap_text(app->renderer, tx + 22, oy + kMilPanelY + 40, hdr, kTextBrass, 1, 224);

                char l1[96], l2[96];
                std::snprintf(l1, sizeof(l1), "UBIC: %.16s [%s]", prov_name, zone_tag);
                if (app->show_naval_graph) {
                    const auto& ns = app->mil.naval_graph().stats();
                    std::snprintf(l2, sizeof(l2), "G.MAR:%uN %uP %uE %uEST",
                                  ns.sea_nodes, ns.port_nodes, ns.total_edges, ns.strait_edges);
                } else {
                    std::snprintf(l2, sizeof(l2), "ANF: %s", engine::military::amphibious_state_es(sa->amphibious_state));
                }
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 56, l1, (coastal || is_nav) ? kTextGood : kTextWarn, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 68, l2,
                                 app->show_naval_graph ? Color{98, 228, 248, 255}
                                                       : (sa->amphibious_state == engine::military::AmphibiousState::Landing ? kTextWarn : kTextCream),
                                 1, maxw);

                if (is_nav) {
                    const int cap_tot = sa->transport_capacity_total(app->mil.config());
                    const int cap_use = sa->cargo_used(app->mil.config());
                    char cp[96];
                    std::snprintf(cp, sizeof(cp), "CAPACIDAD: %d / %d  (LIBRE: %d)", cap_use, cap_tot, std::max(0, cap_tot - cap_use));
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 82, cp,
                                     cap_tot > 0 ? Color{118, 224, 128, 255} : kTextWarn, 1, maxw);
                    // Barra visual de capacidad de carga
                    const SDL_Rect bar_bg{tx, oy + kMilPanelY + 94, maxw, 6};
                    set_color(app->renderer, kInkShadow);
                    SDL_RenderFillRect(app->renderer, &bar_bg);
                    if (cap_tot > 0 && cap_use > 0) {
                        const int fw = std::min(maxw, (cap_use * maxw) / cap_tot);
                        const SDL_Rect bar_fg{tx, oy + kMilPanelY + 94, fw, 6};
                        set_color(app->renderer, cap_use >= cap_tot ? kTextWarn : Color{118, 224, 128, 255});
                        SDL_RenderFillRect(app->renderer, &bar_fg);
                    }
                    if (sa->naval_route.size() >= 2U) {
                        const char* dst_lbl = (sa->destination_province < app->world.provinces.size())
                                                  ? app->world.provinces[sa->destination_province].name.c_str()
                                                  : "ALTA MAR";
                        char rt[96];
                        if (sa->has_naval_goal_pos && sa->destination_province >= app->world.provinces.size()) {
                            std::snprintf(rt, sizeof(rt), "RUMBO LIBRE -> ALTA MAR");
                        } else {
                            std::snprintf(rt, sizeof(rt), "RUMBO -> %.24s", dst_lbl);
                        }
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, rt, Color{108, 212, 240, 255}, 1, maxw);
                    } else if (sa->destination_province < app->world.provinces.size()) {
                        char rt[96];
                        std::snprintf(rt, sizeof(rt), "RUMBO -> %.22s",
                                      app->world.provinces[sa->destination_province].name.c_str());
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, rt, Color{108, 212, 240, 255}, 1, maxw);
                    } else if (const auto* op = app->mil.find_amphibious_op_for_army(sa->id)) {
                        const std::int64_t rem_s = std::max<std::int64_t>(0, op->eta_time - app->sim.current_time());
                        char et[96];
                        std::snprintf(et, sizeof(et), "OP. %s (ETA: %.1f h)",
                                      op->is_disembark ? (op->hostile_landing ? "ASALTO" : "DESEMB.") : "EMBARQ.",
                                      static_cast<double>(rem_s) / 3600.0);
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, et, kTextWarn, 1, maxw);
                    } else {
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 104, "TROPAS EMBARCADAS:", kTextMuted, 1, maxw);
                    }

                    int cy = oy + kMilPanelY + 118;
                    if (sa->embarked_forces.empty()) {
                        draw_bitmap_text(app->renderer, tx, cy, "BUQUE VACÍO (SIN TROPAS A BORDO)", kTextMuted, 1, maxw);
                    } else {
                        for (const auto& ef : sa->embarked_forces) {
                            char fl[96];
                            std::snprintf(fl, sizeof(fl), "F.#%u MOR:%d EXP:%d", ef.army_id, ef.morale, ef.experience);
                            draw_bitmap_text(app->renderer, tx, cy, fl, kTextBrass, 1, maxw);
                            cy += 11;
                            for (std::size_t ui = 0; ui < ef.units.size() && cy < oy + kMilPanelY + 180; ++ui) {
                                const auto& g = ef.units[ui];
                                const auto& ud = engine::military::unit_def(app->mil.config(), g.type);
                                engine::military::draw_unit_icon(app->renderer, g.type, tx, cy - 1, Color{118, 224, 128, 255}, 1);
                                char ul[96];
                                std::snprintf(ul, sizeof(ul), "%s x%d (HP:%d PESO:%d)",
                                              ud.name_es, g.quantity, g.hp_total, g.quantity * ud.cargo_weight);
                                draw_bitmap_text(app->renderer, tx + 11, cy, ul, kTextCream, 1, maxw - 12);
                                cy += 12;
                            }
                        }
                    }
                } else {
                    const std::uint32_t tfid = app->mil.find_available_transport_in_province(sa->owner_nation, sa->location_province);
                    std::int32_t wt = 0;
                    for (const auto& g : sa->units) {
                        wt += g.quantity * engine::military::unit_def(app->mil.config(), g.type).cargo_weight;
                    }
                    char wl[96];
                    std::snprintf(wl, sizeof(wl), "PESO EMBARQUE TOTAL: %d", wt);
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 86, wl, kTextBrass, 1, maxw);
                    if (tfid != engine::military::kInvalidMilitaryId) {
                        const auto* tf = app->mil.find_army(tfid);
                        char tl[96];
                        std::snprintf(tl, sizeof(tl), "FLOTA DISP.: #%u (%d/%d)",
                                      tfid,
                                      tf ? tf->cargo_used(app->mil.config()) : 0,
                                      tf ? tf->transport_capacity_total(app->mil.config()) : 0);
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 102, tl, Color{118, 224, 128, 255}, 1, maxw);
                    } else {
                        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 102, "SIN TRANSPORTE EN ESTA COSTA", kTextWarn, 1, maxw);
                    }
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 122, "USA EMB.TOD / EMB.1 PARA CARGAR.", kTextMuted, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 136, "USA SIG.FLOTA PARA VER TRANSPORTES.", kTextMuted, 1, maxw);
                }
            }
            draw_btn_offset(kMilBtnEmbAll, false, Color{118, 224, 128, 255});
            draw_btn_offset(kMilBtnEmbOne, false, kTextCream);
            draw_btn_offset(kMilBtnDisAll, false, kTextBrass);
            draw_btn_offset(kMilBtnDisOne, false, kTextCream);
            draw_btn_offset(kMilBtnAnfMove, app->mil_target_mode == MilTargetMode::Move, Color{108, 212, 240, 255});
            draw_btn_offset(kMilBtnAnfCanc, false, kTextWarn);
            draw_btn_offset(kMilBtnAnfFleet, false, kTextCream);
            draw_btn_offset(kMilBtnNavGraph, app->show_naval_graph, Color{98, 228, 248, 255});
        } else if (app->mil_tab == MilTab::Battles) {
            draw_btn_offset(kMilBtnLogPrev, false, kTextCream);
            draw_btn_offset(kMilBtnLogNext, false, kTextCream);
            char hdr[64];
            std::snprintf(hdr, sizeof(hdr), "ACTIVAS:%zu | INFORMES:%zu",
                          app->mil.active_battles().size(), app->mil.battle_report_count());
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 40, hdr, kTextBrass, 1, 210);

            int ry = oy + kMilPanelY + 56;
            for (std::size_t i = 0; i < app->mil.active_battles().size() && i < 2U; ++i) {
                const auto& b = app->mil.active_battles()[i];
                const char* pn = (b.province_id < app->world.provinces.size()) ? app->world.provinces[b.province_id].name.c_str() : "?";
                char bl[96];
                std::snprintf(bl, sizeof(bl), "[ACT%s] %.14s R:%d %s",
                              b.is_amphibious_assault ? "/ANF" : "", pn, b.rounds,
                              engine::military::terrain_name_es(b.terrain));
                draw_bitmap_text(app->renderer, tx, ry, bl, kTextWarn, 1, maxw);
                ry += 12;
            }
            const std::size_t cnt = app->mil.battle_report_count();
            if (cnt == 0U && app->mil.active_battles().empty()) {
                draw_bitmap_text(app->renderer, tx, ry + 8, "SIN COMBATES REGISTRADOS AÚN.", kTextMuted, 1, maxw);
                draw_bitmap_text(app->renderer, tx, ry + 22, "ORDENA MOVER UN EJÉRCITO A UN ENEMIGO.", kTextMuted, 1, maxw);
            } else {
                const std::size_t start = static_cast<std::size_t>(app->mil_log_page) * 4U;
                for (std::size_t k = 0; k < 4U && (start + k) < cnt; ++k) {
                    const auto* rep = app->mil.recent_battle(start + k);
                    if (rep == nullptr) continue;
                    const char* pn = (rep->target_province_id < app->world.provinces.size())
                                         ? app->world.provinces[rep->target_province_id].name.c_str()
                                         : "?";
                    char l1[96], l2[96];
                    std::snprintf(l1, sizeof(l1), "#%u %.12s %s%s%s",
                                  rep->battle_id, pn,
                                  engine::military::battle_outcome_es(rep->outcome),
                                  rep->is_amphibious_assault ? " [ANF]" : "",
                                  rep->province_captured ? " [OCUP]" : "");
                    if (rep->embarked_casualties > 0) {
                        std::snprintf(l2, sizeof(l2), "R:%d BAJ A:%d D:%d EMB:%d",
                                      rep->rounds, rep->attacker_total_lost, rep->defender_total_lost,
                                      rep->embarked_casualties);
                    } else {
                        std::snprintf(l2, sizeof(l2), "R:%d BAJ A:%d D:%d %s DEF%+d%%",
                                      rep->rounds, rep->attacker_total_lost, rep->defender_total_lost,
                                      engine::military::terrain_name_es(rep->terrain), rep->defender_bonus_pct);
                    }
                    draw_bitmap_text(app->renderer, tx, ry, l1, kTextCream, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, ry + 10, l2, kTextMuted, 1, maxw);
                    ry += 25;
                }
            }
        } else {
            // Tab TERR: Terreno táctico, infraestructura anti pay-to-win y historial
            draw_btn_offset(kMilBtnLogPrev, false, kTextCream);
            draw_btn_offset(kMilBtnLogNext, false, kTextCream);
            const std::uint16_t pid = app->render_opts.selected_province;
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 40, "TERRENO E INFRAESTRUCTURA", kTextBrass, 1, 210);
            const engine::military::ProvinceInfrastructure* pinfra = nullptr;
            bool is_coastal_sel = false;
            if (pid < app->world.provinces.size()) {
                const auto* ti = app->mil.province_terrain(pid);
                const auto tm = app->mil.terrain_modifier_for_province(pid);
                pinfra = app->mil.province_infrastructure(pid);
                is_coastal_sel = app->world.provinces[pid].is_coastal;
                const bool has_coal = app->mil.nation_has_coal_for_rail(app->world.provinces[pid].nation_id);
                const char* rail_st = (pinfra && pinfra->has_railroad) ? (has_coal ? "ACT(250%)" : "SIN CARBÓN")
                                                                        : ((pinfra && pinfra->railroad_building) ? "EN OBRA" : "NO");
                const char* port_st = (pinfra && pinfra->has_harbor) ? "SÍ(-50%)"
                                                                      : ((pinfra && pinfra->harbor_building) ? "EN OBRA" : "NO");
                char t1[96], t2[96], t3[96];
                std::snprintf(t1, sizeof(t1), "PROV: %.22s (%s)",
                              app->world.provinces[pid].name.c_str(),
                              is_coastal_sel ? "COSTA" : "INT.");
                std::snprintf(t2, sizeof(t2), "%s | VEL:%d%% ATQ:%d%% DEF:%d%%",
                              ti ? engine::military::terrain_name_es(ti->primary_terrain) : "?",
                              tm.land_speed_pct, tm.attacker_power_pct, tm.defender_power_pct);
                std::snprintf(t3, sizeof(t3), "FERRO:%s | PUERTO:%s", rail_st, port_st);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 55, t1, kTextCream, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 67, t2, kTextGood, 1, maxw);
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 79, t3,
                                 (pinfra && pinfra->has_railroad && !has_coal) ? kTextWarn : Color{118, 224, 192, 255}, 1, maxw);
            }
            const auto& md = app->mil.diagnostics();
            char ds1[96], ds2[96];
            std::snprintf(ds1, sizeof(ds1), "EJÉR:%zu BAT:%llu OCUP:%llu FER:%llu PUE:%llu",
                          app->mil.armies().size(),
                          static_cast<unsigned long long>(md.battles_finished),
                          static_cast<unsigned long long>(md.occupations_completed),
                          static_cast<unsigned long long>(md.railroads_built),
                          static_cast<unsigned long long>(md.harbors_built));
            std::snprintf(ds2, sizeof(ds2), "MANT:%llu ESC:%llu G.TR:%llu CHK:%08X",
                          static_cast<unsigned long long>(md.upkeep_cycles),
                          static_cast<unsigned long long>(md.upkeep_shortages),
                          static_cast<unsigned long long>(md.neutral_trespass_wars),
                          static_cast<unsigned int>(md.military_checksum & 0xFFFFFFFFULL));
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 95, ds1, kTextBrass, 1, maxw);
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 107, ds2, kTextMuted, 1, maxw);

            SDL_RenderDrawLine(app->renderer, ox + kMilPanelX + 4, oy + kMilPanelY + 121, ox + kMilPanelX + kMilPanelW - 4, oy + kMilPanelY + 121);
            draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 127, "HISTORIAL DE CAMBIOS TERRITORIALES:", kTextBrass, 1, maxw);
            const std::size_t tc = app->mil.territory_history_count();
            if (tc == 0U) {
                draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 143, "SIN OCUPACIONES REGISTRADAS.", kTextMuted, 1, maxw);
            } else {
                const std::size_t st = static_cast<std::size_t>(app->mil_log_page) * 4U;
                for (std::size_t k = 0; k < 4U && (st + k) < tc; ++k) {
                    const auto* r = app->mil.recent_territory_change(st + k);
                    if (r == nullptr) continue;
                    const char* pn = (r->province_id < app->world.provinces.size()) ? app->world.provinces[r->province_id].name.c_str() : "?";
                    const char* nn = (r->new_owner < app->world.nations.size()) ? app->world.nations[r->new_owner].name.c_str() : "?";
                    char hl[96];
                    std::snprintf(hl, sizeof(hl), "#%u %.14s -> %.14s", r->change_id, pn, nn);
                    draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 143 + static_cast<int>(k) * 14, hl, kTextCream, 1, maxw);
                }
            }
            const bool rail_dis = (pinfra == nullptr || pinfra->has_railroad || pinfra->railroad_building);
            const bool port_dis = (pinfra == nullptr || !is_coastal_sel || pinfra->has_harbor || pinfra->harbor_building);
            draw_btn_offset(kMilBtnBuildRail, pinfra != nullptr && pinfra->railroad_building,
                            rail_dis ? kTextMuted : Color{118, 224, 192, 255});
            draw_btn_offset(kMilBtnBuildHarbor, pinfra != nullptr && pinfra->harbor_building,
                            port_dis ? kTextMuted : Color{108, 212, 240, 255});
        }

        // Pie de estado militar común (último suceso en español)
        SDL_RenderDrawLine(app->renderer, ox + kMilPanelX + 4, oy + kMilPanelY + 272, ox + kMilPanelX + kMilPanelW - 4, oy + kMilPanelY + 272);
        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 280, app->mil.last_status_message(), kTextBrass, 1, maxw);
        char mfoot[64];
        std::snprintf(mfoot, sizeof(mfoot), "TECLA B: PANEL | ESC: CANCELAR ORDEN");
        draw_bitmap_text(app->renderer, tx, oy + kMilPanelY + 294, mfoot, kTextMuted, 1, maxw);
    }

    // 2c-bis. Panel de IA, Diplomacia, Inteligencia y Doctrina
    if (app->show_ai_panel && !app->world.nations.empty()) {
        const SDL_Rect apanel{ox + kAIPanelX, oy + kAIPanelY, kAIPanelW, kAIPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &apanel);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &apanel);
        SDL_RenderDrawLine(app->renderer, ox + kAIPanelX, oy + kAIPanelY + 15, ox + kAIPanelX + kAIPanelW, oy + kAIPanelY + 15);

        const std::uint8_t nid = (app->selected_nation < app->world.nations.size()) ? app->selected_nation : 0U;
        const auto* na = app->ai.nation_ai(nid);
        char ahdr[96];
        std::snprintf(ahdr, sizeof(ahdr), "IA/DIP/INT — %s (%s)",
                      app->world.nations[nid].name.c_str(),
                      (na && na->ai_controlled) ? "IA" : "JUG");
        draw_bitmap_text(app->renderer, ox + kAIPanelX + 6, oy + kAIPanelY + 4, ahdr, kTextBrass, 1, kAIPanelW - 12);

        draw_btn_offset(kAIBtnTabRes, app->ai_tab == AITab::Summary, kTextCream);
        draw_btn_offset(kAIBtnTabDec, app->ai_tab == AITab::Decisions, kTextCream);
        draw_btn_offset(kAIBtnTabDip, app->ai_tab == AITab::Diplomacy, kTextCream);
        draw_btn_offset(kAIBtnTabInt, app->ai_tab == AITab::Intel, kTextCream);
        draw_btn_offset(kAIBtnTabDoc, app->ai_tab == AITab::Doctrine, kTextCream);
        if (is_devtools_enabled()) {
            draw_btn_offset(kAIBtnNatPrev, false, kTextBrass);
            draw_btn_offset(kAIBtnNatNext, false, kTextBrass);
            draw_btn_offset(kAIBtnStepD, false, kTextBrass);
            draw_btn_offset(kAIBtnAutoAll, app->ai_all_auto, app->ai_all_auto ? Color{120, 230, 140, 255} : kTextCream);
        }
        draw_btn_offset(kAIBtnClose, false, kTextMuted);

        const int tx = ox + kAIPanelX + 6;
        const int maxw = kAIPanelW - 12;
        const int body_y = oy + kAIPanelY + 38;

        if (app->ai_tab == AITab::Summary && na != nullptr) {
            const auto ev = app->ai.evaluate_nation_metrics(nid);
            const auto& pw = na->personality.weights();
            const auto& tr = na->threats.last_report();
            char ln[128];
            std::snprintf(ln, sizeof(ln), "PERFIL: %s | POP.GLOBAL: %d%%",
                          engine::ai::personality_name_es(na->personality.profile()),
                          ev.global_popularity);
            draw_bitmap_text(app->renderer, tx, body_y, ln, kTextBrass, 1, maxw);

            std::snprintf(ln, sizeof(ln), "EXP:%d DEF:%d ECO:%d MIL:%d DIP:%d OPO:%d",
                          pw.expansion, pw.defense, pw.economy, pw.military, pw.diplomacy, pw.opportunism);
            draw_bitmap_text(app->renderer, tx, body_y + 13, ln, kTextCream, 1, maxw);

            std::snprintf(ln, sizeof(ln), "PROV:%d UDS:%d FZA:%d SAL:%lld DIN:%lld",
                          ev.province_count, ev.total_units, ev.total_strength,
                          static_cast<long long>(ev.econ_balance), static_cast<long long>(ev.money_stock));
            draw_bitmap_text(app->renderer, tx, body_y + 27, ln, kTextCream, 1, maxw);

            std::snprintf(ln, sizeof(ln), "PLAN ECO: %s", na->last_econ_plan.summary);
            draw_bitmap_text(app->renderer, tx, body_y + 41, ln, kTextMuted, 1, maxw);

            std::snprintf(ln, sizeof(ln), "AMENAZA:%d/100 RATIO:%d%% FRENTES:%d 2FR:%s",
                          tr.total_threat_score, tr.power_ratio_pct, tr.active_war_fronts,
                          tr.two_front_risk ? "SÍ" : "NO");
            draw_bitmap_text(app->renderer, tx, body_y + 55, ln,
                             tr.two_front_risk ? Color{240, 120, 100, 255} : kTextCream, 1, maxw);

            draw_bitmap_text(app->renderer, tx, body_y + 71, "OBJETIVOS ACTIVOS:", kTextBrass, 1, maxw);
            const auto& goals = na->goals.goals();
            if (goals.empty()) {
                draw_bitmap_text(app->renderer, tx, body_y + 84, "(Pulse +1D para evaluar estrategia)", kTextMuted, 1, maxw);
            } else {
                for (std::size_t k = 0; k < std::min<std::size_t>(4U, goals.size()); ++k) {
                    std::snprintf(ln, sizeof(ln), "[%d] %s", goals[k].priority_score, engine::ai::goal_type_es(goals[k].type));
                    draw_bitmap_text(app->renderer, tx, body_y + 84 + static_cast<int>(k) * 12, ln, kTextCream, 1, maxw);
                }
            }

            draw_bitmap_text(app->renderer, tx, body_y + 138, "CAMPAÑAS ACTIVAS:", kTextBrass, 1, maxw);
            const auto& camps = na->planner.campaigns();
            if (camps.empty()) {
                draw_bitmap_text(app->renderer, tx, body_y + 151, "Ninguna operación militar en curso", kTextMuted, 1, maxw);
            } else {
                for (std::size_t k = 0; k < std::min<std::size_t>(3U, camps.size()); ++k) {
                    std::snprintf(ln, sizeof(ln), "#%u %s (%s, R:%d%%)",
                                  camps[k].campaign_id, engine::ai::campaign_kind_es(camps[k].kind),
                                  engine::ai::campaign_status_es(camps[k].status), camps[k].estimated_risk_pct);
                    draw_bitmap_text(app->renderer, tx, body_y + 151 + static_cast<int>(k) * 12, ln, kTextCream, 1, maxw);
                }
            }

            std::snprintf(ln, sizeof(ln), "DEC:%d REC:%d DIP:%d ESP:%d RET:%d ERR:%d",
                          ev.decisions_made, ev.units_recruited, ev.diplomatic_actions,
                          ev.espionage_ops_run, ev.retreats_ordered, ev.planning_errors);
            draw_bitmap_text(app->renderer, tx, body_y + 190, ln, kTextMuted, 1, maxw);
        } else if (app->ai_tab == AITab::Decisions && na != nullptr) {
            const std::size_t total = na->decisions.count();
            const std::size_t per_pg = 5U;
            const std::size_t start = static_cast<std::size_t>(app->ai_page) * per_pg;
            draw_bitmap_text(app->renderer, tx, body_y, "DECISIONES RECIENTES Y MOTIVOS:", kTextBrass, 1, maxw);
            if (total == 0U) {
                draw_bitmap_text(app->renderer, tx, body_y + 16, "Sin decisiones aún. Pulse +1D o AUTO.", kTextMuted, 1, maxw);
            } else {
                for (std::size_t i = 0; i < per_pg && (start + i) < total; ++i) {
                    const auto* d = na->decisions.recent(start + i);
                    if (!d) continue;
                    const int ry = body_y + 14 + static_cast<int>(i) * 34;
                    char hl[128];
                    std::snprintf(hl, sizeof(hl), "[%s] P:%d ALT:%d %s",
                                  d->category, d->winning_score, d->alternatives_evaluated, d->doctrine_ref);
                    draw_bitmap_text(app->renderer, tx, ry, hl, kTextBrass, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, ry + 10, d->action_summary, kTextCream, 1, maxw);
                    if (std::strlen(d->action_summary) > 48) {
                        draw_bitmap_text(app->renderer, tx, ry + 20, d->action_summary + 48, kTextMuted, 1, maxw);
                    }
                }
            }
            draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
            draw_btn_offset(kAIBtnPgNext, false, kTextCream);
        } else if (app->ai_tab == AITab::Diplomacy) {
            auto& dip = app->ai.diplomacy();
            const std::size_t nc = app->world.nations.size();
            const std::uint8_t other = (app->ai_target_nation != nid && app->ai_target_nation < nc)
                                     ? app->ai_target_nation
                                     : static_cast<std::uint8_t>((nc > 1U) ? ((nid + 1U) % nc) : 0U);
            const char* other_name = (other < nc) ? app->world.nations[other].name.c_str() : "—";
            const char* my_name = (nid < nc) ? app->world.nations[nid].name.c_str() : "—";

            draw_btn_offset(kAIBtnDipSubRel, app->ai_dip_subview == 0, kTextCream);
            draw_btn_offset(kAIBtnDipSubProp, app->ai_dip_subview == 1, kTextBrass);
            draw_btn_offset(kAIBtnDipSubOff, app->ai_dip_subview == 2, kTextCream);
            draw_btn_offset(kAIBtnDipSubHist, app->ai_dip_subview == 3, kTextCream);
            draw_btn_offset(kAIBtnDipTgtPrev, false, kTextCream);
            draw_btn_offset(kAIBtnDipTgtNext, false, kTextCream);

            char hl[192];
            std::snprintf(hl, sizeof(hl), "OBJ: %.14s (%u/%zu)",
                          other_name, static_cast<unsigned>(other + 1U), nc);
            draw_bitmap_text(app->renderer, ox + kAIPanelX + 200, oy + kAIPanelY + 39, hl, kTextBrass, 1, 84);

            const int dy = body_y + 18;
            if (app->ai_dip_subview == 0) {
                const auto& rel = dip.relation(nid, other);
                const auto& meta = dip.political_meta(nid);
                const auto& ometa = dip.political_meta(other);
                std::snprintf(hl, sizeof(hl), "POP:%d%% GUER:%u ALIA:%u | %s",
                              dip.global_popularity(nid),
                              dip.count_active_wars(nid),
                              dip.count_allies(nid),
                              engine::ai::political_status_es(meta.status));
                draw_bitmap_text(app->renderer, tx, dy, hl, kTextBrass, 1, maxw);

                std::snprintf(hl, sizeof(hl), "CON %.12s (%s):", other_name, engine::ai::political_status_es(ometa.status));
                draw_bitmap_text(app->renderer, tx, dy + 14, hl, kTextCream, 1, maxw);

                Color rc = kTextCream;
                if (rel.state == engine::ai::DiplomaticState::War) rc = Color{240, 110, 95, 255};
                else if (rel.state == engine::ai::DiplomaticState::Alliance) rc = Color{115, 225, 145, 255};
                std::snprintf(hl, sizeof(hl), "ESTADO:%s OP:%+d CONF:%d FR:%u",
                              engine::ai::diplomatic_state_es(rel.state),
                              rel.opinion, rel.trust, rel.shared_borders);
                draw_bitmap_text(app->renderer, tx, dy + 28, hl, rc, 1, maxw);

                std::snprintf(hl, sizeof(hl), "DAS -> PASO:%s VIS:%s INT:%s EMB:%s",
                              dip.has_unilateral_rop(nid, other) ? "SÍ" : "NO",
                              dip.has_unilateral_vision(nid, other) ? "SÍ" : "NO",
                              dip.has_unilateral_intel(nid, other) ? "SÍ" : "NO",
                              dip.is_embargoed_by(nid, other) ? "SÍ" : "NO");
                draw_bitmap_text(app->renderer, tx, dy + 44, hl, kTextCream, 1, maxw);

                std::snprintf(hl, sizeof(hl), "REC <- PASO:%s VIS:%s INT:%s EMB:%s",
                              dip.has_unilateral_rop(other, nid) ? "SÍ" : "NO",
                              dip.has_unilateral_vision(other, nid) ? "SÍ" : "NO",
                              dip.has_unilateral_intel(other, nid) ? "SÍ" : "NO",
                              dip.is_embargoed_by(other, nid) ? "SÍ" : "NO");
                draw_bitmap_text(app->renderer, tx, dy + 58, hl, kTextMuted, 1, maxw);

                const auto treats = dip.active_treaties_between(nid, other);
                std::snprintf(hl, sizeof(hl), "TRATADOS VIGENTES: %zu | ROTOS: %u",
                              treats.size(), static_cast<unsigned>(rel.treaties_broken));
                draw_bitmap_text(app->renderer, tx, dy + 74, hl, kTextBrass, 1, maxw);

                const auto pend = dip.pending_proposals_for(nid);
                std::snprintf(hl, sizeof(hl), "PROPUESTAS ENTRANTES PENDIENTES: %zu (ver PROP.)", pend.size());
                draw_bitmap_text(app->renderer, tx, dy + 90, hl,
                                 pend.empty() ? kTextMuted : Color{255, 220, 110, 255}, 1, maxw);

                if (!app->ai_dip_status.empty()) {
                    draw_bitmap_text(app->renderer, tx, dy + 108, app->ai_dip_status.c_str(),
                                     Color{140, 225, 165, 255}, 1, maxw);
                }

                draw_bitmap_text(app->renderer, tx, dy + 126, "ÚLTIMOS EVENTOS:", kTextBrass, 1, maxw);
                for (std::size_t k = 0; k < std::min<std::size_t>(4U, dip.event_count()); ++k) {
                    const auto* ev = dip.recent_event(k);
                    if (!ev) continue;
                    draw_bitmap_text(app->renderer, tx, dy + 140 + static_cast<int>(k) * 12, ev->summary,
                                     ev->is_betrayal ? Color{240, 120, 90, 255} : kTextCream, 1, maxw);
                }

                draw_btn_offset(kAIBtnDipRop, dip.has_unilateral_rop(nid, other), kTextCream);
                draw_btn_offset(kAIBtnDipVis, dip.has_unilateral_vision(nid, other), kTextCream);
                draw_btn_offset(kAIBtnDipInt, dip.has_unilateral_intel(nid, other), kTextCream);
                draw_btn_offset(kAIBtnDipEmb, dip.is_embargoed_by(nid, other), Color{240, 140, 90, 255});
                draw_btn_offset(kAIBtnDipBreak, false, Color{240, 110, 95, 255});
                draw_btn_offset(kAIBtnDipWar, false, Color{240, 120, 100, 255});
                draw_btn_offset(kAIBtnDipPact, false, kTextCream);
            } else if (app->ai_dip_subview == 1) {
                const auto pend = dip.pending_proposals_for(nid);
                if (pend.empty()) {
                    app->ai_selected_proposal_id = 0;
                    draw_bitmap_text(app->renderer, tx, dy + 16, "Sin propuestas entrantes por revisar.", kTextMuted, 1, maxw);
                } else {
                    const std::size_t idx = std::min<std::size_t>(
                        static_cast<std::size_t>(std::max(0, app->ai_page)), pend.size() - 1U);
                    const auto& pr = pend[idx];
                    app->ai_selected_proposal_id = pr.proposal_id;
                    std::string fg, tg;
                    dip.describe_proposal(pr, fg, tg);
                    const char* fname = (pr.from_nation < nc) ? app->world.nations[pr.from_nation].name.c_str() : "—";

                    std::snprintf(hl, sizeof(hl), "PROPUESTA #%u (%zu/%zu) DE %.14s",
                                  pr.proposal_id, idx + 1U, pend.size(), fname);
                    draw_bitmap_text(app->renderer, tx, dy + 2, hl, kTextBrass, 1, maxw);

                    std::snprintf(hl, sizeof(hl), "TIPO: %s", engine::ai::proposal_kind_es(pr.kind));
                    draw_bitmap_text(app->renderer, tx, dy + 18, hl, kTextCream, 1, maxw);

                    std::snprintf(hl, sizeof(hl), "ENTREGA %.10s:", fname);
                    draw_bitmap_text(app->renderer, tx, dy + 36, hl, Color{130, 225, 160, 255}, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, dy + 48, fg.c_str(), kTextCream, 1, maxw);

                    std::snprintf(hl, sizeof(hl), "ENTREGA %.10s:", my_name);
                    draw_bitmap_text(app->renderer, tx, dy + 72, hl, Color{240, 175, 110, 255}, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, dy + 84, tg.c_str(), kTextCream, 1, maxw);

                    const std::int64_t rem_h = std::max<std::int64_t>(0, (pr.expires_time - app->sim.current_time()) / 3600);
                    std::snprintf(hl, sizeof(hl), "MOTIVO: %s", pr.reason);
                    draw_bitmap_text(app->renderer, tx, dy + 110, hl, kTextMuted, 1, maxw);
                    std::snprintf(hl, sizeof(hl), "EXPIRA EN: %lld H | DUR.: %lld D",
                                  static_cast<long long>(rem_h),
                                  static_cast<long long>(pr.terms.duration_seconds / engine::simulation::kSecondsPerDay));
                    draw_bitmap_text(app->renderer, tx, dy + 126, hl, kTextMuted, 1, maxw);
                }
                if (!app->ai_dip_status.empty()) {
                    draw_bitmap_text(app->renderer, tx, dy + 150, app->ai_dip_status.c_str(), kTextBrass, 1, maxw);
                }
                draw_btn_offset(kAIBtnDipAcc, false, Color{120, 230, 145, 255});
                draw_btn_offset(kAIBtnDipRej, false, Color{240, 120, 100, 255});
                draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
                draw_btn_offset(kAIBtnPgNext, false, kTextCream);
            } else if (app->ai_dip_subview == 2) {
                std::snprintf(hl, sizeof(hl), "OFERTA BILATERAL: %.12s -> %.12s", my_name, other_name);
                draw_bitmap_text(app->renderer, tx, dy, hl, kTextBrass, 1, maxw);

                std::snprintf(hl, sizeof(hl), "DINERO: %+lld (+=das, -=pides)", static_cast<long long>(app->ai_offer_money));
                draw_bitmap_text(app->renderer, tx, dy + 18, hl, kTextCream, 1, maxw);
                std::snprintf(hl, sizeof(hl), "COMIDA: %+lld (+=das, -=pides)", static_cast<long long>(app->ai_offer_food));
                draw_bitmap_text(app->renderer, tx, dy + 32, hl, kTextCream, 1, maxw);

                const char* pmode = (app->ai_offer_prov_mode == 1) ? "Ceder provincia selecc."
                                  : (app->ai_offer_prov_mode == 2) ? "Comprar 1a prov. objetivo"
                                  : "Sin provincias";
                std::snprintf(hl, sizeof(hl), "PROVINCIA: %s", pmode);
                draw_bitmap_text(app->renderer, tx, dy + 48, hl, kTextCream, 1, maxw);

                std::snprintf(hl, sizeof(hl), "CLÁUSULAS DAS: PASO:%s VIS:%s INT:%s",
                              app->ai_offer_rop ? "SÍ" : "NO",
                              app->ai_offer_vis ? "SÍ" : "NO",
                              app->ai_offer_intel ? "SÍ" : "NO");
                draw_bitmap_text(app->renderer, tx, dy + 64, hl, kTextCream, 1, maxw);

                std::snprintf(hl, sizeof(hl), "DURACIÓN TRATADO: %s",
                              (app->ai_offer_days == 0) ? "Indefinido" : (app->ai_offer_days == 7 ? "7 días" : "30 días"));
                draw_bitmap_text(app->renderer, tx, dy + 80, hl, kTextMuted, 1, maxw);

                if (!app->ai_dip_status.empty()) {
                    draw_bitmap_text(app->renderer, tx, dy + 114, app->ai_dip_status.c_str(), kTextBrass, 1, maxw);
                }

                draw_btn_offset(kAIBtnOffMonM, false, kTextCream);
                draw_btn_offset(kAIBtnOffMonP, false, kTextCream);
                draw_btn_offset(kAIBtnOffFodM, false, kTextCream);
                draw_btn_offset(kAIBtnOffFodP, false, kTextCream);
                draw_btn_offset(kAIBtnOffProv, app->ai_offer_prov_mode != 0, kTextCream);
                draw_btn_offset(kAIBtnOffDur, app->ai_offer_days != 0, kTextCream);
                draw_btn_offset(kAIBtnOffRop, app->ai_offer_rop, kTextCream);
                draw_btn_offset(kAIBtnOffVis, app->ai_offer_vis, kTextCream);
                draw_btn_offset(kAIBtnOffInt, app->ai_offer_intel, kTextCream);
                draw_btn_offset(kAIBtnOffSend, false, Color{120, 230, 145, 255});
            } else {
                const std::size_t total = dip.agreement_history_count();
                const std::size_t per_pg = 4U;
                const std::size_t start = static_cast<std::size_t>(std::max(0, app->ai_page)) * per_pg;
                std::snprintf(hl, sizeof(hl), "HISTORIAL DE ACUERDOS (%zu):", total);
                draw_bitmap_text(app->renderer, tx, dy, hl, kTextBrass, 1, maxw);
                if (total == 0U) {
                    draw_bitmap_text(app->renderer, tx, dy + 18, "Sin acuerdos resueltos aún.", kTextMuted, 1, maxw);
                } else {
                    for (std::size_t i = 0; i < per_pg && (start + i) < total; ++i) {
                        const auto* hr = dip.recent_agreement(start + i);
                        if (!hr) continue;
                        const int ry = dy + 15 + static_cast<int>(i) * 42;
                        const char* fn = (hr->from_nation < nc) ? app->world.nations[hr->from_nation].name.c_str() : "—";
                        const char* tn = (hr->to_nation < nc) ? app->world.nations[hr->to_nation].name.c_str() : "—";
                        std::snprintf(hl, sizeof(hl), "#%u [%s] %.9s <-> %.9s",
                                      hr->agreement_id, engine::ai::agreement_outcome_es(hr->outcome), fn, tn);
                        Color oc = kTextCream;
                        if (hr->outcome == engine::ai::AgreementOutcome::Breached ||
                            hr->outcome == engine::ai::AgreementOutcome::FailedValidation) {
                            oc = Color{240, 110, 95, 255};
                        } else if (hr->outcome == engine::ai::AgreementOutcome::Accepted ||
                                   hr->outcome == engine::ai::AgreementOutcome::Completed) {
                            oc = Color{120, 225, 150, 255};
                        }
                        draw_bitmap_text(app->renderer, tx, ry, hl, oc, 1, maxw);
                        std::snprintf(hl, sizeof(hl), "A:%s", hr->from_gives);
                        draw_bitmap_text(app->renderer, tx, ry + 11, hl, kTextMuted, 1, maxw);
                        std::snprintf(hl, sizeof(hl), "B:%s", hr->to_gives);
                        draw_bitmap_text(app->renderer, tx, ry + 22, hl, kTextMuted, 1, maxw);
                    }
                }
                draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
                draw_btn_offset(kAIBtnPgNext, false, kTextCream);
            }
        } else if (app->ai_tab == AITab::Intel) {
            draw_btn_offset(kAIBtnIntSubOps, app->ai_int_subview == 0, kTextBrass);
            draw_btn_offset(kAIBtnIntSubRed, app->ai_int_subview == 1, kTextCream);
            draw_btn_offset(kAIBtnIntSubSab, app->ai_int_subview == 2, kTextCream);
            draw_btn_offset(kAIBtnIntSubDbg, app->ai_int_subview == 3, Color{150, 220, 255, 255});

            const std::size_t nc = app->world.nations.size();
            const std::uint8_t other = (app->ai_target_nation != nid && app->ai_target_nation < nc)
                                           ? app->ai_target_nation
                                           : static_cast<std::uint8_t>((nc > 1U) ? ((nid + 1U) % nc) : 0U);
            if (nc > 1U) {
                char ot[24];
                std::snprintf(ot, sizeof(ot), "OBJ:%.7s", app->world.nations[other].name.c_str());
                draw_bitmap_text(app->renderer, ox + kAIPanelX + 230, oy + kAIPanelY + 39, ot, kTextBrass, 1, 54);
                draw_btn_offset(kAIBtnDipTgtPrev, false, kTextCream);
                draw_btn_offset(kAIBtnDipTgtNext, false, kTextCream);
            }

            const int iy = body_y + 15;
            char hl[140];
            if (app->ai_int_subview == 0) {
                std::snprintf(hl, sizeof(hl), "OPS:%u | AGENTES:%zu | CAPTURADOS:%llu",
                              app->ai.intelligence().active_ops_count(nid),
                              app->ai.intelligence().active_agents_count(nid),
                              static_cast<unsigned long long>(app->ai.intelligence().agents_captured()));
                draw_bitmap_text(app->renderer, tx, iy, hl, kTextBrass, 1, maxw);
                draw_bitmap_text(app->renderer, tx, iy + 13, "NIEBLA DE GUERRA (VISTA LEGÍTIMA):", kTextMuted, 1, maxw);
                int row = 0;
                for (std::size_t j = 0; j < nc && row < 5; ++j) {
                    if (j == nid) continue;
                    const auto* fi = app->ai.intelligence().foreign_intel(nid, static_cast<std::uint8_t>(j));
                    if (!fi) continue;
                    std::snprintf(hl, sizeof(hl), "%.10s: %s C:%d%% FZ:%d DIN:%lld",
                                  app->world.nations[j].name.c_str(),
                                  engine::ai::knowledge_level_es(fi->level),
                                  fi->confidence_pct, fi->estimated_total_strength,
                                  static_cast<long long>(fi->estimated_money));
                    draw_bitmap_text(app->renderer, tx, iy + 26 + row * 13, hl, kTextCream, 1, maxw);
                    ++row;
                }
                draw_bitmap_text(app->renderer, tx, iy + 94, "REGISTRO DE ESPIONAJE:", kTextBrass, 1, maxw);
                for (std::size_t k = 0; k < std::min<std::size_t>(4U, app->ai.intelligence().event_count()); ++k) {
                    const auto* ie = app->ai.intelligence().recent_event(k);
                    if (!ie) continue;
                    draw_bitmap_text(app->renderer, tx, iy + 107 + static_cast<int>(k) * 12, ie->summary,
                                     ie->detected ? Color{240, 120, 90, 255} : kTextCream, 1, maxw);
                }
                draw_btn_offset(kAIBtnIntRec, false, kTextCream);
                draw_btn_offset(kAIBtnIntEco, false, kTextCream);
                draw_btn_offset(kAIBtnIntCnt, false, Color{120, 225, 225, 255});
                draw_btn_offset(kAIBtnIntSab, false, Color{240, 140, 80, 255});
            } else if (app->ai_int_subview == 1) {
                const auto my_agents = app->ai.intelligence().agents_of(nid);
                const auto mis = static_cast<engine::ai::AgentMissionType>(app->ai_int_mission);
                const auto tkind = static_cast<engine::ai::AgentTargetKind>(app->ai_int_target_kind);
                const auto& mcfg = app->ai.config().agent_missions[static_cast<std::size_t>(mis)];
                std::snprintf(hl, sizeof(hl), "RED: %zu AGENTES | MISIÓN: %s (%lld$/D R:%d%%)",
                              my_agents.size(),
                              engine::ai::agent_mission_es(mis),
                              static_cast<long long>(mcfg.daily_upkeep_money),
                              mcfg.base_detection_risk_pct);
                draw_bitmap_text(app->renderer, tx, iy, hl, kTextBrass, 1, maxw);
                std::snprintf(hl, sizeof(hl), "OBJETIVO: %s | PROV.MAPA: %s",
                              engine::ai::agent_target_kind_es(tkind),
                              (app->render_opts.selected_province < app->world.provinces.size())
                                  ? app->world.provinces[app->render_opts.selected_province].name.c_str()
                                  : "(auto país objetivo)");
                draw_bitmap_text(app->renderer, tx, iy + 13, hl, kTextMuted, 1, maxw);
                if (my_agents.empty()) {
                    draw_bitmap_text(app->renderer, tx, iy + 34, "Sin agentes reclutados. Pulsa RECLUT. (90$).", kTextCream, 1, maxw);
                } else {
                    const std::size_t sel = static_cast<std::size_t>(app->ai_int_agent_index) % my_agents.size();
                    const std::size_t per_pg = 5U;
                    const std::size_t start = static_cast<std::size_t>(app->ai_page) * per_pg;
                    for (std::size_t i = 0U; i < per_pg && (start + i) < my_agents.size(); ++i) {
                        const auto& ag = my_agents[start + i];
                        const bool is_sel = ((start + i) == sel);
                        const char* pname = (ag.target_province < app->world.provinces.size())
                                                ? app->world.provinces[ag.target_province].name.c_str()
                                                : "Reserva";
                        std::snprintf(hl, sizeof(hl), "%s#%u [%s] %s @%.10s E:%d%% R:%d%%",
                                      is_sel ? ">" : " ",
                                      ag.agent_id,
                                      engine::ai::agent_state_es(ag.state),
                                      engine::ai::agent_mission_es(ag.mission),
                                      pname,
                                      ag.efficiency_pct,
                                      ag.detection_risk_pct);
                        draw_bitmap_text(app->renderer, tx, iy + 28 + static_cast<int>(i) * 14, hl,
                                         is_sel ? Color{255, 225, 110, 255}
                                                : ((ag.state == engine::ai::AgentState::Captured) ? Color{240, 110, 95, 255} : kTextCream),
                                         1, maxw);
                    }
                }
                if (!app->ai_int_status.empty()) {
                    draw_bitmap_text(app->renderer, tx, iy + 124, app->ai_int_status.c_str(), kTextBrass, 1, maxw);
                }
                draw_btn_offset(kAIBtnAgRecl, false, Color{120, 230, 145, 255});
                draw_btn_offset(kAIBtnAgAsig, false, kTextBrass);
                draw_btn_offset(kAIBtnAgRet, false, kTextCream);
                draw_btn_offset(kAIBtnAgTras, false, Color{150, 210, 255, 255});
                draw_btn_offset(kAIBtnAgRec, false, Color{245, 175, 95, 255});
                draw_btn_offset(kAIBtnAgMis, false, kTextCream);
                draw_btn_offset(kAIBtnAgKind, false, kTextCream);
                draw_btn_offset(kAIBtnAgSelPrev, false, kTextCream);
                draw_btn_offset(kAIBtnAgSelNext, false, kTextCream);
                draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
                draw_btn_offset(kAIBtnPgNext, false, kTextCream);
            } else if (app->ai_int_subview == 2) {
                const auto* nv = app->ai.intelligence().nation_view(nid);
                const auto& sabs = app->ai.intelligence().active_sabotages();
                std::snprintf(hl, sizeof(hl), "SABOTAJES ACTIVOS: %zu | OBRAS:%zu | INTERCEP:%zu | MOV:%zu",
                              sabs.size(),
                              nv ? nv->observed_constructions.size() : 0U,
                              nv ? nv->intercepted_diplo.size() : 0U,
                              nv ? nv->prep_alerts.size() : 0U);
                draw_bitmap_text(app->renderer, tx, iy, hl, kTextBrass, 1, maxw);
                int ycur = iy + 15;
                for (std::size_t i = 0; i < std::min<std::size_t>(3U, sabs.size()); ++i) {
                    const auto& se = sabs[i];
                    const char* pname = (se.province_id < app->world.provinces.size())
                                            ? app->world.provinces[se.province_id].name.c_str()
                                            : "Prov";
                    std::snprintf(hl, sizeof(hl), "SAB %s @%s: Prod-%d%% Rec+%d%% Mor%d",
                                  se.is_military ? "MIL" : "ECO", pname,
                                  se.production_penalty_pct, se.recruit_delay_pct, se.morale_penalty);
                    draw_bitmap_text(app->renderer, tx, ycur, hl, Color{240, 150, 90, 255}, 1, maxw);
                    ycur += 13;
                }
                if (nv != nullptr) {
                    for (std::size_t i = 0; i < std::min<std::size_t>(2U, nv->observed_constructions.size()); ++i) {
                        const auto& oc = nv->observed_constructions[i];
                        std::snprintf(hl, sizeof(hl), "OBRA @Prov%u: Tipo%d Nv%d (%d%%) Cola:%d",
                                      oc.province_id, oc.active_building_type, oc.target_level, oc.progress_pct, oc.queue_count);
                        draw_bitmap_text(app->renderer, tx, ycur, hl, kTextCream, 1, maxw);
                        ycur += 13;
                    }
                    for (std::size_t i = 0; i < std::min<std::size_t>(2U, nv->intercepted_diplo.size()); ++i) {
                        const auto& di = nv->intercepted_diplo[i];
                        draw_bitmap_text(app->renderer, tx, ycur, di.summary, Color{150, 220, 255, 255}, 1, maxw);
                        ycur += 13;
                    }
                    for (std::size_t i = 0; i < std::min<std::size_t>(2U, nv->prep_alerts.size()); ++i) {
                        const auto& pa = nv->prep_alerts[i];
                        const char* oname = (pa.owner_nation < app->world.nations.size())
                                                ? app->world.nations[pa.owner_nation].name.c_str()
                                                : "Rival";
                        const char* opname = (pa.origin_province < app->world.provinces.size())
                                                 ? app->world.provinces[pa.origin_province].name.c_str()
                                                 : "?";
                        const char* dpname = (pa.destination_province < app->world.provinces.size())
                                                 ? app->world.provinces[pa.destination_province].name.c_str()
                                                 : opname;
                        std::snprintf(hl, sizeof(hl), "ALERTA MOV: %.9s %.8s->%.8s (Fz %d)",
                                      oname, opname, dpname, pa.estimated_strength);
                        draw_bitmap_text(app->renderer, tx, ycur, hl, Color{255, 210, 110, 255}, 1, maxw);
                        ycur += 13;
                    }
                }
                draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
                draw_btn_offset(kAIBtnPgNext, false, kTextCream);
            } else {
                const std::string dbg = app->ai.intelligence().build_debug_report_es(nid);
                draw_bitmap_text(app->renderer, tx, iy, "DEPURACIÓN DE INTELIGENCIA (ESPAÑOL):", kTextBrass, 1, maxw);
                std::size_t pos = 0U;
                int line_i = 0;
                const std::size_t skip = static_cast<std::size_t>(app->ai_page) * 6U;
                std::size_t cur_line = 0U;
                while (pos < dbg.size() && line_i < 11) {
                    const std::size_t nl = dbg.find('\n', pos);
                    const std::string line = (nl == std::string::npos) ? dbg.substr(pos) : dbg.substr(pos, nl - pos);
                    pos = (nl == std::string::npos) ? dbg.size() : (nl + 1U);
                    if (cur_line >= skip) {
                        draw_bitmap_text(app->renderer, tx, iy + 14 + line_i * 13, line.c_str(), kTextCream, 1, maxw);
                        ++line_i;
                    }
                    ++cur_line;
                }
                draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
                draw_btn_offset(kAIBtnPgNext, false, kTextCream);
            }
        } else if (app->ai_tab == AITab::Doctrine) {
            const auto& ents = app->ai.doctrine().entries();
            char hl[128];
            std::snprintf(hl, sizeof(hl), "DOCTRINA OFFLINE: %zu PRINCIPIOS (JSON+BASE)", ents.size());
            draw_bitmap_text(app->renderer, tx, body_y, hl, kTextBrass, 1, maxw);
            const std::size_t per_pg = 5U;
            const std::size_t start = static_cast<std::size_t>(app->ai_page) * per_pg;
            for (std::size_t i = 0; i < per_pg && (start + i) < ents.size(); ++i) {
                const auto& e = ents[start + i];
                const int ry = body_y + 15 + static_cast<int>(i) * 32;
                std::snprintf(hl, sizeof(hl), "#%u [%s] %s (P:%d C:%d%%)",
                              e.id, engine::ai::doctrine_category_es(e.category),
                              e.name.c_str(), e.priority, e.confidence_pct);
                draw_bitmap_text(app->renderer, tx, ry, hl, kTextBrass, 1, maxw);
                draw_bitmap_text(app->renderer, tx, ry + 10, e.description.c_str(), kTextCream, 1, maxw);
                std::snprintf(hl, sizeof(hl), "Fuente: %s", e.source.c_str());
                draw_bitmap_text(app->renderer, tx, ry + 20, hl, kTextMuted, 1, maxw);
            }
            draw_btn_offset(kAIBtnPgPrev, false, kTextCream);
            draw_btn_offset(kAIBtnPgNext, false, kTextCream);
        }

        SDL_RenderDrawLine(app->renderer, ox + kAIPanelX + 4, oy + kAIPanelY + 278,
                           ox + kAIPanelX + kAIPanelW - 4, oy + kAIPanelY + 278);
        char afoot[96];
        std::snprintf(afoot, sizeof(afoot), "Y: PANEL | TICKS:%llu ULT:%lluUS | ESC: CERRAR",
                      static_cast<unsigned long long>(app->ai.diagnostics().eval_ticks_total),
                      static_cast<unsigned long long>(app->ai.diagnostics().last_eval_us));
        draw_bitmap_text(app->renderer, tx, oy + kAIPanelY + 284, afoot, kTextMuted, 1, maxw);
    }

    // 2c. Panel flotante de Política Histórica y Eventos 1908–1914
    if (app->show_his_panel && !app->world.nations.empty()) {
        const SDL_Rect hpanel{ox + kHisPanelX, oy + kHisPanelY, kHisPanelW, kHisPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &hpanel);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &hpanel);
        SDL_RenderDrawLine(app->renderer, ox + kHisPanelX, oy + kHisPanelY + 15,
                           ox + kHisPanelX + kHisPanelW, oy + kHisPanelY + 15);

        const int tx = ox + kHisPanelX + 6;
        const int maxw = kHisPanelW - 12;
        const auto& pd = app->politics.diagnostics();
        char hhdr[120];
        std::snprintf(hhdr, sizeof(hhdr), "POLÍTICA 1908-1914 | TENSIÓN:%d%% | PEND:%zu",
                      pd.european_tension, app->politics.pending_event_count());
        draw_bitmap_text(app->renderer, tx, oy + kHisPanelY + 5, hhdr, kTextBrass, 1, maxw);

        draw_btn_offset(kHisBtnSubEvt, app->his_subview == 0, kTextBrass);
        draw_btn_offset(kHisBtnSubStat, app->his_subview == 1, kTextCream);
        draw_btn_offset(kHisBtnSubLog, app->his_subview == 2, kTextCream);
        if (is_devtools_enabled()) {
            draw_btn_offset(kHisBtnNatPrev, false, kTextCream);
            draw_btn_offset(kHisBtnNatNext, false, kTextCream);
        }
        draw_btn_offset(kHisBtnClose, false, kTextCream);

        const int by0 = oy + kHisPanelY + 38;
        if (app->his_subview == 0) {
            const auto* pend = app->politics.active_pending_event();
            if (pend != nullptr) {
                const auto* def = engine::politics::HistoricalPoliticsSystem::find_event_def(pend->event_id);
                if (def != nullptr) {
                    const bool is_hyp = (def->origin == engine::politics::EventOrigin::Hypothetical);
                    char badge[120];
                    std::snprintf(badge, sizeof(badge), "[%s] %s",
                                  engine::politics::event_origin_es(def->origin), def->date_label);
                    draw_bitmap_text(app->renderer, tx, by0, badge,
                                     is_hyp ? Color{150, 210, 255, 255} : Color{255, 210, 110, 255}, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, by0 + 13,
                                     pend->dynamic_title[0] ? pend->dynamic_title : def->title,
                                     kTextCream, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, by0 + 27,
                                     pend->dynamic_summary[0] ? pend->dynamic_summary : def->summary,
                                     kTextCream, 1, maxw);
                    char meta[140];
                    std::snprintf(meta, sizeof(meta), "Fuente: %s", def->source_citation);
                    draw_bitmap_text(app->renderer, tx, by0 + 54, meta, kTextMuted, 1, maxw);
                    std::snprintf(meta, sizeof(meta), "Part.: %s", def->participants_label);
                    draw_bitmap_text(app->renderer, tx, by0 + 74, meta, kTextMuted, 1, maxw);
                    std::snprintf(meta, sizeof(meta), "Cond.: %s", def->conditions_label);
                    draw_bitmap_text(app->renderer, tx, by0 + 88, meta, kTextMuted, 1, maxw);

                    draw_bitmap_text(app->renderer, tx, by0 + 108, "OPCIONES Y EFECTOS:", kTextBrass, 1, maxw);
                    for (std::uint8_t ci = 0; ci < def->choice_count && ci < 3U; ++ci) {
                        char cline[160];
                        std::snprintf(cline, sizeof(cline), "%u) %s: %s",
                                      static_cast<unsigned>(ci + 1U),
                                      def->choices[ci].title,
                                      def->choices[ci].effect_preview);
                        draw_bitmap_text(app->renderer, tx, by0 + 122 + static_cast<int>(ci) * 24,
                                         cline, kTextCream, 1, maxw);
                    }
                    const HudButton b0{kHisBtnChoice0.x, kHisBtnChoice0.y, kHisBtnChoice0.w, kHisBtnChoice0.h, def->choices[0].button_label};
                    draw_btn_offset(b0, false, Color{120, 230, 145, 255});
                    if (def->choice_count > 1U) {
                        const HudButton b1{kHisBtnChoice1.x, kHisBtnChoice1.y, kHisBtnChoice1.w, kHisBtnChoice1.h, def->choices[1].button_label};
                        draw_btn_offset(b1, false, kTextBrass);
                    }
                    if (def->choice_count > 2U) {
                        const HudButton b2{kHisBtnChoice2.x, kHisBtnChoice2.y, kHisBtnChoice2.w, kHisBtnChoice2.h, def->choices[2].button_label};
                        draw_btn_offset(b2, false, Color{240, 140, 100, 255});
                    }
                }
            } else {
                const std::size_t total = engine::politics::HistoricalPoliticsSystem::catalog_size();
                char top[120];
                std::snprintf(top, sizeof(top), "SIN DECISIONES PENDIENTES | CATÁLOGO: %zu EVENTOS", total);
                draw_bitmap_text(app->renderer, tx, by0, top, kTextBrass, 1, maxw);
                draw_bitmap_text(app->renderer, tx, by0 + 12,
                                 "Offline determinista: tus decisiones pueden alterar la historia.",
                                 kTextMuted, 1, maxw);
                const std::size_t per_pg = 5U;
                const std::size_t start = static_cast<std::size_t>(app->his_page) * per_pg;
                for (std::size_t i = 0; i < per_pg && (start + i) < total; ++i) {
                    const auto* def = engine::politics::HistoricalPoliticsSystem::catalog_at(start + i);
                    if (!def) continue;
                    const bool fired = app->politics.has_event_fired(def->id);
                    const bool is_hyp = (def->origin == engine::politics::EventOrigin::Hypothetical);
                    const int ry = by0 + 28 + static_cast<int>(i) * 34;
                    char eline[140];
                    std::snprintf(eline, sizeof(eline), "%s [%s] %s",
                                  fired ? "[X]" : "[ ]",
                                  engine::politics::event_origin_es(def->origin),
                                  def->date_label);
                    draw_bitmap_text(app->renderer, tx, ry, eline,
                                     is_hyp ? Color{150, 210, 255, 255} : kTextBrass, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, ry + 10, def->title, kTextCream, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, ry + 20, def->source_citation, kTextMuted, 1, maxw);
                }
                draw_btn_offset(kHisBtnPgPrev, false, kTextCream);
                draw_btn_offset(kHisBtnPgNext, false, kTextCream);
            }
        } else if (app->his_subview == 1) {
            const std::uint8_t nid = (app->selected_nation < app->world.nations.size()) ? app->selected_nation : 0U;
            const auto& ns = app->politics.nation_politics(nid);
            const auto fx = engine::politics::status_effects_for(ns.status);
            char sl[140];
            std::snprintf(sl, sizeof(sl), "NACIÓN: %s", app->world.nations[nid].name.c_str());
            draw_bitmap_text(app->renderer, tx, by0, sl, kTextBrass, 1, maxw);
            std::snprintf(sl, sizeof(sl), "ESTATUS: %s (%s)",
                          engine::politics::archetype_name_es(fx.archetype),
                          fx.is_dependent ? "Dependiente" : "Soberana");
            draw_bitmap_text(app->renderer, tx, by0 + 14, sl, kTextCream, 1, maxw);
            draw_bitmap_text(app->renderer, tx, by0 + 28, fx.summary_es, kTextMuted, 1, maxw);

            if (fx.is_dependent && ns.suzerain_nation < app->world.nations.size()) {
                std::snprintf(sl, sizeof(sl), "METRÓPOLI: %s", app->world.nations[ns.suzerain_nation].name.c_str());
                draw_bitmap_text(app->renderer, tx, by0 + 48, sl, Color{255, 200, 120, 255}, 1, maxw);
                std::snprintf(sl, sizeof(sl), "AUTONOMÍA: %d%% | TRIBUTO: %d%% (ULT: %lld$)",
                              ns.autonomy_pct, ns.tribute_pct,
                              static_cast<long long>(ns.last_daily_tribute_money));
                draw_bitmap_text(app->renderer, tx, by0 + 64, sl, kTextCream, 1, maxw);
                std::snprintf(sl, sizeof(sl), "AGITACIÓN: %d%% | OBLIG. MILITAR: %s",
                              ns.independence_unrest_x10 / 10,
                              engine::politics::military_obligation_es(ns.military_obligation));
                draw_bitmap_text(app->renderer, tx, by0 + 80, sl,
                                 (ns.independence_unrest_x10 >= 650) ? Color{240, 120, 100, 255} : kTextCream,
                                 1, maxw);
                std::snprintf(sl, sizeof(sl), "TRIBUTO ACUM.: %lld$ | OBLIG. CUMPL.:%u NEG.:%u",
                              static_cast<long long>(ns.total_tribute_paid),
                              static_cast<unsigned>(ns.obligations_honored),
                              static_cast<unsigned>(ns.obligations_refused));
                draw_bitmap_text(app->renderer, tx, by0 + 96, sl, kTextMuted, 1, maxw);
                draw_btn_offset(kHisBtnAutonP, false, Color{120, 230, 145, 255});
                draw_btn_offset(kHisBtnTribM, false, kTextCream);
                draw_btn_offset(kHisBtnTribP, false, kTextBrass);
                draw_btn_offset(kHisBtnSuppress, false, Color{240, 140, 90, 255});
                draw_btn_offset(kHisBtnIndep, false, Color{150, 220, 255, 255});
            } else {
                const auto deps = app->politics.dependents_of(nid);
                std::snprintf(sl, sizeof(sl), "TERRITORIOS DEPENDIENTES: %zu", deps.size());
                draw_bitmap_text(app->renderer, tx, by0 + 50, sl, kTextBrass, 1, maxw);
                for (std::size_t i = 0; i < deps.size() && i < 6U; ++i) {
                    const auto did = deps[i];
                    const auto& dns = app->politics.nation_politics(did);
                    std::snprintf(sl, sizeof(sl), "- %s (%s) A:%d%% T:%d%% AG:%d%%",
                                  app->world.nations[did].name.c_str(),
                                  engine::politics::archetype_name_es(engine::politics::political_archetype(dns.status)),
                                  dns.autonomy_pct, dns.tribute_pct, dns.independence_unrest_x10 / 10);
                    draw_bitmap_text(app->renderer, tx, by0 + 66 + static_cast<int>(i) * 14, sl, kTextCream, 1, maxw);
                }
                if (deps.empty()) {
                    draw_bitmap_text(app->renderer, tx, by0 + 68, "Sin colonias, protectorados ni vasallos.", kTextMuted, 1, maxw);
                }
            }
            if (!app->his_status.empty()) {
                draw_bitmap_text(app->renderer, tx, by0 + 186, app->his_status.c_str(), kTextBrass, 1, maxw);
            }
        } else {
            const std::size_t lcnt = app->politics.log_count();
            char lh[120];
            std::snprintf(lh, sizeof(lh), "CRÓNICA: %zu (%u HIST. / %u HIP.) | TRIB.:%lld$",
                          lcnt, pd.historical_resolved, pd.hypothetical_resolved,
                          static_cast<long long>(pd.total_tribute_transferred));
            draw_bitmap_text(app->renderer, tx, by0, lh, kTextBrass, 1, maxw);
            const std::size_t per_pg = 5U;
            const std::size_t start = static_cast<std::size_t>(app->his_page) * per_pg;
            for (std::size_t i = 0; i < per_pg && (start + i) < lcnt; ++i) {
                const auto* rec = app->politics.recent_log(start + i);
                if (!rec) continue;
                const bool is_hyp = (rec->origin == engine::politics::EventOrigin::Hypothetical);
                const int ry = by0 + 16 + static_cast<int>(i) * 38;
                std::snprintf(lh, sizeof(lh), "%04d-%02d-%02d [%s] %s",
                              rec->date.year, rec->date.month, rec->date.day,
                              engine::politics::event_origin_es(rec->origin),
                              rec->resolved_by_player ? "(JUG)" : "(IA)");
                draw_bitmap_text(app->renderer, tx, ry, lh,
                                 is_hyp ? Color{150, 210, 255, 255} : kTextBrass, 1, maxw);
                draw_bitmap_text(app->renderer, tx, ry + 10, rec->title, kTextCream, 1, maxw);
                draw_bitmap_text(app->renderer, tx, ry + 20, rec->effect_summary, kTextMuted, 1, maxw);
            }
            if (lcnt == 0U) {
                draw_bitmap_text(app->renderer, tx, by0 + 24,
                                 "Aún no han ocurrido acontecimientos entre 1908 y 1914.", kTextMuted, 1, maxw);
            }
            draw_btn_offset(kHisBtnPgPrev, false, kTextCream);
            draw_btn_offset(kHisBtnPgNext, false, kTextCream);
        }

        SDL_RenderDrawLine(app->renderer, ox + kHisPanelX + 4, oy + kHisPanelY + 294,
                           ox + kHisPanelX + kHisPanelW - 4, oy + kHisPanelY + 294);
        draw_bitmap_text(app->renderer, tx, oy + kHisPanelY + 299,
                         "O: PANEL | OFFLINE DETERMINISTA | ESC: CERRAR", kTextMuted, 1, maxw);
    }

    // 2d. Panel flotante de Coaliciones, Índice de Poder y Victoria
    if (app->show_vic_panel && !app->world.nations.empty()) {
        const SDL_Rect vpanel{ox + kVicPanelX, oy + kVicPanelY, kVicPanelW, kVicPanelH};
        set_color(app->renderer, kBarBg);
        SDL_RenderFillRect(app->renderer, &vpanel);
        set_color(app->renderer, kBarBorder);
        SDL_RenderDrawRect(app->renderer, &vpanel);
        SDL_RenderDrawLine(app->renderer, ox + kVicPanelX, oy + kVicPanelY + 15,
                           ox + kVicPanelX + kVicPanelW, oy + kVicPanelY + 15);

        const int tx = ox + kVicPanelX + 6;
        const int maxw = kVicPanelW - 12;
        const auto& sum = app->victory.campaign_summary();
        const auto& vcfg = app->victory.config();
        char vhdr[140];
        std::snprintf(vhdr, sizeof(vhdr), "COALICIONES Y VICTORIA | DÍA %d | %s",
                      sum.elapsed_days, engine::victory::campaign_outcome_es(sum.outcome));
        draw_bitmap_text(app->renderer, tx, oy + kVicPanelY + 5, vhdr, kTextBrass, 1, maxw);

        draw_btn_offset(kVicBtnSubNat, app->vic_subview == 0, kTextBrass);
        draw_btn_offset(kVicBtnSubCol, app->vic_subview == 1, kTextCream);
        draw_btn_offset(kVicBtnSubHist, app->vic_subview == 2, kTextCream);
        const std::size_t nc = app->world.nations.size();
        const std::uint8_t other = (app->ai_target_nation != app->selected_nation && app->ai_target_nation < nc)
                                       ? app->ai_target_nation
                                       : static_cast<std::uint8_t>((nc > 1U) ? ((app->selected_nation + 1U) % nc) : 0U);
        if (nc > 1U) {
            char ob[28];
            std::snprintf(ob, sizeof(ob), "OBJ:%.7s", app->world.nations[other].name.c_str());
            draw_bitmap_text(app->renderer, ox + kVicPanelX + 206, oy + kVicPanelY + 21, ob, kTextMuted, 1, 80);
            draw_btn_offset(kVicBtnTgtPrev, false, kTextCream);
            draw_btn_offset(kVicBtnTgtNext, false, kTextCream);
        }
        draw_btn_offset(kVicBtnClose, false, kTextCream);

        const int by0 = oy + kVicPanelY + 38;
        if (app->vic_subview == 0) {
            const auto& nr = app->victory.national_ranking();
            std::snprintf(vhdr, sizeof(vhdr), "CLASIFICACIÓN NACIONAL (META INDIV: %d PV + %d%% TERR):",
                          vcfg.solo_vp_target, vcfg.solo_min_territory_pct);
            draw_bitmap_text(app->renderer, tx, by0, vhdr, kTextBrass, 1, maxw);
            const std::size_t per_pg = 7U;
            const std::size_t start = static_cast<std::size_t>(app->vic_page) * per_pg;
            for (std::size_t i = 0U; i < per_pg && (start + i) < nr.size(); ++i) {
                const auto& r = nr[start + i];
                const int ry = by0 + 16 + static_cast<int>(i) * 26;
                std::snprintf(vhdr, sizeof(vhdr), "#%d %s | PV:%d | PODER:%d | PR:%d (%d%%) %s",
                              r.rank, app->world.nations[r.nation_id].name.c_str(),
                              r.victory_points, r.power_index, r.province_count, r.territory_share_pct,
                              (r.nation_id == app->selected_nation) ? "[SEL]" : "");
                draw_bitmap_text(app->renderer, tx, ry, vhdr,
                                 (r.nation_id == app->selected_nation) ? Color{255, 225, 110, 255} : kTextCream, 1, maxw);
                std::snprintf(vhdr, sizeof(vhdr), "  T:%d M:%d Ed:%d Ec:%d Mil:%d Est:%d Dip:%d",
                              r.breakdown.territory_score, r.breakdown.morale_score,
                              r.breakdown.building_score, r.breakdown.economy_score,
                              r.breakdown.military_score, r.breakdown.stability_score,
                              r.breakdown.diplomatic_score);
                draw_bitmap_text(app->renderer, tx, ry + 11, vhdr, kTextMuted, 1, maxw);
            }
            draw_btn_offset(kVicBtnPgPrev, false, kTextCream);
            draw_btn_offset(kVicBtnPgNext, false, kTextCream);
        } else if (app->vic_subview == 1) {
            const auto& cr = app->victory.coalition_ranking();
            const auto pend = app->victory.pending_invitations_for(app->selected_nation);
            std::snprintf(vhdr, sizeof(vhdr), "COALICIONES ACTIVAS:%zu (META:%d PV + %d%% TERR) | INVIT:%zu",
                          cr.size(), vcfg.coalition_vp_target, vcfg.coalition_min_territory_pct, pend.size());
            draw_bitmap_text(app->renderer, tx, by0, vhdr, kTextBrass, 1, maxw);
            if (cr.empty()) {
                draw_bitmap_text(app->renderer, tx, by0 + 18, "No hay coaliciones activas. Pulsa CREAR para fundar una.", kTextMuted, 1, maxw);
            } else {
                const std::size_t per_pg = 5U;
                const std::size_t start = static_cast<std::size_t>(app->vic_page) * per_pg;
                for (std::size_t i = 0U; i < per_pg && (start + i) < cr.size(); ++i) {
                    const auto& c = cr[start + i];
                    const int ry = by0 + 16 + static_cast<int>(i) * 32;
                    std::snprintf(vhdr, sizeof(vhdr), "#%d %s | MIEMB:%zu | PV:%d | PODER:%d | TERR:%d%%",
                                  c.rank, c.name, c.active_member_count, c.combined_victory_points,
                                  c.combined_power_index, c.combined_territory_pct);
                    draw_bitmap_text(app->renderer, tx, ry, vhdr, kTextCream, 1, maxw);
                    const auto* full_c = app->victory.find_coalition(c.coalition_id);
                    if (full_c != nullptr) {
                        std::string mlist = "  Líder:" + app->world.nations[full_c->leader_nation].name + " | Miemb:";
                        for (std::size_t mi = 0; mi < full_c->members.size(); ++mi) {
                            if (mi > 0U) mlist += ",";
                            mlist += app->world.nations[full_c->members[mi]].name.substr(0, 5);
                        }
                        draw_bitmap_text(app->renderer, tx, ry + 11, mlist.c_str(), kTextMuted, 1, maxw);
                    }
                }
            }
            if (!app->vic_status.empty()) {
                draw_bitmap_text(app->renderer, tx, by0 + 188, app->vic_status.c_str(), kTextBrass, 1, maxw);
            }
            draw_btn_offset(kVicBtnColCreate, false, Color{120, 230, 145, 255});
            draw_btn_offset(kVicBtnColInvite, false, kTextBrass);
            draw_btn_offset(kVicBtnColAccept, !pend.empty(), Color{120, 230, 145, 255});
            draw_btn_offset(kVicBtnColReject, false, kTextCream);
            draw_btn_offset(kVicBtnColLeave, false, Color{240, 140, 90, 255});
            draw_btn_offset(kVicBtnColExpel, false, Color{240, 110, 95, 255});
            draw_btn_offset(kVicBtnColTarget, false, Color{150, 210, 255, 255});
            draw_btn_offset(kVicBtnColDiss, false, Color{240, 110, 95, 255});
            draw_btn_offset(kVicBtnPgPrev, false, kTextCream);
            draw_btn_offset(kVicBtnPgNext, false, kTextCream);
        } else {
            std::snprintf(vhdr, sizeof(vhdr), "RESUMEN: %s | RANGO:#%d | PV:%d | PICO PODER:%d | HIST:%zu",
                          engine::victory::campaign_outcome_es(sum.outcome),
                          sum.player_final_rank, sum.player_victory_points, sum.player_peak_power,
                          app->victory.result_history().size());
            draw_bitmap_text(app->renderer, tx, by0, vhdr, kTextBrass, 1, maxw);
            std::snprintf(vhdr, sizeof(vhdr), "EQUILIBRIO: MIN %d DÍAS | MIL>=%d | EST>=%d | SOSTENER %d CICLOS",
                          vcfg.min_campaign_days_for_victory, vcfg.min_military_pillar_score,
                          vcfg.min_stability_pillar_score, vcfg.required_hold_cycles);
            draw_bitmap_text(app->renderer, tx, by0 + 14, vhdr, kTextMuted, 1, maxw);
            const auto& hist = app->victory.result_history();
            if (hist.empty()) {
                draw_bitmap_text(app->renderer, tx, by0 + 36,
                                 "Aún no hay partidas concluidas en el historial.", kTextCream, 1, maxw);
            } else {
                const std::size_t per_pg = 5U;
                const std::size_t start = static_cast<std::size_t>(app->vic_page) * per_pg;
                for (std::size_t i = 0U; i < per_pg && (start + i) < hist.size(); ++i) {
                    const auto& rec = hist[hist.size() - 1U - (start + i)];
                    const int ry = by0 + 34 + static_cast<int>(i) * 30;
                    std::snprintf(vhdr, sizeof(vhdr), "#%u %s | GANADOR:%s | DÍA %d | PV:%d",
                                  rec.record_id, engine::victory::campaign_outcome_es(rec.outcome),
                                  rec.winner_label, rec.elapsed_days, rec.player_vp);
                    draw_bitmap_text(app->renderer, tx, ry, vhdr, kTextBrass, 1, maxw);
                    draw_bitmap_text(app->renderer, tx, ry + 11, rec.summary_es, kTextCream, 1, maxw);
                }
            }
            draw_btn_offset(kVicBtnPgPrev, false, kTextCream);
            draw_btn_offset(kVicBtnPgNext, false, kTextCream);
        }

        SDL_RenderDrawLine(app->renderer, ox + kVicPanelX + 4, oy + kVicPanelY + 298,
                           ox + kVicPanelX + kVicPanelW - 4, oy + kVicPanelY + 298);
        draw_bitmap_text(app->renderer, tx, oy + kVicPanelY + 303,
                         "Q: PANEL | PUNTUACIÓN DISCRETA DIARIA | ESC: CERRAR", kTextMuted, 1, maxw);
    }
    } // fin de paneles flotantes en mapa estratégico

    // 2d-end. Pantalla de Victoria o Derrota al finalizar la campaña
    if (!app->spectator_mode && app->victory.has_ended() && !app->vic_end_modal_dismissed &&
        !app->show_main_menu && !app->show_scenario_panel) {
        const auto& sum = app->victory.campaign_summary();
        const bool is_victory =
            (sum.outcome == engine::victory::CampaignOutcome::VictorySolo) ||
            (sum.outcome == engine::victory::CampaignOutcome::VictoryCoalition) ||
            (sum.outcome == engine::victory::CampaignOutcome::VictoryTimeLimit);
        const SDL_Rect bg{ox + kEndX, oy + kEndY, kEndW, kEndH};
        set_color(app->renderer, Color{16, 20, 26, 246});
        SDL_RenderFillRect(app->renderer, &bg);
        set_color(app->renderer, is_victory ? Color{230, 195, 95, 255} : Color{220, 90, 80, 255});
        SDL_RenderDrawRect(app->renderer, &bg);

        const int ex = ox + kEndX + 16;
        const int ew = kEndW - 32;
        draw_bitmap_text(app->renderer, ex, oy + kEndY + 14,
                         is_victory ? "¡VICTORIA DE CAMPAÑA!" : "DERROTA DE CAMPAÑA",
                         is_victory ? Color{255, 225, 110, 255} : Color{245, 110, 95, 255}, 2, ew);
        char eline[160];
        std::snprintf(eline, sizeof(eline), "RESULTADO: %s | GANADOR: %s",
                      engine::victory::campaign_outcome_es(sum.outcome), sum.winner_label);
        draw_bitmap_text(app->renderer, ex, oy + kEndY + 42, eline, kTextBrass, 1, ew);
        draw_bitmap_text(app->renderer, ex, oy + kEndY + 58, sum.end_reason_es, kTextCream, 1, ew);

        std::snprintf(eline, sizeof(eline),
                      "RESUMEN JUGADOR: RANGO #%d | PV:%d | PODER:%d (PICO %d) | PICO PROV:%d | DÍA %d",
                      sum.player_final_rank, sum.player_victory_points, sum.player_power_index,
                      sum.player_peak_power, sum.player_peak_provinces, sum.elapsed_days);
        draw_bitmap_text(app->renderer, ex, oy + kEndY + 86, eline, kTextCream, 1, ew);

        draw_bitmap_text(app->renderer, ex, oy + kEndY + 112, "CLASIFICACIÓN FINAL TOP 5:", kTextBrass, 1, ew);
        const auto& nr = app->victory.national_ranking();
        for (std::size_t i = 0; i < std::min<std::size_t>(5U, nr.size()); ++i) {
            const auto& r = nr[i];
            std::snprintf(eline, sizeof(eline), "#%d %s | PV:%d | PODER:%d | TERR:%d%%",
                          r.rank, app->world.nations[r.nation_id].name.c_str(),
                          r.victory_points, r.power_index, r.territory_share_pct);
            draw_bitmap_text(app->renderer, ex, oy + kEndY + 128 + static_cast<int>(i) * 14, eline, kTextCream, 1, ew);
        }
        std::snprintf(eline, sizeof(eline), "PARTIDAS EN HISTORIAL: %zu", app->victory.result_history().size());
        draw_bitmap_text(app->renderer, ex, oy + kEndY + 212, eline, kTextMuted, 1, ew);

        draw_btn_offset(kEndBtnNewGame, false, Color{120, 230, 145, 255});
        draw_btn_offset(kEndBtnHistory, false, kTextBrass);
        draw_btn_offset(kEndBtnContinue, false, kTextCream);
    }

    // 2d-defeat. Modal de Victoria en conflicto y botín naval/aéreo
    render_defeat_victory_modal(*app, ox, oy);

    // 2d. Modal Selector de Escenario y Modo
    render_scenario_modal(*app, ox, oy);

    // 2e. Menú principal / Asistente de campaña y selector de facciones 1908
    render_main_menu_wizard(*app, ox, oy);

    // 2e-bis. Modal de Opciones del menú principal
    if (app->show_main_menu && app->show_options_modal) {
        namespace hud = engine::runtime::hud;
        const int ox_m = ox + 300, oy_m = oy + 160, ow_m = 360, oh_m = 210;
        hud::fill_rc(app->renderer, ox_m - 6, oy_m - 6, ow_m + 12, oh_m + 12, Color{8, 12, 16, 175});
        hud::draw_panel(app->renderer, ox_m, oy_m, ow_m, oh_m, true);
        hud::draw_text(app->renderer, ox_m + 18, oy_m + 13, "OPCIONES", hud::kBrass, 260);
        hud::draw_button_box(app->renderer, ox_m + ow_m - 28, oy_m + 8, 20, 18, "X", false,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{300 + ow_m - 28, 168, 20, 18, "X"}), hud::kCream);
        hud::draw_text(app->renderer, ox_m + 24, oy_m + 46, "ESCALA DE PANTALLA:", hud::kMuted, 280);
        hud::draw_button_box(app->renderer, ox_m + 24, oy_m + 62, 150, 26, "AJUSTAR VENTANA",
                             app->display_scale_pref != 1, false, hud::kCream);
        hud::draw_button_box(app->renderer, ox_m + 186, oy_m + 62, 150, 26, "NATIVA 960x540",
                             app->display_scale_pref == 1, false, hud::kCream);
        hud::draw_button_box(app->renderer, ox_m + 24, oy_m + 104, 312, 26,
                             app->show_labels ? "ETIQUETAS DE MAPA: ACTIVADAS" : "ETIQUETAS DE MAPA: OCULTAS",
                             app->show_labels, false, hud::kCream);
        hud::draw_text(app->renderer, ox_m + 24, oy_m + 142, "F5: Guardado rápido | F9: Cargar | F1: Ayuda", hud::kMuted, 312);
        hud::draw_button_box(app->renderer, ox_m + 110, oy_m + 168, 140, 26, "LISTO", true, false, hud::kCream);
    }

    // 2e-ter. Modal de Configuración para Modo Espectador (Histórico vs Equilibrado / Provincias vírgenes)
    if (app->show_main_menu && app->show_spectator_setup_modal) {
        namespace hud = engine::runtime::hud;
        const bool is_1920_spec = (app->selected_scenario == engine::politics::ScenarioId::WorldInFlames1920);
        const int sx_m = ox + 250, sy_m = oy + 104, sw_m = 460, sh_m = 324;
        hud::fill_rc(app->renderer, sx_m - 6, sy_m - 6, sw_m + 12, sh_m + 12, Color{8, 12, 16, 195});
        hud::draw_panel(app->renderer, sx_m, sy_m, sw_m, sh_m, true);
        hud::draw_text(app->renderer, sx_m + 18, sy_m + 13, "MODO ESPECTADOR (IA vs IA) - CONFIGURACIÓN", hud::kBrass, 380);
        hud::draw_button_box(app->renderer, sx_m + sw_m - 28, sy_m + 8, 20, 18, "X", false,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{250 + sw_m - 28, 112, 20, 18, "X"}), hud::kCream);

        hud::draw_text(app->renderer, sx_m + 24, sy_m + 38, "ESCENARIO HISTÓRICO:", hud::kMuted, 320);
        hud::draw_button_box(app->renderer, sx_m + 24, sy_m + 56, 200, 26, "1908: VÍSPERAS",
                             !is_1920_spec,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{274, 160, 200, 26, ""}), hud::kBrass);
        hud::draw_button_box(app->renderer, sx_m + 236, sy_m + 56, 200, 26, "1920: MUNDO EN LLAMAS",
                             is_1920_spec,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{486, 160, 200, 26, ""}),
                             Color{240, 146, 92, 255});

        hud::draw_text(app->renderer, sx_m + 24, sy_m + 90, "NIVEL DE DETALLE DEL MAPA:", hud::kMuted, 320);
        hud::draw_button_box(app->renderer, sx_m + 24, sy_m + 108, 200, 26, "PROVINCIAS (N2)",
                             app->spectator_detail == engine::geo::AdminDetailLevel::Admin1,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{274, 212, 200, 26, ""}), hud::kCream);
        hud::draw_button_box(app->renderer, sx_m + 236, sy_m + 108, 200, 26, "PAÍSES (N1)",
                             app->spectator_detail == engine::geo::AdminDetailLevel::Country,
                             point_in_button(app->mouse_lx, app->mouse_ly, HudButton{486, 212, 200, 26, ""}), hud::kCream);

        hud::draw_text(app->renderer, sx_m + 24, sy_m + 148, "MODO DE PARTIDA:", hud::kMuted, 320);
        hud::draw_button_box(app->renderer, sx_m + 24, sy_m + 166, 412, 30,
                             is_1920_spec ? "MODO HISTÓRICO (1920)" : "MODO HISTÓRICO (1908)",
                             false, point_in_button(app->mouse_lx, app->mouse_ly, HudButton{274, 270, 412, 30, ""}), hud::kBrass);
        hud::draw_text(app->renderer, sx_m + 28, sy_m + 200,
                       is_1920_spec
                           ? "55 estados (1919-21), gripe española, outmap y colonias soberanos."
                           : "Potencias, infraestructura, pactos, colonias y ejércitos de 1908.",
                       hud::kCream, 404);

        hud::draw_button_box(app->renderer, sx_m + 24, sy_m + 220, 412, 30, "MODO EQUILIBRADO (PROVINCIAS VÍRGENES)",
                             false, point_in_button(app->mouse_lx, app->mouse_ly, HudButton{274, 324, 412, 30, ""}), hud::kCyan);
        hud::draw_text(app->renderer, sx_m + 28, sy_m + 254,
                       "Todas las provincias vírgenes (0 edificios) y salida neutral justa.", hud::kCream, 404);

        hud::draw_button_box(app->renderer, sx_m + 160, sy_m + 282, 140, 26, "CANCELAR",
                             false, point_in_button(app->mouse_lx, app->mouse_ly, HudButton{410, 386, 140, 26, ""}), hud::kMuted);
    }

    // 2e-cuarto. Modal de Resultados del Benchmark del motor
    render_benchmark_modal(*app, ox, oy);

    // 2f. Rail lateral circular y filtros de mapa (solo sobre mapa estratégico activo)
    if (app->prov_ui.screen == engine::runtime::ScreenMode::StrategicMap &&
        !app->show_main_menu && !app->show_scenario_panel) {
        namespace hud = engine::runtime::hud;
        static constexpr hud::NavIcon kRailIcons[9] = {
            hud::NavIcon::Newspaper,
            hud::NavIcon::Diplomacy,
            hud::NavIcon::Economy,
            hud::NavIcon::Market,
            hud::NavIcon::Coalitions,
            hud::NavIcon::Intelligence,
            hud::NavIcon::Provinces,
            hud::NavIcon::Generals,
            hud::NavIcon::Help
        };
        static constexpr const char* kRailNames[9] = {
            "PERIÓDICO",
            "DIPLOMACIA",
            "ECONOMÍA",
            "COMERCIO",
            "COALICIONES",
            "INTELIGENCIA",
            "PROVINCIAS",
            "GENERALES",
            "AYUDA"
        };
        const std::uint8_t pnat_rail = active_player_nation(*app);
        const int rail_badges[9] = {
            app->spectator_mode ? 0 : static_cast<int>(app->newspaper.filtered_unread_alert_count()),
            app->spectator_mode ? 0 : static_cast<int>(app->politics.pending_event_count()),
            (!app->spectator_mode && app->econ.nation_economy(pnat_rail) != nullptr &&
             app->econ.nation_economy(pnat_rail)->any_shortage) ? 1 : 0,
            app->spectator_mode ? 0 : static_cast<int>(
                app->market.pending_agreement_count_for(static_cast<std::uint16_t>(pnat_rail)) +
                app->market.pending_spot_count_for(static_cast<std::uint16_t>(pnat_rail))),
            (!app->spectator_mode && app->victory.has_ended()) ? 1 : 0,
            0,
            0,
            app->spectator_mode ? 0 : static_cast<int>(app->mil.ready_general_count(pnat_rail)),
            0
        };
        const bool rail_active[9] = {
            app->prov_ui.screen == engine::runtime::ScreenMode::Newspaper,
            app->prov_ui.screen == engine::runtime::ScreenMode::Diplomacy,
            app->prov_ui.screen == engine::runtime::ScreenMode::Economy,
            app->prov_ui.screen == engine::runtime::ScreenMode::WorldMarket,
            app->prov_ui.screen == engine::runtime::ScreenMode::Coalitions,
            app->prov_ui.screen == engine::runtime::ScreenMode::Intelligence,
            app->prov_ui.screen == engine::runtime::ScreenMode::ProvinceList,
            app->prov_ui.screen == engine::runtime::ScreenMode::Generals,
            app->prov_ui.screen == engine::runtime::ScreenMode::Help
        };
        for (int i = 0; i < 9; ++i) {
            const int cy = oy + kRailStartY + i * kRailStepY;
            const int dx = app->mouse_lx - kRailCX;
            const int dy = app->mouse_ly - (kRailStartY + i * kRailStepY);
            const bool hov = (dx * dx + dy * dy <= (kRailRadius + 2) * (kRailRadius + 2));
            hud::draw_circle_button(app->renderer, ox + kRailCX, cy, kRailRadius, rail_active[i], hov);
            hud::draw_nav_icon(app->renderer, ox + kRailCX - 6, cy - 6, kRailIcons[i],
                               rail_active[i] ? hud::kBrass : hud::kCream);
            if (rail_badges[i] > 0) {
                hud::draw_badge(app->renderer, ox + kRailCX + 4, cy - 13, rail_badges[i],
                                (i == 7) ? hud::kGood : ((i == 2) ? hud::kWarn : hud::kBad));
            }
            if (hov) {
                static constexpr const char* kRailHotkeys[9] = {
                    "Tecla X | Ediciones y alertas globales",
                    "Tecla Y | Relaciones, pactos y guerras",
                    "Tecla C | CI, recursos y presupuesto",
                    "Tecla M | Acuerdos bilaterales y rutas",
                    "Tecla Q | Bloque, ranking e índice IP",
                    "Agentes, reconocimiento y sabotaje",
                    "Tecla L | Lista y gestión provincial",
                    "Tecla G | Alto Mando y generales históricos",
                    "Tecla F1 | Guía y referencia"
                };
                char btxt[48] = {};
                if (i == 0 && rail_badges[0] > 0) std::snprintf(btxt, sizeof(btxt), "%d alertas sin leer", rail_badges[0]);
                else if (i == 1 && rail_badges[1] > 0) std::snprintf(btxt, sizeof(btxt), "%d propuestas pendientes", rail_badges[1]);
                else if (i == 2 && rail_badges[2] > 0) std::snprintf(btxt, sizeof(btxt), "Escasez activa en reservas");
                else if (i == 7 && rail_badges[7] > 0) std::snprintf(btxt, sizeof(btxt), "%d general(es) listo(s) para desplegar", rail_badges[7]);
                app->tooltip_mgr.set_hover_simple(ox + kRailCX + kRailRadius + 4, cy - 12,
                                                  kRailNames[i], kRailHotkeys[i], btxt[0] ? btxt : nullptr);
            }
        }

        // Controles de zoom, indicador LOD y botón CAPAS en esquina superior derecha
        auto draw_mctrl = [&](const HudButton& b, bool active, Color fg) {
            const bool hov = point_in_button(app->mouse_lx, app->mouse_ly, b);
            hud::draw_button_box(app->renderer, ox + b.x, oy + b.y, b.w, b.h, b.label, active, hov, fg);
        };
        {
            const engine::runtime::LodLevel cur_lod = engine::runtime::lod_for_zoom(zoom);
            char lod_lbl[32];
            std::snprintf(lod_lbl, sizeof(lod_lbl), "%s %dX",
                          engine::runtime::lod_short_tag_es(cur_lod), zoom);
            const HudButton lod_btn{kMapBtnLod.x, kMapBtnLod.y, kMapBtnLod.w, kMapBtnLod.h, lod_lbl};
            const bool lod_hov = point_in_button(app->mouse_lx, app->mouse_ly, kMapBtnLod);
            hud::draw_button_box(app->renderer, ox + lod_btn.x, oy + lod_btn.y, lod_btn.w, lod_btn.h,
                                 lod_btn.label, false, lod_hov, hud::kCyan);
            if (lod_hov) {
                char lod_sub[64];
                std::snprintf(lod_sub, sizeof(lod_sub), "%s (Zoom %d/%d)",
                              engine::runtime::lod_name_es(cur_lod), zoom, engine::runtime::kMaxMapZoom);
                const char* lod_desc = "Clic o tecla Z para cambiar nivel visual.";
                if (cur_lod == engine::runtime::LodLevel::Lod4_Continental) {
                    lod_desc = "Solo fronteras nacionales y nombres de países al estilo HOI4.";
                } else if (cur_lod == engine::runtime::LodLevel::Lod3_Far) {
                    lod_desc = "Insignia de unidad más fuerte, conteo mínimo y capitales.";
                } else if (cur_lod == engine::runtime::LodLevel::Lod2_Medium) {
                    lod_desc = "Fichas compactas y resumen de blindaje [L/B/P/A/N].";
                } else if (cur_lod == engine::runtime::LodLevel::Lod1_Close) {
                    lod_desc = "Regimientos 24px, composición individual y aparición de edificios.";
                } else {
                    lod_desc = "Formación táctica con flancos, barras HP/moral y edificios detallados.";
                }
                app->tooltip_mgr.set_hover_simple(
                    ox + kMapBtnLod.x, oy + kMapBtnLod.y + kMapBtnLod.h + 2,
                    "Nivel de detalle (LOD)", lod_sub, lod_desc);
            }
        }
        draw_mctrl(kMapBtnAudio, app->feedback.show_audio_panel,
                   app->feedback.audio_settings().silent_mode || !app->feedback.audio_settings().enabled
                       ? hud::kMuted : hud::kCyan);
        draw_mctrl(kMapBtnHist, app->feedback.show_history_panel, hud::kCream);
        draw_mctrl(kMapBtnZoomOut, false, hud::kBrass);
        draw_mctrl(kMapBtnZoomIn, false, hud::kBrass);
        draw_mctrl(kMapBtnCenter, false, hud::kCream);
        draw_mctrl(kMapBtnLayers, app->show_filters_drawer, hud::kBrass);

        if (app->show_filters_drawer) {
            const int fx = ox + kFilterDrawerX;
            const int fy = oy + kFilterDrawerY;
            hud::draw_panel(app->renderer, fx, fy, kFilterDrawerW, kFilterDrawerH, true);
            const char* labels[10] = {
                "FRONTERAS",
                "CIUDADES",
                "RÍOS",
                "RECURSOS",
                "ETIQUETAS",
                "MORAL",
                "EJÉRCITOS",
                "RUTAS",
                "EDIFICIOS",
                "NIEBLA"
            };
            const bool vals[10] = {
                app->real_layers.show_country_borders,
                app->real_layers.show_cities,
                app->real_layers.show_rivers,
                app->real_layers.show_resources,
                app->show_labels,
                app->filter_moral,
                app->filter_armies,
                app->filter_routes,
                app->filter_buildings,
                app->filter_fog
            };
            for (int ri = 0; ri < 10; ++ri) {
                const int ry = fy + 12 + ri * 18;
                const bool hov = (app->mouse_lx >= kFilterDrawerX + 4 &&
                                  app->mouse_lx < kFilterDrawerX + kFilterDrawerW - 4 &&
                                  app->mouse_ly >= kFilterDrawerY + 12 + ri * 18 &&
                                  app->mouse_ly < kFilterDrawerY + 12 + (ri + 1) * 18);
                if (hov) {
                    hud::fill_rc(app->renderer, fx + 4, ry, kFilterDrawerW - 8, 16, hud::kBgBtnHover);
                }
                hud::fill_rc(app->renderer, fx + 10, ry + 3, 10, 10, vals[ri] ? hud::kBgBtnActive : hud::kBgDeep);
                hud::draw_rc(app->renderer, fx + 10, ry + 3, 10, 10, vals[ri] ? hud::kBrass : hud::kBorder);
                if (vals[ri]) {
                    hud::fill_rc(app->renderer, fx + 12, ry + 5, 6, 6, hud::kGood);
                }
                hud::draw_text(app->renderer, fx + 26, ry + 4, labels[ri], vals[ri] ? hud::kCream : hud::kMuted, kFilterDrawerW - 34);
            }
        }
    }

    // 3. Barra inferior contextual (54 px cuando hay selección en mapa) o cinta discreta (16 px)
    {
        namespace hud = engine::runtime::hud;
        const std::uint8_t pnat = active_player_nation(*app);
        if (is_ctx_bar_visible(*app)) {
            const int cy = oy + kCtxBarY;
            hud::draw_panel(app->renderer, ox, cy, kLogicalWidth, kCtxBarH, true);
            hud::draw_button_box(app->renderer, ox + kCtxCloseX, oy + kCtxCloseY, 26, 18, "X", false,
                                 app->mouse_lx >= kCtxCloseX && app->mouse_lx < kCtxCloseX + 26 &&
                                 app->mouse_ly >= kCtxCloseY && app->mouse_ly < kCtxCloseY + 18, hud::kMuted);

            if (!app->multi_sel_armies.empty() || !app->multi_sel_provs.empty()) {
                // Resumen de selección múltiple
                char mtitle[96];
                if (!app->multi_sel_provs.empty()) {
                    int sum_mor = 0;
                    for (std::uint16_t pid : app->multi_sel_provs) {
                        const auto* ps = app->pm.province_state(pid);
                        sum_mor += (ps != nullptr) ? ps->morale : 85;
                    }
                    const int avg_mor = sum_mor / static_cast<int>(app->multi_sel_provs.size());
                    std::snprintf(mtitle, sizeof(mtitle), "SELECCIÓN MÚLTIPLE: %zu PROVINCIAS | MORAL MEDIA: %d%%",
                                  app->multi_sel_provs.size(), avg_mor);
                } else {
                    int total_u = 0;
                    for (std::uint32_t aid : app->multi_sel_armies) {
                        if (const auto* a = app->mil.find_army(aid)) total_u += a->total_quantity();
                    }
                    std::snprintf(mtitle, sizeof(mtitle), "SELECCIÓN MÚLTIPLE: %zu EJÉRCITOS | FUERZA TOTAL: %d",
                                  app->multi_sel_armies.size(), total_u);
                }
                hud::draw_text(app->renderer, ox + 16, cy + 12, mtitle, hud::kBrass, 720);
                if (!app->multi_sel_armies.empty()) {
                    hud::draw_text(app->renderer, ox + 16, cy + 28,
                                   app->sync_target_pending
                                       ? "CLIC EN EL MAPA PARA SINCRONIZAR LLEGADA CONJUNTAMENTE"
                                       : "Arrastrar: Lazo de relleno | CTRL/SHIFT: Añadir | Clic Der.: Mover",
                                   app->sync_target_pending ? hud::kBrass : hud::kMuted, 362);
                    bool any_fm = false;
                    for (std::uint32_t aid : app->multi_sel_armies) {
                        if (const auto* a = app->mil.find_army(aid)) {
                            if (a->forced_march) { any_fm = true; break; }
                        }
                    }
                    hud::draw_button_box(app->renderer, ox + 382, oy + 514, 66, 20, "MOVER",
                                         !app->sync_target_pending && app->mil_target_mode == MilTargetMode::Move, false, hud::kCream);
                    hud::draw_button_box(app->renderer, ox + 452, oy + 514, 62, 20, "ATACAR",
                                         app->mil_target_mode == MilTargetMode::AttackMove, false, hud::kWarn);
                    hud::draw_button_box(app->renderer, ox + 518, oy + 514, 62, 20, "SINCR.",
                                         app->sync_target_pending, false, hud::kBrass);
                    hud::draw_button_box(app->renderer, ox + 584, oy + 514, 54, 20, "M.FORZ",
                                         any_fm, false, hud::kBrass);
                    hud::draw_button_box(app->renderer, ox + 642, oy + 514, 64, 20, "FUSIONAR", false, false, hud::kGood);
                    hud::draw_button_box(app->renderer, ox + 710, oy + 514, 52, 20, "PARAR", false, false, hud::kCream);
                    hud::draw_button_box(app->renderer, ox + 766, oy + 514, 62, 20, "LIMPIAR", false, false, hud::kMuted);
                    hud::draw_button_box(app->renderer, ox + 832, oy + 514, 76, 20, "CENTRAR", false, false, hud::kBrass);
                } else {
                    hud::draw_text(app->renderer, ox + 16, cy + 28, "CTRL+CLIC para añadir o quitar elementos | ESC para limpiar", hud::kMuted, 720);
                    hud::draw_button_box(app->renderer, ox + 760, oy + 514, 76, 20, "LIMPIAR", false, false, hud::kCream);
                    hud::draw_button_box(app->renderer, ox + 840, oy + 514, 76, 20, "CENTRAR", false, false, hud::kBrass);
                }
            } else if (app->ctx_focus_army) {
                const auto* sa = app->mil.find_army(app->selected_army_id);
                if (sa != nullptr && sa->is_alive()) {
                    const bool is_own = (sa->owner_nation == pnat) || is_devtools_enabled();
                    bool army_ident = is_own;
                    if (!army_ident && pnat != engine::world::kNoNation) {
                        bool ident_out = false;
                        army_ident = app->mil.is_army_detected_by_nation(sa->id, pnat, &ident_out) && ident_out;
                    }
                    const engine::military::GeneralSpec* bar_gspec =
                        (army_ident && sa->general_id != engine::military::kInvalidGeneralId)
                            ? engine::military::find_general_spec(sa->general_id)
                            : nullptr;
                    const auto* bar_gstate = (bar_gspec != nullptr)
                        ? app->mil.find_general_state(sa->owner_nation, sa->general_id)
                        : nullptr;
                    engine::runtime::draw_flag_1908(app->renderer, ox + 10, cy + 11, 28, 19, sa->owner_nation);
                    hud::draw_rc(app->renderer, ox + 10, cy + 11, 28, 19, hud::kBrassDim);

                    int tx_bar = ox + 44;
                    if (bar_gspec != nullptr) {
                        engine::runtime::draw_general_portrait_pixel(
                            app->renderer, ox + 42, cy + 10, 24, *bar_gspec);
                        tx_bar = ox + 71;
                    }
                    const int tw_bar = is_own ? (ox + 378 - tx_bar) : (ox + 680 - tx_bar);

                    char atitle[120];
                    if (is_own && bar_gspec != nullptr) {
                        std::snprintf(atitle, sizeof(atitle), "%s | %s (Nv.%d)",
                                      sa->name.c_str(), bar_gspec->name, bar_gstate ? bar_gstate->level : 1);
                    } else if (is_own) {
                        std::snprintf(atitle, sizeof(atitle), "%s (#%u)", sa->name.c_str(), sa->id);
                    } else if (bar_gspec != nullptr) {
                        const char* nname = (sa->owner_nation < app->world.nations.size())
                            ? app->world.nations[sa->owner_nation].name.c_str() : "EXTRANJERO";
                        std::snprintf(atitle, sizeof(atitle), "FUERZA DE %s | %s", nname, bar_gspec->name);
                    } else {
                        const char* nname = (sa->owner_nation < app->world.nations.size())
                            ? app->world.nations[sa->owner_nation].name.c_str() : "EXTRANJERO";
                        std::snprintf(atitle, sizeof(atitle), "FUERZA DE %s", nname);
                    }
                    hud::draw_text(app->renderer, tx_bar, cy + 9, atitle, is_own ? hud::kBrass : hud::kWarn, tw_bar);

                    const char* prov_n = (sa->location_province < app->world.provinces.size())
                        ? app->world.provinces[sa->location_province].name.c_str() : "ALTA MAR";
                    char asub[128];
                    if (is_own) {
                        const std::int64_t sim_now_bar = app->sim.current_time();
                        const std::int64_t eta_s = app->mil.remaining_route_seconds(sa->id, sim_now_bar);
                        const int spd_kmh = app->mil.effective_army_speed_kmh(sa->id, sa->location_province);
                        const bool has_delay = (sa->delay_event_id != engine::simulation::kInvalidEventId &&
                                                sa->delay_until_time > sim_now_bar);
                        if (sa->bombard_active) {
                            const char* btgt = (sa->bombard_target_province < app->world.provinces.size())
                                                   ? app->world.provinces[sa->bombard_target_province].name.c_str()
                                                   : "ENEMIGO";
                            const std::int64_t rem_b = (sa->bombard_next_fire_time > sim_now_bar)
                                                           ? (sa->bombard_next_fire_time - sim_now_bar)
                                                           : 0;
                            std::snprintf(asub, sizeof(asub), "UBIC: %.9s | BOMB->%.9s (R%d %02lld:%02lld)",
                                          prov_n, btgt, sa->bombard_rounds_fired,
                                          static_cast<long long>(rem_b / 60),
                                          static_cast<long long>(rem_b % 60));
                        } else if (has_delay) {
                            char del_b[24], eta_b[24];
                            format_eta_es(sa->delay_until_time - sim_now_bar, del_b, sizeof(del_b));
                            format_eta_es(eta_s, eta_b, sizeof(eta_b));
                            std::snprintf(asub, sizeof(asub), "DELAY %s | ETA %s | UNID: %d | MOR: %d%%",
                                          del_b, eta_b, sa->total_quantity(), sa->morale);
                        } else if (eta_s > 0) {
                            char eta_b[24];
                            format_eta_es(eta_s, eta_b, sizeof(eta_b));
                            std::snprintf(asub, sizeof(asub), "UBIC: %.12s | UNID: %d | MOR: %d%% | ETA %s",
                                          prov_n, sa->total_quantity(), sa->morale, eta_b);
                        } else if (sa->has_road_hold_pos) {
                            if (sa->road_edge_u < app->world.provinces.size() &&
                                sa->road_edge_v < app->world.provinces.size()) {
                                std::snprintf(asub, sizeof(asub), "TRAMO %.7s-%.7s | UNID: %d | MOR: %d%%",
                                              app->world.provinces[sa->road_edge_u].name.c_str(),
                                              app->world.provinces[sa->road_edge_v].name.c_str(),
                                              sa->total_quantity(), sa->morale);
                            } else {
                                std::snprintf(asub, sizeof(asub), "CARRETERA (%.10s) | UNID: %d | MOR: %d%%",
                                              prov_n, sa->total_quantity(), sa->morale);
                            }
                        } else {
                            std::snprintf(asub, sizeof(asub), "UBIC: %.12s | UNID: %d | MOR: %d%% | %s (~%dkm/h)",
                                          prov_n, sa->total_quantity(), sa->morale,
                                          engine::military::operational_state_es(sa->state), spd_kmh);
                        }
                        hud::draw_text(app->renderer, tx_bar, cy + 25, asub,
                                       sa->bombard_active ? hud::kWarn : (has_delay ? hud::kBrass : hud::kCream), tw_bar);
                        hud::draw_button_box(app->renderer, ox + 382, oy + 514, 42, 20, "+1H",
                                             has_delay, false, hud::kBrass);
                        hud::draw_button_box(app->renderer, ox + 428, oy + 514, 62, 20, "MOVER",
                                             app->mil_target_mode == MilTargetMode::Move, false, hud::kCream);
                        hud::draw_button_box(app->renderer, ox + 494, oy + 514, 62, 20,
                                             sa->bombard_active ? "DET.BMB" : "ATACAR",
                                             sa->bombard_active || app->mil_target_mode == MilTargetMode::RangedAttack,
                                             false, hud::kWarn);
                        if (sa->domain == engine::military::UnitDomain::Naval && sa->is_carrying_troops()) {
                            const bool disembark_active =
                                (app->mil_target_mode == MilTargetMode::Disembark) ||
                                (sa->amphibious_state == engine::military::AmphibiousState::Landing) ||
                                (sa->amphibious_state == engine::military::AmphibiousState::PreparingLanding);
                            hud::draw_button_box(app->renderer, ox + 560, oy + 514, 62, 20, "DESEMB.",
                                                 disembark_active, false, hud::kGood);
                        } else {
                            hud::draw_button_box(app->renderer, ox + 560, oy + 514, 62, 20, "M.FORZ",
                                                 sa->forced_march, false, hud::kBrass);
                        }
                        hud::draw_button_box(app->renderer, ox + 626, oy + 514, 66, 20, "DIVIDIR", false, false, hud::kCyan);
                        hud::draw_button_box(app->renderer, ox + 696, oy + 514, 72, 20, "FUSIONAR", false, false, hud::kGood);
                        hud::draw_button_box(app->renderer, ox + 772, oy + 514, 68, 20, "GESTOR", false, false, hud::kBrass);
                        hud::draw_button_box(app->renderer, ox + 844, oy + 514, 72, 20, "PARAR", false, false, hud::kCream);

                        if (app->mouse_ly >= kCtxBarY && app->mouse_ly < kCtxBarY + kCtxBarH) {
                            if (app->mouse_lx >= 44 && app->mouse_lx < 376) {
                                app->tooltip_mgr.set_hover(ox + 200, cy - 6,
                                    engine::runtime::build_army_strength_card(app->tooltip_mgr.context(), sa->id));
                            } else if (app->mouse_ly >= 514 && app->mouse_ly < 534) {
                                if (app->mouse_lx >= 382 && app->mouse_lx < 424)
                                    app->tooltip_mgr.set_hover_concept(ox + 382, oy + 506, engine::runtime::ConceptId::MoveDelay);
                                else if (app->mouse_lx >= 560 && app->mouse_lx < 622) {
                                    if (sa->domain == engine::military::UnitDomain::Naval && sa->is_carrying_troops()) {
                                        app->tooltip_mgr.set_hover_simple(ox + 560, oy + 506, "Desembarcar tropas",
                                            "Atracado: desembarca ahora. En alta mar: elige provincia destino.", nullptr, nullptr, nullptr,
                                            engine::runtime::TooltipCardKind::Action);
                                    } else {
                                        app->tooltip_mgr.set_hover_concept(ox + 560, oy + 506, engine::runtime::ConceptId::ForcedMarch);
                                    }
                                } else if (app->mouse_lx >= 626 && app->mouse_lx < 692)
                                    app->tooltip_mgr.set_hover_simple(ox + 626, oy + 506, "Dividir ejército",
                                        "Abre el reparto exacto por tipo y cantidad.", nullptr, nullptr, nullptr,
                                        engine::runtime::TooltipCardKind::Action);
                                else if (app->mouse_lx >= 696 && app->mouse_lx < 768)
                                    app->tooltip_mgr.set_hover_simple(ox + 696, oy + 506, "Fusionar ejércitos",
                                        "Combina tropas amigas en la misma provincia.", nullptr, nullptr, nullptr,
                                        engine::runtime::TooltipCardKind::Action);
                                else if (app->mouse_lx >= 772 && app->mouse_lx < 840)
                                    app->tooltip_mgr.set_hover_simple(ox + 772, oy + 506, "Gestor militar",
                                        "Postura, composición, fuerza y órdenes avanzadas.", nullptr, nullptr, nullptr,
                                        engine::runtime::TooltipCardKind::Action);
                                else if (app->mouse_lx >= 844 && app->mouse_lx < 916)
                                    app->tooltip_mgr.set_hover_simple(ox + 844, oy + 506, "Detener órdenes",
                                        "Cancela movimiento, retraso y bombardeo activos.", nullptr, nullptr, nullptr,
                                        engine::runtime::TooltipCardKind::Action);
                            }
                        }
                    } else {
                        std::snprintf(asub, sizeof(asub), "UBIC: %.18s | FUERZA EST.: ~%d | INTELIGENCIA LIMITADA",
                                      prov_n, std::max(1, (sa->total_quantity() + 1) / 2 * 2));
                        hud::draw_text(app->renderer, ox + 44, cy + 25, asub, hud::kMuted, 640);
                        hud::draw_button_box(app->renderer, ox + 840, oy + 514, 76, 20, "CENTRAR", false, false, hud::kBrass);
                        if (app->mouse_ly >= kCtxBarY && app->mouse_ly < kCtxBarY + kCtxBarH && app->mouse_lx >= 44 && app->mouse_lx < 660) {
                            app->tooltip_mgr.set_hover_concept(ox + 220, cy - 6, engine::runtime::ConceptId::FogOfWar);
                        }
                    }
                }
            } else {
                const std::uint16_t pid = app->render_opts.selected_province;
                if (pid < app->world.provinces.size()) {
                    const auto& wp = app->world.provinces[pid];
                    const bool is_own = (wp.nation_id == pnat) || is_devtools_enabled();
                    const auto* ps = app->pm.province_state(pid);
                    const auto* pe = app->econ.province_economy(pid);
                    const int mor = (ps != nullptr) ? ps->morale : 85;
                    const Color mor_c = (mor >= 70) ? hud::kGood : (mor >= 40 ? hud::kWarn : hud::kBad);

                    // 1. Bloque izquierdo: "Producción diaria" (dinero + recurso principal + 2x si doble)
                    hud::fill_rc(app->renderer, ox + 1, cy + 1, 174, kCtxBarH - 2, Color{20, 26, 30, 252});
                    hud::fill_rc(app->renderer, ox + 175, cy + 4, 1, kCtxBarH - 8, hud::kBorder);
                    hud::draw_text(app->renderer, ox + 10, cy + 6, "Producción diaria", hud::kMuted, 158);
                    if (pe != nullptr) {
                        hud::draw_resource_icon(app->renderer, ox + 10, cy + 22, engine::economy::ResourceId::Money);
                        char tax_b[24];
                        if (is_own) {
                            const std::int64_t eff_tax = (pe->tax_income * static_cast<std::int64_t>(pe->tax_modifier_pct)) / 100;
                            std::snprintf(tax_b, sizeof(tax_b), "+%lld", static_cast<long long>(eff_tax));
                        } else {
                            std::snprintf(tax_b, sizeof(tax_b), "?");
                        }
                        hud::draw_text(app->renderer, ox + 24, cy + 24, tax_b, hud::kCream, 54);

                        hud::draw_resource_icon(app->renderer, ox + 82, cy + 22, pe->primary_resource);
                        char res_b[24];
                        if (is_own) {
                            std::snprintf(res_b, sizeof(res_b), "+%lld", static_cast<long long>(pe->effective_production));
                        } else {
                            std::snprintf(res_b, sizeof(res_b), "?");
                        }
                        hud::draw_text(app->renderer, ox + 96, cy + 24, res_b, hud::kCream, 56);
                        if (pe->has_secondary_resource) {
                            hud::fill_rc(app->renderer, ox + 150, cy + 22, 20, 12, Color{64, 52, 24, 255});
                            hud::draw_rc(app->renderer, ox + 150, cy + 22, 20, 12, hud::kBrass);
                            hud::draw_text(app->renderer, ox + 154, cy + 24, "2x", hud::kBrass, 14);
                        }
                        char rname_b[40];
                        std::snprintf(rname_b, sizeof(rname_b), "%s%s",
                                      engine::economy::resource_name_es(pe->primary_resource),
                                      pe->has_secondary_resource ? " + doble" : "");
                        hud::draw_text(app->renderer, ox + 10, cy + 39, rname_b, hud::kMuted, 160);
                    }

                    // 2. Cabecera horizontal con nombre de provincia (estilo Supremacy 1914)
                    const char* nname = (wp.nation_id < app->world.nations.size())
                        ? app->world.nations[wp.nation_id].name.c_str() : "NEUTRAL";
                    const auto* ti = app->mil.province_terrain(pid);
                    const bool is_mountain = (ti != nullptr && (ti->flags & engine::military::kTerrainMountains) != 0U);
                    const char* terr_lbl = (ti != nullptr)
                        ? ((is_mountain && ti->primary_terrain != engine::military::TerrainType::Mountains)
                               ? "Montaña"
                               : engine::military::terrain_name_es(ti->primary_terrain))
                        : "Llanura";
                    const bool hov_hdr = (app->mouse_lx >= 180 && app->mouse_lx < 916 &&
                                          app->mouse_ly >= kCtxBarY + 2 && app->mouse_ly < kCtxBarY + 20);
                    hud::fill_rc(app->renderer, ox + 180, cy + 2, 736, 18,
                                 hov_hdr ? Color{40, 62, 68, 255} : Color{26, 42, 48, 255});
                    hud::draw_rc(app->renderer, ox + 180, cy + 2, 736, 18,
                                 hov_hdr ? hud::kBrass : hud::kBorderLight);
                    engine::runtime::draw_flag_1908(app->renderer, ox + 184, cy + 4, 20, 14, wp.nation_id);
                    hud::draw_rc(app->renderer, ox + 184, cy + 4, 20, 14, hud::kBrassDim);

                    char ptitle[96];
                    std::snprintf(ptitle, sizeof(ptitle), "%s%s  |  %s  |  %s",
                                  wp.name.c_str(),
                                  (ps != nullptr && ps->is_capital) ? " [CAPITAL]" : "",
                                  nname, terr_lbl);
                    hud::draw_text(app->renderer, ox + 212, cy + 7, ptitle,
                                   is_own ? hud::kCream : hud::kBrass, 620);
                    if (is_own) {
                        hud::draw_text(app->renderer, ox + 838, cy + 7, "VER CIUDAD", hud::kMuted, 74);
                    }

                    // 3. Medidor de Moral (izquierda bajo la cabecera)
                    hud::fill_rc(app->renderer, ox + 182, cy + 25, 22, 22, Color{16, 22, 24, 255});
                    hud::draw_rc(app->renderer, ox + 182, cy + 25, 22, 22, mor_c);
                    hud::fill_rc(app->renderer, ox + 186, cy + 29, 14, 14, mor_c);
                    char mpct[12];
                    std::snprintf(mpct, sizeof(mpct), "%d%%", mor);
                    hud::draw_text(app->renderer, ox + 210, cy + 25, "MORAL", hud::kMuted, 42);
                    hud::draw_text(app->renderer, ox + 324, cy + 25, mpct, mor_c, 36);
                    hud::draw_bar(app->renderer, ox + 210, cy + 37, 148, 8, mor, mor_c);

                    // Tooltips de la barra inferior
                    if (app->mouse_ly >= kCtxBarY && app->mouse_ly < kCtxBarY + kCtxBarH) {
                        if (app->mouse_lx >= 180 && app->mouse_lx < 368 && app->mouse_ly >= kCtxBarY + 22) {
                            app->tooltip_mgr.set_hover(ox + 260, cy - 6,
                                engine::runtime::build_province_morale_card(app->tooltip_mgr.context(), pid));
                        } else if (pe != nullptr && app->mouse_lx >= 4 && app->mouse_lx < 174) {
                            engine::runtime::TooltipCard tc;
                            tc.reset(engine::runtime::TooltipCardKind::Breakdown,
                                     "Producción diaria", wp.name.c_str());
                            if (is_own) {
                                const std::int64_t eff_tax = (pe->tax_income * static_cast<std::int64_t>(pe->tax_modifier_pct)) / 100;
                                tc.add_signed_pair("Impuestos/día", eff_tax);
                                tc.add_signed_pair(engine::economy::resource_name_es(pe->primary_resource), pe->effective_production);
                                if (pe->has_secondary_resource) {
                                    tc.add_signed_pair("Recurso doble", pe->secondary_production);
                                }
                                char mb2[24];
                                std::snprintf(mb2, sizeof(mb2), "%d%%", pe->modifier_pct);
                                tc.add_pair("Modificador total", mb2, pe->modifier_pct >= 100 ? engine::runtime::TooltipTone::Good : engine::runtime::TooltipTone::Warn);
                                tc.add_drill_link("Balance nacional", engine::runtime::TooltipDrillKind::Resource, pnat, static_cast<std::uint32_t>(pe->primary_resource));
                            } else {
                                tc.add_wrap("Producción de provincia extranjera (sin inteligencia).", engine::runtime::TooltipTone::Muted);
                            }
                            app->tooltip_mgr.set_hover(ox + 90, cy - 6, tc);
                        } else if (ti != nullptr && hov_hdr) {
                            const auto& tmod = app->mil.config().terrains[static_cast<std::size_t>(ti->primary_terrain)];
                            engine::runtime::TooltipCard tc;
                            tc.reset(engine::runtime::TooltipCardKind::Info, terr_lbl, "Clic para abrir vista de ciudad");
                            char tb[24];
                            std::snprintf(tb, sizeof(tb), "%d%%", tmod.land_speed_pct);
                            tc.add_pair("Velocidad terrestre", tb, tmod.land_speed_pct >= 100 ? engine::runtime::TooltipTone::Good : engine::runtime::TooltipTone::Warn);
                            std::snprintf(tb, sizeof(tb), "%d%%", tmod.attacker_power_pct);
                            tc.add_pair("Fuerza atacante", tb, tmod.attacker_power_pct >= 100 ? engine::runtime::TooltipTone::Good : engine::runtime::TooltipTone::Bad);
                            std::snprintf(tb, sizeof(tb), "%d%%", tmod.defender_power_pct);
                            tc.add_pair("Fuerza defensora", tb, tmod.defender_power_pct >= 100 ? engine::runtime::TooltipTone::Good : engine::runtime::TooltipTone::Warn);
                            app->tooltip_mgr.set_hover(ox + 420, cy - 6, tc);
                        }
                    }

                    // 4. Botones de acceso rápido y visor de cola activa (derecha)
                    if (is_own) {
                        const bool obras_open = app->quick_build_ui.open &&
                            app->quick_build_ui.province_id == pid &&
                            app->quick_build_ui.tab == engine::runtime::QuickBuildTab::Buildings;
                        const bool prod_open = app->quick_build_ui.open &&
                            app->quick_build_ui.province_id == pid &&
                            app->quick_build_ui.tab != engine::runtime::QuickBuildTab::Buildings;

                        const bool hov_obras = (app->mouse_lx >= 374 && app->mouse_lx < 444 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);
                        const bool hov_prod  = (app->mouse_lx >= 448 && app->mouse_lx < 528 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);
                        const bool hov_city  = (app->mouse_lx >= 532 && app->mouse_lx < 596 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);
                        const bool hov_list  = (app->mouse_lx >= 600 && app->mouse_lx < 658 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);

                        hud::draw_button_box(app->renderer, ox + 374, cy + 24, 70, 24, "OBRAS", obras_open, hov_obras, hud::kBrass);
                        hud::draw_button_box(app->renderer, ox + 448, cy + 24, 80, 24, "PRODUCIR", prod_open, hov_prod, hud::kCyan);
                        hud::draw_button_box(app->renderer, ox + 532, cy + 24, 64, 24, "CIUDAD", false, hov_city, hud::kCream);
                        hud::draw_button_box(app->renderer, ox + 600, cy + 24, 58, 24, "LISTA", false, hov_list, hud::kCream);

                        const auto here = app->mil.armies_in_province(pid);
                        int own_cnt = 0;
                        for (std::uint32_t aid : here) {
                            if (const auto* a = app->mil.find_army(aid)) {
                                if (a->is_alive() && (a->owner_nation == pnat || is_devtools_enabled())) ++own_cnt;
                            }
                        }
                        if (own_cnt > 0) {
                            char ab[24];
                            std::snprintf(ab, sizeof(ab), "GUARN.(%d)", own_cnt);
                            const bool hov_g = (app->mouse_lx >= 662 && app->mouse_lx < 734 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);
                            hud::draw_button_box(app->renderer, ox + 662, cy + 24, 72, 24, ab, false, hov_g, hud::kGood);
                        }

                        // Tarjeta en vivo de obra o unidad en producción (como la esquina derecha de Screenshot 1)
                        const bool hov_prev = (app->mouse_lx >= 740 && app->mouse_lx < 916 && app->mouse_ly >= kCtxBarY + 24 && app->mouse_ly < kCtxBarY + 48);
                        hud::fill_rc(app->renderer, ox + 740, cy + 24, 176, 24,
                                     hov_prev ? Color{40, 52, 56, 255} : Color{22, 30, 34, 255});
                        hud::draw_rc(app->renderer, ox + 740, cy + 24, 176, 24,
                                     hov_prev ? hud::kBrass : hud::kBorder);

                        const auto now_t = app->sim.current_time();
                        bool showed_active = false;
                        if (ps != nullptr) {
                            for (std::size_t s = 1U; s < engine::province::kMaxProvinceParcels; ++s) {
                                const auto& sl = ps->slots[s];
                                if (!sl.is_busy()) continue;
                                const std::int64_t rem = std::max<std::int64_t>(0, sl.build_complete_time - now_t);
                                const std::int64_t tot = std::max<std::int64_t>(1, sl.build_complete_time - sl.build_start_time);
                                const int pct = static_cast<int>(std::clamp<std::int64_t>(100 - (rem * 100) / tot, 0, 100));
                                char l1[40];
                                std::snprintf(l1, sizeof(l1), "%s Nv%u  %lldh%02lldm",
                                              engine::province::building_short_es(sl.type),
                                              static_cast<unsigned>(sl.target_level),
                                              static_cast<long long>(rem / 3600),
                                              static_cast<long long>((rem % 3600) / 60));
                                hud::draw_text(app->renderer, ox + 746, cy + 27, l1, hud::kBrass, 164);
                                hud::draw_bar(app->renderer, ox + 746, cy + 39, 164, 5, pct, hud::kGood);
                                showed_active = true;
                                break;
                            }
                        }
                        if (!showed_active) {
                            for (const auto& po : app->mil.production_orders()) {
                                if (po.province_id != pid) continue;
                                const auto& ud = engine::military::unit_def(app->mil.config(), po.unit_type);
                                const std::int64_t rem = std::max<std::int64_t>(0, po.completion_time - now_t);
                                const std::int64_t tot = std::max<std::int64_t>(1, po.completion_time - po.start_time);
                                const int pct = static_cast<int>(std::clamp<std::int64_t>(100 - (rem * 100) / tot, 0, 100));
                                engine::military::draw_unit_icon(app->renderer, po.unit_type, ox + 746, cy + 27, hud::kCyan, 1);
                                char l1[40];
                                std::snprintf(l1, sizeof(l1), "%s x%d %lldh%02lldm",
                                              ud.short_code, po.quantity,
                                              static_cast<long long>(rem / 3600),
                                              static_cast<long long>((rem % 3600) / 60));
                                hud::draw_text(app->renderer, ox + 758, cy + 27, l1, hud::kCyan, 154);
                                hud::draw_bar(app->renderer, ox + 746, cy + 39, 164, 5, pct, hud::kCyan);
                                showed_active = true;
                                break;
                            }
                        }
                        if (!showed_active) {
                            hud::draw_text(app->renderer, ox + 752, cy + 32, "Sin cola activa  [+]", hud::kMuted, 156);
                        }
                    } else {
                        hud::draw_text(app->renderer, ox + 490, cy + 32, "Provincia extranjera (sin mando)", hud::kMuted, 320);
                        hud::draw_button_box(app->renderer, ox + 840, cy + 24, 76, 24, "CENTRAR", false, false, hud::kBrass);
                    }
                }
            }
        } else {
            const int by = oy + kTopBarHeight + kMapViewHeight;
            hud::fill_rc(app->renderer, ox, by, kLogicalWidth, kBottomBarHeight, hud::kBgDeep);
            hud::fill_rc(app->renderer, ox, by, kLogicalWidth, 1, hud::kBorder);
            const char* hint = !app->save_status_msg.empty()
                ? app->save_status_msg.c_str()
                : "CLIC: Elegir | Arrastrar: Lazo de relleno | CTRL/SHIFT: Añadir | Clic Der.: Mover | F5/F9: Guardar";
            hud::draw_text(app->renderer, ox + 8, by + 4, hint, hud::kMuted, kLogicalWidth - 16);
        }
    }

    // 3a-bis. Tira de control y cuadro resumen del país en Modo Espectador (IA vs IA)
    render_spectator_hud_and_summary(*app, ox, oy);

    // 3b. Desplegable flotante del Centro de Alertas bajo la campana
    if (!app->spectator_mode) {
        render_alerts_popover(*app, ox, oy);
    }

    // 3c. Sistema de feedback visual (paneles de audio/historial, deltas y notificaciones)
    app->feedback.render_audio_panel(app->renderer, ox, oy, app->mouse_lx, app->mouse_ly);
    app->feedback.render_history_panel(app->renderer, ox, oy, app->mouse_lx, app->mouse_ly);
    if (!app->spectator_mode) {
        app->feedback.render_value_flashes(app->renderer, ox, oy);
        app->feedback.render_toasts(app->renderer, ox, oy, app->mouse_lx, app->mouse_ly);
    }

    // 4. Tooltip diferido multinivel encima de toda la interfaz (CK3 / Victoria 3 / EU V)
    if (!has_tip && has_route_tip && !app->show_main_menu && !app->show_scenario_panel && !app->show_alerts_popover) {
        app->tooltip_mgr.set_hover_simple(route_tip_ax, route_tip_ay,
                                          route_tip_title,
                                          route_tip_l1[0] ? route_tip_l1 : nullptr,
                                          route_tip_l2[0] ? route_tip_l2 : nullptr,
                                          route_tip_l3[0] ? route_tip_l3 : nullptr,
                                          nullptr,
                                          engine::runtime::TooltipCardKind::Action);
    }
    if (has_tip) {
        app->tooltip_mgr.set_hover_simple(tip_ax, tip_ay, tip_title,
                                          tip_l1[0] ? tip_l1 : nullptr,
                                          tip_l2[0] ? tip_l2 : nullptr,
                                          tip_l3[0] ? tip_l3 : nullptr,
                                          tip_l4[0] ? tip_l4 : nullptr);
    }
    app->tooltip_mgr.render(app->renderer);

    SDL_RenderPresent(app->renderer);
    if (capture_after_present(*app)) return false;
    return true;
}

void on_shutdown(void* user_data) noexcept {
    auto* app = static_cast<IronFrontApp*>(user_data);
    if (app == nullptr) return;
    app->unit_sprite_cache.clear();
    app->res_icon_cache.clear();
    app->building_sprite_cache.clear();
    app->font_atlas.clear();
    engine::runtime::sync_global_flag_override(nullptr, false);
    g_micro_badge_atlas = nullptr;
    app->micro_badge_atlas.clear();
    app->hoi4_labels.clear();
    app->lod4_clusters.clear();
    app->feedback.shutdown_audio();
    app->iso_renderer.shutdown();
    if (app->fog_texture != nullptr) { SDL_DestroyTexture(app->fog_texture); app->fog_texture = nullptr; }
    if (app->map_texture != nullptr) { SDL_DestroyTexture(app->map_texture); app->map_texture = nullptr; }
    if (app->renderer != nullptr) { SDL_DestroyRenderer(app->renderer); app->renderer = nullptr; }
    if (app->window != nullptr) { SDL_DestroyWindow(app->window); app->window = nullptr; }
    SDL_Quit();
}

#if defined(__EMSCRIPTEN__)
void emscripten_tick(void* user_data) {
    auto* app = static_cast<IronFrontApp*>(user_data);
    if (app == nullptr) { emscripten_cancel_main_loop(); return; }
    if (!app->loop.run_frame()) {
        app->loop.stop();
        app->context.shutdown();
        emscripten_cancel_main_loop();
    }
}
#endif

} // namespace

int main(int /*argc*/, char** /*argv*/) {
    static IronFrontApp app;

    engine::configuration::AppConfig config = {};
    config.target_fps = 60;
    config.max_frame_dt_ms = 100;
    config.memory_budget_mb = 256;
    config.console_logging = true;
    config.log_level = engine::logging::LogLevel::Info;

    const engine::core::Error init_error = app.context.initialize(config);
    if (init_error) {
        std::fprintf(stderr, "Error al inicializar el motor: %s (%s)\n",
                     engine::core::to_string(init_error.code), init_error.message);
        return 1;
    }

    engine::runtime::LoopConfig loop_cfg = {};
    loop_cfg.target_fps = config.target_fps;
    loop_cfg.max_frame_dt_ms = config.max_frame_dt_ms;
    loop_cfg.max_frames = 0;
#if defined(__EMSCRIPTEN__)
    loop_cfg.sleep_when_idle = false;
#else
    loop_cfg.sleep_when_idle = true;
#endif

    engine::core::ApplicationHooks hooks = {};
    hooks.on_init = on_init;
    hooks.on_update = on_update;
    hooks.on_shutdown = on_shutdown;
    hooks.user_data = &app;

    const engine::core::Error start_error = app.loop.start(app.context, loop_cfg, hooks);
    if (start_error) {
        ENGINE_LOG_FATAL("runtime", "Error al iniciar bucle principal: %s (%s)",
                         engine::core::to_string(start_error.code), start_error.message);
        app.context.shutdown();
        return 1;
    }

#if defined(__EMSCRIPTEN__)
    emscripten_set_main_loop_arg(emscripten_tick, &app, 0, 0);
    return 0;
#else
    app.loop.run();
    app.context.shutdown();
    return 0;
#endif
}
