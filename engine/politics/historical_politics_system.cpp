#include "engine/politics/historical_politics_system.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include "engine/persistence/binary_codec.hpp"

namespace engine::politics {

namespace {

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool date_reached(const simulation::WorldDate& cur, std::int32_t y, std::int32_t m, std::int32_t d) noexcept {
    if (cur.year != y) return cur.year > y;
    if (cur.month != m) return cur.month > m;
    return cur.day >= d;
}

void copy_cstr(char* dst, std::size_t cap, const char* src) noexcept {
    if (dst == nullptr || cap == 0U) return;
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::snprintf(dst, cap, "%s", src);
}

// Catálogo compilado offline (cero scripts externos) de 17 acontecimientos históricos
// documentados (1908–1914) y 4 escenarios hipotéticos / divergencias alternativas.
const std::array<HistoricalEventDef, 21> kEventCatalog = {{
    // 1. Revolución de los Jóvenes Turcos (1908)
    {
        HistoricalEventId::YoungTurks1908,
        "EVT_HIST_OTT_YOUNG_TURKS_1908",
        "Revolución de los Jóvenes Turcos",
        EventOrigin::HistoricalDocumented,
        1908, 7, 24,
        "24 jul 1908",
        "F. Ahmad, The Young Turks (1969); Iradé imperial 24 jul 1908",
        "El Comité de Unión y Progreso exige restaurar la Constitución otomana de 1876.",
        "Imperio otomano existe y no está derrotado",
        "Imperio otomano; potencias europeas",
        2,
        {{
            {"CONSTIT.", "Restaurar Constitución", "+Opinión UK/FR, agitación en Bulgaria/Bosnia/Creta, Tensión +6"},
            {"REPRIMIR", "Mantener autocracia", "Estabilidad breve, -Opinión UK/FR, +agitación dependiente"}
        }}
    },
    // 2. Independencia de Bulgaria (1908)
    {
        HistoricalEventId::BulgariaIndependence1908,
        "EVT_HIST_BGR_INDEPENDENCE_1908",
        "Independencia de Bulgaria",
        EventOrigin::HistoricalDocumented,
        1908, 10, 5,
        "5 oct 1908",
        "Manifiesto de Veliko Tarnovo (5 oct 1908); R. J. Crampton",
        "El príncipe Fernando proclama el Reino independiente de Bulgaria rompiendo el vasallaje otomano.",
        "Bulgaria es vasallo/dependiente del Imperio otomano",
        "Bulgaria, Imperio otomano, Rusia, Austria-Hungría",
        3,
        {{
            {"PROCLAM.", "Independencia inmediata", "Bulgaria->Monarquía independiente, corta tributo, Tensión +12"},
            {"INDEMN.", "Pacto con indemnización", "Bulgaria paga 1500 al Otomano y queda independiente sin crisis"},
            {"VASALLO", "Mantener vasallaje", "Continúa tributo al Otomano, +35% agitación búlgara"}
        }}
    },
    // 3. Crisis Bosnia (1908)
    {
        HistoricalEventId::BosnianCrisis1908,
        "EVT_HIST_BIH_ANNEXATION_1908",
        "Crisis Bosnia (Anexión de 1908)",
        EventOrigin::HistoricalDocumented,
        1908, 10, 6,
        "6 oct 1908",
        "Decreto imperial de 6 oct 1908; B. E. Schmitt, Annexation of Bosnia",
        "Viena anuncia la anexión formal de Bosnia-Herzegovina provocando una crisis con Serbia y Rusia.",
        "Bosnia bajo ocupación/administración austrohúngara",
        "Austria-Hungría, Bosnia, Otomano, Serbia, Rusia, Alemania",
        3,
        {{
            {"ANEXAR", "Anexión formal", "Paga 2000 al Otomano, -Opinión RS/RU, Tensión +20"},
            {"CONFER.", "Conferencia europea", "Autonomía bosnia +40%, Tensión +4, menos fricción con RU/RS"},
            {"MANTENER", "Mantener ocupación 1878", "Evita crisis aguda, +25% agitación bosnia"}
        }}
    },
    // 4. Proclamación de Enosis en Creta (1908)
    {
        HistoricalEventId::CreteEnosisClaim1908,
        "EVT_HIST_CRE_UNION_CLAIM_1908",
        "Proclamación de Enosis en Creta",
        EventOrigin::HistoricalDocumented,
        1908, 10, 12,
        "12 oct 1908",
        "Resolución de la Asamblea Cretense (oct 1908); R. Clogg",
        "La Asamblea de Creta declara unilateralmente la unión con el Reino de Grecia.",
        "Creta autónoma bajo soberanía otomana nominal",
        "Creta, Grecia, Imperio otomano",
        3,
        {{
            {"APOYAR", "Apoyar unión con Grecia", "Creta pasa a tutela griega/autónomo, -Opinión OT, Tensión +8"},
            {"APLAZAR", "Tutela de potencias", "Mantiene autonomía y calma temporal en el Egeo"},
            {"REAFIRM.", "Reafirmar control otomano", "-Opinión Grecia, +30% agitación en Creta"}
        }}
    },
    // 5. Reino de Montenegro (1910)
    {
        HistoricalEventId::MontenegroKingdom1910,
        "EVT_HIST_MNE_KINGDOM_1910",
        "Elevación del Reino de Montenegro",
        EventOrigin::HistoricalDocumented,
        1910, 8, 28,
        "28 ago 1910",
        "Proclamación de Cetiña (28 ago 1910); J. D. Treadway",
        "Nicolás I eleva el Principado de Montenegro al rango de Reino independiente.",
        "Montenegro existe y es independiente",
        "Montenegro, Serbia, Rusia, Austria-Hungría",
        2,
        {{
            {"REINO", "Proclamar Reino", "+Opinión Serbia/Rusia, +popularidad, leve fricción con AH"},
            {"PRINCIP.", "Mantener Principado", "Conserva equilibrio diplomático actual"}
        }}
    },
    // 6. República Portuguesa (1910)
    {
        HistoricalEventId::PortugalRepublic1910,
        "EVT_HIST_PRT_REPUBLIC_1910",
        "Proclamación de la República Portuguesa",
        EventOrigin::HistoricalDocumented,
        1910, 10, 5,
        "5 oct 1910",
        "Proclamación del Gobierno Provisional de Lisboa (5 oct 1910); D. Wheeler",
        "La revolución de octubre depone a la Casa de Braganza e instaura la Primera República.",
        "Portugal existe y es Monarquía",
        "Portugal, Francia, España, Reino Unido",
        2,
        {{
            {"REPÚBL.", "Instaurar República", "Estatus->República, +eficiencia civil, +Opinión Francia"},
            {"MONARQ.", "Conservar Monarquía", "Evita giro institucional; leve caída de moral/opinión FR"}
        }}
    },
    // 7. Crisis de Agadir (1911)
    {
        HistoricalEventId::AgadirCrisis1911,
        "EVT_HIST_MAR_AGADIR_1911",
        "Segunda Crisis Marroquí (Agadir)",
        EventOrigin::HistoricalDocumented,
        1911, 7, 1,
        "1 jul 1911",
        "SMS Panther en Agadir (1 jul 1911); Acuerdo de Fez (4 nov 1911)",
        "Alemania envía el cañonero Panther a Agadir impugnando la influencia francesa en Marruecos.",
        "Alemania, Francia, UK y Marruecos existen",
        "Alemania, Francia, Reino Unido, Marruecos",
        3,
        {{
            {"ACUERDO", "Compensación diplomática", "Estrechamiento FR-UK, Tensión +6, vía hacia Fez"},
            {"PRESIÓN", "Escalada naval de presión", "Embargo temporal DE-FR, -Opinión UK/FR, Tensión +20"},
            {"RETIRAR", "Retirar exigencias", "Tensión -8, distensión con UK, -prestigio alemán"}
        }}
    },
    // 8. Guerra Italo-Turca (1911)
    {
        HistoricalEventId::ItaloTurkishWar1911,
        "EVT_HIST_ITA_OTT_WAR_1911",
        "Guerra Italo-Turca (Tripolitania)",
        EventOrigin::HistoricalDocumented,
        1911, 9, 29,
        "29 sep 1911",
        "Ultimátum italiano (28 sep 1911); Tratado de Ouchy (18 oct 1912)",
        "Italia declara la guerra al Imperio otomano por Tripolitania y Cirenaica, debilitando a la Puerta.",
        "Italia y Otomano existen y no están aliados",
        "Italia, Imperio otomano",
        3,
        {{
            {"GUERRA", "Declarar la guerra", "Guerra formal IT-OT, +agitación balcánica, Tensión +14"},
            {"TRIBUTO", "Concesión económica", "Otomano paga 1200 a Italia sin guerra total"},
            {"RENUNC.", "Renunciar a intervenir", "Paz en el Mediterráneo, Tensión -6, -prestigio IT"}
        }}
    },
    // 9. Tratado de Fez (1912)
    {
        HistoricalEventId::TreatyOfFez1912,
        "EVT_HIST_MAR_FEZ_1912",
        "Tratado de Fez (Marruecos)",
        EventOrigin::HistoricalDocumented,
        1912, 3, 30,
        "30 mar 1912",
        "Tratado de Fez (30 mar 1912); Convenio hispano-francés (nov 1912)",
        "Francia y el sultán Abdelhafid negocian el establecimiento del protectorado sobre Marruecos.",
        "Marruecos sigue independiente y Francia existe",
        "Francia, Marruecos, España",
        3,
        {{
            {"PROTECT.", "Establecer Protectorado", "Marruecos->Protectorado de Francia, paso/tributo, +agitación"},
            {"COMERC.", "Influencia comercial", "Paso y visión mutuos sin perder soberanía marroquí"},
            {"RESPET.", "Respetar independencia", "Sin protectorado, +Opinión Marruecos, Tensión -4"}
        }}
    },
    // 10. Formación de la Liga Balcánica (1912)
    {
        HistoricalEventId::BalkanLeague1912,
        "EVT_HIST_BALKAN_LEAGUE_1912",
        "Formación de la Liga Balcánica",
        EventOrigin::HistoricalDocumented,
        1912, 3, 13,
        "13 mar 1912",
        "Alianza serbo-búlgara (13 mar 1912); R. C. Hall, Balkan Wars",
        "Serbia, Bulgaria, Grecia y Montenegro articulan una coalición contra el dominio otomano en Rumelia.",
        "Al menos 2 estados balcánicos independientes frente a Otomano",
        "Serbia, Bulgaria, Grecia, Montenegro, Rusia",
        3,
        {{
            {"LIGA", "Formar la Liga Balcánica", "Pactos y paso entre aliados balcánicos, Tensión +14"},
            {"DEFENS.", "Pactos defensivos suaves", "Mejora opinión regional sin coalición ofensiva"},
            {"NEUTRAL", "Neutralidad balcánica", "Evita coalición inmediata, Tensión -6"}
        }}
    },
    // 11. Primera Guerra Balcánica (1912)
    {
        HistoricalEventId::FirstBalkanWar1912,
        "EVT_HIST_FIRST_BALKAN_WAR_1912",
        "Primera Guerra Balcánica",
        EventOrigin::HistoricalDocumented,
        1912, 10, 8,
        "8 oct 1912",
        "Declaración de Montenegro (8 oct 1912) y Liga (17 oct 1912)",
        "Los estados de la Liga Balcánica abren hostilidades contra el Imperio otomano por Macedonia y Tracia.",
        "Otomano existe y hay Liga Balcánica o alta tensión",
        "Montenegro, Serbia, Bulgaria, Grecia vs Otomano",
        3,
        {{
            {"ATACAR", "Estallido de la guerra", "Guerra formal Liga vs Imperio otomano, Tensión +18"},
            {"MEDIAR", "Mediación europea", "Reforma autonómica e indemnización otomana (1800) sin guerra"},
            {"APLAZ.", "Demora diplomática", "Retrasa el conflicto, +15% agitación regional"}
        }}
    },
    // 12. Tratado de Londres (1913)
    {
        HistoricalEventId::TreatyOfLondon1913,
        "EVT_HIST_LONDON_TREATY_1913",
        "Tratado de Londres (Balcanes)",
        EventOrigin::HistoricalDocumented,
        1913, 5, 30,
        "30 may 1913",
        "Tratado de Londres (30 may 1913); Conferencia de Embajadores",
        "Las potencias median la paz tras la Primera Guerra Balcánica redefiniendo soberanías en el Egeo y Creta.",
        "Primera Guerra Balcánica activa o ya disputada",
        "Otomano, Liga Balcánica, Creta, Grandes Potencias",
        2,
        {{
            {"PAZ", "Firmar Paz de Londres", "Cesa guerra Liga-OT, Creta se une/vincula a Grecia"},
            {"SEGUIR", "Rechazar y continuar", "Prolonga la guerra balcánica, Tensión +12"}
        }}
    },
    // 13. Segunda Guerra Balcánica (1913)
    {
        HistoricalEventId::SecondBalkanWar1913,
        "EVT_HIST_SECOND_BALKAN_WAR_1913",
        "Segunda Guerra Balcánica",
        EventOrigin::HistoricalDocumented,
        1913, 6, 29,
        "29 jun 1913",
        "Ofensiva de Bregalnica (29 jun 1913); R. C. Hall",
        "La disputa por Macedonia enfrenta a Bulgaria contra sus antiguos aliados Serbia, Grecia y Rumanía.",
        "Liga formada o 1.ª Guerra resuelta y BG/RS/GR existen",
        "Bulgaria vs Serbia, Grecia, Rumanía, Otomano",
        3,
        {{
            {"GUERRA", "Ofensiva por Macedonia", "Guerra Bulgaria vs Serbia/Grecia/Rumanía, Tensión +14"},
            {"ARBITR.", "Arbitraje imperial ruso", "Evita la guerra fratricida, cohesión eslava, Tensión -6"},
            {"CONCED.", "Concesión preventiva", "Bulgaria indemniza (1000) a Serbia/Grecia sin invasión"}
        }}
    },
    // 14. Tratado de Bucarest (1913)
    {
        HistoricalEventId::TreatyOfBucharest1913,
        "EVT_HIST_BUCHAREST_TREATY_1913",
        "Tratado de Bucarest",
        EventOrigin::HistoricalDocumented,
        1913, 8, 10,
        "10 ago 1913",
        "Tratado de Bucarest (10 ago 1913); Tratado de Constantinopla",
        "Se firma el nuevo equilibrio balcánico dejando a Bulgaria resentida frente a sus vecinos.",
        "Segunda Guerra Balcánica iniciada",
        "Rumanía, Serbia, Grecia, Montenegro, Bulgaria",
        2,
        {{
            {"RATIF.", "Ratificar Paz de Bucarest", "Paz balcánica, -Opinión BG-RS/GR, acerca BG a DE/AH"},
            {"DURA", "Paz dura con tributo", "Bulgaria paga 1500 a RS/ROU, hostilidad prolongada"}
        }}
    },
    // 15. Crisis de Zabern y Carrera Armamentista (1913)
    {
        HistoricalEventId::ZabernArmsRace1913,
        "EVT_HIST_ZABERN_ARMS_1913",
        "Crisis de Zabern y Rearme de 1913",
        EventOrigin::HistoricalDocumented,
        1913, 11, 28,
        "28 nov 1913",
        "Debate del Reichstag (nov 1913); Leyes militares de 1913",
        "El incidente de Zabern y las leyes militares de tres años aceleran la carrera armamentista continental.",
        "Alemania y Francia existen y no están aliadas",
        "Alemania, Francia, Rusia, Reino Unido",
        2,
        {{
            {"REARME", "Acelerar rearme", "Tensión +14, -Opinión DE-FR/RU, +popularidad interna"},
            {"MODERA", "Moderar presupuestos", "Tensión -8, +estabilidad diplomática continental"}
        }}
    },
    // 16. Atentado de Sarajevo y Crisis de Julio (1914)
    {
        HistoricalEventId::SarajevoAssassination1914,
        "EVT_HIST_SARAJEVO_JULY_1914",
        "Atentado de Sarajevo y Crisis de Julio",
        EventOrigin::HistoricalDocumented,
        1914, 6, 28,
        "28 jun 1914",
        "Actas de Sarajevo (oct 1914); C. Clark, The Sleepwalkers",
        "El magnicidio del archiduque Francisco Fernando desencadena la grave Crisis de Julio en Europa.",
        "Austria-Hungría y Serbia existen (agravado si Tensión>=45)",
        "Austria-Hungría, Serbia, Rusia, Alemania, Francia, UK",
        3,
        {{
            {"ULTIM.", "Ultimátum duro a Serbia", "Tensión +28, -Opinión RS/RU, prepara escalada bélica"},
            {"MEDIAR", "Conferencia internacional", "Investigación conjunta, Tensión -18, evita guerra directa"},
            {"CALMAR", "Contener la crisis", "Tensión -24, -popularidad AH, preserva paz europea"}
        }}
    },
    // 17. Crisis de Julio / Estallido de la Gran Guerra (1914)
    {
        HistoricalEventId::JulyCrisisWar1914,
        "EVT_HIST_JULY_WAR_1914",
        "Movilización Europea de 1914",
        EventOrigin::HistoricalDocumented,
        1914, 7, 28,
        "28 jul 1914",
        "Declaración austrohúngara (28 jul 1914); Telegramas Willy-Nicky",
        "El choque entre alianzas y la movilización general colocan a Europa al borde de la guerra continental.",
        "Ultimátum de Sarajevo elegido o Tensión >= 80",
        "Potencias Centrales vs Triple Entente y Serbia",
        3,
        {{
            {"GUERRA", "Activar alianzas y guerra", "Guerras formales AH/DE vs RS/RU/FR según tratados"},
            {"LOCAL", "Limitar a AH vs Serbia", "Conflicto localizado en Balcanes sin guerra general"},
            {"FRENAR", "Detener movilización", "Congela crisis en alto el fuego/neutralidad tensa"}
        }}
    },
    // --- EVENTOS HIPOTÉTICOS / DIVERGENCIAS ALTERNATIVAS ---
    // 18. [HIPOTÉTICO] Reforma Federal Danubiana
    {
        HistoricalEventId::HypDanubianFederation1911,
        "EVT_HYP_DANUBIAN_FED_1911",
        "[HIPOTÉTICO] Reforma Federal Danubiana",
        EventOrigin::Hypothetical,
        1911, 2, 15,
        "15 feb 1911 (hip.)",
        "Hipótesis contrafactual basada en proyectos de A. Popovici (1906)",
        "Si Viena optó por evitar la anexión forzada o moderar la crisis bosnia, surge una reforma federal.",
        "Bosnia no fue anexada o la crisis tuvo mediación",
        "Austria-Hungría, Bosnia, Serbia",
        2,
        {{
            {"REFORM.", "Impulsar federalización", "Bosnia->Territorio autónomo, -40% agitación, Tensión -10"},
            {"DESCART.", "Mantener centralismo", "Sin cambios en estatus ni autonomía"}
        }}
    },
    // 19. [HIPOTÉTICO] Concierto Naval Mediterráneo
    {
        HistoricalEventId::HypMediterraneanConcert1912,
        "EVT_HYP_MED_CONCERT_1912",
        "[HIPOTÉTICO] Concierto Naval Mediterráneo",
        EventOrigin::Hypothetical,
        1912, 5, 10,
        "10 may 1912 (hip.)",
        "Hipótesis contrafactual sobre distensión italo-otomana",
        "Al evitarse la guerra de Tripolitania, las potencias mediterráneas acuerdan garantías comerciales.",
        "No estalló la Guerra Italo-Turca y Tensión < 50",
        "Italia, Imperio otomano, Reino Unido, Francia",
        2,
        {{
            {"FIRMAR", "Firmar concierto naval", "No agresión y visión mutua IT-OT, Tensión -10"},
            {"RECHAZ.", "Priorizar rivalidad", "Sin acuerdo naval"}
        }}
    },
    // 20. [HIPOTÉTICO] Distensión Anglo-Alemana
    {
        HistoricalEventId::HypAngloGermanDetente1913,
        "EVT_HYP_CONTINENTAL_DETENTE_1913",
        "[HIPOTÉTICO] Distensión Anglo-Alemana",
        EventOrigin::Hypothetical,
        1913, 3, 20,
        "20 mar 1913 (hip.)",
        "Hipótesis contrafactual basada en la Misión Haldane (1912)",
        "Tras una resolución moderada de Agadir, Londres y Berlín negocian límites navales y comerciales.",
        "Agadir sin escalada de presión y Tensión < 55",
        "Reino Unido, Imperio alemán",
        2,
        {{
            {"ACUERD.", "Firmar distensión naval", "+Opinión/Confianza UK-DE, levanta embargos, Tensión -12"},
            {"DESCART.", "Mantener carrera naval", "Sin efecto diplomático"}
        }}
    },
    // 21. [HIPOTÉTICO] Levantamiento Independentista (dinámico)
    {
        HistoricalEventId::HypIndependenceUprising,
        "EVT_HYP_DEP_INDEPENDENCE_CRISIS",
        "[HIPOTÉTICO] Movimiento Independentista",
        EventOrigin::Hypothetical,
        1908, 1, 1,
        "Dinámico (agit. >= 80%)",
        "Evento dinámico de presión colonial/autonómica del motor",
        "La población y élites de un territorio dependiente exigen soberanía ante la baja autonomía o alto tributo.",
        "Territorio dependiente con agitación >= 80%",
        "Metrópoli y territorio dependiente",
        3,
        {{
            {"LIBERAR", "Conceder independencia", "Pasa a Monarquía/República independiente, Tensión -4"},
            {"AUTONOM.", "Dar autonomía y bajar tributo", "+25% autonomía, -8% tributo, -35% agitación"},
            {"REPRIMIR", "Reprimir el movimiento", "Mantiene dominio, -Opinión -20, +guerra posible"}
        }}
    }
}};

} // namespace

std::size_t HistoricalPoliticsSystem::catalog_size() noexcept {
    return kEventCatalog.size();
}

const HistoricalEventDef* HistoricalPoliticsSystem::catalog_at(std::size_t index) noexcept {
    if (index >= kEventCatalog.size()) return nullptr;
    return &kEventCatalog[index];
}

const HistoricalEventDef* HistoricalPoliticsSystem::find_event_def(HistoricalEventId id) noexcept {
    for (const HistoricalEventDef& d : kEventCatalog) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

void HistoricalPoliticsSystem::reset() noexcept {
    world_ = nullptr;
    sim_ = nullptr;
    econ_ = nullptr;
    mil_ = nullptr;
    diplo_ = nullptr;
    pm_ = nullptr;
    initialized_ = false;
    is_real_world_1908_ = false;
    player_nation_id_ = 0;
    nation_count_ = 0;
    day_counter_ = 0;
    states_.fill(NationPoliticsState{});
    base_tax_applied_.fill(0);
    was_at_war_prev_.fill(false);
    fired_mask_.fill(0U);
    outcome_choice_.fill(0xFFU);
    pending_.clear();
    log_ = {};
    log_head_ = 0;
    log_count_ = 0;
    diagnostics_ = HistoricalPoliticsDiagnostics{};
}

core::Error HistoricalPoliticsSystem::initialize(
    world::WorldMap& world,
    simulation::SimulationManager& sim,
    economy::EconomySystem& econ,
    military::MilitarySystem& mil,
    ai::DiplomaticSystem& diplo,
    province::ProvinceManager* pm,
    std::uint8_t player_nation_id,
    bool is_real_world_1908) noexcept {
    reset();
    world_ = &world;
    sim_ = &sim;
    econ_ = &econ;
    mil_ = &mil;
    diplo_ = &diplo;
    pm_ = pm;
    player_nation_id_ = player_nation_id;
    is_real_world_1908_ = is_real_world_1908;
    nation_count_ = std::min(world.nations.size(), kMaxPoliticalNations);

    for (std::size_t i = 0; i < nation_count_; ++i) {
        NationPoliticsState& ns = states_[i];
        ns.status = ai::PoliticalStatus1908::Monarchy;
        ns.suzerain_nation = world::kNoNation;
        ns.autonomy_pct = 100;
        ns.tribute_pct = 0;
        ns.military_obligation = MilitaryObligation::None;
        base_tax_applied_[i] = 0;
    }

    if (is_real_world_1908_) {
        apply_1908_initial_politics();
    } else {
        // En escenarios procedurales asigna una variedad equilibrada de estatus soberanos.
        for (std::size_t i = 0; i < nation_count_; ++i) {
            const auto nid = static_cast<std::uint8_t>(i);
            const ai::PoliticalStatus1908 st =
                (i % 3U == 0U) ? ai::PoliticalStatus1908::Empire
                : (i % 3U == 1U) ? ai::PoliticalStatus1908::Monarchy
                                 : ai::PoliticalStatus1908::Republic;
            set_nation_political_status(nid, st, world::kNoNation, nullptr);
        }
    }

    if (!sim_->scheduler().register_subsystem(this)) {
        return core::Error::make(core::ErrorCode::InvalidState,
                                 "No se pudo registrar HistoricalPoliticsSystem");
    }

    schedule_next_daily(sim_->current_time());
    initialized_ = true;
    diagnostics_.checksum = compute_checksum();
    return core::Error::ok();
}

std::int32_t HistoricalPoliticsSystem::find_nation(const char* fragment) const noexcept {
    if (world_ == nullptr || fragment == nullptr || fragment[0] == '\0') return -1;
    const std::string needle = to_lower_ascii(std::string(fragment));
    for (std::size_t i = 0; i < nation_count_; ++i) {
        if (to_lower_ascii(world_->nations[i].name).find(needle) != std::string::npos) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

bool HistoricalPoliticsSystem::apply_1908_initial_politics() noexcept {
    if (world_ == nullptr || diplo_ == nullptr) return false;

    const std::int32_t de = find_nation("alemania");
    const std::int32_t ah = find_nation("austria");
    const std::int32_t ru = find_nation("rusia");
    const std::int32_t ot = find_nation("otomano");
    const std::int32_t fr = find_nation("francia");
    const std::int32_t uk = find_nation("reino unido");
    if (de < 0 || ah < 0 || ru < 0 || ot < 0 || fr < 0 || uk < 0) {
        return false;
    }

    // Asegurar primero que todas las entidades arranquen como Monarquía por defecto.
    for (std::size_t i = 0; i < nation_count_; ++i) {
        set_nation_political_status(static_cast<std::uint8_t>(i),
                                    ai::PoliticalStatus1908::Monarchy,
                                    world::kNoNation, nullptr);
    }

    auto set_frag = [&](const char* frag, ai::PoliticalStatus1908 st,
                        std::int32_t suz, std::int32_t auton, std::int32_t trib,
                        MilitaryObligation mobl, std::int32_t init_unrest_pct) {
        const std::int32_t idx = find_nation(frag);
        if (idx < 0) return;
        const std::uint8_t suz_u8 = (suz >= 0 && suz != idx) ? static_cast<std::uint8_t>(suz) : world::kNoNation;
        const auto nid = static_cast<std::uint8_t>(idx);
        set_nation_political_status(nid, st, suz_u8, nullptr);
        NationPoliticsState& ns = states_[nid];
        ns.autonomy_pct = clamp_i32(auton, 0, 100);
        ns.tribute_pct = clamp_i32(trib, 0, 40);
        ns.military_obligation = mobl;
        ns.independence_unrest_x10 = clamp_i32(init_unrest_pct * 10, 0, 1000);
    };

    // Imperios soberanos de enero de 1908.
    set_frag("alemania", ai::PoliticalStatus1908::Empire, -1, 100, 0, MilitaryObligation::None, 0);
    set_frag("austria",  ai::PoliticalStatus1908::Empire, -1, 100, 0, MilitaryObligation::None, 0);
    set_frag("rusia",    ai::PoliticalStatus1908::Empire, -1, 100, 0, MilitaryObligation::None, 0);
    set_frag("otomano",  ai::PoliticalStatus1908::Empire, -1, 100, 0, MilitaryObligation::None, 0);

    // Repúblicas / Confederación.
    set_frag("francia",  ai::PoliticalStatus1908::Republic, -1, 100, 0, MilitaryObligation::None, 0);
    set_frag("suiza",    ai::PoliticalStatus1908::Republic, -1, 100, 0, MilitaryObligation::None, 0);

    // Entidades dependientes documentadas en enero de 1908:
    // (Colonia, Protectorado, Territorio autónomo, Vasallo, Territorio ocupado)
    set_frag("argelia",   ai::PoliticalStatus1908::Colony,       fr, 18, 20, MilitaryObligation::Mandatory, 14);
    set_frag("malta",     ai::PoliticalStatus1908::Colony,       uk, 24, 18, MilitaryObligation::Mandatory,  6);
    set_frag("túnez",     ai::PoliticalStatus1908::Protectorate, fr, 42, 14, MilitaryObligation::Defensive, 16);
    set_frag("finlandia", ai::PoliticalStatus1908::GrandDuchy,   ru, 74,  6, MilitaryObligation::Defensive, 20);
    set_frag("creta",     ai::PoliticalStatus1908::AutonomousState, ot, 70, 5, MilitaryObligation::None, 36);
    set_frag("bulgaria",  ai::PoliticalStatus1908::Vassal,       ot, 65, 14, MilitaryObligation::None, 42);
    set_frag("bosnia",    ai::PoliticalStatus1908::Occupied,     ah, 14, 18, MilitaryObligation::None, 38);
    set_frag("egipto",    ai::PoliticalStatus1908::Occupied,     uk, 22, 18, MilitaryObligation::Defensive, 28);
    set_frag("chipre",    ai::PoliticalStatus1908::Occupied,     uk, 20, 16, MilitaryObligation::None, 18);

    diagnostics_.european_tension = 22;
    return true;
}

void HistoricalPoliticsSystem::schedule_next_daily(simulation::WorldTime from_time) {
    if (sim_ == nullptr) return;
    sim_->schedule_in(simulation::kSecondsPerDay, kHistoricalDailyEvent,
                      kHistoricalSubsystemId, 6, 0ULL, 0LL, "Política diaria");
    (void)from_time;
}

void HistoricalPoliticsSystem::on_simulation_event(
    const simulation::SimulationEvent& event,
    const simulation::SimulationTick& tick) {
    if (!initialized_) return;
    if (event.type == kHistoricalDailyEvent) {
        run_daily_cycle_now(tick.world_time);
        schedule_next_daily(tick.world_time);
    } else if (event.type == kHistoricalEvalEvent) {
        evaluate_events_now(tick.world_time);
    }
}

void HistoricalPoliticsSystem::sync_political_meta_to_diplomacy(std::uint8_t nation_id) noexcept {
    if (diplo_ == nullptr || nation_id >= nation_count_) return;
    const NationPoliticsState& ns = states_[nation_id];
    const PoliticalStatusEffects fx = status_effects_for(ns.status);
    ai::NationPoliticalMeta meta;
    meta.status = ns.status;
    meta.suzerain_nation = ns.suzerain_nation;
    meta.restricted_offensive_war = fx.is_dependent && fx.restricts_offensive_war && (ns.autonomy_pct < 85);
    meta.restricted_independent_cession = fx.is_dependent && fx.restricts_independent_cession;
    diplo_->set_political_meta(nation_id, meta);
}

void HistoricalPoliticsSystem::apply_status_modifiers_to_economy(std::uint8_t nation_id) noexcept {
    if (econ_ == nullptr || world_ == nullptr || nation_id >= nation_count_) return;
    const NationPoliticsState& ns = states_[nation_id];
    const PoliticalStatusEffects fx = status_effects_for(ns.status);

    // Corrupción administrativa base según forma de gobierno.
    econ_->set_nation_extra_corruption_pct(nation_id, clamp_i32(fx.extra_corruption_pct, 0, 50));

    // Aplicar diferencial fiscal (tax_modifier_pct) de forma incremental y reversible.
    const std::int32_t new_tax_delta = fx.tax_mod_pct;
    const std::int32_t diff = new_tax_delta - base_tax_applied_[nation_id];
    if (diff != 0) {
        for (std::uint16_t pid : world_->nations[nation_id].provinces) {
            if (const auto* pe = econ_->province_economy(pid)) {
                const std::int32_t updated = clamp_i32(pe->tax_modifier_pct + diff, 25, 250);
                econ_->set_province_tax_modifier_pct(pid, updated);
            }
        }
        base_tax_applied_[nation_id] = new_tax_delta;
    }
}

bool HistoricalPoliticsSystem::set_nation_political_status(
    std::uint8_t nation_id,
    ai::PoliticalStatus1908 status,
    std::uint8_t suzerain_nation,
    const char* reason_es) noexcept {
    if (nation_id >= nation_count_) return false;
    const PoliticalStatusEffects fx = status_effects_for(status);
    NationPoliticsState& ns = states_[nation_id];
    ns.status = status;
    if (fx.is_dependent && suzerain_nation < nation_count_ && suzerain_nation != nation_id) {
        ns.suzerain_nation = suzerain_nation;
        ns.autonomy_pct = fx.default_autonomy_pct;
        ns.tribute_pct = fx.default_tribute_pct;
        ns.military_obligation = fx.default_obligation;
    } else {
        ns.suzerain_nation = world::kNoNation;
        ns.autonomy_pct = 100;
        ns.tribute_pct = 0;
        ns.military_obligation = MilitaryObligation::None;
        ns.independence_unrest_x10 = 0;
        ns.revolt_pending = false;
    }
    sync_political_meta_to_diplomacy(nation_id);
    apply_status_modifiers_to_economy(nation_id);

    if (reason_es != nullptr && reason_es[0] != '\0' && sim_ != nullptr && diplo_ != nullptr) {
        diplo_->adjust_global_popularity(nation_id, fx.is_dependent ? -2 : 2);
    }
    diagnostics_.checksum = compute_checksum();
    return true;
}

bool HistoricalPoliticsSystem::adjust_autonomy(
    std::uint8_t suzerain,
    std::uint8_t dependent,
    std::int32_t delta_pct) noexcept {
    if (dependent >= nation_count_ || suzerain >= nation_count_) return false;
    NationPoliticsState& ns = states_[dependent];
    if (ns.suzerain_nation != suzerain) return false;
    ns.autonomy_pct = clamp_i32(ns.autonomy_pct + delta_pct, 5, 95);
    if (delta_pct > 0) {
        ns.independence_unrest_x10 = std::max(0, ns.independence_unrest_x10 - delta_pct * 8);
        if (diplo_ != nullptr) diplo_->adjust_opinion_and_trust(suzerain, dependent, +8, +6);
    } else if (delta_pct < 0) {
        ns.independence_unrest_x10 = std::min(1000, ns.independence_unrest_x10 + (-delta_pct) * 10);
        if (diplo_ != nullptr) diplo_->adjust_opinion_and_trust(suzerain, dependent, -10, -8);
    }
    sync_political_meta_to_diplomacy(dependent);
    diagnostics_.checksum = compute_checksum();
    return true;
}

bool HistoricalPoliticsSystem::adjust_tribute(
    std::uint8_t suzerain,
    std::uint8_t dependent,
    std::int32_t delta_pct) noexcept {
    if (dependent >= nation_count_ || suzerain >= nation_count_) return false;
    NationPoliticsState& ns = states_[dependent];
    if (ns.suzerain_nation != suzerain) return false;
    ns.tribute_pct = clamp_i32(ns.tribute_pct + delta_pct, 0, 40);
    if (delta_pct < 0) {
        ns.independence_unrest_x10 = std::max(0, ns.independence_unrest_x10 - (-delta_pct) * 10);
        if (diplo_ != nullptr) diplo_->adjust_opinion_and_trust(suzerain, dependent, +6, +4);
    } else if (delta_pct > 0) {
        ns.independence_unrest_x10 = std::min(1000, ns.independence_unrest_x10 + delta_pct * 12);
        if (diplo_ != nullptr) diplo_->adjust_opinion_and_trust(suzerain, dependent, -8, -5);
    }
    diagnostics_.checksum = compute_checksum();
    return true;
}

bool HistoricalPoliticsSystem::grant_independence(
    std::uint8_t suzerain,
    std::uint8_t dependent,
    const char* reason_es) noexcept {
    if (dependent >= nation_count_) return false;
    NationPoliticsState& ns = states_[dependent];
    if (suzerain != world::kNoNation && ns.suzerain_nation != suzerain) return false;
    const std::uint8_t old_suz = ns.suzerain_nation;
    set_nation_political_status(dependent, ai::PoliticalStatus1908::Monarchy, world::kNoNation, reason_es);
    ns.independence_achieved = true;
    ns.revolt_pending = false;
    if (diplo_ != nullptr && old_suz < nation_count_ && old_suz != dependent) {
        diplo_->set_shared_vision(dependent, old_suz, false, 0, "independencia");
        diplo_->set_shared_intel(dependent, old_suz, false, 0, "independencia");
        diplo_->adjust_opinion_and_trust(dependent, old_suz, +12, +10);
    }
    diagnostics_.checksum = compute_checksum();
    return true;
}

bool HistoricalPoliticsSystem::suppress_unrest(std::uint8_t suzerain, std::uint8_t dependent) noexcept {
    if (dependent >= nation_count_ || suzerain >= nation_count_) return false;
    NationPoliticsState& ns = states_[dependent];
    if (ns.suzerain_nation != suzerain) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;
    std::array<std::int64_t, economy::kResourceCount> cost = {};
    cost[static_cast<std::size_t>(economy::ResourceId::Money)] = 250;
    if (econ_ != nullptr && econ_->can_afford(suzerain, cost)) {
        econ_->spend_resources(suzerain, cost, now, simulation::kInvalidEventId,
                               economy::TransactionKind::Expense);
    }
    ns.independence_unrest_x10 = std::max(0, ns.independence_unrest_x10 - 220);
    ns.unrest_days_critical = 0;
    if (diplo_ != nullptr) {
        diplo_->adjust_opinion_and_trust(suzerain, dependent, -14, -10);
        diplo_->adjust_global_popularity(suzerain, -3);
    }
    diagnostics_.checksum = compute_checksum();
    return true;
}

bool HistoricalPoliticsSystem::set_unrest_for_test(std::uint8_t nation_id, std::int32_t unrest_pct) noexcept {
    if (nation_id >= nation_count_) return false;
    states_[nation_id].independence_unrest_x10 = clamp_i32(unrest_pct * 10, 0, 1000);
    return true;
}

void HistoricalPoliticsSystem::set_european_tension_for_test(std::int32_t tension) noexcept {
    diagnostics_.european_tension = clamp_i32(tension, 0, 100);
}

bool HistoricalPoliticsSystem::force_trigger_event_for_test(
    HistoricalEventId id,
    simulation::WorldTime now) noexcept {
    if (find_event_def(id) == nullptr) return false;
    const std::uint8_t focus = (player_nation_id_ < nation_count_) ? player_nation_id_ : 0U;
    trigger_event(id, focus, world::kNoNation, now);
    return true;
}

const NationPoliticsState& HistoricalPoliticsSystem::nation_politics(std::uint8_t nation_id) const noexcept {
    static const NationPoliticsState kDefault{};
    if (nation_id >= nation_count_) return kDefault;
    return states_[nation_id];
}

std::vector<std::uint8_t> HistoricalPoliticsSystem::dependents_of(std::uint8_t suzerain_id) const {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < nation_count_; ++i) {
        if (states_[i].suzerain_nation == suzerain_id) {
            out.push_back(static_cast<std::uint8_t>(i));
        }
    }
    return out;
}

void HistoricalPoliticsSystem::transfer_money_safe(
    std::uint8_t from,
    std::uint8_t to,
    std::int64_t amount,
    simulation::WorldTime now) noexcept {
    if (econ_ == nullptr || amount <= 0 || from >= nation_count_ || to >= nation_count_ || from == to) {
        return;
    }
    const auto* ne = econ_->nation_economy(from);
    if (ne == nullptr) return;
    const std::size_t midx = static_cast<std::size_t>(economy::ResourceId::Money);
    const std::int64_t avail = ne->resources[midx].stock;
    const std::int64_t actual = std::min(amount, std::max<std::int64_t>(0, avail));
    if (actual <= 0) return;
    std::array<std::int64_t, economy::kResourceCount> cost = {};
    cost[midx] = actual;
    if (econ_->spend_resources(from, cost, now, simulation::kInvalidEventId,
                               economy::TransactionKind::Expense)) {
        econ_->refund_resources(to, cost, now, economy::TransactionKind::Income);
    }
}

void HistoricalPoliticsSystem::process_tributes_and_unrest(simulation::WorldTime now) noexcept {
    if (econ_ == nullptr || diplo_ == nullptr) return;

    for (std::size_t i = 0; i < nation_count_; ++i) {
        NationPoliticsState& ns = states_[i];
        ns.last_daily_tribute_money = 0;
        const auto dep = static_cast<std::uint8_t>(i);
        const PoliticalStatusEffects fx = status_effects_for(ns.status);
        if (!fx.is_dependent || ns.suzerain_nation >= nation_count_ || ns.suzerain_nation == dep) {
            continue;
        }
        const std::uint8_t suz = ns.suzerain_nation;
        if (diplo_->is_at_war(dep, suz)) {
            ns.independence_unrest_x10 = std::min(1000, ns.independence_unrest_x10 + 15);
            continue;
        }

        // 1. Tributo real desde el superávit monetario positivo del dependiente hacia la metrópoli.
        const auto* ne_dep = econ_->nation_economy(dep);
        if (ne_dep != nullptr && ns.tribute_pct > 0) {
            const std::size_t midx = static_cast<std::size_t>(economy::ResourceId::Money);
            const std::int64_t gross_inc = std::max<std::int64_t>(0, ne_dep->income);
            const std::int64_t stock = std::max<std::int64_t>(0, ne_dep->resources[midx].stock);
            std::int64_t trib = (gross_inc * static_cast<std::int64_t>(ns.tribute_pct)) / 100LL;
            // Garantizar que el tributo nunca vacíe por completo la reserva operativa del dependiente.
            const std::int64_t safe_cap = (stock > 200) ? (stock - 200) : 0;
            trib = std::min(trib, safe_cap);
            if (trib > 0) {
                std::array<std::int64_t, economy::kResourceCount> pkg = {};
                pkg[midx] = trib;
                if (econ_->spend_resources(dep, pkg, now, simulation::kInvalidEventId,
                                           economy::TransactionKind::Expense)) {
                    econ_->refund_resources(suz, pkg, now, economy::TransactionKind::Income);
                    ns.last_daily_tribute_money = trib;
                    ns.total_tribute_paid += trib;
                    diagnostics_.total_tribute_transferred += trib;
                }
            }
        }

        // 2. Evolución diaria de la agitación independentista (en décimas de %).
        std::int32_t drift = fx.unrest_daily_base_x10;
        drift += (ns.tribute_pct - fx.default_tribute_pct) / 2;
        drift += (fx.default_autonomy_pct - ns.autonomy_pct) / 10;
        const auto& rel = diplo_->relation(dep, suz);
        if (rel.opinion < 0) drift += 4;
        else if (rel.opinion >= 35) drift -= 5;
        if (diplo_->count_active_wars(suz) > 0U) drift += 6; // Debilidad/guerra de la metrópoli alienta separatismo.
        if (ns.autonomy_pct >= 70) drift -= 5;

        ns.independence_unrest_x10 = clamp_i32(ns.independence_unrest_x10 + drift, 0, 1000);

        if (ns.independence_unrest_x10 >= 800 && !ns.revolt_pending) {
            ns.unrest_days_critical += 1;
            if (ns.unrest_days_critical >= 1) {
                ns.revolt_pending = true;
                diagnostics_.independence_crises += 1U;
                char tbuf[80];
                char sbuf[160];
                std::snprintf(tbuf, sizeof(tbuf), "[HIPOTÉTICO] Levantamiento en %s",
                              world_->nations[dep].name.c_str());
                std::snprintf(sbuf, sizeof(sbuf),
                              "Agitación al %d%% en %s frente a su metrópoli (%s).",
                              ns.independence_unrest_x10 / 10,
                              world_->nations[dep].name.c_str(),
                              world_->nations[suz].name.c_str());
                trigger_event(HistoricalEventId::HypIndependenceUprising, suz, dep, now, tbuf, sbuf);
            }
        } else if (ns.independence_unrest_x10 < 600) {
            ns.unrest_days_critical = 0;
        }
    }
}

void HistoricalPoliticsSystem::process_military_obligations(simulation::WorldTime now) noexcept {
    if (diplo_ == nullptr || world_ == nullptr) return;
    (void)now;

    for (std::size_t s = 0; s < nation_count_; ++s) {
        const auto suz = static_cast<std::uint8_t>(s);
        const bool in_war = diplo_->count_active_wars(suz) > 0U;
        if (!in_war) {
            was_at_war_prev_[s] = false;
            continue;
        }
        was_at_war_prev_[s] = true;

        for (std::size_t d = 0; d < nation_count_; ++d) {
            if (d == s) continue;
            NationPoliticsState& ns = states_[d];
            if (ns.suzerain_nation != suz || ns.military_obligation == MilitaryObligation::None) {
                continue;
            }
            const auto dep = static_cast<std::uint8_t>(d);
            if (diplo_->is_at_war(dep, suz)) continue;

            // Garantizar paso y visión compartida a la metrópoli mientras dure la obligación.
            if (!diplo_->has_unilateral_rop(dep, suz)) {
                diplo_->set_right_of_passage(dep, suz, true, 0, "obligación militar");
            }
            if (!diplo_->has_unilateral_vision(dep, suz)) {
                diplo_->set_shared_vision(dep, suz, true, 0, "obligación militar");
            }

            if (ns.military_obligation != MilitaryObligation::Mandatory) continue;

            // Para cada enemigo en guerra con la metrópoli, cumplir obligación o negarse si hay alta agitación.
            for (std::size_t e = 0; e < nation_count_; ++e) {
                if (e == s || e == d) continue;
                const auto enemy = static_cast<std::uint8_t>(e);
                if (!diplo_->is_at_war(suz, enemy)) continue;
                if (diplo_->is_at_war(dep, enemy)) continue;

                const auto& rel_sd = diplo_->relation(dep, suz);
                if (ns.independence_unrest_x10 < 650 && rel_sd.opinion >= -20) {
                    if (diplo_->declare_war(dep, enemy, true, "obligación militar hacia la metrópoli")) {
                        ns.obligations_honored = static_cast<std::uint16_t>(ns.obligations_honored + 1U);
                        diagnostics_.military_obligations_invoked += 1U;
                    }
                } else {
                    ns.obligations_refused = static_cast<std::uint16_t>(ns.obligations_refused + 1U);
                    ns.independence_unrest_x10 = std::min(1000, ns.independence_unrest_x10 + 80);
                    diplo_->adjust_opinion_and_trust(dep, suz, -12, -10);
                }
            }
        }
    }
}

void HistoricalPoliticsSystem::run_daily_cycle_now(simulation::WorldTime now) noexcept {
    if (!initialized_) return;
    ++day_counter_;

    // 1. Mantener prestigio mensual y sincronización diplomática/económica por estatus político.
    const bool monthly = (day_counter_ % 30 == 0);
    for (std::size_t i = 0; i < nation_count_; ++i) {
        const auto nid = static_cast<std::uint8_t>(i);
        const PoliticalStatusEffects fx = status_effects_for(states_[i].status);
        if (monthly && diplo_ != nullptr && fx.prestige_monthly_delta != 0) {
            diplo_->adjust_global_popularity(nid, fx.prestige_monthly_delta);
        }
        sync_political_meta_to_diplomacy(nid);
        apply_status_modifiers_to_economy(nid);
    }

    // 2. Tributos reales, autonomía, agitación y posibles levantamientos independentistas.
    process_tributes_and_unrest(now);

    // 3. Obligaciones militares automáticas de territorios dependientes.
    process_military_obligations(now);

    // 4. Evaluar eventos históricos/hipotéticos de 1908–1914.
    evaluate_events_now(now);

    // 5. Auto-resolver decisiones pendientes expiradas para no bloquear jamás la simulación.
    for (PendingHistoricalEvent& p : pending_) {
        if (p.active && p.auto_resolve_time > 0 && now >= p.auto_resolve_time) {
            const std::uint8_t ch = choose_ai_option(p.event_id, p.focus_nation);
            resolve_pending_event(p.event_id, ch, false);
        }
    }
    pending_.erase(
        std::remove_if(pending_.begin(), pending_.end(),
                       [](const PendingHistoricalEvent& p) { return !p.active; }),
        pending_.end());

    diagnostics_.checksum = compute_checksum();
}

bool HistoricalPoliticsSystem::has_event_fired(HistoricalEventId id) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(id);
    if (idx >= fired_mask_.size()) return false;
    return fired_mask_[idx] != 0U;
}

std::uint8_t HistoricalPoliticsSystem::event_outcome_choice(HistoricalEventId id) const noexcept {
    const std::size_t idx = static_cast<std::size_t>(id);
    if (idx >= outcome_choice_.size()) return 0xFFU;
    return outcome_choice_[idx];
}

void HistoricalPoliticsSystem::mark_event_fired(HistoricalEventId id, std::uint8_t choice) noexcept {
    const std::size_t idx = static_cast<std::size_t>(id);
    if (idx >= fired_mask_.size()) return;
    fired_mask_[idx] = 1U;
    if (choice != 0xFFU) {
        outcome_choice_[idx] = choice;
    }
}

void HistoricalPoliticsSystem::evaluate_events_now(simulation::WorldTime now) noexcept {
    if (!initialized_ || !is_real_world_1908_ || sim_ == nullptr || diplo_ == nullptr) return;
    const simulation::WorldDate cur = sim_->current_date();

    const std::int32_t de = find_nation("alemania");
    const std::int32_t ah = find_nation("austria");
    const std::int32_t ru = find_nation("rusia");
    const std::int32_t ot = find_nation("otomano");
    const std::int32_t fr = find_nation("francia");
    const std::int32_t uk = find_nation("reino unido");
    const std::int32_t it = find_nation("italia");
    const std::int32_t prt = find_nation("portugal");
    const std::int32_t mne = find_nation("montenegro");
    const std::int32_t rs = find_nation("serbia");
    const std::int32_t gr = find_nation("grecia");
    const std::int32_t bg = find_nation("bulgaria");
    const std::int32_t bih = find_nation("bosnia");
    const std::int32_t cre = find_nation("creta");
    const std::int32_t mar = find_nation("marruecos");
    if (de < 0 || ah < 0 || ru < 0 || ot < 0 || fr < 0 || uk < 0) return;

    auto try_fire = [&](HistoricalEventId id, std::int32_t y, std::int32_t m, std::int32_t d,
                        bool cond, std::int32_t focus, std::int32_t secondary = -1) {
        if (!cond || has_event_fired(id)) return;
        if (!date_reached(cur, y, m, d)) return;
        const std::uint8_t fn = (focus >= 0) ? static_cast<std::uint8_t>(focus) : static_cast<std::uint8_t>(de);
        const std::uint8_t sn = (secondary >= 0) ? static_cast<std::uint8_t>(secondary) : world::kNoNation;
        trigger_event(id, fn, sn, now);
    };

    try_fire(HistoricalEventId::YoungTurks1908, 1908, 7, 24, ot >= 0, ot);
    try_fire(HistoricalEventId::BulgariaIndependence1908, 1908, 10, 5,
             bg >= 0 && states_[static_cast<std::size_t>(bg)].suzerain_nation == static_cast<std::uint8_t>(ot),
             bg, ot);
    try_fire(HistoricalEventId::BosnianCrisis1908, 1908, 10, 6,
             bih >= 0 && states_[static_cast<std::size_t>(bih)].suzerain_nation == static_cast<std::uint8_t>(ah),
             ah, bih);
    try_fire(HistoricalEventId::CreteEnosisClaim1908, 1908, 10, 12,
             cre >= 0 && gr >= 0 && states_[static_cast<std::size_t>(cre)].suzerain_nation == static_cast<std::uint8_t>(ot),
             gr, cre);

    try_fire(HistoricalEventId::MontenegroKingdom1910, 1910, 8, 28,
             mne >= 0 && states_[static_cast<std::size_t>(mne)].suzerain_nation == world::kNoNation,
             mne);
    try_fire(HistoricalEventId::PortugalRepublic1910, 1910, 10, 5,
             prt >= 0 && political_archetype(states_[static_cast<std::size_t>(prt)].status) == PoliticalStatusArchetype::Monarchy,
             prt);

    // [HIPOTÉTICO] Reforma federal danubiana si Bosnia no fue anexada por la fuerza.
    const bool bosnia_moderate =
        has_event_fired(HistoricalEventId::BosnianCrisis1908) &&
        event_outcome_choice(HistoricalEventId::BosnianCrisis1908) != 0U;
    try_fire(HistoricalEventId::HypDanubianFederation1911, 1911, 2, 15,
             bosnia_moderate && bih >= 0 && states_[static_cast<std::size_t>(bih)].suzerain_nation == static_cast<std::uint8_t>(ah),
             ah, bih);

    try_fire(HistoricalEventId::AgadirCrisis1911, 1911, 7, 1, mar >= 0, de, fr);
    try_fire(HistoricalEventId::ItaloTurkishWar1911, 1911, 9, 29,
             it >= 0 && !diplo_->are_allied(static_cast<std::uint8_t>(it), static_cast<std::uint8_t>(ot)),
             it, ot);
    try_fire(HistoricalEventId::TreatyOfFez1912, 1912, 3, 30,
             mar >= 0 && states_[static_cast<std::size_t>(mar)].suzerain_nation == world::kNoNation,
             fr, mar);

    // [HIPOTÉTICO] Concierto naval mediterráneo si Italia evitó la guerra con el Imperio otomano.
    const bool avoided_it_ot_war =
        has_event_fired(HistoricalEventId::ItaloTurkishWar1911) &&
        event_outcome_choice(HistoricalEventId::ItaloTurkishWar1911) != 0U &&
        diagnostics_.european_tension < 50;
    try_fire(HistoricalEventId::HypMediterraneanConcert1912, 1912, 5, 10, avoided_it_ot_war && it >= 0, it, ot);

    // Balcanes: Liga y guerras balcánicas (no forzadas si el jugador prefiere paz/neutralidad).
    const bool balkan_ready = (rs >= 0 && gr >= 0 && bg >= 0);
    try_fire(HistoricalEventId::BalkanLeague1912, 1912, 3, 13, balkan_ready, rs, bg);
    const bool league_formed = has_event_fired(HistoricalEventId::BalkanLeague1912) &&
                               event_outcome_choice(HistoricalEventId::BalkanLeague1912) == 0U;
    try_fire(HistoricalEventId::FirstBalkanWar1912, 1912, 10, 8,
             balkan_ready && (league_formed || diagnostics_.european_tension >= 50),
             (mne >= 0) ? mne : rs, ot);
    const bool first_balkan_war_fought =
        has_event_fired(HistoricalEventId::FirstBalkanWar1912) &&
        event_outcome_choice(HistoricalEventId::FirstBalkanWar1912) == 0U;
    try_fire(HistoricalEventId::TreatyOfLondon1913, 1913, 5, 30, first_balkan_war_fought, uk, ot);

    // [HIPOTÉTICO] Distensión anglo-alemana si Agadir no escaló.
    const bool agadir_calm =
        has_event_fired(HistoricalEventId::AgadirCrisis1911) &&
        event_outcome_choice(HistoricalEventId::AgadirCrisis1911) != 1U &&
        diagnostics_.european_tension < 55;
    try_fire(HistoricalEventId::HypAngloGermanDetente1913, 1913, 3, 20, agadir_calm, uk, de);

    try_fire(HistoricalEventId::SecondBalkanWar1913, 1913, 6, 29,
             balkan_ready && first_balkan_war_fought, bg, rs);
    const bool second_balkan_war_fought =
        has_event_fired(HistoricalEventId::SecondBalkanWar1913) &&
        event_outcome_choice(HistoricalEventId::SecondBalkanWar1913) == 0U;
    try_fire(HistoricalEventId::TreatyOfBucharest1913, 1913, 8, 10, second_balkan_war_fought, bg, rs);

    try_fire(HistoricalEventId::ZabernArmsRace1913, 1913, 11, 28,
             !diplo_->are_allied(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr)),
             de, fr);

    try_fire(HistoricalEventId::SarajevoAssassination1914, 1914, 6, 28, rs >= 0, ah, rs);
    const bool sarajevo_hard =
        has_event_fired(HistoricalEventId::SarajevoAssassination1914) &&
        event_outcome_choice(HistoricalEventId::SarajevoAssassination1914) == 0U;
    try_fire(HistoricalEventId::JulyCrisisWar1914, 1914, 7, 28,
             sarajevo_hard || diagnostics_.european_tension >= 80, ah, rs);
}

void HistoricalPoliticsSystem::trigger_event(
    HistoricalEventId id,
    std::uint8_t focus_nation,
    std::uint8_t secondary_nation,
    simulation::WorldTime now,
    const char* dyn_title,
    const char* dyn_summary) noexcept {
    const HistoricalEventDef* def = find_event_def(id);
    if (def == nullptr) return;
    const bool is_dynamic = (id == HistoricalEventId::HypIndependenceUprising);
    if (!is_dynamic && has_event_fired(id)) return;
    if (!is_dynamic) {
        mark_event_fired(id, 0xFFU);
    }
    diagnostics_.events_triggered += 1U;

    const bool player_involved =
        (focus_nation == player_nation_id_) ||
        (secondary_nation == player_nation_id_);

    if (player_involved && pending_.size() < kMaxPendingHistoricalEvents) {
        PendingHistoricalEvent pe;
        pe.event_id = id;
        pe.focus_nation = focus_nation;
        pe.secondary_nation = secondary_nation;
        pe.trigger_time = now;
        pe.auto_resolve_time = now + 15 * simulation::kSecondsPerDay;
        pe.active = true;
        copy_cstr(pe.dynamic_title, sizeof(pe.dynamic_title), dyn_title ? dyn_title : def->title);
        copy_cstr(pe.dynamic_summary, sizeof(pe.dynamic_summary), dyn_summary ? dyn_summary : def->summary);
        pending_.push_back(pe);
        return;
    }

    // Resolución IA determinista inmediata cuando el jugador no es participante directo.
    const std::uint8_t ch = choose_ai_option(id, focus_nation);
    std::string fx_sum;
    apply_event_effects(id, ch, focus_nation, secondary_nation, now, fx_sum);
    if (!is_dynamic) mark_event_fired(id, ch);
    append_log(id, def->origin, now, focus_nation, ch, false,
               dyn_title ? dyn_title : def->title, def->source_citation, fx_sum);
    diagnostics_.events_resolved += 1U;
    if (def->origin == EventOrigin::HistoricalDocumented) diagnostics_.historical_resolved += 1U;
    else diagnostics_.hypothetical_resolved += 1U;
}

std::uint8_t HistoricalPoliticsSystem::choose_ai_option(
    HistoricalEventId id,
    std::uint8_t focus_nation) const noexcept {
    // Determinista: sigue la vía histórica cuando la tensión es moderada y puede divergir si
    // existen alianzas distintas o baja estabilidad económica.
    (void)focus_nation;
    switch (id) {
        case HistoricalEventId::HypIndependenceUprising:
            return (diagnostics_.european_tension >= 60) ? 1U : 2U;
        case HistoricalEventId::JulyCrisisWar1914:
            return (diagnostics_.european_tension >= 70) ? 0U : 1U;
        case HistoricalEventId::SarajevoAssassination1914:
            return (diagnostics_.european_tension >= 45) ? 0U : 1U;
        default:
            return 0U; // Opción histórica documentada por defecto para IA
    }
}

bool HistoricalPoliticsSystem::resolve_pending_event(
    HistoricalEventId event_id,
    std::uint8_t choice_index,
    bool by_player) noexcept {
    const HistoricalEventDef* def = find_event_def(event_id);
    if (def == nullptr) return false;
    const simulation::WorldTime now = (sim_ != nullptr) ? sim_->current_time() : 0;

    for (PendingHistoricalEvent& p : pending_) {
        if (!p.active || p.event_id != event_id) continue;
        p.active = false;
        const std::uint8_t safe_choice = (choice_index < def->choice_count) ? choice_index : 0U;
        std::string fx_sum;
        apply_event_effects(event_id, safe_choice, p.focus_nation, p.secondary_nation, now, fx_sum);
        if (event_id != HistoricalEventId::HypIndependenceUprising) {
            mark_event_fired(event_id, safe_choice);
        }
        append_log(event_id, def->origin, now, p.focus_nation, safe_choice, by_player,
                   p.dynamic_title[0] ? p.dynamic_title : def->title,
                   def->source_citation, fx_sum);
        diagnostics_.events_resolved += 1U;
        if (def->origin == EventOrigin::HistoricalDocumented) diagnostics_.historical_resolved += 1U;
        else diagnostics_.hypothetical_resolved += 1U;

        pending_.erase(
            std::remove_if(pending_.begin(), pending_.end(),
                           [](const PendingHistoricalEvent& x) { return !x.active; }),
            pending_.end());
        diagnostics_.checksum = compute_checksum();
        return true;
    }
    return false;
}

void HistoricalPoliticsSystem::apply_event_effects(
    HistoricalEventId id,
    std::uint8_t choice,
    std::uint8_t focus_nation,
    std::uint8_t secondary_nation,
    simulation::WorldTime now,
    std::string& out_effect_summary) noexcept {
    if (diplo_ == nullptr) return;
    auto tension_add = [&](std::int32_t d) {
        diagnostics_.european_tension = clamp_i32(diagnostics_.european_tension + d, 0, 100);
    };
    auto valid_i = [&](std::int32_t idx) -> bool {
        return idx >= 0 && static_cast<std::size_t>(idx) < nation_count_;
    };

    const std::int32_t de = find_nation("alemania");
    const std::int32_t ah = find_nation("austria");
    const std::int32_t ru = find_nation("rusia");
    const std::int32_t ot = find_nation("otomano");
    const std::int32_t fr = find_nation("francia");
    const std::int32_t uk = find_nation("reino unido");
    const std::int32_t it = find_nation("italia");
    const std::int32_t rs = find_nation("serbia");
    const std::int32_t gr = find_nation("grecia");
    const std::int32_t bg = find_nation("bulgaria");
    const std::int32_t ro = find_nation("ruman");
    const std::int32_t mne = find_nation("montenegro");
    const std::int32_t bih = find_nation("bosnia");
    const std::int32_t cre = find_nation("creta");
    const std::int32_t mar = find_nation("marruecos");
    const std::int32_t prt = find_nation("portugal");

    switch (id) {
        case HistoricalEventId::YoungTurks1908:
            if (choice == 0U) {
                if (valid_i(ot) && valid_i(uk)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(uk), +12, +8);
                if (valid_i(ot) && valid_i(fr)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(fr), +10, +6);
                if (valid_i(bg)) states_[static_cast<std::size_t>(bg)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bg)].independence_unrest_x10 + 180);
                if (valid_i(bih)) states_[static_cast<std::size_t>(bih)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bih)].independence_unrest_x10 + 160);
                if (valid_i(cre)) states_[static_cast<std::size_t>(cre)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(cre)].independence_unrest_x10 + 180);
                tension_add(+6);
                out_effect_summary = "Constitución otomana restaurada; +opinión UK/FR, agitación balcánica, Tensión +6.";
            } else {
                if (valid_i(ot) && valid_i(uk)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(uk), -14, -8);
                if (valid_i(ot)) diplo_->adjust_global_popularity(static_cast<std::uint8_t>(ot), -6);
                tension_add(+4);
                out_effect_summary = "Reacción autocrática en Constantinopla; -opinión occidental, Tensión +4.";
            }
            break;

        case HistoricalEventId::BulgariaIndependence1908:
            if (choice == 0U && valid_i(bg) && valid_i(ot)) {
                grant_independence(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(bg), "Manifiesto de Veliko Tarnovo");
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(ot), -24, -18);
                diplo_->adjust_global_popularity(static_cast<std::uint8_t>(bg), +6);
                tension_add(+12);
                out_effect_summary = "Bulgaria proclamada Reino independiente; corta tributo al Otomano, Tensión +12.";
            } else if (choice == 1U && valid_i(bg) && valid_i(ot)) {
                transfer_money_safe(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(ot), 1500, now);
                grant_independence(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(bg), "emancipación indemnizada");
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(ot), +6, +8);
                tension_add(+3);
                out_effect_summary = "Independencia búlgara acordada con indemnización (1500) al Otomano.";
            } else if (valid_i(bg)) {
                states_[static_cast<std::size_t>(bg)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bg)].independence_unrest_x10 + 350);
                out_effect_summary = "Bulgaria permanece vasalla tributaria; agitación nacionalista +35%.";
            }
            break;

        case HistoricalEventId::BosnianCrisis1908:
            if (choice == 0U && valid_i(ah) && valid_i(ot)) {
                transfer_money_safe(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(ot), 2000, now);
                if (valid_i(bih)) {
                    states_[static_cast<std::size_t>(bih)].autonomy_pct = 10;
                    states_[static_cast<std::size_t>(bih)].tribute_pct = 22;
                    states_[static_cast<std::size_t>(bih)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bih)].independence_unrest_x10 + 200);
                }
                if (valid_i(rs)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), -35, -25);
                if (valid_i(ru)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(ru), -28, -20);
                tension_add(+20);
                out_effect_summary = "Bosnia anexada formalmente (indemnización 2000); -opinión RS/RU, Tensión +20.";
            } else if (choice == 1U && valid_i(ah) && valid_i(bih)) {
                adjust_autonomy(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(bih), +40);
                if (valid_i(ru)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(ru), +8, +6);
                tension_add(+4);
                out_effect_summary = "Conferencia europea: Bosnia recibe +40% autonomía, Tensión +4.";
            } else if (valid_i(bih)) {
                states_[static_cast<std::size_t>(bih)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bih)].independence_unrest_x10 + 250);
                out_effect_summary = "Se mantiene el régimen de ocupación de 1878; +25% agitación en Bosnia.";
            }
            break;

        case HistoricalEventId::CreteEnosisClaim1908:
            if (choice == 0U && valid_i(cre) && valid_i(gr) && valid_i(ot)) {
                set_nation_political_status(static_cast<std::uint8_t>(cre), ai::PoliticalStatus1908::AutonomousState,
                                            static_cast<std::uint8_t>(gr), "Enosis cretense");
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(gr), static_cast<std::uint8_t>(ot), -20, -14);
                tension_add(+8);
                out_effect_summary = "Creta pasa a tutela autónoma de Grecia; -opinión OT, Tensión +8.";
            } else if (choice == 1U) {
                tension_add(-2);
                out_effect_summary = "Tutela de las grandes potencias mantiene la autonomía de Creta.";
            } else if (valid_i(cre)) {
                states_[static_cast<std::size_t>(cre)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(cre)].independence_unrest_x10 + 300);
                out_effect_summary = "Soberanía otomana reafirmada; +30% agitación en Creta.";
            }
            break;

        case HistoricalEventId::MontenegroKingdom1910:
            if (choice == 0U && valid_i(mne)) {
                diplo_->adjust_global_popularity(static_cast<std::uint8_t>(mne), +8);
                if (valid_i(rs)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(mne), static_cast<std::uint8_t>(rs), +14, +10);
                if (valid_i(ru)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(mne), static_cast<std::uint8_t>(ru), +12, +8);
                out_effect_summary = "Montenegro elevado a Reino; mejora relación con Serbia y Rusia.";
            } else {
                out_effect_summary = "Montenegro mantiene su rango de Principado.";
            }
            break;

        case HistoricalEventId::PortugalRepublic1910:
            if (choice == 0U && valid_i(prt)) {
                set_nation_political_status(static_cast<std::uint8_t>(prt), ai::PoliticalStatus1908::Republic,
                                            world::kNoNation, "Revolución republicana");
                if (valid_i(fr)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(prt), static_cast<std::uint8_t>(fr), +16, +12);
                out_effect_summary = "Portugal instaura la República (+eficiencia civil, +opinión Francia).";
            } else {
                if (valid_i(prt)) diplo_->adjust_global_popularity(static_cast<std::uint8_t>(prt), -4);
                out_effect_summary = "La monarquía constitucional portuguesa se mantiene.";
            }
            break;

        case HistoricalEventId::AgadirCrisis1911:
            if (choice == 0U && valid_i(fr) && valid_i(uk) && valid_i(de)) {
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(fr), static_cast<std::uint8_t>(uk), +18, +14);
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr), -10, -8);
                tension_add(+6);
                out_effect_summary = "Compensación en Marruecos/Congo; refuerza Entente FR-UK, Tensión +6.";
            } else if (choice == 1U && valid_i(de) && valid_i(fr)) {
                diplo_->set_trade_embargo(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr), true,
                                          90 * simulation::kSecondsPerDay, "crisis de Agadir");
                if (valid_i(uk)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(uk), -20, -16);
                tension_add(+20);
                out_effect_summary = "Escalada naval de Agadir: embargo DE-FR (90 d), Tensión +20.";
            } else if (valid_i(de)) {
                diplo_->adjust_global_popularity(static_cast<std::uint8_t>(de), -5);
                tension_add(-8);
                out_effect_summary = "Alemania retira el cañonero sin exigencias; Tensión -8.";
            }
            break;

        case HistoricalEventId::ItaloTurkishWar1911:
            if (choice == 0U && valid_i(it) && valid_i(ot)) {
                diplo_->declare_war(static_cast<std::uint8_t>(it), static_cast<std::uint8_t>(ot), true, "Tripolitania");
                if (valid_i(bg)) states_[static_cast<std::size_t>(bg)].independence_unrest_x10 = std::min(1000, states_[static_cast<std::size_t>(bg)].independence_unrest_x10 + 120);
                tension_add(+14);
                out_effect_summary = "Estalla la Guerra Italo-Turca; debilita al Otomano, Tensión +14.";
            } else if (choice == 1U && valid_i(it) && valid_i(ot)) {
                transfer_money_safe(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(it), 1200, now);
                tension_add(+2);
                out_effect_summary = "Otomano concede compensación económica (1200) a Italia sin guerra.";
            } else {
                tension_add(-6);
                out_effect_summary = "Italia renuncia a intervenir en Tripolitania; Tensión -6.";
            }
            break;

        case HistoricalEventId::TreatyOfFez1912:
            if (choice == 0U && valid_i(fr) && valid_i(mar)) {
                set_nation_political_status(static_cast<std::uint8_t>(mar), ai::PoliticalStatus1908::Protectorate,
                                            static_cast<std::uint8_t>(fr), "Tratado de Fez");
                diplo_->set_right_of_passage(static_cast<std::uint8_t>(mar), static_cast<std::uint8_t>(fr), true, 0, "Tratado de Fez");
                diplo_->set_shared_vision(static_cast<std::uint8_t>(mar), static_cast<std::uint8_t>(fr), true, 0, "Tratado de Fez");
                tension_add(+4);
                out_effect_summary = "Marruecos pasa a ser Protectorado francés (tributo, paso y visión).";
            } else if (choice == 1U && valid_i(fr) && valid_i(mar)) {
                diplo_->set_right_of_passage(static_cast<std::uint8_t>(mar), static_cast<std::uint8_t>(fr), true, 0, "acuerdo comercial");
                diplo_->set_shared_vision(static_cast<std::uint8_t>(mar), static_cast<std::uint8_t>(fr), true, 0, "acuerdo comercial");
                out_effect_summary = "Influencia comercial francesa en Marruecos sin perder soberanía.";
            } else {
                tension_add(-4);
                out_effect_summary = "Se respeta la plena independencia de Marruecos; Tensión -4.";
            }
            break;

        case HistoricalEventId::BalkanLeague1912:
            if (choice == 0U && valid_i(rs) && valid_i(bg) && valid_i(gr)) {
                diplo_->set_relation_direct(static_cast<std::uint8_t>(rs), static_cast<std::uint8_t>(bg), ai::DiplomaticState::Alliance, 35, 70);
                diplo_->set_relation_direct(static_cast<std::uint8_t>(rs), static_cast<std::uint8_t>(gr), ai::DiplomaticState::Alliance, 30, 66);
                diplo_->set_relation_direct(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(gr), ai::DiplomaticState::NonAggression, 20, 58);
                if (valid_i(mne)) diplo_->set_relation_direct(static_cast<std::uint8_t>(rs), static_cast<std::uint8_t>(mne), ai::DiplomaticState::Alliance, 45, 78);
                tension_add(+14);
                out_effect_summary = "Se constituye la Liga Balcánica (RS/BG/GR/MNE); Tensión +14.";
            } else if (choice == 1U && valid_i(rs) && valid_i(bg)) {
                diplo_->set_relation_direct(static_cast<std::uint8_t>(rs), static_cast<std::uint8_t>(bg), ai::DiplomaticState::NonAggression, 18, 60);
                tension_add(+4);
                out_effect_summary = "Pactos defensivos moderados en los Balcanes.";
            } else {
                tension_add(-6);
                out_effect_summary = "Los estados balcánicos optan por neutralidad; Tensión -6.";
            }
            break;

        case HistoricalEventId::FirstBalkanWar1912:
            if (choice == 0U && valid_i(ot)) {
                const std::int32_t allies[] = {mne, rs, bg, gr};
                for (std::int32_t a : allies) {
                    if (valid_i(a) && states_[static_cast<std::size_t>(a)].suzerain_nation != static_cast<std::uint8_t>(ot)) {
                        diplo_->declare_war(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(ot), true, "Primera Guerra Balcánica");
                    }
                }
                tension_add(+18);
                out_effect_summary = "Estalla la Primera Guerra Balcánica contra el Imperio otomano; Tensión +18.";
            } else if (choice == 1U && valid_i(ot) && valid_i(rs)) {
                transfer_money_safe(static_cast<std::uint8_t>(ot), static_cast<std::uint8_t>(rs), 1800, now);
                tension_add(-8);
                out_effect_summary = "Mediación europea: reforma otomana e indemnización (1800), Tensión -8.";
            } else {
                tension_add(+2);
                out_effect_summary = "La crisis balcánica se aplaza sin guerra inmediata.";
            }
            break;

        case HistoricalEventId::TreatyOfLondon1913:
            if (choice == 0U && valid_i(ot)) {
                const std::int32_t allies[] = {mne, rs, bg, gr};
                for (std::int32_t a : allies) {
                    if (valid_i(a) && diplo_->is_at_war(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(ot))) {
                        diplo_->set_relation_direct(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(ot),
                                                    ai::DiplomaticState::Neutral, -15, 42);
                    }
                }
                if (valid_i(cre) && valid_i(gr)) {
                    set_nation_political_status(static_cast<std::uint8_t>(cre), ai::PoliticalStatus1908::AutonomousState,
                                                static_cast<std::uint8_t>(gr), "Tratado de Londres");
                }
                tension_add(-6);
                out_effect_summary = "Paz de Londres firmada: cese de guerra Liga-Otomano, Creta ligada a Grecia.";
            } else {
                tension_add(+12);
                out_effect_summary = "Se rechaza la paz de Londres; prosiguen hostilidades, Tensión +12.";
            }
            break;

        case HistoricalEventId::SecondBalkanWar1913:
            if (choice == 0U && valid_i(bg)) {
                if (valid_i(rs)) diplo_->declare_war(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(rs), true, "Macedonia");
                if (valid_i(gr)) diplo_->declare_war(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(gr), true, "Macedonia");
                if (valid_i(ro)) diplo_->declare_war(static_cast<std::uint8_t>(ro), static_cast<std::uint8_t>(bg), true, "Dobruja");
                tension_add(+14);
                out_effect_summary = "Estalla la Segunda Guerra Balcánica (BG vs RS/GR/RO); Tensión +14.";
            } else if (choice == 1U && valid_i(bg) && valid_i(rs)) {
                diplo_->set_relation_direct(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(rs), ai::DiplomaticState::NonAggression, 10, 56);
                tension_add(-6);
                out_effect_summary = "Arbitraje ruso evita la guerra fratricida balcánica; Tensión -6.";
            } else if (choice == 2U && valid_i(bg) && valid_i(rs)) {
                transfer_money_safe(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(rs), 1000, now);
                tension_add(-4);
                out_effect_summary = "Concesión búlgara preventiva (1000) evita la guerra.";
            }
            break;

        case HistoricalEventId::TreatyOfBucharest1913:
            if (valid_i(bg)) {
                const std::int32_t foes[] = {rs, gr, ro};
                for (std::int32_t f : foes) {
                    if (valid_i(f) && diplo_->is_at_war(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(f))) {
                        diplo_->set_relation_direct(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(f),
                                                    ai::DiplomaticState::Neutral, -30, 32);
                    }
                }
                if (choice == 1U && valid_i(rs)) {
                    transfer_money_safe(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(rs), 1500, now);
                }
                if (valid_i(ah)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(bg), static_cast<std::uint8_t>(ah), +18, +12);
                tension_add(-4);
                out_effect_summary = (choice == 1U)
                    ? "Paz dura de Bucarest: indemnización (1500) y resentimiento búlgaro."
                    : "Tratado de Bucarest ratificado; paz balcánica con giro búlgaro hacia Viena.";
            }
            break;

        case HistoricalEventId::ZabernArmsRace1913:
            if (choice == 0U && valid_i(de) && valid_i(fr)) {
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr), -14, -10);
                if (valid_i(ru)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(ru), -10, -8);
                tension_add(+14);
                out_effect_summary = "Acelera carrera armamentista europea; Tensión +14.";
            } else {
                tension_add(-8);
                out_effect_summary = "Contención presupuestaria militar; Tensión -8.";
            }
            break;

        case HistoricalEventId::SarajevoAssassination1914:
            if (choice == 0U && valid_i(ah) && valid_i(rs)) {
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), -45, -30);
                if (valid_i(ru)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(ru), -30, -20);
                tension_add(+28);
                out_effect_summary = "Ultimátum duro a Serbia tras Sarajevo; Tensión +28.";
            } else if (choice == 1U && valid_i(ah) && valid_i(rs)) {
                tension_add(-18);
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), +10, +8);
                out_effect_summary = "Conferencia internacional sobre Sarajevo; Tensión -18.";
            } else {
                if (valid_i(ah)) diplo_->adjust_global_popularity(static_cast<std::uint8_t>(ah), -5);
                tension_add(-24);
                out_effect_summary = "Escalada contenida en las fronteras balcánicas; Tensión -24.";
            }
            break;

        case HistoricalEventId::JulyCrisisWar1914:
            if (choice == 0U && valid_i(ah) && valid_i(rs)) {
                diplo_->declare_war(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), true, "Crisis de Julio");
                if (valid_i(ru) && !diplo_->are_allied(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(ru))) {
                    diplo_->declare_war(static_cast<std::uint8_t>(ru), static_cast<std::uint8_t>(ah), true, "apoyo a Serbia");
                }
                if (valid_i(de) && valid_i(ru) && !diplo_->are_allied(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(ru))) {
                    diplo_->declare_war(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(ru), true, "alianza con Austria-Hungría");
                }
                if (valid_i(de) && valid_i(fr) && !diplo_->are_allied(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr))) {
                    diplo_->declare_war(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(fr), true, "Crisis de Julio");
                }
                tension_add(+25);
                out_effect_summary = "Movilización general: estalla la Gran Guerra europea.";
            } else if (choice == 1U && valid_i(ah) && valid_i(rs)) {
                diplo_->declare_war(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), true, "conflicto localizado");
                tension_add(+8);
                out_effect_summary = "Guerra contenida al ámbito austro-serbio sin conflicto general.";
            } else {
                tension_add(-20);
                out_effect_summary = "Movilización detenida: Europa evita la guerra general en 1914.";
            }
            break;

        // --- Eventos hipotéticos ---
        case HistoricalEventId::HypDanubianFederation1911:
            if (choice == 0U && valid_i(ah) && valid_i(bih)) {
                set_nation_political_status(static_cast<std::uint8_t>(bih), ai::PoliticalStatus1908::AutonomousState,
                                            static_cast<std::uint8_t>(ah), "Reforma Federal Danubiana");
                states_[static_cast<std::size_t>(bih)].autonomy_pct = 75;
                states_[static_cast<std::size_t>(bih)].independence_unrest_x10 = std::max(0, states_[static_cast<std::size_t>(bih)].independence_unrest_x10 - 400);
                if (valid_i(rs)) diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(ah), static_cast<std::uint8_t>(rs), +14, +10);
                tension_add(-10);
                out_effect_summary = "[HIP.] Bosnia->Territorio autónomo (75%), Tensión -10.";
            } else {
                out_effect_summary = "[HIP.] Reforma federal descartada; se mantiene el centralismo.";
            }
            break;

        case HistoricalEventId::HypMediterraneanConcert1912:
            if (choice == 0U && valid_i(it) && valid_i(ot)) {
                diplo_->set_relation_direct(static_cast<std::uint8_t>(it), static_cast<std::uint8_t>(ot),
                                            ai::DiplomaticState::NonAggression, 18, 60);
                diplo_->set_shared_vision(static_cast<std::uint8_t>(it), static_cast<std::uint8_t>(ot), true, 0, "Concierto naval");
                tension_add(-10);
                out_effect_summary = "[HIP.] Concierto Mediterráneo firmado IT-OT; Tensión -10.";
            } else {
                out_effect_summary = "[HIP.] Concierto Mediterráneo rechazado.";
            }
            break;

        case HistoricalEventId::HypAngloGermanDetente1913:
            if (choice == 0U && valid_i(uk) && valid_i(de)) {
                diplo_->adjust_opinion_and_trust(static_cast<std::uint8_t>(uk), static_cast<std::uint8_t>(de), +24, +18);
                diplo_->set_trade_embargo(static_cast<std::uint8_t>(uk), static_cast<std::uint8_t>(de), false, 0, "distensión");
                diplo_->set_trade_embargo(static_cast<std::uint8_t>(de), static_cast<std::uint8_t>(uk), false, 0, "distensión");
                tension_add(-12);
                out_effect_summary = "[HIP.] Distensión anglo-alemana: +opinión UK-DE, Tensión -12.";
            } else {
                out_effect_summary = "[HIP.] Distensión descartada; sigue la carrera naval.";
            }
            break;

        case HistoricalEventId::HypIndependenceUprising:
            if (secondary_nation < nation_count_ && focus_nation < nation_count_) {
                states_[secondary_nation].revolt_pending = false;
                if (choice == 0U) {
                    grant_independence(focus_nation, secondary_nation, "independencia tras agitación");
                    tension_add(-4);
                    out_effect_summary = "[HIP.] Metrópoli concede la independencia; Tensión -4.";
                } else if (choice == 1U) {
                    adjust_autonomy(focus_nation, secondary_nation, +25);
                    adjust_tribute(focus_nation, secondary_nation, -8);
                    states_[secondary_nation].independence_unrest_x10 = std::max(0, states_[secondary_nation].independence_unrest_x10 - 350);
                    out_effect_summary = "[HIP.] Compromiso: +25% autonomía, -8% tributo, -35% agitación.";
                } else {
                    suppress_unrest(focus_nation, secondary_nation);
                    diplo_->adjust_opinion_and_trust(focus_nation, secondary_nation, -20, -15);
                    out_effect_summary = "[HIP.] Levantamiento reprimido; cae opinión y prestigio.";
                }
            }
            break;

        default:
            break;
    }
}

