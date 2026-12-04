// Reads screen pixels with DXGI Desktop Duplication, for the lens.
#pragma once

#include <windows.h>

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <vector>

namespace Normii {

class DesktopCapture {
public:
  DesktopCapture() = default;
  DesktopCapture(const DesktopCapture &) = delete;
  DesktopCapture &operator=(const DesktopCapture &) = delete;

  /// Copies `area` (desktop coordinates, physical pixels) as BGRA into
  /// `pixels` (row-major, area width × height). The area is read from the
  /// monitor holding its centre; pixels off that monitor are opaque black.
  /// False when nothing could be captured (then `pixels` is all black).
  bool grab(const RECT &area, std::vector<uint32_t> &pixels);
  /// Releases the duplication (while the lens is hidden).
  void reset();

private:
  bool open(HMONITOR monitor);
  bool update_frame();

  template <class T> using Com = Microsoft::WRL::ComPtr<T>;
  Com<ID3D11Device> _device;
  Com<ID3D11DeviceContext> _context;
  Com<IDXGIOutputDuplication> _duplication;
  Com<ID3D11Texture2D> _frame;   // last desktop image, on the GPU
  Com<ID3D11Texture2D> _staging; // CPU-readable, at least the grab size
  UINT _staging_width = 0, _staging_height = 0;
  HMONITOR _monitor = nullptr;
  RECT _output{};      // the monitor in desktop coordinates
  bool _have_frame = false;
  ULONGLONG _retry_at = 0; // after a failed open, wait before trying again
};

} // namespace Normii
