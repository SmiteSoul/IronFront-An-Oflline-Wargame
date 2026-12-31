#include "engine/runtime/tooltip_system.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine/ai/diplomacy_system.hpp"
#include "engine/ai/intelligence_system.hpp"
#include "engine/economy/economy_system.hpp"
#include "engine/economy/world_market.hpp"
#include "engine/military/generals_data.hpp"
#include "engine/military/military_system.hpp"
#include "engine/platform/bitmap_font.hpp"
#include "engine/province/province_manager.hpp"
#include "engine/runtime/hud_theme.hpp"
#include "engine/victory/coalition_victory_system.hpp"
#include "engine/world/world_types.hpp"

namespace engine::runtime {
namespace {

constexpr float kDwellLockSeconds = 0.70f;
constexpr int kDwellMoveTolerancePx = 8;

void copy_str(char* dst, std::size_t dst_size, const char* src) noexcept {
    if (dst == nullptr || dst_size == 0U) return;
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, dst_size, "%s", src);
}

hud::Color tone_to_color(TooltipTone t) noexcept {
    switch (t) {
        case TooltipTone::Text:  return hud::kCream;
        case TooltipTone::Muted: return hud::kMuted;
        case TooltipTone::Good:  return hud::kGood;
        case TooltipTone::Bad:   return hud::kBad;
        case TooltipTone::Warn:  return hud::kWarn;
        case TooltipTone::Cyan:  return hud::kCyan;
        case TooltipTone::Brass: return hud::kBrass;
        default:                 return hud::kCream;
    }
}

hud::Color card_accent_color(TooltipCardKind k) noexcept {
    switch (k) {
        case TooltipCardKind::Breakdown: return hud::kBrass;
        case TooltipCardKind::Concept:   return hud::kCyan;
        case TooltipCardKind::Action:    return hud::kGood;
        case TooltipCardKind::Info:
        default:                         return hud::kBrassDim;
    }
}

const char* card_kind_tag_es(TooltipCardKind k) noexcept {
    switch (k) {
        case TooltipCardKind::Breakdown: return "DESGLOSE";
        case TooltipCardKind::Concept:   return "CONCEPTO";
        case TooltipCardKind::Action:    return "ACCIÓN";
        case TooltipCardKind::Info:
        default:                         return "";
    }
}

int count_wrapped_lines(const char* text, int max_w, int max_lines) noexcept {
    if (text == nullptr || text[0] == '\0' || max_w < 18) return 0;
    const int max_chars = std::max(6, max_w / 6);
    const char* p = text;
    int line = 0;
    while (*p != '\0' && line < max_lines) {
        while (*p == ' ') ++p;
        if (*p == '\0') break;
        int len = 0;
        int last_space = -1;
        const char* scan = p;
        while (*scan != '\0' && *scan != '\n' && len < max_chars) {
            const char* prev = scan;
            const std::uint32_t cp = engine::platform::next_utf8_codepoint(scan);
            if (cp == ' ') last_space = static_cast<int>(prev - p);
            ++len;
        }
        std::size_t byte_len = static_cast<std::size_t>(scan - p);
        if (*scan != '\0' && *scan != '\n' && last_space > 0) {
            byte_len = static_cast<std::size_t>(last_space);
        }
        if (byte_len == 0U) break;
        p += byte_len;
        if (*p == '\n') ++p;
        ++line;
    }
    return std::max(1, line);
}

const char* nation_label_safe(const TooltipDataContext& ctx, std::uint8_t nid) noexcept {
    if (ctx.world_map == nullptr || nid >= ctx.world_map->nations.size()) return "Nación";
    const auto& n = ctx.world_map->nations[nid];
    return !n.name.empty() ? n.name.c_str() : "Nación";
}

} // namespace

void format_int_es(std::int64_t val, char* buf, std::size_t buf_size, bool force_sign) noexcept {
    if (buf == nullptr || buf_size == 0U) return;
    const std::int64_t av = (val < 0) ? -val : val;
    const char* sign = (val < 0) ? "-" : (force_sign && val > 0 ? "+" : "");
    if (av >= 1000000LL) {
        std::snprintf(buf, buf_size, "%s%lld.%lldM", sign,
                      static_cast<long long>(av / 1000000LL),
                      static_cast<long long>((av % 1000000LL) / 100000LL));
    } else if (av >= 10000LL) {
        std::snprintf(buf, buf_size, "%s%lld.%lldk", sign,
                      static_cast<long long>(av / 1000LL),
                      static_cast<long long>((av % 1000LL) / 100LL));
    } else {
        std::snprintf(buf, buf_size, "%s%lld", sign, static_cast<long long>(av));
    }
}

void TooltipCard::reset(TooltipCardKind k, const char* title_str, const char* sub_str) noexcept {
    kind = k;
    copy_str(title, sizeof(title), title_str);
    copy_str(subtitle, sizeof(subtitle), sub_str);
    line_count = 0;
    link_count = 0;
}

void TooltipCard::add_text(const char* text, TooltipTone tone) noexcept {
    if (line_count >= kMaxTooltipLines || text == nullptr || text[0] == '\0') return;
    TooltipLine& ln = lines[line_count++];
    ln = TooltipLine{};
    ln.kind = TooltipLineKind::Text;
    ln.label_tone = tone;
    copy_str(ln.label, sizeof(ln.label), text);
}

void TooltipCard::add_wrap(const char* text, TooltipTone tone) noexcept {
    if (line_count >= kMaxTooltipLines || text == nullptr || text[0] == '\0') return;
    TooltipLine& ln = lines[line_count++];
    ln = TooltipLine{};
    ln.kind = TooltipLineKind::Wrap;
    ln.label_tone = tone;
    copy_str(ln.label, sizeof(ln.label), text);
}

void TooltipCard::add_section(const char* text, TooltipTone tone) noexcept {
    if (line_count >= kMaxTooltipLines || text == nullptr || text[0] == '\0') return;
    TooltipLine& ln = lines[line_count++];
    ln = TooltipLine{};
    ln.kind = TooltipLineKind::Section;
    ln.label_tone = tone;
    copy_str(ln.label, sizeof(ln.label), text);
}

void TooltipCard::add_separator() noexcept {
    if (line_count >= kMaxTooltipLines) return;
    TooltipLine& ln = lines[line_count++];
    ln = TooltipLine{};
    ln.kind = TooltipLineKind::Separator;
}

void TooltipCard::add_pair(
    const char* label,
    const char* value,
    TooltipTone val_tone,
    TooltipTone lbl_tone) noexcept {
    if (line_count >= kMaxTooltipLines || label == nullptr) return;
    TooltipLine& ln = lines[line_count++];
    ln = TooltipLine{};
    ln.kind = TooltipLineKind::Pair;
    ln.label_tone = lbl_tone;
    ln.value_tone = val_tone;
    copy_str(ln.label, sizeof(ln.label), label);
    copy_str(ln.value, sizeof(ln.value), value != nullptr ? value : "");
}

void TooltipCard::add_signed_pair(
    const char* label,
    std::int64_t value,
    const char* suffix,
    TooltipTone lbl_tone) noexcept {
    char num[32];
    format_int_es(value, num, sizeof(num), true);
    char full[40];
    std::snprintf(full, sizeof(full), "%s%s", num, suffix != nullptr ? suffix : "");
    const TooltipTone vt = (value > 0) ? TooltipTone::Good : (value < 0 ? TooltipTone::Bad : TooltipTone::Muted);
    add_pair(label, full, vt, lbl_tone);
}

void TooltipCard::add_concept_link(const char* label, ConceptId concept_id) noexcept {
    add_drill_link(label, TooltipDrillKind::Concept, static_cast<std::uint32_t>(concept_id), 0U);
}

void TooltipCard::add_drill_link(
    const char* label,
    TooltipDrillKind drill_kind,
    std::uint32_t a,
    std::uint32_t b) noexcept {
    if (link_count >= kMaxTooltipLinks || label == nullptr || label[0] == '\0') return;
    TooltipLink& lk = links[link_count++];
    copy_str(lk.label, sizeof(lk.label), label);
    lk.kind = drill_kind;
    lk.a = a;
    lk.b = b;
}

// ============================================================================
// Enciclopedia de conceptos vinculados (Europa Universalis V)
// ============================================================================

const char* concept_title_es(ConceptId id) noexcept {
    switch (id) {
        case ConceptId::MoraleProvincial:   return "Moral provincial";
        case ConceptId::RevoltRisk:         return "Riesgo de revuelta";
        case ConceptId::IndustrialCapacity: return "Capacidad industrial (CI)";
        case ConceptId::Dissent:            return "Disenso civil";
        case ConceptId::Supplies:           return "Suministros militares";
        case ConceptId::CriticalReserve:    return "Reserva crítica";
        case ConceptId::Shortage:           return "Escasez de recursos";
        case ConceptId::Rationing:          return "Racionamiento civil";
        case ConceptId::Taxation:           return "Tipo impositivo";
        case ConceptId::Corruption:         return "Corrupción fiscal";
        case ConceptId::FiscalCrisis:       return "Crisis fiscal y deuda";
        case ConceptId::NavalBlockade:      return "Bloqueo marítimo";
        case ConceptId::TradeEmbargo:       return "Embargo bilateral";
        case ConceptId::TradeEfficiency:    return "Eficiencia comercial";
        case ConceptId::DiplomaticOpinion:  return "Opinión diplomática";
        case ConceptId::DiplomaticTrust:    return "Confianza diplomática";
        case ConceptId::BorderFriction:     return "Fricción fronteriza";
        case ConceptId::ForcedMarch:        return "Marcha forzada";
        case ConceptId::MoveDelay:          return "Retraso táctico";
        case ConceptId::CombatPosture:      return "Postura táctica";
        case ConceptId::Fortress:           return "Fortaleza poligonal";
        case ConceptId::Railroad:           return "Ferrocarril";
        case ConceptId::Harbor:             return "Puerto marítimo";
        case ConceptId::FogOfWar:           return "Niebla de guerra";
        case ConceptId::CounterIntel:       return "Contrainteligencia";
        case ConceptId::PowerIndex:         return "Índice de Poder (IP)";
        case ConceptId::VictoryPoints:      return "Puntos de Victoria (PV)";
        case ConceptId::StackingPenalty:    return "Eficiencia de pila";
        case ConceptId::Count:
        default:                            return "Concepto";
    }
}

