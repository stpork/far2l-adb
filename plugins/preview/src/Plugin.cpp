#include "Common.h"
#include "ImageView.h"
#include "Settings.h"
#include "PreviewLog.h"
#include "FileActions.h"
#include <utils.h>
#include <algorithm>
#include <sys/stat.h>
#include <filesystem>

PluginStartupInfo g_far;
FarStandardFunctions g_fsf;

void PurgeAccumulatedInputEvents()
{
	WINPORT(CheckForKeyPress)(NULL, NULL, 0, CFKP_KEEP_OTHER_EVENTS);
}

bool CheckForEscAndPurgeAccumulatedInputEvents()
{
	WORD keys[] = {VK_ESCAPE};
	if (WINPORT(CheckForKeyPress)(NULL, keys, ARRAYSIZE(keys),
		CFKP_KEEP_MATCHED_KEY_EVENTS | CFKP_KEEP_UNMATCHED_KEY_EVENTS | CFKP_KEEP_MOUSE_EVENTS | CFKP_KEEP_OTHER_EVENTS) == 0) {
		return false;
	}
	PurgeAccumulatedInputEvents();
	return true;
}

void RectReduce(SMALL_RECT &rc)
{
	if (rc.Right - rc.Left >= 2) {
		rc.Left++;
		rc.Right--;
	}
	if (rc.Bottom - rc.Top >= 2) {
		rc.Top++;
		rc.Bottom--;
	}
}

SHAREDSYMBOL void WINAPI SetStartupInfoW(const struct PluginStartupInfo *Info)
{
	g_far = *Info;
	g_fsf = *Info->FSF;
}

SHAREDSYMBOL void WINAPI GetPluginInfoW(struct PluginInfo *Info)
{
	Info->StructSize = sizeof(struct PluginInfo);
	Info->Flags = PF_VIEWER;

	static const wchar_t *menu_strings[1];
	menu_strings[0] = g_settings.Msg(M_TITLE);

	Info->PluginConfigStrings = menu_strings;
	Info->PluginConfigStringsNumber = 1;
	Info->PluginMenuStrings = menu_strings;
	Info->PluginMenuStringsNumber = 1;

	Info->CommandPrefix = L"preview:";
}

static std::pair<std::string, bool> GetPanelItem(int cmd, int index)
{
	std::pair<std::string, bool> out;
	out.second = false;
	size_t sz = g_far.Control(PANEL_ACTIVE, cmd, index, 0);
	if (sz) {
		static std::vector<char> s_buf;
		if (s_buf.size() < sz + 16) {
			s_buf.resize(std::max(s_buf.size() * 2, sz + 64));
		}
		sz = g_far.Control(PANEL_ACTIVE, cmd, index, (LONG_PTR)s_buf.data());
		const PluginPanelItem *ppi = (const PluginPanelItem *)s_buf.data();
		if (ppi->FindData.lpwszFileName && *ppi->FindData.lpwszFileName) {
			out.first = Wide2MB(ppi->FindData.lpwszFileName);
			out.second = (ppi->Flags & PPIF_SELECTED) != 0;
		}
	}
	return out;
}

static std::string GetCurrentPanelItem()
{
	const auto &fn_sel = GetPanelItem(FCTL_GETCURRENTPANELITEM, 0);
	return fn_sel.first;
}

std::string GetPreviewPanelDirectory()
{
	const int size = g_far.Control(PANEL_ACTIVE, FCTL_GETPANELDIR, 0, 0);
	if (size <= 1) return {};
	std::vector<wchar_t> path(size);
	g_far.Control(PANEL_ACTIVE, FCTL_GETPANELDIR, size, (LONG_PTR)path.data());
	return Wide2MB(path.data());
}

static bool IsCurrentPanelFile(const std::string &file)
{
	const std::string directory = GetPreviewPanelDirectory();
	const std::string current = GetCurrentPanelItem();
	return !directory.empty() && !current.empty()
		&& std::filesystem::path(file).lexically_normal()
			== (std::filesystem::path(directory) / current).lexically_normal();
}

