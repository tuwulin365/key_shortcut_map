#ifndef LOG_H
#define LOG_H

#include <windows.h>
#include <stddef.h>

void log_init(LPCWSTR dir);          /* dir 为 NULL 时写 exe 同目录 */
void log_write(const char *fmt, ...);
void log_flush(void);
void log_w2a(const WCHAR *src, char *dst, size_t dstBytes); /* 宽串转UTF-8供%s */

#endif
