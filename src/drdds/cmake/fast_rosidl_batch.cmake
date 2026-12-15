# Intercept ROSIDL codegen custom commands during rosidl_generate_interfaces() so
# all backends execute inside one pre-warmed Python parent + os.fork() pool,
# isolate rosidl_batch.stamp inside its own subdirectory target so Make never
# duplicates its recipe, and wrap ament_cmake_python phony targets cleanly.

set(_DRDDS_MANIFEST_TMP "${CMAKE_CURRENT_BINARY_DIR}/rosidl_batch_manifest.txt.tmp")
set(_DRDDS_MANIFEST_FILE "${CMAKE_CURRENT_BINARY_DIR}/rosidl_batch_manifest.txt")
set(_DRDDS_BATCH_DIR "${CMAKE_CURRENT_BINARY_DIR}/_drdds_batch")
set(_DRDDS_STAMP_FILE "${_DRDDS_BATCH_DIR}/rosidl_batch.stamp")
set(_DRDDS_FWD_HDR "${_DRDDS_BATCH_DIR}/introspection_cpp_fwd.hpp")
set(_DRDDS_BATCH_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/rosidl_batch_generate.py")
set(_DRDDS_EGG_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/drdds_fast_egg_info.py")
if(DEFINED Python3_EXECUTABLE AND Python3_EXECUTABLE)
  set(_DRDDS_PY_EXE "${Python3_EXECUTABLE}")
elseif(DEFINED PYTHON_EXECUTABLE AND PYTHON_EXECUTABLE)
  set(_DRDDS_PY_EXE "${PYTHON_EXECUTABLE}")
elseif(TARGET Python3::Interpreter)
  get_target_property(_DRDDS_PY_EXE Python3::Interpreter IMPORTED_LOCATION)
else()
  set(_DRDDS_PY_EXE "python3")
endif()

file(MAKE_DIRECTORY "${_DRDDS_BATCH_DIR}")
if(NOT EXISTS "${_DRDDS_FWD_HDR}")
  file(WRITE "${_DRDDS_FWD_HDR}" "#pragma once\n")
endif()
file(WRITE "${_DRDDS_MANIFEST_TMP}" "")
set_property(GLOBAL PROPERTY DRDDS_BATCH_ACTIVE TRUE)
set_property(GLOBAL PROPERTY DRDDS_BATCH_DEPS "")
set_property(GLOBAL PROPERTY DRDDS_BATCH_ADAPT_CMD "")
set_property(GLOBAL PROPERTY DRDDS_BATCH_DEFERRED_IDLS "")
set_property(GLOBAL PROPERTY DRDDS_PY_PKG_SRC_DIR "")
set_property(GLOBAL PROPERTY DRDDS_PY_PKG_DEST "")
set_property(GLOBAL PROPERTY DRDDS_PY_NEED_PRECOMPILE FALSE)
set_property(GLOBAL PROPERTY DRDDS_PY_PRECOMPILE_FILE "")

# Fallback only if drdds_find_python_once() was not invoked beforehand
if(NOT TARGET Python3::Interpreter)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
endif()

if(NOT COMMAND _add_custom_command)
  function(add_custom_command)
    get_property(_active GLOBAL PROPERTY DRDDS_BATCH_ACTIVE)
    if(NOT _active OR ARGC EQUAL 0)
      _add_custom_command(${ARGN})
      return()
    endif()

    list(FIND ARGV "--generator-arguments-file" _gaf_pos)
    if(_gaf_pos EQUAL -1)
      _add_custom_command(${ARGN})
      return()
    endif()

    set(_keywords
      OUTPUT COMMAND ARGS MAIN_DEPENDENCY DEPENDS BYPRODUCTS IMPLICIT_DEPENDS
      WORKING_DIRECTORY COMMENT DEPFILE JOB_POOL TARGET POST_BUILD PRE_BUILD
      PRE_LINK VERBATIM APPEND USES_TERMINAL COMMAND_EXPAND_LISTS)

    set(_mode "")
    set(_outputs "")
    set(_cmd_tokens "")
    set(_deps "")
    set(_cwd "${CMAKE_CURRENT_BINARY_DIR}")
    set(_has_gen_args FALSE)
    set(_expect_gen_args_file FALSE)

    math(EXPR _last_idx "${ARGC} - 1")
    foreach(_i RANGE 0 ${_last_idx})
      set(_tok "${ARGV${_i}}")
      if(_tok IN_LIST _keywords)
        set(_expect_gen_args_file FALSE)
        if(_tok STREQUAL "COMMAND" OR _tok STREQUAL "ARGS" OR _tok STREQUAL "OUTPUT"
           OR _tok STREQUAL "DEPENDS" OR _tok STREQUAL "WORKING_DIRECTORY")
          set(_mode "${_tok}")
        else()
          set(_mode "OTHER")
        endif()
      else()
        if(_mode STREQUAL "OUTPUT")
          list(APPEND _outputs "${_tok}")
        elseif(_mode STREQUAL "COMMAND" OR _mode STREQUAL "ARGS")
          if(_expect_gen_args_file)
            set(_expect_gen_args_file FALSE)
            list(APPEND _deps "${_tok}")
          elseif(_tok STREQUAL "--generator-arguments-file")
            set(_has_gen_args TRUE)
            set(_expect_gen_args_file TRUE)
          endif()
          if("${_cmd_tokens}" STREQUAL "")
            set(_cmd_tokens "${_tok}")
          elseif(NOT "${_tok}" STREQUAL "")
            set(_cmd_tokens "${_cmd_tokens}<|>${_tok}")
          endif()
        elseif(_mode STREQUAL "DEPENDS")
          list(APPEND _deps "${_tok}")
        elseif(_mode STREQUAL "WORKING_DIRECTORY")
          set(_cwd "${_tok}")
        endif()
      endif()
    endforeach()

    if(NOT _outputs OR NOT _has_gen_args)
      _add_custom_command(${ARGN})
      return()
    endif()

    file(APPEND "${_DRDDS_MANIFEST_TMP}" "${_cwd}\t${_cmd_tokens}\n")
    if(_deps)
      set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_DEPS ${_deps})
    endif()

    _add_custom_command(
      OUTPUT ${_outputs}
      COMMAND true
      DEPENDS "${_DRDDS_STAMP_FILE}"
      COMMENT ""
    )
  endfunction()
endif()

if(NOT COMMAND _rosidl_adapt_interfaces)
  function(rosidl_adapt_interfaces idl_var arguments_file)
    get_property(_active GLOBAL PROPERTY DRDDS_BATCH_ACTIVE)
    if(NOT _active OR NOT EXISTS "${arguments_file}")
      _rosidl_adapt_interfaces(${idl_var} ${arguments_file} ${ARGN})
      return()
    endif()

    cmake_parse_arguments(ARG "" "TARGET" "" ${ARGN})
    if(ARG_UNPARSED_ARGUMENTS OR NOT ARG_TARGET)
      _rosidl_adapt_interfaces(${idl_var} ${arguments_file} ${ARGN})
      return()
    endif()

    file(READ "${arguments_file}" _args_json)
    string(REGEX MATCHALL "\"([^\"\r\n]+:[^\"\r\n]+\\.(msg|srv))\"" _raw_matches "${_args_json}")
    if(NOT _raw_matches)
      _rosidl_adapt_interfaces(${idl_var} ${arguments_file} ${ARGN})
      return()
    endif()

    set(_adapt_base "${CMAKE_CURRENT_BINARY_DIR}/rosidl_adapter")
    set(_adapt_out_dir "${_adapt_base}/${PROJECT_NAME}")
    set(_idl_output "${_adapt_base}/${ARG_TARGET}.idls")
    file(MAKE_DIRECTORY "${_adapt_base}")

    set(_out_tuples "")
    set(_out_idls "")
    set(_idls_txt "")
    set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_DEPS "${arguments_file}")

    foreach(_m IN LISTS _raw_matches)
      string(REGEX REPLACE "^\"(.*)\"$" "\\1" _tp "${_m}")
      if("${_tp}" MATCHES "^(.*):([^:]+)$")
        set(_src_base "${CMAKE_MATCH_1}")
        set(_src_rel "${CMAKE_MATCH_2}")
        set(_abs_src "${_src_base}/${_src_rel}")
        if(NOT EXISTS "${_abs_src}")
          _rosidl_adapt_interfaces(${idl_var} ${arguments_file} ${ARGN})
          return()
        endif()
        set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_DEPS "${_abs_src}")
        string(REGEX REPLACE "\\.(msg|srv)$" ".idl" _rel_idl "${_src_rel}")
        set(_tup "${_adapt_out_dir}:${_rel_idl}")
        set(_abs_idl "${_adapt_out_dir}/${_rel_idl}")
        if(NOT EXISTS "${_abs_idl}")
          get_filename_component(_abs_idl_dir "${_abs_idl}" DIRECTORY)
          file(MAKE_DIRECTORY "${_abs_idl_dir}")
          file(WRITE "${_abs_idl}" "")
        endif()
        list(APPEND _out_tuples "${_tup}")
        list(APPEND _out_idls "${_abs_idl}")
        set(_idls_txt "${_idls_txt}${_tup}\n")
      else()
        _rosidl_adapt_interfaces(${idl_var} ${arguments_file} ${ARGN})
        return()
      endif()
    endforeach()

    _drdds_write_if_different("${_idl_output}" "${_idls_txt}")
    set_property(GLOBAL PROPERTY DRDDS_BATCH_ADAPT_CMD "${PROJECT_NAME};${arguments_file};${_adapt_out_dir};${_idl_output}")
    set_property(GLOBAL PROPERTY DRDDS_BATCH_DEFERRED_IDLS "${_out_idls}")
    set(${idl_var} ${_out_tuples} PARENT_SCOPE)
  endfunction()
