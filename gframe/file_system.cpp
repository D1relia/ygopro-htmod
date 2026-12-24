#include "config.h"
#include "file_system.h"
#include "bufferio.h"
#include <cerrno>

FILE* mywfopen(const wchar_t* filename, const char* mode) {
	FILE* fp{};
#ifdef _WIN32
	wchar_t wmode[20]{};
	BufferIO::CopyCharArray(mode, wmode);
	fp = _wfopen(filename, wmode);
#else
	char fname[1024]{};
	BufferIO::EncodeUTF8(filename, fname);
	fp = std::fopen(fname, mode);
#endif
	return fp;
}

#ifdef _WIN32

#include <Windows.h>
#include <shellapi.h>

void FileSystem::SafeFileName(wchar_t* wfile) {
	while((wfile = std::wcspbrk(wfile, L"<>:\"/\\|?*")) != nullptr)
		*wfile++ = L'_';
}

bool FileSystem::IsFileExists(const wchar_t* wfile) {
	DWORD attr = GetFileAttributesW(wfile);
	return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool FileSystem::IsFileExists(const char* file) {
	wchar_t wfile[1024];
	BufferIO::DecodeUTF8(file, wfile);
	return IsFileExists(wfile);
}

bool FileSystem::IsDirExists(const wchar_t* wdir) {
	DWORD attr = GetFileAttributesW(wdir);
	return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool FileSystem::IsDirExists(const char* dir) {
	wchar_t wdir[1024];
	BufferIO::DecodeUTF8(dir, wdir);
	return IsDirExists(wdir);
}

bool FileSystem::MakeDir(const wchar_t* wdir) {
	return CreateDirectoryW(wdir, nullptr);
}

bool FileSystem::MakeDir(const char* dir) {
	wchar_t wdir[1024];
	BufferIO::DecodeUTF8(dir, wdir);
	return MakeDir(wdir);
}

bool FileSystem::Rename(const wchar_t* woldname, const wchar_t* wnewname) {
	return MoveFileW(woldname, wnewname);
}

bool FileSystem::Rename(const char* oldname, const char* newname) {
	wchar_t woldname[1024];
	wchar_t wnewname[1024];
	BufferIO::DecodeUTF8(oldname, woldname);
	BufferIO::DecodeUTF8(newname, wnewname);
	return Rename(woldname, wnewname);
}

bool FileSystem::DeleteDir(const wchar_t* wdir) {
	size_t len = std::wcslen(wdir);
	wchar_t pdir[1024 + 1]{};
	if(len >= 1024)
		return false;
	BufferIO::CopyWideString(wdir, pdir);
	// pFrom must be double-null terminated for SHFileOperationW
	// pdir[len] is already '\0' and pdir[len+1] is '\0' due to zero-init
	SHFILEOPSTRUCTW lpFileOp{};
	lpFileOp.hwnd = nullptr;
	lpFileOp.wFunc = FO_DELETE;
	lpFileOp.pFrom = pdir;
	lpFileOp.pTo = nullptr;
	lpFileOp.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
	return SHFileOperationW(&lpFileOp) == 0;
}

bool FileSystem::DeleteDir(const char* dir) {
	wchar_t wdir[1024];
	BufferIO::DecodeUTF8(dir, wdir);
	return DeleteDir(wdir);
}

bool FileSystem::RemoveFile(const wchar_t* wfile) {
	return DeleteFileW(wfile);
}

bool FileSystem::RemoveFile(const char* file) {
	wchar_t wfile[1024];
	BufferIO::DecodeUTF8(file, wfile);
	return RemoveFile(wfile);
}

void FileSystem::TraversalDir(const wchar_t* wpath, const std::function<void(const wchar_t*, bool)>& cb) {
	wchar_t findstr[1024];
	std::swprintf(findstr, sizeof findstr / sizeof findstr[0], L"%ls/*", wpath);
	WIN32_FIND_DATAW fdataw;
	HANDLE fh = FindFirstFileW(findstr, &fdataw);
	if(fh == INVALID_HANDLE_VALUE)
		return;
	do {
		if(std::wcscmp(fdataw.cFileName, L".") && std::wcscmp(fdataw.cFileName, L".."))
			cb(fdataw.cFileName, (fdataw.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
	} while(FindNextFileW(fh, &fdataw));
	FindClose(fh);
}

void FileSystem::TraversalDir(const char* path, const std::function<void(const char*, bool)>& cb) {
	wchar_t wpath[1024];
	BufferIO::DecodeUTF8(path, wpath);
	TraversalDir(wpath, [&cb](const wchar_t* wname, bool isdir) {
		char name[1024];
		BufferIO::EncodeUTF8(wname, name);
		cb(name, isdir);
	});
}

#else

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <string>

struct file_unit {
	std::string filename;
	bool is_dir;
};

inline bool TraversalDirSort(file_unit file1, file_unit file2) {
	if(file1.is_dir != file2.is_dir) {
		return file2.is_dir;
	} else {
		return file1.filename < file2.filename;
	}
}

void FileSystem::SafeFileName(wchar_t* wfile) {
	while((wfile = std::wcspbrk(wfile, L"/")) != nullptr)
		*wfile++ = L'_';
}

bool FileSystem::IsFileExists(const char* file) {
	struct stat fileStat;
	return (stat(file, &fileStat) == 0) && !S_ISDIR(fileStat.st_mode);
}

bool FileSystem::IsFileExists(const wchar_t* wfile) {
	char file[1024];
	BufferIO::EncodeUTF8(wfile, file);
	return IsFileExists(file);
}

bool FileSystem::IsDirExists(const char* dir) {
	struct stat fileStat;
	return (stat(dir, &fileStat) == 0) && S_ISDIR(fileStat.st_mode);
}

bool FileSystem::IsDirExists(const wchar_t* wdir) {
	char dir[1024];
	BufferIO::EncodeUTF8(wdir, dir);
	return IsDirExists(dir);
}

bool FileSystem::MakeDir(const char* dir) {
	return mkdir(dir, 0775) == 0;
}

bool FileSystem::MakeDir(const wchar_t* wdir) {
	char dir[1024];
	BufferIO::EncodeUTF8(wdir, dir);
	return MakeDir(dir);
}

bool FileSystem::Rename(const wchar_t* woldname, const wchar_t* wnewname) {
	char oldname[1024];
	char newname[1024];
	BufferIO::EncodeUTF8(woldname, oldname);
	BufferIO::EncodeUTF8(wnewname, newname);
	return Rename(oldname, newname);
}

bool FileSystem::Rename(const char* oldname, const char* newname) {
	return rename(oldname, newname) == 0;
}

bool FileSystem::DeleteDir(const wchar_t* wdir) {
	char dir[1024];
	BufferIO::EncodeUTF8(wdir, dir);
	return DeleteDir(dir);
}

bool FileSystem::DeleteDir(const char* dir) {
	bool success = true;
	TraversalDir(dir, [dir, &success](const char *name, bool isdir) {
		char full_path[1024];
		int len = std::snprintf(full_path, sizeof(full_path), "%s/%s", dir, name);
		if (len < 0 || len >= (int)(sizeof full_path)) {
			success = false;
			return;
		}
		if (isdir)
		{
			if(!DeleteDir(full_path))
				success = false;
		}
		else
		{
			if(unlink(full_path) != 0)
				success = false;
		}
	});
	if (rmdir(dir) != 0)
		success = false;
	return success;
}

bool FileSystem::RemoveFile(const wchar_t* wfile) {
	char file[1024];
	BufferIO::EncodeUTF8(wfile, file);
	return RemoveFile(file);
}

bool FileSystem::RemoveFile(const char* file) {
	return unlink(file) == 0;
}

void FileSystem::TraversalDir(const char* path, const std::function<void(const char*, bool)>& cb) {
	DIR* dir = nullptr;
	struct dirent* dirp = nullptr;
	if((dir = opendir(path)) == nullptr)
		return;
	struct stat fileStat;
	std::vector<file_unit> file_list;
	while((dirp = readdir(dir)) != nullptr) {
		file_unit funit;
		char fname[1024];
		int len = std::snprintf(fname, sizeof(fname), "%s/%s", path, dirp->d_name);
		if (len < 0 || len >= (int)(sizeof fname))
			continue;
		if (stat(fname, &fileStat) != 0)
			continue;
		funit.filename = std::string(dirp->d_name);
		funit.is_dir = S_ISDIR(fileStat.st_mode);
		if(funit.is_dir && (std::strcmp(dirp->d_name, ".") == 0
			|| std::strcmp(dirp->d_name, "..") == 0
			|| std::strcmp(dirp->d_name, ".git") == 0))
			continue;
		file_list.push_back(funit);
	}
	closedir(dir);
	std::sort(file_list.begin(), file_list.end(), TraversalDirSort);
	for (file_unit funit : file_list)
		cb(funit.filename.c_str(), funit.is_dir);
}

void FileSystem::TraversalDir(const wchar_t* wpath, const std::function<void(const wchar_t*, bool)>& cb) {
	char path[1024];
	BufferIO::EncodeUTF8(wpath, path);
	TraversalDir(path, [&cb](const char* name, bool isdir) {
		wchar_t wname[1024];
		BufferIO::DecodeUTF8(name, wname);
		cb(wname, isdir);
	});
}

#endif // _WIN32

namespace {
inline bool IsPathSepW(wchar_t c) {
	return c == L'/' || c == L'\\';
}
inline bool IsPathSepA(char c) {
	return c == '/' || c == '\\';
}
inline bool IsAbsolutePathW(const wchar_t* path) {
	if(!path || !path[0])
		return false;
	if(IsPathSepW(path[0]))
		return true;
	return ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':';
}
inline bool IsAbsolutePathA(const char* path) {
	if(!path || !path[0])
		return false;
	if(IsPathSepA(path[0]))
		return true;
	return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
}
inline std::wstring StripDotSlashW(const wchar_t* rel) {
	if(!rel)
		return {};
	while(rel[0] == L'.' && IsPathSepW(rel[1]))
		rel += 2;
	return rel;
}
inline std::string StripDotSlashA(const char* rel) {
	if(!rel)
		return {};
	while(rel[0] == '.' && IsPathSepA(rel[1]))
		rel += 2;
	return rel;
}
inline std::string EncodeUTF8Dynamic(const std::wstring& wstr) {
	return BufferIO::EncodeUTF8String(wstr);
}
}

std::wstring FileSystem::NormalizeDir(const wchar_t* wdir) {
	if(!wdir || !wdir[0])
		return {};
	std::wstring result(wdir);
	while(result.size() > 1 && IsPathSepW(result.back())) {
		// Preserve Windows drive root like "C:\" or "C:/"
		if(result.size() == 3 && result[1] == L':')
			break;
		result.pop_back();
	}
	return result;
}

bool FileSystem::SetCurrentDir(const wchar_t* wdir) {
	if(!wdir || !wdir[0])
		return false;
#ifdef _WIN32
	return SetCurrentDirectoryW(wdir) != 0;
#else
	std::string path = EncodeUTF8Dynamic(wdir);
	return !path.empty() && chdir(path.c_str()) == 0;
#endif
}

bool FileSystem::MakeDirRecursive(const wchar_t* wdir) {
	if(!wdir || !wdir[0])
		return false;
	if(IsDirExists(wdir))
		return true;
	std::wstring path = NormalizeDir(wdir);
	if(path.empty())
		return false;
	size_t start = 0;
	// Skip leading root / drive prefix
	if(path.size() >= 2 && path[1] == L':') {
		start = (path.size() >= 3 && IsPathSepW(path[2])) ? 3 : 2;
	} else if(IsPathSepW(path[0])) {
		start = 1;
	}
	for(size_t i = start; i <= path.size(); ++i) {
		if(i == path.size() || IsPathSepW(path[i])) {
			if(i == start)
				continue;
			std::wstring part = path.substr(0, i);
			if(!IsDirExists(part.c_str())) {
				if(!MakeDir(part.c_str()) && !IsDirExists(part.c_str()))
					return false;
			}
		}
	}
	return IsDirExists(path.c_str());
}

bool FileSystem::MakeDirRecursive(const char* dir) {
	if(!dir || !dir[0])
		return false;
	if(IsDirExists(dir))
		return true;
	std::wstring wdir = BufferIO::DecodeUTF8String(dir);
	return MakeDirRecursive(wdir.c_str());
}

std::wstring FileSystem::UserDataPathW(const wchar_t* rel) {
	std::wstring clean = StripDotSlashW(rel);
	if(custom_userdata_dir.empty()) {
		if(clean.empty())
			return L".";
		return L"./" + clean;
	}
	if(clean.empty())
		return custom_userdata_dir;
	if(IsPathSepW(custom_userdata_dir.back()))
		return custom_userdata_dir + clean;
	return custom_userdata_dir + L"/" + clean;
}

std::string FileSystem::UserDataPath(const char* rel) {
	std::string clean = StripDotSlashA(rel);
	if(custom_userdata_dir.empty()) {
		if(clean.empty())
			return ".";
		return std::string("./") + clean;
	}
	std::string base = EncodeUTF8Dynamic(custom_userdata_dir);
	if(clean.empty())
		return base;
	if(!base.empty() && IsPathSepA(base.back()))
		return base + clean;
	return base + "/" + clean;
}

std::wstring FileSystem::ResolveAssetPathW(const wchar_t* rel) {
	if(!rel || !rel[0] || custom_assets_dir.empty() || IsAbsolutePathW(rel))
		return rel ? rel : L"";
	std::wstring clean = StripDotSlashW(rel);
	std::wstring candidate = IsPathSepW(custom_assets_dir.back())
		? (custom_assets_dir + clean)
		: (custom_assets_dir + L"/" + clean);
	if(IsFileExists(candidate.c_str()))
		return candidate;
	return rel;
}

std::string FileSystem::ResolveAssetPath(const char* rel) {
	if(!rel || !rel[0] || custom_assets_dir.empty() || IsAbsolutePathA(rel))
		return rel ? rel : "";
	std::string clean = StripDotSlashA(rel);
	std::string base = EncodeUTF8Dynamic(custom_assets_dir);
	std::string candidate = (!base.empty() && IsPathSepA(base.back()))
		? (base + clean)
		: (base + "/" + clean);
	if(IsFileExists(candidate.c_str()))
		return candidate;
	return rel;
}
