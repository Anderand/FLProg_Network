#include <stdint.h>
static uint32_t fakeNow = 0;
#define FLPROG_MQTT_BROKER_NOW() fakeNow
#include "../src/service/flprogNetworkMqttBrokerEngine.h"
#include <assert.h>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

struct Socket { std::vector<uint8_t> in,out; size_t at=0; bool open=true; };
struct Client {
  std::shared_ptr<Socket> s;
  Client():s(std::make_shared<Socket>()){}
  explicit Client(std::shared_ptr<Socket> p):s(std::move(p)){}
  bool connected() const { return s && s->open; }
  int available() { return connected()?static_cast<int>(s->in.size()-s->at):0; }
  int read(){return available()?s->in[s->at++]:-1;}
  size_t write(const uint8_t*p,size_t n){if(!connected())return 0;s->out.insert(s->out.end(),p,p+n);return n;}
  size_t write(uint8_t b){return write(&b,1);}
  void stop(){if(s)s->open=false;}
};
using Broker=FLProgNetworkMqttBrokerEngine<Client,3,8,8,256,4>;
using SmallBroker=FLProgNetworkMqttBrokerEngine<Client,2,4,4,128,1>;
static void u16(std::vector<uint8_t>&v,uint16_t n){v.push_back(n>>8);v.push_back(n);}
static void str(std::vector<uint8_t>&v,const std::string&s){u16(v,(uint16_t)s.size());v.insert(v.end(),s.begin(),s.end());}
static std::vector<uint8_t> frame(uint8_t h,const std::vector<uint8_t>&b){std::vector<uint8_t>v{h};size_t n=b.size();do{uint8_t x=n%128;n/=128;if(n)x|=128;v.push_back(x);}while(n);v.insert(v.end(),b.begin(),b.end());return v;}
static std::vector<uint8_t> connect(const std::string&id,uint16_t ka=30){std::vector<uint8_t>b;str(b,"MQTT");b.push_back(4);b.push_back(2);u16(b,ka);str(b,id);return frame(0x10,b);}
static std::vector<uint8_t> sub(uint16_t id,const std::string&filter,uint8_t qos){std::vector<uint8_t>b;u16(b,id);str(b,filter);b.push_back(qos);return frame(0x82,b);}
static std::vector<uint8_t> ack(uint8_t h,uint16_t id){std::vector<uint8_t>b;u16(b,id);return frame(h,b);}
static void push(Client&c,const std::vector<uint8_t>&v){c.s->in.insert(c.s->in.end(),v.begin(),v.end());}
static std::vector<std::vector<uint8_t>> drain(Client&c){std::vector<std::vector<uint8_t>>o;size_t i=0;while(i<c.s->out.size()){size_t start=i++;size_t n=0,m=1;uint8_t b;do{assert(i<c.s->out.size());b=c.s->out[i++];n+=(b&127)*m;m*=128;}while(b&128);assert(i+n<=c.s->out.size());i+=n;o.emplace_back(c.s->out.begin()+start,c.s->out.begin()+i);}c.s->out.clear();return o;}
static uint16_t packetId(const std::vector<uint8_t>&p){size_t n=(p[2]<<8)|p[3];return (uint16_t)((p[4+n]<<8)|p[5+n]);}
static void handshake(Broker&b,Client&c,const std::string&id){assert(b.addClient(c));push(c,connect(id));b.poll();auto r=drain(c);assert(r.size()==1&&r[0][0]==0x20&&r[0][3]==0);}
static void handshake(SmallBroker&b,Client&c,const std::string&id,uint16_t ka=30){assert(b.addClient(c));push(c,connect(id,ka));b.poll();auto r=drain(c);assert(r.size()==1&&r[0][0]==0x20&&r[0][3]==0);}

