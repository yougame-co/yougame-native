// The game's yg_host and its in-process match finder share one Host/Rooms/Links implementation.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// A second client uses yougame.h's existing authenticated local channel, with its own request ids.
// It must never claim the game's stdin/stdout or bridge when the launcher started the game. Only
// this private translation unit suppresses those launcher switches; the environment is untouched.
static char* match_getenv(const char* name) {
  if (!std::strcmp(name,"YOUGAME_STDIO") || !std::strcmp(name,"YOUGAME_BRIDGE") || !std::strcmp(name,"YOUGAME_TOKEN")) return nullptr;
#ifdef _MSC_VER
#pragma warning(suppress : 4996)  // getenv: the pointer is read at once, never kept
#endif
  return std::getenv(name);
}
#define getenv(name) match_getenv(name)
#define YOUGAME_IMPLEMENTATION
#include "yougame.h"
#undef getenv
#include "../yougame_online.h"
#include "host.hpp"
#include "match.hpp"
#include "monocypher-ed25519.h"
#include "win.hpp"

namespace {
using namespace ygonline;
using Say = void (*)(void*, const char*, size_t);
constexpr int64_t PRIVATE_ID = 0x100000000000LL;
struct Session;
void logOut(const std::string& text);
std::atomic<bool> apiEnabled{false}; // set once a game calls yougame_online_match()
int privateOpen(void*,int,Say,void*);
int privateWrite(void*,const char*,size_t);
void privateClose(void*) {}
void privateHeard(void*,const char*,size_t);
int privateConnects(void*,const char*,size_t);

struct Session {
  Loop loop;
  std::unique_ptr<Platform> platform;
  std::unique_ptr<Host> host;
  std::vector<std::unique_ptr<Host>> retired; // async token answers may still be keeping a refresh safely
  std::unique_ptr<Match> match;
  MatchConfig config, routed;
  std::atomic<uint64_t> hostRun{1};
  yg_host privateHost{};
  std::thread thread;
  std::atomic<bool> own{false}, privateOwn{false}, closing{false};
  std::mutex sinks;
  Say gameSay=nullptr, innerSay=nullptr;
  void* gameTo=nullptr; void* innerTo=nullptr;
  bool client=false, connected=false;
  std::deque<std::string> outgoing;

