#ifndef ENGINE_ECONOMY_WORLD_MARKET_TYPES_HPP
#define ENGINE_ECONOMY_WORLD_MARKET_TYPES_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/economy/economy_types.hpp"
#include "engine/simulation/simulation_event.hpp"
#include "engine/simulation/world_clock.hpp"

namespace engine::economy {

/// Identificador único del subsistema de Comercio Internacional Bilateral en SimulationScheduler.
constexpr std::uint16_t kMarketSubsystemId = 500U;

/// Tipo de evento discreto para el ciclo diario de liquidación de acuerdos y vencimiento de ofertas.
constexpr simulation::EventType kMarketCycleEventType =
    static_cast<simulation::EventType>(static_cast<std::uint16_t>(simulation::EventType::CustomStart) + 40U);

/// Número de recursos físicos comerciables (todos excepto Dinero).
constexpr std::size_t kTradableResourceCount = (kResourceCount > 1U) ? (kResourceCount - 1U) : 0U;

/// Capacidades fijas de baja huella para operación offline determinista.
constexpr std::size_t kMaxMarketOnMapNations = 64U;
constexpr std::size_t kMaxOutmapNations = 64U;
constexpr std::size_t kMarketTradeHistoryCapacity = 128U;
constexpr std::size_t kMarketDecisionLogCapacity = 192U;
constexpr std::size_t kMarketAlertCapacity = 48U;
constexpr std::size_t kMaxTradeAgreements = 1024U;
constexpr std::size_t kMaxSpotExchanges = 256U;
constexpr std::size_t kMaxCachedMarketActors = 128U; // 64 on-map + 64 outmap

/// Rango de identificadores de actores comerciales.
constexpr std::uint16_t kOutmapActorBaseId = 100U;
constexpr std::uint16_t kInvalidTraderActorId = 0xFFFFU;

inline bool is_tradable_resource(ResourceId r) noexcept {
    const auto idx = static_cast<std::size_t>(r);
    return idx < kResourceCount && r != ResourceId::Money;
}

inline bool is_any_resource(ResourceId r) noexcept {
    return static_cast<std::size_t>(r) < kResourceCount;
}

inline bool is_outmap_actor(std::uint16_t actor_id) noexcept {
    return actor_id >= kOutmapActorBaseId &&
           actor_id < static_cast<std::uint16_t>(kOutmapActorBaseId + kMaxOutmapNations);
}

/// Paquete multi-recurso de intercambio bilateral (incluye los 8 recursos: Dinero es uno más, nunca único).
struct ResourceBundle {
    std::array<std::int64_t, kResourceCount> amounts = {};

    std::int64_t get(ResourceId r) const noexcept {
        const auto idx = static_cast<std::size_t>(r);
        return (idx < kResourceCount) ? amounts[idx] : 0;
    }

    void set(ResourceId r, std::int64_t v) noexcept {
        const auto idx = static_cast<std::size_t>(r);
        if (idx < kResourceCount) {
            amounts[idx] = (v > 0) ? v : 0;
        }
    }

    void add(ResourceId r, std::int64_t v) noexcept {
        const auto idx = static_cast<std::size_t>(r);
        if (idx < kResourceCount && v > 0) {
            amounts[idx] += v;
        }
    }

    bool is_empty() const noexcept {
        for (std::int64_t v : amounts) {
            if (v > 0) return false;
        }
        return true;
    }

    bool is_valid() const noexcept {
        for (std::int64_t v : amounts) {
            if (v < 0) return false;
        }
        return true;
    }

    bool has_any_physical() const noexcept {
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (amounts[r] > 0) return true;
        }
        return false;
    }