static bool CanEditViewerFile(const std::string &file, const PanelInfo &panel)
{
	if (panel.Plugin) return false;
	// Find Files extracts archive entries here even when both panels are local.
	std::error_code error;
	const auto temp = std::filesystem::canonical(InMyTemp(), error);
	if (error) return false;
	const std::filesystem::path path(file);
	const auto entry_dir = std::filesystem::canonical(path.parent_path(), error);
	if (error) return false;
	const auto target = std::filesystem::canonical(path, error);
	if (error) return false;
	const auto outside_temp = [&temp](const std::filesystem::path &candidate) {
		const auto relative = candidate.lexically_relative(temp);
		return !relative.empty() && *relative.begin() == "..";
	};
	return outside_temp(entry_dir) && outside_temp(target);
}

// Opening a viewer from a hook can call back into Preview before it returns.
static unsigned int g_standard_view_depth = 0;

struct ViewerInterceptionPause {
	ViewerInterceptionPause() { ++g_standard_view_depth; }
	~ViewerInterceptionPause() { --g_standard_view_depth; }
};

bool OpenStandardViewer(const std::string &file, bool edit)
{
	ViewerInterceptionPause pause;
	const auto filename = StrMB2Wide(file);
	if (edit) {
		return g_far.Editor(filename.c_str(), nullptr, 0, 0, -1, -1, 0, -1, -1, CP_AUTODETECT) == EEC_MODIFIED;
	} else {
		g_far.Viewer(filename.c_str(), nullptr, 0, 0, -1, -1, 0, CP_AUTODETECT);
	}
	return false;
}

static bool PreviewFileEntryExists(const std::string &path)
{
	struct stat info{};
	return lstat(path.c_str(), &info) == 0;
}

bool RunPreviewFileOperation(int key, std::vector<std::pair<std::string, bool>> &files,
		size_t &current_file, const std::unordered_set<std::string> &selection,
		const std::string &expected_directory)
{
	PanelInfo pi{};
	g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
	if (pi.Plugin || pi.PanelType != PTYPE_FILEPANEL || !(pi.Flags & PFLAGS_REALNAMES)
			|| current_file >= files.size()) {
		return false;
	}

	const std::string panel_directory = GetPreviewPanelDirectory();
	if (panel_directory.empty() || panel_directory != expected_directory) return false;
	const std::string directory = panel_directory + '/';
	const std::string current_name = files[current_file].first;
	std::vector<std::pair<std::string, bool>> panel_items;
	int panel_index = -1;
	for (int i = 0; i < pi.ItemsNumber; ++i) {
		panel_items.emplace_back(GetPanelItem(FCTL_GETPANELITEM, i));
		if (panel_items.back().first == current_name) panel_index = i;
	}
	if (panel_index < 0 && !PreviewFileEntryExists(directory + current_name)) return false;

	g_far.Control(PANEL_ACTIVE, FCTL_BEGINSELECTION, 0, 0);
	for (size_t i = 0; i < panel_items.size(); ++i) {
		g_far.Control(PANEL_ACTIVE, FCTL_SETSELECTION, i,
			selection.count(panel_items[i].first) ? TRUE : FALSE);
	}
	g_far.Control(PANEL_ACTIVE, FCTL_ENDSELECTION, 0, 0);
	if (panel_index >= 0) {
		PanelRedrawInfo position{panel_index, pi.TopPanelItem};
		g_far.Control(PANEL_ACTIVE, FCTL_REDRAWPANEL, 0, (LONG_PTR)&position);
	}

	std::string renamed;
	if (key == KEY_SHIFTF6) {
		PreviewRenameFile(panel_directory, current_name, renamed);
	} else {
		std::vector<std::string> targets;
		if (key != KEY_SHIFTF8 && !selection.empty()) {
			for (const auto &file : files) {
				if (selection.count(file.first)) {
					targets.emplace_back(directory + file.first);
				}
			}
		} else {
			targets.emplace_back(directory + current_name);
		}
		PreviewDeleteFiles(targets, key == KEY_SHIFTDEL);
	}
	g_far.Control(PANEL_ACTIVE, FCTL_UPDATEPANEL, TRUE, 0);

	std::vector<std::pair<std::string, bool>> updated;
	size_t next_file = 0;
	for (size_t i = 0; i < files.size(); ++i) {
		const std::string &old_name = files[i].first;
		if (i != current_file && old_name == renamed) continue;
		if (i == current_file) next_file = updated.size();
		const std::string &name = (i == current_file && !renamed.empty()) ? renamed : old_name;
		// A panel refresh can hide an entry that still exists on disk.
		if (PreviewFileEntryExists(directory + name)) {
			updated.emplace_back(name, selection.count(old_name) != 0);
		}
	}
	files = std::move(updated);
	current_file = files.empty() ? 0 : std::min(next_file, files.size() - 1);
	return true;
}

