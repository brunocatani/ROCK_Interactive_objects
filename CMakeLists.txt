cmake_minimum_required(VERSION 4.2)

set(NAME "ROCK_Interactive_objects")
set(FRIENDLY_NAME "ROCK Interactive Objects")
set(VERSION 0.8.0)

set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(SOURCE_DIR "${ROOT_DIR}/src")
set(BUILD_DIR "${CMAKE_CURRENT_BINARY_DIR}")
get_filename_component(WORKSPACE_ROOT "${ROOT_DIR}/../../PROJECT_ROCK_V2" ABSOLUTE)

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are not allowed")
endif()
macro(set_from_environment VARIABLE)
  if(NOT DEFINED ${VARIABLE} AND DEFINED ENV{${VARIABLE}})
    set(${VARIABLE} $ENV{${VARIABLE}})
  endif()
endmacro()

set_from_environment(VCPKG_ROOT)
if(DEFINED VCPKG_ROOT)
  set(VCPKG_ROOT "${VCPKG_ROOT}" CACHE PATH "Configured vcpkg toolchain root")
  set(CMAKE_TOOLCHAIN_FILE "${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE STRING "")
  set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "")
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "")
else()
  message(FATAL_ERROR "VCPKG_ROOT is not set")
endif()

if(DEFINED COMMON_LIB_F4VR_PATH AND NOT COMMON_LIB_F4VR_PATH STREQUAL "")
  set(COMMON_LIB_F4VR_PATH_SELECTED "${COMMON_LIB_F4VR_PATH}" CACHE PATH "" FORCE)
else()
  set(COMMON_LIB_F4VR_PATH_SELECTED "${WORKSPACE_ROOT}/libraries_and_tools/CommonLibF4VR" CACHE PATH "" FORCE)
endif()
if(NOT EXISTS "${COMMON_LIB_F4VR_PATH_SELECTED}/CommonLibF4/include/REL/Relocation.h")
  message(FATAL_ERROR "CommonLibF4VR path not found in '${COMMON_LIB_F4VR_PATH_SELECTED}'")
endif()
set(ROCK_INCLUDE_DIR "${WORKSPACE_ROOT}/main_projects/ROCK/include" CACHE PATH "ROCK public include directory")
if(NOT EXISTS "${ROCK_INCLUDE_DIR}/ROCK/Client.h")
  message(FATAL_ERROR "ROCK_INCLUDE_DIR does not contain ROCK/Client.h: ${ROCK_INCLUDE_DIR}")
endif()
# RPS Framework's hook chaining (header only).
set(RPS_FRAMEWORK_INCLUDE_DIR "${WORKSPACE_ROOT}/my_frameworks_and_sdks/RPS_Framework/include" CACHE PATH "RPS Framework public include directory")
if(NOT EXISTS "${RPS_FRAMEWORK_INCLUDE_DIR}/RPS/Runtime/HookChain.h")
  message(FATAL_ERROR "RPS_FRAMEWORK_INCLUDE_DIR does not contain RPS/Runtime/HookChain.h: ${RPS_FRAMEWORK_INCLUDE_DIR}")
endif()

project(${NAME} VERSION ${VERSION} LANGUAGES CXX)

add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF)
set(F4SE_SUPPORT_XBYAK ON CACHE BOOL "" FORCE)
set(ENABLE_FALLOUT_NG OFF CACHE BOOL "" FORCE)
set(ENABLE_FALLOUT_F4 OFF CACHE BOOL "" FORCE)
set(ENABLE_FALLOUT_VR ON CACHE BOOL "" FORCE)

add_subdirectory("${COMMON_LIB_F4VR_PATH_SELECTED}" "CommonLibF4" EXCLUDE_FROM_ALL)

configure_file("${ROOT_DIR}/cmake/version.rc.in" "${BUILD_DIR}/version.rc" @ONLY)
configure_file("${ROOT_DIR}/cmake/Version.h.in" "${BUILD_DIR}/include/Version.h" @ONLY)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${ROOT_DIR}/data/cryo-lever-grip.json" "${ROOT_DIR}/tools/build_cryo_grip.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${ROOT_DIR}/tools/build_cryo_grip.py"
  "${ROOT_DIR}/data/cryo-lever-grip.json" "${BUILD_DIR}/include/CryopodGripData.h"
  COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${ROOT_DIR}/data/world-profiles.json" "${ROOT_DIR}/tools/build_world_profiles.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${ROOT_DIR}/tools/build_world_profiles.py"
  "${ROOT_DIR}/data/world-profiles.json" "${BUILD_DIR}/include/WorldProfileData.h"
  COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${ROOT_DIR}/data/spinner-profiles.json" "${ROOT_DIR}/tools/build_spinner_profiles.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${ROOT_DIR}/tools/build_spinner_profiles.py"
  "${ROOT_DIR}/data/spinner-profiles.json" "${BUILD_DIR}/include/SpinnerProfileData.h"
  COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${ROOT_DIR}/data/prewar-props.json" "${ROOT_DIR}/tools/build_prewar_props.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${ROOT_DIR}/tools/build_prewar_props.py"
  "${ROOT_DIR}/data/prewar-props.json" "${BUILD_DIR}/include/PrewarPropData.h"
  COMMAND_ERROR_IS_FATAL ANY)

