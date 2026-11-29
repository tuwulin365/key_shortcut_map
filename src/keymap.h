#ifndef KEYMAP_H
#define KEYMAP_H

#include <windows.h>

/* 修饰键位标志 (自定义, 避开 WinSDK 的 MK_* 鼠标宏) */
#define KMOD_CTRL  0x0001
#define KMOD_SHIFT 0x0002
#define KMOD_ALT   0x0004
#define KMOD_WIN   0x0008

typedef struct {
    UINT vk;
    const WCHAR *name;
} VKEY_ENTRY;

/* 解析 "Ctrl+Alt+K" 形式组合键串; 成功返回 TRUE, *mods 为 MK_* 位组合 */
BOOL keymap_parse(const WCHAR *text, DWORD *mods, UINT *pVk);

const WCHAR *keymap_vk_name(UINT vk);

#endif