void HistoricalPoliticsSystem::append_log(
    HistoricalEventId id,
    EventOrigin origin,
    simulation::WorldTime now,
    std::uint8_t focus_nation,
    std::uint8_t choice,
    bool by_player,
    const char* title,
    const char* source_short,
    const std::string& effect_summary) noexcept {
    HistoricalLogRecord& rec = log_[log_head_];
    rec = HistoricalLogRecord{};
    rec.event_id = id;
    rec.origin = origin;
    rec.world_time = now;
    rec.date = (sim_ != nullptr) ? sim_->current_date() : simulation::WorldDate{1908, 1, 1, 0, 0, 0};
    rec.focus_nation = focus_nation;
    rec.chosen_option = choice;
    rec.resolved_by_player = by_player;
    copy_cstr(rec.title, sizeof(rec.title), title);
    copy_cstr(rec.source_short, sizeof(rec.source_short), source_short);
    copy_cstr(rec.effect_summary, sizeof(rec.effect_summary), effect_summary.c_str());

    log_head_ = (log_head_ + 1U) % kMaxHistoricalLogEntries;
    if (log_count_ < kMaxHistoricalLogEntries) {
        ++log_count_;
    }
}

const PendingHistoricalEvent* HistoricalPoliticsSystem::active_pending_event() const noexcept {
    for (const PendingHistoricalEvent& p : pending_) {
        if (p.active) return &p;
    }
    return nullptr;
}

