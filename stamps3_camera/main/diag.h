#pragma once
#include <stddef.h>
#include <stdint.h>
#define DIAG_REPORT_MAX 448
void diag_start(void);
int diag_report(char *out, size_t size);
void diag_note_sent(size_t bytes);
void diag_note_burst(uint32_t id);
