#pragma once
#include "PreviewKeys.h"
#include <array>
#include <algorithm>

// Follow Far's keybar.cpp layout using the public Text API and its color indices.
// No core classes, private symbols or extensions to the plugin SDK are required.
class PreviewKeyBar
{
	KeyBarTitles _titles{};
	std::array<int, 12> _starts{}, _ends{};
	int _width{0}, _modifiers{-1};
	bool _file_operations{false}, _editable{true};

	const wchar_t *Label(int index) const
	{
		if (_modifiers == 0) return _titles.Titles[index];
		if (_modifiers == KEY_SHIFT) return _titles.ShiftTitles[index];
		return nullptr;
	}

public:
	void Init(int width, bool file_operations, bool editable)
	{
		_width = std::max(width, 0);
		_file_operations = file_operations;
		_editable = editable;
		_modifiers = -1;
		Update(0);
	}

	bool Update(int modifiers)
	{
		modifiers&= KEY_CTRLMASK;
		if (_modifiers == modifiers) return false;
		_modifiers = modifiers;
		_titles = PreviewKeyBarTitles(_file_operations, _editable);
		_starts.fill(-1);
		_ends.fill(-1);
		const int key_width = std::max(8, (_width - 2) / 12);
		const int label_width = key_width - 2;
		int x = 0;
		for (int i = 0; i < 12; ++i) {
			if (x + label_width >= _width - 1) break;
			_starts[i] = x;
			x+= (i < 9 ? 1 : 2) + label_width;
			_ends[i] = x;
			if (i < 11) ++x;
		}
		return true;
	}

	int KeyAt(int x) const
	{
		for (int i = 0; i < 12; ++i) {
			if (_starts[i] >= 0 && x >= _starts[i] && x < _ends[i] && Label(i)) {
				return (KEY_F1 + i) | _modifiers;
			}
		}
		return 0;
	}

	void Draw(int left, int y) const
	{
		const int label_width = std::max(8, (_width - 2) / 12) - 2;
		g_far.Text(left, y, COL_KEYBARTEXT, std::wstring(_width, L' ').c_str());
		for (int i = 0; i < 12 && _starts[i] >= 0; ++i) {
			const std::wstring number = std::to_wstring(i + 1);
			g_far.Text(left + _starts[i], y, COL_KEYBARNUM, number.c_str());
			std::wstring label = Label(i) ? Label(i) : L"";
			label.resize(label_width, L' ');
			g_far.Text(left + _starts[i] + number.size(), y, COL_KEYBARTEXT, label.c_str());
			if (i < 11 && _ends[i] < _width) {
				g_far.Text(left + _ends[i], y, COL_KEYBARBACKGROUND, L" ");
			}
		}
		g_far.Text(0, 0, 0, nullptr);
	}
};