    std::int64_t total_physical() const noexcept {
        std::int64_t s = 0;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (amounts[r] > 0) s += amounts[r];
        }
        return s;
    }

    std::int64_t money() const noexcept {
        return amounts[static_cast<std::size_t>(ResourceId::Money)];
    }

    bool equals(const ResourceBundle& other) const noexcept {
        return amounts == other.amounts;
    }

    ResourceBundle scaled_by_pct(std::int32_t pct, bool scale_money = false) const noexcept {
        ResourceBundle out{};
        const std::int64_t clamped = (pct < 0) ? 0 : ((pct > 100) ? 100 : pct);
        for (std::size_t r = 0; r < kResourceCount; ++r) {
            if (amounts[r] <= 0) continue;
            if (r == static_cast<std::size_t>(ResourceId::Money) && !scale_money) {
                out.amounts[r] = amounts[r];
            } else {
                const std::int64_t val = (amounts[r] * clamped + 50LL) / 100LL;
                out.amounts[r] = (clamped > 0 && val == 0) ? 1 : val;
            }
        }
        return out;
    }
};

/// Motivo de rechazo o bloqueo en negociaciones bilaterales.
enum class TradeRejectReason : std::uint8_t {
    None = 0,
    InvalidTrader = 1,
    InvalidTerms = 2,
    TooManyAgreements = 3,
    InsufficientFunds = 4,
    InsufficientStock = 5,
    CriticalReserveProtected = 6,
    WarBlockade = 7,
    EmbargoBlocked = 8,
    TradeRestricted = 9,
    MaritimeBlockade = 10,
    RouteUnavailable = 11,
    LowEfficiency = 12,
    NotRecipient = 13,
    OfferNotFound = 14,
    OfferExpired = 15,
    PartnerDeclined = 16,
    InsufficientDailySurplus = 17
};

inline const char* trade_reject_reason_es(TradeRejectReason r) noexcept {
    switch (r) {
        case TradeRejectReason::None:                     return "OK";
        case TradeRejectReason::InvalidTrader:            return "SOCIO INVÁLIDO";
        case TradeRejectReason::InvalidTerms:             return "TÉRMINOS INVÁLIDOS";
        case TradeRejectReason::TooManyAgreements:        return "LÍMITE DE ACUERDOS";
        case TradeRejectReason::InsufficientFunds:        return "DINERO INSUFICIENTE";
        case TradeRejectReason::InsufficientStock:        return "EXISTENCIAS INSUFICIENTES";
        case TradeRejectReason::CriticalReserveProtected: return "RESERVA CRÍTICA PROTEGIDA";
        case TradeRejectReason::WarBlockade:              return "SUSPENDIDO POR GUERRA";
        case TradeRejectReason::EmbargoBlocked:           return "EMBARGO BILATERAL";
        case TradeRejectReason::TradeRestricted:          return "RESTRICCIÓN COMERCIAL";
        case TradeRejectReason::MaritimeBlockade:         return "BLOQUEO MARÍTIMO";
        case TradeRejectReason::RouteUnavailable:         return "RUTA NO VIABLE";
        case TradeRejectReason::LowEfficiency:            return "EFICIENCIA DEMASIADO BAJA";
        case TradeRejectReason::NotRecipient:             return "SOLO EL DESTINATARIO ACEPTA";
        case TradeRejectReason::OfferNotFound:            return "OFERTA NO ENCONTRADA";
        case TradeRejectReason::OfferExpired:             return "OFERTA EXPIRADA";
        case TradeRejectReason::PartnerDeclined:          return "OFERTA RECHAZADA";
        case TradeRejectReason::InsufficientDailySurplus: return "EXCEDENTE DIARIO INSUFICIENTE";
        default:                                          return "OPERACIÓN RECHAZADA";
    }
}

/// Distinción explícita entre tipos de restricción comercial.
enum class TradeRestrictionKind : std::uint8_t {
    None = 0,
    BilateralEmbargo = 1,
    TradeRestriction = 2,
    MaritimeBlockade = 3,
    WarSuspension = 4,
    LogisticsInterruption = 5
};

inline const char* trade_restriction_es(TradeRestrictionKind k) noexcept {
    switch (k) {
        case TradeRestrictionKind::BilateralEmbargo:      return "Embargo bilateral";
        case TradeRestrictionKind::TradeRestriction:      return "Restricción comercial";
        case TradeRestrictionKind::MaritimeBlockade:      return "Bloqueo marítimo";
        case TradeRestrictionKind::WarSuspension:         return "Suspensión por guerra";
        case TradeRestrictionKind::LogisticsInterruption: return "Interrupción logística";
        case TradeRestrictionKind::None:
        default:                                          return "Libre";
    }
}

