// SPDX-FileCopyrightText: 2026 syunnPC
// SPDX-License-Identifier: LicenseRef-WEC7-for-3DS

#include <windows.h>
#include <keybd.h>

#define PANEL_X 40
#define PANEL_Y 240
#define PANEL_WIDTH 320
#define PANEL_HEIGHT 240
#define TAB_WIDTH 94
#define TAB_HEIGHT 28
#define KEY_HEIGHT 34
#define TIMER_SHELL 1
#define MODE_TAB 0
#define MODE_KEYS 1
#define MODE_LOG 2

typedef struct {
    LPCWSTR label;
    WCHAR character;
    UINT virtualKey;
} KEY;

static const KEY digits[] = {
    { L"1", '1', '1' }, { L"2", '2', '2' }, { L"3", '3', '3' },
    { L"4", '4', '4' }, { L"5", '5', '5' }, { L"6", '6', '6' },
    { L"7", '7', '7' }, { L"8", '8', '8' }, { L"9", '9', '9' },
    { L"0", '0', '0' }
};
static const KEY symbols[] = {
    { L"!", '!', '1' }, { L"@", '@', '2' }, { L"#", '#', '3' },
    { L"$", '$', '4' }, { L"%", '%', '5' }, { L"^", '^', '6' },
    { L"&", '&', '7' }, { L"*", '*', '8' }, { L"(", '(', '9' },
    { L")", ')', '0' }
};
static const WCHAR letters[][11] = { L"QWERTYUIOP", L"ASDFGHJKL", L"ZXCVBNM" };
static const KEY controls[] = {
    { L"Shift", 0, VK_SHIFT },
    { L",", ',', 0xBC },
    { L"Space", ' ', VK_SPACE },
    { L".", '.', 0xBE },
    { L"Back", '\b', VK_BACK },
    { L"Enter", '\r', VK_RETURN }
};
static const KEY punctuation[] = {
    { L"-", '-', 0xBD }, { L"=", '=', 0xBB }, { L"[", '[', 0xDB },
    { L"]", ']', 0xDD }, { L"\\", '\\', 0xDC }, { L";", ';', 0xBA },
    { L"'", '\'', 0xDE }, { L"/", '/', 0xBF }, { L"`", '`', 0xC0 }
};
static const KEY shiftedPunctuation[] = {
    { L"_", '_', 0xBD }, { L"+", '+', 0xBB }, { L"{", '{', 0xDB },
    { L"}", '}', 0xDD }, { L"|", '|', 0xDC }, { L":", ':', 0xBA },
    { L"\"", '"', 0xDE }, { L"?", '?', 0xBF }, { L"~", '~', 0xC0 }
};
static const int controlEdges[] = { 0, 46, 76, 165, 195, 255, 320 };
static const WCHAR className[] = L"CTRKeyboardWindow";

static int mode = MODE_TAB;
static BOOL shift;
static HANDLE showLogs;
static HWND shellBar;

static void PlaceTaskBar(void)
{
    HWND taskBar = FindWindow(L"HHTaskBar", NULL);
    RECT area;
    RECT bar;
    RECT desired;
    int height;
    if (!taskBar || !GetWindowRect(taskBar, &bar))
        return;
    height = bar.bottom - bar.top;
    if (height <= 0 || height >= PANEL_Y)
        return;

    if (bar.top != PANEL_Y - height)
        SetWindowPos(taskBar, NULL, bar.left, PANEL_Y - height,
            bar.right - bar.left, height, SWP_NOZORDER | SWP_NOACTIVATE);

    desired.left = 0;
    desired.top = 0;
    desired.right = GetSystemMetrics(SM_CXSCREEN);
    desired.bottom = PANEL_Y - height;
    if (shellBar != taskBar ||
        !SystemParametersInfo(SPI_GETWORKAREA, 0, &area, 0) ||
        area.left != desired.left || area.top != desired.top ||
        area.right != desired.right || area.bottom != desired.bottom)
        SystemParametersInfo(SPI_SETWORKAREA, 0, &desired, SPIF_SENDCHANGE);
    shellBar = taskBar;
}

