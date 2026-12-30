cmake_minimum_required(VERSION 3.19)
project(c-gogdl VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Only Qt6 Core/Network are required (already used by Qartridge).
find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_library(cgogdl STATIC
	src/http.cpp
	src/inflate.cpp
	src/gzip.cpp
	src/auth.cpp
	src/content.cpp
	src/saves.cpp
	src/sync.cpp
	src/languages.cpp
	src/imports.cpp
	src/xdelta.cpp
	src/dependencies.cpp
	src/v1.cpp
	src/linux.cpp
)
target_include_directories(cgogdl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(cgogdl PUBLIC Qt6::Core Qt6::Network)

add_executable(c-gogdl src/main.cpp)
target_link_libraries(c-gogdl PRIVATE cgogdl)

enable_testing()
add_executable(gzip-test tests/gzip_test.cpp)
target_link_libraries(gzip-test PRIVATE cgogdl)
add_test(NAME gzip COMMAND gzip-test)

add_executable(sync-test tests/sync_test.cpp)
target_link_libraries(sync-test PRIVATE cgogdl)
add_test(NAME sync COMMAND sync-test)

add_executable(languages-test tests/languages_test.cpp)
target_link_libraries(languages-test PRIVATE cgogdl)
add_test(NAME languages COMMAND languages-test)

add_executable(xdelta-test tests/xdelta_test.cpp)
target_link_libraries(xdelta-test PRIVATE cgogdl)
add_test(NAME xdelta COMMAND xdelta-test ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures)

add_executable(content-test tests/content_test.cpp)
target_link_libraries(content-test PRIVATE cgogdl)
add_test(NAME content COMMAND content-test)