TooltipCard build_concept_card(ConceptId id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Concept, concept_title_es(id), "Regla del motor");
    switch (id) {
        case ConceptId::MoraleProvincial:
            c.add_wrap("Converge diariamente hacia la moral objetivo según distancia a la capital, escasez, guerra, ocupación, guarnición, edificios y provincias vecinas.", TooltipTone::Text);
            c.add_separator();
            c.add_wrap("Una moral baja reduce producción e impuestos y eleva el riesgo de revuelta. Si cae al extremo, la provincia puede rebelarse o desertar.", TooltipTone::Warn);
            c.add_concept_link("Revuelta", ConceptId::RevoltRisk);
            c.add_concept_link("Escasez", ConceptId::Shortage);
            break;
        case ConceptId::RevoltRisk:
            c.add_wrap("Probabilidad diaria de disturbios o alzamiento cuando la moral provincial permanece bajo el umbral crítico durante varios días seguidos.", TooltipTone::Text);
            c.add_wrap("Una guarnición suficiente estabiliza provincias con moral baja; los edificios de transporte y defensa ayudan a sostener la moral objetivo.", TooltipTone::Muted);
            c.add_concept_link("Moral", ConceptId::MoraleProvincial);
            c.add_concept_link("Fortaleza", ConceptId::Fortress);
            break;
        case ConceptId::IndustrialCapacity:
            c.add_wrap("La CI base proviene de provincias y fábricas operativas. La CI efectiva se reduce si faltan materias primas o si sube el disenso civil.", TooltipTone::Text);
            c.add_wrap("Se reparte al 100% entre Bienes de consumo, Producción/obras, Suministros, Refuerzos y Mejoras.", TooltipTone::Muted);
            c.add_concept_link("Disenso", ConceptId::Dissent);
            c.add_concept_link("Suministros", ConceptId::Supplies);
            break;
        case ConceptId::Dissent:
            c.add_wrap("Malestar civil (0-100%) que aumenta cuando la CI asignada a Bienes de consumo queda por debajo de la demanda nacional.", TooltipTone::Text);
            c.add_wrap("Cada nivel de disenso penaliza directamente la CI efectiva disponible para obras, suministros y guerra.", TooltipTone::Bad);
            c.add_concept_link("CI", ConceptId::IndustrialCapacity);
            break;
        case ConceptId::Supplies:
            c.add_wrap("Reserva nacional de abastecimiento militar generada por la CI asignada a Suministros y consumida diariamente por los ejércitos activos.", TooltipTone::Text);
            c.add_wrap("Si el abastecimiento cae, la eficiencia baja (25-100%) y las tropas pierden moral, organización y capacidad combativa.", TooltipTone::Warn);
            c.add_concept_link("CI", ConceptId::IndustrialCapacity);
            break;
        case ConceptId::CriticalReserve:
            c.add_wrap("Cada recurso tiene 3 umbrales dinámicos basados en su consumo diario: Crítica (riesgo inmediato), Deseada (objetivo) y Máxima (techo de acumulación).", TooltipTone::Text);
            c.add_wrap("Los acuerdos de exportación protegen automáticamente la reserva crítica para evitar vaciar las existencias esenciales.", TooltipTone::Muted);
            c.add_concept_link("Escasez", ConceptId::Shortage);
            break;
        case ConceptId::Shortage:
            c.add_wrap("Ocurre cuando las existencias no cubren el consumo diario. Reduce la eficiencia productiva, la moral provincial y la eficacia de combate.", TooltipTone::Bad);
            c.add_wrap("Sustituya energía/alimentos, ajuste racionamiento o negocie importaciones bilaterales antes de agotar reservas.", TooltipTone::Muted);
            c.add_concept_link("Reserva crít.", ConceptId::CriticalReserve);
            c.add_concept_link("Racionamiento", ConceptId::Rationing);
            break;
        case ConceptId::Rationing:
            c.add_wrap("Ajusta la demanda civil base de alimentos y energía (50-125%). Reducirlo ahorra recursos en emergencia.", TooltipTone::Text);
            c.add_wrap("Por debajo del 100% penaliza la productividad industrial y la moral diaria provincial.", TooltipTone::Warn);
            c.add_concept_link("Escasez", ConceptId::Shortage);
            c.add_concept_link("Impuestos", ConceptId::Taxation);
            break;
        case ConceptId::Taxation:
            c.add_wrap("Tipo impositivo nacional (50-150%, 100 = estándar). Subirlo aumenta la recaudación fiscal pero presiona la moral provincial.", TooltipTone::Text);
            c.add_wrap("Bajarlo reduce ingresos inmediatamente y alivia la tensión social.", TooltipTone::Muted);
            c.add_concept_link("Corrupción", ConceptId::Corruption);
            c.add_concept_link("Moral", ConceptId::MoraleProvincial);
            break;
        case ConceptId::Corruption:
            c.add_wrap("Pérdida porcentual descontada de los ingresos brutos por sobreexpansión territorial, distancia media a la capital y déficits.", TooltipTone::Text);
            c.add_wrap("También merma la eficiencia industrial. Reducir la distancia efectiva con ferrocarriles y estabilizar el presupuesto la contiene.", TooltipTone::Muted);
            c.add_concept_link("Crisis fiscal", ConceptId::FiscalCrisis);
            break;
        case ConceptId::FiscalCrisis:
            c.add_wrap("Escalada progresiva (7 etapas) cuando el déficit y la deuda comprometen la solvencia: frena inversiones, obras, gastos opcionales y refuerzos.", TooltipTone::Bad);
            c.add_wrap("La deuda de emergencia está acotada y cobra intereses diarios reales descontados del presupuesto.", TooltipTone::Muted);
            c.add_concept_link("Corrupción", ConceptId::Corruption);
            break;
        case ConceptId::NavalBlockade:
            c.add_wrap("Medida bélica o naval que interrumpe rutas marítimas comerciales y reduce drásticamente la eficiencia comercial del socio.", TooltipTone::Bad);
            c.add_wrap("Suspende contratos marítimos dependientes y agrava el riesgo de escasez en naciones dependientes del mar.", TooltipTone::Muted);
            c.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
            c.add_concept_link("Embargo", ConceptId::TradeEmbargo);
            break;
        case ConceptId::TradeEmbargo:
            c.add_wrap("Decisión unilateral bilateral que bloquea contratos y transferencias comerciales entre dos naciones mientras permanezca activa.", TooltipTone::Warn);
            c.add_wrap("A diferencia del bloqueo marítimo, es una sanción diplomática y comercial sin requerir flota desplegada.", TooltipTone::Muted);
            c.add_concept_link("Bloqueo naval", ConceptId::NavalBlockade);
            break;
        case ConceptId::TradeEfficiency:
            c.add_wrap("Porcentaje efectivo que llega al destino en una ruta bilateral. Parte de la base de ruta y aplica diplomacia, infraestructura, mar, tránsito y restricciones.", TooltipTone::Text);
            c.add_wrap("Mejorar ferrocarriles, puertos y relaciones aumenta el rendimiento comercial real.", TooltipTone::Muted);
            c.add_concept_link("Bloqueo naval", ConceptId::NavalBlockade);
            c.add_concept_link("Ferrocarril", ConceptId::Railroad);
            break;
        case ConceptId::DiplomaticOpinion:
            c.add_wrap("Valoración bilateral (-100 a +100) influida por fronteras, guerras, tratados honrados o rotos, concesiones y acuerdos.", TooltipTone::Text);
            c.add_wrap("Determina si la IA acepta pactos, derechos de paso, alianzas o acuerdos comerciales.", TooltipTone::Muted);
            c.add_concept_link("Confianza", ConceptId::DiplomaticTrust);
            c.add_concept_link("Fricción", ConceptId::BorderFriction);
            break;
        case ConceptId::DiplomaticTrust:
            c.add_wrap("Fiabilidad percibida (0-100). Sube al honrar tratados y baja gravemente al romper acuerdos o declarar guerras por sorpresa.", TooltipTone::Text);
            c.add_concept_link("Opinión", ConceptId::DiplomaticOpinion);
            break;
        case ConceptId::BorderFriction:
            c.add_wrap("Tensión territorial (0-100) derivada de provincias fronterizas compartidas y fricciones recientes.", TooltipTone::Warn);
            c.add_wrap("Valores altos deterioran la opinión y aumentan la probabilidad de crisis o guerra.", TooltipTone::Muted);
            c.add_concept_link("Opinión", ConceptId::DiplomaticOpinion);
            break;
        case ConceptId::ForcedMarch:
            c.add_wrap("Aumenta la velocidad de marcha terrestre (+40% aprox.) a cambio de mayor desgaste de organización y moral.", TooltipTone::Warn);
            c.add_wrap("Desactívela antes de entrar en combate para que las tropas recuperen cohesión.", TooltipTone::Muted);
            c.add_concept_link("Postura", ConceptId::CombatPosture);
            break;
        case ConceptId::MoveDelay:
            c.add_wrap("Retiene la partida de un ejército durante 24 horas para coordinar ataques simultáneos o esperar refuerzos antes del cruce.", TooltipTone::Text);
            break;
        case ConceptId::CombatPosture:
            c.add_wrap("Doctrina táctica: Ofensiva prioriza daño, Defensiva protege posición y organización, y Retirada intenta desenganchar.", TooltipTone::Text);
            c.add_concept_link("Ef. de pila", ConceptId::StackingPenalty);
            break;
        case ConceptId::Fortress:
            c.add_wrap("Estructura defensiva (Nv 1-5) que reduce el daño recibido en la provincia y eleva la moral objetivo. Niveles altos ocultan la composición exacta al enemigo.", TooltipTone::Text);
            c.add_concept_link("Moral", ConceptId::MoraleProvincial);
            break;
        case ConceptId::Railroad:
            c.add_wrap("Multiplica la movilidad terrestre de tropas amigas, mitiga la penalización por distancia a la capital y mejora la infraestructura comercial.", TooltipTone::Text);
            c.add_concept_link("Moral", ConceptId::MoraleProvincial);
            c.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
            break;
        case ConceptId::Harbor:
            c.add_wrap("Habilita rutas marítimas comerciales, embarque anfibio y construcción de unidades navales en provincias costeras.", TooltipTone::Text);
            c.add_concept_link("Bloqueo naval", ConceptId::NavalBlockade);
            break;
        case ConceptId::FogOfWar:
            c.add_wrap("Limita la visión sobre ejércitos, obras y diplomacia de otras naciones según fronteras, fortalezas, visión compartida y agentes desplegados.", TooltipTone::Text);
            c.add_concept_link("Contraintel.", ConceptId::CounterIntel);
            break;
        case ConceptId::CounterIntel:
            c.add_wrap("Desplegar agentes en territorio propio protege industrias e infraestructuras frente a sabotaje y aumenta el riesgo de captura de espías enemigos.", TooltipTone::Text);
            break;
        case ConceptId::PowerIndex:
            c.add_wrap("Puntuación compuesta que mide la fuerza real nacional en 7 pilares: Territorio, Moral, Edificios, Economía, Militar, Estabilidad y Diplomacia.", TooltipTone::Text);
            c.add_concept_link("Puntos PV", ConceptId::VictoryPoints);
            break;
        case ConceptId::VictoryPoints:
            c.add_wrap("Se acumulan progresivamente según rango, territorio y liderazgo en coalición para alcanzar la victoria sostenida.", TooltipTone::Text);
            c.add_concept_link("Índice IP", ConceptId::PowerIndex);
            break;
        case ConceptId::StackingPenalty:
            c.add_wrap("Concentrar demasiadas unidades en un mismo punto reduce la eficiencia de pila (plena hasta 20 unidades, decreciente hasta 50).", TooltipTone::Warn);
            c.add_wrap("Divida columnas excesivas para mantener máxima eficacia de combate.", TooltipTone::Muted);
            break;
        case ConceptId::Count:
        default:
            c.add_wrap("Sin descripción disponible.", TooltipTone::Muted);
            break;
    }
    return c;
}