int main(){
  Broker b; assert(b.begin());
  for(int i=0;i<8;i++) {
    const std::string topic="retained/"+std::to_string(i), value="v"+std::to_string(i);
    assert(b.publish(topic.c_str(),reinterpret_cast<const uint8_t*>(value.data()),value.size(),(i%2)?2:1,true));
  }
  Client subscriber; handshake(b,subscriber,"retained-client");
  push(subscriber,sub(1,"retained/#",2)); b.poll(); auto out=drain(subscriber);
  assert(out.size()==5 && out[0][0]==0x90); // SUBACK plus four retained packets
  std::vector<std::vector<uint8_t>> pending(out.begin()+1,out.end());
  size_t next=0; int received=0;
  while(next<pending.size()) {
    const auto p=pending[next++]; assert((p[0]&0xF0)==0x30 && (p[0]&1)); received++;
    const uint8_t q=(p[0]>>1)&3; const uint16_t id=packetId(p);
    push(subscriber,ack(q==1?0x40:0x50,id)); b.poll(); auto response=drain(subscriber);
    if(q==2) {
      assert(response.size()==1 && response[0][0]==0x62);
      push(subscriber,ack(0x70,id)); b.poll(); response=drain(subscriber);
    }
    if(!response.empty()) {
      assert(response.size()==1 && (response[0][0]&0xF0)==0x30);
      pending.push_back(response[0]);
    }
  }
  assert(received==8);

  // A live publish is accepted by the broker even if this subscriber is full;
  // that subscriber loss is explicit and counted, then delivery resumes on ACK.
  push(subscriber,sub(2,"live/#",1)); b.poll(); out=drain(subscriber);
  assert(out.size()==1&&out[0][0]==0x90);
  for(int i=0;i<4;i++) { const std::string t="live/"+std::to_string(i),v="x"; assert(b.publish(t.c_str(),reinterpret_cast<const uint8_t*>(v.data()),v.size(),1,false)); }
  out=drain(subscriber); assert(out.size()==4);
  const std::string fifth="live/fifth", value="y";
  assert(b.publish(fifth.c_str(),reinterpret_cast<const uint8_t*>(value.data()),value.size(),1,false));
  assert(b.liveDeliveryDrops()==1 && drain(subscriber).empty());
  uint16_t firstId=packetId(out[0]); push(subscriber,ack(0x40,firstId)); b.poll(); out=drain(subscriber);
  assert(out.empty());
  const std::string sixth="live/sixth";
  assert(b.publish(sixth.c_str(),reinterpret_cast<const uint8_t*>(value.data()),value.size(),1,false));
  out=drain(subscriber); assert(out.size()==1 && b.liveDeliveryDrops()==1);

  // Replacing a retained slot while its old generation is pending must never
  // replay the stale payload after the in-flight position becomes free.
  SmallBroker stale; assert(stale.begin());
  const std::string oldValue="old";
  assert(stale.publish("stale/value",reinterpret_cast<const uint8_t*>(oldValue.data()),oldValue.size(),1,true));
  Client staleClient; handshake(stale,staleClient,"stale-client");
  push(staleClient,sub(1,"busy/#",1)); stale.poll(); drain(staleClient);
  assert(stale.publish("busy/value",reinterpret_cast<const uint8_t*>(value.data()),value.size(),1,false));
  out=drain(staleClient); assert(out.size()==1); const uint16_t busyId=packetId(out[0]);
  push(staleClient,sub(2,"stale/#",1)); stale.poll(); out=drain(staleClient);
  assert(out.size()==1&&out[0][0]==0x90); // old retained is pending behind full window
  const std::string newValue="new";
  assert(stale.publish("stale/value",reinterpret_cast<const uint8_t*>(newValue.data()),newValue.size(),1,true));
  assert(stale.liveDeliveryDrops()==1);
  push(staleClient,ack(0x40,busyId)); stale.poll(); out=drain(staleClient);
  assert(out.empty()); // stale retained generation was canceled, never replayed

  // Temporary spare slot allows ClientId takeover at the active-client limit.
  SmallBroker small; assert(small.begin()); assert(small.setClientLimit(1));
  Client oldClient,newClient; handshake(small,oldClient,"same-id");
  assert(small.addClient(newClient)); push(newClient,connect("same-id")); small.poll();
  out=drain(newClient); assert(out.size()==1&&out[0][3]==0);
  assert(!oldClient.connected()&&small.connectedClients()==1);

  // Session Keep Alive is independent and uses the MQTT 1.5x grace period.
  SmallBroker timed; assert(timed.begin()); Client slow; handshake(timed,slow,"timed-id",1);
  SmallBroker wrapped; assert(wrapped.begin()); fakeNow=0xFFFFFF00UL;
  Client wrapClient; handshake(wrapped,wrapClient,"wrap-id",1);
  fakeNow=(uint32_t)(0xFFFFFF00UL+1499UL); wrapped.poll(); assert(wrapClient.connected());
  fakeNow=(uint32_t)(0xFFFFFF00UL+1500UL); wrapped.poll(); assert(!wrapClient.connected());

  SmallBroker unstarted; assert(unstarted.begin()); Client noConnect;
  fakeNow=20000; assert(unstarted.addClient(noConnect)); unstarted.poll(); assert(noConnect.connected());
  fakeNow=29999; unstarted.poll(); assert(noConnect.connected());
  fakeNow=30000; unstarted.poll(); assert(!noConnect.connected());
  std::cout << "PASS MQTT broker backpressure: retained 8/8 over 4 QoS inflight, ACK continuation, live-drop counter, ClientId takeover, Keep Alive wrap and CONNECT timeout\n";
}
