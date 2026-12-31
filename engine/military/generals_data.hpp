#ifndef ENGINE_MILITARY_GENERALS_DATA_HPP
#define ENGINE_MILITARY_GENERALS_DATA_HPP

#include <array>
#include <cstdint>
#include <vector>

#include "engine/military/military_types.hpp"

namespace engine::military {

constexpr std::int32_t kMaxActiveGeneralsPerNation = 5;
constexpr std::int32_t kMaxGeneralLevel = 5;
constexpr std::int64_t kGeneralMobilizeSeconds = 2LL * 3600LL; // 2 horas de movilización
constexpr std::int64_t kGeneralRecoverySeconds = 12LL * 3600LL; // 12 horas tras derrota
constexpr std::int32_t kGeneralDeployMinMorale = 65;           // Moral provincial mínima

enum class GeneralSpecialty : std::uint8_t {
    Infantry = 0,
    Artillery = 1,
    Armor = 2,
    Cavalry = 3,
    Naval = 4,
    Air = 5,
    Fortress = 6
};

enum class GeneralStatus : std::uint8_t {
    Locked = 0,     // Aún no desbloqueado por día de campaña
    Ready = 1,      // Disponible en el cuartel general para desplegar
    Mobilizing = 2, // Movilizándose hacia la provincia destino (2 h)
    Deployed = 3,   // Al mando activo de un regimiento/flota en el mapa
    Recovering = 4  // En recuperación tras destrucción o disolución del regimiento (12 h)
};

enum class GeneralSkillType : std::uint8_t {
    AttackPct = 0,          // +% ataque efectivo del regimiento
    DefensePct = 1,         // +% defensa efectiva del regimiento
    SpeedPct = 2,           // +% velocidad de marcha / navegación
    ArtilleryRangePct = 3,  // +% alcance de bombardeo y fuego a distancia
    SiegeFortMitigation = 4,// +% penetración de fortalezas en asaltos/bombardeos
    ReconVisionPct = 5,     // +% alcance visual y detección avanzada
    MoraleRecoveryPct = 6,  // +% recuperación horaria/diaria de moral del regimiento
    AntiSubmarinePct = 7,   // +% daño antisubmarino y defensa frente a incursiones
    AirStrikePct = 8        // +% eficacia aérea e intercepción
};

enum class HeadgearStyle : std::uint8_t {
    PeakedCap = 0,    // Gorra de plato oficial estándar
    Pickelhaube = 1,  // Casco prusiano con punta
    Kepi = 2,         // Kepis francés / austriaco / balcánico
    NavalCap = 3,     // Gorra blanca/azul de almirante
    Kalpak = 4,       // Gorro otomano de astracán (Mustafa Kemal / Enver)
    Keffiyeh = 5,     // Pañuelo árabe (solo T.E. Lawrence)
    AviatorCap = 6,   // Casco de aviador con gafas
    Busby = 7,        // Colbac de húsar (Mackensen)
    Helmet = 8        // Casco de acero / trinchera
};

struct PortraitStyle {
    std::uint8_t skin_r = 224;
    std::uint8_t skin_g = 186;
    std::uint8_t skin_b = 158;
    std::uint8_t hair_r = 76;
    std::uint8_t hair_g = 62;
    std::uint8_t hair_b = 52;
    std::uint8_t uniform_r = 68;
    std::uint8_t uniform_g = 76;
    std::uint8_t uniform_b = 64;
    std::uint8_t trim_r = 206;
    std::uint8_t trim_g = 168;
    std::uint8_t trim_b = 76;
    HeadgearStyle headgear = HeadgearStyle::PeakedCap;
    std::uint8_t facial_hair = 0; // 0: limpio, 1: bigote fino, 2: bigote káiser, 3: barba corta, 4: barba completa
    bool glasses = false;
};

struct GeneralSkill {
    GeneralSkillType type = GeneralSkillType::AttackPct;
    std::int32_t base_value = 0;     // Valor en nivel 1
    std::int32_t per_level_step = 0; // Incremento por cada nivel adicional (2..5)
    const char* name_es = "";
    const char* desc_es = "";
};

struct GeneralSpec {
    std::uint16_t id = kInvalidGeneralId;
    const char* name = "";
    const char* title_es = "";
    const char* bio_es = "";
    const char* nation_key = "";
    std::uint8_t nation_index_hint = 0xFFU; // 0..29 Europa 1908 o 0xFF fallback
    GeneralSpecialty specialty = GeneralSpecialty::Infantry;
    std::uint8_t rarity = 2;      // 1..3 estrellas base
    std::int32_t unlock_day = 1;  // Día de campaña en que se desbloquea
    std::array<GeneralSkill, 3> skills = {};
    PortraitStyle portrait = {};
};

struct GeneralState {
    std::uint16_t general_id = kInvalidGeneralId;
    std::uint8_t owner_nation = world::kNoNation;
    GeneralStatus status = GeneralStatus::Locked;
    std::int32_t level = 1;               // 1..5
    std::int32_t xp = 0;
    std::uint32_t attached_army_id = kInvalidMilitaryId;
    std::uint16_t deploy_province_id = world::kNoProvince;
    std::int64_t ready_at_time = 0;       // Timestamp (s) cuando termina movilización/recuperación
    std::int64_t timer_token = 0;
    simulation::EventId timer_event_id = simulation::kInvalidEventId;
    std::int32_t battles_fought = 0;
    std::int32_t battles_won = 0;
};

inline const char* general_specialty_es(GeneralSpecialty sp) noexcept {
    switch (sp) {
        case GeneralSpecialty::Infantry:  return "Infantería";
        case GeneralSpecialty::Artillery: return "Artillería";
        case GeneralSpecialty::Armor:     return "Blindados";
        case GeneralSpecialty::Cavalry:   return "Caballería";
        case GeneralSpecialty::Naval:     return "Almirantazgo";
        case GeneralSpecialty::Air:       return "Aviación";
        case GeneralSpecialty::Fortress:  return "Fortificación";
        default:                          return "Mando";
    }
}

inline const char* general_status_es(GeneralStatus st) noexcept {
    switch (st) {
        case GeneralStatus::Locked:     return "Bloqueado";
        case GeneralStatus::Ready:      return "Disponible";
        case GeneralStatus::Mobilizing: return "Movilizando";
        case GeneralStatus::Deployed:   return "Desplegado";
        case GeneralStatus::Recovering: return "En recuperación";
        default:                        return "Desconocido";
    }
}

inline UnitDomain required_domain_for_specialty(GeneralSpecialty sp) noexcept {
    return (sp == GeneralSpecialty::Naval) ? UnitDomain::Naval : UnitDomain::Land;
}

inline std::int32_t general_xp_threshold_for_next_level(std::int32_t level) noexcept {
    switch (level) {
        case 1: return 100;
        case 2: return 250;
        case 3: return 500;
        case 4: return 900;
        default: return 0; // Nivel máximo (5)
    }
}

inline std::int32_t evaluate_general_skill_value(
    const GeneralSkill& sk,
    std::int32_t level) noexcept {
    const std::int32_t lvl = (level < 1) ? 1 : (level > kMaxGeneralLevel ? kMaxGeneralLevel : level);
    return sk.base_value + (lvl - 1) * sk.per_level_step;
}

/// Devuelve la especificación global de un general por su ID único (o nullptr si no existe).
const GeneralSpec* find_general_spec(std::uint16_t general_id) noexcept;

/// Catálogo completo de generales históricos y de respaldo.
const std::vector<GeneralSpec>& all_general_specs() noexcept;

/// Devuelve los generales pertenecientes exclusivamente a la nación indicada.
/// Resuelve por nombre histórico exacto/normalizado (Europa 1908) y usa respaldo
/// regional determinista para mundos procedurales sin mezclar héroes extranjeros.
std::vector<const GeneralSpec*> generals_catalog_for_nation(
    const char* nation_name,
    std::uint8_t nation_id) noexcept;

} // namespace engine::military

#endif // ENGINE_MILITARY_GENERALS_DATA_HPP
