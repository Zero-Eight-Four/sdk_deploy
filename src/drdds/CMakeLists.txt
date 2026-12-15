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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_ament_configure.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_rosidl_helpers.cmake")
drdds_find_python_once()

fast_ament_templates_begin()
find_package(ament_cmake REQUIRED)
fast_ament_templates_end()
fast_ament_package_xml()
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

# Register LPT anchor target BEFORE rosidl_generate_interfaces() so Make schedules heaviest *_obj TUs first
add_custom_target(${PROJECT_NAME}__lpt_first ALL)

rosidl_generate_interfaces(${PROJECT_NAME}
  ${MSG_FILES}
  ${SRV_FILES}
  DEPENDENCIES geometry_msgs std_msgs sensor_msgs
)

drdds_finalize_rosidl_batch(${PROJECT_NAME})

# Detect parallel build jobs cleanly (for RK3588 8-core vs 4-core adaptive batching)
set(_drdds_jobs 0)
if(DEFINED ENV{CMAKE_BUILD_PARALLEL_LEVEL} AND "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}" MATCHES "^[0-9]+$")
  set(_drdds_jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
elseif(DEFINED ENV{MAKEFLAGS} AND "$ENV{MAKEFLAGS}" MATCHES "-j ?([0-9]+)")
  set(_drdds_jobs "${CMAKE_MATCH_1}")
else()
  execute_process(COMMAND nproc OUTPUT_VARIABLE _drdds_nproc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_drdds_nproc MATCHES "^[0-9]+$")
    set(_drdds_jobs "${_drdds_nproc}")
  else()
    cmake_host_system_information(RESULT _drdds_jobs QUERY NUMBER_OF_LOGICAL_CORES)
  endif()
endif()

set(_drdds_unity_targets
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c
  ${PROJECT_NAME}__rosidl_typesupport_cpp
  ${PROJECT_NAME}__rosidl_generator_py
  ${PROJECT_NAME}__python
  ${PROJECT_NAME}__rosidl_generator_c
  ${PROJECT_NAME}__rosidl_typesupport_introspection_c
  ${PROJECT_NAME}__rosidl_typesupport_c
)

set(_drdds_all_compiled_targets
  ${_drdds_unity_targets}
  ${PROJECT_NAME}_s__rosidl_typesupport_c
  ${PROJECT_NAME}_s__rosidl_typesupport_fastrtps_c
  ${PROJECT_NAME}_s__rosidl_typesupport_introspection_c
  ${PROJECT_NAME}__rosidl_typesupport_c__pyext
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c__pyext
  ${PROJECT_NAME}__rosidl_typesupport_introspection_c__pyext
)

function(_drdds_collect_compile_deps tgt ext_var inc_var def_var opt_var feat_var visited_var)
  set(_ext "${${ext_var}}")
  set(_inc "${${inc_var}}")
  set(_def "${${def_var}}")
  set(_opt "${${opt_var}}")
  set(_feat "${${feat_var}}")
  set(_vis "${${visited_var}}")

  get_target_property(_tgt_type "${tgt}" TYPE)
  if(_tgt_type STREQUAL "INTERFACE_LIBRARY")
    set(_link_props INTERFACE_LINK_LIBRARIES)
  else()
    set(_link_props LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
  endif()

  foreach(_prop ${_link_props})
    get_target_property(_ll "${tgt}" ${_prop})
    if(_ll)
      foreach(_item ${_ll})
        if("${_item}" STREQUAL "")
          continue()
        endif()
        if(TARGET "${_item}")
          get_target_property(_imp "${_item}" IMPORTED)
          get_target_property(_alias "${_item}" ALIASED_TARGET)
          if(NOT _imp AND NOT _alias AND "${_item}" MATCHES "^${PROJECT_NAME}(_s)?__")
            list(FIND _vis "${_item}" _seen_idx)
            if(_seen_idx EQUAL -1)
              list(APPEND _vis "${_item}")
              get_target_property(_itype "${_item}" TYPE)
              if(_itype STREQUAL "INTERFACE_LIBRARY")
                set(_inc_props INTERFACE_INCLUDE_DIRECTORIES)
              else()
                set(_inc_props INTERFACE_INCLUDE_DIRECTORIES INCLUDE_DIRECTORIES)
              endif()
              foreach(_iprop ${_inc_props})
                get_target_property(_ivals "${_item}" ${_iprop})
                if(_ivals)
                  list(APPEND _inc ${_ivals})
                endif()
              endforeach()
              get_target_property(_dvals "${_item}" INTERFACE_COMPILE_DEFINITIONS)
              if(_dvals)
                list(APPEND _def ${_dvals})
              endif()
              get_target_property(_ovals "${_item}" INTERFACE_COMPILE_OPTIONS)
              if(_ovals)
                list(APPEND _opt ${_ovals})
              endif()
              get_target_property(_fvals "${_item}" INTERFACE_COMPILE_FEATURES)
              if(_fvals)
                list(APPEND _feat ${_fvals})
              endif()
              _drdds_collect_compile_deps("${_item}" _ext _inc _def _opt _feat _vis)
            endif()
          else()
            list(APPEND _ext "${_item}")
          endif()
        else()
          list(APPEND _ext "${_item}")
        endif()
      endforeach()
    endif()
  endforeach()

  set(${ext_var} "${_ext}" PARENT_SCOPE)
  set(${inc_var} "${_inc}" PARENT_SCOPE)
  set(${def_var} "${_def}" PARENT_SCOPE)
  set(${opt_var} "${_opt}" PARENT_SCOPE)
  set(${feat_var} "${_feat}" PARENT_SCOPE)
  set(${visited_var} "${_vis}" PARENT_SCOPE)
endfunction()

function(_drdds_decouple_compile_target tgt enable_unity batch_size)
  if(NOT TARGET "${tgt}")
    return()
  endif()
  get_target_property(_type "${tgt}" TYPE)
  if(NOT _type STREQUAL "SHARED_LIBRARY" AND NOT _type STREQUAL "MODULE_LIBRARY")
    return()
  endif()
  get_target_property(_srcs "${tgt}" SOURCES)
  if(NOT _srcs OR "${_srcs}" MATCHES "TARGET_OBJECTS:")
    return()
  endif()

  set(_obj "${tgt}_obj")
  add_library("${_obj}" OBJECT ${_srcs})
  set_target_properties("${_obj}" PROPERTIES POSITION_INDEPENDENT_CODE ON)

  foreach(_sprop
    C_STANDARD CXX_STANDARD
    C_STANDARD_REQUIRED CXX_STANDARD_REQUIRED
    C_EXTENSIONS CXX_EXTENSIONS
    C_VISIBILITY_PRESET CXX_VISIBILITY_PRESET
    VISIBILITY_INLINES_HIDDEN
  )
    get_target_property(_val "${tgt}" ${_sprop})
    if(NOT _val MATCHES "-NOTFOUND$" AND NOT "${_val}" STREQUAL "")
      set_target_properties("${_obj}" PROPERTIES ${_sprop} "${_val}")
    endif()
  endforeach()

  foreach(_lprop INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES)
    get_target_property(_vals "${tgt}" ${_lprop})
    if(_vals)
      set_property(TARGET "${_obj}" APPEND PROPERTY ${_lprop} ${_vals})
    endif()
  endforeach()

  # Preserve DLL export macro cleanly (same as CMake SHARED/MODULE DEFINE_SYMBOL or <tgt>_EXPORTS)
  get_target_property(_def_sym "${tgt}" DEFINE_SYMBOL)
  if(_def_sym AND NOT _def_sym MATCHES "-NOTFOUND$")
    target_compile_definitions("${_obj}" PRIVATE "${_def_sym}")
  else()
    string(MAKE_C_IDENTIFIER "${tgt}_EXPORTS" _fallback_exp)
    target_compile_definitions("${_obj}" PRIVATE "${_fallback_exp}")
  endif()

  set(_ext_libs "")
  set(_int_incs "")
  set(_int_defs "")
  set(_int_opts "")
  set(_int_feats "")
  set(_visited "${tgt}")
  _drdds_collect_compile_deps("${tgt}" _ext_libs _int_incs _int_defs _int_opts _int_feats _visited)

  if(_int_incs)
    list(REMOVE_DUPLICATES _int_incs)
    set_property(TARGET "${_obj}" APPEND PROPERTY INCLUDE_DIRECTORIES ${_int_incs})
  endif()
  if(_int_defs)
    list(REMOVE_DUPLICATES _int_defs)
    set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_DEFINITIONS ${_int_defs})
  endif()
  if(_int_opts)
    set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_OPTIONS ${_int_opts})
  endif()
  if(_int_feats)
    list(REMOVE_DUPLICATES _int_feats)
    set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_FEATURES ${_int_feats})
  endif()
  if(_ext_libs)
    list(REMOVE_DUPLICATES _ext_libs)
    foreach(_elib ${_ext_libs})
      if(TARGET "${_elib}" OR "${_elib}" MATCHES "^-")
        target_link_libraries("${_obj}" PRIVATE "${_elib}")
      elseif(EXISTS "${_elib}")
        target_link_libraries("${_obj}" PRIVATE "${_elib}")
      endif()
    endforeach()
  endif()

  if(TARGET "${PROJECT_NAME}__rosidl_batch_codegen")
    add_dependencies("${_obj}" "${PROJECT_NAME}__rosidl_batch_codegen")
  endif()
  if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options("${_obj}" PRIVATE -w -pipe)
  endif()
  if(tgt STREQUAL "${PROJECT_NAME}__rosidl_typesupport_introspection_cpp")
    target_compile_options("${_obj}" PRIVATE -include "${CMAKE_CURRENT_BINARY_DIR}/_drdds_batch/introspection_cpp_fwd.hpp")
  endif()
  if(enable_unity)
    set_target_properties("${_obj}" PROPERTIES
      UNITY_BUILD ON
      UNITY_BUILD_BATCH_SIZE ${batch_size}
    )
  endif()

  get_target_property(_existing_lang "${tgt}" LINKER_LANGUAGE)
  if(NOT _existing_lang OR _existing_lang MATCHES "-NOTFOUND$")
    if("${_srcs}" MATCHES "\\.(cpp|cxx|cc)(;|$)"
       OR "${_ext_libs}" MATCHES "cpp|fastcdr"
       OR "${tgt}" MATCHES "(cpp|typesupport_c|typesupport_fastrtps_c)$")
      set_target_properties("${tgt}" PROPERTIES LINKER_LANGUAGE CXX)
    else()
      set_target_properties("${tgt}" PROPERTIES LINKER_LANGUAGE C)
    endif()
  endif()

  set_property(TARGET "${tgt}" PROPERTY SOURCES "$<TARGET_OBJECTS:${_obj}>")
  set_target_properties("${tgt}" PROPERTIES UNITY_BUILD OFF)
