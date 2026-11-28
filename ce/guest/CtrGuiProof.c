// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>

#define CONTROL_CLOSE 1
#define CONTROL_EDIT 2

static const WCHAR proofClass[] = L"CTRGuiProof";
static HWND input;
static HWND closeButton;
static BOOL painted;
static int wheel;
static LPCWSTR action = L"Touch or click a color block";

static void ColorBlock(HDC dc, const RECT *bounds, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (brush)
    {
        FillRect(dc, bounds, brush);
        DeleteObject(brush);
    }
}

static void DrawProof(HWND window)
{
    static const COLORREF colors[] = { RGB(210, 42, 42), RGB(37, 153, 62), RGB(42, 83, 207) };
    static const WCHAR labels[] = L"RGB";
    PAINTSTRUCT paint;
    RECT client;
    RECT bounds;
    HDC dc = BeginPaint(window, &paint);
    int col;
    WCHAR label[2];
    WCHAR feedback[96];

    GetClientRect(window, &client);
    FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    bounds.left = 10;
    bounds.top = 6;
    bounds.right = client.right - 10;
    bounds.bottom = 32;
    DrawText(dc, L"CTR display and input", -1, &bounds, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    label[1] = 0;
    for (col = 0; col < 3; col++)
    {
        bounds.left = 10 + (client.right - 20) * col / 3;
        bounds.top = 39;
        bounds.right = 8 + (client.right - 20) * (col + 1) / 3;
        bounds.bottom = 124;
        ColorBlock(dc, &bounds, colors[col]);
        label[0] = labels[col];
        DrawText(dc, label, 1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    bounds.left = 10;
    bounds.right = client.right - 10;
    bounds.top = 130;
    bounds.bottom = 158;
    wsprintf(feedback, L"%s   Wheel: %d", action, wheel);
    DrawText(dc, feedback, -1, &bounds, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    EndPaint(window, &paint);
    if (!painted)
    {
        painted = TRUE;
        OutputDebugString(L"CTR: GUI WM_PAINT reached\r\n");
    }
}

static LRESULT CALLBACK ProofWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
        case WM_CREATE:
        {
            HINSTANCE instance = GetModuleHandle(NULL);
            input = CreateWindow(L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                10, 161, 270, 25, window, (HMENU)CONTROL_EDIT, instance, NULL);
#ifdef CTR_GUI_SHELL
            closeButton = CreateWindow(L"BUTTON", L"Close",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                295, 161, 80, 25, window, (HMENU)CONTROL_CLOSE, instance, NULL);
#endif
            return 0;
        }
        case WM_SIZE:
        {
            int width = LOWORD(lParam);
            MoveWindow(input, 10, 161, width - (closeButton ? 105 : 20), 25, TRUE);
            if (closeButton)
                MoveWindow(closeButton, width - 90, 161, 80, 25, TRUE);
            return 0;
        }
        case WM_PAINT:
            DrawProof(window);
            return 0;
        case WM_LBUTTONDOWN:
            action = L"Left button";
            InvalidateRect(window, NULL, FALSE);
            return 0;
        case WM_RBUTTONDOWN:
            action = L"Right button";
            InvalidateRect(window, NULL, FALSE);
            return 0;
        case WM_MOUSEWHEEL:
            wheel += (short)HIWORD(wParam);
            action = L"Mouse wheel";
            InvalidateRect(window, NULL, FALSE);
            return 0;
        case WM_COMMAND:
            if (LOWORD(wParam) == CONTROL_CLOSE)
                DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(window, message, wParam, lParam);
}

void WINAPI CtrGuiProofStart(void)
{
    HINSTANCE instance = GetModuleHandle(NULL);
    WNDCLASS windowClass;
    HWND window;
    MSG message;
    DWORD exStyle;
    DWORD style;

    ZeroMemory(&windowClass, sizeof(windowClass));
    windowClass.lpfnWndProc = ProofWindow;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursor(NULL, IDC_ARROW);
    windowClass.lpszClassName = proofClass;
    if (!RegisterClass(&windowClass))
        ExitProcess(1);

#ifdef CTR_GUI_SHELL
    exStyle = 0;
    style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
#else
    exStyle = WS_EX_ABOVESTARTUP | WS_EX_TOPMOST;
    style = WS_POPUP;
#endif
    window = CreateWindowEx(exStyle, proofClass, L"CTR GUI Proof", style,
        0, 0, GetSystemMetrics(SM_CXSCREEN), 216, NULL, NULL, instance, NULL);
    if (!window)
        ExitProcess(1);
    ShowWindow(window, SW_SHOW);
#ifndef CTR_GUI_SHELL
    SignalStarted(100);
#endif
    UpdateWindow(window);
    while (GetMessage(&message, NULL, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessage(&message);
    }
    ExitProcess(0);
}
