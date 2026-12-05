#include "Common.h"
#include "ImageView.h"
#include "Settings.h"
#include "PreviewLog.h"
#include "PreviewKeyBar.h"
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <fcntl.h>

extern char **environ;

class ImageViewAtFull : public ImageView
{
	WinportGraphicsInfo _drag_wgi{};
	HANDLE _dlg{NULL};
	COORD _drag_prev_pos{}, _drag_pending{};
	bool _dragging{false};

protected:
	virtual void DenoteInfoAndPan(const std::string &info, const std::string &pan)
	{
		const int visible_box_dlgid = CurFileSelected() ? 1 : 0;
		const int invisible_box_dlgid = CurFileSelected() ? 0 : 1;
		const int hint_text_dlgid = 3;
		const int pan_text_dlgid = 4;
		const int info_text_dlgid = 5;

		ConsoleRepaintsDeferScope crds(NULL);
		std::wstring ws_title = CurFileSelected() ? L"* " : L"  ";
		StrMB2Wide(CurFile(), ws_title, true);
		FarDialogItemData dd_title = { ws_title.size(), (wchar_t*)ws_title.c_str() };

		// update pan and info lengthes before title, so title will paint over previous one
		// but texts  - after title, so text it will get drawn after title, and due to that - will remain visible
		const auto &ws_pan = StrMB2Wide(pan);
		FarDialogItem di{};
		if (g_far.SendDlgMessage(_dlg, DM_GETDLGITEMSHORT, pan_text_dlgid, (LONG_PTR)&di)) {
			di.X2 = di.X1 + (ws_pan.empty() ? 0 : ws_pan.size() - 1);
			g_far.SendDlgMessage(_dlg, DM_SETDLGITEMSHORT, pan_text_dlgid, (LONG_PTR)&di);
		}
		const auto &ws_info = StrMB2Wide(info);
		if (g_far.SendDlgMessage(_dlg, DM_GETDLGITEMSHORT, info_text_dlgid, (LONG_PTR)&di)) {
			di.X1 = di.X2 - (ws_info.empty() ? 0 : ws_info.size() - 1);
			g_far.SendDlgMessage(_dlg, DM_SETDLGITEMSHORT, info_text_dlgid, (LONG_PTR)&di);
		}

		g_far.SendDlgMessage(_dlg, DM_SHOWITEM, invisible_box_dlgid, 0);
		g_far.SendDlgMessage(_dlg, DM_SHOWITEM, visible_box_dlgid, 1);

		g_far.SendDlgMessage(_dlg, DM_SETTEXT, 0, (LONG_PTR)&dd_title);
		g_far.SendDlgMessage(_dlg, DM_SETTEXT, 1, (LONG_PTR)&dd_title);

		if (g_far.SendDlgMessage(_dlg, DM_GETDLGITEMSHORT, visible_box_dlgid, (LONG_PTR)&di)) {
			int X1 = di.X1, X2 = di.X2;
			const int hint_length = g_far.SendDlgMessage(_dlg, DM_GETTEXTPTR, hint_text_dlgid, 0);
			if (g_far.SendDlgMessage(_dlg, DM_GETDLGITEMSHORT, hint_text_dlgid, (LONG_PTR)&di)) {
				di.X1 = std::max(X1, int(X1 + X2 + 1 - hint_length) / 2);
				di.X2 = std::min(X2, int(di.X1 + hint_length - 1));
				g_far.SendDlgMessage(_dlg, DM_SETDLGITEMSHORT, hint_text_dlgid, (LONG_PTR)&di);
			}
		}

		FarDialogItemData dd_pan = { ws_pan.size(), (wchar_t*)ws_pan.c_str() };
		g_far.SendDlgMessage(_dlg, DM_SETTEXT, pan_text_dlgid, (LONG_PTR)&dd_pan);

		FarDialogItemData dd_info = { ws_info.size(), (wchar_t*)ws_info.c_str() };
		g_far.SendDlgMessage(_dlg, DM_SETTEXT, info_text_dlgid, (LONG_PTR)&dd_info);

		ImageView::DenoteInfoAndPan(info, pan);
	}

public:
	bool may_select{false};
	bool may_operate{false};
	bool may_edit{true};
	bool full_size{false};
	bool _first_draw{true};
	bool _is_configured{false};
	bool resume_view{false};
	int operation_key{0};
	int pressed_function{0};
	SMALL_RECT keybar_rect{};
	PreviewKeyBar keybar;

