"""Exercise plugin key-bar labels, SDK viewer calls and panel synchronization."""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'testing/perf-regressions'))
from common import check, section

prefix = r'''
#include "far2l/far2sdk/farplug-wide.h"
#include "far2l/far2sdk/farkeys.h"
#include "plugins/preview/src/lng.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <string>
#include <vector>
struct Settings{const wchar_t *Msg(int id){
 static const wchar_t *labels[]={L"Help",L"Rename",L"View",L"Edit",L"FullScr",
 L"Flip ↔",L"Flip ↕",L"Delete",L"Setup",L"Quit"};return labels[id-M_KEY_HELP];
}}g_settings;
'''
keybar = section('plugins/preview/src/PreviewKeys.h', 'inline KeyBarTitles PreviewKeyBarTitles', '\ninline int PreviewFileOperationKey')
routing = (ROOT / 'plugins/preview/src/PreviewKeys.h').read_text().split('inline int PreviewFileOperationKey', 1)[1]
main = r'''
int main(){
 auto titles=PreviewKeyBarTitles(true,true);
 const wchar_t *expected[]={L"Help",L"Rename",L"View",L"Edit",L"FullScr",L"Flip ↔",L"Flip ↕",L"Delete",L"Setup",L"Quit"};
 for(int i=0;i<10;++i)assert(std::wstring(titles.Titles[i])==expected[i]);
 assert(!titles.Titles[10]&&!titles.Titles[11]);
 assert(std::wstring(titles.ShiftTitles[5])==L"Rename");
 assert(std::wstring(titles.ShiftTitles[7])==L"Delete");
 titles=PreviewKeyBarTitles(false,false);
 assert(!titles.Titles[1]&&!titles.Titles[3]&&!titles.Titles[7]);
 assert(!titles.ShiftTitles[5]&&!titles.ShiftTitles[7]);
 assert(PreviewFileOperationKey(KEY_F2)==KEY_SHIFTF6);
 assert(PreviewFileOperationKey(KEY_F8)==KEY_F8);
 assert(PreviewFileOperationKey(KEY_DEL)==KEY_F8);
 assert(PreviewFileOperationKey(KEY_NUMDEL)==KEY_F8);
 assert(PreviewFileOperationKey(KEY_SHIFTF8)==KEY_SHIFTF8);
 assert(PreviewFileOperationKey(KEY_SHIFTDEL)==KEY_SHIFTDEL);
 assert(!PreviewFileOperationKey(KEY_ALTDEL));
 assert(!PreviewFileOperationKey(KEY_BS));
 assert(!PreviewFileOperationKey(KEY_F6)&&!PreviewFileOperationKey(KEY_F7));
 assert(!PreviewFileOperationKey(KEY_CTRLF8));
}
'''
check('Preview key-bar titles, disabled operations and modifier routing',
      prefix + keybar + '\ninline int PreviewFileOperationKey' + routing + main)

render_prefix = prefix + r'''
#include "far2l/far2sdk/farcolor.h"
PluginStartupInfo g_far{};
std::wstring rendered;std::vector<uint64_t> colors;
void Text(int x,int,uint64_t color,const wchar_t *text){
 if(!text)return;
 for(size_t i=0;text[i];++i){assert(x+i<rendered.size());rendered[x+i]=text[i];colors[x+i]=color;}
}
'''
render = section('plugins/preview/src/PreviewKeyBar.h', 'class PreviewKeyBar', '\n};') + '\n};\n'
main = r'''
int main(){
 g_far.Text=Text;PreviewKeyBar bar;
 for(int width=0;width<=300;++width){
  rendered.assign(width,L'?');colors.assign(width,0);bar.Init(width,true,true);bar.Draw(0,0);
  assert(!bar.KeyAt(-1)&&!bar.KeyAt(width));
 }
 rendered.assign(160,L' ');colors.assign(160,0);bar.Init(160,true,true);bar.Draw(0,0);
 for(int i=0;i<10;++i){
  auto text=std::to_wstring(i+1)+g_settings.Msg(M_KEY_HELP+i);auto pos=rendered.find(text);
  assert(pos!=std::wstring::npos&&bar.KeyAt(pos)==KEY_F1+i);
  assert(colors[pos]==COL_KEYBARNUM&&colors[pos+std::to_wstring(i+1).size()]==COL_KEYBARTEXT);
 }
 bar.Update(KEY_SHIFT);bar.Draw(0,0);
 assert(bar.KeyAt(rendered.find(L"6Rename"))==KEY_SHIFTF6);
 assert(bar.KeyAt(rendered.find(L"8Delete"))==KEY_SHIFTF8);
 bar.Update(KEY_CTRL);bar.Draw(0,0);assert(rendered.find(L"Delete")==std::wstring::npos);
}
'''
check('Preview key-bar renderer: Far color indices, clipping, modifiers and mouse positions',
      render_prefix + keybar + '\ninline int PreviewFileOperationKey' + routing + render + main)

