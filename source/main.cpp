#include "parser/lexer.h"
#include "wx/string.h"
#include <cstdint>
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

	Array<uint8_t> content = Array<uint8_t>::Repeated(fileSize, 0);
	fread(content.ptr(), sizeof(uint8_t), fileSize, file);
	fclose(file);

	Array<Token> tokens = lex(StringSpan(content.count(), content.ptr()));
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
