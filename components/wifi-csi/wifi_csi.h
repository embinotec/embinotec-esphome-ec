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
class WifiCsiComponent : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  void set_motion_sensor(binary_sensor::BinarySensor *s) { this->motion_ = s; }
  void set_score_sensor(sensor::Sensor *s) { this->score_ = s; }
  void set_window_size(uint16_t v) { this->window_size_ = v; }
  void set_update_interval_ms(uint32_t v) { this->update_interval_ms_ = v; }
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
  uint32_t update_interval_ms_{1000};
  float threshold_on_{2.0f};
  float threshold_off_{1.2f};
  uint32_t off_delay_ms_{30000};
  uint32_t ping_interval_ms_{30};
  std::string ping_target_;

  // Ringpuffer (wird aus dem WiFi-Task beschrieben, aus loop() gelesen)
  std::vector<float> ring_;
  std::vector<float> tmp_;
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
  uint32_t last_update_{0};
  uint32_t last_total_{0};
  uint32_t last_active_{0};
  uint32_t last_warn_{0};
  bool state_{false};
  bool state_published_{false};
};

}  // namespace wifi_csi
}  // namespace esphome

#endif  // USE_ESP32