// ============================================================================
// Desgloses dinámicos con datos reales del motor (Victoria 3 + enlaces CK3)
// ============================================================================

TooltipCard build_resource_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept {
    TooltipCard c;
    const char* name = economy::resource_name_es(res);
    const char* unit = economy::resource_unit_es(res);
    char sub[64];
    std::snprintf(sub, sizeof(sub), "Unidad: %s", unit);
    c.reset(TooltipCardKind::Breakdown, name, sub);
    if (ctx.economy == nullptr) {
        c.add_wrap("Sin datos económicos.", TooltipTone::Muted);
        return c;
    }
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) {
        c.add_wrap("Nación sin economía activa.", TooltipTone::Muted);
        return c;
    }
    const auto ridx = static_cast<std::size_t>(res);
    if (ridx >= economy::kResourceCount) return c;
    const auto& rl = ne->resources[ridx];
    const auto& fc = ne->forecast;
    char buf[40];

    format_int_es(rl.stock, buf, sizeof(buf));
    c.add_pair("Existencias", buf, TooltipTone::Brass);
    c.add_signed_pair("Producción diaria", rl.production);
    if (rl.gross_production > rl.production) {
        char gb[40];
        format_int_es(rl.gross_production, gb, sizeof(gb), true);
        c.add_pair("Prod. bruta (antes pen.)", gb, TooltipTone::Muted);
    }
    c.add_signed_pair("Consumo diario", -rl.consumption);
    c.add_separator();
    c.add_signed_pair("Balance neto/día", rl.net_variation);

    const std::int32_t days = fc.days_until_depletion[ridx];
    if (days < 0) {
        c.add_pair("Duración reservas", "Estable (+)", TooltipTone::Good);
    } else if (days == 0 && rl.stock <= 0) {
        c.add_pair("Duración reservas", "Agotado", TooltipTone::Bad);
    } else {
        std::snprintf(buf, sizeof(buf), "%d días", days);
        c.add_pair("Duración reservas", buf, days <= 5 ? TooltipTone::Bad : (days <= 12 ? TooltipTone::Warn : TooltipTone::Text));
    }

    const auto st = fc.reserve_status[ridx];
    const TooltipTone st_tone =
        (st == economy::ReserveStatus::Critical) ? TooltipTone::Bad :
        (st == economy::ReserveStatus::Low) ? TooltipTone::Warn :
        (st == economy::ReserveStatus::Optimal) ? TooltipTone::Good : TooltipTone::Cyan;
    c.add_pair("Estado de reserva", economy::reserve_status_es(st), st_tone);

    char b1[20], b2[20], b3[20];
    format_int_es(fc.critical_reserve[ridx], b1, sizeof(b1));
    format_int_es(fc.desired_reserve[ridx], b2, sizeof(b2));
    format_int_es(fc.max_reserve[ridx], b3, sizeof(b3));
    std::snprintf(buf, sizeof(buf), "%s/%s/%s", b1, b2, b3);
    c.add_pair("Umbrales Crít/Des/Máx", buf, TooltipTone::Muted);

    if (rl.consecutive_shortages > 0U || rl.last_deficit > 0) {
        std::snprintf(buf, sizeof(buf), "%u días (-%lld)",
                      static_cast<unsigned>(rl.consecutive_shortages),
                      static_cast<long long>(rl.last_deficit));
        c.add_pair("Racha de escasez", buf, TooltipTone::Bad);
    }

    c.add_drill_link("Ingresos", TooltipDrillKind::ResourceIncome, nation_id, static_cast<std::uint32_t>(res));
    c.add_drill_link("Consumo", TooltipDrillKind::ResourceConsumption, nation_id, static_cast<std::uint32_t>(res));
    c.add_concept_link("Reserva crít.", ConceptId::CriticalReserve);
    if (res == economy::ResourceId::Money) {
        c.add_drill_link("Presupuesto", TooltipDrillKind::FiscalBudget, nation_id, 0U);
    } else if (rl.consecutive_shortages > 0U || st == economy::ReserveStatus::Critical) {
        c.add_concept_link("Escasez", ConceptId::Shortage);
    } else if (ne->ic.limiting_resource == res && ne->ic.raw_material_throttle_pct < 100) {
        c.add_drill_link("Ver CI", TooltipDrillKind::IndustrialCapacity, nation_id, 0U);
    }
    return c;
}

TooltipCard build_resource_income_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept {
    TooltipCard c;
    char title[64];
    std::snprintf(title, sizeof(title), "Ingresos: %s", economy::resource_name_es(res));
    c.reset(TooltipCardKind::Breakdown, title, "Desglose real diario");
    if (ctx.economy == nullptr) return c;
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) return c;
    const auto ridx = static_cast<std::size_t>(res);
    if (ridx >= economy::kResourceCount) return c;

    const auto& rl = ne->resources[ridx];
    const bool is_money = (res == economy::ResourceId::Money);
    const std::int64_t net_trade = (ctx.market != nullptr)
        ? (is_money
            ? ctx.market->net_daily_trade_money(nation_id)
            : ctx.market->net_daily_trade_flow(nation_id, res))
        : 0LL;

    char buf[48];
    if (is_money) {
        const auto& b = ne->budget;
        c.add_section("FUENTES DE INGRESO");
        c.add_signed_pair("Impuestos provinciales", b.tax_revenue);
        if (b.commerce_revenue > 0) {
            c.add_signed_pair("Comercio provincial", b.commerce_revenue);
        }
        if (b.consumer_goods_revenue > 0) {
            c.add_signed_pair("Bienes de consumo (CI)", b.consumer_goods_revenue);
        }
        if (b.corruption_loss > 0) {
            std::snprintf(buf, sizeof(buf), "-%lld (%d%%)",
                          static_cast<long long>(b.corruption_loss), b.corruption_pct);
            c.add_pair("Corrupción fiscal", buf, TooltipTone::Bad);
        }
        c.add_separator();
        c.add_signed_pair("Ingreso neto diario", b.net_income);
        if (net_trade != 0) {
            c.add_signed_pair("Acuerdos comerciales/día", net_trade);
        }
    } else {
        c.add_signed_pair("Producción bruta prov.", rl.gross_production);
        if (ne->total_prod_efficiency_pct < 100) {
            std::snprintf(buf, sizeof(buf), "%d%%", ne->total_prod_efficiency_pct);
            c.add_pair("Eficiencia productiva", buf,
                       ne->total_prod_efficiency_pct >= 80 ? TooltipTone::Warn : TooltipTone::Bad);
            if (ne->shortage_prod_penalty_pct > 0) {
                std::snprintf(buf, sizeof(buf), "-%d%%", ne->shortage_prod_penalty_pct);
                c.add_pair("  Penal. escasez", buf, TooltipTone::Bad);
            }
            if (ne->corruption_prod_penalty_pct > 0) {
                std::snprintf(buf, sizeof(buf), "-%d%%", ne->corruption_prod_penalty_pct);
                c.add_pair("  Penal. corrupción", buf, TooltipTone::Warn);
            }
            if (ne->rationing_prod_penalty_pct > 0) {
                std::snprintf(buf, sizeof(buf), "-%d%%", ne->rationing_prod_penalty_pct);
                c.add_pair("  Penal. racionamiento", buf, TooltipTone::Warn);
            }
        }
        c.add_separator();
        c.add_signed_pair("Producción efectiva/día", rl.production);
        if (net_trade != 0) {
            c.add_signed_pair("Comercio bilateral/día", net_trade);
            c.add_signed_pair("Total con comercio", rl.production + net_trade);
        }
    }

    struct ProvContrib {
        std::uint16_t pid = 0;
        std::int64_t amount = 0;
        std::int32_t mod_pct = 100;
        bool is_double = false;
    };
    std::array<ProvContrib, 5> top = {};
    std::size_t top_count = 0;
    std::size_t total_sources = 0;

    const std::size_t max_pids = (ctx.world_map != nullptr)
        ? ctx.world_map->provinces.size()
        : 4096U;
    for (std::size_t i = 0; i < max_pids; ++i) {
        const auto pid = static_cast<std::uint16_t>(i);
        const auto* pe = ctx.economy->province_economy(pid);
        if (pe == nullptr) break;
        if (pe->nation_id != nation_id) continue;

        std::int64_t contrib = 0;
        std::int32_t mod = pe->modifier_pct;
        bool dbl = false;
        if (is_money) {
            const std::int64_t scaled_tax =
                (pe->tax_income * static_cast<std::int64_t>(std::max<std::int32_t>(0, pe->tax_modifier_pct))) / 100LL;
            contrib = (scaled_tax * static_cast<std::int64_t>(ne->sliders.tax_rate_pct)) / 100LL;
            mod = pe->tax_modifier_pct;
            if (pe->has_secondary_resource && pe->secondary_resource == economy::ResourceId::Money &&
                pe->secondary_production > 0) {
                contrib += pe->secondary_production;
                dbl = true;
            }
        } else {
            if (pe->primary_resource == res && pe->effective_production > 0) {
                contrib += pe->effective_production;
            }
            if (pe->has_secondary_resource && pe->secondary_resource == res && pe->secondary_production > 0) {
                contrib += pe->secondary_production;
                dbl = true;
            }
        }
        if (contrib <= 0) continue;
        ++total_sources;

        if (top_count < top.size() || contrib > top[top_count - 1U].amount) {
            std::size_t pos = (top_count < top.size()) ? top_count : (top.size() - 1U);
            if (top_count < top.size()) ++top_count;
            while (pos > 0U && contrib > top[pos - 1U].amount) {
                top[pos] = top[pos - 1U];
                --pos;
            }
            top[pos] = ProvContrib{pid, contrib, mod, dbl};
        }
    }

    if (top_count > 0U) {
        char sec[48];
        std::snprintf(sec, sizeof(sec), "PROVINCIAS PRODUCTORAS (%zu)", total_sources);
        c.add_section(sec);
        for (std::size_t i = 0; i < top_count; ++i) {
            const ProvContrib& pc = top[i];
            const char* pname = (ctx.world_map != nullptr && pc.pid < ctx.world_map->provinces.size())
                ? ctx.world_map->provinces[pc.pid].name.c_str()
                : "Provincia";
            char lbl[64];
            if (pc.is_double && !is_money) {
                std::snprintf(lbl, sizeof(lbl), "%.20s (2x)", pname);
            } else {
                std::snprintf(lbl, sizeof(lbl), "%.24s", pname);
            }
            if (pc.mod_pct != 100 && !is_money) {
                std::snprintf(buf, sizeof(buf), "+%lld (%d%%)",
                              static_cast<long long>(pc.amount), pc.mod_pct);
            } else {
                std::snprintf(buf, sizeof(buf), "+%lld", static_cast<long long>(pc.amount));
            }
            c.add_pair(lbl, buf, TooltipTone::Good);
        }
        if (total_sources > top_count) {
            std::snprintf(buf, sizeof(buf), "+%zu más", total_sources - top_count);
            c.add_pair("Otras provincias", buf, TooltipTone::Muted);
        }
    } else if (!is_money) {
        c.add_text("Sin provincias productoras propias.", TooltipTone::Warn);
    }

    c.add_drill_link("Consumo", TooltipDrillKind::ResourceConsumption, nation_id, static_cast<std::uint32_t>(res));
    if (is_money) {
        c.add_drill_link("Presupuesto", TooltipDrillKind::FiscalBudget, nation_id, 0U);
    } else {
        c.add_drill_link("Resumen", TooltipDrillKind::Resource, nation_id, static_cast<std::uint32_t>(res));
        if (ne->ic.limiting_resource == res && ne->ic.raw_material_throttle_pct < 100) {
            c.add_drill_link("Ver CI", TooltipDrillKind::IndustrialCapacity, nation_id, 0U);
        }
    }
    return c;
}

