// okay-winrun test program (tools/okayms/tests/test_winrun_gui.cpp): the desktop around a window and the services okay-winrun
// reports as not available, on an X display (Xvfb, 1280x800). Wine is not a fair comparison here (its own monitors,
// clipboard and Direct3D), so the program checks what Microsoft documents and okay-winrun promises, prints one line per
// failed check, and exits with the number of failures.
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <imm.h>
#include <d3d11.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <winhttp.h>
#include <hidsdi.h>
#include <hidpi.h>

static int checks = 0, failures = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static int monitors = 0;
static BOOL CALLBACK CountMonitor(HMONITOR m, HDC dc, LPRECT r, LPARAM data) {
  (void)m; (void)dc; (void)r; (void)data;
  ++monitors;
  return TRUE;
}
static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) { return DefWindowProcW(h, msg, wp, lp); }

int main(void) {
  // monitors and display modes: Xvfb's one 1280x800 screen
  CHECK(EnumDisplayMonitors(NULL, NULL, CountMonitor, 0));
  CHECK(monitors == GetSystemMetrics(SM_CMONITORS) && monitors >= 1);
  POINT origin = {0, 0};
  HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTONULL);
  CHECK(mon != NULL);
  POINT away = {100000, 100000};
  CHECK(MonitorFromPoint(away, MONITOR_DEFAULTTONULL) == NULL);
  CHECK(MonitorFromPoint(away, MONITOR_DEFAULTTONEAREST) == mon);
  MONITORINFOEXW mi; mi.cbSize = sizeof mi;
  CHECK(GetMonitorInfoW(mon, (MONITORINFO*)&mi));
  CHECK(mi.rcMonitor.right - mi.rcMonitor.left == 1280 && mi.rcMonitor.bottom - mi.rcMonitor.top == 800);
  CHECK((mi.dwFlags & MONITORINFOF_PRIMARY) != 0);
  CHECK(wcscmp(mi.szDevice, L"\\\\.\\DISPLAY1") == 0);
  MONITORINFOEXA ma; ma.cbSize = sizeof ma;
  CHECK(GetMonitorInfoA(mon, (MONITORINFO*)&ma) && strcmp(ma.szDevice, "\\\\.\\DISPLAY1") == 0);
  mi.cbSize = 12;
  CHECK(!GetMonitorInfoW(mon, (MONITORINFO*)&mi));
  DEVMODEW dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
  CHECK(EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm));
  CHECK(dm.dmPelsWidth == 1280 && dm.dmPelsHeight == 800 && dm.dmBitsPerPel == 32);
  memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
  CHECK(EnumDisplaySettingsW(L"\\\\.\\DISPLAY1", 0, &dm) && dm.dmPelsWidth > 0);
  CHECK(!EnumDisplaySettingsW(L"\\\\.\\DISPLAY1", 100000, &dm));

  // the clipboard: text in, the same text out
  CHECK(!CloseClipboard() && GetLastError() == ERROR_CLIPBOARD_NOT_OPEN);
  CHECK(OpenClipboard(NULL));
  CHECK(EmptyClipboard());
  const wchar_t text[] = L"okay-winrun clipboard \x00e9";
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof text);
  memcpy(GlobalLock(g), text, sizeof text);
  GlobalUnlock(g);
  CHECK(SetClipboardData(CF_UNICODETEXT, g) != NULL);
  CHECK(CloseClipboard());
  CHECK(OpenClipboard(NULL));
  HANDLE back = GetClipboardData(CF_UNICODETEXT);
  CHECK(back != NULL && wcscmp((const wchar_t*)GlobalLock(back), text) == 0);
  CHECK(CloseClipboard());

  // a window: the point at its centre finds it; it is its own root; flashing; an icon; WM_DROPFILES acceptance
  WNDCLASSEXW wc; memset(&wc, 0, sizeof wc); wc.cbSize = sizeof wc; wc.lpfnWndProc = Proc; wc.lpszClassName = L"desktop";
  CHECK(RegisterClassExW(&wc) != 0);
  HWND h = CreateWindowExW(0, L"desktop", L"desktop", WS_POPUP | WS_VISIBLE, 100, 100, 200, 150, NULL, NULL, NULL, NULL);
  CHECK(h != NULL);
  MSG m; for (int i = 0; i < 20; ++i) { while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(10); }
  RECT cr; GetClientRect(h, &cr);
  POINT mid = {cr.right / 2, cr.bottom / 2}; ClientToScreen(h, &mid);
  CHECK(WindowFromPoint(mid) == h);
  CHECK(GetAncestor(h, GA_ROOT) == h && GetAncestor(h, GA_PARENT) == NULL);
  CHECK(MonitorFromWindow(h, MONITOR_DEFAULTTONULL) == mon);
  FLASHWINFO fi; memset(&fi, 0, sizeof fi); fi.cbSize = sizeof fi; fi.hwnd = h; fi.dwFlags = FLASHW_ALL; fi.uCount = 1;
  CHECK(FlashWindowEx(&fi) == FALSE);
  fi.dwFlags = FLASHW_STOP;
  CHECK(FlashWindowEx(&fi) == TRUE);
  BITMAPV5HEADER bi; memset(&bi, 0, sizeof bi);
  bi.bV5Size = sizeof bi; bi.bV5Width = 16; bi.bV5Height = -16; bi.bV5Planes = 1; bi.bV5BitCount = 32; bi.bV5Compression = BI_BITFIELDS;
  bi.bV5RedMask = 0xFF0000; bi.bV5GreenMask = 0xFF00; bi.bV5BlueMask = 0xFF; bi.bV5AlphaMask = 0xFF000000;
  void* bits = NULL;
  HBITMAP color = CreateDIBSection(NULL, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
  CHECK(color != NULL && bits != NULL);
  if (bits) for (int i = 0; i < 16 * 16; ++i) ((DWORD*)bits)[i] = 0xFF3366CC;
  BYTE maskBits[32] = {0};
  HBITMAP mask = CreateBitmap(16, 16, 1, 1, maskBits);
  CHECK(mask != NULL);
  ICONINFO ii; memset(&ii, 0, sizeof ii); ii.fIcon = TRUE; ii.hbmColor = color; ii.hbmMask = mask;
  HICON icon = CreateIconIndirect(&ii);
  CHECK(icon != NULL);
  CHECK(SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)icon) == 0);
  CHECK((HICON)SendMessageW(h, WM_GETICON, ICON_BIG, 0) == icon);
  CHECK(DeleteObject(color) && DeleteObject(mask) && !DeleteObject(mask));
  // StretchDIBits: a 2x2 picture stretched over the client area
  DWORD px[4] = {0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF};
  BITMAPINFO bmi; memset(&bmi, 0, sizeof bmi);
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bmi.bmiHeader.biWidth = 2; bmi.bmiHeader.biHeight = -2;
  bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
  HDC dc = GetDC(h);
  CHECK(StretchDIBits(dc, 0, 0, cr.right, cr.bottom, 0, 0, 2, 2, px, &bmi, DIB_RGB_COLORS, SRCCOPY) == 2);
  ReleaseDC(h, dc);
  SendMessageW(h, WM_SETICON, ICON_BIG, 0);
  CHECK(DestroyIcon(icon) && !DestroyIcon(icon));
  DragAcceptFiles(h, TRUE);
  // An HDROP as Microsoft documents DROPFILES, read back with DragQueryFileW
  const wchar_t names[] = L"C:\\a.txt\0C:\\bb\\c.okayscene\0";
  HGLOBAL drop = GlobalAlloc(GMEM_ZEROINIT, sizeof(DROPFILES) + sizeof names);
  DROPFILES* df = (DROPFILES*)GlobalLock(drop);
  df->pFiles = sizeof(DROPFILES); df->pt.x = 3; df->pt.y = 4; df->fWide = TRUE;
  memcpy((BYTE*)df + sizeof(DROPFILES), names, sizeof names);
  GlobalUnlock(drop);
  wchar_t name[64];
  CHECK(DragQueryFileW((HDROP)drop, 0xFFFFFFFF, NULL, 0) == 2);
  CHECK(DragQueryFileW((HDROP)drop, 1, NULL, 0) == 17);
  CHECK(DragQueryFileW((HDROP)drop, 1, name, 64) == 17 && wcscmp(name, L"C:\\bb\\c.okayscene") == 0);
  CHECK(DragQueryFileW((HDROP)drop, 0, name, 4) == 3 && wcscmp(name, L"C:\\") == 0);
  POINT dp; CHECK(DragQueryPoint((HDROP)drop, &dp) && dp.x == 3 && dp.y == 4);
  DragFinish((HDROP)drop);

  // not available: raw input, HID, the input method, Direct3D, the network
  UINT count = 5;
  CHECK(GetRawInputDeviceList(NULL, &count, sizeof(RAWINPUTDEVICELIST)) == 0 && count == 0);
  CHECK(ImmGetContext(h) == NULL);
  HIDP_CAPS caps;
  CHECK(HidP_GetCaps(NULL, &caps) == HIDP_STATUS_INVALID_PREPARSED_DATA);
  ID3D11Device* dev = (ID3D11Device*)1; ID3D11DeviceContext* ctx = (ID3D11DeviceContext*)1;
  CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx) == DXGI_ERROR_UNSUPPORTED);
  CHECK(dev == NULL && ctx == NULL);
  void* dev12 = (void*)1;
  CHECK(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, &dev12) == DXGI_ERROR_UNSUPPORTED && dev12 == NULL);
  ID3DBlob* code = (ID3DBlob*)1;
  CHECK(FAILED(D3DCompile("x", 1, NULL, NULL, NULL, "main", "vs_4_0", 0, 0, &code, NULL)) && code == NULL);
  HINTERNET s = WinHttpOpen(L"desktop", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
  CHECK(s != NULL);
  CHECK(WinHttpSetTimeouts(s, 1000, 1000, 1000, 1000));
  HINTERNET c = WinHttpConnect(s, L"example.com", 443, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", L"/", NULL, NULL, NULL, WINHTTP_FLAG_SECURE) : NULL;
  CHECK(c != NULL && r != NULL);
  CHECK(!WinHttpSendRequest(r, NULL, 0, NULL, 0, 0, 0) && GetLastError() == ERROR_WINHTTP_CANNOT_CONNECT);
  CHECK(!WinHttpReceiveResponse(r, NULL));
  CHECK(WinHttpCloseHandle(r) && WinHttpCloseHandle(c) && WinHttpCloseHandle(s));
  SYSTEMTIME st; GetSystemTime(&st);
  CHECK(!SetSystemTime(&st) && GetLastError() == ERROR_PRIVILEGE_NOT_HELD);

  DestroyWindow(h);
  printf("%d of %d checks passed\n", checks - failures, checks);
  return failures;
}
