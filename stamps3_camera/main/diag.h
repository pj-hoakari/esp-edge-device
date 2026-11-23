#pragma once
#include <stddef.h>
#include <stdint.h>
void diag_start(void);
void diag_note_sent(size_t bytes);
void diag_note_burst(uint32_t id);