TooltipCard build_resource_consumption_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    economy::ResourceId res) noexcept {
    TooltipCard c;
    char title[64];
    std::snprintf(title, sizeof(title), "Consumo: %s", economy::resource_name_es(res));
    c.reset(TooltipCardKind::Breakdown, title, "Desglose real diario");
    if (ctx.economy == nullptr) return c;
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) return c;
    const auto ridx = static_cast<std::size_t>(res);
    if (ridx >= economy::kResourceCount) return c;

    const auto& rl = ne->resources[ridx];
    const std::int64_t mil = ne->military_upkeep[ridx];
    const std::int64_t bld = ne->building_upkeep[ridx];
    const std::int64_t ic_raw = ne->ic.raw_input_used[ridx];
    const std::int64_t ic_dem = ne->ic.raw_input_demand[ridx];
    const std::int64_t base_c = rl.base_consumption;

    c.add_signed_pair("Base civil / nacional", -base_c);
    c.add_signed_pair("Mantenimiento militar", -mil);
    c.add_signed_pair("Mantenimiento edificios", -bld);
    if (ic_dem > 0 || ic_raw > 0) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "-%lld (dem. %lld)",
                      static_cast<long long>(ic_raw),
                      static_cast<long long>(ic_dem));
        c.add_pair("Demanda industrial (CI)", buf,
                   (ic_raw < ic_dem) ? TooltipTone::Warn : TooltipTone::Muted);
    }
    c.add_separator();
    c.add_signed_pair("Total consumo diario", -rl.consumption);
    if (res == economy::ResourceId::Money && ne->budget.debt_interest_expense > 0) {
        c.add_signed_pair("Intereses de deuda", -ne->budget.debt_interest_expense);
    }

    if (economy::is_food_resource(res)) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "Grano %d%% | Pesca %d%%",
                      ne->sliders.grain_share_pct, ne->sliders.fish_share_pct());
        c.add_pair("Reparto alimentos", buf, TooltipTone::Cyan);
        c.add_concept_link("Racionamiento", ConceptId::Rationing);
    } else if (economy::is_energy_resource(res)) {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "Car %d%% Pet %d%% Gas %d%%",
                      ne->sliders.coal_share_pct, ne->sliders.oil_share_pct, ne->sliders.gas_share_pct());
        c.add_pair("Reparto energía", buf, TooltipTone::Cyan);
        c.add_concept_link("Racionamiento", ConceptId::Rationing);
    }
    c.add_drill_link("Ingresos", TooltipDrillKind::ResourceIncome, nation_id, static_cast<std::uint32_t>(res));
    c.add_drill_link("Ver CI", TooltipDrillKind::IndustrialCapacity, nation_id, 0U);
    return c;
}

TooltipCard build_ic_card(const TooltipDataContext& ctx, std::uint8_t nation_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Capacidad industrial (CI)", "Rendimiento real");
    if (ctx.economy == nullptr) return c;
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) return c;
    const auto& ic = ne->ic;
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d (%d niv. fábrica)", ic.base_ic, ic.factory_levels);
    c.add_pair("CI base", buf, TooltipTone::Text);
    std::snprintf(buf, sizeof(buf), "%d%%", ic.raw_material_throttle_pct);
    c.add_pair("Límite materias primas", buf,
               ic.raw_material_throttle_pct < 100 ? TooltipTone::Bad : TooltipTone::Good);
    if (ic.raw_material_throttle_pct < 100) {
        c.add_pair("Cuello de botella", economy::resource_name_es(ic.limiting_resource), TooltipTone::Bad);
    }
    std::snprintf(buf, sizeof(buf), "-%d%% (disenso %d%%)", ic.ic_dissent_penalty_pct, ic.dissent_pct);
    c.add_pair("Penalización disenso", buf, ic.ic_dissent_penalty_pct > 0 ? TooltipTone::Warn : TooltipTone::Good);
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d", ic.effective_ic);
    c.add_pair("CI efectiva", buf, TooltipTone::Brass);

    std::snprintf(buf, sizeof(buf), "%d%%", ic.production_speed_pct);
    c.add_pair("Vel. obras/producción", buf, ic.production_speed_pct >= 100 ? TooltipTone::Good : TooltipTone::Warn);
    std::snprintf(buf, sizeof(buf), "%d%%", ic.supply_efficiency_pct);
    c.add_pair("Efic. suministros", buf, ic.supply_efficiency_pct >= 90 ? TooltipTone::Good : TooltipTone::Warn);
    std::snprintf(buf, sizeof(buf), "%d%%", ic.reinforcement_rate_pct);
    c.add_pair("Tasa de refuerzos", buf, ic.reinforcement_rate_pct >= 80 ? TooltipTone::Good : TooltipTone::Warn);

    c.add_concept_link("Concepto CI", ConceptId::IndustrialCapacity);
    c.add_concept_link("Disenso", ConceptId::Dissent);
    c.add_concept_link("Suministros", ConceptId::Supplies);
    if (ic.raw_material_throttle_pct < 100) {
        c.add_drill_link(economy::resource_name_es(ic.limiting_resource),
                         TooltipDrillKind::Resource, nation_id, static_cast<std::uint32_t>(ic.limiting_resource));
    }
    return c;
}

TooltipCard build_fiscal_budget_card(const TooltipDataContext& ctx, std::uint8_t nation_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Presupuesto fiscal diario", "Ingresos y gastos reales");
    if (ctx.economy == nullptr) return c;
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) return c;
    const auto& b = ne->budget;

    c.add_section("INGRESOS");
    c.add_signed_pair("Impuestos provinciales", b.tax_revenue);
    c.add_signed_pair("Comercio provincial", b.commerce_revenue);
    c.add_signed_pair("Bienes de consumo (CI)", b.consumer_goods_revenue);
    char cbuf[40];
    std::snprintf(cbuf, sizeof(cbuf), "-%lld (%d%%)", static_cast<long long>(b.corruption_loss), b.corruption_pct);
    c.add_pair("Corrupción fiscal", cbuf, b.corruption_loss > 0 ? TooltipTone::Bad : TooltipTone::Good);
    c.add_signed_pair("Ingreso neto", b.net_income);

    c.add_section("GASTOS RECURRENTES");
    c.add_signed_pair("Administración", -b.admin_expense);
    c.add_signed_pair("Mantenimiento militar", -b.military_expense);
    c.add_signed_pair("Mantenimiento edificios", -b.building_expense);
    c.add_signed_pair("Intereses de deuda", -b.debt_interest_expense);
    c.add_separator();
    c.add_signed_pair("Balance diario", b.daily_balance);

    c.add_concept_link("Corrupción", ConceptId::Corruption);
    c.add_concept_link("Impuestos", ConceptId::Taxation);
    c.add_drill_link("Crisis y deuda", TooltipDrillKind::FiscalCrisis, nation_id, 0U);
    return c;
}

TooltipCard build_fiscal_crisis_card(const TooltipDataContext& ctx, std::uint8_t nation_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Crisis fiscal y deuda", "Estabilidad financiera");
    if (ctx.economy == nullptr) return c;
    const auto* ne = ctx.economy->nation_economy(nation_id);
    if (ne == nullptr) return c;
    const auto& cr = ne->crisis;
    const auto& fc = ne->forecast;
    char buf[40];

    c.add_pair("Etapa de crisis", economy::crisis_stage_es(cr.stage),
               cr.stage == economy::CrisisStage::Normal ? TooltipTone::Good : TooltipTone::Bad);
    std::snprintf(buf, sizeof(buf), "%s (%d/100)", economy::insolvency_risk_es(fc.insolvency_risk), fc.insolvency_risk_score);
    c.add_pair("Riesgo insolvencia", buf,
               fc.insolvency_risk == economy::InsolvencyRisk::Healthy ? TooltipTone::Good :
               (fc.insolvency_risk == economy::InsolvencyRisk::Warning ? TooltipTone::Warn : TooltipTone::Bad));
    char d1[20], d2[20];
    format_int_es(cr.debt_balance, d1, sizeof(d1));
    format_int_es(cr.max_debt_limit, d2, sizeof(d2));
    std::snprintf(buf, sizeof(buf), "%s / %s", d1, d2);
    c.add_pair("Deuda / Límite", buf, cr.debt_balance > 0 ? TooltipTone::Warn : TooltipTone::Good);
    c.add_signed_pair("Intereses diarios", -cr.debt_interest_expense);
    c.add_signed_pair("Prev. saldo 7d", fc.forecast_7d_balance);
    c.add_signed_pair("Prev. saldo 30d", fc.forecast_30d_balance);
    std::snprintf(buf, sizeof(buf), "%d%% / %d%%", cr.military_spending_cap_pct, cr.construction_speed_cap_pct);
    c.add_pair("Tope mil. / obras", buf, TooltipTone::Muted);
    if (cr.buildings_flagged_for_review > 0U) {
        std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(cr.buildings_flagged_for_review));
        c.add_pair("Edif. alto mant. revis.", buf, TooltipTone::Warn);
    }
    c.add_concept_link("Regla crisis", ConceptId::FiscalCrisis);
    c.add_drill_link("Presupuesto", TooltipDrillKind::FiscalBudget, nation_id, 0U);
    return c;
}

