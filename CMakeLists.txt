cmake_minimum_required(VERSION 3.10)
set(CMAKE_CXX_STANDARD 17)

project(nira)

add_executable(nira
	"source/EntryPoint.cpp"
	"source/parser/Lexer.cpp"
	"source/parser/Node.cpp"
	"source/parser/NodeWriter.cpp"
	"source/parser/Type.cpp"
	"source/parser/TypeWriter.cpp"
	"source/parser/Parser.cpp"
	"source/analyzer/AnalyzerContext.cpp"
	"source/analyzer/PassResolve.cpp"
	"source/analyzer/PassTypeCheck.cpp"
	"source/analyzer/PassLowerClosure.cpp"
	"source/analyzer/PassRefCount.cpp"
	"source/analyzer/Analyzer.cpp"
	"source/generator/c/CGenerator.cpp"
	"source/File.cpp"
)

target_include_directories(nira PUBLIC
	"source"
	"vendor/wxcore/source"
)

add_subdirectory("vendor/wxcore")

target_link_libraries(nira PRIVATE wxcore)
