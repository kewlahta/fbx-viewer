#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")

#include <string>
#include <stdexcept>
#include <cmath>

#include "DX12Renderer.h"
#include "Camera.h"
#include "Model.h"

// ---------------------------------------------------------------------------
// Layout constants
// ---------------------------------------------------------------------------

static constexpr int RENDER_W = 1280;
static constexpr int RENDER_H = 720;
static constexpr int PANEL_X  = RENDER_W + 5;   // 1285
static constexpr int PANEL_W  = 175;
static constexpr int WIN_W    = PANEL_X + PANEL_W; // 1460
static constexpr int WIN_H    = RENDER_H;          // 720

// Control IDs
#define ID_BTN_LOAD      101
#define ID_SLD_LIGHTZ    102
#define ID_SLD_ROTATION  103
#define ID_SLD_INTENSITY 104

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------

static DX12Renderer g_renderer;
static Camera       g_camera;
static bool         g_hasModel      = false;

static bool         g_leftDrag      = false;
static bool         g_rightDrag     = false;
static POINT        g_lastMouse     = {};

// Light params driven by sliders
static float        g_lightZOffset   = 0.0f;   // slider mid   → 0
static float        g_lightRotation  = 0.0f;   // slider top   → 0
static float        g_lightIntensity = 1.0f;   // slider mid   → 1

// Child window handles
static HWND         g_renderHwnd   = nullptr;
static HWND         g_sliderZ      = nullptr;
static HWND         g_sliderRot    = nullptr;
static HWND         g_sliderIntens = nullptr;

// ---------------------------------------------------------------------------
// File dialog
// ---------------------------------------------------------------------------

static std::wstring OpenFBXDialog(HWND owner)
{
    wchar_t buf[MAX_PATH] = {};

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"FBX Files\0*.fbx\0All Files\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle  = L"Open FBX Model";

    return GetOpenFileNameW(&ofn) ? std::wstring(buf) : std::wstring{};
}

// ---------------------------------------------------------------------------
// Load (or reload) a model safely at runtime
// ---------------------------------------------------------------------------

static void LoadModel(HWND hwnd, const std::wstring& path)
{
    ModelData model;
    try
    {
        model = LoadFBX(path);
    }
    catch (const std::exception& e)
    {
        MessageBoxA(hwnd, e.what(), "Failed to load model", MB_OK | MB_ICONERROR);
        return;
    }

    try
    {
        g_renderer.UploadModel(model);
        g_camera.Reset();
        g_hasModel = true;
    }
    catch (const std::exception& e)
    {
        MessageBoxA(hwnd, e.what(), "Failed to upload model", MB_OK | MB_ICONERROR);
        g_hasModel = false;
    }
}

// ---------------------------------------------------------------------------
// Render child window procedure (DX12 target)
// ---------------------------------------------------------------------------

