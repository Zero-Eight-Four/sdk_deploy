cmake_minimum_required(VERSION 3.10)
if(POLICY CMP0087)
  cmake_policy(SET CMP0087 NEW)
endif()

# 配置选项（在 project() 之前设置交叉编译器）
set(BUILD_PLATFORM "x86" CACHE STRING "Target platform (x86 or arm)")
if(BUILD_PLATFORM STREQUAL "arm")
  set(CMAKE_C_COMPILER "aarch64-linux-gnu-gcc")
  set(CMAKE_CXX_COMPILER "aarch64-linux-gnu-g++")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_make.cmake" OPTIONAL)
if(COMMAND s10_reuse_sibling_cxx_abi)
  s10_reuse_sibling_cxx_abi(_s10_reused_cxx_cmake)
  if(_s10_reused_cxx_cmake)
    include("${_s10_reused_cxx_cmake}")
    unset(_s10_reused_cxx_cmake)
  endif()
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
if(COMMAND s10_keep_system_header_paths)
  s10_keep_system_header_paths(CXX)
endif()

if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.19.0")
  set(CMAKE_OPTIMIZE_DEPENDENCIES ON)
endif()

# 预先注入 Python3::Interpreter 导入目标，避免 ament_cmake 重复执行 FindPython3.cmake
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
    elseif(_s10_py3_dedup AND _${pkg}_CONFIG_INCLUDED AND ${pkg}_FOUND
           AND NOT "${ARGN}" MATCHES "COMPONENTS|OPTIONAL_COMPONENTS")
      # Already configured idempotent ROS/ament package in this scope.
    else()
      _find_package(${pkg} ${ARGN})
    endif()
  endmacro()
endif()

# 查找官方依赖包（保留全部官方 rclcpp / std_msgs / drdds 传参与依赖图）
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_ament_configure.cmake")
fast_ament_templates_begin()
find_package(ament_cmake REQUIRED)
fast_ament_templates_end()
fast_ament_package_xml()

if(COMMAND ament_libraries_deduplicate AND NOT COMMAND _ament_libraries_deduplicate)
  macro(ament_libraries_deduplicate out)
    string(FIND "${ARGN}" "debug" _s10_dbg)
    string(FIND "${ARGN}" "optimized" _s10_opt)
    string(FIND "${ARGN}" "general" _s10_gen)
    if(_s10_dbg EQUAL -1 AND _s10_opt EQUAL -1 AND _s10_gen EQUAL -1)
      set(${out} "${ARGN}")
      list(REVERSE ${out})
      list(REMOVE_DUPLICATES ${out})
      list(REVERSE ${out})
    else()
      _ament_libraries_deduplicate(${out} "${ARGN}")
    endif()
  endmacro()
endif()

find_package(rclcpp REQUIRED)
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

# 子目录（编译全部 4 个 official third_party/gamepad/src/*.cpp 到 libinterface.a）
add_subdirectory(interface)

# 运行时路径设置
string(APPEND CMAKE_EXE_LINKER_FLAGS " -Wl,--disable-new-dtags")
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_linker.cmake" OPTIONAL)
if(COMMAND s10_prefer_fast_linker)
  s10_prefer_fast_linker(EXE)
endif()
set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