set(CORE_HEADERS
  "${SOURCE_DIR}/mechanism/BobbleheadSpring.h"
  "${SOURCE_DIR}/mechanism/Spinner.h"
  "${SOURCE_DIR}/mechanism/WorldControl.h"
  "${SOURCE_DIR}/mechanism/DoorDynamics.h"
  "${SOURCE_DIR}/mechanism/CryopodControl.h"
  "${SOURCE_DIR}/mechanism/CatalogIndex.h"
  "${SOURCE_DIR}/mechanism/CompatibilityPack.h"
  "${SOURCE_DIR}/mechanism/CompatibilityPolicy.h"
  "${SOURCE_DIR}/mechanism/CuratedCatalog.h"
  "${SOURCE_DIR}/mechanism/MathTypes.h"
  "${SOURCE_DIR}/mechanism/MechanismDefinition.h"
  "${SOURCE_DIR}/mechanism/MechanismFit.h"
  "${SOURCE_DIR}/mechanism/MechanismSemantics.h"
  "${SOURCE_DIR}/mechanism/MechanismState.h"
  "${SOURCE_DIR}/mechanism/MotionAudioPolicy.h"
  "${SOURCE_DIR}/mechanism/MotionPath.h"
  "${SOURCE_DIR}/mechanism/NativeSemanticRequest.h"
  "${SOURCE_DIR}/mechanism/PersistedStateStore.h"
)
set(CORE_SOURCES
  "${SOURCE_DIR}/mechanism/BobbleheadSpring.cpp"
  "${SOURCE_DIR}/mechanism/Spinner.cpp"
  "${SOURCE_DIR}/mechanism/WorldControl.cpp"
  "${SOURCE_DIR}/mechanism/DoorDynamics.cpp"
  "${SOURCE_DIR}/mechanism/CryopodControl.cpp"
  "${SOURCE_DIR}/mechanism/CatalogIndex.cpp"
  "${SOURCE_DIR}/mechanism/CompatibilityPack.cpp"
  "${SOURCE_DIR}/mechanism/CompatibilityPolicy.cpp"
  "${SOURCE_DIR}/mechanism/CuratedCatalog.cpp"
  "${SOURCE_DIR}/mechanism/MechanismDefinition.cpp"
  "${SOURCE_DIR}/mechanism/MechanismFit.cpp"
  "${SOURCE_DIR}/mechanism/MechanismSemantics.cpp"
  "${SOURCE_DIR}/mechanism/MechanismState.cpp"
  "${SOURCE_DIR}/mechanism/MotionAudioPolicy.cpp"
  "${SOURCE_DIR}/mechanism/MotionPath.cpp"
  "${SOURCE_DIR}/mechanism/NativeSemanticRequest.cpp"
  "${SOURCE_DIR}/mechanism/PersistedStateStore.cpp"
)

add_library(ROCKInteractiveObjectsCore STATIC ${CORE_HEADERS} ${CORE_SOURCES})
target_compile_features(ROCKInteractiveObjectsCore PUBLIC cxx_std_23)
target_include_directories(ROCKInteractiveObjectsCore PUBLIC "${SOURCE_DIR}")
target_compile_options(ROCKInteractiveObjectsCore PRIVATE
  /sdl
  /utf-8
  /permissive-
  /Zc:__cplusplus
  /Zc:preprocessor
  /W4
)

add_library(ROCKInteractiveObjectsRuntimeSupport STATIC
  "${SOURCE_DIR}/runtime/NativeCollisionResolver.cpp"
  "${SOURCE_DIR}/runtime/NativeCollisionResolver.h"
  "${SOURCE_DIR}/runtime/NativeRuntimeGuard.cpp"
  "${SOURCE_DIR}/runtime/NativeRuntimeGuard.h"
)
target_compile_features(ROCKInteractiveObjectsRuntimeSupport PUBLIC cxx_std_23)
target_compile_definitions(ROCKInteractiveObjectsRuntimeSupport PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
)
target_include_directories(ROCKInteractiveObjectsRuntimeSupport PUBLIC
  "${SOURCE_DIR}"
)
target_compile_options(ROCKInteractiveObjectsRuntimeSupport PRIVATE
  /sdl
  /utf-8
  /permissive-
  /Zc:__cplusplus
  /Zc:preprocessor
  /W4
)

