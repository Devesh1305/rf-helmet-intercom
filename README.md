# RF Helmet Intercom

Short-range rider-to-rider voice communication between motorcycle helmets, using an **ESP32** and an **nRF24L01** 2.4 GHz radio. Any number of helmets on the same channel form a group: one rider talks and everyone else hears.

> Completed hardware project, with firmware rewritten and documented in 2026.

## How it works

```
 TALKING HELMET                                        LISTENING HELMETS
 mic ─► MAX9814 ─► ESP32 ADC (8 kHz) ─► 8-bit PCM ─┐
                                                   │  nRF24L01, 2 Mbps,
                                                   └─► broadcast, no ACK ─► jitter buffer
                                                                       ─► ESP32 DAC ─► PAM8403 ─► speaker
```

- **Digital audio.** The mic is sampled at 8 kHz, which is telephone-quality voice. A slow high-pass filter removes the DC bias, gain is applied, and each sample is reduced to 8 bits.
- **Packets.** Each 32-byte nRF24 payload carries a helmet ID, a sequence number and 30 samples (3.75 ms of audio). That's about 267 packets/s, well within the 2 Mbps link.
- **Group broadcast.** Auto-ACK is off, so a single transmission reaches every helmet listening on the same address. A lost packet is replaced with silence so playback timing stays correct.
- **Jitter buffer.** Playback starts once 30 ms of audio is buffered, which smooths out radio timing.
- **Half-duplex.** Hold the push-to-talk button to talk. Optionally, set `VOX_THRESHOLD` for voice-activated transmit.
- **Real-time timing.** A hardware timer at 8 kHz wakes a high-priority FreeRTOS task for ADC and DAC work. The radio runs in `loop()`. Lock-free ring buffers connect the two.

## Hardware (per helmet)

| Part | Purpose |
|---|---|
| ESP32 DevKit | MCU, ADC, DAC |
| nRF24L01+ (PA/LNA version for range) | 2.4 GHz radio |
| MAX9814 mic module | Mic with built-in AGC |
| PAM8403 amp + 8 Ω helmet speaker | Audio out |
| Push button | Push-to-talk |
| 10 µF + 100 nF across nRF24 VCC/GND | Stops radio brown-outs |
| Li-ion cell + 3.3 V regulator / power bank | Power |

## Wiring

| nRF24L01 | ESP32 |  | Other | ESP32 |
|---|---|---|---|---|
| VCC | 3.3 V |  | MAX9814 OUT | GPIO 34 |
| GND | GND |  | PAM8403 IN | GPIO 25 (DAC1) |
| CE | GPIO 4 |  | PTT button | GPIO 27 → GND |
| CSN | GPIO 5 |  | TX LED | GPIO 2 |
| SCK | GPIO 18 |  | | |
| MOSI | GPIO 23 |  | | |
| MISO | GPIO 19 |  | | |

Power the nRF24L01 from 3.3 V only. Put the capacitors right at its pins.

## Build and flash

1. Arduino IDE → Boards Manager → **esp32 by Espressif (3.x)**
2. Library Manager → **RF24 by TMRh20**
3. Open `firmware/helmet_intercom/helmet_intercom.ino`
4. In `config.h`, give each helmet a different `HELMET_ID`. Keep `RF_CHANNEL` and `GROUP_ADDRESS` the same across the group.
5. Upload, then open Serial Monitor at 115200 baud to see TX/RX/loss stats.

## Possible improvements

- Full duplex using time slots or a second radio
- ADPCM compression for higher sample rates in the same bandwidth
- Encryption of the voice packets
