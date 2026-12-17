cmake_minimum_required(VERSION 3.5)
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_make.cmake" OPTIONAL)
project(drdds)

if(DEFINED BUILD_PLATFORM)
  set(_drdds_build_platform "${BUILD_PLATFORM}")
endif()

# Keep a separately checked-out ROS package buildable without workspace helpers.
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_linker.cmake" OPTIONAL)
if(COMMAND s10_prefer_fast_linker)
  s10_prefer_fast_linker(SHARED MODULE)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  string(APPEND CMAKE_SHARED_LINKER_FLAGS " -Wl,--hash-style=gnu")
  string(APPEND CMAKE_MODULE_LINKER_FLAGS " -Wl,--hash-style=gnu")
endif()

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

if(COMMAND s10_keep_system_header_paths)
  s10_keep_system_header_paths(C CXX)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_ament_configure.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_rosidl_helpers.cmake")
drdds_find_python_once()

fast_ament_templates_begin()
find_package(ament_cmake REQUIRED)
fast_ament_templates_end()
drdds_install_fast_normalize_path()
drdds_install_fast_library_dedup()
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
elseif(DEFINED _DRDDS_DETECTED_NPROC AND "${_DRDDS_DETECTED_NPROC}" MATCHES "^[0-9]+$" AND _DRDDS_DETECTED_NPROC GREATER 0)
  set(_drdds_jobs "${_DRDDS_DETECTED_NPROC}")
else()
  execute_process(COMMAND nproc OUTPUT_VARIABLE _drdds_nproc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_drdds_nproc MATCHES "^[0-9]+$")
    set(_drdds_jobs "${_drdds_nproc}")
  else()
    cmake_host_system_information(RESULT _drdds_jobs QUERY NUMBER_OF_LOGICAL_CORES)
  endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_cpu_topology.cmake" OPTIONAL)
if(COMMAND s10_detect_big_cores)
  s10_detect_big_cores()
  if(BIG_CORE_COUNT GREATER 0 AND BIG_CORE_COUNT LESS_EQUAL 5)
    # This only changes Unity partitioning, not Make or ROSIDL parallelism.
    set(_drdds_jobs "${BIG_CORE_COUNT}")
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

  string(MAKE_C_IDENTIFIER "${tgt}" _safe_tgt)
  if(NOT DEFINED _DRDDS_NODE_CACHED_${_safe_tgt})
    set(_n_int "")
    set(_n_ext "")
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
              list(APPEND _n_int "${_item}")
            else()
              list(APPEND _n_ext "${_item}")
            endif()
          else()
            list(APPEND _n_ext "${_item}")
          endif()
        endforeach()
      endif()
    endforeach()
    set(_DRDDS_NODE_INT_${_safe_tgt} "${_n_int}" CACHE INTERNAL "")
    set(_DRDDS_NODE_EXT_${_safe_tgt} "${_n_ext}" CACHE INTERNAL "")

    get_target_property(_itype "${tgt}" TYPE)
    if(_itype STREQUAL "INTERFACE_LIBRARY")
      set(_inc_props INTERFACE_INCLUDE_DIRECTORIES)
    else()
      set(_inc_props INTERFACE_INCLUDE_DIRECTORIES INCLUDE_DIRECTORIES)
    endif()
    set(_s_inc "")
    foreach(_iprop ${_inc_props})
      get_target_property(_ivals "${tgt}" ${_iprop})
      if(_ivals)
        list(APPEND _s_inc ${_ivals})
      endif()
    endforeach()
    get_target_property(_s_def "${tgt}" INTERFACE_COMPILE_DEFINITIONS)
    if(NOT _s_def OR _s_def MATCHES "-NOTFOUND$")
      set(_s_def "")
    endif()
    get_target_property(_s_opt "${tgt}" INTERFACE_COMPILE_OPTIONS)
    if(NOT _s_opt OR _s_opt MATCHES "-NOTFOUND$")
      set(_s_opt "")
    endif()
    get_target_property(_s_feat "${tgt}" INTERFACE_COMPILE_FEATURES)
    if(NOT _s_feat OR _s_feat MATCHES "-NOTFOUND$")
      set(_s_feat "")
    endif()
    set(_DRDDS_NODE_INC_${_safe_tgt} "${_s_inc}" CACHE INTERNAL "")
    set(_DRDDS_NODE_DEF_${_safe_tgt} "${_s_def}" CACHE INTERNAL "")
    set(_DRDDS_NODE_OPT_${_safe_tgt} "${_s_opt}" CACHE INTERNAL "")
    set(_DRDDS_NODE_FEAT_${_safe_tgt} "${_s_feat}" CACHE INTERNAL "")
    set(_DRDDS_NODE_CACHED_${_safe_tgt} TRUE CACHE INTERNAL "")
  endif()

  if(_DRDDS_NODE_EXT_${_safe_tgt})
    list(APPEND _ext ${_DRDDS_NODE_EXT_${_safe_tgt}})
  endif()
  foreach(_item ${_DRDDS_NODE_INT_${_safe_tgt}})
    list(FIND _vis "${_item}" _seen_idx)
    if(_seen_idx EQUAL -1)
      list(APPEND _vis "${_item}")
      string(MAKE_C_IDENTIFIER "${_item}" _safe_item)
      _drdds_collect_compile_deps("${_item}" _ext _inc _def _opt _feat _vis)
      if(_DRDDS_NODE_INC_${_safe_item})
        list(APPEND _inc ${_DRDDS_NODE_INC_${_safe_item}})
      endif()
      if(_DRDDS_NODE_DEF_${_safe_item})
        list(APPEND _def ${_DRDDS_NODE_DEF_${_safe_item}})
      endif()
      if(_DRDDS_NODE_OPT_${_safe_item})
        list(APPEND _opt ${_DRDDS_NODE_OPT_${_safe_item}})
      endif()
      if(_DRDDS_NODE_FEAT_${_safe_item})
        list(APPEND _feat ${_DRDDS_NODE_FEAT_${_safe_item}})
      endif()
    endif()
  endforeach()

  set(${ext_var} "${_ext}" PARENT_SCOPE)
  set(${inc_var} "${_inc}" PARENT_SCOPE)
  set(${def_var} "${_def}" PARENT_SCOPE)
  set(${opt_var} "${_opt}" PARENT_SCOPE)
  set(${feat_var} "${_feat}" PARENT_SCOPE)
  set(${visited_var} "${_vis}" PARENT_SCOPE)
