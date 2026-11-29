@echo off
rem ============================================
rem 编译脚本: MSVC (cl.exe) 或 MinGW-w64 (gcc)
rem -mwindows / SUBSYSTEM:WINDOWS => 无控制台窗口
rem ============================================
setlocal

where cl >nul 2>&1
if %errorlevel%==0 (
    cl /nologo /W4 /O2 /D_UNICODE /DUNICODE src\main.c src\config.c src\keymap.c src\hook.c src\log.c /Fe:key_shortcut_map.exe /link /SUBSYSTEM:WINDOWS user32.lib shell32.lib advapi32.lib
    goto :done
)

where gcc >nul 2>&1
if %errorlevel%==0 (
    gcc -O2 -Wall -municode -mwindows -o key_shortcut_map.exe src/main.c src/config.c src/keymap.c src/hook.c src/log.c -luser32 -lshell32
    goto :done
)

echo 未找到 cl 或 gcc, 请在 VS 开发者命令行或安装 MinGW-w64 后重试.

:done
endlocal
