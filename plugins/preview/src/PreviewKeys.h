#pragma once
#include "Common.h"
#include "Settings.h"

inline KeyBarTitles PreviewKeyBarTitles(bool file_operations, bool editable)
{
	KeyBarTitles titles{};
	for (int i = 0; i < 10; ++i) {
		if (!file_operations && (i == 1 || i == 7)) continue;
		if (!editable && i == 3) continue;
		titles.Titles[i] = const_cast<wchar_t *>(g_settings.Msg(M_KEY_HELP + i));
	}
	if (file_operations) {
		titles.ShiftTitles[5] = const_cast<wchar_t *>(g_settings.Msg(M_KEY_RENAME));
		titles.ShiftTitles[7] = const_cast<wchar_t *>(g_settings.Msg(M_KEY_DELETE));
	}
	return titles;
}

inline int PreviewFileOperationKey(int key)
{
	switch (key) {
		case KEY_F2: case KEY_SHIFTF6: return KEY_SHIFTF6;
		case KEY_F8: case KEY_DEL: case KEY_NUMDEL: return KEY_F8;
		case KEY_SHIFTF8: return KEY_SHIFTF8;
		case KEY_SHIFTDEL: case KEY_SHIFTNUMDEL: case KEY_SHIFTDECIMAL: return KEY_SHIFTDEL;
	}
	return 0;
}
