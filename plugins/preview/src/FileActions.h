#pragma once
#include <string>
#include <vector>

void PreviewRenameFile(const std::string &directory, const std::string &name, std::string &renamed);
void PreviewDeleteFiles(const std::vector<std::string> &paths, bool permanent);

#ifdef __APPLE__
bool PreviewMoveToMacTrash(const std::string &path, std::string &error);
#endif