/// Tipo de ruta comercial internacional (abstracta, distinta del suministro militar provincial).
enum class TradeRouteKind : std::uint8_t {
    Blocked = 0,
    LandDirect = 1,
    Maritime = 2,
    LandTransit = 3,
    Colonial = 4
};

inline const char* trade_route_kind_es(TradeRouteKind k) noexcept {
    switch (k) {
        case TradeRouteKind::LandDirect:  return "Terrestre directa";
        case TradeRouteKind::Maritime:    return "Marítima";
        case TradeRouteKind::LandTransit: return "Tránsito intermedio";
        case TradeRouteKind::Colonial:    return "Ruta imperial";
        case TradeRouteKind::Blocked:
        default:                          return "Bloqueada";
    }
}

/// Desglose transparente de eficiencia comercial entre dos naciones.
struct TradeEfficiencyBreakdown {
    std::int32_t total_pct = 0;
    TradeRouteKind route_kind = TradeRouteKind::Blocked;
    TradeRestrictionKind restriction = TradeRestrictionKind::None;
    std::int32_t base_pct = 0;
    std::int32_t diplomatic_mod = 0;
    std::int32_t infrastructure_mod = 0;
    std::int32_t maritime_mod = 0;
    std::int32_t transit_penalty = 0;
    std::int32_t restriction_penalty = 0;
    std::int32_t blockade_penalty = 0;
    std::int32_t colonial_bonus = 0;
    bool route_viable = false;
    char reason_es[96] = {};
};

/// Estado del ciclo de vida de un acuerdo comercial permanente.
enum class ContractState : std::uint8_t {
    Proposed = 0,
    Active = 1,
    SuspendedWar = 2,
    SuspendedEmbargo = 3,
    SuspendedBlockade = 4,
    SuspendedLogistics = 5,
    SuspendedShortage = 6,
    Rejected = 7,
    Cancelled = 8,
    Expired = 9,
    Modified = 10
};

inline const char* contract_state_es(ContractState st) noexcept {
    switch (st) {
        case ContractState::Proposed:           return "Propuesto";
        case ContractState::Active:             return "Activo";
        case ContractState::SuspendedWar:       return "Susp. guerra";
        case ContractState::SuspendedEmbargo:   return "Susp. embargo";
        case ContractState::SuspendedBlockade:  return "Susp. bloqueo";
        case ContractState::SuspendedLogistics: return "Susp. logística";
        case ContractState::SuspendedShortage:  return "Susp. sin exced.";
        case ContractState::Rejected:           return "Rechazado";
        case ContractState::Cancelled:          return "Cancelado";
        case ContractState::Expired:            return "Expirado";
        case ContractState::Modified:           return "Modificado";
        default:                                return "Inactivo";
    }
}

enum class AgreementEndReason : std::uint8_t {
    None = 0,
    ManualCancel = 1,
    WarDeclared = 2,
    EmbargoImposed = 3,
    LowEfficiency = 4,
    MissedPayments = 5,
    AutoUnneeded = 6,
    BudgetTrim = 7,
    Expired = 8,
    Blockade = 9,
    ReplacedByModification = 10,
    Rejected = 11,
    LogisticsInterrupted = 12
};

inline const char* agreement_end_reason_es(AgreementEndReason r) noexcept {
    switch (r) {
        case AgreementEndReason::ManualCancel:           return "Cancelado";
        case AgreementEndReason::WarDeclared:            return "Guerra";
        case AgreementEndReason::EmbargoImposed:         return "Embargo";
        case AgreementEndReason::LowEfficiency:          return "Baja eficiencia";
        case AgreementEndReason::MissedPayments:         return "Impago / Sin stock";
        case AgreementEndReason::AutoUnneeded:           return "Ya no necesario";
        case AgreementEndReason::BudgetTrim:             return "Ajuste fiscal";
        case AgreementEndReason::Expired:                return "Expirado";
        case AgreementEndReason::Blockade:               return "Bloqueo marítimo";
        case AgreementEndReason::ReplacedByModification: return "Renegociado";
        case AgreementEndReason::Rejected:               return "Rechazado";
        case AgreementEndReason::LogisticsInterrupted:   return "Interrupción logística";
        case AgreementEndReason::None:
        default:                                         return "Activo";
    }
}

