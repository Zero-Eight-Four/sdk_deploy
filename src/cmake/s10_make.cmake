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
