# Sistema de Mapas Reales y Datos Geográficos (Alemania)

Este documento recoge las fuentes verificables, licencias, formatos binarios, cobertura temporal y limitaciones conocidas del módulo geográfico offline de IRON FRONT.

## 1. Fuentes de Datos Verificadas

### VG2500 Verwaltungsgebiete 1:2.500.000
- **Institución:** Bundesamt für Kartographie und Geodäsie (BKG)
- **URL:** https://daten.gdz.bkg.bund.de/produkte/vg/vg2500/aktuell/
- **Publicación / Referencia:** 2026-01-01 (consulta: 2026-12-26)
- **Cobertura:** Alemania (país, 16 Estados federados, 19 Regierungsbezirke, 401 Kreise)
- **Nivel de detalle:** Escala generalizada 1:2.500.000 (NUTS-0 a LAU/Kreise)
- **Licencia:** dl-de/by-2-0 (© GeoBasis-DE / BKG 2026)
- **Limitaciones:** Generalización cartográfica 1:2,5M (~0,5-1 km). Excluye zonas marítimas (GF=8) para representar tierra firme.

### VG250-EW Verwaltungsgebiete mit Einwohnerzahlen (Destatis)
- **Institución:** BKG / Statistische Ämter des Bundes und der Länder
- **URL:** https://daten.gdz.bkg.bund.de/produkte/vg/vg250-ew_ebenen_1231/aktuell/
- **Publicación / Referencia:** 2025-12-31 (consulta: 2026-12-26)
- **Cobertura:** Alemania (población oficial EWZ y superficie catastral KFL en km²)
- **Nivel de detalle:** Estatal (Länder), distrital (Kreise) y municipal (Gemeinden)
- **Licencia:** dl-de/by-2-0 (© GeoBasis-DE / BKG / Destatis)
- **Limitaciones:** Fecha de referencia 2025-12-31. Para Hanau (06415, distrito independiente desde 2026-01-01) se usa su cifra municipal 2025-12-31 (98.582 hab., 76,28 km²) restada de Main-Kinzig-Kreis (06435).

### Eurostat Estadísticas Regionales NUTS-1/2/3 (PIB, VAB, Uso del Suelo)
- **Institución:** Eurostat (Oficina Estadística de la Unión Europea)
- **URL:** https://ec.europa.eu/eurostat/api/dissemination/statistics/1.0/data/
- **Publicación / Referencia:** 2024 (series 2018-2023) (consulta: 2026-12-26)
- **Cobertura:** 16 Länder (NUTS-1) y 401 Kreise (NUTS-3)
- **Nivel de detalle:** NUTS-1 (uso del suelo 2018, PIB 2023) y NUTS-3 (PIB y VAB A / B-E 2022)
- **Licencia:** CC BY 4.0 (© Unión Europea / Eurostat)
- **Limitaciones:** Uso del suelo (bosque/cultivo/urbano LUCAS 2018) disponible a nivel NUTS-1/NUTS-2 y marcado como Desconocido en los 401 distritos para no inventar extrapolaciones.

### BGR GK2000 Lagerstätten, BSK1000 y Rohstoffsituation 2024
- **Institución:** Bundesanstalt für Geowissenschaften und Rohstoffe (BGR)
- **URL:** https://services.bgr.de/arcgis/rest/services/
- **Publicación / Referencia:** 2024-2026 (consulta: 2026-12-26)
- **Cobertura:** Yacimientos minerales, minas activas/históricas y distritos energéticos de Alemania
- **Nivel de detalle:** Puntos georreferenciados 1:1M-1:2M y totales anuales nacionales 2023-2024
- **Licencia:** dl-de/by-2-0 (© BGR Hannover 2026)
- **Limitaciones:** Distingue estrictamente depósitos conocidos e históricos (p. ej., hulla cerrada en 2018 y mineral de hierro sin extracción activa) de producción anual activa (lignito ~92 Mt, petróleo ~1,6 Mt, gas ~4,7 Mrd. m³, potasa/sal). Cifras de producción anual por distrito sin desagregación oficial se marcan sin valor numérico.

### Natural Earth 1:10m Vector (Ciudades, Ríos y Países Limítrofes)
- **Institución:** Natural Earth
- **URL:** https://www.naturalearthdata.com/
- **Publicación / Referencia:** v5.1.2 (2022-2024) (consulta: 2026-12-26)
- **Cobertura:** Europa Central (países vecinos, principales ríos navegables y núcleos urbanos)
- **Nivel de detalle:** Escala 1:10.000.000
- **Licencia:** Dominio Público (CC0)
- **Limitaciones:** Contornos simplificados para contexto regional; poblaciones urbanas modernas armonizadas con VG250-EW donde aplica.

### OpenHistoricalMap (Fronteras Históricas 1914, 1936 y 1989)
- **Institución:** OpenHistoricalMap Contributors
- **URL:** https://www.openhistoricalmap.org/
- **Publicación / Referencia:** 2026 (consulta Overpass) (consulta: 2026-12-26)
- **Cobertura:** Deutsches Reich (1914 y 1936) y RFA/RDA (1989)
- **Nivel de detalle:** Fronteras estatales históricas (nivel nacional / dos Estados en 1989)
- **Licencia:** CC0 1.0 Dominio Público
- **Limitaciones:** Sin cobertura completa de los 401 distritos o todos los estados internos de 1914/1936 en CC0; por ello dichos escenarios muestran exclusivamente el nivel estatal verificable y marcan estadísticas ausentes como Desconocido.

### Statistik des Deutschen Reichs, Band 240 (Censo del 1 de diciembre de 1910)
- **Institución:** Kaiserliches Statistisches Amt (Archivo histórico oficial)
- **URL:** https://www.destatis.de/
- **Publicación / Referencia:** 1915 (censo 1910-12-01) (consulta: 2026-12-26)
- **Cobertura:** Imperio Alemán completo (64.903.423 hab., 540.858 km²)
- **Nivel de detalle:** Total nacional del Imperio Alemán
- **Licencia:** Dominio Público
- **Limitaciones:** Corresponde al último censo de paz previo a 1914; los desgloses económicos modernos (PIB EUR / uso del suelo 2018) no existen para 1914 y permanecen como Desconocido.

## 2. Formato Binario Offline (`IFGEO001`)

- **Archivo generado:** `data/germany.ifgeo` (765,766 bytes, CRC32 `0x9E800390`).
- **Ejecución 100% sin conexión:** El motor C++ carga únicamente el archivo binario local empaquetado con la aplicación, sin peticiones web externas en tiempo de ejecución.
- **Doble geometría:** Cada entidad almacena su geometría original de referencia y su geometría simplificada por Douglas-Peucker para rasterizado rápido en hardware de bajos recursos.
- **Conversión económica parametrizable:** Las estadísticas reales (habitantes, km², PIB, VAB y masa forestal/agrícola) se mantienen intactas e independientes de los multiplicadores configurables del `EconomySystem`.
