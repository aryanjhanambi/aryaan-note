#include <HTTPClient.h>
#include <LittleFS.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_random.h>
#include <memory>
#include <time.h>
#include <wav_header.h>

#include "Display.h"
#include "Microphone.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

extern const uint8_t CertificateBundleStart[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CertificateBundleEnd[] asm("_binary_x509_crt_bundle_end");

constexpr int MenuButtonPin = 0;  // Waveshare BOOT side button
constexpr int PowerButtonPin = 18;
constexpr int BatteryLatch = 17;
constexpr char Outbox[] = "/outbox";
constexpr char TempFile[] = "/capture.tmp";
constexpr size_t MinSamples = SampleRate * 3 / 10;
constexpr size_t FlashBufferSamples = 4096 / sizeof(int16_t);

class Button {
 public:
  explicit Button(int pin) : pin(pin) {}

  void begin() {
    pinMode(pin, INPUT_PULLUP);
    reset();
  }

  void reset() {
    sampledLevel = stableLevel = digitalRead(pin);
    changedAt = millis();
  }

  bool pressed() {
    const uint32_t now = millis();
    const int level = digitalRead(pin);
    if (level != sampledLevel) {
      sampledLevel = level;
      changedAt = now;
    }
    if (level == stableLevel || now - changedAt < 20) return false;
    stableLevel = level;
    return level == LOW;
  }

 private:
  const int pin;
  int sampledLevel = HIGH;
  int stableLevel = HIGH;
  uint32_t changedAt = 0;
};

Button powerButton(PowerButtonPin);
Button menuButton(MenuButtonPin);
String pendingPath;
bool storageReady = false;
bool showingResult = false;
MenuItem selectedItem = MenuItem::Note;

bool mountOutbox() {
  Preferences settings;
  if (!settings.begin("voice-notes", false)) return false;
  const bool initialized = settings.getBool("initialized", false);
  const bool mounted = LittleFS.begin(!initialized);
  if (mounted && !initialized && !settings.putBool("initialized", true)) {
    settings.end();
    return false;
  }
  settings.end();
  if (!mounted || (!LittleFS.exists(Outbox) && !LittleFS.mkdir(Outbox))) return false;

  // A file still at TempFile was interrupted before it was committed.
  if (LittleFS.exists(TempFile) && !LittleFS.remove(TempFile)) return false;
  File directory = LittleFS.open(Outbox);
  if (!directory || !directory.isDirectory()) return false;
  File recording = directory.openNextFile();
  if (recording) pendingPath = recording.path();
  return true;
}

String newRecordingPath() {
  uint8_t random[16];
  esp_fill_random(random, sizeof(random));
  random[6] = (random[6] & 0x0f) | 0x40;
  random[8] = (random[8] & 0x3f) | 0x80;
  char path[49];
  snprintf(path, sizeof(path),
           "/outbox/%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x.wav",
           random[0], random[1], random[2], random[3], random[4], random[5], random[6], random[7],
           random[8], random[9], random[10], random[11], random[12], random[13], random[14], random[15]);
  return path;
}

bool writeWavHeader(File &file, size_t count) {
  const size_t dataBytes = count * sizeof(int16_t);
  const pcm_wav_header_t header = PCM_WAV_HEADER_DEFAULT(dataBytes, 16, SampleRate, 1);
  return file.seek(0) && file.write(reinterpret_cast<const uint8_t *>(&header), sizeof(header)) == sizeof(header);
}

bool writeSamples(File &file, const int16_t *samples, size_t count) {
  if (count == 0) return true;
  const size_t bytes = count * sizeof(int16_t);
  return file.write(reinterpret_cast<const uint8_t *>(samples), bytes) == bytes;
}

bool commitRecording(File &file, size_t count) {
  const bool finalized = writeWavHeader(file, count);
  file.close();
  if (!finalized) return false;
  const String path = newRecordingPath();
  if (!LittleFS.rename(TempFile, path)) return false;
  pendingPath = path;
  return true;
}

bool capture() {
  size_t capacity = MaxSamples;
  std::unique_ptr<int16_t, decltype(&free)> buffer(
      static_cast<int16_t *>(ps_malloc(capacity * sizeof(int16_t))), &free);
  if (!buffer) {
    // Keep writes small so the I2S DMA buffers can absorb flash write delays.
    capacity = FlashBufferSamples;
    buffer.reset(static_cast<int16_t *>(malloc(capacity * sizeof(int16_t))));
    Serial.println("PSRAM unavailable. Recording directly to internal flash.");
  }
  int16_t *samples = buffer.get();
  if (!samples) {
    show("Memory", "Restart the board and try again.");
    return false;
  }

  File file = LittleFS.open(TempFile, FILE_WRITE);
  if (!file || !writeWavHeader(file, 0)) {
    file.close();
    LittleFS.remove(TempFile);
    show("Save error", "Check internal flash and try again.");
    return false;
  }

  powerButton.reset();
  if (!startMicrophone()) {
    file.close();
    LittleFS.remove(TempFile);
    show("Mic error", "Check the board and USB log.");
    return false;
  }

  showRecording();
  size_t count = 0;
  size_t buffered = 0;
  int peak = 0;
  bool readFailed = false;
  bool writeFailed = false;
  while (count < MaxSamples && !powerButton.pressed()) {
    const size_t room = min(capacity - buffered, MaxSamples - count);
    const size_t received = readMicrophone(samples + buffered, room);
    if (received == 0) {
      readFailed = true;
      break;
    }
    for (size_t i = 0; i < received; ++i) {
      peak = max(peak, abs(static_cast<int>(samples[buffered + i])));
    }
    count += received;
    buffered += received;
    if (buffered == capacity && count < MaxSamples) {
      if (!writeSamples(file, samples, buffered)) {
        writeFailed = true;
        break;
      }
      buffered = 0;
    }
  }
  stopMicrophone();

  Serial.printf("Captured %u samples. Peak %d of 32768.\n", static_cast<unsigned>(count), peak);
  if (!writeFailed && count >= MinSamples && writeSamples(file, samples, buffered) && commitRecording(file, count)) {
    return true;
  }
  file.close();
  LittleFS.remove(TempFile);
  if (writeFailed || count >= MinSamples) show("Save error", "Check internal flash and try again.");
  else if (readFailed) show("Mic error", "Audio stopped unexpectedly. Try again.");
  else show("Too short", "Record a little longer.");
  return false;
}

bool connectForUpload() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  const uint32_t wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 12000) delay(100);
  if (WiFi.status() != WL_CONNECTED) return false;

  if (time(nullptr) >= 1700000000) return true;
  configTime(0, 0, "time.google.com", "pool.ntp.org");
  const uint32_t timeStart = millis();
  while (time(nullptr) < 1700000000 && millis() - timeStart < 8000) delay(100);
  return time(nullptr) >= 1700000000;
}

