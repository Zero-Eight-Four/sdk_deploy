# Discover Python3 (Interpreter Development NumPy) in a single python3 -c probe
# (falling back cleanly to FindPython3 if any header/lib check fails) and
# deduplicate repeated find_package(Python3/PythonExtra/PythonInterp/PythonLibs) calls.
macro(_drdds_extract_probe_val text key out_var)
  if("${text}" MATCHES "${key}=([^\r\n]*)")
    set(${out_var} "${CMAKE_MATCH_1}")
  else()
    set(${out_var} "")
  endif()
endmacro()

macro(drdds_find_python_once)
  set_property(GLOBAL PROPERTY DRDDS_PY3_DEDUP_ACTIVE TRUE)

  if(NOT TARGET Python3::Interpreter OR NOT TARGET Python3::Python OR NOT TARGET Python3::Module)
    set(_drdds_py3_cand "")
    if(DEFINED Python3_EXECUTABLE AND EXISTS "${Python3_EXECUTABLE}")
      set(_drdds_py3_cand "${Python3_EXECUTABLE}")
    elseif(DEFINED PYTHON_EXECUTABLE AND EXISTS "${PYTHON_EXECUTABLE}")
      set(_drdds_py3_cand "${PYTHON_EXECUTABLE}")
    else()
      find_program(_drdds_py3_exe NAMES python3)
      if(_drdds_py3_exe AND EXISTS "${_drdds_py3_exe}")
        set(_drdds_py3_cand "${_drdds_py3_exe}")
      endif()
    endif()

    set(_drdds_py_fast_ok FALSE)
    if(_drdds_py3_cand)
      set(_drdds_probe_code
        "import os, sys, sysconfig"
        "v = sys.version_info"
        "inc = sysconfig.get_path('include') or ''"
        "platinc = sysconfig.get_path('platinclude') or ''"
        "libdir = sysconfig.get_config_var('LIBDIR') or ''"
        "multiarch = sysconfig.get_config_var('MULTIARCH') or ''"
        "ldlib = sysconfig.get_config_var('LDLIBRARY') or ''"
        "soabi = sysconfig.get_config_var('SOABI') or ''"
        "ext_suffix = sysconfig.get_config_var('EXT_SUFFIX') or '.so'"
        "lib_path = ''"
        "cands = []"
        "for name in ([ldlib] if ldlib else []) + [f'libpython{v.major}.{v.minor}.so']:"
        "    for d in ([os.path.join(libdir, multiarch)] if multiarch else []) + [libdir]:"
        "        if d and name:"
        "            cands.append(os.path.join(d, name))"
        "for p in cands:"
        "    if os.path.exists(p):"
        "        lib_path = p"
        "        break"
        "np_inc = ''"
        "for _base in [sysconfig.get_path('platlib') or '', sysconfig.get_path('purelib') or ''] + list(sys.path):"
        "    if _base and os.path.isdir(_base):"
        "        for _sub in ('numpy/_core/include', 'numpy/core/include'):"
        "            _cand = os.path.join(_base, _sub)"
        "            if os.path.exists(os.path.join(_cand, 'numpy', 'numpyconfig.h')):"
        "                np_inc = _cand"
        "                break"
        "    if np_inc:"
        "        break"
        "if not np_inc:"
        "    try:"
        "        import numpy"
        "        np_inc = numpy.get_include() or ''"
        "    except Exception:"
        "        pass"
        "prefix = sys.argv[1] if len(sys.argv) > 1 and sys.argv[1] else '/usr/local'"
        "try:"
        "    nproc = len(os.sched_getaffinity(0))"
        "except Exception:"
        "    nproc = os.cpu_count() or 0"
        "py_inst_dir = ''"
        "_pfx_cands = []"
        "for _ev in ('AMENT_PREFIX_PATH', 'CMAKE_PREFIX_PATH'):"
        "    _raw = os.environ.get(_ev, '')"
        "    if _raw:"
        "        _pfx_cands.extend([x for x in _raw.split(os.pathsep) if x])"
        "if len(sys.argv) > 2 and sys.argv[2]:"
        "    _pfx_cands.extend([x for x in sys.argv[2].split(';') if x])"
        "for _p in _pfx_cands:"
        "    _ep = os.path.join(_p, 'share', 'ament_cmake_python', 'cmake', 'ament_cmake_python-extras.cmake')"
        "    if os.path.isfile(_ep):"
        "        try:"
        "            _txt = open(_ep, 'r', encoding='utf-8').read()"
        "            if \"'deb_system' in schemes\" in _txt:"
        "                schemes = sysconfig.get_scheme_names()"
        "                kwargs = {'vars': {'base': prefix}}"
        "                if 'deb_system' in schemes or 'osx_framework_library' in schemes:"
        "                    kwargs['scheme'] = 'posix_prefix'"
        "                elif 'rpm_prefix' in schemes:"
        "                    kwargs['scheme'] = 'rpm_prefix'"
        "                py_inst_dir = os.path.relpath(sysconfig.get_path('purelib', **kwargs), start=prefix).replace(os.sep, '/')"
        "            elif 'get_python_lib' in _txt:"
        "                from distutils.sysconfig import get_python_lib"
        "                py_inst_dir = os.path.relpath(get_python_lib(prefix=prefix), start=prefix).replace(os.sep, '/')"
        "            elif 'sysconfig.get_path' in _txt:"
        "                py_inst_dir = os.path.relpath(sysconfig.get_path('purelib', vars={'base': prefix}), start=prefix).replace(os.sep, '/')"
        "        except Exception:"
        "            py_inst_dir = ''"
        "        break"
        "print(f'EXE={sys.executable}')"
        "print(f'VER={v.major}.{v.minor}.{v.micro}')"
        "print(f'MAJ={v.major}')"
        "print(f'MIN={v.minor}')"
        "print(f'PAT={v.micro}')"
        "print(f'INC={inc}')"
        "print(f'PLATINC={platinc}')"
        "print(f'LIB={lib_path}')"
        "print(f'SOABI={soabi}')"
        "print(f'EXT_SUFFIX={ext_suffix}')"
        "print(f'NP_INC={np_inc}')"
        "print(f'NPROC={nproc}')"
        "print(f'PY_INST_DIR={py_inst_dir}')"
      )
      string(JOIN "\n" _drdds_probe_src ${_drdds_probe_code})
      execute_process(
        COMMAND "${_drdds_py3_cand}" -c "${_drdds_probe_src}" "${CMAKE_INSTALL_PREFIX}" "${CMAKE_PREFIX_PATH}"
        RESULT_VARIABLE _drdds_py_rc
        OUTPUT_VARIABLE _drdds_py_out
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
      )
      if(_drdds_py_rc EQUAL 0)
        _drdds_extract_probe_val("${_drdds_py_out}" "EXE" _py_exe)
        _drdds_extract_probe_val("${_drdds_py_out}" "VER" _py_ver)
        _drdds_extract_probe_val("${_drdds_py_out}" "MAJ" _py_maj)
        _drdds_extract_probe_val("${_drdds_py_out}" "MIN" _py_min)
        _drdds_extract_probe_val("${_drdds_py_out}" "PAT" _py_pat)
        _drdds_extract_probe_val("${_drdds_py_out}" "INC" _py_inc)
        _drdds_extract_probe_val("${_drdds_py_out}" "PLATINC" _py_platinc)
        _drdds_extract_probe_val("${_drdds_py_out}" "LIB" _py_lib)
        _drdds_extract_probe_val("${_drdds_py_out}" "SOABI" _py_soabi)
        _drdds_extract_probe_val("${_drdds_py_out}" "EXT_SUFFIX" _py_ext_suffix)
        _drdds_extract_probe_val("${_drdds_py_out}" "NP_INC" _py_np_inc)
        _drdds_extract_probe_val("${_drdds_py_out}" "NPROC" _py_nproc)
        _drdds_extract_probe_val("${_drdds_py_out}" "PY_INST_DIR" _py_inst_dir)

        if(_py_nproc MATCHES "^[0-9]+$" AND _py_nproc GREATER 0)
          set(_DRDDS_DETECTED_NPROC "${_py_nproc}")
        endif()

        set(_drdds_np_ok TRUE)
        if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.18.0")
          if(NOT _py_np_inc OR NOT EXISTS "${_py_np_inc}/numpy/numpyconfig.h")
            set(_drdds_np_ok FALSE)
          endif()
        endif()

        if(_py_exe AND EXISTS "${_py_exe}"
           AND _py_inc AND EXISTS "${_py_inc}/Python.h"
           AND _py_lib AND EXISTS "${_py_lib}"
           AND _drdds_np_ok)
          set(_drdds_py_fast_ok TRUE)
        endif()
      endif()
    endif()

    if(_drdds_py_fast_ok)
      set(_py_inc_dirs "${_py_inc}")
      if(_py_platinc AND NOT "${_py_platinc}" STREQUAL "${_py_inc}" AND EXISTS "${_py_platinc}")
        list(APPEND _py_inc_dirs "${_py_platinc}")
      endif()

      set(Python3_FOUND TRUE)
      set(Python3_Interpreter_FOUND TRUE)
      set(Python3_Development_FOUND TRUE)
      set(Python3_Development.Module_FOUND TRUE)
      set(Python3_Development.Embed_FOUND TRUE)
      set(Python3_EXECUTABLE "${_py_exe}" CACHE FILEPATH "Python3 interpreter" FORCE)
      set(PYTHON_EXECUTABLE "${_py_exe}" CACHE FILEPATH "Python interpreter" FORCE)
      set(Python3_VERSION "${_py_ver}")
      set(Python3_VERSION_MAJOR "${_py_maj}")
      set(Python3_VERSION_MINOR "${_py_min}")
      set(Python3_VERSION_PATCH "${_py_pat}")
      set(PYTHON_VERSION_STRING "${_py_ver}")
      set(PYTHON_VERSION_MAJOR "${_py_maj}")
      set(PYTHON_VERSION_MINOR "${_py_min}")
      set(PYTHON_VERSION_PATCH "${_py_pat}")
      set(Python3_INCLUDE_DIRS "${_py_inc_dirs}")
      set(Python3_LIBRARIES "${_py_lib}")
      set(Python3_SOABI "${_py_soabi}")
      set(PYTHONINTERP_FOUND TRUE)
      set(PYTHONLIBS_FOUND TRUE)
      set(PYTHON_INCLUDE_DIRS "${_py_inc_dirs}")
      set(PYTHON_INCLUDE_DIR "${_py_inc}")
      set(PYTHON_LIBRARIES "${_py_lib}")
      set(PYTHON_LIBRARY "${_py_lib}")
      set(PYTHON_SOABI "${_py_soabi}" CACHE INTERNAL "PEP-3149 Python SOABI")
      if(NOT DEFINED PYTHON_INSTALL_DIR AND _py_inst_dir)
        set(PYTHON_INSTALL_DIR
          "${_py_inst_dir}"
          CACHE INTERNAL
          "The directory for Python library installation. This needs to be in PYTHONPATH when 'setup.py install' is called.")
      endif()

      set(_py_extra_inc_dirs "${_py_inc_dirs}")
      if(_py_np_inc AND EXISTS "${_py_np_inc}/numpy/numpyconfig.h")
        set(Python3_NumPy_FOUND TRUE)
        set(Python3_NumPy_INCLUDE_DIR "${_py_np_inc}")
        set(Python3_NumPy_INCLUDE_DIRS "${_py_np_inc}")
        if(NOT "${_py_np_inc}" IN_LIST _py_extra_inc_dirs)
          list(APPEND _py_extra_inc_dirs "${_py_np_inc}")
        endif()
      else()
        set(Python3_NumPy_FOUND FALSE)
      endif()

      set(PythonExtra_FOUND TRUE)
      set(PythonExtra_LIBRARIES "${_py_lib}" CACHE INTERNAL "PythonExtra libraries")
      if(DEFINED PythonExtra_INCLUDE_DIRS)
        foreach(_eid ${_py_extra_inc_dirs})
          if(NOT "${_eid}" IN_LIST PythonExtra_INCLUDE_DIRS)
            list(APPEND PythonExtra_INCLUDE_DIRS "${_eid}")
          endif()
        endforeach()
      else()
        set(PythonExtra_INCLUDE_DIRS "${_py_extra_inc_dirs}" CACHE INTERNAL "PythonExtra include directories")
      endif()
      if(_py_soabi)
        set(PythonExtra_EXTENSION_SUFFIX ".${_py_soabi}" CACHE INTERNAL "PythonExtra extension suffix")
      else()
        set(PythonExtra_EXTENSION_SUFFIX "" CACHE INTERNAL "PythonExtra extension suffix")
      endif()
      set(PythonExtra_EXTENSION_EXTENSION ".so" CACHE INTERNAL "PythonExtra extension")
      set(PythonExtra_POSTFIX "")

      if(NOT TARGET Python3::Interpreter)
        add_executable(Python3::Interpreter IMPORTED)
        set_target_properties(Python3::Interpreter PROPERTIES
          IMPORTED_LOCATION "${_py_exe}"
        )
      endif()
      if(NOT TARGET Python3::Module)
        add_library(Python3::Module INTERFACE IMPORTED)
        set_property(TARGET Python3::Module PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${_py_inc_dirs}")
      endif()
      if(NOT TARGET Python3::Python)
        add_library(Python3::Python SHARED IMPORTED)
        set_target_properties(Python3::Python PROPERTIES
          IMPORTED_LOCATION "${_py_lib}"
          IMPORTED_LINK_INTERFACE_LANGUAGES "C"
          INTERFACE_INCLUDE_DIRECTORIES "${_py_inc_dirs}"
        )
      endif()
      if(_py_np_inc AND EXISTS "${_py_np_inc}/numpy/numpyconfig.h" AND NOT TARGET Python3::NumPy)
        add_library(Python3::NumPy INTERFACE IMPORTED)
        set_property(TARGET Python3::NumPy PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${_py_np_inc}")
        set_property(TARGET Python3::NumPy PROPERTY INTERFACE_LINK_LIBRARIES "Python3::Module")
      endif()

      if(NOT COMMAND python3_add_library)
        function(python3_add_library name)
          cmake_parse_arguments(PARSE_ARGV 1 _PY "STATIC;SHARED;MODULE;WITH_SOABI" "USE_SABI" "")
          if(_PY_STATIC)
            set(_type STATIC)
          elseif(_PY_SHARED)
            set(_type SHARED)
          else()
            set(_type MODULE)
          endif()
          add_library(${name} ${_type} ${_PY_UNPARSED_ARGUMENTS})
          if(_type STREQUAL "MODULE")
            if(_PY_USE_SABI)
              target_link_libraries(${name} PRIVATE Python3::Module)
            else()
              target_link_libraries(${name} PRIVATE Python3::Module)
            endif()
            set_property(TARGET ${name} PROPERTY PREFIX "")
            if(_PY_WITH_SOABI AND Python3_SOABI)
              set_property(TARGET ${name} PROPERTY SUFFIX ".${Python3_SOABI}${CMAKE_SHARED_MODULE_SUFFIX}")
            endif()
          else()
            target_link_libraries(${name} PRIVATE Python3::Python)
          endif()
        endfunction()
      endif()
    else()
      find_package(Python3 QUIET COMPONENTS Interpreter Development NumPy)
      if(NOT TARGET Python3::Interpreter OR NOT TARGET Python3::Python)
        find_package(Python3 REQUIRED COMPONENTS Interpreter Development)
      endif()
    endif()
  endif()
  if(DEFINED Python3_EXECUTABLE AND EXISTS "${Python3_EXECUTABLE}" AND NOT DEFINED PYTHON_EXECUTABLE)
    set(PYTHON_EXECUTABLE "${Python3_EXECUTABLE}" CACHE FILEPATH "Python interpreter" FORCE)
  endif()
  if(DEFINED Python3_NumPy_INCLUDE_DIR AND EXISTS "${Python3_NumPy_INCLUDE_DIR}/numpy/numpyconfig.h")
    if(NOT DEFINED PythonExtra_INCLUDE_DIRS)
      set(PythonExtra_INCLUDE_DIRS "${Python3_NumPy_INCLUDE_DIR}")
    elseif(NOT "${Python3_NumPy_INCLUDE_DIR}" IN_LIST PythonExtra_INCLUDE_DIRS)
      list(APPEND PythonExtra_INCLUDE_DIRS "${Python3_NumPy_INCLUDE_DIR}")
    endif()
  endif()
endmacro()

if(NOT COMMAND _find_package)
  macro(find_package pkg)
    get_property(_drdds_py3_dedup GLOBAL PROPERTY DRDDS_PY3_DEDUP_ACTIVE)
    if(_drdds_py3_dedup AND "${pkg}" STREQUAL "Python3"
       AND TARGET Python3::Interpreter AND TARGET Python3::Python AND TARGET Python3::Module
       AND (TARGET Python3::NumPy OR CMAKE_VERSION VERSION_LESS "3.18.0"))
      # Python3 (Interpreter Development NumPy) already populated cleanly upfront.
    elseif(_drdds_py3_dedup AND "${pkg}" STREQUAL "PythonExtra"
           AND PythonExtra_FOUND AND PythonExtra_LIBRARIES)
      # PythonExtra already populated upfront.
    elseif(_drdds_py3_dedup AND "${pkg}" STREQUAL "PythonInterp"
           AND PYTHONINTERP_FOUND AND PYTHON_EXECUTABLE)
      # PythonInterp already populated upfront.
    elseif(_drdds_py3_dedup AND "${pkg}" STREQUAL "PythonLibs"
           AND PYTHONLIBS_FOUND AND PYTHON_LIBRARIES)
      # PythonLibs already populated upfront.
    elseif(_drdds_py3_dedup AND "${pkg}" STREQUAL "fastcdr"
           AND TARGET fastcdr AND fastcdr_FOUND
           AND ("${ARGN}" MATCHES "^((REQUIRED|CONFIG|QUIET)[ \t;]*)*$"
                OR ("${ARGN}" MATCHES "^2(;|$)" AND fastcdr_VERSION_MAJOR EQUAL 2)))
      # fastcdr already populated cleanly upfront.
    elseif(_drdds_py3_dedup AND _${pkg}_CONFIG_INCLUDED AND ${pkg}_FOUND
           AND NOT "${ARGN}" MATCHES "COMPONENTS|OPTIONAL_COMPONENTS")
      # Already configured idempotent ROS/ament package in this scope.
    else()
      _find_package(${pkg} ${ARGN})
    endif()
  endmacro()
endif()

# Ordinary Linux library lists have no debug/optimized/general pairs. Avoid
# ament's two regex rewrites for those, preserving the last occurrence.
function(drdds_install_fast_library_dedup)
  if(COMMAND ament_libraries_deduplicate AND NOT COMMAND _ament_libraries_deduplicate)
    macro(ament_libraries_deduplicate out)
      string(FIND "${ARGN}" "debug" _drdds_dbg)
      string(FIND "${ARGN}" "optimized" _drdds_opt)
      string(FIND "${ARGN}" "general" _drdds_gen)
      if(_drdds_dbg EQUAL -1 AND _drdds_opt EQUAL -1 AND _drdds_gen EQUAL -1)
        set(${out} "${ARGN}")
        list(REVERSE ${out})
        list(REMOVE_DUPLICATES ${out})
        list(REVERSE ${out})
      else()
        _ament_libraries_deduplicate(${out} "${ARGN}")
      endif()
    endmacro()
  endif()
endfunction()

# Install fast CMake-native normalize_path() as soon as ament_cmake is loaded
function(drdds_install_fast_normalize_path)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.20.0")
    macro(normalize_path var path)
      set(_drdds_np_in "${path}")
      if("${_drdds_np_in}" STREQUAL "" OR "${_drdds_np_in}" MATCHES ";")
        message(FATAL_ERROR "normalize_path() the path '${path}' must neither be empty nor contain semicolons")
      endif()
      cmake_path(SET _drdds_np_out NORMALIZE "${_drdds_np_in}")
      if(_drdds_np_out MATCHES "^(.+)/$")
        set(${var} "${CMAKE_MATCH_1}")
      else()
        set(${var} "${_drdds_np_out}")
      endif()
    endmacro()
  elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND COMMAND normalize_path AND NOT COMMAND _normalize_path)
    # Older ament versions collapse paths one component at a time in CMake.
    # For ordinary absolute POSIX paths this is the same lexical operation.
    macro(normalize_path var path)
      if("${path}" MATCHES "^/[a-zA-Z0-9_./+@ -]+$" AND NOT "${path}" MATCHES "^//")
        get_filename_component(_drdds_abs "${path}" ABSOLUTE)
        if(_drdds_abs STREQUAL "/")
          _normalize_path(${var} "${path}")
        else()
          set(${var} "${_drdds_abs}")
        endif()
      else()
        _normalize_path(${var} "${path}")
      endif()
    endmacro()
  endif()
endfunction()

# Install fast ROSIDL macros after ament_cmake / rosidl_cmake are loaded:
# memoized CamelCase->snake_case, memoized rosidl_find_package_idl, and single-write
# rosidl_write_generator_arguments().
function(drdds_install_fast_rosidl_macros)
  drdds_install_fast_normalize_path()

  function(string_camel_case_to_lower_case_underscore str var)
    string(MAKE_C_IDENTIFIER "${str}" _safe_id)
    set(_cache_var "_DRDDS_SNAKE_${_safe_id}")
    if(DEFINED ${_cache_var})
      set(${var} "${${_cache_var}}" PARENT_SCOPE)
      return()
    endif()
    string(REGEX REPLACE "(.)([A-Z][a-z]+)" "\\1_\\2" value "${str}")
    string(REGEX REPLACE "([a-z0-9])([A-Z])" "\\1_\\2" value "${value}")
    string(TOLOWER "${value}" value)
    set(${_cache_var} "${value}" CACHE INTERNAL "")
    set(${var} "${value}" PARENT_SCOPE)
  endfunction()

  if(COMMAND rosidl_find_package_idl)
    function(rosidl_find_package_idl var pkg_name idl_file)
      string(MAKE_C_IDENTIFIER "${pkg_name}_${idl_file}" _safe_key)
      set(_cache_var "_DRDDS_PKGIDL_${_safe_key}")
      if(DEFINED ${_cache_var})
        set("${var}" "${${_cache_var}}" PARENT_SCOPE)
        return()
      endif()
      set(_candidates
        "${${pkg_name}_DATADIR}/${idl_file}"
        "${${pkg_name}_DIR}/../${idl_file}"
      )
      foreach(_try ${_candidates})
        if(EXISTS "${_try}")
          normalize_path(_norm "${_try}")
          set(${_cache_var} "${_norm}" CACHE INTERNAL "")
          set("${var}" "${_norm}" PARENT_SCOPE)
          return()
        endif()
      endforeach()
      message(FATAL_ERROR "Unable to find ${idl_file} in any of ${_candidates} for ${pkg_name}.")
      set("${var}" "-NOTFOUND" PARENT_SCOPE)
    endfunction()
  endif()

  if(COMMAND rosidl_write_generator_arguments)
    function(rosidl_write_generator_arguments output_file)
      set(REQUIRED_ONE_VALUE_KEYWORDS
        "PACKAGE_NAME")
      set(OPTIONAL_ONE_VALUE_KEYWORDS
        "OUTPUT_DIR"
        "TEMPLATE_DIR")

      set(REQUIRED_MULTI_VALUE_KEYWORDS
        "IDL_TUPLES"
        "NON_IDL_TUPLES"
        "ROS_INTERFACE_FILES")
      set(OPTIONAL_MULTI_VALUE_KEYWORDS
        "ROS_INTERFACE_DEPENDENCIES"
        "TARGET_DEPENDENCIES"
        "TYPE_DESCRIPTION_TUPLES"
        "INCLUDE_PATHS"
        "ADDITIONAL_FILES")

      cmake_parse_arguments(
        PARSE_ARGV 1 ARG
        ""
        "${REQUIRED_ONE_VALUE_KEYWORDS};${OPTIONAL_ONE_VALUE_KEYWORDS}"
        "${REQUIRED_MULTI_VALUE_KEYWORDS};${OPTIONAL_MULTI_VALUE_KEYWORDS}")
      if(ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "rosidl_write_generator_arguments() called with unused "
          "arguments: ${ARG_UNPARSED_ARGUMENTS}")
      endif()
      foreach(required_argument ${REQUIRED_ONE_VALUE_KEYWORDS})
        if(NOT ARG_${required_argument})
          message(FATAL_ERROR
            "rosidl_write_generator_arguments() must be invoked with the "
            "${required_argument} argument")
        endif()
      endforeach()
      set(has_a_required_multi_value_argument FALSE)
      foreach(required_argument ${REQUIRED_MULTI_VALUE_KEYWORDS})
        if(ARG_${required_argument})
          set(has_a_required_multi_value_argument TRUE)
        endif()
      endforeach()
      if(NOT has_a_required_multi_value_argument)
        message(FATAL_ERROR
          "rosidl_write_generator_arguments() must be invoked with at least one of "
          "the ${REQUIRED_MULTI_VALUE_KEYWORDS} arguments")
      endif()

      get_filename_component(output_path "${output_file}" PATH)
      file(MAKE_DIRECTORY "${output_path}")

      set(_json "{")
      set(first_element TRUE)

      foreach(one_value_argument ${REQUIRED_ONE_VALUE_KEYWORDS} ${OPTIONAL_ONE_VALUE_KEYWORDS})
        if(ARG_${one_value_argument})
          if(NOT first_element)
            string(APPEND _json ",")
          else()
            set(first_element FALSE)
          endif()
          string(TOLOWER "${one_value_argument}" key)
          string(REPLACE "\\" "\\\\" value "${ARG_${one_value_argument}}")
          string(APPEND _json "\n  \"${key}\": \"${value}\"")
        endif()
      endforeach()

      foreach(multi_value_argument ${REQUIRED_MULTI_VALUE_KEYWORDS} ${OPTIONAL_MULTI_VALUE_KEYWORDS})
        if(ARG_${multi_value_argument})
          set(_vals "${ARG_${multi_value_argument}}")
          list(FILTER _vals EXCLUDE REGEX "^$")
          if(_vals)
            if(NOT first_element)
              string(APPEND _json ",")
            else()
              set(first_element FALSE)
            endif()
            string(TOLOWER "${multi_value_argument}" key)
            string(REPLACE "\\" "\\\\" _esc "${_vals}")
            string(REPLACE ";" "\",\n    \"" _body "${_esc}")
            string(APPEND _json "\n  \"${key}\": [\n    \"${_body}\"\n  ]")
          endif()
        endif()
      endforeach()

      string(APPEND _json "\n}\n")
      file(WRITE "${output_file}" "${_json}")
    endfunction()
  endif()
endfunction()
