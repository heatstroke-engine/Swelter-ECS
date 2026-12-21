# Decisiones de diseño — HeatStroke ECS

Registro de las decisiones de diseño importantes del ECS: qué se decidió, por qué, qué alternativas se descartaron y qué consecuencias tiene. El diario (`log/diary/log.md`) cuenta el día a día; este documento recoge solo las decisiones que condicionan la arquitectura, para poder justificarlas en la memoria.

El ECS de arquetipos (fase 2 en adelante) se diseña desde cero: **las decisiones del ECS dummy (fase 1) no se heredan**. Se conservan como histórico y como punto de partida de la comparación.

**Criterio general:** al ser un proyecto académico, en algunos casos se elige la opción más sencilla, siempre que no comprometa la fase 3 (multihilo). Las alternativas más elaboradas quedan anotadas como mejoras futuras.

**Estados:** `Abierta` (pendiente de decidir) · `Aceptada` · `Sustituida por D-XX` (se mantiene para ver la evolución) · `Histórico` (ECS dummy).

Formato de cada decisión:

```
### D-XX — Título
- **Estado / Fase / Fecha:**
- **Contexto:** el problema y las restricciones.
- **Opciones:** alternativas consideradas, con pros y contras.
- **Decisión:** lo elegido y por qué.
- **Consecuencias:** lo que implica, incluido lo malo. Datos de benchmarks si los hay.
```

## Índice

| ID | Decisión | Fase | Estado |
|---|---|---|---|
| H-01 | Herramientas: C++23 y CMake | 0 | Histórico |
| H-02 | Componentes y tags en una lista cerrada en compilación (`Typelist`) | 1 | Histórico |
| H-03 | Almacenamiento: un slotmap por componente | 1 | Histórico |
| H-04 | La API pública trabaja con keys | 1 | Histórico |
| H-05 | Cachés de entidades por firma de sistema | 1 | Histórico |
| D-01 | Metodología de benchmarks y comparación con EnTT | 1–3 | Aceptada |
| D-02 | Modelo de almacenamiento: arquetipos | 2 | Aceptada |
| D-03 | Registro de componentes: tipos de C++ abiertos con ID en ejecución | 2 | Aceptada |
| D-04 | Identificación de arquetipos: lista ordenada de IDs + bitset | 2 | Aceptada |
| D-05 | Almacenamiento de un arquetipo: chunks de tamaño fijo con layout SoA | 2 | Aceptada |
| D-06 | Tags: forman parte del arquetipo | 2 | Aceptada |
| D-07 | Transiciones entre arquetipos: grafo con aristas cacheadas | 2 | Aceptada |
| D-08 | Queries: caché de arquetipos con actualización incremental | 2 | Aceptada |
| D-09 | Cambios estructurales diferidos: command buffers explícitos | 2 | Aceptada |
| D-10 | Paralelismo: job system y planificación de sistemas | 3 | Aceptada |
| D-11 | IDs de entidad y tabla de ubicaciones paginada | 2 | Aceptada |
| D-12 | Errores: sin excepciones, aserciones en debug y `noexcept` solo donde aporta | 2 | Aceptada |
| D-13 | Sistemas: callables con sus términos en un `Schedule` | 2 | Aceptada |
| D-14 | Singletons: almacén en el `World` y declarados en los términos del sistema | 2 | Aceptada |
| D-15 | `JobSystem`: un pool por proceso con ciclo de vida gestionado por el `World` | 3 | Aceptada |

---

## Histórico — ECS dummy (fases 0 y 1)

Resumen de lo que se hizo en el ECS dummy. No condiciona el ECS de arquetipos; sirve para explicar de dónde se parte y qué problemas motivan el nuevo diseño.

### H-01 — Herramientas: C++23 y CMake
C++23 sin extensiones y CMake con presets (`debug` / `release`). Dependencias externas (Google Benchmark, EnTT) con `FetchContent` y versión fijada.

### H-02 — Componentes y tags en una lista cerrada en compilación (`Typelist`)
`EntityManager<CMPS, TAGS, Capacity>` recibe las listas de tipos; cada tipo tiene un índice y un bit de máscara en compilación. Sin coste en ejecución para identificar tipos, pero todos los componentes deben listarse en el tipo del mundo.

### H-03 — Almacenamiento: un slotmap por componente
Una tupla de slotmaps, uno por componente; la entidad guarda su máscara y la key de cada componente. Iterar varios componentes salta entre slotmaps (entidad → key → slotmap → dato): `ITERATETWOCMPS` es ~×8 más lento que EnTT, y `ITERATETWOCMPSHALF` tarda casi lo mismo que `TWOCMPS` recorriendo la mitad de entidades.

### H-04 — La API pública trabaja con keys
La API recibe keys con generación en lugar de referencias, que se invalidan si el storage crece o mueve datos. La key detecta además entidades destruidas.

### H-05 — Cachés de entidades por firma de sistema
Cada firma registrada guarda las entidades que la cumplen y se actualiza tras cada cambio estructural. Sacar una entidad de una caché es un `std::erase` lineal, así que los cambios estructurales son O(n²): con 100K entidades, `ADDREMOVECMPCACHED` es ×474 y `DESTROYENTITIESCACHED` ×365 más lento que EnTT.

---

## Transversal

### D-01 — Metodología de benchmarks y comparación con EnTT
- **Estado / Fase / Fecha:** Aceptada · Fases 1–3 · 2026-10
- **Contexto:** las decisiones deben poder justificarse con datos comparables entre versiones y frente a una referencia.
- **Decisión:**
  - Google Benchmark, siempre en release, 10 repeticiones, de 1K a 1M entidades. Los resultados se guardan en JSON con los datos de la máquina.
  - Si el test cambia la estructura del mundo, se reconstruye en pausa en cada iteración; si no, se construye una vez.
  - EnTT v4.0.0 como referencia, con los mismos tests y componentes. Un sistema con caché equivale a un *owning group*, y además se mide con *views*.
  - Comparar arquetipos con 1 hilo frente a EnTT (aporte del diseño) y arquetipos con N hilos frente a 1 hilo (aporte del paralelismo).
