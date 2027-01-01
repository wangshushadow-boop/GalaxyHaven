cmake_minimum_required(VERSION 3.20)
project(GalaxyHavenTests LANGUAGES CXX)

enable_testing()
find_package(GameTools CONFIG REQUIRED COMPONENTS Inventory Math Planet Terrain Action Combat Economy Skill Building Crafting Destruction Voxel Resource
    PATHS "${GAMETOOLS_INSTALL}" NO_DEFAULT_PATH)
add_library(game_rules INTERFACE)
target_include_directories(game_rules INTERFACE ../Source/GalaxyHavenGameplay/Private)
target_link_libraries(game_rules INTERFACE GameTools::GameTools)
if(MSVC)
    target_compile_options(game_rules INTERFACE /utf-8)
endif()

add_executable(transit_test transit_test.cpp)
target_include_directories(transit_test PRIVATE ../Source/GalaxyHavenGameplay/Public ../Source/GalaxyHavenServer/Private)
target_link_libraries(transit_test PRIVATE game_rules)
add_test(NAME GalaxyHaven.Galaxy.Transit COMMAND transit_test)

add_executable(farm_test farm_test.cpp)
target_link_libraries(farm_test PRIVATE game_rules)
add_test(NAME GalaxyHaven.Production.Farm COMMAND farm_test)

add_executable(wood_transfer_test wood_transfer_test.cpp)
target_link_libraries(wood_transfer_test PRIVATE game_rules)
add_test(NAME GalaxyHaven.Inventory.WoodTransfer COMMAND wood_transfer_test)

add_executable(gametools_install_test gametools_install_test.cpp)
target_link_libraries(gametools_install_test PRIVATE game_rules)
add_test(NAME GalaxyHaven.GameTools.InstalledAPI COMMAND gametools_install_test)

add_library(galaxy_map STATIC ../Source/GalaxyHavenGameplay/Private/Galaxy/GalaxyMap.cpp)
target_link_libraries(galaxy_map PUBLIC game_rules)
add_executable(galaxy_test galaxy_test.cpp)
target_link_libraries(galaxy_test PRIVATE galaxy_map)
add_test(NAME GalaxyHaven.Galaxy.Map COMMAND galaxy_test)

add_executable(galaxy_export ../Scripts/galaxy_export.cpp)
target_link_libraries(galaxy_export PRIVATE galaxy_map)
add_test(NAME GalaxyHaven.Galaxy.Export COMMAND galaxy_export 2026 4)
add_test(NAME GalaxyHaven.Galaxy.InvalidSeed COMMAND galaxy_export 4294967296 1)
set_tests_properties(GalaxyHaven.Galaxy.InvalidSeed PROPERTIES WILL_FAIL TRUE)
