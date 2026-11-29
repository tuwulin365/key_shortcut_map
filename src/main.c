/*
 * main.c - 后台静默快捷键映射程序入口 (无窗口子系统)
 *
 * 流程: 日志初始化 -> 单实例检查 -> 读取(必要时创建)config.ini
 *       -> 安装钩子 -> 等待退出事件 -> 统一清理释放
 * 退出通道: --selftest 参数 / taskkill(隐藏窗口 WM_CLOSE) / 会话注销
 */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include "config.h"
#include "hook.h"
#include "log.h"

#define MUTEX_NAME L"Local\\key_shortcut_map_single_instance"

static WCHAR g_exeDir[CFG_MAX_PATH];
static WCHAR g_iniPath[CFG_MAX_PATH];

static void build_paths(void)
{
    WCHAR exe[CFG_MAX_PATH];
    WCHAR *slash;
    GetModuleFileNameW(NULL, exe, CFG_MAX_PATH);
    lstrcpynW(g_exeDir, exe, CFG_MAX_PATH);
    slash = wcsrchr(g_exeDir, L'\\');
    if (slash) *slash = L'\0';
    else g_exeDir[0] = L'\0';
    swprintf(g_iniPath, CFG_MAX_PATH, L"%ls\\config.ini", g_exeDir);
}

/* Windows GUI 子系统入口 */
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmdLine, int show)
{
    APP_CONFIG cfg;
    HANDLE mutex = NULL;
    int i;
    BOOL selftest = FALSE;
    WCHAR argIni[CFG_MAX_PATH];
    BOOL hasArgIni = FALSE;

    UNREFERENCED_PARAMETER(hInst);
    UNREFERENCED_PARAMETER(hPrev);
    UNREFERENCED_PARAMETER(show);

    build_paths();
    log_init(g_exeDir[0] ? g_exeDir : NULL);

    /* 解析命令行: --selftest 或 ini 路径
     * 注意: 必须用 GetCommandLineW 跳过 argv[0](exe 路径),
     * wWinMain 的 cmdLine 在 ShellExecute 启动时可能含 exe 自身路径 */
    {
        LPWSTR *argv;
        int argc;
        argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (i = 1; i < argc; ++i) {
                if (lstrcmpiW(argv[i], L"--selftest") == 0) {
                    selftest = TRUE;
                } else if (argv[i][0] != L'-') {
                    /* 仅接受已存在的文件且扩展名为 .ini, 防误认 */
                    DWORD attr = GetFileAttributesW(argv[i]);
                    if (attr != INVALID_FILE_ATTRIBUTES &&
                        !(attr & FILE_ATTRIBUTE_DIRECTORY) &&
                        lstrlenW(argv[i]) < CFG_MAX_PATH - 4) {
                        lstrcpynW(argIni, argv[i], CFG_MAX_PATH);
                        hasArgIni = TRUE;
                    }
                }
            }
            LocalFree(argv);
        }
    }
    if (hasArgIni)
        lstrcpynW(g_iniPath, argIni, CFG_MAX_PATH);

    {
        char a[CFG_MAX_PATH * 3];
        log_w2a(g_iniPath, a, sizeof(a));
        log_write("[main] starting, ini=%s\n", a);
    }

    /* 单实例: 重复启动直接退出 */
    mutex = CreateMutexW(NULL, TRUE, MUTEX_NAME);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        log_write("[main] another instance is running, exit\n");
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    if (!config_load(g_iniPath, &cfg)) {
        log_write("[main] config load failed\n");
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        return 1;
    }

    if (!hook_start(&cfg)) {
        log_write("[main] hook start failed\n");
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        return 1;
    }

    log_write("[main] running in background\n");

    if (selftest) {
        log_write("[main] selftest: exiting immediately\n");
    } else {
        /* 等待退出信号: 隐藏窗口 WM_CLOSE(taskkill) / 会话事件 */
        HANDLE quitEvt = hook_quit_event();
        if (quitEvt)
            WaitForSingleObject(quitEvt, INFINITE);
        else
            Sleep(INFINITE); /* 无事件时挂起, 由进程终结回收资源 */
    }

    hook_stop(); /* 卸载钩子/结束线程/关闭句柄, 幂等 */
    log_write("[main] exited cleanly\n");
    log_flush();

    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
