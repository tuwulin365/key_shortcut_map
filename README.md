# key_shortcut_map

Windows 后台全局快捷键映射工具（纯 C，无界面、无控制台窗口）。读取 `config.ini` 中的规则，将源快捷键实时转换为目标快捷键输出，支持空映射（仅静默拦截）。

## 构建与运行

需要 MSVC 或 MinGW-w64：

```
build.bat
```

产出 `key_shortcut_map.exe`（GUI 子系统，运行无任何窗口）。首次运行时若 `config.ini` 不存在会自动在 exe 同目录创建默认模板。

自检模式（启动后立即走完整退出路径，验证钩子与线程资源释放）：

```
key_shortcut_map.exe --selftest
```

## 运行与退出

- 双击或开机自启运行，驻留后台，无窗口、不等待按键
- 单实例保护：重复启动直接退出
- 诊断日志写入 exe 同目录 `key_shortcut_map.log`（超 64KB 自动重新开始）
- 退出：`taskkill /IM key_shortcut_map.exe`（隐藏窗口收到 WM_CLOSE，走完整清理：卸载钩子 → 结束线程 → 关闭句柄）

## 配置格式

```ini
[MapRules]
Ctrl+Alt+K=Ctrl+C        ; 键=源组合, 值=目标组合
F1=Ctrl+Shift+P
F2=none                  ; 空映射: 静默拦截 F2, 不输出任何按键
F3=block                 ; 同上, block 是 none 的别名
Win+G=Alt+F4,pass        ; ",pass" = 映射后放行原键
```

支持修饰键 `Ctrl/Shift/Alt/Win`，主键支持 `A-Z 0-9 F1-F24` 与常用命名键（Enter、Esc、方向键等）。

**空映射语义**（明确且稳定）：
- 值为 `none` 或 `block`：截获源快捷键后仅静默拦截，不注入任何按键；修饰键物理状态不受影响，其他规则照常匹配
- `none,pass`：不拦截不注入（等效于临时禁用该规则）
- 注意 ini 中写 `键=`（等号后留空）不会生效——Windows INI API 会丢弃空值行，请显式写 `none`
- 与 `BlockUnmapped=1`（拦截所有未配置按键）正交：空映射规则仍优先匹配，`F2=none` 在两种模式下都只拦 F2

**注意：ini 文件须保存为 ANSI/ASCII 编码（不要带 UTF-8 BOM），否则 Windows 的 INI API 无法解析。**

## 架构

```
main.c ──► config.c ──► keymap.c
   │           │
   │           └──► log.c (keymap.log 文件日志)
   └──► hook.c ──► WH_KEYBOARD_LL 钩子线程 ──► SendInput 注入目标组合键
```

- `keymap.c`：组合键字符串解析（"Ctrl+Alt+K" → 修饰键标志 + VK 码）
- `config.c`：INI 读取（`GetPrivateProfileSectionW`，注意其返回 `\0` 分隔的双 null 终止格式）；文件不存在时自动写默认模板；值为 `none`/`block` 时标记为空映射规则
- `hook.c`：独立线程安装低级键盘钩子；回调中匹配 (vk, 修饰键掩码)，命中空映射规则直接 `return 1` 拦截（不注入），普通规则注入目标组合；隐藏窗口接收 taskkill 的 WM_CLOSE 实现优雅退出
- `main.c`：GUI 子系统入口、单实例互斥量、路径解析、事件等待
- `log.c`：文件日志（`key_shortcut_map.log`）。**不用 `_wfopen` 的 `ccs=UTF-8` 模式**（MinGW CRT 下只写 BOM 不写内容），宽字符经 `WideCharToMultiByte` 转 UTF-8 后输出

## 快捷键映射核心逻辑（正确性关键）

1. 钩子回调收到按键按下事件，用自行跟踪的修饰键物理状态计算实时掩码
2. `(vkCode, 掩码)` 与规则完全匹配 → 返回 1 拦截源键
3. **注入序列分两批 SendInput**：
   - 批次1：抬起源组合中"目标不需要"的物理修饰键（如 Ctrl+Alt+K→Ctrl+C 需临时抬 Alt）→ 按下目标修饰键 → 按下目标主键
   - 保持 80ms（确保应用轮询可观察；低于低级钩子 300ms 超时上限）
   - 批次2：抬起目标主键 → 逆序抬起目标修饰键 → 恢复仍被物理按住的源修饰键
4. `injecting` 标志 + `LLKHF_INJECTED` 检查防止合成键递归触发（但不排除其它程序的合成输入，否则软件键盘/远程桌面输入无法映射）

## 排查记录（映射不生效的已修复根因）

1. **源修饰键叠加污染**：注入目标组合前未释放源组合多余的物理修饰键，目标应用实际收到"源修饰键+目标组合"叠加 → 已按上述批次注入修复
2. **过度排除合成输入**：原代码对带 `LLKHF_INJECTED` 标志的按键一律跳过映射，导致远程桌面/软件键盘/自动化工具的输入永远不被映射 → 已改为仅排除本程序注入的合成键
3. **`ccs=UTF-8` 日志缺陷**：MinGW CRT 下 `_wfopen("..., ccs=UTF-8")` 只写 BOM 丢失全部内容，导致排查时误判执行流中断 → 改为普通模式 + 手动转 UTF-8
4. **GUI 子系统参数误判**：ShellExecute 启动时 `wWinMain` 的 `cmdLine` 会包含 exe 自身路径，被误当作 ini 路径 → 改用 `GetCommandLineW` 跳过 `argv[0]`，且 ini 参数必须是已存在的 `.ini` 文件

## 注意

- 低级键盘钩子回调必须快速返回，否则系统会静默移除钩子
- 目标程序（如游戏反作弊）以管理员运行时，本程序也需提权才能拦截其按键