LRESULT CALLBACK RenderProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
            g_renderer.OnResize(LOWORD(lParam), HIWORD(lParam));
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
        ValidateRect(hwnd, nullptr);
        return 0;

    // Forward mouse events to the parent for camera control
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MOUSEMOVE:
        return SendMessageW(GetParent(hwnd), msg, wParam, lParam);
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Main window procedure
// ---------------------------------------------------------------------------

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    // ---- Left mouse: rotate -----------------------------------------------
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        g_lastMouse = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        g_leftDrag  = true;
        return 0;

    case WM_LBUTTONUP:
        ReleaseCapture();
        g_leftDrag = false;
        return 0;

    // ---- Right mouse: zoom ------------------------------------------------
    case WM_RBUTTONDOWN:
        SetCapture(hwnd);
        g_lastMouse = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        g_rightDrag = true;
        return 0;

    case WM_RBUTTONUP:
        ReleaseCapture();
        g_rightDrag = false;
        return 0;

    // ---- Mouse move -------------------------------------------------------
    case WM_MOUSEMOVE:
    {
        int   x  = GET_X_LPARAM(lParam);
        int   y  = GET_Y_LPARAM(lParam);
        float dx = static_cast<float>(x - g_lastMouse.x);
        float dy = static_cast<float>(y - g_lastMouse.y);
        g_lastMouse = { x, y };

        if (g_leftDrag)  g_camera.Rotate(dx, dy);
        if (g_rightDrag) g_camera.Zoom(dy);
        return 0;
    }

    // ---- Keyboard: R = reset scene ----------------------------------------
    case WM_KEYDOWN:
        if (wParam == 'R')
            g_camera.Reset();
        return 0;

    // ---- Load Model button ------------------------------------------------
    case WM_COMMAND:
        if (LOWORD(wParam) == ID_BTN_LOAD)
        {
            std::wstring path = OpenFBXDialog(hwnd);
            if (!path.empty())
                LoadModel(hwnd, path);
            return 0;
        }
        break;

    // ---- Slider changes (TBS_VERT sends WM_VSCROLL to parent) ------------
    case WM_VSCROLL:
    {
        HWND ctrl = reinterpret_cast<HWND>(lParam);
        int  val  = static_cast<int>(SendMessageW(ctrl, TBM_GETPOS, 0, 0));

        if (ctrl == g_sliderZ)
        {
            // val 0 (top) = light up (+2),  val 100 (bottom) = light down (-2)
            g_lightZOffset = 2.0f - (val / 50.0f) * 2.0f;
        }
        else if (ctrl == g_sliderRot)
        {
            // val 0..360 maps to full rotation around model
            g_lightRotation = (val / 360.0f) * (2.0f * 3.14159265f);
        }
        else if (ctrl == g_sliderIntens)
        {
            // val 0 (top) = max (2.0),  val 100 (bottom) = off (0.0)
            g_lightIntensity = 2.0f * (1.0f - val / 100.0f);
        }
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// WinMain
// ---------------------------------------------------------------------------

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int)
{
    // Set working directory to exe location so shader paths resolve
    {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring dir(exePath);
        dir = dir.substr(0, dir.find_last_of(L"\\/"));
        SetCurrentDirectoryW(dir.c_str());
    }

    // Enable trackbar control class
    INITCOMMONCONTROLSEX icex{ sizeof(icex), ICC_BAR_CLASSES };
    InitCommonControlsEx(&icex);

    // --- Initial file pick (before window so dialog appears first) ---
    std::wstring modelPath = OpenFBXDialog(nullptr);
    if (modelPath.empty())
        return 0;

    ModelData model;
    try
    {
        model = LoadFBX(modelPath);
    }
    catch (const std::exception& e)
    {
        MessageBoxA(nullptr, e.what(), "Failed to load model", MB_OK | MB_ICONERROR);
        return 1;
    }

    // --- Register window classes ---
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WindowProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = L"FBXViewerWindow";
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassExW(&wc);

    WNDCLASSEXW rc{};
    rc.cbSize        = sizeof(rc);
    rc.lpfnWndProc   = RenderProc;
    rc.hInstance     = hInstance;
    rc.lpszClassName = L"RenderWindow";
    rc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&rc);

    // --- Create fixed-size main window ---
    RECT wr{ 0, 0, WIN_W, WIN_H };
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);

    HWND hwnd = CreateWindowExW(
        0, L"FBXViewerWindow", L"FBX Viewer",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInstance, nullptr);

    if (!hwnd)
        return 1;

    // --- Create DX12 render child (left portion) ---
    g_renderHwnd = CreateWindowExW(
        0, L"RenderWindow", nullptr,
        WS_CHILD | WS_VISIBLE,
        0, 0, RENDER_W, RENDER_H,
        hwnd, nullptr, hInstance, nullptr);

    // --- Control panel (right portion) ---
    HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    auto MakeLabel = [&](const wchar_t* text, int x, int y, int w, int h)
    {
        HWND lbl = CreateWindowExW(0, L"STATIC", text,
            WS_CHILD | WS_VISIBLE | SS_CENTER,
            x, y, w, h, hwnd, nullptr, hInstance, nullptr);
        SendMessageW(lbl, WM_SETFONT, (WPARAM)hFont, FALSE);
    };

    // Load Model button
    HWND btnLoad = CreateWindowExW(0, L"BUTTON", L"Load Model",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        PANEL_X, 10, PANEL_W - 2, 28,
        hwnd, (HMENU)ID_BTN_LOAD, hInstance, nullptr);
    SendMessageW(btnLoad, WM_SETFONT, (WPARAM)hFont, FALSE);

    // Light label
    HWND lblLight = CreateWindowExW(0, L"STATIC", L"Light Controls",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        PANEL_X, 48, PANEL_W - 2, 32,
        hwnd, nullptr, hInstance, nullptr);
    SendMessageW(lblLight, WM_SETFONT, (WPARAM)hFont, FALSE);

    // Three vertical sliders evenly spaced across the panel width
    static constexpr int SLD_W   = 40;
    static constexpr int SLD_H   = 350;
    static constexpr int SLD_Y   = 108;
    static constexpr int COL_GAP = (PANEL_W - SLD_W * 3) / 4;

    int col1 = PANEL_X + COL_GAP;
    int col2 = PANEL_X + COL_GAP * 2 + SLD_W;
    int col3 = PANEL_X + COL_GAP * 3 + SLD_W * 2;

    MakeLabel(L"Light Z",   col1 - 5, SLD_Y - 18, SLD_W + 10, 16);
    MakeLabel(L"Rotation",  col2 - 5, SLD_Y - 18, SLD_W + 10, 16);
    MakeLabel(L"Intensity", col3 - 5, SLD_Y - 18, SLD_W + 10, 16);

    // Slider 1: Light Z  (top = +2 up,  bottom = -2 down)
    g_sliderZ = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_VERT | TBS_NOTICKS,
        col1, SLD_Y, SLD_W, SLD_H,
        hwnd, (HMENU)ID_SLD_LIGHTZ, hInstance, nullptr);
    SendMessageW(g_sliderZ, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_sliderZ, TBM_SETPOS,   TRUE, 50);   // mid = Z offset 0

    // Slider 2: Light rotation around model
    g_sliderRot = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_VERT | TBS_NOTICKS,
        col2, SLD_Y, SLD_W, SLD_H,
        hwnd, (HMENU)ID_SLD_ROTATION, hInstance, nullptr);
    SendMessageW(g_sliderRot, TBM_SETRANGE, TRUE, MAKELPARAM(0, 360));
    SendMessageW(g_sliderRot, TBM_SETPOS,   TRUE, 0);

    // Slider 3: Intensity  (top = bright 2.0,  bottom = dark 0.0)
    g_sliderIntens = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_VERT | TBS_NOTICKS,
        col3, SLD_Y, SLD_W, SLD_H,
        hwnd, (HMENU)ID_SLD_INTENSITY, hInstance, nullptr);
    SendMessageW(g_sliderIntens, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_sliderIntens, TBM_SETPOS,   TRUE, 50);  // mid = intensity 1.0

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    // --- Initialise renderer on the render child HWND ---
    try
    {
        g_renderer.Init(g_renderHwnd, RENDER_W, RENDER_H);
        g_renderer.UploadModel(model);
        g_hasModel = true;
    }
    catch (const std::exception& e)
    {
        MessageBoxA(hwnd, e.what(), "Renderer init failed", MB_OK | MB_ICONERROR);
        return 1;
    }

    // --- Game loop ---
    MSG msg{};
    while (true)
    {
        if (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
                break;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        else if (g_hasModel)
        {
            try { g_renderer.Render(g_camera, g_lightZOffset, g_lightRotation, g_lightIntensity); }
            catch (const std::exception& e)
            {
                MessageBoxA(hwnd, e.what(), "Render error", MB_OK | MB_ICONERROR);
                return 1;
            }
        }
    }

    return static_cast<int>(msg.wParam);
}
