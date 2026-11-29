/*
 * keymap.c - 组合键名称解析
 * 支持 "Ctrl/Shift/Alt/Win" 修饰键 + 主键(字母/数字/F1-F24/命名键)
 */
#include <windows.h>
#include <stdio.h>
#include "keymap.h"
#include "config.h"

#define NAME_BUF CFG_MAX_LINE

typedef struct {
    const WCHAR *name;
    DWORD flag;
} MOD_ENTRY;

static const MOD_ENTRY g_mods[] = {
    { L"CTRL",     KMOD_CTRL  },
    { L"CONTROL",  KMOD_CTRL  },
    { L"SHIFT",    KMOD_SHIFT },
    { L"ALT",      KMOD_ALT   },
    { L"MENU",     KMOD_ALT   },
    { L"WIN",      KMOD_WIN   },
    { L"META",     KMOD_WIN   },
    { L"WINDOWS",  KMOD_WIN   },
    { NULL, 0 }
};

static const VKEY_ENTRY g_keys[] = {
    { VK_BACK,     L"BACKSPACE"  },
    { VK_TAB,      L"TAB"        },
    { VK_RETURN,   L"ENTER"      },
    { VK_RETURN,   L"RETURN"     },
    { VK_CAPITAL,  L"CAPSLOCK"   },
    { VK_ESCAPE,   L"ESC"        },
    { VK_ESCAPE,   L"ESCAPE"     },
    { VK_SPACE,    L"SPACE"      },
    { VK_PRIOR,    L"PGUP"       },
    { VK_PRIOR,    L"PAGEUP"     },
    { VK_NEXT,     L"PGDN"       },
    { VK_NEXT,     L"PAGEDOWN"   },
    { VK_END,      L"END"        },
    { VK_HOME,     L"HOME"       },
    { VK_LEFT,     L"LEFT"       },
    { VK_UP,       L"UP"         },
    { VK_RIGHT,    L"RIGHT"      },
    { VK_DOWN,     L"DOWN"       },
    { VK_INSERT,   L"INSERT"     },
    { VK_DELETE,   L"DEL"        },
    { VK_DELETE,   L"DELETE"     },
    { VK_SNAPSHOT, L"PRINTSCREEN"},
    { VK_SCROLL,   L"SCROLLLOCK" },
    { VK_PAUSE,    L"PAUSE"      },
    { VK_NUMLOCK,  L"NUMLOCK"    },
    { VK_APPS,     L"APPS"       },
    { VK_ADD,      L"NUMADD"     },
    { VK_SUBTRACT, L"NUMSUB"     },
    { VK_MULTIPLY, L"NUMMUL"     },
    { VK_DIVIDE,   L"NUMDIV"     },
    { VK_DECIMAL,  L"NUMDOT"     },
    { 0, NULL }
};

static int eq_ascii_ci(const WCHAR *a, const WCHAR *b)
{
    while (*a && *b) {
        WCHAR ca = *a, cb = *b;
        if (ca >= L'A' && ca <= L'Z') ca += 32;
        if (cb >= L'A' && cb <= L'Z') cb += 32;
        if (ca != cb) return 0;
        ++a; ++b;
    }
    return *a == L'\0' && *b == L'\0';
}

static WCHAR *trim(WCHAR *s)
{
    WCHAR *e;
    while (*s == L' ' || *s == L'\t') ++s;
    e = s + lstrlenW(s);
    while (e > s && (e[-1] == L' ' || e[-1] == L'\t')) *--e = L'\0';
    return s;
}

const WCHAR *keymap_vk_name(UINT vk)
{
    int i;
    for (i = 0; g_keys[i].name; ++i)
        if (g_keys[i].vk == vk) return g_keys[i].name;
    return NULL;
}

BOOL keymap_parse(const WCHAR *text, DWORD *mods, UINT *pVk)
{
    WCHAR buf[NAME_BUF];
    WCHAR *ctx = NULL, *tok;
    DWORD m = 0;
    UINT vk = 0;
    BOOL haveVk = FALSE;

    if (!text || !*text) return FALSE;
    lstrcpynW(buf, text, NAME_BUF);

    tok = wcstok_s(buf, L"+", &ctx);
    while (tok) {
        WCHAR *part = trim(tok);
        BOOL matched = FALSE;
        int i;

        if (!*part) return FALSE;
        if (haveVk) return FALSE;       /* 主键后不允许再有 token */

        for (i = 0; g_mods[i].name; ++i) {
            if (eq_ascii_ci(part, g_mods[i].name)) {
                m |= g_mods[i].flag;
                matched = TRUE;
                break;
            }
        }
        if (matched) goto next;

        if (part[1] == L'\0') {         /* 单字符: 0-9 A-Z */
            WCHAR c = part[0];
            if (c >= L'a' && c <= L'z') { vk = (UINT)(c - 32); haveVk = TRUE; goto next; }
            if (c >= L'A' && c <= L'Z') { vk = (UINT)c;        haveVk = TRUE; goto next; }
            if (c >= L'0' && c <= L'9') { vk = (UINT)c;        haveVk = TRUE; goto next; }
        }

        if ((part[0] == L'F' || part[0] == L'f')) {  /* F1..F24 */
            int n = 0;
            const WCHAR *p = part + 1;
            if (*p >= L'1' && *p <= L'9') {
                n = *p - L'0'; ++p;
                while (*p >= L'0' && *p <= L'9') { n = n * 10 + (*p - L'0'); ++p; }
                if (*p == L'\0' && n >= 1 && n <= 24) {
                    vk = (UINT)(VK_F1 + n - 1); haveVk = TRUE; goto next;
                }
            }
        }

        for (i = 0; g_keys[i].name; ++i) {
            if (eq_ascii_ci(part, g_keys[i].name)) {
                vk = g_keys[i].vk; haveVk = TRUE; goto next;
            }
        }
        return FALSE;                    /* 无法识别 */

next:
        tok = wcstok_s(NULL, L"+", &ctx);
    }
    if (!haveVk) return FALSE;
    *mods = m;
    *pVk = vk;
    return TRUE;
}
