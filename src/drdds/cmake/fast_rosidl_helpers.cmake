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
      )
      string(JOIN "\n" _drdds_probe_src ${_drdds_probe_code})
      execute_process(
        COMMAND "${_drdds_py3_cand}" -c "${_drdds_probe_src}" "${CMAKE_INSTALL_PREFIX}"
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
      elseif(_drdds_py3_dedup AND _${pkg}_CONFIG_INCLUDED AND ${pkg}_FOUND
             AND NOT "${ARGN}" MATCHES "COMPONENTS|OPTIONAL_COMPONENTS")
        # Already configured idempotent ROS/ament package in this scope.
      else()
        _find_package(${pkg} ${ARGN})
      endif()
    endmacro()
  endif()
endmacro()

# Install fast CMake-native path normalization & memoized CamelCase->snake_case
# after ament_cmake / rosidl_cmake are loaded.
macro(drdds_install_fast_rosidl_macros)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.20.0")
    macro(normalize_path var path)
      set(_drdds_np_in "${path}")
      if("${_drdds_np_in}" STREQUAL "" OR "${_drdds_np_in}" MATCHES ";")
        message(FATAL_ERROR "normalize_path() the path '${path}' must neither be empty nor contain semicolons")
      endif()
      cmake_path(SET _drdds_np_tmp "${_drdds_np_in}")
      cmake_path(NORMAL_PATH _drdds_np_tmp OUTPUT_VARIABLE ${var})
    endmacro()
  endif()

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
endmacro()
