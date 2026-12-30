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
