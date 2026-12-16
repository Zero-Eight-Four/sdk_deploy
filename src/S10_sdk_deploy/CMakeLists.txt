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
    elseif(_s10_py3_dedup AND _${pkg}_CONFIG_INCLUDED AND ${pkg}_FOUND
           AND NOT "${ARGN}" MATCHES "COMPONENTS|OPTIONAL_COMPONENTS")
      # Already configured idempotent ROS/ament package in this scope.
    else()
      _find_package(${pkg} ${ARGN})
    endif()
  endmacro()
endif()

# 查找轻量化 C 运行时依赖（优先直接定位 C99 头/库跳过 200+ 次冗余传递 find_package，缺失时自动回退标准 find_package）
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/fast_ament_configure.cmake")
fast_ament_templates_begin()
find_package(ament_cmake REQUIRED)
fast_ament_templates_end()
fast_ament_package_xml()

set(_s10_ros_prefixes "")
foreach(_p ${CMAKE_PREFIX_PATH})
  if(_p)
    list(APPEND _s10_ros_prefixes "${_p}")
  endif()
endforeach()
foreach(_ev CMAKE_PREFIX_PATH AMENT_PREFIX_PATH)
  if(DEFINED ENV{${_ev}} AND NOT "$ENV{${_ev}}" STREQUAL "")
    string(REPLACE ":" ";" _ev_list "$ENV{${_ev}}")
    foreach(_p ${_ev_list})
      if(_p)
        list(APPEND _s10_ros_prefixes "${_p}")
      endif()
    endforeach()
  endif()
endforeach()
list(REMOVE_DUPLICATES _s10_ros_prefixes)

set(_s10_inc_hints "")
set(_s10_lib_hints "")
foreach(_p ${_s10_ros_prefixes})
  list(APPEND _s10_inc_hints "${_p}/include")
  list(APPEND _s10_lib_hints "${_p}/lib")
endforeach()

set(_s10_ros_fast_ok TRUE)
set(_s10_ros_inc_dirs "")
set(_s10_ros_libs "")

set(_s10_req_headers
  "rcl:rcl/rcl.h"
  "rcutils:rcutils/allocator.h"
  "rmw:rmw/rmw.h"
  "rosidl_runtime_c:rosidl_runtime_c/message_type_support_struct.h"
  "rosidl_typesupport_interface:rosidl_typesupport_interface/macros.h"
  "std_msgs:std_msgs/msg/string.h"
  "builtin_interfaces:builtin_interfaces/msg/time.h"
  "geometry_msgs:geometry_msgs/msg/pose.h"
  "sensor_msgs:sensor_msgs/msg/imu.h"
  "rcl_interfaces:rcl_interfaces/msg/parameter.h"
  "rcl_yaml_param_parser:rcl_yaml_param_parser/types.h"
  "drdds:drdds/msg/joints_data_cmd.h"
)
foreach(_pair ${_s10_req_headers})
  string(REPLACE ":" ";" _parts "${_pair}")
  list(GET _parts 0 _pkg)
  list(GET _parts 1 _hdr)
  unset(_s10_h_${_pkg} CACHE)
  find_path(_s10_h_${_pkg} NAMES "${_hdr}" HINTS ${_s10_inc_hints} PATH_SUFFIXES "${_pkg}" NO_DEFAULT_PATH)
  if(NOT _s10_h_${_pkg})
    find_path(_s10_h_${_pkg} NAMES "${_hdr}" PATH_SUFFIXES "${_pkg}")
  endif()
  if(_s10_h_${_pkg})
    list(APPEND _s10_ros_inc_dirs "${_s10_h_${_pkg}}")
  else()
    set(_s10_ros_fast_ok FALSE)
    break()
  endif()
endforeach()

if(_s10_ros_fast_ok)
  set(_s10_opt_headers
    "type_description_interfaces:type_description_interfaces/msg/type_description.h"
    "service_msgs:service_msgs/msg/service_event_info.h"
    "rosidl_dynamic_typesupport:rosidl_dynamic_typesupport/types.h"
    "rcl_logging_interface:rcl_logging_interface/rcl_logging_interface.h"
  )
  foreach(_pair ${_s10_opt_headers})
    string(REPLACE ":" ";" _parts "${_pair}")
    list(GET _parts 0 _pkg)
    list(GET _parts 1 _hdr)
    unset(_s10_h_${_pkg} CACHE)
    find_path(_s10_h_${_pkg} NAMES "${_hdr}" HINTS ${_s10_inc_hints} PATH_SUFFIXES "${_pkg}" NO_DEFAULT_PATH)
    if(_s10_h_${_pkg})
      list(APPEND _s10_ros_inc_dirs "${_s10_h_${_pkg}}")
    endif()
  endforeach()

  set(_s10_req_libs
    rcl
    rcutils
    rmw
    rosidl_runtime_c
    std_msgs__rosidl_generator_c
    std_msgs__rosidl_typesupport_c
    drdds__rosidl_generator_c
    drdds__rosidl_typesupport_c
  )
  foreach(_lib ${_s10_req_libs})
    unset(_s10_l_${_lib} CACHE)
    find_library(_s10_l_${_lib} NAMES "${_lib}" HINTS ${_s10_lib_hints} NO_DEFAULT_PATH)
    if(NOT _s10_l_${_lib})
      find_library(_s10_l_${_lib} NAMES "${_lib}")
    endif()
    if(_s10_l_${_lib})
      list(APPEND _s10_ros_libs "${_s10_l_${_lib}}")
    else()
      set(_s10_ros_fast_ok FALSE)
      break()
    endif()
  endforeach()
