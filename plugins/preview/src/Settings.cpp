#include "Common.h"
#include "Settings.h"
#include <KeyFileHelper.h>
#include <utils.h>
#include <wchar.h>

#define DEFAULT_IMAGE_MASKS "*.jpg *.jpeg *.png *.gif *.bmp *.tga *.psd *.hdr *.webp *.heic *.heif *.avif *.tiff *.tif *.mp4 *.mkv *.mov *.avi *.webm *.m4v *.flv *.wmv *.ts *.3gp"
#define INI_PATH "plugins/preview/config.ini"
#define INI_SETTINGS "Settings"
// Renamed from "DefaultScale" — old enum (EQUAL_SCREEN/LESSOREQUAL_SCREEN/EQUAL_IMAGE)
// can't be safely remapped numerically to the new one, so old key is ignored.
#define INI_FITMODE "FitMode"
#define INI_USEORIENTATION "UseOrientation"
#define INI_OPENBYENTER "OpenByEnter"
#define INI_OPENBYCPGDN "OpenByCtrlPgDn"
#define INI_OPENINQV "OpenInQV"
#define INI_OPENINFV "OpenInFV"
#define INI_AUTOFITONROTATE "AutoFitOnRotate"
#define INI_FASTTRANSFORMS "FastTransforms"
#define INI_COMPACTFRAME "CompactFrame"
#define INI_IMAGEMASKS "ImageMasks"
#define INI_ENABLED "Enabled"
#define INI_NATIVE_IMPL "NativeImplementation"

Settings g_settings;

Settings::Settings()
{
	_ini_path = InMyConfig(INI_PATH);
	_image_masks = DEFAULT_IMAGE_MASKS;  // Set default first

	KeyFileReadHelper kfh(_ini_path);
	const KeyFileValues *sv = kfh.GetSectionValues(INI_SETTINGS);
	if (sv) {
		_use_orientation = sv->GetInt(INI_USEORIENTATION, _use_orientation) != 0;
		_open_by_enter = sv->GetInt(INI_OPENBYENTER, _open_by_enter) != 0;
		_open_by_cpgdn = sv->GetInt(INI_OPENBYCPGDN, _open_by_cpgdn) != 0;
		_open_in_qv = sv->GetInt(INI_OPENINQV, _open_in_qv) != 0;
		_open_in_fv = sv->GetInt(INI_OPENINFV, _open_in_fv) != 0;
		_autofit_on_rotate = sv->GetInt(INI_AUTOFITONROTATE, _autofit_on_rotate) != 0;
		_fast_transforms = sv->GetInt(INI_FASTTRANSFORMS, _fast_transforms) != 0;
		_compact_frame = sv->GetInt(INI_COMPACTFRAME, _compact_frame) != 0;
		_enabled = sv->GetInt(INI_ENABLED, _enabled) != 0;
		_native_implementation = sv->GetInt(INI_NATIVE_IMPL, _native_implementation) != 0;

		std::string masks = sv->GetString(INI_IMAGEMASKS, "");
		if (!masks.empty()) {
			_image_masks = masks;
		}

		unsigned int fit_mode = sv->GetUInt(INI_FITMODE, (unsigned int)_default_scale.load());
		if (fit_mode < (unsigned int)INVALID_SCALE_EDGE_VALUE) {
			_default_scale = (DefaultScale)fit_mode;
		}
	}
}

void Settings::SetDefaultScale(DefaultScale default_scale)
{
	_default_scale = default_scale;
	_generation.fetch_add(1, std::memory_order_release);
	KeyFileHelper kfh(_ini_path);
	kfh.SetUInt(INI_SETTINGS, INI_FITMODE, (unsigned int)_default_scale);
}

