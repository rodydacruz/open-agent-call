// Unit tests for the launcher's logic. Run with test.cmd. No test framework needed.
#define wWinMain appMain // the app's own start is not used here
#include "../src/main.cpp"
#undef wWinMain
#include <cstdio>

static int g_failed, g_count;
#define CHECK(x) (g_count++, (x) ? (void)0 : (void)(g_failed++, printf("FAILED line %d: %s\n", __LINE__, #x)))

static const char* kId = "local_12345678-1234-4abc-8def-1234567890ab";

static void sessions() {
    Item a;
    CHECK(parseSession(std::string("{\"sessionId\":\"") + kId + "\",\"cwd\":\"C:\\\\projects\\\\my app\","
        "\"title\":\"Say \\\"hi\\\" {now} \\u00e9\",\"lastActivityAt\":1798736228717,\"isArchived\":false}", a));
    CHECK(a.id == widen(kId) && a.code);
    CHECK(a.title == L"Say \"hi\" {now} \u00e9");
    CHECK(a.folder == L"my app");
    CHECK(a.time == 1798736228717LL);

    Item nested; // fields inside other objects must not win
    CHECK(parseSession(std::string("{\"x\":{\"title\":\"wrong\",\"isArchived\":true},\"y\":[{\"sessionId\":\"bad\"}],"
        "\"title\":\"right\",\"sessionId\":\"") + kId + "\"}", nested));
    CHECK(nested.title == L"right");

    Item utf8, untitled, archived, cut, evil;
    CHECK(parseSession(std::string("{\"title\":\"S\xC3\xA3o \xE6\x97\xA5\",\"sessionId\":\"") + kId + "\"}", utf8));
    CHECK(utf8.title == L"S\u00e3o \u65e5");
    CHECK(parseSession(std::string("{\"sessionId\":\"") + kId + "\"}", untitled) && untitled.title == g_t->untitled);
    CHECK(!parseSession(std::string("{\"sessionId\":\"") + kId + "\",\"isArchived\":true}", archived));
    CHECK(!parseSession(std::string("{\"sessionId\":\"") + kId + "\",\"title\":\"half", cut));
    CHECK(!parseSession("{\"sessionId\":\"local_1&calc.exe\"}", evil));
    for (const char* junk : {"", "{", "\"", "{\"a\\", "[]", "null"}) {
        Item i;
        CHECK(!parseSession(junk, i));
    }
}

static void ids() {
    CHECK(validId(L"12345678-1234-4abc-8def-1234567890ab"));
    CHECK(!validId(L""));
    CHECK(!validId(L"short"));
    CHECK(!validId(L"12345678/../x?y=z"));
    CHECK(!validId(wstring(65, L'a')));
}

static void pages() { // the call button may only be pressed on the page that was picked
    wstring id = widen(kId), chat = L"12345678-1234-4abc-8def-1234567890ab";
    CHECK(isPage(L"https://claude.ai/epitaxy/" + id, id));
    CHECK(isPage(L"https://claude.ai/chat/" + chat, chat));
    CHECK(!isPage(L"https://claude.ai/epitaxy/local_other", id));
    CHECK(!isPage(L"https://example.com/epitaxy/" + id, id));
    CHECK(!isPage(L"", id));
    CHECK(isPage(L"https://claude.ai/new", kNewChat));
    CHECK(isPage(L"https://claude.ai/new?surface=chat", kNewChat));
    CHECK(!isPage(L"https://claude.ai/chat/" + chat, kNewChat));
    CHECK(isPage(L"https://claude.ai/epitaxy", kNewCode));
    CHECK(!isPage(L"https://claude.ai/epitaxy/" + id, kNewCode));
    CHECK(!isPage(L"https://claude.ai/new", kNewCode));
}

static void search() {
    Item i;
    i.title = L"Sess\u00e3o de Teste";
    i.folder = L"my-app";
    CHECK(matches(i, L""));
    CHECK(matches(i, L"SESSAO"));
    CHECK(matches(i, L"teste sess"));
    CHECK(matches(i, L"my-app teste"));
    CHECK(matches(i, L"  teste "));
    CHECK(!matches(i, L"teste banana"));
}

static void hotkeys() {
    UINT m, k;
    CHECK(parseHotkey(L"ctrl+alt+c", m, k) && m == (MOD_NOREPEAT | MOD_CONTROL | MOD_ALT) && k == 'C');
    CHECK(parseHotkey(L"ctrl + shift + space", m, k) && m == (MOD_NOREPEAT | MOD_CONTROL | MOD_SHIFT) && k == VK_SPACE);
    CHECK(parseHotkey(L"win+f12", m, k) && k == VK_F12);
    CHECK(!parseHotkey(L"ctrl+alt", m, k));
    CHECK(!parseHotkey(L"", m, k));
    CHECK(!parseHotkey(L"ctrl+f99", m, k));
    CHECK(!parseHotkey(L"ctrl+foo", m, k));
}

static void times() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    long long now = ((long long)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000 - 11644473600000LL;
    CHECK(ago(0) == L"");
    CHECK(ago(now) == g_t->now);
    CHECK(ago(now + 3600000) == g_t->now); // a clock that runs behind
    CHECK(ago(now - 5 * 60000 - 1000) == L"5m");
    CHECK(ago(now - 3 * 3600000 - 1000) == L"3h");
    CHECK(ago(now - 49 * 3600000LL) == L"2d");
}

static void savedChats() {
    std::vector<Item> v(2);
    v[0].id = L"12345678-1234-4abc-8def-1234567890ab";
    v[0].title = L"Ol\u00e1";
    v[1].id = L"bad id!";
    saveChats(v);
    auto r = loadChats();
    CHECK(r.size() == 1 && r[0].id == v[0].id && r[0].title == v[0].title && !r[0].code);
    DeleteFileW(chatsPath().c_str());
    CHECK(loadChats().empty());
}

static void languages() {
    for (auto* l : kLanguages) {
        const wchar_t* const* f = (const wchar_t* const*)l;
        for (size_t i = 0; i < sizeof(Strings) / sizeof *f; i++) CHECK(f[i] && *f[i]);
        CHECK(wcsstr(l->hotkeyTaken, L"%s"));
    }
}

int main() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_dir = wstring(tmp) + L"open-agent-call-tests"; // not the real saved chats
    CreateDirectoryW(g_dir.c_str(), nullptr);
    sessions(); ids(); pages(); search(); hotkeys(); times(); savedChats(); languages();
    RemoveDirectoryW(g_dir.c_str());
    printf("%d checks, %d failed\n", g_count, g_failed);
    return g_failed != 0;
}
