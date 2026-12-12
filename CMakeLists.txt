# =========================================================================
# 1) CABECERA: versión mínima de CMake y datos del proyecto.
#    "project()" también fija internamente PROJECT_VERSION, PROJECT_IS_TOP_LEVEL, etc.
# =========================================================================
cmake_minimum_required(VERSION 3.21)   # 3.21: PROJECT_IS_TOP_LEVEL

project(Swelter
    VERSION 0.1.0
    DESCRIPTION "Archetype-based Entity Component System in C++23"
    HOMEPAGE_URL "https://github.com/heatstroke-engine/Swelter-ECS"
    LANGUAGES CXX   # este proyecto solo usa C++ (no C)
)

include(FetchContent)               # Google Benchmark y EnTT, solo para los benchmarks
include(GNUInstallDirs)             # rutas estándar de instalación (include/, lib/...)
include(CMakePackageConfigHelpers)  # SwelterConfig.cmake y SwelterConfigVersion.cmake

# =========================================================================
# 2) ESTÁNDAR DE C++ Y FLAGS DEL COMPILADOR
#    Solo afectan a los targets de este proyecto (sandbox, tests, benchmarks).
#    A quien use Swelter no se le impone nada: la librería solo exige C++23
#    con target_compile_features (apartado 3).
# =========================================================================
set(CMAKE_CXX_STANDARD 23)             # <- versión de C++ (17, 20, 23...)
set(CMAKE_CXX_STANDARD_REQUIRED ON)    # falla si el compilador no lo soporta
set(CMAKE_CXX_EXTENSIONS OFF)          # usa -std=c++23 puro, no -std=gnu++23

set(CXX_FLAGS_COMUNES "")
if(MSVC)
    list(APPEND CXX_FLAGS_COMUNES /W4)
    # Sin excepciones (D-12): se quita el /EHsc que CMake pone por defecto, y _HAS_EXCEPTIONS=0
    # hace que la librería estándar de Microsoft no las use. Vale también para clang-cl.
    # CMAKE_CXX_FLAGS es de este directorio: si Swelter se añade con add_subdirectory,
    # no cambia los flags del proyecto que lo incluye.
    string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    list(APPEND CXX_FLAGS_COMUNES /EHs-c- /D_HAS_EXCEPTIONS=0)
else()
    list(APPEND CXX_FLAGS_COMUNES -Wall -Wextra -Wpedantic)
    # Sin excepciones (D-12): ningún target del proyecto lanza ni captura.
    list(APPEND CXX_FLAGS_COMUNES -fno-exceptions)
endif()

# Ejemplo de cómo añadir tus propias flags a mano:
# list(APPEND CXX_FLAGS_COMUNES -march=native)

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # genera compile_commands.json (autocompletado en editores)
endif()

# =========================================================================
# 3) LA LIBRERÍA
#    Solo cabeceras (INTERFACE: no hay nada que compilar ni que enlazar).
#    Todo está en code/ecs/include: swelter.hpp y la carpeta swelter/.
#    Quien la use enlaza Swelter::Swelter, igual con add_subdirectory,
#    FetchContent o find_package.
# =========================================================================
add_library(swelter INTERFACE)
add_library(Swelter::Swelter ALIAS swelter)

# BUILD_INTERFACE: la ruta dentro del repositorio. INSTALL_INTERFACE: la ruta una vez instalada.
target_include_directories(swelter INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/code/ecs/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

# Lo único que se exige a quien use Swelter: C++23.
target_compile_features(swelter INTERFACE cxx_std_23)

# Al instalarlo, el target exportado se llama Swelter::Swelter (NAMESPACE + EXPORT_NAME).
set_target_properties(swelter PROPERTIES EXPORT_NAME Swelter)

# Con MinGW, los ejecutables de este proyecto enlazan el runtime de C++ de forma estática:
# así no dependen de libstdc++-6.dll / libgcc_s_*.dll al ejecutarse fuera de la terminal de MSYS2.
# Va en los ejecutables y no en la librería (una librería no debe imponer cómo se enlaza el programa
# del usuario), y solo si este es el proyecto principal. add_link_options afecta a los targets
# creados después, así que tiene que ir antes de los add_executable.
if(MINGW AND PROJECT_IS_TOP_LEVEL)
    add_link_options(-static-libgcc -static-libstdc++ -static)
endif()

# =========================================================================
# 4) OPCIONES
#    Sandbox y tests solo se compilan por defecto si Swelter es el proyecto
#    principal: quien lo añada con add_subdirectory o FetchContent solo
#    obtiene la librería. Los benchmarks siempre se activan a mano (preset bench).
# =========================================================================
option(SWELTER_BUILD_SANDBOX "Compilar el ejecutable de pruebas sandbox" ${PROJECT_IS_TOP_LEVEL})
option(SWELTER_BUILD_TESTS "Compilar el ejecutable de tests unitarios" ${PROJECT_IS_TOP_LEVEL})
option(SWELTER_BUILD_BENCHMARKS "Compilar el ejecutable de Google benchmarks" OFF)
option(SWELTER_BUILD_ENTT_BENCHMARKS "Compilar el ejecutable de Google benchmarks con EnTT" OFF)
option(SWELTER_INSTALL "Generar las reglas de instalación (cmake --install)" ${PROJECT_IS_TOP_LEVEL})

# =========================================================================
# 5) EJECUTABLE DE PRUEBA (sandbox)
#    target_link_libraries lo conecta con Swelter::Swelter: hereda sus
#    include dirs y el requisito de C++23.
# =========================================================================
if(SWELTER_BUILD_SANDBOX)
    add_executable(hsecs_sandbox sandbox/main.cpp)
    target_link_libraries(hsecs_sandbox PRIVATE Swelter::Swelter)
    target_compile_options(hsecs_sandbox PRIVATE ${CXX_FLAGS_COMUNES})
endif()

# =========================================================================
# 6) TESTS UNITARIOS
#    Un ejecutable aparte con todos los tests (tests/). Cada archivo es una
#    suite; para añadir uno nuevo, se lista aquí.
#    Se ejecuta directamente (hsecs_tests [filtro]) o con ctest.
# =========================================================================
if(SWELTER_BUILD_TESTS)
    add_executable(hsecs_tests
        tests/main.cpp
        tests/test.hpp
        tests/common.hpp
        tests/test_storage.cpp
        tests/test_world.cpp
        tests/test_typetraits.cpp
        tests/test_query.cpp
        tests/test_commandbuffer.cpp
        tests/test_schedule.cpp
        tests/test_singleton.cpp
    )
    target_link_libraries(hsecs_tests PRIVATE Swelter::Swelter)
    target_compile_options(hsecs_tests PRIVATE ${CXX_FLAGS_COMUNES})

    # Los tests usan los accesos debug* y las aserciones del ECS, así que siempre
    # se compilan con SWELTER_DEBUG=1, también en Release (Release prueba el código optimizado).
    target_compile_definitions(hsecs_tests PRIVATE SWELTER_DEBUG=1)

    enable_testing()
    add_test(NAME swelter_tests COMMAND hsecs_tests)
endif()

# =========================================================================
# 7) BENCHMARKS (D-01)
# =========================================================================
if(SWELTER_BUILD_BENCHMARKS OR SWELTER_BUILD_ENTT_BENCHMARKS)
    FetchContent_Declare(googlebenchmark GIT_REPOSITORY "https://github.com/google/benchmark.git" GIT_TAG v1.10.0 GIT_SHALLOW true)
    # Disable default Google Benchmark ouwn tests
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_EXCEPTIONS OFF CACHE BOOL "" FORCE)   # como el resto del proyecto (D-12)
    FetchContent_MakeAvailable(googlebenchmark)
