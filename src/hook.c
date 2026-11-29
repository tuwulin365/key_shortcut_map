/*
 * hook.c - 全局低级键盘钩子 + 映射注入
 *
 * 核心流程:
 *   1. 独立线程安装 WH_KEYBOARD_LL 钩子并运行消息循环(低级钩子要求)
 *   2. 回调中匹配规则: (vk, 修饰键掩码) 完全匹配则拦截源键,
 *      注入序列: 释放源多余修饰键 -> 目标修饰键按下 -> 主键按下/抬起
 *      -> 逆序抬起目标修饰键 -> 恢复仍按着的源修饰键
 *   3. injecting 标志防止注入的合成键再次触发映射造成死循环
 *   4. 建隐藏窗口接收 WM_CLOSE/taskkill 的优雅退出
 *   5. hook_stop: 通知线程退出 -> UnhookWindowsHookEx -> CloseHandle
 *
 * 映射正确性关键: 源组合的物理修饰键在目标键注入时仍被用户按着,
 * 必须先合成它们的抬起事件, 注入完再按需恢复, 否则目标应用收到
 * 的是"源修饰键+目标组合"的叠加, 映射看似无效。
 */
#include <windows.h>
#include <stdio.h>
#include "hook.h"
#include "keymap.h"
#include "log.h"

#define WM_APP_RELOAD (WM_APP + 1)
#define WM_APP_QUIT   (WM_APP + 2)

#define MODSEQ_MAX 4

typedef struct {
    HHOOK        hook;
    HANDLE       thread;
    HANDLE       readyEvent;  /* 钩子安装完成信号 */
    HANDLE       quitEvent;   /* 通知主循环退出 */
    DWORD        threadId;
    HWND         hiddenWnd;   /* 接收 taskkill WM_CLOSE */
    APP_CONFIG   cfg;         /* 钩子线程私有副本 */
    volatile LONG injecting;  /* 防重入标志 */
    volatile LONG quitFlag;
} HOOK_STATE;

static HOOK_STATE g_state;

/* ---------- 修饰键物理状态跟踪 (计算实时掩码) ---------- */

static UINT g_downMods[MODSEQ_MAX];
static int  g_downCount;

static BOOL is_mod_vk(UINT vk)
{
    switch (vk) {
    case VK_LCONTROL: case VK_RCONTROL:
    case VK_LSHIFT:   case VK_RSHIFT:
    case VK_LMENU:    case VK_RMENU:
    case VK_LWIN:     case VK_RWIN:
        return TRUE;
    }
    return FALSE;
}

static void track_mod_down(UINT vk)
{
    int i;
    if (!is_mod_vk(vk)) return;
    for (i = 0; i < g_downCount; ++i)
        if (g_downMods[i] == vk) return;
    if (g_downCount < MODSEQ_MAX) g_downMods[g_downCount++] = vk;
}

static void track_mod_up(UINT vk)
{
    int i;
    for (i = 0; i < g_downCount; ++i) {
        if (g_downMods[i] == vk) {
            g_downMods[i] = g_downMods[--g_downCount];
            return;
        }
    }
}

static DWORD current_mod_mask(void)
{
    DWORD m = 0;
    int i;
    for (i = 0; i < g_downCount; ++i) {
        switch (g_downMods[i]) {
        case VK_LCONTROL: case VK_RCONTROL: m |= KMOD_CTRL;  break;
        case VK_LSHIFT:   case VK_RSHIFT:   m |= KMOD_SHIFT; break;
        case VK_LMENU:    case VK_RMENU:    m |= KMOD_ALT;   break;
        case VK_LWIN:     case VK_RWIN:     m |= KMOD_WIN;   break;
        }
    }
    return m;
}

/* 物理修饰键 VK -> 修饰键位标志 */
static DWORD mod_flag_of(UINT vk)
{
    switch (vk) {
    case VK_LCONTROL: case VK_RCONTROL: return KMOD_CTRL;
    case VK_LSHIFT:   case VK_RSHIFT:   return KMOD_SHIFT;
    case VK_LMENU:    case VK_RMENU:    return KMOD_ALT;
    case VK_LWIN:     case VK_RWIN:     return KMOD_WIN;
    }
    return 0;
}

/* ---------- 合成键注入 ---------- */

static void push_key(INPUT *in, int *n, UINT vk, BOOL up)
{
    ZeroMemory(&in[*n], sizeof(INPUT));
    in[*n].type = INPUT_KEYBOARD;
    in[*n].ki.wVk = vk;
    in[*n].ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    in[*n].ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    ++*n;
}