endif()

if(NOT COMMAND _add_custom_target)
  function(add_custom_target name)
    get_property(_active GLOBAL PROPERTY DRDDS_BATCH_ACTIVE)
    if(NOT _active OR AMENT_CMAKE_SYMLINK_INSTALL)
      _add_custom_target(${name} ${ARGN})
      return()
    endif()

    if(name STREQUAL "ament_cmake_python_copy_${PROJECT_NAME}")
      cmake_parse_arguments(_CT "ALL" "WORKING_DIRECTORY;COMMENT" "COMMAND;DEPENDS;BYPRODUCTS;SOURCES" ${ARGN})
      if(_CT_COMMAND)
        set(_copy_stamp "${PROJECT_BINARY_DIR}/ament_cmake_python/${PROJECT_NAME}.copy.stamp")
        _add_custom_command(
          OUTPUT "${_copy_stamp}"
          COMMAND ${_CT_COMMAND}
          COMMAND "${CMAKE_COMMAND}" -E touch "${_copy_stamp}"
          DEPENDS "${_DRDDS_STAMP_FILE}"
          VERBATIM
        )
        _add_custom_target(${name} DEPENDS "${_copy_stamp}")
        return()
      endif()
    elseif(name STREQUAL "ament_cmake_python_build_${PROJECT_NAME}_egg")
      cmake_parse_arguments(_CT "ALL" "WORKING_DIRECTORY;COMMENT" "COMMAND;DEPENDS;BYPRODUCTS;SOURCES" ${ARGN})
      if(_CT_COMMAND AND _CT_WORKING_DIRECTORY)
        set(_copy_stamp "${PROJECT_BINARY_DIR}/ament_cmake_python/${PROJECT_NAME}.copy.stamp")
        set(_pkg_info "${_CT_WORKING_DIRECTORY}/${PROJECT_NAME}.egg-info/PKG-INFO")
        set(_py_gen_dir "${PROJECT_BINARY_DIR}/rosidl_generator_py/${PROJECT_NAME}")
        string(REGEX REPLACE "/+$" "" _cfg_prefix "${CMAKE_INSTALL_PREFIX}")
        if(_DRDDS_PY_EXE AND EXISTS "${_DRDDS_EGG_SCRIPT}")
          if(PYTHON_INSTALL_DIR)
            set(_egg_cmd
              "${_DRDDS_PY_EXE}" "${_DRDDS_EGG_SCRIPT}"
              --src-dir "${_CT_WORKING_DIRECTORY}" --pkg "${PROJECT_NAME}"
              --py-src-dir "${_py_gen_dir}"
              --install-py-dir "${_cfg_prefix}/${PYTHON_INSTALL_DIR}/${PROJECT_NAME}"
            )
          else()
            set(_egg_cmd "${_DRDDS_PY_EXE}" "${_DRDDS_EGG_SCRIPT}" --src-dir "${_CT_WORKING_DIRECTORY}" --pkg "${PROJECT_NAME}")
          endif()
        else()
          set(_egg_cmd ${_CT_COMMAND})
        endif()
        _add_custom_command(
          OUTPUT "${_pkg_info}"
          COMMAND ${_egg_cmd}
          WORKING_DIRECTORY "${_CT_WORKING_DIRECTORY}"
          DEPENDS "${_copy_stamp}" ament_cmake_python_copy_${PROJECT_NAME}
          VERBATIM
        )
        _add_custom_target(${name} ALL DEPENDS "${_pkg_info}")
        return()
      endif()
    endif()

    _add_custom_target(${name} ${ARGN})
  endfunction()
