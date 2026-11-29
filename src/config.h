#ifndef CONFIG_H
#define CONFIG_H

#include <windows.h>
#include "keymap.h"

#define CFG_MAX_RULES   256
#define CFG_MAX_LINE    512
#define CFG_MAX_PATH    MAX_PATH

/* 一条映射规则 */
typedef struct {
    WCHAR srcText[CFG_MAX_LINE]; /* 原始配置串, 调试用 */
    DWORD srcMods;               /* 源修饰键 MK_* 位组合 */
    UINT  srcVk;                 /* 源主键 */
    DWORD dstMods;               /* 目标修饰键 MK_* 位组合 */
    UINT  dstVk;                 /* 目标主键 */
    BOOL  passthrough;           /* TRUE=触发后同时放行原键 */
    BOOL  blockOnly;             /* TRUE=空映射: 静默拦截, 不注入任何键 */
} MAP_RULE;

/* 全局配置 */
typedef struct {
    MAP_RULE rules[CFG_MAX_RULES];
    int ruleCount;
    BOOL blockUnmapped;          /* 保留项: 未匹配时是否拦截(默认FALSE) */
    BOOL reloadOnChange;         /* 保留项 */
} APP_CONFIG;

/* 读取并解析 ini, 失败返回 FALSE 并写日志到 stderr */
BOOL config_load(LPCWSTR iniPath, APP_CONFIG *cfg);

#endif
