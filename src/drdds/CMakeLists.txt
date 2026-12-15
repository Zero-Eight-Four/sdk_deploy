cmake_minimum_required(VERSION 3.5)
project(drdds)

# Default to C99
if(NOT CMAKE_C_STANDARD)
  set(CMAKE_C_STANDARD 99)
endif()

# Default to C++14
if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 14)
endif()

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-w -pipe)
endif()

if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.19.0")
  set(CMAKE_OPTIMIZE_DEPENDENCIES ON)
endif()

if(POLICY CMP0148)
  cmake_policy(SET CMP0148 OLD)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_rosidl_helpers.cmake")
drdds_find_python_once()

find_package(ament_cmake REQUIRED)
find_package(rosidl_default_generators REQUIRED)
find_package(geometry_msgs REQUIRED)
find_package(std_msgs REQUIRED)
find_package(sensor_msgs REQUIRED)

drdds_install_fast_rosidl_macros()

file(GLOB_RECURSE MSG_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/msg" "msg/*.msg")
list(SORT MSG_FILES)
list(TRANSFORM MSG_FILES PREPEND "msg/")

file(GLOB_RECURSE SRV_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/srv" "srv/*.srv")
list(SORT SRV_FILES)
list(TRANSFORM SRV_FILES PREPEND "srv/")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_rosidl_batch.cmake")

rosidl_generate_interfaces(${PROJECT_NAME}
  ${MSG_FILES}
  ${SRV_FILES}
  DEPENDENCIES geometry_msgs std_msgs sensor_msgs
)

drdds_finalize_rosidl_batch(${PROJECT_NAME})

# Enable 1-TU Unity Build per ROSIDL target: since the 10+ drdds targets compile in parallel
# under CMAKE_OPTIMIZE_DEPENDENCIES ON, keeping BATCH_SIZE 0 minimizes redundant FastCDR/IDL header parses.
set(_drdds_unity_targets
  ${PROJECT_NAME}__rosidl_generator_c
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp
  ${PROJECT_NAME}__rosidl_typesupport_introspection_c
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp
  ${PROJECT_NAME}__rosidl_typesupport_c
  ${PROJECT_NAME}__rosidl_typesupport_cpp
  ${PROJECT_NAME}__rosidl_generator_py
  ${PROJECT_NAME}__python
)

foreach(_ut ${_drdds_unity_targets})
  if(TARGET ${_ut})
    set_target_properties(${_ut} PROPERTIES
      UNITY_BUILD ON
      UNITY_BUILD_BATCH_SIZE 0
    )
    if(_ut STREQUAL "${PROJECT_NAME}__rosidl_typesupport_introspection_cpp")
      target_compile_options(${_ut} PRIVATE -include "${CMAKE_CURRENT_BINARY_DIR}/_drdds_batch/introspection_cpp_fwd.hpp")
    endif()
  endif()
endforeach()

# Ensure every compiled target (including Jazzy _s / Humble __pyext)
# skips warning passes on generated IDL code and depends cleanly on batch codegen
set(_drdds_all_compiled_targets
  ${_drdds_unity_targets}
  ${PROJECT_NAME}_s__rosidl_typesupport_c
  ${PROJECT_NAME}_s__rosidl_typesupport_fastrtps_c
  ${PROJECT_NAME}_s__rosidl_typesupport_introspection_c
  ${PROJECT_NAME}__rosidl_typesupport_c__pyext
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c__pyext
  ${PROJECT_NAME}__rosidl_typesupport_introspection_c__pyext
)
foreach(_ct ${_drdds_all_compiled_targets})
  if(TARGET ${_ct})
    if(TARGET ${PROJECT_NAME}__rosidl_batch_codegen)
      add_dependencies(${_ct} ${PROJECT_NAME}__rosidl_batch_codegen)
    endif()
    if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${_ct} PRIVATE -w -pipe)
    endif()
  endif()
endforeach()

ament_export_dependencies(rosidl_default_runtime)
ament_package()
set_property(GLOBAL PROPERTY DRDDS_PY3_DEDUP_ACTIVE FALSE)