/*
 * 注入一次完整映射:
 *   1. 对每个源修饰键位(Ctrl/Shift/Alt/Win), 若目标组合不需要而物理仍按着,
 *      先注入抬起
 *   2. 按下目标修饰键 -> 主键按下/抬起 -> 逆序抬起目标修饰键
 *   3. 恢复: 对仍被物理按住且被第1步抬起的源修饰键重新合成按下
 */
static void inject_mapping(DWORD srcMods, DWORD dstMods, UINT dstVk)
{
    INPUT in[32];
    int n = 0, i;
    UINT dstSeq[MODSEQ_MAX];
    int dstLen = 0;
    UINT releaseSeq[MODSEQ_MAX], restoreSeq[MODSEQ_MAX];
    int relLen = 0, resLen = 0;

    for (i = 0; i < 4; ++i) {
        DWORD bit = (DWORD)1 << i;
        if ((srcMods & bit) && !(dstMods & bit)) {
            /* 源有而目标无: 物理仍按着则临时抬起, 注入后恢复 */
            int j;
            for (j = 0; j < g_downCount; ++j) {
                if (mod_flag_of(g_downMods[j]) == bit) {
                    releaseSeq[relLen++] = g_downMods[j];
                    restoreSeq[resLen++] = g_downMods[j];
                    break;
                }
            }
        }
    }

    if (dstMods & KMOD_CTRL)  dstSeq[dstLen++] = VK_LCONTROL;
    if (dstMods & KMOD_SHIFT) dstSeq[dstLen++] = VK_LSHIFT;
    if (dstMods & KMOD_ALT)   dstSeq[dstLen++] = VK_LMENU;
    if (dstMods & KMOD_WIN)   dstSeq[dstLen++] = VK_LWIN;

    InterlockedIncrement(&g_state.injecting);

    /* 第一批: 抬起源多余修饰键 + 目标修饰键按下 + 主键按下 */
    for (i = 0; i < relLen; ++i) push_key(in, &n, releaseSeq[i], TRUE);
    for (i = 0; i < dstLen; ++i) push_key(in, &n, dstSeq[i], FALSE);
    push_key(in, &n, dstVk, FALSE);

    if (SendInput((UINT)n, in, sizeof(INPUT)) != (UINT)n)
        log_write("[hook] SendInput(1) failed, err=%lu\n", GetLastError());

    /* 主键保持 ~80ms: 确保任何应用/轮询能观察到按下状态
     * (低于低级钩子 300ms 超时, 安全) */
    Sleep(80);

    /* 第二批: 主键抬起 + 目标修饰键抬起 + 恢复源修饰键 */
    n = 0;
    push_key(in, &n, dstVk, TRUE);
    for (i = dstLen - 1; i >= 0; --i) push_key(in, &n, dstSeq[i], TRUE);
    for (i = resLen - 1; i >= 0; --i) push_key(in, &n, restoreSeq[i], FALSE);

    if (SendInput((UINT)n, in, sizeof(INPUT)) != (UINT)n)
        log_write("[hook] SendInput(2) failed, err=%lu\n", GetLastError());

    InterlockedDecrement(&g_state.injecting);
}

/* ---------- 钩子回调 ---------- */