/// Acuerdo comercial bilateral permanente multi-recurso (estilo Darkest Hour).
/// Ejemplo: A entrega 10 Hierro diarios; B entrega 5 Carbón y 100 Dinero diarios.
struct TradeAgreement {
    std::uint64_t agreement_id = 0;
    std::uint64_t supersedes_agreement_id = 0; // != 0 si modifica un contrato previo al aceptarse
    std::uint16_t actor_a = kInvalidTraderActorId; // Proponente / Parte A
    std::uint16_t actor_b = kInvalidTraderActorId; // Destinatario / Parte B

    /// Paquetes por cada ejecución (cada `frequency_days` días).
    ResourceBundle a_gives = {};
    ResourceBundle b_gives = {};

    std::int32_t frequency_days = 1; // 1 = diario, 7 = semanal, etc.
    std::int32_t duration_days = 0;  // 0 = indefinido
    std::int32_t priority = 3;       // 1..5 (mayor prioridad se liquida primero)

    std::int32_t efficiency_pct = 100;
    TradeRouteKind route_kind = TradeRouteKind::LandDirect;
    ContractState state = ContractState::Proposed;
    AgreementEndReason end_reason = AgreementEndReason::None;

    std::uint32_t days_active = 0;
    std::uint32_t cycles_settled = 0;
    std::uint32_t cycles_missed = 0;
    std::uint32_t consecutive_missed = 0;

    bool active = false; // true cuando state == ContractState::Active (compatibilidad de consultas)
    bool auto_created = false;
    bool is_allied_aid = false;
    bool is_unilateral_tribute = false;

    simulation::WorldTime created_time = 0;
    simulation::WorldTime expires_at = 0;          // 0 = sin caducidad
    simulation::WorldTime next_settlement_time = 0;
    simulation::WorldTime last_settled_time = 0;
    simulation::WorldTime offer_expires_at = 0;    // Caducidad si está en Proposed

    ResourceBundle last_a_delivered = {};
    ResourceBundle last_b_delivered = {};
    ResourceBundle total_a_delivered = {};
    ResourceBundle total_b_delivered = {};
    char last_note_es[96] = {};

    bool is_open_contract() const noexcept {
        return state == ContractState::Active ||
               state == ContractState::SuspendedWar ||
               state == ContractState::SuspendedEmbargo ||
               state == ContractState::SuspendedBlockade ||
               state == ContractState::SuspendedLogistics ||
               state == ContractState::SuspendedShortage;
    }

    bool is_pending_proposal() const noexcept {
        return state == ContractState::Proposed;
    }

    /// Primer recurso físico enviado (compatibilidad UI/resúmenes cortos).
    ResourceId primary_resource() const noexcept {
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            if (a_gives.amounts[r] > 0 || b_gives.amounts[r] > 0) {
                return static_cast<ResourceId>(r);
            }
        }
        return ResourceId::Money;
    }
};

/// Transacción puntual bilateral atómica (intercambio único de reservas entre dos naciones).
enum class SpotExchangeState : std::uint8_t {
    Proposed = 0,
    Executed = 1,
    Rejected = 2,
    Cancelled = 3,
    Expired = 4
};

inline const char* spot_state_es(SpotExchangeState st) noexcept {
    switch (st) {
        case SpotExchangeState::Proposed:  return "Propuesto";
        case SpotExchangeState::Executed:  return "Ejecutado";
        case SpotExchangeState::Rejected:  return "Rechazado";
        case SpotExchangeState::Cancelled: return "Cancelado";
        case SpotExchangeState::Expired:   return "Expirado";
        default:                           return "Otro";
    }
}

struct SpotExchangeOffer {
    std::uint64_t offer_id = 0;
    std::uint16_t actor_a = kInvalidTraderActorId; // Proponente
    std::uint16_t actor_b = kInvalidTraderActorId; // Destinatario (debe confirmar)
    ResourceBundle a_gives = {};
    ResourceBundle b_gives = {};
    std::int32_t efficiency_pct = 100;
    SpotExchangeState state = SpotExchangeState::Proposed;
    TradeRejectReason last_reason = TradeRejectReason::None;
    simulation::WorldTime created_time = 0;
    simulation::WorldTime expires_at = 0;
    simulation::WorldTime resolved_time = 0;
    char note_es[96] = {};

