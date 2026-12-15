#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace ApplicationIdentity {
std::string product();
std::string desktopId(bool source=false);
std::wstring taskbarId();
void initializeProcess();
void setLauncher(const std::filesystem::path &);
std::filesystem::path iconPathForLauncher(const std::filesystem::path &);
bool applyWindowsWindow(std::uintptr_t);
void clearWindowsWindow(std::uintptr_t);
bool applyWindowsShortcut(void *shellLink,const std::filesystem::path &target);
bool ownsWindowsShortcut(void *shellLink);
bool matchesWindowsShortcut(void *shellLink,const std::filesystem::path &target);
void applyX11Window(void *display,unsigned long window);
}
