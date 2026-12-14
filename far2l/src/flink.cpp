/*
flink.cpp

Куча разных функций по обработке Link`ов - Hard&Sym
*/
/*
Copyright (c) 1996 Eugene Roshal
Copyright (c) 2000 Far Group
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.
3. The name of the authors may not be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include "headers.hpp"

#if defined(__APPLE__) || defined(__linux__)
#include <RandomString.h>
#include <ScopeHelpers.h>
#include <fcntl.h>
#endif

#include "copy.hpp"
#include "flink.hpp"
#include "cddrv.hpp"
#include "config.hpp"
#include "pathmix.hpp"
#include "drivemix.hpp"
#include "panelmix.hpp"
#include "message.hpp"
#include "lang.hpp"
#include "dirmix.hpp"
#include "treelist.hpp"

int WINAPI GetNumberOfLinks(const wchar_t *Name)
{
	struct stat s{};
	if (sdc_stat(Wide2MB(Name).c_str(), &s) != 0)
		return 1;

	return (s.st_nlink > 0) ? s.st_nlink : 1;
}

static std::string SymName(const wchar_t *ExistingName, const wchar_t *NewName)
{
	std::string out(Wide2MB(NewName));
	if (!out.empty() && out[out.size() - 1] == GOOD_SLASH) {
		const wchar_t *slash = wcsrchr(ExistingName, GOOD_SLASH);
		out+= Wide2MB(slash ? slash + 1 : ExistingName);
	}
	return out;
}

static std::string SymSubject(const wchar_t *ExistingName)
{
	if (*ExistingName == GOOD_SLASH)
		return Wide2MB(ExistingName);
	// todo: use ConvertNameToReal
	if (ExistingName[0] == '.' && ExistingName[1] == GOOD_SLASH)
		ExistingName+= 2;

	FARString path;
	apiGetCurrentDirectory(path);
	AddEndSlash(path);
	path+= ExistingName;

	return Wide2MB(path.CPtr());
}

int WINAPI MkHardLink(const wchar_t *ExistingName, const wchar_t *NewName)
{
	int r = sdc_link(SymSubject(ExistingName).c_str(), SymName(ExistingName, NewName).c_str());
	if (r != 0) {
		return 0;
	}

	return 1;
}

#if defined(__APPLE__) || defined(__linux__)
int ReplaceHardLink(const wchar_t *existingName, const wchar_t *newName, const struct stat &approved)
{
	const std::string source = SymSubject(existingName);
	const std::string destination = SymName(existingName, newName);
	const auto slash = destination.rfind(GOOD_SLASH);
	const auto directory = slash == std::string::npos ? "." : destination.substr(0, slash + 1);
	const char *name = destination.c_str() + (slash == std::string::npos ? 0 : slash + 1);
	const FDScope parent(open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
	if (!parent.Valid())
		return 0;

	struct stat parentStat{};
	if (fstat(parent, &parentStat) != 0)
		return 0;
	if ((parentStat.st_uid != 0 && parentStat.st_uid != geteuid())
			|| ((parentStat.st_mode & S_IWOTH) && !(parentStat.st_mode & S_ISVTX))) {
		errno = EPERM;
		return 0;
	}

	const auto stillApproved = [&] {
		struct stat current{};
		if (fstatat(parent, name, &current, AT_SYMLINK_NOFOLLOW) != 0)
			return false;
		if (current.st_dev == approved.st_dev && current.st_ino == approved.st_ino
				&& (current.st_mode & S_IFMT) == (approved.st_mode & S_IFMT))
			return true;
		errno = EEXIST;
		return false;
	};
	if (!stillApproved())
		return 0;

	std::string staging = ".far2l-link-";
	RandomStringAppend(staging, 16, 16, RNDF_LOCASE | RNDF_DIGITS);
	if (mkdirat(parent, staging.c_str(), 0700) != 0)
		return 0;

	struct stat stageStat{};
	if (fstatat(parent, staging.c_str(), &stageStat, AT_SYMLINK_NOFOLLOW) != 0)
		return 0;
	if (!S_ISDIR(stageStat.st_mode) || stageStat.st_uid != geteuid() || (stageStat.st_mode & 0077)) {
		errno = EPERM;
		return 0;
	}

	const auto sameStage = [&stageStat](const struct stat &current) {
		return current.st_dev == stageStat.st_dev && current.st_ino == stageStat.st_ino;
	};
	const FDScope temporary(openat(parent, staging.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
	struct stat currentStage{};
	bool ours = temporary.Valid() && fstat(temporary, &currentStage) == 0;
	if (ours && !sameStage(currentStage)) {
		errno = EBUSY;
		ours = false;
	}
	// Match the platform's link() semantics for a symbolic-link source.
#ifdef __APPLE__
	constexpr int linkFlags = AT_SYMLINK_FOLLOW;
#else
	constexpr int linkFlags = 0;
#endif
	const bool linked = ours && linkat(AT_FDCWD, source.c_str(), temporary, "item", linkFlags) == 0;
	const bool result = linked && stillApproved() && renameat(temporary, "item", parent, name) == 0;
	const int error = errno;
	if (linked)
		unlinkat(temporary, "item", 0);
	if (fstatat(parent, staging.c_str(), &currentStage, AT_SYMLINK_NOFOLLOW) == 0 && sameStage(currentStage))
		unlinkat(parent, staging.c_str(), AT_REMOVEDIR);
	errno = error;
	return result;
}
#endif

int WINAPI
MkSymLink(const wchar_t *ExistingName, const wchar_t *NewName, ReparsePointTypes LinkType, bool CanShowMsg)
{
	int r = sdc_symlink(SymSubject(ExistingName).c_str(), SymName(ExistingName, NewName).c_str());
	if (r != 0) {
		if (CanShowMsg) {
			Message(MSG_WARNING, 1, Msg::Error, Msg::CopyCannotCreateJunctionToFile, NewName, Msg::Ok);
		}

		return 0;
	}

	return 1;
}

int WINAPI FarMkLink(const wchar_t *ExistingName, const wchar_t *NewName, DWORD Flags)
{
	int Result = 0;

	if (ExistingName && *ExistingName && NewName && *NewName) {
		int Op = Flags & 0xFFFF;

		switch (Op) {
			case FLINK_HARDLINK:
				Result = MkHardLink(ExistingName, NewName);
				break;
			case FLINK_JUNCTION:
			case FLINK_VOLMOUNT:
			case FLINK_SYMLINKFILE:
			case FLINK_SYMLINKDIR:
				ReparsePointTypes LinkType = RP_JUNCTION;

				Result = MkSymLink(ExistingName, NewName, LinkType, (Flags & FLINK_SHOWERRMSG) != 0);
		}
	}

	if (Result && !(Flags & FLINK_DONOTUPDATEPANEL))
		ShellUpdatePanels(nullptr, FALSE);

	return Result;
}
