# DevLog — HeatStroke ECS

Registro de progreso diario del desarrollo del ECS de arquetipos con job system multihilo, dentro del TFG de HeatStroke Engine.

---

## 2026-12-13 (#42)

**Fase:** Fase 3 - ECS multihilo (job system)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- Rama `feature/42_job_system` y PR #48 a `sw/ecs/job_system/1.0`.
- Trabajo de ThreadSanitizer en la CI: Clang 18 con `-fsanitize=thread -O1 -g`, `halt_on_error=1` y los tests en Debug. Antes de los tests compila un canario (`tests/sanitizers/tsan_canary.cpp`, dos hilos que incrementan un `int` sin sincronizar) y comprueba que TSan lo detecta: si un día dejara de detectar carreras, la CI fallaría en vez de pasar en verde sin comprobar nada.
- `swelter/concurrency/jobsystem.hpp`, pasos 1 y 2 del job system:
  - `JobSystem` con N workers que duermen en un `condition_variable`. El destructor pone `stop` con el mutex cogido, hace `notify_all` y los `join`. No se puede copiar ni mover, porque los workers guardan `this`. 0 workers es válido.
  - `Job`: puntero a función, `void* ctx` y un rango `[begin, end)`, el mismo borrado de tipos que `ComponentInfo` y `CommandBuffer`.
  - Cola FIFO (`std::deque<Job>`) protegida por el mismo mutex que `stop`. `submit` mete el trabajo con el mutex cogido y despierta a un worker con `notify_one`.
  - `workerLoop` en bucle: espera a "hay trabajo o hay que parar", copia el `Job`, suelta el mutex y lo ejecuta fuera. Al destruir el pool se vacía la cola antes de salir.
- Suite `JobSystem` (7 tests): arrancar y parar, 0 workers, 200 pools de 8 creados y destruidos, que se ejecutan los 1000 trabajos, un vector no atómico escrito desde 4 workers (*happens-before*), el orden FIFO con 1 worker y `submit` desde 4 hilos a la vez. Todo en verde en las 8 configuraciones y con TSan.

### Decisiones de diseño
- El trabajo se ejecuta fuera del mutex: dentro, los workers irían de uno en uno, y un trabajo que hiciera `submit` se bloquearía para siempre esperando un mutex que ya tiene su hilo.
- Al destruir el pool se ejecuta lo que quede en la cola en vez de descartarlo: lo que se envía, se hace. Es también lo que permite probar este paso sin tener todavía `wait`.
- `stop` es un `bool` normal y no un `atomic`: solo se toca con el mutex cogido, igual que la cola. Una sola regla para todo lo compartido.
- `submit` en un pool que se está destruyendo es un error de quien llama: `SWELTER_ASSERT`, comprobado dentro del mutex.
- `notify_one` en `submit` y `notify_all` en el destructor: un trabajo nuevo solo necesita un worker, pero al cerrar tienen que enterarse todos.

### Problemas / bloqueos
- Definí las funciones de `JobSystem` fuera de la clase y sin `inline` en un header: el enlazador encontraba una copia por cada `.cpp` de los tests ("multiple definition").
- Al renombrar la carpeta `concurrence` a `concurrency` se quedó el include viejo en `swelter.hpp`.
- En el primer test de `submit` comprobaba el contador antes de destruir el pool (los trabajos todavía no habían acabado), y el contador estaba declarado después del pool: se destruía antes que él y los trabajos pendientes escribían en memoria ya liberada.
- El test FIFO usaba 4 workers: varios `push_back` a la vez sobre el mismo `std::vector` perdían elementos y la STL de debug paró el programa con un acceso fuera de rango.
- Las tareas de VS Code desaparecieron: `.vscode` dejó de estar en git en la #35 y git borra un fichero de la carpeta al pasar a un commit en el que ya no está. Recuperadas del historial.

### Aprendizajes
- Una función definida fuera de la clase en un header necesita `inline`; dentro de la clase ya lo es. Es la regla de una sola definición (ODR).
- Las variables locales se destruyen en orden inverso a como se declaran: lo que usa un trabajo (`ctx`) tiene que declararse antes que el pool.
- Un `condition_variable` siempre con condición y con el dato compartido cambiado con el mutex cogido: si no, se pierden avisos o hay despertares falsos.
- El mutex de la cola y el `join` crean las relaciones *happens-before*: lo que se escribe antes de `submit` lo ve el worker, y lo que escribe el worker lo ve quien hace el `join`, aunque no sea atómico.
- Un test de concurrencia que pasa no demuestra nada si la herramienta que debería encontrar el fallo no funciona: de ahí el canario de TSan.
- Cada header tiene que incluir lo que usa; si compila solo porque otro header lo incluyó antes, se rompe al incluirlo solo.

### Próximos pasos
- Paso 3: contador de trabajos (`JobCounter`) y `wait`, para esperar a un grupo de trabajos sin destruir el pool.
- Paso 4: que `wait` ayude ejecutando trabajos (C2) y que funcione con 0 workers.
- Pasos 5 y 6: `parallelFor` por lotes y trabajos anidados. Después, Doxygen.

---

## 2026-12-12 – 2026-12-13 (#38, #39, #41)