endfunction()

function(_drdds_decouple_compile_target tgt enable_unity num_chunks)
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

  set(_saved_sprops "")
  foreach(_sprop
    C_STANDARD CXX_STANDARD
    C_STANDARD_REQUIRED CXX_STANDARD_REQUIRED
    C_EXTENSIONS CXX_EXTENSIONS
    C_VISIBILITY_PRESET CXX_VISIBILITY_PRESET
    VISIBILITY_INLINES_HIDDEN
  )
    get_target_property(_val "${tgt}" ${_sprop})
    if(NOT _val MATCHES "-NOTFOUND$" AND NOT "${_val}" STREQUAL "")
      list(APPEND _saved_sprops "${_sprop}" "${_val}")
    endif()
  endforeach()

  set(_own_incs "")
  set(_own_defs "")
  set(_own_opts "")
  set(_own_feats "")
  get_target_property(_own_incs "${tgt}" INCLUDE_DIRECTORIES)
  if(NOT _own_incs OR _own_incs MATCHES "-NOTFOUND$")
    set(_own_incs "")
  endif()
  get_target_property(_own_defs "${tgt}" COMPILE_DEFINITIONS)
  if(NOT _own_defs OR _own_defs MATCHES "-NOTFOUND$")
    set(_own_defs "")
  endif()
  get_target_property(_own_opts "${tgt}" COMPILE_OPTIONS)
  if(NOT _own_opts OR _own_opts MATCHES "-NOTFOUND$")
    set(_own_opts "")
  endif()
  get_target_property(_own_feats "${tgt}" COMPILE_FEATURES)
  if(NOT _own_feats OR _own_feats MATCHES "-NOTFOUND$")
    set(_own_feats "")
  endif()

  # Preserve DLL export macro cleanly (same as CMake SHARED/MODULE DEFINE_SYMBOL or <tgt>_EXPORTS)
  get_target_property(_def_sym "${tgt}" DEFINE_SYMBOL)
  if(_def_sym AND NOT _def_sym MATCHES "-NOTFOUND$")
    set(_exp_def "${_def_sym}")
  else()
    string(MAKE_C_IDENTIFIER "${tgt}_EXPORTS" _exp_def)
  endif()

  set(_ext_libs "")
  set(_int_incs "")
  set(_int_defs "")
  set(_int_opts "")
  set(_int_feats "")
  set(_visited "${tgt}")
  _drdds_collect_compile_deps("${tgt}" _ext_libs _int_incs _int_defs _int_opts _int_feats _visited)

  set(_all_incs ${_own_incs} ${_int_incs})
  if(_all_incs)
    list(REMOVE_DUPLICATES _all_incs)
  endif()
  set(_all_defs ${_own_defs} "${_exp_def}" ${_int_defs})
  list(REMOVE_DUPLICATES _all_defs)
  set(_all_opts ${_own_opts} ${_int_opts})
  set(_all_feats ${_own_feats} ${_int_feats})
  if(_all_feats)
    list(REMOVE_DUPLICATES _all_feats)
  endif()

  set(_valid_ext_libs "")
  if(_ext_libs)
    list(REMOVE_DUPLICATES _ext_libs)
    foreach(_elib IN LISTS _ext_libs)
      if(TARGET "${_elib}" OR "${_elib}" MATCHES "^-")
        list(APPEND _valid_ext_libs "${_elib}")
      elseif(EXISTS "${_elib}")
        list(APPEND _valid_ext_libs "${_elib}")
      endif()
    endforeach()
  endif()

  set(_comp_srcs "")
  set(_other_srcs "")
  foreach(_s IN LISTS _srcs)
    if("${_s}" MATCHES "\\.(c|cpp|cxx|cc)$")
      list(APPEND _comp_srcs "${_s}")
    else()
      list(APPEND _other_srcs "${_s}")
    endif()
  endforeach()
  list(LENGTH _comp_srcs _comp_len)

  set(_obj_targets "")
  if(enable_unity AND num_chunks GREATER 1 AND _comp_len GREATER_EQUAL num_chunks)
    math(EXPR _base_sz "${_comp_len} / ${num_chunks}")
    math(EXPR _rem "${_comp_len} % ${num_chunks}")
    set(_cursor 0)
    math(EXPR _last_chunk "${num_chunks} - 1")
    foreach(_idx RANGE 0 ${_last_chunk})
      set(_sz ${_base_sz})
      if(_idx LESS _rem)
        math(EXPR _sz "${_base_sz} + 1")
      endif()
      set(_chunk_srcs "")
      if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.15.0")
        list(SUBLIST _comp_srcs ${_cursor} ${_sz} _chunk_srcs)
        math(EXPR _cursor "${_cursor} + ${_sz}")
      else()
        math(EXPR _end_idx "${_cursor} + ${_sz} - 1")
        foreach(_si RANGE ${_cursor} ${_end_idx})
          list(GET _comp_srcs ${_si} _cs)
          list(APPEND _chunk_srcs "${_cs}")
        endforeach()
        math(EXPR _cursor "${_cursor} + ${_sz}")
      endif()
      if(_idx EQUAL 0 AND _other_srcs)
        list(APPEND _chunk_srcs ${_other_srcs})
      endif()
      set(_obj_name "${tgt}_obj_${_idx}")
      add_library("${_obj_name}" OBJECT ${_chunk_srcs})
      list(APPEND _obj_targets "${_obj_name}")
    endforeach()
  else()
    set(_obj_name "${tgt}_obj")
    add_library("${_obj_name}" OBJECT ${_srcs})
    list(APPEND _obj_targets "${_obj_name}")
  endif()

  set(_tgt_objects "")
  foreach(_obj IN LISTS _obj_targets)
    set_target_properties("${_obj}" PROPERTIES POSITION_INDEPENDENT_CODE ON ${_saved_sprops})
    if(S10_TASKSET_PREFIX)
      if(BIG_CORE_COUNT GREATER 0)
        if(tgt MATCHES "^${PROJECT_NAME}__rosidl_typesupport_(introspection_cpp|fastrtps_cpp|fastrtps_c|cpp)$")
          s10_pin_compile("${_obj}")
        endif()
      elseif(S10_ISOLATED_PIN)
        s10_pin_compile("${_obj}")
      endif()
    endif()
    if(_all_incs)
      set_property(TARGET "${_obj}" APPEND PROPERTY INCLUDE_DIRECTORIES ${_all_incs})
    endif()
    if(_all_defs)
      set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_DEFINITIONS ${_all_defs})
    endif()
    if(_all_opts)
      set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_OPTIONS ${_all_opts})
    endif()
    if(_all_feats)
      set_property(TARGET "${_obj}" APPEND PROPERTY COMPILE_FEATURES ${_all_feats})
    endif()
    if(_valid_ext_libs)
      target_link_libraries("${_obj}" PRIVATE ${_valid_ext_libs})
    endif()
    if(TARGET "${PROJECT_NAME}__rosidl_batch_codegen")
      add_dependencies("${_obj}" "${PROJECT_NAME}__rosidl_batch_codegen")
    endif()
    if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options("${_obj}" PRIVATE -w -pipe)
    endif()
    if(_drdds_ggc_flags)
      target_compile_options("${_obj}" PRIVATE ${_drdds_ggc_flags})
    endif()
    if(tgt STREQUAL "${PROJECT_NAME}__rosidl_typesupport_introspection_cpp")
      target_compile_options("${_obj}" PRIVATE -include "${CMAKE_CURRENT_BINARY_DIR}/_drdds_batch/introspection_cpp_fwd.hpp")
    endif()
    if(enable_unity)
      set_target_properties("${_obj}" PROPERTIES
        UNITY_BUILD ON
        UNITY_BUILD_BATCH_SIZE 0
      )
    endif()
    list(APPEND _tgt_objects "$<TARGET_OBJECTS:${_obj}>")
  endforeach()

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

  set_property(TARGET "${tgt}" PROPERTY SOURCES ${_tgt_objects})
  set_target_properties("${tgt}" PROPERTIES UNITY_BUILD OFF)
