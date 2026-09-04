#pragma once

#include "wx/core/String.hpp"
#include "wx/core/List.hpp"

wx::List<wx::Byte> readFile(wx::String const& path);
