#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
#define FLPROG_MQTT_BROKER_NOW() GetTickCount()
#include "../FLProg_Network/src/service/flprogNetworkMqttBrokerEngine.h"
struct SizeOnlyClient { SOCKET socket; bool connected()const{return false;} int available(){return 0;} int read(){return -1;} size_t write(const uint8_t*,size_t){return 0;} size_t write(uint8_t){return 0;} void stop(){} };
using DefaultBroker=FLProgNetworkMqttBrokerEngine<SizeOnlyClient,4,8,8,256,4>;
using CompactBroker=FLProgNetworkMqttBrokerEngine<SizeOnlyClient,4,8,4,256,1>;
#include <stdio.h>
int main(){printf("host_abi=MSVC x64\nclient_adapter_bytes=%zu\ndefault_limits=CLIENTS:4,SUBSCRIPTIONS:8,RETAINED:8,PACKET:256,INFLIGHT:4\ndefault_broker_bytes=%zu\ncompact_limits=CLIENTS:4,SUBSCRIPTIONS:8,RETAINED:4,PACKET:256,INFLIGHT:1\ncompact_broker_bytes=%zu\nsaved_bytes=%zu\nsaved_percent=%.2f\n",sizeof(SizeOnlyClient),sizeof(DefaultBroker),sizeof(CompactBroker),sizeof(DefaultBroker)-sizeof(CompactBroker),100.0*(sizeof(DefaultBroker)-sizeof(CompactBroker))/sizeof(DefaultBroker));}
