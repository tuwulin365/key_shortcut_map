/*
 * log.c - 文件日志 (keymap.log, exe 同目录)
 * 无控制台窗口模式下唯一的诊断输出口。
 * 追加写, 每条 fflush, 超过 64KB 重新开始防止无限增长。
 * 注意: 不用 _wfopen 的 "ccs=UTF-8" 模式, MinGW CRT 下该模式有缺陷
 * (只写 BOM, 后续写入丢失), 宽字符经 log_w2a 转 UTF-8 后输出。
 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "log.h"

#define LOG_MAX_BYTES (64 * 1024)

static FILE *g_log;
static CRITICAL_SECTION g_cs;
static BOOL g_inited;

/* 宽字符串 -> UTF-8 (窄缓冲), 供 %s 输出 */
void log_w2a(const WCHAR *src, char *dst, size_t dstBytes)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)dstBytes, NULL, NULL);
    if (n <= 0) { if (dstBytes > 0) dst[0] = '\0'; }
}

void log_init(LPCWSTR dir)
{
    WCHAR path[MAX_PATH + 32];
    WIN32_FILE_ATTRIBUTE_DATA fa;

    InitializeCriticalSection(&g_cs);

    if (dir && *dir) {
        swprintf(path, MAX_PATH + 32, L"%ls\\key_shortcut_map.log", dir);
    } else {
        WCHAR exe[MAX_PATH];
        WCHAR *slash;
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        slash = wcsrchr(exe, L'\\');
        if (slash) *slash = L'\0';
        swprintf(path, MAX_PATH + 32, L"%ls\\key_shortcut_map.log", exe);
    }

    /* 超过上限则重新开始, 避免长期驻留日志无限增长 */
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &fa) &&
        fa.nFileSizeLow > LOG_MAX_BYTES)
        DeleteFileW(path);

    g_log = _wfopen(path, L"a");   /* 普通模式, 字节直写 */
    g_inited = TRUE;
    if (!g_log) return;

    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(g_log, "==== keymap started %04u-%02u-%02u %02u:%02u:%02u ====\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        fflush(g_log);
    }
}

void log_write(const char *fmt, ...)
{
    va_list ap;
    if (!g_inited || !g_log) return;
    EnterCriticalSection(&g_cs);
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
    LeaveCriticalSection(&g_cs);
}

void log_flush(void)
{
    if (g_log) fflush(g_log);
}