- **Consecuencias:** cada fase nueva ejecuta la misma batería para ver su evolución. Informes con `benchmark_to_latex.ps1` y `compare_benchmarks_to_latex.ps1`.
- **Implementación en el ECS de arquetipos (2026-12-10, #20):**
  - **Port de la batería del dummy:** los 19 tests, con los mismos componentes y tags que EnTT (`benchmarks.hpp`).
    - Un sistema es una struct que guarda su `Query`, construida en su constructor. Construir el sistema es registrarlo, el equivalente a crear el group de EnTT. Los términos de solo lectura son `const`, como en los groups.
    - El trabajo de una entidad está en un `static step()`, y todas las variantes lo llaman: `update()` con `each`, `updateChunk()` con `eachChunk` y la versión con `Schedule`. Así todas hacen exactamente el mismo trabajo y solo cambia la forma de recorrer.
    - El mundo va en un `std::optional<World>`, para reconstruirlo en pausa con `emplace()`. Los sistemas que apuntan a él se destruyen antes (`reset()`), porque una query no puede vivir más que su mundo.
    - `REGISTERSYSTEM` construye el mundo una sola vez: crear una query no cambia el mundo, y reconstruirlo en pausa en cada iteración (~30 ns) hacía que una repetición tardara horas, porque las pausas de Google Benchmark cuestan más que lo que se mide.
    - Los tests `CACHED` llegan a 1M, igual que en EnTT. Solo el dummy no podía, por su coste O(n²) (H-05).
  - **Tests nuevos:**
    - `CREATEWITH3CMPS` y `CREATEWITH5CMPS`: crear la entidad directamente en su arquetipo final, frente a `create` + `emplace` por componente en EnTT.
    - Variantes solo de Swelter, comparadas con su test base: `_CHUNK` (bucle a mano con `eachChunk`, para medir el coste de `each`) y `GAMESCENARIO_SCHEDULE` (el mismo frame ejecutado por un `Schedule`, para medir su coste).
  - **Herramientas:**
    - Presets `bench` (GCC), `bench-msvc` y `bench-clang`, que heredan de `release`, cada uno en su carpeta.
    - `build_and_run_benchmarks.ps1 -Ecs hsecs|entt -Compiler gcc|msvc|clang`. Carga el entorno de Visual Studio con `vswhere` y `vcvars64` cuando hace falta, y escribe `<fecha>_[compilador_]<ecs>_benchmark.json`.
    - `bench_main.hpp` guarda el compilador en el contexto del JSON.
    - Tareas de VS Code para cada combinación.
  - **Informe (`compare_benchmarks_to_latex.ps1`):**
    - tres columnas (dummy, Swelter y EnTT), con el dummy opcional;
    - tabla resumen con las razones Sw/Dummy y Sw/EnTT y gráfico de razones;
    - un gráfico de barras por test;
    - tablas detalladas por tamaño;
    - sección de variantes de Swelter;
    - el compilador de cada JSON.

    Google Benchmark escribe `NaN` e `Infinity`, que no son JSON válido: se cambian por `null` antes de leerlo.
  - **Resultados con GCC (1M entidades, fijado a un P-core, 2026-12-11), Swelter frente al dummy y a EnTT:**
    - Iteración: `ITERATESINGLECMP` ×0,006 / ×0,05, `ITERATETWOCMPS` ×0,09 / ×0,67, `ITERATETWOCMPSHALF` ×0,05 / ×0,67, `GAMESCENARIO` ×0,04 / ×0,41. La iteración contigua por arquetipos (D-02) es la mayor ganancia.
    - Registrar un sistema: 29 ns, frente a 4,9 ms en el dummy y 9,3 ms en EnTT. La query guarda arquetipos y no entidades, así que no depende de N (D-08).
    - Crear con bundles: `CREATE5CMPS` ×0,23 / ×0,30 y `CREATEWITH5CMPS` ×0,20 frente a EnTT: una sola mudanza (D-07).
    - Destruir con sistemas registrados: `DESTROYENTITIESCACHED` ×0,14 frente a EnTT. Las queries no se tocan.
    - **Donde pierde:** los cambios estructurales de un componente suelto (`ADDREMOVECMP` ×3,82 / ×3,40, `ERASECMP` ×1,92 / ×2,70). `GETCMP` queda empatado con EnTT con GCC (×1,01; sin afinidad salía ×1,19). Mover una fila de arquetipo copia todas sus columnas; en un sparse set solo se toca el pool de ese componente. Es el coste conocido de D-02, que mitigan los bundles (D-07) y los command buffers (D-09).
    - Variantes: `each` frente a `eachChunk` y `each` frente a `Schedule` quedan en ×0,98–1,03 con GCC. Ninguna de las dos capas cuesta nada.
  - **Cambios en el ECS durante la #20:** `restrict` en `each` (D-08) y columnas e `in_source` guardados en la arista del bundle (D-07).
  - **Sin hacer en esta issue.** Al cerrar la fase 2 (2026-12-12), lo que queda pasa a **pendientes de medición**: no bloquea la fase 3 y se retomará al terminarla si hay tiempo. Algunos, como el coste del `Schedule` con MSVC, conviene medirlos después de todos modos, porque el `Schedule` cambiará con el job system.
    - comparar tamaños de chunk de 16, 32 y 64 KB (D-05) — **hecho el 2026-12-11**, ver D-05;
    - el benchmark de *4K aliasing* (D-05), empezando por la sospecha de abajo: con 1M, MSVC y clang-cl son más lentos que GCC al iterar, también en EnTT, aunque Clang vectoriza como GCC y con 1K va casi a la par. **La sospecha resultó ser ruido** del CPU híbrido (ver más abajo): fijado a un P-core, Clang llega con 1M a lo mismo que GCC;
    - probar `--benchmark_enable_random_interleaving`;
    - el A/B de `in_source`;
    - averiguar por qué `GAMESCENARIO_SCHEDULE` es un 27–31 % más lento que `each` solo con MSVC (con GCC y Clang van iguales);
    - y por qué las variantes `_CHUNK` son ×1,4–1,9 más lentas que `each` con Clang (probablemente el bucle escrito a mano sin `restrict`, D-08).
- **Compiladores (2026-12-09, #20):** las mediciones oficiales se hacen con **GCC**, el mismo compilador que las del dummy. MSVC (preset `bench-msvc`) y Clang (clang-cl, preset `bench-clang`) se miden aparte, y cada uno se compara siempre con EnTT compilado con el mismo compilador: mezclar compiladores en una tabla no es una comparación válida. Con el mismo código, fijado a un P-core (2026-12-11) y frente a EnTT, Swelter gana con 1M en 14 de 21 tests con GCC, en 16 con MSVC y en 15 con Clang (lo mismo que sin afinidad). Las ventajas grandes (con 1M: `GAMESCENARIO` ×0,31–0,41, `ITERATETWOCMPS` ×0,41–0,67, `CREATE5CMPS` ×0,30–0,31, `CREATEWITH5CMPS` ×0,20–0,22, `DESTROYENTITIESCACHED` ×0,12–0,14) y las desventajas (`ADDREMOVECMP` ×2,1–3,4, `GETCMP` ×1,0–1,25) se repiten con los tres compiladores, así que son del diseño y no de un compilador. Cada JSON guarda su compilador (`AddCustomContext`) y el informe lo muestra.
- **Variación entre ejecuciones en los tests estructurales (2026-12-09, #20):** dentro de una ejecución el coeficiente de variación es bajo (< 2 %), pero entre dos ejecuciones completas del mismo binario un test estructural puede cambiar hasta ×2. Por ejemplo, GCC `DESTROYENTITIES` con 1M dio 11,5 ms en la ejecución completa y 6,0 ms aislado, con el asm de `World::destroy` idéntico. La hipótesis es que depende del estado que dejan los tests anteriores en el mismo proceso: el `ChunkPool` global, que reutiliza los chunks en orden LIFO, y el heap. Los tests de iteración no se ven afectados. **Consecuencia:** para medir el efecto de un cambio concreto se usa un A/B intercalado (cada test en su propio proceso, alternando las dos versiones), no la diferencia entre dos ejecuciones completas. Queda pendiente probar `--benchmark_enable_random_interleaving` de Google Benchmark para las ejecuciones completas.
- **CPU híbrido: los benchmarks se fijan a un P-core (2026-12-11):**
  - **Problema:** la máquina de medida es un i7-14700KF, con 8 P-cores con Hyper-Threading (CPUs lógicas 0–15) y 12 E-cores (16–27). Windows decide en qué núcleo corre cada proceso, y el mismo benchmark tarda entre ×1,7 y ×2 más en un E-core. Por ejemplo, `ITERATETWOCMPS` con 1K tarda 110 ns en un P-core y 202 ns en un E-core con GCC; con MSVC, 258 frente a 505 ns. Esto daba resultados bimodales: en un A/B sin afinidad, `GAMESCENARIO` con 1M alternaba entre ~270 y ~430 µs con el mismo ejecutable. Es probablemente una de las causas de la variación entre ejecuciones del punto anterior.
  - **Corrección de una sospecha:** con 1M, MSVC y clang-cl parecían más lentos que GCC al iterar, también en EnTT, y se atribuía a la plataforma de Microsoft (CRT, allocator). Fijado a un P-core, Clang llega a 285 µs en `ITERATETWOCMPS` con 1M, lo mismo que GCC: era ruido de los E-cores. Lo que sí se mantiene es la desventaja de MSVC por no vectorizar `PhysicsSystem` (258 ns frente a 110 con 1K, D-08).
  - **Decisión:**
    - **las mediciones de un cambio concreto se hacen con `scripts/ab_benchmarks.ps1`.** Es el A/B intercalado del punto anterior convertido en script: N ejecutables, el primero como referencia; cada test en su propio proceso; los ejecutables se alternan dentro de cada ronda; se toma la mediana de las repeticiones y luego la de las rondas. Lee los resultados del JSON de Google Benchmark y puede guardar un CSV con el valor de cada ronda;
    - **todos los procesos se fijan a la CPU lógica 2** (`-Affinity 0x4`, un P-core). Se evita la 0, que recibe más interrupciones. Basta con fijar el proceso del script: en Windows, un proceso hijo hereda la afinidad del padre.
  - **Resultado:** con 1K, las rondas pasan a ser casi idénticas (109, 108, 110 ns…). Con 1M sigue habiendo algo de variación entre rondas incluso en un P-core, porque la L3 y la memoria se comparten con el resto de la máquina: ahí las diferencias de menos de un 5 % se toman como tendencia, no como dato exacto.
  - **Consecuencia sobre lo ya medido:** las ejecuciones completas de la #20 (los tres compiladores) se hicieron sin afinidad. Sus tiempos de iteración con 1K coinciden con los de un P-core y las razones frente a EnTT se repiten con los tres compiladores, así que las conclusiones se mantienen. Pero algunos valores con 1M y de los tests estructurales pueden venir de un E-core. `build_and_run_benchmarks.ps1` también fija la afinidad (`-Affinity`, `0x4` por defecto), pero solo para la ejecución: la compilación sigue usando todos los núcleos. La máscara se guarda en el contexto del JSON (`--benchmark_context=affinity=0x4`).
  - **Repetición con afinidad (2026-12-11):** se repitieron las seis ejecuciones completas (3 compiladores × Swelter/EnTT) fijadas a la CPU 2; son las cifras definitivas. Frente a las de sin afinidad:
    - GCC y MSVC cambian menos de un 10 % en casi todo; los tests ganados son los mismos.
    - Con MSVC la dispersión entre repeticiones con 1M baja (cv de `ITERATETWOCMPS` del 8 % a < 1 %).
    - La ejecución de Swelter con Clang sin afinidad tuvo mala suerte en la iteración con 1M: fijada, `ITERATETWOCMPS` baja ×0,61 (×0,65 → ×0,41 frente a EnTT) y `GAMESCENARIO` ×0,69 (×0,46 → ×0,31). Dentro de esa ejecución el cv era bajo: el ruido es entre ejecuciones, no entre repeticiones, que es justo lo que la afinidad corrige.
    - `GETCMP` mejora con los tres compiladores (×1,19 → ×1,01 con GCC).
    - El 27–31 % de más de `GAMESCENARIO_SCHEDULE` con MSVC se mantiene con afinidad, así que no era ruido.

---

## Fase 2 — ECS de arquetipos (single thread)

### D-02 — Modelo de almacenamiento: arquetipos
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** objetivo del TFG y resultados del dummy (H-03, H-05). Caso de uso: un RTS 2D, con muchas entidades en pocas combinaciones de componentes que se recorren cada frame.
- **Opciones:** sparse sets (EnTT) frente a arquetipos (Unity DOTS, flecs, Bevy).
- **Decisión:** arquetipos. Las entidades con la misma combinación de componentes se guardan juntas y contiguas.
- **Consecuencias:** la iteración es contigua y se paraleliza bien, porque los bloques se reparten entre hilos. Añadir o quitar componentes es más caro, porque mueve la entidad de arquetipo; lo mitigan D-07 y D-09.

### D-03 — Registro de componentes: tipos de C++ abiertos con ID en ejecución
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** hay que decidir qué puede ser un componente y cómo se identifica.
- **Opciones:**
  - **A. Lista cerrada en compilación** (como el dummy): máxima información en compilación, pero el mundo debe conocer todos los componentes, los módulos no pueden añadir los suyos y añadir uno recompila todo.
  - **B. Tipos de C++ abiertos con ID asignado en ejecución** (EnTT, Bevy, Unity DOTS): cualquier `struct` es un componente sin listarlo antes; la primera vez que se usa recibe un ID de un contador.
  - **C. Componentes totalmente dinámicos** (flecs, Bevy `ComponentDescriptor`): tipos sin equivalente en C++, descritos por tamaño, alineación y funciones. Necesarios para scripting, editor, mods, relaciones al estilo flecs o tags creados en ejecución.
- **Decisión:** **B**. Cada tipo se describe internamente con un `ComponentInfo` (tamaño, alineación, funciones de mover y destruir) que C++ rellena automáticamente. C queda fuera del TFG; el `ComponentInfo` es la única puerta que se deja entreabierta.
- **Consecuencias:**
  - En un ECS de arquetipos el almacenamiento es type-erased con cualquier opción (las combinaciones de componentes se crean en ejecución), así que B no cuesta nada en iteración: la query resuelve los punteros a columna una vez por bloque y el bucle es tipado.
  - Los IDs de componente no son `constexpr` y no tienen un límite fijo, lo que descarta las máscaras de ancho fijo como identificador de arquetipo (D-04).
  - El registro de tipos tiene que ser seguro con varios hilos, o hacerse antes de que empiece el trabajo en paralelo (fase 3).

### D-04 — Identificación de arquetipos: lista ordenada de IDs + bitset
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** al crear una entidad o cambiar sus componentes hay que encontrar su arquetipo, y las queries tienen que saber qué arquetipos encajan con su firma. Con D-03 el número de tipos no está acotado.
- **Opciones:**
  - **Máscara de ancho fijo** (`uint64_t`): comparar, hacer hash y encajar queries es trivial, pero limita el número de componentes. Descartada por D-03.
  - **Lista ordenada de IDs** (flecs, Bevy, Unity): forma canónica (el mismo conjunto produce la misma lista sin importar el orden en que se añadieron los componentes), ocupa según los componentes del arquetipo y se puede hacer hash.
  - **Bitset dinámico**: encajar una query sigue siendo un AND, pero su tamaño depende del total de tipos registrados.
- **Decisión:** la **identidad** del arquetipo es la lista ordenada de IDs de componente. Cada arquetipo guarda además un **bitset auxiliar** con los mismos componentes, solo para encajar queries rápido (`(arch & query) == query`).
- **Consecuencias:**
  - La búsqueda de lista a arquetipo solo ocurre en el camino frío (combinaciones nuevas); iterar y acceder a componentes no la usa. La estructura de búsqueda se elegirá midiendo.
  - Como los IDs son un contador (pequeños y densos), el bitset es compacto.
  - Los arquetipos se guardan en un vector y se referencian por índice (`ArchetypeId`).
- **Implementación (2026-11-13, #16):**
  - **Camino frío: `std::unordered_map` con el bitset como clave.** El registro limita los tipos a `MAX_COMPONENTS` (256), así que el bitset tiene ancho fijo, es único para cada conjunto de IDs y la librería estándar ya sabe hacerle hash. Evita hacer hash de la lista y compararla. Solo se usa cuando no hay arista (D-07), así que no se ha medido; si un benchmark lo pidiera, se puede cambiar sin tocar el resto.
  - **El vector guarda `std::unique_ptr<Archetype>`**: un arquetipo no se puede copiar ni mover, y así su dirección no cambia cuando el vector crece mientras se crean arquetipos nuevos.
  - **El arquetipo raíz** (sin componentes) se crea con el mundo y siempre tiene el ID 0. Toda entidad sale de él.

### D-05 — Almacenamiento de un arquetipo: chunks de tamaño fijo con layout SoA
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** cómo se guardan las filas de un arquetipo. El diseño tiene que encajar con el job system de la fase 3.
- **Opciones:**
  - **Una columna creciente por componente** (flecs, Bevy): totalmente contiguo, sencillo y sin desperdicio en arquetipos pequeños; pero al crecer realoja y copia la columna entera (tirones de frame) y los punteros no son estables.
  - **Chunks de tamaño fijo** (Unity DOTS): bloques de memoria iguales con las columnas de un número fijo de filas.
- **Decisión:** **chunks de tamaño fijo**, 16 KB por defecto, por su encaje con el multihilo:
  - el chunk es la unidad natural de trabajo de un job;
  - crecer es añadir un chunk, sin realojar ni copiar (sin tirones);
  - la memoria no se mueve y el allocator es un pool de bloques iguales;
  - permite metadatos por chunk (por ejemplo, versiones para *change detection*).
- **Mitigación de riesgos (fragmentación y desperdicio):**
  - **Política de borrado b:** el hueco de una fila borrada lo tapa la **última fila del último chunk** del arquetipo. Todos los chunks están llenos menos el último: sin fragmentación interna y con un desperdicio máximo de un chunk por arquetipo.
  - **Pool global de chunks libres:** un chunk vacío vuelve al pool y lo reutiliza cualquier arquetipo. Al tener todos el mismo tamaño, no hay fragmentación externa.
  - **Peor caso acotado:** desperdicio ≤ número de arquetipos × tamaño de chunk (200 arquetipos × 16 KB ≈ 3,2 MB).
  - **Componentes muy grandes:** capacidad mínima de filas por chunk; si no se alcanza, ese arquetipo usa chunks mayores.
  - **Tamaño de chunk como parámetro** para comparar 16, 32 y 64 KB en los benchmarks. Medido el 2026-12-11: ver *Tamaño de chunk medido*, más abajo.
- **Consecuencias:**
  - La iteración es un bucle doble (chunks y filas). La query entrega **bloques** (punteros a columnas + número de filas), que es también lo que verá el job system.
  - Borrar una fila mueve la última fila del arquetipo, que puede estar en otro chunk, y obliga a actualizar la ubicación de la entidad movida.
  - Los arquetipos con muy pocas entidades desperdician casi un chunk entero; los multiplican sobre todo los tags que cambian a menudo (D-06).
  - **El pool y los registros (D-03) son estáticos locales de función**, construidos en el primer uso. Así no hay problema de orden de inicialización y funcionan igual en todos los compiladores: `constinit std::vector` no compila en MSVC Debug, porque el *iterator debugging* reserva memoria en el constructor. Como se destruyen en orden inverso al de construcción, un `World` estático o global creado antes del primer chunk se destruiría después que el pool. Hoy todos los `World` son locales; si hiciera falta, bastaría con que el constructor de `World` tocara el pool.
  - **Coste en MSVC de los estáticos locales (medido en la #20):** un `static` local con inicialización dinámica es *thread-safe* por el estándar. GCC lo comprueba con un byte de guarda, se inlinea y puede sacar la comprobación del bucle. MSVC, en cambio, lee en cada llamada una variable de TLS (`_Init_thread_epoch`) para comparar la época, y no inlineaba `CmpRegistry::typeId<T>()`. Por eso `getColumn<T>()`, con `typeId` más una búsqueda binaria en los IDs del arquetipo, costaba una llamada y un acceso a TLS por componente y por entidad en `create` y `add`. Se resolvió en D-07, guardando las columnas en la arista del bundle. Lo que queda (`get<T>()`, la comprobación del bitset en `add`) es un coste por llamada, no por componente del bundle.
- **Layout dentro del chunk:**
  - **Opciones:**
    - **AoS** (filas contiguas): acceder a una entidad toca una línea y mover una fila es copiar un bloque, pero al iterar se carga todo aunque el sistema use pocos componentes (`RenderSystem` aprovecharía 1 de cada 28 bytes en el ejemplo `Entity + CTransform + CPhysics + CRender`).
    - **SoA** (una columna por componente): cada sistema lee solo sus columnas, sin desperdiciar bytes de las líneas de caché, con flujos secuenciales para el prefetcher y bucles autovectorizables. A cambio, acceder a varios componentes de una entidad toca varias líneas y mover una fila es una copia por columna.
    - **AoSoA** (bloques de K filas con SoA dentro): solo aporta con vectorización manual por campo. Un chunk SoA ya es un AoSoA con K = la capacidad del chunk.
  - **Decisión: SoA por componente** (no por campo: los componentes son type-erased y el ECS no conoce sus campos). Es el layout de Unity DOTS, flecs y Bevy, y separar componentes calientes y fríos sale gratis.
    - **Orden de columnas:** columna de entidades primero; después, los componentes en orden de ID, así que la posición en la lista ordenada (D-04) es el índice de columna y no hace falta ningún mapa.
    - **Alineación:** cada columna empieza alineada a 64 B (línea de caché): sin líneas compartidas entre columnas (evita *false sharing* en la fase 3) y accesos alineados para SIMD. Coste: < 64 B por columna.
    - **Capacidad y desplazamientos** calculados una vez por arquetipo: `N = ChunkSize / suma de tamaños`, reduciendo N si no cabe con el relleno; `off[i] = align_up(off[i-1] + N * size[i-1], 64)`.
    - **Cabecera fuera del chunk:** número de filas, versiones, etc. en un array de descriptores del arquetipo. Los 16 KB son solo datos, y los descriptores juntos permiten saltarse chunks (*change detection*) sin cargar su memoria.
  - **Riesgo conocido:** *4K aliasing*. Si una columna que se lee y otra que se escribe están separadas por un múltiplo de 4096 B, la CPU frena las lecturas. Medirlo con un benchmark y, si aparece, desplazar las columnas. Pendiente.
- **Tamaño de chunk medido (2026-12-11):**
  - **Implementación:** el tamaño se fija al compilar con la macro `SWELTER_CHUNK_KB` (16 por defecto), que tiene que ser potencia de 2 (`static_assert` con `std::has_single_bit`). CMake genera tres ejecutables de benchmarks con el mismo código: `hsecs_benchmarks` (16 KB), `hsecs_benchmarks_32` y `hsecs_benchmarks_64`. Todo un programa tiene que usar el mismo valor: el `ChunkPool` es compartido, y mezclar tamaños entre unidades de traducción rompería la *One Definition Rule*. El tamaño de los bloques del `CommandArena` también depende de él (`BLOCK_SIZE = CHUNK_SIZE`); en estos benchmarks no influye, porque los buffers van vacíos y el arena no reserva hasta el primer comando.
  - **Medición:** A/B intercalado con `ab_benchmarks.ps1`, fijado a un P-core (D-01), 5 rondas de 3 repeticiones, GCC. Tiempo con 32 y con 64 KB dividido entre el tiempo con 16 KB:

    | Test | 16 KB | 32/16 | 64/16 |
    |---|---|---|---|
    | `ITERATETWOCMPS/1000` | 109 ns | 0,93 | 0,93 |
    | `ITERATETWOCMPSHALF/1000` | 55 ns | 1,00 | 1,00 |
    | `GAMESCENARIO/1000` | 120 ns | 1,00 | 1,00 |
    | `ITERATETWOCMPS/1000000` | 307 µs | 0,89 | 0,93 |
    | `ITERATETWOCMPSHALF/1000000` | 130 µs | 0,96 | 0,93 |
    | `GAMESCENARIO/1000000` | 274 µs | 1,01 | 0,95 |
    | `CREATEWITH5CMPS/1000000` | 10,3 ms | 1,00 | 1,01 |
    | `DESTROYENTITIES/1000000` | 6,2 ms | 1,01 | 1,01 |
    | `ADDREMOVECMP/1000000` | 37,0 ms | 0,99 | 0,99 |

  - **Lectura:**
    - **En los cambios estructurales, el tamaño no influye** (±1 %): pedir un chunk al pool es raro con cualquier tamaño.
    - **Iterando con 1K, solo cambia algo cuando se cruza un chunk.** Con 16 KB caben 682 filas de `Entity + CPhysics + CTransform`, así que las 1000 entidades de `ITERATETWOCMPS` ocupan 2 chunks; con 32 o 64 KB, uno solo. `HALF` (500 entidades) y `GAMESCENARIO` (arquetipos pequeños) caben en un chunk también con 16 KB y salen iguales.
    - **Iterando con 1M, los chunks grandes son un 4–7 % más rápidos.** El caso más limpio es `ITERATETWOCMPSHALF`, que mantiene el orden 16 > 32 > 64 dentro de cada ronda (129,6 / 123,1 / 119,9 µs). Hipótesis, sin demostrar: cada chunk nuevo obliga al prefetcher a arrancar un flujo nuevo por columna, y con 16 KB cada columna mide unos 5 KB, así que los flujos se reinician más a menudo. Con 1M hay variación entre rondas, así que es una tendencia y no un valor exacto.
    - **Distancia entre columnas:** el tamaño cambia la capacidad y, con ella, la distancia entre la columna que se lee y la que se escribe. Para `CPhysics` → `CTransform`, módulo 4096 da 1344 B con 16 KB, 2752 B con 32 KB y 1408 B con 64 KB. Ninguna está cerca de 0, así que el *4K aliasing* no interviene en esta comparación.
  - **Decisión: se mantienen los 16 KB.** Solo por velocidad ganaría 64 KB, pero por poco (5–7 %, y solo al iterar mundos grandes con un hilo). Pesa más:
    - **la memoria:** el desperdicio máximo es de un chunk por arquetipo (200 arquetipos: 3,2 MB con 16 KB y 12,8 MB con 64 KB);
    - **la fase 3:** el chunk es la unidad de trabajo de un job, y con 64 KB habría 4 veces menos jobs, más difíciles de repartir entre hilos en mundos medianos;
    - **la L1:** un chunk de 16 KB cabe entero en la L1 de datos (48 KB en la máquina de medida).
  - **Se volverá a medir con el job system (D-10):** cuando importe el reparto entre hilos, 32 KB puede ser un término medio. Cambiarlo es una línea, y la medición, una llamada a `ab_benchmarks.ps1`.

### D-06 — Tags: forman parte del arquetipo
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** un tag no tiene datos; hay que decidir si "la entidad lo tiene" forma parte de la identidad del arquetipo. En un RTS hay tags que casi nunca cambian (`TPlayer`, `TEnemy`, `TBullet`) y otros que cambian a menudo (`TSelected`, `TStunned`).
- **Opciones:**
  - **En el arquetipo**, como componente de tamaño 0 sin columna (flecs, Bevy, Unity DOTS): filtrar sale gratis (se decide por arquetipo, sin `if` por entidad) y no ocupa memoria; pero poner o quitar un tag es un cambio estructural (mover la fila de arquetipo) y los tags multiplican los arquetipos (hasta ×2^k con k tags).
  - **Fuera del arquetipo**, como bit por fila en el chunk (el dummy): cambiar un tag es escribir un bit y se puede hacer dentro de un job; pero filtrar recorre todas las filas con un `if` por entidad (el caso `ITERATETWOCMPSHALF`) y no permite saltarse chunks.
  - **Híbridos:**
    - *enableable components* de Unity: el tipo está en el arquetipo y el chunk lleva una columna de bits de activado más un contador por chunk;
    - *toggle* y componentes que no fragmentan en flecs;
    - componentes en sparse set en Bevy, que cambian el arquetipo pero no la tabla;
    - *shared components* de Unity: un valor por chunk, por ejemplo la facción.
- **Decisión:** **el tag forma parte del arquetipo.** Un tipo vacío (`std::is_empty_v<T>`) es un componente sin columna: está en la lista ordenada y en el bitset (D-04), pero no ocupa espacio en el chunk.
- **Consecuencias:**
  - Los tags que cambian a menudo son caros (cambio estructural) y fragmentan en arquetipos. Recomendación de uso: tags para propiedades que se fijan al crear la entidad.
  - En la fase 3, poner o quitar un tag desde un job tendrá que diferirse con un command buffer (D-09).
- **Mejora futura (al final de la fase 2 o en la fase 3, si da tiempo):** componentes y tags **activables** al estilo de Unity: un rasgo por tipo, una columna de bits de activado en el chunk y un contador de activados en el descriptor del chunk. Activar o desactivar no sería un cambio estructural. Benchmark previsto: alternar `TSelected` en 10K entidades como cambio estructural frente a hacerlo con un bit.
- **Trabajo futuro (fuera del TFG):** *shared components* (por ejemplo, la facción como valor por chunk).

### D-07 — Transiciones entre arquetipos: grafo con aristas cacheadas
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** añadir o quitar componentes o tags, o crear una entidad con varios, cambia su combinación y por tanto su arquetipo. Una transición consiste en:
  1. encontrar (o crear) el arquetipo destino;
  2. reservar una fila en él;
  3. mover las columnas comunes;
  4. construir los componentes nuevos o destruir los quitados;
  5. tapar el hueco en el origen con la política b (D-05);
  6. actualizar la ubicación de la entidad y la de la que tapa el hueco (D-11).
- **Opciones:**
  - **Calcular y buscar cada vez:** construir la lista nueva, hacer hash y buscar en el mapa. Correcto, pero se paga en cada cambio estructural.
  - **Grafo de arquetipos** (flecs, Bevy): cada arquetipo cachea las aristas "añadir C → X" y "quitar C → Y". Tras la primera vez, la transición es O(1).
  - **Dónde guardar las aristas:**
    - array indexado por ID: O(1), pero casi vacío y del tamaño del total de componentes;
    - vector pequeño `(id, destino)` con búsqueda lineal;
    - mapa hash;
    - híbrido de flecs: array para IDs bajos y mapa para altos.
- **Decisión:**
  - **Grafo con aristas cacheadas en los dos sentidos** (`A.add[C] = B` y `B.remove[C] = A`). Si la arista no existe, se construye la lista y se busca en el mapa, solo la primera vez.
  - **Aristas guardadas en un vector pequeño `(id, destino)`** por arquetipo. Medirlo y, si hace falta, pasar al híbrido de flecs.
  - **Aristas por bundle** (Bevy) para cambios de varios componentes a la vez y para crear entidades directamente en su arquetipo final. Un paquete de tipos (`<CTransform, CPhysics, CRender>`) recibe un ID de bundle la primera vez que se usa, igual que los componentes (D-03). Una sola mudanza y sin arquetipos intermedios.
  - **Mudanza de datos:** camino rápido con `memcpy` para tipos trivialmente copiables (un flag en `ComponentInfo`); si no, constructor de movimiento en el destino y destructor en el origen.
  - **Chunks reservados solo al llegar la primera entidad:** los arquetipos vacíos apenas cuestan memoria.
- **Consecuencias:**
  - La API debe permitir crear y modificar entidades con varios componentes de golpe, y esa debe ser la forma recomendada. Añadirlos de uno en uno haría una mudanza por componente y crearía arquetipos intermedios.
  - Cada arquetipo nuevo hay que comprobarlo contra las queries existentes (D-08).
  - La correspondencia entre las columnas de origen y destino se calcula recorriendo las dos listas ordenadas a la vez. Se podría cachear en la arista si un benchmark lo pide.
- **Mejoras futuras:**
  - **Transiciones por lotes:** mover muchas entidades con la misma transición buscando el destino una vez y copiando rangos de filas.
  - **Cambio de chunk entero cuando solo cambian tags:** origen y destino tienen las mismas columnas de datos, así que un chunk completo puede pasar al otro arquetipo sin copiar datos (D-06).
- **Implementación (2026-11-13, #16):**
  - **Mudanza (`moveEntity`):**
    - Reserva primero la fila en el destino.
    - Recorre las dos listas ordenadas como en un merge: mueve los comunes, destruye los que solo están en el origen y deja sin construir los que solo están en el destino, que construye quien llama.
    - Cuando se acaba la lista del destino, su ID se sustituye por un centinela (`MAX_COMPONENTS`) mayor que cualquier ID real, así que los componentes que quedan en el origen caen en el caso "destruir" sin una rama aparte.
  - **`removeRow` dividido en dos:** `removeRow` destruye los componentes de la fila y llama a `fillHole`, que solo tapa el hueco con la última fila. La mudanza usa `fillHole` directamente, porque los componentes de la fila ya están movidos o destruidos y destruirlos otra vez sería una doble destrucción.
  - **Aristas de componente en los dos sentidos; aristas de bundle solo de ida.** La inversa de un bundle no es fiable: `{A} + {A,B} = {A,B}`, pero `{A,B} − {A,B} = {}`, no `{A}`. Las aristas de bundle van en listas separadas de las de componente, porque los IDs de componente y de bundle son espacios distintos con el mismo tipo base.
  - **Registro de bundles (`BundleRegistry`):**
    - Como el de componentes: un `static` local por combinación de tipos, que guarda los IDs ordenados la primera vez. Es el único `sort` que queda, y solo una vez por combinación.
    - Se quitan referencias y `const` antes de llegar a la función que guarda el `static`, para que `<const A&, B>` y `<A, B>` compartan bundle.
    - `<A,B>` y `<B,A>` sí son bundles distintos: llevan al mismo arquetipo y solo cuestan una arista más. Se prefirió a buscar la lista ordenada entre los bundles existentes.
  - **`create`, `add` y `remove` usan siempre bundles**, también con un solo tipo, así que todos los cambios de componentes son una sola mudanza.
  - **`add` de un componente que la entidad ya tiene:** se sobrescribe el valor sin mudanza, como el `insert` de Bevy, porque es la operación habitual de "poner este valor". Con un bundle que se solapa, los que ya tenía se sobrescriben y los nuevos se construyen; se decide mirando el bitset del arquetipo de **origen** (el destino siempre los tiene todos). Añadir un tag que ya tiene no hace nada.
  - **Cómo se sobrescribe:** se decide al compilar con `std::is_assignable_v<U&, T&&>`.
    - **Si el tipo se puede asignar**, se asigna. Es lo más barato, porque tipos como `std::string` o `std::vector` reutilizan su memoria, y es seguro aunque el valor nuevo sea el propio componente.
    - **Si no** (miembros `const` o referencias), se destruye y se vuelve a construir en el sitio.
    - **Alternativas descartadas:**
      - exigir la asignación en el concepto `Component`: limitaría al usuario sin necesidad;
      - destruir y reconstruir siempre: un `free` y un `malloc` en cada sobrescritura de un `std::string`.
    - **Riesgo:** con un tipo no asignable, pasar como valor nuevo una referencia al propio componente (`w.add(e, w.get<T>(e))`) lo destruiría antes de copiarlo.
  - **`remove` de componentes que la entidad no tiene:** se ignoran. Si no tiene ninguno, warning en debug y no hay mudanza.
  - **Referencias invalidadas:** `add`, `remove` y `destroy` mueven filas, así que una referencia devuelta por `get` puede dejar de ser válida. Queda documentado en la API; D-09 evita el caso durante la iteración.
- **Columnas guardadas en la arista del bundle (2026-12-09, #20):**
  - **Problema:** `create` y `add` buscaban la columna de cada argumento con `getColumn<T>()`, es decir, `CmpRegistry::id<T>()` más una búsqueda binaria en los IDs del destino. Se hacía por componente y por entidad, aunque el resultado es siempre el mismo para un bundle y un origen. Con GCC casi no se nota, porque todo se inlinea. Con MSVC, el asm de `CREATEWITH3CMPS` tenía por entidad tres llamadas a `getColumn` y otra a `BundleRegistry::id`, y cada `getColumn` llamaba a `typeId` con su acceso a TLS (D-05). Por eso los cambios estructurales eran ×1,2–1,9 más lentos con MSVC, y más cuantos más componentes tenía el bundle.
  - **Opciones:**
    - **a) Una tabla `ID → columna` por arquetipo** (`MAX_COMPONENTS` entradas): quita la búsqueda binaria en todos los accesos, también en `get`, pero no la llamada a `typeId`, y cuesta 512 B por arquetipo.
    - **b) Guardar en la arista de bundle la columna de cada argumento:** se calcula una sola vez, al crear la arista, y `create` y `add` ya no buscan nada.
  - **Decisión: b).** Era el caso medido. `BundleEdge` guarda `columns`, la columna en el destino de cada componente del bundle **en el orden de sus tipos**. Para saber ese orden, `BundleRegistry` guarda ahora, además de los IDs ordenados, los IDs en el orden en que se escribieron (`declaredIds`). Esto encaja con que `<A,B>` y `<B,A>` sean bundles distintos: cada orden tiene su arista y sus columnas.
  - **Implementación:**
    - `bundleAddEdge(src, id)` devuelve la arista y la crea la primera vez, con sus columnas. `archetypeWithBundle` pasa a ser `bundleAddEdge(...).target`.
    - `create` y `add` recorren los argumentos con un contador `k` dentro de una fold expression con el operador coma. Ese operador garantiza el orden de izquierda a derecha, así que `columns[k]` corresponde al k-ésimo argumento. No ocurre lo mismo con los argumentos de una función, que por eso usan `index_sequence` en `eachChunk` (D-08).
    - `placeEntity(e, dst)` reúne `addRow` y `table.place`; `materializeEntity` (del command buffer) la usa también.
    - Las aristas de quitar no guardan columnas: `remove` no construye nada.
    - El `const BundleEdge&` devuelto deja de ser válido si se añade otra arista de bundle al mismo origen. En cambio, `columns.data()` sigue siendo válido, porque mover un `std::vector` conserva su memoria.
  - **Resultado (1M entidades, A/B intercalado):** las dos versiones son idénticas salvo la búsqueda de columna. Cada test se ejecuta en su propio proceso, alternando versión antigua y nueva, 3 rondas de 3 repeticiones, y se toma la mediana. Tiempo nuevo / antiguo:

    | Test | GCC 16.2 | MSVC 19.52 |
    |---|---|---|
    | `CREATEWITH3CMPS` | 0,74 | 0,76 |
    | `CREATEWITH5CMPS` | 0,62 | 0,62 |
    | `CREATE3CMPS` (un `add` de 3) | 0,81 | 0,81 |
    | `CREATE5CMPS` (un `add` de 5) | 0,98 | 0,67 |
    | `CREATE1CMP` | 0,93 | 0,97 |
    | `ADDREMOVECMP` | 0,99 | 0,96 |
    | `CREATEENTITES`, `DESTROYENTITIES`, `ITERATETWOCMPS` (control) | 1,00 | 1,00 |

    Mejora en los dos compiladores, y más cuantos más componentes tiene el bundle, como se esperaba: se ahorra una búsqueda por componente. Los tests de control no cambian.
  - **Ampliación, `in_source`:** `add` todavía llamaba a `CmpRegistry::id<U>()` y miraba el bitset del origen para decidir si sobrescribir o construir cada componente. Eso también depende solo del origen y del bundle, así que la arista guarda ahora `in_source`: un byte por argumento, 1 si el origen ya tenía ese componente. Es un `std::vector<std::uint8_t>` y no un `std::vector<bool>`, porque este último empaqueta los bits en un proxy y no tiene `data()`. Con esto, `create` y `add` ya no llaman al registro de componentes por cada componente; solo queda `BundleRegistry::id<Ts...>()`, una vez por llamada.

### D-08 — Queries: caché de arquetipos con actualización incremental
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** una query describe qué entidades quiere un sistema y cómo accede a sus datos. Debe encontrar los arquetipos que encajan, enterarse de los nuevos y entregar bloques (D-05).
- **Opciones:**
  - **Sin caché** (*views* de EnTT, queries no cacheadas de flecs): recorrer todos los arquetipos en cada ejecución. O(arquetipos) por sistema y frame.
  - **Con caché, push** (flecs): al crear un arquetipo, el mundo lo comprueba contra todas las queries registradas. Lista siempre al día, pero el mundo tiene que conocer todas las queries y crear un arquetipo cuesta O(queries).
  - **Con caché, pull incremental** (Bevy): como los arquetipos solo se añaden al vector, cada query recuerda hasta qué arquetipo ha mirado y, al ejecutarse, comprueba solo los nuevos. Si no hay nuevos, cuesta una comparación; sin registro ni avisos.
  - **Índice inverso componente → arquetipos** (flecs): acelera el primer encaje de una query nueva.
- **Decisión:**
  - **Términos:** requeridos, con modo **lectura o escritura** deducido de la `const`; con tag (`With<T>`); excluidos (`Without<T>`).
  - **Encaje por bitset** (D-04): `(bits & requeridos) == requeridos && (bits & excluidos) == 0`.
  - **Caché de arquetipos con actualización pull incremental.** Los arquetipos no se borran nunca (simplificación del TFG; un arquetipo vacío ocupa poco gracias a D-07).
  - **Por cada arquetipo que encaja se guardan las columnas resueltas** de cada término (su posición en la lista ordenada). Al iterar, el puntero base es `chunk + offset[columna]`, sin búsquedas.
  - **Iteración por chunk como base**: spans de cada término más las entidades; es la unidad de trabajo de la fase 3. `each` por entidad se construye encima. Se saltan arquetipos y chunks vacíos.
  - **Los modos de acceso se guardan en la query**, para la planificación de la fase 3 y una futura *change detection*.
- **Consecuencias:**
  - Las queries guardan arquetipos, no entidades: **los cambios estructurales nunca las tocan**. Crear una query cuesta O(arquetipos), no O(entidades). Debería eliminar el coste cuadrático de `ADDREMOVECMPCACHED` y `DESTROYENTITIESCACHED` del dummy (H-05) y abaratar `REGISTERSYSTEM`.
  - Si en el futuro se borran arquetipos, habrá que invalidar las listas de las queries.
  - En la fase 3, la actualización incremental no debe hacerse mientras otros hilos iteran la misma query: actualizar las queries antes de lanzar los jobs.
  - Dónde vive la query de cada sistema y cómo se declara se decide en la decisión de sistemas.
- **Mejoras futuras:** índice inverso componente → arquetipos, lista separada de arquetipos vacíos, términos opcionales (`T*`) y filtro `Changed<T>` con versiones por chunk.
- **Implementación (2026-11-25, #17):**
  - **Términos** (`typetraits.hpp`):
    - `With<T>` y `Without<T>` son envoltorios vacíos, reconocidos con especialización parcial (`isWith`, `isWithout`).
    - `base_t` da el componente de un término sin envoltorio, `const` ni referencias, para poder comparar términos escritos de formas distintas.
    - `Filter` saca los términos de datos (`T` y `const T`) en el orden en que se escriben y conservando el `const`: es la lista que decide los `span` y las columnas.
  - **Comprobaciones al compilar**, en la propia `Query`, para que el error salga donde se escribe la query:
    - **`Query<>` está prohibida.** No tiene un uso claro, y "todas las entidades" se puede pedir con un `Without` de algo que no se usa.
    - **Tipos base únicos:** cubre repeticiones (`T` con `const T`) y contradicciones (`T` con `Without<T>`, `With<T>` con `Without<T>`).
    - **Un tag como término de datos es un error**, en vez de convertirlo en `With<T>` sin avisar: un `span` de un tag no tiene sentido y así la API es explícita.
    - **Las referencias no son términos válidos:** `T` es escritura y `const T` es lectura, sin una tercera forma.
    - **`With<T>` con un componente que no es tag está permitido:** exige el componente sin pedir sus datos, como en Bevy.
  - **Dónde vive la query: la guarda quien la usa.** `World::query` la devuelve por valor y cuesta O(arquetipos), así que se crea una vez y se reutiliza. Guarda un `World*` y no una referencia, para que se pueda asignar (lo necesitarán los sistemas). Su sitio definitivo se decide con los sistemas.
  - **Caché:**
    - un vector de `{Archetype*, columnas}` y un contador `checked` de arquetipos del mundo ya mirados;
    - `update()` empieza en `checked`, así que sin arquetipos nuevos es una comparación;
    - el constructor llama a `update()`, de modo que el encaje se escribe en un solo sitio;
    - **las columnas se guardan en el orden de la query, no en el de los IDs**, y se resuelven una vez por arquetipo con `lower_bound`. Su posición en la lista ordenada es el índice de columna, porque `offsets` sigue el orden de `ids` (los tags incluidos, con tamaño 0).
  - **Registro al crear la query:** `CmpRegistry::id` registra los componentes que nadie había usado, también los de `Without`. Se acepta: se gasta un ID y ningún arquetipo tiene ese bit.
  - **`eachChunk` tiene una sola firma**, `f(span<const Entity>, span<T>...)`, con las entidades siempre:
    - Los `span` se construyen expandiendo a la vez los tipos de datos y un `index_sequence`, no con un contador. Los argumentos de una función se evalúan en un orden no especificado, así que un `k++` podría cruzar las columnas.
    - El `const` del término pasa al `span` (`span<const T>`), y así el modo de lectura se cumple al compilar.
    - Se descartó aceptar también la firma sin entidades: dos firmas son ambiguas con lambdas genéricas y duplican la construcción de los `span`. `eachChunk` es la base de la fase 3.
    - Los arquetipos vacíos no tienen chunks y se saltan solos. Un chunk vacío no puede existir, porque `fillHole` devuelve al pool el último chunk cuando se vacía, así que basta una `SWELTER_ASSERT(count > 0)` en vez de un `if`.
    - Si la función no encaja con la firma, hay una aserción con un mensaje que explica qué firma se espera.
  - **`each` va encima de `eachChunk`:**
    - Acepta `f(T&...)` y `f(Entity, T&...)` y decide al compilar con `is_invocable` sobre **referencias** (`Ts&...`, `const Entity&`). Preguntar con valores hacía que nunca se eligiera la rama con entidad cuando la función recibía referencias.
    - Si la función se puede llamar de las dos maneras (lambda genérica variádica), gana la de la entidad.
    - Si no encaja con ninguna, hay un error claro al compilar.
    - Recibir un componente por valor compila pero pierde las escrituras. No se impide; queda documentado.
  - **Rendimiento:** la anidación arquetipos → chunks → filas solo añade una vuelta barata por arquetipo y por chunk. `F` es un parámetro de plantilla, así que las lambdas se inlinean. La ventaja frente al dummy está en el acceso a memoria (columnas contiguas, sin búsquedas por entidad), no en el número de bucles: **pendiente de medir** con los benchmarks (#20).
  - **Sin hacer en esta issue:**
    - la prohibición de cambios estructurales durante la iteración va con D-09 (#18); `eachChunk` es el sitio del contador de iteración;
    - el resto de las mejoras futuras.
- **Vectorización de `each` con MSVC (2026-12-09, #20):**
  - **Problema:** con GCC, el bucle de `each` sale vectorizado (`addps`, dos entidades de `CTransform` por instrucción) y la cadena `each` → `eachChunk` → lambda se inlinea entera. Con MSVC el bucle era escalar (`addss`), y el informe del vectorizador (`/Qvec-report:2`) daba el motivo **1200**: dependencia entre iteraciones. MSVC no puede demostrar que las columnas de un mismo chunk no se solapan, porque llegan como punteros sueltos.
  - **Opciones:**
    - **a) `__restrict` en los punteros del bucle de `each`:** el ECS promete que no se solapan, y es cierto por construcción, porque cada columna ocupa su propio rango del chunk (D-05).
    - **b) `#pragma loop(ivdep)`:** solo existe en MSVC, y habría que repetirlo con la sintaxis de cada compilador.
    - **c) Dejarlo así:** GCC es el compilador de referencia de las mediciones (D-01).
  - **Decisión: a).** Macro `SWELTER_RESTRICT` en `config.hpp` (`__restrict` en MSVC, GCC y Clang; vacía en el resto). `each` ya no hace el bucle dentro de la lambda de `eachChunk`: pasa los `.data()` de los `span` a una función privada, `forEachRow`, cuyos parámetros son `Ts* SWELTER_RESTRICT...`. `restrict` solo tiene efecto en parámetros de función, no en variables locales ni en `span`.
  - **Contrato:** dentro de `each` no se puede llegar a los componentes que se están recorriendo por otro camino (por ejemplo, `world.get<T>(e)` de una entidad del mismo chunk). Romperlo es comportamiento indefinido. Queda como `@warning` en `each`.
  - **Resultado (MSVC 19.52, 10 repeticiones):**
    - `HealthSystem` pasa de 1200 a **vectorizado** (C5001). `GAMESCENARIO` con 1M baja de 445 a 378 µs.
    - En GCC no cambia nada: todos los tests quedan dentro del ±2 %, como se esperaba, porque ya vectorizaba.
    - La prueba en contra: `GAMESCENARIO_CHUNK`, cuyo bucle está escrito a mano sobre los `span` y no lleva `restrict`, sigue sin vectorizar (1200) y es ahora **más lento** que `each` con MSVC (441 frente a 378 µs).
  - **Límite que no depende del ECS:** `PhysicsSystem` sigue escalar en MSVC. El motivo es **1300**, no aliasing:
    - Su bucle lee y escribe los dos campos de un struct (`x, y, x, y...`). Un `.cpp` de 15 líneas sin nada de Swelter da lo mismo: `struct {float x, y;}` recorrido campo a campo con `__restrict` no se vectoriza (1300, también con `/arch:AVX2`), y la misma memoria recorrida como `float*` sí.
    - El vectorizador de MSVC no vectoriza accesos intercalados a los campos de un struct; GCC sí.
    - Por eso `ITERATETWOCMPS` es ×2,4 más lento con MSVC con 1K (255 frente a 107 ns) y solo ×1,6 con 1M: los 16 MB no caben en L2, y entonces manda la memoria y no el cálculo.
    - No hay arreglo razonable dentro del ECS: los componentes son type-erased y el ECS no conoce sus campos (D-05). El bucle lo escribe el usuario, así que EnTT tiene el mismo problema con MSVC. Medido: EnTT con MSVC es ×1,46–1,61 más lento que con GCC en `ITERATETWOCMPS`. Compilando los dos ECS con MSVC, Swelter sigue ganando en ese test (×0,42 con 1K, ×0,73 con 1M) y en 16 de los 21 tests.
  - **Confirmación con Clang (clang-cl 22.1.3: optimizador de LLVM con la librería estándar de Microsoft):** según `-Rpass=loop-vectorize`, vectoriza el bucle de `PhysicsSystem` en `each` (ancho 2) y el de `HealthSystem` (ancho 4). Con 1K, `ITERATETWOCMPS` tarda 136 ns, cerca de los 107 de GCC y lejos de los 253 de MSVC. El límite es del vectorizador de MSVC, no de la librería estándar ni del código. Frente a EnTT compilado igual, Swelter gana en 15 de 21 tests.

### D-09 — Cambios estructurales diferidos: command buffers explícitos
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** un cambio estructural (crear, destruir, añadir o quitar componentes o tags) mientras se itera rompe la iteración:
  - el swap-and-pop (D-05) hace que se salten entidades o se visiten dos veces;
  - los spans pueden apuntar a chunks devueltos al pool;
  - los vectores de chunks o de arquetipos pueden realojarse.
  
  En la fase 3, además, sería una carrera de datos con otros hilos. Modificar **valores** de componentes no es un cambio estructural y se permite directamente.
- **Opciones:**
  - **Prohibirlo** con un assert durante la iteración: simple y seguro, pero cada sistema reinventa su propia cola.
  - **Permitirlo con reglas** (iterar hacia atrás, casos concretos como en EnTT): frágil e imposible de hacer seguro con hilos. Descartada.
  - **Diferirlo con un command buffer** y aplicarlo en un punto de sincronización: Unity (`EntityCommandBuffer`), Bevy (`Commands`), flecs (*deferred mode* automático).
  - **Buffer explícito** (Unity, Bevy) frente a **diferido automático** (flecs, misma API pero `has<T>` no ve el cambio hasta aplicarlo).
  - **Formato:** `std::vector<std::function>` (simple, pero reservas por comando y llamadas indirectas) frente a **buffer lineal de bytes** (Unity, flecs).
  - **Momento de aplicarlo:** al final de cada sistema, al final del frame, o en puntos de sincronización del planificador.
- **Decisión:**
  - **Command buffer explícito** (`cmd.create`, `cmd.destroy`, `cmd.add`, `cmd.remove`) **más un assert en debug** que prohíbe los cambios estructurales inmediatos mientras se itera (contador de iteración en el mundo). Fuera de las iteraciones, el mundo permite los cambios directos.
  - **Buffer lineal de bytes:** cada comando es una cabecera `{op, entidad, id de componente, tamaño}` seguida del valor. Los valores se mueven con el `ComponentInfo` (D-03). El buffer se vacía sin liberar memoria y se reutiliza entre frames.
  - **`cmd.create()` reserva el ID al momento** (D-11). Al aplicar, la entidad se materializa directamente en su arquetipo final, uniendo sus `add` en un solo bundle (D-07).
  - **Un buffer por sistema.** En la fase 2 se aplica al terminar el sistema. En la fase 3, en las barreras que decida el planificador, siempre en el orden de los sistemas. El sistema solo ve su `cmd`, así que cambiar el momento no afecta a los sistemas.
  - **Comandos sobre entidades muertas:** se comprueba la generación al aplicar; si la entidad ya no existe, el comando se ignora con un warning en debug.
- **Consecuencias:**
  - Los cambios hechos con `cmd` no son visibles hasta el punto de sincronización: dentro del mismo sistema, `has<T>(e)` sigue viendo el estado anterior.
  - **Requisito para la fase 3: resultado determinista.** Con buffers por hilo, el orden de aplicación no puede depender de la planificación: cada comando lleva una clave estable (por ejemplo, el índice del chunk, como la *sort key* de Unity) y se ordena antes de aplicar. Necesario para un RTS con lockstep determinista.
  - Cada punto de sincronización será una barrera en la fase 3: cuantos menos, más paralelismo.
- **Mejoras futuras:** agrupar comandos que hacen la misma transición (transiciones por lotes, D-07) y fusionar los comandos de una misma entidad en una sola mudanza.
- **Implementación (2026-12-08, #18):**
  - **Formato: cabeceras y valores separados, no un buffer lineal de bytes.**
    - `std::vector<Command>` con `{operación, entidad, BundleId, primer valor, número de valores}`, en el orden en que se graban.
    - `std::vector<ValueRef>` con `{CmpId, dirección}` de cada valor que no es tag. Los tags solo van en el bundle y no ocupan memoria.
    - Los valores se construyen en un `CommandArena`.
    - Motivo: un `std::vector<std::byte>` copia sus bytes al crecer, y eso rompe los valores que apuntan a sí mismos, como un `std::string` corto (SSO). Además, separar las cabeceras deja `apply()` como un recorrido lineal de un vector.
  - **`CommandArena` (bump allocator por bloques):**
    - Bloques de tamaño fijo (`CHUNK_SIZE`, alineados a `COLUMN_ALIGN`) que no se mueven nunca. Reservar es alinear y avanzar un cursor; si no cabe, se pasa al siguiente bloque.
    - `clear()` reinicia el cursor y conserva los bloques: un buffer reutilizado no vuelve a reservar memoria cuando alcanza su tamaño máximo.
    - El primer bloque se reserva en el primer `allocate()`. Un sistema que no graba comandos no gasta memoria.
    - Solo gestiona bytes: construir y destruir los valores le toca al buffer.
  - **`move_assign` en `ComponentInfo` (D-03).** Un `add` sobre un componente que la entidad ya tiene asigna el valor en su sitio. Si el tipo no se puede asignar, lo destruye y lo reconstruye. Se eligió frente a destruir y reconstruir siempre porque asignar es más barato y reutiliza la memoria del valor anterior.
  - **Reserva y materialización separadas (`EntityTable` y `World`):**
    - `cmd.create()` reserva el ID al momento con `reserveEntity()`: `valid()` es `true`, pero la entidad no está colocada (`isLive()` es `false`).
    - Al aplicar, `materializeEntity()` la coloca directamente en el arquetipo de su bundle, sin arquetipos intermedios.
    - `get`, `has`, `add` y `remove` de `World` exigen una entidad colocada. `destroy` acepta también una reservada y libera su ID.
  - **Bundles:** `cmd.create(cs...)`, `cmd.add(e, cs...)` y `cmd.remove<Ts...>(e)` son un solo comando y una sola mudanza, igual que en `World` (D-07), con `materializeEntity`, `moveWithBundle` y `moveWithoutBundle`. Fusionar comandos separados de una misma entidad sigue como mejora futura.
  - **Comandos sobre entidades no válidas al aplicar:**
    - `create` y `destroy` comprueban `valid()`; `add` y `remove`, `isLive()`.
    - Si la entidad ya no existe (también si la destruyó un comando anterior del mismo buffer), el comando se ignora con un `warning` en debug y sus valores se destruyen igualmente.
  - **Ciclo de vida del buffer:**
    - `apply()` mueve los valores al mundo, los destruye en el arena y vacía el buffer sin liberar sus bloques.
    - `discard()` destruye los valores pendientes y libera los IDs reservados por `create` que sigan vivos (una entidad reservada pudo destruirse antes con `World::destroy`).
    - El destructor llama a `discard()` y avisa si quedaban comandos.
    - Se puede mover y no copiar. Los bloques no se mueven, así que las direcciones de los valores siguen siendo válidas. El origen queda vacío, ligado al mismo mundo y reutilizable. Asignar sobre un buffer con comandos pendientes los descarta con un aviso.
  - **Protección durante la iteración:** `World` tiene un contador `std::atomic<std::uint16_t> iterating{0}`, solo en `HS_DEBUG_MODE` (atómico ya pensando en la fase 3). `Query::eachChunk` lo incrementa mientras recorre; los cambios estructurales de `World` y `CommandBuffer::apply()` comprueban que vale 0 con `SWELTER_ASSERT`.
  - **Sin hacer en esta issue:**
    - el usuario crea y aplica el buffer a mano; un buffer por sistema y los puntos de sincronización llegan con los sistemas y D-10;
    - la clave de ordenación (*sort key*) para el determinismo con varios hilos queda para la fase 3;
    - grabar desde varios hilos: `reserveEntity()` y el registro no son seguros con hilos.

### D-11 — IDs de entidad y tabla de ubicaciones
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-10-21
- **Contexto:** cada operación sobre una entidad (`get`, `add`, `remove`, `destroy`) y cada transición (D-07) necesitan saber dónde está: `entidad → {ArchetypeId, chunk, fila}`. Es la estructura más usada del ECS. Hay que decidir también cómo es el ID de una entidad y cómo se reutilizan los índices.
- **Opciones:**
  - **Formato del ID:** índice + generación. La generación detecta handles colgantes: un ID cuya generación no coincide con la de la tabla es de una entidad ya destruida.
    - **32 bits** (EnTT: 20 + 12): la mitad de memoria, pero 20 bits de índice son justo 1M entidades, y 12 bits de generación dan la vuelta tras 4096 reutilizaciones (ABA).
    - **64 bits** (Unity, Bevy: 32 + 32; flecs: 32 + 16 + flags): sin límites prácticos, a cambio de 8 B por entidad en la columna de entidades.
  - **Reutilización de índices:**
    - pila (LIFO): el registro reutilizado probablemente sigue en caché;
    - cola (FIFO): retrasa que la generación dé la vuelta; solo útil con generaciones pequeñas;
    - lista libre implícita (EnTT): la lista de libres vive dentro de la propia tabla, sin memoria extra.
  - **Ubicación guardada:**
    - **a)** `{ArchetypeId, chunk, fila en el chunk}`: acceso directo, unos 16 B por registro.
    - **b)** `{ArchetypeId, fila global}`, deduciendo el chunk con `fila / capacidad` gracias a la política b (D-05): 12 B, pero una división por acceso.
    - **Variante:** puntero al chunk (8 B, hay que actualizarlo si el chunk vuelve al pool).
  - **Almacenamiento de la tabla:**
    - vector plano (Bevy, Unity): simple, pero se realoja al crecer;
    - array paginado (flecs, EnTT): sin realojos grandes, y se puede reservar en paralelo sin que la tabla se mueva.
- **Decisión:**
  - **ID de 64 bits:** 32 de índice y 32 de generación. Un valor especial representa la entidad nula.
  - **Registro** `{generación, ArchetypeId, chunk, fila en el chunk}` (opción a, sin divisiones). Medir la opción b si la tabla resultara un cuello de botella.
  - **Tabla paginada desde el principio:** páginas de tamaño fijo reservadas según hacen falta.
  - **Lista libre implícita LIFO** dentro de la tabla. La generación sube al destruir, y un índice cuya generación llega al máximo se retira y no vuelve a usarse.
- **Consecuencias:**
  - Acceder a una entidad cuesta encontrar su página y su registro, comprobar la generación e ir a la fila del chunk. Sin hash ni divisiones (salvo la de la página, que es potencia de 2: un desplazamiento de bits).
  - El swap-and-pop de D-05 y las transiciones de D-07 actualizan dos registros: el de la entidad movida y el de la que tapa el hueco.
  - **Preparado para la fase 3:** reservar un ID y materializar la entidad deben poder separarse, para que un job reserve IDs (por ejemplo, con un contador atómico al estilo de Bevy) y la entidad se cree al aplicar el command buffer. Las páginas permiten reservar sin realojar la tabla.

### D-12 — Errores: sin excepciones, aserciones en debug y `noexcept` solo donde aporta
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-11-13
- **Contexto:** al implementar el mundo (#16) aparecieron varios puntos donde algo puede fallar a mitad de una operación: superar `MAX_COMPONENTS`, agotar los índices de entidad, quedarse sin memoria al pedir un chunk o una página, o que la copia de un componente lance a mitad de `create` o `add`. Garantizar que el mundo queda en un estado coherente en todos esos casos complica el código (temporales, orden de las operaciones, deshacer a medias). Además hay que decidir qué funciones se marcan `noexcept`.
- **Opciones:**
  - **Excepciones con garantía fuerte:** si algo lanza, el mundo no cambia. Correcto, pero obliga a construir temporales antes de cada mudanza (un movimiento extra por componente) y a cuidar el orden de cada operación.
  - **Excepciones con garantía básica:** sin fugas, pero el mundo puede quedar a medias. Poco útil en un juego: no hay nada razonable que hacer después.
  - **Sin excepciones** (práctica habitual en motores de videojuegos): los errores de programación se comprueban con aserciones en debug, y los fallos irrecuperables, como quedarse sin memoria, terminan el programa.
- **Decisión:**
  - **Sin excepciones.** Ningún header del ECS lanza ni captura excepciones. Lo que antes era un `throw` (límite de `MAX_COMPONENTS` en el registro, índices de entidad agotados) es ahora un `SWELTER_ASSERT` y una precondición documentada (`@pre ... checked only in debug`). Se puede compilar con `-fno-exceptions` (comprobado con el sandbox). Se probó a activarlo en CMake para todos los targets del proyecto (2026-12-12) y se volvió a quitar el mismo día (#35): en un A/B intercalado con GCC, `-fno-exceptions` hace `CREATEWITH5CMPS` con 1M un 15–16 % más lento (10,20 → 11,78 ms) y `GETCMP` un 6 % más rápido, y el resto no cambia. **Decisión:** el proyecto se compila con los flags por defecto, que son los que usará casi cualquier usuario y con los que se midieron las cifras de D-01. Que Swelter compila sin excepciones se comprueba aparte (en la CI). Por qué el flag cambia la creación con bundles queda en los pendientes de medición de D-01.
  - **En release no se comprueba nada:** si falla, el programa termina o el comportamiento es indefinido. Superar `MAX_COMPONENTS` termina en `std::bitset::set` (la librería estándar lanza `out_of_range` y, sin manejador, el programa termina). Agotar los 2^32 índices no se comprueba, pero no es un caso realista.
  - **`noexcept` solo donde tiene efecto o deja claro un contrato,** no en todas las funciones:
    - `-fno-exceptions` **no** hace que las funciones sean `noexcept`. Cambia la generación de código, pero `noexcept(f())`, `std::is_nothrow_move_constructible_v` y `std::move_if_noexcept` siguen dando lo mismo.
    - Importa en los constructores y asignaciones de movimiento, en `swap` y en los destructores: el concepto `Component` exige movimiento y destrucción `noexcept`, y `std::vector` copia en vez de mover al crecer si el movimiento no es `noexcept`.
    - Se pone también en funciones triviales que no reservan memoria (`getColumn`, `getEntities`, `valid`, `isAlive`...).
    - No se pone en las que reservan memoria (`create`, `add`, `addRow`...): con `-fno-exceptions` casi no mejora el código generado y solo ensucia las firmas.
- **Consecuencias:**
  - El código es más sencillo: no hace falta ordenar las operaciones para deshacerlas ni construir temporales antes de cada mudanza. Por eso `add` construye directamente en la fila, sin una `tuple` de temporales.
  - Un fallo de memoria en release cierra el juego. Se acepta: en un juego no hay una recuperación razonable.
  - Las aserciones de debug son la única red de seguridad: las pruebas del sandbox deben ejecutarse en debug.
  - Los componentes del usuario siguen necesitando un movimiento `noexcept` para cumplir el concepto `Component`.

### D-13 — Sistemas: callables con sus términos en un `Schedule`
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-12-08
- **Contexto:** falta decidir cómo se declaran los sistemas, dónde viven su query (D-08) y su command buffer (D-09) y en qué orden se ejecutan. En el ECS dummy, cada sistema era una struct con su firma como `Typelist` y un `static cache_index` (H-05). En la fase 3 el planificador necesitará los modos de acceso de cada sistema (D-10) y decidirá cuándo se aplica cada buffer, sin cambiar los sistemas.
- **Opciones:**
  - **Declaración:**
    - **a) Struct con sus términos y una función `run`** (Unity DOTS `ISystem`, Unreal Mass): estado como miembros normales y un tipo con nombre, pero más código para sistemas cortos.
    - **b) Callable registrado con los términos como argumentos de plantilla** (flecs, `world.system<Ts...>(...)`): poco código y sistemas escritos en el sitio. Una struct con `operator()` también es un callable, así que a) cabe dentro de b).
    - **c) Clase base con `virtual update()`:** obliga al usuario a heredar y no aporta nada frente a a).
    - **d) Parámetros deducidos de la firma de la función** (Bevy): no se repiten los términos, pero exige inspeccionar la firma con mucha metaprogramación.
  - **Qué recibe el sistema:**
    - una función por entidad que llama el motor: pierde `eachChunk`, que es lo que repartirá el job system;
    - la query entera y su buffer: decide entre `each` y `eachChunk`, o da varias pasadas;
    - acceso al mundo: `World&` permite cambios estructurales directos (una carrera de datos en la fase 3); sin mundo, no puede leer otras entidades (por ejemplo, la posición de su objetivo).
  - **Firma:** fija, o flexible detectando con `std::is_invocable` qué parámetros acepta (como `each` con la entidad).
  - **Dónde viven:** dentro de `World`, o en una clase aparte que guarda un `World&`.
  - **Almacenamiento de sistemas de tipos distintos:** base interna con `virtual`, o `std::function`.
  - **Orden:** de registro, con dependencias explícitas (`before`/`after`), o automático según los accesos (D-10).
