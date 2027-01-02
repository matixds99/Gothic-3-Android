# Compiles the GLSL shaders to SPIR-V and embeds them in the program (as Tempest's examples do).
set(HEADER "${CMAKE_CURRENT_BINARY_DIR}/sprv/shader.h")
set(CPP    "${CMAKE_CURRENT_BINARY_DIR}/sprv/shader.cpp")

find_program(GLSLANGVALIDATOR glslangValidator "$ENV{VULKAN_SDK}/bin" "/opt/homebrew/bin")
if(NOT GLSLANGVALIDATOR)
  message(FATAL_ERROR "glslangValidator required")
endif()

set(SPRV "")
foreach(SRC mesh.vert mesh_inst.vert mesh_skin.vert shadow_inst.vert mesh.frag sky.vert sky.frag ui.vert ui.frag shadow.frag water.frag barrier.frag fire.vert fire.frag particle.vert particle.frag thumb.vert thumb.frag bink.vert bink.frag hiz.comp post.vert post.frag post_bloom.frag)
  set(OUT "${CMAKE_CURRENT_BINARY_DIR}/sprv/${SRC}.sprv")
  add_custom_command(
    OUTPUT  ${OUT}
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${SRC}" "${CMAKE_CURRENT_SOURCE_DIR}/common.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/grassbend.glsl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/sprv/"
    COMMAND ${GLSLANGVALIDATOR} -V "${CMAKE_CURRENT_SOURCE_DIR}/${SRC}" -o ${OUT})
  list(APPEND SPRV ${OUT})
endforeach()
# (Fix 1241) mesh.frag without the alpha test (G3_OPAQUE): the parts without a cutoff, the depth tested before the shader
set(OUT "${CMAKE_CURRENT_BINARY_DIR}/sprv/mesh_opaque.frag.sprv")
add_custom_command(
  OUTPUT  ${OUT}
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/mesh.frag" "${CMAKE_CURRENT_SOURCE_DIR}/common.glsl"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/sprv/"
  COMMAND ${GLSLANGVALIDATOR} -V -DG3_OPAQUE "${CMAKE_CURRENT_SOURCE_DIR}/mesh.frag" -o ${OUT})
list(APPEND SPRV ${OUT})
# (Fix 1267) the plants: the depth pre-pass (G3_GRASS_DEPTH) and the colour pass tested Equal (G3_GRASS)
foreach(VAR GRASS GRASS_DEPTH)
  string(TOLOWER ${VAR} LVAR)
  set(OUT "${CMAKE_CURRENT_BINARY_DIR}/sprv/mesh_${LVAR}.frag.sprv")
  add_custom_command(
    OUTPUT  ${OUT}
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/mesh.frag" "${CMAKE_CURRENT_SOURCE_DIR}/common.glsl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/sprv/"
    COMMAND ${GLSLANGVALIDATOR} -V -DG3_${VAR} "${CMAKE_CURRENT_SOURCE_DIR}/mesh.frag" -o ${OUT})
  list(APPEND SPRV ${OUT})
endforeach()
# (Fix 1680) the particles drawn in the pass of the water, over it: tested against the depth of the solid world too
set(OUT "${CMAKE_CURRENT_BINARY_DIR}/sprv/particle_over.frag.sprv")
add_custom_command(
  OUTPUT  ${OUT}
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/particle.frag"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/sprv/"
  COMMAND ${GLSLANGVALIDATOR} -V -DG3_OVER_WATER "${CMAKE_CURRENT_SOURCE_DIR}/particle.frag" -o ${OUT})
list(APPEND SPRV ${OUT})

add_custom_command(
  OUTPUT  ${HEADER} ${CPP}
  DEPENDS ${SPRV} "${CMAKE_CURRENT_SOURCE_DIR}/link_shaders.cmake"
  COMMAND ${CMAKE_COMMAND} -P "${CMAKE_CURRENT_SOURCE_DIR}/link_shaders.cmake"
  WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_library(G3Shaders STATIC ${HEADER} ${CPP})
target_include_directories(G3Shaders PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/sprv")