prefix = r'''
#include "far2l/far2sdk/farplug-wide.h"
#include "far2l/far2sdk/farkeys.h"
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>
#include <sys/stat.h>
PluginStartupInfo g_far{};
std::vector<std::pair<std::string,bool>> panel;
int focused=0,last_key=0,calls=0;bool cancel=false,virtual_panel=false;
std::string directory,rename_target="renamed.png";
std::pair<std::string,bool> GetPanelItem(int,int i){return panel.at(i);}
std::string GetCurrentPanelItem(){return panel.empty()?"":panel.at(focused).first;}
std::string Wide2MB(const wchar_t *p){std::wstring s(p);return {s.begin(),s.end()};}
std::string GetPreviewPanelDirectory(){return directory;}
int Control(HANDLE,int cmd,int index,LONG_PTR data){
 if(cmd==FCTL_GETPANELINFO){auto &p=*reinterpret_cast<PanelInfo*>(data);p={};
  p.ItemsNumber=panel.size();p.Flags=PFLAGS_REALNAMES;p.PanelType=PTYPE_FILEPANEL;p.Plugin=virtual_panel;return 1;}
 if(cmd==FCTL_GETPANELDIR){if(data){auto p=reinterpret_cast<wchar_t*>(data);
  for(size_t i=0;i<directory.size();++i)p[i]=directory[i];p[directory.size()]=0;}return directory.size()+1;}
 if(cmd==FCTL_SETSELECTION)panel.at(index).second=data!=0;
 if(cmd==FCTL_REDRAWPANEL)focused=reinterpret_cast<PanelRedrawInfo*>(data)->CurrentItem;
 if(cmd==FCTL_UPDATEPANEL){
  panel.erase(std::remove_if(panel.begin(), panel.end(), [](const auto &item) {
   return item.first.front() == '.' || !std::filesystem::exists(directory + "/" + item.first);
  }), panel.end());
  focused=panel.empty()?0:std::min(focused,int(panel.size())-1);
 }
 return 1;
}
void PreviewRenameFile(const std::string &dir,const std::string &name,std::string &renamed){
 ++calls;last_key=KEY_SHIFTF6;if(cancel)return;
 std::filesystem::rename(dir+"/"+name,dir+"/"+rename_target);renamed=rename_target;
 for(auto &item:panel)if(item.first==name){item.first=renamed;item.second=false;}
}
void PreviewDeleteFiles(const std::vector<std::string> &paths,bool permanent){
 ++calls;last_key=permanent?KEY_SHIFTDEL:KEY_F8;if(cancel)return;
 for(auto &path:paths)std::filesystem::remove(path);
}

void reset(){
 panel={{"a.png",false},{"b.png",false},{"c.png",false}};focused=0;last_key=calls=0;cancel=virtual_panel=false;
 rename_target="renamed.png";
 for(auto &p:panel)std::ofstream(directory+"/"+p.first)<<p.first;
}
'''
operation = section('plugins/preview/src/Plugin.cpp', 'static bool PreviewFileEntryExists(',
                    '\nstatic ssize_t GetPanelItemsForView(')
