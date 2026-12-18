// The real C table, worker, guest/signed-in Host, and stdio relay. Only the
// listing owner, site, peer, app and Rooms are fixtures. No real credentials.
#include "host_fixture.hpp"
#include "pool.hpp"
#include "../yougame_pool.hpp"
#include "match.hpp"
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

extern "C" const yg_pool_api* yougame_online_pool(int);
extern "C" const yg_host* yougame_online_host(int);
using namespace ygonline;
using V=json::Value;
namespace {
const std::string seat(32,'a'), other(32,'b'), hash(64,'c'), fp(64,'d'), seed(32,'s');
const std::string site="https://staging.yougame.co", rooms="https://rooms-staging.yougame.co/pool";
const std::string member="race:west", peer="kart:east";
const OmcSession service(std::string(32,'1')), rival(std::string(32,'2')), session(seed);
const auto ticket=omcBase64(R"({"p":"g-a","g":"game","s":"session","n":"Guest","u":null,"m":"race","q":"casual","k":2,"exp":2000000000})",true)+".fixture";
const auto api=yougame_online_pool(1);
const auto host=yougame_online_host(3);
std::string b64(const std::string& s) {
  const std::string alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  unsigned b=0,n=0;
  std::string out;
  for (char c:s) {
    if (c=='=') break;
    auto i=alphabet.find(c); assert(i!=s.npos);
    b=(b<<6)|unsigned(i); n+=6;
    if (n>=8) out+=char(b>>(n-=8));
  }
  assert(omcBase64(out)==s);
  return out;
}
bool valid(const std::string& key,const std::string& message,const std::string& sig) {
  return sig.size()==64 && key.size()==32 &&
    !crypto_ed25519_check((const uint8_t*)sig.data(),(const uint8_t*)key.data(),(const uint8_t*)message.data(),message.size());
}
std::string entry(bool mine,int seq=1,bool withdraw=false) {
  return Object().str("ID",mine?seat:other).str("Owner",mine?member:peer).str("Declaration",hash)
    .str("Region","na").num("Rating",100).num("Seq",seq).num("Until",1900000030000)
    .flag("Withdraw",withdraw).text();
}
const auto offer=Object().str("ID","race_1").str("Member",member)
  .raw("Roster","["+entry(true,2)+","+entry(false)+"]").num("Until",1900000004000).text();
const auto play=Object().str("ID","race_1").str("Seat",seat).text();
std::string vote(const std::string& id) { return Object().raw("Offer",offer).str("Seat",id).flag("Yes",true).text(); }
std::string proof(const std::string& path,const std::string& name,const std::string& body) {
  return "[\"pool-proof-1\",\""+path+"\",\""+name+"\","+body+"]";
}
std::string peerProof(const std::string& path) { return omcBase64(rival.sign(proof(path,peer,vote(other)))); }
struct Fixture {
  bool app=false, corrupt=false, registered=false, failed=false;
  std::string status, ourVote;
  std::mutex mutex;
  std::deque<V> incoming;
  int tickets=0,entries=0;
  HttpReply pool(std::string path,std::string body,std::map<std::string,std::string> h) {
    assert(registered && h["Member"]==member);
    const bool get=body.empty();
    if (get) {
      assert(h["Until"]=="1900000009000");
      Object read;
      if (path=="/entries") { assert(h["Seat"]==seat); read.str("Seat",seat); }
      read.num("Until",1900000009000);
      if (h.count("After")) read.str("After",h["After"]);
      body=read.text();
    }
    assert(valid(service.publicKey(),proof(path,member,body),b64(h["Signature"])));
    if (path=="/entries") {
      if (get) {
        if (!h.count("After")) return {200,"{}",0,other};
        assert(h["After"]==other);
        return {200,Object().raw(other,entry(false)).text()};
      }
      ++entries;
      assert(h["Pool-Ticket"]==ticket);
      const auto id=json::parse(b64(h["Pool-Identity"])).value();
      assert(id.str("session")==omcBase64(session.publicKey()) && id.str("profile")=="kart" && id.str("mode")=="race");
      const auto& row=id.get("seats")->array.at(0);
      auto player=*row.str("player");
      auto until=*row.integer("notAfter",1,9007199254740991LL);
      assert(valid(b64(player),omcDelegationBytes("kart",session.publicKey(),0,until),b64(*row.str("delegation"))));
      const auto grant="[\"pool-player-1\",\"staging.yougame.co\",\"/entries\",\"race:west\","+body+
        ",\""+matchHex(omcSha256(ticket))+"\",\"kart\",\"race\",\""+omcBase64(std::string(32,char(0xdd)))+"\",\""+player+"\"]";
      assert(valid(session.publicKey(),grant,b64(*id.str("sig"))));
      return {200,body};
    }
    if (path=="/claims") {
      assert(body==offer);
      auto choices=json::parse(b64(h["Pool-Choices"])).value();
      assert(choices.str(other)==peerProof("/choices"));
      if (!valid(service.publicKey(),proof("/choices",member,vote(seat)),b64(*choices.str(seat)))) return {403,"null"};
      status="held";
    } else if (path=="/cancel") {
      assert(body=="\"race_1\""); status="cancelled";
    } else if (get) {
      assert(path=="/claims/race_1");
    } else {
      assert(valid(session.publicKey(),"[\"pool-player-1\",\"staging.yougame.co\",\""+path+"\",\"race:west\","+body+"]",
                   b64(h["Player-Signature"])));
      if (path=="/votes") {
        assert(body==vote(seat) && status=="held");
        ourVote=h["Signature"]; status="committed";
      } else {
        assert(body==play);
        if (path=="/didnt-start") { status="cancelled"; failed=true; }
        else if (path=="/started" && failed) return {409,"null"};
        else assert(path=="/exit" || path=="/started");
      }
    }
    auto out=Object().raw("Offer",offer).str("Status",status);
    if (status=="committed") out.raw("Votes",Object().str(seat,ourVote)
      .str(other,peerProof(corrupt?"/choices":"/votes")).text()).str("Ticket",omcBase64("signed match"));
    else out.raw("Votes","{}");
    if (failed) out.str("Reason","failed_start");
    return {200,out.text()};
  }
  void pump() {
    V msg;
    {
      std::lock_guard lock(mutex);
      if (incoming.empty()) return;
      msg=std::move(incoming.front()); incoming.pop_front();
    }
    const auto id=msg.integer("id",0x200000000000LL,9007199254740991LL).value();
    assert(!msg.get("omc_seed"));
    Object result;
    if (msg.str("type")=="mpTicket") {
      ++tickets;
      assert(msg.str("omc_session")==matchHex(session.publicKey()));
      result.str("ticket",ticket);
    } else if (msg.str("type")=="playerSeat") {
      assert(msg.str("session")==matchHex(session.publicKey()));
      OmcSession player(std::string(32,'Z'));
      result.str("player",matchHex(player.publicKey())).num("notAfter",1900001000)
        .str("delegation",matchHex(player.sign(omcDelegationBytes("kart",session.publicKey(),0,1900001000))));
    } else {
      assert(msg.str("type")=="poolMember");
      std::map<std::string,std::string> headers;
      for (auto& [k,v]:msg.get("headers")->object) headers[k]=v.string;
      auto reply=pool(*msg.str("path"),msg.str("body").value_or(""),headers);
      result.num("status",reply.status).str("body",reply.body).str("next",reply.poolNext);
    }
    auto line="yg "+Object().num("re",id).flag("ok",true).raw("result",result.text()).text();
    host->heard(nullptr,line.data(),line.size());
  }
};
Fixture* active;
struct Fake : Site {
  Fake() { secrets[site+"/race"]=R"({"refresh":"stub","client":"fixture","id":"u-test","name":"Guest"})"; }
  void http(HttpRequest r,std::function<void(HttpReply)> done) override {
    assert(!active->app);
    if (r.url.find(site+"/api/native/builds/by-file?")==0) return done({200,R"({"build_id":"one"})"});
    if (r.url==site+"/oauth/token") return done({200,R"({"access_token":"stub","refresh_token":"stub"})"});
    if (r.url==site+"/api/results/voucher") return done({404,"{}"});
    auto headers=std::map<std::string,std::string>(r.headers.begin(),r.headers.end());
    if (r.url==site+"/api/multiplayer/ticket") {
      assert(!r.bearer.empty() && json::parse(r.body)->str("omc_session")==matchHex(session.publicKey()));
      ++active->tickets;
      return done({200,Object().str("ticket",ticket).text()});
    }
    assert(r.bearer.empty());
    if (r.url==site+"/api/omc/queue") {
      assert(headers["omc-session"]==omcBase64(session.publicKey()));
      assert(valid(session.publicKey(),omcQueueBytes(r.url,headers["omc-time"],headers["omc-nonce"],r.body),b64(headers["omc-sig"])));
      ++active->tickets;
      return done({200,Object().str("socket","wss://rooms-staging.yougame.co/match?ticket="+ticket+"&accept=1").text()});
    }
    assert(r.url.find(rooms+"/")==0 && (r.method=="GET")==r.body.empty());
    done(active->pool(r.url.substr(rooms.size()),r.body,headers));
  }
};
int relay(void* ctx,const char* text,size_t n) {
  auto& f=*static_cast<Fixture*>(ctx);
  std::lock_guard lock(f.mutex);
  f.incoming.push_back(json::parse(std::string(text,n).substr(3)).value());
  return 0;
}
void run(bool app,bool guest,int end) {
  Fixture f;
  f.app=app; active=&f;
  auto start=[&] {
    if (app) assert(host->relay(nullptr,1,relay,&f));
    else assert(host->open(nullptr,1,[](void*,const char*,size_t){},nullptr));
  };
  auto stop=[&] { if (app) host->relay(nullptr,1,nullptr,nullptr); else host->close(nullptr); };
  start();
  yg_pool_config c{"race","west",hash.c_str(),"shared","race",nullptr,"kart",fp.c_str(),seat.c_str(),
    (const unsigned char*)seed.data(),guest,&f,
    [](void*,const char* bytes,size_t n,unsigned char* sig) {
      std::memcpy(sig,service.sign(std::string(bytes,n)).data(),64); return 1;
    },
    [](void*,const char* id,unsigned char* key) {
      if (member!=id && peer!=id) return 0;
      std::memcpy(key,(member==id?service:rival).publicKey().data(),32); return 1;
    },
    [](void* ctx,const char* url,const char* body) {
      assert(url==site+"/api/games/race/pool-member");
      auto v=json::parse(body).value();
      assert(v.str("key")==omcBase64(service.publicKey()));
      assert(valid(service.publicKey(),"{\"channel\":null,\"declaration\":\""+hash+
        "\",\"host\":\"staging.yougame.co\",\"member\":\"race:west\",\"mode\":\"race\",\"pool\":\"shared\"}",b64(*v.str("signature"))));
      static_cast<Fixture*>(ctx)->registered=true; return 1;
    }};
  char error[256];
  auto client=api->open(&c,error);
  assert(client && !*error);
  yg_pool_event e{};
  auto call=[&](int kind,std::string body="",std::string extra="",bool fail=false) {
    yg_pool_request r{kind,body.c_str(),1900000009000,extra.c_str(),nullptr};
    assert(api->submit(client,&r));
    for (int i=0;i<3000;++i) {
      if (app) f.pump();
      if (api->read(client,&e)) {
        if (bool(*e.error)!=fail) std::cerr<<"unexpected pool result "<<kind<<" "<<e.error<<"\n";
        assert(e.kind==kind && bool(*e.error)==fail); return std::string(e.body);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(false); return std::string{};
  };
  call(YG_POOL_REGISTER);
  assert(!api->registered(client,503,"null",error) && std::strstr(error,"registration fix"));
  assert(api->registered(client,200,Object().str("member",member).str("declaration",hash).str("url",rooms).text().c_str(),error));
  call(YG_POOL_ENTRY,entry(true)); call(YG_POOL_ENTRY,entry(true,2));
  assert(std::strlen(e.identity_suffix)==208 && std::string(e.identity_suffix,64)==matchHex(OmcSession(std::string(32,'Z')).publicKey()));
  assert(call(YG_POOL_LIST)=="{}" && other==e.next);
  assert(json::parse(call(YG_POOL_LIST,e.next))->get(other));
  assert(call(YG_POOL_OFFER,offer)==offer);
  call(YG_POOL_REPLY,offer,"busy"); assert(std::string(e.reason)=="busy");
  call(YG_POOL_CHOOSE,offer);
  const auto choices=Object().str(seat,e.signature).str(other,peerProof("/choices")).text();
  call(YG_POOL_CLAIM,offer,Object().str(seat,peerProof("/votes")).str(other,peerProof("/choices")).text(),true);
  assert(e.status==403);
  assert(json::parse(call(YG_POOL_CLAIM,offer,choices))->str("Status")=="held");
  if (end==YG_POOL_CANCEL) {
    call(end,"\"race_1\""); call(YG_POOL_ENTRY,entry(true,3,true));
  } else {
    assert(json::parse(call(YG_POOL_VOTE,vote(seat)))->str("Status")=="committed");
    api->close(client); stop(); start();
    client=api->open(&c,error);
    f.corrupt=true; call(YG_POOL_RECOVER,"race_1","",true); f.corrupt=false;
    assert(json::parse(call(YG_POOL_RECOVER,"race_1"))->str("Status")=="committed");
    if (end==YG_POOL_EXIT) {
      yougame::PoolMember helper(c,api);
      assert(helper);
      const auto unexpected=[](const yg_pool_event&){ assert(false); };
      std::optional<std::string> ready;
      for (int i=0;!ready && i<3000;++i) {
        if (app) f.pump();
        ready=helper.TakeGo(offer,unexpected);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      assert(ready && json::parse(*ready)->str("Ticket")==omcBase64("signed match"));
      assert(!helper.TakeGo(offer,unexpected));
    }
    call(end,play);
    if (end==YG_POOL_DIDNT_START) {
      assert(std::string(e.reason)=="failed_start" && !json::parse(e.body)->get("Ticket"));
      call(YG_POOL_STARTED,offer,"",true);
      assert(e.status==409 && std::strstr(e.error,"Recover"));
      yougame::PoolMember helper(c,api);
      assert(helper.Recover("race_1",1900000009000));
      bool cancelled=false;
      for (int i=0;!cancelled && i<3000;++i) {
        if (app) f.pump();
        helper.Read([&](const yg_pool_event& event) {
          assert(event.kind==YG_POOL_RECOVER && std::string(event.reason)=="failed_start");
          cancelled=true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      assert(cancelled && !helper.TakeGo(offer,[](const yg_pool_event&){ assert(false); }));
    }
  }
  assert(f.tickets==f.entries && f.entries>=2);
  api->close(client); stop();
}
} // namespace
std::string readNativeConfig() { return R"({"slug":"race","staging":true})"; }
std::unique_ptr<Platform> makePlatform(Loop&,std::function<void(const std::string&)>) { return std::make_unique<Fake>(); }
int main() {
  for (bool app:{false,true}) for (int end:{YG_POOL_EXIT,YG_POOL_CANCEL,YG_POOL_DIDNT_START}) {
    run(app,false,end);
    if (!app) run(false,true,end);
  }
  std::cout<<"joint pool: direct, guest and app relay ok\n";
}
