#include "File.hpp"
#include "parser/Node.hpp"
#include "parser/NodeWriter.hpp"
#include "parser/Lexer.hpp"
#include "parser/Parser.hpp"
#include "analyzer/Analyzer.hpp"
#include "generator/c/CGenerator.hpp"
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static void printSemanticErrors(wx::List<SemanticError> const& errors, wx::String const& singleFilePath = "") {
	for (int i = 0; i < errors.count(); i++) {
		SemanticError const& e = errors[i];
		Pos start = e.range.start;
		Pos end = e.range.end;
		if (!e.filePath.isEmpty() && e.filePath != singleFilePath) {
			printf("[SemanticError] %s:%d,%d-%d,%d: %s\n",
				e.filePath.cptr(), start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
		} else {
			printf("[SemanticError] %d,%d-%d,%d: %s\n",
				start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
		}
	}
}

struct BuildOptions {
	wx::String path;
	wx::String outPath;
	bool emitAst = false;
	AstStage astStage = AstStage::RefCount;
	bool emitC = false;
	wx::List<wx::String> linkLibs;
};

static bool parseAstStage(wx::String const& name, AstStage& outStage) {
	if (name == "parse" || name == "parser" || name == "parsed") {
		outStage = AstStage::Parse;
		return true;
	}
	if (name == "resolve" || name == "resolved") {
		outStage = AstStage::Resolve;
		return true;
	}
	if (name == "typecheck" || name == "type" || name == "check" || name == "typed") {
		outStage = AstStage::TypeCheck;
		return true;
	}
	if (name == "closure" || name == "lower" || name == "lower-closure") {
		outStage = AstStage::Closure;
		return true;
	}
	if (name == "refcount" || name == "rc" || name == "final") {
		outStage = AstStage::RefCount;
		return true;
	}
	if (name == "all") {
		outStage = AstStage::All;
		return true;
	}
	return false;
}

static bool writeTextFile(wx::String const& path, wx::String const& text) {
	FILE* f = fopen(path.cptr(), "w");
	if (f == nullptr) {
		fprintf(stderr, "cannot open output file %s\n", path.cptr());
		return false;
	}
	fwrite(text.ptr(), 1, (size_t)text.count(), f);
	fclose(f);
	return true;
}

static bool isExecutableFile(wx::String const& path) {
	struct stat st;
	if (stat(path.cptr(), &st) != 0) return false;
	if (!S_ISREG(st.st_mode)) return false;
	return access(path.cptr(), X_OK) == 0;
}

static wx::String findExecutableInPath(char const* name) {
	char const* pathEnv = getenv("PATH");
	if (pathEnv != nullptr) {
		wx::String envStr(pathEnv);
		int start = 0;
		while (start <= envStr.count()) {
			int colon = start;
			while (colon < envStr.count() && envStr[colon] != ':') colon++;
			wx::String dir(colon - start, envStr.ptr() + start);
			if (dir.isEmpty()) dir = ".";
			wx::String full = dir;
			if (!full.endsWith("/")) full.append("/");
			full.append(name);
			if (isExecutableFile(full)) return full;
			start = colon + 1;
		}
	}
	char const* fallbackDirs[] = {"/usr/local/bin", "/usr/bin", "/bin"};
	for (int i = 0; i < 3; i++) {
		wx::String full(fallbackDirs[i]);
		full.append("/");
		full.append(name);
		if (isExecutableFile(full)) return full;
	}
	return "";
}

static wx::String findCCompiler() {
	char const* candidates[] = {"tcc", "gcc", "clang"};
	for (int i = 0; i < 3; i++) {
		wx::String found = findExecutableInPath(candidates[i]);
		if (!found.isEmpty()) return found;
	}
	return "";
}

static bool compileCWithExecv(
	wx::String const& cCode,
	wx::String const& outBinPath,
	wx::List<wx::String> const& linkLibs
) {
	wx::String compiler = findCCompiler();
	if (compiler.isEmpty()) {
		fprintf(stderr, "error: no C compiler found (tried tcc, gcc, clang)\n");
		return false;
	}

	char tmpTemplate[] = "/tmp/nira_XXXXXX.c";
	int fd = mkstemps(tmpTemplate, 2);
	if (fd < 0) {
		fprintf(stderr, "error: failed to create temporary C file\n");
		return false;
	}

	size_t total = (size_t)cCode.count();
	size_t written = 0;
	while (written < total) {
		ssize_t n = write(fd, cCode.ptr() + written, total - written);
		if (n <= 0) {
			close(fd);
			unlink(tmpTemplate);
			fprintf(stderr, "error: failed to write temporary C file\n");
			return false;
		}
		written += (size_t)n;
	}
	close(fd);

	wx::List<wx::String> linkFlags;
	for (int i = 0; i < linkLibs.count(); i++) {
		wx::String flag("-l");
		flag.append(linkLibs[i]);
		linkFlags.append(flag);
	}

	pid_t pid = fork();
	if (pid < 0) {
		unlink(tmpTemplate);
		fprintf(stderr, "error: fork failed\n");
		return false;
	}
	if (pid == 0) {
		wx::List<char*> argv;
		argv.append(const_cast<char*>(compiler.cptr()));
		argv.append(tmpTemplate);
		argv.append(const_cast<char*>("-o"));
		argv.append(const_cast<char*>(outBinPath.cptr()));
		argv.append(const_cast<char*>("-lm"));
		for (int i = 0; i < linkFlags.count(); i++) {
			argv.append(const_cast<char*>(linkFlags[i].cptr()));
		}
		argv.append(nullptr);
		execv(compiler.cptr(), argv.ptr());
		perror("execv");
		_exit(127);
	}

	int status = 0;
	if (waitpid(pid, &status, 0) < 0) {
		unlink(tmpTemplate);
		return false;
	}
	unlink(tmpTemplate);
	return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void dumpAstFiles(
	char const* stageName,
	wx::List<ModuleSourceInput> const& files,
	wx::List<ModuleSourceInput> const& importedFiles,
	void* userData
) {
	(void)importedFiles;
	auto* opts = static_cast<BuildOptions const*>(userData);
	if (opts != nullptr && opts->astStage == AstStage::All) {
		printf("=== AST Stage: %s ===\n", stageName);
	}
	for (int i = 0; i < files.count(); i++) {
		if (files.count() > 1) {
			printf("=== %s ===\n", files[i].filePath.cptr());
		}
		writeNode(files[i].root);
	}
}

static int emitOutput(
	BuildOptions const& opts,
	wx::List<ModuleSourceInput> const& files,
	wx::List<ModuleSourceInput> const& importedFiles,
	bool singleFile
) {
	if (opts.emitC) {
		wx::String cCode = singleFile
			? generateCCode(files[0].root, importedFiles)
			: generateCCode(files, importedFiles);
		if (!opts.outPath.isEmpty()) {
			return writeTextFile(opts.outPath, cCode) ? 0 : 1;
		}
		if (opts.emitAst) printf("\n/* === Generated C === */\n");
		printf("%s", cCode.cptr());
		return 0;
	}

	bool compileBinary = !opts.emitAst || (!opts.outPath.isEmpty() && opts.astStage == AstStage::RefCount);
	if (compileBinary) {
		wx::String cCode = singleFile
			? generateCCode(files[0].root, importedFiles)
			: generateCCode(files, importedFiles);
		wx::String binOut = opts.outPath.isEmpty() ? wx::String("a.out") : opts.outPath;
		return compileCWithExecv(cCode, binOut, opts.linkLibs) ? 0 : 1;
	}
	return 0;
}

int build(BuildOptions const& opts) {
	wx::String const& path = opts.path;
	if (path.isEmpty()) {
		fprintf(stderr, "error: no input file or directory specified\n");
		return 1;
	}

	bool needCodegen = opts.emitC || !opts.emitAst || (!opts.outPath.isEmpty() && opts.astStage == AstStage::RefCount);
	AstStage stopStage = needCodegen ? AstStage::RefCount : opts.astStage;
	AstStageCallback stageCb = opts.emitAst ? dumpAstFiles : nullptr;
	void* stageUserData = opts.emitAst ? const_cast<BuildOptions*>(&opts) : nullptr;

	if (isDirectory(path)) {
		wx::String dirPath = stripTrailingSlashes(path);
		wx::List<wx::String> niraFiles = listNiraFilesInDir(dirPath);
		if (niraFiles.isEmpty()) {
			printf("no .nira files found in %s\n", dirPath.cptr());
			return 1;
		}

		wx::List<ModuleSourceInput> inputs;
		for (int i = 0; i < niraFiles.count(); i++) {
			wx::List<wx::Byte> content = readFile(niraFiles[i]);
			if (content.isEmpty()) continue;
			wx::Ref<Node> node = parse(content.toSpan(), false);
			if (node != nullptr) {
				inputs.append(ModuleSourceInput{niraFiles[i], node, {}});
			}
		}
		if (inputs.isEmpty()) {
			return 1;
		}

		ModuleAnalysisResult res = analyzeModuleWithDiagnostics(inputs, dirPath, stopStage, stageCb, stageUserData);
		if (!res.errors.isEmpty()) {
			printSemanticErrors(res.errors);
			return 1;
		}

		return emitOutput(opts, res.files, res.importedFiles, false);
	}

	wx::List<wx::Byte> content = readFile(path);
	if (content.isEmpty()) {
		return 1;
	}

	wx::Ref<Node> node = parse(content.toSpan());
	AnalysisResult res = analyzeWithDiagnostics(node, path, stopStage, stageCb, stageUserData);

	if (!res.errors.isEmpty()) {
		printSemanticErrors(res.errors, path);
		return 1;
	}

	wx::List<ModuleSourceInput> singleFiles;
	singleFiles.append(ModuleSourceInput{path, res.root, {}});
	return emitOutput(opts, singleFiles, res.importedFiles, true);
}

static void printUsage() {
	printf("Usage: nira [options] <file_or_dir>\n");
	printf("Options:\n");
	printf("  -o <path>                 Output binary (default: a.out) or C file with --c\n");
	printf("  -l <lib>, --c-library <lib>  Link system C library (e.g. raylib)\n");
	printf("  --c, --emit-c             Emit C source code instead of compiling binary\n");
	printf("  --ast, --emit-ast[=STAGE] Dump AST at stage: parse, resolve, typecheck, closure, refcount, all\n");
}

int main(int argc, char** argv) {
	BuildOptions opts;
	for (int i = 1; i < argc; i++) {
		wx::String arg(argv[i]);
		if (arg == "-h" || arg == "--help") {
			printUsage();
			return 0;
		} else if (arg == "--c" || arg == "--emit-c") {
			opts.emitC = true;
		} else if (arg == "--ast" || arg == "--emit-ast") {
			opts.emitAst = true;
			opts.astStage = AstStage::RefCount;
			if (i + 1 < argc) {
				AstStage parsedStage;
				if (parseAstStage(wx::String(argv[i + 1]), parsedStage)) {
					opts.astStage = parsedStage;
					i++;
				}
			}
		} else if (arg.startsWith("--emit-ast=") || arg.startsWith("--ast=")) {
			opts.emitAst = true;
			int eqPos = arg.startsWith("--emit-ast=") ? 11 : 6;
			wx::String stageName(arg.count() - eqPos, arg.ptr() + eqPos);
			if (!parseAstStage(stageName, opts.astStage)) {
				fprintf(stderr, "error: unknown AST stage '%s' (expected: parse, resolve, typecheck, closure, refcount, all)\n",
					stageName.cptr());
				return 1;
			}
		} else if ((arg == "-l" || arg == "--c-library") && i + 1 < argc) {
			opts.linkLibs.append(argv[++i]);
		} else if (arg.startsWith("-l") && arg.count() > 2) {
			opts.linkLibs.append(wx::String(arg.count() - 2, arg.ptr() + 2));
		} else if (arg.startsWith("--c-library=")) {
			opts.linkLibs.append(wx::String(arg.count() - 12, arg.ptr() + 12));
		} else if (arg == "-o" && i + 1 < argc) {
			opts.outPath = argv[++i];
		} else {
			opts.path = arg;
		}
	}

	return build(opts);
}
