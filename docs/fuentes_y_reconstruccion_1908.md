# Fuentes históricas, reconstrucción y clasificación de calidad (Escenario 1908)

Este documento describe la procedencia, los métodos de reconstrucción y las limitaciones del paquete geográfico **`data/europa_1908.ifgeo`** (formato binario `IFGEO002`, CRC32 `0xB8F5410B`, 0.71 MB). Para el registro detallado de las separaciones de exclaves, reasignaciones y fusiones de micro-fragmentos aplicadas sobre este paquete, véase **`docs/unificacion_y_separacion_territorios_1908.md`**.

## 1. Fecha inicial y ámbito geográfico

- **Escenario base:** Escenario histórico de 1914 (`code = HIST_1914_START_1908`).
- **Fecha inicial de la simulación:** `1908-01-01 00:00:00`.
- **Ámbito geográfico:** Europa, Norte de África, Anatolia y Levante (`lon: -11.5° a 48.5°`, `lat: 25.0° a 68.0°`), más **9 territorios de contexto inhabilitados** (`África sahariana y sudanesa`, `Sudán Anglo-Egipcio`, `Fezán meridional`, `Yemen y Adén`, `Arabia central y Golfo`, `Persia`, `Afganistán y Asia Central`, `India británica`, `Rusia asiática`) para cerrar las fronteras terrestres y marítimas fuera del teatro jugable.
- **Niveles representados:** Exclusivamente Nivel 1 (entidades políticas/territoriales de 1908) y Nivel 2 (primer nivel administrativo interno o regiones auxiliares equivalentes).

## 2. Resumen cuantitativo

| Categoría de calidad | Nivel 1 (entidades/fronteras) | Nivel 2 (divisiones internas) | Total |
|---|---:|---:|---:|
| Histórica verificada | 0 | 43 | 43 |
| Histórica reconstruida | 30 | 5 | 35 |
| Auxiliar adaptada | 0 | 70 | 70 |
| Auxiliar aproximada | 0 | 23 | 23 |
| Pendiente de verificar | 0 | 5 | 5 |
| **Total** | **30** | **146** | **176** |

- **Provincias Nivel 2 históricas (no auxiliares):** 48
- **Provincias Nivel 2 auxiliares (base moderna recortada a 1908):** 98
- **Ciudades / capitales:** 101
- **Ríos principales:** 26
- **Marcadores de recursos estratégicos indicativos:** 24

## 3. Fuentes utilizadas

### SRC_OHM_1908 — OpenHistoricalMap — Relaciones admin_level=4 (1908-01-01)
- **Institución / autor:** OpenHistoricalMap (OHM)
- **URL:** https://www.openhistoricalmap.org/
- **Fecha / versión:** 2025 (corte temporal 1908-01-01) (acceso: 2026-12-26)
- **Licencia:** CC0 1.0 (Dominio Público)
- **Cobertura:** Imperio alemán, Imperio austrohúngaro, Táurida, Chernígov, Kosovo, Archipélago Egeo, Gran Bretaña
- **Método:** Ensamblado topológico de vías de relaciones Overpass vigentes el 1908-01-01 y simplificación Douglas-Peucker (0,045°).
- **Datos modernos empleados:** Ninguno (geometría histórica directa de OHM).
- **Nivel de confianza:** Alta (fuente histórica directa colaborativa)
- **Limitaciones:** Cartografía histórica colaborativa abierta; cobertura parcial fuera de Europa Central. No equivale a un levantamiento catastral oficial de 1908.

### SRC_HB_1900_1914 — Historical Basemaps (world_1900 / world_1914)
- **Institución / autor:** André Ourednik (aourednik/historical-basemaps)
- **URL:** https://github.com/aourednik/historical-basemaps
- **Fecha / versión:** 2024 (cortes 1900 y 1914) (acceso: 2026-12-26)
- **Licencia:** GPL-3.0
- **Cobertura:** Europa, Norte de África, Anatolia y Levante (fronteras nacionales y entidades dependientes)
- **Método:** Selección combinada de world_1900 (base pre-guerras balcánicas/italoturca), extracción de Chipre y Creta del polígono otomano, e incorporación de Noruega/Suecia/Finlandia de world_1914.
- **Datos modernos empleados:** Ninguno directo en las capas nacionales; simplificado a 0,025°.
- **Nivel de confianza:** Media-Alta (reconstrucción histórica de síntesis)
- **Limitaciones:** Síntesis histórica de resolución media (~1:50m). Se usa el corte de 1900 para evitar las alteraciones de 1911-1913 (Libia, Balcanes, Albania) y solo Noruega, Suecia y Finlandia del corte de 1914 (disolución de 1905). No sustituye tratados ni mapas oficiales a gran escala.

