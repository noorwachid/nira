#include "analyzer/Analyzer.hpp"
#include "parser/Node.hpp"
#include "parser/Type.hpp"

struct Analyzer {
	wx::Ref<Type> type_Int;

	Analyzer() {
		type_Int = new UnitType("Int");
	}

	wx::Ref<Node> analyze(wx::Ref<Node> const& node) {
		if (node->kind == NodeKind::BinOp) {
			BinOp& n = as<BinOp>(node);
			n.left = analyze(n.left);
			n.right = analyze(n.right);

			if (!assignable(n.left->type, n.right->type)) {
				return node;
			}
			n.type = n.right->type;

		} else if (node->kind == NodeKind::IntLiteral) {
			node->type = type_Int;
		}
		return node;
	}

	template <typename T>
	T& as(wx::Ref<Node> const& base) {
		return *static_cast<T*>(base.ptr());
	}

	bool assignable(wx::Ref<Type> const& target, wx::Ref<Type> const& value) {
		return true;
	}
};

wx::Ref<Node> analyze(wx::Ref<Node> const& node) {
	Analyzer analyzer;
	return analyzer.analyze(node);
}

