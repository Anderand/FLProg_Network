#include <stdint.h>
static uint32_t fakeNow = 0;
#define FLPROG_MQTT_BROKER_NOW() fakeNow
#define FLPROG_MQTT_BROKER_RETRY_MS 100UL
#define FLPROG_MQTT_BROKER_MAX_RETRIES 2U
#include "../src/service/flprogNetworkMqttBrokerEngine.h"
#include <assert.h>
#include <memory>
#include <iostream>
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
using Broker=FLProgNetworkMqttBrokerEngine<Client,4,8,8,256,4>;

static void u16(std::vector<uint8_t>&v,uint16_t n){v.push_back(n>>8);v.push_back(n);}
static void str(std::vector<uint8_t>&v,const std::string&s){u16(v,(uint16_t)s.size());v.insert(v.end(),s.begin(),s.end());}
static std::vector<uint8_t> frame(uint8_t h,const std::vector<uint8_t>&b){std::vector<uint8_t>v{h};size_t n=b.size();do{uint8_t x=n%128;n/=128;if(n)x|=128;v.push_back(x);}while(n);v.insert(v.end(),b.begin(),b.end());return v;}
static std::vector<uint8_t> connect(const std::string&id){std::vector<uint8_t>b;str(b,"MQTT");b.push_back(4);b.push_back(2);u16(b,60);str(b,id);return frame(0x10,b);}
static std::vector<uint8_t> sub(uint16_t id,const std::string&f,uint8_t q){std::vector<uint8_t>b;u16(b,id);str(b,f);b.push_back(q);return frame(0x82,b);}
static std::vector<uint8_t> pub(uint8_t q,uint16_t id,const std::string&t,const std::string&p,bool retain=false,bool dup=false){std::vector<uint8_t>b;str(b,t);if(q)u16(b,id);b.insert(b.end(),p.begin(),p.end());return frame((uint8_t)(0x30|(dup?8:0)|(q<<1)|(retain?1:0)),b);}
static std::vector<uint8_t> ack(uint8_t h,uint16_t id){std::vector<uint8_t>b;u16(b,id);return frame(h,b);}
static void push(Client&c,const std::vector<uint8_t>&v){c.s->in.insert(c.s->in.end(),v.begin(),v.end());}
static std::vector<std::vector<uint8_t>> drain(Client&c){std::vector<std::vector<uint8_t>>o;size_t i=0;while(i<c.s->out.size()){size_t start=i++;size_t n=0,m=1;uint8_t b;do{assert(i<c.s->out.size());b=c.s->out[i++];n+=(b&127)*m;m*=128;}while(b&128);assert(i+n<=c.s->out.size());i+=n;o.emplace_back(c.s->out.begin()+start,c.s->out.begin()+i);}c.s->out.clear();return o;}
static std::string topicOf(const std::vector<uint8_t>&p){size_t n=(p[2]<<8)|p[3];return std::string(p.begin()+4,p.begin()+4+n);}
static uint16_t packetId(const std::vector<uint8_t>&p){size_t n=(p[2]<<8)|p[3];return (uint16_t)((p[4+n]<<8)|p[5+n]);}
static int publishes=0; static std::string gotTopic,gotPayload; static uint8_t gotQos=0; static bool gotRetain=false;
static void onPub(void*,const char*t,const uint8_t*p,size_t n,uint8_t q,bool r){publishes++;gotTopic=t;gotPayload.assign((const char*)p,n);gotQos=q;gotRetain=r;}
static void handshake(Broker&b,Client&c,const std::string&id){assert(b.addClient(c));push(c,connect(id));b.poll();auto r=drain(c);assert(r.size()==1&&r[0][0]==0x20&&r[0][3]==0);}
int main(){
 Broker b; b.begin(); b.onPublish(onPub); Client sub1,sub2,source,collision; handshake(b,sub1,"sub1");handshake(b,sub2,"sub2");handshake(b,source,"source");handshake(b,collision,"collision");
 push(sub1,sub(1, "plant/+",1));push(sub1,sub(2,"plant/#",2));b.poll();auto r=drain(sub1);assert(r.size()==2&&r[0][0]==0x90&&r[1][0]==0x90);
 push(sub2,sub(1,"plant/level",0));b.poll();drain(sub2);
 push(collision,sub(1,"plant/level",1));b.poll();drain(collision);

 // Inbound QoS 1: PUBACK, one application delivery on DUP retransmission,
 // and forwarding uses min(source QoS, maximum matching subscription QoS).
 push(source,pub(1,7,"plant/level","11"));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x40&&r[0][3]==7);assert(publishes==1&&gotQos==1);
 r=drain(sub1);assert(r.size()==1&&r[0][0]==0x32);uint16_t out1=packetId(r[0]);assert(topicOf(r[0])=="plant/level");
 r=drain(sub2);assert(r.size()==1&&r[0][0]==0x30);
 r=drain(collision);assert(r.size()==1&&r[0][0]==0x32);uint16_t collisionId=packetId(r[0]);assert(out1==collisionId); // packet IDs are scoped to each client
 push(source,pub(1,7,"plant/level","11",false,true));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x40);assert(publishes==1);assert(drain(sub1).empty());
 push(sub1,ack(0x40,out1));b.poll();drain(sub1);
 push(collision,ack(0x40,collisionId));b.poll();drain(collision);push(collision,frame(0xE0,{}));b.poll();assert(!collision.connected());

 // QoS 2 is withheld until PUBREL and delivered once despite duplicate PUBLISH/PUBREL.
 push(source,pub(2,9,"plant/level","22",true));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x50&&r[0][3]==9);assert(publishes==1);
 push(source,pub(2,9,"plant/level","22",true,true));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x50&&publishes==1);
 push(source,ack(0x62,9));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x70);assert(publishes==2&&gotQos==2&&gotRetain);
 push(source,ack(0x62,9));b.poll();r=drain(source);assert(r.size()==1&&r[0][0]==0x70&&publishes==2);
 r=drain(sub1);assert(r.size()==1&&r[0][0]==0x34);uint16_t out2=packetId(r[0]);
 push(sub1,ack(0x50,out2));b.poll();r=drain(sub1);assert(r.size()==1&&r[0][0]==0x62&&r[0][1]==2);
 fakeNow+=100;b.poll();r=drain(sub1);assert(r.size()==1&&r[0][0]==0x6A&&r[0][1]==2); // PUBREL retry DUP
 push(sub1,ack(0x70,out2));b.poll();drain(sub1);

 // Retained state is delivered after reconnect with min(stored QoS, subscription QoS).
 push(sub1,frame(0xE0,{}));b.poll();assert(!sub1.connected());Client re;handshake(b,re,"reconnected");push(re,sub(3,"plant/level",1));b.poll();r=drain(re);assert(r.size()==2&&r[0][0]==0x90&&r[1][0]==0x33);uint16_t retainedId=packetId(r[1]);
 push(re,ack(0x40,retainedId));b.poll();drain(re);

 // Outgoing QoS 1 retransmits PUBLISH with DUP and retires after PUBACK.
 push(source,pub(1,12,"plant/level","33"));b.poll();drain(source);r=drain(re);assert(r.size()==1&&r[0][0]==0x32);uint16_t retryId=packetId(r[0]);fakeNow+=100;b.poll();r=drain(re);assert(r.size()==1&&r[0][0]==0x3A&&packetId(r[0])==retryId);
 push(re,ack(0x40,retryId));b.poll();drain(re);

 // Wildcard # also reaches nested topics, and # can match zero topic levels.
 push(re,sub(4,"plant/#",0));b.poll();r=drain(re);assert(r.size()==2&&r[0][0]==0x90&&r[1][0]==0x33); // max matching subscription QoS; retained flag on replay
 push(source,pub(0,0,"plant","root"));b.poll();drain(source);r=drain(re);assert(r.size()==1&&r[0][0]==0x30&&topicOf(r[0])=="plant");
 push(source,pub(0,0,"plant/nested/leaf","x"));b.poll();drain(source);r=drain(re);assert(r.size()==1&&r[0][0]==0x30&&topicOf(r[0])=="plant/nested/leaf");
 std::cout<<"PASS dev23 MQTT QoS1/2: inbound ack/dedupe, outgoing QoS selection and handshakes, DUP retries, retain QoS/reconnect, wildcard matching\n";
}
