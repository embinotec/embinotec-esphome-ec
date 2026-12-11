#pragma once

#include "esphome/core/component.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/sensor/sensor.h"

#ifdef USE_ESP32

#include <string>
#include <vector>
#include <esp_wifi.h>
#include "ping/ping_sock.h"

namespace esphome {
namespace wifi_csi {

/// Bewegungs-/Anwesenheitserkennung über WLAN Channel State Information (CSI).
///
/// Prinzip: Der ESP pingt den Router in kurzem Abstand. Jede Antwort liefert CSI
/// (Amplitude je OFDM-Subträger). Bewegung im Raum verändert die Mehrwegeausbreitung
/// und damit die Form des Amplitudenspektrums. Pro Paket wird die "Turbulenz"
/// (Standardabweichung / Mittelwert der Amplituden über die Subträger) berechnet;
/// die Streuung dieser Größe über ein gleitendes Fenster ist der Bewegungs-Score.
class WifiCsiComponent : public PollingComponent {
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_motion_sensor(binary_sensor::BinarySensor *s) { this->motion_ = s; }
  void set_score_sensor(sensor::Sensor *s) { this->score_ = s; }
  void set_window_size(uint16_t v) { this->window_size_ = v; }
  void set_threshold_on(float v) { this->threshold_on_ = v; }
  void set_threshold_off(float v) { this->threshold_off_ = v; }
  void set_off_delay_ms(uint32_t v) { this->off_delay_ms_ = v; }
  void set_ping_interval_ms(uint32_t v) { this->ping_interval_ms_ = v; }
  void set_ping_target(const std::string &v) { this->ping_target_ = v; }

 protected:
  static void csi_cb_(void *ctx, wifi_csi_info_t *info);
  void on_csi_(wifi_csi_info_t *info);

  bool start_csi_();
  bool start_ping_();
  void stop_ping_();
  void compute_();

  binary_sensor::BinarySensor *motion_{nullptr};
  sensor::Sensor *score_{nullptr};

  uint16_t window_size_{100};
  float threshold_on_{2.0f};
  float threshold_off_{1.2f};
  uint32_t off_delay_ms_{30000};
  uint32_t ping_interval_ms_{30};
  std::string ping_target_;