endfunction()

set(_drdds_ggc_flags "")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND EXISTS "/proc/meminfo")
  file(READ "/proc/meminfo" _drdds_meminfo)
  if(_drdds_meminfo MATCHES "MemTotal:[ \t]+([0-9]+)[ \t]+kB")
    set(_drdds_mem_kb "${CMAKE_MATCH_1}")
    if(_drdds_mem_kb GREATER_EQUAL 7000000)
      set(_drdds_ggc_flags "--param=ggc-min-expand=100" "--param=ggc-min-heapsize=131072")
    endif()
  endif()
endif()

foreach(_ct ${_drdds_all_compiled_targets})
  if(TARGET ${_ct})
    set(_use_unity FALSE)
    list(FIND _drdds_unity_targets "${_ct}" _uidx)
    if(NOT _uidx EQUAL -1)
      set(_use_unity TRUE)
    endif()
    set(_nchunks 1)
    if(_drdds_jobs GREATER_EQUAL 6)
      if(_ct STREQUAL "${PROJECT_NAME}__rosidl_generator_c"
         OR _ct STREQUAL "${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp"
         OR _ct STREQUAL "${PROJECT_NAME}__rosidl_typesupport_introspection_cpp"
         OR _ct STREQUAL "${PROJECT_NAME}__rosidl_typesupport_fastrtps_c")
        set(_nchunks 2)
      endif()
    endif()
    _drdds_decouple_compile_target("${_ct}" ${_use_unity} ${_nchunks})
  endif()
