#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace skp2gltf {

std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name);
std::wstring ParentDir(const std::wstring& path);
std::wstring FileName(const std::wstring& path);
std::wstring FileStem(const std::wstring& path);
std::wstring LowerExtension(const std::wstring& path);

bool IsDirectory(const std::wstring& path);
bool FileExists(const std::wstring& path);
bool EnsureDirectory(const std::wstring& dir);
uint64_t FileSizeOrZero(const std::wstring& path);
bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out);
bool WriteFileBytes(const std::wstring& path, const void* data, size_t size);

std::wstring TempDirPath();
void ListSkpFilesRecursive(const std::wstring& dir, std::vector<std::wstring>& out);

}  // namespace skp2gltf