endif()

if(NOT COMMAND _install)
  function(install)
    get_property(_active GLOBAL PROPERTY DRDDS_BATCH_ACTIVE)
    if(NOT _active OR AMENT_CMAKE_SYMLINK_INSTALL OR ARGC LESS 2)
      _install(${ARGN})
      return()
    endif()

    set(_py_gen_dir "${PROJECT_BINARY_DIR}/rosidl_generator_py/${PROJECT_NAME}")
    string(REGEX REPLACE "/+$" "" _cfg_prefix "${CMAKE_INSTALL_PREFIX}")

    if(ARGV0 STREQUAL "DIRECTORY" AND ARGV1 MATCHES "^${_py_gen_dir}/?$")
      set(_cleaned_args "")
      set(_dest_dir "")
      set(_stripped_pyc_exclude FALSE)
      set(_skip_until -1)
      math(EXPR _last_i "${ARGC} - 1")
      foreach(_i RANGE 0 ${_last_i})
        if(_i LESS_EQUAL _skip_until)
          continue()
        endif()
        set(_tok "${ARGV${_i}}")
        if(_tok STREQUAL "DESTINATION")
          math(EXPR _nxt "${_i} + 1")
          if(_nxt LESS_EQUAL _last_i)
            set(_dest_dir "${ARGV${_nxt}}")
          endif()
        elseif(_tok STREQUAL "PATTERN")
          math(EXPR _n1 "${_i} + 1")
          math(EXPR _n2 "${_i} + 2")
          if(_n2 LESS_EQUAL _last_i)
            set(_pat "${ARGV${_n1}}")
            set(_act "${ARGV${_n2}}")
            if((_pat STREQUAL "*.pyc" OR _pat STREQUAL "__pycache__") AND _act STREQUAL "EXCLUDE")
              set(_stripped_pyc_exclude TRUE)
              set(_skip_until ${_n2})
              continue()
            endif()
          endif()
        endif()
        list(APPEND _cleaned_args "${_tok}")
      endforeach()
      if(_stripped_pyc_exclude AND _dest_dir)
        set_property(GLOBAL PROPERTY DRDDS_PY_PKG_SRC_DIR "${_py_gen_dir}")
        set_property(GLOBAL PROPERTY DRDDS_PY_PKG_DEST "${_dest_dir}")
        _install(${_cleaned_args})
        return()
      endif()
    elseif(ARGV0 STREQUAL "CODE" AND ARGV1 MATCHES "compileall" AND ARGV1 MATCHES "/${PROJECT_NAME}")
      get_property(_cap_dest GLOBAL PROPERTY DRDDS_PY_PKG_DEST)
      if(_cap_dest AND _DRDDS_PY_EXE AND EXISTS "${_DRDDS_EGG_SCRIPT}")
        set_property(GLOBAL PROPERTY DRDDS_PY_NEED_PRECOMPILE TRUE)
        _install(CODE
          "if(NOT EXISTS \"\${CMAKE_INSTALL_PREFIX}/${_cap_dest}/__pycache__\" OR NOT \"\${CMAKE_INSTALL_PREFIX}\" STREQUAL \"${_cfg_prefix}\")\n  execute_process(\n    COMMAND \"${_DRDDS_PY_EXE}\" \"-m\" \"compileall\" \"\${CMAKE_INSTALL_PREFIX}/${_cap_dest}\"\n  )\nendif()"
        )
        return()
      elseif(PYTHON_INSTALL_DIR AND _DRDDS_PY_EXE AND EXISTS "${_DRDDS_EGG_SCRIPT}"
             AND ARGV1 MATCHES "${PYTHON_INSTALL_DIR}/${PROJECT_NAME}/__init__\\.py")
        # ROS 2 Foxy ament_python_install_module(__init__.py) compileall fast path
        set(_foxy_dest "${PYTHON_INSTALL_DIR}/${PROJECT_NAME}")
        set_property(GLOBAL PROPERTY DRDDS_PY_PKG_SRC_DIR "${_py_gen_dir}")
        set_property(GLOBAL PROPERTY DRDDS_PY_PKG_DEST "${_foxy_dest}")
        set_property(GLOBAL PROPERTY DRDDS_PY_NEED_PRECOMPILE TRUE)
        set_property(GLOBAL PROPERTY DRDDS_PY_PRECOMPILE_FILE "__init__.py")
        _install(DIRECTORY "${_py_gen_dir}/__pycache__" DESTINATION "${_foxy_dest}" OPTIONAL)
        _install(CODE
          "if(NOT EXISTS \"\${CMAKE_INSTALL_PREFIX}/${_foxy_dest}/__pycache__\" OR NOT \"\${CMAKE_INSTALL_PREFIX}\" STREQUAL \"${_cfg_prefix}\")\n  execute_process(\n    COMMAND \"${_DRDDS_PY_EXE}\" \"-m\" \"compileall\" \"\${CMAKE_INSTALL_PREFIX}/${_foxy_dest}/__init__.py\"\n  )\nendif()"
        )
        return()
      endif()
    endif()

    _install(${ARGN})
  endfunction()