endif()

set(TEST_EXECUTABLES hsecs_benchmarks hsecs_benchmarks_32 hsecs_benchmarks_64)

if(SWELTER_BUILD_BENCHMARKS)
    foreach(executable_name ${TEST_EXECUTABLES})
        add_executable(${executable_name} benchmarks/benchmarks.cpp
            benchmarks/benchmarks.hpp benchmarks/bench_main.hpp)
        target_link_libraries(${executable_name} PRIVATE Swelter::Swelter)
        target_link_libraries(${executable_name} PRIVATE benchmark::benchmark)
        if(executable_name STREQUAL "hsecs_benchmarks")
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=16)
        elseif(executable_name STREQUAL "hsecs_benchmarks_32")
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=32)
        else()
            target_compile_definitions(${executable_name} PRIVATE SWELTER_CHUNK_KB=64)
        endif()
        target_compile_options(${executable_name} PRIVATE ${CXX_FLAGS_COMUNES})
    endforeach()
endif()

if(SWELTER_BUILD_ENTT_BENCHMARKS)
    # SYSTEM: EnTT headers are treated as system headers, so our -Wall -Wextra -Wpedantic don't warn about them
    FetchContent_Declare(entt GIT_REPOSITORY "https://github.com/skypjack/entt.git" GIT_TAG v4.0.0 GIT_SHALLOW true SYSTEM)
    FetchContent_MakeAvailable(entt)
    add_executable(entt_benchmarks benchmarks/enttbenchmarks.cpp
        benchmarks/enttbenchmarks.hpp benchmarks/bench_main.hpp)
    target_link_libraries(entt_benchmarks PRIVATE benchmark::benchmark)
    target_link_libraries(entt_benchmarks PRIVATE EnTT::EnTT)
    target_compile_options(entt_benchmarks PRIVATE ${CXX_FLAGS_COMUNES})
    # Enlaza el runtime estático de MinGW igual que hsecs_benchmarks, por el add_link_options del apartado 3.
endif()

# =========================================================================
# 8) INSTALACIÓN
#    cmake --install copia las cabeceras y un paquete de CMake, para que otro
#    proyecto pueda hacer:
#        find_package(Swelter 0.1 REQUIRED)
#        target_link_libraries(mi_juego PRIVATE Swelter::Swelter)
# =========================================================================
if(SWELTER_INSTALL)
    set(SWELTER_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/Swelter")   # dónde busca find_package

    # Las cabeceras: el contenido de code/ecs/include va a <prefijo>/include.
    install(DIRECTORY code/ecs/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    # El target, exportado a SwelterTargets.cmake con el nombre Swelter::Swelter.
    install(TARGETS swelter EXPORT SwelterTargets)
    install(EXPORT SwelterTargets
        NAMESPACE Swelter::
        DESTINATION ${SWELTER_CMAKE_DIR}
    )

    # SwelterConfig.cmake: lo que lee find_package. Solo incluye SwelterTargets.cmake.
    configure_package_config_file(cmake/SwelterConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfig.cmake"
        INSTALL_DESTINATION ${SWELTER_CMAKE_DIR}
    )

    # SwelterConfigVersion.cmake: qué versiones pedidas acepta esta.
    # SameMinorVersion: en 0.x un cambio de minor puede romper la API, así que 0.1.* solo vale para 0.1.
    # ARCH_INDEPENDENT: solo cabeceras, vale igual para 32 y 64 bits.
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion
        ARCH_INDEPENDENT
    )

    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/SwelterConfigVersion.cmake"
        DESTINATION ${SWELTER_CMAKE_DIR}
    )
endif()
