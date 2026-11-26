#pragma once

#include "wx/core/String.hpp"
#include "wx/core/List.hpp"

wx::List<wx::Byte> readFile(wx::String const& path);

bool isDirectory(wx::String const& path);

wx::String stripTrailingSlashes(wx::String const& path);

wx::String getParentDirectory(wx::String const& path);

wx::List<wx::String> listNiraFilesInDir(wx::String const& dirPath);
