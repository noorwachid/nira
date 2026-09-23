#pragma once

#include "wx/core/Ref.hpp"
#include "wx/core/String.hpp"
#include "parser/Type.hpp"

wx::String typeToString(wx::Ref<Type> const& type);