set(CMAKE_INSTALL_RPATH
  ${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/lib/
  ../lib/onnxruntime/
)

# 检测有效并行度（兼容容器 cpuset 与 RK3588 big.LITTLE 拓扑）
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

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_cpu_topology.cmake" OPTIONAL)
if(COMMAND s10_detect_big_cores)
  s10_detect_big_cores()
  if(BIG_CORE_COUNT GREATER 0 AND BIG_CORE_COUNT LESS_EQUAL 5)
    # 异构 4 大核平台按 4 个均衡 Unity 组划分，避免大核被长尾独占
    set(_s10_jobs "${BIG_CORE_COUNT}")
  endif()
endif()

if(_s10_jobs GREATER_EQUAL 6)
  # 8-core LPT order (g5=8.84s, g6=8.67s, g3=8.56s, g1=8.42s, g2=8.12s, g4=8.11s, g0=7.89s, g7=7.18s)
  set(S10_RL_DEPLOY_SOURCES
    interface/user_command/ros_key_sub.cpp
    interface/user_command/dds_command_interface.cpp
    interface/robot/hardware/s10_ros_runtime.cpp
    interface/user_command/gamepad_interface.cpp
    interface/robot/hardware/ros_battery_data_sub.cpp
    interface/robot/hardware/ros_joints_data_sub.cpp
    interface/robot/hardware/ros_imu_data_sub.cpp
    interface/user_command/ros_steer_sub.cpp
    interface/robot/hardware/ros_joints_cmd_pub.cpp
    interface/robot/hardware/dds_interface.cpp
    interface/robot/hardware/s10_interface.cpp
    interface/user_command/keyboard_interface.cpp
    interface/network/udp_server.cpp
    interface/network/multi_pkt_frame.cpp
    main.cpp
    state_machine/quadruped_wheel/qw_state_machine.cpp
    state_machine/state_machine_base.cpp
    include/utils/safe_controller.cpp
    state_machine/quadruped_wheel/idle_state.cpp
    state_machine/quadruped_wheel/joint_damping_state.cpp
    state_machine/quadruped_wheel/liedown_state.cpp
    state_machine/quadruped_wheel/standup_state.cpp
    state_machine/quadruped_wheel/rl_control_state.cpp
    run_policy/s10_policy_runner.cpp
    state_machine/parameters/s10_control_parameters.cpp
    run_policy/s10_policy_gains.cpp
  )
else()
  # 4-core asymmetric LPT order (g1=14.78s, g2=12.98s, g0=12.70s, g3=8.60s + runner 4.17s + ctrl 1.81s)
  set(S10_RL_DEPLOY_SOURCES
    interface/robot/hardware/ros_battery_data_sub.cpp
    interface/user_command/ros_steer_sub.cpp
    interface/user_command/ros_key_sub.cpp
    interface/robot/hardware/dds_interface.cpp
    interface/robot/hardware/s10_interface.cpp
    interface/robot/hardware/s10_ros_runtime.cpp
    interface/user_command/dds_command_interface.cpp
    interface/user_command/gamepad_interface.cpp
    interface/robot/hardware/ros_joints_cmd_pub.cpp
    interface/robot/hardware/ros_joints_data_sub.cpp
    interface/robot/hardware/ros_imu_data_sub.cpp
    interface/user_command/keyboard_interface.cpp
    interface/network/udp_server.cpp
    interface/network/multi_pkt_frame.cpp
    main.cpp
    state_machine/quadruped_wheel/qw_state_machine.cpp
    state_machine/state_machine_base.cpp
    include/utils/safe_controller.cpp
    state_machine/quadruped_wheel/idle_state.cpp
    state_machine/quadruped_wheel/joint_damping_state.cpp
    state_machine/quadruped_wheel/liedown_state.cpp
    state_machine/quadruped_wheel/standup_state.cpp
    state_machine/quadruped_wheel/rl_control_state.cpp
    run_policy/s10_policy_runner.cpp
    state_machine/parameters/s10_control_parameters.cpp
    run_policy/s10_policy_gains.cpp
  )
endif()

add_executable(rl_deploy ${S10_RL_DEPLOY_SOURCES})
target_compile_definitions(rl_deploy PRIVATE S10_SDK_INTERNAL_BUILD=1)

if(S10_TASKSET_PREFIX AND CMAKE_GENERATOR STREQUAL "Unix Makefiles")
  if(BIG_CORE_COUNT GREATER 0)
    set(S10_TASKSET_PREFIX "$(if $(findstring /Unity/,$@),$(strip ${S10_TASKSET_PREFIX}))")
  endif()
  s10_pin_compile(rl_deploy)
endif()

if((NOT DEFINED CMAKE_UNITY_BUILD OR CMAKE_UNITY_BUILD) AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.18.0")
  set_target_properties(rl_deploy PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_MODE GROUP
  )
  if(_s10_jobs GREATER_EQUAL 6)
    set_source_files_properties(interface/user_command/ros_key_sub.cpp interface/user_command/dds_command_interface.cpp PROPERTIES UNITY_GROUP "g5")
    set_source_files_properties(interface/robot/hardware/s10_ros_runtime.cpp interface/user_command/gamepad_interface.cpp PROPERTIES UNITY_GROUP "g6")
    set_source_files_properties(interface/robot/hardware/ros_battery_data_sub.cpp PROPERTIES UNITY_GROUP "g3")
    set_source_files_properties(interface/robot/hardware/ros_joints_data_sub.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(interface/robot/hardware/ros_imu_data_sub.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(interface/user_command/ros_steer_sub.cpp PROPERTIES UNITY_GROUP "g4")
    set_source_files_properties(interface/robot/hardware/ros_joints_cmd_pub.cpp interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(interface/user_command/keyboard_interface.cpp interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp state_machine/state_machine_base.cpp include/utils/safe_controller.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/joint_damping_state.cpp state_machine/quadruped_wheel/liedown_state.cpp state_machine/quadruped_wheel/standup_state.cpp state_machine/quadruped_wheel/rl_control_state.cpp PROPERTIES UNITY_GROUP "g7")
  else()
    set_source_files_properties(interface/robot/hardware/ros_battery_data_sub.cpp interface/user_command/ros_steer_sub.cpp interface/user_command/ros_key_sub.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp interface/robot/hardware/s10_ros_runtime.cpp interface/user_command/dds_command_interface.cpp interface/user_command/gamepad_interface.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(interface/robot/hardware/ros_joints_cmd_pub.cpp interface/robot/hardware/ros_joints_data_sub.cpp interface/robot/hardware/ros_imu_data_sub.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(interface/user_command/keyboard_interface.cpp interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp state_machine/state_machine_base.cpp include/utils/safe_controller.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/joint_damping_state.cpp state_machine/quadruped_wheel/liedown_state.cpp state_machine/quadruped_wheel/standup_state.cpp state_machine/quadruped_wheel/rl_control_state.cpp PROPERTIES UNITY_GROUP "g3")
  endif()
elseif(NOT DEFINED CMAKE_UNITY_BUILD OR CMAKE_UNITY_BUILD)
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
  run_policy/s10_policy_gains.cpp
  state_machine/parameters/s10_control_parameters.cpp
  run_policy/s10_policy_runner.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_LOCATION "${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/lib/libonnxruntime.so"
)

ament_target_dependencies(rl_deploy
  rclcpp
  std_msgs
  drdds
)

if(BUILD_PLATFORM STREQUAL "arm")
  target_link_libraries(rl_deploy
    interface
    onnxruntime
    -lpthread
    -lm
    -lrt
    -ldl
    -lstdc++
  )
else()
  target_link_libraries(rl_deploy
    interface
    onnxruntime
    -lpthread
    -lm
    -lrt
    -ldl
    -lstdc++
  )
endif()

install(TARGETS rl_deploy
  DESTINATION lib/${PROJECT_NAME}
)

# 确保同秒连续增量重编时，install 产物严格同步
set(_s10_installed "\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lib/${PROJECT_NAME}/rl_deploy")
install(CODE "
  if(NOT IS_SYMLINK \"${_s10_installed}\")
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
      file(COPY_FILE \"$<TARGET_FILE:rl_deploy>\" \"${_s10_installed}\" ONLY_IF_DIFFERENT)
    else()
      execute_process(COMMAND \"${CMAKE_COMMAND}\" -E copy_if_different
        \"$<TARGET_FILE:rl_deploy>\" \"${_s10_installed}\")
    endif()
  endif()
")

ament_package()
set_property(GLOBAL PROPERTY _S10_PY3_DEDUP_ACTIVE FALSE)
