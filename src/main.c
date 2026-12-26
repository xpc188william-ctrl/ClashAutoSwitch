#include "app.h"
#include "util.h"
#include "resource.h"
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef FW_SEMIBOLD
#define FW_SEMIBOLD 600
#endif

#define CLASS_NAME L"ClashAutoSwitchMainWnd"
#define TIMER_UI 1

#define ID_BTN_TEST   1001
#define ID_BTN_PAUSE  1002
#define ID_BTN_LOG    1003
#define ID_BTN_SAVE   1004
#define ID_EDIT_INTERVAL 1011
#define ID_EDIT_SIZE     1012
#define ID_COMBO_UNIT    1013
#define ID_EDIT_URL      1014
#define ID_EDIT_CANDIDATES 1015
#define ID_LIST          1020
#define ID_HINT_EMPTY    1021

#define ID_TRAY_SHOW  2001
#define ID_TRAY_TEST  2002
#define ID_TRAY_PAUSE 2003
#define ID_TRAY_EXIT  2004

#define C_BG            RGB(243, 245, 249)
#define C_CARD          RGB(255, 255, 255)
#define C_BORDER        RGB(226, 232, 240)
#define C_TEXT          RGB(16, 24, 40)
#define C_TEXT2         RGB(102, 112, 133)
#define C_TEXT3         RGB(152, 162, 179)
#define C_ACCENT        RGB(37, 99, 235)
#define C_ACCENT_DARK   RGB(29, 78, 216)
#define C_ACCENT_DARKER RGB(30, 64, 175)
#define C_ACCENT_LIGHT  RGB(234, 242, 255)
#define C_GREEN         RGB(5, 150, 105)
#define C_GREEN_DARK    RGB(4, 120, 87)
#define C_GREEN_BG      RGB(236, 253, 243)
#define C_RED           RGB(220, 38, 38)
#define C_RED_BG        RGB(254, 242, 242)
#define C_AMBER         RGB(180, 83, 9)
#define C_AMBER_BG      RGB(255, 250, 235)
#define C_STRIP_BG      RGB(248, 250, 252)
#define C_STRIP_BORDER  RGB(238, 242, 247)
#define C_DISABLED_BG   RGB(229, 231, 235)
#define C_DISABLED_FG   RGB(152, 163, 175)

typedef struct {
    RECT status, settings, list, listView;
    RECT btnTest, btnPause, btnLog, btnSave;
    RECT lblInterval, edInterval, lblSec, lblCand, edCand, lblCandUnit, lblSize, edSize, cbUnit, lblUrl, edUrl, hint;
    int listHeaderH;
} Layout;

static HINSTANCE g_inst = NULL;
static HWND g_hwnd = NULL;
static HWND g_list = NULL;
static HWND g_edit_interval = NULL;
static HWND g_edit_candidates = NULL;
static HWND g_edit_size = NULL;
static HWND g_combo_unit = NULL;
static HWND g_edit_url = NULL;
static HWND g_btn_test = NULL;
static HWND g_btn_pause = NULL;
static HWND g_btn_log = NULL;
static HWND g_btn_save = NULL;
static HWND g_hint_empty = NULL;
static HIMAGELIST g_list_imagelist = NULL;
static HWND g_hover_btn = NULL;

static HFONT g_f_title = NULL;
static HFONT g_f_h2 = NULL;
static HFONT g_f_body = NULL;
static HFONT g_f_bold = NULL;
static HFONT g_f_small = NULL;
static HFONT g_f_small_bold = NULL;
static HFONT g_f_value = NULL;
static HFONT g_f_node = NULL;
static HFONT g_f_big = NULL;
static HBRUSH g_br_white = NULL;
static HICON g_icon_big = NULL;
static HICON g_icon_small = NULL;

static NOTIFYICONDATAW g_nid;
static int g_tray_added = 0;
static int g_minimize_balloon_shown = 0;
static uint32_t g_wm_taskbar_created = 0;

static int g_dpi = 96;
static Layout g_lay;
static Config g_cfg;
static wchar_t g_config_path[MAX_PATH * 2] = L"";
static wchar_t g_exe_dir[MAX_PATH] = L"";
static AppState g_ui;
static uint64_t g_last_ui_version = (uint64_t)-1;
static int g_quitting = 0;
static int g_start_minimized = 0;
static int g_prev_paused = -1;
static int g_prev_active = -1;
static uint64_t g_save_note_until = 0;
static uint64_t g_last_balloon_seq = 0;
static char g_last_balloon_profile[128] = "";
static uint64_t g_last_tray_tip = 0;
static char g_last_tray_tip_text[512] = "";

#define S(v) MulDiv((v), g_dpi, 96)

/* ---------------- 通用绘制辅助 ---------------- */

static RECT mkrect(int l, int t, int r, int b) {
    RECT rc;
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    return rc;
}

static void fill_rect(HDC dc, const RECT *r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    if (b) {
        FillRect(dc, r, b);
        DeleteObject(b);
    }
}

static void fill_round(HDC dc, RECT r, int radius, COLORREF fill, COLORREF border, int bw) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen;
    if (bw > 0) pen = CreatePen(PS_SOLID, bw, border);
    else pen = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    if (bw > 0) DeleteObject(pen);
}

static void draw_text(HDC dc, const wchar_t *t, RECT r, HFONT f, COLORREF c, UINT flags) {
    HGDIOBJ old = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, t, -1, &r, flags);
    SelectObject(dc, old);
}

static int text_w(HDC dc, const wchar_t *t, HFONT f) {
    SIZE sz;
    HGDIOBJ old = SelectObject(dc, f);
    GetTextExtentPoint32W(dc, t, (int)wcslen(t), &sz);
    SelectObject(dc, old);
    return sz.cx;
}

static void format_size_kb(int kb, wchar_t *buf, int cap) {
    if (kb >= 1024 && kb % 1024 == 0) swprintf(buf, (size_t)cap, L"%d MB", kb / 1024);
    else if (kb >= 1024) swprintf(buf, (size_t)cap, L"%.1f MB", (double)kb / 1024.0);
    else swprintf(buf, (size_t)cap, L"%d KB", kb);
}

static void format_speed(double mbps, wchar_t *buf, int cap) {
    if (mbps >= 100.0) swprintf(buf, (size_t)cap, L"%.1f Mbps", mbps);
    else swprintf(buf, (size_t)cap, L"%.2f Mbps", mbps);
}

static const wchar_t *mode_name_w(const char *mode) {
    if (str_ieq(mode, "global")) return L"全局模式";
    if (str_ieq(mode, "direct")) return L"直连模式";
    return L"规则模式";
}

/* ---------------- 字体与 DPI ---------------- */

