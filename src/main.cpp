// Open Agent Call: a small launcher that opens a Claude chat and starts a voice call.
// Plain Win32, no libraries. Reads local files only; makes no network requests.
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uiautomation.h>
#include <algorithm>
#include <string>
#include <vector>
#include "locales/strings.h"

using std::wstring;

static const wchar_t* kClass = L"OpenAgentCall";
enum { WM_TRAY = WM_APP + 1, WM_SHOW_LAUNCHER, WM_CHATS_FOUND, WM_CALL_FAILED };
enum { ID_OPEN = 1, ID_QUIT };

struct Item {
    wstring id, title, folder;
    long long time = 0;  // Unix ms; 0 = unknown
    bool code = false;   // Code session, else a regular chat
    bool browse = false; // the row that opens Claude's own chat list
    wstring link;        // set for the rows that are not a saved chat
};

struct Theme {
    COLORREF bg, text, strong, muted, sel, accent, border;
};
static const Theme kDark = {RGB(38, 38, 36), RGB(214, 212, 203), RGB(240, 238, 230),
                            RGB(160, 158, 149), RGB(53, 53, 50), RGB(192, 122, 96), RGB(62, 62, 58)};
static const Theme kLight = {RGB(250, 249, 245), RGB(74, 73, 68), RGB(43, 42, 39),
                             RGB(110, 108, 100), RGB(236, 234, 227), RGB(169, 88, 61), RGB(218, 216, 208)};

static HWND g_wnd, g_edit;
static WNDPROC g_editProc;
static Theme g_theme = kDark;
static HBRUSH g_bg;
static HFONT g_font, g_small, g_icons;
static UINT g_dpi = 96, g_taskbarMsg;
static std::vector<Item> g_items, g_view;
static int g_sel, g_top, g_filter; // filter: 0 all, 1 code, 2 chat
static bool g_ready;
static POINT g_mouse; // where the mouse last was on the screen
static wstring g_dir, g_hotkeyText;
static const Strings* g_t = kLanguages[0];
static volatile LONG g_job; // only the newest background job may act

static const wchar_t *kNewChat = L"new-chat", *kNewCode = L"new-code"; // ids of the "new" rows
static const int kWidth = 480, kPad = 8, kSearch = 44, kRow = 36, kFoot = 32, kMaxRows = 10;
static int px(int v) { return MulDiv(v, g_dpi, 96); }

// ---------- chat list ----------

static bool validId(const wstring& s) { // ids go into a link, so allow nothing else
    if (s.size() < 8 || s.size() > 64) return false;
    for (wchar_t c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-' || c == '_')) return false;
    return true;
}

static std::string readFile(const wstring& path) {
    std::string out;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    DWORD size = GetFileSize(f, nullptr), got = 0;
    if (size != INVALID_FILE_SIZE && size < 32u << 20) {
        out.resize(size);
        if (!ReadFile(f, &out[0], size, &got, nullptr)) got = 0;
        out.resize(got);
    }
    CloseHandle(f);
    return out;
}

static wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string narrow(const wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string o(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &o[0], n, nullptr, nullptr);
    return o;
}

static wstring unescape(const std::string& raw) { // the inside of a JSON string
    wstring in = widen(raw), out;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] != '\\' || i + 1 >= in.size()) { out += in[i]; continue; }
        wchar_t c = in[++i];
        if (c == 'u' && i + 4 < in.size()) {
            out += (wchar_t)wcstoul(in.substr(i + 1, 4).c_str(), nullptr, 16);
            i += 4;
        } else out += c == 'n' || c == 't' || c == 'r' ? L' ' : c;
    }
    return out;
}

