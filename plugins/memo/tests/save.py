from pathlib import Path
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'testing/perf-regressions'))
from common import ROOT, check, section

backup = section('plugins/memo/src/memo.cpp', 'static bool ReadTextFile(', 'static bool UpdateGlobalMacro(')
save = section('plugins/memo/src/memo.cpp', 'static ApprovedDestination g_versions', 'static std::wstring GetMemoText(')
save_as = section('plugins/memo/src/memo.cpp', 'static void SaveAs(', 'SHAREDSYMBOL int WINAPI ConfigureW(')
switch = section('plugins/memo/src/memo.cpp', 'static void SwitchToMemo(', '// Expand a leading')
close = section('plugins/memo/src/memo.cpp', '  if (Msg == DN_CLOSE)', '  return g_far.DefDlgProc')
# Schedule a second writer at the filesystem boundary, after the final
# preflight check. The filesystem calls and rollback are the production code.
stage = (ROOT / 'utils/src/StagedFile.cpp').read_text()
stage = stage.replace('if (!_approved.Matches(_destination)) return false;',
                      'if (!_approved.Matches(_destination)) return false; before_claim();')
stage = stage.replace('if (_io.rename_with_flags(_stage_fd, "item", _destination.c_str(), true)',
                      'before_claim(); if (_io.rename_with_flags(_stage_fd, "item", _destination.c_str(), true)')
stage = stage.replace('if (MatchesMovedAt(_stage_fd, "previous", _approved.snapshot)) {',
                      'after_claim(); if (MatchesMovedAt(_stage_fd, "previous", _approved.snapshot)) {')
stage = stage.replace('int StageRename(int dir, const char *from, const char *to, bool exchange)\n{',
                      'int StageRename(int dir, const char *from, const char *to, bool exchange)\n{'
                      'if (portable) {errno=ENOTSUP;return -1;}')