endif()

function(_drdds_write_if_different dst content)
  set(_need_write TRUE)
  if(EXISTS "${dst}")
    file(READ "${dst}" _old_content)
    if("${_old_content}" STREQUAL "${content}")
      set(_need_write FALSE)
    endif()
  endif()
  if(_need_write)
    file(WRITE "${dst}" "${content}")
  endif()
endfunction()

macro(drdds_finalize_rosidl_batch target)
  set_property(GLOBAL PROPERTY DRDDS_BATCH_ACTIVE FALSE)

  file(READ "${_DRDDS_MANIFEST_TMP}" _manifest_new)
  file(REMOVE "${_DRDDS_MANIFEST_TMP}")
  _drdds_write_if_different("${_DRDDS_MANIFEST_FILE}" "${_manifest_new}")

  get_property(_raw_deps_in GLOBAL PROPERTY DRDDS_BATCH_DEPS)
  if(_raw_deps_in)
    list(REMOVE_DUPLICATES _raw_deps_in)
  endif()
  set(_raw_deps "")
  foreach(_dep IN LISTS _raw_deps_in)
    if(NOT "${_dep}" MATCHES "^${PROJECT_BINARY_DIR}/rosidl_(adapter|generator|typesupport)_[^/]+/")
      if(EXISTS "${_dep}" AND NOT IS_DIRECTORY "${_dep}")
        list(APPEND _raw_deps "${_dep}")
      endif()
    endif()
  endforeach()
  list(APPEND _raw_deps "${_DRDDS_MANIFEST_FILE}" "${_DRDDS_BATCH_SCRIPT}")

  set(_py_exe "${Python3_EXECUTABLE}")
  if(NOT _py_exe AND PYTHON_EXECUTABLE)
    set(_py_exe "${PYTHON_EXECUTABLE}")
  endif()
  if(NOT _py_exe)
    set(_py_exe "python3")
  endif()

  set(_deps_cmake "")
  foreach(_d ${_raw_deps})
    set(_deps_cmake "${_deps_cmake} \"${_d}\"")
  endforeach()

  get_property(_adapt_cmd GLOBAL PROPERTY DRDDS_BATCH_ADAPT_CMD)
  set(_adapt_cli "")
  if(_adapt_cmd)
    list(LENGTH _adapt_cmd _adapt_len)
    if(_adapt_len EQUAL 4)
      list(GET _adapt_cmd 0 _a_pkg)
      list(GET _adapt_cmd 1 _a_args)
      list(GET _adapt_cmd 2 _a_outdir)
      list(GET _adapt_cmd 3 _a_outfile)
      set(_adapt_cli " --adapt-pkg \"${_a_pkg}\" --adapt-args \"${_a_args}\" --adapt-out-dir \"${_a_outdir}\" --adapt-out-file \"${_a_outfile}\"")
    endif()
  endif()

  get_property(_deferred_idls GLOBAL PROPERTY DRDDS_BATCH_DEFERRED_IDLS)
  if(_deferred_idls)
    _add_custom_command(
      OUTPUT ${_deferred_idls}
      COMMAND true
      DEPENDS "${_DRDDS_STAMP_FILE}"
      COMMENT ""
    )
  endif()

  # Generate isolated subdirectory CMakeLists.txt so rosidl_batch.stamp has ONE
  # single owner and recipe across the entire Makefile graph.
  set(_sub_cmake "${_DRDDS_BATCH_DIR}/CMakeLists.txt")
  set(_sub_cmake_content
    "add_custom_command(\n  OUTPUT \"${_DRDDS_STAMP_FILE}\"\n  COMMAND \"${_py_exe}\" \"${_DRDDS_BATCH_SCRIPT}\" \"${_DRDDS_MANIFEST_FILE}\" --stamp \"${_DRDDS_STAMP_FILE}\" --fwd-hdr \"${_DRDDS_FWD_HDR}\"${_adapt_cli}\n  DEPENDS ${_deps_cmake}\n  COMMENT \"Generating ROSIDL interfaces (pre-warmed batch)\"\n  VERBATIM\n)\nadd_custom_target(${target}__rosidl_batch_codegen\n  DEPENDS \"${_DRDDS_STAMP_FILE}\"\n)\n"
  )
  _drdds_write_if_different("${_sub_cmake}" "${_sub_cmake_content}")
  add_subdirectory("${_DRDDS_BATCH_DIR}" _drdds_batch)

  set(_drdds_possible_targets
    ${target}
    ${target}__rosidl_generator_type_description
    ${target}__rosidl_generator_c
    ${target}__cpp
    ${target}__rosidl_typesupport_c
    ${target}__rosidl_typesupport_cpp
    ${target}__rosidl_typesupport_fastrtps_c
    ${target}__rosidl_typesupport_fastrtps_cpp
    ${target}__rosidl_typesupport_introspection_c
    ${target}__rosidl_typesupport_introspection_cpp
    ${target}__rosidl_generator_py
    ${target}__py
    ${target}__rs
    ${target}_s__rosidl_typesupport_c
    ${target}_s__rosidl_typesupport_fastrtps_c
    ${target}_s__rosidl_typesupport_introspection_c
    ${target}__rosidl_typesupport_c__pyext
    ${target}__rosidl_typesupport_fastrtps_c__pyext
    ${target}__rosidl_typesupport_introspection_c__pyext
    ament_cmake_python_copy_${PROJECT_NAME}
  )
  foreach(_t ${_drdds_possible_targets})
    if(TARGET ${_t})
      add_dependencies(${_t} ${target}__rosidl_batch_codegen)
    endif()
  endforeach()

  get_property(_need_pyc GLOBAL PROPERTY DRDDS_PY_NEED_PRECOMPILE)
  if(_need_pyc AND NOT AMENT_CMAKE_SYMLINK_INSTALL
     AND NOT TARGET ament_cmake_python_build_${PROJECT_NAME}_egg
     AND _DRDDS_PY_EXE AND EXISTS "${_DRDDS_EGG_SCRIPT}")
    get_property(_pyc_src GLOBAL PROPERTY DRDDS_PY_PKG_SRC_DIR)
    get_property(_pyc_dest GLOBAL PROPERTY DRDDS_PY_PKG_DEST)
    get_property(_pyc_file GLOBAL PROPERTY DRDDS_PY_PRECOMPILE_FILE)
    if(_pyc_src AND _pyc_dest)
      string(REGEX REPLACE "/+$" "" _cfg_prefix "${CMAKE_INSTALL_PREFIX}")
      set(_pyc_stamp "${_DRDDS_BATCH_DIR}/${target}_py_bytecode.stamp")
      set(_pyc_cmd
        "${_DRDDS_PY_EXE}" "${_DRDDS_EGG_SCRIPT}"
        --only-pyc
        --py-src-dir "${_pyc_src}"
        --install-py-dir "${_cfg_prefix}/${_pyc_dest}"
      )
      if(_pyc_file)
        list(APPEND _pyc_cmd --pyc-file "${_pyc_file}")
      endif()
      _add_custom_command(
        OUTPUT "${_pyc_stamp}"
        COMMAND ${_pyc_cmd}
        COMMAND "${CMAKE_COMMAND}" -E touch "${_pyc_stamp}"
        DEPENDS "${_DRDDS_STAMP_FILE}"
        VERBATIM
      )
      _add_custom_target(${target}__py_bytecode ALL DEPENDS "${_pyc_stamp}")
      add_dependencies(${target}__py_bytecode ${target}__rosidl_batch_codegen)
    endif()
  endif()
endmacro()