// Reads only the top-level fields we need and skips everything nested.
static bool parseSession(const std::string& s, Item& it) {
    int depth = 0;
    bool archived = false;
    std::string key;
    auto str = [&](size_t& i) { // s[i] == '"'; leaves i on the closing quote
        size_t b = ++i;
        while (i < s.size() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
        return i <= s.size() ? s.substr(b, i - b) : std::string();
    };
    bool value = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"') {
            std::string v = str(i);
            if (depth != 1) continue;
            if (!value) key = v;
            else if (key == "sessionId") it.id = widen(v);
            else if (key == "title") it.title = unescape(v);
            else if (key == "cwd") it.folder = unescape(v);
        } else if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') depth--;
        else if (depth == 1 && c == ':') value = true;
        else if (depth == 1 && c == ',') value = false;
        else if (depth == 1 && value && key == "isArchived" && c == 't') archived = true;
        else if (depth == 1 && value && key == "lastActivityAt" && c >= '0' && c <= '9') {
            it.time = _strtoi64(s.c_str() + i, nullptr, 10);
            while (i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') i++;
        }
    }
    size_t cut = it.folder.find_last_of(L"\\/");
    if (cut != wstring::npos) it.folder.erase(0, cut + 1);
    if (it.title.empty()) it.title = g_t->untitled;
    it.code = true;
    return !archived && depth == 0 && validId(it.id);
}

