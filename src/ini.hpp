// Reading and changing single settings in another program's INI file, keeping the rest as it was.
#pragma once

#include <string>

namespace vos {

bool iniHas(const std::string& text, const std::string& section, const std::string& key);
std::string iniGet(const std::string& text, const std::string& section, const std::string& key);  // "" if not there
std::string iniSet(const std::string& text, const std::string& section, const std::string& key, const std::string& value);

}  // namespace vos