std::size_t HistoricalPoliticsSystem::pending_event_count() const noexcept {
    std::size_t n = 0;
    for (const PendingHistoricalEvent& p : pending_) {
        if (p.active) ++n;
    }
    return n;
}

const HistoricalLogRecord* HistoricalPoliticsSystem::recent_log(std::size_t reverse_index) const noexcept {
    if (reverse_index >= log_count_) return nullptr;
    const std::size_t idx =
        (log_head_ + kMaxHistoricalLogEntries - 1U - reverse_index) % kMaxHistoricalLogEntries;
    return &log_[idx];
}

std::uint64_t HistoricalPoliticsSystem::compute_checksum() const noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    auto mix = [&](std::uint64_t v) {
        h ^= v;
        h *= 1099511628211ULL;
    };
    mix(static_cast<std::uint64_t>(nation_count_));
    mix(static_cast<std::uint64_t>(diagnostics_.european_tension));
    mix(static_cast<std::uint64_t>(day_counter_));
    mix(static_cast<std::uint64_t>(diagnostics_.events_triggered));
    mix(static_cast<std::uint64_t>(diagnostics_.events_resolved));
    mix(static_cast<std::uint64_t>(diagnostics_.total_tribute_transferred));
    for (std::size_t i = 0; i < nation_count_; ++i) {
        const NationPoliticsState& ns = states_[i];
        mix(static_cast<std::uint64_t>(ns.status));
        mix(static_cast<std::uint64_t>(ns.suzerain_nation));
        mix(static_cast<std::uint64_t>(ns.autonomy_pct));
        mix(static_cast<std::uint64_t>(ns.tribute_pct));
        mix(static_cast<std::uint64_t>(ns.independence_unrest_x10));
        mix(static_cast<std::uint64_t>(ns.military_obligation));
        mix(static_cast<std::uint64_t>(ns.total_tribute_paid));
        mix(static_cast<std::uint64_t>(ns.obligations_honored));
        mix(static_cast<std::uint64_t>(ns.obligations_refused));
    }
    for (std::size_t i = 0; i < fired_mask_.size(); ++i) {
        if (fired_mask_[i] != 0U) {
            mix((static_cast<std::uint64_t>(i) << 8U) | outcome_choice_[i]);
        }
    }
    return h;
}

