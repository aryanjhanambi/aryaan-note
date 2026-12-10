#include "Microphone.h"

#include <ESP_I2S.h>
#include <Wire.h>

namespace {
constexpr int AudioPower = 42;
constexpr int SpeakerEnable = 46;
constexpr uint8_t CodecAddress = 0x18;
I2SClass i2s;

bool writeCodec(uint8_t address, uint8_t value) {
  Wire.beginTransmission(CodecAddress);
  Wire.write(address);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool configureCodec() {
  // ES8311 ADC setup follows the Waveshare Audio_Test codec configuration
  // for 16 kHz Philips I2S, 16-bit samples and a 4.096 MHz external MCLK.
  writeCodec(0x44, 0x08);  // The first write after power-up can be missed.
  const uint8_t registers[][2] = {
      {0x44, 0x08}, {0x01, 0x30},  // I2C noise immunity and initial clocks
      {0x0b, 0x00}, {0x0c, 0x00}, {0x10, 0x1f}, {0x11, 0x7f},
      {0x00, 0x80}, {0x01, 0x3f},  // Slave mode, external MCLK
      {0x02, 0x00}, {0x03, 0x10}, {0x04, 0x20}, {0x05, 0x00},
      {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xff},  // Clock dividers
      {0x09, 0x4c}, {0x0a, 0x0c},  // Disable DAC input, enable 16-bit ADC output
      {0x13, 0x10}, {0x1b, 0x0a}, {0x1c, 0x6a},
      {0x17, 0xbf}, {0x0e, 0x02}, {0x12, 0x00}, {0x14, 0x1a},
      {0x0d, 0x01}, {0x15, 0x40}, {0x16, 0x05},  // Analog mic, 30 dB gain
      {0x37, 0x08}, {0x45, 0x00},
  };
  for (const auto &reg : registers) {
    if (!writeCodec(reg[0], reg[1])) {
      Serial.printf("ES8311 register 0x%02x did not acknowledge.\n", reg[0]);
      return false;
    }
  }
  return true;
}
}  // namespace

void setupAudioPower() {
  pinMode(AudioPower, OUTPUT);
  digitalWrite(AudioPower, HIGH);
  pinMode(SpeakerEnable, OUTPUT);
  digitalWrite(SpeakerEnable, LOW);
}

bool startMicrophone() {
  digitalWrite(AudioPower, LOW);
  delay(15);
  i2s.setPins(15, 38, -1, 16, 14);  // BCLK, WS, unused DAC, ADC, MCLK
  i2s.setTimeout(100);
  if (!Wire.begin(47, 48, 100000) ||
      !i2s.begin(I2S_MODE_STD, SampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO) ||
      !configureCodec()) {
    stopMicrophone();
    return false;
  }

  // Drain the DMA buffers while the mic bias and ADC settle.
  int16_t discard[256];
  for (int i = 0; i < 12; ++i) {
    if (i2s.readBytes(reinterpret_cast<char *>(discard), sizeof(discard)) != sizeof(discard)) {
      stopMicrophone();
      return false;
    }
  }
  return true;
}

size_t readMicrophone(int16_t *samples, size_t capacity) {
  int16_t stereo[512];
  const size_t frames = min(capacity, sizeof(stereo) / (2 * sizeof(int16_t)));
  const size_t bytes = i2s.readBytes(reinterpret_cast<char *>(stereo), frames * 2 * sizeof(int16_t));
  const size_t captured = bytes / (2 * sizeof(int16_t));
  for (size_t frame = 0; frame < captured; ++frame) {
    samples[frame] = stereo[2 * frame];
  }
  return captured;
}

void stopMicrophone() {
  i2s.end();
  Wire.end();
  digitalWrite(AudioPower, HIGH);
}