main = r'''
bool RunPreviewFileOperation(int key,std::vector<std::pair<std::string,bool>> &files,
 size_t &current,const std::unordered_set<std::string> &selection){
 return RunPreviewFileOperation(key,files,current,selection,directory);
}
int main(int,char **argv){
 directory=argv[1];g_far.Control=Control;size_t current=1;
 reset();auto files=panel;
 assert(RunPreviewFileOperation(KEY_F8,files,current,{"a.png","c.png"}));
 assert(calls==1&&last_key==KEY_F8&&files.size()==1&&files[0].first=="b.png"&&current==0);
 reset();files=panel;current=1;
 assert(RunPreviewFileOperation(KEY_SHIFTF8,files,current,{"a.png","c.png"}));
 assert(files.size()==2&&files[current].first=="c.png"&&files[0].second&&files[1].second);
 reset();files=panel;current=1;cancel=true;
 assert(RunPreviewFileOperation(KEY_SHIFTDEL,files,current,{"a.png"}));
 assert(last_key==KEY_SHIFTDEL&&files.size()==3&&current==1&&files[0].second);
 reset();files=panel;current=1;
 assert(RunPreviewFileOperation(KEY_SHIFTF6,files,current,{"b.png"}));
 assert(files[current].first=="renamed.png"&&files[current].second);
 assert(std::filesystem::exists(directory+"/renamed.png"));
 reset();files=panel;current=1;rename_target=".renamed.png";
 assert(RunPreviewFileOperation(KEY_SHIFTF6,files,current,{"b.png"}));
 assert(files[current].first==".renamed.png"&&files[current].second);
 assert(std::none_of(panel.begin(), panel.end(), [](const auto &item) { return item.first == ".renamed.png"; }));
 assert(RunPreviewFileOperation(KEY_F8,files,current,{".renamed.png"}));
 assert(files.size()==2&&files[current].first=="c.png");
 assert(!std::filesystem::exists(directory+"/.renamed.png"));
 reset();files=panel;current=1;virtual_panel=true;
 assert(!RunPreviewFileOperation(KEY_F8,files,current,{})&&calls==0);
 reset();files={{"not-in-panel.png",false}};current=0;
 assert(!RunPreviewFileOperation(KEY_F8,files,current,{})&&calls==0);
 reset();files=panel;current=0;
 assert(!RunPreviewFileOperation(KEY_F8,files,current,{},directory+"/other")&&calls==0);
 reset();files=panel;current=2;
 assert(RunPreviewFileOperation(KEY_F8,files,current,{"a.png","b.png","c.png"}));
 assert(files.empty()&&current==0);
}
'''
check('Preview plugin operations: selection, cancellation, rename, deletion and panel guards',
      prefix + operation + main)

