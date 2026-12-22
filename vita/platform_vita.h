#pragma once
#include <string>
namespace uc {
inline constexpr const char* kVitaData = "ux0:data/umbrella";   // DATA/ (the user's own disc copy), bench.demo, saves/, bench.log
void vita_log_open(const char* path);   // stdout and stderr from here on
void vita_set_error_screen(void (*show)(const std::string&));   // called once with a fatal error's text
}