### SRC_NE_10M_ADM1 — Natural Earth 1:10m Admin 1 — States, Provinces
- **Institución / autor:** Natural Earth / NACIS
- **URL:** https://www.naturalearthdata.com/
- **Fecha / versión:** v5.1.2 (acceso: 2026-12-26)
- **Licencia:** Dominio Público (CC0)
- **Cobertura:** Cobertura completa del teatro para rellenar divisiones internas sin polígono OHM 1908
- **Método:** Agrupación de unidades modernas en regiones auxiliares mediante pertenencia por centroide al país de 1908 y recorte estricto en tiempo de proyección (geo_projector.cpp) con relleno BFS del mismo país.
- **Datos modernos empleados:** Natural Earth 1:10m Admin-1 (adaptado y recortado a fronteras de 1908).
- **Nivel de confianza:** Baja-Media (auxiliar adaptada/aproximada)
- **Limitaciones:** DATO MODERNO: refleja subdivisiones administrativas contemporáneas. NO representa fronteras provinciales históricas exactas de 1908; se agrupa y recorta estrictamente contra la máscara nacional de 1908.

### SRC_NE_50M_CTX — Natural Earth 1:50m Places & Rivers
- **Institución / autor:** Natural Earth / NACIS
- **URL:** https://www.naturalearthdata.com/
- **Fecha / versión:** v5.1.2 (acceso: 2026-12-26)
- **Licencia:** Dominio Público (CC0)
- **Cobertura:** Capitales, ciudades principales e hidrografía del teatro europeo-mediterráneo
- **Método:** Filtrado geográfico dentro del teatro de 1908, adaptación toponímica histórica (p. ej. Constantinopla, San Petersburgo, Christiania) y simplificación fluvial.
- **Datos modernos empleados:** Natural Earth 1:50m Places y Rivers.
- **Nivel de confianza:** Media (referencia geográfica general)
- **Limitaciones:** Las poblaciones reflejan estimaciones modernas de Natural Earth únicamente como indicador relativo y no censos oficiales de 1908; los topónimos de capitales históricas clave han sido adaptados al español de época.

### SRC_HIST_NOTES_1908 — Síntesis documental histórica de estatus político (enero de 1908)
- **Institución / autor:** Compilación documental interna IRON FRONT
- **URL:** https://es.wikipedia.org/wiki/Anexo:Cronolog%C3%ADa_de_1908
- **Fecha / versión:** Referencias históricas 1878-1908 (acceso: 2026-12-26)
- **Licencia:** Documentación interna de referencia
- **Cobertura:** Estatus de Bosnia-Herzegovina, Bulgaria, Finlandia, Creta, Chipre, Egipto, Argelia, Túnez, Marruecos y Malta
- **Método:** Verificación cronológica al 1 de enero de 1908 (antes de la anexión de Bosnia en octubre de 1908, la independencia búlgara de octubre de 1908, la guerra italoturca de 1911 y los protectorados de Marruecos de 1912).
- **Datos modernos empleados:** Ninguno.
- **Nivel de confianza:** Alta para estatus político / Indicativa para cifras agregadas
- **Limitaciones:** Los valores de población, PIB y recursos marcados como indicativos son órdenes de magnitud agregados para equilibrio del motor económico y no censos estadísticos primarios de 1908.

## 4. Entidades de Nivel 1 incluidas (1 de enero de 1908)