bool HistoricalPoliticsSystem::export_binary(std::vector<std::uint8_t>& out) const noexcept {
    try {
        out.clear();
        persistence::BinaryWriter w(out);
        w.write_u32(0x31534948U); // "HIS1"
        w.write_u32(1U);          // schema v1
        w.write_bool(is_real_world_1908_);
        w.write_u8(player_nation_id_);
        w.write_u32(static_cast<std::uint32_t>(nation_count_));
        w.write_i32(day_counter_);
        w.write_i32(diagnostics_.european_tension);
        w.write_u32(diagnostics_.events_triggered);
        w.write_u32(diagnostics_.events_resolved);
        w.write_u32(diagnostics_.historical_resolved);
        w.write_u32(diagnostics_.hypothetical_resolved);
        w.write_u32(diagnostics_.military_obligations_invoked);
        w.write_u32(diagnostics_.independence_crises);
        w.write_i64(diagnostics_.total_tribute_transferred);

        for (std::size_t i = 0; i < nation_count_; ++i) {
            const NationPoliticsState& ns = states_[i];
            w.write_u8(static_cast<std::uint8_t>(ns.status));
            w.write_u8(ns.suzerain_nation);
            w.write_i32(ns.autonomy_pct);
            w.write_i32(ns.tribute_pct);
            w.write_i32(ns.independence_unrest_x10);
            w.write_u8(static_cast<std::uint8_t>(ns.military_obligation));
            w.write_i64(ns.last_daily_tribute_money);
            w.write_i64(ns.total_tribute_paid);
            w.write_u16(ns.obligations_honored);
            w.write_u16(ns.obligations_refused);
            w.write_i32(ns.unrest_days_critical);
            w.write_bool(ns.revolt_pending);
            w.write_bool(ns.independence_achieved);
            w.write_i32(base_tax_applied_[i]);
        }

        for (std::size_t i = 0; i < fired_mask_.size(); ++i) {
            w.write_u8(fired_mask_[i]);
            w.write_u8(outcome_choice_[i]);
        }

        w.write_u32(static_cast<std::uint32_t>(pending_.size()));
        for (const PendingHistoricalEvent& p : pending_) {
            w.write_u16(static_cast<std::uint16_t>(p.event_id));
            w.write_u8(p.focus_nation);
            w.write_u8(p.secondary_nation);
            w.write_i64(p.trigger_time);
            w.write_i64(p.auto_resolve_time);
            w.write_bool(p.active);
            w.write_str(std::string(p.dynamic_title));
            w.write_str(std::string(p.dynamic_summary));
        }

        w.write_u32(static_cast<std::uint32_t>(log_count_));
        for (std::size_t i = 0; i < log_count_; ++i) {
            const std::size_t idx = (log_head_ + kMaxHistoricalLogEntries - log_count_ + i) % kMaxHistoricalLogEntries;
            const HistoricalLogRecord& rec = log_[idx];
            w.write_u16(static_cast<std::uint16_t>(rec.event_id));
            w.write_u8(static_cast<std::uint8_t>(rec.origin));
            w.write_i64(rec.world_time);
            w.write_i32(rec.date.year);
            w.write_i32(rec.date.month);
            w.write_i32(rec.date.day);
            w.write_u8(rec.focus_nation);
            w.write_u8(rec.chosen_option);
            w.write_bool(rec.resolved_by_player);
            w.write_str(std::string(rec.title));
            w.write_str(std::string(rec.source_short));
            w.write_str(std::string(rec.effect_summary));
        }

        return true;
    } catch (...) {
        return false;
    }
}