    bool is_pending() const noexcept { return state == SpotExchangeState::Proposed; }
};

/// Registro histórico de una entrega ejecutada (acuerdo permanente o intercambio puntual).
struct TradeDeliveryRecord {
    std::uint64_t delivery_id = 0;
    std::uint64_t ref_id = 0; // agreement_id o offer_id
    std::uint16_t actor_a = kInvalidTraderActorId;
    std::uint16_t actor_b = kInvalidTraderActorId;
    ResourceBundle a_delivered = {};
    ResourceBundle b_delivered = {};
    std::int32_t efficiency_pct = 100;
    TradeRouteKind route_kind = TradeRouteKind::LandDirect;
    bool is_spot_exchange = false;
    bool succeeded = true;
    TradeRejectReason fail_reason = TradeRejectReason::None;
    simulation::WorldTime world_time = 0;
};

/// Evaluación determinista de una oferta comercial desde la perspectiva de un país.
struct TradeEvaluation {
    bool acceptable = false;
    std::int32_t score = 0; // -100..+100
    TradeRejectReason blocker = TradeRejectReason::None;
    std::int32_t efficiency_pct = 0;
    std::int64_t received_value = 0;
    std::int64_t given_value = 0;
    char reason_es[96] = {};
};

/// Estatus político y vínculo imperial de una entidad fuera de mapa (1908).
enum class OutmapPoliticalStatus : std::uint8_t {
    Sovereign = 0,
    Colony = 1,
    Dominion = 2,
    Protectorate = 3
};

inline const char* outmap_status_es(OutmapPoliticalStatus s) noexcept {
    switch (s) {
        case OutmapPoliticalStatus::Colony:       return "Colonia";
        case OutmapPoliticalStatus::Dominion:     return "Dominio";
        case OutmapPoliticalStatus::Protectorate: return "Protectorado";
        case OutmapPoliticalStatus::Sovereign:
        default:                                  return "Soberano";
    }
}

inline const char* outmap_status_short_es(OutmapPoliticalStatus s) noexcept {
    switch (s) {
        case OutmapPoliticalStatus::Colony:       return "COL";
        case OutmapPoliticalStatus::Dominion:     return "DOM";
        case OutmapPoliticalStatus::Protectorate: return "PROT";
        case OutmapPoliticalStatus::Sovereign:
        default:                                  return "SOB";
    }
}

/// Intención estratégica por recurso en el modelo Darkest Hour.
enum class ResourceTradeIntent : std::uint8_t {
    Neutral = 0,
    Import = 1,
    Export = 2,
    Stockpile = 3,
    PrioritizeStrategic = 4
};

inline const char* resource_trade_intent_es(ResourceTradeIntent in) noexcept {
    switch (in) {
        case ResourceTradeIntent::Import:              return "Importar";
        case ResourceTradeIntent::Export:              return "Exportar";
        case ResourceTradeIntent::Stockpile:           return "Acumular";
        case ResourceTradeIntent::PrioritizeStrategic: return "Priorizar reserva";
        case ResourceTradeIntent::Neutral:
        default:                                     return "Neutral";
    }
}

inline const char* resource_trade_intent_short_es(ResourceTradeIntent in) noexcept {
    switch (in) {
        case ResourceTradeIntent::Import:              return "IMP";
        case ResourceTradeIntent::Export:              return "EXP";
        case ResourceTradeIntent::Stockpile:           return "ACO";
        case ResourceTradeIntent::PrioritizeStrategic: return "EST";
        case ResourceTradeIntent::Neutral:
        default:                                     return "NEU";
    }
}

/// Regla comercial por recurso estilo Darkest Hour.
struct ResourceTradeRule {
    bool allow_import = true;
    bool allow_export = true;
    bool stockpile = false;
    bool auto_policy = true;
    ResourceTradeIntent intent = ResourceTradeIntent::Neutral;
    std::int64_t stockpile_cap = 1500;
};