endif()

if(_s10_ros_fast_ok)
  list(REMOVE_DUPLICATES _s10_ros_inc_dirs)
else()
  find_package(rcl REQUIRED)
  find_package(std_msgs REQUIRED)
  find_package(drdds REQUIRED)
  set(_s10_ros_libs
    rcl::rcl
    rcutils::rcutils
    rmw::rmw
    rosidl_runtime_c::rosidl_runtime_c
    std_msgs::std_msgs__rosidl_generator_c
    std_msgs::std_msgs__rosidl_typesupport_c
    drdds::drdds__rosidl_generator_c
    drdds::drdds__rosidl_typesupport_c
  )
endif()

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

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/s10_cpu_topology.cmake" OPTIONAL)
if(COMMAND s10_detect_big_cores)
  s10_detect_big_cores()
  if(BIG_CORE_COUNT GREATER 0 AND BIG_CORE_COUNT LESS_EQUAL 5)
    set(_s10_jobs "${BIG_CORE_COUNT}")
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
  # Keep explicit math instantiations and frequently edited policy gains standalone.
  include/types/s10_math.cpp
  state_machine/parameters/s10_control_parameters.cpp
  run_policy/s10_policy_gains.cpp
)

add_executable(rl_deploy ${S10_RL_DEPLOY_SOURCES})
if(S10_TASKSET_PREFIX AND CMAKE_GENERATOR STREQUAL "Unix Makefiles")
  # Only Unity objects are heavy. Make expands $@ before invoking the compiler
  # launcher. Leave gains, control parameters, standalone math and links free.
  set(S10_TASKSET_PREFIX "$(if $(findstring /Unity/,$@),$(strip ${S10_TASKSET_PREFIX}))")
  s10_pin_compile(rl_deploy)
endif()
target_compile_definitions(rl_deploy PRIVATE S10_MATH_EXTERN_TEMPLATE)
if(_s10_ros_fast_ok AND _s10_ros_inc_dirs)
  target_include_directories(rl_deploy SYSTEM PRIVATE ${_s10_ros_inc_dirs})
endif()

if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.18.0")
  set_target_properties(rl_deploy PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_MODE GROUP
  )
  if(_s10_jobs GREATER_EQUAL 6)
    # Ordered heaviest-first (g0..g7); colocate safe_controller with s10_interface (g5) and user_command subclasses (g6)
    set_source_files_properties(state_machine/state_machine_base.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/standup_state.cpp state_machine/quadruped_wheel/liedown_state.cpp state_machine/parameters/s10_control_parameters.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(include/utils/rcl_runtime.cpp interface/user_command/keyboard_interface.cpp PROPERTIES UNITY_GROUP "g3")
    set_source_files_properties(run_policy/s10_policy_runner.cpp state_machine/quadruped_wheel/rl_control_state.cpp PROPERTIES UNITY_GROUP "g4")
    set_source_files_properties(interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp include/utils/safe_controller.cpp PROPERTIES UNITY_GROUP "g5")
    set_source_files_properties(interface/user_command/gamepad_interface.cpp interface/user_command/dds_command_interface.cpp PROPERTIES UNITY_GROUP "g6")
    set_source_files_properties(include/utils/mini_json.cpp include/types/s10_math.cpp PROPERTIES UNITY_GROUP "g7")
  else()
    # 4 balanced Unity groups (also used for RK3588 4 A76 big cores): keep <iostream> in g0,
    # colocate mini_json with gamepad_interface (g1) and safe_controller with s10_interface (g3).
    set_source_files_properties(main.cpp state_machine/quadruped_wheel/qw_state_machine.cpp state_machine/state_machine_base.cpp state_machine/quadruped_wheel/idle_state.cpp state_machine/quadruped_wheel/standup_state.cpp state_machine/quadruped_wheel/liedown_state.cpp state_machine/quadruped_wheel/rl_control_state.cpp PROPERTIES UNITY_GROUP "g0")
    set_source_files_properties(interface/user_command/gamepad_interface.cpp interface/user_command/keyboard_interface.cpp interface/user_command/dds_command_interface.cpp state_machine/parameters/s10_control_parameters.cpp include/types/s10_math.cpp include/utils/mini_json.cpp PROPERTIES UNITY_GROUP "g1")
    set_source_files_properties(interface/network/udp_server.cpp interface/network/multi_pkt_frame.cpp run_policy/s10_policy_runner.cpp PROPERTIES UNITY_GROUP "g2")
    set_source_files_properties(interface/robot/hardware/dds_interface.cpp interface/robot/hardware/s10_interface.cpp include/utils/rcl_runtime.cpp include/utils/safe_controller.cpp PROPERTIES UNITY_GROUP "g3")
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
  run_policy/s10_policy_gains.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
)
if(CMAKE_VERSION VERSION_LESS "3.18.0")
  set_source_files_properties(
    include/types/s10_math.cpp
    state_machine/parameters/s10_control_parameters.cpp
    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON
  )
endif()

add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_LOCATION "${THIRD_PARTY}/onnxruntime/${BUILD_PLATFORM}/lib/libonnxruntime.so"
)

target_link_libraries(rl_deploy
  ${_s10_ros_libs}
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