static LRESULT CALLBACK low_level_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION) {
        KBDLLHOOKSTRUCT *kb = (KBDLLHOOKSTRUCT *)lp;
        BOOL up   = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
        BOOL down = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
        BOOL injected = (kb->flags & LLKHF_INJECTED) != 0;

        /* 本程序注入的合成键直接放行, 防止递归 */
        if (injected && g_state.injecting > 0)
            return CallNextHookEx(NULL, code, wp, lp);

        if (down) track_mod_down(kb->vkCode);
        if (up)   track_mod_up(kb->vkCode);

        if (down) {
            DWORD mask = current_mod_mask();
            int i;
            for (i = 0; i < g_state.cfg.ruleCount; ++i) {
                const MAP_RULE *r = &g_state.cfg.rules[i];
                if (kb->vkCode == r->srcVk && mask == r->srcMods) {
                    char a[CFG_MAX_LINE * 3];
                    log_w2a(r->srcText, a, sizeof(a));
                    if (r->blockOnly) {
                        /* 空映射: ",pass" 后缀表示不干预(等同禁用), 否则静默拦截 */
                        if (r->passthrough)
                            return CallNextHookEx(NULL, code, wp, lp);
                        log_write("[map] rule %s blocked (null mapping)\n", a);
                        return 1;
                    }
                    log_write("[map] rule %s triggered -> vk 0x%02X mods 0x%X\n",
                              a, r->dstVk, r->dstMods);
                    inject_mapping(r->srcMods, r->dstMods, r->dstVk);
                    if (r->passthrough)
                        return CallNextHookEx(NULL, code, wp, lp);
                    return 1; /* 拦截源键 */
                }
            }
            if (g_state.cfg.blockUnmapped)
                return 1;
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

/* ---------- 隐藏窗口 (接收 taskkill 的 WM_CLOSE) ---------- */

static LRESULT CALLBACK hidden_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
    case WM_ENDSESSION:
    case WM_QUERYENDSESSION:
        InterlockedExchange(&g_state.quitFlag, 1);
        SetEvent(g_state.quitEvent);
        if (msg == WM_QUERYENDSESSION) return 1;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static BOOL create_hidden_window(void)
{
    WNDCLASSW wc;
    static const WCHAR CLASS[] = L"KeymapHiddenWnd";

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = hidden_wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = CLASS;
    if (!RegisterClassW(&wc)) return FALSE;

    g_state.hiddenWnd = CreateWindowExW(0, CLASS, L"keymap", WS_OVERLAPPED,
                                        0, 0, 0, 0, HWND_MESSAGE, NULL,
                                        wc.hInstance, NULL);
    return g_state.hiddenWnd != NULL;
}

/* ---------- 工作线程 ---------- */

static DWORD WINAPI hook_thread(LPVOID param)
{
    MSG msg;
    HHOOK hook;

    (void)param;
    hook = SetWindowsHookExW(WH_KEYBOARD_LL, low_level_proc,
                             GetModuleHandleW(NULL), 0);
    if (!hook) {
        log_write("[hook] SetWindowsHookEx failed, err=%lu\n", GetLastError());
        SetEvent(g_state.readyEvent);
        return 1;
    }
    g_state.hook = hook;

    create_hidden_window(); /* 失败不影响钩子功能, 仅少了优雅退出通道 */
    SetEvent(g_state.readyEvent);

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_APP_RELOAD) {
            APP_CONFIG *newCfg = (APP_CONFIG *)msg.wParam;
            if (newCfg) {
                g_state.cfg = *newCfg;
                HeapFree(GetProcessHeap(), 0, newCfg);
                log_write("[hook] config reloaded\n");
            }
        } else if (msg.message == WM_APP_QUIT) {
            break;
        } else {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (g_state.hiddenWnd) {
        DestroyWindow(g_state.hiddenWnd);
        g_state.hiddenWnd = NULL;
    }
    if (g_state.hook) {
        UnhookWindowsHookEx(g_state.hook);
        g_state.hook = NULL;
    }
    log_write("[hook] thread exiting\n");
    return 0;
}

BOOL hook_start(APP_CONFIG *cfg)
{
    ZeroMemory(&g_state, sizeof(g_state));
    g_state.cfg = *cfg;
    g_state.readyEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_state.quitEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_state.readyEvent || !g_state.quitEvent) return FALSE;

    g_state.thread = CreateThread(NULL, 0, hook_thread, NULL, 0, &g_state.threadId);
    if (!g_state.thread) {
        log_write("[hook] CreateThread failed, err=%lu\n", GetLastError());
        return FALSE;
    }

    /* 等待钩子安装结果(最长5秒), 安装失败则回收线程 */
    WaitForSingleObject(g_state.readyEvent, 5000);
    if (!g_state.hook) {
        WaitForSingleObject(g_state.thread, 3000);
        CloseHandle(g_state.thread);
        g_state.thread = NULL;
        g_state.threadId = 0;
        return FALSE;
    }
    return TRUE;
}

HANDLE hook_quit_event(void)
{
    return g_state.quitEvent;
}

void hook_refresh(APP_CONFIG *cfg)
{
    APP_CONFIG *heap;
    if (!g_state.threadId) return;
    heap = (APP_CONFIG *)HeapAlloc(GetProcessHeap(), 0, sizeof(APP_CONFIG));
    if (!heap) return;
    *heap = *cfg;
    if (!PostThreadMessageW(g_state.threadId, WM_APP_RELOAD, (WPARAM)heap, 0))
        HeapFree(GetProcessHeap(), 0, heap); /* 线程已退出则回收 */
}

void hook_stop(void)
{
    if (!g_state.thread) return;
    PostThreadMessageW(g_state.threadId, WM_APP_QUIT, 0, 0);
    if (WaitForSingleObject(g_state.thread, 3000) == WAIT_TIMEOUT)
        TerminateThread(g_state.thread, 1);   /* 兜底强杀 */
    CloseHandle(g_state.thread);
    g_state.thread = NULL;
    g_state.threadId = 0;
    if (g_state.readyEvent) {
        CloseHandle(g_state.readyEvent);
        g_state.readyEvent = NULL;
    }
    if (g_state.quitEvent) {
        CloseHandle(g_state.quitEvent);
        g_state.quitEvent = NULL;
    }
    log_write("[hook] resources released\n");
}
