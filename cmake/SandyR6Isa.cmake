# Shared modular ISA (Scalar / AVX 1.0 / AVX2+FMA) & optional Vulkan Compute setup.
# Usage: sandyr6_configure_isa_target(<target> <repo_root>)

set(SANDYR6_ISA_MODE "AUTO" CACHE STRING "ISA build mode: AUTO, SANDYBRIDGE_ONLY, SCALAR_ONLY")
set_property(CACHE SANDYR6_ISA_MODE PROPERTY STRINGS AUTO SANDYBRIDGE_ONLY SCALAR_ONLY)
option(SANDYR6_ENABLE_VULKAN_COMPUTE "Enable dynamic Vulkan Compute GPU offload (libvulkan.so.1 via dlopen)" ON)

function(sandyr6_configure_isa_target TARGET_NAME REPO_ROOT)
    set(CORE_DIR "${REPO_ROOT}/src/core")

    set(BASE_SOURCES
        "${CORE_DIR}/avx_math.hpp"
        "${CORE_DIR}/avx_math.cpp"
        "${CORE_DIR}/mat4_aabb.cpp"
        "${CORE_DIR}/memory_budget.hpp"
        "${CORE_DIR}/memory_budget.cpp"
        "${CORE_DIR}/isa/isa_types.hpp"
        "${CORE_DIR}/isa/isa_dispatch.cpp"
        "${CORE_DIR}/isa/scalar_geom.cpp"
        "${CORE_DIR}/isa/scalar_curves.cpp"
        "${CORE_DIR}/gpu/gpu_compute.hpp"
    )

    set(AVX1_SOURCES
        "${CORE_DIR}/isa/avx1_geom.cpp"
        "${CORE_DIR}/isa/avx1_normals.cpp"
        "${CORE_DIR}/isa/avx1_raycast.cpp"
        "${CORE_DIR}/isa/avx1_curves_exp.cpp"
        "${CORE_DIR}/isa/avx1_curves_mech.cpp"
    )

    set(AVX2_SOURCES
        "${CORE_DIR}/isa/avx2_xform.cpp"
        "${CORE_DIR}/isa/avx2_deform.cpp"
        "${CORE_DIR}/isa/avx2_normals.cpp"
        "${CORE_DIR}/isa/avx2_raycast.cpp"
        "${CORE_DIR}/isa/avx2_curves_exp.cpp"
        "${CORE_DIR}/isa/avx2_curves_mech.cpp"
    )

    set(HAS_AVX1 0)
    set(HAS_AVX2 0)
    if(SANDYR6_ISA_MODE STREQUAL "AUTO")
        set(HAS_AVX1 1)
        set(HAS_AVX2 1)
    elseif(SANDYR6_ISA_MODE STREQUAL "SANDYBRIDGE_ONLY")
        set(HAS_AVX1 1)
    endif()

    target_sources(${TARGET_NAME} PRIVATE ${BASE_SOURCES})
    if(HAS_AVX1)
        target_sources(${TARGET_NAME} PRIVATE ${AVX1_SOURCES})
        set_source_files_properties(${AVX1_SOURCES} PROPERTIES
            COMPILE_OPTIONS "-mavx;-msse4.2;-mpopcnt;-mno-avx2;-mno-fma"
        )
    endif()
    if(HAS_AVX2)
        target_sources(${TARGET_NAME} PRIVATE ${AVX2_SOURCES})
        set_source_files_properties(${AVX2_SOURCES} PROPERTIES
            COMPILE_OPTIONS "-mavx2;-mfma;-mbmi2;-mf16c"
        )
    endif()

    # Baseline x86-64 flags ensure zero accidental AVX/AVX2/FMA leakage outside guarded ISA TUs
    target_compile_options(${TARGET_NAME} PUBLIC
        -march=x86-64
        -msse2
        -mno-avx
        -mno-avx2
        -mno-fma
        -fno-math-errno
    )
    target_compile_definitions(${TARGET_NAME} PUBLIC
        SANDYR6_HAS_AVX1_KERNELS=${HAS_AVX1}
        SANDYR6_HAS_AVX2_KERNELS=${HAS_AVX2}
    )

    # Optional headless Vulkan Compute offload (dlopen libvulkan.so.1; safe fallback if absent)
    set(USE_VULKAN 0)
    if(SANDYR6_ENABLE_VULKAN_COMPUTE)
        find_program(GLSLC_EXECUTABLE glslc)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        find_path(VULKAN_INCLUDE_DIR vulkan/vulkan.h)
        if(GLSLC_EXECUTABLE AND Python3_FOUND AND VULKAN_INCLUDE_DIR)
            set(USE_VULKAN 1)
        endif()
    endif()

    if(USE_VULKAN)
        set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated_spv_${TARGET_NAME}")
        file(MAKE_DIRECTORY "${GEN_DIR}")

        set(SPV_XFORM_HDR "${GEN_DIR}/spv_transform_points.hpp")
        set(SPV_OFFSET_HDR "${GEN_DIR}/spv_offset_normals.hpp")

        add_custom_command(
            OUTPUT "${GEN_DIR}/transform_points.spv" "${SPV_XFORM_HDR}"
            COMMAND "${GLSLC_EXECUTABLE}" -O "${CORE_DIR}/gpu/shaders/transform_points.comp" -o "${GEN_DIR}/transform_points.spv"
            COMMAND "${Python3_EXECUTABLE}" "${REPO_ROOT}/scripts/embed_spv.py" "${GEN_DIR}/transform_points.spv" "${SPV_XFORM_HDR}" transform_points_spv
            DEPENDS "${CORE_DIR}/gpu/shaders/transform_points.comp" "${REPO_ROOT}/scripts/embed_spv.py"
            COMMENT "Compiling SPIR-V shader transform_points.comp"
        )
        add_custom_command(
            OUTPUT "${GEN_DIR}/offset_normals.spv" "${SPV_OFFSET_HDR}"
            COMMAND "${GLSLC_EXECUTABLE}" -O "${CORE_DIR}/gpu/shaders/offset_normals.comp" -o "${GEN_DIR}/offset_normals.spv"
            COMMAND "${Python3_EXECUTABLE}" "${REPO_ROOT}/scripts/embed_spv.py" "${GEN_DIR}/offset_normals.spv" "${SPV_OFFSET_HDR}" offset_normals_spv
            DEPENDS "${CORE_DIR}/gpu/shaders/offset_normals.comp" "${REPO_ROOT}/scripts/embed_spv.py"
            COMMENT "Compiling SPIR-V shader offset_normals.comp"
        )

        target_sources(${TARGET_NAME} PRIVATE
            "${CORE_DIR}/gpu/vk_context.hpp"
            "${CORE_DIR}/gpu/vk_loader.cpp"
            "${CORE_DIR}/gpu/vk_pipeline.cpp"
            "${CORE_DIR}/gpu/vk_compute.cpp"
            "${SPV_XFORM_HDR}"
            "${SPV_OFFSET_HDR}"
        )
        target_include_directories(${TARGET_NAME} PRIVATE "${VULKAN_INCLUDE_DIR}" "${GEN_DIR}")
        target_link_libraries(${TARGET_NAME} PUBLIC ${CMAKE_DL_LIBS})
        target_compile_definitions(${TARGET_NAME} PUBLIC SANDYR6_HAS_VULKAN_COMPUTE=1)
    else()
        target_sources(${TARGET_NAME} PRIVATE "${CORE_DIR}/gpu/gpu_compute_stub.cpp")
        target_compile_definitions(${TARGET_NAME} PUBLIC SANDYR6_HAS_VULKAN_COMPUTE=0)
    endif()
endfunction()
