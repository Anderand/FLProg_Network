#pragma once

// Bounded, non-blocking MQTT 3.1.1 broker engine. The caller supplies a stream
// adapter; no platform socket APIs or dynamic allocation are used here.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef FLPROG_MQTT_BROKER_NOW
#define FLPROG_MQTT_BROKER_NOW() millis()
#endif
#ifndef FLPROG_MQTT_BROKER_RETRY_MS
#define FLPROG_MQTT_BROKER_RETRY_MS 2000UL
#endif
#ifndef FLPROG_MQTT_BROKER_MAX_RETRIES
#define FLPROG_MQTT_BROKER_MAX_RETRIES 3U
#endif
#ifndef FLPROG_MQTT_BROKER_CONNECT_TIMEOUT_MS
#define FLPROG_MQTT_BROKER_CONNECT_TIMEOUT_MS 10000UL
#endif

template<class ClientT, size_t MaxClients=4, size_t MaxSubscriptions=8,
         size_t MaxRetained=8, size_t MaxPacket=256, size_t MaxInflight=4>
class FLProgNetworkMqttBrokerEngine {
  static_assert(MaxClients > 0 && MaxPacket >= 16 && MaxInflight > 0,
                "invalid MQTT broker capacities");
  static const size_t TopicBytes = 64;
  enum : uint8_t { OUT_NONE=0, OUT_WAIT_ACK=1, OUT_WAIT_REC=2, OUT_WAIT_COMP=3 };

  struct Subscription { bool used; uint8_t qos; char filter[TopicBytes]; };
  struct Outgoing {
    bool used, retain, dup;
    uint8_t qos, stage, retries;
    uint16_t packetId, length;
    uint32_t sentAt;
    char topic[TopicBytes];
    uint8_t payload[MaxPacket];
  };
  struct IncomingQos2 {
    bool used, retain;
    uint16_t packetId, length;
    char topic[TopicBytes];
    uint8_t payload[MaxPacket];
  };
  struct ClientSlot {
    ClientT io;
    bool used, connected, headerSeen, readingLength;
    uint8_t rx[MaxPacket], fixed, remBytes;
    size_t bodyLen;
    uint32_t remaining;
    uint16_t nextPacketId;
    char clientId[TopicBytes];
    uint16_t keepAliveSeconds;
    uint32_t lastActivityAt;
    uint16_t qos1Ids[MaxInflight];
    uint8_t qos1Cursor;
    Subscription subscriptions[MaxSubscriptions];
    Outgoing outgoing[MaxInflight];
    IncomingQos2 incomingQos2[MaxInflight];
    uint16_t pendingRetainedGeneration[MaxRetained];
  } clients_[MaxClients];
  struct Retained {
    bool used;
    uint8_t qos;
    uint16_t generation;
    char topic[TopicBytes];
    uint8_t data[MaxPacket];
    size_t len;
  } retained_[MaxRetained];

  const char *user_, *pass_;
  size_t clientLimit_;
  void *publishCtx_, *subscribeCtx_;
  void (*publishCb_)(void*,const char*,const uint8_t*,size_t,uint8_t,bool);
  void (*subscribeCb_)(void*,const char*,uint8_t);
  uint32_t liveDeliveryDrops_;

