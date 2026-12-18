// D0 fixtures use only public synthetic keys (OMC1.md section 10).
#include "host_fixture.hpp"
#include "match.hpp"
#include "omc/omc1.h"
#include "omc_sign.hpp"
#include <cassert>
#include <deque>
#include <fstream>
#include <iostream>

using namespace ygonline;
namespace {
using V=json::Value;
V parse(const std::string& s) { auto v=json::parseLoose(s); assert(v); return *v; }
std::string str(const V& v,const char* key) { return v.str(key).value_or(""); }
int num(const V& v,const char* key) { return int(v.integer(key,0,999999).value_or(-1)); }
std::string bytes(const void* p,size_t n) {return std::string(static_cast<const char*>(p),n);}
std::string decode(const std::string& s) {
  std::string out;
  for(size_t i=0;i<s.size();i+=2) out+=char(std::stoi(s.substr(i,2),nullptr,16));
  return out;
}
std::vector<std::string> fields(const std::string& list,int key) {
  std::vector<std::string> out;
  for (size_t i=0;i<list.size();) {
    int k=list.at(i++); size_t n=0;
    for (int j=0;j<4;j++) n=(n<<8)|uint8_t(list.at(i++));
    if (k==key) out.push_back(list.substr(i,n));
    i+=n;
  }
  return out;
}
struct Trace {
  std::string name,ticket,receipt,roster,policy,mode;
  std::vector<std::string> hellos;
  int n,m;
  explicit Trace(std::string stem):name(stem) {
    std::ifstream file("tests/omc1/"+name+".txt");
    std::string k,h;
    while (file>>k>>h) {
      if(k=="TICKET") ticket=decode(h);
      if(k=="HELLO") hellos.push_back(decode(h));
      if(k=="COMPLETE") receipt=decode(h);
    }
    assert(!ticket.empty() && !receipt.empty());
    roster=fields(ticket,7).at(0); policy=fields(ticket,8).at(0);
    mode=fields(ticket,4).at(0).substr(32+std::strlen("ports-test@1")+1);
    n=roster[0]; m=roster[1];
    assert(int(hellos.size())==n*(n-1));
  }
  int owner(int i) const { return roster[3+n+4*i]; }
  int port(int i) const { return roster[2+n+4*i]; }
};
std::string peer(int i) {return "machine-"+std::to_string(9-i);}
struct Channel:MatchChannel {
  std::deque<std::pair<uint16_t,std::string>> packets;
  std::function<void(int,std::string)> deliver;
  State state(uint16_t) const override {return Up;}
  void send(uint16_t id,const void* p,size_t n) override {deliver(id-1,bytes(p,n));}
  size_t read(uint16_t,uint8_t*,uint32_t) override {assert(false);return 0;}
  size_t readAny(uint16_t& id,uint8_t* p) override {
    if (packets.empty()) return 0;
    auto f=packets.front(); packets.pop_front(); id=f.first;
    std::memcpy(p,f.second.data(),f.second.size()); return f.second.size();
  }
};
struct Machine:Site {
  int id,conn=0,seats=0,asked=0,opens=0;
  std::shared_ptr<Channel> channel=std::make_shared<Channel>();
  std::unique_ptr<Match> match;
  omc_config_v4 config{};
  omc_callbacks_v4 cb{};
  std::string received;
  std::string random(size_t n) override {return std::string(n,char((n==16?60:40)+id));}
  void push(const std::string& message) {
    auto p=Object().str("type","net").num("conn",conn).str("event","message").str("data",message);
    match->line("yg "+Object().raw("push",p.text()).text());
  }
  std::string phase() const {char buf[2048];assert(match->status(buf,sizeof buf)>0);return str(parse(buf),"phase");}
  ~Machine() {if(cb.done)cb.done(cb.ctx);}
};
struct Group {
  Trace t;
  Clock loop;
  Machine a[4];
  std::string players="[",peers="[";
  bool room, closeRejected=false, rejectedClosed=false;
  enum Equiv { Same, Ticket, Go, Invalid } equiv;
  std::string tags, group;
  explicit Group(const std::string& name,Equiv eq=Same):t(name),room(t.policy[2]),equiv(eq) {
    const std::string other(64,'0'), first=matchHex(omcSha256(t.mode));
    tags=other+","+first;
    group=Object().str("group",eq==Invalid?first:other).raw("tags","["+json::quote(other)+","+json::quote(first)+"]").text();
    for(int i=0;i<t.n;i++) {
      if(i) peers+=',',players+=',';
      peers+=json::quote(peer(i));
      int j=t.n-1-i;
      players+=Object().str("id",peer(j)).num("peerId",j).text();
      auto& x=a[i];x.id=i;
      for(int p=0;p<t.m;p++) if(t.owner(p)==i) x.seats++;
      x.channel->deliver=[this,i](int j,std::string s){a[j].channel->packets.emplace_back(i+1,s);};
      MatchConfig c;c.slug="game";c.profile="ports-test@1";c.fingerprint=i && eq!=Same?other:first;
      c.issuerName="pool.example"; c.issuerKey=OmcSession(std::string(32,90)).publicKey();
      c.maxMinor=i==1?2:3;
      c.modes.push_back({t.mode,"fixture",t.m,t.m,2});
      c.seats=x.seats;
      x.match=std::make_unique<Match>(loop,x,c,[this,i](const std::string& line){
        auto req=parse(line.substr(3));loop.post([this,i,req]{answer(i,req);});return true;
      },[&x](const V&){return x.channel;});
      auto options=Object().str("mode",t.mode).flag("ranked",t.policy[1]!=0);
      if(room) options.str("room","abcdef");
      x.match->find(room?"room":"queue",options.text());
    }
    peers+="]";players+="]";pump();
  }
  void pump() {
    for(int turn=0;turn<30;turn++) {
      loop.turn();
      for(int i=0;i<t.n;i++) a[i].match->tick();
    }
  }
  void answer(int i,const V& req) {
    auto& x=a[i];
    const auto type=str(req,"type");
    Object out;bool ok=true;
    if(type=="hello") out.flag("app",true).raw("netBroker",R"({"mode":"yougame","direct":{}})");
    if(type=="playerSeat") {
      const auto index=num(req,"seat");assert(x.asked++==index);
      int p=0,seen=0;
      while(p<t.m && (t.owner(p)!=i || seen++!=index)) p++;
      assert(p<t.m);
      OmcSession player(std::string(32,char(10+t.port(p))));
      auto sig=player.sign(omcDelegationBytes("ports-test@1",decode(str(req,"session")),index,1800003600));
      out.str("player",matchHex(player.publicKey())).str("delegation",matchHex(sig)).num("notAfter",1800003600)
         .str("voucher",matchHex("voucher"+std::to_string(t.port(p))));
    }
    if(type=="mpTicket" || type=="mpFriendRoom") {
      assert(num(req,"omc_major")==1 && num(req,"local_players")==x.seats && x.asked==x.seats);
      assert(str(*req.get("lobby"),"compatibility")=="OMC1:fixture");
      assert(int(req.get("omc_seats")->array.size())==x.seats);
      for(const auto& s:req.get("omc_seats")->array) assert(!s.get("voucher"));
      out.str("ticket","fixture");
      if(equiv==Ticket) out.raw("equiv",group);
    }
    if(type=="netOpen") out.num("conn",++x.conn);
    if(type=="directOpen") {
      x.opens++;
      int j=0;while(j<t.n && str(req,"peer")!=peer(j)) j++;
      assert(j<t.n && j!=i);
      if(i==0 && j==1) ok=false; // asymmetric failure: both must elect relay
      else out.num("link",j+1);
    }
    if(type=="matchReceipt") x.received=decode(str(req,"receipt"));
    if(type=="netSend") {
      const auto f=parse(str(req,"data"));const auto k=str(f,"t");
      if(str(f,"type")=="accept") {
        const auto& identity=*f.get("identity");
        assert(int(identity.get("seats")->array.size())==x.seats);
        assert(str(f,"commit_digest")==matchHex(omcSha256(t.name)));
        assert(str(identity,"sig")==omcBase64(OmcSession(std::string(32,char(40+i))).sign("yougame accept1"+std::string(16,char(0xaa)))));
      }
      if(k=="msg" || k=="omc") {
        const auto to=str(f,"to");
        if(closeRejected && i==1 && to==peer(0) && str(*f.get("d"),"k")=="link") {
          // We answered yes to peer zero's no. Peer two still owes us an answer.
          assert(str(*f.get("d"),"v")=="yes" && x.phase()=="room");
          assert(x.match->line(R"(yg {"push":{"type":"direct","event":"close","link":1}})"));
          assert(x.phase()=="room");
          rejectedClosed=true;
        }
        if(to.empty()) assert(k=="msg" && str(*f.get("d"),"k")=="failed");
        for(int j=0;j<t.n;j++) if(i!=j && (to.empty() || to==peer(j)))
          a[j].push(Object().str("t",k).str("from",peer(i)).raw("d",dump(*f.get("d"))).text());
      }
    }
    auto reply=Object().raw("re",dump(*req.get("id"))).flag("ok",ok).raw("result",out.text());
    x.match->line("yg "+reply.text());
  }
  void start(bool mismatch=false,bool major=false,bool corrupt=false) {
    const std::string id(32,'a');
    const auto welcome=[&](int i){
      a[i].push(Object().str("t","welcome").str("me",peer(i)).str("host",peer(t.n-1))
                        .raw("room",R"({"omc":{"fps":600}})").raw("players",players).text());
    };
    if (room) for(int i=0;i<t.n;i++) welcome(i);
    for(int i=0;i<t.n;i++) {
      assert(a[i].conn==1);
      auto r=t.roster;
      if(mismatch && i==0) r.back()^=1; // valid R, but different from T
      auto o=Object().num("major",major?0:1).str("offer",matchHex(t.name)).str("roster",matchHex(r))
                     .str("policy",matchHex(t.policy)).raw("peers",peers);
      a[i].push(Object().str("type","proposal").str("id",id).raw("omc1",o.text()).text());
    }
    pump();
    if(major)return;
    for(int i=0;i<t.n;i++) {
      std::string pairs="[";
      for(int j=0;j<t.n;j++) if(j!=i) {
        if(pairs.size()>1)pairs+=',';
        auto secret=std::string(32,char(16*std::min(i,j)+std::max(i,j)));
        pairs+=Object().num("peer",j).str("secret",matchHex(secret)).text();
      }
      auto ticket=t.ticket;if(corrupt)ticket.back()^=1;
      auto o=Object().num("major",1).str("ticket",matchHex(ticket)).raw("pairs",pairs+"]");
      auto go=Object().str("type","go").str("proposal",id).str("room","abcdef").num("slot",i).raw("omc1",o.text());
      if(equiv==Go || equiv==Invalid) go.raw("equiv",group);
      a[i].push(go.text());
    }
    pump();
    if(mismatch || corrupt)return;
    for(int i=0;i<t.n;i++) {
      assert(a[i].conn==(room?1:2));
      if (!room) welcome(i);
    }
    pump();
  }
  void take() {
    for(int i=0;i<t.n;i++) {
      auto& x=a[i];auto& c=x.config;
      assert(x.phase()=="matched" && x.opens==t.n-1);
      unsigned char minor=255;
      assert(x.match->takeMesh(&c,&x.cb,&minor)==-1 && !x.cb.ctx);
      c.struct_size=sizeof c;c.roster.struct_size=sizeof c.roster;x.cb.struct_size=sizeof x.cb;
      assert(x.match->takeMesh(&c,&x.cb,&minor)==1 && minor==2);
      assert(x.match->takeMesh(&c,&x.cb,&minor)==0);
      assert(c.local_peer==i && c.roster.n_peers==t.n && c.roster.n_ports==t.m && int(c.n_pairs)==t.n-1);
      assert(bytes(c.ticket,c.ticket_len)==t.ticket && bytes(c.commit_digest,32)==omcSha256(t.name));
      assert(c.me->n_seats==x.seats && bytes(c.me->nonce,16)==std::string(16,char(60+i)));
      auto delegations=fields(t.receipt,3);
      for(int p=0;p<t.m;p++) {
        const auto& row=c.roster.ports[p];
        assert(row.peer_id==t.owner(p) && row.port==t.port(p));
        if(row.peer_id!=i) continue;
        const auto& s=c.me->seats[row.local_seat];
        assert(bytes(s.player,32)==fields(t.ticket,5)[p].substr(3));
        assert(delegations[p].size()==73 && delegations[p][0]==t.port(p));
        assert(bytes(s.delegation,64)==delegations[p].substr(9) && s.not_after==1800003600);
        assert(s.n_vouchers==1 && bytes(s.voucher[0],s.voucher_len[0])=="voucher"+std::to_string(row.port));
      }
    }
  }
  void exchange() {
    for(const auto& h:t.hellos) {
      auto& cb=a[int(h[24])].cb;
      cb.send(cb.ctx,h[25],h.data(),h.size());
    }
    pump();
    for(int i=0;i<t.n;i++) {
      auto& cb=a[i].cb;
      uint8_t from,path;char buf[1200];
      std::set<int> seen;
      while(auto len=cb.read(cb.ctx,&from,&path,buf,sizeof buf)) {
        assert(seen.insert(from).second && from!=i);
        assert(path==(i+from==1?OMC_PATH_RELAY:OMC_PATH_DIRECT));
        assert(std::find(t.hellos.begin(),t.hellos.end(),bytes(buf,len))!=t.hellos.end());
      }
      assert(int(seen.size())==t.n-1);
    }
    // The shared ring's connection ID must agree with header bytes 24 and 25.
    a[0].channel->packets.emplace_back(2,t.hellos.front());
    uint8_t from,path;char buf[1200];
    assert(!a[0].cb.read(a[0].cb.ctx,&from,&path,buf,sizeof buf));
  }
};
}
int main() {
  for(auto name:{"2+1","2+2","2+1+1","4x1"}) {
    Group g(name);g.start();g.take();g.exchange();
    for(int i=0;i<g.t.n;i++) g.a[i].match->receipt(g.t.receipt);
    g.pump();
    for(int i=0;i<g.t.n;i++) assert(g.a[i].received==g.t.receipt);
  }
  for(auto source:{Group::Ticket,Group::Go}) {
    Group g("2+2",source);g.start();g.take();
    for(int i=0;i<g.t.n;i++) assert(g.a[i].config.equiv && g.a[i].config.equiv==g.tags);
    assert(bytes(g.a[1].config.fingerprint,32)==std::string(32,0));
  }
  { Group g("2+2",Group::Invalid);g.start();assert(g.a[1].phase()=="idle"); }
  { Group g("2+1+1");g.closeRejected=true;g.start();assert(g.rejectedClosed);g.take();g.exchange();
    // A closed, mutually agreed direct link still voids the match.
    assert(g.a[0].match->line(R"(yg {"push":{"type":"direct","event":"close","link":3}})"));
    g.pump();
    for(int i=0;i<g.t.n;i++) assert(g.a[i].phase()=="idle");
  }
  { Group g("2+2");g.start();g.take();
    auto& x=g.a[0];
    // The driver's receipt is in the next loop batch, but the timer is due now.
    g.loop.post([&]{x.match->receipt(g.t.receipt);});
    x.cb.done(x.cb.ctx); x.cb={};
    x.match->tick();
    assert(x.phase()=="matched" && x.received.empty());
    g.pump();
    assert(x.phase()=="idle" && x.received==g.t.receipt);
  }
  { Group g("2+2");g.start(true);for(int i=0;i<2;i++) assert(g.a[i].phase()=="idle"); }
  { Group g("4x1");g.start(false,true);for(auto& x:g.a)assert(x.phase()=="idle"); }
  { Group g("4x1");g.start(false,false,true);for(auto& x:g.a)assert(x.phase()=="idle"); }
  { Group g("4x1");g.start();g.take();
    g.a[0].push(R"({"t":"leave","players":[{"id":"machine-9"},{"id":"machine-8"},{"id":"machine-7"}]})");
    g.pump();
    for(auto& x:g.a) {
      x.match->receipt(g.t.receipt);
      uint8_t from,path;char buf[1200];
      assert(!x.cb.read(x.cb.ctx,&from,&path,buf,sizeof buf));
    }
    g.pump();
    for(auto& x:g.a)assert(x.phase()=="idle" && x.received.empty());
  }
  std::cout<<"OMC1 native handoff and addressed links: ok\n";
}