const wchar_t *Settings::Msg(int msgId)
{
	const wchar_t *msg = (g_far.GetMsg) ? g_far.GetMsg(g_far.ModuleNumber, msgId) : nullptr;
	if (msg && *msg) {
		return msg;
	}
	static const wchar_t *default_msgs[] = {
		L"Preview",                          // M_TITLE
		L"&OK",                              // M_OK
		L"&Cancel",                          // M_CANCEL
		L"PgUp/PgDn",                        // M_HINT_NAVIGATE
		L"+/-/arrows",                       // M_HINT_PAN
		L"Ins/Space/BS",                     // M_HINT_SELECTION
		L"Enter/Esc",                        // M_HINT_OTHER
		L"&Enable plugin",                   // M_TEXT_ENABLEPLUGIN
		L"Apply EXIF &orientation",          // M_TEXT_USEORIENTATION
		L"&Open with Enter",                 // M_TEXT_OPENBYENTER
		L"Open with &Ctrl+PgDn",             // M_TEXT_OPENBYCTRLPGDN
		L"Show in &QuickView",               // M_TEXT_OPENINQVIEW
		L"Override built-in &F3 viewer",     // M_TEXT_OPENINFVIEW
		L"&Auto-fit after rotate",           // M_TEXT_AUTOFITONROTATE
		L"&Fast transforms",                 // M_TEXT_FASTTRANSFORMS
		L"Compact &frame",                   // M_TEXT_COMPACTFRAME
		L"Use OS image &codec",              // M_TEXT_IMPLEMENTATION
		L"Image &masks",                     // M_TEXT_IMAGEMASKS
		L"Default fit mode",                 // M_FIT_MODE_GROUP
		L"&Auto",                            // M_FIT_AUTO
		L"&Width",                           // M_FIT_WIDTH
		L"&Height",                          // M_FIT_HEIGHT
		L"&Original (100%)",                 // M_FIT_ORIGINAL
		L"Failed to load image:",            // M_FAILED_LOAD
		L"Rendering...",                     // M_STAGE_RENDERING
		L"Unsupported format",               // M_ERR_UNSUPPORTED
		L"Decode failed",                    // M_ERR_DECODE
		L"Terminal lacks graphics support",  // M_ERR_NO_GFX
		L"Cannot query terminal caps",       // M_ERR_CONSOLE_CAPS
		L"Bad cell size",                    // M_ERR_BAD_CELL
		L"Cancelled",                        // M_ERR_CANCELLED
		L"Display failed",                   // M_ERR_TERM_SEND
		L"Invalid file",                     // M_ERR_BAD_FILE
		L"Bad screen layout",                // M_ERR_BAD_GRID
		L"Failed to copy image",             // M_FAILED_COPY
		L"Help",                             // M_KEY_HELP
		L"Rename",                           // M_KEY_RENAME
		L"View",                             // M_KEY_VIEW
		L"Edit",                             // M_KEY_EDIT
		L"FullScr",                          // M_KEY_FULLSCREEN
		L"Flip ↔",                           // M_KEY_FLIP_H
		L"Flip ↕",                           // M_KEY_FLIP_V
		L"Delete",                           // M_KEY_DELETE
		L"Setup",                            // M_KEY_SETUP
		L"Quit",                             // M_KEY_QUIT
		L"This operation requires the original local file panel.", // M_OPERATION_UNAVAILABLE
		L"File operation failed:",           // M_FILE_ACTION_FAILED
		L"New filename in the current directory:", // M_RENAME_PROMPT
		L"Enter a filename without a directory path.", // M_INVALID_FILENAME
		L"Cannot move the file to Trash. The file has not been permanently deleted.", // M_TRASH_UNAVAILABLE
		L"Move these files to Trash?",       // M_CONFIRM_TRASH
		L"Permanently delete these files?",   // M_CONFIRM_DELETE
		L"Move to Trash",                    // M_MOVE_TO_TRASH
		L"Delete permanently",               // M_DELETE_PERMANENTLY
		L"Preview deletes regular files and symbolic links only.", // M_FILES_ONLY
		L"Delete this read-only file?",      // M_CONFIRM_READONLY
	};
	if (msgId >= 0 && msgId < (int)(sizeof(default_msgs)/sizeof(default_msgs[0]))) {
		return default_msgs[msgId];
	}
	return L"";
}

enum DialogItems {
	DI_CFG_DOUBLEBOX = 0,
	DI_CFG_ENABLEPLUGIN,
	DI_CFG_USEORIENTATION,
	DI_CFG_OPENBYENTER,
	DI_CFG_OPENBYCTRLPGDN,
	DI_CFG_OPENINQVIEW,
	DI_CFG_OPENINFVIEW,
	DI_CFG_AUTOFITONROTATE,
	DI_CFG_FASTTRANSFORMS,
	DI_CFG_COMPACTFRAME,
	DI_CFG_IMPLEMENTATION,
	DI_CFG_FITMODE_LABEL,
	DI_CFG_FITMODE_AUTO,
	DI_CFG_FITMODE_WIDTH,
	DI_CFG_FITMODE_HEIGHT,
	DI_CFG_FITMODE_ORIGINAL,
	DI_CFG_SEPARATOR,
	DI_CFG_IMAGEMASKS_LABEL,
	DI_CFG_IMAGEMASKS_EDIT,
	DI_CFG_OK,
	DI_CFG_CANCEL,
	DI_CFG_COUNT
};

