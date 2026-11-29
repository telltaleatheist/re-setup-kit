#pragma once
// A test's path as a file:/// address, as the kit takes them (file:/// only): file:///C:/... on Windows, file:///home/...
// on POSIX ("file://" + a Windows path's generic_string() is file://C:/..., which the kit refuses).
#include <filesystem>
#include <string>

inline std::string file_url(const std::filesystem::path& p) {
  const std::string g = p.generic_string();
  return (g.rfind('/', 0) == 0 ? "file://" : "file:///") + g;
}