TooltipCard build_province_morale_card(const TooltipDataContext& ctx, std::uint16_t province_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Moral provincial", "Desglose de factores");
    if (ctx.province == nullptr) return c;
    const auto* st = ctx.province->province_state(province_id);
    if (st == nullptr) return c;
    const auto& mf = st->morale_factors;
    char buf[40];

    if (ctx.world_map != nullptr && province_id < ctx.world_map->provinces.size()) {
        copy_str(c.subtitle, sizeof(c.subtitle), ctx.world_map->provinces[province_id].name.c_str());
    }

    std::snprintf(buf, sizeof(buf), "%d%% -> %d%%", st->morale, st->target_morale);
    c.add_pair("Actual -> Objetivo", buf, st->morale >= 60 ? TooltipTone::Good : (st->morale >= 35 ? TooltipTone::Warn : TooltipTone::Bad));
    c.add_signed_pair("Cambio último ciclo", st->morale_delta, "%");
    c.add_separator();
    c.add_signed_pair("Base (propia/ocupada)", mf.base_core_or_occupied, "%");
    c.add_signed_pair("Distancia a capital", mf.capital_distance_penalty, "%");
    c.add_signed_pair("Escasez alimentaria", mf.food_shortage_penalty, "%");
    c.add_signed_pair("Escasez energía/dinero", mf.energy_money_penalty, "%");
    c.add_signed_pair("Desgaste bélico", mf.war_weariness_penalty, "%");
    c.add_signed_pair("Choque de ocupación", mf.occupation_shock_penalty, "%");
    c.add_signed_pair("Guarnición", mf.garrison_effect, "%");
    c.add_signed_pair("Edificios", mf.building_bonus, "%");
    c.add_signed_pair("Influencia vecinal", mf.neighbor_pull, "%");
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d%%", mf.clamped_target);
    c.add_pair("Moral objetivo final", buf, TooltipTone::Brass);

    c.add_concept_link("Moral", ConceptId::MoraleProvincial);
    c.add_drill_link("Revuelta", TooltipDrillKind::ProvinceRevolt, province_id, 0U);
    if (mf.food_shortage_penalty < 0 || mf.energy_money_penalty < 0) {
        c.add_concept_link("Escasez", ConceptId::Shortage);
    }
    if (st->capital_distance_hops > 1 && !st->capital_link_by_rail) {
        c.add_concept_link("Ferrocarril", ConceptId::Railroad);
    }
    return c;
}

TooltipCard build_province_revolt_card(const TooltipDataContext& ctx, std::uint16_t province_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Riesgo de revuelta", "Estabilidad provincial");
    if (ctx.province == nullptr) return c;
    const auto* st = ctx.province->province_state(province_id);
    if (st == nullptr) return c;
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d%%", st->revolt_risk_pct);
    c.add_pair("Riesgo actual", buf, st->revolt_risk_pct >= 50 ? TooltipTone::Bad : (st->revolt_risk_pct >= 20 ? TooltipTone::Warn : TooltipTone::Good));
    std::snprintf(buf, sizeof(buf), "%d días", st->low_morale_days);
    c.add_pair("Días moral crítica", buf, st->low_morale_days > 0 ? TooltipTone::Warn : TooltipTone::Muted);
    std::snprintf(buf, sizeof(buf), "%d días", st->recent_occupation_days);
    c.add_pair("Choque post-conquista", buf, st->recent_occupation_days > 0 ? TooltipTone::Warn : TooltipTone::Muted);
    c.add_signed_pair("Efecto guarnición", st->morale_factors.garrison_effect, "%");
    c.add_wrap("Mantenga tropas en la provincia y corrija escaseces o distancia ferroviaria para evitar rebeliones.", TooltipTone::Muted);
    c.add_concept_link("Revuelta", ConceptId::RevoltRisk);
    c.add_drill_link("Ver moral", TooltipDrillKind::ProvinceMorale, province_id, 0U);
    return c;
}

TooltipCard build_army_strength_card(const TooltipDataContext& ctx, std::uint32_t army_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Fuerza de combate", "Cálculo real del ejército");
    if (ctx.military == nullptr) return c;
    const auto* army = ctx.military->find_army(army_id);
    if (army == nullptr) return c;
    const auto& cfg = ctx.military->config();
    const auto atk = ctx.military->evaluate_army_strength(army_id, true, army->location_province);
    const auto def = ctx.military->evaluate_army_strength(army_id, false, army->location_province);
    const std::int32_t units = army->total_quantity();
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d", units);
    c.add_pair("Unidades totales", buf, TooltipTone::Text);
    std::snprintf(buf, sizeof(buf), "%d (base %d)", atk.effective_attack, atk.raw_attack);
    c.add_pair("Ataque efectivo", buf, TooltipTone::Bad);
    std::snprintf(buf, sizeof(buf), "%d (base %d)", def.effective_defense, def.raw_defense);
    c.add_pair("Defensa efectiva", buf, TooltipTone::Cyan);
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d%%", atk.stack_efficiency_pct);
    c.add_pair("Eficiencia de pila", buf, atk.stack_efficiency_pct < 100 ? TooltipTone::Warn : TooltipTone::Good);
    std::snprintf(buf, sizeof(buf), "%d%%", atk.morale_factor_pct);
    c.add_pair("Factor de moral", buf, atk.morale_factor_pct >= 80 ? TooltipTone::Good : TooltipTone::Warn);
    if (atk.combined_arms_pct != 0) {
        c.add_signed_pair("Armas combinadas", atk.combined_arms_pct, "%");
    }
    std::snprintf(buf, sizeof(buf), "%d%% / %d%%", atk.terrain_attack_pct, def.terrain_defense_pct);
    c.add_pair("Terreno (atq/def)", buf, TooltipTone::Muted);
    if (army->general_id != military::kInvalidGeneralId) {
        bool gen_ident = (ctx.player_nation == world::kNoNation || army->owner_nation == ctx.player_nation);
        if (!gen_ident) {
            bool ident_out = false;
            gen_ident = ctx.military->is_army_detected_by_nation(army->id, ctx.player_nation, &ident_out) && ident_out;
        }
        if (gen_ident) {
            const auto* gspec = military::find_general_spec(army->general_id);
            const auto* gstate = ctx.military->find_general_state(army->owner_nation, army->general_id);
            if (gspec != nullptr) {
                std::snprintf(buf, sizeof(buf), "%s (Nv.%d)", gspec->name, gstate != nullptr ? gstate->level : 1);
                c.add_pair("Comandante", buf, TooltipTone::Brass);
                if (atk.general_attack_pct != 0) c.add_signed_pair("Bono atq. general", atk.general_attack_pct, "%");
                if (def.general_defense_pct != 0) c.add_signed_pair("Bono def. general", def.general_defense_pct, "%");
                if (atk.general_speed_pct != 0) c.add_signed_pair("Bono vel. general", atk.general_speed_pct, "%");
            }
        }
    }
    std::snprintf(buf, sizeof(buf), "%d%% / %d%% / %d%%", army->morale, army->organization, army->supply_pct);
    c.add_pair("Moral/Org/Sum", buf, army->supply_pct >= 70 ? TooltipTone::Good : TooltipTone::Bad);
    std::snprintf(buf, sizeof(buf), "Plena <=%d / 0%% en %d", cfg.stack_full_efficiency_units, cfg.stack_zero_efficiency_units);
    c.add_pair("Regla de pila", buf, TooltipTone::Muted);

    c.add_concept_link("Ef. de pila", ConceptId::StackingPenalty);
    c.add_concept_link("Postura", ConceptId::CombatPosture);
    c.add_drill_link("Suministro", TooltipDrillKind::ArmySupply, army_id, 0U);
    return c;
}

TooltipCard build_army_supply_card(const TooltipDataContext& ctx, std::uint32_t army_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Suministro militar", "Estado logístico");
    if (ctx.military == nullptr) return c;
    const auto* army = ctx.military->find_army(army_id);
    if (army == nullptr) return c;
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d%%", army->supply_pct);
    c.add_pair("Suministro del ejército", buf, army->supply_pct >= 70 ? TooltipTone::Good : TooltipTone::Bad);
    std::snprintf(buf, sizeof(buf), "%s", army->isolated ? "AISLADO" : (army->in_supply_range ? "En alcance" : "Fuera alcance"));
    c.add_pair("Línea de suministro", buf, army->isolated ? TooltipTone::Bad : (army->in_supply_range ? TooltipTone::Good : TooltipTone::Warn));
    std::snprintf(buf, sizeof(buf), "%s", army->forced_march ? "ACTIVA (+desgaste)" : "Normal");
    c.add_pair("Marcha forzada", buf, army->forced_march ? TooltipTone::Warn : TooltipTone::Muted);
    if (ctx.economy != nullptr) {
        if (const auto* ne = ctx.economy->nation_economy(army->owner_nation)) {
            std::snprintf(buf, sizeof(buf), "%d%%", ne->ic.supply_efficiency_pct);
            c.add_pair("Efic. nac. suministros", buf, ne->ic.supply_efficiency_pct >= 90 ? TooltipTone::Good : TooltipTone::Warn);
            std::snprintf(buf, sizeof(buf), "%lld / -%lld",
                          static_cast<long long>(ne->ic.supplies_produced),
                          static_cast<long long>(ne->ic.supplies_consumed));
            c.add_pair("Prod. / cons. suminist.", buf, TooltipTone::Muted);
        }
    }
    c.add_concept_link("Suministros", ConceptId::Supplies);
    c.add_concept_link("Marcha forz.", ConceptId::ForcedMarch);
    return c;
}

