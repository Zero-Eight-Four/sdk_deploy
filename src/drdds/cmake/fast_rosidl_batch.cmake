# Intercept ROSIDL codegen custom commands during rosidl_generate_interfaces() so
# all backends execute inside one pre-warmed Python parent + os.fork() pool and
# isolate rosidl_batch.stamp inside its own subdirectory target so Make never
# duplicates its recipe.

set(_DRDDS_MANIFEST_TMP "${CMAKE_CURRENT_BINARY_DIR}/rosidl_batch_manifest.txt.tmp")
set(_DRDDS_MANIFEST_FILE "${CMAKE_CURRENT_BINARY_DIR}/rosidl_batch_manifest.txt")
set(_DRDDS_BATCH_DIR "${CMAKE_CURRENT_BINARY_DIR}/_drdds_batch")
set(_DRDDS_STAMP_FILE "${_DRDDS_BATCH_DIR}/rosidl_batch.stamp")
set(_DRDDS_FWD_HDR "${_DRDDS_BATCH_DIR}/introspection_cpp_fwd.hpp")
set(_DRDDS_BATCH_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/rosidl_batch_generate.py")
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
set_property(GLOBAL PROPERTY DRDDS_BATCH_OUTPUTS "")
set_property(GLOBAL PROPERTY DRDDS_BATCH_ADAPT_CMD "")
set_property(GLOBAL PROPERTY DRDDS_BATCH_DEFERRED_IDLS "")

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

    # Parse long OUTPUT and DEPENDS lists in CMake's native parser. PARSE_ARGV
    # keeps quoted semicolons in command arguments such as --typesupport-impls.
    cmake_parse_arguments(PARSE_ARGV 0 _cmd
      "POST_BUILD;PRE_BUILD;PRE_LINK;VERBATIM;APPEND;USES_TERMINAL;COMMAND_EXPAND_LISTS"
      "MAIN_DEPENDENCY;WORKING_DIRECTORY;COMMENT;DEPFILE;JOB_POOL;TARGET"
      "OUTPUT;COMMAND;ARGS;DEPENDS;BYPRODUCTS;IMPLICIT_DEPENDS")
    set(_outputs "${_cmd_OUTPUT}")
    set(_cwd "${_cmd_WORKING_DIRECTORY}")
    if(NOT _cwd)
      set(_cwd "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
    set(_cmd_tokens "")
    set(_deps "")
    set(_expect_gen_args_file FALSE)
    foreach(_tok IN LISTS _cmd_COMMAND _cmd_ARGS)
      if(_expect_gen_args_file)
        list(APPEND _deps "${_tok}")
        set(_expect_gen_args_file FALSE)
      elseif(_tok STREQUAL "--generator-arguments-file")
        set(_expect_gen_args_file TRUE)
      endif()
      if("${_cmd_tokens}" STREQUAL "")
        set(_cmd_tokens "${_tok}")
      elseif(NOT "${_tok}" STREQUAL "")
        string(APPEND _cmd_tokens "<|>${_tok}")
      endif()
    endforeach()

    if(NOT _outputs OR NOT _deps OR _expect_gen_args_file)
      _add_custom_command(${ARGN})
      return()
    endif()
    list(APPEND _deps ${_cmd_DEPENDS})

    file(APPEND "${_DRDDS_MANIFEST_TMP}" "${_cwd}\t${_cmd_tokens}\n")
    if(_deps)
      set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_DEPS ${_deps})
    endif()

    # The batch target owns these files. Do not attach a duplicate no-op
    # recipe to every generated source in each consuming OBJECT target.
    set_source_files_properties(${_outputs} PROPERTIES GENERATED TRUE)
    set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_OUTPUTS ${_outputs})
  endfunction()
endif()

function(_drdds_write_if_different dst content)
  if(EXISTS "${dst}")
    file(READ "${dst}" _old)
    if("${_old}" STREQUAL "${content}")
      return()
    endif()
  endif()
  get_filename_component(_parent "${dst}" DIRECTORY)
  file(MAKE_DIRECTORY "${_parent}")
  file(WRITE "${dst}" "${content}")
endfunction()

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
    if(NOT "${_dep}" MATCHES "^${PROJECT_BINARY_DIR}/rosidl_(adapter|(generator|typesupport)_[^/]+)/")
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
    set_source_files_properties(${_deferred_idls} PROPERTIES GENERATED TRUE)
    set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_OUTPUTS ${_deferred_idls})
  endif()

  # Generate isolated subdirectory CMakeLists.txt so rosidl_batch.stamp has ONE
  # single owner and recipe across the entire Makefile graph.
  set(_sub_cmake "${_DRDDS_BATCH_DIR}/CMakeLists.txt")
  set_property(GLOBAL APPEND PROPERTY DRDDS_BATCH_OUTPUTS "${_DRDDS_FWD_HDR}")
  get_property(_batch_outputs GLOBAL PROPERTY DRDDS_BATCH_OUTPUTS)
  set(_sub_cmake_content
    "add_custom_command(\n  OUTPUT \"${_DRDDS_STAMP_FILE}\"\n  BYPRODUCTS \${_batch_outputs}\n  COMMAND \"${_py_exe}\" \"${_DRDDS_BATCH_SCRIPT}\" \"${_DRDDS_MANIFEST_FILE}\" --stamp \"${_DRDDS_STAMP_FILE}\" --fwd-hdr \"${_DRDDS_FWD_HDR}\"${_adapt_cli}\n  DEPENDS ${_deps_cmake}\n  COMMENT \"Generating ROSIDL interfaces (pre-warmed batch)\"\n  VERBATIM\n)\nadd_custom_target(${target}__rosidl_batch_codegen\n  DEPENDS \"${_DRDDS_STAMP_FILE}\"\n)\n"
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
endmacro()
