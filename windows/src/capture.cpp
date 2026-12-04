#include "capture.h"

#include <dxgi1_5.h>

#include <algorithm>

namespace Normii {

namespace {
constexpr uint32_t black = 0xFF000000;
constexpr ULONGLONG retry_ms = 500;
} // namespace

void DesktopCapture::reset() {
  _duplication.Reset();
  _frame.Reset();
  _staging.Reset();
  _staging_width = _staging_height = 0;
  _context.Reset();
  _device.Reset();
  _monitor = nullptr;
  _have_frame = false;
}

bool DesktopCapture::open(HMONITOR monitor) {
  reset();
  Com<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
    return false;
  Com<IDXGIAdapter1> adapter;
  for (UINT a = 0; factory->EnumAdapters1(a, &adapter) == S_OK; ++a) {
    Com<IDXGIOutput> output;
    for (UINT o = 0; adapter->EnumOutputs(o, &output) == S_OK; ++o) {
      DXGI_OUTPUT_DESC desc{};
      if (FAILED(output->GetDesc(&desc)) || desc.Monitor != monitor)
        continue;
      if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN,
                                   nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   nullptr, 0, D3D11_SDK_VERSION, &_device,
                                   nullptr, &_context)))
        return false;
      // DuplicateOutput1 is the variant allowed for per-monitor-aware apps.
      HRESULT hr = E_FAIL;
      Com<IDXGIOutput5> output5;
      if (SUCCEEDED(output.As(&output5))) {
        DXGI_FORMAT formats[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
        hr = output5->DuplicateOutput1(_device.Get(), 0, 1, formats,
                                       &_duplication);
      }
      if (FAILED(hr)) {
        Com<IDXGIOutput1> output1;
        if (SUCCEEDED(output.As(&output1)))
          hr = output1->DuplicateOutput(_device.Get(), &_duplication);
      }
      if (FAILED(hr)) {
        reset();
        return false;
      }
      _monitor = monitor;
      _output = desc.DesktopCoordinates;
      return true;
    }
  }
  return false;
}

/// Takes the newest desktop image, if there is one, into `_frame`.
bool DesktopCapture::update_frame() {
  DXGI_OUTDUPL_FRAME_INFO info{};
  Com<IDXGIResource> resource;
  // Wait a little for the very first image; afterwards never block.
  HRESULT hr = _duplication->AcquireNextFrame(_have_frame ? 0 : 100, &info,
                                              &resource);
  if (hr == DXGI_ERROR_WAIT_TIMEOUT)
    return _have_frame;
  if (FAILED(hr)) { // DXGI_ERROR_ACCESS_LOST: mode change, secure desktop…
    reset();
    return false;
  }
  Com<ID3D11Texture2D> texture;
  // LastPresentTime 0: only the mouse moved, the image is not updated.
  if (info.LastPresentTime.QuadPart != 0 && SUCCEEDED(resource.As(&texture))) {
    if (!_frame) {
      D3D11_TEXTURE2D_DESC desc{};
      texture->GetDesc(&desc);
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = 0;
      desc.CPUAccessFlags = 0;
      desc.MiscFlags = 0;
      _device->CreateTexture2D(&desc, nullptr, &_frame);
    }
    if (_frame) {
      _context->CopyResource(_frame.Get(), texture.Get());
      _have_frame = true;
    }
  }
  _duplication->ReleaseFrame();
  return _have_frame;
}

bool DesktopCapture::grab(const RECT &area, std::vector<uint32_t> &pixels) {
  const LONG width = area.right - area.left, height = area.bottom - area.top;
  pixels.assign(static_cast<size_t>(std::max(0L, width)) *
                    static_cast<size_t>(std::max(0L, height)),
                black);
  if (width <= 0 || height <= 0)
    return false;

  POINT centre{(area.left + area.right) / 2, (area.top + area.bottom) / 2};
  HMONITOR monitor = MonitorFromPoint(centre, MONITOR_DEFAULTTONEAREST);
  if (monitor != _monitor || !_duplication) {
    ULONGLONG now = GetTickCount64();
    if (now < _retry_at)
      return false;
    if (!open(monitor)) {
      _retry_at = now + retry_ms;
      return false;
    }
  }
  if (!update_frame())
    return false;

  RECT part{};
  if (!IntersectRect(&part, &area, &_output))
    return true; // entirely off the monitor: black
  const UINT part_w = UINT(part.right - part.left);
  const UINT part_h = UINT(part.bottom - part.top);

  if (!_staging || _staging_width < part_w || _staging_height < part_h) {
    D3D11_TEXTURE2D_DESC desc{};
    _frame->GetDesc(&desc);
    desc.Width = std::max(part_w, _staging_width);
    desc.Height = std::max(part_h, _staging_height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.SampleDesc = {1, 0};
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    _staging.Reset();
    if (FAILED(_device->CreateTexture2D(&desc, nullptr, &_staging)))
      return false;
    _staging_width = desc.Width;
    _staging_height = desc.Height;
  }

  D3D11_BOX box{UINT(part.left - _output.left), UINT(part.top - _output.top),
                0, UINT(part.right - _output.left),
                UINT(part.bottom - _output.top), 1};
  _context->CopySubresourceRegion(_staging.Get(), 0, 0, 0, 0, _frame.Get(), 0,
                                  &box);
  D3D11_MAPPED_SUBRESOURCE mapped{};
  if (FAILED(_context->Map(_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
    return false;
  const auto *source = static_cast<const uint8_t *>(mapped.pData);
  const size_t dx = size_t(part.left - area.left);
  const size_t dy = size_t(part.top - area.top);
  for (UINT y = 0; y < part_h; ++y) {
    const auto *row =
        reinterpret_cast<const uint32_t *>(source + size_t(y) * mapped.RowPitch);
    uint32_t *out = pixels.data() + (dy + y) * size_t(width) + dx;
    for (UINT x = 0; x < part_w; ++x)
      out[x] = row[x] | black; // the desktop is opaque
  }
  _context->Unmap(_staging.Get(), 0);
  return true;
}

} // namespace Normii
