#pragma once

#include <Arduino.h>

constexpr uint32_t SampleRate = 16000;
constexpr size_t MaxSamples = SampleRate * 30;

void setupAudioPower();
bool startMicrophone();
size_t readMicrophone(int16_t *samples, size_t capacity);
void stopMicrophone();