static ssize_t GetPanelItemsForView(const std::string &name, std::vector<std::pair<std::string, bool>> &all_files)
{
	PanelInfo pi{};
	g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
	if (pi.ItemsNumber <= 0) {
		return -1;
	}

	// Check if panel has real filesystem paths
	// Plugin panels (ADB, MTP, etc.) without PFLAGS_REALNAMES have virtual files
	if (!(pi.Flags & PFLAGS_REALNAMES)) {
		DBG("Panel doesn't have real names (PFLAGS_REALNAMES not set), skipping panel navigation");
		return -1;
	}

	bool has_real_selection = false;
	ssize_t cur = -1;
	const auto &cur_fn = name.empty() ? GetCurrentPanelItem() : name;
	for (int i = 0; i < pi.ItemsNumber; ++i) {
		const auto &fn_sel = GetPanelItem(FCTL_GETPANELITEM, i);
		if (!fn_sel.first.empty() && fn_sel.first != "." && fn_sel.first != "..") {
			if (fn_sel.second) {
				has_real_selection = true;
			}
			if (fn_sel.first == cur_fn) {
				cur = all_files.size();
			}
			all_files.emplace_back(fn_sel);
		}
	}

	std::vector<std::pair<std::string, bool>> chosen_files;
	const auto saved_cur = cur;
	for (ssize_t i = 0; i != (ssize_t)all_files.size(); ++i) {
		if (i == saved_cur) {
			cur = chosen_files.size();
			chosen_files.emplace_back(all_files[i]);
		} else {
			if (has_real_selection) {
				if (all_files[i].second) {
					chosen_files.emplace_back(all_files[i]);
				}
			} else if (g_settings.MatchFile(all_files[i].first.c_str())) {
				chosen_files.emplace_back(all_files[i]);
			}
		}
	}
	all_files = std::move(chosen_files);
	return all_files.empty() ? -1 : cur;
}