TooltipCard build_diplo_opinion_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Opinión diplomática", nation_label_safe(ctx, to_nation));
    if (ctx.diplomacy == nullptr) return c;
    const auto& rel = ctx.diplomacy->relation(from_nation, to_nation);
    char buf[40];

    c.add_pair("Estado bilateral", ai::diplomatic_state_es(rel.state), TooltipTone::Brass);
    c.add_signed_pair("Opinión actual", rel.opinion, " (-100..+100)");
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(rel.shared_borders));
    c.add_pair("Fronteras compartidas", buf, TooltipTone::Muted);
    std::snprintf(buf, sizeof(buf), "%d/100", rel.border_friction);
    c.add_pair("Fricción fronteriza", buf, rel.border_friction >= 40 ? TooltipTone::Bad : (rel.border_friction >= 20 ? TooltipTone::Warn : TooltipTone::Good));
    std::snprintf(buf, sizeof(buf), "%u honr. / %u rotos", static_cast<unsigned>(rel.treaties_honored), static_cast<unsigned>(rel.treaties_broken));
    c.add_pair("Tratados", buf, rel.treaties_broken > 0U ? TooltipTone::Warn : TooltipTone::Good);
    std::snprintf(buf, sizeof(buf), "%u%s", static_cast<unsigned>(rel.wars_fought), rel.last_war_was_surprise ? " (sorpresa)" : "");
    c.add_pair("Guerras previas", buf, rel.wars_fought > 0U ? TooltipTone::Bad : TooltipTone::Muted);
    if (rel.trade_embargo) {
        c.add_pair("Sanción activa", "Embargo comercial", TooltipTone::Bad);
    }
    if (rel.grants_right_of_passage) {
        c.add_pair("Concesión propia", "Derecho de paso", TooltipTone::Cyan);
    }

    c.add_concept_link("Opinión", ConceptId::DiplomaticOpinion);
    c.add_drill_link("Confianza", TooltipDrillKind::DiploTrust, from_nation, to_nation);
    c.add_drill_link("Fricción", TooltipDrillKind::DiploFriction, from_nation, to_nation);
    return c;
}

TooltipCard build_diplo_trust_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Confianza bilateral", nation_label_safe(ctx, to_nation));
    if (ctx.diplomacy == nullptr) return c;
    const auto& rel = ctx.diplomacy->relation(from_nation, to_nation);
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d/100", rel.trust);
    c.add_pair("Confianza actual", buf, rel.trust >= 60 ? TooltipTone::Good : (rel.trust >= 35 ? TooltipTone::Warn : TooltipTone::Bad));
    std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(rel.treaties_honored));
    c.add_pair("Tratados honrados", buf, TooltipTone::Good);
    std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(rel.treaties_broken));
    c.add_pair("Tratados rotos", buf, rel.treaties_broken > 0U ? TooltipTone::Bad : TooltipTone::Muted);
    if (rel.last_war_was_surprise) {
        c.add_text("Última guerra declarada por sorpresa.", TooltipTone::Bad);
    }
    c.add_concept_link("Regla confianza", ConceptId::DiplomaticTrust);
    c.add_drill_link("Opinión", TooltipDrillKind::DiploOpinion, from_nation, to_nation);
    return c;
}

TooltipCard build_diplo_friction_card(
    const TooltipDataContext& ctx,
    std::uint8_t from_nation,
    std::uint8_t to_nation) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Fricción fronteriza", nation_label_safe(ctx, to_nation));
    if (ctx.diplomacy == nullptr) return c;
    const auto& rel = ctx.diplomacy->relation(from_nation, to_nation);
    char buf[40];

    std::snprintf(buf, sizeof(buf), "%d/100", rel.border_friction);
    c.add_pair("Nivel de fricción", buf, rel.border_friction >= 40 ? TooltipTone::Bad : (rel.border_friction >= 20 ? TooltipTone::Warn : TooltipTone::Good));
    std::snprintf(buf, sizeof(buf), "%u provincias", static_cast<unsigned>(rel.shared_borders));
    c.add_pair("Frontera compartida", buf, TooltipTone::Text);
    c.add_wrap("A mayor frontera compartida e historial bélico, mayor tensión acumulada y menor disposición a acuerdos.", TooltipTone::Muted);
    c.add_concept_link("Regla fricción", ConceptId::BorderFriction);
    c.add_drill_link("Opinión", TooltipDrillKind::DiploOpinion, from_nation, to_nation);
    return c;
}

TooltipCard build_power_index_card(const TooltipDataContext& ctx, std::uint8_t nation_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Índice de Poder (IP)", nation_label_safe(ctx, nation_id));
    if (ctx.victory == nullptr) return c;
    const auto* nv = ctx.victory->nation_state(nation_id);
    if (nv == nullptr) return c;
    const auto& p = nv->power;
    char buf[40];

    std::snprintf(buf, sizeof(buf), "#%d (%d PV)", nv->current_rank, nv->victory_points);
    c.add_pair("Puesto / Puntos", buf, TooltipTone::Brass);
    c.add_separator();
    c.add_signed_pair("Territorio", p.territory_score);
    c.add_signed_pair("Moral provincial", p.morale_score);
    c.add_signed_pair("Infraestructura/Edif.", p.building_score);
    c.add_signed_pair("Economía", p.economy_score);
    c.add_signed_pair("Fuerza militar", p.military_score);
    c.add_signed_pair("Estabilidad", p.stability_score);
    c.add_signed_pair("Diplomacia", p.diplomatic_score);
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d", p.total_power_index);
    c.add_pair("Total IP", buf, TooltipTone::Brass);
    if (nv->last_vp_gain != 0) {
        c.add_signed_pair("Última ganancia PV", nv->last_vp_gain);
    }

    c.add_concept_link("Índice IP", ConceptId::PowerIndex);
    c.add_concept_link("Puntos PV", ConceptId::VictoryPoints);
    return c;
}

TooltipCard build_market_efficiency_card(
    const TooltipDataContext& ctx,
    std::uint8_t nation_id,
    std::uint16_t partner_actor_id) noexcept {
    TooltipCard c;
    c.reset(TooltipCardKind::Breakdown, "Eficiencia comercial", "Desglose de ruta");
    if (ctx.market == nullptr) return c;
    const auto br = ctx.market->compute_trade_efficiency_detail(nation_id, partner_actor_id);
    char buf[40];

    c.add_pair("Ruta", economy::trade_route_kind_es(br.route_kind),
               br.route_viable ? TooltipTone::Cyan : TooltipTone::Bad);
    c.add_pair("Restricción", economy::trade_restriction_es(br.restriction),
               br.restriction == economy::TradeRestrictionKind::None ? TooltipTone::Good : TooltipTone::Bad);
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d%%", br.base_pct);
    c.add_pair("Base de ruta", buf, TooltipTone::Text);
    c.add_signed_pair("Diplomacia", br.diplomatic_mod, "%");
    c.add_signed_pair("Infraestructura", br.infrastructure_mod, "%");
    c.add_signed_pair("Factor marítimo", br.maritime_mod, "%");
    c.add_signed_pair("Bono imperial", br.colonial_bonus, "%");
    if (br.transit_penalty != 0) c.add_signed_pair("Tránsito intermedio", -std::abs(br.transit_penalty), "%");
    if (br.restriction_penalty != 0) c.add_signed_pair("Restricción/Embargo", -std::abs(br.restriction_penalty), "%");
    if (br.blockade_penalty != 0) c.add_signed_pair("Bloqueo marítimo", -std::abs(br.blockade_penalty), "%");
    c.add_separator();
    std::snprintf(buf, sizeof(buf), "%d%%", br.total_pct);
    c.add_pair("Eficiencia total", buf, br.total_pct >= 70 ? TooltipTone::Good : (br.total_pct >= 40 ? TooltipTone::Warn : TooltipTone::Bad));
    if (br.reason_es[0] != '\0') {
        c.add_wrap(br.reason_es, TooltipTone::Muted);
    }

    c.add_concept_link("Eficiencia", ConceptId::TradeEfficiency);
    c.add_concept_link("Bloqueo naval", ConceptId::NavalBlockade);
    c.add_concept_link("Embargo", ConceptId::TradeEmbargo);
    return c;
}

TooltipCard build_drill_card(const TooltipDataContext& ctx, const TooltipLink& link) noexcept {
    switch (link.kind) {
        case TooltipDrillKind::Concept:
            return build_concept_card(static_cast<ConceptId>(link.a));
        case TooltipDrillKind::Resource:
            return build_resource_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<economy::ResourceId>(link.b));
        case TooltipDrillKind::ResourceIncome:
            return build_resource_income_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<economy::ResourceId>(link.b));
        case TooltipDrillKind::ResourceConsumption:
            return build_resource_consumption_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<economy::ResourceId>(link.b));
        case TooltipDrillKind::IndustrialCapacity:
            return build_ic_card(ctx, static_cast<std::uint8_t>(link.a));
        case TooltipDrillKind::FiscalBudget:
            return build_fiscal_budget_card(ctx, static_cast<std::uint8_t>(link.a));
        case TooltipDrillKind::FiscalCrisis:
            return build_fiscal_crisis_card(ctx, static_cast<std::uint8_t>(link.a));
        case TooltipDrillKind::ProvinceMorale:
            return build_province_morale_card(ctx, static_cast<std::uint16_t>(link.a));
        case TooltipDrillKind::ProvinceRevolt:
            return build_province_revolt_card(ctx, static_cast<std::uint16_t>(link.a));
        case TooltipDrillKind::ArmyStrength:
            return build_army_strength_card(ctx, link.a);
        case TooltipDrillKind::ArmySupply:
            return build_army_supply_card(ctx, link.a);
        case TooltipDrillKind::DiploOpinion:
            return build_diplo_opinion_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<std::uint8_t>(link.b));
        case TooltipDrillKind::DiploTrust:
            return build_diplo_trust_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<std::uint8_t>(link.b));
        case TooltipDrillKind::DiploFriction:
            return build_diplo_friction_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<std::uint8_t>(link.b));
        case TooltipDrillKind::PowerIndex:
            return build_power_index_card(ctx, static_cast<std::uint8_t>(link.a));
        case TooltipDrillKind::MarketEfficiency:
            return build_market_efficiency_card(ctx, static_cast<std::uint8_t>(link.a), static_cast<std::uint16_t>(link.b));
        case TooltipDrillKind::None:
        default:
            return TooltipCard{};
    }
}