static HFONT make_font(int pt, int weight) {
    return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

static void destroy_fonts(void) {
    HFONT *arr[] = { &g_f_title, &g_f_h2, &g_f_body, &g_f_bold, &g_f_small,
                     &g_f_small_bold, &g_f_value, &g_f_node, &g_f_big };
    for (size_t i = 0; i < sizeof(arr) / sizeof(arr[0]); i++) {
        if (*arr[i]) { DeleteObject(*arr[i]); *arr[i] = NULL; }
    }
}

static void create_fonts(void) {
    destroy_fonts();
    g_f_title = make_font(19, FW_BOLD);
    g_f_h2 = make_font(12, FW_BOLD);
    g_f_body = make_font(10, FW_NORMAL);
    g_f_bold = make_font(10, FW_BOLD);
    g_f_small = make_font(9, FW_NORMAL);
    g_f_small_bold = make_font(9, FW_BOLD);
    g_f_value = make_font(15, FW_SEMIBOLD);
    g_f_node = make_font(13, FW_SEMIBOLD);
    g_f_big = make_font(22, FW_BOLD);
}

static void apply_control_fonts(void) {
    if (g_edit_interval) SendMessageW(g_edit_interval, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_edit_candidates) SendMessageW(g_edit_candidates, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_edit_size) SendMessageW(g_edit_size, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_combo_unit) SendMessageW(g_combo_unit, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_edit_url) SendMessageW(g_edit_url, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_hint_empty) SendMessageW(g_hint_empty, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_list) {
        SendMessageW(g_list, WM_SETFONT, (WPARAM)g_f_body, TRUE);
        HWND hdr = ListView_GetHeader(g_list);
        if (hdr) SendMessageW(hdr, WM_SETFONT, (WPARAM)g_f_small_bold, TRUE);
        if (g_list_imagelist) {
            HIMAGELIST old = g_list_imagelist;
            g_list_imagelist = ImageList_Create(1, S(28), ILC_COLOR32, 1, 1);
            ListView_SetImageList(g_list, g_list_imagelist, LVSIL_SMALL);
            ImageList_Destroy(old);
        }
    }
    if (g_btn_test) SendMessageW(g_btn_test, WM_SETFONT, (WPARAM)g_f_bold, TRUE);
    if (g_btn_pause) SendMessageW(g_btn_pause, WM_SETFONT, (WPARAM)g_f_bold, TRUE);
    if (g_btn_log) SendMessageW(g_btn_log, WM_SETFONT, (WPARAM)g_f_body, TRUE);
    if (g_btn_save) SendMessageW(g_btn_save, WM_SETFONT, (WPARAM)g_f_body, TRUE);
}

/* ---------------- 配置路径与日志 ---------------- */

static int file_writable_w(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

static void resolve_config_path(wchar_t *out, size_t cap, const wchar_t *override_path) {
    if (override_path && *override_path) {
        wcsncpy(out, override_path, cap - 1);
        out[cap - 1] = L'\0';
        return;
    }
    get_exe_dir(g_exe_dir, MAX_PATH);
    wchar_t candidate[MAX_PATH * 2];
    if (path_join(candidate, sizeof(candidate) / sizeof(wchar_t), g_exe_dir, L"config.ini") == 0 &&
        file_writable_w(candidate)) {
        wcsncpy(out, candidate, cap - 1);
        out[cap - 1] = L'\0';
        return;
    }
    wchar_t appdata[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (appdata[0]) {
        wchar_t dir[MAX_PATH * 2];
        if (path_join(dir, sizeof(dir) / sizeof(wchar_t), appdata, L"ClashAutoSwitch") == 0) {
            CreateDirectoryW(dir, NULL);
            if (path_join(candidate, sizeof(candidate) / sizeof(wchar_t), dir, L"config.ini") == 0 &&
                file_writable_w(candidate)) {
                wcsncpy(out, candidate, cap - 1);
                out[cap - 1] = L'\0';
                return;
            }
        }
    }
    path_join(out, cap, g_exe_dir, L"config.ini");
}

static void init_config_and_log(const wchar_t *override_path) {
    resolve_config_path(g_config_path, sizeof(g_config_path) / sizeof(wchar_t), override_path);
    int need_save = 1;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_config_path, GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER sz;
        sz.LowPart = fad.nFileSizeLow;
        sz.HighPart = fad.nFileSizeHigh;
        if (sz.QuadPart > 0) need_save = 0;
    }
    config_load(&g_cfg, g_config_path);
    if (need_save) config_save(&g_cfg, g_config_path);

    wchar_t log_path[MAX_PATH * 2];
    wcsncpy(log_path, g_config_path, (sizeof(log_path) / sizeof(wchar_t)) - 1);
    log_path[(sizeof(log_path) / sizeof(wchar_t)) - 1] = L'\0';
    wchar_t *slash = wcsrchr(log_path, L'\\');
    if (!slash) slash = wcsrchr(log_path, L'/');
    if (slash) {
        slash[1] = L'\0';
        wcsncat(log_path, L"ClashAutoSwitch.log", (sizeof(log_path) / sizeof(wchar_t)) - wcslen(log_path) - 1);
    } else {
        wcsncpy(log_path, L"ClashAutoSwitch.log", (sizeof(log_path) / sizeof(wchar_t)) - 1);
    }
    app_log_init(log_path);
    app_log("程序启动，配置文件：%ls", g_config_path);
}

/* ---------------- 控件子类化 ---------------- */

static LRESULT CALLBACK BtnSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    (void)id; (void)ref;
    switch (msg) {
        case WM_MOUSEMOVE:
            if (g_hover_btn != hwnd) {
                HWND old = g_hover_btn;
                g_hover_btn = hwnd;
                if (old) InvalidateRect(old, NULL, TRUE);
                InvalidateRect(hwnd, NULL, TRUE);
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
            }
            break;
        case WM_MOUSELEAVE:
            if (g_hover_btn == hwnd) {
                g_hover_btn = NULL;
                InvalidateRect(hwnd, NULL, TRUE);
            }
            break;
        case WM_NCDESTROY:
            if (g_hover_btn == hwnd) g_hover_btn = NULL;
            RemoveWindowSubclass(hwnd, BtnSubclassProc, 1);
            break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    (void)id; (void)ref;
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        PostMessageW(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(ID_BTN_SAVE, BN_CLICKED), (LPARAM)g_btn_save);
        return 0;
    }
    if (msg == WM_CHAR && wp == L'\r') return 0;
    return DefSubclassProc(hwnd, msg, wp, lp);
}

/* ---------------- 控件创建 ---------------- */

static HWND make_button(HWND parent, int id, const wchar_t *text) {
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
    if (h) SetWindowSubclass(h, BtnSubclassProc, 1, 0);
    return h;
}

static HWND make_edit(HWND parent, int id, int maxlen, DWORD extra_style) {
    HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | extra_style,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
    if (h) {
        SendMessageW(h, EM_SETLIMITTEXT, (WPARAM)maxlen, 0);
        SetWindowSubclass(h, EditSubclassProc, 1, 0);
    }
    return h;
}

static void add_list_column(const wchar_t *text, int fmt, int width) {
    LVCOLUMNW col;
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
    col.fmt = fmt;
    col.cx = width;
    col.pszText = (LPWSTR)text;
    HWND hdr = ListView_GetHeader(g_list);
    int idx = hdr ? Header_GetItemCount(hdr) : 0;
    ListView_InsertColumn(g_list, idx, &col);
}

static void create_controls(HWND hwnd) {
    g_br_white = CreateSolidBrush(C_CARD);
    create_fonts();

    g_edit_interval = make_edit(hwnd, ID_EDIT_INTERVAL, 6, ES_NUMBER | ES_CENTER);
    g_edit_candidates = make_edit(hwnd, ID_EDIT_CANDIDATES, 4, ES_NUMBER | ES_CENTER);
    g_edit_size = make_edit(hwnd, ID_EDIT_SIZE, 6, ES_NUMBER | ES_CENTER);
    g_combo_unit = CreateWindowExW(0, L"COMBOBOX", L"",
                                   WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                                   0, 0, 10, 200, hwnd, (HMENU)(INT_PTR)ID_COMBO_UNIT, g_inst, NULL);
    SendMessageW(g_combo_unit, CB_ADDSTRING, 0, (LPARAM)L"KB");
    SendMessageW(g_combo_unit, CB_ADDSTRING, 0, (LPARAM)L"MB");
    SendMessageW(g_combo_unit, CB_SETCURSEL, 1, 0);
    g_edit_url = make_edit(hwnd, ID_EDIT_URL, 500, 0);

    g_btn_test = make_button(hwnd, ID_BTN_TEST, L"立即测速并切换");
    g_btn_pause = make_button(hwnd, ID_BTN_PAUSE, L"暂停自动测速");
    g_btn_log = make_button(hwnd, ID_BTN_LOG, L"打开日志");
    g_btn_save = make_button(hwnd, ID_BTN_SAVE, L"保存设置");

    g_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
                             WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                             0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_LIST, g_inst, NULL);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    ListView_SetBkColor(g_list, C_CARD);
    ListView_SetTextBkColor(g_list, C_CARD);
    ListView_SetTextColor(g_list, C_TEXT);
    add_list_column(L"#", LVCFMT_CENTER, 40);
    add_list_column(L"节点", LVCFMT_LEFT, 300);
    add_list_column(L"延迟", LVCFMT_RIGHT, 80);
    add_list_column(L"下载速度", LVCFMT_RIGHT, 110);
    add_list_column(L"状态", LVCFMT_LEFT, 130);
    g_list_imagelist = ImageList_Create(1, S(28), ILC_COLOR32, 1, 1);
    ListView_SetImageList(g_list, g_list_imagelist, LVSIL_SMALL);

    g_hint_empty = CreateWindowExW(0, L"STATIC", L"正在等待连接 Clash…",
                                   WS_CHILD | SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX,
                                   0, 0, 10, 10, hwnd, (HMENU)(INT_PTR)ID_HINT_EMPTY, g_inst, NULL);

    apply_control_fonts();

    wchar_t buf[64];
    swprintf(buf, 64, L"%d", g_cfg.interval_sec);
    SetWindowTextW(g_edit_interval, buf);
    swprintf(buf, 64, L"%d", g_cfg.candidate_count);
    SetWindowTextW(g_edit_candidates, buf);
    int unit_mb = (g_cfg.test_size_kb >= 1024 && (g_cfg.test_size_kb % 1024 == 0)) ? 1 : 0;
    if (unit_mb) swprintf(buf, 64, L"%d", g_cfg.test_size_kb / 1024);
    else swprintf(buf, 64, L"%d", g_cfg.test_size_kb);
    SetWindowTextW(g_edit_size, buf);
    SendMessageW(g_combo_unit, CB_SETCURSEL, unit_mb ? 1 : 0, 0);
    wchar_t wurl[MAX_URL_LEN + 8];
    utf8_to_wide(g_cfg.test_url, wurl, MAX_URL_LEN + 8);
    SetWindowTextW(g_edit_url, wurl);
}