bool uploadRecording(String &preview) {
  File recording = LittleFS.open(pendingPath);
  if (!recording || recording.size() <= sizeof(pcm_wav_header_t)) return false;

  const String id = pendingPath.substring(sizeof(Outbox), pendingPath.length() - 4);
  const String endpoint = String("https://") + SUPABASE_PROJECT_REF + ".supabase.co/functions/v1/voice-note";
  NetworkClientSecure client;
  client.setCACertBundle(CertificateBundleStart, CertificateBundleEnd - CertificateBundleStart);
  HTTPClient https;
  if (!https.begin(client, endpoint)) return false;
  https.setConnectTimeout(7000);
  https.setTimeout(65000);
  const char *responseHeaders[] = {"X-Note-Id"};
  https.collectHeaders(responseHeaders, 1);
  https.addHeader("Content-Type", "audio/wav");
  https.addHeader("apikey", SUPABASE_PUBLISHABLE_KEY);
  https.addHeader("X-Voice-Note-Token", VOICE_NOTE_TOKEN);
  https.addHeader("X-Note-Id", id);
  int status = https.sendRequest("POST", &recording, recording.size());
  const bool accepted = status == HTTP_CODE_OK && https.header("X-Note-Id") == id;
  if (accepted) preview = https.getString();
  Serial.printf("Upload result for %s: %d\n", id.c_str(), status);
  https.end();
  return accepted;
}

void syncPending() {
  if (!*WIFI_SSID || !*SUPABASE_PROJECT_REF || !*SUPABASE_PUBLISHABLE_KEY || !*VOICE_NOTE_TOKEN) {
    show("Saved", "In flash. Set up Wi-Fi and Supabase.");
    return;
  }
  show("Syncing", "Sending the saved recording to Supabase.");
  String preview;
  const bool connected = connectForUpload();
  const bool uploaded = connected && uploadRecording(preview);
  WiFi.mode(WIFI_OFF);
  if (!uploaded) {
    show("Offline", connected ? "Saved. Upload failed. Try Sync again." : "Saved. Check Wi-Fi and try Sync again.");
    return;
  }
  if (!LittleFS.remove(pendingPath)) {
    show("Synced", "Choose Sync to retry flash cleanup.");
    return;
  }
  pendingPath = "";
  show("Synced", preview.length() ? preview.c_str() : "Open Supabase for the full note.");
}

void openMenu() {
  showingResult = false;
  const bool hasPending = pendingPath.length() > 0;
  selectedItem = hasPending ? MenuItem::Sync : MenuItem::Note;
  showMenu(selectedItem, hasPending ? "1 note saved" : "Ready");
}

void selectMenuItem() {
  if (selectedItem == MenuItem::Sync) {
    if (pendingPath.length()) {
      syncPending();
      showingResult = true;
    } else {
      showMenu(selectedItem, "No saved note");
    }
  } else if (pendingPath.length()) {
    selectedItem = MenuItem::Sync;
    showMenu(selectedItem, "Sync to clear");
  } else if (capture()) {
    openMenu();
  } else {
    showingResult = true;
  }
  powerButton.reset();
  menuButton.reset();
}

void setup() {
  pinMode(BatteryLatch, OUTPUT);
  digitalWrite(BatteryLatch, HIGH);
  powerButton.begin();
  menuButton.begin();
  Serial.begin(115200);
  setupAudioPower();
  startDisplay();

  storageReady = mountOutbox();
  if (!storageReady) show("Flash", "Check the partition scheme and USB log.");
  else openMenu();
}

void loop() {
  const bool select = powerButton.pressed();
  const bool move = menuButton.pressed();
  if (storageReady && (select || move)) {
    if (showingResult) {
      openMenu();
    } else if (select) {
      selectMenuItem();
    } else {
      selectedItem = selectedItem == MenuItem::Note ? MenuItem::Sync : MenuItem::Note;
      showMenu(selectedItem, pendingPath.length() ? "1 note saved" : "Ready");
    }
  }
  delay(10);
}