add_library(${PROJECT_NAME} SHARED
  "${SOURCE_DIR}/runtime/BobbleheadRuntime.cpp"
  "${SOURCE_DIR}/runtime/BobbleheadRuntime.h"
  "${SOURCE_DIR}/runtime/NativeActivation.cpp"
  "${SOURCE_DIR}/runtime/NativeActivation.h"
  "${SOURCE_DIR}/runtime/PrewarDoors.cpp"
  "${SOURCE_DIR}/runtime/PrewarDoors.h"
  "${SOURCE_DIR}/runtime/PrewarPropRuntime.cpp"
  "${SOURCE_DIR}/runtime/PrewarPropRuntime.h"
  "${SOURCE_DIR}/runtime/PresentedHandPoints.cpp"
  "${SOURCE_DIR}/runtime/PresentedHandPoints.h"
  "${SOURCE_DIR}/runtime/SpinnerRuntime.cpp"
  "${SOURCE_DIR}/runtime/SpinnerRuntime.h"
  "${SOURCE_DIR}/runtime/AuthoredScene.cpp"
  "${SOURCE_DIR}/runtime/AuthoredScene.h"
  "${SOURCE_DIR}/runtime/VaultConsoleAction.cpp"
  "${SOURCE_DIR}/runtime/VaultConsoleAction.h"
  "${SOURCE_DIR}/runtime/VaultDoorState.cpp"
  "${SOURCE_DIR}/runtime/VaultDoorState.h"
  "${SOURCE_DIR}/runtime/WorldInteractionRuntime.cpp"
  "${SOURCE_DIR}/runtime/WorldInteractionRuntime.h"
  "${SOURCE_DIR}/runtime/CryopodRuntime.cpp"
  "${SOURCE_DIR}/runtime/CryopodRuntime.h"
  "${SOURCE_DIR}/api/RockApiClient.cpp"
  "${SOURCE_DIR}/api/RockApiClient.h"
  "${SOURCE_DIR}/InteractiveObjectsMain.cpp"
  "${SOURCE_DIR}/PCH.h"
  "${SOURCE_DIR}/runtime/CompatibilityLoader.cpp"
  "${SOURCE_DIR}/runtime/CompatibilityLoader.h"
  "${SOURCE_DIR}/runtime/InteractiveObjectRuntime.cpp"
  "${SOURCE_DIR}/runtime/InteractiveObjectRuntime.h"
  "${SOURCE_DIR}/runtime/InteractiveObjectSerialization.cpp"
  "${SOURCE_DIR}/runtime/MotionAudioRuntime.cpp"
  "${SOURCE_DIR}/runtime/MotionAudioRuntime.h"
  "${SOURCE_DIR}/runtime/NativeOpenCloseHook.cpp"
  "${SOURCE_DIR}/runtime/NativeOpenCloseHook.h"
  "${SOURCE_DIR}/runtime/Serialization.cpp"
  "${SOURCE_DIR}/runtime/Serialization.h"
  "${SOURCE_DIR}/support/Logger.h"
  "${BUILD_DIR}/include/Version.h"
  "${BUILD_DIR}/version.rc"
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_definitions(${PROJECT_NAME} PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  NOMMNOSOUND
)
target_include_directories(${PROJECT_NAME} PRIVATE
  "${ROOT_DIR}/third_party/openvr"
  "${BUILD_DIR}/include"
  "${ROCK_INCLUDE_DIR}"
  "${RPS_FRAMEWORK_INCLUDE_DIR}"
  "${SOURCE_DIR}"
)

find_package(spdlog CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE
  ROCKInteractiveObjectsCore
  ROCKInteractiveObjectsRuntimeSupport
  CommonLibF4::CommonLibF4
  spdlog::spdlog
  shell32.lib
  version.lib
)

target_precompile_headers(${PROJECT_NAME} PRIVATE "${SOURCE_DIR}/PCH.h")
target_compile_options(${PROJECT_NAME} PRIVATE
  /sdl
  /utf-8
  /Zi
  /permissive-
  /Zc:__cplusplus
  /Zc:preprocessor
  /W4
  /wd4715
  "$<$<CONFIG:RELEASE>:/Zc:inline;/JMC-;/Ob3>"
)
target_link_options(${PROJECT_NAME} PRIVATE
  "/DEF:${SOURCE_DIR}/exports.def"
  "$<$<CONFIG:DEBUG>:/INCREMENTAL;/OPT:NOREF;/OPT:NOICF>"
  "$<$<CONFIG:RELEASE>:/INCREMENTAL:NO;/OPT:REF;/OPT:ICF;/DEBUG:FULL>"
)
string(REPLACE "/Ob2" "/Ob3" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

option(POST_BUILD_COPY_PLUGIN "Copy ROCK Interactive Objects to a mod root." OFF)
set(COPY_PLUGIN_BASE_PATH "" CACHE STRING "Semicolon-separated mod roots containing F4SE/Plugins.")
if(POST_BUILD_COPY_PLUGIN)
  if(COPY_PLUGIN_BASE_PATH STREQUAL "")
    message(FATAL_ERROR "COPY_PLUGIN_BASE_PATH is required when POST_BUILD_COPY_PLUGIN is enabled")
  endif()
  foreach(copy_path IN LISTS COPY_PLUGIN_BASE_PATH)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${copy_path}/F4SE/Plugins"
      COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${PROJECT_NAME}>" "${copy_path}/F4SE/Plugins/"
      COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${copy_path}/F4SE/Plugins/"
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${ROOT_DIR}/assets/Meshes" "${copy_path}/Meshes"
      COMMENT "Deploying ${PROJECT_NAME} to '${copy_path}'"
    )
  endforeach()
endif()

option(BUILD_ROCK_INTERACTIVE_OBJECTS_TESTS "Build focused ROCK Interactive Objects foundation tests." OFF)
if(BUILD_ROCK_INTERACTIVE_OBJECTS_TESTS)
  enable_testing()
  add_executable(WorldControlTests "${ROOT_DIR}/tests/WorldControlTests.cpp")
  target_compile_features(WorldControlTests PRIVATE cxx_std_23)
  target_include_directories(WorldControlTests PRIVATE "${BUILD_DIR}/include")
  target_link_libraries(WorldControlTests PRIVATE ROCKInteractiveObjectsCore)
  add_test(NAME WorldControlTests COMMAND "$<TARGET_FILE:WorldControlTests>")
  add_executable(CryopodControlTests "${ROOT_DIR}/tests/CryopodControlTests.cpp")
  target_compile_features(CryopodControlTests PRIVATE cxx_std_23)
  target_include_directories(CryopodControlTests PRIVATE "${BUILD_DIR}/include")
  target_link_libraries(CryopodControlTests PRIVATE ROCKInteractiveObjectsCore)
  add_test(NAME CryopodControlTests COMMAND "$<TARGET_FILE:CryopodControlTests>")
  add_executable(ROCKInteractiveObjectsCoreTests "${ROOT_DIR}/tests/MechanismCoreTests.cpp")
  target_compile_features(ROCKInteractiveObjectsCoreTests PRIVATE cxx_std_23)
  target_link_libraries(ROCKInteractiveObjectsCoreTests PRIVATE
    ROCKInteractiveObjectsCore
    ROCKInteractiveObjectsRuntimeSupport
  )
  target_compile_options(ROCKInteractiveObjectsCoreTests PRIVATE
    /sdl
    /utf-8
    /permissive-
    /Zc:__cplusplus
    /Zc:preprocessor
    /W4
  )
  add_test(NAME ROCKInteractiveObjectsCoreTests COMMAND "$<TARGET_FILE:ROCKInteractiveObjectsCoreTests>")
endif()

# Tests share build-fast but stay out of the default build, so building and deploying the
# plugin never compiles them. Build them with `--target build_tests`, then run ctest.
function(fo4dev_collect_targets directory result)
  get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
  get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
  foreach(child IN LISTS children)
    cmake_path(IS_PREFIX CMAKE_SOURCE_DIR "${child}" NORMALIZE child_is_ours)
    if(child_is_ours)
      fo4dev_collect_targets("${child}" child_targets)
      list(APPEND targets ${child_targets})
    endif()
  endforeach()
  set(${result} ${targets} PARENT_SCOPE)
endfunction()
fo4dev_collect_targets("${CMAKE_SOURCE_DIR}" fo4dev_targets)
add_custom_target(build_tests)
foreach(fo4dev_target IN LISTS fo4dev_targets)
  get_target_property(fo4dev_target_type ${fo4dev_target} TYPE)
  string(TOLOWER "${fo4dev_target}" fo4dev_target_name)
  if(fo4dev_target_name MATCHES "test" AND fo4dev_target_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|OBJECT_LIBRARY)$")
    set_target_properties(${fo4dev_target} PROPERTIES EXCLUDE_FROM_ALL TRUE)
    if(fo4dev_target_type STREQUAL "EXECUTABLE")
      add_dependencies(build_tests ${fo4dev_target})
    endif()
  endif()
endforeach()