endfunction()

# Compute dynamic batch sizes from actual compiled source count so dynamic .msg add/remove stays balanced
function(_drdds_compute_batch_size tgt num_chunks out_var)
  set(${out_var} 0 PARENT_SCOPE)
  if(NOT TARGET "${tgt}" OR num_chunks LESS_EQUAL 1)
    return()
  endif()
  get_target_property(_srcs "${tgt}" SOURCES)
  set(_c_cnt 0)
  if(_srcs)
    foreach(_s ${_srcs})
      if("${_s}" MATCHES "\\.(c|cpp|cxx|cc)$")
        math(EXPR _c_cnt "${_c_cnt} + 1")
      endif()
    endforeach()
  endif()
  if(_c_cnt GREATER 1)
    math(EXPR _bsz "(${_c_cnt} + ${num_chunks} - 1) / ${num_chunks}")
    set(${out_var} ${_bsz} PARENT_SCOPE)
  endif()
endfunction()

foreach(_ct ${_drdds_all_compiled_targets})
  if(TARGET ${_ct})
    set(_use_unity FALSE)
    list(FIND _drdds_unity_targets "${_ct}" _uidx)
    if(NOT _uidx EQUAL -1)
      set(_use_unity TRUE)
    endif()
    set(_bsz 0)
    if(_drdds_jobs GREATER_EQUAL 6)
      if(_ct STREQUAL "${PROJECT_NAME}__rosidl_generator_c")
        _drdds_compute_batch_size("${_ct}" 3 _bsz)
      elseif(_ct STREQUAL "${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp"
             OR _ct STREQUAL "${PROJECT_NAME}__rosidl_typesupport_fastrtps_c")
        _drdds_compute_batch_size("${_ct}" 2 _bsz)
      endif()
    endif()
    _drdds_decouple_compile_target("${_ct}" ${_use_unity} ${_bsz})
  endif()
endforeach()

# Schedule heaviest compile object units first via LPT so critical-path TUs start at +0ms
foreach(_lpt_tgt IN ITEMS
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp_obj
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c_obj
  ${PROJECT_NAME}__rosidl_typesupport_cpp_obj
  ${PROJECT_NAME}__rosidl_generator_py_obj
  ${PROJECT_NAME}__python_obj
  ${PROJECT_NAME}__rosidl_generator_c_obj
  ${PROJECT_NAME}__rosidl_typesupport_introspection_c_obj
  ${PROJECT_NAME}__rosidl_typesupport_c_obj
)
  if(TARGET ${_lpt_tgt})
    add_dependencies(${PROJECT_NAME}__lpt_first ${_lpt_tgt})
  endif()
endforeach()

ament_export_dependencies(rosidl_default_runtime)
ament_package()
set_property(GLOBAL PROPERTY DRDDS_PY3_DEDUP_ACTIVE FALSE)