static EXITED_DUE OpenPluginAtCurrentPanel(const std::string &name)
{
	DBG("OpenPluginAtCurrentPanel name=%s", name.c_str());

	std::vector<std::pair<std::string, bool>> all_items;
	ssize_t initial_file = GetPanelItemsForView(name, all_items);

	DBG("GetPanelItemsForView returned %zd items, initial=%zd",
		all_items.size(), initial_file);

	if (initial_file < 0) {
		return EXITED_DUE_ERROR;
	}

	size_t final_file_index = initial_file;
	const std::string panel_directory = GetPreviewPanelDirectory();
	std::unordered_set<std::string> selection;
	auto ed = ShowImageAtFull(initial_file, all_items, selection, false, &final_file_index);
	if (GetPreviewPanelDirectory() != panel_directory) return ed;

	std::string final_filename;
	if (final_file_index < all_items.size()) {
		final_filename = all_items[final_file_index].first;
	}

	PanelInfo pi{};
	g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
	if (pi.ItemsNumber > 0) {
		if (ed == EXITED_DUE_ENTER || ed == EXITED_DUE_ESCAPE) {
			std::vector<bool> selection_to_apply;
			selection_to_apply.reserve(pi.ItemsNumber);
			for (int i = 0; i < pi.ItemsNumber; ++i) {
				const auto &fn_sel = GetPanelItem(FCTL_GETPANELITEM, i);
				selection_to_apply.emplace_back(selection.find(fn_sel.first) != selection.end());
			}
			g_far.Control(PANEL_ACTIVE, FCTL_BEGINSELECTION, 0, 0);
			for (size_t i = 0; i < selection_to_apply.size(); ++i) {
				BOOL selected = selection_to_apply[i] ? TRUE : FALSE;
				g_far.Control(PANEL_ACTIVE, FCTL_SETSELECTION, i, (LONG_PTR)selected);
			}
			g_far.Control(PANEL_ACTIVE, FCTL_ENDSELECTION, 0, 0);
		}

		PanelRedrawInfo ri = {};
		ri.CurrentItem = pi.CurrentItem;
		ri.TopPanelItem = pi.TopPanelItem;

		if (!final_filename.empty()) {
			for (int i = 0; i < pi.ItemsNumber; ++i) {
				const auto &fn_sel = GetPanelItem(FCTL_GETPANELITEM, i);
				if (fn_sel.first == final_filename) {
					ri.CurrentItem = i;
					ri.TopPanelItem = i;
					break;
				}
			}
		}

		g_far.Control(PANEL_ACTIVE, FCTL_REDRAWPANEL, 0, (LONG_PTR)&ri);
	}
	return ed;
}

static EXITED_DUE OpenPluginAtSomePath(const std::string &name, bool silent)
{
	return ShowImageAtFull(name, silent);
}

static bool g_manual_quick_view = false;

static bool GetQuickViewPanel(PanelInfo &panel)
{
	for (HANDLE side : {PANEL_PASSIVE, PANEL_ACTIVE}) {
		if (g_far.Control(side, FCTL_GETPANELINFO, 0, (LONG_PTR)&panel)
				&& panel.Visible && panel.PanelType == PTYPE_QVIEWPANEL) return true;
	}
	return false;
}

