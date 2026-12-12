#pragma once

/**
 * @file version.hpp
 * @brief Version of Swelter, following Semantic Versioning (https://semver.org).
 *
 * This header is the only place where the version is written: CMakeLists.txt reads it from here,
 * so the C++ macros and the CMake package (find_package(Swelter 0.1)) always agree.
 * While the major version is 0, a new minor version may break the API.
 */

#define SWELTER_VERSION_MAJOR 0    ///< Changes when the API breaks (from 1.0 on).
#define SWELTER_VERSION_MINOR 1    ///< Changes with new features (and, before 1.0, API breaks).
#define SWELTER_VERSION_PATCH 0    ///< Changes with fixes that don't change the API.

/// @brief The version as one number, to compare in `#if`: `MAJOR * 10000 + MINOR * 100 + PATCH` (0.1.0 is 100).
#define SWELTER_VERSION (SWELTER_VERSION_MAJOR * 10000 + SWELTER_VERSION_MINOR * 100 + SWELTER_VERSION_PATCH)

// Two levels so the argument is expanded first: SWELTER_DETAIL_STRINGIFY(SWELTER_VERSION_MAJOR) gives "0", not "SWELTER_VERSION_MAJOR"
#define SWELTER_DETAIL_STRINGIFY_IMPL(x) #x
#define SWELTER_DETAIL_STRINGIFY(x) SWELTER_DETAIL_STRINGIFY_IMPL(x)

/// @brief The version as text, e.g. `"0.1.0"`, built from the three numbers above.
#define SWELTER_VERSION_STRING                                                          \
    SWELTER_DETAIL_STRINGIFY(SWELTER_VERSION_MAJOR) "."                                 \
    SWELTER_DETAIL_STRINGIFY(SWELTER_VERSION_MINOR) "."                                 \
    SWELTER_DETAIL_STRINGIFY(SWELTER_VERSION_PATCH)