  void tell(const std::string& text,bool inner) {
    std::lock_guard lock(sinks);
    const auto say=inner?innerSay:gameSay;
    if (say) say(inner?innerTo:gameTo,text.data(),text.size());
  }
  void said(const std::string& text) {
    const auto at=text.find('{'); const auto value=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
    if (value) {
      if (auto re=value->integer("re",PRIVATE_ID,9007199254740991LL)) {
        auto v=*value;
        for (auto& [k,item]:v.object) if (k=="re") item.number=double(*re-PRIVATE_ID);
        const auto line="yg "+dump(v)+"\n";
        if (!match || !match->line(line)) tell(line,true);
        return;
      }
      if (value->get("push")) {
        const bool consumed=apiEnabled && match && match->line(text);
        tell(text,true);
        if (consumed) return;
      }
    }
    tell(text,false);
  }
  void makeHost(const MatchConfig& active) {
    routed=active;
    const auto run=hostRun.load();
    host=std::make_unique<Host>(loop,*platform,active.staging,[this,run](const std::string& text){
      if (run==hostRun) return said(text);
      // An old sign-in's reply may still belong to the game's ordinary calls. Its connections
      // are already closed; their late pushes and the match finder's old replies stay private.
      const auto at=text.find('{'); const auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
      if (v && v->integer("re",1,PRIVATE_ID-1)) tell(text,false);
    });
  }
  void learn(const json::Value& game,const char* slug) {
    if (config.slug.empty()) routed.slug=config.slug=game.str(slug).value_or("");
    if (config.version.empty()) routed.version=config.version=game.str("version").value_or("");
    match->configure(config);
  }
  void route(const MatchConfig& active) {
    bool gameOpen; { std::lock_guard lock(sinks); gameOpen=gameSay!=nullptr; }
    if (active.staging!=routed.staging || (!gameOpen && (active.slug!=routed.slug || active.version!=routed.version))) {
      match->cancel(); match->disconnected(); outgoing.clear();
      if (client) { yg_shutdown(); client=false; }
      ++hostRun; own=privateOwn=false; connected=false;
      { std::lock_guard lock(sinks); innerSay=nullptr; }
      auto* old=host.get(); retired.push_back(std::move(host));
      old->end([this,old]{loop.post([this,old]{
        retired.erase(std::remove_if(retired.begin(),retired.end(),[old](const auto& h){return h.get()==old;}),retired.end());
      });});
      makeHost(active);
    }
  }
  void initClient(const MatchConfig& active) {
    route(active);
    if (client) return;
    yg_config c{};
    c.game_slug=active.slug.c_str(); c.game_version=active.version.c_str(); c.staging=active.staging;
    c.host=&privateHost;
    // Platform lines reach this client as log pushes too; logOut already wrote them once.
    c.log=[](void*,int,const char* text){ if (text && std::strncmp(text,"YouGame online: ",16)) logOut(text); };
    client=yg_init(&c)==0;
  }
  void pump() {
    if (closing) return;
    if (client) {
      yg_update();
      const bool up=yg_connected()!=0;
      if (connected && !up) { outgoing.clear(); match->disconnected(); privateOwn=false; }
      connected=up;
      if (up) {
        while (!outgoing.empty()) {
          const auto line=std::move(outgoing.front()); outgoing.pop_front();
          if (yg_write_line(line.data(),line.size())!=0) { match->disconnected(); outgoing.clear(); break; }
        }
      }
    }
    if (match) match->tick();
    loop.after(client || apiEnabled?10:100,[this]{pump();}); // idle until a game uses the match API
  }
};
std::mutex sessions;
std::atomic<bool> shuttingDown{false};
// Kept until yg_host.close, or process exit when the match API is used on its own. Never destroy a
// joinable thread from a static destructor in a game that didn't call yg_shutdown.
std::shared_ptr<Session>* current=new std::shared_ptr<Session>;

// A game that only uses the match API has no channel for the library's log: YOUGAME_ONLINE_LOG=stderr
// (or a file path to append to) shows it. The log never holds a token, code, ticket or address.
void logOut(const std::string& text) {
  // Leaked like `current`: the session thread may still log after static destructors run.
  static const std::string& where=*new std::string([]{ const char* w=match_getenv("YOUGAME_ONLINE_LOG"); return std::string(w?w:""); }());
  if (where.empty()) return;
  static std::mutex& m=*new std::mutex; std::lock_guard lock(m);
  if (where=="stderr") { std::fprintf(stderr,"yougame: %s\n",text.c_str()); return; }
#ifdef _MSC_VER
#pragma warning(suppress : 4996)
#endif
  if (FILE* f=std::fopen(where.c_str(),"ab")) { std::fprintf(f,"yougame: %s\n",text.c_str()); std::fclose(f); }
}
std::shared_ptr<Session> get() { std::lock_guard lock(sessions); return *current; }
std::shared_ptr<Session> ensure(int staging=-1,const std::string& options="") {
  std::lock_guard lock(sessions);
  if (shuttingDown) return {};
  if (*current) return *current;
  auto s=std::make_shared<Session>();
  s->platform=makePlatform(s->loop,[weak=std::weak_ptr<Session>(s)](const std::string& text){
    logOut(text);
    if (auto p=weak.lock()) p->said("yg {\"push\":"+Object().str("type","log").str("text",text).text()+"}\n");
  });
  if (!s->platform) return {};
  s->config=MatchConfig::read(s->platform->nativeConfig(),{});
  if (s->config.dataDir.empty()) if (const char* d=match_getenv("OMC_DATA_DIR")) s->config.dataDir=d;
  if (staging>=0) s->config.staging=staging!=0;
  const auto active=MatchConfig::read(options,s->config);
  s->privateHost={s.get(),privateOpen,privateWrite,privateClose,privateHeard,privateConnects};
  s->makeHost(active);
  s->match=std::make_unique<Match>(s->loop,*s->platform,s->config,[p=s.get()](const std::string& text){p->outgoing.push_back(text); return true;});
  s->thread=std::thread([p=s.get()]{p->loop.after(10,[p]{p->pump();}); p->loop.run();});
  *current=s; return s;
}
int privateOpen(void* ctx,int,Say say,void* to) {
  auto* s=static_cast<Session*>(ctx);
  std::lock_guard lock(s->sinks); s->innerSay=say; s->innerTo=to; return !s->closing;
}
int privateWrite(void* ctx,const char* line,size_t len) {
  auto* s=static_cast<Session*>(ctx);
  if (s->closing) return 0;
  const std::string text(line,len); const auto at=text.find('{');
  auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
  if (!v) return 0;
  for (auto& [k,item]:v->object) if (k=="id" && item.type==json::Value::Type::Number) item.number+=double(PRIVATE_ID);
  s->loop.post([s,run=s->hostRun.load(),text="yg "+dump(*v)+"\n"]{if (run==s->hostRun) s->host->line(text);}); return 1;
}
void privateHeard(void* ctx,const char* line,size_t len) {
  auto* s=static_cast<Session*>(ctx); const std::string text(line,len);
  if (Host::leaves(text)==1) s->privateOwn=true;
  s->loop.post([s,text,run=s->hostRun.load()]{if (run!=s->hostRun) return; if (Host::concerns(text)) s->host->heard(text); s->match->line(text);});
}
bool network(const char* line,size_t len) {
  const std::string text(line,len); const auto at=text.find('{');
  const auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
  const auto t=v?v->str("type").value_or(""):"";
  return t.rfind("net",0)==0 || t.rfind("direct",0)==0;
}
int privateConnects(void* ctx,const char* line,size_t len) { return static_cast<Session*>(ctx)->privateOwn && network(line,len); }
int open(void*,int staging,Say say,void* to) {
  try { auto s=ensure(staging); if (!s || s->closing) return 0;
    { std::lock_guard lock(s->sinks); s->gameSay=say; s->gameTo=to; }
    s->loop.post([s,staging]{
      s->config.staging=staging!=0;
      auto active=s->routed; active.staging=s->config.staging;
      s->route(active); s->match->configure(s->config);
    });
    return 1;
  } catch (...) { return 0; }
}
int write(void*,const char* line,size_t len) {
  try { auto s=get(); if (!s || s->closing) return 0; s->loop.post([s,text=std::string(line,len)]{
    const auto at=text.find('{'); const auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
    if (v && v->str("type")=="hello") s->learn(*v,"game");
    s->host->line(text);
  }); return 1; } catch (...) { return 0; }
}
void close(void*) {
  std::shared_ptr<Session> s;
  { std::lock_guard lock(sessions); s=std::move(*current); if (s) shuttingDown=true; }
  if (!s) return;
  s->closing=true;
  s->loop.post([s]{
    s->match->cancel();
    if (s->client) { yg_shutdown(); s->client=false; }
    { std::lock_guard lock(s->sinks); s->gameSay=s->innerSay=nullptr; }
    s->loop.after(3000,[p=s.get()]{p->loop.stop();});
    s->host->end([p=s.get()]{p->loop.stop();});
  });
  s->thread.join();
  s->loop.clear();
  shuttingDown=false;

}
void heard(void*,const char* line,size_t len) {
  try { auto s=get(); if (!s || s->closing) return; const std::string text(line,len);
    if (Host::leaves(text)==1) s->own=true;
    s->loop.post([s,text]{
      if (s->config.slug.empty() || s->config.version.empty()) {
        const auto at=text.find('{'); const auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
        const auto* r=v?v->get("result"):nullptr; const auto* g=r?r->get("game"):nullptr;
        if (g) s->learn(*g,"slug");
      }
      if (Host::concerns(text)) s->host->heard(text);
      if (apiEnabled) {
        const auto at=text.find('{'); const auto v=at==std::string::npos?std::optional<json::Value>{}:json::parseLoose(text.substr(at));
        const auto* push=v?v->get("push"):nullptr; const auto* r=v?v->get("result"):nullptr;
        const auto room=r?r->str("room").value_or(""):"";
        const auto re=v?v->integer("re",1,9007199254740991LL):std::optional<int64_t>{};
        if ((push && push->str("type")=="join" && push->str("room")) || (!room.empty() && re && s->match->requested(*re))) {
          s->initClient(s->config);
          if (!room.empty()) s->match->find("room",Object().str("room",room).text());
          else s->match->line(text);
        }
      }
    });
  } catch (...) {}
}
int connects(void*,const char* line,size_t len) { const auto s=get(); return s && s->own && network(line,len); }
bool knownMode(const std::string& m) {
  return m==YG_MATCH_MODE_QUEUE || m==YG_MATCH_MODE_FRIEND || m==YG_MATCH_MODE_ROOM || m==YG_MATCH_MODE_INVITE;
}
void find(const char* mode,const char* target) {
  try { const std::string options=target?target:"{}"; auto s=ensure(-1,options); if (!s || s->closing) return;
    s->match->resetSnapshot();
    // An unknown mode is the game's own mistake: refuse it here, before any sign-in or connection
    // starts. Match::find then reports FAILED and logs the mode's name.
    const std::string m=mode?mode:"";
    const bool known=knownMode(m);
    s->loop.post([s,mode=m,options,known]{
      if (known) s->initClient(MatchConfig::read(options,s->config));
      s->match->find(mode,options);
    });
  } catch (...) {}
}
void cancel() { try { auto s=get(); if (s && !s->closing) { s->match->resetSnapshot(); s->loop.post([s]{s->match->cancel();}); } } catch (...) {} }
void matchOver() { try { auto s=get(); if (s && !s->closing) s->loop.post([s]{s->match->over();}); } catch (...) {} }
int take(void* buf,size_t cap) { try { auto s=get(); return s?s->match->take(buf,cap):0; } catch (...) { return -1; } }
int link(void* out) { try { auto s=get(); return s?s->match->link(out):0; } catch (...) { return 0; } }
int status(char* buf,size_t cap) {
  try { auto s=get(); if (s) return s->match->status(buf,cap);
    constexpr char idle[]="{\"phase\":\"idle\",\"text\":\"\"}";
    if (!buf || cap<sizeof idle) return -int(sizeof idle);
    std::memcpy(buf,idle,sizeof idle); return int(sizeof idle-1);
  } catch (...) { return -1; }
}
void receipt(const void* bytes,size_t len) {
  try { auto s=get(); if (s && !s->closing && bytes && len && len<=32768) s->loop.post([s,b=std::string(static_cast<const char*>(bytes),len)]{s->match->receipt(b);}); } catch (...) {}
}
// Version 2: status as plain text, and the link with its ticket in one event.
void copyText(char* out,size_t cap,const std::string& in) {
  size_t n=std::min(in.size(),cap-1);
  while (n && n<in.size() && (static_cast<unsigned char>(in[n])&0xC0)==0x80) --n; // whole UTF-8 characters
  std::memcpy(out,in.data(),n); out[n]=0;
}
int next(yg_match_event* ev,void* linkOut) {
  if (!ev) return YG_MATCH_NOTHING;
  try {
    crypto_wipe(ev->ticket,sizeof ev->ticket); ev->ticket_len=0;
    ev->kind=YG_MATCH_NOTHING; ev->phase[0]=0; ev->text[0]=0;
    auto s=get();
    if (!s) { copyText(ev->phase,sizeof ev->phase,"idle"); return YG_MATCH_NOTHING; }
    std::string phase,text,ticket;
    const int kind=s->match->next(phase,text,linkOut,ticket,sizeof ev->ticket);
    copyText(ev->phase,sizeof ev->phase,phase); copyText(ev->text,sizeof ev->text,text);
    if (kind==YG_MATCH_READY) { std::memcpy(ev->ticket,ticket.data(),ticket.size()); ev->ticket_len=ticket.size(); crypto_wipe(&ticket[0],ticket.size()); }
    return ev->kind=kind;
  } catch (...) { return YG_MATCH_NOTHING; }
}
const yg_host HOST={nullptr,open,write,close,heard,connects};
const yg_match_api MATCH={find,cancel,take,link,status,receipt,matchOver,next};
}
#ifdef _WIN32
#define YG_EXPORT __declspec(dllexport)
#else
#define YG_EXPORT __attribute__((visibility("default")))
#endif
extern "C" YG_EXPORT const yg_host* yougame_online_host(int version) { return version==1 || version==2?&HOST:nullptr; }
extern "C" YG_EXPORT const yg_match_api* yougame_online_match(int version) { if (version!=1 && version!=2) return nullptr; apiEnabled=true; return &MATCH; }
