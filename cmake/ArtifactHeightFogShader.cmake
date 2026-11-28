set(_height_fog_entry "${CMAKE_CURRENT_LIST_DIR}/../shaders/Compute/HeightFogDeviceDepthCS.hlsl")
set(_height_fog_math "${CMAKE_CURRENT_LIST_DIR}/../../ArtifactCore/include/Graphics/Shader/HLSL/Fog/HeightFogMath.hlsli")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_height_fog_entry}" "${_height_fog_math}")
file(READ "${_height_fog_entry}" _height_fog_source)
file(READ "${_height_fog_math}" _height_fog_shared)
set(_height_fog_include "#include \"../../../ArtifactCore/include/Graphics/Shader/HLSL/Fog/HeightFogMath.hlsli\"")
string(FIND "${_height_fog_source}" "${_height_fog_include}" _height_fog_include_at)
if(_height_fog_include_at LESS 0)
    message(FATAL_ERROR "Height fog shader is missing its shared math include")
endif()
string(REPLACE "${_height_fog_include}" "${_height_fog_shared}" ARTIFACT_HEIGHT_FOG_SHADER_SOURCE "${_height_fog_source}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/ArtifactHeightFogShader.hpp.in"
               "${CMAKE_CURRENT_BINARY_DIR}/generated/ArtifactHeightFogShader.hpp" @ONLY)
add_library(ArtifactHeightFogShader INTERFACE)
target_include_directories(ArtifactHeightFogShader INTERFACE "${CMAKE_CURRENT_BINARY_DIR}/generated")

set(_local_fog_entry "${CMAKE_CURRENT_LIST_DIR}/../shaders/Compute/LocalFogCS.hlsl")
set(_fog_core_dir "${CMAKE_CURRENT_LIST_DIR}/../../ArtifactCore/include/Graphics/Shader/HLSL/Fog")
set(_local_fog_math "${_fog_core_dir}/LocalFogIntegration.hlsli")
set(_local_fog_shadow "${_fog_core_dir}/FogShadowVisibility.hlsli")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_local_fog_entry}" "${_local_fog_math}" "${_local_fog_shadow}")
file(READ "${_local_fog_entry}" _local_fog_source)
file(READ "${_local_fog_math}" _local_fog_shared)
file(READ "${_local_fog_shadow}" _local_fog_visibility)
string(REPLACE "#include \"FogShadowVisibility.hlsli\"" "${_local_fog_visibility}"
       _local_fog_expanded "${_local_fog_shared}")
string(REPLACE "#include \"../../../ArtifactCore/include/Graphics/Shader/HLSL/Fog/LocalFogIntegration.hlsli\""
       "${_local_fog_expanded}" ARTIFACT_LOCAL_FOG_SHADER_SOURCE "${_local_fog_source}")
if(ARTIFACT_LOCAL_FOG_SHADER_SOURCE STREQUAL _local_fog_source OR
   _local_fog_expanded STREQUAL _local_fog_shared)
    message(FATAL_ERROR "Local fog shader is missing a shared include")
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/ArtifactLocalFogShader.hpp.in"
               "${CMAKE_CURRENT_BINARY_DIR}/generated/ArtifactLocalFogShader.hpp" @ONLY)
