"""Exercise the production viewer/editor hooks with Far's viewer flags."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'testing/perf-regressions'))
from common import check, section

source = 'plugins/preview/src/Plugin.cpp'
pause = section(source, 'static unsigned int g_standard_view_depth', 'bool OpenStandardViewer')
can_edit = section(source, 'static bool CanEditViewerFile', '// Opening a viewer')
manual_view = section(source, 'static bool g_manual_quick_view', '// far2l plugin protocol')
handler = section(source, 'static std::unordered_set<int> previewed_viewers',
                  'SHAREDSYMBOL int WINAPI ConfigureW')
check('Preview manual Quick View, read-only extracted files and viewer-specific close', r'''
#include "far2l/far2sdk/farplug-wide.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#define DBG(...) ((void)0)

int id=7, closes=0, full_shows=0, quick_shows=0;
int window_type=WTYPE_PANELS;
bool quick_view=true, quick_view_focused=false, overlay=false;
bool quick_view_visible=true, full_editable=false;
std::wstring viewer_file;
std::string quick_file, full_file, temp_dir;
struct {
    bool enabled=true, in_full_view=true, in_quick_view=true;
    bool Enabled() const { return enabled; }
    bool OpenInFV() const { return in_full_view; }
    bool OpenInQV() const { return in_quick_view; }
    bool MatchFile(const char *name) const { return std::string(name)=="file.png"; }
} g_settings;
struct {
    int ModuleNumber=0;
    int Control(HANDLE side,int,int,LONG_PTR data) {
        auto &panel=*reinterpret_cast<PanelInfo*>(data);
        panel={};
        panel.Visible=quick_view_visible;
        panel.PanelType=(side==PANEL_ACTIVE)==quick_view_focused ? PTYPE_QVIEWPANEL : PTYPE_FILEPANEL;
        panel.PanelRect.left=side==PANEL_ACTIVE ? 0 : 60;
        return TRUE;
    }
    int AdvControl(int,int command,void *data,void*) {
        assert(command==ACTL_GETSHORTWINDOWINFO);
        static_cast<WindowInfo*>(data)->Type=window_type;
        return TRUE;
    }
    int ViewerControl(int cmd,void *p) {
        if (cmd==VCTL_QUIT) { ++closes; return TRUE; }
        auto &info=*static_cast<ViewerInfo*>(p);
        info.ViewerID=id;
        info.Options=quick_view ? VOPT_QUICKVIEW : 0;
        info.FileName=viewer_file.c_str();
        return TRUE;
    }
} g_far;
bool IsCurrentPanelFile(const std::string&) { return false; }
std::string GetCurrentPanelItem() { return "file.png"; }
const std::string &InMyTemp() { return temp_dir; }
std::string Wide2MB(const wchar_t *p) { return {p,p+wcslen(p)}; }
bool IsShowingImageAtQV() { return overlay; }
void DismissImageAtQV() { overlay=false; }
void ShowImageAtQV(const std::string &file,SMALL_RECT rect) {
    assert(rect.Left==(quick_view_focused ? 0 : 60));
    quick_file=file;
    overlay=true;
    ++quick_shows;
}
enum EXITED_DUE { EXITED_DUE_ERROR, EXITED_DUE_ESCAPE };
EXITED_DUE result=EXITED_DUE_ERROR;
EXITED_DUE ShowImageAtFull(const std::string &file,bool,bool editable) {
    assert(!overlay);
    full_file=file;
    full_editable=editable;
    ++full_shows;
    return result;
}
EXITED_DUE OpenPluginAtCurrentPanel(const std::string&) { assert(false); return EXITED_DUE_ERROR; }
''' + can_edit + manual_view + pause + handler + r'''
int main(int, char **argv) {
    const auto root=std::filesystem::path(argv[1]);
    temp_dir=(root/"far2l-temp").string();
    const auto local=root/"file.png";
    const auto extracted=std::filesystem::path(temp_dir)/"archive.tmp/file.png";
    std::filesystem::create_directories(extracted.parent_path());
    std::ofstream(local) << "local file";
    std::ofstream(extracted) << "extracted file";
    viewer_file=local.wstring();
    assert(!ProcessViewerEventW(VE_READ,nullptr));
    assert(overlay && quick_shows==1 && quick_file==local.string() && full_shows==0);

    // A standard viewer with the Quick View panel still present must clear the image.
    quick_view=false;
    g_settings.in_full_view=false;
    assert(!ProcessViewerEventW(VE_READ,nullptr));
    assert(!overlay && full_shows==0);
    assert(!ProcessViewerEventW(VE_CLOSE,&id) && !overlay);

    // A panel repaint can restore the image when Far returns from the viewer.
    quick_view=true;
    window_type=WTYPE_VIEWER;
    ProcessViewerEventW(VE_REDRAW,&id);
    assert(!overlay);
    window_type=WTYPE_PANELS;
    quick_view_focused=true;
    ProcessViewerEventW(VE_REDRAW,&id);
    assert(overlay && quick_shows==2);

    assert(!ProcessEditorEventW(EE_READ,nullptr) && !overlay);
    ProcessViewerEventW(VE_REDRAW,&id);
    assert(overlay);
    assert(!ProcessEditorEventW(EE_GOTFOCUS,nullptr) && !overlay);
    ProcessViewerEventW(VE_REDRAW,&id);
    assert(overlay);

    // Opening fullscreen Preview clears the panel image before rendering or falling back.
    g_settings.in_full_view=true;
    quick_view=false;
    assert(!ProcessViewerEventW(VE_READ,nullptr));
    assert(!ProcessViewerEventW(VE_GOTFOCUS,&id));
    assert(!ProcessViewerEventW(VE_REDRAW,&id));
    assert(!overlay && full_shows==1 && closes==0);
    assert(full_editable && full_file==local.string());
    result=EXITED_DUE_ESCAPE;
    assert(ProcessViewerEventW(VE_READ,nullptr) && closes==0);
    int other=8;
    assert(!ProcessViewerEventW(VE_GOTFOCUS,&other));
    assert(ProcessViewerEventW(VE_GOTFOCUS,&id));
    assert(!ProcessViewerEventW(VE_REDRAW,&id) && closes==1);
    assert(ProcessViewerEventW(VE_READ,nullptr));
    ProcessViewerEventW(VE_CLOSE,&id);
    assert(!ProcessViewerEventW(VE_GOTFOCUS,&id) && closes==1);

    quick_view=true;
    ProcessViewerEventW(VE_REDRAW,&id);
    assert(overlay);
    ProcessViewerEventW(VE_CLOSE,&id);
    assert(!overlay);

    quick_view_focused=false;
    g_settings.in_quick_view=false;
    OpenAtCurrentPanelItem();
    assert(overlay && g_manual_quick_view);
    ProcessViewerEventW(VE_CLOSE,&id);
    assert(!overlay && g_manual_quick_view);
    viewer_file=L"/panel/text.txt";
    ProcessViewerEventW(VE_READ,nullptr);
    assert(!overlay && g_manual_quick_view);
    viewer_file=local.wstring();
    ProcessViewerEventW(VE_READ,nullptr);
    assert(overlay && quick_file==local.string());
    quick_view_visible=false;
    ProcessViewerEventW(VE_CLOSE,&id);
    assert(!overlay && !g_manual_quick_view);
    quick_view_visible=true;
    ProcessViewerEventW(VE_READ,nullptr);
    assert(!overlay);

    // Archive search results arrive through the viewer hook with ordinary local panels.
    quick_view=false;
    result=EXITED_DUE_ERROR;
    viewer_file=extracted.wstring();
    assert(!ProcessViewerEventW(VE_READ,nullptr));
    assert(!full_editable && full_file==extracted.string());
    const auto outside_link=root/"link.png";
    std::filesystem::create_symlink(extracted, outside_link);
    assert(!CanEditViewerFile(outside_link.string(), PanelInfo{}));
    const auto inside_link=extracted.parent_path()/"link.png";
    std::filesystem::create_symlink(local, inside_link);
    assert(!CanEditViewerFile(inside_link.string(), PanelInfo{}));
}
''')