- **Decisión:**
  - **b) Callable con los términos como argumentos de plantilla:** `schedule.add<Terms...>("nombre", f)`. Valen las lambdas para sistemas cortos y las structs con `operator()` para los que tienen estado propio.
  - **Firma fija:** `void(Query<Terms...>&, CommandBuffer&, const World&)`, comprobada al compilar con un mensaje claro. Ampliada por D-14 (2026-12-12): después de los tres parámetros llega una referencia por cada `Singleton<>` declarado, en el mismo orden. Un sistema que no usa el buffer o el mundo deja el parámetro sin nombre. Con `auto&` para la query no se repiten los términos.
  - **El sistema recibe su query, su buffer y un `const World&`:** puede leer cualquier entidad con `get`, `has` y `valid`, pero los cambios estructurales solo pasan por el buffer.
  - **Nombre** en cada sistema, para depurar y, más adelante, para medir cada sistema.
  - **`Schedule`, una clase aparte de `World`:** guarda un `World&` y es dueña de cada sistema registrado, con su query y su `CommandBuffer` por valor (sin estado `static`). `World` sigue siendo solo almacenamiento; en la fase 3 el planificador será esta misma clase ampliada.
  - **Base interna con `virtual run()`** y un nodo plantilla por sistema. El usuario no la ve; cuesta una llamada indirecta por sistema y frame, y el nodo puede exponer los bitsets de acceso de su query.
  - **Orden de registro.** `schedule.run()` ejecuta cada sistema y aplica su buffer al terminar, si tiene comandos (D-09).
  - **Alcance de la fase 2:** una query por sistema; varias instancias del mismo tipo de sistema; no se quitan ni se desactivan sistemas.