	ImageViewAtFull(size_t initial_file, const std::vector<std::pair<std::string, bool> > &all_files)
		: ImageView(initial_file, all_files)
	{
	}

	bool Setup(SMALL_RECT &rc, HANDLE dlg)
	{
		_dlg = dlg;
		_first_draw = true;
		if (resume_view) {
			Resume();
			return true;
		}
		bool res = ImageView::Setup(rc, nullptr, _is_configured, false);
		if (res) _is_configured = true;
		return res;
	}

	void DraggingMove(COORD pos)
	{
		if (!_dragging) {
			_dragging = true;
			_drag_pending = COORD{};
			if (!WINPORT(GetConsoleImageCaps)(NULL, sizeof(_drag_wgi), &_drag_wgi)) {
				DBG("GetConsoleImageCaps failed");
				_drag_wgi.PixPerCell = COORD{}; // essentially disable dragging
			}
		} else {
			_drag_pending.X+= SHORT((_drag_prev_pos.X - pos.X) * _drag_wgi.PixPerCell.X);
			_drag_pending.Y+= SHORT((_drag_prev_pos.Y - pos.Y) * _drag_wgi.PixPerCell.Y);
		}
		_drag_prev_pos = pos;
	}

	void DraggingApplyMoves()
	{
		if (_drag_pending.X != 0 || _drag_pending.Y != 0) {
			COORD actual = ShiftByPixels(_drag_pending);
			if (_dragging) {
				_drag_pending.X-= actual.X;
				_drag_pending.Y-= actual.Y;
			} else {
				_drag_pending = COORD{};
			}
		}
	}

	void DraggingFinish()
	{
		if (_dragging) {
			_dragging = false;
			DraggingApplyMoves();
		}
	}
};

