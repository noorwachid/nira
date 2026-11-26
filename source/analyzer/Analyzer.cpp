#include "analyzer/Analyzer.hpp"
#include "analyzer/AnalyzerContext.hpp"
#include "analyzer/PassResolve.hpp"
#include "analyzer/PassTypeCheck.hpp"
#include "parser/Parser.hpp"
#include "File.hpp"
#include <cstdio>

static void loadImportedModulesFromAst(AnalyzerContext& ctx, wx::Ref<Node> const& root, wx::String const& baseDir) {
	if (baseDir.isEmpty() || root == nullptr || root->kind != NodeKind::Source) return;

	auto* src = static_cast<Source*>(root.ptr());
	for (int i = 0; i < src->body.count(); i++) {
		wx::Ref<Node> stmt = src->body[i];
		if (stmt == nullptr || stmt->kind != NodeKind::Import) continue;

		auto* imp = static_cast<Import*>(stmt.ptr());
		wx::String modKey = ctx.joinModulePath(imp->path);
		if (ctx.moduleScopes.has(modKey)) continue;

		wx::String modDir = baseDir;
		for (int p = 0; p < imp->path.count(); p++) {
			if (!modDir.endsWith("/") && !modDir.endsWith("\\")) {
				modDir.append("/");
			}
			modDir.append(imp->path[p]);
		}

		if (!isDirectory(modDir)) continue;

		wx::List<wx::String> niraFiles = listNiraFilesInDir(modDir);
		wx::Ref<Scope> modScope = ctx.getOrCreateModuleScope(imp->path);

		ModuleEntry entry;
		entry.fullName = modKey;
		entry.path = imp->path;
		entry.scope = modScope;

		for (int f = 0; f < niraFiles.count(); f++) {
			wx::List<wx::Byte> content = readFile(niraFiles[f]);
			if (content.isEmpty()) continue;

			wx::Ref<Node> modAst = parse(content.toSpan(), false);
			if (modAst != nullptr) {
				entry.astRoots.append(modAst);
				entry.filePaths.append(niraFiles[f]);
			}
		}

		// Recursively discover imports inside this module before appending so dependencies come first
		for (int a = 0; a < entry.astRoots.count(); a++) {
			loadImportedModulesFromAst(ctx, entry.astRoots[a], baseDir);
		}

		ctx.loadedModules.append(entry);
	}
}

ModuleAnalysisResult analyzeModuleWithDiagnostics(wx::List<ModuleSourceInput> const& files, wx::String const& baseDir) {
	ModuleAnalysisResult result;
	result.files = files;

	wx::List<wx::Ref<Node>> rootAsts;
	wx::List<wx::String> rootPaths;
	for (int i = 0; i < files.count(); i++) {
		if (files[i].root != nullptr) {
			rootAsts.append(files[i].root);
			rootPaths.append(files[i].filePath);
		}
	}
	if (rootAsts.isEmpty()) return result;

	AnalyzerContext ctx;

	// Discover and parse all imported modules recursively
	for (int i = 0; i < rootAsts.count(); i++) {
		loadImportedModulesFromAst(ctx, rootAsts[i], baseDir);
	}

	// Pass 1: Predeclare symbols across all modules, then resolve & desugar per file
	PassResolve resolvePass(ctx);
	for (int i = 0; i < ctx.loadedModules.count(); i++) {
		ModuleEntry const& m = ctx.loadedModules[i];
		resolvePass.predeclareModuleFiles(m.scope, m.path, m.astRoots, m.filePaths);
	}
	wx::List<wx::String> emptyMod;
	resolvePass.predeclareModuleFiles(ctx.rootScope, emptyMod, rootAsts, rootPaths);

	for (int i = 0; i < ctx.loadedModules.count(); i++) {
		ModuleEntry const& m = ctx.loadedModules[i];
		resolvePass.resolveModuleFiles(m.scope, m.astRoots, m.filePaths);
	}
	resolvePass.resolveModuleFiles(ctx.rootScope, rootAsts, rootPaths);

	// Pass 2: Populate signatures across all modules, then typecheck dependencies first, then root module
	PassTypeCheck typePass(ctx);
	for (int i = 0; i < ctx.loadedModules.count(); i++) {
		ModuleEntry const& m = ctx.loadedModules[i];
		typePass.populateModuleSignatures(m.scope.ptr(), m.astRoots);
	}
	typePass.populateModuleSignatures(ctx.rootScope.ptr(), rootAsts);

	for (int i = 0; i < ctx.loadedModules.count(); i++) {
		ModuleEntry const& m = ctx.loadedModules[i];
		typePass.checkModuleFiles(m.scope.ptr(), m.astRoots, m.filePaths);
	}
	typePass.checkModuleFiles(ctx.rootScope.ptr(), rootAsts, rootPaths);

	result.errors = ctx.errors;
	return result;
}

AnalysisResult analyzeWithDiagnostics(wx::Ref<Node> const& node, wx::String const& sourcePath) {
	AnalysisResult result;
	result.root = node;
	if (node == nullptr) return result;

	wx::String baseDir;
	if (!sourcePath.isEmpty()) {
		baseDir = isDirectory(sourcePath) ? stripTrailingSlashes(sourcePath) : getParentDirectory(sourcePath);
	}

	wx::List<ModuleSourceInput> inputs;
	inputs.append(ModuleSourceInput{sourcePath, node});

	ModuleAnalysisResult modRes = analyzeModuleWithDiagnostics(inputs, baseDir);
	if (!modRes.files.isEmpty()) {
		result.root = modRes.files[0].root;
	}
	result.errors = modRes.errors;
	return result;
}

wx::Ref<Node> analyze(wx::Ref<Node> const& node) {
	AnalysisResult result = analyzeWithDiagnostics(node);
	for (int i = 0; i < result.errors.count(); i++) {
		SemanticError const& e = result.errors[i];
		Pos start = e.range.start;
		Pos end = e.range.end;
		printf("[SemanticError] %d,%d-%d,%d: %s\n", start.line + 1, start.column + 1, end.line + 1, end.column + 1, e.message.cptr());
	}
	return result.root;
}
