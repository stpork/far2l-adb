#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>
#include <memory>
#include <cstdio>
#include <unordered_set>
#include <thread>
#include <atomic>
#include <signal.h>
#include <dirent.h>
#include <utils.h>
#include <math.h>
#include <mutex>
#include "Image.h"
#include "decoder/ImageDecoder.h"

class ImageView
{
	const DecodeCancelFlag *_cancel{nullptr};

	std::string _render_file, _tmp_file, _file_size_str;
	std::vector<std::pair<std::string, bool> > _all_files;
	size_t _initial_file{}, _cur_file{};
	WinportGraphicsInfo _wgi{};

	std::string _err_str;

	Image _orig_image, _scaled_image, _base_image, _ready_image, _tmp_image;
	double _scaled_image_scale{0}, _scale{-1}, _scale_fit{-1}, _scale_min{0.1}, _scale_max{4};
	COORD _pos{}, _size{};
	int _prev_left{0}, _prev_top{0};
	int _dx{0}, _dy{0};
	signed char _rotate{0}, _rotated{0};  // 90-degree rotation steps
	// Transform state represented by the image currently held by the terminal.
	// Fast terminal transforms must be relative to this state, not absolute.
	signed char _sent_rotate{0};
	bool _sent_mirror_h{false}, _sent_mirror_v{false};
	double _fine_rotate{0};  // Fine rotation in degrees (-45..45)
	bool _mirror_h{false}, _mirrored_h{false};
	bool _mirror_v{false}, _mirrored_v{false};
	bool _force_send{false};
	bool _base_dirty{true};  // Need to rebuild _base_image
	bool _fine_dirty{false}; // Fine rotation changed, need full re-render
	enum ReadyMode { READY_ORIG, READY_SCALED, READY_TRANSFORMED };
	ReadyMode _ready_mode{READY_ORIG};
	bool _is_identity_scale{false};

	// Background prefetcher
	struct PrefetchedImage {
		std::string file;
		Image image;
		ImageDecodeInfo info;
		int max_pixel_size{0};
		bool valid{false};
	};
	std::mutex _prefetch_mtx;
	std::thread _prefetch_thread;
	DecodeCancelFlag _prefetch_cancel{false};
	PrefetchedImage _prefetch_next;
	PrefetchedImage _prefetch_prev;

	void StartPrefetch();
	void CancelPrefetch();

	// Efficient decoding: track decoded size and original dimensions
	int _decoded_max_size{0};      // What maxPixelSize was used for current _orig_image
	int _original_width{0};        // Original image width (before any scaling)
	int _original_height{0};       // Original image height (before any scaling)
	bool _has_full_resolution{false};  // Do we have full resolution decoded?
	double _decoded_scale{1.0};    // Current raster pixels per logical source pixel
	ImageDecodeInfo _decode_info;

	// Async full-resolution decode (avoids freezing UI when zooming to > 100%)
	Image _fullres_img;
	ImageDecodeInfo _fullres_info;
	std::string _fullres_file;
	double _fullres_target_scale{-1};
	std::thread _fullres_thread;
	DecodeCancelFlag _fullres_cancel{false};
	std::atomic<bool> _fullres_ready{false};
	std::atomic<bool> _fullres_done{false};

	bool IterateFile(bool forward);
	bool PrepareImage();
	bool ReadImage();
	bool ReadImageInternal(int maxPixelSize);  // Internal: decode at specific size
	void ApplyEXIFOrientation(int orientation);
	void RequestResolution(double target_scale, int max_pixel_size);
	void CancelAndJoinFullRes();                      // Cancel + join (blocks briefly)

	bool RefreshWGI();
	void SetupInitialScale(const int canvas_w, const int canvas_h);
	bool EnsureReadyAndScaled();
	uint16_t EnsureTransformed();

	bool SendWholeImage(const SMALL_RECT *area, const Image &img);
	bool SendWholeViewport(const SMALL_RECT *area, int src_left, int src_top, int viewport_w, int viewport_h);
	bool SendScrollAttachH(const SMALL_RECT *area, int src_left, int src_top, int viewport_w, int viewport_h, int delta);
	bool SendScrollAttachV(const SMALL_RECT *area, int src_left, int src_top, int viewport_w, int viewport_h, int delta);
	bool RenderImage();
	const Image& ReadyImage() const
	{
		if (_ready_mode == READY_ORIG) return _orig_image;
		if (_ready_mode == READY_SCALED) return _scaled_image;
		if (_fine_rotate == 0) return _base_image;
		return _ready_image;
	}
	void DenoteState(const char *stage = NULL);
	void JustReset(bool keep_rotmir = false);

protected:
	virtual void DenoteInfoAndPan(const std::string &info, const std::string &pan);
	bool CurFileSelected() const { return _all_files[_cur_file].second; }
	void Resume() { DenoteState(); }

public:
	ImageView(size_t initial_file, const std::vector<std::pair<std::string, bool> > &all_files);
	virtual ~ImageView();

	const std::string &ErrorString() const { return _err_str; }
	const std::string &CurFile() const { return _all_files[_cur_file].first; }
	size_t GetCurrentFileIndex() const { return _cur_file; }
	std::unordered_set<std::string> GetSelection() const;

	bool Setup(SMALL_RECT &rc, const DecodeCancelFlag *cancel = nullptr, bool keep_state = false, bool render = true);

	// Call from idle loop (e.g. DN_ENTERIDLE) to apply a completed async full-res decode.
	// Returns true if the image was upgraded and re-rendered.
	bool ApplyPendingFullRes();

	// Preload for a compact frame or to find a viewable replacement after deletion.
	bool Preload(bool skip_unviewable = false);
	bool Reload();
	void Pause();
	void SetFiles(size_t current_file, const std::vector<std::pair<std::string, bool>> &files);
	bool HasFiles(size_t current_file, const std::vector<std::pair<std::string, bool>> &files) const
	{
		return _cur_file == current_file && _all_files == files;
	}
#ifdef __APPLE__
	bool CopyToClipboard() const;
#endif

	// Get preferred dialog rectangle (for compact frame mode)
	SMALL_RECT GetPreferredRect(const SMALL_RECT &screen_rect) const;

	void Home();      // Go to first image
	void Last();      // Go to last image
	bool Iterate(bool forward);
	void Scale(int change);
	void CycleFitMode();           // Auto → Width → Height → Original → Auto
	void Rotate(int change);       // 90-degree rotation
	void RotateFine(int degrees);  // Fine rotation (arbitrary angle)
	void Shift(int horizontal, int vertical);
	COORD ShiftByPixels(COORD delta);
	void MirrorH();
	void MirrorV();
	void Reset(bool keep_rotmir);
	void ForceShow()
	{
		_force_send = true;
		RenderImage();
		DenoteState();
		StartPrefetch();
	};
	void Select();
	void Deselect();
	void ToggleSelection();
};
