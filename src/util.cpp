#include "util.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

namespace skp2gltf {

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], n, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
  return out;
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
  if (dir.empty()) return name;
  wchar_t last = dir[dir.size() - 1];
  if (last == L'\\' || last == L'/') return dir + name;
  return dir + L"\\" + name;
}

std::wstring ParentDir(const std::wstring& path) {
  size_t pos = path.find_last_of(L"\\/");
  if (pos == std::wstring::npos) return std::wstring();
  return path.substr(0, pos);
}

std::wstring FileName(const std::wstring& path) {
  size_t pos = path.find_last_of(L"\\/");
  if (pos == std::wstring::npos) return path;
  return path.substr(pos + 1);
}

std::wstring FileStem(const std::wstring& path) {
  std::wstring name = FileName(path);
  size_t pos = name.find_last_of(L'.');
  if (pos == std::wstring::npos || pos == 0) return name;
  return name.substr(0, pos);
}

std::wstring LowerExtension(const std::wstring& path) {
  std::wstring name = FileName(path);
  size_t pos = name.find_last_of(L'.');
  if (pos == std::wstring::npos) return std::wstring();
  std::wstring ext = name.substr(pos);
  for (size_t i = 0; i < ext.size(); ++i) ext[i] = (wchar_t)towlower(ext[i]);
  return ext;
}

bool IsDirectory(const std::wstring& path) {
  DWORD attrs = GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::wstring& path) {
  DWORD attrs = GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool EnsureDirectory(const std::wstring& dir) {
  if (dir.empty() || IsDirectory(dir)) return true;
  std::wstring parent = ParentDir(dir);
  if (!parent.empty() && parent != dir && !IsDirectory(parent)) {
    if (!EnsureDirectory(parent)) return false;
  }
  if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
  return IsDirectory(dir);
}

uint64_t FileSizeOrZero(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA fad;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
  ULARGE_INTEGER li;
  li.LowPart = fad.nFileSizeLow;
  li.HighPart = fad.nFileSizeHigh;
  return li.QuadPart;
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
  out.clear();
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
  _fseeki64(f, 0, SEEK_END);
  __int64 size = _ftelli64(f);
  _fseeki64(f, 0, SEEK_SET);
  if (size < 0) {
    fclose(f);
    return false;
  }
  out.resize((size_t)size);
  size_t got = size > 0 ? fread(out.data(), 1, (size_t)size, f) : 0;
  fclose(f);
  out.resize(got);
  return got == (size_t)size;
}

bool WriteFileBytes(const std::wstring& path, const void* data, size_t size) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
  size_t written = size > 0 ? fwrite(data, 1, size, f) : 0;
  int closeRc = fclose(f);
  return written == size && closeRc == 0;
}

std::wstring TempDirPath() {
  wchar_t buf[MAX_PATH + 2];
  DWORD n = GetTempPathW(MAX_PATH + 2, buf);
  if (n == 0 || n >= MAX_PATH + 2) return L".\\";
  return std::wstring(buf, n);
}

void ListSkpFilesRecursive(const std::wstring& dir, std::vector<std::wstring>& out) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
      ListSkpFilesRecursive(JoinPath(dir, fd.cFileName), out);
    } else {
      if (LowerExtension(fd.cFileName) == L".skp") out.push_back(JoinPath(dir, fd.cFileName));
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

}  // namespace skp2gltf
