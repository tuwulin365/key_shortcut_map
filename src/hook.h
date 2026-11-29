#ifndef HOOK_H
#define HOOK_H

#include <windows.h>
#include "config.h"

/* 安装全局低级键盘钩子并启动工作线程, 成功返回 TRUE */
BOOL hook_start(APP_CONFIG *cfg);

/* 停止钩子线程并释放全部资源(幂等, 可安全重复调用) */
void hook_stop(void);

/* 通知钩子线程重新加载配置 */
void hook_refresh(APP_CONFIG *cfg);

/* 退出信号事件(隐藏窗口收到 WM_CLOSE 时置位), 供主循环等待; 可能返回 NULL */
HANDLE hook_quit_event(void);

#endif
