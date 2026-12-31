#ifndef ENGINE_LOCALIZATION_LOCALIZATION_HPP
#define ENGINE_LOCALIZATION_LOCALIZATION_HPP

#include <cstdint>

namespace engine::localization {

/// Idiomas soportados. Actualmente solo español está implementado; la
/// estructura permite añadir otros idiomas en el futuro sin cambiar la lógica.
enum class Locale : std::uint8_t {
    Spanish = 0
};

/// Identificadores de cadenas visibles en interfaz, errores, advertencias y
/// herramientas técnicas. Todos los textos devueltos están en español.
enum class StringId : std::uint16_t {
    AppTitle = 0,
    ResFood,
    ResGrain,
    ResFish,
    ResWood,
    ResIron,
    ResCoal,
    ResOil,
    ResGas,
    ResMoney,
    UnitTon,
    UnitBarrel,
    UnitCubicMeter,
    UnitCurrency,
    LabelCoast,
    LabelInland,
    LabelPaused,
    LabelLive,
    LabelDate,
    LabelNextEvents,
    LabelNoPending,
    LabelEconomy,
    LabelSimulation,
    LabelHistory,
    LabelDiagnostics,
    LabelResources,
    LabelStock,
    LabelProduction,
    LabelConsumption,
    LabelNet,
    LabelIncome,
    LabelExpenses,
    LabelBalance,
    LabelShortage,
    LabelNoShortage,
    LabelProvinces,
    LabelSeed,
    LabelClickHint,
    ErrEconomyInvalidWorld,
    ErrEconomyDuplicateEvent,
    ErrEconomyOverflow,
    WarnShortageDetected,
    EventEconomyCycle,
    Count
};

/// Devuelve el idioma activo (por defecto, español).
Locale active_locale() noexcept;

/// Selecciona el idioma activo (en esta fase solo se implementa español).
void set_locale(Locale locale) noexcept;

/// Devuelve la cadena traducida en español para el identificador indicado.
const char* tr(StringId id) noexcept;

} // namespace engine::localization

#endif // ENGINE_LOCALIZATION_LOCALIZATION_HPP