bool HistoricalPoliticsSystem::import_binary(const std::uint8_t* data, std::size_t size) noexcept {
    if (data == nullptr || size < 16U) return false;
    try {
        persistence::BinaryReader r(data, size);
        std::uint32_t magic = 0U, schema = 0U, ncount = 0U;
        if (!r.read_u32(magic) || !r.read_u32(schema) || magic != 0x31534948U || schema != 1U) {
            return false;
        }
        bool is_rw = false;
        std::uint8_t pn = 0U;
        std::int32_t dc = 0;
        HistoricalPoliticsDiagnostics d{};
        if (!r.read_bool(is_rw) || !r.read_u8(pn) || !r.read_u32(ncount) || ncount > kMaxPoliticalNations ||
            !r.read_i32(dc) || !r.read_i32(d.european_tension) ||
            !r.read_u32(d.events_triggered) || !r.read_u32(d.events_resolved) ||
            !r.read_u32(d.historical_resolved) || !r.read_u32(d.hypothetical_resolved) ||
            !r.read_u32(d.military_obligations_invoked) || !r.read_u32(d.independence_crises) ||
            !r.read_i64(d.total_tribute_transferred)) {
            return false;
        }

        std::array<NationPoliticsState, kMaxPoliticalNations> st = {};
        std::array<std::int32_t, kMaxPoliticalNations> bt = {};
        for (std::size_t i = 0; i < ncount; ++i) {
            NationPoliticsState& ns = st[i];
            std::uint8_t st_u8 = 0U, mo_u8 = 0U;
            if (!r.read_u8(st_u8) || !r.read_u8(ns.suzerain_nation) ||
                !r.read_i32(ns.autonomy_pct) || !r.read_i32(ns.tribute_pct) ||
                !r.read_i32(ns.independence_unrest_x10) || !r.read_u8(mo_u8) ||
                !r.read_i64(ns.last_daily_tribute_money) || !r.read_i64(ns.total_tribute_paid) ||
                !r.read_u16(ns.obligations_honored) || !r.read_u16(ns.obligations_refused) ||
                !r.read_i32(ns.unrest_days_critical) || !r.read_bool(ns.revolt_pending) ||
                !r.read_bool(ns.independence_achieved) || !r.read_i32(bt[i])) {
                return false;
            }
            ns.status = (st_u8 <= static_cast<std::uint8_t>(ai::PoliticalStatus1908::Republic))
                            ? static_cast<ai::PoliticalStatus1908>(st_u8)
                            : ai::PoliticalStatus1908::Monarchy;
            ns.military_obligation = (mo_u8 <= static_cast<std::uint8_t>(MilitaryObligation::Mandatory))
                                         ? static_cast<MilitaryObligation>(mo_u8)
                                         : MilitaryObligation::None;
        }

        std::array<std::uint8_t, 256> fm = {};
        std::array<std::uint8_t, 256> oc = {};
        for (std::size_t i = 0; i < fm.size(); ++i) {
            if (!r.read_u8(fm[i]) || !r.read_u8(oc[i])) return false;
        }

        std::uint32_t pcnt = 0U;
        if (!r.read_u32(pcnt) || pcnt > kMaxPendingHistoricalEvents) return false;
        std::vector<PendingHistoricalEvent> pvec;
        pvec.reserve(pcnt);
        for (std::uint32_t i = 0; i < pcnt; ++i) {
            PendingHistoricalEvent p;
            std::uint16_t eid = 0U;
            std::string dt, ds;
            if (!r.read_u16(eid) || !r.read_u8(p.focus_nation) || !r.read_u8(p.secondary_nation) ||
                !r.read_i64(p.trigger_time) || !r.read_i64(p.auto_resolve_time) ||
                !r.read_bool(p.active) || !r.read_str(dt, 128U) || !r.read_str(ds, 256U)) {
                return false;
            }
            p.event_id = static_cast<HistoricalEventId>(eid);
            copy_cstr(p.dynamic_title, sizeof(p.dynamic_title), dt.c_str());
            copy_cstr(p.dynamic_summary, sizeof(p.dynamic_summary), ds.c_str());
            pvec.push_back(p);
        }

        std::uint32_t lcnt = 0U;
        if (!r.read_u32(lcnt) || lcnt > kMaxHistoricalLogEntries) return false;
        std::array<HistoricalLogRecord, kMaxHistoricalLogEntries> lbuf = {};
        for (std::size_t i = 0; i < lcnt; ++i) {
            HistoricalLogRecord& rec = lbuf[i];
            std::uint16_t eid = 0U;
            std::uint8_t org = 0U;
            std::string ti, src, fx;
            if (!r.read_u16(eid) || !r.read_u8(org) || !r.read_i64(rec.world_time) ||
                !r.read_i32(rec.date.year) || !r.read_i32(rec.date.month) || !r.read_i32(rec.date.day) ||
                !r.read_u8(rec.focus_nation) || !r.read_u8(rec.chosen_option) ||
                !r.read_bool(rec.resolved_by_player) || !r.read_str(ti, 128U) ||
                !r.read_str(src, 128U) || !r.read_str(fx, 256U)) {
                return false;
            }
            rec.event_id = static_cast<HistoricalEventId>(eid);
            rec.origin = (org == static_cast<std::uint8_t>(EventOrigin::Hypothetical))
                             ? EventOrigin::Hypothetical
                             : EventOrigin::HistoricalDocumented;
            copy_cstr(rec.title, sizeof(rec.title), ti.c_str());
            copy_cstr(rec.source_short, sizeof(rec.source_short), src.c_str());
            copy_cstr(rec.effect_summary, sizeof(rec.effect_summary), fx.c_str());
        }

        is_real_world_1908_ = is_rw;
        player_nation_id_ = pn;
        nation_count_ = ncount;
        day_counter_ = dc;
        states_ = st;
        base_tax_applied_ = bt;
        fired_mask_ = fm;
        outcome_choice_ = oc;
        pending_ = std::move(pvec);
        log_ = lbuf;
        log_count_ = lcnt;
        log_head_ = lcnt % kMaxHistoricalLogEntries;
        diagnostics_ = d;
        for (std::size_t i = 0; i < nation_count_; ++i) {
            sync_political_meta_to_diplomacy(static_cast<std::uint8_t>(i));
        }
        diagnostics_.checksum = compute_checksum();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace engine::politics
