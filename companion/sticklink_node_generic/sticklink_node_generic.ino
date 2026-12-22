/**
 * StickLink Generic ESP32 Companion Node (Arduino IDE / PlatformIO)
 * Works on ANY ESP32, ESP32-S2, ESP32-S3, ESP32-C3, ESP32-C6, M5Atom, Cardputer, DevKit!
 *
 * Joins your StickOS Ecosystem immediately over:
 *   1. ESP-NOW Channel 1 (Auto-discovered by StickOS StickS3 & Plus2 Companion OS!)
 *   2. USB WebSerial (115200 baud) -> Managed directly inside StickOS Studio -> ESP32 Fleet!
 *
 * Serial Commands (StickOS Studio Compatible):
 *   @INFO         -> JSON telemetry (chip, free heap, uptime, LED state, RX/TX)
 *   @LED 1 / 0    -> Toggle onboard LED (GPIO 2 default)
 *   @PING         -> Broadcast StickLink Ping to StickS3 & Plus2
 *   @TEXT <msg>   -> Broadcast ESP-NOW Pager Chat message
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#ifndef LED_PIN
#define LED_PIN 2
#endif

constexpr uint16_t SL_MAGIC   = 0x534Cu;
constexpr uint8_t  SL_VERSION = 1;

struct __attribute__((packed)) sl_packet_t {
    uint16_t magic;
    uint8_t  version;
    uint8_t  cmd;
    char     name[16];
    uint8_t  battery_pct;
    uint32_t arg1;
    uint32_t arg2;
    char     text[32];
};

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static uint32_t s_rx = 0, s_tx = 0, s_last_bcn = 0;
static bool s_led = false;
static String s_node_name = "ESP32-Node";
static String s_ser;

void sl_send(uint8_t cmd, const char* txt) {
    sl_packet_t p{};
    p.magic = SL_MAGIC; p.version = SL_VERSION; p.cmd = cmd;
    p.battery_pct = 100;
    snprintf(p.name, sizeof(p.name), "%s", s_node_name.c_str());
    if (txt) snprintf(p.text, sizeof(p.text), "%s", txt);
    esp_now_send(BCAST, (const uint8_t*)&p, sizeof(p));
    s_tx++;
}

void on_rx(const uint8_t* mac, const uint8_t* data, int len) {
    (void)mac;
    if (len != (int)sizeof(sl_packet_t)) return;
    sl_packet_t p{}; memcpy(&p, data, sizeof(p));
    if (p.magic != SL_MAGIC || p.version != SL_VERSION) return;
    s_rx++;
    if (p.cmd == 0x02) sl_send(0x03, "Generic ESP32 Pong!");
    if (p.cmd == 0x04) { s_led = !s_led; digitalWrite(LED_PIN, s_led); }
}

void send_info() {
    Serial.printf("<<<{\"ok\":true,\"device\":\"%s\",\"node\":\"%s\",\"free_heap\":%lu,"
                  "\"uptime_s\":%lu,\"led\":%s,\"rx\":%lu,\"tx\":%lu}\n",
                  ESP.getChipModel(), s_node_name.c_str(), (unsigned long)ESP.getFreeHeap(),
                  (unsigned long)(millis() / 1000u), s_led ? "true" : "false",
                  (unsigned long)s_rx, (unsigned long)s_tx);
}

void setup() {
    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() == ESP_OK) {
        esp_now_register_recv_cb(on_rx);
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, BCAST, 6);
        peer.channel = 1; peer.encrypt = false;
        esp_now_add_peer(&peer);
    }
    sl_send(0x01, "Generic ESP32 Online");
    send_info();
}

void loop() {
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            s_ser.trim();
            if (s_ser == "@INFO") send_info();
            else if (s_ser == "@PING") { sl_send(0x02, "ESP32 Ping"); send_info(); }
            else if (s_ser.startsWith("@LED ")) { s_led = (s_ser.substring(5).toInt() != 0); digitalWrite(LED_PIN, s_led); send_info(); }
            else if (s_ser.startsWith("@NAME ")) { s_node_name = s_ser.substring(6); s_node_name.trim(); send_info(); }
            else if (s_ser.startsWith("@TEXT ")) { sl_send(0x06, s_ser.substring(6).c_str()); send_info(); }
            s_ser = "";
        } else if (s_ser.length() < 256) {
            s_ser += c;
        }
    }
    if (millis() - s_last_bcn >= 3500) {
        s_last_bcn = millis();
        sl_send(0x01, "ESP32 Node OK");
    }
    delay(15);
}
