// ---------------------------------------------------------------------------
// RF Helmet Intercom: half-duplex group voice over nRF24L01
//
// Audio path (digital):
//   mic -> ADC 8 kHz -> DC removal + gain -> 8-bit PCM -> 32-byte packets
//   -> nRF24L01 broadcast (no ACK, so every helmet in the group hears it)
//   -> jitter buffer -> DAC 8 kHz -> PAM8403 -> helmet speaker
//
// Timing: a hardware timer fires at SAMPLE_RATE_HZ and wakes a high-priority
// audio task (ADC/DAC calls are not ISR-safe on Arduino-ESP32 3.x). The radio
// is handled in loop(). Single-producer/single-consumer ring buffers connect them.
//
// Needs: Arduino-ESP32 core 3.x, "RF24" library by TMRh20.
// ---------------------------------------------------------------------------
#include <SPI.h>
#include <RF24.h>
#include "config.h"

// ---------- lock-free ring buffer (one writer, one reader) ----------
template <size_t N>
struct Ring {
  volatile uint32_t head = 0, tail = 0;
  uint8_t buf[N];
  size_t level() const { return head - tail; }
  bool push(uint8_t v) {
    if (level() >= N) return false;
    buf[head % N] = v;
    head = head + 1;
    return true;
  }
  bool pop(uint8_t &v) {
    if (level() == 0) return false;
    v = buf[tail % N];
    tail = tail + 1;
    return true;
  }
  void clear() { tail = head; }
};

Ring<1024> txRing;    // mic samples waiting to be sent
Ring<2048> playRing;  // received samples waiting to be played

RF24 radio(PIN_NRF_CE, PIN_NRF_CSN);
TaskHandle_t audioTaskHandle = nullptr;
hw_timer_t *sampleTimer = nullptr;

volatile bool transmitting = false;
volatile bool playing = false;
volatile uint16_t micLevel = 0;    // short-term peak, used for VOX

uint8_t txSeq = 0;
uint32_t voxUntil = 0;
uint32_t packetsSent = 0, packetsReceived = 0, packetsLost = 0;
int lastRxSeq[256];

// ---------- audio ----------
void ARDUINO_ISR_ATTR onSampleTimer() {
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(audioTaskHandle, &woken);
  portYIELD_FROM_ISR(woken);
}

void audioTask(void *) {
  int32_t dc = 2048 << 8;  // running DC estimate, Q8
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    // Always sample the mic so VOX can trigger.
    int32_t raw = analogRead(PIN_MIC);          // 0..4095
    dc += ((raw << 8) - dc) >> 10;              // slow high-pass to remove bias
    int32_t ac = raw - (dc >> 8);
    int32_t s = 128 + ((ac * MIC_GAIN) >> 4);   // 12-bit -> 8-bit with gain
    s = constrain(s, 0, 255);
    uint16_t mag = abs(ac);
    micLevel = mag > micLevel ? mag : micLevel - (micLevel >> 6);

    if (transmitting) {
      txRing.push((uint8_t)s);
      dacWrite(PIN_SPEAKER_DAC, 128);           // keep own speaker quiet
      continue;
    }

    // Playback with a small jitter buffer.
    if (!playing && playRing.level() >= PREBUFFER_SAMPLES) playing = true;
    uint8_t out = 128;
    if (playing && !playRing.pop(out)) {
      playing = false;                          // underrun: wait to refill
      out = 128;
    }
    dacWrite(PIN_SPEAKER_DAC, out);
  }
}

// ---------- radio ----------
void setupRadio() {
  if (!radio.begin()) {
    Serial.println("nRF24L01 not responding: check wiring and 3.3 V supply");
    while (true) delay(1000);
  }
  radio.setChannel(RF_CHANNEL);
  radio.setDataRate(RF24_2MBPS);
  radio.setPALevel(RF24_PA_HIGH);
  radio.setAutoAck(false);          // broadcast: no ACK, many listeners
  radio.disableDynamicPayloads();
  radio.setPayloadSize(32);
  radio.setCRCLength(RF24_CRC_16);
  radio.openWritingPipe(GROUP_ADDRESS);
  radio.openReadingPipe(1, GROUP_ADDRESS);
  radio.startListening();
}

void startTalking() {
  transmitting = true;
  txRing.clear();
  playRing.clear();
  playing = false;
  radio.stopListening();
  digitalWrite(PIN_LED, HIGH);
}

void stopTalking() {
  transmitting = false;
  radio.startListening();
  digitalWrite(PIN_LED, LOW);
}

void sendPending() {
  while (txRing.level() >= SAMPLES_PER_PKT) {
    uint8_t pkt[32];
    pkt[0] = HELMET_ID;
    pkt[1] = txSeq++;
    for (int i = 0; i < SAMPLES_PER_PKT; i++) txRing.pop(pkt[2 + i]);
    radio.write(pkt, sizeof(pkt));
    packetsSent++;
  }
}

void receivePending() {
  uint8_t pkt[32];
  while (radio.available()) {
    radio.read(pkt, sizeof(pkt));
    uint8_t sender = pkt[0], seq = pkt[1];
    if (sender == HELMET_ID) continue;
    packetsReceived++;

    // Fill a lost packet with silence so timing stays right.
    int expected = (lastRxSeq[sender] + 1) & 0xFF;
    if (lastRxSeq[sender] >= 0 && seq != expected) {
      int gap = (seq - expected) & 0xFF;
      packetsLost += gap;
      if (gap <= 3)
        for (int i = 0; i < gap * SAMPLES_PER_PKT; i++) playRing.push(128);
    }
    lastRxSeq[sender] = seq;

    for (int i = 0; i < SAMPLES_PER_PKT; i++) playRing.push(pkt[2 + i]);
  }
}

// ---------- main ----------
void setup() {
  Serial.begin(115200);
  pinMode(PIN_PTT, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_MIC, ADC_11db);
  dacWrite(PIN_SPEAKER_DAC, 128);
  for (int i = 0; i < 256; i++) lastRxSeq[i] = -1;

  setupRadio();

  xTaskCreatePinnedToCore(audioTask, "audio", 4096, nullptr, configMAX_PRIORITIES - 1, &audioTaskHandle, 0);
  sampleTimer = timerBegin(1000000);                              // 1 MHz tick
  timerAttachInterrupt(sampleTimer, &onSampleTimer);
  timerAlarm(sampleTimer, 1000000 / SAMPLE_RATE_HZ, true, 0);     // 125 us

  Serial.printf("Helmet %d ready on channel %d\n", HELMET_ID, RF_CHANNEL);
}

void loop() {
  bool ptt = digitalRead(PIN_PTT) == LOW;
  bool vox = false;
#if VOX_THRESHOLD > 0
  if (micLevel > VOX_THRESHOLD) voxUntil = millis() + VOX_HANG_MS;
  vox = millis() < voxUntil;
#endif
  bool wantTalk = ptt || vox;

  if (wantTalk && !transmitting) startTalking();
  if (!wantTalk && transmitting) stopTalking();

  if (transmitting) sendPending();
  else receivePending();

  static uint32_t lastStats = 0;
  if (millis() - lastStats > 5000) {
    lastStats = millis();
    Serial.printf("tx %lu  rx %lu  lost %lu  buffer %u\n",
                  packetsSent, packetsReceived, packetsLost, (unsigned)playRing.level());
  }
}
