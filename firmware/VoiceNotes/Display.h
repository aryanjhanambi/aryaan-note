#pragma once

#include <stdint.h>

enum class MenuItem : uint8_t { Note, Sync };

void startDisplay();
void showMenu(MenuItem selected, const char *status);
void showRecording();
void show(const char *title, const char *body);
