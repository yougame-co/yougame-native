// host.cpp against a fake site: signing in, the kept sign-in, a ticket, refusals.
//   c++ -std=c++17 -I online/src -I desktop/native/link/src online/tests/host_test.cpp \
//     online/src/{host,rooms,together,links}.cpp desktop/native/link/src/json.cpp -o host_test && ./host_test
#include <cstdio>
#include <cstdlib>
#include <map>

#include "host.hpp"

using namespace ygonline;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

struct Clock : Loop {
  int64_t at = 1000;
  int64_t now() const override { return at; }
  void pass(int64_t ms) {
    for (turn(); ms > 0; ms -= 500) { at += 500; turn(); }
  }
};

struct Site : Platform {
  std::map<std::string, HttpReply> replies;  // by the part of the address after the host
  std::vector<HttpRequest> asked;
  std::map<std::string, std::string> secrets;
  std::vector<std::string> opened;
  bool browser = true;

  bool slow = false;  // keep the answers until answer()
  std::vector<std::function<void()>> later;
  void answer() {
    auto all = std::move(later);
    later.clear();
    for (auto& one : all) one();
  }

  void http(HttpRequest r, std::function<void(HttpReply)> done) override {
    asked.push_back(r);
    if (slow) {
      later.push_back([this, r, done] { slow = false; asked.pop_back(); http(r, done); slow = true; });
      return;
    }
    std::string path = r.url.substr(r.url.find('/', 8));
    path = path.substr(0, path.find('?'));
    if (path == "/oauth/token") path += r.body.find("refresh_token") == std::string::npos ? "#code" : "#refresh";
    done(replies.count(path) ? replies[path] : HttpReply{});
  }
  std::unique_ptr<Ws> connect(const std::string&, size_t, WsHandlers) override { return nullptr; }
  bool openBrowser(const std::string& url) override { opened.push_back(url); return browser; }
  std::string random(size_t n) override { return std::string(n, '\x5a'); }
  std::string loadSecret(const std::string& name) override { return secrets[name]; }
  void saveSecret(const std::string& name, const std::string& value) override { secrets[name] = value; }
  std::map<std::string, std::weak_ptr<void>> held;
  std::shared_ptr<void> lock(const std::string& name) override {
    if (held[name].lock()) return nullptr;
    auto one = std::make_shared<int>(0);
    held[name] = one;
    return one;
  }
  std::string programSha256() override { return std::string(64, 'a'); }
  bool startLinks(Handles*, Handles*, std::function<void(std::string)>) override { return false; }
  void links(const std::string&) override {}
  void log(const std::string&) override {}
};

static HttpReply reply(int status, const char* body) { HttpReply r; r.status = status; r.body = body; return r; }