- **Consecuencias:**
  - El estado de una lambda va en su captura. Capturar por referencia algo que muere antes que el `Schedule` deja una referencia colgando; para estado propio, mejor capturar por valor (`mutable`) o usar una struct.
  - Los términos se escriben en `add<...>` aunque el sistema sea una struct.
  - Lo que un sistema lee a través del `const World&` no aparece en los modos de acceso de su query: en la fase 3 el planificador no lo ve. Hay que documentarlo o restringirlo entonces.
  - Un sistema no ve sus propios cambios estructurales hasta terminar; el siguiente sistema ya los ve aplicados.
  - El orden de registro da un resultado determinista. En la fase 3, el grafo de dependencias tendrá que respetarlo cuando dos sistemas choquen en sus accesos.
  - Los benchmarks del dummy (#20) se portan registrando cada sistema en un `Schedule`: `registerSystem` pasa a ser `add` y el `update` de cada sistema, `run`.
- **Mejoras futuras:**
  - leer los términos de `S::Terms` cuando una struct los declare, para no repetirlos en `add`;
  - varias queries por sistema (por ejemplo, colisiones entre dos grupos);
  - quitar y desactivar sistemas;
  - firma flexible si resulta incómoda en la práctica.
- **Implementación (2026-12-09, #19):**
  - **`schedule.hpp`:** `detail::SystemBase`, `detail::SystemNode<F, Terms...>` y `Schedule`.
  - **Borrado de tipo con una base virtual:**
    - `SystemBase` tiene el nombre y los bitsets `read` y `write`, públicos para que el planificador los lea sin conocer el tipo del sistema, y dos funciones virtuales puras: `run(const World&)` y `apply()`. El destructor es virtual: destruir un nodo por la base ejecuta el destructor de su `CommandBuffer`, que descarta los comandos pendientes.
    - Su constructor es `protected`: solo lo construye un nodo.
    - `SystemNode` es `final` y guarda por valor el callable (`std::decay_t<F>`), su `Query<Terms...>` y su `CommandBuffer`. Copia los modos de acceso de la query a la base al construirse.
  - **Ejecutar y aplicar por separado:** `run()` solo llama al sistema y `apply()` aplica su buffer, si tiene comandos (`CommandBuffer::empty()`). En la fase 2 `Schedule::run()` llama a los dos seguidos; en la fase 3 el planificador podrá mover los `apply()` a las barreras sin tocar los sistemas.
  - **Cómo llega el callable al nodo:** `add` deduce `F` con una referencia universal y crea `SystemNode<F, Terms...>` con `F` tal cual. Un lvalue da `F = Lambda&`: el constructor del nodo (`F&&`) lo acepta y lo copia. Un rvalue da `F = Lambda` y se mueve. Instanciar el nodo con `std::decay_t<F>` rompería el caso lvalue, porque `F&&` en una plantilla de clase no es una referencia universal.
  - **`Schedule`:** guarda un `World*` (se puede mover, como `Query` y `CommandBuffer`) y un `std::vector<std::unique_ptr<SystemBase>>` en orden de registro. Al crecer el vector solo se mueven los punteros; los nodos no cambian de dirección. No se puede copiar; el movimiento es el generado por el compilador.
  - **Comprobaciones:**
    - la firma, al compilar: `std::is_invocable_v<std::decay_t<F>&, Query<Terms...>&, CommandBuffer&, const World&>`, con el callable como lvalue no `const`, que es como lo llama el nodo (una lambda `mutable` debe pasar). Con una lambda genérica (`auto& q`), un error dentro de su cuerpo aparece antes que la aserción;
    - los términos, por las aserciones de `Query`;
    - en debug: nombres repetidos en un mismo `Schedule`, y un flag `running` (no atómico: un `Schedule` se ejecuta en un solo hilo) que impide llamar a `add` o a `run` desde dentro de un sistema.
  - **Coste:** dos llamadas virtuales por sistema y frame, fuera del bucle de entidades. Dentro del nodo el tipo del sistema se conoce y la llamada se puede inlinear. Pendiente de medir en la #20 con un `Schedule` de sistemas vacíos.
  - **Limitación conocida:** un sistema puede capturar el `World&` y hacer cambios estructurales directos fuera de un `each`. No se detecta (solo dentro de una iteración, con `iterating`); queda documentado en `add`. Detectarlo exigiría otro contador en `World`.
  - **Sin hacer en esta issue:** varias queries por sistema, quitar o desactivar sistemas, leer los términos de `S::Terms`, medir el tiempo de cada sistema por su nombre.

### D-14 — Singletons: almacén en el `World` y declarados en los términos del sistema
- **Estado / Fase / Fecha:** Aceptada · Fase 2 · 2026-12-11
- **Contexto:**
  - Hay datos de los que existe uno solo por mundo y que leen muchos sistemas: el tiempo del frame, la entrada, la cámara, el mapa del RTS (para el pathfinding) o la configuración de la partida.
  - Hoy no tienen un sitio en el ECS. O se capturan en la lambda del sistema, y entonces quedan fuera del ECS, el planificador no los ve y pueden quedar colgando si mueren antes que el `Schedule` (D-13), o se crea a mano una entidad con ese componente y se busca con una query.
  - En el ECS usado en el curso anterior, los singletons eran una lista de tipos en compilación (`MP::Typelist`) que el motor guardaba en una `std::tuple`, y se accedía con `std::get`. Es sencillo y no cuesta nada, pero obliga a conocerlos al compilar.
  - **Restricciones:**
    - los tipos son abiertos y se registran en ejecución, y `World` no es una plantilla (D-03);
    - en la fase 3 el planificador tiene que saber qué singletons lee y escribe cada sistema (D-10). Como casi todos los sistemas leen el tiempo o la entrada, un solo sistema que los escriba obliga a ejecutar los demás después: son una fuente de conflictos importante;
    - sin excepciones (D-12).
- **Opciones:**
  - **Dónde se guardan:**
    - **a) Tupla en compilación** (el ECS del curso anterior): no cuesta nada, pero `World` pasaría a ser una plantilla con la lista de singletons. Choca con D-03.
    - **b) Componente en una entidad única** (como flecs, donde un singleton es un componente añadido a su propia entidad): reutiliza arquetipos, queries y command buffers sin código nuevo, y el planificador lo ve como un componente más. A cambio, cada singleton ocupa un arquetipo y un chunk de 16 KB, el acceso pasa por la tabla de entidades y uno más grande que un chunk no cabe.
    - **c) Almacén aparte en el `World`, de tipo a objeto** (como `ctx()` en EnTT o los `Resources` de Bevy): independiente de los arquetipos y con acceso O(1).
  - **Memoria del almacén (si se elige c):**
    - **Vector de bytes:** al crecer mueve los objetos, lo que invalida las referencias que tengan los sistemas y obliga a guardar una función de movimiento por tipo.
    - **Una reserva por objeto (`unique_ptr`):** direcciones estables y muy simple, pero cada singleton queda en un sitio distinto del heap.
    - **Arena propia por bloques:** direcciones estables, una reserva por bloque y los singletons juntos en memoria. Hay que gestionar la alineación de cada tipo, llamar a los destructores (una función de borrado por tipo, como en el `CommandBuffer`) y reservar aparte los que no quepan en un bloque. No libera huecos sueltos.
    - Un singleton se lee una vez por sistema y frame, no una vez por entidad, así que la localidad en caché importa poco. Lo que decide es que las direcciones sean estables.
  - **Identificación:**
    - con los IDs del registro de componentes: comparte `MAX_COMPONENTS` y los bitsets de arquetipo, que crecerían sin necesidad;
    - con un contador propio de IDs densos: el almacén es un `std::vector<void*>` indexado por el ID del singleton.
  - **Cómo los pide un sistema:**
    - **i) Libremente, a través del `const World&`** (`world.getSingleton<T>()`): no cambia `Schedule`, pero el planificador no lo ve (el mismo problema que anota D-13) y solo permite leer.
    - **ii) Declarados en los mismos términos que la query** (por ejemplo, `add<CPhysics, const CTransform, Singleton<const Time>>`): un solo sitio para declararlo todo, pero el nodo tiene que separar los términos con metaprogramación antes de crear la query.
    - **iii) Declarados en una lista aparte** y recibidos como un parámetro más del sistema: más explícito, pero cambia la firma fija de D-13.
    - En los tres casos, `const T` significa lectura y `T` escritura, como en los términos de la query.
  - **Cómo llegan al cuerpo del sistema (con ii):**
    - **Con un getter en la query** (`q.template singleton<const Time>()`): no cambia la firma, pero cada singleton se escribe dos veces (en `add` y en el getter), y con `auto& q` hace falta la palabra `template`.
    - **Como parámetros del sistema**, después de los tres fijos y en el orden de declaración (como `Res<T>` en Bevy, o los términos singleton de flecs, que llegan a la función del sistema): se declara una sola vez y la firma de la lambda muestra lo que usa el sistema. A cambio, la firma deja de ser totalmente fija.
  - **Creación y vida:**
    - solo al iniciar, antes del primer `run`, o en cualquier momento (directamente en `World` o con el `CommandBuffer`);
    - si se pueden quitar o viven lo mismo que el `World`.
  - **Si se pide uno que no existe:** `SWELTER_ASSERT` (D-12), o devolver un puntero nulo para los opcionales.