static void OpenAtCurrentPanelItem()
{
	const auto &fn_sel = GetCurrentPanelItem();
	if (!fn_sel.empty()) {
		struct PanelInfo pi{};
		g_far.Control(PANEL_PASSIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
		if (pi.Visible && pi.PanelType == PTYPE_QVIEWPANEL) {
			g_manual_quick_view = true;
			ShowImageAtQV(fn_sel,
				SMALL_RECT {
					SHORT(pi.PanelRect.left), SHORT(pi.PanelRect.top),
					SHORT(pi.PanelRect.right), SHORT(pi.PanelRect.bottom)
				}
			);
		} else {
			OpenPluginAtCurrentPanel(fn_sel);
		}
	}
}

// far2l plugin protocol: return this from OpenFilePluginW to signal "handled, close temp handle"
static const HANDLE FAR_PLUGIN_HANDLED = (HANDLE)(intptr_t)(-2);

SHAREDSYMBOL HANDLE WINAPI OpenPluginW(int OpenFrom, INT_PTR Item)
{
	if (!g_settings.Enabled()) {
		return INVALID_HANDLE_VALUE;
	}
	if (OpenFrom == OPEN_PLUGINSMENU) {
		OpenAtCurrentPanelItem();

	} else if (OpenFrom == OPEN_VIEWER) {
		ViewerInfo vi{sizeof(ViewerInfo), 0};
		if (g_far.ViewerControl(VCTL_GETINFO, &vi)) {
			if (vi.FileName && g_settings.MatchFile(Wide2MB(vi.FileName).c_str())) {
				PanelInfo pi{};
				g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
				const auto file = Wide2MB(vi.FileName);
				ShowImageAtFull(file, false, CanEditViewerFile(file, pi));
			}
		}

	} else if (OpenFrom == OPEN_COMMANDLINE && Item > 0xfff) {
		std::string path = Wide2MB((const wchar_t *)Item);
		// Trim command whitespace and keep literal POSIX filename characters.
		auto first_non_space = path.find_first_not_of(' ');
		path.erase(0, first_non_space == std::string::npos ? path.size() : first_non_space);
		while (path.size() >= 2 && path[0] == '.' && path[1] == '/') {
			path.erase(0, 2);
		}
		if (path.empty()) {
			OpenAtCurrentPanelItem();
		} else if (path.find('/') == std::string::npos) {
			OpenPluginAtCurrentPanel(path);
		} else {
			OpenPluginAtSomePath(path, false);
		}
	}

	return INVALID_HANDLE_VALUE;
}

SHAREDSYMBOL void WINAPI ExitFARW(void)
{
	DismissImageAtQV();
}

SHAREDSYMBOL void WINAPI ClosePluginW(HANDLE hPlugin) {}
SHAREDSYMBOL int WINAPI ProcessEventW(HANDLE hPlugin, int Event, void *Param) { return FALSE; }

// VE_READ runs before Far inserts the viewer frame. Close only that frame once it is active.
static std::unordered_set<int> previewed_viewers;

static void UpdateQuickViewImage(const std::string &file)
{
	WindowInfo window{};
	window.Pos = -1;
	if (!g_far.AdvControl(g_far.ModuleNumber, ACTL_GETSHORTWINDOWINFO, &window, nullptr)
			|| window.Type != WTYPE_PANELS) return;

	if (!g_settings.MatchFile(std::filesystem::path(file).filename().c_str())) {
		DismissImageAtQV();
		return;
	}

	PanelInfo panel{};
	if (GetQuickViewPanel(panel)) {
		const auto &rect = panel.PanelRect;
		ShowImageAtQV(file, {SHORT(rect.left), SHORT(rect.top), SHORT(rect.right), SHORT(rect.bottom)});
	}
}

SHAREDSYMBOL int WINAPI ProcessViewerEventW(int Event,void *Param)
{
	if (!g_settings.Enabled() || g_standard_view_depth) {
		return FALSE;
	}
	DBG("ProcessViewerEventW Event=%d", Event);
	if (Param && (Event == VE_GOTFOCUS || Event == VE_REDRAW || Event == VE_CLOSE)) {
		int id = *static_cast<int *>(Param);
		if (previewed_viewers.erase(id) && Event != VE_CLOSE) {
			if (g_far.ViewerControl(VCTL_QUIT, nullptr)) return TRUE;
			previewed_viewers.insert(id);
		}
	}
	if (Event == VE_GOTFOCUS) {
		DismissImageAtQV();
		return FALSE;
	}
	if (Event != VE_READ && Event != VE_CLOSE
			&& !(Event == VE_REDRAW && (g_settings.OpenInQV() || g_manual_quick_view) && !IsShowingImageAtQV())) {
		return FALSE;
	}

	ViewerInfo vi{sizeof(ViewerInfo), 0};
	if (!g_far.ViewerControl(VCTL_GETINFO, &vi)) return FALSE;

	if (vi.Options & VOPT_QUICKVIEW) {
		if (Event == VE_CLOSE) {
			DismissImageAtQV();
			PanelInfo panel{};
			if (g_manual_quick_view && !GetQuickViewPanel(panel)) g_manual_quick_view = false;
		} else if ((g_settings.OpenInQV() || g_manual_quick_view) && vi.FileName) {
			UpdateQuickViewImage(Wide2MB(vi.FileName));
		}
		return FALSE;
	}
	if (Event != VE_READ) return FALSE;

	const std::string file = vi.FileName ? Wide2MB(vi.FileName) : std::string{};
	ViewerInterceptionPause pause;
	DismissImageAtQV();
	if (!g_settings.OpenInFV() || file.empty()) return FALSE;

	const auto name = std::filesystem::path(file).filename().string();
	if (!g_settings.MatchFile(name.c_str())) return FALSE;

	PanelInfo panel{};
	g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&panel);
	const bool quick_view_focused = panel.PanelType == PTYPE_QVIEWPANEL;
	if (quick_view_focused) {
		g_far.Control(PANEL_PASSIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&panel);
	}
	const auto result = !quick_view_focused && !panel.Plugin && (panel.Flags & PFLAGS_REALNAMES)
			&& IsCurrentPanelFile(file)
		? OpenPluginAtCurrentPanel(name)
		: ShowImageAtFull(file, false, CanEditViewerFile(file, panel));
	if (result != EXITED_DUE_ERROR) {
		previewed_viewers.insert(vi.ViewerID);
		return TRUE;
	}
	return FALSE;
}

