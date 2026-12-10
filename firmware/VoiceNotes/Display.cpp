#include "Display.h"

#include <Arduino.h>
#include <GxEPD2_BW.h>

namespace {
constexpr int DisplayPower = 6;
constexpr char Brand[] = "Aryaan Note";
constexpr int MenuTop = 72;
constexpr int MenuRowHeight = 40;
constexpr int MenuRowGap = 8;
constexpr size_t PreviewLimit = 240;

enum class Screen { Status, Menu, Recording };

struct Frame {
  Screen screen = Screen::Status;
  MenuItem selected = MenuItem::Note;
  const char *title = nullptr;
  char body[PreviewLimit + 1]{};
};

GxEPD2_BW<GxEPD2_154_D67, GxEPD2_154_D67::HEIGHT> display(GxEPD2_154_D67(11, 10, 9, 8));
QueueHandle_t screenQueue;

void queueFrame(Screen screen, MenuItem selected, const char *title, const char *body) {
  if (!screenQueue) return;
  Frame frame;
  frame.screen = screen;
  frame.selected = selected;
  frame.title = title;
  strlcpy(frame.body, body, sizeof(frame.body));
  xQueueOverwrite(screenQueue, &frame);
}

void drawText(const char *text, int x, int y, uint8_t size, uint16_t color) {
  display.setTextColor(color);
  display.setTextSize(size);
  display.setCursor(x, y);
  display.print(text);
}

void drawCentered(const char *text, int y, uint8_t size, uint16_t color) {
  const int width = static_cast<int>(strlen(text)) * 6 * size;
  drawText(text, (display.width() - width) / 2, y, size, color);
}

void drawMenuRow(const char *label, int y, bool selected) {
  constexpr int left = 16;
  constexpr int width = 168;
  if (selected) display.fillRect(left, y, width, MenuRowHeight, GxEPD_BLACK);
  else display.drawRect(left, y, width, MenuRowHeight, GxEPD_BLACK);
  drawText(label, 35, y + 9, 3, selected ? GxEPD_WHITE : GxEPD_BLACK);
  if (selected) display.fillCircle(165, y + MenuRowHeight / 2, 4, GxEPD_WHITE);
}

void drawMenu(const Frame &frame) {
  display.fillScreen(GxEPD_WHITE);
  display.drawCircle(27, 25, 11, GxEPD_BLACK);
  display.fillCircle(27, 25, 4, GxEPD_BLACK);
  drawText(Brand, 47, 18, 2, GxEPD_BLACK);
  drawText(frame.body, 16, 47, 2, GxEPD_BLACK);
  drawMenuRow("Note", MenuTop, frame.selected == MenuItem::Note);
  drawMenuRow("Sync", MenuTop + MenuRowHeight + MenuRowGap, frame.selected == MenuItem::Sync);
  drawCentered("SIDE: MOVE   PWR: SELECT", 183, 1, GxEPD_BLACK);
}

void drawRecording() {
  display.fillScreen(GxEPD_BLACK);
  drawCentered("REC", 15, 3, GxEPD_WHITE);
  display.drawCircle(100, 99, 48, GxEPD_WHITE);
  display.drawCircle(100, 99, 46, GxEPD_WHITE);
  display.fillCircle(100, 99, 22, GxEPD_WHITE);
  drawCentered("PWR to stop", 169, 2, GxEPD_WHITE);
}

void drawStatus(const Frame &frame) {
  display.fillScreen(GxEPD_WHITE);
  display.fillRect(0, 0, display.width(), 38, GxEPD_BLACK);
  drawCentered(Brand, 12, 2, GxEPD_WHITE);
  drawText(frame.title, 10, 51, 3, GxEPD_BLACK);
  display.setTextSize(2);

  constexpr size_t Columns = 15;
  constexpr int LastLine = 154;
  const char *line = frame.body;
  for (int y = 94; *line && y <= LastLine; y += 20) {
    size_t length = min(strlen(line), Columns);
    display.setCursor(10, y);
    if (y == LastLine && line[length]) {
      display.write(reinterpret_cast<const uint8_t *>(line), Columns - 3);
      display.print("...");
      break;
    }
    if (line[length] && line[length] != ' ') {
      size_t split = length;
      while (split > 0 && line[split] != ' ') --split;
      if (split > 0) length = split;
    }
    display.write(reinterpret_cast<const uint8_t *>(line), length);
    line += length;
    while (*line == ' ') ++line;
  }
  if (strcmp(frame.title, "Syncing") != 0 && strcmp(frame.title, "Flash") != 0) {
    drawCentered("PWR: MENU", 183, 1, GxEPD_BLACK);
  }
}

void screenTask(void *) {
  pinMode(DisplayPower, OUTPUT);
  digitalWrite(DisplayPower, LOW);
  delay(20);
  SPI.begin(12, -1, 13, 11);
  display.init(0);
  display.setTextWrap(false);

  Frame previous;
  Frame frame;
  while (xQueueReceive(screenQueue, &frame, portMAX_DELAY) == pdTRUE) {
    const bool sameMenu = frame.screen == Screen::Menu && previous.screen == Screen::Menu &&
                          strcmp(frame.body, previous.body) == 0;
    if (sameMenu && frame.selected == previous.selected) continue;
    if (sameMenu) display.setPartialWindow(16, MenuTop, 168, 2 * MenuRowHeight + MenuRowGap);
    else display.setFullWindow();

    display.firstPage();
    do {
      switch (frame.screen) {
        case Screen::Menu: drawMenu(frame); break;
        case Screen::Recording: drawRecording(); break;
        case Screen::Status: drawStatus(frame); break;
      }
    } while (display.nextPage());
    display.powerOff();
    previous = frame;
  }
  vTaskDelete(nullptr);
}
}  // namespace

void startDisplay() {
  screenQueue = xQueueCreate(1, sizeof(Frame));
  if (screenQueue && xTaskCreate(screenTask, "e-paper", 4096, nullptr, 1, nullptr) != pdPASS) {
    vQueueDelete(screenQueue);
    screenQueue = nullptr;
  }
}

void showMenu(MenuItem selected, const char *status) {
  Serial.printf("%s | Selected %s\n", status, selected == MenuItem::Note ? "Note" : "Sync");
  queueFrame(Screen::Menu, selected, nullptr, status);
}

void showRecording() {
  Serial.println("Recording | Tap PWR to stop. Max 30s.");
  queueFrame(Screen::Recording, MenuItem::Note, nullptr, "");
}

void show(const char *title, const char *body) {
  Serial.printf("%s | %s\n", title, body);
  queueFrame(Screen::Status, MenuItem::Note, title, body);
}