viewer = 'plugins/preview/src/ImageAtFull.cpp'
image_view = 'plugins/preview/src/ImageView.cpp'
setup = section(viewer, '\tbool Setup(SMALL_RECT &rc, HANDLE dlg)', '\n\tvoid DraggingMove')
has_files = section('plugins/preview/src/ImageView.h', '\tbool HasFiles(', '\n#ifdef __APPLE__')
preload = section(image_view, 'bool ImageView::Preload(', '\nvoid ImageView::Pause()')
iterate_file = section(image_view, 'bool ImageView::IterateFile(', '\nstatic bool StatPreviewFile(')
show = section(viewer, 'static EXITED_DUE ShowImageAtFullInternal(', '\nEXITED_DUE ShowImageAtFull(')
exit_codes = section('plugins/preview/src/Common.h', 'enum EXITED_DUE', '\nextern PluginStartupInfo')
view_stubs = r'''
#include "plugins/preview/src/lng.h"
#include "far2l/far2sdk/farcolor.h"
using Files = std::vector<std::pair<std::string, bool>>;
using Viewport = std::array<int, 6>; // zoom, pan X/Y, angle, horizontal/vertical mirror
const Viewport adjusted{240, 12, -8, 91, 1, 1};
int preload_calls, setup_calls, resume_calls, dialog_calls, operation_key;
std::string expected_file;
std::vector<std::string> decode_attempts;
struct {
 bool compact = false;
 bool CompactFrame() const { return compact; }
 const wchar_t *Msg(int) const { return L"Hint"; }
} g_settings;
struct ImageView {
 Files _all_files;
 size_t _cur_file, _initial_file;
 Viewport viewport{};
 ImageView(size_t current, const Files &files) : _all_files(files), _cur_file(current), _initial_file(current) {}
 bool RefreshWGI() { ++preload_calls; return true; }
 bool PrepareImage() {
  decode_attempts.push_back(CurFile());
  return CurFile() != "b.txt" && CurFile() != "bad.png";
 }
 bool Preload(bool skip_unviewable = false);
 bool IterateFile(bool forward);
 SMALL_RECT GetPreferredRect(SMALL_RECT rc) const { --rc.Right; return rc; }
 bool Setup(SMALL_RECT &, void *, bool, bool) { ++setup_calls; viewport = {}; return true; }
 void Resume() { ++resume_calls; }
 void SetFiles(size_t current, const Files &files) { _initial_file = _cur_file = current; _all_files = files; viewport = {}; }
 size_t GetCurrentFileIndex() const { return _cur_file; }
 const std::string &CurFile() const { return _all_files[_cur_file].first; }
 std::string ErrorString() const { return {}; }
 std::unordered_set<std::string> GetSelection() const {
  std::unordered_set<std::string> selected;
  for (const auto &file : _all_files) if (file.second) selected.insert(file.first);
  return selected;
 }
'''
view_dialog = r'''
};
struct ImageViewAtFull : ImageView {
 using ImageView::ImageView;
 bool may_edit{}, may_select{}, may_operate{}, full_size{}, _is_configured{}, _first_draw{}, resume_view{};
 int operation_key{};
 HANDLE _dlg{};
 SMALL_RECT keybar_rect{};
 struct { void Init(int, bool, bool) {} } keybar;
'''
view_helpers = r'''
};
LONG_PTR WINAPI ImageDlgProc(HANDLE, int, int, LONG_PTR) { return 0; }
bool OpenStandardViewer(const std::string &, bool) { return false; }
std::wstring StrMB2Wide(const std::string &s) { return {s.begin(), s.end()}; }
'''
cancel_main = r'''
int main(int, char **argv)
{
 directory = argv[1];
 g_far.Control = Control;
 g_far.AdvControl = [](INT_PTR, int, void *out, void *) -> INT_PTR {
  *static_cast<SMALL_RECT *>(out) = {0, 0, 119, 34};
  return 1;
 };
 g_far.SaveScreen = [](int, int, int, int) -> HANDLE { return nullptr; };
 g_far.RestoreScreen = [](HANDLE) {};
 g_far.DialogFree = [](HANDLE) {};
 g_far.DialogInit = [](INT_PTR, int left, int top, int right, int bottom, const wchar_t *,
                     FarDialogItem *, unsigned, DWORD, DWORD, FARWINDOWPROC, LONG_PTR data) -> HANDLE {
  auto *iv = reinterpret_cast<ImageViewAtFull *>(data);
  SMALL_RECT rc{SHORT(left), SHORT(top), SHORT(right), SHORT(bottom)};
  assert(right == (g_settings.compact ? 118 : 119));
  assert(iv->Setup(rc, iv));
  return iv;
 };
 g_far.DialogRun = [](HANDLE dlg) -> int {
  auto *iv = static_cast<ImageViewAtFull *>(dlg);
  if (++dialog_calls == 1) {
   iv->viewport = adjusted;
   iv->operation_key = operation_key;
   return EXITED_DUE_OPERATION;
  }
  assert(dialog_calls == 2 && iv->CurFile() == expected_file);
  if (cancel) {
   assert(iv->viewport == adjusted && iv->GetSelection().count("b.png") == 1);
  } else {
   assert(iv->viewport == Viewport{} && iv->_initial_file == iv->GetCurrentFileIndex());
  }
  return EXITED_DUE_ESCAPE;
 };
 for (bool compact : {false, true}) {
  for (int key : std::array<int, 2>{KEY_SHIFTF6, KEY_F8}) {
   reset();
   cancel = true;
   panel[1].second = true;
   auto files = panel;
   std::unordered_set<std::string> selection;
   size_t final_file = 0;
   g_settings.compact = compact;
   operation_key = key;
   expected_file = "b.png";
   preload_calls = setup_calls = resume_calls = dialog_calls = 0;
   assert(ShowImageAtFullInternal(1, files, &selection, false, &final_file) == EXITED_DUE_ESCAPE);
   assert(calls == 1 && last_key == key && final_file == 1);
   assert(files == panel && selection.count("b.png") == 1);
   assert(setup_calls == 1 && resume_calls == 1 && preload_calls == int(compact));
  }
  reset();
  panel = {{"a.png", false}, {"b.txt", true}, {"bad.png", true}, {"c.png", true}};
  for (const auto &file : panel) std::ofstream(directory + "/" + file.first) << file.first;
  auto files = panel;
  std::unordered_set<std::string> selection;
  size_t final_file = 0;
  operation_key = KEY_SHIFTF8;
  expected_file = "c.png";
  preload_calls = setup_calls = resume_calls = dialog_calls = 0;
  decode_attempts.clear();
  assert(ShowImageAtFullInternal(0, files, &selection, false, &final_file) == EXITED_DUE_ESCAPE);
  assert(dialog_calls == 2 && final_file == 2 && files[final_file].first == "c.png");
  assert((decode_attempts == (compact ? std::vector<std::string>{"a.png", "b.txt", "bad.png", "c.png"}
                                     : std::vector<std::string>{"b.txt", "bad.png", "c.png"})));

  panel = {{"a.png", false}, {"b.txt", true}, {"bad.png", true}};
  std::ofstream(directory + "/a.png") << "a.png";
  files = panel;
  dialog_calls = 0;
  decode_attempts.clear();
  assert(ShowImageAtFullInternal(0, files, &selection, false, &final_file) == EXITED_DUE_ESCAPE);
  assert(dialog_calls == 1 && selection.size() == 2);
  assert((decode_attempts == (compact ? std::vector<std::string>{"a.png", "b.txt", "bad.png"}
                                     : std::vector<std::string>{"b.txt", "bad.png"})));
 }
}
'''
check('Preview preserves cancellation state and skips unviewable files after deletion',
      prefix + operation + '\n#include <array>\n' + exit_codes + view_stubs + has_files + view_dialog
      + setup + view_helpers + preload + iterate_file + show + cancel_main)

prefix = r'''
#include "far2l/far2sdk/farplug-wide.h"
#include <cassert>
#include <string>
PluginStartupInfo g_far{};
std::wstring StrMB2Wide(const std::string &s){return {s.begin(),s.end()};}
'''
standard_view = section('plugins/preview/src/Plugin.cpp', 'static unsigned int g_standard_view_depth',
                        '\nbool RunPreviewFileOperation(')
main = r'''
int main(){
 int view_calls=0,edit_calls=0;
 g_far.Viewer=[](const wchar_t *file,const wchar_t*,int,int,int,int,DWORD flags,UINT)->int{
  assert(std::wstring(file)==L"image.png"&&flags==0&&g_standard_view_depth==1);return 1;};
 g_far.Editor=[](const wchar_t*,const wchar_t*,int,int,int,int,DWORD flags,int,int,UINT)->int{
  assert(flags==0&&g_standard_view_depth==1);return EEC_MODIFIED;};
 assert(!OpenStandardViewer("image.png",false)&&g_standard_view_depth==0);
 assert(OpenStandardViewer("image.png",true)&&g_standard_view_depth==0);
}
'''
check('Preview native viewer/editor scope and modification result', prefix + standard_view + main)