/// Política comercial nacional y de automatización bilateral (Darkest Hour).
struct DarkestHourTradePolicy {
    bool auto_initiate = false;
    bool auto_respond = false;
    bool auto_cancel_inefficient = true;
    bool help_allies = true;

    std::int32_t critical_stock_days = 5;
    std::int32_t desired_stock_days = 15;
    std::int32_t max_cash_spend_pct = 20;
    std::int32_t wartime_stockpile_mult_pct = 125;
    std::int32_t min_efficiency_pct = 45;
    std::int32_t cancel_efficiency_pct = 35;

    std::array<ResourceTradeRule, kTradableResourceCount> rules = {};

    std::uint64_t agreements_created = 0;
    std::uint64_t agreements_cancelled = 0;
    std::uint64_t daily_settlements = 0;
    std::int64_t net_cash_flow = 0;
    char last_action_es[96] = {};

    void enforce_rule_invariants(std::size_t ridx) noexcept {
        if (ridx >= kTradableResourceCount) return;
        ResourceTradeRule& rl = rules[ridx];
        if (rl.stockpile) {
            rl.allow_import = true;
            rl.allow_export = false;
            if (rl.intent != ResourceTradeIntent::PrioritizeStrategic) {
                rl.intent = ResourceTradeIntent::Stockpile;
            }
        } else if (!rl.allow_import) {
            rl.stockpile = false;
            if (rl.intent == ResourceTradeIntent::Stockpile ||
                rl.intent == ResourceTradeIntent::PrioritizeStrategic ||
                rl.intent == ResourceTradeIntent::Import) {
                rl.intent = rl.allow_export ? ResourceTradeIntent::Export : ResourceTradeIntent::Neutral;
            }
        }
        if (rl.stockpile_cap < 100) rl.stockpile_cap = 100;
    }

    static DarkestHourTradePolicy make_default(bool enabled_auto) noexcept {
        DarkestHourTradePolicy p;
        p.auto_initiate = enabled_auto;
        p.auto_respond = enabled_auto;
        p.auto_cancel_inefficient = true;
        p.help_allies = true;
        for (std::size_t r = 0; r < kTradableResourceCount; ++r) {
            p.rules[r] = ResourceTradeRule{};
        }
        return p;
    }
};

/// Pesos heurísticos configurables para selección de socios comerciales (coste bajo y determinista).
struct TradePartnerWeights {
    std::int32_t availability_weight = 24;
    std::int32_t need_weight = 24;
    std::int32_t terms_value_weight = 20;
    std::int32_t diplomatic_opinion_weight = 14;
    std::int32_t trust_weight = 10;
    std::int32_t reliability_weight = 16;
    std::int32_t efficiency_weight = 22;
    std::int32_t war_risk_penalty = 20;
    std::int32_t blockade_penalty = 35;
    std::int32_t colonial_treaty_bonus = 18;
    std::int32_t min_partner_score = 16;
    std::int32_t max_proposals_per_cycle = 3;
    std::int32_t pair_rejection_cooldown_days = 4;
    std::int32_t renegotiate_cooldown_days = 3;
};

/// Evaluación de reservas, previsión de consumo y necesidad/excedente comercial por recurso.
struct ResourceTradeAssessment {
    std::int64_t stock = 0;
    std::int64_t critical = 0;
    std::int64_t desired = 0;
    std::int64_t maximum = 0;
    std::int64_t daily_prod = 0;
    std::int64_t daily_cons = 0;
    std::int64_t committed_in = 0;
    std::int64_t committed_out = 0;
    std::int64_t expected_7d_balance = 0;
    std::int64_t import_need = 0;
    std::int64_t export_surplus = 0;
    ResourceTradeIntent recommended_intent = ResourceTradeIntent::Neutral;
    bool critical_shortage = false;
    bool foreseeable_deficit = false;
};

/// Candidato de socio comercial evaluado con motivos explicables.
struct TradePartnerCandidate {
    std::uint16_t partner_id = kInvalidTraderActorId;
    std::int32_t total_score = -1000;
    std::int32_t efficiency_pct = 0;
    std::int32_t diplomatic_score = 0;
    std::int32_t reliability_pct = 100;
    bool eligible = false;
    char reason_es[96] = {};
};