void Settings::ConfigurationDialog()
{
	const int w = 45, h = 22;

	struct FarDialogItem fdi[DI_CFG_COUNT] = {
	{DI_DOUBLEBOX, 3, 1, w - 4, h - 2, 0, {}, 0, 0, Msg(M_TITLE), 0},
	{DI_CHECKBOX, 5, 2, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_ENABLEPLUGIN), 0},
	{DI_CHECKBOX, 5, 3, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_USEORIENTATION), 0},
	{DI_CHECKBOX, 5, 4, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_OPENBYENTER), 0},
	{DI_CHECKBOX, 5, 5, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_OPENBYCTRLPGDN), 0},
	{DI_CHECKBOX, 5, 6, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_OPENINQVIEW), 0},
	{DI_CHECKBOX, 5, 7, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_OPENINFVIEW), 0},
	{DI_CHECKBOX, 5, 8, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_AUTOFITONROTATE), 0},
	{DI_CHECKBOX, 5, 9, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_FASTTRANSFORMS), 0},
	{DI_CHECKBOX, 5, 10, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_COMPACTFRAME), 0},
	{DI_CHECKBOX, 5, 11, 0, 0, TRUE, {}, 0, 0, Msg(M_TEXT_IMPLEMENTATION), 0},
	{DI_TEXT, 5, 12, w - 6, 0, FALSE, {}, 0, 0, Msg(M_FIT_MODE_GROUP), 0},
	{DI_RADIOBUTTON, 5, 13, 0, 0, FALSE, {}, DIF_GROUP, 0, Msg(M_FIT_AUTO), 0},
	{DI_RADIOBUTTON, 20, 13, 0, 0, FALSE, {}, 0, 0, Msg(M_FIT_WIDTH), 0},
	{DI_RADIOBUTTON, 5, 14, 0, 0, FALSE, {}, 0, 0, Msg(M_FIT_HEIGHT), 0},
	{DI_RADIOBUTTON, 20, 14, 0, 0, FALSE, {}, 0, 0, Msg(M_FIT_ORIGINAL), 0},
	{DI_SINGLEBOX, 4, 15, w - 5, 0, 0, {}, DIF_BOXCOLOR|DIF_SEPARATOR, 0, nullptr, 0},
	{DI_TEXT, 5, 16, w - 11, 0, FALSE, {}, 0, 0, Msg(M_TEXT_IMAGEMASKS), 0},
	{DI_EDIT, 5, 17, w - 6, 0, 0, {}, 0, 0, nullptr, 0},
	{DI_BUTTON, 0, 19, 0, 0, FALSE, {}, DIF_CENTERGROUP, TRUE, Msg(M_OK), 0},
	{DI_BUTTON, 0, 19, 0, 0, FALSE, {}, DIF_CENTERGROUP, 0, Msg(M_CANCEL), 0}
	};

	fdi[DI_CFG_ENABLEPLUGIN].Param.Selected = _enabled;
	fdi[DI_CFG_USEORIENTATION].Param.Selected = _use_orientation;
	fdi[DI_CFG_OPENBYENTER].Param.Selected = _open_by_enter;
	fdi[DI_CFG_OPENBYCTRLPGDN].Param.Selected = _open_by_cpgdn;
	fdi[DI_CFG_OPENINQVIEW].Param.Selected = _open_in_qv;
	fdi[DI_CFG_OPENINFVIEW].Param.Selected = _open_in_fv;
	fdi[DI_CFG_AUTOFITONROTATE].Param.Selected = _autofit_on_rotate;
	fdi[DI_CFG_FASTTRANSFORMS].Param.Selected = _fast_transforms;
	fdi[DI_CFG_COMPACTFRAME].Param.Selected = _compact_frame;
	fdi[DI_CFG_IMPLEMENTATION].Param.Selected = _native_implementation;
	fdi[DI_CFG_FITMODE_AUTO + (int)_default_scale.load()].Param.Selected = TRUE;
#if !PREVIEW_HAS_NATIVE
	fdi[DI_CFG_IMPLEMENTATION].Flags |= DIF_DISABLE;
	fdi[DI_CFG_IMPLEMENTATION].Param.Selected = FALSE;
