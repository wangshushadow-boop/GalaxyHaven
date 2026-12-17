cmake_minimum_required(VERSION 3.20)
project(GalaxyHavenTests LANGUAGES CXX)

enable_testing()
add_executable(wood_transfer_test wood_transfer_test.cpp)
target_compile_features(wood_transfer_test PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(wood_transfer_test PRIVATE /utf-8)
endif()
target_include_directories(wood_transfer_test PRIVATE
    ../Source/GalaxyHavenGameplay/Private "${GAMETOOLS_INSTALL}/include")
target_link_libraries(wood_transfer_test PRIVATE
    "${GAMETOOLS_INSTALL}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}GameTools${CMAKE_STATIC_LIBRARY_SUFFIX}")
add_test(NAME GalaxyHaven.Inventory.WoodTransfer COMMAND wood_transfer_test)
