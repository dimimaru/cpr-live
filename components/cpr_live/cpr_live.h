#pragma once
#include "esphome/core/component.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <string>
namespace esphome { namespace cpr_live {
struct Snapshot {
  char phase[24], rhythm[40], room[48];
  int cycle_ms, total_ms, epi_ms, shock, epi;
  float co2;
  bool active, epi_given;
  uint32_t controls;
  int amio_dose;
};
class CPRLive : public Component {
 public:
  void set_url(std::string v) { url_=v; }
  void set_key(std::string v) { key_=v; }
  void set_room(std::string v) { room_=v; }
  bool send_action(const std::string &type, const std::string &value = "");
  void setup() override;
  void loop() override;
  bool fresh() const { return received_ && millis()-received_at_<5000; }
  const Snapshot &state() const { return state_; }
  uint32_t age() const { return millis()-received_at_; }
 protected:
  static void event(void*,esp_event_base_t,int32_t,void*);
  void message(const std::string&);
  std::string url_,key_,room_,uri_,frame_;
  esp_websocket_client_handle_t client_{nullptr};
  QueueHandle_t queue_{nullptr};
  Snapshot state_{};
  bool received_{false};
  double revision_{-1};
  uint32_t sequence_{0}, last_action_at_{0};
  uint32_t received_at_{0}, heartbeat_at_{0};
};
}}