/// Tipo de decisión registrada por la automatización comercial.
enum class TradeDecisionKind : std::uint8_t {
    PolicyChanged = 0,
    ProposalSent = 1,
    OfferAccepted = 2,
    OfferRejected = 3,
    ContractCancelled = 4,
    AlliedAidSent = 5,
    BudgetTrim = 6,
    SpotExecuted = 7
};

inline const char* trade_decision_kind_es(TradeDecisionKind k) noexcept {
    switch (k) {
        case TradeDecisionKind::PolicyChanged:     return "Política";
        case TradeDecisionKind::ProposalSent:      return "Propuesta";
        case TradeDecisionKind::OfferAccepted:     return "Aceptado";
        case TradeDecisionKind::OfferRejected:     return "Rechazado";
        case TradeDecisionKind::ContractCancelled: return "Cancelado";
        case TradeDecisionKind::AlliedAidSent:     return "Ayuda aliada";
        case TradeDecisionKind::BudgetTrim:        return "Ajuste fiscal";
        case TradeDecisionKind::SpotExecuted:      return "Puntual";
        default:                                   return "Comercio";
    }
}

/// Registro estructurado y explicable de decisiones comerciales (sujeto a niebla de guerra en UI).
struct TradeDecisionRecord {
    simulation::WorldTime world_time = 0;
    std::uint16_t actor_id = kInvalidTraderActorId;
    std::uint16_t partner_id = kInvalidTraderActorId;
    ResourceId resource = ResourceId::Money;
    TradeDecisionKind kind = TradeDecisionKind::PolicyChanged;
    std::uint64_t ref_agreement_id = 0;
    std::int32_t score = 0;
    char decision_es[48] = {};
    char reason_es[112] = {};
    char expected_result_es[96] = {};
    char real_result_es[96] = {};
};

/// País Outmap: entidad económica externa autónoma con reservas finitas y mismas reglas de
/// contabilidad, política por recurso, contratos, embargos y diplomacia.
struct OutmapNation {
    std::uint16_t actor_id = kOutmapActorBaseId;
    bool active = false;
    bool ai_controlled = true;
    bool fiscal_crisis = false;
    char name_es[40] = {};
    char region_es[32] = {};
    ResourceId specialty = ResourceId::Grain;

    OutmapPoliticalStatus status = OutmapPoliticalStatus::Sovereign;
    char overlord_name_es[40] = {};
    std::uint16_t overlord_actor_id = kInvalidTraderActorId;
    std::int32_t overlord_efficiency_bonus_pct = 0;
    std::int32_t overlord_fee_discount_pct = 0;

    std::int64_t money = 0;
    std::int64_t base_daily_income = 80;
    std::int32_t tariff_pct = 2;
    bool is_maritime_only = true; // Conectado por mar hacia Europa

    std::array<std::int64_t, kTradableResourceCount> stock = {};
    std::array<std::int64_t, kTradableResourceCount> daily_prod = {};
    std::array<std::int64_t, kTradableResourceCount> daily_cons = {};
    std::array<std::int64_t, kTradableResourceCount> critical_reserve = {};
    std::array<std::int64_t, kTradableResourceCount> target_reserve = {};
    std::array<std::int64_t, kTradableResourceCount> max_reserve = {};

    /// Relaciones (-100..+100), embargos, restricciones y bloqueos marítimos frente a naciones en mapa.
    std::array<std::int32_t, kMaxMarketOnMapNations> relation_score = {};
    std::array<bool, kMaxMarketOnMapNations> embargo_onmap = {};
    std::array<bool, kMaxMarketOnMapNations> restriction_onmap = {};
    std::array<bool, kMaxMarketOnMapNations> blockade_onmap = {};

    /// Política comercial autónoma del país Outmap (mismas reglas que naciones en mapa).
    DarkestHourTradePolicy policy = DarkestHourTradePolicy::make_default(true);
    simulation::WorldTime last_auto_trade_time = -1000000000LL;

    bool is_colonial_subject() const noexcept {
        return status != OutmapPoliticalStatus::Sovereign;
    }