  // Ringpuffer (wird aus dem WiFi-Task beschrieben, aus loop() gelesen)
  std::vector<float> ring_;
  std::vector<float> tmp_;#include "wifi_csi.h"

#ifdef USE_ESP32

#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/components/wifi/wifi_component.h"

#include <cmath>
#include <cstring>
#include <esp_netif.h>
#include "lwip/ip_addr.h"

namespace esphome {
namespace wifi_csi {

static const char *const TAG = "wifi_csi";

void WifiCsiComponent::setup() {
  this->ring_.assign(this->window_size_, 0.0f);
  this->tmp_.assign(this->window_size_, 0.0f);
  this->last_try_ = millis() - 5000;  // ersten Versuch sofort erlauben
}

void WifiCsiComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "WiFi CSI:");
  ESP_LOGCONFIG(TAG, "  Window size: %u packets", this->window_size_);
  LOG_UPDATE_INTERVAL(this);
  ESP_LOGCONFIG(TAG, "  Threshold on/off: %.2f / %.2f", this->threshold_on_, this->threshold_off_);
  ESP_LOGCONFIG(TAG, "  Off delay: %u ms", (unsigned) this->off_delay_ms_);
  ESP_LOGCONFIG(TAG, "  Ping interval: %u ms", (unsigned) this->ping_interval_ms_);
  ESP_LOGCONFIG(TAG, "  Ping target: %s", this->ping_target_.empty() ? "gateway" : this->ping_target_.c_str());
  LOG_BINARY_SENSOR("  ", "Motion", this->motion_);
  LOG_SENSOR("  ", "Score", this->score_);
}

// ---------------------------------------------------------------- CSI-Erfassung

bool WifiCsiComponent::start_csi_() {
  wifi_csi_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
#if defined(CONFIG_IDF_TARGET_ESP32C6) || defined(CONFIG_IDF_TARGET_ESP32C5)
  cfg.enable = true;
  cfg.acquire_csi_legacy = true;
  cfg.acquire_csi_ht20 = true;
  cfg.acquire_csi_ht40 = false;
  cfg.acquire_csi_su = false;
  cfg.acquire_csi_mu = false;
  cfg.acquire_csi_dcm = false;
  cfg.acquire_csi_beamformed = false;
  cfg.val_scale_cfg = 0;
  cfg.dump_ack_en = false;
#else
  // Nur LLTF: ist in Legacy- und HT-Frames vorhanden -> einheitliche Länge (64 Subträger)
  cfg.lltf_en = true;
  cfg.htltf_en = false;
  cfg.stbc_htltf2_en = false;
  cfg.ltf_merge_en = false;
  cfg.channel_filter_en = false;
  cfg.manu_scale = false;
  cfg.shift = 0;
#endif

  esp_err_t err = esp_wifi_set_csi_config(&cfg);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_wifi_set_csi_config failed: %s", esp_err_to_name(err));
    return false;
  }
  err = esp_wifi_set_csi_rx_cb(&WifiCsiComponent::csi_cb_, this);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_wifi_set_csi_rx_cb failed: %s", esp_err_to_name(err));
    return false;
  }
  err = esp_wifi_set_csi(true);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_wifi_set_csi failed: %s (CONFIG_ESP_WIFI_CSI_ENABLED gesetzt?)", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(TAG, "CSI capture enabled");
  return true;
}

void WifiCsiComponent::csi_cb_(void *ctx, wifi_csi_info_t *info) {
  if (ctx == nullptr || info == nullptr || info->buf == nullptr)
    return;
  static_cast<WifiCsiComponent *>(ctx)->on_csi_(info);
}

// Läuft im WiFi-Task: möglichst kurz halten.
void WifiCsiComponent::on_csi_(wifi_csi_info_t *info) {
  const uint16_t len = info->len;
  if (len < 16)
    return;

  // Nur Pakete mit gleichem Format verwenden (Referenzlänge); bei dauerhafter
  // Abweichung wird die neue Länge übernommen.
  if (this->ref_len_ == 0) {
    this->ref_len_ = len;
  } else if (len != this->ref_len_) {
    if (++this->mismatch_ > 100) {
      this->ref_len_ = len;
      this->mismatch_ = 0;
    }
    return;
  }
  this->mismatch_ = 0;

  // buf: je Subträger (imag, real) als int8
  const int8_t *buf = info->buf;
  const size_t n = len / 2;
  float sum = 0.0f, sumsq = 0.0f;
  uint16_t used = 0;
  for (size_t i = 0; i < n; i++) {
    const float im = buf[2 * i];
    const float re = buf[2 * i + 1];
    const float a = sqrtf(re * re + im * im);
    if (a < 0.5f)  // Null-/Guard-Subträger überspringen
      continue;
    sum += a;
    sumsq += a * a;
    used++;
  }
  if (used < 8)
    return;

  const float mean = sum / used;
  float var = sumsq / used - mean * mean;
  if (var < 0.0f)
    var = 0.0f;
  const float turbulence = sqrtf(var) / mean;  // gain-unabhängig

  portENTER_CRITICAL(&this->mux_);
  this->ring_[this->head_] = turbulence;
  this->head_ = (this->head_ + 1) % this->window_size_;
  if (this->count_ < this->window_size_)
    this->count_++;
  this->total_packets_++;
  portEXIT_CRITICAL(&this->mux_);
}

// ---------------------------------------------------------------- Paketerzeugung

bool WifiCsiComponent::start_ping_() {
  ip_addr_t target;
  memset(&target, 0, sizeof(target));

  if (!this->ping_target_.empty()) {
    if (!ipaddr_aton(this->ping_target_.c_str(), &target)) {
      ESP_LOGE(TAG, "Invalid ping_target '%s'", this->ping_target_.c_str());
      return false;
    }
  } else {
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (netif == nullptr || esp_netif_get_ip_info(netif, &ip) != ESP_OK || ip.gw.addr == 0) {
      ESP_LOGW(TAG, "No gateway address available yet");
      return false;
    }
    ip_addr_set_ip4_u32(&target, ip.gw.addr);
  }

  esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
  pc.target_addr = target;
  pc.count = ESP_PING_COUNT_INFINITE;
  pc.interval_ms = this->ping_interval_ms_;
  pc.timeout_ms = 500;
  pc.data_size = 8;
  pc.task_stack_size = 3072;

  esp_ping_callbacks_t cbs;
  memset(&cbs, 0, sizeof(cbs));

  esp_err_t err = esp_ping_new_session(&pc, &cbs, &this->ping_handle_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ping_new_session failed: %s", esp_err_to_name(err));
    this->ping_handle_ = nullptr;
    return false;
  }
  err = esp_ping_start(this->ping_handle_);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ping_start failed: %s", esp_err_to_name(err));
    esp_ping_delete_session(this->ping_handle_);
    this->ping_handle_ = nullptr;
    return false;
  }
  ESP_LOGI(TAG, "Ping traffic started (every %u ms)", (unsigned) this->ping_interval_ms_);
  return true;
}

