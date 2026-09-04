cmake_minimum_required(VERSION 3.10)
set(CMAKE_CXX_STANDARD 17)

project(nira)

add_executable(nira
	"source/EntryPoint.cpp"
	"source/parser/Lexer.cpp"
	"source/parser/Ast.cpp"
	"source/parser/DebugAst.cpp"
	"source/File.cpp"
)

target_include_directories(nira PUBLIC
	"source"
	"vendor/wxcore/source"
)

add_subdirectory("vendor/wxcore")

target_link_libraries(nira PRIVATE wxcore)
