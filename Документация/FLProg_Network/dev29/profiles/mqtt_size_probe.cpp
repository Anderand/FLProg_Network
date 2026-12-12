#include <stdint.h>
#include <flprogNetwork.h>
#include <service/flprogNetworkMqttBroker.h>

extern "C" {
__attribute__((used)) uint8_t flprog_size_probe_mqtt_broker[sizeof(FLProgNetworkMqttBroker)] = {};
__attribute__((used)) uint8_t flprog_size_probe_http_server[sizeof(FLProgNetworkHttpServer)] = {};
}
