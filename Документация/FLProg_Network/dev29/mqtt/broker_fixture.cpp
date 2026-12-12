#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <iostream>
#include <string>
#include <fstream>
#include <stdlib.h>
#define FLPROG_MQTT_BROKER_NOW() GetTickCount()
#include "../FLProg_Network/src/service/flprogNetworkMqttBrokerEngine.h"

struct TcpClient {
  SOCKET socket=INVALID_SOCKET;
  TcpClient()=default;
  explicit TcpClient(SOCKET value):socket(value){}
  bool connected() const { return socket!=INVALID_SOCKET; }
  int available(){u_long n=0;return connected()&&ioctlsocket(socket,FIONREAD,&n)==0?(int)n:0;}
  int read(){uint8_t b=0;int n=connected()?recv(socket,(char*)&b,1,0):SOCKET_ERROR;return n==1?b:-1;}
  size_t write(const uint8_t*p,size_t n){if(!connected())return 0;size_t done=0;while(done<n){int k=send(socket,(const char*)p+(int)done,(int)(n-done),0);if(k<=0)return done;done+=(size_t)k;}return done;}
  size_t write(uint8_t b){return write(&b,1);}
  void stop(){if(connected()){shutdown(socket,SD_BOTH);closesocket(socket);socket=INVALID_SOCKET;}}
};
#ifdef MQTT_PROFILE_COMPACT
using Broker=FLProgNetworkMqttBrokerEngine<TcpClient,4,8,4,256,1>;
#elif defined(MQTT_PROFILE_INFLIGHT_2)
using Broker=FLProgNetworkMqttBrokerEngine<TcpClient,4,8,4,256,2>;
#else
using Broker=FLProgNetworkMqttBrokerEngine<TcpClient,4,8,8,256,4>;
#endif
static unsigned publishes=0;
static void onPublish(void*,const char*,const uint8_t*,size_t,uint8_t,bool){++publishes;}
int main(int argc,char**argv){
  if(argc<5)return 2;const int port=atoi(argv[1]);const DWORD duration=(DWORD)atol(argv[2])*1000UL;
  WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data)!=0)return 3;
  SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener==INVALID_SOCKET)return 4;
  BOOL reuse=TRUE;setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,(const char*)&reuse,sizeof(reuse));
  sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons((u_short)port);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if(bind(listener,(sockaddr*)&addr,sizeof(addr))==SOCKET_ERROR||listen(listener,8)==SOCKET_ERROR)return 5;
  u_long nonblock=1;ioctlsocket(listener,FIONBIO,&nonblock);
  Broker broker;if(!broker.begin("panel-user","panel-pass")){closesocket(listener);return 6;}broker.setClientLimit(4);broker.onPublish(onPublish);
  std::ofstream ready(argv[3],std::ios::trunc);ready<<"ready";ready.close();
  const DWORD started=GetTickCount();
  DWORD lastStatus=started;
  while((DWORD)(GetTickCount()-started)<duration){
    SOCKET accepted=accept(listener,nullptr,nullptr);
    if(accepted!=INVALID_SOCKET){u_long nb=1;ioctlsocket(accepted,FIONBIO,&nb);TcpClient client(accepted);if(!broker.addClient(client))client.stop();}
    broker.poll();
    if((DWORD)(GetTickCount()-lastStatus)>=1000UL){std::ofstream status(argv[4],std::ios::trunc);status<<"elapsed_ms="<<(DWORD)(GetTickCount()-started)<<" connected="<<broker.connectedClients()<<" broker_publish_callbacks="<<publishes<<" live_delivery_drops="<<broker.liveDeliveryDrops()<<"\n";status.close();lastStatus=GetTickCount();}
    Sleep(1);
  }
  std::ofstream status(argv[4],std::ios::trunc);status<<"elapsed_ms="<<(DWORD)(GetTickCount()-started)<<" connected="<<broker.connectedClients()<<" broker_publish_callbacks="<<publishes<<" live_delivery_drops="<<broker.liveDeliveryDrops()<<"\n";status.close();
  std::cout<<"fixture_duration_ms="<<(DWORD)(GetTickCount()-started)<<" connected="<<broker.connectedClients()<<" broker_publish_callbacks="<<publishes<<" live_delivery_drops="<<broker.liveDeliveryDrops()<<"\n";
  closesocket(listener);WSACleanup();return 0;
}

