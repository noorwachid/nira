#include "Parser/Lexer.h"
#include "Wx/String.h"
#include <cstdio>


void build(String const& path) {
	if (path.isEmpty()) {
		printf("missing path\n");
		return;
	}

	FILE* file = fopen(path.c(), "r");
	if (file == nullptr) {
		printf("cannot open %s\n", path.c());
		return;
	}

	fseek(file, 0, SEEK_END);
	int fileSize = ftell(file);
	fseek(file, 0, SEEK_SET);

	List<Byte> content;
	content.reserve(fileSize);
	for (int i = 0; i < fileSize; i++) content.append(0);

	fread(content.ptr(), sizeof(Byte), fileSize, file);
	fclose(file);

	List<Token> tokens = lex(content.span());
	for (int i = 0; i < tokens.count(); i++) {
		Token const& token = tokens[i];
		printf("- %s: '%.*s'\n", enum_c(token.kind), token.content.count(), token.content.ptr());
	}
}
int main(int argc, char** argv) {
	String path;
	for (int i = 1; i < argc; i++) {
		path = argv[i];
	}

	build(path);

	return 0;
}
