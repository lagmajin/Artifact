cmake_minimum_required(VERSION 3.30)

# The experimental import-std gate UUID is version-specific.
if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.4.0")
    set(_artifact_import_std_uuid "f35a9ac6-8463-4d38-8eec-5d6008153e7d")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.3.0")
    set(_artifact_import_std_uuid "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0.3")
    set(_artifact_import_std_uuid "d0edc3af-4c50-42ea-a356-e2862fe7a444")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0.0")
    set(_artifact_import_std_uuid "a9e1cf81-9932-4810-974b-6eccaf14e457")
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "3.31.8")
    set(_artifact_import_std_uuid "d0edc3af-4c50-42ea-a356-e2862fe7a444")
else()
    set(_artifact_import_std_uuid "0e5b6991-d74f-4b3d-a41c-cf096e0b2508")
endif()
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "${_artifact_import_std_uuid}")
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "${_artifact_import_std_uuid}" CACHE STRING
    "Version-specific gate for import std (CMake 3.30+)" FORCE)
set(CMAKE_CXX_MODULE_STD OFF CACHE BOOL "Keep import std opt-in during toolchain detection" FORCE)
set(CMAKE_CXX_STANDARD 23 CACHE STRING "Required for import std detection" FORCE)
set(CMAKE_CXX_STANDARD_REQUIRED ON CACHE BOOL "" FORCE)

project(Artifact)

if(WIN32)
    add_compile_definitions(PLATFORM_WIN32)
endif()

# Only the toolchain-detection phase needs the global import-std default.
# Reset it before adding subdirectories so third-party targets do not inherit
# CXX_MODULE_STD unless they opt in explicitly.
set(CMAKE_CXX_MODULE_STD OFF CACHE BOOL "" FORCE)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(ARTIFACT_MSVC_MODULES_JSON "")

    get_filename_component(_std_x64   "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_std_host  "${_std_x64}" DIRECTORY)
    get_filename_component(_std_bin   "${_std_host}" DIRECTORY)
    get_filename_component(_std_root  "${_std_bin}" DIRECTORY)
    if(EXISTS "${_std_root}/modules/modules.json")
        set(ARTIFACT_MSVC_MODULES_JSON "${_std_root}/modules/modules.json")
    endif()

    if(NOT ARTIFACT_MSVC_MODULES_JSON)
        file(GLOB_RECURSE _std_ixx_cands LIST_DIRECTORIES FALSE
            "C:/Program Files/Microsoft Visual Studio/2022/*/VC/Tools/MSVC/14.*/modules/modules.json"
            "C:/Program Files/Microsoft Visual Studio/18/*/VC/Tools/MSVC/14.*/modules/modules.json")
        list(SORT _std_ixx_cands ORDER DESCENDING)
        if(_std_ixx_cands)
            list(GET _std_ixx_cands 0 ARTIFACT_MSVC_MODULES_JSON)
        endif()
    endif()

    if(ARTIFACT_MSVC_MODULES_JSON)
        set(CMAKE_CXX_STDLIB_MODULES_JSON
            "${ARTIFACT_MSVC_MODULES_JSON}"
            CACHE FILEPATH "MSVC standard library module metadata override" FORCE)
    endif()

    get_filename_component(_artifact_msvc_include_root "${_std_root}/include" ABSOLUTE)
    file(GLOB _artifact_windows_sdk_include_versions LIST_DIRECTORIES TRUE
        "C:/Program Files (x86)/Windows Kits/10/Include/10.*")
    if(_artifact_windows_sdk_include_versions)
        list(SORT _artifact_windows_sdk_include_versions ORDER DESCENDING)
        list(GET _artifact_windows_sdk_include_versions 0 _artifact_windows_sdk_include_root)
    endif()

    set(_artifact_std_include_dirs "")
    if(EXISTS "${_artifact_msvc_include_root}")
        list(APPEND _artifact_std_include_dirs "${_artifact_msvc_include_root}")
    endif()
    foreach(_artifact_sdk_subdir IN ITEMS ucrt shared um winrt)
        if(EXISTS "${_artifact_windows_sdk_include_root}/${_artifact_sdk_subdir}")
            list(APPEND _artifact_std_include_dirs "${_artifact_windows_sdk_include_root}/${_artifact_sdk_subdir}")
        endif()
    endforeach()

    if(_artifact_std_include_dirs)
        # These directories are supplied by the Visual Studio environment and
        # by CMake's MSVC toolchain discovery.  Earlier configurations also
        # appended them to the cached global flags on every reconfigure,
        # eventually making Ninja's cl.exe command exceed CreateProcess's
        # command-line limit.  Remove that legacy cache state instead of
        # adding another copy.
        foreach(_artifact_include_dir IN LISTS _artifact_std_include_dirs)
            foreach(_artifact_language_flags CMAKE_C_FLAGS CMAKE_CXX_FLAGS)
                string(REPLACE " /I\"${_artifact_include_dir}\"" ""
                    ${_artifact_language_flags} "${${_artifact_language_flags}}")
            endforeach()
        endforeach()
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS}" CACHE STRING "C flags without duplicated MSVC include paths" FORCE)
        set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}" CACHE STRING "CXX flags without duplicated MSVC include paths" FORCE)
    endif()
endif()

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

function(artifact_enable_delay_load target)
    if(NOT WIN32 OR NOT MSVC)
        return()
    endif()

    cmake_parse_arguments(AEDL "" "" "DEBUG_DLLS;RELEASE_DLLS" ${ARGN})
    if(NOT AEDL_DEBUG_DLLS AND NOT AEDL_RELEASE_DLLS)
        return()
    endif()

    get_filename_component(_artifact_msvc_link_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_artifact_msvc_link_dir "${_artifact_msvc_link_dir}" DIRECTORY)
    get_filename_component(_artifact_msvc_link_dir "${_artifact_msvc_link_dir}" DIRECTORY)
    get_filename_component(_artifact_msvc_link_dir "${_artifact_msvc_link_dir}" DIRECTORY)
    set(_artifact_delayimp_lib "${_artifact_msvc_link_dir}/lib/x64/delayimp.lib")
    if(EXISTS "${_artifact_delayimp_lib}")
        target_link_libraries(${target} PRIVATE "${_artifact_delayimp_lib}")
    else()
        target_link_libraries(${target} PRIVATE delayimp)
    endif()
    foreach(dllName IN LISTS AEDL_DEBUG_DLLS)
        target_link_options(${target} PRIVATE "$<$<CONFIG:Debug>:/DELAYLOAD:${dllName}>")
    endforeach()
    foreach(dllName IN LISTS AEDL_RELEASE_DLLS)
        target_link_options(${target} PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/DELAYLOAD:${dllName}>")
    endforeach()
endfunction()

set(ARTIFACT_COMPILER_MSVC_CL OFF)
set(ARTIFACT_COMPILER_CLANG_CL OFF)
set(ARTIFACT_COMPILER_CLANG_GNU OFF)
set(ARTIFACT_COMPILER_INTELLLVM_CL OFF)
set(ARTIFACT_COMPILER_INTELLLVM_GNU OFF)
set(ARTIFACT_FRONTEND_MSVC OFF)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(ARTIFACT_COMPILER_MSVC_CL ON)
    set(ARTIFACT_FRONTEND_MSVC ON)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND
       CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(ARTIFACT_COMPILER_CLANG_CL ON)
    set(ARTIFACT_FRONTEND_MSVC ON)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM" AND
       CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(ARTIFACT_COMPILER_INTELLLVM_CL ON)
    set(ARTIFACT_FRONTEND_MSVC ON)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "IntelLLVM")
    set(ARTIFACT_COMPILER_INTELLLVM_GNU ON)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND
       CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND WIN32)
    set(ARTIFACT_COMPILER_CLANG_GNU ON)
endif()

if(NOT TARGET ArtifactCore)
    if(NOT TARGET ufbx AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/ufbx/CMakeLists.txt")
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../third_party/ufbx"
                         "${CMAKE_CURRENT_BINARY_DIR}/ufbx"
                         EXCLUDE_FROM_ALL)
    endif()

    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ArtifactCore"
                     "${CMAKE_CURRENT_BINARY_DIR}/ArtifactCore")
endif()

if(NOT TARGET ArtifactWidgets)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ArtifactWidgets"
                     "${CMAKE_CURRENT_BINARY_DIR}/ArtifactWidgets")
endif()

# ---------------------------------------------------------------------------
# Version
# ---------------------------------------------------------------------------
set(ARTIFACT_VERSION_MAJOR 0)
set(ARTIFACT_VERSION_MINOR 9)
set(ARTIFACT_VERSION_PATCH 0)
set(ARTIFACT_VERSION "${ARTIFACT_VERSION_MAJOR}.${ARTIFACT_VERSION_MINOR}.${ARTIFACT_VERSION_PATCH}")

option(ARTIFACT_EMBED_BUILD_METADATA
    "Embed current Git revision, dirty state, and configuration timestamp" OFF)

