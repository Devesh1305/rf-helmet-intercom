#pragma once
// ---------------------------------------------------------------------------
// RF Helmet Intercom: build-time configuration
// Target: ESP32 (Arduino core 3.x) + nRF24L01(+PA/LNA)
// ---------------------------------------------------------------------------

// Every helmet in a group must use the same channel and address.
#define RF_CHANNEL        90          // 2.490 GHz, above most Wi-Fi traffic
static const uint8_t GROUP_ADDRESS[5] = {'H', 'L', 'M', 'T', '1'};

// Give each helmet a different ID (1..254).
#define HELMET_ID         1

// --- nRF24L01 (VSPI: SCK 18, MISO 19, MOSI 23) ---
#define PIN_NRF_CE        4
#define PIN_NRF_CSN       5

// --- Audio ---
#define PIN_MIC           34          // MAX9814 OUT -> ADC1 (input-only pin)
#define PIN_SPEAKER_DAC   25          // DAC1 -> PAM8403 IN
#define PIN_PTT           27          // push-to-talk button to GND (internal pull-up)
#define PIN_LED           2           // on while transmitting

#define SAMPLE_RATE_HZ    8000        // telephone-quality voice
#define SAMPLES_PER_PKT   30          // 2-byte header + 30 samples = 32-byte payload
#define MIC_GAIN          2           // digital gain on top of the MAX9814 AGC
#define PREBUFFER_SAMPLES 240         // 30 ms of jitter buffer before playback starts

// Voice-activated transmit (VOX): send without holding the button when the
// mic level stays above this threshold. Set to 0 to use push-to-talk only.
#define VOX_THRESHOLD     0
#define VOX_HANG_MS       600
