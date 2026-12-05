#include "Common.h"
#include "Settings.h"
#include "FileActions.h"
#include <utils.h>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

static void FileActionError(const std::string &path, const std::string &error)
{
	const auto filename = StrMB2Wide(path);
	const auto detail = StrMB2Wide(error);
	const wchar_t *items[] = {g_settings.Msg(M_TITLE), g_settings.Msg(M_FILE_ACTION_FAILED),
		filename.c_str(), detail.c_str(), g_settings.Msg(M_OK)};
	g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, items, ARRAYSIZE(items), 1);
}

// Rename without ever replacing an existing directory entry, including a dangling symlink.
static bool RenameNoReplace(const std::string &source, const std::string &destination)
{
#ifdef __APPLE__
	return renamex_np(source.c_str(), destination.c_str(), RENAME_EXCL) == 0;
#elif defined(__linux__) && defined(SYS_renameat2)
	if (syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), 1) == 0) return true;
	if (errno != ENOSYS && errno != EINVAL) return false;
#endif
	// Both names are in the same directory; linkat does not follow a source symlink.
	if (linkat(AT_FDCWD, source.c_str(), AT_FDCWD, destination.c_str(), 0) != 0) return false;
	if (unlink(source.c_str()) == 0) return true;
	const int error = errno;
	unlink(destination.c_str());
	errno = error;
	return false;
}

void PreviewRenameFile(const std::string &directory, const std::string &name, std::string &renamed)
{
	std::vector<wchar_t> buffer(4096);
	const auto original = StrMB2Wide(name);
	if (!g_far.InputBox(g_settings.Msg(M_KEY_RENAME), g_settings.Msg(M_RENAME_PROMPT),
			L"Preview.Rename", original.c_str(), buffer.data(), buffer.size(), nullptr,
			FIB_BUTTONS | FIB_NOUSELASTHISTORY)) return;
	const std::string destination_name = Wide2MB(buffer.data());
	if (destination_name == name) return;
	if (destination_name.empty() || destination_name == "." || destination_name == ".."
			|| destination_name.find('/') != std::string::npos) {
		FileActionError(name, Wide2MB(g_settings.Msg(M_INVALID_FILENAME)));
		return;
	}
	const std::string source = directory + '/' + name;
	const std::string destination = directory + '/' + destination_name;
	if (!RenameNoReplace(source, destination)) {
		FileActionError(source, strerror(errno));
		return;
	}
	renamed = destination_name;
}

#ifndef __APPLE__
static std::string ShellQuote(const std::string &argument)
{
	std::string result = "'";
	for (char ch : argument) {
		if (ch == '\'') result+= "'\\''";
		else result+= ch;
	}
	return result + '\'';
}

static bool MoveToTrash(const std::string &path, std::string &error)
{
	const char *farhome = getenv("FARHOME");
	if (!farhome || *farhome != '/' || !g_fsf.Execute) {
		error = Wide2MB(g_settings.Msg(M_TRASH_UNAVAILABLE));
		return false;
	}
	const std::string script = std::string(farhome) + "/trash.sh";
	if (access(script.c_str(), X_OK) != 0) {
		error = strerror(errno);
		return false;
	}
	std::string temporary = InMyTemp("preview-trash-XXXXXX");
	std::vector<char> temp_path(temporary.begin(), temporary.end());
	temp_path.push_back(0);
	const int fd = mkstemp(temp_path.data());
	if (fd < 0) {
		error = strerror(errno);
		return false;
	}
	close(fd);
	const auto command = StrMB2Wide(ShellQuote(script) + ' ' + ShellQuote(path) + ' ' + ShellQuote(temp_path.data()));
	const int result = g_fsf.Execute(command.c_str(), EF_HIDEOUT | EF_NOCMDPRINT);
	if (result != 0) {
		ReadWholeFile(temp_path.data(), error, 4096);
		if (error.empty()) error = Wide2MB(g_settings.Msg(M_TRASH_UNAVAILABLE));
	}
	unlink(temp_path.data());
	return result == 0;
}
#endif

void PreviewDeleteFiles(const std::vector<std::string> &paths, bool permanent)
{
	if (paths.empty()) return;
	const bool trash = !permanent && (g_far.AdvControl(g_far.ModuleNumber,
		ACTL_GETSYSTEMSETTINGS, nullptr, nullptr) & FSS_DELETETORECYCLEBIN);
	const auto subject = paths.size() == 1 ? StrMB2Wide(paths.front()) : std::to_wstring(paths.size());
	const wchar_t *items[] = {g_settings.Msg(M_KEY_DELETE),
		g_settings.Msg(trash ? M_CONFIRM_TRASH : M_CONFIRM_DELETE), subject.c_str(),
		g_settings.Msg(trash ? M_MOVE_TO_TRASH : M_DELETE_PERMANENTLY), g_settings.Msg(M_CANCEL)};
	if (g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, items, ARRAYSIZE(items), 2) != 0) return;
	for (const auto &path : paths) {
		struct stat info{};
		if (lstat(path.c_str(), &info) != 0) {
			if (errno == ENOENT) continue;
			FileActionError(path, strerror(errno));
			break;
		}
		if (!S_ISREG(info.st_mode) && !S_ISLNK(info.st_mode)) {
			FileActionError(path, Wide2MB(g_settings.Msg(M_FILES_ONLY)));
			break;
		}
		if (!S_ISLNK(info.st_mode) && !(info.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH))) {
			const auto filename = StrMB2Wide(path);
			const wchar_t *readonly[] = {g_settings.Msg(M_KEY_DELETE), g_settings.Msg(M_CONFIRM_READONLY),
				filename.c_str(), g_settings.Msg(M_KEY_DELETE), g_settings.Msg(M_CANCEL)};
			if (g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, readonly, ARRAYSIZE(readonly), 2) != 0) break;
		}
		std::string error;
		if (trash) {
#ifdef __APPLE__
			if (PreviewMoveToMacTrash(path, error)) continue;
			if (error.empty()) error = Wide2MB(g_settings.Msg(M_TRASH_UNAVAILABLE));
#else
			if (MoveToTrash(path, error)) continue;
#endif
		} else {
			if (unlink(path.c_str()) == 0 || errno == ENOENT) continue;
			error = strerror(errno);
		}
		// A failed trash operation must never silently turn into permanent deletion.
		FileActionError(path, error);
		break;
	}
}