// ============================================================================
// TooltipManager
// ============================================================================

void TooltipManager::begin_frame(int base_ox, int base_oy) noexcept {
    base_ox_ = base_ox;
    base_oy_ = base_oy;
    has_hover_ = false;
    hover_card_ = TooltipCard{};
}

void TooltipManager::set_hover(int anchor_lx, int anchor_ly, const TooltipCard& card) noexcept {
    if (card.empty()) return;
    has_hover_ = true;
    hover_anchor_x_ = anchor_lx;
    hover_anchor_y_ = anchor_ly;
    hover_card_ = card;
}

void TooltipManager::set_hover_simple(
    int anchor_lx,
    int anchor_ly,
    const char* title,
    const char* line1,
    const char* line2,
    const char* line3,
    const char* line4,
    TooltipCardKind kind) noexcept {
    if (title == nullptr || title[0] == '\0') return;
    TooltipCard c;
    c.reset(kind, title);
    if (line1 != nullptr && line1[0] != '\0') c.add_text(line1, TooltipTone::Text);
    if (line2 != nullptr && line2[0] != '\0') c.add_text(line2, TooltipTone::Muted);
    if (line3 != nullptr && line3[0] != '\0') c.add_text(line3, TooltipTone::Good);
    if (line4 != nullptr && line4[0] != '\0') c.add_text(line4, TooltipTone::Brass);
    set_hover(anchor_lx, anchor_ly, c);
}

void TooltipManager::set_hover_concept(int anchor_lx, int anchor_ly, ConceptId id) noexcept {
    set_hover(anchor_lx, anchor_ly, build_concept_card(id));
}

bool TooltipManager::point_in_locked(int lx, int ly) const noexcept {
    for (std::size_t i = 0; i < locked_count_; ++i) {
        if (locked_[i].rect.contains(lx, ly)) return true;
    }
    return false;
}

void TooltipManager::update(float dt_seconds, int mouse_lx, int mouse_ly) noexcept {
    last_mouse_x_ = mouse_lx;
    last_mouse_y_ = mouse_ly;

    if (!has_hover_ || hover_card_.link_count == 0U || point_in_locked(mouse_lx, mouse_ly)) {
        dwell_seconds_ = 0.0f;
        dwell_title_[0] = '\0';
        return;
    }

    const int dx = mouse_lx - dwell_origin_x_;
    const int dy = mouse_ly - dwell_origin_y_;
    const bool moved = (dx * dx + dy * dy) > (kDwellMoveTolerancePx * kDwellMoveTolerancePx);
    const bool title_changed = (std::strcmp(dwell_title_, hover_card_.title) != 0);

    if (moved || title_changed) {
        dwell_origin_x_ = mouse_lx;
        dwell_origin_y_ = mouse_ly;
        dwell_seconds_ = 0.0f;
        copy_str(dwell_title_, sizeof(dwell_title_), hover_card_.title);
        return;
    }

    if (locked_count_ == 0U) {
        dwell_seconds_ = std::min(kDwellLockSeconds, dwell_seconds_ + std::max(0.0f, dt_seconds));
        if (dwell_seconds_ >= kDwellLockSeconds) {
            lock_current();
            dwell_seconds_ = 0.0f;
        }
    }
}

bool TooltipManager::lock_current() noexcept {
    if (!has_hover_ || hover_card_.empty()) return false;
    LockedEntry& e = locked_[0];
    e = LockedEntry{};
    e.card = hover_card_;
    e.anchor_x = hover_anchor_x_;
    e.anchor_y = hover_anchor_y_;
    int w = 0, h = 0;
    std::array<int, kMaxTooltipLines> lh = {};
    std::array<int, kMaxTooltipLinks> lw = {};
    measure_card(e.card, true, 1, w, h, lh, lw);
    place_rect(e.anchor_x, e.anchor_y, w, h, nullptr, e.rect);
    locked_count_ = 1U;
    dwell_seconds_ = 0.0f;
    return true;
}

bool TooltipManager::try_click(int mouse_lx, int mouse_ly) noexcept {
    if (locked_count_ == 0U) return false;

    // Comprobar de arriba (último nivel) hacia abajo.
    for (std::size_t idx = locked_count_; idx-- > 0U;) {
        LockedEntry& e = locked_[idx];
        if (!e.rect.contains(mouse_lx, mouse_ly)) continue;

        if (e.close_rect.contains(mouse_lx, mouse_ly)) {
            locked_count_ = idx;
            return true;
        }

        for (std::size_t li = 0; li < e.link_rect_count && li < e.card.link_count; ++li) {
            if (e.link_rects[li].contains(mouse_lx, mouse_ly)) {
                const TooltipLink& lk = e.card.links[li];
                const TooltipCard child = build_drill_card(ctx_, lk);
                if (!child.empty()) {
                    const std::size_t next_idx = std::min(idx + 1U, kMaxTooltipDepth - 1U);
                    // Evitar duplicar exactamente el mismo título ya abierto en el siguiente slot.
                    LockedEntry& ce = locked_[next_idx];
                    ce = LockedEntry{};
                    ce.card = child;
                    ce.anchor_x = e.link_rects[li].x + e.link_rects[li].w;
                    ce.anchor_y = e.rect.y;
                    int cw = 0, ch = 0;
                    std::array<int, kMaxTooltipLines> lh = {};
                    std::array<int, kMaxTooltipLinks> lw = {};
                    measure_card(ce.card, true, static_cast<int>(next_idx + 1U), cw, ch, lh, lw);
                    place_rect(ce.anchor_x, ce.anchor_y, cw, ch, &e.rect, ce.rect);
                    locked_count_ = next_idx + 1U;
                }
                return true;
            }
        }
        // Clic dentro del cuerpo de la tarjeta bloqueada: absorber sin cerrar.
        return true;
    }

    // Clic fuera de todas las tarjetas bloqueadas: cerrar pila y dejar pasar el clic al mapa/UI.
    locked_count_ = 0U;
    return false;
}

bool TooltipManager::pop_or_clear() noexcept {
    if (locked_count_ == 0U) return false;
    --locked_count_;
    return true;
}

void TooltipManager::clear_all() noexcept {
    locked_count_ = 0U;
    has_hover_ = false;
    dwell_seconds_ = 0.0f;
    dwell_title_[0] = '\0';
}

void TooltipManager::measure_card(
    const TooltipCard& card,
    bool is_locked,
    int depth_1based,
    int& out_w,
    int& out_h,
    std::array<int, kMaxTooltipLines>& out_line_h,
    std::array<int, kMaxTooltipLinks>& out_link_w) noexcept {
    const int min_w = 164;
    const int max_w = 296;

    int content_w = engine::platform::utf8_glyph_count(card.title) * 6;
    const char* tag = card_kind_tag_es(card.kind);
    int badge_w = 0;
    if (is_locked && depth_1based > 0) badge_w += 34; // "NV X"
    if (tag[0] != '\0') badge_w += engine::platform::utf8_glyph_count(tag) * 6 + 6;
    if (is_locked) badge_w += 14; // [x]
    content_w += badge_w + 10;

    if (card.subtitle[0] != '\0') {
        content_w = std::max(content_w, engine::platform::utf8_glyph_count(card.subtitle) * 6);
    }

    for (std::size_t i = 0; i < card.line_count; ++i) {
        const auto& ln = card.lines[i];
        if (ln.kind == TooltipLineKind::Pair) {
            const int lw = engine::platform::utf8_glyph_count(ln.label) * 6;
            const int vw = engine::platform::utf8_glyph_count(ln.value) * 6;
            content_w = std::max(content_w, lw + vw + 14);
        } else if (ln.kind == TooltipLineKind::Text || ln.kind == TooltipLineKind::Section) {
            content_w = std::max(content_w, engine::platform::utf8_glyph_count(ln.label) * 6);
        } else if (ln.kind == TooltipLineKind::Wrap) {
            const int lw = engine::platform::utf8_glyph_count(ln.label) * 6;
            content_w = std::max(content_w, std::min(max_w - 16, lw));
        }
    }

    int links_total_w = 0;
    for (std::size_t i = 0; i < card.link_count; ++i) {
        out_link_w[i] = engine::platform::utf8_glyph_count(card.links[i].label) * 6 + 14;
        links_total_w += out_link_w[i] + 4;
    }
    if (card.link_count > 0U) {
        content_w = std::max(content_w, std::min(max_w - 16, links_total_w));
    }

    out_w = std::clamp(content_w + 16, min_w, max_w);
    const int inner_w = out_w - 14;

    int h = 6 + 11; // cabecera
    if (card.subtitle[0] != '\0') h += 10;
    h += 4; // separador cabecera

    for (std::size_t i = 0; i < card.line_count; ++i) {
        const auto& ln = card.lines[i];
        int lh = 10;
        switch (ln.kind) {
            case TooltipLineKind::Separator:
                lh = 6;
                break;
            case TooltipLineKind::Section:
                lh = 11;
                break;
            case TooltipLineKind::Wrap:
                lh = count_wrapped_lines(ln.label, inner_w, 5) * 9 + 2;
                break;
            case TooltipLineKind::Pair:
            case TooltipLineKind::Text:
            default:
                lh = 10;
                break;
        }
        out_line_h[i] = lh;
        h += lh;
    }

    if (card.link_count > 0U) {
        int rx = 0;
        int rows = 1;
        for (std::size_t i = 0; i < card.link_count; ++i) {
            if (rx > 0 && rx + out_link_w[i] > inner_w) {
                ++rows;
                rx = 0;
            }
            rx += out_link_w[i] + 4;
        }
        h += 5 + rows * 13 + 2;
    } else if (!is_locked) {
        h += 4;
    }

    out_h = std::min(h + 4, hud::kLogicalH - 12);
}

void TooltipManager::place_rect(
    int anchor_x,
    int anchor_y,
    int w,
    int h,
    const LayoutRect* avoid_parent,
    LayoutRect& out_rect) const noexcept {
    const int min_x = base_ox_ + 4;
    const int min_y = base_oy_ + 4;
    const int max_x = base_ox_ + hud::kLogicalW - 4;
    const int max_y = base_oy_ + hud::kLogicalH - 4;

    int x = anchor_x + 12;
    int y = anchor_y + 12;
    if (avoid_parent != nullptr) {
        // Anidar a la derecha del padre; si no cabe, a la izquierda.
        x = avoid_parent->x + avoid_parent->w + 6;
        y = avoid_parent->y;
        if (x + w > max_x) {
            x = avoid_parent->x - w - 6;
        }
        if (x < min_x) {
            x = std::clamp(avoid_parent->x + 16, min_x, std::max(min_x, max_x - w));
            y = std::clamp(avoid_parent->y + 20, min_y, std::max(min_y, max_y - h));
        }
    } else {
        if (x + w > max_x) x = anchor_x - w - 10;
        if (y + h > max_y) y = anchor_y - h - 10;
    }

    x = std::clamp(x, min_x, std::max(min_x, max_x - w));
    y = std::clamp(y, min_y, std::max(min_y, max_y - h));
    out_rect = LayoutRect{x, y, w, h};
}