- **Decisión:**
  - **c) Almacén aparte en el `World`**, de tipo a objeto. a) choca con D-03, y b) gasta un arquetipo y un chunk en cada singleton.
  - **Memoria: una arena propia por bloques.** Las direcciones son estables, así que una referencia a un singleton sigue siendo válida aunque se creen otros.
  - **Registro de IDs propio**, separado del de componentes: no consume `MAX_COMPONENTS` ni hace crecer los bitsets de arquetipo, y el almacén se indexa directamente por ID.
  - **Se pueden crear en cualquier momento.** El Doxygen avisa de que crearlos mientras se ejecutan los sistemas es responsabilidad de quien usa la API.
  - **No se pueden quitar:** viven hasta que se destruye el `World`. Una arena no libera huecos sueltos, y quitarlos dejaría referencias colgando en los sistemas.
  - **Pedir uno que no existe es un error de programación:** `SWELTER_ASSERT` (D-12), sin variante que devuelva un puntero nulo. Si se pide uno que no existe, casi seguro que se olvidó crearlo.
  - **Cómo los pide un sistema: ii) declarados en los términos de `add`, con un envoltorio `Singleton<T>`, y recibidos como parámetros del sistema** (2026-12-12):
    ```cpp
    schedule.add<CPhysics, const CInput, Singleton<const Time>, Singleton<const Input>>("movement",
        [](auto& q, CommandBuffer&, const World&, const Time& time, const Input& input) {
            q.each([&](CPhysics& p, const CInput&) {
                if (input.right) p.vx += 10.0f * time.dt;
            });
        });

    schedule.add<Singleton<Time>>("time",   // solo un singleton, sin entidades
        [&clock](auto&, CommandBuffer&, const World&, Time& time) { time.dt = clock.restart(); });
    ```
    - Es el mismo patrón que `With<T>` y `Without<T>`: un envoltorio que marca un término que no es un dato de las entidades.
    - `Singleton<const T>` es de lectura y `Singleton<T>` de escritura, como en los términos de la query.
    - Cada singleton se escribe una sola vez en `add` y llega como una referencia más, en el orden de declaración, después de los tres parámetros de D-13. Es lo mismo que hace `each` con los términos de la query, pero a nivel de sistema.
    - El `Schedule` ve todos los accesos del sistema. Se descarta i) (acceso libre por el `const World&`) porque el planificador no lo ve y no permite escribir, y iii) (una lista aparte) porque repite los tipos. Se descarta el getter en la query porque obliga a escribir cada singleton dos veces.
  - **Comprobaciones al compilar**, porque los términos se conocen en ese momento:
    - la firma, con la misma aserción `is_invocable` de `add` (D-13), que ahora incluye una referencia por singleton. Pedir `Time&` de uno declarado `Singleton<const Time>` no compila: no se puede enlazar un `const Time` a un `Time&`;
    - declarar el mismo singleton dos veces (`Singleton<Time>` y `Singleton<const Time>`).
  - **Comprobación en ejecución:** que cada singleton declarado exista cuando se ejecuta el sistema (`SWELTER_ASSERT`). Puede crearse después de registrar el sistema, así que el nodo no lo busca al construirse sino en cada `run()`, en la tabla del `World` (O(1)).
