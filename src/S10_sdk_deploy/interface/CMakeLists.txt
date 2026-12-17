cmake_minimum_required(VERSION 3.10)

# project(interface)

set(CMAKE_BUILD_TYPE Release)
add_definitions(-w) # warning ignore
add_compile_options(-fPIC -pipe)
set(CMAKE_CXX_STANDARD 17)
if(COMMAND s10_keep_system_header_paths)
  s10_keep_system_header_paths(CXX)
endif()

include_directories(
    ./robot
    ./user_command
)
# interface/user_command/*.cpp are compiled inside rl_deploy's balanced Unity groups
# alongside their ROS 2 topic dependencies so libinterface.a builds fast in parallel.
set(GAMEPAD_SDK_PATH "${THIRD_PARTY}/gamepad")
include_directories(${GAMEPAD_SDK_PATH}/include)
file(GLOB_RECURSE GAMEPAD_SDK_SRC "${GAMEPAD_SDK_PATH}/src/*.cpp")
list(SORT GAMEPAD_SDK_SRC)

add_library(interface STATIC ${GAMEPAD_SDK_SRC})
if((NOT DEFINED CMAKE_UNITY_BUILD OR CMAKE_UNITY_BUILD) AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.16.0")
  set_target_properties(interface PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_BATCH_SIZE 0
  )
endif()
target_link_libraries(interface PUBLIC -lpthread -lm -lrt -ldl -lstdc++)
