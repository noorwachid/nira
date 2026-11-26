#include "analyzer/Analyzer.hpp"
#include "analyzer/AnalyzerContext.hpp"
#include "analyzer/PassResolveDesugar.hpp"
#include "analyzer/PassTypeCheck.hpp"
#include "parser/Parser.hpp"
#include "File.hpp"
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

static wx::String getParentDirectory(wx::String const& path) {
	int lastSlash = -1;
	for (int i = path.count() - 1; i >= 0; i--) {
		if (path[i] == '/' || path[i] == '\\') {
			lastSlash = i;
			break;
		}
	}
	if (lastSlash <= 0) {
		return lastSlash == 0 ? "/" : ".";
	}
	return wx::String(lastSlash, path.ptr());
}

static bool directoryExists(wx::String const& path) {
	struct stat st;
	if (stat(path.cptr(), &st) != 0) return false;
	return S_ISDIR(st.st_mode);
}

static void loadImportedModules(AnalyzerContext& ctx, wx::Ref<Node> const& root, wx::String const& sourcePath) {
	if (sourcePath.isEmpty() || root == nullptr || root->kind != NodeKind::Source) return;

	wx::String baseDir = getParentDirectory(sourcePath);
	auto* src = static_cast<Source*>(root.ptr());

	for (int i = 0; i < src->body.count(); i++) {
		wx::Ref<Node> stmt = src->body[i];
		if (stmt == nullptr || stmt->kind != NodeKind::Import) continue;

		auto* imp = static_cast<Import*>(stmt.ptr());
		wx::String modKey = ctx.joinModulePath(imp->path);
		if (ctx.moduleScopes.has(modKey)) continue;

		wx::String modDir = baseDir;
		for (int p = 0; p < imp->path.count(); p++) {
			modDir.append("/");
			modDir.append(imp->path[p]);
		}

		if (!directoryExists(modDir)) continue;

		DIR* dir = opendir(modDir.cptr());
		if (dir == nullptr) continue;

		wx::Ref<Scope> modScope = ctx.getOrCreateModuleScope(imp->path);
		ModuleEntry entry;
		entry.fullName = modKey;
		entry.path = imp->path;
		entry.scope = modScope;

		struct dirent* ent;
		while ((ent = readdir(dir)) != nullptr) {
			wx::String fileName(ent->d_name);
			if (!fileName.endsWith(".nira")) continue;

			wx::String fullFile = modDir;
			fullFile.append("/");
			fullFile.append(fileName);

			wx::List<wx::Byte> content = readFile(fullFile);
			if (content.isEmpty()) continue;

			wx::Ref<Node> modAst = parse(content.toSpan(), false);
			if (modAst != nullptr) {
				entry.astRoots.append(modAst);
			}
		}
		closedir(dir);

		PassResolveDesugar resolvePass(ctx);
		PassTypeCheck typePass(ctx);
		for (int a = 0; a < entry.astRoots.count(); a++) {
			resolvePass.registerModuleRoot(modScope, imp->path, entry.astRoots[a]);
		}
		for (int a = 0; a < entry.astRoots.count(); a++) {
			typePass.registerModuleTypes(modScope, entry.astRoots[a]);
		}
		// Infer module-level `var x = 10` types inside each module AST
		for (int a = 0; a < entry.astRoots.count(); a++) {
			if (entry.astRoots[a]->kind == NodeKind::Source) {
				auto* modSrc = static_cast<Source*>(entry.astRoots[a].ptr());
				for (int s = 0; s < modSrc->body.count(); s++) {
					wx::Ref<Node> mStmt = modSrc->body[s];
					if (mStmt != nullptr && mStmt->kind == NodeKind::Decl) {
						auto* dl = static_cast<Decl*>(mStmt.ptr());
						wx::Ref<SymbolInfo> sym = modScope->lookupLocal(dl->symbol);
						if (sym != nullptr && sym->type == nullptr && dl->value != nullptr) {
							if (dl->value->kind == NodeKind::IntLiteral) sym->type = ctx.typeInt;
							else if (dl->value->kind == NodeKind::FloatLiteral) sym->type = ctx.typeFloat;
							else if (dl->value->kind == NodeKind::BoolLiteral) sym->type = ctx.typeBool;
							else if (dl->value->kind == NodeKind::StringLiteral) sym->type = ctx.typeString;
						}
					}
				}
			}
		}

		ctx.loadedModules.append(entry);
	}
}

AnalysisResult analyzeWithDiagnostics(wx::Ref<Node> const& node, wx::String const& sourcePath) {
	AnalysisResult result;
	result.root = node;
	if (node == nullptr) return result;

	AnalyzerContext ctx;

	// Discover and register imported modules if sourcePath is provided
	loadImportedModules(ctx, node, sourcePath);

	// Pass 1: Symbol collection, name resolution & desugaring
	PassResolveDesugar resolvePass(ctx);
	result.root = resolvePass.run(result.root);

	// Pass 2: Type checking & inference
	PassTypeCheck typePass(ctx);
	result.root = typePass.run(result.root);

	result.errors = ctx.errors;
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