// Expands one path with wildcards in any part, e.g. root\*\x\*\local_*.json
static void expand(const wstring& base, const wstring& rest, std::vector<wstring>& out) {
    size_t cut = rest.find(L'\\');
    wstring part = rest.substr(0, cut), next = cut == wstring::npos ? L"" : rest.substr(cut + 1);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((base + L"\\" + part).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        bool dir = fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if (fd.cFileName[0] == '.' || dir == next.empty()) continue;
        wstring p = base + L"\\" + fd.cFileName;
        if (next.empty()) out.push_back(p);
        else expand(p, next, out);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static wstring env(const wchar_t* name) {
    wchar_t b[MAX_PATH] = {0};
    GetEnvironmentVariableW(name, b, MAX_PATH);
    return b;
}

static wstring chatsPath() { return g_dir + L"\\chats.tsv"; }

static std::vector<Item> loadChats() { // id <tab> title, newest first
    std::vector<Item> v;
    wstring s = widen(readFile(chatsPath()));
    for (size_t i = 0; i < s.size();) {
        size_t e = s.find(L'\n', i);
        if (e == wstring::npos) e = s.size();
        size_t t = s.find(L'\t', i);
        Item it;
        if (t < e) {
            it.id = s.substr(i, t - i);
            it.title = s.substr(t + 1, e - t - 1);
            if (validId(it.id)) v.push_back(it);
        }
        i = e + 1;
    }
    return v;
}

static void saveChats(const std::vector<Item>& v) {
    wstring s;
    for (auto& i : v) s += i.id + L"\t" + i.title + L"\n";
    std::string o = narrow(s);
    wstring tmp = chatsPath() + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    bool ok = WriteFile(f, o.data(), (DWORD)o.size(), &n, nullptr) && n == o.size();
    CloseHandle(f);
    if (ok) MoveFileExW(tmp.c_str(), chatsPath().c_str(), MOVEFILE_REPLACE_EXISTING);
}

static void loadItems() {
    g_items.clear();
    std::vector<wstring> files;
    const wstring tail = L"claude-code-sessions\\*\\*\\local_*.json";
    expand(env(L"LOCALAPPDATA"), L"Claude-Data\\*\\" + tail, files);
    expand(env(L"APPDATA"), L"Claude\\" + tail, files);
    expand(env(L"LOCALAPPDATA"), L"Packages\\Claude_*\\LocalCache\\Roaming\\Claude\\" + tail, files);
    for (auto& f : files) {
        Item it;
        if (!parseSession(readFile(f), it)) continue;
        bool dup = false;
        for (auto& o : g_items) dup |= o.id == it.id;
        if (!dup) g_items.push_back(it);
    }
    std::stable_sort(g_items.begin(), g_items.end(), [](const Item& a, const Item& b) { return a.time > b.time; });
    for (auto& c : loadChats()) g_items.push_back(c);
}

// ---------- Claude window (UI Automation) ----------

// What Claude calls its call button, in each language of the app.
static const wchar_t* kCallNames[] = {
    L"Talk to Claude", L"Falar com o Claude", L"Hablar con Claude", L"Parler \u00e0 Claude",
    L"Mit Claude sprechen", L"Parla con Claude", L"Bicara dengan Claude", L"Claude \u3068\u8a71\u3059",
    L"Claude\uc640 \ub300\ud654\ud558\uae30", L"Claude \u0938\u0947 \u092c\u093e\u0924 \u0915\u0930\u0947\u0902",
    L"Use voice mode", L"Usar modo de voz", L"Usar el modo de voz", L"Utiliser le mode vocal",
    L"Sprachmodus verwenden", L"Avvia la modalit\u00e0 vocale", L"Gunakan mode suara",
    L"\u97f3\u58f0\u30e2\u30fc\u30c9\u3092\u4f7f\u7528", L"\uc74c\uc131 \ubaa8\ub4dc \uc2dc\uc791",
    L"\u0935\u0949\u0907\u0938 \u092e\u094b\u0921 \u0936\u0941\u0930\u0942 \u0915\u0930\u0947\u0902"};

template <class T> struct Com { // releases on scope exit
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
    explicit operator bool() const { return p; }
};

static BOOL CALLBACK findClaude(HWND h, LPARAM out) {
    wchar_t cls[32] = {0}, exe[MAX_PATH] = {0};
    if (!IsWindowVisible(h) || !GetClassNameW(h, cls, 32) || wcscmp(cls, L"Chrome_WidgetWin_1")) return TRUE;
    DWORD pid = 0, n = MAX_PATH;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return TRUE;
    QueryFullProcessImageNameW(p, 0, exe, &n);
    CloseHandle(p);
    const wchar_t* name = wcsrchr(exe, L'\\');
    if (name && !_wcsicmp(name + 1, L"claude.exe")) ((std::vector<HWND>*)out)->push_back(h);
    return TRUE;
}

static wstring prop(IUIAutomationElement* e, PROPERTYID id) {
    VARIANT v;
    VariantInit(&v);
    wstring s;
    if (SUCCEEDED(e->GetCurrentPropertyValue(id, &v)) && v.vt == VT_BSTR && v.bstrVal) s = v.bstrVal;
    VariantClear(&v);
    return s;
}

template <class F> static void each(IUIAutomation* a, IUIAutomationElement* root, long type, F f) {
    VARIANT v;
    v.vt = VT_I4;
    v.lVal = type;
    Com<IUIAutomationCondition> c;
    Com<IUIAutomationElementArray> r;
    int n = 0;
    if (FAILED(a->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &c)) || !c) return;
    if (FAILED(root->FindAll(TreeScope_Descendants, c.p, &r)) || !r) return;
    r->get_Length(&n);
    for (int i = 0; i < n; i++) {
        Com<IUIAutomationElement> e;
        if (SUCCEEDED(r->GetElement(i, &e)) && e && f(e.p)) return;
    }
}

struct Job {
    LONG no;
    wstring id;      // chat to call; empty = only collect regular chats
    int seconds;
    wstring link;    // set when Claude was closed: opened once more if Claude starts on another page
};

enum Press { NOT_HERE, NO_BUTTON, PRESSED };

static bool isPage(const wstring& url, const wstring& id) {
    const wstring site = L"https://claude.ai/";
    if (url.compare(0, site.size(), site)) return false;
    if (id == kNewChat) return url.compare(site.size(), 3, L"new") == 0;
    if (id == kNewCode) return url.compare(site.size(), 7, L"epitaxy") == 0 && url.find(L"local_") == wstring::npos;
    return url.find(id) != wstring::npos;
}

static Press pressCall(IUIAutomation* a, IUIAutomationElement* win, const wstring& id) {
    bool here = false, done = false; // never press the button of some other chat
    each(a, win, UIA_DocumentControlTypeId, [&](IUIAutomationElement* d) {
        return here = isPage(prop(d, UIA_ValueValuePropertyId), id);
    });
    if (!here) return NOT_HERE;
    each(a, win, UIA_ButtonControlTypeId, [&](IUIAutomationElement* b) {
        wstring name = prop(b, UIA_NamePropertyId);
        BOOL on = FALSE;
        b->get_CurrentIsEnabled(&on);
        for (auto k : kCallNames)
            if (on && name.compare(0, wcslen(k), k) == 0) {
                Com<IUIAutomationInvokePattern> p;
                b->GetCurrentPatternAs(UIA_InvokePatternId, __uuidof(IUIAutomationInvokePattern), (void**)&p);
                return done = p && SUCCEEDED(p->Invoke());
            }
        return false;
    });
    return done ? PRESSED : NO_BUTTON;
}

static void collectChats(IUIAutomation* a, IUIAutomationElement* win, std::vector<Item>& out) {
    each(a, win, UIA_HyperlinkControlTypeId, [&](IUIAutomationElement* l) {
        wstring url = prop(l, UIA_ValueValuePropertyId);
        size_t at = url.find(L"claude.ai/chat/");
        if (at == wstring::npos) return false;
        Item it;
        it.id = url.substr(at + 15, 36);
        it.title = prop(l, UIA_NamePropertyId);
        for (auto& c : it.title) if (c < 32) c = ' ';
        bool dup = it.title.empty() || it.id.size() != 36 || !validId(it.id);
        for (auto& o : out) dup |= o.id == it.id;
        if (!dup) out.push_back(it);
        return false;
    });
}

static DWORD WINAPI worker(void* arg) {
    Job job = *(Job*)arg;
    delete (Job*)arg;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool called = false;
    {
        Com<IUIAutomation> a;
        CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), (void**)&a);
        ULONGLONG end = GetTickCount64() + job.seconds * 1000ULL, windowSince = 0;
        while (a && !called && g_job == job.no && GetTickCount64() < end) {
            Sleep(250);
            std::vector<HWND> wins;
            EnumWindows(findClaude, (LPARAM)&wins);
            if (!wins.empty() && !windowSince) windowSince = GetTickCount64();
            bool here = false;
            for (HWND h : wins) {
                Com<IUIAutomationElement> w;
                if (FAILED(a->ElementFromHandle(h, &w)) || !w) continue;
                if (!job.id.empty()) {
                    if (g_job != job.no) break;
                    Press p = pressCall(a.p, w.p, job.id);
                    here |= p != NOT_HERE;
                    if ((called = p == PRESSED)) break;
                } else {
                    auto* found = new std::vector<Item>;
                    collectChats(a.p, w.p, *found);
                    if (found->empty() || !PostMessageW(g_wnd, WM_CHATS_FOUND, 0, (LPARAM)found)) delete found;
                }
            }
            if (job.id.empty()) Sleep(750);
            // Claude has just started, but did not go to the chat: ask once more.
            if (!job.link.empty() && !here && !called && g_job == job.no && windowSince &&
                GetTickCount64() - windowSince > 10000) {
                ShellExecuteW(nullptr, L"open", job.link.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                job.link.clear();
            }
        }
    }
    if (!job.id.empty() && !called && g_job == job.no) PostMessageW(g_wnd, WM_CALL_FAILED, 0, 0);
    CoUninitialize();
    return 0;
}

