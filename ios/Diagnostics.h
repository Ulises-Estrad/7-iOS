#pragma once
void SevenBeginDiagnostics(void);
void SevenLog(const char *format, ...) __attribute__((format(printf, 1, 2)));