static void Toggle(HWND window)
{
    mode = (mode + 1) % 3;
    shift = FALSE;
    if (mode != MODE_LOG)
        ResetEvent(showLogs);
    SetWindowPos(window, HWND_TOPMOST, PANEL_X, PANEL_Y,
        mode == MODE_TAB ? TAB_WIDTH : PANEL_WIDTH,
        mode == MODE_TAB ? TAB_HEIGHT : PANEL_HEIGHT,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(window, NULL, FALSE);
    if (mode == MODE_LOG)
        SetEvent(showLogs);
}

static void FillColor(HDC dc, const RECT *bounds, int colorIndex)
{
    HBRUSH brush = CreateSolidBrush(GetSysColor(colorIndex));
    if (brush)
    {
        FillRect(dc, bounds, brush);
        DeleteObject(brush);
    }
}

static void DrawKey(HDC dc, int x, int y, int width, int height, LPCWSTR label, BOOL selected)
{
    RECT bounds;
    bounds.left = x + 1;
    bounds.top = y + 1;
    bounds.right = x + width - 1;
    bounds.bottom = y + height - 1;
    FillColor(dc, &bounds, selected ? COLOR_HIGHLIGHT : COLOR_BTNFACE);
    SetTextColor(dc, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_BTNTEXT));
    DrawText(dc, label, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static BOOL GetKey(int row, int index, KEY *key, WCHAR label[2], RECT *bounds)
{
    int count;
    int width;
    int left;
    if (row < 0 || row > 5 || index < 0)
        return FALSE;

    bounds->top = TAB_HEIGHT + 4 + row * KEY_HEIGHT;
    bounds->bottom = bounds->top + KEY_HEIGHT;
    if (row == 5)
    {
        if (index >= (int)(sizeof(controls) / sizeof(controls[0])))
            return FALSE;
        *key = controls[index];
        if (shift && (key->character == ',' || key->character == '.'))
        {
            key->character = key->character == ',' ? '<' : '>';
            label[0] = key->character;
            label[1] = 0;
            key->label = label;
        }
        bounds->left = controlEdges[index];
        bounds->right = controlEdges[index + 1];
        return TRUE;
    }

    count = row == 0 ? 10 : row == 4 ? 9 : lstrlen(letters[row - 1]);
    if (index >= count)
        return FALSE;

    width = 32;
    left = (PANEL_WIDTH - count * width) / 2;
    bounds->left = left + index * width;
    bounds->right = bounds->left + width;
    if (row == 0)
    {
        *key = (shift ? symbols : digits)[index];
    }
    else if (row == 4)
    {
        *key = (shift ? shiftedPunctuation : punctuation)[index];
    }
    else
    {
        key->virtualKey = letters[row - 1][index];
        key->character = (WCHAR)(shift ? key->virtualKey : key->virtualKey + 'a' - 'A');
        label[0] = key->character;
        label[1] = 0;
        key->label = label;
    }
    return TRUE;
}

static void DrawPanel(HWND window)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(window, &paint);
    RECT bounds;
    KEY key;
    WCHAR label[2];
    int row;
    int index;
    if (mode != MODE_LOG)
    {
        GetClientRect(window, &bounds);
        FillColor(dc, &bounds, COLOR_WINDOW);
        SetBkMode(dc, TRANSPARENT);
        DrawKey(dc, 0, 0, TAB_WIDTH, TAB_HEIGHT,
            mode == MODE_TAB ? L"Keyboard" : L"Logs", FALSE);
        if (mode == MODE_KEYS)
            for (row = 0; row < 6; row++)
                for (index = 0; GetKey(row, index, &key, label, &bounds); index++)
                    DrawKey(dc, bounds.left, bounds.top, bounds.right - bounds.left,
                        bounds.bottom - bounds.top, key.label, shift && key.virtualKey == VK_SHIFT);
    }
    EndPaint(window, &paint);
}

static void Click(HWND window, int x, int y)
{
    int row;
    int index;
    RECT bounds;
    KEY key;
    WCHAR label[2];
    UINT characterState;
    UINT character;
    if (x >= 0 && y >= 0 && x < TAB_WIDTH && y < TAB_HEIGHT)
    {
        Toggle(window);
        return;
    }
    if (mode != MODE_KEYS || y < TAB_HEIGHT + 4)
        return;

    row = (y - TAB_HEIGHT - 4) / KEY_HEIGHT;
    for (index = 0; GetKey(row, index, &key, label, &bounds); index++)
    {
        if (x < bounds.left || x >= bounds.right)
            continue;
        if (key.virtualKey == VK_SHIFT)
            shift = !shift;
        else
        {
            characterState = shift ? KeyShiftAnyShiftFlag | KeyShiftLeftShiftFlag : 0;
            character = key.character;
            PostKeybdMessage((HWND)-1, key.virtualKey, KeyStateDownFlag, 1, &characterState, &character);
            PostKeybdMessage((HWND)-1, key.virtualKey, KeyStatePrevDownFlag, 0, NULL, NULL);
            shift = FALSE;
        }
        InvalidateRect(window, NULL, FALSE);
        break;
    }
}

static LRESULT CALLBACK KeyboardWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
        case WM_PAINT:
            DrawPanel(window);
            return 0;
        case WM_LBUTTONUP:
            Click(window, (short)LOWORD(lParam), (short)HIWORD(lParam));
            return 0;
        case WM_TIMER:
            PlaceTaskBar();
            return 0;
        case WM_DESTROY:
            KillTimer(window, TIMER_SHELL);
            ResetEvent(showLogs);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(window, message, wParam, lParam);
}