void WifiCsiComponent::stop_ping_() {
  if (this->ping_handle_ == nullptr)
    return;
  esp_ping_stop(this->ping_handle_);
  esp_ping_delete_session(this->ping_handle_);
  this->ping_handle_ = nullptr;
  ESP_LOGW(TAG, "Ping traffic stopped (WiFi disconnected)");
}

// ---------------------------------------------------------------- Auswertung

void WifiCsiComponent::loop() {
  const uint32_t now = millis();
  const bool connected = wifi::global_wifi_component != nullptr && wifi::global_wifi_component->is_connected();

  if (!connected) {
    this->stop_ping_();
    return;
  }

  if (now - this->last_try_ >= 5000) {
    this->last_try_ = now;
    if (!this->csi_started_)
      this->csi_started_ = this->start_csi_();
    if (this->csi_started_ && this->ping_handle_ == nullptr)
      this->start_ping_();
  }
}

void WifiCsiComponent::update() {
  if (!this->csi_started_)
    return;
  this->compute_();
}

void WifiCsiComponent::compute_() {
  uint16_t n;
  uint32_t total;

  portENTER_CRITICAL(&this->mux_);
  n = this->count_;
  total = this->total_packets_;
  if (n > 0)
    memcpy(this->tmp_.data(), this->ring_.data(), n * sizeof(float));
  portEXIT_CRITICAL(&this->mux_);

  const uint32_t new_packets = total - this->last_total_;
  this->last_total_ = total;
  ESP_LOGV(TAG, "%u new packets, %u in window", (unsigned) new_packets, n);

  // Zu wenig frische Daten -> Zustand nicht verändern
  if (n < this->window_size_ / 2 || new_packets == 0) {
    const uint32_t now = millis();
    if (now - this->last_warn_ > 30000) {
      this->last_warn_ = now;
      ESP_LOGW(TAG, "Too few CSI packets (%u in window) - is the router answering pings?", n);
    }
    return;
  }

  float mean = 0.0f;
  for (uint16_t i = 0; i < n; i++)
    mean += this->tmp_[i];
  mean /= n;
  float var = 0.0f;
  for (uint16_t i = 0; i < n; i++) {
    const float d = this->tmp_[i] - mean;
    var += d * d;
  }
  var /= n;
  const float score = sqrtf(var) * 100.0f;

  ESP_LOGD(TAG, "score=%.3f (turbulence mean=%.3f, packets/s~%u)", score, mean,
           (unsigned) (new_packets * 1000 / this->get_update_interval()));
  if (this->score_ != nullptr)
    this->score_->publish_state(score);

  // Zustandsautomat mit Hysterese und Haltezeit
  const uint32_t now = millis();
  bool changed = false;
  if (!this->state_) {
    if (score >= this->threshold_on_) {
      this->state_ = true;
      this->last_active_ = now;
      changed = true;
    }
  } else {
    if (score >= this->threshold_off_) {
      this->last_active_ = now;
    } else if (now - this->last_active_ >= this->off_delay_ms_) {
      this->state_ = false;
      changed = true;
    }
  }
  if (this->motion_ != nullptr && (changed || !this->state_published_)) {
    this->motion_->publish_state(this->state_);
    this->state_published_ = true;
  }
}

}  // namespace wifi_csi
}  // namespace esphome

#endif  // USE_ESP32

  uint16_t head_{0};
  uint16_t count_{0};
  uint32_t total_packets_{0};
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  // nur im CSI-Callback verwendet
  uint16_t ref_len_{0};
  uint16_t mismatch_{0};

  esp_ping_handle_t ping_handle_{nullptr};
  bool csi_started_{false};
  uint32_t last_try_{0};
  uint32_t last_total_{0};
  uint32_t last_active_{0};
  uint32_t last_warn_{0};
  bool state_{false};
  bool state_published_{false};
};

}  // namespace wifi_csi
}  // namespace esphome

#endif  // USE_ESP32