#endif

	std::wstring image_masks;
	StrMB2Wide(_image_masks, image_masks);
	fdi[DI_CFG_IMAGEMASKS_EDIT].PtrData = image_masks.c_str();

	auto dlg = g_far.DialogInit(g_far.ModuleNumber, -1, -1, w, h, L"Preview", fdi, DI_CFG_COUNT, 0, 0, nullptr, 0);
	int r = g_far.DialogRun(dlg);

	if (r == DI_CFG_OK) {

		_enabled = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_ENABLEPLUGIN, 0) == BSTATE_CHECKED);
		_use_orientation = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_USEORIENTATION, 0) == BSTATE_CHECKED);
		_open_by_enter = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_OPENBYENTER, 0) == BSTATE_CHECKED);
		_open_by_cpgdn = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_OPENBYCTRLPGDN, 0) == BSTATE_CHECKED);
		_open_in_qv = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_OPENINQVIEW, 0) == BSTATE_CHECKED);
		_open_in_fv = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_OPENINFVIEW, 0) == BSTATE_CHECKED);
		_autofit_on_rotate = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_AUTOFITONROTATE, 0) == BSTATE_CHECKED);
		_fast_transforms = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_FASTTRANSFORMS, 0) == BSTATE_CHECKED);
		_compact_frame = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_COMPACTFRAME, 0) == BSTATE_CHECKED);
#if PREVIEW_HAS_NATIVE
		_native_implementation = (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_IMPLEMENTATION, 0) == BSTATE_CHECKED);
#else
		_native_implementation = false;
#endif

		for (int i = 0; i < 4; ++i) {
			if (g_far.SendDlgMessage(dlg, DM_GETCHECK, DI_CFG_FITMODE_AUTO + i, 0) == BSTATE_CHECKED) {
				_default_scale = (DefaultScale)i;
				break;
			}
		}

		image_masks = (const wchar_t *)g_far.SendDlgMessage(dlg, DM_GETCONSTTEXTPTR, DI_CFG_IMAGEMASKS_EDIT, 0);
		StrWide2MB(image_masks, _image_masks);

		KeyFileHelper kfh(_ini_path);
		kfh.SetInt(INI_SETTINGS, INI_ENABLED, _enabled);
		kfh.SetInt(INI_SETTINGS, INI_USEORIENTATION, _use_orientation);
		kfh.SetInt(INI_SETTINGS, INI_OPENBYENTER, _open_by_enter);
		kfh.SetInt(INI_SETTINGS, INI_OPENBYCPGDN, _open_by_cpgdn);
		kfh.SetInt(INI_SETTINGS, INI_OPENINQV, _open_in_qv);
		kfh.SetInt(INI_SETTINGS, INI_OPENINFV, _open_in_fv);
		kfh.SetInt(INI_SETTINGS, INI_AUTOFITONROTATE, _autofit_on_rotate);
		kfh.SetInt(INI_SETTINGS, INI_FASTTRANSFORMS, _fast_transforms);
		kfh.SetInt(INI_SETTINGS, INI_COMPACTFRAME, _compact_frame);
		kfh.SetInt(INI_SETTINGS, INI_NATIVE_IMPL, _native_implementation);
		kfh.SetUInt(INI_SETTINGS, INI_FITMODE, (unsigned int)_default_scale.load());

		if (_image_masks != DEFAULT_IMAGE_MASKS) {
			kfh.SetString(INI_SETTINGS, INI_IMAGEMASKS, _image_masks);
		} else {
			kfh.RemoveKey(INI_SETTINGS, INI_IMAGEMASKS);
		}
	}

	if (r == DI_CFG_OK) {
		_generation.fetch_add(1, std::memory_order_release);
	}
	g_far.DialogFree(dlg);
}

static bool MatchAnyOfWildcardsICE(const char *name, const std::string &masks)
{
	const char *last_slash = strrchr(name, '/');
	if (last_slash && last_slash[1]) {
		name = last_slash + 1;
	}
	for (size_t i = 0, j = 0; i <= masks.size(); ++i) {
		if (i == masks.size() || masks[i] == ';' || masks[i] == ',' || masks[i] == ' ') {
			auto mask = masks.substr(j, i - j);
			StrTrim(mask);
			if (!mask.empty() && MatchWildcardICE(name, mask.c_str())) {
				return true;
			}
			j = i + 1;
		}
	}
	return false;
}

bool Settings::MatchFile(const char *name) const
{
	return MatchAnyOfWildcardsICE(name, _image_masks);
}