    std::int64_t net_daily_resource(std::size_t idx) const noexcept {
        return (idx < kTradableResourceCount) ? (daily_prod[idx] - daily_cons[idx]) : 0;
    }
};

/// Aviso comercial determinista en español.
struct MarketAlert {
    simulation::WorldTime world_time = 0;
    ResourceId resource = ResourceId::Grain;
    std::uint16_t actor_id = kInvalidTraderActorId;
    char message_es[112] = {};
};

struct MarketConfig {
    std::int64_t cycle_interval_seconds = simulation::kSecondsPerDay;
    std::int64_t proposal_lifetime_seconds = simulation::kSecondsPerDay * 7LL;
    std::int64_t spot_offer_lifetime_seconds = simulation::kSecondsPerDay * 5LL;

    /// Parámetros de eficiencia y límites bilaterales (Darkest Hour).
    std::int32_t min_new_trade_efficiency_pct = 45;
    std::int32_t cancel_trade_efficiency_pct = 35;
    std::int32_t restriction_efficiency_penalty_pct = 40;
    std::int32_t transit_intermediary_penalty_pct = 12;
    std::int32_t default_max_cash_spend_pct = 20;
    std::int32_t default_wartime_stockpile_mult_pct = 125;
    std::uint32_t max_agreements_per_actor = 16U;
    std::uint32_t max_missed_agreement_days = 3U;
    std::int64_t default_stockpile_cap = 1500;

    bool enable_outmap_nations = true;
    bool protect_critical_reserves = true;
    bool enable_outmap_auto_trade = true;
    bool all_outmap_independent = false; // Escenario 1920: ningún territorio outmap ayuda automáticamente a antiguos amos

    TradePartnerWeights partner_weights = {};

    /// Pesos de referencia internos usados únicamente para valorar ofertas (NO son precios globales obligatorios).
    std::array<std::int64_t, kTradableResourceCount> reference_weights = {
        10, // Grano
        9,  // Pesca
        11, // Madera
        15, // Hierro
        12, // Carbón
        24, // Petróleo
        20  // Gas
    };
};

struct MarketDiagnostics {
    std::uint64_t cycles_processed = 0;
    std::uint64_t agreements_proposed = 0;
    std::uint64_t agreements_created = 0;
    std::uint64_t agreements_rejected = 0;
    std::uint64_t agreements_modified = 0;
    std::uint64_t agreements_cancelled = 0;
    std::uint64_t agreements_expired = 0;
    std::uint64_t agreements_suspended = 0;
    std::uint64_t agreement_daily_settlements = 0;
    std::uint64_t agreements_broken_war = 0;
    std::uint64_t agreements_broken_embargo = 0;
    std::uint64_t agreements_broken_blockade = 0;
    std::uint64_t agreements_broken_missed = 0;
    std::uint64_t spot_offers_proposed = 0;
    std::uint64_t spot_exchanges_executed = 0;
    std::uint64_t spot_offers_rejected = 0;
    std::uint64_t spot_offers_cancelled = 0;
    std::uint64_t spot_offers_expired = 0;
    std::uint64_t trades_blocked_war = 0;
    std::uint64_t trades_blocked_embargo = 0;
    std::uint64_t trades_blocked_blockade = 0;
    std::uint64_t critical_reserve_blocks = 0;
    std::uint64_t allied_aid_agreements = 0;
    std::uint64_t auto_agreements_proposed = 0;
    std::uint64_t auto_agreements_accepted = 0;
    std::uint64_t auto_agreements_rejected = 0;
    std::uint64_t auto_agreements_cancelled = 0;
    std::uint64_t outmap_auto_actions = 0;
    std::uint64_t trade_decision_logs_written = 0;
    std::uint64_t route_cache_hits = 0;
    std::uint64_t route_cache_misses = 0;
    std::uint64_t last_cycle_us = 0;
    simulation::EventId next_cycle_event_id = simulation::kInvalidEventId;
    simulation::WorldTime next_cycle_time = 0;
    std::uint64_t market_checksum = 0;
};

} // namespace engine::economy

#endif // ENGINE_ECONOMY_WORLD_MARKET_TYPES_HPP