static LONG_PTR WINAPI ImageDlgProc(HANDLE hDlg, int Msg, int Param1, LONG_PTR Param2)
{
	switch (Msg) {
		case DN_MOUSEEVENT:
		{
			ImageViewAtFull *iv = (ImageViewAtFull *)g_far.SendDlgMessage(hDlg, DM_GETDLGDATA, 0, 0);
			const MOUSE_EVENT_RECORD *me = (const MOUSE_EVENT_RECORD *)Param2;
			if (me->dwMousePosition.Y == iv->keybar_rect.Bottom || iv->pressed_function) {
				iv->DraggingFinish();
				const int modifiers = ((me->dwControlKeyState & SHIFT_PRESSED) ? KEY_SHIFT : 0)
					| ((me->dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) ? KEY_CTRL : 0)
					| ((me->dwControlKeyState & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED)) ? KEY_ALT : 0);
				if (iv->keybar.Update(modifiers)) iv->keybar.Draw(iv->keybar_rect.Left, iv->keybar_rect.Bottom);
				const int key = me->dwMousePosition.Y == iv->keybar_rect.Bottom
					? iv->keybar.KeyAt(me->dwMousePosition.X - iv->keybar_rect.Left) : 0;
				if ((me->dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) && !me->dwEventFlags) {
					iv->pressed_function = key;
				} else if (!me->dwButtonState) {
					const int pressed = iv->pressed_function;
					iv->pressed_function = 0;
					if (key && key == pressed) ImageDlgProc(hDlg, DN_KEY, 0, key);
				}
				return FALSE;
			}
			if ( (me->dwButtonState & RIGHTMOST_BUTTON_PRESSED) != 0 && (me->dwEventFlags & MOUSE_MOVED)  == 0) {
				if ((me->dwControlKeyState & (SHIFT_PRESSED | LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) != 0) {
					iv->Rotate(-90);
				} else {
					iv->Rotate(90);
				}

			} else if ((me->dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) != 0) {
				iv->DraggingMove(me->dwMousePosition);
				if (!WINPORT(WaitConsoleInput)(NULL, 0)) { // avoid movements 'accumulation'
					iv->DraggingApplyMoves();
				}
			} else {
				iv->DraggingFinish();
			}
		}
		return TRUE;

		case DN_INITDIALOG:
		{
			g_far.SendDlgMessage(hDlg, DM_SETDLGDATA, 0, Param2);
			SMALL_RECT rc;
			g_far.SendDlgMessage(hDlg, DM_GETDLGRECT, 0, (LONG_PTR)&rc);

			ImageViewAtFull *iv = (ImageViewAtFull *)Param2;
			if (!iv->full_size) {
				RectReduce(rc);
			} else if (rc.Bottom > rc.Top) {
				// Keep the existing frame hints visible even in full-screen image mode.
				--rc.Bottom;
			}
			if (iv->Setup(rc, hDlg)) {
				g_far.SendDlgMessage(hDlg, DM_SETMOUSEEVENTNOTIFY, 1, 0);
			} else {
				g_far.SendDlgMessage(hDlg, DM_CLOSE, EXITED_DUE_ERROR, 0);
			}
		}
		return TRUE;

		case DN_KEY:
		{
			ImageViewAtFull *iv = (ImageViewAtFull *)g_far.SendDlgMessage(hDlg, DM_GETDLGDATA, 0, 0);
			if (Param1 == -1) {
				if (iv->keybar.Update(Param2)) iv->keybar.Draw(iv->keybar_rect.Left, iv->keybar_rect.Bottom);
				return TRUE;
			}
			int action_key = (int)Param2;
			if (action_key & KEY_RCTRL) action_key = (action_key & ~KEY_RCTRL) | KEY_CTRL;
			if (action_key & KEY_RALT) action_key = (action_key & ~KEY_RALT) | KEY_ALT;
			const int file_operation = PreviewFileOperationKey(action_key);
			if (file_operation || action_key == KEY_F3 || action_key == KEY_F4) {
				if ((!file_operation || iv->may_operate) && (action_key != KEY_F4 || iv->may_edit)) {
					PurgeAccumulatedInputEvents();
					iv->operation_key = file_operation ? file_operation : action_key;
					iv->Pause();
					g_far.SendDlgMessage(hDlg, DM_CLOSE, EXITED_DUE_OPERATION, 0);
				}
				return TRUE;
			}

#ifdef __APPLE__
			// Test the complete key before stripping modifiers (Ctrl+Ins must not select a file).
			const auto copy_key = (Param2 & KEY_RCTRL) ? ((Param2 & ~KEY_RCTRL) | KEY_CTRL) : Param2;
			if (copy_key == KEY_CTRLC || copy_key == (KEY_CTRL | 'c')
					|| copy_key == KEY_CTRLINS || copy_key == KEY_CTRLNUMPAD0) {
				if (!iv->CopyToClipboard()) {
					WINPORT(DeleteConsoleImage)(NULL, WINPORT_IMAGE_ID);
					const wchar_t *items[] = {g_settings.Msg(M_TITLE),
						g_settings.Msg(M_FAILED_COPY), g_settings.Msg(M_OK)};
					g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, items, ARRAYSIZE(items), 1);
					iv->ForceShow();
				}
				return TRUE;
			}
#endif
			const bool shift = (((int)Param2) & KEY_SHIFT) != 0;
			const int delta = shift ? 1 : 10;
			const int key = (int)(Param2 & ~(KEY_SHIFT | KEY_CTRL | KEY_ALT));
			const bool has_alt = (((int)Param2) & KEY_ALT) != 0;
			if (key >= KEY_F1 && key <= KEY_F12 && action_key != key) return TRUE;
			PurgeAccumulatedInputEvents();
			switch (key) {
				case 'a': case 'A': case KEY_MULTIPLY: case '*':
					g_settings.SetDefaultScale(Settings::FIT_AUTO);
					iv->Reset(true);
					break;
				case 'z': case 'Z': case KEY_DIVIDE: case '/':
					g_settings.SetDefaultScale(Settings::FIT_ORIGINAL);
					iv->Reset(true);
					break;
				case 's': case 'S':
					iv->CycleFitMode();
					break;
				case KEY_CLEAR: case '=': iv->Reset(false); break;
				case KEY_ADD: case '+': iv->Scale(delta); break;
				case KEY_SUBTRACT: case '-': iv->Scale(-delta); break;
				case KEY_MSWHEEL_UP: iv->Scale(delta); break;
				case KEY_MSWHEEL_DOWN: iv->Scale(-delta); break;
				// Pan with Alt+arrows
				case KEY_NUMPAD6: if (has_alt) iv->Shift(delta, 0); break;
				case KEY_NUMPAD4: if (has_alt) iv->Shift(-delta, 0); break;
				case KEY_NUMPAD2: if (has_alt) iv->Shift(0, delta); break;
				case KEY_NUMPAD8: if (has_alt) iv->Shift(0, -delta); break;
				case KEY_NUMPAD9: if (has_alt) iv->Shift(delta, -delta); break;
				case KEY_NUMPAD1: if (has_alt) iv->Shift(-delta, delta); break;
				case KEY_NUMPAD3: if (has_alt) iv->Shift(delta, delta); break;
				case KEY_NUMPAD7: if (has_alt) iv->Shift(-delta, -delta); break;
				// Navigation: arrows, Up/Down = first/last
				case KEY_RIGHT: if (has_alt) iv->Shift(delta, 0); else iv->Iterate(true); break;
				case KEY_LEFT: if (has_alt) iv->Shift(-delta, 0); else iv->Iterate(false); break;
				case KEY_DOWN: if (has_alt) iv->Shift(0, delta); else iv->Last(); break;
				case KEY_UP: if (has_alt) iv->Shift(0, -delta); else iv->Home(); break;
				// Zoom with PgUp/PgDn (Shift for precise 1%)
				case KEY_PGUP: iv->Scale(shift ? 1 : delta); break;
				case KEY_PGDN: iv->Scale(shift ? -1 : -delta); break;
				// Rotation: Home/End = 90°, Shift+Home/Shift+End = 1°
				case KEY_HOME: if (shift) iv->RotateFine(-1); else iv->Rotate(-90); break;
				case KEY_END: if (shift) iv->RotateFine(1); else iv->Rotate(90); break;
				case KEY_TAB: iv->Rotate(shift ? -90 : 90); break;
				case KEY_INS: case KEY_NUMPAD0:
					if (iv->may_select)
						iv->ToggleSelection();
					break;
				case KEY_SPACE:
					if (iv->may_select)
						iv->Select();
					break;
				case KEY_BS:
					if (iv->may_select)
						iv->Deselect();
					break;
				case KEY_ENTER: case KEY_NUMENTER: case 'o': case 'O':
					// Open in default OS viewer securely without leaving zombie processes
					{
						std::string filename = iv->CurFile();
#ifdef __APPLE__
						const char *cmd[] = {"open", filename.c_str(), nullptr};
#else
						const char *cmd[] = {"xdg-open", filename.c_str(), nullptr};
#endif
						pid_t pid;
						struct ActionsGuard {
							posix_spawn_file_actions_t a;
							ActionsGuard() { posix_spawn_file_actions_init(&a); }
							~ActionsGuard() { posix_spawn_file_actions_destroy(&a); }
						} actions;
						posix_spawn_file_actions_addopen(&actions.a, 0, "/dev/null", O_RDONLY, 0);
						posix_spawn_file_actions_addopen(&actions.a, 1, "/dev/null", O_WRONLY, 0);
						posix_spawn_file_actions_addopen(&actions.a, 2, "/dev/null", O_WRONLY, 0);

						if (posix_spawnp(&pid, cmd[0], &actions.a, nullptr, (char *const *)cmd, environ) == 0) {
							int status = 0;
							waitpid(pid, &status, 0);
						}
					}
					break;
				case KEY_ESC: case KEY_F10:
					g_far.SendDlgMessage(hDlg, DM_CLOSE, EXITED_DUE_ESCAPE, 0);
					break;
				case KEY_F6: case 'h': case 'H': iv->MirrorH(); break;
				case KEY_F7: case 'v': case 'V': iv->MirrorV(); break;
				case KEY_F5: case 'f': case 'F':
					iv->full_size = !iv->full_size;
					g_far.SendDlgMessage(hDlg, DM_CLOSE, EXITED_DUE_RESIZE, 0);
					break;
				case KEY_F9:
						WINPORT(DeleteConsoleImage)(NULL, WINPORT_IMAGE_ID);
						g_settings.ConfigurationDialog();
						iv->Reload();
					break;
				case KEY_F1:
					WINPORT(DeleteConsoleImage)(NULL, WINPORT_IMAGE_ID);
					g_far.ShowHelp(g_far.ModuleName, L"Contents", FHELP_USECONTENTS);
					iv->ForceShow();
					break;
			}
		}
		return TRUE;

		case DN_CLOSE:
			WINPORT(DeleteConsoleImage)(NULL, WINPORT_IMAGE_ID);
			break;
		case DN_DRAWDIALOGDONE:
		{
			ImageViewAtFull *iv = (ImageViewAtFull *)g_far.SendDlgMessage(hDlg, DM_GETDLGDATA, 0, 0);
			if (iv) iv->keybar.Draw(iv->keybar_rect.Left, iv->keybar_rect.Bottom);
		}
		break;
		case DN_ENTERIDLE:
		{

			// WezTerm erases the kitty protocol image if text (even spaces) is displayed over it.
			// As a result, when opening ImageViewer, the background erases the image.
			// DN_ENTERIDLE is the first event that ensures that the dialog has been fully rendered.
			// Calling ForceShow() at this point draws the image
			// over the now-definitely-drawn background, and it remains visible.
			//
			// See #3201 and #3209 for details.

			ImageViewAtFull *iv = (ImageViewAtFull *)g_far.SendDlgMessage(hDlg, DM_GETDLGDATA, 0, 0);
			if (iv && iv->_first_draw) {
				iv->_first_draw = false;
				iv->ForceShow();
			} else if (iv) {
				// Apply async full-resolution decode if one completed in background
				iv->ApplyPendingFullRes();
			}
		}
		break;

		case DN_RESIZECONSOLE:
			g_far.SendDlgMessage(hDlg, DM_CLOSE, EXITED_DUE_RESIZE, 0);
			break;

		case DN_DRAGGED:
			return FALSE;
	}

	return g_far.DefDlgProc(hDlg, Msg, Param1, Param2);
}

