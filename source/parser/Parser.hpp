#pragma once

#include "parser/Node.hpp"

wx::Ref<Node> parse(wx::Span<wx::Byte> content, bool debugTokens = false);