- **Consecuencias:**
  - `Query` no sabe nada de singletons: `SystemNode` separa los términos de `add` en los de componentes, con los que crea la query, y los `Singleton<>`, que busca en el `World` y pasa al sistema.
  - Un sistema sin términos de componentes (como `"time"`) sigue recibiendo un primer parámetro, que es una query vacía: no busca arquetipos, y `each` y `eachChunk` no compilan. Hay que permitir `Query<>` en ese caso, porque hoy la aserción de query vacía lo rechaza.
  - La firma de D-13 pasa a ser `(Query&, CommandBuffer&, const World&, Singletons&...)`: los tres parámetros fijos y una referencia por cada `Singleton<>`, en el mismo orden.
  - Si el usuario recibe un singleton por valor (`Time time` en vez de `Time& time`), compila, pero trabaja con una copia y sus escrituras se pierden. Es la misma trampa que ya tiene `each`; se documenta en `add`.
  - `SystemBase` necesita bitsets de lectura y escritura de singletons aparte de los de componentes, porque los IDs son de registros distintos.
  - `World` tiene también un acceso directo a los singletons (`emplaceSingleton`, `getSingleton`) para el código de fuera de los sistemas: la inicialización, el bucle principal o los tests. Un sistema podría saltarse la declaración leyendo por su `const World&`. No se impide: es la misma limitación que anota D-13 para `get`, y se documenta.
  - El `World` destruye los singletons al destruirse, llamando al destructor de cada uno.
  - Un singleton que no se usa ocupa memoria hasta el final. Se acepta: hay pocos y viven toda la partida.
  - Sin la variante nula, un singleton opcional tiene que existir siempre, aunque sea con un estado "vacío" propio.
  - Fase 3: crear un singleton mientras otros hilos leen el almacén es una carrera de datos si la tabla `ID → dirección` crece. Habrá que limitarlo a las barreras o reservar la tabla por adelantado.
    - **Resuelto (2026-12-21, #43): se reserva la tabla por adelantado.** Pasa de `std::vector<void*>` a un array fijo de `MAX_SINGLETONS` punteros (512 B por `World`), que empiezan a `nullptr` y nunca se realojan. Crear un singleton mientras los sistemas leen otros ya no es una carrera: son casillas distintas de una tabla que no se mueve, y la arena no mueve los objetos que ya tiene.
    - Sigue sin estar sincronizado crear dos singletons a la vez en el mismo `World` (la arena no lo está), y crear `T` mientras un sistema lee `T` es un error del usuario: el sistema tiene que encontrarlo ya creado. Las aserciones solo comprueban que la casilla esté vacía al crear y ocupada al leer.

---

## Fase 3 — Multihilo

### D-10 — Paralelismo: job system y planificación de sistemas
- **Estado / Fase / Fecha:** Aceptada · Fase 3 · 2026-12-13
- **Contexto:**
  - El ECS de la fase 2 se ejecuta en un solo hilo. La máquina de medida tiene 8 P-cores con Hyper-Threading y 12 E-cores (D-01), y un RTS tiene miles de entidades que se actualizan cada frame.
  - La fase 2 dejó preparado:
    - el chunk como unidad de trabajo y `eachChunk` como base de la iteración (D-05, D-08);
    - los modos de acceso de cada sistema: bitsets de componentes y de singletons que lee y escribe (D-13, D-14);
    - `run()` y `apply()` separados, para que el planificador mueva los `apply()` (D-13);
    - la reserva de un ID separada de la creación de la entidad (D-11).
  - **Restricciones:**
    - **resultado determinista:** el lockstep del RTS necesita el mismo mundo con 1 o con N hilos (D-09);
    - sin excepciones (D-12);
    - plazo del TFG: la fase 3 tiene que estar a finales de febrero de 2027.
  - Issue #40, con las sub-issues #41 (esta decisión) a #46.
- **Opciones:**
  - **A) Qué se paraleliza** (ejemplo de frame de un RTS: `Input` → `AI` → `Movement` → `Collision` / `RenderPrep` → `Damage`):
    - **A1) Dentro de un sistema** (paralelismo de datos): los sistemas van en orden y cada uno reparte los chunks de su query entre los hilos. Lo hacen flecs (cada sistema del *pipeline* reparte sus entidades entre todos los hilos), Unity DOTS (`ScheduleParallel` de `IJobEntity` / `IJobChunk`) y Bevy (`Query::par_iter`). Escala con el número de entidades y no cambia el orden de los sistemas, así que el determinismo es fácil. A cambio, hay una barrera entre sistemas y un sistema pequeño deja los demás hilos parados.
    - **A2) Entre sistemas** (paralelismo de tareas): los sistemas que no chocan en sus accesos se ejecutan a la vez, según un grafo de dependencias. Lo hace el *executor* de Bevy, y la clase `organizer` de EnTT construye ese grafo a partir de las firmas de los sistemas (sin ejecutarlo). Aprovecha los huecos entre sistemas pequeños, pero está limitado por el número de sistemas independientes: las cadenas como `Input` → `AI` → `Movement` son secuenciales, y si un sistema es la mayor parte del frame, la ganancia es pequeña.
    - **A3) Las dos cosas:** el grafo decide qué sistemas van a la vez, y cada sistema grande reparte además sus chunks (Unity DOTS, Bevy).
  - **B) Job system:**
    - **B1) Una librería** (Taskflow, enkiTS, oneTBB): probada y rápida, pero añade una dependencia a una librería autocontenida y quita la parte que más se aprende.
    - **B2) Pool propio con una cola compartida:** N hilos, una cola protegida por un `std::mutex` y una `std::condition_variable` para dormir los hilos sin trabajo. Sencillo de razonar y de depurar; si los trabajos son muy pequeños, los hilos se pelean por el mutex. Un trabajo de un chunk de 16 KB tarda microsegundos y coger un mutex sin contención, decenas de nanosegundos, así que en principio basta.
    - **B3) *Work stealing*:** una cola por hilo (la *deque* de Chase-Lev, sin locks); cada hilo saca de un extremo de la suya y, cuando se queda vacío, roba del otro extremo de la de otro. Casi sin contención y con mejor localidad en caché, pero difícil de hacer bien (orden de memoria). Lo usan el job system de Unity, las *task pools* de Bevy y oneTBB.
  - **C) Qué hace el hilo que espera a sus trabajos:**
    - **C1) Se bloquea:** lo más sencillo, pero desperdicia un núcleo y puede bloquear el programa para siempre si un trabajo espera a subtrabajos y todos los hilos del pool están esperando.
    - **C2) Ayuda:** mientras sus trabajos no acaban, coge trabajos de la cola y los ejecuta. Usa todos los núcleos y evita ese bloqueo. Lo hacen Unity (`JobHandle.Complete()` en el hilo principal), oneTBB, enkiTS y Bevy.
  - **D) Granularidad:**
    - **un chunk por trabajo:** reparte bien, pero con 1M de entidades son unos 1.200 trabajos, y en un sistema ligero gestionar un trabajo puede costar más que ejecutarlo;
    - **lotes de chunks:** menos gestión, pero un lote lento deja a los demás hilos esperando. Bevy calcula el tamaño del lote con el número de entidades y de hilos;
    - **mundos pequeños:** con pocos chunks no compensa despertar a los hilos.
  - **E) Grafo de sistemas:**
    - **E1) Cuándo se construye:** al registrar los sistemas (fijo) o cada frame. Los sistemas y sus accesos no cambian después de registrarse.
    - **E2) Orden entre dos sistemas que chocan:**
      - **sin definir, salvo que el usuario lo diga** (Bevy: `.before()`, `.after()`; avisa de las "ambigüedades"): el orden puede cambiar entre ejecuciones, así que no es determinista;
      - **dependencias escritas por el usuario:** más trabajo y más errores;
      - **el orden de registro:** el que se registró antes va antes, como en el `Schedule` secuencial (Unity también ejecuta sus sistemas en un orden fijo y deduce las dependencias de sus jobs de los componentes que leen y escriben).
  - **F) Cuándo se aplican los command buffers:** aplicar un buffer es un cambio estructural que puede mover filas de cualquier arquetipo, así que mientras se aplica no puede ejecutarse ningún sistema. Si cada sistema aplicara al terminar, como en la fase 2, todo sistema con comandos sería una barrera completa y no habría paralelismo entre sistemas.
    - **F1) En puntos de sincronización fijos**, por ejemplo al final del frame (los *EntityCommandBufferSystem* de Unity, como `EndSimulation`): sencillo y predecible, pero un sistema no ve los cambios estructurales de los anteriores hasta el frame siguiente.
    - **F2) Barreras automáticas** donde hagan falta (Bevy y flecs, de forma parecida): mantiene casi el comportamiento de la fase 2, pero un cambio estructural puede afectar a cualquier query, así que casi todo sistema posterior necesitaría la barrera.
    - **F3) Mixto:** F1 por defecto y barreras explícitas entre grupos de sistemas (etapas).
  - **G) Medición en el CPU híbrido** (D-01): ya no se puede fijar el proceso a un solo núcleo. Solo P-cores (CPUs 0–15) da la curva de escalado limpia; todos los núcleos mezcla núcleos de velocidad muy distinta (un E-core tarda ×1,7–2).
