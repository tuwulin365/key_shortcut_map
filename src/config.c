/*
 * config.c - INI 配置读取
 *
 * 文件结构:
 *   [General]
 *   BlockUnmapped=0
 *   [MapRules]
 *   Ctrl+Alt+K=Ctrl+C          ; 键=源组合, 值=目标组合
 *   F1=Ctrl+Shift+P            ; 主键=F1, 无修饰键
 *   Win+G=Alt+F4,pass          ; 值尾 ",pass" 表示同时放行原键
 *
 * ini 不存在时自动创建默认模板。GetPrivateProfileSectionW
 * 返回 "key=val\0key=val\0...\0" 的双 null 终止格式。
 */
#include <windows.h>
#include <stdio.h>
#include "config.h"
#include "keymap.h"
#include "log.h"

/* 默认配置模板 (保持 ASCII, 不带 BOM, INI API 才能正确解析) */
static const char *DEFAULT_INI =
    "; key_shortcut_map configuration\r\n"
    "; key = source combo, value = target combo\r\n"
    "; modifiers: Ctrl / Shift / Alt / Win ; main key: A-Z 0-9 F1-F24\r\n"
    "; named keys: Enter Esc Space Tab Home End PgUp PgDn Up Down Left Right Insert Delete ...\r\n"
    "; append ,pass to value to also let the source key through\r\n"
    "; empty value / none = null mapping: silently block the source key\r\n"
    "\r\n"
    "[General]\r\n"
    "BlockUnmapped=0\r\n"
    "\r\n"
    "[MapRules]\r\n"
    "Ctrl+Alt+K=Ctrl+C\r\n"
    "F1=Ctrl+Shift+P\r\n"
    "F2=none\r\n";

/* 文件不存在则创建默认配置; 返回 TRUE=文件可用(已存在或已创建) */
static BOOL ensure_ini_exists(LPCWSTR iniPath)
{
    HANDLE h;
    DWORD written;

    if (GetFileAttributesW(iniPath) != INVALID_FILE_ATTRIBUTES)
        return TRUE;

    h = CreateFileW(iniPath, GENERIC_WRITE, 0, NULL,
                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        log_write("[config] cannot create ini: err=%lu\n", GetLastError());
        return FALSE;
    }
    if (!WriteFile(h, DEFAULT_INI, (DWORD)lstrlenA(DEFAULT_INI), &written, NULL))
        log_write("[config] write ini failed: err=%lu\n", GetLastError());
    CloseHandle(h);
    log_write("[config] default ini created\n");
    return TRUE;
}

/* 去除字符串两端空白与 \r */
static void strip(WCHAR *s)
{
    WCHAR *p = s, *e;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') ++p;
    e = p + lstrlenW(p);
    while (e > p && (e[-1] == L' ' || e[-1] == L'\t' || e[-1] == L'\r' || e[-1] == L'\n')) --e;
    *e = L'\0';
    if (p != s) memmove(s, p, (size_t)(e - p + 1) * sizeof(WCHAR));
}

/* 解析规则值: "目标组合[,pass]" 或空映射 */
static BOOL parse_value(const WCHAR *val, MAP_RULE *r)
{
    WCHAR buf[CFG_MAX_LINE];
    WCHAR *comma;
    lstrcpynW(buf, val, CFG_MAX_LINE);
    strip(buf);

    r->passthrough = FALSE;
    r->blockOnly = FALSE;
    comma = wcsrchr(buf, L',');
    if (comma) {
        WCHAR tail[CFG_MAX_LINE];
        lstrcpynW(tail, comma + 1, CFG_MAX_LINE);
        strip(tail);
        if (lstrcmpiW(tail, L"pass") == 0) {
            r->passthrough = TRUE;
            *comma = L'\0';
            strip(buf);
        } else if (*tail) {
            char a[CFG_MAX_LINE * 3];
            log_w2a(tail, a, sizeof(a));
            log_write("[config] ignored unknown suffix: %s\n", a);
        }
    }

    /* 空值 / none / block => 空映射: 静默拦截源键, 不注入任何按键 */
    if (*buf == L'\0' ||
        lstrcmpiW(buf, L"none") == 0 ||
        lstrcmpiW(buf, L"block") == 0) {
        r->blockOnly = TRUE;
        r->dstMods = 0;
        r->dstVk = 0;
        return TRUE;
    }
    return keymap_parse(buf, &r->dstMods, &r->dstVk);
}

BOOL config_load(LPCWSTR iniPath, APP_CONFIG *cfg)
{
    WCHAR keysBuf[CFG_MAX_LINE * CFG_MAX_RULES];
    DWORD n;

    ZeroMemory(cfg, sizeof(*cfg));

    if (!ensure_ini_exists(iniPath)) return FALSE;

    cfg->blockUnmapped = (GetPrivateProfileIntW(L"General", L"BlockUnmapped", 0, iniPath) != 0);

    n = GetPrivateProfileSectionW(L"MapRules", keysBuf, (DWORD)sizeof(keysBuf) / (DWORD)sizeof(WCHAR), iniPath);
    if (n == 0) {
        char a[CFG_MAX_PATH * 3];
        log_w2a(iniPath, a, sizeof(a));
        log_write("[config] MapRules section empty (%s)\n", a);
        return FALSE;
    }
    if (n >= sizeof(keysBuf) / sizeof(WCHAR) - 2) {
        log_write("[config] MapRules overflow, rules truncated\n");
    }

    /* 缓冲区格式: "key1=val1\0key2=val2\0...\0", 逐条遍历 */
    {
        WCHAR *p = keysBuf;
        while (*p && cfg->ruleCount < CFG_MAX_RULES) {
            WCHAR *eq = wcschr(p, L'=');
            if (eq) {
                MAP_RULE *r = &cfg->rules[cfg->ruleCount];
                *eq = L'\0';
                lstrcpynW(r->srcText, p, CFG_MAX_LINE);
                if (keymap_parse(p, &r->srcMods, &r->srcVk) &&
                    parse_value(eq + 1, r)) {
                    ++cfg->ruleCount;
                } else {
                    char a[CFG_MAX_LINE * 3];
                    log_w2a(p, a, sizeof(a));
                    log_write("[config] invalid rule ignored: %s\n", a);
                }
            }
            p += lstrlenW(p) + 1;
        }
    }

    {
        char a[CFG_MAX_PATH * 3];
        log_w2a(iniPath, a, sizeof(a));
        log_write("[config] loaded %d rules (BlockUnmapped=%d) from %s\n",
                  cfg->ruleCount, cfg->blockUnmapped, a);
    }
    return cfg->ruleCount > 0;
}