/* ---------------- 布局 ---------------- */

static void layout_ui(void) {
    if (!g_hwnd) return;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(24), gap = S(12);

    int top = S(72);
    int statusH = S(158);
    int settingsH = S(100);
    int actionsH = S(42);

    g_lay.status = mkrect(pad, top, W - pad, top + statusH);
    int y = top + statusH + gap;
    g_lay.settings = mkrect(pad, y, W - pad, y + settingsH);
    y += settingsH + gap;
    int listTop = y;
    int listBottom = H - pad - actionsH - gap;
    if (listBottom < listTop + S(140)) listBottom = listTop + S(140);
    g_lay.list = mkrect(pad, listTop, W - pad, listBottom);
    g_lay.listHeaderH = S(42);
    g_lay.listView = mkrect(pad + 1, listTop + g_lay.listHeaderH, W - pad - 1, listBottom - 1);

    int by = listBottom + gap;
    g_lay.btnTest = mkrect(pad, by, pad + S(176), by + actionsH);
    g_lay.btnPause = mkrect(pad + S(188), by, pad + S(188) + S(148), by + actionsH);
    g_lay.btnLog = mkrect(pad + S(348), by, pad + S(348) + S(100), by + actionsH);

    RECT sc = g_lay.settings;
    HDC dc = GetDC(g_hwnd);
    int x = sc.left + S(20);
    int cy = sc.top + S(14);
    int ch = S(28);

    g_lay.lblInterval = mkrect(x, cy, x + text_w(dc, L"测速间隔", g_f_small), cy + ch);
    x = g_lay.lblInterval.right + S(8);
    g_lay.edInterval = mkrect(x, cy, x + S(56), cy + ch);
    x = g_lay.edInterval.right + S(6);
    g_lay.lblSec = mkrect(x, cy, x + text_w(dc, L"秒", g_f_small), cy + ch);
    x = g_lay.lblSec.right + S(14);

    g_lay.lblCand = mkrect(x, cy, x + text_w(dc, L"候选数", g_f_small), cy + ch);
    x = g_lay.lblCand.right + S(6);
    g_lay.edCand = mkrect(x, cy, x + S(46), cy + ch);
    x = g_lay.edCand.right + S(4);
    g_lay.lblCandUnit = mkrect(x, cy, x + text_w(dc, L"个", g_f_small), cy + ch);
    x = g_lay.lblCandUnit.right + S(14);

    g_lay.lblSize = mkrect(x, cy, x + text_w(dc, L"单次测速大小", g_f_small), cy + ch);
    x = g_lay.lblSize.right + S(8);
    g_lay.edSize = mkrect(x, cy, x + S(56), cy + ch);
    x = g_lay.edSize.right + S(6);
    g_lay.cbUnit = mkrect(x, cy, x + S(64), cy + ch);
    x = g_lay.cbUnit.right + S(14);

    g_lay.lblUrl = mkrect(x, cy, x + text_w(dc, L"测速地址", g_f_small), cy + ch);
    x = g_lay.lblUrl.right + S(8);
    g_lay.btnSave = mkrect(sc.right - S(20) - S(84), cy, sc.right - S(20), cy + S(30));
    int urlRight = g_lay.btnSave.left - S(10);
    if (urlRight - x < S(110)) urlRight = x + S(110);
    g_lay.edUrl = mkrect(x, cy, urlRight, cy + ch);
    g_lay.hint = mkrect(sc.left + S(20), sc.top + S(54), sc.right - S(20), sc.bottom - S(8));
    ReleaseDC(g_hwnd, dc);

    MoveWindow(g_edit_interval, g_lay.edInterval.left, g_lay.edInterval.top,
               g_lay.edInterval.right - g_lay.edInterval.left, g_lay.edInterval.bottom - g_lay.edInterval.top, TRUE);
    MoveWindow(g_edit_candidates, g_lay.edCand.left, g_lay.edCand.top,
               g_lay.edCand.right - g_lay.edCand.left, g_lay.edCand.bottom - g_lay.edCand.top, TRUE);
    MoveWindow(g_edit_size, g_lay.edSize.left, g_lay.edSize.top,
               g_lay.edSize.right - g_lay.edSize.left, g_lay.edSize.bottom - g_lay.edSize.top, TRUE);
    MoveWindow(g_combo_unit, g_lay.cbUnit.left, g_lay.cbUnit.top,
               g_lay.cbUnit.right - g_lay.cbUnit.left, S(200), TRUE);
    MoveWindow(g_edit_url, g_lay.edUrl.left, g_lay.edUrl.top,
               g_lay.edUrl.right - g_lay.edUrl.left, g_lay.edUrl.bottom - g_lay.edUrl.top, TRUE);
    MoveWindow(g_btn_save, g_lay.btnSave.left, g_lay.btnSave.top,
               g_lay.btnSave.right - g_lay.btnSave.left, g_lay.btnSave.bottom - g_lay.btnSave.top, TRUE);

    MoveWindow(g_list, g_lay.listView.left, g_lay.listView.top,
               g_lay.listView.right - g_lay.listView.left, g_lay.listView.bottom - g_lay.listView.top, TRUE);
    MoveWindow(g_hint_empty, g_lay.listView.left + S(12), g_lay.listView.top + S(44),
               g_lay.listView.right - g_lay.listView.left - S(24),
               g_lay.listView.bottom - g_lay.listView.top - S(60), TRUE);

    int listW = g_lay.listView.right - g_lay.listView.left;
    int fixedW = S(40) + S(86) + S(118) + S(132);
    int nodeW = listW - fixedW - S(22);
    if (nodeW < S(160)) nodeW = S(160);
    ListView_SetColumnWidth(g_list, 0, S(40));
    ListView_SetColumnWidth(g_list, 1, nodeW);
    ListView_SetColumnWidth(g_list, 2, S(86));
    ListView_SetColumnWidth(g_list, 3, S(118));
    ListView_SetColumnWidth(g_list, 4, S(132));

    MoveWindow(g_btn_test, g_lay.btnTest.left, g_lay.btnTest.top,
               g_lay.btnTest.right - g_lay.btnTest.left, g_lay.btnTest.bottom - g_lay.btnTest.top, TRUE);
    MoveWindow(g_btn_pause, g_lay.btnPause.left, g_lay.btnPause.top,
               g_lay.btnPause.right - g_lay.btnPause.left, g_lay.btnPause.bottom - g_lay.btnPause.top, TRUE);
    MoveWindow(g_btn_log, g_lay.btnLog.left, g_lay.btnLog.top,
               g_lay.btnLog.right - g_lay.btnLog.left, g_lay.btnLog.bottom - g_lay.btnLog.top, TRUE);
}