**Fase:** Fase 2 → Fase 3 (CI, v0.1.1 y diseño del multihilo)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- PR #37 de `sw/ecs/arctype/1.0` a `main`, mergeada.
- CI con GitHub Actions (PR #38): GCC 14 y Clang 18 en Ubuntu, MSVC y MinGW en Windows, cada uno en Debug y Release. Compila con los warnings como errores, pasa los tests, instala la librería y compila un consumidor aparte (`tests/consumer`) con `find_package` y sin excepciones. Badge en el README.
- v0.1.1 (PR #39): arreglo para Clang 18, que se caía compilando `Schedule::add`, y la CI. Tag y Release publicadas.
- Descripción y topics del repositorio en GitHub.
- Planificación de la Fase 3: issue padre #40 y sub-issues #41 a #46 (decisión, job system, thread safety, queries paralelas, scheduler, benchmarks y v0.2.0).
- D-10 escrita y aceptada (#41, PR #47), con las opciones comparadas con Unity DOTS, Bevy, flecs, EnTT, oneTBB y enkiTS.

### Decisiones de diseño
- D-10:
  - primero paralelizar dentro de cada sistema y después entre sistemas;
  - thread pool propio con cola compartida (mutex + `condition_variable`), y *work stealing* al final, medido con un A/B, sin librerías;
  - el hilo que espera ayuda;
  - granularidad según el número de chunks: por debajo de un umbral se ejecuta sin despertar workers;
  - grafo de sistemas fijo, creado al registrarlos; los que tienen conflicto se ejecutan en orden de registro;
  - command buffers aplicados en barreras y en orden de registro, con un buffer por hilo y una clave de orden dentro de los sistemas paralelos;
  - medir con solo P-cores y con todos los núcleos.
- La CI comprueba lo que promete el README: varios compiladores, uso con `find_package` y que compila sin excepciones.

### Problemas / bloqueos
- Clang 18 en la CI:
  - `-Wgnu-zero-variadic-macro-arguments` en `CHECK`;
  - una variable "set but not used" en un test;
  - un segfault del propio compilador con una lambda dentro de un *fold* dentro de una lambda plantilla, resuelto con una función miembro plantilla;
  - después, la captura de `this` sin usar cuando no hay singletons.
- En pwsh un paso con varios comandos no para cuando uno falla: un comando por paso.

### Aprendizajes
- Una CI con varios compiladores encuentra en un día cosas que en local no salen (aquí, un bug de Clang 18).
- `"" __VA_ARGS__` es la forma estándar de hacer opcional el mensaje de una macro, sin la extensión de GNU ni `__VA_OPT__`.
- Una versión de parche (0.1.1) es para arreglos que no cambian la API.

### Próximos pasos
- #42: job system con TSan en la CI.

---

## 2026-12-12 (#35)

**Fase:** Fase 2 - ECS de arquetipos (release v0.1.0)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- Issue #35 como sub-issue de la #21 y rama `feature/35_release_v0.1.0`: dejar Swelter listo para publicarlo en GitHub como librería.
- `swelter/assert.hpp` propio, sin dependencias: `SWELTER_ASSERT`, `SWELTER_RUN_TIME_ASSERT` (una expresión, que se evalúa también en release) y `SWELTER_WARN`, activadas con `SWELTER_DEBUG`, que por defecto sigue a `NDEBUG`. Los manejadores se pueden cambiar con `setAssertHandler` y `setWarningHandler`; después de una aserción fallida siempre va `std::abort`.
- Fuera `code/utils` (`log` y `warning`) y `code/mp`: los metaprogramas pasan a `swelter/detail/meta.hpp`. `With`, `Without` y `Singleton` quedan en `Swelter` y el resto en `Swelter::detail`. Ya no hay ningún include, macro ni namespace fuera de `Swelter`.
- Las 19 comprobaciones `#ifdef SWELTER_DEBUG` cambiadas a `#if`.
- El runner de tests usa su propio manejador: si salta una aserción, dice en qué test estaba y sale con código 1. Los avisos se descartan.
- `CMakeLists.txt` de librería:
  - target `INTERFACE` `Swelter::Swelter` con C++23;
  - tests, sandbox e instalación solo si Swelter es el proyecto principal (`PROJECT_IS_TOP_LEVEL`, CMake 3.21);
  - `install` y `export` con `SwelterConfig.cmake` y `SwelterConfigVersion.cmake` (`SameMinorVersion`).
- Probado desde un proyecto aparte con `add_subdirectory`, `FetchContent` y `find_package`. `find_package` acepta la 0.1 y rechaza la 0.2 y la 1.0.
- `swelter/version.hpp` como única fuente de la versión; el CMake la lee de ahí.
- `CHANGELOG.md` con el formato *Keep a Changelog*, y README reescrito: ejemplo, uso con CMake, configuración, tabla de rendimiento frente a EnTT y roadmap.
- Comprobación de benchmarks con un A/B intercalado (versión de antes, versión de antes con `-fno-exceptions` y v0.1.0) usando `git worktree`.
- Mensajes de los scripts y comentarios del CMake en inglés; `.vscode` fuera del repo.
- PR #36 mergeada, tag `v0.1.0` y Release publicada en GitHub. Comprobado con un proyecto vacío que descarga la v0.1.0 con `FetchContent` y compila el ejemplo del README.
- Fase 2 cerrada (#21).

### Decisiones de diseño
- Versión 0.1.0 y no 1.0: la API todavía cambiará con el job system. Mientras la versión mayor sea 0, una versión menor nueva puede romper la API, y por eso `find_package` pide la misma versión menor.
- Las aserciones son de la librería y no del motor: el usuario decide qué hacer con ellas cambiando el manejador (por ejemplo, mandarlas al log del motor), sin tener que cargar con el log de HeatStroke.
- Todo lo que no es API pública va en `Swelter::detail`.
- `-fno-exceptions` se quita de los flags del proyecto (D-12): hacía `CREATEWITH5CMPS` un 15–16 % más lento. Se compila con los flags por defecto, como lo hará casi cualquier usuario. Que Swelter compila sin excepciones se comprobará aparte (en la CI).
- Los nombres de los ejecutables (`hsecs_*`) se mantienen para no romper los scripts ni los JSON de resultados.

### Problemas / bloqueos
- El manejador de aserciones era `inline static`: cada unidad de traducción tenía el suyo.
- `SWELTER_RUN_TIME_ASSERT` era una sentencia en debug, pero se usa dentro de un `if`: tenía que ser una expresión.
- Al quitar `hs_utils` se rompió el CMake: `hs_ecs` perdía el enlace con `hs_mp`, quedaban includes de `log.hpp` y los tests definían todavía `HS_DEBUG_MODE`.
- El A/B mostró que el código de debug se compilaba en release: `#ifdef SWELTER_DEBUG` es cierto también con `SWELTER_DEBUG=0`.
- Al leer la versión, el `if(... MATCHES ...)` del CMake pisaba `CMAKE_MATCH_1` y la versión salía vacía.
- La caché del preset `bench` guardaba `BENCHMARK_ENABLE_EXCEPTIONS=OFF` después de quitarlo del CMake.

### Aprendizajes
- Una macro que vale 0 sigue estando definida: `#ifdef` mira si existe y `#if`, su valor.
- Una variable `inline` en un header es una sola en todo el programa; `static` hace una por unidad de traducción.
- Una macro que se usa dentro de un `if` tiene que ser una expresión, no un `do { } while(false)`.
- `"" __VA_ARGS__` hace opcional el mensaje de una macro sin `__VA_OPT__`.
- Una librería header-only en CMake es un target `INTERFACE`: no compila nada, solo pasa include paths, flags y requisitos a quien la enlaza.
- `BUILD_INTERFACE` / `INSTALL_INTERFACE`: los include paths no son los mismos dentro del repo que una vez instalado.
- Una librería no debe imponer sus tests, sus flags ni su runtime a quien la usa: todo eso va solo cuando es el proyecto principal.
- Un flag de compilación "inofensivo" puede cambiar el rendimiento: hay que medirlo como cualquier otro cambio.
- `git worktree` permite compilar una versión antigua al lado de la actual sin cambiar de rama.
- Un tag anotado guarda autor, fecha y mensaje; un tag publicado no se mueve, se saca una versión nueva.

### Próximos pasos
- PR de `sw/ecs/arctype/1.0` a `main`.
- CI con GitHub Actions: GCC, Clang y MSVC, un trabajo que compile con `-fno-exceptions` y otro que use la librería instalada.
- Fase 3: job system (D-10).

---

## 2026-12-11 – 2026-12-12 (#33)

**Fase:** Fase 2 - ECS de arquetipos (singletons)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- Decisión D-14 (singletons) escrita y aceptada, con su issue #33 como sub-issue de la #21 y la rama `feature/33_singletons`. D-13 actualizada con la nueva firma de los sistemas.
- `SingletonRegistry` en `registry.hpp`: IDs propios y densos, con el concepto `SingletonType`, el límite `MAX_SINGLETONS` (64) en `config.hpp` y un contador `atomic`.
- `SingletonArena` (`singletonarena.hpp`): construye cada singleton en bloques de tamaño fijo y no lo mueve nunca. Alinea el offset dentro del bloque, reserva aparte los singletons demasiado grandes o con más alineación y llama a los destructores en orden inverso.
- `block.hpp`: `detail::Block`, `BLOCK_SIZE`, `BLOCK_ALIGN` y `align_up`, sacados de `commandbuffer.hpp` y `archetype.hpp` para que la arena no dependa del `World`.
- `World`: tabla `singletons` (ID → dirección) y `singleton_arena`, con `emplaceSingleton` (con argumentos) y `getSingleton` (versión normal y `const`).
- `MP::Filter` pasa a ser genérico, con un predicado como parámetro de plantilla de plantilla; `IsFilterTerm` es el predicado de las queries. Tests actualizados, más unos nuevos con `std::is_const` y `std::is_pointer`.
- `MP::Singleton<T>`, `isSingleton`, `SingletonInner` (el tipo de dentro, con su `const`) y los predicados `IsSingletonTerm` / `IsNotSingletonTerm` en `typetraits.hpp`.
- `SystemNode` separa los términos de `add`: con los de componentes crea la query (`replace_t<Query, ...>`) y los `Singleton<>` los busca en el `World` en cada `run()` y se los pasa al sistema después de los tres parámetros fijos. Rellena los bitsets `singleton_read` / `singleton_write` de `SystemBase`.
- `SystemBase::run` recibe `World&` para poder dar `T&` a los singletons de escritura; el sistema sigue recibiendo `const World&` (`std::as_const`).
- `Schedule::add` comprueba al compilar la firma con los singletons y que no se declare dos veces el mismo.
- `Query<>` permitida: `update()` no mira los arquetipos y `each` / `eachChunk` no compilan. `Query` rechaza `Singleton<T>` con un mensaje que dice dónde declararlo.
- Suite de tests nueva `Singleton` (`tests/test_singleton.cpp`): registro, arena, `World` y `Schedule`. 33 tests en debug y release.

### Decisiones de diseño
- Almacén aparte en el `World`, de tipo a objeto. La tupla en compilación del ECS del curso anterior choca con D-03, y un singleton como entidad gasta un arquetipo y un chunk.
- Arena por bloques: lo que importa es que las direcciones sean estables, no la localidad en caché (un singleton se lee una vez por sistema y frame).
- Registro propio y con contador `atomic`: no consume `MAX_COMPONENTS` y es seguro entre hilos, a diferencia de los otros registros.
- Se pueden crear en cualquier momento (con un aviso en el Doxygen) y no se pueden quitar. Pedir uno que no existe es un `SWELTER_ASSERT`.
- Los sistemas los declaran con `Singleton<const T>` / `Singleton<T>` en `add` y los reciben como parámetros después de los tres fijos, sin getter. `Query` no sabe nada de singletons.
- Nombre: `Singleton`. Se descartaron *Resource* (chocará con los assets del motor 2D), *Context* (con los contextos gráficos) y *Climate* (no se entiende sin explicación).
- No se especializa `Query` para recibir una `Typelist`: la plantilla principal la rechazaría y sería otra clase. Se usa `replace_t<Query, CmpTerms>` y `Query` no cambia.
- `run(World&)` en la base en vez de guardar un `World&` en cada nodo: el `Schedule` ya tiene un `World*` no `const`.
- La comprobación de `Query<>` va dentro de `update()` y no en el constructor, para que ningún camino (tampoco `debugUpdate()`) recoja arquetipos.

### Problemas / bloqueos
- Registro: el `static` estaba en la función que recibe `T` sin limpiar, así que `Time` y `const Time&` tenían IDs distintos.
- Arena: redondeaba el tamaño en vez de la posición, y el `Time` quedaba desalineado detrás de un `Input` de 3 bytes. También comparaba el cursor con un byte en vez de con el final del bloque, el bucle del destructor iba hacia arriba y la asignación por movimiento por defecto perdía objetos.
- Ciclo de includes: la arena incluía `commandbuffer.hpp` para usar `detail::Block`, y este incluye `world.hpp`.
- `emplaceSingleton`: `reserve` en vez de `resize`, y la comprobación de "ya existe" miraba el registro global en vez de la tabla del mundo.
- `Filter` con predicado: le pasaba `Pred<T>` donde iba `Pred`, y un tipo donde `IFT` espera un `bool`.
- Al cambiar `Filter_t` se rompieron los tests de `test_typetraits.cpp`, que lo usaban sin predicado.
- `SystemNode` pasaba al sistema el envoltorio `Singleton<const Time>` en vez de `const Time`: registraba el envoltorio como otro singleton y `is_const_v` siempre daba `false`.
- Con el `const World&` de `run` solo se podía obtener `const T&`, así que un sistema no podía escribir un singleton.
- La aserción de `add` seguía comprobando la firma antigua, y una `Query<>` encajaba con todos los arquetipos.
- `world.query<Singleton<T>>()` fallaba con el mensaje de los tags, que despistaba.

### Aprendizajes
- Un `static` local es uno por instanciación de la plantilla: hay que limpiar el tipo antes de llegar a la función que lo guarda.
- Lo que tiene que estar alineado es la dirección donde empieza el objeto, no su tamaño. Si el bloque empieza alineado a 64, basta con alinear el offset.
- `reserve` solo reserva capacidad; `resize` crea los elementos.
- Un header de bajo nivel nunca debe incluir uno de alto nivel. Lo que comparten dos piezas de abajo va en un header aún más abajo.
- El registro es global, pero los datos son de cada mundo: la existencia se comprueba en el mundo.
- `Pred` es la plantilla y se pasa tal cual; `Pred<T>` es un tipo, y su `::value` es el `bool`.
- `replace_t<Query, Typelist<...>>` convierte una lista de tipos en una query sin tener que especializar `Query`.
- Al diseñar una API hay que pensar en cuántas veces tiene que escribir lo mismo el usuario: declarar y luego pedir con un getter es repetir.
- Una lambda plantilla sobre `Typelist<Ts...>` desempaqueta una lista de tipos para usarla en un fold o como argumentos de una llamada.
- Un envoltorio de tipo (`Singleton<const T>`) no es `const` aunque lo que tiene dentro lo sea: hay que sacar el tipo de dentro antes de preguntar nada.
- Una query sin términos no es "ninguna entidad" sino "todas": no exigir nada encaja con todo.
- Un mensaje de error tiene que decir qué hacer, no solo qué está mal ("declare it in Schedule::add").

### Próximos pasos
- Commit, PR de la #33 y marcar sus objetivos.
- Fase 3: job system (D-10). Los bitsets de componentes y singletons de `SystemBase` son lo que usará el planificador para saber qué sistemas pueden ir a la vez.

---

## 2026-12-11 (#31)

**Fase:** Fase 2 - ECS de arquetipos (análisis de benchmarks)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- Tamaño de chunk configurable en compilación con `SWELTER_CHUNK_KB` (16 por defecto, potencia de 2 comprobada con `static_assert`) y un ejecutable de benchmarks por tamaño (`hsecs_benchmarks`, `_32`, `_64`) con un `foreach` en CMake.
- `scripts/ab_benchmarks.ps1`: A/B intercalado entre N ejecutables, con cada test en su propio proceso, la mediana de repeticiones y de rondas, y un CSV con cada ronda.
- Medidos los tres tamaños de chunk (5 rondas × 3 repeticiones, GCC). Con 1K solo cambia al cruzar un chunk; con 1M los chunks grandes iteran entre un 4 y un 7 % más rápido; los tests estructurales no notan el tamaño.
- Descubierto que el CPU híbrido (8 P-cores y 12 E-cores) metía ruido en todas las mediciones. Afinidad a la CPU 2 en los dos scripts (`-Affinity 0x4`).
- Repetidas con afinidad las seis ejecuciones completas (GCC, MSVC y Clang; Swelter y EnTT) y regenerados los tres informes. Borradas las ejecuciones sin afinidad.
- D-01 (afinidad y cifras definitivas) y D-05 (tamaño de chunk medido) actualizadas.
- Issue #31 (sub-issue de la #21) con los resultados y los informes, y PR #32.

### Decisiones de diseño
- Se mantiene el chunk de 16 KB: la ganancia de los grandes es pequeña y solo con 1M, y a cambio desperdician memoria en arquetipos pequeños, dan menos granularidad al job system de la fase 3 y caben peor en L1. Se volverá a medir con el job system (D-10).
- Todos los benchmarks se fijan a un P-core, la CPU lógica 2 (la 0 recibe más interrupciones). Solo se fija la ejecución; la compilación usa todos los núcleos. La máscara se guarda en el contexto del JSON.
- Las cifras definitivas de la fase 2 son las de las ejecuciones con afinidad.

### Problemas / bloqueos
- CMake: `foreach(x IN lista)` no es válido (es `IN LISTS` o la lista expandida) y `target_compile_definitions` necesita `PRIVATE`.
- El primer A/B salió bimodal (`GAMESCENARIO` con 1M entre ~270 y ~430 µs con el mismo ejecutable): era Windows moviendo el proceso entre P-cores y E-cores. Hubo que repetirlo con afinidad.
- Con `$ErrorActionPreference = "Stop"`, PowerShell trataba como error la cabecera que el benchmark escribe por stderr.
- Con 1M sigue habiendo algo de variación incluso en un P-core: la L3 y la memoria se comparten con el resto de la máquina.

### Aprendizajes
- En un CPU híbrido el mismo test tarda entre ×1,7 y ×2 más en un E-core. Sin fijar la afinidad, medir es medir también al planificador de Windows.
- El cv dentro de una ejecución puede ser bajo y aun así la ejecución entera estar desplazada: la ejecución de Clang sin afinidad tenía un cv de ~1 % y, fijada, `ITERATETWOCMPS` con 1M bajó a ×0,61.
- En Windows un proceso hijo hereda la afinidad del padre, así que basta con fijar el script.
- Antes de culpar a un compilador o a una plataforma hay que descartar el ruido de la máquina: la supuesta lentitud de MSVC y Clang con 1M era de los E-cores.
- Un parámetro elegido en compilación tiene que ser el mismo en todo el programa (ODR); por eso cada tamaño de chunk es un ejecutable distinto.
- En un juego en PC no se fija la afinidad: el hardware del jugador es desconocido. Lo que importa es un job system con trabajos pequeños y robo de trabajo, que se adapta a núcleos de distinta velocidad.

### Próximos pasos
- Diseñar los singletons antes de la fase 3: almacén aparte en el `World` con una arena de direcciones estables, y sistemas que los declaren en su firma con `const` para lectura (para que D-10 vea los conflictos).
- Pendientes de benchmarks: el *4K aliasing*, el A/B de `in_source`, `--benchmark_enable_random_interleaving`, por qué `GAMESCENARIO_SCHEDULE` es un 27–31 % más lento con MSVC y por qué las variantes `_CHUNK` son ×1,4–1,9 más lentas con Clang.
- Fase 3: job system (D-10).

---

## 2026-12-09 – 2026-12-11 (#20)

**Fase:** Fase 2 - ECS de arquetipos (benchmarks)

**Tiempo invertido:** ~? horas (a completar)

### Qué he hecho hoy
- Terminada la #20: la batería de benchmarks del dummy portada al ECS de arquetipos y comparada con el dummy y con EnTT.
  - Script y presets (`bench`, `bench-msvc`, `bench-clang`), con tareas de VS Code y el compilador guardado en cada JSON.
  - Los 19 tests portados: sistemas como structs con su `Query` y un `static step()` común a `each`, `eachChunk` y `Schedule`.
  - Tests nuevos: `CREATEWITH3/5CMPS` y las variantes `_CHUNK` y `GAMESCENARIO_SCHEDULE`.
  - Informe en LaTeX con tres columnas (dummy, Swelter y EnTT), un gráfico de barras por test y la sección de variantes.
- Mediciones de 10 repeticiones con GCC, MSVC y Clang (clang-cl), cada una contra EnTT compilado igual. Swelter gana en 14, 16 y 15 de los 21 tests.
- Cambios en el ECS a raíz de las mediciones:
  - `SWELTER_RESTRICT` y `forEachRow` en `each`: MSVC no vectorizaba porque no podía demostrar que las columnas no se solapan (motivo 1200).
  - Columnas e `in_source` guardados en la arista del bundle: `create` y `add` ya no buscan la columna de cada componente ni preguntan al registro por cada entidad.
  - Los registros y el pool, como estáticos locales de función (MSVC no acepta `constinit std::vector` en debug).
  - `warning` pasa a llamarse `SWELTER_WARN`.
  - Quitada una variable muerta en `removeRow` (aviso de Clang).
- Test nuevo `World.BundleEdgeColumns`. Los tests pasan con GCC (debug y release) y con MSVC (debug).
- D-01 (implementación), D-05, D-07 y D-08 actualizadas.

### Decisiones de diseño
- GCC es el compilador oficial de las mediciones, el mismo que en el dummy. MSVC y Clang se miden aparte y cada uno solo se compara contra EnTT compilado igual.
- `REGISTERSYSTEM` construye el mundo una sola vez: crear una query no cambia el mundo.
- `restrict` en `each` (opción a) frente a `#pragma loop(ivdep)` o dejarlo así.
- Columnas en la arista del bundle (opción b) frente a una tabla `ID → columna` por arquetipo: era el caso medido y quita también la llamada al registro.
- Para medir un cambio concreto, comparación alternada (cada test en su propio proceso, alternando las versiones), no la resta de dos ejecuciones completas.
- Los pasos 5 (tamaño de chunk) y 6 (4K aliasing) pasan a otra issue: son investigaciones, no hacen falta para cerrar la comparación.

### Problemas / bloqueos
- `REGISTERSYSTEM` no terminaba: pausar y reanudar el tiempo en cada iteración de ~30 ns hacía que una repetición tardara horas.
- Procesos de benchmark colgados en segundo plano bloqueaban el `.exe` (el linker fallaba) y sobrescribían los JSON.
- Google Benchmark escribe `NaN` e `Infinity` en el JSON, que no son JSON válido.
- PowerShell: la coma tiene más precedencia que `+`, y en PS 5.1 `ConvertFrom-Json` devuelve un array como un solo objeto.
- pgfplots dentro de `groupplot` necesita la ruta completa de las claves (`/pgf/bar shift`). La TeX Live de MSYS2 no traía el babel en español ni cm-super.
- MSVC: el bucle de `PhysicsSystem` sigue sin vectorizar (motivo 1300) incluso con `restrict`.
- Clang en Visual Studio: CMake cogía el `clang.exe` de estilo GNU como compilador de C y fallaba con los flags de MSVC; hay que fijar también `CMAKE_C_COMPILER`.
- Mientras Visual Studio Installer modifica la instalación, `vswhere -latest` no la devuelve.
- Dos "regresiones" en una ejecución completa (`DESTROYENTITIES` ×1,9 con GCC, `CREATE3CMPS` ×1,3 con MSVC) eran ruido: aislados daban lo mismo que antes, con el asm idéntico.

### Aprendizajes
- Leer el asm y el informe del vectorizador (`/Qvec-report:2`, `-fopt-info-vec`, `-Rpass=loop-vectorize`) explica las diferencias mucho mejor que las tablas de tiempos.
- `__restrict` solo tiene efecto en parámetros de función; sirve en un parameter pack (`Ts* SWELTER_RESTRICT... cols`).
- El vectorizador de MSVC no vectoriza accesos intercalados a los campos de un struct; GCC y Clang sí. Clang, con la misma librería estándar de Microsoft, lo confirma: el límite está en el optimizador.
- Un `static` local es *thread-safe*: en GCC cuesta comprobar un byte, pero en MSVC lee una variable de TLS en cada llamada si no se inlinea.
- Lo que solo depende del origen y del bundle se calcula una vez al crear la arista: así sale del camino caliente.
- El operador coma de una fold expression garantiza el orden de izquierda a derecha; los argumentos de una función no.
- El coeficiente de variación de una ejecución no mide la variación entre ejecuciones: los tests estructurales dependen del estado que dejan los tests anteriores.
- Las ventajas y desventajas frente a EnTT se repiten con los tres compiladores: son del diseño de arquetipos y no de un compilador.

### Próximos pasos
- Commit y PR de la #20.
- Nueva issue: tamaño de chunk (16/32/64 KB) y *4K aliasing*, empezando por la diferencia con 1M entre GCC y las herramientas de Microsoft.
- Fase 3: job system (D-10).

---

## 2026-12-09 (#19)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** ~6 horas

### Qué he hecho hoy
- Cerrada la decisión de sistemas (D-13): callables registrados con sus términos, firma fija `(Query<Terms...>&, CommandBuffer&, const World&)`, con nombre, en una clase `Schedule` aparte de `World` y en orden de registro.
- Empezada y terminada la #19 en `schedule.hpp`:
  - `SystemBase`: nombre, modos de acceso y `run`/`apply` virtuales, con destructor virtual.
  - `SystemNode<F, Terms...>`: guarda el callable, su query y su `CommandBuffer` por valor.
  - `Schedule`: `add<Terms...>(name, f)` con la comprobación de la firma al compilar y `run()`, que ejecuta cada sistema y aplica su buffer al terminar.
  - En debug: nombres repetidos y un flag `running` contra `add` o `run` desde dentro de un sistema.
- `CommandBuffer::empty()`.
- Pruebas en el sandbox:
  - el nodo por un puntero a la base;
  - `add` con lambdas lvalue y rvalue, structs y lambdas `mutable`, y los modos de acceso;
  - los casos que no deben compilar, comentados;
  - `run()`: orden, valores vistos al momento, cambios estructurales vistos por el siguiente sistema y no por el propio, estado entre frames, buffer reutilizado y un escenario como `BM_GAMESCENARIO`.
- Doxygen de `schedule.hpp` e implementación en D-13.

### Decisiones de diseño
- Las de D-13. Las más importantes:
  - la opción de flecs (callable con los términos) en vez de una struct con `run`: una struct con `operator()` también vale, así que cubre las dos;
  - el sistema recibe un `const World&`: puede leer otras entidades, pero los cambios estructurales solo pasan por su buffer;
  - `Schedule` aparte de `World`, porque en la fase 3 será el planificador;
  - `run` y `apply` separados en el nodo, para que la fase 3 pueda mover los `apply` sin tocar los sistemas;
  - el nodo se instancia con `F` tal cual, no con `std::decay_t<F>`.

### Problemas / bloqueos
- `std::forward(f0)` sin el tipo: no daba error hasta instanciar el nodo, porque una plantilla no se comprueba hasta que se usa.
- No entendía por qué `F&&` en el constructor del nodo no es una referencia universal: `F` lo fija la clase, no la llamada.
- `name`, `read` y `write` protegidos: el `Schedule` no hereda de la base, así que no podía leerlos.
- En `Schedule`: todo era privado por faltar el `public:`, `std::decay<F>` en vez de `std::decay_t<F>` (la aserción fallaba siempre) y `system` en vez de `systems`, que compilaba porque encontraba `std::system`.

### Aprendizajes
- Borrado de tipo: una base virtual para lo común y una plantilla para lo concreto. La llamada indirecta está por encima del bucle caliente, así que cuesta nanosegundos por sistema y frame, no por entidad.
- `T&&` solo es una referencia universal cuando `T` se deduce en esa misma llamada.
- `protected` solo da acceso a las clases derivadas.
- En una plantilla de función, un pack puede ir delante de otro parámetro si ese se deduce.
- `std::decay<F>` es el rasgo; `std::decay_t<F>`, el tipo.

### Próximos pasos
- Commit y PR de la #19.
- Benchmarks (#20): portar la suite al ECS de arquetipos con un `Schedule` por benchmark, medir el coste fijo de un `Schedule` de sistemas vacíos y comparar con el dummy y con EnTT.

---

## 2026-12-08 (#18)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** ~10 horas

### Qué he hecho hoy
- Terminada la #18 (command buffers) en `commandbuffer.hpp`:
  - `CommandArena`: bump allocator por bloques fijos que no se mueven, con el primer bloque reservado al primer uso y `clear()` que conserva los bloques.
  - `CommandBuffer` con `create`, `destroy`, `add` y `remove` por bundles, `apply()` en el orden de grabación y `discard()`.
  - Comandos sobre entidades no válidas: se ignoran con un `warning` y sus valores se destruyen.
  - Buffer movible: el origen queda vacío y reutilizable; asignar sobre un buffer con comandos pendientes los descarta con aviso.
- En `World`:
  - contador `iterating` (solo en debug) que prohíbe los cambios estructurales mientras se itera;
  - `reserveEntity`, `materializeEntity`, `moveWithBundle` y `moveWithoutBundle` como piezas comunes de `World` y del buffer;
  - `isLive()`: la entidad existe y está colocada en un arquetipo.
- `move_assign` en `ComponentInfo` y `cmpIdToColumnId` en `Archetype`.
- Compilación con MSVC: sin `constinit` en los vectores estáticos del registro y del pool de chunks.
- Pruebas en el sandbox: arena, operaciones, `add`, orden de los comandos, ciclo de vida, movimiento y cambios grabados dentro de `each`.
- Revisión final:
  - `discard()` ya no libera dos veces el ID de una entidad reservada que se destruyó antes;
  - dos pruebas nuevas para ese caso;
  - tipos internos del buffer privados, Doxygen del movimiento del arena, avisos de release y la implementación en D-09.

### Decisiones de diseño
- Las de la implementación de D-09. Las más importantes:
  - cabeceras y valores en vectores separados, con los valores en un arena de bloques fijos en vez de un `vector<byte>`;
  - `move_assign` en `ComponentInfo` en vez de destruir y reconstruir siempre;
  - el primer bloque del arena se reserva al primer uso, para que un buffer sin comandos no reserve memoria cada frame;
  - el contador de iteración solo existe en debug, y es atómico pensando en la fase 3.

### Problemas / bloqueos
- Con un `vector<byte>`, un `std::string` corto se rompía al crecer el vector: apunta a sí mismo.
- Al hacer el arena perezoso, el movimiento por defecto dejaba `current` y `offset` en el origen, y el siguiente `allocate` leía fuera del vector.
- MSVC no acepta los `constinit` de los vectores estáticos.
- `discard()` liberaba el ID reservado sin comprobar si seguía vivo: con un `World::destroy` previo, el índice entraba dos veces en la lista de libres.

### Aprendizajes
- Un allocator que reparte memoria no puede mover lo que ya ha repartido si los objetos pueden apuntar a sí mismos.
- Un movimiento por defecto mueve los miembros, pero los enteros solo se copian: el origen se queda con su valor antiguo.
- Reservar un ID y colocar la entidad son pasos distintos. Separarlos es lo que permite devolver la entidad al grabar el comando.

### Próximos pasos
- Benchmarks (#20): comparar con el ECS dummy y con EnTT.
- Sistemas y un buffer por sistema (D-10).
- Pendientes menores: helper común para grabar valores en `create`/`add`, `sizeof`/`alignof` en vez de consultar el registro, y revisar en MSVC si `target_compile_features(cxx_std_23)` basta sin `/std:c++latest`.

---

## 2026-11-25 (#17)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** ~8 horas

### Qué he hecho hoy
- Terminada la #17 (queries cacheadas) en `query.hpp`:
  - Bitsets `required`, `excluded`, `reads` y `writes`, calculados a partir de los términos, con getters de los modos de acceso para la fase 3.
  - `World::query<Terms...>()`, que devuelve la query por valor. Resuelta la dependencia entre `world.hpp` y `query.hpp` con una declaración adelantada de `Query` y un `friend`.
  - Caché incremental: `update()` mira solo los arquetipos nuevos desde `checked` y resuelve una vez la columna de cada término de datos, en el orden de la query.
  - `eachChunk`: un `span` de entidades y uno por término de datos por cada chunk, construidos con `index_sequence`.
  - `each` encima de `eachChunk`, con la entidad o sin ella, detectado al compilar.
  - Aserciones con mensajes claros cuando la función de `each` o de `eachChunk` no encaja.
- Pruebas en el sandbox:
  - `testQueryTerms`, con las queries mal escritas comentadas.
  - Modos de acceso, encaje (`With`, `Without`, raíz, sin coincidencias), columnas en el orden de la query y caché incremental.
  - `eachChunk` y `each`: tipos de los `span` y de las referencias, filas de cada entidad, escritura y lectura, 6500 entidades en varios arquetipos y chunks, arquetipos vacíos y queries solo de filtros.
  - Casos límite: entidades sin componentes en la raíz, `With<const T>`/`Without<const T>` y `Without` de un componente sin registrar.
- Accesos `debug*` en `Query` para las pruebas.
- Doxygen de `Query` y `World::query`, y la implementación en D-08.

### Decisiones de diseño
- Las de la implementación de D-08. Las más importantes:
  - la query la guarda quien la usa;
  - guarda un `World*` para poder asignarla;
  - el constructor llama a `update()`;
  - `eachChunk` tiene una sola firma, con las entidades siempre;
  - `each` detecta si la función quiere la entidad, comprobando con referencias;
  - una `SWELTER_ASSERT` en vez de un `if` para los chunks vacíos.

### Problemas / bloqueos
- Inclusión circular entre `world.hpp` y `query.hpp`. Además, `query()` devolvía `Query<>&`: una query vacía y una referencia a un temporal.
- Creía que había que sacar el cuerpo de `World::query` fuera de la clase. No hacía falta: es una plantilla y `Query<Ts...>` solo se comprueba al llamarla.
- El constructor hacía el encaje pero dejaba `checked` a 0, así que `update()` habría metido los arquetipos dos veces.
- `update()`:
  - el bucle empezaba en 0;
  - `CmpRegistry::id<Ts>` iba sin paréntesis;
  - escribía en `archetypes[i]` en vez de `mach.columns[k]`, y luego en `columns[checked]`.
- Dudaba de que tres bucles anidados y una lambda pudieran ser rápidos. Entendí que el coste lo marcan las vueltas del bucle interior y el acceso a memoria, y que la lambda se inlinea.
- Pensaba que el `span` `const` de `getChunks` impedía escribir. El `const` es superficial: protege el puntero y `count`, no los datos.
- `each`:
  - `is_invocable` con valores en vez de referencias, así que la rama con entidad no se elegía nunca;
  - para la rama sin entidad cambié `eachChunk` a dos firmas, con `(spans.size(), ...)`, que no compila con una query solo de filtros. Lo deshice y lo resolví dentro de `each`.

### Aprendizajes
- Dos packs de la misma longitud en una misma expansión se expanden a la vez: así se emparejan los tipos con sus índices (`index_sequence`).
- El orden de evaluación de los argumentos de una función no está especificado. El de un fold con coma sí, de izquierda a derecha.
- Las plantillas no se comprueban hasta que se usan. Hasta que no hubo una prueba que creara una query, había errores que no salían.
- `std::is_invocable` hay que usarlo con las mismas categorías de valor que se van a pasar (referencias o valores).
- En C++23, un `static_assert(false)` dentro de la rama descartada de un `if constexpr` solo salta si se elige esa rama.

### Próximos pasos
- Commit y PR de la #17.
- `testQueryTerms`: escribir las queries mal formadas con `w.query<...>()`, para que solo fallen por las aserciones y no por la falta de constructor por defecto.
- Benchmarks (#20): comparar `each` y `eachChunk` con el ECS dummy.
- #18: command buffers y la aserción que prohíbe cambios estructurales durante la iteración.

---

## 2026-11-18 (#17)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** ~2 horas

### Qué he hecho hoy
- Empezada la #17 (queries cacheadas), paso 1: los términos de la query.
  - `With<T>` y `Without<T>` en `typetraits.hpp`, con sus rasgos `isWith` e `isWithout` (especialización parcial).
  - `base_t`: el tipo de componente de un término, sin `With`/`Without`, `const` ni referencias.
  - `Prepend` y `Filter`: sacan los términos de datos (`T` y `const T`) en el orden en que se escriben.
- Esqueleto de `Query` en `query.hpp` (añadido a `swelter.hpp`) con las comprobaciones al compilar:
  - todos los tipos base cumplen `Component`;
  - al menos un término;
  - tipos base únicos, así que `T` junto a `Without<T>` es un error;
  - ningún término es una referencia;
  - los tags solo se usan con `With` o `Without`.
- `add` sin la `tuple` de temporales:
  - construye directamente con `std::forward`;
  - sobrescribe asignando cuando el tipo lo permite y, si no, destruye y reconstruye;
  - lleva una aserción de autoasignación en ese caso.
  - Prueba con un componente no asignable (`Fixed`).
- Pruebas al compilar de `Filter` y `base_t` en el sandbox, y Doxygen de todo lo nuevo.

### Decisiones de diseño
- Una query vacía (`Query<>`) es un error de compilación.
- Un tag escrito como término de datos es un error: hay que usar `With<T>`. Un `span` de un tag no tiene sentido y así la API es explícita.
- Las referencias no son términos válidos: `T` es escritura y `const T` es lectura.
- `With<T>` con un componente que no es tag está permitido: exige el componente sin pedir sus datos.
- Las comprobaciones de los términos van en la propia `Query`, para que el error salga donde se escribe la query. Las pruebas de `Filter` y `base_t` van en el sandbox.

### Problemas / bloqueos
- `isWith` comparaba `T` con `With<T>`, así que siempre daba `false`. Hacía falta una especialización parcial.
- `Filter`:
  - la versión que pasaba `Filter<Ts...>` como elemento de otro `Filter` no consumía `T` y se anidaba sin fin;
  - no entendía por qué `Prepend` no anida listas. La especialización deshace la lista que recibe y el resto se filtra antes, así que el resultado es plano.
- `Base<With<U>>` no quitaba el `const` de `U`, así que `Position` junto a `With<const Position>` pasaba la comprobación de únicos.

### Aprendizajes
- En la recursión de plantillas, primero se resuelve el resto (`Filter<Ts...>::type`) y luego se combina con `T`. No se intenta "guardar" `T` mientras se recorre.
- La especialización parcial es la forma de reconocer la forma de un tipo (`With<algo>`), no `is_same` con el propio parámetro.
- `static_assert` en el cuerpo de una plantilla de clase solo se evalúa al instanciarla, así que el error sale en la línea donde el usuario escribe la query.

### Próximos pasos
- Paso 2 de la #17: bitsets `required`, `excluded`, `reads` y `writes`, y `World::query`. Resolver la dependencia entre `world.hpp` y `query.hpp`.
- Función `testQueryTerms()` con las queries mal escritas comentadas.
- Revisar los mensajes de las aserciones de `Query` ("querys", "uniques").

---

## 2026-11-13 (#16)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** ~1 semana (2026-11-07 a 2026-11-13)

### Qué he hecho hoy
- Implementada la #16 (mundo y grafo de arquetipos) en `world.hpp`, añadido a `swelter.hpp`:
  - `World` con la tabla de entidades, un vector de `unique_ptr<Archetype>` y el mapa del camino frío (bitset → `ArchetypeId`). El constructor crea el arquetipo raíz (ID 0, `ROOT_ARCHETYPE`).
  - `findOrCreateArchetype` (camino frío), `archetypeWith` y `archetypeWithout` (aristas de componente en los dos sentidos) y `archetypeWithBundle` y `archetypeWithoutBundle` (aristas de bundle, solo de ida).
  - `create`, `destroy`, `valid`, `get` (normal y `const`) y `has`.
  - `moveEntity`: la mudanza entre arquetipos, recorriendo las dos listas ordenadas a la vez.
  - `add` y `remove` variádicos con bundles: una sola mudanza para varios componentes y sin arquetipos intermedios.
- `BundleRegistry` en `registry.hpp`: un ID por combinación de tipos, con los IDs de componente ordenados una sola vez. `CmpId_t` sale de `CmpRegistry` al espacio de nombres.
- `Archetype`: aristas (`Edge`, `BundleEdge`), constructor que recibe el bitset ya calculado y `removeRow` dividido en `removeRow` + `fillHole`.
- Arreglos previos: `typeId` deja de ser `noexcept` y `MP::is_unique` se corrige (la recursión no comprobaba el resto del pack).
- Quitadas las excepciones de todo el ECS: los `throw` del registro y de la tabla de entidades pasan a `SWELTER_ASSERT`, y se quitan los `@throws` y los `#include <stdexcept>` (D-12). El sandbox compila y pasa con `-fno-exceptions`.
- Doxygen de todo lo nuevo (`World` completo, bundles, aristas, `is_unique`) y corregido el de `fillHole`.
- Pruebas en el sandbox:
  - Grafo: camino frío, aristas de ida y vuelta, el orden de añadir no importa y los tags forman parte de la identidad.
  - `create`: rvalues, lvalues, `const` lvalues, tags, sin componentes y orden de los argumentos.
  - `destroy`: contador de instancias (`Tracked`), hueco tapado por la última fila, reutilización LIFO con generación y 3000 entidades en varios chunks.
  - `add` y `remove`: valores que sobreviven a la mudanza en los dos sentidos, bajar hasta la raíz, sobrescribir sin mudanza, quitar algo que no tiene, tags, ir y volver sin crear arquetipos y 3000 entidades.
  - Bundles: registro (ID estable, IDs ordenados, `const`/referencias), grafo (un solo salto, solapes, bundle vacío, sin arista inversa), y `create`, `add` y `remove` con varios tipos, con `Tracked` y 3000 entidades.

### Decisiones de diseño
- Las del camino frío, la mudanza, los bundles y la semántica de `add` y `remove` están en la implementación de D-04 y D-07. Las más importantes:
  - el bitset como clave del camino frío, apoyado en `MAX_COMPONENTS` = 256;
  - aristas de bundle solo de ida, porque la inversa no es fiable con solapes;
  - `add` de algo que ya tiene sobrescribe sin mudanza (como el `insert` de Bevy);
  - `remove` de algo que no tiene se ignora, con warning si no tiene ninguno.
- Sin excepciones en el ECS, aserciones en debug y `noexcept` solo donde tiene efecto (D-12).
- `moveEntity` reserva la fila en el destino antes de tocar el origen, y usa `fillHole` en vez de `removeRow` para no destruir dos veces.
- Un centinela (`MAX_COMPONENTS`) cuando se acaba la lista del destino, en vez de una rama aparte para los componentes que quedan en el origen.
- `create`, `add` y `remove` van siempre por bundles, también con un solo tipo.
- Accesos `debug*` en el mundo (solo en debug) para probar el grafo sin hacer públicas las funciones privadas.

### Problemas / bloqueos
- No entendía bien la mudanza; tuve que repasar el recorrido en paralelo de las dos listas con un ejemplo a mano.
- `moveEntity`:
  - el bucle terminaba al acabarse cualquiera de las dos listas, así que los componentes que quedaban en el origen no se destruían (fuga al quitar el componente de ID más alto o al volver a la raíz);
  - el primer arreglo leía `dst_ids.back()` con la lista vacía y fuera de rango, y se quedaba en un bucle infinito.
- Primera versión de `add`:
  - `construct_at` con `void*`;
  - el ID de componente usado como índice de columna;
  - `Component<T&>` falso con lvalues;
  - `std::forward<U>` en vez de `std::forward<T>`;
  - el temporal construido después de la mudanza;
  - un `if` normal en vez de `if constexpr` con tags;
  - añadir un tag que ya tenía acababa en una mudanza al mismo arquetipo.
- `remove` llamaba a `archetypeWith` en vez de `archetypeWithout`.
- Bundles:
  - las aristas de bundle se guardaban en las listas de componente;
  - la guarda de `archetypeWithoutBundle` miraba el bitset con un ID de bundle;
  - la reserva restaba tamaños sin signo y se desbordaba al quitar un bundle del que solo había una parte.

  Todo compilaba porque `CmpId_t` y `BundleId_t` son el mismo `uint32_t`.
- `remove_cvref_t` dentro de `id` no evitaba bundles duplicados: el `static` estaba en `id<Ts...>`, que tiene una instancia por cada forma de escribir los tipos.
- `add` con bundles comprobaba el bitset del destino (que siempre los tiene todos), así que asignaba sobre memoria sin construir: violación de segmento.
- El sandbox compilaba y pasaba mientras `add` y `remove` tenían errores de compilación, porque nadie los instanciaba.

### Aprendizajes
- Una plantilla que nadie instancia no se compila del todo: hay que escribir la prueba que la usa para ver sus errores.
- Un merge de dos listas ordenadas tiene que tratar el final de cada lista; un centinela mayor que cualquier valor lo simplifica.
- Separar "destruir" de "tapar el hueco" evita las dobles destrucciones cuando los datos ya se han movido.
- Con solapes, "¿lo tenía antes?" se pregunta al origen, no al destino.
- Una variable `static` local vive en cada instancia de la plantilla: para compartirla hay que normalizar los tipos antes de llegar a la función que la tiene.
- Dos IDs con el mismo tipo base se confunden sin que el compilador avise; un `enum class` lo evitaría.
- Las comas de los argumentos de plantilla rompen las macros: `SWELTER_ASSERT((id<A, B>() == x))`.
- `-fno-exceptions` no hace `noexcept` a nada: `noexcept` es parte del tipo y lo consultan los traits y la librería estándar.
- `is_trivially_copyable` implica `is_trivially_destructible`, pero no al revés.

### Próximos pasos
- PR de la #16 contra `sw/ecs/arctype/1.0`.
- Activar `-fno-exceptions` en CMake y quitar la `tuple` de temporales de `add`.
- Usar `is_trivially_destructible` (un campo nuevo en `ComponentInfo`) para decidir cuándo destruir.
- Valorar `enum class` para `BundleId_t`.
- Añadir a D-05 las alternativas descartadas (alineación a 4 KB, reserva por lotes y pool por arquetipo).
- Arreglar el target de benchmarks, que incluye el `ecs.hpp` antiguo (#20).
- Siguiente issue: queries (#17).

---

## 2026-10-25 (#15)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** 4h

### Qué he hecho hoy
- `swelter.hpp` dividido en headers dentro de `code/ecs/include/swelter/` (`config`, `entity`, `registry`, `chunk`, `archetype`, `entity_table`). `swelter.hpp` queda como header paraguas, así que el include para usar el ECS no cambia. Cada header compila solo.
- Aserciones en el constructor del arquetipo: los IDs tienen que estar ordenados y sin repetir (`getColumn<T>` usa `lower_bound`).
- Comentarios Doxygen en todos los headers (en inglés), con `@pre` que corresponden a las aserciones de debug.
- Implementada la #15 (tabla de entidades paginada, D-11):
  - `Entity` de 64 bits: 32 de índice y 32 de generación. Una `Entity` construida por defecto es `NULL_ENTITY` (`{UINT32_MAX, UINT32_MAX}`).
  - `EntityRecord` de 16 B `{generación, ArchetypeId, RowLocation}` y `EntityLocation` `{ArchetypeId, RowLocation}`.
  - `EntityTable` paginada: páginas de `ENTITY_PAGE_SIZE` (1024) registros reservadas según hacen falta; el registro se encuentra con desplazamiento y máscara, sin divisiones.
  - `reserve()`: reutiliza el último índice liberado (LIFO) o da uno nuevo, y lanza `std::length_error` si se acaban los índices.
  - `release()`: sube la generación, mete el índice en la lista libre y lo retira para siempre si la generación llega al máximo.
  - `isAlive`, `place`, `location` e `isPlaced`. `debugSetGeneration` solo en debug, para las pruebas.
- Limpieza de `removeRow`: comprueba si la fila es la última comparando índices en vez de punteros, copia la entidad con `getEntities` (sin `reinterpret_cast`) y sin el `emplace()` que sobraba.
- Pruebas en el sandbox: reutilización LIFO con uno y dos índices, generaciones, entidad nula, índices que cruzan páginas, una lista libre de 1025 enlaces, `isAlive` con copias antiguas del mismo índice, `place`/`location`/`isPlaced`, retirada de índices e integración con un arquetipo (crear 3 chunks de entidades, destruir una de cada tres y comprobar que la tabla apunta a la fila real de cada entidad viva). Comprobado que la prueba de integración falla si no se actualiza la entidad movida.

### Decisiones de diseño
- Headers separados en una subcarpeta `swelter/` y un header paraguas en la raíz, como `entt/entt.hpp`.
- `Entity` como dos campos de 32 bits en vez de un `uint64_t` con máscaras: mismo tamaño y más legible.
- Valor por defecto de `Entity` = la nula, para que `Entity{}` no sea un ID válido (`{0, 0}` es la primera entidad).
- La tabla es una instancia (cada mundo tiene la suya) y no estática como el pool: las pruebas son independientes y no hay estado global.
- Lista libre implícita: un registro libre guarda en `location.row` el índice del siguiente libre, sin memoria extra.
- `ensurePage` crea todas las páginas que falten (`while`) y no solo una, para que siga funcionando si algún día se reservan índices no consecutivos (reserva por lotes en la fase 3, cargar partidas).
- La generación sube siempre al liberar; la retirada se decide con la generación nueva. Así ninguna entidad viva tiene generación `UINT32_MAX` y nunca coincide con la nula.
- "Viva" (el ID es válido) y "colocada" (tiene fila) son preguntas distintas: una entidad reservada está viva pero no colocada.
- La tabla solo gestiona IDs y ubicaciones; quitar filas del arquetipo lo hará el mundo.
- Las referencias a `decisions.md` y a las fases no van en los comentarios del código: son documentación del TFG, no de la librería.

### Problemas / bloqueos
- Me costó entender la lista libre implícita: que `free_head` y el "siguiente" sean índices `uint32` dentro de los propios registros, y que `release` escribe el enlace y `reserve` lo lee.
- Primera versión de `reserve()`: devolvía `void`, no avanzaba la cabeza de la lista libre, incrementaba `next_index` dos veces (escribía un registro y devolvía otro) y no inicializaba la generación del registro.
- `ENTITY_PAGE_SIZE % 2 == 0` solo comprueba que es par; cambiado a `std::has_single_bit`.
- `ensurePage` era `noexcept` pero puede lanzar `std::bad_alloc`.
- La primera versión de `release()` comprobaba la retirada con la generación vieja: un índice llegaba a la generación máxima y, al liberarlo otra vez, no hacía nada y la entidad seguía viva.
- Al pasar `removeRow` a índices comparé `row` con `last_chunk` en vez de con la última fila; lo detectó la prueba de borrar la única fila del último chunk.

### Aprendizajes
- Una lista enlazada no necesita punteros ni nodos aparte: los enlaces pueden ser índices guardados en los huecos libres de la propia estructura.
- La generación resuelve los handles colgantes sin avisar a las copias: basta con cambiar la tabla para que las copias antiguas dejen de coincidir.
- Si una excepción sale de una función `noexcept` el programa termina (`std::terminate`); hay que revisar qué puede lanzar antes de marcarla.
- El orden importa para dejar el objeto consistente si algo lanza: reservar la página antes de incrementar `next_index`.
- Comparar índices en vez de direcciones dice lo que se quiere preguntar y evita razonar sobre punteros a columnas o chunks distintos.
- Una llamada con efectos dentro de una aserción desaparece en release.
- Para comprobar que una prueba sirve, hay que romper el código a propósito y ver que falla.

### Próximos pasos
- PR de la #15.
- Decidir si `typeId` del registro deja de ser `noexcept` (hoy, superar `MAX_COMPONENTS` termina el programa en vez de lanzar).
- Añadir a D-05 las alternativas descartadas (alineación a 4 KB, reserva por lotes y pool por arquetipo).
- Siguiente issue de la fase 2.

---

## 2026-10-25 (#14)

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** 6h

### Qué he hecho hoy
- Implementada la #14 (arquetipo con layout SoA) en `swelter.hpp`:
  - `computeLayout`: a partir de la lista ordenada de IDs calcula la capacidad del chunk y el desplazamiento de cada columna (`ArchetypeLayout`). La columna de entidades va primero, cada columna empieza alineada a 64 B y la capacidad se reduce hasta que el relleno de alineación cabe en el chunk.
  - `Archetype`: se construye a partir de la lista ordenada de IDs y calcula en el constructor el layout, el bitset y una copia de los `ComponentInfo` de sus componentes, todo `const`. Los descriptores de chunk (`Chunk*` y número de filas) son privados y se leen con `getChunks()`.
  - `addRow`: añade la entidad al final del último chunk, pidiendo un chunk al pool solo cuando no hay ninguno o el último está lleno, y devuelve su ubicación (chunk y fila).
  - `getColumn` (por posición y con plantilla) y `getEntities` (un `std::span` con las entidades del chunk).
  - `removeRow` con la política b: destruye los componentes de la fila, mueve la última fila del último chunk al hueco (`memcpy` para triviales, `move_construct` y `destroy` para el resto), devuelve el chunk al pool si se vacía y devuelve la entidad movida (`std::optional<Entity>`).
  - Destructor: destruye los componentes no triviales de todas las filas vivas y devuelve todos los chunks al pool.
- Límite de `MAX_COMPONENTS` (256) en el registro, que lanza `std::length_error` si se supera. `SWELTER_RUN_TIME_ASSERT` devuelve `bool` y sigue evaluando la expresión en release.
- `Entity` provisional de 64 bits hasta la #15.
- Pruebas en el sandbox: layout del ejemplo calculado a mano (816 filas, columnas en 6528 y 13056), llenar y desbordar chunks, columna de entidades, columnas alineadas, escritura y lectura, los cuatro casos de `removeRow` con un `std::string` y un componente con contador de instancias que comprueba que `removeRow` no pierde ni duplica objetos y que el destructor los destruye todos y devuelve los chunks al pool.

### Decisiones de diseño
- Mínimo de 16 filas por chunk (`MIN_CHUNK_CAPACITY`): limita el espacio perdido al final del chunk a 1/16 (6,25 %) y una fila a ~1 KB.
- Bitset de tamaño fijo (`std::bitset<MAX_COMPONENTS>`) por sencillez.
- El arquetipo gestiona filas y memoria, no tipos: `addRow` deja los componentes sin construir y quien llama los construye en su sitio.
- Descriptor por chunk (puntero y número de filas) en lugar de un total de entidades: deja sitio para metadatos por chunk (tags activables, `Changed<T>`) y para repartir trabajo por chunks en la fase 3.
- Lo que no cambia (`ids`, `layout`, `bitset`, `cmps_info`) es público y `const`; lo que cambia (los chunks) es privado.
- La ubicación de una entidad usa índice de chunk y no `Chunk*`: se puede validar, ocupa la mitad y es lo que guardará la tabla de entidades (D-11).
- El arquetipo guarda sus propios `ComponentInfo` para no consultar el registro en cada operación (y no depender de su mutex en la fase 3).

### Problemas / bloqueos
- En `computeLayout`: el cursor avanzaba desde el valor sin alinear (las columnas se pisaban), se guardaba el final de cada columna en vez del inicio, la condición del bucle miraba el inicio de la última columna en vez del final y una variable declarada dentro del `do { }` no existe en su `while`.
- `lower_bound` devuelve el primer elemento mayor o igual: sin comprobar la igualdad, `getColumn<T>` devolvía la columna de otro componente.
- Al cambiar `memcpy` por `construct_at`, el `+ fila` quedó sobre el `std::byte*` y avanzaba bytes en vez de entidades.
- La primera versión de `removeRow` trataba la fila como AoS (componentes a continuación de la entidad), tomaba como última fila una posición de más y decrementaba una copia del descriptor.
- El primer destructor usaba el mismo índice para filas y componentes y se colgaba.

### Aprendizajes
- En SoA, el componente `k` de la fila `r` está en `data + offsets[k] + r * size_k`: cada columna se indexa con su propio tamaño desde el inicio del chunk.
- Sumar a un puntero avanza elementos de su tipo; la aritmética en bytes se hace sobre `std::byte*`, no sobre `void*` (extensión de GCC).
- `memcpy` y `std::construct_at` generan el mismo código para un tipo trivial; `memcpy` crea objetos implícitamente solo en tipos trivialmente copiables y su ventaja real es copiar bloques grandes.
- `const std::span<T>` hace constante el span, no los elementos: lo que se quiere es `std::span<const T>`.
- Los miembros se inicializan en el orden en que se declaran, no en el de la lista de inicialización.
- Un componente con contador de instancias es la forma de comprobar que no se pierden ni se duplican objetos.

### Próximos pasos
- PR de la #14.
- #15: tabla de entidades paginada (D-11).

---

## 2026-10-24

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** 4h

### Qué he hecho hoy
- Implementada la #13 (chunks y pool de chunks) en la rama `feature/13_chunk_pool`, dentro de `swelter.hpp`:
  - Constantes `CHUNK_SIZE` (16 KB) y `COLUMN_ALIGN` (64 B) en el namespace `Swelter`. El concept `Component` usa `COLUMN_ALIGN` en lugar del `64` escrito a mano.
  - `Chunk`: struct `alignas(COLUMN_ALIGN)` con un array de `std::byte` de `CHUNK_SIZE`, sin copia ni movimiento, y `static_assert` de que el tamaño es múltiplo de la alineación y de que `sizeof(Chunk) == CHUNK_SIZE`.
  - `ChunkPool` global: `allocate()`, `deallocate()`, `ownedCount()` y `freeCount()`. Es dueño de todos los chunks (`std::vector<std::unique_ptr<Chunk>>`) y guarda los libres como punteros que solo observan (`std::vector<Chunk*>`), reutilizándolos en orden LIFO antes de reservar memoria nueva.
  - En debug: aserciones de `nullptr`, de doble devolución y de que el chunk pertenece al pool, y relleno con `0xCD` al reservar y `0xDD` al devolver.
- Pruebas en el sandbox: reutilización LIFO, alineación, ningún solapamiento entre cualquier pareja de chunks y contadores que confirman que se reutiliza antes de reservar.

### Decisiones de diseño
- Alineación de 64 B y no de 4 KB: el *4K aliasing* depende de la distancia entre direcciones dentro del chunk, no de dónde empieza; alinear a página solo serviría para localizar una cabecera dentro del chunk (descartado en D-05) y desperdiciaría hasta un 25 % de memoria.
- RAII sin `new` desnudos: un único dueño con `unique_ptr` y punteros crudos solo para observar. `shared_ptr` descartado porque no hay propiedad compartida y añade contadores atómicos.
- Reserva con `std::make_unique_for_overwrite` para no poner a cero 16 KB en cada chunk.
- `frees` reserva capacidad al crecer `owned`, para que `deallocate` no reserve memoria nunca y sea `noexcept`.
- Reserva de chunks de uno en uno: el estado estable es reutilización y la reserva por lotes solo acelera el crecimiento. Se mide en la #20; la interfaz no cambiaría. En la fase 3, cachés de chunks por hilo recargadas por lotes.
- Pool global y no uno por arquetipo: con SoA, chunks contiguos no dejan contiguas las columnas, el prefetcher no cruza páginas de 4 KB y un pool por arquetipo retendría memoria con las migraciones de arquetipo, continuas en un RTS.

### Problemas / bloqueos
- `Chunk(const Chunk&&)` no es el constructor de copia sino uno de movimiento con `const`; la copia quedaba prohibida solo por una regla implícita. Corregido con las cuatro firmas canónicas borradas.
- `sizeof(Chunk)` no se puede comprobar dentro del struct porque ahí el tipo aún es incompleto.
- Los `memset` de depuración se ejecutaban también en release; ahora van dentro de `#ifdef SWELTER_DEBUG`.
- La prueba de solapamiento dependía del orden en que el heap devuelve las direcciones, y la primera corrección restaba enteros sin signo, que dan la vuelta y hacían que la prueba no pudiera fallar. Corregida con `std::max(a, b) - std::min(a, b)` sobre `std::uintptr_t`.
- El build de release falla en `hsecs_benchmarks` porque su caché conserva los benchmarks en ON; se mira en la #20.

### Aprendizajes
- `new T` hace *default-initialization* (memoria sin tocar) y `new T()` hace *value-initialization*: con un constructor `= default`, pone todo el objeto a cero (`memset` visible en el ensamblador).
- `std::vector` solo exige que sus elementos se puedan mover, así que `std::vector<std::unique_ptr<T>>` funciona; al crecer mueve los punteros, no los objetos, que no cambian de dirección.
- La regla de RAII es que un puntero crudo nunca sea dueño, no que no existan punteros crudos.
- `std::aligned_alloc` no funciona en Windows; el `new` alineado de C++17 sí.
- Comparar con `<` punteros a objetos distintos no está garantizado por el estándar; con `std::uintptr_t` sí. Una resta sin signo solo es segura si el primero es mayor o igual.
- Reservar 16 KB con `new` no es una llamada al sistema: el heap ya pide memoria al sistema en bloques grandes.

### Próximos pasos
- #14: arquetipo con layout SoA (D-04, D-05, D-06).
- Añadir a D-05 las alternativas descartadas: alineación a 4 KB, reserva por lotes y pool por arquetipo.

---

## 2026-10-23

**Fase:** Fase 2 - ECS de arquetipos (implementación)

**Tiempo invertido:** 6h

### Qué he hecho hoy
- Creadas en GitHub las issues de la fase 2: la issue padre #21 y las sub-issues #12 a #20, una por capa (registro de componentes, chunks y pool, arquetipo SoA, tabla de entidades, mundo y grafo, queries, command buffers, sistemas y benchmarks).
- Empezada la implementación de abajo arriba con la #12 (registro de componentes) en la rama `feature/12_component_registry`.
- Eliminado el código del ECS dummy de `code/ecs/include` (`ecs.hpp`, `componentstorage.hpp`, `slotmap.hpp`) y desactivados los benchmarks en CMake hasta que el nuevo ECS los soporte.
- Nuevo archivo `code/ecs/include/swelter.hpp` (namespace `Swelter`):
  - `ComponentInfo`: descripción type-erased de un componente (`size`, `align`, `trivially_copyable`, `is_empty`) con punteros a función `destroy` y `move_construct`.
  - `makeCMPInfo<T>()`: genera el `ComponentInfo` de un tipo con lambdas sin capturas (`std::destroy_at` y `std::construct_at`).
  - Concept `Component`: tipo objeto, no array, alineación ≤ 64 B, constructor de movimiento y destructor `noexcept`.
  - `CmpRegistry`: `id<T>()`, `registerComponents<Ts...>()`, `info(id)`, `info<T>()` y `count()`.
- Pruebas en el sandbox: IDs consecutivos, `const T` y `T` comparten ID, flags de un tag y de `std::string`, y mover un `std::string` largo entre dos buffers usando solo la información del registro.

### Decisiones de diseño
- Registro global (como Unity y EnTT): `id<T>()` es la única fuente de verdad, registra el tipo la primera vez que se pide y el ID es su posición en el vector de `ComponentInfo`.
- `registerComponents<Ts...>()` es opcional: sirve para fijar el orden de los IDs al arrancar y evitar registros concurrentes cuando haya hilos (pendiente un mutex).
- `const` y `&` son formas de referirse a un componente, no componentes distintos: `id<T>()` normaliza con `std::remove_cvref_t` y el concept se comprueba sobre el tipo normalizado.
- El `requires` va en `id<T>()` para que el error salga en la línea de quien llama y no dentro del registro.
- Alineación máxima de 64 B porque las columnas del chunk se alinean a 64 B (D-05).
- `id()` no es `noexcept`: el primer registro hace `emplace_back` y un `bad_alloc` se propaga en lugar de terminar el programa.

### Problemas / bloqueos
- `template<typename Component>` no aplica el concept: declara un parámetro de plantilla llamado `Component` que oculta el concept. `id<int[4]>()` fallaba dentro de `std::construct_at` con un error ilegible.
- Comprobar el concept sobre el tipo sin normalizar rechazaba usos legítimos: `T&` no es un tipo objeto y `const std::string` no es *nothrow move constructible* (moverlo usa la copia).
- Con `void`, el concept daba un error de `alignof` porque `is_object_v` no iba la primera.

### Aprendizajes
- Un concept restringe solo si va en lugar de `typename` (`template<Component T>`) o en una cláusula `requires`, que va detrás de `template<...>` o al final de la declaración, después de `noexcept`.
- Las condiciones de un concept unidas con `&&` se evalúan de izquierda a derecha y se paran en la primera que falla: el orden importa para los mensajes de error.
- Las lambdas sin capturas se convierten a punteros a función, lo que permite el type erasure sin `std::function` ni memoria dinámica.
- Un `static` local dentro de una plantilla de función da un valor único por tipo, inicializado la primera vez que se llama.

### Próximos pasos
- #13: chunks de 16 KB y pool global de chunks (D-05).

---

## 2026-10-21

**Fase:** Fase 2 - ECS de arquetipos (diseño)

**Tiempo invertido:** 2h

### Qué he hecho hoy
- Creado `log/design/decisions.md`: registro de decisiones de diseño con contexto, opciones, decisión y consecuencias, para justificarlas en la memoria.
- Las decisiones del ECS dummy pasan a ser histórico (H-01 a H-05): el ECS de arquetipos se diseña desde cero y no hereda nada.
- Diseñado el núcleo de la fase 2:
  - **D-02:** modelo de arquetipos.
  - **D-03:** registro de componentes con tipos de C++ abiertos e ID asignado en ejecución (nivel B), con `ComponentInfo` type-erased como puerta entreabierta a componentes dinámicos.
  - **D-04:** identidad del arquetipo = lista ordenada de IDs, con un bitset auxiliar para las queries.
  - **D-05:** chunks de 16 KB con layout SoA, columnas alineadas a 64 B, política de borrado b (la última fila del último chunk tapa el hueco), pool global de chunks y cabecera fuera del chunk.
  - **D-06:** los tags forman parte del arquetipo como componentes sin columna.
  - **D-07:** transiciones con un grafo de arquetipos, aristas cacheadas y aristas por bundle.
  - **D-08:** queries con caché de arquetipos y actualización incremental (pull), iteración por chunk y modos de acceso.
  - **D-09:** command buffers explícitos en un buffer lineal de bytes, uno por sistema.
  - **D-11:** IDs de 64 bits (índice + generación) y tabla de ubicaciones paginada con lista libre implícita.

### Decisiones de diseño
- Criterio general: al ser un proyecto académico, en algunos casos se elige la opción más sencilla, siempre que no comprometa la fase 3 (multihilo). Las alternativas más elaboradas quedan como mejoras futuras.
- Fuera del TFG: componentes totalmente dinámicos, relaciones al estilo flecs y *shared components*.
- Mejoras futuras si da tiempo: tags y componentes activables, transiciones por lotes e índice inverso de componente a arquetipos.

### Problemas / bloqueos
- Ninguno.

### Aprendizajes
- Cómo resuelven lo mismo flecs, Bevy, Unity DOTS y EnTT: identificación de arquetipos, grafo de transiciones, queries cacheadas y command buffers.
- En un ECS de arquetipos el almacenamiento es type-erased sea cual sea el registro de componentes, porque las combinaciones se crean en ejecución.
- SoA frente a AoS y AoSoA, *false sharing* y *4K aliasing*.
- Las queries que guardan arquetipos en lugar de entidades no se tocan en los cambios estructurales: eso elimina el coste cuadrático de las cachés del dummy.
- Para un RTS con lockstep, la aplicación de los command buffers tiene que ser determinista.

### Próximos pasos
- Cerrar la decisión de sistemas (declaración, dónde vive su query y orden de ejecución).
- Empezar la implementación de abajo arriba: registro de componentes, chunks y pool, arquetipo, tabla de entidades, mundo, queries y command buffers.

---

## 2026-10-21

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 2h

### Qué he hecho hoy
- Integrado EnTT (v4.0.0) con `FetchContent` como dependencia `SYSTEM`, con la opción `HSECS_BUILD_ENTT_BENCHMARKS` y el ejecutable `entt_benchmarks`. Se enlaza igual que `hsecs_benchmarks` (runtime estático), para que la comparación sea justa.
- Reimplementados los 19 benchmarks con EnTT en `enttbenchmarks.cpp`, con los mismos nombres, componentes, tamaños y preparación del mundo. Además, 4 tests solo de EnTT que iteran con views (`*_VIEW`).
- `build_and_run_benchmarks.ps1` acepta `-Ecs hsecs|entt` y guarda `<fecha>_<ecs>_benchmark.json`. Una tarea de VS Code para cada ECS.
- Script `benchmark_to_latex.ps1`: genera un informe LaTeX con los resultados de un ECS.
- Script `compare_benchmarks_to_latex.ps1`: empareja los dos JSON por test y tamaño y genera un informe LaTeX con la comparativa (resumen, gráficos con pgfplots y tablas por test con la relación HS/EnTT). El PDF se compila con Tectonic.

### Decisiones de diseño
- Equivalencias con EnTT: un tag es un componente vacío y un sistema registrado (con caché) es un *owning group*. Registrar un sistema = crear su group.
- Un componente solo puede pertenecer a un group en EnTT: `HealthSystem` posee `CHealth` y solo observa `CTransform`, que pertenece al group de `PhysicsSystem`.
- Los componentes están duplicados en `enttbenchmarks.hpp` porque ese ejecutable no enlaza `hs_ecs`; tienen que coincidir con los de `benchmarks.hpp`.

### Problemas / bloqueos
- En CMake el operador lógico es `OR`, no `||`: Google Benchmark tiene que descargarse si se compila cualquiera de los dos ejecutables.

### Aprendizajes
- Resultado con el tamaño mayor: HeatStroke es más rápido en 7 de 19 tests (destruir entidades con componentes sin sistemas, quitar 2 componentes, registrar un sistema...).
- Lo que tiene cachés es el cuello de botella: `ADDREMOVECMPCACHED` y `DESTROYENTITIESCACHED` con 100K son ×474 y ×365 más lentos que EnTT, por el `std::erase` lineal.
- La iteración es ~×8–×13 más lenta: `GAMESCENARIO` con 1M tarda 7,3 ms frente a 0,71 ms con groups y ~2 ms con views.
- Ambos puntos son justo lo que debe resolver el ECS de arquetipos: datos contiguos por arquetipo y consultas que guardan arquetipos, no entidades.

### Próximos pasos
- Pasar a la Fase 2: ECS de arquetipos single thread.

---

## 2026-10-20

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 3h

### Qué he hecho hoy
- Completada la batería de benchmarks del ECS dummy (1K, 10K, 100K y 1M entidades):
  - Creación: entidades vacías y añadir 1, 3 y 5 componentes.
  - Destrucción: entidades vacías y con 1, 3 y 5 componentes.
  - Quitar 1 y 2 componentes.
  - Acceso con `getComponent`.
  - Iteración con 1 y 2 componentes, y con solo la mitad de las entidades cumpliendo la firma (`HALF`).
  - Añadir y quitar un componente sin cambios en las cachés y con la entidad entrando y saliendo de una caché (`ADDREMOVECMP` / `ADDREMOVECMPCACHED`).
  - Destruir entidades que están en dos cachés (`DESTROYENTITIESCACHED`).
  - Registro de un sistema con N entidades ya creadas (`REGISTERSYSTEM`).
  - Escenario de juego (`GAMESCENARIO`): un frame con `PhysicsSystem`, `HealthSystem` y `RenderSystem` sobre un mundo heterogéneo (50 % unidades, 30 % decorado, 20 % proyectiles).
- Añadidos `CHealth`, `CGeneric<N>` y `HealthSystem` a `benchmarks.hpp`.
- Cada test tiene un comentario que explica qué mide y cómo se prepara el mundo.

### Decisiones de diseño
- Si lo que se mide cambia la estructura del mundo (crear, borrar, añadir o quitar), el mundo se reconstruye en cada iteración en pausa, con un `std::optional<GameEngine>` y `emplace()`. Si no la cambia (iterar, acceder, añadir y luego quitar), se construye una sola vez fuera del bucle.
- Los tests con cachés cuadráticos (`ADDREMOVECMPCACHED` y `DESTROYENTITIESCACHED`) no llegan a 1M entidades: cada iteración tardaría minutos.
- En `HALF` el throughput cuenta solo las entidades que recorre el `foreach` (`n/2`).

### Problemas / bloqueos
- Los tests de iteración reconstruían el mundo en cada vuelta: como el `update` es muy rápido, Google Benchmark hacía cientos de miles de iteraciones y cada una pagaba la preparación. Se arregló construyendo el mundo una sola vez.

### Aprendizajes
- **El precacheado es cuadrático en los cambios estructurales:** sacar una entidad de una caché es un `std::erase` lineal. Al multiplicar N por 10 el tiempo se multiplica por 100. Con 100K entidades, destruirlas tarda ~2,2 s frente a ~0,36 ms sin cachés.
- **La iteración no contigua cuesta:** `HALF` recorre la mitad de entidades que `TWOCMPS` pero tarda prácticamente lo mismo, por los saltos en memoria y la cadena de indirecciones del `foreach` (caché → entidad → key → slotmap → dato).
- **Escenario de juego:** con 1M entidades, tres sistemas triviales ya ocupan ~7,6 ms de los 16,6 ms de un frame a 60 FPS.
- Formas de paliar el coste de las cachés: swap-and-pop con índice inverso (un sparse set, como EnTT) o cambios estructurales diferidos con command buffers. En un ECS de arquetipos el problema desaparece por diseño: las consultas guardan arquetipos, no entidades, y borrar es un swap-and-pop en la tabla del arquetipo.
- Los command buffers serán necesarios igualmente con el job system, porque no se puede cambiar la estructura del mundo mientras otro hilo lo recorre.
- Para comparar de forma justa con EnTT hay que medir su versión con views y con groups, y el ECS de arquetipos con 1 hilo y con N hilos, para separar lo que aporta el diseño de lo que aportan los hilos.

### Próximos pasos
- Sacar los resultados de todos los benchmarks.

---

## 2026-10-19

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 2h

### Qué he hecho hoy
- El modo debug lo decide CMake: `target_compile_definitions(hs_utils PUBLIC $<$<CONFIG:Debug>:HS_DEBUG_MODE>)`. Con el preset debug están activos los asserts, los warnings y el log; con release desaparecen. Ya no hay que comentar un `#define` a mano.
- El log pasa a usarse con macros (`logInit()`, `logPrint(msg)`, `logTrace(msg)`), que en release se expanden a nada. Las implementaciones de `Log::print` y `Log::printTrace` pasan al `.cpp`.
- Integrado Google Benchmark (v1.10.0) con `FetchContent`: CMake lo descarga y lo compila con el mismo compilador que el ECS. Se controla con la opción `HSECS_BUILD_BENCHMARKS` y genera el ejecutable `hsecs_benchmarks`.
- Primer benchmark, `BM_CREATEENTITES`: crear N entidades (1K, 10K y 100K) en un manager vacío. La construcción y destrucción del manager quedan fuera de la medida (`PauseTiming`/`ResumeTiming` con un `std::optional<GameEngine>` y `emplace()`). Reporta el throughput con `SetItemsProcessed`.
- Script `build_and_run_benchmarks.ps1` y tarea de VS Code: compila en release, ejecuta los benchmarks con 10 repeticiones (media, mediana, desviación y cv) y guarda los resultados en `benchmarks/results/<fecha>_benchmark.json`.

### Decisiones de diseño
- Los benchmarks se miden siempre en release: en debug los asserts y la falta de optimización falsean los resultados.
- Google Benchmark se integra con `FetchContent` en lugar de instalarlo aparte: versión fijada en el repo, mismo compilador y nadie necesita instalar nada para compilar el proyecto.
- No se mide la creación del manager, porque no ocurre durante el `update` del juego.
- Los resultados se guardan en JSON, que además de los tiempos incluye la máquina (CPU, cachés) y la fecha, para documentarlos en la memoria.

### Problemas / bloqueos
- Lío con git: apliqué un stash sobre una versión desactualizada de `sw/ecs/basic/1.0` y el pull generó conflictos. Se resolvió abortando el merge, dejando la rama igual que `origin` y aplicando el stash en una rama nueva (`feature/10_benchmarks`).
- CMake en Windows usa por defecto el generador de Visual Studio (NMake); hay que indicar Ninja y el g++ de MSYS2.
- Puse los argumentos del ejecutable de benchmarks (`--benchmark_out`...) como flags del compilador; además `\r` dentro de una ruta en CMake se interpreta como retorno de carro y rompía `build.ninja`.

### Aprendizajes
- Funcionamiento de Google Benchmark: el bucle `for (auto _ : state)` lo controla la librería, los parámetros con `->Arg`/`->Range` y `state.range(0)`, `SetItemsProcessed` para el throughput y `DoNotOptimize` para que el compilador no elimine el trabajo medido.
- Lo que hay al final del cuerpo del bucle (como el destructor de un objeto local) también se mide.
- `#include "..."` busca primero en la carpeta del fichero; `#include <...>` solo en las rutas de include.
- Una macro que se expande a nada garantiza que sus argumentos no se evalúan; una función `inline` vacía no.
- Primeros resultados: crear entidades baja de ~360M/s con 1K a ~53M/s con 100K, por los `resize` del `SlotMap` (capacidad inicial 1000) y porque los datos ya no caben en caché.

### Próximos pasos
- Añadir el resto de tests de rendimiento.
- Exportar los resultados estables a LaTeX para convertirlos en PDF.

---

## 2026-10-18

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 4h

### Qué he hecho hoy
- Las entidades pasan de `std::vector` a `SlotMap<Entity>`. Toda la API pública del manager trabaja con `Key` en lugar de `Entity&`: `createEntity()` devuelve la key, y `removeEntity`, `addComponent/s`, `removeComponent/s`, `addTag/s`, `removeTag/s` y `getComponent` la reciben. Comprueban con `SWELTER_ASSERT` que la key es válida, y `removeEntity` y `SlotMap::erase` avisan con un `warning` si reciben una key inválida.
- `Key` tiene `operator== = default`, necesario para buscarla y borrarla de las cachés con `std::erase`.
- Terminado `foreach<SYS>(func)`: recorre las keys de la caché del sistema y llama a `func(Key, CMPs&...)` con los componentes de la firma en el orden de `SCMPs`. Desempaqueta la `Typelist` de la firma en `foreach_impl` y accede a los componentes con un `getComponent` privado que no vuelve a buscar la entidad. Comprueba con un assert que la caché corresponde a la firma del sistema.
- Las cachés se mantienen actualizadas en todos los cambios estructurales:
  - Cada operación tiene una versión privada `_impl` (`addComponent_impl`, `addTag_impl`, `removeComponent_impl`, `removeTag_impl`) que modifica la entidad sin tocar las cachés.
  - Las públicas guardan las máscaras previas de la entidad, llaman a las `_impl` y al final llaman una vez a `updateCacheFor(e, old_cmp_mask, old_tag_mask)`. Las versiones plurales también hacen una sola actualización.
  - `updateCacheFor` compara, para cada caché, si la entidad la cumplía con las máscaras viejas y si la cumple con las nuevas. Así sabe si añadirla, quitarla o no hacer nada, sin buscarla en la caché.
  - `removeEntity` saca la entidad de las cachés que cumple **antes** de quitarle los componentes, y luego los borra con las `_impl`.
- Documentado `ecs.hpp` con comentarios Doxygen.

### Decisiones de diseño
- La API pública recibe keys, no referencias a entidades: una referencia se invalida si el slotmap crece o mueve datos, y la key detecta además si la entidad ya no existe.
- Las versiones `_impl` son privadas en lugar de añadir un parámetro `bool` a las públicas: así el usuario no puede dejar las cachés desincronizadas.
- La pertenencia a una caché solo depende de las máscaras finales, así que basta con una actualización al final de cada operación, aunque cambie varios componentes o tags.

### Problemas / bloqueos
- En `foreach`, `(getComponent<CMPs>(e), ...)` es un fold sobre el operador coma: evalúa todas las llamadas y solo pasa el último componente. Para pasarlos todos como argumentos hay que expandir el pack: `getComponent<CMPs>(e)...`.
- En `removeEntity`, comprobar las cachés después de borrar los componentes no funcionaba: la máscara ya estaba vacía y la entidad se quedaba en las cachés con una key inválida.

### Aprendizajes
- `operator== = default` hace que el compilador genere la comparación miembro a miembro; sin declararlo, una struct no tiene `==`.
- Diferencia entre fold expression (`(expr, ...)`) y expansión de pack en una lista de argumentos (`f(expr...)`).
- Las funciones miembro de una plantilla de clase no se instancian hasta que se usan, así que un error dentro de una función que nadie llama puede pasar desapercibido al compilar.

### Próximos pasos
- Emplear Google Benchmark para medir el rendimiento y poder comparar luego este ECS con el futuro ECS de arquetipos/jobs y con EnTT.

---

## 2026-10-18

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 4h

### Qué he hecho hoy
- Reorganizado el proyecto en módulos: `code/utils` (log y asserts), `code/mp` (metaprogramación) y `code/ecs` (el ECS). En CMake hay un target por módulo (`hs_utils` estático, `hs_mp` y `hs_ecs` de solo cabeceras), enlazados como `ecs → mp → utils`, de modo que cada módulo solo ve los includes de los módulos de los que depende.
- Añadido `registerSystem<SYS>()`: los sistemas declaran su firma con `using SCMPs = MP::Typelist<...>` y `using STAGs = MP::Typelist<...>`, y el manager calcula las máscaras en compilación. Con `static_assert` se comprueba que todos los componentes y tags de la firma existen en el manager (`Typelist::includes`).
- Cachés de sistema (`SystemCache`): guardan la firma y la lista de entidades que la cumplen. Si ya existe una caché con la misma firma (comparando por igualdad), se reutiliza. Si no, se crea y se rellena con las entidades que ya existen.
- Empezado el `foreach<SYS>(lambda)`, que obtiene la caché del sistema.
- El `SlotMap` pasa de `std::array` a `std::vector` y crece al llenarse (`resize()` duplica la capacidad y enlaza los slots nuevos a la freelist). Al revisarlo he corregido varios bugs:
  - `operator[]` devolvía `data_[key.id]` en lugar de `data_[indices_[key.id].id]`, así que tras un `erase` devolvía el elemento de otra key.
  - `resize()` enlazaba mal la freelist.
  - `clear()` no reiniciaba `size_` ni invalidaba las keys antiguas. Ahora cada slot recibe una generación nueva al limpiar.
  - La generación empieza en 1, para que una key por defecto `{0,0}` nunca sea válida.
- Sacada la key del slotmap a un tipo común `Key`, igual para todos los slotmaps, para que un componente pueda guardar la key de otra entidad sin depender del tipo del manager.
- `Entity` guarda las keys de sus componentes en un `std::array<Key, N>` indexado por `cmpinfo::id<CMP>()` en lugar de en una tupla.
- Añadido `getEntityById`, que devuelve `Entity*` (o `nullptr` si no existe).

### Decisiones de diseño
- Las cachés se indexan por firma, no por sistema: dos sistemas con la misma firma comparten caché.
- Los sistemas no deberían tener estado. De momento el índice de la caché se guarda en un `static` del sistema; hay que sustituirlo por una forma en la que sea el manager quien sepa qué caché corresponde a cada sistema.
- `addComponent` sigue devolviendo una referencia (válida hasta el siguiente cambio estructural en ese storage), no la key. La key no le sirve al usuario: para acceder al componente le basta con la entidad y `getComponent`.
- Para que un componente apunte a otro (por ejemplo, un `CAttach` al `CTransform` de su padre) se guardará la key de la entidad, no una referencia ni un puntero: es estable aunque el slotmap crezca o mueva datos, y la generación detecta si el padre ya no existe.

### Problemas / bloqueos
- Con las cachés guardando `id`s y las entidades en un `std::vector`, resolver cada `id` en el `foreach` requiere una búsqueda lineal y el recorrido acaba siendo O(n²). Hay que pasar las entidades a un slotmap y guardar keys en las cachés.

### Aprendizajes
- `"texto" + entero` no concatena: es aritmética de punteros sobre el `const char*`. Hay que usar `std::to_string` o `std::format` (con `{:#b}` para ver una máscara en binario).
- En la definición fuera de clase de un método, el tipo de retorno se lee antes de entrar en el ámbito de la clase: hay que calificarlo con `typename EntityManager<...>::Entity` o usar un tipo de retorno al final (`auto ... -> T`).
- `std::reference_wrapper` no puede estar vacío; para expresar "no encontrado" sirve un puntero o un `std::optional<std::reference_wrapper<T>>`.
- Las lambdas se reciben como parámetro de plantilla (`auto&&` o `F&&`) para que el compilador pueda hacerlas inline; `std::function` añade una llamada indirecta.
- `std::get<Tipo>` sobre una tupla falla si el tipo aparece más de una vez; con todas las keys del mismo tipo, un `std::array` indexado es lo natural.
- Al pasar un contenedor de `std::array` a `std::vector`, `reserve` no crea elementos (hace falta `resize`), y las referencias a los elementos se invalidan cada vez que el vector crece.

### Próximos pasos
- Actualizar el almacenamiento de entidades de `std::vector` a `SlotMap`.
- Terminar el `foreach`.
- Actualizar las cachés en todos los casos que les afectan: `addComponent`/`addTag`, `removeComponent`/`removeTag` y `removeEntity`.

---

## 2026-10-17

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 2h

### Qué he hecho hoy
- Creado un sistema de log (`log.hpp`/`log.cpp`): `Log::printTrace` imprime el mensaje junto al fichero, la línea, la columna y la función de la llamada con `std::source_location`, y `Log::printNoTrace` imprime solo el mensaje.
- `Log::initialize()` redirige `std::clog` a un fichero por ejecución, `log/execution/<dd-mm-aaaa-HHh-MMm-SSs>_log.txt`. Crea la carpeta si no existe y, si no puede abrir el fichero, avisa por `std::cerr` y deja `clog` en la terminal. Al cerrar el programa, el destructor restaura el buffer original de `clog`.
- `SWELTER_RUN_TIME_ASSERT`/`SWELTER_ASSERT` aceptan un mensaje opcional y muestran la expresión que ha fallado. `warning()` también acepta un mensaje opcional. Ambos usan `std::source_location` como parámetro por defecto, así que la traza apunta a la línea donde se llama a la macro y no a `warning.cpp`.
- Corregidas llamadas a los asserts: faltaba una coma en `slotmap.hpp` y un paréntesis mal cerrado en `ecs.hpp` hacía que el mensaje se descartara sin error.
- Añadido `#include <cstdint>` en `slotmap.hpp`: usaba `std::uint32_t` y solo compilaba porque le llegaba indirectamente desde otra cabecera.
- `log/execution` añadido al `.gitignore`.

### Decisiones de diseño
- El log escribe en `std::clog` y no en `std::cout`, para no mezclarse con la salida normal del programa y poder redirigirlo de forma independiente.
- `Log` es un singleton creado con un `static` local dentro de `initialize()`. Como se construye después que el `ofstream` global, se destruye antes que él y restaura `clog` antes de que se cierre el fichero.
- Un fichero de log por ejecución, con fecha y hora en el nombre, en lugar de sobrescribir siempre el mismo.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- Diferencia entre `std::cout`, `std::clog` y `std::cerr`: `cout` va a stdout y `clog`/`cerr` a stderr. `cout` y `clog` tienen buffer y `cerr` no. Dos streams con buffers distintos pueden mostrar sus mensajes desordenados.
- Se puede redirigir un stream cambiando su buffer con `rdbuf()`. El `ofstream` tiene que vivir más que la redirección, o el stream acaba usando un buffer destruido.
- Un argumento por defecto `std::source_location::current()` se evalúa en el sitio de la llamada, y eso es lo que permite que la traza apunte a la línea que llama al assert.
- Una variable `static` definida en una cabecera crea una copia en cada `.cpp` que la incluye. Los detalles internos van en un namespace anónimo dentro del `.cpp`.
- Una función definida en una cabecera tiene que ser `inline` para no violar la ODR (One Definition Rule).
- `ofstream` no crea directorios: si la carpeta no existe, `open` falla sin avisar.

### Próximos pasos
- Realizar el precacheado para los sistemas: que el `foreach` recorra un array precacheado con las entidades que cumplen la firma del sistema.

---

## 2026-10-16

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 2h

### Qué he hecho hoy
- Añadidos `addTag`/`removeTag` y `addTags`/`removeTags` en `EntityManager`, con su versión privada en `Entity` que actualiza la máscara de tags (`|=` para añadir, `&= ~mask` para quitar).
- `Entity` declara `friend class EntityManager` y deja privados sus `addComponent`/`removeComponent`/`addTag`/`removeTag`: solo el manager puede modificar las máscaras, así no se desincronizan del slotmap.
- Añadido `getComponent<CMP>(e)`, que devuelve una referencia al componente de la entidad, con una sobrecarga `const` del manager que devuelve `const CMP&`. Ambas reciben `const Entity&`.
- Añadidas las sobrecargas `const` de `ComponentStorage::getStorage<CMP>()` y `SlotMap::operator[]` para soportar el `getComponent` const.
- Corregido `addTags`/`removeTags`: el fold `(SWELTER_ASSERT(...), ...)` no compilaba en release, porque la macro expandía a `static_cast<void>(0)` sin el pack. Ahora delegan en `addTag<TAGs>(e)`/`removeTag<TAGs>(e)`, que ya llevan el assert.

### Decisiones de diseño
- `getComponent` recibe la entidad como `const` en ambas sobrecargas: la entidad solo guarda la máscara y la clave, y el componente vive en el storage del manager. La constness del componente devuelto la decide el manager, no la entidad.
- Las versiones con pack (`addTags`/`removeTags`) delegan en las individuales para no duplicar el assert.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- No meter un parameter pack dentro de una macro que puede desaparecer en release: si la expansión deja de mencionar el pack, la fold expression no compila.
- Para devolver `const T&` desde un método `const`, toda la cadena de acceso (storage, slotmap) necesita su sobrecarga `const`.

### Próximos pasos
- Realizar el precacheado para los sistemas: que el `foreach` recorra un array precacheado con las entidades que cumplen la firma del sistema.

---

## 2026-10-14

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 4h

### Qué he hecho hoy
- Arreglada la definición fuera de clase de `addComponent` (faltaba separar la cabecera `template<>` de la clase y la del método, por eso la declaración era incompatible).
- Añadidos `addComponents` y `deleteComponent`/`deleteComponents`, que expanden un parameter pack de tipos con fold expressions (`(f<CMPs>(...), ...)`) y usan `std::forward` para preservar la categoría de valor de cada componente.
- Implementado `type_at<i, Ts...>` (y `type_at_t`) en `typetraits.hpp`, con `static_assert` de rango, y expuesto como `Typelist::at<i>` y `type_traits::at<i>`.
- `removeEntity` ahora elimina todos los componentes de la entidad: `removeEntityimp` recorre `std::make_index_sequence<cmpinfo::list_size>` y, para cada índice, llama a `removeIfPresent<cmpinfo::at<I>>(e)` mediante una fold expression (sin lambda).
- Corregido `removeComponent`: la clave se leía sin inicializar; ahora se obtiene con `getComponentKey<CMP>()`. `Entity::removeComponent` limpia el bit con `&= ~mask` en lugar de invertirlo con `^=`.
- `addComponent` pasa a usar forwarding reference con `std::remove_cvref_t<CMP>` para el tipo real del componente, de modo que acepta lvalues y rvalues (copia o mueve en el `push_back` del slotmap). `addComponents` deduce los tipos sin `<CMPs>` explícito.
- Documentado `typetraits.hpp` con comentarios estilo Doxygen.

### Decisiones de diseño
- Definir los métodos plantilla de `EntityManager` fuera de la clase con doble cabecera `template<typename CMPS, typename TAGS, std::size_t Capacity> template<typename CMP>`, manteniendo el patrón ya usado para `createEntity`/`addEntity`.
- Sustituir la lambda de `removeEntityimp` por un método plantilla `removeIfPresent<CMP>`, que deja el fold en una sola expresión y es más legible.
- `addComponent` no se llama con el tipo explícito (`addComponent<T>(e, x)`): con el tipo fijado a mano, `CMP&&` deja de ser forwarding reference y no admite lvalues.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- Diferencia entre `std::move` y `std::forward` en forwarding references: `forward` reenvía la categoría de valor original (lvalue/rvalue) según el tipo deducido del pack, `move` la fuerza siempre a rvalue.
- Un índice runtime no puede usarse para indexar un parameter pack de tipos: el tipo con el que se instancia una plantilla debe resolverse en compile-time.
- Con `std::index_sequence<I...>` no hay un array de índices en runtime, sino un pack de constantes compile-time; cada `I` sirve para instanciar `at<I>`.
- `T&&` solo es forwarding reference cuando `T` se deduce; con el tipo explícito es una referencia a rvalue y no enlaza con lvalues.

### Próximos pasos
- Crear `addTag`/`removeTag`.
- Crear `getComponent<CMP>(e)` que devuelve una referencia al componente de dicha entidad.

---

## 2026-09-23

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 6h

### Qué he hecho hoy
- ComponentStorage realizado, el tipo del almacenamiento se deduce en tiempo de compilacion, metafunciones para devolver el storage de cada componente
- En el entitymanager he diseñado el addComponent, que añade un componente nuevo al slotmap asi como en la entidad (Actualizando la mascara y añadiendo la Key)

### Decisiones de diseño
- Añadir un componente ya existente salta un warning y devuelve el componente actual de la entidad.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- Flujo de manejo de errores 

### Próximos pasos
- Borrar componente, asi como borrar entidad(importante borrar todos los cmps de la entidad).
- El forech() precacheado por la firma de los sistemas.

---

## 2026-09-18

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 6h

### Qué he hecho hoy
- Metaprogramar para deducir directamente el tipo del Storage: std::tuple<Slotmap<Cmps, Capacity> ....>,
- Type_traits para componentes y tags, que permiten asignar una id a cada una.

### Decisiones de diseño
- Tupla como almacenador de Slotmaps.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- Repaso sobre templates y metaprogramacion

### Próximos pasos
- Crear el componentStorage y permiter asociar los identificadors de cada cmps, tag a las entidades del manager.

---

## 2026-09-14

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 3h

### Qué he hecho hoy
- Implementar el Slotmap para el dummy ECS

### Decisiones de diseño
- ECS con array(tamaño estatico) se podria haber usado vector, pero como lo que se quiere es hacerlo lo mas simple posible.

### Problemas / bloqueos
- Ninguno

### Aprendizajes
- Repaso sobre que era un Slotmap y su funcionamiento interno

### Próximos pasos
- Metaprogramacion para tener los cmps traits y poder actualizar las mascaras de nuestras entidades.

---

## 2026-09-09

**Fase:** Fase1 - ECS basico

**Tiempo invertido:** 1h

### Qué he hecho hoy
- Creada la rama sw/ecs/basic/1.0 Donde se desarrolla un ECS basico con slotmaps.
- Diseñar la carcasa de EntityManager.

### Decisiones de diseño
_(elecciones tomadas y por qué, alternativas descartadas)_
- Entity sera un struct dentro de EntityManager. Las entidades viven para el EntityManager
- Usar template para pasar la lista de componentes existentes a la clase.

### Problemas / bloqueos
- Necesito desarrollar el almacenamiento para los componentes (Slotmaps).
- Necesito metaprogramacion para las CMPs traits que mas adelante usaremos para gestionar nuestras entidades.

### Aprendizajes
_(algo nuevo entendido sobre DOD, arquetipos, concurrencia, etc.)_
- NA (Ya hice esto en la carrera) 

### Próximos pasos
- Ver los videos de Francisco Gallego Duran (Profesor Retroman), sobre [Slotmaps](https://www.youtube.com/watch?v=ZfWF9tqQOh0) y [metaprogramcion](https://www.youtube.com/watch?v=4NKbmCfZ9OI).
- Una vez vistos los videos, proceder a implementarlo en este ECS basico.

---
## 2026-09-07

**Fase:** Fase0 - Puesta en marcha

**Tiempo invertido:** 1h
### Qué he hecho hoy
- He visualizado la conferencia de  Vittorio Romeo en la CppCon 2025 sobre [Practical Data-Oriented Design in C++](https://www.youtube.com/watch?v=SzjJfKHygaQ)

### Decisiones de diseño
- NA

### Problemas / bloqueos
- NA

### Aprendizajes
- He aprendido sobre el diseño orientado a datos:
    - Los datos estan siempre expuestos.
    - Se centra en la actualizacion del estado de los mismos datos.
    - El bucle es el que decide como se actualizan dichos datos.
    - Estudiar el hardware donde piensas trabajar para poder exprimirlo al maximo.
    - Suprimir herencia/single heap allocations.

### Próximos pasos
- Implementar un ECS sencillo empleando el DOD (Data oriented desing).

## 2026-09-05

**Fase:** Fase0 - Puesta en marcha

**Tiempo invertido:** 2h

### Qué he hecho hoy
- Instalado herramientas necesarias (Msys, Camke, mingw... )
- Configurado CMajeLists.txt para compilar de manera sencilla el proyecto
- Creado ecs.hpp/ecs.cpp y main.cpp como prueba
- Todo compila y se ejecuta sin problema.

### Decisiones de diseño
- Usar Cmake debido a su facilidad y ser ampliamente usado para librerias
- Estructura del proyecto carpeta code/source + code/include
- Se usara la version de C++ 23

### Problemas / bloqueos
- Instalar todo lo necesario para poder compilar C++ y usar cmake.
- Decidir la estructura de la libreria

### Aprendizajes
- Como funciona Cmake, añadir librerias, archivos de cabecera, flags...

### Próximos pasos
- Investigar sobre el DOD (data oriented desing)
- Primer prototipo de ECS sencillo

---
## 2026-09-05

**Fase:** Fase 0 — Puesta en marcha.

**Tiempo invertido:** 3h

### Qué he hecho hoy
- Creada la organización `heatstroke-engine` en GitHub.
- Repositorio principal `HeatStroke` creado.
- Definida la licencia (MIT + cláusula de atribución).
- Repo del ECS creado como `heatstroke-ecs`.

### Decisiones de diseño
- Cada subsistema del motor tendrá su propio repo bajo la organización, prefijado con `heatstroke-` para mantener consistencia.

### Problemas / bloqueos
- Ninguno relevante hoy, trabajo organizativo más que técnico.

### Aprendizajes
- Diferencia entre licencias OSI puras (MIT/Apache) y licencias con cláusula de atribución tipo BSD-4-Clause.

### Próximos pasos
- Preparar el entorno para poder compilar C++ empleando CMAKE.

---