SHAREDSYMBOL int WINAPI ProcessEditorEventW(int Event, void *)
{
	if (Event == EE_READ || Event == EE_GOTFOCUS) {
		DismissImageAtQV();
	}
	return FALSE;
}

SHAREDSYMBOL int WINAPI ConfigureW(int ItemNumber)
{
	g_settings.ConfigurationDialog();
	return 1;
}

SHAREDSYMBOL HANDLE WINAPI _export OpenFilePluginW(const wchar_t *Name, const unsigned char *Data, int DataSize, int OpMode)
{
	if (!g_settings.Enabled() || g_standard_view_depth || (OpMode & OPM_QUICKVIEW)) {
		return INVALID_HANDLE_VALUE;
	}
	DBG("OpenFilePluginW Name=%ls OpMode=0x%x DataSize=%d",
		Name ? Name : L"(null)", OpMode, DataSize);

	if (Name) {
		// Name already contains full path - for plugin files, far2l extracts to temp
		const std::string path_mb = Wide2MB(Name);
		const wchar_t *slash = wcsrchr(Name, L'/');
		const std::string filename_mb = Wide2MB(slash ? slash + 1 : Name);

		DBG("path=%s filename=%s match=%d", path_mb.c_str(), filename_mb.c_str(),
			g_settings.MatchFile(filename_mb.c_str()) ? 1 : 0);

		if (g_settings.MatchFile(filename_mb.c_str())) {
			// Check if panel has real filesystem paths (for navigation support)
			PanelInfo pi{};
			g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
			bool has_real_paths = (pi.Flags & PFLAGS_REALNAMES) != 0;
			DBG("has_real_paths=%d", has_real_paths);

			// For real filesystem paths, use panel navigation
			// For plugin/temp paths, show single file
			auto show_image = [&]() -> EXITED_DUE {
			ViewerInterceptionPause pause;
			DismissImageAtQV();
				if (has_real_paths) {
					return OpenPluginAtCurrentPanel(filename_mb);
				} else {
					return ShowImageAtFull(path_mb, false, false);
				}
			};

			// Handle Enter
			if (OpMode == 0 && g_settings.OpenByEnter()) {
				DBG("handling Enter");
				EXITED_DUE result = show_image();
				DBG("show_image returned %d", (int)result);
				if (result != EXITED_DUE_ERROR) {
					return FAR_PLUGIN_HANDLED;
				}
			}
			// Handle Ctrl+PgDn
			else if ((OpMode & OPM_PGDN) && g_settings.OpenByCtrlPgDn()) {
				DBG("handling Ctrl+PgDn");
				EXITED_DUE result = show_image();
				DBG("show_image returned %d", (int)result);
				if (result != EXITED_DUE_ERROR) {
					return FAR_PLUGIN_HANDLED;
				}
			}
			// Handle F3 (view) - Override F3 viewer setting
			else if ((OpMode & OPM_VIEW) && g_settings.OpenInFV()) {
				DBG("handling F3");
				EXITED_DUE result = show_image();
				DBG("show_image returned %d", (int)result);
				if (result != EXITED_DUE_ERROR) {
					return FAR_PLUGIN_HANDLED;
				}
			}
		}
	}

	return INVALID_HANDLE_VALUE;
}