# Do not invoke Git or churn AppMain's compile definitions for ordinary
# developer builds.  Release/diagnostic builds can opt in when provenance is
# required in the window title and --version output.
set(ARTIFACT_BUILD_GIT_HASH "dev")
set(ARTIFACT_BUILD_DIRTY "not-checked")
set(ARTIFACT_BUILD_TIMESTAMP "local")
if(ARTIFACT_EMBED_BUILD_METADATA)
    find_program(ARTIFACT_GIT_EXECUTABLE git)
    if(ARTIFACT_GIT_EXECUTABLE)
        execute_process(
            COMMAND "${ARTIFACT_GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" rev-parse --short=12 HEAD
            OUTPUT_VARIABLE ARTIFACT_BUILD_GIT_HASH
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(NOT ARTIFACT_BUILD_GIT_HASH)
            set(ARTIFACT_BUILD_GIT_HASH "unknown")
        endif()

        execute_process(
            COMMAND "${ARTIFACT_GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}" status --porcelain --untracked-files=no
            OUTPUT_VARIABLE ARTIFACT_GIT_STATUS
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(ARTIFACT_GIT_STATUS)
            set(ARTIFACT_BUILD_DIRTY "dirty")
        else()
            set(ARTIFACT_BUILD_DIRTY "clean")
        endif()
    endif()
    string(TIMESTAMP ARTIFACT_BUILD_TIMESTAMP "%Y-%m-%dT%H:%M:%SZ" UTC)
endif()

# ---------------------------------------------------------------------------
# Explicit source manifest
# ---------------------------------------------------------------------------
# Do not recursively discover application sources during configure.  New
# files must be registered in cmake/ArtifactSources.cmake, where public
# source-only .cppm units are listed in ARTIFACT_APP_MODULE_SOURCES.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArtifactSources.cmake")
set(APP_MODULES ${ARTIFACT_APP_MODULE_SOURCES})
set(APP_IMPL ${ARTIFACT_APP_IMPL_SOURCES})
set(APP_ENTRY_SOURCES ${ARTIFACT_APP_ENTRY_SOURCES})

# The generated manifest is rooted at cmake/ and therefore contains
# "../" segments, while split target manifests use normalized absolute paths.
# Normalize both lists before the REMOVE_ITEM partitioning below so a source
# is owned by exactly one CXX_MODULES target.
set(_artifact_normalized_app_modules)
foreach(_artifact_source IN LISTS APP_MODULES)
    file(REAL_PATH "${_artifact_source}" _artifact_source_real)
    list(APPEND _artifact_normalized_app_modules "${_artifact_source_real}")
endforeach()
set(APP_MODULES ${_artifact_normalized_app_modules})

set(_artifact_normalized_app_impl)
foreach(_artifact_source IN LISTS APP_IMPL)
    file(REAL_PATH "${_artifact_source}" _artifact_source_real)
    list(APPEND _artifact_normalized_app_impl "${_artifact_source_real}")
endforeach()
set(APP_IMPL ${_artifact_normalized_app_impl})

# CMake's Ninja dyndep requires module partitions to belong to a CXX_MODULES
# file set even though they are private implementation units rather than
# exported module interfaces.
# Partition/source-only classification scans every APP_IMPL file with
# file(STRINGS) on each configure (~800 files). Cache the classification
# by path+mtime in the binary dir and rescan only changed/new files.
# Cache misses run the exact original regexes, so results are unchanged.
set(_artifact_partition_cache_file
    "${CMAKE_BINARY_DIR}/artifact-partition-cache.cmake")
set(_artifact_partition_cache_paths)
set(_artifact_partition_cache_data)
if(EXISTS "${_artifact_partition_cache_file}")
    include("${CMAKE_BINARY_DIR}/artifact-partition-cache.cmake")
endif()
set(_artifact_module_partitions)
set(_artifact_source_only_modules)
set(_artifact_partition_cache_dirty OFF)
set(_artifact_partition_cache_new_paths)
set(_artifact_partition_cache_new_data)
set(_artifact_app_module_names)
foreach(_artifact_public_module IN LISTS APP_MODULES)
    get_filename_component(_artifact_public_name "${_artifact_public_module}" NAME_WE)
    list(APPEND _artifact_app_module_names "${_artifact_public_name}")
endforeach()
foreach(_artifact_impl IN LISTS APP_IMPL)
    string(REPLACE "\\" "/" _artifact_impl_key "${_artifact_impl}")
    file(TIMESTAMP "${_artifact_impl}" _artifact_impl_mtime "%Y-%m-%d %H:%M:%S")
    list(FIND _artifact_partition_cache_paths "${_artifact_impl_key}" _artifact_cache_idx)
    set(_artifact_is_partition FALSE)
    set(_artifact_has_export FALSE)
    set(_artifact_cache_hit FALSE)
    if(NOT _artifact_cache_idx EQUAL -1)
        list(GET _artifact_partition_cache_data ${_artifact_cache_idx} _artifact_cache_entry)
        string(REPLACE "|" ";" _artifact_cache_fields "${_artifact_cache_entry}")
        list(GET _artifact_cache_fields 0 _artifact_cached_mtime)
        if(_artifact_cached_mtime STREQUAL _artifact_impl_mtime)
            set(_artifact_cache_hit TRUE)
            list(GET _artifact_cache_fields 1 _artifact_cached_partition)
            list(GET _artifact_cache_fields 2 _artifact_cached_export)
            if(_artifact_cached_partition STREQUAL "1")
                set(_artifact_is_partition TRUE)
            endif()
            if(_artifact_cached_export STREQUAL "1")
                set(_artifact_has_export TRUE)
            endif()
        endif()
    endif()
    if(NOT _artifact_cache_hit)
        set(_artifact_partition_cache_dirty ON)
        file(STRINGS "${_artifact_impl}" _artifact_partition_declarations
            REGEX "^[ \t]*(export[ \t]+)?module[ \t]+[A-Za-z_][A-Za-z0-9_.]*:")
        if(_artifact_partition_declarations)
            set(_artifact_is_partition TRUE)
        endif()
        if(NOT _artifact_is_partition)
            file(STRINGS "${_artifact_impl}" _artifact_export_module_lines
                REGEX "^[ \\t]*export[ \\t]+module[ \\t]+")
            if(_artifact_export_module_lines)
                set(_artifact_has_export TRUE)
            endif()
        endif()
    endif()
    list(APPEND _artifact_partition_cache_new_paths "${_artifact_impl_key}")
    if(_artifact_is_partition)
        list(APPEND _artifact_partition_cache_new_data "${_artifact_impl_mtime}|1|0")
        list(APPEND _artifact_module_partitions "${_artifact_impl}")
    elseif(_artifact_has_export)
        list(APPEND _artifact_partition_cache_new_data "${_artifact_impl_mtime}|0|1")
        get_filename_component(_artifact_impl_name "${_artifact_impl}" NAME_WE)
        list(FIND _artifact_app_module_names "${_artifact_impl_name}" _artifact_name_idx)
        if(_artifact_name_idx EQUAL -1)
            list(APPEND _artifact_source_only_modules "${_artifact_impl}")
        endif()
    else()
        list(APPEND _artifact_partition_cache_new_data "${_artifact_impl_mtime}|0|0")
    endif()
endforeach()
if(_artifact_partition_cache_dirty)
    set(_artifact_cache_content "set(_artifact_partition_cache_paths\n")
    foreach(_artifact_cache_path IN LISTS _artifact_partition_cache_new_paths)
        string(APPEND _artifact_cache_content "    \"${_artifact_cache_path}\"\n")
    endforeach()
    string(APPEND _artifact_cache_content "    )\nset(_artifact_partition_cache_data\n")
    foreach(_artifact_cache_entry IN LISTS _artifact_partition_cache_new_data)
        string(APPEND _artifact_cache_content "    \"${_artifact_cache_entry}\"\n")
    endforeach()
    string(APPEND _artifact_cache_content "    )\n")
    file(WRITE "${_artifact_partition_cache_file}" "${_artifact_cache_content}")
endif()
list(REMOVE_ITEM APP_IMPL ${_artifact_module_partitions})

# Source-only module units are intentionally kept in the generated
# implementation manifest, but CMake/MSVC also requires an `export module`
# provider to be present in a CXX_MODULES file set.  Promote only those units
# that do not already have a matching public .ixx; paired interface/implementation
# modules remain split as before. (Classification above is cached; the
# promotion lists are _artifact_module_partitions/_artifact_source_only_modules.)
list(REMOVE_ITEM APP_IMPL ${_artifact_source_only_modules})
list(APPEND APP_MODULES ${_artifact_source_only_modules})

# Composition export modules are imported by the File menu and each writer.
# Keep the complete public/implementation set explicit so an existing build
# directory cannot omit newly-added export units when the recursive glob is
# not re-evaluated until a later configure.
set(_artifact_export_modules
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportDialog.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportGamefaceWriter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportLottieWriter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportNoesisXamlWriter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportPreRenderPipeline.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportRmlUiWriter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportSession.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Export/ArtifactExportUnityUxmlWriter.ixx")
set(_artifact_export_impls
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportDialog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportGamefaceWriter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportLottieWriter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportNoesisXamlWriter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportPreRenderPipeline.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportRmlUiWriter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportSession.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/ArtifactExportUnityUxmlWriter.cpp")
foreach(_artifact_export_module IN LISTS _artifact_export_modules)
    list(FIND APP_MODULES "${_artifact_export_module}" _artifact_export_module_idx)
    if(_artifact_export_module_idx EQUAL -1)
        list(APPEND APP_MODULES "${_artifact_export_module}")
    endif()
endforeach()
foreach(_artifact_export_impl IN LISTS _artifact_export_impls)
    list(FIND APP_IMPL "${_artifact_export_impl}" _artifact_export_impl_idx)
    if(_artifact_export_impl_idx EQUAL -1)
        list(APPEND APP_IMPL "${_artifact_export_impl}")
    endif()
endforeach()

# Source-only .cppm interfaces and partitions are classified in the manifest.

# CMake の module 自動分類で AppDebuggerWidget.cppm が link 対象から漏れるケースがあるため、
# 明示的に private source として固定する。
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Diagnostics/AppDebuggerWidget.cpp" _app_debugger_widget_idx)
if(_app_debugger_widget_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Diagnostics/AppDebuggerWidget.cpp")
endif()

# CompositionManager は module/legacy 混在の影響で自動収集から漏れることがあるため固定する。
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Composition/ArtifactCompositionManager.cpp" _composition_manager_idx)
if(_composition_manager_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Composition/ArtifactCompositionManager.cpp")
endif()

# SwitchLayer はインターフェースと同名の実装 module を持つため、
# 自動分類や古い生成結果に依存せず実装を必ずターゲットへ含める。
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactSwitchLayer.cpp" _switch_layer_impl_idx)
if(_switch_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactSwitchLayer.cpp")
endif()

# OffscreenCompositionRenderer は他モジュールから import される公開モジュールなので、
# 自動分類の漏れを防ぐため明示的に CXX_MODULES に含める。
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactOffscreenCompositionRenderer.cpp" _offscreen_composition_module_idx)
if(_offscreen_composition_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactOffscreenCompositionRenderer.cpp")
endif()

# MaterialContainerLayer is a public layer module. Keep it explicitly registered
# so new-file discovery does not depend on the recursive glob pass alone.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactMaterialContainerLayer.ixx" _material_container_module_idx)
if(_material_container_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactMaterialContainerLayer.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactMaterialContainerLayer.cpp" _material_container_impl_idx)
if(_material_container_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactMaterialContainerLayer.cpp")
endif()

# SandSim2DLayer - 2D falling-sand cellular automaton layer
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactSandSim2DLayer.ixx" _sand_sim_2d_layer_module_idx)
if(_sand_sim_2d_layer_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactSandSim2DLayer.ixx")
endif()

# MpmSand2DLayer uses the independent granular MPM material model.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactMpmSand2DLayer.ixx" _mpm_sand_2d_layer_module_idx)
if(_mpm_sand_2d_layer_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactMpmSand2DLayer.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactMpmSand2DLayer.cpp" _mpm_sand_2d_layer_impl_idx)
if(_mpm_sand_2d_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactMpmSand2DLayer.cpp")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactSandSim2DLayer.cpp" _sand_sim_2d_layer_impl_idx)
if(_sand_sim_2d_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactSandSim2DLayer.cpp")
endif()

# FormParticleLayer is imported from multiple modules and should also be pinned
# explicitly so module BMI generation does not depend on the recursive glob scan.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactFormParticleLayer.ixx" _form_particle_module_idx)
if(_form_particle_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactFormParticleLayer.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactFormParticleLayer.cpp" _form_particle_impl_idx)
if(_form_particle_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactFormParticleLayer.cpp")
endif()

# Environment map layer is imported by the factory and should be pinned
# explicitly so module discovery does not depend on recursive glob timing.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactEnvironmentMapLayer.ixx" _environment_map_layer_module_idx)
if(_environment_map_layer_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactEnvironmentMapLayer.ixx")
endif()
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactEnvironmentMapLayerInitParams.ixx" _environment_map_params_module_idx)
if(_environment_map_params_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactEnvironmentMapLayerInitParams.ixx")
endif()

# Paint layer is imported by the composition overlay and brush tools, so pin it
# explicitly to avoid module discovery timing issues.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactPaintLayer.ixx" _paint_layer_module_idx)
if(_paint_layer_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactPaintLayer.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactPaintLayer.cpp" _paint_layer_impl_idx)
if(_paint_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactPaintLayer.cpp")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactEnvironmentMapLayer.cpp" _environment_map_layer_impl_idx)
if(_environment_map_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactEnvironmentMapLayer.cpp")
endif()
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactEnvironmentMapLayer.cpp"
    PROPERTIES CXX_SCAN_FOR_MODULES OFF)

# DopeSheetWidget is imported from AppMain and should be pinned explicitly so
# module discovery does not depend on the recursive glob scan.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactDopeSheetWidget.ixx" _dope_sheet_widget_module_idx)
if(_dope_sheet_widget_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactDopeSheetWidget.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/ArtifactDopeSheetWidget.cpp" _dope_sheet_widget_impl_idx)
if(_dope_sheet_widget_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/ArtifactDopeSheetWidget.cpp")
endif()

# Recovery workspace is imported from AppMain and must be pinned explicitly so
# its BMI is available during MSVC's dyndep scan.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactRecoveryWorkspaceWidget.ixx" _recovery_workspace_module_idx)
if(_recovery_workspace_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactRecoveryWorkspaceWidget.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/ArtifactRecoveryWorkspaceWidget.cpp" _recovery_workspace_impl_idx)
if(_recovery_workspace_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/ArtifactRecoveryWorkspaceWidget.cpp")
endif()

# Composition settings shell and inspector tab surfaces are imported from
# multiple widget modules, so pin them explicitly instead of relying on the
# recursive glob scan / module detection order.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dialog/ArtifactCompositionDialogShell.ixx" _composition_dialog_shell_module_idx)
if(_composition_dialog_shell_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dialog/ArtifactCompositionDialogShell.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Dialog/ArtifactCompositionDialogShell.cpp" _composition_dialog_shell_impl_idx)
if(_composition_dialog_shell_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Dialog/ArtifactCompositionDialogShell.cpp")
endif()
# PSD layer import dialog. Only reachable from File > Import PSD Layers, so it is
# pinned explicitly rather than left to the glob scan / module detection order.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactImportPsdDialog.ixx" _import_psd_dialog_module_idx)
if(_import_psd_dialog_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactImportPsdDialog.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Dialog/ArtifactImportPsdDialog.cpp" _import_psd_dialog_impl_idx)
if(_import_psd_dialog_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Dialog/ArtifactImportPsdDialog.cpp")
endif()
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Inspector/ArtifactEffectTabSurface.ixx" _effect_tab_surface_module_idx)
if(_effect_tab_surface_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Inspector/ArtifactEffectTabSurface.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Inspector/ArtifactEffectTabSurface.cpp" _effect_tab_surface_impl_idx)
if(_effect_tab_surface_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Inspector/ArtifactEffectTabSurface.cpp")
endif()
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Inspector/ArtifactComponentTabSurface.ixx" _component_tab_surface_module_idx)
if(_component_tab_surface_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Inspector/ArtifactComponentTabSurface.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Inspector/ArtifactComponentTabSurface.cpp" _component_tab_surface_impl_idx)
if(_component_tab_surface_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Inspector/ArtifactComponentTabSurface.cpp")
endif()

# Procedural3DLayer owns the Terrain / Path Tube authoring and renderer bridge.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactProcedural3DLayer.ixx" _procedural_3d_layer_module_idx)
if(_procedural_3d_layer_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactProcedural3DLayer.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactProcedural3DLayer.cpp" _procedural_3d_layer_impl_idx)
if(_procedural_3d_layer_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactProcedural3DLayer.cpp")
endif()

# Layer component contracts are imported by the layer implementation and by
# renderer-side evaluators. Pin the public module explicitly instead of relying
# on recursive glob discovery.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactLayerComponentSystem.ixx" _layer_component_system_module_idx)
if(_layer_component_system_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Layer/ArtifactLayerComponentSystem.ixx")
endif()

# Color science / OCIO modules are imported from the color science panel and
# should be pinned explicitly so module discovery does not depend on scan order.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactOCIOManager.ixx" _ocio_manager_module_idx)
if(_ocio_manager_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactOCIOManager.ixx")
endif()

# Glow Variants Pack modules are explicit so adding the files does not rely on
# recursive glob discovery.
foreach(glow_variant IN ITEMS LiquidGlow ResidualGlow)
    list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/${glow_variant}Effect.ixx" _glow_variant_module_idx)
    if(_glow_variant_module_idx EQUAL -1)
        list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/${glow_variant}Effect.ixx")
    endif()
    list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/${glow_variant}Effect.cpp" _glow_variant_impl_idx)
    if(_glow_variant_impl_idx EQUAL -1)
        list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/${glow_variant}Effect.cpp")
    endif()
endforeach()

# New creative effect modules (Kaleidoscope, Dithering, Kuwahara) — explicitly pinned
foreach(_new_effect IN ITEMS Kaleidoscope Dithering Kuwahara)
    list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/${_new_effect}/${_new_effect}Effect.ixx" _new_effect_module_idx)
    if(_new_effect_module_idx EQUAL -1)
        list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/${_new_effect}/${_new_effect}Effect.ixx")
    endif()
    list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_new_effect}/${_new_effect}Effect.cpp" _new_effect_impl_idx)
    if(_new_effect_impl_idx EQUAL -1)
        list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_new_effect}/${_new_effect}Effect.cpp")
    endif()
endforeach()

# EffectService imports these modules directly.  Keep both the interface and
# implementation units explicit so the C++ module mapper always emits their
# IFC references, including files that glob discovery can miss.
foreach(_service_effect IN ITEMS
    "ColorCorrection/InvertEffect"
    "Rasterizer/VignetteEffect"
    "Rasterizer/StripesEffect"
    "Rasterizer/VoronoiEffect"
    "Rasterizer/BricksEffect"
    "Rasterizer/HexGridEffect")
    list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/${_service_effect}.ixx" _service_effect_module_idx)
    if(_service_effect_module_idx EQUAL -1)
        list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/${_service_effect}.ixx")
    endif()
    list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_service_effect}.cpp" _service_effect_impl_idx)
    if(_service_effect_impl_idx EQUAL -1)
        list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_service_effect}.cpp")
    endif()
endforeach()

# Distort pack additions are pinned explicitly so new modules do not depend on
# recursive glob discovery or content scanning behavior.
foreach(_distort_effect IN ITEMS TimeDisplacement ImageMorph)
    list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/${_distort_effect}Effect.ixx" _distort_effect_module_idx)
    if(_distort_effect_module_idx EQUAL -1)
        list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/${_distort_effect}Effect.ixx")
    endif()
    list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_distort_effect}/${_distort_effect}Effect.cpp" _distort_effect_impl_idx)
    if(_distort_effect_impl_idx EQUAL -1)
        list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/${_distort_effect}/${_distort_effect}Effect.cpp")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# ターゲット定義
# ---------------------------------------------------------------------------
# ViewportColorPipeline is imported by the composition controller; pin both
# units explicitly so the module mapper sees the interface before the
# controller BMI is scanned.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportColorPipeline.ixx" _viewport_color_module_idx)
if(_viewport_color_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportColorPipeline.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportColorPipeline.cpp" _viewport_color_impl_idx)
if(_viewport_color_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportColorPipeline.cpp")
endif()

# ViewportMath is imported by the composition controller; pin both units so
# the module mapper sees the coordinate conversion contract before scanning
# ArtifactCompositionRenderController.cpp.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportMath.ixx" _viewport_math_module_idx)
if(_viewport_math_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportMath.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportMath.cpp" _viewport_math_impl_idx)
if(_viewport_math_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportMath.cpp")
endif()

# ViewportOverlay owns the low-dependency Safe Area / Origin overlay drawing
# extracted from the composition render controller.
list(FIND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportOverlay.ixx" _viewport_overlay_module_idx)
if(_viewport_overlay_module_idx EQUAL -1)
    list(APPEND APP_MODULES "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportOverlay.ixx")
endif()
list(FIND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportOverlay.cpp" _viewport_overlay_impl_idx)
if(_viewport_overlay_impl_idx EQUAL -1)
    list(APPEND APP_IMPL "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportOverlay.cpp")
endif()

set(ARTIFACT_RENDER_SUPPORT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactHDRMonitor.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRamPreviewController.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderController.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderScheduler.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderQueuePresets.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderContext.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderROI.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderFoundation.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactPerformanceMonitor.ixx"
)
set(ARTIFACT_RENDER_SUPPORT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactHDRMonitor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactRamPreviewController.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactRenderController.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactRenderScheduler.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactRenderQueuePresets.cpp"
)

set(ARTIFACT_RENDER_SUPPORT_CONTRACT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderContext.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderROI.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactRenderFoundation.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactPerformanceMonitor.ixx"
)
set(ARTIFACT_RENDER_SUPPORT_CONTRACT_IMPL)
list(REMOVE_ITEM ARTIFACT_RENDER_SUPPORT_MODULES ${ARTIFACT_RENDER_SUPPORT_CONTRACT_MODULES})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_RENDER_SUPPORT_CONTRACT_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_RENDER_SUPPORT_CONTRACT_IMPL})

list(REMOVE_ITEM APP_MODULES ${ARTIFACT_RENDER_SUPPORT_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_RENDER_SUPPORT_IMPL})

add_library(ArtifactRenderSupport STATIC)
set_target_properties(ArtifactRenderSupport PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactRenderSupport
    PRIVATE ${ARTIFACT_RENDER_SUPPORT_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_RENDER_SUPPORT_MODULES}
)

if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactRenderSupport PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactRenderSupport PROPERTY CXX_MODULE_STD OFF)
endif()
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactRenderSupport PRIVATE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /EHsc /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
elseif(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactRenderSupport PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_include_directories(ArtifactRenderSupport PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
)
target_link_libraries(ArtifactRenderSupport PUBLIC ArtifactCore ArtifactCoreAudio ArtifactCoreEvent ArtifactCoreThread)

add_library(ArtifactRenderSupportContracts STATIC)
set_target_properties(ArtifactRenderSupportContracts PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactRenderSupportContracts
    PRIVATE ${ARTIFACT_RENDER_SUPPORT_CONTRACT_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_RENDER_SUPPORT_CONTRACT_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactRenderSupportContracts PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactRenderSupportContracts PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactRenderSupportContracts PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
)
target_link_libraries(ArtifactRenderSupportContracts PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactRenderSupportContracts PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_link_libraries(ArtifactRenderSupport PUBLIC ArtifactRenderSupportContracts)

set(ARTIFACT_ASSET_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Asset/AssetMenuModel.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Asset/ArtifactAssetResult.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Asset/ArtifactAssetReference.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Asset/ArtifactAssetIntegrationSettings.ixx"
)
set(ARTIFACT_ASSET_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Asset/AssetMenuModel.cpp"
)
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_ASSET_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_ASSET_IMPL})

add_library(ArtifactAsset SHARED)
if(ARTIFACT_ENABLE_LAYER_TEST)
    set(_artifact_shared_runtime_dir "${CMAKE_BINARY_DIR}/bin/LayerTests/$<CONFIG>")
else()
    set(_artifact_shared_runtime_dir "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
endif()
set_target_properties(ArtifactAsset PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    RUNTIME_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    LIBRARY_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    ARCHIVE_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactAsset
    PRIVATE ${ARTIFACT_ASSET_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_ASSET_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactAsset PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactAsset PROPERTY CXX_MODULE_STD OFF)
endif()
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactAsset PRIVATE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
elseif(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactAsset PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_include_directories(ArtifactAsset PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
)
target_link_libraries(ArtifactAsset PUBLIC ArtifactCore ArtifactCoreAudio ArtifactCoreMedia ArtifactCoreData ArtifactCoreAsset)

set(ARTIFACT_COLOR_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ColorPaletteManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactOCIOManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorSettings.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorScienceManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorNodeGraph.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorNode.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorManagement.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorGradingEngine.ixx"
)
set(ARTIFACT_COLOR_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ColorPaletteManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactOCIOManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorSettings.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorScienceManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorNodeGraph.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorNode.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorManagement.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorGradingEngine.cpp"
)

set(ARTIFACT_COLOR_PALETTE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ColorPaletteManager.ixx"
)
set(ARTIFACT_COLOR_PALETTE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ColorPaletteManager.cpp"
)
set(ARTIFACT_COLOR_NODE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorNode.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorNodeGraph.ixx"
)
set(ARTIFACT_COLOR_NODE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorNode.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorNodeGraph.cpp"
)
set(ARTIFACT_COLOR_SETTINGS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorSettings.ixx"
)
set(ARTIFACT_COLOR_SETTINGS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorSettings.cpp"
)
set(ARTIFACT_COLOR_SCIENCE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorScienceManager.ixx"
)
set(ARTIFACT_COLOR_SCIENCE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorScienceManager.cpp"
)
set(ARTIFACT_COLOR_MANAGEMENT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorManagement.ixx"
)
set(ARTIFACT_COLOR_MANAGEMENT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorManagement.cpp"
)
set(ARTIFACT_COLOR_GRADING_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactColorGradingEngine.ixx"
)
set(ARTIFACT_COLOR_GRADING_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactColorGradingEngine.cpp"
)
list(REMOVE_ITEM ARTIFACT_COLOR_MODULES ${ARTIFACT_COLOR_PALETTE_MODULES} ${ARTIFACT_COLOR_NODE_MODULES} ${ARTIFACT_COLOR_SETTINGS_MODULES} ${ARTIFACT_COLOR_SCIENCE_MODULES} ${ARTIFACT_COLOR_MANAGEMENT_MODULES} ${ARTIFACT_COLOR_GRADING_MODULES})
list(REMOVE_ITEM ARTIFACT_COLOR_IMPL ${ARTIFACT_COLOR_PALETTE_IMPL} ${ARTIFACT_COLOR_NODE_IMPL} ${ARTIFACT_COLOR_SETTINGS_IMPL} ${ARTIFACT_COLOR_SCIENCE_IMPL} ${ARTIFACT_COLOR_MANAGEMENT_IMPL} ${ARTIFACT_COLOR_GRADING_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_COLOR_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_COLOR_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_COLOR_PALETTE_MODULES} ${ARTIFACT_COLOR_NODE_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_COLOR_PALETTE_IMPL} ${ARTIFACT_COLOR_NODE_IMPL} ${ARTIFACT_COLOR_SETTINGS_IMPL} ${ARTIFACT_COLOR_SCIENCE_IMPL} ${ARTIFACT_COLOR_MANAGEMENT_IMPL} ${ARTIFACT_COLOR_GRADING_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_COLOR_SETTINGS_MODULES} ${ARTIFACT_COLOR_SCIENCE_MODULES} ${ARTIFACT_COLOR_MANAGEMENT_MODULES} ${ARTIFACT_COLOR_GRADING_MODULES})

# Artifact.Event.Types is owned by the aggregate Artifact target.  Keeping
# the color-science implementation in a separate library would create a
# cycle: ColorScience imports Artifact.Event.Types, while Artifact links
# ColorScience.  Move this paired interface/implementation back to Artifact
# so both modules remain single-provider without a cross-target cycle.
list(APPEND APP_MODULES ${ARTIFACT_COLOR_SCIENCE_MODULES})
list(APPEND APP_IMPL ${ARTIFACT_COLOR_SCIENCE_IMPL})
set(ARTIFACT_COLOR_SCIENCE_MODULES)
set(ARTIFACT_COLOR_SCIENCE_IMPL)

# OCIO publishes Artifact-level events, so it must be compiled by the
# aggregate Artifact target alongside Artifact.Event.Types.  Keeping it in
# ArtifactColor would make that module depend back on Artifact and produces
# an IFC/link dependency cycle.
list(REMOVE_ITEM ARTIFACT_COLOR_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactOCIOManager.ixx")
list(REMOVE_ITEM ARTIFACT_COLOR_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactOCIOManager.cpp")
list(APPEND APP_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Color/ArtifactOCIOManager.ixx")
list(APPEND APP_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Color/ArtifactOCIOManager.cpp")

# The concrete color modules are now owned by their focused targets or by the
# aggregate Artifact target when they publish Artifact-level events.  Retain
# this target only as a dependency bundle; an empty shared DLL makes CMake's
# automatic export generation try to export imported OCIO/Qt symbols.
add_library(ArtifactColor INTERFACE)
find_package(Qt6 REQUIRED COMPONENTS Multimedia)
add_subdirectory(DockFoundation)
target_link_libraries(ArtifactColor INTERFACE
    ArtifactCore
    ArtifactCoreAudio
    ArtifactCoreNetwork
    Qt6::Multimedia)

add_library(ArtifactColorPalette STATIC)
set_target_properties(ArtifactColorPalette PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_sources(ArtifactColorPalette PRIVATE ${ARTIFACT_COLOR_PALETTE_IMPL} PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_COLOR_PALETTE_MODULES})
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactColorPalette PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactColorPalette PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactColorPalette PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src")
target_link_libraries(ArtifactColorPalette PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactColorPalette PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

add_library(ArtifactColorNode STATIC)
set_target_properties(ArtifactColorNode PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_sources(ArtifactColorNode PRIVATE ${ARTIFACT_COLOR_NODE_IMPL} PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_COLOR_NODE_MODULES})
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactColorNode PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactColorNode PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactColorNode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src")
target_link_libraries(ArtifactColorNode PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactColorNode PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

add_library(ArtifactColorSettings STATIC)
set_target_properties(ArtifactColorSettings PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_sources(ArtifactColorSettings PRIVATE ${ARTIFACT_COLOR_SETTINGS_IMPL} PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_COLOR_SETTINGS_MODULES})
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactColorSettings PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactColorSettings PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactColorSettings PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src")
target_link_libraries(ArtifactColorSettings PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactColorSettings PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

add_library(ArtifactColorManagement STATIC)
set_target_properties(ArtifactColorManagement PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_sources(ArtifactColorManagement PRIVATE ${ARTIFACT_COLOR_MANAGEMENT_IMPL} PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_COLOR_MANAGEMENT_MODULES})
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactColorManagement PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactColorManagement PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactColorManagement PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src")
target_link_libraries(ArtifactColorManagement PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactColorManagement PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

add_library(ArtifactColorGrading STATIC)
set_target_properties(ArtifactColorGrading PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_sources(ArtifactColorGrading PRIVATE ${ARTIFACT_COLOR_GRADING_IMPL} PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_COLOR_GRADING_MODULES})
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactColorGrading PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactColorGrading PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactColorGrading PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src")
target_link_libraries(ArtifactColorGrading PUBLIC ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactColorGrading PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_link_libraries(ArtifactColor INTERFACE ArtifactColorManagement ArtifactColorGrading)

set(ARTIFACT_GPU_FOUNDATION_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/RenderConfig.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/DiligentDeviceManager.ixx"
)
set(ARTIFACT_GPU_FOUNDATION_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/DiligentDeviceManager.cpp"
)

# Public module sources owned by DockFoundation; the independent CMake
# subproject builds and exports them for Artifact, ArtifactPr, and other apps.
set(ARTIFACT_DOCK_FOUNDATION_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dock/DockManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dock/NativeDockSurface.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dock/ArtifactDockManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Dock/ArtifactNativeDockSurface.ixx"
)

set(ARTIFACT_RENDER_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactFrameCache.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphSubmitter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphPipelineAdapter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ShaderManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/RenderCommandBuffer.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/IRenderSubmitter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/PrimitiveRenderer2D.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/PrimitiveRenderer3D.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/DiligentImmediateSubmitter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/DiligentBindlessSubmitter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactFinalPostProcess.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactOffscreenRenderer2D.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactIRenderer.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactMotionBlurPass.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactDepthOfFieldPass.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/GPUTextureCacheManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/LOD/ArtifactLODManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ThickLineShaders.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ViewerHelperShaders.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportOverlay.ixx"
)
set(ARTIFACT_RENDER_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactFrameCache.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphPipelineAdapter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ShaderManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/RenderCommandBuffer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/PrimitiveRenderer2D.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/PrimitiveRenderer3D.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/DiligentImmediateSubmitter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/DiligentBindlessSubmitter.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactFinalPostProcess.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactOffscreenRenderer2D.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactIRenderer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactMotionBlurPass.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactDepthOfFieldPass.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/GPUTextureCacheManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/DiligentUploadCoordinator.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/LOD/ArtifactLODManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportOverlay.cpp"
)

# Keep the first render split deliberately small.  Device and shader modules
# are the highest fan-out units and are therefore isolated before moving the
# renderer and widget orchestration layers.
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_GPU_FOUNDATION_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_GPU_FOUNDATION_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_DOCK_FOUNDATION_MODULES})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_RENDER_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_RENDER_IMPL})
list(REMOVE_ITEM APP_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/Render/ViewportOverlay.ixx")
list(REMOVE_ITEM APP_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/Render/ViewportOverlay.cpp")

include(cmake/ArtifactHeightFogShader.cmake)
add_library(ArtifactRender STATIC)
target_link_libraries(ArtifactRender PRIVATE ArtifactHeightFogShader)
set_target_properties(ArtifactRender PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactRender
    PRIVATE ${ARTIFACT_RENDER_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_RENDER_MODULES}
)

if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactRender PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactRender PROPERTY CXX_MODULE_STD OFF)
endif()
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactRender PRIVATE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /EHsc
    /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module>
        "/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h")
    target_compile_definitions(ArtifactRender PRIVATE
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        GLOG_USE_GLOG_EXPORT
        _WIN32_WINNT=0x0A00
    )
elseif(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactRender PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_definitions(ArtifactRender PRIVATE
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        GLOG_USE_GLOG_EXPORT
        _WIN32_WINNT=0x0A00
    )
endif()
target_include_directories(ArtifactRender PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactRender PUBLIC ArtifactCore ArtifactCoreConfiguration ArtifactCoreAudio ArtifactCoreVideo ArtifactCoreMedia ArtifactCoreComposition ArtifactCoreNetwork ArtifactCoreThread ArtifactCoreText ArtifactCoreMaterial ArtifactCoreLight ArtifactCoreGrid ArtifactRenderSupportContracts)
if(TARGET Diligent-GraphicsTools)
    target_link_libraries(ArtifactRender PRIVATE Diligent-GraphicsTools)
endif()

# Headless GPU smoke target for the TextAnimatorLab experiment.  It keeps the
# Core layout/animator input but exercises the production Artifact renderer and
# readback path, without adding UI or application startup dependencies.
add_executable(ArtifactRenderTextSmoke EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/../experiments/TextAnimatorLab/artifact_gpu_text_smoke.cpp"
)
target_link_libraries(ArtifactRenderTextSmoke PRIVATE ArtifactRenderTextRuntime Qt6::Core Qt6::Gui)
target_include_directories(ArtifactRenderTextSmoke PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactRenderTextSmoke PRIVATE $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> /permissive- /WX- /wd5050 /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

set(ARTIFACT_EFFECT_CONTRACT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ArtifactAbstractEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ArtifactEffectImplBase.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/EffectContext.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ArtifactAbstractField.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ArtifactEffectFrameSampler.ixx"
)
set(ARTIFACT_EFFECT_CONTRACT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ArtifactAbstractEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ArtifactEffectImplBase.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ArtifactAbstractField.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ArtifactEffectFrameSampler.cpp"
)

list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECT_CONTRACT_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECT_CONTRACT_IMPL})

add_library(ArtifactEffectContract SHARED)
set_target_properties(ArtifactEffectContract PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    RUNTIME_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    LIBRARY_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    ARCHIVE_OUTPUT_DIRECTORY "${_artifact_shared_runtime_dir}"
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectContract
    PRIVATE ${ARTIFACT_EFFECT_CONTRACT_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECT_CONTRACT_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectContract PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectContract PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectContract PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_compile_definitions(ArtifactEffectContract PRIVATE LIBRARY_DLL_MODE=1)
target_link_libraries(ArtifactEffectContract PUBLIC
    ArtifactCoreAudio
    ArtifactRenderSupportContracts)

set(ARTIFACT_EFFECTS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AutoMosaicEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DataMoshEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/RadialBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/InvertEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/BrightnessEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/GrayscaleEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/FillEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ExposureEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/LevelsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/HueAndSaturation.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/SelectiveColorEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColorBalanceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColoramaEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/PhotoFilterEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/TritoneEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/CurvesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/GradientRampEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/WhiteBalanceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kaleidoscope/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Dithering/DitheringEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kuwahara/KuwaharaEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ChannelMixerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColorWheelsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VignetteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StripesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HexGridEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticAberrationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalSmearEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/EdgeBloomEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ChromaticGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ReactiveGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DropShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/DirectionalGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/SatinEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Bevel/BevelEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/LumaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/ChromaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/DifferenceKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/IBKKeyerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LinearWipe/LinearWipeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Liquify/LiquifyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Mosaic/MosaicEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Spherize/SpherizeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Sharpen/SharpenEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/FindEdges/FindEdgesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/OpticalFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StrokeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorFlowGlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/DisplacementMapEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/TimeDisplacementEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/RippleEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/MagnifyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/PinchBulgeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/PolarCoordinatesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/TurbulentDisplace/TurbulentDisplaceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/BurnAway/BurnAwayEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/SimpleRainEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/RadioWavesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LensDistortion/LensDistortionEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/OpticsCompensation/OpticsCompensationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/BricksEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/EdgeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/EchoEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HalftoneEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PosterizeTimeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/RadialShadow/RadialShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/InnerShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LiquidGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ResidualGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LiftGammaGainEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AddNoise/AddNoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/AnisotropicFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ApertureShapeBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ReactionDiffusionBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/PhysicalHalationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LuminescenceCausticsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Noise/NoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticReliefEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeBlinkEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeflickerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DifferenceMatteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FeedbackEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FilmDamageEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VHSTapeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameBlendEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameAverageEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameAccumulationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FreezeFrameEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalDenoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalMedianEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TimeBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TimeWarpEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TrailFadeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/SlitScanEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ScreenShakeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StrobeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/SurfaceFX/SurfaceFXEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Wave/WaveEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GhostEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/LightTrailsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/MotionTrailEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PixelSortEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VoronoiEffect.ixx"
)
set(ARTIFACT_EFFECTS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AutoMosaicEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DataMoshEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/RadialBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/InvertEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/BrightnessEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/GrayscaleEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/FillEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ExposureEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/LevelsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/HueAndSaturation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/SelectiveColorEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColorBalanceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColoramaEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/PhotoFilterEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/TritoneEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/CurvesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/GradientRampEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/WhiteBalanceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kaleidoscope/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Dithering/DitheringEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kuwahara/KuwaharaEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ChannelMixerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColorWheelsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VignetteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/StripesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HexGridEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticAberrationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalSmearEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/EdgeBloomEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ChromaticGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ReactiveGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DropShadow/DropShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DirectionalGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Satin/SatinEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Bevel/BevelEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/LumaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/ChromaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/DifferenceKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/IBKKeyerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LinearWipe/LinearWipeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Liquify/LiquifyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Mosaic/MosaicEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Spherize/SpherizeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Sharpen/SharpenEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/FindEdges/FindEdgesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/OpticalFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Stroke/StrokeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorFlowGlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DisplacementMap/DisplacementMapEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/TimeDisplacement/TimeDisplacementEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/RippleEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/MagnifyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/PinchBulgeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/PolarCoordinatesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/TurbulentDisplace/TurbulentDisplaceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/BurnAway/BurnAwayEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/SimpleRainEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/RadioWavesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LensDistortion/LensDistortionEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/OpticsCompensation/OpticsCompensationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/BricksEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/EdgeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/EchoEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HalftoneEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PosterizeTimeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/RadialShadow/RadialShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/InnerShadow/InnerShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LiquidGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ResidualGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LiftGammaGainEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AddNoise/AddNoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/AnisotropicFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ApertureShapeBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ReactionDiffusionBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/PhysicalHalationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LuminescenceCausticsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/NoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticReliefEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeBlinkEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeflickerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DifferenceMatteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FeedbackEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FilmDamageEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VHSTapeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameBlendEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameAverageEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameAccumulationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FreezeFrameEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalDenoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalMedianEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TimeBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TimeWarpEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TrailFadeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/SlitScanEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ScreenShakeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/StrobeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/SurfaceFX/SurfaceFXEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Wave/WaveEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GhostEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/LightTrailsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/MotionTrailEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PixelSortEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VoronoiEffect.cpp"
)
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_IMPL})

# Keep the implemented color-correction effects in a separate pack so changes
# to the much larger rasterizer pack do not rebuild these modules.  The three
# ColorCorrection interfaces without a cppm implementation remain outside
# this target and are intentionally not added here.
set(ARTIFACT_EFFECTS_COLOR_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/BlackAndWhiteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/BrightnessEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ChannelMixerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColoramaEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColorBalanceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColorWheelsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ColorTintEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/CurvesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ExposureEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/FillEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/GradientRampEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/GrayscaleEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/HueAndSaturation.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/InvertEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/LevelsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/PhotoFilterEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/PosterizeEffect.ixx"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/SurfaceMemory/SurfaceMemoryEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/SelectiveColorEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ShadowHighlightEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/ThresholdEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/TritoneEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/ColorCorrection/VibranceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/WhiteBalanceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LiftGammaGainEffect.ixx"
)
set(ARTIFACT_EFFECTS_COLOR_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/BlackAndWhiteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/BrightnessEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ChannelMixerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColoramaEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColorBalanceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColorWheelsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ColorTintEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/CurvesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ExposureEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/FillEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/GradientRampEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/GrayscaleEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/HueAndSaturation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/InvertEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/LevelsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/PhotoFilterEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/PosterizeEffect.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/SurfaceMemory/SurfaceMemoryEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/SelectiveColorEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ShadowHighlightEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/ThresholdEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/TritoneEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/ColorCorrection/VibranceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/WhiteBalanceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LiftGammaGainEffect.cpp"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES ${ARTIFACT_EFFECTS_COLOR_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL ${ARTIFACT_EFFECTS_COLOR_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_COLOR_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_COLOR_IMPL})

add_library(ArtifactEffectsColor STATIC)
set_target_properties(ArtifactEffectsColor PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsColor
    PRIVATE ${ARTIFACT_EFFECTS_COLOR_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_COLOR_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsColor PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsColor PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsColor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsColor PUBLIC ArtifactCore ArtifactCoreAudio ArtifactCoreColorCollection ArtifactRender ArtifactEffectContract)

# Temporal effects keep frame/history state and are isolated from the broad
# rasterizer pack.  Effects that merely happen to be rendered in the
# Rasterizer directory remain in ArtifactEffects until their state contract
# is reviewed separately.
set(ARTIFACT_EFFECTS_TEMPORAL_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/EchoEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FeedbackEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameBlendEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameAverageEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FrameAccumulationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FreezeFrameEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalDenoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalMedianEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TemporalSmearEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TimeBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TimeWarpEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/TrailFadeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/SlitScanEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StrobeEffect.ixx"
)
set(ARTIFACT_EFFECTS_TEMPORAL_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/EchoEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FeedbackEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameBlendEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameAverageEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FrameAccumulationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FreezeFrameEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalDenoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalMedianEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TemporalSmearEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TimeBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TimeWarpEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/TrailFadeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/SlitScanEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/StrobeEffect.cpp"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES ${ARTIFACT_EFFECTS_TEMPORAL_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL ${ARTIFACT_EFFECTS_TEMPORAL_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_TEMPORAL_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_TEMPORAL_IMPL})

add_library(ArtifactEffectsTemporal STATIC)
set_target_properties(ArtifactEffectsTemporal PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsTemporal
    PRIVATE ${ARTIFACT_EFFECTS_TEMPORAL_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_TEMPORAL_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsTemporal PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsTemporal PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsTemporal PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsTemporal PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)

# Keying effects form a cohesive matte-generation pack.  Keep them separate
# from the broader spatial operators so keying changes do not rebuild that
# larger target.
set(ARTIFACT_EFFECTS_KEYING_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/LumaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/ChromaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/DifferenceKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/IBKKeyerEffect.ixx"
)
set(ARTIFACT_EFFECTS_KEYING_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/LumaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/ChromaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/DifferenceKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/IBKKeyerEffect.cpp"
)
add_library(ArtifactEffectsKeying STATIC)
set_target_properties(ArtifactEffectsKeying PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsKeying
    PRIVATE ${ARTIFACT_EFFECTS_KEYING_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_KEYING_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsKeying PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsKeying PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsKeying PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsKeying PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsKeying PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_compile_definitions(ArtifactEffectsKeying PRIVATE PLATFORM_WIN32)

# Blur effects are another cohesive spatial operator family.  Isolate the
# three implemented Blur modules from the larger Spatial pack.
set(ARTIFACT_EFFECTS_BLUR_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/AnisotropicFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ApertureShapeBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ReactionDiffusionBlurEffect.ixx"
)
set(ARTIFACT_EFFECTS_BLUR_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/AnisotropicFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ApertureShapeBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ReactionDiffusionBlurEffect.cpp"
)

add_library(ArtifactEffectsBlur STATIC)
set_target_properties(ArtifactEffectsBlur PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsBlur
    PRIVATE ${ARTIFACT_EFFECTS_BLUR_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_BLUR_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsBlur PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsBlur PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsBlur PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsBlur PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsBlur PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Procedural generators are kept in a small dedicated pack so generator
# changes do not widen the remaining spatial-effects target.
set(ARTIFACT_EFFECTS_GENERATE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/SimpleRainEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/RadioWavesEffect.ixx"
)
set(ARTIFACT_EFFECTS_GENERATE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/SimpleRainEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/RadioWavesEffect.cpp"
)

add_library(ArtifactEffectsGenerate STATIC)
set_target_properties(ArtifactEffectsGenerate PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsGenerate
    PRIVATE ${ARTIFACT_EFFECTS_GENERATE_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_GENERATE_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsGenerate PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsGenerate PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsGenerate PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsGenerate PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsGenerate PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Stateless distortion operators share the same image/property/parallel
# boundary and are isolated from the remaining spatial-effects pack.
set(ARTIFACT_EFFECTS_DISTORT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/DisplacementMapEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/TurbulentDisplace/TurbulentDisplaceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/TimeDisplacementEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/RippleEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/MagnifyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/PinchBulgeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/PolarCoordinatesEffect.ixx"
)
set(ARTIFACT_EFFECTS_DISTORT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DisplacementMap/DisplacementMapEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/TurbulentDisplace/TurbulentDisplaceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/TimeDisplacement/TimeDisplacementEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/RippleEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/MagnifyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/PinchBulgeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Distort/PolarCoordinatesEffect.cpp"
)

add_library(ArtifactEffectsDistort STATIC)
set_target_properties(ArtifactEffectsDistort PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsDistort
    PRIVATE ${ARTIFACT_EFFECTS_DISTORT_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_DISTORT_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsDistort PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsDistort PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsDistort PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsDistort PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsDistort PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Stylize operators share the same image/property/GPU-compute boundary and
# are isolated from the remaining spatial-effects pack.
set(ARTIFACT_EFFECTS_STYLIZE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kaleidoscope/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Dithering/DitheringEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kuwahara/KuwaharaEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Bevel/BevelEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/BurnAway/BurnAwayEffect.ixx"
)
set(ARTIFACT_EFFECTS_STYLIZE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kaleidoscope/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Dithering/DitheringEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kuwahara/KuwaharaEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Bevel/BevelEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/BurnAway/BurnAwayEffect.cpp"
)

add_library(ArtifactEffectsStylize STATIC)
set_target_properties(ArtifactEffectsStylize PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsStylize
    PRIVATE ${ARTIFACT_EFFECTS_STYLIZE_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_STYLIZE_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsStylize PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsStylize PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsStylize PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsStylize PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsStylize PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Glow and directional-light operators share the same image/property and
# optional GPU-compute boundary, so keep the complete glow family together.
set(ARTIFACT_EFFECTS_GLOW_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/DirectionalGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/EdgeBloomEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ChromaticGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ReactiveGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LiquidGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ResidualGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/PhysicalHalationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LuminescenceCausticsEffect.ixx"
)
set(ARTIFACT_EFFECTS_GLOW_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DirectionalGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/EdgeBloomEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ChromaticGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ReactiveGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LiquidGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ResidualGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/PhysicalHalationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LuminescenceCausticsEffect.cpp"
)

add_library(ArtifactEffectsGlow STATIC)
set_target_properties(ArtifactEffectsGlow PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsGlow
    PRIVATE ${ARTIFACT_EFFECTS_GLOW_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_GLOW_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsGlow PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsGlow PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsGlow PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsGlow PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsGlow PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Lens distortion and optics compensation share the distortion-processing
# boundary even though their current source entries live in different packs.
set(ARTIFACT_EFFECTS_OPTICS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LensDistortion/LensDistortionEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/OpticsCompensation/OpticsCompensationEffect.ixx"
)
set(ARTIFACT_EFFECTS_OPTICS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LensDistortion/LensDistortionEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/OpticsCompensation/OpticsCompensationEffect.cpp"
)

add_library(ArtifactEffectsOptics STATIC)
set_target_properties(ArtifactEffectsOptics PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsOptics
    PRIVATE ${ARTIFACT_EFFECTS_OPTICS_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_OPTICS_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsOptics PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsOptics PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsOptics PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsOptics PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsOptics PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Wave distortion is kept as a focused pack because it has a distinct
# procedural operator contract and GPU-compute implementation.
set(ARTIFACT_EFFECTS_WAVE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Wave/WaveEffect.ixx"
)
set(ARTIFACT_EFFECTS_WAVE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Wave/WaveEffect.cpp"
)

add_library(ArtifactEffectsWave STATIC)
set_target_properties(ArtifactEffectsWave PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsWave
    PRIVATE ${ARTIFACT_EFFECTS_WAVE_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_WAVE_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsWave PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsWave PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsWave PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsWave PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsWave PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Remaining image filters share the common GPU operator boundary and are kept
# together so the residual Spatial target stays focused.
set(ARTIFACT_EFFECTS_FILTERS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LinearWipe/LinearWipeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Liquify/LiquifyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Mosaic/MosaicEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Spherize/SpherizeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Sharpen/SharpenEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/FindEdges/FindEdgesEffect.ixx"
)
set(ARTIFACT_EFFECTS_FILTERS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LinearWipe/LinearWipeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Liquify/LiquifyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Mosaic/MosaicEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Spherize/SpherizeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Sharpen/SharpenEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/FindEdges/FindEdgesEffect.cpp"
)

add_library(ArtifactEffectsFilters STATIC)
set_target_properties(ArtifactEffectsFilters PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsFilters
    PRIVATE ${ARTIFACT_EFFECTS_FILTERS_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_FILTERS_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsFilters PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsFilters PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsFilters PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsFilters PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsFilters PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# AddNoise is kept as a focused GPU/image operator pack.
set(ARTIFACT_EFFECTS_NOISE_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AddNoise/AddNoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Noise/NoiseEffect.ixx"
)
set(ARTIFACT_EFFECTS_NOISE_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AddNoise/AddNoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/NoiseEffect.cpp"
)

add_library(ArtifactEffectsNoise STATIC)
set_target_properties(ArtifactEffectsNoise PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsNoise
    PRIVATE ${ARTIFACT_EFFECTS_NOISE_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_NOISE_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsNoise PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsNoise PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsNoise PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsNoise PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsNoise PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# SurfaceFX has a distinct graphics-surface contract and remains separate from
# the generic image-effect packs.
set(ARTIFACT_EFFECTS_SURFACEFX_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/SurfaceFX/SurfaceFXEffect.ixx"
)
set(ARTIFACT_EFFECTS_SURFACEFX_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/SurfaceFX/SurfaceFXEffect.cpp"
)

add_library(ArtifactEffectsSurfaceFX STATIC)
set_target_properties(ArtifactEffectsSurfaceFX PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsSurfaceFX
    PRIVATE ${ARTIFACT_EFFECTS_SURFACEFX_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_SURFACEFX_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsSurfaceFX PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsSurfaceFX PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsSurfaceFX PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsSurfaceFX PUBLIC
    ArtifactCore
    ArtifactCoreAsset
    ArtifactCoreAudio
    ArtifactRender
    ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsSurfaceFX PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# AutoMosaic has a distinct face-detection/CV boundary, so keep it outside the
# generic spatial residual pack.
set(ARTIFACT_EFFECTS_AUTO_MOSAIC_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AutoMosaicEffect.ixx"
)
set(ARTIFACT_EFFECTS_AUTO_MOSAIC_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AutoMosaicEffect.cpp"
)

add_library(ArtifactEffectsAutoMosaic STATIC)
set_target_properties(ArtifactEffectsAutoMosaic PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsAutoMosaic
    PRIVATE ${ARTIFACT_EFFECTS_AUTO_MOSAIC_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_AUTO_MOSAIC_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsAutoMosaic PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsAutoMosaic PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsAutoMosaic PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsAutoMosaic PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsAutoMosaic PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Motion/flow rasterizers share Effect.Context and image-history semantics;
# isolate them from the larger stateless rasterizer pack.
set(ARTIFACT_EFFECTS_MOTION_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/OpticalFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorFlowGlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/LightTrailsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/MotionTrailEffect.ixx"
)
set(ARTIFACT_EFFECTS_MOTION_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/OpticalFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorFlowGlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/LightTrailsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/MotionTrailEffect.cpp"
)

add_library(ArtifactEffectsMotion STATIC)
set_target_properties(ArtifactEffectsMotion PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsMotion
    PRIVATE ${ARTIFACT_EFFECTS_MOTION_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_MOTION_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsMotion PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsMotion PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsMotion PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsMotion PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsMotion PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Digital artifact operators share the frame-context/image boundary and are
# isolated from the broader rasterizer pack.
set(ARTIFACT_EFFECTS_DIGITAL_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DataMoshEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FilmDamageEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VHSTapeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeBlinkEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeflickerEffect.ixx"
)
set(ARTIFACT_EFFECTS_DIGITAL_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DataMoshEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FilmDamageEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VHSTapeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeBlinkEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeflickerEffect.cpp"
)

add_library(ArtifactEffectsDigital STATIC)
set_target_properties(ArtifactEffectsDigital PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsDigital
    PRIVATE ${ARTIFACT_EFFECTS_DIGITAL_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_DIGITAL_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsDigital PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsDigital PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsDigital PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsDigital PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsDigital PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Pattern generators form a cohesive image/Property pack independent of the
# remaining rasterizer operators.
set(ARTIFACT_EFFECTS_PATTERNS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/BricksEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HexGridEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HalftoneEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StripesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VoronoiEffect.ixx"
)
set(ARTIFACT_EFFECTS_PATTERNS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/BricksEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HexGridEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HalftoneEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/StripesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VoronoiEffect.cpp"
)

add_library(ArtifactEffectsPatterns STATIC)
set_target_properties(ArtifactEffectsPatterns PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsPatterns
    PRIVATE ${ARTIFACT_EFFECTS_PATTERNS_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_PATTERNS_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsPatterns PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsPatterns PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsPatterns PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsPatterns PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsPatterns PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Chromatic operators share the image/color-aberration boundary and are kept
# separate from the remaining rasterizer effects.
set(ARTIFACT_EFFECTS_CHROMATIC_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticAberrationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticReliefEffect.ixx"
)
set(ARTIFACT_EFFECTS_CHROMATIC_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticAberrationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticReliefEffect.cpp"
)

add_library(ArtifactEffectsChromatic STATIC)
set_target_properties(ArtifactEffectsChromatic PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsChromatic
    PRIVATE ${ARTIFACT_EFFECTS_CHROMATIC_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_CHROMATIC_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsChromatic PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsChromatic PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsChromatic PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsChromatic PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsChromatic PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Shadow operators share the same image/Property boundary and are kept in a
# focused pack.
set(ARTIFACT_EFFECTS_SHADOWS_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DropShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/InnerShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/RadialShadow/RadialShadowEffect.ixx"
)
set(ARTIFACT_EFFECTS_SHADOWS_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DropShadow/DropShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/InnerShadow/InnerShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/RadialShadow/RadialShadowEffect.cpp"
)

add_library(ArtifactEffectsShadows STATIC)
set_target_properties(ArtifactEffectsShadows PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsShadows
    PRIVATE ${ARTIFACT_EFFECTS_SHADOWS_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_SHADOWS_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsShadows PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsShadows PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsShadows PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsShadows PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsShadows PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Context-aware raster operators share the frame-context/image boundary and
# are isolated from the stateless rasterizer remainder.
set(ARTIFACT_EFFECTS_CONTEXTUAL_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DifferenceMatteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/EdgeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GhostEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PixelSortEffect.ixx"
)
set(ARTIFACT_EFFECTS_CONTEXTUAL_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DifferenceMatteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/EdgeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GhostEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PixelSortEffect.cpp"
)

add_library(ArtifactEffectsContextual STATIC)
set_target_properties(ArtifactEffectsContextual PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsContextual
    PRIVATE ${ARTIFACT_EFFECTS_CONTEXTUAL_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_CONTEXTUAL_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsContextual PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsContextual PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsContextual PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsContextual PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsContextual PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Time-aware raster operators share Effect.Context and frame sampling
# semantics, so isolate them from the stateless rasterizer remainder.
set(ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PosterizeTimeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ScreenShakeEffect.ixx"
)
set(ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PosterizeTimeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ScreenShakeEffect.cpp"
)

add_library(ArtifactEffectsTemporalContext STATIC)
set_target_properties(ArtifactEffectsTemporalContext PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsTemporalContext
    PRIVATE ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsTemporalContext PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsTemporalContext PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsTemporalContext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsTemporalContext PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsTemporalContext PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Final image-finishing operators share the common image/Property/GPU boundary
# and are isolated from the rasterizer residual target.
set(ARTIFACT_EFFECTS_FINISHING_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/RadialBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/SatinEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StrokeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VignetteEffect.ixx"
)
set(ARTIFACT_EFFECTS_FINISHING_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/RadialBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Satin/SatinEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Stroke/StrokeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VignetteEffect.cpp"
)

add_library(ArtifactEffectsFinishing STATIC)
set_target_properties(ArtifactEffectsFinishing PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactEffectsFinishing
    PRIVATE ${ARTIFACT_EFFECTS_FINISHING_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_EFFECTS_FINISHING_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactEffectsFinishing PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactEffectsFinishing PROPERTY CXX_MODULE_STD OFF)
endif()
target_include_directories(ArtifactEffectsFinishing PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactEffectsFinishing PUBLIC ArtifactCore ArtifactCoreAudio ArtifactRender ArtifactEffectContract)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectsFinishing PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

# Spatial effects are independent per-frame operators.  Keep this pack separate
# from color and history-dependent effects so new spatial effects do not widen
# the largest remaining effect target.
set(ARTIFACT_EFFECTS_SPATIAL_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/DirectionalGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/EdgeBloomEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ChromaticGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ReactiveGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LiquidGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/ResidualGlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/PhysicalHalationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Glow/LuminescenceCausticsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/LumaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/ChromaKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/DifferenceKeyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Keying/IBKKeyerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/AnisotropicFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ApertureShapeBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Blur/ReactionDiffusionBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kaleidoscope/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Dithering/DitheringEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Kuwahara/KuwaharaEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Bevel/BevelEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LinearWipe/LinearWipeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Liquify/LiquifyEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Mosaic/MosaicEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Spherize/SpherizeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Sharpen/SharpenEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/FindEdges/FindEdgesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Distort/DisplacementMapEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/TurbulentDisplace/TurbulentDisplaceEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/SimpleRainEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Generate/RadioWavesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/LensDistortion/LensDistortionEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Wave/WaveEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AddNoise/AddNoiseEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/AutoMosaicEffect.ixx"
)
set(ARTIFACT_EFFECTS_SPATIAL_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DirectionalGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/EdgeBloomEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ChromaticGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ReactiveGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LiquidGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/ResidualGlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/PhysicalHalationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Glow/LuminescenceCausticsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/LumaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/ChromaKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/DifferenceKeyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Keying/IBKKeyerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/AnisotropicFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ApertureShapeBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Blur/ReactionDiffusionBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kaleidoscope/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Dithering/DitheringEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Kuwahara/KuwaharaEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Bevel/BevelEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LinearWipe/LinearWipeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Liquify/LiquifyEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Mosaic/MosaicEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Spherize/SpherizeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Sharpen/SharpenEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/FindEdges/FindEdgesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DisplacementMap/DisplacementMapEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/TurbulentDisplace/TurbulentDisplaceEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/SimpleRainEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Generate/RadioWavesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/LensDistortion/LensDistortionEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Wave/WaveEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AddNoise/AddNoiseEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/AutoMosaicEffect.cpp"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_KEYING_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_KEYING_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_BLUR_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_BLUR_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_GENERATE_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_GENERATE_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_DISTORT_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_DISTORT_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_STYLIZE_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_STYLIZE_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_GLOW_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_GLOW_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_OPTICS_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_OPTICS_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES ${ARTIFACT_EFFECTS_OPTICS_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL ${ARTIFACT_EFFECTS_OPTICS_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_OPTICS_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_OPTICS_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_WAVE_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_WAVE_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_FILTERS_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_FILTERS_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_NOISE_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_NOISE_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_MODULES ${ARTIFACT_EFFECTS_AUTO_MOSAIC_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_SPATIAL_IMPL ${ARTIFACT_EFFECTS_AUTO_MOSAIC_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES ${ARTIFACT_EFFECTS_SPATIAL_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL ${ARTIFACT_EFFECTS_SPATIAL_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_SPATIAL_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_SPATIAL_IMPL})

add_library(ArtifactEffectsSpatial INTERFACE)
set_target_properties(ArtifactEffectsSpatial PROPERTIES FOLDER "Artifact/Libraries")
target_link_libraries(ArtifactEffectsSpatial INTERFACE
    ArtifactEffectsKeying
    ArtifactEffectsBlur
    ArtifactEffectsGenerate
    ArtifactEffectsDistort
    ArtifactEffectsStylize
    ArtifactEffectsGlow
    ArtifactEffectsOptics
    ArtifactEffectsWave
    ArtifactEffectsFilters
    ArtifactEffectsNoise
    ArtifactEffectsAutoMosaic
)

# The remaining Rasterizer operators are independent per-frame effects.  Keep
# history-dependent operators in ArtifactEffectsTemporal and isolate this
# stateless raster pack from the small residual effect target below.
set(ARTIFACT_EFFECTS_RASTERIZER_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/BricksEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticAberrationEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ChromaticReliefEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DataMoshEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeBlinkEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DeflickerEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DifferenceMatteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/DropShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/EdgeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/FilmDamageEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VHSTapeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GhostEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HalftoneEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/HexGridEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/InnerShadowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/LightTrailsEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/MotionTrailEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/OpticalFlowBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PixelSortEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/PosterizeTimeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/RadialBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/SatinEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/ScreenShakeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StripesEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/StrokeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorBlurEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VectorFlowGlitchEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VignetteEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/VoronoiEffect.ixx"
)
set(ARTIFACT_EFFECTS_RASTERIZER_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/BricksEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticAberrationEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ChromaticReliefEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DataMoshEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeBlinkEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DeflickerEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/DifferenceMatteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/DropShadow/DropShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/EdgeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/FilmDamageEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VHSTapeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GhostEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HalftoneEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/HexGridEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/InnerShadow/InnerShadowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/LightTrailsEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/MotionTrailEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/OpticalFlowBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PixelSortEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/PosterizeTimeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/RadialBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Satin/SatinEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/ScreenShakeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/StripesEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Stroke/StrokeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorBlurEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VectorFlowGlitchEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VignetteEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/VoronoiEffect.cpp"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_MOTION_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_MOTION_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_DIGITAL_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_DIGITAL_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_PATTERNS_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_PATTERNS_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_CHROMATIC_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_CHROMATIC_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_SHADOWS_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_SHADOWS_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_CONTEXTUAL_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_CONTEXTUAL_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_IMPL})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES ${ARTIFACT_EFFECTS_FINISHING_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL ${ARTIFACT_EFFECTS_FINISHING_IMPL})
# These legacy Rasterizer-path units export the same module names as the
# canonical Glow/Kaleidoscope/RadialBlur units already owned by their focused
# packs.
# Keep the files for history, but do not compile a second definition.
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/RadialBlurEffect.ixx"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_RASTERIZER_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/RadialBlurEffect.cpp"
)
# Remove every focused pack explicitly from the residual lists.  The source
# family variables above are narrowed before the generic Spatial/Rasterizer
# cleanup, so relying on those mutated variables here would leave split sources
# in ArtifactEffectsResidual as well.
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES
    ${ARTIFACT_EFFECTS_KEYING_MODULES}
    ${ARTIFACT_EFFECTS_BLUR_MODULES}
    ${ARTIFACT_EFFECTS_GENERATE_MODULES}
    ${ARTIFACT_EFFECTS_DISTORT_MODULES}
    ${ARTIFACT_EFFECTS_STYLIZE_MODULES}
    ${ARTIFACT_EFFECTS_GLOW_MODULES}
    ${ARTIFACT_EFFECTS_OPTICS_MODULES}
    ${ARTIFACT_EFFECTS_WAVE_MODULES}
    ${ARTIFACT_EFFECTS_FILTERS_MODULES}
    ${ARTIFACT_EFFECTS_NOISE_MODULES}
    ${ARTIFACT_EFFECTS_AUTO_MOSAIC_MODULES}
    ${ARTIFACT_EFFECTS_MOTION_MODULES}
    ${ARTIFACT_EFFECTS_DIGITAL_MODULES}
    ${ARTIFACT_EFFECTS_PATTERNS_MODULES}
    ${ARTIFACT_EFFECTS_CHROMATIC_MODULES}
    ${ARTIFACT_EFFECTS_SHADOWS_MODULES}
    ${ARTIFACT_EFFECTS_CONTEXTUAL_MODULES}
    ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_MODULES}
    ${ARTIFACT_EFFECTS_FINISHING_MODULES}
    ${ARTIFACT_EFFECTS_SURFACEFX_MODULES}
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/GlowEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/KaleidoscopeEffect.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Effects/Rasterizer/RadialBlurEffect.ixx"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL
    ${ARTIFACT_EFFECTS_KEYING_IMPL}
    ${ARTIFACT_EFFECTS_BLUR_IMPL}
    ${ARTIFACT_EFFECTS_GENERATE_IMPL}
    ${ARTIFACT_EFFECTS_DISTORT_IMPL}
    ${ARTIFACT_EFFECTS_STYLIZE_IMPL}
    ${ARTIFACT_EFFECTS_GLOW_IMPL}
    ${ARTIFACT_EFFECTS_OPTICS_IMPL}
    ${ARTIFACT_EFFECTS_WAVE_IMPL}
    ${ARTIFACT_EFFECTS_FILTERS_IMPL}
    ${ARTIFACT_EFFECTS_NOISE_IMPL}
    ${ARTIFACT_EFFECTS_AUTO_MOSAIC_IMPL}
    ${ARTIFACT_EFFECTS_MOTION_IMPL}
    ${ARTIFACT_EFFECTS_DIGITAL_IMPL}
    ${ARTIFACT_EFFECTS_PATTERNS_IMPL}
    ${ARTIFACT_EFFECTS_CHROMATIC_IMPL}
    ${ARTIFACT_EFFECTS_SHADOWS_IMPL}
    ${ARTIFACT_EFFECTS_CONTEXTUAL_IMPL}
    ${ARTIFACT_EFFECTS_TEMPORAL_CONTEXT_IMPL}
    ${ARTIFACT_EFFECTS_FINISHING_IMPL}
    ${ARTIFACT_EFFECTS_SURFACEFX_IMPL}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/GlowEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/KaleidoscopeEffect.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Effects/Rasterizer/RadialBlurEffect.cpp"
)
list(REMOVE_ITEM ARTIFACT_EFFECTS_MODULES ${ARTIFACT_EFFECTS_RASTERIZER_MODULES})
list(REMOVE_ITEM ARTIFACT_EFFECTS_IMPL ${ARTIFACT_EFFECTS_RASTERIZER_IMPL})
list(REMOVE_ITEM APP_MODULES ${ARTIFACT_EFFECTS_RASTERIZER_MODULES})
list(REMOVE_ITEM APP_IMPL ${ARTIFACT_EFFECTS_RASTERIZER_IMPL})

add_library(ArtifactEffectsRasterizer INTERFACE)
set_target_properties(ArtifactEffectsRasterizer PROPERTIES FOLDER "Artifact/Libraries")
target_link_libraries(ArtifactEffectsRasterizer INTERFACE
    ArtifactEffectsMotion
    ArtifactEffectsDigital
    ArtifactEffectsPatterns
    ArtifactEffectsChromatic
    ArtifactEffectsShadows
    ArtifactEffectsContextual
    ArtifactEffectsTemporalContext
    ArtifactEffectsFinishing
)

# ArtifactGlobalEffectManager and the OFX host/implementation remain in the
# application target: they depend on application plugin/service modules, so
# moving them into ArtifactEffects would reverse the dependency direction.

add_library(ArtifactEffectsResidual INTERFACE)
set_target_properties(ArtifactEffectsResidual PROPERTIES FOLDER "Artifact/Libraries")
target_link_libraries(ArtifactEffectsResidual INTERFACE
    ArtifactEffectsColor
    ArtifactEffectsTemporal
    ArtifactEffectsKeying
    ArtifactEffectsBlur
    ArtifactEffectsGenerate
    ArtifactEffectsDistort
    ArtifactEffectsStylize
    ArtifactEffectsGlow
    ArtifactEffectsOptics
    ArtifactEffectsWave
    ArtifactEffectsFilters
    ArtifactEffectsNoise
    ArtifactEffectsAutoMosaic
    ArtifactEffectsMotion
    ArtifactEffectsDigital
    ArtifactEffectsPatterns
    ArtifactEffectsChromatic
    ArtifactEffectsShadows
    ArtifactEffectsContextual
    ArtifactEffectsTemporalContext
    ArtifactEffectsFinishing
    ArtifactEffectsSurfaceFX
)

add_library(ArtifactEffects ALIAS ArtifactEffectsResidual)

add_executable(Artifact WIN32)
add_executable(ArtifactUiTest WIN32)
if(WIN32)
    target_sources(Artifact PRIVATE App/ArtifactAppIcon.rc)
endif()
add_library(ArtifactAppRuntime OBJECT)
# Qt's QList global test friend is not visible when Qt headers are imported as
# external headers inside C++ module units on MSVC. Apply the existing
# compatibility declaration to this target as ArtifactCore already does.
if(ARTIFACT_FRONTEND_MSVC AND ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactAppRuntime PRIVATE
        "/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h")
endif()
if(ARTIFACT_BUILD_TESTS)
    set_property(SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactRenderQueueService.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS
        ARTIFACT_RENDER_QUEUE_ENABLE_TEST_HOOKS=1)
endif()
if(WIN32 AND ARTIFACT_AGILITY_SDK_DIR)
    set_property(SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/AppMain.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS
        ARTIFACT_HAS_AGILITY_SDK=1)
endif()

set_target_properties(Artifact ArtifactUiTest ArtifactAppRuntime PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactAppRuntime PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactUiTest PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

set_target_properties(Artifact ArtifactUiTest PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
)

# Build metadata is consumed only by the startup and application-service units.
# Keeping it target-wide turns every CMake reconfigure (and its timestamp) into
# an avoidable full rebuild of Artifact.
option(ARTIFACT_FEATURE_COMMAND_PALETTE "Enable experimental command palette widget (search and execute registered application commands)" OFF)
option(ARTIFACT_FEATURE_FARM_WORKER "Build out-of-process render farm worker binary (Phase 4)" OFF)
option(ARTIFACT_FEATURE_PROXY_WORKER "Build out-of-process proxy worker binary" ON)

set(ARTIFACT_APP_BUILD_METADATA_DEFINITIONS
    ARTIFACT_VERSION_STRING="${ARTIFACT_VERSION}"
    ARTIFACT_BUILD_GIT_HASH="${ARTIFACT_BUILD_GIT_HASH}"
    ARTIFACT_BUILD_TIMESTAMP="${ARTIFACT_BUILD_TIMESTAMP}"
    ARTIFACT_BUILD_DIRTY="${ARTIFACT_BUILD_DIRTY}"
)
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Application/ArtifactBuildMetadata.cpp"
    PROPERTIES COMPILE_DEFINITIONS "${ARTIFACT_APP_BUILD_METADATA_DEFINITIONS}"
)
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Service/ApplicationService.cpp"
    PROPERTIES COMPILE_DEFINITIONS "ARTIFACT_VERSION_STRING=\"${ARTIFACT_VERSION}\""
)

if(ARTIFACT_FEATURE_COMMAND_PALETTE)
    set_property(SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/ArtifactMainWindow.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/ArtifactMainWindow.cpp"
        APPEND PROPERTY COMPILE_DEFINITIONS
        ARTIFACT_FEATURE_COMMAND_PALETTE=1)
else()
    list(REMOVE_ITEM APP_MODULES
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Widgets/CommandPalette/ArtifactCommandPaletteWidget.ixx")
    list(REMOVE_ITEM APP_IMPL
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Widgets/CommandPalette/ArtifactCommandPaletteWidget.cpp")
endif()

if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactAppRuntime PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactAppRuntime PROPERTY CXX_MODULE_STD OFF)
endif()

set(_artifact_app_core_support_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Layer/ArtifactAbstractLayerModulation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Application/ArtifactSessionState.cpp"
)
list(REMOVE_ITEM APP_IMPL ${_artifact_app_core_support_sources})

target_sources(ArtifactAppRuntime PRIVATE ${APP_IMPL})
if(_artifact_module_partitions)
    target_sources(ArtifactAppRuntime PRIVATE FILE_SET artifact_module_partitions
        TYPE CXX_MODULES FILES ${_artifact_module_partitions})
endif()
target_sources(ArtifactAppRuntime PUBLIC FILE_SET CXX_MODULES FILES ${APP_MODULES})
target_sources(Artifact PRIVATE ${APP_ENTRY_SOURCES})
target_sources(ArtifactUiTest PRIVATE ${APP_ENTRY_SOURCES})
target_link_libraries(Artifact PRIVATE ArtifactAppRuntime)
target_link_libraries(ArtifactUiTest PRIVATE ArtifactAppRuntime)
add_dependencies(ArtifactUiTest Artifact)

# Python wrapper edits should be copied into the runtime directory without
# recompiling Artifact's C++ targets. The application also reads the source
# copy directly in a development checkout.
set(_artifact_python_api_script
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Export/Python/artifact_api.py")
set(_artifact_python_api_directory
    "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/scripts/internal")
add_custom_target(ArtifactPythonAPIScripts
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${_artifact_python_api_directory}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${_artifact_python_api_script}"
        "${_artifact_python_api_directory}/artifact_api.py"
    DEPENDS "${_artifact_python_api_script}"
    VERBATIM)
add_dependencies(Artifact ArtifactPythonAPIScripts)

# Strict MSVC-cl only flags
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(Artifact PRIVATE /EHsc /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_definitions(Artifact PRIVATE
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        GLOG_USE_GLOG_EXPORT
        _WIN32_WINNT=0x0A00
    )
    target_compile_options(Artifact PRIVATE /WX- /wd5050 /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
elseif(ARTIFACT_FRONTEND_MSVC)
    # clang-cl / icx-cl (MSVC-like frontend)
    target_compile_options(Artifact PRIVATE /Zc:__cplusplus /utf-8 /WX- /wd5050 /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_definitions(Artifact PRIVATE 
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        GLOG_USE_GLOG_EXPORT
        _WIN32_WINNT=0x0A00
    )
endif()

# MSVC library-resolution tracing is useful for link diagnosis but adds noisy
# linker work to every ordinary incremental build. Keep it opt-in.
option(ARTIFACT_ENABLE_LINK_LIBRARY_TRACE "Enable MSVC linker library-resolution diagnostics" OFF)
option(ARTIFACT_ENABLE_LTCG "Enable link-time code generation for shipping builds" OFF)
if(ARTIFACT_FRONTEND_MSVC)
    # The monolithic Debug executable exceeds the MSVC linker PDB limit.
    # The installed MSVC toolchain no longer supports FASTLINK, so omit the
    # executable PDB while keeping embedded debug information in object files.
    target_link_options(Artifact PRIVATE
        "$<$<CONFIG:Debug>:/DEBUG:NONE>"
    )
endif()
if(ARTIFACT_ENABLE_LINK_LIBRARY_TRACE)
    target_link_options(Artifact PRIVATE "$<$<BOOL:${ARTIFACT_FRONTEND_MSVC}>:/VERBOSE:LIB>")
endif()
if(ARTIFACT_FRONTEND_MSVC AND ARTIFACT_ENABLE_LTCG)
    target_link_options(Artifact PRIVATE
        "$<$<NOT:$<CONFIG:Debug>>:/LTCG>"
    )
endif()

target_include_directories(Artifact
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
        "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools/ThirdParty/imgui"
)

# ---------------------------------------------------------------------------
# 依存関係
# ---------------------------------------------------------------------------

# 内部ライブラリ
target_link_libraries(Artifact PRIVATE ArtifactCore ArtifactCoreAudio ArtifactCoreAI ArtifactCoreVideo ArtifactCoreComposition ArtifactCoreScene ArtifactCoreMaterial ArtifactCoreUI ArtifactCoreData ArtifactCoreCommand ArtifactCoreAsset ArtifactCoreShape ArtifactCoreText ArtifactCoreGenerate ArtifactCoreSimulation ArtifactCoreTrack ArtifactCoreSource ArtifactCoreProject ArtifactCoreRig ArtifactCoreGrid ArtifactCoreColorCollection ArtifactCoreSound ArtifactCoreSequence ArtifactCoreAnalyze ArtifactCoreTracking ArtifactCoreIPC ArtifactCoreNetwork ArtifactCoreCollaborate ArtifactCoreNLE ArtifactCorePlayback ArtifactCorePreview ArtifactCoreExport ArtifactCoreVST3 ArtifactCoreLocalization ArtifactCoreCoordinate ArtifactCoreFile ArtifactCorePlugin ArtifactCoreControl ArtifactCoreDatabase ArtifactCoreMask ArtifactCoreConfiguration ArtifactCoreEnvironment ArtifactCorePlatform ArtifactCoreAcoustic ArtifactCoreLight ArtifactCoreCrowd ArtifactCoreDomain ArtifactCoreFileSystem ArtifactCoreIcon ArtifactColorPalette ArtifactColorNode ArtifactColorSettings ArtifactColorManagement ArtifactColorGrading ArtifactEffectsResidual ArtifactWidgets ArtifactAsset ArtifactColor ArtifactRenderSupport ArtifactRenderSupportContracts ArtifactRender ArtifactEffectContract ArtifactEffectsColor ArtifactEffectsTemporal ArtifactEffectsSpatial ArtifactEffectsKeying ArtifactEffectsBlur ArtifactEffectsGenerate ArtifactEffectsDistort ArtifactEffectsRasterizer)
target_link_libraries(Artifact PRIVATE ArtifactRender)
# The app consumes the reusable Dock foundation as a library rather than
# compiling its public modules itself.
target_link_libraries(Artifact PRIVATE Dock::Foundation)
# ArtifactRenderSupport contains the fracture submission implementation and
# references renderer methods from ArtifactRender.  Repeat the support archive
# after ArtifactRender so static-library extraction resolves this reverse edge.
target_link_libraries(Artifact PRIVATE ArtifactRenderSupport)
if(MSVC)
    target_link_options(Artifact PRIVATE
        "/NODEFAULTLIB:libcpmt.lib"
        "/WHOLEARCHIVE:$<TARGET_FILE:ArtifactRender>")
endif()

# DiligentEngine
set(DILIGENT_LIBS "")
set(DILIGENT_COMPILE_DEFINITIONS "")
if(TARGET Diligent-GraphicsEngineD3D11-static)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineD3D11-static)
elseif(TARGET Diligent-GraphicsEngineD3D11-shared)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineD3D11-shared)
endif()
if(TARGET Diligent-GraphicsEngineD3D12-static)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineD3D12-static)
elseif(TARGET Diligent-GraphicsEngineD3D12-shared)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineD3D12-shared)
    list(APPEND DILIGENT_COMPILE_DEFINITIONS DILIGENT_D3D12_SHARED=1)
endif()
if(TARGET Diligent-GraphicsEngineVk-static)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineVk-static)
elseif(TARGET Diligent-GraphicsEngineVk-shared)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineVk-shared)
    list(APPEND DILIGENT_COMPILE_DEFINITIONS DILIGENT_VK_SHARED=1)
endif()
if(TARGET Diligent-GraphicsEngineD3DBase)
    list(APPEND DILIGENT_LIBS Diligent-GraphicsEngineD3DBase)
endif()
if(TARGET Diligent-Common)
    list(APPEND DILIGENT_LIBS Diligent-Common)
endif()
target_link_libraries(Artifact PRIVATE ArtifactEffectsStylize)
target_link_libraries(Artifact PRIVATE ${DILIGENT_LIBS})
target_link_libraries(Artifact PRIVATE ArtifactEffectsOptics)
target_link_libraries(Artifact PRIVATE ArtifactEffectsWave)
target_link_libraries(Artifact PRIVATE ArtifactEffectsFilters)
target_link_libraries(Artifact PRIVATE ArtifactEffectsNoise)
target_link_libraries(Artifact PRIVATE ArtifactEffectsAutoMosaic)
target_link_libraries(Artifact PRIVATE ArtifactEffectsMotion)
target_link_libraries(Artifact PRIVATE ArtifactEffectsDigital)
target_link_libraries(Artifact PRIVATE ArtifactEffectsPatterns)
target_link_libraries(Artifact PRIVATE ArtifactEffectsChromatic)
target_link_libraries(Artifact PRIVATE ArtifactEffectsShadows)
target_link_libraries(Artifact PRIVATE ArtifactEffectsContextual)
target_link_libraries(Artifact PRIVATE ArtifactEffectsTemporalContext)
target_link_libraries(Artifact PRIVATE ArtifactEffectsFinishing)
target_link_libraries(Artifact PRIVATE ArtifactEffectsSurfaceFX)
target_link_libraries(Artifact PRIVATE ArtifactEffectsGlow)
target_link_libraries(ArtifactRender PRIVATE ${DILIGENT_LIBS})

# Shared device/swap-chain ownership must not pull the Composition/Layer
# renderer into consumers such as ArtifactPr. Keep the module provider in a
# small target so both applications use the same device lease contract.
add_library(ArtifactGpuFoundation STATIC)
set_target_properties(ArtifactGpuFoundation PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
target_sources(ArtifactGpuFoundation
    PRIVATE ${ARTIFACT_GPU_FOUNDATION_IMPL}
    PUBLIC FILE_SET CXX_MODULES FILES ${ARTIFACT_GPU_FOUNDATION_MODULES}
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactGpuFoundation PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactGpuFoundation PROPERTY CXX_MODULE_STD OFF)
endif()
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactGpuFoundation PRIVATE /Zf /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_definitions(ArtifactGpuFoundation PRIVATE
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        _WIN32_WINNT=0x0A00
    )
elseif(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactGpuFoundation PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_definitions(ArtifactGpuFoundation PRIVATE
        PLATFORM_WIN32
        _GUARDOVERFLOW_CRT_ALLOCATORS=1
        _SILENCE_CXX23_ALIGNED_STORAGE_DEPRECATION_WARNING
        _WIN32_WINNT=0x0A00
    )
endif()
# PUBLIC: consumers such as ArtifactPr include Diligent headers directly in
# their global module fragments and link the shared device contract.
target_include_directories(ArtifactGpuFoundation PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/verdigris/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../third_party"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentTools"
)
target_link_libraries(ArtifactGpuFoundation PUBLIC
    ArtifactCore Qt6::Core Qt6::Gui ${DILIGENT_LIBS})
if(DILIGENT_COMPILE_DEFINITIONS)
    target_compile_definitions(ArtifactGpuFoundation PUBLIC ${DILIGENT_COMPILE_DEFINITIONS})
endif()
target_link_libraries(ArtifactRender PUBLIC ArtifactGpuFoundation)

# Focused renderer slice for text/GPU smoke tests.  This deliberately omits
# post-processing, motion-blur, texture-cache, and other composition passes;
# those are not needed to validate glyph atlas upload, per-glyph transforms,
# or readback and otherwise widen the build to the complete renderer graph.
set(ARTIFACT_RENDER_TEXT_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphShaderSources.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextRenderer.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/RenderConfig.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/DiligentDeviceManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ShaderManager.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/RenderCommandBuffer.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/IRenderSubmitter.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/PrimitiveRenderer2D.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/PrimitiveRenderer3D.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ThickLineShaders.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ViewerHelperShaders.ixx"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/LOD/ArtifactLODManager.ixx"
)
set(ARTIFACT_RENDER_TEXT_IMPL
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphShaderSources.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/DiligentDeviceManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ShaderManager.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/RenderCommandBuffer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/PrimitiveRenderer2D.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/PrimitiveRenderer3D.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/LOD/ArtifactLODManager.cpp"
)

# The production render implementation units remain owned by ArtifactRender.
# Do not attach those same .cppm files to a second target: MSVC then sees two
# providers for the same module and reports ambiguous IFC resolution.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArtifactRenderModuleReferences.cmake")
add_library(ArtifactRenderTextRuntime INTERFACE)

# Core-free offscreen target slice.  This is the first independently buildable
# unit for GPU text validation; it owns only texture creation and readback.
# Module: Artifact.Render.TextRenderTarget
add_library(ArtifactTextRenderTargetRuntime STATIC EXCLUDE_FROM_ALL
    )
target_sources(ArtifactTextRenderTargetRuntime PUBLIC FILE_SET CXX_MODULES FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextRenderTarget.ixx")
set_target_properties(ArtifactTextRenderTargetRuntime PROPERTIES
    CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_include_directories(ArtifactTextRenderTargetRuntime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface")
target_link_libraries(ArtifactTextRenderTargetRuntime PUBLIC
    Qt6::Core Qt6::Gui ${DILIGENT_LIBS})
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactTextRenderTargetRuntime PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
if(ARTIFACT_COMPILER_CLANG_CL OR ARTIFACT_COMPILER_CLANG_GNU)
    target_compile_options(ArtifactTextRenderTargetRuntime PRIVATE -mavx2 -mbmi -mpopcnt -mlzcnt -mf16c)
endif()
if(ARTIFACT_COMPILER_CLANG_CL)
    target_compile_options(ArtifactTextRenderTargetRuntime PRIVATE /wd4324)
endif()

# Contract-only boundary for the glyph submitter.  The implementation is
# intentionally added in a later G2 step; keeping the interface in its own
# target prevents the contract from acquiring ArtifactIRenderer dependencies.
add_library(ArtifactTextGlyphSubmitterRuntime STATIC EXCLUDE_FROM_ALL)
target_sources(ArtifactTextGlyphSubmitterRuntime
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphShaderSources.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphSubmitter.cpp"
    PUBLIC FILE_SET CXX_MODULES FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphSubmitter.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphShaderSources.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGpuDevice.ixx")
set_target_properties(ArtifactTextGlyphSubmitterRuntime PROPERTIES
    CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON FOLDER "Artifact/Libraries")
target_include_directories(ArtifactTextGlyphSubmitterRuntime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Common/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Platforms/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Primitives/interface")
target_link_libraries(ArtifactTextGlyphSubmitterRuntime PUBLIC
    ArtifactCoreTextRuntime Qt6::Core Qt6::Gui ${DILIGENT_LIBS})
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactTextGlyphSubmitterRuntime PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()

add_executable(ArtifactTextGlyphSmoke EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_SOURCE_DIR}/../experiments/TextAnimatorLab/artifact_text_glyph_smoke.cpp")
target_compile_features(ArtifactTextGlyphSmoke PRIVATE cxx_std_23)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactTextGlyphSmoke PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
target_sources(ArtifactTextGlyphSmoke
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphShaderSources.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphSubmitter.cpp"
    PUBLIC FILE_SET CXX_MODULES FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGpuDevice.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextRenderTarget.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphShaderSources.ixx"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/Render/ArtifactTextGlyphSubmitter.ixx")
target_include_directories(ArtifactTextGlyphSmoke PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngine/interface"
    "${CMAKE_CURRENT_SOURCE_DIR}/../libs/DiligentEngine/DiligentCore/Graphics/GraphicsEngineD3D12/interface")
target_link_libraries(ArtifactTextGlyphSmoke PRIVATE
    ArtifactCoreTextRuntime Qt6::Core Qt6::Gui ${DILIGENT_LIBS})


if(DILIGENT_COMPILE_DEFINITIONS)
    list(REMOVE_DUPLICATES DILIGENT_COMPILE_DEFINITIONS)
    target_compile_definitions(Artifact PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactRender PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectContract PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectsColor PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectsTemporal PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectsSpatial INTERFACE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectsRasterizer PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
    target_compile_definitions(ArtifactEffectsResidual PRIVATE ${DILIGENT_COMPILE_DEFINITIONS})
endif()

if(WIN32)
    target_compile_definitions(ArtifactEffectContract PRIVATE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
    target_compile_definitions(ArtifactEffectsColor PRIVATE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
    target_compile_definitions(ArtifactEffectsTemporal PRIVATE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
    target_compile_definitions(ArtifactEffectsSpatial INTERFACE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
    target_compile_definitions(ArtifactEffectsRasterizer INTERFACE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
    target_compile_definitions(ArtifactEffectsResidual INTERFACE
        PLATFORM_WIN32
        _WIN32_WINNT=0x0A00
    )
endif()
if(ARTIFACT_COMPILER_MSVC_CL)
    target_compile_options(ArtifactEffectContract PRIVATE /EHsc /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsColor PRIVATE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsTemporal PRIVATE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsOptics PRIVATE /EHsc /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsAutoMosaic PRIVATE /EHsc /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsSpatial INTERFACE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc)
    target_compile_options(ArtifactEffectsRasterizer INTERFACE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc)
    target_compile_options(ArtifactEffectsResidual INTERFACE /Zf /Zc:__cplusplus /utf-8 /openmp /wd5050 /WX- /permissive- /EHsc)
elseif(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactEffectContract PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsColor PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsTemporal PRIVATE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
    target_compile_options(ArtifactEffectsSpatial INTERFACE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc)
    target_compile_options(ArtifactEffectsRasterizer INTERFACE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc)
    target_compile_options(ArtifactEffectsResidual INTERFACE /Zc:__cplusplus /utf-8 /wd5050 /WX- /permissive- /EHsc)
endif()

# Qt6
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Multimedia MultimediaWidgets Concurrent Svg)
target_link_libraries(Artifact PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Multimedia Qt6::MultimediaWidgets Qt6::Concurrent Qt6::Svg)
target_link_libraries(ArtifactAsset PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
target_link_libraries(ArtifactRenderSupport PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent)
target_link_libraries(ArtifactRender PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent)

# OpenAssetIO is an optional interoperability layer for external asset
# management systems. The local filesystem asset workflow remains the default.
find_package(OpenAssetIO CONFIG QUIET)
if(TARGET openassetio::openassetio-core)
    target_link_libraries(Artifact PRIVATE openassetio::openassetio-core)
    target_compile_definitions(Artifact PRIVATE ARTIFACT_HAS_OPENASSETIO=1)
elseif(TARGET OpenAssetIO::openassetio-core)
    target_link_libraries(Artifact PRIVATE OpenAssetIO::openassetio-core)
    target_compile_definitions(Artifact PRIVATE ARTIFACT_HAS_OPENASSETIO=1)
endif()

# Qt resource bundle: app icons
file(GLOB_RECURSE ARTIFACT_ICON_RESOURCE_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/App/Icon/*"
)
list(FILTER ARTIFACT_ICON_RESOURCE_FILES INCLUDE REGEX "\\.(svg|png|json)$")
list(FILTER ARTIFACT_ICON_RESOURCE_FILES EXCLUDE REGEX "\\.crdownload$")
list(FILTER ARTIFACT_ICON_RESOURCE_FILES EXCLUDE REGEX "desktop\\.ini$")
if(ARTIFACT_ICON_RESOURCE_FILES)
    qt_add_resources(ArtifactAppRuntime "ArtifactIconResources"
        PREFIX "/icons"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/App/Icon"
        FILES ${ARTIFACT_ICON_RESOURCE_FILES}
    )
endif()

# OpenCV
find_package(OpenCV REQUIRED)
target_link_libraries(Artifact PRIVATE ${OpenCV_LIBS})

find_package(TBB REQUIRED)
target_link_libraries(Artifact PRIVATE TBB::tbb)

option(ARTIFACT_QADS_COMPAT_STYLE
       "Compile QADS-specific dock glow styling for the compatibility backend"
       OFF)
if(ARTIFACT_QADS_COMPAT_STYLE)
    target_compile_definitions(Artifact PRIVATE ARTIFACT_QADS_COMPAT=1)
endif()

option(ARTIFACT_QADS_COMPAT_BACKEND
       "Build the legacy QADS compatibility adapter"
       OFF)
if(ARTIFACT_QADS_COMPAT_STYLE OR ARTIFACT_QADS_COMPAT_BACKEND)
    if(NOT TARGET ads::qtadvanceddocking-qt6)
        find_package(qtadvanceddocking-qt6 REQUIRED)
    endif()
    target_link_libraries(Artifact PRIVATE ads::qtadvanceddocking-qt6)
endif()
if(ARTIFACT_QADS_COMPAT_BACKEND)
    target_compile_definitions(Artifact PRIVATE ARTIFACT_QADS_COMPAT_BACKEND=1)
endif()

find_package(glm CONFIG REQUIRED)
target_link_libraries(Artifact PRIVATE glm::glm)

find_package(Stb REQUIRED)
target_include_directories(Artifact PRIVATE ${Stb_INCLUDE_DIR})

find_package(EnTT CONFIG REQUIRED)
target_link_libraries(Artifact PRIVATE EnTT::EnTT)

find_package(magic_enum CONFIG REQUIRED)
target_link_libraries(Artifact PRIVATE magic_enum::magic_enum)

find_package(Boost REQUIRED COMPONENTS iostreams)
target_link_libraries(Artifact PRIVATE Boost::iostreams)

# FFmpeg
find_package(FFMPEG REQUIRED)
if(FFMPEG_FOUND)
    target_include_directories(Artifact PRIVATE ${FFMPEG_INCLUDE_DIRS})
    if(FFMPEG_LIBRARY_DIRS)
        target_link_directories(Artifact PRIVATE ${FFMPEG_LIBRARY_DIRS})
    endif()
    target_link_libraries(Artifact PRIVATE ${FFMPEG_LIBRARIES})
    # Some FFmpeg package configurations omit avutil even though codec/format
    # objects expose helpers such as av_make_error_string that reference it.
    # Keep the final Artifact link self-contained instead of relying only on
    # transitive ArtifactCore linkage.
    target_link_libraries(Artifact PRIVATE avutil)
    target_link_libraries(Artifact PRIVATE
        "${VCPKG_INSTALLED_DIR}/x64-windows/lib/avcodec.lib"
        "${VCPKG_INSTALLED_DIR}/x64-windows/lib/avformat.lib"
        "${VCPKG_INSTALLED_DIR}/x64-windows/lib/avutil.lib"
        "${VCPKG_INSTALLED_DIR}/x64-windows/lib/swscale.lib"
        "${VCPKG_INSTALLED_DIR}/x64-windows/lib/swresample.lib")
else()
    # Fallback for manual specification
    target_link_libraries(Artifact PRIVATE 
        "${VCPKG_INSTALLED}/lib/avcodec.lib"
        "${VCPKG_INSTALLED}/lib/avformat.lib"
        "${VCPKG_INSTALLED}/lib/avutil.lib"
        "${VCPKG_INSTALLED}/lib/swscale.lib"
        "${VCPKG_INSTALLED}/lib/swresample.lib"
    )
    target_include_directories(Artifact PRIVATE "${VCPKG_INSTALLED}/include")
endif()

artifact_enable_delay_load(Artifact
    DEBUG_DLLS
        opencv_core4d.dll
        opencv_calib3d4d.dll
        opencv_dnn4d.dll
        opencv_features2d4d.dll
        opencv_flann4d.dll
        opencv_gapi4d.dll
        opencv_highgui4d.dll
        opencv_imgcodecs4d.dll
        opencv_imgproc4d.dll
        opencv_ml4d.dll
        opencv_objdetect4d.dll
        opencv_photo4d.dll
        opencv_stitching4d.dll
        opencv_video4d.dll
        opencv_videoio4d.dll
        tbb12_debug.dll
        tbbmalloc_debug.dll
        tbbbind_2_5_debug.dll
        avcodec-62.dll
        avformat-62.dll
        avutil-60.dll
        swscale-9.dll
        swresample-6.dll
    RELEASE_DLLS
        opencv_core4.dll
        opencv_calib3d4.dll
        opencv_dnn4.dll
        opencv_features2d4.dll
        opencv_flann4.dll
        opencv_gapi4.dll
        opencv_highgui4.dll
        opencv_imgcodecs4.dll
        opencv_imgproc4.dll
        opencv_ml4.dll
        opencv_objdetect4.dll
        opencv_photo4.dll
        opencv_stitching4.dll
        opencv_video4.dll
        opencv_videoio4.dll
        tbb12.dll
        tbbmalloc.dll
        tbbbind_2_5.dll
        avcodec-62.dll
        avformat-62.dll
        avutil-60.dll
        swscale-9.dll
        swresample-6.dll
)

# Windows 固有
if(WIN32)
    target_link_libraries(Artifact PRIVATE
        dwmapi
        shell32
        user32
        ole32
        advapi32
    )
endif()

# DirectX 12 Agility SDK (retail 1.619.x / D3D12SDKVersion 619)
# The SDK runtime is intentionally not vendored. Set ARTIFACT_AGILITY_SDK_DIR
# to the unpacked Microsoft.Direct3D.D3D12 package directory.
if(WIN32 AND ARTIFACT_AGILITY_SDK_DIR)
    set(_ARTIFACT_AGILITY_D3D12CORE "${ARTIFACT_AGILITY_SDK_DIR}/build/native/bin/x64/D3D12Core.dll")
    if(NOT EXISTS "${_ARTIFACT_AGILITY_D3D12CORE}")
        message(FATAL_ERROR "Agility SDK D3D12Core.dll not found: ${_ARTIFACT_AGILITY_D3D12CORE}")
    endif()
    message(STATUS "Agility SDK selected: ${ARTIFACT_AGILITY_SDK_DIR}")
    message(STATUS "Agility SDK runtime: ${_ARTIFACT_AGILITY_D3D12CORE}")
    add_custom_command(TARGET Artifact POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_ARTIFACT_AGILITY_D3D12CORE}"
            "$<TARGET_FILE_DIR:Artifact>/D3D12Core.dll"
        COMMENT "Deploying DirectX 12 Agility SDK retail runtime"
        VERBATIM
    )
elseif(WIN32)
    message(STATUS "Agility SDK runtime deployment disabled; set ARTIFACT_AGILITY_SDK_DIR to enable it")
endif()

# DirectStorage is an optional Windows/DX12 fast path. The reader is compiled
# with a portable QFile fallback when the SDK is absent, so Vulkan and machines
# without the redistributable keep the same higher-level loading contract.
if(WIN32 AND ARTIFACT_ENABLE_DIRECTSTORAGE AND
   ARTIFACT_DIRECTSTORAGE_SDK_DIR)
    set(_ARTIFACT_DIRECTSTORAGE_INCLUDE
        "${ARTIFACT_DIRECTSTORAGE_SDK_DIR}/native/include")
    set(_ARTIFACT_DIRECTSTORAGE_DLL
        "${ARTIFACT_DIRECTSTORAGE_SDK_DIR}/native/bin/x64/dstorage.dll")
    if(EXISTS "${_ARTIFACT_DIRECTSTORAGE_INCLUDE}/dstorage.h" AND
       EXISTS "${_ARTIFACT_DIRECTSTORAGE_DLL}")
        target_include_directories(Artifact PRIVATE "${_ARTIFACT_DIRECTSTORAGE_INCLUDE}")
        add_custom_command(TARGET Artifact POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_ARTIFACT_DIRECTSTORAGE_DLL}"
                "$<TARGET_FILE_DIR:Artifact>/dstorage.dll"
            COMMENT "Deploying DirectStorage runtime"
            VERBATIM
        )
        message(STATUS "DirectStorage SDK selected: ${ARTIFACT_DIRECTSTORAGE_SDK_DIR}")
    else()
        message(STATUS
            "DirectStorage SDK layout is incomplete; portable asynchronous file I/O will be used")
    endif()
elseif(WIN32 AND ARTIFACT_ENABLE_DIRECTSTORAGE)
    message(STATUS
        "DirectStorage SDK unavailable; portable asynchronous file I/O will be used")
elseif(WIN32)
    message(STATUS "DirectStorage explicitly disabled")
endif()

# Compile the shared application implementation once and reuse it from both
# launch executables. Keep the established application dependency order intact
# on the shared target; each executable then links that same runtime surface.
foreach(_artifact_shared_compile_property IN ITEMS
    COMPILE_DEFINITIONS
    COMPILE_OPTIONS
    INCLUDE_DIRECTORIES)
    get_target_property(_artifact_shared_compile_values
        Artifact ${_artifact_shared_compile_property})
    if(_artifact_shared_compile_values)
        set_property(TARGET ArtifactAppRuntime APPEND PROPERTY
            ${_artifact_shared_compile_property}
            ${_artifact_shared_compile_values})
        set_property(TARGET ArtifactUiTest APPEND PROPERTY
            ${_artifact_shared_compile_property}
            ${_artifact_shared_compile_values})
    endif()
endforeach()

# Keep Core-only implementation helpers out of the application-wide object
# target, so their compile dependencies do not include unrelated app DLLs.
add_library(ArtifactAppCoreSupport STATIC ${_artifact_app_core_support_sources})
set_target_properties(ArtifactAppCoreSupport PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Artifact/Libraries"
)
if(ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23)
    set_property(TARGET ArtifactAppCoreSupport PROPERTY CXX_MODULE_STD ON)
else()
    set_property(TARGET ArtifactAppCoreSupport PROPERTY CXX_MODULE_STD OFF)
endif()
target_link_libraries(ArtifactAppCoreSupport PRIVATE ArtifactCore)
if(ARTIFACT_FRONTEND_MSVC)
    target_compile_options(ArtifactAppCoreSupport PRIVATE /WX- /wd5050 /Zc:__cplusplus /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
endif()
foreach(_artifact_shared_compile_property IN ITEMS
    COMPILE_DEFINITIONS
    COMPILE_OPTIONS
    INCLUDE_DIRECTORIES)
    get_target_property(_artifact_core_support_compile_values
        ArtifactAppRuntime ${_artifact_shared_compile_property})
    if(_artifact_core_support_compile_values)
        set_property(TARGET ArtifactAppCoreSupport APPEND PROPERTY
            ${_artifact_shared_compile_property}
            ${_artifact_core_support_compile_values})
    endif()
endforeach()

target_link_libraries(Artifact PRIVATE ArtifactCoreMeshImport)
get_target_property(_artifact_shared_link_libraries Artifact LINK_LIBRARIES)
list(REMOVE_ITEM _artifact_shared_link_libraries ArtifactAppRuntime)
target_link_libraries(ArtifactAppRuntime PUBLIC ${_artifact_shared_link_libraries})
target_link_libraries(ArtifactAppRuntime INTERFACE ArtifactAppCoreSupport)
set_property(TARGET Artifact PROPERTY LINK_LIBRARIES ArtifactAppRuntime)

get_target_property(_artifact_ui_test_link_options Artifact LINK_OPTIONS)
if(_artifact_ui_test_link_options)
    target_link_options(ArtifactUiTest PRIVATE ${_artifact_ui_test_link_options})
endif()
get_target_property(_artifact_shared_link_directories Artifact LINK_DIRECTORIES)
if(_artifact_shared_link_directories)
    target_link_directories(ArtifactAppRuntime PUBLIC
        ${_artifact_shared_link_directories})
    target_link_directories(ArtifactUiTest PRIVATE
        ${_artifact_shared_link_directories})
endif()

# ---------------------------------------------------------------------------
# Out-of-process render farm worker (Phase 4)
# ---------------------------------------------------------------------------
if(ARTIFACT_FEATURE_FARM_WORKER)
    add_executable(ArtifactWorker)
    set_target_properties(ArtifactWorker PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    )
    target_sources(ArtifactWorker
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/Worker/FarmWorkerMain.cpp"
    )
target_link_libraries(ArtifactWorker PRIVATE ArtifactCore ArtifactCoreAudio ArtifactCoreNetwork Qt6::Core Qt6::Network)
endif()

# ---------------------------------------------------------------------------
# Out-of-process proxy worker
# ---------------------------------------------------------------------------
if(ARTIFACT_FEATURE_PROXY_WORKER)
    add_executable(ArtifactProxyWorker
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Worker/ArtifactProxyWorker.cpp"
    )
    set_target_properties(ArtifactProxyWorker PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
    )
    target_link_libraries(ArtifactProxyWorker PRIVATE Qt6::Core)
    if(TARGET ArtifactMediaFoundation)
        target_link_libraries(ArtifactProxyWorker PRIVATE ArtifactMediaFoundation)
    else()
        # Standalone Artifact configure fallback: compile the shared unit directly.
        target_sources(ArtifactProxyWorker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../ArtifactCore/src/Codec/MFSupport.cpp")
        target_include_directories(ArtifactProxyWorker PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../ArtifactCore/include")
    endif()
    target_include_directories(ArtifactProxyWorker PRIVATE ${FFMPEG_INCLUDE_DIRS})
    if(FFMPEG_LIBRARY_DIRS)
        target_link_directories(ArtifactProxyWorker PRIVATE ${FFMPEG_LIBRARY_DIRS})
    endif()
    target_link_libraries(ArtifactProxyWorker PRIVATE ${FFMPEG_LIBRARIES} avutil swscale swresample)
    set(_ARTIFACT_PROXY_FFMPEG_DLLS)
    foreach(_artifact_ffmpeg_library_dir IN LISTS FFMPEG_LIBRARY_DIRS)
        file(GLOB _artifact_proxy_ffmpeg_dlls
            "${_artifact_ffmpeg_library_dir}/../bin/avcodec*.dll"
            "${_artifact_ffmpeg_library_dir}/../bin/avformat*.dll"
            "${_artifact_ffmpeg_library_dir}/../bin/avutil*.dll"
            "${_artifact_ffmpeg_library_dir}/../bin/swscale*.dll"
            "${_artifact_ffmpeg_library_dir}/../bin/swresample*.dll")
        list(APPEND _ARTIFACT_PROXY_FFMPEG_DLLS ${_artifact_proxy_ffmpeg_dlls})
    endforeach()
    if(WIN32)
        target_link_libraries(ArtifactProxyWorker PRIVATE mfplat mfreadwrite mfuuid mf ole32)
    endif()
    if(ARTIFACT_COMPILER_MSVC_CL)
        target_compile_options(ArtifactProxyWorker PRIVATE /Zf /Zc:__cplusplus /utf-8 /WX- /wd5050 /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
        target_compile_definitions(ArtifactProxyWorker PRIVATE PLATFORM_WIN32 _WIN32_WINNT=0x0A00)
    elseif(ARTIFACT_FRONTEND_MSVC)
        target_compile_options(ArtifactProxyWorker PRIVATE /Zc:__cplusplus /utf-8 /WX- /wd5050 /permissive- /EHsc $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/std:c++latest> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/experimental:module> $<$<BOOL:${ARTIFACT_COMPILER_MSVC_CL}>:/FI${CMAKE_SOURCE_DIR}/ArtifactCore/include/Compat/QtListForward.h>)
        target_compile_definitions(ArtifactProxyWorker PRIVATE PLATFORM_WIN32 _WIN32_WINNT=0x0A00)
    endif()
    add_dependencies(Artifact ArtifactProxyWorker)
endif()

# ---------------------------------------------------------------------------
# Qt runtime deployment (Windows)
# ---------------------------------------------------------------------------
if(WIN32)
    find_program(ARTIFACT_FFMPEG_EXECUTABLE NAMES ffmpeg.exe ffmpeg)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt)
    if(WINDEPLOYQT_EXECUTABLE)
        set(_ARTIFACT_DEPLOY_QT_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunWindeployqt.cmake")
        set(_ARTIFACT_VCPKG_INSTALLED "${VCPKG_INSTALLED}")
        if(NOT EXISTS "${_ARTIFACT_VCPKG_INSTALLED}/debug/bin"
           AND DEFINED VCPKG_INSTALLED_DIR
           AND EXISTS "${VCPKG_INSTALLED_DIR}/x64-windows")
            set(_ARTIFACT_VCPKG_INSTALLED "${VCPKG_INSTALLED_DIR}/x64-windows")
        endif()
        if(EXISTS "${CMAKE_BINARY_DIR}/vcpkg_installed/x64-windows")
            set(_ARTIFACT_VCPKG_INSTALLED "${CMAKE_BINARY_DIR}/vcpkg_installed/x64-windows")
        endif()
        add_custom_command(TARGET Artifact POST_BUILD
            COMMAND "${CMAKE_COMMAND}"
                "-DWINDEPLOYQT_EXECUTABLE=${WINDEPLOYQT_EXECUTABLE}"
                "-DTARGET_FILE=$<TARGET_FILE:Artifact>"
                "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
                "-DCONFIG=$<CONFIG>"
                -P "${_ARTIFACT_DEPLOY_QT_SCRIPT}"
            COMMENT "Deploying Qt runtime for Artifact with windeployqt"
            VERBATIM
        )
    else()
        message(WARNING "windeployqt not found. Qt plugins and runtime DLLs will not be auto-deployed.")
    endif()

    set(_ARTIFACT_COPY_RUNTIME_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyVcpkgRuntimeDeps.cmake")
    set(_ARTIFACT_COPY_QT_PLATFORM_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyQtPlatformPlugin.cmake")
    set(_ARTIFACT_COPY_QT_CONTENT_PLUGINS_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyQtContentPlugins.cmake")
    set(_ARTIFACT_VCPKG_INSTALLED "${VCPKG_INSTALLED}")
    if(NOT EXISTS "${_ARTIFACT_VCPKG_INSTALLED}/debug/bin"
       AND DEFINED VCPKG_INSTALLED_DIR
       AND EXISTS "${VCPKG_INSTALLED_DIR}/x64-windows")
        set(_ARTIFACT_VCPKG_INSTALLED "${VCPKG_INSTALLED_DIR}/x64-windows")
    endif()
    if(EXISTS "${CMAKE_BINARY_DIR}/vcpkg_installed/x64-windows")
        set(_ARTIFACT_VCPKG_INSTALLED "${CMAKE_BINARY_DIR}/vcpkg_installed/x64-windows")
    endif()
    add_custom_command(TARGET Artifact POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:Artifact>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_RUNTIME_SCRIPT}"
        COMMENT "Deploying vcpkg runtime DLLs for Artifact"
        VERBATIM
    )
    add_custom_command(TARGET Artifact POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:Artifact>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_QT_PLATFORM_SCRIPT}"
        COMMENT "Deploying Qt platform plugin for Artifact"
        VERBATIM
    )
    add_custom_command(TARGET Artifact POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:Artifact>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_QT_CONTENT_PLUGINS_SCRIPT}"
        COMMENT "Deploying Qt image and multimedia plugins for Artifact"
        VERBATIM
    )

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET ArtifactUiTest POST_BUILD
            COMMAND "${CMAKE_COMMAND}"
                "-DWINDEPLOYQT_EXECUTABLE=${WINDEPLOYQT_EXECUTABLE}"
                "-DTARGET_FILE=$<TARGET_FILE:ArtifactUiTest>"
                "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
                "-DCONFIG=$<CONFIG>"
                -P "${_ARTIFACT_DEPLOY_QT_SCRIPT}"
            COMMENT "Deploying Qt runtime for ArtifactUiTest with windeployqt"
            VERBATIM
        )
    endif()
    add_custom_command(TARGET ArtifactUiTest POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:ArtifactUiTest>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_RUNTIME_SCRIPT}"
        COMMENT "Deploying vcpkg runtime DLLs for ArtifactUiTest"
        VERBATIM
    )
    add_custom_command(TARGET ArtifactUiTest POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:ArtifactUiTest>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_QT_PLATFORM_SCRIPT}"
        COMMENT "Deploying Qt platform plugin for ArtifactUiTest"
        VERBATIM
    )
    add_custom_command(TARGET ArtifactUiTest POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
            "-DTARGET_FILE_DIR=$<TARGET_FILE_DIR:ArtifactUiTest>"
            "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
            "-DCONFIG=$<CONFIG>"
            -P "${_ARTIFACT_COPY_QT_CONTENT_PLUGINS_SCRIPT}"
        COMMENT "Deploying Qt image and multimedia plugins for ArtifactUiTest"
        VERBATIM
    )

    # Diligent links PIX through an import library, so the DLL does not appear
    # in TARGET_RUNTIME_DLLS.
    if(DILIGENT_LOAD_PIX_EVENT_RUNTIME AND TARGET Diligent-GraphicsEngineD3D12-static
       AND EXISTS "${DILIGENT_PIX_EVENT_RUNTIME_DLL_PATH}")
        set(_artifact_pix_runtime "${DILIGENT_PIX_EVENT_RUNTIME_DLL_PATH}")
        foreach(_artifact_pix_target IN ITEMS Artifact ArtifactUiTest)
            add_custom_command(TARGET ${_artifact_pix_target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${_artifact_pix_runtime}"
                    "$<TARGET_FILE_DIR:${_artifact_pix_target}>/"
                COMMENT "Deploying PIX runtime for ${_artifact_pix_target}"
                VERBATIM
            )
        endforeach()
    endif()

    # Diligent loads DXC dynamically for Shader Model 6.x.  It is not a link
    # dependency, so TARGET_RUNTIME_DLLS cannot deploy it automatically.
    set(_ARTIFACT_DXC_RUNTIME_DIR
        "${_artifact_windows_sdk_root}/bin/${_artifact_windows_sdk_version_name}/x64")
    if(EXISTS "${_ARTIFACT_DXC_RUNTIME_DIR}/dxcompiler.dll"
       AND EXISTS "${_ARTIFACT_DXC_RUNTIME_DIR}/dxil.dll")
        add_custom_command(TARGET Artifact POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_ARTIFACT_DXC_RUNTIME_DIR}/dxcompiler.dll"
                "${_ARTIFACT_DXC_RUNTIME_DIR}/dxil.dll"
                "$<TARGET_FILE_DIR:Artifact>/"
            COMMENT "Deploying DXC runtime for Diligent Shader Model 6.x"
            VERBATIM
        )
    else()
        message(WARNING
            "DXC runtime (dxcompiler.dll/dxil.dll) was not found under ${_ARTIFACT_DXC_RUNTIME_DIR}; "
            "Diligent Shader Model 6.x pipelines will be unavailable at runtime.")
    endif()
    if(TARGET ArtifactProxyWorker)
        add_custom_command(TARGET Artifact POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:ArtifactProxyWorker>"
                "$<TARGET_FILE_DIR:Artifact>/$<TARGET_FILE_NAME:ArtifactProxyWorker>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                $<TARGET_RUNTIME_DLLS:ArtifactProxyWorker>
                "$<TARGET_FILE_DIR:Artifact>/"
            COMMENT "Deploying ArtifactProxyWorker and runtime DLLs"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
        if(ARTIFACT_FFMPEG_EXECUTABLE)
            add_custom_command(TARGET Artifact POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${ARTIFACT_FFMPEG_EXECUTABLE}"
                    "$<TARGET_FILE_DIR:Artifact>/ffmpeg.exe"
                COMMENT "Deploying ffmpeg fallback executable for ArtifactProxyWorker"
                VERBATIM
            )
        endif()
    endif()

endif()

# Standalone staging target for validating/distributing the proxy worker without
# requiring a full Artifact post-build copy.
if(TARGET ArtifactProxyWorker)
    set(_artifact_proxy_worker_package_dir "${CMAKE_BINARY_DIR}/proxy-worker-package/$<CONFIG>")
    add_custom_target(ArtifactProxyWorkerPackage
        DEPENDS ArtifactProxyWorker
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_artifact_proxy_worker_package_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:ArtifactProxyWorker>"
            "${_artifact_proxy_worker_package_dir}/"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                $<TARGET_RUNTIME_DLLS:ArtifactProxyWorker>
                "${_artifact_proxy_worker_package_dir}/"
        COMMENT "Staging ArtifactProxyWorker package"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    if(WIN32)
        add_custom_command(TARGET ArtifactProxyWorkerPackage POST_BUILD
            COMMAND "${CMAKE_COMMAND}"
                "-DTARGET_FILE_DIR=${_artifact_proxy_worker_package_dir}"
                "-DVCPKG_INSTALLED=${_ARTIFACT_VCPKG_INSTALLED}"
                "-DCONFIG=$<CONFIG>"
                -P "${_ARTIFACT_COPY_RUNTIME_SCRIPT}"
            COMMENT "Staging vcpkg runtime dependencies for ArtifactProxyWorker"
            VERBATIM
        )
        if(_ARTIFACT_PROXY_FFMPEG_DLLS)
            add_custom_command(TARGET ArtifactProxyWorkerPackage POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    ${_ARTIFACT_PROXY_FFMPEG_DLLS}
                    "${_artifact_proxy_worker_package_dir}/"
                COMMENT "Staging FFmpeg runtime DLLs for ArtifactProxyWorker"
                COMMAND_EXPAND_LISTS
                VERBATIM
            )
        endif()
    endif()
    if(ARTIFACT_FFMPEG_EXECUTABLE)
        add_custom_command(TARGET ArtifactProxyWorkerPackage POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${ARTIFACT_FFMPEG_EXECUTABLE}"
                "${_artifact_proxy_worker_package_dir}/ffmpeg.exe"
            COMMENT "Staging ffmpeg fallback for ArtifactProxyWorker"
            VERBATIM
        )
    endif()
endif()

# ---------------------------------------------------------------------------
# Translations deployment
# ---------------------------------------------------------------------------
add_custom_command(TARGET Artifact POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/translations"
        "$<TARGET_FILE_DIR:Artifact>/translations"
    COMMENT "Deploying translation files for Artifact"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Optional deploy copy (no hard-coded path)
# ---------------------------------------------------------------------------
if(ARTIFACT_DEPLOY_DIR)
    add_custom_command(TARGET Artifact POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/scripts/internal"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:Artifact>"
            $<TARGET_RUNTIME_DLLS:Artifact>
            ${_artifact_pix_runtime}
            "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${_artifact_python_api_script}"
            "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/scripts/internal/artifact_api.py"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/../docs/THIRD_PARTY_NOTICES.md"
            "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/THIRD_PARTY_NOTICES.md"
        COMMENT "Copying Artifact executable and runtime DLLs to ARTIFACT_DEPLOY_DIR"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    add_custom_command(TARGET ArtifactUiTest POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:ArtifactUiTest>"
            $<TARGET_RUNTIME_DLLS:ArtifactUiTest>
            ${_artifact_pix_runtime}
            "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/"
        COMMENT "Copying ArtifactUiTest executable and runtime DLLs to ARTIFACT_DEPLOY_DIR"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    if(TARGET ArtifactProxyWorker)
        add_custom_command(TARGET Artifact POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:ArtifactProxyWorker>"
                $<TARGET_RUNTIME_DLLS:ArtifactProxyWorker>
                "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                ${_ARTIFACT_PROXY_FFMPEG_DLLS}
                "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/"
            COMMENT "Copying ArtifactProxyWorker to ARTIFACT_DEPLOY_DIR"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )
        if(ARTIFACT_FFMPEG_EXECUTABLE)
            add_custom_command(TARGET Artifact POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${ARTIFACT_FFMPEG_EXECUTABLE}"
                    "${ARTIFACT_DEPLOY_DIR}/$<CONFIG>/ffmpeg.exe"
                COMMENT "Copying ffmpeg fallback executable to ARTIFACT_DEPLOY_DIR"
                VERBATIM
            )
        endif()
    endif()
endif()

# Keep all local Artifact C++23 targets attached to the explicit MSVC std.ifc
# producer, falling back to CMake's native provider on other configurations.
# The std.ifc reference itself is attached per source by the top-level project;
# applying it to the whole target breaks modules that use textual STL headers.
if(TARGET ArtifactStdModule OR (ARTIFACT_CXX23_MODULE_STD_AVAILABLE AND TARGET __CMAKE::CXX23))
    get_property(_artifact_local_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_artifact_target IN LISTS _artifact_local_targets)
        if(_artifact_target MATCHES "^Artifact")
            get_target_property(_artifact_target_type ${_artifact_target} TYPE)
            if(_artifact_target_type MATCHES
               "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
                if(TARGET ArtifactStdModule)
                    add_dependencies(${_artifact_target} ArtifactStdModule)
                else()
                    set_property(TARGET ${_artifact_target} PROPERTY CXX_MODULE_STD ON)
                endif()
            endif()
        endif()
    endforeach()
endif()

if(DEFINED ARTIFACT_USE_EXPLICIT_STD_IFC)
    get_property(_artifact_final_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_artifact_target IN LISTS _artifact_final_targets)
        set_property(TARGET "${_artifact_target}" PROPERTY CXX_MODULE_STD OFF)
    endforeach()
endif()

# Optional Roslyn bootstrap used by CSharpScriptEngine's embedded hostfxr path.
# Keep this as an explicit target: restoring NuGet packages should not become
# an implicit side effect of every native Artifact build.
find_program(ARTIFACT_DOTNET_EXECUTABLE NAMES dotnet dotnet.exe)
set(ARTIFACT_SCRIPTING_PROJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/dotnet/Artifact.Scripting/Artifact.Scripting.csproj")
if(ARTIFACT_DOTNET_EXECUTABLE AND EXISTS "${ARTIFACT_SCRIPTING_PROJECT}")
    add_custom_target(ArtifactScriptingDotnet
        COMMAND "${ARTIFACT_DOTNET_EXECUTABLE}" build
                "${ARTIFACT_SCRIPTING_PROJECT}"
                --configuration "$<CONFIG>"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/scripts/dotnet/Artifact.Scripting"
        COMMENT "Building Artifact.Scripting Roslyn host"
        VERBATIM)
    set_target_properties(ArtifactScriptingDotnet PROPERTIES FOLDER "Artifact/Scripting")
else()
    message(STATUS "ArtifactScriptingDotnet disabled: dotnet or Artifact.Scripting.csproj not found")
endif()

set_target_properties(ArtifactUiTest PROPERTIES FOLDER "Artifact/Testing")

# MSBuild defaults .cppm files to module-interface compilation. Implementation
# units paired with public .ixx interfaces compile as ordinary C++ while CMake
# scans named module declarations/imports and orders their primary interface.
if(MSVC OR ARTIFACT_COMPILER_CLANG_GNU OR ARTIFACT_COMPILER_CLANG_CL)
    # Classification scans run three file(STRINGS) regexes per source.
    # Cache them by path+mtime in the binary dir (see partition cache).
    set(_artifact_implclass_cache_file
        "${CMAKE_BINARY_DIR}/artifact-implclass-cache.cmake")
    set(_artifact_implclass_cache_paths)
    set(_artifact_implclass_cache_data)
    if(EXISTS "${_artifact_implclass_cache_file}")
        include("${CMAKE_BINARY_DIR}/artifact-implclass-cache.cmake")
    endif()
    set(_artifact_implclass_cache_dirty OFF)
    set(_artifact_implclass_cache_new_paths)
    set(_artifact_implclass_cache_new_data)
    get_cmake_property(_artifact_cmake_variables VARIABLES)
    set(_artifact_module_implementation_sources)
    foreach(_artifact_variable IN LISTS _artifact_cmake_variables)
        if(_artifact_variable MATCHES "_IMPL$")
            foreach(_artifact_source IN LISTS ${_artifact_variable})
                if(_artifact_source MATCHES
                        "^${CMAKE_CURRENT_SOURCE_DIR}/.*[.](cppm|cpp)$")
                    string(REPLACE "\\" "/" _artifact_implclass_key "${_artifact_source}")
                    file(TIMESTAMP "${_artifact_source}" _artifact_implclass_mtime "%Y-%m-%d %H:%M:%S")
                    list(FIND _artifact_implclass_cache_new_paths "${_artifact_implclass_key}" _artifact_implclass_new_idx)
                    set(_artifact_has_export FALSE)
                    set(_artifact_has_named FALSE)
                    set(_artifact_has_import FALSE)
                    set(_artifact_implclass_hit FALSE)
                    if(NOT _artifact_implclass_new_idx EQUAL -1)
                        list(GET _artifact_implclass_cache_new_data ${_artifact_implclass_new_idx} _artifact_implclass_entry)
                        string(REPLACE "|" ";" _artifact_implclass_fields "${_artifact_implclass_entry}")
                        list(GET _artifact_implclass_fields 0 _artifact_implclass_cached_mtime)
                        if(_artifact_implclass_cached_mtime STREQUAL _artifact_implclass_mtime)
                            set(_artifact_implclass_hit TRUE)
                            list(GET _artifact_implclass_fields 1 _artifact_implclass_cached_export)
                            list(GET _artifact_implclass_fields 2 _artifact_implclass_cached_named)
                            list(GET _artifact_implclass_fields 3 _artifact_implclass_cached_import)
                            if(_artifact_implclass_cached_export STREQUAL "1")
                                set(_artifact_has_export TRUE)
                            endif()
                            if(_artifact_implclass_cached_named STREQUAL "1")
                                set(_artifact_has_named TRUE)
                            endif()
                            if(_artifact_implclass_cached_import STREQUAL "1")
                                set(_artifact_has_import TRUE)
                            endif()
                        endif()
                    endif()
                    if(NOT _artifact_implclass_hit)
                        set(_artifact_implclass_cache_dirty ON)
                        file(STRINGS "${_artifact_source}" _artifact_export_module
                            REGEX "^[ \t]*export[ \t]+module[ \t]+")
                        if(_artifact_export_module)
                            set(_artifact_has_export TRUE)
                        endif()
                        if(NOT _artifact_has_export AND
                           NOT _artifact_source MATCHES "[.]cppm$")
                            file(STRINGS "${_artifact_source}"
                                _artifact_named_module_declaration
                                REGEX "^[ \t]*module[ \t]+[A-Za-z_][A-Za-z0-9_.]*[ \t]*;")
                            if(_artifact_named_module_declaration)
                                set(_artifact_has_named TRUE)
                            endif()
                            file(STRINGS "${_artifact_source}"
                                _artifact_module_import_declarations
                                REGEX "^[ \t]*import[ \t]+")
                            if(_artifact_module_import_declarations)
                                set(_artifact_has_import TRUE)
                            endif()
                        endif()
                        set(_artifact_export_flag 0)
                        if(_artifact_has_export)
                            set(_artifact_export_flag 1)
                        endif()
                        set(_artifact_named_flag 0)
                        if(_artifact_has_named)
                            set(_artifact_named_flag 1)
                        endif()
                        set(_artifact_import_flag 0)
                        if(_artifact_has_import)
                            set(_artifact_import_flag 1)
                        endif()
                        list(APPEND _artifact_implclass_cache_new_paths "${_artifact_implclass_key}")
                        list(APPEND _artifact_implclass_cache_new_data "${_artifact_implclass_mtime}|${_artifact_export_flag}|${_artifact_named_flag}|${_artifact_import_flag}")
                    endif()
                    if(NOT _artifact_has_export)
                        if(_artifact_source MATCHES "[.]cppm$")
                            # Keep module-free .cppm implementation files in
                            # this list so compiler-specific extension handling
                            # remains explicit.
                            list(APPEND _artifact_module_implementation_sources
                                "${_artifact_source}")
                        elseif(_artifact_has_named OR _artifact_has_import)
                            list(APPEND _artifact_module_implementation_sources
                                "${_artifact_source}")
                        endif()
                    endif()
                endif()
            endforeach()
        endif()
    endforeach()
    if(_artifact_implclass_cache_dirty)
        set(_artifact_cache_content "set(_artifact_implclass_cache_paths\n")
        foreach(_artifact_cache_path IN LISTS _artifact_implclass_cache_new_paths)
            string(APPEND _artifact_cache_content "    \"${_artifact_cache_path}\"\n")
        endforeach()
        string(APPEND _artifact_cache_content "    )\nset(_artifact_implclass_cache_data\n")
        foreach(_artifact_cache_entry IN LISTS _artifact_implclass_cache_new_data)
            string(APPEND _artifact_cache_content "    \"${_artifact_cache_entry}\"\n")
        endforeach()
        string(APPEND _artifact_cache_content "    )\n")
        file(WRITE "${_artifact_implclass_cache_file}" "${_artifact_cache_content}")
    endif()
    # These sources are registered directly by dedicated targets rather
    # than through ArtifactSources.cmake. Include them explicitly so Clang
    # performs P1689 dependency scanning for their .cpp module declarations
    # and imports.
    list(APPEND _artifact_module_implementation_sources
        "${CMAKE_CURRENT_SOURCE_DIR}/src/AppMainEntry.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphShaderSources.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Render/ArtifactTextGlyphSubmitter.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Worker/FarmWorkerMain.cpp")
    list(REMOVE_DUPLICATES _artifact_module_implementation_sources)
    foreach(_artifact_source IN LISTS
            _artifact_module_implementation_sources)
        if(MSVC AND _artifact_source MATCHES "[.]cppm$")
            set_property(SOURCE "${_artifact_source}" APPEND PROPERTY
                VS_SETTINGS "CompileAs=CompileAsCpp")
        endif()

        if(ARTIFACT_COMPILER_CLANG_GNU)
            # The GNU driver treats .cppm as a module interface by default.
            # .cpp units already use the C++ driver language and only need the
            # P1689 scan that orders their imported primary interface.
            set_source_files_properties("${_artifact_source}" PROPERTIES
                CXX_SCAN_FOR_MODULES ON)
            if(_artifact_source MATCHES "[.]cppm$")
                set_property(SOURCE "${_artifact_source}" APPEND PROPERTY
                    COMPILE_OPTIONS -x c++)
            endif()
        elseif(ARTIFACT_COMPILER_CLANG_CL)
            set_source_files_properties("${_artifact_source}" PROPERTIES
                CXX_SCAN_FOR_MODULES ON)
        endif()
    endforeach()
endif()

# ArtifactWidgets carries a target-level /reference for the explicit std IFC.
# Mirror the identical token on every target defined in this directory so
# consumer module usage hashes match provider BMIs (no compatibility rebuilds).
if(MSVC AND _artifact_std_ifc)
    get_property(_artifact_dir_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_artifact_dir_target IN LISTS _artifact_dir_targets)
        get_target_property(_artifact_dir_target_type ${_artifact_dir_target} TYPE)
        get_target_property(_artifact_dir_target_alias ${_artifact_dir_target} ALIASED_TARGET)
        if(NOT _artifact_dir_target_alias AND
           _artifact_dir_target_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
            target_compile_options(${_artifact_dir_target} PRIVATE
                "/reference;std=${_artifact_std_ifc}")
        endif()
    endforeach()
endif()
if(ARTIFACT_COMPILER_CLANG_CL OR ARTIFACT_COMPILER_CLANG_GNU)
    get_property(_artifact_dir_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_artifact_dir_target IN LISTS _artifact_dir_targets)
        get_target_property(_artifact_dir_target_type ${_artifact_dir_target} TYPE)
        get_target_property(_artifact_dir_target_alias ${_artifact_dir_target} ALIASED_TARGET)
        if(NOT _artifact_dir_target_alias AND
           _artifact_dir_target_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
            target_compile_options(${_artifact_dir_target} PRIVATE
                -mavx2 -mbmi -mpopcnt -mlzcnt -mf16c)
            if(ARTIFACT_COMPILER_CLANG_CL)
                target_compile_options(${_artifact_dir_target} PRIVATE /wd4324)
            endif()
        endif()
    endforeach()
endif()