void TooltipManager::draw_card(
    SDL_Renderer* r,
    const TooltipCard& card,
    const LayoutRect& rc,
    bool is_locked,
    int depth_1based,
    float lock_progress,
    int mouse_lx,
    int mouse_ly,
    LayoutRect* out_close_rect,
    std::array<LayoutRect, kMaxTooltipLinks>* out_link_rects,
    std::size_t* out_link_count) const noexcept {
    if (out_link_count != nullptr) *out_link_count = 0U;
    std::array<int, kMaxTooltipLines> line_h = {};
    std::array<int, kMaxTooltipLinks> link_w = {};
    int dummy_w = 0, dummy_h = 0;
    measure_card(card, is_locked, depth_1based, dummy_w, dummy_h, line_h, link_w);

    const hud::Color accent = card_accent_color(card.kind);
    const hud::Color bg = is_locked ? hud::Color{14, 21, 27, 254} : hud::Color{11, 17, 22, 252};
    const hud::Color bd = is_locked ? hud::kBrass : accent;

    // Sombra sutil para separar niveles apilados (CK3).
    hud::fill_rc(r, rc.x + 3, rc.y + 3, rc.w, rc.h, hud::Color{4, 7, 10, 170});
    hud::fill_rc(r, rc.x, rc.y, rc.w, rc.h, bg);
    hud::draw_rc(r, rc.x, rc.y, rc.w, rc.h, bd);
    // Franja superior de color según tipo de tarjeta.
    hud::fill_rc(r, rc.x + 1, rc.y + 1, rc.w - 2, 2, accent);

    int rx_right = rc.x + rc.w - 5;
    if (is_locked) {
        const LayoutRect close_rc{rx_right - 11, rc.y + 4, 11, 10};
        const bool ch = close_rc.contains(mouse_lx, mouse_ly);
        hud::fill_rc(r, close_rc.x, close_rc.y, close_rc.w, close_rc.h, ch ? hud::kBgBtnWarn : hud::kBgBtn);
        hud::draw_rc(r, close_rc.x, close_rc.y, close_rc.w, close_rc.h, ch ? hud::kBad : hud::kBorderLight);
        hud::draw_text(r, close_rc.x + 3, close_rc.y + 2, "X", ch ? hud::kCream : hud::kMuted, 8);
        if (out_close_rect != nullptr) *out_close_rect = close_rc;
        rx_right -= 14;
    }

    if (is_locked && depth_1based > 0) {
        char db[10];
        std::snprintf(db, sizeof(db), "NV%d", depth_1based);
        const int dw = 22;
        hud::fill_rc(r, rx_right - dw, rc.y + 5, dw, 9, hud::kBgSub);
        hud::draw_rc(r, rx_right - dw, rc.y + 5, dw, 9, hud::kBrassDim);
        hud::draw_text(r, rx_right - dw + 3, rc.y + 6, db, hud::kBrass, dw - 4);
        rx_right -= dw + 3;
    } else {
        const char* tag = card_kind_tag_es(card.kind);
        if (tag[0] != '\0') {
            const int tw = engine::platform::utf8_glyph_count(tag) * 6 + 4;
            hud::fill_rc(r, rx_right - tw, rc.y + 5, tw, 9, hud::kBgSub);
            hud::draw_text(r, rx_right - tw + 2, rc.y + 6, tag, accent, tw - 2);
            rx_right -= tw + 4;
        }
    }

    int cy = rc.y + 6;
    const int title_max_w = std::max(40, rx_right - (rc.x + 7));
    hud::draw_text(r, rc.x + 7, cy, card.title, hud::kBrass, title_max_w);
    cy += 11;
    if (card.subtitle[0] != '\0') {
        hud::draw_text(r, rc.x + 7, cy, card.subtitle, hud::kMuted, rc.w - 14);
        cy += 10;
    }
    hud::fill_rc(r, rc.x + 6, cy, rc.w - 12, 1, hud::kBorder);
    cy += 4;

    const int inner_w = rc.w - 14;
    for (std::size_t i = 0; i < card.line_count; ++i) {
        const auto& ln = card.lines[i];
        if (cy + line_h[i] > rc.y + rc.h - (card.link_count > 0U ? 18 : 4)) break;
        switch (ln.kind) {
            case TooltipLineKind::Separator:
                hud::fill_rc(r, rc.x + 8, cy + 2, rc.w - 16, 1, hud::kBorder);
                break;
            case TooltipLineKind::Section:
                hud::draw_text(r, rc.x + 7, cy + 1, ln.label, tone_to_color(ln.label_tone), inner_w);
                break;
            case TooltipLineKind::Wrap:
                hud::draw_wrapped(r, rc.x + 7, cy, inner_w, 9, ln.label, tone_to_color(ln.label_tone), 5);
                break;
            case TooltipLineKind::Pair: {
                const int vw = engine::platform::utf8_glyph_count(ln.value) * 6;
                const int lbl_w = std::max(24, inner_w - vw - 6);
                hud::draw_text(r, rc.x + 7, cy, ln.label, tone_to_color(ln.label_tone), lbl_w);
                hud::draw_text(r, rc.x + rc.w - 7 - vw, cy, ln.value, tone_to_color(ln.value_tone), vw + 2);
                break;
            }
            case TooltipLineKind::Text:
            default:
                hud::draw_text(r, rc.x + 7, cy, ln.label, tone_to_color(ln.label_tone), inner_w);
                break;
        }
        cy += line_h[i];
    }

    if (card.link_count > 0U) {
        hud::fill_rc(r, rc.x + 6, cy + 1, rc.w - 12, 1, hud::kBorder);
        cy += 4;
        int lx = rc.x + 7;
        for (std::size_t i = 0; i < card.link_count; ++i) {
            const int bw = link_w[i];
            if (lx > rc.x + 7 && lx + bw > rc.x + rc.w - 7) {
                lx = rc.x + 7;
                cy += 13;
            }
            const LayoutRect brc{lx, cy, bw, 11};
            const bool hov = is_locked && brc.contains(mouse_lx, mouse_ly);
            hud::fill_rc(r, brc.x, brc.y, brc.w, brc.h, hov ? hud::Color{38, 62, 72, 255} : hud::Color{20, 34, 42, 255});
            hud::draw_rc(r, brc.x, brc.y, brc.w, brc.h, hov ? hud::kCyan : hud::kBorderLight);
            char chip[32];
            std::snprintf(chip, sizeof(chip), "%s>", card.links[i].label);
            hud::draw_text(r, brc.x + 4, brc.y + 2, chip, hov ? hud::kCream : hud::kCyan, bw - 6);
            if (out_link_rects != nullptr && out_link_count != nullptr) {
                (*out_link_rects)[(*out_link_count)++] = brc;
            }
            lx += bw + 4;
        }
        if (!is_locked && lock_progress > 0.0f) {
            // Barra dorada de fijación automática CK3 (también F2/TAB).
            const int pw = static_cast<int>(static_cast<float>(rc.w - 4) * std::clamp(lock_progress, 0.0f, 1.0f));
            hud::fill_rc(r, rc.x + 2, rc.y + rc.h - 3, rc.w - 4, 2, hud::Color{26, 36, 42, 255});
            if (pw > 0) hud::fill_rc(r, rc.x + 2, rc.y + rc.h - 3, pw, 2, hud::kBrass);
        }
    }
}

void TooltipManager::render(SDL_Renderer* r) noexcept {
    if (r == nullptr) return;

    // 1. Dibujar primero la pila bloqueada de tooltips anidados (NV 1..NV 4).
    for (std::size_t i = 0; i < locked_count_; ++i) {
        LockedEntry& e = locked_[i];
        int w = 0, h = 0;
        std::array<int, kMaxTooltipLines> lh = {};
        std::array<int, kMaxTooltipLinks> lw = {};
        measure_card(e.card, true, static_cast<int>(i + 1U), w, h, lh, lw);
        const LayoutRect* parent_rc = (i > 0U) ? &locked_[i - 1U].rect : nullptr;
        place_rect(e.anchor_x, e.anchor_y, w, h, parent_rc, e.rect);

        if (parent_rc != nullptr) {
            // Conector visual sutil entre nivel padre e hijo.
            hud::set_col(r, hud::kBrassDim);
            const int py = std::clamp(parent_rc->y + 18, parent_rc->y + 8, parent_rc->y + parent_rc->h - 8);
            const int cy = std::clamp(e.rect.y + 18, e.rect.y + 8, e.rect.y + e.rect.h - 8);
            const int px = (e.rect.x >= parent_rc->x) ? (parent_rc->x + parent_rc->w) : parent_rc->x;
            const int cx = (e.rect.x >= parent_rc->x) ? e.rect.x : (e.rect.x + e.rect.w);
            SDL_RenderDrawLine(r, px, py, cx, cy);
        }

        draw_card(r, e.card, e.rect, true, static_cast<int>(i + 1U), 0.0f,
                  last_mouse_x_, last_mouse_y_,
                  &e.close_rect, &e.link_rects, &e.link_rect_count);
    }

    // 2. Dibujar tooltip vivo de hover (Nivel 0) si el ratón no está dentro de un tooltip bloqueado.
    if (has_hover_ && !hover_card_.empty() && !point_in_locked(last_mouse_x_, last_mouse_y_)) {
        int w = 0, h = 0;
        std::array<int, kMaxTooltipLines> lh = {};
        std::array<int, kMaxTooltipLinks> lw = {};
        measure_card(hover_card_, false, 0, w, h, lh, lw);
        LayoutRect hrc;
        place_rect(hover_anchor_x_, hover_anchor_y_, w, h, nullptr, hrc);
        const float prog = (hover_card_.link_count > 0U && locked_count_ == 0U)
                               ? (dwell_seconds_ / kDwellLockSeconds)
                               : 0.0f;
        draw_card(r, hover_card_, hrc, false, 0, prog,
                  last_mouse_x_, last_mouse_y_,
                  nullptr, nullptr, nullptr);
    }
}

} // namespace engine::runtime
