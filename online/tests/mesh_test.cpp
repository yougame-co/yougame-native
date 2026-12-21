// D0 fixtures use only public synthetic keys (OMC1.md section 10).
#include "host_fixture.hpp"
#include "match.hpp"
#include "omc/omc1.h"
#include "omc_sign.hpp"
#include <array>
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
  std::string name,ticket,receipt,roster,policy,mode,profile;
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
    const auto game=fields(ticket,4).at(0);
    profile=game.substr(32,game.find('\0',32)-32);
    mode=game.substr(33+profile.size());
    n=roster[0]; m=roster[1];
    assert(int(hellos.size())==n*(n-1));
  }
  int owner(int i) const { return roster[3+n+4*i]; }
  int port(int i) const { return roster[2+n+4*i]; }
  char& team(int i) { return roster[5+n+4*i]; }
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
  std::vector<V> controls;
  int closes=0;
  void done() { cb.done(cb.ctx); cb={}; }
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
  explicit Group(const std::string& name,Equiv eq=Same):t(name=="hosted"?"4x1":name),room(t.policy[2]),equiv(eq) {
    if (name=="hosted") {
      room=true;
      t.mode="2v2"; t.profile="brawl-pplus@0"; t.policy={0,0,1,0};
    }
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
      MatchConfig c;c.slug="game";c.profile=t.profile;c.fingerprint=i && eq!=Same?other:first;
      c.issuerName="pool.example"; c.issuerKey=OmcSession(std::string(32,90)).publicKey();
      c.maxMinor=i==1?2:3;
      if(name=="hosted") c.engineRelease="0.9.69";
      c.modes.push_back({t.mode,t.n==t.m?"omc-1:fixture":"fixture",t.m,t.m,t.n==t.m?1:2});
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
      auto sig=player.sign(omcDelegationBytes(t.profile,decode(str(req,"session")),index,1800003600));
      out.str("player",matchHex(player.publicKey())).str("delegation",matchHex(sig)).num("notAfter",1800003600)
         .str("voucher",matchHex("voucher"+std::to_string(t.port(p))));
    }
    if(type=="mpTicket" || type=="mpFriendRoom") {
      assert(num(req,"omc_major")==1 && num(req,"local_players")==x.seats && x.asked==x.seats);
      const auto& lobby=*req.get("lobby");
      assert(str(lobby,"compatibility")==(t.n==t.m?"omc-1:fixture":"OMC1:fixture"));
      assert(num(lobby,"minPlayers")==t.m && num(lobby,"maxLocalPlayers")== (t.n==t.m?1:2));
      assert(int(req.get("omc_seats")->array.size())==x.seats);
      for(const auto& s:req.get("omc_seats")->array) assert(!s.get("voucher"));
      if(room && t.mode=="2v2") {
        assert(type=="mpFriendRoom" && str(req,"queue")=="private" && str(req,"room")=="abcdef");
        assert(str(req,"omc_player")==matchHex(OmcSession(std::string(32,char(10+i))).publicKey()));
        assert(str(req,"omc_session")==matchHex(OmcSession(std::string(32,char(40+i))).publicKey()));
        assert(str(req,"omc_fingerprint")==matchHex(omcSha256(t.mode)));
      }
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
    if(type=="netClose") x.closes++;
    if(type=="netSend") {
      const auto f=parse(str(req,"data"));const auto k=str(f,"t");
      if (k=="omc1-offer" || k=="ready" || k=="begin" || f.str("type")=="matchReceipt" ||
          f.str("type")=="matchVoid") x.controls.push_back(f);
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

// Like rooms/src/omc1.ts, bind the exact JSON (including its whitespace) to
// T, then sign a synthetic completed result under that T with all four seats.
std::string be(uint64_t v,int width) {
  std::string out;
  while(width) out+=char(v>>(8*--width));
  return out;
}
std::string field(int k,const std::string& v) {return char(k)+be(v.size(),4)+v;}
struct HostedRoom:Group {
  const std::string claim=std::string(32,'a'), matchId="00000000-0000-4000-8000-000000000001";
  const std::string compatibility="omc-1:fixture:b0123456789abcdef:t:yg";
  const std::string fp=omcSha256(t.mode);
  OmcSession issuer{std::string(32,90)};
  std::string participants="[", offer, welcomeRoom;
  enum Fault { Good, Revision, Bytes, Digest, Signature, Player, Session, Host, Machine, Pairs, MatchId, Deadline,
               Retired, Away, Expired, Denied, Unbalanced };
  explicit HostedRoom(std::array<int,4> layout={0,0,1,1}):Group("hosted") {
    std::string keys="[", rows="[", teams="[";
    for(int i=0;i<4;i++) {
      if(i) participants+=',',keys+=',',rows+=',',teams+=',';
      t.team(i)=char(layout[i]);
      teams+=std::to_string(layout[i]);
      participants+=Object().str("id",peer(i)).str("connectionId",peer(i)).num("slot",i).num("localIndex",0)
                        .num("port",i).num("team",layout[i]).text();
      keys+=Object().str("player",peer(i)).str("playerKey",matchHex(player(i))).str("session",matchHex(session(i)))
                    .str("fingerprint",matchHex(fp)).text();
      rows+=Object().num("port",i).num("peer",i).num("seat",0).num("team",layout[i]).text();
    }
    participants+="]";
    teams+="]";
    const auto lobby=Object().num("version",1).num("minPlayers",4).num("maxLocalPlayers",1).str("compatibility",compatibility);
    welcomeRoom=Object().str("code","abcdef").str("mode",t.mode).num("size",4).str("queue","private")
                        .raw("lobby",lobby.text()).raw("omc",R"({"fps":450})").text();
    const auto d=Object().num("major",1).str("pool","omc-1:fixture").str("id",t.mode).str("profile","runtime")
        .str("omcProfile",t.profile).num("players",4).num("minPeers",4).num("maxPeers",4).num("teams",2)
        .raw("portTeams",teams).str("policy","void_all").num("queue",0).num("friends",1).num("replay",0);
    const auto hash=matchHex(omcSha256(t.roster));
    t.name=" "+Object().str("claim",claim).str("issuer","pool.example").num("deadline",1800001200)
        .str("code","abcdef").str("room","abcdef").str("matchId",matchId).num("revision",7)
        .str("compatibility",compatibility).str("mode",t.mode).num("k",4).num("min",4).num("maxLocal",1)
        .raw("declaration",d.text()).raw("peers",keys+"]").raw("ids",peers).raw("rows",rows+"]")
        .str("rosterHash",hash).str("rosterDigest",hash).str("pool","omc-1:fixture")
        .raw("teams",teams).str("queue","private").text();
    offer=omcBase64(t.name);
  }
  std::string player(int i) {return OmcSession(std::string(32,char(10+i))).publicKey();}
  std::string session(int i) {return OmcSession(std::string(32,char(40+i))).publicKey();}
  void sign(Fault fault) {
    auto ticket=field(1,"pool.example")+field(2,omcSha256(issuer.publicKey()).substr(0,8))+
        field(3,fields(t.ticket,3).at(0))+field(4,fp+t.profile+'\0'+t.mode);
    for(int i=0;i<4;i++)
      ticket+=field(5,std::string{char(i),0,t.team(i)}+player(fault==Player && i==3?4:i));
    ticket+=field(6,be(fault==Deadline?1800001201:1800001200,8))+field(7,t.roster)+field(8,t.policy)+
            field(9,omcSha256(fault==Digest?t.name.substr(1):t.name));
    t.ticket=ticket+field(15,issuer.sign("omc1 ticket"+ticket));
    if(fault==Signature) t.ticket.back()^=1;
    auto part=field(1,be(2,1))+field(2,t.profile)+field(3,t.mode)+field(4,t.roster)+field(5,t.policy)+
        field(6,omcSha256(t.ticket))+field(7,omcSha256(t.roster))+field(8,omcSha256("setup"))+
        field(9,be(1800000001,8))+field(10,be(0,8));
    std::string result=be(240,4)+std::string(48,0)+char(4),delegations;
    for(int i=0;i<4;i++) {
      part+=field(11,char(i)+session(i)+std::string(16,char(60+i))+fp);
      result+=t.roster.substr(6+4*i,4)+char(1+(t.team(i)!=t.team(0)))+std::string(5,0);
      const auto sig=OmcSession(std::string(32,char(10+i))).sign(omcDelegationBytes(t.profile,session(i),0,1800003600));
      delegations+=field(3,char(i)+be(1800003600,8)+sig);
    }
    part+=field(12,be(0,1));
    t.receipt=field(1,part)+field(2,result)+delegations+field(4,t.ticket);
    for(int i=0;i<4;i++) t.receipt+=field(5,char(i)+OmcSession(std::string(32,char(40+i)))
        .sign("omc1 result"+omcSha256(part)+result));
  }
  Object snapshot(const char* kind,int host=0,int revision=7) {
    return Object().str("t",kind).str("host",peer(host)).raw("players",players).raw("participants",participants).num("revision",revision);
  }
  void startHosted(Fault fault=Good) {
    a[0].push(Object().str("t","welcome").num("revision",4).str("me",peer(0)).str("host",peer(0))
                   .raw("room",welcomeRoom).raw("participants","[]").raw("players","[]").text());
    pump();
    assert(a[0].controls.empty());
    const int first=fault==Expired || fault==Away?6:7;
    a[0].push(snapshot("join",fault==Host,first).text());
    for(int i=1;i<4;i++) a[i].push(snapshot("welcome",fault==Host,first).str("me",peer(i)).raw("room",welcomeRoom).text());
    pump();
    if(fault==Host) return;
    const auto refusal=R"({"t":"command-error","action":"ready","code":"omc1_admission"})";
    if(first==6) {
      auto old=parse(t.name);
      const std::string oldClaim(32,'b');
      for(auto& [key,field]:old.object) {
        if(key=="claim") field.string=oldClaim;
        if(key=="revision") field.number=6;
      }
      for(auto& x:a) x.push(Object().str("t","omc1-offer").num("revision",6).str("claim",oldClaim)
                                    .str("offer",omcBase64(dump(old))).text());
      pump();
      for(auto& x:a) {
        assert(!x.controls.empty() && x.controls.back().str("t")=="ready" && x.controls.back().str("claim")==oldClaim);
        x.controls.clear();
      }
      if(fault==Away) {
        auto present=players;
        players.insert(2,"\"away\":true,");
        for(int i=0;i<3;i++) a[i].push(snapshot("lobby").raw("ready","[]").text());
        pump();
        for(int i=0;i<3;i++) assert(a[i].phase()=="room" && !a[i].closes && a[i].controls.empty());
        players=present;
        for(auto& x:a) x.push(snapshot("back").text());
      } else {
        // Rooms resets the lobby first, then refuses the old vote without a revision field.
        for(auto& x:a) {
          x.push(snapshot("lobby").raw("ready","[]").text());
          x.push(refusal);
        }
      }
      pump();
      for(auto& x:a) assert(x.phase()=="room" && !x.closes);
    }
    assert(a[0].controls.size()==1 && dump(a[0].controls.front())==R"({"t":"omc1-offer","revision":7})");
    if(fault==Session) {
      t.name.replace(t.name.find(matchHex(session(0))),64,matchHex(session(4)));
      offer=omcBase64(t.name);
    }
    for(auto& x:a) x.push(Object().str("t","omc1-offer").num("revision",7).str("claim",claim).str("offer",offer).text());
    pump();
    if(fault==Session || fault==Unbalanced) return;
    if(fault==Denied) {
      for(auto& x:a) x.push(refusal);
      pump();
      return;
    }
    for(auto& x:a) {
      assert(x.controls.size()==size_t(1+(x.id==0)));
      const auto& vote=x.controls.back();
      assert(vote.object.size()==5 && vote.str("t")=="ready" && vote.str("claim")==claim &&
             num(vote,"revision")==7 && vote.str("offer")==offer);
      const auto& id=*vote.get("identity");
      assert(id.object.size()==6 && id.str("session")==omcBase64(session(x.id)) && id.str("mode")==t.mode &&
             id.str("profile")==t.profile && id.str("fingerprint")==omcBase64(fp) &&
             id.str("sig")==omcBase64(OmcSession(std::string(32,char(40+x.id))).sign("yougame accept1"+decode(claim))));
    }
    a[0].push(snapshot("lobby").raw("ready","[]").text()); pump();
    assert(a[0].controls.size()==2);
    for(auto& x:a) x.push(snapshot("lobby").raw("ready",peers).text());
    pump();
    const auto& begin=a[0].controls.back();
    assert(a[0].controls.size()==3 && begin.object.size()==3 && begin.str("t")=="begin" &&
           num(begin,"revision")==7 && begin.str("claim")==claim);
    if(fault==Retired) {
      for(auto& x:a) x.push(snapshot("lobby",0,8).raw("ready",peers).text());
      pump();
      assert(a[0].controls.back().str("t")=="omc1-offer" && num(a[0].controls.back(),"revision")==8);
    }
    sign(fault);
    for(int i=0;i<4;i++) {
      std::string pairs="[";
      for(int j=0;j<4;j++) if(j!=i) {
        if(pairs.size()>1) pairs+=',';
        pairs+=Object().num("machine",fault==Pairs?i:j)
            .str("secret",matchHex(std::string(32,char(16*std::min(i,j)+std::max(i,j))))).text();
      }
      auto grant=Object().str("claim",claim).num("revision",fault==Revision?8:7)
          .str("offer",fault==Bytes?omcBase64(t.name.substr(1)):offer).str("ticket",matchHex(t.ticket))
          .num("machine",fault==Machine?(i+1)%4:i).raw("pairs",pairs+"]");
      if(i==3 && fault!=MatchId) a[i].push(grant.str("t","omc1-commit").text());
      else a[i].push(snapshot("start").str("matchId",fault==MatchId?"other":matchId).raw("omc1",grant.text()).text());
    }
    pump();
  }
};
void hostedTests(bool parity) {
  HostedRoom g({0,1,0,1});g.startHosted();g.take();g.exchange();
  for(auto& x:g.a) {
    assert(x.config.roster.policy.friends==1 && x.config.roster.policy.queue==0);
    assert(x.config.roster.port_mask[x.id]==1<<x.id);
    for(int i=0;i<4;i++) assert(x.config.roster.ports[i].team_id==i%2);
    x.match->receipt(Trace("4x1").receipt); // late file/callback for another T
    x.match->receipt(g.t.receipt);x.match->receipt(g.t.receipt);
    x.done();g.pump();
    const auto& r=x.controls.back();
    assert(r.str("type")=="matchReceipt" && r.str("room")=="abcdef" && r.str("matchId")==g.matchId &&
           num(r,"rev")==7 && r.str("receipt")==omcBase64(g.t.receipt) && x.received==g.t.receipt);
    assert(x.controls.size()==size_t(x.id?2:4) && x.closes==0); // keep alive for the other votes
  }
  for(auto& x:g.a) x.push(Object().str("t","result").str("matchId",g.matchId).flag("void",false).text());
  g.pump();
  for(auto& x:g.a) assert(x.phase()=="idle" && x.closes==1);
  HostedRoom v;v.startHosted();v.take();
  auto& lost=v.a[2];lost.done();v.pump();
  const auto& drop=lost.controls.back();
  assert(drop.str("type")=="matchVoid" && drop.str("room")=="abcdef" && drop.str("matchId")==v.matchId &&
         num(drop,"rev")==7 && drop.str("reason")=="drop" && num(drop,"frame")==0);
  for(auto& x:v.a) {
    x.push(Object().str("t","matchVoid").str("room","abcdef").num("rev",6).str("matchId",v.matchId).text());
    assert(x.phase()=="matched");
    x.push(Object().str("t","matchVoid").str("room","abcdef").num("rev",7).str("matchId",v.matchId).text());
    x.match->receipt(v.t.receipt);
  }
  v.pump();
  for(auto& x:v.a) assert(x.phase()=="idle" && x.closes==1 && x.received.empty());
  if(parity) {
    // Synthetic public fixture only, for the monorepo's offline Rooms verifier.
    std::cout<<Object().str("issuer",matchHex(g.issuer.publicKey())).raw("drop",dump(drop)).text()<<'\n';
    for(auto& x:g.a) std::cout<<dump(x.controls[x.id?0:1])<<'\n'<<dump(x.controls.back())<<'\n';
    return;
  }
  for(auto retry:{HostedRoom::Away,HostedRoom::Expired}) {
    HostedRoom resumed;resumed.startHosted(retry);resumed.take();
  }
  // Rooms permits non-consecutive IDs. Preserve them verbatim for the chosen profile.
  HostedRoom labels({7,201,201,7});labels.startHosted();labels.take();
  for(auto& x:labels.a) for(int i=0;i<4;i++)
    assert(x.config.roster.ports[i].team_id==(i==0 || i==3?7:201));
  for(auto teams:{std::array<int,4>{0,0,0,1},std::array<int,4>{0,1,2,1}}) {
    HostedRoom invalid(teams);invalid.startHosted(HostedRoom::Unbalanced);
    for(auto& x:invalid.a) assert(x.phase()=="idle" && !x.opens && x.controls.size()==size_t(x.id==0));
  }
  for(auto bad:{HostedRoom::Denied,HostedRoom::Revision,HostedRoom::Bytes,HostedRoom::Digest,HostedRoom::Signature,HostedRoom::Player,
                HostedRoom::Host,HostedRoom::Machine,HostedRoom::Pairs,HostedRoom::MatchId,HostedRoom::Deadline,HostedRoom::Retired}) {
    HostedRoom refused;refused.startHosted(bad);
    for(auto& x:refused.a) assert(x.phase()=="idle" && !x.opens);
  }
  HostedRoom wrong;wrong.startHosted(HostedRoom::Session);
  assert(wrong.a[0].phase()=="idle" && wrong.a[0].controls.size()==1);
}
}
int main(int argc,char** argv) {
  const bool parity=argc==2 && std::string(argv[1])=="--hosted";
  hostedTests(parity);
  if(parity) return 0;
  // Unpinned and undeclared clients cannot enter an explicit OMC1 pool.
  auto named=MatchConfig::read(R"({"modes":[{"id":"2v2","pool":"omc-1:fixture","players":4}]})",{});
  assert(named.validationError() && !named.omc1());
  named.issuerName="pool.example";named.issuerKey=std::string(32,'x');
  assert(!named.validationError() && named.omc1());
  auto wrong=MatchConfig::read(R"({"mode":"2v2","pool":"omc-0:fixture"})",named);
  assert(wrong.validationError() && !wrong.omc1());
  assert(MatchConfig::read(R"({"pool":"omc-1:fixture"})",{}).validationError());
  for(auto name:{"1+1","2+1","2+2","2+1+1","4x1"}) {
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
