cmake_minimum_required(VERSION 3.10)
set(CMAKE_CXX_STANDARD 17)

project(nira)

add_executable(nira
	"source/main.cpp"
	"source/parser/lexer.cpp"
)

target_include_directories(nira PUBLIC
	"source"
	"vendor/wx/source"
)

add_subdirectory("vendor/wx")

target_link_libraries(nira PUBLIC
	wx
)
