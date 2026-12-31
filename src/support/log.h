/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

void OpenLog(const char *path);

/* printf format. Lines need their own "\n". */
void Log(const char *format, ...) __attribute__((format(gnu_printf, 1, 2)));