check('Memo preserves external edits at save/delete and editor text after a short write', r'''
#include <functional>
bool portable=false;
std::function<void()> before_claim=[]{}, after_claim=[]{};
''' + stage + r'''
#include <cassert>
#include <fstream>
#include <iterator>
#include <signal.h>
#include <sys/resource.h>
#define DBG(...) ((void)0)
using HANDLE = int;
using LONG_PTR = long;
struct FarDialogItem { bool DefaultButton; };
enum { DM_SETTEXTPTR, DM_GETDLGITEMSHORT, DM_SETDLGITEMSHORT, DM_REDRAW, DM_SETFOCUS };
enum { MEMO_COUNT = 2, DI_MEMO = 3, DI_BTN1, DN_CLOSE, FALSE = 0 };
enum { MAX_PATH = 256, MSaveMemo, MPath, MReplaceFile, FIB_NONE, FMSG_WARNING, FMSG_MB_YESNO };
int MemoDisplayNum(int index) { return index+1; }
const wchar_t *GetMsg(int) { return L"text"; }
std::string ExpandTilde(const std::string& path) { return path; }
struct Far {
    int writes = 0, ModuleNumber = 0, confirmations = 0;
    bool InputBox(const wchar_t*,const wchar_t*,const wchar_t*,const wchar_t*,wchar_t* path,int,void*,int) {
        wcscpy(path,L"memo.txt");
        return true;
    }
    int Message(int,int,void*,const wchar_t**,size_t,int) {
        if (++confirmations == 1) {
            assert(!rename("memo.txt", "old"));
            std::ofstream("memo.txt") << "replacement";
        }
        return 0;
    }
    int SendDlgMessage(HANDLE, int msg, int, LONG_PTR) {
        if (msg == DM_SETTEXTPTR) ++writes;
        return 0;
    }
} g_far;
int g_currentMemo = 0;
std::wstring g_loadedContent = L"original";
std::wstring unsaved(4096, L'x');
int save_errors = 0;
std::wstring GetMemoFilePath(int index) { return index ? L"next.txt" : L"memo.txt"; }
std::string Wide2MB(const wchar_t* s) { std::wstring w(s); return {w.begin(), w.end()}; }
void ShowSaveError(const wchar_t*, int error) { assert(error); ++save_errors; }
std::wstring GetMemoText(HANDLE) { return unsaved; }
std::wstring MB2Wide(const char* s) {std::string value(s); return {value.begin(),value.end()};}
static std::wstring NormalizeMemoContent(std::wstring);
void SetMemoTitle(HANDLE) {}
void SaveLastMemo(int) {}
static std::string ReadMemo() {
    std::ifstream file("memo.txt");
    return {std::istreambuf_iterator<char>(file), {}};
}
''' + backup + save + save_as + switch + 'int Close(HANDLE hDlg, int Msg) {\n' + close + r'''
    return 1;
}
int main(int argc, char** argv) {
    assert(argc == 2 && chdir(argv[1]) == 0);
    assert(NormalizeMemoContent(L"a\r\nb\rc\n")==L"a\nb\nc\n");
    assert(NormalizeMemoContent(L"\r\n\n").empty());
    assert(SaveFile(0, g_loadedContent));
    SaveAs(0);
    assert(save_errors == 1 && g_far.confirmations == 1 && ReadMemo() == "replacement");
    struct stat mode{};
    assert(!stat("old",&mode) && (mode.st_mode & 0777)==0600);
    assert(!chmod("memo.txt",0644));
    SaveAs(0);
    assert(!stat("memo.txt",&mode) && (mode.st_mode & 0777)==0644);
    assert(save_errors == 1 && g_far.confirmations == 2 && ReadMemo() == std::string(4096, 'x'));
    assert(!chmod("memo.txt",0600));
    SaveAs(0);
    assert(!stat("memo.txt",&mode) && (mode.st_mode & 0777)==0600);
    save_errors = 0;
    assert(!rename("old", "memo.txt"));
    assert(LoadFile(0,g_loadedContent));
    std::ofstream("memo.txt") << "external changes";
    assert(!SaveFile(0,L"new") && !SaveFile(0,L"") && ReadMemo()=="external changes");
    for(bool fallback:{false,true}) {
        portable=fallback;
        for(auto text:{L"",L"new content"}) {
            for(bool same_inode:{false,true}){
                std::ofstream("memo.txt") << "original";
                assert(LoadFile(0,g_loadedContent));
                before_claim=[&]{
                    if(!same_inode)assert(!rename("memo.txt","prior"));
                    std::ofstream("memo.txt") << "racing edit";
                };
                assert(!SaveFile(0,text) && ReadMemo()=="racing edit");
                before_claim=[]{};
            }
            assert(LoadFile(0,g_loadedContent));
            assert(SaveFile(0,text));
            if (*text) assert(ReadMemo()=="new content");
            else assert(access("memo.txt",F_OK)!=0 && errno==ENOENT);
        }
    }
    portable=false;
    for(const auto& item:std::filesystem::directory_iterator("."))
        assert(item.path().filename().string().find(".far2l-stage-")!=0);
    // A racing replacement followed by another arrival must preserve both.
    assert(LoadFile(0,g_loadedContent));
    before_claim=[]{
        assert(!rename("memo.txt","prior"));
        std::ofstream("memo.txt")<<"first";
    };
    after_claim=[]{std::ofstream("memo.txt")<<"second";};
    assert(!SaveFile(0,L"") && ReadMemo()=="second");
    before_claim=after_claim=[]{};
    int recovered=0;
    for(const auto& item:std::filesystem::directory_iterator(".")){
        if(item.path().filename().string().find(".far2l-stage-")!=0)continue;
        std::ifstream saved(item.path()/"previous");std::string value;
        assert(saved>>value && value=="first");
        ++recovered;
    }
    assert(recovered==1);
    std::ofstream("memo.txt") << "original";
    assert(LoadFile(0,g_loadedContent));
    save_errors = 0;
    std::ofstream("macros.ini") << std::string(4096, 'b');
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit old{}, limited{};
    assert(getrlimit(RLIMIT_FSIZE, &old) == 0);
    limited = old;
    limited.rlim_cur = 512;
    assert(setrlimit(RLIMIT_FSIZE, &limited) == 0);
    assert(!BackupMacrosFile("macros.ini"));
    assert(access("macros.bak", F_OK) != 0);
    SwitchToMemo(0, 1);
    assert(g_currentMemo == 0 && g_far.writes == 0 && save_errors == 1);
    assert(Close(0, DN_CLOSE) == FALSE && save_errors == 2);
    assert(ReadMemo() == "original" && unsaved.size() == 4096);
    assert(setrlimit(RLIMIT_FSIZE, &old) == 0);
    assert(BackupMacrosFile("macros.ini"));
    std::string backup;
    assert(ReadTextFile("macros.bak", backup, false) && backup == std::string(4096, 'b'));
    assert(!mkdir("next.txt",0700));
    SwitchToMemo(0, 1);
    assert(g_currentMemo == 0 && g_far.writes == 0 && ReadMemo() == "original");
    assert(!rmdir("next.txt"));
    SwitchToMemo(0, 1);
    assert(g_currentMemo == 1 && g_far.writes == 1);
    assert(ReadMemo() == std::string(4096, 'x'));
}
''')

check('Memo settings retry after access failure and discard on cancel',r'''
#include <cassert>
#include <cstring>
#include <string>
#include <cerrno>
enum {INI_PATH,INI_S_SETTINGS,INI_K_ENABLED,INI_K_HOTKEY,INI_K_LAST,MMemo,MSaveError,FMSG_WARNING,FMSG_MB_RETRYCANCEL};
bool g_enabled=true,g_useHotkey=true;
int g_currentMemo=1, attempts=0, discarded=0;
std::string InMyConfig(int){return "/readonly/settings";}
std::wstring MB2Wide(const char* s){return {s,s+strlen(s)};}
const wchar_t* GetMsg(int){return L"error";}
struct KeyFileHelper {
    KeyFileHelper(std::string){}
    void SetInt(int,int,int){}
    void DiscardChanges(){++discarded;}
    bool Save(){errno=EACCES;return ++attempts==2;}
};
struct Far{
    int ModuleNumber=0,answer=0,errors=0;
    int Message(int,int,void*,const wchar_t** lines,int,int) {
        ++errors;assert(wcsstr(lines[2],L"settings"));return answer;
    }
} g_far;
''' + section('plugins/memo/src/memo.cpp','static bool SaveState()', 'static int GetLastMemo()') + r'''
int main(){
    assert(SaveState() && attempts==2 && !discarded && g_far.errors==1);
    g_far.answer=1;attempts=0;
    assert(!SaveState() && discarded==1 && g_far.errors==2 && attempts==1);
}
''')