- **Decisión:**
  - **A3) Paralelismo dentro de los sistemas y entre sistemas**, en ese orden: primero dentro de un sistema (#44), que da la mayor ganancia con menos riesgo y ya es un ECS multihilo completo, y después entre sistemas (#45).
  - **B2) Pool de hilos propio con una cola compartida**, para aprender cómo funciona y tener una referencia sencilla que medir. **B3 (*work stealing*) al final de la fase**, como mejora medida con un A/B frente a B2. Se descarta B1: Swelter sigue sin dependencias, y el job system es una de las partes centrales del TFG.
  - **C2) El hilo que espera ayuda**, ejecutando trabajos de la cola hasta que acaban los suyos.
  - **D) Granularidad calculada con el número de chunks:**
    - por debajo de un umbral de chunks, el sistema se ejecuta en el hilo que lo llama, sin despertar a los *workers*;
    - por encima, los chunks se reparten en lotes, con unos cuantos lotes por hilo para equilibrar la carga; si hay pocos chunks para eso, un chunk por trabajo;
    - el umbral y el número de lotes por hilo se eligen midiendo (#46). De paso se vuelve a medir 16 KB frente a 32 KB, como deja anotado D-05.
  - **E1) Grafo fijo:** se construye al registrar los sistemas, y cada frame solo se recorre.
  - **E2) Entre dos sistemas que chocan, va antes el que se registró antes:**
    - dos sistemas chocan si uno escribe un componente o un singleton que el otro lee o escribe (bitsets de D-13 y D-14);
    - hay una arista de A a B solo si chocan y A se registró antes. Como todas las aristas van de un sistema anterior a uno posterior, **el grafo no puede tener ciclos**, sin comprobarlo;
    - el resultado es el mismo que el del `Schedule` secuencial de la fase 2, sin que el usuario escriba dependencias.
  - **F3) Command buffers aplicados en barreras:**
    - empezando por **F1**: por defecto, una barrera al final de cada `run()` del `Schedule`;
    - después, barreras explícitas para separar el frame en etapas cuando un sistema necesite ver en el mismo frame los cambios estructurales de otros;
    - en cada barrera, los buffers se aplican **en el orden de registro de los sistemas**;
    - dentro de un sistema paralelo, cada hilo graba en su propio buffer y cada comando lleva una clave estable (el índice del chunk, como el `sortKey` del `EntityCommandBuffer.ParallelWriter` de Unity). Se ordenan por esa clave antes de aplicar, así que el resultado no depende de qué hilo ejecutó cada chunk (D-09).
  - **G) Se mide de las dos formas:** solo con P-cores (escalado de 1 a 8 hilos, la curva limpia) y con todos los núcleos (el efecto de los E-cores, que además es un argumento para B3).