  static bool eq(const char *a, const char *b) { return strcmp(a,b)==0; }
  static size_t encLen(uint8_t *out, size_t n) {
    size_t k=0;
    do { uint8_t b=(uint8_t)(n%128U); n/=128U; if(n)b|=0x80U; out[k++]=b; }
    while(n && k<4);
    return n ? 0 : k;
  }
  static bool readString(const uint8_t *p, size_t n, size_t &i,
                         char *out, size_t cap, bool allowEmpty=false) {
    if(i+2>n) return false;
    const size_t length=((size_t)p[i]<<8)|p[i+1]; i+=2;
    if(i+length>n || length>=cap || (!allowEmpty && length==0)) return false;
    if(length && memchr(p+i,0,length)!=nullptr) return false;
    if(length) memcpy(out,p+i,length);
    out[length]=0; i+=length; return true;
  }
  static bool validTopic(const char *topic) {
    if(!topic || !*topic || strlen(topic)>=TopicBytes) return false;
    return strchr(topic,'+')==nullptr && strchr(topic,'#')==nullptr;
  }
  static bool validFilter(const char *filter) {
    if(!filter || !*filter || strlen(filter)>=TopicBytes) return false;
    const size_t n=strlen(filter);
    for(size_t i=0;i<n;i++) {
      if(filter[i]=='+') {
        if((i>0 && filter[i-1]!='/') || (i+1<n && filter[i+1]!='/')) return false;
      } else if(filter[i]=='#') {
        if(i+1!=n || (i>0 && filter[i-1]!='/')) return false;
      }
    }
    return true;
  }
  static bool matches(const char *filter, const char *topic) {
    if(!filter || !topic) return false;
    if(topic[0]=='$' && (filter[0]=='+' || filter[0]=='#')) return false;
    size_t fi=0, ti=0;
    for(;;) {
      size_t fe=fi, te=ti;
      while(filter[fe] && filter[fe]!='/') fe++;
      while(topic[te] && topic[te]!='/') te++;
      const size_t fl=fe-fi, tl=te-ti;
      if(fl==1 && filter[fi]=='#') return true;
      if(!(fl==1 && filter[fi]=='+') && (fl!=tl || memcmp(filter+fi,topic+ti,fl)!=0)) return false;
      const bool fend=filter[fe]==0, tend=topic[te]==0;
      if(tend && !fend && filter[fe+1]=='#' && filter[fe+2]==0) return true;
      if(fend || tend) return fend && tend;
      fi=fe+1; ti=te+1;
    }
  }
  static bool writeAll(ClientSlot &c, const uint8_t *p, size_t n) {
    return c.io.write(p,n)==n;
  }
  void clearSlot(ClientSlot &s) {
    s.used=false; s.connected=false; s.headerSeen=false; s.readingLength=false;
    s.bodyLen=0; s.remaining=0; s.remBytes=0; s.fixed=0; s.nextPacketId=1;
    s.clientId[0]=0; s.keepAliveSeconds=0; s.lastActivityAt=0;
    s.qos1Cursor=0; memset(s.qos1Ids,0,sizeof(s.qos1Ids));
    memset(s.subscriptions,0,sizeof(s.subscriptions));
    memset(s.outgoing,0,sizeof(s.outgoing));
    memset(s.incomingQos2,0,sizeof(s.incomingQos2));
    memset(s.pendingRetainedGeneration,0,sizeof(s.pendingRetainedGeneration));
  }
  void disconnect(size_t x) {
    if(x>=MaxClients) return;
    ClientSlot &s=clients_[x];
    if(s.used) s.io.stop();
    clearSlot(s);
  }
  bool sendPacket(size_t x, uint8_t header, const uint8_t *body, size_t n) {
    if(x>=MaxClients || !clients_[x].used) return false;
    uint8_t frame[5]; frame[0]=header;
    const size_t k=encLen(frame+1,n);
    if(!k || !writeAll(clients_[x],frame,k+1) || (n && !writeAll(clients_[x],body,n))) {
      disconnect(x); return false;
    }
    return true;
  }
  bool sendAck(size_t x, uint8_t header, uint16_t packetId) {
    const uint8_t body[2]={(uint8_t)(packetId>>8),(uint8_t)packetId};
    return sendPacket(x,header,body,sizeof(body));
  }
  void connack(size_t x, uint8_t code) {
    const uint8_t body[2]={0,code};
    (void)sendPacket(x,0x20,body,2);
    if(code) disconnect(x); else clients_[x].connected=true;
  }
  bool storeRetained(const char *topic, const uint8_t *data, size_t n, uint8_t qos) {
    size_t slot=0;
    for(;slot<MaxRetained;slot++) if(retained_[slot].used && eq(retained_[slot].topic,topic)) break;
    if(n==0) {
      if(slot<MaxRetained) {
        retained_[slot].used=false;
        if(++retained_[slot].generation==0) retained_[slot].generation=1;
      }
      return true;
    }
    if(n>MaxPacket || !data) return false;
    if(slot==MaxRetained) for(slot=0;slot<MaxRetained && retained_[slot].used;slot++) {}
    if(slot==MaxRetained) return false;
    Retained &r=retained_[slot];
    if(++r.generation==0) r.generation=1;
    r.used=true; r.qos=qos;
    strncpy(r.topic,topic,TopicBytes-1); r.topic[TopicBytes-1]=0;
    memcpy(r.data,data,n); r.len=n; return true;
  }
  int findOutgoing(ClientSlot &s, uint16_t packetId) {
    for(size_t i=0;i<MaxInflight;i++) if(s.outgoing[i].used && s.outgoing[i].packetId==packetId) return (int)i;
    return -1;
  }
  int freeOutgoing(ClientSlot &s) {
    for(size_t i=0;i<MaxInflight;i++) if(!s.outgoing[i].used) return (int)i;
    return -1;
  }
  int findIncomingQos2(ClientSlot &s, uint16_t packetId) {
    for(size_t i=0;i<MaxInflight;i++) if(s.incomingQos2[i].used && s.incomingQos2[i].packetId==packetId) return (int)i;
    return -1;
  }
  uint16_t allocatePacketId(ClientSlot &s) {
    for(size_t attempt=0;attempt<65535U;attempt++) {
      uint16_t id=s.nextPacketId++;
      if(id==0) id=s.nextPacketId++;
      if(findOutgoing(s,id)<0) return id;
    }
    return 0;
  }
  bool sendPublish(size_t x, const char *topic, const uint8_t *payload,
                   size_t length, uint8_t qos, bool retained, bool duplicate,
                   uint16_t packetId) {
    if(x>=MaxClients || qos>2 || !validTopic(topic)) return false;
    const size_t topicLen=strlen(topic), idLen=qos?2:0;
    const size_t bodyLen=2+topicLen+idLen+length;
    if(bodyLen>MaxPacket || length>MaxPacket || (length && !payload)) return false;
    uint8_t body[MaxPacket]; body[0]=(uint8_t)(topicLen>>8); body[1]=(uint8_t)topicLen;
    memcpy(body+2,topic,topicLen); size_t offset=2+topicLen;
    if(qos) { body[offset++]=(uint8_t)(packetId>>8); body[offset++]=(uint8_t)packetId; }
    if(length) memcpy(body+offset,payload,length);
    const uint8_t flags=(uint8_t)((duplicate?8U:0U)|(qos<<1)|(retained?1U:0U));
    return sendPacket(x,(uint8_t)(0x30U|flags),body,bodyLen);
  }
  bool queueOutgoing(size_t x, const char *topic, const uint8_t *payload,
                     size_t length, uint8_t qos, bool retained) {
    ClientSlot &s=clients_[x];
    if(qos==0) return sendPublish(x,topic,payload,length,0,retained,false,0);
    const int slot=freeOutgoing(s); const uint16_t id=allocatePacketId(s);
    if(slot<0 || id==0 || length>MaxPacket) return false;
    Outgoing &o=s.outgoing[slot]; memset(&o,0,sizeof(o));
    o.used=true; o.qos=qos; o.stage=qos==1?OUT_WAIT_ACK:OUT_WAIT_REC;
    o.packetId=id; o.length=(uint16_t)length; o.retain=retained;
    strncpy(o.topic,topic,TopicBytes-1); o.topic[TopicBytes-1]=0;
    if(length) memcpy(o.payload,payload,length);
    o.sentAt=FLPROG_MQTT_BROKER_NOW();
    if(!sendPublish(x,o.topic,o.payload,o.length,qos,retained,false,id)) { disconnect(x); return false; }
    return true;
  }
  uint8_t matchingQos(ClientSlot &s, const char *topic, bool &found) {
    uint8_t qos=0; found=false;
    for(size_t i=0;i<MaxSubscriptions;i++) if(s.subscriptions[i].used && matches(s.subscriptions[i].filter,topic)) {
      found=true; if(s.subscriptions[i].qos>qos) qos=s.subscriptions[i].qos;
    }
    return qos;
  }
  void deliver(size_t x, const char *topic, const uint8_t *payload,
               size_t length, uint8_t sourceQos, bool retainedFlag) {
    ClientSlot &s=clients_[x]; if(!s.used || !s.connected) return;
    bool matched=false; const uint8_t subQos=matchingQos(s,topic,matched);
    if(!matched) return;
    const uint8_t qos=sourceQos<subQos?sourceQos:subQos;
    if(!queueOutgoing(x,topic,payload,length,qos,retainedFlag)) liveDeliveryDrops_++;
  }
  void servicePendingRetained(size_t x) {
    if(x>=MaxClients || !clients_[x].used || !clients_[x].connected) return;
    ClientSlot &s=clients_[x];
    for(size_t k=0;k<MaxRetained;k++) {
      const uint16_t pendingGeneration=s.pendingRetainedGeneration[k];
      if(!pendingGeneration) continue;
      if(!retained_[k].used || retained_[k].generation!=pendingGeneration) {
        s.pendingRetainedGeneration[k]=0; continue;
      }
      Retained &r=retained_[k]; bool matched=false;
      uint8_t requested=matchingQos(s,r.topic,matched);
      if(!matched) { s.pendingRetainedGeneration[k]=0; continue; }
      const uint8_t qos=r.qos<requested?r.qos:requested;
      if(qos>0 && freeOutgoing(s)<0) return;
      if(!queueOutgoing(x,r.topic,r.data,r.len,qos,true)) return;
      s.pendingRetainedGeneration[k]=0;
      if(!s.used) return;
    }
  }
  void broadcast(const char *topic, const uint8_t *payload, size_t length,
                 uint8_t qos, bool retainedFlag) {
    for(size_t i=0;i<MaxClients;i++) deliver(i,topic,payload,length,qos,false);
    if(publishCb_) publishCb_(publishCtx_,topic,payload,length,qos,retainedFlag);
  }
  void rememberQos1(ClientSlot &s, uint16_t id) {
    s.qos1Ids[s.qos1Cursor]=id;
    s.qos1Cursor=(uint8_t)((s.qos1Cursor+1U)%MaxInflight);
  }
  bool hasQos1(ClientSlot &s, uint16_t id) {
    for(size_t i=0;i<MaxInflight;i++) if(s.qos1Ids[i]==id) return true;
    return false;
  }
  bool handleConnect(size_t x, const uint8_t *p, size_t n) {
    ClientSlot &s=clients_[x]; size_t i=0;
    char protocol[8]={}, clientId[TopicBytes]={}, user[TopicBytes]={}, pass[TopicBytes]={};
    if(s.connected || !readString(p,n,i,protocol,sizeof(protocol)) || !eq(protocol,"MQTT") || i+4>n) { connack(x,1); return false; }
    const uint8_t level=p[i++], flags=p[i++];
    const uint16_t keepAlive=(uint16_t)(((uint16_t)p[i]<<8)|p[i+1]); i+=2;
    if(level!=4 || (flags&1U) || (flags&0x3CU) || !(flags&2U)) { connack(x,1); return false; }
    const bool hasUser=(flags&0x80U)!=0, hasPass=(flags&0x40U)!=0;
    if(hasPass && !hasUser) { connack(x,1); return false; }
    if(!readString(p,n,i,clientId,sizeof(clientId)) || clientId[0]==0) { connack(x,2); return false; }
    if(hasUser && !readString(p,n,i,user,sizeof(user),true)) { connack(x,1); return false; }
    if(hasPass && !readString(p,n,i,pass,sizeof(pass),true)) { connack(x,1); return false; }
    if(i!=n) { connack(x,1); return false; }
    if((hasUser!=!!user_) || (hasPass!=!!pass_) ||
       (user_ && strcmp(user,user_)!=0) || (pass_ && strcmp(pass,pass_)!=0)) {
      connack(x,5); return false;
    }
    for(size_t k=0;k<MaxClients;k++) {
      if(k!=x && clients_[k].used && clients_[k].connected && eq(clients_[k].clientId,clientId))
        disconnect(k);
    }
    size_t active=0;
    for(size_t k=0;k<MaxClients;k++) if(k!=x && clients_[k].used && clients_[k].connected) active++;
    if(active>=clientLimit_) { connack(x,3); return false; }
    strncpy(s.clientId,clientId,TopicBytes-1); s.clientId[TopicBytes-1]=0;
    s.keepAliveSeconds=keepAlive;
    s.lastActivityAt=(uint32_t)FLPROG_MQTT_BROKER_NOW();
    connack(x,0); return s.connected;
  }
  void handleIncomingPublish(size_t x, uint8_t flags, const uint8_t *p, size_t n) {
    ClientSlot &s=clients_[x];
    const uint8_t qos=(flags>>1)&3U; const bool duplicate=(flags&8U)!=0, retainFlag=(flags&1U)!=0;
    if(qos==3 || n<2) { disconnect(x); return; }
    size_t i=0; char topic[TopicBytes]={};
    if(!readString(p,n,i,topic,sizeof(topic)) || !validTopic(topic)) { disconnect(x); return; }
    uint16_t packetId=0;
    if(qos) { if(i+2>n) { disconnect(x); return; } packetId=(uint16_t)((p[i]<<8)|p[i+1]); i+=2; if(packetId==0) { disconnect(x); return; } }
    const uint8_t *payload=p+i; const size_t length=n-i;
    if(qos==0) {
      if(retainFlag && !storeRetained(topic,payload,length,0)) { disconnect(x); return; }
      broadcast(topic,payload,length,0,retainFlag); return;
    }
    if(qos==1) {
      if(duplicate && hasQos1(s,packetId)) { (void)sendAck(x,0x40,packetId); return; }
      if(retainFlag && !storeRetained(topic,payload,length,1)) { disconnect(x); return; }
      rememberQos1(s,packetId); broadcast(topic,payload,length,1,retainFlag);
      (void)sendAck(x,0x40,packetId); return;
    }
    const int existing=findIncomingQos2(s,packetId);
    if(existing>=0) { (void)sendAck(x,0x50,packetId); return; }
    int slot=-1; for(size_t k=0;k<MaxInflight;k++) if(!s.incomingQos2[k].used) { slot=(int)k; break; }
    if(slot<0 || length>MaxPacket) { disconnect(x); return; }
    IncomingQos2 &incoming=s.incomingQos2[slot]; memset(&incoming,0,sizeof(incoming));
    incoming.used=true; incoming.packetId=packetId; incoming.length=(uint16_t)length; incoming.retain=retainFlag;
    strncpy(incoming.topic,topic,TopicBytes-1); incoming.topic[TopicBytes-1]=0;
    if(length) memcpy(incoming.payload,payload,length);
    (void)sendAck(x,0x50,packetId); // PUBREC; delivery waits for PUBREL.
  }
  void handleSubscribe(size_t x, const uint8_t *p, size_t n) {
    if(n<3) { disconnect(x); return; }
    size_t i=2; const uint16_t packetId=(uint16_t)((p[0]<<8)|p[1]);
    if(packetId==0) { disconnect(x); return; }
    uint8_t reply[MaxPacket+2]; bool replay[MaxRetained]={}; reply[0]=p[0]; reply[1]=p[1]; size_t count=0;
    while(i<n) {
      char filter[TopicBytes]={};
      if(!readString(p,n,i,filter,sizeof(filter)) || i>=n || count>=MaxPacket) { disconnect(x); return; }
      const uint8_t requested=p[i++]; int slot=-1;
      if(requested<=2 && validFilter(filter)) {
        for(size_t k=0;k<MaxSubscriptions;k++) if(clients_[x].subscriptions[k].used && eq(clients_[x].subscriptions[k].filter,filter)) { slot=(int)k; break; }
        if(slot<0) for(size_t k=0;k<MaxSubscriptions;k++) if(!clients_[x].subscriptions[k].used) { slot=(int)k; break; }
      }
      if(slot<0) { reply[2+count++]=0x80; continue; }
      Subscription &sub=clients_[x].subscriptions[slot]; sub.used=true; sub.qos=requested;
      strncpy(sub.filter,filter,TopicBytes-1); sub.filter[TopicBytes-1]=0;
      reply[2+count++]=requested;
      if(subscribeCb_) subscribeCb_(subscribeCtx_,filter,requested);
      for(size_t k=0;k<MaxRetained;k++) if(retained_[k].used && matches(filter,retained_[k].topic)) replay[k]=true;
    }
    if(!sendPacket(x,0x90,reply,2+count)) return;
    // MQTT ordering: SUBACK precedes all retained PUBLISH packets. Keep the
    // matching slots pending until their QoS in-flight capacity is available.
    for(size_t k=0;k<MaxRetained;k++) if(replay[k] && retained_[k].used)
      clients_[x].pendingRetainedGeneration[k]=retained_[k].generation;
    servicePendingRetained(x);
  }
  void handleUnsubscribe(size_t x, const uint8_t *p, size_t n) {
    if(n<4) { disconnect(x); return; }
    size_t i=2; const uint16_t packetId=(uint16_t)((p[0]<<8)|p[1]);
    if(packetId==0) { disconnect(x); return; }
    while(i<n) {
      char filter[TopicBytes]={};
      if(!readString(p,n,i,filter,sizeof(filter)) || !validFilter(filter)) { disconnect(x); return; }
      for(size_t k=0;k<MaxSubscriptions;k++) if(clients_[x].subscriptions[k].used && eq(clients_[x].subscriptions[k].filter,filter)) {
        memset(&clients_[x].subscriptions[k],0,sizeof(Subscription)); break;
      }
    }
    (void)sendAck(x,0xB0,packetId);
  }
  void handleAck(size_t x, uint8_t type, uint8_t flags, const uint8_t *p, size_t n) {
    const bool validFlags = type==6 ? (flags==2 || flags==10) : flags==0;
    if(!validFlags || n!=2) { disconnect(x); return; }
    const uint16_t id=(uint16_t)((p[0]<<8)|p[1]); if(id==0) { disconnect(x); return; }
    ClientSlot &s=clients_[x]; const int index=findOutgoing(s,id);
    if(type==6) { // PUBREL from a client: finish its inbound QoS 2 flow.
      const int incoming=findIncomingQos2(s,id);
      if(incoming>=0) {
        IncomingQos2 &v=s.incomingQos2[incoming];
        if(v.retain && !storeRetained(v.topic,v.payload,v.length,2)) { disconnect(x); return; }
        broadcast(v.topic,v.payload,v.length,2,v.retain);
        memset(&v,0,sizeof(v));
      }
      (void)sendAck(x,0x70,id); // also completes duplicate/unknown PUBREL.
      return;
    }
    if(index<0) return;
    Outgoing &o=s.outgoing[index];
    if(type==4 && o.stage==OUT_WAIT_ACK && o.qos==1) { memset(&o,0,sizeof(o)); return; }
    if(type==5 && o.qos==2) {
      if(o.stage==OUT_WAIT_REC) { o.stage=OUT_WAIT_COMP; o.retries=0; o.sentAt=FLPROG_MQTT_BROKER_NOW(); o.dup=false; (void)sendAck(x,0x62,id); }
      else if(o.stage==OUT_WAIT_COMP) (void)sendAck(x,0x6A,id);
      return;
    }
    if(type==7 && o.stage==OUT_WAIT_COMP && o.qos==2) memset(&o,0,sizeof(o));
  }
  void handlePacket(size_t x) {
    ClientSlot &s=clients_[x]; const uint8_t type=s.fixed>>4, flags=s.fixed&15;
    s.lastActivityAt=(uint32_t)FLPROG_MQTT_BROKER_NOW();
    const uint8_t *p=s.rx; const size_t n=s.bodyLen;
    if(type==1) { if(flags!=0) { connack(x,1); return; } (void)handleConnect(x,p,n); return; }
    if(!s.connected) { disconnect(x); return; }
    if(type==3) { handleIncomingPublish(x,flags,p,n); return; }
    if(type==8) { if(flags!=2) { disconnect(x); return; } handleSubscribe(x,p,n); return; }
    if(type==10) { if(flags!=2) { disconnect(x); return; } handleUnsubscribe(x,p,n); return; }
    if(type==4 || type==5 || type==6 || type==7) { handleAck(x,type,flags,p,n); return; }
    if(type==12 && flags==0 && n==0) { (void)sendPacket(x,0xD0,nullptr,0); return; }
    if(type==14 && flags==0 && n==0) { disconnect(x); return; }
    // QoS 1/2 client-to-server acknowledgements and MQTT 5 are unsupported.
    disconnect(x);
  }
  void consume(size_t x, uint8_t b) {
    ClientSlot &s=clients_[x];
    if(!s.headerSeen) { s.headerSeen=true; s.fixed=b; s.readingLength=true; s.remBytes=0; s.remaining=0; s.bodyLen=0; return; }
    if(s.readingLength) {
      if(++s.remBytes>4) { disconnect(x); return; }
      s.remaining|=(uint32_t)(b&127U)<<((s.remBytes-1U)*7U);
      if(b&128U) return;
      if((s.remBytes>1 && s.remaining < (1UL << ((s.remBytes-1U)*7U))) || s.remaining>MaxPacket) { disconnect(x); return; }
      s.readingLength=false;
      if(s.remaining==0) { s.headerSeen=false; handlePacket(x); }
      return;
    }
    if(s.bodyLen>=MaxPacket || s.bodyLen>=s.remaining) { disconnect(x); return; }
    s.rx[s.bodyLen++]=b;
    if(s.bodyLen==s.remaining) { s.headerSeen=false; handlePacket(x); }
  }
  void serviceRetries(size_t x, uint32_t now) {
    ClientSlot &s=clients_[x];
    for(size_t i=0;i<MaxInflight;i++) {
      Outgoing &o=s.outgoing[i]; if(!o.used || (uint32_t)(now-o.sentAt)<FLPROG_MQTT_BROKER_RETRY_MS) continue;
      if(o.retries>=FLPROG_MQTT_BROKER_MAX_RETRIES) { disconnect(x); return; }
      o.retries++; o.sentAt=now; o.dup=true;
      bool ok=false;
      if(o.stage==OUT_WAIT_COMP) ok=sendAck(x,0x6A,o.packetId);
      else ok=sendPublish(x,o.topic,o.payload,o.length,o.qos,o.retain,true,o.packetId);
      if(!ok) { disconnect(x); return; }
    }
  }

public:
  FLProgNetworkMqttBrokerEngine()
      : user_(nullptr), pass_(nullptr), clientLimit_(MaxClients),
        publishCtx_(nullptr), subscribeCtx_(nullptr), publishCb_(nullptr), subscribeCb_(nullptr),
        liveDeliveryDrops_(0) {
    for(size_t i=0;i<MaxClients;i++) clearSlot(clients_[i]);
    memset(retained_,0,sizeof(retained_));
  }
  bool begin(const char *username=nullptr, const char *password=nullptr) {
    if((username==nullptr)!=(password==nullptr)) return false;
    user_=username; pass_=password; return true;
  }
  bool setClientLimit(size_t limit) { if(limit==0 || limit>MaxClients) return false; clientLimit_=limit; return true; }
  void reset() {
    for(size_t i=0;i<MaxClients;i++) { if(clients_[i].used) clients_[i].io.stop(); clearSlot(clients_[i]); }
    memset(retained_,0,sizeof(retained_)); clientLimit_=MaxClients; user_=pass_=nullptr;
    liveDeliveryDrops_=0;
  }
  void onPublish(void(*cb)(void*,const char*,const uint8_t*,size_t,uint8_t,bool), void *ctx=nullptr) { publishCb_=cb; publishCtx_=ctx; }
  void onSubscribe(void(*cb)(void*,const char*,uint8_t), void *ctx=nullptr) { subscribeCb_=cb; subscribeCtx_=ctx; }
  bool addClient(const ClientT &client) {
    size_t count=0; for(size_t i=0;i<MaxClients;i++) if(clients_[i].used) count++;
    if(count>=MaxClients) return false;
    for(size_t i=0;i<MaxClients;i++) if(!clients_[i].used) {
      clearSlot(clients_[i]); clients_[i].io=client; clients_[i].used=true;
      clients_[i].lastActivityAt=(uint32_t)FLPROG_MQTT_BROKER_NOW(); return true;
    }
    return false;
  }
  void poll() {
    const uint32_t now=(uint32_t)FLPROG_MQTT_BROKER_NOW();
    for(size_t i=0;i<MaxClients;i++) if(clients_[i].used) {
      ClientSlot &s=clients_[i];
      if(!s.io.connected()) { disconnect(i); continue; }
      serviceRetries(i,now); if(!s.used) continue;
      size_t budget=512;
      while(s.used && budget-- && s.io.available()>0) {
        const int b=s.io.read(); if(b<0) break; consume(i,(uint8_t)b);
      }
      const uint32_t afterRead=(uint32_t)FLPROG_MQTT_BROKER_NOW();
      if(s.used && !s.connected &&
         (uint32_t)(afterRead-s.lastActivityAt)>=FLPROG_MQTT_BROKER_CONNECT_TIMEOUT_MS) {
        disconnect(i); continue;
      }
      if(s.used && s.connected && s.keepAliveSeconds>0 &&
         (uint32_t)(afterRead-s.lastActivityAt) >= (uint32_t)s.keepAliveSeconds*1500UL) {
        disconnect(i); continue;
      }
      servicePendingRetained(i);
    }
  }
  bool publish(const char *topic, const uint8_t *payload, size_t length,
               uint8_t qos=0, bool retainFlag=false) {
    if(!validTopic(topic) || qos>2 || (length && !payload) ||
       length>MaxPacket || strlen(topic)+2U+length>MaxPacket) return false;
    if(retainFlag && !storeRetained(topic,payload,length,qos)) return false;
    for(size_t i=0;i<MaxClients;i++) deliver(i,topic,payload,length,qos,false);
    return true;
  }
  size_t connectedClients() const {
    size_t n=0; for(size_t i=0;i<MaxClients;i++) if(clients_[i].used && clients_[i].connected) n++; return n;
  }
  uint32_t liveDeliveryDrops() const { return liveDeliveryDrops_; }
};