static void startJob(const wstring& id, int seconds, const wstring& link = L"") {
    Job* j = new Job{InterlockedIncrement(&g_job), id, seconds, link};
    HANDLE t = CreateThread(nullptr, 0, worker, j, 0, nullptr);
    if (t) CloseHandle(t);
    else delete j;
}

// ---------- window ----------

static bool matches(const Item& it, const wstring& query) { // every word, ignoring case and accents
    wstring hay = it.title + L" " + it.folder;
    for (size_t i = 0; i < query.size();) {
        size_t e = query.find(L' ', i);
        if (e == wstring::npos) e = query.size();
        if (e > i && FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
                                     hay.c_str(), (int)hay.size(), query.c_str() + i, (int)(e - i), nullptr, nullptr, nullptr, 0) < 0)
            return false;
        i = e + 1;
    }
    return true;
}

static int rowsShown() { return std::max(1, std::min((int)g_view.size(), kMaxRows)); }

static void keepVisible() {
    g_sel = std::max(0, std::min(g_sel, (int)g_view.size() - 1));
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + kMaxRows) g_top = g_sel - kMaxRows + 1;
    g_top = std::max(0, std::min(g_top, (int)g_view.size() - kMaxRows));
}

static void refresh(bool reset) {
    wchar_t q[256] = {0};
    GetWindowTextW(g_edit, q, 256);
    g_view.clear();
    auto addNew = [] {
        Item chat, code;
        chat.id = kNewChat;
        chat.title = g_t->newChat;
        chat.link = L"claude://claude.ai/new?surface=chat";
        code.id = kNewCode;
        code.title = g_t->newCode;
        code.link = L"claude://code/new";
        if (g_filter != 1) g_view.push_back(chat);
        if (g_filter != 2) g_view.push_back(code);
    };
    if (!*q) addNew(); // on top, but below the matches of a search
    int first = (int)g_view.size();
    for (auto& i : g_items)
        if ((g_filter == 0 || (g_filter == 1) == i.code) && matches(i, q)) g_view.push_back(i);
    if (g_filter == 2) {
        Item b;
        b.browse = true;
        b.title = g_t->more;
        b.link = L"claude://claude.ai/chat/";
        g_view.push_back(b);
    }
    if (*q) addNew();
    if (reset) g_sel = first, g_top = 0; // start on the newest chat, not on "New chat"
    keepVisible();
    SetWindowPos(g_wnd, nullptr, 0, 0, px(kWidth), px(kPad * 2 + kSearch + kRow * rowsShown() + kFoot),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void makeFonts() {
    for (HFONT f : {g_font, g_small, g_icons}) if (f) DeleteObject(f);
    auto mk = [](int size, const wchar_t* face) {
        return CreateFontW(-px(size), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    g_font = mk(14, L"Segoe UI");
    g_small = mk(12, L"Segoe UI");
    g_icons = mk(14, L"Segoe MDL2 Assets");
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_font, FALSE);
}

static void applyTheme() {
    DWORD light = 0, n = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
    g_theme = light ? kLight : kDark;
    if (g_bg) DeleteObject(g_bg);
    g_bg = CreateSolidBrush(g_theme.bg);
    DWORD round = 2;
    DwmSetWindowAttribute(g_wnd, 33, &round, sizeof round);              // rounded corners (Windows 11)
    DwmSetWindowAttribute(g_wnd, 34, &g_theme.border, sizeof(COLORREF)); // thin border
    SetLayeredWindowAttributes(g_wnd, 0, 236, LWA_ALPHA);
}

static void hideLauncher() { ShowWindow(g_wnd, SW_HIDE); }

static void showLauncher() {
    POINT pt;
    GetCursorPos(&pt);
    g_mouse = pt;
    HMONITOR m = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(m, &mi);
    // Move there first, so that the window takes that monitor's scaling.
    SetWindowPos(g_wnd, HWND_TOPMOST, mi.rcWork.left + 50, mi.rcWork.top + 50, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    g_dpi = GetDpiForWindow(g_wnd);
    makeFonts();
    applyTheme();
    SetWindowPos(g_edit, nullptr, px(kPad + 38), px(kPad + 11), px(kWidth - 2 * kPad - 38 - 130), px(22), SWP_NOZORDER);
    loadItems();
    g_filter = 0;
    SetWindowTextW(g_edit, L"");
    refresh(true);
    int w = mi.rcWork.right - mi.rcWork.left, h = mi.rcWork.bottom - mi.rcWork.top;
    SetWindowPos(g_wnd, HWND_TOPMOST, mi.rcWork.left + (w - px(kWidth)) / 2, mi.rcWork.top + h / 5, 0, 0, SWP_NOSIZE);
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);
    startJob(L"", 1); // pick up regular chats that Claude shows right now
}

static void openSelected(bool call) {
    if (g_sel < 0 || g_sel >= (int)g_view.size()) return;
    Item it = g_view[g_sel];
    wstring link = !it.link.empty() ? it.link : L"claude://claude.ai/" + wstring(it.code ? L"epitaxy/" : L"chat/") + it.id;
    std::vector<HWND> wins;
    EnumWindows(findClaude, (LPARAM)&wins);
    bool closed = wins.empty(); // the link starts Claude too, but that takes longer
    INT_PTR r = (INT_PTR)ShellExecuteW(g_wnd, L"open", link.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    hideLauncher();
    if (r <= 32) MessageBoxW(nullptr, g_t->openFailed, L"Open Agent Call", MB_ICONWARNING);
    else if (it.browse) startJob(L"", closed ? 45 : 10);
    else if (call) startJob(it.id, closed ? 90 : 25, closed ? link : L"");
    else InterlockedIncrement(&g_job); // drop a call that is still waiting for its button
}

static wstring ago(long long ms) {
    if (!ms) return L"";
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    long long now = ((long long)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000 - 11644473600000LL;
    long long m = std::max(0LL, (now - ms) / 60000);
    if (m < 1) return g_t->now;
    if (m < 60) return std::to_wstring(m) + L"m";
    if (m < 1440) return std::to_wstring(m / 60) + L"h";
    return std::to_wstring(m / 1440) + L"d";
}

static RECT filterRect(int i) {
    int right = kWidth - kPad - 8, w = 40;
    return {px(right - w * (3 - i)), px(kPad), px(right - w * (2 - i)), px(kPad + kSearch)};
}

static void paint(HDC out, RECT rc) {
    HDC dc = CreateCompatibleDC(out);
    HBITMAP bmp = CreateCompatibleBitmap(out, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(dc, bmp);
    FillRect(dc, &rc, g_bg);
    SetBkMode(dc, TRANSPARENT);
    auto text = [&](HFONT f, COLORREF c, const wstring& s, RECT r, UINT fmt) {
        SelectObject(dc, f);
        SetTextColor(dc, c);
        DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    };
    text(g_icons, g_theme.muted, L"\uE721", {px(kPad + 12), px(kPad), px(kPad + 34), px(kPad + kSearch)}, DT_LEFT);
    const wchar_t* names[] = {g_t->all, g_t->codeTab, g_t->chatTab};
    for (int i = 0; i < 3; i++)
        text(g_small, i == g_filter ? g_theme.strong : g_theme.muted, names[i], filterRect(i), DT_CENTER);

    int y = kPad + kSearch;
    if (g_view.empty())
        text(g_font, g_theme.muted, g_t->none, {px(kPad + 12), px(y), px(kWidth - 20), px(y + kRow)}, DT_LEFT);
    for (int i = g_top; i < (int)g_view.size() && i < g_top + kMaxRows; i++, y += kRow) {
        const Item& it = g_view[i];
        bool sel = i == g_sel;
        if (sel) {
            HBRUSH b = CreateSolidBrush(g_theme.sel);
            HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, GetStockObject(NULL_PEN));
            RoundRect(dc, px(kPad), px(y), px(kWidth - kPad) + 1, px(y + kRow) + 1, px(12), px(12));
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(b);
        }
        int right = kWidth - kPad - 12;
        if (sel && !it.browse) text(g_icons, g_theme.accent, L"\uE717", {px(right - 16), px(y), px(right), px(y + kRow)}, DT_RIGHT);
        text(g_small, g_theme.muted, ago(it.time), {px(right - 56), px(y), px(right - 24), px(y + kRow)}, DT_RIGHT);
        if (it.link.empty())
            text(g_small, g_theme.muted, it.code ? it.folder : g_t->chatTab, {px(right - 172), px(y), px(right - 62), px(y + kRow)}, DT_RIGHT | DT_END_ELLIPSIS);
        text(g_font, sel ? g_theme.strong : it.link.empty() ? g_theme.text : g_theme.muted, it.title,
             {px(kPad + 12), px(y), px(right - (it.link.empty() ? 184 : 24)), px(y + kRow)}, DT_LEFT | DT_END_ELLIPSIS);
    }
    int fy = kPad + kSearch + kRow * rowsShown();
    text(g_small, g_theme.muted, g_t->help,
         {px(kPad + 12), px(fy + 4), px(kWidth - 20), px(fy + kFoot + 4)}, DT_LEFT);
    BitBlt(out, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN) {
        int step = w == VK_UP ? -1 : w == VK_DOWN ? 1 : w == VK_PRIOR ? -kMaxRows : w == VK_NEXT ? kMaxRows : 0;
        if (step) {
            g_sel += step;
            keepVisible();
            InvalidateRect(g_wnd, nullptr, FALSE);
            return 0;
        }
        if (w == VK_RETURN) { openSelected(GetKeyState(VK_SHIFT) >= 0); return 0; }
        if (w == VK_ESCAPE) { hideLauncher(); return 0; }
        if (w == VK_TAB) { g_filter = (g_filter + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3; refresh(true); return 0; }
    }
    if (m == WM_CHAR && (w == '\r' || w == '\n' || w == 27 || w == '\t')) return 0; // no beep
    LRESULT r = CallWindowProcW(g_editProc, h, m, w, l);
    if (m == WM_PAINT && !GetWindowTextLengthW(h)) {
        HDC dc = GetDC(h);
        RECT rc;
        GetClientRect(h, &rc);
        SelectObject(dc, g_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, g_theme.muted);
        DrawTextW(dc, g_t->search, -1, &rc, DT_SINGLELINE);
        ReleaseDC(h, dc);
    }
    return r;
}

static void tray(DWORD action, const wchar_t* balloon = nullptr) {
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n;
    n.hWnd = g_wnd;
    n.uID = 1;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    static HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    n.hIcon = icon;
    lstrcpynW(n.szTip, (L"Open Agent Call (" + g_hotkeyText + L")").c_str(), 128);
    if (balloon) {
        n.uFlags |= NIF_INFO;
        lstrcpynW(n.szInfoTitle, L"Open Agent Call", 64);
        lstrcpynW(n.szInfo, balloon, 256);
    }
    Shell_NotifyIconW(action, &n);
}

static wstring setting(const wchar_t* key, const wchar_t* fallback) {
    wchar_t b[64];
    GetPrivateProfileStringW(L"launcher", key, fallback, b, 64, (g_dir + L"\\open-agent-call.ini").c_str());
    CharLowerW(b);
    return b;
}

static void pickLanguage() { // "language" in the ini file, else the Windows display language
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {0};
    LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0);
    wstring want = setting(L"language", name);
    for (auto* l : kLanguages)
        if (want.compare(0, 2, l->code) == 0) g_t = l;
}

static bool parseHotkey(const wstring& text, UINT& mods, UINT& key) { // e.g. "ctrl+alt+c"
    mods = MOD_NOREPEAT;
    key = 0;
    wstring s = text + L"+", part;
    for (wchar_t c : s) {
        if (c == ' ') continue;
        if (c != '+') { part += c; continue; }
        if (part == L"ctrl") mods |= MOD_CONTROL;
        else if (part == L"alt") mods |= MOD_ALT;
        else if (part == L"shift") mods |= MOD_SHIFT;
        else if (part == L"win") mods |= MOD_WIN;
        else if (part == L"space") key = VK_SPACE;
        else if (part.size() > 1 && part[0] == 'f' && _wtoi(part.c_str() + 1) >= 1 && _wtoi(part.c_str() + 1) <= 24)
            key = VK_F1 - 1 + _wtoi(part.c_str() + 1);
        else if (part.size() == 1 && VkKeyScanW(part[0]) != -1) key = LOBYTE(VkKeyScanW(part[0]));
        else return false;
        part.clear();
    }
    return key != 0;
}

static bool registerHotkey() {
    UINT mods, key;
    g_hotkeyText = setting(L"hotkey", L"ctrl+alt+c");
    return parseHotkey(g_hotkeyText, mods, key) && RegisterHotKey(g_wnd, 1, mods, key);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_taskbarMsg && m == g_taskbarMsg) { tray(NIM_ADD); return 0; } // Explorer restarted
    switch (m) {
    case WM_HOTKEY:
        if (IsWindowVisible(h)) hideLauncher();
        else showLauncher();
        return 0;
    case WM_SHOW_LAUNCHER: showLauncher(); return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) hideLauncher();
        else SetFocus(g_edit);
        return 0;
    case WM_COMMAND:
        if ((HWND)l == g_edit) { if (HIWORD(w) == EN_CHANGE && g_ready) refresh(true); }
        else if (LOWORD(w) == ID_OPEN) showLauncher();
        else if (LOWORD(w) == ID_QUIT) DestroyWindow(h);
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, g_theme.strong);
        SetBkColor((HDC)w, g_theme.bg);
        return (LRESULT)g_bg;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT rc;
        HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &rc);
        paint(dc, rc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        for (int i = 0; m == WM_LBUTTONUP && i < 3; i++) {
            RECT r = filterRect(i);
            if (PtInRect(&r, p)) { g_filter = i; refresh(true); return 0; }
        }
        int top = px(kPad + kSearch), row = p.y < top ? -1 : (p.y - top) / px(kRow) + g_top;
        if (row < 0 || row >= std::min((int)g_view.size(), g_top + kMaxRows)) return 0;
        POINT at = p; // a list that moves under a still mouse must not change the selection
        ClientToScreen(h, &at);
        bool moved = at.x != g_mouse.x || at.y != g_mouse.y;
        g_mouse = at;
        if (m == WM_LBUTTONUP) { g_sel = row; openSelected(GetKeyState(VK_SHIFT) >= 0); }
        else if (moved && g_sel != row) { g_sel = row; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSEWHEEL:
        g_sel += GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1;
        keepVisible();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_CHATS_FOUND: {
        auto* found = (std::vector<Item>*)l;
        std::vector<Item> all = *found;
        delete found;
        for (auto& o : loadChats()) {
            bool dup = false;
            for (auto& f : all) dup |= f.id == o.id;
            if (!dup && all.size() < 500) all.push_back(o);
        }
        saveChats(all);
        g_items.erase(std::remove_if(g_items.begin(), g_items.end(), [](const Item& i) { return !i.code; }), g_items.end());
        g_items.insert(g_items.end(), all.begin(), all.end());
        if (IsWindowVisible(h)) refresh(false);
        return 0;
    }
    case WM_CALL_FAILED:
        tray(NIM_MODIFY, g_t->callFailed);
        return 0;
    case WM_TRAY:
        if (l == WM_LBUTTONUP) showLauncher();
        if (l == WM_RBUTTONUP) {
            POINT p;
            GetCursorPos(&p);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, ID_OPEN, g_t->open);
            AppendMenuW(menu, MF_STRING, ID_QUIT, g_t->quit);
            SetForegroundWindow(h);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr);
            DestroyMenu(menu);
        }
        return 0;
    case WM_DESTROY:
        tray(NIM_DELETE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    g_dir = path;
    g_dir.erase(g_dir.find_last_of(L'\\'));

    pickLanguage();

    if (!wcsncmp(args, L"--list ", 7)) { // for tests: write the chat list to a file
        loadItems();
        std::string o;
        for (auto& i : g_items) o += narrow(i.id + L"\t" + i.title + L"\t" + i.folder + L"\t" + std::to_wstring(i.time) + L"\n");
        HANDLE f = CreateFileW(args + 7, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD n = 0;
        if (f == INVALID_HANDLE_VALUE) return 1;
        WriteFile(f, o.data(), (DWORD)o.size(), &n, nullptr);
        CloseHandle(f);
        return 0;
    }

    bool quit = !wcscmp(args, L"--quit"), background = !wcscmp(args, L"--background");
    CreateMutexW(nullptr, FALSE, L"OpenAgentCallMutex");
    bool running = GetLastError() == ERROR_ALREADY_EXISTS;
    if (running || quit) {
        HWND other = FindWindowW(kClass, nullptr);
        if (other && quit) PostMessageW(other, WM_COMMAND, ID_QUIT, 0);
        else if (other && !background) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(other, WM_SHOW_LAUNCHER, 0, 0);
        }
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    wc.style = CS_DROPSHADOW;
    RegisterClassW(&wc);
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    g_wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, kClass, L"Open Agent Call",
                            WS_POPUP | WS_CLIPCHILDREN, 0, 0, 480, 200, nullptr, nullptr, inst, nullptr);
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, g_wnd, nullptr, inst, nullptr);
    if (!g_wnd || !g_edit) return 1;
    SendMessageW(g_edit, EM_LIMITTEXT, 200, 0);
    g_editProc = (WNDPROC)SetWindowLongPtrW(g_edit, GWLP_WNDPROC, (LONG_PTR)editProc);
    applyTheme();
    g_ready = true;
    bool ok = registerHotkey();
    tray(NIM_ADD);
    if (!ok) {
        wstring note = g_t->hotkeyTaken;
        note.replace(note.find(L"%s"), 2, g_hotkeyText);
        tray(NIM_MODIFY, note.c_str());
    }
    if (!background) showLauncher();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
