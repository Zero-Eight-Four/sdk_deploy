# Keep compiler and linker progress. Skip the extra cmake -E invocation
# for each completed Make target and messages about unchanged installs.
if(NOT DEFINED CMAKE_TARGET_MESSAGES)
  set_property(GLOBAL PROPERTY TARGET_MESSAGES OFF)
endif()
if(NOT DEFINED CMAKE_INSTALL_MESSAGE)
  set(CMAKE_INSTALL_MESSAGE LAZY)
endif()

# On Linux the compiler ID is embedded in the object. Avoid linking this one
# probe twice: CMake's separate ABI probe still compiles and links as usual,
# preserving compiler validation, implicit libraries and multiarch detection.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_GENERATOR STREQUAL "Unix Makefiles"
   AND NOT CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CMAKE_TOOLCHAIN_FILE})
  if(NOT DEFINED CMAKE_C_COMPILER AND NOT DEFINED ENV{CC}
     AND NOT DEFINED CMAKE_C_COMPILER_ID_FLAGS_ALWAYS)
    set(CMAKE_C_COMPILER_ID_FLAGS_ALWAYS -c)
  endif()
  if(NOT DEFINED CMAKE_CXX_COMPILER AND NOT DEFINED ENV{CXX}
     AND NOT DEFINED CMAKE_CXX_COMPILER_ID_FLAGS_ALWAYS)
    set(CMAKE_CXX_COMPILER_ID_FLAGS_ALWAYS -c)
  endif()
endif()

# Avoid resolving every system include to its canonical path in GCC. Leave
# explicit toolchain and configuration-specific choices alone.
function(s10_keep_system_header_paths)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_CONFIGURATION_TYPES)
    return()
  endif()
  string(TOUPPER "${CMAKE_BUILD_TYPE}" _config)
  foreach(_lang IN LISTS ARGN)
    if(CMAKE_${_lang}_COMPILER_ID STREQUAL "GNU" AND
       CMAKE_${_lang}_COMPILER_VERSION VERSION_GREATER_EQUAL "9" AND
       NOT "${CMAKE_${_lang}_FLAGS} ${CMAKE_${_lang}_FLAGS_${_config}}" MATCHES "-f(no-)?canonical-system-headers")
      add_compile_options("$<$<COMPILE_LANGUAGE:${_lang}>:-fno-canonical-system-headers>")
    endif()
  endforeach()
endfunction()

# When colcon has just compiled sibling package drdds with the exact same GNU C++
# compiler and empty base flags, reuse its verified CMakeCXXCompiler.cmake ABI
# probe result on cold configure instead of repeating the same try_compile.
function(s10_reuse_sibling_cxx_abi out_cmake_var)
  set(${out_cmake_var} "" PARENT_SCOPE)
  if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux"
     OR NOT CMAKE_GENERATOR STREQUAL "Unix Makefiles"
     OR CMAKE_TOOLCHAIN_FILE
     OR DEFINED ENV{CMAKE_TOOLCHAIN_FILE}
     OR DEFINED ENV{CXXFLAGS}
     OR CMAKE_CXX_FLAGS)
    return()
  endif()

  set(_dst_cxx "${CMAKE_BINARY_DIR}/CMakeFiles/${CMAKE_VERSION}/CMakeCXXCompiler.cmake")
  if(EXISTS "${_dst_cxx}")
    return()
  endif()

  set(_sib_cxx "${CMAKE_BINARY_DIR}/../drdds/CMakeFiles/${CMAKE_VERSION}/CMakeCXXCompiler.cmake")
  set(_sib_cache "${CMAKE_BINARY_DIR}/../drdds/CMakeCache.txt")
  if(NOT EXISTS "${_sib_cxx}" OR NOT EXISTS "${_sib_cache}")
    return()
  endif()

  file(READ "${_sib_cxx}" _sib_cxx_txt)
  if(NOT _sib_cxx_txt MATCHES "set\\(CMAKE_CXX_ABI_COMPILED TRUE\\)"
     OR NOT _sib_cxx_txt MATCHES "set\\(CMAKE_CXX_COMPILER_WORKS TRUE\\)"
     OR NOT _sib_cxx_txt MATCHES "set\\(CMAKE_CXX_COMPILER_ID \"GNU\"\\)")
    return()
  endif()
  string(REGEX MATCH "set\\(CMAKE_CXX_COMPILER \"([^\"]+)\"\\)" _s10_m "${_sib_cxx_txt}")
  set(_sib_cxx_compiler "${CMAKE_MATCH_1}")
  if(NOT _sib_cxx_compiler OR NOT EXISTS "${_sib_cxx_compiler}")
    return()
  endif()

  file(READ "${_sib_cache}" _sib_cache_txt)
  if(NOT _sib_cache_txt MATCHES "(^|\n)CMAKE_GENERATOR:INTERNAL=Unix Makefiles(\r?\n|$)"
     OR NOT _sib_cache_txt MATCHES "(^|\n)CMAKE_CXX_FLAGS:STRING=\r?\n")
    return()
  endif()

  set(_want_cxx_bin "")
  if(DEFINED CMAKE_CXX_COMPILER AND NOT "${CMAKE_CXX_COMPILER}" STREQUAL "")
    if(IS_ABSOLUTE "${CMAKE_CXX_COMPILER}")
      set(_want_cxx_bin "${CMAKE_CXX_COMPILER}")
    else()
      unset(_s10_tmp_cxx CACHE)
      find_program(_s10_tmp_cxx NAMES "${CMAKE_CXX_COMPILER}")
      set(_want_cxx_bin "${_s10_tmp_cxx}")
      unset(_s10_tmp_cxx)
      unset(_s10_tmp_cxx CACHE)
    endif()
  elseif(DEFINED ENV{CXX} AND NOT "$ENV{CXX}" STREQUAL "")
    if("$ENV{CXX}" MATCHES "[ \t]")
      return()
    endif()
    if(IS_ABSOLUTE "$ENV{CXX}")
      set(_want_cxx_bin "$ENV{CXX}")
    else()
      unset(_s10_tmp_cxx CACHE)
      find_program(_s10_tmp_cxx NAMES "$ENV{CXX}")
      set(_want_cxx_bin "${_s10_tmp_cxx}")
      unset(_s10_tmp_cxx)
      unset(_s10_tmp_cxx CACHE)
    endif()
  else()
    unset(_s10_tmp_cxx CACHE)
    find_program(_s10_tmp_cxx NAMES c++ g++)
    set(_want_cxx_bin "${_s10_tmp_cxx}")
    unset(_s10_tmp_cxx)
    unset(_s10_tmp_cxx CACHE)
  endif()

  if(NOT _want_cxx_bin OR NOT EXISTS "${_want_cxx_bin}")
    return()
  endif()

  get_filename_component(_want_real "${_want_cxx_bin}" REALPATH)
  get_filename_component(_sib_real "${_sib_cxx_compiler}" REALPATH)
  if(NOT _want_real STREQUAL _sib_real)
    return()
  endif()

  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/CMakeFiles/${CMAKE_VERSION}")
  configure_file("${_sib_cxx}" "${_dst_cxx}" COPYONLY)
  set(CMAKE_CXX_COMPILER "${_sib_cxx_compiler}" CACHE FILEPATH "CXX compiler")
  set(${out_cmake_var} "${_dst_cxx}" PARENT_SCOPE)
endfunction()
