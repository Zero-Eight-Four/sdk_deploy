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
if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.20.0")
  macro(normalize_path var path)
    set(_s10_np_in "${path}")
    if("${_s10_np_in}" STREQUAL "" OR "${_s10_np_in}" MATCHES ";")
      message(FATAL_ERROR "normalize_path() the path '${path}' must neither be empty nor contain semicolons")
    endif()
    cmake_path(SET _s10_np_out NORMALIZE "${_s10_np_in}")
    if(_s10_np_out MATCHES "^(.+)/$")
      set(${var} "${CMAKE_MATCH_1}")
    else()
      set(${var} "${_s10_np_out}")
    endif()
  endmacro()
endif()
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
set(_s10_total_jobs 0)
if(DEFINED ENV{CMAKE_BUILD_PARALLEL_LEVEL} AND "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}" MATCHES "^[0-9]+$")
  set(_s10_total_jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
elseif(DEFINED ENV{MAKEFLAGS} AND "$ENV{MAKEFLAGS}" MATCHES "-j ?([0-9]+)")
  set(_s10_total_jobs "${CMAKE_MATCH_1}")
else()
  execute_process(COMMAND nproc OUTPUT_VARIABLE _s10_nproc OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_s10_nproc MATCHES "^[0-9]+$")
    set(_s10_total_jobs "${_s10_nproc}")
  else()
    cmake_host_system_information(RESULT _s10_total_jobs QUERY NUMBER_OF_LOGICAL_CORES)
  endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_cpu_topology.cmake" OPTIONAL)
if(COMMAND s10_detect_big_cores)
  s10_detect_big_cores()
endif()

set(_s10_sched_mode "4c")
if(BIG_CORE_COUNT GREATER_EQUAL 3 AND BIG_CORE_COUNT LESS_EQUAL 5 AND _s10_total_jobs GREATER_EQUAL 7)
  set(_s10_sched_mode "het44")
elseif(BIG_CORE_COUNT GREATER 0 AND BIG_CORE_COUNT LESS_EQUAL 5)
  set(_s10_sched_mode "4c")
elseif(_s10_total_jobs GREATER_EQUAL 6)
  set(_s10_sched_mode "8c")
endif()

set(_s10_standalone_srcs
  run_policy/s10_policy_gains.cpp
)

set(_s10_state_core_srcs
  main.cpp
  state_machine/quadruped_wheel/qw_state_machine.cpp
  state_machine/state_machine_base.cpp
  include/utils/safe_controller.cpp
  state_machine/quadruped_wheel/idle_state.cpp
  state_machine/quadruped_wheel/joint_damping_state.cpp
  state_machine/quadruped_wheel/liedown_state.cpp
  state_machine/quadruped_wheel/standup_state.cpp
)

if(_s10_sched_mode STREQUAL "het44")
  # RK3588 4xA76 + 4xA55 heterogeneous LPT: 4 big-core pinned groups (ZERO A76 queuing)
  # + 3 little-core groups pinned away from interrupt-heavy CPU0 + standalone gains.
  set(_s10_grp_order big_g0 big_g1 big_g2 big_g3 lit_g0 lit_g1 lit_g2)
  set(_s10_grp_big_g0
    interface/robot/hardware/ros_battery_data_sub.cpp
    interface/robot/hardware/ros_joints_data_sub.cpp
  )
  set(_s10_grp_big_g1
    interface/robot/hardware/ros_imu_data_sub.cpp
    interface/user_command/ros_steer_sub.cpp
  )
  set(_s10_grp_big_g2
    interface/user_command/ros_key_sub.cpp
    interface/robot/hardware/ros_joints_cmd_pub.cpp
    interface/robot/hardware/s10_ros_runtime.cpp
  )
  set(_s10_grp_big_g3
    run_policy/s10_policy_runner.cpp
    interface/user_command/gamepad_interface.cpp
  )
  set(_s10_grp_lit_g0
    interface/robot/hardware/dds_interface.cpp
    interface/robot/hardware/s10_interface.cpp
    state_machine/quadruped_wheel/idle_state.cpp
    state_machine/quadruped_wheel/liedown_state.cpp
    state_machine/quadruped_wheel/standup_state.cpp
  )
  set(_s10_grp_lit_g1
    main.cpp
    state_machine/quadruped_wheel/qw_state_machine.cpp
    state_machine/state_machine_base.cpp
    include/utils/safe_controller.cpp
    state_machine/quadruped_wheel/joint_damping_state.cpp
    state_machine/quadruped_wheel/rl_control_state.cpp
  )
  set(_s10_grp_lit_g2
    interface/user_command/dds_command_interface.cpp
    interface/network/udp_server.cpp
    interface/network/multi_pkt_frame.cpp
    interface/user_command/keyboard_interface.cpp
  )
  list(APPEND _s10_standalone_srcs
    state_machine/parameters/s10_control_parameters.cpp
  )
elseif(_s10_sched_mode STREQUAL "8c")
  # Homogeneous 8-core uncontested pure-O3 LPT: 1 Eigen parse (g0), each heavy ROS sub + gamepad on its own core.
  set(_s10_grp_order g0 g1 g2 g3 g4 g5 g6 g7)
  set(_s10_grp_g0
    interface/robot/hardware/dds_interface.cpp
    interface/robot/hardware/s10_interface.cpp
    ${_s10_state_core_srcs}
    state_machine/quadruped_wheel/rl_control_state.cpp
    state_machine/parameters/s10_control_parameters.cpp
    run_policy/s10_policy_runner.cpp
  )
  set(_s10_grp_g1
    interface/robot/hardware/ros_battery_data_sub.cpp
  )
  set(_s10_grp_g2
    interface/user_command/ros_key_sub.cpp
  )
  set(_s10_grp_g3
    interface/network/udp_server.cpp
    interface/network/multi_pkt_frame.cpp
    interface/user_command/gamepad_interface.cpp
  )
  set(_s10_grp_g4
    interface/user_command/ros_steer_sub.cpp
  )
  set(_s10_grp_g5
    interface/robot/hardware/ros_imu_data_sub.cpp
  )
  set(_s10_grp_g6
    interface/robot/hardware/ros_joints_data_sub.cpp
  )
  set(_s10_grp_g7
    interface/robot/hardware/ros_joints_cmd_pub.cpp
    interface/robot/hardware/s10_ros_runtime.cpp
    interface/user_command/dds_command_interface.cpp
    interface/user_command/keyboard_interface.cpp
  )
else()
  # 4-core/2-core balanced pure-O3 header-separated LPT groups (gamepad_interface LAST in g3).
  set(_s10_grp_order g0 g1 g2 g3)
  set(_s10_grp_g0
    interface/robot/hardware/ros_battery_data_sub.cpp
    interface/robot/hardware/ros_joints_data_sub.cpp
    interface/robot/hardware/ros_joints_cmd_pub.cpp
  )
  set(_s10_grp_g1
    interface/robot/hardware/ros_imu_data_sub.cpp
    interface/user_command/ros_steer_sub.cpp
    interface/robot/hardware/s10_ros_runtime.cpp
  )
  set(_s10_grp_g2
    interface/user_command/ros_key_sub.cpp
    run_policy/s10_policy_runner.cpp
    interface/user_command/dds_command_interface.cpp
    interface/network/udp_server.cpp
    interface/network/multi_pkt_frame.cpp
    interface/user_command/keyboard_interface.cpp
  )
  set(_s10_grp_g3
    interface/robot/hardware/dds_interface.cpp
    interface/robot/hardware/s10_interface.cpp
    ${_s10_state_core_srcs}
    state_machine/quadruped_wheel/rl_control_state.cpp
    state_machine/parameters/s10_control_parameters.cpp
    interface/user_command/gamepad_interface.cpp
  )
endif()

set(S10_RL_DEPLOY_SOURCES "")
foreach(_g IN LISTS _s10_grp_order)
  list(APPEND S10_RL_DEPLOY_SOURCES ${_s10_grp_${_g}})
endforeach()
list(APPEND S10_RL_DEPLOY_SOURCES ${_s10_standalone_srcs})

set(_s10_use_unity TRUE)
if(DEFINED CMAKE_UNITY_BUILD AND NOT CMAKE_UNITY_BUILD)
  set(_s10_use_unity FALSE)
endif()

if(_s10_use_unity)
  # Generate explicit write-if-different Unity group wrappers under ${CMAKE_CURRENT_BINARY_DIR}/Unity/
  # so all CMake versions (3.16/3.22/3.28+) preserve deterministic LPT ordering and /Unity/ pinning.
  set(_s10_unity_dir "${CMAKE_CURRENT_BINARY_DIR}/Unity")
  file(MAKE_DIRECTORY "${_s10_unity_dir}")
  set(_s10_target_srcs "")
  foreach(_g IN LISTS _s10_grp_order)
    set(_uf "${_s10_unity_dir}/unity_${_g}_cxx.cxx")
    set(_ucontent "/* Auto-generated balanced Unity group ${_g} */\n")
    foreach(_src IN LISTS _s10_grp_${_g})
      string(APPEND _ucontent "#include \"${CMAKE_CURRENT_SOURCE_DIR}/${_src}\"\n")
    endforeach()
    set(_need_write TRUE)
    if(EXISTS "${_uf}")
      file(READ "${_uf}" _uold)
      if("${_uold}" STREQUAL "${_ucontent}")
        set(_need_write FALSE)
      endif()
    endif()
    if(_need_write)
      file(WRITE "${_uf}" "${_ucontent}")
    endif()
    list(APPEND _s10_target_srcs "${_uf}")
  endforeach()
  if(_s10_sched_mode STREQUAL "het44")
    set(_s10_target_srcs
      "${_s10_unity_dir}/unity_big_g0_cxx.cxx"
      "${_s10_unity_dir}/unity_big_g1_cxx.cxx"
      "${_s10_unity_dir}/unity_big_g2_cxx.cxx"
      "${_s10_unity_dir}/unity_big_g3_cxx.cxx"
      "${_s10_unity_dir}/unity_lit_g0_cxx.cxx"
      "${_s10_unity_dir}/unity_lit_g1_cxx.cxx"
      "${_s10_unity_dir}/unity_lit_g2_cxx.cxx"
      state_machine/parameters/s10_control_parameters.cpp
      run_policy/s10_policy_gains.cpp
    )
  else()
    list(APPEND _s10_target_srcs ${_s10_standalone_srcs})
  endif()
  add_library(rl_deploy_objs OBJECT ${_s10_target_srcs})
  set_target_properties(rl_deploy_objs PROPERTIES UNITY_BUILD OFF)
else()
  add_library(rl_deploy_objs OBJECT ${S10_RL_DEPLOY_SOURCES})
endif()

set_target_properties(rl_deploy_objs PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(rl_deploy_objs PRIVATE S10_SDK_INTERNAL_BUILD=1)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND EXISTS "/proc/meminfo")
  file(READ "/proc/meminfo" _s10_meminfo)
  if(_s10_meminfo MATCHES "MemTotal:[ \t]+([0-9]+)[ \t]+kB")
    set(_s10_mem_kb "${CMAKE_MATCH_1}")
    if(_s10_mem_kb GREATER_EQUAL 14000000)
      target_compile_options(rl_deploy_objs PRIVATE "--param=ggc-min-expand=100" "--param=ggc-min-heapsize=262144")
    elseif(_s10_mem_kb GREATER_EQUAL 7000000)
      target_compile_options(rl_deploy_objs PRIVATE "--param=ggc-min-expand=100" "--param=ggc-min-heapsize=131072")
    endif()
  endif()
endif()
ament_target_dependencies(rl_deploy_objs
  rclcpp
  std_msgs
  drdds
)

if(S10_TASKSET_PREFIX AND CMAKE_GENERATOR STREQUAL "Unix Makefiles")
  if(_s10_sched_mode STREQUAL "het44")
    if(S10_LITTLE_TASKSET_PREFIX)
      set(S10_TASKSET_PREFIX "$(if $(findstring /Unity/unity_big_,$@),$(strip ${S10_TASKSET_PREFIX}),$(if $(or $(findstring /Unity/unity_lit_,$@),$(findstring s10_control_parameters,$@)),$(strip ${S10_LITTLE_TASKSET_PREFIX})))")
    else()
      set(S10_TASKSET_PREFIX "$(if $(findstring /Unity/unity_big_,$@),$(strip ${S10_TASKSET_PREFIX}))")
    endif()
    s10_pin_compile(rl_deploy_objs)
  elseif(BIG_CORE_COUNT GREATER 0)
    set(S10_TASKSET_PREFIX "$(if $(findstring /Unity/,$@),$(strip ${S10_TASKSET_PREFIX}))")
    s10_pin_compile(rl_deploy_objs)
  elseif(S10_ISOLATED_PIN)
    s10_pin_compile(rl_deploy_objs interface)
  else()
    s10_pin_compile(rl_deploy_objs)
  endif()
endif()

set_source_files_properties(
  ${_s10_standalone_srcs}
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)

add_executable(rl_deploy $<TARGET_OBJECTS:rl_deploy_objs>)
set_target_properties(rl_deploy PROPERTIES LINKER_LANGUAGE CXX)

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