/* ---------------- 绘制各区域 ---------------- */

static void paint_header(HDC dc, int W) {
    RECT rt = mkrect(S(24), S(10), W - S(24), S(44));
    draw_text(dc, APP_NAME, rt, g_f_title, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT rs = mkrect(S(24), S(44), W - S(24), S(66));
    draw_text(dc, L"先按延迟筛选候选节点，再实测下载带宽并切换到最快节点", rs, g_f_small, C_TEXT2,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    wchar_t badge[64];
    COLORREF bg, fg;
    if (!g_ui.connected) {
        wcscpy(badge, L"● 未连接 Clash");
        bg = C_RED_BG; fg = C_RED;
    } else if (g_ui.paused) {
        wcscpy(badge, L"● 已暂停自动测速");
        bg = C_AMBER_BG; fg = C_AMBER;
    } else {
        wcscpy(badge, L"● 已连接 Clash");
        bg = C_GREEN_BG; fg = C_GREEN_DARK;
    }
    int bw = text_w(dc, badge, g_f_small_bold) + S(28);
    int bh = S(28);
    RECT rb = mkrect(W - S(24) - bw, S(16), W - S(24), S(16) + bh);
    fill_round(dc, rb, bh / 2, bg, bg, 0);
    draw_text(dc, badge, rb, g_f_small_bold, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    wchar_t wsrc[220] = L"";
    if (g_ui.source[0]) utf8_to_wide(g_ui.source, wsrc, 220);
    RECT rsrc = mkrect(S(24), rb.bottom + S(3), W - S(24), rb.bottom + S(21));
    draw_text(dc, wsrc[0] ? wsrc : L"正在查找 Clash 控制接口…", rsrc, g_f_small, C_TEXT3,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void paint_status_card(HDC dc) {
    RECT card = g_lay.status;
    fill_round(dc, card, S(14), C_CARD, C_BORDER, 1);
    int innerL = card.left + S(20), innerR = card.right - S(20);
    int innerW = innerR - innerL;
    int col1W = innerW * 32 / 100;
    int col2W = innerW * 38 / 100;
    int c2x = innerL + col1W;
    int c3x = c2x + col2W;

    /* 列 1：机场 / 配置 */
    draw_text(dc, L"当前机场 / 配置", mkrect(innerL, card.top + S(14), innerL + col1W - S(12), card.top + S(32)),
              g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wchar_t wprofile[256] = L"—";
    if (g_ui.connected && g_ui.profile[0]) utf8_to_wide(g_ui.profile, wprofile, 256);
    draw_text(dc, wprofile, mkrect(innerL, card.top + S(34), innerL + col1W - S(14), card.top + S(68)),
              g_f_value, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    wchar_t sub1[360];
    if (!g_ui.connected) {
        wcscpy(sub1, L"等待 Clash 启动后自动连接");
    } else if (g_ui.group[0]) {
        wchar_t wgroup[MAX_NAME_LEN];
        utf8_to_wide(g_ui.group, wgroup, MAX_NAME_LEN);
        swprintf(sub1, 360, L"策略组：%ls · %ls", wgroup, mode_name_w(g_ui.mode));
    } else {
        wcscpy(sub1, L"正在识别策略组与节点…");
    }
    draw_text(dc, sub1, mkrect(innerL, card.top + S(70), innerL + col1W - S(16), card.top + S(90)),
              g_f_small, g_ui.plan_warning ? C_AMBER : C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* 列 2：当前节点 */
    draw_text(dc, L"当前节点", mkrect(c2x, card.top + S(14), c2x + col2W - S(12), card.top + S(32)),
              g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wchar_t wnode[MAX_NAME_LEN * 2] = L"—";
    if (g_ui.current_node[0]) utf8_to_wide(g_ui.current_node, wnode, MAX_NAME_LEN * 2);
    draw_text(dc, wnode, mkrect(c2x, card.top + S(34), c2x + col2W - S(16), card.top + S(68)),
              g_f_node, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    wchar_t sub2[180];
    COLORREF sub2c = C_TEXT2;
    if (g_ui.current_speed > 0.0) {
        wchar_t sp[48];
        format_speed(g_ui.current_speed, sp, 48);
        swprintf(sub2, 180, L"实测带宽：%ls", sp);
        sub2c = C_GREEN_DARK;
    } else if (!g_ui.connected) {
        wcscpy(sub2, L"—");
    } else if (g_ui.round_active) {
        wcscpy(sub2, L"正在测速，请稍候…");
    } else if (g_ui.current_node[0]) {
        wcscpy(sub2, L"等待下一轮测速");
    } else {
        wcscpy(sub2, L"—");
    }
    draw_text(dc, sub2, mkrect(c2x, card.top + S(70), c2x + col2W - S(16), card.top + S(90)),
              g_f_small, sub2c, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* 列 3：下次测速 */
    draw_text(dc, L"下次测速", mkrect(c3x, card.top + S(14), innerR, card.top + S(32)),
              g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wchar_t big[64] = L"--:--";
    wchar_t sub3[160] = L"";
    wchar_t size_str[32];
    format_size_kb(g_cfg.test_size_kb, size_str, 32);
    COLORREF bigc = C_TEXT;
    uint64_t now = now_ms();
    if (!g_ui.connected) {
        wcscpy(big, L"--:--");
        wcscpy(sub3, L"连接后自动开始");
    } else if (g_ui.round_active) {
        wcscpy(big, L"测速中");
        bigc = C_ACCENT;
        if (g_ui.tested_count > 0) swprintf(sub3, 160, L"第 %d 轮 · %d/%d", g_ui.round_seq, g_ui.done_count, g_ui.tested_count);
        else swprintf(sub3, 160, L"第 %d 轮 · 延迟预检", g_ui.round_seq);
    } else if (g_ui.paused) {
        wcscpy(big, L"已暂停");
        bigc = C_AMBER;
        wcscpy(sub3, L"点击「继续自动测速」恢复");
    } else if (g_ui.next_round_tick > now) {
        uint64_t rem = (g_ui.next_round_tick - now + 999ULL) / 1000ULL;
        format_clock_w(rem, big, 64);
        swprintf(sub3, 160, L"每 %d 秒 · 每次 %ls", g_cfg.interval_sec, size_str);
    } else {
        wcscpy(big, L"00:00");
        wcscpy(sub3, L"即将开始下一轮");
    }
    draw_text(dc, big, mkrect(c3x, card.top + S(31), innerR, card.top + S(69)),
              g_f_big, bigc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    draw_text(dc, sub3, mkrect(c3x, card.top + S(70), innerR, card.top + S(90)),
              g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    /* 底部状态条 */
    RECT strip = mkrect(card.left + S(16), card.top + S(110), card.right - S(16), card.top + S(144));
    fill_round(dc, strip, S(8), C_STRIP_BG, C_STRIP_BORDER, 1);

    COLORREF dotc = C_GREEN;
    if (g_ui.phase == PHASE_ERROR) dotc = C_RED;
    else if (g_ui.phase == PHASE_PAUSED) dotc = C_AMBER;
    else if (!g_ui.connected) dotc = C_RED;
    else if (g_ui.phase == PHASE_LATENCY || g_ui.phase == PHASE_SPEEDTEST ||
             g_ui.phase == PHASE_SWITCHING || g_ui.phase == PHASE_CONNECTING) dotc = C_ACCENT;
    HBRUSH dotb = CreateSolidBrush(dotc);
    HGDIOBJ oldb = SelectObject(dc, dotb);
    HGDIOBJ oldp = SelectObject(dc, GetStockObject(NULL_PEN));
    int dr = S(4);
    int dx = strip.left + S(12), dy = (strip.top + strip.bottom) / 2;
    Ellipse(dc, dx, dy - dr, dx + dr * 2, dy + dr);
    SelectObject(dc, oldb);
    SelectObject(dc, oldp);
    DeleteObject(dotb);

    int has_prog = (g_ui.round_active && g_ui.tested_count > 0);
    int right_reserve = has_prog ? S(142) : S(12);
    wchar_t wphase[360] = L"准备就绪";
    if (g_ui.phase_text[0]) utf8_to_wide(g_ui.phase_text, wphase, 360);
    draw_text(dc, wphase, mkrect(dx + S(14), strip.top, strip.right - right_reserve, strip.bottom),
              g_f_small, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (has_prog) {
        int barW = S(104), barH = S(6);
        int bx = strip.right - S(12) - barW;
        int by2 = dy - barH / 2;
        RECT bar = mkrect(bx, by2, bx + barW, by2 + barH);
        fill_round(dc, bar, barH / 2, RGB(226, 232, 240), RGB(226, 232, 240), 0);
        int done = g_ui.done_count;
        if (done > g_ui.tested_count) done = g_ui.tested_count;
        if (done < 0) done = 0;
        int fillW = (int)((long long)barW * done / (g_ui.tested_count > 0 ? g_ui.tested_count : 1));
        if (fillW > 0) {
            RECT bar2 = mkrect(bx, by2, bx + fillW, by2 + barH);
            fill_round(dc, bar2, barH / 2, C_ACCENT, C_ACCENT, 0);
        }
    }
}

static void paint_settings_card(HDC dc) {
    RECT card = g_lay.settings;
    fill_round(dc, card, S(14), C_CARD, C_BORDER, 1);

    draw_text(dc, L"测速间隔", g_lay.lblInterval, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(dc, L"秒", g_lay.lblSec, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(dc, L"候选数", g_lay.lblCand, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(dc, L"个", g_lay.lblCandUnit, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(dc, L"单次测速大小", g_lay.lblSize, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    draw_text(dc, L"测速地址", g_lay.lblUrl, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (g_save_note_until && GetTickCount64() < g_save_note_until) {
        draw_text(dc, L"✓ 设置已保存并立即生效", g_lay.hint, g_f_small_bold, C_GREEN_DARK,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        wchar_t size_str[32], hint[360];
        format_size_kb(g_cfg.test_size_kb, size_str, 32);
        swprintf(hint, 360, L"每 %d 秒一轮 · 延迟前 %d 个节点测带宽%ls · 每个 %ls · 保存后生效",
                 g_cfg.interval_sec, g_cfg.candidate_count,
                 g_cfg.include_current ? L"（含当前节点）" : L"", size_str);
        draw_text(dc, hint, g_lay.hint, g_f_small, C_TEXT2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

static void paint_list_card(HDC dc) {
    RECT card = g_lay.list;
    fill_round(dc, card, S(14), C_CARD, C_BORDER, 1);
    draw_text(dc, L"节点测速", mkrect(card.left + S(20), card.top + S(7), card.left + S(180), card.top + S(35)),
              g_f_h2, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wchar_t size_str[32], info[200];
    format_size_kb(g_cfg.test_size_kb, size_str, 32);
    if (g_ui.node_count > 0) {
        if (g_ui.tested_count > 0) {
            swprintf(info, 200, L"共 %d 个节点 · 本轮测速 %d 个 · 每个 %ls", g_ui.node_count, g_ui.tested_count, size_str);
        } else {
            swprintf(info, 200, L"共 %d 个节点 · 延迟前 %d 个测带宽 · 每个 %ls", g_ui.node_count, g_cfg.candidate_count, size_str);
        }
    } else {
        swprintf(info, 200, L"延迟前 %d 个节点测带宽 · 每个 %ls", g_cfg.candidate_count, size_str);
    }
    draw_text(dc, info, mkrect(card.left + S(150), card.top + S(7), card.right - S(20), card.top + S(35)),
              g_f_small, C_TEXT2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void paint_action_row(HDC dc, int W, int H) {
    (void)H;
    wchar_t ver[160];
    if (g_cfg.minimize_to_tray) {
        swprintf(ver, 160, L"v%ls · 关闭窗口后驻留系统托盘，后台持续自动测速", APP_VERSION);
    } else {
        swprintf(ver, 160, L"v%ls · 关闭窗口将退出程序", APP_VERSION);
    }
    draw_text(dc, ver, mkrect(g_lay.btnLog.right + S(12), g_lay.btnTest.top, W - S(24), g_lay.btnTest.bottom),
              g_f_small, C_TEXT3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

static void paint_window(HDC target, int W, int H) {
    HDC mem = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, W, H);
    HGDIOBJ oldbmp = SelectObject(mem, bmp);

    RECT full = mkrect(0, 0, W, H);
    fill_rect(mem, &full, C_BG);
    paint_header(mem, W);
    paint_status_card(mem);
    paint_settings_card(mem);
    paint_list_card(mem);
    paint_action_row(mem, W, H);

    BitBlt(target, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldbmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

static void draw_owner_button(const DRAWITEMSTRUCT *dis) {
    RECT rc = dis->rcItem;
    HDC dc = dis->hDC;
    int id = (int)dis->CtlID;
    int disabled = (dis->itemState & ODS_DISABLED) != 0;
    int pressed = (dis->itemState & ODS_SELECTED) != 0;
    int hover = (g_hover_btn == dis->hwndItem) && !disabled;

    COLORREF outer = (id == ID_BTN_SAVE) ? C_CARD : C_BG;
    fill_rect(dc, &rc, outer);

    COLORREF fill, border, text;
    int bw = 1;
    if (id == ID_BTN_TEST) {
        if (disabled) {
            fill = C_DISABLED_BG; border = C_DISABLED_BG; text = C_DISABLED_FG; bw = 0;
        } else {
            fill = pressed ? C_ACCENT_DARKER : (hover ? C_ACCENT_DARK : C_ACCENT);
            border = fill;
            text = RGB(255, 255, 255);
            bw = 0;
        }
    } else if (id == ID_BTN_PAUSE && g_ui.paused && !disabled) {
        fill = pressed ? RGB(219, 234, 254) : (hover ? RGB(239, 246, 255) : C_ACCENT_LIGHT);
        border = RGB(191, 211, 255);
        text = C_ACCENT_DARK;
    } else if (disabled) {
        fill = C_DISABLED_BG; border = C_DISABLED_BG; text = C_DISABLED_FG; bw = 0;
    } else {
        fill = pressed ? RGB(241, 245, 249) : (hover ? RGB(248, 250, 252) : C_CARD);
        border = hover ? RGB(184, 192, 204) : RGB(208, 213, 221);
        text = RGB(52, 64, 84);
    }
    fill_round(dc, rc, S(9), fill, border, bw);

    wchar_t label[64] = L"";
    GetWindowTextW(dis->hwndItem, label, 64);
    HFONT f = (id == ID_BTN_TEST || id == ID_BTN_PAUSE) ? g_f_bold : g_f_body;
    draw_text(dc, label, rc, f, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

/* ---------------- 节点列表 ---------------- */

static void rebuild_list(void) {
    if (!g_list) return;
    int n = g_ui.node_count;
    if (n < 0) n = 0;
    if (n > MAX_NODES) n = MAX_NODES;

    SendMessageW(g_list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_list);
    for (int i = 0; i < n; i++) {
        const NodeResult *r = &g_ui.nodes[i];
        wchar_t wname[MAX_NAME_LEN * 2];
        utf8_to_wide(r->name, wname, MAX_NAME_LEN * 2);
        wchar_t wrank[16], wlat[32], wspd[32], wstat[64];
        swprintf(wrank, 16, L"%d", i + 1);
        if (r->latency_ms > 0) swprintf(wlat, 32, L"%d ms", r->latency_ms);
        else wcscpy(wlat, L"—");
        if (r->speed_mbps > 0.0) format_speed(r->speed_mbps, wspd, 32);
        else wcscpy(wspd, L"—");

        int is_cur = (strcmp(r->name, g_ui.current_node) == 0);
        if (r->status == NODE_FASTEST) wcscpy(wstat, L"★ 已切换");
        else if (r->status == NODE_OK) wcscpy(wstat, is_cur ? L"● 当前" : L"可用");
        else if (r->status == NODE_TESTING) wcscpy(wstat, L"测速中…");
        else if (r->status == NODE_QUEUED) wcscpy(wstat, L"待测速");
        else if (r->status == NODE_PENDING) wcscpy(wstat, L"等待中");
        else if (r->status == NODE_SKIPPED) utf8_to_wide(r->note[0] ? r->note : "候选外", wstat, 64);
        else if (r->status == NODE_FAILED) utf8_to_wide(r->note[0] ? r->note : "不可用", wstat, 64);
        else wcscpy(wstat, L"—");

        LVITEMW it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = i;
        it.pszText = wrank;
        it.lParam = (LPARAM)i;
        ListView_InsertItem(g_list, &it);
        ListView_SetItemText(g_list, i, 1, wname);
        ListView_SetItemText(g_list, i, 2, wlat);
        ListView_SetItemText(g_list, i, 3, wspd);
        ListView_SetItemText(g_list, i, 4, wstat);
    }
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageW(g_list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_list, NULL, TRUE);

    if (n == 0) {
        const wchar_t *msg;
        if (!g_ui.connected) msg = L"正在等待连接 Clash…";
        else if (g_ui.round_active) msg = L"正在测速，请稍候…";
        else msg = L"尚无测速结果，点击下方「立即测速并切换」开始";
        SetWindowTextW(g_hint_empty, msg);
        ShowWindow(g_hint_empty, SW_SHOW);
        SetWindowPos(g_hint_empty, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        ShowWindow(g_hint_empty, SW_HIDE);
    }
}

static LRESULT handle_list_custom_draw(LPARAM lp) {
    NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lp;
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
    if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int row = (int)cd->nmcd.dwItemSpec;
        if (row < 0 || row >= g_ui.node_count) return CDRF_DODEFAULT;
        const NodeResult *r = &g_ui.nodes[row];
        int is_fast = (r->status == NODE_FASTEST);
        int is_cur = (strcmp(r->name, g_ui.current_node) == 0);
        COLORREF bg = C_CARD, fg = C_TEXT;
        if (is_fast) bg = C_GREEN_BG;
        else if (is_cur && r->status != NODE_FAILED && r->status != NODE_SKIPPED) bg = RGB(239, 246, 255);

        int sub = cd->iSubItem;
        if (sub == 4) {
            if (is_fast) fg = C_GREEN_DARK;
            else if (r->status == NODE_OK) fg = is_cur ? C_ACCENT_DARK : C_GREEN_DARK;
            else if (r->status == NODE_TESTING) fg = C_ACCENT;
            else if (r->status == NODE_SKIPPED) fg = C_TEXT3;
            else if (r->status == NODE_FAILED) fg = C_AMBER;
            else fg = C_TEXT2;
        } else if (sub == 3) {
            if (r->speed_mbps > 0.0) fg = is_fast ? C_GREEN_DARK : C_TEXT;
            else fg = C_TEXT3;
        } else if (sub == 2) {
            fg = (r->latency_ms > 0) ? C_TEXT2 : C_TEXT3;
        } else if (sub == 0) {
            fg = is_fast ? C_GREEN_DARK : C_TEXT2;
        } else {
            fg = C_TEXT;
        }
        cd->clrText = fg;
        cd->clrTextBk = bg;
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

/* ---------------- 托盘与状态同步 ---------------- */

static void show_balloon(const wchar_t *title, const wchar_t *text) {
    if (!g_tray_added) return;
    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags = NIF_INFO;
    wcsncpy(nid.szInfoTitle, title, 63);
    nid.szInfoTitle[63] = L'\0';
    wcsncpy(nid.szInfo, text, 255);
    nid.szInfo[255] = L'\0';
    nid.dwInfoFlags = NIIF_INFO;
    nid.uTimeout = 5000;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void add_tray_icon(void) {
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = g_icon_small ? g_icon_small : g_icon_big;
    wcsncpy(g_nid.szTip, APP_NAME, 127);
    g_nid.szTip[127] = L'\0';
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) {
        g_tray_added = 1;
    }
}

static void remove_tray_icon(void) {
    if (g_tray_added) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_tray_added = 0;
    }
}

static void update_tray_status(void) {
    if (!g_tray_added) return;
    uint64_t now = now_ms();
    if (now - g_last_tray_tip < 2500) return;
    g_last_tray_tip = now;

    char tip[512];
    if (!g_ui.connected) {
        snprintf(tip, sizeof(tip), "Clash 自动测速切换\n未连接 Clash，正在重试");
    } else if (g_ui.fastest[0] && g_ui.fastest_speed > 0.0) {
        char sp[64];
        if (g_ui.fastest_speed >= 100.0) snprintf(sp, sizeof(sp), "%.1f Mbps", g_ui.fastest_speed);
        else snprintf(sp, sizeof(sp), "%.2f Mbps", g_ui.fastest_speed);
        snprintf(tip, sizeof(tip), "Clash 自动测速切换\n当前节点：%s\n实测带宽：%s%s",
                 g_ui.current_node[0] ? g_ui.current_node : g_ui.fastest, sp, g_ui.paused ? "\n已暂停" : "");
    } else if (g_ui.current_node[0]) {
        snprintf(tip, sizeof(tip), "Clash 自动测速切换\n当前节点：%s%s", g_ui.current_node,
                 g_ui.paused ? "\n已暂停" : "\n等待测速");
    } else {
        snprintf(tip, sizeof(tip), "Clash 自动测速切换\n已连接，正在识别节点");
    }
    if (strcmp(tip, g_last_tray_tip_text) == 0) return;
    str_copy(g_last_tray_tip_text, sizeof(g_last_tray_tip_text), tip);

    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags = NIF_TIP;
    utf8_to_wide(tip, nid.szTip, 128);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void maybe_show_balloon(void) {
    if (!g_tray_added || IsWindowVisible(g_hwnd)) return;
    if (g_ui.round_active || !g_ui.fastest[0] || g_ui.fastest_speed <= 0.0) return;
    if (g_ui.round_seq == (int)g_last_balloon_seq) return;
    g_last_balloon_seq = (uint64_t)g_ui.round_seq;
    if (g_ui.profile[0] && strcmp(g_ui.profile, g_last_balloon_profile) == 0) return;
    str_copy(g_last_balloon_profile, sizeof(g_last_balloon_profile), g_ui.profile);

    wchar_t wnode[MAX_NAME_LEN * 2], wsp[48], info[320];
    utf8_to_wide(g_ui.fastest, wnode, MAX_NAME_LEN * 2);
    format_speed(g_ui.fastest_speed, wsp, 48);
    swprintf(info, 320, L"最快节点：%ls\n实测带宽：%ls", wnode, wsp);
    show_balloon(L"已自动切换到最快节点", info);
}

static void refresh_from_engine(void) {
    engine_copy_state(&g_ui);
    if (g_ui.ui_version != g_last_ui_version) {
        rebuild_list();
        g_last_ui_version = g_ui.ui_version;
    }
    if ((int)g_ui.paused != g_prev_paused) {
        g_prev_paused = (int)g_ui.paused;
        SetWindowTextW(g_btn_pause, g_ui.paused ? L"继续自动测速" : L"暂停自动测速");
        InvalidateRect(g_btn_pause, NULL, TRUE);
    }
    if ((int)g_ui.round_active != g_prev_active) {
        g_prev_active = (int)g_ui.round_active;
        EnableWindow(g_btn_test, !g_ui.round_active);
        SetWindowTextW(g_btn_test, g_ui.round_active ? L"正在测速…" : L"立即测速并切换");
        InvalidateRect(g_btn_test, NULL, TRUE);
    }
    if (g_save_note_until && GetTickCount64() >= g_save_note_until) {
        g_save_note_until = 0;
    }
    update_tray_status();
    maybe_show_balloon();
    if (IsWindowVisible(g_hwnd)) {
        InvalidateRect(g_hwnd, NULL, FALSE);
    }
}

/* ---------------- 窗口操作 ---------------- */

static void show_main_window(void) {
    if (!g_hwnd) return;
    ShowWindow(g_hwnd, SW_SHOW);
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

static void hide_to_tray(void) {
    if (!g_hwnd) return;
    ShowWindow(g_hwnd, SW_HIDE);
    if (!g_minimize_balloon_shown) {
        g_minimize_balloon_shown = 1;
        show_balloon(L"仍在后台运行", L"自动测速与切换会继续在后台运行，双击托盘图标可重新打开窗口。");
    }
}

static void show_tray_menu(void) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING, ID_TRAY_SHOW, L"显示主窗口");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_TRAY_TEST, L"立即测速并切换");
    AppendMenuW(m, MF_STRING, ID_TRAY_PAUSE, g_ui.paused ? L"继续自动测速" : L"暂停自动测速");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_TRAY_EXIT, L"退出");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, g_hwnd, NULL);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static void save_settings_from_ui(void) {
    wchar_t buf[64];
    GetWindowTextW(g_edit_interval, buf, 64);
    int interval = _wtoi(buf);
    if (interval < 5 || interval > 86400) {
        MessageBoxW(g_hwnd, L"测速间隔请输入 5 – 86400 之间的整数（秒）。", APP_NAME, MB_OK | MB_ICONWARNING);
        SetFocus(g_edit_interval);
        SendMessageW(g_edit_interval, EM_SETSEL, 0, -1);
        return;
    }
    GetWindowTextW(g_edit_candidates, buf, 64);
    int candidates = _wtoi(buf);
    if (candidates < 1 || candidates > MAX_NODES) {
        MessageBoxW(g_hwnd, L"测速候选数请输入 1 – 512 之间的整数。\n\n程序会先做延迟预检，只对延迟最短的前 N 个节点实际测带宽。",
                    APP_NAME, MB_OK | MB_ICONWARNING);
        SetFocus(g_edit_candidates);
        SendMessageW(g_edit_candidates, EM_SETSEL, 0, -1);
        return;
    }
    GetWindowTextW(g_edit_size, buf, 64);
    int size_val = _wtoi(buf);
    int unit = (int)SendMessageW(g_combo_unit, CB_GETCURSEL, 0, 0);
    if (unit != 1) unit = 0;
    int size_kb = (unit == 1) ? size_val * 1024 : size_val;
    if (size_val <= 0 || size_kb < 64 || size_kb > 51200) {
        MessageBoxW(g_hwnd, L"单次测速大小请输入 64 KB – 51200 KB（50 MB）之间的整数。", APP_NAME, MB_OK | MB_ICONWARNING);
        SetFocus(g_edit_size);
        SendMessageW(g_edit_size, EM_SETSEL, 0, -1);
        return;
    }
    wchar_t wurl[MAX_URL_LEN + 8];
    GetWindowTextW(g_edit_url, wurl, MAX_URL_LEN + 8);
    char url[512];
    wide_to_utf8(wurl, url, sizeof(url));
    str_trim(url);
    if (!(strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0) || strlen(url) < 12) {
        MessageBoxW(g_hwnd, L"测速地址需要以 http:// 或 https:// 开头，例如：\nhttps://speed.cloudflare.com/__down?bytes={bytes}",
                    APP_NAME, MB_OK | MB_ICONWARNING);
        SetFocus(g_edit_url);
        SendMessageW(g_edit_url, EM_SETSEL, 0, -1);
        return;
    }
    Config nc = g_cfg;
    nc.interval_sec = interval;
    nc.candidate_count = candidates;
    nc.test_size_kb = size_kb;
    str_copy(nc.test_url, sizeof(nc.test_url), url);
    config_clamp(&nc);
    if (config_save(&nc, g_config_path) != 0) {
        MessageBoxW(g_hwnd, L"写入配置文件失败，请检查程序目录是否可写，或查看日志。", APP_NAME, MB_OK | MB_ICONERROR);
        return;
    }
    g_cfg = nc;
    engine_update_config(&g_cfg);
    g_save_note_until = GetTickCount64() + 1800;
    app_log("界面保存设置：间隔 %d 秒，候选数 %d，单次 %d KB，测速地址 %s",
            g_cfg.interval_sec, g_cfg.candidate_count, g_cfg.test_size_kb, g_cfg.test_url);
    InvalidateRect(g_hwnd, &g_lay.settings, FALSE);
}

static void open_log_file(void) {
    const wchar_t *p = app_log_path();
    if (!p || !*p) return;
    if (!file_exists_w(p)) {
        app_log("用户打开日志");
    }
    HINSTANCE r = ShellExecuteW(g_hwnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) {
        MessageBoxW(g_hwnd, L"无法打开日志文件（可能没有默认的文本编辑器）。", APP_NAME, MB_OK | MB_ICONWARNING);
    }
}

/* ---------------- 窗口过程 ---------------- */

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) {
                if (g_cfg.minimize_to_tray) hide_to_tray();
            } else {
                layout_ui();
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lp;
            mmi->ptMinTrackSize.x = S(860);
            mmi->ptMinTrackSize.y = S(680);
            return 0;
        }

        case WM_DPICHANGED: {
            UINT nd = HIWORD(wp);
            if (nd >= 72 && nd <= 480) g_dpi = (int)nd;
            RECT *pr = (RECT *)lp;
            SetWindowPos(hwnd, NULL, pr->left, pr->top, pr->right - pr->left, pr->bottom - pr->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            create_fonts();
            apply_control_fonts();
            layout_ui();
            rebuild_list();
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            if (rc.right > 0 && rc.bottom > 0) {
                paint_window(dc, rc.right, rc.bottom);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DRAWITEM:
            draw_owner_button((const DRAWITEMSTRUCT *)lp);
            return TRUE;

        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)wp;
            SetTextColor(dc, C_TEXT2);
            SetBkColor(dc, C_CARD);
            return (LRESULT)g_br_white;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = (HDC)wp;
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, C_CARD);
            return (LRESULT)g_br_white;
        }

        case WM_NOTIFY: {
            NMHDR *nh = (NMHDR *)lp;
            if (nh->hwndFrom == g_list && nh->code == NM_CUSTOMDRAW) {
                return handle_list_custom_draw(lp);
            }
            break;
        }

        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == ID_BTN_TEST || id == ID_TRAY_TEST) {
                engine_trigger_round();
                app_log("用户触发立即测速");
            } else if (id == ID_BTN_PAUSE || id == ID_TRAY_PAUSE) {
                engine_toggle_pause();
                app_log("用户切换暂停状态");
            } else if (id == ID_BTN_LOG) {
                open_log_file();
            } else if (id == ID_BTN_SAVE) {
                save_settings_from_ui();
            } else if (id == ID_TRAY_SHOW) {
                show_main_window();
            } else if (id == ID_TRAY_EXIT) {
                g_quitting = 1;
                DestroyWindow(hwnd);
            }
            (void)code;
            return 0;
        }

        case WM_TIMER:
            if (wp == TIMER_UI) {
                refresh_from_engine();
            }
            return 0;

        case WM_APP_STATE_UPDATE:
            refresh_from_engine();
            return 0;

        case WM_APP_TRAY: {
            UINT ev = (UINT)lp;
            if (ev == WM_LBUTTONDBLCLK || ev == WM_LBUTTONUP) {
                show_main_window();
            } else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                show_tray_menu();
            }
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wp & 0xFFF0) == SC_MINIMIZE && g_cfg.minimize_to_tray) {
                hide_to_tray();
                return 0;
            }
            break;

        case WM_CLOSE:
            if (g_cfg.minimize_to_tray && !g_quitting) {
                hide_to_tray();
                return 0;
            }
            g_quitting = 1;
            DestroyWindow(hwnd);
            return 0;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wp) {
                g_quitting = 1;
                DestroyWindow(hwnd);
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI);
            engine_shutdown();
            remove_tray_icon();
            if (g_br_white) { DeleteObject(g_br_white); g_br_white = NULL; }
            destroy_fonts();
            if (g_list_imagelist) { ImageList_Destroy(g_list_imagelist); g_list_imagelist = NULL; }
            if (g_icon_big) { DestroyIcon(g_icon_big); g_icon_big = NULL; }
            if (g_icon_small) { DestroyIcon(g_icon_small); g_icon_small = NULL; }
            PostQuitMessage(0);
            return 0;

        default:
            if (g_wm_taskbar_created && msg == g_wm_taskbar_created) {
                g_tray_added = 0;
                add_tray_icon();
                return 0;
            }
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------------- 无界面单次模式 ---------------- */

static int run_once_mode(void) {
    Config cfg;
    config_load(&cfg, g_config_path);
    app_log("以 --once 单次模式运行：间隔 %d 秒，候选数 %d，单次 %d KB，控制接口 %s",
            cfg.interval_sec, cfg.candidate_count, cfg.test_size_kb, cfg.controller);
    if (engine_start(NULL, &cfg, g_config_path, 1) != 0) {
        app_log("--once 启动工作线程失败");
        return 3;
    }
    AppState *st = (AppState *)malloc(sizeof(AppState));
    if (!st) { engine_shutdown(); return 3; }
    uint64_t start = now_ms();
    int connected_seen = 0;
    for (;;) {
        engine_copy_state(st);
        if (st->connected) connected_seen = 1;
        if (st->last_round_end != 0 && !st->round_active) break;
        if (st->connected && st->round_seq == 0 && st->phase == PHASE_ERROR) break;
        if (!connected_seen && now_ms() - start > 20000ULL) break;
        if (now_ms() - start > 300000ULL) break;
        Sleep(100);
    }
    engine_copy_state(st);
    int ok = (st->fastest[0] != '\0');
    if (ok) {
        app_log("--once 完成：配置「%s」，策略组「%s」，最快节点「%s」（%.2f Mbps），当前节点「%s」",
                st->profile, st->group, st->fastest, st->fastest_speed, st->current_node);
    } else {
        app_log("--once 未选出可用节点：%s", st->error[0] ? st->error : "未知错误");
    }
    engine_shutdown();
    free(st);
    return ok ? 0 : 2;
}

/* ---------------- 入口 ---------------- */

static int parse_args_and_run_once(int argc, wchar_t **argv, wchar_t *override_path, size_t cap,
                                   int *out_once, int *out_minimized) {
    *out_once = 0;
    *out_minimized = 0;
    override_path[0] = L'\0';
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--once") == 0) *out_once = 1;
        else if (wcscmp(argv[i], L"--minimized") == 0 || wcscmp(argv[i], L"--tray") == 0) *out_minimized = 1;
        else if (wcscmp(argv[i], L"--config") == 0 && i + 1 < argc) {
            wcsncpy(override_path, argv[++i], cap - 1);
            override_path[cap - 1] = L'\0';
        } else if (wcsncmp(argv[i], L"--config=", 9) == 0) {
            wcsncpy(override_path, argv[i] + 9, cap - 1);
            override_path[cap - 1] = L'\0';
        }
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmdLine, int nShow) {
    (void)hPrev; (void)cmdLine; (void)nShow;
    g_inst = hInst;

    /* DPI 感知（清单中已声明，此处作为旧系统的兜底） */
    {
        typedef BOOL (WINAPI *SetDpiCtxFn)(HANDLE);
        HMODULE user = GetModuleHandleW(L"user32.dll");
        SetDpiCtxFn fn = user ? (SetDpiCtxFn)(void *)GetProcAddress(user, "SetProcessDpiAwarenessContext") : NULL;
        if (!fn || !fn((HANDLE)(INT_PTR)-4)) {
            SetProcessDPIAware();
        }
        HDC sdc = GetDC(NULL);
        if (sdc) {
            int d = GetDeviceCaps(sdc, LOGPIXELSX);
            if (d >= 72 && d <= 480) g_dpi = d;
            ReleaseDC(NULL, sdc);
        }
    }

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t override_path[MAX_PATH * 2] = L"";
    int once_mode = 0, minimized = 0;
    if (argv) {
        parse_args_and_run_once(argc, argv, override_path, sizeof(override_path) / sizeof(wchar_t), &once_mode, &minimized);
        LocalFree(argv);
    }
    g_start_minimized = minimized;

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\ClashAutoSwitch_SingleInstance_v1");
    int already = (GetLastError() == ERROR_ALREADY_EXISTS);
    if (already) {
        if (!once_mode) {
            HWND existing = FindWindowW(CLASS_NAME, NULL);
            if (existing) {
                ShowWindow(existing, SW_SHOW);
                if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
            }
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    init_config_and_log(override_path);

    if (once_mode) {
        int rc = run_once_mode();
        if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
        return rc;
    }

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
    InitCommonControlsEx(&icc);

    g_icon_big = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, S(48), S(48), LR_DEFAULTCOLOR);
    g_icon_small = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!g_icon_big) g_icon_big = LoadIconW(NULL, IDI_APPLICATION);
    if (!g_icon_small) g_icon_small = g_icon_big;

    g_wm_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = g_icon_big;
    wc.hIconSm = g_icon_small;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&wc)) {
        if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
        return 1;
    }

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    DWORD exstyle = WS_EX_APPWINDOW;
    RECT wr = mkrect(0, 0, S(984), S(804));
    AdjustWindowRectEx(&wr, style, FALSE, exstyle);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int wx = work.left + ((work.right - work.left) - ww) / 2;
    int wy = work.top + ((work.bottom - work.top) - wh) / 2;
    if (wx < work.left) wx = work.left;
    if (wy < work.top) wy = work.top;

    g_hwnd = CreateWindowExW(exstyle, CLASS_NAME, APP_NAME, style, wx, wy, ww, wh, NULL, NULL, hInst, NULL);
    if (!g_hwnd) {
        if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
        return 1;
    }

    memset(&g_ui, 0, sizeof(g_ui));
    create_controls(g_hwnd);
    layout_ui();
    add_tray_icon();

    if (engine_start(g_hwnd, &g_cfg, g_config_path, 0) != 0) {
        MessageBoxW(g_hwnd, L"启动后台测速线程失败。", APP_NAME, MB_OK | MB_ICONERROR);
    }
    SetTimer(g_hwnd, TIMER_UI, 250, NULL);

    if (!g_start_minimized) {
        ShowWindow(g_hwnd, SW_SHOW);
        UpdateWindow(g_hwnd);
    } else {
        g_minimize_balloon_shown = 1;
        show_balloon(L"已在后台运行", L"自动测速与切换已开始，双击托盘图标可打开主窗口。");
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return (int)msg.wParam;
}
