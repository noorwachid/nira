#include "Parser/DebugAst.h"
#include "Parser/Ast.h"
#include <cstdio>

struct NodePrinter {
	void print(Ref<Node> const& node) {
		switch (node->kind) {
			case NodeKind::IntLiteral:
				printf("%ld\n", cast<IntLiteral>(node)->value);
				break;

			case NodeKind::ListLiteral: {
				auto literal = cast<ListLiteral>(node);
				beginShape(literal->kind);
					addList("items", literal->items);
				endShape();
				break;
			}

			case NodeKind::BinOp: {
				auto binOp = cast<BinOp>(node);
				beginShape(node->kind);
					addValue("left", binOp->left);
					addValue("right", binOp->left);
				endShape();
				break;
			}

			case NodeKind::Unknown:
				printf("unknown\n");
				break;
		}
	}

	void beginShape(NodeKind kind) {
		printf("%s\n", enumCptr(kind));
		depth++;
	}

	void endShape() {
		depth--;
	}

	void addList(char const* key, List<Ref<Node>> const& listNode) {
		for (int i = 0; i < listNode.count(); i++) {
			indent();
			printf("- ");
			print(listNode[i]);
		}
	}

	void addValue(char const* key, Ref<Node> const& node) {
		indent();
		printf("%s: ", key);
		print(node);
	}

	void indent() {
		for (int i = 0; i < depth; i++) printf("  ");
	}

	template <typename T>
	T* cast(Ref<Node> const& node) {
		return static_cast<T*>(node.ptr());
	}

	int depth = 0;
};

void debugAst(Ref<Node> const& node) {
	NodePrinter printer;
	printer.print(node);
}
