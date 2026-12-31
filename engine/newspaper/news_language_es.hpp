#ifndef ENGINE_NEWSPAPER_NEWS_LANGUAGE_ES_HPP
#define ENGINE_NEWSPAPER_NEWS_LANGUAGE_ES_HPP

#include <cstdint>
#include <string>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/economy/economy_types.hpp"
#include "engine/economy/world_market_types.hpp"
#include "engine/military/military_types.hpp"

namespace engine::newspaper::lang {

/// Resultado redactado en español natural, diferenciando tono periodístico y alerta operativa.
struct ComposedNewsText {
    std::string headline;
    std::string body;
    std::string alert_headline;
    std::string alert_body;
    std::string alert_action_hint;
};

/// Perfil gramatical de una nación en español (género, artículo, gentilicios y forma formal).
struct NationGrammarView {
    std::string name;         // Nombre propio corto (p. ej. "Alemania")
    std::string formal;       // Forma editorial (p. ej. "el Imperio alemán" o "Francia")
    std::string demonym_ms;   // "alemán"
    std::string demonym_fs;   // "alemana"
    std::string demonym_mp;   // "alemanes"
    std::string demonym_fp;   // "alemanas"
    bool starts_with_el = false;
    bool is_known = false;
};

/// Consulta el perfil gramatical para un nombre de nación dado (seguro ante nombres procedurales).
NationGrammarView resolve_nation_grammar(const std::string& raw_name);

/// Contracción gramatical española ("de el" -> "del").
std::string prep_de(const std::string& phrase);

/// Contracción gramatical española ("a el" -> "al").
std::string prep_a(const std::string& phrase);

/// Frase de fuerzas militares con concordancia correcta (p. ej. "las fuerzas alemanas" o "las tropas de Valoria").
std::string forces_phrase(const NationGrammarView& g, std::uint64_t variant_seed);

/// Frase de gobierno/cancillería con concordancia correcta (p. ej. "el Gobierno británico").
std::string government_phrase(const NationGrammarView& g, std::uint64_t variant_seed);

/// Pluralización natural española ("1 unidad" / "12 unidades").
std::string plural_count(std::int64_t n, const char* singular, const char* plural);

/// Capitaliza la primera letra compatible con UTF-8 básico español.
std::string capitalize_es(const std::string& s);

/// Nombre natural en español con minúsculas editoriales para recursos.
const char* resource_lower_es(economy::ResourceId r) noexcept;

/// Frase con artículo indeterminado para obras/edificios (con género y número).
const char* building_article_es(const char* raw_text) noexcept;

/// Limpia etiquetas técnicas internas (`#12`, `t=`, etc.) de resúmenes heredados.
std::string clean_editorial_note(const char* raw);

// --- Redactores contextuales (estrictamente deterministas y basados en hechos reales) ---

ComposedNewsText format_war_declaration(
    const std::string& aggressor_name,
    const std::string& defender_name,
    bool is_surprise,
    bool player_is_aggressor,
    bool player_is_defender,
    std::uint64_t seed);

ComposedNewsText format_diplomatic_state(
    const std::string& nation_a_name,
    const std::string& nation_b_name,
    ai::DiplomaticState new_state,
    bool is_betrayal,
    bool is_embargo,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_diplomatic_agreement(
    const std::string& from_name,
    const std::string& to_name,
    ai::DiplomaticProposalKind kind,
    ai::AgreementOutcome outcome,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_battle(
    const std::string& attacker_name,
    const std::string& defender_name,
    const std::string& province_name,
    military::UnitDomain domain,
    military::TerrainType terrain,
    military::BattleOutcome outcome,
    bool is_ranged_strike,
    bool is_amphibious,
    bool province_captured,
    std::int32_t rounds,
    std::int32_t atk_lost,
    std::int32_t def_lost,
    bool player_is_attacker,
    bool player_is_defender,
    std::uint64_t seed);

ComposedNewsText format_territory_conquest(
    const std::string& victor_name,
    const std::string& loser_name,
    const std::string& province_name,
    bool player_is_victor,
    bool player_is_loser,
    std::uint64_t seed);

ComposedNewsText format_territory_loss(
    const std::string& loser_name,
    const std::string& victor_name,
    const std::string& province_name,
    bool player_is_loser,
    std::uint64_t seed);

ComposedNewsText format_army_destroyed(
    const std::string& owner_name,
    const std::string& enemy_name,
    const std::string& province_name,
    std::int32_t units_lost,
    bool player_lost_army,
    std::uint64_t seed);

ComposedNewsText format_nation_eliminated(
    const std::string& victor_name,
    const std::string& defeated_name,
    const std::string& final_province_name,
    std::int32_t naval_spoils_count,
    std::int32_t air_spoils_count,
    bool player_is_victor,
    bool player_is_defeated,
    std::uint64_t seed);

ComposedNewsText format_capital_event(
    const std::string& nation_name,
    const std::string& old_capital,
    const std::string& new_capital,
    const std::string& captor_name,
    bool was_captured,
    bool player_lost_capital,
    bool player_captured_capital,
    std::uint64_t seed);

ComposedNewsText format_revolt(
    const std::string& nation_name,
    const std::string& province_name,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_major_construction(
    const std::string& nation_name,
    const std::string& province_name,
    const char* raw_event_text,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_resource_shortage(
    const std::string& nation_name,
    economy::ResourceId resource,
    std::int64_t deficit,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_fiscal_crisis(
    const std::string& nation_name,
    economy::InsolvencyRisk risk,
    std::int64_t daily_balance,
    std::int64_t treasury,
    bool player_involved,
    std::uint64_t seed);

ComposedNewsText format_trade_disruption(
    const std::string& player_or_a_name,
    const std::string& partner_name,
    economy::ContractState state,
    economy::AgreementEndReason end_reason,
    economy::ResourceId primary_resource,
    bool is_player_affected,
    std::uint64_t seed);

ComposedNewsText format_border_threat(
    const std::string& enemy_name,
    const std::string& player_province,
    const std::string& staging_province,
    std::int32_t enemy_units,
    bool at_war,
    std::uint64_t seed);

ComposedNewsText format_espionage_discovered(
    const std::string& actor_name,
    const std::string& target_name,
    ai::EspionageOpType op_type,
    bool succeeded,
    bool player_is_target,
    bool player_is_actor,
    std::uint64_t seed);

ComposedNewsText format_historical_event(
    const std::string& focus_nation_name,
    const char* title,
    const char* source_short,
    const char* effect_summary,
    bool is_hypothetical,
    bool player_involved,
    std::uint64_t seed);

} // namespace engine::newspaper::lang

#endif // ENGINE_NEWSPAPER_NEWS_LANGUAGE_ES_HPP
