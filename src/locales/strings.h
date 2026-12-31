// Every text the user can see. To add a language: copy en.h, translate it,
// include it below and add it to kLanguages.
#pragma once

struct Strings {
    const wchar_t* code; // language code, as in open-agent-call.ini
    const wchar_t *search, *all, *codeTab, *chatTab, *none, *more, *untitled, *help;
    const wchar_t *newChat, *newCode;
    const wchar_t *now, *open, *quit;
    const wchar_t *openFailed, *callFailed, *hotkeyTaken; // hotkeyTaken: %s is the shortcut
};

#include "en.h"
#include "pt.h"

static const Strings* const kLanguages[] = {&kEnglish, &kPortuguese}; // the first is the fallback
