#include "cpr_live.h"
#include "esphome/components/json/json_util.h"
#include "esphome/components/network/util.h"
#include "esp_crt_bundle.h"
#include <cstring>
#include <sys/time.h>
#include "esphome/core/log.h"
namespace esphome { namespace cpr_live {

bool CPRLive::send_action(const std::string &type, const std::string &value) {
 if(!fresh() || !client_ || !esp_websocket_client_is_connected(client_)) {
  ESP_LOGW("cpr_live", "Command blocked: live state unavailable");
  return false;
 }
 if(last_action_at_ && millis()-last_action_at_<700)return false;
 timeval tv{};
 gettimeofday(&tv,nullptr);
 if(tv.tv_sec<1700000000) return false;
 last_action_at_=millis();
 const int64_t stamp=int64_t(tv.tv_sec)*1000+tv.tv_usec/1000;
 const auto seq=++sequence_;
 std::string action=type;
 std::string command_value=value;
 if(action=="amio_next"){action="amio";command_value=std::to_string(state_.amio_dose);}
 const std::pair<const char*,int> allowed[]={{"start",0},{"pause_resume",1},{"rosc",3},{"charge",4},{"clear",5},{"shock",6},{"epi",7},{"etTube",8},{"amio_next",9},{"leadWait",10},{"reset",11},{"resume",12},{"etco2",18},{"tubeDetails",22},{"adjunct",23},{"procedure",23},{"finding",23}};
 for(const auto &item:allowed)if(type==item.first && !(state_.controls&(1U<<item.second)))return false;
 if(type=="rhythm" && !(state_.controls&(1U<<14)))return false;
 if(action=="pause_resume")action=std::string(state_.phase)=="CPR PAUSED"?"resume":"pause";
 int size_half=0, depth=0;
 if (action=="tubeDetails" && (sscanf(value.c_str(),"%d,%d",&size_half,&depth)!=2 ||
     size_half<12 || size_half>17 || depth<18 || depth>28))return false;
 auto packet=json::build_json([&](JsonObject root) {
  root["topic"]="realtime:cpr-demo-"+room_;
  root["event"]="broadcast";root["ref"]=std::to_string(seq);
  auto envelope=root["payload"].to<JsonObject>();
  envelope["type"]="broadcast";envelope["event"]="cpr-event";
  auto p=envelope["payload"].to<JsonObject>();
  p["id"]="work-one-"+std::to_string(stamp)+"-"+std::to_string(seq);
  p["type"]=action;p["ts"]=stamp;p["seq"]=seq;
  if(action=="etco2" || action=="amio") p["value"]=atoi(command_value.c_str());
  else if(action=="tubeDetails"){
   auto details=p["value"].to<JsonObject>();
   details["size"]=size_half/2.0f;
   details["depth"]=depth;
  }
  else if(action=="metro")p["value"]=value=="true";
  else if(value.empty())p["value"]=nullptr;
  else p["value"]=value;
 });
 const int written=esp_websocket_client_send_text(client_,packet.c_str(),packet.size(),pdMS_TO_TICKS(100));
 const bool sent=written==int(packet.size());
 ESP_LOGI("cpr_live", "Remote command %s: %s",action.c_str(),sent?"sent":"failed");
 return sent;
}

void CPRLive::setup() {
 queue_=xQueueCreate(1,sizeof(Snapshot));
 if (!queue_) { mark_failed(); return; }
 uri_=url_+"/realtime/v1/websocket?apikey="+key_+"&vsn=1.0.0";
}
void CPRLive::loop() {
 if(!client_ && network::is_connected()) {
  esp_websocket_client_config_t conf{};
  conf.uri=uri_.c_str();
  conf.crt_bundle_attach=esp_crt_bundle_attach;
  conf.reconnect_timeout_ms=5000;
  conf.network_timeout_ms=5000;
  conf.buffer_size=2048;
  client_=esp_websocket_client_init(&conf);
  if(!client_) { mark_failed(); return; }
  esp_websocket_register_events(client_,WEBSOCKET_EVENT_ANY,&CPRLive::event,this);
  esp_websocket_client_start(client_);
 }
 Snapshot next;
 if(xQueueReceive(queue_,&next,0)==pdTRUE) {
  state_=next; received_=true; received_at_=millis();
 }
 if(client_ && esp_websocket_client_is_connected(client_) && millis()-heartbeat_at_>25000) {
  const char *heartbeat="{\"topic\":\"phoenix\",\"event\":\"heartbeat\",\"payload\":{},\"ref\":\"hb\"}";
  esp_websocket_client_send_text(client_,heartbeat,strlen(heartbeat),pdMS_TO_TICKS(100));
  heartbeat_at_=millis();
 }
}
void CPRLive::event(void *arg,esp_event_base_t,int32_t id,void *raw) {
 auto *self=static_cast<CPRLive*>(arg);
 if(id==WEBSOCKET_EVENT_CONNECTED) {
  auto join=json::build_json([&](JsonObject root){
   root["topic"]="realtime:cpr-demo-"+self->room_;
   root["event"]="phx_join"; root["ref"]="join";
   auto config=root["payload"]["config"].to<JsonObject>();
   config["broadcast"]["ack"]=false;config["broadcast"]["self"]=false;
   config["presence"]["key"]="";
   config["private"]=false;
  });
  esp_websocket_client_send_text(self->client_,join.c_str(),join.size(),pdMS_TO_TICKS(1000));
 }
 if(id!=WEBSOCKET_EVENT_DATA)return;
 auto *data=static_cast<esp_websocket_event_data_t*>(raw);
 if(data->op_code!=1 && data->op_code!=0)return;
 if(data->payload_offset==0)self->frame_.clear();
 if(data->payload_len>4096 || self->frame_.size()+data->data_len>4096) {self->frame_.clear();return;}
 self->frame_.append(data->data_ptr,data->data_len);
 if(data->payload_offset+data->data_len==data->payload_len) self->message(self->frame_);
}
void CPRLive::message(const std::string &data) {
 json::parse_json(data,[&](JsonObject root){
  if(std::string(root["event"]|"")!="broadcast")return true;
  auto payload=root["payload"];
  if(std::string(payload["event"]|"")!="esp-state")return true;
  auto p=payload["payload"];
  if(std::string(p["room"]|"")!=room_)return true;
  const double revision=p["revision"]|0.0;
  if(revision<revision_)return true;
  revision_=revision;
  if(!p["mask"].is<uint32_t>())return true;
  Snapshot s{};
  strlcpy(s.phase,p["phase"]|"STANDBY",sizeof(s.phase));
  strlcpy(s.rhythm,p["rhythm"]|"-",sizeof(s.rhythm));
  strlcpy(s.room,room_.c_str(),sizeof(s.room));
  s.cycle_ms=p["cycleMs"]|0;s.total_ms=p["totalMs"]|0;s.epi_ms=p["epiMs"]|0;
  s.shock=p["shock"]|0;s.epi=p["epi"]|0;s.co2=p["co2"]|-1.0f;
  s.controls=p["mask"]|0U;s.amio_dose=p["amioDose"]|300;
  s.active=p["active"]|false;s.epi_given=p["epiGiven"]|false;
  if(!received_) ESP_LOGI("cpr_live", "Received CPR display snapshot for room %s", room_.c_str());
  xQueueOverwrite(queue_,&s);
  return true;
 });
}
}}