int main() {
  Clock loop;
  Site site;
  std::string said;
  const auto say = [&](const std::string& line) { said += line; };
  const auto has = [&](const char* part) { return said.find(part) != std::string::npos; };
  const char* HELLO = "yg {\"id\":1,\"type\":\"hello\",\"game\":\"smash\",\"version\":\" 1.0.5-omc.2 \"}\n";
  const char* TICKET = "yg {\"id\":9,\"type\":\"mpTicket\",\"players\":2,\"mode\":\"unranked\",\"ranked\":false,\"lobby\":{\"version\":1}}\n";
  const std::string SEAT = "yg " + Object().num("id", 20).str("type", "playerSeat").str("profile", "toy@0").str("session", std::string(64, 'a')).text();
  {
    Host host(loop, site, true, say);
    host.line(HELLO);
    CHECK(has("\"re\":1,\"ok\":true") && has("\"signedIn\":false") && has("\"player\":null") && has("\"netBroker\":{"));
    said.clear();
    host.line(TICKET);
    CHECK(has("\"code\":\"signedOut\"") && site.asked.empty());
    said.clear();
    host.line(SEAT);
    CHECK(has("\"delegation\":") && has("\"notAfter\":") && !has("\"voucher\":") && site.asked.empty());
    CHECK(!site.secrets["https://staging.yougame.co/player/smash/toy@0/guest"].empty());

    // A signed result needs no account. It's tried again when the site is busy, and refused when it isn't one.
    said.clear();
    host.line("yg {\"id\":21,\"type\":\"matchReceipt\",\"receipt\":\"zz\"}\n");
    CHECK(has("\"code\":\"badRequest\"") && site.asked.empty());
    site.replies["/api/results/receipts"] = reply(503, "");
    said.clear();
    host.line("yg {\"id\":22,\"type\":\"matchReceipt\",\"receipt\":\"00ff41\"}\n");
    CHECK(said.empty() && site.asked.size() == 1 && site.asked[0].body == std::string("\0\xff\x41", 3) && site.asked[0].bearer.empty());
    site.replies["/api/results/receipts"] = reply(201, R"({"ok":true})");
    loop.pass(6000);
    CHECK(has("\"re\":22,\"ok\":true") && has("\"added\":true") && site.asked.size() == 2);
    site.replies["/api/results/receipts"] = reply(400, R"({"error":"no"})");
    said.clear();
    host.line("yg {\"id\":23,\"type\":\"matchReceipt\",\"receipt\":\"00\"}\n");
    CHECK(has("\"code\":\"badRequest\"") && site.asked.size() == 3);
    site.asked.clear();

    // Signing in opens the site's own page once, and the game hears when it's done.
    site.replies["/oauth/game-client"] = reply(200, R"({"client_id":"game-1"})");
    site.replies["/oauth/device_authorization"] = reply(200,
        R"({"device_code":"dev","user_code":"AB-CD","verification_uri":"https://staging.yougame.co/link","verification_uri_complete":"https://staging.yougame.co/link?code=AB-CD","expires_in":600,"interval":5})");
    site.replies["/oauth/token#code"] = reply(400, R"({"error":"authorization_pending"})");
    said.clear();
    host.line("yg {\"id\":2,\"type\":\"signIn\"}\n");
    CHECK(has(R"("opened":true,"where":"browser","code":{"user_code")") && site.opened.size() == 1);
    host.line("yg {\"id\":3,\"type\":\"signIn\"}\n");
    CHECK(site.opened.size() == 2 && site.opened[0] == site.opened[1]);
    loop.pass(12000);
    CHECK(!has("signedIn"));
    site.replies["/oauth/token#code"] = reply(200, R"({"access_token":"a1","refresh_token":"r1","expires_in":3600})");
    site.replies["/api/multiplayer/code"] = reply(200, R"({"account":"42","name":"Ada"})");
    loop.pass(6000);
    CHECK(has("{\"push\":{\"type\":\"signedIn\"}}") && has("netReady"));
    said.clear();
    host.line(HELLO);
    CHECK(has("\"signedIn\":true") && has(R"("id":"u-42","name":"Ada")"));

    // A copy a newer build replaced is told to update, and asked again at the next search.
    site.replies["/api/native/builds/by-file"] = reply(410, R"({"error":"Replaced build"})");
    said.clear();
    host.line(TICKET);
    CHECK(has("build_replaced") && has("out of date"));
    // The lookup names the game's version (trimmed) and this machine's system, as the app's does (outside-build.ts),
    // so the site can place a copy no build row names and the ticket route can say "update to play online".
    {
      std::string byFile;
      for (const HttpRequest& one : site.asked)
        if (one.url.find("/api/native/builds/by-file?") != std::string::npos) byFile = one.url;
      CHECK(byFile.find("&version=1.0.5-omc.2&") != std::string::npos);
      CHECK(byFile.find("&system=") != std::string::npos);
    }

    // A ticket, with what the page sends.
    site.replies["/api/native/builds/by-file"] = reply(200, R"({"build_id":"b1"})");
    site.replies["/api/multiplayer/ticket"] = reply(200,
        R"({"url":"wss://rooms-staging.yougame.co/branch","ticket":"t.t.t","room":null,"queue":"casual","player":{"id":"u-42","name":"Ada"},"secretish":1})");
    said.clear();
    host.line(TICKET);
    CHECK(has("\"ticket\":\"t.t.t\"") && has("/branch") && has("\"player\":{\"id\":\"u-42\"}") && !has("secretish"));
    const HttpRequest& r = site.asked.back();
    CHECK(r.bearer == "a1" && r.body.find(R"("native_build":"b1")") != std::string::npos && r.body.find(R"("lobby":{"version":1})") != std::string::npos);
    CHECK(r.body.find(R"("copy_version":"1.0.5-omc.2")") != std::string::npos);
    host.end();
  }
  {
    // A copy no build row names gets the live build stood in (by-file `by: "listing"`) and is asked again at the next
    // search: once its own upload is in, its real build goes on the ticket. A failed re-ask keeps the stand-in.
    Host host(loop, site, true, say);
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a3","refresh_token":"r3","expires_in":3600})");
    host.line(HELLO);
    site.replies["/api/native/builds/by-file"] = reply(200, R"({"build_id":"live","by":"listing"})");
    host.line(TICKET);
    CHECK(site.asked.back().body.find(R"("native_build":"live")") != std::string::npos);
    CHECK(site.asked.back().body.find(R"("copy_by":"listing")") != std::string::npos);
    site.replies["/api/native/builds/by-file"] = reply(503, "{}");
    host.line(TICKET);
    CHECK(site.asked.back().body.find(R"("native_build":"live")") != std::string::npos);
    CHECK(site.asked.back().body.find(R"("copy_by":"listing")") != std::string::npos);
    site.replies["/api/native/builds/by-file"] = reply(200, R"({"build_id":"own","test_build":true})");
    host.line(TICKET);
    CHECK(site.asked.back().body.find(R"("native_build":"own")") != std::string::npos);
    CHECK(site.asked.back().body.find("copy_by") == std::string::npos);
    site.replies["/api/native/builds/by-file"] = reply(200, R"({"build_id":"other"})");
    host.line(TICKET);
    CHECK(site.asked.back().body.find(R"("native_build":"own")") != std::string::npos);
    host.end();
  }
  {
    // The next start is signed in already, with a fresh token; the new refresh token is kept.
    Host host(loop, site, true, say);
    said.clear();
    host.line(HELLO);
    CHECK(has("\"signedIn\":true") && has("Ada"));
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a2","refresh_token":"r2","expires_in":3600})");
    host.line(TICKET);
    CHECK(site.asked.back().bearer == "a2" && site.secrets["https://staging.yougame.co/smash"].find("r2") != std::string::npos);
    // Busy is tried again; the site's own words reach the game.
    site.replies["/api/multiplayer/ticket"] = reply(503, R"({"code":"busy","error":"Busy right now."})");
    const size_t before = site.asked.size();
    said.clear();
    host.line(TICKET);
    loop.pass(4000);
    CHECK(site.asked.size() == before + 3 && has("Busy right now."));
    // A sign-in ended on the site: the game is signed out, nothing kept.
    loop.pass(3'600'000);
    site.replies["/oauth/token#refresh"] = reply(400, R"({"error":"invalid_grant"})");
    said.clear();
    host.line(TICKET);
    CHECK(has("\"code\":\"signedOut\"") && site.secrets["https://staging.yougame.co/smash"].empty());
    host.end();
  }
  {
    // Two copies of the game: the second uses the sign-in the first one refreshed, never the spent one.
    const char* KEPT = R"({"refresh":"r1","client":"game-1","id":"u-42","name":"Ada"})";
    std::string& kept = site.secrets["https://staging.yougame.co/smash"];
    kept = KEPT;
    site.replies["/api/multiplayer/ticket"] = reply(200, R"({"url":"https://x/branch","ticket":"t.t.t"})");
    Host one(loop, site, true, say), two(loop, site, true, say);
    one.line(HELLO);
    two.line(HELLO);
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a2","refresh_token":"r2","expires_in":3600})");
    one.line(TICKET);
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a3","refresh_token":"r3","expires_in":3600})");
    size_t from = site.asked.size();
    two.line(TICKET);
    bool right = false;
    for (; from < site.asked.size(); ++from) right = right || site.asked[from].body.find("refresh_token=r2") != std::string::npos;
    CHECK(right && kept.find("r3") != std::string::npos);

    // One refreshes at a time.
    loop.pass(3'600'000);
    site.slow = true;
    from = site.asked.size();
    one.line(TICKET);
    two.line(TICKET);
    CHECK(site.asked.size() == from + 1);
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a4","refresh_token":"r4","expires_in":3600})");
    site.answer();
    loop.pass(1000);
    CHECK(site.asked.back().body.find("refresh_token=r4") != std::string::npos);

    // The game ends while the site answers: the new token is kept first.
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a5","refresh_token":"r5","expires_in":3600})");
    bool ended = false;
    two.end([&] { ended = true; });
    CHECK(!ended);
    site.answer();
    CHECK(ended && kept.find("r5") != std::string::npos);

    // Signed out while the site makes a ticket: the game doesn't get it.
    site.slow = false;
    one.line(TICKET);
    site.slow = true;
    one.line(TICKET);
    one.line("yg {\"id\":12,\"type\":\"signOut\"}\n");
    said.clear();
    site.answer();
    CHECK(has("\"code\":\"signedOut\"") && !has("t.t.t"));
    site.slow = false;

    // Odd text from a player or a game: the rest is still read, and a request is always answered.
    const std::string deep = std::string(40, '[') + "\"]\"" + std::string(40, ']');
    const auto v = yglink::json::parseLoose("{\"state\":" + deep + ",\"half\":\"\\ud800x\",\"me\":\"p1\"}");
    CHECK(v && v->str("me") == "p1" && v->str("half") == "\xEF\xBF\xBDx" && !yglink::json::parse("{\"state\":" + deep + "}"));
    said.clear();
    one.line("yg {\"id\":13,\"type\":oops}\n");
    CHECK(has("\"re\":13,\"ok\":false"));
    one.end();
  }
  {
    // An unknown account is asked first, but a missing site never holds a seat past three seconds.
    site.secrets["https://staging.yougame.co/smash"] = R"({"refresh":"r1","client":"game-1","name":"Ada"})";
    site.slow = true;
    Host host(loop, site, true, say);
    host.line(HELLO);
    said.clear();
    host.line(SEAT);
    CHECK(!has("\"re\":20"));
    loop.pass(3000);
    CHECK(has("\"re\":20,\"ok\":true") && !has("\"voucher\":"));
    site.replies["/oauth/token#refresh"] = reply(200, R"({"access_token":"a6","refresh_token":"r6","expires_in":3600})");
    site.answer();
    site.answer();
    site.slow = false;
    said.clear();
    host.line(SEAT);
    CHECK(has("\"re\":20,\"ok\":true") && !site.secrets["https://staging.yougame.co/player/smash/toy@0/42"].empty());
    host.line("yg {\"id\":21,\"type\":\"signOut\"}");
    CHECK(!site.secrets["https://staging.yougame.co/player/smash/toy@0/42"].empty());
    host.end();
  }
  // A test build, a copy YouGame doesn't know, or no answer: the guest key, and no voucher asked for.
  for (const auto& found : {reply(200, R"({"build_id":"b2","test_build":true,"branch_id":"x"})"), reply(404, "{}"), HttpReply{}}) {
    const auto kept = site.replies["/api/native/builds/by-file"];
    site.replies["/api/native/builds/by-file"] = found;
    site.secrets.erase("https://staging.yougame.co/player/smash/toy@0/42");
    site.secrets["https://staging.yougame.co/smash"] = R"({"refresh":"r6","client":"game-1","name":"Ada","id":"u-42"})";
    Host host(loop, site, true, say);
    host.line(HELLO);
    site.asked.clear();
    said.clear();
    host.line(SEAT);
    CHECK(has("\"re\":20,\"ok\":true") && !has("\"voucher\":"));
    CHECK(!site.secrets.count("https://staging.yougame.co/player/smash/toy@0/42"));
    for (const auto& r : site.asked) CHECK(r.url.find("/api/results/voucher") == std::string::npos);
    host.end();
    site.replies["/api/native/builds/by-file"] = kept;
  }
  {
    // With the app open: its ticket opens connections here, until it says the account changed. No hello, no sign-in.
    const char* MINE = "yg {\"re\":1,\"ok\":true,\"result\":{\"netBroker\":{\"version\":1,\"own\":1,\"direct\":{\"relayOnly\":true}}}}";
    CHECK(Host::leaves(MINE) == 1 && Host::leaves("yg {\"re\":1,\"ok\":true,\"result\":{\"netBroker\":{\"version\":1}}}") == 0);
    CHECK(Host::leaves("yg {\"push\":{\"type\":\"playerArrived\",\"result\":{\"netBroker\":{\"own\":1}}}}") == 1);
    CHECK(Host::leaves("yg {\"re\":2,\"ok\":true,\"result\":{}}") == -1 && !Host::concerns("yg {\"re\":2,\"ok\":true,\"result\":{}}"));
    // {"p":"me","g":"game","m":"default","q":"casual","k":2,"exp":1300}
    const std::string ticket = "eyJwIjoibWUiLCJnIjoiZ2FtZSIsIm0iOiJkZWZhdWx0IiwicSI6ImNhc3VhbCIsImsiOjIsImV4cCI6MTMwMH0.x";
    const std::string open = "yg " + Object().num("id", 4).str("type", "netOpen").str("ticket", ticket).text();
    const std::string told = "yg {\"re\":3,\"ok\":true,\"result\":" + Object().str("ticket", ticket).str("url", "wss://rooms-staging.yougame.co/match").text() + "}";
    Host host(loop, site, true, say);
    said.clear();
    host.line(open);
    const std::string refused = said;
    CHECK(has("\"re\":4,\"ok\":false") && Host::concerns(told));
    host.heard(MINE);
    host.heard(told);
    said.clear();
    host.line(open);
    CHECK(has("\"re\":4") && said != refused);  // it tried: this site has no sockets
    host.heard("yg {\"push\":{\"type\":\"netEnd\"}}");
    said.clear();
    host.line(open);
    CHECK(said == refused);
    host.end();
  }
  std::puts("host_test: ok");
}
