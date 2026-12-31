# Open Agent Call

<img src="assets/icon.svg" width="96" alt="A chat bubble with a phone inside">

A small Windows launcher for the Claude desktop app. Press **Ctrl+Alt+C**, pick a chat, and it opens
with a voice call started. One C++ file, plain Win32, no libraries. Not affiliated with Anthropic.

> Early version: opening a chat and starting the call have not been tested end to end yet.

## Use

| Key | Action |
| --- | --- |
| Ctrl+Alt+C | Show or hide the launcher |
| Enter or click | Open the chat and start a call |
| Shift+Enter or Shift+click | Only open the chat |
| Tab | All / Code / Chat |
| Esc | Close |

The first rows start a new chat or a new Code session.

It stays in the background with an icon in the system tray (right-click to quit).

## Build and start with Windows

    build.cmd
    powershell -ExecutionPolicy Bypass -File startup.ps1
    powershell -ExecutionPolicy Bypass -File startup.ps1 -Remove

`test.cmd` runs the unit tests. Building needs g++ (MSYS2 ucrt64). Optional settings go in `build\open-agent-call.ini`:

    [launcher]
    hotkey=ctrl+shift+space
    language=en

It speaks English and Portuguese and follows the Windows display language unless `language` is set.
Texts are in `src/locales`; `strings.h` says how to add a language.

## How it works

- **Code sessions** come from the files the Claude app saves on this PC.
- **Regular chats** are not saved in a list there, so the launcher remembers the chat links it sees in
  the Claude window, in `build\chats.tsv`. "Find more in Claude" opens Claude's chat list to collect more.
- Chats open through `claude://` links, which also start Claude if it is closed. The launcher then waits
  longer for it to load, and asks for the chat again if Claude starts on another page. The link for Code sessions is not documented.
- No link starts a call, so the launcher presses Claude's call button through Windows UI Automation,
  and only when the chat you picked is the one on screen. A Claude update could rename the button;
  then the chat still opens and a message asks you to click it.
- It makes no network requests and does not read your login.

## License

[MIT](LICENSE)
