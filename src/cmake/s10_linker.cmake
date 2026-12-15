# Probe the active GCC driver, never a host linker from a cross build.
function(s10_prefer_fast_linker)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_LINKER_TYPE
     OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
     OR NOT CMAKE_CXX_LIBRARY_ARCHITECTURE
     OR (CMAKE_C_COMPILER_LOADED AND
         (NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR
          NOT CMAKE_C_LIBRARY_ARCHITECTURE STREQUAL CMAKE_CXX_LIBRARY_ARCHITECTURE)))
    return()
  endif()
  foreach(_kind IN LISTS ARGN)
    if("${CMAKE_${_kind}_LINKER_FLAGS} ${CMAKE_CXX_FLAGS} ${CMAKE_C_FLAGS}" MATCHES "-fuse-ld=|--version-script")
      return()
    endif()
  endforeach()

  set(_triple "${CMAKE_CXX_LIBRARY_ARCHITECTURE}")
  if(BUILD_PLATFORM STREQUAL "arm" AND NOT _triple MATCHES "^aarch64-")
    return()
  endif()
  set(_native FALSE)
  if(NOT CMAKE_CROSSCOMPILING AND _triple MATCHES "^${CMAKE_HOST_SYSTEM_PROCESSOR}-")
    set(_native TRUE)
  endif()

  foreach(_name lld gold)
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" "-print-prog-name=ld.${_name}"
      RESULT_VARIABLE _status OUTPUT_VARIABLE _ld OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT _status EQUAL 0)
      continue()
    endif()
    # Native Ubuntu GCC prints a bare name for tools resolved by collect2 via PATH.
    if(_native AND _ld STREQUAL "ld.${_name}")
      find_program(_s10_ld_path NAMES "${_ld}" PATHS ENV PATH NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
      set(_ld "${_s10_ld_path}")
      unset(_s10_ld_path CACHE)
    endif()
    if(NOT IS_ABSOLUTE "${_ld}" OR NOT EXISTS "${_ld}" OR IS_DIRECTORY "${_ld}")
      continue()
    endif()
    if(NOT _native)
      get_filename_component(_resolved "${_ld}" REALPATH)
      if(NOT _resolved MATCHES "/${_triple}(/bin/|-)")
        continue()
      endif()
    endif()

    set(_flags " -fuse-ld=${_name}")
    if(_name STREQUAL "gold" AND "SHARED" IN_LIST ARGN)
      # Gold exports these synthetic symbols by default. Keep the bfd ABI.
      set(_map "${CMAKE_CURRENT_BINARY_DIR}/s10_gold.map")
      file(GENERATE OUTPUT "${_map}" CONTENT "{ local: __bss_start; _edata; _end; };\n")
      string(APPEND _flags " -Wl,--version-script=\"${_map}\"")
    endif()
    foreach(_kind IN LISTS ARGN)
      set(CMAKE_${_kind}_LINKER_FLAGS "${CMAKE_${_kind}_LINKER_FLAGS}${_flags}" PARENT_SCOPE)
    endforeach()
    return()
  endforeach()
endfunction()