- **Consecuencias:**
  - **Cambio de comportamiento respecto a la fase 2:** hoy un sistema ve los cambios estructurales de los que se ejecutaron antes en el mismo frame. Con F1 los verá en el frame siguiente, salvo que haya una barrera entre los dos. Para un RTS es aceptable, pero cambia la documentación de `Schedule::run` (D-13) y los tests que comprueban ese orden.
  - Los cambios de **valores** de componentes se siguen viendo al momento, porque no pasan por el command buffer. Por eso el grafo es necesario: un sistema que lee `Position` tiene que esperar al que la escribe.
  - Con C2, un hilo que espera puede ejecutar trabajos de otro sistema. Un trabajo no debe quedarse bloqueado esperando algo que solo puede hacer otro trabajo, salvo con la espera de C2.
  - Lo que un sistema lee por su `const World&` (por ejemplo, `get<T>` de otra entidad) no está en sus bitsets, así que el planificador no lo ve (D-13). Hay que documentarlo o restringirlo (#43).
  - Hace falta que el mundo sea seguro con hilos (#43): el `ChunkPool` global, los registros, `reserveEntity`, la actualización de las queries antes de lanzar los trabajos (D-08) y los singletons, que solo se crean fuera de la ejecución en paralelo (D-14).
  - Lo que queda para las issues de implementación: el número de *workers* por defecto y la API exacta de la iteración paralela y de las barreras.
  - Con 1 hilo, el resultado y el rendimiento tienen que ser los de la fase 2: se mide con un A/B (`ab_benchmarks.ps1`).
- **Trabajos anidados y profundidad del stack (2026-12-19, #42):**
  - **Funcionan sin cambiar el pool:** un trabajo puede llamar a `submit` y `wait`, o a `parallelFor`, dentro de su función. Con C2 nunca se quedan todos los hilos bloqueados: el que espera ejecuta trabajos de la cola, incluidos los hijos que acaba de lanzar. Hay dos formas válidas:
    - el padre usa **su propio contador** y hace `wait` antes de volver;
    - los hijos usan **el contador del padre** y el padre vuelve sin esperar. Es seguro porque `executeJob` resta 1 al contador como último paso: mientras el padre se ejecuta, su contador no puede llegar a 0, así que todos los hijos se suman antes.
    - Lo comprueban los tests de estrés de `tests/test_job_system.cpp`, con 0, 1 y 4 *workers*.
  - **El límite es el stack:** el `wait` que ayuda ejecuta cada trabajo dentro de su propia llamada, así que, si ese trabajo también espera, las esperas se apilan. Con la cola FIFO de B2, el hilo que espera coge el trabajo **más antiguo**, que suele ser otro padre y no uno de sus hijos. Por eso la profundidad crece con **el número de padres en cola**, no con lo anidado que esté el código.
  - **Medición** (GCC en Linux, 4 *workers*, stack de 8 MB; cada padre hace un `parallelFor(64, 4)` y el hilo principal espera a todos). Profundidad máxima de esperas apiladas en un hilo, en varias ejecuciones:

    | Padres en cola | Profundidad máxima |
    |---|---|
    | 100 | 34–60 |
    | 1 000 | 217–254 |
    | 10 000 | 2 134–2 451 (≈1,4 MB de stack en debug) |
    | 100 000 | desborda el stack (*segfault*) |

    - Cada nivel ocupa unos **576 B en debug** (`-O0`) y unos **320 B en release** (`-O2`).
    - **Con 0 *workers*** sale el peor caso: la profundidad es el número de padres. En un árbol binario (cada trabajo lanza 2 hijos y espera) es el número de hojas: un árbol de profundidad 10 da 1 024 niveles (≈511 KB en debug).
    - En otros sistemas el stack de cada hilo es menor: **1 MB por defecto en Windows** (opción `/STACK` del enlazador de MSVC) y 512 KB en los hilos secundarios de macOS. Ahí el límite llega antes (no medido).
  - **Lectura:**
    - En Swelter, los padres serán los sistemas que lance el planificador (#45), y cada uno hará su `parallelFor` sobre los chunks (#44): decenas de padres, no miles. La profundidad se queda en decenas de niveles y no hay problema. Por eso los tests anidados usan pocos padres a propósito.
    - Se probó a que el hilo que espera coja el trabajo **más nuevo** en vez del más antiguo: 10 000 padres → 108 niveles y 100 000 → 998. Lo reduce pero no lo quita, y cambia el orden de la cola para todos. **Descartado:** la solución de verdad es **B3** (*work stealing*), donde cada hilo saca primero lo último que metió en su propia cola (LIFO), es decir, sus propios hijos, y solo roba lo más antiguo de las colas de otros. Es otro argumento para B3, junto al de los E-cores (G).
    - Se mantiene la regla de esperar a todos los trabajos antes de destruir el pool: si un trabajo pendiente lanza hijos mientras el pool se destruye, salta la aserción de `enqueue`. Con D-15 no pasa en la práctica, porque el pool se destruye con el último `World` y cada sistema espera a sus trabajos antes de volver.

### D-15 — `JobSystem`: un pool por proceso con ciclo de vida gestionado por el `World`
- **Estado / Fase / Fecha:** Aceptada · Fase 3 · 2026-12-16
- **Contexto:**
  - El pool de D-10 tiene que existir una sola vez en el programa: dos pools competirían por los mismos núcleos, con más hilos que núcleos y peor rendimiento que uno solo.
  - Lo van a usar piezas distintas: la iteración paralela de las queries (#44), el planificador de sistemas (#45) y los trabajos anidados.
  - El orden de arranque y de parada importa:
    - los *workers* tienen que arrancar **después** de saber cuántos hilos usar (configuración, D-01 G);
    - tienen que terminar (`join`) **antes** de destruir los arquetipos, los chunks y el `ChunkPool`, porque un trabajo en marcha puede estar usándolos.
  - Swelter es una librería: el usuario crea un `World` y ejecuta sistemas. No debería tener que saber que existe un pool, ni acordarse de arrancarlo y pararlo.
  - No confundir con los singletons de D-14: aquellos son datos del juego guardados en el `World`; esto es una pieza de la infraestructura del ECS.
- **Opciones:**
  - **a) Sin instancia global:** quien crea el `JobSystem` lo pasa por referencia a todo el que lo necesite. Control total del ciclo de vida, pero la referencia tiene que viajar por muchas capas y nada impide crear un segundo pool.
  - **b) Singleton de Meyers** (`static` local dentro de `get()`): una sola instancia y segura con hilos al crearla. Pero:
    - arranca en el primer uso, que puede llegar antes de configurar el número de hilos o en mitad de un frame;
    - se destruye al salir del programa, en el orden inverso de construcción de los `static`, que no se controla: puede hacer el `join` cuando el `ChunkPool` u otros globales ya se han destruido, o no hacerlo hasta después de `main`;
    - no se puede reiniciar con otro número de hilos (tests, benchmarks de escalado).
  - **c) Singleton con ciclo de vida explícito y público:** el usuario llama a `Initialize` y `Shutdown`. Controla el orden, pero obliga al usuario a conocer el pool y a no olvidar ninguna de las dos llamadas.
  - **d) Singleton con ciclo de vida explícito gestionado por el `World`:** el mismo singleton de c), pero `Initialize` y `Shutdown` son internos y los llama el `World` contando cuántos mundos hay vivos.
- **Decisión:** **d)**, con estas reglas:
  - **Constructor privado** y **copia y movimiento borrados**: nadie puede crear un segundo pool ni moverlo de dirección (los *workers* guardan un puntero a él).
  - **`Initialize` y `Shutdown` son API interna** de la librería, no pública.
  - **El `World` cuenta referencias:**
    - al construirse, suma 1 al número de mundos vivos; si pasa **de 0 a 1**, llama a `Initialize`;
    - al destruirse, resta 1; si pasa **de 1 a 0**, llama a `Shutdown`, que vacía la cola y hace el `join` de los *workers*.
    - La comprobación del contador y la llamada a `Initialize` o `Shutdown` van **juntas bajo un mutex**. Con un atómico solo no basta: dos mundos que se crean a la vez desde hilos distintos podrían ver los dos el 0, o uno podría usar el pool mientras otro aún lo está iniciando.
    - El `Shutdown` del destructor del `World` ocurre antes de que se destruyan sus arquetipos y chunks, así que ningún trabajo puede quedar usándolos.
  - **`Get()`** devuelve la instancia y hace una aserción si no hay ningún `World` vivo (pool no iniciado).
  - **Configuración por defecto: núcleos físicos − 1** *workers*. El hilo que crea el mundo es el que espera y ayuda (D-10 C2), así que con eso queda un hilo por núcleo físico.
    - Una **función pública opcional** permite fijar el número de *workers* antes de crear el primer `World`. Llamarla con un `World` vivo es un error (aserción, D-12): el pool ya está en marcha con otra configuración.
  - **El planificador (#45) y la iteración paralela (#44) reciben el `JobSystem&`** del `World` que los ejecuta, en vez de llamar a `Get()` por todas partes.
- **Consecuencias:**
  - El usuario no ve el pool: crea mundos y los destruye, y el orden correcto de parada sale solo.
  - **Núcleos físicos:** `std::thread::hardware_concurrency()` devuelve núcleos **lógicos** (con Hyper-Threading cuenta dos por cada P-core), así que no sirve tal cual. Se obtienen con **una sola función interna** que elige su implementación según el sistema operativo con macros de preprocesador:
    - Windows, Linux y macOS preguntan cada uno a su sistema operativo por los núcleos físicos;
    - en cualquier otra plataforma, o si la consulta falla, se usa `hardware_concurrency()` como respaldo (y, si devuelve 0, se trata como 1 núcleo).
    - En la máquina de medida (D-01), 8 P-cores con HT y 12 E-cores son 20 físicos y 28 lógicos, así que por defecto serían 19 *workers*; para la curva limpia de D-10 G el benchmark fija el número.
  - Con un solo núcleo, el valor por defecto es 0 *workers*: todo lo ejecuta el hilo que espera (paso 4 del job system).
  - **Tests:** cada test que crea un `World` arranca el pool y lo para al destruirlo; para probar otro número de hilos, se fija la configuración antes de crear el mundo. Los tests del propio pool, que no usan `World`, crean sus pools directamente: cuando está definida la macro **`SWELTER_TEST`**, el `JobSystem` expone un **constructor público** como el de los pasos 1 a 4 (con el número de *workers*), y el destructor hace la parada. Así pueden crear pools de 0, 1, 4 u 8 *workers* sin tocar el global.
    - `SWELTER_TEST` solo la define el target `hsecs_tests` en CMake. No se usa `SWELTER_DEBUG`, porque esa macro está activa en las builds de debug de los usuarios (D-12) y les abriría el constructor, rompiendo la regla de "uno por proceso".
    - Se descarta una clase amiga de acceso para tests: obligaría a pasar por el global y a iniciarlo y pararlo en cada test, cuando lo que se prueba es el pool en sí.
    - Todas las unidades de compilación del ejecutable de tests ven la misma macro, así que la clase es la misma en todo ese programa.
  - **Benchmarks:** se mantiene un `World` vivo durante toda la medición. Si no, cada iteración que crea y destruye un mundo pagaría arrancar y parar todos los hilos, y eso no es lo que se quiere medir.
  - Crear y destruir el único mundo muchas veces es caro (arrancar y parar hilos cada vez). En un juego normal pasa una vez; si algún día hace falta, se puede mantener el pool vivo un tiempo extra.
  - Coste: un estado global en la librería y un mutex en la creación y destrucción de mundos, que no están en ningún camino caliente.
  - **Trabajo futuro:** cuando Swelter se integre en el motor HeatStroke, será el motor quien gestione el ciclo de vida del pool (el pool será del motor, compartido con otros subsistemas, y el `World` lo recibirá), y el conteo de mundos dejará de ser necesario.
