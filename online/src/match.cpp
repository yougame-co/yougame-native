// Match flow ported, without Qt, from YouGame's own Dolphin plugin code (YouGameMatch/QueueRules).
#include "match.hpp"
#include "monocypher-ed25519.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace ygonline {
namespace {
using V = json::Value;
std::string str(const V& v, const char* k) { return v.str(k).value_or(""); }
V parse(const std::string& s) { auto v = json::parseLoose(s); return v ? std::move(*v) : V{}; }
void wipe(std::string& s) { crypto_wipe(s.data(),s.size()); s.clear(); }
std::string unhex(const std::string& s) {
  if (s.size()%2 || s.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return {};
  std::string out; out.reserve(s.size()/2);
  for (size_t i=0;i<s.size();i+=2) {
    const auto d=[](char c){ return c<='9'? c-'0' : (c|32)-'a'+10; };
    out += char(d(s[i])*16+d(s[i+1]));
  }
  return out;
}
// SHA-256 (FIPS 180-4), only for the join code's check byte.
std::string sha256(const std::string& m) {
  static const uint32_t K[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,
    0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,
    0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,
    0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,
    0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
  uint32_t h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
  std::string b=m; b+='\x80'; while (b.size()%64!=56) b+=char(0);
  const uint64_t bits=uint64_t(m.size())*8; for (int i=7;i>=0;i--) b+=char(bits>>(i*8));
  const auto r=[](uint32_t x,int n){ return (x>>n)|(x<<(32-n)); };
  for (size_t at=0;at<b.size();at+=64) {
    uint32_t w[64];
    for (int i=0;i<16;i++) w[i]=uint32_t(uint8_t(b[at+i*4]))<<24|uint32_t(uint8_t(b[at+i*4+1]))<<16|uint32_t(uint8_t(b[at+i*4+2]))<<8|uint8_t(b[at+i*4+3]);
    for (int i=16;i<64;i++) w[i]=w[i-16]+(r(w[i-15],7)^r(w[i-15],18)^(w[i-15]>>3))+w[i-7]+(r(w[i-2],17)^r(w[i-2],19)^(w[i-2]>>10));
    uint32_t a=h[0],bb=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
    for (int i=0;i<64;i++) {
      const uint32_t t1=hh+(r(e,6)^r(e,11)^r(e,25))+((e&f)^(~e&g))+K[i]+w[i], t2=(r(a,2)^r(a,13)^r(a,22))+((a&bb)^(a&c)^(bb&c));
      hh=g; g=f; f=e; e=d+t1; d=c; c=bb; bb=a; a=t1+t2;
    }
    h[0]+=a; h[1]+=bb; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
  }
  crypto_wipe(b.data(),b.size());
  std::string out; for (auto x:h) for (int i=3;i>=0;i--) out+=char(x>>(i*8));
  return out;
}
bool proposal(const std::string& p) { return p.size()==32 && p.find_first_not_of("0123456789abcdef")==std::string::npos; }
std::string words(const V& a) {
  const auto code = str(a,"code");
  if (code=="search_replaced" || code=="replaced") return "You're searching from another window.";
  if (code=="unreachable") return "Couldn't reach YouGame. Check your connection.";
  const auto error = str(a,"error");
  return error.empty()? "Couldn't go online. Try again." : error;
}
std::string clean(std::string s) { // NAME=value lines cannot carry embedded line breaks or NULs.
  for (auto& c:s) if (c=='\n' || c=='\r' || c=='\0') c=' ';
  return s;
}
// A go frame's (or ticket result's) `equiv: {group, tags}` as OMC_EQUIV's comma list, or "" unless
// it is exactly what libomc accepts: 2..24 lower-case 64-hex tags, strictly ascending, group the first,
// our own fingerprint among them.
// libomc refuses the whole ticket on a bad OMC_ line, so anything else sends nothing.
std::string lower(std::string s) { for (auto& c:s) if (c>='A'&&c<='F') c=char(c-'A'+'a'); return s; }
std::string equivTags(const json::Value* e,const std::string& mine) {
  if (!e || e->type!=json::Value::Type::Object || mine.size()!=64) return "";
  const auto* tags=e->get("tags");
  if (!tags || tags->type!=json::Value::Type::Array || tags->array.size()<2 || tags->array.size()>24) return "";
  std::string out, last;
  for (const auto& t:tags->array) {
    if (t.type!=json::Value::Type::String || t.string.size()!=64) return "";
    for (const char c:t.string) if (!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return "";
    if (!last.empty() && t.string<=last) return "";
    if (!out.empty()) out+=','; out+=t.string; last=t.string;
  }
  if (e->str("group")!=tags->array.front().string) return ""; // present, and the smallest tag
  return out.find(mine)==std::string::npos?"":out;          // our own build is one of them
}
std::string capped(std::string s,size_t n) { // the site's words, kept to whole UTF-8 characters
  if (s.size()<=n) return s;
  while (n && (static_cast<unsigned char>(s[n])&0xC0)==0x80) --n;
  s.resize(n); return s;
}
}
std::string matchHex(const std::string& bytes) {
  const char* h="0123456789abcdef";
  std::string out; out.reserve(bytes.size()*2);
  for (unsigned char c:bytes) { out+=h[c>>4]; out+=h[c&15]; }
  return out;
}
// An omc join code (omc src/udp.c): base32 of secret[10], ip[4] port[2] per address, then
// sha256(all before)[0]. Older copies in the same pools send and read these, so the room's
// "code" is one too; the address is 0.0.0.0:0 because the match link carries the packets.
static const char CODE_DIGITS[]="0123456789ABCDEFGHJKMNPQRSTVWXYZ";
std::string matchJoinCode(const std::string& secret) {
  if (secret.size()!=10) return {};
  std::string b; b.reserve(17); b+=secret; b.append(6,'\0'); auto h=sha256(b); b+=h[0]; wipe(h);
  std::string out; uint32_t acc=0; int have=0;
  for (unsigned char c:b) { acc=acc<<8|c; have+=8; while (have>=5) { have-=5; out+=CODE_DIGITS[acc>>have&31]; } }
  if (have) out+=CODE_DIGITS[acc<<(5-have)&31];
  wipe(b); acc=0;
  return out;
}
std::string matchCodeSecret(const std::string& code) {
  std::string b; b.reserve(10+4*6+1); uint32_t acc=0; int have=0;
  for (char c:code) {
    if (c>='a' && c<='z') c=char(c-32);
    if (c==' ' || c=='-' || c=='\n' || c=='\r') continue;
    if (c=='O') c='0';
    if (c=='I' || c=='L') c='1';
    const char* at=c?std::strchr(CODE_DIGITS,c):nullptr;
    if (!at) { wipe(b); return {}; }
    acc=acc<<5|uint32_t(at-CODE_DIGITS); have+=5;
    if (have>=8) { if (b.size()==10+4*6+1) { wipe(b); return {}; } have-=8; b+=char(acc>>have); }
  }
  acc=0;
  if (b.size()<10+7 || (b.size()-11)%6) { wipe(b); return {}; }
  auto body=b.substr(0,b.size()-1); auto h=sha256(body); wipe(body);
  const bool ok=h[0]==b.back(); wipe(h);
  std::string secret=ok?b.substr(0,10):std::string(); wipe(b);
  return secret;
}
namespace {
namespace fs = std::filesystem;
// UTF-8 paths on every OS; u8path is deprecated from C++20 on.
fs::path utf8Path(const std::string& s) {
#if __cplusplus >= 202002L || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
  return fs::path(std::u8string(s.begin(),s.end()));
#else
  return fs::u8path(s);
#endif
}
std::string utf8(const fs::path& p) {
  const auto u=p.u8string(); return std::string(u.begin(),u.end());
}
} // namespace
std::vector<std::string> Platform::listFiles(const std::string& dir,const std::string& suffix) {
  std::vector<std::string> out; std::error_code e;
  for (fs::directory_iterator it(utf8Path(dir),e),end; !e && it!=end; it.increment(e)) {
    const auto name=utf8(it->path().filename());
    if (name.size()>suffix.size() && name.compare(name.size()-suffix.size(),suffix.size(),suffix)==0 && it->is_regular_file(e))
      out.push_back(utf8(it->path()));
  }
  std::sort(out.begin(),out.end());
  return out;
}
std::string Platform::readFile(const std::string& path,size_t max) {
  std::error_code e; const auto n=fs::file_size(utf8Path(path),e);
  if (e || n==0 || n>max) return {};
  std::ifstream f(utf8Path(path),std::ios::binary); if (!f) return {};
  std::string out((std::istreambuf_iterator<char>(f)),std::istreambuf_iterator<char>());
  return out.size()==n?out:std::string();
}
bool Platform::removeFile(const std::string& path) { std::error_code e; return fs::remove(utf8Path(path),e); }
MatchConfig MatchConfig::read(const std::string& bytes, MatchConfig c) {
  const auto v=parse(bytes);
  const auto field=[&](const char* k,std::string& out){ if (auto s=v.str(k)) out=*s; };
  field("slug",c.slug); field("version",c.version); field("pool",c.pool); field("omc_pool",c.pool);
  field("omc_fingerprint",c.fingerprint); field("profile",c.profile); field("omc_profile",c.profile);
  field("omc_data_dir",c.dataDir);
  if (auto b=v.flag("staging")) c.staging=*b;
  c.seats=int(v.integer("seats",1,4).value_or(c.seats));
  if (const auto* m=v.get("modes"); m && m->type==V::Type::Array) {
    c.modePools.clear();
    for (const auto& e:m->array) {
      const auto id=e.str("id"); const auto pool=e.str("pool");
      if (id && pool && !id->empty() && !pool->empty()) c.modePools.emplace_back(*id,*pool);
    }
  }
  return c;
}
std::string MatchConfig::poolFor(const std::string& target) const {
  const auto t=parse(target);
  if (t.str("pool") || t.str("omc_pool")) return pool;
  const auto mode=t.str("mode").value_or("unranked");
  for (const auto& [id,p]:modePools) if (id==mode) return p;
  return pool;
}
struct Match::Link {
  std::shared_ptr<MatchChannel> channel;
  uint16_t id;
  std::atomic<bool> finished{false};
  MatchLinkCalls give() {
    // The driver owns this reference independently of Match/Session until done exactly once.
    auto* held=new std::shared_ptr<Link>(self.lock());
    MatchLinkCalls c;
    c.ctx=held;
    c.send=[](void* ctx,const void* p,size_t n){ auto& l=**static_cast<std::shared_ptr<Link>*>(ctx); l.channel->send(l.id,p,n); };
    c.read=[](void* ctx,uint8_t* p,uint32_t us){ auto& l=**static_cast<std::shared_ptr<Link>*>(ctx); return l.channel->read(l.id,p,us); };
    c.done=[](void* ctx){ auto* l=static_cast<std::shared_ptr<Link>*>(ctx); (*l)->finished=true; delete l; };
    return c;
  }
  std::weak_ptr<Link> self;
};
Match::Match(Loop& l, Platform& p, MatchConfig c, Send s, Channel open)
    :loop_(l),platform_(p),config_(std::move(c)),active_(config_),write_(std::move(s)),channelOpen_(std::move(open)) {}
Match::~Match() { wipe(sessionSeed_); wipe(identity_); wipe(secret_); wipe(output_); }
void Match::resetSnapshot() {
  std::lock_guard lock(snapshot_); failed_=false; wipe(output_); handed_=true; taken_=false;
}
void Match::show(const std::string& phase,const std::string& text,const std::string& error) {
  auto o=Object().str("phase",phase).str("text",text);
  if (!error.empty()) o.str("error",error);
  std::lock_guard lock(snapshot_);
  // Same phase, text and error as what next() last had to report: not a new event.
  if (o.text()==status_ && phase==phase_ && text==text_ && failed_==!error.empty()) return;
  phase_=phase; status_=o.text(); failed_=!error.empty(); text_=text; ++shown_;
}
void Match::ask(const std::string& type,const std::string& body,std::function<void(const V&)> done,int64_t timeout) {
  const auto id=++next_;
  const auto value=parse(body);
  Object o; o.num("id",id).str("type",type);
  for (const auto& [k,v]:value.object) if (k!="id" && k!="type") o.raw(k,dump(v));
  pending_.emplace(id,Pending{type,loop_.now()+timeout,generation_,std::move(done)});
  if (!write_("yg "+o.text()+"\n")) {
    // Same delivery discipline as real replies; never recursively fail a half-built request.
    pending_[id].until=loop_.now();
  }
}
void Match::find(const std::string& mode,const std::string& target) {
  const auto selectedRoom=str(parse(target),"room");
  if (mode=="room" && !selectedRoom.empty() && selectedRoom==friendRoom_) return;
  cancel();
  if (mode!="queue" && mode!="friend" && mode!="room" && mode!="invite") {
    // A game's own mistake, not a player's: say which call, so it shows in the game's first test.
    platform_.log("YouGame: find(\""+mode.substr(0,32)+"\") is not a match mode; use queue, friend, room or invite.");
    return fail("Choose queue, friend, room or invite.");
  }
  if (!target.empty()) { auto v=json::parse(target); if (!v || v->type!=V::Type::Object) return fail("Couldn't read the match options."); }
  mode_=mode; target_=target; active_=MatchConfig::read(target,config_);
  if (active_.slug.empty()) return fail("This game hasn't set its YouGame slug.");
  const auto t=parse(target);
  auto name=str(t,"name");
  const auto first=name.find_first_not_of(" \t\r\n");
  name=first==std::string::npos?"":name.substr(first,name.find_last_not_of(" \t\r\n")-first+1);
  if (mode=="friend" && name.empty()) return fail("Enter your friend's YouGame name or player code.");
  if (mode=="room" && str(t,"room").empty()) return fail("Choose the room to join.");
  searchText_= mode=="friend"? "Waiting for "+name+"..." : mode=="invite"? "Pick a friend in YouGame..." : mode=="room"? "Waiting for your friend..." : "Looking for an opponent...";
  Object lobby; lobby.num("version",1).num("minPlayers",2).num("maxLocalPlayers",active_.seats);
  // A manifest that declares its pools per mode (modes[].pool) queues in that mode's pool with no extra line.
  active_.pool=active_.poolFor(target);
  if (!active_.pool.empty()) lobby.str("compatibility",active_.pool);
  Object req; req.num("players",2).str("mode",t.str("mode").value_or("unranked")).flag("ranked",t.flag("ranked").value_or(false)).raw("lobby",lobby.text());
  // The site looks this copy's replay-equivalence group up by its omc name tag when the build posted no playback
  // result of its own (another build's result naming this tag puts both in one group). Only a well-formed tag is sent.
  if (unhex(active_.fingerprint).size()==32) req.str("omc_fingerprint",lower(active_.fingerprint));
  if (mode=="friend") req.str("direct",name);
  if (mode=="room") { friendRoom_=str(t,"room"); req.str("room",friendRoom_); }
  request_=req.text(); requestType_="mpTicket";
  finding_=true; helloTries_=0; helloAt_=0;
  show("queue",searchText_);
  hello();
}
void Match::hello() {
  helloAt_=loop_.now(); ++helloTries_;
  ask("hello",Object().str("game",active_.slug).str("version",active_.version).str("engine","native").num("connects",1).text(),[this](const V& a){
    const auto* r=a.get("result");
    if (a.flag("ok")!=true || !r) return;
    hello_=*r; withoutApp_=r->flag("app")==false;
    const auto* b=r->get("netBroker");
    broker_=b && b->str("mode")=="internet"; links_=b && b->get("direct") && b->get("direct")->type==V::Type::Object;
    if (auto* p=r->get("player")) playerName_=str(*p,"name");
    if (finding_ && broker_) begin();
  },5000);
}
void Match::begin() {
  finding_=false;
  if (mode_=="invite") {
    ask("mpFriend",Object().num("players",2).str("mode",parse(request_).str("mode").value_or("unranked")).text(),[this](const V& a){
      if (a.flag("ok")!=true) { if (str(a,"code")=="cancelled") return cancel(); return fail(words(a)); }
      const auto* r=a.get("result"); const auto room=r? r->str("code").value_or(str(*r,"room")):"";
      if (room.empty()) return fail("YouGame didn't name a friend's room.");
      friendRoom_=room;
      auto req=parse(request_); req.object.emplace_back("room",parse(json::quote(room))); request_=dump(req);
      requestType_="mpFriendRoom"; ticket();
    },600000);
  } else {
    // As BO does for a copy started on its own, the app's page proves the invited room first.
    if (mode_=="room" && !withoutApp_) requestType_="mpFriendRoom";
    ticket();
  }
}
void Match::ticket(bool renew) {
  ask(requestType_,request_,[this,renew](const V& a){
    if (a.flag("ok")!=true && !renew) {
      if (str(a,"code")=="cancelled") return cancel();
      if (str(a,"code")=="signedOut" && withoutApp_ && !signing_) {
        signing_=true; show("signing_in","Sign in to YouGame in your browser...");
        ask("signIn","{}",[this](const V& result){
          if (result.flag("ok")!=true) return fail(words(result));
          const auto* r=result.get("result"); const auto* c=r?r->get("code"):nullptr;
          const bool opened=r && r->flag("opened")==true;
          if (c) show("signing_in",std::string(opened?"Sign in to YouGame in your browser. No browser? ":"")+"Open "+str(*c,"verify_url")+" and enter the code "+str(*c,"user_code"));
        });
        return;
      }
      return fail(words(a));
    }
    if (a.flag("ok")==true && a.get("result")) { ticket_=*a.get("result"); ticketAt_=loop_.now(); }
    if (renew) return connect(room_.empty()?friendRoom_:room_);
    seat();
    const bool inRoom=mode_=="friend" || !str(ticket_,"room").empty() || !friendRoom_.empty();
    if (inRoom && friendRoom_.empty()) friendRoom_=str(ticket_,"room");
    show(inRoom?"room":"queue",searchText_); roomAt_=loop_.now();
    connect("");
  });
}
void Match::seat() {
  wipe(identity_); wipe(sessionSeed_); voucher_.clear();
  sessionSeed_=platform_.random(32);
  if (sessionSeed_.size()!=32) return fail("Couldn't make the match's signing key.");
  uint8_t seed[32], secret[64], pub[32];
  std::memcpy(seed,sessionSeed_.data(),32); crypto_ed25519_key_pair(secret,pub,seed);
  crypto_wipe(seed,sizeof seed);
  crypto_wipe(secret,sizeof secret);
  askingSeat_=true;
  // playerSeat's existing profile default is useful to any game; a fingerprint/pool may be a
  // compatibility label rather than an OMC profile, so don't substitute either for the profile.
  const auto profile=active_.profile.empty()? active_.slug+"@0":active_.profile;
  ask("playerSeat",Object().str("profile",profile).str("session",matchHex(std::string(reinterpret_cast<char*>(pub),32))).text(),[this](const V& a){
    askingSeat_=false;
    const auto* r=a.get("result");
    if (a.flag("ok")==true && r) {
      const auto p=unhex(str(*r,"player")), d=unhex(str(*r,"delegation"));
      if (p.size()==32 && d.size()==64) {
        std::string expires(8,'\0'); const auto at=uint64_t(r->integer("notAfter",0,9007199254740991LL).value_or(0));
        for (int i=0;i<8;++i) expires[i]=char(at>>(56-8*i));
        std::string raw; raw.reserve(sessionSeed_.size()+p.size()+expires.size()+d.size());
        raw+=sessionSeed_; raw+=p; raw+=expires; raw+=d;
        identity_=matchHex(raw); wipe(raw); voucher_=str(*r,"voucher");
      }
    }
    if (identity_.empty()) {
      const auto code=str(a,"code");
      platform_.log("YouGame: no player seat for this match ("+(code.empty()?std::string("bad answer"):code)+"); playing without a signed identity.");
    }
    start();
  },4000);
}
void Match::connect(const std::string& room) {
  Object req; req.str("ticket",str(ticket_,"ticket"));
  if (!room.empty()) req.str("room",room);
  if (phase_=="queue") { req.num("accept",1); opted_=false; }
  connError_.clear();
  ask("netOpen",req.text(),[this](const V& a){
    const auto* r=a.get("result");
    if (a.flag("ok")!=true || !r) { if (phase_=="matched") return rejoin(); return fail(words(a)); }
    conn_=r->integer("conn",1,9007199254740991LL).value_or(0); pingAt_=loop_.now();
    if (!conn_) return fail("Couldn't open the match's room.");
  });
}
void Match::send(int64_t conn,const std::string& data) { if (conn) ask("netSend",Object().num("conn",conn).str("data",data).text()); }
void Match::peerSend(const std::string& k,const std::string& v) { send(conn_,Object().str("t","msg").raw("d",Object().str("k",k).str("v",v).text()).text()); }
void Match::frame(const V& f,bool held) {
  const auto t=str(f,"t"), wire=str(f,"type"), kind=t.empty()? wire:t;
  if (held) {
    if (kind!="cancelled" || str(f,"reason")!="didnt-start" || phase_=="matched") return;
    const auto conn=std::exchange(held_,0); proposal_.clear(); requeue_=false;
    ++generation_; endRoom(); conn_=conn; pingAt_=loop_.now(); show("queue","Couldn't reach the other player. Searching again..."); seat(); return;
  }
  if (phase_=="queue" && (!wire.empty() || t=="proposal")) opted_=true;
  if (phase_=="queue" && kind=="proposal") {
    const auto p=str(f,"id"); if (proposal(p)) send(conn_,Object().str("type","accept").str("proposal",p).text()); return;
  }
  if (phase_=="queue" && kind=="cancelled") return;
  if (phase_=="queue" && (kind=="matched" || kind=="go")) {
    room_=str(f,"room"); player_=static_cast<int>(f.integer("slot",0,1).value_or(1)); equiv_=equivTags(f.get("equiv"),lower(active_.fingerprint)); framed_=true;
    const auto p=str(f,"proposal");
    if (opted_ && kind=="go" && proposal(p)) { closeHeld(); held_=std::exchange(conn_,0); proposal_=p; goAt_=heldPingAt_=loop_.now(); }
    else closeConn(conn_);
    roomAt_=loop_.now(); show("room","Opponent found. Starting the match...");
    if (room_.empty()) return failMatch("YouGame didn't name a match room.",true);
    // Rooms remembers a go's renewed ticket itself. Passing it explicitly also supports an app broker.
    if (!str(f,"ticket").empty()) {
      auto v=ticket_; for (auto& [k,value]:v.object) if (k=="ticket") value=parse(json::quote(str(f,"ticket"))); ticket_=std::move(v);
    } else if (loop_.now()-ticketAt_>180000) return ticket(true);
    connect(room_); return;
  }
  if (kind=="search-error") { V a=f; a.object.emplace_back("error",parse(json::quote(str(f,"message")))); return fail(words(a)); }
  if (kind=="msg") { if (str(f,"from")==peer_) if (const auto* d=f.get("d")) peer(*d); return; }
  if (f.get("players")) { if (kind=="welcome") me_=str(f,"me"); players(f); }
}
void Match::players(const V& f) {
  if (phase_!="room" || me_.empty()) return;
  std::string peerId; const auto* ps=f.get("players");
  if (ps) for (const auto& p:ps->array) { auto id=str(p,"id"); if (!id.empty() && id!=me_ && peerId.empty()) peerId=id; }
  if (peerId==peer_) return;
  // A new opponent gets a new session: never reuse the secret agreed with the last one.
  peer_=peerId; wipe(secret_); ready_=false;
  if (peer_.empty()) { if (!room_.empty()) failMatch("Your opponent left."); return; }
  if (room_.empty()) { const auto host=str(f,"host"); player_=(host.empty()?me_<peer_:host==me_)?0:1; }
  openLink();
  if (player_==1) peerSend("want");
  else {
    if (secret_.empty()) { auto s=platform_.random(10); if (s.size()!=10) { wipe(s); peerSend("failed"); return failMatch("The match couldn't start.",true); } secret_=matchHex(s); wipe(s); }
    sendCode();
  }
}
void Match::peer(const V& m) {
  const auto k=str(m,"k"); const auto* field=m.get("v"); const std::string empty;
  const auto& v=field && field->type==V::Type::String?field->string:empty;
  if (k=="link") { if (v=="yes" || v=="no") peerLink_=v; return start(); }
  if (player_==0) {
    if (k=="want" && !secret_.empty()) sendCode();
    else if (k=="got" && !secret_.empty()) { ready_=true; start(); }
  } else if (k=="code" && phase_=="room") {
    // A join code from any copy; a 64-digit hex secret from copies of the first match API.
    auto raw=unhex(v);
    if (raw.size()!=32) { wipe(raw); raw=matchCodeSecret(v); }
    if (raw.size()!=32 && raw.size()!=10) { wipe(raw); return; }
    auto code=matchHex(raw); wipe(raw);
    // A duplicate must never replace a live match's secret.
    if (!secret_.empty() && secret_!=code) { wipe(code); return; }
    wipe(secret_); secret_=code; wipe(code); peerSend("got"); ready_=true; start();
  } else if (k=="failed" && phase_=="room") failMatch("Your opponent's copy couldn't start the match.");
}
void Match::sendCode() {
  auto raw=unhex(secret_); auto code=raw.size()==10?matchJoinCode(raw):secret_; wipe(raw);
  peerSend("code",code); wipe(code);
}
void Match::openLink() {
  closeLink(); myLink_.clear(); peerLink_.clear(); linkAt_=loop_.now();
  if (!links_) return settle(false);
  { std::lock_guard lock(snapshot_); if (!given_.expired()) return; }
  opening_=true;
  const auto run=linkRun_;
  ask("directAttach","{}",[this,run](const V& a){
    if (run!=linkRun_) return;
    opening_=false;
    const auto* r=a.get("result");
    if (a.flag("ok")!=true || !r) return settle(false);
    const auto handles=dump(*r);
    if (!channel_ || handles!=channelHandles_) { channel_=channelOpen_(*r); channelHandles_=handles; }
    if (!channel_) return settle(false);
    opening_=true;
    ask("directOpen",Object().num("conn",conn_).str("peer",peer_).text(),[this,run](const V& a){
      const auto* result=a.get("result");
      if (run!=linkRun_) {
        if (a.flag("ok")==true && result) ask("directClose",Object().num("link",result->integer("link",1,65535).value_or(0)).text());
        return;
      }
      opening_=false; const auto* r=result;
      if (a.flag("ok")!=true || !r) return settle(false);
      const auto id=r->integer("link",1,65535).value_or(0);
      if (!id) return settle(false);
      auto link=std::make_shared<Link>(); link->id=uint16_t(id); link->channel=channel_; link->self=link;
      std::lock_guard lock(snapshot_); current_=std::move(link);
    });
  });
}
void Match::settle(bool up) { myLink_=up?"yes":"no"; peerSend("link",myLink_); start(); }
void Match::start() {
  if (phase_!="room" || !ready_ || myLink_.empty() || peerLink_.empty() || askingSeat_) return;
  if (!current_ || myLink_!="yes" || peerLink_!="yes") return failMatch("YouGame couldn't connect you to your opponent. Please try again.",myLink_=="no");
  auto bytes=ticketBytes();
  wipe(sessionSeed_); wipe(identity_); wipe(secret_);
  before_.clear(); // receipts already waiting don't prove this match started
  if (!config_.dataDir.empty()) for (auto& f:platform_.listFiles(utf8(utf8Path(config_.dataDir)/"Receipts"),".receipt")) before_.insert(std::move(f));
  // Publish phase, ticket and link handoff together: the frame thread can call link immediately.
  std::lock_guard lock(snapshot_);
  phase_="matched"; status_=Object().str("phase","matched").str("text","Match ready.").text(); text_="Match ready."; ++shown_;
  wipe(output_); output_=bytes; wipe(bytes); handed_=false; failed_=false; taken_=false;
}
// The only serializer of a driver's launch variables. No transport addresses with a YouGame link.
std::string Match::ticketBytes() const {
  std::string out;
  out.reserve(1700+secret_.size()+identity_.size()+voucher_.size()+active_.fingerprint.size()+playerName_.size()+room_.size()+friendRoom_.size()+str(ticket_,"queue").size());
  const auto put=[&](const char* k,const std::string& v){ auto s=clean(v); out+=k; out+='='; out+=s; out+='\n'; wipe(s); };
  put("OMC_SECRET",secret_); put("OMC_MACHINE",std::to_string(player_));
  // Site-supplied fields are capped so a ticket always fits a version-2 event (8 KB).
  put("OMC_TICKET_ID",capped(room_.empty()?friendRoom_:room_,256));
  put("OMC_MODE",capped(str(ticket_,"queue").empty()?mode_:str(ticket_,"queue"),256));
  put("OMC_SEATS",std::to_string(active_.seats));
  if (unhex(active_.fingerprint).size()==32) put("OMC_FINGERPRINT",lower(active_.fingerprint)); // the same case as OMC_EQUIV's tags
  // Only when the site signed a group for these two builds: a go frame's, else the ticket result's.
  // A queue frame's say is final (none = same build); the ticket result's group is only for a room
  // no frame named (a friend's room), where the site knew both players when it issued the ticket.
  if (unhex(active_.fingerprint).size()==32)
    if (const auto eq=framed_?equiv_:equivTags(ticket_.get("equiv"),lower(active_.fingerprint)); !eq.empty()) put("OMC_EQUIV",eq);
  // libomc 73e16d0+: an OMC_ line it can't keep refuses the whole ticket, so send only what's valid.
  if (identity_.size()==272) {
    put("OMC_IDENTITY",identity_);
    // The site's voucher for seat 0 (up to 1024 bytes); the driver reads it only beside an identity.
    if (!voucher_.empty() && voucher_.size()<=2048 && !unhex(voucher_).empty()) put("OMC_VOUCHER",voucher_);
  }
  put("OMC_PLAYER_NAME",playerName_.empty()?"Player":capped(playerName_,256));
  return out;
}
void Match::closeConn(int64_t& c) { const auto id=std::exchange(c,0); if (id) ask("netClose",Object().num("conn",id).num("code",1000).str("reason","left").text()); }
void Match::closeHeld() { proposal_.clear(); closeConn(held_); }
void Match::closeLink() {
  ++linkRun_; opening_=false;
  std::shared_ptr<Link> old;
  { std::lock_guard lock(snapshot_); old=std::move(current_); }
  if (old) ask("directClose",Object().num("link",old->id).text());
}
void Match::endRoom() {
  if (conn_) send(conn_,phase_=="queue"?"{\"t\":\"cancel\"}":"{\"t\":\"leave\"}");
  closeLink(); closeConn(conn_); room_.clear(); friendRoom_.clear(); equiv_.clear(); framed_=false; me_.clear(); peer_.clear();
  wipe(secret_); wipe(sessionSeed_); wipe(identity_); myLink_.clear(); peerLink_.clear(); player_=-1; ready_=false; droppedAt_=0;
  resetSnapshot();
}
void Match::cancel() {
  // Invalidate callbacks first, including a late netOpen/directOpen (line closes their resources).
  ++generation_;
  endRoom(); closeHeld(); finding_=signing_=requeue_=askingSeat_=false;
  receiptSeen_=false; voucher_.clear(); ticket_=V{}; request_.clear();
  show("idle","");
}
void Match::over() {
  // libomc has no session-connected callback in this table. A receipt proves this was a match;
  // a driver releasing its link without one may have failed before its first checkpoint.
  if (phase_=="matched" && !receiptSeen_ && held_ && proposal(proposal_) && loop_.now()-goAt_<90000)
    send(held_,Object().str("type","didnt-start").str("proposal",proposal_).text());
  cancel();
}
void Match::fail(const std::string& text) { cancel(); show("idle",text,text); }
void Match::searchAgain() { show("queue","Couldn't reach the other player. Searching again..."); ticket(); }
void Match::failMatch(const std::string& message,bool ours) {
  if (room_.empty()) return fail(message);
  const bool tell=ours && held_ && proposal(proposal_) && loop_.now()-goAt_<90000;
  if (tell) send(held_,Object().str("type","didnt-start").str("proposal",proposal_).text());
  endRoom(); ++generation_;
  show("queue",message+" Searching again...");
  if (tell) { requeue_=true; requeueAt_=loop_.now(); }
  else { closeHeld(); searchAgain(); }
}
void Match::rejoin() {
  if (!droppedAt_) droppedAt_=loop_.now();
  if (loop_.now()-droppedAt_>=20000) return cancel();
  rejoinAt_=loop_.now()+1500;
}
void Match::disconnected() { broker_=links_=false; channel_.reset(); if (phase_!="idle") fail("YouGame closed."); }
// A driver that writes its receipts to files (libomc's driver without host.receipt) needs no game
// code: upload each one while no match is starting, and delete it once YouGame has it.
void Match::sweepReceipts(bool ending) {
  if (config_.dataDir.empty() || !broker_) return; // first sweep as soon as YouGame answers
  sweepAt_=loop_.now();
  for (const auto& path:platform_.listFiles(utf8(utf8Path(config_.dataDir)/"Receipts"),".receipt")) {
    if (sending_.count(path) || refused_[path]>=3) continue;
    auto bytes=platform_.readFile(path,32768);
    if (bytes.empty()) continue;
    if (ending && !before_.count(path)) { receiptSeen_=true; closeHeld(); } // this match left a receipt: it started
    sending_.insert(path);
    ask("matchReceipt",Object().str("receipt",matchHex(bytes)).text(),[this,path](const V& a){
      sending_.erase(path);
      if (a.flag("ok")==true) { platform_.removeFile(path); refused_.erase(path); platform_.log("YouGame: match result uploaded."); }
      else if (str(a,"code")!="noAnswer") { ++refused_[path]; platform_.log("YouGame: signed result upload was not accepted."); }
    });
    pending_[next_].always=true; // its answer still deletes the file after the match ends
  }
}
void Match::receipt(const std::string& bytes) {
  if (bytes.empty() || bytes.size()>32768) return;
  receiptSeen_=true; closeHeld();
  ask("matchReceipt",Object().str("receipt",matchHex(bytes)).text(),[this](const V& a){
    platform_.log(a.flag("ok")==true?"YouGame: match result uploaded.":"YouGame: signed result upload was not accepted.");
  });
}
bool Match::line(const std::string& line) {
  const auto at=line.find('{'); if (at==std::string::npos) return false;
  const auto v=parse(line.substr(at));
  if (auto id=v.integer("re",0x100000000LL,9007199254740991LL)) {
    const auto it=pending_.find(*id); if (it==pending_.end()) return true;
    auto p=std::move(it->second); pending_.erase(it);
    if (v.flag("ok")==true) if (const auto* r=v.get("result")) {
      if (p.type=="netOpen") connections_.insert(r->integer("conn",1,9007199254740991LL).value_or(0));
      if (p.type=="directOpen") linkIds_.insert(r->integer("link",1,65535).value_or(0));
    }
    if (p.generation!=generation_ && !p.always) {
      if (v.flag("ok")==true) if (const auto* r=v.get("result")) {
        if (p.type=="netOpen") { auto c=r->integer("conn",1,9007199254740991LL).value_or(0); closeConn(c); }
        if (p.type=="directOpen") ask("directClose",Object().num("link",r->integer("link",1,65535).value_or(0)).text());
      }
      return true;
    }
    if (p.done) p.done(v);
    return true;
  }
  const auto* push=v.get("push"); if (!push) return false;
  const auto type=str(*push,"type");
  if (type=="join" && !str(*push,"room").empty()) {
    find("room",Object().str("room",str(*push,"room")).text()); return false;
  }
  if (type=="signedIn" && signing_) { signing_=false; show("queue",searchText_); hello(); ticket(); }
  if ((type=="signInFailed" || type=="signInExpired") && signing_) fail("Couldn't sign in. Try again.");
  if (type=="netEnd") { disconnected(); return false; }
  if (type=="direct") {
    const auto id=push->integer("link",1,65535).value_or(0);
    if (current_ && current_->id==id) {
      if (str(*push,"event")=="close") {
        if (phase_=="room") failMatch("The match's link closed.",true);
        else if (phase_=="matched" && !receiptSeen_ && held_ && proposal(proposal_) && loop_.now()-goAt_<90000) {
          send(held_,Object().str("type","didnt-start").str("proposal",proposal_).text());
          proposal_.clear();
        }
      }
      return true;
    }
    return linkIds_.count(id)!=0;
  }
  if (type!="net") return false;
  const auto c=push->integer("conn",1,9007199254740991LL).value_or(0);
  if (!c || (c!=conn_ && c!=held_)) return connections_.count(c)!=0;
  const auto event=str(*push,"event");
  if (event=="message") frame(parse(str(*push,"data")),c==held_);
  else if (event=="open" && c==conn_) { pingAt_=loop_.now(); droppedAt_=0; }
  else if (event=="error" && c==conn_) connError_=str(*push,"message");
  else if (event=="close") {
    if (c==held_) { held_=0; proposal_.clear(); if (std::exchange(requeue_,false)) searchAgain(); }
    else {
      conn_=0;
      if (phase_=="matched" && current_) rejoin();
      else if (phase_=="queue" && push->integer("code",0,65535)==1006 && loop_.now()-ticketAt_>10000) searchAgain();
      else if (phase_=="room") failMatch(connError_.empty()?"The match's room closed.":connError_,true);
      else fail(connError_.empty()?"Couldn't reach YouGame. Check your connection.":connError_);
    }
  }
  return true;
}
void Match::tick() {
  const auto now=loop_.now();
  std::vector<int64_t> expired;
  for (const auto& [id,p]:pending_) if (p.until<=now) expired.push_back(id);
  for (auto id:expired) line("yg "+Object().num("re",id).flag("ok",false).str("code","noAnswer").str("error","YouGame didn't answer. Try again.").text());
  if (finding_ && now-helloAt_>=5000) {
    if (helloTries_<6) hello(); else fail("Online play through YouGame isn't available for this copy right now.");
  }
  if (conn_ && now-pingAt_>=(phase_=="queue"?15000:5000)) { pingAt_=now; send(conn_,Object().str("t","ping").num("at",phase_=="queue"?now-ticketAt_:0).text()); }
  if (held_ && now-heldPingAt_>=15000) { heldPingAt_=now; send(held_,Object().str("t","ping").num("at",now-goAt_).text()); }
  if (held_ && now-goAt_>100000) closeHeld();
  if (requeue_ && now-requeueAt_>=5000) { requeue_=false; closeHeld(); searchAgain(); }
  if (phase_=="room" && !peer_.empty()) {
    if (myLink_.empty()) {
      const auto s=current_? current_->channel->state(current_->id):MatchChannel::Connecting;
      if (s!=MatchChannel::Connecting || now-linkAt_>22000) settle(s==MatchChannel::Up);
      else if (!current_ && !opening_) {
        bool released; { std::lock_guard lock(snapshot_); released=given_.expired(); }
        if (released) { const auto since=linkAt_; openLink(); linkAt_=since; }
      }
    } else if (peerLink_.empty() && ready_ && now-linkAt_>27000) { peerLink_="no"; start(); }
  }
  if (phase_=="room" && !ready_ && !room_.empty() && now-roomAt_>60000) failMatch("Your opponent didn't arrive. Try again.",true);
  if (phase_=="matched" && current_ && current_->finished) {
    bool taken; { std::lock_guard lock(snapshot_); taken=taken_; }
    // A driver's done() after the game took the ticket is the end of the match.
    if (taken) { sweepReceipts(true); return over(); }
    closeLink();
  }
  if (phase_!="room" && phase_!="matched" && now-sweepAt_>=(phase_=="idle"?5000:30000)) sweepReceipts(false);
  if (phase_=="matched" && droppedAt_ && now-droppedAt_>=20000) cancel();
  if (phase_=="matched" && !conn_ && rejoinAt_ && now>=rejoinAt_) { rejoinAt_=0; if (now-droppedAt_>=20000) cancel(); else ticket(true); }
}
int Match::take(void* out,size_t cap) {
  std::lock_guard lock(snapshot_);
  if (failed_) return -1;
  if (output_.empty() || !handed_) return 0; // link must reach the driver before it can consume a ticket
  if (!out || cap<output_.size()) {
    status_=Object().str("phase",phase_).str("text","Match ready.").str("error","The match ticket buffer is too small; use a larger buffer.").text();
    return -2; // keep it for a larger buffer
  }
  const auto n=output_.size(); std::memcpy(out,output_.data(),n); wipe(output_); taken_=true; status_=Object().str("phase",phase_).str("text","Match ready.").text(); return int(n);
}
int Match::status(char* out,size_t cap) const {
  std::lock_guard lock(snapshot_);
  if (!out || cap<=status_.size()) return -int(status_.size()+1);
  std::memcpy(out,status_.c_str(),status_.size()+1); return int(status_.size());
}
int Match::link(void* out) {
  std::lock_guard lock(snapshot_);
  if (!out || !current_ || handed_ || phase_!="matched") return 0;
  const auto calls=current_->give(); std::memcpy(out,&calls,sizeof calls); handed_=true; given_=current_; return 1;
}
int Match::next(std::string& phase,std::string& text,void* link,std::string& ticket,size_t max) {
  wipe(ticket); // the caller's previous ticket
  std::lock_guard lock(snapshot_);
  phase=phase_; text=text_;
  const bool changed=shown_!=seen_; seen_=shown_;
  if (failed_) return changed?3:0;
  if (link && current_ && !handed_ && phase_=="matched" && output_.size()>max) {
    wipe(output_); failed_=true; text_="The match ticket is too large for this game."; ++shown_; // never a silent hang
    status_=Object().str("phase",phase_).str("text",text_).str("error",text_).text();
    phase=phase_; text=text_; seen_=shown_; return 3;
  }
  if (link && current_ && !handed_ && phase_=="matched" && !output_.empty()) {
    const auto calls=current_->give(); std::memcpy(link,&calls,sizeof calls);
    handed_=true; given_=current_; ticket=output_; wipe(output_); taken_=true;
    return 2;
  }
  return changed?1:0;
}
} // namespace ygonline
