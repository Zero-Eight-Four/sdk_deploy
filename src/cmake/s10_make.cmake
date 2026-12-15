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