| ID | Entidad | Estatus político | Soberanía / suzeranía | Calidad | Nota |
|---:|---|---|---|---|---|
| 0 | Imperio alemán | Imperio federal | Independiente | Histórica reconstruida | Fronteras de 1908 (incluye Alsacia-Lorena, Posen, Prusia Oriental/Occidental, Silesia y Schleswig-Holstein). |
| 1 | Imperio austrohúngaro | Imperio dual | Independiente | Histórica reconstruida | Monarquía dual de Austria-Hungría (Cisleitania y Transleitania). Sin Bosnia-Herzegovina formalmente anexada aún. |
| 2 | Imperio ruso | Imperio | Independiente | Histórica reconstruida | Sector europeo y caucásico del Imperio ruso (incluye Polonia del Congreso, Báltico, Ucrania, Bielorrusia, Besarabia y Cáucaso). |
| 3 | Imperio otomano | Imperio | Independiente | Histórica reconstruida | Situación de enero de 1908: conserva Rumelia (Albania, Kosovo, Macedonia, Tracia), Anatolia, Levante y Tripolitania/Cirenaica. |
| 4 | República francesa | República | Independiente | Histórica reconstruida | Francia metropolitana (sin Alsacia-Lorena). |
| 5 | Reino Unido | Monarquía | Independiente | Histórica reconstruida | Reino Unido de Gran Bretaña e Irlanda (incluye toda Irlanda en 1908). |
| 6 | Reino de Italia | Monarquía | Independiente | Histórica reconstruida | Italia en 1908 (sin Trentino, Tirol del Sur, Trieste, Istria, Dalmacia, Dodecaneso ni Libia). |
| 7 | Reino de España | Monarquía | Independiente | Histórica reconstruida | España peninsular e islas Baleares (recortado al teatro europeo-mediterráneo). |
| 8 | Reino de Portugal | Monarquía | Independiente | Histórica reconstruida | Reino de Portugal continental (monarquía hasta 1910). |
| 9 | Reino de Bélgica | Monarquía | Independiente | Histórica reconstruida | Bélgica en 1908. |
| 10 | Países Bajos | Monarquía | Independiente | Histórica reconstruida | Reino de los Países Bajos en 1908. |
| 11 | Luxemburgo | Gran Ducado | Independiente | Histórica reconstruida | Gran Ducado soberano de Luxemburgo. |
| 12 | Suiza | Confederación | Independiente | Histórica reconstruida | Confederación Suiza neutral. |
| 13 | Reino de Dinamarca | Monarquía | Independiente | Histórica reconstruida | Dinamarca antes del plebiscito de Schleswig de 1920. |
| 14 | Reino de Noruega | Monarquía | Independiente | Histórica reconstruida | Reino independiente desde la disolución de la unión con Suecia en 1905 (polígono de world_1914). |
| 15 | Reino de Suecia | Monarquía | Independiente | Histórica reconstruida | Reino separado de Noruega desde 1905 (polígono de world_1914). |
| 16 | Gran Ducado de Finlandia | Gran Ducado autónomo | Imperio ruso | Histórica reconstruida | Entidad autónoma dentro del Imperio ruso (polígono de world_1914). |
| 17 | Reino de Serbia | Monarquía | Independiente | Histórica reconstruida | Fronteras anteriores a las guerras balcánicas de 1912-1913. |
| 18 | Reino de Rumanía | Monarquía | Independiente | Histórica reconstruida | Fronteras anteriores a 1913 (sin Transilvania, Bucovina, Besarabia ni Dobruja meridional). |
| 19 | Principado de Montenegro | Principado | Independiente | Histórica reconstruida | Principado hasta 1910; fronteras previas a las guerras balcánicas. |
| 20 | Reino de Grecia | Monarquía | Independiente | Histórica reconstruida | Fronteras previas a 1912 (sin Macedonia griega, Epiro septentrional, Tracia occidental ni Creta). |
| 21 | Principado de Bulgaria | Principado autónomo | Imperio otomano | Histórica reconstruida | Principado autónomo tributario en enero de 1908 (declaración de independencia: octubre de 1908). |
| 22 | Bosnia y Herzegovina | Territorio ocupado | Imperio otomano (ocup. austrohúngara) | Histórica reconstruida | Bajo ocupación/administración austrohúngara desde 1878; la anexión formal ocurrió en octubre de 1908. |
| 23 | Argelia francesa | Colonia / Departamentos | República francesa | Histórica reconstruida | Argelia bajo soberanía y administración francesa. |
| 24 | Protectorado de Túnez | Protectorado | República francesa | Histórica reconstruida | Protectorado francés desde el Tratado de El Bardo (1881). |
| 25 | Sultanato de Marruecos | Monarquía independiente | Independiente | Histórica reconstruida | Sultanato independiente en enero de 1908 (los protectorados francés y español se establecieron en 1912). |
| 26 | Jedivato de Egipto | Territorio ocupado | Imperio otomano (ocup. británica) | Histórica reconstruida | Jedivato otomano bajo ocupación militar y administración británica desde 1882. |
| 27 | Chipre | Territorio administrado | Imperio otomano (adm. británica) | Histórica reconstruida | Isla otomana cedida en administración a Gran Bretaña en 1878 (separada del polígono otomano de world_1900). |
| 28 | Estado de Creta | Estado autónomo | Imperio otomano (autónomo desde 1898) | Histórica reconstruida | Estado autónomo bajo soberanía otomana nominal desde 1898 (separado de world_1900). |
| 29 | Malta | Colonia | Reino Unido | Histórica reconstruida | Colonia británica de la Corona en el Mediterráneo. |

## 5. División interna de Nivel 2: históricas vs auxiliares

- **Histórica verificada (OHM 1908-01-01):** Estados y provincias prusianas del Imperio alemán, tierras de la Corona/Hungría/Croacia-Eslavonia del Imperio austrohúngaro, Táurida, Chernígov, Kosovo, Archipélago Egeo, Inglaterra y Gales, y Escocia.
- **Histórica reconstruida:** Entidades de bloque único (Luxemburgo, Montenegro, Chipre, Creta, Malta).
- **Auxiliar adaptada / Auxiliar aproximada / Pendiente de verificar:** Resto de territorios construidos mediante agrupación de **Natural Earth 1:10m Admin-1** estrictamente recortada contra la máscara nacional de 1908 dentro del motor (`engine/geo/geo_projector.cpp`) con inundación BFS del mismo país. **Estas fronteras internas NO son divisiones históricas exactas de 1908** y están marcadas explícitamente en el inspector del juego.

## 6. Limitaciones conocidas

- La cartografía de síntesis (`historical-basemaps` y `OpenHistoricalMap`) tiene resolución media y posibles simplificaciones costeras o fronterizas respecto a atlas oficiales impresos de 1908.
- Las regiones auxiliares de Francia, España, Italia, Rusia (fuera de Táurida/Chernígov), Imperio otomano (fuera de Kosovo/Egeo), Norte de África y Balcanes deben considerarse provisionales hasta disponer de vectorización histórica directa.
- Las cifras de población, PIB y recursos agregados son estimaciones indicativas destinadas a la simulación económica y no censos oficiales de 1908.
