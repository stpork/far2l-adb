"""Run the plugin's file operations with disposable files and an isolated trash helper."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'testing/perf-regressions'))
from common import check

prefix = r'''
#include "far2l/far2sdk/farplug-wide.h"
#include "plugins/preview/src/lng.h"
#include "plugins/preview/src/FileActions.h"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
PluginStartupInfo g_far{};FarStandardFunctions g_fsf{};
struct Settings{const wchar_t *Msg(int id){
 if(id==M_CONFIRM_TRASH)return L"Trash?";
 if(id==M_CONFIRM_DELETE)return L"Delete permanently?";
 if(id==M_CONFIRM_READONLY)return L"Read-only?";
 return L"message";
}}g_settings;
std::string temporary_directory;
std::wstring StrMB2Wide(const std::string &s){return {s.begin(),s.end()};}
std::string Wide2MB(const wchar_t *s){std::wstring w(s);return {w.begin(),w.end()};}
std::string InMyTemp(const char *p){return temporary_directory+"/"+p;}
bool ReadWholeFile(const char *p,std::string &s,size_t){std::ifstream f(p);s.assign(std::istreambuf_iterator<char>(f),{});return bool(f);}
bool cancel=false,readonly_cancel=false,use_trash=true,input_ok=true;
int executions=0,errors=0;std::wstring input,last_confirmation;
void write(const std::string &path,const std::string &data="image"){std::ofstream(path)<<data;}
#ifdef __APPLE__
extern std::string expected_trash_path, trash_directory;
extern bool trash_failed;
void InstallTestTrash();
#endif
'''
mac_trash = r'''
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <string>
#import <Foundation/Foundation.h>
#import <objc/runtime.h>

// Keep real NSURL construction. Redirect the final Trash operation to a test directory.
std::string expected_trash_path, trash_directory;
bool trash_failed = false;
extern int executions;

BOOL TestTrash(id, SEL, NSURL *url, NSURL **, NSError **error)
{
 ++executions;
 const char *path = [url fileSystemRepresentation];
 assert(path && expected_trash_path == path);
 if (trash_failed) {
  *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:EACCES userInfo:nil];
  return NO;
 }
 const auto destination = std::filesystem::path(trash_directory) / std::filesystem::path(path).filename();
 assert(rename(path, destination.c_str()) == 0);
 return YES;
}

void InstallTestTrash()
{
 @autoreleasepool {
  Class manager = object_getClass([NSFileManager defaultManager]);
  SEL selector = @selector(trashItemAtURL:resultingItemURL:error:);
  Method method = class_getInstanceMethod(manager, selector);
  assert(method);
  class_replaceMethod(manager, selector, reinterpret_cast<IMP>(TestTrash), method_getTypeEncoding(method));
 }
}
'''
source = (ROOT/'plugins/preview/src/FileActions.cpp').read_text()
source = source[source.index('static void FileActionError('):]
main = r'''
void TestFileActions(const char *directory){
 temporary_directory=directory;
 g_far.InputBox=[](const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*,wchar_t *out,int size,const wchar_t*,DWORD)->int{
  if(!input_ok)return 0;assert(input.size()+1<size);std::copy(input.begin(),input.end(),out);out[input.size()]=0;return 1;
 };
 g_far.Message=[](INT_PTR,DWORD,const wchar_t*,const wchar_t *const *items,int,int buttons)->intptr_t{
  if(buttons==1){++errors;return 0;}
  last_confirmation=items[1];
  if(last_confirmation==L"Read-only?"&&readonly_cancel)return 1;
  return cancel?1:0;
 };
 g_far.AdvControl=[](INT_PTR,int,void*,void*)->INT_PTR{return use_trash?FSS_DELETETORECYCLEBIN:0;};
 g_fsf.Execute=[](const wchar_t *command,unsigned flags)->int{
  ++executions;assert(flags&EF_HIDEOUT);assert(flags&EF_NOCMDPRINT);return std::system(Wide2MB(command).c_str());
 };
 std::string renamed;
 const std::string file=temporary_directory+"/source.png";write(file,"original");
 input_ok=false;PreviewRenameFile(temporary_directory,"source.png",renamed);
 assert(renamed.empty()&&std::filesystem::exists(file));
 input_ok=true;input=L"../escape.png";PreviewRenameFile(temporary_directory,"source.png",renamed);
 assert(renamed.empty()&&std::filesystem::exists(file)&&errors==1);
 write(temporary_directory+"/existing.png","keep");input=L"existing.png";
 PreviewRenameFile(temporary_directory,"source.png",renamed);
 assert(renamed.empty()&&std::filesystem::exists(file));
 std::string kept;ReadWholeFile((temporary_directory+"/existing.png").c_str(),kept,99);assert(kept=="keep");
 assert(symlink("missing",(temporary_directory+"/dangling.png").c_str())==0);
 input=L"dangling.png";PreviewRenameFile(temporary_directory,"source.png",renamed);
 struct stat link_info{};assert(lstat((temporary_directory+"/dangling.png").c_str(),&link_info)==0&&S_ISLNK(link_info.st_mode));
 assert(renamed.empty()&&std::filesystem::exists(file));
 input=L"renamed.png";PreviewRenameFile(temporary_directory,"source.png",renamed);
 assert(renamed=="renamed.png"&&!std::filesystem::exists(file));

 const std::string farhome=temporary_directory+"/far home 'quoted";
 const std::string trashed=farhome+"/trashed";
 std::filesystem::create_directories(trashed);
#ifdef __APPLE__
 InstallTestTrash();
 trash_directory=trashed;
#else
 const std::string helper=farhome+"/trash.sh";
 write(helper,R"sh(#!/bin/sh
if [ "$PREVIEW_FAKE_TRASH_FAIL" = 1 ]; then
  printf '%s\n' 'Simulated trash failure' > "$2"
  exit 1
fi
mv -- "$1" "$FARHOME/trashed/$(basename "$1")"
)sh");
 assert(chmod(helper.c_str(),0700)==0);setenv("FARHOME",farhome.c_str(),1);
#endif
 const std::string weird_name="-image '\"\\ #?$(touch SENTINEL).png";
 const std::string weird=temporary_directory+"/"+weird_name;write(weird);
#ifdef __APPLE__
 expected_trash_path=weird;
#endif
 cancel=true;PreviewDeleteFiles({weird},false);
 assert(std::filesystem::exists(weird)&&executions==0&&last_confirmation==L"Trash?");
 cancel=false;PreviewDeleteFiles({weird},false);
 assert(!std::filesystem::exists(weird)&&std::filesystem::exists(trashed+"/"+weird_name));
 assert(!std::filesystem::exists("SENTINEL")&&executions==1);
 write(file);
#ifdef __APPLE__
 expected_trash_path=file;
 trash_failed=true;
#else
 setenv("PREVIEW_FAKE_TRASH_FAIL","1",1);
#endif
 PreviewDeleteFiles({file},false);
 assert(std::filesystem::exists(file)&&executions==2);
#ifndef __APPLE__
 unsetenv("PREVIEW_FAKE_TRASH_FAIL");
#endif
 PreviewDeleteFiles({file},true);
 assert(!std::filesystem::exists(file)&&executions==2&&last_confirmation==L"Delete permanently?");
 use_trash=false;write(file);PreviewDeleteFiles({file},false);
 assert(!std::filesystem::exists(file)&&executions==2&&last_confirmation==L"Delete permanently?");
 write(file);assert(chmod(file.c_str(),0444)==0);readonly_cancel=true;
 PreviewDeleteFiles({file},true);assert(std::filesystem::exists(file)&&last_confirmation==L"Read-only?");
 readonly_cancel=false;assert(chmod(file.c_str(),0644)==0);
 const std::string symlink_path=temporary_directory+"/link.png";assert(symlink(file.c_str(),symlink_path.c_str())==0);
 PreviewDeleteFiles({symlink_path},true);
 assert(lstat(symlink_path.c_str(),&link_info)!=0&&std::filesystem::exists(file));
 const std::string folder=temporary_directory+"/folder";std::filesystem::create_directory(folder);
 int previous_errors=errors;PreviewDeleteFiles({folder},true);
 assert(std::filesystem::is_directory(folder)&&errors==previous_errors+1);
#ifndef __APPLE__
 use_trash=true;unsetenv("FARHOME");PreviewDeleteFiles({file},false);
 assert(std::filesystem::exists(file)&&executions==2);
#endif
}

int main(int,char **argv){
 TestFileActions(argv[1]);
}
'''
name = 'Preview file actions: rename, cancellation, quoted Trash paths, failure and permanent deletion'
if sys.platform == 'darwin':
    with tempfile.TemporaryDirectory(prefix='preview-trash-regression-') as tmp:
        test = Path(tmp) / 'test.cpp'
        fake = Path(tmp) / 'trash.mm'
        executable = Path(tmp) / 'test'
        test.write_text(prefix + source + main)
        fake.write_text(mac_trash)
        subprocess.run([
            os.environ.get('CXX', 'clang++'), '-std=c++17', '-g', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I' + str(ROOT), '-I' + str(ROOT / 'WinPort'), str(test), str(fake),
            str(ROOT / 'plugins/preview/src/FileActions_mac.mm'),
            '-framework', 'Foundation', '-o', str(executable),
        ], check=True)
        subprocess.run([str(executable), tmp], check=True, timeout=30)
        print(name + ': PASS', flush=True)
else:
    check(name, prefix + source + main)
