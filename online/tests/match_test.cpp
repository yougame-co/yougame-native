// Offline match flow through the real Host/Rooms, plus a fake app and datagram ring.
#include "match.hpp"
#include "host.hpp"
#include "monocypher-ed25519.h"
#include "ring.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <cassert>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
using namespace ygonline;
namespace ygonline {
struct MatchTest {
  static void ready(Match& m) { m.output_=std::string(96,'x'); m.handed_=true; m.failed_=false; m.phase_="matched"; }
  static void wipes(Match& m,bool cancel) {
    m.sessionSeed_=std::string(32,'s'); m.identity_=std::string(272,'i'); m.secret_=std::string(64,'k'); ready(m);
    const std::vector<std::pair<const std::string*,size_t>> keys={{&m.sessionSeed_,32},{&m.identity_,272},{&m.secret_,64},{&m.output_,96}};
    if (cancel) m.cancel(); else m.endRoom();
    for (const auto& [s,n]:keys) { assert(s->empty()); for(size_t i=0;i<n;++i) assert(s->data()[i]==0); }
  }
  static void dataDir(Match& m,const std::string& dir) { m.config_.dataDir=dir; }
  static void consumed(const Match& m) {
    for (const auto& [s,n]:std::vector<std::pair<const std::string*,size_t>>{{&m.sessionSeed_,32},{&m.identity_,272},{&m.secret_,64}}) {
      assert(s->empty()); if(s->capacity()>=n)for(size_t i=0;i<n;++i)assert(s->data()[i]==0);
    }
    assert(m.output_.empty()); for(size_t i=0;i<96;++i) assert(m.output_.data()[i]==0);
  }
};
}
namespace {
using V=json::Value;
V value(const std::string& s) { auto v=json::parseLoose(s); assert(v); return *v; }
std::string str(const V& v,const char* k) {return v.str(k).value_or("");}
int64_t num(const V& v,const char* k) {return v.integer(k,0,9007199254740991LL).value_or(0);}
std::string b64(const std::string& bytes) {
  const char* alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  uint32_t bits=0; int count=0; std::string out;
  for (unsigned char c:bytes) { bits=bits<<8|c; count+=8; while (count>=6) {count-=6;out+=alphabet[(bits>>count)&63];} }
  if (count) out+=alphabet[(bits<<(6-count))&63]; return out;
}
struct Clock:Loop {
  int64_t at=1000000;
  int64_t now() const override {return at;}
  void pump() {for (int i=0;i<80;++i) turn();}
};
struct Wire {
  WsHandlers on; std::string url; std::vector<std::string> sent; bool open=true;
  std::function<void(const std::string&)> forward;
  void message(const std::string& s) {on.message(s);}
  void drop() {open=false;on.close(1006,"lost",true);}
};
struct Socket:Ws {
  std::shared_ptr<Wire> w;
  explicit Socket(std::shared_ptr<Wire> wire):w(std::move(wire)){}
  bool send(const std::string& text) override {if (!w->open) return false; w->sent.push_back(text);if(w->forward)w->forward(text);return true;}
  void close(int code,const std::string& reason) override {w->open=false;w->on.close(code,reason,false);}
};
struct Site:Platform {
  std::string player; int randomCount=0, tickets=0, uploads=0; bool signedIn=false, pendingSignIn=false, failUploads=false;
  std::vector<HttpRequest> requests;
  std::vector<std::shared_ptr<Wire>> wires;
  std::map<std::string,std::string> secrets;
  explicit Site(std::string p):player(std::move(p)){}
  void http(HttpRequest r,std::function<void(HttpReply)> done) override {
    requests.push_back(r); HttpReply a; a.status=200;
    if (r.url.find("/oauth/game-client")!=std::string::npos) a.body=R"({"client_id":"fixture"})";
    else if (r.url.find("/oauth/device_authorization")!=std::string::npos) a.body=R"({"device_code":"fixture","user_code":"fixture","verification_uri":"https://staging.yougame.co/link","verification_uri_complete":"https://staging.yougame.co/link?code=fixture","expires_in":600,"interval":5})";
    else if (r.url.find("/oauth/token")!=std::string::npos && pendingSignIn && r.body.find("refresh_token")==std::string::npos) {a.status=400;a.body=R"({"error":"authorization_pending"})";}
    else if (r.url.find("/oauth/token")!=std::string::npos) {signedIn=true;a.body=R"({"access_token":"fixture","refresh_token":"fixture","expires_in":3600})";}
    else if (r.url.find("/api/multiplayer/code")!=std::string::npos) a.body=Object().str("account",player).str("name",player).text();
    else if (r.url.find("/api/native/builds/by-file")!=std::string::npos) a.body=R"({"build_id":"fixture","test_build":true})";
    else if (r.url.find("/api/multiplayer/ticket")!=std::string::npos) {
      ++tickets;const auto req=value(r.body); const bool room=!str(req,"direct").empty() || !str(req,"room").empty();
      auto claims=Object().str("p",player).str("g","game").str("m","unranked").str("q","casual").num("k",2).num("exp",100000);
      if (room) claims.str("c","abcdef");
      a.body=Object().str("url","wss://rooms-staging.yougame.co/branch").str("ticket",b64(claims.text())+".fixture").str("queue","casual").raw("player",Object().str("id",player).text()).raw("room",room?"\"abcdef\"":"null").text();
    } else if (r.url.find("/api/results/receipts")!=std::string::npos) { if(failUploads){a.status=503;a.body="{}";} else {++uploads; a.status=201;a.body="{}";} }
    else { a.status=404;a.body="{}"; }
    done(a);
  }
  std::unique_ptr<Ws> connect(const std::string& url,size_t,WsHandlers h) override {
    auto w=std::make_shared<Wire>();w->url=url;w->on=std::move(h);wires.push_back(w);w->on.open();return std::make_unique<Socket>(w);
  }
  bool openBrowser(const std::string&) override {return true;}
  std::string random(size_t n) override {return std::string(n,char(1+(++randomCount)%200));}
  std::string loadSecret(const std::string& name) override {return secrets[name];}
  void saveSecret(const std::string& name,const std::string& v) override {secrets[name]=v;}
  std::shared_ptr<void> lock(const std::string&) override {return std::make_shared<int>(0);}
  std::string programSha256() override {return std::string(64,'a');}
  bool startLinks(Handles*,Handles*,std::function<void(std::string)>) override {return false;}
  void links(const std::string&) override {}
  std::vector<std::string> logs;
  void log(const std::string& text) override {logs.push_back(text);}
};
struct Channel:MatchChannel {
  State up=Up; std::deque<std::string> packets; int sent=0;
  State state(uint16_t) const override {return up;}
  void send(uint16_t,const void*,size_t n) override {if(n)++sent;}
  size_t read(uint16_t,uint8_t* p,uint32_t) override {if(packets.empty())return 0;auto s=packets.front();packets.pop_front();std::memcpy(p,s.data(),s.size());return s.size();}
};
struct Copy {
  Clock& loop; Site site; std::shared_ptr<Channel> channel=std::make_shared<Channel>();
  std::unique_ptr<Host> host; std::unique_ptr<Match> match;
  MatchLinkCalls calls{};
  bool app, direct=true, delaySeat=false, fakeSeat=false; int noBroker=0; std::string lateSeat;
  std::vector<V> asked; std::vector<std::string> game;
  Copy(Clock& l,std::string name,bool application=false):loop(l),site(std::move(name)),app(application) {
    site.secrets["https://staging.yougame.co/game"]=Object().str("refresh","fixture").str("client","fixture").str("id","u-"+site.player).str("name",site.player).text();
    MatchConfig cfg;cfg.slug="game";cfg.version="v1";cfg.pool="test";cfg.staging=true;cfg.profile="toy@0";cfg.fingerprint=std::string(64,'F'); // upper case in the config; the ticket sends lower
    host=std::make_unique<Host>(loop,site,true,[this](const std::string& text){
      auto v=value(text.substr(text.find('{')));
      // Fake app uses its own request connection and marks hello as app-owned.
      if (auto* r=const_cast<V*>(v.get("result"))) if(r->get("netBroker")) {
        for(auto& [k,item]:r->object) if(k=="app")item.boolean=app;
        if(noBroker>0) {--noBroker;for(auto& [k,item]:r->object)if(k=="netBroker")item=V{};}
      }
      const auto line="yg "+dump(v)+"\n";
      if (!match || !match->line(line)) game.push_back(line);
    });
    match=std::make_unique<Match>(loop,site,cfg,[this](const std::string& text){
      const auto v=value(text.substr(text.find('{')));asked.push_back(v);
      loop.post([this,text,v]{
        const auto t=str(v,"type");
        if(t=="mpFriend" && app) return answer(v,Answer::good("{\"code\":\"abcdef\"}"));
        if(t=="mpFriendRoom" && app) {
          auto ticket=v;for(auto& [k,item]:ticket.object)if(k=="type")item=value("\"mpTicket\"");
          host->line("yg "+dump(ticket));return;
        }
        if(t=="directAttach") return answer(v,direct?Answer::good("{\"section\":1,\"toApp\":2,\"toGame\":3}"):Answer::bad("offline","No link."));
        if(t=="directOpen") return answer(v,Answer::good("{\"link\":1}"));
        if(t=="directClose") return answer(v,Answer::good("{}"));
        if(t=="playerSeat" && delaySeat) {lateSeat=text;return;}
        if(t=="playerSeat" && fakeSeat) return answer(v,Answer::good("{\"player\":\""+std::string(64,'b')+"\",\"notAfter\":4102444800,\"delegation\":\""+std::string(128,'c')+"\",\"voucher\":\"ABCDEF01\"}"));
        host->line(text);
      });return true;
    },[this](const V&){return channel;});
  }
  ~Copy() {if(calls.ctx)calls.done(calls.ctx);match->cancel();loop.pump();host->end();loop.pump();host.reset();}
  void answer(const V& v,Answer a) {Object out;out.num("re",num(v,"id")).flag("ok",a.ok);if(a.ok)out.raw("result",a.result);else out.str("code",a.code).str("error",a.error);match->line("yg "+out.text());}
  void find(const char* mode="queue",const char* target="{}") {match->find(mode,target);loop.pump();match->tick();loop.pump();}
  void pass(int64_t ms) {loop.at+=ms;loop.pump();match->tick();loop.pump();}
  bool askedType(const std::string& t) const {for(const auto& a:asked)if(str(a,"type")==t)return true;return false;}
  std::string phase() const {char out[2048];assert(match->status(out,sizeof out)>0);return str(value(out),"phase");}
  std::string take() {if(!calls.ctx)assert(match->link(&calls)==1);char bytes[4096];const int n=match->take(bytes,sizeof bytes);assert(n>0);return std::string(bytes,size_t(n));}
};
const std::string proposal(32,'a');
void go(Copy& c,int slot,const std::string& equiv="") {
  assert(c.site.wires.size()==1);auto q=c.site.wires[0];assert(q->url.find("accept=1")!=std::string::npos);
  q->message(Object().str("type","proposal").str("id",proposal).text());c.loop.pump();
  assert(!q->sent.empty() && str(value(q->sent.back()),"type")=="accept");
  auto frame=Object().str("type","go").str("proposal",proposal).str("room","abcdef").num("slot",slot);
  if (!equiv.empty()) frame.raw("equiv",equiv);
  q->message(frame.text());c.loop.pump();
  assert(c.site.wires.size()==2 && q->open);
}
void welcome(Copy& c,const std::string& me,const std::string& host="alice") {
  c.site.wires.back()->message(Object().str("t","welcome").str("me",me).str("host",host).raw("players","[{\"id\":\"alice\"},{\"id\":\"bob\"}]").text());c.loop.pump();
}
void pair(Copy& a,Copy& b) {
  auto aw=a.site.wires.back(),bw=b.site.wires.back();
  aw->forward=[weak=std::weak_ptr<Wire>(bw)](const std::string& s){const auto v=value(s);if(auto bw=weak.lock())if(str(v,"t")=="msg")bw->message(Object().str("t","msg").str("from","alice").raw("d",dump(*v.get("d"))).text());};
  bw->forward=[weak=std::weak_ptr<Wire>(aw)](const std::string& s){const auto v=value(s);if(auto aw=weak.lock())if(str(v,"t")=="msg")aw->message(Object().str("t","msg").str("from","bob").raw("d",dump(*v.get("d"))).text());};
  welcome(b,"bob");welcome(a,"alice");a.match->tick();b.match->tick();a.loop.pump();a.match->tick();b.match->tick();a.loop.pump();
}
std::string field(const std::string& bytes,const std::string& key) {const auto at=bytes.find(key+"=");assert(at!=std::string::npos);const auto start=at+key.size()+1;return bytes.substr(start,bytes.find('\n',start)-start);}
// The site's signed equivalence group rides the ticket as OMC_EQUIV, only when it is exactly valid.
void equivalence() {
  const std::string lo(64,'1'),mine(64,'f'),other(64,'e'); // each copy's own fingerprint is 64 'f'
  const auto run=[&](const std::string& equiv){
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find();b.find();go(a,0,equiv);go(b,1,equiv);pair(a,b);
    assert(a.phase()=="matched");return a.take();
  };
  const auto q=[](const std::string& t){return "\""+t+"\"";};
  const auto make=[&](const std::string& group,const std::vector<std::string>& tags,bool withGroup=true){
    std::string out="{";if(withGroup)out+="\"group\":"+q(group)+",";out+="\"tags\":[";
    for(size_t i=0;i<tags.size();++i)out+=(i?",":"")+q(tags[i]);return out+"]}";
  };
  assert(field(run(make(lo,{lo,mine})),"OMC_EQUIV")==lo+","+mine);
  std::vector<std::string> many;for(int i=0;i<23;++i){char h[3];std::snprintf(h,sizeof h,"%02x",i);many.push_back(std::string(h)+std::string(62,'0'));}
  many.push_back(mine);assert(field(run(make(many[0],many)),"OMC_EQUIV").size()==24*65-1);   // 24 tags: the most
  auto tooMany=many;tooMany.insert(tooMany.begin()+23,std::string(64,'d'));                    // 25 tags
  for (const auto& bad:{make(mine,{mine,lo}),        // not ascending
                        make(lo,{lo}),               // one build is no group
                        make(mine,{lo,mine}),        // group isn't the smallest
                        make(lo,{lo,mine},false),    // no group
                        make(lo,{lo,other}),         // our own build isn't in it
                        make(lo,{lo,std::string(64,'F')}), // upper case
                        make(tooMany[0],tooMany),
                        "{\"group\":"+q(lo)+",\"tags\":["+q(lo)+",7]}",
                        std::string("[]"),std::string()})
    assert(run(bad).find("OMC_EQUIV=")==std::string::npos);
}
void tickets(bool app) {
  Clock clock;Copy a(clock,"alice",app),b(clock,"bob",app);a.find();b.find();go(a,0);go(b,1);pair(a,b);
  assert(a.phase()=="matched" && b.phase()=="matched");
  char pending[4096];assert(a.match->take(pending,sizeof pending)==0); // ticket retained until link
  assert(a.match->link(&a.calls)==1 && a.match->link(&a.calls)==0);
  char small[2];assert(a.match->take(small,sizeof small)==-2);
  const auto at=a.take(),bt=b.take();assert(field(at,"OMC_SECRET")==field(bt,"OMC_SECRET") && field(at,"OMC_SECRET").size()==20); // omc join-code secret[10]
  assert(field(at,"OMC_MACHINE")=="0" && field(bt,"OMC_MACHINE")=="1");
  assert(field(at,"OMC_TICKET_ID")=="abcdef" && field(at,"OMC_MODE")=="casual" && field(at,"OMC_SEATS")=="1");
  assert(field(at,"OMC_PLAYER_NAME")=="alice" && field(at,"OMC_FINGERPRINT")==std::string(64,'f'));
  const auto identity=field(at,"OMC_IDENTITY");assert(identity.size()==272);
  assert(at.find("OMC_VOUCHER=")==std::string::npos);
  std::string raw;
  for(size_t i=0;i<identity.size();i+=2) raw+=char(std::stoul(identity.substr(i,2),nullptr,16));
  uint8_t seed[32],pub[32],session[64];std::memcpy(seed,raw.data(),32);crypto_ed25519_key_pair(session,pub,seed);
  const auto delegated=std::string("omc deleg1toy@0")+std::string(reinterpret_cast<char*>(pub),32)+std::string(1,'\0')+raw.substr(64,8);
  assert(crypto_ed25519_check(reinterpret_cast<const uint8_t*>(raw.data()+72),reinterpret_cast<const uint8_t*>(raw.data()+32),reinterpret_cast<const uint8_t*>(delegated.data()),delegated.size())==0);
  crypto_wipe(session,sizeof session);
  assert(at.find("OMC_PEERS")==std::string::npos && at.find("OMC_RELAY")==std::string::npos && at.find("OMC_UDP_PORT")==std::string::npos);
  assert(a.match->take(small,sizeof small)==0 && a.game.empty() && b.game.empty());
  MatchTest::consumed(*a.match);
  auto& calls=a.calls;assert(calls.ctx && calls.send && calls.read && calls.done);
  a.channel->packets.push_back("packet");uint8_t packet[1200];assert(calls.read(calls.ctx,packet,0)==6);calls.send(calls.ctx,packet,6);assert(a.channel->sent==1);
  a.match->receipt(std::string("\0\xff\x41",3));clock.pump();assert(a.site.uploads==1);
  assert(a.site.requests.back().body==std::string("\0\xff\x41",3));
  a.match->cancel();clock.pump(); // Driver's ctx remains valid after the room/match lets go.
  calls.send(calls.ctx,packet,6);assert(a.channel->sent==2);calls.done(calls.ctx);calls.ctx=nullptr;
  assert(a.phase()=="idle");
}
// A status repeated with nothing changed is not a new event (the game polls next() every frame), and a
// seat the app never answers is logged, not dropped silently.
void quiet() {
  std::string ph,tx,tk;
  {
    Clock clock;Copy a(clock,"alice");
    a.match->find("queue","{}");
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==1 && ph=="queue");
    clock.pump();a.match->tick();clock.pump(); // the ticket answer shows the same "Looking..." again
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==0 && ph=="queue");
  }
  {
    Clock clock;Copy a(clock,"alice");a.match->find("1v1","{}");
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==3 && !tx.empty());
    bool named=false;for(const auto& l:a.site.logs)if(l.find("find(\"1v1\") is not a match mode")!=std::string::npos)named=true;
    assert(named);
  }
  {
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.delaySeat=true;a.find();b.find();go(a,0);go(b,1);
    auto seatless=[&]{for(const auto& l:a.site.logs)if(l.find("no player seat")!=std::string::npos)return true;return false;};
    assert(!seatless());a.pass(4100);assert(seatless());
  }
}
// Version 2: next() reports status changes, hands the link and ticket together, a link's done() ends
// the match, and receipt files in <data dir>/Receipts are uploaded and deleted with no game code.
void v2() {
  namespace fs=std::filesystem;
  std::string ph,tx,tk;
  {
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==0 && ph=="idle" && tx.empty());
    a.find();b.find();
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==1 && ph=="queue" && !tx.empty());
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==0 && ph=="queue" && tk.empty());
    go(a,0);go(b,1);pair(a,b);
    assert(a.match->next(ph,tx,nullptr,tk,8192)==1 && ph=="matched" && tx=="Match ready." && tk.empty()); // no link buffer: not handed
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==2 && a.calls.ctx && field(tk,"OMC_MACHINE")=="0" && field(tk,"OMC_IDENTITY").size()==272);
    std::string again;assert(a.match->next(ph,tx,&a.calls,again,8192)==0 && again.empty());
    char bytes[4096];assert(a.match->take(bytes,sizeof bytes)==0 && a.match->link(bytes)==0); // handed once, either way
    MatchTest::consumed(*a.match);
    // The driver wrote its receipt to a file and let go of the link: that is the end of the match.
    const auto dir=fs::temp_directory_path()/("yg-match-v2-"+std::to_string(clock.at)+"-"+std::to_string(reinterpret_cast<uintptr_t>(&a)));
    fs::create_directories(dir/"Receipts");MatchTest::dataDir(*a.match,dir.string());
    const auto file=dir/"Receipts"/"20261207-224500-host.receipt";
    { std::ofstream f(file,std::ios::binary);f<<std::string("\0\xffR1",4); }
    { std::ofstream f(dir/"Receipts"/"notes.txt");f<<"x"; }
    a.calls.done(a.calls.ctx);a.calls.ctx=nullptr;a.pass(10);
    assert(a.phase()=="idle" && a.site.uploads==1 && a.site.requests.back().body==std::string("\0\xffR1",4));
    assert(!fs::exists(file) && fs::exists(dir/"Receipts"/"notes.txt")); // deleted once YouGame had it, even after the match ended
    for(const auto& w:a.site.wires)for(const auto& m:w->sent)assert(str(value(m),"type")!="didnt-start"); // a receipt proves it started
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==1 && ph=="idle" && tk.empty()); // the last ticket is wiped
    // Later receipts are picked up while idle.
    { std::ofstream f(dir/"Receipts"/"20261207-230000-guest.receipt",std::ios::binary);f<<"R2"; }
    a.pass(5001);assert(a.site.uploads==2 && !fs::exists(dir/"Receipts"/"20261207-230000-guest.receipt"));
    a.pass(5001);assert(a.site.uploads==2);
    fs::remove_all(dir);
  }
  {
    // v1 games too: a link done after take_match ends the match (match_over afterwards is harmless).
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find();b.find();go(a,0);go(b,1);pair(a,b);a.take();
    a.calls.done(a.calls.ctx);a.calls.ctx=nullptr;a.pass(10);assert(a.phase()=="idle");
    bool told=false;for(const auto& m:a.site.wires[0]->sent)told|=str(value(m),"type")=="didnt-start";assert(told); // no receipt: it may not have started
    a.match->over();clock.pump();assert(a.phase()=="idle");
  }
  {
    // A ticket too large for the event fails once instead of hanging on "Match ready.".
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find();b.find();go(a,0);go(b,1);pair(a,b);
    assert(a.match->next(ph,tx,&a.calls,tk,16)==3 && !a.calls.ctx && tk.empty() && !tx.empty());
    char bytes[4096];assert(a.match->take(bytes,sizeof bytes)==-1);
  }
  {
    // A receipt left from an earlier match doesn't prove this one started: didnt-start is still sent.
    namespace fs=std::filesystem;
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");
    const auto dir=fs::temp_directory_path()/("yg-match-v2-old-"+std::to_string(reinterpret_cast<uintptr_t>(&a)));
    fs::create_directories(dir/"Receipts");MatchTest::dataDir(*a.match,dir.string());
    { std::ofstream f(dir/"Receipts"/"20261206-100000-host.receipt",std::ios::binary);f<<"OLD"; }
    a.site.failUploads=true;a.find();b.find();go(a,0);go(b,1);pair(a,b);a.site.failUploads=false;
    assert(a.match->next(ph,tx,&a.calls,tk,8192)==2);
    a.calls.done(a.calls.ctx);a.calls.ctx=nullptr;a.pass(10);assert(a.phase()=="idle");
    bool told=false;for(const auto& m:a.site.wires[0]->sent)told|=str(value(m),"type")=="didnt-start";assert(told);
    a.pass(5001);assert(!fs::exists(dir/"Receipts"/"20261206-100000-host.receipt")); // and it still goes up, later
    fs::remove_all(dir);
  }
  {
    // Link done before the ticket was taken: only the link closes; the match is still there.
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find();b.find();go(a,0);go(b,1);pair(a,b);
    assert(a.match->link(&a.calls)==1);a.calls.done(a.calls.ctx);a.calls.ctx=nullptr;a.pass(10);assert(a.phase()=="matched");
  }
  {
    // FAILED once per failure, with the reason as text.
    Clock clock;Copy c(clock,"alice");c.noBroker=99;c.find();
    for(int i=0;i<8;++i)c.pass(5000);
    assert(c.match->next(ph,tx,&c.calls,tk,8192)==3 && ph=="idle" && !tx.empty() && !c.calls.ctx);
    assert(c.match->next(ph,tx,&c.calls,tk,8192)==0 && !tx.empty());
  }
}
#ifndef _WIN32
void ring() {
  namespace S=yglink::section;
  std::string pattern=std::string(std::getenv("TMPDIR"))+"/ring.XXXXXX";
  const int fd=mkstemp(pattern.data());assert(fd>=0);unlink(pattern.c_str());assert(ftruncate(fd,S::SIZE)==0);
  auto* m=static_cast<uint8_t*>(mmap(nullptr,S::SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0));assert(m!=MAP_FAILED);S::init(m);
  int out[2],in[2];assert(pipe(out)==0 && pipe(in)==0);
  for(int f:{out[0],out[1],in[0],in[1]})assert(fcntl(f,F_SETFL,fcntl(f,F_GETFL)|O_NONBLOCK)==0);
  const auto handles=value(Object().raw("posix",Object().num("version",1).num("section",fd).num("wake",out[1]).num("wait",in[0]).num("size",S::SIZE).text()).text());
  auto c=MatchChannel::open(handles);assert(c && c->state(7)==MatchChannel::Connecting);
  S::put16le(m+S::OFF_LINK_ID,7);S::store_byte(m+S::OFF_LINK_STATE,S::UP);
  assert(c->state(7)==MatchChannel::Up);c->send(7,"hello",5);
  S::Reader reader{m+S::OUT_RING,0};uint16_t id=0,n=0;uint8_t bytes[1200];
  assert(reader.pop(&id,bytes,&n)==S::Pop::Ok && id==7 && n==5 && std::memcmp(bytes,"hello",5)==0);
  S::Writer writer{m+S::IN_RING,0};assert(writer.push(7,reinterpret_cast<const uint8_t*>("world"),5)==S::Push::Ok);
  assert(c->read(7,bytes,0)==5 && std::memcmp(bytes,"world",5)==0);
  // Independent Rings never adopt the cached game-side descriptors, even on a rejected open.
  auto second=MatchChannel::open(handles);assert(second && second->state(7)==MatchChannel::Up);
  c.reset();assert(fcntl(fd,F_GETFD)>=0 && fcntl(out[1],F_GETFD)>=0 && fcntl(in[0],F_GETFD)>=0);
  c=MatchChannel::open(handles);assert(c && c->state(7)==MatchChannel::Up);second.reset();
  m[0]='X';assert(!MatchChannel::open(handles));m[0]='Y';
  const auto bad=value(Object().raw("posix",Object().num("version",1).num("section",fd).num("wake",out[1]).num("wait",in[0]).num("size",S::SIZE-1).text()).text());
  assert(!MatchChannel::open(bad));
  assert(ftruncate(fd,1)==0 && !MatchChannel::open(handles));assert(ftruncate(fd,S::SIZE)==0);
  S::init(m);S::put16le(m+S::OFF_LINK_ID,7);S::store_byte(m+S::OFF_LINK_STATE,S::UP);
  const int flags=fcntl(out[1],F_GETFL);assert(fcntl(out[1],F_SETFL,flags & ~O_NONBLOCK)==0);
  assert(!MatchChannel::open(handles));assert(fcntl(out[1],F_SETFL,flags)==0);
  const auto invalid=value(Object().raw("posix",Object().num("version",1).num("section",fd).num("wake",INT32_MAX).num("wait",in[0]).num("size",S::SIZE).text()).text());
  assert(!MatchChannel::open(invalid));
  assert(fcntl(fd,F_GETFD)>=0 && fcntl(out[1],F_GETFD)>=0 && fcntl(in[0],F_GETFD)>=0);
  assert(c->state(7)==MatchChannel::Up);
  close(out[0]);c->send(7,"closed doorbell",15); // no SIGPIPE on the calling game thread
  S::store_release(m+S::OFF_CLOSED,1);assert(c->state(7)==MatchChannel::Closed && c->read(7,bytes,0)==0);
  c.reset();assert(fcntl(fd,F_GETFD)>=0 && fcntl(out[1],F_GETFD)>=0 && fcntl(in[0],F_GETFD)>=0);
  close(fd);close(out[1]);close(in[0]);close(in[1]);munmap(m,S::SIZE);
}
#endif

}
int main() {
#ifndef _WIN32
  ring();
#endif
  tickets(false);tickets(true);quiet();equivalence();v2();
  { // the site's voucher rides beside the identity (libomc 73e16d0+); none without one
    Clock clock;Copy a(clock,"alice",false),b(clock,"bob",false);a.fakeSeat=b.fakeSeat=true;a.find();b.find();go(a,0);go(b,1);pair(a,b);
    const auto at=a.take();assert(field(at,"OMC_IDENTITY").size()==272 && field(at,"OMC_VOUCHER")=="ABCDEF01");
  }
  {
    Clock clock;Copy c(clock,"alice");MatchTest::wipes(*c.match,false);MatchTest::wipes(*c.match,true);
    MatchTest::ready(*c.match);char bytes[4096];assert(c.match->take(bytes,sizeof bytes)==96);MatchTest::consumed(*c.match);
  }
  {
    Clock clock;Copy c(clock,"bob");c.find();go(c,1);welcome(c,"bob");
    const auto code=[&](char hex){c.site.wires.back()->message(Object().str("t","msg").str("from","alice").raw("d",Object().str("k","code").str("v",std::string(64,hex)).text()).text());clock.pump();};
    code('A');code('a');code('B'); // same bytes are accepted; another secret cannot replace them
    c.site.wires.back()->message("{\"t\":\"msg\",\"from\":\"alice\",\"d\":{\"k\":\"link\",\"v\":\"yes\"}}");
    clock.pump();c.match->tick();clock.pump();assert(c.phase()=="matched" && field(c.take(),"OMC_SECRET")==std::string(64,'a'));
    code('B');MatchTest::consumed(*c.match); // late codes cannot repopulate wiped launch keys
  }
  { // omc join codes, as BO omc.29.4 and Orca Live send them (reference values from omc src/udp.c's algorithm)
    std::string s;for(int i=1;i<=10;i++)s+=char(i);
    assert(matchJoinCode(s)=="041061050R3GG28A00000000030G");
    assert(matchCodeSecret("041061050R3GG28A00000000030G")==s);
    assert(matchCodeSecret("041061050r3gg-28a0410610zj2bg")==s); // with an address, lowercase and dashes
    assert(matchCodeSecret("041061050R3GG28A000000000300").empty()); // bad check byte
    assert(matchCodeSecret("041061050R3GG28A").empty() && matchCodeSecret("").empty() && matchCodeSecret("U").empty());
    Clock clock;Copy c(clock,"bob");c.find();go(c,1);welcome(c,"bob");
    c.site.wires.back()->message(Object().str("t","msg").str("from","alice").raw("d",Object().str("k","code").str("v","041061050R3GG28A0410610ZJ2BG").text()).text());clock.pump();
    c.site.wires.back()->message("{\"t\":\"msg\",\"from\":\"alice\",\"d\":{\"k\":\"link\",\"v\":\"yes\"}}");
    clock.pump();c.match->tick();clock.pump();assert(c.phase()=="matched" && field(c.take(),"OMC_SECRET")=="0102030405060708090a");
  }
  {
    Clock clock;Copy c(clock,"alice");c.find();auto q=c.site.wires[0];c.match->cancel();clock.pump();
    assert(c.phase()=="idle" && !q->open);bool cancel=false;for(auto& s:q->sent)cancel|=str(value(s),"t")=="cancel";assert(cancel);
  }
  {
    Clock clock;Copy c(clock,"alice");c.channel->up=MatchChannel::Connecting;c.find();go(c,0);welcome(c,"alice");
    for (const auto& d:{Object().str("k","got").text(),Object().str("k","link").str("v","yes").text()})
      c.site.wires.back()->message(Object().str("t","msg").str("from","bob").raw("d",d).text());
    clock.pump();c.pass(23000);
    bool told=false;for(const auto& s:c.site.wires[0]->sent)told|=str(value(s),"type")=="didnt-start";
    assert(told && c.site.tickets==1);c.pass(5000);assert(c.site.tickets==2 && c.phase()=="queue");
  }
  {
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find("friend","{\"name\":\"bob\"}");b.find("friend","{\"name\":\"alice\"}");
    assert(a.site.wires.size()==1 && a.site.wires[0]->url.find("/room/abcdef")!=std::string::npos && a.site.wires[0]->url.find("accept=1")==std::string::npos);
    pair(a,b);assert(field(a.take(),"OMC_MACHINE")=="0" && field(b.take(),"OMC_MACHINE")=="1");
  }
  {
    // Friend room: the first opponent leaves before the match starts; the next one's code must win.
    Clock clock;Copy b(clock,"bob");b.find("friend","{\"name\":\"alice\"}");auto w=b.site.wires.back();
    const auto say=[&](const char* from,const std::string& d){w->message(Object().str("t","msg").str("from",from).raw("d",d).text());b.loop.pump();};
    const auto code=[](char x){return Object().str("k","code").str("v",matchJoinCode(std::string(10,x))).text();};
    w->message(Object().str("t","welcome").str("me","bob").str("host","carol").raw("players","[{\"id\":\"carol\"},{\"id\":\"bob\"}]").text());b.loop.pump();
    say("carol",code('\x11'));assert(b.phase()=="room");
    w->message(Object().str("t","players").raw("players","[{\"id\":\"bob\"}]").text());b.loop.pump();
    w->message(Object().str("t","players").str("host","alice").raw("players","[{\"id\":\"alice\"},{\"id\":\"bob\"}]").text());b.loop.pump();
    b.match->tick();b.loop.pump();say("alice",code('\x22'));say("alice",Object().str("k","link").str("v","yes").text());
    assert(b.phase()=="matched" && field(b.take(),"OMC_SECRET")=="22222222222222222222");
  }
  {
    Clock clock;Copy c(clock,"alice");c.site.secrets.clear();c.site.pendingSignIn=true;c.find();assert(c.phase()=="signing_in");
    {char out[2048];assert(c.match->status(out,sizeof out)>0);assert(str(value(out),"text").find("enter the code")!=std::string::npos);} // shown even when a browser "opened"
    c.site.pendingSignIn=false;c.pass(5500);assert(c.site.tickets==1 && c.phase()=="queue");
  }
  {
    Clock clock;Copy c(clock,"alice");c.noBroker=2;c.find();assert(!c.askedType("mpTicket"));c.pass(5000);c.pass(5000);assert(c.askedType("mpTicket") && c.phase()=="queue");
    // The ticket request carries the copy's omc name tag, lower case, for the site's equivalence group lookup.
    for(const auto& q:c.asked) if(str(q,"type")=="mpTicket") assert(str(q,"omc_fingerprint")==std::string(64,'f'));
  }
  {
    Clock clock;Copy c(clock,"alice");c.find();go(c,0);c.pass(61000);bool told=false;for(const auto& s:c.site.wires[0]->sent)told|=str(value(s),"type")=="didnt-start";assert(told);
  }
  {
    Clock clock;Copy a(clock,"alice"),b(clock,"bob");a.find();b.find();go(a,0);go(b,1);pair(a,b);a.take();a.site.wires.back()->drop();clock.pump();a.pass(1600);assert(a.site.wires.size()==3 && a.phase()=="matched");
  }
  {
    Clock clock;Copy c(clock,"alice",true);c.find("invite");assert(c.askedType("mpFriend") && c.askedType("mpFriendRoom") && c.phase()=="room");
  }
  {
    Clock clock;Copy c(clock,"alice");c.find("room","{\"room\":\"abcdef\"}");assert(c.phase()=="room" && c.site.wires[0]->url.find("/room/abcdef")!=std::string::npos);
  }
  {
    Clock clock;Copy c(clock,"alice");c.match->find("queue","{}");clock.turn();clock.turn();c.match->cancel();clock.pump();
    assert(c.phase()=="idle" && c.game.empty());for(auto& w:c.site.wires)assert(!w->open);
  }
  {
    Clock clock;Copy c(clock,"alice");c.find();go(c,0);
    c.site.wires[0]->message("{\"type\":\"cancelled\",\"reason\":\"didnt-start\"}");clock.pump();
    assert(c.phase()=="queue" && c.site.tickets==1 && c.site.wires[0]->open && !c.site.wires[1]->open);
  }
  {
    Clock clock;Copy c(clock,"alice");c.find();go(c,0);c.pass(91000);
    for(const auto& s:c.site.wires[0]->sent)assert(str(value(s),"type")!="didnt-start");
    assert(c.site.tickets==2);
  }
  {
    const auto c=MatchConfig::read("{\"slug\":\"x\",\"staging\":true,\"omc_pool\":\"p\",\"version\":\"v\",\"seats\":2}",{});
    assert(c.slug=="x" && c.staging && c.pool=="p" && c.version=="v" && c.seats==2 && c.dataDir.empty());
    assert(MatchConfig::read("{\"omc_data_dir\":\"/games/bo/User\"}",{}).dataDir=="/games/bo/User");
    // Pools declared per mode: the searched mode's entry, else the top-level pool; a target's own pool wins.
    const auto m=MatchConfig::read("{\"pool\":\"top\",\"modes\":[{\"id\":\"unranked\",\"players\":2,\"pool\":\"omc-0:pplus\"},{\"id\":\"doubles\",\"players\":4},{\"id\":\"ranked\",\"pool\":\"\"}]}",{});
    assert(m.modePools.size()==1 && m.poolFor("{}")=="omc-0:pplus" && m.poolFor("{\"mode\":\"unranked\"}")=="omc-0:pplus");
    assert(m.poolFor("{\"mode\":\"doubles\"}")=="top" && m.poolFor("{\"mode\":\"ranked\",\"ranked\":true}")=="top");
    assert(MatchConfig::read("{\"pool\":\"mine\"}",m).poolFor("{\"pool\":\"mine\"}")=="mine");
    assert(MatchConfig::read("{\"modes\":[{\"id\":\"unranked\",\"pool\":\"x\"}]}",{}).poolFor("")=="x");
  }
  std::cout<<"match_test: flow, identity and POSIX ring checks passed (offline)\n";
  return 0;
}