endforeach()

# Schedule ONLY top heavy OBJECT TUs first via LPT so critical-path TUs occupy big cores at +0ms
foreach(_lpt_tgt IN ITEMS
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj_0
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj_1
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj_2
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj_3
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_cpp_obj
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp_obj_0
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp_obj_1
  ${PROJECT_NAME}__rosidl_typesupport_introspection_cpp_obj
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c_obj_0
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c_obj_1
  ${PROJECT_NAME}__rosidl_typesupport_fastrtps_c_obj
  ${PROJECT_NAME}__rosidl_generator_py_obj
  ${PROJECT_NAME}__rosidl_typesupport_cpp_obj
  ${PROJECT_NAME}__python_obj
  ${PROJECT_NAME}__rosidl_generator_c_obj_0
  ${PROJECT_NAME}__rosidl_generator_c_obj_1
  ${PROJECT_NAME}__rosidl_generator_c_obj_2
  ${PROJECT_NAME}__rosidl_generator_c_obj
)
  if(TARGET ${_lpt_tgt})
    add_dependencies(${PROJECT_NAME}__lpt_first ${_lpt_tgt})
  endif()
endforeach()

ament_export_dependencies(rosidl_default_runtime)
ament_package()
set_property(GLOBAL PROPERTY DRDDS_PY3_DEDUP_ACTIVE FALSE)
