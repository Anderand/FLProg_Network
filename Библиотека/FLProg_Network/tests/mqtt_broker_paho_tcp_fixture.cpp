#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <iostream>
#include <string>
#define FLPROG_MQTT_BROKER_NOW() GetTickCount()
#include "../src/service/flprogNetworkMqttBrokerEngine.h"

struct TcpClient {
  SOCKET socket=INVALID_SOCKET;
  TcpClient()=default;
  explicit TcpClient(SOCKET value):socket(value){}
  bool connected() const { return socket!=INVALID_SOCKET; }
  int available(){u_long n=0;return connected()&&ioctlsocket(socket,FIONREAD,&n)==0?(int)n:0;}
  int read(){uint8_t b=0;int n=connected()?recv(socket,(char*)&b,1,0):SOCKET_ERROR;return n==1?b:-1;}
  size_t write(const uint8_t*p,size_t n){
    if(!connected())return 0;size_t done=0;
    while(done<n){int k=send(socket,(const char*)p+(int)done,(int)(n-done),0);if(k<=0)return done;done+=(size_t)k;}
    return done;
  }
  size_t write(uint8_t b){return write(&b,1);}
  void stop(){if(connected()){shutdown(socket,SD_BOTH);closesocket(socket);socket=INVALID_SOCKET;}}
};
using Broker=FLProgNetworkMqttBrokerEngine<TcpClient,4,8,8,256,4>;
static unsigned publishes=0;
static void onPublish(void*,const char*,const uint8_t*,size_t,uint8_t,bool){publishes++;}

int main(int argc,char**argv){
  const int port=argc>1?atoi(argv[1]):18883;
  WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data)!=0)return 2;
  SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(listener==INVALID_SOCKET)return 3;
  BOOL reuse=TRUE;setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,(const char*)&reuse,sizeof(reuse));
  sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons((u_short)port);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if(bind(listener,(sockaddr*)&addr,sizeof(addr))==SOCKET_ERROR||listen(listener,8)==SOCKET_ERROR)return 4;
  u_long nonblock=1;ioctlsocket(listener,FIONBIO,&nonblock);
  Broker broker;broker.begin("panel-user","panel-pass");broker.setClientLimit(4);broker.onPublish(onPublish);
  const DWORD started=GetTickCount();
  while((DWORD)(GetTickCount()-started)<25000UL){
    SOCKET accepted=accept(listener,nullptr,nullptr);
    if(accepted!=INVALID_SOCKET){u_long nb=1;ioctlsocket(accepted,FIONBIO,&nb);TcpClient client(accepted);if(!broker.addClient(client))client.stop();}
    broker.poll();Sleep(1);
  }
  closesocket(listener);WSACleanup();std::cout<<"TCP fixture complete; callbacks="<<publishes<<"\n";return 0;
}