void WINAPI CtrKeyboardStart(void)
{
    HINSTANCE instance = GetModuleHandle(NULL);
    WNDCLASS windowClass;
    HWND window;
    HANDLE toggle;
    MSG message;
    DWORD result;

    toggle = CreateEvent(NULL, FALSE, FALSE, L"CTRKeyboardToggle");
    showLogs = CreateEvent(NULL, TRUE, FALSE, L"CTRShowLogs");
    if (toggle && showLogs)
    {
        ZeroMemory(&windowClass, sizeof(windowClass));
        windowClass.lpfnWndProc = KeyboardWindow;
        windowClass.hInstance = instance;
        windowClass.lpszClassName = className;
        if (RegisterClass(&windowClass))
        {
            window = CreateWindowEx(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                className, L"CTR Keyboard", WS_POPUP, PANEL_X, PANEL_Y, TAB_WIDTH,
                TAB_HEIGHT, NULL, NULL, instance, NULL);
            if (window)
            {
                PlaceTaskBar();
                SetTimer(window, TIMER_SHELL, 1000, NULL);
                ShowWindow(window, SW_SHOWNOACTIVATE);
                SignalStarted(101);
                for (;;)
                {
                    result = MsgWaitForMultipleObjects(1, &toggle, FALSE, INFINITE, QS_ALLINPUT);
                    if (result == WAIT_OBJECT_0)
                        Toggle(window);
                    else if (result != WAIT_OBJECT_0 + 1)
                        break;

                    while (PeekMessage(&message, NULL, 0, 0, PM_REMOVE))
                    {
                        if (message.message == WM_QUIT)
                            goto finished;
                        TranslateMessage(&message);
                        DispatchMessage(&message);
                    }
                }
            }
        }
    }
finished:
    if (showLogs)
        CloseHandle(showLogs);
    if (toggle)
        CloseHandle(toggle);
    ExitProcess(0);
}
