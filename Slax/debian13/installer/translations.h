#pragma once

#include <initializer_list>
#include <string>

bool useInstallerLocale(std::string locale);
const char *tr(const char *text);
std::string tr(const char *text,std::initializer_list<std::string> arguments);