static EXITED_DUE ShowImageAtFullInternal(size_t initial_file, std::vector<std::pair<std::string, bool> > &all_files, std::unordered_set<std::string> *selection, bool silent_exit_on_error, size_t *final_file = nullptr, bool editable = true)
{
	ImageViewAtFull iv(initial_file, all_files);
	iv.may_edit = editable;
	const std::string panel_directory = selection ? GetPreviewPanelDirectory() : std::string();
	if (selection) {
		iv.may_select = true;
		PanelInfo pi{};
		g_far.Control(PANEL_ACTIVE, FCTL_GETPANELINFO, 0, (LONG_PTR)&pi);
		iv.may_operate = !pi.Plugin && pi.PanelType == PTYPE_FILEPANEL && (pi.Flags & PFLAGS_REALNAMES);
	}

	SMALL_RECT previous_screen{}, rc{};
	bool find_replacement = false;
	for (;;) {
		SMALL_RECT screen_rc;
		g_far.AdvControl(g_far.ModuleNumber, ACTL_GETFARRECT, &screen_rc, 0);
		if (screen_rc.Bottom - screen_rc.Top < 3 || screen_rc.Right <= screen_rc.Left) return EXITED_DUE_ERROR;
		iv.keybar_rect = screen_rc;
		iv.keybar_rect.Top = screen_rc.Bottom;
		iv.keybar.Init(screen_rc.Right - screen_rc.Left + 1, iv.may_operate, iv.may_edit);
		--screen_rc.Bottom;

		// Reuse the frame and decoded image after a modal operation on the same screen.
		iv.resume_view = iv.resume_view && screen_rc.Left == previous_screen.Left
			&& screen_rc.Top == previous_screen.Top && screen_rc.Right == previous_screen.Right
			&& screen_rc.Bottom == previous_screen.Bottom;
		previous_screen = screen_rc;
		if (!iv.resume_view) {
			rc = screen_rc;
			const bool compact = g_settings.CompactFrame() && !iv.full_size;
			const bool preloaded = (compact || find_replacement) && iv.Preload(find_replacement);
			if (find_replacement && !preloaded) {
				if (selection) *selection = iv.GetSelection();
				if (final_file) *final_file = iv.GetCurrentFileIndex();
				return EXITED_DUE_ESCAPE;
			}
			find_replacement = false;
			if (compact && preloaded) {
				rc = iv.GetPreferredRect(screen_rc);
			}
		}

		std::wstring hint;
		hint+= L' ';
		if (all_files.size() > 1) {
			hint+= g_settings.Msg(M_HINT_NAVIGATE);
			hint+= L" | ";
		}
		hint+= g_settings.Msg(M_HINT_PAN);
		hint+= L" | ";
		if (selection) {
			hint+= g_settings.Msg(M_HINT_SELECTION);
			hint+= L" | ";
		}
		hint+= g_settings.Msg(M_HINT_OTHER);
		hint+= L' ';

		FarDialogItem DlgItems[] = {
			{ DI_DOUBLEBOX, 0, 0, rc.Right - rc.Left, rc.Bottom - rc.Top, FALSE, {}, DIF_SHOWAMPERSAND, 0, L"???", 0 },
			{ DI_SINGLEBOX, 0, 0, rc.Right - rc.Left, rc.Bottom - rc.Top, FALSE, {}, DIF_HIDDEN | DIF_SHOWAMPERSAND, 0, L"???", 0 },
			{ DI_USERCONTROL, 1, 1, rc.Right - rc.Left - 1, rc.Bottom - rc.Top - 1, 0, {COL_DIALOGBOX}, 0, 0, L"", 0},
			{ DI_TEXT, 0, rc.Bottom - rc.Top, rc.Right - rc.Left, rc.Bottom - rc.Top, 0, {}, DIF_CENTERTEXT | DIF_SHOWAMPERSAND, 0, hint.c_str(), 0},
			{ DI_TEXT, 1, 0, 1, 0, 0, {}, DIF_SHOWAMPERSAND, 0, L"", 0},
			{ DI_TEXT, rc.Right - rc.Left - 1, 0, rc.Right - rc.Left - 1, 0, 0, {}, DIF_SHOWAMPERSAND, 0, L"", 0},
		};

		HANDLE saved_keybar = g_far.SaveScreen(iv.keybar_rect.Left, iv.keybar_rect.Top,
			iv.keybar_rect.Right, iv.keybar_rect.Bottom);
		HANDLE dlg = g_far.DialogInit(g_far.ModuleNumber, rc.Left, rc.Top, rc.Right, rc.Bottom,
							 L"ImageViewer", DlgItems, sizeof(DlgItems)/sizeof(DlgItems[0]),
							 0, FDLG_NODRAWSHADOW|FDLG_NODRAWPANEL, ImageDlgProc, (LONG_PTR)&iv);

		auto exit_code = EXITED_DUE_ERROR;
		if (dlg != INVALID_HANDLE_VALUE) {
			exit_code = (EXITED_DUE)g_far.DialogRun(dlg);
			g_far.DialogFree(dlg);
		}
		g_far.RestoreScreen(saved_keybar);
		iv.resume_view = false;

		if (exit_code == EXITED_DUE_OPERATION) {
			iv.resume_view = true;
			const auto selected = iv.GetSelection();
			for (auto &file : all_files) file.second = selected.count(file.first) != 0;
			if (iv.operation_key == KEY_F3 || iv.operation_key == KEY_F4) {
				const bool modified = OpenStandardViewer(iv.CurFile(), iv.operation_key == KEY_F4);
				if (selection && GetPreviewPanelDirectory() != panel_directory) {
					*selection = selected;
					return EXITED_DUE_ESCAPE;
				}
				if (modified) {
					iv.SetFiles(iv.GetCurrentFileIndex(), all_files);
					iv._is_configured = false;
					iv.resume_view = false;
				}
			} else {
				size_t current_file = iv.GetCurrentFileIndex();
				if (!RunPreviewFileOperation(iv.operation_key, all_files, current_file, selected, panel_directory)) {
					const wchar_t *items[] = {g_settings.Msg(M_TITLE),
						g_settings.Msg(M_OPERATION_UNAVAILABLE), g_settings.Msg(M_OK)};
					g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, items, ARRAYSIZE(items), 1);
				} else if (all_files.empty()) {
					if (selection) selection->clear();
					if (final_file) *final_file = 0;
					return EXITED_DUE_ESCAPE;
				} else if (!iv.HasFiles(current_file, all_files)) {
					find_replacement = iv.operation_key != KEY_SHIFTF6
						&& all_files[current_file].first != iv.CurFile();
					iv.SetFiles(current_file, all_files);
					iv._is_configured = false;
					iv.resume_view = false;
				}
			}
			continue;
		}

		if (exit_code != EXITED_DUE_RESIZE) {
			if (exit_code == EXITED_DUE_ENTER || exit_code == EXITED_DUE_ESCAPE) {
				if (selection) {
					*selection = iv.GetSelection();
				}
			}
			if (final_file) {
				*final_file = iv.GetCurrentFileIndex();
			}
			if (exit_code == EXITED_DUE_ERROR && !silent_exit_on_error) {
				std::wstring ws_cur_file = L"\"" + StrMB2Wide(iv.CurFile()) + L"\"";
				std::wstring werr_str = StrMB2Wide(iv.ErrorString());
				const wchar_t *MsgItems[] = {g_settings.Msg(M_TITLE),
					g_settings.Msg(M_FAILED_LOAD),
					ws_cur_file.c_str(),
					werr_str.c_str(),
					g_settings.Msg(M_OK)
				};
				g_far.Message(g_far.ModuleNumber, FMSG_WARNING, nullptr, MsgItems, ARRAYSIZE(MsgItems), 1);
			}
			return exit_code;
		}
	}
}

EXITED_DUE ShowImageAtFull(size_t initial_file, std::vector<std::pair<std::string, bool> > &all_files, std::unordered_set<std::string> &selection, bool silent_exit_on_error, size_t *final_file)
{
	return ShowImageAtFullInternal(initial_file, all_files, &selection, silent_exit_on_error, final_file);
}

EXITED_DUE ShowImageAtFull(const std::string &file, bool silent_exit_on_error, bool editable)
{
	std::vector<std::pair<std::string, bool> > all_files{{file, false}};
	return ShowImageAtFullInternal(0, all_files, nullptr, silent_exit_on_error, nullptr, editable);
}
