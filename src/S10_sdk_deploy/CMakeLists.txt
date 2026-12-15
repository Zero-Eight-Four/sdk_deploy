cmake_minimum_required(VERSION 3.10)
if(POLICY CMP0087)
  cmake_policy(SET CMP0087 NEW)
endif()

# Configure target platform before project() for cross-compiler settings
set(BUILD_PLATFORM "x86" CACHE STRING "Target platform (x86 or arm)")
if(BUILD_PLATFORM STREQUAL "arm")
  set(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
  set(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
endif()

project(s10_sdk_deploy LANGUAGES CXX)

# 设置C++标准
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 默认构建类型
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# 警告忽略和编译选项
add_definitions(-w)
add_compile_options(-fPIC -pipe)

# 预先注入 Python3::Interpreter 导入目标，避免 ament_cmake_core 重复执行 FindPython3.cmake
find_program(Python3_EXECUTABLE NAMES python3)
if(Python3_EXECUTABLE AND NOT TARGET Python3::Interpreter)
  set(PYTHON_EXECUTABLE "${Python3_EXECUTABLE}" CACHE FILEPATH "" FORCE)
  set(Python3_FOUND TRUE)
  set(Python3_Interpreter_FOUND TRUE)
  set(PYTHONINTERP_FOUND TRUE)
  add_executable(Python3::Interpreter IMPORTED)
  set_target_properties(Python3::Interpreter PROPERTIES IMPORTED_LOCATION "${Python3_EXECUTABLE}")
endif()

set_property(GLOBAL PROPERTY _S10_PY3_DEDUP_ACTIVE TRUE)
if(NOT COMMAND _find_package)
  macro(find_package pkg)
    get_property(_s10_py3_dedup GLOBAL PROPERTY _S10_PY3_DEDUP_ACTIVE)
    if(_s10_py3_dedup AND ("${pkg}" STREQUAL "Python3" OR "${pkg}" STREQUAL "PythonInterp")
       AND TARGET Python3::Interpreter AND PYTHONINTERP_FOUND AND PYTHON_EXECUTABLE)
      # Python3::Interpreter already populated upfront.
    else()
      _find_package(${pkg} ${ARGN})
    endif()
  endmacro()
endif()

# 查找轻量化 C 运行时依赖（替代重型 rclcpp 模板头文件；rcutils/rmw/rosidl_runtime_c 由 rcl 传递导出）
find_package(ament_cmake REQUIRED)
find_package(rcl REQUIRED)
find_package(std_msgs REQUIRED)
find_package(drdds REQUIRED)

set(THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

include_directories(
  include/types
  include/utils
  interface/robot
  interface/user_command
  interface/network
  state_machine
  run_policy
  ${THIRD_PARTY}/eigen/
  ${THIRD_PARTY}/gamepad/include
  ${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/include
)

# 运行时路径设置
set(CMAKE_EXE_LINKER_FLAGS "-Wl,--disable-new-dtags")
set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

set(CMAKE_INSTALL_RPATH
  ${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/lib/
  ../lib/onnxruntime/
)

# 根据有效并行度自适应选择 4 组或 8 组均衡 Unity 分组（保持 <iostream> 仅在一组且两档核心下皆无长尾瓶颈）
set(_s10_jobs 0)
if(DEFINED ENV{CMAKE_BUILD_PARALLEL_LEVEL} AND "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}" MATCHES "^[0-9]+$")
  set(_s10_jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
elseif(DEFINED ENV{MAKEFLAGS} AND "$ENV{MAKEFLAGS}" MATCHES "-j ?([0-9]+)")
  set(_s10_jobs "${CMAKE_MATCH_1}")
else()
  execute_process(COMMAND nproc OUTPUT_VARIABLE _s10_nproc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_s10_nproc MATCHES "^[0-9]+$")
    set(_s10_jobs "${_s10_nproc}")
  else()
    cmake_host_system_information(RESULT _s10_jobs QUERY NUMBER_OF_LOGICAL_CORES)
  endif()
endif()

set(S10_RL_DEPLOY_SOURCES
  main.cpp
  state_machine/quadruped_wheel/qw_state_machine.cpp
  state_machine/state_machine_base.cpp
  state_machine/quadruped_wheel/standup_state.cpp
  interface/user_command/gamepad_interface.cpp
  interface/user_command/keyboard_interface.cpp
  interface/user_command/dds_command_interface.cpp
  state_machine/quadruped_wheel/idle_state.cpp
  include/utils/mini_json.cpp
  include/utils/safe_controller.cpp
  state_machine/quadruped_wheel/rl_control_state.cpp
  state_machine/quadruped_wheel/liedown_state.cpp
  interface/network/multi_pkt_frame.cpp
  interface/network/udp_server.cpp
  run_policy/s10_policy_runner.cpp
  interface/robot/hardware/dds_interface.cpp
  interface/robot/hardware/s10_interface.cpp
  include/utils/rcl_runtime.cpp
  # Standalone (SKIP_UNITY_BUILD_INCLUSION ON) 以保证显式实例化与高频调参单文件增量编译安全
  include/types/s10_math.cpp
  state_machine/parameters/s10_control_parameters.cpp
  run_policy/s10_policy_gains.cpp
)

add_executable(rl_deploy ${S10_RL_DEPLOY_SOURCES})
target_compile_definitions(rl_deploy PRIVATE S10_MATH_EXTERN_TEMPLATE)

if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.18.0")
  set_target_properties(rl_deploy PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_MODE GROUP
  )
  if(_s10_jobs GREATER_EQUAL 6)
    set_source_files_properties(main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(interface/user_command/gamepad_interface.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(include/utils/mini_json.cpp interface/user_command/keyboard_interface.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp PROPERTIES UNITY_GROUP "g3")
    set_source_files_properties(run_policy/s10_policy_runner.cpp state_machine/quadruped_wheel/rl_control_state.cpp PROPERTIES UNITY_GROUP "g4")
    set_source_files_properties(interface/user_command/dds_command_interface.cpp interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp include/utils/rcl_runtime.cpp PROPERTIES UNITY_GROUP "g5")
    set_source_files_properties(include/utils/safe_controller.cpp state_machine/state_machine_base.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/standup_state.cpp state_machine/quadruped_wheel/liedown_state.cpp PROPERTIES UNITY_GROUP "g6")
  else()
    set_source_files_properties(main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp state_machine/state_machine_base.cpp state_machine/quadruped_wheel/standup_state.cpp include/utils/safe_controller.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/liedown_state.cpp interface/user_command/keyboard_interface.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(interface/user_command/gamepad_interface.cpp include/utils/mini_json.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp state_machine/quadruped_wheel/rl_control_state.cpp run_policy/s10_policy_runner.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(interface/user_command/dds_command_interface.cpp interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp include/utils/rcl_runtime.cpp PROPERTIES UNITY_GROUP "g3")
  endif()
else()
  if(_s10_jobs GREATER_EQUAL 6)
    set(_s10_fallback_batch 3)
  else()
    set(_s10_fallback_batch 5)
  endif()
  set_target_properties(rl_deploy PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_BATCH_SIZE ${_s10_fallback_batch}
  )
endif()

set_source_files_properties(
  include/types/s10_math.cpp
  state_machine/parameters/s10_control_parameters.cpp
  run_policy/s10_policy_gains.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_LOCATION "${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/lib/libonnxruntime.so"
)

target_link_libraries(rl_deploy
  rcl::rcl
  rcutils::rcutils
  rmw::rmw
  rosidl_runtime_c::rosidl_runtime_c
  std_msgs::std_msgs__rosidl_generator_c
  std_msgs::std_msgs__rosidl_typesupport_c
  drdds::drdds__rosidl_generator_c
  drdds::drdds__rosidl_typesupport_c
  onnxruntime
  -lpthread
  -lm
  -lrt
  -ldl
)

install(TARGETS rl_deploy
  DESTINATION lib/${PROJECT_NAME}
)

# 确保同一秒内连续修改并重建时，安装目录二进制与最新构建产物保持严格一致（不破坏 --symlink-install 符号链接）
install(CODE
  "if(NOT IS_SYMLINK \"\${CMAKE_INSTALL_PREFIX}/lib/${PROJECT_NAME}/rl_deploy\")\n  execute_process(COMMAND \"${CMAKE_COMMAND}\" -E copy_if_different \"$<TARGET_FILE:rl_deploy>\" \"\${CMAKE_INSTALL_PREFIX}/lib/${PROJECT_NAME}/rl_deploy\")\nendif()"
)

ament_package()
set_property(GLOBAL PROPERTY _S10_PY3_DEDUP_ACTIVE FALSE)
